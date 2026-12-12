// SDC/XDC subset: a small Tcl-like interpreter plus design object resolution.
//
// Supported Tcl: commands separated by newlines or ';', '#' comments (and Gowin's '//'),
// backslash-newline continuation, "quoted" and {braced} words, [command]
// substitution, argument expansion, $var / ${var}, set, expr, if/elseif/else, foreach, for,
// while, break, continue, incr, llength, lindex, lappend, puts and
// get_property (PERIOD of clocks, cell properties), proc and source.
// macOS also uses Tcl rules for switch, concrete string and list operations, and local arrays.
// Unsupported commands such as eval are reported. Only commands that matter for
// clock and CDC analysis are executed; every other command is counted and
// reported.

#include "constraints/Sdc.h"
#include "constraints/Lpf.h"
#include "constraints/Nextpnr.h"
#ifdef OPENCDC_HAS_TCL_REGEXP
#include "constraints/TclBuiltins.h"
#endif
#if defined(__APPLE__)
#include "constraints/TclSourceEncoding.h"
#endif

#include "core/PathUtil.h"
#include "core/TextEncoding.h"
#include "graph/ConstantEvaluator.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <ranges>
#include <regex>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace opencdc::constraints {

using graph::BitRef;

static double edgeInClockCycle(double edge, double firstRise, double period) {
    return edge < firstRise ? edge + period : edge;
}

/// The list starts at a rise and alternates through the rest of that cycle.
/// Some constraint dialects express an edge after the period boundary by its phase.
static bool validClockWaveform(std::span<const double> waveform, double period) {
    if (waveform.empty() || waveform.size() % 2 != 0)
        return false;
    const double first = waveform.front();
    const double nextRise = first + period;
    if (!std::isfinite(nextRise))
        return false;
    double previous = first;
    for (const double time : waveform.subspan(1)) {
        const double edge = edgeInClockCycle(time, first, period);
        if (!(edge > previous && edge < nextRise))
            return false;
        previous = edge;
    }
    return true;
}

TclClockNameTargets tclClockNameTargets(std::span<const BitRef> sources) {
    TclClockNameTargets targets;
    targets.reserve(sources.size());
    for (const auto& source : sources)
        targets.push_back({source.inst.value, source.net.value, source.bit});
    std::ranges::sort(targets);
    const auto duplicates = std::ranges::unique(targets);
    targets.erase(duplicates.begin(), duplicates.end());
    return targets;
}

bool tclClockReadValuesMatch(const TclClockReadValue& observed, const TclClockReadValue& current) {
    if (observed.index() != current.index())
        return false;
    const auto equal = [](double a, double b) {
        return std::abs(a - b) <= 1e-12 * std::max(std::abs(a), std::abs(b));
    };
    if (const auto* number = std::get_if<double>(&observed))
        return equal(*number, std::get<double>(current));
    if (const auto* waveform = std::get_if<std::vector<double>>(&observed))
        return std::ranges::equal(*waveform, std::get<std::vector<double>>(current), equal);
    return observed == current;
}

std::string_view tclClockReadPropertyName(TclClockReadProperty property) {
    switch (property) {
        case TclClockReadProperty::Period: return "PERIOD";
        case TclClockReadProperty::Waveform: return "WAVEFORM";
        case TclClockReadProperty::DutyCycle: return "DUTY_CYCLE";
        case TclClockReadProperty::Name: return "NAME";
        case TclClockReadProperty::Type: return "TYPE";
        case TclClockReadProperty::IsGenerated: return "IS_GENERATED";
        case TclClockReadProperty::IsUserGenerated: return "IS_USER_GENERATED";
        case TclClockReadProperty::IsVirtual: return "IS_VIRTUAL";
        case TclClockReadProperty::MasterClock: return "MASTER_CLOCK";
    }
    return {};
}

std::string_view tclClockType(bool generated, bool virtualClock) {
    if (generated)
        return virtualClock ? "virtual_generated" : "generated";
    return virtualClock ? "virtual_base" : "base";
}

std::optional<TclClockReadValue> tclClockTimingValue(
    TclClockReadProperty property, double period, std::span<const double> waveform, bool defaultWaveform) {
    if (property == TclClockReadProperty::Period)
        return period;
    if (property != TclClockReadProperty::Waveform && property != TclClockReadProperty::DutyCycle)
        return std::nullopt;
    const std::array<double, 2> defaultEdges{0.0, period / 2};
    if (waveform.empty() && defaultWaveform)
        waveform = defaultEdges;
    if (!validClockWaveform(waveform, period))
        return std::nullopt;
    const auto edgeTime = [&](double edge) { return edgeInClockCycle(edge, waveform.front(), period); };
    if (property == TclClockReadProperty::DutyCycle) {
        double highTime = 0.0;
        for (std::size_t i = 0; i < waveform.size(); i += 2)
            highTime += edgeTime(waveform[i + 1]) - edgeTime(waveform[i]);
        return highTime / period * 100.0;
    }
    std::vector<double> edges;
    edges.reserve(waveform.size());
    std::ranges::transform(waveform, std::back_inserter(edges), edgeTime);
    return edges;
}

static void invertClockWaveform(std::vector<double>& waveform, double period) {
    const double nextRise = waveform.front() + period;
    std::ranges::rotate(waveform, waveform.begin() + 1);
    waveform.back() = nextRise;
}

static std::optional<GeneratedClockTiming> generateClockEdges(const ClockEdgeSelection& selection, double masterPeriod,
                                                              std::span<const double> masterWaveform, bool invert) {
    if (!(masterPeriod > 0) || !std::isfinite(masterPeriod))
        return std::nullopt;
    if (!validClockWaveform(masterWaveform, masterPeriod))
        return std::nullopt;

    const double start = masterWaveform.front();
    std::array<double, 3> times{};
    for (std::size_t i = 0; i < times.size(); ++i) {
        if (selection.indices[i] == 0)
            return std::nullopt;
        const std::size_t index = selection.indices[i] - 1;
        const double phase = edgeInClockCycle(masterWaveform[index % masterWaveform.size()], start, masterPeriod);
        times[i] = phase + static_cast<double>(index / masterWaveform.size()) * masterPeriod + selection.shiftsNs[i];
    }
    const double period = times[2] - times[0];
    if (!(times[0] < times[1] && times[1] < times[2]) || !std::isfinite(period))
        return std::nullopt;
    if (invert)
        return GeneratedClockTiming{period, {times[1], times[2]}};
    return GeneratedClockTiming{period, {times[0], times[1]}};
}

std::optional<GeneratedClockTiming> ClockDef::timingFromMaster(
    double masterPeriod, std::span<const double> masterWaveform, bool defaultMasterWaveform,
    std::optional<bool> sourceInverted) const {
    const auto shifted = [&](std::optional<GeneratedClockTiming> timing) -> std::optional<GeneratedClockTiming> {
        if (!timing || timing->waveform.empty() || (!phaseDegrees && !offsetNs))
            return timing;
        const double shift = std::fma(phaseDegrees.value_or(0.0) / 360.0, timing->periodNs, offsetNs.value_or(0.0));
        for (double& edge : timing->waveform)
            edge += shift;
        if (!validClockWaveform(timing->waveform, timing->periodNs))
            return std::nullopt;
        return timing;
    };
    const std::array defaultWaveform{0.0, masterPeriod / 2};
    if (masterWaveform.empty() && (defaultMasterWaveform || edgeSelection))
        masterWaveform = defaultWaveform;
    std::vector<double> sourceWaveform;
    if (sourceInverted.value_or(false) && !masterWaveform.empty()) {
        if (!validClockWaveform(masterWaveform, masterPeriod))
            return std::nullopt;
        const double first = masterWaveform.front();
        for (const double time : masterWaveform)
            sourceWaveform.push_back(edgeInClockCycle(time, first, masterPeriod));
        invertClockWaveform(sourceWaveform, masterPeriod);
        masterWaveform = sourceWaveform;
    }
    if (edgeSelection) {
        if (!sourceInverted.has_value())
            return std::nullopt;
        return shifted(generateClockEdges(*edgeSelection, masterPeriod, masterWaveform, invert));
    }

    const double period = masterPeriod * (static_cast<double>(divideBy) / multiplyBy);
    if (!(period > 0) || !std::isfinite(period))
        return std::nullopt;
    GeneratedClockTiming timing{period, {}, !sourceInverted.has_value()};
    if (!sourceInverted.has_value() || masterWaveform.empty())
        return timing;

    const double rise = masterWaveform.front();
    if (dutyCyclePercent || (divideBy == 2 && multiplyBy == 1)) {
        const double fall = rise + period * (dutyCyclePercent.value_or(50.0) / 100.0);
        timing.waveform = {rise, fall};
    }
    else if (divideBy == 1 && multiplyBy == 1) {
        for (const double time : masterWaveform)
            timing.waveform.push_back(edgeInClockCycle(time, rise, period));
    }
    if (timing.waveform.empty())
        return timing;

    if (!validClockWaveform(timing.waveform, period))
        return std::nullopt;
    if (invert)
        invertClockWaveform(timing.waveform, period);
    return shifted(std::move(timing));
}


// ============================================================================
// Glob matching
// ============================================================================

bool globMatch(std::string_view p, std::string_view t, bool nocase) {
    auto eq = [nocase](char a, char b) {
        return nocase ? std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b))
                      : a == b;
    };
    std::size_t pi = 0;
    std::size_t ti = 0;
    std::size_t starP = std::string_view::npos;
    std::size_t starT = 0;
    while (ti < t.size()) {
        if (pi < p.size() && p[pi] == '*') {
            starP = pi++;
            starT = ti;
            continue;
        }
        if (pi < p.size()) {
            char pc = p[pi];
            std::size_t adv = 1;
            if (pc == '\\' && pi + 1 < p.size()) {
                pc = p[pi + 1];
                adv = 2;
                if (eq(pc, t[ti])) {
                    pi += adv;
                    ++ti;
                    continue;
                }
            }
            else if (pc == '?' || eq(pc, t[ti])) {
                pi += adv;
                ++ti;
                continue;
            }
        }
        if (starP != std::string_view::npos) {
            pi = starP + 1;
            ti = ++starT;
            continue;
        }
        return false;
    }
    while (pi < p.size() && p[pi] == '*')
        ++pi;
    return pi == p.size();
}

namespace {

/// Splits "base[idx]" (unescaped brackets) at the last '['. Stars after the index
/// ("st_num[*]*", as SNES_MiSTer writes it for Quartus: the bit and any name suffix
/// such as "~DUPLICATE") are dropped: bit names here have no suffix.
std::optional<std::pair<std::string, std::string>> splitIndex(std::string_view pattern) {
    while (pattern.size() > 3 && pattern.back() == '*' && pattern[pattern.size() - 2] != '\\')
        pattern.remove_suffix(1);
    if (pattern.size() < 3 || pattern.back() != ']')
        return std::nullopt;
    // Find the matching '[' of the trailing ']' (allow escaped brackets).
    std::size_t open = std::string_view::npos;
    for (std::size_t i = pattern.size() - 1; i-- > 0;) {
        if (pattern[i] == '[') {
            open = i;
            break;
        }
    }
    if (open == std::string_view::npos || open == 0)
        return std::nullopt;
    std::size_t baseEnd = open;
    std::size_t idxEnd = pattern.size() - 1;
    if (pattern[open - 1] == '\\')
        --baseEnd;
    if (pattern[idxEnd - 1] == '\\')
        --idxEnd;
    return std::make_pair(std::string(pattern.substr(0, baseEnd)), std::string(pattern.substr(open + 1, idxEnd - open - 1)));
}

} // namespace

// ============================================================================
// Design object resolver
// ============================================================================

DesignObjectResolver::DesignObjectResolver(const graph::DesignView& view, bool gowinFlatPinPaths)
    : view_(view), gowinFlatPinPaths_(gowinFlatPinPaths) {}

std::vector<std::string> DesignObjectResolver::topModules() {
    std::vector<std::string> out;
    const auto& d = view_.design();
    for (const auto t : d.tops)
        out.push_back(d.body(d.instance(t).body).name);
    return out;
}

namespace {

/// Vivado leaves unnamed generate blocks out of names ("oddr[0].oddr_inst"
/// for "genblk1.oddr[0].genblk1.oddr_inst"): the name without them, or empty
/// when there are none.
std::string withoutGenblk(std::string_view name) {
    if (name.find("genblk") == std::string_view::npos)
        return {};
    std::string out;
    std::size_t i = 0;
    while (i < name.size()) {
        const bool atStart = i == 0 || name[i - 1] == '.' || name[i - 1] == '/' || name[i - 1] == '|';
        if (atStart && name.substr(i).starts_with("genblk")) {
            std::size_t j = i + 6;
            while (j < name.size() && std::isdigit(static_cast<unsigned char>(name[j])))
                ++j;
            if (j > i + 6 && j < name.size() && name[j] == '.') {
                i = j + 1;
                continue;
            }
        }
        out += name[i++];
    }
    return out;
}

/// A Verilog escaped identifier stores its opening backslash and trailing
/// whitespace in the IR. Vivado properties use the identifier itself.
std::string escapedVivadoName(std::string_view name) {
#if defined(__APPLE__)
    constexpr std::string_view whitespace = " \t\r\n\f\v";
    auto escape = name.find('\\');
    if (escape == std::string_view::npos)
        return {};
    std::string alias;
    std::size_t begin = 0;
    do {
        if (escape != 0 && name[escape - 1] != '/' && name[escape - 1] != '.')
            return {};
        const auto end = name.find_first_of(whitespace, escape + 1);
        if (end == std::string_view::npos || end == escape + 1)
            return {};
        const auto token = name.substr(escape + 1, end - escape - 1);
        // A slash inside an escaped identifier is not a hierarchy separator.
        if (token.find_first_of("/\\*?") != std::string_view::npos)
            return {};
        alias.append(name.substr(begin, escape - begin));
        alias.append(token);
        begin = name.find_first_not_of(whitespace, end);
        if (begin == std::string_view::npos)
            return alias;
        const auto rest = name.substr(begin);
        if (rest.front() != '/' && rest.front() != '.' && rest.front() != '[' &&
            !rest.starts_with("_reg"))
            return {};
        escape = name.find('\\', begin);
    } while (escape != std::string_view::npos);
    alias.append(name.substr(begin));
    return alias;
#else
    static_cast<void>(name);
    return {};
#endif
}

std::string upper(std::string_view s) {
    std::string out(s);
    for (auto& c : out)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> instancePrefixes(const ir::Design& d) {
    // Relative instance path prefixes ("" for tops, "u_rx/" ...).
    std::vector<std::string> prefix(d.instances.size());
    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const auto& node = d.instances[i];
        if (node.parent.valid())
            prefix[i] = prefix[node.parent.index()] + node.name + "/";
    }
    return prefix;
}

/// Gowin post-layout Verilog can spell a synthesized hierarchy as one
/// escaped instance, for example "\phy/serdes/divider ". The SDC may
/// still refer to the original path "phy/serdes/divider".
std::string_view gowinFlatInstanceName(std::string_view name) {
    if (!name.starts_with('\\') || name.find('/') == std::string_view::npos)
        return {};
    name.remove_prefix(1);
    constexpr std::string_view whitespace = " \t\r\n";
    const auto end = name.find_first_of(whitespace);
    // A following generate-scope path is part of the name. An alias must
    // never drop it and bind a pin on an unrelated child.
    if (end != std::string_view::npos && name.find_first_not_of(whitespace, end) != std::string_view::npos)
        return {};
    return name.substr(0, end);
}

/// The path Vivado gives an instance of one of OpenCDC's IP models whose hierarchy
/// differs (the Clocking Wizard's PLL is inst/plle2_adv_inst in Vivado, oc_pll in
/// the model): the attribute OPENCDC_VIVADO_NAME on the child instance, under the
/// parent's path. Empty when there is none.
std::string vivadoPrefix(const ir::Design& d, const std::vector<std::string>& prefix, std::size_t i) {
    const auto& node = d.instances[i];
    if (!node.parent.valid())
        return {};
    const auto& parentBody = d.body(d.instances[node.parent.index()].body);
    if (node.childIndex >= parentBody.children.size())
        return {};
    for (const auto& a : parentBody.children[node.childIndex].attrs)
        if (upper(a.name) == "OPENCDC_VIVADO_NAME" && !a.value.empty()) {
            std::string v = a.value;
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
                v = v.substr(1, v.size() - 2);
            return prefix[node.parent.index()] + v + "/";
        }
    return {};
}

} // namespace

std::string vivadoObjectName(const std::string& name) {
    auto alias = escapedVivadoName(name);
    return alias.empty() ? name : std::move(alias);
}

std::optional<std::string> DesignObjectResolver::blackBoxContaining(std::string_view pattern) {
    const auto& d = view_.design();
    const auto prefix = instancePrefixes(d);
    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const auto& body = d.body(d.instances[i].body);
        for (const auto& c : body.children) {
            if (c.body.valid())
                continue;
            const std::string path = prefix[i] + c.name + "/";
            if (pattern.starts_with(path) || pattern.starts_with("/" + path))
                return prefix[i] + c.name + " (" + c.definition + ")";
        }
    }
    return std::nullopt;
}

void DesignObjectResolver::buildNames() {
    if (namesBuilt_)
        return;
    namesBuilt_ = true;
    const auto& d = view_.design();
    const auto prefix = instancePrefixes(d);
    std::vector<std::string> gowinAliases(gowinFlatPinPaths_ ? d.instances.size() : 0);
    auto named = [](std::string n, BitRef first, const ir::Net& net) {
        Named x;
        x.name = std::move(n);
        x.first = first;
        x.width = net.width;
        x.msb = net.msb;
        x.lsb = net.lsb;
        x.indexable = net.width > 1 && net.arrayDepth == 0;
        return x;
    };
    // A port of an unpacked array type has one port per element in Vivado:
    // sfp_led[0] for `output logic sfp_led[2]`, sfp_rs[1][0] for a bit of
    // `output logic [1:0] sfp_rs[4]` (the element at offset 0 is the right index)
    auto withElements = [&](std::vector<Named>& to, std::string_view scope, const std::string& port, BitRef first,
                            const ir::Net& net, ir::PortDir direction) {
        const std::string name = std::string(scope) + port;
        to.push_back(named(name, first, net));
        to.back().direction = direction;
        to.back().scopeLength = scope.size();
        if (net.arrayDepth == 0 || net.elemWidth == 0)
            return;
        for (std::uint32_t e = 0; e < net.arrayDepth; ++e) {
            const std::int64_t index = net.msb >= net.lsb ? std::int64_t{net.lsb} + e : std::int64_t{net.lsb} - e;
            Named x;
            x.name = name + "[" + std::to_string(index) + "]";
            x.first = BitRef{first.inst, first.net, first.bit + e * net.elemWidth};
            x.width = net.elemWidth;
            x.msb = static_cast<std::int32_t>(net.elemWidth) - 1;
            x.lsb = 0;
            x.indexable = net.elemWidth > 1;
            if (net.arrayElementShape) {
                const auto& shape = *net.arrayElementShape;
                x.msb = shape.left;
                x.lsb = shape.right;
                x.indexable = shape.indexed;
            }
            x.direction = direction;
            x.scopeLength = scope.size();
            x.arrayElement = true;
            to.push_back(std::move(x));
        }
    };
    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const ir::InstanceId inst{static_cast<std::uint32_t>(i)};
        const auto& node = d.instances[i];
        const auto& body = d.body(node.body);
        if (gowinFlatPinPaths_ && node.parent.valid()) {
            const auto parentIndex = node.parent.index();
            const auto& parentAlias = gowinAliases[parentIndex];
            const auto flatName = gowinFlatInstanceName(node.name);
            if (!parentAlias.empty() || !flatName.empty())
                gowinAliases[i] = (parentAlias.empty() ? prefix[parentIndex] : parentAlias) +
                                  std::string(flatName.empty() ? std::string_view(node.name) : flatName) + "/";
        }
        for (const auto& p : body.ports) {
            if (!node.parent.valid())
                withElements(ports_, "", p.name, BitRef{inst, p.net, 0}, body.net(p.net), p.dir);
            else {
                if (gowinFlatPinPaths_ && !gowinAliases[i].empty()) {
                    const auto [alias, inserted] = gowinPinAliases_.try_emplace(gowinAliases[i] + p.name, pins_.size());
                    if (!inserted)
                        alias->second.reset();
                }
                withElements(pins_, prefix[i], p.name, BitRef{inst, p.net, 0}, body.net(p.net), p.dir);
                if (const auto vp = vivadoPrefix(d, prefix, i); !vp.empty())
                    withElements(pins_, vp, p.name, BitRef{inst, p.net, 0}, body.net(p.net), p.dir);
            }
        }
        for (std::size_t n = 0; n < body.nets.size(); ++n) {
            const auto& net = body.nets[n];
            if (net.kind != ir::NetKind::Temp) {
                nets_.push_back(named(prefix[i] + net.name, BitRef{inst, ir::NetId{static_cast<std::uint32_t>(n)}, 0}, net));
                nets_.back().scopeLength = prefix[i].size();
                nets_.back().vector = net.vector && net.arrayDepth == 0;
            }
        }
    }
}

void DesignObjectResolver::buildRegisters() {
    if (registersBuilt_)
        return;
    registersBuilt_ = true;
    const auto& d = view_.design();
    const auto prefix = instancePrefixes(d);
    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const ir::InstanceId inst{static_cast<std::uint32_t>(i)};
        const auto& body = d.body(d.instances[i].body);
        for (const auto& r : body.registers) {
            const auto& ch = r.q.chunks().front();
            const auto& net = body.net(ch.net);
            auto clk = view_.bitOf(inst, r.clock.signal, 0);
            std::string_view alias;
            if (r.constraintAlias.valid())
                alias = body.registerAliases.at(r.constraintAlias.index());
#if defined(__APPLE__)
            else if (body.configuredIpModel) {
                if (const auto* attr = net.findAttr("OPENCDC_VIVADO_REG_ALIAS")) {
                    alias = attr->value;
                    if (alias.size() >= 2 && alias.front() == '"' && alias.back() == '"')
                        alias = alias.substr(1, alias.size() - 2);
                }
            }
#endif
            auto add = [&](Named x) {
                if (!alias.empty()) {
                    const auto baseLength = prefix[i].size() + net.name.size() + std::string_view("_reg").size();
                    registerAliases_.emplace(regs_.size(), prefix[i] + std::string(alias) + x.name.substr(baseLength));
                }
                regs_.push_back(std::move(x));
                regClock_.push_back(clk ? *clk : BitRef{});
                CellInfo info;
                info.parent = prefix[i].empty() ? std::string() : prefix[i].substr(0, prefix[i].size() - 1);
                info.attrs = &net.attrs;
                info.reg = &r;
                info.inst = inst;
                info.qOffset = ch.offset;
                regInfo_.push_back(std::move(info));
                regsByNet_[(static_cast<std::uint64_t>(inst.value) << 32) | ch.net.value].push_back(regs_.size() - 1);
            };
            for (const auto& a : net.attrs)
                attrNames_.insert(upper(a.name));
            if (net.arrayDepth > 0) {
                // An array written at a computed index is a memory (RAM after
                // synthesis, no flip-flops). One written only at constant
                // indices (a pipeline such as m_axis_pipe_reg[j]) is made of
                // flip-flops named per element: "<net>_reg[<element>]"
                // (elements counted from 0 in storage order).
                // (also through multiplexers: several writes in one block, corundum
                // queue_manager's queue_ram, 2^14 x 128 bits)
                bool memory = false;
                std::vector<graph::BitRef> todo;
                if (auto b = view_.bitOf(inst, r.d, 0))
                    todo.push_back(*b);
                for (int steps = 0; !todo.empty() && !memory && steps < 16; ++steps) {
                    const auto drv = view_.driver(todo.back());
                    todo.pop_back();
                    if (drv.kind != graph::DriverKind::Cell)
                        continue;
                    const auto& db = d.body(d.instances[drv.bit.inst.index()].body);
                    if (drv.index >= db.cells.size())
                        continue;
                    const auto& cell = db.cells[drv.index];
                    if (cell.kind == ir::CellKind::DynInsert)
                        memory = true;
                    else if (cell.kind == ir::CellKind::Mux && cell.inputs.size() >= 3)
                        for (std::size_t in = 0; in < 2; ++in) // A and B (inputs: A, B, S)
                            if (cell.inputs[in].width() > drv.bit.bit)
                                if (auto nb = view_.bitOf(drv.bit.inst, cell.inputs[in], drv.bit.bit))
                                    todo.push_back(*nb);
                }
                const std::uint32_t ew = net.elemWidth;
                if (memory || ew == 0)
                    continue;
                for (std::uint32_t e = ch.offset / ew; e * ew < ch.offset + ch.width; ++e) {
                    Named x;
                    x.name = prefix[i] + net.name + "_reg[" + std::to_string(e) + "]";
                    const std::uint32_t lo = std::max(e * ew, ch.offset);
                    const std::uint32_t hi = std::min((e + 1) * ew, ch.offset + ch.width);
                    x.first = BitRef{inst, ch.net, lo};
                    x.width = hi - lo;
                    x.lsb = static_cast<std::int32_t>(lo - e * ew);
                    x.msb = static_cast<std::int32_t>(hi - e * ew - 1);
                    x.indexable = true;
                    add(std::move(x));
                }
                continue;
            }
            Named x;
            x.name = prefix[i] + net.name + "_reg";
            x.first = BitRef{inst, ch.net, ch.offset};
            x.width = ch.width;
            x.msb = net.indexOf(ch.offset + ch.width - 1);
            x.lsb = net.indexOf(ch.offset);
            x.vector = net.vector || net.width > 1;
            // a 1-bit register also answers to "<name>_reg[0]" (Vivado names
            // a [0:0] vector so; the IR does not record the declared range)
            x.indexable = true;
            add(std::move(x));
        }
    }
    if (registerAliases_.empty())
        return;
    // Multiple slices of one HDL signal can share its cell base. An alias
    // colliding with another signal has no unique physical owner.
    const auto owner = [](const Named& named) { return BitRef{named.first.inst, named.first.net, 0}; };
    std::unordered_map<std::string_view, BitRef> owners;
    for (const auto& [index, alias] : registerAliases_) {
        auto [entry, added] = owners.try_emplace(alias, owner(regs_[index]));
        if (!added && entry->second != owner(regs_[index]))
            entry->second = {};
    }
    for (const auto& reg : regs_)
        if (auto it = owners.find(reg.name); it != owners.end() && it->second != owner(reg))
            it->second = {};
    std::vector<std::size_t> ambiguous;
    for (const auto& [index, alias] : registerAliases_)
        if (!owners.at(alias).valid())
            ambiguous.push_back(index);
    for (const auto index : ambiguous)
        registerAliases_.erase(index);
}

std::vector<Object> DesignObjectResolver::match(std::span<const Named> items, ObjectKind kind,
                                                std::string_view pattern, bool hierarchical, bool nocase,
                                                std::string_view scope, IndexedMatch indexed,
                                                QuartusPinSearch search, bool matchRegisterAliases) const {
    std::vector<Object> out;
    const auto split = splitIndex(pattern);
    const auto levels = search == QuartusPinSearch::Compatibility ? 0 : std::ranges::count(pattern, '|');
    std::optional<std::int32_t> exactIndex;
    if (split) {
        const auto& indexText = split->second;
        std::int32_t value = 0;
        const auto [end, ec] = std::from_chars(indexText.data(), indexText.data() + indexText.size(), value);
        if (ec == std::errc{} && end == indexText.data() + indexText.size() && std::to_string(value) == indexText)
            exactIndex = value;
    }
    std::string stripped, strippedAlias, escaped, escapedStripped;
    auto candidates = [&](const Named& named) {
        std::vector<std::string_view> c{named.name};
        stripped = withoutGenblk(named.name);
        if (!stripped.empty())
            c.push_back(stripped);
        if (items.data() == pins_.data() || items.data() == nets_.data() ||
            items.data() == regs_.data() || items.data() == ports_.data()) {
            escaped = escapedVivadoName(named.name);
            if (!escaped.empty()) {
                c.push_back(escaped);
                escapedStripped = withoutGenblk(escaped);
                if (!escapedStripped.empty())
                    c.push_back(escapedStripped);
            }
        }
        if (matchRegisterAliases) {
            const auto index = static_cast<std::size_t>(&named - items.data());
            if (const auto alias = registerAliases_.find(index); alias != registerAliases_.end()) {
                c.push_back(alias->second);
                strippedAlias = withoutGenblk(alias->second);
                if (!strippedAlias.empty())
                    c.push_back(strippedAlias);
            }
        }
        if (hierarchical)
            for (const std::string_view n : std::vector<std::string_view>(c))
                for (std::size_t i = 0; i < n.size(); ++i)
                    if (n[i] == '/')
                        c.push_back(n.substr(i + 1));
        return c;
    };
    for (const auto& it : items) {
        if (!scope.empty()) {
            const auto owner = std::string_view(it.name).substr(0, it.scopeLength);
            if (owner != scope && withoutGenblk(owner) != scope)
                continue;
        }
        Object o;
        o.kind = kind;
        o.item = static_cast<std::int32_t>(&it - items.data());
        o.direction = it.direction;
        o.scopeLength = it.scopeLength;
        for (auto cand : candidates(it)) {
            if (search == QuartusPinSearch::Hierarchical) {
                // Pins match cell|pin locally. Register owners match just cell.
                auto bar = cand.rfind('|');
                if (kind == ObjectKind::Pin && bar != std::string_view::npos)
                    bar = bar == 0 ? std::string_view::npos : cand.rfind('|', bar - 1);
                if (bar != std::string_view::npos)
                    cand.remove_prefix(bar + 1);
            }
            if (search != QuartusPinSearch::Compatibility && std::ranges::count(cand, '|') != levels)
                continue;
            if (globMatch(pattern, cand, nocase)) {
                o.name = it.name;
                if (!it.explicitBits.empty())
                    o.bits = it.explicitBits;
                else
                    for (std::uint32_t b = 0; b < it.width; ++b)
                        o.bits.push_back(BitRef{it.first.inst, it.first.net, it.first.bit + b});
                break;
            }
            if (split && it.indexable && globMatch(split->first, cand, nocase)) {
                std::uint32_t from = 0, to = it.width;
                if (exactIndex) {
                    const std::int64_t delta = std::int64_t{*exactIndex} - it.lsb;
                    const auto offset = it.msb >= it.lsb ? delta : -delta;
                    if (offset < 0 || offset >= it.width)
                        continue;
                    from = static_cast<std::uint32_t>(offset);
                    to = from + 1;
                }
                const auto previousCount = out.size();
                for (std::uint32_t b = from; b < to; ++b) {
                    const std::int32_t index = it.msb >= it.lsb ? it.lsb + static_cast<std::int32_t>(b)
                                                                : it.lsb - static_cast<std::int32_t>(b);
                    const std::string indexText = std::to_string(index);
                    if (!globMatch(split->second, indexText, nocase))
                        continue;
                    const BitRef bit{it.first.inst, it.first.net, it.first.bit + b};
                    if (indexed == IndexedMatch::Members) {
                        Object member = o;
                        member.name = it.name + "[" + indexText + "]";
                        member.bits.push_back(bit);
                        out.push_back(std::move(member));
                    }
                    else {
                        o.bits.push_back(bit);
                    }
                }
                if (out.size() != previousCount)
                    break;
                if (!o.bits.empty()) {
                    o.name = it.name + "[" + split->second + "]";
                    break;
                }
            }
        }
        if (!o.bits.empty())
            out.push_back(std::move(o));
    }
    return out;
}

std::vector<Object> DesignObjectResolver::ports(std::string_view pattern, bool nocase) {
    buildNames();
    return match(ports_, ObjectKind::Port, pattern, false, nocase);
}

std::vector<Object> DesignObjectResolver::scopedPorts(std::string_view scope, std::string_view pattern, bool nocase) {
    buildNames();
    const std::string prefix = std::string(scope) + "/";
    const auto alternate = escapedVivadoName(prefix);
    auto ports = match(pins_, ObjectKind::Pin, (alternate.empty() ? prefix : alternate) + std::string(pattern),
                       false, nocase, prefix);
    for (auto& port : ports)
        port.scopedPort = true;
    return ports;
}

std::vector<Object> DesignObjectResolver::portBits(const Object& port) {
    const auto& names = port.kind == ObjectKind::Pin ? pins_ : ports_;
    if (port.bits.empty() || port.item < 0 || static_cast<std::size_t>(port.item) >= names.size())
        return {port};
    const auto& named = names[static_cast<std::size_t>(port.item)];
    const auto& net = view_.bodyOf(named.first.inst).net(named.first.net);
    if (net.arrayDepth == 0 && net.width == 1 && !net.vector)
        return {port};
    std::vector<Object> bits;
    bits.reserve(port.bits.size());
    for (const auto& bit : port.bits) {
        std::string name;
        if (net.arrayDepth != 0 && net.elemWidth != 0) {
            name = named.name;
            if (!named.arrayElement)
                name += "[" + std::to_string(net.indexOf(bit.bit / net.elemWidth)) + "]";
            if (const auto& shape = net.arrayElementShape) {
                if (shape->indexed) {
                    const auto offset = static_cast<std::int64_t>(bit.bit % net.elemWidth);
                    const auto index = shape->right + (shape->left >= shape->right ? offset : -offset);
                    name += "[" + std::to_string(index) + "]";
                }
            }
            else if (net.elemWidth > 1) {
                name += "[" + std::to_string(bit.bit % net.elemWidth) + "]";
            }
        }
        else {
            name = named.name + "[" + std::to_string(net.indexOf(bit.bit)) + "]";
        }
        auto& leaf = bits.emplace_back();
        leaf.kind = port.kind;
        leaf.name = std::move(name);
        leaf.bits.push_back(bit);
        leaf.item = port.item;
        leaf.direction = port.direction;
        leaf.scopedPort = port.scopedPort;
        leaf.scopeLength = port.scopeLength;
    }
    return bits;
}

std::vector<BitRef> DesignObjectResolver::connectedTopPorts(const BitRef& bit, ir::PortDir direction) {
    using ir::PortDir;
    const auto portDirection = [&](const BitRef& b) { return view_.bodyOf(b.inst).net(b.net).dir; };
    const auto isTop = [&](const BitRef& b) { return !view_.design().instance(b.inst).parent.valid(); };
    if (direction == PortDir::In || portDirection(bit) == PortDir::InOut) {
        const auto driver = view_.driver(bit);
        if (driver.kind == graph::DriverKind::PrimaryInput && isTop(driver.bit)) {
            const auto dir = portDirection(driver.bit);
            if (dir == direction || dir == PortDir::InOut)
                return {driver.bit};
        }
        if (direction == PortDir::In)
            return {};
    }

    if (!topOutputs_) {
        topOutputs_.emplace();
        std::vector<BitRef> hops;
        for (const auto inst : view_.design().tops) {
            const auto& body = view_.bodyOf(inst);
            for (const auto& port : body.ports) {
                if (port.dir != PortDir::Out && port.dir != PortDir::InOut)
                    continue;
                for (std::uint32_t offset = 0; offset < body.net(port.net).width; ++offset) {
                    const BitRef top{inst, port.net, offset};
                    hops.clear();
                    if (view_.driver(top, {}, &hops).kind == graph::DriverKind::Loop)
                        continue;
                    for (const auto& hop : hops) {
                        if (isTop(hop))
                            continue;
                        const auto dir = portDirection(hop);
                        if (dir == PortDir::Out || dir == PortDir::InOut)
                            (*topOutputs_)[hop].push_back(top);
                    }
                }
            }
        }
    }
    const auto found = topOutputs_->find(bit);
    return found == topOutputs_->end() ? std::vector<BitRef>{} : found->second;
}

std::optional<Object> DesignObjectResolver::gowinFlatPin(std::string_view pattern, bool nocase) const {
    if (gowinPinAliases_.empty() || pattern.find('/') == std::string_view::npos ||
        pattern.find_first_of("*?\\") != std::string_view::npos)
        return std::nullopt;
    std::optional<std::size_t> found;
    if (!nocase) {
        const auto it = gowinPinAliases_.find(pattern);
        if (it != gowinPinAliases_.end())
            found = it->second;
    }
    else {
        for (const auto& [alias, index] : gowinPinAliases_) {
            if (!globMatch(pattern, alias, true))
                continue;
            if (!index || found)
                return std::nullopt;
            found = index;
        }
    }
    if (!found)
        return std::nullopt;
    const auto& pin = pins_[*found];
    Object result;
    result.kind = ObjectKind::Pin;
    result.name = pin.name;
    result.item = static_cast<std::int32_t>(*found);
    result.direction = pin.direction;
    for (std::uint32_t b = 0; b < pin.width; ++b)
        result.bits.push_back({pin.first.inst, pin.first.net, pin.first.bit + b});
    return result;
}

std::vector<Object> DesignObjectResolver::pins(std::string_view pattern, bool hierarchical, bool nocase) {
    buildNames();
    auto out = match(pins_, ObjectKind::Pin, pattern, hierarchical, nocase);
    const auto withGowinFallback = [&] {
        if (out.empty())
            if (auto pin = gowinFlatPin(pattern, nocase))
                out.push_back(std::move(*pin));
        return std::move(out);
    };
    // Synthesized flip-flop pins: <reg>_reg[/bit]/Q and /C (Vivado naming).
    // "-hierarchical *" (a query narrowed by -filter): all flip-flop pins too
    const auto slash = pattern.rfind('/');
    if (slash == std::string_view::npos && !hierarchical)
        return out;
    const auto pin = slash == std::string_view::npos ? pattern : pattern.substr(slash + 1);
    const bool q = globMatch(pin, "Q", nocase);
    const bool c = globMatch(pin, "C", nocase);
    // the input pins of FDRE/FDSE/FDCE/FDPE other than C
    static constexpr std::array<std::string_view, 6> kInputs = {"D", "CE", "R", "S", "CLR", "PRE"};
    const bool other = std::ranges::any_of(kInputs, [&](std::string_view p) { return globMatch(pin, p, nocase); });
    if (!q && !c && !other)
        return withGowinFallback();
    buildRegisters();
    const auto regPattern = slash == std::string_view::npos ? std::string_view("*") : pattern.substr(0, slash);
    std::vector<Object> regsMatched;
    for (const auto& whole : match(regs_, ObjectKind::Pin, regPattern, hierarchical, nocase, {},
                                   IndexedMatch::Group, QuartusPinSearch::Compatibility, true))
        for (auto& b : perBit(whole)) // one flip-flop per bit, as Vivado names them: x_reg[3]/C
            regsMatched.push_back(std::move(b));
    for (auto o : regsMatched) {
        if (other && o.item >= 0)
            for (auto& p : registerPins(static_cast<std::size_t>(o.item), o.name, o.bits))
                if (p.pin != "Q" && p.pin != "C" && globMatch(pin, p.pin, nocase))
                    out.push_back(std::move(p));
        if (q) {
            Object qo = o;
            qo.name += "/Q";
            qo.pin = "Q";
            out.push_back(std::move(qo));
        }
        if (c) {
            // Map every matched Q bit to the clock of its register.
            Object co;
            co.kind = ObjectKind::Pin;
            co.name = o.name + "/C";
            co.item = o.item;
            co.pin = "C";
            for (const auto& b : o.bits) {
                auto it = regsByNet_.find((static_cast<std::uint64_t>(b.inst.value) << 32) | b.net.value);
                if (it == regsByNet_.end())
                    continue;
                for (const std::size_t r : it->second) {
                    const auto& reg = regs_[r];
                    if (reg.first.inst == b.inst && reg.first.net == b.net && b.bit >= reg.first.bit &&
                        b.bit < reg.first.bit + reg.width && regClock_[r].valid()) {
                        if (std::ranges::find(co.bits, regClock_[r]) == co.bits.end())
                            co.bits.push_back(regClock_[r]);
                        break;
                    }
                }
            }
            if (!co.bits.empty())
                out.push_back(std::move(co));
        }
    }
    return withGowinFallback();
}

std::vector<graph::BitRef> DesignObjectResolver::physicalNet(std::vector<graph::BitRef> bits) {
    for (auto& b : bits) {
        const auto d = view_.driver(b);
        if (d.kind != graph::DriverKind::Undriven && d.kind != graph::DriverKind::Constant &&
            d.kind != graph::DriverKind::Loop)
            b = d.bit;
    }
    return bits;
}

std::optional<std::pair<BitRef, bool>> DesignObjectResolver::clockReferenceSource(
    const BitRef& bit, const std::function<bool(const BitRef&)>& isClockSource) {
    const graph::ConstantEvaluator constants(view_, nullptr, isClockSource);
    std::optional<BitRef> cursor = bit;
    bool inverted = false;
    for (int step = 0; cursor && step <= 256; ++step) {
        const auto driver = view_.driver(*cursor, isClockSource);
        if (isClockSource(driver.bit))
            return std::pair{driver.bit, inverted};
        const auto forwarded = constants.forwardedBit(driver);
        if (!forwarded)
            break;
        cursor = forwarded->first;
        inverted ^= forwarded->second;
    }
    return std::nullopt;
}

bool DesignObjectResolver::drivenByLogic(const std::vector<graph::BitRef>& bits) {
    return !bits.empty() && std::ranges::all_of(bits, [&](const graph::BitRef& b) {
        const auto k = view_.driver(b).kind;
        return k == graph::DriverKind::Register || k == graph::DriverKind::Cell || k == graph::DriverKind::Latch;
    });
}

bool DesignObjectResolver::hasAsynchronousRegisterClock(const BitRef& bit) {
    return graph::ConstantEvaluator(view_).asynchronousRegisterClock(bit).has_value();
}

bool DesignObjectResolver::hasRegisterClockSource(const BitRef& bit) {
    return view_.driver(bit).kind == graph::DriverKind::Register;
}

bool DesignObjectResolver::hasUnusableClockSource(const BitRef& bit) {
    const auto [entry, inserted] = unusableClockSources_.try_emplace(bit, false);
    if (inserted)
        entry->second = graph::ConstantEvaluator(view_).clockSourceIssue(bit).has_value();
    return entry->second;
}

void DesignObjectResolver::buildInstances() {
    if (instancesBuilt_)
        return;
    instancesBuilt_ = true;
    const auto& d = view_.design();
    const auto prefix = instancePrefixes(d);
    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const auto& node = d.instances[i];
        if (!node.parent.valid())
            continue;
        insts_.push_back(prefix[i].substr(0, prefix[i].size() - 1));
        if (const auto vp = vivadoPrefix(d, prefix, i); !vp.empty())
            vivadoInsts_.emplace(insts_.back(), vp.substr(0, vp.size() - 1));
        CellInfo info;
        const auto& pp = prefix[node.parent.index()];
        info.parent = pp.empty() ? std::string() : pp.substr(0, pp.size() - 1);
        info.ref = d.body(node.body).name;
        const auto& parentBody = d.body(d.instances[node.parent.index()].body);
        if (node.childIndex < parentBody.children.size()) {
            info.attrs = &parentBody.children[node.childIndex].attrs;
            for (const auto& a : *info.attrs)
                attrNames_.insert(upper(a.name));
        }
        instInfo_.push_back(std::move(info));
    }
}

std::vector<Object> DesignObjectResolver::cells(std::string_view pattern, bool hierarchical, bool nocase) {
    buildRegisters();
    buildInstances();
    // Without -hierarchical a pattern names cells at the level it spells out:
    // "u_*" is a top-level cell, "u_s0/*" a cell directly inside u_s0 ('*'
    // does not cross hierarchy levels)
    const auto levels = [](std::string_view n) { return std::ranges::count(n, '/'); };
    auto matched = match(regs_, ObjectKind::Cell, pattern, hierarchical, nocase, {},
                         IndexedMatch::Group, QuartusPinSearch::Compatibility, true);
    if (!hierarchical)
        std::erase_if(matched, [&](const Object& o) { return levels(regs_[static_cast<std::size_t>(o.item)].name) != levels(pattern); });
    // one flip-flop cell per bit, as Vivado has them ("x_reg[3]")
    std::vector<Object> out;
    for (const auto& o : matched)
        for (auto& b : perBit(o))
            out.push_back(std::move(b));
    for (std::size_t i = 0; i < insts_.size(); ++i) {
        bool hit = false;
        const std::string alias = withoutGenblk(insts_[i]);
        const std::string escaped = escapedVivadoName(insts_[i]);
        const std::string escapedStripped = withoutGenblk(escaped);
        const auto vit = vivadoInsts_.find(insts_[i]);
        const std::string vivado = vit != vivadoInsts_.end() ? vit->second : std::string();
        for (const std::string_view name : {std::string_view(insts_[i]), std::string_view(alias),
                                            std::string_view(vivado), std::string_view(escaped),
                                            std::string_view(escapedStripped)}) {
            if (name.empty() || hit)
                continue;
            hit = globMatch(pattern, name, nocase) && (hierarchical || levels(name) == levels(pattern));
            for (std::size_t k = 0; !hit && hierarchical && k < name.size(); ++k)
                hit = name[k] == '/' && globMatch(pattern, std::string_view(name).substr(k + 1), nocase);
        }
        const std::string& name = insts_[i];
        if (hit)
            out.push_back({ObjectKind::Cell, name, {}, static_cast<std::int32_t>(i), true});
    }
    return out;
}

namespace {
std::string lowered(std::string_view s) {
    std::string r(s);
    for (char& c : r)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

/// The longest run of literal characters every match of an ECMAScript regex must
/// contain (empty when none is certain): a cheap pre-check before std::regex_match.
/// Runs stop at groups, classes, brackets (also escaped: a bit index is never part of
/// a run) and at a character a quantifier applies to; none with a top-level '|'.
std::string requiredLiteral(std::string_view re) {
    std::string best, cur;
    auto flush = [&] {
        if (cur.size() > best.size())
            best = cur;
        cur.clear();
    };
    auto quantified = [&](std::size_t next) {
        return next < re.size() && (re[next] == '*' || re[next] == '+' || re[next] == '?' || re[next] == '{');
    };
    int depth = 0;
    for (std::size_t i = 0; i < re.size(); ++i) {
        const char c = re[i];
        if (c == '(' || c == '[') {
            flush();
            ++depth;
            if (c == '[') { // skip the class
                for (++i; i < re.size() && re[i] != ']'; ++i)
                    if (re[i] == '\\')
                        ++i;
                --depth;
            }
            continue;
        }
        if (c == ')') {
            flush();
            depth = std::max(0, depth - 1);
            continue;
        }
        if (depth > 0) // inside a group (it may be optional)
            continue;
        if (c == '|') // an alternative at the top level: nothing is certain
            return {};
        std::optional<char> lit;
        std::size_t next = i + 1;
        if (c == '\\' && i + 1 < re.size()) {
            const char e = re[i + 1];
            next = i + 2;
            if (std::isalnum(static_cast<unsigned char>(e)) || e == '[' || e == ']')
                lit.reset(); // \d, \w, \b ... or a bracket
            else
                lit = e;
            ++i;
        }
        else if (std::string_view(".^$*+?{}]").find(c) == std::string_view::npos)
            lit = c;
        if (!lit || quantified(next)) {
            flush();
            continue;
        }
        cur += *lit;
    }
    flush();
    // only digits could match inside a bit index ("[12]"): not certain then
    if (std::ranges::all_of(best, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }))
        return {};
    return best;
}
} // namespace

std::vector<Object> DesignObjectResolver::cellsRegexp(std::string_view regex, bool hierarchical, bool nocase) {
    return matchingCellsRegexp(regex, hierarchical, nocase, {});
}

std::vector<Object> DesignObjectResolver::scopedCellsRegexp(std::string_view scope, std::string_view regex, bool nocase) {
    return matchingCellsRegexp(regex, false, nocase, std::string(scope) + "/");
}

std::vector<Object> DesignObjectResolver::matchingCellsRegexp(std::string_view regex, bool hierarchical, bool nocase,
                                                              std::string_view prefix) {
    buildRegisters();
    buildInstances();
    auto flags = std::regex::ECMAScript;
    if (nocase)
        flags |= std::regex::icase;
    const std::regex re{std::string(regex), flags};
    // corundum's constraint scripts call get_cells -hier -regexp for every FIFO
    // instance: names without the literal part of the pattern are skipped cheaply
    std::string literal = requiredLiteral(regex);
    if (nocase)
        literal = lowered(literal);
    const auto mayHit = [&](std::string_view name) {
        if (literal.empty())
            return true;
        return nocase ? lowered(name).find(literal) != std::string::npos : name.find(literal) != std::string::npos;
    };
    const auto hitsOne = [&](std::string_view name) {
        if (std::regex_match(name.begin(), name.end(), re))
            return true;
        if (hierarchical)
            for (std::size_t k = 0; k < name.size(); ++k)
                if (name[k] == '/' && std::regex_match(name.begin() + static_cast<std::ptrdiff_t>(k) + 1, name.end(), re))
                    return true;
        return false;
    };
    const auto hits = [&](std::string_view name) {
        if (hitsOne(name))
            return true;
        const auto unlabelled = withoutGenblk(name);
        if (!unlabelled.empty() && hitsOne(unlabelled))
            return true;
        const auto alias = escapedVivadoName(name);
        if (alias.empty())
            return false;
        const auto stripped = withoutGenblk(alias);
        return hitsOne(alias) || (!stripped.empty() && hitsOne(stripped));
    };
    std::vector<Object> out;
    for (std::size_t r = 0; r < regs_.size(); ++r) {
        const auto& it = regs_[r];
        if (!it.name.starts_with(prefix))
            continue;
        const auto name = std::string_view(it.name).substr(prefix.size());
        const auto registeredAlias = registerAliases_.find(r);
        const auto alias = registeredAlias == registerAliases_.end() ? std::string_view{} :
                           std::string_view(registeredAlias->second).substr(prefix.size());
        // the literal has no brackets: it is in a bit name only if in the register name
        if (name.find('\\') == std::string_view::npos && !mayHit(name) && !mayHit(withoutGenblk(name)) &&
            (alias.empty() || (!mayHit(alias) && !mayHit(withoutGenblk(alias)))))
            continue;
        Object o{ObjectKind::Cell, it.name, {}, static_cast<std::int32_t>(r), false};
        if (hits(name) || (!alias.empty() && hits(alias))) {
            for (std::uint32_t b = 0; b < it.width; ++b)
                o.bits.push_back(BitRef{it.first.inst, it.first.net, it.first.bit + b});
            for (auto& x : perBit(o)) // one flip-flop cell per bit, as in Vivado
                out.push_back(std::move(x));
            continue;
        }
        else if (it.indexable) {
            // matched per bit: one flip-flop cell per bit, as in Vivado
            for (std::uint32_t b = 0; b < it.width; ++b) {
                const std::int32_t index = it.msb >= it.lsb ? it.lsb + static_cast<std::int32_t>(b)
                                                            : it.lsb - static_cast<std::int32_t>(b);
                const auto suffix = "[" + std::to_string(index) + "]";
                std::string bitName = it.name + suffix;
                if (hits(std::string_view(bitName).substr(prefix.size())) ||
                    (!alias.empty() && hits(std::string(alias) + suffix))) {
                    Object x = o;
                    x.name = std::move(bitName);
                    x.bits = {BitRef{it.first.inst, it.first.net, it.first.bit + b}};
                    out.push_back(std::move(x));
                }
            }
            continue;
        }
        if (!o.bits.empty())
            out.push_back(std::move(o));
    }
    for (std::size_t i = 0; i < insts_.size(); ++i) {
        if (!insts_[i].starts_with(prefix))
            continue;
        const auto name = std::string_view(insts_[i]).substr(prefix.size());
        if ((name.find('\\') != std::string_view::npos || mayHit(name) || mayHit(withoutGenblk(name))) && hits(name))
            out.push_back({ObjectKind::Cell, insts_[i], {}, static_cast<std::int32_t>(i), true});
    }
    return out;
}

bool DesignObjectResolver::cellPropertyKnown(std::string_view prop) {
    buildRegisters();
    buildInstances();
    const std::string p = upper(prop);
    return p == "NAME" || p == "PARENT" || p == "REF_NAME" || p == "ORIG_REF_NAME" || p == "IS_SEQUENTIAL" ||
           attrNames_.contains(p);
}

std::optional<std::string> DesignObjectResolver::cellProperty(const Object& cell, std::string_view prop) {
    if (cell.kind != ObjectKind::Cell || cell.item < 0)
        return std::nullopt;
    buildRegisters();
    buildInstances();
    const auto idx = static_cast<std::size_t>(cell.item);
    if (cell.instance ? idx >= instInfo_.size() : idx >= regInfo_.size())
        return std::nullopt;
    const CellInfo& info = cell.instance ? instInfo_[idx] : regInfo_[idx];
    const std::string p = upper(prop);
    if (p == "NAME")
        return vivadoObjectName(cell.name);
    if (p == "PARENT")
        return vivadoObjectName(info.parent);
    if (p == "REF_NAME" || p == "ORIG_REF_NAME") {
        if (!cell.instance)
            return std::nullopt; // the flip-flop primitive is chosen by synthesis
        return info.ref;
    }
    if (p == "IS_SEQUENTIAL")
        return cell.instance ? "0" : "1";
    if (info.attrs)
        for (const auto& a : *info.attrs)
            if (upper(a.name) == p) {
                std::string v = a.value;
                if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
                    v = v.substr(1, v.size() - 2);
                return v.empty() ? std::string("1") : v;
            }
    return std::nullopt;
}

std::vector<Object> DesignObjectResolver::cellBits(const Object& cell) {
    if (cell.kind != ObjectKind::Cell || cell.instance || cell.item < 0)
        return {cell};
    return perBit(cell);
}

std::vector<Object> DesignObjectResolver::perBit(const Object& cell) {
    buildRegisters();
    const auto idx = static_cast<std::size_t>(cell.item);
    if (idx >= regs_.size())
        return {cell};
    const Named& it = regs_[idx];
    // a whole vector register only: "x_reg" -> "x_reg[0]", "x_reg[1]", ...
    if (cell.name != it.name || (it.width < 2 && !it.vector) || !it.indexable || !it.explicitBits.empty() || it.name.ends_with(']'))
        return {cell};
    // which bits the object has (one pass: a wide register would make a search per bit quadratic)
    std::vector<bool> has(it.width, false);
    for (const auto& b : cell.bits)
        if (b.inst == it.first.inst && b.net == it.first.net && b.bit >= it.first.bit && b.bit - it.first.bit < it.width)
            has[b.bit - it.first.bit] = true;
    std::vector<Object> out;
    for (std::uint32_t b = 0; b < it.width; ++b) {
        const BitRef bit{it.first.inst, it.first.net, it.first.bit + b};
        if (!has[b])
            continue;
        const std::int32_t index =
            it.msb >= it.lsb ? it.lsb + static_cast<std::int32_t>(b) : it.lsb - static_cast<std::int32_t>(b);
        Object o = cell;
        o.name = it.name + "[" + std::to_string(index) + "]";
        o.bits = {bit};
        out.push_back(std::move(o));
    }
    return out.empty() ? std::vector<Object>{cell} : out;
}

std::vector<BitRef> DesignObjectResolver::cellClocks(const Object& cell) {
    if (cell.kind != ObjectKind::Cell || cell.instance || cell.item < 0)
        return {};
    buildRegisters();
    const auto idx = static_cast<std::size_t>(cell.item);
    if (idx >= regClock_.size() || !regClock_[idx].valid())
        return {};
    return {regClock_[idx]};
}


std::string DesignObjectResolver::bitCellName(std::size_t r, const BitRef& q) const {
    const auto& reg = regs_[r];
    if (reg.width == 1 && reg.msb == reg.lsb && reg.lsb == 0 && reg.name.back() != ']')
        return reg.name;
    const auto k = static_cast<std::int32_t>(q.bit - reg.first.bit);
    const std::int32_t index = reg.msb >= reg.lsb ? reg.lsb + k : reg.lsb - k;
    return reg.name + "[" + std::to_string(index) + "]";
}

std::vector<Object> DesignObjectResolver::registerPins(std::size_t r, const std::string& cellName,
                                                       const std::vector<BitRef>& qbits) {
    std::vector<Object> out;
    const auto& info = regInfo_[r];
    if (!info.reg)
        return out;
    const ir::Register& ff = *info.reg;
    auto add = [&](const std::string& pin, std::vector<BitRef> bits) {
        if (!bits.empty())
            out.push_back({ObjectKind::Pin, cellName + "/" + pin, std::move(bits), static_cast<std::int32_t>(r), false, pin});
    };
    auto first = [&](const ir::SigSpec& s) {
        std::vector<BitRef> v;
        if (auto b = view_.bitOf(info.inst, s, 0))
            v.push_back(*b);
        return v;
    };
    auto addResetPins = [&](const ir::ResetSpec& rs, const char* clear, const char* set) {
        bool clears = false, sets = false;
        for (const auto& q : qbits) {
            const auto value = graph::DesignView::constBit(rs.value, q.bit - info.qOffset);
            clears |= value == ir::Logic::L0;
            sets |= value == ir::Logic::L1;
            if (clears && sets)
                break;
        }
        if (clears)
            add(clear, first(rs.signal));
        if (sets)
            add(set, first(rs.signal));
    };
    add("C", regClock_[r].valid() ? std::vector<BitRef>{regClock_[r]} : std::vector<BitRef>{});
    std::vector<BitRef> d;
    for (const auto& q : qbits)
        if (auto b = view_.bitOf(info.inst, ff.d, q.bit - info.qOffset))
            d.push_back(*b);
    add("D", std::move(d));
    add("Q", qbits);
    if (ff.enable)
        add("CE", first(*ff.enable));
    for (const auto& rs : ff.asyncResets)
        addResetPins(rs, "CLR", "PRE");
    if (ff.syncReset)
        addResetPins(*ff.syncReset, "R", "S");
    return out;
}

std::vector<Object> DesignObjectResolver::cellPins(const Object& cell) {
    std::vector<Object> out;
    if (cell.kind != ObjectKind::Cell || cell.item < 0)
        return out;
    buildNames();
    buildRegisters();
    buildInstances();
    const auto idx = static_cast<std::size_t>(cell.item);
    if (cell.instance) {
        if (idx >= insts_.size())
            return out;
        const std::string prefix = insts_[idx] + "/";
        for (std::size_t p = 0; p < pins_.size(); ++p) {
            const auto& n = pins_[p];
            if (!n.name.starts_with(prefix) || n.name.find('/', prefix.size()) != std::string::npos)
                continue;
            Object o{ObjectKind::Pin, n.name, {}, static_cast<std::int32_t>(p), false, {}};
#if defined(__APPLE__)
            o.direction = n.direction;
#endif
            for (std::uint32_t b = 0; b < n.width; ++b)
                o.bits.push_back(BitRef{n.first.inst, n.first.net, n.first.bit + b});
            out.push_back(std::move(o));
        }
        return out;
    }
    if (idx >= regs_.size())
        return out;
    return registerPins(idx, cell.name, cell.bits);
}

std::vector<Object> DesignObjectResolver::pinNets(const Object& pin) {
    if (pin.kind != ObjectKind::Pin || pin.bits.empty())
        return {};
    return {{ObjectKind::Net, view_.name(pin.bits.front()), pin.bits, -1, false, {}}};
}

namespace {
std::tuple<int, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t> driverKey(const graph::Driver& d) {
    return {static_cast<int>(d.kind), d.bit.inst.value, d.bit.net.value, d.bit.bit, d.index};
}
} // namespace

void DesignObjectResolver::buildLoads() {
    if (loadsBuilt_)
        return;
    loadsBuilt_ = true;
    buildRegisters();
    for (std::size_t r = 0; r < regs_.size(); ++r) {
        const auto& reg = regs_[r];
        std::vector<BitRef> q;
        for (std::uint32_t b = 0; b < reg.width; ++b)
            q.push_back(BitRef{reg.first.inst, reg.first.net, reg.first.bit + b});
        // per flip-flop bit: its input pins
        for (const auto& qb : q)
            for (const auto& p : registerPins(r, reg.name, {qb})) {
                if (p.pin == "Q")
                    continue;
                for (const auto& b : p.bits) {
                    const auto d = view_.driver(b);
                    if (d.kind == graph::DriverKind::Undriven || d.kind == graph::DriverKind::Constant)
                        continue;
                    loads_[driverKey(d)].emplace_back(r, p.pin, qb, b);
                }
            }
    }
}

std::vector<Object> DesignObjectResolver::netPins(const Object& net) {
    if (net.kind != ObjectKind::Net)
        return {};
    return connectedRegisterPins(net.bits, false);
}

std::vector<Object> DesignObjectResolver::portLoads(const Object& pin) {
    if (pin.kind != ObjectKind::Pin || !pin.pin.empty())
        return {};
    return connectedRegisterPins(pin.bits, true);
}

#if defined(__APPLE__)
TimingBoundary DesignObjectResolver::timingBoundary(const Object& pin) const {
    if (pin.kind != ObjectKind::Pin || !pin.pin.empty() || pin.bits.size() != 1)
        return TimingBoundary::None;
    const auto& bit = pin.bits.front();
    const auto& body = view_.bodyOf(bit.inst);
    const auto& net = body.net(bit.net);
    if (!body.vendorModel || net.dir != ir::PortDir::In)
        return TimingBoundary::None;
    if (body.name == "STARTUPE2" && net.name == "USRCCLKO")
        return TimingBoundary::ConfigurationClock;
    if (body.vendorInterfaceOnly && body.name == "PHY_CONTROL" && net.name == "RESET") {
        const auto driver = view_.driver(bit).kind;
        if (driver != graph::DriverKind::Undriven && driver != graph::DriverKind::Constant &&
            driver != graph::DriverKind::Loop)
            return TimingBoundary::PhyReset;
    }
    return TimingBoundary::None;
}
#endif

std::vector<Object> DesignObjectResolver::connectedRegisterPins(const std::vector<BitRef>& bits, bool throughPort) {
    std::vector<Object> out;
    buildRegisters();
    buildLoads();
    // one object per (register bit, pin)
    auto add = [&](std::size_t r, const std::string& pin, const BitRef& q, const BitRef& bit) {
        const std::string name = bitCellName(r, q) + "/" + pin;
        auto it = std::ranges::find(out, name, &Object::name);
        if (it == out.end())
            out.push_back({ObjectKind::Pin, name, {bit}, static_cast<std::int32_t>(r), false, pin});
        else if (std::ranges::find(it->bits, bit) == it->bits.end())
            it->bits.push_back(bit);
    };
    for (const auto& b : bits) {
        const auto d = view_.driver(b);
        if (!throughPort && d.kind == graph::DriverKind::Register) {
            const auto key = (static_cast<std::uint64_t>(d.bit.inst.value) << 32) | d.bit.net.value;
            if (auto it = regsByNet_.find(key); it != regsByNet_.end())
                for (const std::size_t r : it->second) {
                    const auto& reg = regs_[r];
                    if (d.bit.bit >= reg.first.bit && d.bit.bit < reg.first.bit + reg.width)
                        add(r, "Q", d.bit, d.bit);
                }
        }
        if (d.kind == graph::DriverKind::Undriven || d.kind == graph::DriverKind::Constant)
            continue;
        if (auto it = loads_.find(driverKey(d)); it != loads_.end())
            for (const auto& [r, pin, q, input] : it->second) {
                // Sibling ports can share a driver but only one is named by the exception.
                if (throughPort && view_.driver(input, [&](const BitRef& at) { return at == b; }).bit != b)
                    continue;
                add(r, pin, q, b);
            }
    }
    return out;
}

std::vector<Object> DesignObjectResolver::pinCells(const Object& pin) {
    if (pin.kind != ObjectKind::Pin)
        return {};
    const auto slash = pin.name.rfind('/');
    const std::string cellName = slash == std::string::npos ? std::string() : pin.name.substr(0, slash);
    buildRegisters();
    buildInstances();
    if (pin.pin.empty()) {
        // a port of an instance (by its table entry: the pin may carry a Quartus name)
        buildNames();
        const std::string inst = pin.item >= 0 && static_cast<std::size_t>(pin.item) < pins_.size()
                                     ? pins_[static_cast<std::size_t>(pin.item)].name.substr(
                                           0, pins_[static_cast<std::size_t>(pin.item)].name.rfind('/'))
                                     : cellName;
        for (std::size_t i = 0; i < insts_.size(); ++i)
            if (insts_[i] == inst)
                return {{ObjectKind::Cell, inst, {}, static_cast<std::int32_t>(i), true, {}}};
        return {};
    }
    // a flip-flop pin: the cell with the same name ("x_reg[3]" or "x_reg")
    if (!cellName.empty())
        for (auto& c : cells(cellName, false, false))
            if (!c.instance && c.item == pin.item)
                return {std::move(c)};
    if (pin.item < 0 || static_cast<std::size_t>(pin.item) >= regs_.size())
        return {};
    const auto index = static_cast<std::size_t>(pin.item);
    const auto& reg = regs_[index];
    if (const auto bar = pin.name.rfind('|'); bar != std::string::npos) {
        // For a Quartus pin, the stored bits can be on a data or shared control
        // net. Resolve the owning register slice from the pin's canonical name.
        buildQuartus();
        const auto& names = pin.name.find(':') == std::string::npos ? qregs_ : qregsFull_;
        const auto& named = names[index];
        auto owners = match(std::span(&named, 1), ObjectKind::Cell, std::string_view(pin.name).substr(0, bar),
                            false, false);
        for (auto& cell : owners) {
            cell.item = pin.item;
            cell.name.replace(0, named.name.size(), reg.name);
        }
        return owners;
    }
    Object c{ObjectKind::Cell, reg.name, {}, pin.item, false, {}};
    if (pin.pin == "Q")
        c.bits = pin.bits;
    else
        for (std::uint32_t b = 0; b < reg.width; ++b)
            c.bits.push_back(BitRef{reg.first.inst, reg.first.net, reg.first.bit + b});
    return {std::move(c)};
}


void DesignObjectResolver::buildQuartus() {
    if (quartusBuilt_)
        return;
    quartusBuilt_ = true;
    buildNames();
    buildRegisters();
    buildInstances();
    auto bars = [](std::string s) {
        std::ranges::replace(s, '/', '|');
        return s;
    };
    for (const auto& r : regs_) {
        // "<prefix><net>_reg" / "<prefix><net>_reg[<element>]" -> "<prefix|><net>" / "<prefix|><net>[<element>]"
        std::string n = r.name;
        if (n.ends_with("_reg"))
            n.erase(n.size() - 4);
        else if (const auto at = n.rfind("_reg["); at != std::string::npos)
            n.erase(at, 4);
        Named q = r;
        q.name = bars(std::move(n));
        qregs_.push_back(std::move(q));
    }
    for (const auto& p : pins_) {
        Named q = p;
        q.name = bars(p.name);
        qpins_.push_back(std::move(q));
    }
    for (const auto& i : insts_)
        qinsts_.push_back(bars(i));
    // full names: every instance level as "<definition>:<instance>"
    std::map<std::string, std::string, std::less<>> fullOf; // "a|b" -> "da:a|db:b"
    std::map<std::string, std::size_t, std::less<>> indexOf;
    for (std::size_t i = 0; i < qinsts_.size(); ++i)
        indexOf[qinsts_[i]] = i;
    std::function<std::string(const std::string&)> fullInst = [&](const std::string& q) -> std::string {
        if (auto it = fullOf.find(q); it != fullOf.end())
            return it->second;
        const auto bar = q.rfind('|');
        const std::string leaf = bar == std::string::npos ? q : q.substr(bar + 1);
        std::string parent = bar == std::string::npos ? std::string() : fullInst(q.substr(0, bar));
        const auto idx = indexOf.find(q);
        std::string f = (parent.empty() ? std::string() : parent + "|") +
                        (idx == indexOf.end() ? leaf : instInfo_[idx->second].ref + ":" + leaf);
        fullOf[q] = f;
        return f;
    };
    for (const auto& q : qinsts_)
        fullInst(q);
    auto full = [&](const std::string& q) {
        const auto bar = q.rfind('|');
        if (bar == std::string::npos)
            return q;
        const auto it = fullOf.find(std::string_view(q).substr(0, bar));
        return it == fullOf.end() ? q : it->second + q.substr(bar);
    };
    for (const auto& r : qregs_) {
        Named f = r;
        f.name = full(r.name);
        qregsFull_.push_back(std::move(f));
    }
    for (const auto& p : qpins_) {
        Named f = p;
        f.name = full(p.name);
        qpinsFull_.push_back(std::move(f));
    }
    for (const auto& q : qinsts_)
        qinstsFull_.push_back(fullOf.contains(q) ? fullOf[q] : q);

    // The model declares which generated names identify each internal clock
    // pin. Qualify the model instance, keeping the synthetic suffix as given.
    const auto& design = view_.design();
    const auto prefixes = instancePrefixes(design);
    for (std::size_t i = 0; i < design.instances.size(); ++i) {
        const auto& body = design.body(design.instances[i].body);
        if (!body.vendorModel || prefixes[i].empty())
            continue;
        const std::string owner = bars(prefixes[i].substr(0, prefixes[i].size() - 1));
        const std::string& qualifiedOwner = fullOf.at(owner);
        for (std::size_t n = 0; n < body.nets.size(); ++n) {
            const auto* alias = body.nets[n].findAttr("OPENCDC_CLOCK_QUARTUS_SUFFIX");
            if (!alias)
                continue;
            std::string aliases = alias->value;
            std::erase(aliases, '"');
            for (const auto suffix : std::views::split(std::string_view(aliases), ';')) {
                if (suffix.empty())
                    continue;
                const auto name = bars(std::string(suffix.begin(), suffix.end()));
                Named pin;
                pin.first = BitRef{ir::InstanceId{static_cast<std::uint32_t>(i)}, ir::NetId{static_cast<std::uint32_t>(n)}, 0};
                pin.name = owner + "|" + name;
                qpins_.push_back(pin);
                pin.name = qualifiedOwner + "|" + name;
                qpinsFull_.push_back(std::move(pin));
            }
        }
    }
}

std::vector<Object> DesignObjectResolver::quartus(std::string_view pattern, QuartusKind kind, bool nocase,
                                                 QuartusPinSearch search) {
    buildQuartus();
    // "entity:instance" levels in the pattern: match the full names
    const bool fullNames = pattern.find(':') != std::string_view::npos;
    const auto& qregs = fullNames ? qregsFull_ : qregs_;
    const auto& qpins = fullNames ? qpinsFull_ : qpins_;
    const auto& qinsts = fullNames ? qinstsFull_ : qinsts_;
    std::vector<Object> out;
    auto append = [&](std::vector<Object> r) {
        for (auto& o : r)
            out.push_back(std::move(o));
    };
    if (kind == QuartusKind::Registers || kind == QuartusKind::Keepers || kind == QuartusKind::Nodes ||
        kind == QuartusKind::Cells)
        append(match(qregs, ObjectKind::Cell, pattern, false, nocase));
    if (kind == QuartusKind::Keepers || kind == QuartusKind::Nodes)
        append(match(ports_, ObjectKind::Port, pattern, false, nocase));
    if (kind == QuartusKind::Cells)
        for (std::size_t i = 0; i < qinsts.size(); ++i)
            if (globMatch(pattern, qinsts[i], nocase))
                out.push_back({ObjectKind::Cell, qinsts[i], {}, static_cast<std::int32_t>(i), true, {}});
    if (kind != QuartusKind::Pins)
        return out;

    std::string withPinSuffix;
    if (search != QuartusPinSearch::Compatibility && pattern.find('|') == std::string_view::npos) {
        withPinSuffix = std::string(pattern) + "|*";
        pattern = withPinSuffix;
    }
    if (search == QuartusPinSearch::Hierarchical && std::ranges::count(pattern, '|') != 1)
        return out;
    append(match(qpins, ObjectKind::Pin, pattern, false, nocase, {}, IndexedMatch::Members, search));

    static constexpr std::array pinNames = {
        std::pair{"clk", "C"}, std::pair{"clrn", "CLR"}, std::pair{"d", "D"}, std::pair{"ena", "CE"},
        std::pair{"prn", "PRE"}, std::pair{"q", "Q"}, std::pair{"sclr", "R"}};
    const auto bar = pattern.rfind('|');
    auto owner = bar == std::string_view::npos ? std::string_view{} : pattern.substr(0, bar);
    if (owner.ends_with('\\'))
        owner.remove_suffix(1); // an escaped hierarchy separator
    const auto leaf = bar == std::string_view::npos ? pattern : pattern.substr(bar + 1);
    // In compatibility mode a suffix wildcard can consume the final bar.
    // An explicit register index still selects individual register bits.
    const bool fullGlob = search == QuartusPinSearch::Compatibility && !splitIndex(owner) &&
                          (bar == std::string_view::npos || leaf.find_first_of("*?") != std::string_view::npos);
    auto addPins = [&](std::size_t index, const std::string& name, const std::vector<BitRef>& bits,
                       const std::array<bool, pinNames.size()>& selected) {
        for (auto& pin : registerPins(index, name, bits))
            for (std::size_t p = 0; p < pinNames.size(); ++p)
                if (selected[p] && pin.pin == pinNames[p].second) {
                    pin.name = name + "|" + pinNames[p].first;
                    out.push_back(std::move(pin));
                    break;
                }
    };
    if (fullGlob) {
        for (std::size_t i = 0; i < qregs.size(); ++i) {
            const auto& reg = qregs[i];
            std::array<bool, pinNames.size()> selected{};
            for (std::size_t p = 0; p < pinNames.size(); ++p)
                selected[p] = globMatch(pattern, reg.name + "|" + pinNames[p].first, nocase);
            if (!std::ranges::any_of(selected, std::identity{}))
                continue;
            std::vector<BitRef> bits;
            bits.reserve(reg.width);
            for (std::uint32_t offset = 0; offset < reg.width; ++offset)
                bits.push_back({reg.first.inst, reg.first.net, reg.first.bit + offset});
            addPins(i, reg.name, bits, selected);
        }
    }
    else {
        std::array<bool, pinNames.size()> selected{};
        for (std::size_t p = 0; p < pinNames.size(); ++p)
            selected[p] = globMatch(leaf, pinNames[p].first, nocase);
        if (std::ranges::any_of(selected, std::identity{}))
            for (const auto& cell : match(qregs, ObjectKind::Cell, owner, false, nocase, {}, IndexedMatch::Members,
                                          search))
                addPins(static_cast<std::size_t>(cell.item), cell.name, cell.bits, selected);
    }
    return out;
}

bool DesignObjectResolver::pinPropertyKnown(std::string_view prop) {
    static const std::set<std::string, std::less<>> known = {
        "NAME", "REF_PIN_NAME", "DIRECTION", "IS_LEAF", "IS_CLOCK", "IS_ENABLE", "IS_PRESET", "IS_CLEAR", "IS_SET",
        "IS_RESET"};
    return known.contains(upper(prop));
}

std::optional<std::string> DesignObjectResolver::pinProperty(const Object& pin, std::string_view prop) {
    if (pin.kind != ObjectKind::Pin)
        return std::nullopt;
    const std::string p = upper(prop);
    const bool leaf = !pin.pin.empty();
    if (p == "NAME")
        return vivadoObjectName(pin.name);
    if (p == "REF_PIN_NAME")
        return leaf ? pin.pin : vivadoObjectName(pin.name.substr(pin.name.rfind('/') + 1));
    if (p == "IS_LEAF")
        return leaf ? "1" : "0";
#if defined(__APPLE__)
    if (p == "DIRECTION" && !leaf) {
        switch (pin.direction) {
            case ir::PortDir::In: return "IN";
            case ir::PortDir::Out: return "OUT";
            case ir::PortDir::InOut: return "INOUT";
            case ir::PortDir::None: return std::nullopt;
        }
    }
#endif
    if (!leaf)
        return std::nullopt; // Remaining properties apply to modeled flip-flop pins.
    auto flag = [](bool b) { return std::string(b ? "1" : "0"); };
    if (p == "DIRECTION")
        return pin.pin == "Q" ? "OUT" : "IN";
    if (p == "IS_CLOCK")
        return flag(pin.pin == "C");
    if (p == "IS_ENABLE")
        return flag(pin.pin == "CE");
    if (p == "IS_PRESET")
        return flag(pin.pin == "PRE");
    if (p == "IS_CLEAR")
        return flag(pin.pin == "CLR");
    if (p == "IS_SET")
        return flag(pin.pin == "S");
    if (p == "IS_RESET")
        return flag(pin.pin == "R");
    return std::nullopt;
}

std::vector<Object> DesignObjectResolver::nets(std::string_view pattern, bool hierarchical, bool nocase) {
    buildNames();
    return match(nets_, ObjectKind::Net, pattern, hierarchical, nocase);
}

std::vector<Object> DesignObjectResolver::nextpnrNets(std::string_view name) {
    const auto identifier = [](std::string_view token) {
        if (!token.starts_with('\\'))
            return token;
        token.remove_prefix(1);
        const auto last = token.find_last_not_of(" \t\r\n\f\v");
        return last == std::string_view::npos ? std::string_view{} : token.substr(0, last + 1);
    };
    const auto& design = view_.design();
    if (nextpnrPrefixes_.empty()) {
        nextpnrPrefixes_.resize(design.instances.size());
        for (std::size_t i = 0; i < design.instances.size(); ++i) {
            const auto& instance = design.instances[i];
            if (instance.parent.valid())
                nextpnrPrefixes_[i] = nextpnrPrefixes_[instance.parent.index()] + std::string(identifier(instance.name)) + '.';
        }
    }
    name = identifier(name);
    const auto open = name.rfind('[');
    std::optional<std::int32_t> index;
    if (name.ends_with(']') && open != std::string_view::npos) {
        const auto token = name.substr(open + 1, name.size() - open - 2);
        std::int32_t value = 0;
        const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), value);
        if (error == std::errc{} && end == token.data() + token.size() && std::to_string(value) == token)
            index = value;
    }
    buildNames();
    std::vector<Object> result;
    for (const auto& net : nets_) {
        const auto& prefix = nextpnrPrefixes_[net.first.inst.index()];
        if (!name.starts_with(prefix))
            continue;
        const auto local = identifier(std::string_view(net.name).substr(net.scopeLength));
        if (local == name.substr(prefix.size())) {
            auto& object = result.emplace_back(Object{ObjectKind::Net, net.name, {}});
            for (std::uint32_t bit = 0; bit < net.width; ++bit)
                object.bits.push_back({net.first.inst, net.first.net, net.first.bit + bit});
        }
        else if (index && open >= prefix.size() && (net.indexable || net.vector) &&
                 local == name.substr(prefix.size(), open - prefix.size())) {
            const auto delta = std::int64_t{*index} - net.lsb;
            const auto offset = net.msb >= net.lsb ? delta : -delta;
            if (offset >= 0 && offset < net.width)
                result.push_back({ObjectKind::Net, net.name + "[" + std::to_string(*index) + "]",
                                  {{net.first.inst, net.first.net, net.first.bit + static_cast<std::uint32_t>(offset)}}});
        }
    }
    return result;
}

#ifdef OPENCDC_HAS_TCL_REGEXP
static std::string_view netAttributeValue(const ir::Attribute& attribute) {
    std::string_view value = attribute.value;
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
        return value.substr(1, value.size() - 2);
    return value;
}

static const ir::Attribute* findNetAttribute(const ir::Net& net, std::string_view prop) {
    const ir::Attribute* found = nullptr;
    for (const auto& attribute : net.attrs) {
        if (upper(attribute.name) != prop)
            continue;
        if (found && found->value != attribute.value)
            return nullptr;
        found = &attribute;
    }
    return found;
}

// Vivado can discard an RTL signal and its custom properties in synthesis.
// Use properties on signals whose declarations explicitly request retention.
static bool netAttributesPreserved(const ir::Net& net) {
    for (const auto prop : {"DONT_TOUCH", "KEEP"}) {
        const auto* attribute = findNetAttribute(net, prop);
        if (!attribute)
            continue;
        const auto value = upper(netAttributeValue(*attribute));
        if (value == "TRUE" || value == "YES" || value == "1" || value == "1'B1" || value == "'1'")
            return true;
    }
    return false;
}

bool DesignObjectResolver::netPropertyKnown(std::string_view prop) {
    if (prop == "NAME")
        return true;
    if (!netAttributeNames_) {
        auto& names = netAttributeNames_.emplace();
        for (const auto& body : view_.design().bodies)
            for (const auto& net : body.nets)
                if (net.kind != ir::NetKind::Temp && net.arrayDepth == 0 && netAttributesPreserved(net))
                    for (const auto& attribute : net.attrs) {
                        auto name = upper(attribute.name);
                        if (!name.starts_with("OPENCDC_") && !attribute.value.empty())
                            names.insert(std::move(name));
                    }
    }
    return netAttributeNames_->contains(prop);
}

std::optional<std::string> DesignObjectResolver::netProperty(const Object& object, std::string_view prop) {
    if (prop == "NAME")
        return vivadoObjectName(object.name);
    if (object.kind != ObjectKind::Net || object.bits.empty())
        return std::nullopt;
    const auto& bit = object.bits.front();
    const auto& net = view_.bodyOf(bit.inst).net(bit.net);
    const auto* attribute = findNetAttribute(net, prop);
    if (!attribute || attribute->value.empty() || !netAttributesPreserved(net))
        return std::nullopt;
    return std::string(netAttributeValue(*attribute));
}

std::vector<Object> DesignObjectResolver::netBits(const Object& net) {
    if (net.item < 0 || static_cast<std::size_t>(net.item) >= nets_.size())
        return {net};
    const auto& named = nets_[static_cast<std::size_t>(net.item)];
    const auto& declaration = view_.bodyOf(named.first.inst).net(named.first.net);
    if (declaration.arrayDepth != 0)
        return {};
    if (!named.indexable && !named.vector)
        return {net};
    std::vector<Object> bits;
    bits.reserve(net.bits.size());
    for (const auto& bit : net.bits)
        bits.push_back({ObjectKind::Net, named.name + "[" + std::to_string(declaration.indexOf(bit.bit)) + "]",
                        {bit}});
    return bits;
}

std::vector<Object> DesignObjectResolver::matchingPins(std::string_view scope, bool hierarchical, bool localOnly,
                                                      const std::function<bool(std::string_view)>& matches) {
    buildNames();
    buildRegisters();
    const auto prefix = scope.empty() ? std::string{} : std::string(scope) + "/";
    const auto selected = [&](std::string_view fullName) {
        const auto name = fullName.substr(hierarchical ? 0 : prefix.size());
        if (localOnly && name.find('/') != name.rfind('/'))
            return false;
        bool hit = matches(name);
        const auto unlabelled = withoutGenblk(name);
        if (!unlabelled.empty())
            hit = matches(unlabelled) || hit;
        const auto alias = escapedVivadoName(name);
        if (!alias.empty()) {
            const auto stripped = withoutGenblk(alias);
            hit = matches(alias) || hit;
            if (!stripped.empty())
                hit = matches(stripped) || hit;
        }
        return hit;
    };
    std::vector<Object> result;
    std::unordered_set<BitRef, graph::BitRefHash> instanceBits;
    for (std::size_t i = 0; i < pins_.size(); ++i) {
        const auto& named = pins_[i];
        if (!named.name.starts_with(prefix))
            continue;
        Object port{ObjectKind::Pin, named.name, {}, static_cast<std::int32_t>(i)};
        port.direction = named.direction;
        port.scopeLength = named.scopeLength;
        for (std::uint32_t b = 0; b < named.width; ++b)
            port.bits.push_back({named.first.inst, named.first.net, named.first.bit + b});
        for (auto& pin : portBits(port))
            if (selected(pin.name) && instanceBits.insert(pin.bits.front()).second)
                result.push_back(std::move(pin));
    }
    for (std::size_t i = 0; i < regs_.size(); ++i) {
        const auto& named = regs_[i];
        if (!named.name.starts_with(prefix))
            continue;
        Object reg{ObjectKind::Cell, named.name, {}, static_cast<std::int32_t>(i)};
        for (std::uint32_t b = 0; b < named.width; ++b)
            reg.bits.push_back({named.first.inst, named.first.net, named.first.bit + b});
        const auto alias = registerAliases_.find(i);
        for (const auto& bit : perBit(reg)) {
            const auto start = result.size();
            for (auto& pin : registerPins(i, bit.name, bit.bits)) {
                const bool canonical = selected(pin.name);
                const bool alternate = alias != registerAliases_.end() &&
                                       selected(alias->second + pin.name.substr(named.name.size()));
                if (!canonical && !alternate)
                    continue;
                const auto samePin = std::ranges::find(std::span(result).subspan(start), pin.name, &Object::name);
                if (samePin == result.end())
                    result.push_back(std::move(pin));
                else
                    for (const auto& b : pin.bits)
                        if (std::ranges::find(samePin->bits, b) == samePin->bits.end())
                            samePin->bits.push_back(b);
            }
        }
    }
    return result;
}

std::vector<Object> DesignObjectResolver::matchingNets(std::string_view scope, bool hierarchical,
                                                      const std::function<bool(std::string_view)>& matches) {
    buildNames();
    const auto prefix = scope.empty() ? std::string{} : std::string(scope) + "/";
    std::vector<Object> result;
    for (const auto& net : nets_) {
        if (!net.name.starts_with(prefix) || (!hierarchical && net.scopeLength != prefix.size()))
            continue;
        const auto offset = hierarchical ? 0 : net.scopeLength;
        const auto selected = [&](std::string_view name) {
            const auto relative = name.substr(offset);
            const bool hit = matches(relative);
            const auto alias = escapedVivadoName(relative);
            return (!alias.empty() && matches(alias)) || hit;
        };
        if (!net.indexable && !net.vector) {
            if (net.width == 1 && selected(net.name))
                result.push_back({ObjectKind::Net, net.name, {net.first}});
            continue;
        }
        for (std::uint32_t bit = 0; bit < net.width; ++bit) {
            const auto index = net.msb >= net.lsb ? std::int64_t{net.lsb} + bit : std::int64_t{net.lsb} - bit;
            auto member = net.name + "[" + std::to_string(index) + "]";
            if (selected(member))
                result.push_back({ObjectKind::Net, std::move(member), {{net.first.inst, net.first.net, net.first.bit + bit}}});
        }
    }
    return result;
}
#endif

// ============================================================================
// Tcl subset
// ============================================================================

namespace {

struct Value;

struct Word {
    enum class Kind { Bare, Quoted, Braced, Prepared } kind = Kind::Bare;
    std::string raw;
    std::uint32_t line = 0; ///< line where the word starts
    bool expand = false;   ///< Tcl argument expansion prefix
    std::shared_ptr<const Value> prepared{}; ///< metadata of an already substituted word
};

struct Command {
    std::vector<Word> words;
    std::uint32_t line = 0;
};

struct DeferredPeriod {
    std::size_t offset;
    DeferredTimingValueRef expression{};
    bool unknownListShape = false;
};

struct TclReturnState {
    int code = 0;
    std::uint64_t level = 0;
};

struct Value {
    std::string text;
    std::vector<Object> objects;
    bool hasObjects = false;
    std::vector<DeferredPeriod> deferredPeriods{};
    bool fitterJtagTck = false; ///< get_ports selected only the dedicated TCK, which is absent from RTL
    bool hasLiteralListItems = false; ///< a composed list includes values without object identity
    std::optional<TclReturnState> returnOptions{}; ///< known control fields of an opaque catch options dictionary
    std::shared_ptr<const std::vector<Value>> listElements{}; ///< known Tcl list boundaries with operand metadata
};

enum class TclCode : int { Ok = 0, Error = 1, Return = 2, Break = 3, Continue = 4 };

// An exceptional Tcl completion unwinds word substitution as well as script
// evaluation. A pending return retains its code until the requested boundary.
struct TclCompletion {
    TclCode code;
    std::uint64_t level;
    Value value;
    std::string file;
    std::uint32_t line;
    std::string detail;
};

#ifdef OPENCDC_HAS_TCL_REGEXP
// An unmodeled branch can change variables or control flow anywhere in the active script.
struct UnresolvedTclSwitch {};
#endif

bool consumeReturnLevel(TclCompletion& completion) {
    return completion.level > 0 && --completion.level == 0 && completion.code == TclCode::Ok;
}

std::string outsideLoop(TclCode code) {
    return code == TclCode::Break ? "invoked \"break\" outside of a loop" :
                                   "invoked \"continue\" outside of a loop";
}

std::string completionError(const TclCompletion& completion) {
    if (!completion.detail.empty())
        return completion.detail;
    if (completion.level != 0)
        return "Tcl return level extends beyond the active constraint file";
    if (completion.code == TclCode::Error) {
        if (completion.value.text.empty() || !completion.value.deferredPeriods.empty())
            return "Tcl script completed with an error";
        return completion.value.text;
    }
    if (completion.code == TclCode::Break || completion.code == TclCode::Continue)
        return outsideLoop(completion.code);
    return "unexpected Tcl completion code " + std::to_string(static_cast<int>(completion.code));
}

Value deferredPeriodValue(DeferredTimingValueRef expression = {}) {
    return Value{"nan", {}, false, {{0, std::move(expression)}}};
}

Value deferredTclValue(DeferredTimingValueRef expression = {}) {
    return Value{"nan", {}, false, {{0, std::move(expression), true}}};
}

void appendValueText(Value& target, const Value& piece) {
    target.listElements.reset();
    for (const auto& marker : piece.deferredPeriods)
        target.deferredPeriods.push_back({target.text.size() + marker.offset, marker.expression, marker.unknownListShape});
    target.text += piece.text;
}

void prepareSourcedScript(std::string& text) {
    if (const auto end = text.find('\x1A'); end != std::string::npos)
        text.resize(end);
    if (text.find('\r') == std::string::npos)
        return;
    auto write = text.begin();
    for (auto read = text.begin(); read != text.end(); ++read) {
        if (*read == '\r' && std::next(read) != text.end() && *std::next(read) == '\n')
            continue;
        *write++ = *read == '\r' ? '\n' : *read;
    }
    text.erase(write, text.end());
}

bool needsListBraces(const Value& value) {
    return !value.hasObjects && (value.text.empty() || value.text.find_first_of(" \t\r\n") != std::string::npos ||
                                 std::ranges::any_of(value.deferredPeriods, &DeferredPeriod::unknownListShape));
}

void appendListValue(Value& list, const Value& item, bool quote) {
    list.listElements.reset();
    if (!list.text.empty())
        list.text += ' ';
    if (quote)
        list.text += '{';
    appendValueText(list, item);
    if (quote)
        list.text += '}';
    list.hasLiteralListItems |= item.hasLiteralListItems || (!item.hasObjects && (!item.text.empty() || quote));
    if (item.hasObjects) {
        list.objects.insert(list.objects.end(), item.objects.begin(), item.objects.end());
        list.hasObjects = true;
    }
}

constexpr bool tclWordSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

bool tclWordBoundary(std::string_view text, std::size_t offset, bool bracketScript = false) {
    if (offset >= text.size())
        return true;
    const char c = text[offset];
    return tclWordSpace(c) || c == '\n' || c == ';' || (bracketScript && c == ']') ||
           text.substr(offset).starts_with("\\\n");
}

bool argumentExpansion(std::string_view text, std::size_t start, bool bracketScript = false) {
    return text.substr(start).starts_with("{*}") && !tclWordBoundary(text, start + 3, bracketScript);
}

std::size_t tclVariableNameEnd(std::string_view text, std::size_t i) {
    while (i < text.size()) {
        const char c = text[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
            ++i;
        else if (text.substr(i).starts_with("::")) {
            i += 2;
            while (i < text.size() && text[i] == ':')
                ++i;
        }
        else
            break;
    }
    return i;
}

/// Scan nested command scripts and variable indices without executing them.
/// In an index, only substitutions, escapes and the closing ')' are special.
std::size_t matchingTclDelimiter(std::string_view text, std::size_t open) {
    enum class Mode { CommandStart, WordStart, Bare, Quoted, Braced, Comment, TrailingComment, ArrayIndex };
    struct Scope {
        Mode mode = Mode::CommandStart;
        std::size_t braceDepth = 0;
    } scope;
    if (text[open] == '(')
        scope.mode = Mode::ArrayIndex;
    std::vector<Scope> enclosing;
    for (std::size_t i = open + 1; i < text.size(); ++i) {
        const char c = text[i];
        const bool wordStart = scope.mode == Mode::CommandStart || scope.mode == Mode::WordStart;
        if (c == '\\' && i + 1 < text.size() && scope.mode != Mode::TrailingComment) {
            if (text[++i] == '\n') {
                if (scope.mode == Mode::Bare)
                    scope.mode = Mode::WordStart;
            }
            else if (wordStart)
                scope.mode = Mode::Bare;
            continue;
        }
        if (scope.mode == Mode::Comment || scope.mode == Mode::TrailingComment) {
            if (c == '\n')
                scope = {};
            continue;
        }
        if (scope.mode == Mode::Braced) {
            if (c == '{')
                ++scope.braceDepth;
            else if (c == '}' && --scope.braceDepth == 0)
                scope.mode = Mode::Bare;
            continue;
        }
        if (c == '$') {
            if (wordStart)
                scope.mode = Mode::Bare;
            if (i + 1 < text.size() && text[i + 1] == '{') {
                i = text.find('}', i + 2);
                if (i == std::string_view::npos)
                    return i;
                continue;
            }
            const auto nameEnd = tclVariableNameEnd(text, i + 1);
            if (nameEnd < text.size() && text[nameEnd] == '(') {
                enclosing.push_back(scope);
                scope = {Mode::ArrayIndex};
                i = nameEnd;
            }
            else
                i = nameEnd - 1;
            continue;
        }
        if (c == '[') {
            if (wordStart)
                scope.mode = Mode::Bare;
            enclosing.push_back(scope);
            scope = {};
            continue;
        }
        if (scope.mode == Mode::Quoted) {
            if (c == '"')
                scope.mode = Mode::Bare;
            continue;
        }
        const bool arrayIndex = scope.mode == Mode::ArrayIndex;
        if (c == (arrayIndex ? ')' : ']')) {
            if (enclosing.empty())
                return i;
            scope = enclosing.back();
            enclosing.pop_back();
            continue;
        }
        if (arrayIndex)
            continue;
        if (c == '\n' || c == ';') {
            scope = {};
            continue;
        }
        if (tclWordSpace(c)) {
            if (!wordStart)
                scope.mode = Mode::WordStart;
            continue;
        }
        if (!wordStart)
            continue;
        if (c == '{' && argumentExpansion(text, i, true)) {
            // Resume at the payload as a word, with comment recognition disabled.
            const auto payload = text.substr(i + 3);
            scope.mode = payload.starts_with("//") ? Mode::Bare : Mode::WordStart;
            i += 2;
            continue;
        }
        if (c == '#' && scope.mode == Mode::CommandStart)
            scope.mode = Mode::Comment;
        else if (c == '/' && i + 1 < text.size() && text[i + 1] == '/')
            scope.mode = scope.mode == Mode::CommandStart ? Mode::Comment : Mode::TrailingComment;
        else if (c == '"')
            scope.mode = Mode::Quoted;
        else if (c == '{')
            scope = {Mode::Braced, 1};
        else
            scope.mode = Mode::Bare;
    }
    return std::string_view::npos;
}

struct TclVariable {
    std::string_view name;
    std::optional<std::string_view> index;
    std::size_t end;
    const char* error = nullptr;
};

TclVariable scanTclVariable(std::string_view text, std::size_t open) {
    const auto first = open + 1;
    if (first < text.size() && text[first] == '{') {
        const auto close = text.find('}', first + 1);
        if (close == std::string_view::npos)
            return {{}, {}, first, "missing close-brace in Tcl variable name"};
        return {text.substr(first + 1, close - first - 1), {}, close + 1};
    }
    const auto nameEnd = tclVariableNameEnd(text, first);
    const auto name = text.substr(first, nameEnd - first);
    if (nameEnd >= text.size() || text[nameEnd] != '(')
        return {name, {}, nameEnd};
    const auto close = matchingTclDelimiter(text, nameEnd);
    if (close == std::string_view::npos)
        return {name, {}, nameEnd, "missing close-parenthesis in Tcl array index"};
    return {name, text.substr(nameEnd + 1, close - nameEnd - 1), close + 1};
}

/// Splits a script into commands and words (no substitution yet).
class Tokenizer {
public:
    Tokenizer(std::string_view text, std::uint32_t firstLine) : s_(withLf(text)), line_(firstLine) {}

    /// Returns false at end of input. `error` is set on malformed input.
    bool next(Command& cmd, std::string& error) {
        cmd = {};
        // Skip separators and comments.
        for (;;) {
            while (i_ < s_.size() && (tclWordSpace(s_[i_]) || s_[i_] == '\n' || s_[i_] == ';')) {
                if (s_[i_] == '\n')
                    ++line_;
                ++i_;
            }
            if (i_ + 1 < s_.size() && s_[i_] == '\\' && s_[i_ + 1] == '\n') {
                i_ += 2;
                ++line_;
                continue;
            }
            if (i_ < s_.size() && (s_[i_] == '#' || slashComment())) {
                while (i_ < s_.size() && s_[i_] != '\n') {
                    if (s_[i_] == '\\' && i_ + 1 < s_.size()) {
                        if (s_[i_ + 1] == '\n')
                            ++line_;
                        ++i_;
                    }
                    ++i_;
                }
                continue;
            }
            break;
        }
        if (i_ >= s_.size())
            return false;
        cmd.line = line_;
        for (;;) {
            while (i_ < s_.size() && (tclWordSpace(s_[i_]) || (s_[i_] == '\\' && i_ + 1 < s_.size() && s_[i_ + 1] == '\n'))) {
                if (s_[i_] == '\\') {
                    ++line_;
                    i_ += 2;
                }
                else {
                    ++i_;
                }
            }
            if (slashComment()) // a trailing Gowin comment: the rest of the line
                while (i_ < s_.size() && s_[i_] != '\n')
                    ++i_;
            if (i_ >= s_.size() || s_[i_] == '\n' || s_[i_] == ';')
                break;
            Word w;
            w.line = line_;
            w.expand = argumentExpansion(s_, i_);
            if (w.expand)
                i_ += 3;
            if (s_[i_] == '{') {
                w.kind = Word::Kind::Braced;
                if (!readBraced(w.raw)) {
                    error = "missing close-brace";
                    return true;
                }
            }
            else if (s_[i_] == '"') {
                w.kind = Word::Kind::Quoted;
                if (!readQuoted(w.raw, error))
                    return true;
            }
            else if (!readBare(w.raw, error))
                return true;
            if (w.expand && w.kind != Word::Kind::Bare && !tclWordBoundary(s_, i_)) {
                error = w.kind == Word::Kind::Braced ? "extra characters after close-brace" :
                                                       "extra characters after close-quote";
                return true;
            }
            cmd.words.push_back(std::move(w));
        }
        return true;
    }

    /// Peek past a physical newline for a literal command word. An explicit
    /// semicolon, blank line, or comment line separates the commands.
    [[nodiscard]] bool nextLineStartsWith(std::string_view word) const {
        if (i_ == s_.size() || s_[i_] != '\n')
            return false;
        std::size_t start = i_ + 1;
        while (start < s_.size() && tclWordSpace(s_[start]))
            ++start;
        const auto tail = std::string_view(s_).substr(start);
        if (!tail.starts_with(word))
            return false;
        const auto rest = tail.substr(word.size());
        return rest.empty() || tclWordSpace(rest.front()) || rest.front() == '\n' || rest.front() == ';' ||
               rest.starts_with("\\\n");
    }

private:
    // Gowin EDA's SDC: "//" starts a comment, also after a command. Only a word that
    // begins with "//" is one (no SDC word does), not "//" inside a word or braces.
    [[nodiscard]] bool slashComment() const {
        return i_ + 1 < s_.size() && s_[i_] == '/' && s_[i_ + 1] == '/';
    }

    // Tcl: a backslash-newline and the spaces and tabs after it are one space, also
    // inside braces (the substitution happens before the command is parsed); SNES_MiSTer
    // lists register names in braces over several lines ending in '\'
    bool continuation(std::string& out) {
        if (i_ + 1 >= s_.size() || s_[i_ + 1] != '\n')
            return false;
        ++line_;
        i_ += 2;
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t'))
            ++i_;
        out += ' ';
        return true;
    }

    bool readBraced(std::string& out) {
        int depth = 1;
        ++i_;
        while (i_ < s_.size()) {
            const char c = s_[i_];
            if (c == '\\' && continuation(out))
                continue;
            if (c == '\\' && i_ + 1 < s_.size()) {
                out += c;
                out += s_[i_ + 1];
                i_ += 2;
                continue;
            }
            if (c == '\n')
                ++line_;
            if (c == '{')
                ++depth;
            if (c == '}' && --depth == 0) {
                ++i_;
                return true;
            }
            out += c;
            ++i_;
        }
        return false;
    }

    bool readSubstitution(std::string& out, std::string& error) {
        std::size_t end;
        if (s_[i_] == '$') {
            const auto variable = scanTclVariable(s_, i_);
            if (variable.error) {
                error = variable.error;
                return false;
            }
            end = variable.end;
        }
        else {
            const auto close = matchingTclDelimiter(s_, i_);
            if (close == std::string_view::npos) {
                error = "missing close-bracket";
                return false;
            }
            end = close + 1;
        }
        // Keep nested substitutions intact, including physical line breaks.
        const auto substitution = std::string_view(s_).substr(i_, end - i_);
        out += substitution;
        line_ += static_cast<std::uint32_t>(std::ranges::count(substitution, '\n'));
        i_ = end;
        return true;
    }

    bool readQuoted(std::string& out, std::string& error) {
        ++i_;
        while (i_ < s_.size() && s_[i_] != '"') {
            if (s_[i_] == '\\' && continuation(out))
                continue;
            if (s_[i_] == '\\' && i_ + 1 < s_.size()) {
                out += s_[i_];
                out += s_[i_ + 1];
                i_ += 2;
                continue;
            }
            if (s_[i_] == '[' || s_[i_] == '$') {
                if (!readSubstitution(out, error))
                    return false;
                continue;
            }
            if (s_[i_] == '\n')
                ++line_;
            out += s_[i_++];
        }
        if (i_ >= s_.size()) {
            error = "missing close-quote";
            return false;
        }
        ++i_;
        return true;
    }

    bool readBare(std::string& out, std::string& error) {
        while (i_ < s_.size() && !tclWordSpace(s_[i_]) && s_[i_] != '\n' && s_[i_] != ';') {
            if (s_[i_] == '\\' && i_ + 1 < s_.size()) {
                if (s_[i_ + 1] == '\n')
                    break; // continuation ends the word
                out += s_[i_];
                out += s_[i_ + 1];
                i_ += 2;
                continue;
            }
            if (s_[i_] == '[' || s_[i_] == '$') {
                if (!readSubstitution(out, error))
                    return false;
                continue;
            }
            out += s_[i_++];
        }
        return true;
    }

    /// CRLF -> LF. Constraint files written on Windows end lines with CRLF;
    /// Tcl's backslash-newline continuation must still work there.
    static std::string withLf(std::string_view text) {
        std::string out;
        out.reserve(text.size());
        for (std::size_t k = 0; k < text.size(); ++k)
            if (!(text[k] == '\r' && k + 1 < text.size() && text[k + 1] == '\n'))
                out += text[k];
        return out;
    }

    std::string s_;
    std::size_t i_ = 0;
    std::uint32_t line_;
};

std::vector<std::string_view> listWords(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        if (i >= text.size())
            break;
        if (text[i] == '{') {
            int depth = 1;
            const auto start = ++i;
            while (i < text.size() && depth > 0) {
                if (text[i] == '{')
                    ++depth;
                else if (text[i] == '}' && --depth == 0)
                    break;
                ++i;
            }
            out.push_back(text.substr(start, i - start));
            ++i;
        }
        else {
            const auto start = i;
            while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
                ++i;
            out.push_back(text.substr(start, i - start));
        }
    }
    return out;
}

std::vector<std::string> splitList(std::string_view text) {
    const auto words = listWords(text);
    return {words.begin(), words.end()};
}

Value listWordValue(const Value& list, std::string_view word) {
    Value value{std::string(word), {}, false};
    const auto first = static_cast<std::size_t>(word.data() - list.text.data());
    const auto offset = std::ranges::lower_bound(list.deferredPeriods, first, {}, &DeferredPeriod::offset);
    for (auto it = offset; it != list.deferredPeriods.end() && it->offset < first + word.size(); ++it)
        value.deferredPeriods.push_back({it->offset - first, it->expression, it->unknownListShape});
    return value;
}

bool hasDeferredListShape(const Value& value) {
    if (std::ranges::none_of(value.deferredPeriods, &DeferredPeriod::unknownListShape))
        return false;
    for (const auto word : listWords(value.text)) {
        const auto start = static_cast<std::size_t>(word.data() - value.text.data());
        // A braced element can be counted even if its content is unknown.
        if (start > 0 && value.text[start - 1] == '{')
            continue;
        const auto first = std::ranges::lower_bound(value.deferredPeriods, start, {}, &DeferredPeriod::offset);
        for (auto it = first; it != value.deferredPeriods.end() && it->offset < start + word.size(); ++it)
            if (it->unknownListShape)
                return true;
    }
    return false;
}

std::optional<double> timeUnitScale(std::string_view unit) {
    if (unit == "ps")
        return 0.001;
    if (unit == "ns")
        return 1.0;
    if (unit == "us")
        return 1000.0;
    if (unit == "ms")
        return 1e6;
    return std::nullopt;
}

/// A time with an optional unit: "8", "8.0 ns", "800 ps", "125 MHz" -> ns.
std::optional<double> toNanoseconds(std::string_view s, double defaultUnitNs, bool allowFrequency = true) {
    std::string t(s);
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str())
        return std::nullopt;
    std::string unit;
    for (const char* c = end; *c; ++c)
        if (!std::isspace(static_cast<unsigned char>(*c)))
            unit += static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
    if (unit.empty())
        return v * defaultUnitNs;
    if (const auto scale = timeUnitScale(unit))
        return v * *scale;
    if (!allowFrequency || v <= 0)
        return std::nullopt;
    if (unit == "mhz")
        return 1000.0 / v;
    if (unit == "ghz")
        return 1.0 / v;
    if (unit == "khz")
        return 1e6 / v;
    return std::nullopt;
}

std::optional<double> toNumber(std::string_view s) {
    double v = 0;
    std::string tmp(s);
    char* end = nullptr;
    v = std::strtod(tmp.c_str(), &end);
    if (end == tmp.c_str() || end != tmp.c_str() + tmp.size())
        return std::nullopt;
    return v;
}

std::optional<long long> toInteger(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
        text.remove_suffix(1);
    const std::string input(text);
    char* end = nullptr;
    errno = 0;
    const auto value = std::strtoll(input.c_str(), &end, 0);
    if (errno == ERANGE || end == input.c_str() || end != input.c_str() + input.size())
        return std::nullopt;
    return value;
}

/// Quartus accepts a decimal or a quotient for angles and duty cycles.
std::optional<double> toQuartusNumber(std::string_view text) {
    const auto slash = text.find('/');
    if (slash == std::string_view::npos)
        return toNumber(text);
    const auto numerator = toNumber(text.substr(0, slash));
    const auto denominator = toNumber(text.substr(slash + 1));
    if (!numerator || !denominator || !std::isfinite(*numerator) || !std::isfinite(*denominator) || *denominator == 0)
        return std::nullopt;
    return *numerator / *denominator;
}

const std::set<std::string, std::less<>>& knownCommands() {
    static const std::set<std::string, std::less<>> cmds = {
        "set", "create_clock", "create_generated_clock", "set_time_format", "set_clock_groups", "set_input_delay", "set_output_delay", "read_xdc", "current_instance", "get_ports", "get_port", "get_pin", "get_cell", "get_net", "get_clock", "get_pins", "get_nets",
        "get_clocks", "all_clocks", "get_cells", "all_inputs", "all_outputs", "all_registers", "expr", "if",
        "foreach", "for", "while", "break", "continue", "incr", "llength", "lindex", "lappend", "puts",
        "get_property", "get_clock_info", "regexp", "list", "concat", "proc", "return", "error", "catch", "global", "unset", "source", "info",
        "file", "join", "string", "get_registers", "get_keepers",
        "get_nodes", "get_collection_size", "get_node_info", "get_object_info", "query_collection",
        "add_to_collection", "foreach_in_collection"};
    return cmds;
}

bool isUnsupportedTclCommand(std::string_view name) {
    return name == "array" || name == "switch" || name == "eval" || name == "upvar" || name == "uplevel" ||
           name == "namespace";
}

/// Unmodeled directives that can select modes or change propagation paths.
bool isUnmodeledClockConstraint(std::string_view command) {
    return command == "set_case_analysis" || command == "set_clock_sense" || command == "set_disable_timing";
}

/// Commands that are valid SDC/XDC but not used by clock analysis yet.
bool isTimingOrMiscCommand(std::string_view c) {
    static const std::set<std::string, std::less<>> cmds = {
        "set_false_path", "set_max_delay", "set_min_delay",
        "set_multicycle_path", "set_clock_uncertainty", "set_clock_latency", "set_input_jitter",
        "set_system_jitter", "set_property", "set_load",
        "set_drive", "set_driving_cell", "set_input_transition", "set_units",
        "current_design", "set_max_fanout", "set_max_transition", "set_bus_skew",
        "set_max_time_borrow", "set_propagated_clock", "set_ideal_network", "set_dont_touch",
        "set_operating_conditions", "set_wire_load_model", "group_path", "set_clock_transition",
        "create_pblock", "add_cells_to_pblock", "resize_pblock", "set_clock_gating_check", "set_data_check",
        "set_external_delay", "config_timing_pessimism", "set_assert", "set_hierarchy_separator",
        // Quartus: PLL output clocks come from the built-in PLL models
        "derive_pll_clocks", "derive_clock_uncertainty", "derive_clocks", "set_max_skew",
        "set_net_delay", "set_scc_mode", "set_annotated_delay",
        // timing reports requested in the constraints (Gowin EDA, Quartus)
        "report_timing", "report_high_fanout_nets", "report_route_congestion", "report_max_frequency",
        "report_min_pulse_width"};
    return cmds.contains(c) || isUnmodeledClockConstraint(c);
}

/// The design seen from inside one instance: names are relative to the
/// instance and -hierarchical searches below it only. Used for scoped
/// constraints (read_xdc -ref <module>, Vivado SCOPED_TO_REF) and for
/// current_instance. get_ports names the pins of `portScope` (the instance a
/// scoped file applies to), or the top-level ports when it is empty (Vivado:
/// current_instance does not change get_ports).
class ScopedResolver final : public IObjectResolver {
public:
    ScopedResolver(IObjectResolver& base, std::string scope, std::string portScope)
        : base_(base), scope_(std::move(scope)), portScope_(std::move(portScope)),
          vivadoScope_(escapedVivadoName(scope_)) {}

    std::vector<Object> ports(std::string_view pattern, bool nocase) override {
        return portScope_.empty() ? base_.ports(pattern, nocase)
                                  : base_.scopedPorts(portScope_, pattern, nocase);
    }
    std::vector<Object> pins(std::string_view pattern, bool hierarchical, bool nocase) override {
        if (hierarchical)
            return inside(base_.pins(pattern, true, nocase));
        if (!vivadoScope_.empty())
            return inside(base_.pins(vivadoScope_ + "/" + std::string(pattern), false, nocase));
        return base_.pins(scope_ + "/" + std::string(pattern), false, nocase);
    }
    std::vector<Object> nets(std::string_view pattern, bool hierarchical, bool nocase) override {
        if (hierarchical)
            return inside(base_.nets(pattern, true, nocase));
        if (!vivadoScope_.empty())
            return inside(base_.nets(vivadoScope_ + "/" + std::string(pattern), false, nocase));
        return base_.nets(scope_ + "/" + std::string(pattern), false, nocase);
    }
    std::vector<Object> cells(std::string_view pattern, bool hierarchical, bool nocase) override {
        if (hierarchical)
            return inside(base_.cells(pattern, true, nocase));
        if (!vivadoScope_.empty())
            return inside(base_.cells(vivadoScope_ + "/" + std::string(pattern), false, nocase));
        return base_.cells(scope_ + "/" + std::string(pattern), false, nocase);
    }
    std::vector<Object> cellsRegexp(std::string_view regex, bool hierarchical, bool nocase) override {
        if (hierarchical)
            return inside(base_.cellsRegexp(regex, true, nocase));
        return base_.scopedCellsRegexp(scope_, regex, nocase);
    }
    bool cellPropertyKnown(std::string_view prop) override { return base_.cellPropertyKnown(prop); }
    std::optional<std::string> cellProperty(const Object& cell, std::string_view prop) override {
        return base_.cellProperty(cell, prop);
    }
    std::vector<graph::BitRef> cellClocks(const Object& cell) override { return base_.cellClocks(cell); }
    std::vector<Object> cellBits(const Object& cell) override { return base_.cellBits(cell); }
    std::optional<std::string> blackBoxContaining(std::string_view pattern) override {
        return base_.blackBoxContaining(scope_ + "/" + std::string(pattern));
    }
    std::vector<Object> cellPins(const Object& cell) override { return base_.cellPins(cell); }
    std::vector<Object> pinNets(const Object& pin) override { return base_.pinNets(pin); }
    std::vector<Object> netPins(const Object& net) override { return base_.netPins(net); }
    std::vector<Object> portLoads(const Object& pin) override { return base_.portLoads(pin); }
#if defined(__APPLE__)
    TimingBoundary timingBoundary(const Object& pin) const override { return base_.timingBoundary(pin); }
#endif
    std::vector<Object> pinCells(const Object& pin) override { return base_.pinCells(pin); }
    std::vector<Object> quartus(std::string_view pattern, QuartusKind kind, bool nocase,
                                QuartusPinSearch search) override {
        return base_.quartus(pattern, kind, nocase, search);
    }
    bool pinPropertyKnown(std::string_view prop) override { return base_.pinPropertyKnown(prop); }
    std::optional<std::string> pinProperty(const Object& pin, std::string_view prop) override {
        return base_.pinProperty(pin, prop);
    }

private:
    std::vector<Object> inside(std::vector<Object> v) const {
        const std::string prefix = scope_ + "/";
        std::erase_if(v, [&](const Object& o) { return !o.name.starts_with(prefix); });
        return v;
    }
    IObjectResolver& base_;
    std::string scope_;
    std::string portScope_;
    std::string vivadoScope_;
};

class Interp {
public:
    Interp(IObjectResolver& resolver, ConstraintSet& out, DiagnosticSink& sink, SdcOptions options)
        : resolver_(&resolver), root_(&resolver), out_(out), sink_(sink), options_(std::move(options)) {
        out_.quartus |= options_.quartus;
    }

    /// Runs one constraint file; the interpreter state (variables,
    /// procedures) carries over to the next file. The current instance is
    /// the top during the file and is reset after it, as in Vivado.
    void runFile(std::string_view text, const std::string& fileName, bool convertedToNanoseconds = false) {
        const ScopeState saved = scopeState();
        const double previousUnit = clockTimeUnitNs_;
        if (convertedToNanoseconds)
            clockTimeUnitNs_ = 1.0;
        setScope("", "");
        file_ = fileName;
        runConstraintScript(text, fileName, canonicalConstraintPath(fromUtf8(fileName)));
        if (convertedToNanoseconds)
            clockTimeUnitNs_ = previousUnit;
        restoreScope(saved);
        reportIgnored();
    }

    void addNextpnrClocks(std::span<const NextpnrClock> clocks, const std::string& fileName) {
        file_ = fileName;
        for (const auto& clock : clocks) {
            const auto objects = root_->nextpnrNets(clock.net);
            const auto bits = root_->physicalNet(bitsOf(objects));
            if (bits.empty()) {
                diag("CON-UNMATCHED", Severity::Warning, "nextpnr clock target '" + clock.net + "' matches no net",
                     clock.line);
                continue;
            }
            if (!std::ranges::all_of(bits, [&](const auto& bit) { return bit == bits.front(); })) {
                diag("CON-NEXTPNR-TARGET", Severity::Warning,
                     "nextpnr clock target '" + clock.net + "' matches more than one physical net", clock.line);
                continue;
            }
            if (root_->drivenByLogic(bits)) {
                diag("CON-NEXTPNR-DERIVED", Severity::Info,
                     "the clock on '" + clock.net +
                         "' is derived in the design from the clock of its source; its frequency constraint is not used",
                     clock.line);
                continue;
            }
            ClockDef def;
            def.name = clock.net;
            def.periodNs = clock.periodNs;
            def.loc = {fileName, clock.line, 0};
            def.sources.push_back(bits.front());
            for (const auto& object : objects)
                def.sourceNames.push_back(object.name);
            addClock(std::move(def), clock.line);
        }
    }

    std::vector<std::string> referenceScopes(const std::string& ref) const {
        auto lowerOf = [](std::string t) {
            std::ranges::transform(t, t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return t;
        };
        std::vector<std::string> scopes;
        const std::string reference = lowerOf(ref);
        for (const auto& t : root_->topModules())
            if (lowerOf(t) == reference)
                scopes.emplace_back(); // the top itself: names as they are
        for (const auto& c : root_->cells("*", true, false)) {
            if (!c.instance)
                continue;
            const auto r = root_->cellProperty(c, "REF_NAME");
            const auto o = root_->cellProperty(c, "ORIG_REF_NAME");
            if ((r && lowerOf(*r) == reference) || (o && lowerOf(*o) == reference))
                scopes.push_back(c.name);
        }
        return scopes;
    }

    /// Runs a scoped constraint file in every instance of module `ref`, each
    /// run with its own variables. Returns the number of instances.
    std::size_t runScoped(std::string_view text, const std::string& fileName, const std::string& ref) {
        const auto scopes = referenceScopes(ref);
        if (scopes.empty()) {
            const std::string caller = file_;
            file_ = fileName;
            // a library's constraints for all its modules: noted, as Vivado does
            diag("CON-UNMATCHED", Severity::Info,
                 "scoped constraints (-ref " + ref + "): the design has no instance of '" + ref +
                     "'; the file is not applied",
                 0);
            file_ = caller;
            return 0;
        }
        runInScopes(text, fileName, scopes);
        const std::string caller = file_;
        file_ = fileName;
        reportIgnored();
        file_ = caller;
        return scopes.size();
    }

    std::vector<std::string> xdcCellScopes(const Value& selection, const std::string& ref, std::uint32_t line) {
        const auto parents = ref.empty() ? std::vector{curScope_} : referenceScopes(ref);
        const auto inScope = [](std::string_view name, std::string_view parent) {
            return parent.empty() || (name.size() > parent.size() && name.starts_with(parent) &&
                                      name[parent.size()] == '/');
        };
        const auto unmatched = [&](const std::string& message) {
            diag("CON-UNMATCHED", Severity::Warning, "read_xdc -cells: " + message, line);
            return std::vector<std::string>{};
        };
        std::vector<std::string> scopes;
        const auto add = [&](const std::string& name) {
            if (std::ranges::find(scopes, name) == scopes.end())
                scopes.push_back(name);
        };
        if (selection.hasObjects) {
            for (const auto& object : selection.objects) {
                if (object.kind != ObjectKind::Cell || !object.instance)
                    return unmatched("'" + object.name + "' is not a hierarchical instance");
                if (!ref.empty() && std::ranges::none_of(parents, [&](const auto& parent) {
                    return inScope(object.name, parent);
                }))
                    return unmatched("'" + object.name + "' is outside reference '" + ref + "'");
                add(object.name);
            }
        }
        else {
            for (const auto& name : splitList(selection.text)) {
                bool matched = false;
                for (const auto& parent : parents) {
                    const std::string path = parent.empty() ? name : parent + "/" + name;
                    std::string exactPattern;
                    for (const char c : path) {
                        if (c == '*' || c == '?' || c == '\\')
                            exactPattern += '\\';
                        exactPattern += c;
                    }
                    auto found = root_->cells(exactPattern, false, false);
                    std::erase_if(found, [&](const Object& o) { return !o.instance || !inScope(o.name, parent); });
                    if (found.size() > 1)
                        return unmatched("'" + path + "' matches more than one hierarchical instance");
                    if (!found.empty()) {
                        add(found.front().name);
                        matched = true;
                    }
                }
                if (!matched)
                    return unmatched("no hierarchical instance matches '" + name + "'" +
                                     (ref.empty() ? std::string{} : " under reference '" + ref + "'"));
            }
        }
        if (scopes.empty())
            return unmatched("no hierarchical instances selected");
        return scopes;
    }

    /// Reads XDC at the current instance, a module reference, or selected cells.
    Value readXdcCmd(const Command& cmd) {
        const Args args = parseArgs(cmd, "read_xdc", {{"-ref", true}, {"-cells", true}, {"-mode", true},
            {"-quiet", false}, {"-verbose", false}, {"-unmanaged", false}, {"-no_add", false},
            {"-quiet_diff_pairs", false}});
        if (!args.valid)
            return {};
        if (args.positional.empty() || std::ranges::any_of(args.positional, [](const auto& v) { return v.text.empty(); })) {
            diag("CON-PARSE", Severity::Error, "read_xdc: missing file name", cmd.line);
            return {};
        }
        const auto refOption = args.opts.find("-ref");
        const auto cellsOption = args.opts.find("-cells");
        const auto modeOption = args.opts.find("-mode");
        if ((refOption != args.opts.end() && refOption->second.size() != 1) ||
            (cellsOption != args.opts.end() && cellsOption->second.size() != 1)) {
            diag("CON-PARSE", Severity::Error, "read_xdc: -ref and -cells can each be specified once", cmd.line);
            return {};
        }
        if (modeOption != args.opts.end() && std::ranges::any_of(modeOption->second, [](const auto& v) {
            return v.text != "default";
        })) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning, "read_xdc: only -mode default is supported", cmd.line);
            return {};
        }
        const std::string ref = refOption == args.opts.end() ? std::string{} : refOption->second.front().text;
        if (refOption != args.opts.end() && ref.empty()) {
            diag("CON-UNMATCHED", Severity::Warning, "read_xdc -ref: no reference specified", cmd.line);
            return {};
        }
        const bool selectCells = cellsOption != args.opts.end();
        const auto scopes = selectCells ? xdcCellScopes(cellsOption->second.front(), ref, cmd.line) : std::vector{curScope_};
        if (selectCells && scopes.empty())
            return {};
        for (const auto& file : args.positional) {
            std::filesystem::path path = fromUtf8(file.text);
            if (!path.is_absolute())
                path = fromUtf8(file_).parent_path() / path;
            const auto canonical = canonicalConstraintPath(path);
            if (!canInclude(canonical, "read_xdc", cmd.line))
                continue;
            auto decoded = readSourceText(path);
            if (!decoded) {
                diag("CON-OPEN", Severity::Warning, "read_xdc: cannot read '" + file.text + "'", cmd.line);
                continue;
            }
            out_.files.push_back(canonical);
            const auto name = toUtf8(canonical);
            if (!selectCells && !ref.empty())
                runScoped(decoded->utf8, name, ref);
            else
                runInScopes(decoded->utf8, name, scopes, selectCells);
        }
        return {};
    }

    /// current_instance [-quiet] [<instance>]: sets the instance that names
    /// are relative to. No instance: back to the top (of a scoped file: its
    /// instance); "..": one level up; "." or an empty name: unchanged.
    /// Returns the current instance (relative to the top).
    Value currentInstanceCmd(const Command& cmd) {
        std::optional<Value> arg;
        for (std::size_t i = 1; i < cmd.words.size(); ++i) {
            const std::string w = cmd.words[i].raw;
            if (w == "-quiet" || w == "-verbose")
                continue;
            if (arg) {
                diag("CON-PARSE", Severity::Error, "current_instance: more than one instance given", cmd.line);
                return {};
            }
            arg = subst(cmd.words[i], cmd.line);
        }
        if (!arg) {
            setScope(fileScope_, fileScope_);
            return relativeScopeValue();
        }
        if (rejectDeferredOperand(*arg, "current_instance", "the instance name", cmd.line))
            return deferredPeriodValue();
        std::string target;
        if (arg->hasObjects) {
            if (arg->objects.size() != 1 || arg->objects.front().kind != ObjectKind::Cell ||
                !arg->objects.front().instance) {
                diag("CON-UNMATCHED", Severity::Warning,
                     "current_instance: expected one hierarchical instance (got " +
                         std::to_string(arg->objects.size()) + " object(s)); the current instance is unchanged",
                     cmd.line);
                return relativeScopeValue();
            }
            target = arg->objects.front().name;
        }
        else {
            std::string scope = curScope_;
            for (const auto& part : splitPath(arg->text)) {
                if (part == ".")
                    continue;
                if (part == "..") {
                    if (scope == fileScope_) {
                        diag("CON-UNMATCHED", Severity::Warning,
                             "current_instance: '..' goes above the top" +
                                 (fileScope_.empty() ? std::string() : " of the scoped instance '" + fileScope_ + "'") +
                                 "; the current instance is unchanged",
                             cmd.line);
                        return relativeScopeValue();
                    }
                    const auto slash = scope.rfind('/');
                    scope = slash == std::string::npos ? std::string() : scope.substr(0, slash);
                    continue;
                }
                scope = scope.empty() ? part : scope + "/" + part;
            }
            if (scope != curScope_ && !scope.empty()) {
                // the name must be one hierarchical instance (a pattern may name it)
                std::vector<Object> found;
                for (auto& c : root_->cells(scope, false, false))
                    if (c.instance)
                        found.push_back(std::move(c));
                if (found.size() != 1) {
                    diag("CON-UNMATCHED", Severity::Warning,
                         "current_instance: " +
                             (found.empty() ? "no hierarchical instance '" + arg->text + "'"
                                            : "'" + arg->text + "' matches " + std::to_string(found.size()) +
                                                  " instances") +
                             "; the current instance is unchanged",
                         cmd.line);
                    return relativeScopeValue();
                }
                scope = found.front().name;
            }
            target = scope;
        }
        if (!fileScope_.empty() && target != fileScope_ && !target.starts_with(fileScope_ + "/")) {
            diag("CON-UNMATCHED", Severity::Warning,
                 "current_instance: '" + target + "' is outside the scoped instance '" + fileScope_ +
                     "'; the current instance is unchanged",
                 cmd.line);
            return relativeScopeValue();
        }
        setScope(fileScope_, target);
        return relativeScopeValue();
    }

    struct ScopeState {
        std::string fileScope, curScope;
    };
    ScopeState scopeState() const { return {fileScope_, curScope_}; }
    void restoreScope(const ScopeState& st) { setScope(st.fileScope, st.curScope); }

    /// Makes `cur` the current instance in a file scoped to `file` ("" = top).
    void setScope(const std::string& file, const std::string& cur) {
        fileScope_ = file;
        curScope_ = cur;
        if (cur.empty()) {
            resolver_ = root_;
            return;
        }
        auto& r = scoped_[{cur, file}]; // kept: objects of earlier commands may refer to it
        if (!r)
            r = std::make_unique<ScopedResolver>(*root_, cur, file);
        resolver_ = r.get();
    }

    /// Runs a file once per scope ("" = the top); `freshVars`: each run with
    /// its own Tcl variables (scoped constraints).
    void runInScopes(std::string_view text, const std::string& fileName, const std::vector<std::string>& scopes,
                     bool freshVars = true) {
        const ScopeState saved = scopeState();
        auto frames = freshVars ? std::move(frames_) : std::vector<Frame>{};
        const auto canonical = canonicalConstraintPath(fromUtf8(fileName));
        for (const auto& scope : scopes) {
            setScope(scope, scope);
            if (freshVars)
                frames_ = std::vector<Frame>(1);
            runConstraintScript(text, fileName, canonical);
        }
        if (freshVars)
            frames_ = std::move(frames);
        restoreScope(saved);
    }

    /// The current instance relative to the top (of a scoped file: to its instance).
    Value relativeScopeValue() const {
        Value v;
        if (curScope_ == fileScope_)
            return v;
        v.text = fileScope_.empty() ? curScope_ : curScope_.substr(fileScope_.size() + 1);
        return v;
    }
    static std::vector<std::string> splitPath(const std::string& path) {
        std::vector<std::string> parts;
        std::string cur;
        for (const char c : path) {
            if (c == '/') {
                if (!cur.empty())
                    parts.push_back(std::move(cur));
                cur.clear();
                continue;
            }
            cur += c;
        }
        if (!cur.empty())
            parts.push_back(std::move(cur));
        return parts;
    }

    static std::filesystem::path canonicalConstraintPath(const std::filesystem::path& path) {
        std::error_code error;
        const auto canonical = std::filesystem::weakly_canonical(path, error);
        return error ? path.lexically_normal() : canonical;
    }

    bool canInclude(const std::filesystem::path& path, std::string_view command, std::uint32_t line) {
        const auto start = std::ranges::find(activeConstraintFiles_, path);
        const bool cycle = start != activeConstraintFiles_.end();
        if (!cycle && activeConstraintFiles_.size() <= kMaxIncludeDepth)
            return true;
        std::vector<std::string> chain;
        for (auto it = cycle ? start : activeConstraintFiles_.begin(); it != activeConstraintFiles_.end(); ++it)
            chain.push_back(toUtf8(*it));
        chain.push_back(toUtf8(path));
        const std::string reason = cycle ? "constraint file inclusion cycle" :
            "constraint file nesting exceeds " + std::to_string(kMaxIncludeDepth) + " nested imports";
        sink_.report({cycle ? "CON-INCLUDE-CYCLE" : "CON-INCLUDE-DEPTH", Severity::Error,
                      std::string(command) + ": " + reason + " at '" + toUtf8(path) + "'",
                      {file_, line, 0}, std::move(chain)});
        return false;
    }

    Value runConstraintScript(std::string_view text, const std::string& fileName, const std::filesystem::path& path,
                              bool sourced = false) {
        activeConstraintFiles_.push_back(path);
        // Procedures change the diagnostic file without opening another file.
        // Keep the active include stack separate from the diagnostic location.
        struct Restore {
            std::vector<std::filesystem::path>& files;
            std::string& file;
            std::string caller;
            ~Restore() {
                files.pop_back();
                file = std::move(caller);
            }
        } restore{activeConstraintFiles_, file_, std::exchange(file_, fileName)};
        try {
            return runScript(text, 1);
        }
        catch (TclCompletion& completion) {
            if (consumeReturnLevel(completion))
                return std::move(completion.value);
            if (sourced)
                throw;
            sink_.report({"CON-TCL-SCRIPT-ERROR", Severity::Error, completionError(completion),
                          {completion.file, completion.line, 0}, {}});
            return failedCommandValue();
        }
#ifdef OPENCDC_HAS_TCL_REGEXP
        catch (const UnresolvedTclSwitch&) {
            if (sourced)
                throw;
            // Independent constraint files can still establish their own state.
            // Previously known values and procedures may have changed in the missing branch.
            for (auto& frame : frames_) {
                frame.vars.clear();
                frame.unresolvedBindings = true;
            }
            procs_.clear();
            return failedCommandValue();
        }
#endif
    }

    bool failedSubstitutionSince(std::size_t failures) const {
        return substitutingCommand_ && commandValueFailures_ != failures;
    }

    Value runScript(std::string_view text, std::uint32_t firstLine, bool commandSubstitution = false) {
        // Procedures and nested scripts still run within the original substitution.
        struct RestoreSubstitution {
            bool& active;
            bool previous;
            ~RestoreSubstitution() { active = previous; }
        } restore{substitutingCommand_, std::exchange(substitutingCommand_, substitutingCommand_ || commandSubstitution)};
        Tokenizer tok(text, firstLine);
        Command cmd;
        Value last;
        bool skipGroupFragment = false;
        const auto failuresBefore = commandValueFailures_;
        for (;;) {
            if (options_.cancellation)
                options_.cancellation->checkpoint();
            std::string error;
            if (!tok.next(cmd, error))
                break;
            if (!error.empty()) {
                diag("CON-PARSE", Severity::Error, error, cmd.line);
                if (substitutingCommand_)
                    return deferredTclValue();
                break;
            }
            if (skipGroupFragment) {
                skipGroupFragment = tok.nextLineStartsWith("-group");
                continue;
            }
            if (std::ranges::any_of(cmd.words, &Word::expand)) {
                auto expanded = expandArguments(cmd);
                if (!expanded) {
                    if (failedSubstitutionSince(failuresBefore))
                        return deferredTclValue();
                    last = deferredTclValue();
                    continue;
                }
                if (expanded->words.empty()) {
                    // Tcl keeps the prior result for a command expanded away
                    // at parse time. Runtime substitutions instead yield empty.
                    if (std::ranges::any_of(cmd.words, [](const Word& word) {
                            return word.expand && word.kind != Word::Kind::Braced &&
                                   word.raw.find_first_of("$[\\") != std::string::npos;
                        }))
                        last = {};
                    continue;
                }
                cmd = std::move(*expanded);
            }
            if (!cmd.words.empty()) {
                // Applying only the first line could declare a lone group
                // asynchronous or exclusive to every other clock.
                if (cmd.words.front().raw == "set_clock_groups" && !procs_.contains("-group") &&
                    tok.nextLineStartsWith("-group")) {
                    out_.hasSkippedClockGroups = true;
                    diag("CON-CLOCK-GROUP-CONTINUATION", Severity::Warning,
                         "set_clock_groups was skipped because a standalone -group follows it. Put the groups on one "
                         "line or add a backslash immediately before each continued newline",
                         cmd.line);
                    skipGroupFragment = true;
                    last = {};
                    continue;
                }
                last = exec(cmd);
                // A later command must not supply a value for a failed substitution.
                if (failedSubstitutionSince(failuresBefore))
                    return deferredTclValue();
            }
        }
        return last;
    }

    void reportIgnored() {
        if (ignored_.empty())
            return;
        std::string list;
        for (const auto& [name, count] : ignored_) {
            out_.ignoredCommands[name] += count;
            if (!list.empty())
                list += ", ";
            list += name + " x" + std::to_string(count);
        }
        diag("CON-IGNORED", Severity::Info,
             "commands not used by clock analysis (recorded, not applied): " + list, 0);
        ignored_.clear();
    }

private:
    void diag(const std::string& code, Severity sev, const std::string& msg, std::uint32_t line) {
        if (code == "CON-UNMATCHED")
            ++unmatchedCount_;
        // An invalid command cannot supply the result of a Tcl substitution.
        if ((substitutingCommand_ && code == "CON-PARSE") ||
            (catchingTcl_ && (code.starts_with("CON-TCL-DEFERRED-") || code == "CON-UNSUPPORTED-COMMAND" ||
                             code == "CON-UNSUPPORTED-OPTION" || code == "CON-UNKNOWN-OPTION" ||
                             code == "CON-CLOCK-GROUP-CONTINUATION")))
            ++commandValueFailures_;
        // commands given -quiet ignore their errors (Vivado): warnings become notes
        if (quiet_ && sev == Severity::Warning)
            sink_.report({code, Severity::Info, msg + " (command given -quiet)", {file_, line, 0}, {}});
        else
            sink_.report({code, sev, msg, {file_, line, 0}, {}});
    }

    Value subst(const Word& w, std::uint32_t line) {
        if (w.prepared)
            return *w.prepared;
        if (w.kind == Word::Kind::Braced || w.kind == Word::Kind::Prepared)
            return Value{w.raw, {}, false};
        return substText(w.raw, w.line ? w.line : line, 0);
    }

    Value substVariable(const TclVariable& variable, std::uint32_t line, std::size_t indexDepth) {
        if (variable.error) {
            diag("CON-PARSE", Severity::Error, variable.error, line);
            return failedCommandValue();
        }
        std::string name(variable.name);
        if (variable.index) {
            if (indexDepth == 64) {
                diag("CON-PARSE", Severity::Error, "too many nested Tcl array indices", line);
                return failedCommandValue();
            }
            const auto failuresBefore = commandValueFailures_;
            const auto index = clockText(substText(*variable.index, line, indexDepth + 1), "Tcl array index", line);
            if (commandValueFailures_ != failuresBefore)
                return deferredTclValue();
            if (rejectDeferredOperand(index, "Tcl variable", "the array index", line))
                return failedCommandValue();
            name += '(';
            name += index.text;
            name += ')';
        }
        return readVariableName(name, line);
    }

    Value substText(std::string_view raw, std::uint32_t line, std::size_t indexDepth) {
        // A word that is exactly one command substitution keeps its objects.
        if (raw.size() >= 2 && raw.front() == '[' && raw.back() == ']' &&
            matchingTclDelimiter(raw, 0) == raw.size() - 1) {
            const auto inner = raw.substr(1, raw.size() - 2);
            if (indexDepth || looksLikeCommand(inner, true))
                return runScript(inner, line, true);
        }
        Value v;
        bool substituted = false;
        bool renderedClocks = false;
        const auto appendText = [&](Value piece) {
            if (hasClockObjects(piece)) {
                renderedClocks = true;
                piece = clockText(std::move(piece), "Tcl string interpolation", line);
            }
            v.fitterJtagTck = !substituted && piece.fitterJtagTck;
            v.returnOptions = substituted ? std::nullopt : piece.returnOptions;
            v.hasLiteralListItems |= piece.hasLiteralListItems;
            appendValueText(v, piece);
            if (!substituted)
                v.listElements = piece.listElements;
            if (piece.hasObjects) {
                v.objects.insert(v.objects.end(), piece.objects.begin(), piece.objects.end());
                v.hasObjects = true;
            }
            substituted = true;
        };
        bool literal = false; // text besides substitutions: the word is a plain string
        for (std::size_t i = 0; i < raw.size(); ++i) {
            const char c = raw[i];
            if (c == '\\' && i + 1 < raw.size()) {
                const char n = raw[++i];
                if (n == '\n') {
                    ++line;
                    while (i + 1 < raw.size() && (raw[i + 1] == ' ' || raw[i + 1] == '\t'))
                        ++i;
                    v.text += ' ';
                }
                else
                    v.text += n == 'n' ? '\n' : n == 't' ? '\t' : n;
                literal = true;
                continue;
            }
            if (c == '$') {
                const auto variable = scanTclVariable(raw, i);
                if (variable.error || variable.end != i + 1) {
                    const auto failuresBefore = commandValueFailures_;
                    auto value = substVariable(variable, line, indexDepth);
                    if (commandValueFailures_ != failuresBefore)
                        return deferredTclValue();
                    if (i == 0 && variable.end == raw.size())
                        return value;
                    appendText(std::move(value));
                    line += static_cast<std::uint32_t>(std::ranges::count(raw.substr(i, variable.end - i), '\n'));
                    i = variable.end - 1;
                    continue;
                }
            }
            if (c == '[') {
                const auto close = matchingTclDelimiter(raw, i);
                if (close != std::string::npos) {
                    const auto inner = raw.substr(i + 1, close - i - 1);
                    if (indexDepth || looksLikeCommand(inner, false)) {
                        const auto failuresBefore = commandValueFailures_;
                        Value r = runScript(inner, line, true);
                        if (commandValueFailures_ != failuresBefore)
                            return deferredTclValue();
                        appendText(std::move(r));
                        line += static_cast<std::uint32_t>(std::ranges::count(inner, '\n'));
                        i = close;
                        continue;
                    }
                }
                // Not a command (e.g. data[3], bus[*]): keep literally.
            }
            v.text += c;
            if (c == '\n')
                ++line;
            literal = true;
        }
        if ((literal || renderedClocks) && v.hasObjects) {
            // A word built from object names no longer carries object identity.
            v.objects.clear();
            v.hasObjects = false;
            v.fitterJtagTck = false;
        }
        if (literal || renderedClocks) {
            v.returnOptions.reset();
            v.listElements.reset();
        }
        return v;
    }

    bool looksLikeCommand(std::string_view inner, bool wholeWord) const {
        constexpr std::string_view whitespace = " \t\r\n";
        const auto start = inner.find_first_not_of(whitespace);
        if (start == std::string_view::npos)
            return false;
        inner = inner.substr(start, inner.find_last_not_of(whitespace) - start + 1);
        if (argumentExpansion(inner, 0))
            return true;
        const auto end = inner.find_first_of(" \t\r\n;");
        const auto name = inner.substr(0, end);
        if (knownCommands().contains(name) || isUnsupportedTclCommand(name) || isTimingOrMiscCommand(name) ||
            procs_.contains(std::string(name)))
            return true;

        // The SDC subset also accepts raw HDL selectors, such as bus[3] and bus[*].
        // A command with arguments or a standalone identifier cannot be a bit selector.
        const char first = inner.front();
        if (first == '$' || first == '[' || first == '#' || first == ';' ||
            inner.starts_with("//") || inner.starts_with("\\\n"))
            return true;
        const bool identifierStart = std::isalpha(static_cast<unsigned char>(first)) || first == '_' || first == ':';
        const bool identifier = identifierStart && std::ranges::all_of(name, [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == ':';
        });
        return (end != std::string_view::npos && (identifierStart || first == '"' || first == '{')) ||
               (wholeWord && (identifier || first == '"' || first == '{'));
    }

    static Word preparedWord(Value value, std::uint32_t line) {
        if (value.hasObjects || !value.deferredPeriods.empty() || value.fitterJtagTck ||
            value.hasLiteralListItems || value.returnOptions || value.listElements)
            return {Word::Kind::Prepared, value.text, line, false, std::make_shared<Value>(std::move(value))};
        return {Word::Kind::Prepared, std::move(value.text), line};
    }

    std::optional<Command> expandArguments(const Command& cmd) {
        Command expanded{{}, cmd.line};
        const auto failuresBefore = commandValueFailures_;
        for (const auto& word : cmd.words) {
            auto value = subst(word, cmd.line);
            if (commandValueFailures_ != failuresBefore)
                return std::nullopt;
            if (!word.expand) {
                expanded.words.push_back(preparedWord(std::move(value), word.line));
                continue;
            }
            if (value.listElements) {
                for (const auto& item : *value.listElements)
                    expanded.words.push_back(preparedWord(item, word.line));
                continue;
            }
#ifdef OPENCDC_HAS_TCL_REGEXP
            if (!value.hasObjects && value.deferredPeriods.empty()) {
                auto list = parseTclList(value.text);
                if (!list.error.empty())
                    scriptError(list.error, word.line);
                for (auto& element : list.words)
                    expanded.words.push_back(preparedWord(Value{std::move(element), {}, false}, word.line));
                continue;
            }
#endif
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 "Tcl argument expansion requires a list with known element boundaries", word.line);
            failedCommandValue();
            return std::nullopt;
        }
        return expanded;
    }

    struct Args {
        std::map<std::string, std::vector<Value>> opts;
        std::set<std::string> flags;
        std::vector<Value> positional;
        bool valid = true;
        bool deferredOperand = false;
    };

    static bool optionWord(const Word& w) {
        if ((w.kind != Word::Kind::Bare && w.kind != Word::Kind::Prepared) ||
            (w.prepared && w.prepared->hasObjects) || w.raw.size() <= 1 || w.raw.front() != '-')
            return false;
        const std::size_t digit = w.raw[1] == '.' ? 2 : 1;
        return digit == w.raw.size() || !std::isdigit(static_cast<unsigned char>(w.raw[digit]));
    }

    static bool keyword(const Word& word, std::string_view text) {
        return (word.kind == Word::Kind::Bare || word.kind == Word::Kind::Prepared) && word.raw == text;
    }

    using ArgSpec = std::map<std::string, bool, std::less<>>;

    static ArgSpec::const_iterator findOption(const ArgSpec& spec, std::string_view opt) {
        if (opt == "-hier")
            opt = "-hierarchical";
        if (const auto exact = spec.find(opt); exact != spec.end())
            return exact;

        // Tcl commands accept a unique prefix of an option (-of for -of_objects).
        const auto first = spec.lower_bound(opt);
        if (first == spec.end() || !first->first.starts_with(opt))
            return spec.end();
        const auto next = std::next(first);
        return next == spec.end() || !next->first.starts_with(opt) ? first : spec.end();
    }

    bool rejectDeferredOperand(const Value& value, std::string_view command, std::string_view operand,
                               std::uint32_t line) {
        if (value.deferredPeriods.empty())
            return false;
        // A best-effort query cannot turn a placeholder into a selected endpoint.
        sink_.report({"CON-TCL-DEFERRED-OPERAND", Severity::Warning,
                      std::string(command) + " cannot use " + std::string(operand) +
                          " while it depends on an unresolved constraint value",
                      {file_, line, 0}, {}});
        return true;
    }

    bool rejectMixedCollection(const Value& value, std::string_view command, std::uint32_t line) {
        if (!value.hasObjects || !value.hasLiteralListItems)
            return false;
        diag(kTclClockCollectionCode, Severity::Warning,
             std::string(command) + ": a collection contains non-object list elements", line);
        return true;
    }

    bool rejectMixedOperands(std::span<const Value> values, std::string_view command, std::uint32_t line) {
        return std::ranges::any_of(values, [&](const Value& value) {
            return rejectMixedCollection(value, command, line);
        });
    }

    static bool isDeferredDelay(const Value& value) {
        return !value.hasObjects && !value.deferredPeriods.empty() && value.text == "nan";
    }

    /// spec: option -> takes a value.
    using ArgOrder = std::vector<std::pair<std::string, std::size_t>>;

    Args parseArgs(const Command& cmd, const std::string& name, const ArgSpec& spec, bool acceptsDeferredDelay = false,
                   ArgOrder* order = nullptr) {
        Args a;
        const auto failuresBefore = commandValueFailures_;
        const auto checkOperand = [&](const Value& value, std::string_view operand) {
            if (!a.deferredOperand && rejectDeferredOperand(value, name, operand, cmd.line)) {
                a.valid = false;
                a.deferredOperand = true;
            }
        };
        for (std::size_t i = 1; i < cmd.words.size(); ++i) {
            const Word& w = cmd.words[i];
            if (optionWord(w)) {
                const auto it = findOption(spec, w.raw);
                if (it == spec.end()) {
                    a.valid = false;
                    // Most options take a value: skip it too unless it is another option.
                    const bool nextIsValue = i + 1 < cmd.words.size() &&
                                             !((cmd.words[i + 1].kind == Word::Kind::Bare ||
                                                cmd.words[i + 1].kind == Word::Kind::Prepared) &&
                                               cmd.words[i + 1].raw.starts_with('-'));
                    diag("CON-UNKNOWN-OPTION", Severity::Warning,
                         name + ": unknown option '" + w.raw + "' ignored" +
                             (nextIsValue ? " (together with its value '" + cmd.words[i + 1].raw + "')" : ""),
                         cmd.line);
                    if (nextIsValue)
                        ++i;
                    continue;
                }
                const auto& [opt, takesValue] = *it;
                if (takesValue) {
                    if (i + 1 >= cmd.words.size() ||
                        (optionWord(cmd.words[i + 1]) && !toNumber(cmd.words[i + 1].raw))) {
                        a.valid = false;
                        diag("CON-PARSE", Severity::Error, name + ": option " + opt + " requires a value", cmd.line);
                        continue;
                    }
                    auto value = subst(cmd.words[++i], cmd.line);
                    if (commandValueFailures_ != failuresBefore) {
                        checkOperand(value, opt);
                        a.valid = false;
                        return a;
                    }
                    if (opt != "-comment" && !(name == "set_clock_groups" && opt == "-name"))
                        checkOperand(value, opt);
                    auto& values = a.opts[opt];
                    if (order)
                        order->emplace_back(opt, values.size());
                    values.push_back(std::move(value));
                }
                else {
                    a.flags.insert(opt);
                }
                continue;
            }
            auto value = subst(w, cmd.line);
            if (commandValueFailures_ != failuresBefore) {
                checkOperand(value, "positional operand " + std::to_string(a.positional.size() + 1));
                a.valid = false;
                return a;
            }
            if (!value.deferredPeriods.empty() &&
                !(acceptsDeferredDelay && a.positional.empty() && isDeferredDelay(value)))
                checkOperand(value, "positional operand " + std::to_string(a.positional.size() + 1));
            a.positional.push_back(std::move(value));
        }
        return a;
    }

    std::optional<std::vector<Object>> objectsOf(const Value& v, const Command& cmd, const std::string& ctx) {
        if (rejectMixedCollection(v, ctx, cmd.line))
            return std::nullopt;
        if (v.hasObjects)
            return v.objects;
        // Plain names: search ports, then pins, then nets (Synopsys behaviour).
        std::vector<Object> out;
        for (const auto& pat : splitList(v.text)) {
            auto r = resolver_->ports(pat, false);
            if (r.empty())
                r = resolver_->pins(pat, false, false);
            if (r.empty())
                r = resolver_->nets(pat, false, false);
            if (r.empty() && pat.find('|') != std::string::npos) // a Quartus name
                r = resolver_->quartus(pat, QuartusKind::Pins, false);
            if (r.empty()) {
                if (isFitterJtagPort(pat))
                    unmatched(ctx, pat, cmd.line);
                else
                    diag("CON-UNMATCHED", Severity::Warning, ctx + ": no port, pin or net matches '" + pat + "'", cmd.line);
            }
            out.insert(out.end(), r.begin(), r.end());
        }
        return out;
    }

    Value objectsValue(std::vector<Object> objs) {
        Value v;
        for (const auto& o : objs) {
            if (!v.text.empty())
                v.text += ' ';
            v.text += o.name;
        }
        v.objects = std::move(objs);
        v.hasObjects = true;
        return v;
    }

    enum class FilterObject { Cell, Pin, Port, Net };

    void expandPortBits(std::vector<Object>& ports) {
        std::vector<Object> expanded;
        std::unordered_set<BitRef, graph::BitRefHash> seen;
        for (const auto& port : ports)
            for (auto& bit : root_->portBits(port))
                if (!bit.bits.empty() && seen.insert(bit.bits.front()).second)
                    expanded.push_back(std::move(bit));
        ports = std::move(expanded);
    }

    Args allObjectArgs(const Command& cmd, const std::string& name) {
        auto args = parseArgs(cmd, name, {{"-quiet", false}, {"-verbose", false}});
        if (args.valid && !args.positional.empty()) {
            diag("CON-PARSE", Severity::Error, name + ": unexpected positional argument", cmd.line);
            args.valid = false;
        }
        return args;
    }

    Value allClocks(const Command& cmd, const std::string& name) {
        const auto args = allObjectArgs(cmd, name);
        if (!args.valid)
            return deferredTclValue();
        std::vector<Object> clocks;
        clocks.reserve(out_.clocks.size());
        for (const auto& clock : out_.clocks)
            clocks.push_back(exactClockObject(clock.name, {}, clock.declarationId));
        return objectsValue(std::move(clocks));
    }

    Value allPorts(const Command& cmd, const std::string& name, ir::PortDir direction) {
        const auto args = allObjectArgs(cmd, name);
        if (!args.valid)
            return deferredTclValue();
        auto ports = curScope_.empty() || out_.quartus ? root_->ports("*", false)
                                                       : root_->scopedPorts(curScope_, "*", false);
        std::erase_if(ports, [&](const Object& o) {
            return o.direction != direction && o.direction != ir::PortDir::InOut;
        });
        return objectsValue(std::move(ports));
    }

    class ClockEvidenceBuilder {
    public:
        void add(const TclClockEvidenceRef& evidence) {
            if (!evidence || evidence == original_)
                return;
            if (!original_ && !merged_) {
                original_ = evidence;
                return;
            }
            auto& result = writable();
            if (!result.properties)
                result.properties = evidence->properties;
            else if (evidence->properties && result.properties != evidence->properties &&
                     *result.properties != *evidence->properties) {
                auto common = std::make_shared<TclClockProperties>(*result.properties);
                std::erase_if(*common, [&](const auto& entry) {
                    const auto match = evidence->properties->find(entry.first);
                    return match == evidence->properties->end() || match->second != entry.second;
                });
                result.properties = std::move(common);
            }
            for (const auto& bit : evidence->endpoints)
                if (seen_.insert(bit).second)
                    result.endpoints.push_back(bit);
        }

        void addEndpoint(const BitRef& bit) {
            auto& result = writable();
            if (seen_.insert(bit).second)
                result.endpoints.push_back(bit);
        }

        [[nodiscard]] TclClockEvidenceRef snapshot() const { return merged_ ? merged_ : original_; }

    private:
        TclClockEvidence& writable() {
            if (!merged_) {
                merged_ = original_ ? std::make_shared<TclClockEvidence>(*original_)
                                    : std::make_shared<TclClockEvidence>();
                seen_.insert(merged_->endpoints.begin(), merged_->endpoints.end());
            }
            return *merged_;
        }

        TclClockEvidenceRef original_;
        std::shared_ptr<TclClockEvidence> merged_;
        std::unordered_set<BitRef, graph::BitRefHash> seen_;
    };

    using DeclaredClockEvidence = std::unordered_map<const ClockDef*, ClockEvidenceBuilder>;

    static TclClockEvidenceRef evidenceFor(const DeclaredClockEvidence& evidence, const ClockDef* clock) {
        const auto found = evidence.find(clock);
        return found == evidence.end() ? nullptr : found->second.snapshot();
    }

    std::optional<std::vector<TclClockMember>> captureClockMembers(const Object& selector) {
        if (selector.clockMembers)
            return *selector.clockMembers;
        if (selector.clockSource.valid() || selector.clockDeclarationId != 0)
            return std::vector<TclClockMember>{{selector.name, selector.clockSource, selector.clockDeclarationId,
                                                selector.clockEvidence}};
        std::vector<const ClockDef*> clocks;
        DeclaredClockEvidence evidence;
        if (!selectDeclaredClocks(selector, clocks, true, &evidence))
            return modeledClockMembers(selector);
        std::vector<TclClockMember> members;
        members.reserve(clocks.size());
        for (const auto* clock : clocks)
            members.push_back({clock->name, {}, clock->declarationId, evidenceFor(evidence, clock)});
        return members;
    }

    void captureDeferredClockSeeds(Object& selector) {
        auto query = std::make_shared<ClockQuery>(*selector.clockQuery);
        const auto retain = [&](Object seed) {
            if (!seed.clockMembers && (seed.clockDeclarationLimit || seed.physicalClockSelection || seed.clockQuery))
                if (auto members = captureClockMembers(seed))
                    seed.clockMembers = std::make_shared<const std::vector<TclClockMember>>(std::move(*members));
            query->candidates.push_back(std::move(seed));
        };
        auto candidates = std::exchange(query->candidates, {});
        for (auto& candidate : candidates) {
            if (candidate.bits.empty() || candidate.clockMembers) {
                retain(std::move(candidate));
                continue;
            }
            // A filter or generated-clock expansion may need the final model.
            // Pin each already confirmed endpoint before a later constraint changes it.
            for (const auto& bit : candidate.bits) {
                Object seed{ObjectKind::Clock, candidate.name, {bit}};
                seed.physicalClockSelection = true;
                retain(std::move(seed));
            }
        }
        if (query->nameMatches) {
            Object seed{ObjectKind::Clock, selector.name, {}};
            auto nameQuery = std::make_shared<ClockQuery>();
            nameQuery->nameMatches = std::exchange(query->nameMatches, {});
            seed.clockQuery = std::move(nameQuery);
            retain(std::move(seed));
        }
        selector.clockQuery = std::move(query);
    }

    Value clockCollectionValue(std::vector<Object> selectors) {
        std::vector<Object> kept;
        std::unordered_map<std::string, TclClockMember*> selected;
        std::unordered_map<TclClockMember*, ClockEvidenceBuilder> combined;
        for (auto& selector : selectors) {
            selector.physicalClockSelection = !selector.bits.empty() || selector.clockSource.valid() || selector.clockEvidence ||
                (selector.clockQuery && std::ranges::any_of(selector.clockQuery->candidates,
                    [](const Object& candidate) {
                        return !candidate.bits.empty() || candidate.clockSource.valid() || candidate.physicalClockSelection;
                    }));
            auto members = captureClockMembers(selector);
            if (!members) {
                if (selector.clockQuery)
                    captureDeferredClockSeeds(selector);
                kept.push_back(std::move(selector));
                continue;
            }
            auto snapshot = std::make_shared<std::vector<TclClockMember>>();
            snapshot->reserve(members->size());
            bool redundant = selector.physicalClockSelection && !members->empty();
            for (auto& member : *members) {
                const auto [it, inserted] = selected.try_emplace(member.name, nullptr);
                if (inserted) {
                    it->second = &snapshot->emplace_back(std::move(member));
                    redundant = false;
                }
                else if (auto& first = *it->second; first.source == member.source && first.declarationId == member.declarationId) {
                    if (member.evidence) {
                        auto [entry, fresh] = combined.try_emplace(&first);
                        if (fresh)
                            entry->second.add(first.evidence);
                        entry->second.add(member.evidence);
                    }
                }
                else {
                    snapshot->push_back(std::move(member));
                    redundant = false;
                }
            }
            // This query matched and all its members were already retained. An empty
            // selector here would instead be diagnosed as an unmatched query.
            if (redundant)
                continue;
            selector.clockMembers = std::move(snapshot);
            kept.push_back(std::move(selector));
        }
        for (const auto& [member, evidence] : combined)
            member->evidence = evidence.snapshot();
        return objectsValue(std::move(kept));
    }

    Value clockSelection(const Command& cmd, const Args& a) {
        const bool regexp = a.flags.contains("-regexp");
        const bool nocase = a.flags.contains("-nocase");
        const auto declarationLimit = out_.lastClockDeclarationId;
        std::vector<Object> clocks;
        std::vector<std::regex> patterns;
        std::vector<std::string> insensitiveGlobs;
        if (const auto objects = a.opts.find("-of_objects"); objects != a.opts.end()) {
            if (!a.positional.empty()) {
                diag("CON-PARSE", Severity::Error, "get_clocks: -of_objects cannot be combined with patterns", cmd.line);
                return deferredTclValue();
            }
            const auto hash = [](const std::vector<BitRef>& bits) {
                std::size_t seed = bits.size();
                for (const auto& bit : bits)
                    seed ^= graph::BitRefHash{}(bit) + 0x9e3779b9U + (seed << 6) + (seed >> 2);
                return seed;
            };
            std::unordered_set<std::vector<BitRef>, decltype(hash)> seen;
            for (const auto& ov : objects->second) {
                auto selected = objectsOf(ov, cmd, "get_clocks -of_objects");
                if (!selected)
                    return deferredTclValue();
                for (auto& o : *selected) {
                    if (o.kind == ObjectKind::Clock) {
                        diag(kTclClockCollectionCode, Severity::Warning,
                             "get_clocks: -of_objects requires physical design objects", cmd.line);
                        return deferredTclValue();
                    }
                    auto bits = o.kind == ObjectKind::Cell ? resolver_->cellClocks(o) : std::move(o.bits);
                    if (bits.empty() || !seen.insert(bits).second)
                        continue;
                    clocks.push_back({ObjectKind::Clock, "-of_objects " + o.name, std::move(bits)});
                }
            }
        }
        else {
            if (rejectMixedOperands(a.positional, "get_clocks", cmd.line))
                return deferredTclValue();
            const auto flags = nocase ? std::regex::ECMAScript | std::regex::icase : std::regex::ECMAScript;
            auto addPattern = [&](const std::string& pattern) {
                if (regexp)
                    patterns.emplace_back(pattern, flags);
                else if (nocase)
                    insensitiveGlobs.push_back(pattern);
                else {
                    Object selector{ObjectKind::Clock, pattern, {}};
                    selector.clockDeclarationLimit = declarationLimit;
                    clocks.push_back(std::move(selector));
                }
            };
            try {
                if (a.positional.empty())
                    addPattern(regexp ? ".*" : "*");
                for (const auto& pv : a.positional) {
                    if (pv.hasObjects) {
                        for (const auto& o : pv.objects)
                            if (o.kind == ObjectKind::Clock)
                                clocks.push_back(o);
                            else
                                addPattern(o.name);
                    }
                    else {
                        for (const auto& pattern : splitList(pv.text))
                            addPattern(pattern);
                    }
                }
            }
            catch (const std::regex_error&) {
                diag("CON-PARSE", Severity::Error, "get_clocks: invalid regular expression in clock patterns", cmd.line);
                return deferredTclValue();
            }
        }

        const auto filter = a.opts.find("-filter");
        const bool includeGenerated = a.flags.contains("-include_generated_clocks");
        if (filter == a.opts.end() && !regexp && insensitiveGlobs.empty() && !includeGenerated)
            return clockCollectionValue(std::move(clocks));
        auto query = std::make_shared<ClockQuery>();
        query->candidates = std::move(clocks);
        query->includeGenerated = includeGenerated;
        if (!patterns.empty()) {
            query->nameMatches = [patterns = std::move(patterns), declarationLimit](std::string_view name,
                                                                                  std::uint64_t declarationId) {
                return declarationId <= declarationLimit && std::ranges::any_of(patterns, [&](const std::regex& pattern) {
                    return std::regex_match(name.begin(), name.end(), pattern);
                });
            };
        }
        else if (!insensitiveGlobs.empty()) {
            query->nameMatches = [patterns = std::move(insensitiveGlobs), declarationLimit](std::string_view name,
                                                                                          std::uint64_t declarationId) {
                return declarationId <= declarationLimit &&
                    std::ranges::any_of(patterns, [&](const std::string& pattern) { return globMatch(pattern, name, true); });
            };
        }
        if (filter != a.opts.end()) {
            query->filter = clockFilter(filter->second.back().text, regexp, cmd);
            if (!query->filter)
                return deferredTclValue();
        }
        std::string description = "get_clocks";
        if (includeGenerated)
            description += " -include_generated_clocks";
        if (regexp)
            description += " -regexp";
        if (nocase)
            description += " -nocase";
        if (filter != a.opts.end())
            description += " -filter";
        Object selected{ObjectKind::Clock, std::move(description), {}};
        selected.clockQuery = std::move(query);
        return clockCollectionValue({std::move(selected)});
    }

    Value getObjects(const Command& cmd, const std::string& name) {
        const bool clocks = name == "get_clocks";
        const bool ports = name == "get_ports";
        const bool pins = name == "get_pins";
        // (-nowarn: Quartus' -quiet)
        ArgSpec spec = {{"-quiet", false},  {"-nocase", false},     {"-regexp", false},
                        {"-filter", true},  {"-of_objects", true},  {"-hierarchical", false},
                        {"-include_generated_clocks", false},       {"-nowarn", false}};
        if (name == "get_nets")
            spec.emplace("-segments", false); // all segments of a net: our nets are whole
        if (name == "get_nets" && isLpfFile(file_))
            spec.emplace(kLpfBusQueryOption, true); // used by the LPF translator
        if (pins) {
            spec.emplace("-compatibility_mode", false);
            spec.emplace("-no_duplicates", false);
        }
        if (ports) {
            spec.emplace("-scoped_to_current_instance", false);
            spec.emplace("-prop_thru_buffers", false); // no I/O buffers between ports and logic in the model
            spec.emplace("-verbose", false);
        }

        Args a = parseArgs(cmd, name, spec);
        if (!a.valid)
            return deferredTclValue();
        if (clocks)
            return clockSelection(cmd, a);
        if (rejectMixedOperands(a.positional, name, cmd.line))
            return deferredTclValue();
        // get_ports -scoped_to_current_instance: the pins of the current
        // instance (plain get_ports names the top-level ports, or in a scoped
        // file the pins of its instance)
        const bool currentPorts = a.flags.contains("-scoped_to_current_instance");
        auto portQuery = [&](const std::string& pat, bool nc) {
            if (currentPorts && !curScope_.empty())
                return root_->scopedPorts(curScope_, pat, nc);
            return resolver_->ports(pat, nc);
        };
        const bool quiet = a.flags.contains("-quiet") || a.flags.contains("-nowarn");
        const bool nocase = a.flags.contains("-nocase");
        const bool hier = a.flags.contains("-hierarchical");
        bool nativePinRegexp = false;
        bool netNameFilter = false;
        const bool quartusPinOptions = pins &&
            (a.flags.contains("-compatibility_mode") || a.flags.contains("-no_duplicates"));
#ifdef OPENCDC_HAS_TCL_REGEXP
        netNameFilter = name == "get_nets" && a.opts.contains("-filter") && !out_.quartus;
        if (name == "get_nets" && a.flags.contains("-regexp") && !out_.quartus)
            return getNetsRegexp(cmd, a, hier, nocase, quiet);
        if (netNameFilter && (a.opts.contains("-of_objects") || a.flags.contains("-segments"))) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                 "get_nets: -filter is supported on net name queries without -of_objects or -segments", cmd.line);
            return deferredTclValue();
        }
        nativePinRegexp = pins && a.flags.contains("-regexp") && !out_.quartus;
        if (nativePinRegexp && quartusPinOptions) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                 "get_pins: -regexp cannot be combined with Quartus pin matching options", cmd.line);
            return deferredTclValue();
        }
        if (nativePinRegexp && !a.opts.contains("-of_objects"))
            return getPinsRegexp(cmd, a, hier, nocase, quiet);
#endif
        const bool regexp = ports && a.flags.contains("-regexp");
        if (a.flags.contains("-regexp") && !ports && !nativePinRegexp) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning, name + ": -regexp is not supported in this constraint mode",
                 cmd.line);
            return deferredTclValue();
        }
        const bool hasFilter = a.opts.contains("-filter") && (ports || pins || netNameFilter);
        if (a.opts.contains("-filter") && !hasFilter) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning, name + ": -filter is not supported", cmd.line);
            return deferredTclValue();
        }
        const std::string filter = hasFilter ? a.opts["-filter"].back().text : std::string();
        const auto filterKind = ports ? FilterObject::Port : pins ? FilterObject::Pin : FilterObject::Net;
        if (a.opts.contains("-of_objects")) {
            if ((ports || pins) && !a.positional.empty()) {
                diag("CON-PARSE", Severity::Error, name + ": -of_objects cannot be combined with patterns", cmd.line);
                return deferredTclValue();
            }
            if (quartusPinOptions) {
                diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                     name + ": Quartus pin matching options require a name query", cmd.line);
                return deferredTclValue();
            }
            if (ports) {
                // the ports on nets: those sharing a bit with the net
                std::vector<Object> result;
                const auto all = portQuery("*", false);
                for (const auto& ov : a.opts["-of_objects"]) {
                    const auto selected = objectsOf(ov, cmd, name + " -of_objects");
                    if (!selected)
                        return deferredTclValue();
                    for (const auto& o : *selected) {
                        if (o.kind != ObjectKind::Net) {
                            diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                                 name + ": -of_objects requires nets", cmd.line);
                            return deferredTclValue();
                        }
                        for (const auto& port : all) {
                            const bool shares = std::ranges::any_of(port.bits, [&](const BitRef& b) {
                                return std::ranges::find(o.bits, b) != o.bits.end();
                            });
                            if (!shares)
                                continue;
                            // just the bits on the net ("data[3]" of a bus)
                            Object x = port;
                            std::erase_if(x.bits,
                                          [&](const BitRef& b) { return std::ranges::find(o.bits, b) == o.bits.end(); });
                            if (std::ranges::none_of(result, [&](const Object& r) { return r.bits == x.bits; }))
                                result.push_back(std::move(x));
                        }
                    }
                }
                if (hasFilter && !applyFilter(result, filter, filterKind, regexp, name, cmd))
                    return deferredTclValue();
                if (result.empty() && !quiet)
                    diag("CON-UNMATCHED", Severity::Warning, name + ": -of_objects: no port is on these nets", cmd.line);
                return objectsValue(std::move(result));
            }
            // netlist traversal: pins of cells or nets, nets of pins
            std::vector<Object> result;
            for (const auto& ov : a.opts["-of_objects"]) {
                const auto selected = objectsOf(ov, cmd, name + " -of_objects");
                if (!selected)
                    return deferredTclValue();
                for (const auto& o : *selected) {
                    std::vector<Object> r;
                    if (pins && o.kind == ObjectKind::Cell)
                        r = resolver_->cellPins(o);
                    else if (pins && o.kind == ObjectKind::Net)
                        r = resolver_->netPins(o);
                    else if (!pins && o.kind == ObjectKind::Pin)
                        r = resolver_->pinNets(o);
                    else {
                        diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                             name + ": -of_objects requires " + (pins ? "cells or nets" : "pins"), cmd.line);
                        return deferredTclValue();
                    }
                    for (auto& x : r) {
                        const auto it = std::ranges::find(result, x.name, &Object::name);
                        if (it == result.end())
                            result.push_back(std::move(x));
                        else if (pins && (x.pin == "CLR" || x.pin == "PRE"))
                            for (const auto& b : x.bits)
                                if (std::ranges::find(it->bits, b) == it->bits.end())
                                    it->bits.push_back(b);
                    }
                }
            }
            if (hasFilter && !applyFilter(result, filter, filterKind, nativePinRegexp, name, cmd, nativePinRegexp))
                return deferredTclValue();
            return objectsValue(std::move(result));
        }
        const auto bus = a.opts.find(kLpfBusQueryOption);
        bool completeBus = true;
        std::vector<Object> result;
        std::unordered_set<std::string> selectedNets;
        const auto localNetScope = curScope_.empty() ? 0 : curScope_.size() + 1;
        if (a.positional.empty()) {
            Value all; // no pattern: all objects (get_pins -hier -filter {...})
            all.text = regexp ? ".*" : "*";
            a.positional.push_back(std::move(all));
        }
        for (const auto& pv : a.positional) {
            std::vector<std::string> patterns;
            if (pv.hasObjects)
                for (const auto& o : pv.objects)
                    patterns.push_back(o.name);
            else
                patterns = splitList(pv.text);
            for (const auto& pat : patterns) {
                const bool quartusPin = pins && (quartusPinOptions || pat.find('|') != std::string::npos ||
                                                 (out_.quartus && pat.find('/') == std::string::npos));
                std::vector<Object> r;
                if (quartusPin) {
                    const auto search = a.flags.contains("-compatibility_mode") ? QuartusPinSearch::Compatibility
                                      : hier ? QuartusPinSearch::Hierarchical : QuartusPinSearch::Absolute;
                    r = resolver_->quartus(pat, QuartusKind::Pins, nocase, search);
                }
                else if (regexp) {
                    try {
                        const auto flags = nocase ? std::regex::ECMAScript | std::regex::icase : std::regex::ECMAScript;
                        const std::regex re(pat, flags);
                        r = portQuery("*", false);
                        expandPortBits(r);
                        std::erase_if(r, [&](const Object& o) {
                            const auto local = std::string_view(o.name).substr(o.scopeLength);
                            return !std::regex_match(local.begin(), local.end(), re);
                        });
                    }
                    catch (const std::regex_error&) {
                        diag("CON-PARSE", Severity::Error, name + ": invalid regular expression '" + pat + "'", cmd.line);
                        return deferredTclValue();
                    }
                }
                else {
                    r = ports ? portQuery(pat, nocase) : pins ? resolver_->pins(pat, hier, nocase)
                                                              : resolver_->nets(pat, hier, nocase);
                }
                if (r.empty() && name == "get_nets" && pat.find('|') != std::string::npos) {
                    // a Quartus net name (BrianHG DDR3: {I2C_HDMI_Config:u_I2C_HDMI_Config|mI2C_CTRL_CLK}):
                    // '|' between levels, a level may name its entity before the instance
                    std::string h;
                    std::size_t from = 0;
                    for (;;) {
                        const auto bar = pat.find('|', from);
                        std::string level = pat.substr(from, bar == std::string::npos ? std::string::npos : bar - from);
                        if (const auto colon = level.rfind(':'); colon != std::string::npos)
                            level.erase(0, colon + 1);
                        h += (h.empty() ? "" : "/") + level;
                        if (bar == std::string::npos)
                            break;
                        from = bar + 1;
                    }
                    r = resolver_->nets(h, hier, nocase);
                    if (r.size() == 1)
                        r.front().name = pat; // a clock on it is named so, as Quartus names it
                }
                if (netNameFilter && !hier && pat.find('/') == std::string::npos)
                    std::erase_if(r, [&](const Object& net) { return net.scopeLength != localNetScope; });
                if (hasFilter && !applyFilter(r, filter, filterKind, regexp, name, cmd))
                    return deferredTclValue();
                if (bus != a.opts.end() && (r.size() != 1 || r.front().bits.empty())) {
                    const auto reason = r.size() > 1 ? " is ambiguous" : " matches no net with analyzable bits";
                    diag(kLpfBusMemberCode, Severity::Warning,
                         "BLOCK BUS '" + bus->second.front().text + "': member '" + pat + "'" + reason +
                             "; the exception was skipped",
                         cmd.line);
                    completeBus = false;
                    continue;
                }
                if (r.empty() && !quiet)
                    unmatched(name, pat, cmd.line, filter, ports && !regexp && !hasFilter);
                if (netNameFilter) {
                    for (auto& net : r)
                        if (selectedNets.insert(net.name).second)
                            result.push_back(std::move(net));
                }
                else if (quartusPin) {
                    for (auto& pin : r)
                        if (std::ranges::find(result, pin.name, &Object::name) == result.end())
                            result.push_back(std::move(pin));
                }
                else {
                    result.insert(result.end(), r.begin(), r.end());
                }
            }
        }
        if (!completeBus)
            return deferredTclValue();
        Value selected = objectsValue(std::move(result));
        selected.fitterJtagTck = ports && !regexp && !hasFilter && selected.objects.empty() &&
                                 a.positional.size() == 1 && isFitterTckOperand(a.positional.front());
        return selected;
    }

#ifdef OPENCDC_HAS_TCL_REGEXP
    std::optional<std::vector<std::string>> regexpOperands(const Args& a, const Command& cmd, const std::string& name) {
        std::vector<std::string> patterns;
        for (const auto& operand : a.positional) {
            if (operand.hasObjects) {
                diag("CON-PARSE", Severity::Error, name + ": -regexp requires regular expression patterns", cmd.line);
                return std::nullopt;
            }
            auto words = splitList(operand.text);
            patterns.insert(patterns.end(), std::make_move_iterator(words.begin()), std::make_move_iterator(words.end()));
        }
        if (a.positional.empty())
            patterns.emplace_back(".*");
        return patterns;
    }

    Value getPinsRegexp(const Command& cmd, const Args& a, bool hierarchical, bool nocase, bool quiet) {
        const auto patterns = regexpOperands(a, cmd, "get_pins");
        if (!patterns)
            return deferredTclValue();
        std::vector<std::unique_ptr<TclNameRegexp>> regexps;
        std::vector<bool> hits(patterns->size(), false);
        std::vector<Object> pins;
        try {
            for (const auto& pattern : *patterns)
                regexps.push_back(std::make_unique<TclNameRegexp>(pattern, nocase));
            pins = root_->matchingPins(curScope_, hierarchical, !hierarchical && a.positional.empty(),
                                       [&](std::string_view name) {
                bool matched = false;
                for (std::size_t i = 0; i < regexps.size(); ++i) {
                    if (regexps[i]->matches(name)) {
                        matched = true;
                        hits[i] = true;
                    }
                }
                return matched;
            });
        }
        catch (const std::runtime_error& error) {
            diag("CON-PARSE", Severity::Error, "get_pins: " + std::string(error.what()), cmd.line);
            return deferredTclValue();
        }
        const auto filter = a.opts.find("-filter");
        const auto matchedByName = !pins.empty();
        if (filter != a.opts.end() &&
            !applyFilter(pins, filter->second.back().text, FilterObject::Pin, true, "get_pins", cmd, true))
            return deferredTclValue();
        if (!quiet) {
            for (std::size_t i = 0; i < hits.size(); ++i)
                if (!hits[i])
                    unmatched("get_pins", (*patterns)[i], cmd.line);
            if (filter != a.opts.end() && matchedByName && pins.empty())
                unmatched("get_pins", "matching pins", cmd.line, filter->second.back().text);
        }
        return objectsValue(std::move(pins));
    }

    Value getNetsRegexp(const Command& cmd, const Args& a, bool hierarchical, bool nocase, bool quiet) {
        if (a.opts.contains("-of_objects") || a.flags.contains("-segments")) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                 "get_nets: -regexp cannot be combined with -of_objects or -segments", cmd.line);
            return deferredTclValue();
        }
        const auto patterns = regexpOperands(a, cmd, "get_nets");
        if (!patterns)
            return deferredTclValue();
        std::vector<Object> result;
        std::unordered_set<BitRef, graph::BitRefHash> selected;
        const auto filter = a.opts.find("-filter");
        for (const auto& pattern : *patterns) {
            try {
                const TclNameRegexp regexp(pattern, nocase);
                auto matches = root_->matchingNets(curScope_, hierarchical, [&](std::string_view name) {
                    return regexp.matches(name);
                });
                if (filter != a.opts.end() &&
                    !applyFilter(matches, filter->second.back().text, FilterObject::Net, true, "get_nets", cmd, true))
                    return deferredTclValue();
                if (matches.empty() && !quiet)
                    unmatched("get_nets", pattern, cmd.line,
                              filter == a.opts.end() ? std::string{} : filter->second.back().text);
                for (auto& match : matches)
                    if (selected.insert(match.bits.front()).second)
                        result.push_back(std::move(match));
            }
            catch (const std::runtime_error& error) {
                diag("CON-PARSE", Severity::Error, "get_nets: " + std::string(error.what()), cmd.line);
                return deferredTclValue();
            }
        }
        return objectsValue(std::move(result));
    }
#endif

    static std::vector<BitRef> bitsOf(const std::vector<Object>& objs) {
        std::vector<BitRef> out;
        for (const auto& o : objs)
            out.insert(out.end(), o.bits.begin(), o.bits.end());
        return out;
    }

    static bool repeatedLatticeClock(const ClockDef& before, const ClockDef& after) {
        if (before.generated || after.generated || before.add || after.add || before.sources.empty() ||
            before.sources != after.sources || !before.periodNs || before.periodNs != after.periodNs ||
            !isLdcFile(before.loc.file) || !isLpfFile(after.loc.file))
            return false;
        if (before.waveform == after.waveform)
            return true;
        const auto isDefault = [&](const std::vector<double>& edges) {
            return edges.size() == 2 && edges[0] == 0.0 && edges[1] == *before.periodNs / 2.0;
        };
        return (before.waveform.empty() && isDefault(after.waveform)) ||
               (after.waveform.empty() && isDefault(before.waveform));
    }

    std::uint64_t addClock(ClockDef def, std::uint32_t line) {
        clockControlChecks_.clear();
        const auto retireClock = [&](std::vector<ClockDef>::iterator clock) {
            if (clock->declarationId != 0) {
                // A generated period may already have changed with its master.
                const auto timing = clock->generated ? std::nullopt : clockTiming(*clock);
                out_.retiredClocks.emplace(clock->declarationId,
                    RetiredClock{std::move(clock->sources), timing ? std::optional(timing->periodNs) : std::nullopt,
                                 clock->generated});
            }
            clockBindings_.reset();
            return out_.clocks.erase(clock);
        };
        // Vivado: a clock with the name of an existing clock replaces it, also with
        // -add (Constraints 18-1056 "completely overrides"); without -add, a clock
        // on the source of an existing clock replaces that clock too
        auto it = std::ranges::find(out_.clocks, def.name, &ClockDef::name);
        if (it != out_.clocks.end()) {
            // LSE can carry the same clock into an LPF. Preserve the identity
            // already captured by synthesis-file selectors.
            if (repeatedLatticeClock(*it, def)) {
                it->loc = std::move(def.loc);
                it->sourceNames = std::move(def.sourceNames);
                return it->declarationId;
            }
            diag("CON-DUPLICATE-CLOCK", Severity::Warning,
                 "clock '" + def.name + "' redefined; the earlier definition (" + toString(it->loc) + ") is replaced" +
                     (def.add ? " (-add does not keep a clock of the same name)" : ""),
                 line);
            retireClock(it);
        }
        if (!def.add && !def.generated && !def.sources.empty())
            for (auto c = out_.clocks.begin(); c != out_.clocks.end();) {
                const bool shared = !c->generated && std::ranges::any_of(def.sources, [&](const BitRef& b) {
                    return std::ranges::find(c->sources, b) != c->sources.end();
                });
                if (shared) {
                    diag("CON-DUPLICATE-CLOCK", Severity::Warning,
                         "clock '" + def.name + "' replaces clock '" + c->name + "' (" + toString(c->loc) +
                             ") on the same source; use -add to keep both",
                         line);
                    c = retireClock(c);
                }
                else {
                    ++c;
                }
            }
        def.declarationId = ++out_.lastClockDeclarationId;
        out_.clocks.push_back(std::move(def));
        clockBindings_.reset();
        return out_.clocks.back().declarationId;
    }

    Value createClock(const Command& cmd) {
        const auto earlierUnmatched = unmatchedCount_;
        Args a = parseArgs(cmd, "create_clock",
                           {{"-name", true}, {"-period", true}, {"-waveform", true}, {"-add", false}, {"-comment", true},
                            {"-quiet", false}, {"-verbose", false}});
        if (!a.valid)
            return {};
        ClockDef def;
        def.loc = {file_, cmd.line, 0};
        def.add = a.flags.contains("-add");
        const auto period = a.opts.find("-period");
        if (period == a.opts.end()) {
            diag("CON-PARSE", Severity::Error, "create_clock requires -period", cmd.line);
            return {};
        }
        def.periodNs = toNanoseconds(period->second.front().text, clockTimeUnitNs_);
        if (period->second.size() != 1 || !def.periodNs || !std::isfinite(*def.periodNs) || *def.periodNs <= 0) {
            diag("CON-PARSE", Severity::Error, "create_clock: -period requires one finite positive period", cmd.line);
            return {};
        }
        if (const auto waveform = a.opts.find("-waveform"); waveform != a.opts.end()) {
            if (waveform->second.size() != 1) {
                diag("CON-PARSE", Severity::Error, "create_clock: -waveform requires one edge list", cmd.line);
                return {};
            }
            for (const auto& word : splitList(waveform->second.front().text)) {
                const auto edge = toNumber(word);
                if (!edge || *edge < 0 || !std::isfinite(*edge * clockTimeUnitNs_)) {
                    diag("CON-PARSE", Severity::Error, "create_clock: -waveform edge '" + word +
                         "' must be a finite nonnegative time", cmd.line);
                    return {};
                }
                def.waveform.push_back(*edge * clockTimeUnitNs_);
            }
            if (!validClockWaveform(def.waveform, *def.periodNs) || def.waveform.front() > *def.periodNs) {
                diag("CON-PARSE", Severity::Error,
                     "create_clock: -waveform requires rising/falling pairs in order within one cycle, "
                     "with the first rise between zero and the period", cmd.line);
                return {};
            }
        }
        std::vector<Object> objs;
        for (const auto& pv : a.positional) {
            auto o = objectsOf(pv, cmd, "create_clock");
            if (!o)
                return {};
            objs.insert(objs.end(), o->begin(), o->end());
        }
        def.sources = bitsOf(objs);
        if (!a.positional.empty() && def.sources.empty()) {
            const bool fitterTck = a.positional.size() == 1 && isFitterTckOperand(a.positional.front());
            if (fitterTck) {
                const auto named = a.opts.find("-name");
                const std::string name = named == a.opts.end() ? "altera_reserved_tck" : named->second.back().text;
                if (!name.empty())
                    out_.fitterJtagClocks.insert_or_assign(name, def.loc);
            }
            if (unmatchedCount_ == earlierUnmatched) {
                if (fitterTck)
                    unmatched("create_clock", "altera_reserved_tck", cmd.line);
                else
                    diag("CON-UNMATCHED", Severity::Info, "create_clock: the target list matches no objects", cmd.line);
            }
            return {};
        }
        for (const auto& o : objs)
            def.sourceNames.push_back(o.name);
        if (a.opts.contains("-name"))
            def.name = a.opts["-name"].back().text;
        else if (!objs.empty())
            def.name = objs.front().name;
        if (def.name.empty()) {
            diag("CON-PARSE", Severity::Error, "create_clock: a virtual clock needs -name", cmd.line);
            return {};
        }
        const std::string name = def.name;
        const auto id = addClock(std::move(def), cmd.line);
        return Value{name, {exactClockObject(name, {}, id)}, true};
    }

    Value createGeneratedClock(const Command& cmd) {
        const auto earlierUnmatched = unmatchedCount_;
        Args a = parseArgs(cmd, "create_generated_clock",
                           {{"-name", true}, {"-source", true}, {"-master_clock", true}, {"-divide_by", true},
                            {"-multiply_by", true}, {"-invert", false}, {"-edges", true}, {"-edge_shift", true},
                            {"-duty_cycle", true}, {"-phase", true}, {"-offset", true},
                            {"-add", false}, {"-combinational", false}, {"-comment", true}});
        if (!a.valid)
            return {};
        ClockDef def;
        def.generated = true;
        def.sourcePinWaveform = out_.quartus;
        def.loc = {file_, cmd.line, 0};
        def.add = a.flags.contains("-add");
        def.invert = a.flags.contains("-invert");
        const auto phase = a.opts.find("-phase");
        const auto offset = a.opts.find("-offset");
        if ((phase != a.opts.end() || offset != a.opts.end()) && !def.sourcePinWaveform) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                 "create_generated_clock: -phase and -offset are supported in Quartus SDC mode", cmd.line);
            return {};
        }
        if (phase != a.opts.end()) {
            def.phaseDegrees = toQuartusNumber(phase->second.front().text);
            if (phase->second.size() != 1 || !def.phaseDegrees || !std::isfinite(*def.phaseDegrees)) {
                diag("CON-PARSE", Severity::Error, "create_generated_clock: -phase requires one finite angle in degrees",
                     cmd.line);
                return {};
            }
        }
        if (offset != a.opts.end()) {
            def.offsetNs = toNanoseconds(offset->second.front().text, clockTimeUnitNs_, false);
            if (offset->second.size() != 1 || !def.offsetNs || !std::isfinite(*def.offsetNs)) {
                diag("CON-PARSE", Severity::Error, "create_generated_clock: -offset requires one finite time", cmd.line);
                return {};
            }
        }
        const auto edges = a.opts.find("-edges");
        const auto shifts = a.opts.find("-edge_shift");
        if (shifts != a.opts.end() && edges == a.opts.end()) {
            diag("CON-PARSE", Severity::Error, "create_generated_clock: -edge_shift requires -edges", cmd.line);
            return {};
        }
        if (edges != a.opts.end()) {
            if (a.opts.contains("-divide_by") || a.opts.contains("-multiply_by") ||
                a.opts.contains("-duty_cycle") || a.flags.contains("-combinational") ||
                (def.invert && shifts != a.opts.end() && !out_.quartus)) {
                diag("CON-PARSE", Severity::Error,
                     "create_generated_clock: -edges cannot be combined with the selected waveform options", cmd.line);
                return {};
            }
            ClockEdgeSelection selection{};
            const auto indices = splitList(edges->second.front().text);
            if (edges->second.size() != 1 || indices.size() != selection.indices.size()) {
                diag("CON-PARSE", Severity::Error, "create_generated_clock: -edges requires three indices", cmd.line);
                return {};
            }
            for (std::size_t i = 0; i < indices.size(); ++i) {
                const auto& text = indices[i];
                auto& index = selection.indices[i];
                const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), index);
                if (ec != std::errc{} || end != text.data() + text.size() || index == 0 ||
                    (i > 0 && index < selection.indices[i - 1])) {
                    diag("CON-PARSE", Severity::Error,
                         "create_generated_clock: -edges requires positive integer indices in ascending order", cmd.line);
                    return {};
                }
            }
            if (shifts != a.opts.end()) {
                const auto values = splitList(shifts->second.front().text);
                if (shifts->second.size() != 1 || values.size() != selection.shiftsNs.size()) {
                    diag("CON-PARSE", Severity::Error, "create_generated_clock: -edge_shift requires three times", cmd.line);
                    return {};
                }
                for (std::size_t i = 0; i < values.size(); ++i) {
                    const auto time = toNanoseconds(values[i], clockTimeUnitNs_);
                    if (!time || !std::isfinite(*time)) {
                        diag("CON-PARSE", Severity::Error,
                             "create_generated_clock: -edge_shift requires finite time values", cmd.line);
                        return {};
                    }
                    selection.shiftsNs[i] = *time;
                }
            }
            def.edgeSelection = selection;
        }
        const auto intOpt = [&](const char* option, int& value) {
            const auto arg = a.opts.find(option);
            if (arg == a.opts.end())
                return true;
            const auto number = toNumber(arg->second.front().text);
            if (arg->second.size() == 1 && number && *number >= 1 && *number <= std::numeric_limits<int>::max() &&
                *number == std::floor(*number)) {
                value = static_cast<int>(*number);
                return true;
            }
            diag("CON-PARSE", Severity::Error, std::string("create_generated_clock: invalid ") + option, cmd.line);
            return false;
        };
        if (!intOpt("-divide_by", def.divideBy) || !intOpt("-multiply_by", def.multiplyBy))
            return {};
        if (const auto duty = a.opts.find("-duty_cycle"); duty != a.opts.end()) {
            const std::string_view text = duty->second.front().text;
            const auto percent = def.sourcePinWaveform ? toQuartusNumber(text) : toNumber(text);
            if (duty->second.size() != 1 || !percent || !(*percent > 0 && *percent < 100)) {
                diag("CON-PARSE", Severity::Error,
                     "create_generated_clock: -duty_cycle requires one percentage strictly between 0 and 100", cmd.line);
                return {};
            }
            def.dutyCyclePercent = percent;
        }
        if (const auto source = a.opts.find("-source"); source != a.opts.end()) {
            if (source->second.size() != 1) {
                diag("CON-PARSE", Severity::Error, "create_generated_clock: -source requires one reference pin", cmd.line);
                return {};
            }
            const auto selected = objectsOf(source->second.front(), cmd, "create_generated_clock -source");
            if (!selected)
                return {};
            def.masterSource = bitsOf(*selected);
            if (def.masterSource.empty()) {
                if (unmatchedCount_ == earlierUnmatched)
                    diag("CON-UNMATCHED", Severity::Info, "create_generated_clock: -source matches no pin or port bit",
                         cmd.line);
                return {};
            }
            const auto& first = def.masterSource.front();
            if (std::ranges::any_of(def.masterSource, [&](const auto& bit) { return bit != first; })) {
                diag("CON-PARSE", Severity::Error, "create_generated_clock: -source must select one pin or port bit", cmd.line);
                return {};
            }
            def.masterSource.resize(1);
        }
        if (const auto master = a.opts.find("-master_clock"); master != a.opts.end()) {
            const auto& operand = master->second.front();
            if (rejectMixedCollection(operand, "create_generated_clock -master_clock", cmd.line))
                return {};
            if (master->second.size() != 1 || operand.text.empty() ||
                (operand.hasObjects && (operand.objects.empty() || !std::ranges::all_of(operand.objects,
                    [](const Object& object) { return object.kind == ObjectKind::Clock; })))) {
                diag("CON-PARSE", Severity::Error, "create_generated_clock: -master_clock requires clock objects or a name",
                     cmd.line);
                return {};
            }
            if (!operand.hasObjects) {
                def.masterClocks.push_back({ObjectKind::Clock, operand.text, {}});
            }
            else {
                for (const auto& object : operand.objects) {
                    if (!object.clockQuery || object.hasPhysicalClockSnapshot()) {
                        def.masterClocks.push_back(object);
                        continue;
                    }
                    std::vector<const ClockDef*> clocks;
                    if (!selectDeclaredClocks(object, clocks)) {
                        diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                             "create_generated_clock: -master_clock cannot use a deferred clock filter or expansion",
                             cmd.line);
                        return {};
                    }
                    if (clocks.empty()) {
                        diag("CON-UNMATCHED", Severity::Warning, "create_generated_clock: -master_clock matches no declared clock",
                             cmd.line);
                        return {};
                    }
                    for (const auto* clock : clocks)
                        def.masterClocks.push_back(exactClockObject(clock->name, {}, clock->declarationId));
                }
            }
        }
        if (def.masterSource.empty() && def.masterClocks.empty()) {
            diag("CON-PARSE", Severity::Error, "create_generated_clock: -source or -master_clock is required", cmd.line);
            return {};
        }
        std::vector<Object> objs;
        for (const auto& pv : a.positional) {
            auto o = objectsOf(pv, cmd, "create_generated_clock");
            if (!o)
                return {};
            objs.insert(objs.end(), o->begin(), o->end());
        }
        def.sources = bitsOf(objs);
        for (const auto& o : objs)
            def.sourceNames.push_back(o.name);
        def.name = a.opts.contains("-name") ? a.opts["-name"].back().text : (objs.empty() ? "" : objs.front().name);
        if (def.name.empty() || def.sources.empty()) {
            // a target query that matched nothing is reported by the query: no clock
            if (!a.positional.empty() && std::ranges::all_of(a.positional, [](const auto& pv) { return pv.hasObjects; }))
                return {};
            diag("CON-PARSE", Severity::Error, "create_generated_clock: no target object", cmd.line);
            return {};
        }
        const std::string name = def.name;
        const auto id = addClock(std::move(def), cmd.line);
        return Value{name, {exactClockObject(name, {}, id)}, true};
    }

    Value setInputDelay(const Command& cmd) { return setPortDelay(cmd, "set_input_delay", out_.inputDelays); }

    Value setTimeFormat(const Command& cmd) {
        const Args args = parseArgs(cmd, "set_time_format", {{"-unit", true}, {"-decimal_places", true}});
        if (!args.valid)
            return {};
        if (!args.positional.empty()) {
            diag("CON-PARSE", Severity::Error, "set_time_format takes only options", cmd.line);
            return {};
        }
        if (const auto unit = args.opts.find("-unit"); unit != args.opts.end()) {
            const auto scale = timeUnitScale(unit->second.front().text);
            if (unit->second.size() != 1 || !scale) {
                diag("CON-PARSE", Severity::Error, "set_time_format: -unit requires one of ps, ns, us or ms", cmd.line);
                return {};
            }
            clockTimeUnitNs_ = *scale;
        }
        return {};
    }

    static std::optional<double> timingDelayNumber(const Value& value) {
        if (value.hasObjects)
            return std::nullopt;
        const auto last = value.text.find_last_not_of(" \t\r\n\f\v");
        if (last == std::string::npos)
            return std::nullopt;
        const auto number = toNumber(std::string_view(value.text).substr(0, last + 1));
        return number && std::isfinite(*number) ? number : std::nullopt;
    }

    static bool isTimingDelay(const Value& value) {
        return isDeferredDelay(value) || timingDelayNumber(value).has_value();
    }

    DelayLimit describeDelayLimit(const Args& args, const std::string& from, const std::string& to) const {
        DelayLimit delay;
        const auto& value = args.positional.front();
        if (isDeferredDelay(value))
            delay.value = value.deferredPeriods.front().expression;
        else
            delay.value = timingDelayNumber(value).value();
        delay.unit = clockTimeUnitNs_ == 0.001 ? "ps" : clockTimeUnitNs_ == 1000 ? "us" :
                     clockTimeUnitNs_ == 1e6 ? "ms" : "ns";
        const auto endpoints = [&](const std::string& option) {
            std::string label;
            if (const auto found = args.opts.find(option); found != args.opts.end())
                for (const auto& entry : found->second) {
                    if (!label.empty())
                        label += ", ";
                    label += entry.text;
                }
            return label;
        };
        delay.from = endpoints(from);
        delay.to = endpoints(to);
        return delay;
    }

    static std::vector<Object> delayClockEndpoints(const Args& args, const std::string& from, const std::string& to) {
        std::vector<Object> clocks;
        for (const auto* option : {&from, &to})
            if (const auto found = args.opts.find(*option); found != args.opts.end())
                for (const auto& entry : found->second)
                    std::ranges::copy_if(entry.objects, std::back_inserter(clocks),
                                         [](const Object& object) { return object.kind == ObjectKind::Clock; });
        return clocks;
    }

    /// set_input_delay / set_output_delay -clock <clk> <delay> <ports>
    Value setPortDelay(const Command& cmd, const std::string& name, std::vector<InputDelay>& out) {
        const auto earlierUnmatched = unmatchedCount_;
        const bool lpfReference = isLpfFile(file_);
        ArgSpec spec = {{"-clock", true}, {"-clock_fall", false}, {"-max", false}, {"-min", false},
                        {"-add_delay", false}, {"-rise", false}, {"-fall", false},
                        {"-network_latency_included", false}, {"-source_latency_included", false},
                        {"-reference_pin", true}, {"-quiet", false}, {"-verbose", false}};
        if (lpfReference && name == "set_output_delay")
            spec.emplace("-lpf_launch_clock", true);
        const Args a = parseArgs(cmd, name, spec, true);
        if (!a.valid)
            return {};
        if (a.positional.size() != 2 || !isTimingDelay(a.positional.front())) {
            diag("CON-PARSE", Severity::Error, name + " requires one finite numeric delay followed by one port list",
                 cmd.line);
            return {};
        }
        const auto reference = a.opts.find("-reference_pin");
        const auto clocks = a.opts.find("-clock");
        const auto launch = a.opts.find("-lpf_launch_clock");

        InputDelay d;
        d.loc = {file_, cmd.line, 0};
        if (isDeferredDelay(a.positional.front()))
            d.deferredValue = a.positional.front().deferredPeriods.front().expression;
        if (clocks != a.opts.end()) {
            const auto& cv = clocks->second.front();
            if (rejectMixedCollection(cv, name + " -clock", cmd.line))
                return {};
            if (clocks->second.size() != 1 || cv.text.empty() ||
                (cv.hasObjects && (cv.objects.empty() || !std::ranges::all_of(cv.objects,
                    [](const Object& object) { return object.kind == ObjectKind::Clock; })))) {
                diag("CON-PARSE", Severity::Error, name + ": -clock must name exactly one clock", cmd.line);
                return {};
            }
            d.clock = cv.text;
            if (cv.hasObjects && cv.objects.size() == 1) {
                const auto& selected = cv.objects.front();
                d.clock = selected.name;
                d.clockBits = selected.bits;
                d.clockQuery = deferredClockSelection(selected);
            }
            else if (cv.hasObjects) {
                auto query = std::make_shared<ClockQuery>();
                query->candidates = cv.objects;
                d.clockQuery = std::move(query);
            }
        }
        if (launch != a.opts.end()) {
            const auto objects = objectsOf(launch->second.front(), cmd, name + " CLKNET/CLKPORT");
            if (!objects)
                return {};
            if (objects->empty()) {
                diag(kLpfClockOutCode, Severity::Warning, name + ": LPF CLKNET/CLKPORT matches no net or input port bit",
                     cmd.line);
                return {};
            }
            const auto& object = objects->front();
            const bool inputPort = object.kind == ObjectKind::Port &&
                (object.direction == ir::PortDir::In || object.direction == ir::PortDir::InOut);
            if (launch->second.size() != 1 || objects->size() != 1 || object.bits.size() != 1 ||
                (object.kind != ObjectKind::Net && !inputPort)) {
                diag(kLpfClockOutCode, Severity::Error, name + ": LPF CLKNET/CLKPORT must name one net or input port bit",
                     cmd.line);
                return {};
            }
            d.lpfLaunchClock = object.bits.front();
        }
        if (reference != a.opts.end()) {
            const auto objects = objectsOf(reference->second.front(), cmd, name + " -reference_pin");
            if (!objects)
                return {};
            const bool singleBit = reference->second.size() == 1 && objects->size() == 1 &&
                objects->front().bits.size() == 1;
            if (d.lpfLaunchClock) {
                if (!singleBit || objects->front().kind != ObjectKind::Port ||
                    (objects->front().direction != ir::PortDir::Out && objects->front().direction != ir::PortDir::InOut)) {
                    diag(kLpfClockOutCode, Severity::Error, name + ": LPF CLKOUT PORT must name one output port bit",
                         cmd.line);
                    return {};
                }
            } else if (!singleBit || (objects->front().kind != ObjectKind::Pin &&
                       objects->front().kind != ObjectKind::Port &&
                       !(lpfReference && objects->front().kind == ObjectKind::Net))) {
                diag("CON-PARSE", Severity::Error, name + (lpfReference
                    ? ": LPF clock reference must name exactly one net or port bit"
                    : ": -reference_pin must name exactly one pin or port bit"), cmd.line);
                return {};
            }
            d.referencePin = objects->front().bits.front();
            d.referenceName = objects->front().name;
        }
        d.clockFall = a.flags.contains("-clock_fall");
        d.add = a.flags.contains("-add_delay");
        const bool min = a.flags.contains("-min"), max = a.flags.contains("-max");
        const bool rise = a.flags.contains("-rise"), fall = a.flags.contains("-fall");
        if (min != max)
            d.slots &= min ? InputDelay::MinSlots : InputDelay::MaxSlots;
        if (rise != fall)
            d.slots &= rise ? InputDelay::RiseSlots : InputDelay::FallSlots;
        const auto direction = name == "set_input_delay" ? ir::PortDir::In : ir::PortDir::Out;
        const std::string expected = std::string(ir::toString(direction)) + " or bidirectional port";
        bool rejectedTarget = false;
        const auto targets = objectsOf(a.positional.back(), cmd, name);
        if (!targets)
            return {};
        for (const auto& o : *targets) {
            if (o.kind != ObjectKind::Port && !o.scopedPort) {
                diag("CON-PARSE", Severity::Error, name + ": delay target '" + o.name + "' is not a port", cmd.line);
                return {};
            }
            if (o.direction != direction && o.direction != ir::PortDir::InOut) {
                diag("CON-PARSE", Severity::Error,
                     name + ": delay target '" + o.name + "' must be an " + expected +
                         " (found " + std::string(ir::toString(o.direction)) + ")",
                     cmd.line);
                rejectedTarget = true;
                continue;
            }
            if (!o.scopedPort) {
                d.portNames.push_back(o.name);
                d.bits.insert(d.bits.end(), o.bits.begin(), o.bits.end());
                continue;
            }
            const auto previous = d.bits.size();
            bool unconnected = false;
            for (const auto& bit : o.bits) {
                const auto top = root_->connectedTopPorts(bit, direction);
                unconnected |= top.empty();
                d.bits.insert(d.bits.end(), top.begin(), top.end());
            }
            if (d.bits.size() > previous)
                d.portNames.push_back(o.name);
            if (unconnected) {
                diag("CON-PARSE", Severity::Error,
                     name + ": scoped delay target '" + o.name +
                         "' has bits without a direct connection to a top-level " + expected,
                     cmd.line);
                rejectedTarget = true;
            }
        }
        if (d.bits.empty()) {
            if (!rejectedTarget && unmatchedCount_ == earlierUnmatched)
                diag("CON-UNMATCHED", Severity::Info, name + ": the target list matches no ports", cmd.line);
            return {};
        }
        if (clocks == a.opts.end() && reference == a.opts.end()) {
            ++ignored_[name + " (without -clock)"];
            out_.unreferencedPortDelays.push_back({direction, std::move(d.bits), d.loc, a.flags.contains("-quiet"),
                                                  d.slots, std::move(d.deferredValue)});
            return {};
        }
        out.push_back(std::move(d));
        return {};
    }

    static const ArgSpec& timingExceptionSpec() {
        static const ArgSpec spec = {
            {"-from", true}, {"-to", true}, {"-through", true}, {"-datapath_only", false},
            {"-setup", false}, {"-hold", false}, {"-rise", false}, {"-fall", false},
            {"-reset_path", false}, {"-quiet", false}, {"-verbose", false}, {"-comment", true},
            {"-ignore_clock_latency", false}, {"-rise_from", true}, {"-fall_from", true},
            {"-rise_to", true}, {"-fall_to", true}, {"-rise_through", true}, {"-fall_through", true}};
        return spec;
    }

    static ClockQueryRef deferredClockSelection(const Object& o) {
        const bool hasDeclaredSnapshot = o.clockMembers && std::ranges::any_of(*o.clockMembers,
            [](const TclClockMember& member) { return member.declarationId != 0; });
        if (!o.exactClockName && !hasDeclaredSnapshot && !o.hasPhysicalClockSnapshot() && !o.clockDeclarationLimit)
            return o.clockQuery;
        auto query = std::make_shared<ClockQuery>();
        query->candidates.push_back(o);
        return query;
    }

    static void collectClockObject(const Object& o, std::vector<std::string>& names,
                                   std::vector<BitRef>& bits, std::vector<ClockQueryRef>& queries) {
        if (auto query = deferredClockSelection(o))
            queries.push_back(std::move(query));
        else if (o.bits.empty())
            names.push_back(o.name);
        else
            bits.insert(bits.end(), o.bits.begin(), o.bits.end());
    }

    std::optional<Args> timingExceptionArgs(const Command& cmd, const std::string& name) {
        const bool hasDelay = name != "set_false_path";
        auto args = parseArgs(cmd, name, timingExceptionSpec(), hasDelay);
        if (!args.valid) {
            if (!args.deferredOperand)
                diag("CON-TIMING-EXCEPTION-ARGS", Severity::Info, name + " skipped because an option was invalid", cmd.line);
            return std::nullopt;
        }
        if (name == "set_false_path" && !args.positional.empty()) {
            diag("CON-PARSE", Severity::Error, name + " skipped because of an unexpected positional argument", cmd.line);
            return std::nullopt;
        }
        if (hasDelay && (args.positional.size() != 1 || !isTimingDelay(args.positional.front()))) {
            diag("CON-PARSE", Severity::Error, name + " requires one finite numeric delay value", cmd.line);
            return std::nullopt;
        }
        return args;
    }

    /// set_false_path / set_max_delay -datapath_only. Evaluated forms:
    ///  - clocks on both sides: a clock exception (ClockException);
    ///  - path endpoints, open-ended scopes and qualified clock pairs: a path exception.
    /// Only exceptions whose full scope can be represented are used. XDC
    /// minimum and clock-inclusive maximum delays are reported as declarations.
    bool clockException(const Command& cmd, const std::string& name) {
        // Classify options before evaluating queries. A qualifier must never
        // be lost when lowering the exception to clock or path endpoints.
        const auto& spec = timingExceptionSpec();
        std::vector<std::pair<std::string_view, const Word*>> endpoints;
        std::string_view unsupported;
        std::string fromOption = "-from", toOption = "-to";
        FalsePathScope scope;
        const bool falsePath = name == "set_false_path";
        const bool minimum = name == "set_min_delay";
        bool reportVivadoDelay = false;
#if defined(__APPLE__)
        reportVivadoDelay = !falsePath && !out_.quartus && upper(fromUtf8(file_).extension().string()) == ".XDC";
#endif
        if (minimum && !reportVivadoDelay)
            return false;
        bool datapathOnly = false, quiet = false, setup = false, hold = false;
        for (std::size_t i = 1; i < cmd.words.size(); ++i) {
            if (!optionWord(cmd.words[i]))
                continue;
            const auto it = findOption(spec, cmd.words[i].raw);
            if (it == spec.end()) {
                // An ambiguous prefix is invalid just like an unknown option.
                // Leave its diagnostic to parseArgs when the command is used.
                continue;
            }
            const auto& [opt, takesValue] = *it;
            const Word* value = nullptr;
            if (takesValue && i + 1 < cmd.words.size() &&
                (!optionWord(cmd.words[i + 1]) || toNumber(cmd.words[i + 1].raw)))
                value = &cmd.words[++i];

            if (opt == "-from" || opt == "-to" ||
                (falsePath && (opt.ends_with("_from") || opt.ends_with("_to"))))
                endpoints.emplace_back(opt, value);
            else if (opt == "-datapath_only") {
                if (falsePath || minimum)
                    unsupported = opt;
                else
                    datapathOnly = true;
            } else if (opt == "-quiet")
                quiet = true;
            else if (opt == "-setup")
                setup = true;
            else if (opt == "-hold")
                hold = true;
#if defined(__APPLE__)
            else if (opt == "-through" && falsePath && !out_.quartus) {
                if (!value) {
                    diag("CON-PARSE", Severity::Error, name + ": -through requires a value", cmd.line);
                    return true;
                }
            }
#endif
            else if (opt == "-through" || opt == "-reset_path" || opt.starts_with("-rise") ||
                     opt.starts_with("-fall") || (minimum && opt == "-ignore_clock_latency"))
                unsupported = opt;
        }
        if (unsupported.empty() && (setup || hold) && !falsePath)
            unsupported = setup ? "-setup" : "-hold";
        if (setup != hold)
            scope.checks = setup ? FalsePathScope::Setup : FalsePathScope::Hold;
        if (!unsupported.empty()) {
            diag("CON-UNSUPPORTED-OPTION", quiet ? Severity::Info : Severity::Warning,
                 name + ": " + std::string(unsupported) + " cannot be represented; the exception was skipped",
                 cmd.line);
            return false;
        }

        const auto unsupportedEndpoint = [&](std::string_view option, std::string_view reason) {
            diag("CON-UNSUPPORTED-OPTION", quiet ? Severity::Info : Severity::Warning,
                 name + ": " + std::string(option) + " " + std::string(reason), cmd.line);
        };
        bool quartusQuery = false;
        bool fromGiven = false, toGiven = false;
        std::set<std::string> keeperSides;
        for (const auto& [option, value] : endpoints) {
            if (!value) {
                diag("CON-PARSE", Severity::Error, name + ": option " + std::string(option) + " requires a value",
                     cmd.line);
                return !minimum;
            }
            const bool isFrom = option.ends_with("from");
            const bool qualified = option.starts_with("-rise_") || option.starts_with("-fall_");
            auto& sideOption = isFrom ? fromOption : toOption;
            auto& sideGiven = isFrom ? fromGiven : toGiven;
            if (sideGiven && sideOption != option) {
                diag("CON-PARSE", Severity::Error, name + ": conflicting selectors " + sideOption + " and " +
                     std::string(option), cmd.line);
                return !minimum;
            }
            sideGiven = true;
            sideOption = option;
            if (qualified)
                (isFrom ? scope.fromEdge : scope.toEdge) = option.starts_with("-rise_") ? ir::Edge::Pos : ir::Edge::Neg;
            if (implicitKeepers(*value))
                keeperSides.emplace(option);
            auto raw = std::string_view(value->raw);
            if (const auto first = raw.find_first_not_of(" \t["); first != std::string_view::npos)
                raw.remove_prefix(first);
            quartusQuery |= raw.starts_with("get_registers") || raw.starts_with("get_keepers") ||
                           raw.starts_with("get_nodes");
        }
        const bool declarationOnly = minimum || (!falsePath && !datapathOnly && !quartusQuery && keeperSides.empty());
        if (declarationOnly && !reportVivadoDelay)
            return false;

        const bool previousQuiet = quiet_;
        quiet_ = previousQuiet || quiet;
        auto parsed = timingExceptionArgs(cmd, name);
        quiet_ = previousQuiet;
        if (!parsed)
            return !minimum;
        auto& a = *parsed;
        enum class Side { None, Clocks, Endpoints, Invalid };
        const auto classify = [&](const std::string& option, bool edgeQualified) {
            auto& values = a.opts[option];
            Side result = Side::None;
            for (auto& value : values) {
                if (!value.hasObjects && value.text == "*" && !edgeQualified)
                    continue;
                if (!value.hasObjects && keeperSides.contains(option))
                    value = keeperCollection(value.text, cmd.line);
                if (!value.hasObjects || value.hasLiteralListItems ||
                    std::ranges::any_of(value.objects, [](const Object& object) {
                        return object.kind == ObjectKind::Net;
                    })) {
                    unsupportedEndpoint(option, "requires a supported timing endpoint collection");
                    return Side::Invalid;
                }
                const bool clocks = !value.objects.empty() &&
                    std::ranges::all_of(value.objects, [](const Object& object) { return object.kind == ObjectKind::Clock; });
                if (edgeQualified && !clocks && !value.objects.empty()) {
                    unsupportedEndpoint(option, "requires a clock collection for edge matching");
                    return Side::Invalid;
                }
                if (result == Side::None || !clocks)
                    result = clocks ? Side::Clocks : Side::Endpoints;
            }
            return result;
        };
        quiet_ = previousQuiet || quiet;
        const auto from = classify(fromOption, scope.fromEdge.has_value());
        const auto to = classify(toOption, scope.toEdge.has_value());
        const bool through = a.opts.contains("-through");
        const bool missing = from == Side::None && to == Side::None && !through;
        if (missing)
            unsupportedEndpoint("scope", "requires a resolvable endpoint");
        if (missing || from == Side::Invalid || to == Side::Invalid) {
            quiet_ = previousQuiet;
            return false;
        }
        if (declarationOnly) {
            quiet_ = previousQuiet;
            for (const auto& option : {fromOption, toOption})
                if (std::ranges::any_of(a.opts.at(option), [](const Value& value) {
                        return value.hasObjects && value.objects.empty();
                    })) {
                    diag("CON-UNMATCHED", Severity::Info,
                         name + ": " + option + " matches no objects; the limit was skipped", cmd.line);
                    return false;
                }
            // Retain the limit without making it CDC timing exception evidence.
            auto& delays = minimum ? out_.minDelays : out_.clockInclusiveMaxDelays;
            delays.push_back({describeDelayLimit(a, fromOption, toOption),
                              {file_, cmd.line, 0}, from == Side::Clocks && to == Side::Clocks, TimingBoundary::None,
                              delayClockEndpoints(a, fromOption, toOption)});
            return true;
        }
        const bool byPath = through || scope.isRestricted() || from != Side::Clocks || to != Side::Clocks;
        if (byPath) {
            const bool recognized = pathException(cmd, name, a, fromOption, toOption, scope, reportVivadoDelay);
            quiet_ = previousQuiet;
            return recognized;
        }
        quiet_ = previousQuiet;
        ClockException e;
        e.command = name == "set_false_path" ? name : name + " -datapath_only";
        e.loc = {file_, cmd.line, 0};
        if (name == "set_max_delay")
            e.maxDelay = describeDelayLimit(a, "-from", "-to");
        const auto collect = [&](const std::string& option, auto& names, auto& bits, auto& queries) {
            for (const auto& value : a.opts[option])
                for (const auto& object : value.objects)
                    collectClockObject(object, names, bits, queries);
        };
        collect(fromOption, e.from, e.fromBits, e.fromQueries);
        collect(toOption, e.to, e.toBits, e.toQueries);
        out_.clockExceptions.push_back(std::move(e));
        return true;
    }

    /// Q bits of the flip-flop of a pin (or of a flip-flop cell).
    std::vector<BitRef> flipFlopBits(const Object& o) {
        if (o.kind == ObjectKind::Cell)
            return o.instance ? std::vector<BitRef>{} : o.bits;
        std::vector<BitRef> out;
        for (const auto& c : resolver_->pinCells(o))
            if (!c.instance)
                out.insert(out.end(), c.bits.begin(), c.bits.end());
        return out;
    }

    static std::optional<EndpointRole> endpointRole(std::string_view pin) {
        if (pin == "D")
            return EndpointRole::Data;
        if (pin == "CE")
            return EndpointRole::Enable;
        if (pin == "R")
            return EndpointRole::SyncClear;
        if (pin == "S")
            return EndpointRole::SyncSet;
        if (pin == "CLR")
            return EndpointRole::AsyncClear;
        if (pin == "PRE")
            return EndpointRole::AsyncPreset;
        return std::nullopt;
    }

    bool appendRegisterInput(const Object& pin, std::vector<PathEndpoint>& endpoints) {
        const auto role = endpointRole(pin.pin);
        if (!role)
            return false;
        const auto previous = endpoints.size();
        for (const auto& q : flipFlopBits(pin)) {
            if (*role == EndpointRole::AsyncClear || *role == EndpointRole::AsyncPreset) {
                for (const auto& control : pin.bits)
                    endpoints.push_back({q, *role, control});
            }
            else {
                endpoints.push_back({q, *role});
            }
        }
        return endpoints.size() != previous;
    }

    /// Lower evaluated timing endpoints, including one-sided clock scopes.
    bool pathException(const Command& cmd, const std::string& name, const Args& a,
                       const std::string& fromOption, const std::string& toOption, FalsePathScope scope,
                       [[maybe_unused]] bool reportVivadoDelay) {
        PathException e;
        e.command = name == "set_false_path" ? name : name + " -datapath_only";
        e.loc = {file_, cmd.line, 0};
        e.scope = scope;
        if (name == "set_max_delay")
            e.maxDelay = describeDelayLimit(a, fromOption, toOption);
        if (const auto through = a.opts.find("-through"); through != a.opts.end()) {
            for (const auto& collection : through->second) {
                if (collection.hasObjects && !collection.hasLiteralListItems && collection.objects.empty()) {
                    diag("CON-UNMATCHED", Severity::Info, name + ": -through matches no objects; the exception was skipped",
                         cmd.line);
                    return false;
                }
                auto& group = e.through.emplace_back();
                const auto append = [&](const Object& object) {
                    if (object.bits.empty())
                        return false;
                    if (object.kind == ObjectKind::Net ||
                        (object.kind == ObjectKind::Pin && (object.pin.empty() || object.pin == "Q"))) {
                        group.bits.insert(group.bits.end(), object.bits.begin(), object.bits.end());
                        return true;
                    }
                    return object.kind == ObjectKind::Pin && appendRegisterInput(object, group.registerInputs);
                };
                if (!collection.hasObjects || collection.hasLiteralListItems ||
                    !std::ranges::all_of(collection.objects, append)) {
                    diag("CON-UNSUPPORTED-OPTION", a.flags.contains("-quiet") ? Severity::Info : Severity::Warning,
                         name + ": -through requires nets or supported pins; the exception was skipped", cmd.line);
                    return false;
                }
            }
        }
        bool fromNamed = false, toNamed = false; // registers, pins or ports named on the side
        bool rejectedFromEndpoint = false, rejectedToEndpoint = false;
        const auto rejectEndpoint = [&](const Object& object, bool from, const std::string& option) {
            const auto invalidDirection = from ? ir::PortDir::Out : ir::PortDir::In;
            std::string label;
            if (object.kind == ObjectKind::Port && !object.scopedPort && object.direction == invalidDirection) {
                label = from ? "output-only top-level port" : "input-only top-level port";
            }
            else if (object.kind == ObjectKind::Pin && !object.pin.empty()) {
                const bool supported = from ? object.pin == "C" || object.pin == "Q" : endpointRole(object.pin).has_value();
                if (supported)
                    return false;
                label = "register pin";
            }
            else {
                return false;
            }
            diag("CON-UNMATCHED", Severity::Warning, name + " " + option + ": " + label + " '" + object.name +
                 (from ? "' cannot serve as a startpoint" : "' cannot serve as an endpoint"), cmd.line);
            return true;
        };
        // "-from *" / "-to *": everything, as if the side were not given
        auto given = [&](const std::string& opt) {
            const auto it = a.opts.find(opt);
            return it != a.opts.end() && !std::ranges::all_of(it->second, [](const Value& v) {
                return !v.hasObjects && v.text == "*";
            });
        };
        const bool hasFrom = given(fromOption), hasTo = given(toOption);
        for (const auto& v : a.opts.at(fromOption))
            for (const auto& o : v.objects) {
                if (o.kind == ObjectKind::Clock) {
                    collectClockObject(o, e.fromClocks, e.fromClockBits, e.fromClockQueries);
                    continue;
                }
                if (scope.fromEdge) {
                    diag("CON-PARSE", Severity::Error, name + ": " + fromOption + " expects clock objects", cmd.line);
                    return true;
                }
                if (rejectEndpoint(o, true, fromOption)) {
                    rejectedFromEndpoint = true;
                    continue;
                }
                fromNamed = true;
                if (o.kind == ObjectKind::Pin && o.pin.empty()) {
                    e.fromPins.insert(e.fromPins.end(), o.bits.begin(), o.bits.end());
                    continue;
                }
                // Flip-flop cells and their clock or output pins identify the Q bits.
                const auto bits = o.kind == ObjectKind::Cell || !o.pin.empty() ? flipFlopBits(o) : o.bits;
                e.from.insert(e.from.end(), bits.begin(), bits.end());
            }
        const bool noSourceBits = fromNamed && e.from.empty() && e.fromPins.empty();
#if defined(__APPLE__)
        if (reportVivadoDelay && e.maxDelay) {
            TimingBoundary boundary = TimingBoundary::None;
            bool mixed = false;
            for (const auto& target : a.opts.at(toOption)) {
                mixed |= target.objects.empty();
                for (const auto& pin : target.objects) {
                    const auto kind = resolver_->timingBoundary(pin);
                    if (kind == TimingBoundary::None) {
                        mixed = true;
                        continue;
                    }
                    mixed |= boundary != TimingBoundary::None && boundary != kind;
                    boundary = kind;
                }
            }
            if (boundary != TimingBoundary::None) {
                if (mixed) {
                    diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                         name + ": -to mixes hardware boundary pins with other endpoints; the limit was skipped", cmd.line);
                    return false;
                }
                const bool emptyStart = std::ranges::any_of(a.opts.at(fromOption), [](const Value& v) {
                    return v.hasObjects && v.objects.empty();
                });
                if (emptyStart || noSourceBits || (hasFrom && !e.hasFrom()) || rejectedFromEndpoint) {
                    if (!rejectedFromEndpoint)
                        diag("CON-UNMATCHED", Severity::Info,
                             name + ": -from has an unresolved startpoint; the limit was skipped", cmd.line);
                    return true;
                }
                // These inputs terminate outside the fabric register graph.
                out_.boundaryMaxDelays.push_back({std::move(*e.maxDelay), e.loc, false, boundary,
                                                 delayClockEndpoints(a, fromOption, toOption)});
                return true;
            }
        }
#endif
        for (const auto& v : a.opts.at(toOption))
            for (const auto& o : v.objects) {
                if (o.kind == ObjectKind::Clock) {
                    collectClockObject(o, e.toClocks, e.toClockBits, e.toClockQueries);
                    continue;
                }
                if (scope.toEdge) {
                    diag("CON-PARSE", Severity::Error, name + ": " + toOption + " expects clock objects", cmd.line);
                    return true;
                }
                if (rejectEndpoint(o, false, toOption)) {
                    rejectedToEndpoint = true;
                    continue;
                }
                toNamed = true;
                if (o.kind == ObjectKind::Cell) {
                    for (const auto& b : flipFlopBits(o))
                        e.to.push_back({b, EndpointRole::Any});
                }
                else if (!o.pin.empty()) {
                    appendRegisterInput(o, e.to);
                }
                else if (o.kind == ObjectKind::Pin) {
                    // a port of an instance (a modelled primitive such as
                    // FDPE): the flip-flops inside it that the port feeds
                    const std::string inside = o.name.substr(0, o.name.rfind('/') + 1);
                    for (const auto& p : resolver_->portLoads(o))
                        if (p.name.starts_with(inside))
                            appendRegisterInput(p, e.to);
                }
                else {
                    const auto role = o.kind == ObjectKind::Port ? EndpointRole::Port : EndpointRole::Any;
                    for (const auto& b : o.bits)
                        e.to.push_back({b, role});
                }
            }
        const bool fromEmpty = hasFrom && !e.hasFrom();
        const bool toEmpty = hasTo && !e.hasTo();
        if ((fromEmpty && rejectedFromEndpoint) || (toEmpty && rejectedToEndpoint))
            return true;
        if (noSourceBits || (toNamed && e.to.empty()) || fromEmpty || toEmpty || (!hasFrom && !hasTo && e.through.empty())) {
            // a query that matched nothing has reported that already
            const auto& option = fromEmpty || noSourceBits ? fromOption : toOption;
            const auto& side = a.opts.at(option);
            const bool reported = !side.empty() && std::ranges::all_of(side, [](const Value& v) { return v.hasObjects; });
            const std::string kinds = scope.isRestricted() ? "clock, register, pin or port" : "register, pin or port";
            diag("CON-UNMATCHED", reported ? Severity::Info : Severity::Warning,
                 name + ": " + option + " matches no " + kinds + "; the exception is not used",
                 cmd.line);
            return true;
        }
        out_.pathExceptions.push_back(std::move(e));
        return true;
    }

#if defined(__APPLE__)
    bool reportMulticycle(const Command& cmd) {
        const std::string name = "set_multicycle_path";
        const ArgSpec spec = {
            {"-setup", false}, {"-hold", false}, {"-start", false}, {"-end", false}, {"-rise", false}, {"-fall", false},
            {"-reset_path", false}, {"-quiet", false}, {"-verbose", false},
            {"-from", true}, {"-rise_from", true}, {"-fall_from", true}, {"-to", true}, {"-rise_to", true},
            {"-fall_to", true}, {"-through", true}, {"-rise_through", true}, {"-fall_through", true}};
        const auto earlierUnmatched = unmatchedCount_;
        ArgOrder order;
        auto args = parseArgs(cmd, name, spec, false, &order);
        if (out_.quartus)
            return false;
        out_.hasVivadoMulticycles = true;
        if (!args.valid)
            return false;
        const bool quiet = args.flags.contains("-quiet");
        const auto severity = quiet ? Severity::Info : Severity::Warning;
        if (args.flags.contains("-reset_path")) {
            diag(kUnmodeledClockConstraintCode, Severity::Info,
                 "Review timing exception precedence after skipped set_multicycle_path -reset_path", cmd.line);
            diag("CON-UNSUPPORTED-OPTION", severity, name + ": -reset_path requires timing exception precedence", cmd.line);
            return false;
        }
        if ((args.flags.contains("-setup") && args.flags.contains("-hold")) ||
            (args.flags.contains("-start") && args.flags.contains("-end"))) {
            diag("CON-PARSE", Severity::Error, name + ": conflicting timing check or reference options", cmd.line);
            return false;
        }
        const auto cycles = args.positional.size() == 1 && !args.positional.front().hasObjects
            ? toInteger(args.positional.front().text) : std::nullopt;
        if (!cycles) {
            diag("CON-PARSE", Severity::Error, name + " requires one integer cycle multiplier", cmd.line);
            return false;
        }

        const bool hold = args.flags.contains("-hold");
        const bool start = args.flags.contains("-start") || (hold && !args.flags.contains("-end"));
        const bool rise = args.flags.contains("-rise"), fall = args.flags.contains("-fall");
        MulticyclePath path{{file_, cmd.line, 0}, curScope_, *cycles, hold, start, quiet, false,
                            rise == fall ? "" : (rise ? "rise" : "fall"), {}};
        for (const auto& [option, index] : order) {
            auto& value = args.opts.at(option)[index];
            if (rejectMixedCollection(value, name + " " + option, cmd.line))
                return false;
            const bool through = option.ends_with("through");
            if (!value.hasObjects) {
                if (through) {
                    auto selected = objectsOf(value, cmd, name + " " + option);
                    if (!selected)
                        return false;
                    value = objectsValue(std::move(*selected));
                }
                else {
                    std::vector<Object> clocks;
                    for (auto& clockName : splitList(value.text)) {
                        Object clock{ObjectKind::Clock, std::move(clockName), {}};
                        clock.clockDeclarationLimit = out_.lastClockDeclarationId;
                        clocks.push_back(std::move(clock));
                    }
                    value = clockCollectionValue(std::move(clocks));
                }
            }
            if (value.objects.empty()) {
                diag("CON-UNMATCHED", severity, name + " " + option + ": no objects selected", cmd.line);
                return false;
            }
            MulticycleSelector selector{option, value.text, {}};
            for (auto& object : value.objects) {
                if ((through && (object.kind == ObjectKind::Clock || object.kind == ObjectKind::Port)) ||
                    (!through && object.kind == ObjectKind::Net)) {
                    diag("CON-UNSUPPORTED-OPTION", severity,
                         name + " " + option + ": '" + object.name + "' is not a supported timing object", cmd.line);
                    return false;
                }
                if (object.kind == ObjectKind::Clock) {
                    auto query = std::make_shared<ClockQuery>();
                    query->candidates.push_back(std::move(object));
                    selector.clockQueries.push_back(std::move(query));
                }
            }
            path.selectors.push_back(std::move(selector));
        }
        path.partialSelectors = unmatchedCount_ != earlierUnmatched;
        out_.multicyclePaths.push_back(std::move(path));
        return true;
    }
#endif

    bool addClockGroups(const Command& cmd) {
        Args a = parseArgs(cmd, "set_clock_groups",
                           {{"-name", true}, {"-group", true}, {"-asynchronous", false}, {"-logically_exclusive", false},
                            {"-physically_exclusive", false}, {"-exclusive", false}, {"-allow_paths", false},
                            {"-comment", true}, {"-quiet", false}, {"-verbose", false}});
        if (!a.valid) {
            if (!a.deferredOperand)
                diag("CON-CLOCK-GROUP-ARGS", Severity::Info, "set_clock_groups skipped because an option was invalid",
                     cmd.line);
            return false;
        }
        if (!a.positional.empty()) {
            diag("CON-PARSE", Severity::Error, "set_clock_groups skipped because of an unexpected positional argument",
                 cmd.line);
            return false;
        }
        if (a.flags.contains("-allow_paths")) {
            diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                 "set_clock_groups: -allow_paths is unsupported; the declaration was skipped", cmd.line);
            return false;
        }
        ClockGroups g;
        g.loc = {file_, cmd.line, 0};
        if (a.opts.contains("-name"))
            g.name = a.opts["-name"].back().text;
        if (a.flags.contains("-exclusive")) {
            // Quartus' -exclusive: documented as an alias of -logically_exclusive, kept for old
            // scripts, and used to cut paths between unrelated clocks (Quartus' Timing Analyzer
            // treats all clock groups alike). Read as -asynchronous, so that the crossings between
            // the groups are still checked rather than hidden as exclusive.
            diag("CON-EXCLUSIVE-AS-ASYNC", Severity::Info,
                 "set_clock_groups -exclusive (Quartus) is read as -asynchronous: the crossings between the groups "
                 "are checked; use -logically_exclusive or -physically_exclusive for clocks that are never active "
                 "together",
                 cmd.line);
            if (!a.flags.contains("-logically_exclusive") && !a.flags.contains("-physically_exclusive"))
                a.flags.insert("-asynchronous");
        }
        const int kinds = static_cast<int>(a.flags.contains("-asynchronous")) +
                          static_cast<int>(a.flags.contains("-logically_exclusive")) +
                          static_cast<int>(a.flags.contains("-physically_exclusive"));
        if (kinds != 1) {
            diag("CON-PARSE", Severity::Error,
                 "set_clock_groups needs exactly one of -asynchronous, -logically_exclusive, -physically_exclusive",
                 cmd.line);
            return false;
        }
        g.kind = a.flags.contains("-asynchronous")          ? GroupKind::Asynchronous
                 : a.flags.contains("-logically_exclusive") ? GroupKind::LogicallyExclusive
                                                            : GroupKind::PhysicallyExclusive;
        for (const auto& gv : a.opts["-group"]) {
            if (rejectMixedCollection(gv, "set_clock_groups -group", cmd.line))
                return false;
            std::vector<std::string> names;
            std::vector<BitRef> bits;
            std::vector<ClockQueryRef> queries;
            if (gv.hasObjects) {
                for (const auto& o : gv.objects) {
                    if (o.kind != ObjectKind::Clock) {
                        diag("CON-PARSE", Severity::Error,
                             "set_clock_groups skipped because -group expects clock names or clock objects",
                             cmd.line);
                        return false;
                    }
                    collectClockObject(o, names, bits, queries);
                }
            }
            else {
                names = splitList(gv.text);
            }
            g.groups.push_back(std::move(names));
            if (!bits.empty()) {
                g.memberBits.resize(g.groups.size());
                g.memberBits.back() = std::move(bits);
            }
            if (!queries.empty()) {
                g.memberQueries.resize(g.groups.size());
                g.memberQueries.back() = std::move(queries);
            }
        }
        if (g.groups.empty()) {
            diag("CON-PARSE", Severity::Error, "set_clock_groups without -group", cmd.line);
            return false;
        }
        out_.groups.push_back(std::move(g));
        return true;
    }

    // ------------------------------------------------------------------
    // expr
    // ------------------------------------------------------------------

    struct ExprError : std::runtime_error {
        using std::runtime_error::runtime_error;
    };

    struct ExprSubstitutionFailure {};

    struct ExprValue {
        bool num = false;
        bool integer = false;
        double d = 0;
        std::string s;
        bool deferredNumber = false;
        DeferredTimingValueRef expression;
    };

    static ExprValue exprValue(std::string text, bool deferred = false) {
        if (deferred)
            return numberValue(std::nan(""), false, true);
        ExprValue v;
        std::string t = text;
        t.erase(0, t.find_first_not_of(" \t\n"));
        t.erase(t.find_last_not_of(" \t\n") + 1);
        if (auto n = toNumber(t)) {
            v.num = true;
            v.d = *n;
            v.integer = t.find_first_of(".eEnNiI") == std::string::npos ||
                        (t.starts_with("0x") || t.starts_with("0X"));
        }
        v.s = std::move(text);
        return v;
    }

    static ExprValue exprValue(const Value& value) {
        auto result = exprValue(value.text, !value.deferredPeriods.empty());
        if (isDeferredDelay(value))
            result.expression = value.deferredPeriods.front().expression;
        return result;
    }

    static ExprValue numberValue(double d, bool integer, bool deferred = false) {
        ExprValue v;
        v.num = true;
        v.integer = integer && !deferred;
        v.d = deferred ? std::nan("") : d;
        v.deferredNumber = deferred;
        return v;
    }

    static std::string formatNumber(const ExprValue& v) {
        const double limit = std::ldexp(1.0, std::numeric_limits<long long>::digits);
        if (v.integer && v.d >= -limit && v.d < limit)
            return std::to_string(static_cast<long long>(v.d));
        if (std::isnan(v.d))
            return "nan";
        char buf[64];
        auto [end, ec] = std::to_chars(buf, buf + sizeof buf, v.d);
        std::string out(buf, ec == std::errc{} ? end : buf);
        if (out.find_first_of(".eni") == std::string::npos)
            out += ".0";
        return out;
    }

    static bool truth(const ExprValue& v) {
        if (v.num) {
            if (std::isnan(v.d))
                throw ExprError("expected a boolean value but got NaN");
            return v.d != 0;
        }
        std::string t;
        for (char c : v.s)
            if (!std::isspace(static_cast<unsigned char>(c)))
                t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (t == "true" || t == "yes" || t == "on")
            return true;
        if (t == "false" || t == "no" || t == "off")
            return false;
        throw ExprError("expected a boolean value but got \"" + v.s + "\"");
    }

    /// Recursive-descent evaluator of Tcl expressions. Substitutes $var and
    /// [command] itself (braced expressions arrive unsubstituted).
    class ExprParser {
    public:
        ExprParser(Interp& in, std::string_view s, std::uint32_t line, std::span<const DeferredPeriod> deferredOffsets)
            : in_(in), s_(s), line_(line), deferredOffsets_(deferredOffsets), failuresBefore_(in.commandValueFailures_) {}

        ExprValue parse() {
            ExprValue v = ternary(true);
            skip();
            if (i_ < s_.size())
                throw ExprError("unexpected '" + std::string(s_.substr(i_)) + "'");
            return v;
        }

    private:
        ExprValue substitutedValue(const Value& value, std::uint32_t line) const {
            if (in_.commandValueFailures_ != failuresBefore_)
                throw ExprSubstitutionFailure{};
            if (in_.hasClockObjects(value))
                return exprValue(in_.clockText(value, "Tcl expression", line));
            return exprValue(value);
        }

        void skip() {
            while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_])))
                ++i_;
        }
        bool eat(std::string_view op) {
            skip();
            if (s_.substr(i_).starts_with(op)) {
                // do not split '<=' into '<' '=' or '&&' into '&'
                i_ += op.size();
                return true;
            }
            return false;
        }
        static double need(const ExprValue& v, const char* op) {
            if (!v.num)
                throw ExprError(std::string("can't use non-numeric string \"") + v.s + "\" as operand of \"" + op + "\"");
            return v.d;
        }

        static bool knownOrDeferred(const ExprValue& v) { return std::isfinite(v.d) || v.deferredNumber; }

        static bool hasDeferredOperand(const ExprValue& a, const ExprValue& b) {
            const bool deferred = a.deferredNumber || b.deferredNumber;
            if (deferred && (!knownOrDeferred(a) || !knownOrDeferred(b)))
                throw ExprError("non-finite operand in a deferred clock expression");
            return deferred;
        }

        static ExprValue deferred() {
            return numberValue(std::nan(""), false, true);
        }

        const DeferredPeriod* deferredPeriod(std::size_t first, std::size_t last) const {
            const auto it = std::ranges::lower_bound(deferredOffsets_, first, {}, &DeferredPeriod::offset);
            return it != deferredOffsets_.end() && it->offset < last ? &*it : nullptr;
        }

        static ExprValue arithmetic(char op, const ExprValue& a, const ExprValue& b) {
            const auto apply = [op](TimingNumber lhs, TimingNumber rhs) {
                const auto x = lhs.value, y = rhs.value;
                const bool integers = lhs.integer && rhs.integer;
                switch (op) {
                    case '+': return TimingNumber{x + y, integers};
                    case '-': return TimingNumber{x - y, integers};
                    case '*': return TimingNumber{x * y, integers};
                    case '/': return TimingNumber{integers ? std::floor(x / y) : x / y, integers};
                    default: return TimingNumber{x - y * std::floor(x / y), integers};
                }
            };
            const char name[] = {op, 0};
            const TimingNumber lhs{need(a, name), a.integer}, rhs{need(b, name), b.integer};
            if ((op == '/' || op == '%') && lhs.integer && rhs.integer && rhs.value == 0)
                throw ExprError("divide by zero");
            if (!hasDeferredOperand(a, b)) {
                const auto result = apply(lhs, rhs);
                return numberValue(result.value, result.integer);
            }
            auto result = deferred();
            if ((a.deferredNumber && !a.expression) || (b.deferredNumber && !b.expression))
                return result;
            const auto nodes = 1 + (a.expression ? a.expression->nodes : 0U) + (b.expression ? b.expression->nodes : 0U);
            if (nodes <= 64) {
                std::vector<std::shared_ptr<const std::vector<Object>>> periodOperands;
                for (const auto& operand : {a.expression, b.expression})
                    if (operand)
                        std::ranges::copy(operand->periodOperands, std::back_inserter(periodOperands));
                result.expression = std::make_shared<DeferredTimingValue>(DeferredTimingValue{
                    [apply, lhs, rhs, left = a.expression, right = b.expression](const ClockPeriodLookup& lookup)
                        -> std::optional<TimingNumber> {
                        const auto x = left ? left->evaluate(lookup) : std::optional(lhs);
                        const auto y = right ? right->evaluate(lookup) : std::optional(rhs);
                        if (!x || !y)
                            return std::nullopt;
                        const auto value = apply(*x, *y);
                        return std::isfinite(value.value) ? std::optional(value) : std::nullopt;
                    }, nodes, std::move(periodOperands)});
            }
            return result;
        }

        // Parse both sides for syntax, with substitutions and evaluation
        // enabled only for operands selected by a known Boolean value.
        ExprValue ternary(bool evaluate) {
            ExprValue c = lor(evaluate);
            if (!eat("?"))
                return c;
            const bool known = evaluate && !c.deferredNumber;
            const bool thenBranch = known && truth(c);
            ExprValue a = ternary(thenBranch);
            if (!eat(":"))
                throw ExprError("missing ':' in ?: expression");
            ExprValue b = ternary(known && !thenBranch);
            if (!known)
                return evaluate ? deferred() : ExprValue{};
            return thenBranch ? a : b;
        }
        ExprValue lor(bool evaluate) {
            ExprValue a = land(evaluate);
            while (eat("||")) {
                const bool known = evaluate && !a.deferredNumber;
                const bool readRight = known && !truth(a);
                ExprValue b = land(readRight);
                if (known)
                    a = readRight && b.deferredNumber ? deferred() : numberValue(!readRight || truth(b) ? 1 : 0, true);
                else if (a.deferredNumber)
                    a = deferred();
            }
            return a;
        }
        ExprValue land(bool evaluate) {
            ExprValue a = equality(evaluate);
            while (eat("&&")) {
                const bool known = evaluate && !a.deferredNumber;
                const bool readRight = known && truth(a);
                ExprValue b = equality(readRight);
                if (known)
                    a = readRight && b.deferredNumber ? deferred() : numberValue(readRight && truth(b) ? 1 : 0, true);
                else if (a.deferredNumber)
                    a = deferred();
            }
            return a;
        }
        ExprValue equality(bool evaluate) {
            ExprValue a = relational(evaluate);
            for (;;) {
                skip();
                std::string op;
                for (const char* o : {"==", "!=", "eq ", "ne "})
                    if (s_.substr(i_).starts_with(o)) {
                        op = o;
                        break;
                    }
                if (op.empty())
                    return a;
                i_ += op.size();
                ExprValue b = relational(evaluate);
                if (!evaluate)
                    continue;
                if (a.deferredNumber || b.deferredNumber) {
                    a = deferred();
                    continue;
                }
                bool eq = false;
                if ((op == "==" || op == "!=") && a.num && b.num)
                    eq = a.d == b.d;
                else
                    eq = (a.num ? formatNumber(a) : a.s) == (b.num ? formatNumber(b) : b.s);
                const bool negate = op == "!=" || op == "ne ";
                a = numberValue(eq != negate ? 1 : 0, true);
            }
        }
        ExprValue relational(bool evaluate) {
            ExprValue a = additive(evaluate);
            for (;;) {
                skip();
                std::string op;
                for (const char* o : {"<=", ">=", "<", ">"})
                    if (s_.substr(i_).starts_with(o) && !s_.substr(i_).starts_with("<<") &&
                        !s_.substr(i_).starts_with(">>")) {
                        op = o;
                        break;
                    }
                if (op.empty())
                    return a;
                i_ += op.size();
                ExprValue b = additive(evaluate);
                if (!evaluate)
                    continue;
                if (a.deferredNumber || b.deferredNumber) {
                    a = deferred();
                    continue;
                }
                const auto compare = [&](const auto& left, const auto& right) {
                    return op == "<" ? left < right : op == ">" ? left > right :
                           op == "<=" ? left <= right : left >= right;
                };
                const bool r = a.num && b.num ? compare(a.d, b.d) : compare(a.s, b.s);
                a = numberValue(r ? 1 : 0, true);
            }
        }
        ExprValue additive(bool evaluate) {
            ExprValue a = multiplicative(evaluate);
            for (;;) {
                skip();
                if (i_ >= s_.size() || (s_[i_] != '+' && s_[i_] != '-'))
                    return a;
                const char op = s_[i_++];
                ExprValue b = multiplicative(evaluate);
                if (!evaluate)
                    continue;
                a = arithmetic(op, a, b);
            }
        }
        ExprValue multiplicative(bool evaluate) {
            ExprValue a = unary(evaluate);
            for (;;) {
                skip();
                if (i_ >= s_.size() || (s_[i_] != '*' && s_[i_] != '/' && s_[i_] != '%') ||
                    s_.substr(i_).starts_with("**"))
                    return a;
                const char op = s_[i_++];
                ExprValue b = unary(evaluate);
                if (!evaluate)
                    continue;
                a = arithmetic(op, a, b);
            }
        }
        ExprValue unary(bool evaluate) {
            skip();
            if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+' || s_[i_] == '!')) {
                const char op = s_[i_++];
                ExprValue v = unary(evaluate);
                if (!evaluate)
                    return v;
                if (v.deferredNumber)
                    return op == '!' ? deferred() : op == '-' ? arithmetic('-', numberValue(0, true), v) : v;
                if (op == '!')
                    return numberValue(truth(v) ? 0 : 1, true);
                const double x = need(v, op == '-' ? "-" : "+");
                return numberValue(op == '-' ? -x : x, v.integer, v.deferredNumber);
            }
            return primary(evaluate);
        }
        ExprValue primary(bool evaluate) {
            skip();
            if (i_ >= s_.size())
                throw ExprError("missing operand");
            const char c = s_[i_];
            if (c == '(') {
                ++i_;
                ExprValue v = ternary(evaluate);
                if (!eat(")"))
                    throw ExprError("missing ')'");
                return v;
            }
            if (c == '$') {
                const auto start = i_;
                const auto variable = scanTclVariable(s_, i_);
                if (variable.error)
                    throw ExprError(variable.error);
                i_ = variable.end;
                if (!evaluate)
                    return {};
                const auto variableLine = line_ + static_cast<std::uint32_t>(std::ranges::count(s_.substr(0, start), '\n'));
                return substitutedValue(in_.substVariable(variable, variableLine, 0), variableLine);
            }
            if (c == '[') {
                const auto start = i_;
                const auto close = matchingTclDelimiter(s_, i_);
                if (close == std::string::npos)
                    throw ExprError("missing ']'");
                const auto command = s_.substr(i_ + 1, close - i_ - 1);
                i_ = close + 1;
                if (!evaluate)
                    return {};
                if (deferredPeriod(start, close))
                    return deferred();
                const auto commandLine = line_ + static_cast<std::uint32_t>(std::ranges::count(s_.substr(0, start), '\n'));
                return substitutedValue(in_.runScript(command, commandLine, true), commandLine);
            }
            if (c == '"') {
                const auto start = i_;
                std::size_t j = i_ + 1;
                while (j < s_.size() && s_[j] != '"') {
                    if (s_[j] == '[') {
                        const auto close = matchingTclDelimiter(s_, j);
                        if (close == std::string_view::npos)
                            throw ExprError("missing ']' in quoted expression");
                        j = close + 1;
                    }
                    else if (s_[j] == '$') {
                        const auto variable = scanTclVariable(s_, j);
                        if (variable.error)
                            throw ExprError(variable.error);
                        j = variable.end;
                    }
                    else
                        j += s_[j] == '\\' ? 2U : 1U;
                }
                if (j >= s_.size())
                    throw ExprError("missing '\"'");
                const auto wordLine = line_ + static_cast<std::uint32_t>(std::ranges::count(s_.substr(0, start), '\n'));
                Word w{Word::Kind::Quoted, std::string(s_.substr(i_ + 1, j - i_ - 1)), wordLine};
                i_ = j + 1;
                if (!evaluate)
                    return {};
                auto value = in_.subst(w, line_);
                auto result = substitutedValue(value, wordLine);
                if (const auto* marker = deferredPeriod(start, j)) {
                    result = deferred();
                    if (value.text == "nan")
                        result.expression = marker->expression;
                }
                return result;
            }
            if (c == '{') {
                int depth = 0;
                std::size_t j = i_;
                for (; j < s_.size(); ++j) {
                    if (s_[j] == '{')
                        ++depth;
                    else if (s_[j] == '}' && --depth == 0)
                        break;
                }
                if (j >= s_.size())
                    throw ExprError("missing '}'");
                const auto body = s_.substr(i_ + 1, j - i_ - 1);
                const auto* marker = deferredPeriod(i_, j);
                ExprValue v = exprValue(std::string(body), marker != nullptr);
                if (marker && body == "nan")
                    v.expression = marker->expression;
                i_ = j + 1;
                return v;
            }
            if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
                std::size_t j = i_;
                while (j < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[j])) || s_[j] == '.' ||
                                         ((s_[j] == '-' || s_[j] == '+') && (s_[j - 1] == 'e' || s_[j - 1] == 'E'))))
                    ++j;
                ExprValue v = exprValue(std::string(s_.substr(i_, j - i_)));
                if (!v.num)
                    throw ExprError("invalid number \"" + v.s + "\"");
                i_ = j;
                return v;
            }
            if (std::isalpha(static_cast<unsigned char>(c))) {
                const auto start = i_;
                std::size_t j = i_;
                while (j < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[j])) || s_[j] == '_'))
                    ++j;
                std::string word(s_.substr(i_, j - i_));
                i_ = j;
                skip();
                if (i_ < s_.size() && s_[i_] == '(') {
                    ++i_;
                    std::vector<ExprValue> args;
                    skip();
                    if (i_ < s_.size() && s_[i_] == ')')
                        ++i_;
                    else {
                        for (;;) {
                            args.push_back(ternary(evaluate));
                            if (eat(")"))
                                break;
                            if (!eat(","))
                                throw ExprError("missing ')' after the arguments of " + word + "()");
                        }
                    }
                    return evaluate ? call(word, args) : ExprValue{};
                }
                std::string lower;
                for (char ch : word)
                    lower += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (lower == "nan") {
                    const auto* marker = deferredPeriod(start, start + word.size());
                    auto result = numberValue(std::nan(""), false, marker != nullptr);
                    if (marker)
                        result.expression = marker->expression;
                    return result;
                }
                if (lower == "inf")
                    return numberValue(HUGE_VAL, false);
                ExprValue v;
                v.s = word;
                truth(v); // only boolean words are valid barewords
                return v;
            }
            throw ExprError("unexpected '" + std::string(1, c) + "'");
        }
        static ExprValue call(const std::string& f, const std::vector<ExprValue>& a) {
            auto result = callImmediate(f, a);
            if (!result.deferredNumber)
                return result;
            unsigned nodes = 1;
            std::vector<std::shared_ptr<const std::vector<Object>>> periodOperands;
            for (const auto& arg : a) {
                if (arg.deferredNumber && !arg.expression)
                    return result;
                if (arg.expression) {
                    nodes += arg.expression->nodes;
                    std::ranges::copy(arg.expression->periodOperands, std::back_inserter(periodOperands));
                }
                if (nodes > 64)
                    return result;
            }
            result.expression = std::make_shared<DeferredTimingValue>(DeferredTimingValue{
                [f, a](const ClockPeriodLookup& lookup) -> std::optional<TimingNumber> {
                    auto resolved = a;
                    for (auto& arg : resolved) {
                        if (!arg.expression)
                            continue;
                        const auto value = arg.expression->evaluate(lookup);
                        if (!value)
                            return std::nullopt;
                        arg = numberValue(value->value, value->integer);
                    }
                    const auto value = callImmediate(f, resolved);
                    return std::isfinite(value.d) ? std::optional(TimingNumber{value.d, value.integer}) : std::nullopt;
                }, nodes, std::move(periodOperands)});
            return result;
        }

        static ExprValue callImmediate(const std::string& f, const std::vector<ExprValue>& a) {
            auto arg = [&](std::size_t k) { return need(a.at(k), f.c_str()); };
            const bool deferred = std::ranges::any_of(a, &ExprValue::deferredNumber);
            if (deferred && !std::ranges::all_of(a, knownOrDeferred))
                throw ExprError("non-finite operand in a deferred clock expression");
            auto count = [&](std::size_t n) {
                if (a.size() != n)
                    throw ExprError("wrong number of arguments to " + f + "()");
            };
            if (f == "min" || f == "max") {
                if (a.empty())
                    throw ExprError(f + "() needs arguments");
                ExprValue r = numberValue(arg(0), a[0].integer, deferred);
                for (std::size_t k = 1; k < a.size(); ++k) {
                    const double x = arg(k);
                    if (std::isnan(x) || std::isnan(r.d))
                        r = numberValue(std::nan(""), false, deferred);
                    else if (f == "min" ? x < r.d : x > r.d)
                        r = numberValue(x, a[k].integer);
                }
                return r;
            }
            if (f == "abs") {
                count(1);
                return numberValue(std::fabs(arg(0)), a[0].integer, deferred);
            }
            if (f == "int" || f == "round" || f == "floor" || f == "ceil") {
                count(1);
                const double x = arg(0);
                const double r = f == "int" ? std::trunc(x) : f == "round" ? std::round(x) : f == "floor" ? std::floor(x) : std::ceil(x);
                return numberValue(r, f == "int" || f == "round", deferred);
            }
            if (f == "double") {
                count(1);
                return numberValue(arg(0), false, deferred);
            }
            if (f == "sqrt") {
                count(1);
                return numberValue(std::sqrt(arg(0)), false, deferred);
            }
            if (f == "pow") {
                count(2);
                return numberValue(std::pow(arg(0), arg(1)), false, deferred);
            }
            throw ExprError("unknown math function \"" + f + "\"");
        }

        Interp& in_;
        std::string_view s_;
        std::uint32_t line_;
        std::span<const DeferredPeriod> deferredOffsets_;
        std::size_t failuresBefore_;
        std::size_t i_ = 0;
    };

    /// Evaluates an expression; reports CON-PARSE and returns nullopt on error.
    std::optional<ExprValue> evalExpr(std::string_view text, std::uint32_t line, const std::string& ctx,
                                      std::span<const DeferredPeriod> deferredOffsets = {}) {
        try {
            return ExprParser(*this, text, line, deferredOffsets).parse();
        }
        catch (const ExprSubstitutionFailure&) {
            return exprValue(deferredTclValue());
        }
        catch (const ExprError& e) {
            diag("CON-PARSE", Severity::Warning, ctx + ": " + e.what(), line);
            return std::nullopt;
        }
    }

    Value runBody(const Word& w, std::uint32_t line) {
        const auto body = subst(w, line);
        const auto bodyLine = w.line ? w.line : line;
        if (!body.deferredPeriods.empty())
            return unresolvedTclValue("Tcl script body", bodyLine);
        return runScript(body.text, bodyLine);
    }

    bool loopBodyBreaks(const Word& body, std::uint32_t line, bool consumeContinue = true) {
        try {
            runBody(body, line);
        }
        catch (const TclCompletion& completion) {
            if (completion.level == 0 && completion.code == TclCode::Break)
                return true;
            if (completion.level != 0 || completion.code != TclCode::Continue || !consumeContinue)
                throw;
        }
        return false;
    }

    Value exprCmd(const Command& cmd) {
        Value expression;
        for (std::size_t i = 1; i < cmd.words.size(); ++i) {
            if (i > 1)
                expression.text += ' ';
            appendValueText(expression, clockText(subst(cmd.words[i], cmd.line), "expr", cmd.line));
        }
        auto v = evalExpr(expression.text, cmd.line, "expr", expression.deferredPeriods);
        if (!v)
            return failedCommandValue();
        if (v->deferredNumber)
            return v->expression ? deferredPeriodValue(v->expression) : deferredTclValue();
        return Value{v->num ? formatNumber(*v) : v->s, {}, false};
    }

    Value unresolvedTclValue(std::string_view command, std::uint32_t line) {
        diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
             std::string(command) + " depends on a value unavailable while reading constraints", line);
        return deferredTclValue();
    }

    Value regexpCmd(const Command& cmd) {
#ifdef OPENCDC_HAS_TCL_REGEXP
        std::vector<std::string> arguments;
        arguments.reserve(cmd.words.size() - 1);
        for (const auto& word : std::span(cmd.words).subspan(1)) {
            auto value = clockText(subst(word, cmd.line), "regexp", cmd.line);
            if (!value.deferredPeriods.empty())
                return unresolvedTclValue("regexp", cmd.line);
            arguments.push_back(std::move(value.text));
        }
        auto result = runTclRegexp(arguments);
        if (result.error) {
            diag("CON-PARSE", Severity::Error, "regexp: " + result.text, cmd.line);
            return {};
        }
        for (auto& [name, value] : result.captures) {
            auto* destination = variableForWrite(name, cmd.line);
            if (!destination)
                return deferredTclValue();
            *destination = Value{std::move(value), {}, false};
        }
        return Value{std::move(result.text), {}, false};
#else
        diag("CON-UNSUPPORTED-COMMAND", Severity::Warning, "regexp is unavailable in this build", cmd.line);
        return {};
#endif
    }

    enum class Condition { False, True, Deferred, Invalid };

    Condition condition(const Word& w, std::uint32_t line, const char* ctx) {
        const auto exprLine = w.line ? w.line : line;
        const auto expression = clockText(subst(w, line), ctx, exprLine);
        const auto v = evalExpr(expression.text, exprLine, ctx, expression.deferredPeriods);
        if (!v)
            return Condition::Invalid;
        if (v->deferredNumber) {
            diag("CON-TCL-DEFERRED-CONDITION", Severity::Warning,
                 std::string(ctx) + " depends on a value unavailable while reading constraints", exprLine);
            return Condition::Deferred;
        }
        try {
            return truth(*v) ? Condition::True : Condition::False;
        }
        catch (const ExprError& e) {
            diag("CON-PARSE", Severity::Warning, std::string(ctx) + ": " + e.what(), exprLine);
            return Condition::Invalid;
        }
    }

    /// if expr ?then? body ?elseif expr ?then? body ...? ?else? ?body?
    Value ifCmd(const Command& cmd) {
        const auto& w = cmd.words;
        std::size_t i = 1;
        for (;;) {
            if (i >= w.size()) {
                diag("CON-PARSE", Severity::Error, "if: missing condition", cmd.line);
                return {};
            }
            auto c = condition(w[i], cmd.line, "if");
            ++i;
            if (i < w.size() && keyword(w[i], "then"))
                ++i;
            if (i >= w.size()) {
                diag("CON-PARSE", Severity::Error, "if: missing body", cmd.line);
                return {};
            }
            if (c == Condition::Deferred)
                return deferredTclValue();
            if (c == Condition::Invalid)
                return {};
            if (c == Condition::True)
                return runBody(w[i], cmd.line);
            ++i;
            if (i >= w.size())
                return {};
            if (keyword(w[i], "elseif")) {
                ++i;
                continue;
            }
            if (keyword(w[i], "else"))
                ++i;
            if (i >= w.size()) {
                diag("CON-PARSE", Severity::Error, "if: missing else body", cmd.line);
                return {};
            }
            return runBody(w[i], cmd.line);
        }
    }

    static constexpr std::size_t kMaxIterations = 100000;

    std::optional<std::vector<Value>> substituteArguments(const Command& cmd) {
        std::vector<Value> arguments;
        arguments.reserve(cmd.words.size() - 1);
        const auto failuresBefore = commandValueFailures_;
        for (const auto& word : std::span(cmd.words).subspan(1)) {
            arguments.push_back(subst(word, cmd.line));
            if (commandValueFailures_ != failuresBefore)
                return std::nullopt;
        }
        return arguments;
    }

#ifdef OPENCDC_HAS_TCL_REGEXP
    static bool concreteTclText(const Value& value) {
        return !value.hasObjects && value.deferredPeriods.empty();
    }

    Value tclTextError(std::string_view command, const std::string& message, std::uint32_t line) {
        if (catchingTcl_)
            scriptError(message, line);
        diag("CON-PARSE", Severity::Error, std::string(command) + ": " + message, line);
        return failedCommandValue();
    }

    Value switchCmd(const Command& cmd) {
        auto args = substituteArguments(cmd);
        if (!args || !std::ranges::all_of(*args, concreteTclText)) {
            diag("CON-TCL-DEFERRED-CONDITION", Severity::Warning,
                 "switch depends on unavailable Tcl operands; the active script cannot continue", cmd.line);
            throw UnresolvedTclSwitch{};
        }
        std::vector<std::string> arguments;
        arguments.reserve(args->size());
        for (auto& value : *args)
            arguments.push_back(std::move(value.text));
        auto selected = selectTclSwitchBody(arguments);
        if (!selected.error.empty())
            scriptError(std::move(selected.error), cmd.line);
        if (!selected.body)
            return {};
        for (auto& [name, capture] : selected.captures) {
            auto binding = variableBinding(name);
            if (unresolvedVariableBinding(binding))
                return unresolvedVariableState("switch", name, cmd.line);
            if (const auto* error = variableTypeError(binding)) {
                const auto* reason = binding.index ? "variable isn't array" : error;
                scriptError("can't set \"" + name + "\": " + reason, cmd.line);
            }
            varRef(std::move(binding)) = Value{std::move(capture), {}, false};
        }
        const auto& bodyWord = cmd.words[selected.bodyArgument + 1];
        const auto bodyOffset = bodyWord.kind == Word::Kind::Braced ? selected.bodyListLineOffset : 0;
        const auto bodyLine = (bodyWord.line ? bodyWord.line : cmd.line) + static_cast<std::uint32_t>(bodyOffset);
        return runScript(*selected.body, bodyLine);
    }

    Value invokeTclText(TclTextOperation operation, std::span<Value> values, std::string_view command,
                        std::uint32_t line) {
        std::vector<std::string> arguments;
        arguments.reserve(values.size());
        for (auto& value : values)
            arguments.push_back(std::move(value.text));
        auto result = runTclText(operation, arguments);
        if (result.error)
            return tclTextError(command, result.text, line);
        return Value{std::move(result.text), {}, false};
    }

    Value textCmd(const Command& cmd, const std::string& name) {
        auto args = substituteArguments(cmd);
        if (!args)
            return deferredTclValue();
        if (!std::ranges::all_of(*args, concreteTclText)) {
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 name + " requires concrete Tcl text operands", cmd.line);
            return failedCommandValue();
        }
        if (name == "join")
            return invokeTclText(TclTextOperation::Join, *args, name, cmd.line);
        if (args->empty())
            return tclTextError(name, "expected a subcommand", cmd.line);
        constexpr std::array operations = {
            std::pair<std::string_view, TclTextOperation>{"map", TclTextOperation::StringMap},
            std::pair<std::string_view, TclTextOperation>{"compare", TclTextOperation::StringCompare},
            std::pair<std::string_view, TclTextOperation>{"length", TclTextOperation::StringLength},
            std::pair<std::string_view, TclTextOperation>{"match", TclTextOperation::StringMatch},
            std::pair<std::string_view, TclTextOperation>{"equal", TclTextOperation::StringEqual},
        };
        const auto& operation = args->front().text;
        if (const auto found = std::ranges::find_if(operations, [&](const auto& item) { return item.first == operation; });
            found != operations.end())
            return invokeTclText(found->second, std::span(*args).subspan(1), name, cmd.line);
        diag(substitutingCommand_ ? "CON-TCL-DEFERRED-COMMAND" : "CON-UNSUPPORTED-COMMAND", Severity::Warning,
             "Tcl subcommand 'string " + operation + "' is not supported; the command was skipped", cmd.line);
        return failedCommandValue();
    }
#endif

    static bool appendPhysicalListElements(std::vector<Value>& elements, const Value& value) {
        if (!value.deferredPeriods.empty() || hasClockObjects(value))
            return false;
        if (value.listElements) {
            elements.insert(elements.end(), value.listElements->begin(), value.listElements->end());
        }
        else if (value.hasObjects) {
            if (value.hasLiteralListItems)
                return false;
            for (const auto& object : value.objects)
                elements.push_back(Value{object.name, {object}, true});
        }
        else {
#ifdef OPENCDC_HAS_TCL_REGEXP
            auto parsed = parseTclList(value.text);
            if (!parsed.error.empty())
                return false;
            auto words = std::move(parsed.words);
#else
            auto words = splitList(value.text);
#endif
            for (auto& word : words)
                elements.push_back(Value{std::move(word), {}, false});
        }
        return true;
    }

    static const std::vector<Value>* mixedPhysicalListElements(const Value& value) {
        return value.hasObjects && value.hasLiteralListItems && !hasClockObjects(value)
            ? value.listElements.get() : nullptr;
    }

    Value listComposeCmd(const Command& cmd, const std::string& name) {
        auto args = substituteArguments(cmd);
        if (!args)
            return deferredTclValue();
        const bool list = name == "list";
#ifdef OPENCDC_HAS_TCL_REGEXP
        if (std::ranges::all_of(*args, concreteTclText)) {
            auto result = invokeTclText(list ? TclTextOperation::List : TclTextOperation::Concat, *args, name, cmd.line);
            result.hasLiteralListItems = !result.text.empty();
            return result;
        }
#endif
        Value result;
        for (std::size_t i = 0; i < args->size(); ++i) {
            const auto& item = (*args)[i];
            const bool quote = list && (cmd.words[i + 1].kind == Word::Kind::Braced || needsListBraces(item));
            appendListValue(result, item, quote);
        }
        if (list)
            result.listElements = std::make_shared<std::vector<Value>>(std::move(*args));
        else if (result.hasObjects && result.hasLiteralListItems && result.deferredPeriods.empty() &&
                 !hasClockObjects(result)) {
            auto elements = std::make_shared<std::vector<Value>>();
            if (std::ranges::all_of(*args, [&](const Value& item) {
                    return appendPhysicalListElements(*elements, item);
                }))
                result.listElements = std::move(elements);
        }
        return result;
    }

    /// foreach varList list body (one list; several variables per step)
    Value foreachCmd(const Command& cmd) {
        if (cmd.words.size() != 4) {
            diag("CON-UNSUPPORTED-COMMAND", Severity::Warning,
                 "foreach: only the form 'foreach varList list body' is supported; the command was skipped", cmd.line);
            return {};
        }
        const auto variables = subst(cmd.words[1], cmd.line);
        if (rejectDeferredOperand(variables, "foreach", "the variable list", cmd.line))
            return deferredTclValue();
#ifdef OPENCDC_HAS_TCL_REGEXP
        const auto parsedNames = parseTclList(variables.text);
        if (!parsedNames.error.empty())
            return tclTextError("foreach", parsedNames.error, cmd.line);
        const auto& names = parsedNames.words;
#else
        const auto names = splitList(variables.text);
#endif
        if (names.empty()) {
            diag("CON-PARSE", Severity::Error, "foreach: no loop variable", cmd.line);
            return {};
        }
        Value list = subst(cmd.words[2], cmd.line);
        if ((list.hasObjects && !list.deferredPeriods.empty()) || hasDeferredListShape(list))
            return unresolvedTclValue("foreach", cmd.line);
        std::vector<Value> items;
        if (const auto* elements = mixedPhysicalListElements(list)) {
            items = *elements;
        }
        else if (list.hasObjects) {
            if (!resolveClockListForTcl(list, "foreach", cmd.line))
                return deferredTclValue();
            for (const auto& object : list.objects)
                items.push_back(Value{object.name, {object}, true});
        }
#ifdef OPENCDC_HAS_TCL_REGEXP
        else if (list.deferredPeriods.empty()) {
            auto concrete = parseTclList(list.text);
            if (!concrete.error.empty())
                return tclTextError("foreach", concrete.error, cmd.line);
            for (auto& item : concrete.words)
                items.push_back(Value{std::move(item), {}, false});
        }
#endif
        else
            for (const auto word : listWords(list.text))
                items.push_back(listWordValue(list, word));
        const auto failuresBefore = commandValueFailures_;
        for (std::size_t k = 0; k < items.size(); k += names.size()) {
            for (std::size_t n = 0; n < names.size(); ++n) {
                auto* destination = variableForWrite(names[n], cmd.line);
                if (!destination)
                    return deferredTclValue();
                *destination = k + n < items.size() ? items[k + n] : Value{};
            }
            const bool stop = loopBodyBreaks(cmd.words[3], cmd.line);
            if (failedSubstitutionSince(failuresBefore))
                return deferredTclValue();
            if (stop)
                break;
        }
        return {};
    }

    /// for start test next body / while test body
    Value loopCmd(const Command& cmd, const std::string& name) {
        const bool isFor = name == "for";
        if (cmd.words.size() != (isFor ? 5U : 3U)) {
            diag("CON-PARSE", Severity::Error, name + ": wrong number of arguments", cmd.line);
            return {};
        }
        const auto failuresBefore = commandValueFailures_;
        if (isFor) {
            runBody(cmd.words[1], cmd.line);
            if (failedSubstitutionSince(failuresBefore))
                return deferredTclValue();
        }
        const Word& test = cmd.words[isFor ? 2 : 1];
        const Word& body = cmd.words[isFor ? 4 : 2];
        for (std::size_t n = 0;; ++n) {
            if (n == kMaxIterations) {
                diag("CON-PARSE", Severity::Warning,
                     name + ": stopped after " + std::to_string(kMaxIterations) + " iterations", cmd.line);
                break;
            }
            const auto c = condition(test, cmd.line, name.c_str());
            if (c == Condition::Deferred)
                return deferredTclValue();
            if (c != Condition::True)
                break;
            const bool stop = loopBodyBreaks(body, cmd.line);
            if (failedSubstitutionSince(failuresBefore))
                return deferredTclValue();
            if (stop)
                break;
            if (isFor) {
                const bool stopAfterStep = loopBodyBreaks(cmd.words[3], cmd.line, false);
                if (failedSubstitutionSince(failuresBefore))
                    return deferredTclValue();
                if (stopAfterStep)
                    break;
            }
        }
        return {};
    }

    Value listReadCmd(const Command& cmd, const std::string& name) {
        auto args = substituteArguments(cmd);
        if (!args)
            return deferredTclValue();
        const bool length = name == "llength";
#ifdef OPENCDC_HAS_TCL_REGEXP
        if (std::ranges::all_of(*args, concreteTclText))
            return invokeTclText(length ? TclTextOperation::ListLength : TclTextOperation::ListIndex, *args, name, cmd.line);
#endif
        if (length && args->size() != 1) {
            diag("CON-PARSE", Severity::Error, "llength: expected one list argument", cmd.line);
            return failedCommandValue();
        }
        if (!length && args->size() > 2) {
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 "lindex cannot apply nested indices to a list with unresolved values or design objects", cmd.line);
            return failedCommandValue();
        }
        auto& list = args->front();
        if (!length && args->size() == 1)
            return std::move(list);
        if ((list.hasObjects && !list.deferredPeriods.empty()) || hasDeferredListShape(list))
            return unresolvedTclValue(name, cmd.line);
        const auto* elements = mixedPhysicalListElements(list);
        if (!elements && list.hasObjects && !resolveClockListForTcl(list, name, cmd.line))
            return deferredTclValue();
        const auto words = list.hasObjects ? std::vector<std::string_view>{} : listWords(list.text);
        const auto size = elements ? elements->size() : list.hasObjects ? list.objects.size() : words.size();
        if (length)
            return Value{std::to_string(size), {}, false};

        const auto& idx = (*args)[1];
        if (!idx.deferredPeriods.empty())
            return unresolvedTclValue(name, cmd.line);
        const bool fromEnd = idx.text == "end" || idx.text.starts_with("end-");
        const auto k = idx.text == "end" ? std::optional(0LL)
            : toInteger(fromEnd ? std::string_view(idx.text).substr(4) : std::string_view(idx.text));
        if (!k) {
            diag("CON-PARSE", Severity::Warning, "lindex: invalid integer index '" + idx.text + "'", cmd.line);
            return failedCommandValue();
        }
        if (*k < 0 || static_cast<unsigned long long>(*k) >= size)
            return {};
        const auto offset = static_cast<std::size_t>(*k);
        const auto index = fromEnd ? size - 1 - offset : offset;
        if (elements)
            return (*elements)[index];
        if (list.hasObjects)
            return Value{list.objects[index].name, {list.objects[index]}, true};
        return listWordValue(list, words[index]);
    }

    Value listCmd(const Command& cmd, const std::string& name) {
        const auto& w = cmd.words;
        if (w.size() < 2) {
            diag("CON-PARSE", Severity::Error, name + ": wrong number of arguments", cmd.line);
            return failedCommandValue();
        }
        if (name == "llength" || name == "lindex")
            return listReadCmd(cmd, name);
        const auto failuresBefore = commandValueFailures_;
        const auto variable = subst(w[1], cmd.line);
        if (!variable.deferredPeriods.empty())
            return unresolvedTclValue(name, cmd.line);
        if (name == "incr") {
            if (w.size() > 3) {
                diag("CON-PARSE", Severity::Error, "incr: expected a variable name and optional increment", cmd.line);
                return failedCommandValue();
            }
            const auto increment = w.size() > 2 ? subst(w[2], cmd.line) : Value{"1", {}, false};
            if (failuresBefore != commandValueFailures_)
                return deferredTclValue();
            auto binding = variableBinding(variable.text);
            if (const auto* error = variableTypeError(binding))
                return invalidVariableType(variable.text, error, cmd.line);
            const auto* cur = variableValue(binding);
            if ((cur && !cur->deferredPeriods.empty()) || !increment.deferredPeriods.empty()) {
                auto deferred = unresolvedTclValue("incr", cmd.line);
                varRef(std::move(binding)) = deferred;
                return deferred;
            }
            const auto by = toInteger(increment.text);
            const auto n = cur ? toInteger(cur->text) : std::optional(0LL);
            if (!n || !by || (*by > 0 && *n > std::numeric_limits<long long>::max() - *by) ||
                            (*by < 0 && *n < std::numeric_limits<long long>::min() - *by)) {
                diag("CON-PARSE", Severity::Warning,
                     "incr: value, increment and result must be representable integers", cmd.line);
                return failedCommandValue();
            }
            auto value = Value{std::to_string(*n + *by), {}, false};
            varRef(std::move(binding)) = value;
            return value;
        }
        // A substitution can unset the variable being appended to.
        std::vector<Value> items;
        for (const auto& word : std::span(w).subspan(2))
            items.push_back(subst(word, cmd.line));
        if (failuresBefore != commandValueFailures_)
            return deferredTclValue();
        auto binding = variableBinding(variable.text);
        if (const auto* error = variableTypeError(binding))
            return invalidVariableType(variable.text, error, cmd.line);
        auto& cur = varRef(std::move(binding));
        std::shared_ptr<std::vector<Value>> elements;
        if (cur.listElements)
            elements = std::make_shared<std::vector<Value>>(*cur.listElements);
        else if (cur.hasObjects && !cur.hasLiteralListItems && !hasClockObjects(cur) && cur.deferredPeriods.empty()) {
            elements = std::make_shared<std::vector<Value>>();
            appendPhysicalListElements(*elements, cur);
        }
        else if (std::ranges::any_of(items, [](const Value& item) {
                     return item.hasObjects || !item.deferredPeriods.empty() || item.listElements || item.returnOptions;
                 })) {
            if (cur.text.empty() && !cur.hasObjects && cur.deferredPeriods.empty())
                elements = std::make_shared<std::vector<Value>>();
#ifdef OPENCDC_HAS_TCL_REGEXP
            else if (concreteTclText(cur)) {
                auto prior = parseTclList(cur.text);
                if (!prior.error.empty())
                    return tclTextError("lappend", prior.error, cmd.line);
                elements = std::make_shared<std::vector<Value>>();
                elements->reserve(prior.words.size() + items.size());
                for (auto& word : prior.words)
                    elements->push_back(Value{std::move(word), {}, false});
            }
#endif
        }
        for (const auto& item : items)
            appendListValue(cur, item, needsListBraces(item));
        if (elements) {
            elements->insert(elements->end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
            cur.listElements = std::move(elements);
        }
        return cur;
    }

    std::optional<std::pair<BitRef, bool>> declaredClockReference(const BitRef& reference) const {
        return root_->clockReferenceSource(reference, [&](const BitRef& bit) {
            return std::ranges::any_of(out_.clocks, [&](const ClockDef& clock) {
                return std::ranges::find(clock.sources, bit) != clock.sources.end();
            });
        });
    }

    const TclClockBindings& currentClockBindings() const {
        if (!clockBindings_)
            clockBindings_ = options_.traceClockBindings(out_);
        return *clockBindings_;
    }

    bool useTclClockRead(const std::string& name, BitRef source, bool inferred,
                           TclClockReadProperty property, TclClockReadValue value) const {
        if (options_.deferAllClockReads)
            return false;
        if (!options_.invalidatedClockReads)
            return true;
        TclClockRead read{name, source, inferred, property, std::move(value)};
        if (options_.invalidatedClockReads->contains(read))
            return false;
        out_.tclClockReads.try_emplace(std::move(read), out_.lastClockDeclarationId);
        return true;
    }

    bool useTclClockRead(const ClockDef& clock, TclClockReadProperty property, TclClockReadValue value) const {
        return useTclClockRead(clock.name, clock.sources.empty() ? BitRef{} : clock.sources.front(), false,
                                 property, std::move(value));
    }

    bool useTclPeriod(const ClockDef& clock, double period) const {
        return useTclClockRead(clock, TclClockReadProperty::Period, period);
    }

    bool useTclClockRead(const TclClockMember& clock, TclClockReadProperty property, TclClockReadValue value) const {
        return useTclClockRead(clock.name, clock.source, clock.declarationId == 0, property, std::move(value));
    }

    bool useTclPeriod(const TclClockMember& clock, double period) const {
        return useTclClockRead(clock, TclClockReadProperty::Period, period);
    }

    bool useTclClockName(const ClockDef& clock) const {
        return useTclClockRead(clock.name, {}, false, TclClockReadProperty::Name,
                               tclClockNameTargets(clock.sources));
    }

    bool useTclClockName(const TclClockMember& clock) const {
        if (!clock.declarationId)
            return !clock.source.valid() || useTclClockRead(clock, TclClockReadProperty::Name, clock.name);
        const auto declaration = std::ranges::find(out_.clocks, clock.declarationId, &ClockDef::declarationId);
        return declaration != out_.clocks.end() && useTclClockName(*declaration);
    }

    bool useTclClockName(const Object& clock) const {
        return useTclClockName(TclClockMember{clock.name, clock.clockSource, clock.clockDeclarationId});
    }

    static std::optional<TclClockReadProperty> clockMetadataProperty(std::string_view name) {
        for (const auto property : {TclClockReadProperty::IsGenerated, TclClockReadProperty::IsUserGenerated,
                                    TclClockReadProperty::IsVirtual, TclClockReadProperty::MasterClock})
            if (name == tclClockReadPropertyName(property))
                return property;
        return std::nullopt;
    }

    std::optional<std::vector<TclClockMember>> modeledClockMembers(const Object& selector) {
        if (!options_.traceClockBindings)
            return std::nullopt;
        const auto* query = selector.clockQuery.get();
        const auto candidates = query ? std::span<const Object>(query->candidates) : std::span{&selector, 1};
        if ((query && (query->includeGenerated || query->nameMatches)) || candidates.empty() ||
            std::ranges::any_of(candidates, [](const auto& candidate) {
                return candidate.clockQuery || candidate.bits.empty();
            }))
            return std::nullopt;
        const auto& bindings = currentClockBindings().endpoints;
        std::vector<TclClockMember> members;
        std::unordered_map<const TclClockBinding*, std::shared_ptr<TclClockEvidence>> seen;
        std::unordered_set<BitRef, graph::BitRefHash> endpoints;
        for (const auto& candidate : candidates)
            for (const auto& bit : candidate.bits) {
                auto it = bindings.find(bit);
                if (it == bindings.end()) {
                    const auto reference = root_->clockReferenceSource(bit, [&](const BitRef& candidateBit) {
                        return bindings.contains(candidateBit);
                    });
                    if (!reference)
                        return std::nullopt;
                    it = bindings.find(reference->first);
                }
                if (it == bindings.end())
                    return std::nullopt;
                const auto& binding = *it->second;
                const auto [entry, fresh] = seen.try_emplace(&binding);
                if (fresh) {
                    if (query && query->filter) {
                        const auto match = query->filter([&](const std::string& property) -> std::optional<ClockProperty> {
                            const auto key = upper(property);
                            const auto value = binding.properties.find(key);
                            if (value == binding.properties.end())
                                return std::nullopt;
                            if (key == "PERIOD")
                                if (const auto* period = std::get_if<double>(&value->second);
                                    period && !useTclPeriod(binding.member, *period))
                                    return std::nullopt;
                            if (const auto metadata = clockMetadataProperty(key);
                                metadata && !useTclClockRead(binding.member, *metadata, std::get<std::string>(value->second)))
                                return std::nullopt;
                            return value->second;
                        });
                        if (!match)
                            return std::nullopt;
                        if (!*match)
                            continue;
                    }
                    auto& evidence = entry->second;
                    evidence = std::make_shared<TclClockEvidence>();
                    evidence->properties = std::shared_ptr<const TclClockProperties>(it->second, &binding.properties);
                    auto member = binding.member;
                    member.evidence = evidence;
                    members.push_back(std::move(member));
                }
                if (auto& evidence = entry->second; evidence && endpoints.insert(bit).second)
                    evidence->endpoints.push_back(bit);
            }
        return members;
    }

    static bool matchesClockIdentity(const ClockDef& clock, const BitRef& source, std::uint64_t declarationId) {
        if ((declarationId != 0 || source.valid()) && clock.declarationId != declarationId)
            return false;
        return !source.valid() || std::ranges::find(clock.sources, source) != clock.sources.end();
    }

    bool hasDeclaration(std::uint64_t id) const {
        return id == 0 || std::ranges::find(out_.clocks, id, &ClockDef::declarationId) != out_.clocks.end();
    }

    bool declaredSnapshotCurrent(const Object& object) const {
        return hasDeclaration(object.clockDeclarationId) && (!object.clockMembers ||
            std::ranges::all_of(*object.clockMembers, [&](const TclClockMember& member) {
                return hasDeclaration(member.declarationId);
            }));
    }

    bool snapshotCurrentForTcl(const Object& object) {
        const auto current = [&](const TclClockMember& member) {
            if (member.declarationId != 0)
                return hasDeclaration(member.declarationId);
            return !member.source.valid() || modeledClockPeriod(member).has_value();
        };
        return current({object.name, object.clockSource, object.clockDeclarationId}) &&
            (!object.clockMembers || std::ranges::all_of(*object.clockMembers, current));
    }

    void reportStaleClockSelection(const Object& object, const std::string& command, std::uint32_t line) {
        diag(kTclClockCollectionCode, Severity::Warning,
             command + ": saved clock selection '" + object.name + "' is no longer valid", line);
    }

    bool selectDeclaredClocks(const Object& selector, std::vector<const ClockDef*>& matches,
                              bool evaluateFilter = false, DeclaredClockEvidence* evidence = nullptr) const {
        if (!declaredSnapshotCurrent(selector))
            return false;
        if (!selector.clockMembers && selector.clockQuery &&
            (selector.clockQuery->includeGenerated || (selector.clockQuery->filter && !evaluateFilter)))
            return false;
        std::unordered_set<const ClockDef*> selected(matches.begin(), matches.end());
        const auto add = [&](const ClockDef* clock, const TclClockEvidenceRef& current = {}) {
            if (evidence && current) {
                (*evidence)[clock].add(current);
            }
            if (selected.insert(clock).second)
                matches.push_back(clock);
        };
        if (selector.clockMembers) {
            for (const auto& member : *selector.clockMembers) {
                const auto clock = std::ranges::find(out_.clocks, member.name, &ClockDef::name);
                if (clock != out_.clocks.end() && matchesClockIdentity(*clock, member.source, member.declarationId))
                    add(&*clock, member.evidence);
                else if (member.source.valid())
                    return false;
            }
        }
        else if (selector.clockQuery) {
            const auto& query = *selector.clockQuery;
            std::vector<const ClockDef*> candidates;
            DeclaredClockEvidence candidateEvidence;
            for (const auto& candidate : query.candidates)
                if (!selectDeclaredClocks(candidate, candidates, evaluateFilter, evidence ? &candidateEvidence : nullptr))
                    return false;
            if (query.nameMatches) {
                std::unordered_set<const ClockDef*> seen(candidates.begin(), candidates.end());
                for (const auto& clock : out_.clocks)
                    if (query.nameMatches(clock.name, clock.declarationId) && seen.insert(&clock).second)
                        candidates.push_back(&clock);
            }
            for (const auto* clock : candidates) {
                if (query.filter) {
                    const auto match = query.filter([&](const std::string& property) {
                        return declaredClockProperty(*clock, property);
                    });
                    if (!match)
                        return false;
                    if (!*match)
                        continue;
                }
                add(clock, evidenceFor(candidateEvidence, clock));
            }
        }
        else if (selector.bits.empty()) {
            for (const auto& clock : out_.clocks) {
                if (selector.clockDeclarationLimit && clock.declarationId > *selector.clockDeclarationLimit)
                    continue;
                const bool matched = selector.exactClockName
                    ? selector.name == clock.name && matchesClockIdentity(clock, selector.clockSource,
                                                                          selector.clockDeclarationId)
                    : globMatch(selector.name, clock.name);
                if (matched)
                    add(&clock, selector.clockEvidence);
            }
        }
        else {
            for (const BitRef& bit : selector.bits) {
                const auto reference = declaredClockReference(bit);
                if (!reference || root_->hasUnusableClockSource(reference->first))
                    return false;
                for (const auto& clock : out_.clocks)
                    if (std::ranges::find(clock.sources, reference->first) != clock.sources.end()) {
                        add(&clock);
                        if (evidence)
                            (*evidence)[&clock].addEndpoint(bit);
                    }
            }
        }
        return true;
    }

    std::optional<ClockProperty> declaredClockProperty(const ClockDef& clock, std::string_view property) const {
        const auto name = upper(property);
        if (name == "NAME")
            return clock.name;
        if (name == "CLASS")
            return "clock";
        if (const auto metadata = clockMetadataProperty(name); metadata && *metadata != TclClockReadProperty::MasterClock) {
            const bool flag = *metadata == TclClockReadProperty::IsVirtual ? clock.sources.empty() : clock.generated;
            std::string value = flag ? "1" : "0";
            if (useTclClockRead(clock, *metadata, value))
                return value;
            return std::nullopt;
        }
        if (name == "PERIOD")
            if (const auto timing = clockTiming(clock);
                timing && !timing->nominalPeriod && useTclPeriod(clock, timing->periodNs))
                return timing->periodNs;
        return std::nullopt;
    }

    static Object exactClockObject(std::string name, BitRef source = {}, std::uint64_t declarationId = 0,
                                   TclClockEvidenceRef evidence = {}) {
        Object object{ObjectKind::Clock, std::move(name), {}};
        object.exactClockName = true;
        object.clockSource = source;
        object.clockDeclarationId = declarationId;
        object.clockEvidence = std::move(evidence);
        object.physicalClockSelection = object.clockEvidence != nullptr;
        return object;
    }

    bool resolveClockListForTcl(Value& value, const std::string& command, std::uint32_t line) {
        if (rejectMixedCollection(value, command, line))
            return false;
        const auto deferred = [](const Object& object) { return object.clockQuery || !object.bits.empty(); };
        if (std::ranges::none_of(value.objects, [&](const Object& selector) {
                return selector.kind == ObjectKind::Clock &&
                       (selector.clockMembers || deferred(selector) ||
                        selector.clockDeclarationId != 0 || selector.clockSource.valid());
            }))
            return true;
        std::vector<Object> objects;
        for (auto& selector : value.objects) {
            if (selector.kind != ObjectKind::Clock) {
                objects.push_back(std::move(selector));
                continue;
            }
            if (!selector.clockMembers && deferred(selector)) {
                sink_.report({kTclClockCollectionCode, Severity::Warning,
                              command + ": cannot determine the clock members of '" + selector.name +
                                  "' while reading constraints",
                              {file_, line, 0}, {}});
                return false;
            }
            if (!snapshotCurrentForTcl(selector)) {
                reportStaleClockSelection(selector, command, line);
                return false;
            }
            if (selector.clockMembers) {
                for (const auto& member : *selector.clockMembers)
                    objects.push_back(exactClockObject(member.name, member.source, member.declarationId, member.evidence));
            }
            else
                objects.push_back(std::move(selector));
        }
        value.objects = std::move(objects);
        return true;
    }

    std::optional<std::vector<Object>> collectionForTcl(const Value& value, const std::string& command,
                                                        std::uint32_t line) {
        if (rejectMixedCollection(value, command, line))
            return std::nullopt;
        std::vector<Object> objects;
        std::unordered_map<std::string, std::size_t> clocks;
        std::unordered_map<std::size_t, ClockEvidenceBuilder> combined;
        const auto append = [&](const std::string& name, BitRef source, std::uint64_t declarationId,
                                const TclClockEvidenceRef& evidence) {
            const auto [it, inserted] = clocks.try_emplace(name, objects.size());
            if (inserted)
                objects.push_back(exactClockObject(name, source, declarationId, evidence));
            else if (auto& first = objects[it->second]; evidence && first.clockSource == source &&
                     first.clockDeclarationId == declarationId) {
                auto [entry, fresh] = combined.try_emplace(it->second);
                if (fresh)
                    entry->second.add(first.clockEvidence);
                entry->second.add(evidence);
            }
        };
        for (const auto& selector : value.objects) {
            if (selector.kind != ObjectKind::Clock) {
                objects.push_back(selector);
                continue;
            }
            if (!snapshotCurrentForTcl(selector)) {
                reportStaleClockSelection(selector, command, line);
                return std::nullopt;
            }
            if (selector.clockMembers) {
                for (const auto& member : *selector.clockMembers)
                    append(member.name, member.source, member.declarationId, member.evidence);
                continue;
            }
            if (selector.exactClockName) {
                append(selector.name, selector.clockSource, selector.clockDeclarationId, selector.clockEvidence);
                continue;
            }
            std::vector<const ClockDef*> matches;
            if (!selectDeclaredClocks(selector, matches)) {
                diag("CON-UNSUPPORTED-COMMAND", Severity::Warning,
                     command + ": clock selection '" + selector.name + "' requires clock analysis before Tcl evaluation",
                     line);
                return std::nullopt;
            }
            for (const auto* clock : matches)
                append(clock->name, {}, clock->declarationId, {});
        }
        for (const auto& [index, evidence] : combined) {
            auto& first = objects[index];
            first.clockEvidence = evidence.snapshot();
            first.physicalClockSelection = first.clockEvidence != nullptr;
        }
        return objects;
    }

    static bool hasClockObjects(const Value& value) {
        return value.hasObjects && std::ranges::any_of(value.objects, [](const Object& object) {
            return object.kind == ObjectKind::Clock;
        });
    }

    Value clockText(Value value, const std::string& command, std::uint32_t line) {
        if (!hasClockObjects(value))
            return value;
        if (!value.deferredPeriods.empty())
            return deferredTclValue();
        std::vector<std::string> names;
        if (value.listElements) {
            // A list built with Tcl list keeps its own element boundaries,
            // including elements that are themselves clock collections.
            for (const auto& item : *value.listElements) {
                auto element = clockText(item, command, line);
                if (!element.deferredPeriods.empty())
                    return deferredTclValue();
                names.push_back(std::move(element.text));
            }
        }
        else {
            const auto objects = collectionForTcl(value, command, line);
            if (!objects)
                return deferredTclValue();
            names.reserve(objects->size());
            for (const auto& object : *objects) {
                if (object.kind == ObjectKind::Clock && !useTclClockName(object))
                    return deferredTclValue();
                names.push_back(object.name);
            }
        }
        Value text;
        for (const auto& name : names) {
            const Value item{name, {}, false};
            appendListValue(text, item, needsListBraces(item) || name.starts_with('{'));
        }
        if (splitList(text.text) != names) {
            diag(kTclClockCollectionCode, Severity::Warning,
                 command + ": clock names cannot be represented as a Tcl list", line);
            return deferredTclValue();
        }
        return text;
    }

    /// Period of the clocks matching a name pattern (generated clocks through
    /// their master); nullopt when unknown.
    std::optional<GeneratedClockTiming> clockTiming(const ClockDef& c, int depth = 0,
                                                    bool allowNominalWaveform = true) const {
        if (!c.sources.empty() && std::ranges::all_of(c.sources, [&](const BitRef& bit) {
                return root_->hasUnusableClockSource(bit);
            }))
            return std::nullopt;
        if (c.declarationId && options_.traceClockBindings &&
            std::ranges::any_of(c.sources, [&](const BitRef& bit) { return root_->hasRegisterClockSource(bit); }) &&
            currentClockBindings().unverifiedDeclaredPeriods.contains(c.declarationId))
            return std::nullopt;
        if (!c.generated)
            return c.periodNs ? std::optional(GeneratedClockTiming{*c.periodNs, c.waveform}) : std::nullopt;
        if (depth > 16 || std::ranges::any_of(c.sources, [&](const BitRef& bit) {
            return root_->hasAsynchronousRegisterClock(bit);
        }))
            return std::nullopt;
        const auto onSource = [](const ClockDef& def, std::span<const BitRef> bits) {
            return std::ranges::any_of(bits, [&](const BitRef& bit) {
                return std::ranges::find(def.sources, bit) != def.sources.end();
            });
        };
        const bool hasSource = !c.masterSource.empty();
        if (hasSource && root_->hasUnusableClockSource(c.masterSource.front()))
            return std::nullopt;
        if (std::ranges::any_of(c.masterClocks, [&](const Object& object) {
                return !declaredSnapshotCurrent(object) ||
                    (!object.hasPhysicalClockSnapshot() && std::ranges::any_of(object.bits, [&](const BitRef& bit) {
                        return root_->hasUnusableClockSource(bit);
                    }));
            }))
            return std::nullopt;
        std::optional<std::pair<BitRef, bool>> reference;
        if (hasSource)
            reference = declaredClockReference(c.masterSource.front());
        const std::span<const BitRef> source = reference ? std::span<const BitRef>(&reference->first, 1)
                                                        : std::span<const BitRef>(c.masterSource);
        const ClockDef* master = nullptr;
        for (const auto& m : out_.clocks) {
            if (&m == &c)
                continue;
            const bool selected = c.masterClocks.empty() ? onSource(m, source) :
                std::ranges::any_of(c.masterClocks, [&](const Object& object) {
                    if (object.hasPhysicalClockSnapshot())
                        return std::ranges::any_of(*object.clockMembers, [&](const TclClockMember& member) {
                            return member.name == m.name && matchesClockIdentity(m, member.source, member.declarationId);
                        });
                    return object.bits.empty() ? object.name == m.name &&
                                                 (!object.clockDeclarationLimit ||
                                                  m.declarationId <= *object.clockDeclarationLimit) &&
                                                 matchesClockIdentity(m, object.clockSource, object.clockDeclarationId)
                                               : onSource(m, object.bits);
                });
            if (!selected)
                continue;
            if (master)
                return std::nullopt;
            master = &m;
        }
        if (!master || (reference && !onSource(*master, source)))
            return std::nullopt;
        if (options_.unverifiedClockControl) {
            const auto [cached, fresh] = clockControlChecks_.try_emplace(c.name, false);
            if (fresh)
                cached->second = options_.unverifiedClockControl(out_,
                    static_cast<std::size_t>(&c - out_.clocks.data()),
                    static_cast<std::size_t>(master - out_.clocks.data()));
            if (cached->second)
                return std::nullopt;
        }
        const auto timing = clockTiming(*master, depth + 1, allowNominalWaveform);
        if (!timing || (!allowNominalWaveform && master->generated && timing->waveform.empty() && c.edgeSelection))
            return std::nullopt;
        std::optional<bool> inverted = false;
        if (hasSource)
            inverted = reference ? std::optional(c.sourcePinWaveform && reference->second) : std::nullopt;
        if (timing->nominalPeriod)
            inverted.reset();
        return c.timingFromMaster(timing->periodNs, timing->waveform, !master->generated, inverted);
    }

    static DeferredTimingValueRef clockPeriodExpression(std::vector<Object> objects, PeriodSelection selection, double unit = 1.0) {
        auto operands = std::make_shared<const std::vector<Object>>(std::move(objects));
        return std::make_shared<DeferredTimingValue>(DeferredTimingValue{
            [operands, selection, unit](const ClockPeriodLookup& lookup) -> std::optional<TimingNumber> {
                if (const auto period = lookup(*operands, selection))
                    return TimingNumber{*period / unit};
                return std::nullopt;
            }, 1, {operands}});
    }

    /// get_clock_info takes a single clock name or a single clock object.
    Value getClockInfo(const Command& cmd) {
        const Args args = parseArgs(cmd, "get_clock_info", {{"-period", false}, {"-waveform", false},
                                                          {"-duty_cycle", false}, {"-name", false}, {"-type", false}});
        if (!args.valid)
            return args.deferredOperand ? deferredTclValue() : Value{};
        if (args.flags.size() != 1 || args.positional.size() != 1) {
            diag("CON-PARSE", Severity::Error, "get_clock_info requires one property option and one clock", cmd.line);
            return {};
        }

        const Value& operand = args.positional.front();
        const std::string& property = *args.flags.begin();
        if (options_.deferAllClockReads)
            return deferredTclValue();
        const auto numeric = [](double value) { return formatNumber(numberValue(value, false)); };
        const auto time = [&](double nanoseconds) -> std::optional<std::string> {
            const double scaled = nanoseconds / clockTimeUnitNs_;
            if (std::isfinite(scaled))
                return numeric(scaled);
            diag("CON-PARSE", Severity::Error,
                 "get_clock_info: " + property + " is outside the numeric range of the active time unit", cmd.line);
            return std::nullopt;
        };
        std::vector<const ClockDef*> matches;
        if (!operand.hasObjects) {
            auto clock = std::ranges::find(out_.clocks, operand.text, &ClockDef::name);
            if (clock != out_.clocks.end())
                matches.push_back(&*clock);
        }
        else {
            if (rejectMixedCollection(operand, "get_clock_info", cmd.line))
                return deferredTclValue();
            for (const auto& object : operand.objects)
                if (!declaredSnapshotCurrent(object)) {
                    reportStaleClockSelection(object, "get_clock_info", cmd.line);
                    return deferredTclValue();
                }
            if (std::ranges::any_of(operand.objects, [](const Object& object) { return object.kind != ObjectKind::Clock; })) {
                diag("CON-PARSE", Severity::Error, "get_clock_info requires a clock object", cmd.line);
                return {};
            }
            if (operand.objects.size() == 1 && (property == "-name" || property == "-period")) {
                const auto& object = operand.objects.front();
                std::optional<TclClockMember> member;
                if (object.clockSource.valid())
                    member = TclClockMember{object.name, object.clockSource, object.clockDeclarationId, object.clockEvidence};
                else if (object.clockMembers && object.clockMembers->size() == 1 && object.clockMembers->front().source.valid())
                    member = object.clockMembers->front();
                if (member) {
                    if (const auto period = modeledClockPeriod(*member)) {
                        if (property == "-name")
                            return useTclClockName(*member) ? Value{member->name, {}, false} : deferredTclValue();
                        if (!useTclPeriod(*member, *period))
                            return deferredTclValue();
                        return Value{time(*period).value_or(""), {}, false};
                    }
                    if (property == "-period")
                        return deferredTclValue(clockPeriodExpression({exactClockObject(member->name, member->source,
                                                                                       member->declarationId,
                                                                                       member->evidence)},
                                                                     PeriodSelection::Single, clockTimeUnitNs_));
                }
            }
            for (const auto& object : operand.objects) {
                if (!selectDeclaredClocks(object, matches)) {
                    if (property == "-period")
                        return deferredTclValue(clockPeriodExpression(operand.objects, PeriodSelection::Single, clockTimeUnitNs_));
                    diag("CON-UNSUPPORTED-COMMAND", Severity::Warning,
                         "get_clock_info: this clock collection requires clock analysis before it can be evaluated",
                         cmd.line);
                    return deferredTclValue();
                }
            }
        }
        if (matches.empty()) {
            diag("CON-UNMATCHED", Severity::Warning, "get_clock_info: no declared clock matches '" + operand.text + "'",
                 cmd.line);
            return {};
        }
        if (matches.size() != 1) {
            diag("CON-PARSE", Severity::Error,
                 "get_clock_info: expected one clock, got " + std::to_string(matches.size()), cmd.line);
            return {};
        }

        const ClockDef& clock = *matches.front();
        if (property == "-name")
            return useTclClockName(clock) ? Value{clock.name, {}, false} : deferredTclValue();
        if (property == "-type") {
            std::string type(tclClockType(clock.generated, clock.sources.empty()));
            if (!useTclClockRead(clock, TclClockReadProperty::Type, type))
                return deferredTclValue();
            return Value{std::move(type), {}, false};
        }
        auto timing = clockTiming(clock, 0, false);
        if (property == "-period" && (!timing || timing->nominalPeriod))
            return deferredTclValue(clockPeriodExpression({exactClockObject(clock.name, {}, clock.declarationId)},
                                                         PeriodSelection::Single, clockTimeUnitNs_));
        if (!timing || (property != "-period" && clock.generated && timing->waveform.empty())) {
            diag("CON-UNSUPPORTED-COMMAND", Severity::Warning,
                 "get_clock_info: " + property + " is unavailable for clock '" + clock.name + "' during constraint reading",
                 cmd.line);
            return deferredTclValue();
        }
        if (property == "-period") {
            if (!useTclPeriod(clock, timing->periodNs))
                return deferredTclValue();
            const auto period = time(timing->periodNs);
            return Value{period.value_or(""), {}, false};
        }
        const auto timingProperty = property == "-waveform" ? TclClockReadProperty::Waveform
                                                             : TclClockReadProperty::DutyCycle;
        auto value = tclClockTimingValue(timingProperty, timing->periodNs, timing->waveform, !clock.generated);
        if (!value) {
            diag("CON-PARSE", Severity::Error, "get_clock_info: waveform is invalid for clock '" + clock.name + "'",
                 cmd.line);
            return {};
        }
        std::string result;
        if (const auto* percentage = std::get_if<double>(&*value))
            result = numeric(*percentage);
        else {
            for (const double edge : std::get<std::vector<double>>(*value)) {
                const auto formatted = time(edge);
                if (!formatted)
                    return {};
                if (!result.empty())
                    result += ' ';
                result += *formatted;
            }
        }
        if (!useTclClockRead(clock, timingProperty, std::move(*value)))
            return deferredTclValue();
        return Value{std::move(result), {}, false};
    }

    std::optional<double> modeledClockPeriod(const TclClockMember& member) {
        if (!member.source.valid() || !options_.traceClockBindings)
            return std::nullopt;
        const auto& bindings = currentClockBindings().endpoints;
        const auto it = bindings.find(member.source);
        if (it == bindings.end())
            return std::nullopt;
        const auto& binding = *it->second;
        if (binding.member.name != member.name || binding.member.source != member.source ||
            binding.member.declarationId != member.declarationId)
            return std::nullopt;
        const auto entry = binding.properties.find("PERIOD");
        if (entry != binding.properties.end())
            if (const auto* number = std::get_if<double>(&entry->second))
                return *number;
        return std::nullopt;
    }

    /// get_property ?-min|-max? ?-quiet? name objects
    Value getProperty(const Command& cmd) {
        Args a = parseArgs(cmd, "get_property", {{"-min", false}, {"-max", false}, {"-quiet", false}});
        if (!a.valid)
            return a.deferredOperand ? deferredTclValue() : Value{};
        if (a.positional.size() != 2) {
            diag("CON-PARSE", Severity::Error, "get_property: expected a property name and objects", cmd.line);
            return {};
        }
        const std::string prop = upper(a.positional[0].text);
        const Value& objs = a.positional[1];
        if (rejectMixedCollection(objs, "get_property " + prop, cmd.line))
            return deferredTclValue();
        if (!objs.hasObjects) {
            diag("CON-UNSUPPORTED-COMMAND", Severity::Warning,
                 "get_property: '" + objs.text + "' is not the result of an object query", cmd.line);
            return {};
        }
        if (prop == "PERIOD" && options_.deferAllClockReads)
            return deferredTclValue();
        std::vector<std::string> values;
        bool unknown = false;
        const auto appendPeriod = [&](const TclClockMember& member) {
            if (const auto period = modeledClockPeriod(member)) {
                if (!useTclPeriod(member, *period))
                    return false;
                values.push_back(formatNumber(numberValue(*period, false)));
            }
            else
                unknown = true;
            return true;
        };
        for (const auto& o : objs.objects) {
            if (o.kind == ObjectKind::Clock && prop == "PERIOD") {
                if (!declaredSnapshotCurrent(o)) {
                    reportStaleClockSelection(o, "get_property PERIOD", cmd.line);
                    return deferredTclValue();
                }
                if (o.clockSource.valid()) {
                    if (!appendPeriod({o.name, o.clockSource, o.clockDeclarationId}))
                        return deferredTclValue();
                    continue;
                }
                if (o.clockMembers && !o.clockMembers->empty() &&
                    std::ranges::all_of(*o.clockMembers, [](const auto& member) { return member.source.valid(); })) {
                    if (!std::ranges::all_of(*o.clockMembers, appendPeriod))
                        return deferredTclValue();
                    continue;
                }
                if (!o.bits.empty() || o.clockQuery) {
                    // Connected clock timing is resolved in the final clock model.
                    unknown = true;
                    continue;
                }
                bool found = false;
                for (const auto& c : out_.clocks) {
                    if (o.clockDeclarationLimit && c.declarationId > *o.clockDeclarationLimit)
                        continue;
                    if (o.exactClockName ? o.name == c.name : globMatch(o.name, c.name)) {
                        found = true;
                        if (const auto timing = clockTiming(c); timing && !timing->nominalPeriod) {
                            if (!useTclPeriod(c, timing->periodNs))
                                return deferredTclValue();
                            values.push_back(formatNumber(numberValue(timing->periodNs, false)));
                        }
                        else
                            unknown = true;
                    }
                }
                if (!found)
                    unknown = true;
                continue;
            }
            if (o.kind == ObjectKind::Cell && resolver_->cellPropertyKnown(prop)) {
                if (auto v = resolver_->cellProperty(o, prop))
                    values.push_back(*v);
                continue;
            }
            diag("CON-UNSUPPORTED-COMMAND", Severity::Warning,
                 "get_property: property " + prop + " of '" + o.name + "' is not available", cmd.line);
            return {};
        }
        if (prop == "PERIOD" && unknown) {
            const auto selection = a.flags.contains("-min") ? PeriodSelection::Minimum
                : a.flags.contains("-max") ? PeriodSelection::Maximum : PeriodSelection::Single;
            return deferredPeriodValue(clockPeriodExpression(objs.objects, selection));
        }
        if ((a.flags.contains("-min") || a.flags.contains("-max")) && !values.empty()) {
            const bool mn = a.flags.contains("-min");
            std::optional<double> best;
            for (const auto& v : values)
                if (auto n = toNumber(v))
                    best = !best ? *n : mn ? std::min(*best, *n) : std::max(*best, *n);
            if (best)
                return Value{formatNumber(numberValue(*best, false)), {}, false};
        }
        std::string text;
        for (const auto& v : values) {
            if (!text.empty())
                text += ' ';
            text += v;
        }
        return Value{text, {}, false};
    }

    // ------------------------------------------------------------------
    // get_cells
    // ------------------------------------------------------------------

    static bool clockFlag(std::string_view name) {
        return name == "IS_GENERATED" || name == "IS_USER_GENERATED" || name == "IS_VIRTUAL";
    }

    /// Vivado -filter expressions with text and Boolean comparisons and numeric clock periods.
    class FilterParser {
    public:
        using Lookup = ClockPropertyLookup;
        using RegexCache = std::unordered_map<std::string, std::regex>;
        using RegexpMatcher = std::function<bool(const std::string&, const std::string*)>;
        enum class Properties { CellOrPin, Port, Net, Clock };
        /// regexp: =~ and !~ take regular expressions (get_cells -regexp)
        FilterParser(std::string_view s, Lookup lookup, bool regexp, RegexCache* cache, Properties properties,
                     const RegexpMatcher* nativeRegexp = nullptr)
            : s_(s), lookup_(std::move(lookup)), regexp_(regexp), cache_(cache), properties_(properties),
              nativeRegexp_(nativeRegexp) {}

        bool parse() { return parseMatch().value_or(false); }

        std::optional<bool> parseMatch() {
            const auto result = orExpr();
            skip();
            if (i_ < s_.size())
                throw ExprError("unexpected '" + std::string(s_.substr(i_)) + "' in filter");
            return result;
        }

    private:
        // A missing clock or net property stays unknown under negation. Only a
        // definite result can select an object for a timing constraint.
        using Match = std::optional<bool>;

        Match missing() const {
            return properties_ == Properties::Clock || properties_ == Properties::Net ? std::nullopt : Match{false};
        }

        void skip() {
            while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_])))
                ++i_;
        }
        bool eat(std::string_view t) {
            skip();
            if (s_.substr(i_).starts_with(t)) {
                i_ += t.size();
                return true;
            }
            return false;
        }
        Match orExpr() {
            auto r = andExpr();
            while (eat("||")) {
                const auto b = andExpr(); // evaluate every term (property collection)
                if (r == true || b == true)
                    r = true;
                else if (!b)
                    r.reset();
            }
            return r;
        }
        Match andExpr() {
            auto r = notExpr();
            while (eat("&&")) {
                const auto b = notExpr();
                if (r == false || b == false)
                    r = false;
                else if (!b)
                    r.reset();
            }
            return r;
        }
        Match notExpr() {
            skip();
            if (i_ < s_.size() && s_[i_] == '!' && !s_.substr(i_).starts_with("!=") && !s_.substr(i_).starts_with("!~")) {
                ++i_;
                const auto r = notExpr();
                return r ? Match{!*r} : std::nullopt;
            }
            return term();
        }
        static bool boolLike(const std::string& v, bool& out) {
            std::string t = upper(v);
            if (t == "1" || t == "TRUE" || t == "YES") {
                out = true;
                return true;
            }
            if (t == "0" || t == "FALSE" || t == "NO") {
                out = false;
                return true;
            }
            return false;
        }
        static Match comparePeriod(const std::optional<ClockProperty>& value, std::string_view op,
                                   std::string_view operand) {
            if (op == "=~" || op == "!~")
                throw ExprError("PERIOD requires a numeric comparison in nanoseconds");
            while (!operand.empty() && std::isspace(static_cast<unsigned char>(operand.back())))
                operand.remove_suffix(1);
            const auto number = toNumber(operand);
            if (!number || !std::isfinite(*number))
                throw ExprError("expected a finite PERIOD value in nanoseconds");
            const auto* period = value ? std::get_if<double>(&*value) : nullptr;
            if (!period || !std::isfinite(*period))
                return std::nullopt;
            if (op == "<")
                return *period < *number;
            if (op == "<=")
                return *period <= *number;
            if (op == ">")
                return *period > *number;
            if (op == ">=")
                return *period >= *number;
            if (op == "==")
                return *period == *number;
            return *period != *number;
        }
        Match term() {
            if (eat("(")) {
                const auto r = orExpr();
                if (!eat(")"))
                    throw ExprError("missing ')' in filter");
                return r;
            }
            skip();
            std::size_t j = i_;
            while (j < s_.size() && (std::isalnum(static_cast<unsigned char>(s_[j])) || s_[j] == '_' || s_[j] == '.'))
                ++j;
            if (j == i_)
                throw ExprError("expected a property name in filter at '" + std::string(s_.substr(i_)) + "'");
            const std::string prop(s_.substr(i_, j - i_));
            i_ = j;
            const bool clockProperties = properties_ == Properties::Clock;
            const std::string clockProp = clockProperties ? upper(prop) : std::string{};
            const auto value = lookup_(clockProperties ? clockProp : prop);
            const auto* text = value ? std::get_if<std::string>(&*value) : nullptr;
            const bool period = clockProp == "PERIOD";
            const bool textual = properties_ == Properties::Port ||
                                 (properties_ == Properties::Net && upper(prop) == "NAME");
            std::string op;
            for (const char* o : {"==", "!=", "=~", "!~", "<=", ">=", "<", ">"})
                if (eat(o)) {
                    op = o;
                    break;
                }
            if (op.empty()) {
                if (textual || (clockProperties && !clockFlag(clockProp)))
                    throw ExprError("expected a comparison for property '" + prop + "'");
                bool b = false;
                return text ? Match{boolLike(*text, b) && b} : missing();
            }
            skip();
            std::string rhs;
            if (i_ < s_.size() && (s_[i_] == '"' || s_[i_] == '{')) {
                const char close = s_[i_] == '"' ? '"' : '}';
                const auto end = s_.find(close, i_ + 1);
                if (end == std::string_view::npos)
                    throw ExprError("unterminated value in filter");
                rhs = std::string(s_.substr(i_ + 1, end - i_ - 1));
                i_ = end + 1;
            }
            else {
                std::size_t k = i_;
                while (k < s_.size() && !std::isspace(static_cast<unsigned char>(s_[k])) && s_[k] != ')' &&
                       !s_.substr(k).starts_with("&&") && !s_.substr(k).starts_with("||"))
                    ++k;
                if (k == i_)
                    throw ExprError("expected a value after '" + op + "'");
                rhs = std::string(s_.substr(i_, k - i_));
                i_ = k;
            }
            if (period)
                return comparePeriod(value, op, rhs);
            if (op.starts_with("<") || op.starts_with(">"))
                throw ExprError("numeric comparisons are supported for clock PERIOD");
            if (op == "=~" || op == "!~") {
                bool hit = false;
                if (nativeRegexp_) {
                    hit = (*nativeRegexp_)(rhs, text);
                }
                else if (regexp_) {
                    const std::regex* re = nullptr;
                    std::regex local;
                    try {
                        if (cache_) {
                            auto it = cache_->find(rhs);
                            if (it == cache_->end())
                                it = cache_->emplace(rhs, std::regex(rhs)).first;
                            re = &it->second;
                        }
                        else {
                            local = std::regex(rhs);
                            re = &local;
                        }
                    }
                    catch (const std::regex_error&) {
                        throw ExprError("invalid regular expression '" + rhs + "' in filter");
                    }
                    hit = text && std::regex_match(*text, *re);
                }
                else {
                    hit = text && globMatch(rhs, *text);
                }
                return text ? Match{hit == (op == "=~")} : missing();
            }
            bool lb = false, rb = false;
            const bool clockBoolean = clockProperties && clockFlag(clockProp);
            if (clockBoolean && !boolLike(rhs, rb))
                throw ExprError("expected a Boolean value for property '" + prop + "'");
            if (!text)
                return missing();
            const bool eq = !textual && (!clockProperties || clockBoolean) &&
                                boolLike(*text, lb) && boolLike(rhs, rb)
                ? lb == rb : *text == rhs;
            return eq == (op == "==");
        }

        std::string_view s_;
        Lookup lookup_;
        bool regexp_ = false;
        RegexCache* cache_ = nullptr;
        Properties properties_;
        const RegexpMatcher* nativeRegexp_;
        std::size_t i_ = 0;
    };

    std::function<std::optional<bool>(const ClockPropertyLookup&)> clockFilter(const std::string& expression, bool regexp,
                                                                const Command& cmd) {
        std::set<std::string> properties;
        try {
            FilterParser(expression, [&](const std::string& property) {
                properties.insert(upper(property));
                return std::optional<std::string>{};
            }, regexp, &regexCache_, FilterParser::Properties::Clock).parse();
        }
        catch (const ExprError& e) {
            diag("CON-PARSE", Severity::Error, "get_clocks: " + std::string(e.what()), cmd.line);
            return {};
        }
        for (const auto& property : properties)
            if (!clockFlag(property) && property != "NAME" && property != "MASTER_CLOCK" && property != "CLASS" &&
                property != "PERIOD") {
                diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                     "get_clocks: -filter property '" + property + "' is not available in the clock model", cmd.line);
                return {};
            }
        return [expression, regexp](const ClockPropertyLookup& lookup) {
            return FilterParser(expression, lookup, regexp, nullptr, FilterParser::Properties::Clock).parseMatch();
        };
    }

    /// Keeps the objects that match a -filter expression.
    /// Returns false, with `objs` cleared and a warning, when the filter is
    /// malformed or uses a property that is not available.
    bool applyFilter(std::vector<Object>& objs, const std::string& filter, FilterObject kind, bool regexp,
                     const std::string& ctx, const Command& cmd, bool nativeRegexp = false) {
        std::vector<std::string> props;
        const bool ports = kind == FilterObject::Port;
        const bool pins = kind == FilterObject::Pin;
        const bool nets = kind == FilterObject::Net;
        const auto properties = ports ? FilterParser::Properties::Port :
                                nets ? FilterParser::Properties::Net : FilterParser::Properties::CellOrPin;
        FilterParser::RegexpMatcher match;
#ifdef OPENCDC_HAS_TCL_REGEXP
        std::unordered_map<std::string, std::unique_ptr<TclNameRegexp>> nativeRegexps;
        if (nativeRegexp)
            match = [&](const std::string& pattern, const std::string* text) {
                try {
                    auto& compiled = nativeRegexps[pattern];
                    if (!compiled)
                        compiled = std::make_unique<TclNameRegexp>(pattern, false);
                    return text && compiled->matches(*text);
                }
                catch (const std::runtime_error& error) {
                    throw ExprError("invalid regular expression '" + pattern + "' in filter: " + error.what());
                }
            };
#else
        static_cast<void>(nativeRegexp);
#endif
        const auto* filterMatcher = match ? &match : nullptr;
        try {
            FilterParser(
                filter,
                [&](const std::string& p) {
                    props.push_back(ports || nets ? upper(p) : p);
                    return std::optional<std::string>{};
                },
                regexp, &regexCache_, properties, filterMatcher)
                .parse();
            for (const auto& p : props) {
                const bool known = ports ? p == "NAME" || p == "DIRECTION"
#ifdef OPENCDC_HAS_TCL_REGEXP
                                         : nets ? root_->netPropertyKnown(p)
#endif
                                         : pins ? resolver_->pinPropertyKnown(p) : resolver_->cellPropertyKnown(p);
                if (!known) {
                    diag("CON-UNSUPPORTED-OPTION", Severity::Warning,
                         ctx + ": -filter property '" + p + "' is not available in the design",
                         cmd.line);
                    objs.clear();
                    return false;
                }
            }
            if (ports && std::ranges::find(props, "NAME") != props.end())
                expandPortBits(objs);
#ifdef OPENCDC_HAS_TCL_REGEXP
            if (nets && !regexp) {
                std::vector<Object> perBit;
                for (const auto& net : objs)
                    for (auto& bit : root_->netBits(net))
                        perBit.push_back(std::move(bit));
                objs = std::move(perBit);
            }
#endif
            if (kind == FilterObject::Cell) {
                // Vivado has one flip-flop cell per bit: a filter on NAME sees
                // "x_reg[3]", not "x_reg"
                std::vector<Object> perBit;
                for (const auto& o : objs)
                    for (auto& b : resolver_->cellBits(o))
                        perBit.push_back(std::move(b));
                objs = std::move(perBit);
            }
            std::erase_if(objs, [&](const Object& o) {
                return !FilterParser(
                            filter,
                            [&](const std::string& p) -> std::optional<std::string> {
#ifdef OPENCDC_HAS_TCL_REGEXP
                                if (nets)
                                    return root_->netProperty(o, upper(p));
#endif
                                if (ports) {
                                    if (upper(p) == "NAME")
                                        return vivadoObjectName(o.name);
                                    switch (o.direction) {
                                        case ir::PortDir::In: return "IN";
                                        case ir::PortDir::Out: return "OUT";
                                        case ir::PortDir::InOut: return "INOUT";
                                        case ir::PortDir::None: return std::nullopt;
                                    }
                                }
                                return pins ? resolver_->pinProperty(o, p) : resolver_->cellProperty(o, p);
                            },
                            regexp, &regexCache_, properties, filterMatcher)
                            .parse();
            });
        }
        catch (const ExprError& e) {
            diag("CON-PARSE", Severity::Warning, ctx + ": " + e.what(), cmd.line);
            objs.clear();
            return false;
        }
        return true;
    }

    Value getCells(const Command& cmd) {
        Args a = parseArgs(cmd, "get_cells",
                           {{"-quiet", false}, {"-nocase", false}, {"-regexp", false}, {"-filter", true},
                            {"-of_objects", true}, {"-hierarchical", false}});
        if (!a.valid || rejectMixedOperands(a.positional, "get_cells", cmd.line))
            return deferredTclValue();
        const bool quiet = a.flags.contains("-quiet");
        const bool nocase = a.flags.contains("-nocase");
        const bool hier = a.flags.contains("-hierarchical");
        const bool regexp = a.flags.contains("-regexp");
        const std::string filter = a.opts.contains("-filter") ? a.opts["-filter"].back().text : std::string();
        std::vector<Object> result;
        if (a.opts.contains("-of_objects")) {
            // the cells of pins
            for (const auto& ov : a.opts["-of_objects"]) {
                const auto selected = objectsOf(ov, cmd, "get_cells -of_objects");
                if (!selected)
                    return deferredTclValue();
                for (const auto& o : *selected) {
                    if (o.kind != ObjectKind::Pin) {
                        diag("CON-UNSUPPORTED-OPTION", Severity::Warning, "get_cells: -of_objects requires pins", cmd.line);
                        return deferredTclValue();
                    }
                    for (auto& c : resolver_->pinCells(o))
                        if (std::ranges::find(result, c.name, &Object::name) == result.end())
                            result.push_back(std::move(c));
                }
            }
            if (!filter.empty() && !applyFilter(result, filter, FilterObject::Cell, regexp, "get_cells", cmd))
                return deferredTclValue();
            return objectsValue(std::move(result));
        }
        std::vector<std::string> patterns;
        for (const auto& pv : a.positional) {
            if (pv.hasObjects)
                for (const auto& o : pv.objects)
                    patterns.push_back(o.name);
            else
                for (auto& p : splitList(pv.text))
                    patterns.push_back(std::move(p));
        }
        if (patterns.empty())
            patterns.emplace_back(regexp ? ".*" : "*");
        for (const auto& pat : patterns) {
            std::vector<Object> r;
            if (regexp) {
                try {
                    r = resolver_->cellsRegexp(pat, hier, nocase);
                }
                catch (const std::regex_error&) {
                    diag("CON-PARSE", Severity::Error, "get_cells: invalid regular expression '" + pat + "'", cmd.line);
                    return deferredTclValue();
                }
            }
            else {
                r = resolver_->cells(pat, hier, nocase);
                if (r.empty() && pat.find('|') != std::string::npos)
                    r = resolver_->quartus(pat, QuartusKind::Cells, nocase); // a Quartus name held in a variable
            }
            if (!filter.empty() && !applyFilter(r, filter, FilterObject::Cell, regexp, "get_cells", cmd))
                return deferredTclValue();
            if (r.empty() && !quiet)
                unmatched("get_cells", pat, cmd.line, filter);
            result.insert(result.end(), r.begin(), r.end());
        }
        return objectsValue(std::move(result));
    }

    // ------------------------------------------------------------------
    // proc / return / global / source
    // ------------------------------------------------------------------

    struct Proc {
        std::vector<std::pair<std::string, std::optional<std::string>>> params; ///< name, default
        std::string body;
        std::uint32_t line = 0;
        std::string file;
    };

    static constexpr std::size_t kMaxCallDepth = 64;

    /// proc name params body
    Value procCmd(const Command& cmd) {
        if (cmd.words.size() != 4) {
            diag("CON-PARSE", Severity::Error, "proc: expected 'proc name params body'", cmd.line);
            return {};
        }
        const auto name = subst(cmd.words[1], cmd.line);
        const auto params = subst(cmd.words[2], cmd.line);
        auto body = subst(cmd.words[3], cmd.line);
        if (!name.deferredPeriods.empty() || !params.deferredPeriods.empty() || !body.deferredPeriods.empty())
            return unresolvedTclValue("proc", cmd.line);
        Proc p;
        for (const auto& param : splitList(params.text)) {
            const auto parts = splitList(param);
            if (parts.empty())
                continue;
            p.params.emplace_back(parts[0], parts.size() > 1 ? std::optional<std::string>(parts[1]) : std::nullopt);
        }
        p.body = std::move(body.text);
        p.line = cmd.words[3].line ? cmd.words[3].line : cmd.line;
        p.file = file_;
        procs_[name.text] = std::move(p);
        return {};
    }

    /// Calls a procedure: arguments bound in a new frame, the body run in the
    /// file that defined it; the value is that of `return` or of the last command.
    Value callProc(const Command& cmd, const std::string& name, const Proc& p) {
        if (frames_.size() > kMaxCallDepth) {
            diag("CON-PARSE", Severity::Error, name + ": too many nested procedure calls", cmd.line);
            return {};
        }
        std::vector<Value> args;
        const auto failuresBefore = commandValueFailures_;
        for (std::size_t i = 1; i < cmd.words.size(); ++i) {
            args.push_back(subst(cmd.words[i], cmd.line));
            if (commandValueFailures_ != failuresBefore)
                return deferredTclValue();
        }
        Frame frame;
        std::size_t k = 0;
        for (std::size_t i = 0; i < p.params.size(); ++i) {
            const auto& [pname, def] = p.params[i];
            if (pname == "args" && i + 1 == p.params.size()) {
                Value rest;
                const auto first = k;
                for (; k < args.size(); ++k)
                    appendListValue(rest, args[k], needsListBraces(args[k]));
                rest.listElements = std::make_shared<std::vector<Value>>(
                    std::make_move_iterator(args.begin() + static_cast<std::ptrdiff_t>(first)),
                    std::make_move_iterator(args.end()));
                frame.vars["args"] = std::move(rest);
                continue;
            }
            if (k < args.size())
                frame.vars[pname] = args[k++];
            else if (def)
                frame.vars[pname] = Value{*def, {}, false};
            else {
                diag("CON-PARSE", Severity::Error, "wrong # args: " + name + " needs '" + pname + "'", cmd.line);
                return {};
            }
        }
        if (k < args.size()) {
            diag("CON-PARSE", Severity::Error,
                 "wrong # args: " + name + " takes " + std::to_string(p.params.size()) + " argument(s)", cmd.line);
            return {};
        }
        frames_.push_back(std::move(frame));
        struct RestoreProcedure {
            std::vector<Frame>& frames;
            std::string& file;
            std::string caller;
            ~RestoreProcedure() {
                frames.pop_back();
                file = std::move(caller);
            }
        } restore{frames_, file_, std::exchange(file_, p.file)};
        try {
            return runScript(p.body, p.line);
        }
        catch (TclCompletion& completion) {
            if (completion.level > 0) {
                if (consumeReturnLevel(completion))
                    return std::move(completion.value);
            }
            else if (completion.code == TclCode::Break || completion.code == TclCode::Continue) {
                // A raw loop completion cannot escape a procedure. An explicit
                // return with that completion code can reach the caller's loop.
                completion.detail = outsideLoop(completion.code);
                completion.code = TclCode::Error;
            }
            throw;
        }
    }

    [[noreturn]] void scriptError(std::string message, std::uint32_t line) const {
        throw TclCompletion{TclCode::Error, 0, {}, file_, line, std::move(message)};
    }

    Value returnCmd(const Command& cmd) {
        auto args = substituteArguments(cmd);
        if (!args)
            scriptError("return depends on a failed Tcl argument", cmd.line);
        const auto resultCount = args->size() % 2;
        const auto options = std::span(*args).first(args->size() - resultCount);
        TclCompletion completion{TclCode::Ok, 1, resultCount ? std::move(args->back()) : Value{},
                                 file_, cmd.line, {}};
        if (!options.empty()) {
            std::vector<std::string> text;
            text.reserve(options.size());
            for (std::size_t i = 0; i < options.size(); i += 2) {
                auto& name = options[i];
                auto& value = options[i + 1];
                if (name.hasObjects || !name.deferredPeriods.empty())
                    scriptError("return options depend on unresolved Tcl values", cmd.line);
                if (name.text == "-options" && value.returnOptions) {
                    text.push_back("-code");
                    text.push_back(std::to_string(value.returnOptions->code));
                    text.push_back("-level");
                    text.push_back(std::to_string(value.returnOptions->level));
                    continue;
                }
                if (value.hasObjects || !value.deferredPeriods.empty())
                    scriptError("return options depend on unresolved Tcl values", cmd.line);
                text.push_back(std::move(name.text));
                text.push_back(std::move(value.text));
            }
#ifdef OPENCDC_HAS_TCL_REGEXP
            const auto parsed = parseTclReturnOptions(text);
            if (!parsed.error.empty())
                scriptError("return: " + parsed.error, cmd.line);
            completion.level = static_cast<std::uint64_t>(parsed.level);
            completion.code = static_cast<TclCode>(parsed.code);
#else
            constexpr std::string_view codes[] = {"ok", "error", "return", "break", "continue"};
            for (std::size_t i = 0; i < text.size(); i += 2) {
                const auto& option = text[i];
                const auto& value = text[i + 1];
                if (option == "-options")
                    scriptError("return -options is unavailable in this build", cmd.line);
                if (option == "-code") {
                    const auto match = std::ranges::find(codes, value);
                    const auto number = match == std::end(codes) ? toInteger(value) :
                        std::optional<long long>(std::distance(std::begin(codes), match));
                    if (!number || *number < std::numeric_limits<int>::min() || *number > std::numeric_limits<int>::max())
                        scriptError("return: invalid completion code '" + value + "'", cmd.line);
                    completion.code = static_cast<TclCode>(*number);
                }
                if (option == "-level") {
                    const auto number = toInteger(value);
                    if (!number || *number < 0 || *number > std::numeric_limits<int>::max())
                        scriptError("return: invalid return level '" + value + "'", cmd.line);
                    completion.level = static_cast<std::uint64_t>(*number);
                }
            }
            if (completion.code == TclCode::Return) {
                completion.code = TclCode::Ok;
                ++completion.level;
            }
#endif
        }
        if (completion.level == 0 && completion.code == TclCode::Ok)
            return std::move(completion.value);
        throw completion;
    }

    Value errorCmd(const Command& cmd) {
        auto args = substituteArguments(cmd);
        if (!args)
            scriptError("error depends on a failed Tcl argument", cmd.line);
        if (args->empty() || args->size() > 3)
            scriptError("error: expected a message, optional error info and optional error code", cmd.line);
        throw TclCompletion{TclCode::Error, 0, std::move(args->front()), file_, cmd.line, {}};
    }

    bool saveCatchValue(const std::string& name, Value value, const char* message, std::uint32_t line) {
        auto binding = variableBinding(name);
        if (unresolvedVariableBinding(binding)) {
            unresolvedVariableState("catch", name, line);
            return false;
        }
        if (variableTypeError(binding))
            scriptError(message, line);
        varRef(std::move(binding)) = std::move(value);
        return true;
    }

    Value catchCmd(const Command& cmd) {
        auto args = substituteArguments(cmd);
        if (!args)
            return deferredTclValue();
        if (args->empty() || args->size() > 3)
            scriptError("wrong # args: should be \"catch script ?resultVarName? ?optionVarName?\"", cmd.line);
        for (const auto& arg : *args) {
            if (arg.hasObjects || rejectDeferredOperand(arg, "catch", "a script or variable name", cmd.line)) {
                if (arg.hasObjects)
                    diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                         "catch requires a concrete script and variable names", cmd.line);
                return failedCommandValue();
            }
        }
        const auto failuresBefore = commandValueFailures_;
        const auto bodyLine = cmd.words[1].line ? cmd.words[1].line : cmd.line;
        TclReturnState options;
        Value result;
        {
            struct RestoreCatch {
                bool& catching;
                bool previous;
                ~RestoreCatch() { catching = previous; }
            } restore{catchingTcl_, std::exchange(catchingTcl_, true)};
            try {
                result = runScript(args->front().text, bodyLine, true);
            }
            catch (TclCompletion& completion) {
                options = {static_cast<int>(completion.code), completion.level};
                result = completion.detail.empty() ? std::move(completion.value) :
                                                     Value{std::move(completion.detail), {}, false};
            }
        }
        const bool known = commandValueFailures_ == failuresBefore;
        if (!known) {
            // Catch itself supplies an integer even when the inner script's
            // outcome is unknown. Keep the assignments, but defer their values.
            commandValueFailures_ = failuresBefore;
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 "catch completion depends on an unmodeled script operation", cmd.line);
            result = deferredTclValue();
        }
        if (known && options.level == 0 && options.code == static_cast<int>(TclCode::Error)) {
            if (!saveCatchValue("::errorCode", deferredTclValue(), "couldn't save Tcl error metadata", cmd.line) ||
                !saveCatchValue("::errorInfo", deferredTclValue(), "couldn't save Tcl error metadata", cmd.line))
                return deferredTclValue();
        }
        if (args->size() >= 2 &&
            !saveCatchValue((*args)[1].text, std::move(result), "couldn't save command result in variable", cmd.line))
            return deferredTclValue();
        if (args->size() == 3) {
            auto savedOptions = deferredTclValue();
            if (known)
                savedOptions.returnOptions = options;
            if (!saveCatchValue((*args)[2].text, std::move(savedOptions), "couldn't save return options in variable", cmd.line))
                return deferredTclValue();
        }
        if (!known)
            return deferredTclValue();
        return Value{std::to_string(options.level ? static_cast<int>(TclCode::Return) : options.code), {}, false};
    }

    Value globalCmd(const Command& cmd) {
        if (frames_.size() == 1)
            return {};
        for (const auto& word : std::span(cmd.words).subspan(1)) {
            const auto name = subst(word, cmd.line);
            if (rejectDeferredOperand(name, "global", "the variable name", cmd.line))
                return failedCommandValue();
            if (isArrayElement(name.text)) {
                diag("CON-PARSE", Severity::Error, "global requires a variable name, not an array element", cmd.line);
                return failedCommandValue();
            }
            const auto rootName = unqualifiedRootName(name.text);
            const auto separator = rootName.rfind("::");
            const auto localName = separator == std::string_view::npos ? rootName : rootName.substr(separator + 2);
            auto& frame = frames_.back();
            const auto alias = frame.globals.find(localName);
            const auto local = frame.vars.find(localName);
            if ((local != frame.vars.end() && !std::holds_alternative<std::monostate>(local->second)) ||
                (alias != frame.globals.end() && alias->second != rootName)) {
                diag("CON-PARSE", Severity::Error, "global: '" + std::string(localName) + "' already names a local variable",
                     cmd.line);
                return failedCommandValue();
            }
            frame.globals.try_emplace(std::string(localName), rootName);
        }
        return {};
    }

    Value unsetCmd(const Command& cmd) {
        const auto failuresBefore = commandValueFailures_;
        std::vector<Value> names;
        for (const auto& word : std::span(cmd.words).subspan(1))
            names.push_back(subst(word, cmd.line));
        if (failuresBefore != commandValueFailures_)
            return deferredTclValue();
        std::span<const Value> operands(names);
        const bool ignoreMissing = !operands.empty() && operands.front().text == "-nocomplain" &&
                                   operands.front().deferredPeriods.empty();
        if (ignoreMissing)
            operands = operands.subspan(1);
        if (!operands.empty() && operands.front().text == "--" && operands.front().deferredPeriods.empty())
            operands = operands.subspan(1);
        for (const auto& name : operands) {
            if (rejectDeferredOperand(name, "unset", "the variable name", cmd.line))
                return failedCommandValue();
            const auto binding = variableBinding(name.text);
            if (unmodeledVariableState(binding))
                return unresolvedVariableState("unset", name.text, cmd.line);
            if (eraseVariable(binding))
                continue;
            if (!ignoreMissing) {
                diag("CON-PARSE", Severity::Error, "unset: undefined variable '" + name.text + "'", cmd.line);
                return failedCommandValue();
            }
            if (!binding.index)
                binding.frame.vars.try_emplace(binding.key);
        }
        return {};
    }

    Value infoCmd(const Command& cmd) {
        if (cmd.words.size() < 2) {
            diag("CON-PARSE", Severity::Error, "info: expected a subcommand", cmd.line);
            return failedCommandValue();
        }
        const auto operation = subst(cmd.words[1], cmd.line);
        if (rejectDeferredOperand(operation, "info", "the subcommand", cmd.line))
            return failedCommandValue();
        if (operation.text == "exists") {
            if (cmd.words.size() != 3) {
                diag("CON-PARSE", Severity::Error, "info exists: expected one variable name", cmd.line);
                return failedCommandValue();
            }
            const auto name = subst(cmd.words[2], cmd.line);
            if (rejectDeferredOperand(name, "info exists", "the variable name", cmd.line))
                return failedCommandValue();
            const auto binding = variableBinding(name.text);
            if (unmodeledVariableState(binding))
                return unresolvedVariableState("info exists", name.text, cmd.line);
            const bool exists = variableValue(binding) || (!binding.index && arrayValue(binding));
            return Value{exists ? "1" : "0", {}, false};
        }
        if (operation.text != "script") {
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 "info " + operation.text + " is not supported in constraints", cmd.line);
            return failedCommandValue();
        }
        if (cmd.words.size() != 2) {
            diag("CON-PARSE", Severity::Error, "info script: expected no arguments", cmd.line);
            return failedCommandValue();
        }
        // Unlike diagnostic locations, the active file does not change when
        // calling a procedure defined in another constraint file.
        return activeConstraintFiles_.empty() ? Value{} : Value{toUtf8(activeConstraintFiles_.back()), {}, false};
    }

#ifdef OPENCDC_HAS_TCL_REGEXP
    Value arrayError(std::string_view operation, const std::string& message, std::uint32_t line) {
        std::string command = "array";
        if (!operation.empty())
            command += " " + std::string(operation);
        diag("CON-PARSE", Severity::Error, command + ": " + message, line);
        return failedCommandValue();
    }

    Value arraySet(const std::string& name, const std::string& text, std::uint32_t line) {
        const auto binding = variableBinding(name);
        if (binding.index || std::get_if<Value>(variableSlot(binding)))
            return arrayError("set", "'" + name + "' cannot be used as an array", line);
        if (unresolvedVariableBinding(binding) || (!variableSlot(binding) && runtimeVariable(binding)))
            return unresolvedVariableState("array set", name, line);
        auto entries = parseTclList(text);
        if (!entries.error.empty())
            return arrayError("set", entries.error, line);
        if (entries.words.size() % 2 != 0)
            return arrayError("set", "expected an even number of list elements", line);
        // Validate the entire input before applying any of its assignments.
        auto& slot = binding.frame.vars[binding.key];
        auto* array = std::get_if<TclArray>(&slot);
        if (!array)
            array = &slot.emplace<TclArray>();
        for (std::size_t i = 0; i < entries.words.size(); i += 2)
            array->insert_or_assign(std::move(entries.words[i]), Value{std::move(entries.words[i + 1]), {}, false});
        return {};
    }

    Value arrayCmd(const Command& cmd) {
        const auto failuresBefore = commandValueFailures_;
        std::vector<std::string> args;
        for (const auto& word : std::span(cmd.words).subspan(1)) {
            auto value = subst(word, cmd.line);
            if (commandValueFailures_ != failuresBefore)
                return deferredTclValue();
            if (rejectDeferredOperand(value, "array", "an argument", cmd.line))
                return failedCommandValue();
            if (value.hasObjects) {
                diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                     "array requires concrete Tcl strings rather than design collections", cmd.line);
                return failedCommandValue();
            }
            args.push_back(std::move(value.text));
        }
        if (args.size() < 2)
            return arrayError("", "expected a subcommand and an array name", cmd.line);
        const auto& operation = args[0];
        const auto& name = args[1];
        const auto operands = std::span(args).subspan(2);
        if (operation == "set") {
            if (operands.size() != 1)
                return arrayError(operation, "expected one key/value list", cmd.line);
            return arraySet(name, operands.front(), cmd.line);
        }
        const bool querySize = operation == "exists" || operation == "size";
        const bool get = operation == "get";
        const bool unset = operation == "unset";
        const bool names = operation == "names";
        if (!querySize && !get && !unset && !names) {
            diag(substitutingCommand_ ? "CON-TCL-DEFERRED-COMMAND" : "CON-UNSUPPORTED-COMMAND", Severity::Warning,
                 "Tcl subcommand 'array " + operation + "' is not supported; the command was skipped", cmd.line);
            return failedCommandValue();
        }
        if (operands.size() > (querySize ? 0U : names ? 2U : 1U))
            return arrayError(operation, "wrong number of arguments", cmd.line);
        const auto binding = variableBinding(name);
        if (!binding.index && !variableSlot(binding) && &binding.frame == &frames_.front())
            return unresolvedVariableState("array " + operation, name, cmd.line);
        auto* array = binding.index ? nullptr : arrayValue(binding);
        if (operation == "exists")
            return Value{array ? "1" : "0", {}, false};
        if (operation == "size")
            return Value{std::to_string(array ? array->size() : 0), {}, false};
        if (unset && operands.empty()) {
            if (array)
                eraseVariable(binding);
            return {};
        }
        std::vector<std::string> keys;
        if (array) {
            keys.reserve(array->size());
            for (const auto& [key, value] : *array)
                keys.push_back(key);
        }
        if (!operands.empty()) {
            auto matched = matchTclArrayKeys(keys, operands);
            if (!matched.error.empty())
                return arrayError(operation, matched.error, cmd.line);
            keys = std::move(matched.words);
        }
        if (unset) {
            for (const auto& key : keys)
                array->erase(key);
            return {};
        }
        if (keys.size() > 1) {
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 "array " + operation + ": iteration order for multiple matching elements is unspecified", cmd.line);
            return failedCommandValue();
        }
        if (get && !keys.empty()) {
            const auto& value = array->at(keys.front());
            if (rejectDeferredOperand(value, "array get", "an element value", cmd.line))
                return failedCommandValue();
            if (value.hasObjects) {
                diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                     "array get cannot serialize a design collection element", cmd.line);
                return failedCommandValue();
            }
            keys.push_back(value.text);
        }
        auto text = formatTclList(keys);
        if (splitList(text) != keys) {
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 "array " + operation + " produced a list element whose quoting is not modeled", cmd.line);
            return failedCommandValue();
        }
        return Value{std::move(text), {}, false};
    }
#endif

    Value fileCmd(const Command& cmd) {
        if (cmd.words.size() < 2) {
            diag("CON-PARSE", Severity::Error, "file: expected a path subcommand", cmd.line);
            return failedCommandValue();
        }
        const auto operation = subst(cmd.words[1], cmd.line);
        if (rejectDeferredOperand(operation, "file", "the subcommand", cmd.line))
            return failedCommandValue();
#ifdef OPENCDC_HAS_TCL_REGEXP
        constexpr std::array allowed = {
            std::pair<std::string_view, TclPathOperation>{"dirname", TclPathOperation::Dirname},
            std::pair<std::string_view, TclPathOperation>{"join", TclPathOperation::Join},
            std::pair<std::string_view, TclPathOperation>{"normalize", TclPathOperation::Normalize},
            std::pair<std::string_view, TclPathOperation>{"tail", TclPathOperation::Tail},
        };
        if (const auto found = std::ranges::find_if(allowed, [&](const auto& op) { return op.first == operation.text; });
            found != allowed.end()) {
            std::vector<std::string> arguments;
            arguments.reserve(cmd.words.size() - 2);
            for (const auto& word : std::span(cmd.words).subspan(2)) {
                auto value = subst(word, cmd.line);
                if (rejectDeferredOperand(value, "file " + operation.text, "a path argument", cmd.line))
                    return failedCommandValue();
                if (value.text.find('\0') != std::string::npos) {
                    diag("CON-PARSE", Severity::Error, "file " + operation.text + ": path contains a NUL byte", cmd.line);
                    return failedCommandValue();
                }
                arguments.push_back(std::move(value.text));
            }
            if (found->second == TclPathOperation::Normalize && arguments.size() == 1 &&
                !activeConstraintFiles_.empty() && !arguments.front().starts_with('~')) {
                const auto path = fromUtf8(arguments.front());
                if (!path.is_absolute())
                    arguments.front() = toUtf8(activeConstraintFiles_.back().parent_path() / path);
            }
            auto result = runTclPath(found->second, arguments);
            if (result.error) {
                diag("CON-PARSE", Severity::Error, result.text, cmd.line);
                return failedCommandValue();
            }
            return Value{std::move(result.text), {}, false};
        }
#endif
        diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
             "file " + operation.text + " is not supported in constraints", cmd.line);
        return failedCommandValue();
    }

    /// source ?-encoding name? file: relative paths are searched in the
    /// directory of the current file, then in SdcOptions::sourceDirs.
    Value sourceCmd(const Command& cmd) {
        std::vector<std::string> arguments;
        arguments.reserve(cmd.words.size() - 1);
        for (const auto& word : std::span(cmd.words).subspan(1)) {
            auto value = subst(word, cmd.line);
            if (rejectDeferredOperand(value, "source", "the file name or encoding", cmd.line))
                return failedCommandValue();
            arguments.push_back(std::move(value.text));
        }
        auto operands = std::span<const std::string>(arguments);
        // Vivado's optional trace suppression has no effect on constraint evaluation.
        if (!out_.quartus && operands.size() > 1 && operands.front() == "-notrace")
            operands = operands.subspan(1);
        const bool hasEncoding = operands.size() == 3 && operands.front() == "-encoding";
        if (operands.size() != 1 && !hasEncoding) {
            diag("CON-PARSE", Severity::Error, "source: expected source ?-encoding encodingName? fileName", cmd.line);
            return failedCommandValue();
        }
        const auto& name = operands.back();
        if (name.empty() || name.find('\0') != std::string::npos ||
            (hasEncoding && (operands[1].empty() || operands[1].find('\0') != std::string::npos))) {
            diag("CON-PARSE", Severity::Error, "source: file and encoding names must be nonempty text", cmd.line);
            return failedCommandValue();
        }
        const std::filesystem::path rel = fromUtf8(name);
        std::vector<std::filesystem::path> candidates;
        if (rel.is_absolute())
            candidates.push_back(rel);
        else {
            candidates.push_back(fromUtf8(file_).parent_path() / rel);
            for (const auto& d : options_.sourceDirs)
                candidates.push_back(d / rel);
        }
        std::error_code ec;
        for (const auto& c : candidates) {
            if (!std::filesystem::is_regular_file(c, ec))
                continue;
            const auto path = canonicalConstraintPath(c);
            if (!canInclude(path, "source", cmd.line))
                return failedCommandValue();
            auto bytes = readSourceBytes(c);
            if (!bytes)
                continue;
            // The report writer must also protect files whose decoding failed.
            out_.files.push_back(path);
            const auto encodingError = [&](const std::string& problem) {
                diag("CON-SOURCE-ENCODING", Severity::Error, "source: " + problem + " in '" + toUtf8(path) + "'", cmd.line);
                return failedCommandValue();
            };
            std::string script;
            if (!hasEncoding)
                script = decodeSourceText(*bytes).utf8;
            else if (operands[1] == "utf-8") {
                // Older system Tcl releases may accept invalid byte sequences as Latin-1.
                std::string_view utf8(*bytes);
                utf8 = utf8.substr(0, utf8.find('\x1A'));
                if (utf8.starts_with("\xEF\xBB\xBF"))
                    utf8.remove_prefix(3);
                if (!isValidUtf8(utf8))
                    return encodingError("invalid UTF-8");
                script = utf8;
            }
            else {
#if defined(__APPLE__)
                auto decoded = decodeTclSource(*bytes, operands[1]);
                if (!decoded.error.empty())
                    return encodingError(decoded.error);
                script = std::move(decoded.utf8);
#else
                return encodingError("Tcl encoding '" + operands[1] + "' is unavailable in this build");
#endif
            }
            prepareSourcedScript(script);
            return runConstraintScript(script, toUtf8(path), path, true);
        }
        std::string searched;
        for (const auto& c : candidates)
            searched += (searched.empty() ? "" : ", ") + toUtf8(c.lexically_normal());
        diag("CON-OPEN", Severity::Warning,
             "source: cannot find '" + name + "' (searched " + searched +
                 "); add the directory the scripts are run from to the project's tclSourceDirs",
             cmd.line);
        return failedCommandValue();
    }

    // ------------------------------------------------------------------
    // Quartus collections
    // ------------------------------------------------------------------

    /// A -from/-to value that Quartus reads as a collection of keepers: a plain
    /// (or braced) name, not a command, variable or "*", in Quartus constraints
    /// (or with a Quartus hierarchy separator '|').
    bool implicitKeepers(const Word& w) const {
        if (w.prepared && w.prepared->hasObjects)
            return false;
        if (w.kind == Word::Kind::Bare && (w.raw.starts_with('[') || w.raw.starts_with('$') || w.raw.starts_with('-')))
            return false;
        if (w.raw == "*" || w.raw.empty())
            return false;
        if (w.kind == Word::Kind::Quoted && (w.raw.find('[') != std::string::npos || w.raw.find('$') != std::string::npos))
            return false;
        return out_.quartus || w.raw.find('|') != std::string::npos;
    }

    /// The keepers (registers, ports, pins) matching the plain names of `text`.
    Value keeperCollection(const std::string& text, std::uint32_t line) {
        std::vector<Object> result;
        for (const auto& pat : splitList(text)) {
            auto r = resolver_->quartus(pat, QuartusKind::Keepers, false);
            if (r.empty())
                unmatched("set_false_path", pat, line);
            for (auto& o : r)
                if (std::ranges::find(result, o.name, &Object::name) == result.end())
                    result.push_back(std::move(o));
        }
        return objectsValue(std::move(result));
    }

    /// get_cells written with Quartus names: a pattern containing
    /// '|' (never part of a Vivado name; -regexp patterns and filters excluded)
    static bool quartusNames(const Command& cmd) {
        bool skipNext = false;
        for (std::size_t i = 1; i < cmd.words.size(); ++i) {
            const auto& w = cmd.words[i];
            if (skipNext) {
                skipNext = false;
                continue;
            }
            if (optionWord(w)) {
                if (w.raw == "-regexp")
                    return false;
                skipNext = w.raw == "-filter" || w.raw.starts_with("-of");
                continue;
            }
            if (w.raw.find('|') != std::string::npos)
                return true;
        }
        return false;
    }

    /// get_registers / get_keepers / get_nodes / get_cells with
    /// Quartus names ('|' separated).
    Value quartusQuery(const Command& cmd, const std::string& name) {
        Args a = parseArgs(cmd, name,
                           {{"-nowarn", false}, {"-nocase", false}, {"-no_duplicates", false}, {"-compatibility_mode", false},
                            {"-hierarchical", false}, {"-quiet", false}});
        if (!a.valid || rejectMixedOperands(a.positional, name, cmd.line))
            return deferredTclValue();
        const bool nowarn = a.flags.contains("-nowarn") || a.flags.contains("-quiet");
        const bool nocase = a.flags.contains("-nocase");
        QuartusKind kind = name == "get_registers" ? QuartusKind::Registers
                           : name == "get_keepers" ? QuartusKind::Keepers
                           : name == "get_nodes"   ? QuartusKind::Nodes
                                                   : QuartusKind::Cells;
        std::vector<std::string> patterns;
        for (const auto& pv : a.positional) {
            if (pv.hasObjects)
                for (const auto& o : pv.objects)
                    patterns.push_back(o.name);
            else
                for (auto& p : splitList(pv.text))
                    patterns.push_back(std::move(p));
        }
        if (patterns.empty())
            patterns.emplace_back("*");
        std::vector<Object> result;
        for (const auto& pat : patterns) {
            auto r = resolver_->quartus(pat, kind, nocase);
            if (r.empty() && !nowarn)
                unmatched(name, pat, cmd.line);
            for (auto& o : r)
                if (std::ranges::find(result, o.name, &Object::name) == result.end())
                    result.push_back(std::move(o));
        }
        return objectsValue(std::move(result));
    }

    /// foreach_in_collection var collection body
    Value foreachInCollection(const Command& cmd) {
        if (cmd.words.size() != 4) {
            diag("CON-PARSE", Severity::Error, "foreach_in_collection: expected 'var collection body'", cmd.line);
            return {};
        }
        const auto var = subst(cmd.words[1], cmd.line);
        const Value coll = subst(cmd.words[2], cmd.line);
        if (rejectDeferredOperand(var, "foreach_in_collection", "the variable name", cmd.line) ||
            rejectDeferredOperand(coll, "foreach_in_collection", "the collection", cmd.line))
            return deferredTclValue();
        if (!coll.hasObjects) {
            diag("CON-PARSE", Severity::Warning, "foreach_in_collection: '" + coll.text + "' is not a collection", cmd.line);
            return {};
        }
        const auto objects = collectionForTcl(coll, "foreach_in_collection", cmd.line);
        if (!objects)
            return deferredTclValue();
        const auto failuresBefore = commandValueFailures_;
        for (const auto& o : *objects) {
            auto* destination = variableForWrite(var.text, cmd.line);
            if (!destination)
                return deferredTclValue();
            *destination = Value{o.name, {o}, true};
            const bool stop = loopBodyBreaks(cmd.words[3], cmd.line);
            if (failedSubstitutionSince(failuresBefore))
                return deferredTclValue();
            if (stop)
                break;
        }
        return {};
    }

    Value addToCollection(const Command& cmd, const std::string& name) {
        std::vector<Object> objects;
        std::unordered_map<std::string, std::vector<std::size_t>> confirmed;
        std::unordered_map<std::size_t, ClockEvidenceBuilder> combined;
        std::optional<Object> emptyClockSelection;
        const auto appendClock = [&](const std::string& clockName, const BitRef& source, std::uint64_t declarationId,
                                     const TclClockEvidenceRef& evidence) {
            auto& indices = confirmed[clockName];
            const auto found = std::ranges::find_if(indices, [&](std::size_t index) {
                const auto& prior = objects[index];
                return prior.clockDeclarationId == declarationId && (declarationId != 0 || prior.clockSource == source);
            });
            if (found == indices.end()) {
                indices.push_back(objects.size());
                objects.push_back(exactClockObject(clockName, source, declarationId, evidence));
                return;
            }
            auto& prior = objects[*found];
            if (!prior.clockSource.valid())
                prior.clockSource = source;
            if (evidence) {
                auto [entry, fresh] = combined.try_emplace(*found);
                if (fresh)
                    entry->second.add(prior.clockEvidence);
                entry->second.add(evidence);
            }
        };
        for (std::size_t i = 1; i < cmd.words.size(); ++i) {
            Value value = subst(cmd.words[i], cmd.line);
            if (rejectDeferredOperand(value, name, "a collection", cmd.line) ||
                rejectMixedCollection(value, name, cmd.line))
                return deferredTclValue();
            if (!value.hasObjects && !value.text.empty()) {
                diag(kTclClockCollectionCode, Severity::Warning, name + ": collection operands contain non-object list elements",
                     cmd.line);
                return deferredTclValue();
            }
            for (auto& object : value.objects) {
                if (object.kind == ObjectKind::Clock) {
                    if (object.exactClockName) {
                        appendClock(object.name, object.clockSource, object.clockDeclarationId, object.clockEvidence);
                        continue;
                    }
                    // A literal lookup that already found its exact declaration has no late-bound members.
                    const bool literal = object.clockDeclarationLimit && !object.clockQuery &&
                        object.name.find_first_of("*?\\") == std::string::npos &&
                        object.clockMembers && object.clockMembers->size() == 1 && object.clockMembers->front().name == object.name;
                    if (object.hasPhysicalClockSnapshot() || literal) {
                        for (const auto& member : *object.clockMembers)
                            appendClock(member.name, member.source, member.declarationId, member.evidence);
                        if (object.clockMembers->empty() && !emptyClockSelection)
                            emptyClockSelection = std::move(object);
                        continue;
                    }
                }
                if (std::ranges::none_of(objects, [&](const Object& prior) {
                        return prior.kind == object.kind && prior.name == object.name && prior.bits == object.bits &&
                               prior.clockQuery == object.clockQuery && prior.exactClockName == object.exactClockName &&
                               prior.clockMembers == object.clockMembers && prior.clockSource == object.clockSource &&
                               prior.clockDeclarationId == object.clockDeclarationId &&
                               prior.clockDeclarationLimit == object.clockDeclarationLimit && prior.clockEvidence == object.clockEvidence;
                    }))
                    objects.push_back(std::move(object));
            }
        }
        for (const auto& [index, evidence] : combined) {
            objects[index].clockEvidence = evidence.snapshot();
            objects[index].physicalClockSelection = objects[index].clockEvidence != nullptr;
        }
        if (objects.empty() && emptyClockSelection)
            objects.push_back(std::move(*emptyClockSelection));
        return objectsValue(std::move(objects));
    }

    /// get_collection_size, get_node_info/get_object_info -name,
    /// query_collection, add_to_collection
    Value collectionCmd(const Command& cmd, const std::string& name) {
        if (name == "get_collection_size") {
            if (cmd.words.size() != 2) {
                diag("CON-PARSE", Severity::Error, "get_collection_size: expected one collection", cmd.line);
                return {};
            }
            const Value v = subst(cmd.words[1], cmd.line);
            if (rejectDeferredOperand(v, name, "the collection", cmd.line))
                return deferredTclValue();
            if (!v.hasObjects)
                return Value{std::to_string(splitList(v.text).size()), {}, false};
            const auto objects = collectionForTcl(v, name, cmd.line);
            return objects ? Value{std::to_string(objects->size()), {}, false} : deferredTclValue();
        }
        if (name == "get_node_info" || name == "get_object_info") {
            Args a = parseArgs(cmd, name, {{"-name", false}, {"-type", false}});
            if (a.deferredOperand)
                return deferredTclValue();
            if (!a.flags.contains("-name") || a.positional.size() != 1) {
                diag("CON-UNSUPPORTED-COMMAND", Severity::Warning, name + ": only '-name <object>' is supported", cmd.line);
                return {};
            }
            const auto& v = a.positional[0];
            if (rejectMixedCollection(v, name, cmd.line))
                return deferredTclValue();
            if (!v.objects.empty() && v.objects.front().kind == ObjectKind::Clock) {
                Value first{v.objects.front().name, {v.objects.front()}, true};
                const auto objects = collectionForTcl(first, name, cmd.line);
                if (!objects)
                    return deferredTclValue();
                if (objects->empty())
                    return {};
                const auto& clock = objects->front();
                return useTclClockName(clock) ? Value{clock.name, {}, false} : deferredTclValue();
            }
            return Value{v.hasObjects && !v.objects.empty() ? v.objects.front().name : v.text, {}, false};
        }
        if (name == "query_collection") {
            Args a = parseArgs(cmd, name, {{"-all", false}, {"-list_format", false}, {"-report_format", false}, {"-limit", true}});
            if (!a.valid)
                return a.deferredOperand ? deferredTclValue() : Value{};
            Value output;
            const bool asList = a.flags.contains("-list_format");
            std::vector<std::string> names;
            for (const auto& v : a.positional) {
                const auto objects = collectionForTcl(v, name, cmd.line);
                if (!objects)
                    return deferredTclValue();
                for (const auto& o : *objects) {
                    if (o.kind == ObjectKind::Clock && !useTclClockName(o))
                        return deferredTclValue();
                    if (asList) {
                        const Value member{o.name, {}, false};
                        appendListValue(output, member, needsListBraces(member) || o.name.starts_with('{'));
                        names.push_back(o.name);
                    }
                    else {
                        output.text += (output.text.empty() ? "" : " ") + o.name;
                    }
                }
            }
            if (asList && splitList(output.text) != names) {
                diag(kTclClockCollectionCode, Severity::Warning,
                     "query_collection: a member name cannot be represented as a Tcl list element", cmd.line);
                return deferredTclValue();
            }
            return output;
        }
        return addToCollection(cmd, name);
    }

    bool isFitterJtagPort(std::string_view pattern) const {
        static constexpr std::string_view ports[] = {
            "altera_reserved_tck", "altera_reserved_tms", "altera_reserved_tdi",
            "altera_reserved_tdo", "altera_reserved_ntrst"
        };
        return std::ranges::find(ports, pattern) != std::end(ports) && curScope_.empty() &&
               (out_.quartus || std::filesystem::path(file_).extension() == ".sdc");
    }

    bool isFitterTckOperand(const Value& value) const {
        if (value.hasObjects)
            return value.fitterJtagTck;
        const auto names = splitList(value.text);
        return names.size() == 1 && names.front() == "altera_reserved_tck" && isFitterJtagPort(names.front());
    }

    /// An object query that matched nothing.
    void unmatched(const std::string& ctx, const std::string& pattern, std::uint32_t line,
                   const std::string& filter = {}, bool port = false) {
        // the inside of Vivado debug cores (ILA, VIO, debug hub) is generated by Vivado, not RTL
        static constexpr std::string_view kDebugInternals[] = {"ila_core_inst", "u_ila_", "vio_core_inst", "dbg_hub",
                                                              "xsdbm", "ltlib_v1_0_0"};
        const bool debugCore = std::ranges::any_of(kDebugInternals, [&](std::string_view k) {
            return pattern.find(k) != std::string::npos || filter.find(k) != std::string::npos;
        });
        const std::string shown = "'" + pattern + "'" + (filter.empty() ? "" : " with filter {" + filter + "}");
        if ((port || ctx == "create_clock") && isFitterJtagPort(pattern))
            diag("CON-UNMATCHED", Severity::Info,
                 ctx + ": dedicated Quartus JTAG port '" + pattern + "' is absent from the analyzed RTL",
                 line);
        else if (const auto bb = resolver_->blackBoxContaining(pattern))
            diag("CON-UNMATCHED", Severity::Info,
                 ctx + ": " + shown + " is inside the black box '" + *bb + "', whose contents are not modelled", line);
        else if (debugCore)
            diag("CON-UNMATCHED", Severity::Info,
                 ctx + ": " + shown +
                     " refers to the inside of a Vivado debug core (ILA/VIO/debug hub), which is not part of the RTL",
                 line);
        else
            diag("CON-UNMATCHED", Severity::Warning, ctx + ": nothing matches " + shown, line);
    }

    Value exec(const Command& cmd) {
        const Value head = subst(cmd.words[0], cmd.line);
        if (rejectDeferredOperand(head, "Tcl command", "the command name", cmd.line))
            return failedCommandValue();
        const std::string& name = head.text;
        const auto unavailable = [&](const char* code, const std::string& message) {
            diag(substitutingCommand_ ? "CON-TCL-DEFERRED-COMMAND" : code, Severity::Warning, message, cmd.line);
            return failedCommandValue();
        };
        if (name == "derive_pll_clocks" || name == "derive_clock_uncertainty" || name == "get_registers" ||
            name == "get_keepers" || name == "get_nodes" || name == "set_time_format" || name == "get_clock_info")
            out_.quartus = true; // Quartus SDC: its plain names are keeper collections
        // Vivado completes unique command abbreviations: open-logic's scoped
        // constraints write `get_cell`
        static const std::map<std::string, std::string, std::less<>> kAbbreviations = {
            {"get_cell", "get_cells"}, {"get_pin", "get_pins"}, {"get_port", "get_ports"},
            {"get_net", "get_nets"},   {"get_clock", "get_clocks"}};
        if (const auto a = kAbbreviations.find(name); a != kAbbreviations.end() && !procs_.contains(name)) {
            Command full = cmd;
            full.words[0] = Word{Word::Kind::Bare, a->second, cmd.words[0].line};
            return exec(full);
        }
        if (name == "set") {
            if (cmd.words.size() != 2 && cmd.words.size() != 3) {
                if (catchingTcl_)
                    scriptError("wrong # args: should be \"set varName ?newValue?\"", cmd.line);
                diag("CON-PARSE", Severity::Error, "set: wrong number of arguments", cmd.line);
                return {};
            }
            const auto variable = subst(cmd.words[1], cmd.line);
            if (rejectDeferredOperand(variable, "set", "the variable name", cmd.line))
                return deferredTclValue();
            if (cmd.words.size() == 2)
                return readVariableName(variable.text, cmd.line);
            const auto failuresBefore = commandValueFailures_;
            Value value = subst(cmd.words[2], cmd.line);
            if (failuresBefore != commandValueFailures_)
                return deferredTclValue();
            auto binding = variableBinding(variable.text);
            if (const auto* error = variableTypeError(binding))
                return invalidVariableType(variable.text, error, cmd.line);
            varRef(std::move(binding)) = value;
            return value;
        }
        if (name == "proc")
            return procCmd(cmd);
        if (name == "return")
            return returnCmd(cmd);
        if (name == "error")
            return errorCmd(cmd);
        if (name == "catch")
            return catchCmd(cmd);
        if (name == "global")
            return globalCmd(cmd);
        if (name == "unset")
            return unsetCmd(cmd);
        if (name == "info")
            return infoCmd(cmd);
#ifdef OPENCDC_HAS_TCL_REGEXP
        if (name == "array")
            return arrayCmd(cmd);
        if (name == "switch")
            return switchCmd(cmd);
#endif
        if (name == "file")
            return fileCmd(cmd);
        if (name == "source")
            return sourceCmd(cmd);
        if (name == "get_registers" || name == "get_keepers" || name == "get_nodes" ||
            (name == "get_cells" && quartusNames(cmd)))
            return quartusQuery(cmd, name);
        if (name == "foreach_in_collection")
            return foreachInCollection(cmd);
        if (name == "get_collection_size" || name == "get_node_info" || name == "get_object_info" ||
            name == "query_collection" || name == "add_to_collection")
            return collectionCmd(cmd, name);
        if (name == "create_clock")
            return createClock(cmd);
        if (name == "create_generated_clock")
            return createGeneratedClock(cmd);
        if (name == "set_time_format")
            return setTimeFormat(cmd);
        if (name == "set_input_delay")
            return setInputDelay(cmd);
        if (name == "set_output_delay")
            return setPortDelay(cmd, name, out_.outputDelays);
        if (name == "read_xdc")
            return readXdcCmd(cmd);
        if (name == "current_instance")
            return currentInstanceCmd(cmd);
        if (name == "set_clock_groups") {
            if (!addClockGroups(cmd))
                out_.hasSkippedClockGroups = true;
            return {};
        }
        if (name == "get_ports" || name == "get_pins" || name == "get_nets" || name == "get_clocks")
            return getObjects(cmd, name);
        if (name == "all_clocks")
            return allClocks(cmd, name);
        if (name == "list" || name == "concat")
            return listComposeCmd(cmd, name);
#ifdef OPENCDC_HAS_TCL_REGEXP
        if (name == "join" || name == "string")
            return textCmd(cmd, name);
#endif
        if (name == "get_cells")
            return getCells(cmd);
        if (name == "expr")
            return exprCmd(cmd);
        if (name == "regexp")
            return regexpCmd(cmd);
        if (name == "if")
            return ifCmd(cmd);
        if (name == "foreach")
            return foreachCmd(cmd);
        if (name == "for" || name == "while")
            return loopCmd(cmd, name);
        if (name == "break" || name == "continue") {
            const auto args = substituteArguments(cmd);
            if (!args || !args->empty())
                scriptError(name + ": expected no arguments", cmd.line);
            throw TclCompletion{name == "break" ? TclCode::Break : TclCode::Continue, 0, {}, file_, cmd.line, {}};
        }
        if (name == "incr" || name == "llength" || name == "lindex" || name == "lappend")
            return listCmd(cmd, name);
        if (name == "puts" && catchingTcl_)
            return unavailable("CON-UNSUPPORTED-COMMAND", "Tcl puts completion is not modeled inside catch");
        if (name == "puts")
            return {}; // progress messages of vendor scripts
        if (name == "get_property")
            return getProperty(cmd);
        if (name == "get_clock_info")
            return getClockInfo(cmd);
        if (name == "all_inputs")
            return allPorts(cmd, name, ir::PortDir::In);
        if (name == "all_outputs")
            return allPorts(cmd, name, ir::PortDir::Out);
        if (name == "all_registers")
            return unavailable("CON-UNSUPPORTED-COMMAND", name + " is not supported; its result is unresolved");
        if (auto p = procs_.find(name); p != procs_.end()) {
            const Proc proc = p->second; // the body may redefine the procedure
            return callProc(cmd, name, proc);
        }
        if (isUnsupportedTclCommand(name))
            return unavailable("CON-UNSUPPORTED-COMMAND",
                               "Tcl command '" + name + "' is not supported; the command was skipped");
        if (name == "set_false_path" || name == "set_max_delay" || name == "set_min_delay") {
            if (clockException(cmd, name))
                return {};
        }
#if defined(__APPLE__)
        if (name == "set_multicycle_path" && !out_.quartus && upper(fromUtf8(file_).extension().string()) == ".XDC" &&
            reportMulticycle(cmd))
            return {};
#endif
        if (isTimingOrMiscCommand(name)) {
            ++ignored_[name];
            if (isUnmodeledClockConstraint(name))
                diag(kUnmodeledClockConstraintCode, Severity::Info,
                     "Review propagation effects of skipped " + name +
                         (curScope_.empty() ? std::string{} : " in instance '" + curScope_ + "'"),
                     cmd.line);
            if (catchingTcl_)
                return unavailable("CON-UNSUPPORTED-COMMAND", "Tcl completion of skipped command '" + name + "' is unresolved");
            return {};
        }
        return unavailable("CON-UNKNOWN-COMMAND", "unknown command '" + name + "' skipped");
    }

    std::string file_; ///< the file being run (diagnostics; base of relative `source` paths)
    IObjectResolver* resolver_; ///< the design seen from the current instance
    IObjectResolver* root_;     ///< the design seen from the top
    std::string fileScope_;     ///< the instance the running scoped file applies to ("" = top)
    std::string curScope_;      ///< the current instance ("" = top)
    std::map<std::pair<std::string, std::string>, std::unique_ptr<ScopedResolver>> scoped_;
    ConstraintSet& out_;
    DiagnosticSink& sink_;
    /// Tcl variable frames: the global frame and one per procedure call
    struct VariableNameHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view name) const noexcept { return std::hash<std::string_view>{}(name); }
    };
    using TclArray = std::unordered_map<std::string, Value, VariableNameHash, std::equal_to<>>;
    using StoredVariable = std::variant<std::monostate, Value, TclArray>;
    using Variables = std::unordered_map<std::string, StoredVariable, VariableNameHash, std::equal_to<>>;
    struct Frame {
        Variables vars;
        std::map<std::string, std::string, std::less<>> globals; ///< local name -> key in the global frame
        bool unresolvedBindings = false;
    };
    std::vector<Frame> frames_ = std::vector<Frame>(1);

    struct VariableBinding {
        Frame& frame;
        std::string key;
        std::optional<std::string> index;
    };

    static std::string_view unqualifiedRootName(std::string_view name) {
        if (!name.starts_with("::"))
            return name;
        const auto first = name.find_first_not_of(':');
        return first == std::string_view::npos ? std::string_view{} : name.substr(first);
    }

    static std::string_view variableBase(std::string_view name) {
        return name.ends_with(')') ? name.substr(0, name.find('(')) : name;
    }

    static bool isArrayElement(std::string_view name) {
        return variableBase(name).size() != name.size();
    }

    VariableBinding variableBinding(std::string_view name) {
        const auto base = variableBase(name);
        std::optional<std::string> index;
        if (base.size() != name.size())
            index.emplace(name.substr(base.size() + 1, name.size() - base.size() - 2));
        if (base.find("::") != std::string_view::npos)
            return {frames_.front(), std::string(unqualifiedRootName(base)), std::move(index)};
        auto& frame = frames_.back();
        if (const auto alias = frame.globals.find(base); alias != frame.globals.end())
            return {frames_.front(), alias->second, std::move(index)};
        return {frame, std::string(base), std::move(index)};
    }

    static StoredVariable* variableSlot(const VariableBinding& binding) {
        const auto found = binding.frame.vars.find(binding.key);
        return found == binding.frame.vars.end() ? nullptr : &found->second;
    }

    static TclArray* arrayValue(const VariableBinding& binding) {
        return std::get_if<TclArray>(variableSlot(binding));
    }

    static const Value* variableValue(const VariableBinding& binding) {
        if (!binding.index)
            return std::get_if<Value>(variableSlot(binding));
        if (const auto* array = arrayValue(binding)) {
            const auto element = array->find(*binding.index);
            if (element != array->end())
                return &element->second;
        }
        return nullptr;
    }

    static const char* variableTypeError(const VariableBinding& binding) {
        if (unresolvedVariableBinding(binding))
            return "variable state is unresolved after an unmodeled switch";
        if (binding.index)
            return std::get_if<Value>(variableSlot(binding)) ? "variable is not an array" : nullptr;
        return arrayValue(binding) ? "variable is an array" : nullptr;
    }

    bool runtimeVariable(const VariableBinding& binding) const {
        constexpr std::array<std::string_view, 13> runtimeVariables{
            "env", "argc", "argv", "argv0", "tcl_interactive", "tcl_library", "tcl_patchLevel", "tcl_pkgPath",
            "tcl_platform", "tcl_precision", "tcl_version", "errorCode", "errorInfo"};
        return &binding.frame == &frames_.front() &&
               std::ranges::find(runtimeVariables, binding.key) != runtimeVariables.end();
    }

    bool unmodeledVariableState(const VariableBinding& binding) const {
        return unresolvedVariableBinding(binding) || (!variableSlot(binding) &&
               (runtimeVariable(binding) || (binding.index && &binding.frame == &frames_.front())));
    }

    static bool unresolvedVariableBinding(const VariableBinding& binding) {
        return binding.frame.unresolvedBindings && !variableSlot(binding);
    }

    static bool eraseVariable(const VariableBinding& binding) {
        if (binding.index) {
            auto* array = arrayValue(binding);
            return array && array->erase(*binding.index) != 0;
        }
        auto* slot = variableSlot(binding);
        if (!slot || std::holds_alternative<std::monostate>(*slot))
            return false;
        // Record known absence so later queries can distinguish an unset array
        // from missing tool-provided state.
        slot->emplace<std::monostate>();
        return true;
    }

    Value unresolvedVariableState(std::string_view command, const std::string& name, std::uint32_t line) {
        if (unresolvedVariableBinding(variableBinding(name))) {
            diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
                 std::string(command) + ": Tcl variable '" + name + "' depends on an unresolved switch", line);
            return failedCommandValue();
        }
        diag("CON-TCL-DEFERRED-VALUE", Severity::Warning,
             std::string(command) + ": array or tool-provided variable '" + name + "' is not modeled", line);
        return failedCommandValue();
    }

    Value readVariableName(const std::string& name, std::uint32_t line) {
        const auto binding = variableBinding(name);
        if (unresolvedVariableBinding(binding))
            return unresolvedVariableState("Tcl read", name, line);
        if (const auto* error = variableTypeError(binding))
            return invalidVariableType(name, error, line);
        const auto* value = variableValue(binding);
        return value ? *value : missingVariable(name, line);
    }
    Value invalidVariableType(const std::string& name, const char* error, std::uint32_t line) {
        diag("CON-PARSE", Severity::Error, "Tcl variable '" + name + "': " + error, line);
        return failedCommandValue();
    }
    Value failedCommandValue() {
        ++commandValueFailures_;
        return deferredTclValue();
    }
    Value missingVariable(const std::string& name, std::uint32_t line) {
        if (catchingTcl_) {
            const auto binding = variableBinding(name);
            if (variableSlot(binding) || &binding.frame != &frames_.front()) {
                const auto reason = arrayValue(binding) ? "no such element in array" : "no such variable";
                scriptError("can't read \"" + name + "\": " + reason, line);
            }
            return unresolvedVariableState("Tcl read inside catch", name, line);
        }
        diag("CON-PARSE", Severity::Error, "undefined variable '$" + name + "'", line);
        return failedCommandValue();
    }
    Value* variableForWrite(const std::string& name, std::uint32_t line) {
        auto binding = variableBinding(name);
        if (const auto* error = variableTypeError(binding)) {
            invalidVariableType(name, error, line);
            return nullptr;
        }
        return &varRef(std::move(binding));
    }
    static Value& varRef(VariableBinding binding) {
        auto& slot = binding.frame.vars[std::move(binding.key)];
        if (binding.index) {
            auto* array = std::get_if<TclArray>(&slot);
            if (!array)
                array = &slot.emplace<TclArray>();
            return (*array)[std::move(*binding.index)];
        }
        auto* scalar = std::get_if<Value>(&slot);
        return scalar ? *scalar : slot.emplace<Value>();
    }
    std::map<std::string, int> ignored_;
    std::size_t unmatchedCount_ = 0;
    std::size_t commandValueFailures_ = 0;
    bool substitutingCommand_ = false;
    bool catchingTcl_ = false;
    std::unordered_map<std::string, Proc> procs_;
    static constexpr std::size_t kMaxIncludeDepth = 16;
    std::vector<std::filesystem::path> activeConstraintFiles_;
    mutable std::optional<TclClockBindings> clockBindings_;
    SdcOptions options_;
    mutable std::unordered_map<std::string, bool> clockControlChecks_;
    double clockTimeUnitNs_ = 1.0;
    bool quiet_ = false; ///< evaluating a command given -quiet
    std::unordered_map<std::string, std::regex> regexCache_; ///< -regexp filters
};

struct PcieClockConfig {
    SourceLocation loc;
    std::optional<double> frequency;
};

using PcieClockConfigs = std::map<std::string, PcieClockConfig>;

bool literalIpWord(const Word& word) {
    return !word.expand && (word.kind == Word::Kind::Braced || word.raw.find_first_of("$[]\\") == std::string::npos);
}

bool literalIpModule(std::string_view name) {
    return !name.empty() && (std::isalpha(static_cast<unsigned char>(name.front())) || name.front() == '_') &&
           std::ranges::all_of(name, [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}

std::optional<Command> literalIpSubcommand(const Word& word, std::string_view name) {
    if (word.expand || word.kind != Word::Kind::Bare || !word.raw.starts_with('[') || !word.raw.ends_with(']'))
        return std::nullopt;
    Tokenizer tokenizer(std::string_view(word.raw).substr(1, word.raw.size() - 2), word.line);
    Command command, extra;
    std::string error;
    if (!tokenizer.next(command, error) || !error.empty() || command.words.empty() ||
        command.words.front().raw != name || !std::ranges::all_of(command.words, literalIpWord) ||
        tokenizer.next(extra, error))
        return std::nullopt;
    return command;
}

std::string readPcieClockDeclaration(const Command& cmd, const std::string& file, PcieClockConfigs& configs) {
    const auto& words = cmd.words;
    if (std::ranges::any_of(words, &Word::expand))
        return "PCIe IP declarations require literal arguments without Tcl expansion";
    if (words[0].raw == "create_ip") {
        static const std::set<std::string, std::less<>> allowed{
            "-name", "-vendor", "-library", "-module_name", "-version", "-dir"};
        std::map<std::string, std::string> opts;
        if (words.size() % 2 == 0)
            return "create_ip requires literal option/value pairs";
        for (std::size_t i = 1; i + 1 < words.size(); i += 2)
            if (!allowed.contains(words[i].raw) || !literalIpWord(words[i + 1]) ||
                !opts.emplace(words[i].raw, words[i + 1].raw).second)
                return "create_ip has an unsupported or repeated option";
        if (opts["-name"] != "pcie4_uscale_plus" || opts["-vendor"] != "xilinx.com" || opts["-library"] != "ip" ||
            !literalIpModule(opts["-module_name"]))
            return "expected a named xilinx.com:ip:pcie4_uscale_plus configuration";
        if (!configs.emplace(opts["-module_name"], PcieClockConfig{{file, cmd.line, 0}, {}}).second)
            return "the PCIe IP module has more than one configuration: " + opts["-module_name"];
        return {};
    }
    if (words[0].raw != "set_property" || words.size() != 4)
        return "expected create_ip or a literal set_property command";
    const auto target = literalIpSubcommand(words.back(), "get_ips");
    if (!target || target->words.size() != 2 || !literalIpModule(target->words[1].raw))
        return "set_property must target one exact get_ips module name";
    const auto config = configs.find(target->words[1].raw);
    if (config == configs.end())
        return "set_property targets a module without a preceding create_ip declaration";
    const auto readProperty = [&](const Word& name, const Word& value) -> std::string {
        if (!literalIpWord(name) || !literalIpWord(value) || !upper(name.raw).starts_with("CONFIG."))
            return "expected a literal CONFIG property name and value";
        if (upper(name.raw) != "CONFIG.AXISTEN_FREQ")
            return {};
        const auto frequency = toNumber(value.raw);
        if (!frequency || (*frequency != 62.5 && *frequency != 125.0 && *frequency != 250.0))
            return "CONFIG.axisten_freq must be 62.5, 125, or 250 MHz";
        if (config->second.frequency && config->second.frequency != frequency)
            return "conflicting CONFIG.axisten_freq values for '" + config->first + "'";
        config->second.frequency = frequency;
        config->second.loc = {file, value.line, 0};
        return {};
    };
    if (words[1].raw != "-dict")
        return readProperty(words[1], words[2]);
    const auto properties = literalIpSubcommand(words[2], "list");
    if (!properties || properties->words.size() % 2 == 0)
        return "set_property -dict requires a literal list of property/value pairs";
    for (std::size_t i = 1; i + 1 < properties->words.size(); i += 2)
        if (auto problem = readProperty(properties->words[i], properties->words[i + 1]); !problem.empty())
            return problem;
    return {};
}

bool readPcieClockFile(const std::filesystem::path& path, PcieClockConfigs& configs, DiagnosticSink& sink,
                       const CancellationToken& cancel) {
    const auto file = toUtf8(path);
    const auto input = readSourceText(path);
    if (!input) {
        sink.report({"CON-PCIE-IP-CONFIG", Severity::Error, "cannot read the Vivado PCIe configuration", {file, 0, 0}, {}});
        return false;
    }
    PcieClockConfigs local;
    Tokenizer tokenizer(input->utf8, 1);
    Command cmd;
    std::string problem;
    while (tokenizer.next(cmd, problem)) {
        cancel.checkpoint();
        if (problem.empty() && !cmd.words.empty())
            problem = readPcieClockDeclaration(cmd, file, local);
        if (!problem.empty()) {
            sink.report({"CON-PCIE-IP-CONFIG", Severity::Error, std::move(problem), {file, cmd.line, 0}, {}});
            return false;
        }
    }
    if (local.empty()) {
        sink.report({"CON-PCIE-IP-CONFIG", Severity::Error, "no PCIe IP declaration found", {file, 1, 0}, {}});
        return false;
    }
    for (const auto& [module, config] : local) {
        if (!config.frequency) {
            sink.report({"CON-PCIE-IP-CONFIG", Severity::Error, "missing CONFIG.axisten_freq for '" + module + "'",
                         config.loc, {}});
            return false;
        }
        if (configs.contains(module)) {
            sink.report({"CON-PCIE-IP-CONFIG", Severity::Error, "multiple configuration files declare '" + module + "'",
                         config.loc, {"also declared at " + toString(configs.at(module).loc)}});
            return false;
        }
    }
    configs.merge(local);
    return true;
}

} // namespace

bool readVivadoIpClockConfigs(const std::vector<std::filesystem::path>& files, const graph::DesignView& view,
                               ConstraintSet& out, DiagnosticSink& sink, const CancellationToken& cancel) {
    PcieClockConfigs configs;
    bool parsed = true;
    for (const auto& file : files) {
        cancel.checkpoint();
        if (!readPcieClockFile(file, configs, sink, cancel))
            parsed = false;
    }
    if (!parsed)
        return false;

    std::set<std::string> found;
    std::unordered_set<graph::BitRef, graph::BitRefHash> connected;
    std::vector<std::pair<graph::BitRef, Diagnostic>> confirmed;
    const auto& instances = view.design().instances;
    for (std::size_t i = 0; i < instances.size(); ++i) {
        cancel.checkpoint();
        const ir::InstanceId instance{static_cast<std::uint32_t>(i)};
        const auto& children = view.bodyOf(instance).children;
        for (std::size_t j = 0; j < children.size(); ++j) {
            const auto& child = children[j];
            if (child.body.valid())
                continue;
            const auto config = configs.find(child.opaqueDefinition);
            if (config == configs.end())
                continue;
            found.insert(config->first);
            const auto port = std::ranges::find(child.ports, "user_clk", &ir::PortBinding::port);
            const auto pin = instances[i].hierPath + "." + child.name + ".user_clk";
            if (port != child.ports.end() && port->dir != ir::PortDir::In && port->actual.width() == 1) {
                if (const auto bit = view.bitOf(instance, port->actual, 0)) {
                    if (!connected.insert(*bit).second) {
                        out.configuredIpClocks.erase(*bit);
                        sink.report({"CON-PCIE-IP-CLOCK-TARGET", Severity::Warning,
                                     "multiple configured PCIe outputs connect to '" + view.name(*bit) + "'",
                                     child.loc, {"PCIe configuration at " + toString(config->second.loc)}});
                        continue;
                    }
                    const auto driver = view.driver(*bit);
                    if (driver.kind == graph::DriverKind::UnresolvedInstance && !driver.ambiguousBlackBox &&
                        driver.bit == *bit && driver.index == j) {
                        const double period = 1000.0 / *config->second.frequency;
                        out.configuredIpClocks.emplace(*bit, ConfiguredIpClock{period, config->second.loc});
                        confirmed.emplace_back(*bit, Diagnostic{
                            "CON-PCIE-IP-CLOCK", Severity::Warning,
                            "configured PCIe clock period for '" + pin + "' is " + std::to_string(period) +
                                " ns. The IP's internal crossings require separate verification.",
                            config->second.loc, {"opaque IP instance at " + toString(child.loc)}});
                        continue;
                    }
                }
            }
            sink.report({"CON-PCIE-IP-CLOCK-TARGET", Severity::Warning,
                         "PCIe clock configuration requires '" + pin + "' to be a connected scalar output driven by this opaque instance",
                         child.loc, {"PCIe configuration at " + toString(config->second.loc)}});
        }
    }
    for (auto& [bit, diagnostic] : confirmed)
        if (out.configuredIpClocks.contains(bit))
            sink.report(std::move(diagnostic));
    for (const auto& [module, config] : configs)
        if (!found.contains(module))
            sink.report({"CON-PCIE-IP-CLOCK-TARGET", Severity::Warning, "no opaque instance matches PCIe module '" + module + "'",
                         config.loc, {}});
    out.files.insert(out.files.end(), files.begin(), files.end());
    return true;
}

struct SdcReader::Impl {
    Interp interp;
    ConstraintSet& out;
    DiagnosticSink& sink;
    Impl(IObjectResolver& resolver, ConstraintSet& o, DiagnosticSink& s, SdcOptions options)
        : interp(resolver, o, s, std::move(options)), out(o), sink(s) {}
};

SdcReader::SdcReader(IObjectResolver& resolver, ConstraintSet& out, DiagnosticSink& sink, SdcOptions options)
    : impl_(std::make_unique<Impl>(resolver, out, sink, std::move(options))) {}

SdcReader::~SdcReader() = default;

void SdcReader::parse(std::string_view text, const std::string& fileName) { impl_->interp.runFile(text, fileName); }

bool SdcReader::readFile(const std::filesystem::path& file, const std::string& scopeRef) {
    if (scopeRef.empty())
        return readFile(file);
    auto text = readSourceText(file);
    if (!text) {
        impl_->sink.report({"CON-OPEN", Severity::Error, "cannot open constraint file", {toUtf8(file), 0, 0}, {}});
        return false;
    }
    impl_->out.files.push_back(file);
    impl_->interp.runScoped(text->utf8, toUtf8(file), scopeRef);
    return true;
}

bool SdcReader::readFile(const std::filesystem::path& file) {
    auto text = readSourceText(file);
    if (!text) {
        impl_->sink.report({"CON-OPEN", Severity::Error, "cannot open constraint file", {toUtf8(file), 0, 0}, {}});
        return false;
    }
    impl_->out.files.push_back(file);
    if (text->transcoded())
        impl_->sink.report({"CON-ENCODING", Severity::Info,
                            "file is not UTF-8: read as " + text->encoding + " (and converted to UTF-8)",
                            {toUtf8(file), 0, 0}, {}});
    if (isLpfFile(toUtf8(file.filename()))) { // Lattice preferences: their timing preferences as SDC
        impl_->interp.runFile(lpfToSdc(text->utf8, toUtf8(file), impl_->sink), toUtf8(file), true);
        return true;
    }
    if (isPcfFile(toUtf8(file.filename()))) { // nextpnr iCE40 constraints: set_frequency
        impl_->interp.addNextpnrClocks(pcfClocks(text->utf8, toUtf8(file), impl_->sink), toUtf8(file));
        return true;
    }
    if (isNextpnrScript(toUtf8(file.filename()))) { // nextpnr --pre-pack script: ctx.addClock
        impl_->interp.addNextpnrClocks(nextpnrScriptClocks(text->utf8, toUtf8(file), impl_->sink), toUtf8(file));
        return true;
    }
    parse(text->utf8, toUtf8(file));
    return true;
}

void parseSdc(std::string_view text, const std::string& fileName, IObjectResolver& resolver, ConstraintSet& out,
              DiagnosticSink& sink) {
    SdcReader(resolver, out, sink).parse(text, fileName);
}

bool readSdcFile(const std::filesystem::path& file, IObjectResolver& resolver, ConstraintSet& out,
                 DiagnosticSink& sink) {
    return SdcReader(resolver, out, sink).readFile(file);
}

PortFalsePathCoverage portFalsePathCoverage(const ConstraintSet& constraints, const CancellationToken& cancel) {
    PortFalsePathCoverage coverage;
    for (const auto& exception : constraints.pathExceptions) {
        cancel.checkpoint();
        if (exception.command != "set_false_path" || !exception.through.empty() ||
            exception.scope.fromEdge || exception.scope.toEdge)
            continue;
        if (!exception.hasTo()) {
            for (const auto& bit : exception.from) {
                cancel.checkpoint();
                coverage.input[bit] |= exception.scope.checks;
            }
        }
        if (!exception.hasFrom()) {
            for (const auto& endpoint : exception.to) {
                cancel.checkpoint();
                if (endpoint.role == EndpointRole::Port)
                    coverage.output[endpoint.bit] |= exception.scope.checks;
            }
        }
    }
    return coverage;
}

void reportUnreferencedPortDelays(const ConstraintSet& constraints, const graph::DesignView& view,
                                 DiagnosticSink& sink, const CancellationToken& cancel) {
    if (constraints.unreferencedPortDelays.empty())
        return;
    const auto falsePaths = portFalsePathCoverage(constraints, cancel);
    for (const auto& delay : constraints.unreferencedPortDelays) {
        const bool input = delay.direction == ir::PortDir::In;
        const auto& coverage = input ? falsePaths.input : falsePaths.output;
        // Quartus reuses a lone minimum or maximum for both timing checks.
        const unsigned required = constraints.quartus ? FalsePathScope::Both
                                                       : InputDelay::checksForSlots(delay.slots);
        std::unordered_set<BitRef, graph::BitRefHash> uncovered;
        std::optional<BitRef> first;
        for (const auto& bit : delay.bits) {
            cancel.checkpoint();
            const auto it = coverage.find(bit);
            if (it != coverage.end() && (it->second & required) == required)
                continue;
            if (!first)
                first = bit;
            uncovered.insert(bit);
        }
        if (!first)
            continue;
        const std::string command = input ? "set_input_delay" : "set_output_delay";
        sink.report({"CON-PORT-DELAY-NO-REFERENCE", delay.quiet ? Severity::Info : Severity::Warning,
                     command + ": " + std::to_string(uncovered.size()) +
                         " target bit(s) lack a clock reference or a complete endpoint false path (e.g. '" +
                         view.name(*first) + "'). The delay was not applied.",
                     delay.loc, {}});
    }
}

} // namespace opencdc::constraints
