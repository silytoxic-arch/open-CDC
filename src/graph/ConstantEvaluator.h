#pragma once

#include "graph/DesignView.h"
#include "ir/ConstFold.h"

#include <algorithm>
#include <array>
#include <unordered_map>

namespace opencdc::graph {

[[nodiscard]] bool isBinary(ir::Logic value);
[[nodiscard]] bool isLogicalOrReduction(ir::CellKind kind);
[[nodiscard]] bool isEqualityComparison(ir::CellKind kind);
[[nodiscard]] ir::CellKind scalarGateKind(const ir::Cell& cell);
[[nodiscard]] std::optional<ir::Logic> blockingLevel(ir::CellKind kind);
[[nodiscard]] ir::Logic gateValue(ir::CellKind kind, ir::Logic a, ir::Logic b);
[[nodiscard]] std::optional<bool> resetActiveAt(const ir::ResetSpec& reset, std::optional<ir::Logic> level);

std::optional<bool> effectiveResetActive(const ir::ResetSpec& reset, const auto& level) {
    const auto value = level(reset.effectiveSignal(), 0);
    if (reset.qualifiedSignal.empty())
        return resetActiveAt(reset, value);
    return value && isBinary(*value) ? std::optional(*value == ir::Logic::L1) : std::nullopt;
}

struct ClockSourceIssue {
    enum class Kind { Constant, GateOperand, MuxSelect, MuxArm, IndexedSwitch };
    Kind kind;
    ir::Logic level;
    std::optional<BitRef> selector = std::nullopt;

    [[nodiscard]] bool stopped() const { return kind == Kind::Constant && isBinary(level); }
};

bool asyncControlsInactive(const ir::Register& reg, const auto& level) {
    return std::ranges::all_of(reg.asyncResets, [&](const ir::ResetSpec& reset) {
        return effectiveResetActive(reset, level) == false;
    });
}

/// Proves fixed values through aliases, supported gates, and invariant initialized RTL registers.
/// A caller can supply the timing-analysis boundaries that end a driver lookup.
class ConstantEvaluator {
public:
    explicit ConstantEvaluator(const DesignView& view, const CancellationToken* cancel = nullptr,
                               std::function<bool(const BitRef&)> stop = {}, unsigned dataVisitLimit = 64);

    [[nodiscard]] std::optional<ir::Logic> value(const Driver& driver) const;
    [[nodiscard]] std::optional<ir::Logic> value(const BitRef& bit) const;
    [[nodiscard]] std::optional<ir::Logic> value(ir::InstanceId inst, const ir::SigSpec& signal,
                                                  std::uint32_t bit = 0) const;
    using FixedIndexedRead = ir::IndexedBitSpan;
    [[nodiscard]] std::optional<FixedIndexedRead> fixedIndexedRead(ir::InstanceId inst, const ir::Cell& cell) const;
    struct IndexedSource {
        std::optional<BitRef> bit;
        ir::Logic constant = ir::Logic::X;
        bool inverted = false;
        friend bool operator==(const IndexedSource&, const IndexedSource&) = default;
    };
    /// A common physical source or constant for every possible selector encoding.
    [[nodiscard]] std::optional<IndexedSource> equivalentIndexedSource(const Driver& driver) const;
    struct IndexedChoices {
        Driver indexedDriver;
        ir::IndexedDataBits data;
        std::vector<BitRef> selectors;
        std::optional<std::uint32_t> retainedBit;
        std::size_t dataInput = 0;
        bool bitComplete = false; ///< The observed bit has a source for every binary encoding.
        bool complete = false; ///< Every binary encoding supplies the full read or preserves write coverage.
        bool zeroRead = false;
        std::optional<ir::Logic> fallback; ///< At least one address pads the observed bit.
        bool castDataToTwoState = false;
        bool addressMayBeNonBinary = false;
        bool addressMayBeOutOfRange = false;

        bool zeroFallback() const { return fallback == ir::Logic::L0; }
        std::uint64_t sourceCount() const { return std::uint64_t{data.count} + retainedBit.has_value() + fallback.has_value(); }
        bool canSwitch() const { return (!complete && !zeroRead) || sourceCount() > 1; }

        bool visitSources(const auto& visit) const {
            if (retainedBit && !visit(0, *retainedBit))
                return false;
            for (auto bit = data.atOrAfter(0); bit; bit = data.atOrAfter(*bit + 1))
                if (!visit(dataInput, *bit))
                    return false;
            return true;
        }
    };
    /// Reachable data for an indexed read or write with a proven binary address.
    [[nodiscard]] std::optional<IndexedChoices> indexedChoices(const Driver& driver) const;
    [[nodiscard]] std::optional<ir::IndexedBitSpan> fixedIndexedWrite(ir::InstanceId inst, const ir::Cell& cell) const;
    [[nodiscard]] ir::IndexedSelectorBits indexedSelector(ir::InstanceId inst, const ir::Cell& cell) const;
    struct IndexedSelectorDomain {
        ir::IndexedSelectorBits bits;
        std::uint32_t freeBits = 0;
        bool hasUnrepresentableEncoding = false;
        bool hasNonBinaryEncoding = false;

        bool coversBinary(const ir::IndexedDataBits& data) const {
            return freeBits < 32 && data.count == (std::uint32_t{1} << freeBits);
        }
        bool covers(const ir::IndexedDataBits& data) const {
            return !hasNonBinaryEncoding && coversBinary(data);
        }
    };
    /// Verified numeric encodings plus any explicitly modeled invalid address.
    [[nodiscard]] std::optional<IndexedSelectorDomain> indexedAddressDomain(ir::InstanceId inst,
                                                                             const ir::Cell& cell) const;
    struct IndexedWriteSource {
        std::size_t input;
        std::uint32_t bit;
    };
    /// The single input supplying a bit, even for a dynamic write that cannot reach it.
    [[nodiscard]] std::optional<IndexedWriteSource> indexedWriteSource(ir::InstanceId inst, const ir::Cell& cell,
                                                                      std::uint32_t bit) const;
    /// End register proof collection before folding a large set of combinational cones.
    void useProvenRegistersOnly() { proveRegisters_ = false; }
    /// The input and inversion of a gate with a single effective signal.
    [[nodiscard]] std::optional<std::pair<BitRef, bool>> forwardedBit(const Driver& driver) const;
    /// A vendor DDR clock output with fixed opposite phases and inactive local reset.
    [[nodiscard]] std::optional<std::pair<BitRef, bool>> staticDdrClock(const Driver& driver) const;
    /// A fixed level, an explicit X/Z input, or an unverified indexed clock switch.
    [[nodiscard]] std::optional<ClockSourceIssue> clockSourceIssue(const BitRef& bit) const;
    /// Register bit behind a clock signal that an asynchronous control can change.
    [[nodiscard]] std::optional<BitRef> asynchronousRegisterClock(const BitRef& bit) const;

private:
    enum class DriverScope { Timing, Physical };
    enum class SelectorRequirement { Binary, Driven };
    struct Result;
    struct Probe;
    struct IndexedProbe;
    struct IndexedSelectorProof;
    [[nodiscard]] Driver driverOf(const BitRef& bit, DriverScope scope = DriverScope::Timing) const;
    [[nodiscard]] Result evaluate(const Driver& driver, int depth, Probe& probe,
                                  DriverScope scope = DriverScope::Timing) const;
    [[nodiscard]] std::optional<ir::Logic> value(ir::InstanceId inst, const ir::SigSpec& signal,
                                                 std::uint32_t bit, DriverScope scope) const;
    [[nodiscard]] std::optional<std::pair<BitRef, bool>> selectorSource(ir::InstanceId inst, const ir::SigSpec& signal,
                                                                       std::uint32_t bit, Probe& probe, int depth) const;
    [[nodiscard]] std::optional<std::pair<BitRef, bool>> selectorForwardedBit(
        const Driver& driver, Probe& probe, int depth) const;
    [[nodiscard]] std::optional<Driver> castIndexedRead(const Driver& driver,
                                                        DriverScope scope = DriverScope::Timing) const;
    [[nodiscard]] std::optional<std::pair<BitRef, bool>> basicForwardedBit(const Driver& driver) const;
    [[nodiscard]] std::optional<ir::Logic> lookupLevel(ir::InstanceId inst, const ir::SigSpec& signal,
                                                      std::uint32_t bit, Probe& probe, int depth) const;
    [[nodiscard]] IndexedSelectorProof indexedSelectorProof(ir::InstanceId inst, const ir::Cell& cell,
                                                             Probe& probe, int depth,
                                                             std::vector<BitRef>* dependencies = nullptr) const;
    [[nodiscard]] std::optional<ir::Logic> selectorBinaryLevel(const BitRef& bit, Probe& probe, int depth) const;
    [[nodiscard]] bool selectorInput(const BitRef& bit, Probe& probe, int depth,
                                     SelectorRequirement requirement) const;
    [[nodiscard]] std::optional<IndexedSource> indexedLeaf(BitRef bit, Probe& probe, int depth) const;
    [[nodiscard]] std::optional<IndexedChoices> indexedChoices(const Driver& driver, Probe& probe,
                                                                int depth, DriverScope scope = DriverScope::Timing) const;
    [[nodiscard]] std::optional<IndexedSource> equivalentIndexedSource(const Driver& driver, Probe& probe,
                                                                         int depth) const;

    const DesignView& view_;
    const CancellationToken* cancel_;
    std::function<bool(const BitRef&)> stop_;
    unsigned dataVisitLimit_;
    bool proveRegisters_ = true;
    mutable std::array<std::unordered_map<BitRef, std::optional<ir::Logic>, BitRefHash>, 2> memo_;
};

} // namespace opencdc::graph
