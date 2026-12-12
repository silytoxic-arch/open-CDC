#include "cdc/CdcAnalyzer.h"

#include "cdc/AnalyzerState.h"
#include "clock/ClockAnalyzer.h"
#include "ir/Dump.h"

#include <algorithm>
#include <array>
#include <span>
#include <functional>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace opencdc::cdc {

using clock::ClockEdge;
using clock::ClockRelation;
using constraints::FalsePathScope;
using graph::BitRef;
using graph::DriverKind;
using namespace opencdc::ir;

// ----------------------------------------------------------------------
// State helpers
// ----------------------------------------------------------------------

namespace detail {

std::optional<BitRef> State::pinBit(std::size_t g, Pin pin, std::uint32_t bit) const {
    const auto [inst, r] = sg.localRegister(g);
    const auto& reg = view.bodyOf(inst).registers[r];
    switch (pin) {
        case Pin::Data: return view.bitOf(inst, sg.dataSignal(g), bit);
        case Pin::Enable: return reg.enable ? view.bitOf(inst, *reg.enable, 0) : std::nullopt;
        case Pin::SyncReset: return reg.syncReset ? view.bitOf(inst, reg.syncReset->signal, 0) : std::nullopt;
        case Pin::AsyncReset:
            return bit < reg.asyncResets.size() ? view.bitOf(inst, reg.asyncResets[bit].effectiveSignal(), 0) : std::nullopt;
    }
    return std::nullopt;
}

const BitSet* State::exactSourcesAt(const BitRef& pin, bool bounded) {
    return traceSources(pin, SourceRole::Any, bounded, exactSources_);
}

const BitSet* State::endpointSourcesAt(const BitRef& pin, bool bounded) {
    return traceSources(pin, SourceRole::Endpoint, bounded, endpointSources_);
}

const BitSet* State::exactSelectSourcesAt(const BitRef& pin) {
    return traceSources(pin, SourceRole::Select, true, exactSelectSources_);
}

const BitSet* State::exactDataSourcesAt(const BitRef& pin) {
    return traceSources(pin, SourceRole::Data, true, exactDataSources_);
}

const BitSet* State::traceSources(const BitRef& pin, SourceRole role, bool bounded, SourceTraceCache& cache) {
    const auto root = view.driver(pin).bit;
    if (const auto prior = cache.sources.find(root); prior != cache.sources.end())
        return &prior->second;
    if (bounded && cache.overBudget.contains(root))
        return nullptr;
    // Register pin cones can be much larger than the port cones using this walk.
    // Keep the conservative dependency when bounded fanout tracing cannot settle it.
    constexpr std::size_t maxTraceInputs = 8192;
    std::size_t traceInputs = 0;
    BitSet bits;
    std::vector<std::pair<BitRef, bool>> pending{{root, role != SourceRole::Select}};
    std::array<BitSet, 2> seen;
    while (!pending.empty()) {
        checkpoint();
        const auto [bit, selected] = pending.back();
        pending.pop_back();
        const auto driver = view.driver(bit);
        if (!seen[selected].insert(driver.bit).second)
            continue;
        const bool otherSource = role != SourceRole::Any &&
                                  (driver.kind == DriverKind::Latch || driver.kind == DriverKind::UnresolvedInstance);
        if (driver.kind == DriverKind::Register || driver.kind == DriverKind::PrimaryInput || otherSource) {
            if (selected)
                bits.insert(driver.bit);
        }
        else if (driver.kind == DriverKind::Cell) {
            if (bounded && selected) {
                const auto& cell = view.bodyOf(driver.bit.inst).cells[driver.index];
                if (sg.hasFixedReadIndex(driver.bit.inst, driver.index)) {
                    ++traceInputs;
                }
                else if (cell.kind == CellKind::DynSelect) {
                    const auto data = sg.indexedData(driver.bit.inst, driver.index, driver.bit.bit);
                    if (data.count)
                        traceInputs += static_cast<std::size_t>(data.count) + cell.inputs[1].width();
                }
                else if (cell.kind == CellKind::DynInsert) {
                    ++traceInputs; // the base or the proven replacement
                    if (!sg.hasFixedWriteIndex(driver.bit.inst, driver.index)) {
                        const auto data = sg.indexedData(driver.bit.inst, driver.index, driver.bit.bit);
                        if (data.count)
                            traceInputs += static_cast<std::size_t>(data.count) + cell.inputs[1].width();
                    }
                }
                else if (bitDependency(cell.kind) == BitDep::Full) {
                    for (const auto& input : cell.inputs)
                        traceInputs += input.width();
                }
                else {
                    traceInputs += cell.inputs.size();
                    if (cell.kind == CellKind::Mux && cell.inputs.size() == 3)
                        traceInputs += cell.inputs[2].width();
                }
                if (traceInputs > maxTraceInputs) {
                    cache.overBudget.insert(root);
                    return nullptr;
                }
            }
            const auto inputs = sg.cellInputs(driver.bit.inst, driver.index, driver.bit.bit, !selected);
            if (!selected && (traceInputs += inputs.size()) > maxTraceInputs) {
                cache.overBudget.insert(root);
                return nullptr;
            }
            for (const auto& input : inputs) {
                const bool isSelect = (input.flags & ConeEntry::kSelect) != 0;
                if (!isSelect || role != SourceRole::Data)
                    pending.emplace_back(input.bit, selected || isSelect);
            }
        }
    }
    return &cache.sources.emplace(root, std::move(bits)).first->second;
}

std::string State::stageName(std::size_t reg, std::uint32_t bit) const {
    const auto& n = sg.nodes()[reg];
    if (n.width <= 1)
        return n.name;
    return view.name(BitRef{n.first.inst, n.first.net, n.first.bit + bit});
}

bool State::isConstantDataFlop(std::uint32_t node) const {
    if (!isRegister(node))
        return false;
    const auto bits = sg.pinBits(node, Pin::Data);
    return !bits.empty() && std::ranges::all_of(bits, [](const BitInput& b) { return b.cone == 0; });
}

} // namespace detail

namespace {

using detail::Chain;
using detail::kMaxStages;
using detail::State;
using detail::SyncOut;

std::string fingerprintOf(std::string_view a, std::string_view b, std::string_view c) {
    std::uint64_t h = 1469598103934665603ULL; // FNV-1a
    for (std::string_view part : {a, std::string_view("|"), b, std::string_view("|"), c})
        for (const char ch : part) {
            h ^= static_cast<unsigned char>(ch);
            h *= 1099511628211ULL;
        }
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

SeqGraph::InputClockMap inputClockMap(const graph::DesignView& view, const clock::ClockModel& clocks,
                                     const constraints::ConstraintSet& cons, const CancellationToken& cancel) {
    struct Assignments {
        std::vector<ClockEdge> clocks;
        std::vector<std::pair<std::uint32_t, std::size_t>> bits; // port offset, clock index in declaration order
    };
    std::unordered_map<BitRef, Assignments, graph::BitRefHash> byPort;
    const auto addClock = [&](BitRef bit, ClockEdge edge) {
        auto& assignment = byPort[{bit.inst, bit.net, 0}];
        const auto found = std::ranges::find(assignment.clocks, edge);
        const auto index = static_cast<std::size_t>(found - assignment.clocks.begin());
        if (found == assignment.clocks.end())
            assignment.clocks.push_back(edge);
        assignment.bits.emplace_back(bit.bit, index);
    };

    // A physical clock input can also drive data. Every bit carrying such
    // a clock can launch a transition on either edge of its waveform.
    std::unordered_map<BitRef, std::vector<clock::ClockId>, graph::BitRefHash> sampledClocks;
    const auto addClockSource = [&](BitRef source, clock::ClockId id) {
        if (!clocks.clock(id).masterTimingKnown())
            return;
        const auto driver = view.driver(source);
        if (driver.kind == DriverKind::PrimaryInput)
            sampledClocks[driver.bit].push_back(id);
    };
    for (const auto& [source, ids] : clocks.declaredClockSources) {
        for (const auto id : ids) {
            cancel.checkpoint();
            addClockSource(source, id);
        }
    }
    for (std::size_t i = 0; i < clocks.clocks.size(); ++i) {
        cancel.checkpoint();
        const auto& clock = clocks.clocks[i];
        if (clock.kind == clock::ClockKind::Primary)
            addClockSource(clock.source, clock::ClockId{static_cast<std::uint32_t>(i)});
    }

    const auto targets = clock::effectivePortDelayTargets(view, cons, clocks, true, cancel);
    for (std::size_t di = 0; di < cons.inputDelays.size(); ++di) {
        const auto edge = clocks.inputDelayClocks[di];
        if (!edge)
            continue;
        for (const auto& target : targets[di]) {
            cancel.checkpoint();
            sampledClocks.erase(target.bit); // An effective input delay defines the launch edge.
            addClock(target.bit, *edge);
        }
    }
    for (auto& [bit, ids] : sampledClocks) {
        cancel.checkpoint();
        // Keep declaration order independent of aliases and hash iteration.
        std::ranges::sort(ids, {}, &clock::ClockId::value);
        const auto unique = std::ranges::unique(ids);
        for (auto it = ids.begin(); it != unique.begin(); ++it) {
            cancel.checkpoint();
            addClock(bit, {*it, Edge::Pos});
            addClock(bit, {*it, Edge::Neg});
        }
    }

    SeqGraph::InputClockMap domains;
    for (auto& [bit, assignment] : byPort) {
        cancel.checkpoint();
        const auto width = view.bodyOf(bit.inst).net(bit.net).width;
        auto& port = domains[bit];
        std::map<std::pair<std::vector<std::size_t>, bool>, std::size_t> groups;
        auto append = [&](std::uint32_t first, std::uint32_t end, const std::vector<std::size_t>& indexes,
                          bool fromClockWaveform = false) {
            if (first == end)
                return;
            const auto [it, inserted] = groups.try_emplace({indexes, fromClockWaveform}, port.groups.size());
            if (inserted) {
                auto& group = port.groups.emplace_back();
                group.fromClockWaveform = fromClockWaveform;
                for (const auto index : indexes)
                    group.clocks.push_back(assignment.clocks[index]);
            }
            auto& group = port.groups[it->second];
            if (!port.runs.empty() && port.runs.back().group == it->second) {
                port.runs.back().end = end;
                group.runs.back().end = end;
            }
            else {
                const SeqGraph::InputClockRun run{first, end, it->second, group.width};
                port.runs.push_back(run);
                group.runs.push_back(run);
            }
            group.width += end - first;
        };
        // Adjacent bits sharing a clock set form one run. Disjoint runs
        // with that same set still belong to one logical CDC source.
        std::ranges::sort(assignment.bits);
        std::vector<std::size_t> indexes;
        std::uint32_t next = 0;
        for (auto it = assignment.bits.begin(); it != assignment.bits.end();) {
            cancel.checkpoint();
            const auto selected = it->first;
            indexes.clear();
            for (; it != assignment.bits.end() && it->first == selected; ++it)
                if (indexes.empty() || indexes.back() != it->second)
                    indexes.push_back(it->second);
            append(next, selected, {});
            append(selected, selected + 1, indexes, sampledClocks.contains({bit.inst, bit.net, selected}));
            next = selected + 1;
        }
        append(next, width, {});
    }
    return domains;
}

class Analyzer {
public:
    Analyzer(const graph::DesignView& view, const clock::ClockModel& clocks, const constraints::ConstraintSet& cons,
             const CdcOptions& options, DiagnosticSink& sink, const CancellationToken& cancel)
        : st_(view, clocks, cons, options, sink, cancel, inputClockMap(view, clocks, cons, cancel)) {}

    std::shared_ptr<CdcResult> run() {
        collectUncheckedModuleConnections();
        assignDomains();
        st_.checkpoint();
        detail::findResetSynchronizers(st_);
        st_.checkpoint();
        buildPathExceptions();
        collectVirtualInputCaptures();
        findCrossings();
        st_.checkpoint();
        checkOutputs();
        // Clock analysis identifies the source clocks and the data signals
        // that control gates and multiplexers. Trace those controls for the
        // same undriven dependency and loop checks as other observed inputs.
        BitSet clockControls;
        for (const auto& reg : st_.clocks.registers) {
            st_.checkpoint();
            for (const auto& control : reg.gatingSignals)
                if (clockControls.insert(control).second)
                    (void)st_.sg.inputOf(control);
        }
        st_.sg.reportDependencyDiagnostics();
        if (!st_.result->paths.empty())
            indexOutputReaders();
        checkResetOutputReaders();
        // These traces can discover inputs used only by outputs or clock controls.
        for (std::size_t n = st_.domain.size(); n < st_.sg.nodes().size(); ++n)
            st_.domain.push_back(domainOfNode(static_cast<std::uint32_t>(n)));
        reportSourceSynchronous();
        st_.checkpoint();
        buildChains();
        st_.checkpoint();
        classify();
        detail::classifyResetPaths(st_);
        st_.checkpoint();
        detail::recognizeProtocols(st_);
        checkSynchronizerDepth();
        st_.checkpoint();
        detail::buildStructures(st_); // before convergence: reconvergence inside one FIFO is its protocol
        st_.checkpoint();
        detail::analyzeConvergence(st_, outputBits_);
        finish();
        collectSkippedInputBits();
        st_.checkpoint();
        st_.sg.reportLoopCuts();
        st_.result->stats.combLoops = st_.sg.combLoops();
        st_.result->combinationalLoopCuts = st_.sg.takeLoopCuts();
        st_.result->nodes = st_.sg.takeNodes();
        return st_.result;
    }

private:
    using BitSet = detail::BitSet;

    // ------------------------------------------------------------------
    // Domains
    // ------------------------------------------------------------------

    void assignDomains() {
        const auto& nodes = st_.sg.nodes();
        st_.domain.assign(nodes.size(), {});
        for (std::size_t g = 0; g < st_.view.registerCount(); ++g) {
            st_.checkpoint();
            st_.domain[g] = st_.clocks.registers.at(g).clocks;
        }
        for (std::size_t n = st_.view.registerCount(); n < nodes.size(); ++n) {
            if (nodes[n].kind == SourceKind::PrimaryInput)
                st_.domain[n] = st_.sg.inputDomain(nodes[n].first);
        }
    }

    // ------------------------------------------------------------------
    // Output ports (set_output_delay)
    // ------------------------------------------------------------------

    /// Clock domains of a source node (registers and inputs with timing evidence).
    const std::vector<ClockEdge>& domainOfNode(std::uint32_t n) const {
        if (n < st_.domain.size())
            return st_.domain[n];
        const auto& node = st_.sg.nodes()[n];
        if (node.kind == SourceKind::PrimaryInput)
            return st_.sg.inputDomain(node.first);
        static const std::vector<ClockEdge> empty;
        return empty;
    }

    const std::vector<ClockEdge>& sourceDomain(std::uint32_t node, Pin pin) const {
        const auto& source = st_.sg.nodes()[node];
        if (pin == Pin::AsyncReset && source.kind == SourceKind::PrimaryInput)
            return st_.sg.inputDomain(source.first, true);
        return st_.domain[node];
    }

    bool hasStaticRegisterOutput(std::uint32_t node) const {
        // Asynchronous controls can still change a stopped register, and
        // synchronous reset can change a register with its write enable off.
        return st_.isRegister(node) && st_.sg.pinBits(node, Pin::AsyncReset).empty() &&
               (st_.clocks.registers[node].hasFixedClock() ||
                (st_.sg.neverLoads(node) && st_.sg.pinBits(node, Pin::SyncReset).empty()));
    }

    static BitRef bitOffset(BitRef first, std::uint32_t offset) {
        first.bit += offset;
        return first;
    }

    static bool allBitsCovered(BitRef low, const BitRef& high, const auto& coversBit) {
        for (;;) {
            if (!coversBit(low))
                return false;
            if (low == high)
                return true;
            ++low.bit;
        }
    }

    bool allSourceBitsCovered(std::uint32_t node, std::uint32_t lo, std::uint32_t hi, const auto& coversBit) const {
        const auto low = st_.sg.sourceBit(node, lo);
        const auto high = st_.sg.sourceBit(node, hi);
        if (high.bit - low.bit == hi - lo)
            return allBitsCovered(low, high, coversBit);
        for (auto bit = lo;; ++bit) {
            if (!coversBit(st_.sg.sourceBit(node, bit)))
                return false;
            if (bit == hi)
                return true;
        }
    }

    bool sourceBitsCovered(const BitRef& sink, const ConeEntry& source, const auto& coversBit) {
        const auto low = st_.sg.sourceBit(source.node, source.lo);
        const auto high = st_.sg.sourceBit(source.node, source.hi);
        if (!coversBit(low) || !coversBit(high))
            return false;
        if (allSourceBitsCovered(source.node, source.lo, source.hi, coversBit))
            return true;
        // A cone stores the hull of its source bits. Trace its actual
        // dependencies when a gap in the matching endpoints falls inside it.
        const auto& exact = *st_.exactSourcesAt(sink);
        return exact.contains(low) && exact.contains(high) &&
               allSourceBitsCovered(source.node, source.lo, source.hi, [&](const BitRef& b) {
                   return !exact.contains(b) || coversBit(b);
               });
    }

    BitSet sourceEndpoints(std::span<const BitRef> bits) const {
        BitSet sources;
        for (const auto& b : bits) {
            st_.checkpoint();
            const auto driver = st_.view.driver(b);
            if (driver.kind == DriverKind::Register || driver.kind == DriverKind::PrimaryInput)
                sources.insert(driver.bit);
        }
        return sources;
    }

    // A source is covered only when every dependency from it to this sink
    // traverses a selected instance pin. Preserve alias hops until that point.
    BitSet sourcesCoveredByPins(const BitRef& sink, const BitSet& pins) {
        if (pins.empty())
            return {};
        BitSet covered, bypassed;
        std::array<BitSet, 2> seen;
        std::vector<std::pair<BitRef, bool>> pending{{sink, false}};
        const auto stop = [&](const BitRef& bit) { return pins.contains(bit); };
        while (!pending.empty()) {
            st_.checkpoint();
            const auto [bit, throughPin] = pending.back();
            pending.pop_back();
            const auto driver = throughPin ? st_.view.driver(bit) : st_.view.driver(bit, stop);
            if (!throughPin && pins.contains(driver.bit)) {
                pending.emplace_back(driver.bit, true);
                continue;
            }
            if (!seen[throughPin].insert(driver.bit).second)
                continue;
            if (driver.kind == DriverKind::Cell) {
                for (const auto& input : st_.sg.cellInputs(driver.bit.inst, driver.index, driver.bit.bit))
                    pending.emplace_back(input.bit, throughPin);
            }
            else if (driver.kind == DriverKind::Register || driver.kind == DriverKind::PrimaryInput ||
                     driver.kind == DriverKind::Latch || driver.kind == DriverKind::UnresolvedInstance) {
                (throughPin ? covered : bypassed).insert(driver.bit);
            }
        }
        std::erase_if(covered, [&](const BitRef& bit) { return bypassed.contains(bit); });
        return covered;
    }

    /// An output port sampled outside with clock C (set_output_delay -clock C)
    /// must be driven by logic synchronous to C. A driver of an asynchronous
    /// (or unrelated) clock changes the port at any time relative to C: the
    /// receiver sees a clock domain crossing. A virtual clock with the period
    /// of the driver's clock is the source-synchronous idiom (timed by STA).
    void checkOutputs() {
        struct Group {
            std::string outClock, srcClock, firstSource;
            ClockRelation relation = ClockRelation::Unknown;
            std::vector<std::string> ports;
            std::vector<std::string> dependencies;
            SourceLocation loc;
            bool fingerprintVerified = true;
        };
        std::map<std::tuple<std::size_t, std::uint32_t, std::uint32_t>, Group> groups;
        std::set<std::pair<std::uint32_t, std::uint32_t>> virtualPairs;

        std::unordered_map<BitRef, std::vector<std::size_t>, graph::BitRefHash> byPort;
        std::vector<std::size_t> withExplicitSource;
        const auto targets = clock::effectivePortDelayTargets(st_.view, st_.cons, st_.clocks, false, st_.cancel);
        if (!st_.cons.outputDelays.empty()) {
            for (std::size_t k = 0; k < st_.cons.pathExceptions.size(); ++k) {
                st_.checkpoint();
                const auto& e = st_.cons.pathExceptions[k];
                if (e.command != "set_false_path")
                    continue;
                const auto& resolved = exceptions_[k];
                if (!resolved.active)
                    continue;
                if ((!resolved.from.empty() || !resolved.fromPins.empty() || !resolved.through.empty()) &&
                    (resolved.anyTo || !resolved.toClocks.empty()))
                    withExplicitSource.push_back(k);
                for (const auto& t : e.to) {
                    if (t.role != constraints::EndpointRole::Port)
                        continue;
                    auto& indices = byPort[t.bit];
                    if (indices.empty() || indices.back() != k)
                        indices.push_back(k);
                }
            }
        }
        for (std::size_t di = 0; di < st_.cons.outputDelays.size(); ++di) {
            const auto& d = st_.cons.outputDelays[di];
            const auto out = st_.clocks.outputDelayClocks[di];
            if (!out)
                continue;
            const auto& oc = st_.clocks.clock(out->clock);
            std::vector<std::size_t> bySource;
            if (!targets[di].empty()) {
                for (const auto index : withExplicitSource) {
                    st_.checkpoint();
                    const auto& exception = exceptions_[index];
                    if (exception.anyTo ||
                        std::ranges::find(exception.toClocks, out->clock) != exception.toClocks.end())
                        bySource.push_back(index);
                }
            }
            for (const auto& target : targets[di]) {
                st_.checkpoint();
                const unsigned checks = constraints::OutputDelay::checksForSlots(target.slots);
                const auto& b = target.bit;
                const auto it = byPort.find(b);
                const auto scoped = it == byPort.end() ? std::span<const std::size_t>{}
                                                       : std::span<const std::size_t>{it->second};
                if (std::ranges::any_of(scoped, [&](std::size_t x) {
                        const auto& exception = exceptions_[x];
                        return exception.anyFrom && exception.through.empty() && !exception.scope.isRestricted();
                    }))
                    continue;
                // a tristate pad: what the design drives out of it
                const auto sink = st_.view.padInternal(b).value_or(b);
                if (sink == b && st_.view.bodyOf(b.inst).net(b.net).dir == PortDir::InOut) {
                    const auto driver = st_.view.driver(sink);
                    if (driver.kind == DriverKind::PrimaryInput && driver.bit == b)
                        continue; // only the external read path exists
                }
                const BitInput bi = st_.sg.inputOf(sink, st_.view.bodyOf(b.inst).net(b.net).width);
                ConeEntry scratch;
                for (const auto& ce : st_.sg.entries(bi, scratch)) {
                    if (hasStaticRegisterOutput(ce.node))
                        continue;
                    const auto& node = st_.sg.nodes().at(ce.node);
                    const auto& sourceDomains = domainOfNode(ce.node);
                    if (sourceDomains.empty()) {
                        const unsigned remaining = uncoveredOutputChecks(checks, scoped, bySource, sink, ce, {}, *out);
                        if (remaining != 0) {
                            auto& row = st_.result->skippedToTimedOutputs.emplace_back(SkippedOutputConnection{
                                ce.node, st_.view.name(b), st_.view.bodyOf(b.inst).net(b.net).loc, oc.name, out->edge, d.loc,
                                (remaining & FalsePathScope::Setup) != 0, (remaining & FalsePathScope::Hold) != 0});
                            if (node.kind == SourceKind::BlackBox)
                                collectBlackBoxDrivers(row.blackBoxDrivers.emplace(), ce, sink);
                        }
                    }
                    for (const auto& se : sourceDomains) {
                        const ClockRelation rel = clockRelation(se, *out, checks);
                        if (rel == ClockRelation::Same || rel == ClockRelation::Synchronous ||
                            rel == ClockRelation::Exclusive)
                            continue;
                        const auto& sc = st_.clocks.clock(se.clock);
                        const unsigned remaining = uncoveredOutputChecks(checks, scoped, bySource, sink, ce, se, *out);
                        if (!remaining)
                            continue;
                        if (rel == ClockRelation::Unknown && st_.clocks.permitsSyncInference(se, *out, remaining) &&
                            !outputHasUnresolvedException(b, sink, ce, se, *out, remaining)) {
                            if (st_.opt.unknownRelation == UnknownRelationPolicy::AssumeSync)
                                continue;
                            // a virtual clock of the same period: timed by STA as one clock
                            const auto sourcePeriod = st_.clocks.verifiedPeriod(se.clock);
                            if (oc.kind == clock::ClockKind::Constraint && !oc.source.valid() && oc.periodNs &&
                                sourcePeriod &&
                                std::abs(*oc.periodNs - *sourcePeriod) <= 1e-6 * std::max(1.0, *sourcePeriod)) {
                                virtualPairs.emplace(out->clock.value, se.clock.value);
                                continue;
                            }
                        }
                        auto& g = groups[{di, se.clock.value, ce.node}];
                        if (g.ports.empty()) {
                            g.outClock = oc.name;
                            g.srcClock = sc.name;
                            g.firstSource = node.name;
                            g.relation = rel;
                            g.loc = d.loc;
                        }
                        const std::string pn = st_.view.name(b);
                        if (std::ranges::find(g.ports, pn) == g.ports.end())
                            g.ports.push_back(pn);
                        const auto source = dataSourceFingerprint(sink, ce, true);
                        g.fingerprintVerified &= source.has_value();
                        std::string dependency;
                        appendFingerprintName(dependency, pn);
                        appendFingerprintName(dependency, node.name);
                        dependency += "|" + std::to_string(static_cast<int>(se.edge)) + "|" +
                                      std::to_string(static_cast<int>(out->edge)) + "|" +
                                      std::to_string(target.slots) + "|" + std::to_string(remaining) + "|" +
                                      std::to_string(static_cast<int>(rel)) + "|";
                        dependency += source.value_or("unverified");
                        g.dependencies.push_back(std::move(dependency));
                    }
                }
            }
        }
        if (const auto& skipped = st_.result->skippedToTimedOutputs; !skipped.empty())
            st_.sink.report({"CDC-OUTPUT-NO-DOMAIN", Severity::Info,
                             std::to_string(skipped.size()) + " timed output connection(s) have no source clock domain",
                             skipped.front().constraintLocation, {}});
        // one message per (constraint, source clock): the sources and ports listed
        std::map<std::pair<std::size_t, std::uint32_t>, std::vector<const Group*>> byClock;
        for (const auto& [k, g] : groups)
            byClock[{std::get<0>(k), std::get<1>(k)}].push_back(&g);
        for (const auto& [k, gs] : byClock) {
            std::vector<std::string> ports, sources;
            std::vector<std::string_view> dependencies;
            bool fingerprintVerified = true;
            for (const auto* g : gs) {
                fingerprintVerified &= g->fingerprintVerified;
                dependencies.insert(dependencies.end(), g->dependencies.begin(), g->dependencies.end());
                if (std::ranges::find(sources, g->firstSource) == sources.end())
                    sources.push_back(g->firstSource);
                for (const auto& p : g->ports)
                    if (std::ranges::find(ports, p) == ports.end())
                        ports.push_back(p);
            }
            const Group& g = *gs.front();
            OutputCrossing oc;
            oc.ports = ports;
            oc.sources = sources;
            oc.outClock = g.outClock;
            oc.srcClock = g.srcClock;
            oc.relation = g.relation;
            oc.loc = g.loc;
            std::ranges::sort(dependencies);
            const auto unique = std::ranges::unique(dependencies);
            std::string scope;
            appendFingerprintName(scope, g.srcClock);
            appendFingerprintName(scope, g.outClock);
            for (auto it = dependencies.begin(); it != unique.begin(); ++it) {
                st_.checkpoint();
                appendFingerprintName(scope, *it);
            }
            oc.fingerprint = fingerprintOf("output", "dependencies", scope);
            oc.fingerprintVerified = fingerprintVerified;
            st_.result->outputs.push_back(std::move(oc));
        }
        for (const auto& [o, c] : virtualPairs) {
            const auto& vc = st_.clocks.clock(clock::ClockId{o});
            const auto& cc = st_.clocks.clock(clock::ClockId{c});
            st_.sink.report({"CDC-SOURCE-SYNC", Severity::Info,
                             "outputs timed against virtual clock '" + vc.name + "' (set_output_delay) are driven by '" +
                                 cc.name + "' with the same period: treated as one clock timed by STA, not as a "
                                 "crossing; relate or separate the clocks with set_clock_groups to override",
                             vc.definedAt, {}});
        }
    }

    struct CrossInfo {
        bool crossing = false;
        ClockEdge src;
        ClockEdge dst;
        ClockRelation relation = ClockRelation::Unknown;
        bool clockPairOnly = false; ///< a separately reported pair, with all its viable edge combinations
        const SourceLocation* unresolvedEndpointException = nullptr;
        bool retainedByEndpoint = false;
        std::uint32_t endpointGroupWidth = 0;
    };

    ClockRelation clockRelation(const ClockEdge& source, const ClockEdge& destination,
                                std::optional<unsigned> outputChecks = std::nullopt) const {
        const auto relation = st_.clocks.relation(source.clock, destination.clock);
        if (relation != ClockRelation::Synchronous && relation != ClockRelation::Unknown)
            return relation;
        const unsigned required = outputChecks.value_or(FalsePathScope::Both);
        // Related clocks can use setup-only or hold-only exceptions to prune
        // DDR phase pairs. Require both launch phases before a partial cut
        // on a capture edge changes that clock relationship.
        const bool bothLaunchEdges = outputChecks && relation == ClockRelation::Synchronous;
        const ClockEdge alternate{source.clock, source.edge == Edge::Pos ? Edge::Neg : Edge::Pos};
        unsigned covered = 0;
        unsigned coveredAlternate = 0;
        for (const auto index : scopedClockExceptions_) {
            const auto& exception = exceptions_[index];
            if (std::ranges::find(exception.fromClocks, source.clock) == exception.fromClocks.end() ||
                std::ranges::find(exception.toClocks, destination.clock) == exception.toClocks.end())
                continue;
            if (exception.matchesEdges(source, destination))
                covered |= exception.scope.checks;
            if (bothLaunchEdges && exception.matchesEdges(alternate, destination))
                coveredAlternate |= exception.scope.checks;
            if (covered == FalsePathScope::Both)
                return ClockRelation::Asynchronous;
            if ((covered & required) == required && (!bothLaunchEdges || (coveredAlternate & required) == required))
                return ClockRelation::Asynchronous;
        }
        return relation;
    }

    ClockRelation crossingRelation(const ClockEdge& source, const ClockEdge& destination) const {
        const auto relation = clockRelation(source, destination);
        if (relation == ClockRelation::Unknown && permitsRegisterSyncInference(source, destination) &&
            (sourceSynchronous(source.clock, destination.clock) ||
             st_.opt.unknownRelation == UnknownRelationPolicy::AssumeSync))
            return ClockRelation::Synchronous;
        return relation;
    }

    static bool sameClockPair(const CrossInfo& a, const CrossInfo& b) {
        return a.src.clock == b.src.clock && a.dst.clock == b.dst.clock;
    }

    bool needsSeparateClockPair(const CrossInfo& pair) const {
        return pair.relation == ClockRelation::Unknown &&
               !permitsRegisterSyncInference(pair.src, pair.dst);
    }

    static bool sameRegisterScope(const CrossInfo& a, const CrossInfo& b) {
        return a.relation == b.relation && sameClockPair(a, b);
    }

    static bool sameResetScope(const CrossInfo& a, const CrossInfo& b) {
        return a.src.clock == b.src.clock && a.dst == b.dst && a.relation == b.relation;
    }

    CrossInfo crossingBetween(const std::vector<ClockEdge>& s, const std::vector<ClockEdge>& d,
                               std::vector<CrossInfo>* alternatives = nullptr, Pin pin = Pin::Data) const {
        CrossInfo best;
        int bestRank = 0;
        for (const auto& a : s) {
            for (const auto& b : d) {
                const ClockRelation rel = crossingRelation(a, b);
                int rank = 0;
                if (rel == ClockRelation::Asynchronous)
                    rank = 2;
                else if (rel == ClockRelation::Unknown)
                    rank = 1;
                const CrossInfo pair{true, a, b, rel, true};
                if (alternatives && (pin == Pin::AsyncReset ? rank != 0 : needsSeparateClockPair(pair))) {
                    const auto matches = pin == Pin::AsyncReset ? sameResetScope : sameRegisterScope;
                    if (std::ranges::none_of(*alternatives, [&](const CrossInfo& prior) { return matches(prior, pair); }))
                        alternatives->push_back(pair);
                }
                if (rank > bestRank) {
                    bestRank = rank;
                    best = {true, a, b, rel};
                }
            }
        }
        return best;
    }

    struct VirtualInputCaptures {
        std::set<clock::ClockId> clocks;
        bool unverified = false;
        bool ambiguous = false;
    };

    bool hasVirtualInputClock(clock::ClockId id) const {
        const auto& clock = st_.clocks.clock(id);
        return clock.kind == clock::ClockKind::Constraint && !clock.source.valid() && clock.periodNs.has_value();
    }

    void collectVirtualInputCaptures() {
        if (st_.cons.inputDelays.empty())
            return;
        std::vector<std::uint32_t> inputs;
        const auto& nodes = st_.sg.nodes();
        for (std::size_t n = st_.view.registerCount(); n < nodes.size(); ++n) {
            st_.checkpoint();
            if (nodes[n].kind == SourceKind::PrimaryInput &&
                std::ranges::any_of(st_.domain[n], [&](const ClockEdge& edge) {
                    return hasVirtualInputClock(edge.clock);
                }))
                inputs.push_back(static_cast<std::uint32_t>(n));
        }

        for (const auto& [node, consumers] : st_.sg.consumersOf(inputs)) {
            for (const auto& consumer : consumers) {
                st_.checkpoint();
                const auto& registerClock = st_.clocks.registers[consumer.reg];
                std::optional<Agg> endpoint;
                for (const auto& launch : sourceDomain(node, consumer.pin)) {
                    if (!hasVirtualInputClock(launch.clock))
                        continue;
                    const auto period = st_.clocks.verifiedPeriod(launch.clock);
                    if (!period)
                        continue;
                    for (const auto& capture : registerClock.clocks) {
                        const auto& physical = st_.clocks.clock(capture.clock);
                        if (!physical.source.valid() || clockRelation(launch, capture) != ClockRelation::Unknown ||
                            !st_.clocks.permitsSyncInference(launch, capture, FalsePathScope::Both))
                            continue;
                        const auto actual = st_.clocks.verifiedPeriod(capture.clock);
                        if (!actual || std::abs(*period - *actual) > 1e-6 * std::max(1.0, *actual))
                            continue;
                        if (!registerEndpointExceptions_.empty()) {
                            if (!endpoint) {
                                endpoint.emplace(Agg{node, {}, consumer.lo, consumer.hi});
                                for (auto bit = consumer.bit;; ++bit) {
                                    st_.checkpoint();
                                    endpoint->dstBits.push_back(bit);
                                    if (bit == consumer.bitEnd)
                                        break;
                                }
                            }
                            const CrossInfo pair{true, launch, capture, ClockRelation::Unknown};
                            if (assessEndpointExceptions(consumer.reg, consumer.pin, *endpoint, pair).confirmed)
                                continue;
                        }
                        auto& candidates = virtualInputCaptures_[launch.clock];
                        candidates.clocks.insert(capture.clock);
                        candidates.unverified |= registerClock.status != clock::ClockStatus::Resolved;
                    }
                }
            }
        }

        for (auto& [id, candidates] : virtualInputCaptures_) {
            st_.checkpoint();
            candidates.ambiguous = candidates.unverified;
            for (auto a = candidates.clocks.begin(); !candidates.ambiguous && a != candidates.clocks.end(); ++a) {
                st_.checkpoint();
                candidates.ambiguous = std::any_of(std::next(a), candidates.clocks.end(), [&](clock::ClockId b) {
                    return st_.clocks.relation(*a, b) != ClockRelation::Synchronous ||
                           st_.clocks.relation(b, *a) != ClockRelation::Synchronous;
                });
            }
            if (!candidates.ambiguous)
                continue;
            std::vector<std::string> notes;
            for (const auto candidate : candidates.clocks)
                notes.push_back("Matching capture clock '" + st_.clocks.clock(candidate).name + "'");
            if (candidates.unverified)
                notes.emplace_back("A matching capture has unresolved clock branches");
            const auto& clock = st_.clocks.clock(id);
            st_.sink.report({"CDC-SOURCE-SYNC-AMBIGUOUS", Severity::Warning,
                             "virtual input clock '" + clock.name + "' has no unique verified capture clock family",
                             clock.definedAt, std::move(notes)});
        }
    }

    bool ambiguousVirtualInputCapture(clock::ClockId source, clock::ClockId destination) const {
        const auto found = virtualInputCaptures_.find(source);
        return found != virtualInputCaptures_.end() && found->second.ambiguous &&
               found->second.clocks.contains(destination);
    }

    bool permitsRegisterSyncInference(const ClockEdge& source, const ClockEdge& destination) const {
        return !ambiguousVirtualInputCapture(source.clock, destination.clock) &&
               st_.clocks.permitsSyncInference(source, destination, FalsePathScope::Both);
    }

    /// Keep the virtual input clock idiom when the actual same-period fanout
    /// points to one verified capture clock family.
    bool sourceSynchronous(clock::ClockId virt, clock::ClockId capture) const {
        const auto found = virtualInputCaptures_.find(virt);
        if (found == virtualInputCaptures_.end() || found->second.ambiguous ||
            !found->second.clocks.contains(capture))
            return false;
        sourceSyncPairs_.emplace(virt.value, capture.value);
        return true;
    }

    void reportSourceSynchronous() {
        for (const auto& [v, c] : sourceSyncPairs_) {
            const auto& vc = st_.clocks.clock(clock::ClockId{v});
            const auto& cc = st_.clocks.clock(clock::ClockId{c});
            char period[32];
            std::snprintf(period, sizeof period, "%g", *cc.periodNs);
            st_.sink.report({"CDC-SOURCE-SYNC", Severity::Info,
                             "inputs timed against virtual clock '" + vc.name + "' (set_input_delay) are captured by '" +
                                 cc.name + "' with the same period (" + period +
                                 " ns): treated as a source-synchronous interface timed by STA, not as a crossing; "
                                 "relate or separate the clocks with set_clock_groups to override",
                             vc.definedAt, {}});
        }
    }

    // ------------------------------------------------------------------
    // Crossings
    // ------------------------------------------------------------------

    struct Agg {
        std::uint32_t node;
        std::vector<std::uint32_t> dstBits;
        std::uint32_t lo = 0xFFFFFFFFu;
        std::uint32_t hi = 0;
        std::uint8_t flags = 0;
        bool allDirect = true;
    };

    void collectUncheckedModuleConnections() {
        const auto& design = st_.view.design();
        auto& rows = st_.result->uncheckedModuleConnections;
        for (std::size_t i = 0; i < design.instances.size(); ++i) {
            st_.checkpoint();
            const auto parent = ir::InstanceId{static_cast<std::uint32_t>(i)};
            const auto& children = st_.view.bodyOf(parent).children;
            for (std::uint32_t childIndex = 0; childIndex < children.size(); ++childIndex) {
                const auto& child = children[childIndex];
                if (child.body.valid() || child.opaqueDefinition.empty())
                    continue;
                const BlackBoxDriver driver{parent, childIndex};
                const auto info = blackBoxDriverInfo(st_.view, driver);
                const auto firstRow = rows.size();
                for (std::size_t j = 0; j < child.ports.size(); ++j) {
                    st_.checkpoint();
                    const auto& port = child.ports[j];
                    std::string signals;
                    for (const auto& chunk : port.actual.chunks()) {
                        if (chunk.isConst() || chunk.width == 0)
                            continue;
                        if (!signals.empty())
                            signals += ", ";
                        signals += st_.view.name({parent, chunk.net, chunk.offset});
                        if (chunk.width > 1)
                            signals += " … " + st_.view.name({parent, chunk.net, chunk.offset + chunk.width - 1});
                    }
                    if (!signals.empty())
                        rows.push_back({info.instance, child.opaqueDefinition,
                                        port.port.empty() ? "#" + std::to_string(j + 1) : port.port,
                                        std::move(signals), info.location, driver});
                }
                if (rows.size() == firstRow)
                    rows.push_back({info.instance, child.opaqueDefinition, {}, {}, info.location, driver});
            }
        }
    }

    struct PendingSkippedInput {
        std::size_t row;
        std::vector<std::uint32_t> pinBits;
    };

    [[nodiscard]] std::optional<BlackBoxDriver> uniformBlackBoxDriver(std::uint32_t node,
                                                                       std::uint32_t first, std::uint32_t last) const {
        // Cone entries can span unused bits. Only credit a driver when every
        // bit in the span belongs to the same instance.
        std::optional<BlackBoxDriver> source;
        for (auto remaining = last - first + 1; remaining != 0;) {
            st_.checkpoint();
            const auto [driver, width] = st_.view.driverRun(st_.sg.sourceBit(node, first), remaining);
            if (driver.kind != DriverKind::UnresolvedInstance || driver.ambiguousBlackBox)
                return std::nullopt;
            const BlackBoxDriver next{driver.bit.inst, driver.index};
            if (source && *source != next)
                return std::nullopt;
            source = next;
            first += width;
            remaining -= width;
        }
        return source;
    }

    static void addBlackBoxDriver(BlackBoxDriverEvidence& evidence, const BlackBoxDriver& driver) {
        if (std::ranges::find(evidence.drivers, driver) == evidence.drivers.end())
            evidence.drivers.push_back(driver);
    }

    void collectExactBlackBoxDrivers(BlackBoxDriverEvidence& evidence, const ConeEntry& entry, const BitRef& sink) {
        // A hull can cover unread bus bits from other instances. Use the
        // bounded endpoint trace before crediting any driver in a mixed hull.
        const auto offsets = sourceBitOffsets(sink, entry, true);
        if (!offsets) {
            evidence.complete = false;
            return;
        }
        auto bit = st_.sg.sourceBit(entry.node, entry.lo);
        bool attributed = false;
        for (const auto offset : *offsets) {
            st_.checkpoint();
            bit.bit = offset; // sourceBitOffsets returns physical bit offsets
            const auto driver = st_.view.driver(bit);
            if (driver.kind != DriverKind::UnresolvedInstance)
                continue; // the same bus can also contain unrelated clocked bits
            if (driver.ambiguousBlackBox) {
                evidence.complete = false;
                continue;
            }
            addBlackBoxDriver(evidence, {driver.bit.inst, driver.index});
            attributed = true;
        }
        evidence.complete &= attributed;
    }

    void collectBlackBoxDrivers(BlackBoxDriverEvidence& evidence, const ConeEntry& entry, std::optional<BitRef> sink) {
        if (const auto driver = uniformBlackBoxDriver(entry.node, entry.lo, entry.hi))
            addBlackBoxDriver(evidence, *driver);
        else if (sink)
            collectExactBlackBoxDrivers(evidence, entry, *sink);
        else
            evidence.complete = false;
    }

    void recordSkippedSource(std::size_t destination, Pin pin, MissingClock missing, Agg& source) {
        auto& skipped = st_.result->skippedFromUnclockedSources;
        const auto row = skipped.size();
        auto& connection = skipped.emplace_back(SkippedConnection{
            source.node, SeqGraph::registerNode(destination), pin, missing});
        const auto kind = st_.sg.nodes()[source.node].kind;
        if (kind == SourceKind::BlackBox) {
            auto& evidence = connection.blackBoxDrivers.emplace();
            if (const auto driver = uniformBlackBoxDriver(source.node, source.lo, source.hi)) {
                evidence.drivers.push_back(*driver);
                return;
            }
            // Different register bits can share a cone's hull while reading
            // different bits inside it. Deduplicate actual sinks, not hulls.
            BitSet tracedSinks;
            const auto inputs = st_.sg.pinBits(connection.destination, pin);
            ConeEntry scratch;
            for (const auto offset : source.dstBits) {
                st_.checkpoint();
                const auto& input = inputs[offset];
                const auto sink = st_.pinBit(destination, pin, offset);
                if (!input.isDirect() && sink && !tracedSinks.insert(st_.view.driver(*sink).bit).second)
                    continue;
                const auto entries = st_.sg.entries(input, scratch);
                const auto entry = std::ranges::find(entries, source.node, &ConeEntry::node);
                if (entry != entries.end())
                    collectBlackBoxDrivers(evidence, *entry, sink);
                else
                    evidence.complete = false;
            }
            if (evidence.drivers.empty())
                evidence.complete = false;
            return;
        }
        if (kind != SourceKind::PrimaryInput)
            return;
        connection.inputBits.emplace();
        if (source.lo == source.hi) {
            const auto bit = st_.sg.sourceBit(source.node, source.lo).bit;
            connection.inputBits->ranges.emplace_back(bit, bit);
        } else {
            pendingSkippedInputs_.push_back({row, std::move(source.dstBits)});
        }
    }

    void collectSkippedInputBits() {
        // Detailed reporting runs after CDC analysis so bounded traces do
        // not affect crossing evidence or fingerprint construction.
        for (const auto& pending : pendingSkippedInputs_) {
            st_.checkpoint();
            auto& row = st_.result->skippedFromUnclockedSources[pending.row];
            auto& evidence = *row.inputBits;
            const auto inputs = st_.sg.pinBits(row.destination, *row.pin);
            std::unordered_set<std::uint32_t> offsets;
            BitSet traced;
            ConeEntry scratch;
            for (const auto offset : pending.pinBits) {
                st_.checkpoint();
                const auto entries = st_.sg.entries(inputs[offset], scratch);
                const auto entry = std::ranges::find(entries, row.source, &ConeEntry::node);
                if (entry == entries.end()) {
                    evidence.complete = false;
                    continue;
                }
                if (entry->lo == entry->hi) {
                    offsets.insert(st_.sg.sourceBit(row.source, entry->lo).bit);
                    continue;
                }
                const auto sink = st_.pinBit(row.destination, *row.pin, offset);
                if (!sink) {
                    evidence.complete = false;
                    continue;
                }
                if (!traced.insert(st_.view.driver(*sink).bit).second)
                    continue;
                if (const auto exact = sourceBitOffsets(*sink, *entry, true))
                    offsets.insert(exact->begin(), exact->end());
                else
                    evidence.complete = false;
            }
            std::vector<std::uint32_t> ordered(offsets.begin(), offsets.end());
            std::ranges::sort(ordered);
            forEachBitRange(ordered, [&](auto first, auto last) {
                evidence.ranges.emplace_back(first, last);
            });
        }
    }

    using ClockEdgePair = std::pair<ClockEdge, ClockEdge>;

    struct RetainedCrossing {
        Agg aggregate;
        CrossInfo crossing;
        std::vector<ClockEdgePair> controlClockPairs;
    };

    struct AsyncEndpoint {
        BitRef q;
        BitRef control;
        friend bool operator==(const AsyncEndpoint&, const AsyncEndpoint&) = default;
    };

    struct AsyncEndpointHash {
        std::size_t operator()(const AsyncEndpoint& endpoint) const noexcept {
            const graph::BitRefHash hash;
            return hash(endpoint.q) ^ (hash(endpoint.control) * 0x9E3779B97F4A7C15ULL);
        }
    };

    struct RegisterInputs {
        std::unordered_map<BitRef, std::uint8_t, graph::BitRefHash> roles;
        std::unordered_map<AsyncEndpoint, std::uint8_t, AsyncEndpointHash> asyncRoles;
        [[nodiscard]] bool empty() const { return roles.empty() && asyncRoles.empty(); }
    };

    struct ThroughGroup {
        BitSet bits;
        RegisterInputs registers;
    };

    struct CaptureInput {
        std::size_t reg;
        Pin pin;
        std::uint32_t offset;
        friend bool operator==(const CaptureInput&, const CaptureInput&) = default;
    };

    struct PathSink {
        BitRef bit;
        std::optional<CaptureInput> capture{};
        friend bool operator==(const PathSink&, const PathSink&) = default;
    };

    struct ThroughSources {
        BitSet bits;
        bool all = false;
        [[nodiscard]] bool contains(const BitRef& source) const { return all || bits.contains(source); }
    };

    struct Exception {
        const constraints::PathException* declaration = nullptr;
        BitSet from;
        BitSet fromPins;
        std::vector<ThroughGroup> through;
        RegisterInputs to;
        std::vector<clock::ClockId> fromClocks;
        std::vector<clock::ClockId> toClocks;
        bool anyFrom = false;
        bool anyTo = false;
        bool active = true;
        std::vector<clock::ClockId> possibleFrom, possibleTo;
        FalsePathScope scope;
        std::string why;

        [[nodiscard]] bool matchesEdgeScope(const ClockEdge& source, const ClockEdge& destination) const {
            return (!scope.fromEdge || (source.clock.valid() && source.edge == *scope.fromEdge)) &&
                   (!scope.toEdge || destination.edge == *scope.toEdge);
        }

        [[nodiscard]] bool matchesEdges(const ClockEdge& source, const ClockEdge& destination) const {
            return active && matchesEdgeScope(source, destination);
        }
    };

    struct ScopedException {
        std::string_view first, second;
        [[nodiscard]] bool empty() const { return first.empty(); }
        friend bool operator==(const ScopedException&, const ScopedException&) = default;
    };

    struct ResetGroup {
        std::size_t path;
        std::vector<const Exception*> covering;
        ScopedException sharedScopedException;
        std::vector<std::string> memberFingerprints;
        bool allMembersCovered = false;
    };

    void findUnclockedLatchInputs(std::set<std::uint32_t>& noDomainSources) {
        if (st_.view.latchCount() == 0)
            return;
        auto& fromUnclocked = st_.result->skippedFromUnclockedSources;
        auto& toUnclocked = st_.result->skippedToUnclockedDestinations;
        const auto firstCount = fromUnclocked.size() + toUnclocked.size();
        const auto& design = st_.view.design();
        for (std::size_t i = 0; i < design.instances.size(); ++i) {
            st_.checkpoint();
            const ir::InstanceId inst{static_cast<std::uint32_t>(i)};
            const auto& latches = st_.view.bodyOf(inst).latches;
            for (std::size_t l = 0; l < latches.size(); ++l) {
                st_.checkpoint();
                const auto destination = st_.sg.latchNode(st_.view.globalLatch(inst, l));
                std::map<std::uint32_t, std::optional<BlackBoxDriverEvidence>> sources;
                std::unordered_set<std::uint32_t> cones;
                std::unordered_map<std::uint32_t, std::vector<ConeEntry>> mixedBlackBoxCones;
                ConeEntry scratch;
                for (const auto& chunk : latches[l].d.chunks()) {
                    if (chunk.isConst())
                        continue;
                    for (std::uint32_t offset = 0; offset < chunk.width; ++offset) {
                        if (offset % 256 == 0)
                            st_.checkpoint();
                        const BitRef sink{inst, chunk.net, chunk.offset + offset};
                        const auto input = st_.sg.inputOf(sink, latches[l].d.width());
                        if (input.isDirect() || cones.insert(input.cone).second) {
                            for (const auto& entry : st_.sg.entries(input, scratch)) {
                                // Q is part of the latch's hold state.
                                if (entry.node == destination || hasStaticRegisterOutput(entry.node))
                                    continue;
                                auto& evidence = sources[entry.node];
                                if (st_.sg.nodes()[entry.node].kind != SourceKind::BlackBox)
                                    continue;
                                if (!evidence)
                                    evidence.emplace();
                                if (const auto driver = uniformBlackBoxDriver(entry.node, entry.lo, entry.hi))
                                    addBlackBoxDriver(*evidence, *driver);
                                else if (input.isDirect())
                                    collectExactBlackBoxDrivers(*evidence, entry, sink);
                                else
                                    mixedBlackBoxCones[input.cone].push_back(entry);
                            }
                        }
                        // Shared hulls do not necessarily have the same exact
                        // sources for each bit of the latch's input.
                        if (const auto mixed = mixedBlackBoxCones.find(input.cone); mixed != mixedBlackBoxCones.end())
                            for (const auto& entry : mixed->second)
                                collectExactBlackBoxDrivers(*sources.at(entry.node), entry, sink);
                    }
                }
                for (auto& [source, evidence] : sources) {
                    st_.checkpoint();
                    if (domainOfNode(source).empty()) {
                        noDomainSources.insert(source);
                        fromUnclocked.push_back({source, destination, std::nullopt, MissingClock::Both, {},
                                                std::move(evidence)});
                    }
                    else {
                        toUnclocked.push_back({source, destination, std::nullopt, MissingClock::Destination});
                    }
                }
            }
        }
        const auto count = fromUnclocked.size() + toUnclocked.size() - firstCount;
        if (count != 0)
            st_.sink.report({"CDC-LATCH-INPUT-COVERAGE", Severity::Info,
                             std::to_string(count) + " connection(s) into latches have no destination clock domain",
                             {}, {}});
    }

    void findCrossings() {
        // A declared clock name may equal the display label of another clock's falling edge.
        std::unordered_set<std::string_view> clockNames;
        for (const auto& clock : st_.clocks.clocks)
            clockNames.insert(clock.name);
        for (std::uint32_t i = 0; i < st_.clocks.clocks.size(); ++i) {
            auto label = st_.edgeName({clock::ClockId{i}, ir::Edge::Neg});
            if (clockNames.contains(label))
                ambiguousResetCaptureLabels_.insert(std::move(label));
        }
        std::set<std::uint32_t> noDomainSources;
        auto& toUnclocked = st_.result->skippedToUnclockedDestinations;
        const auto& nodes = st_.sg.nodes();
        for (std::size_t g = 0; g < st_.view.registerCount(); ++g) {
            st_.checkpoint();
            const auto& dstDomain = st_.domain[g];
            // Whether a source node needs recording for this destination:
            // crossing, or without a clock domain on either side (reported).
            // Wide full-dependency cones read thousands of nodes per bit, so
            // the clock comparison is cached per node.
            std::unordered_map<std::uint32_t, bool> relevantCache;
            auto relevant = [&](std::uint32_t node, Pin pin) {
                auto [it, inserted] = relevantCache.try_emplace(node, false);
                if (inserted) {
                    const auto& srcDomain = sourceDomain(node, pin);
                    it->second = !hasStaticRegisterOutput(node) &&
                                 (dstDomain.empty() || srcDomain.empty() ||
                                  crossingBetween(srcDomain, dstDomain).crossing);
                }
                return it->second;
            };
            for (const Pin pin : {Pin::Data, Pin::Enable, Pin::SyncReset, Pin::AsyncReset}) {
                const auto bits = st_.sg.pinBits(g, pin);
                if (pin == Pin::AsyncReset && !bits.empty())
                    relevantCache.clear();
                std::vector<Agg> aggs;
                std::unordered_map<std::uint32_t, std::size_t> aggIndex;
                using PairKey = std::tuple<std::uint32_t, clock::ClockId, clock::ClockId, int>;
                using EvidenceKey = std::tuple<PairKey, std::optional<std::size_t>, int, int>;
                std::map<EvidenceKey, RetainedCrossing> retained;
                const auto pairKey = [&](std::uint32_t node, const CrossInfo& pair) -> PairKey {
                    const int edge = pin == Pin::AsyncReset ? static_cast<int>(pair.dst.edge) : -1;
                    return {node, pair.src.clock, pair.dst.clock, edge};
                };
                ConeEntry scratch;
                // Bits that read the same interned cone (the words of a memory, the bits of
                // a wide bus) have the same sources: each cone is walked once, for all of them.
                std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> byCone;
                const auto append = [](Agg& a, const ConeEntry& e, std::span<const std::uint32_t> dstBits, bool direct) {
                    a.dstBits.insert(a.dstBits.end(), dstBits.begin(), dstBits.end());
                    a.lo = std::min(a.lo, e.lo);
                    a.hi = std::max(a.hi, e.hi);
                    a.flags |= e.flags;
                    a.allDirect &= direct;
                };
                auto record = [&](const BitInput& bi, std::span<const std::uint32_t> dstBits) {
                    for (const auto& e : st_.sg.entries(bi, scratch)) {
                        if (e.node == SeqGraph::registerNode(g))
                            continue; // feedback from itself
                        const bool direct = bi.directNode == e.node;
                        if (relevant(e.node, pin)) {
                            auto [idx, inserted] = aggIndex.try_emplace(e.node, aggs.size());
                            if (inserted)
                                aggs.push_back(Agg{e.node, {}});
                            append(aggs[idx->second], e, dstBits, direct);
                        }
                        if (registerEndpointExceptions_.empty() || hasStaticRegisterOutput(e.node))
                            continue;
                        const auto& srcDomain = sourceDomain(e.node, pin);
                        for (const auto& src : srcDomain) {
                            if (st_.opt.unknownRelation != UnknownRelationPolicy::AssumeSync &&
                                st_.clocks.clock(src.clock).source.valid())
                                continue;
                            for (const auto& dst : dstDomain) {
                                if (clockRelation(src, dst) != ClockRelation::Unknown ||
                                    crossingRelation(src, dst) != ClockRelation::Synchronous)
                                    continue;
                                CrossInfo pair{true, src, dst, ClockRelation::Unknown,
                                               srcDomain.size() > 1 || dstDomain.size() > 1, nullptr, true};
                                Agg selected{e.node, {}, e.lo, e.hi, e.flags, direct};
                                for (const auto bit : dstBits) {
                                    st_.checkpoint();
                                    selected.dstBits.assign(1, bit);
                                    const auto assessment = assessEndpointExceptions(g, pin, selected, pair);
                                    if (!assessment.confirmed && !assessment.unresolved)
                                        continue;
                                    const bool data = pin == Pin::Data;
                                    const EvidenceKey key{pairKey(e.node, pair), data ? assessment.unresolved : std::nullopt,
                                        data ? static_cast<int>(src.edge) : -1, data ? static_cast<int>(dst.edge) : -1};
                                    auto& restored = retained.try_emplace(key,
                                        RetainedCrossing{Agg{e.node, {}}, pair, {}}).first->second;
                                    if (assessment.unresolved && !restored.crossing.unresolvedEndpointException)
                                        restored.crossing.unresolvedEndpointException = &exceptions_[*assessment.unresolved].declaration->loc;
                                    if (!data && pin != Pin::AsyncReset) {
                                        const auto edges = ClockEdgePair{src, dst};
                                        auto& clockPairs = restored.controlClockPairs;
                                        if (std::ranges::find(clockPairs, edges) == clockPairs.end())
                                            clockPairs.push_back(edges);
                                    }
                                    append(restored.aggregate, e, std::span{&bit, 1}, direct);
                                }
                            }
                        }
                    }
                };
                for (std::uint32_t i = 0; i < bits.size(); ++i) {
                    if (i != 0 && i % 256 == 0)
                        st_.checkpoint();
                    if (!bits[i].isDirect() && bits[i].cone != 0)
                        byCone[bits[i].cone].push_back(i);
                }
                // in bit order, a cone at its first bit: the sources are met in the same order
                for (std::uint32_t i = 0; i < bits.size(); ++i) {
                    if (i != 0 && i % 256 == 0)
                        st_.checkpoint();
                    const BitInput& bi = bits[i];
                    if (bi.isDirect() || bi.cone == 0)
                        record(bi, std::span<const std::uint32_t>(&i, 1));
                    else if (const auto& group = byCone[bi.cone]; group.front() == i)
                        record(bi, group);
                }
                if (!byCone.empty())
                    for (auto& a : aggs)
                        std::ranges::sort(a.dstBits);
                for (auto& a : aggs) {
                    st_.checkpoint();
                    const auto& srcDomain = sourceDomain(a.node, pin);
                    if (dstDomain.empty()) {
                        if (!srcDomain.empty())
                            toUnclocked.push_back({a.node, SeqGraph::registerNode(g), pin, MissingClock::Destination});
                        else {
                            noDomainSources.insert(a.node);
                            recordSkippedSource(g, pin, MissingClock::Both, a);
                        }
                        continue;
                    }
                    if (srcDomain.empty()) {
                        // An asynchronous reset from an input (or black box) without a clock
                        // domain is asynchronous to every clock: its release is checked (CDC-006).
                        const SourceKind k = nodes[a.node].kind;
                        if (pin == Pin::AsyncReset && (k == SourceKind::PrimaryInput || k == SourceKind::BlackBox)) {
                            ++st_.result->stats.asyncResetCrossings;
                            for (auto capture = dstDomain.begin(); capture != dstDomain.end(); ++capture)
                                if (std::find(dstDomain.begin(), capture, *capture) == capture)
                                    addResetPath(g, a, {true, {}, *capture, ClockRelation::Asynchronous}, true);
                        }
                        else {
                            noDomainSources.insert(a.node);
                            recordSkippedSource(g, pin, MissingClock::Source, a);
                        }
                        continue;
                    }
                    std::vector<CrossInfo> extraPairs;
                    const auto alternatives = srcDomain.size() > 1 || dstDomain.size() > 1 ? &extraPairs : nullptr;
                    const CrossInfo ci = crossingBetween(srcDomain, dstDomain, alternatives, pin);
                    if (!ci.crossing)
                        continue;
                    if (pin == Pin::AsyncReset)
                        ++st_.result->stats.asyncResetCrossings;
                    const auto emit = [&](const CrossInfo& pair) {
                        if (!retained.empty()) {
                            const auto key = pairKey(a.node, pair);
                            const auto first = retained.lower_bound({key, std::nullopt, -1, -1});
                            auto last = first;
                            while (last != retained.end() && std::get<0>(last->first) == key)
                                ++last;
                            retained.erase(first, last);
                        }
                        if (pin == Pin::AsyncReset)
                            addResetPath(g, a, pair, false);
                        else
                            addPath(g, pin, a, pair);
                    };
                    emit(ci);
                    for (const auto& pair : extraPairs) {
                        const bool represented = pin == Pin::AsyncReset ? sameResetScope(ci, pair) :
                            sameRegisterScope(ci, pair);
                        if (!represented)
                            emit(pair);
                    }
                }
                for (auto first = retained.begin(); first != retained.end();) {
                    const auto& key = std::get<0>(first->first);
                    auto last = first;
                    while (last != retained.end() && std::get<0>(last->first) == key)
                        ++last;

                    // Keep the physical bus width for CDC rules even when
                    // different endpoint evidence splits the crossing rows.
                    std::uint32_t groupWidth = 0;
                    if (pin == Pin::Data && std::next(first) != last) {
                        Agg bus{first->second.aggregate.node, {}};
                        for (auto it = first; it != last; ++it) {
                            st_.checkpoint();
                            const auto& a = it->second.aggregate;
                            bus.lo = std::min(bus.lo, a.lo);
                            bus.hi = std::max(bus.hi, a.hi);
                            bus.dstBits.insert(bus.dstBits.end(), a.dstBits.begin(), a.dstBits.end());
                        }
                        deduplicateBits(bus.dstBits);
                        groupWidth = pathWidth(bus);
                    }
                    for (auto it = first; it != last; ++it) {
                        auto& [aggregate, pair, controlClockPairs] = it->second;
                        deduplicateBits(aggregate.dstBits);
                        pair.endpointGroupWidth = groupWidth;
                        if (pin == Pin::AsyncReset) {
                            ++st_.result->stats.asyncResetCrossings;
                            addResetPath(g, aggregate, pair, false);
                        }
                        else
                            addPath(g, pin, aggregate, pair, controlClockPairs);
                    }
                    first = last;
                }
            }
        }
        for (auto& [key, group] : resetGroups_) {
            auto& path = st_.result->paths[group.path];
            if (!group.covering.empty())
                applyPathException(path, group.covering.front()->why);
            else if (!group.sharedScopedException.empty())
                applyPathException(path, group.sharedScopedException.first, group.sharedScopedException.second);
            else if (group.allMembersCovered) {
                path.combinedTimingExceptionCoverage = true;
                if (path.relation == ClockRelation::Unknown)
                    path.relation = ClockRelation::Asynchronous;
                path.notes.emplace_back("different timing exceptions cover the members of this reset group");
            }
            finalizeResetFingerprint(key, group, path);
        }
        resetGroups_.clear();

        if (!noDomainSources.empty()) {
            std::map<SourceKind, std::pair<std::size_t, std::string>> byKind;
            for (const auto n : noDomainSources) {
                auto& e = byKind[nodes[n].kind];
                if (e.first++ == 0)
                    e.second = nodes[n].name;
            }
            for (const auto& [kind, e] : byKind) {
                std::string why;
                switch (kind) {
                    case SourceKind::PrimaryInput:
                        why = "input port(s) without a clock domain (use set_input_delay -clock to assign one)";
                        break;
                    case SourceKind::Latch: why = "latch(es); latch clock domains are not analyzed yet"; break;
                    case SourceKind::BlackBox: why = "black-box output(s) with unknown clock domain"; break;
                    case SourceKind::Register: why = "register(s) whose clock could not be resolved"; break;
                }
                st_.sink.report({"CDC-NO-DOMAIN", Severity::Info,
                                 std::to_string(e.first) + " " + why +
                                     " feed clocked registers; these connections are not checked for CDC (e.g. '" +
                                     e.second + "')",
                                 {}, {}});
            }
        }
        if (!toUnclocked.empty())
            st_.sink.report({"CDC-NO-DOMAIN", Severity::Info,
                             std::to_string(toUnclocked.size()) +
                                 " connection(s) into registers with an unresolved clock are not checked for CDC",
                             {}, {}});
        findUnclockedLatchInputs(noDomainSources);
        auto& stats = st_.result->stats;
        stats.excludedNoDomainSources = noDomainSources.size();
        stats.excludedUnclockedDestinations = toUnclocked.size();
    }

    static constexpr unsigned roleMask(constraints::EndpointRole role) {
        return 1U << static_cast<unsigned>(role);
    }

    void bindRegisterInputs(RegisterInputs& inputs, std::span<const constraints::PathEndpoint> endpoints,
                            bool exactControl) {
        using constraints::EndpointRole;
        for (const auto& endpoint : endpoints) {
            if (endpoint.role == EndpointRole::Port)
                continue;
            const auto driver = st_.view.driver(endpoint.bit);
            if (driver.kind != DriverKind::Register)
                continue;
            const auto mask = static_cast<std::uint8_t>(roleMask(endpoint.role));
            if (endpoint.role == EndpointRole::AsyncClear || endpoint.role == EndpointRole::AsyncPreset) {
                if (endpoint.control.valid()) {
                    const auto control = exactControl ? endpoint.control : st_.view.driver(endpoint.control).bit;
                    inputs.asyncRoles[{driver.bit, control}] |= mask;
                }
            }
            else {
                inputs.roles[driver.bit] |= mask;
            }
        }
    }

    // Walk backwards from the timing sink. At a waypoint, consume the last
    // remaining group before following the physical aliases any further.
    // Reconvergent branches may visit a driver with different progress.
    ThroughSources traceThrough(const PathSink& sink, std::span<const ThroughGroup> groups) {
        // A leaf input is a terminal point. The same signal can drive other
        // registers or ports without going through this physical input pin.
        if (sink.capture && registerInputCovered(groups.back().registers, *sink.capture, true))
            groups = groups.first(groups.size() - 1);
        if (groups.empty())
            return {{}, true};
        if (std::ranges::any_of(groups, [](const ThroughGroup& group) { return group.bits.empty(); }))
            return {};
        if (groups.size() == 1)
            return {sourcesCoveredByPins(sink.bit, groups.front().bits)};
        BitSet covered, bypassed;
        std::vector<BitSet> seen(groups.size() + 1);
        std::vector<std::pair<BitRef, std::size_t>> pending{{sink.bit, groups.size()}};
        while (!pending.empty()) {
            st_.checkpoint();
            auto [bit, remaining] = pending.back();
            pending.pop_back();
            const auto driver = st_.view.driver(bit, [&](const BitRef& hop) {
                if (remaining != 0 && groups[remaining - 1].bits.contains(hop))
                    --remaining;
                return false;
            });
            if (!seen[remaining].insert(driver.bit).second)
                continue;
            if (driver.kind == DriverKind::Cell) {
                for (const auto& input : st_.sg.cellInputs(driver.bit.inst, driver.index, driver.bit.bit))
                    pending.emplace_back(input.bit, remaining);
            }
            else if (driver.kind == DriverKind::Register || driver.kind == DriverKind::PrimaryInput ||
                     driver.kind == DriverKind::Latch || driver.kind == DriverKind::UnresolvedInstance) {
                (remaining == 0 ? covered : bypassed).insert(driver.bit);
            }
        }
        std::erase_if(covered, [&](const BitRef& bit) { return bypassed.contains(bit); });
        return {std::move(covered)};
    }

    const ThroughSources& throughSources(const PathSink& sink, const Exception& exception) {
        if (throughSink_ != sink) {
            throughSink_ = sink;
            throughSources_.clear();
        }
        auto [entry, inserted] = throughSources_.try_emplace(&exception);
        if (inserted)
            entry->second = traceThrough(sink, exception.through);
        return entry->second;
    }

    struct ThroughCoverage {
        const Exception& exception;
        const ThroughSources& through;
        BitSet fromPins;
        bool allFrom;

        [[nodiscard]] bool contains(const BitRef& bit) const {
            return through.contains(bit) && (allFrom || exception.from.contains(bit) || fromPins.contains(bit));
        }
    };

    ThroughCoverage throughCoverage(const PathSink& sink, const Exception& exception, bool allFrom) {
        return {exception, throughSources(sink, exception),
                allFrom ? BitSet{} : sourcesCoveredByPins(sink.bit, exception.fromPins), allFrom};
    }

    void buildPathExceptions() {
        auto clocksNamed = [&](const std::vector<std::string>& patterns, std::vector<clock::ClockId>& out) {
            if (patterns.empty())
                return;
            for (std::size_t c = 0; c < st_.clocks.clocks.size(); ++c)
                if (std::ranges::any_of(patterns, [&](const std::string& p) {
                        return clock::clockMatches(p, st_.clocks.clocks[c]);
                    }))
                    out.push_back(clock::ClockId{static_cast<std::uint32_t>(c)});
        };
        const auto append = [&](const constraints::PathException& e, Exception x, bool anyFrom, bool anyTo,
                                bool unresolved) {
            const auto index = exceptions_.size();
            x.declaration = &e;
            if (unresolved)
                unresolvedEndpointExceptions_.push_back(index);
            x.scope = e.scope;
            x.why = e.command;
            if (!e.through.empty())
                x.why += " -through";
            if (x.scope.fromEdge)
                x.why += *x.scope.fromEdge == Edge::Pos ? " -rise_from" : " -fall_from";
            if (x.scope.toEdge)
                x.why += *x.scope.toEdge == Edge::Pos ? " -rise_to" : " -fall_to";
            if (x.scope.checks != FalsePathScope::Both)
                x.why += x.scope.checks == FalsePathScope::Setup ? " -setup" : " -hold";
            x.why += " (" + toString(e.loc) + ")";
            x.from = sourceEndpoints(e.from);
            x.fromPins.insert(e.fromPins.begin(), e.fromPins.end());
            for (const auto& group : e.through) {
                auto& through = x.through.emplace_back();
                through.bits.insert(group.bits.begin(), group.bits.end());
                bindRegisterInputs(through.registers, group.registerInputs, true);
            }
            bindRegisterInputs(x.to, e.to, false);
            x.anyFrom = anyFrom;
            x.anyTo = anyTo;
            const bool physical = !e.from.empty() || !e.fromPins.empty() || !e.to.empty() || !e.through.empty();
            const bool reachesRegister = x.anyTo || !x.toClocks.empty() || !x.possibleTo.empty() ||
                                         !x.to.empty();
            if (physical && reachesRegister)
                registerEndpointExceptions_.push_back(index);
            if (x.active && x.scope.isRestricted()) {
                hasScopedExceptions_ = true;
                if (!physical && !x.fromClocks.empty() && !x.toClocks.empty())
                    scopedClockExceptions_.push_back(index);
            }
            exceptions_.push_back(std::move(x));
        };
        for (std::size_t k = 0; k < st_.cons.pathExceptions.size(); ++k) {
            st_.checkpoint();
            const auto& e = st_.cons.pathExceptions[k];
            Exception x;
            x.active = k >= st_.clocks.inactivePathExceptions.size() || !st_.clocks.inactivePathExceptions[k];
            const auto pending = st_.clocks.unresolvedEndpointClocks.find(k);
            const bool unresolved = pending != st_.clocks.unresolvedEndpointClocks.end();
            if (unresolved) {
                x.possibleFrom = pending->second.first;
                x.possibleTo = pending->second.second;
            }
            else if (!x.active) {
                x.declaration = &e;
                exceptions_.push_back(std::move(x));
                continue;
            }
            if (!e.scope.isRestricted()) {
                clocksNamed(e.fromClocks, x.fromClocks);
                clocksNamed(e.toClocks, x.toClocks);
            }
            if (k < st_.clocks.pathExceptionClocks.size()) {
                const auto& [from, to] = st_.clocks.pathExceptionClocks[k];
                x.fromClocks.insert(x.fromClocks.end(), from.begin(), from.end());
                x.toClocks.insert(x.toClocks.end(), to.begin(), to.end());
            }
            append(e, std::move(x), !e.hasFrom(), !e.hasTo(), unresolved);
        }
        const auto& scopes = st_.cons.discardedTclScopes.exceptions;
        for (std::size_t k = 0; k < scopes.size(); ++k) {
            st_.checkpoint();
            const auto resolved = st_.clocks.discardedTclEndpointClocks.find(k);
            if (resolved == st_.clocks.discardedTclEndpointClocks.end())
                continue;
            const auto& scope = scopes[k];
            Exception x;
            x.active = false;
            x.possibleFrom = resolved->second.first;
            x.possibleTo = resolved->second.second;
            append(scope.path, std::move(x), scope.anyFrom, scope.anyTo, true);
        }
    }

    unsigned uncoveredOutputChecks(unsigned checks, std::span<const std::size_t> portScopes,
                                   std::span<const std::size_t> sourceScopes, const BitRef& sink,
                                   const ConeEntry& source, const ClockEdge& launch, const ClockEdge& capture) {
        if (portScopes.empty() && sourceScopes.empty())
            return checks;
        for (const auto check : {FalsePathScope::Setup, FalsePathScope::Hold}) {
            if (!(checks & check))
                continue;
            const auto matches = [&](const Exception& exception) {
                return (exception.scope.checks & check) && exception.matchesEdges(launch, capture);
            };
            const bool clockCovered = std::ranges::any_of(portScopes, [&](std::size_t index) {
                const auto& exception = exceptions_[index];
                return exception.through.empty() && matches(exception) && (exception.anyFrom ||
                    std::ranges::find(exception.fromClocks, launch.clock) != exception.fromClocks.end());
            });
            if (clockCovered) {
                checks &= ~check;
                continue;
            }
            BitSet cutPins;
            std::vector<ThroughCoverage> through;
            const auto collect = [&](std::span<const std::size_t> scopes) {
                for (const auto index : scopes) {
                    const auto& exception = exceptions_[index];
                    if (!matches(exception))
                        continue;
                    if (exception.through.empty())
                        cutPins.insert(exception.fromPins.begin(), exception.fromPins.end());
                    else
                        through.push_back(throughCoverage({sink}, exception, launchCoveredByClock(exception, launch.clock)));
                }
            };
            collect(portScopes);
            collect(sourceScopes);
            const auto throughPins = sourcesCoveredByPins(sink, cutPins);
            const bool covered = sourceBitsCovered(sink, source, [&](const BitRef& bit) {
                if (throughPins.contains(bit))
                    return true;
                if (std::ranges::any_of(through, [&](const ThroughCoverage& clause) { return clause.contains(bit); }))
                    return true;
                const auto matchesBit = [&](std::size_t index) {
                    const auto& exception = exceptions_[index];
                    return exception.through.empty() && matches(exception) && exception.from.contains(bit);
                };
                // With a clock destination or no destination, only explicitly
                // named source bits can exempt an output dependency.
                return std::ranges::any_of(portScopes, matchesBit) || std::ranges::any_of(sourceScopes, matchesBit);
            });
            if (covered)
                checks &= ~check;
        }
        return checks;
    }

    static bool launchCoveredByClock(const Exception& exception, clock::ClockId clock, bool possible = false) {
        return exception.anyFrom || (clock.valid() &&
            (std::ranges::find(exception.fromClocks, clock) != exception.fromClocks.end() ||
             (possible && std::ranges::find(exception.possibleFrom, clock) != exception.possibleFrom.end())));
    }

    static bool captureCoveredByClock(const Exception& exception, clock::ClockId clock, bool possible = false) {
        return exception.anyTo || std::ranges::find(exception.toClocks, clock) != exception.toClocks.end() ||
            (possible && std::ranges::find(exception.possibleTo, clock) != exception.possibleTo.end());
    }

    bool outputHasUnresolvedException(const BitRef& port, const BitRef& sink, const ConeEntry& source,
                                      const ClockEdge& launch, const ClockEdge& capture, unsigned checks) {
        return std::ranges::any_of(unresolvedEndpointExceptions_, [&](std::size_t index) {
            const auto& x = exceptions_[index];
            if (!(x.scope.checks & checks) || !x.matchesEdgeScope(launch, capture))
                return false;
            if (!x.through.empty() && !sourceBitsCovered(sink, source, [&](const BitRef& bit) {
                    return throughSources({sink}, x).contains(bit);
                }))
                return false;
            const auto& declaration = *x.declaration;
            const bool namedPort = std::ranges::any_of(declaration.to, [&](const auto& target) {
                return target.role == constraints::EndpointRole::Port && target.bit == port;
            });
            if (!namedPort && !captureCoveredByClock(x, capture.clock, true))
                return false;
            const bool captureConfirmed = namedPort || captureCoveredByClock(x, capture.clock);
            const bool launchPossible = launchCoveredByClock(x, launch.clock, true);
            if (launchCoveredByClock(x, launch.clock))
                return !x.active || !captureConfirmed;
            if (launchPossible && (!x.active || !captureConfirmed))
                return true;
            if (x.active && captureConfirmed && !launchPossible)
                return false;
            const auto endpointConfirmed = [&] {
                if (x.from.empty() && x.fromPins.empty())
                    return false;
                const auto pins = sourcesCoveredByPins(sink, x.fromPins);
                return sourceBitsCovered(sink, source, [&](const BitRef& bit) {
                    return x.from.contains(bit) || pins.contains(bit);
                });
            }();
            return (launchPossible || endpointConfirmed) && (!x.active || !captureConfirmed || !endpointConfirmed);
        });
    }

    static bool destinationBitCovered(const RegisterInputs& endpoints, const BitRef& bit,
                                      constraints::EndpointRole role) {
        const auto it = endpoints.roles.find(bit);
        return it != endpoints.roles.end() &&
               (it->second & (roleMask(constraints::EndpointRole::Any) | roleMask(role))) != 0;
    }

    bool registerInputCovered(const RegisterInputs& endpoints, const CaptureInput& input, bool exactControl) const {
        if (endpoints.empty())
            return false;
        using constraints::EndpointRole;
        const auto& dst = st_.sg.nodes()[input.reg];
        const auto coversBit = [&](const BitRef& q, EndpointRole role) {
            return destinationBitCovered(endpoints, q, role);
        };
        if (input.pin == Pin::Data)
            return coversBit(bitOffset(dst.first, input.offset), EndpointRole::Data);
        // Enable and reset inputs apply to every Q bit of this register.
        const auto last = bitOffset(dst.first, dst.width - 1);
        if (input.pin == Pin::Enable)
            return allBitsCovered(dst.first, last, [&](const BitRef& q) {
                return coversBit(q, EndpointRole::Enable);
            });

        const auto [inst, registerIndex] = st_.sg.localRegister(input.reg);
        const auto& reg = st_.view.bodyOf(inst).registers[registerIndex];
        if (input.pin == Pin::SyncReset)
            return allBitsCovered(dst.first, last, [&](const BitRef& q) {
                const auto value = graph::DesignView::constBit(reg.syncReset->value, q.bit - dst.first.bit);
                if (value == Logic::L0 || value == Logic::L1)
                    return coversBit(q, value == Logic::L1 ? EndpointRole::SyncSet : EndpointRole::SyncClear);
                return coversBit(q, EndpointRole::Any);
            });

        const auto& reset = reg.asyncResets[input.offset];
        const auto signal = st_.view.bitOf(inst, reset.signal, 0);
        if (!signal)
            return false;
        const auto control = exactControl ? *signal : st_.view.driver(*signal).bit;
        return allBitsCovered(dst.first, last, [&](const BitRef& q) {
            if (coversBit(q, EndpointRole::Any))
                return true;
            const auto it = endpoints.asyncRoles.find({q, control});
            if (it == endpoints.asyncRoles.end())
                return false;
            const auto value = graph::DesignView::constBit(reset.value, q.bit - dst.first.bit);
            if (value != Logic::L0 && value != Logic::L1)
                return false;
            const auto role = value == Logic::L1 ? EndpointRole::AsyncPreset : EndpointRole::AsyncClear;
            return (it->second & roleMask(role)) != 0;
        });
    }

    bool destinationCovered(const Exception& x, std::size_t g, Pin pin, const Agg& a,
                            clock::ClockId clock, bool possible = false) const {
        return captureCoveredByClock(x, clock, possible) ||
               std::ranges::all_of(a.dstBits, [&](std::uint32_t bit) {
                   return registerInputCovered(x.to, {g, pin, bit}, false);
               });
    }

    bool exceptionCovers(const Exception& x, std::size_t g, Pin pin, const Agg& a, const CrossInfo& ci,
                         bool unclockedSource, bool possible = false) {
        if (!x.matchesEdgeScope(ci.src, ci.dst) || (!possible && !x.active))
            return false;
        const bool allFrom = launchCoveredByClock(x, unclockedSource ? clock::ClockId{} : ci.src.clock, possible);
        if (!destinationCovered(x, g, pin, a, ci.dst.clock, possible))
            return false;
        if (allFrom && x.through.empty())
            return true;
        const auto coversBit = [&](const BitRef& bit) { return x.from.contains(bit); };
        if (x.fromPins.empty() && x.through.empty()) {
            const auto low = st_.sg.sourceBit(a.node, a.lo);
            const auto high = st_.sg.sourceBit(a.node, a.hi);
            if (!coversBit(low) || !coversBit(high))
                return false;
            if (allSourceBitsCovered(a.node, a.lo, a.hi, coversBit))
                return true;
        }
        // The aggregate can span disconnected bits or branches that reach
        // different lanes. Verify each contributing destination dependency.
        const auto inputs = st_.sg.pinBits(g, pin);
        return std::ranges::all_of(a.dstBits, [&](std::uint32_t bit) {
            st_.checkpoint();
            const auto sink = st_.pinBit(g, pin, bit);
            ConeEntry scratch;
            const auto entries = st_.sg.entries(inputs[bit], scratch);
            const auto source = std::ranges::find(entries, a.node, &ConeEntry::node);
            if (!sink || source == entries.end())
                return false;
            if (!x.through.empty()) {
                const auto through = throughCoverage({*sink, CaptureInput{g, pin, bit}}, x, allFrom);
                return sourceBitsCovered(*sink, *source, [&](const BitRef& src) { return through.contains(src); });
            }
            const auto throughPins = sourcesCoveredByPins(*sink, x.fromPins);
            return sourceBitsCovered(*sink, *source, [&](const BitRef& src) {
                return coversBit(src) || throughPins.contains(src);
            });
        });
    }

    struct EndpointExceptionAssessment {
        bool confirmed = false;
        std::optional<std::size_t> unresolved;
    };

    EndpointExceptionAssessment assessEndpointExceptions(std::size_t g, Pin pin, const Agg& a, const CrossInfo& ci) {
        EndpointExceptionAssessment result;
        unsigned checks = 0;
        bool canCombine = false;
        for (const auto index : registerEndpointExceptions_) {
            st_.checkpoint();
            const auto& x = exceptions_[index];
            if (!x.matchesEdgeScope(ci.src, ci.dst))
                continue;
            if (exceptionCovers(x, g, pin, a, ci, false)) {
                checks |= x.scope.checks;
                if (checks == FalsePathScope::Both)
                    return {true, std::nullopt};
            }
            else if (!result.unresolved && (!x.active || !x.possibleFrom.empty() || !x.possibleTo.empty()) &&
                     exceptionCovers(x, g, pin, a, ci, false, true)) {
                result.unresolved = index;
            }
            canCombine |= x.active && destinationCovered(x, g, pin, a, ci.dst.clock);
        }
        if (checks != 0) {
            // A clause that names clocks can cover the other check for
            // an endpoint-scoped clause on this same dependency.
            for (const auto& x : exceptions_) {
                st_.checkpoint();
                if ((x.scope.checks & ~checks) && exceptionCovers(x, g, pin, a, ci, false)) {
                    checks |= x.scope.checks;
                    if (checks == FalsePathScope::Both)
                        return {true, std::nullopt};
                }
            }
        }
        if (canCombine && pin == Pin::Data && exceptions_.size() > 1 && combinedDataExceptionsCoverPair(g, a, ci))
            return {true, std::nullopt};
        return result;
    }

    // An aggregate crossing can represent more clocks than the example pair.
    bool everyCrossingPair(std::size_t g, Pin pin, const Agg& a, const CrossInfo& ci, const auto& coversPair) {
        for (const auto& destination : st_.domain[g]) {
            if (pin == Pin::AsyncReset ? destination != ci.dst :
                ci.clockPairOnly && destination.clock != ci.dst.clock)
                continue;
            for (const auto& source : sourceDomain(a.node, pin)) {
                const auto relation = ci.retainedByEndpoint && source == ci.src && destination == ci.dst
                    ? ci.relation : crossingRelation(source, destination);
                if ((pin == Pin::AsyncReset || ci.clockPairOnly) &&
                    (source.clock != ci.src.clock || relation != ci.relation))
                    continue;
                if ((relation == ClockRelation::Asynchronous || relation == ClockRelation::Unknown) &&
                    !coversPair(CrossInfo{true, source, destination, relation}))
                    return false;
            }
        }
        return true;
    }

    bool exceptionCoversAllPairs(const Exception& exception, std::size_t g, Pin pin, const Agg& a,
                                 const CrossInfo& ci) {
        return everyCrossingPair(g, pin, a, ci, [&](const CrossInfo& pair) {
            return exceptionCovers(exception, g, pin, a, pair, false);
        });
    }

    struct DataExceptionCoverage {
        unsigned allSourceChecks = 0;
        std::vector<const Exception*> namedSources;

        void add(const Exception& exception, bool allSourceBits) {
            if (allSourceBits)
                allSourceChecks |= exception.scope.checks;
            else
                namedSources.push_back(&exception);
        }
    };

    bool combinedDataSourcesCover(const PathSink& endpoint, const ConeEntry& source, clock::ClockId launch,
                                 const DataExceptionCoverage& allDestinations, const DataExceptionCoverage& destination) {
        const auto& sink = endpoint.bit;
        const unsigned allSourceChecks = allDestinations.allSourceChecks | destination.allSourceChecks;
        const auto low = st_.sg.sourceBit(source.node, source.lo);
        const auto high = st_.sg.sourceBit(source.node, source.hi);
        const auto span = static_cast<std::size_t>(source.hi) - source.lo + 1;
        std::unordered_map<std::uint32_t, unsigned> sourceChecks;
        std::vector<const Exception*> broadSources;
        std::vector<ThroughCoverage> through;
        BitSet setupPins, holdPins;
        for (const auto* coverage : {&allDestinations, &destination}) {
            for (const auto* exception : coverage->namedSources) {
                if (!exception->through.empty()) {
                    through.push_back(throughCoverage(endpoint, *exception, launchCoveredByClock(*exception, launch)));
                    continue;
                }
                if (!(allSourceChecks & FalsePathScope::Setup) && (exception->scope.checks & FalsePathScope::Setup))
                    setupPins.insert(exception->fromPins.begin(), exception->fromPins.end());
                if (!(allSourceChecks & FalsePathScope::Hold) && (exception->scope.checks & FalsePathScope::Hold))
                    holdPins.insert(exception->fromPins.begin(), exception->fromPins.end());
                if (exception->from.size() >= span) {
                    broadSources.push_back(exception);
                    continue;
                }
                // Index sparse clauses by source bit. Broad clauses are
                // cheaper to probe on demand, especially for narrow cones.
                for (const auto& bit : exception->from) {
                    st_.checkpoint();
                    if (bit.inst == low.inst && bit.net == low.net && bit.bit >= low.bit && bit.bit <= high.bit)
                        sourceChecks[bit.bit] |= exception->scope.checks;
                }
            }
        }
        const auto setupCovered = sourcesCoveredByPins(sink, setupPins);
        const auto holdCovered = sourcesCoveredByPins(sink, holdPins);
        return sourceBitsCovered(sink, source, [&](const BitRef& bit) {
            unsigned checks = allSourceChecks;
            if (setupCovered.contains(bit))
                checks |= FalsePathScope::Setup;
            if (holdCovered.contains(bit))
                checks |= FalsePathScope::Hold;
            if (const auto it = sourceChecks.find(bit.bit); it != sourceChecks.end())
                checks |= it->second;
            for (const auto& clause : through)
                if (clause.contains(bit))
                    checks |= clause.exception.scope.checks;
            if (checks == FalsePathScope::Both)
                return true;
            for (const auto* exception : broadSources) {
                if (exception->from.contains(bit))
                    checks |= exception->scope.checks;
                if (checks == FalsePathScope::Both)
                    return true;
            }
            return false;
        });
    }

    bool combinedDataExceptionsCoverPair(std::size_t g, const Agg& a, const CrossInfo& pair) {
        const auto inputs = st_.sg.pinBits(g, Pin::Data);
        const auto& destination = st_.sg.nodes()[g];
        struct Binding {
            const Exception* exception;
            bool allSourceBits;
        };
        DataExceptionCoverage allDestinations, firstDestination;
        std::vector<Binding> namedDestinations;
        const auto first = bitOffset(destination.first, a.dstBits.front());
        for (const auto& exception : exceptions_) {
            st_.checkpoint();
            if (!exception.matchesEdges(pair.src, pair.dst))
                continue;
            const bool allFrom = launchCoveredByClock(exception, pair.src.clock);
            if (!allFrom && exception.from.empty() && exception.fromPins.empty())
                continue;
            const bool unrestrictedSource = allFrom && exception.through.empty();
            if (captureCoveredByClock(exception, pair.dst.clock)) {
                allDestinations.add(exception, unrestrictedSource);
            }
            else if (!exception.to.roles.empty()) {
                namedDestinations.push_back({&exception, unrestrictedSource});
                if (destinationBitCovered(exception.to, first, constraints::EndpointRole::Data))
                    firstDestination.add(exception, unrestrictedSource);
            }
        }
        const auto covers = [&](std::uint32_t offset, const DataExceptionCoverage& lane) {
            st_.checkpoint();
            if ((allDestinations.allSourceChecks | lane.allSourceChecks) == FalsePathScope::Both)
                return true;
            if (allDestinations.namedSources.empty() && lane.namedSources.empty())
                return false;
            const auto sink = st_.pinBit(g, Pin::Data, offset);
            ConeEntry scratch;
            const auto entries = st_.sg.entries(inputs[offset], scratch);
            const auto source = std::ranges::find(entries, a.node, &ConeEntry::node);
            return sink && source != entries.end() &&
                   combinedDataSourcesCover({*sink, CaptureInput{g, Pin::Data, offset}},
                                           *source, pair.src.clock, allDestinations, lane);
        };
        // Reject an uncovered path before allocating an index for its other lanes.
        if (!covers(a.dstBits.front(), firstDestination))
            return false;
        const auto remaining = std::span(a.dstBits).subspan(1);
        if (remaining.empty())
            return true;
        if (allDestinations.allSourceChecks == FalsePathScope::Both)
            return true;

        std::unordered_map<std::uint32_t, DataExceptionCoverage> destinations;
        std::vector<Binding> broadDestinations;
        constexpr auto dataRoles = roleMask(constraints::EndpointRole::Any) | roleMask(constraints::EndpointRole::Data);
        for (const auto& binding : namedDestinations) {
            st_.checkpoint();
            const auto& exception = *binding.exception;
            if (exception.to.roles.size() >= remaining.size()) {
                broadDestinations.push_back(binding);
                continue;
            }
            for (const auto& [bit, roles] : exception.to.roles) {
                st_.checkpoint();
                if ((roles & dataRoles) != 0 && bit.inst == destination.first.inst && bit.net == destination.first.net &&
                    bit.bit >= destination.first.bit && bit.bit - destination.first.bit < destination.width)
                    destinations[bit.bit - destination.first.bit].add(exception, binding.allSourceBits);
            }
        }
        const DataExceptionCoverage none;
        DataExceptionCoverage expanded;
        return std::ranges::all_of(remaining, [&](std::uint32_t offset) {
            const auto it = destinations.find(offset);
            const auto& lane = it == destinations.end() ? none : it->second;
            if (broadDestinations.empty())
                return covers(offset, lane);
            // Broad selectors remain membership tests instead of duplicating
            // their destination ranges in the sparse index.
            expanded = lane;
            const auto bit = bitOffset(destination.first, offset);
            for (const auto& binding : broadDestinations)
                if (destinationBitCovered(binding.exception->to, bit, constraints::EndpointRole::Data))
                    expanded.add(*binding.exception, binding.allSourceBits);
            return covers(offset, expanded);
        });
    }

    bool combinedDataExceptionsCover(std::size_t g, const Agg& a, const CrossInfo& ci) {
        if (exceptions_.size() < 2)
            return false;
        bool hasPair = false;
        return everyCrossingPair(g, Pin::Data, a, ci, [&](const CrossInfo& pair) {
            hasPair = true;
            return combinedDataExceptionsCoverPair(g, a, pair);
        }) && hasPair;
    }

    ScopedException scopedException(std::size_t g, Pin pin, const Agg& a, const CrossInfo& ci, bool unclockedSource) {
        if (!hasScopedExceptions_)
            return {};
        const Exception* setup = nullptr;
        const Exception* hold = nullptr;
        for (const auto& exception : exceptions_) {
            // External reset paths already represent one capture edge.
            if (!exceptionCovers(exception, g, pin, a, ci, unclockedSource) ||
                (!unclockedSource && !exceptionCoversAllPairs(exception, g, pin, a, ci)))
                continue;
            if (!setup && (exception.scope.checks & FalsePathScope::Setup))
                setup = &exception;
            if (!hold && (exception.scope.checks & FalsePathScope::Hold))
                hold = &exception;
            if (setup && hold) {
                if (setup == hold)
                    return {setup->why, {}};
                return {setup->why, hold->why};
            }
        }
        return {};
    }

    static void applyPathException(CdcPath& p, std::string_view first, std::string_view second = {}) {
        p.timingException = first;
        p.timingExceptionSplit = second.empty() ? 0 : first.size();
        if (!second.empty()) {
            p.timingException += CdcPath::timingExceptionJoin;
            p.timingException += second;
        }
        const auto& why = p.timingException;
        if (p.relation == ClockRelation::Unknown) {
            p.relation = ClockRelation::Asynchronous;
            p.notes.push_back("the clock relation is unknown, but " + why +
                              " constrains this crossing: it is analyzed as asynchronous");
        }
        else {
            p.notes.push_back(why + " covers this crossing: the designer excludes it from timing analysis "
                                    "(typically a value that is static while it is used); a CDC structure is "
                                    "still required unless the value cannot change while the destination samples it");
        }
    }

    CdcPath makePath(std::size_t g, Pin pin, const Agg& a, const CrossInfo& ci, bool unclockedSource) {
        const auto& nodes = st_.sg.nodes();
        CdcPath p;
        p.id = st_.result->paths.size();
        p.srcNode = a.node;
        p.dstRegister = g;
        p.pin = pin;
        p.srcClock = ci.src;
        p.dstClock = ci.dst;
        p.relation = ci.relation;
        if (!unclockedSource && ci.relation == ClockRelation::Unknown &&
            ambiguousVirtualInputCapture(ci.src.clock, ci.dst.clock))
            p.notes.emplace_back("The virtual input clock has no unique verified capture clock family");
        if (ci.unresolvedEndpointException)
            p.unresolvedEndpointException = *ci.unresolvedEndpointException;
        p.srcUnclocked = unclockedSource;
        p.srcClockName = unclockedSource ? std::string("(asynchronous input)") : st_.edgeName(ci.src);
        p.dstClockName = st_.edgeName(ci.dst);
        p.srcName = nodes[a.node].name;
        p.dstName = nodes[g].name;
        p.srcLoc = nodes[a.node].loc;
        p.dstLoc = nodes[g].loc;
        p.srcBitLo = a.lo;
        p.srcBitHi = a.hi;
        p.dstBits = a.dstBits;
        p.throughLogic = (a.flags & ConeEntry::kLogic) != 0;
        p.throughSelect = (a.flags & ConeEntry::kSelect) != 0;
        return p;
    }

    static void deduplicateBits(std::vector<std::uint32_t>& bits) {
        std::ranges::sort(bits);
        bits.erase(std::unique(bits.begin(), bits.end()), bits.end());
    }

    std::uint32_t pathWidth(const Agg& a) const {
        // A memory read delivers one element per access, not the whole array.
        std::uint32_t srcBits = a.hi - a.lo + 1;
        const auto elementWidth = st_.sg.nodes()[a.node].elemWidth;
        if (elementWidth > 0)
            srcBits = std::min(srcBits, elementWidth);
        return std::max(static_cast<std::uint32_t>(a.dstBits.size()), srcBits);
    }

    template <class Append>
    void forEachBitRange(const std::vector<std::uint32_t>& bits, Append append) const {
        for (std::size_t i = 0; i < bits.size();) {
            st_.checkpoint();
            const auto first = bits[i++];
            auto last = first;
            while (i < bits.size() && bits[i] == last + 1)
                last = bits[i++];
            append(first, last);
        }
    }

    static void appendFingerprintName(std::string& scope, std::string_view name) {
        scope += std::to_string(name.size()) + ":";
        scope += name;
    }

    void appendBitName(std::string& scope, const BitRef& bit) const {
        appendFingerprintName(scope, st_.view.name(bit));
    }

    std::optional<std::vector<std::uint32_t>> sourceBitOffsets(const BitRef& sink, const ConeEntry& dependency, bool bounded) {
        const auto lo = st_.sg.sourceBit(dependency.node, dependency.lo);
        const auto hi = st_.sg.sourceBit(dependency.node, dependency.hi);
        const auto& source = st_.sg.nodes()[dependency.node];
        const auto* exact = source.kind == SourceKind::Register || source.kind == SourceKind::PrimaryInput
            ? st_.exactSourcesAt(sink, bounded) : st_.endpointSourcesAt(sink, bounded);
        if (!exact || !exact->contains(lo) || !exact->contains(hi))
            return std::nullopt;
        std::vector<std::uint32_t> bits;
        if (hi.bit - lo.bit == dependency.hi - dependency.lo) {
            for (const auto& bit : *exact) {
                st_.checkpoint();
                if (bit.inst == lo.inst && bit.net == lo.net && bit.bit >= lo.bit && bit.bit <= hi.bit)
                    bits.push_back(bit.bit);
            }
            std::ranges::sort(bits);
        }
        else {
            // Sparse primary-input domains have compact node offsets.
            // Restrict the trace to the physical bits belonging to this node.
            for (auto offset = dependency.lo;; ++offset) {
                st_.checkpoint();
                const auto bit = st_.sg.sourceBit(dependency.node, offset);
                if (exact->contains(bit))
                    bits.push_back(bit.bit);
                if (offset == dependency.hi)
                    break;
            }
        }
        return bits;
    }

    std::optional<std::string> dataSourceFingerprint(const BitRef& sink, const ConeEntry& dependency, bool bounded) {
        const auto lo = st_.sg.sourceBit(dependency.node, dependency.lo);
        const auto hi = st_.sg.sourceBit(dependency.node, dependency.hi);
        const auto& source = st_.sg.nodes()[dependency.node];
        std::string scope;
        if (lo == hi) {
            appendBitName(scope, lo);
            appendBitName(scope, hi);
        }
        else {
            const auto bits = sourceBitOffsets(sink, dependency, bounded);
            if (!bits)
                return std::nullopt;
            forEachBitRange(*bits, [&](std::uint32_t first, std::uint32_t last) {
                appendBitName(scope, {lo.inst, lo.net, first});
                appendBitName(scope, {lo.inst, lo.net, last});
            });
        }
        return fingerprintOf(source.name, "endpoint sources", scope);
    }

    void appendDataDependencies(CdcPath& path, std::string& scope, bool retainedByEndpoint) {
        const auto firstDestination = st_.sg.nodes()[path.dstRegister].first;
        const auto inputs = st_.sg.pinBits(path.dstRegister, Pin::Data);
        // Cache by the physical cone root, because cones with identical source
        // hulls can have different source bits.
        std::unordered_map<BitRef, std::optional<std::string>, graph::BitRefHash> fingerprints;
        for (const auto bit : path.dstBits) {
            st_.checkpoint();
            appendBitName(scope, bitOffset(firstDestination, bit));
            ConeEntry scratch;
            const auto entries = st_.sg.entries(inputs[bit], scratch);
            const auto dependency = std::ranges::find(entries, path.srcNode, &ConeEntry::node);
            const auto sink = st_.pinBit(path.dstRegister, Pin::Data, bit);
            if (dependency != entries.end() && sink) {
                const auto root = st_.view.driver(*sink).bit;
                auto [entry, inserted] = fingerprints.try_emplace(root);
                if (inserted)
                    entry->second = dataSourceFingerprint(*sink, *dependency, !retainedByEndpoint);
                if (entry->second) {
                    scope += *entry->second;
                    continue;
                }
            }
            path.fingerprintVerified = false;
            scope += "unverified";
            appendBitName(scope, st_.sg.sourceBit(path.srcNode, path.srcBitLo));
            appendBitName(scope, st_.sg.sourceBit(path.srcNode, path.srcBitHi));
        }
        if (!path.fingerprintVerified)
            path.notes.emplace_back(retainedByEndpoint
                ? "The endpoint source bits could not be fully verified for a fingerprint waiver"
                : "The data source bits could not be fully verified for a fingerprint waiver");
    }

    void appendResetEffects(CdcPath& path, std::string& scope, InstanceId inst, const SourceNode& node,
                            const SigSpec& value) {
        // Encode each Q bit's load, including holds and four-state literals.
        // A dynamic reset load cannot be verified by this fingerprint.
        std::uint32_t offset = 0;
        for (const auto& chunk : value.chunks()) {
            for (std::uint32_t i = 0; i < chunk.width; ++i, ++offset) {
                st_.checkpoint();
                if (chunk.isConst()) {
                    scope += "01xz"[static_cast<std::size_t>(chunk.constant[i])];
                    continue;
                }
                const auto driver = st_.view.driver({inst, chunk.net, chunk.offset + i});
                if (driver.kind == DriverKind::Constant)
                    scope += "01xz"[static_cast<std::size_t>(driver.constant)];
                else if (driver.bit == bitOffset(node.first, offset))
                    scope += 'H';
                else {
                    scope += 'D';
                    appendBitName(scope, driver.bit);
                    path.fingerprintVerified = false;
                }
            }
        }
    }

    void appendControlDependencies(CdcPath& path, std::string& scope) {
        const auto& node = st_.sg.nodes()[path.dstRegister];
        const auto& input = st_.sg.pinBits(path.dstRegister, path.pin).front();
        const auto sink = st_.pinBit(path.dstRegister, path.pin, 0);
        ConeEntry scratch;
        const auto entries = st_.sg.entries(input, scratch);
        const auto entry = std::ranges::find(entries, path.srcNode, &ConeEntry::node);
        const auto source = sink && entry != entries.end() ? dataSourceFingerprint(*sink, *entry, true) : std::nullopt;
        path.fingerprintVerified &= source.has_value();

        scope += "|control dependencies|";
        appendBitName(scope, node.first);
        appendBitName(scope, bitOffset(node.first, node.width - 1));
        appendFingerprintName(scope, source.value_or("unverified"));
        scope += input.isDirect() ? '1' : '0';
        scope += input.directInverted ? '1' : '0';
        if (sink && !input.isDirect()) {
            const auto driver = st_.view.driver(*sink);
            if (driver.kind == DriverKind::Cell)
                appendFingerprintName(scope, toString(st_.view.bodyOf(driver.bit.inst).cells[driver.index].kind));
        }
        if (path.pin == Pin::SyncReset) {
            const auto [inst, registerIndex] = st_.sg.localRegister(path.dstRegister);
            const auto& reset = *st_.view.bodyOf(inst).registers[registerIndex].syncReset;
            scope += "|reset effects|";
            scope += reset.activeHigh ? '1' : '0';
            scope += reset.nonBinaryActive ? (*reset.nonBinaryActive ? '1' : '0') : '-';
            appendResetEffects(path, scope, inst, node, reset.value);
        }
        if (!path.fingerprintVerified)
            path.notes.emplace_back("The register control dependencies could not be fully verified for a fingerprint waiver");
    }

    std::string pathFingerprint(CdcPath& path, const Agg& a, const CrossInfo& ci,
                                std::span<const ClockEdgePair> restoredControlClockPairs) {
        struct Pair {
            ClockEdge source, destination;
            ClockRelation relation;
        };
        std::vector<Pair> pairs;
        if (ci.retainedByEndpoint) {
            // A restored data row is emitted for a single exact edge pair.
            // Restored control rows collect the pairs with matching endpoint evidence.
            if (restoredControlClockPairs.empty())
                pairs.push_back({ci.src, ci.dst, ci.relation});
            else
                for (const auto& [source, destination] : restoredControlClockPairs)
                    pairs.push_back({source, destination, ci.relation});
        }
        else {
            everyCrossingPair(path.dstRegister, path.pin, a, ci, [&](const CrossInfo& pair) {
                // A distinct alternate row owns its unverified edges.
                const bool separate = needsSeparateClockPair(pair);
                if (ci.clockPairOnly ? separate : !separate || sameRegisterScope(ci, pair))
                    pairs.push_back({pair.src, pair.dst, pair.relation});
                return true;
            });
        }
        const auto name = [&](const ClockEdge& edge) -> const std::string& { return st_.clocks.clock(edge.clock).name; };
        const auto key = [&](const Pair& pair) {
            return std::tie(name(pair.source), name(pair.destination), pair.source.edge, pair.destination.edge,
                            pair.relation);
        };
        std::ranges::sort(pairs, {}, key);
        const auto unique = std::ranges::unique(pairs, {}, key);
        std::string scope = std::string(toString(path.pin)) + "|clock pairs|";
        appendFingerprintName(scope, clock::toString(path.relation));
        std::string note;
        const bool aggregated = unique.begin() - pairs.begin() > 1;
        if (aggregated)
            note = "Clock pairs covered by this crossing are ";
        for (auto it = pairs.begin(); it != unique.begin(); ++it) {
            st_.checkpoint();
            const auto& [source, destination, relation] = *it;
            std::string pair;
            appendFingerprintName(pair, name(source));
            appendFingerprintName(pair, name(destination));
            pair += "|" + std::to_string(static_cast<int>(source.edge)) + "|" +
                    std::to_string(static_cast<int>(destination.edge)) + "|";
            pair += clock::toString(relation);
            appendFingerprintName(scope, pair);
            if (aggregated) {
                if (it != pairs.begin())
                    note += ", ";
                note += "'" + name(source) + (source.edge == Edge::Neg ? "' falling to '" : "' rising to '") +
                        name(destination) + (destination.edge == Edge::Neg ? "' falling (" : "' rising (") +
                        std::string(clock::toString(relation)) + ")";
            }
        }
        if (aggregated)
            path.notes.push_back(std::move(note));
        if (ci.retainedByEndpoint)
            scope += ci.unresolvedEndpointException ? "|unresolved endpoint|" : "|confirmed endpoint|";
        if (path.pin == Pin::Data &&
            (st_.sg.nodes()[path.srcNode].width > 1 || st_.sg.nodes()[path.dstRegister].width > 1 ||
             (ci.retainedByEndpoint && ci.clockPairOnly))) {
            scope += "|data dependencies|";
            appendDataDependencies(path, scope, ci.retainedByEndpoint);
        }
        else if (path.pin == Pin::Enable || path.pin == Pin::SyncReset) {
            appendControlDependencies(path, scope);
        }
        return fingerprintOf(path.srcName, path.dstName, scope);
    }

    void addPath(std::size_t g, Pin pin, const Agg& a, const CrossInfo& ci,
                 std::span<const ClockEdgePair> restoredControlClockPairs = {}) {
        CdcPath p = makePath(g, pin, a, ci, false);
        p.endpointGroupWidth = ci.endpointGroupWidth;
        const auto exception = std::ranges::find_if(exceptions_, [&](const Exception& x) {
            return !x.scope.isRestricted() && exceptionCovers(x, g, pin, a, ci, false) &&
                   ((x.fromClocks.empty() && x.toClocks.empty()) || exceptionCoversAllPairs(x, g, pin, a, ci));
        });
        if (exception != exceptions_.end())
            applyPathException(p, exception->why);
        else if (const auto why = scopedException(g, pin, a, ci, false); !why.empty())
            applyPathException(p, why.first, why.second);
        else if (pin == Pin::Data && combinedDataExceptionsCover(g, a, ci)) {
            p.combinedTimingExceptionCoverage = true;
            if (p.relation == ClockRelation::Unknown)
                p.relation = ClockRelation::Asynchronous;
            p.notes.emplace_back("different timing exceptions cover all data-bit dependencies of this crossing");
        }
        p.width = pathWidth(a);
        const auto& destination = st_.sg.nodes()[g];
        if (ci.retainedByEndpoint && pin == Pin::Data && destination.width > 1) {
            std::string bits;
            forEachBitRange(a.dstBits, [&](std::uint32_t first, std::uint32_t last) {
                if (!bits.empty())
                    bits += ", ";
                bits += st_.view.name(bitOffset(destination.first, first));
                if (last != first)
                    bits += " through " + st_.view.name(bitOffset(destination.first, last));
            });
            p.notes.push_back("Endpoint exception destination bits " + bits);
        }
        st_.allDirect.push_back(a.allDirect && !p.throughLogic);
        reconstruct(p);
        p.fingerprint = pathFingerprint(p, a, ci, restoredControlClockPairs);
        st_.result->paths.push_back(std::move(p));
    }

    using ResetGroupKey = std::tuple<std::uint32_t, std::uint32_t, int, std::size_t, clock::ClockId, ClockRelation>;

    void addResetMemberFingerprint(ResetGroup& group, CdcPath& path, std::size_t g, const Agg& a) {
        const auto [inst, registerIndex] = st_.sg.localRegister(g);
        const auto& reg = st_.view.bodyOf(inst).registers[registerIndex];
        const auto& node = st_.sg.nodes()[g];
        const auto inputs = st_.sg.pinBits(g, Pin::AsyncReset);
        std::string scope;
        appendBitName(scope, node.first);
        appendBitName(scope, bitOffset(node.first, node.width - 1));
        for (const auto resetIndex : a.dstBits) {
            st_.checkpoint();
            const auto& reset = reg.asyncResets[resetIndex];
            const auto& input = inputs[resetIndex];
            const auto sink = st_.pinBit(g, Pin::AsyncReset, resetIndex);
            ConeEntry scratch;
            const auto entries = st_.sg.entries(input, scratch);
            const auto entry = std::ranges::find(entries, a.node, &ConeEntry::node);
            const auto source = sink && entry != entries.end() ? dataSourceFingerprint(*sink, *entry, true) : std::nullopt;
            path.fingerprintVerified &= source.has_value();

            scope += "|" + std::to_string(resetIndex) + "|" + std::to_string(reset.value.width()) + "|";
            scope += reset.activeHigh ? '1' : '0';
            scope += reset.effectiveActiveHigh() ? '1' : '0';
            const auto nonBinary = reset.effectiveNonBinaryActive();
            scope += nonBinary ? (*nonBinary ? '1' : '0') : '-';
            scope += input.directInverted ? '1' : '0';
            scope += input.isDirect() ? '1' : '0';
            appendFingerprintName(scope, source.value_or("unverified"));

            appendResetEffects(path, scope, inst, node, reset.value);
        }
        group.memberFingerprints.push_back(fingerprintOf(node.name, "async reset member", scope));
    }

    void finalizeResetFingerprint(const ResetGroupKey& key, ResetGroup& group, CdcPath& path) {
        const auto& [node, capture, captureEdge, chain, launch, relation] = key;
        const auto& captureClock = st_.clocks.clock(clock::ClockId{capture}).name;
        const auto launchClock = launch.valid() ? std::string_view(st_.clocks.clock(launch).name) : std::string_view{};
        unsigned launchEdges = 0;
        for (const auto& edge : st_.domain[node])
            if (edge.clock == launch)
                launchEdges |= 1U << static_cast<unsigned>(edge.edge);

        std::ranges::sort(group.memberFingerprints);
        std::string scope;
        appendFingerprintName(scope, launchClock);
        appendFingerprintName(scope, captureClock);
        scope += "|" + std::to_string(launchEdges) + "|" + std::to_string(captureEdge) + "|" +
                 std::string(clock::toString(path.relation)) + "|";
        for (const auto& member : group.memberFingerprints) {
            st_.checkpoint();
            scope += member;
        }
        path.fingerprint = fingerprintOf(path.srcName, "async reset group", scope);
        if (ambiguousResetCaptureLabels_.contains(path.dstClockName))
            path.notes.push_back("capture clock '" + captureClock + "', " +
                                 (captureEdge == static_cast<int>(Edge::Neg) ? "falling edge" : "rising edge"));
        if (!path.fingerprintVerified)
            path.notes.emplace_back("The asynchronous reset dependencies could not be fully verified for a fingerprint waiver");
    }

    /// Asynchronous reset crossings are grouped per (source, destination
    /// clock, reset synchronizer): one external reset typically resets
    /// thousands of registers of a clock domain.
    void addResetPath(std::size_t g, const Agg& a, const CrossInfo& ci, bool unclockedSource) {
        auto chainIt = st_.resetChainOf.find(g);
        const std::size_t chain = chainIt == st_.resetChainOf.end() ? static_cast<std::size_t>(-1) : chainIt->second;
        const auto key = std::make_tuple(a.node, ci.dst.clock.value, static_cast<int>(ci.dst.edge), chain,
                                         ci.src.clock, ci.relation);
        auto [entry, inserted] = resetGroups_.try_emplace(key, ResetGroup{st_.result->paths.size(), {}, {}, {}});
        auto& group = entry->second;
        const auto coversMember = [&](const Exception& x) {
            return !x.scope.isRestricted() && exceptionCovers(x, g, Pin::AsyncReset, a, ci, unclockedSource);
        };
        const auto scopedCoverage = [&] {
            return scopedException(g, Pin::AsyncReset, a, ci, unclockedSource);
        };
        if (!inserted) {
            std::erase_if(group.covering, [&](const Exception* x) { return !coversMember(*x); });
            if (group.allMembersCovered && group.covering.empty()) {
                const auto scoped = scopedCoverage();
                if (scoped != group.sharedScopedException)
                    group.sharedScopedException = {};
                group.allMembersCovered = !scoped.empty() || std::ranges::any_of(exceptions_, coversMember);
            }
            CdcPath& p = st_.result->paths[group.path];
            if (ci.unresolvedEndpointException && !p.unresolvedEndpointException)
                p.unresolvedEndpointException = *ci.unresolvedEndpointException;
            addResetMemberFingerprint(group, p, g, a);
            ++p.groupSize;
            p.throughLogic = p.throughLogic || (a.flags & ConeEntry::kLogic) != 0;
            st_.allDirect[group.path] = st_.allDirect[group.path] && a.allDirect && (a.flags & ConeEntry::kLogic) == 0;
            p.groupMemberNodes.push_back(SeqGraph::registerNode(g));
            if (p.groupMembers.size() < kMaxGroupMembers)
                p.groupMembers.push_back(st_.sg.nodes()[g].name);
            return;
        }
        for (const auto& x : exceptions_)
            if (coversMember(x))
                group.covering.push_back(&x);
        if (group.covering.empty())
            group.sharedScopedException = scopedCoverage();
        group.allMembersCovered = !group.covering.empty() || !group.sharedScopedException.empty();
        CdcPath p = makePath(g, Pin::AsyncReset, a, ci, unclockedSource);
        p.width = 1;
        p.groupMembers.push_back(p.dstName);
        st_.allDirect.push_back(a.allDirect && !p.throughLogic);
        reconstruct(p);
        addResetMemberFingerprint(group, p, g, a);
        st_.result->paths.push_back(std::move(p));
    }

    // ------------------------------------------------------------------
    // Path reconstruction (source -> destination steps)
    // ------------------------------------------------------------------

    static bool coneHas(const SeqGraph& sg, const BitInput& bi, std::uint32_t node) {
        ConeEntry scratch;
        const auto c = sg.entries(bi, scratch);
        return std::ranges::any_of(c, [&](const ConeEntry& e) { return e.node == node; });
    }

    void reconstruct(CdcPath& p) {
        std::vector<PathStep> rev; // destination -> source
        rev.push_back({p.dstName, "register", p.dstLoc});
        auto start = st_.pinBit(p.dstRegister, p.pin, p.dstBits.front());
        bool crossingSet = false;
        std::optional<BitRef> cur = start;
        for (int guard = 0; cur && guard < 256; ++guard) {
            std::vector<BitRef> hops;
            const auto d = st_.view.driver(*cur, {}, &hops);
            for (const auto& h : hops) {
                const Net& net = st_.view.bodyOf(h.inst).net(h.net);
                if (net.kind == NetKind::Temp)
                    continue;
                const std::string name = st_.view.design().instance(h.inst).hierPath + "." + net.name;
                if (!crossingSet) {
                    p.crossingSignal = name;
                    crossingSet = true;
                }
                if (rev.back().name != name)
                    rev.push_back({name, net.dir != PortDir::None ? "port" : "net", net.loc});
            }
            if (d.kind != DriverKind::Cell)
                break; // reached the source (register, input, ...)
            const Cell& c = st_.view.bodyOf(d.bit.inst).cells[d.index];
            rev.push_back({st_.view.design().instance(d.bit.inst).hierPath + "." +
                               st_.view.bodyOf(d.bit.inst).net(c.output).name,
                           "logic:" + std::string(toString(c.kind)), c.origin});
            cur.reset();
            for (const auto& ci : st_.sg.cellInputs(d.bit.inst, d.index, d.bit.bit)) {
                if (coneHas(st_.sg, st_.sg.inputOf(ci.bit), p.srcNode)) {
                    cur = ci.bit;
                    break;
                }
            }
        }
        const auto& src = st_.sg.nodes()[p.srcNode];
        if (rev.back().name != src.name)
            rev.push_back({src.name, std::string(toString(src.kind)), src.loc});
        if (!crossingSet)
            p.crossingSignal = src.name;
        p.steps.assign(rev.rbegin(), rev.rend());
    }

    // ------------------------------------------------------------------
    // Synchronizer chains
    // ------------------------------------------------------------------

    struct OutputReader {
        std::uint32_t lo;
        std::uint32_t hi;
        std::uint32_t prefixHi;
        BitRef port;
        OutputConnection connection;
    };

    void indexOutputReaders() {
        for (const auto top : st_.view.design().tops) {
            const auto& body = st_.view.bodyOf(top);
            for (const auto& p : body.ports) {
                if (p.dir != PortDir::Out && p.dir != PortDir::InOut)
                    continue;
                for (std::uint32_t bit = 0; bit < body.net(p.net).width; ++bit) {
                    st_.checkpoint();
                    const BitRef port{top, p.net, bit};
                    const auto input = st_.sg.inputOf(st_.view.padInternal(port).value_or(port), body.net(p.net).width);
                    // An inverter after a logic cone also flips directInverted. Only a
                    // single forwarded source establishes a direct or inverted connection.
                    const auto connection = !input.isDirect() ? OutputConnection::Logic
                        : input.directInverted ? OutputConnection::Inverted : OutputConnection::Direct;
                    ConeEntry scratch;
                    bool readsRegister = false;
                    bool readsMultipleBits = false;
                    for (const auto& source : st_.sg.entries(input, scratch)) {
                        if (!st_.isRegister(source.node))
                            continue;
                        readsMultipleBits = readsMultipleBits || readsRegister || source.lo != source.hi;
                        readsRegister = true;
                        outputReaders_[source.node].push_back({source.lo, source.hi, source.hi, port, connection});
                    }
                    if (readsMultipleBits)
                        outputBits_.push_back({port, input});
                }
            }
        }
        for (auto& [reg, reads] : outputReaders_) {
            std::ranges::stable_sort(reads, {}, &OutputReader::lo);
            for (std::size_t i = 1; i < reads.size(); ++i)
                reads[i].prefixHi = std::max(reads[i].hi, reads[i - 1].prefixHi);
        }
    }

    bool outputReadsStage(const BitRef& port, std::size_t reg, std::uint32_t bit) {
        const auto sink = st_.view.padInternal(port).value_or(port);
        return st_.exactSourcesAt(sink)->contains(bitOffset(st_.sg.nodes()[reg].first, bit));
    }

    std::size_t stageReaderCount(const Consumer& consumer, std::size_t reg, std::uint32_t bit) {
        const auto pinCount = static_cast<std::size_t>(consumer.bitEnd) - consumer.bit + 1;
        // The ends of the interval are read. Bits in between may belong to
        // different stages of a packed shift register and never reach this pin.
        if (bit == consumer.lo || bit == consumer.hi || consumer.direct || pinCount > detail::kMaxExactReaderPins)
            return pinCount;
        const auto source = st_.sg.sourceBit(SeqGraph::registerNode(reg), bit);
        std::size_t readers = 0;
        for (std::size_t i = consumer.bit; i <= consumer.bitEnd; ++i) {
            st_.checkpoint();
            const auto input = st_.pinBit(consumer.reg, consumer.pin, static_cast<std::uint32_t>(i));
            const auto* sources = input ? st_.exactSourcesAt(*input, true) : nullptr;
            if (!sources || sources->contains(source))
                ++readers;
        }
        return readers;
    }

    std::optional<BitRef> outputReader(std::size_t reg, std::uint32_t bit, ObservedOutput* evidence = nullptr) {
        const auto readers = outputReaders_.find(SeqGraph::registerNode(reg));
        if (readers == outputReaders_.end())
            return std::nullopt;
        const auto& reads = readers->second;
        auto after = std::ranges::upper_bound(reads, bit, {}, &OutputReader::lo);
        std::optional<BitRef> first;
        std::shared_ptr<std::vector<OutputEndpoint>> additional;
        while (after != reads.begin()) {
            st_.checkpoint();
            const auto& reader = *--after;
            if (reader.prefixHi < bit)
                break;
            if (reader.hi < bit || (reader.lo != reader.hi && !outputReadsStage(reader.port, reg, bit)))
                continue;
            if (!evidence)
                return reader.port;
            if (!first) {
                first = reader.port;
                evidence->connection = reader.connection;
                continue;
            }
            // Keep the diagram and report bounded. Index the remaining exact matches
            // only once per physical register bit, even when many paths reach it.
            constexpr std::size_t maxShown = 8;
            if (evidence->otherOutputs.size() + 1 >= maxShown) {
                if (!additional) {
                    const auto source = bitOffset(st_.sg.nodes()[reg].first, bit);
                    evidence->outputsOmitted = true;
                    if (const auto it = additionalOutputs_.find(source); it != additionalOutputs_.end()) {
                        evidence->additionalOutputs = it->second;
                        break;
                    }
                    additional = std::make_shared<std::vector<OutputEndpoint>>();
                    additionalOutputs_.emplace(source, additional);
                    evidence->additionalOutputs = additional;
                }
            }
            auto& ports = additional ? *additional : evidence->otherOutputs;
            ports.push_back({st_.view.name(reader.port), st_.view.bodyOf(reader.port.inst).net(reader.port.net).loc,
                             reader.connection});
        }
        return first;
    }

    std::uint32_t recordOutputObservation(std::span<const detail::StageRef> prefix) {
        auto& observations = st_.result->outputObservations;
        if (prefix.empty() || observations.size() >= kNoOutputObservation)
            return kNoOutputObservation;
        ObservedOutput observed;
        const auto [lastReg, lastBit] = prefix.back();
        const auto port = outputReader(lastReg, lastBit, &observed);
        if (!port)
            return kNoOutputObservation;
        observed.name = st_.view.name(*port);
        observed.loc = st_.view.bodyOf(port->inst).net(port->net).loc;
        for (const auto& [reg, bit] : prefix) {
            st_.checkpoint();
            observed.stages.push_back({st_.stageName(reg, bit), SeqGraph::registerNode(reg)});
        }
        const auto index = static_cast<std::uint32_t>(observations.size());
        observations.push_back(std::move(observed));
        return index;
    }

    void checkResetOutputReaders() {
        for (const auto& candidate : st_.resetOutputCandidates) {
            st_.checkpoint();
            if (st_.opt.minSyncStages > 1 && outputReader(candidate.reg, candidate.bit))
                st_.resetChains.push_back(detail::describeResetOutputCandidate(st_, candidate));
        }
        st_.resetOutputCandidates.clear();
        st_.result->stats.resetSynchronizers = st_.resetChains.size();
        for (std::size_t index = 0; index < st_.resetChains.size(); ++index) {
            st_.checkpoint();
            auto& chain = st_.resetChains[index];
            for (std::size_t stage = 0; stage < chain.stages.size(); ++stage) {
                const auto [reg, bit] = chain.stages[stage];
                if (outputReader(reg, bit)) {
                    const auto observation = recordOutputObservation(std::span{chain.stages}.first(stage + 1));
                    if (observation != kNoOutputObservation) {
                        for (const auto& member : chain.stages) {
                            const auto [it, inserted] = st_.resetOutputObservations.try_emplace(member.first, observation);
                            if (!inserted && st_.result->outputObservations[it->second].stages.size() > stage + 1)
                                it->second = observation;
                        }
                    }
                    break;
                }
            }
            if (st_.opt.minSyncStages == 1 && chain.stages.size() > 1) {
                const auto [reg, bit] = chain.stages.front();
                if (const auto port = outputReader(reg, bit)) {
                    // Retain evidence for every word in this chain. Another bit may
                    // remain the representative of the grouped reset path.
                    for (const auto& stage : chain.stages)
                        st_.resetFirstStageOutputs.try_emplace(stage.first, *port);
                }
            }
            for (std::size_t stage = 0; stage < chain.stages.size() && stage + 1 < st_.opt.minSyncStages; ++stage) {
                const auto [reg, bit] = chain.stages[stage];
                if (const auto port = outputReader(reg, bit)) {
                    chain.earlyOutput = port;
                    chain.conditions.push_back({std::string(kConditionNoEarlyOutput), false});
                    break;
                }
            }
            if (!chain.earlyOutput)
                continue;
            // A word can contain several reset chains. A newly found output
            // failure outranks a previously selected passing or unverified chain.
            for (const auto& [reg, bit] : chain.stages) {
                const auto previous = st_.resetChainOf.find(reg);
                if (previous == st_.resetChainOf.end() || st_.resetChains[previous->second].ok())
                    st_.resetChainOf[reg] = index;
            }
        }
    }

    void buildChains() {
        // Level-by-level consumer queries: first stages, then the registers they feed directly.
        std::vector<std::uint32_t> level;
        for (const auto& p : st_.result->paths)
            if (p.pin == Pin::Data)
                level.push_back(SeqGraph::registerNode(p.dstRegister));
        std::ranges::sort(level);
        level.erase(std::unique(level.begin(), level.end()), level.end());
        std::unordered_set<std::uint32_t> expanded(level.begin(), level.end());
        for (std::uint32_t depth = 0; depth < kMaxStages && !level.empty(); ++depth) {
            st_.queryConsumers(level);
            std::vector<std::uint32_t> next;
            for (const auto n : level)
                for (const auto& c : st_.consumersOf(n))
                    if (c.pin == Pin::Data && c.direct && expanded.insert(SeqGraph::registerNode(c.reg)).second)
                        next.push_back(SeqGraph::registerNode(c.reg));
            std::ranges::sort(next);
            level = std::move(next);
        }
    }

    Chain chainFrom(std::size_t g, std::uint32_t bit) {
        Chain ch;
        ch.stages.emplace_back(g, bit);
        std::size_t curReg = g;
        std::uint32_t curBit = bit;
        for (std::uint32_t s = 0; s < kMaxStages; ++s) {
            const Consumer* next = nullptr;
            std::size_t others = 0;
            for (const auto& c : st_.consumersOf(curReg)) {
                if (curBit < c.lo || curBit > c.hi)
                    continue;
                // A next stage may also be another bit of the same register
                // (vector shift-register synchronizers: s <= {s[0], d}).
                // A synchronizer stage samples every clock: a register with an
                // enable is a capture register, not a stage.
                const bool chainLink = c.pin == Pin::Data && c.direct && c.directBit == curBit &&
                                       st_.domain[c.reg] == st_.domain[curReg] && !(c.reg == curReg && c.bit == curBit) &&
                                       st_.sg.pinBits(c.reg, Pin::Enable).empty();
                if (chainLink && !next)
                    next = &c;
                else
                    others += stageReaderCount(c, curReg, curBit);
            }
            const auto earlyOutput = s + 1 < st_.opt.minSyncStages ? outputReader(curReg, curBit) : std::nullopt;
            if (others > 0 || earlyOutput) {
                // A stage read by other logic once the minimum number of stages
                // is reached is the synchronizer output: the chain ends there
                // (s1 -> s2 -> s3 with pulse = s2 ^ s3: s3 is an edge-detector delay).
                if (s + 1 >= st_.opt.minSyncStages)
                    break;
                ch.fanoutIssueStages.push_back(s);
                if (earlyOutput && !ch.earlyOutput)
                    ch.earlyOutput = earlyOutput;
                if (s == 0)
                    ch.extraFanoutFirst = others;
            }
            if (!next)
                break;
            if (std::ranges::any_of(ch.stages,
                                    [&](const auto& stg) { return stg.first == next->reg && stg.second == next->bit; }))
                break; // loop through the chain
            if (ch.stages.size() == kMaxStages) {
                st_.dataUncheckedContinuations.try_emplace(ch.stages.front(), next->reg, next->bit);
                break;
            }
            ch.stages.emplace_back(next->reg, next->bit);
            curReg = next->reg;
            curBit = next->bit;
        }
        return ch;
    }

    bool hasAsyncRegAttr(std::size_t g) const {
        const auto [inst, r] = st_.sg.localRegister(g);
        const auto& body = st_.view.bodyOf(inst);
        const Net& n = body.net(body.registers[r].q.chunks().front().net);
        const auto* a = n.findAttr("ASYNC_REG");
        if (!a)
            a = n.findAttr("async_reg");
        if (!a) {
            // on the instance of a primitive flip-flop: (* ASYNC_REG *) FDRE u (...)
            const auto& node = st_.view.design().instance(inst);
            if (node.parent.valid()) {
                const auto& pb = st_.view.bodyOf(node.parent);
                if (node.childIndex < pb.children.size())
                    for (const auto& at : pb.children[node.childIndex].attrs)
                        if (at.name == "ASYNC_REG" || at.name == "async_reg")
                            a = &at;
            }
        }
        if (!a)
            return false;
        // "TRUE" (Verilog string), "true" / TRUE (VHDL string or boolean): anything but false/0/no
        std::string v = a->value;
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
            v = v.substr(1, v.size() - 2);
        for (auto& c : v)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return v != "false" && v != "0" && v != "no";
    }

    // ------------------------------------------------------------------
    // Classification
    // ------------------------------------------------------------------

    void classify() {
        auto& paths = st_.result->paths;
        st_.chains.assign(paths.size(), {});
        std::set<std::size_t> firstStages;

        // Pass 1: flop chains (data pin only). Chains fed directly by the
        // source come first, so that their outputs are known as qualifiers
        // when the chains behind logic are looked at.
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < paths.size(); ++i)
            if (st_.allDirect[i])
                order.push_back(i);
        for (std::size_t i = 0; i < paths.size(); ++i)
            if (!st_.allDirect[i])
                order.push_back(i);
        for (const std::size_t i : order) {
            st_.checkpoint();
            CdcPath& p = paths[i];
            if (p.pin != Pin::Data)
                continue;
            auto& chains = st_.chains[i];
            std::uint32_t minStages = kMaxStages;
            for (const auto b : p.dstBits) {
                chains.push_back(chainFrom(p.dstRegister, b));
                minStages = std::min<std::uint32_t>(minStages, static_cast<std::uint32_t>(chains.back().stages.size()));
            }
            const bool allowedSingleStage = minStages == 1 && st_.opt.minSyncStages == 1 &&
                                            p.width == 1 && st_.allDirect[i];
            if (minStages < 2 && !allowedSingleStage)
                continue;
            // A destination with an enable captures under a qualifier (pass 2).
            if (!st_.sg.pinBits(p.dstRegister, Pin::Enable).empty())
                continue;
            // Source data decoded under a synchronized qualifier before the
            // first register is qualified data (pass 2), not a chain behind logic.
            if (!st_.allDirect[i] && findQualifier(p))
                continue;
            const bool firstStageFanout = std::ranges::any_of(chains, [](const Chain& c) {
                return !c.fanoutIssueStages.empty() && c.fanoutIssueStages.front() == 0;
            });
            bool middleFanout = false;
            for (const auto& c : chains)
                for (const auto s : c.fanoutIssueStages)
                    if (s > 0 && s + 1 < c.stages.size())
                        middleFanout = true;
            p.syncStages = minStages;
            if (allowedSingleStage)
                p.syncType = SyncType::SingleFlop;
            else
                p.syncType = minStages == 2 ? SyncType::TwoFlop : minStages == 3 ? SyncType::ThreeFlop : SyncType::MultiFlop;
            if (st_.opt.minSyncStages == 1 && minStages > 1) {
                for (const auto bit : p.dstBits) {
                    if (const auto port = outputReader(p.dstRegister, bit)) {
                        p.singleStageReviewRequired = true;
                        p.notes.push_back("top-level output '" + st_.view.name(*port) +
                                          "' observes only the first synchronizer stage (1 sample), while the "
                                          "recognized chain is longer than one stage");
                        break;
                    }
                }
            }
            const bool gated = !st_.allDirect[i] && singleAsyncInput(p);
            p.conditions.push_back({std::string(kConditionNoGlitchLogic), st_.allDirect[i] || gated});
            if (gated)
                p.notes.push_back("the first stage is gated by destination-clock logic (enable/clear); each of its bits "
                                  "has a single asynchronous input, so the logic cannot glitch");
            if (!allowedSingleStage) {
                p.conditions.push_back({std::string(kConditionNoFirstStageFanout), !firstStageFanout});
                p.conditions.push_back({std::string(kConditionNoIntermediateStageFanout), !middleFanout});
            }
            p.conditions.push_back({"all stages are clocked by the same clock and edge", true});
            const auto& c0 = chains.front();
            for (const auto& [reg, bit] : c0.stages)
                p.syncRegisters.push_back(st_.stageName(reg, bit));
            if (p.dstBits.size() > 1)
                p.notes.push_back("each of the " + std::to_string(p.dstBits.size()) +
                                  " bits has its own synchronizer chain (shown for the first bit)");
            const bool attrs = std::ranges::all_of(c0.stages, [&](const auto& stg) { return hasAsyncRegAttr(stg.first); });
            p.notes.push_back(attrs ? "all stages carry the ASYNC_REG attribute"
                                    : "not all stages carry an ASYNC_REG attribute (recommended for FPGA place & route)");
            if (c0.extraFanoutFirst > 0)
                p.notes.push_back("the first stage also drives " + std::to_string(c0.extraFanoutFirst) +
                                  " other register input(s): those readers see a possibly metastable value");
            const auto tapped = std::ranges::find_if(chains, [](const Chain& c) { return c.earlyOutput.has_value(); });
            const bool hasEarlyOutput = tapped != chains.end();
            if (hasEarlyOutput) {
                p.conditions.push_back({std::string(kConditionNoEarlyOutput), false});
                p.notes.push_back("top-level output '" + st_.view.name(*tapped->earlyOutput) +
                                  "' observes a stage before the required synchronizer depth");
            }
            const bool ok = std::ranges::all_of(p.conditions, [](const Condition& c) { return c.satisfied; });
            bool limited = false;
            for (const auto& chain : chains) {
                const auto continuation = st_.dataUncheckedContinuations.find(chain.stages.front());
                if (continuation == st_.dataUncheckedContinuations.end())
                    continue;
                const auto [lastReg, lastBit] = chain.stages.back();
                const auto [nextReg, nextBit] = continuation->second;
                const auto last = st_.stageName(lastReg, lastBit);
                const auto next = st_.stageName(nextReg, nextBit);
                p.unverified.push_back("data chain recognition reached its " + std::to_string(kMaxStages) +
                    "-stage limit after '" + last + "'; continuation '" + next + "' was not checked");
                st_.result->dataRecognitionLimits.emplace(p.id, ChainRecognitionLimit{
                    static_cast<std::uint32_t>(chain.stages.size()), last, next,
                    st_.sg.nodes()[lastReg].loc, st_.sg.nodes()[nextReg].loc});
                limited = true;
                break; // one explicit bounded example; the whole path remains unverified
            }
            const bool checkCoherence = p.width > 1 && (ok || hasEarlyOutput);
            if (!ok)
                p.syncStatus = SyncStatus::StructureRecognized;
            else
                p.syncStatus = (checkCoherence || limited) ? SyncStatus::ProtocolUnverified : SyncStatus::NecessaryConditionsVerified;
            // Output depth and bit-wise data coherence have independent waiver evidence.
            if (checkCoherence) {
                p.unverified.push_back(
                    "the bits are synchronized independently: the source value must change by at most one bit at a "
                    "time (e.g. Gray code), otherwise the destination can capture an inconsistent value (CDC-008)");
            }
            firstStages.insert(p.dstRegister);
            // A synchronizer whose source flop has a constant data input only
            // carries a reset release (reset bridge): it qualifies no data.
            if (st_.isConstantDataFlop(p.srcNode)) {
                p.notes.push_back("the source flop has a constant data input: this synchronizer carries a reset "
                                  "release (reset bridge)");
                continue;
            }
            const std::size_t minDepth = st_.opt.minSyncStages;
            const auto indexEligibleStages = [&](const Chain& chain, std::size_t preceding) {
                for (std::size_t s = 0; s < chain.stages.size(); ++s) {
                    const auto& regBit = chain.stages[s];
                    if (s + preceding + 1 >= minDepth)
                        st_.syncOutputs.try_emplace(regBit, p.srcClock, st_.sg.nodes()[regBit.first].name, i, regBit);
                }
            };
            for (const auto& c : chains) {
                indexEligibleStages(c, 0);
                // The chain follows one second stage of a first stage read by several registers.
                // Another reader that starts a chain as long as the rest of this one is a parallel
                // copy of it (BrianHG DDR3: the video sync generator's output runs into the delay
                // pipes of two line buffers): its stages are synchronized as well.
                if (c.extraFanoutFirst > 0 && c.stages.size() >= 2) {
                    const auto [reg0, bit0] = c.stages.front();
                    const std::size_t need = std::max<std::size_t>(2, c.stages.size() - 1);
                    for (const auto& u : st_.consumersOf(reg0)) {
                        if (bit0 < u.lo || bit0 > u.hi || u.pin != Pin::Data || !u.direct || u.directBit != bit0 ||
                            st_.domain[u.reg] != st_.domain[reg0] || (u.reg == reg0 && u.bit == bit0) ||
                            !st_.sg.pinBits(u.reg, Pin::Enable).empty() ||
                            (u.reg == c.stages[1].first && u.bit == c.stages[1].second))
                            continue;
                        const auto alt = chainFrom(u.reg, u.bit);
                        if (alt.stages.size() < need)
                            continue;
                        indexEligibleStages(alt, 1);
                    }
                }
            }
        }
        st_.result->stats.synchronizers = firstStages.size();

        // Pass 2: qualified data, single flops, unsynchronized.
        for (std::size_t i = 0; i < paths.size(); ++i) {
            CdcPath& p = paths[i];
            if (p.syncType != SyncType::None || p.pin == Pin::AsyncReset)
                continue;
            if (p.pin == Pin::Data || p.pin == Pin::Enable) {
                // data, or an enable computed from source data, under a synchronized qualifier
                if (auto q = findQualifier(p)) {
                    p.syncType = SyncType::QualifiedData;
                    p.syncStatus = SyncStatus::ProtocolUnverified;
                    p.syncRegisters.push_back(q->name);
                    p.conditions.push_back(
                        {"the destination is enabled or selected by '" + q->name +
                             "', a synchronized signal from the source clock '" +
                             st_.clocks.clock(q->srcClock.clock).name + "'",
                         true});
                    p.unverified.push_back("the source data must be stable whenever the qualifier lets the "
                                           "destination capture it (handshake/protocol timing not checked)");
                    st_.qualifierPath.emplace(i, q->path);
                    recordQualifierControl(p, *q);
                    continue;
                }
                const bool direct = st_.allDirect[i];
                const std::uint32_t chainLen =
                    st_.chains[i].empty() ? 0 : static_cast<std::uint32_t>(st_.chains[i].front().stages.size());
                if (direct && chainLen == 1) {
                    p.syncType = SyncType::SingleFlop;
                    p.syncStages = 1;
                    p.syncStatus = SyncStatus::StructureRecognized;
                    p.syncRegisters.push_back(p.dstName);
                    p.conditions.push_back({std::string(kConditionNoGlitchLogic), true});
                    if (st_.opt.minSyncStages > 1)
                        p.conditions.push_back({"a second synchronizer stage follows the first", false});
                    else if (p.width == 1)
                        p.conditions.push_back({"the only synchronizer stage samples every capture edge", false});
                    continue;
                }
            }
            p.syncStatus = SyncStatus::NotSynchronized;
        }
    }

    void recordQualifierControl(const CdcPath& path, const SyncOut& qualifier) {
        QualifierControl trace;
        trace.synchronizerPath = qualifier.path;
        const auto root = st_.syncOutputs.find(qualifier.tap);
        if (root == st_.syncOutputs.end())
            return;
        const auto describeRegister = [&](detail::StageRef stage) {
            const auto& clocks = st_.domain[stage.first];
            QualifierRegister reg{static_cast<std::uint32_t>(stage.first), stage.second,
                                  st_.stageName(stage.first, stage.second), {}, "unknown"};
            for (const auto& clock : clocks) {
                const auto& name = st_.clocks.clock(clock.clock).name;
                if (!reg.clock.empty())
                    reg.clock += " | ";
                reg.clock += name;
            }
            if (!clocks.empty())
                reg.samplingEdge = std::ranges::all_of(clocks, [&](const auto& clock) {
                    return clock.edge == clocks.front().edge;
                }) ? (clocks.front().edge == Edge::Neg ? "falling" : "rising") : "multiple";
            return reg;
        };
        trace.root = describeRegister(root->first);
        constexpr std::size_t maxWork = 512;
        constexpr std::size_t maxDependencies = 128;
        std::size_t work = 0;
        std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, bool> memo;
        std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, Pin>> links;
        const auto consume = [&] {
            st_.checkpoint();
            if (++work <= maxWork)
                return true;
            trace.complete = false;
            return false;
        };
        std::function<bool(detail::StageRef, std::uint32_t)> visit;
        const auto inspect = [&](detail::StageRef target, Pin pin, std::uint32_t depth) {
            if (!consume())
                return false;
            const auto input = st_.pinBit(target.first, pin, pin == Pin::Data ? target.second : 0);
            if (!input)
                return false;
            const auto bits = st_.sg.inputOf(*input);
            std::vector<detail::StageRef> sources;
            if (bits.isDirect()) {
                if (st_.isRegister(bits.directNode))
                    sources.emplace_back(bits.directNode, bits.directBit);
            }
            else {
                const auto* exact = st_.exactSourcesAt(*input, true);
                if (!exact || exact->size() > maxWork) {
                    trace.complete = false;
                    return false;
                }
                for (const auto& bit : *exact) {
                    const auto driver = st_.view.driver(bit);
                    if (driver.kind == DriverKind::Register) {
                        const auto node = SeqGraph::registerNode(st_.sg.globalRegisterOf(driver.bit.inst, driver.index));
                        sources.emplace_back(node, driver.bit.bit - st_.sg.sourceBit(node, 0).bit);
                    }
                }
                std::ranges::sort(sources);
                sources.erase(std::unique(sources.begin(), sources.end()), sources.end());
            }
            bool found = false;
            for (const auto source : sources) {
                if (source == target || source.first == path.dstRegister || !visit(source, depth))
                    continue;
                found = true;
                const auto key = std::tuple{source.first, source.second, target.first, target.second, pin};
                if (links.contains(key))
                    continue;
                if (trace.dependencies.size() == maxDependencies) {
                    trace.complete = false;
                    continue;
                }
                links.insert(key);
                trace.dependencies.push_back({describeRegister(source), describeRegister(target), pin,
                                              bits.isDirect(), bits.isDirect() && bits.directInverted});
            }
            return found;
        };
        visit = [&](detail::StageRef stage, std::uint32_t depth) {
            if (!consume())
                return false;
            if (const auto tap = st_.syncOutputs.find(stage);
                tap != st_.syncOutputs.end() && tap->second.path == qualifier.path &&
                std::ranges::all_of(st_.domain[stage.first], [&](const auto& clock) {return st_.related(clock, path.dstClock);})) {
                if (std::ranges::none_of(trace.roots, [&](const auto& prior) {
                        return prior.node == stage.first && prior.bit == stage.second;
                    }))
                    trace.roots.push_back(describeRegister(stage));
                return true;
            }
            if (depth >= st_.opt.maxQualifierDepth || st_.domain[stage.first] != st_.domain[path.dstRegister])
                return false;
            const auto key = std::tuple{stage.first, stage.second, depth};
            if (const auto prior = memo.find(key); prior != memo.end())
                return prior->second;
            // Keep both inputs: a control register can hold its previous value.
            const bool data = inspect(stage, Pin::Data, depth + 1);
            const bool enable = inspect(stage, Pin::Enable, depth + 1);
            const bool reaches = data || enable;
            memo.emplace(key, reaches);
            return reaches;
        };
        const detail::StageRef destination{static_cast<std::uint32_t>(path.dstRegister), 0};
        inspect(destination, Pin::Enable, 0);
        inspect(destination, Pin::SyncReset, 0);
        const auto bits = path.pin == Pin::Data ? path.dstBits : [&] {
            std::vector<std::uint32_t> all;
            const auto width = st_.sg.pinBits(path.dstRegister, Pin::Data).size();
            for (std::size_t i = 0; i < std::min(width, maxWork); ++i)
                all.push_back(static_cast<std::uint32_t>(i));
            if (width > maxWork)
                trace.complete = false;
            return all;
        }();
        for (const auto bit : bits) {
            if (work >= maxWork) {
                trace.complete = false;
                break;
            }
            inspect({destination.first, bit}, Pin::Data, 0);
        }
        if (trace.dependencies.empty())
            trace.complete = false;
        if (!trace.roots.empty()) {
            std::ranges::sort(trace.roots, {}, [](const auto& stage) {return std::pair{stage.node, stage.bit};});
            trace.root = trace.roots.front();
        }
        st_.result->qualifierControls.emplace(path.id, std::move(trace));
    }

    void checkSynchronizerDepth() {
        if (st_.opt.minSyncStages <= 2)
            return;
        for (auto& p : st_.result->paths) {
            st_.checkpoint();
            if (p.pin != Pin::Data || p.syncStages < 2 || p.syncStages >= st_.opt.minSyncStages)
                continue;
            // Protocol recognition can succeed on a chain that is too short.
            // Preserve the protocol facts and record depth as a distinct check.
            p.conditions.push_back({"at least " + std::to_string(st_.opt.minSyncStages) + " synchronizer stages", false});
            p.syncStatus = SyncStatus::StructureRecognized;
        }
    }

    /// Every destination bit of the path has exactly one asynchronous source
    /// bit (a bit of a clock unrelated to the destination clock, or of a
    /// source without clock); its other inputs are destination-clock signals
    /// or constants. Such logic (an enable or clear gate) cannot glitch.
    bool singleAsyncInput(const CdcPath& p) const {
        const auto bits = st_.sg.pinBits(p.dstRegister, p.pin);
        ConeEntry scratch;
        for (const auto b : p.dstBits) {
            if (b >= bits.size())
                return false;
            std::uint64_t async = 0;
            for (const auto& e : st_.sg.entries(bits[b], scratch)) {
                const auto& dom = st_.domain[e.node];
                const bool sync = !dom.empty() && std::ranges::any_of(dom, [&](const ClockEdge& ce) {
                    const auto relation = st_.clocks.relation(ce.clock, p.dstClock.clock);
                    return relation == ClockRelation::Same || relation == ClockRelation::Synchronous;
                });
                if (!sync)
                    async += std::uint64_t{e.hi} - e.lo + 1;
            }
            if (async != 1)
                return false;
        }
        return true;
    }

    std::optional<SyncOut> synchronizedControl(std::uint32_t node, std::uint32_t lo, std::uint32_t hi,
                                               const ClockEdge& sourceClock, const ClockEdge& captureClock,
                                               std::optional<BitRef> input = {},
                                               const detail::BitSet* selectSources = nullptr) {
        const auto end = st_.syncOutputs.end();
        const auto first = st_.syncOutputs.lower_bound({node, lo});
        if (first == end || first->first.first != node || first->first.second > hi)
            return std::nullopt;
        // Synchronizing the right source into another asynchronous clock is
        // not a qualifier for this receiver. Every possible clock of the tap
        // must have a known, bidirectional synchronous relation to capture.
        if (st_.domain[node].empty() || !std::ranges::all_of(st_.domain[node], [&](const ClockEdge& clock) {
                return st_.related(clock, captureClock);
            }))
            return std::nullopt;
        const auto matches = [&](const auto& tap, std::uint32_t bit) {
            return tap != end && tap->first == detail::StageRef{node, bit} &&
                   tap->second.path == first->second.path && st_.related(tap->second.srcClock, sourceClock);
        };
        auto tap = first;
        for (auto bit = lo; ; ++bit, ++tap) {
            if (!matches(tap, bit))
                break;
            if (bit == hi)
                return first->second;
        }
        // A cone stores the interval between its first and last source bits.
        // In a packed shift register the actual control may use only late bits.
        if (lo == hi)
            return std::nullopt;
        const auto* sources = selectSources;
        if (!sources && input)
            sources = st_.exactSourcesAt(*input, true);
        if (!sources)
            return std::nullopt;
        const auto base = st_.sg.sourceBit(node, 0);
        auto actual = end;
        for (const auto& bit : *sources) {
            if (bit.inst != base.inst || bit.net != base.net || bit.bit < base.bit)
                continue;
            const auto offset = bit.bit - base.bit;
            if (offset < lo || offset > hi)
                continue;
            const auto selected = st_.syncOutputs.find({node, offset});
            if (!matches(selected, offset))
                return std::nullopt;
            if (actual == end || offset < actual->first.second)
                actual = selected;
        }
        return actual != end ? std::optional{actual->second} : std::nullopt;
    }

    bool isSynchronizedComparisonOperand(InstanceId inst, const SigSpec& operand, std::size_t path) {
        if (operand.width() < 2)
            return false;
        const auto sourceNode = st_.result->paths[path].srcNode;
        detail::BitSet launchBits;
        std::set<detail::StageRef> visited;
        for (std::uint32_t bit = 0; bit < operand.width(); ++bit) {
            st_.checkpoint();
            if (const auto value = st_.sg.constantBit(inst, operand, bit); value && graph::isBinary(*value))
                continue;
            const auto input = st_.view.bitOf(inst, operand, bit);
            const auto* sources = input ? st_.exactSourcesAt(*input, true) : nullptr;
            if (!sources || sources->empty())
                return false;
            ConeEntry scratch;
            if (std::ranges::any_of(st_.sg.entries(st_.sg.inputOf(*input), scratch),
                                    [&](const ConeEntry& entry) { return !st_.isRegister(entry.node); }))
                return false;
            for (const auto& source : *sources) {
                const auto read = st_.sg.inputOf(source);
                const detail::StageRef stage{read.directNode, read.directBit};
                const auto tap = st_.syncOutputs.find(stage);
                if (!read.isDirect() || tap == st_.syncOutputs.end() || tap->second.path != path)
                    return false;
                if (!visited.insert(stage).second)
                    continue;
                const auto chain = std::ranges::find_if(st_.chains[path], [&](const Chain& candidate) {
                    return std::ranges::find(candidate.stages, stage) != candidate.stages.end();
                });
                if (chain == st_.chains[path].end())
                    return false;
                const auto [reg, lane] = chain->stages.front();
                const auto seed = st_.pinBit(reg, Pin::Data, lane);
                const auto* launch = seed ? st_.exactSourcesAt(*seed, true) : nullptr;
                if (!launch)
                    return false;
                std::optional<BitRef> sourceBit;
                for (const auto& value : *launch) {
                    if (st_.sg.inputOf(value).directNode != sourceNode)
                        continue;
                    if (sourceBit)
                        return false;
                    sourceBit = value;
                }
                if (!sourceBit)
                    return false;
                launchBits.insert(*sourceBit);
            }
        }
        // A widened or replicated request is still a single-bit control.
        return launchBits.size() > 1;
    }

    bool requiresQualifierComparison(const BitRef& control, bool active, std::size_t path, int depth = 0) {
        if (depth > 16)
            return false;
        st_.checkpoint();
        const auto driver = st_.view.driver(control);
        if (driver.kind != DriverKind::Cell)
            return false;
        const auto& cell = st_.view.bodyOf(driver.bit.inst).cells[driver.index];
        if (cell.inputs.empty())
            return false;
        const auto input = [&](std::size_t index) -> std::optional<BitRef> {
            return cell.inputs[index].width() == 1
                ? st_.view.bitOf(driver.bit.inst, cell.inputs[index], 0) : std::nullopt;
        };
        const auto left = input(0);
        const auto kind = graph::scalarGateKind(cell);
        if (kind == CellKind::Not || kind == CellKind::LogicNot)
            return left && requiresQualifierComparison(*left, !active, path, depth + 1);
        if (kind == CellKind::Mux && cell.inputs.size() == 3) {
            const auto select = input(2);
            for (std::size_t arm = 0; arm < 2; ++arm) {
                const auto value = st_.sg.constantBit(driver.bit.inst, cell.inputs[arm], driver.bit.bit);
                if (!value || !graph::isBinary(*value) || (*value == Logic::L1) == active)
                    continue;
                // A constant arm that cannot give the requested level
                // makes the opposite arm and its select value necessary.
                const auto data = st_.view.bitOf(driver.bit.inst, cell.inputs[1 - arm], driver.bit.bit);
                return (select && requiresQualifierComparison(*select, arm == 0, path, depth + 1)) ||
                       (data && requiresQualifierComparison(*data, active, path, depth + 1));
            }
            return false;
        }
        if (cell.inputs.size() != 2)
            return false;
        const auto right = input(1);
        if (((kind == CellKind::And || kind == CellKind::LogicAnd) && active) ||
            ((kind == CellKind::Or || kind == CellKind::LogicOr) && !active))
            return (left && requiresQualifierComparison(*left, active, path, depth + 1)) ||
                   (right && requiresQualifierComparison(*right, active, path, depth + 1));
        const bool relational = kind == CellKind::Eq || kind == CellKind::Ne || kind == CellKind::Lt ||
                                kind == CellKind::Le || kind == CellKind::Gt || kind == CellKind::Ge;
        if (relational && !st_.sg.isMaskedGate(control) &&
            st_.result->paths[path].srcBitLo != st_.result->paths[path].srcBitHi &&
            std::ranges::any_of(cell.inputs, [&](const SigSpec& operand) {
                return isSynchronizedComparisonOperand(driver.bit.inst, operand, path);
            }))
            return true;
        if ((kind == CellKind::Eq || kind == CellKind::Ne) && cell.inputs[0].width() == 1 && cell.inputs[1].width() == 1) {
            const auto equal = (kind == CellKind::Eq) == active;
            for (std::size_t side = 0; side < 2; ++side) {
                const auto level = st_.sg.constantBit(driver.bit.inst, cell.inputs[side], 0);
                const auto signal = input(1 - side);
                if (level && graph::isBinary(*level) && signal)
                    return requiresQualifierComparison(*signal, (*level == Logic::L1) == equal, path, depth + 1);
            }
        }
        const bool comparesDifferent = kind == CellKind::Xor || kind == CellKind::Ne;
        if ((!comparesDifferent && kind != CellKind::Xnor && kind != CellKind::Eq) || !left || !right)
            return false;
        const auto a = st_.sg.inputOf(*left);
        const auto b = st_.sg.inputOf(*right);
        const detail::StageRef first{a.directNode, a.directBit};
        const detail::StageRef second{b.directNode, b.directBit};
        if (!a.isDirect() || !b.isDirect() || first == second ||
            active != (comparesDifferent ^ a.directInverted ^ b.directInverted))
            return false;
        // A detected transition compares two distinct qualified samples of
        // one request, unlike a comparison against independent local data.
        const auto delayedSample = [&](detail::StageRef tap, detail::StageRef sample) {
            const auto output = st_.syncOutputs.find(tap);
            if (output == st_.syncOutputs.end() || output->second.path != path)
                return false;
            for (std::uint32_t level = 0; level < st_.opt.maxQualifierDepth; ++level) {
                const auto [reg, bit] = sample;
                if (!st_.isRegister(SeqGraph::registerNode(reg)) || !st_.sg.pinBits(reg, Pin::Enable).empty())
                    return false;
                const auto input = st_.sg.pinBits(reg, Pin::Data)[bit];
                if (!input.isDirect() || input.directInverted || !st_.isRegister(input.directNode) ||
                    st_.domain[input.directNode] != st_.domain[reg])
                    return false;
                const auto [delayInst, delayLocal] = st_.sg.localRegister(reg);
                const auto [srcInst, srcLocal] = st_.sg.localRegister(input.directNode);
                const auto& delay = st_.view.bodyOf(delayInst).registers[delayLocal];
                const auto& source = st_.view.bodyOf(srcInst).registers[srcLocal];
                const auto sameReset = [&](const ResetSpec& x, const ResetSpec& y) {
                    const auto a = st_.view.bitOf(delayInst, x.effectiveSignal(), 0);
                    const auto b = st_.view.bitOf(srcInst, y.effectiveSignal(), 0);
                    const auto value = st_.sg.constantBit(delayInst, x.value, bit);
                    return a && b && x.effectiveActiveHigh() == y.effectiveActiveHigh() &&
                           x.effectiveNonBinaryActive() == y.effectiveNonBinaryActive() &&
                           st_.view.driver(*a).bit == st_.view.driver(*b).bit && value && graph::isBinary(*value) &&
                           value == st_.sg.constantBit(srcInst, y.value, input.directBit);
                };
                if (!std::ranges::equal(delay.asyncResets, source.asyncResets, sameReset) ||
                    delay.syncReset.has_value() != source.syncReset.has_value() ||
                    (delay.syncReset && !sameReset(*delay.syncReset, *source.syncReset)))
                    return false;
                sample = {input.directNode, input.directBit};
                if (sample == tap)
                    return true;
            }
            return false;
        };
        return delayedSample(first, second) || delayedSample(second, first);
    }

    bool requiresQualifier(const BitRef& control, bool active, const SyncOut& qualifier, std::size_t destination) {
        if (requiresQualifierComparison(control, active, qualifier.path))
            return true;
        std::vector<std::pair<SeqGraph::Fact, std::uint32_t>> work;
        std::set<SeqGraph::Fact> seen;
        const auto enqueue = [&](const std::vector<SeqGraph::Fact>& values, std::uint32_t depth) {
            for (const auto& fact : values)
                if (seen.insert(fact).second)
                    work.emplace_back(fact, depth);
        };
        enqueue(st_.sg.implied(control, active), 0);
        for (std::size_t i = 0; i < work.size(); ++i) {
            st_.checkpoint();
            const auto [fact, depth] = work[i];
            if (const auto tap = st_.syncOutputs.find({fact.node, fact.bit});
                tap != st_.syncOutputs.end() && tap->second.path == qualifier.path)
                return true;
            if (depth >= st_.opt.maxQualifierDepth || st_.domain[fact.node] != st_.domain[destination])
                continue;
            const auto [inst, local] = st_.sg.localRegister(fact.node);
            const auto& reg = st_.view.bodyOf(inst).registers[local];
            const auto canLoad = [&](const ResetSpec& reset) {
                const auto value = st_.sg.constantBit(inst, reset.value, fact.bit);
                return !value || !graph::isBinary(*value) || (*value == Logic::L1) == fact.value;
            };
            if (std::ranges::any_of(reg.asyncResets, canLoad) || (reg.syncReset && canLoad(*reg.syncReset)))
                continue;
            if (const auto data = st_.pinBit(fact.node, Pin::Data, fact.bit)) {
                if (requiresQualifierComparison(*data, fact.value, qualifier.path))
                    return true;
                enqueue(st_.sg.implied(*data, fact.value), depth + 1);
            }
            if (const auto enable = st_.pinBit(fact.node, Pin::Enable, 0)) {
                if (requiresQualifierComparison(*enable, true, qualifier.path))
                    return true;
                enqueue(st_.sg.implied(*enable, true), depth + 1);
            }
        }
        return false;
    }

    /// Every destination data bit is an AND whose one input is the output of
    /// a synchronizer from the source clock (q <= req_sync & f(src); a mux
    /// "req_sync ? f(src) : 0" folds to this form).
    std::optional<SyncOut> andQualifier(const CdcPath& p) {
        if (p.pin != Pin::Data)
            return std::nullopt;
        // q <= req_sync ? f(src) : 0 is lowered as a synchronous clear by
        // !req_sync: the register passes source data only while the
        // synchronized qualifier is high
        {
            ConeEntry scratch;
            const auto srst = st_.sg.pinBits(p.dstRegister, Pin::SyncReset);
            if (srst.size() == 1) {
                const auto es = st_.sg.entries(srst.front(), scratch);
                const auto input = st_.pinBit(p.dstRegister, Pin::SyncReset, 0);
                if (es.size() == 1 && input) {
                    const auto [inst, local] = st_.sg.localRegister(p.dstRegister);
                    const auto& reset = *st_.view.bodyOf(inst).registers[local].syncReset;
                    if (auto q = synchronizedControl(es.front().node, es.front().lo, es.front().hi, p.srcClock, p.dstClock, input);
                        q && requiresQualifier(*input, !reset.activeHigh, *q, p.dstRegister))
                        return q;
                }
            }
        }
        const auto& view = st_.sg.view();
        const auto inst = st_.sg.localRegister(p.dstRegister).first;
        const auto& data = st_.sg.dataSignal(p.dstRegister);
        std::optional<SyncOut> found;
        for (const auto b : p.dstBits) {
            const auto bit = view.bitOf(inst, data, b);
            if (!bit)
                return std::nullopt;
            // the bit is an AND tree (through inverters) with a synchronizer output as one leaf
            std::function<std::optional<SyncOut>(const graph::BitRef&, int)> gate =
                [&](const graph::BitRef& at, int depth) -> std::optional<SyncOut> {
                const graph::Driver d = view.driver(at);
                if (d.kind == graph::DriverKind::Register) {
                    const auto node = SeqGraph::registerNode(st_.sg.globalRegisterOf(d.bit.inst, d.index));
                    const auto bit = d.bit.bit - st_.sg.sourceBit(node, 0).bit;
                    return synchronizedControl(node, bit, bit, p.srcClock, p.dstClock);
                }
                if (d.kind != graph::DriverKind::Cell || depth > 8)
                    return std::nullopt;
                const auto k = view.bodyOf(d.bit.inst).cells.at(d.index).kind;
                const bool andLike = k == ir::CellKind::And || k == ir::CellKind::LogicAnd;
                const bool inverter = k == ir::CellKind::Not || k == ir::CellKind::LogicNot;
                if (!andLike && !inverter)
                    return std::nullopt;
                for (const auto& in : st_.sg.cellInputs(d.bit.inst, d.index, d.bit.bit))
                    if (auto q = gate(in.bit, depth + 1))
                        return q;
                return std::nullopt;
            };
            std::optional<SyncOut> here;
            {
                const graph::Driver root = view.driver(*bit);
                if (root.kind == graph::DriverKind::Cell) // the qualifier alone is no gate
                    here = gate(*bit, 0);
            }
            if (!here || (found && found->path != here->path))
                return std::nullopt;
            found = here;
        }
        return found;
    }

    template<class Qualifies>
    bool payloadCovered(const BitRef& root, std::uint32_t source, const Qualifies& qualifies) {
        // Visit paths along which the source can still reach this bit without
        // a qualifying choice. A branch stops at a select that can exclude it.
        const auto usesSource = [&](const BitRef& bit) {
            return coneHas(st_.sg, st_.sg.inputOf(bit), source);
        };
        std::vector<BitRef> pending{root};
        detail::BitSet seen;
        constexpr std::size_t maxInputs = 8192;
        std::size_t remaining = maxInputs;
        bool guarded = false;
        while (!pending.empty()) {
            st_.checkpoint();
            const auto driver = st_.view.driver(pending.back());
            pending.pop_back();
            if (!seen.insert(driver.bit).second || !usesSource(driver.bit))
                continue;
            if (driver.kind != DriverKind::Cell)
                return false;
            const auto& cell = st_.view.bodyOf(driver.bit.inst).cells[driver.index];
            const bool fixedRead = st_.sg.hasFixedReadIndex(driver.bit.inst, driver.index);
            const bool fixedWrite = st_.sg.hasFixedWriteIndex(driver.bit.inst, driver.index);
            const bool dynamic = !fixedRead && !fixedWrite &&
                                 (cell.kind == CellKind::DynSelect || cell.kind == CellKind::DynInsert);
            if (dynamic && cell.inputs.size() >= 2 && cell.inputs[1].width() <= remaining) {
                // An indexed read can choose between elements of the same
                // source memory. For a write, the index gates new data, while
                // any source dependency in the base word is still live.
                const auto base = st_.view.bitOf(driver.bit.inst, cell.inputs[0], driver.bit.bit);
                bool canExclude = cell.kind == CellKind::DynSelect || !base || !usesSource(*base);
                bool selected = false;
                const auto selector = st_.sg.indexedSelector(driver.bit.inst, driver.index);
                const auto selectorWidth = cell.inputs[1].width();
                remaining -= selectorWidth;
                for (std::uint32_t i = 0; canExclude && i < selectorWidth; ++i) {
                    if (selector.fixes(i))
                        continue;
                    if (auto bit = st_.view.bitOf(driver.bit.inst, cell.inputs[1], i)) {
                        canExclude = !usesSource(*bit);
                        selected = selected || qualifies(*bit, std::nullopt);
                    }
                }
                if (canExclude && selected) {
                    guarded = true;
                    continue;
                }
            }
            // Bound expansion before enumerating the elements of a wide
            // indexed operation or the operands of a full-width operator.
            std::size_t cost = cell.inputs.size();
            if (fixedRead || fixedWrite)
                cost = 1;
            else if (cell.kind == CellKind::DynSelect) {
                const auto data = st_.sg.indexedData(driver.bit.inst, driver.index, driver.bit.bit);
                cost = data.count ? static_cast<std::size_t>(data.count) + cell.inputs[1].width() : 0;
            }
            else if (cell.kind == CellKind::DynInsert) {
                const auto data = st_.sg.indexedData(driver.bit.inst, driver.index, driver.bit.bit);
                cost = data.count ? 1 + static_cast<std::size_t>(data.count) + cell.inputs[1].width() : 1;
            }
            else if (dynamic || bitDependency(cell.kind) == BitDep::Full)
                for (const auto& operand : cell.inputs)
                    cost += operand.width();
            else if (cell.kind == CellKind::Mux && cell.inputs.size() == 3)
                cost += cell.inputs[2].width();
            if (cost > remaining)
                return false;
            remaining -= cost;
            const auto inputs = st_.sg.cellInputs(driver.bit.inst, driver.index, driver.bit.bit);
            const bool mux = cell.kind == CellKind::Mux;
            const bool gate = cell.kind == CellKind::And || cell.kind == CellKind::LogicAnd;
            const auto highArm = mux && cell.inputs.size() == 3
                ? st_.view.bitOf(driver.bit.inst, cell.inputs[1], driver.bit.bit) : std::nullopt;
            const bool active = highArm && usesSource(*highArm);
            const auto dataArms = std::ranges::count_if(inputs, [&](const SeqGraph::CellInput& input) {
                return (input.flags & ConeEntry::kSelect) == 0 && usesSource(input.bit);
            });
            const bool coversData = dataArms == 1 && (mux || gate) &&
                std::ranges::any_of(inputs, [&](const SeqGraph::CellInput& input) {
                    if (gate)
                        return !usesSource(input.bit) && qualifies(input.bit, true);
                    return (input.flags & ConeEntry::kSelect) != 0 && qualifies(input.bit, active);
                });
            guarded |= coversData;
            // A mux can exclude a data arm while its select still reads the
            // crossing. Keep tracing that read, including AND gating there.
            for (const auto& input : inputs)
                if ((!coversData || (input.flags & ConeEntry::kSelect) != 0) && usesSource(input.bit))
                    pending.push_back(input.bit);
        }
        return guarded;
    }

    // A common reset release is not a data-valid protocol. Follow the payload
    // source's reset dependency cone through registered state, using identities
    // rather than signal names. The result is cached per source/qualifier path.
    bool isSourceResetControl(const CdcPath& payload, const SyncOut& qualifier) {
        if (!st_.isRegister(payload.srcNode))
            return false;
        const auto key = std::pair{payload.srcNode, qualifier.path};
        if (const auto found = sourceResetQualifiers_.find(key); found != sourceResetQualifiers_.end())
            return found->second;
        const auto& origin = st_.result->paths[qualifier.path];
        std::vector<detail::StageRef> pending;
        std::set<detail::StageRef> seen;
        bool shared = false;
        const auto enqueue = [&](const BitInput& input) {
            ConeEntry scratch;
            for (const auto& entry : st_.sg.entries(input, scratch)) {
                st_.checkpoint();
                if (entry.node == origin.srcNode && entry.lo <= origin.srcBitHi && origin.srcBitLo <= entry.hi) {
                    shared = true;
                    return;
                }
                if (!st_.isRegister(entry.node))
                    continue;
                for (std::uint32_t bit = entry.lo; ; ++bit) {
                    if ((bit - entry.lo) % 256 == 0)
                        st_.checkpoint();
                    if (seen.emplace(entry.node, bit).second)
                        pending.emplace_back(entry.node, bit);
                    if (bit == entry.hi)
                        break;
                }
            }
        };
        for (const auto pin : {Pin::AsyncReset, Pin::SyncReset})
            for (const auto& input : st_.sg.pinBits(payload.srcNode, pin))
                enqueue(input);
        for (std::size_t i = 0; !shared && i < pending.size(); ++i) {
            st_.checkpoint();
            const auto [node, bit] = pending[i];
            const auto data = st_.sg.pinBits(node, Pin::Data);
            if (bit < data.size())
                enqueue(data[bit]);
            for (const auto pin : {Pin::Enable, Pin::AsyncReset, Pin::SyncReset})
                for (const auto& input : st_.sg.pinBits(node, pin))
                    enqueue(input);
        }
        sourceResetQualifiers_.emplace(key, shared);
        return shared;
    }

    std::optional<SyncOut> findQualifier(const CdcPath& p) {
        if (auto q = andQualifier(p))
            return q;

        const auto g = p.dstRegister;
        struct Candidate {
            std::uint32_t node, lo, hi, depth;
            std::optional<BitRef> input;
            const detail::BitSet* selectSources;
        };
        const auto offsetIn = [&](std::uint32_t node, const BitRef& bit) -> std::optional<std::uint32_t> {
            const auto first = st_.sg.sourceBit(node, 0);
            if (bit.inst != first.inst || bit.net != first.net || bit.bit < first.bit)
                return std::nullopt;
            const auto offset = bit.bit - first.bit;
            return offset < st_.sg.nodes()[node].width ? std::optional{offset} : std::nullopt;
        };
        const auto search = [&](Pin rootPin, std::span<const std::uint32_t> rootBits, bool includeData,
                                bool firstOnly, std::optional<BitRef> control = std::nullopt) {
            std::vector<SyncOut> found;
            std::vector<Candidate> work;
            std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> seen;
            const auto queue = [&](const BitInput& inputBits, std::optional<BitRef> input,
                                   std::uint32_t depth, bool selectOnly) {
                st_.checkpoint();
                ConeEntry scratch;
                const auto entries = st_.sg.entries(inputBits, scratch);
                const detail::BitSet* selected = nullptr;
                for (const auto& e : entries) {
                    if (e.node == p.srcNode || !st_.isRegister(e.node))
                        continue;
                    auto lo = e.lo;
                    auto hi = e.hi;
                    if (selectOnly) {
                        if ((e.flags & ConeEntry::kSelect) == 0 || !input)
                            continue;
                        if (!selected)
                            selected = st_.exactSelectSourcesAt(*input);
                        if (!selected)
                            return;
                        lo = e.hi;
                        hi = e.lo;
                        bool used = false;
                        for (const auto& source : *selected) {
                            if (const auto offset = offsetIn(e.node, source); offset && e.lo <= *offset && *offset <= e.hi) {
                                lo = std::min(lo, *offset);
                                hi = std::max(hi, *offset);
                                used = true;
                            }
                        }
                        if (!used)
                            continue;
                    }
                    if (seen.emplace(e.node, lo, hi).second)
                        work.push_back({e.node, lo, hi, depth, input, selectOnly ? selected : nullptr});
                }
            };
            const auto inspect = [&](std::size_t reg, Pin pin, std::uint32_t bit, std::uint32_t depth) {
                const auto bits = st_.sg.pinBits(reg, pin);
                if (bit < bits.size())
                    queue(bits[bit], st_.pinBit(reg, pin, bit), depth,
                          pin == Pin::Data && depth == 0 && !includeData);
            };
            if (control)
                queue(st_.sg.inputOf(*control), control, 0, false);
            for (const auto bit : rootBits)
                inspect(g, rootPin, bit, 0);
            for (std::size_t w = 0; w < work.size(); ++w) {
                const auto [node, lo, hi, depth, input, selected] = work[w];
                if (auto q = synchronizedControl(node, lo, hi, p.srcClock, p.dstClock, input, selected)) {
                    if (std::ranges::none_of(found, [&](const SyncOut& prior) { return prior.path == q->path; }))
                        found.push_back(*q);
                    if (firstOnly)
                        break;
                    continue;
                }
                if (depth >= st_.opt.maxQualifierDepth || st_.domain[node] != st_.domain[g])
                    continue;
                inspect(node, Pin::Enable, 0, depth + 1);
                for (std::size_t b = lo; b <= hi; ++b) {
                    if (selected && !selected->contains(st_.sg.sourceBit(node, static_cast<std::uint32_t>(b))))
                        continue;
                    inspect(node, Pin::Data, static_cast<std::uint32_t>(b), depth + 1);
                }
            }
            return found;
        };

        // The enable is shared by all of the captured bits.
        constexpr std::uint32_t enableBit = 0;
        if (const auto enable = st_.pinBit(g, Pin::Enable, enableBit)) {
            const auto enabled = search(Pin::Enable, std::span{&enableBit, 1}, false, false);
            const auto match = std::ranges::find_if(enabled, [&](const SyncOut& q) {
                return requiresQualifier(*enable, true, q, g);
            });
            if (match != enabled.end())
                return *match;
        }

        if (p.pin != Pin::Data) {
            const auto width = st_.sg.pinBits(g, Pin::Data).size();
            std::vector<std::uint32_t> bits;
            bits.reserve(width);
            for (std::size_t bit = 0; bit < width; ++bit)
                bits.push_back(static_cast<std::uint32_t>(bit));
            const auto qualifiers = search(Pin::Data, bits, false, true);
            return qualifiers.empty() ? std::nullopt : std::optional{qualifiers.front()};
        }

        // A source used exclusively as a select can be qualified by a
        // selected value, as in q <= matches(src) ? req_sync : 0.
        const auto pins = st_.sg.pinBits(g, Pin::Data);
        const bool sourceOnlySelect = !p.dstBits.empty() && std::ranges::all_of(p.dstBits, [&](std::uint32_t bit) {
            if (bit >= pins.size())
                return false;
            ConeEntry scratch;
            const auto entries = st_.sg.entries(pins[bit], scratch);
            if (std::ranges::none_of(entries, [&](const ConeEntry& e) {
                    return e.node == p.srcNode && (e.flags & ConeEntry::kSelect) != 0;
                }))
                return false;
            const auto input = st_.pinBit(g, Pin::Data, bit);
            if (!input)
                return false;
            const auto usesSource = [&](const BitRef& source) {
                return st_.sg.inputOf(source).directNode == p.srcNode;
            };
            const auto* data = st_.exactDataSourcesAt(*input);
            const auto* select = st_.exactSelectSourcesAt(*input);
            return data && select && std::ranges::none_of(*data, usesSource) &&
                   std::ranges::any_of(*select, usesSource);
        });

        // The report has one qualifier for this grouped crossing. A
        // qualifier on only a subset of its data bits cannot cover the path.
        std::vector<SyncOut> common;
        std::unordered_map<BitRef, std::vector<SyncOut>, graph::BitRefHash> selectQualifiers;
        detail::BitSet checked;
        bool firstPin = true;
        for (const auto bit : p.dstBits) {
            const auto input = st_.pinBit(g, Pin::Data, bit);
            if (input && !checked.insert(st_.view.driver(*input).bit).second)
                continue;
            bool includeData = sourceOnlySelect;
            bool maskedData = false;
            if (input) {
                const auto driver = st_.view.driver(*input);
                if (driver.kind == DriverKind::Cell) {
                    const auto kind = st_.view.bodyOf(driver.bit.inst).cells[driver.index].kind;
                    maskedData = kind == CellKind::And || kind == CellKind::LogicAnd;
                    includeData |= maskedData;
                }
            }
            // An AND mask has data leaves rather than mux-select leaves. Its
            // candidate still has to guard every source-data arm below.
            auto qualifiers = search(Pin::Data, std::span{&bit, 1}, includeData, false);
            if (!sourceOnlySelect && input) {
                std::erase_if(qualifiers, [&](const SyncOut& candidate) {
                    if (maskedData && isSourceResetControl(p, candidate))
                        return true;
                    return !payloadCovered(*input, p.srcNode, [&](const BitRef& select, std::optional<bool> active) {
                        const auto key = st_.view.driver(select).bit;
                        auto [it, inserted] = selectQualifiers.try_emplace(key);
                        if (inserted)
                            it->second = search(Pin::Data, {}, false, false, key);
                        return std::ranges::any_of(it->second, [&](const SyncOut& q) {
                            return q.path == candidate.path && (!active || requiresQualifier(key, *active, q, g));
                        });
                    });
                });
            }
            if (firstPin)
                common = std::move(qualifiers);
            else
                std::erase_if(common, [&](const SyncOut& prior) {
                    return std::ranges::none_of(qualifiers, [&](const SyncOut& q) { return prior.path == q.path; });
                });
            if (common.empty())
                break;
            firstPin = false;
        }
        // Preserve a proven data/enable qualifier before considering a reset pin.
        if (!common.empty())
            return common.front();
        // A data-or-constant mux may be lowered into a synchronous reset.
        // Search its deassertion control just like an enable, including bounded
        // destination-domain retiming. requiresQualifier rejects a reset or
        // bypass that could manufacture the capturing value independently.
        const auto [inst, local] = st_.sg.localRegister(g);
        const auto& reg = st_.view.bodyOf(inst).registers[local];
        if (reg.syncReset) {
            if (const auto reset = st_.pinBit(g, Pin::SyncReset, 0)) {
                const auto candidates = search(Pin::SyncReset, std::span{&enableBit, 1}, false, false);
                const auto match = std::ranges::find_if(candidates, [&](const SyncOut& q) {
                    return !isSourceResetControl(p, q) &&
                           requiresQualifier(*reset, !reg.syncReset->activeHigh, q, g);
                });
                if (match != candidates.end())
                    return *match;
            }
        }

        return std::nullopt;
    }

    void collectDataOutputObservation(CdcPath& path) {
        if (path.pin != Pin::Data || path.syncStages == 0 || path.id >= st_.chains.size() ||
            path.syncType == SyncType::None || path.syncType == SyncType::QualifiedData ||
            path.syncType == SyncType::Handshake || path.syncType == SyncType::AsyncFifo)
            return;
        const Chain* earliest = nullptr;
        std::size_t depth = kMaxStages + 1;
        for (const auto& chain : st_.chains[path.id]) {
            for (std::size_t stage = 0; stage < chain.stages.size() && stage + 1 < depth; ++stage) {
                st_.checkpoint();
                const auto [reg, bit] = chain.stages[stage];
                if (outputReader(reg, bit)) {
                    earliest = &chain;
                    depth = stage + 1;
                    break;
                }
            }
        }
        if (earliest)
            path.outputObservation = recordOutputObservation(std::span{earliest->stages}.first(depth));
    }

    void finish() {
        auto& stats = st_.result->stats;
        stats.paths = st_.result->paths.size();
        for (auto& p : st_.result->paths) {
            st_.checkpoint();
            collectDataOutputObservation(p);
            p.singleStageReviewRequired = st_.opt.minSyncStages == 1 &&
                                          (p.singleStageReviewRequired || p.isSingleStageSynchronization());
            const bool multi = p.width > 1;
            const bool data = p.pin == Pin::Data &&
                              (p.syncType == SyncType::None || p.syncType == SyncType::QualifiedData ||
                               p.syncType == SyncType::Handshake || p.syncType == SyncType::AsyncFifo);
            if (data)
                p.cls = multi ? CrossingClass::MultiBitData : CrossingClass::SingleBitData;
            else
                p.cls = multi ? CrossingClass::MultiBitControl : CrossingClass::SingleBitControl;
            if (p.relation == ClockRelation::Unknown)
                ++stats.unknownRelation;
            if (p.syncStatus == SyncStatus::NecessaryConditionsVerified ||
                p.syncStatus == SyncStatus::ProtocolUnverified)
                ++stats.synchronized;
            else
                ++stats.unsynchronized;
        }
    }

    static constexpr std::size_t kMaxGroupMembers = 8;

    std::map<std::pair<std::uint32_t, std::size_t>, bool> sourceResetQualifiers_;
    State st_;
    std::vector<PendingSkippedInput> pendingSkippedInputs_;
    std::vector<detail::OutputBit> outputBits_;
    std::unordered_map<std::uint32_t, std::vector<OutputReader>> outputReaders_;
    std::unordered_map<BitRef, std::shared_ptr<const std::vector<OutputEndpoint>>, graph::BitRefHash> additionalOutputs_;
    std::map<ResetGroupKey, ResetGroup> resetGroups_;
    std::unordered_set<std::string> ambiguousResetCaptureLabels_;
    std::vector<Exception> exceptions_;
    std::vector<std::size_t> unresolvedEndpointExceptions_;
    std::vector<std::size_t> registerEndpointExceptions_;
    std::vector<std::size_t> scopedClockExceptions_;
    PathSink throughSink_;
    std::unordered_map<const Exception*, ThroughSources> throughSources_;
    mutable std::set<std::pair<std::uint32_t, std::uint32_t>> sourceSyncPairs_; ///< (virtual, capture) clocks
    std::map<clock::ClockId, VirtualInputCaptures> virtualInputCaptures_;
    bool hasScopedExceptions_ = false;
};

} // namespace

std::shared_ptr<CdcResult> analyzeCdc(const graph::DesignView& view, const clock::ClockModel& clocks,
                                      const constraints::ConstraintSet& constraints, const CdcOptions& options,
                                      DiagnosticSink& sink, const CancellationToken& cancel) {
    cancel.checkpoint();
    Analyzer a(view, clocks, constraints, options, sink, cancel);
    return a.run();
}

} // namespace opencdc::cdc
