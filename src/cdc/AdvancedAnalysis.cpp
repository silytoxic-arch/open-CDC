// Stage-5 CDC analysis passes: reset synchronizers, protocol synchronizers
// (toggle, Gray, handshake, asynchronous FIFO), reconvergence and the other
// structural facts the stage-5 rules judge. See docs/architecture.md §6/§7.

#include "cdc/AnalyzerState.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <map>
#include <set>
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

bool isChainType(SyncType t) {
    return t == SyncType::TwoFlop || t == SyncType::ThreeFlop || t == SyncType::MultiFlop || t == SyncType::Toggle ||
           t == SyncType::Gray;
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

struct ResetWalk {
    std::vector<StageRef> stages;
    std::vector<std::size_t> others; ///< per stage: readers other than the next stage
    std::vector<std::uint32_t> arst; ///< asynchronous reset sources of the first stage
    bool done = false;
};

enum class ResetCheck { Verified, Unverified, Failed }; ///< strongest result last

ResetCheck sameResetAssertion(const State& st, std::size_t first, std::size_t next) {
    if (first == next)
        return ResetCheck::Verified;
    const auto [ai, ar] = st.sg.localRegister(first);
    const auto [bi, br] = st.sg.localRegister(next);
    const auto& a = st.view.bodyOf(ai).registers[ar].asyncResets;
    const auto& b = st.view.bodyOf(bi).registers[br].asyncResets;
    if (a.size() != b.size())
        return ResetCheck::Unverified;

    ResetCheck result = ResetCheck::Verified;
    const ResetCheck oppositePolarity = a.size() == 1 ? ResetCheck::Failed : ResetCheck::Unverified;
    const auto aPins = st.sg.pinBits(first, Pin::AsyncReset);
    const auto bPins = st.sg.pinBits(next, Pin::AsyncReset);
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (aPins[i].isDirect() && bPins[i].isDirect()) {
            if (aPins[i].directNode != bPins[i].directNode || aPins[i].directBit != bPins[i].directBit) {
                result = ResetCheck::Unverified;
                continue;
            }
            const bool aActiveHigh = a[i].activeHigh != aPins[i].directInverted;
            const bool bActiveHigh = b[i].activeHigh != bPins[i].directInverted;
            if (aActiveHigh != bActiveHigh)
                return oppositePolarity;
            continue;
        }
        const auto aBit = st.view.bitOf(ai, a[i].signal, 0);
        const auto bBit = st.view.bitOf(bi, b[i].signal, 0);
        if (aBit && bBit) {
            const auto aDriver = st.view.driver(*aBit);
            const auto bDriver = st.view.driver(*bBit);
            if (aDriver.kind == DriverKind::Cell && bDriver.kind == DriverKind::Cell && aDriver.bit == bDriver.bit) {
                if (a[i].activeHigh != b[i].activeHigh)
                    return oppositePolarity;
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

ResetCheck resetReleaseSequence(const State& st, const ResetWalk& walk) {
    std::optional<Logic> released;
    ResetCheck result = ResetCheck::Verified;
    for (std::size_t i = 0; i < walk.stages.size(); ++i) {
        const auto [reg, bit] = walk.stages[i];
        const auto [inst, local] = st.sg.localRegister(reg);
        const auto& flop = st.view.bodyOf(inst).registers[local];
        if (i == 0)
            released = knownResetValue(st.view, inst, flop.d, bit);
        else if (released && st.sg.pinBits(reg, Pin::Data)[bit].directInverted)
            released = *released == Logic::L1 ? Logic::L0 : Logic::L1;

        for (const auto& reset : flop.asyncResets) {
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

void recordResetCheck(ResetChain& chain, const char* text, ResetCheck result) {
    if (result == ResetCheck::Unverified)
        chain.unverified.emplace_back(text);
    else
        chain.conditions.push_back({text, result == ResetCheck::Verified});
}

ResetCheck resetCheck(const ResetChain& chain) {
    if (!chain.ok())
        return ResetCheck::Failed;
    return chain.unverified.empty() ? ResetCheck::Verified : ResetCheck::Unverified;
}

} // namespace

void findResetSynchronizers(State& st) {
    const auto& sg = st.sg;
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

    for (std::uint32_t depth = 0; depth < kMaxStages; ++depth) {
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
            for (const auto& c : st.consumersOf(curReg)) {
                if (curBit < c.lo || curBit > c.hi)
                    continue;
                const bool link = c.pin == Pin::Data && c.direct && c.directBit == curBit &&
                                  st.domain[c.reg] == st.domain[curReg] && !(c.reg == curReg && c.bit == curBit) &&
                                  std::ranges::none_of(w.stages, [&](const StageRef& s) {
                                      return s.first == c.reg && s.second == c.bit;
                                  }) &&
                                  sg.pinBits(c.reg, Pin::Enable).empty() &&
                                  sourceNodes(sg, sg.pinBits(c.reg, Pin::AsyncReset)) == w.arst;
                if (link && !next)
                    next = &c;
                else
                    others += c.bitEnd - c.bit + 1;
            }
            w.others.push_back(others);
            if (!next || w.stages.size() >= kMaxStages) {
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
        for (const auto& c : st.consumersOf(lastReg))
            if (c.pin == Pin::AsyncReset && lastBit >= c.lo && lastBit <= c.hi)
                protectedRegs.insert(c.reg);
        // A lone constant flop is a reset synchronizer only if it drives resets.
        if (w.stages.size() < 2 && protectedRegs.empty())
            continue;
        bool middleFanout = false;
        for (std::size_t s = 0; s + 1 < w.stages.size(); ++s)
            if (s < w.others.size() && w.others[s] > 0)
                middleFanout = true;
        ResetChain rc;
        rc.stages = w.stages;
        rc.protectedRegisters = protectedRegs.size();
        rc.conditions.push_back({"the first stage has no data-domain source", true});
        ResetCheck commonReset = ResetCheck::Verified;
        for (const auto& stage : w.stages)
            commonReset = std::max(commonReset, sameResetAssertion(st, w.stages.front().first, stage.first));
        recordResetCheck(rc, "all stages share the same asynchronous reset assertion", commonReset);
        recordResetCheck(rc, "each stage's asynchronous reset value differs from its released value",
                         resetReleaseSequence(st, w));
        rc.conditions.push_back({"at least " + std::to_string(st.opt.minSyncStages) + " stages (found " +
                                     std::to_string(w.stages.size()) + ")",
                                 w.stages.size() >= st.opt.minSyncStages});
        rc.conditions.push_back({"stages before the last drive only the next stage", !middleFanout});
        rc.conditions.push_back({"all stages are clocked by the same clock and edge", true});
        const std::size_t idx = st.resetChains.size();
        const ResetCheck check = resetCheck(rc);
        for (const auto& stage : rc.stages) {
            auto [it, inserted] = st.resetChainOf.try_emplace(stage.first, idx);
            // One word-level register can contain several bit-level chains.
            // A passing bit must not hide a failing or unverified bit.
            if (!inserted && it->second != idx && check > resetCheck(st.resetChains[it->second]))
                it->second = idx;
        }
        st.resetChains.push_back(std::move(rc));
    }
    st.result->stats.resetSynchronizers = st.resetChains.size();
}

void classifyResetPaths(State& st) {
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
        if (auto it = st.resetChainOf.find(p.dstRegister); it != st.resetChainOf.end()) {
            const ResetChain& rc = st.resetChains[it->second];
            p.syncType = SyncType::ResetSync;
            p.syncStages = static_cast<std::uint32_t>(rc.stages.size());
            p.conditions = rc.conditions;
            p.unverified = rc.unverified;
            for (const auto& [reg, bit] : rc.stages)
                p.syncRegisters.push_back(st.stageName(reg, bit));
            switch (resetCheck(rc)) {
                case ResetCheck::Verified: p.syncStatus = SyncStatus::NecessaryConditionsVerified; break;
                case ResetCheck::Unverified: p.syncStatus = SyncStatus::ProtocolUnverified; break;
                case ResetCheck::Failed: p.syncStatus = SyncStatus::StructureRecognized; break;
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
            if (p.pin != Pin::Data || !isChainType(p.syncType) || !st_.isRegister(p.srcNode) ||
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
                p.unverified.push_back("the binary value encoded in Gray must change by at most one per source "
                                       "clock (could not be proven from its logic)");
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
            if (p.pin != Pin::Data || !isChainType(p.syncType) || p.srcUnclocked)
                continue;
            if (p.width == 1)
                ackBySource_[p.srcNode].push_back(k);
            if (p.syncType == SyncType::Gray)
                grayBySource_[p.srcNode].push_back(k);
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

    /// Registers within `depth` destination-domain register levels downstream
    /// of `from` (through data and enable pins), using the consumer cache.
    std::unordered_set<std::uint32_t> downstream(const std::unordered_set<std::uint32_t>& from, std::uint32_t depth) {
        std::unordered_set<std::uint32_t> seen(from.begin(), from.end());
        std::vector<std::uint32_t> level(from.begin(), from.end());
        for (std::uint32_t d = 0; d < depth && !level.empty(); ++d) {
            st_.queryConsumers(level);
            std::vector<std::uint32_t> next;
            for (const auto n : level)
                for (const auto& c : st_.consumersOf(n))
                    if ((c.pin == Pin::Data || c.pin == Pin::Enable) && st_.domain[c.reg] == st_.domain[n] &&
                        seen.insert(SeqGraph::registerNode(c.reg)).second)
                        next.push_back(SeqGraph::registerNode(c.reg));
            level = std::move(next);
        }
        return seen;
    }

    /// Registers in the control cone (enable, select) of register `g`, up
    /// to `depth` register levels upstream in its clock domain.
    std::unordered_set<std::uint32_t> controlCone(std::size_t g, std::uint32_t depth) const {
        std::unordered_set<std::uint32_t> seen;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> work{{SeqGraph::registerNode(g), 0}};
        for (std::size_t w = 0; w < work.size(); ++w) {
            const auto [node, d] = work[w];
            if (!st_.isRegister(node) || d > depth)
                continue;
            for (const Pin pin : {Pin::Enable, Pin::Data}) {
                ConeEntry scratch;
                for (const auto& bi : st_.sg.pinBits(node, pin))
                    for (const auto& e : st_.sg.entries(bi, scratch)) {
                        const bool control = pin == Pin::Enable || (e.flags & ConeEntry::kSelect) != 0 || d > 0;
                        if (control && seen.insert(e.node).second && st_.domain[e.node] == st_.domain[g])
                            work.emplace_back(e.node, d + 1);
                    }
            }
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
            // clock that starts at a request-synchronizer stage (ack =
            // synchronized req), or at a register up to two levels after it.
            std::unordered_set<std::uint32_t> reqStages;
            for (const auto& c : st_.chains[r])
                for (const auto& [reg, bit] : c.stages)
                    reqStages.insert(SeqGraph::registerNode(reg));
            std::optional<std::size_t> best;
            auto pick = [&](const std::unordered_set<std::uint32_t>& sources) {
                std::vector<std::uint32_t> sorted(sources.begin(), sources.end());
                std::ranges::sort(sorted); // deterministic choice
                for (const auto n : sorted)
                    if (auto it = ackBySource_.find(n); it != ackBySource_.end())
                        for (const auto k : it->second)
                            if (!best && backMatches(k))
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
            return c.syncType == SyncType::Gray ||
                   (c.width > 1 && (c.syncType == SyncType::Handshake || c.syncType == SyncType::QualifiedData));
        };
        // The qualifier itself is the write pointer, or (frame FIFOs) a 1-bit
        // update flag next to a pointer that crosses into a register of the
        // read data's control cone.
        const auto cone = controlCone(d.dstRegister, 2);
        const CdcPath* wptr = isPointer(req) ? &req : nullptr;
        if (!wptr)
            for (std::size_t k = 0; k < paths.size() && !wptr; ++k) {
                const CdcPath& c = paths[k];
                if (k != i && c.pin == Pin::Data && isPointer(c) && st_.related(c.srcClock, d.srcClock) &&
                    st_.related(c.dstClock, d.dstClock) && st_.sg.nodes()[c.srcNode].elemWidth == 0 &&
                    cone.contains(SeqGraph::registerNode(c.dstRegister)))
                    wptr = &c;
            }
        const bool grayPtr = wptr && wptr->syncType == SyncType::Gray;
        if (wptr) {
            // the read pointer returning as Gray: a register of the cone, or
            // (frame FIFOs compare the binary pointer) one computed from it
            auto fedByCone = [&](std::uint32_t n) {
                if (!st_.isRegister(n))
                    return false;
                ConeEntry scratch;
                for (const auto& bi : st_.sg.pinBits(n, Pin::Data))
                    for (const auto& e : st_.sg.entries(bi, scratch))
                        if (cone.contains(e.node))
                            return true;
                return false;
            };
            std::optional<std::size_t> backPath;
            std::vector<std::uint32_t> sorted(cone.begin(), cone.end());
            std::ranges::sort(sorted);
            for (const auto n : sorted)
                if (auto it = grayBySource_.find(n); it != grayBySource_.end() && !backPath)
                    for (const auto k : it->second)
                        if (!backPath && backMatches(k))
                            backPath = k;
            if (!backPath) {
                std::vector<std::uint32_t> sources;
                for (const auto& [n, ks] : grayBySource_)
                    sources.push_back(n);
                std::ranges::sort(sources);
                for (const auto n : sources)
                    if (!backPath && st_.domain[n] == st_.domain[d.dstRegister] && fedByCone(n))
                        for (const auto k : grayBySource_.at(n))
                            if (!backPath && backMatches(k))
                                backPath = k;
            }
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
    std::unordered_map<std::uint32_t, std::vector<std::size_t>> grayBySource_;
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
        if (p.pin != Pin::Data || !isChainType(p.syncType) || st.isConstantDataFlop(p.srcNode))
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
        for (std::size_t i = 0; i < paths.size(); ++i) {
            st.checkpoint();
            const CdcPath& p = paths[i];
            if (p.syncType == SyncType::None || p.pin == Pin::AsyncReset)
                continue;
            // a pointer handshake of the same FIFO (frame commit) joins it as well
            if (p.structure != kNoIndex && res.structures[p.structure].type != SyncType::Handshake)
                continue;
            const bool sameClocks = (st.related(p.srcClock, m.srcClock) && st.related(p.dstClock, m.dstClock)) ||
                                    (st.related(p.srcClock, m.dstClock) && st.related(p.dstClock, m.srcClock));
            if (sameClocks && p.srcName.starts_with(scope) && p.dstName.starts_with(scope)) {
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
