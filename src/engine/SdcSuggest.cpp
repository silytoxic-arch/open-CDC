#include "engine/SdcSuggest.h"

#include "engine/ClockNaming.h"

#include "clock/ClockModel.h"
#include "constraints/Lpf.h"
#include "constraints/Nextpnr.h"
#include "constraints/Sdc.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <span>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace opencdc::engine {

namespace {

using clock::ClockId;
using clock::ClockKind;
using clock::ClockRelation;

std::string fmtNs(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    return buf;
}

std::string fmtNum(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return buf;
}

std::string clockTimeArgument(double time, bool explicitNs) {
    // Preserve the precision needed to reproduce generated edges.
    std::array<char, 64> buffer;
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), time);
    std::string text(buffer.data(), result.ptr);
    if (explicitNs)
        text += "ns";
    return text;
}

constexpr double placeholderPeriodNs = 10.0; // Numeric value of the emitted TODO period.

std::string clockPeriodArgument(std::optional<double> period, bool explicitNs) {
    if (!period)
        return explicitNs ? "10.000ns" : "10.000";
    return clockTimeArgument(*period, explicitNs);
}

using naming::relative;
using naming::tclName;

struct ProposedClockName {
    const clock::Clock& current;
    std::string_view name;
    std::uint64_t declarationId;

    bool changesPatterns(const std::vector<std::string>& names) const {
        if (name == current.name && current.aliases.empty())
            return false;
        const bool before = std::ranges::any_of(names, [&](const auto& pattern) {
            return clock::clockMatches(pattern, current);
        });
        const bool after = std::ranges::any_of(names, [&](const auto& pattern) {
            return constraints::globMatch(pattern, name);
        });
        return before != after;
    }

    bool changesName(std::string_view selector, bool exact = false,
                     std::optional<std::uint64_t> limit = std::nullopt) const {
        // Match the analyzer's priority: exact name, exact alias, then glob.
        enum class Match { None, Glob, Alias, Exact };
        const auto rank = [&](std::string_view spelling, std::span<const std::string> aliases, std::uint64_t id) {
            if (selector.empty() || (limit && id > *limit))
                return Match::None;
            if (selector == spelling)
                return Match::Exact;
            if (exact)
                return Match::None;
            if (std::ranges::find(aliases, selector) != aliases.end())
                return Match::Alias;
            if (selector.find_first_of("*?") == std::string_view::npos)
                return Match::None;
            const auto matches = [&](std::string_view text) { return constraints::globMatch(selector, text); };
            return matches(spelling) || std::ranges::any_of(aliases, matches) ? Match::Glob : Match::None;
        };
        return rank(current.name, current.aliases, current.declarationId) != rank(name, {}, declarationId);
    }

    bool changesOperand(const constraints::Object& operand) const {
        const auto changesSnapshot = [&](std::string_view spelling, graph::BitRef source, std::uint64_t id) {
            return source.valid() && source == current.source && spelling == current.name && id == current.declarationId;
        };
        if (changesSnapshot(operand.name, operand.clockSource, operand.clockDeclarationId) ||
            (operand.clockMembers && std::ranges::any_of(*operand.clockMembers, [&](const auto& member) {
                return changesSnapshot(member.name, member.source, member.declarationId);
            })))
            return true;
        if (operand.hasPhysicalClockSnapshot())
            return false;
        if (operand.clockQuery)
            return changesQuery(*operand.clockQuery);
        if (!operand.bits.empty() || operand.clockSource.valid() || operand.clockDeclarationId != 0)
            return false;
        // An appended declaration can be too new for a previously read
        // get_clocks, even when the clock keeps exactly the same name.
        return changesName(operand.name, operand.exactClockName, operand.clockDeclarationLimit);
    }

    bool changesQuery(const constraints::ClockQuery& query) const {
        if (query.nameMatches) {
            const auto matches = [&](std::string_view spelling) { return query.nameMatches(spelling, current.declarationId); };
            const bool before = matches(current.name) || std::ranges::any_of(current.aliases, matches);
            if (before != query.nameMatches(name, declarationId))
                return true;
        }
        return std::ranges::any_of(query.candidates, [&](const auto& operand) {
            return changesOperand(operand);
        });
    }

    bool changesQueries(const std::vector<constraints::ClockQueryRef>& queries) const {
        return std::ranges::any_of(queries, [&](const auto& query) { return changesQuery(*query); });
    }
};

std::string_view changedClockSelection(const constraints::ConstraintSet& cons, const ProposedClockName& proposed) {
    if (std::ranges::any_of(cons.clocks, [&](const auto& clock) {
            return std::ranges::any_of(clock.masterClocks, [&](const auto& operand) {
                return proposed.changesOperand(operand);
            });
        }))
        return "an existing generated clock master selection";
    for (const auto& declaration : cons.groups) {
        if (std::ranges::any_of(declaration.groups, [&](const auto& patterns) { return proposed.changesPatterns(patterns); }) ||
            std::ranges::any_of(declaration.memberQueries, [&](const auto& queries) { return proposed.changesQueries(queries); }))
            return "existing clock group membership";
    }
    const auto delayChanges = [&](const constraints::InputDelay& delay) {
        return delay.clockQuery ? proposed.changesQuery(*delay.clockQuery)
                                : delay.clockBits.empty() && proposed.changesName(delay.clock);
    };
    if (std::ranges::any_of(cons.inputDelays, delayChanges) || std::ranges::any_of(cons.outputDelays, delayChanges))
        return "an existing I/O delay clock reference";
    const auto exceptionChanges = [&](const auto& from, const auto& to, const auto& fromQueries, const auto& toQueries) {
        return proposed.changesPatterns(from) || proposed.changesPatterns(to) ||
               proposed.changesQueries(fromQueries) || proposed.changesQueries(toQueries);
    };
    if (std::ranges::any_of(cons.clockExceptions, [&](const auto& e) {
            return exceptionChanges(e.from, e.to, e.fromQueries, e.toQueries);
        }) || std::ranges::any_of(cons.pathExceptions, [&](const auto& e) {
            return exceptionChanges(e.fromClocks, e.toClocks, e.fromClockQueries, e.toClockQueries);
        }) || std::ranges::any_of(cons.multicyclePaths, [&](const auto& e) {
            return std::ranges::any_of(e.selectors, [&](const auto& s) { return proposed.changesQueries(s.clockQueries); });
        }))
        return "an existing timing exception clock selection";
    const auto endpointChanges = [&](const constraints::DeclaredDelayLimit& limit) {
        return std::ranges::any_of(limit.clockEndpoints, [&](const auto& operand) {
            return proposed.changesOperand(operand);
        });
    };
    if (std::ranges::any_of(cons.clockInclusiveMaxDelays, endpointChanges) ||
        std::ranges::any_of(cons.boundaryMaxDelays, endpointChanges) ||
        std::ranges::any_of(cons.minDelays, endpointChanges))
        return "an existing min/max delay clock selection";

    const auto expressionChanges = [&](const constraints::DeferredTimingValueRef& expression) {
        return expression && std::ranges::any_of(expression->periodOperands, [&](const auto& operands) {
            return std::ranges::any_of(*operands, [&](const auto& operand) { return proposed.changesOperand(operand); });
        });
    };
    const auto valueChanges = [&](const constraints::DelayLimit& limit) {
        const auto* expression = std::get_if<constraints::DeferredTimingValueRef>(&limit.value);
        return expression && expressionChanges(*expression);
    };
    const auto declaredValueChanges = [&](const constraints::DeclaredDelayLimit& limit) {
        return valueChanges(limit.limit);
    };
    const auto exceptionValueChanges = [&](const auto& exception) {
        return exception.maxDelay && valueChanges(*exception.maxDelay);
    };
    const auto ioValueChanges = [&](const constraints::InputDelay& delay) {
        return delay.deferredValue && expressionChanges(*delay.deferredValue);
    };
    if (std::ranges::any_of(cons.clockExceptions, exceptionValueChanges) ||
        std::ranges::any_of(cons.pathExceptions, exceptionValueChanges) ||
        std::ranges::any_of(cons.clockInclusiveMaxDelays, declaredValueChanges) ||
        std::ranges::any_of(cons.boundaryMaxDelays, declaredValueChanges) ||
        std::ranges::any_of(cons.minDelays, declaredValueChanges) ||
        std::ranges::any_of(cons.inputDelays, ioValueChanges) || std::ranges::any_of(cons.outputDelays, ioValueChanges))
        return "an existing timing expression clock selection";
    return {};
}

struct DividerStartupTiming {
    constraints::GeneratedClockTiming timing;
    bool startsHigh;
};

struct DividerSuggestion {
    int factor;
    std::string_view basis;
    std::optional<constraints::ClockEdgeSelection> edges;
    bool useMasterSource = false;
    std::optional<DividerStartupTiming> startup = std::nullopt;
};

struct DividerMasterTiming {
    std::optional<double> period;
    std::span<const double> waveform;
    bool defaultWaveform = false;
    bool startsHigh = false;
};

bool isFabricDivider(const clock::Clock& c) {
    return c.kind == ClockKind::Divider && c.name == c.sourceName;
}

struct ProposedTclClockProperties {
    std::string_view name;
    bool generated;
    std::optional<double> period;
    std::span<const double> waveform;
    std::optional<std::string_view> master;

    std::optional<constraints::TclClockReadValue> value(constraints::TclClockReadProperty property) const {
        using Property = constraints::TclClockReadProperty;
        switch (property) {
            case Property::Name: return std::string(name);
            case Property::Type: return std::string(constraints::tclClockType(generated, false));
            case Property::IsVirtual: return std::string("0");
            case Property::IsGenerated:
            case Property::IsUserGenerated: return std::string(generated ? "1" : "0");
            case Property::MasterClock: return master ? std::optional<constraints::TclClockReadValue>(std::string(*master))
                                                      : std::nullopt;
            case Property::Period:
            case Property::Waveform:
            case Property::DutyCycle:
                return period ? constraints::tclClockTimingValue(property, *period, waveform, !generated) : std::nullopt;
        }
        return std::nullopt;
    }
};

std::optional<constraints::TclClockReadProperty> changedTclClockRead(const constraints::ConstraintSet& cons,
        const clock::ClockModel& model, ClockId id, const ProposedTclClockProperties& proposed) {
    const auto& current = model.clock(id);
    for (const auto& entry : cons.tclClockReads) {
        const auto& read = entry.first;
        if (read.inferred && read.source == current.source && read.name == current.name) {
            const auto value = proposed.value(read.property);
            if (!value || !constraints::tclClockReadValuesMatch(read.value, *value))
                return read.property;
        }
        if (read.property == constraints::TclClockReadProperty::MasterClock && proposed.name != current.name) {
            const auto subject = model.find(read.name);
            if (subject && model.clock(*subject).name == read.name && model.clock(*subject).source == read.source &&
                model.clock(*subject).master == id)
                return read.property;
        }
    }
    return std::nullopt;
}

bool dependsOnClockSuggestions(const clock::Clock& c) {
    return c.kind == ClockKind::Primary || c.kind == ClockKind::BlackBox || c.kind == ClockKind::Divider;
}

std::vector<std::size_t> clockSuggestionOrder(const clock::ClockModel& model) {
    std::vector<std::size_t> order;
    order.reserve(model.clocks.size());
    std::vector<bool> visited(model.clocks.size());
    std::vector<std::size_t> chain;
    for (std::size_t i = 0; i < model.clocks.size(); ++i) {
        auto current = i;
        while (!visited[current]) {
            visited[current] = true;
            chain.push_back(current);
            const auto& c = model.clocks[current];
            if (c.kind != ClockKind::Divider || !c.master.valid())
                break;
            const auto& master = model.clock(c.master);
            if (!dependsOnClockSuggestions(master))
                break;
            current = c.master.index();
        }
        // Inference can discover a divider before another clock that the export must declare first.
        order.insert(order.end(), chain.rbegin(), chain.rend());
        chain.clear();
    }
    return order;
}

std::optional<std::uint32_t> dividerInitialState(const graph::DesignView& view, ir::InstanceId inst,
                                                  const ir::SigSpec& q, std::uint32_t start, std::uint32_t width) {
    std::uint32_t state = 0;
    for (std::uint32_t i = 0; i < width; ++i) {
        const auto bit = view.bitOf(inst, q, start + i);
        if (!bit)
            return std::nullopt;
        const auto& init = view.bodyOf(inst).net(bit->net).init;
        if (!init || bit->bit >= init->width())
            return std::nullopt;
        const auto value = (*init)[bit->bit];
        if (value != ir::Logic::L0 && value != ir::Logic::L1)
            return std::nullopt;
        if (value == ir::Logic::L1)
            state |= std::uint32_t{1} << i;
    }
    return state;
}

std::optional<std::uint32_t> counterTerminal(const graph::DesignView& view, ir::InstanceId inst,
                                             const ir::SigSpec& state, const ir::SigSpec& select, bool activeHigh) {
    const auto bit = view.bitOf(inst, select, 0);
    if (!bit || select.width() != 1)
        return std::nullopt;
    const auto drive = view.driver(*bit);
    if (drive.kind != graph::DriverKind::Cell || drive.bit.inst != inst)
        return std::nullopt;
    const auto& cell = view.bodyOf(inst).cells.at(drive.index);
    if (cell.kind != (activeHigh ? ir::CellKind::Eq : ir::CellKind::Ne))
        return std::nullopt;
    for (std::size_t i = 0; i < 2; ++i) {
        const auto& operand = cell.inputs[i];
        const auto value = cell.inputs[1 - i].asConst();
        if (!value || operand.width() < state.width() || operand.width() != value->width())
            continue;
        const auto terminal = value->toUint();
        // A wider signed equality only matches nonnegative values that fit
        // the unextended counter in this unsigned state range.
        const auto signedExtension = cell.isSigned && operand.width() > state.width();
        const auto limit = std::uint32_t{1} << (state.width() - (signedExtension ? 1 : 0));
        if (terminal && *terminal < limit && operand == state.resized(operand.width(), cell.isSigned))
            return static_cast<std::uint32_t>(*terminal);
    }
    return std::nullopt;
}

struct CounterPulse {
    std::uint32_t period;
    std::uint32_t highCaptures;
    std::uint32_t capturesToRise;
    bool startsHigh;
};

std::optional<CounterPulse> reloadingCounterPulse(std::uint32_t low, std::uint32_t high, bool up,
                                                 std::uint32_t initial, std::uint32_t bit) {
    if (initial < low || initial > high)
        return std::nullopt;
    const auto highBit = std::uint32_t{1} << bit;
    const auto binaryPeriod = 2 * highBit;
    const auto cycle = high - low + 1;
    const bool startsHigh = (initial & highBit) != 0;
    if (cycle % binaryPeriod == 0) {
        const auto distance = up ? (binaryPeriod + highBit - initial % binaryPeriod) % binaryPeriod
                                 : (initial + 1) % binaryPeriod;
        return CounterPulse{binaryPeriod, highBit, distance == 0 ? binaryPeriod : distance, startsHigh};
    }

    // In increasing state order, an edge either occurs within the range at
    // its usual binary residue, or at the jump from high back to low.
    const auto singleEdge = [&](std::uint32_t residue, bool atReload) -> std::optional<std::uint32_t> {
        const auto first = low + 1 + (residue + binaryPeriod - (low + 1) % binaryPeriod) % binaryPeriod;
        if (first > high)
            return atReload ? std::optional(low) : std::nullopt;
        if (atReload || first + binaryPeriod <= high)
            return std::nullopt;
        return first;
    };
    const bool lowStateHigh = (low & highBit) != 0;
    const bool highStateHigh = (high & highBit) != 0;
    const auto rise = singleEdge(highBit, lowStateHigh && !highStateHigh);
    const auto fall = singleEdge(0, !lowStateHigh && highStateHigh);
    if (!rise || !fall)
        return std::nullopt;
    const auto highCaptures = (cycle + *fall - *rise) % cycle;
    // Reversing the sequence preserves the time high. The former fall
    // becomes a rise into its predecessor in increasing order.
    const auto riseDown = *fall == low ? high : *fall - 1;
    const auto distance = up ? (cycle + *rise - initial) % cycle : (cycle + initial - riseDown) % cycle;
    return CounterPulse{cycle, highCaptures, distance == 0 ? cycle : distance, startsHigh};
}

std::optional<DividerSuggestion> suggestDivider(const graph::DesignView& view, const clock::ClockModel& clocks,
                                                const clock::Clock& divider, DividerMasterTiming master) {
    if (!divider.master.valid() || !divider.masterTimingKnown())
        return std::nullopt;
    const auto drive = view.driver(divider.source);
    if (drive.kind != graph::DriverKind::Register)
        return std::nullopt;
    const auto& reg = view.bodyOf(drive.bit.inst).registers.at(drive.index);
    const auto& timing = clocks.registers.at(view.globalRegister(drive.bit.inst, drive.index));
    if (timing.status != clock::ClockStatus::Resolved || timing.gated || timing.muxed || timing.clocks.size() != 1 ||
        timing.clocks.front().clock != divider.master)
        return std::nullopt;
    const bool rising = timing.clocks.front().edge == ir::Edge::Pos;
    const bool invertedSource = timing.clocks.front().edge != reg.clock.edge;
    const bool ratioOnly = rising && !invertedSource;
    if (const auto ratio = divider.modeledDividerRatio) {
        if (ratioOnly && *ratio >= 1 && *ratio <= std::numeric_limits<int>::max() && *ratio == std::floor(*ratio))
            return DividerSuggestion{static_cast<int>(*ratio), "period ratio from the clock model", std::nullopt};
        return std::nullopt;
    }
    if (divider.periodNs || reg.enable || !reg.asyncResets.empty())
        return std::nullopt;
    std::uint32_t bit = 0;
    for (; bit < reg.q.width(); ++bit)
        if (view.bitOf(drive.bit.inst, reg.q, bit) == drive.bit)
            break;
    if (bit == reg.q.width())
        return std::nullopt;
    const ir::SigSpec* data = &reg.d;
    const auto next = view.bitOf(drive.bit.inst, *data, bit);
    if (!next)
        return std::nullopt;
    auto update = view.driver(*next);
    const ir::SigSpec* select = nullptr;
    std::optional<std::uint32_t> reload;
    bool activeHigh = true;
    const auto wordWidth = reg.q.width();
    const auto constantWord = [&](const ir::SigSpec& value) -> std::optional<std::uint32_t> {
        if (wordWidth >= std::numeric_limits<int>::digits || value.width() < wordWidth)
            return std::nullopt;
        const auto bits = value.extract(0, wordWidth).asConst();
        const auto number = bits ? bits->toUint() : std::nullopt;
        return number ? std::optional(static_cast<std::uint32_t>(*number)) : std::nullopt;
    };
    if (reg.syncReset) {
        select = &reg.syncReset->effectiveSignal();
        activeHigh = reg.syncReset->effectiveActiveHigh();
        reload = constantWord(reg.syncReset->value);
    }
    else if (update.kind == graph::DriverKind::Cell && update.bit.inst == drive.bit.inst) {
        const auto& mux = view.bodyOf(update.bit.inst).cells.at(update.index);
        if (mux.kind == ir::CellKind::Mux && mux.width >= wordWidth &&
            reg.d == ir::SigSpec::net(mux.output, wordWidth)) {
            reload = constantWord(mux.inputs[1]);
            activeHigh = reload.has_value();
            if (!activeHigh)
                reload = constantWord(mux.inputs[0]);
            select = &mux.inputs[2];
            data = &mux.inputs[activeHigh ? 0 : 1];
            const auto input = view.bitOf(drive.bit.inst, *data, bit);
            if (!input)
                return std::nullopt;
            update = view.driver(*input);
        }
    }
    const auto periodic = [&](int factor, std::uint32_t highCaptures, std::string_view basis,
                              std::optional<std::uint32_t> capturesToRise,
                              bool startsHigh) -> std::optional<DividerSuggestion> {
        DividerSuggestion suggestion{factor, basis, std::nullopt, invertedSource};
        if (capturesToRise && master.period && (master.defaultWaveform || master.waveform.size() == 2)) {
            const auto first = (std::uint64_t{*capturesToRise} - 1) * 2 + (rising ? 1 : 2);
            const auto last = first + 2 * static_cast<std::uint64_t>(factor);
            if (last <= std::numeric_limits<int>::max()) {
                constraints::ClockDef generated;
                if (select || invertedSource || first != 1 || factor != 2) {
                    generated.edgeSelection = constraints::ClockEdgeSelection{{
                        static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(first + 2 * std::uint64_t{highCaptures}),
                        static_cast<std::uint32_t>(last)}, {}};
                    // Edge 2 is the fall after the first rise. An initialized high
                    // register divider falls one cycle earlier as well.
                    if (!rising && master.startsHigh)
                        generated.edgeSelection->shiftsNs.fill(-*master.period);
                }
                else {
                    generated.divideBy = factor;
                }
                if (auto timing = generated.timingFromMaster(*master.period, master.waveform, master.defaultWaveform)) {
                    suggestion.edges = generated.edgeSelection;
                    suggestion.startup = DividerStartupTiming{std::move(*timing), startsHigh};
                    return suggestion;
                }
            }
        }
        return ratioOnly && !select ? std::optional(suggestion) : std::nullopt;
    };
    if (const auto inverted = view.inverterInput(update); !select && inverted && view.driver(*inverted).bit == drive.bit) {
        const auto initial = dividerInitialState(view, drive.bit.inst, reg.q, bit, 1);
        return periodic(2, 1, "unconditional inversion of this register bit",
                        initial ? std::optional(*initial + 1) : std::nullopt, initial == 1);
    }

    const auto width = select ? wordWidth : bit + 1;
    if (update.kind != graph::DriverKind::Cell || update.bit.inst != drive.bit.inst ||
        width >= std::numeric_limits<int>::digits)
        return std::nullopt;
    const auto& cell = view.bodyOf(update.bit.inst).cells.at(update.index);
    if ((cell.kind != ir::CellKind::Add && cell.kind != ir::CellKind::Sub) || cell.width < width ||
        data->width() < width || data->extract(0, width) != ir::SigSpec::net(cell.output, width))
        return std::nullopt;

    // The lower state bits must all update from the same increment or
    // decrement. The IR bit offset gives the position even for ranges [7:4].
    const auto state = reg.q.extract(0, width);
    const auto one = ir::SigSpec::constant(1, width);
    const auto counter = [&](std::size_t from, std::size_t step) {
        return cell.inputs[from].width() >= width && cell.inputs[step].width() >= width &&
               cell.inputs[from].extract(0, width) == state && cell.inputs[step].extract(0, width) == one;
    };
    if (!counter(0, 1) && (cell.kind != ir::CellKind::Add || !counter(1, 0)))
        return std::nullopt;
    const auto initial = dividerInitialState(view, drive.bit.inst, reg.q, 0, width);
    if (select) {
        if (!reload || !initial)
            return std::nullopt;
        const auto terminal = counterTerminal(view, drive.bit.inst, state, *select, activeHigh);
        if (!terminal)
            return std::nullopt;
        const bool up = cell.kind == ir::CellKind::Add;
        const auto pulse = reloadingCounterPulse(up ? *reload : *terminal, up ? *terminal : *reload, up, *initial, bit);
        if (!pulse)
            return std::nullopt;
        return periodic(static_cast<int>(pulse->period), pulse->highCaptures,
                        up ? "bit of an incrementing counter with synchronous wrap"
                           : "bit of a decrementing counter with synchronous reload",
                        pulse->capturesToRise, pulse->startsHigh);
    }
    const int factor = 1 << width;
    const auto modulus = static_cast<std::uint32_t>(factor);
    std::optional<std::uint32_t> capturesToRise;
    if (initial) {
        // Up counters enter the high half at the midpoint. Down counters
        // enter it by wrapping from zero to the largest state.
        const auto distance = cell.kind == ir::CellKind::Add ? (modulus + modulus / 2 - *initial) % modulus
                                                             : (*initial + 1) % modulus;
        capturesToRise = distance == 0 ? modulus : distance;
    }
    return periodic(factor, modulus / 2, "bit of an unconditional binary counter", capturesToRise,
                    initial.value_or(0) >= modulus / 2);
}

// The braced argument is a Tcl list containing one expression. Hex escapes
// keep literal punctuation, whitespace and braces out of Tcl's list syntax.
std::string exactSelector(std::string_view name, bool forceRegexp = false) {
    constexpr std::string_view safe = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_:/-";
    if (!forceRegexp && !name.empty() &&
        std::ranges::all_of(name, [&](char c) { return c == '.' || safe.find(c) != std::string_view::npos; }))
        return "{" + std::string(name) + "}";
    constexpr std::string_view hex = "0123456789abcdef";
    std::string pattern = "-regexp {{^";
    for (const char c : name) {
        const auto ch = static_cast<unsigned char>(c);
        if (ch >= 0x80 || safe.find(c) != std::string_view::npos) {
            pattern += c;
        }
        else {
            // Tcl regexes accept longer hex escapes. The class ends the escape
            // before the next character even when that character is a hex digit.
            pattern += "[\\x";
            pattern += hex[ch >> 4];
            pattern += hex[ch & 15];
            pattern += ']';
        }
    }
    return pattern + "$}}";
}

bool selectsOnlyBit(const std::vector<constraints::Object>& objects, graph::BitRef bit) {
    return !objects.empty() && std::ranges::all_of(objects, [&](const auto& object) {
        return !object.bits.empty() && std::ranges::all_of(object.bits, [&](auto selected) { return selected == bit; });
    });
}

class ClockPortSelectors {
public:
    explicit ClockPortSelectors(constraints::DesignObjectResolver& resolver) : resolver_(resolver) {
        // Match the per-bit names used by get_ports -regexp, including all
        // tops and ports that do not happen to drive an inferred clock.
        for (const auto& port : resolver.ports("*", false)) {
            for (auto& member : resolver.portBits(port)) {
                if (member.bits.size() != 1)
                    continue;
                const auto bit = member.bits.front();
                const auto [name, first] = names_.try_emplace(bit, std::move(member.name));
                if (!first)
                    continue;
                const auto [target, unique] = targets_.try_emplace(name->second, bit);
                if (!unique)
                    target->second = {};
            }
        }
    }

    const std::string* nameFor(const graph::DesignView& view, graph::BitRef bit) const {
        const auto name = names_.find(bit);
        if (name == names_.end() || targets_.at(name->second) != bit)
            return nullptr;
        const auto& net = view.bodyOf(bit.inst).net(bit.net);
        if (net.arrayDepth != 0 && !net.arrayElementShape)
            return nullptr;
        return &name->second;
    }

    std::string selector(const std::string& name, graph::BitRef bit) const {
        auto pattern = exactSelector(name);
        if (pattern.starts_with('{') && !selectsOnlyBit(resolver_.ports(name, false), bit))
            pattern = exactSelector(name, true);
        return "[get_ports " + pattern + "]";
    }

private:
    constraints::DesignObjectResolver& resolver_;
    std::unordered_map<graph::BitRef, std::string, graph::BitRefHash> names_;
    std::unordered_map<std::string, graph::BitRef> targets_;
};

const ClockPortSelectors& portSelectors(std::optional<ClockPortSelectors>& cached,
                                        constraints::DesignObjectResolver& resolver) {
    if (!cached)
        cached.emplace(resolver);
    return *cached;
}

enum class ClockObject { Pin, Net };

std::optional<std::string> checkedClockSelector(const graph::DesignView& view, constraints::DesignObjectResolver& resolver,
                                                ir::InstanceId owner, graph::BitRef bit, std::string path,
                                                ClockObject object) {
    const auto& design = view.design();
    // A generate prefix is part of one instance's local name. Keep its dots.
    for (auto inst = owner; design.instance(inst).parent.valid(); inst = design.instance(inst).parent)
        path = design.instance(inst).name + "/" + path;
    path = constraints::vivadoObjectName(path);
    if (path.empty() || path.find_first_of(" \t\r\n\f\v{}\\*?|") != std::string::npos)
        return std::nullopt;
    const bool pin = object == ClockObject::Pin;
    const auto matches = pin ? resolver.pins(path, false, false) : resolver.nets(path, false, false);
    if (!selectsOnlyBit(matches, bit))
        return std::nullopt;
    return (pin ? "[get_pins {" : "[get_nets {") + path + "}]";
}

std::optional<std::string> registerClockSelector(const graph::DesignView& view,
                                                 constraints::DesignObjectResolver& resolver, graph::BitRef bit,
                                                 bool input) {
    const auto driver = view.driver(bit);
    const auto& body = view.bodyOf(bit.inst);
    const auto& net = body.net(bit.net);
    if (driver.kind != graph::DriverKind::Register || driver.bit != bit || net.arrayDepth != 0)
        return std::nullopt;
    const auto target = input ? view.bitOf(bit.inst, body.registers.at(driver.index).clock.signal, 0) : std::optional{bit};
    if (!target)
        return std::nullopt;
    std::string pin = net.name + "_reg";
    if (net.vector || net.width > 1)
        pin += "[" + std::to_string(net.indexOf(bit.bit)) + "]";
    pin += input ? "/C" : "/Q";
    return checkedClockSelector(view, resolver, bit.inst, *target, std::move(pin), ClockObject::Pin);
}

std::optional<std::string> opaqueClockSelector(const graph::DesignView& view,
                                               constraints::DesignObjectResolver& resolver, graph::BitRef bit) {
    if (!bit.valid())
        return std::nullopt;
    const auto& body = view.bodyOf(bit.inst);
    const auto& net = body.net(bit.net);
    if (net.arrayDepth != 0)
        return std::nullopt;
    const auto withIndex = [&](std::string name, graph::BitRef target) {
        const auto& targetNet = body.net(target.net);
        if (targetNet.width > 1)
            name += "[" + std::to_string(targetNet.indexOf(target.bit)) + "]";
        return name;
    };
    const auto pinAt = [&](const ir::Port& port) -> std::optional<std::string> {
        const auto& portNet = body.net(port.net);
        if (!view.design().instance(bit.inst).parent.valid() || port.dir != ir::PortDir::Out ||
            portNet.arrayDepth != 0 || bit.bit >= portNet.width)
            return std::nullopt;
        const graph::BitRef target{bit.inst, port.net, bit.bit};
        if (view.driver(target).bit != bit)
            return std::nullopt;
        return checkedClockSelector(view, resolver, bit.inst, target, withIndex(port.name, target), ClockObject::Pin);
    };
    if (const auto* attr = net.findAttr("OPENCDC_CLOCK_PIN")) {
        // A vendor model may use an internal synthetic source. Only its
        // verified public pin is a portable timing target.
        auto name = attr->value;
        std::erase(name, '"');
        const auto port = std::ranges::find(body.ports, name, &ir::Port::name);
        return port == body.ports.end() ? std::nullopt : pinAt(*port);
    }
    const auto port = std::ranges::find(body.ports, bit.net, &ir::Port::net);
    if (port != body.ports.end())
        if (auto target = pinAt(*port))
            return target;
    return checkedClockSelector(view, resolver, bit.inst, bit, withIndex(net.name, bit), ClockObject::Net);
}

std::optional<std::string> masterSourceSelector(const graph::DesignView& view,
                                                  constraints::DesignObjectResolver& resolver,
                                                  const clock::ClockModel& model, ClockId id,
                                                  std::optional<ClockPortSelectors>& portCache) {
    const auto bit = model.clock(id).source;
    if (!bit.valid())
        return std::nullopt;
    const auto declared = model.declaredClockSources.find(bit);
    if (declared == model.declaredClockSources.end() || declared->second.size() != 1 || declared->second.front() != id)
        return std::nullopt;
    const auto& body = view.bodyOf(bit.inst);
    const auto& net = body.net(bit.net);
    const auto port = std::ranges::find(body.ports, bit.net, &ir::Port::net);
    if (port == body.ports.end())
        return registerClockSelector(view, resolver, bit, false);
    if (!view.design().instance(bit.inst).parent.valid()) {
        const auto& ports = portSelectors(portCache, resolver);
        const auto* name = ports.nameFor(view, bit);
        return name ? std::optional(ports.selector(*name, bit)) : std::nullopt;
    }
    if (net.arrayDepth != 0)
        return std::nullopt;
    std::string name = port->name;
    if (net.width > 1)
        name += "[" + std::to_string(net.indexOf(bit.bit)) + "]";
    return checkedClockSelector(view, resolver, bit.inst, bit, std::move(name), ClockObject::Pin);
}

using Family = std::uint32_t;
using PortFamilies = std::unordered_map<graph::BitRef, std::set<Family>, graph::BitRefHash>;

struct FamilyRelation {
    std::size_t unknownPairs = 0;
    bool constrained = false;

    [[nodiscard]] bool pending() const { return !constrained && unknownPairs != 0; }
};

// Rows are indexed by sorted root order. Each row stores only pairs with a later root.
using FamilyRelations = std::vector<std::vector<FamilyRelation>>;

FamilyRelation& relationAt(FamilyRelations& relations, std::size_t first, std::size_t second) {
    return relations[first][second - first - 1];
}

struct DelayScope {
    std::set<Family> families;
    bool unrestricted = false;

    [[nodiscard]] bool includes(Family clock) const { return unrestricted || families.contains(clock); }
};

void protectPathConstraints(const AnalysisResult& result, const std::vector<Family>& roots,
                            const std::vector<Family>& families, FamilyRelations& relations) {
    const auto& cons = *result.constraints;
    const auto& cm = *result.clocks;
    const auto protectsFamilies = [](const constraints::PathException& exception) {
        return exception.command == "set_max_delay -datapath_only" ||
               (exception.command == "set_false_path" && exception.from.empty() && exception.fromPins.empty() &&
                exception.to.empty() && exception.through.empty());
    };
    if (std::ranges::none_of(cm.inactiveClockExceptions, [](bool inactive) { return inactive; }) &&
        std::ranges::none_of(cons.pathExceptions, protectsFamilies))
        return;

    const auto collectPorts = [&](const auto& delays, const auto& references, bool input) {
        PortFamilies ports;
        for (std::size_t i = 0; i < delays.size(); ++i) {
            if (!references[i])
                continue;
            for (auto bit : delays[i].bits) {
                if (input)
                    bit = result.view->driver(bit).bit;
                ports[bit].insert(roots[references[i]->clock.index()]);
            }
        }
        return ports;
    };
    const auto inputPorts = result.view ? collectPorts(cons.inputDelays, cm.inputDelayClocks, true) : PortFamilies{};
    const auto outputPorts = result.view ? collectPorts(cons.outputDelays, cm.outputDelayClocks, false) : PortFamilies{};
    const auto addBit = [&](DelayScope& scope, graph::BitRef bit, bool output) {
        if (!result.view) {
            scope.unrestricted = true;
            return;
        }
        if (!output) {
            const auto driver = result.view->driver(bit);
            if (driver.kind == graph::DriverKind::Register) {
                const auto& reg = cm.registers[result.view->globalRegister(driver.bit.inst, driver.index)];
                for (const auto& edge : reg.clocks)
                    scope.families.insert(roots[edge.clock.index()]);
                scope.unrestricted |= reg.status == clock::ClockStatus::Unresolved;
                return;
            }
            bit = driver.bit;
        }
        const auto& ports = output ? outputPorts : inputPorts;
        if (const auto it = ports.find(bit); it != ports.end())
            scope.families.insert(it->second.begin(), it->second.end());
        else
            scope.unrestricted = true;
    };
    const auto clockScope = [&](bool specified, const auto& names, const auto& ids) {
        DelayScope scope;
        scope.unrestricted = !specified;
        for (const auto id : ids)
            scope.families.insert(roots[id.index()]);
        if (!names.empty()) {
            for (std::size_t i = 0; i < cm.clocks.size(); ++i)
                if (std::ranges::any_of(names, [&](const auto& name) { return clock::clockMatches(name, cm.clocks[i]); }))
                    scope.families.insert(roots[i]);
        }
        return scope;
    };
    const auto protect = [&](const DelayScope& from, const DelayScope& to) {
        for (std::size_t first = 0; first < families.size(); ++first) {
            const auto a = families[first];
            const bool fromFirst = from.includes(a), toFirst = to.includes(a);
            if (!fromFirst && !toFirst)
                continue;
            for (std::size_t second = first + 1; second < families.size(); ++second) {
                auto& relation = relationAt(relations, first, second);
                const auto b = families[second];
                if (relation.pending() && ((fromFirst && to.includes(b)) || (toFirst && from.includes(b))))
                    relation.constrained = true;
            }
        }
    };
    for (std::size_t i = 0; i < cm.inactiveClockExceptions.size(); ++i) {
        if (!cm.inactiveClockExceptions[i])
            continue;
        const auto& exception = cons.clockExceptions[i];
        const auto& [from, to] = cm.clockExceptionClocks[i];
        protect(clockScope(true, exception.from, from), clockScope(true, exception.to, to));
    }
    for (std::size_t i = 0; i < cons.pathExceptions.size(); ++i) {
        const auto& exception = cons.pathExceptions[i];
        if (!protectsFamilies(exception))
            continue;
        const auto& [namedFrom, namedTo] = cm.pathExceptionClocks[i];
        auto from = clockScope(exception.hasFrom(), exception.fromClocks, namedFrom);
        auto to = clockScope(exception.hasTo(), exception.toClocks, namedTo);
        for (const auto& bit : exception.from)
            addBit(from, bit, false);
        for (const auto& bit : exception.fromPins)
            addBit(from, bit, false);
        for (const auto& endpoint : exception.to)
            addBit(to, endpoint.bit, endpoint.role == constraints::EndpointRole::Port);
        protect(from, to);
    }
}

} // namespace

SdcSuggestion suggestConstraints(const AnalysisResult& r) {
    SdcSuggestion out;
    if (!r.clocks || !r.design)
        return out;
    const auto& cm = *r.clocks;
    std::string top;
    if (!r.design->tops.empty())
        top = r.design->instances[r.design->tops.front().index()].hierPath;

    std::ostringstream o;
    o << "# Suggested constraints for project '" << r.project.name << "' (generated by OpenCDC).\n"
      << "# Review every line: TODO marks a value nobody knows yet, VERIFY marks an assumption\n"
      << "# about the design. Clocks that are already constrained are listed as comments.\n";
    const bool unmodeledClockConstraints = std::ranges::any_of(r.diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.code == constraints::kUnmodeledClockConstraintCode ||
               diagnostic.code == "CON-LPF-PARSE" || diagnostic.code == constraints::kLpfBusMemberCode ||
               diagnostic.code == constraints::kLpfClockOutCode ||
               diagnostic.code == "CON-NEXTPNR-PARSE" ||
               diagnostic.code == "CON-NEXTPNR-TARGET" ||
               (diagnostic.code == "CON-UNMATCHED" && (constraints::isPcfFile(diagnostic.location.file) ||
                                                      constraints::isNextpnrScript(diagnostic.location.file))) ||
               constraints::isUnresolvedTclConstraint(diagnostic);
    });
    const bool unmodeledPrimitives = std::ranges::any_of(r.diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.code == "FE-PRIMITIVE-INTERFACE";
    });
    if (unmodeledClockConstraints)
        o << "# VERIFY: review skipped clock constraints before adding generated clocks or clock groups.\n";
    if (unmodeledPrimitives)
        o << "# VERIFY: review interface-only primitives before adding generated clocks or clock groups.\n";

    // ---- clocks ------------------------------------------------------------
    const auto clockCount = cm.clocks.size();
    // Reserve existing names and vendor aliases before assigning any new name.
    // The clock count marks spellings that refer to more than one clock.
    std::unordered_map<std::string, std::size_t> nameOwners;
    const auto reserve = [&](const std::string& name, std::size_t i) {
        const auto [it, inserted] = nameOwners.try_emplace(name, i);
        if (!inserted && it->second != i)
            it->second = clockCount;
    };
    for (std::size_t i = 0; i < clockCount; ++i) {
        reserve(cm.clocks[i].name, i);
        for (const auto& alias : cm.clocks[i].aliases)
            reserve(alias, i);
    }
    std::ostringstream clocks;
    std::vector<std::string> sdcName(clockCount);
    std::vector<bool> suggestedClocks(clockCount, false);
    const auto chooseName = [&](const std::string& hint, std::size_t i, std::optional<double> period,
                                std::span<const double> waveform = {}) -> std::optional<std::string> {
        const auto base = tclName(hint);
        auto candidate = base;
        for (std::size_t suffix = 2;; ++suffix) {
            const auto owner = nameOwners.find(candidate);
            if (owner == nameOwners.end() || owner->second == i)
                break;
            candidate = base + "_" + std::to_string(suffix);
        }
        const ClockId id{static_cast<std::uint32_t>(i)};
        if (r.constraints) {
            const ProposedClockName proposed{cm.clocks[i], candidate, r.constraints->lastClockDeclarationId + 1};
            if (const auto selection = changedClockSelection(*r.constraints, proposed); !selection.empty()) {
                clocks << "# VERIFY: declaring '" << candidate << "' would change " << selection << ".\n";
                ++out.withheldClockNames;
                return std::nullopt;
            }
            const auto& current = cm.clock(id);
            const bool generated = isFabricDivider(current);
            std::optional<std::string_view> master;
            if (generated && current.master.valid()) {
                const auto& emitted = sdcName[current.master.index()];
                master = emitted.empty() ? cm.clock(current.master).name : emitted;
            }
            if (const auto property = changedTclClockRead(*r.constraints, cm, id,
                                                         {candidate, generated, period, waveform, master})) {
                clocks << "# VERIFY: declaring '" << candidate << "' may change an existing Tcl clock read ("
                       << constraints::tclClockReadPropertyName(*property) << ").\n";
                ++out.withheldClockNames;
                return std::nullopt;
            }
        }
        if (const auto filters = cm.clockFiltersByClock.find(id.value); filters != cm.clockFiltersByClock.end()) {
            const auto proposedName = [&](ClockId clock) -> std::optional<std::string_view> {
                if (clock == id)
                    return std::string_view(candidate);
                if (clock.valid() && suggestedClocks[clock.index()])
                    return std::string_view(sdcName[clock.index()]);
                return std::nullopt;
            };
            // Recheck against all preceding suggestions as well. A filter can
            // depend on both the subject clock and its master's name.
            const auto changed = std::ranges::find_if(filters->second, [&](const auto& observation) {
                return observation->changes(proposedName(observation->clock),
                                            isFabricDivider(cm.clock(observation->clock)),
                                            proposedName(observation->master));
            });
            if (changed != filters->second.end()) {
                clocks << "# VERIFY: declaring '" << candidate << "' would change an existing "
                       << ((*changed)->needsGeneratedDeclaration ? "generated clock expansion" : "clock filter result")
                       << ".\n";
                ++out.withheldClockNames;
                return std::nullopt;
            }
        }
        if (cm.clockFilterInputsWithoutPeriod.contains(id)) {
            clocks << "# VERIFY: declaring '" << candidate << "' would supply a period used by an existing clock filter.\n";
            ++out.withheldClockPeriods;
            return std::nullopt;
        }
        if (cm.deferredTimingInputsWithoutPeriod.contains(id)) {
            clocks << "# VERIFY: declaring '" << candidate << "' would supply a period used by an existing timing expression.\n";
            ++out.withheldClockPeriods;
            return std::nullopt;
        }
        if (cm.tclReadInputsWithoutPeriod.contains(id)) {
            clocks << "# VERIFY: declaring '" << candidate << "' would supply a period used by an existing Tcl clock read.\n";
            ++out.withheldClockPeriods;
            return std::nullopt;
        }
        nameOwners.try_emplace(candidate, i);
        suggestedClocks[i] = true;
        return candidate;
    };

    std::vector<bool> unverifiedClocks(clockCount, false);
    // Availability is independent of waveform evidence. A suggested base with a
    // TODO period can anchor a ratio; an omitted base cannot anchor a declaration.
    std::vector<bool> availableClocks(clockCount, false);
    struct ExportedDivider {
        std::string target;
        std::optional<DividerStartupTiming> startup;
    };
    std::vector<std::optional<ExportedDivider>> exportedDividers(clockCount);
    std::optional<constraints::DesignObjectResolver> resolver;
    std::optional<ClockPortSelectors> portCache;
    // TimeQuest supports explicit units. Keep numeric nanoseconds for Vivado.
    const bool explicitNs = r.project.constraintDialect == ConstraintDialect::Quartus ||
                            (r.constraints && r.constraints->quartus);
    for (const auto i : clockSuggestionOrder(cm)) {
        const auto& c = cm.clocks[i];
        sdcName[i] = c.name;
        const std::string rel = relative(c.sourceName, top);
        switch (c.kind) {
            case ClockKind::Constraint:
            case ClockKind::Generated:
                clocks << "# already constrained: " << c.name
                       << (c.periodNs ? " (" + fmtNs(*c.periodNs) + " ns)" : std::string()) << "\n";
                break;
            case ClockKind::Gated:
                clocks << "# VERIFY: " << rel << " is gated. Confirm that its control cannot introduce edges.\n";
                break;
            case ClockKind::Mux:
                clocks << "# VERIFY: " << rel << " is muxed. Confirm that selection cannot introduce edges.\n";
                break;
            case ClockKind::Primary: {
                if (!resolver && r.view)
                    resolver.emplace(*r.view, r.project.options.gowinPrimitives);
                const auto* ports = resolver ? &portSelectors(portCache, *resolver) : nullptr;
                const auto* target = ports ? ports->nameFor(*r.view, c.source) : nullptr;
                if (!target) {
                    unverifiedClocks[i] = true;
                    ++out.withheldClockTargets;
                    clocks << "# VERIFY: confirm a unique input port bit for the clock from " << rel << ".\n";
                    break;
                }
                const auto name = chooseName(*target, i, placeholderPeriodNs);
                if (!name)
                    break;
                sdcName[i] = *name;
                clocks << "create_clock -name " << sdcName[i] << " -period " << clockPeriodArgument(std::nullopt, explicitNs)
                       << ' ' << ports->selector(*target, c.source)
                       << "  ;# TODO: real period of input " << *target << "\n";
                ++out.clocks;
                ++out.todos;
                availableClocks[i] = true;
                break;
            }
            case ClockKind::BlackBox: {
                if (unmodeledPrimitives && r.view && c.source.valid()) {
                    const auto driver = r.view->driver(c.source);
                    if (driver.kind == graph::DriverKind::UnresolvedInstance) {
                        const auto& body = r.view->bodyOf(driver.bit.inst);
                        if (body.vendorInterfaceOnly) {
                            clocks << "# VERIFY: confirm the primitive clock source and timing of " << rel << ".\n";
                            break;
                        }
                    }
                }
                if (!resolver && r.view)
                    resolver.emplace(*r.view, r.project.options.gowinPrimitives);
                const auto target = resolver ? opaqueClockSelector(*r.view, *resolver, c.source) : std::nullopt;
                if (!target) {
                    unverifiedClocks[i] = true;
                    ++out.withheldClockTargets;
                    clocks << "# VERIFY: confirm a unique pin or net for the clock from " << rel << ".\n";
                    break;
                }
                const auto period = cm.verifiedPeriod(ClockId{static_cast<std::uint32_t>(i)});
                const auto name = chooseName(relative(c.name, top), i, period.value_or(placeholderPeriodNs));
                if (!name)
                    break;
                sdcName[i] = *name;
                clocks << "create_clock -name " << sdcName[i] << " -period " << clockPeriodArgument(period, explicitNs)
                       << ' ' << *target;
                if (period)
                    clocks << "  ;# VERIFY: modeled period and waveform of " << relative(c.name, top) << "\n";
                else {
                    clocks << "  ;# TODO: real period of the clock from " << relative(c.name, top) << "\n";
                    ++out.todos;
                }
                ++out.clocks;
                availableClocks[i] = true;
                break;
            }
            case ClockKind::Divider: {
                const auto* master = c.master.valid() && c.masterTimingKnown() ? &cm.clock(c.master) : nullptr;
                if (master && dependsOnClockSuggestions(*master) && !availableClocks[c.master.index()]) {
                    unverifiedClocks[i] = true;
                    clocks << "# VERIFY: confirm the upstream " << (isFabricDivider(*master) ? "divider " : "clock ")
                           << relative(master->sourceName, top) << " before declaring " << rel << ".\n";
                    break;
                }
                if (!isFabricDivider(c)) { // MMCM/PLL/BUFR output
                    clocks << "# derived automatically by the vendor tool: " << relative(c.name, top);
                    if (c.periodNs)
                        clocks << " = " << fmtNs(*c.periodNs) << " ns";
                    if (c.periodRatio && !c.periodBasis.empty())
                        clocks << " (" << c.periodBasis << " x " << fmtNum(*c.periodRatio) << ")";
                    clocks << "\n";
                    availableClocks[i] = c.masterTimingKnown();
                    break;
                }
                if (unmodeledClockConstraints || unmodeledPrimitives) {
                    clocks << "# VERIFY: confirm the effective clock path to " << rel << " before declaring a divider.\n";
                    break;
                }
                DividerMasterTiming masterTiming{};
                const ExportedDivider* exportedMaster = nullptr;
                if (master) {
                    if (isFabricDivider(*master)) {
                        exportedMaster = &*exportedDividers[c.master.index()];
                        if (exportedMaster->startup) {
                            const auto& [timing, startsHigh] = *exportedMaster->startup;
                            masterTiming = {timing.periodNs, timing.waveform, false, startsHigh};
                        }
                    }
                    else {
                        // A declared base clock supplies default edges. A numeric period alone does not.
                        masterTiming = {cm.verifiedPeriod(c.master), master->waveform,
                                        master->kind == ClockKind::Constraint && master->waveform.empty()};
                    }
                }
                auto divider = r.view ? suggestDivider(*r.view, cm, c, masterTiming) : std::nullopt;
                std::optional<std::string> source;
                std::optional<std::string> target;
                if (divider) {
                    if (!resolver)
                        resolver.emplace(*r.view, r.project.options.gowinPrimitives);
                    // OpenCDC's Quartus mode interprets edges at the C pin.
                    // Use the upstream waveform directly for portable output.
                    if (!divider->useMasterSource)
                        source = registerClockSelector(*r.view, *resolver, c.source, true);
                    else if (exportedMaster)
                        source = exportedMaster->target;
                    else
                        source = masterSourceSelector(*r.view, *resolver, cm, c.master, portCache);
                    target = registerClockSelector(*r.view, *resolver, c.source, false);
                }
                if (!divider || !source || !target) {
                    unverifiedClocks[i] = true;
                    if (divider)
                        ++out.withheldClockTargets;
                    clocks << "# VERIFY: " << rel << " is driven by a register. Confirm its divider ratio and waveform";
                    if (divider)
                        clocks << " and identify unique clock source and output pins";
                    clocks << ".\n";
                    break;
                }
                std::optional<constraints::GeneratedClockTiming> ratioTiming;
                if (!divider->startup && masterTiming.period) {
                    constraints::ClockDef definition;
                    definition.divideBy = divider->factor;
                    ratioTiming = definition.timingFromMaster(*masterTiming.period, masterTiming.waveform,
                                                            masterTiming.defaultWaveform);
                }
                const auto* timing = divider->startup ? &divider->startup->timing : ratioTiming ? &*ratioTiming : nullptr;
                const auto name = chooseName(relative(c.name, top), i,
                                             timing ? std::optional(timing->periodNs) : std::nullopt,
                                             timing ? std::span<const double>(timing->waveform) : std::span<const double>{});
                if (!name)
                    break;
                sdcName[i] = *name;
                clocks << "create_generated_clock -name " << sdcName[i] << " -source " << *source;
                if (divider->edges) {
                    const auto& [edges, shifts] = *divider->edges;
                    clocks << " -edges {" << edges[0] << ' ' << edges[1] << ' ' << edges[2] << '}';
                    if (shifts != std::array<double, 3>{}) {
                        clocks << " -edge_shift {" << clockTimeArgument(shifts[0], explicitNs) << ' '
                               << clockTimeArgument(shifts[1], explicitNs) << ' '
                               << clockTimeArgument(shifts[2], explicitNs) << '}';
                    }
                }
                else {
                    clocks << " -divide_by " << divider->factor;
                }
                clocks << ' ' << *target << "  ;# VERIFY: " << divider->basis
                       << (divider->edges ? " and startup state" : " and generated phase") << "\n";
                exportedDividers[i] = ExportedDivider{std::move(*target), std::move(divider->startup)};
                availableClocks[i] = true;
                ++out.clocks;
                break;
            }
        }
    }
    o << "\n# ---- clocks\n" << clocks.str();

    const bool unmodeledDelays = r.constraints && (!r.constraints->clockInclusiveMaxDelays.empty() ||
                                                   !r.constraints->boundaryMaxDelays.empty() ||
                                                   !r.constraints->minDelays.empty() ||
                                                   r.constraints->ignoredCommands.contains("set_max_delay") ||
                                                   r.constraints->ignoredCommands.contains("set_min_delay"));
    const bool hasMulticycles = r.constraints && r.constraints->hasVivadoMulticycles;
    const bool skippedClockGroups = (r.constraints && r.constraints->hasSkippedClockGroups) ||
        std::ranges::any_of(r.diagnostics, [](const Diagnostic& diagnostic) {
            return diagnostic.code == "CON-GROUP-OVERLAP";
        });
    const bool unresolvedClockGroups = std::ranges::any_of(r.diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.code == "CON-GROUP-UNRESOLVED";
    });
    const bool ambiguousVirtualInput = std::ranges::any_of(r.diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.code == "CDC-SOURCE-SYNC-AMBIGUOUS";
    });
    const bool withheldTiming = out.withheldClockNames != 0 || out.withheldClockPeriods != 0;
    const bool suggestGroups = !withheldTiming && !unmodeledDelays && !unmodeledClockConstraints &&
                               !skippedClockGroups && !unresolvedClockGroups && !hasMulticycles && !unmodeledPrimitives &&
                               !ambiguousVirtualInput;

    // A root selector also reaches its generated clocks, so every relationship
    // between the two families must be unknown in both directions.
    std::vector<Family> roots;
    for (std::size_t i = 0; i < cm.clocks.size(); ++i)
        roots.push_back(cm.root(ClockId{static_cast<Family>(i)}).value);
    std::set<Family> unverifiedFamilies;
    for (std::size_t i = 0; i < clockCount; ++i)
        if (unverifiedClocks[i] || !cm.clocks[i].masterTimingKnown() || cm.clocks[i].generatorPeriodUnverified)
            unverifiedFamilies.insert(roots[i]);
    // Recheck selectors against the names after the proposed definitions.
    // An alias shared within a family does not expand the group to another one.
    nameOwners.clear();
    for (std::size_t i = 0; i < clockCount; ++i) {
        reserve(sdcName[i], roots[i]);
        for (const auto& alias : cm.clocks[i].aliases)
            reserve(alias, roots[i]);
    }
    auto families = roots;
    std::ranges::sort(families);
    families.erase(std::unique(families.begin(), families.end()), families.end());
    FamilyRelations relations;
    std::vector<std::size_t> familyIndex(clockCount);
    std::vector<bool> eligible(clockCount);
    if (suggestGroups && families.size() > 1) {
        relations.reserve(families.size());
        for (std::size_t i = 0; i < families.size(); ++i) {
            const auto root = families[i];
            familyIndex[root] = i;
            eligible[root] = !unverifiedFamilies.contains(root) && nameOwners.at(sdcName[root]) == root;
            relations.emplace_back(families.size() - i - 1);
        }
    }
    for (std::size_t i = 0; i < cm.clocks.size(); ++i)
        for (std::size_t j = i + 1; j < cm.clocks.size(); ++j) {
            const ClockId a{static_cast<Family>(i)}, b{static_cast<Family>(j)};
            const bool forward = cm.relation(a, b) == ClockRelation::Unknown;
            const bool reverse = cm.relation(b, a) == ClockRelation::Unknown;
            if (forward || reverse)
                ++out.unknownPairCount;
            const auto fromRoot = roots[i], toRoot = roots[j];
            if (fromRoot == toRoot || !eligible[fromRoot] || !eligible[toRoot])
                continue;
            const auto [first, second] = std::minmax(familyIndex[fromRoot], familyIndex[toRoot]);
            auto& relation = relationAt(relations, first, second);
            if (forward && reverse && !cm.hasGroupConflict(a, b))
                ++relation.unknownPairs;
            else
                relation.constrained = true;
        }

    o << "\n# ---- clock groups\n";
    if (!relations.empty() && r.constraints)
        protectPathConstraints(r, roots, families, relations);
    std::vector<std::size_t> members;
    for (std::size_t first = 0; first < relations.size(); ++first) {
        for (std::size_t second = first + 1; second < families.size(); ++second) {
            if (!relationAt(relations, first, second).pending())
                continue;
            members.assign({first, second});
            // A new member must have a pending pair with every member already in the group.
            for (std::size_t candidate = second + 1; candidate < families.size(); ++candidate) {
                if (std::ranges::all_of(members, [&](std::size_t member) {
                        return relationAt(relations, member, candidate).pending();
                    }))
                    members.push_back(candidate);
            }
            if (out.groups == 0)
                o << "# VERIFY: declare these clock families asynchronous only after checking their CDC structures.\n";
            o << "set_clock_groups -asynchronous";
            for (const auto member : members)
                o << " -group [get_clocks -include_generated_clocks " << exactSelector(sdcName[families[member]]) << "]";
            o << "\n";
            ++out.groups;
            for (std::size_t i = 0; i < members.size(); ++i)
                for (std::size_t j = i + 1; j < members.size(); ++j)
                    out.coveredPairs += std::exchange(relationAt(relations, members[i], members[j]).unknownPairs, 0);
        }
    }
    if (skippedClockGroups)
        o << "# VERIFY: review skipped set_clock_groups declarations before adding any clock groups.\n";
    else if (ambiguousVirtualInput)
        o << "# VERIFY: resolve virtual input capture clock ambiguity before adding clock groups.\n";
    else if (unmodeledClockConstraints)
        o << "# Clock group suggestions require a review of the skipped clock constraints.\n";
    else if (unmodeledPrimitives)
        o << "# Clock group suggestions require verification of the primitive clock paths.\n";
    else if (unresolvedClockGroups)
        o << "# Clock group suggestions require a review of the existing groups with unresolved membership.\n";
    else if (out.unknownPairCount == 0 && !withheldTiming)
        o << "# every clock pair has a known relation: no clock groups needed\n";
    else if (unmodeledDelays)
        o << "# VERIFY: review the unmodeled min/max delays before adding any clock groups.\n";
    else if (hasMulticycles)
        o << "# VERIFY: review the multicycle paths before adding any clock groups.\n";
    else if (out.withheldClockNames != 0)
        o << "# VERIFY: review existing clock selectors before adding any clock groups.\n";
    else if (out.withheldClockPeriods != 0)
        o << "# VERIFY: review unresolved clock periods in timing expressions before adding any clock groups.\n";
    else if (out.coveredPairs < out.unknownPairCount)
        o << "# VERIFY: " << (out.unknownPairCount - out.coveredPairs)
          << " clock pair(s) with unresolved directions need manual timing review.\n";
    out.text = std::move(o).str();
    return out;
}

} // namespace opencdc::engine
