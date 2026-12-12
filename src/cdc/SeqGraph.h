#pragma once

#include "cdc/CdcModel.h"
#include "core/Diagnostic.h"
#include "core/Progress.h"
#include "graph/ConstantEvaluator.h"
#include "graph/DesignView.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace opencdc::cdc {

/// One upstream source of a register input bit, aggregated per source node.
struct ConeEntry {
    static constexpr std::uint8_t kLogic = 1;  ///< passes combinational logic (other than inverters)
    static constexpr std::uint8_t kSelect = 2; ///< passes a mux select or an array index

    std::uint32_t node = 0;
    std::uint32_t lo = 0; ///< source bit hull [lo, hi]
    std::uint32_t hi = 0;
    std::uint8_t flags = 0;
};

/// Upstream information of one register input bit.
struct BitInput {
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;
    /// `cone` value meaning "the single direct source, no interned set" (saves
    /// one interned set per plain-wire register bit).
    static constexpr std::uint32_t kDirectCone = 0xFFFFFFFEu;

    std::uint32_t cone = 0;            ///< interned source set id (0 = empty), or kDirectCone
    std::uint32_t directNode = kNone;  ///< set if the bit is a plain wire (or inverter) from one source bit
    std::uint32_t directBit = 0;
    bool directInverted = false;
    bool inactiveAsyncReset = false; ///< preserves the IR index of an inactive or shadowed reset

    [[nodiscard]] bool isDirect() const noexcept { return directNode != kNone; }
};

/// A register input bit that reads a given source node.
struct Consumer {
    std::size_t reg = 0;      ///< global register index
    std::uint32_t bit = 0;    ///< bit of the pin (Data: offset into Q; other pins: 0, async resets: index)
    /// Last pin bit of this record: consecutive pin bits that read the node
    /// in the same way (same source bits and flags, not direct) are merged,
    /// so a wide full-dependency cell does not create bits x sources records.
    std::uint32_t bitEnd = 0;
    Pin pin = Pin::Data;
    std::uint32_t lo = 0;     ///< source bits read (hull)
    std::uint32_t hi = 0;
    std::uint8_t flags = 0;
    bool direct = false;      ///< plain wire/inverter from exactly one source bit
    std::uint32_t directBit = 0;
};

/// Sequential dependency graph (architecture §3.5): for every register
/// input pin bit, the set of upstream storage elements / inputs reached
/// backwards through combinational logic, aliases and the hierarchy.
///
/// Sources are aggregated per node with a bit hull, which keeps the graph
/// linear in design size; single-bit wire connections are kept exact
/// (`BitInput::direct*`) because synchronizer recognition needs them.
class SeqGraph {
public:
    struct InputClockRun {
        std::uint32_t first, end; ///< half-open interval of physical port offsets
        std::size_t group;
        std::uint32_t offset; ///< first bit of the run within its clock group
    };
    struct InputClockGroup {
        std::vector<clock::ClockEdge> clocks;
        std::vector<InputClockRun> runs;
        std::uint32_t width = 0;
        bool fromClockWaveform = false;
    };
    struct InputClockPort {
        std::vector<InputClockRun> runs; ///< physical order, including unconstrained runs
        std::vector<InputClockGroup> groups;
    };
    using InputClockMap = std::unordered_map<graph::BitRef, InputClockPort, graph::BitRefHash>;

    SeqGraph(const graph::DesignView& view, DiagnosticSink& sink, const CancellationToken* cancel = nullptr,
             InputClockMap inputClocks = {}, const clock::ClockModel* clocks = nullptr);

    [[nodiscard]] const graph::DesignView& view() const noexcept { return view_; }
    [[nodiscard]] const std::vector<SourceNode>& nodes() const noexcept { return nodes_; }
    [[nodiscard]] std::vector<SourceNode> takeNodes() { return std::move(nodes_); }
    /// Node id of a global register (register nodes come first).
    [[nodiscard]] static std::uint32_t registerNode(std::size_t globalReg) noexcept {
        return static_cast<std::uint32_t>(globalReg);
    }
    [[nodiscard]] std::uint32_t latchNode(std::size_t globalLatch) const { return latchNode_.at(globalLatch); }
    [[nodiscard]] const std::vector<clock::ClockEdge>& inputDomain(const graph::BitRef& bit,
                                                                 bool asyncReset = false) const;
    /// Physical bit corresponding to an offset in a source node.
    [[nodiscard]] graph::BitRef sourceBit(std::uint32_t node, std::uint32_t offset) const;

    /// Input bits of a register pin. AsyncReset: one entry per asynchronous control.
    [[nodiscard]] std::span<const BitInput> pinBits(std::size_t globalReg, Pin pin) const;
    /// Register data after selecting any permanently asserted synchronous reset.
    [[nodiscard]] const ir::SigSpec& dataSignal(std::size_t globalReg) const;
    /// Sources of an input bit (resolves kDirectCone into `scratch`).
    [[nodiscard]] std::span<const ConeEntry> entries(const BitInput& bi, ConeEntry& scratch) const {
        if (bi.cone == BitInput::kDirectCone) {
            scratch = {bi.directNode, bi.directBit, bi.directBit, 0};
            return {&scratch, 1};
        }
        return cone(bi.cone);
    }
    [[nodiscard]] std::span<const ConeEntry> cone(std::uint32_t id) const {
        return {pool_.data() + offsets_.at(id), offsets_.at(id + 1) - offsets_.at(id)};
    }

    /// Consumers of the given nodes (every register pin bit that reads them;
    /// runs of identical non-direct pin bits are merged, see Consumer::bitEnd).
    /// One linear scan over the graph per call.
    [[nodiscard]] std::unordered_map<std::uint32_t, std::vector<Consumer>>
    consumersOf(const std::vector<std::uint32_t>& nodes) const;

    /// Source set of an arbitrary bit (used to reconstruct paths).
    [[nodiscard]] BitInput inputOf(const graph::BitRef& b, std::uint32_t sinkWidth = 1);
    /// Whether a data bit is driven by a Boolean gate proven to have a fixed binary output.
    [[nodiscard]] bool isMaskedGate(const graph::BitRef& bit) const;
    /// Cell input bits that a given output bit depends on, with the flags the
    /// dependency adds (kLogic/kSelect). Used for path reconstruction.
    struct CellInput {
        graph::BitRef bit;
        std::uint8_t flags = 0;
        bool forwarded = false; ///< a fixed select forwards this input bit
    };
    /// A select trace can skip terminal inputs that are reached only as data.
    [[nodiscard]] std::vector<CellInput> cellInputs(ir::InstanceId inst, std::size_t cell, std::uint32_t outBit,
                                                    bool omitDataLeaves = false) const;
    [[nodiscard]] bool hasFixedReadIndex(ir::InstanceId inst, std::size_t cell) const;
    [[nodiscard]] bool hasFixedWriteIndex(ir::InstanceId inst, std::size_t cell) const;
    [[nodiscard]] ir::IndexedSelectorBits indexedSelector(ir::InstanceId inst, std::size_t cell) const;
    [[nodiscard]] ir::IndexedDataBits indexedData(ir::InstanceId inst, std::size_t cell, std::uint32_t outputBit) const;
    [[nodiscard]] const std::optional<graph::ConstantEvaluator::IndexedSelectorDomain>&
    indexedDomain(ir::InstanceId inst, std::size_t cell) const;
    [[nodiscard]] bool indexedDataMayMiss(ir::InstanceId inst, std::size_t cell, std::uint32_t outputBit) const;

    /// Labels a data bit of a register can read *together* in one evaluation.
    /// A mux passes one data input at a time (and always its select), so its
    /// data inputs are alternatives, each under the condition the select
    /// takes for it; an array select passes one element at a time; other
    /// cells combine their inputs. The result is a family of members (opaque
    /// ids of the caller, see FamilyOps); combinations whose conditions
    /// contradict each other are dropped by the caller (kInfeasible).
    /// nullopt when the cone is too large to walk.
    struct Fact {
        std::uint32_t node = 0; ///< register node
        std::uint32_t bit = 0;
        bool value = false;
        friend auto operator<=>(const Fact&, const Fact&) = default;
    };
    static constexpr std::uint32_t kInfeasible = 0xFFFFFFFFu;
    struct FamilyOps {
        /// family of a register (or latch) output bit
        std::function<std::vector<std::uint32_t>(std::uint32_t node, std::uint32_t bit)> leaf;
        /// both members together (kInfeasible if their conditions contradict)
        std::function<std::uint32_t(std::uint32_t, std::uint32_t)> unite;
        /// a member under additional facts (current register values; kInfeasible on contradiction)
        std::function<std::uint32_t(std::uint32_t, const std::vector<Fact>&)> restrict;
        /// a member without its conditions
        std::function<std::uint32_t(std::uint32_t)> labelsOnly;
        /// one of two members: the union of their labels under the conditions both share
        std::function<std::uint32_t(std::uint32_t, std::uint32_t)> either;
        /// drops the members another member makes redundant (at least their
        /// labels under at most their conditions); the order is kept
        std::function<void(std::vector<std::uint32_t>&)> keepMaximal;
    };
    static constexpr std::size_t kMaxFamily = 16;
    /// Families of cells, shared by the calls that see the same labels and
    /// clock domain (the caller clears it when they change), and the cell
    /// evaluation budget left for them.
    struct FamilyCache;
    [[nodiscard]] std::optional<std::vector<std::uint32_t>> dataAlternatives(std::size_t globalReg, std::uint32_t bit,
                                                                           const FamilyOps& ops, FamilyCache& cache) const;
    [[nodiscard]] std::optional<std::vector<std::uint32_t>> bitAlternatives(const graph::BitRef& root,
                                                                          const FamilyOps& ops, FamilyCache& cache) const;
    /// Register bit values implied by `b == value` (through inverters, and/or,
    /// comparisons with constants and muxes with a constant input); empty when
    /// nothing is known.
    [[nodiscard]] std::vector<Fact> implied(const graph::BitRef& b, bool value, int depth = 0) const;
    /// The register (2 bits or more) never holds more than one bit set: its
    /// reset values and every value its data input can select (constants
    /// through multiplexers, or its own value) have at most one bit set (a
    /// one-hot state register, a one-hot select).
    [[nodiscard]] bool atMostOneHot(std::size_t globalReg) const;
    /// Facts implied by the register's synchronous reset being active (or
    /// not); nullopt when it has none.
    [[nodiscard]] std::optional<std::vector<Fact>> syncResetFacts(std::size_t globalReg, bool active) const;

    [[nodiscard]] std::size_t combLoops() const noexcept { return loopCuts_.size(); }
    /// Emits the warning for cuts discovered since the last report.
    void reportLoopCuts();
    [[nodiscard]] std::vector<CombinationalLoopCut> takeLoopCuts() { return std::move(loopCuts_); }
    /// Report incomplete dependencies after register pins and timed outputs have been traced.
    void reportDependencyDiagnostics();
    [[nodiscard]] std::size_t globalRegisterOf(ir::InstanceId inst, std::size_t reg) const {
        return view_.globalRegister(inst, reg);
    }
    /// (instance, local register index) of a global register.
    [[nodiscard]] std::pair<ir::InstanceId, std::size_t> localRegister(std::size_t globalReg) const {
        return regLocal_.at(globalReg);
    }

    /// Bit `index` of `sig` in `inst` when it is a constant 0/1 through the
    /// hierarchy and simple logic (not, and, or, reductions, logic ops, mux).
    [[nodiscard]] std::optional<ir::Logic> constantBit(ir::InstanceId inst, const ir::SigSpec& sig,
                                                       std::uint32_t index, int depth = 0) const;

    /// Ordinary clocked data is blocked by a fixed enable or reset.
    /// Synchronous and asynchronous controls can still update the register.
    [[nodiscard]] bool neverLoads(std::size_t globalReg) const {
        return globalReg < neverLoads_.size() && neverLoads_[globalReg];
    }

    /// A local register bit proven invariant from initialization and every reachable write.
    [[nodiscard]] bool invariantRegisterBit(std::size_t reg, std::uint32_t bit) const {
        return reg < regLocal_.size() && bit < nodes_[reg].width &&
               isFixedRegisterOutput(reg, nodes_[reg].first.bit + bit);
    }

private:
    struct CellKey {
        std::uint32_t inst;
        std::uint32_t cell;
        std::uint32_t bit; ///< kAll for full-dependency cells
        friend bool operator==(const CellKey&, const CellKey&) = default;
    };
    struct CellKeyHash {
        std::size_t operator()(const CellKey& k) const noexcept {
            return (static_cast<std::size_t>(k.inst) * 0x9E3779B97F4A7C15ULL) ^ (static_cast<std::size_t>(k.cell) << 21) ^
                   k.bit;
        }
    };
    struct Memo {
        std::uint8_t state = 0; ///< 0 new, 1 expanded (on stack), 2 done
        BitInput value;
    };
    struct PinRange {
        std::uint32_t data = 0, dataLen = 0;
        std::uint32_t en = 0, enLen = 0;
        std::uint32_t srst = 0, srstLen = 0;
        std::uint32_t arst = 0, arstLen = 0;
        bool syncResetForced = false;
    };
    static constexpr std::uint32_t kAll = 0xFFFFFFFFu;
    /// An indexed operation's selector cone shared by the bits it can reach.
    static constexpr std::uint32_t kShared = 0xFFFFFFFEu;

public:
    struct FamilyCache {
        std::unordered_map<CellKey, std::vector<std::uint32_t>, CellKeyHash> cells;
        std::size_t used = 0;
        std::size_t budget = 1'000'000; ///< cell evaluations; then callers fall back to the label union
        void clear() {
            cells.clear();
            used = 0;
        }
    };

private:

    [[nodiscard]] std::pair<const InputClockPort*, const InputClockRun*>
    inputClockRun(const graph::BitRef& bit) const;
    std::uint32_t nodeFor(const graph::Driver& d, const InputClockGroup* group = nullptr);
    std::uint32_t intern(std::vector<ConeEntry>& entries);
    static void accumulate(std::vector<ConeEntry>& acc, ConeEntry e,
                           std::unordered_map<std::uint32_t, std::size_t>& where);
    /// Inputs of all output bits of a cell (wide cells tracked as one unit).
    [[nodiscard]] std::vector<CellInput> allCellInputs(ir::InstanceId inst, std::size_t cell) const;
    [[nodiscard]] bool isFixedBooleanGate(ir::InstanceId inst, const ir::Cell& cell,
                                         std::optional<std::uint32_t> outBit) const;
    [[nodiscard]] std::optional<std::size_t> selectedMuxArm(ir::InstanceId inst, const ir::Cell& cell) const;
    using FixedIndexedRead = graph::ConstantEvaluator::FixedIndexedRead;
    [[nodiscard]] std::optional<FixedIndexedRead> fixedIndexedRead(ir::InstanceId inst, std::size_t cell) const;
    [[nodiscard]] std::optional<ir::IndexedBitSpan> fixedIndexedWrite(ir::InstanceId inst, std::size_t cell) const;
    void forEachIndexedReadRun(ir::InstanceId inst, const ir::Cell& cell, const ir::IndexedDataBits& data,
                               const auto& visit) const;
    [[nodiscard]] std::vector<CellInput> cellInputs(ir::InstanceId inst, std::size_t cell, std::uint32_t outBit,
                                                   bool omitDataLeaves, bool shareIndex) const;
    static constexpr std::uint32_t kWideCell = 4096;
    CellKey keyFor(ir::InstanceId inst, std::size_t cell, std::uint32_t bit, bool aggregateWide) const;
    /// Resolves a driver to a BitInput, computing cell cones as needed.
    BitInput resolve(const graph::Driver& d, bool aggregateWide = false);
    [[nodiscard]] bool isFixedRegisterOutput(std::size_t globalReg, std::uint32_t bit) const;
    void recordAliasLoop(const graph::BitRef& cycleEntry);
    struct ResolvedInput {
        CellInput in;
        graph::Driver driver;
        bool shared = false; ///< the cone of the cell's shared inputs (key bit kShared), not `driver`
    };
    BitInput computeCell(const CellKey& root);
    BitInput combine(const CellKey& k, const std::vector<ResolvedInput>& inputs, bool aggregateInputs);

    void checkpoint() const {
        if (cancel_)
            cancel_->checkpoint();
    }

    const graph::DesignView& view_;
    graph::ConstantEvaluator constantLevels_;
    DiagnosticSink& sink_;
    const CancellationToken* cancel_;
    std::vector<SourceNode> nodes_;
    InputClockMap inputClocks_;
    std::unordered_set<std::uint32_t> sparseInputs_;
    std::unordered_map<graph::BitRef, std::uint32_t, graph::BitRefHash> extraNodes_; ///< inputs/black boxes by first bit
    std::vector<std::uint32_t> latchNode_;  ///< global latch -> node

    std::vector<ConeEntry> pool_;                         ///< interned cones, stored back to back
    std::vector<std::uint32_t> offsets_;                  ///< cone id -> start in pool_ (size = cones + 1)
    std::vector<std::uint32_t> nextInBucket_;             ///< cone id -> next cone with the same hash
    std::unordered_map<std::size_t, std::uint32_t> coneIndex_; ///< hash -> first cone id
    std::unordered_map<CellKey, Memo, CellKeyHash> memo_;
    std::unordered_map<CellKey, std::vector<ResolvedInput>, CellKeyHash> pending_; ///< inputs of cells waiting for dependencies
    mutable std::unordered_map<CellKey, std::optional<FixedIndexedRead>, CellKeyHash> indexedReads_;
    mutable std::unordered_map<CellKey, std::optional<ir::IndexedBitSpan>, CellKeyHash> indexedWrites_;
    mutable std::unordered_map<CellKey, ir::IndexedSelectorBits, CellKeyHash> indexedSelectors_;
    mutable std::unordered_map<CellKey, std::optional<graph::ConstantEvaluator::IndexedSelectorDomain>, CellKeyHash>
        indexedDomains_;
    std::unordered_set<CellKey, CellKeyHash> outOfRangeReads_;

    std::vector<BitInput> bits_;
    std::vector<PinRange> pins_;  ///< per global register
    std::vector<std::pair<ir::InstanceId, std::size_t>> regLocal_;
    std::vector<bool> neverLoads_;
    std::unordered_map<std::size_t, std::vector<bool>> fixedRegisterOutputs_;
    std::vector<CombinationalLoopCut> loopCuts_;
    std::unordered_set<graph::BitRef, graph::BitRefHash> reportedAliasLoopBits_;
    std::size_t reportedLoopCuts_ = 0;
    // One example (lowest visited bit offset) per instance and net.
    std::map<std::pair<ir::InstanceId, ir::NetId>, std::uint32_t> undriven_;
    bool collectUndriven_ = true;
};

} // namespace opencdc::cdc
