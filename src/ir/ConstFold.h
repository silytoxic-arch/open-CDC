#pragma once

#include "ir/Design.h"

#include <memory>
#include <optional>

namespace opencdc::ir {

/// Tries to replace a cell by an equivalent SigSpec without creating it:
///  * all inputs constant (fully defined, <= 64 bits) -> constant result
///  * Mux with a constant select, or with identical data inputs -> one input
///  * DynSelect / DynInsert with a constant index -> static slice / replacement
/// Returns nullopt if the cell must be created. Used for constant propagation
/// (parameters, generate conditions, unrolled loop indices).
[[nodiscard]] std::optional<SigSpec> simplifyCell(const Cell& cell);
[[nodiscard]] bool hasLiteralNonBinary(const SigSpec& signal) noexcept;

/// Element offset (in elements, from the LSB) of declared index `index` in a
/// range [left:right]; nullopt if out of range.
[[nodiscard]] std::optional<std::uint32_t> elementOffset(std::int64_t index, std::int32_t left,
                                                         std::int32_t right) noexcept;

/// Contiguous data transferred by an indexed read or write, in normalized bit order.
struct IndexedBitSpan {
    std::uint32_t inputOffset = 0;
    std::uint32_t outputOffset = 0;
    std::uint32_t width = 0;

    [[nodiscard]] std::optional<std::uint32_t> sourceBit(std::uint32_t outputBit) const noexcept {
        if (outputBit < outputOffset || outputBit - outputOffset >= width)
            return std::nullopt;
        return inputOffset + (outputBit - outputOffset);
    }
};

/// The overlap of a DynSelect with its declared range for a known binary selector.
[[nodiscard]] IndexedBitSpan indexedReadSpan(const Cell& cell, std::uint64_t selector) noexcept;

/// Replacement in A by D for a known binary DynInsert selector. A zero-width
/// span means that the base value passes through unmodified.
[[nodiscard]] IndexedBitSpan indexedWriteSpan(const Cell& cell, std::uint64_t selector) noexcept;

struct IndexedSelectorLinks {
    struct Group {
        std::uint64_t leader; ///< Highest bit in the group, as a one-bit mask.
        std::uint64_t members;
        std::uint64_t inverted; ///< Raw bits that carry the opposite value from the leader.
    };
    std::uint64_t followers = 0; ///< Union of group members other than their leaders.
    std::vector<Group> groups;
};

struct IndexedSelectorBits {
    std::uint64_t mask = 0;  ///< Proven binary bits of the encoded selector.
    std::uint64_t value = 0;
    bool impossible = false; ///< A proven high bit prevents a representable address.
    std::shared_ptr<const IndexedSelectorLinks> links = {};
    std::uint64_t conditionalMask = 0; ///< Bits fixed only among representable addresses.

    [[nodiscard]] bool fixes(std::uint32_t bit) const noexcept {
        return bit < 64 && (((mask & ~conditionalMask) >> bit) & 1u) != 0;
    }
};

struct IndexedDataBits {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    std::uint32_t last = 0;
    std::uint32_t stride = 1;
    std::uint64_t firstSelector = 0; ///< Selector key biased into unsigned order.
    IndexedSelectorBits selector;
    bool decreasing = false;

    [[nodiscard]] std::optional<std::uint32_t> atOrAfter(std::uint32_t bit) const noexcept;
    [[nodiscard]] std::optional<std::uint32_t> atOrBefore(std::uint32_t bit) const noexcept;
};

/// Possible source bits in A for a DynSelect output bit. Candidates are
/// on an elemWidth stride, filtered by the selector's known bits.
[[nodiscard]] IndexedDataBits indexedReadDataBits(const Cell& cell, std::uint32_t outputBit,
                                                IndexedSelectorBits selector = {}) noexcept;

/// Possible source bits in D for this DynInsert output bit, including
/// overlapping slices at reachable selectors.
[[nodiscard]] IndexedDataBits indexedWriteDataBits(const Cell& cell, std::uint32_t outputBit,
                                                 IndexedSelectorBits selector = {}) noexcept;

} // namespace opencdc::ir
