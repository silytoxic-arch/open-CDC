#include "cdc/SeqGraph.h"

#include "ir/Dump.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <tuple>
#include <unordered_set>

namespace opencdc::cdc {

using graph::BitRef;
using graph::Driver;
using graph::DriverKind;
using namespace opencdc::ir;

namespace {

std::size_t hashEntries(const std::vector<ConeEntry>& v) {
    std::size_t h = v.size();
    for (const auto& e : v) {
        h ^= std::hash<std::uint64_t>{}((static_cast<std::uint64_t>(e.node) << 32) ^ (static_cast<std::uint64_t>(e.lo) << 16) ^
                                        e.hi ^ (static_cast<std::uint64_t>(e.flags) << 60)) +
             0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
    }
    return h;
}

bool sameEntries(std::span<const ConeEntry> a, const std::vector<ConeEntry>& b) {
    return std::ranges::equal(a, b, [](const ConeEntry& x, const ConeEntry& y) {
        return x.node == y.node && x.lo == y.lo && x.hi == y.hi && x.flags == y.flags;
    });
}

bool isPerBit(CellKind k) {
    return bitDependency(k) == BitDep::Bitwise || k == CellKind::DynInsert || k == CellKind::DynSelect;
}

} // namespace

SeqGraph::SeqGraph(const graph::DesignView& view, DiagnosticSink& sink, const CancellationToken* cancel,
                   InputClockMap inputClocks, const clock::ClockModel* clocks)
    : view_(view), constantLevels_(view, cancel, [clocks](const BitRef& bit) {
          return clocks && clocks->declaredClockSources.contains(bit);
      }, /*dataVisitLimit=*/8), sink_(sink), cancel_(cancel), inputClocks_(std::move(inputClocks)) {
    checkpoint();
    offsets_ = {0, 0}; // id 0 = empty set
    nextInBucket_ = {0};
    const auto& d = view.design();

    // Register nodes first (node id == global register index), then latches.
    nodes_.resize(view.registerCount());
    regLocal_.resize(view.registerCount());
    latchNode_.resize(view.latchCount());
    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const InstanceId inst{static_cast<std::uint32_t>(i)};
        const auto& node = d.instances[i];
        const auto& body = d.body(node.body);
        for (std::size_t r = 0; r < body.registers.size(); ++r) {
            checkpoint();
            const auto& reg = body.registers[r];
            const auto g = view.globalRegister(inst, r);
            const auto& ch = reg.q.chunks().front();
            SourceNode n;
            n.kind = SourceKind::Register;
            n.index = g;
            n.first = BitRef{inst, ch.net, ch.offset};
            n.width = ch.width;
            if (const Net& net = body.net(ch.net); net.arrayDepth > 0)
                n.elemWidth = net.elemWidth;
            n.name = node.hierPath + "." + formatSig(body, reg.q);
            n.loc = reg.origin;
            nodes_[g] = std::move(n);
            regLocal_[g] = {inst, r};
        }
    }
    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const InstanceId inst{static_cast<std::uint32_t>(i)};
        const auto& node = d.instances[i];
        const auto& body = d.body(node.body);
        for (std::size_t l = 0; l < body.latches.size(); ++l) {
            checkpoint();
            const auto& lat = body.latches[l];
            const auto& ch = lat.q.chunks().front();
            SourceNode n;
            n.kind = SourceKind::Latch;
            n.index = view.globalLatch(inst, l);
            n.first = BitRef{inst, ch.net, ch.offset};
            n.width = ch.width;
            n.name = node.hierPath + "." + formatSig(body, lat.q);
            n.loc = lat.origin;
            latchNode_[n.index] = static_cast<std::uint32_t>(nodes_.size());
            nodes_.push_back(std::move(n));
        }
    }

    // Register input pins.
    pins_.resize(view.registerCount());
    neverLoads_.assign(view.registerCount(), false);
    const auto controlLevel = [&](InstanceId inst, const SigSpec& sig) -> std::optional<Logic> {
        if (!clocks)
            return constantLevels_.value(inst, sig);
        const auto bit = view.bitOf(inst, sig, 0);
        if (!bit)
            return graph::DesignView::constBit(sig, 0);
        const auto found = clocks->fixedRegisterControlLevels.find(*bit);
        if (found != clocks->fixedRegisterControlLevels.end())
            return found->second;
        // Clock analysis already probed this control with the proof boundaries.
        return std::nullopt;
    };
    // Collect fixed outputs before reading any cones; a reader can appear
    // before the register it reads. Keep a sparse per-register bit mask.
    for (std::size_t g = 0; g < regLocal_.size(); ++g) {
        checkpoint();
        const auto [inst, r] = regLocal_[g];
        const auto& body = view.bodyOf(inst);
        const auto& first = nodes_[g].first;
        const auto& net = body.net(first.net);
        const auto& initial = net.init;
        if (body.vendorModel || !initial)
            continue;
        const auto& reg = body.registers[r];
        if (net.arrayDepth > 0) {
            // A flattened RAM can have millions of bits behind a dynamic
            // write. Keep direct data and control proofs without probing every
            // bit through the array's dynamic update logic.
            const bool directData = std::ranges::any_of(reg.d.chunks(), [&](const SigChunk& chunk) {
                return chunk.isConst() || chunk.net == first.net;
            });
            const auto asserted = [&](const ResetSpec& reset) {
                return graph::resetActiveAt(reset, controlLevel(inst, reset.signal)) == true;
            };
            const bool held = (reg.syncReset && asserted(*reg.syncReset)) ||
                (reg.enable && controlLevel(inst, *reg.enable) == Logic::L0) ||
                std::ranges::any_of(reg.asyncResets, asserted);
            const auto fixedClock = [&] {
                if (clocks)
                    return g < clocks->registers.size() && clocks->registers[g].hasFixedClock();
                const auto level = constantLevels_.value(inst, reg.clock.signal);
                return level && graph::isBinary(*level);
            };
            if (!directData && !held && !fixedClock())
                continue;
        }
        std::vector<bool> fixed(nodes_[g].width, false);
        bool any = false;
        for (std::uint32_t bit = 0; bit < nodes_[g].width && first.bit + bit < initial->width(); ++bit) {
            if (bit % 256 == 0)
                checkpoint();
            if (!graph::isBinary((*initial)[first.bit + bit]))
                continue;
            if (const auto value = constantLevels_.value(BitRef{inst, first.net, first.bit + bit});
                value && graph::isBinary(*value)) {
                fixed[bit] = true;
                any = true;
            }
        }
        if (any)
            fixedRegisterOutputs_.emplace(g, std::move(fixed));
    }
    // Reuse these proofs when folding gates. Unresolved storage is a terminal
    // source, so every reader of a feedback cone can share its unknown result.
    constantLevels_.useProvenRegistersOnly();
    for (std::size_t g = 0; g < regLocal_.size(); ++g) {
        checkpoint();
        const auto [inst, r] = regLocal_[g];
        const auto& reg = view.bodyOf(inst).registers[r];
        PinRange& pr = pins_[g];
        auto add = [&](const SigSpec& sig, std::uint32_t index) {
            BitInput bi;
            if (auto b = view.bitOf(inst, sig, index))
                bi = resolve(view.driver(*b));
            bits_.push_back(bi);
        };
        const auto enableLevel = reg.enable ? controlLevel(inst, *reg.enable) : std::nullopt;
        const auto level = [&](const SigSpec& signal, std::uint32_t) { return controlLevel(inst, signal); };
        bool asyncResetBlocksData = false;
        for (const auto& reset : reg.asyncResets) {
            const auto active = graph::resetActiveAt(reset, controlLevel(inst, reset.signal));
            if (active == false)
                continue;
            // Only remove the clocked data cone when no reachable reset
            // branch can load an external value. Nonconstant asynchronous
            // loads retain the existing conservative coverage and warning.
            if (!reset.value.isFullyConst() && reset.value != reg.q &&
                graph::effectiveResetActive(reset, level) != false)
                break;
            if (active == true) {
                asyncResetBlocksData = true;
                break;
            }
        }
        const bool neverLoads = enableLevel == Logic::L0 || asyncResetBlocksData;
        const bool clockFixed = clocks && g < clocks->registers.size() && clocks->registers[g].hasFixedClock();
        const auto resetLevel = reg.syncReset ? controlLevel(inst, reg.syncReset->signal) : std::nullopt;
        pr.syncResetForced = !clockFixed && !asyncResetBlocksData && reg.syncReset &&
                             resetLevel == (reg.syncReset->activeHigh ? Logic::L1 : Logic::L0);
        neverLoads_[g] = neverLoads;
        const SigSpec& data = dataSignal(g);
        const bool aggregateWide = data.width() > kWideCell;
        pr.data = static_cast<std::uint32_t>(bits_.size());
        pr.dataLen = data.width();
        // The data input chunk by chunk, run by run: a RAM's array register has
        // millions of bits (corundum: 11.6M register bits). Bits of a run fed by one
        // wide cell share its cone; other drivers give each bit directly.
        if (clockFixed || (neverLoads && !pr.syncResetForced)) {
            bits_.insert(bits_.end(), pr.dataLen, BitInput{});
        }
        else {
            for (const auto& ch : data.chunks()) {
                if (ch.isConst()) {
                    bits_.insert(bits_.end(), ch.width, BitInput{});
                    continue;
                }
                for (std::uint32_t at = 0; at < ch.width;) {
                    checkpoint();
                    const BitRef first{inst, ch.net, ch.offset + at};
                    const auto [d0, n] = view.driverRun(first, ch.width - at);
                    if (d0.kind == DriverKind::Cell && keyFor(d0.bit.inst, d0.index, d0.bit.bit, aggregateWide).bit == kAll) {
                        bits_.insert(bits_.end(), n, resolve(d0, aggregateWide));
                    }
                    else {
                        for (std::uint32_t q = 0; q < n; ++q) {
                            if (q != 0 && q % 256 == 0)
                                checkpoint();
                            Driver dq = d0;
                            dq.bit.bit += q;
                            bits_.push_back(resolve(n == 1                           ? d0
                                                    : d0.kind == DriverKind::Constant ? view.driver(BitRef{inst, ch.net, ch.offset + at + q})
                                                                                      : dq, aggregateWide));
                        }
                    }
                    at += n;
                }
            }
        }
        // Controls tied to their inactive level through the hierarchy (a
        // primitive FDRE with CE = 1 and R = 0) are no controls at all.
        pr.en = static_cast<std::uint32_t>(bits_.size());
        if (!clockFixed && !pr.syncResetForced && !neverLoads && reg.enable && enableLevel != Logic::L1) {
            pr.enLen = 1;
            add(*reg.enable, 0);
        }
        pr.srst = static_cast<std::uint32_t>(bits_.size());
        if (!clockFixed && !asyncResetBlocksData && reg.syncReset &&
            resetLevel != (reg.syncReset->activeHigh ? Logic::L0 : Logic::L1)) {
            pr.srstLen = 1;
            // A forced reset can still change Q on its first active clock
            // edge, even though its control has no live dependency.
            if (pr.syncResetForced)
                bits_.emplace_back();
            else
                add(reg.syncReset->signal, 0);
        }
        // Preserve the IR pin indices. A later event can still load the
        // asserted branch's value, unless every output bit is invariant.
        pr.arst = static_cast<std::uint32_t>(bits_.size());
        const auto fixed = fixedRegisterOutputs_.find(g);
        const bool outputInvariant = fixed != fixedRegisterOutputs_.end() &&
                                     std::ranges::find(fixed->second, false) == fixed->second.end();
        bool shadowed = false;
        bool hasLiveReset = false;
        for (const auto& reset : reg.asyncResets) {
            const auto active = shadowed ? std::optional{false} : graph::effectiveResetActive(reset, level);
            if (active == false)
                bits_.push_back(BitInput{.inactiveAsyncReset = true});
            else {
                hasLiveReset = true;
                add(reset.effectiveSignal(), 0);
            }
            // A fixed hold can mask the load while this raw predicate still
            // prevents all lower branches from being selected.
            shadowed = shadowed || (outputInvariant && graph::resetActiveAt(reset, level(reset.signal, 0)) == true);
        }
        if (hasLiveReset)
            pr.arstLen = static_cast<std::uint32_t>(reg.asyncResets.size());
        else
            bits_.resize(pr.arst);
    }

    reportLoopCuts();
    memo_.clear(); // only needed while building
}

void SeqGraph::reportLoopCuts() {
    if (reportedLoopCuts_ >= loopCuts_.size())
        return;
    std::string examples;
    const auto end = std::min(reportedLoopCuts_ + 3, loopCuts_.size());
    for (std::size_t i = reportedLoopCuts_; i < end; ++i) {
        auto endpoint = loopCuts_[i].dependency;
        if (std::holds_alternative<std::uint32_t>(endpoint.cellOrNet))
            endpoint.outputBit.reset(); // retain whole-net cell output names in the summary
        examples += (examples.empty() ? "e.g. " : ", ") + loopEndpointName(view_, endpoint) + " (" +
                    toString(loopEndpointLocation(view_, endpoint)) + ")";
    }
    sink_.report({"GR-COMB-LOOP", Severity::Warning,
                  std::to_string(loopCuts_.size() - reportedLoopCuts_) +
                      " combinational loop(s) found; the cones of the affected cells are cut at the loop (" +
                      examples + ")",
                  {}, {}});
    reportedLoopCuts_ = loopCuts_.size();
}

void SeqGraph::reportDependencyDiagnostics() {
    collectUndriven_ = false;
    std::vector<Diagnostic> diagnostics;
    diagnostics.reserve(undriven_.size() + outOfRangeReads_.size());
    for (const auto& [net, bit] : undriven_) {
        checkpoint();
        const BitRef example{net.first, net.second, bit};
        diagnostics.push_back({"CDC-UNDRIVEN", Severity::Warning,
                               "CDC dependency '" + view_.name(example) + "' has no driver in the elaborated design",
                               view_.aliasLocation(example), {}});
    }
    for (const auto& key : outOfRangeReads_) {
        checkpoint();
        const InstanceId inst{key.inst};
        const auto& body = view_.bodyOf(inst);
        const auto& cell = body.cells[key.cell];
        const auto& instance = view_.design().instance(inst);
        const bool fixed = hasFixedReadIndex(inst, key.cell);
        const auto& domain = indexedDomain(inst, key.cell);
        const bool nonBinary = domain && domain->hasNonBinaryEncoding;
        const auto rangeMessage = [&] {
            if (nonBinary)
                return "' can use an X/Z address for the declared range [";
            if (fixed)
                return "' is outside the declared range [";
            if (domain && domain->hasUnrepresentableEncoding)
                return "' can select a wide address outside the declared range [";
            return "' cannot supply a requested bit within [";
        };
        diagnostics.push_back({nonBinary ? "CDC-INDEX-NONBINARY" : "CDC-INDEX-OUT-OF-RANGE", Severity::Warning,
                               std::string(fixed ? "Fixed CDC read of '" : "CDC read of '") + instance.hierPath + "." +
                                   formatSig(body, cell.inputs[0]) +
                                   rangeMessage() +
                                   std::to_string(cell.rangeLeft) + ":" +
                                   std::to_string(cell.rangeRight) + "]",
                               cell.origin, {}});
    }
    // Net and instance IDs reflect elaboration order. Source locations and
    // hierarchical signal names give users a reproducible report order.
    std::ranges::sort(diagnostics, {}, [](const Diagnostic& d) {
        return std::tie(d.location.file, d.location.line, d.location.column, d.message);
    });
    for (auto& diagnostic : diagnostics) {
        checkpoint();
        sink_.report(std::move(diagnostic));
    }
    undriven_.clear();
    outOfRangeReads_.clear();
}

std::optional<Logic> SeqGraph::constantBit(InstanceId inst, const SigSpec& sig, std::uint32_t index,
                                           int depth) const {
    // the value of a bit that is constant through the hierarchy and through
    // simple logic (FDRE CE = 1'b1; RAMB WEA = 4'b0 into ENARDEN && |WEA)
    if (index >= sig.width())
        return std::nullopt;
    auto b = view_.bitOf(inst, sig, index);
    if (!b) {
        const Logic c = graph::DesignView::constBit(sig, index);
        return c == Logic::L0 || c == Logic::L1 ? std::optional(c) : std::nullopt;
    }
    const auto drv = view_.driver(*b);
    if (drv.kind == DriverKind::Constant)
        return drv.constant == Logic::L0 || drv.constant == Logic::L1 ? std::optional(drv.constant) : std::nullopt;
    if (drv.kind != DriverKind::Cell || depth > 8)
        return std::nullopt;
    const auto& c = view_.bodyOf(drv.bit.inst).cells[drv.index];
    const auto cinst = drv.bit.inst;
    auto in = [&](std::size_t k, std::uint32_t bit) {
        return k < c.inputs.size() ? constantBit(cinst, c.inputs[k], bit, depth + 1) : std::nullopt;
    };
    auto all = [&](std::size_t k, Logic v) { // every bit of input k is v
        if (k >= c.inputs.size())
            return false;
        for (std::uint32_t i = 0; i < c.inputs[k].width(); ++i)
            if (in(k, i) != v)
                return false;
        return true;
    };
    auto any = [&](std::size_t k, Logic v) {
        if (k >= c.inputs.size())
            return false;
        for (std::uint32_t i = 0; i < c.inputs[k].width(); ++i)
            if (in(k, i) == v)
                return true;
        return false;
    };
    const std::uint32_t ob = drv.bit.bit; // bit of the cell output
    using L = Logic;
    switch (c.kind) {
        case CellKind::Not: {
            auto v = in(0, ob);
            return v ? std::optional(*v == L::L0 ? L::L1 : L::L0) : std::nullopt;
        }
        case CellKind::And: {
            auto a = in(0, ob), bb = in(1, ob);
            if (a == L::L0 || bb == L::L0)
                return L::L0;
            if (a == L::L1 && bb == L::L1)
                return L::L1;
            return std::nullopt;
        }
        case CellKind::Or: {
            auto a = in(0, ob), bb = in(1, ob);
            if (a == L::L1 || bb == L::L1)
                return L::L1;
            if (a == L::L0 && bb == L::L0)
                return L::L0;
            return std::nullopt;
        }
        case CellKind::ReduceOr:
        case CellKind::LogicNot:
            if (ob != 0)
                return L::L0;
            if (any(0, L::L1))
                return c.kind == CellKind::ReduceOr ? L::L1 : L::L0;
            if (all(0, L::L0))
                return c.kind == CellKind::ReduceOr ? L::L0 : L::L1;
            return std::nullopt;
        case CellKind::ReduceAnd:
            if (ob != 0)
                return L::L0;
            if (any(0, L::L0))
                return L::L0;
            if (all(0, L::L1))
                return L::L1;
            return std::nullopt;
        case CellKind::LogicAnd:
        case CellKind::LogicOr: {
            if (ob != 0)
                return L::L0;
            const bool a1 = any(0, L::L1), b1 = any(1, L::L1);
            const bool a0 = all(0, L::L0), b0 = all(1, L::L0);
            if (c.kind == CellKind::LogicAnd) {
                if (a0 || b0)
                    return L::L0;
                if (a1 && b1)
                    return L::L1;
            }
            else {
                if (a1 || b1)
                    return L::L1;
                if (a0 && b0)
                    return L::L0;
            }
            return std::nullopt;
        }
        case CellKind::Mux: {
            auto sel = in(2, 0);
            if (c.inputs.size() == 3 && c.inputs[2].width() == 1 && sel)
                return in(*sel == L::L1 ? 1 : 0, ob);
            auto a = in(0, ob), bb = in(1, ob);
            return a && a == bb ? a : std::nullopt;
        }
        default: return std::nullopt;
    }
}

std::span<const BitInput> SeqGraph::pinBits(std::size_t globalReg, Pin pin) const {
    const PinRange& pr = pins_.at(globalReg);
    switch (pin) {
        case Pin::Data: return {bits_.data() + pr.data, pr.dataLen};
        case Pin::Enable: return {bits_.data() + pr.en, pr.enLen};
        case Pin::SyncReset: return {bits_.data() + pr.srst, pr.srstLen};
        case Pin::AsyncReset: return {bits_.data() + pr.arst, pr.arstLen};
    }
    return {};
}

const SigSpec& SeqGraph::dataSignal(std::size_t globalReg) const {
    const auto [inst, local] = regLocal_[globalReg];
    const auto& reg = view_.bodyOf(inst).registers[local];
    return pins_[globalReg].syncResetForced ? reg.syncReset->value : reg.d;
}

std::pair<const SeqGraph::InputClockPort*, const SeqGraph::InputClockRun*>
SeqGraph::inputClockRun(const BitRef& bit) const {
    const auto port = inputClocks_.find({bit.inst, bit.net, 0});
    if (port == inputClocks_.end())
        return {};
    const auto& runs = port->second.runs;
    const auto after = std::ranges::upper_bound(runs, bit.bit, {}, &InputClockRun::first);
    if (after == runs.begin())
        return {};
    const auto run = std::prev(after);
    if (bit.bit >= run->end)
        return {};
    return {&port->second, &*run};
}

const std::vector<clock::ClockEdge>& SeqGraph::inputDomain(const BitRef& bit, bool asyncReset) const {
    static const std::vector<clock::ClockEdge> empty;
    const auto [port, run] = inputClockRun(bit);
    if (!run)
        return empty;
    const auto& group = port->groups[run->group];
    // An input clock sampled as data supplies two launch edges. Its use
    // as an asynchronous reset still needs independent release timing.
    return asyncReset && group.fromClockWaveform ? empty : group.clocks;
}

BitRef SeqGraph::sourceBit(std::uint32_t node, std::uint32_t offset) const {
    BitRef bit = nodes_[node].first;
    if (nodes_[node].kind == SourceKind::PrimaryInput && sparseInputs_.contains(node)) {
        const auto [port, firstRun] = inputClockRun(bit);
        const auto& runs = port->groups[firstRun->group].runs;
        const auto after = std::ranges::upper_bound(runs, offset, {}, &InputClockRun::offset);
        const auto& run = *std::prev(after);
        bit.bit = run.first + (offset - run.offset);
        return bit;
    }
    bit.bit += offset;
    return bit;
}

std::uint32_t SeqGraph::nodeFor(const Driver& d, const InputClockGroup* group) {
    const BitRef key{d.bit.inst, d.bit.net, group ? group->runs.front().first : 0};
    if (auto it = extraNodes_.find(key); it != extraNodes_.end())
        return it->second;
    const Net& net = view_.bodyOf(key.inst).net(key.net);
    SourceNode n;
    n.kind = d.kind == DriverKind::PrimaryInput ? SourceKind::PrimaryInput : SourceKind::BlackBox;
    n.first = key;
    n.width = group ? group->width : net.width;
    n.name = view_.design().instance(key.inst).hierPath + "." + net.name;
    if (group && n.width != net.width) {
        SigSpec part;
        for (const auto& run : group->runs)
            part.append(SigSpec::net(key.net, run.end - run.first, run.first));
        n.name = view_.design().instance(key.inst).hierPath + "." + formatSig(view_.bodyOf(key.inst), part);
    }
    n.loc = net.loc;
    const auto id = static_cast<std::uint32_t>(nodes_.size());
    nodes_.push_back(std::move(n));
    extraNodes_.emplace(key, id);
    if (group && group->runs.size() > 1)
        sparseInputs_.insert(id);
    return id;
}

void SeqGraph::accumulate(std::vector<ConeEntry>& acc, ConeEntry e,
                          std::unordered_map<std::uint32_t, std::size_t>& where) {
    // Few distinct nodes per cone in practice: merge in place, no sorting;
    // large cones (wide cells) use an index.
    auto merge = [&](ConeEntry& a) {
        a.lo = std::min(a.lo, e.lo);
        a.hi = std::max(a.hi, e.hi);
        a.flags |= e.flags;
    };
    if (acc.size() <= 16 && where.empty()) {
        for (auto& a : acc) {
            if (a.node == e.node) {
                merge(a);
                return;
            }
        }
        acc.push_back(e);
        if (acc.size() > 16)
            for (std::size_t i = 0; i < acc.size(); ++i)
                where.emplace(acc[i].node, i);
        return;
    }
    if (auto it = where.find(e.node); it != where.end()) {
        merge(acc[it->second]);
        return;
    }
    where.emplace(e.node, acc.size());
    acc.push_back(e);
}

std::uint32_t SeqGraph::intern(std::vector<ConeEntry>& entries) {
    if (entries.empty())
        return 0;
    std::ranges::sort(entries, {}, &ConeEntry::node);
    std::size_t w = 0;
    for (std::size_t r = 0; r < entries.size(); ++r) {
        if (w > 0 && entries[w - 1].node == entries[r].node) {
            auto& m = entries[w - 1];
            m.lo = std::min(m.lo, entries[r].lo);
            m.hi = std::max(m.hi, entries[r].hi);
            m.flags |= entries[r].flags;
        }
        else {
            entries[w++] = entries[r];
        }
    }
    entries.resize(w);
    const std::size_t h = hashEntries(entries);
    auto [it, inserted] = coneIndex_.try_emplace(h, 0);
    if (!inserted) {
        for (std::uint32_t id = it->second; id != 0; id = nextInBucket_[id])
            if (sameEntries(cone(id), entries))
                return id;
    }
    const auto id = static_cast<std::uint32_t>(offsets_.size() - 1);
    pool_.insert(pool_.end(), entries.begin(), entries.end());
    offsets_.push_back(static_cast<std::uint32_t>(pool_.size()));
    nextInBucket_.push_back(inserted ? 0 : it->second);
    it->second = id;
    return id;
}

SeqGraph::CellKey SeqGraph::keyFor(InstanceId inst, std::size_t cell, std::uint32_t bit, bool aggregateWide) const {
    const auto& c = view_.bodyOf(inst).cells[cell];
    if (c.kind == CellKind::DynSelect) {
        // A fixed read is one source bit per result bit, even for a wide word.
        if (const auto read = fixedIndexedRead(inst, cell))
            return {inst.value, static_cast<std::uint32_t>(cell), read->width ? bit : kAll};
    }
    // Very wide bitwise cells (whole-memory write logic) are tracked as one
    // unit: one cone for all their bits instead of one per bit.
    const bool exactIndexedBit = (c.kind == CellKind::DynInsert || c.kind == CellKind::DynSelect) && !aggregateWide;
    const bool perBit = exactIndexedBit || (isPerBit(c.kind) && c.width <= kWideCell);
    return {inst.value, static_cast<std::uint32_t>(cell), perBit ? bit : kAll};
}

std::vector<SeqGraph::CellInput> SeqGraph::allCellInputs(InstanceId inst, std::size_t cellIndex) const {
    const Cell& c = view_.bodyOf(inst).cells[cellIndex];
    if (const auto read = fixedIndexedRead(inst, cellIndex)) {
        std::vector<CellInput> out;
        for (std::uint32_t bit = 0; bit < read->width; ++bit)
            if (const auto ref = view_.bitOf(inst, c.inputs[0], read->inputOffset + bit))
                out.push_back({*ref, 0, true});
        return out;
    }
    if (!isPerBit(c.kind))
        return cellInputs(inst, cellIndex, 0);
    std::vector<CellInput> out;
    if (isFixedBooleanGate(inst, c, std::nullopt))
        return out;
    constexpr std::uint8_t L = ConeEntry::kLogic;
    constexpr std::uint8_t S = ConeEntry::kLogic | ConeEntry::kSelect;
    const auto selected = selectedMuxArm(inst, c);
    for (std::size_t i = 0; i < c.inputs.size(); ++i) {
        if (selected && i != *selected)
            continue;
        std::uint8_t flags = c.kind == CellKind::Not || c.kind == CellKind::ToTwoState || selected ? 0 : L;
        if ((c.kind == CellKind::Mux && i == 2) || ((c.kind == CellKind::DynInsert || c.kind == CellKind::DynSelect) && i == 1))
            flags = S;
        for (std::uint32_t b = 0; b < c.inputs[i].width(); ++b)
            if (auto bit = view_.bitOf(inst, c.inputs[i], b))
                out.push_back({*bit, flags});
    }
    return out;
}

bool SeqGraph::isFixedBooleanGate(InstanceId inst, const Cell& cell,
                                 std::optional<std::uint32_t> outBit) const {
    const auto kind = graph::scalarGateKind(cell);
    if (graph::isLogicalOrReduction(kind) || graph::isEqualityComparison(kind) ||
        kind == CellKind::CaseInferredDefault || kind == CellKind::CaseZInferredDefault) {
        const auto level = constantLevels_.value(BitRef{inst, cell.output, outBit.value_or(0)});
        return level && graph::isBinary(*level);
    }
    const auto level = graph::blockingLevel(kind);
    if (!level || cell.inputs.size() != 2)
        return false;

    return std::ranges::any_of(cell.inputs, [&](const SigSpec& input) {
        if (outBit)
            return *outBit < input.width() && constantLevels_.value(inst, input, *outBit) == level;
        // A shared wide cone is empty only if the mask covers every lane.
        if (cell.width != input.width())
            return false;
        for (const auto& chunk : input.chunks())
            for (std::uint32_t bit = 0; bit < chunk.width; ++bit) {
                if (bit % 256 == 0)
                    checkpoint();
                const auto actual = chunk.isConst() ? std::optional(chunk.constant[bit])
                                                   : constantLevels_.value(BitRef{inst, chunk.net, chunk.offset + bit});
                if (actual != level)
                    return false;
            }
        return true;
    });
}

bool SeqGraph::isMaskedGate(const BitRef& bit) const {
    const auto d = view_.driver(bit);
    return d.kind == DriverKind::Cell &&
           isFixedBooleanGate(d.bit.inst, view_.bodyOf(d.bit.inst).cells[d.index], d.bit.bit);
}

std::optional<std::size_t> SeqGraph::selectedMuxArm(InstanceId inst, const Cell& cell) const {
    if (cell.kind != CellKind::Mux || cell.inputs.size() != 3 || cell.inputs[2].width() != 1)
        return std::nullopt;
    const auto level = constantLevels_.value(inst, cell.inputs[2]);
    if (level && graph::isBinary(*level))
        return *level == Logic::L1 ? 1u : 0u;
    return std::nullopt;
}

std::optional<SeqGraph::FixedIndexedRead> SeqGraph::fixedIndexedRead(InstanceId inst, std::size_t cellIndex) const {
    const auto& cell = view_.bodyOf(inst).cells[cellIndex];
    if (cell.kind != CellKind::DynSelect)
        return std::nullopt;
    const CellKey key{inst.value, static_cast<std::uint32_t>(cellIndex), kAll};
    const auto [cached, inserted] = indexedReads_.try_emplace(key);
    if (inserted)
        cached->second = constantLevels_.fixedIndexedRead(inst, cell);
    return cached->second;
}

bool SeqGraph::hasFixedReadIndex(InstanceId inst, std::size_t cell) const {
    return fixedIndexedRead(inst, cell).has_value();
}

std::optional<IndexedBitSpan> SeqGraph::fixedIndexedWrite(InstanceId inst, std::size_t cellIndex) const {
    const auto& cell = view_.bodyOf(inst).cells[cellIndex];
    if (cell.kind != CellKind::DynInsert)
        return std::nullopt;
    const CellKey key{inst.value, static_cast<std::uint32_t>(cellIndex), kAll};
    const auto [cached, inserted] = indexedWrites_.try_emplace(key);
    if (inserted)
        cached->second = constantLevels_.fixedIndexedWrite(inst, cell);
    return cached->second;
}

bool SeqGraph::hasFixedWriteIndex(InstanceId inst, std::size_t cell) const {
    return fixedIndexedWrite(inst, cell).has_value();
}

IndexedSelectorBits SeqGraph::indexedSelector(InstanceId inst, std::size_t cellIndex) const {
    const CellKey key{inst.value, static_cast<std::uint32_t>(cellIndex), kAll};
    if (const auto found = indexedSelectors_.find(key); found != indexedSelectors_.end())
        return found->second;
    const auto& cell = view_.bodyOf(inst).cells[cellIndex];
    return indexedSelectors_.emplace(key, constantLevels_.indexedSelector(inst, cell)).first->second;
}

IndexedDataBits SeqGraph::indexedData(InstanceId inst, std::size_t cellIndex, std::uint32_t outputBit) const {
    const auto& cell = view_.bodyOf(inst).cells[cellIndex];
    const auto selector = indexedSelector(inst, cellIndex);
    return cell.kind == CellKind::DynSelect ? indexedReadDataBits(cell, outputBit, selector)
                                            : indexedWriteDataBits(cell, outputBit, selector);
}

const std::optional<graph::ConstantEvaluator::IndexedSelectorDomain>&
SeqGraph::indexedDomain(InstanceId inst, std::size_t cellIndex) const {
    const auto& cell = view_.bodyOf(inst).cells[cellIndex];
    const CellKey key{inst.value, static_cast<std::uint32_t>(cellIndex), kAll};
    const auto [domain, inserted] = indexedDomains_.try_emplace(key);
    if (inserted)
        domain->second = constantLevels_.indexedAddressDomain(inst, cell);
    return domain->second;
}

bool SeqGraph::indexedDataMayMiss(InstanceId inst, std::size_t cellIndex, std::uint32_t outputBit) const {
    if (const auto& selector = indexedDomain(inst, cellIndex)) {
        const auto& cell = view_.bodyOf(inst).cells[cellIndex];
        const auto bits = cell.kind == CellKind::DynSelect ? indexedReadDataBits(cell, outputBit, selector->bits)
                                                           : indexedWriteDataBits(cell, outputBit, selector->bits);
        return !selector->covers(bits);
    }
    return true;
}

void SeqGraph::forEachIndexedReadRun(InstanceId inst, const Cell& cell, const IndexedDataBits& data,
                                    const auto& visit) const {
    if (data.count == 0)
        return;
    auto next = std::optional(data.first);
    std::uint32_t chunkStart = 0;
    for (const auto& chunk : cell.inputs[0].chunks()) {
        checkpoint();
        const auto end = std::min(chunkStart + chunk.width, data.last + 1);
        while (next && *next < end) {
            checkpoint();
            const auto width = end - *next;
            if (chunk.isConst()) {
                next = data.atOrAfter(end);
                break;
            }
            const BitRef first{inst, chunk.net, chunk.offset + (*next - chunkStart)};
            const auto [driver, span] = view_.driverRun(first, width);
            auto run = span;
            if (driver.kind == DriverKind::PrimaryInput)
                if (const auto* portRun = inputClockRun(driver.bit).second)
                    run = std::min(run, portRun->end - driver.bit.bit);
            const auto last = *data.atOrBefore(*next + run - 1);
            if (!visit(first, driver, *next, last))
                return;
            next = data.atOrAfter(last + 1);
        }
        if (!next)
            return;
        chunkStart += chunk.width;
    }
}

std::vector<SeqGraph::CellInput> SeqGraph::cellInputs(InstanceId inst, std::size_t cellIndex, std::uint32_t outBit,
                                                   bool omitDataLeaves) const {
    return cellInputs(inst, cellIndex, outBit, omitDataLeaves, false);
}

std::vector<SeqGraph::CellInput> SeqGraph::cellInputs(InstanceId inst, std::size_t cellIndex, std::uint32_t outBit,
                                                   bool omitDataLeaves, bool shareIndex) const {
    const Cell& c = view_.bodyOf(inst).cells[cellIndex];
    std::vector<CellInput> out;
    if (isFixedBooleanGate(inst, c, outBit))
        return out;
    out.reserve(c.inputs.size() * 2);
    auto bitOfInput = [&](std::size_t input, std::uint32_t bit, std::uint8_t flags, bool forwarded = false) {
        if (input >= c.inputs.size() || bit >= c.inputs[input].width())
            return;
        if (auto b = view_.bitOf(inst, c.inputs[input], bit))
            out.push_back({*b, flags, forwarded});
    };
    auto allOfInput = [&](std::size_t input, std::uint8_t flags) {
        if (input >= c.inputs.size())
            return;
        if (omitDataLeaves && (flags & ConeEntry::kSelect) == 0) {
            // A memory used as data can contribute a wide register run.
            // Only a cell driving that run can introduce another select.
            for (const auto& chunk : c.inputs[input].chunks()) {
                if (chunk.isConst())
                    continue;
                for (std::uint32_t at = 0; at < chunk.width;) {
                    checkpoint();
                    const BitRef first{inst, chunk.net, chunk.offset + at};
                    const auto [driver, run] = view_.driverRun(first, chunk.width - at);
                    if (driver.kind == DriverKind::Cell)
                        for (std::uint32_t bit = 0; bit < run; ++bit)
                            out.push_back({BitRef{driver.bit.inst, driver.bit.net, driver.bit.bit + bit}, flags});
                    at += run;
                }
            }
            return;
        }
        for (std::uint32_t i = 0; i < c.inputs[input].width(); ++i)
            bitOfInput(input, i, flags);
    };
    auto variableSelectorInputs = [&](std::uint8_t flags) {
        const auto selector = indexedSelector(inst, cellIndex);
        const auto width = c.inputs[1].width();
        for (std::uint32_t bit = 0; bit < width; ++bit)
            if (!selector.fixes(bit))
                bitOfInput(1, bit, flags);
    };
    constexpr std::uint8_t L = ConeEntry::kLogic;
    constexpr std::uint8_t S = ConeEntry::kLogic | ConeEntry::kSelect;
    switch (c.kind) {
        case CellKind::Not:
        case CellKind::ToTwoState: bitOfInput(0, outBit, 0); break;
        case CellKind::CaseInferredDefault:
        case CellKind::CaseZInferredDefault: bitOfInput(0, 0, L); break;
        case CellKind::EqWildRight:
            for (std::uint32_t bit = 0; bit < c.inputs[1].width(); ++bit) {
                checkpoint();
                const auto right = constantLevels_.value(inst, c.inputs[1], bit);
                if (!right)
                    bitOfInput(1, bit, L);
                if (!right || graph::isBinary(*right))
                    bitOfInput(0, bit, L);
            }
            break;
        case CellKind::CaseZEq:
        case CellKind::CaseXEq:
            for (std::uint32_t bit = 0; bit < c.inputs[1].width(); ++bit) {
                checkpoint();
                const auto left = constantLevels_.value(inst, c.inputs[0], bit);
                const auto right = constantLevels_.value(inst, c.inputs[1], bit);
                if (caseBitMatch(c.kind, left, right).has_value())
                    continue;
                if (!left)
                    bitOfInput(0, bit, L);
                if (!right)
                    bitOfInput(1, bit, L);
            }
            break;
        case CellKind::And:
        case CellKind::Or:
        case CellKind::Xor:
        case CellKind::Xnor:
            bitOfInput(0, outBit, L);
            bitOfInput(1, outBit, L);
            break;
        case CellKind::Mux:
            if (const auto selected = selectedMuxArm(inst, c)) {
                bitOfInput(*selected, outBit, 0, true);
                break;
            }
            // Both data inputs carry the same bit (a record field the
            // branches leave alone): the select does not matter for it.
            if (c.inputs.size() == 3 && outBit < c.inputs[0].width() && outBit < c.inputs[1].width() &&
                c.inputs[0].bit(outBit) == c.inputs[1].bit(outBit)) {
                bitOfInput(0, outBit, 0);
                break;
            }
            bitOfInput(0, outBit, L);
            bitOfInput(1, outBit, L);
            allOfInput(2, S);
            break;
        case CellKind::Resolve:
            for (std::size_t i = 0; i < c.inputs.size(); ++i)
                bitOfInput(i, outBit, L);
            break;
        case CellKind::DynInsert: {
            if (const auto write = fixedIndexedWrite(inst, cellIndex)) {
                const auto replacement = write->sourceBit(outBit);
                bitOfInput(replacement ? 2 : 0, replacement.value_or(outBit), 0, true);
                break;
            }
            const auto data = indexedData(inst, cellIndex, outBit);
            if (!data.count || indexedDataMayMiss(inst, cellIndex, outBit))
                bitOfInput(0, outBit, data.count ? L : 0, data.count == 0);
            for (auto bit = data.atOrAfter(0); bit; bit = data.atOrAfter(*bit + 1)) {
                checkpoint();
                bitOfInput(2, *bit, L);
            }
            if (data.count && !shareIndex)
                variableSelectorInputs(S);
            break;
        }
        case CellKind::DynSelect: {
            if (const auto read = fixedIndexedRead(inst, cellIndex)) {
                if (const auto input = read->sourceBit(outBit))
                    bitOfInput(0, *input, 0, true);
                break;
            }
            const auto data = indexedData(inst, cellIndex, outBit);
            forEachIndexedReadRun(inst, c, data, [&](BitRef first, const Driver& driver, std::uint32_t start, std::uint32_t last) {
                if (driver.kind != DriverKind::Constant && (!omitDataLeaves || driver.kind == DriverKind::Cell))
                    for (auto bit = std::optional(start); bit && *bit <= last; bit = data.atOrAfter(*bit + 1)) {
                        checkpoint();
                        out.push_back({BitRef{first.inst, first.net, first.bit + (*bit - start)}, L});
                    }
                return true;
            });
            if (data.count && !shareIndex)
                variableSelectorInputs(S);
            break;
        }
        default:
            for (std::size_t i = 0; i < c.inputs.size(); ++i)
                allOfInput(i, L);
            break;
    }
    return out;
}

bool SeqGraph::isFixedRegisterOutput(std::size_t globalReg, std::uint32_t bit) const {
    const auto it = fixedRegisterOutputs_.find(globalReg);
    return it != fixedRegisterOutputs_.end() && it->second[bit - nodes_[globalReg].first.bit];
}

BitInput SeqGraph::resolve(const Driver& d, bool aggregateWide) {
    BitInput bi;
    auto direct = [&](std::uint32_t node, std::uint32_t bit) {
        bi.cone = BitInput::kDirectCone;
        bi.directNode = node;
        bi.directBit = bit;
        return bi;
    };
    switch (d.kind) {
        case DriverKind::Register: {
            const auto g = view_.globalRegister(d.bit.inst, d.index);
            if (isFixedRegisterOutput(g, d.bit.bit))
                return {};
            return direct(registerNode(g), d.bit.bit - nodes_[g].first.bit);
        }
        case DriverKind::Latch: {
            const auto node = latchNode_.at(view_.globalLatch(d.bit.inst, d.index));
            return direct(node, d.bit.bit - nodes_[node].first.bit);
        }
        case DriverKind::PrimaryInput: {
            const auto [port, run] = inputClockRun(d.bit);
            if (run)
                return direct(nodeFor(d, &port->groups[run->group]), run->offset + (d.bit.bit - run->first));
            return direct(nodeFor(d), d.bit.bit);
        }
        case DriverKind::UnresolvedInstance: return direct(nodeFor(d), d.bit.bit);
        case DriverKind::Cell: return computeCell(keyFor(d.bit.inst, d.index, d.bit.bit, aggregateWide));
        case DriverKind::Loop:
            recordAliasLoop(d.bit);
            return bi;
        case DriverKind::Undriven:
            if (collectUndriven_) {
                auto row = undriven_.try_emplace({d.bit.inst, d.bit.net}, d.bit.bit).first;
                row->second = std::min(row->second, d.bit.bit);
            }
            return bi;
        case DriverKind::Constant: return bi;
    }
    return bi;
}

void SeqGraph::recordAliasLoop(const BitRef& cycleEntry) {
    if (reportedAliasLoopBits_.contains(cycleEntry))
        return;

    // A loop driver points inside the cycle. Mark every bit in it so that
    // reads through other aliases or timed outputs cannot report it again.
    auto locationKey = [&](const BitRef& bit) {
        const auto& location = view_.aliasLocation(bit);
        return std::tuple{std::string_view(location.file), location.line, location.column, view_.name(bit)};
    };
    BitRef dependent = cycleEntry;
    auto firstLocation = locationKey(dependent);
    BitRef member = cycleEntry;
    do {
        checkpoint();
        reportedAliasLoopBits_.insert(member);
        auto location = locationKey(member);
        if (location < firstLocation) {
            dependent = member;
            firstLocation = std::move(location);
        }
        member = view_.aliasLoopDependency(member);
    } while (member != cycleEntry);

    const auto dependency = view_.aliasLoopDependency(dependent);
    loopCuts_.push_back({{dependency.inst, dependency.net, dependency.bit},
                         {dependent.inst, dependent.net, dependent.bit}});
}

BitInput SeqGraph::computeCell(const CellKey& root) {
    if (auto it = memo_.find(root); it != memo_.end() && it->second.state == 2)
        return it->second.value;

    // Iterative post-order DFS over cells (deep logic must not overflow the
    // stack). Each cell's inputs and their drivers are resolved once.
    std::vector<CellKey> stack{root};
    while (!stack.empty()) {
        checkpoint();
        const CellKey k = stack.back();
        Memo& m = memo_[k];
        if (m.state == 2) {
            stack.pop_back();
            continue;
        }
        const InstanceId inst{k.inst};
        const Cell& kc = view_.bodyOf(inst).cells[k.cell];
        const bool whole = k.bit == kAll;
        const auto fixedRead = fixedIndexedRead(inst, k.cell);
        const bool dynamicReadBit = !whole && k.bit != kShared && kc.kind == CellKind::DynSelect && !fixedRead;
        const auto readData = dynamicReadBit ? indexedData(inst, k.cell, k.bit) : IndexedDataBits{};
        // For a large lane, summarize wide upstream cells while keeping
        // the read's own candidates restricted to that lane.
        const bool aggregateInputs = whole || readData.count > kWideCell;
        if (m.state == 0) {
            m.state = 1;
            if (fixedRead) {
                if (collectUndriven_ && fixedRead->width < kc.width)
                    outOfRangeReads_.insert({k.inst, k.cell, kAll});
                if (whole) {
                    // A fixed read with no valid bits has no data inputs.
                    m.state = 2;
                    m.value = {};
                    stack.pop_back();
                    continue;
                }
            }
            else if (collectUndriven_ && dynamicReadBit) {
                bool outOfRange = readData.count == 0;
                if (!outOfRange && (kc.inputs[1].width() > 64 || kc.readPadding())) {
                    const auto& domain = indexedDomain(inst, k.cell);
                    outOfRange = domain && (domain->hasUnrepresentableEncoding || domain->hasNonBinaryEncoding);
                }
                if (outOfRange)
                    outOfRangeReads_.insert({k.inst, k.cell, kAll});
            }
            std::vector<ResolvedInput> inputs;
            bool pushed = false;
            // A cell evaluated as a whole (very wide: the read and write logic of a
            // 2^14 x 128 bit RAM, corundum cpl_queue_manager) has millions of input
            // bits; its cone keeps one entry per source with a bit hull, so its
            // inputs are reduced first: one per wide driver cell, and the lowest and
            // highest bit of each other source (kept until its dependencies are done)
            struct InKey {
                std::uint64_t a = 0, b = 0;
                bool operator==(const InKey&) const = default;
            };
            struct InKeyHash {
                std::size_t operator()(const InKey& x) const noexcept { return x.a * 0x9E3779B97F4A7C15ULL ^ x.b; }
            };
            std::unordered_map<InKey, std::pair<std::size_t, std::size_t>, InKeyHash> seen; // lowest, highest
            auto take = [&](const CellInput& ci, const Driver& d) {
                if (!fixedRegisterOutputs_.empty() && d.kind == DriverKind::Register &&
                    isFixedRegisterOutput(view_.globalRegister(d.bit.inst, d.index), d.bit.bit))
                    return;
                std::optional<CellKey> dk;
                if (d.kind == DriverKind::Cell) {
                    dk = keyFor(d.bit.inst, d.index, d.bit.bit, aggregateInputs);
                    if (memo_[*dk].state == 0) { // may rehash: `m` is not used below
                        stack.push_back(*dk);
                        pushed = true;
                    }
                }
                if (aggregateInputs) {
                    const std::uint64_t head = (static_cast<std::uint64_t>(d.kind) << 56) |
                                               (static_cast<std::uint64_t>(ci.flags) << 48) | d.bit.inst.value;
                    auto group = static_cast<std::size_t>(d.index);
                    if (d.kind == DriverKind::PrimaryInput)
                        if (const auto run = inputClockRun(d.bit).second)
                            group = run->group;
                    const InKey key = dk ? InKey{head, (static_cast<std::uint64_t>(dk->cell) << 32) | dk->bit}
                                         : InKey{head, (static_cast<std::uint64_t>(group) << 32) | d.bit.net.value};
                    const auto [it, fresh] = seen.try_emplace(key, inputs.size(), inputs.size());
                    if (!fresh) {
                        if (dk)
                            return; // the same cone again
                        auto& [lo, hi] = it->second;
                        if (d.bit.bit < inputs[lo].driver.bit.bit) {
                            if (lo == hi) {
                                lo = inputs.size();
                                inputs.push_back({ci, d});
                            }
                            else
                                inputs[lo] = {ci, d};
                        }
                        else if (d.bit.bit > inputs[hi].driver.bit.bit) {
                            if (lo == hi) {
                                hi = inputs.size();
                                inputs.push_back({ci, d});
                            }
                            else
                                inputs[hi] = {ci, d};
                        }
                        return;
                    }
                }
                inputs.push_back({ci, d});
            };
            auto takeSharedIndex = [&] {
                const CellKey shared{k.inst, k.cell, kShared};
                if (memo_[shared].state == 0) {
                    stack.push_back(shared);
                    pushed = true;
                }
                ResolvedInput index;
                index.shared = true;
                inputs.push_back(index);
            };
            if (k.bit == kShared) {
                constexpr auto kIndex = static_cast<std::uint8_t>(ConeEntry::kLogic | ConeEntry::kSelect);
                const auto selector = indexedSelector(inst, k.cell);
                const auto width = kc.inputs[1].width();
                for (std::uint32_t b = 0; b < width; ++b) {
                    if (selector.fixes(b))
                        continue;
                    if (const auto bit = view_.bitOf(inst, kc.inputs[1], b))
                        take({*bit, kIndex}, view_.driver(*bit));
                }
            }
            else if (dynamicReadBit) {
                forEachIndexedReadRun(inst, kc, readData, [&](BitRef ref, const Driver& driver, std::uint32_t start,
                                                             std::uint32_t last) {
                    if (driver.kind == DriverKind::Constant)
                        return true;
                    auto add = [&](std::uint32_t bit) {
                        const auto offset = bit - start;
                        Driver source = driver;
                        source.bit.bit += offset;
                        take({BitRef{ref.inst, ref.net, ref.bit + offset}, ConeEntry::kLogic}, source);
                    };
                    const bool perBitDriver = driver.kind == DriverKind::Cell &&
                        keyFor(driver.bit.inst, driver.index, driver.bit.bit, aggregateInputs).bit != kAll;
                    const bool fixedRegisterBits = !fixedRegisterOutputs_.empty() && driver.kind == DriverKind::Register &&
                        fixedRegisterOutputs_.contains(view_.globalRegister(driver.bit.inst, driver.index));
                    if (perBitDriver || fixedRegisterBits) {
                        for (auto bit = std::optional(start); bit && *bit <= last; bit = readData.atOrAfter(*bit + 1)) {
                            checkpoint();
                            add(*bit);
                        }
                    }
                    else {
                        add(start);
                        if (last != start && driver.kind != DriverKind::Cell)
                            add(last);
                    }
                    return true;
                });
                if (readData.count)
                    takeSharedIndex();
            }
            else if (!whole || kc.kind == CellKind::EqWildRight || kc.kind == CellKind::CaseInferredDefault ||
                     kc.kind == CellKind::CaseZInferredDefault ||
                     kc.kind == CellKind::CaseZEq || kc.kind == CellKind::CaseXEq) {
                const bool shareWriteIndex = kc.kind == CellKind::DynInsert && !hasFixedWriteIndex(inst, k.cell) &&
                                             indexedData(inst, k.cell, k.bit).count != 0;
                for (const auto& ci : cellInputs(inst, k.cell, whole ? 0 : k.bit, false, shareWriteIndex))
                    take(ci, view_.driver(ci.bit));
                if (shareWriteIndex)
                    takeSharedIndex();
            }
            else {
                // the whole cell (very wide, or not bitwise): its inputs chunk by chunk,
                // resolved run by run (one walk for a run of consecutive bits), and of a
                // run only what the cone needs: a wide driver cell once, other sources by
                // their first and last bit, a narrow driver cell bit by bit
                const Cell& c = kc;
                constexpr std::uint8_t L = ConeEntry::kLogic;
                constexpr std::uint8_t S = ConeEntry::kLogic | ConeEntry::kSelect;
                const auto selected = selectedMuxArm(inst, c);
                std::optional<SigSpec> written;
                if (const auto write = fixedIndexedWrite(inst, k.cell))
                    written = write->width ? c.inputs[0].replaced(write->outputOffset,
                                                                  c.inputs[2].extract(write->inputOffset, write->width))
                                           : c.inputs[0];
                const auto inputCount = isFixedBooleanGate(inst, c, std::nullopt) ? 0u : written ? 1u : c.inputs.size();
                for (std::size_t i = 0; i < inputCount; ++i) {
                    if (selected && i != *selected)
                        continue;
                    std::uint8_t flags = c.kind == CellKind::Not || c.kind == CellKind::ToTwoState || selected || written ? 0 : L;
                    if ((c.kind == CellKind::Mux && i == 2) || ((c.kind == CellKind::DynInsert || c.kind == CellKind::DynSelect) && i == 1))
                        flags = S;
                    for (const auto& ch : (written ? *written : c.inputs[i]).chunks()) {
                        if (ch.isConst())
                            continue;
                        for (std::uint32_t at = 0; at < ch.width;) {
                            checkpoint();
                            const BitRef first{inst, ch.net, ch.offset + at};
                            const auto [d, driverWidth] = view_.driverRun(first, ch.width - at);
                            auto n = driverWidth;
                            if (d.kind == DriverKind::PrimaryInput)
                                if (const auto run = inputClockRun(d.bit).second)
                                    n = std::min(n, run->end - d.bit.bit);
                            const bool perBitCell =
                                d.kind == DriverKind::Cell && keyFor(d.bit.inst, d.index, d.bit.bit, true).bit != kAll;
                            // A run with fixed endpoint bits can still have
                            // live bits inside it; filter before taking its hull.
                            const bool fixedRegisterBits = !fixedRegisterOutputs_.empty() && d.kind == DriverKind::Register &&
                                fixedRegisterOutputs_.contains(view_.globalRegister(d.bit.inst, d.index));
                            if (n == 1 || perBitCell || fixedRegisterBits) {
                                for (std::uint32_t q = 0; q < n; ++q) {
                                    if (q != 0 && q % 256 == 0)
                                        checkpoint();
                                    const BitRef bq{inst, ch.net, ch.offset + at + q};
                                    Driver dq = d;
                                    dq.bit.bit += q;
                                    take({bq, flags}, d.kind == DriverKind::Constant ? view_.driver(bq) : dq);
                                }
                            }
                            else if (d.kind != DriverKind::Constant) { // a constant adds nothing to the cone
                                take({first, flags}, d);
                                Driver last = d;
                                last.bit.bit += n - 1;
                                take({BitRef{inst, ch.net, ch.offset + at + n - 1}, flags}, last);
                            }
                            at += n;
                        }
                    }
                }
            }
            if (pushed) {
                pending_.emplace(k, std::move(inputs));
                continue;
            }
            const BitInput v = combine(k, inputs, aggregateInputs);
            Memo& done = memo_[k];
            done.value = v;
            done.state = 2;
            stack.pop_back();
            continue;
        }
        // Revisit after the dependencies: combine with the stored inputs.
        auto it = pending_.find(k);
        const BitInput v = combine(k, it->second, aggregateInputs);
        pending_.erase(it);
        Memo& done = memo_[k];
        done.value = v;
        done.state = 2;
        stack.pop_back();
    }
    return memo_[root].value;
}

BitInput SeqGraph::combine(const CellKey& k, const std::vector<ResolvedInput>& inputs, bool aggregateInputs) {
    auto valueOf = [&](const Driver& d) -> BitInput {
        if (d.kind != DriverKind::Cell)
            return resolve(d);
        const Memo& m = memo_[keyFor(d.bit.inst, d.index, d.bit.bit, aggregateInputs)];
        if (m.state != 2) {
            // Back edge: the dependency is still being computed.
            const auto bit = k.bit == kAll || k.bit == kShared ? std::nullopt : std::optional{k.bit};
            loopCuts_.push_back({{d.bit.inst, d.index, d.bit.bit}, {InstanceId{k.inst}, k.cell, bit}});
            return {};
        }
        return m.value;
    };

    const Cell& c = view_.bodyOf(InstanceId{k.inst}).cells[k.cell];
    if (c.kind == CellKind::Not) {
        if (inputs.empty())
            return {};
        BitInput v = valueOf(inputs.front().driver);
        v.directInverted = !v.directInverted; // an inverter keeps a direct connection
        return v;
    }
    if (inputs.size() == 1 && inputs.front().in.forwarded)
        return valueOf(inputs.front().driver);
    std::vector<ConeEntry> acc;
    std::unordered_map<std::uint32_t, std::size_t> where;
    ConeEntry scratch;
    // inputs reading the same interned cone with the same flags (the bits of a
    // wide driver cell feeding one cell evaluated as a whole) add nothing new
    std::unordered_set<std::uint64_t> merged;
    for (const auto& ri : inputs) {
        BitInput v;
        if (ri.shared) {
            const Memo& sm = memo_[CellKey{k.inst, k.cell, kShared}];
            if (sm.state == 2)
                v = sm.value;
        }
        else
            v = valueOf(ri.driver);
        if (!v.isDirect() && v.cone != 0 && v.cone != BitInput::kDirectCone &&
            !merged.insert((static_cast<std::uint64_t>(v.cone) << 8) | ri.in.flags).second)
            continue;
        for (auto e : entries(v, scratch)) {
            e.flags |= ri.in.flags;
            accumulate(acc, e, where);
        }
    }
    BitInput out;
    out.cone = intern(acc);
    return out;
}

BitInput SeqGraph::inputOf(const graph::BitRef& b, std::uint32_t sinkWidth) {
    return resolve(view_.driver(b), sinkWidth > kWideCell);
}

std::unordered_map<std::uint32_t, std::vector<Consumer>>
SeqGraph::consumersOf(const std::vector<std::uint32_t>& wanted) const {
    std::unordered_map<std::uint32_t, std::vector<Consumer>> out;
    if (wanted.empty())
        return out;
    const std::unordered_set<std::uint32_t> set(wanted.begin(), wanted.end());
    for (std::size_t g = 0; g < pins_.size(); ++g) {
        checkpoint();
        for (const Pin pin : {Pin::Data, Pin::Enable, Pin::SyncReset, Pin::AsyncReset}) {
            const auto bits = pinBits(g, pin);
            ConeEntry scratch;
            for (std::uint32_t i = 0; i < bits.size();) {
                checkpoint();
                const BitInput& bi = bits[i];
                // a run of bits with the same set of sources, none direct (the array
                // register of a RAM: millions of bits fed by one wide cell): one pass,
                // the records the bit-by-bit merge below would give
                std::uint32_t end = i + 1;
                if (!bi.isDirect() && bi.cone != BitInput::kDirectCone)
                    while (end < bits.size() && bits[end].cone == bi.cone && !bits[end].isDirect())
                        ++end;
                const std::uint32_t lastBit = end - 1;
                const std::uint32_t first = i;
                i = end;
                for (const auto& e : entries(bi, scratch)) {
                    if (!set.contains(e.node))
                        continue;
                    const bool direct = bi.directNode == e.node;
                    auto& list = out[e.node];
                    if (!direct && !list.empty()) {
                        Consumer& last = list.back();
                        if (last.reg == g && last.pin == pin && !last.direct && last.bitEnd + 1 == first &&
                            last.lo == e.lo && last.hi == e.hi && last.flags == e.flags) {
                            last.bitEnd = lastBit;
                            continue;
                        }
                    }
                    Consumer c;
                    c.reg = g;
                    c.bit = first;
                    c.bitEnd = direct ? first : lastBit;
                    c.pin = pin;
                    c.lo = e.lo;
                    c.hi = e.hi;
                    c.flags = e.flags;
                    c.direct = direct;
                    c.directBit = bi.directBit;
                    list.push_back(c);
                }
            }
        }
    }
    return out;
}

} // namespace opencdc::cdc

namespace opencdc::cdc {

namespace {

using Family = std::vector<std::uint32_t>;

void normalize(Family& f) {
    std::erase(f, SeqGraph::kInfeasible);
    std::ranges::sort(f);
    f.erase(std::unique(f.begin(), f.end()), f.end());
}

} // namespace

std::vector<SeqGraph::Fact> SeqGraph::implied(const BitRef& b, bool value, int depth) const {
    if (depth > 16)
        return {};
    const Driver d = view_.driver(b);
    if (d.kind == DriverKind::Register) {
        const auto g = view_.globalRegister(d.bit.inst, d.index);
        return {Fact{registerNode(g), d.bit.bit - nodes_[g].first.bit, value}};
    }
    if (d.kind != DriverKind::Cell)
        return {};
    const InstanceId inst = d.bit.inst;
    const Cell& c = view_.bodyOf(inst).cells[d.index];
    auto in = [&](std::size_t input, std::uint32_t bit) -> std::optional<BitRef> {
        if (input >= c.inputs.size() || bit >= c.inputs[input].width())
            return std::nullopt;
        return view_.bitOf(inst, c.inputs[input], bit);
    };
    auto constBit = [&](std::size_t input, std::uint32_t bit) -> std::optional<bool> {
        if (input >= c.inputs.size() || bit >= c.inputs[input].width())
            return std::nullopt;
        const auto k = c.inputs[input].bit(bit).asConst();
        if (!k || (*k)[0] == Logic::X || (*k)[0] == Logic::Z)
            return std::nullopt;
        return (*k)[0] == Logic::L1;
    };
    std::vector<Fact> out;
    auto add = [&](std::size_t input, std::uint32_t bit, bool v) {
        if (auto br = in(input, bit)) {
            auto f = implied(*br, v, depth + 1);
            out.insert(out.end(), f.begin(), f.end());
        }
    };
    const std::uint32_t outBit = d.bit.bit; // the cell drives its whole output net
    if (isFixedBooleanGate(inst, c, outBit))
        return {};
    switch (c.kind) {
        case CellKind::Not: add(0, outBit, !value); break;
        case CellKind::LogicNot:
            if (c.inputs.size() == 1 && c.inputs[0].width() == 1)
                add(0, 0, !value);
            break;
        case CellKind::And:
            if (value) {
                add(0, outBit, true);
                add(1, outBit, true);
            }
            break;
        case CellKind::Or:
            if (!value) {
                add(0, outBit, false);
                add(1, outBit, false);
            }
            break;
        case CellKind::LogicAnd:
            if (value)
                for (std::size_t operand = 0; operand < c.inputs.size(); ++operand)
                    if (c.inputs[operand].width() == 1)
                        add(operand, 0, true);
            break;
        case CellKind::LogicOr:
            if (!value)
                for (std::size_t operand = 0; operand < c.inputs.size(); ++operand)
                    if (c.inputs[operand].width() == 1)
                        add(operand, 0, false);
            break;
        case CellKind::ReduceAnd:
            if (value && !c.inputs.empty())
                for (std::uint32_t i = 0; i < c.inputs[0].width(); ++i)
                    add(0, i, true);
            break;
        case CellKind::ReduceOr:
            if (!value && !c.inputs.empty())
                for (std::uint32_t i = 0; i < c.inputs[0].width(); ++i)
                    add(0, i, false);
            break;
        case CellKind::EqWildRight: {
            std::optional<std::pair<std::uint32_t, bool>> remaining;
            for (std::uint32_t bit = 0; bit < c.inputs[1].width(); ++bit) {
                checkpoint();
                const auto right = constantLevels_.value(inst, c.inputs[1], bit);
                if (!right) {
                    if (!value)
                        return {};
                    continue;
                }
                if (!graph::isBinary(*right))
                    continue;
                const auto left = constantLevels_.value(inst, c.inputs[0], bit);
                if (left) {
                    if (!graph::isBinary(*left) || left != right)
                        return {};
                    continue;
                }
                if (value)
                    add(0, bit, *right == Logic::L1);
                else if (remaining)
                    return {};
                else
                    remaining.emplace(bit, *right == Logic::L0);
            }
            // A non-match only fixes a signal when only one bit can differ.
            if (!value && remaining)
                add(0, remaining->first, remaining->second);
            break;
        }
        case CellKind::CaseEq:
        case CellKind::Eq:
        case CellKind::Ne:
            // A match fixes all compared bits. A failed exact match can be
            // caused by X/Z, so it supplies no complementary binary fact.
            if (c.inputs.size() == 2 && c.inputs[0].width() == c.inputs[1].width() &&
                ((c.kind != CellKind::Ne) == value ||
                 (c.kind != CellKind::CaseEq && c.inputs[0].width() == 1)))
                for (std::size_t side = 0; side < 2; ++side) {
                    const auto& k = c.inputs[1 - side];
                    if (!k.isFullyConst())
                        continue;
                    for (std::uint32_t i = 0; i < k.width(); ++i)
                        if (const auto kb = constBit(1 - side, i); kb && !c.inputs[side].bit(i).isFullyConst())
                            add(side, i, (*kb == ((c.kind != CellKind::Ne) == value)));
                    break;
                }
            break;
        case CellKind::Mux: {
            if (const auto selected = selectedMuxArm(d.bit.inst, c)) {
                add(*selected, outBit, value);
                break;
            }
            // Y = S ? B : A; a constant input that differs from `value` fixes S
            const auto a = constBit(0, outBit);
            const auto bb = constBit(1, outBit);
            if (a && *a != value) {
                add(2, 0, true);
                add(1, outBit, value);
            }
            else if (bb && *bb != value) {
                add(2, 0, false);
                add(0, outBit, value);
            }
            break;
        }
        case CellKind::DynSelect:
            if (value || c.indexedReadFill != IndexedReadFill::CastToTwoState)
                if (const auto read = fixedIndexedRead(d.bit.inst, d.index))
                    if (const auto input = read->sourceBit(outBit))
                        add(0, *input, value);
            break;
        case CellKind::DynInsert:
            if (const auto write = fixedIndexedWrite(d.bit.inst, d.index)) {
                const auto replacement = write->sourceBit(outBit);
                add(replacement ? 2 : 0, replacement.value_or(outBit), value);
            }
            else if (!indexedData(d.bit.inst, d.index, outBit).count)
                add(0, outBit, value);
            break;
        default: break;
    }
    return out;
}

bool SeqGraph::atMostOneHot(std::size_t globalReg) const {
    // Registers being checked (a copy from a register that is itself being
    // checked is assumed one-hot: the induction over clock cycles holds when
    // every register on the cycle keeps the property).
    std::vector<std::size_t> active;
    std::function<bool(std::size_t)> regOneHot;
    auto oneHotConst = [](const ConstBits& k) {
        unsigned ones = 0;
        for (const auto b : k.bits()) {
            if (b == Logic::X || b == Logic::Z)
                return false;
            ones += b == Logic::L1 ? 1U : 0U;
        }
        return ones <= 1;
    };
    auto regWidth = [&](std::size_t g) {
        const auto [inst, r] = regLocal_[g];
        return view_.bodyOf(inst).registers[r].q.width();
    };
    // Same clock net and edge: a register sampled in another clock can be
    // caught between two one-hot values (old and new bit both set).
    auto sameClock = [&](std::size_t a, std::size_t b) {
        auto key = [&](std::size_t g) -> std::optional<std::pair<graph::BitRef, Edge>> {
            const auto [inst, r] = regLocal_[g];
            const auto& ck = view_.bodyOf(inst).registers[r].clock;
            const auto bit = view_.bitOf(inst, ck.signal, 0);
            if (!bit)
                return std::nullopt;
            return std::pair{view_.driver(*bit).bit, ck.edge};
        };
        const auto ka = key(a);
        const auto kb = key(b);
        return ka && kb && ka->first == kb->first && ka->second == kb->second;
    };
    regOneHot = [&](std::size_t g) -> bool {
        if (g >= regLocal_.size())
            return false;
        if (std::find(active.begin(), active.end(), g) != active.end())
            return true;
        if (active.size() > 8)
            return false;
        const auto [inst0, r] = regLocal_[g];
        const auto& reg = view_.bodyOf(inst0).registers[r];
        const auto w = reg.q.width();
        if (w < 2)
            return false;
        for (const auto& rs : reg.asyncResets) {
            const auto k = rs.value.asConst();
            if (!k || !oneHotConst(*k))
                return false;
        }
        if (reg.syncReset) {
            const auto k = reg.syncReset->value.asConst();
            if (!k || !oneHotConst(*k))
                return false;
        }
        // the power-up value (declaration initializer; bits without one start at 0)
        {
            unsigned ones = 0;
            for (std::uint32_t i = 0; i < w; ++i) {
                const auto b = view_.bitOf(inst0, reg.q, i);
                if (!b)
                    return false;
                const auto& net = view_.bodyOf(b->inst).net(b->net);
                if (net.init && b->bit < net.init->bits().size() && net.init->bits()[b->bit] == Logic::L1)
                    ++ones;
            }
            if (ones > 1)
                return false;
        }
        active.push_back(g);
        std::function<bool(InstanceId, const SigSpec&, int)> values = [&](InstanceId inst, const SigSpec& sig,
                                                                          int depth) -> bool {
            if (depth > 32 || sig.width() == 0)
                return false;
            const auto sw = sig.width();
            if (const auto k = sig.asConst())
                return oneHotConst(*k);
            // Every bit is a constant 0 or a bit of one register, no register
            // bit used twice: a copy, rotation or shift of a one-hot register.
            {
                std::optional<std::size_t> src;
                std::vector<bool> used;
                bool copy = true;
                for (std::uint32_t i = 0; i < sw && copy; ++i) {
                    const auto b = view_.bitOf(inst, sig, i);
                    if (!b) {
                        copy = graph::DesignView::constBit(sig, i) == Logic::L0;
                        continue;
                    }
                    const Driver d = view_.driver(*b);
                    if (d.kind == DriverKind::Constant) {
                        copy = d.constant == Logic::L0;
                        continue;
                    }
                    if (d.kind != DriverKind::Register) {
                        copy = false;
                        break;
                    }
                    const auto rg = view_.globalRegister(d.bit.inst, d.index);
                    if (src && *src != rg) {
                        copy = false;
                        break;
                    }
                    if (!src) {
                        src = rg;
                        used.assign(regWidth(rg), false);
                    }
                    const auto pos = d.bit.bit - nodes_[rg].first.bit;
                    if (pos >= used.size() || used[pos]) {
                        copy = false;
                        break;
                    }
                    used[pos] = true;
                }
                if (copy)
                    return !src || *src == g || (sameClock(*src, g) && regOneHot(*src));
            }
            // one cell over the whole width
            const auto b0 = view_.bitOf(inst, sig, 0);
            if (!b0)
                return false;
            const Driver d0 = view_.driver(*b0);
            if (d0.kind != DriverKind::Cell)
                return false;
            const Cell& c = view_.bodyOf(d0.bit.inst).cells[d0.index];
            const std::uint32_t off = d0.bit.bit;
            if (off + sw > c.width)
                return false;
            for (std::uint32_t i = 1; i < sw; ++i) {
                const auto bi = view_.bitOf(inst, sig, i);
                if (!bi)
                    return false;
                const Driver di = view_.driver(*bi);
                if (di.kind != DriverKind::Cell || di.bit.inst != d0.bit.inst || di.index != d0.index ||
                    di.bit.bit != off + i)
                    return false;
            }
            switch (c.kind) {
                case CellKind::Mux:
                    return c.inputs.size() == 3 && values(d0.bit.inst, c.inputs[0].extract(off, sw), depth + 1) &&
                           values(d0.bit.inst, c.inputs[1].extract(off, sw), depth + 1);
                case CellKind::Shl:
                case CellKind::Shr:
                    // a one-hot value shifted by any amount (decoder: 1 << idx)
                    return c.inputs.size() == 2 &&
                           values(d0.bit.inst, c.inputs[0], depth + 1);
                case CellKind::Sshr: {
                    // arithmetic shift: sign copies are set only for a set MSB
                    if (c.inputs.size() != 2)
                        return false;
                    const auto& a = c.inputs[0];
                    if (c.isSigned && graph::DesignView::constBit(a, a.width() - 1) != Logic::L0)
                        return false;
                    return values(d0.bit.inst, a, depth + 1);
                }
                case CellKind::DynInsert: {
                    // zeros with one element replaced: x = 0; x[idx] = d
                    if (c.inputs.size() != 3)
                        return false;
                    const auto base = c.inputs[0].asConst();
                    if (!base || !oneHotConst(*base))
                        return false;
                    for (const auto bit : base->bits())
                        if (bit != Logic::L0)
                            return false;
                    return values(d0.bit.inst, c.inputs[2], depth + 1);
                }
                default: return false;
            }
        };
        const bool ok = values(inst0, dataSignal(g), 0);
        active.pop_back();
        return ok;
    };
    return regOneHot(globalReg);
}

std::optional<std::vector<SeqGraph::Fact>> SeqGraph::syncResetFacts(std::size_t globalReg, bool active) const {
    if (globalReg >= regLocal_.size() || pins_[globalReg].srstLen == 0 || pins_[globalReg].syncResetForced)
        return std::nullopt;
    const auto [inst, r] = regLocal_[globalReg];
    const auto& rs = view_.bodyOf(inst).registers[r].syncReset;
    if (!rs)
        return std::nullopt;
    const auto b = view_.bitOf(inst, rs->signal, 0);
    if (!b)
        return std::vector<Fact>{};
    return implied(*b, active == rs->activeHigh);
}

std::optional<std::vector<std::uint32_t>>
SeqGraph::dataAlternatives(std::size_t globalReg, std::uint32_t bit, const FamilyOps& ops, FamilyCache& cache) const {
    if (globalReg >= regLocal_.size() || (neverLoads(globalReg) && !pins_[globalReg].syncResetForced))
        return std::nullopt;
    const auto& data = dataSignal(globalReg);
    // A very wide register is a memory: its write logic is tracked as one unit
    // (as in the cones), so its bits keep the label union instead of being
    // evaluated one by one through the per-bit write cells.
    if (data.width() > kWideCell)
        return std::nullopt;
    const auto root = view_.bitOf(regLocal_[globalReg].first, data, bit);
    if (!root)
        return Family{0};
    return bitAlternatives(*root, ops, cache);
}

std::optional<std::vector<std::uint32_t>> SeqGraph::bitAlternatives(const BitRef& root, const FamilyOps& ops,
                                                                   FamilyCache& cache) const {
    constexpr int kMaxDepth = 48; // logic levels; deeper cones fall back to the label union
    if (cache.used > cache.budget)
        return std::nullopt;
    bool aborted = false;
    auto& memo = cache.cells; // only complete results are stored
    std::unordered_set<CellKey, CellKeyHash> active; // combinational loops

    // any of the members: their labels under the conditions they all share
    auto flatten = [&](const Family& f) {
        std::uint32_t u = SeqGraph::kInfeasible;
        for (const auto id : f)
            u = u == SeqGraph::kInfeasible ? id : ops.either(u, id);
        return u == SeqGraph::kInfeasible ? 0U : u;
    };
    auto prune = [&](Family& f) {
        if (f.size() < 2 || f.size() > 512)
            return;
        ops.keepMaximal(f);
    };
    auto capped = [&](Family f) {
        normalize(f);
        prune(f);
        if (f.size() > kMaxFamily) {
            // first merge the members that share their labels
            std::map<std::uint32_t, std::uint32_t> byLabels;
            for (const auto m : f) {
                auto [it, inserted] = byLabels.emplace(ops.labelsOnly(m), m);
                if (!inserted)
                    it->second = ops.either(it->second, m);
            }
            f.clear();
            for (const auto& [l, m] : byLabels)
                f.push_back(m);
            normalize(f);
        }
        if (f.size() > kMaxFamily)
            f = {flatten(f)};
        if (f.empty())
            f = {0}; // every combination contradicts: unreachable, nothing read
        return f;
    };
    auto cross = [&](const Family& a, const Family& b) {
        Family out;
        out.reserve(a.size() * b.size());
        for (const auto x : a)
            for (const auto y : b)
                out.push_back(ops.unite(x, y));
        return capped(std::move(out));
    };
    auto restrictAll = [&](const Family& f, const std::vector<Fact>& facts) {
        if (facts.empty())
            return f;
        Family out;
        for (const auto m : f)
            out.push_back(ops.restrict(m, facts));
        normalize(out);
        return out; // may be empty: this input is never selected
    };

    // g & x is 0 whenever g is 0, whatever x is (g | x is 1 whenever g is 1): the
    // evaluations are partitioned by the value of a gate input; where the gate
    // decides alone, only the gate is read. The gate is preferably the operand
    // without labels (a select), else one whose value implies facts.
    auto gated = [&](const Family& fa, const std::optional<BitRef>& ra, const Family& fb,
                     const std::optional<BitRef>& rb, bool isAnd) -> Family {
        const bool decides = !isAnd; // 0 decides an and, 1 an or
        auto unlabeled = [&](const Family& f) {
            return std::ranges::all_of(f, [&](std::uint32_t m) { return ops.labelsOnly(m) == 0; });
        };
        auto factsOf = [&](const std::optional<BitRef>& ref, bool v) {
            return ref ? implied(*ref, v) : std::vector<Fact>{};
        };
        if (!ra && !rb)
            return cross(fa, fb);
        bool gateIsA = ra.has_value(); // only one operand is a single bit we can look at
        if (ra && rb) {
            if (unlabeled(fa) != unlabeled(fb))
                gateIsA = unlabeled(fa);
            else
                gateIsA = !(factsOf(ra, decides).empty() && !factsOf(rb, decides).empty());
        }
        const auto& rg = gateIsA ? ra : rb;
        const Family& fg = gateIsA ? fa : fb;
        const Family& fx = gateIsA ? fb : fa;
        const auto gd = factsOf(rg, decides);
        const auto gn = factsOf(rg, !decides);
        if (gd.empty() && gn.empty())
            return cross(fa, fb); // nothing tells the evaluations apart
        Family alt = restrictAll(fg, gd);                   // the gate decides alone
        const Family both = restrictAll(cross(fg, fx), gn); // the other input passes
        alt.insert(alt.end(), both.begin(), both.end());
        return capped(std::move(alt));
    };

    std::function<Family(const BitRef&, int)> ofBit;
    std::function<Family(InstanceId, std::size_t, std::uint32_t, int)> ofCell;
    ofBit = [&](const BitRef& b, int depth) -> Family {
        checkpoint();
        const Driver d = view_.driver(b);
        switch (d.kind) {
            case DriverKind::Register: {
                const auto g = view_.globalRegister(d.bit.inst, d.index);
                if (isFixedRegisterOutput(g, d.bit.bit))
                    return Family{0};
                return ops.leaf(registerNode(g), d.bit.bit - nodes_[g].first.bit);
            }
            case DriverKind::Latch: {
                const auto node = latchNode_.at(view_.globalLatch(d.bit.inst, d.index));
                return ops.leaf(node, d.bit.bit - nodes_[node].first.bit);
            }
            case DriverKind::Cell: return ofCell(d.bit.inst, d.index, d.bit.bit, depth + 1);
            default: return Family{0}; // inputs, black boxes, constants: no labels
        }
    };
    ofCell = [&](InstanceId inst, std::size_t cellIndex, std::uint32_t outBit, int depth) -> Family {
        const Cell& c = view_.bodyOf(inst).cells[cellIndex];
        const bool perBit = isPerBit(c.kind);
        const CellKey key{inst.value, static_cast<std::uint32_t>(cellIndex), perBit ? outBit : kAll};
        if (auto it = memo.find(key); it != memo.end())
            return it->second;
        if (aborted || depth > kMaxDepth || ++cache.used > cache.budget) {
            aborted = true;
            return Family{0};
        }
        if (isFixedBooleanGate(inst, c, outBit)) {
            memo.emplace(key, Family{0});
            return Family{0};
        }
        if (!active.insert(key).second)
            return Family{0}; // loop: already counted by the cone analysis
        auto inputRef = [&](std::size_t input, std::uint32_t b) -> std::optional<BitRef> {
            if (input >= c.inputs.size() || b >= c.inputs[input].width())
                return std::nullopt;
            return view_.bitOf(inst, c.inputs[input], b);
        };
        auto inputBit = [&](std::size_t input, std::uint32_t b) -> Family {
            if (auto br = inputRef(input, b))
                return ofBit(*br, depth);
            return Family{0};
        };
        auto wholeInput = [&](std::size_t input, IndexedSelectorBits selector = {}) {
            std::uint32_t u = 0;
            if (input < c.inputs.size())
                for (std::uint32_t b = 0; b < c.inputs[input].width() && !aborted; ++b)
                    if (!selector.fixes(b))
                        u = ops.unite(u, flatten(inputBit(input, b)));
            return u;
        };
        const auto readAlternatives = [&](InstanceId readInst, std::size_t readIndex, std::uint32_t bit,
                                          bool zeroFallback) -> Family {
            const auto& readCell = view_.bodyOf(readInst).cells[readIndex];
            if (const auto read = fixedIndexedRead(readInst, readIndex)) {
                if (const auto input = read->sourceBit(bit))
                    if (const auto source = view_.bitOf(readInst, readCell.inputs[0], *input))
                        return ofBit(*source, depth);
                return {0};
            }
            const auto data = indexedData(readInst, readIndex, bit);
            if (!data.count)
                return {0};
            if (data.count > cache.budget - cache.used) {
                aborted = true;
                return {};
            }
            cache.used += data.count;
            Family alt;
            std::uint32_t visited = 0;
            forEachIndexedReadRun(readInst, readCell, data,
                                 [&](BitRef first, const Driver&, std::uint32_t start, std::uint32_t last) {
                for (auto pos = std::optional(start); pos && *pos <= last && !aborted; pos = data.atOrAfter(*pos + 1)) {
                    ++visited;
                    const Family e = ofBit({first.inst, first.net, first.bit + (*pos - start)}, depth);
                    alt.insert(alt.end(), e.begin(), e.end());
                    if (alt.size() > 4 * kMaxFamily)
                        alt = capped(std::move(alt));
                }
                return !aborted;
            });
            const auto& domain = indexedDomain(readInst, readIndex);
            if (visited < data.count || zeroFallback ||
                (readCell.usesZeroReadPadding() && indexedDataMayMiss(readInst, readIndex, bit)) ||
                (domain && domain->hasNonBinaryEncoding && readCell.readPadding()))
                alt.push_back(0);
            std::uint32_t address = 0;
            const auto selector = indexedSelector(readInst, readIndex);
            const auto& signal = readCell.inputs[1];
            for (std::uint32_t pos = 0; pos < signal.width() && !aborted; ++pos)
                if (!selector.fixes(pos))
                    if (const auto ref = view_.bitOf(readInst, signal, pos))
                        address = ops.unite(address, flatten(ofBit(*ref, depth)));
            return cross(capped(std::move(alt)), Family{address});
        };
        Family out;
        switch (c.kind) {
            case CellKind::Not: out = inputBit(0, outBit); break;
            case CellKind::ToTwoState: {
                const Driver cast{DriverKind::Cell, {inst, c.output, outBit}, static_cast<std::uint32_t>(cellIndex)};
                const auto choices = constantLevels_.indexedChoices(cast);
                if (!choices || !choices->zeroFallback())
                    out = inputBit(0, outBit);
                else if (!choices->data.count)
                    out = {0};
                else {
                    const auto& read = choices->indexedDriver;
                    out = readAlternatives(read.bit.inst, read.index, read.bit.bit, true);
                }
                break;
            }
            case CellKind::Mux: {
                if (const auto selected = selectedMuxArm(inst, c)) {
                    out = inputBit(*selected, outBit);
                    break;
                }
                if (c.inputs.size() == 3 && outBit < c.inputs[0].width() && outBit < c.inputs[1].width() &&
                    c.inputs[0].bit(outBit) == c.inputs[1].bit(outBit)) {
                    out = inputBit(0, outBit);
                    break;
                }
                // one data input at a time, under the select value that picks it
                const auto sel = inputRef(2, 0);
                Family alt = restrictAll(inputBit(0, outBit), sel ? implied(*sel, false) : std::vector<Fact>{});
                const Family b1 = restrictAll(inputBit(1, outBit), sel ? implied(*sel, true) : std::vector<Fact>{});
                alt.insert(alt.end(), b1.begin(), b1.end());
                out = cross(capped(std::move(alt)), Family{wholeInput(2)});
                break;
            }
            case CellKind::DynSelect: out = readAlternatives(inst, cellIndex, outBit, false); break;
            case CellKind::DynInsert: {
                if (const auto write = fixedIndexedWrite(inst, cellIndex)) {
                    const auto replacement = write->sourceBit(outBit);
                    out = inputBit(replacement ? 2 : 0, replacement.value_or(outBit));
                    break;
                }
                const auto data = indexedData(inst, cellIndex, outBit);
                Family alt;
                if (!data.count || indexedDataMayMiss(inst, cellIndex, outBit))
                    alt = inputBit(0, outBit);
                for (auto bit = data.atOrAfter(0); bit && !aborted; bit = data.atOrAfter(*bit + 1)) {
                    const Family e = inputBit(2, *bit);
                    alt.insert(alt.end(), e.begin(), e.end());
                    if (alt.size() > 4 * kMaxFamily)
                        alt = capped(std::move(alt));
                }
                out = data.count ? cross(capped(std::move(alt)), Family{wholeInput(1, indexedSelector(inst, cellIndex))})
                                 : std::move(alt);
                break;
            }
            case CellKind::And:
            case CellKind::Or:
            case CellKind::LogicAnd:
            case CellKind::LogicOr: {
                // g & x is 0 whenever g is 0, whatever x is (and g | x is 1 whenever g is 1):
                // the evaluations where one input decides the output read only that input
                const bool logic = c.kind == CellKind::LogicAnd || c.kind == CellKind::LogicOr;
                if (c.inputs.size() != 2 || (logic && (c.inputs[0].width() != 1 || c.inputs[1].width() != 1))) {
                    out = {0};
                    for (const auto& ci : cellInputs(inst, cellIndex, outBit))
                        out = cross(out, ofBit(ci.bit, depth));
                    break;
                }
                const std::uint32_t ib = logic ? 0 : outBit;
                const bool isAnd = c.kind == CellKind::And || c.kind == CellKind::LogicAnd;
                out = gated(inputBit(0, ib), inputRef(0, ib), inputBit(1, ib), inputRef(1, ib), isAnd);
                break;
            }
            case CellKind::ReduceOr:
            case CellKind::ReduceAnd: {
                // a chain of two-input ors (ands) over the bits
                if (c.inputs.empty() || c.inputs[0].width() == 0) {
                    out = {0};
                    break;
                }
                const bool isAnd = c.kind == CellKind::ReduceAnd;
                Family acc = inputBit(0, 0);
                for (std::uint32_t b = 1; b < c.inputs[0].width() && !aborted; ++b)
                    acc = gated(inputBit(0, b), inputRef(0, b), acc, std::nullopt, isAnd);
                out = std::move(acc);
                break;
            }
            default: {
                out = {0};
                for (const auto& ci : cellInputs(inst, cellIndex, outBit)) {
                    if (aborted)
                        break;
                    out = cross(out, ofBit(ci.bit, depth));
                }
                break;
            }
        }
        active.erase(key);
        if (!aborted)
            memo.emplace(key, out);
        return out;
    };

    Family f = ofBit(root, 0);
    if (aborted)
        return std::nullopt;
    return capped(std::move(f));
}

} // namespace opencdc::cdc
