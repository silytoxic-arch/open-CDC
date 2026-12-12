// Stage-5 CDC analysis passes: reset synchronizers, protocol synchronizers
// (toggle, Gray, handshake, asynchronous FIFO), reconvergence and the other
// structural facts the stage-5 rules judge. See docs/architecture.md §6/§7.

#include "cdc/AnalyzerState.h"
#include "cdc/ConsumerBitIndex.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <map>
#include <ranges>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace opencdc::cdc::detail {

using clock::ClockEdge;
using clock::ClockRelation;
using graph::BitRef;
using graph::DriverKind;
using namespace opencdc::ir;

namespace {

constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);
constexpr std::size_t kMaxListed = 16; ///< related paths listed per finding (the total is counted)

bool isChain(const CdcPath& p) {
    const auto t = p.syncType;
    return t == SyncType::TwoFlop || t == SyncType::ThreeFlop || t == SyncType::MultiFlop || t == SyncType::Toggle ||
           t == SyncType::Gray || (t == SyncType::SingleFlop && p.syncStatus == SyncStatus::NecessaryConditionsVerified);
}

std::vector<std::uint32_t> sourceNodes(const SeqGraph& sg, std::span<const BitInput> bits) {
    std::vector<std::uint32_t> v;
    ConeEntry scratch;
    for (const auto& bi : bits)
        for (const auto& e : sg.entries(bi, scratch))
            v.push_back(e.node);
    std::ranges::sort(v);
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

bool coneContains(const SeqGraph& sg, std::span<const BitInput> bits, std::uint32_t node) {
    ConeEntry scratch;
    for (const auto& bi : bits)
        for (const auto& e : sg.entries(bi, scratch))
            if (e.node == node)
                return true;
    return false;
}

std::optional<Logic> constantBit(const SigSpec& sig, std::uint32_t index) {
    std::uint32_t pos = 0;
    for (const auto& c : sig.chunks()) {
        if (index < pos + c.width)
            return c.isConst() ? std::optional<Logic>(c.constant[index - pos]) : std::nullopt;
        pos += c.width;
    }
    return std::nullopt;
}

/// Constant value of a bit, propagated through simple logic (Verilog width
/// extension turns `a + (x & ~y)` into a wide AND whose upper bits are 0).
std::optional<Logic> constValue(const graph::DesignView& view, const BitRef& b, int depth = 0) {
    const auto d = view.driver(b);
    if (d.kind == DriverKind::Constant)
        return d.constant == Logic::L0 || d.constant == Logic::L1 ? std::optional<Logic>(d.constant) : std::nullopt;
    if (d.kind != DriverKind::Cell || depth > 8)
        return std::nullopt;
    const Cell& c = view.bodyOf(d.bit.inst).cells[d.index];
    const std::uint32_t ob = d.bit.bit;
    auto in = [&](std::size_t k) -> std::optional<Logic> {
        if (k >= c.inputs.size() || ob >= c.inputs[k].width())
            return std::nullopt;
        if (auto v = constantBit(c.inputs[k], ob))
            return *v == Logic::L0 || *v == Logic::L1 ? v : std::nullopt;
        auto bit = view.bitOf(d.bit.inst, c.inputs[k], ob);
        return bit ? constValue(view, *bit, depth + 1) : std::nullopt;
    };
    auto inv = [](std::optional<Logic> v) -> std::optional<Logic> {
        if (!v)
            return std::nullopt;
        return *v == Logic::L0 ? Logic::L1 : Logic::L0;
    };
    // Truth value of a whole input (logical operators).
    auto truth = [&](std::size_t k) -> std::optional<bool> {
        if (k >= c.inputs.size() || c.inputs[k].width() > 64)
            return std::nullopt;
        bool unknown = false;
        for (std::uint32_t i = 0; i < c.inputs[k].width(); ++i) {
            std::optional<Logic> v = constantBit(c.inputs[k], i);
            if (!v) {
                auto bit = view.bitOf(d.bit.inst, c.inputs[k], i);
                v = bit ? constValue(view, *bit, depth + 1) : std::nullopt;
            }
            if (v == Logic::L1)
                return true;
            if (v != Logic::L0)
                unknown = true;
        }
        return unknown ? std::nullopt : std::optional<bool>(false);
    };
    auto boolean = [&](std::optional<bool> v) -> std::optional<Logic> {
        if (!v || ob > 0)
            return ob > 0 ? std::optional<Logic>(Logic::L0) : std::nullopt;
        return *v ? Logic::L1 : Logic::L0;
    };
    switch (c.kind) {
        case CellKind::LogicNot: {
            const auto t = truth(0);
            return boolean(t ? std::optional<bool>(!*t) : std::nullopt);
        }
        case CellKind::LogicAnd: {
            const auto a = truth(0), b2 = truth(1);
            if (a == false || b2 == false)
                return boolean(false);
            return boolean(a == true && b2 == true ? std::optional<bool>(true) : std::nullopt);
        }
        case CellKind::LogicOr: {
            const auto a = truth(0), b2 = truth(1);
            if (a == true || b2 == true)
                return boolean(true);
            return boolean(a == false && b2 == false ? std::optional<bool>(false) : std::nullopt);
        }
        case CellKind::Not: return inv(in(0));
        case CellKind::And: {
            const auto a = in(0), b2 = in(1);
            if (a == Logic::L0 || b2 == Logic::L0)
                return Logic::L0;
            if (a == Logic::L1 && b2 == Logic::L1)
                return Logic::L1;
            return std::nullopt;
        }
        case CellKind::Or: {
            const auto a = in(0), b2 = in(1);
            if (a == Logic::L1 || b2 == Logic::L1)
                return Logic::L1;
            if (a == Logic::L0 && b2 == Logic::L0)
                return Logic::L0;
            return std::nullopt;
        }
        default: return std::nullopt;
    }
}

// ----------------------------------------------------------------------
// XOR-tree tracer (Gray encoders, toggle flops)
// ----------------------------------------------------------------------

/// A bit driven by something other than XOR/XNOR/NOT, a constant shift or a
/// mux with a constant arm: identified by its driver.
struct Leaf {
    DriverKind kind = DriverKind::Undriven;
    std::uint32_t inst = 0;
    std::uint32_t net = 0;
    std::uint32_t bit = 0;
    std::uint32_t index = 0; ///< register / cell index in the body of `inst`
    friend bool operator==(const Leaf& a, const Leaf& b) {
        return a.kind == b.kind && a.inst == b.inst && a.net == b.net && a.bit == b.bit;
    }
    [[nodiscard]] bool sameEntity(const Leaf& o) const { return kind == o.kind && inst == o.inst && net == o.net; }
};

class XorTracer {
public:
    explicit XorTracer(const graph::DesignView& view) : view_(view) {}

    /// XOR leaves of a bit (an even number of occurrences cancels out).
    /// `hold`: the Q bit of the register whose D is traced; a mux arm that
    /// holds it (enable not extracted as a pin) is skipped like a constant arm.
    std::vector<Leaf> leaves(const BitRef& b, std::optional<Leaf> hold = std::nullopt) {
        hold_ = hold;
        memo_.clear();
        auto r = collect(b, 0);
        hold_.reset();
        // A held value (only constants and the register itself, no XOR/NOT
        // of it) does not change: no leaves, in particular not a toggle.
        if (r.kind != Kind::Value)
            return {};
        return std::move(r.leaves);
    }

    /// Leaf of a bit through wires only (no logic).
    Leaf leafOf(const BitRef& b) const { return toLeaf(view_.driver(b)); }

private:
    enum class Kind : std::uint8_t { Value, Const, Hold };
    struct Result {
        Kind kind = Kind::Value;
        std::vector<Leaf> leaves; ///< Hold: {held bit}; Const: empty
        [[nodiscard]] bool passive() const { return kind != Kind::Value; }
    };

    static Leaf toLeaf(const graph::Driver& d) {
        return Leaf{d.kind, d.bit.inst.value, d.bit.net.value, d.bit.bit, d.index};
    }

    static void toggle(std::vector<Leaf>& out, const Leaf& l) {
        if (auto it = std::ranges::find(out, l); it != out.end())
            out.erase(it);
        else
            out.push_back(l);
    }

    static bool sameSet(const std::vector<Leaf>& a, const std::vector<Leaf>& b) {
        return a.size() == b.size() &&
               std::ranges::all_of(a, [&](const Leaf& l) { return std::ranges::find(b, l) != b.end(); });
    }

    Result collect(const BitRef& b, int depth) {
        if (auto it = memo_.find(b); it != memo_.end())
            return it->second;
        Result r = compute(b, depth);
        memo_.emplace(b, r);
        return r;
    }

    Result compute(const BitRef& b, int depth) {
        const auto d = view_.driver(b);
        if (d.kind == DriverKind::Constant || d.kind == DriverKind::Undriven)
            return {Kind::Const, {}};
        const Leaf self = toLeaf(d);
        if (hold_ && self == *hold_)
            return {Kind::Hold, {self}};
        if (d.kind != DriverKind::Cell || depth > 48)
            return {Kind::Value, {self}};
        const auto inst = d.bit.inst;
        const Cell& c = view_.bodyOf(inst).cells[d.index];
        const std::uint32_t ob = d.bit.bit;
        auto arm = [&](std::size_t input, std::uint32_t i) -> Result {
            if (input >= c.inputs.size() || i >= c.inputs[input].width())
                return {Kind::Const, {}};
            if (constantBit(c.inputs[input], i))
                return {Kind::Const, {}};
            auto bit = view_.bitOf(inst, c.inputs[input], i);
            return bit ? collect(*bit, depth + 1) : Result{Kind::Const, {}};
        };
        switch (c.kind) {
            case CellKind::Xor:
            case CellKind::Xnor: {
                const Result x = arm(0, ob), y = arm(1, ob);
                Result out{Kind::Value, {}};
                for (const auto& l : x.leaves)
                    toggle(out.leaves, l);
                for (const auto& l : y.leaves)
                    toggle(out.leaves, l);
                if (x.kind == Kind::Const && y.kind == Kind::Const)
                    out.kind = Kind::Const;
                return out;
            }
            case CellKind::Not: {
                Result x = arm(0, ob);
                if (x.kind == Kind::Hold)
                    x.kind = Kind::Value; // the inverted current value changes it
                return x;
            }
            case CellKind::Shr:
            case CellKind::Shl:
            case CellKind::Sshr: {
                const auto amount = c.inputs.size() > 1 ? c.inputs[1].asConst() : std::nullopt;
                const auto kv = amount ? amount->toUint() : std::nullopt;
                if (!kv)
                    break;
                const std::uint64_t k = *kv;
                const std::uint32_t w = c.inputs[0].width();
                if (c.kind == CellKind::Shl)
                    return ob >= k ? arm(0, static_cast<std::uint32_t>(ob - k)) : Result{Kind::Const, {}};
                if (ob + k < w)
                    return arm(0, static_cast<std::uint32_t>(ob + k));
                if (c.kind == CellKind::Sshr && w > 0)
                    return arm(0, w - 1);
                return {Kind::Const, {}};
            }
            case CellKind::Mux: {
                // Constant select: only one arm matters.
                if (c.inputs.size() > 2) {
                    std::optional<Logic> sel = constantBit(c.inputs[2], 0);
                    if (!sel) {
                        auto sb = view_.bitOf(inst, c.inputs[2], 0);
                        sel = sb ? constValue(view_, *sb) : std::nullopt;
                    }
                    if (sel == Logic::L0)
                        return arm(0, ob);
                    if (sel == Logic::L1)
                        return arm(1, ob);
                }
                // A constant arm (clear/preset) or a hold arm brings no new
                // value: follow the other arm; equal arms merge.
                const Result a = arm(0, ob), bb = arm(1, ob);
                if (a.passive() && bb.passive())
                    return a.kind == Kind::Hold ? a : bb;
                if (a.passive())
                    return bb;
                if (bb.passive())
                    return a;
                if (sameSet(a.leaves, bb.leaves))
                    return a;
                break;
            }
            default: break;
        }
        return {Kind::Value, {self}};
    }

    const graph::DesignView& view_;
    std::optional<Leaf> hold_;
    std::unordered_map<BitRef, Result, graph::BitRefHash> memo_;
};

/// True if every bit of `sig` above bit 0 is 0 (an increment of at most one).
bool atMostOne(const graph::DesignView& view, InstanceId inst, const SigSpec& sig) {
    for (std::uint32_t i = 1; i < sig.width(); ++i) {
        auto v = constantBit(sig, i);
        if (!v) {
            auto bit = view.bitOf(inst, sig, i);
            v = bit ? constValue(view, *bit) : std::nullopt;
        }
        if (!v || *v != Logic::L0)
            return false;
    }
    return sig.width() > 0;
}

// ----------------------------------------------------------------------
// Reset synchronizers
// ----------------------------------------------------------------------

class ResetConsumerLookup {
public:
    explicit ResetConsumerLookup(State& state) : state_(state) {}
    void forEach(std::size_t reg, std::uint32_t bit, const auto& visitor) {
        const auto& list = state_.consumersOf(reg);
        const auto width = state_.sg.nodes()[reg].width;
        if (width < 2 || list.size() < 64) {
            ConsumerBitIndex(list, 1, state_.cancel).forEach(bit, visitor);
            return;
        }
        auto [found, inserted] = indexes_.try_emplace(reg, list, width, state_.cancel);
        found->second.forEach(bit, visitor);
    }
private:
    State& state_;
    std::unordered_map<std::size_t, ConsumerBitIndex> indexes_;
};

struct ResetWalk {
    std::vector<StageRef> stages;
    std::vector<std::size_t> others; ///< per stage: readers other than the next stage
    std::vector<bool> restrictedOthers; ///< another clock/edge or combinational asynchronous-reset wiring
    std::vector<std::uint32_t> arst; ///< asynchronous reset sources of the first stage
    bool done = false;
    bool equivalentSynchronousControl = false;
    std::optional<StageRef> uncheckedContinuation;
};

enum class ResetCheck { Verified, Unverified, Failed }; ///< strongest result last

ResetCheck sameResetAssertion(const State& st, std::size_t first, std::size_t next) {
    if (first == next)
        return ResetCheck::Verified;
    const auto [ai, ar] = st.sg.localRegister(first);
    const auto [bi, br] = st.sg.localRegister(next);
    const auto& a = st.view.bodyOf(ai).registers[ar].asyncResets;
    const auto& b = st.view.bodyOf(bi).registers[br].asyncResets;
    const auto aPins = st.sg.pinBits(first, Pin::AsyncReset);
    const auto bPins = st.sg.pinBits(next, Pin::AsyncReset);
    const auto activeIndices = [](std::span<const BitInput> pins) {
        return std::views::iota(std::size_t{0}, pins.size()) |
               std::views::filter([pins](std::size_t index) { return !pins[index].inactiveAsyncReset; });
    };
    auto aActive = activeIndices(aPins);
    auto bActive = activeIndices(bPins);
    const auto activeCount = std::ranges::distance(aActive);
    if (activeCount == 0 || activeCount != std::ranges::distance(bActive))
        return ResetCheck::Unverified;

    ResetCheck result = ResetCheck::Verified;
    const ResetCheck oppositePolarity = activeCount == 1 ? ResetCheck::Failed : ResetCheck::Unverified;
    auto other = bActive.begin();
    for (const std::size_t i : aActive) {
        const std::size_t j = *other++;
        if (aPins[i].isDirect() && bPins[j].isDirect()) {
            if (aPins[i].directNode != bPins[j].directNode || aPins[i].directBit != bPins[j].directBit) {
                result = ResetCheck::Unverified;
                continue;
            }
            const bool aActiveHigh = a[i].effectiveActiveHigh() != aPins[i].directInverted;
            const bool bActiveHigh = b[j].effectiveActiveHigh() != bPins[j].directInverted;
            if (aActiveHigh != bActiveHigh)
                return oppositePolarity;
            if (a[i].effectiveNonBinaryActive() != b[j].effectiveNonBinaryActive())
                result = ResetCheck::Unverified;
            continue;
        }
        const auto aBit = st.view.bitOf(ai, a[i].effectiveSignal(), 0);
        const auto bBit = st.view.bitOf(bi, b[j].effectiveSignal(), 0);
        if (aBit && bBit) {
            const auto aDriver = st.view.driver(*aBit);
            const auto bDriver = st.view.driver(*bBit);
            if (aDriver.kind == DriverKind::Cell && bDriver.kind == DriverKind::Cell && aDriver.bit == bDriver.bit) {
                if (a[i].effectiveActiveHigh() != b[j].effectiveActiveHigh())
                    return oppositePolarity;
                if (a[i].effectiveNonBinaryActive() != b[j].effectiveNonBinaryActive())
                    result = ResetCheck::Unverified;
                continue;
            }
        }
        result = ResetCheck::Unverified;
    }
    return result;
}

std::optional<Logic> knownResetValue(const graph::DesignView& view, InstanceId inst, const SigSpec& signal,
                                     std::uint32_t bit) {
    if (const auto literal = constantBit(signal, bit))
        return *literal == Logic::L0 || *literal == Logic::L1 ? literal : std::nullopt;
    const auto ref = view.bitOf(inst, signal, bit);
    return ref ? constValue(view, *ref) : std::nullopt;
}

ResetCheck resetReleaseSequence(const State& st, std::span<const StageRef> stages) {
    std::optional<Logic> released;
    ResetCheck result = ResetCheck::Verified;
    for (std::size_t i = 0; i < stages.size(); ++i) {
        const auto [reg, bit] = stages[i];
        const auto [inst, local] = st.sg.localRegister(reg);
        const auto& flop = st.view.bodyOf(inst).registers[local];
        if (i == 0)
            released = knownResetValue(st.view, inst, flop.d, bit);
        else if (released && st.sg.pinBits(reg, Pin::Data)[bit].directInverted)
            released = *released == Logic::L1 ? Logic::L0 : Logic::L1;

        const auto resetPins = st.sg.pinBits(reg, Pin::AsyncReset);
        for (std::size_t index = 0; index < resetPins.size(); ++index) {
            if (resetPins[index].inactiveAsyncReset)
                continue;
            const auto& reset = flop.asyncResets[index];
            const auto asserted = knownResetValue(st.view, inst, reset.value, bit);
            if (asserted && released) {
                if (asserted == released)
                    return ResetCheck::Failed;
            }
            else
                result = ResetCheck::Unverified;
        }
    }
    return result;
}

// Facts are shared across bit-level chains and the whole-word equivalence
// check. Wide synchronous controls must not be re-expanded for every bit.
class ResetControlFacts {
public:
    explicit ResetControlFacts(const State& state) : state_(state) {}
    const std::set<SeqGraph::Fact>& forRegister(std::size_t reg) {
        auto [found, inserted] = facts_.try_emplace(reg);
        if (inserted) {
            const auto [inst, local] = state_.sg.localRegister(reg);
            const auto& flop = state_.view.bodyOf(inst).registers[local];
            if (flop.syncReset)
                if (const auto control = state_.view.bitOf(inst, flop.syncReset->effectiveSignal(), 0)) {
                    const auto values = state_.sg.implied(*control, flop.syncReset->effectiveActiveHigh());
                    found->second.insert(values.begin(), values.end());
                }
            state_.checkpoint();
        }
        return found->second;
    }
private:
    const State& state_;
    std::unordered_map<std::size_t, std::set<SeqGraph::Fact>> facts_;
};

// A synchronous load is stripped from the data pin in the IR. It must not
// independently load the released value before the upstream stage arrives.
std::optional<ResetCheck> resetSynchronousLoads(const State& st, std::span<const StageRef> stages,
                                                   ResetControlFacts& controlFacts) {
    std::optional<ResetCheck> result;
    for (const auto& [reg, bit] : stages) {
        const auto [inst, local] = st.sg.localRegister(reg);
        const auto& flop = st.view.bodyOf(inst).registers[local];
        if (!flop.syncReset || st.sg.pinBits(reg, Pin::SyncReset).empty())
            continue;
        if (!result)
            result = ResetCheck::Verified;
        const auto& load = flop.syncReset->value;
        const auto loadBit = st.view.bitOf(inst, load, bit);
        const auto sameDriver = [&](const SigSpec& signal) {
            const auto other = st.view.bitOf(inst, signal, bit);
            if (!loadBit || !other)
                return false;
            const auto a = st.view.driver(*loadBit);
            const auto b = st.view.driver(*other);
            return (a.kind == DriverKind::Register || a.kind == DriverKind::Cell ||
                    a.kind == DriverKind::PrimaryInput) && a.kind == b.kind && a.bit == b.bit;
        };
        if (sameDriver(flop.q) || sameDriver(st.sg.dataSignal(reg)))
            continue;
        const auto loaded = knownResetValue(st.view, inst, load, bit);
        ResetCheck check = ResetCheck::Verified;
        bool activeReset = false;
        const auto pins = st.sg.pinBits(reg, Pin::AsyncReset);
        for (std::size_t i = 0; i < pins.size(); ++i) {
            if (pins[i].inactiveAsyncReset)
                continue;
            activeReset = true;
            const auto asserted = knownResetValue(st.view, inst, flop.asyncResets[i].value, bit);
            if (loaded && asserted && loaded == asserted)
                continue; // can only hold reset asserted longer
            if (!loaded || !asserted) {
                check = std::max(check, ResetCheck::Unverified);
                continue;
            }
            // A set/clear selected only when the preceding stage already has
            // that value is equivalent to sampling the normal data input.
            const auto data = st.sg.pinBits(reg, Pin::Data)[bit];
            const auto& facts = controlFacts.forRegister(reg);
            const SeqGraph::Fact required{data.directNode, data.directBit,
                                         (*loaded == Logic::L1) != data.directInverted};
            if (!data.isDirect() || !facts.contains(required))
                check = ResetCheck::Failed;
        }
        if (!activeReset)
            check = std::max(check, ResetCheck::Unverified);
        result = std::max(*result, check);
    }
    return result;
}

// A shared synchronous-control pin affects the whole register word. Ignore
// its extra fanout only if every loaded bit equals the normal data when active.
bool equivalentSynchronousLoad(const State& st, std::size_t reg, ResetControlFacts& controlFacts) {
    const auto [inst, local] = st.sg.localRegister(reg);
    const auto& flop = st.view.bodyOf(inst).registers[local];
    if (!flop.syncReset || st.sg.pinBits(reg, Pin::SyncReset).empty())
        return false;
    const auto& facts = controlFacts.forRegister(reg);
    const auto data = st.sg.pinBits(reg, Pin::Data);
    for (std::uint32_t bit = 0; bit < data.size(); ++bit) {
        if (bit % 256 == 0)
            st.checkpoint();
        const auto load = st.view.bitOf(inst, flop.syncReset->value, bit);
        const auto normal = st.view.bitOf(inst, st.sg.dataSignal(reg), bit);
        if (load && normal) {
            const auto a = st.view.driver(*load);
            const auto b = st.view.driver(*normal);
            if ((a.kind == DriverKind::Register || a.kind == DriverKind::Cell ||
                 a.kind == DriverKind::PrimaryInput) && a.kind == b.kind && a.bit == b.bit)
                continue;
        }
        const auto value = knownResetValue(st.view, inst, flop.syncReset->value, bit);
        if (!value || !data[bit].isDirect() ||
            !facts.contains({data[bit].directNode, data[bit].directBit,
                             (*value == Logic::L1) != data[bit].directInverted}))
            return false;
    }
    return !data.empty();
}

void recordResetCheck(ResetChain& chain, const char* text, ResetCheck result) {
    if (result == ResetCheck::Unverified)
        chain.unverified.emplace_back(text);
    else
        chain.conditions.push_back({text, result == ResetCheck::Verified});
}

ResetChain describeResetChain(const State& st, std::span<const StageRef> stages,
                              std::size_t protectedRegisters, bool middleFanout, ResetCheck release,
                              ResetControlFacts& controlFacts) {
    ResetChain rc;
    rc.stages.assign(stages.begin(), stages.end());
    rc.protectedRegisters = protectedRegisters;
    rc.conditions.push_back({"the first stage has no data-domain source", true});
    ResetCheck commonReset = ResetCheck::Verified;
    for (const auto& stage : stages)
        commonReset = std::max(commonReset, sameResetAssertion(st, stages.front().first, stage.first));
    recordResetCheck(rc, "all stages share the same asynchronous reset assertion", commonReset);
    recordResetCheck(rc, "each stage's asynchronous reset value differs from its released value", release);
    if (const auto loads = resetSynchronousLoads(st, stages, controlFacts))
        recordResetCheck(rc, "synchronous stage loads cannot release reset ahead of the data chain", *loads);
    rc.conditions.push_back({"at least " + std::to_string(st.opt.minSyncStages) + " stages (found " +
                                 std::to_string(stages.size()) + ")",
                             stages.size() >= st.opt.minSyncStages});
    rc.conditions.push_back({"internal readers before the last stage have at least " +
                                 std::to_string(std::max(2U, st.opt.minSyncStages)) +
                                 " samples, matching clock/edge and direct reset wiring", !middleFanout});
    rc.conditions.push_back({"all stages are clocked by the same clock and edge", true});
    return rc;
}

ResetCheck resetCheck(const ResetChain& chain) {
    if (!chain.ok())
        return ResetCheck::Failed;
    return chain.unverified.empty() ? ResetCheck::Verified : ResetCheck::Unverified;
}

} // namespace

ResetChain describeResetOutputCandidate(const State& st, const ResetOutputCandidate& candidate) {
    const StageRef stage{candidate.reg, candidate.bit};
    const std::span<const StageRef> stages{&stage, 1};
    ResetControlFacts facts(st);
    return describeResetChain(st, stages, 0, false,
                              candidate.releaseUnverified ? ResetCheck::Unverified : ResetCheck::Verified, facts);
}

void findResetSynchronizers(State& st) {
    const auto& sg = st.sg;
    ResetConsumerLookup consumers(st);
    ResetControlFacts controlFacts(st);
    std::unordered_map<std::size_t, bool> equivalentLoads;
    const auto equivalentLoad = [&](std::size_t reg) {
        auto [found, inserted] = equivalentLoads.try_emplace(reg, false);
        if (inserted)
            found->second = equivalentSynchronousLoad(st, reg, controlFacts);
        return found->second;
    };
    std::vector<ResetWalk> walks;
    for (std::size_t g = 0; g < st.view.registerCount(); ++g) {
        st.checkpoint();
        if (st.domain[g].empty() || sg.pinBits(g, Pin::AsyncReset).empty())
            continue;
        if (!sg.pinBits(g, Pin::Enable).empty() || !sg.pinBits(g, Pin::SyncReset).empty())
            continue;
        const auto data = sg.pinBits(g, Pin::Data);
        for (std::uint32_t i = 0; i < data.size(); ++i)
            if (data[i].cone == 0 && !data[i].isDirect()) {
                ResetWalk w;
                w.stages.emplace_back(g, i);
                w.arst = sourceNodes(sg, sg.pinBits(g, Pin::AsyncReset));
                walks.push_back(std::move(w));
            }
    }
    if (walks.empty())
        return;

    for (std::uint32_t depth = 0; depth < kMaxResetStages; ++depth) {
        std::vector<std::uint32_t> level;
        for (const auto& w : walks)
            if (!w.done)
                level.push_back(SeqGraph::registerNode(w.stages.back().first));
        if (level.empty())
            break;
        std::ranges::sort(level);
        level.erase(std::unique(level.begin(), level.end()), level.end());
        st.queryConsumers(level);
        for (auto& w : walks) {
            st.checkpoint();
            if (w.done)
                continue;
            const auto [curReg, curBit] = w.stages.back();
            const Consumer* next = nullptr;
            std::size_t others = 0;
            bool restrictedOthers = false;
            consumers.forEach(curReg, curBit, [&](const Consumer& c) {
                const bool link = c.pin == Pin::Data && c.direct && c.directBit == curBit &&
                                  st.domain[c.reg] == st.domain[curReg] && !(c.reg == curReg && c.bit == curBit) &&
                                  std::ranges::none_of(w.stages, [&](const StageRef& s) {
                                      return s.first == c.reg && s.second == c.bit;
                                  }) &&
                                  sg.pinBits(c.reg, Pin::Enable).empty() &&
                                  sourceNodes(sg, sg.pinBits(c.reg, Pin::AsyncReset)) == w.arst;
                if (link && !next)
                    next = &c;
                else {
                    // SeqGraph visits a register's Data before SyncReset. Only
                    // the selected continuation can use this equivalence.
                    if (c.pin == Pin::SyncReset && next && c.reg == next->reg && equivalentLoad(c.reg)) {
                        w.equivalentSynchronousControl = true;
                        return true;
                    }
                    others += c.bitEnd - c.bit + 1;
                    restrictedOthers |= st.domain[c.reg] != st.domain[curReg] ||
                                        (c.pin == Pin::AsyncReset && !c.direct);
                }
                return true;
            });
            w.others.push_back(others);
            w.restrictedOthers.push_back(restrictedOthers);
            if (!next || w.stages.size() >= kMaxResetStages) {
                if (next)
                    w.uncheckedContinuation = StageRef{next->reg, next->bit};
                w.done = true;
                continue;
            }
            w.stages.emplace_back(next->reg, next->bit);
        }
    }

    // Readers of the last stages: registers whose asynchronous reset they drive.
    std::vector<std::uint32_t> lasts;
    for (const auto& w : walks)
        lasts.push_back(SeqGraph::registerNode(w.stages.back().first));
    std::ranges::sort(lasts);
    lasts.erase(std::unique(lasts.begin(), lasts.end()), lasts.end());
    st.queryConsumers(lasts);

    for (auto& w : walks) {
        st.checkpoint();
        const auto [lastReg, lastBit] = w.stages.back();
        std::set<std::size_t> protectedRegs;
        consumers.forEach(lastReg, lastBit, [&](const Consumer& c) {
            if (c.pin == Pin::AsyncReset)
                protectedRegs.insert(c.reg);
            return true;
        });
        const bool needsOutputReader = w.stages.size() < 2 && protectedRegs.empty();
        const auto release = resetReleaseSequence(st, w.stages);
        // A constant stage that changes value on release may expose an unsafe
        // single-sample reset at a top-level port. Check its reader later.
        if (needsOutputReader) {
            if (release != ResetCheck::Failed)
                st.resetOutputCandidates.push_back({w.stages.front().first, w.stages.front().second,
                                                    release == ResetCheck::Unverified});
            continue;
        }
        if (protectedRegs.empty() && release == ResetCheck::Failed) {
            // Disabling a data pipeline can leave a constant seed equal to its
            // reset value. Its flops still belong to the ordinary reset group.
            const auto [firstReg, firstBit] = w.stages.front();
            const auto seed = st.pinBit(firstReg, Pin::Data, firstBit);
            const auto resetPins = sg.pinBits(firstReg, Pin::AsyncReset);
            if (seed && sg.isMaskedGate(*seed) &&
                std::ranges::count(resetPins, false, &BitInput::inactiveAsyncReset) == 1 &&
                resetReleaseSequence(st, std::span{w.stages}.first(1)) == ResetCheck::Failed)
                continue;
        }
        bool middleFanout = false;
        for (std::size_t s = 0; s + 1 < w.stages.size(); ++s)
            if (s < w.others.size() && w.others[s] > 0 &&
                (s + 1 < std::max(2U, st.opt.minSyncStages) || w.restrictedOthers[s]))
                middleFanout = true;
        ResetChain rc = describeResetChain(st, w.stages, protectedRegs.size(), middleFanout, release, controlFacts);
        if (w.uncheckedContinuation)
            rc.unverified.push_back("reset chain recognition reached its " + std::to_string(kMaxResetStages) +
                "-stage limit after '" + st.stageName(lastReg, lastBit) + "'; continuation '" +
                st.stageName(w.uncheckedContinuation->first, w.uncheckedContinuation->second) + "' was not checked");
        if (w.equivalentSynchronousControl) {
            for (auto& condition : rc.conditions)
                if (condition.text.starts_with("internal readers before the last stage"))
                    condition.text += " (excluding equivalent next-stage synchronous controls)";
        }
        // Keep a bounded set of exact reader examples. A bit hull alone is
        // insufficient evidence for a particular packed stage.
        bool omitted = false;
        for (std::size_t sample = 0; sample + 1 < w.stages.size() && !omitted; ++sample) {
            const auto [reg, bit] = w.stages[sample];
            const auto [nextReg, nextBit] = w.stages[sample + 1];
            consumers.forEach(reg, bit, [&](const Consumer& consumer) {
                st.checkpoint();
                if (consumer.pin == Pin::Data && consumer.direct && consumer.directBit == bit &&
                    consumer.reg == nextReg && consumer.bit == nextBit)
                    return true;
                bool exact = consumer.direct ? consumer.directBit == bit : consumer.lo == consumer.hi;
                if (!exact) {
                    const auto pin = st.pinBit(consumer.reg, consumer.pin, consumer.bit);
                    const auto* sources = pin ? st.exactSourcesAt(*pin, true) : nullptr;
                    exact = sources && sources->contains(sg.sourceBit(SeqGraph::registerNode(reg), bit));
                }
                if (!exact)
                    return true;
                if (rc.readerNotes.size() == kMaxListed) {
                    omitted = true;
                    return false;
                }
                const auto pins = sg.pinBits(consumer.reg, consumer.pin);
                const bool inverted = consumer.direct && consumer.bit < pins.size() && pins[consumer.bit].directInverted;
                const auto& clocks = st.domain[consumer.reg];
                const auto stageName = st.stageName(reg, bit);
                const bool equivalent = consumer.pin == Pin::SyncReset && consumer.reg == nextReg && equivalentLoad(consumer.reg);
                if (std::ranges::none_of(rc.readers.examples, [&](const auto& reader) {
                        return reader.node == SeqGraph::registerNode(consumer.reg) && reader.pin == consumer.pin &&
                               reader.stageName == stageName && reader.direct == consumer.direct && reader.inverted == inverted;
                    }))
                    rc.readers.examples.push_back({SeqGraph::registerNode(consumer.reg), static_cast<std::uint32_t>(sample + 1),
                        consumer.pin, stageName,
                        clocks.size() == 1 && clocks.front().clock.valid() &&
                            st.clocks.registers[consumer.reg].status == clock::ClockStatus::Resolved
                            ? st.edgeName(clocks.front()) : "",
                        consumer.direct, inverted, equivalent});
                rc.readerNotes.push_back("internal reader '" + sg.nodes()[consumer.reg].name + "' (" +
                    std::string(toString(consumer.pin)) + ") depends on reset stage " + std::to_string(sample + 1) +
                    " ('" + st.stageName(reg, bit) + "'); configured minimum " + std::to_string(st.opt.minSyncStages));
                if (equivalent)
                    rc.readerNotes.back() += "; synchronous control is equivalent to the next stage's normal data sampling";
                return true;
            });
        }
        rc.readers.omitted = omitted;
        if (omitted)
            rc.readerNotes.emplace_back("additional internal reset readers are not listed");
        const std::size_t idx = st.resetChains.size();
        if (w.uncheckedContinuation)
            st.resetUncheckedContinuations.emplace(idx, *w.uncheckedContinuation);
        const ResetCheck check = resetCheck(rc);
        for (const auto& stage : rc.stages) {
            auto [it, inserted] = st.resetChainOf.try_emplace(stage.first, idx);
            // One word-level register can contain several bit-level chains.
            // A passing bit must not hide a failing or unverified bit.
            if (!inserted && it->second != idx &&
                (check > resetCheck(st.resetChains[it->second]) ||
                 (check == resetCheck(st.resetChains[it->second]) && !rc.readerNotes.empty() &&
                  st.resetChains[it->second].readerNotes.empty())))
                it->second = idx;
        }
        st.resetChains.push_back(std::move(rc));
    }
    st.result->stats.resetSynchronizers = st.resetChains.size();
}

namespace {

bool resetLoadHoldsBit(const State& st, InstanceId inst, const SigSpec& value,
                       const SigSpec& q, std::uint32_t bit) {
    const auto load = st.view.bitOf(inst, value, bit);
    const auto held = st.view.bitOf(inst, q, bit);
    if (!load || !held)
        return false;
    const auto a = st.view.driver(*load);
    const auto b = st.view.driver(*held);
    return a.kind == DriverKind::Register && b.kind == DriverKind::Register && a.bit == b.bit;
}

bool resetReleaseInvariant(const State& st, std::size_t reg, std::uint32_t bit) {
    if (st.sg.invariantRegisterBit(reg, bit))
        return true;
    const auto [inst, local] = st.sg.localRegister(reg);
    const auto& flop = st.view.bodyOf(inst).registers[local];
    const auto& dataSignal = st.sg.dataSignal(reg);
    auto value = knownResetValue(st.view, inst, dataSignal, bit);
    if (!value && !resetLoadHoldsBit(st, inst, dataSignal, flop.q, bit))
        return false;
    const auto preserves = [&](const SigSpec& load) {
        if (resetLoadHoldsBit(st, inst, load, flop.q, bit))
            return true;
        const auto next = knownResetValue(st.view, inst, load, bit);
        if (!next)
            return false;
        if (!value)
            value = next;
        return next == value;
    };
    if (flop.syncReset && !st.sg.pinBits(reg, Pin::SyncReset).empty() && !preserves(flop.syncReset->value))
        return false;
    const auto resets = st.sg.pinBits(reg, Pin::AsyncReset);
    for (std::size_t i = 0; i < resets.size(); ++i)
        if (!resets[i].inactiveAsyncReset && !preserves(flop.asyncResets[i].value))
            return false;
    return true;
}

using ResetStageBits = std::unordered_map<std::size_t, std::vector<std::uint32_t>>;

std::string resetCoverageGap(State& st, const CdcPath& path, const ResetStageBits& covered) {
    std::vector<std::size_t> members{path.dstRegister};
    members.insert(members.end(), path.groupMemberNodes.begin(), path.groupMemberNodes.end());
    std::ranges::sort(members);
    members.erase(std::unique(members.begin(), members.end()), members.end());
    std::size_t missing = 0;
    std::vector<std::string> names;
    for (const auto reg : members) {
        st.checkpoint();
        const auto [inst, local] = st.sg.localRegister(reg);
        const auto& flop = st.view.bodyOf(inst).registers[local];
        const auto resetPins = st.sg.pinBits(reg, Pin::AsyncReset);
        std::vector<std::size_t> relevant;
        for (std::size_t i = 0; i < resetPins.size(); ++i)
            if (!resetPins[i].inactiveAsyncReset && coneContains(st.sg, resetPins.subspan(i, 1), path.srcNode))
                relevant.push_back(i);
        const auto known = covered.find(reg);
        for (std::uint32_t bit = 0; bit < st.sg.nodes()[reg].width; ++bit) {
            if (bit % 256 == 0)
                st.checkpoint();
            if (known != covered.end() && std::ranges::binary_search(known->second, bit))
                continue;
            const bool loaded = std::ranges::any_of(relevant, [&](std::size_t i) {
                return !resetLoadHoldsBit(st, inst, flop.asyncResets[i].value, flop.q, bit);
            });
            if (!loaded || resetReleaseInvariant(st, reg, bit))
                continue;
            ++missing;
            if (names.size() < kMaxListed)
                names.push_back(st.stageName(reg, bit));
        }
    }
    if (!missing)
        return {};
    std::string note = std::string(kResetCoverageGapNote) + std::to_string(missing) + " register bit(s): ";
    for (const auto& name : names)
        note += (note.ends_with(": ") ? "" : ", ") + name;
    if (missing > names.size())
        note += ", ...";
    return note;
}

} // namespace

void classifyResetPaths(State& st) {
    ResetStageBits covered;
    for (const auto& chain : st.resetChains) {
        st.checkpoint();
        for (const auto& [reg, bit] : chain.stages)
            covered[reg].push_back(bit);
    }
    for (auto& [reg, bits] : covered) {
        std::ranges::sort(bits);
        bits.erase(std::unique(bits.begin(), bits.end()), bits.end());
    }
    const auto& nodes = st.sg.nodes();
    for (std::size_t i = 0; i < st.result->paths.size(); ++i) {
        st.checkpoint();
        CdcPath& p = st.result->paths[i];
        if (p.pin != Pin::AsyncReset)
            continue;
        if (p.groupSize > 1) {
            std::string list;
            for (const auto& m : p.groupMembers)
                list += (list.empty() ? "" : ", ") + m;
            if (p.groupSize > p.groupMembers.size())
                list += ", ...";
            p.notes.push_back(std::to_string(p.groupSize) + " registers of clock " + p.dstClockName +
                              " use this asynchronous reset: " + list);
        }
        if (p.throughLogic)
            p.notes.push_back("the reset passes through combinational logic: a glitch can assert the reset");
        auto selectedReset = st.resetChainOf.find(p.dstRegister);
        // Output readers are checked after reset paths are grouped. A packed
        // member can now represent a worse chain than the group's first register.
        for (const auto node : p.groupMemberNodes) {
            st.checkpoint();
            const auto candidate = st.resetChainOf.find(node);
            if (candidate != st.resetChainOf.end() &&
                (selectedReset == st.resetChainOf.end() ||
                 resetCheck(st.resetChains[candidate->second]) > resetCheck(st.resetChains[selectedReset->second])))
                selectedReset = candidate;
        }
        if (selectedReset != st.resetChainOf.end()) {
            const ResetChain& rc = st.resetChains[selectedReset->second];
            p.syncType = SyncType::ResetSync;
            p.syncStages = static_cast<std::uint32_t>(rc.stages.size());
            if (const auto limit = st.resetUncheckedContinuations.find(selectedReset->second);
                limit != st.resetUncheckedContinuations.end()) {
                const auto [lastReg, lastBit] = rc.stages.back();
                st.result->resetRecognitionLimits.emplace(p.id, ChainRecognitionLimit{p.syncStages,
                    st.stageName(lastReg, lastBit), st.stageName(limit->second.first, limit->second.second),
                    st.sg.nodes()[lastReg].loc, st.sg.nodes()[limit->second.first].loc});
            }
            const auto includeObserved = [&](std::size_t reg) {
                const auto found = st.resetOutputObservations.find(reg);
                if (found == st.resetOutputObservations.end())
                    return;
                const auto* current = st.result->observedOutputFor(p);
                if (!current || st.result->outputObservations[found->second].stages.size() < current->stages.size())
                    p.outputObservation = found->second;
            };
            includeObserved(p.dstRegister);
            for (const auto node : p.groupMemberNodes) {
                st.checkpoint();
                includeObserved(node);
            }
            if (!st.resetFirstStageOutputs.empty()) {
                auto exposed = st.resetFirstStageOutputs.find(p.dstRegister);
                for (const auto node : p.groupMemberNodes) {
                    st.checkpoint();
                    if (exposed != st.resetFirstStageOutputs.end())
                        break;
                    exposed = st.resetFirstStageOutputs.find(node);
                }
                if (exposed != st.resetFirstStageOutputs.end()) {
                    p.singleStageReviewRequired = true;
                    p.notes.push_back("top-level output '" + st.view.name(exposed->second) +
                                      "' observes only the first reset synchronizer stage (1 sample), while the "
                                      "recognized chain is longer than one stage");
                }
            }
            p.conditions = rc.conditions;
            p.unverified = rc.unverified;
            p.notes.insert(p.notes.end(), rc.readerNotes.begin(), rc.readerNotes.end());
            if (!rc.readers.examples.empty())
                st.result->internalResetReaders.emplace(p.id, rc.readers);
            if (rc.earlyOutput)
                p.notes.push_back("top-level output '" + st.view.name(*rc.earlyOutput) +
                                  "' observes a reset stage before the required synchronizer depth");
            for (const auto& [reg, bit] : rc.stages)
                p.syncRegisters.push_back(st.stageName(reg, bit));
            switch (resetCheck(rc)) {
                case ResetCheck::Verified: p.syncStatus = SyncStatus::NecessaryConditionsVerified; break;
                case ResetCheck::Unverified: p.syncStatus = SyncStatus::ProtocolUnverified; break;
                case ResetCheck::Failed: p.syncStatus = SyncStatus::StructureRecognized; break;
            }
            if (const auto gap = resetCoverageGap(st, p, covered); !gap.empty()) {
                p.conditions.push_back({std::string(kConditionResetBitCoverage), false});
                p.notes.push_back(gap);
                p.syncStatus = SyncStatus::StructureRecognized;
            }
            p.notes.push_back(rc.protectedRegisters > 0
                                  ? "reset synchronizer (asynchronous assertion, synchronous release); its output "
                                    "drives the asynchronous reset of " +
                                        std::to_string(rc.protectedRegisters) + " register(s)"
                                  : std::string("reset synchronizer (asynchronous assertion, synchronous release); "
                                                "its output does not drive an asynchronous reset inside the design"));
            continue;
        }
        p.syncStatus = SyncStatus::NotSynchronized;
        if (st.isRegister(p.srcNode)) {
            if (auto it = st.resetChainOf.find(p.srcNode); it != st.resetChainOf.end())
                p.notes.push_back("'" + p.srcName + "' is the output of a reset synchronizer for clock " +
                                  p.srcClockName + "; registers of clock " + p.dstClockName +
                                  " need their own reset synchronizer");
        }
        else if (nodes[p.srcNode].kind == SourceKind::PrimaryInput && p.srcUnclocked) {
            p.notes.push_back("the input has no clock domain; if it is already synchronized to " + p.dstClockName +
                              " outside the design, declare it with set_input_delay -clock");
        }
    }
}

// ----------------------------------------------------------------------
// Protocol synchronizers
// ----------------------------------------------------------------------

namespace {

class ProtocolRecognizer {
public:
    explicit ProtocolRecognizer(State& st) : st_(st), xt_(st.view) {}

    void run() {
        auto& paths = st_.result->paths;
        std::vector<std::uint32_t> toggleLasts;
        checkSplitGray();
        for (std::size_t i = 0; i < paths.size(); ++i) {
            st_.checkpoint();
            CdcPath& p = paths[i];
            if (p.pin != Pin::Data || !isChain(p) || !st_.isRegister(p.srcNode) ||
                st_.isConstantDataFlop(p.srcNode) || p.syncType == SyncType::Gray)
                continue;
            if (p.width > 1 && (checkGray(i), p.syncType == SyncType::Gray))
                continue;
            if (checkToggle(i))
                toggleLasts.push_back(SeqGraph::registerNode(st_.chains[i].front().stages.back().first));
            else if (p.width == 1)
                checkPulse(p);
        }
        if (!toggleLasts.empty()) {
            st_.queryConsumers(toggleLasts);
            for (std::size_t i = 0; i < paths.size(); ++i)
                if (paths[i].syncType == SyncType::Toggle)
                    findEdgeDetector(i);
        }
        indexBackPaths();
        prefetchDownstream(2);
        for (std::size_t i = 0; i < paths.size(); ++i) {
            st_.checkpoint();
            if (paths[i].syncType == SyncType::QualifiedData)
                checkHandshake(i);
        }
    }

private:
    std::optional<BitRef> dataBit(std::size_t reg, std::uint32_t bit) const { return st_.pinBit(reg, Pin::Data, bit); }

    /// Gray encoder: D[k] = X[k] ^ X[k+1] for k < N-1, D[N-1] = X[N-1].
    /// Returns X (its bit 0) if the bits `d` have that structure.
    std::optional<Leaf> grayPattern(const std::vector<BitRef>& d, const std::vector<Leaf>& holds) {
        const auto n = static_cast<std::uint32_t>(d.size());
        std::vector<std::vector<Leaf>> lv(n);
        for (std::uint32_t k = 0; k < n; ++k)
            lv[k] = xt_.leaves(d[k], holds[k]);
        if (lv[n - 1].size() != 1)
            return std::nullopt;
        const Leaf top = lv[n - 1].front();
        if (top.bit < n - 1)
            return std::nullopt;
        const std::uint32_t base = top.bit - (n - 1);
        for (std::uint32_t k = 0; k + 1 < n; ++k) {
            if (lv[k].size() != 2)
                return std::nullopt;
            Leaf a = top, b = top;
            a.bit = base + k;
            b.bit = base + k + 1;
            const bool match = (lv[k][0] == a && lv[k][1] == b) || (lv[k][0] == b && lv[k][1] == a);
            if (!match)
                return std::nullopt;
        }
        Leaf result = top;
        result.bit = base;
        return result;
    }

    enum class GrayResult : std::uint8_t { Fail, Passive, Gray };

    /// The bits `d` are consecutive Q bits of one register (wires only, or
    /// behind a hold mux): returns that register and the bit offset.
    std::optional<std::pair<std::size_t, std::uint32_t>> registerCopy(const std::vector<BitRef>& d,
                                                                      const std::vector<Leaf>& holds) {
        const auto first = xt_.leaves(d[0], holds[0]);
        if (first.size() != 1 || first[0].kind != DriverKind::Register)
            return std::nullopt;
        for (std::uint32_t k = 1; k < d.size(); ++k) {
            const auto lk = xt_.leaves(d[k], holds[k]);
            Leaf want = first[0];
            want.bit += k;
            if (lk.size() != 1 || !(lk[0] == want))
                return std::nullopt;
        }
        const std::size_t g = st_.view.globalRegister(InstanceId{first[0].inst}, first[0].index);
        const Leaf q0 = qLeaf(g, 0);
        if (q0.net != first[0].net || first[0].bit < q0.bit)
            return std::nullopt;
        return std::make_pair(g, first[0].bit - q0.bit);
    }

    /// The bits `d` are Gray-encoded: directly, or through a word-wide mux
    /// whose arms are each Gray-encoded, constant, or the held value
    /// (g <= c ? bin2gray(x) : bin2gray(y)). Passive: only constants and the
    /// held value. The binary values are added to `bases`.
    GrayResult grayOf(const std::vector<BitRef>& d, const std::vector<Leaf>& holds, std::vector<Leaf>& bases,
                      int depth) {
        if (auto b = grayPattern(d, holds)) {
            bases.push_back(*b);
            return GrayResult::Gray;
        }
        if (depth > 8)
            return GrayResult::Fail;
        // Pipeline stage: the bits are a plain copy of another register, in
        // order (g2 <= g1, e.g. an extra source register in front of a
        // synchronizer). A delayed copy keeps the one-bit-per-step property.
        if (auto src = registerCopy(d, holds)) {
            std::vector<BitRef> innerD;
            std::vector<Leaf> innerHolds;
            for (std::uint32_t k = 0; k < d.size(); ++k) {
                auto b = dataBit(src->first, src->second + k);
                if (!b)
                    return GrayResult::Fail;
                innerD.push_back(*b);
                innerHolds.push_back(qLeaf(src->first, src->second + k));
            }
            return grayOf(innerD, innerHolds, bases, depth + 1);
        }
        const auto d0 = st_.view.driver(d[0]);
        if (d0.kind != DriverKind::Cell)
            return GrayResult::Fail;
        const Cell& c = st_.view.bodyOf(d0.bit.inst).cells[d0.index];
        if (c.kind != CellKind::Mux || c.inputs.size() != 3)
            return GrayResult::Fail;
        for (std::size_t k = 1; k < d.size(); ++k) {
            const auto dk = st_.view.driver(d[k]);
            if (dk.kind != DriverKind::Cell || dk.bit.inst != d0.bit.inst || dk.index != d0.index ||
                dk.bit.bit != d0.bit.bit + k)
                return GrayResult::Fail;
        }
        std::optional<Logic> sel = constantBit(c.inputs[2], 0);
        if (!sel)
            if (auto sb = st_.view.bitOf(d0.bit.inst, c.inputs[2], 0))
                sel = constValue(st_.view, *sb);
        bool gray = false;
        for (std::size_t arm = 0; arm < 2; ++arm) {
            if ((sel == Logic::L0 && arm == 1) || (sel == Logic::L1 && arm == 0))
                continue;
            std::vector<BitRef> bits;
            bool passive = true;
            for (std::size_t k = 0; k < d.size(); ++k) {
                const auto ob = static_cast<std::uint32_t>(d0.bit.bit + k);
                if (constantBit(c.inputs[arm], ob))
                    continue;
                auto bit = st_.view.bitOf(d0.bit.inst, c.inputs[arm], ob);
                if (!bit)
                    return GrayResult::Fail;
                if (!(xt_.leafOf(*bit) == holds[k]))
                    passive = false;
                bits.push_back(*bit);
            }
            if (passive)
                continue; // constant (clear) or hold
            if (bits.size() != d.size())
                return GrayResult::Fail;
            const auto r = grayOf(bits, holds, bases, depth + 1);
            if (r == GrayResult::Fail)
                return GrayResult::Fail;
            gray = gray || r == GrayResult::Gray;
        }
        return gray ? GrayResult::Gray : GrayResult::Passive;
    }

    /// True if the binary value `x` provably changes by at most one per step:
    /// an adder/subtractor with a one-bit increment, a register loaded from
    /// one, or a mux choosing between such a value and a held register.
    bool stepsByOne(const Leaf& x, int depth = 0) {
        if (depth > 4)
            return false;
        if (x.kind == DriverKind::Register) {
            // A binary register: look at what it is loaded with.
            const std::size_t g = st_.view.globalRegister(InstanceId{x.inst}, x.index);
            auto b = dataBit(g, 0);
            if (!b)
                return false;
            const Leaf l = xt_.leafOf(*b);
            return l.kind == DriverKind::Cell && stepsByOne(l, depth + 1);
        }
        if (x.kind != DriverKind::Cell)
            return false;
        const Cell& c = st_.view.bodyOf(InstanceId{x.inst}).cells[x.index];
        const InstanceId inst{x.inst};
        if (c.kind == CellKind::Add && c.inputs.size() == 2)
            return atMostOne(st_.view, inst, c.inputs[0]) || atMostOne(st_.view, inst, c.inputs[1]);
        if (c.kind == CellKind::Sub && c.inputs.size() == 2)
            return atMostOne(st_.view, inst, c.inputs[1]);
        if (c.kind == CellKind::Mux && c.inputs.size() == 3) {
            // Each arm either steps by one or holds: it is a register that is
            // loaded with this very value (bin <= bin_next; bin_next = c ? bin + 1 : bin).
            for (std::size_t arm = 0; arm < 2; ++arm) {
                auto b = st_.view.bitOf(InstanceId{x.inst}, c.inputs[arm], 0);
                if (!b)
                    return false;
                const Leaf l = xt_.leafOf(*b);
                if (l.kind == DriverKind::Register) {
                    const std::size_t g = st_.view.globalRegister(InstanceId{l.inst}, l.index);
                    auto d = dataBit(g, l.bit - qLeaf(g, 0).bit);
                    if (d && xt_.leafOf(*d).sameEntity(x))
                        continue; // hold
                    if (d) {
                        const Leaf through = xt_.leaves(*d, l).size() == 1 ? xt_.leaves(*d, l).front() : Leaf{};
                        if (through.sameEntity(x))
                            continue; // hold behind an enable mux
                    }
                    return false;
                }
                if (!(l.kind == DriverKind::Cell && stepsByOne(l, depth + 1)))
                    return false;
            }
            return true;
        }
        return false;
    }

    void checkGray(std::size_t i) {
        const CdcPath& p = st_.result->paths[i];
        checkGrayBits(p.srcNode, p.srcBitLo, p.srcBitHi - p.srcBitLo + 1, {i});
    }

    /// Bits [lo, lo + n) of source register `src` are Gray-encoded: the
    /// paths `idx` (one multi-bit path, or one path per bit through separate
    /// synchronizers) become Gray crossings.
    void checkGrayBits(std::size_t src, std::uint32_t lo, std::uint32_t n, const std::vector<std::size_t>& idx) {
        if (n < 2 || n > 64)
            return;
        std::vector<BitRef> d;
        std::vector<Leaf> holds;
        for (std::uint32_t k = 0; k < n; ++k) {
            auto b = dataBit(src, lo + k);
            if (!b)
                return;
            d.push_back(*b);
            holds.push_back(qLeaf(src, lo + k));
        }
        std::vector<Leaf> bases;
        if (grayOf(d, holds, bases, 0) != GrayResult::Gray)
            return;
        std::size_t stages = 0;
        bool equalStages = true;
        for (const auto i : idx)
            for (const auto& c : st_.chains[i]) {
                if (stages == 0)
                    stages = c.stages.size();
                equalStages = equalStages && c.stages.size() == stages;
            }
        // Switching between two different binary values (g <= c ? gray(x) : gray(y))
        // can change several bits at once even if x and y each step by one.
        const bool oneBase = std::ranges::all_of(bases, [&](const Leaf& x) { return x.sameEntity(bases.front()); });
        const bool step = oneBase && stepsByOne(bases.front());
        for (const auto i : idx) {
            CdcPath& p = st_.result->paths[i];
            if (!oneBase)
                p.notes.push_back("the Gray register is loaded from " + std::to_string(bases.size()) +
                                  " different binary values; switching between them can change several bits at once");
            if (idx.size() > 1)
                p.notes.push_back("bit " + std::to_string(p.srcBitLo) + " of a " + std::to_string(n) +
                                  "-bit Gray value whose bits have separate synchronizers");
            p.syncType = SyncType::Gray;
            p.conditions.push_back({"the source register is Gray-encoded (g = b ^ (b >> 1))", true});
            p.conditions.push_back({"every bit has a synchronizer chain of the same length", equalStages});
            std::erase_if(p.unverified, [](const std::string& u) { return u.find("(CDC-008)") != std::string::npos; });
            // A structural failure (or its waiver) does not verify the source's Gray steps.
            if (!step)
                p.unverified.push_back("the binary value encoded in Gray must change by at most one per source "
                                       "clock (could not be proven from its logic)");
            const bool ok = std::ranges::all_of(p.conditions, [](const Condition& c) { return c.satisfied; });
            if (!ok) {
                p.syncStatus = SyncStatus::StructureRecognized;
            }
            else if (step) {
                p.syncStatus = SyncStatus::NecessaryConditionsVerified;
                p.notes.push_back("the binary value is produced by an increment/decrement by at most one, so the "
                                  "Gray value changes by at most one bit per source clock");
            }
            else {
                p.syncStatus = SyncStatus::ProtocolUnverified;
            }
        }
    }

    /// Single-bit chains of one multi-bit source register into one clock
    /// (generate loops of 2FF cells, XPM / dcfifo pointer synchronizers).
    void checkSplitGray() {
        auto& paths = st_.result->paths;
        std::map<std::tuple<std::size_t, std::uint32_t, int>, std::vector<std::size_t>> groups;
        for (std::size_t i = 0; i < paths.size(); ++i) {
            st_.checkpoint();
            const CdcPath& p = paths[i];
            const bool levelChain = p.syncType == SyncType::TwoFlop || p.syncType == SyncType::ThreeFlop ||
                                    p.syncType == SyncType::MultiFlop;
            if (p.pin == Pin::Data && levelChain && p.width == 1 && st_.isRegister(p.srcNode) &&
                !st_.isConstantDataFlop(p.srcNode) && st_.sg.nodes()[p.srcNode].width > 1)
                groups[{p.srcNode, p.dstClock.clock.value, static_cast<int>(p.dstClock.edge)}].push_back(i);
        }
        for (const auto& [key, group] : groups) {
            std::set<std::uint32_t> bits;
            for (const auto i : group)
                bits.insert(paths[i].srcBitLo);
            if (bits.size() < 2 || *bits.rbegin() - *bits.begin() + 1 != bits.size())
                continue; // the Gray property needs a contiguous bit range
            checkGrayBits(std::get<0>(key), *bits.begin(), static_cast<std::uint32_t>(bits.size()), group);
        }
    }

    Leaf qLeaf(std::size_t reg, std::uint32_t bit) const {
        const auto& n = st_.sg.nodes()[reg];
        return xt_.leafOf(BitRef{n.first.inst, n.first.net, n.first.bit + bit});
    }

    /// Every source bit toggles: its next value is its current value
    /// inverted (t <= t ^ event, or t <= ~t under an enable). A vector of
    /// toggle bits carries one independent event per bit.
    bool checkToggle(std::size_t i) {
        CdcPath& p = st_.result->paths[i];
        if (p.srcBitHi - p.srcBitLo >= 64)
            return false;
        for (std::uint32_t bit = p.srcBitLo; bit <= p.srcBitHi; ++bit) {
            auto b = dataBit(p.srcNode, bit);
            if (!b)
                return false;
            const Leaf self = qLeaf(p.srcNode, bit);
            const auto leaves = xt_.leaves(*b, self);
            if (std::ranges::find(leaves, self) == leaves.end())
                return false;
        }
        p.syncType = SyncType::Toggle;
        p.conditions.push_back({"the source register toggles: its next value is its current value inverted", true});
        if (p.width > 1) {
            std::erase_if(p.unverified, [](const std::string& s) { return s.find("(CDC-008)") != std::string::npos; });
            p.notes.push_back("each of the " + std::to_string(p.width) +
                              " bits toggles on its own event: the bits are independent toggle synchronizers");
        }
        // The chain can transfer a level, but two source transitions between
        // destination samples cancel before any edge detector can see them.
        p.unverified.push_back("when transitions carry events, each toggle must be sampled before the next source "
                               "event; minimum event spacing and destination sampling are unverified");
        if (p.syncStatus == SyncStatus::NecessaryConditionsVerified)
            p.syncStatus = SyncStatus::ProtocolUnverified;
        return true;
    }

    /// A register that can be high for a single cycle: no hold path (no
    /// enable, no feedback from itself) and logic in front of it. A plain
    /// copy of another register of the same clock pulses if that one does;
    /// a copy of an input is not judged (its waveform is unknown).
    bool mayPulse(std::uint32_t reg, int depth = 0) const {
        if (depth > 4 || !st_.isRegister(reg) || st_.isConstantDataFlop(reg))
            return false;
        if (!st_.sg.pinBits(reg, Pin::Enable).empty())
            return false; // holds its value while not enabled
        const auto data = st_.sg.pinBits(reg, Pin::Data);
        if (data.size() != 1 || coneContains(st_.sg, data, SeqGraph::registerNode(reg)))
            return false; // feedback: the register holds its value
        const BitInput& bi = data.front();
        if (bi.isDirect())
            return st_.isRegister(bi.directNode) && st_.domain[bi.directNode] == st_.domain[reg] &&
                   mayPulse(bi.directNode, depth + 1);
        ConeEntry scratch;
        const auto entries = st_.sg.entries(bi, scratch);
        return std::ranges::any_of(entries, [](const ConeEntry& e) { return (e.flags & ConeEntry::kLogic) != 0; });
    }

    void checkPulse(CdcPath& p) {
        if (!mayPulse(p.srcNode))
            return;
        p.sourceMayPulse = true;
        p.notes.push_back("the source register has no hold path (no enable, no feedback) and is computed by logic: "
                          "it can be high for a single source clock cycle");
    }

    void findEdgeDetector(std::size_t i) {
        CdcPath& p = st_.result->paths[i];
        const Chain& ch = st_.chains[i].front();
        const auto last = ch.stages.back();
        std::unordered_set<std::uint32_t> stages;
        for (const auto& [reg, bit] : ch.stages)
            stages.insert(SeqGraph::registerNode(reg));
        // Registers that copy the last stage (s3 <= s2).
        for (const auto& c : st_.consumersOf(last.first))
            if (c.pin == Pin::Data && c.direct && c.directBit == last.second)
                stages.insert(SeqGraph::registerNode(c.reg));
        stages.erase(SeqGraph::registerNode(last.first));
        for (const auto& c : st_.consumersOf(last.first)) {
            if (c.direct || last.second < c.lo || last.second > c.hi)
                continue;
            for (const auto pin : {Pin::Data, Pin::Enable}) {
                ConeEntry scratch;
                for (const auto& bi : st_.sg.pinBits(c.reg, pin))
                    for (const auto& e : st_.sg.entries(bi, scratch))
                        if (stages.contains(e.node)) {
                            p.notes.push_back("destination logic in '" + st_.sg.nodes()[c.reg].name +
                                              "' reads consecutive samples (possible edge detector)");
                            return;
                        }
            }
        }
        p.notes.push_back("no register after the synchronizer compares two consecutive samples (the edge "
                          "detection may be combinational or outside the design); a level reader observes only the "
                          "sampled state");
    }

    /// Indexes for handshake / FIFO matching (built once).
    void indexBackPaths() {
        const auto& paths = st_.result->paths;
        for (std::size_t k = 0; k < paths.size(); ++k) {
            st_.checkpoint();
            const CdcPath& p = paths[k];
            if (p.pin != Pin::Data || !isChain(p) || p.srcUnclocked || p.syncStages < st_.opt.minSyncStages)
                continue;
            if (p.width == 1)
                ackBySource_[p.srcNode].push_back(k);
            if (p.syncType == SyncType::Gray) {
                auto& bits = grayReturns_[{p.srcNode, k}];
                for (const auto& chain : st_.chains[k]) {
                    const auto [reg, bit] = chain.stages.front();
                    ConeEntry scratch;
                    for (const auto& entry : st_.sg.entries(st_.sg.pinBits(reg, Pin::Data)[bit], scratch)) {
                        if (entry.node != p.srcNode)
                            continue;
                        const auto input = entry.hi - entry.lo > 1 ? st_.pinBit(reg, Pin::Data, bit) : std::nullopt;
                        recordReadBits(entry, input, [&](const RegisterBits& source) { bits.insert(source); });
                    }
                }
            }
        }
    }

    /// Fills the consumer cache for every request-synchronizer stage and the
    /// registers up to `depth` levels after them: one graph scan per level
    /// instead of one per qualified path.
    void prefetchDownstream(std::uint32_t depth) {
        std::unordered_set<std::uint32_t> seen;
        std::vector<std::uint32_t> level;
        for (std::size_t i = 0; i < st_.result->paths.size(); ++i) {
            st_.checkpoint();
            if (st_.result->paths[i].syncType != SyncType::QualifiedData)
                continue;
            if (auto q = st_.qualifierPath.find(i); q != st_.qualifierPath.end())
                for (const auto& c : st_.chains[q->second])
                    for (const auto& [reg, bit] : c.stages)
                        if (seen.insert(SeqGraph::registerNode(reg)).second)
                            level.push_back(SeqGraph::registerNode(reg));
        }
        for (std::uint32_t d = 0; d < depth && !level.empty(); ++d) {
            st_.queryConsumers(level);
            std::vector<std::uint32_t> next;
            for (const auto n : level)
                for (const auto& c : st_.consumersOf(n))
                    if ((c.pin == Pin::Data || c.pin == Pin::Enable) &&
                        seen.insert(SeqGraph::registerNode(c.reg)).second)
                        next.push_back(SeqGraph::registerNode(c.reg));
            level = std::move(next);
        }
    }

    using RegisterBits = std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>;

    /// Register bits up to `depth` destination-domain levels downstream.
    std::set<RegisterBits> downstream(const std::set<RegisterBits>& from, std::uint32_t depth) {
        auto seen = from;
        std::vector<RegisterBits> level(from.begin(), from.end());
        for (std::uint32_t d = 0; d < depth && !level.empty(); ++d) {
            std::vector<std::uint32_t> nodes;
            for (const auto& bits : level)
                nodes.push_back(std::get<0>(bits));
            std::ranges::sort(nodes);
            nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
            st_.queryConsumers(nodes);
            std::vector<RegisterBits> next;
            for (const auto& [node, lo, hi] : level) {
                st_.checkpoint();
                for (const auto& c : st_.consumersOf(node)) {
                    if (lo > c.hi || hi < c.lo || (c.pin != Pin::Data && c.pin != Pin::Enable) ||
                        st_.domain[c.reg] != st_.domain[node])
                        continue;
                    const auto target = SeqGraph::registerNode(c.reg);
                    const auto record = [&](std::uint32_t first, std::uint32_t last) {
                        const RegisterBits bits = c.pin == Pin::Data ? RegisterBits{target, first, last}
                            : RegisterBits{target, 0, st_.sg.nodes()[target].width - 1};
                        if (seen.insert(bits).second)
                            next.push_back(bits);
                    };
                    if ((lo <= c.lo && c.lo <= hi) || (lo <= c.hi && c.hi <= hi)) {
                        record(c.bit, c.bitEnd);
                        continue;
                    }
                    // An overlap inside the interval may be a hole. A handshake
                    // requires evidence that this pin actually reads a request bit.
                    const auto pins = static_cast<std::size_t>(c.bitEnd) - c.bit + 1;
                    if (pins > kMaxExactReaderPins)
                        continue;
                    const auto base = st_.sg.sourceBit(node, 0);
                    for (std::size_t i = c.bit; i <= c.bitEnd; ++i) {
                        const auto bit = static_cast<std::uint32_t>(i);
                        const auto pin = st_.pinBit(c.reg, c.pin, bit);
                        const auto* sources = pin ? st_.exactSourcesAt(*pin, true) : nullptr;
                        if (sources && std::ranges::any_of(*sources, [&](const BitRef& b) {
                                return b.inst == base.inst && b.net == base.net && b.bit >= base.bit &&
                                       lo <= b.bit - base.bit && b.bit - base.bit <= hi;
                            }))
                            record(bit, bit);
                    }
                }
            }
            level = std::move(next);
        }
        return seen;
    }

    template<class Record>
    void recordReadBits(const ConeEntry& entry, std::optional<BitRef> pin, const Record& record) const {
        if (entry.hi - entry.lo <= 1) {
            record(RegisterBits{entry.node, entry.lo, entry.hi});
            return;
        }
        // The cone's endpoints are real dependencies. Its interior can
        // contain unrelated slices of the same packed register.
        record(RegisterBits{entry.node, entry.lo, entry.lo});
        record(RegisterBits{entry.node, entry.hi, entry.hi});
        const auto* sources = pin ? st_.exactSourcesAt(*pin, true) : nullptr;
        if (!sources)
            return;
        const auto base = st_.sg.sourceBit(entry.node, 0);
        for (const auto& source : *sources) {
            if (source.inst != base.inst || source.net != base.net || source.bit < base.bit)
                continue;
            const auto bit = source.bit - base.bit;
            if (entry.lo < bit && bit < entry.hi)
                record(RegisterBits{entry.node, bit, bit});
        }
    }

    static bool overlaps(const std::set<RegisterBits>& bits, std::uint32_t node,
                         std::uint32_t lo, std::uint32_t hi) {
        for (auto it = bits.lower_bound({node, 0, 0}); it != bits.end(); ++it) {
            const auto [reg, first, last] = *it;
            if (reg != node || first > hi)
                break;
            if (lo <= last)
                return true;
        }
        return false;
    }

    /// Actual register bits in the read path's enable and select dependencies.
    std::set<RegisterBits> controlCone(const CdcPath& path, std::uint32_t depth) const {
        const auto g = path.dstRegister;
        std::set<RegisterBits> seen;
        std::vector<std::pair<RegisterBits, std::uint32_t>> work;
        const auto inspect = [&](std::size_t reg, Pin pin, std::uint32_t bit, std::uint32_t level) {
            st_.checkpoint();
            const auto pins = st_.sg.pinBits(reg, pin);
            if (bit >= pins.size())
                return;
            ConeEntry scratch;
            const auto entries = st_.sg.entries(pins[bit], scratch);
            const auto record = [&](const RegisterBits& source) {
                if (seen.insert(source).second && level < depth)
                    work.emplace_back(source, level + 1);
            };
            if (pin == Pin::Data && level == 0) {
                if (std::ranges::none_of(entries, [](const ConeEntry& entry) {
                        return (entry.flags & ConeEntry::kSelect) != 0;
                    }))
                    return;
                const auto input = st_.pinBit(reg, pin, bit);
                const auto* sources = input ? st_.exactSelectSourcesAt(*input) : nullptr;
                if (!sources)
                    return;
                for (const auto& source : *sources) {
                    const auto driver = st_.view.driver(source);
                    if (driver.kind != DriverKind::Register)
                        continue;
                    const auto node = SeqGraph::registerNode(st_.view.globalRegister(driver.bit.inst, driver.index));
                    if (st_.domain[node] != st_.domain[g])
                        continue;
                    const auto offset = driver.bit.bit - st_.sg.sourceBit(node, 0).bit;
                    record({node, offset, offset});
                }
                return;
            }
            for (const auto& e : entries) {
                if (!st_.isRegister(e.node) || st_.domain[e.node] != st_.domain[g])
                    continue;
                const auto input = e.hi - e.lo > 1 ? st_.pinBit(reg, pin, bit) : std::nullopt;
                recordReadBits(e, input, record);
            }
        };
        inspect(g, Pin::Enable, 0, 0);
        for (const auto bit : path.dstBits)
            inspect(g, Pin::Data, bit, 0);
        for (std::size_t w = 0; w < work.size(); ++w) {
            const auto [range, level] = work[w];
            const auto [node, lo, hi] = range;
            inspect(node, Pin::Enable, 0, level);
            for (std::size_t b = lo; b <= hi; ++b)
                inspect(node, Pin::Data, static_cast<std::uint32_t>(b), level);
        }
        return seen;
    }

    void checkHandshake(std::size_t i) {
        auto& paths = st_.result->paths;
        auto qit = st_.qualifierPath.find(i);
        if (qit == st_.qualifierPath.end())
            return;
        const std::size_t r = qit->second;
        CdcPath& d = paths[i];
        const CdcPath& req = paths[r];
        auto backMatches = [&](std::size_t k) {
            const CdcPath& back = paths[k];
            return k != r && st_.related(back.srcClock, d.dstClock) && st_.related(back.dstClock, d.srcClock);
        };

        const bool memory = st_.sg.nodes()[d.srcNode].elemWidth > 0;
        if (!memory) {
            // Acknowledge: a single-bit synchronized path back to the source
            // clock that starts at or after the required request depth.
            std::set<RegisterBits> reqStages;
            for (const auto& c : st_.chains[r])
                for (std::size_t s = 0; s < c.stages.size(); ++s)
                    if (s + 1 >= st_.opt.minSyncStages) {
                        const auto [reg, bit] = c.stages[s];
                        reqStages.emplace(SeqGraph::registerNode(reg), bit, bit);
                    }
            std::optional<std::size_t> best;
            auto pick = [&](const std::set<RegisterBits>& sources) {
                for (const auto& [node, lo, hi] : sources)
                    if (auto it = ackBySource_.find(node); it != ackBySource_.end())
                        for (const auto k : it->second)
                            if (!best && lo <= paths[k].srcBitLo && paths[k].srcBitHi <= hi && backMatches(k))
                                best = k;
            };
            pick(reqStages);
            if (!best)
                pick(downstream(reqStages, 2));
            if (best) {
                d.syncType = SyncType::Handshake;
                d.conditions.push_back({"the acknowledge '" + paths[*best].srcName + "' returns to clock " +
                                            d.srcClockName + " through a synchronizer",
                                        true});
                d.unverified.clear();
                d.unverified.push_back("the source must hold the data stable from the request until the acknowledge "
                                       "returns");
                st_.ackPath.emplace(i, *best);
            }
            return;
        }
        // Asynchronous FIFO: the write pointer (qualifier) is Gray, and the
        // read pointer of this FIFO - a register in the read data's control
        // cone (empty = rgray != wptr_sync) - returns to the write clock as Gray.
        // The write pointer may also cross as a multi-bit value captured under
        // a synchronized update flag (frame FIFOs commit the pointer this way).
        const auto isPointer = [&](const CdcPath& c) {
            return (c.syncType == SyncType::Gray && c.syncStages >= st_.opt.minSyncStages) ||
                   (c.width > 1 && (c.syncType == SyncType::Handshake || c.syncType == SyncType::QualifiedData));
        };
        // The qualifier itself is the write pointer, or (frame FIFOs) a 1-bit
        // update flag next to a pointer that crosses into a register of the
        // read data's control cone.
        const auto cone = controlCone(d, 2);
        const auto controlsRead = [&](std::size_t k) {
            const auto& candidate = paths[k];
            if (candidate.syncType == SyncType::Gray) {
                for (const auto& chain : st_.chains[k])
                    for (std::size_t stage = 0; stage < chain.stages.size(); ++stage) {
                        if (stage + 1 < st_.opt.minSyncStages)
                            continue;
                        const auto [reg, bit] = chain.stages[stage];
                        if (overlaps(cone, SeqGraph::registerNode(reg), bit, bit))
                            return true;
                    }
                return false;
            }
            const auto reg = SeqGraph::registerNode(candidate.dstRegister);
            return std::ranges::any_of(candidate.dstBits, [&](auto bit) { return overlaps(cone, reg, bit, bit); });
        };
        const CdcPath* wptr = isPointer(req) ? &req : nullptr;
        if (!wptr)
            for (std::size_t k = 0; k < paths.size() && !wptr; ++k) {
                const CdcPath& c = paths[k];
                if (k != i && c.pin == Pin::Data && isPointer(c) && st_.related(c.srcClock, d.srcClock) &&
                    st_.related(c.dstClock, d.dstClock) && st_.sg.nodes()[c.srcNode].elemWidth == 0 &&
                    controlsRead(k))
                    wptr = &c;
            }
        const bool grayPtr = wptr && wptr->syncType == SyncType::Gray;
        if (wptr) {
            // the read pointer returning as Gray: a register of the cone, or
            // (frame FIFOs compare the binary pointer) one computed from it
            auto fedByCone = [&](const RegisterBits& grayBits) {
                const auto [reg, lo, hi] = grayBits;
                const auto data = st_.sg.pinBits(reg, Pin::Data);
                for (std::size_t i = lo; i < data.size() && i <= hi; ++i) {
                    st_.checkpoint();
                    ConeEntry scratch;
                    for (const auto& e : st_.sg.entries(data[i], scratch)) {
                        if (!st_.isRegister(e.node) || !overlaps(cone, e.node, e.lo, e.hi))
                            continue;
                        bool related = false;
                        const auto input = e.hi - e.lo > 1
                            ? st_.pinBit(reg, Pin::Data, static_cast<std::uint32_t>(i)) : std::nullopt;
                        recordReadBits(e, input, [&](const RegisterBits& bits) {
                            const auto [source, first, last] = bits;
                            related |= overlaps(cone, source, first, last);
                        });
                        if (related)
                            return true;
                    }
                }
                return false;
            };
            std::optional<std::size_t> backPath;
            const auto pick = [&](const auto& matches) {
                for (const auto& [key, bits] : grayReturns_) {
                    const auto [node, k] = key;
                    if (backMatches(k) && st_.domain[node] == st_.domain[d.dstRegister] &&
                        std::ranges::any_of(bits, matches))
                        return std::optional{k};
                }
                return std::optional<std::size_t>{};
            };
            backPath = pick([&](const RegisterBits& bits) {
                const auto [node, lo, hi] = bits;
                return overlaps(cone, node, lo, hi);
            });
            if (!backPath)
                backPath = pick(fedByCone);
            if (backPath) {
                const std::size_t k = *backPath;
                const CdcPath& back = paths[k];
                d.syncType = SyncType::AsyncFifo;
                d.conditions.push_back({"the write pointer '" + wptr->srcName + "' reaches the read clock " +
                                            (grayPtr ? std::string("as Gray code")
                                                     : std::string("as a value captured under a synchronized "
                                                                   "update flag")),
                                        true});
                d.conditions.push_back(
                    {"the read pointer '" + back.srcName + "' returns to the write clock as Gray code", true});
                d.unverified.clear();
                d.unverified.push_back("the full/empty comparison of the pointers and a power-of-two depth are not "
                                       "checked");
                st_.ackPath.emplace(i, k);
                return;
            }
        }
        d.notes.push_back("memory read qualified by a synchronized signal; no Gray pointer pair in both "
                          "directions was found, so this is not recognized as an asynchronous FIFO");
    }

    std::unordered_map<std::uint32_t, std::vector<std::size_t>> ackBySource_;
    std::map<std::pair<std::uint32_t, std::size_t>, std::set<RegisterBits>> grayReturns_;
    State& st_;
    XorTracer xt_;
};

} // namespace

void recognizeProtocols(State& st) {
    ProtocolRecognizer(st).run();
}

// ----------------------------------------------------------------------
// Reconvergence, combined bits, mixed clocks
// ----------------------------------------------------------------------

namespace {

/// Interned sets of labels (path ids) with memoized unions. Id 0 is the
/// empty set.
class LabelSets {
public:
    LabelSets() { sets_.emplace_back(); }

    [[nodiscard]] const std::vector<std::size_t>& get(std::uint32_t id) const { return sets_[id]; }

    std::uint32_t single(std::size_t label) { return intern({label}); }

    std::uint32_t intersect(std::uint32_t a, std::uint32_t b) {
        if (a == b)
            return a;
        if (a == 0 || b == 0)
            return 0;
        std::vector<std::size_t> common;
        std::ranges::set_intersection(sets_[a], sets_[b], std::back_inserter(common));
        return intern(std::move(common));
    }

    std::uint32_t unite(std::uint32_t a, std::uint32_t b) {
        if (a == b || b == 0)
            return a;
        if (a == 0)
            return b;
        const auto key = a < b ? std::pair{a, b} : std::pair{b, a};
        if (auto it = unions_.find(key); it != unions_.end())
            return it->second;
        std::vector<std::size_t> merged;
        merged.reserve(sets_[a].size() + sets_[b].size());
        std::ranges::set_union(sets_[a], sets_[b], std::back_inserter(merged));
        const auto id = intern(std::move(merged));
        unions_.emplace(key, id);
        return id;
    }

private:
    std::uint32_t intern(std::vector<std::size_t> v) {
        std::size_t h = v.size();
        for (const auto x : v)
            h = h * 1000003u ^ x;
        auto& bucket = index_[h];
        for (const auto id : bucket)
            if (sets_[id] == v)
                return id;
        const auto id = static_cast<std::uint32_t>(sets_.size());
        sets_.push_back(std::move(v));
        bucket.push_back(id);
        return id;
    }

    std::vector<std::vector<std::size_t>> sets_; ///< sorted
    std::unordered_map<std::size_t, std::vector<std::uint32_t>> index_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> unions_;
};

/// A register bit value `delay` cycles before an evaluation (reconvergence conditions).
struct GFact {
    std::uint32_t node = 0, bit = 0, delay = 0;
    bool value = false;
    friend auto operator<=>(const GFact&, const GFact&) = default;
};

} // namespace

void analyzeConvergence(State& st, std::span<const OutputBit> outputs) {
    auto& paths = st.result->paths;
    const auto& nodes = st.sg.nodes();

    // Clocks mixed into the crossing's logic (CDC-009).
    for (auto& p : paths) {
        st.checkpoint();
        if (!p.throughLogic || p.srcUnclocked || p.pin == Pin::AsyncReset)
            continue;
        std::set<std::string> names;
        const auto bits = st.sg.pinBits(p.dstRegister, p.pin);
        ConeEntry scratch;
        std::unordered_set<std::uint32_t> seenCones; // bits reading one interned cone: walked once
        std::unordered_set<std::uint32_t> seenNodes;
        for (const auto b : p.dstBits) {
            if (b >= bits.size())
                continue;
            if (!bits[b].isDirect() && bits[b].cone != 0 && !seenCones.insert(bits[b].cone).second)
                continue;
            for (const auto& e : st.sg.entries(bits[b], scratch)) {
                if (e.node == p.srcNode || !seenNodes.insert(e.node).second)
                    continue;
                for (const auto& ce : st.domain[e.node]) {
                    const auto toDst = st.clocks.relation(ce.clock, p.dstClock.clock);
                    const auto toSrc = st.clocks.relation(ce.clock, p.srcClock.clock);
                    const bool crossesDst = toDst == ClockRelation::Asynchronous || toDst == ClockRelation::Unknown;
                    const bool otherThanSrc = toSrc == ClockRelation::Asynchronous || toSrc == ClockRelation::Unknown;
                    if (crossesDst && otherThanSrc)
                        names.insert(st.edgeName(ce));
                }
            }
        }
        p.mixedClocks.assign(names.begin(), names.end());
    }

    // One multi-bit source register split over separate single-bit
    // synchronizers (CDC-008): group per (source, destination clock).
    // Bits of a Gray value with separate synchronizers form a group too: they
    // are one value, not reconvergence (and not CDC-008, which needs level chains).
    std::map<std::tuple<std::uint32_t, std::uint32_t, int>, std::vector<std::size_t>> split;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        st.checkpoint();
        const CdcPath& p = paths[i];
        const bool levelChain = p.syncType == SyncType::TwoFlop || p.syncType == SyncType::ThreeFlop ||
                                p.syncType == SyncType::MultiFlop || p.syncType == SyncType::Gray;
        if (p.pin == Pin::Data && levelChain && p.width == 1 && st.isRegister(p.srcNode) &&
            nodes[p.srcNode].width > 1 && !st.isConstantDataFlop(p.srcNode))
            split[{p.srcNode, p.dstClock.clock.value, static_cast<int>(p.dstClock.edge)}].push_back(i);
    }
    std::vector<std::size_t> splitGroup(paths.size(), kNoIndex);
    auto sameSplit = [&](std::size_t a, std::size_t b) {
        return splitGroup[a] != kNoIndex && splitGroup[a] == splitGroup[b] &&
               paths[a].srcBitLo != paths[b].srcBitLo;
    };
    std::size_t groupId = 0;
    for (const auto& [key, group] : split) {
        std::set<std::uint32_t> bits;
        for (const auto i : group)
            bits.insert(paths[i].srcBitLo);
        if (bits.size() < 2)
            continue; // one bit synchronized several times: divergence, see CDC-005
        // Paths of the same source bit (synchronized twice) are not "other bits".
        for (const auto i : group) {
            splitGroup[i] = groupId;
            paths[i].splitBits = bits.size();
            for (const auto j : group)
                if (paths[i].splitWith.size() < kMaxListed && i != j && paths[i].srcBitLo != paths[j].srcBitLo)
                    paths[i].splitWith.push_back(j);
        }
        ++groupId;
    }

    // Synchronizer outputs: the last stage of every chain (reset bridges excluded).
    using StageLabels = std::map<StageRef, std::vector<std::size_t>>;
    StageLabels lastOf; // last stage bit -> paths
    struct WordBit {
        std::size_t path;
        std::uint32_t sourceBit;
        const Chain* chain;
    };
    std::vector<WordBit> wordBits;
    StageLabels wordLastOf; // last stage bit -> indexes into wordBits
    for (std::size_t i = 0; i < paths.size(); ++i) {
        st.checkpoint();
        const CdcPath& p = paths[i];
        if (p.pin != Pin::Data || !isChain(p) || st.isConstantDataFlop(p.srcNode))
            continue;
        const bool checkWord = !outputs.empty() && p.syncType != SyncType::Gray && p.syncType != SyncType::Toggle &&
                               (p.width > 1 || splitGroup[i] != kNoIndex);
        for (const auto& c : st.chains[i]) {
            lastOf[c.stages.back()].push_back(i);
            if (!checkWord)
                continue;
            const auto [first, bit] = c.stages.front();
            const auto inputs = st.sg.pinBits(first, Pin::Data);
            if (bit >= inputs.size())
                continue;
            ConeEntry scratch;
            const auto sources = st.sg.entries(inputs[bit], scratch);
            const auto src = std::ranges::find(sources, p.srcNode, &ConeEntry::node);
            if (src != sources.end() && src->lo == src->hi) {
                wordLastOf[c.stages.back()].push_back(wordBits.size());
                wordBits.push_back({i, src->lo, &c});
            }
        }
    }
    if (lastOf.empty())
        return;

    // Labels: which synchronizers (paths) a register bit depends on. Data
    // pin bits are tracked per bit; enable / reset pins affect every bit of
    // the register (kWhole). Bit-level labels keep packed registers whose
    // bits are unrelated from looking like reconvergence. Label sets are
    // interned (architecture §7.2: bitsets): the bits of a wide datapath
    // usually share one set, and unions are memoized.
    constexpr std::uint32_t kWhole = 0xFFFFFFFFu;
    LabelSets sets;
    using BitLabels = std::map<std::uint32_t, std::uint32_t>; // bit -> label set id
    std::unordered_map<std::size_t, BitLabels> labels;         // register -> bits
    std::map<std::pair<std::size_t, std::size_t>, std::set<StageRef>> perPathReads; // (path, reader) -> last bits
    // Adds `set` to bits [lo, hi] (or kWhole) of `reg`; true if anything changed.
    auto addSet = [&](std::size_t reg, std::uint32_t lo, std::uint32_t hi, std::uint32_t set) {
        bool changed = false;
        auto& bl = labels[reg];
        for (std::uint32_t bit = lo;; ++bit) {
            auto& id = bl[bit];
            const auto merged = sets.unite(id, set);
            changed = changed || merged != id;
            id = merged;
            if (bit == hi)
                break;
        }
        return changed;
    };
    auto pinRange = [&](const Consumer& c) {
        return c.pin == Pin::Data ? std::pair{c.bit, c.bitEnd} : std::pair{kWhole, kWhole};
    };

    // Level 0: direct readers of synchronizer outputs.
    auto seedReaders = [&](const StageLabels& stages, bool recordDirectReads) {
        std::vector<std::uint32_t> lastRegs;
        for (const auto& [ref, unused] : stages) {
            const auto reg = SeqGraph::registerNode(ref.first);
            if (lastRegs.empty() || lastRegs.back() != reg)
                lastRegs.push_back(reg);
        }
        st.queryConsumers(lastRegs);
        std::unordered_set<std::size_t> seen;
        std::vector<std::size_t> readers;
        for (const auto reg : lastRegs) {
            st.checkpoint();
            for (const auto& c : st.consumersOf(reg)) {
                if (c.pin == Pin::AsyncReset || st.domain[c.reg] != st.domain[reg])
                    continue;
                std::uint32_t read = 0;
                for (auto it = stages.lower_bound({reg, c.lo}); it != stages.end() && it->first.first == reg &&
                                                                 it->first.second <= c.hi;
                     ++it)
                    for (const auto id : it->second) {
                        read = sets.unite(read, sets.single(id));
                        if (recordDirectReads)
                            perPathReads[{id, c.reg}].insert(it->first);
                    }
                if (read == 0)
                    continue;
                const auto [lo, hi] = pinRange(c);
                addSet(c.reg, lo, hi, read);
                if (seen.insert(c.reg).second)
                    readers.push_back(c.reg);
            }
        }
        return readers;
    };
    auto frontier = seedReaders(lastOf, true);
    for (const auto& [key, bitsRead] : perPathReads)
        if (bitsRead.size() >= 2)
            paths[key.first].bitsCombined = true;
    {
        // Bits of one split source read by one register.
        std::map<std::pair<std::size_t, std::size_t>, std::set<std::uint32_t>> groupReads; // (group, reader) -> bits
        for (const auto& [key, unused] : perPathReads)
            if (splitGroup[key.first] != kNoIndex)
                groupReads[{splitGroup[key.first], key.second}].insert(paths[key.first].srcBitLo);
        for (const auto& [key, unused] : perPathReads)
            if (splitGroup[key.first] != kNoIndex && groupReads[{splitGroup[key.first], key.second}].size() >= 2)
                paths[key.first].bitsCombined = true;
    }

    // Two labels qualify as reconvergence: different first stages, related
    // source clocks, and not two bits of one split source (CDC-008).
    auto related = [&](std::size_t a, std::size_t b) {
        const CdcPath& pa = paths[a];
        const CdcPath& pb = paths[b];
        return a != b && pa.dstRegister != pb.dstRegister && st.related(pa.srcClock, pb.srcClock) && !sameSplit(a, b);
    };
    // Number of qualifying partners of every label of a set in O(n * clocks)
    // instead of O(n^2): per source clock class, count the labels, then
    // subtract the ones that do not qualify (same first stage, other bit of
    // the same split source).
    auto partnerCounts = [&](const std::vector<std::size_t>& l) {
        struct ClassCounts {
            clock::ClockEdge clock;
            std::size_t total = 0;
            std::unordered_map<std::size_t, std::size_t> perDst;
            std::unordered_map<std::size_t, std::size_t> perGroup;
            std::map<std::pair<std::size_t, std::uint32_t>, std::size_t> perGroupBit;
        };
        std::vector<ClassCounts> classes;
        std::vector<std::size_t> classOf(l.size());
        for (std::size_t i = 0; i < l.size(); ++i) {
            const CdcPath& p = paths[l[i]];
            auto it = std::ranges::find_if(classes,
                                           [&](const ClassCounts& c) { return c.clock.clock == p.srcClock.clock; });
            if (it == classes.end()) {
                classes.push_back({p.srcClock, 0, {}, {}, {}});
                it = classes.end() - 1;
            }
            classOf[i] = static_cast<std::size_t>(it - classes.begin());
            ++it->total;
            ++it->perDst[p.dstRegister];
            if (const auto g = splitGroup[l[i]]; g != kNoIndex) {
                ++it->perGroup[g];
                ++it->perGroupBit[{g, p.srcBitLo}];
            }
        }
        std::vector<std::size_t> counts(l.size(), 0);
        for (std::size_t i = 0; i < l.size(); ++i) {
            const CdcPath& p = paths[l[i]];
            const auto g = splitGroup[l[i]];
            for (const auto& c : classes) {
                if (!st.related(classes[classOf[i]].clock, c.clock))
                    continue;
                std::size_t n = c.total;
                if (auto it = c.perDst.find(p.dstRegister); it != c.perDst.end())
                    n -= it->second; // includes the label itself when c is its own class
                if (g != kNoIndex)
                    if (auto it = c.perGroup.find(g); it != c.perGroup.end()) {
                        auto bitIt = c.perGroupBit.find({g, p.srcBitLo});
                        n -= it->second - (bitIt == c.perGroupBit.end() ? 0 : bitIt->second);
                    }
                counts[i] += n;
            }
        }
        return counts;
    };
    // Set ids of the meeting bits of a register (whole-register labels merged into every bit).
    std::unordered_map<std::uint32_t, bool> meetsCache;
    auto meets = [&](std::uint32_t id) {
        if (auto it = meetsCache.find(id); it != meetsCache.end())
            return it->second;
        const auto counts = partnerCounts(sets.get(id));
        const bool found = std::ranges::any_of(counts, [](std::size_t n) { return n > 0; });
        meetsCache.emplace(id, found);
        return found;
    };
    // Refinement of the label union of a data bit: the labels one evaluation
    // reads together. Different data inputs of a multiplexer are read one at a
    // time (a register read-back `case`), and inputs under contradicting
    // conditions (`addr == A` and `addr == B`, one cycle each) never together.
    // Members are interned (label set, condition) pairs; conditions are
    // register bit values `delay` cycles before the evaluation.
    std::vector<std::vector<GFact>> guards{{}};
    std::map<std::vector<GFact>, std::uint32_t> guardIndex{{{}, 0}};
    auto internGuard = [&](std::vector<GFact> g) {
        auto [it, inserted] = guardIndex.emplace(g, static_cast<std::uint32_t>(guards.size()));
        if (inserted)
            guards.push_back(std::move(g));
        return it->second;
    };
    // merged conditions, or nullopt on a contradiction
    // registers that never hold more than one bit set: two of their bits at 1
    // in the same cycle contradict each other
    std::unordered_map<std::uint32_t, bool> oneHot;
    auto isOneHot = [&](std::uint32_t node) {
        auto [it, inserted] = oneHot.emplace(node, false);
        if (inserted)
            it->second = st.isRegister(node) && st.sg.atMostOneHot(node);
        return it->second;
    };
    auto mergeGuards = [&](const std::vector<GFact>& a, const std::vector<GFact>& b) -> std::optional<std::vector<GFact>> {
        std::vector<GFact> m;
        m.reserve(a.size() + b.size());
        std::ranges::merge(a, b, std::back_inserter(m));
        m.erase(std::unique(m.begin(), m.end()), m.end());
        for (std::size_t i = 1; i < m.size(); ++i)
            if (m[i].node == m[i - 1].node && m[i].bit == m[i - 1].bit && m[i].delay == m[i - 1].delay)
                return std::nullopt;
        // facts are sorted by node, then bit: look for two ones of one node and cycle
        for (std::size_t i = 0; i < m.size(); ++i) {
            if (!m[i].value)
                continue;
            for (std::size_t j = i + 1; j < m.size() && m[j].node == m[i].node; ++j)
                if (m[j].value && m[j].delay == m[i].delay && m[j].bit != m[i].bit && isOneHot(m[i].node))
                    return std::nullopt;
        }
        return m;
    };
    std::vector<std::pair<std::uint32_t, std::uint32_t>> members{{0, 0}}; // id -> (label set, guard)
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> memberIndex{{{0, 0}, 0}};
    auto member = [&](std::uint32_t labelSet, std::uint32_t guard) {
        auto [it, inserted] = memberIndex.emplace(std::pair{labelSet, guard}, static_cast<std::uint32_t>(members.size()));
        if (inserted)
            members.emplace_back(labelSet, guard);
        return it->second;
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> uniteMemo;
    SeqGraph::FamilyOps ops;
    ops.unite = [&](std::uint32_t a, std::uint32_t b) -> std::uint32_t {
        if (a == SeqGraph::kInfeasible || b == SeqGraph::kInfeasible)
            return SeqGraph::kInfeasible;
        if (a == b || b == 0)
            return a;
        if (a == 0)
            return b;
        const auto key = a < b ? std::pair{a, b} : std::pair{b, a};
        if (auto it = uniteMemo.find(key); it != uniteMemo.end())
            return it->second;
        const auto [la, ga] = members[a];
        const auto [lb, gb] = members[b];
        std::uint32_t id = SeqGraph::kInfeasible;
        if (auto g = mergeGuards(guards[ga], guards[gb]))
            id = member(sets.unite(la, lb), internGuard(std::move(*g)));
        uniteMemo.emplace(key, id);
        return id;
    };
    auto restrictAt = [&](std::uint32_t m, const std::vector<SeqGraph::Fact>& facts,
                          std::uint32_t delay) -> std::uint32_t {
        if (m == SeqGraph::kInfeasible)
            return m;
        std::vector<GFact> add;
        for (const auto& f : facts)
            add.push_back({f.node, f.bit, delay, f.value});
        std::ranges::sort(add);
        add.erase(std::unique(add.begin(), add.end()), add.end());
        for (std::size_t i = 1; i < add.size(); ++i)
            if (add[i].node == add[i - 1].node && add[i].bit == add[i - 1].bit)
                return SeqGraph::kInfeasible; // the select value itself is impossible
        const auto [l, g] = members[m];
        auto merged = mergeGuards(guards[g], add);
        return merged ? member(l, internGuard(std::move(*merged))) : SeqGraph::kInfeasible;
    };
    ops.restrict = [&](std::uint32_t m, const std::vector<SeqGraph::Fact>& facts) {
        return restrictAt(m, facts, 0);
    };
    ops.labelsOnly = [&](std::uint32_t m) {
        return m == SeqGraph::kInfeasible ? m : member(members[m].first, 0);
    };
    // a subsumes b: at least b's labels under at most b's conditions. Sizes and
    // 64-bit masks of the labels and guard facts are necessary conditions that
    // reject most pairs before the sets are compared.
    struct Signature {
        std::uint64_t labelMask = 0, guardMask = 0;
        std::size_t labelCount = 0, guardCount = 0;
        bool known = false;
    };
    std::vector<Signature> signatures;
    auto signatureOf = [&](std::uint32_t m) -> Signature {
        if (m >= signatures.size())
            signatures.resize(members.size());
        Signature& s = signatures[m];
        if (!s.known) {
            const auto [l, g] = members[m];
            const auto& ls = sets.get(l);
            for (const auto x : ls)
                s.labelMask |= std::uint64_t{1} << (static_cast<std::uint64_t>(x) * 0x9E3779B97F4A7C15ULL >> 58);
            for (const auto& f : guards[g]) {
                const std::uint64_t h = (std::uint64_t{f.node} << 33) ^ (std::uint64_t{f.bit} << 9) ^
                                        (std::uint64_t{f.delay} << 1) ^ (f.value ? 1U : 0U);
                s.guardMask |= std::uint64_t{1} << (h * 0x9E3779B97F4A7C15ULL >> 58);
            }
            s.labelCount = ls.size();
            s.guardCount = guards[g].size();
            s.known = true;
        }
        return s;
    };
    // families recur (the same register bits reach many cells): members are
    // interned, so the result for a family never changes
    struct FamilyHash {
        std::size_t operator()(const std::vector<std::uint32_t>& f) const noexcept {
            std::uint64_t h = f.size();
            for (const auto m : f)
                h = (h ^ m) * 0x9E3779B97F4A7C15ULL;
            return static_cast<std::size_t>(h ^ (h >> 29));
        }
    };
    std::unordered_map<std::vector<std::uint32_t>, std::vector<std::uint32_t>, FamilyHash> maximalMemo;
    ops.keepMaximal = [&](std::vector<std::uint32_t>& f) {
        if (auto it = maximalMemo.find(f); it != maximalMemo.end()) {
            f = it->second;
            return;
        }
        if (maximalMemo.size() > 1'000'000)
            maximalMemo.clear();
        auto& kept = maximalMemo[f];
        // subsumption between distinct members is a strict partial order: the
        // members no other member subsumes remain, whatever the order of the checks
        std::vector<Signature> sig;
        sig.reserve(f.size());
        for (const auto m : f)
            sig.push_back(signatureOf(m));
        auto subsumes = [&](std::size_t a, std::size_t b) {
            const Signature& sa = sig[a];
            const Signature& sb = sig[b];
            if (sa.labelCount < sb.labelCount || sa.guardCount > sb.guardCount ||
                (sb.labelMask & ~sa.labelMask) != 0 || (sa.guardMask & ~sb.guardMask) != 0)
                return false;
            const auto [la, ga] = members[f[a]];
            const auto [lb, gb] = members[f[b]];
            return std::ranges::includes(sets.get(la), sets.get(lb)) && std::ranges::includes(guards[gb], guards[ga]);
        };
        std::vector<bool> drop(f.size(), false);
        for (std::size_t i = 0; i < f.size(); ++i)
            for (std::size_t j = 0; j < f.size() && !drop[i]; ++j)
                if (i != j && !drop[j] && subsumes(j, i))
                    drop[i] = true;
        std::size_t k = 0;
        for (std::size_t i = 0; i < f.size(); ++i)
            if (!drop[i])
                f[k++] = f[i];
        f.resize(k);
        kept = f;
    };
    bool forCoUse = false;
    const StageLabels* activeLast = &lastOf;
    ops.either = [&](std::uint32_t a, std::uint32_t b) -> std::uint32_t {
        if (a == SeqGraph::kInfeasible)
            return b;
        // Retain a real alternative when checking co-use. A widened union
        // could promote two mutually exclusive bits to a risk finding.
        if (b == SeqGraph::kInfeasible || a == b || forCoUse)
            return a;
        const auto [la, ga] = members[a];
        const auto [lb, gb] = members[b];
        std::vector<GFact> common;
        std::ranges::set_intersection(guards[ga], guards[gb], std::back_inserter(common));
        return member(sets.unite(la, lb), internGuard(std::move(common)));
    };
    auto wholeOf = [&](std::size_t reg) -> std::uint32_t {
        auto it = labels.find(reg);
        if (it == labels.end())
            return 0;
        auto w = it->second.find(kWhole);
        return w == it->second.end() ? 0 : w->second;
    };
    std::unordered_map<std::size_t, std::set<std::uint32_t>> meetingBits;
    auto isMeetingBit = [&](std::size_t reg, std::uint32_t bit) {
        const auto found = meetingBits.find(reg);
        return found != meetingBits.end() && (found->second.contains(kWhole) || found->second.contains(bit));
    };
    // Preserve the other bits of a packed register when one bit has already met.
    auto forwardedLabels = [&](std::size_t reg, std::uint32_t lo, std::uint32_t hi, bool stopAtMeetingBits) {
        const auto source = labels.find(reg);
        if (source == labels.end())
            return 0U;
        const auto& bits = source->second;
        const auto stopped = stopAtMeetingBits ? meetingBits.find(reg) : meetingBits.end();
        std::uint32_t read = wholeOf(reg);
        if (stopped != meetingBits.end()) {
            const auto& blocked = stopped->second;
            if (blocked.contains(kWhole))
                return 0U;
            if (read != 0) {
                const auto covered = std::distance(blocked.lower_bound(lo), blocked.upper_bound(hi));
                if (static_cast<std::uint64_t>(covered) == static_cast<std::uint64_t>(hi) - lo + 1)
                    read = 0;
            }
        }
        for (auto it = bits.lower_bound(lo); it != bits.end() && it->first <= hi; ++it)
            if (stopped == meetingBits.end() || !stopped->second.contains(it->first))
                read = sets.unite(read, it->second);
        return read;
    };
    auto finalStageLabels = [&](std::size_t reg, std::uint32_t lo, std::uint32_t hi) {
        std::uint32_t id = 0;
        for (auto it = activeLast->lower_bound({reg, lo}); it != activeLast->end() && it->first.first == reg &&
                                                         it->first.second <= hi; ++it)
            for (const auto path : it->second)
                id = sets.unite(id, sets.single(path));
        return id;
    };
    auto plainLabel = [&](std::uint32_t node, std::uint32_t bit) {
        auto id = finalStageLabels(node, bit, bit);
        if (auto it = labels.find(node); it != labels.end()) {
            if (auto b = it->second.find(bit); b != it->second.end())
                id = sets.unite(id, b->second);
        }
        return sets.unite(id, wholeOf(node));
    };
    std::set<StageRef> inProgress;
    // The output co-use walk must not reuse a family proven with a larger
    // remaining register budget.
    auto walkDepth = [&] { return forCoUse ? inProgress.size() : 0U; };
    using Domain = std::vector<std::pair<std::uint32_t, int>>;
    std::map<std::pair<Domain, std::size_t>, SeqGraph::FamilyCache> familyCaches;
    auto cacheFor = [&](std::size_t reg) -> SeqGraph::FamilyCache& {
        Domain key;
        for (const auto& ce : st.domain[reg])
            key.emplace_back(ce.clock.value, static_cast<int>(ce.edge));
        return familyCaches[{std::move(key), walkDepth()}];
    };
    // Family of a register output bit, conditions shifted by one cycle.
    std::map<std::pair<StageRef, std::size_t>, std::vector<std::uint32_t>> familyMemo;
    std::map<StageRef, std::vector<std::uint32_t>> wordFamilies;
    auto wordFamily = [&](const StageRef& ref, const std::vector<std::size_t>& ids) {
        auto [cached, inserted] = wordFamilies.try_emplace(ref);
        auto& family = cached->second;
        if (inserted) {
            for (const auto id : ids) {
                const auto& chain = wordBits[id].chain->stages;
                auto live = member(sets.single(id), 0);
                auto cycles = static_cast<std::uint32_t>(chain.size());
                // A synchronous reset in any stage can replace its input.
                // Account for when that stage loaded before labelling the output.
                for (const auto& [reg, unused] : chain) {
                    if (const auto off = st.sg.syncResetFacts(reg, false))
                        live = restrictAt(live, *off, cycles);
                    if (const auto on = st.sg.syncResetFacts(reg, true))
                        family.push_back(restrictAt(0, *on, cycles));
                    --cycles;
                }
                family.push_back(live);
            }
            std::erase(family, SeqGraph::kInfeasible);
            std::ranges::sort(family);
            family.erase(std::unique(family.begin(), family.end()), family.end());
            if (family.empty())
                family.push_back(0);
        }
        return family;
    };
    std::size_t evalDomainOf = 0; // register whose clock domain the walk is in
    std::optional<std::uint32_t> outputDepth;
    ops.leaf = [&](std::uint32_t node, std::uint32_t bit) -> std::vector<std::uint32_t> {
        // labels only mean something inside the destination domain
        if (st.domain[node] != st.domain[evalDomainOf])
            return {0};
        const StageRef ref{node, bit};
        if (forCoUse)
            if (const auto found = activeLast->find(ref); found != activeLast->end())
                return wordFamily(ref, found->second);
        if (outputDepth && (*outputDepth == 0 || (!forCoUse && isMeetingBit(node, bit))))
            return {member(finalStageLabels(node, bit, bit), 0)};
        const auto key = std::pair{ref, walkDepth()};
        if (auto it = familyMemo.find(key); it != familyMemo.end())
            return it->second;
        const std::uint32_t plain = member(plainLabel(node, bit), 0);
        // synchronizer outputs, unlabeled registers, latches, loops and deep
        // register nesting: as is
        if (plain == 0 || activeLast->contains(ref) || !st.isRegister(node) || !labels.contains(node))
            return {plain};
        const auto depthLimit = forCoUse ? outputDepth.value_or(0) : 2U;
        if (inProgress.contains(ref) || inProgress.size() >= depthLimit)
            return {forCoUse ? 0U : plain};
        inProgress.insert(ref);
        auto fam = st.sg.dataAlternatives(node, bit, ops, cacheFor(evalDomainOf));
        inProgress.erase(ref);
        std::vector<std::uint32_t> out;
        const bool holds = !st.sg.pinBits(node, Pin::Enable).empty();
        const std::uint32_t whole = member(wholeOf(node), 0);
        // one cycle later: conditions refer to one more cycle back
        auto shift = [&](std::uint32_t m) {
            if (m == SeqGraph::kInfeasible)
                return m;
            const auto [l, g] = members[m];
            if (holds || g == 0) // a register that may hold keeps no conditions
                return member(l, 0);
            std::vector<GFact> sg = guards[g];
            for (auto& f : sg)
                ++f.delay;
            return member(l, internGuard(std::move(sg)));
        };
        const auto srstOff = st.sg.syncResetFacts(node, false);
        if (!fam)
            out = {forCoUse ? 0U : plain};
        else
            for (auto m : *fam) {
                if (srstOff) // the data input is taken while the reset is inactive
                    m = ops.restrict(m, *srstOff);
                out.push_back(ops.unite(shift(m), whole));
            }
        if (const auto srstOn = st.sg.syncResetFacts(node, true))
            out.push_back(ops.unite(shift(ops.restrict(0, *srstOn)), whole)); // the reset value
        std::erase(out, SeqGraph::kInfeasible);
        std::ranges::sort(out);
        out.erase(std::unique(out.begin(), out.end()), out.end());
        if (out.empty())
            out = {forCoUse ? 0U : plain};
        familyMemo.emplace(key, out);
        return out;
    };
    struct MeetingSet {
        std::uint32_t labels;
        std::uint32_t depth;
    };
    auto addMeeting = [](std::vector<MeetingSet>& meetings, std::uint32_t set, std::uint32_t depth) {
        if (std::ranges::find(meetings, set, &MeetingSet::labels) == meetings.end())
            meetings.push_back({set, depth});
    };
    std::map<std::size_t, std::vector<MeetingSet>> points; // register -> label sets of its meeting bits
    auto meeting = [&](std::size_t reg, std::uint32_t depth) {
        evalDomainOf = reg;
        const auto bl = labels[reg]; // copy: lookups below may add entries
        const auto whole = bl.contains(kWhole) ? bl.at(kWhole) : 0U;
        for (const auto& [bit, id] : bl) {
            if (isMeetingBit(reg, bit) || (bit == kWhole && bl.size() > 1))
                continue;
            const auto all = sets.unite(id, whole);
            if (!meets(all))
                continue;
            if (bit != kWhole)
                if (const auto fam = st.sg.dataAlternatives(reg, bit, ops, cacheFor(reg))) {
                    for (const auto m : *fam) {
                        // a refinement of the union found by the propagation, never more
                        const auto l = sets.intersect(sets.unite(members[m].first, whole), all);
                        if (meets(l)) {
                            addMeeting(points[reg], l, depth);
                            meetingBits[reg].insert(bit);
                        }
                    }
                    continue;
                }
            addMeeting(points[reg], all, depth);
            meetingBits[reg].insert(bit);
        }
    };

    auto clearFamilies = [&] {
        familyMemo.clear();
        for (auto& [key, cache] : familyCaches)
            cache.clear();
    };
    std::map<std::size_t, std::vector<MeetingSet>> outputPoints; // output bit index -> meeting label sets
    auto inspectOutputs = [&](std::uint32_t depth, const auto& qualifies, const auto& record) {
        clearFamilies();
        outputDepth = depth;
        for (std::size_t index = 0; index < outputs.size(); ++index) {
            st.checkpoint();
            const auto& out = outputs[index];
            std::vector<std::pair<std::size_t, std::uint32_t>> byDomain;
            ConeEntry scratch;
            for (const auto& source : st.sg.entries(out.input, scratch)) {
                auto read = finalStageLabels(source.node, source.lo, source.hi);
                if (depth != 0)
                    read = sets.unite(read, forwardedLabels(source.node, source.lo, source.hi, !forCoUse));
                if (read == 0)
                    continue;
                auto group = std::ranges::find_if(byDomain, [&](const auto& entry) {
                    return st.domain[entry.first] == st.domain[source.node];
                });
                if (group == byDomain.end())
                    group = byDomain.emplace(byDomain.end(), source.node, 0);
                group->second = sets.unite(group->second, read);
            }
            for (const auto& [reg, labelsAtOutput] : byDomain) {
                if (!qualifies(labelsAtOutput))
                    continue;
                evalDomainOf = reg;
                const auto root = st.view.padInternal(out.port).value_or(out.port);
                if (const auto alternatives = st.sg.bitAlternatives(root, ops, cacheFor(reg))) {
                    for (const auto m : *alternatives) {
                        const auto l = sets.intersect(members[m].first, labelsAtOutput);
                        if (qualifies(l))
                            record(index, l, depth);
                    }
                }
                else if (!forCoUse)
                    record(index, labelsAtOutput, depth);
            }
        }
        outputDepth.reset();
        clearFamilies();
    };

    auto propagate = [&](const std::vector<std::size_t>& current, bool forOutput) {
        struct PendingLabels {
            std::size_t reg;
            std::uint32_t lo, hi, labels;
        };
        std::vector<std::uint32_t> query;
        for (const auto reg : current)
            if (forOutput || !points.contains(reg))
                query.push_back(SeqGraph::registerNode(reg));
        std::ranges::sort(query);
        st.queryConsumers(query);
        std::vector<std::size_t> next;
        std::vector<PendingLabels> propagated;
        for (const auto n : query) {
            st.checkpoint();
            const std::size_t reg = n;
            for (const auto& c : st.consumersOf(reg)) {
                if (c.pin == Pin::AsyncReset || st.domain[c.reg] != st.domain[reg] || c.reg == reg)
                    continue;
                const auto read = forwardedLabels(reg, c.lo, c.hi, forOutput && !forCoUse);
                if (read == 0)
                    continue;
                const auto [lo, hi] = pinRange(c);
                if (forOutput)
                    propagated.push_back({c.reg, lo, hi, read});
                else if (addSet(c.reg, lo, hi, read))
                    next.push_back(c.reg);
            }
        }
        // The output depth counts actual registers, so apply each output wave together.
        for (const auto& change : propagated) {
            st.checkpoint();
            if (addSet(change.reg, change.lo, change.hi, change.labels))
                next.push_back(change.reg);
        }
        std::ranges::sort(next);
        next.erase(std::unique(next.begin(), next.end()), next.end());
        return next;
    };

    // Only the output pass needs the earlier label sets at each depth.
    const bool followOutputRegisters = !outputs.empty() && !frontier.empty() && st.opt.reconvergenceDepth != 0;
    auto outputLabels = followOutputRegisters ? labels : decltype(labels){};
    auto outputFrontier = followOutputRegisters ? frontier : std::vector<std::size_t>{};
    for (const auto reg : frontier)
        meeting(reg, 0);
    for (std::uint32_t depth = 1; depth <= st.opt.reconvergenceDepth && !frontier.empty(); ++depth) {
        frontier = propagate(frontier, false);
        clearFamilies(); // labels grew
        for (const auto reg : frontier)
            if (!points.contains(reg))
                meeting(reg, depth);
    }

    // A direct output adds no register level. The outputs of the first readers
    // are one level past the final synchronizer stage.
    auto inspectOutputLevels = [&](std::vector<std::size_t> readers, const auto& qualifies, const auto& record) {
        inspectOutputs(0, qualifies, record);
        for (std::uint32_t depth = 1; depth <= st.opt.reconvergenceDepth && !readers.empty(); ++depth) {
            inspectOutputs(depth, qualifies, record);
            if (depth < st.opt.reconvergenceDepth)
                readers = propagate(readers, true);
        }
    };
    labels = std::move(outputLabels);
    inspectOutputLevels(std::move(outputFrontier), meets, [&](std::size_t index, std::uint32_t set, std::uint32_t depth) {
        addMeeting(outputPoints[index], set, depth);
    });

    if (std::ranges::any_of(wordBits, [&](const WordBit& bit) { return !paths[bit.path].bitsCombined; })) {
        // In this pass a label identifies a source bit, including when one
        // CDC path represents the entire synchronizer vector.
        forCoUse = true;
        activeLast = &wordLastOf;
        labels.clear();
        auto readers = st.opt.reconvergenceDepth == 0 ? std::vector<std::size_t>{} : seedReaders(wordLastOf, false);
        using Word = std::tuple<std::uint32_t, std::uint32_t, int>;
        auto wordOf = [&](const WordBit& bit) {
            const auto& p = paths[bit.path];
            return Word{p.srcNode, p.dstClock.clock.value, static_cast<int>(p.dstClock.edge)};
        };
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> combined;
        auto combinedPaths = [&](std::uint32_t set) -> const std::vector<std::size_t>& {
            auto [found, inserted] = combined.try_emplace(set);
            if (!inserted || sets.get(set).size() < 2)
                return found->second;
            std::map<Word, std::uint32_t> firstBits;
            std::set<Word> combinedWords;
            for (const auto id : sets.get(set)) {
                const auto& bit = wordBits[id];
                const auto word = wordOf(bit);
                const auto [first, fresh] = firstBits.try_emplace(word, bit.sourceBit);
                if (!fresh && first->second != bit.sourceBit)
                    combinedWords.insert(word);
            }
            for (const auto id : sets.get(set))
                if (combinedWords.contains(wordOf(wordBits[id])))
                    found->second.push_back(wordBits[id].path);
            return found->second;
        };
        auto hasNewCoUse = [&](std::uint32_t set) {
            return std::ranges::any_of(combinedPaths(set), [&](std::size_t path) { return !paths[path].bitsCombined; });
        };
        inspectOutputLevels(std::move(readers), hasNewCoUse,
                            [&](std::size_t index, std::uint32_t set, std::uint32_t depth) {
                                for (const auto path : combinedPaths(set)) {
                                    auto& p = paths[path];
                                    if (p.bitsCombined)
                                        continue;
                                    p.bitsCombined = true;
                                    p.notes.push_back("synchronized source bits are used together at top-level output '" +
                                                      st.view.name(outputs[index].port) + "' (register depth " +
                                                      std::to_string(depth) + ")");
                                }
                            });
    }

    // Pointers, requests and acknowledges of FIFOs and handshakes: signals the
    // protocol combines on purpose (other flags of the same scope are not).
    std::unordered_set<std::size_t> roles;
    for (const auto& [d, q] : st.qualifierPath)
        if (paths[d].syncType == SyncType::Handshake || paths[d].syncType == SyncType::AsyncFifo)
            roles.insert(q);
    for (const auto& [d, a] : st.ackPath)
        roles.insert(a);
    auto protocolMember = [&](std::size_t k) {
        const auto t = paths[k].syncType;
        return t == SyncType::Gray || t == SyncType::Handshake || t == SyncType::AsyncFifo || roles.contains(k);
    };

    // Each path gets one record per meeting point, listing at most kMaxListed partners.
    auto reportMeeting = [&](const std::string& name, const SourceLocation& location,
                             const std::vector<MeetingSet>& meetingSets, bool topLevelOutput) {
        struct Partners {
            std::vector<std::size_t> listed;
            std::size_t count = 0;
            std::uint32_t depth = std::numeric_limits<std::uint32_t>::max();
        };
        std::unordered_map<std::size_t, Partners> partners;
        for (const auto& meetingSet : meetingSets) {
            const auto& l = sets.get(meetingSet.labels);
            const auto counts = partnerCounts(l);
            for (std::size_t i = 0; i < l.size(); ++i) {
                if (counts[i] == 0)
                    continue;
                const auto pa = l[i];
                auto& details = partners[pa];
                auto& shown = details.listed;
                for (std::size_t k = 0; k < l.size() && shown.size() < kMaxListed; ++k)
                    if (related(pa, l[k]) && std::ranges::find(shown, l[k]) == shown.end())
                        shown.push_back(l[k]);
                details.count = std::max(details.count, counts[i]); // over all meeting bits (lower bound)
                details.depth = std::min(details.depth, meetingSet.depth);
            }
        }
        for (auto& [pa, details] : partners) {
            auto& shown = details.listed;
            if (shown.empty() || paths[pa].reconvergences.size() >= 4)
                continue;
            // inside one asynchronous FIFO or handshake the synchronized
            // signals are combined by the protocol itself
            const auto sp = paths[pa].structure;
            if (sp != kNoIndex &&
                (st.result->structures[sp].type == SyncType::AsyncFifo ||
                 st.result->structures[sp].type == SyncType::Handshake) &&
                protocolMember(pa) &&
                std::ranges::all_of(shown, [&](std::size_t k) {
                    return paths[k].structure == sp && protocolMember(k);
                })) {
                paths[pa].notes.push_back("reconverges at '" + name + "' with other synchronized signals "
                                          "of the same " + std::string(toString(st.result->structures[sp].type)) +
                                          " structure (part of its protocol, not reported)");
                continue;
            }
            Reconvergence rv;
            rv.at = name;
            rv.loc = location;
            rv.depth = details.depth;
            rv.topLevelOutput = topLevelOutput;
            std::ranges::sort(shown);
            rv.paths = std::move(shown);
            rv.partners = std::max(details.count, rv.paths.size());
            paths[pa].reconvergences.push_back(std::move(rv));
        }
    };
    for (const auto& [reg, meetingSets] : points)
        reportMeeting(nodes[reg].name, nodes[reg].loc, meetingSets, false);
    for (const auto& [index, meetingSets] : outputPoints) {
        st.checkpoint();
        const auto port = outputs[index].port;
        reportMeeting(st.view.name(port), st.view.bodyOf(port.inst).net(port.net).loc, meetingSets, true);
    }
    st.result->stats.reconvergencePoints = points.size() + outputPoints.size();
}

// ----------------------------------------------------------------------
// Structures
// ----------------------------------------------------------------------

void buildStructures(State& st) {
    auto& res = *st.result;
    auto& paths = res.paths;
    auto add = [&](SyncType type, const CdcPath& main) -> std::size_t {
        SyncStructure s;
        s.id = res.structures.size();
        s.type = type;
        s.name = main.dstName;
        s.srcClock = main.srcClockName;
        s.dstClock = main.dstClockName;
        s.status = main.syncStatus;
        s.registers = main.syncRegisters;
        res.structures.push_back(std::move(s));
        return res.structures.size() - 1;
    };
    auto attach = [&](std::size_t s, std::size_t pathId) {
        auto& v = res.structures[s].paths;
        if (std::ranges::find(v, pathId) == v.end())
            v.push_back(pathId);
        if (paths[pathId].structure == kNoIndex)
            paths[pathId].structure = s;
    };

    // Bits of one Gray value with separate synchronizers belong together.
    std::map<std::tuple<std::size_t, std::uint32_t, int>, std::vector<std::size_t>> graySiblings;
    for (std::size_t i = 0; i < paths.size(); ++i)
        if (paths[i].syncType == SyncType::Gray)
            graySiblings[{paths[i].srcNode, paths[i].dstClock.clock.value, static_cast<int>(paths[i].dstClock.edge)}]
                .push_back(i);
    auto siblings = [&](std::size_t i) -> std::vector<std::size_t> {
        const CdcPath& p = paths[i];
        if (p.syncType != SyncType::Gray)
            return {i};
        return graySiblings[{p.srcNode, p.dstClock.clock.value, static_cast<int>(p.dstClock.edge)}];
    };

    // Handshakes and FIFOs first: they include their request/acknowledge paths.
    std::map<std::tuple<SyncType, std::size_t, std::size_t>, std::size_t> protocol;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        st.checkpoint();
        const CdcPath& p = paths[i];
        if (p.syncType != SyncType::Handshake && p.syncType != SyncType::AsyncFifo)
            continue;
        const std::size_t r = st.qualifierPath.at(i);
        const std::size_t k = st.ackPath.at(i);
        const auto key = std::make_tuple(p.syncType, r, k);
        auto it = protocol.find(key);
        if (it == protocol.end()) {
            const std::size_t s = add(p.syncType, p);
            auto& sv = res.structures[s];
            sv.name = p.syncType == SyncType::AsyncFifo ? p.srcName : paths[r].srcName;
            sv.registers.clear();
            for (const auto& n : {paths[r].srcName, paths[k].srcName})
                sv.registers.push_back(n);
            sv.notes.push_back((p.syncType == SyncType::AsyncFifo ? "write pointer: " : "request: ") +
                               paths[r].srcName + " -> " + paths[r].dstName);
            sv.notes.push_back((p.syncType == SyncType::AsyncFifo ? "read pointer: " : "acknowledge: ") +
                               paths[k].srcName + " -> " + paths[k].dstName);
            it = protocol.emplace(key, s).first;
        }
        attach(it->second, i);
        for (const auto x : siblings(r))
            attach(it->second, x);
        for (const auto x : siblings(k))
            attach(it->second, x);
        res.structures[it->second].registers.push_back(p.dstName);
    }
    // The other crossings of an asynchronous FIFO instance (further pointers,
    // update/acknowledge flags, reset synchronizers between the same two
    // clocks, inside the instance of its memory) belong to the FIFO.
    // Index static eligibility once instead of scanning all paths per FIFO.
    // Ownership is still checked when attaching: an earlier FIFO may claim a path.
    std::vector<std::size_t> pathsBySource, scopedPaths;
    bool sourceIndexReady = false;
    const auto sourceName = [&](std::size_t id) -> const std::string& { return paths[id].srcName; };
    for (std::size_t s = 0; s < res.structures.size(); ++s) {
        st.checkpoint();
        if (res.structures[s].type != SyncType::AsyncFifo || res.structures[s].paths.empty())
            continue;
        const CdcPath& m = paths[res.structures[s].paths.front()];
        const auto dot = m.srcName.rfind('.');
        if (dot == std::string::npos)
            continue;
        const std::string scope = m.srcName.substr(0, dot + 1);
        // only a FIFO instance of its own: in the top module the scope would take everything
        if (std::ranges::count(scope, '.') < 2)
            continue;
        if (!sourceIndexReady) {
            pathsBySource.reserve(paths.size());
            for (std::size_t i = 0; i < paths.size(); ++i) {
                st.checkpoint();
                if (paths[i].syncType != SyncType::None && paths[i].pin != Pin::AsyncReset)
                    pathsBySource.push_back(i);
            }
            std::ranges::sort(pathsBySource, std::less{}, sourceName);
            sourceIndexReady = true;
        }
        scopedPaths.clear();
        for (auto it = std::ranges::lower_bound(pathsBySource, scope, std::less{}, sourceName);
             it != pathsBySource.end() && paths[*it].srcName.starts_with(scope); ++it) {
            st.checkpoint();
            if (paths[*it].dstName.starts_with(scope))
                scopedPaths.push_back(*it);
        }
        // Preserve the original attachment order, including overlapping scopes.
        std::ranges::sort(scopedPaths);
        for (const auto i : scopedPaths) {
            st.checkpoint();
            const CdcPath& p = paths[i];
            // a pointer handshake of the same FIFO (frame commit) joins it as well
            if (p.structure != kNoIndex && res.structures[p.structure].type != SyncType::Handshake)
                continue;
            const bool sameClocks = (st.related(p.srcClock, m.srcClock) && st.related(p.dstClock, m.dstClock)) ||
                                    (st.related(p.srcClock, m.dstClock) && st.related(p.dstClock, m.srcClock));
            if (sameClocks) {
                paths[i].structure = kNoIndex; // the FIFO is the enclosing structure
                attach(s, i);
            }
        }
    }
    for (std::size_t i = 0; i < paths.size(); ++i) {
        st.checkpoint();
        const CdcPath& p = paths[i];
        if (p.syncType == SyncType::None || p.structure != kNoIndex)
            continue;
        const std::size_t s = add(p.syncType, p);
        if (p.syncType == SyncType::QualifiedData) {
            res.structures[s].registers.insert(res.structures[s].registers.begin(), p.dstName);
            if (auto q = st.qualifierPath.find(i); q != st.qualifierPath.end())
                res.structures[s].notes.push_back("qualifier synchronized from '" + paths[q->second].srcName + "'");
        }
        const auto sib = siblings(i);
        if (sib.size() > 1) {
            res.structures[s].name = p.srcName;
            res.structures[s].notes.push_back(std::to_string(sib.size()) +
                                              " bits with separate synchronizers form one Gray value");
        }
        for (const auto x : sib)
            if (paths[x].structure == kNoIndex)
                attach(s, x);
    }
}

} // namespace opencdc::cdc::detail
