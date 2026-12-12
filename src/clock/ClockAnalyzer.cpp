#include "clock/ClockAnalyzer.h"
#include "constraints/Lpf.h"
#include "graph/ConstantEvaluator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <map>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace opencdc::clock {

using graph::BitRef;
using graph::BitRefHash;
using graph::Driver;
using graph::DriverKind;
using graph::asyncControlsInactive;
using graph::blockingLevel;
using graph::gateValue;
using graph::isBinary;
using graph::scalarGateKind;
using namespace opencdc::ir;

static std::unordered_set<BitRef, BitRefHash> clockInputPorts(
    const graph::DesignView& view, const ClockModel& clocks, const CancellationToken& cancel) {
    std::unordered_set<BitRef, BitRefHash> ports;
    const auto addPort = [&](BitRef bit) {
        const auto source = view.driver(bit);
        if (source.kind == DriverKind::PrimaryInput)
            ports.insert(source.bit);
    };
    for (const auto& entry : clocks.declaredClockSources) {
        cancel.checkpoint();
        addPort(entry.first);
    }
    for (const auto& clock : clocks.clocks) {
        cancel.checkpoint();
        if (!clock.source.valid())
            continue;
        addPort(clock.source);
    }
    return ports;
}

std::vector<std::vector<constraints::PortDelayTarget>> effectivePortDelayTargets(
    const graph::DesignView& view, const constraints::ConstraintSet& cons, const ClockModel& clocks,
    bool input, const CancellationToken& cancel) {
    using constraints::InputDelay;
    using constraints::PortDelayTarget;
    const auto& delays = input ? cons.inputDelays : cons.outputDelays;
    const auto& references = input ? clocks.inputDelayClocks : clocks.outputDelayClocks;
    const bool quartus = cons.quartus;
    // XDC input delays do not apply to clock input ports.
    const auto clockInputs = input && !quartus && !delays.empty()
        ? clockInputPorts(view, clocks, cancel) : std::unordered_set<BitRef, BitRefHash>{};

    struct Assignment {
        std::size_t declaration;
        std::size_t target;
        ClockEdge reference;
        std::optional<BitRef> referencePin;
        std::string_view referenceName;
    };
    std::vector<std::vector<PortDelayTarget>> targets(delays.size());
    std::unordered_map<BitRef, std::vector<Assignment>, graph::BitRefHash> active;
    for (std::size_t di = 0; di < delays.size(); ++di) {
        if (!references[di])
            continue;
        const auto& delay = delays[di];
        const ClockEdge reference = *references[di];
        // A different XDC reference replaces the selected min/max delays.
        // A different Quartus reference replaces both min and max.
        const auto replaced = quartus ? InputDelay::AllSlots
            : ((delay.slots & InputDelay::MinSlots ? InputDelay::MinSlots : 0u) |
               (delay.slots & InputDelay::MaxSlots ? InputDelay::MaxSlots : 0u));
        for (auto bit : delay.bits) {
            cancel.checkpoint();
            if (input) {
                const auto driver = view.driver(bit);
                if (driver.kind != DriverKind::PrimaryInput)
                    continue;
                bit = driver.bit;
                if (clockInputs.contains(bit))
                    continue;
            }
            auto& assignments = active[bit];
            if (!assignments.empty() && assignments.back().declaration == di)
                continue; // the same bit can be selected more than once by a port list
            if (!delay.add) {
                std::erase_if(assignments, [&](const Assignment& entry) {
                    auto& slots = targets[entry.declaration][entry.target].slots;
                    const bool sameReference = entry.reference == reference &&
                        entry.referencePin == delay.referencePin && entry.referenceName == delay.referenceName;
                    slots &= ~(sameReference ? delay.slots : replaced);
                    return slots == 0;
                });
            }
            assignments.push_back({di, targets[di].size(), reference, delay.referencePin, delay.referenceName});
            targets[di].push_back({bit, delay.slots});
        }
    }
    if (quartus && !input) {
        // Quartus reuses the available delay when the same output reference
        // has only one timing type. Determine this after replacements.
        const auto referenceOf = [](const Assignment& entry) {
            const auto pin = entry.referencePin.value_or(BitRef{});
            return std::tuple{entry.reference.clock.value, entry.reference.edge, pin.inst.value, pin.net.value,
                              pin.bit, entry.referenceName};
        };
        for (const auto& [bit, assignments] : active) {
            cancel.checkpoint();
            std::map<decltype(referenceOf(Assignment{})), unsigned> referenceSlots;
            for (const auto& entry : assignments)
                referenceSlots[referenceOf(entry)] |= targets[entry.declaration][entry.target].slots;
            for (const auto& entry : assignments) {
                auto& slots = targets[entry.declaration][entry.target].slots;
                const auto combined = referenceSlots.at(referenceOf(entry));
                if (!(combined & InputDelay::MinSlots))
                    slots |= (slots & InputDelay::MaxSlots) >> 2;
                if (!(combined & InputDelay::MaxSlots))
                    slots |= (slots & InputDelay::MinSlots) << 2;
            }
        }
    }
    for (auto& declaration : targets)
        std::erase_if(declaration, [](const PortDelayTarget& target) { return target.slots == 0; });
    return targets;
}


namespace {

struct Trace {
    std::vector<std::pair<ClockId, bool>> sources; ///< clock, inverted
    ClockId physicalMux; ///< the capture domain, with input branches retained for explicit reference matching
    bool gated = false;
    bool muxed = false;
    bool dynamicPolarity = false;
    std::vector<BitRef> gating;
    ClockStatus status = ClockStatus::Unresolved;
    std::string reason;
};

Trace withPolarity(Trace t, bool invert) {
    if (invert)
        for (auto& source : t.sources)
            source.second = !source.second;
    return t;
}

std::span<const std::pair<ClockId, bool>> captureSources(const Trace& trace) {
    if (trace.physicalMux.valid()) {
        const auto edge = std::ranges::find_if(trace.sources, [&](const auto& source) {
            return source.first == trace.physicalMux;
        });
        if (edge != trace.sources.end())
            return std::span{&*edge, 1};
    }
    return trace.sources;
}

std::optional<std::pair<ClockId, bool>> singleCaptureSource(const Trace& trace) {
    const auto sources = captureSources(trace);
    if (trace.status == ClockStatus::Resolved && sources.size() == 1 &&
        (trace.physicalMux.valid() || !trace.dynamicPolarity))
        return sources.front();
    return std::nullopt;
}

void addClockBranch(Trace& t, std::pair<ClockId, bool> source) {
    if (std::ranges::find(t.sources, source) != t.sources.end())
        return;
    const auto [clock, inverted] = source;
    t.dynamicPolarity = t.dynamicPolarity ||
                        std::ranges::find(t.sources, std::pair{clock, !inverted}) != t.sources.end();
    t.sources.push_back(source);
}

void mergeTraces(Trace& t, const Trace& sub) {
    for (const auto& source : sub.sources)
        addClockBranch(t, source);
    t.gated = t.gated || sub.gated;
    t.muxed = t.muxed || sub.muxed;
    t.dynamicPolarity = t.dynamicPolarity || sub.dynamicPolarity;
    if (t.physicalMux != sub.physicalMux)
        t.physicalMux = {};
    t.gating.insert(t.gating.end(), sub.gating.begin(), sub.gating.end());
    // A known branch is useful for CDC, but it cannot cover an unresolved alternative.
    if (t.status != ClockStatus::Unresolved && sub.status != ClockStatus::Constant &&
        (sub.status == ClockStatus::Unresolved || t.status == ClockStatus::Constant)) {
        t.status = sub.status;
        t.reason = sub.reason;
    }
}

Trace unresolved(std::string why) {
    Trace t;
    t.status = ClockStatus::Unresolved;
    t.reason = std::move(why);
    return t;
}

bool looksLikeClockName(std::string_view n) {
    std::string lower;
    for (char c : n)
        lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower.find("clk") != std::string::npos || lower.find("clock") != std::string::npos;
}

const char* logicText(Logic l) {
    switch (l) {
        case Logic::L0: return "0";
        case Logic::L1: return "1";
        case Logic::X: return "x";
        case Logic::Z: return "z";
    }
    return "?";
}

Trace constantClock(Logic value) {
    if (!isBinary(value))
        return unresolved(std::string("clock is tied to a non-binary constant ") + logicText(value));
    Trace t;
    t.status = ClockStatus::Constant;
    t.reason = std::string("clock is tied to constant ") + logicText(value);
    return t;
}

Trace declaredSourceTrace(const graph::ClockSourceIssue& issue) {
    using Kind = graph::ClockSourceIssue::Kind;
    switch (issue.kind) {
        case Kind::Constant: return constantClock(issue.level);
        case Kind::GateOperand:
            return unresolved(std::string("clock gate has a non-binary operand ") + logicText(issue.level));
        case Kind::MuxSelect:
            return unresolved(std::string("clock multiplexer has a non-binary select ") + logicText(issue.level));
        case Kind::MuxArm:
            return unresolved(std::string("clock multiplexer can select non-binary constant ") + logicText(issue.level));
        case Kind::IndexedSwitch:
            return unresolved("indexed clock switch has unverified selection timing");
    }
    return unresolved("clock target has no known binary waveform");
}

class Analyzer {
public:
    Analyzer(const graph::DesignView& view, const constraints::ConstraintSet& cons, DiagnosticSink& sink,
             const CancellationToken& cancel)
        : view_(view), cons_(cons), sink_(sink), cancel_(cancel), model_(std::make_shared<ClockModel>()),
          constantLevels_(view, &cancel, [this](const BitRef& bit) {
              return isConstraintSource(bit) && !declaredSourceIssues_.contains(bit);
          }) {}

    std::shared_ptr<const ClockModel> run() {
        prepareClockTopology();
        resolveGroupObjects();
        reportDiscardedIoDelays();
        computeRelations();
        reportGeneratorInputPeriods();
        reportSummary();
        cancel_.checkpoint();
        return model_;
    }

    constraints::TclClockBindings clockBindingsForTcl() {
        prepareClockTopology();
        constraints::TclClockBindings bindings;
        for (const auto& clock : model_->clocks) {
            cancel_.checkpoint();
            if (clock.declarationId && (hasUnverifiedRegisterPeriod(clock) || clock.generatorPeriodUnverified))
                bindings.unverifiedDeclaredPeriods.insert(clock.declarationId);
        }
        std::vector<std::shared_ptr<const constraints::TclClockBinding>> confirmed(model_->clocks.size());
        for (const auto& [bit, path] : memo_) {
            cancel_.checkpoint();
            if (path.gated || path.muxed)
                continue;
            const auto capture = singleCaptureSource(path);
            if (!capture)
                continue;
            const auto id = capture->first;
            const auto& clock = model_->clock(id);
            if (!clock.source.valid() || !model_->verifiedPeriod(id))
                continue;
            const auto& body = view_.bodyOf(clock.source.inst);
            const bool vendor = body.vendorModel || body.configuredIpModel;
            const bool modeled = vendor && ((clock.kind == ClockKind::Divider && isGeneratedClock(clock)) ||
                                            (clock.kind == ClockKind::BlackBox && modeledClockOutput(clock.source) &&
                                             !unverifiedClocks_.contains(driverOf(bit).bit)));
            const bool imported = clock.kind == ClockKind::BlackBox && cons_.configuredIpClocks.contains(clock.source);
            if (clock.kind != ClockKind::Constraint && clock.kind != ClockKind::Generated && !modeled && !imported)
                continue;
            auto& binding = confirmed[id.index()];
            if (!binding) {
                auto snapshot = std::make_shared<constraints::TclClockBinding>();
                snapshot->member = {clock.name, clock.source, clock.declarationId};
                for (const auto* property : {"NAME", "CLASS", "PERIOD", "MASTER_CLOCK",
                                              "IS_VIRTUAL", "IS_USER_GENERATED", "IS_GENERATED"})
                    if (auto value = clockProperty(id, property))
                        snapshot->properties.emplace(property, std::move(*value));
                binding = std::move(snapshot);
            }
            bindings.endpoints.emplace(bit, binding);
            // Only add an untraced origin. Never replace a contradictory
            // trace or an SDC declaration on that physical source.
            if (!memo_.contains(clock.source) && !model_->declaredClockSources.contains(clock.source))
                bindings.endpoints.try_emplace(clock.source, binding);
        }
        return bindings;
    }

    std::set<constraints::TclClockRead> invalidatedTclReads(
        constraints::TclReplayScopes* discardedScopes, bool keepRelationScopes) {
        const auto predatesFinalDeclarations = [&](const auto& entry) {
            return entry.second < cons_.lastClockDeclarationId;
        };
        if (std::ranges::none_of(cons_.tclClockReads, predatesFinalDeclarations))
            return {};
        // Declared names can be checked directly against the final declarations.
        const bool needsTopology = std::ranges::any_of(cons_.tclClockReads, [&](const auto& entry) {
            return predatesFinalDeclarations(entry) &&
                   !std::holds_alternative<constraints::TclClockNameTargets>(entry.first.value);
        });
        if (needsTopology)
            prepareClockTopology(cons_.tclClockReads);
        std::set<constraints::TclClockRead> invalidated;
        for (const auto& entry : cons_.tclClockReads) {
            cancel_.checkpoint();
            if (!predatesFinalDeclarations(entry))
                continue;
            const auto& read = entry.first;
            if (const auto* targets = std::get_if<constraints::TclClockNameTargets>(&read.value)) {
                const auto clock = std::ranges::find(cons_.clocks, read.name, &constraints::ClockDef::name);
                if (clock == cons_.clocks.end() || constraints::tclClockNameTargets(clock->sources) != *targets)
                    invalidated.insert(read);
                continue;
            }
            std::optional<ClockId> id;
            if (read.inferred) {
                // A virtual clock can claim an inferred display name while the
                // physical clock and its properties remain the same.
                const auto& path = memo_.at(read.source);
                if (const auto capture = singleCaptureSource(path); capture && !path.gated && !path.muxed)
                    id = capture->first;
            }
            else if (const auto named = model_->find(read.name); named && model_->clock(*named).name == read.name)
                id = named;
            if (!id || model_->clock(*id).source != read.source) {
                invalidated.insert(read);
                continue;
            }
            if (const auto* observed = std::get_if<std::string>(&read.value)) {
                const auto final = clockProperty(*id, constraints::tclClockReadPropertyName(read.property));
                if (!final || std::get<std::string>(*final) != *observed)
                    invalidated.insert(read);
                continue;
            }
            const auto period = model_->verifiedPeriod(*id);
            if (!period) {
                invalidated.insert(read);
                continue;
            }
            const auto& clock = model_->clock(*id);
            const auto final = constraints::tclClockTimingValue(
                read.property, *period, clock.waveform, hasDefaultConstraintWaveform(clock));
            if (!final || !constraints::tclClockReadValuesMatch(read.value, *final))
                invalidated.insert(read);
        }
        if (discardedScopes && !invalidated.empty()) {
            const bool hasIoDelays = !cons_.inputDelays.empty() || !cons_.outputDelays.empty();
            const bool hasRelations = keepRelationScopes &&
                (!cons_.groups.empty() || !cons_.clockExceptions.empty() || !cons_.pathExceptions.empty());
            if (hasIoDelays || hasRelations) {
                if (!needsTopology)
                    prepareClockTopology();
                resolveGroupObjects(hasRelations ? discardedScopes : nullptr);
                if (hasIoDelays)
                    captureIoDelayScopes(discardedScopes->ioDelays);
            }
        }
        return invalidated;
    }

    bool checkControlForTcl(std::size_t definition, std::size_t master) {
        createConstraintClocks();
        collectKnownRoots();
        const ClockId id{static_cast<std::uint32_t>(definition)};
        model_->clocks[definition].master = ClockId{static_cast<std::uint32_t>(master)};
        const auto& def = cons_.clocks[definition];
        const auto incomplete = [&](const BitRef& bit) { return trace(bit, 0).status == ClockStatus::Unresolved; };
        if (std::ranges::any_of(def.masterSource, incomplete) ||
            std::ranges::any_of(def.masterClocks, [&](const auto& object) {
                return std::ranges::any_of(object.bits, incomplete);
            }))
            return true;
        return std::ranges::any_of(def.sources, [&](const BitRef& bit) {
            return !declaredSourceIssues_.contains(bit) && checkGeneratedClockControl(id, bit);
        });
    }

private:
    void prepareClockTopology(const std::map<constraints::TclClockRead, std::uint64_t>& clockReads = {}) {
        cancel_.checkpoint();
        createConstraintClocks();
        collectKnownRoots();
        traceAllRegisters();
        for (const auto& [read, declaration] : clockReads)
            if (read.inferred && declaration < cons_.lastClockDeclarationId)
                trace(read.source, 0);
        resolveGeneratedMasters();
        checkGeneratedClockControls();
        reconcileLpfClockAncestry();
        validateMasterAncestry();
        resolveClockPeriods();
        checkGeneratorOutputPeriods();
        checkRegisterClockPeriods();
    }

    // ------------------------------------------------------------------
    // Clock creation
    // ------------------------------------------------------------------

    ClockId addClock(Clock c) {
        // Clock names must be unique: suffix automatically created clocks.
        std::string base = c.name;
        for (int n = 2; model_->find(c.name); ++n)
            c.name = base + "#" + std::to_string(n);
        model_->clocks.push_back(std::move(c));
        return ClockId{static_cast<std::uint32_t>(model_->clocks.size() - 1)};
    }

    SourceLocation netLoc(const BitRef& b) const { return view_.bodyOf(b.inst).net(b.net).loc; }

    bool modeledClockOutput(const BitRef& source) const {
        const auto driver = driverOf(source);
        if (driver.kind != DriverKind::UnresolvedInstance || driver.ambiguousBlackBox || driver.bit != source)
            return false;
        const auto& child = view_.bodyOf(source.inst).children[driver.index];
        return child.definition == "opencdc_async_source" &&
               std::ranges::find(child.attrs, "OPENCDC_CLOCK_UNVERIFIED", &Attribute::name) == child.attrs.end();
    }

    void addBlackBoxClockSource(Clock& clock, const Driver& driver) const {
        const auto& signal = driver.bit;
        if (driver.ambiguousBlackBox) {
            clock.ambiguousBlackBoxSources.push_back({view_.name(signal), netLoc(signal)});
            return;
        }
        const auto& child = view_.bodyOf(signal.inst).children[driver.index];
        // Synthetic terminals of built-in vendor models are not unknown HDL modules.
        if (child.opaqueDefinition.empty())
            return;
        clock.blackBoxSources.push_back({view_.name(signal),
            view_.design().instance(signal.inst).hierPath + "." + child.name, child.opaqueDefinition, child.loc});
    }

    void reportUnverifiedClock(const Driver& driver) {
        const auto& bit = driver.bit;
        if (driver.ambiguousBlackBox) {
            if (unverifiedClocks_.insert(bit).second)
                sink_.report({"CLK-BLACKBOX-AMBIGUOUS-DRIVER", Severity::Warning,
                              "cannot identify the instance driving clock '" + view_.name(bit) +
                                  "' because multiple black boxes connect to the same signal",
                              netLoc(bit), {}});
            return;
        }
        const auto& body = view_.bodyOf(bit.inst);
        if (!body.vendorModel)
            return;
        const auto& attrs = body.children[driver.index].attrs;
        const auto reason = std::ranges::find(attrs, "OPENCDC_CLOCK_UNVERIFIED", &Attribute::name);
        if (reason == attrs.end() || !unverifiedClocks_.insert(bit).second)
            return;
        const auto& node = view_.design().instance(bit.inst);
        const auto loc = node.parent.valid() ? view_.bodyOf(node.parent).children[node.childIndex].loc : netLoc(bit);
        std::string message = reason->value;
        std::erase(message, '"');
        sink_.report({"CLK-VENDOR-UNVERIFIED", Severity::Warning, view_.name(bit) + ": " + message, loc, {}});
    }

    void createConstraintClocks() {
        const graph::ConstantEvaluator physicalLevels(view_, &cancel_);
        for (std::size_t i = 0; i < cons_.clocks.size(); ++i) {
            cancel_.checkpoint();
            const auto& def = cons_.clocks[i];
            Clock c;
            c.name = def.name;
            c.kind = def.generated ? ClockKind::Generated : ClockKind::Constraint;
            if (!def.sources.empty()) {
                c.source = def.sources.front();
                c.sourceName = view_.name(def.sources.front());
            }
            c.periodNs = def.periodNs;
            c.waveform = def.waveform;
            c.definedAt = def.loc;
            c.declarationId = def.declarationId;
            if (def.declarationId != 0)
                liveClockDeclarations_.insert(def.declarationId);
            const ClockId id = addClock(std::move(c));
            if (def.generated)
                generated_.emplace_back(id, i);
            std::size_t stopped = 0;
            std::optional<BitRef> firstStopped;
            std::size_t nonBinary = 0;
            std::optional<BitRef> firstNonBinary;
            std::unordered_set<BitRef, BitRefHash> opaqueTargets;
            for (const auto& b : def.sources) {
                model_->declaredClockSources[b].push_back(id);
                const Driver driver = view_.driver(b);
                if (driver.kind == DriverKind::UnresolvedInstance) {
                    reportUnverifiedClock(driver);
                    if (opaqueTargets.insert(driver.bit).second)
                        addBlackBoxClockSource(model_->clocks[id.index()], driver);
                }
                if (const auto issue = physicalLevels.clockSourceIssue(b)) {
                    if (issue->kind == graph::ClockSourceIssue::Kind::IndexedSwitch) {
                        auto& selected = model_->clocks[id.index()];
                        if (selected.masterTimingIssue != MasterTimingIssue::MuxSelection)
                            reportUnverifiedMux(id, *issue->selector, def.loc, true);
                        selected.masterTimingIssue = MasterTimingIssue::MuxSelection;
                        selected.waveform.clear();
                        continue;
                    }
                    declaredSourceIssues_.emplace(b, *issue);
                    auto& count = issue->stopped() ? stopped : nonBinary;
                    auto& first = issue->stopped() ? firstStopped : firstNonBinary;
                    if (count++ == 0)
                        first = b;
                }
            }
            auto& clock = model_->clocks[id.index()];
            const bool allUnavailable = stopped + nonBinary == def.sources.size();
            if (firstStopped) {
                const auto suffix = stopped == def.sources.size() ? ". Its targets cannot produce clock edges."
                    : allUnavailable ? ". No target has a verified clock edge."
                                     : ". The other usable targets retain the declared clock.";
                sink_.report({"CLK-CONSTRAINED-STOPPED", Severity::Warning,
                              "clock '" + clock.name + "' is declared on " + std::to_string(stopped) +
                                  " fixed target bit(s), including '" + view_.name(*firstStopped) +
                                  "' at logic " + logicText(declaredSourceIssues_.at(*firstStopped).level) + suffix,
                              def.loc, {}});
            }
            if (firstNonBinary) {
                const auto trace = declaredSourceTrace(declaredSourceIssues_.at(*firstNonBinary));
                sink_.report({"CLK-CONSTRAINED-NONBINARY", Severity::Warning,
                              "clock '" + clock.name + "' is declared on " + std::to_string(nonBinary) +
                                  " target bit(s) without a verified edge, including '" + view_.name(*firstNonBinary) +
                                  "': " + trace.reason, def.loc, {}});
            }
            if (allUnavailable && (firstStopped || firstNonBinary)) {
                clock.masterTimingIssue = firstNonBinary ? MasterTimingIssue::NonBinarySource : MasterTimingIssue::FixedSource;
                clock.periodNs.reset();
                clock.waveform.clear();
            }
        }
    }

    ClockId primaryClock(const BitRef& b) {
        if (auto it = primary_.find(b); it != primary_.end())
            return it->second;
        const Net& n = view_.bodyOf(b.inst).net(b.net);
        Clock c;
        c.name = n.name + ((n.width > 1) ? "[" + std::to_string(n.indexOf(b.bit)) + "]" : "");
        c.kind = ClockKind::Primary;
        c.source = b;
        c.sourceName = view_.name(b);
        c.definedAt = n.loc;
        const ClockId id = addClock(std::move(c));
        primary_.emplace(b, id);
        return id;
    }

    ClockId blackBoxClock(const Driver& driver) {
        const auto& b = driver.bit;
        if (auto it = blackBox_.find(b); it != blackBox_.end())
            return it->second;
        reportUnverifiedClock(driver);
        Clock c;
        c.name = view_.name(b);
        c.kind = ClockKind::BlackBox;
        c.source = b;
        c.sourceName = c.name;
        c.definedAt = netLoc(b);
        addBlackBoxClockSource(c, driver);
        if (const auto configured = cons_.configuredIpClocks.find(b); configured != cons_.configuredIpClocks.end()) {
            c.periodNs = configured->second.periodNs;
            c.definedAt = configured->second.loc;
            const auto id = addClock(std::move(c));
            blackBox_.emplace(b, id);
            return id;
        }
        // clock outputs of vendor models (GT RXOUTCLK) are named after their pin
        const auto& body = view_.bodyOf(b.inst);
        const ir::Net& net = body.net(b.net);
        if (body.vendorInterfaceOnly) {
            // Keep the name used when this opaque output was identified on its parent net.
            // The actual clock source remains the declared primitive pin.
            const auto& design = view_.design();
            const auto& instance = design.instance(b.inst);
            if (instance.parent.valid()) {
                const auto& owner = design.body(design.instance(instance.parent).body);
                const auto& bindings = owner.children[instance.childIndex].ports;
                const auto pin = std::ranges::find(bindings, b.net, &ir::PortBinding::childNet);
                if (pin != bindings.end() && pin->dir == ir::PortDir::Out) {
                    const auto& connection = pin->driveActual.empty() ? pin->actual : pin->driveActual;
                    if (const auto parent = view_.bitOf(instance.parent, connection, b.bit);
                        parent && view_.driver(*parent).bit == b) {
                        c.aliases.push_back(c.name);
                        c.name = view_.name(*parent);
                        c.definedAt = netLoc(*parent);
                    }
                }
            }
        }
        if (const auto* pin = net.findAttr("OPENCDC_CLOCK_PIN"); pin && c.name.size() >= net.name.size()) {
            std::string v = pin->value;
            std::erase(v, '"');
            c.name = c.name.substr(0, c.name.size() - net.name.size()) + v;
        }
        // the name the IP's own constraints give the clock (Zynq FCLK_CLK0: clk_fpga_0)
        if (const auto* al = net.findAttr("OPENCDC_CLOCK_ALIAS")) {
            std::string v = al->value;
            std::erase(v, '"');
            if (!v.empty())
                c.aliases.push_back(v);
        }
        // a period an IP configuration gives its clock output (a transceiver's TXOUTCLK)
        if (const auto* per = net.findAttr("OPENCDC_CLOCK_PERIOD")) {
            try {
                const double ns = std::stod(per->value);
                if (ns > 0 && std::isfinite(ns))
                    c.periodNs = ns;
            }
            catch (const std::exception&) {
            }
        }
        // a frequency in MHz (the internal oscillators: MachXO2 OSCH NOM_FREQ "2.08")
        if (const auto* f = net.findAttr("OPENCDC_CLOCK_FREQ"); f && !c.periodNs) {
            std::string v = f->value;
            std::erase(v, '"');
            try {
                const double mhz = std::stod(v);
                if (mhz > 0 && std::isfinite(mhz))
                    c.periodNs = 1000.0 / mhz;
            }
            catch (const std::exception&) {
            }
        }
        // one clock source behind several instances (the JTAG TCK of every BSCANE2): the
        // first instance's clock, the others' names as aliases
        std::string sharedKey;
        if (const auto* sh = net.findAttr("OPENCDC_CLOCK_SHARED")) {
            sharedKey = sh->value;
            std::erase(sharedKey, '"');
            if (const auto it = sharedBlackBox_.find(sharedKey); !sharedKey.empty() && it != sharedBlackBox_.end()) {
                Clock& first = model_->clocks[it->second.index()];
                if (first.name != c.name && std::ranges::find(first.aliases, c.name) == first.aliases.end())
                    first.aliases.push_back(c.name);
                addBlackBoxClockSource(first, driver);
                blackBox_.emplace(b, it->second);
                return it->second;
            }
        }
        const ClockId id = addClock(std::move(c));
        blackBox_.emplace(b, id);
        if (!sharedKey.empty())
            sharedBlackBox_.emplace(sharedKey, id);
        return id;
    }

    /// The constant value of an input port of the instance (its bits traced
    /// to constants in the instantiating modules); nullopt when not constant.
    std::optional<std::uint64_t> constantPort(ir::InstanceId inst, std::string_view port) const {
        const ir::ModuleBody& b = view_.bodyOf(inst);
        for (const auto& p : b.ports) {
            if (p.name != port)
                continue;
            const auto w = b.net(p.net).width;
            if (w == 0 || w > 64)
                return std::nullopt;
            std::uint64_t v = 0;
            for (std::uint32_t i = 0; i < w; ++i) {
                const Driver drv = driverOf(BitRef{inst, p.net, i});
                if (drv.kind != DriverKind::Constant || (drv.constant != ir::Logic::L0 && drv.constant != ir::Logic::L1))
                    return std::nullopt;
                if (drv.constant == ir::Logic::L1)
                    v |= std::uint64_t{1} << i;
            }
            return v;
        }
        return std::nullopt;
    }

    ClockId dividerClock(const Driver& d, int depth, std::optional<double> ratioOverride = std::nullopt) {
        if (auto it = divider_.find(d.bit); it != divider_.end())
            return it->second;
        Clock c;
        c.name = view_.name(d.bit);
        c.kind = ClockKind::Divider;
        c.source = d.bit;
        c.sourceName = c.name;
        c.definedAt = netLoc(d.bit);
        // Built-in clock generator models (MMCM/PLL) describe their outputs:
        // the period relative to the input clock, the input period from the
        // instance parameters, and the output pin name.
        const ir::Net& net = view_.bodyOf(d.bit.inst).net(d.bit.net);
        auto attrNumber = [&](std::string_view key, bool exact = false) -> std::optional<double> {
            const auto* a = net.findAttr(key);
            if (!a)
                return std::nullopt;
            std::string v = a->value;
            if (!exact)
                std::erase(v, '"');
            else if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
                v = v.substr(1, v.size() - 2);
            try {
                std::size_t used = 0;
                const double x = std::stod(v, &used);
                const bool validTail = !exact || v.find_first_not_of(" \t\r\n", used) == std::string::npos;
                return used > 0 && validTail && std::isfinite(x) ? std::optional(x) : std::nullopt;
            }
            catch (const std::exception&) {
                return std::nullopt;
            }
        };
        // frequencies as written on Intel/Gowin PLLs: "200.000000 MHz", "100" (MHz); a data rate
        // "1250 Mbps" (a transceiver's); from a list "unused,125.0 MHz" the element that
        // <key>_INDEX selects
        auto attrFrequencyMHz = [&](std::string_view key) -> std::optional<double> {
            const auto* a = net.findAttr(key);
            if (!a)
                return std::nullopt;
            std::string v = a->value;
            std::erase(v, '"');
            if (const auto index = attrNumber(std::string(key) + "_INDEX")) {
                std::vector<std::string> items;
                for (std::size_t from = 0; from <= v.size();) {
                    const auto comma = v.find(',', from);
                    items.push_back(v.substr(from, comma == std::string::npos ? std::string::npos : comma - from));
                    from = comma == std::string::npos ? v.size() + 1 : comma + 1;
                }
                const auto k = static_cast<std::size_t>(*index);
                if (*index < 0 || k >= items.size())
                    return std::nullopt;
                v = items[k];
            }
            try {
                std::size_t used = 0;
                double x = std::stod(v, &used);
                std::string unit = v.substr(used);
                std::erase_if(unit, [](unsigned char ch) { return std::isspace(ch) != 0; });
                std::ranges::transform(unit, unit.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                if (unit == "ghz")
                    x *= 1000.0;
                else if (unit == "khz")
                    x /= 1000.0;
                else if (unit == "hz")
                    x /= 1e6;
                else if (unit == "gbps")
                    x *= 1000.0;
                else if (!unit.empty() && unit != "mhz" && unit != "mbps")
                    return std::nullopt;
                return x > 0 && std::isfinite(x) ? std::optional(x) : std::nullopt;
            }
            catch (const std::exception&) {
                return std::nullopt;
            }
        };
        auto ratio = ratioOverride ? ratioOverride : attrNumber("OPENCDC_CLOCK_RATIO");
        auto inPeriod = attrNumber("OPENCDC_CLOCK_INPUT_PERIOD");
        if (const auto fin = attrFrequencyMHz("OPENCDC_CLOCK_FREQ_IN")) {
            if (auto fout = attrFrequencyMHz("OPENCDC_CLOCK_FREQ_OUT"); fout && !ratio) {
                // a word clock: the data rate over the word width
                if (const auto div = attrNumber("OPENCDC_CLOCK_FREQ_OUT_DIVIDE"); div && *div > 0)
                    *fout /= *div;
                ratio = *fin / *fout;
            }
            if (!inPeriod)
                inPeriod = 1000.0 / *fin;
        }
        if (const auto* pin = net.findAttr("OPENCDC_CLOCK_PIN"); pin && c.name.size() >= net.name.size()) {
            std::string v = pin->value;
            std::erase(v, '"');
            c.name = c.name.substr(0, c.name.size() - net.name.size()) + v;
            // Vivado's name: the net on the output pin in the instantiating module
            const auto& d0 = view_.design();
            const auto& node = d0.instance(d.bit.inst);
            if (node.parent.valid()) {
                const auto& pb = d0.body(d0.instance(node.parent).body);
                if (node.childIndex < pb.children.size())
                    for (const auto& pbind : pb.children[node.childIndex].ports)
                        if (pbind.port == v && pbind.actual.chunks().size() == 1 && !pbind.actual.chunks()[0].isConst()) {
                            const std::string& local = pb.net(pbind.actual.chunks()[0].net).name;
                            if (!local.empty())
                                c.aliases.push_back(local);
                        }
            }
        }
        // Quartus' name of the clock (derive_pll_clocks): the instance path below the top
        // with '|' separators, then the model's suffix ("general[0].gpll~PLL_OUTPUT_COUNTER|divclk")
        // (several, separated by ';': the names differ between Quartus versions and families)
        if (const auto* qs = net.findAttr("OPENCDC_CLOCK_QUARTUS_SUFFIX")) {
            std::string all = qs->value;
            std::erase(all, '"');
            const auto& path = view_.design().instance(d.bit.inst).hierPath;
            const auto dot = path.find('.');
            std::size_t from = 0;
            while (dot != std::string::npos && from <= all.size()) {
                const auto semi = all.find(';', from);
                const std::string v = all.substr(from, semi == std::string::npos ? std::string::npos : semi - from);
                from = semi == std::string::npos ? all.size() + 1 : semi + 1;
                if (v.empty())
                    continue;
                std::string q = path.substr(dot + 1);
                std::ranges::replace(q, '.', '|');
                q += "|" + v;
                if (std::ranges::find(c.aliases, q) == c.aliases.end())
                    c.aliases.push_back(q);
            }
        }
        // further names (an IP's own clock net, e.g. the memory interface's clk_pll_i)
        if (const auto* al = net.findAttr("OPENCDC_CLOCK_ALIAS")) {
            std::string v = al->value;
            std::erase(v, '"');
            if (!v.empty() && std::ranges::find(c.aliases, v) == c.aliases.end())
                c.aliases.push_back(v);
        }
        // a period fixed by an IP configuration, whatever the input clock
        const auto fixedPeriod = attrNumber("OPENCDC_CLOCK_PERIOD");
        if (fixedPeriod && *fixedPeriod > 0)
            c.periodNs = *fixedPeriod;
        std::optional<VendorWaveform> waveform;
        if (net.findAttr("OPENCDC_CLOCK_PHASE_PS") || net.findAttr("OPENCDC_CLOCK_DUTY_PERCENT")) {
            const auto phase = attrNumber("OPENCDC_CLOCK_PHASE_PS", true);
            const auto duty = attrNumber("OPENCDC_CLOCK_DUTY_PERCENT", true);
            if (phase && duty && *duty > 0 && *duty < 100) {
                waveform = VendorWaveform{*phase / 1000.0, *duty / 100.0};
            }
            else {
                c.masterTimingIssue = MasterTimingIssue::VendorWaveform;
                sink_.report({"CLK-VENDOR-WAVEFORM", Severity::Warning,
                              "clock '" + c.name + "' requires a numeric phase shift in ps and a duty cycle between "
                              "0 and 100 percent to establish its waveform", c.definedAt, {}});
            }
        }
        const ClockId id = addClock(std::move(c));
        divider_.emplace(d.bit, id); // before tracing the master: breaks self-clocking loops
        markAsyncRegisterClock(id, std::span{&d.bit, 1});
        if (ratio && *ratio > 0 && !(fixedPeriod && *fixedPeriod > 0)) {
            ratio_[id.value] = {*ratio, inPeriod && *inPeriod > 0 ? *inPeriod : 0.0, nullptr, false, waveform};
            model_->clocks[id.index()].modeledDividerRatio = ratio;
        }

        const auto& reg = view_.bodyOf(d.bit.inst).registers.at(d.index);
        const auto clkBit = view_.bitOf(d.bit.inst, reg.clock.signal, 0);
        const Trace m = clkBit ? trace(*clkBit, depth + 1)
                               : constantClock(graph::DesignView::constBit(reg.clock.signal, 0));
        if (const auto source = singleCaptureSource(m); source && source->first != id) {
            model_->clocks[id.index()].master = source->first;
            if (const auto rule = ratio_.find(id.value); rule != ratio_.end() && rule->second.vendorWaveform)
                rule->second.sourceInverted = source->second != (reg.clock.edge == Edge::Neg);
            return id;
        }
        // Preserve the modeled domain and any nominal period for reporting, but
        // prevent downstream constraints from treating that period as verified.
        auto& divided = model_->clocks[id.index()];
        if (divided.masterTimingKnown())
            divided.masterTimingIssue = MasterTimingIssue::UnresolvedSource;
        // A configured nominal input period cannot select a branch of a composite clock.
        if (!m.sources.empty())
            ratio_.erase(id.value);
        if (m.status == ClockStatus::Resolved && m.sources.size() > 1) {
            ambiguousDividers_.insert(id.value);
            std::string edges;
            for (const auto& [source, inverted] : m.sources) {
                if (!edges.empty())
                    edges += ", ";
                edges += "'" + model_->clock(source).name + "'";
                edges += ((reg.clock.edge == Edge::Pos) != inverted) ? " (posedge)" : " (negedge)";
            }
            sink_.report({"CLK-DIVIDE-AMBIGUOUS", Severity::Warning,
                          "divider clock '" + view_.name(d.bit) +
                              "': the clock of its register has multiple possible source edges: " + edges,
                          reg.origin, {}});
        }
        else {
            sink_.report({"CLK-UNRESOLVED", Severity::Warning,
                          "divider clock '" + view_.name(d.bit) + "': the clock of its register could not be traced" +
                              (m.reason.empty() ? "" : " (" + m.reason + ")"),
                          reg.origin, {}});
        }
        return id;
    }

    void markAsyncRegisterClock(ClockId id, std::span<const BitRef> sources) {
        for (const auto& bit : sources) {
            const auto controlled = constantLevels_.asynchronousRegisterClock(bit);
            if (!controlled)
                continue;
            auto& clock = model_->clocks[id.index()];
            clock.masterTimingIssue = MasterTimingIssue::AsyncRegister;
            if (clock.periodNs)
                clock.periodBasis = "configured nominal period with asynchronous register control";
            sink_.report({"CLK-ASYNC-DIVIDER-CONTROL", Severity::Warning,
                          "clock '" + clock.name + "' can change when an asynchronous control updates register '" +
                              view_.name(*controlled) + "'. Its master timing is unverified.",
                          netLoc(*controlled), {}});
            return;
        }
    }

    // ------------------------------------------------------------------
    // Tracing
    // ------------------------------------------------------------------

    bool isConstraintSource(const BitRef& b) const { return model_->declaredClockSources.contains(b); }

    Driver driverOf(const BitRef& b) const {
        return view_.driver(b, [this](const BitRef& x) { return isConstraintSource(x); });
    }

    struct Input {
        std::optional<BitRef> bit;
        Logic constant = Logic::X;
    };
    Input input(const BitRef& at, const SigSpec& sig, std::uint32_t index) const {
        Input in;
        in.bit = view_.bitOf(at.inst, sig, index);
        if (!in.bit)
            in.constant = graph::DesignView::constBit(sig, index);
        return in;
    }

    Input fixedInput(Input in) const {
        if (in.bit) {
            if (const auto value = constantLevels_.value(*in.bit))
                return {std::nullopt, *value};
        }
        return in;
    }

    std::optional<Logic> fixedLevel(const BitRef& at, const SigSpec& signal, std::uint32_t bit) {
        const Input in = fixedInput(input(at, signal, bit));
        return in.bit ? std::nullopt : std::optional(in.constant);
    }

    struct MuxInputs {
        Input low;
        Input high;
        Input select;

        const Input& selected() const {
            return select.constant == Logic::L1 ? high : low;
        }

        bool followsSelect() const {
            return !low.bit && !high.bit && isBinary(low.constant) && isBinary(high.constant) &&
                   low.constant != high.constant;
        }
    };

    MuxInputs muxInputs(const Driver& d, const Cell& c) {
        return {
            fixedInput(input(d.bit, c.inputs[0], d.bit.bit)),
            fixedInput(input(d.bit, c.inputs[1], d.bit.bit)),
            fixedInput(input(d.bit, c.inputs[2], 0)),
        };
    }

    struct ForwardedClock {
        BitRef bit;
        bool inverted = false;
    };

    struct ClockReduction {
        std::vector<BitRef> inputs;
        bool inverted = false;
        bool parity = false;
    };

    struct ClockMask {
        BitRef clock;
        std::vector<BitRef> controls;
        std::optional<Edge> inactiveEdge;
        bool inverted = false;
    };

    struct ReducedClockOperand {
        ClockReduction reduction;
        Logic constant = Logic::X;
    };

    using ReductionDrivers = std::unordered_set<BitRef, BitRefHash>;

    std::optional<ReducedClockOperand> reduceClockOperand(InstanceId inst, const SigSpec& sig,
                                                         CellKind gate) const {
        const auto blocking = blockingLevel(gate);
        ClockReduction reduction;
        reduction.parity = gate == CellKind::Xor;
        bool nonBinary = false;
        for (const auto& chunk : sig.chunks()) {
            for (std::uint32_t bit = 0; bit < chunk.width; ++bit) {
                if (bit % 256 == 0)
                    cancel_.checkpoint();
                const Input in = chunk.isConst() ? Input{std::nullopt, chunk.constant[bit]}
                                                 : fixedInput({BitRef{inst, chunk.net, chunk.offset + bit}});
                if (in.bit)
                    reduction.inputs.push_back(*in.bit);
                else if (blocking == in.constant)
                    return ReducedClockOperand{{}, in.constant};
                else if (!isBinary(in.constant))
                    nonBinary = true;
                else if (reduction.parity)
                    reduction.inverted ^= in.constant == Logic::L1;
            }
        }
        if (nonBinary)
            return std::nullopt;
        if (reduction.inputs.size() > 1) {
            ReductionDrivers drivers;
            const auto repeated = std::erase_if(reduction.inputs, [&](const BitRef& bit) {
                return !drivers.insert(driverOf(bit).bit).second;
            });
            // A repeated XOR operand cannot be canceled in four-state logic.
            if (reduction.parity && repeated)
                return std::nullopt;
        }
        const Logic constant = gate == CellKind::And || reduction.inverted ? Logic::L1 : Logic::L0;
        return ReducedClockOperand{std::move(reduction), constant};
    }

    std::optional<ClockReduction> clockReduction(const Driver& d, const Cell& c) const {
        if (!graph::isLogicalOrReduction(scalarGateKind(c)))
            return std::nullopt;
        if (c.kind == CellKind::LogicAnd || c.kind == CellKind::LogicOr) {
            auto a = reduceClockOperand(d.bit.inst, c.inputs[0], CellKind::Or);
            auto b = reduceClockOperand(d.bit.inst, c.inputs[1], CellKind::Or);
            if (!a || !b)
                return std::nullopt;
            auto& left = a->reduction.inputs;
            auto& right = b->reduction.inputs;
            if (left.empty() || right.empty()) {
                const auto neutral = c.kind == CellKind::LogicAnd ? Logic::L1 : Logic::L0;
                if (left.empty() && a->constant == neutral && !right.empty())
                    return std::move(b->reduction);
                if (right.empty() && b->constant == neutral && !left.empty())
                    return std::move(a->reduction);
                return std::nullopt;
            }
            ReductionDrivers drivers;
            for (const auto& bit : left)
                drivers.insert(driverOf(bit).bit);
            const auto leftSize = left.size();
            for (const auto& bit : right)
                if (drivers.insert(driverOf(bit).bit).second)
                    left.push_back(bit);
            // Each vector operand is an OR. For logical AND a smaller OR
            // absorbs a superset; those extra inputs cannot gate the clock.
            if (c.kind == CellKind::LogicAnd) {
                if (left.size() == right.size())
                    left.resize(leftSize);
                else if (left.size() == leftSize)
                    return std::move(b->reduction);
            }
            return std::move(a->reduction);
        }
        const auto gate = c.kind == CellKind::ReduceAnd ? CellKind::And
                         : c.kind == CellKind::ReduceXor ? CellKind::Xor
                                                        : CellKind::Or;
        if (auto reduced = reduceClockOperand(d.bit.inst, c.inputs[0], gate);
            reduced && !reduced->reduction.inputs.empty()) {
            reduced->reduction.inverted ^= c.kind == CellKind::LogicNot;
            return std::move(reduced->reduction);
        }
        return std::nullopt;
    }

    std::optional<ForwardedClock> forwardedClockInput(const Driver& d) const {
        if (const auto forwarded = constantLevels_.forwardedBit(d))
            return ForwardedClock{forwarded->first, forwarded->second};
        if (d.kind == DriverKind::Cell)
            if (const auto reduction = clockReduction(d, view_.bodyOf(d.bit.inst).cells[d.index]);
                reduction && reduction->inputs.size() == 1)
                return ForwardedClock{reduction->inputs.front(), reduction->inverted};
        return std::nullopt;
    }

    std::optional<ForwardedClock> forwardedClockLeaf(BitRef bit) const {
        bool inverted = false;
        for (int step = 0; step < 64; ++step) {
            cancel_.checkpoint();
            const auto driver = driverOf(bit);
            if (driver.kind == DriverKind::Loop)
                break;
            const auto next = forwardedClockInput(driver);
            if (!next)
                return ForwardedClock{driver.bit, inverted};
            inverted = inverted != next->inverted;
            bit = next->bit;
        }
        return std::nullopt;
    }

    std::optional<BitRef> complementaryDataSource(const MuxInputs& mux) const {
        if (!mux.low.bit || !mux.high.bit)
            return std::nullopt;
        const auto low = forwardedClockLeaf(*mux.low.bit);
        const auto high = forwardedClockLeaf(*mux.high.bit);
        if (low && high && low->bit == high->bit && low->inverted != high->inverted)
            return low->bit;
        return std::nullopt;
    }

    void collectKnownRoots() {
        // Bits that clock registers through proven forwarding are certainly
        // clocks; they disambiguate gating logic later.
        const auto& d = view_.design();
        std::unordered_set<BitRef, BitRefHash> checked;
        for (std::size_t i = 0; i < d.instances.size(); ++i) {
            cancel_.checkpoint();
            const InstanceId inst{static_cast<std::uint32_t>(i)};
            for (const auto& r : view_.bodyOf(inst).registers) {
                auto b = view_.bitOf(inst, r.clock.signal, 0);
                if (b && !checked.insert(*b).second)
                    continue;
                for (int step = 0; b && step < 64; ++step) {
                    const Driver drv = driverOf(*b);
                    if (drv.kind == DriverKind::PrimaryInput || drv.kind == DriverKind::UnresolvedInstance) {
                        knownRoots_.insert(drv.bit);
                        break;
                    }
                    const auto next = forwardedClockInput(drv);
                    b = next ? std::optional(next->bit) : std::nullopt;
                }
            }
        }
    }

    /// How clock-like a signal is, without creating clocks:
    /// 3 = known clock, 2 = input named like a clock, 1 = other input, 0 = data.
    int score(const BitRef& b, int depth) {
        if (depth > 16)
            return 0;
        const Driver d = driverOf(b);
        if (d.kind == DriverKind::Undriven && isConstraintSource(d.bit))
            return 3;
        switch (d.kind) {
            case DriverKind::PrimaryInput:
                if (knownRoots_.contains(d.bit))
                    return 3;
                return looksLikeClockName(view_.bodyOf(d.bit.inst).net(d.bit.net).name) ? 2 : 1;
            case DriverKind::UnresolvedInstance: return knownRoots_.contains(d.bit) ? 3 : 1;
            case DriverKind::Register: return divider_.contains(d.bit) ? 3 : 0;
            case DriverKind::Cell: {
                if (const auto value = constantLevels_.value(d); value && isBinary(*value))
                    return 0;
                const Cell& c = view_.bodyOf(d.bit.inst).cells[d.index];
                int best = 0;
                if (graph::isLogicalOrReduction(scalarGateKind(c))) {
                    if (const auto reduction = clockReduction(d, c)) {
                        for (const auto& bit : reduction->inputs) {
                            best = std::max(best, score(bit, depth + 1));
                            if (best == 3)
                                break;
                        }
                    }
                    else {
                        // An unresolved reduction can still carry clock
                        // evidence. Keep outer gates from choosing an enable.
                        for (const auto& input : c.inputs)
                            for (const auto& chunk : input.chunks())
                                if (!chunk.isConst())
                                    for (std::uint32_t bit = 0; bit < chunk.width; ++bit) {
                                        if (bit % 256 == 0)
                                            cancel_.checkpoint();
                                        best = std::max(best, score({d.bit.inst, chunk.net, chunk.offset + bit}, depth + 1));
                                        if (best == 3)
                                            return best;
                                    }
                    }
                    return best;
                }
                switch (scalarGateKind(c)) {
                    case CellKind::Not:
                    case CellKind::ToTwoState:
                    case CellKind::And:
                    case CellKind::Or:
                    case CellKind::Xor:
                    case CellKind::Xnor:
                        for (std::size_t k = 0; k < c.inputs.size() && k < 2; ++k)
                            if (auto in = view_.bitOf(d.bit.inst, c.inputs[k], d.bit.bit))
                                best = std::max(best, score(*in, depth + 1));
                        return best;
                    case CellKind::Mux: {
                        if (const auto forwarded = constantLevels_.staticDdrClock(d))
                            return score(forwarded->first, depth + 1);
                        const auto mux = muxInputs(d, c);
                        const auto inputScore = [&](const Input& in) {
                            return in.bit ? score(*in.bit, depth + 1) : 0;
                        };
                        if (!mux.select.bit)
                            return isBinary(mux.select.constant) ? inputScore(mux.selected()) : 0;
                        if (mux.followsSelect())
                            return inputScore(mux.select);
                        const int dataScore = std::max(inputScore(mux.low), inputScore(mux.high));
                        return complementaryDataSource(mux) ? std::max(dataScore, inputScore(mux.select)) : dataScore;
                    }
                    case CellKind::DynSelect:
                    case CellKind::DynInsert:
                        if (const auto forwarded = constantLevels_.forwardedBit(d))
                            return score(forwarded->first, depth + 1);
                        return 0;
                    case CellKind::LogicNot:
                        if (c.inputs[0].width() == 1)
                            if (auto in = view_.bitOf(d.bit.inst, c.inputs[0], 0))
                                return score(*in, depth + 1);
                        return 0;
                    default: return 0;
                }
            }
            default: return 0;
        }
    }

    Trace trace(const BitRef& b, int depth) {
        cancel_.checkpoint();
        if (auto it = memo_.find(b); it != memo_.end())
            return it->second;
        if (depth > 256)
            return unresolved("clock path deeper than 256 levels at '" + view_.name(b) + "'");
        if (!inProgress_.insert(b).second)
            return unresolved("combinational loop on the clock path at '" + view_.name(b) + "'");

        Trace t;
        const Driver d = driverOf(b);
        if (d.kind == DriverKind::Undriven && isConstraintSource(d.bit)) {
            if (const auto issue = declaredSourceIssues_.find(d.bit); issue != declaredSourceIssues_.end()) {
                t = declaredSourceTrace(issue->second);
            }
            else {
                for (const ClockId id : model_->declaredClockSources.at(d.bit))
                    t.sources.emplace_back(id, false);
                t.status = ClockStatus::Resolved;
            }
        }
        else {
            switch (d.kind) {
                case DriverKind::PrimaryInput:
                    t.sources.emplace_back(primaryClock(d.bit), false);
                    t.status = ClockStatus::Resolved;
                    break;
                case DriverKind::UnresolvedInstance:
                    t.sources.emplace_back(blackBoxClock(d), false);
                    t.status = ClockStatus::Resolved;
                    break;
                case DriverKind::Constant:
                    if (const auto level = constantLevels_.value(b))
                        t = constantClock(*level);
                    else
                        t = unresolved("clock reaches an unverified vendor-model output at '" +
                                       view_.name(d.bit) + "'");
                    break;
                case DriverKind::Undriven: {
                    // an unconnected clock input of a vendor primitive: that interface of
                    // the primitive is not used (MiSTer leaves the HPS bridges fpga2hps,
                    // hps2fpga and f2sdram ports 3..5 without a clock)
                    const ir::ModuleBody& body = view_.bodyOf(d.bit.inst);
                    const auto port = std::ranges::find_if(body.ports, [&](const ir::Port& p) {
                        return p.net == d.bit.net && p.dir == ir::PortDir::In;
                    });
                    if (body.vendorModel && port != body.ports.end()) {
                        t = unresolved("clock input '" + port->name + "' of '" +
                                       view_.design().instance(d.bit.inst).hierPath + "' (vendor primitive " +
                                       body.name + ") is not connected: the interface it clocks is not used");
                        unusedInterface_.insert(t.reason);
                    }
                    else
                        t = unresolved("clock net '" + view_.name(d.bit) + "' is undriven");
                    break;
                }
                case DriverKind::Loop: t = unresolved("alias loop at '" + view_.name(d.bit) + "'"); break;
                case DriverKind::Latch:
                    t = unresolved("clock is driven by latch output '" + view_.name(d.bit) + "'");
                    break;
                case DriverKind::Register: {
                    // a divider whose ratio is a port of the model (BUFG_GT: DIV + 1):
                    // DIV = 0 passes the input clock through
                    const auto& body = view_.bodyOf(d.bit.inst);
                    const ir::Net& qn = body.net(d.bit.net);
                    const auto& reg = body.registers.at(d.index);
                    if (const auto* rp = qn.findAttr("OPENCDC_CLOCK_DIVIDE_PORT")) {
                        std::string port = rp->value;
                        std::erase(port, '"');
                        const auto v = constantPort(d.bit.inst, port);
                        if (v && *v == 0) {
                            t = traceInput(input(d.bit, reg.clock.signal, 0), depth);
                            break;
                        }
                        if (!v) {
                            sink_.report({"CLK-DIVIDE-UNKNOWN", Severity::Warning,
                                          "clock divider '" + view_.name(d.bit) + "': port " + port +
                                              " is not a constant; the divided clock has no period",
                                          reg.origin, {}});
                            t.sources.emplace_back(dividerClock(d, depth, 0.0), false);
                        }
                        else {
                            t.sources.emplace_back(dividerClock(d, depth, static_cast<double>(*v + 1)), false);
                        }
                        t.status = ClockStatus::Resolved;
                        break;
                    }
                    if (!body.vendorModel && !qn.findAttr("OPENCDC_CLOCK_PERIOD")) {
                        const auto level = [&](const SigSpec& signal, std::uint32_t bit) {
                            return fixedLevel(d.bit, signal, bit);
                        };
                        if (const auto clockLevel = level(reg.clock.signal, 0); clockLevel && isBinary(*clockLevel)) {
                            if (const auto value = constantLevels_.value(d)) {
                                t = constantClock(*value);
                                t.reason += " by stopped register '" + view_.name(d.bit) + "'";
                            }
                            else if (!asyncControlsInactive(reg, level))
                                t = unresolved("stopped register '" + view_.name(d.bit) +
                                               "' can change through an asynchronous control");
                            else
                                t = unresolved("stopped register '" + view_.name(d.bit) +
                                               "' has no known binary power-up level");
                            break;
                        }
                        if (qn.init)
                            if (const auto value = constantLevels_.value(d)) {
                                t = constantClock(*value);
                                t.reason += " because register '" + view_.name(d.bit) + "' holds its power-up value";
                                break;
                            }
                    }
                    t.sources.emplace_back(dividerClock(d, depth), false);
                    t.status = ClockStatus::Resolved;
                    break;
                }
                case DriverKind::Cell: t = traceCell(d, b, depth); break;
            }
        }
        inProgress_.erase(b);
        memo_.emplace(b, t);
        return t;
    }

    /// The register whose output `b` is, directly or through one NOT: (driver, inverted).
    std::optional<std::pair<Driver, bool>> registerBehind(const BitRef& b) const {
        Driver d = driverOf(b);
        bool inverted = false;
        if (d.kind == DriverKind::Cell) {
            const Cell& c = view_.bodyOf(d.bit.inst).cells[d.index];
            if (c.kind != CellKind::Not)
                return std::nullopt;
            const auto in = view_.bitOf(d.bit.inst, c.inputs[0], d.bit.bit);
            if (!in)
                return std::nullopt;
            d = driverOf(*in);
            inverted = true;
        }
        if (d.kind != DriverKind::Register)
            return std::nullopt;
        return std::pair{d, inverted};
    }

    /// Two registers clocked by the same bit (after aliases), on the same edge.
    bool sameRegisterClock(const Driver& x, const Driver& y) const {
        const auto& rx = view_.bodyOf(x.bit.inst).registers.at(x.index);
        const auto& ry = view_.bodyOf(y.bit.inst).registers.at(y.index);
        if (rx.clock.edge != ry.clock.edge)
            return false;
        const auto cx = view_.bitOf(x.bit.inst, rx.clock.signal, 0);
        const auto cy = view_.bitOf(y.bit.inst, ry.clock.signal, 0);
        if (!cx || !cy)
            return false;
        const Driver dx = driverOf(*cx);
        const Driver dy = driverOf(*cy);
        return dx.kind == dy.kind && dx.bit == dy.bit;
    }

    Trace traceInput(const Input& in, int depth) {
        if (!in.bit)
            return constantClock(in.constant);
        return trace(*in.bit, depth + 1);
    }

    std::optional<Trace> traceParity(std::span<const BitRef> inputs, int depth) {
        std::optional<Trace> result;
        std::vector<BitRef> controls;
        for (const auto& bit : inputs) {
            cancel_.checkpoint();
            if (score(bit, 0) < 2) {
                controls.push_back(bit);
                continue;
            }
            auto branch = trace(bit, depth + 1);
            if (result) {
                mergeClockBranches(*result, branch);
                result->muxed = true;
            }
            else
                result = std::move(branch);
        }
        if (!result)
            return std::nullopt;
        result->dynamicPolarity = true;
        result->physicalMux = {};
        if (!controls.empty()) {
            result->gated = true;
            result->gating.insert(result->gating.end(), controls.begin(), controls.end());
        }
        const auto originalSize = result->sources.size();
        for (std::size_t i = 0; i < originalSize; ++i) {
            const auto [id, inverted] = result->sources[i];
            addClockBranch(*result, {id, !inverted});
        }
        return result;
    }

    std::pair<ClockId, bool> gateSource(std::pair<ClockId, bool> source) const {
        auto it = gateSources_.find(source.first.value);
        while (it != gateSources_.end()) {
            source = {it->second.first, source.second != it->second.second};
            it = gateSources_.find(source.first.value);
        }
        return source;
    }

    void mergeClockBranches(Trace& trace, const Trace& branch) const {
        // An unverified gate keeps its own capture domain. Its source polarity
        // still matters when a selector combines paths from the same clock.
        if (!trace.dynamicPolarity && !branch.dynamicPolarity && !gateSources_.empty()) {
            for (const auto& source : branch.sources) {
                const auto [clock, inverted] = gateSource(source);
                if (std::ranges::any_of(trace.sources, [&](const auto& prior) {
                        return gateSource(prior) == std::pair{clock, !inverted};
                    })) {
                    trace.dynamicPolarity = true;
                    break;
                }
            }
        }
        mergeTraces(trace, branch);
    }

    bool gateControlStableDuringActiveLevel(const BitRef& control, const std::pair<ClockId, bool>& master,
                                             Edge inactiveEdge, int depth) {
        const auto leaf = forwardedClockLeaf(control);
        if (!leaf)
            return false;
        const auto driver = driverOf(leaf->bit);
        const auto sameMaster = [&](std::optional<BitRef> pin) -> std::optional<bool> {
            if (!pin)
                return std::nullopt;
            const auto source = singleCaptureSource(trace(*pin, depth + 1));
            if (!source || source->first != master.first)
                return std::nullopt;
            return source->second != master.second;
        };
        if (driver.kind == DriverKind::Register) {
            if (constantLevels_.asynchronousRegisterClock(control))
                return false;
            const auto& reg = view_.bodyOf(driver.bit.inst).registers.at(driver.index);
            const auto inverted = sameMaster(view_.bitOf(driver.bit.inst, reg.clock.signal, 0));
            return inverted && ((reg.clock.edge == inactiveEdge) != *inverted);
        }
        if (driver.kind != DriverKind::Latch)
            return false;
        const auto& latch = view_.bodyOf(driver.bit.inst).latches.at(driver.index);
        std::uint32_t offset = 0;
        while (offset < latch.q.width() && view_.bitOf(driver.bit.inst, latch.q, offset) != driver.bit)
            ++offset;
        const auto next = view_.bitOf(driver.bit.inst, latch.d, offset);
        if (!next)
            return false;
        const auto update = driverOf(*next);
        if (update.kind != DriverKind::Cell)
            return false;
        const auto& mux = view_.bodyOf(update.bit.inst).cells.at(update.index);
        if (mux.kind != CellKind::Mux)
            return false;
        const auto holds = [&](std::size_t arm) {
            const auto bit = view_.bitOf(update.bit.inst, mux.inputs[arm], update.bit.bit);
            return bit && driverOf(*bit).bit == driver.bit;
        };
        const bool holdsLow = holds(0);
        const bool holdsHigh = holds(1);
        if (holdsLow == holdsHigh)
            return false;
        const auto inverted = sameMaster(view_.bitOf(update.bit.inst, mux.inputs[2], 0));
        return inverted && ((holdsLow != *inverted) == (inactiveEdge == Edge::Pos));
    }

    std::optional<BitRef> unverifiedGateControl(const Driver& driver, const ClockMask& mask,
                                               const Trace& traced, int depth, bool declared = false) {
        const auto source = singleCaptureSource(traced);
        if (!source || view_.bodyOf(driver.bit.inst).vendorModel)
            return std::nullopt;
        const auto unsafe = std::ranges::find_if(mask.controls, [&](const BitRef& control) {
            const auto kind = view_.driver(control).kind;
            // An inferred gate already passes these controls to dependency analysis.
            return (declared || (kind != DriverKind::Undriven && kind != DriverKind::Loop)) &&
                kind != DriverKind::Constant &&
                (!mask.inactiveEdge || !gateControlStableDuringActiveLevel(control, *source,
                                                                           *mask.inactiveEdge, depth));
        });
        return unsafe == mask.controls.end() ? std::nullopt : std::optional(*unsafe);
    }

    void reportUnverifiedGate(ClockId id, const Driver& driver, const BitRef& control) {
        const auto& domain = model_->clock(id);
        sink_.report({"CLK-GATE-EDGE", Severity::Warning,
                      "clock gate '" + domain.name + "' has unverified enable timing for '" +
                          view_.name(control) + "'. The gate can introduce edges between master clock edges.",
                      view_.bodyOf(driver.bit.inst).cells[driver.index].origin, {}});
    }

    Trace traceClockMask(const Driver& driver, const BitRef& observed, const ClockMask& mask, int depth) {
        auto traced = trace(mask.clock, depth + 1);
        traced.gated = true;
        traced.gating.insert(traced.gating.end(), mask.controls.begin(), mask.controls.end());
        const auto unsafe = unverifiedGateControl(driver, mask, traced, depth);
        if (!unsafe)
            return withPolarity(std::move(traced), mask.inverted);
        const auto [source, inverted] = *singleCaptureSource(traced);
        const auto [entry, added] = gateClocks_.try_emplace(driver.bit);
        if (added) {
            Clock gate;
            gate.name = view_.name(observed);
            gate.kind = ClockKind::Gated;
            gate.source = observed;
            gate.sourceName = gate.name;
            gate.master = source;
            gate.masterTimingIssue = MasterTimingIssue::GateControl;
            gate.definedAt = view_.bodyOf(driver.bit.inst).cells[driver.index].origin;
            entry->second = addClock(std::move(gate));
            gateSources_.emplace(entry->second.value, std::pair{source, inverted != mask.inverted});
            reportUnverifiedGate(entry->second, driver, *unsafe);
        }
        traced.sources = {{entry->second, false}};
        traced.physicalMux = {};
        return traced;
    }

    std::optional<ClockMask> reductionMask(CellKind kind, const ClockReduction& reduction) {
        std::optional<BitRef> clock;
        for (const auto& bit : reduction.inputs)
            if (score(bit, 0) >= 2) {
                if (clock)
                    return std::nullopt;
                clock = bit;
            }
        if (!clock)
            return std::nullopt;
        std::vector<BitRef> controls;
        for (const auto& bit : reduction.inputs)
            if (bit != *clock)
                controls.push_back(bit);
        const auto inactiveEdge = kind == CellKind::ReduceAnd ? std::optional(Edge::Neg)
            : kind == CellKind::LogicAnd ? std::nullopt : std::optional(Edge::Pos);
        return ClockMask{*clock, std::move(controls), inactiveEdge, reduction.inverted};
    }

    std::optional<ClockMask> scalarMask(const BitRef& a, const BitRef& b, int sa, int sb, CellKind kind) const {
        if (sa == sb || std::max(sa, sb) < 1 || std::min(sa, sb) >= 2)
            return std::nullopt;
        return ClockMask{sa > sb ? a : b, {sa > sb ? b : a},
                         kind == CellKind::And ? Edge::Neg : Edge::Pos};
    }

    std::optional<ClockMask> muxMask(const MuxInputs& mux) const {
        const auto& [low, high, select] = mux;
        if (!select.bit || low.bit.has_value() == high.bit.has_value())
            return std::nullopt;
        const auto blocked = low.bit ? high.constant : low.constant;
        if (!isBinary(blocked))
            return std::nullopt;
        return ClockMask{low.bit ? *low.bit : *high.bit, {*select.bit},
                         blocked == Logic::L0 ? Edge::Neg : Edge::Pos};
    }

    bool unverifiedMuxSelection(const Driver& driver, const MuxInputs& mux, bool declared = false) {
        if (!mux.low.bit || !mux.high.bit || !mux.select.bit || view_.bodyOf(driver.bit.inst).vendorModel)
            return false;
        const auto low = forwardedClockLeaf(*mux.low.bit);
        const auto high = forwardedClockLeaf(*mux.high.bit);
        if (low && high && low->bit == high->bit && low->inverted == high->inverted)
            return false;
        const auto select = view_.driver(*mux.select.bit).kind;
        return declared || (select != DriverKind::Undriven && select != DriverKind::Loop && select != DriverKind::Constant);
    }

    void reportUnverifiedMux(ClockId id, const BitRef& select, const SourceLocation& origin, bool indexed = false) {
        const auto control = indexed ? "its index changes (for example, '" + view_.name(select) + "')"
                                     : "'" + view_.name(select) + "' changes";
        sink_.report({"CLK-MUX-EDGE", Severity::Warning,
                      "clock mux '" + model_->clock(id).name + "' can introduce capture edges when " +
                          control + " between input clock edges.", origin, {}});
    }

    Trace traceMuxOutput(const Driver& driver, const BitRef& observed, const BitRef& select, Trace branches,
                         bool indexed = false) {
        const auto [entry, inserted] = muxClocks_.try_emplace(driver.bit);
        if (inserted) {
            Clock clock;
            clock.name = view_.name(observed);
            clock.kind = ClockKind::Mux;
            clock.source = observed;
            clock.sourceName = clock.name;
            clock.definedAt = view_.bodyOf(driver.bit.inst).cells[driver.index].origin;
            clock.masterTimingIssue = MasterTimingIssue::MuxSelection;
            entry->second = addClock(std::move(clock));
            reportUnverifiedMux(entry->second, select, model_->clock(entry->second).definedAt, indexed);
        }
        addClockBranch(branches, {entry->second, false});
        branches.physicalMux = entry->second;
        return branches;
    }

    Trace traceMuxSelection(const Driver& driver, const BitRef& observed, const MuxInputs& mux, Trace branches) {
        if (branches.status != ClockStatus::Resolved || branches.sources.empty() || !unverifiedMuxSelection(driver, mux))
            return branches;
        return traceMuxOutput(driver, observed, *mux.select.bit, std::move(branches));
    }

    Trace traceIndexedClock(const Driver& driver, const BitRef& observed,
                            const graph::ConstantEvaluator::IndexedChoices& choices, int depth) {
        if (choices.sourceCount() > 8192)
            return unresolved("clock selection at '" + view_.name(observed) + "' exceeds the clock branch limit");
        Trace branches;
        branches.status = ClockStatus::Constant;
        bool canSelectLow = choices.zeroFallback();
        bool canSelectHigh = false;
        const auto& indexed = choices.indexedDriver;
        const auto& cell = view_.bodyOf(indexed.bit.inst).cells[indexed.index];
        choices.visitSources([&](std::size_t armIndex, std::uint32_t bit) {
            cancel_.checkpoint();
            auto in = fixedInput(input(indexed.bit, cell.inputs[armIndex], bit));
            if (!in.bit && choices.castDataToTwoState && !isBinary(in.constant))
                in.constant = Logic::L0;
            const auto arm = traceInput(in, depth);
            if (!in.bit) {
                canSelectLow |= in.constant == Logic::L0;
                canSelectHigh |= in.constant == Logic::L1;
            }
            else if (arm.status == ClockStatus::Constant) {
                // Clock tracing can establish a stopped arm without a binary level.
                canSelectLow = canSelectHigh = true;
            }
            mergeClockBranches(branches, arm);
            return true;
        });
        if (!choices.complete) {
            const bool nonBinaryOnly = choices.addressMayBeNonBinary && !choices.addressMayBeOutOfRange;
            const std::string reason = "clock selection at '" + view_.name(observed) +
                (nonBinaryOnly ? "' can use an X/Z address" : "' can read outside its declared range");
            if (outOfRangeClockReads_.insert({indexed.bit.inst, indexed.bit.net, 0}).second)
                sink_.report({nonBinaryOnly ? "CLK-INDEX-NONBINARY" : "CLK-INDEX-OUT-OF-RANGE",
                              Severity::Warning, reason, cell.origin, {}});
            if (!choices.zeroRead) {
                branches.status = ClockStatus::Unresolved;
                branches.reason = reason;
            }
        }
        if (branches.sources.empty() && !(canSelectLow && canSelectHigh)) {
            if (branches.status == ClockStatus::Unresolved)
                return branches;
            if (canSelectLow || canSelectHigh)
                return constantClock(canSelectHigh ? Logic::L1 : Logic::L0);
            return unresolved("clock selection at '" + view_.name(observed) + "' has no traceable input edge");
        }
        if (branches.status == ClockStatus::Constant)
            branches.status = ClockStatus::Resolved; // selecting between 0 and 1 can generate an edge
        if (!choices.canSwitch() || choices.selectors.empty())
            return branches;
        branches.muxed = true;
        branches.gating.insert(branches.gating.end(), choices.selectors.begin(), choices.selectors.end());
        return traceMuxOutput(driver, observed, choices.selectors.front(), std::move(branches), true);
    }

    std::optional<ClockMask> clockMask(const Driver& driver, const Cell& cell, CellKind kind) {
        if (kind == CellKind::And || kind == CellKind::Or) {
            const auto a = fixedInput(input(driver.bit, cell.inputs[0], driver.bit.bit));
            const auto b = fixedInput(input(driver.bit, cell.inputs[1], driver.bit.bit));
            if (a.bit && b.bit)
                return scalarMask(*a.bit, *b.bit, score(*a.bit, 0), score(*b.bit, 0), kind);
            return std::nullopt;
        }
        if (kind == CellKind::Mux)
            return muxMask(muxInputs(driver, cell));
        if (const auto reduction = clockReduction(driver, cell);
            reduction && !reduction->parity && reduction->inputs.size() > 1)
            return reductionMask(cell.kind, *reduction);
        return std::nullopt;
    }

    Trace traceCell(const Driver& d, const BitRef& observed, int depth) {
        const Cell& c = view_.bodyOf(d.bit.inst).cells[d.index];
        const CellKind kind = scalarGateKind(c);
        const std::uint32_t ob = d.bit.bit;
        const std::string at = view_.name(d.bit);
        Trace t;
        if (graph::isLogicalOrReduction(kind) || graph::isEqualityComparison(kind))
            if (const auto level = constantLevels_.value(d); level && isBinary(*level))
                return constantClock(*level);
        if (const auto reduction = clockReduction(d, c)) {
            if (reduction->inputs.size() == 1)
                return withPolarity(trace(reduction->inputs.front(), depth + 1), reduction->inverted);
            if (reduction->parity) {
                if (auto parity = traceParity(reduction->inputs, depth))
                    return std::move(*parity);
            }
            else if (const auto mask = reductionMask(c.kind, *reduction))
                return traceClockMask(d, observed, *mask, depth);
        }
        switch (kind) {
            case CellKind::Not: return withPolarity(traceInput(input(d.bit, c.inputs[0], ob), depth), true);
            case CellKind::ToTwoState: {
                if (const auto choices = constantLevels_.indexedChoices(d)) {
                    if (choices->complete)
                        if (const auto source = constantLevels_.equivalentIndexedSource(d)) {
                            if (!source->bit)
                                return constantClock(source->constant);
                            return withPolarity(trace(*source->bit, depth + 1), source->inverted);
                        }
                    return traceIndexedClock(d, observed, *choices, depth);
                }
                const auto source = fixedInput(input(d.bit, c.inputs[0], ob));
                return source.bit ? traceInput(source, depth)
                                  : constantClock(source.constant == Logic::L1 ? Logic::L1 : Logic::L0);
            }
            case CellKind::DynSelect:
                if (const auto read = constantLevels_.fixedIndexedRead(d.bit.inst, c)) {
                    if (read->width < c.width && outOfRangeClockReads_.insert({d.bit.inst, d.bit.net, 0}).second)
                        sink_.report({"CLK-INDEX-OUT-OF-RANGE", Severity::Warning,
                                      "Fixed clock read at '" + at + "' reaches outside its declared range",
                                      c.origin, {}});
                    if (const auto bit = read->sourceBit(ob)) {
                        auto source = input(d.bit, c.inputs[0], *bit);
                        if (c.indexedReadFill == IndexedReadFill::CastToTwoState) {
                            source = fixedInput(source);
                            if (!source.bit && !isBinary(source.constant))
                                source.constant = Logic::L0;
                        }
                        return traceInput(source, depth);
                    }
                    if (c.usesZeroReadPadding())
                        return constantClock(Logic::L0);
                }
                else {
                    auto zeroRead = c.usesZeroReadPadding() ? constantLevels_.indexedChoices(d) : std::nullopt;
                    if (zeroRead && !zeroRead->complete)
                        return traceIndexedClock(d, observed, *zeroRead, depth);
                    if (const auto source = constantLevels_.equivalentIndexedSource(d)) {
                        if (!source->bit)
                            return constantClock(source->constant);
                        return withPolarity(trace(*source->bit, depth + 1), source->inverted);
                    }
                    const auto choices = c.usesZeroReadPadding() ? std::move(zeroRead) : constantLevels_.indexedChoices(d);
                    if (choices && (!choices->complete || !choices->selectors.empty()))
                        return traceIndexedClock(d, observed, *choices, depth);
                }
                return unresolved("clock selection at '" + at + "' has no proven common in-range source");
            case CellKind::LogicNot:
                if (c.inputs[0].width() != 1)
                    return unresolved("clock passes through a multi-bit logical NOT at '" + at + "'");
                return withPolarity(traceInput(input(d.bit, c.inputs[0], 0), depth), true);
            case CellKind::And:
            case CellKind::Or:
            case CellKind::Xor:
            case CellKind::Xnor: {
                const Input a = fixedInput(input(d.bit, c.inputs[0], ob));
                const Input b = fixedInput(input(d.bit, c.inputs[1], ob));
                const char* op = kind == CellKind::And   ? "AND"
                                 : kind == CellKind::Or  ? "OR"
                                 : kind == CellKind::Xor ? "XOR"
                                                           : "XNOR";
                if (!a.bit || !b.bit) {
                    const auto has = [&](Logic value) {
                        return (!a.bit && a.constant == value) || (!b.bit && b.constant == value);
                    };
                    if (const auto level = blockingLevel(kind); level && has(*level)) {
                        Trace stopped = constantClock(*level);
                        stopped.reason = std::string("clock is blocked by constant ") + logicText(*level) +
                                         " at " + op + " '" + at + "'";
                        return stopped;
                    }
                    if (!a.bit && !b.bit)
                        return constantClock(gateValue(kind, a.constant, b.constant));
                    const Input& sig = a.bit ? a : b;
                    const Logic k = a.bit ? b.constant : a.constant;
                    const bool invert = (kind == CellKind::Xor && k == Logic::L1) ||
                                        (kind == CellKind::Xnor && k == Logic::L0);
                    if (!isBinary(k))
                        return unresolved(std::string("clock passes through ") + op + " '" + at +
                                          "' with a non-binary constant " + logicText(k));
                    return withPolarity(traceInput(sig, depth), invert);
                }
                if (kind == CellKind::Xor || kind == CellKind::Xnor) {
                    if (driverOf(*a.bit).bit == driverOf(*b.bit).bit)
                        return unresolved(std::string("clock passes through ") + op + " '" + at +
                                          "' with a repeated dynamic operand");
                    const BitRef operands[] = {*a.bit, *b.bit};
                    if (auto parity = traceParity(operands, depth))
                        return std::move(*parity);
                    return unresolved(std::string("cannot identify a clock input of ") + op + " at '" + at + "'");
                }
                const int sa = score(*a.bit, 0);
                const int sb = score(*b.bit, 0);
                if (const auto mask = scalarMask(*a.bit, *b.bit, sa, sb, kind))
                    return traceClockMask(d, observed, *mask, depth);
                if (sa >= 2 && sb >= 2) {
                    t = trace(*a.bit, depth + 1);
                    mergeClockBranches(t, trace(*b.bit, depth + 1));
                    t.muxed = true;
                    if (t.status != ClockStatus::Unresolved)
                        t.reason = std::string("two clocks combined by ") + op + " at '" + at + "'";
                    return t;
                }
                // two register outputs of one clock domain, one of them inverted (nestang
                // dualshock_controller.v: ~psSEL & RXWT): a strobe made by logic from registers,
                // gated by an active-low enable; the strobe register is the clock source
                if (sa == 0 && sb == 0 && kind == CellKind::And) {
                    const auto ra = registerBehind(*a.bit);
                    const auto rb = registerBehind(*b.bit);
                    if (ra && rb && ra->second != rb->second && sameRegisterClock(ra->first, rb->first)) {
                        const BitRef& clk = ra->second ? *b.bit : *a.bit;
                        const BitRef& gate = ra->second ? *a.bit : *b.bit;
                        t = trace(clk, depth + 1);
                        t.gated = true;
                        t.gating.push_back(gate);
                        return t;
                    }
                }
                return unresolved(std::string("cannot tell which input of the ") + op + " gate at '" + at +
                                  "' is the clock ('" + view_.name(*a.bit) + "' or '" + view_.name(*b.bit) + "')");
            }
            case CellKind::Mux: {
                if (const auto forwarded = constantLevels_.staticDdrClock(d))
                    return withPolarity(trace(forwarded->first, depth + 1), forwarded->second);
                const auto mux = muxInputs(d, c);
                const auto& [a, b, s] = mux;
                if (!a.bit && !b.bit && a.constant == b.constant)
                    return constantClock(a.constant);
                if (!s.bit) {
                    if (!isBinary(s.constant))
                        return unresolved("clock multiplexer at '" + at + "' has a non-binary select " +
                                          logicText(s.constant));
                    return traceInput(mux.selected(), depth);
                }
                if (mux.followsSelect())
                    return withPolarity(traceInput(s, depth), a.constant == Logic::L1);
                for (const Input& arm : {a, b})
                    if (!arm.bit && !isBinary(arm.constant))
                        return unresolved("clock multiplexer at '" + at + "' can select non-binary constant " +
                                          logicText(arm.constant));
                if (const auto mask = muxMask(mux))
                    return traceClockMask(d, observed, *mask, depth);
                // Complementary data arms express parity with the select.
                // A clock on the select can provide both capture edges.
                if (const auto data = complementaryDataSource(mux)) {
                    if (const auto select = forwardedClockLeaf(*s.bit); select && select->bit == *data)
                        return unresolved("clock multiplexer at '" + at +
                                          "' selects complementary arms using the same dynamic signal");
                    if (score(*s.bit, 0) >= 2) {
                        const BitRef operands[] = {*a.bit, *s.bit};
                        if (auto parity = traceParity(operands, depth)) {
                            parity->muxed = true;
                            return traceMuxSelection(d, observed, mux, std::move(*parity));
                        }
                    }
                }
                const int sa = score(*a.bit, 0);
                const int sb = score(*b.bit, 0);
                if (sa >= 1 && sb >= 1) {
                    t = trace(*a.bit, depth + 1);
                    mergeClockBranches(t, trace(*b.bit, depth + 1));
                    t.muxed = true;
                    t.gating.push_back(*s.bit);
                    return traceMuxSelection(d, observed, mux, std::move(t));
                }
                if (std::max(sa, sb) >= 1) {
                    t = trace(sa > sb ? *a.bit : *b.bit, depth + 1);
                    t.gated = true;
                    t.gating.push_back(*s.bit);
                    t.gating.push_back(sa > sb ? *b.bit : *a.bit);
                    return traceMuxSelection(d, observed, mux, std::move(t));
                }
                return unresolved("clock multiplexer at '" + at + "' selects between non-clock signals");
            }
            case CellKind::DynInsert:
                if (const auto source = constantLevels_.indexedWriteSource(d.bit.inst, c, ob))
                    return traceInput(input(d.bit, c.inputs[source->input], source->bit), depth);
                if (const auto source = constantLevels_.equivalentIndexedSource(d)) {
                    if (!source->bit)
                        return constantClock(source->constant);
                    return withPolarity(trace(*source->bit, depth + 1), source->inverted);
                }
                if (const auto choices = constantLevels_.indexedChoices(d); choices && !choices->selectors.empty())
                    return traceIndexedClock(d, observed, *choices, depth);
                return unresolved("indexed clock write at '" + at + "' has no verified address or source");
            default:
                return unresolved("clock passes through '" + std::string(toString(c.kind)) + "' logic at '" + at + "'");
        }
    }

    void traceAllRegisters() {
        const auto& d = view_.design();
        model_->registers.assign(view_.registerCount(), RegisterClocking{});
        std::map<std::pair<std::string, bool>, std::pair<std::size_t, std::string>> unresolvedByReason;
        std::map<std::pair<std::string, bool>, std::pair<std::size_t, SourceLocation>> constantByReg;
        std::map<std::string, std::pair<std::size_t, SourceLocation>> constantInModel;
        std::size_t gated = 0;
        std::size_t muxed = 0;
        std::size_t dynamicPolarity = 0;
        std::string firstDynamicRegister;
        SourceLocation firstDynamicLocation;

        for (std::size_t i = 0; i < d.instances.size(); ++i) {
            cancel_.checkpoint();
            const InstanceId inst{static_cast<std::uint32_t>(i)};
            const auto& body = view_.bodyOf(inst);
            model_->latchCount += body.latches.size();
            const auto recordFixedControl = [&](const SigSpec& control) {
                const auto bit = view_.bitOf(inst, control, 0);
                if (!bit || model_->fixedRegisterControlLevels.contains(*bit))
                    return;
                const auto level = constantLevels_.value(*bit);
                if (level)
                    model_->fixedRegisterControlLevels.emplace(*bit, *level);
            };
            for (std::size_t r = 0; r < body.registers.size(); ++r) {
                const auto& reg = body.registers[r];
                RegisterClocking& rc = model_->registers[view_.globalRegister(inst, r)];
                if (reg.enable)
                    recordFixedControl(*reg.enable);
                if (reg.syncReset)
                    recordFixedControl(reg.syncReset->signal);
                for (const auto& reset : reg.asyncResets) {
                    recordFixedControl(reset.signal);
                    if (!reset.qualifiedSignal.empty())
                        recordFixedControl(reset.qualifiedSignal);
                }
                Trace t;
                // the divider register of a model that passes its input through
                // (BUFG_GT with DIV = 0) is not part of the design: no domain
                if (reg.q.width() == 1 && reg.q.chunks().size() == 1 && !reg.q.chunks()[0].isConst())
                    if (const auto* rp = body.net(reg.q.chunks()[0].net).findAttr("OPENCDC_CLOCK_DIVIDE_PORT")) {
                        std::string port = rp->value;
                        std::erase(port, '"');
                        if (const auto v = constantPort(inst, port); v && *v == 0) {
                            rc.status = ClockStatus::Resolved;
                            rc.reason = "divider of a clock buffer that passes its input through (" + port + " = 0)";
                            continue;
                        }
                    }
                if (auto clk = view_.bitOf(inst, reg.clock.signal, 0)) {
                    t = trace(*clk, 0);
                }
                else {
                    t = constantClock(graph::DesignView::constBit(reg.clock.signal, 0));
                }
                rc.status = t.status;
                rc.gated = t.gated;
                rc.muxed = t.muxed;
                rc.gatingSignals = t.gating;
                rc.reason = t.reason;
                for (const auto& [id, inv] : captureSources(t)) {
                    const Edge e = inv ? (reg.clock.edge == Edge::Pos ? Edge::Neg : Edge::Pos) : reg.clock.edge;
                    auto& c = model_->clocks[id.index()];
                    (e == Edge::Pos ? c.posedgeRegisters : c.negedgeRegisters)++;
                    if (std::ranges::any_of(rc.clocks, [id](const ClockEdge& edge) {
                            return edge.clock == id;
                        }))
                        ++c.dualEdgeRegisters;
                    else if (t.gated)
                        ++c.gatedRegisters;
                    rc.clocks.push_back({id, e});
                }
                const std::string qName = d.instance(inst).hierPath + "." + formatSigName(body, reg.q);
                if (t.dynamicPolarity) {
                    if (dynamicPolarity == 0) {
                        firstDynamicRegister = qName;
                        firstDynamicLocation = reg.origin;
                    }
                    ++dynamicPolarity;
                }
                if (rc.status == ClockStatus::Unresolved) {
                    auto& e = unresolvedByReason[{rc.reason, !rc.clocks.empty()}];
                    if (e.first++ == 0)
                        e.second = qName;
                }
                else if (rc.status == ClockStatus::Constant && body.vendorModel) {
                    // a tied-off clock of a vendor primitive (the unused port B of a RAM used as a
                    // ROM, MachXO2 DP8KC in Lattice SCUBA netlists): that interface is not used
                    auto& e = constantInModel[rc.reason + " (in '" + body.name + "')"];
                    if (e.first++ == 0)
                        e.second = reg.origin;
                }
                else if (rc.status == ClockStatus::Constant) {
                    const auto level = [&](const SigSpec& signal, std::uint32_t bit) {
                        return fixedLevel({inst, {}, 0}, signal, bit);
                    };
                    bool async = !asyncControlsInactive(reg, level);
                    if (const auto q = view_.bitOf(inst, reg.q, 0); async && q && body.net(q->net).init) {
                        async = false;
                        for (std::uint32_t bit = 0; bit < reg.q.width(); ++bit) {
                            if (bit % 256 == 0)
                                cancel_.checkpoint();
                            const auto fixed = constantLevels_.value(inst, reg.q, bit);
                            if (!fixed || !isBinary(*fixed)) {
                                async = true;
                                break;
                            }
                        }
                    }
                    auto& e = constantByReg[{rc.reason, async}];
                    if (e.first++ == 0)
                        e.second = reg.origin;
                }
                gated += rc.gated ? 1 : 0;
                muxed += rc.muxed && rc.status == ClockStatus::Resolved ? 1 : 0;
            }
        }

        for (const auto& [key, e] : unresolvedByReason) {
            const auto& [why, hasKnownBranches] = key;
            if (hasKnownBranches)
                sink_.report({"CLK-UNRESOLVED", Severity::Warning,
                              std::to_string(e.first) + " register(s) with an unresolved clock branch: " + why +
                                  " (e.g. '" + e.second + "'); known clock branches remain in CDC analysis",
                              {}, {}});
            else if (unusedInterface_.contains(why))
                sink_.report({"CLK-UNUSED-INTERFACE", Severity::Info,
                              std::to_string(e.first) + " register(s) in a built-in primitive model without a clock: " +
                                  why + "; they are excluded from CDC analysis",
                              {}, {}});
            else
                sink_.report({"CLK-UNRESOLVED", Severity::Warning,
                              std::to_string(e.first) + " register(s) with unresolved clock: " + why + " (e.g. '" +
                                  e.second + "'); they are excluded from CDC analysis",
                              {}, {}});
        }
        for (const auto& [why, e] : constantInModel)
            sink_.report({"CLK-UNUSED-INTERFACE", Severity::Info,
                          std::to_string(e.first) + " register(s) in a built-in primitive model never toggle: " + why +
                              ": the interface it clocks is not used",
                          {}, {}});
        for (const auto& [key, e] : constantByReg) {
            const auto& [why, async] = key;
            sink_.report({"CLK-CONSTANT", Severity::Warning,
                          std::to_string(e.first) + (async ? " register(s) have a fixed clock and may change through "
                                                          "asynchronous controls: " : " register(s) never toggle: ") +
                              why, e.second, {}});
        }
        if (dynamicPolarity)
            sink_.report({"CLK-DYNAMIC-POLARITY", Severity::Warning,
                          std::to_string(dynamicPolarity) + " register(s) use a clock with runtime-dependent polarity "
                              "(e.g. '" + firstDynamicRegister + "'). " +
                              (muxClocks_.empty() ? "CDC includes the candidate source edges. " :
                                                    "Clock tracing retains the candidate source edges. ") +
                              "Transitions through the clock logic can also trigger capture.",
                          firstDynamicLocation, {}});
        if (gated)
            sink_.report({"CLK-GATED", Severity::Info, std::to_string(gated) + " register(s) use a gated clock", {}, {}});
        if (muxed)
            sink_.report({"CLK-MUX", Severity::Info,
                          std::to_string(muxed) + " register(s) use clock selection or combining logic" +
                              (muxClocks_.empty() ? " and belong to each identified source clock" : ""),
                          {}, {}});
    }

    static std::string formatSigName(const ModuleBody& b, const SigSpec& q) {
        const auto& ch = q.chunks().front();
        const Net& n = b.net(ch.net);
        if (ch.offset == 0 && ch.width == n.width)
            return n.name;
        if (ch.width == 1)
            return n.name + "[" + std::to_string(n.indexOf(ch.offset)) + "]";
        return n.name + "[" + std::to_string(n.indexOf(ch.offset + ch.width - 1)) + ":" +
               std::to_string(n.indexOf(ch.offset)) + "]";
    }

    std::vector<ClockId> namedClocks(std::string_view name, bool exactName = false,
                                    std::optional<std::uint64_t> declarationLimit = std::nullopt) const {
        std::vector<ClockId> aliases, patterns;
        const bool wildcard = name.find_first_of("*?") != std::string_view::npos;
        for (std::size_t i = 0; i < model_->clocks.size(); ++i) {
            const auto& c = model_->clocks[i];
            if (declarationLimit && c.declarationId > *declarationLimit)
                continue;
            const ClockId id{static_cast<std::uint32_t>(i)};
            if (c.name == name)
                return std::vector<ClockId>{id};
            if (exactName)
                continue;
            if (std::ranges::find(c.aliases, name) != c.aliases.end())
                aliases.push_back(id);
            else if (wildcard && clockMatches(name, c))
                patterns.push_back(id);
        }
        return aliases.empty() ? patterns : aliases;
    }

    std::optional<ClockId> snapshotClock(std::string_view name, const BitRef& source, std::uint64_t declarationId) const {
        const auto id = model_->find(name);
        if (!id)
            return std::nullopt;
        const auto& clock = model_->clock(*id);
        if (clock.name != name || ((declarationId != 0 || source.valid()) && clock.declarationId != declarationId) ||
            (source.valid() && clock.source != source))
            return std::nullopt;
        return id;
    }

    bool clockSnapshotCurrent(const constraints::Object& object) const {
        const auto current = [&](std::string_view name, const BitRef& source, std::uint64_t declarationId) {
            if (source.valid())
                return snapshotClock(name, source, declarationId).has_value();
            return declarationId == 0 || liveClockDeclarations_.contains(declarationId);
        };
        return current(object.name, object.clockSource, object.clockDeclarationId) &&
            (!object.clockMembers || std::ranges::all_of(*object.clockMembers, [&](const constraints::TclClockMember& member) {
                return current(member.name, member.source, member.declarationId);
            }));
    }

    void reportStaleClockSelection(const constraints::Object& object, const std::string& command,
                                   const SourceLocation& location) const {
        sink_.report({constraints::kTclClockCollectionCode, Severity::Warning,
                      command + ": saved clock selection '" + object.name + "' is no longer valid",
                      location, {}});
    }

    std::vector<ClockId> namedClocks(const constraints::Object& object) const {
        if (!clockSnapshotCurrent(object))
            return {};
        if (object.hasPhysicalClockSnapshot()) {
            std::vector<ClockId> ids;
            for (const auto& member : *object.clockMembers)
                if (const auto id = snapshotClock(member.name, member.source, member.declarationId))
                    ids.push_back(*id);
            return ids;
        }
        if (object.clockSource.valid() || object.clockDeclarationId != 0) {
            if (const auto id = snapshotClock(object.name, object.clockSource, object.clockDeclarationId))
                return {*id};
            return {};
        }
        return namedClocks(object.name, object.exactClockName, object.clockDeclarationLimit);
    }

    using ClockTraces = std::unordered_map<BitRef, const Trace*, BitRefHash>;

    ClockTraces clockTracesByDriver() const {
        ClockTraces traces;
        for (const auto& [bit, trace] : memo_) {
            cancel_.checkpoint();
            if (!trace.sources.empty() || trace.status == ClockStatus::Unresolved)
                traces.emplace(driverOf(bit).bit, &trace);
        }
        return traces;
    }

    const Trace* clockTraceOn(const BitRef& bit, const ClockTraces& byDriver) const {
        if (const auto it = memo_.find(bit); it != memo_.end())
            return &it->second;
        if (model_->declaredClockSources.contains(bit))
            return nullptr;
        if (const auto it = byDriver.find(driverOf(bit).bit); it != byDriver.end())
            return it->second;
        return nullptr;
    }

    struct PhysicalClockSelection {
        const Trace* trace = nullptr;
        const std::vector<ClockId>* declarations = nullptr;
        bool unresolved = false;
    };

    PhysicalClockSelection physicalClockSelection(const BitRef& bit, const ClockTraces& byDriver) const {
        if (const auto* trace = clockTraceOn(bit, byDriver))
            return {trace, nullptr, trace->status == ClockStatus::Unresolved};
        // A wire alias may reach an unloaded declaration target. Its source
        // status belongs to that target, even when the clock has other sources.
        const auto target = driverOf(bit).bit;
        if (const auto issue = declaredSourceIssues_.find(target); issue != declaredSourceIssues_.end())
            return {nullptr, nullptr, !issue->second.stopped()};
        if (const auto clocks = model_->declaredClockSources.find(target); clocks != model_->declaredClockSources.end())
            return {nullptr, &clocks->second, false};
        return {};
    }

    void resolveGeneratedMasters() {
        for (const auto& generated : generated_) {
            const auto& source = cons_.clocks[generated.second].masterSource;
            if (!source.empty())
                trace(source.front(), 0);
        }
        const bool usesClockObjects = std::ranges::any_of(generated_, [&](const auto& generated) {
            return std::ranges::any_of(cons_.clocks[generated.second].masterClocks, [](const auto& object) {
                return !object.bits.empty();
            });
        });
        const auto byDriver = usesClockObjects ? clockTracesByDriver() : ClockTraces{};
        const auto addUnique = [](std::vector<ClockId>& ids, ClockId clock) {
            if (std::ranges::find(ids, clock) == ids.end())
                ids.push_back(clock);
        };
        for (const auto& [id, defIndex] : generated_) {
            cancel_.checkpoint();
            const auto& def = cons_.clocks[defIndex];
            const std::string command = "create_generated_clock '" + def.name + "': ";
            Trace source;
            std::vector<ClockId> reachingSource;
            if (!def.masterSource.empty()) {
                source = memo_.at(def.masterSource.front());
                for (const auto& [clock, inverted] : source.sources)
                    if (clock != id && clock != source.physicalMux)
                        addUnique(reachingSource, clock);
            }
            std::vector<ClockId> selected;
            std::optional<BitRef> unresolvedMasterEndpoint;
            const constraints::Object* staleMaster = nullptr;
            for (const auto& object : def.masterClocks) {
                if (!clockSnapshotCurrent(object)) {
                    staleMaster = &object;
                    break;
                }
                if (object.bits.empty() || object.hasPhysicalClockSnapshot()) {
                    for (const auto clock : namedClocks(object))
                        addUnique(selected, clock);
                }
                else {
                    for (const auto& bit : object.bits) {
                        const auto selection = physicalClockSelection(bit, byDriver);
                        if (selection.unresolved && !unresolvedMasterEndpoint)
                            unresolvedMasterEndpoint = bit;
                        if (selection.trace)
                            for (const auto& [clock, inverted] : captureSources(*selection.trace))
                                addUnique(selected, clock);
                        if (selection.declarations)
                            for (const auto clock : *selection.declarations)
                                addUnique(selected, clock);
                    }
                }
            }

            ClockId master;
            if (!def.masterClocks.empty()) {
                if (staleMaster) {
                    reportStaleClockSelection(*staleMaster, command + "-master_clock", def.loc);
                }
                else if (selected.size() > 1) {
                    sink_.report({"CON-PARSE", Severity::Error, command + "-master_clock resolved to " +
                                      std::to_string(selected.size()) + " clocks; exactly one is required", def.loc, {}});
                }
                else if (unresolvedMasterEndpoint) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning,
                                  command + "-master_clock query reaches an unresolved clock branch",
                                  def.loc, {"unresolved clock source at '" + view_.name(*unresolvedMasterEndpoint) + "'"}});
                }
                else if (selected.empty()) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning, command + "-master_clock matches no clock", def.loc, {}});
                }
                else if (!def.masterSource.empty() && selected.front() != source.physicalMux &&
                         std::ranges::find(reachingSource, selected.front()) == reachingSource.end()) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning, command + "master clock '" +
                                      model_->clock(selected.front()).name + "' does not reach -source '" +
                                      view_.name(def.masterSource.front()) + "'", def.loc, {}});
                }
                else {
                    master = selected.front();
                }
            }
            else if (source.status == ClockStatus::Unresolved && !reachingSource.empty()) {
                sink_.report({"CON-UNMATCHED", Severity::Warning, command + "an unresolved clock branch reaches -source '" +
                                  view_.name(def.masterSource.front()) + "'; specify a verified -master_clock", def.loc, {}});
            }
            else if (reachingSource.size() == 1) {
                master = reachingSource.front();
            }
            else if (reachingSource.empty()) {
                sink_.report({"CON-UNMATCHED", Severity::Warning, command + "no clock reaches the -source pin" +
                                  (source.reason.empty() ? "" : " (" + source.reason + ")"), def.loc, {}});
            }
            else {
                sink_.report({"CON-PARSE", Severity::Error, command + std::to_string(reachingSource.size()) +
                                  " clocks reach -source '" + view_.name(def.masterSource.front()) +
                                  "'; select one with -master_clock", def.loc, {}});
            }
            auto& c = model_->clocks[id.index()];
            c.master = master;
            if (c.hasUnavailableSource())
                continue;
            markAsyncRegisterClock(id, def.sources);
            const bool incompleteSource = !def.masterSource.empty() && source.status == ClockStatus::Unresolved;
            if ((incompleteSource || unresolvedMasterEndpoint || staleMaster) && c.masterTimingKnown())
                c.masterTimingIssue = MasterTimingIssue::UnresolvedSource;
            if (!master.valid())
                continue;
            if (c.masterTimingKnown() && master != source.physicalMux && std::ranges::any_of(source.sources, [&](const auto& branch) {
                    return model_->clock(branch.first).kind == ClockKind::Mux;
                }))
                c.masterTimingIssue = MasterTimingIssue::MuxSelection;
            std::optional<bool> sourceInverted = false;
            if (incompleteSource) {
                sourceInverted.reset();
                sink_.report({"CON-GENERATED-WAVEFORM", Severity::Warning,
                              command + "an unresolved clock branch prevents verifying the waveform at -source '" +
                                  view_.name(def.masterSource.front()) + "'", def.loc, {source.reason}});
            }
            else if (!def.masterSource.empty()) {
                const bool inverted = std::ranges::find(source.sources, std::pair{master, true}) != source.sources.end();
                const bool direct = std::ranges::find(source.sources, std::pair{master, false}) != source.sources.end();
                if (inverted && direct) {
                    if (c.masterTimingKnown())
                        c.masterTimingIssue = MasterTimingIssue::SourcePolarity;
                    sourceInverted.reset();
                    sink_.report({"CON-GENERATED-WAVEFORM", Severity::Warning, command + "master clock '" +
                                  model_->clock(master).name + "' reaches -source '" + view_.name(def.masterSource.front()) +
                                  "' in both polarities. The waveform and timing relationship are unverified.", def.loc, {}});
                }
                else if (def.sourcePinWaveform)
                    sourceInverted = inverted;
            }
            if (!c.periodNs)
                ratio_.emplace(id.value, PeriodRule{static_cast<double>(def.divideBy) / def.multiplyBy, 0.0, &def,
                                                   sourceInverted});
        }
    }

    bool checkGeneratedClockControl(ClockId id, const BitRef& declaredTarget) {
        const ClockId master = model_->clock(id).master;
        const auto stopAtMaster = [&](const BitRef& bit) {
            const auto it = model_->declaredClockSources.find(bit);
            return bit != declaredTarget && it != model_->declaredClockSources.end() &&
                std::ranges::find(it->second, master) != it->second.end();
        };
        auto target = declaredTarget;
        std::unordered_set<BitRef, BitRefHash> visited;
        for (int depth = 0; depth <= 256; ++depth) {
            cancel_.checkpoint();
            // Follow physical drivers while retaining the declared clock
            // identity in register traces and constraint queries.
            const auto driver = view_.driver(target, stopAtMaster);
            if (driver.kind != DriverKind::Cell || !visited.insert(driver.bit).second)
                break;
            if (const auto mux = muxClocks_.find(driver.bit); mux != muxClocks_.end() && mux->second == master)
                break;
            const auto& body = view_.bodyOf(driver.bit.inst);
            if (body.vendorModel)
                break;
            const auto& cell = body.cells[driver.index];
            if (cell.kind == CellKind::Mux) {
                const auto mux = muxInputs(driver, cell);
                if (unverifiedMuxSelection(driver, mux, true)) {
                    model_->clocks[id.index()].masterTimingIssue = MasterTimingIssue::MuxSelection;
                    reportUnverifiedMux(id, *mux.select.bit, cell.origin);
                    return true;
                }
            }
            else if ((cell.kind == CellKind::DynInsert || cell.kind == CellKind::ToTwoState ||
                      (cell.kind == CellKind::DynSelect && !constantLevels_.fixedIndexedRead(driver.bit.inst, cell))) &&
                     !constantLevels_.equivalentIndexedSource(driver)) {
                if (const auto choices = constantLevels_.indexedChoices(driver);
                    choices && choices->canSwitch() && !choices->selectors.empty()) {
                    auto& generated = model_->clocks[id.index()];
                    if (generated.masterTimingIssue != MasterTimingIssue::MuxSelection)
                        reportUnverifiedMux(id, choices->selectors.front(), cell.origin, true);
                    generated.masterTimingIssue = MasterTimingIssue::MuxSelection;
                    return true;
                }
            }
            if (const auto mask = clockMask(driver, cell, scalarGateKind(cell))) {
                const auto source = trace(mask->clock, depth + 1);
                if (const auto control = unverifiedGateControl(driver, *mask, source, depth, true)) {
                    model_->clocks[id.index()].masterTimingIssue = MasterTimingIssue::GateControl;
                    reportUnverifiedGate(id, driver, *control);
                    return true;
                }
                target = mask->clock;
            }
            else if (const auto forwarded = forwardedClockInput(driver)) {
                target = forwarded->bit;
            }
            else {
                break;
            }
        }
        return false;
    }

    void checkGeneratedClockControls() {
        for (const auto& [id, defIndex] : generated_) {
            cancel_.checkpoint();
            const auto& clock = model_->clock(id);
            if (!clock.master.valid() || clock.hasUnavailableSource())
                continue;
            for (const auto& target : cons_.clocks[defIndex].sources)
                if (!declaredSourceIssues_.contains(target) && checkGeneratedClockControl(id, target))
                    break;
        }
    }

    /// Propagate unusable master clock dependencies before deriving timing.
    void validateMasterAncestry() {
        enum class Visit : std::uint8_t { Pending, Active, Valid, Unavailable, Cyclic };
        std::vector<Visit> visit(model_->clocks.size(), Visit::Pending);
        std::vector<ClockId> chain;
        for (std::uint32_t i = 0; i < model_->clocks.size(); ++i) {
            cancel_.checkpoint();
            ClockId current{i};
            while (current.valid() && visit[current.index()] == Visit::Pending) {
                cancel_.checkpoint();
                visit[current.index()] = Visit::Active;
                chain.push_back(current);
                current = model_->clock(current).master;
            }
            const auto terminal = current.valid() ? visit[current.index()] : Visit::Valid;
            if (terminal == Visit::Active) {
                const auto loop = std::ranges::find(chain, current);
                std::vector<std::string> notes;
                for (auto it = loop; it != chain.end(); ++it) {
                    cancel_.checkpoint();
                    auto& clock = model_->clocks[it->index()];
                    auto note = "'" + clock.name + "' selects master '" + model_->clock(clock.master).name + "'";
                    if (auto location = toString(clock.definedAt); !location.empty())
                        note += " at " + location;
                    notes.push_back(std::move(note));
                    clock.master = {};
                }
                sink_.report({"CON-GENERATED-CYCLE", Severity::Error, "clock master dependency cycle",
                              model_->clock(current).definedAt, std::move(notes)});
            }
            auto upstream = terminal == Visit::Active ? Visit::Cyclic : terminal;
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                cancel_.checkpoint();
                auto& clock = model_->clocks[it->index()];
                const bool unavailableSource = clock.hasUnavailableSource();
                if (upstream == Visit::Valid &&
                    (unavailableSource || (clock.kind == ClockKind::Generated && !clock.master.valid())))
                    upstream = Visit::Unavailable;
                visit[it->index()] = upstream;
                if (upstream == Visit::Valid)
                    continue;
                if (!unavailableSource)
                    clock.masterTimingIssue = upstream == Visit::Cyclic
                        ? MasterTimingIssue::CyclicMaster : MasterTimingIssue::UnavailableMaster;
                clock.periodNs.reset();
                clock.periodRatio.reset();
                clock.periodBasis.clear();
                clock.waveform.clear();
                ratio_.erase(it->value);
            }
            chain.clear();
        }
    }

    std::string_view masterTimingReason(ClockId id) const {
        switch (model_->clock(id).masterTimingIssue) {
            case MasterTimingIssue::AsyncRegister: return "asynchronous register control";
            case MasterTimingIssue::GateControl: return "unverified clock gate control";
            case MasterTimingIssue::MuxSelection: return "unverified clock mux selection";
            case MasterTimingIssue::FixedSource: return "fixed RTL targets";
            case MasterTimingIssue::NonBinarySource: return "non-binary RTL clock logic";
            case MasterTimingIssue::UnresolvedSource: return "an unresolved source or master clock branch";
            case MasterTimingIssue::CyclicMaster: return "a cycle in the master clock dependencies";
            case MasterTimingIssue::UnavailableMaster: return "an unavailable master clock";
            case MasterTimingIssue::VendorWaveform: return "an invalid configured clock waveform";
            default: return "ambiguous source polarity";
        }
    }

    /// Propagate periods through both explicit and inferred clock ratios.
    /// Hardware generators may supply a configured input period when their master has none.
    void resolveClockPeriods() {
        std::vector<bool> visited(model_->clocks.size());
        std::vector<ClockId> chain;
        for (const auto& entry : ratio_) {
            cancel_.checkpoint();
            ClockId master{entry.first};
            while (master.valid() && !visited[master.index()] &&
                   !model_->clock(master).periodNs && ratio_.contains(master.value)) {
                cancel_.checkpoint();
                visited[master.index()] = true;
                chain.push_back(master);
                master = model_->clock(master).master;
            }
            // Resolve each master first. A downstream fallback can only be
            // used after the master's period is known to be unavailable.
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                cancel_.checkpoint();
                auto& clock = model_->clocks[it->index()];
                const auto& [factor, configured, definition, referencePolarity, vendorWaveform] = ratio_.at(it->value);
                const auto* input = clock.master.valid() ? &model_->clock(clock.master) : nullptr;
                const auto timingRoot = ancestors(*it, ClockAncestry::Timing).back();
                const bool nominal = !model_->clock(timingRoot).masterTimingKnown();
                const auto basis = [&](std::string name) {
                    if (nominal)
                        name += " (nominal ratio with " + std::string(masterTimingReason(timingRoot)) + ")";
                    return name;
                };
                if (definition) {
                    const std::string command = "create_generated_clock '" + clock.name + "': ";
                    const bool explicitWaveform = definition->edgeSelection || definition->dutyCyclePercent ||
                                                  definition->phaseDegrees || definition->offsetNs || definition->invert;
                    const auto sourceInverted = nominal ? std::nullopt : referencePolarity;
                    if (definition->edgeSelection && !sourceInverted.has_value()) {
                        if (referencePolarity && input)
                            sink_.report({"CON-GENERATED-WAVEFORM", Severity::Warning,
                                          command + "cannot determine edge timing from master '" + input->name +
                                              "' because of " + std::string(masterTimingReason(timingRoot)),
                                          definition->loc, {}});
                        continue;
                    }
                    if (!input || !input->periodNs) {
                        if (explicitWaveform)
                            sink_.report({"CON-UNMATCHED", Severity::Warning,
                                          command + "waveform options need a known master period", definition->loc, {}});
                        continue;
                    }
                    const bool defaultWaveform = hasDefaultConstraintWaveform(*input);
                    auto timing = definition->timingFromMaster(*input->periodNs, input->waveform, defaultWaveform,
                                                              sourceInverted);
                    if (!timing) {
                        std::string_view reason = "clock ratio and waveform must produce a finite positive period and increasing edges";
                        if (definition->phaseDegrees || definition->offsetNs)
                            reason = "waveform and phase or offset must form finite, increasing edges with a positive period";
                        else if (definition->edgeSelection)
                            reason = "selected edges do not form an increasing waveform with a positive period";
                        sink_.report({"CON-PARSE", Severity::Error,
                                      command + std::string(reason), definition->loc, {}});
                        continue;
                    }
                    if (definition->edgeSelection && input->waveform.empty() && !defaultWaveform) {
                        const bool needsDutyCycle = std::ranges::any_of(definition->edgeSelection->indices,
                            [&](auto edge) { return (edge % 2 == 0) != *sourceInverted; });
                        sink_.report({"CON-GENERATED-WAVEFORM", needsDutyCycle ? Severity::Warning : Severity::Info,
                                      command + "using the nominal waveform of '" +
                                          input->name + "' with zero phase and half-period falling edge",
                                      definition->loc, {}});
                    }
                    if (explicitWaveform && timing->waveform.empty() && sourceInverted.has_value())
                        sink_.report({"CON-GENERATED-WAVEFORM", Severity::Warning,
                                      command + "cannot determine the requested waveform from master '" + input->name +
                                          "' and the frequency ratio. Use an explicit edge mapping on a known waveform.",
                                      definition->loc, {}});
                    clock.periodNs = timing->periodNs;
                    clock.waveform = std::move(timing->waveform);
                    clock.periodRatio = definition->edgeSelection ? timing->periodNs / *input->periodNs : factor;
                    clock.periodBasis = basis(input->name);
                }
                else if (input && input->periodNs) {
                    clock.periodNs = *input->periodNs * factor;
                    clock.periodRatio = factor;
                    clock.periodBasis = basis(input->name);
                    if (configured > 0 && std::abs(*input->periodNs - configured) > 0.01 * *input->periodNs)
                        inputPeriodMismatch_.push_back({clock.name, clock.master, configured, *input->periodNs});
                    if (vendorWaveform && !nominal && referencePolarity.has_value()) {
                        const constraints::ClockDef reference;
                        const auto timing = reference.timingFromMaster(*input->periodNs, input->waveform,
                                                                      hasDefaultConstraintWaveform(*input),
                                                                      referencePolarity);
                        if (timing && !timing->waveform.empty()) {
                            const double rise = timing->waveform.front() + vendorWaveform->phaseNs;
                            const double fall = std::fma(*clock.periodNs, vendorWaveform->dutyRatio, rise);
                            const double nextRise = rise + *clock.periodNs;
                            if (std::isfinite(nextRise) && rise < fall && fall < nextRise) {
                                clock.waveform = {rise, fall};
                            }
                            else {
                                clock.masterTimingIssue = MasterTimingIssue::VendorWaveform;
                                sink_.report({"CLK-VENDOR-WAVEFORM", Severity::Warning,
                                              "clock '" + clock.name + "' has unrepresentable output waveform edges",
                                              clock.definedAt, {}});
                            }
                        }
                    }
                }
                else if (configured > 0) {
                    clock.periodNs = configured * factor;
                    clock.periodRatio = factor;
                    clock.periodBasis = basis("the configured input period");
                }
            }
            chain.clear();
        }
    }

    // ------------------------------------------------------------------
    // Relations
    // ------------------------------------------------------------------

    static std::string formatConstraintPeriod(double value) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.4g", value);
        return buffer;
    }

    static std::optional<double> modeledClockRatio(const ir::Net& net) {
        const auto* attr = net.findAttr("OPENCDC_CLOCK_RATIO");
        if (!attr)
            return std::nullopt;
        try {
            auto text = attr->value;
            std::erase(text, '"');
            const double ratio = std::stod(text);
            if (std::isfinite(ratio) && ratio > 0.0)
                return ratio;
        }
        catch (const std::exception&) {
        }
        return std::nullopt;
    }

    bool hasDefaultConstraintWaveform(const Clock& clock) const {
        // An LPF timing requirement on a verified PLL output does not state its phase.
        return clock.kind == ClockKind::Constraint &&
            (!clock.master.valid() || view_.driver(clock.source).kind == DriverKind::PrimaryInput);
    }

    bool hasFixedEcp5PllFeedback(const Driver& driver, const graph::ConstantEvaluator& levels) const {
        const auto& body = view_.bodyOf(driver.bit.inst);
        if (!body.vendorModel || body.name != "EHXPLLL")
            return false;
        const auto& net = body.net(driver.bit.net);
        const auto* attr = net.findAttr("OPENCDC_ECP5_LPF_FEEDBACK");
        const auto* output = net.findAttr("OPENCDC_CLOCK_PIN");
        if (!attr || !output)
            return false;
        const auto bit = [&](std::string_view name) -> std::optional<BitRef> {
            if (const auto port = body.findNet(name))
                return BitRef{driver.bit.inst, *port, 0};
            return std::nullopt;
        };
        auto feedbackName = attr->value;
        auto outputName = output->value;
        std::erase(feedbackName, '"');
        std::erase(outputName, '"');
        const auto feedback = bit("CLKFB");
        const auto source = bit(feedbackName);
        if (!feedback || !source || view_.driver(*feedback).bit != view_.driver(*source).bit)
            return false;
        const auto stationaryEnable = [&](const std::string& port) {
            const auto enable = bit("EN" + port);
            if (!enable)
                return false;
            const auto underlying = view_.driver(*enable);
            const auto level = levels.value(*enable);
            return (level && isBinary(*level)) || (underlying.kind == DriverKind::Undriven && underlying.bit == *enable);
        };
        return stationaryEnable(outputName) && (outputName == feedbackName || stationaryEnable(feedbackName));
    }

    void reconcileLpfClockAncestry() {
        // LPF names timing requirements on existing signals. A requirement
        // that matches verified physical ancestry keeps its own clock identity.
        const auto n = model_->clocks.size();
        struct Link {
            ClockId parent;
            double ratio = 1.0;
        };
        std::vector<Link> links;
        const graph::ConstantEvaluator levels(view_, &cancel_);
        for (std::uint32_t index = 0; index < cons_.clocks.size(); ++index) {
            cancel_.checkpoint();
            const auto& def = cons_.clocks[index];
            const auto& clock = model_->clocks[index];
            if (!constraints::isLpfFile(def.loc.file) || def.generated || def.add || def.sources.size() != 1 ||
                !clock.periodNs || !clock.masterTimingKnown())
                continue;
            if (model_->declaredClockSources.at(clock.source).size() != 1)
                continue;
            const auto physical = view_.driver(clock.source);
            Link link;
            if (physical.kind == DriverKind::PrimaryInput && physical.bit != clock.source) {
                const auto atPin = model_->declaredClockSources.find(physical.bit);
                if (atPin != model_->declaredClockSources.end() && atPin->second.size() == 1 &&
                    model_->clock(atPin->second.front()).kind == ClockKind::Constraint) {
                    link.parent = atPin->second.front();
                }
            } else if (physical.kind == DriverKind::Register && hasFixedEcp5PllFeedback(physical, levels)) {
                const auto& body = view_.bodyOf(physical.bit.inst);
                const auto ratio = modeledClockRatio(body.net(physical.bit.net));
                const auto& capture = model_->registers.at(view_.globalRegister(physical.bit.inst, physical.index));
                if (ratio && capture.status == ClockStatus::Resolved && !capture.gated && !capture.muxed &&
                    capture.clocks.size() == 1) {
                    link = {capture.clocks.front().clock, *ratio};
                }
            }
            if (!link.parent.valid() || link.parent.index() == index)
                continue;
            const auto period = model_->verifiedPeriod(link.parent);
            const double expected = period ? *period * link.ratio : 0.0;
            if (expected > 0 && std::isfinite(expected) &&
                std::abs(*clock.periodNs - expected) <= 0.001 * expected) {
                if (links.empty())
                    links.resize(n);
                links[index] = link;
            }
        }

        for (std::uint32_t index = 0; index < links.size(); ++index) {
            auto& clock = model_->clocks[index];
            const auto& link = links[index];
            auto ancestor = link.parent;
            // A real input anchors each chain. This also rejects cycles of
            // LPF nets feeding the reference pins of one or more PLLs.
            for (std::size_t step = 0; ancestor.valid() && step < n; ++step) {
                cancel_.checkpoint();
                const auto& candidate = model_->clock(ancestor);
                if (!candidate.masterTimingKnown() || !candidate.source.valid())
                    break;
                if (view_.driver(candidate.source).kind == DriverKind::PrimaryInput) {
                    clock.master = link.parent;
                    clock.periodRatio = link.ratio;
                    clock.periodBasis = model_->clock(link.parent).name;
                    if (view_.driver(clock.source).kind == DriverKind::PrimaryInput)
                        clock.waveform = model_->clock(link.parent).waveform;
                    break;
                }
                ancestor = candidate.master.valid() ? candidate.master : links[ancestor.index()].parent;
            }
        }
    }

    void reportGeneratorInputPeriods() {
        for (const auto& e : inputPeriodMismatch_) {
            if (!model_->verifiedPeriod(e.input))
                continue;
            sink_.report({"CON-INPUT-PERIOD", Severity::Warning,
                          "clock generator output '" + e.clock + "': the generator is configured for an input period of " +
                              formatConstraintPeriod(e.configured) +
                              " ns (CLKIN1_PERIOD, CLKIN_PERIOD, ...) but its input clock '" + model_->clock(e.input).name +
                              "' has " +
                              formatConstraintPeriod(e.actual) + " ns; the output period follows the input clock",
                          {}, {}});
        }
    }

    /// Confirm generator periods in physical reference order, including clocks
    /// whose declarations do not carry an explicit master link.
    void checkGeneratorOutputPeriods() {
        auto& m = *model_;
        struct Check {
            ClockId input;
            BitRef output;
            double ratio;
        };
        std::unordered_map<std::uint32_t, std::vector<Check>> checks;
        for (std::uint32_t i = 0; i < cons_.clocks.size(); ++i) {
            cancel_.checkpoint();
            const auto& c = m.clocks[i];
            if (!c.periodNs || !c.masterTimingKnown())
                continue;
            for (const auto& bit : cons_.clocks[i].sources) {
                cancel_.checkpoint();
                const auto driver = view_.driver(bit);
                if (driver.kind != DriverKind::Register || declaredSourceIssues_.contains(bit))
                    continue;
                const auto& body = view_.bodyOf(driver.bit.inst);
                const auto ratio = modeledClockRatio(body.net(driver.bit.net));
                if (!ratio)
                    continue;
                const auto& capture = m.registers.at(view_.globalRegister(driver.bit.inst, driver.index));
                if (capture.status != ClockStatus::Resolved || capture.gated || capture.muxed || capture.clocks.size() != 1)
                    continue;
                const auto input = capture.clocks.front().clock;
                auto& output = checks[i];
                if (std::ranges::find(output, driver.bit, &Check::output) == output.end())
                    output.push_back({input, driver.bit, *ratio});
            }
        }
        if (checks.empty())
            return;

        const auto n = m.clocks.size();
        std::vector<std::vector<ClockId>> dependents(n);
        std::vector<std::size_t> waiting(n);
        const auto link = [&](ClockId input, ClockId output) {
            dependents[input.index()].push_back(output);
            ++waiting[output.index()];
        };
        std::vector<ClockId> ready;
        for (std::uint32_t i = 0; i < n; ++i) {
            cancel_.checkpoint();
            const ClockId id{i};
            const auto& c = m.clock(id);
            if (c.master.valid())
                link(c.master, id);
            if (const auto entries = checks.find(i); entries != checks.end())
                for (const auto& entry : entries->second)
                    if (entry.input != c.master)
                        link(entry.input, id);
            if (waiting[i] == 0)
                ready.push_back(id);
        }
        for (std::size_t i = 0; i < ready.size(); ++i) {
            cancel_.checkpoint();
            const auto id = ready[i];
            auto& c = m.clocks[id.index()];
            if (c.master.valid() && m.clock(c.master).generatorPeriodUnverified)
                c.generatorPeriodUnverified = true;
            if (const auto entries = checks.find(id.value); entries != checks.end()) {
                for (const auto& entry : entries->second) {
                    const auto& input = m.clock(entry.input);
                    if (input.generatorPeriodUnverified) {
                        if (!c.generatorPeriodUnverified)
                            sink_.report({"CON-GENERATOR-PERIOD-DEPENDENCY", Severity::Info,
                                          "clock '" + c.name + "' depends on the unverified generator period of '" +
                                              input.name + "'", c.definedAt, {}});
                        c.generatorPeriodUnverified = true;
                        continue;
                    }
                    const auto inputPeriod = m.verifiedPeriod(entry.input);
                    if (!inputPeriod)
                        continue;
                    const double expected = *inputPeriod * entry.ratio;
                    if (!std::isfinite(expected) || expected <= 0 ||
                        std::abs(expected - *c.periodNs) <= 0.001 * expected)
                        continue;
                    c.generatorPeriodUnverified = true;
                    sink_.report({"CON-PERIOD-MISMATCH", Severity::Warning,
                                  "clock '" + c.name + "' is constrained to " + formatConstraintPeriod(*c.periodNs) +
                                      " ns, but the generator output " + view_.name(entry.output) + " has " +
                                      formatConstraintPeriod(expected) + " ns (input clock '" + input.name + "' " +
                                      formatConstraintPeriod(*inputPeriod) + " ns x " + formatConstraintPeriod(entry.ratio) +
                                      ")", c.definedAt, {}});
                }
            }
            for (const auto dependent : dependents[id.index()])
                if (--waiting[dependent.index()] == 0)
                    ready.push_back(dependent);
        }
        if (ready.size() == n)
            return;
        for (std::uint32_t i = 0; i < n; ++i) {
            cancel_.checkpoint();
            if (waiting[i] == 0)
                continue;
            auto& c = m.clocks[i];
            c.generatorPeriodUnverified = true;
            if (checks.contains(i))
                sink_.report({"CON-GENERATOR-PERIOD-DEPENDENCY", Severity::Warning,
                              "clock '" + c.name + "' depends on a cyclic generator reference", c.definedAt, {}});
        }
    }

    static bool hasUnverifiedRegisterPeriod(const Clock& clock) {
        return clock.masterTimingIssue == MasterTimingIssue::RegisterPeriodConflict ||
               clock.masterTimingIssue == MasterTimingIssue::RegisterCapturePeriod;
    }

    void checkRegisterClockPeriods() {
        auto& model = *model_;
        std::vector<ClockId> conflicts;
        std::vector<ClockId> unchecked;
        for (std::size_t i = 0; i < cons_.clocks.size(); ++i) {
            cancel_.checkpoint();
            const ClockId id{static_cast<std::uint32_t>(i)};
            const auto declared = model.verifiedPeriod(id);
            if (!declared)
                continue;
            const auto& clock = model.clock(id);
            std::unordered_set<BitRef, BitRefHash> checked;
            bool conflict = false;
            bool captureUnverified = false;
            for (const auto& target : cons_.clocks[i].sources) {
                cancel_.checkpoint();
                if (declaredSourceIssues_.contains(target))
                    continue;
                const auto driver = view_.driver(target);
                if (driver.kind != DriverKind::Register || !checked.insert(driver.bit).second)
                    continue;
                const auto& body = view_.bodyOf(driver.bit.inst);
                if (body.vendorModel || body.configuredIpModel || !body.registers.at(driver.index).asyncResets.empty())
                    continue;
                const auto& capture = model.registers.at(view_.globalRegister(driver.bit.inst, driver.index));
                if (capture.status != ClockStatus::Resolved || capture.gated || capture.muxed || capture.clocks.size() != 1) {
                    captureUnverified = true;
                    continue;
                }
                const auto input = capture.clocks.front().clock;
                registerCaptures_.emplace_back(input, id);
                const auto inputPeriod = model.verifiedPeriod(input);
                if (!inputPeriod) {
                    captureUnverified = true;
                    continue;
                }
                // A binary Q output needs a fall and another rise between rising
                // edges. An ordinary single-edge register can change only once
                // per capture period, even when it has a synchronous reset.
                const double minimum = *inputPeriod * 2.0;
                constexpr double relativeTolerance = 0.001;
                if (std::isfinite(minimum) && *declared < minimum * (1.0 - relativeTolerance)) {
                    conflict = true;
                    sink_.report({"CON-REGISTER-CLOCK-PERIOD", Severity::Warning,
                                  "clock '" + clock.name + "' is constrained to " + formatConstraintPeriod(*declared) +
                                      " ns, but register output '" + view_.name(driver.bit) +
                                      "' needs at least " + formatConstraintPeriod(minimum) +
                                      " ns between rising edges with input clock '" + model.clock(input).name + "' (" +
                                      formatConstraintPeriod(*inputPeriod) + " ns)",
                                  clock.definedAt, {}});
                }
            }
            if (conflict)
                conflicts.push_back(id);
            else if (captureUnverified)
                unchecked.push_back(id);
        }
        // Use the same declared timing snapshot for every bound check. Mark
        // conflicts together so the result is independent of declaration order.
        for (const auto id : conflicts)
            model.clocks[id.index()].masterTimingIssue = MasterTimingIssue::RegisterPeriodConflict;
        propagateUnverifiedRegisterPeriods(conflicts, unchecked, registerCaptures_);
    }

    void propagateUnverifiedRegisterPeriods(std::span<const ClockId> conflicts,
                                            std::span<const ClockId> unchecked,
                                            std::span<const std::pair<ClockId, ClockId>> registerCaptures) {
        if (conflicts.empty() && unchecked.empty())
            return;
        auto& clocks = model_->clocks;
        struct Dependent {
            ClockId id;
            bool capture;
        };
        std::vector<std::vector<Dependent>> dependents(clocks.size());
        for (const auto& [input, output] : registerCaptures) {
            cancel_.checkpoint();
            if (clocks[output.index()].master != input)
                dependents[input.index()].push_back({output, true});
        }
        for (std::uint32_t i = 0; i < clocks.size(); ++i) {
            cancel_.checkpoint();
            if (clocks[i].master.valid())
                dependents[clocks[i].master.index()].push_back({ClockId{i}, false});
        }
        std::vector<bool> visited(clocks.size());
        std::vector<ClockId> pending;
        const auto visit = [&](ClockId id, bool capture) {
            auto& clock = clocks[id.index()];
            if (capture && clock.masterTimingKnown()) {
                clock.masterTimingIssue = MasterTimingIssue::RegisterCapturePeriod;
                sink_.report({"CON-REGISTER-CAPTURE-PERIOD", Severity::Info,
                              "clock '" + clock.name +
                                  "' has a nominal period because its register capture period is unverified",
                              clock.definedAt, {}});
            }
            if (!visited[id.index()]) {
                visited[id.index()] = true;
                pending.push_back(id);
            }
        };
        for (auto id : conflicts)
            visit(id, false);
        for (auto id : unchecked)
            visit(id, true);
        // A generated clock inherits its master's unverified timing. A clock
        // declared on a Q pin can also depend on that timing without a master link.
        for (std::size_t i = 0; i < pending.size(); ++i) {
            cancel_.checkpoint();
            for (const auto& dependent : dependents[pending[i].index()])
                visit(dependent.id, dependent.capture);
        }
    }

    bool isGeneratedClock(const Clock& clock) const {
        if (clock.kind == ClockKind::Generated)
            return true;
        if (clock.kind != ClockKind::Divider || !clock.source.valid())
            return false;
        const auto& net = view_.bodyOf(clock.source.inst).net(clock.source.net);
        return net.findAttr("OPENCDC_CLOCK_PIN") || net.findAttr("OPENCDC_CLOCK_RATIO") ||
               net.findAttr("OPENCDC_CLOCK_QUARTUS_SUFFIX");
    }

    std::optional<constraints::ClockProperty> clockProperty(ClockId id, std::string_view property) const {
        std::string name(property);
        std::ranges::transform(name, name.begin(),
            [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        const auto& clock = model_->clock(id);
        if (name == "NAME")
            return clock.name;
        if (name == "CLASS")
            return "clock";
        if (name == "TYPE")
            return std::string(constraints::tclClockType(clock.kind == ClockKind::Generated, !clock.source.valid()));
        if (name == "PERIOD")
            return model_->verifiedPeriod(id);
        if (name == "MASTER_CLOCK")
            return clock.master.valid() ? std::optional(model_->clock(clock.master).name) : std::nullopt;
        if (name == "IS_VIRTUAL")
            return !clock.source.valid() ? "1" : "0";
        if (name == "IS_USER_GENERATED")
            return clock.kind == ClockKind::Generated ? "1" : "0";
        if (name == "IS_GENERATED")
            return isGeneratedClock(clock) ? "1" : "0";
        return std::nullopt;
    }

    void rememberClockFilter(ClockId id, std::optional<bool> original,
                             std::shared_ptr<const decltype(constraints::ClockQuery::filter)> filter,
                             bool needsGeneratedDeclaration = false) {
        const auto& clock = model_->clock(id);
        const auto master = clock.master;
        if (clock.declarationId != 0 && (!master.valid() || model_->clock(master).declarationId != 0))
            return;

        constraints::TclClockProperties properties;
        if (filter)
            for (const auto* name : {"NAME", "CLASS", "PERIOD", "MASTER_CLOCK", "IS_VIRTUAL", "IS_USER_GENERATED",
                                     "IS_GENERATED"})
                if (auto value = clockProperty(id, name))
                    properties.emplace(name, std::move(*value));
        auto observation = std::make_shared<ClockFilterObservation>(ClockFilterObservation{
            id, master, needsGeneratedDeclaration,
            [original, needsGeneratedDeclaration, filter = std::move(filter), properties = std::move(properties)](
                std::optional<std::string_view> name, bool generated,
                std::optional<std::string_view> masterName) {
                if (needsGeneratedDeclaration && (!name || !generated))
                    return false;
                if (!filter)
                    return original != true;
                const auto selected = (*filter)([&](const std::string& property)
                    -> std::optional<constraints::ClockProperty> {
                    if (name) {
                        if (property == "NAME")
                            return std::string(*name);
                        if (property == "IS_GENERATED" || property == "IS_USER_GENERATED")
                            return generated ? "1" : "0";
                    }
                    if (masterName && property == "MASTER_CLOCK")
                        return std::string(*masterName);
                    const auto previous = properties.find(property);
                    return previous == properties.end() ? std::nullopt : std::optional(previous->second);
                });
                return selected != original;
            }});
        if (clock.declarationId == 0)
            model_->clockFiltersByClock[id.value].push_back(observation);
        if (master.valid() && model_->clock(master).declarationId == 0)
            model_->clockFiltersByClock[master.value].push_back(std::move(observation));
    }

    /// Resolve clock selectors after tracing clocks and completing their master links.
    void resolveGroupObjects(constraints::TclReplayScopes* discardedScopes = nullptr) {
        // A named net that is not itself on a traced clock path may be another
        // name of one (a port of an instance connected to it, an assign): the
        // nets with the same driver carry the same clocks. Through aliases
        // only, so a data net never names a clock.
        const auto byDriver = clockTracesByDriver();
        const auto traced = [&](const BitRef& bit) { return clockTraceOn(bit, byDriver); };
        // clock exceptions with get_clocks -of_objects
        model_->clockExceptionClocks.assign(cons_.clockExceptions.size(), {});
        auto clocksOn = [&](std::span<const BitRef> bits, std::vector<ClockId>& out) {
            for (const auto& bit : bits) {
                const auto selection = physicalClockSelection(bit, byDriver);
                if (selection.trace)
                    for (const auto& [clock, inverted] : captureSources(*selection.trace))
                        out.push_back(clock);
                if (selection.declarations)
                    out.insert(out.end(), selection.declarations->begin(), selection.declarations->end());
            }
        };
        model_->pathExceptionClocks.assign(cons_.pathExceptions.size(), {});
        // References on ports with no register load can still name a
        // declared clock through a wire alias.
        std::unordered_map<BitRef, std::vector<ClockId>, BitRefHash> rootsByDriver;
        for (std::size_t i = 0; i < model_->clocks.size(); ++i) {
            const auto& c = model_->clocks[i];
            if (c.source.valid()) {
                const auto target = driverOf(c.source).bit;
                if (!declaredSourceIssues_.contains(target))
                    rootsByDriver[target].push_back(ClockId{static_cast<std::uint32_t>(i)});
            }
        }
        const auto clocksOnAliases = [&](std::span<const BitRef> bits, std::vector<ClockId>& ids) {
            for (const auto& bit : bits) {
                const auto previous = ids.size();
                clocksOn(std::span{&bit, 1}, ids);
                if (ids.size() == previous)
                    if (const auto roots = rootsByDriver.find(driverOf(bit).bit); roots != rootsByDriver.end())
                        ids.insert(ids.end(), roots->second.begin(), roots->second.end());
            }
        };
        const auto deduplicate = [](std::vector<ClockId>& ids) {
            std::ranges::sort(ids, {}, &ClockId::value);
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        };
        const auto unresolvedClockEndpoint = [&](std::span<const BitRef> bits) -> std::optional<BitRef> {
            const auto endpoint = std::ranges::find_if(bits, [&](const BitRef& bit) {
                return physicalClockSelection(bit, byDriver).unresolved;
            });
            return endpoint == bits.end() ? std::nullopt : std::optional(*endpoint);
        };
        const auto appendPossibleClocks = [&](std::vector<ClockId>& ids) {
            for (std::size_t i = 0; i < model_->clocks.size(); ++i) {
                cancel_.checkpoint();
                ids.push_back(ClockId{static_cast<std::uint32_t>(i)});
            }
        };
        const auto appendStaleCandidates = [&](const constraints::Object& object, ClockMembership& result) {
            const auto appendScope = [&](std::string_view name, const BitRef& source, std::uint64_t declarationId,
                                         const constraints::TclClockEvidence* evidence) {
                auto scope = namedClocks(name, true);
                bool incomplete = false;
                const auto appendSources = [&](std::span<const BitRef> sources) {
                    incomplete |= unresolvedClockEndpoint(sources).has_value();
                    clocksOnAliases(sources, scope);
                };
                if (source.valid())
                    appendSources(std::span{&source, 1});
                if (evidence)
                    appendSources(evidence->endpoints);
                const auto retired = cons_.retiredClocks.find(declarationId);
                const auto* definition = retired == cons_.retiredClocks.end() ? nullptr : &retired->second;
                if (definition)
                    appendSources(definition->sources);
                if (incomplete || scope.empty())
                    appendPossibleClocks(scope);
                deduplicate(scope);
                result.undecided.insert(result.undecided.end(), scope.begin(), scope.end());
                if (!snapshotClock(name, source, declarationId))
                    for (const auto id : scope)
                        result.historical.push_back({id, name, definition,
                                                     evidence ? evidence->properties.get() : nullptr, source.valid()});
            };
            // Retain possible members at both the original source and the reused name.
            if (object.clockDeclarationId != 0 || object.clockSource.valid())
                appendScope(object.name, object.clockSource, object.clockDeclarationId, object.clockEvidence.get());
            else if (object.clockMembers && !object.clockMembers->empty()) {
                for (const auto& member : *object.clockMembers)
                    appendScope(member.name, member.source, member.declarationId, member.evidence.get());
            }
            else
                appendPossibleClocks(result.undecided);
        };
        std::unordered_map<const constraints::ClockQuery*, ClockMembership> queryResults;
        std::set<ClockId> filterPeriodInputs;
        const auto queryClocks = [&](auto&& self, const constraints::ClockQuery& query) -> const ClockMembership& {
            const auto [it, inserted] = queryResults.try_emplace(&query);
            auto& result = it->second;
            if (!inserted)
                return result;
            auto& [ids, undecided, unresolvedEndpoint, stale, historical] = result;
            bool unresolvedPhysicalOperand = false;
            for (const auto& object : query.candidates) {
                cancel_.checkpoint();
                if (!clockSnapshotCurrent(object)) {
                    if (!stale)
                        stale = &object;
                    appendStaleCandidates(object, result);
                    continue;
                }
                if (object.hasPhysicalClockSnapshot() || (!object.clockQuery && object.bits.empty())) {
                    // Keep the saved collection for analysis and examine the
                    // original filter when checking whether a suggestion is safe.
                    if (object.hasPhysicalClockSnapshot() && object.clockQuery)
                        self(self, *object.clockQuery);
                    const auto named = namedClocks(object);
                    ids.insert(ids.end(), named.begin(), named.end());
                }
                else if (object.clockQuery) {
                    const auto& nested = self(self, *object.clockQuery);
                    if (!stale)
                        stale = nested.stale;
                    ids.insert(ids.end(), nested.selected.begin(), nested.selected.end());
                    undecided.insert(undecided.end(), nested.undecided.begin(), nested.undecided.end());
                    historical.insert(historical.end(), nested.historical.begin(), nested.historical.end());
                    if (!unresolvedEndpoint)
                        unresolvedEndpoint = nested.unresolvedEndpoint;
                }
                else {
                    for (const auto& bit : object.bits) {
                        const auto endpoint = std::span{&bit, 1};
                        if (unresolvedClockEndpoint(endpoint)) {
                            if (!unresolvedEndpoint)
                                unresolvedEndpoint = bit;
                            unresolvedPhysicalOperand = true;
                        }
                        else {
                            clocksOnAliases(endpoint, ids);
                        }
                    }
                }
            }
            // A filter may narrow which modeled domains are possible, but cannot make them definite.
            if (unresolvedPhysicalOperand)
                appendPossibleClocks(undecided);
            if (query.nameMatches)
                for (std::size_t i = 0; i < model_->clocks.size(); ++i) {
                    cancel_.checkpoint();
                    const auto& c = model_->clocks[i];
                    const auto matches = [&](std::string_view name) { return query.nameMatches(name, c.declarationId); };
                    if (matches(c.name) || std::ranges::any_of(c.aliases, matches))
                        ids.push_back(ClockId{static_cast<std::uint32_t>(i)});
                }
            std::shared_ptr<const decltype(query.filter)> retainedFilter;
            const auto retainFilter = [&] {
                if (!retainedFilter && query.filter)
                    retainedFilter = std::make_shared<const decltype(query.filter)>(query.filter);
                return retainedFilter;
            };
            if (query.includeGenerated && (!ids.empty() || !undecided.empty() || !historical.empty())) {
                const auto seeds = ids;
                auto possibleSeeds = undecided;
                for (const auto& member : historical)
                    possibleSeeds.push_back(member.reachable);
                for (std::size_t i = 0; i < model_->clocks.size(); ++i) {
                    cancel_.checkpoint();
                    const ClockId id{static_cast<std::uint32_t>(i)};
                    const auto& clock = model_->clock(id);
                    const bool generated = isGeneratedClock(clock);
                    if (!generated && (clock.kind != ClockKind::Divider || clock.name != clock.sourceName))
                        continue;
                    const auto chain = ancestors(id);
                    // The seed already has its own property alternatives. Only descendants
                    // contribute another candidate during expansion.
                    const auto parents = std::span{chain}.subspan(1);
                    const bool confirmedParent = std::ranges::any_of(parents, [&](ClockId c) {
                        return std::ranges::find(seeds, c) != seeds.end();
                    });
                    const bool possibleParent = confirmedParent || std::ranges::any_of(parents, [&](ClockId c) {
                        return std::ranges::find(possibleSeeds, c) != possibleSeeds.end();
                    });
                    if (!generated) {
                        // An inferred fabric divider can enter this expansion
                        // through the proposed create_generated_clock command.
                        if (possibleParent && std::ranges::find(seeds, id) == seeds.end() &&
                            std::ranges::find(possibleSeeds, id) == possibleSeeds.end())
                            rememberClockFilter(id, false, retainFilter(), true);
                        continue;
                    }
                    const bool unavailable = clock.hasUnavailableSource() ||
                        clock.masterTimingIssue == MasterTimingIssue::UnavailableMaster ||
                        clock.masterTimingIssue == MasterTimingIssue::CyclicMaster;
                    if (confirmedParent && !unavailable)
                        ids.push_back(id);
                    else if (possibleParent)
                        undecided.push_back(id);
                }
            }
            deduplicate(ids);
            deduplicate(undecided);
            std::erase_if(undecided, [&](ClockId id) {
                return std::ranges::binary_search(ids, id.value, {}, &ClockId::value);
            });
            if (query.filter) {
                const auto match = [&](ClockId id) {
                    cancel_.checkpoint();
                    bool readsPeriod = false;
                    bool readsDeclaration = false;
                    const auto selected = query.filter([&](const std::string& property) {
                        readsPeriod |= property == "PERIOD";
                        readsDeclaration |= property == "NAME" || property == "MASTER_CLOCK" ||
                                            property == "IS_GENERATED" || property == "IS_USER_GENERATED";
                        return clockProperty(id, property);
                    });
                    if (readsPeriod && !query.filter([&](const std::string& property) {
                            return property == "PERIOD" ? std::nullopt : clockProperty(id, property);
                        }).has_value())
                        filterPeriodInputs.insert(id);
                    if (readsDeclaration)
                        rememberClockFilter(id, selected, retainFilter());
                    return selected;
                };
                std::erase_if(undecided, [&](ClockId id) { return match(id) == false; });
                // A stale member can match by its original properties even if its replacement
                // does not. Keep those alternatives separate through nested filters.
                std::erase_if(historical, [&](const HistoricalClock& member) {
                    cancel_.checkpoint();
                    return query.filter([&](const std::string& property) { return member.property(property); }) == false;
                });
                std::erase_if(ids, [&](ClockId id) {
                    const auto selected = match(id);
                    if (!selected)
                        undecided.push_back(id);
                    return !selected.value_or(false);
                });
            }
            return result;
        };
        for (const auto& path : cons_.multicyclePaths) {
            MulticycleAssessment report{path.location, path.scope, path.cycles, path.hold, path.start, path.transition,
                                        !path.partialSelectors, {}};
            for (const auto& selector : path.selectors) {
                cancel_.checkpoint();
                MulticycleAssessment::Selector entry{selector.option, selector.selection, {}};
                std::vector<ClockId> matches;
                bool complete = true;
                const std::string command = "set_multicycle_path " + selector.option;
                for (const auto& query : selector.clockQueries) {
                    const auto& membership = queryClocks(queryClocks, *query);
                    if (membership.stale)
                        reportStaleClockSelection(*membership.stale, command, path.location);
                    complete &= !membership.selected.empty() && membership.undecided.empty() &&
                                !membership.unresolvedEndpoint && !membership.stale;
                    if (!membership.stale)
                        matches.insert(matches.end(), membership.selected.begin(), membership.selected.end());
                }
                deduplicate(matches);
                for (const auto id : matches)
                    entry.clocks.push_back(model_->clock(id).name);
                if (!complete)
                    sink_.report({"CON-UNMATCHED", path.quiet ? Severity::Info : Severity::Warning,
                                  command + ": clock selection '" + selector.selection + "' could not be fully resolved",
                                  path.location, {}});
                report.matched &= complete;
                report.selectors.push_back(std::move(entry));
            }
            model_->multicyclePaths.push_back(std::move(report));
        }
        const auto collectPeriodSeeds = [&](auto&& self, const constraints::Object& object,
                                            std::vector<ClockId>& ids) -> bool {
            cancel_.checkpoint();
            if (!clockSnapshotCurrent(object))
                return false;
            const bool physicalSnapshot = object.hasPhysicalClockSnapshot();
            if (physicalSnapshot && object.clockMembers->empty())
                return true;
            const auto previous = ids.size();
            if (object.clockQuery && !physicalSnapshot)
                return std::ranges::all_of(object.clockQuery->candidates, [&](const constraints::Object& candidate) {
                    return self(self, candidate, ids);
                });
            if (object.bits.empty() || physicalSnapshot) {
                const auto matched = namedClocks(object);
                ids.insert(ids.end(), matched.begin(), matched.end());
            }
            else {
                for (const auto& bit : object.bits) {
                    if (const auto* trace = traced(bit); trace &&
                        (trace->status != ClockStatus::Resolved || trace->dynamicPolarity))
                        return false;
                    const auto prior = ids.size();
                    clocksOnAliases(std::span{&bit, 1}, ids);
                    if (ids.size() == prior)
                        return false;
                }
            }
            return ids.size() != previous;
        };
        const constraints::ClockPeriodLookup periodLookup = [&](std::span<const constraints::Object> objects,
            constraints::PeriodSelection selection) -> std::optional<double> {
            ClockMembership periods;
            auto& ids = periods.selected;
            auto& undecided = periods.undecided;
            std::vector<ClockId> seeds;
            for (const auto& object : objects) {
                seeds.clear();
                if (!collectPeriodSeeds(collectPeriodSeeds, object, seeds))
                    return std::nullopt;
                if (object.clockQuery && !object.hasPhysicalClockSnapshot()) {
                    const auto& matched = queryClocks(queryClocks, *object.clockQuery);
                    if (matched.stale)
                        return std::nullopt;
                    ids.insert(ids.end(), matched.selected.begin(), matched.selected.end());
                    undecided.insert(undecided.end(), matched.undecided.begin(), matched.undecided.end());
                }
                else {
                    ids.insert(ids.end(), seeds.begin(), seeds.end());
                }
            }
            deduplicate(ids);
            if (ids.empty() || (ids.size() != 1 && selection == constraints::PeriodSelection::Single))
                return std::nullopt;
            if (std::ranges::any_of(undecided, [&](ClockId id) {
                return !std::ranges::binary_search(ids, id.value, {}, &ClockId::value);
            }))
                return std::nullopt;
            std::optional<double> result;
            for (const auto id : ids) {
                const auto period = model_->verifiedPeriod(id);
                if (!period)
                    return std::nullopt;
                if (!result)
                    result = period;
                else
                    result = selection == constraints::PeriodSelection::Minimum ? std::min(*result, *period)
                                                                                : std::max(*result, *period);
            }
            return result;
        };
        std::set<ClockId> deferredPeriodInputs;
        const auto evaluateDeferredTiming = [&](const constraints::DeferredTimingValueRef& expression)
            -> std::optional<double> {
            if (!expression)
                return std::nullopt;
            // Collect operands independently of evaluation. A missing first period
            // can short-circuit a function before its other periods are read.
            std::vector<ClockId> inputs;
            for (const auto& group : expression->periodOperands) {
                for (const auto& object : *group) {
                    cancel_.checkpoint();
                    if (!clockSnapshotCurrent(object))
                        continue;
                    if (object.clockQuery && !object.hasPhysicalClockSnapshot()) {
                        const auto& membership = queryClocks(queryClocks, *object.clockQuery);
                        if (!membership.stale) {
                            inputs.insert(inputs.end(), membership.selected.begin(), membership.selected.end());
                            if (!membership.unresolvedEndpoint)
                                inputs.insert(inputs.end(), membership.undecided.begin(), membership.undecided.end());
                        }
                    }
                    else if (object.bits.empty() || object.hasPhysicalClockSnapshot()) {
                        const auto named = namedClocks(object);
                        inputs.insert(inputs.end(), named.begin(), named.end());
                    }
                    else {
                        clocksOnAliases(object.bits, inputs);
                    }
                }
            }
            deferredPeriodInputs.insert(inputs.begin(), inputs.end());
            const auto evaluated = expression->evaluate(periodLookup);
            if (evaluated && std::isfinite(evaluated->value))
                return evaluated->value;
            return std::nullopt;
        };
        struct UnresolvedLimits {
            std::size_t count = 0;
            std::vector<std::string> endpoints;
        };
        std::map<std::tuple<std::string, std::uint32_t, std::uint32_t>, UnresolvedLimits> unresolved;
        const auto assessLimit = [&](const constraints::DelayLimit& limit, const SourceLocation& location,
                                     bool clockScope) {
            DelayAssessment assessment{location, limit.from, limit.to, limit.unit, std::nullopt, clockScope};
            if (const auto* numeric = std::get_if<double>(&limit.value)) {
                assessment.value = *numeric;
            }
            else {
                assessment.deferred = true;
                assessment.value = evaluateDeferredTiming(std::get<constraints::DeferredTimingValueRef>(limit.value));
            }
            return assessment;
        };
        const auto checkLimits = [&](const auto& exceptions, std::vector<bool>& inactive, bool clockScope) {
            inactive.resize(exceptions.size(), false);
            for (std::size_t i = 0; i < exceptions.size(); ++i) {
                cancel_.checkpoint();
                const auto& e = exceptions[i];
                if (!e.maxDelay)
                    continue;
                const auto& limit = *e.maxDelay;
                auto assessment = assessLimit(limit, e.loc, clockScope);
                const bool resolved = assessment.value.has_value();
                model_->maxDelayLimits.push_back(std::move(assessment));
                if (resolved)
                    continue;
                inactive[i] = true;
                auto& group = unresolved[{e.loc.file, e.loc.line, e.loc.column}];
                ++group.count;
                if (group.endpoints.size() < 3) {
                    auto endpoints = (limit.from.empty() ? "any startpoint" : limit.from) + " -> " +
                                     (limit.to.empty() ? "any endpoint" : limit.to);
                    if (std::ranges::find(group.endpoints, endpoints) == group.endpoints.end())
                        group.endpoints.push_back(std::move(endpoints));
                }
            }
        };
        checkLimits(cons_.clockExceptions, model_->inactiveClockExceptions, true);
        checkLimits(cons_.pathExceptions, model_->inactivePathExceptions, false);
        const auto checkDelayFilters = [&](const constraints::DeclaredDelayLimit& declaration) {
            for (const auto& endpoint : declaration.clockEndpoints)
                if (endpoint.clockQuery)
                    queryClocks(queryClocks, *endpoint.clockQuery);
        };
        for (const auto& declaration : cons_.clockInclusiveMaxDelays) {
            cancel_.checkpoint();
            checkDelayFilters(declaration);
            auto assessment = assessLimit(declaration.limit, declaration.location, declaration.clockScope);
            assessment.clockInclusive = true;
            model_->maxDelayLimits.push_back(std::move(assessment));
        }
        for (const auto& declaration : cons_.boundaryMaxDelays) {
            cancel_.checkpoint();
            checkDelayFilters(declaration);
            auto assessment = assessLimit(declaration.limit, declaration.location, false);
            assessment.boundary = declaration.boundary;
            model_->maxDelayLimits.push_back(std::move(assessment));
        }
        for (const auto& declaration : cons_.minDelays) {
            cancel_.checkpoint();
            checkDelayFilters(declaration);
            model_->minDelayLimits.push_back(assessLimit(declaration.limit, declaration.location, declaration.clockScope));
        }
        const auto sourceOrder = [](const DelayAssessment& entry) {
            return std::tie(entry.location.file, entry.location.line, entry.location.column);
        };
        std::ranges::stable_sort(model_->maxDelayLimits, {}, sourceOrder);
        std::ranges::stable_sort(model_->minDelayLimits, {}, sourceOrder);
        for (auto& [location, group] : unresolved) {
            const auto& [file, line, column] = location;
            sink_.report({"CON-TIMING-UNRESOLVED-LIMIT", Severity::Warning,
                          group.count == 1 ? "set_max_delay has an unresolved numeric limit"
                                           : std::to_string(group.count) + " set_max_delay declarations have unresolved limits",
                          {file, line, column}, std::move(group.endpoints)});
        }
        const auto simpleNameQuery = [](const constraints::ClockQuery& query) -> const constraints::Object* {
            if (query.candidates.size() != 1 || query.nameMatches || query.filter || query.includeGenerated)
                return nullptr;
            const auto& candidate = query.candidates.front();
            return candidate.clockDeclarationLimit && !candidate.clockQuery ? &candidate : nullptr;
        };
        const auto appendQueries = [&](const auto& queries, ClockMembership& membership, const SourceLocation& loc,
                                       const std::string& command, bool group,
                                       std::vector<ClockId>* discarded = nullptr) {
            for (const auto& query : queries) {
                const auto& result = queryClocks(queryClocks, *query);
                if (result.stale) {
                    reportStaleClockSelection(*result.stale, command, loc);
                    if (!group) {
                        if (discarded) {
                            discarded->insert(discarded->end(), result.selected.begin(), result.selected.end());
                            discarded->insert(discarded->end(), result.undecided.begin(), result.undecided.end());
                            for (const auto& member : result.historical)
                                discarded->push_back(member.reachable);
                        }
                        continue;
                    }
                    if (!membership.stale)
                        membership.stale = result.stale;
                }
                membership.undecided.insert(membership.undecided.end(), result.undecided.begin(), result.undecided.end());
                if (group) {
                    for (const auto& member : result.historical)
                        membership.undecided.push_back(member.reachable);
                }
                if (result.unresolvedEndpoint && !membership.unresolvedEndpoint)
                    membership.unresolvedEndpoint = result.unresolvedEndpoint;
                if (result.selected.empty() && result.undecided.empty() &&
                    !result.unresolvedEndpoint && !result.stale) {
                    if (const auto* selector = simpleNameQuery(*query)) {
                        if (!reportFitterJtagClock(selector->name, command, group ? Severity::Info : Severity::Warning, loc))
                            sink_.report({"CON-UNMATCHED", Severity::Warning,
                                          command + ": no clock matches '" + selector->name + "'", loc, {}});
                    }
                    else
                        sink_.report({"CON-UNMATCHED", Severity::Warning, command + ": clock query matches no clocks", loc, {}});
                }
                membership.selected.insert(membership.selected.end(), result.selected.begin(), result.selected.end());
            }
        };
        const auto collectExceptionClocks = [&](const auto& names, const auto& bits, const auto& queries,
                                                 std::vector<ClockId>& ids, const SourceLocation& loc,
                                                 const std::string& command, bool aliases,
                                                 std::vector<ClockId>* possible = nullptr) {
            ClockMembership membership;
            appendQueries(queries, membership, loc, command, false, possible);
            ids = std::move(membership.selected);
            bool unresolvedBit = false;
            for (const auto& bit : bits) {
                const auto endpoint = std::span{&bit, 1};
                if (unresolvedClockEndpoint(endpoint)) {
                    unresolvedBit = true;
                    if (!membership.unresolvedEndpoint)
                        membership.unresolvedEndpoint = bit;
                }
                else if (aliases) {
                    clocksOnAliases(endpoint, ids);
                }
                else {
                    clocksOn(endpoint, ids);
                }
            }
            if (possible) {
                if (unresolvedBit)
                    appendPossibleClocks(*possible);
                possible->insert(possible->end(), membership.undecided.begin(), membership.undecided.end());
                deduplicate(*possible);
            }
            if (membership.unresolvedEndpoint) {
                sink_.report({"CON-UNMATCHED", Severity::Warning, command + ": clock selection reaches an unresolved clock branch",
                              loc, {"unresolved clock source at '" + view_.name(*membership.unresolvedEndpoint) + "'"}});
                return true;
            }
            if (!membership.undecided.empty()) {
                auto confirmed = ids;
                if (aliases) {
                    for (const auto& name : names) {
                        const auto matches = namedClocks(name);
                        confirmed.insert(confirmed.end(), matches.begin(), matches.end());
                    }
                }
                deduplicate(confirmed);
                const auto unknown = std::ranges::find_if(membership.undecided, [&](ClockId id) {
                    if (std::ranges::binary_search(confirmed, id.value, {}, &ClockId::value))
                        return false;
                    return aliases || std::ranges::none_of(names, [&](const std::string& name) {
                        return clockMatches(name, model_->clock(id));
                    });
                });
                if (unknown != membership.undecided.end())
                    sink_.report({"CON-UNMATCHED", Severity::Warning,
                                  command + ": the clock selection has unresolved members",
                                  loc, {"query membership is unknown for clock '" + model_->clock(*unknown).name + "'"}});
            }
            return false;
        };
        std::vector<constraints::TclPathExceptionScope> finalExceptionScopes;
        auto* capturedExceptions = discardedScopes ? &discardedScopes->exceptions :
            cons_.discardedTclScopes.exceptions.empty() ? nullptr : &finalExceptionScopes;
        const auto captureScope = [&](const auto& names, const auto& bits, const auto& queries,
                                      const std::vector<ClockId>& confirmed, const std::vector<ClockId>& possible) {
            auto ids = confirmed;
            ids.insert(ids.end(), possible.begin(), possible.end());
            appendNamedTclClocks(names, ids);
            return captureTclClockSelection(std::move(ids), bits, queries, clocksOnAliases, deduplicate);
        };
        possibleClockExceptions_.resize(cons_.clockExceptions.size());
        for (std::size_t k = 0; k < cons_.clockExceptions.size(); ++k) {
            const auto& e = cons_.clockExceptions[k];
            auto& [from, to] = model_->clockExceptionClocks[k];
            auto& [possibleFrom, possibleTo] = possibleClockExceptions_[k];
            collectExceptionClocks(e.from, e.fromBits, e.fromQueries, from, e.loc, e.command + " -from", false, &possibleFrom);
            collectExceptionClocks(e.to, e.toBits, e.toQueries, to, e.loc, e.command + " -to", false, &possibleTo);
            if (capturedExceptions) {
                constraints::PathException path;
                path.command = e.command;
                path.loc = e.loc;
                capturedExceptions->push_back({
                    std::move(path), captureScope(e.from, e.fromBits, e.fromQueries, from, possibleFrom),
                    captureScope(e.to, e.toBits, e.toQueries, to, possibleTo), false, false});
            }
        }
        for (std::size_t k = 0; k < cons_.pathExceptions.size(); ++k) {
            const auto& e = cons_.pathExceptions[k];
            auto& [from, to] = model_->pathExceptionClocks[k];
            const std::string fromOption = !e.scope.fromEdge ? " -from"
                : (*e.scope.fromEdge == Edge::Pos ? " -rise_from" : " -fall_from");
            const std::string toOption = !e.scope.toEdge ? " -to"
                : (*e.scope.toEdge == Edge::Pos ? " -rise_to" : " -fall_to");
            const bool restricted = e.scope.isRestricted();
            const bool clockOnly = e.from.empty() && e.fromPins.empty() && e.to.empty() && e.through.empty() &&
                                   (e.hasFrom() || e.hasTo());
            std::vector<ClockId> possibleFrom, possibleTo;
            const bool partialFrom = collectExceptionClocks(e.fromClocks, e.fromClockBits, e.fromClockQueries, from,
                                                             e.loc, e.command + fromOption, restricted,
                                                             &possibleFrom);
            const bool partialTo = collectExceptionClocks(e.toClocks, e.toClockBits, e.toClockQueries, to,
                                                           e.loc, e.command + toOption, restricted,
                                                           &possibleTo);
            const auto checkClocks = [&](const auto& names, const auto& bits, const auto& queries,
                                         const std::string& option, std::vector<ClockId>& ids, bool partial) {
                for (const auto& name : names) {
                    const auto matches = namedClocks(name);
                    if (matches.empty()) {
                        if (!reportFitterJtagClock(name, e.command + option, Severity::Warning, e.loc))
                            sink_.report({"CON-UNMATCHED", Severity::Warning,
                                          e.command + option + ": no clock matches '" + name + "'", e.loc, {}});
                    }
                    else
                        ids.insert(ids.end(), matches.begin(), matches.end());
                }
                if (!partial && !bits.empty() && ids.empty() && names.empty() && queries.empty())
                    sink_.report({"CON-UNMATCHED", Severity::Warning,
                                  e.command + option + ": the selected objects have no known clock", e.loc, {}});
                deduplicate(ids);
            };
            if (restricted) {
                checkClocks(e.fromClocks, e.fromClockBits, e.fromClockQueries, fromOption, from, partialFrom);
                checkClocks(e.toClocks, e.toClockBits, e.toClockQueries, toOption, to, partialTo);
            }
            if (capturedExceptions) {
                constraints::PathException path;
                path.command = e.command;
                path.from = e.from;
                path.fromPins = e.fromPins;
                path.to = e.to;
                path.scope = e.scope;
                path.loc = e.loc;
                path.through = e.through;
                capturedExceptions->push_back({
                    std::move(path), captureScope(e.fromClocks, e.fromClockBits, e.fromClockQueries, from, possibleFrom),
                    captureScope(e.toClocks, e.toClockBits, e.toClockQueries, to, possibleTo),
                    !e.hasFrom(), !e.hasTo()});
            }
            const bool unresolvedLimit = model_->inactivePathExceptions[k];
            if (!unresolvedLimit && possibleFrom.empty() && possibleTo.empty())
                continue;
            if (clockOnly) {
                UnresolvedClockException evidence{{from, std::move(possibleFrom), !e.hasFrom()},
                                                  {to, std::move(possibleTo), !e.hasTo()},
                                                  e.scope.fromEdge, e.scope.toEdge, e.scope.checks,
                                                  unresolvedLimit, e.loc};
                if (!restricted) {
                    const auto addNames = [&](const auto& names, std::vector<ClockId>& ids) {
                        for (const auto& name : names) {
                            const auto matches = namedClocks(name);
                            ids.insert(ids.end(), matches.begin(), matches.end());
                        }
                        deduplicate(ids);
                    };
                    addNames(e.fromClocks, evidence.from.confirmed);
                    addNames(e.toClocks, evidence.to.confirmed);
                }
                model_->unresolvedScopedClockExceptions.push_back(std::move(evidence));
            }
            else {
                model_->unresolvedEndpointClocks.emplace(k, std::pair{std::move(possibleFrom), std::move(possibleTo)});
            }
        }
        struct ReferenceClocks {
            std::vector<std::pair<ClockId, bool>> sources;
            bool incomplete = false;
        };
        const auto referenceSources = [&](const BitRef& pin) -> ReferenceClocks {
            std::optional<BitRef> bit = pin;
            bool inverted = false;
            for (int step = 0; bit && step < 256; ++step) {
                cancel_.checkpoint();
                const auto driver = driverOf(*bit);
                if (declaredSourceIssues_.contains(driver.bit))
                    return {};
                if (const auto roots = model_->declaredClockSources.find(driver.bit); roots != model_->declaredClockSources.end()) {
                    std::vector<std::pair<ClockId, bool>> sources;
                    for (const auto id : roots->second)
                        sources.emplace_back(id, inverted);
                    return {std::move(sources)};
                }
                if (const auto* trace = traced(*bit)) {
                    if (trace->status == ClockStatus::Unresolved)
                        return {{}, true};
                    auto sources = trace->sources;
                    for (auto& source : sources)
                        source.second = source.second != inverted;
                    return {std::move(sources)};
                }
                if (const auto roots = rootsByDriver.find(driver.bit); roots != rootsByDriver.end()) {
                    std::vector<std::pair<ClockId, bool>> sources;
                    for (const auto id : roots->second)
                        sources.emplace_back(id, inverted);
                    return {std::move(sources)};
                }
                // An unloaded forwarded pin may still carry an already known
                // clock through a proven leaf and polarity. Only use known roots.
                const auto next = forwardedClockInput(driver);
                if (!next)
                    break;
                inverted = inverted != next->inverted;
                bit = next->bit;
            }
            return {};
        };
        const auto delayClockIds = [&](const constraints::InputDelay& delay) {
            if (delay.clockBits.empty())
                return namedClocks(delay.clock);
            std::vector<ClockId> ids;
            clocksOnAliases(delay.clockBits, ids);
            deduplicate(ids);
            return ids;
        };
        const auto validPortDelay = [&](const std::optional<constraints::DeferredTimingValueRef>& value,
                                        std::string_view command, const SourceLocation& loc) {
            if (!value || evaluateDeferredTiming(*value))
                return true;
            sink_.report({"CON-TIMING-UNRESOLVED-PORT-DELAY", Severity::Warning,
                          std::string(command) + ": numeric delay could not be resolved to a finite value", loc, {}});
            return false;
        };
        for (const auto& delay : cons_.unreferencedPortDelays) {
            cancel_.checkpoint();
            validPortDelay(delay.deferredValue,
                           delay.direction == ir::PortDir::In ? "set_input_delay" : "set_output_delay",
                           delay.loc);
        }
        const auto resolveDelays = [&](const std::vector<constraints::InputDelay>& delays,
                                       std::vector<std::optional<ClockEdge>>& resolved, bool output) {
            const std::string command = output ? "set_output_delay" : "set_input_delay";
            std::set<std::tuple<std::string, std::uint32_t, std::string>> reportedClockOut;
            const auto reportClockOut = [&](const SourceLocation& loc, Severity severity, std::string message) {
                // MAX and MIN from the same preference share the clock references.
                if (reportedClockOut.emplace(loc.file, loc.line, message).second)
                    sink_.report({constraints::kLpfClockOutCode, severity, std::move(message), loc, {}});
            };
            resolved.reserve(delays.size());
            for (const auto& d : delays) {
                cancel_.checkpoint();
                auto& resolvedEdge = resolved.emplace_back();
                if (d.clock.empty() && cons_.quartus) {
                    sink_.report({"CON-PARSE", Severity::Error, command + ": Quartus requires -clock with -reference_pin",
                                  d.loc, {}});
                    continue;
                }
                if (!validPortDelay(d.deferredValue, command, d.loc))
                    continue;
                if (d.lpfLaunchClock && d.referencePin) {
                    const auto launch = referenceSources(*d.lpfLaunchClock);
                    if (launch.incomplete || launch.sources.size() != 1) {
                        reportClockOut(d.loc, Severity::Warning,
                                       "CLOCK_TO_OUT: cannot verify a unique launch clock at CLKNET/CLKPORT '" +
                                           view_.name(*d.lpfLaunchClock) + "'");
                        continue;
                    }
                    const auto [sources, incomplete] = referenceSources(*d.referencePin);
                    if (incomplete || sources.size() != 1) {
                        reportClockOut(d.loc, !incomplete && sources.size() > 1 ? Severity::Error : Severity::Warning,
                                       "CLOCK_TO_OUT: cannot verify a unique clock edge at CLKOUT PORT '" +
                                           d.referenceName + "'");
                        continue;
                    }
                    const auto& [id, inverted] = sources.front();
                    resolvedEdge = ClockEdge{id, inverted ? Edge::Neg : Edge::Pos};
                    continue;
                }
                const auto* selection = d.clockQuery ? &queryClocks(queryClocks, *d.clockQuery) : nullptr;
                if (selection && selection->stale) {
                    reportStaleClockSelection(*selection->stale, command + " -clock", d.loc);
                    continue;
                }
                const auto ids = selection ? selection->selected
                    : d.clock.empty() ? std::vector<ClockId>{} : delayClockIds(d);
                const auto unresolvedEndpoint = selection ? selection->unresolvedEndpoint
                    : unresolvedClockEndpoint(d.clockBits);
                if (ids.size() < 2 && unresolvedEndpoint) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning,
                                  command + ": the -clock query reaches an unresolved clock branch",
                                  d.loc, {"unresolved clock source at '" + view_.name(*unresolvedEndpoint) + "'"}});
                    continue;
                }
                if (selection && selection->selected.size() < 2 && !selection->undecided.empty()) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning,
                                  command + ": the -clock query has unresolved members and requires a unique clock", d.loc,
                                  {"query membership is unknown for clock '" +
                                      model_->clock(selection->undecided.front()).name + "'"}});
                    continue;
                }
                if (ids.size() == 1 && model_->clock(ids.front()).hasUnavailableSource()) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning,
                                  command + ": clock '" + model_->clock(ids.front()).name +
                                      "' has no usable RTL target and provides no reference edge", d.loc, {}});
                    continue;
                }
                if (d.referencePin && (d.clock.empty() || ids.size() == 1)) {
                    auto [sources, incomplete] = referenceSources(*d.referencePin);
                    if (incomplete) {
                        sink_.report({"CON-UNMATCHED", Severity::Warning,
                                      command + ": an unresolved clock branch prevents verifying the edge at reference pin '" +
                                          d.referenceName + "'", d.loc, {}});
                        continue;
                    }
                    if (!ids.empty())
                        std::erase_if(sources, [&](const auto& source) { return source.first != ids.front(); });
                    if (sources.size() == 1) {
                        const auto& [id, inverted] = sources.front();
                        resolvedEdge = ClockEdge{id, d.clockFall != inverted ? Edge::Neg : Edge::Pos};
                    }
                    else if (sources.empty()) {
                        const auto reason = ids.empty() ? "no verified clock reaches"
                            : "clock '" + model_->clock(ids.front()).name + "' does not reach";
                        sink_.report({"CON-UNMATCHED", Severity::Warning,
                                      command + ": " + reason + " reference pin '" + d.referenceName + "'", d.loc, {}});
                    }
                    else {
                        sink_.report({"CON-PARSE", Severity::Error,
                                      command + ": reference pin '" + d.referenceName +
                                          "' does not identify a unique clock and edge", d.loc, {}});
                    }
                    continue;
                }
                if (ids.size() == 1) {
                    resolvedEdge = ClockEdge{ids.front(), d.clockFall ? Edge::Neg : Edge::Pos};
                    continue;
                }
                if (ids.size() > 1) {
                    sink_.report({"CON-PARSE", Severity::Error, command + ": -clock '" + d.clock + "' resolved to " +
                                      std::to_string(ids.size()) + " clocks; exactly one is required", d.loc, {}});
                }
                else if (d.clockQuery && !simpleNameQuery(*d.clockQuery)) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning, command + ": clock query matches no clocks",
                                  d.loc, {}});
                }
                else if (!d.clockBits.empty()) {
                    sink_.report({"CON-UNMATCHED", Severity::Warning,
                                  command + ": get_clocks -of_objects finds no clock on '" +
                                      view_.name(d.clockBits.front()) + "' (no register is clocked through it)",
                                  d.loc, {}});
                }
                else if (!reportFitterJtagClock(d.clock, command, Severity::Warning, d.loc)) {
                    sink_.report({output ? "CDC-OUTPUT-CLOCK" : "CDC-INPUT-CLOCK", Severity::Warning,
                                  command + " refers to unknown clock '" + d.clock +
                                      (output ? "'; the ports are not checked" : "'; the ports keep no clock domain"),
                                  d.loc, {}});
                }
            }
        };
        resolveDelays(cons_.inputDelays, model_->inputDelayClocks, false);
        resolveDelays(cons_.outputDelays, model_->outputDelayClocks, true);
        groupMembership_.assign(cons_.groups.size(), {});
        for (std::size_t g = 0; g < cons_.groups.size(); ++g) {
            const auto& grp = cons_.groups[g];
            auto& membership = groupMembership_[g];
            membership.resize(grp.groups.size());
            for (std::size_t k = 0; k < grp.memberQueries.size(); ++k)
                appendQueries(grp.memberQueries[k], membership[k], grp.loc, "set_clock_groups", true);
            for (std::size_t k = 0; k < grp.memberBits.size() && k < grp.groups.size(); ++k) {
                auto& group = membership[k];
                bool incompletePhysicalSelection = false;
                std::vector<ClockId> selected;
                for (const auto& b : grp.memberBits[k]) {
                    const auto endpoint = std::span{&b, 1};
                    if (unresolvedClockEndpoint(endpoint)) {
                        if (!group.unresolvedEndpoint)
                            group.unresolvedEndpoint = b;
                        incompletePhysicalSelection = true;
                        continue;
                    }
                    // Use a known trace or declaration. A data net cannot
                    // establish a new clock through this lookup.
                    selected.clear();
                    clocksOn(endpoint, selected);
                    if (selected.empty()) {
                        sink_.report({"CON-UNMATCHED", Severity::Warning,
                                      "set_clock_groups: get_clocks -of_objects finds no clock on '" + view_.name(b) +
                                          "' (no register is clocked through it)",
                                      grp.loc, {}});
                        continue;
                    }
                    for (const auto c : selected)
                        if (std::ranges::find(group.selected, c) == group.selected.end())
                            group.selected.push_back(c);
                }
                if (incompletePhysicalSelection)
                    appendPossibleClocks(group.undecided);
            }
            for (const auto& group : membership)
                if (group.unresolvedEndpoint)
                    sink_.report({"CON-GROUP-UNRESOLVED", Severity::Warning,
                                  "set_clock_groups: clock selection reaches an unresolved clock branch",
                                  grp.loc, {"unresolved clock source at '" + view_.name(*group.unresolvedEndpoint) + "'"}});
        }
        if (discardedScopes)
            captureDiscardedTclGroups(discardedScopes->groups, clocksOnAliases, deduplicate);

        const auto resolveScope = [&](const constraints::TclClockSelectionScope& members) {
            std::vector<ClockId> ids;
            for (const auto& name : members.names)
                if (const auto id = model_->find(name); id && model_->clock(*id).name == name)
                    ids.push_back(*id);
            clocksOnAliases(members.targets, ids);
            deduplicate(ids);
            return ids;
        };
        for (const auto& scope : cons_.discardedTclScopes.groups) {
            auto& membership = discardedTclGroupMembership_.emplace_back(model_->clocks.size());
            for (std::size_t group = 0; group < scope.groups.size(); ++group) {
                cancel_.checkpoint();
                for (const auto id : resolveScope(scope.groups[group]))
                    membership[id.index()].push_back(group);
            }
        }
        const auto resolveException = [&](const constraints::TclPathExceptionScope& scope) {
            return std::pair{resolveScope(scope.from), resolveScope(scope.to)};
        };
        std::vector<std::pair<std::vector<ClockId>, std::vector<ClockId>>> finalExceptionClocks;
        finalExceptionClocks.reserve(finalExceptionScopes.size());
        for (const auto& exception : finalExceptionScopes) {
            cancel_.checkpoint();
            finalExceptionClocks.push_back(resolveException(exception));
        }
        for (std::size_t index = 0; index < cons_.discardedTclScopes.exceptions.size(); ++index) {
            cancel_.checkpoint();
            const auto& exception = cons_.discardedTclScopes.exceptions[index];
            auto clocks = resolveException(exception);
            const auto& path = exception.path;
            bool retained = false;
            for (std::size_t i = 0; i < finalExceptionScopes.size(); ++i) {
                const auto& final = finalExceptionScopes[i];
                const auto& current = final.path;
                if (path.command == current.command && path.scope == current.scope &&
                    exception.anyFrom == final.anyFrom && exception.anyTo == final.anyTo &&
                    path.from == current.from && path.fromPins == current.fromPins &&
                    path.to == current.to && path.through == current.through && clocks == finalExceptionClocks[i]) {
                    retained = true;
                    break;
                }
            }
            if (retained)
                continue;
            if (exception.hasEndpoints()) {
                model_->discardedTclEndpointClocks.emplace(index, std::move(clocks));
                continue;
            }
            const auto& scope = path.scope;
            model_->unresolvedScopedClockExceptions.push_back({
                {{}, std::move(clocks.first), exception.anyFrom}, {{}, std::move(clocks.second), exception.anyTo},
                scope.fromEdge, scope.toEdge, scope.checks, true, path.loc});
        }
        collectMissingPeriodInputs(deferredPeriodInputs, model_->deferredTimingInputsWithoutPeriod);
        collectMissingPeriodInputs(filterPeriodInputs, model_->clockFilterInputsWithoutPeriod);
        std::set<ClockId> tclReadClocks;
        for (const auto& entry : cons_.tclClockReads) {
            cancel_.checkpoint();
            const auto& read = entry.first;
            if (!std::holds_alternative<double>(read.value) && !std::holds_alternative<std::vector<double>>(read.value))
                continue;
            if (const auto id = model_->find(read.name); id && model_->clock(*id).name == read.name &&
                model_->clock(*id).source == read.source)
                tclReadClocks.insert(*id);
        }
        collectMissingPeriodInputs(tclReadClocks, model_->tclReadInputsWithoutPeriod);
    }

    void collectMissingPeriodInputs(const std::set<ClockId>& seeds, std::set<ClockId>& missing) const {
        if (seeds.empty())
            return;
        std::unordered_multimap<std::uint32_t, ClockId> captureInputs;
        for (const auto& [input, output] : registerCaptures_)
            captureInputs.emplace(output.value, input);
        std::set<ClockId> visited;
        std::vector<ClockId> inputs(seeds.begin(), seeds.end());
        // A clock declared on a register Q can depend on its capture clock
        // even when it has no generated-clock master.
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            cancel_.checkpoint();
            const auto id = inputs[i];
            if (!visited.insert(id).second)
                continue;
            if (!model_->verifiedPeriod(id))
                missing.insert(id);
            const auto master = model_->clock(id).master;
            if (master.valid())
                inputs.push_back(master);
            const auto [first, last] = captureInputs.equal_range(id.value);
            for (auto it = first; it != last; ++it)
                inputs.push_back(it->second);
        }
    }

    constraints::PortDelayReference portDelayReference(const constraints::InputDelay& delay, ClockEdge edge) const {
        const auto& clock = model_->clock(edge.clock);
        return {clock.name, clock.source, edge.edge, delay.referencePin};
    }

    void captureIoDelayScopes(std::vector<constraints::TclIoDelayScope>& scopes) const {
        for (const bool input : {true, false}) {
            const auto& delays = input ? cons_.inputDelays : cons_.outputDelays;
            const auto& references = input ? model_->inputDelayClocks : model_->outputDelayClocks;
            auto targets = effectivePortDelayTargets(view_, cons_, *model_, input, cancel_);
            for (std::size_t i = 0; i < targets.size(); ++i) {
                cancel_.checkpoint();
                if (!targets[i].empty())
                    scopes.push_back({std::move(targets[i]), delays[i].loc,
                                      portDelayReference(delays[i], *references[i]), input});
            }
        }
    }

    void reportDiscardedIoDelays() const {
        if (cons_.discardedTclScopes.ioDelays.empty())
            return;
        using constraints::FalsePathScope;
        using constraints::InputDelay;
        using constraints::PortDelayReference;
        using BitSlots = std::unordered_map<BitRef, unsigned, graph::BitRefHash>;
        const auto bitKey = [](BitRef bit) { return std::tuple{bit.inst.value, bit.net.value, bit.bit}; };
        const auto referenceKey = [&](const PortDelayReference& reference) {
            return std::tuple{std::string_view{reference.clock}, bitKey(reference.source), reference.edge,
                              reference.pin.has_value(), bitKey(reference.pin.value_or(BitRef{}))};
        };
        const auto referenceLess = [&](const PortDelayReference& a, const PortDelayReference& b) {
            return referenceKey(a) < referenceKey(b);
        };
        using ReferenceSlots = std::map<PortDelayReference, BitSlots, decltype(referenceLess)>;
        std::array<ReferenceSlots, 2> finalSlots{ReferenceSlots{referenceLess}, ReferenceSlots{referenceLess}};
        for (const bool input : {true, false}) {
            const auto& delays = input ? cons_.inputDelays : cons_.outputDelays;
            const auto& references = input ? model_->inputDelayClocks : model_->outputDelayClocks;
            const auto targets = effectivePortDelayTargets(view_, cons_, *model_, input, cancel_);
            for (std::size_t i = 0; i < targets.size(); ++i) {
                cancel_.checkpoint();
                if (targets[i].empty())
                    continue;
                auto& covered = finalSlots[input][portDelayReference(delays[i], *references[i])];
                for (const auto& target : targets[i]) {
                    cancel_.checkpoint();
                    covered[target.bit] |= target.slots;
                }
            }
        }
        const auto falsePaths = constraints::portFalsePathCoverage(cons_, cancel_);
        std::array<BitSlots, 2> falsePathSlots;
        const auto cutSlots = [](unsigned checks) {
            return (checks & FalsePathScope::Hold ? InputDelay::MinSlots : 0u) |
                   (checks & FalsePathScope::Setup ? InputDelay::MaxSlots : 0u);
        };
        for (const auto& [bit, checks] : falsePaths.input) {
            cancel_.checkpoint();
            const auto source = view_.driver(bit);
            if (source.kind == DriverKind::PrimaryInput)
                falsePathSlots[true][source.bit] |= cutSlots(checks);
        }
        for (const auto& [bit, checks] : falsePaths.output) {
            cancel_.checkpoint();
            falsePathSlots[false][bit] |= cutSlots(checks);
        }
        const auto clockInputs = cons_.quartus ? std::unordered_set<BitRef, BitRefHash>{}
                                               : clockInputPorts(view_, *model_, cancel_);
        struct Gap {
            SourceLocation loc;
            std::map<std::string, unsigned> bits;
        };
        const auto slotsFor = [](const BitSlots& slots, BitRef bit) {
            const auto it = slots.find(bit);
            return it == slots.end() ? 0u : it->second;
        };
        const auto describeReference = [&](const PortDelayReference& reference) {
            std::string text = "Previous reference clock '" + reference.clock + "' (";
            text += reference.edge == Edge::Pos ? "rising edge" : "falling edge";
            if (reference.source.valid())
                text += " at '" + view_.name(reference.source) + "'";
            if (reference.pin)
                text += ", reference pin '" + view_.name(*reference.pin) + "'";
            return text + ")";
        };
        std::map<std::tuple<std::string, std::uint32_t, std::uint32_t, bool, std::string>, Gap> gaps;
        for (const auto& scope : cons_.discardedTclScopes.ioDelays) {
            const auto& coverage = finalSlots[scope.input];
            const auto reference = coverage.find(scope.reference);
            Gap* gap = nullptr;
            for (const auto& target : scope.targets) {
                cancel_.checkpoint();
                if (scope.input && clockInputs.contains(target.bit))
                    continue;
                unsigned covered = slotsFor(falsePathSlots[scope.input], target.bit);
                if (reference != coverage.end())
                    covered |= slotsFor(reference->second, target.bit);
                const unsigned missing = target.slots & ~covered;
                if (!missing)
                    continue;
                if (!gap) {
                    const auto [entry, fresh] = gaps.try_emplace(
                        {scope.loc.file, scope.loc.line, scope.loc.column, scope.input, describeReference(scope.reference)});
                    gap = &entry->second;
                    if (fresh)
                        gap->loc = scope.loc;
                }
                gap->bits[view_.name(target.bit)] |= missing;
            }
        }
        const auto describeSlots = [](unsigned slots) {
            std::string description;
            const auto append = [&](unsigned mask, std::string_view name) {
                if (!(slots & mask))
                    return;
                if (!description.empty())
                    description += ", ";
                description += name;
            };
            append(InputDelay::MinSlots & InputDelay::RiseSlots, "min-rise");
            append(InputDelay::MinSlots & InputDelay::FallSlots, "min-fall");
            append(InputDelay::MaxSlots & InputDelay::RiseSlots, "max-rise");
            append(InputDelay::MaxSlots & InputDelay::FallSlots, "max-fall");
            return description;
        };
        for (const auto& [key, gap] : gaps) {
            cancel_.checkpoint();
            const std::string command = std::get<3>(key) ? "set_input_delay" : "set_output_delay";
            std::vector<std::string> notes;
            for (const auto& [bit, slots] : gap.bits) {
                if (notes.size() == 5)
                    break;
                notes.push_back("Port '" + bit + "' is missing " + describeSlots(slots));
            }
            notes.push_back(std::get<4>(key));
            sink_.report({"CON-TCL-DEFERRED-IO-DELAY", Severity::Warning,
                          command + " lost verified timing coverage on " + std::to_string(gap.bits.size()) +
                              " port bit(s) after Tcl re-evaluation",
                          gap.loc, std::move(notes)});
        }
    }

    void appendNamedTclClocks(std::span<const std::string> names, std::vector<ClockId>& ids) const {
        if (names.empty())
            return;
        for (std::size_t c = 0; c < model_->clocks.size(); ++c) {
            cancel_.checkpoint();
            if (std::ranges::any_of(names, [&](const auto& pattern) {
                    return clockMatches(pattern, model_->clocks[c]);
                }))
                ids.push_back(ClockId{static_cast<std::uint32_t>(c)});
        }
    }

    constraints::TclClockSelectionScope captureTclClockSelection(
        std::vector<ClockId> ids, std::span<const BitRef> bits, std::span<const constraints::ClockQueryRef> queries,
        const auto& clocksOnAliases, const auto& deduplicate) const {
        deduplicate(ids);
        constraints::TclClockSelectionScope saved;
        std::unordered_set<BitRef, graph::BitRefHash> seenTargets;
        const auto addTarget = [&](const BitRef& bit) {
            if (bit.valid() && seenTargets.insert(bit).second)
                saved.targets.push_back(bit);
        };
        for (const auto id : ids) {
            const auto& clock = model_->clock(id);
            saved.names.push_back(clock.name);
            if (id.index() < cons_.clocks.size()) {
                for (const auto& bit : cons_.clocks[id.index()].sources)
                    addTarget(bit);
            }
            else
                addTarget(clock.source);
        }
        // Keep queried endpoints where a selected or possible clock
        // was seen, even when that endpoint is downstream of its origin.
        const auto addMatching = [&](std::span<const BitRef> endpoints) {
            std::vector<ClockId> atEndpoint;
            for (const auto& endpoint : endpoints) {
                cancel_.checkpoint();
                atEndpoint.clear();
                clocksOnAliases(std::span{&endpoint, 1}, atEndpoint);
                if (std::ranges::any_of(atEndpoint, [&](ClockId id) {
                        return std::ranges::binary_search(ids, id.value, {}, &ClockId::value);
                    }))
                    addTarget(endpoint);
            }
        };
        const auto addQueries = [&](auto&& self, const constraints::ClockQuery& query) -> void {
            for (const auto& object : query.candidates) {
                addMatching(object.bits);
                if (object.clockEvidence)
                    addMatching(object.clockEvidence->endpoints);
                if (object.clockMembers)
                    for (const auto& member : *object.clockMembers)
                        if (member.evidence)
                            addMatching(member.evidence->endpoints);
                if (object.clockQuery)
                    self(self, *object.clockQuery);
            }
        };
        addMatching(bits);
        for (const auto& query : queries)
            addQueries(addQueries, *query);
        return saved;
    }

    void captureDiscardedTclGroups(std::vector<constraints::TclClockGroupScope>& scopes,
                                   const auto& clocksOnAliases, const auto& deduplicate) const {
        for (std::size_t i = 0; i < cons_.groups.size(); ++i) {
            cancel_.checkpoint();
            const auto& group = cons_.groups[i];
            constraints::TclClockGroupScope scope{{}, group.loc};
            std::vector<bool> assigned(model_->clocks.size());
            bool overlap = false;
            for (std::size_t j = 0; j < group.groups.size(); ++j) {
                const auto& membership = groupMembership_[i][j];
                auto ids = membership.stale ? std::vector<ClockId>{} : membership.selected;
                appendNamedTclClocks(group.groups[j], ids);
                deduplicate(ids);
                for (const auto id : ids) {
                    overlap |= assigned[id.index()];
                    assigned[id.index()] = true;
                }
                ids.insert(ids.end(), membership.undecided.begin(), membership.undecided.end());
                if (membership.stale)
                    ids.insert(ids.end(), membership.selected.begin(), membership.selected.end());
                const auto bits = j < group.memberBits.size() ? std::span<const BitRef>(group.memberBits[j])
                                                            : std::span<const BitRef>{};
                const auto queries = j < group.memberQueries.size()
                    ? std::span<const constraints::ClockQueryRef>(group.memberQueries[j])
                    : std::span<const constraints::ClockQueryRef>{};
                scope.groups.push_back(captureTclClockSelection(std::move(ids), bits, queries, clocksOnAliases, deduplicate));
            }
            if (!overlap)
                scopes.push_back(std::move(scope));
        }
    }

    bool reportFitterJtagClock(const std::string& name, const std::string& command, Severity severity,
                               const SourceLocation& location) const {
        const auto definition = cons_.fitterJtagClocks.find(name);
        if (definition == cons_.fitterJtagClocks.end())
            return false;
        sink_.report({"CON-UNMATCHED", severity,
                      command + ": clock '" + name + "' is declared on the dedicated Quartus JTAG TCK port, "
                                "which is absent from the analyzed RTL",
                      location, {"TCK declaration at " + toString(definition->second)}});
        return true;
    }

    struct ClockExceptionMatch {
        std::string description;
        std::size_t index;
        bool confirmed;
    };

    /// A confirmed exception takes precedence over an unresolved selection on the same direction.
    std::optional<ClockExceptionMatch> exceptionFromTo(ClockId source, ClockId destination) const {
        const auto& m = *model_;
        const auto member = [&](ClockId c, const std::vector<std::string>& names, const std::vector<ClockId>& byBits) {
            return std::ranges::any_of(names, [&](const std::string& p) {
                       return clockMatches(p, m.clocks[c.index()]);
                   }) || std::ranges::find(byBits, c) != byBits.end();
        };
        const auto describe = [&](const constraints::ClockException& e) {
            return e.command + " -from " + m.clock(source).name + " -to " + m.clock(destination).name +
                " (" + toString(e.loc) + ")";
        };
        std::optional<std::size_t> possible;
        for (std::size_t k = 0; k < cons_.clockExceptions.size(); ++k) {
            const auto& e = cons_.clockExceptions[k];
            const auto& [from, to] = m.clockExceptionClocks[k];
            const auto& [possibleFrom, possibleTo] = possibleClockExceptions_[k];
            const bool fromConfirmed = member(source, e.from, from);
            if (!fromConfirmed && std::ranges::find(possibleFrom, source) == possibleFrom.end())
                continue;
            const bool toConfirmed = member(destination, e.to, to);
            if (fromConfirmed && toConfirmed && !m.inactiveClockExceptions[k])
                return ClockExceptionMatch{describe(e), k, true};
            if (!possible && (toConfirmed || std::ranges::find(possibleTo, destination) != possibleTo.end()))
                possible = k;
        }
        if (possible)
            return ClockExceptionMatch{describe(cons_.clockExceptions[*possible]), *possible, false};
        return std::nullopt;
    }

    enum class ClockAncestry { Declared, Timing };

    std::vector<ClockId> ancestors(ClockId c, ClockAncestry scope = ClockAncestry::Declared) const {
        std::vector<ClockId> out{c};
        for (std::size_t guard = 0; guard < model_->clocks.size(); ++guard) {
            const auto& clock = model_->clock(out.back());
            if (scope == ClockAncestry::Timing && !clock.masterTimingKnown())
                break;
            const ClockId m = clock.master;
            if (!m.valid() || std::ranges::find(out, m) != out.end())
                break;
            out.push_back(m);
        }
        return out;
    }

    void computeRelations() {
        auto& m = *model_;
        m.initRelations();
        const std::size_t n = m.clocks.size();

        const auto registerConstraintSources = [&m](const auto& declarations) {
            std::vector<RelationSourceId> sources;
            sources.reserve(declarations.size());
            for (const auto& declaration : declarations)
                sources.push_back(m.registerRelationSources(declaration.loc));
            return sources;
        };
        const auto groupSources = registerConstraintSources(cons_.groups);
        const auto exceptionSources = registerConstraintSources(cons_.clockExceptions);
        const auto discardedGroupSources = registerConstraintSources(cons_.discardedTclScopes.groups);
        std::vector<RelationSourceId> clockSources;
        clockSources.reserve(n);
        for (const auto& clock : m.clocks)
            clockSources.push_back(m.registerRelationSources(clock.definedAt));

        std::vector<std::vector<ClockId>> timingAncestry;
        timingAncestry.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            cancel_.checkpoint();
            timingAncestry.push_back(ancestors(ClockId{static_cast<std::uint32_t>(i)}, ClockAncestry::Timing));
        }

        struct GroupChoice {
            int group; // -1 if unassigned
            ClockId via;
        };
        struct Resolved {
            std::size_t index;
            std::vector<int> directGroup; // clock -> group, -1 if unassigned
            std::vector<std::vector<GroupChoice>> possibleGroups;
            bool possibleOverlap = false;
            bool staleMembership = false;
        };
        std::vector<Resolved> asynchronousGroups;
        std::vector<Resolved> exclusiveGroups;
        const auto rootOf = [&](ClockId c) { return timingAncestry[c.index()].back(); };
        for (std::size_t gi = 0; gi < cons_.groups.size(); ++gi) {
            cancel_.checkpoint();
            const auto& g = cons_.groups[gi];
            Resolved r{gi, std::vector<int>(n, -1), {}};
            r.staleMembership = std::ranges::any_of(groupMembership_[gi],
                [](const ClockMembership& group) { return group.stale != nullptr; });
            std::vector<std::vector<int>> undecidedGroups;
            std::vector<std::vector<ClockId>> members(g.groups.size());
            bool overlap = false;
            for (std::size_t k = 0; k < g.groups.size(); ++k) {
                std::vector<bool> matched(n, false);
                for (const ClockId c : groupMembership_[gi][k].selected)
                    matched[c.index()] = true;
                for (const auto& pattern : g.groups[k]) {
                    bool any = false;
                    for (std::size_t c = 0; c < n; ++c)
                        if (clockMatches(pattern, m.clocks[c])) {
                            matched[c] = true;
                            any = true;
                        }
                    if (!any && !reportFitterJtagClock(pattern, "set_clock_groups", Severity::Info, g.loc))
                        sink_.report({"CON-UNMATCHED", Severity::Warning,
                                      "set_clock_groups: no clock matches '" + pattern + "'", g.loc, {}});
                }
                for (const auto id : groupMembership_[gi][k].undecided) {
                    if (matched[id.index()])
                        continue;
                    if (undecidedGroups.empty())
                        undecidedGroups.resize(n);
                    auto& groups = undecidedGroups[id.index()];
                    if (groups.empty() || groups.back() != static_cast<int>(k))
                        groups.push_back(static_cast<int>(k));
                }
                for (std::size_t c = 0; c < n; ++c) {
                    if (!matched[c])
                        continue;
                    members[k].push_back(ClockId{static_cast<std::uint32_t>(c)});
                    auto& group = r.directGroup[c];
                    if (group >= 0) {
                        sink_.report({"CON-GROUP-OVERLAP", Severity::Warning,
                                      "set_clock_groups: clock '" + m.clocks[c].name +
                                          "' is in more than one group; the declaration was skipped",
                                      g.loc, {}});
                        group = -2;
                        overlap = true;
                    }
                    else if (group == -1) {
                        group = static_cast<int>(k);
                    }
                }
            }
            if (overlap)
                continue;

            if (!undecidedGroups.empty()) {
                const bool membershipDiagnosed = r.staleMembership || std::ranges::any_of(groupMembership_[gi],
                    [](const ClockMembership& group) { return group.unresolvedEndpoint.has_value(); });
                ClockId firstUndecided;
                for (std::size_t c = 0; c < n; ++c) {
                    const auto& groups = undecidedGroups[c];
                    if (groups.empty())
                        continue;
                    if (!firstUndecided.valid())
                        firstUndecided = ClockId{static_cast<std::uint32_t>(c)};
                    if (groups.size() > 1 || r.directGroup[c] >= 0) {
                        if (!membershipDiagnosed)
                            sink_.report({"CON-GROUP-UNRESOLVED", Severity::Warning,
                                          "set_clock_groups: clock '" + m.clocks[c].name +
                                              "' may be in more than one group. The declaration cannot establish a clock relation.",
                                          g.loc, {}});
                        r.possibleOverlap = true;
                    }
                }
                if (!r.possibleOverlap && !membershipDiagnosed)
                    sink_.report({"CON-GROUP-UNRESOLVED", Severity::Warning,
                                  "set_clock_groups: clock query membership is unresolved",
                                  g.loc, {"query membership is unknown for clock '" + m.clock(firstUndecided).name + "'"}});
                r.possibleGroups.resize(n);
                for (std::size_t c = 0; c < n; ++c) {
                    auto& groups = r.possibleGroups[c];
                    GroupChoice fallback{-1, {}};
                    for (const auto ancestor : timingAncestry[c]) {
                        if (const int direct = r.directGroup[ancestor.index()]; direct >= 0) {
                            // A valid resolution cannot also put this clock in an optional second group.
                            fallback = {direct, ancestor};
                            break;
                        }
                        for (const int group : undecidedGroups[ancestor.index()])
                            groups.push_back({group, ancestor});
                    }
                    groups.push_back(fallback);
                }
            }

            if (g.groups.size() == 1 && !r.staleMembership) {
                sink_.report({"CON-GROUP-SINGLE", Severity::Info,
                              "set_clock_groups with a single group: its clocks are treated as " +
                                  std::string(g.kind == constraints::GroupKind::Asynchronous ? "asynchronous"
                                                                                             : "exclusive") +
                                  " to all other clocks (and to the clocks derived from those)",
                              g.loc, {}});
            }
            else if (g.kind == constraints::GroupKind::Asynchronous && !r.possibleOverlap && !r.staleMembership) {
                for (std::size_t k = 0; k < members.size(); ++k)
                    for (std::size_t l = k + 1; l < members.size(); ++l)
                        for (const auto a : members[k])
                            for (const auto b : members[l]) {
                                const auto root = rootOf(a);
                                if (root != rootOf(b))
                                    continue;
                                sink_.report({"CON-GROUP-RELATED", Severity::Info,
                                              "set_clock_groups -asynchronous separates '" + m.clock(a).name +
                                                  "' and '" + m.clock(b).name +
                                                  "', which are derived from the same clock '" +
                                                  m.clock(root).name + "'",
                                              g.loc, {}});
                            }
            }
            auto& groups = g.kind == constraints::GroupKind::Asynchronous ? asynchronousGroups : exclusiveGroups;
            groups.push_back(std::move(r));
        }

        const auto groupOf = [&](const Resolved& r, ClockId c, ClockId& via) {
            for (const ClockId a : timingAncestry[c.index()])
                if (const int g = r.directGroup[a.index()]; g >= 0) {
                    via = a;
                    return g;
                }
            return -1;
        };
        struct GroupMatch {
            std::size_t index;
            ClockId viaA, viaB;
            bool certain;
        };
        const auto precedes = [&](ClockId assignment, ClockId fallback, ClockId endpoint) {
            const auto& ancestry = timingAncestry[endpoint.index()];
            return std::ranges::find(ancestry, assignment) < std::ranges::find(ancestry, fallback);
        };
        const auto matchGroup = [&](std::span<const Resolved> groups, ClockId a, ClockId b) -> std::optional<GroupMatch> {
            std::optional<GroupMatch> possible;
            for (const auto& group : groups) {
                ClockId viaA;
                ClockId viaB;
                const int ga = groupOf(group, a, viaA);
                const int gb = groupOf(group, b, viaB);
                // A single group separates its members from all other clocks.
                const bool single = cons_.groups[group.index].groups.size() == 1;
                const auto separates = [&](int lhs, int rhs) {
                    return lhs != rhs && (single || (lhs >= 0 && rhs >= 0));
                };
                if (group.possibleGroups.empty()) {
                    if (separates(ga, gb)) {
                        if (!group.staleMembership)
                            return GroupMatch{group.index, viaA, viaB, true};
                        if (!possible)
                            possible = GroupMatch{group.index, viaA, viaB, false};
                    }
                    continue;
                }
                bool canSeparate = false;
                bool canStayTogether = false;
                for (const auto& lhs : group.possibleGroups[a.index()])
                    for (const auto& rhs : group.possibleGroups[b.index()]) {
                        // A shared ancestor must have the same assignment for both clocks.
                        if (lhs.via == rhs.via ? lhs.group != rhs.group
                            : precedes(lhs.via, rhs.via, b) || precedes(rhs.via, lhs.via, a))
                            continue;
                        const bool separated = separates(lhs.group, rhs.group);
                        canSeparate |= separated;
                        canStayTogether |= !separated;
                    }
                if (canSeparate && !canStayTogether && !group.possibleOverlap && !group.staleMembership)
                    return GroupMatch{group.index, viaA, viaB, true};
                if (canSeparate && !possible)
                    possible = GroupMatch{group.index, viaA, viaB, false};
            }
            return possible;
        };
        const auto discardedTclGroup = [&](std::size_t a, std::size_t b) -> std::optional<std::size_t> {
            for (std::size_t g = 0; g < discardedTclGroupMembership_.size(); ++g) {
                const auto& scope = cons_.discardedTclScopes.groups[g];
                const auto& membership = discardedTclGroupMembership_[g];
                const auto groupsOf = [&](std::size_t clock) -> std::span<const std::size_t> {
                    for (const auto ancestor : timingAncestry[clock])
                        if (const auto& groups = membership[ancestor.index()]; !groups.empty())
                            return groups;
                    return {};
                };
                const auto lhs = groupsOf(a);
                const auto rhs = groupsOf(b);
                if (lhs.empty() || rhs.empty()) {
                    if (scope.groups.size() == 1 && lhs.empty() != rhs.empty())
                        return g;
                }
                else if (lhs.size() != 1 || rhs.size() != 1 || lhs.front() != rhs.front())
                    return g;
            }
            return std::nullopt;
        };
        const auto describeGroup = [&](std::size_t index) {
            const auto& group = cons_.groups[index];
            const auto kind = group.kind;
            return std::string("set_clock_groups ") +
                   (kind == constraints::GroupKind::Asynchronous          ? "-asynchronous"
                    : kind == constraints::GroupKind::LogicallyExclusive ? "-logically_exclusive"
                                                                          : "-physically_exclusive") +
                   " at " + toString(group.loc);
        };
        const auto groupReason = [&](const GroupMatch& match, ClockId a, ClockId b) {
            auto why = describeGroup(match.index);
            if (match.viaA.valid() && match.viaA != a)
                why += " (via master clock '" + m.clock(match.viaA).name + "' of '" + m.clock(a).name + "')";
            if (match.viaB.valid() && match.viaB != b)
                why += " (via master clock '" + m.clock(match.viaB).name + "' of '" + m.clock(b).name + "')";
            return why;
        };
        struct Conflict {
            std::size_t count = 0;
            std::vector<std::string> examples;
            RelationSourceId sources;
        };
        std::map<std::pair<std::size_t, std::size_t>, Conflict> conflicts;

        for (std::size_t i = 0; i < n; ++i) {
            cancel_.checkpoint();
            for (std::size_t j = i + 1; j < n; ++j) {
                const ClockId a{static_cast<std::uint32_t>(i)};
                const ClockId b{static_cast<std::uint32_t>(j)};
                const auto asynchronous = matchGroup(asynchronousGroups, a, b);
                const auto exclusive = matchGroup(exclusiveGroups, a, b);
                if ((asynchronous && !asynchronous->certain) || (exclusive && !exclusive->certain)) {
                    const auto& uncertain = asynchronous && !asynchronous->certain ? *asynchronous : *exclusive;
                    m.setUnverifiedTiming(a, b, "unresolved clock group membership in " + describeGroup(uncertain.index),
                                          groupSources[uncertain.index]);
                    continue;
                }
                if (asynchronous && exclusive) {
                    const auto [it, added] = conflicts.try_emplace(std::pair{asynchronous->index, exclusive->index});
                    auto& conflict = it->second;
                    if (added)
                        conflict.sources = m.registerRelationSources(cons_.groups[asynchronous->index].loc,
                                                                     cons_.groups[exclusive->index].loc);
                    ++conflict.count;
                    if (conflict.examples.size() < 3)
                        conflict.examples.push_back("Clock pair '" + m.clock(a).name + "' and '" + m.clock(b).name + "'");
                    m.setGroupConflict(a, b, "conflicting clock groups: " + groupReason(*asynchronous, a, b) +
                                             " and " + groupReason(*exclusive, a, b), conflict.sources);
                    continue;
                }
                if (asynchronous || exclusive) {
                    const auto& match = asynchronous ? *asynchronous : *exclusive;
                    m.setRelation(a, b, asynchronous ? ClockRelation::Asynchronous : ClockRelation::Exclusive,
                                  groupReason(match, a, b), groupSources[match.index]);
                    continue;
                }

                const auto& ancA = timingAncestry[i];
                const auto& ancB = timingAncestry[j];
                if (hasUnverifiedRegisterPeriod(m.clock(ancA.back())) || hasUnverifiedRegisterPeriod(m.clock(ancB.back()))) {
                    const auto rootId = hasUnverifiedRegisterPeriod(m.clock(ancA.back())) ? ancA.back() : ancB.back();
                    const auto& root = m.clock(rootId);
                    const auto cause = root.masterTimingIssue == MasterTimingIssue::RegisterPeriodConflict
                        ? "' has a declared period that conflicts with its register capture rate"
                        : "' has an unverified register capture period";
                    m.setUnverifiedTiming(a, b, "clock '" + root.name + cause, clockSources[rootId.index()]);
                }
                else if (std::ranges::find(ancB, a) != ancB.end()) {
                    m.setRelation(a, b, ClockRelation::Synchronous,
                                  "'" + m.clocks[j].name + "' is derived from '" + m.clocks[i].name + "'", clockSources[j]);
                }
                else if (std::ranges::find(ancA, b) != ancA.end()) {
                    m.setRelation(a, b, ClockRelation::Synchronous,
                                  "'" + m.clocks[i].name + "' is derived from '" + m.clocks[j].name + "'", clockSources[i]);
                }
                else if (ancA.back() == ancB.back()) {
                    m.setRelation(a, b, ClockRelation::Synchronous,
                                  "both are derived from '" + m.clocks[ancA.back().index()].name + "'",
                                  clockSources[ancA.back().index()]);
                }
                else if (m.clock(a).generatorPeriodUnverified || m.clock(b).generatorPeriodUnverified) {
                    const auto clock = m.clock(a).generatorPeriodUnverified ? a : b;
                    m.setUnverifiedTiming(a, b, "clock '" + m.clock(clock).name + "' depends on unverified generator timing",
                                          clockSources[clock.index()]);
                }
                else if (ambiguousDividers_.contains(ancA.back().value) || ambiguousDividers_.contains(ancB.back().value)) {
                    const auto root = ambiguousDividers_.contains(ancA.back().value) ? ancA.back() : ancB.back();
                    m.setUnverifiedTiming(a, b, "an inferred divider has multiple possible source clock edges",
                                          clockSources[root.index()]);
                }
                else if (!m.clock(ancA.back()).masterTimingKnown() || !m.clock(ancB.back()).masterTimingKnown()) {
                    const ClockId root = !m.clock(ancA.back()).masterTimingKnown() ? ancA.back() : ancB.back();
                    const auto& unverified = m.clock(root);
                    std::string reason;
                    if (unverified.masterTimingIssue == MasterTimingIssue::SourcePolarity)
                        reason = "generated clock '" + unverified.name + "' receives its master in both polarities";
                    else if (unverified.masterTimingIssue == MasterTimingIssue::FixedSource)
                        reason = "clock '" + unverified.name + "' has fixed RTL targets";
                    else if (unverified.masterTimingIssue == MasterTimingIssue::NonBinarySource)
                        reason = "clock '" + unverified.name + "' has non-binary RTL clock logic";
                    else if (unverified.masterTimingIssue == MasterTimingIssue::UnresolvedSource)
                        reason = (unverified.kind == ClockKind::Generated ? "generated clock '" : "clock '") +
                                 unverified.name + "' has an unresolved source or master clock branch";
                    else if (unverified.masterTimingIssue == MasterTimingIssue::CyclicMaster)
                        reason = "clock '" + unverified.name + "' depends on a master clock cycle";
                    else if (unverified.masterTimingIssue == MasterTimingIssue::UnavailableMaster)
                        reason = "clock '" + unverified.name + "' has no usable master clock ancestry";
                    else if (unverified.masterTimingIssue == MasterTimingIssue::VendorWaveform)
                        reason = "clock '" + unverified.name + "' has invalid configured waveform settings";
                    else
                        reason = "clock '" + unverified.name + "' can change through " + std::string(masterTimingReason(root));
                    m.setUnverifiedTiming(a, b, std::move(reason), clockSources[root.index()]);
                }
                else if (const auto scope = discardedTclGroup(i, j)) {
                    m.setUnverifiedTiming(a, b, "clock group discarded during Tcl re-evaluation at " +
                                              toString(cons_.discardedTclScopes.groups[*scope].loc),
                                          discardedGroupSources[*scope]);
                }
                else {
                    auto describe = [&](const Clock& c) {
                        std::string s = "'" + c.name + "' (" + std::string(toString(c.kind));
                        if (!c.sourceName.empty())
                            s += " " + c.sourceName;
                        return s + ")";
                    };
                    m.setRelation(a, b, ClockRelation::Unknown,
                                  "independent sources " + describe(m.clocks[ancA.back().index()]) + " and " +
                                      describe(m.clocks[ancB.back().index()]) +
                                      "; no set_clock_groups or generated-clock constraint relates them");
                }

                // A clock-level exception can override the structural relationship in one direction.
                const bool synchronous = m.relation(a, b) == ClockRelation::Synchronous;
                const auto applyException = [&](ClockId source, ClockId destination) {
                    if (auto match = exceptionFromTo(source, destination)) {
                        if (match->confirmed) {
                            match->description += ": crossings in this direction are declared asynchronous";
                            if (synchronous)
                                match->description += " (the clocks are related, but these paths are not timed)";
                            m.setDirectionalRelation(source, destination, ClockRelation::Asynchronous,
                                                     std::move(match->description), exceptionSources[match->index]);
                        }
                        else if (m.relation(source, destination) == ClockRelation::Unknown &&
                                 m.permitsSyncInference(source, destination)) {
                            m.setDirectionalUnverifiedTiming(source, destination,
                                                             "unresolved clock exception " + match->description,
                                                             exceptionSources[match->index]);
                        }
                    }
                };
                applyException(a, b);
                applyException(b, a);
            }
        }
        for (auto& [groups, conflict] : conflicts) {
            const auto [asynchronous, exclusive] = groups;
            std::vector<std::string> notes{describeGroup(asynchronous), describeGroup(exclusive)};
            notes.insert(notes.end(), conflict.examples.begin(), conflict.examples.end());
            sink_.report({"CON-GROUP-CONFLICT", Severity::Warning,
                          "asynchronous and exclusive clock groups disagree for " + std::to_string(conflict.count) +
                              (conflict.count == 1 ? " clock pair" : " clock pairs"),
                          cons_.groups[exclusive].loc, std::move(notes)});
        }
    }

    void reportSummary() {
        const auto& m = *model_;
        const std::size_t n = m.clocks.size();
        for (std::size_t i = 0; i < n; ++i) {
            cancel_.checkpoint();
            for (std::size_t j = i + 1; j < n; ++j) {
                const ClockId a{static_cast<std::uint32_t>(i)};
                const ClockId b{static_cast<std::uint32_t>(j)};
                if (!m.hasUnknownRelation(a, b) || !m.clock(a).registers() || !m.clock(b).registers())
                    continue;
                const bool forward = m.relation(a, b) == ClockRelation::Unknown;
                const bool reverse = m.relation(b, a) == ClockRelation::Unknown;
                const auto from = forward ? a : b;
                const auto to = forward ? b : a;
                const auto pair = forward && reverse ? "'" + m.clock(from).name + "' and '" + m.clock(to).name + "'"
                                                    : "'" + m.clock(from).name + "' to '" + m.clock(to).name + "'";
                sink_.report({"CLK-RELATION-UNKNOWN", Severity::Info,
                              "relation of clocks " + pair + " is unknown: " + m.reason(from, to), {}, {}});
            }
        }
        for (const auto& c : m.clocks)
            if ((c.kind == ClockKind::Constraint || c.kind == ClockKind::Generated) && c.source.valid() &&
                c.registers() == 0 && !std::ranges::any_of(m.clocks, [&](const Clock& o) {
                    return o.master.valid() && &m.clocks[o.master.index()] == &c;
                }))
                sink_.report({"CLK-UNUSED", Severity::Info,
                              "constrained clock '" + c.name + "' does not clock any register", c.definedAt, {}});
        if (m.latchCount > 0)
            sink_.report({"CLK-LATCHES", Severity::Info,
                          std::to_string(m.latchCount) +
                              " latch(es) are level-sensitive; their clock domains are not analyzed in this version",
                          {}, {}});
    }

    const graph::DesignView& view_;
    const constraints::ConstraintSet& cons_;
    DiagnosticSink& sink_;
    const CancellationToken& cancel_;
    std::shared_ptr<ClockModel> model_;
    std::unordered_set<std::uint64_t> liveClockDeclarations_;
    graph::ConstantEvaluator constantLevels_;
    std::unordered_map<BitRef, graph::ClockSourceIssue, BitRefHash> declaredSourceIssues_;
    std::set<std::string> unusedInterface_; ///< unresolved reasons: an unconnected clock input of a vendor model
    struct HistoricalClock {
        ClockId reachable;
        std::string_view name;
        const constraints::RetiredClock* definition;
        const constraints::TclClockProperties* properties;
        bool physical;

        std::optional<constraints::ClockProperty> property(std::string key) const {
            std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            if (properties)
                if (const auto value = properties->find(key); value != properties->end())
                    return value->second;
            if (key == "NAME")
                return std::string(name);
            if (key == "CLASS")
                return "clock";
            if (key == "IS_VIRTUAL" && (definition || physical))
                return definition && definition->sources.empty() ? "1" : "0";
            if (definition) {
                if (key == "IS_GENERATED" || key == "IS_USER_GENERATED")
                    return definition->generated ? "1" : "0";
                if (key == "PERIOD" && definition->verifiedPeriod)
                    return *definition->verifiedPeriod;
            }
            return std::nullopt;
        }
    };
    struct ClockMembership {
        std::vector<ClockId> selected;
        std::vector<ClockId> undecided;
        std::optional<BitRef> unresolvedEndpoint;
        const constraints::Object* stale = nullptr;
        std::vector<HistoricalClock> historical;
    };
    std::vector<std::vector<ClockMembership>> groupMembership_;
    std::vector<std::vector<std::vector<std::size_t>>> discardedTclGroupMembership_;
    std::vector<std::pair<std::vector<ClockId>, std::vector<ClockId>>> possibleClockExceptions_;

    std::unordered_map<BitRef, ClockId, BitRefHash> primary_;
    std::unordered_map<BitRef, ClockId, BitRefHash> divider_;
    std::unordered_map<BitRef, ClockId, BitRefHash> gateClocks_;
    std::unordered_map<BitRef, ClockId, BitRefHash> muxClocks_;
    std::unordered_map<std::uint32_t, std::pair<ClockId, bool>> gateSources_;
    std::unordered_set<std::uint32_t> ambiguousDividers_;
    struct VendorWaveform {
        double phaseNs;
        double dutyRatio;
    };
    struct PeriodRule {
        double factor;
        double configuredInput;
        const constraints::ClockDef* definition = nullptr;
        std::optional<bool> sourceInverted = false; ///< nullopt means the selected master reaches the source in both polarities
        std::optional<VendorWaveform> vendorWaveform = std::nullopt;
    };
    std::map<std::uint32_t, PeriodRule> ratio_;
    std::vector<std::pair<ClockId, ClockId>> registerCaptures_; ///< capture and output clocks of timed RTL registers
    struct InputPeriodMismatch {
        std::string clock;
        ClockId input;
        double configured, actual;
    };
    std::vector<InputPeriodMismatch> inputPeriodMismatch_;
    std::unordered_map<BitRef, ClockId, BitRefHash> blackBox_;
    std::unordered_map<std::string, ClockId> sharedBlackBox_; ///< OPENCDC_CLOCK_SHARED key -> clock
    std::unordered_set<BitRef, BitRefHash> unverifiedClocks_;
    std::unordered_set<BitRef, BitRefHash> outOfRangeClockReads_;
    std::unordered_set<BitRef, BitRefHash> knownRoots_;
    std::unordered_map<BitRef, Trace, BitRefHash> memo_;
    std::unordered_set<BitRef, BitRefHash> inProgress_;
    std::vector<std::pair<ClockId, std::size_t>> generated_;
};

} // namespace

std::shared_ptr<const ClockModel> analyzeClocks(const graph::DesignView& view,
                                                const constraints::ConstraintSet& constraints, DiagnosticSink& sink,
                                                const CancellationToken& cancel) {
    Analyzer a(view, constraints, sink, cancel);
    return a.run();
}

constraints::TclClockBindings traceTclClockBindings(const graph::DesignView& view,
                                                    const constraints::ConstraintSet& constraints,
                                                    const CancellationToken& cancel) {
    CollectingDiagnosticSink ignored;
    Analyzer probe(view, constraints, ignored, cancel);
    return probe.clockBindingsForTcl();
}

std::set<constraints::TclClockRead> invalidatedTclClockReads(
    const graph::DesignView& view, const constraints::ConstraintSet& constraints, const CancellationToken& cancel,
    constraints::TclReplayScopes* discardedScopes, bool keepRelationScopes) {
    CollectingDiagnosticSink ignored;
    Analyzer probe(view, constraints, ignored, cancel);
    return probe.invalidatedTclReads(discardedScopes, keepRelationScopes);
}

bool generatedClockHasUnverifiedControl(const graph::DesignView& view, const constraints::ConstraintSet& constraints,
                                     std::size_t definition, std::size_t master, const CancellationToken& cancel) {
    CollectingDiagnosticSink ignored;
    Analyzer probe(view, constraints, ignored, cancel);
    return probe.checkControlForTcl(definition, master);
}

} // namespace opencdc::clock
