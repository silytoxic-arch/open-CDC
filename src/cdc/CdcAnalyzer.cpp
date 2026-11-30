#include "cdc/CdcAnalyzer.h"

#include "cdc/AnalyzerState.h"
#include "ir/Dump.h"

#include <algorithm>
#include <span>
#include <functional>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace opencdc::cdc {

using clock::ClockEdge;
using clock::ClockRelation;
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
        case Pin::Data: return view.bitOf(inst, reg.d, bit);
        case Pin::Enable: return reg.enable ? view.bitOf(inst, *reg.enable, 0) : std::nullopt;
        case Pin::SyncReset: return reg.syncReset ? view.bitOf(inst, reg.syncReset->signal, 0) : std::nullopt;
        case Pin::AsyncReset:
            return bit < reg.asyncResets.size() ? view.bitOf(inst, reg.asyncResets[bit].signal, 0) : std::nullopt;
    }
    return std::nullopt;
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

class Analyzer {
public:
    Analyzer(const graph::DesignView& view, const clock::ClockModel& clocks, const constraints::ConstraintSet& cons,
             const CdcOptions& options, DiagnosticSink& sink, const CancellationToken& cancel)
        : st_(view, clocks, cons, options, sink, cancel) {}

    std::shared_ptr<CdcResult> run() {
        assignDomains();
        st_.checkpoint();
        detail::findResetSynchronizers(st_);
        st_.checkpoint();
        findCrossings();
        st_.checkpoint();
        if (!st_.result->paths.empty())
            indexOutputReaders();
        checkOutputs();
        reportSourceSynchronous();
        st_.checkpoint();
        buildChains();
        st_.checkpoint();
        classify();
        detail::classifyResetPaths(st_);
        st_.checkpoint();
        detail::recognizeProtocols(st_);
        st_.checkpoint();
        detail::buildStructures(st_); // before convergence: reconvergence inside one FIFO is its protocol
        st_.checkpoint();
        detail::analyzeConvergence(st_, outputBits_);
        finish();
        st_.checkpoint();
        st_.result->nodes = st_.sg.takeNodes();
        return st_.result;
    }

private:
    // ------------------------------------------------------------------
    // Domains
    // ------------------------------------------------------------------

    void assignDomains() {
        const auto& nodes = st_.sg.nodes();
        st_.domain.assign(nodes.size(), {});
        for (std::size_t g = 0; g < st_.view.registerCount(); ++g) {
            st_.checkpoint();
            const auto& rc = st_.clocks.registers.at(g);
            if (rc.status == clock::ClockStatus::Resolved)
                st_.domain[g] = rc.clocks;
        }
        // Inputs: set_input_delay -clock assigns a domain.
        auto& inputClock = inputClock_;
        for (std::size_t di = 0; di < st_.cons.inputDelays.size(); ++di) {
            const auto& d = st_.cons.inputDelays[di];
            std::optional<clock::ClockId> id;
            if (!d.clockBits.empty()) {
                if (di < st_.clocks.inputDelayClocks.size())
                    id = st_.clocks.inputDelayClocks[di];
                if (!id)
                    continue; // reported by clock analysis
            }
            else {
                id = st_.clocks.find(d.clock);
            }
            if (!id) {
                st_.sink.report({"CDC-INPUT-CLOCK", Severity::Warning,
                                 "set_input_delay refers to unknown clock '" + d.clock +
                                     "'; the ports keep no clock domain",
                                 d.loc, {}});
                continue;
            }
            for (const auto& b : d.bits) {
                auto& v = inputClock[BitRef{b.inst, b.net, 0}];
                const ClockEdge ce{*id, d.clockFall ? Edge::Neg : Edge::Pos};
                if (std::ranges::find(v, ce) == v.end())
                    v.push_back(ce);
            }
        }
        for (std::size_t n = st_.view.registerCount(); n < nodes.size(); ++n) {
            if (nodes[n].kind != SourceKind::PrimaryInput)
                continue;
            if (auto it = inputClock.find(nodes[n].first); it != inputClock.end())
                st_.domain[n] = it->second;
        }
    }

    // ------------------------------------------------------------------
    // Output ports (set_output_delay)
    // ------------------------------------------------------------------

    /// The clock of set_output_delay -clock (a name, or get_clocks -of_objects).
    std::optional<clock::ClockId> outputDelayClock(const constraints::OutputDelay& d) const {
        if (d.clockBits.empty())
            return st_.clocks.find(d.clock);
        for (const auto& b : d.clockBits) {
            const BitRef drv = st_.view.driver(b).bit;
            for (std::size_t i = 0; i < st_.clocks.clocks.size(); ++i) {
                const auto& c = st_.clocks.clocks[i];
                if (c.source.valid() && (c.source == b || c.source == drv || st_.view.driver(c.source).bit == drv))
                    return clock::ClockId{static_cast<std::uint32_t>(i)};
            }
        }
        return std::nullopt;
    }

    /// Clock domains of a source node (registers, and inputs with set_input_delay).
    std::vector<ClockEdge> domainOfNode(std::uint32_t n) const {
        if (n < st_.domain.size() && !st_.domain[n].empty())
            return st_.domain[n];
        const auto& nodes = st_.sg.nodes();
        if (n < nodes.size() && nodes[n].kind == SourceKind::PrimaryInput)
            if (auto it = inputClock_.find(nodes[n].first); it != inputClock_.end())
                return it->second;
        return {};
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
            SourceLocation loc;
        };
        std::map<std::tuple<std::size_t, std::uint32_t, std::uint32_t>, Group> groups;
        std::set<std::pair<std::uint32_t, std::uint32_t>> virtualPairs;
        for (std::size_t di = 0; di < st_.cons.outputDelays.size(); ++di) {
            const auto& d = st_.cons.outputDelays[di];
            const auto out = outputDelayClock(d);
            if (!out) {
                st_.sink.report({"CDC-OUTPUT-CLOCK", Severity::Warning,
                                 "set_output_delay refers to unknown clock '" + d.clock + "'; the ports are not checked",
                                 d.loc, {}});
                continue;
            }
            const auto& oc = st_.clocks.clock(*out);
            for (const auto& b : d.bits) {
                // set_false_path -to the port (from everything, or from the source clock below)
                std::vector<const constraints::PathException*> excepts;
                for (const auto& e : st_.cons.pathExceptions)
                    if (std::ranges::any_of(e.to, [&](const constraints::PathEndpoint& t) { return t.bit == b; }))
                        excepts.push_back(&e);
                if (std::ranges::any_of(excepts, [](const constraints::PathException* e) {
                        return e->from.empty() && e->fromClocks.empty() && e->fromClockBits.empty();
                    }))
                    continue;
                // a tristate pad: what the design drives out of it
                const auto padIn = st_.view.padInternal(b);
                const BitInput bi = st_.sg.inputOf(padIn ? *padIn : b);
                ConeEntry scratch;
                for (const auto& ce : st_.sg.entries(bi, scratch)) {
                    const auto& node = st_.sg.nodes().at(ce.node);
                    if (std::ranges::any_of(excepts, [&](const constraints::PathException* e) {
                            return std::ranges::any_of(e->from, [&](const BitRef& f) {
                                return f.inst == node.first.inst && f.net == node.first.net;
                            });
                        }))
                        continue;
                    for (const auto& se : domainOfNode(ce.node)) {
                        ClockRelation rel = st_.clocks.relation(se.clock, *out);
                        if (rel == ClockRelation::Same || rel == ClockRelation::Synchronous ||
                            rel == ClockRelation::Exclusive)
                            continue;
                        const auto& sc = st_.clocks.clock(se.clock);
                        if (std::ranges::any_of(excepts, [&](const constraints::PathException* e) {
                                return std::ranges::any_of(e->fromClocks,
                                                           [&](const std::string& p) { return clock::clockMatches(p, sc); });
                            }))
                            continue;
                        if (rel == ClockRelation::Unknown) {
                            if (st_.opt.unknownRelation == UnknownRelationPolicy::AssumeSync)
                                continue;
                            // a virtual clock of the same period: timed by STA as one clock
                            if (oc.kind == clock::ClockKind::Constraint && !oc.source.valid() && oc.periodNs &&
                                sc.periodNs &&
                                std::abs(*oc.periodNs - *sc.periodNs) <= 1e-6 * std::max(1.0, *sc.periodNs)) {
                                virtualPairs.emplace(out->value, se.clock.value);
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
                    }
                }
            }
        }
        // one message per (constraint, source clock): the sources and ports listed
        std::map<std::pair<std::size_t, std::uint32_t>, std::vector<const Group*>> byClock;
        for (const auto& [k, g] : groups)
            byClock[{std::get<0>(k), std::get<1>(k)}].push_back(&g);
        for (const auto& [k, gs] : byClock) {
            std::vector<std::string> ports, sources;
            for (const auto* g : gs) {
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
            oc.fingerprint = fingerprintOf(sources.front(), ports.front(), g.srcClock + ">" + g.outClock);
            st_.result->outputs.push_back(std::move(oc));
        }
        // nodes created by the queries above (inputs reaching only outputs)
        for (std::size_t n = st_.domain.size(); n < st_.sg.nodes().size(); ++n)
            st_.domain.push_back(domainOfNode(static_cast<std::uint32_t>(n)));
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
    };

    CrossInfo crossingBetween(const std::vector<ClockEdge>& s, const std::vector<ClockEdge>& d) const {
        CrossInfo best;
        int bestRank = 0;
        for (const auto& a : s) {
            for (const auto& b : d) {
                const ClockRelation rel = st_.clocks.relation(a.clock, b.clock);
                if (rel == ClockRelation::Unknown && sourceSynchronous(a.clock, b.clock))
                    continue; // timed by STA through set_input_delay: not a crossing
                int rank = 0;
                if (rel == ClockRelation::Asynchronous)
                    rank = 2;
                else if (rel == ClockRelation::Unknown && st_.opt.unknownRelation != UnknownRelationPolicy::AssumeSync)
                    rank = 1;
                if (rank > bestRank) {
                    bestRank = rank;
                    best = {true, a, b, rel};
                }
            }
        }
        return best;
    }

    /// An input timed against a virtual clock (set_input_delay -clock V,
    /// V without a source) and captured by a clock of the same period: the
    /// source-synchronous interface idiom (RGMII, ADC/DAC buses). STA times
    /// V -> capture as a synchronous path, so it is not a clock domain
    /// crossing. Only for pairs no constraint relates (relation unknown).
    bool sourceSynchronous(clock::ClockId virt, clock::ClockId capture) const {
        const auto& v = st_.clocks.clock(virt);
        const auto& c = st_.clocks.clock(capture);
        if (v.kind != clock::ClockKind::Constraint || v.source.valid() || !c.source.valid() || !v.periodNs ||
            !c.periodNs)
            return false;
        if (std::abs(*v.periodNs - *c.periodNs) > 1e-6 * std::max(1.0, *c.periodNs))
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

    void findCrossings() {
        std::set<std::uint32_t> noDomainSources;
        std::size_t unclocked = 0;
        const auto& nodes = st_.sg.nodes();
        for (std::size_t g = 0; g < st_.view.registerCount(); ++g) {
            st_.checkpoint();
            const auto& dstDomain = st_.domain[g];
            // Whether a source node needs recording for this destination:
            // crossing, or without a clock domain on either side (reported).
            // Wide full-dependency cones read thousands of nodes per bit, so
            // the clock comparison is cached per node.
            std::unordered_map<std::uint32_t, bool> relevantCache;
            auto relevant = [&](std::uint32_t node) {
                auto [it, inserted] = relevantCache.try_emplace(node, false);
                if (inserted) {
                    const auto& srcDomain = st_.domain[node];
                    it->second = !(st_.isRegister(node) && st_.sg.neverLoads(node)) &&
                                 (dstDomain.empty() || srcDomain.empty() ||
                                  crossingBetween(srcDomain, dstDomain).crossing);
                }
                return it->second;
            };
            for (const Pin pin : {Pin::Data, Pin::Enable, Pin::SyncReset, Pin::AsyncReset}) {
                const auto bits = st_.sg.pinBits(g, pin);
                std::vector<Agg> aggs;
                std::unordered_map<std::uint32_t, std::size_t> aggIndex;
                ConeEntry scratch;
                // Bits that read the same interned cone (the words of a memory, the bits of
                // a wide bus) have the same sources: each cone is walked once, for all of them.
                std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> byCone;
                auto record = [&](const BitInput& bi, std::span<const std::uint32_t> dstBits) {
                    for (const auto& e : st_.sg.entries(bi, scratch)) {
                        if (e.node == SeqGraph::registerNode(g))
                            continue; // feedback from itself
                        if (!relevant(e.node))
                            continue; // same or related clock: nothing to record
                        auto [idx, inserted] = aggIndex.try_emplace(e.node, aggs.size());
                        if (inserted)
                            aggs.push_back(Agg{e.node, {}, 0xFFFFFFFFu, 0, 0, true});
                        Agg* it = &aggs[idx->second];
                        it->dstBits.insert(it->dstBits.end(), dstBits.begin(), dstBits.end());
                        it->lo = std::min(it->lo, e.lo);
                        it->hi = std::max(it->hi, e.hi);
                        it->flags |= e.flags;
                        if (bi.directNode != e.node)
                            it->allDirect = false;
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
                    const auto& srcDomain = st_.domain[a.node];
                    if (dstDomain.empty()) {
                        if (!srcDomain.empty())
                            ++unclocked;
                        else
                            noDomainSources.insert(a.node);
                        continue;
                    }
                    if (srcDomain.empty()) {
                        // An asynchronous reset from an input (or black box) without a clock
                        // domain is asynchronous to every clock: its release is checked (CDC-006).
                        const SourceKind k = nodes[a.node].kind;
                        if (pin == Pin::AsyncReset && (k == SourceKind::PrimaryInput || k == SourceKind::BlackBox)) {
                            ++st_.result->stats.asyncResetCrossings;
                            CrossInfo ci{true, {}, dstDomain.front(), ClockRelation::Asynchronous};
                            addResetPath(g, a, ci, true);
                        }
                        else {
                            noDomainSources.insert(a.node);
                        }
                        continue;
                    }
                    const CrossInfo ci = crossingBetween(srcDomain, dstDomain);
                    if (!ci.crossing)
                        continue;
                    if (pin == Pin::AsyncReset) {
                        ++st_.result->stats.asyncResetCrossings;
                        addResetPath(g, a, ci, false);
                        continue;
                    }
                    addPath(g, pin, a, ci);
                }
            }
        }
        auto& stats = st_.result->stats;
        stats.excludedNoDomainSources = noDomainSources.size();
        stats.excludedUnclockedDestinations = unclocked;
        stats.combLoops = st_.sg.combLoops();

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
        if (unclocked > 0)
            st_.sink.report({"CDC-NO-DOMAIN", Severity::Info,
                             std::to_string(unclocked) +
                                 " connection(s) into registers with an unresolved clock are not checked for CDC",
                             {}, {}});
    }

    /// Register-level set_false_path / set_max_delay -datapath_only covering
    /// a crossing from source node `src` to register `g`.
    /// A register-level exception (set_false_path / set_max_delay
    /// -datapath_only) covering the crossing from node `src` to register `g`
    /// through `pin`; nullptr if none.
    const std::string* pathExceptionFor(std::uint32_t src, std::size_t g, Pin pin, const CrossInfo& ci,
                                        bool unclockedSource) {
        if (!exceptionsBuilt_) {
            exceptionsBuilt_ = true;
            const auto& nodes = st_.sg.nodes();
            auto nodeOf = [&](const BitRef& b) -> std::optional<std::uint32_t> {
                const auto d = st_.view.driver(b);
                if (d.kind == graph::DriverKind::Register)
                    return SeqGraph::registerNode(st_.view.globalRegister(d.bit.inst, d.index));
                if (d.kind == graph::DriverKind::PrimaryInput)
                    for (std::size_t n = st_.view.registerCount(); n < nodes.size(); ++n)
                        if (nodes[n].kind == SourceKind::PrimaryInput && nodes[n].first.inst == d.bit.inst &&
                            nodes[n].first.net == d.bit.net)
                            return static_cast<std::uint32_t>(n);
                return std::nullopt;
            };
            auto clocksNamed = [&](const std::vector<std::string>& patterns, std::vector<clock::ClockId>& out) {
                for (std::size_t c = 0; c < st_.clocks.clocks.size(); ++c)
                    if (std::ranges::any_of(patterns, [&](const std::string& p) {
                            return clock::clockMatches(p, st_.clocks.clocks[c]);
                        }))
                        out.push_back(clock::ClockId{static_cast<std::uint32_t>(c)});
            };
            for (std::size_t k = 0; k < st_.cons.pathExceptions.size(); ++k) {
                const auto& e = st_.cons.pathExceptions[k];
                Exception x;
                x.why = e.command + " (" + toString(e.loc) + ")";
                for (const auto& b : e.from)
                    if (auto n = nodeOf(b))
                        x.from.insert(*n);
                for (const auto& t : e.to)
                    if (auto n = nodeOf(t.bit); n && *n < st_.view.registerCount())
                        x.to[*n] |= static_cast<std::uint8_t>(1U << static_cast<unsigned>(t.role));
                clocksNamed(e.fromClocks, x.fromClocks);
                clocksNamed(e.toClocks, x.toClocks);
                if (k < st_.clocks.pathExceptionClocks.size()) {
                    const auto& [fc, tc] = st_.clocks.pathExceptionClocks[k];
                    x.fromClocks.insert(x.fromClocks.end(), fc.begin(), fc.end());
                    x.toClocks.insert(x.toClocks.end(), tc.begin(), tc.end());
                }
                // a side without -from / -to matches everything
                x.anyFrom = e.from.empty() && e.fromClocks.empty() && e.fromClockBits.empty();
                x.anyTo = e.to.empty() && e.toClocks.empty() && e.toClockBits.empty();
                exceptions_.push_back(std::move(x));
            }
        }
        const std::uint8_t roles = static_cast<std::uint8_t>(
            (1U << static_cast<unsigned>(constraints::EndpointRole::Any)) |
            (1U << static_cast<unsigned>(pin == Pin::AsyncReset ? constraints::EndpointRole::AsyncReset
                                                                : constraints::EndpointRole::Data)));
        for (const auto& x : exceptions_) {
            const bool fromOk = x.anyFrom || x.from.contains(src) ||
                                (!unclockedSource && std::ranges::find(x.fromClocks, ci.src.clock) != x.fromClocks.end());
            if (!fromOk)
                continue;
            const auto it = x.to.find(static_cast<std::uint32_t>(g));
            const bool toOk = x.anyTo || (it != x.to.end() && (it->second & roles) != 0) ||
                              std::ranges::find(x.toClocks, ci.dst.clock) != x.toClocks.end();
            if (toOk)
                return &x.why;
        }
        return nullptr;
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
        if (p.relation == ClockRelation::Unknown) {
            if (const auto* why = pathExceptionFor(a.node, g, pin, ci, unclockedSource)) {
                p.relation = ClockRelation::Asynchronous;
                // also recorded as the path's timing exception (shown, counted and
                // usable by waivers as for related clocks; corundum: transceiver and PCIe
                // clocks of black-box IP with set_max_delay -datapath_only per crossing)
                p.timingException = *why;
                p.notes.push_back("the clock relation is unknown, but " + *why +
                                  " constrains this crossing: it is analyzed as asynchronous");
            }
        }
        else if (const auto* why = pathExceptionFor(a.node, g, pin, ci, unclockedSource)) {
            // the designer excludes the path from timing (a quasi-static value, as a
            // rule): shown, the crossing is still checked as it is
            p.timingException = *why;
            p.notes.push_back(*why + " covers this crossing: the designer excludes it from timing analysis "
                                     "(typically a value that is static while it is used); a CDC structure is "
                                     "still required unless the value cannot change while the destination samples it");
        }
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

    void addPath(std::size_t g, Pin pin, const Agg& a, const CrossInfo& ci) {
        const auto& nodes = st_.sg.nodes();
        CdcPath p = makePath(g, pin, a, ci, false);
        // A memory read delivers one element per access, not the whole array.
        std::uint32_t srcBits = a.hi - a.lo + 1;
        if (nodes[a.node].elemWidth > 0)
            srcBits = std::min(srcBits, nodes[a.node].elemWidth);
        p.width = std::max<std::uint32_t>(static_cast<std::uint32_t>(a.dstBits.size()), srcBits);
        st_.allDirect.push_back(a.allDirect && !p.throughLogic);
        reconstruct(p);
        p.fingerprint = fingerprintOf(p.srcName, p.dstName, toString(pin));
        st_.result->paths.push_back(std::move(p));
    }

    /// Asynchronous reset crossings are grouped per (source, destination
    /// clock, reset synchronizer): one external reset typically resets
    /// thousands of registers of a clock domain.
    void addResetPath(std::size_t g, const Agg& a, const CrossInfo& ci, bool unclockedSource) {
        auto chainIt = st_.resetChainOf.find(g);
        const std::size_t chain = chainIt == st_.resetChainOf.end() ? static_cast<std::size_t>(-1) : chainIt->second;
        const auto key = std::make_tuple(a.node, ci.dst.clock.value, static_cast<int>(ci.dst.edge), chain);
        if (auto it = resetGroups_.find(key); it != resetGroups_.end()) {
            CdcPath& p = st_.result->paths[it->second];
            ++p.groupSize;
            p.throughLogic = p.throughLogic || (a.flags & ConeEntry::kLogic) != 0;
            st_.allDirect[it->second] = st_.allDirect[it->second] && a.allDirect && (a.flags & ConeEntry::kLogic) == 0;
            if (p.groupMembers.size() < kMaxGroupMembers)
                p.groupMembers.push_back(st_.sg.nodes()[g].name);
            return;
        }
        CdcPath p = makePath(g, Pin::AsyncReset, a, ci, unclockedSource);
        p.width = 1;
        p.groupMembers.push_back(p.dstName);
        st_.allDirect.push_back(a.allDirect && !p.throughLogic);
        reconstruct(p);
        // The fingerprint names the group by its source and destination clock,
        // so it stays stable when registers are added to or removed from the group.
        p.fingerprint = fingerprintOf(p.srcName, chain == static_cast<std::size_t>(-1) ? p.dstClockName : p.dstName,
                                      toString(Pin::AsyncReset));
        resetGroups_.emplace(key, p.id);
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
                    const auto input = st_.sg.inputOf(st_.view.padInternal(port).value_or(port));
                    ConeEntry scratch;
                    bool readsRegister = false;
                    bool readsMultipleBits = false;
                    for (const auto& source : st_.sg.entries(input, scratch)) {
                        if (!st_.isRegister(source.node))
                            continue;
                        readsMultipleBits = readsMultipleBits || readsRegister || source.lo != source.hi;
                        readsRegister = true;
                        if (st_.opt.minSyncStages > 1)
                            outputReaders_[source.node].push_back({source.lo, source.hi, source.hi, port});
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
        const auto root = st_.view.driver(st_.view.padInternal(port).value_or(port)).bit;
        auto [entry, inserted] = exactOutputReads_.try_emplace(root);
        if (inserted) {
            // A cone's source interval can contain holes (q[0] ^ q[2]).
            // Walk only the output cones queried for a multi-bit interval.
            auto& bits = entry->second;
            std::vector<BitRef> pending{root};
            std::unordered_set<BitRef, graph::BitRefHash> seen;
            while (!pending.empty()) {
                st_.checkpoint();
                const auto driver = st_.view.driver(pending.back());
                pending.pop_back();
                if (!seen.insert(driver.bit).second)
                    continue;
                if (driver.kind == DriverKind::Register) {
                    const auto g = st_.view.globalRegister(driver.bit.inst, driver.index);
                    bits.emplace_back(g, driver.bit.bit - st_.sg.nodes()[g].first.bit);
                }
                else if (driver.kind == DriverKind::Cell) {
                    for (const auto& input : st_.sg.cellInputs(driver.bit.inst, driver.index, driver.bit.bit))
                        pending.push_back(input.bit);
                }
            }
            std::ranges::sort(bits);
        }
        return std::ranges::binary_search(entry->second, detail::StageRef{reg, bit});
    }

    std::optional<BitRef> outputReader(std::size_t reg, std::uint32_t bit) {
        const auto readers = outputReaders_.find(SeqGraph::registerNode(reg));
        if (readers == outputReaders_.end())
            return std::nullopt;
        const auto& reads = readers->second;
        auto after = std::ranges::upper_bound(reads, bit, {}, &OutputReader::lo);
        while (after != reads.begin()) {
            const auto& reader = *--after;
            if (reader.prefixHi < bit)
                break;
            if (reader.hi >= bit && (reader.lo == reader.hi || outputReadsStage(reader.port, reg, bit)))
                return reader.port;
        }
        return std::nullopt;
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
        for (std::uint32_t s = 0; s + 1 < kMaxStages; ++s) {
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
                    others += c.bitEnd - c.bit + 1;
            }
            const auto earlyOutput = s + 1 < st_.opt.minSyncStages ? outputReader(curReg, curBit) : std::nullopt;
            if (others > 0 || earlyOutput) {
                // A stage read by other logic once the minimum number of stages
                // is reached is the synchronizer output: the chain ends there
                // (s1 -> s2 -> s3 with pulse = s2 ^ s3: s3 is an edge-detector delay).
                if (s >= 1 && s + 1 >= st_.opt.minSyncStages)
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
            if (minStages < 2)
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
            p.syncType = minStages == 2 ? SyncType::TwoFlop : minStages == 3 ? SyncType::ThreeFlop : SyncType::MultiFlop;
            const bool gated = !st_.allDirect[i] && singleAsyncInput(p);
            p.conditions.push_back({std::string(kConditionNoGlitchLogic), st_.allDirect[i] || gated});
            if (gated)
                p.notes.push_back("the first stage is gated by destination-clock logic (enable/clear); each of its bits "
                                  "has a single asynchronous input, so the logic cannot glitch");
            p.conditions.push_back({"the first stage drives only the second stage", !firstStageFanout});
            p.conditions.push_back({"intermediate stages drive only the next stage", !middleFanout});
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
            if (tapped != chains.end()) {
                p.conditions.push_back({std::string(kConditionNoEarlyOutput), false});
                p.notes.push_back("top-level output '" + st_.view.name(*tapped->earlyOutput) +
                                  "' observes a stage before the required synchronizer depth");
            }
            const bool ok = std::ranges::all_of(p.conditions, [](const Condition& c) { return c.satisfied; });
            if (!ok) {
                p.syncStatus = SyncStatus::StructureRecognized;
            }
            else if (p.width > 1) {
                p.syncStatus = SyncStatus::ProtocolUnverified;
                p.unverified.push_back(
                    "the bits are synchronized independently: the source value must change by at most one bit at a "
                    "time (e.g. Gray code), otherwise the destination can capture an inconsistent value (CDC-008)");
            }
            else {
                p.syncStatus = SyncStatus::NecessaryConditionsVerified;
            }
            firstStages.insert(p.dstRegister);
            // A synchronizer whose source flop has a constant data input only
            // carries a reset release (reset bridge): it qualifies no data.
            if (st_.isConstantDataFlop(p.srcNode)) {
                p.notes.push_back("the source flop has a constant data input: this synchronizer carries a reset "
                                  "release (reset bridge)");
                continue;
            }
            for (const auto& c : chains) {
                const auto& last = c.stages.back();
                st_.syncOutputs.emplace(last.first, SyncOut{p.srcClock, st_.sg.nodes()[last.first].name, i});
                for (std::size_t s = 1; s + 1 < c.stages.size(); ++s)
                    st_.syncOutputs.emplace(c.stages[s].first, SyncOut{p.srcClock, st_.sg.nodes()[c.stages[s].first].name, i});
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
                        for (std::size_t s = 0; s < alt.stages.size(); ++s)
                            st_.syncOutputs.emplace(alt.stages[s].first,
                                                    SyncOut{p.srcClock, st_.sg.nodes()[alt.stages[s].first].name, i});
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
                    p.conditions.push_back({"a second synchronizer stage follows the first", false});
                    continue;
                }
            }
            p.syncStatus = SyncStatus::NotSynchronized;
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
                    return st_.related(ce, p.dstClock);
                });
                if (!sync)
                    async += std::uint64_t{e.hi} - e.lo + 1;
            }
            if (async != 1)
                return false;
        }
        return true;
    }

    /// Every destination data bit is an AND whose one input is the output of
    /// a synchronizer from the source clock (q <= req_sync & f(src); a mux
    /// "req_sync ? f(src) : 0" folds to this form).
    std::optional<SyncOut> andQualifier(const CdcPath& p) const {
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
                if (es.size() == 1)
                    if (auto it = st_.syncOutputs.find(es.front().node);
                        it != st_.syncOutputs.end() && st_.related(it->second.srcClock, p.srcClock))
                        return it->second;
            }
        }
        const auto& view = st_.sg.view();
        const auto [inst, r] = st_.sg.localRegister(p.dstRegister);
        const auto& body = view.bodyOf(inst);
        const auto& reg = body.registers.at(r);
        std::optional<SyncOut> found;
        for (const auto b : p.dstBits) {
            const auto bit = view.bitOf(inst, reg.d, b);
            if (!bit)
                return std::nullopt;
            // the bit is an AND tree (through inverters) with a synchronizer output as one leaf
            std::function<std::optional<SyncOut>(const graph::BitRef&, int)> gate =
                [&](const graph::BitRef& at, int depth) -> std::optional<SyncOut> {
                const graph::Driver d = view.driver(at);
                if (d.kind == graph::DriverKind::Register) {
                    const auto node = SeqGraph::registerNode(st_.sg.globalRegisterOf(d.bit.inst, d.index));
                    if (auto it = st_.syncOutputs.find(node);
                        it != st_.syncOutputs.end() && st_.related(it->second.srcClock, p.srcClock))
                        return it->second;
                    return std::nullopt;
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
            if (!here)
                return std::nullopt;
            found = here;
        }
        return found;
    }

    std::optional<SyncOut> findQualifier(const CdcPath& p) const {
        const auto g = p.dstRegister;
        // Control sources of the destination: the enable cone, and data-cone
        // sources that reach it through a mux select or an index. A
        // synchronous reset only clears the register; it qualifies nothing.
        std::vector<std::pair<std::uint32_t, std::uint32_t>> work; // node, depth
        std::unordered_set<std::uint32_t> seen;
        auto pushControls = [&](std::size_t reg, std::uint32_t depth, bool includeData) {
            for (const Pin pin : {Pin::Enable, Pin::Data}) {
                ConeEntry scratch;
                std::unordered_set<std::uint32_t> cones; // bits reading one interned cone: walked once
                for (const auto& bi : st_.sg.pinBits(reg, pin)) {
                    if (!bi.isDirect() && bi.cone != 0 && !cones.insert(bi.cone).second)
                        continue;
                    for (const auto& e : st_.sg.entries(bi, scratch)) {
                        const bool control = pin != Pin::Data || (e.flags & ConeEntry::kSelect) != 0 || includeData;
                        if (control && e.node != p.srcNode && seen.insert(e.node).second)
                            work.emplace_back(e.node, depth);
                    }
                }
            }
        };
        // When the source reaches the destination only as a mux select (q <=
        // match(src) ? req_sync : 0, an AND with the source decode), the
        // selected data values are the qualifier candidates as well.
        bool srcOnlySelect = p.pin == Pin::Data;
        bool srcSeen = false;
        {
            ConeEntry scratch;
            std::unordered_set<std::uint32_t> cones;
            for (const auto& bi : st_.sg.pinBits(g, Pin::Data)) {
                if (!bi.isDirect() && bi.cone != 0 && !cones.insert(bi.cone).second)
                    continue;
                for (const auto& e : st_.sg.entries(bi, scratch))
                    if (e.node == p.srcNode) {
                        srcSeen = true;
                        srcOnlySelect = srcOnlySelect && (e.flags & ConeEntry::kSelect) != 0;
                    }
            }
        }
        pushControls(g, 0, srcSeen && srcOnlySelect);
        if (auto q = andQualifier(p))
            return q;
        for (std::size_t w = 0; w < work.size(); ++w) {
            const auto [node, depth] = work[w];
            if (!st_.isRegister(node))
                continue;
            if (auto it = st_.syncOutputs.find(node); it != st_.syncOutputs.end()) {
                if (st_.related(it->second.srcClock, p.srcClock))
                    return it->second;
            }
            // Follow registered control logic in the destination domain.
            if (depth < st_.opt.maxQualifierDepth && st_.domain[node] == st_.domain[g])
                pushControls(node, depth + 1, true);
        }
        return std::nullopt;
    }

    void finish() {
        auto& stats = st_.result->stats;
        stats.paths = st_.result->paths.size();
        for (auto& p : st_.result->paths) {
            st_.checkpoint();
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

    State st_;
    std::vector<detail::OutputBit> outputBits_;
    std::unordered_map<std::uint32_t, std::vector<OutputReader>> outputReaders_;
    std::unordered_map<BitRef, std::vector<detail::StageRef>, graph::BitRefHash> exactOutputReads_;
    std::map<std::tuple<std::uint32_t, std::uint32_t, int, std::size_t>, std::size_t> resetGroups_;
    struct Exception {
        std::set<std::uint32_t> from;
        std::map<std::uint32_t, std::uint8_t> to; ///< register node -> roles named (bit per EndpointRole)
        std::vector<clock::ClockId> fromClocks;
        std::vector<clock::ClockId> toClocks;
        bool anyFrom = false;
        bool anyTo = false;
        std::string why;
    };
    std::vector<Exception> exceptions_;
    mutable std::set<std::pair<std::uint32_t, std::uint32_t>> sourceSyncPairs_; ///< (virtual, capture) clocks
    std::unordered_map<BitRef, std::vector<ClockEdge>, graph::BitRefHash> inputClock_; ///< set_input_delay domains
    bool exceptionsBuilt_ = false;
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
