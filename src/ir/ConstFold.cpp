#include "ir/ConstFold.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>

namespace opencdc::ir {

namespace {

std::uint64_t mask(std::uint32_t width) {
    return width >= 64 ? ~std::uint64_t{0} : ((std::uint64_t{1} << width) - 1);
}

std::int64_t signExtend(std::uint64_t v, std::uint32_t width) {
    if (width == 0 || width >= 64)
        return static_cast<std::int64_t>(v);
    if ((v >> (width - 1)) & 1U)
        v |= ~mask(width);
    return static_cast<std::int64_t>(v);
}

std::optional<std::uint64_t> constUint(const SigSpec& s) {
    if (s.width() == 0 || s.width() > 64)
        return std::nullopt;
    auto c = s.asConst();
    if (!c)
        return std::nullopt;
    return c->toUint();
}

std::optional<SigSpec> foldTwoState(const SigSpec& signal) {
    const auto value = signal.asConst();
    if (!value)
        return std::nullopt;
    ConstBits binary(value->width(), Logic::L0);
    for (std::uint32_t bit = 0; bit < value->width(); ++bit)
        if ((*value)[bit] == Logic::L1)
            binary[bit] = Logic::L1;
    return SigSpec::constant(std::move(binary));
}

SigSpec bool1(bool v) {
    return SigSpec::constant(v ? 1 : 0, 1);
}

std::optional<SigSpec> foldUnary(const Cell& c, std::uint64_t a, std::uint32_t aw) {
    const std::uint32_t w = c.width;
    switch (c.kind) {
        case CellKind::Not: return SigSpec::constant(~a & mask(w), w);
        case CellKind::Neg: return SigSpec::constant((~a + 1) & mask(w), w);
        case CellKind::ReduceAnd: return bool1((a & mask(aw)) == mask(aw)).resized(w, false);
        case CellKind::ReduceOr: return bool1(a != 0).resized(w, false);
        case CellKind::ReduceXor: return bool1((std::popcount(a) & 1) != 0).resized(w, false);
        case CellKind::LogicNot: return bool1(a == 0).resized(w, false);
        default: return std::nullopt;
    }
}

std::optional<SigSpec> foldBinary(const Cell& c, std::uint64_t a, std::uint64_t b, std::uint32_t aw,
                                  std::uint32_t bw) {
    const std::uint32_t w = c.width;
    const auto m = mask(w);
    const std::int64_t sa = signExtend(a, aw);
    const std::int64_t sb = signExtend(b, bw);
    // Unsigned comparisons must not go through int64 for values >= 2^63.
    auto ucmp = [&](auto pred) -> SigSpec {
        const bool r = c.isSigned ? pred(sa, sb) : pred(a, b);
        return bool1(r).resized(w, false);
    };
    switch (c.kind) {
        case CellKind::And: return SigSpec::constant(a & b & m, w);
        case CellKind::Or: return SigSpec::constant((a | b) & m, w);
        case CellKind::Xor: return SigSpec::constant((a ^ b) & m, w);
        case CellKind::Xnor: return SigSpec::constant(~(a ^ b) & m, w);
        case CellKind::Add: return SigSpec::constant((a + b) & m, w);
        case CellKind::Sub: return SigSpec::constant((a - b) & m, w);
        case CellKind::Mul: return SigSpec::constant((a * b) & m, w);
        case CellKind::Div:
            if (b == 0)
                return SigSpec::allX(w);
            return SigSpec::constant((c.isSigned ? static_cast<std::uint64_t>(sa / sb) : a / b) & m, w);
        case CellKind::Mod:
            if (b == 0)
                return SigSpec::allX(w);
            return SigSpec::constant((c.isSigned ? static_cast<std::uint64_t>(sa % sb) : a % b) & m, w);
        case CellKind::Pow: {
            std::uint64_t r = 1;
            for (std::uint64_t i = 0; i < b && i < 128; ++i)
                r *= a;
            return SigSpec::constant(r & m, w);
        }
        case CellKind::Shl: return SigSpec::constant(b >= 64 ? 0 : (a << b) & m, w);
        case CellKind::Shr: return SigSpec::constant(b >= 64 ? 0 : (a >> b) & m, w);
        case CellKind::Sshr: {
            const std::int64_t v = c.isSigned ? sa : static_cast<std::int64_t>(a);
            if (!c.isSigned)
                return SigSpec::constant(b >= 64 ? 0 : (a >> b) & m, w);
            return SigSpec::constant(static_cast<std::uint64_t>(b >= 63 ? (v < 0 ? -1 : 0) : (v >> b)) & m, w);
        }
        case CellKind::Eq: return bool1(a == b).resized(w, false);
        case CellKind::Ne: return bool1(a != b).resized(w, false);
        case CellKind::Lt: return ucmp([](auto x, auto y) { return x < y; });
        case CellKind::Le: return ucmp([](auto x, auto y) { return x <= y; });
        case CellKind::Gt: return ucmp([](auto x, auto y) { return x > y; });
        case CellKind::Ge: return ucmp([](auto x, auto y) { return x >= y; });
        case CellKind::LogicAnd: return bool1(a != 0 && b != 0).resized(w, false);
        case CellKind::LogicOr: return bool1(a != 0 || b != 0).resized(w, false);
        default: return std::nullopt;
    }
}

// Values wider than 64 bits (string parameters, wide masks): bit vectors, LSB
// first, for the operators whose result needs no multiplication or division.
using Bits = std::vector<bool>;

std::optional<Bits> constBits(const SigSpec& s) {
    auto c = s.asConst();
    if (!c || c->width() == 0 || !c->isFullyDefined())
        return std::nullopt;
    Bits out(c->width());
    for (std::uint32_t i = 0; i < c->width(); ++i)
        out[i] = (*c)[i] == Logic::L1;
    return out;
}

Bits extended(const Bits& v, std::size_t n, bool sign) {
    Bits out(n, sign && !v.empty() && v.back());
    for (std::size_t i = 0; i < std::min(n, v.size()); ++i)
        out[i] = v[i];
    return out;
}

SigSpec toSig(const Bits& v, std::uint32_t w) {
    std::vector<Logic> bits(w, Logic::L0);
    for (std::uint32_t i = 0; i < w && i < v.size(); ++i)
        bits[i] = v[i] ? Logic::L1 : Logic::L0;
    return SigSpec::constant(ConstBits(std::move(bits)));
}

bool anySet(const Bits& v) {
    return std::ranges::any_of(v, [](bool b) { return b; });
}

Bits addBits(const Bits& a, const Bits& b, bool carry) {
    Bits out(a.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        const int sum = int{a[i]} + int{b[i]} + int{carry};
        out[i] = (sum & 1) != 0;
        carry = sum >= 2;
    }
    return out;
}

// -1, 0, 1: a compared with b (same width)
int compareBits(const Bits& a, const Bits& b, bool isSigned) {
    const std::size_t n = a.size();
    if (isSigned && n > 0 && a[n - 1] != b[n - 1])
        return a[n - 1] ? -1 : 1;
    for (std::size_t i = n; i-- > 0;)
        if (a[i] != b[i])
            return a[i] ? 1 : -1;
    return 0;
}

std::optional<SigSpec> foldWide(const Cell& c) {
    const std::uint32_t w = c.width;
    const auto n = inputCount(c.kind);
    if (n == 1) {
        const auto a = constBits(c.inputs.at(0));
        if (!a)
            return std::nullopt;
        switch (c.kind) {
            case CellKind::Not: {
                Bits r = extended(*a, w, false);
                r.flip();
                return toSig(r, w);
            }
            case CellKind::Neg: {
                Bits r = extended(*a, w, false);
                r.flip();
                return toSig(addBits(r, Bits(w, false), true), w);
            }
            case CellKind::ReduceAnd: return bool1(std::ranges::all_of(*a, [](bool b) { return b; })).resized(w, false);
            case CellKind::ReduceOr: return bool1(anySet(*a)).resized(w, false);
            case CellKind::ReduceXor:
                return bool1(std::ranges::count(*a, true) % 2 == 1).resized(w, false);
            case CellKind::LogicNot: return bool1(!anySet(*a)).resized(w, false);
            default: return std::nullopt;
        }
    }
    if (n != 2)
        return std::nullopt;
    const auto a = constBits(c.inputs.at(0));
    const auto b = constBits(c.inputs.at(1));
    if (!a || !b)
        return std::nullopt;
    auto bitwise = [&](auto op) {
        const Bits x = extended(*a, w, false);
        const Bits y = extended(*b, w, false);
        Bits r(w);
        for (std::uint32_t i = 0; i < w; ++i)
            r[i] = op(x[i], y[i]);
        return toSig(r, w);
    };
    auto compare = [&](auto pred) {
        const std::size_t m = std::max(a->size(), b->size());
        return bool1(pred(compareBits(extended(*a, m, c.isSigned), extended(*b, m, c.isSigned), c.isSigned)))
            .resized(w, false);
    };
    // shift amount: anything at least the width shifts everything out
    auto amount = [&]() -> std::size_t {
        std::size_t v = 0;
        for (std::size_t i = b->size(); i-- > 0;) {
            if (v > (std::size_t{1} << 40))
                return v;
            v = v * 2 + ((*b)[i] ? 1U : 0U);
        }
        return v;
    };
    switch (c.kind) {
        case CellKind::And: return bitwise([](bool x, bool y) { return x && y; });
        case CellKind::Or: return bitwise([](bool x, bool y) { return x || y; });
        case CellKind::Xor: return bitwise([](bool x, bool y) { return x != y; });
        case CellKind::Xnor: return bitwise([](bool x, bool y) { return x == y; });
        case CellKind::Add: return toSig(addBits(extended(*a, w, false), extended(*b, w, false), false), w);
        case CellKind::Sub: {
            Bits y = extended(*b, w, false);
            y.flip();
            return toSig(addBits(extended(*a, w, false), y, true), w);
        }
        case CellKind::Shl: {
            const std::size_t k = amount();
            const Bits x = extended(*a, w, false);
            Bits r(w, false);
            for (std::size_t i = k; i < w; ++i)
                r[i] = x[i - k];
            return toSig(r, w);
        }
        case CellKind::Shr:
        case CellKind::Sshr: {
            const std::size_t k = amount();
            const bool arith = c.kind == CellKind::Sshr && c.isSigned;
            const std::size_t m = std::max<std::size_t>(a->size(), w);
            const Bits x = extended(*a, m, arith);
            const bool fill = arith && !a->empty() && a->back();
            Bits r(w, fill);
            for (std::size_t i = 0; i < w; ++i)
                if (i + k < m && k < m)
                    r[i] = x[i + k];
            return toSig(r, w);
        }
        case CellKind::Eq: return compare([](int r) { return r == 0; });
        case CellKind::Ne: return compare([](int r) { return r != 0; });
        case CellKind::Lt: return compare([](int r) { return r < 0; });
        case CellKind::Le: return compare([](int r) { return r <= 0; });
        case CellKind::Gt: return compare([](int r) { return r > 0; });
        case CellKind::Ge: return compare([](int r) { return r >= 0; });
        case CellKind::LogicAnd: return bool1(anySet(*a) && anySet(*b)).resized(w, false);
        case CellKind::LogicOr: return bool1(anySet(*a) || anySet(*b)).resized(w, false);
        default: return std::nullopt;
    }
}

std::optional<SigSpec> foldCaseComparison(const Cell& c) {
    if (c.inputs.size() != 2 || c.inputs[0].empty() || c.inputs[0].width() != c.inputs[1].width())
        return std::nullopt;
    if (c.inputs[0] == c.inputs[1])
        return SigSpec::constant(1, c.width);
    const auto& lhs = c.inputs[0].chunks();
    const auto& rhs = c.inputs[1].chunks();
    auto a = lhs.begin();
    auto b = rhs.begin();
    std::uint32_t left = 0;
    std::uint32_t right = 0;
    bool dynamic = false;
    while (a != lhs.end() && b != rhs.end()) {
        const auto run = std::min(a->width - left, b->width - right);
        if (!a->isConst() && !b->isConst()) {
            dynamic = true;
        }
        else {
            for (std::uint32_t bit = 0; bit < run; ++bit) {
                const auto match = caseBitMatch(
                    c.kind, a->isConst() ? std::optional{a->constant[left + bit]} : std::nullopt,
                    b->isConst() ? std::optional{b->constant[right + bit]} : std::nullopt);
                if (match == false)
                    return SigSpec::constant(0, c.width);
                dynamic |= !match;
            }
        }
        left += run;
        if (left == a->width) {
            ++a;
            left = 0;
        }
        right += run;
        if (right == b->width) {
            ++b;
            right = 0;
        }
    }
    return dynamic ? std::nullopt : std::optional{SigSpec::constant(1, c.width)};
}

} // namespace

bool hasLiteralNonBinary(const SigSpec& signal) noexcept {
    return std::ranges::any_of(signal.chunks(), [](const SigChunk& chunk) {
        return chunk.isConst() && !chunk.constant.isFullyDefined();
    });
}

std::optional<std::uint32_t> elementOffset(std::int64_t index, std::int32_t left, std::int32_t right) noexcept {
    const std::int64_t lo = std::min(left, right);
    const std::int64_t hi = std::max(left, right);
    if (index < lo || index > hi)
        return std::nullopt;
    return static_cast<std::uint32_t>(left >= right ? index - right : right - index);
}

namespace {

struct IndexedLayout {
    std::int64_t origin;
    std::int64_t direction;
    std::int64_t first;
    std::int64_t last;
    std::uint32_t available;
};

std::optional<IndexedLayout> indexedReadLayout(const Cell& c) noexcept {
    if (c.inputs.size() != 2 || c.elemWidth == 0 || c.width == 0 || c.inputs[0].empty())
        return std::nullopt;
    const std::int64_t direction = c.rangeLeft >= c.rangeRight ? 1 : -1;
    const auto elements = static_cast<std::uint64_t>((static_cast<std::int64_t>(c.rangeLeft) - c.rangeRight) *
                                                     direction + 1);
    const auto available = static_cast<std::uint32_t>(std::min<std::uint64_t>(c.inputs[0].width(), elements * c.elemWidth));
    const auto origin = static_cast<std::int64_t>(c.rangeRight) - c.indexAdjustment;
    if (c.padPartialRead) {
        const auto first = -static_cast<std::int64_t>((c.width - 1) / c.elemWidth);
        return IndexedLayout{origin, direction, first, (available - 1) / c.elemWidth, available};
    }
    const auto required = std::max(c.width, c.elemWidth);
    if (available < required)
        return std::nullopt;
    return IndexedLayout{origin, direction, 0, (available - required) / c.elemWidth, available};
}

IndexedBitSpan indexedOverlap(const Cell& c, const IndexedLayout& layout, std::uint32_t spanWidth,
                              std::uint64_t selector) noexcept {
    if (c.inputs[1].empty() ||
        (!c.isSigned && selector > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())))
        return {};
    const auto index = c.isSigned ? signExtend(selector, c.inputs[1].width()) : static_cast<std::int64_t>(selector);
    const auto first = layout.origin + layout.direction * layout.first;
    const auto last = layout.origin + layout.direction * layout.last;
    // Bound the selector before subtracting or multiplying.
    if (index < std::min(first, last) || index > std::max(first, last))
        return {};
    const auto offset = (index - layout.origin) * layout.direction * c.elemWidth;
    const auto from = static_cast<std::uint32_t>(std::max<std::int64_t>(0, offset));
    const auto to = static_cast<std::uint32_t>(std::max<std::int64_t>(0, -offset));
    return {from, to, std::min(layout.available - from, spanWidth - to)};
}

std::pair<std::int64_t, std::int64_t> indexedSelectorBounds(const Cell& c) noexcept {
    const auto bits = c.inputs[1].width();
    if (c.isSigned) {
        if (bits >= 64)
            return {std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()};
        const auto half = std::int64_t{1} << (bits - 1);
        return {-half, half - 1};
    }
    return {0, bits >= 63 ? std::numeric_limits<std::int64_t>::max() : (std::int64_t{1} << bits) - 1};
}

std::uint64_t projectSelector(std::uint64_t key, const IndexedSelectorBits& bits) noexcept {
    auto projected = (key & ~bits.mask & ~bits.links->followers) | (bits.value & bits.mask);
    for (const auto& group : bits.links->groups) {
        const auto followers = group.members ^ group.leader;
        auto inverted = group.inverted;
        // The selector key flips the sign bit. When it leads a group, the
        // other bits now have the opposite relationship to the key bit.
        if (group.leader == (std::uint64_t{1} << 63))
            inverted ^= followers;
        projected |= ((projected & group.leader ? followers : 0) ^ inverted);
    }
    return projected;
}

std::optional<std::uint64_t> adjacentCorrelatedSelector(std::uint64_t limit, const IndexedSelectorBits& bits,
                                                        bool after) noexcept {
    const auto projected = projectSelector(limit, bits);
    if (projected == limit)
        return limit;
    // A leader is always more significant than its followers. The highest
    // mismatch therefore identifies the first prefix that cannot match.
    const auto mismatch = std::bit_floor(limit ^ projected);
    if ((projected > limit) == after) {
        const auto suffix = mismatch - 1;
        return projectSelector(after ? limit & ~suffix : limit | suffix, bits);
    }
    const auto free = ~(bits.mask | bits.links->followers);
    const auto movable = free & ~(mismatch | (mismatch - 1)) & (after ? ~limit : limit);
    if (!movable)
        return std::nullopt;
    const auto move = std::uint64_t{1} << std::countr_zero(movable);
    const auto suffix = move - 1;
    const auto prefix = limit & ~(move | suffix);
    return projectSelector(prefix | (after ? move : suffix), bits);
}

std::optional<std::uint64_t> matchingAtOrAfter(std::uint64_t limit, const IndexedSelectorBits& bits) noexcept {
    if (bits.links)
        return adjacentCorrelatedSelector(limit, bits, true);
    const auto differs = (limit ^ bits.value) & bits.mask;
    if (!differs)
        return limit;
    const auto position = static_cast<std::uint32_t>(std::bit_width(differs) - 1);
    const auto differingBit = std::uint64_t{1} << position;
    const auto suffix = mask(position + 1);
    if (!(limit & differingBit))
        return (limit & ~suffix) | (bits.value & bits.mask & suffix);
    // The highest mismatch would lower the value. Raise the lowest free
    // zero above it, then fill the rest with the smallest matching suffix.
    const auto available = ~limit & ~bits.mask & ~suffix;
    if (!available)
        return std::nullopt;
    const auto raised = static_cast<std::uint32_t>(std::countr_zero(available));
    const auto below = mask(raised + 1);
    return (limit & ~below) | (std::uint64_t{1} << raised) | (bits.value & bits.mask & below);
}

std::optional<std::uint64_t> matchingAtOrBefore(std::uint64_t limit, const IndexedSelectorBits& bits) noexcept {
    if (bits.links)
        return adjacentCorrelatedSelector(limit, bits, false);
    auto complement = bits;
    complement.value = ~complement.value;
    const auto result = matchingAtOrAfter(~limit, complement);
    return result ? std::optional(~*result) : std::nullopt;
}

std::uint64_t matchingCount(std::uint64_t first, std::uint64_t last, std::uint64_t known) noexcept {
    if (!known)
        return last - first + 1;
    // In the sequence of matching values, the free bits form a dense counter.
    // Higher bits that agree cancel when subtracting the two counter values.
    auto free = ~known & mask(static_cast<std::uint32_t>(std::bit_width(first ^ last)));
    std::uint64_t a = 0, b = 0, weight = 1;
    while (free) {
        const auto bit = std::uint64_t{1} << std::countr_zero(free);
        if (first & bit)
            a |= weight;
        if (last & bit)
            b |= weight;
        free &= free - 1;
        weight <<= 1;
    }
    return b - a + 1;
}

IndexedDataBits indexedCandidates(const Cell& cell, std::uint32_t firstBit, std::int64_t firstSelector,
                                 std::int64_t lastSelector, IndexedSelectorBits bits) noexcept {
    if (bits.impossible || cell.inputs[1].empty())
        return {};
    const auto [selectorMin, selectorMax] = indexedSelectorBounds(cell);
    const auto low = std::max(selectorMin, std::min(firstSelector, lastSelector));
    const auto high = std::min(selectorMax, std::max(firstSelector, lastSelector));
    if (low > high)
        return {};
    constexpr auto sign = std::uint64_t{1} << 63;
    // Signed and unsigned indices share a monotone key. In the legal index
    // interval the sign bias changes only the sign bit of the raw encoding.
    bits.value ^= sign & bits.mask;
    const auto minKey = static_cast<std::uint64_t>(low) ^ sign;
    const auto maxKey = static_cast<std::uint64_t>(high) ^ sign;
    const auto firstMatch = matchingAtOrAfter(minKey, bits);
    if (!firstMatch || *firstMatch > maxKey)
        return {};
    const auto lastMatch = *matchingAtOrBefore(maxKey, bits);
    const bool decreasing = firstSelector > lastSelector;
    const auto start = decreasing ? lastMatch : *firstMatch;
    const auto original = static_cast<std::uint64_t>(firstSelector) ^ sign;
    const auto skip = decreasing ? original - start : start - original;
    const auto first = firstBit + static_cast<std::uint32_t>(skip * cell.elemWidth);
    const auto last = first + static_cast<std::uint32_t>((lastMatch - *firstMatch) * cell.elemWidth);
    const auto fixedOrDependent = bits.mask | (bits.links ? bits.links->followers : 0);
    return {first, static_cast<std::uint32_t>(matchingCount(*firstMatch, lastMatch, fixedOrDependent)),
            last, cell.elemWidth, start, std::move(bits), decreasing};
}

} // namespace

std::optional<std::uint32_t> IndexedDataBits::atOrAfter(std::uint32_t bit) const noexcept {
    if (!count || bit > last)
        return std::nullopt;
    if (bit <= first)
        return first;
    const auto offset = (bit - first - 1) / stride + 1;
    const auto limit = decreasing ? firstSelector - offset : firstSelector + offset;
    const auto match = decreasing ? matchingAtOrBefore(limit, selector) : matchingAtOrAfter(limit, selector);
    if (!match)
        return std::nullopt;
    const auto distance = decreasing ? firstSelector - *match : *match - firstSelector;
    if (distance > (last - first) / stride)
        return std::nullopt;
    return first + static_cast<std::uint32_t>(distance) * stride;
}

std::optional<std::uint32_t> IndexedDataBits::atOrBefore(std::uint32_t bit) const noexcept {
    if (!count || bit < first)
        return std::nullopt;
    if (bit >= last)
        return last;
    const auto offset = (bit - first) / stride;
    const auto limit = decreasing ? firstSelector - offset : firstSelector + offset;
    const auto match = decreasing ? matchingAtOrAfter(limit, selector) : matchingAtOrBefore(limit, selector);
    if (!match)
        return std::nullopt;
    const auto distance = decreasing ? firstSelector - *match : *match - firstSelector;
    if (distance > (last - first) / stride)
        return std::nullopt;
    return first + static_cast<std::uint32_t>(distance) * stride;
}

IndexedBitSpan indexedReadSpan(const Cell& c, std::uint64_t selector) noexcept {
    const auto read = indexedReadLayout(c);
    return read ? indexedOverlap(c, *read, c.width, selector) : IndexedBitSpan{};
}

IndexedDataBits indexedReadDataBits(const Cell& c, std::uint32_t outputBit, IndexedSelectorBits bits) noexcept {
    const auto read = indexedReadLayout(c);
    if (!read || outputBit >= c.width || c.inputs[1].empty())
        return {};
    // Require this output bit to overlap the available input, even when the
    // rest of a padded read can extend beyond the declared data.
    const auto firstForBit = -static_cast<std::int64_t>(outputBit / c.elemWidth);
    auto lastForBit = static_cast<std::int64_t>(read->available) - 1 - outputBit;
    if (lastForBit < 0)
        lastForBit -= c.elemWidth - 1; // round toward negative infinity
    const auto first = std::max(read->first, firstForBit);
    const auto last = std::min(read->last, lastForBit / c.elemWidth);
    if (first > last)
        return {};
    const auto left = read->origin + read->direction * first;
    const auto right = read->origin + read->direction * last;
    return indexedCandidates(c, static_cast<std::uint32_t>(first * c.elemWidth + outputBit), left, right, bits);
}

namespace {

std::optional<IndexedLayout> indexedWriteLayout(const Cell& c) noexcept {
    if (c.inputs.size() != 3 || c.elemWidth == 0)
        return std::nullopt;
    const auto baseWidth = c.inputs[0].width();
    const auto dataWidth = c.inputs[2].width();
    if (!baseWidth || !dataWidth)
        return std::nullopt;
    const std::int64_t direction = c.rangeLeft >= c.rangeRight ? 1 : -1;
    const auto range = (static_cast<std::int64_t>(c.rangeLeft) - c.rangeRight) * direction;
    const auto origin = static_cast<std::int64_t>(c.rangeRight) - c.indexAdjustment;
    if (c.clipPartialWrite) {
        const auto available = static_cast<std::uint32_t>(std::min<std::uint64_t>(baseWidth,
            (static_cast<std::uint64_t>(range) + 1) * c.elemWidth));
        return IndexedLayout{origin, direction, -static_cast<std::int64_t>((dataWidth - 1) / c.elemWidth),
                             (available - 1) / c.elemWidth, available};
    }
    if (dataWidth > baseWidth)
        return std::nullopt;
    return IndexedLayout{origin, direction, 0, std::min<std::int64_t>(range, (baseWidth - dataWidth) / c.elemWidth),
                         baseWidth};
}

} // namespace

IndexedBitSpan indexedWriteSpan(const Cell& c, std::uint64_t selector) noexcept {
    const auto write = indexedWriteLayout(c);
    if (!write)
        return {};
    const auto overlap = indexedOverlap(c, *write, c.inputs[2].width(), selector);
    return {overlap.outputOffset, overlap.inputOffset, overlap.width};
}

IndexedDataBits indexedWriteDataBits(const Cell& c, std::uint32_t outputBit, IndexedSelectorBits bits) noexcept {
    const auto write = indexedWriteLayout(c);
    if (!write || outputBit >= std::min(c.width, write->available))
        return {};
    // A candidate window must begin at or below this bit and end at or above it.
    const auto distance = static_cast<std::int64_t>(outputBit) - (c.inputs[2].width() - 1);
    const auto firstElement = std::max(write->first, (distance + (distance > 0 ? c.elemWidth - 1 : 0)) / c.elemWidth);
    const auto lastElement = std::min<std::int64_t>(write->last, outputBit / c.elemWidth);
    if (firstElement > lastElement)
        return {};
    const auto left = write->origin + write->direction * lastElement;
    const auto right = write->origin + write->direction * firstElement;
    return indexedCandidates(c, static_cast<std::uint32_t>(outputBit - lastElement * c.elemWidth), left, right, bits);
}

std::optional<SigSpec> simplifyCell(const Cell& c) {
    switch (c.kind) {
        case CellKind::ToTwoState: return foldTwoState(c.inputs.at(0));
        case CellKind::CaseEq:
        case CellKind::CaseZEq:
        case CellKind::CaseXEq: return foldCaseComparison(c);
        case CellKind::CaseInferredDefault:
        case CellKind::CaseZInferredDefault: {
            const auto selector = c.inputs.at(1).asConst();
            if (!selector)
                return std::nullopt;
            if (std::ranges::any_of(selector->bits(), [&](Logic level) { return caseDefaultNeedsMatch(c.kind, level); }))
                return c.inputs.at(0);
            return SigSpec::constant(1, c.width);
        }
        case CellKind::Mux: {
            const auto& A = c.inputs.at(0);
            const auto& B = c.inputs.at(1);
            if (A == B)
                return A;
            if (auto s = c.inputs.at(2).asConst()) {
                if (s->isFullyDefined())
                    return s->isZero() ? A : B;
            }
            return std::nullopt;
        }
        case CellKind::DynSelect: {
            const auto padding = [&](std::uint32_t width) {
                return c.usesZeroReadPadding() ? SigSpec::constant(0, width) : SigSpec::allX(width);
            };
            if (c.readPadding() && hasLiteralNonBinary(c.inputs.at(1)))
                return padding(c.width);
            auto idx = constUint(c.inputs.at(1));
            if (!idx)
                return std::nullopt;
            const auto read = indexedReadSpan(c, *idx);
            SigSpec result = padding(read.outputOffset);
            result.append(c.inputs[0].extract(read.inputOffset, read.width));
            result.append(padding(c.width - read.outputOffset - read.width));
            if (c.indexedReadFill == IndexedReadFill::CastToTwoState)
                return foldTwoState(result);
            return result;
        }
        case CellKind::DynInsert: {
            const auto& A = c.inputs.at(0);
            if (c.ignoreNonBinaryWriteIndex && hasLiteralNonBinary(c.inputs.at(1)))
                return A;
            auto idx = constUint(c.inputs.at(1));
            if (!idx)
                return std::nullopt;
            const auto write = indexedWriteSpan(c, *idx);
            return write.width == 0 ? A : A.replaced(write.outputOffset, c.inputs.at(2).extract(write.inputOffset, write.width));
        }
        case CellKind::Resolve:
        case CellKind::Opaque: return std::nullopt;
        case CellKind::Shl:
        case CellKind::Shr:
        case CellKind::Sshr: {
            // a shift by a constant amount is wiring: the bits move, zeros (or sign copies) fill
            const auto& A = c.inputs.at(0);
            if (A.asConst() || A.width() == 0)
                break; // a constant value folds below
            const auto amount = constUint(c.inputs.at(1));
            if (!amount)
                break;
            const std::uint32_t w = c.width;
            const bool arith = c.kind == CellKind::Sshr && c.isSigned;
            const std::uint64_t k = *amount;
            SigSpec out;
            for (std::uint32_t i = 0; i < w; ++i) {
                if (c.kind == CellKind::Shl) {
                    out.append(i >= k && i - k < A.width() ? A.bit(static_cast<std::uint32_t>(i - k))
                                                           : SigSpec::constant(0, 1));
                }
                else if (i + k < A.width())
                    out.append(A.bit(static_cast<std::uint32_t>(i + k)));
                else
                    out.append(arith ? A.bit(A.width() - 1) : SigSpec::constant(0, 1));
            }
            return out;
        }
        default: break;
    }

    const auto n = inputCount(c.kind);
    if ((n == 1 || n == 2) && (c.width > 64 || std::ranges::any_of(c.inputs, [](const SigSpec& in) {
                                   return in.width() > 64;
                               })))
        if (auto r = foldWide(c))
            return r;
    if (n == 1) {
        auto a = constUint(c.inputs.at(0));
        if (!a)
            return std::nullopt;
        return foldUnary(c, *a, c.inputs[0].width());
    }
    if (n == 2) {
        // identities of the bitwise operators: x & 1..1 = x, x & 0 = 0, x | 0 = x, x | 1..1 = 1..1, x ^ 0 = x
        if ((c.kind == CellKind::And || c.kind == CellKind::Or || c.kind == CellKind::Xor) &&
            c.inputs.at(0).width() == c.width && c.inputs.at(1).width() == c.width) {
            for (int k = 0; k < 2; ++k) {
                const auto cb = c.inputs[static_cast<std::size_t>(k)].asConst();
                if (!cb || !cb->isFullyDefined())
                    continue;
                const auto& other = c.inputs[static_cast<std::size_t>(1 - k)];
                const bool zero = cb->isZero();
                const bool ones = std::ranges::all_of(cb->bits(), [](Logic b) { return b == Logic::L1; });
                if (c.kind == CellKind::And && zero)
                    return c.inputs[static_cast<std::size_t>(k)];
                if (c.kind == CellKind::And && ones)
                    return other;
                if (c.kind == CellKind::Or && zero)
                    return other;
                if (c.kind == CellKind::Or && ones)
                    return c.inputs[static_cast<std::size_t>(k)];
                if (c.kind == CellKind::Xor && zero)
                    return other;
            }
        }
        // x && 0 = 0, x || 1 = 1: the result does not depend on x (BrianHG DDR3: busy = busy_e ^
        // (ena && TOGGLE[x]) with TOGGLE[x] = 0 is no combinational path from ena to busy)
        if ((c.kind == CellKind::LogicAnd || c.kind == CellKind::LogicOr))
            for (const auto& in : c.inputs) {
                const auto cv = in.asConst();
                if (!cv || !cv->isFullyDefined())
                    continue;
                if (c.kind == CellKind::LogicAnd && cv->isZero())
                    return bool1(false).resized(c.width, false);
                if (c.kind == CellKind::LogicOr && !cv->isZero())
                    return bool1(true).resized(c.width, false);
            }
        auto a = constUint(c.inputs.at(0));
        auto b = constUint(c.inputs.at(1));
        if (!a || !b)
            return std::nullopt;
        return foldBinary(c, *a, *b, c.inputs[0].width(), c.inputs[1].width());
    }
    return std::nullopt;
}

} // namespace opencdc::ir
