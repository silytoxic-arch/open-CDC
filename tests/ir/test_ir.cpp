#include "ir/ConstFold.h"
#include "ir/Design.h"
#include "ir/Dump.h"

#include <catch2/catch_test_macros.hpp>

#include <iterator>
#include <set>

using namespace opencdc;
using namespace opencdc::ir;

namespace {

Net makeNet(std::string name, std::uint32_t width, NetKind kind = NetKind::Wire, PortDir dir = PortDir::None) {
    Net n;
    n.name = std::move(name);
    n.width = width;
    n.msb = static_cast<std::int32_t>(width) - 1;
    n.lsb = 0;
    n.kind = kind;
    n.dir = dir;
    return n;
}

} // namespace

TEST_CASE("ConstBits conversions and formatting", "[ir][const]") {
    auto c = ConstBits::fromUint(0b1010, 4);
    CHECK(c.toString() == "4'b1010");
    CHECK(c.toUint() == 10u);
    CHECK(c.toInt() == -6);
    CHECK_FALSE(c.isZero());

    ConstBits x(3, Logic::X);
    x[0] = Logic::L1;
    x[2] = Logic::Z;
    CHECK(x.toString() == "3'bzx1");
    CHECK_FALSE(x.isFullyDefined());
    CHECK_FALSE(x.toUint().has_value());

    auto big = ConstBits::fromUint(0xAB, 72);
    CHECK(big.toString() == "72'h0000000000000000ab");
    CHECK(big.extract(4, 4).toUint() == 0xAu);
}

TEST_CASE("SigSpec normalizes, extracts and replaces", "[ir][sigspec]") {
    const NetId a{0};
    const NetId b{1};
    SigSpec s = SigSpec::net(a, 4);                 // a[3:0]
    s.append(SigSpec::net(b, 2, 2));                // b[3:2]
    s.append(SigSpec::constant(0b1, 1));
    s.append(SigSpec::constant(0b0, 1));
    REQUIRE(s.width() == 8);
    REQUIRE(s.chunks().size() == 3);                // the two constants merged
    CHECK(s.chunks()[2].constant.toString() == "2'b01");

    // Adjacent bits of the same net merge back into one chunk.
    SigSpec m = SigSpec::net(a, 2, 0);
    m.append(SigSpec::net(a, 2, 2));
    CHECK(m == SigSpec::net(a, 4));

    auto mid = s.extract(3, 3);                     // a[3], b[3:2]
    REQUIRE(mid.chunks().size() == 2);
    CHECK(mid.chunks()[0] == SigChunk{a, 3, 1, {}});
    CHECK(mid.chunks()[1] == SigChunk{b, 2, 2, {}});

    auto rep = s.replaced(0, SigSpec::constant(0xF, 4));
    CHECK(rep.extract(0, 4).asConst()->toUint() == 0xFu);
    CHECK(rep.extract(4, 4) == s.extract(4, 4));

    CHECK(SigSpec::net(a, 1).resized(3, true) == SigSpec::net(a, 1).repeated(3));
    CHECK(SigSpec::net(a, 4).resized(6, false).extract(4, 2).asConst()->isZero());
    CHECK(SigSpec::net(a, 4).resized(2, false) == SigSpec::net(a, 2));
    CHECK(s.references(b));
    CHECK_FALSE(SigSpec::constant(1, 1).references(a));
    CHECK(SigSpec::net(a, 4).onlyReferences(a));
}

TEST_CASE("SigSpec: a constant part written in place into a constant", "[ir][sigspec]") {
    SigSpec c = SigSpec::allX(8);
    CHECK(c.overwriteConst(2, SigSpec::constant(0b11, 2)));
    CHECK(c.asConst()->toString() == "8'bxxxx11xx");
    CHECK(c.overwriteConst(0, SigSpec::constant(0, 8)));
    CHECK(c.asConst()->isZero());
    // negative: not in place when either side is not all constant, or out of range
    const NetId a{0};
    SigSpec n = SigSpec::net(a, 4);
    CHECK_FALSE(n.overwriteConst(0, SigSpec::constant(1, 1)));
    CHECK(n == SigSpec::net(a, 4));
    CHECK_FALSE(c.overwriteConst(0, SigSpec::net(a, 1)));
    CHECK_FALSE(c.overwriteConst(7, SigSpec::constant(0, 2)));
    CHECK(c.asConst()->isZero());
}

TEST_CASE("Constant folding of arithmetic, comparison and logic", "[ir][fold]") {
    auto fold = [](CellKind k, std::uint64_t a, std::uint64_t b, std::uint32_t w, std::uint32_t outW,
                   bool isSigned = false) {
        Cell c;
        c.kind = k;
        c.width = outW;
        c.isSigned = isSigned;
        c.inputs = {SigSpec::constant(a, w), SigSpec::constant(b, w)};
        auto r = simplifyCell(c);
        REQUIRE(r.has_value());
        REQUIRE(r->asConst());
        return *r->asConst()->toUint();
    };
    CHECK(fold(CellKind::Add, 15, 1, 4, 4) == 0);   // wraps
    CHECK(fold(CellKind::Sub, 0, 1, 4, 4) == 15);
    CHECK(fold(CellKind::Mul, 3, 5, 8, 8) == 15);
    CHECK(fold(CellKind::Shl, 1, 3, 8, 8) == 8);
    CHECK(fold(CellKind::Lt, 3, 5, 4, 1) == 1);
    CHECK(fold(CellKind::Lt, 0xF, 1, 4, 1) == 0);               // unsigned 15 < 1
    CHECK(fold(CellKind::Lt, 0xF, 1, 4, 1, true) == 1);         // signed -1 < 1
    CHECK(fold(CellKind::Eq, 7, 7, 3, 1) == 1);
    CHECK(fold(CellKind::LogicAnd, 2, 0, 2, 1) == 0);
    CHECK(fold(CellKind::Xnor, 0b1100, 0b1010, 4, 4) == 0b1001);

    Cell div;
    div.kind = CellKind::Div;
    div.width = 4;
    div.inputs = {SigSpec::constant(5, 4), SigSpec::constant(0, 4)};
    CHECK_FALSE(simplifyCell(div)->asConst()->isFullyDefined()); // x/0 = x

    Cell red;
    red.kind = CellKind::ReduceXor;
    red.width = 1;
    red.inputs = {SigSpec::constant(0b0111, 4)};
    CHECK(simplifyCell(red)->asConst()->toUint() == 1u);
}

TEST_CASE("Constant folding of values wider than 64 bits", "[ir][fold]") {
    // taxi's XFCP ID ROM: (ID_STR >> (i*8)) > 0 with an 80-bit string parameter
    // a wide constant from a hex string, LSB first
    auto wide = [](const std::string& hex, std::uint32_t width) {
        std::vector<Logic> bits(width, Logic::L0);
        std::uint32_t pos = 0;
        for (auto it = hex.rbegin(); it != hex.rend() && pos < width; ++it) {
            const int v = std::stoi(std::string(1, *it), nullptr, 16);
            for (int k = 0; k < 4 && pos < width; ++k, ++pos)
                bits[pos] = ((v >> k) & 1) != 0 ? Logic::L1 : Logic::L0;
        }
        return SigSpec::constant(ConstBits(std::move(bits)));
    };
    auto fold = [](CellKind k, SigSpec a, SigSpec b, std::uint32_t w, bool isSigned = false) {
        Cell c;
        c.kind = k;
        c.width = w;
        c.isSigned = isSigned;
        c.inputs = {std::move(a), std::move(b)};
        return simplifyCell(c);
    };
    const auto str = wide("53746174697374696373", 80); // "Statistics"
    // shifts and comparisons
    auto r = fold(CellKind::Shr, str, SigSpec::constant(72, 32), 80);
    REQUIRE(r);
    CHECK(r->width() == 80);
    CHECK(*r == wide("53", 80));
    CHECK(*fold(CellKind::Gt, *r, SigSpec::constant(0, 32), 1) == SigSpec::constant(1, 1));
    CHECK(*fold(CellKind::Shr, str, SigSpec::constant(80, 32), 80) == wide("0", 80));
    CHECK(*fold(CellKind::Shl, wide("1", 70), SigSpec::constant(69, 8), 70) == wide("200000000000000000", 70));
    CHECK(*fold(CellKind::Eq, str, wide("53746174697374696373", 80), 1) == SigSpec::constant(1, 1));
    CHECK(*fold(CellKind::Ne, str, wide("53746174697374696372", 80), 1) == SigSpec::constant(1, 1));
    CHECK(*fold(CellKind::Lt, wide("1", 80), str, 1) == SigSpec::constant(1, 1));
    // signed: the top bit of an 80-bit value is its sign
    CHECK(*fold(CellKind::Lt, wide("80000000000000000000", 80), wide("1", 80), 1, true) == SigSpec::constant(1, 1));
    CHECK(*fold(CellKind::Lt, wide("80000000000000000000", 80), wide("1", 80), 1) == SigSpec::constant(0, 1));
    CHECK(*fold(CellKind::Sshr, wide("80000000000000000000", 80), SigSpec::constant(76, 8), 80, true) ==
          wide("fffffffffffffffffff8", 80));
    // arithmetic and bitwise operators carry over 64 bits
    CHECK(*fold(CellKind::Add, wide("ffffffffffffffff", 80), wide("1", 80), 80) == wide("10000000000000000", 80));
    CHECK(*fold(CellKind::Sub, wide("10000000000000000", 80), wide("1", 80), 80) == wide("ffffffffffffffff", 80));
    CHECK(*fold(CellKind::Xor, str, str, 80) == wide("0", 80));
    CHECK(*fold(CellKind::LogicAnd, str, SigSpec::constant(0, 1), 1) == SigSpec::constant(0, 1));
    // a narrow value in a wide result: ~0 sets every bit
    Cell n;
    n.kind = CellKind::Not;
    n.width = 72;
    n.inputs = {SigSpec::constant(0, 8)};
    CHECK(*simplifyCell(n) == wide("ffffffffffffffffff", 72));
    Cell red;
    red.kind = CellKind::ReduceOr;
    red.width = 1;
    red.inputs = {wide("100000000000000000000", 84)};
    CHECK(*simplifyCell(red) == SigSpec::constant(1, 1));
    // negative: undefined bits and the operators that are not folded stay cells
    std::vector<Logic> xbits(80, Logic::L0);
    xbits[70] = Logic::X;
    CHECK_FALSE(fold(CellKind::Gt, SigSpec::constant(ConstBits(xbits)), SigSpec::constant(0, 8), 1).has_value());
    CHECK_FALSE(fold(CellKind::Mul, str, wide("2", 80), 80).has_value());
}

TEST_CASE("Bitwise identities with a constant operand", "[ir][fold]") {
    const NetId a{0};
    Cell c;
    c.width = 4;
    c.kind = CellKind::And;
    c.inputs = {SigSpec::net(a, 4), SigSpec::constant(0xF, 4)};
    CHECK(simplifyCell(c) == SigSpec::net(a, 4));
    c.inputs = {SigSpec::constant(0, 4), SigSpec::net(a, 4)};
    CHECK(simplifyCell(c) == SigSpec::constant(0, 4));
    c.kind = CellKind::Or;
    CHECK(simplifyCell(c) == SigSpec::net(a, 4));
    c.inputs = {SigSpec::net(a, 4), SigSpec::constant(0xF, 4)};
    CHECK(simplifyCell(c) == SigSpec::constant(0xF, 4));
    c.kind = CellKind::Xor;
    c.inputs = {SigSpec::net(a, 4), SigSpec::constant(0, 4)};
    CHECK(simplifyCell(c) == SigSpec::net(a, 4));
    // negative: partial masks, X constants and inverting identities stay
    c.kind = CellKind::And;
    c.inputs = {SigSpec::net(a, 4), SigSpec::constant(0x5, 4)};
    CHECK_FALSE(simplifyCell(c).has_value());
    c.inputs = {SigSpec::net(a, 4), SigSpec::allX(4)};
    CHECK_FALSE(simplifyCell(c).has_value());
    c.kind = CellKind::Xor;
    c.inputs = {SigSpec::net(a, 4), SigSpec::constant(0xF, 4)};
    CHECK_FALSE(simplifyCell(c).has_value());
}

TEST_CASE("Mux and dynamic select simplification", "[ir][fold]") {
    const NetId a{0};
    const NetId b{1};
    const NetId s{2};
    Cell mux;
    mux.kind = CellKind::Mux;
    mux.width = 4;
    mux.inputs = {SigSpec::net(a, 4), SigSpec::net(b, 4), SigSpec::constant(1, 1)};
    CHECK(simplifyCell(mux) == SigSpec::net(b, 4));
    mux.inputs[2] = SigSpec::constant(0, 1);
    CHECK(simplifyCell(mux) == SigSpec::net(a, 4));
    mux.inputs[2] = SigSpec::net(s, 1);
    CHECK_FALSE(simplifyCell(mux).has_value());
    mux.inputs[1] = SigSpec::net(a, 4);                  // A == B
    CHECK(simplifyCell(mux) == SigSpec::net(a, 4));

    // a[7:0] viewed as 4 elements of 2 bits, declared [3:0]; select element 2.
    Cell sel;
    sel.kind = CellKind::DynSelect;
    sel.width = 2;
    sel.elemWidth = 2;
    sel.rangeLeft = 3;
    sel.rangeRight = 0;
    sel.inputs = {SigSpec::net(a, 8), SigSpec::constant(2, 2)};
    CHECK(simplifyCell(sel) == SigSpec::net(a, 2, 4));
    // Ascending range [0:3]: element 0 is the most significant.
    sel.rangeLeft = 0;
    sel.rangeRight = 3;
    sel.inputs[1] = SigSpec::constant(0, 2);
    CHECK(simplifyCell(sel) == SigSpec::net(a, 2, 6));

    Cell ins;
    ins.kind = CellKind::DynInsert;
    ins.width = 8;
    ins.elemWidth = 2;
    ins.rangeLeft = 3;
    ins.rangeRight = 0;
    ins.inputs = {SigSpec::net(a, 8), SigSpec::constant(1, 2), SigSpec::net(b, 2)};
    CHECK(simplifyCell(ins) == SigSpec::net(a, 8).replaced(2, SigSpec::net(b, 2)));
    CHECK(indexedWriteDataBits(ins, 4).first == 0);
    CHECK(indexedWriteDataBits(ins, 5).first == 1);
    CHECK(indexedWriteDataBits(ins, 5).count == 1);
    ins.inputs[2] = SigSpec::net(b, 4); // a replacement may span adjacent elements
    CHECK(indexedWriteDataBits(ins, 3).first == 1);
    CHECK(indexedWriteDataBits(ins, 3).count == 2);
    CHECK(indexedWriteDataBits(ins, 7).first == 3);
    CHECK(indexedWriteDataBits(ins, 7).count == 1); // the last legal replacement starts at bit 4
    ins.inputs[2] = SigSpec::net(b, 1);
    CHECK(indexedWriteDataBits(ins, 5).count == 0);
    ins.rangeLeft = -1;
    ins.rangeRight = -4;
    ins.isSigned = true;
    ins.inputs[1] = SigSpec::constant(0b101, 3);
    CHECK(simplifyCell(ins) == SigSpec::net(a, 8).replaced(2, SigSpec::net(b, 1)));
    ins.rangeLeft = 2147483647;
    ins.rangeRight = -2147483647 - 1;
    ins.inputs[1] = SigSpec::constant(0, 32);
    CHECK(simplifyCell(ins) == SigSpec::net(a, 8)); // the offset must not wrap to bit 0

    CHECK(elementOffset(5, 7, 0) == 5u);
    CHECK(elementOffset(5, 0, 7) == 2u);
    CHECK_FALSE(elementOffset(8, 7, 0).has_value());
}

TEST_CASE("Indexed read candidates match every representable fixed read", "[ir][fold]") {
    Cell read;
    read.kind = CellKind::DynSelect;
    for (const bool ascending : {false, true}) {
        read.rangeLeft = ascending ? -2 : 1;
        read.rangeRight = ascending ? 1 : -2;
        for (const bool padded : {false, true})
            for (const bool signedIndex : {false, true})
                for (const std::uint32_t indexBits : {1u, 2u, 3u})
                    for (const std::uint32_t stride : {1u, 2u, 3u})
                        for (const std::uint32_t width : {1u, 2u, 5u})
                            for (const std::int32_t adjustment : {-2, 0, 2}) {
                                read.padPartialRead = padded;
                                read.isSigned = signedIndex;
                                read.elemWidth = stride;
                                read.width = width;
                                read.indexAdjustment = adjustment;
                                read.inputs = {SigSpec::net(NetId{0}, 4 * stride - 1),
                                               SigSpec::net(NetId{1}, indexBits)};
                                for (std::uint32_t bit = 0; bit < width; ++bit) {
                                    CAPTURE(ascending, padded, signedIndex, indexBits, stride, width, adjustment, bit);
                                    std::set<std::uint32_t> expected;
                                    for (std::uint32_t index = 0; index < (1u << indexBits); ++index)
                                        if (const auto in = indexedReadSpan(read, index).sourceBit(bit))
                                            expected.insert(*in);
                                    const auto data = indexedReadDataBits(read, bit);
                                    std::set<std::uint32_t> actual;
                                    for (std::uint32_t i = 0; i < data.count; ++i)
                                        actual.insert(data.first + i * stride);
                                    CHECK(actual == expected);
                                }
                            }
    }
}

TEST_CASE("A clipped indexed write keeps the matching RHS positions", "[ir][fold]") {
    Cell write;
    write.kind = CellKind::DynInsert;
    write.width = 3;
    write.elemWidth = 1;
    write.rangeLeft = 2;
    write.rangeRight = 0;
    write.isSigned = true;
    write.clipPartialWrite = true;
    const auto base = SigSpec::net(NetId{0}, 3);
    const auto value = SigSpec::net(NetId{1}, 2);
    write.inputs = {base, SigSpec::constant(2, 3), value};
    CHECK(simplifyCell(write) == base.replaced(2, value.extract(0, 1)));
    write.inputs[1] = SigSpec::constant(7, 3); // signed -1
    CHECK(simplifyCell(write) == base.replaced(0, value.extract(1, 1)));
    write.inputs[1] = SigSpec::constant(6, 3); // signed -2, wholly outside
    CHECK(simplifyCell(write) == base);

    write.inputs[1] = SigSpec::constant(7, 3);
    const auto wide = SigSpec::net(NetId{1}, 5);
    write.inputs[2] = wide;
    CHECK(simplifyCell(write) == wide.extract(1, 3));
}

TEST_CASE("An explicitly nonbinary indexed write keeps its base under Verilog rules", "[ir][fold]") {
    const auto base = SigSpec::net(NetId{0}, 4);
    auto index = SigSpec::net(NetId{1}, 64);
    index.append(SigSpec::constant(ConstBits(1, Logic::Z)));
    Cell write;
    write.kind = CellKind::DynInsert;
    write.width = 4;
    write.elemWidth = 1;
    write.rangeLeft = 3;
    write.inputs = {base, index, SigSpec::constant(1, 1)};
    CHECK_FALSE(simplifyCell(write).has_value());
    write.ignoreNonBinaryWriteIndex = true;
    CHECK(simplifyCell(write) == base);

    ConstBits states(4, Logic::L0);
    states[1] = Logic::L1;
    states[2] = Logic::X;
    states[3] = Logic::Z;
    Cell cast;
    cast.kind = CellKind::ToTwoState;
    cast.width = 4;
    cast.inputs = {SigSpec::constant(std::move(states))};
    CHECK(simplifyCell(cast) == SigSpec::constant(2, 4));
}

TEST_CASE("An indexed read can zero-fill undefined bits of a two-state result", "[ir][fold]") {
    Cell read;
    read.kind = CellKind::DynSelect;
    read.width = 2;
    read.elemWidth = 1;
    read.rangeLeft = 2;
    read.padPartialRead = true;
    read.inputs = {SigSpec::constant(4, 3), SigSpec::constant(2, 2)};
    auto fourState = SigSpec::constant(1, 1);
    fourState.append(SigSpec::allX(1));
    CHECK(simplifyCell(read) == fourState);
    read.indexedReadFill = IndexedReadFill::Zero;
    CHECK(simplifyCell(read) == SigSpec::constant(1, 2));
    read.inputs[1] = SigSpec::constant(3, 2);
    CHECK(simplifyCell(read) == SigSpec::constant(0, 2));
    read.inputs[1] = SigSpec::allX(2);
    CHECK(simplifyCell(read) == SigSpec::constant(0, 2));

    ConstBits levels(3, Logic::L0);
    levels[1] = Logic::L1;
    levels[2] = Logic::Z;
    read.inputs = {SigSpec::constant(std::move(levels)), SigSpec::constant(1, 2)};
    read.indexedReadFill = IndexedReadFill::CastToTwoState;
    CHECK(simplifyCell(read) == SigSpec::constant(1, 2));
}

TEST_CASE("Partial selector candidates match the reachable fixed reads and writes", "[ir][fold]") {
    for (const bool ascending : {false, true})
        for (const bool signedIndex : {false, true})
            for (const std::uint32_t stride : {1u, 2u, 3u})
                for (const std::int32_t adjustment : {-2, 0, 2}) {
                    Cell read;
                    read.kind = CellKind::DynSelect;
                    read.rangeLeft = ascending ? -3 : 3;
                    read.rangeRight = ascending ? 3 : -3;
                    read.isSigned = signedIndex;
                    read.elemWidth = stride;
                    read.indexAdjustment = adjustment;
                    read.padPartialRead = true;
                    read.width = 5;
                    read.inputs = {SigSpec::net(NetId{0}, 7 * stride - 1), SigSpec::net(NetId{1}, 3)};
                    Cell write = read;
                    write.kind = CellKind::DynInsert;
                    write.clipPartialWrite = true;
                    write.width = write.inputs[0].width();
                    write.inputs.push_back(SigSpec::net(NetId{2}, 5));

                    for (const Cell& cell : {read, write}) {
                        const bool reading = cell.kind == CellKind::DynSelect;
                        const auto sourceWidth = cell.inputs[reading ? 0 : 2].width();
                        for (std::uint32_t bit = 0; bit < cell.width; ++bit)
                            for (std::uint32_t mask = 0; mask < 8; ++mask)
                                for (std::uint32_t value = 0; value < 8; ++value) {
                                    if ((value & mask) != value)
                                        continue;
                                    CAPTURE(ascending, signedIndex, stride, adjustment, reading, bit, mask, value);
                                    std::set<std::uint32_t> expected;
                                    for (std::uint32_t index = 0; index < 8; ++index) {
                                        if ((index & mask) != value)
                                            continue;
                                        const auto span = reading ? indexedReadSpan(cell, index)
                                                                  : indexedWriteSpan(cell, index);
                                        if (const auto in = span.sourceBit(bit))
                                            expected.insert(*in);
                                    }
                                    const IndexedSelectorBits selector{mask, value};
                                    const auto data = reading ? indexedReadDataBits(cell, bit, selector)
                                                              : indexedWriteDataBits(cell, bit, selector);
                                    CHECK(data.count == expected.size());
                                    for (std::uint32_t query = 0; query <= sourceWidth; ++query) {
                                        const auto next = expected.lower_bound(query);
                                        const auto after = expected.upper_bound(query);
                                        CAPTURE(query);
                                        CHECK(data.atOrAfter(query) == (next == expected.end()
                                            ? std::nullopt : std::optional{*next}));
                                        CHECK(data.atOrBefore(query) == (after == expected.begin()
                                            ? std::nullopt : std::optional{*std::prev(after)}));
                                    }
                                }
                    }
                }
}

TEST_CASE("Correlated selector successors and predecessors match every legal encoding", "[ir][fold]") {
    for (const auto opposite : {0b00001u, 0b00110u, 0b00111u}) {
        IndexedSelectorBits selector;
        selector.links = std::make_shared<const IndexedSelectorLinks>(
            IndexedSelectorLinks{0b000111u, {{0b100000u, 0b100101u, opposite & 0b000101u},
                                            {0b010000u, 0b010010u, opposite & 0b000010u}}});
        for (const bool signedIndex : {false, true})
            for (const bool ascending : {false, true})
                for (const auto adjustment : {-2, 0, 2}) {
                    Cell read;
                    read.kind = CellKind::DynSelect;
                    read.rangeLeft = ascending ? -7 : 15;
                    read.rangeRight = ascending ? 15 : -7;
                    read.width = 3;
                    read.elemWidth = 2;
                    read.isSigned = signedIndex;
                    read.indexAdjustment = adjustment;
                    read.padPartialRead = true;
                    read.inputs = {SigSpec::net(NetId{0}, 45), SigSpec::net(NetId{1}, 6)};
                    Cell write = read;
                    write.kind = CellKind::DynInsert;
                    write.width = 45;
                    write.inputs.push_back(SigSpec::net(NetId{2}, 6));

                    for (const Cell& cell : {read, write}) {
                        const bool reading = cell.kind == CellKind::DynSelect;
                        const auto sourceWidth = cell.inputs[reading ? 0 : 2].width();
                        for (std::uint32_t bit = 0; bit < cell.width; ++bit) {
                            CAPTURE(opposite, signedIndex, ascending, adjustment, reading, bit);
                            std::set<std::uint32_t> expected;
                            for (const auto high : {0u, 0b100101u})
                                for (const auto middle : {0u, 0b010010u})
                                    for (const auto free : {0u, 0b001000u}) {
                                        const auto encoding = (high | middle | free) ^ opposite;
                                        const auto span = reading ? indexedReadSpan(cell, encoding)
                                                                  : indexedWriteSpan(cell, encoding);
                                        if (const auto source = span.sourceBit(bit))
                                            expected.insert(*source);
                                    }
                            const auto data = reading ? indexedReadDataBits(cell, bit, selector)
                                                      : indexedWriteDataBits(cell, bit, selector);
                            CHECK(data.count == expected.size());
                            for (std::uint32_t query = 0; query <= sourceWidth; ++query) {
                                const auto next = expected.lower_bound(query);
                                const auto after = expected.upper_bound(query);
                                CAPTURE(query);
                                CHECK(data.atOrAfter(query) == (next == expected.end()
                                    ? std::nullopt : std::optional{*next}));
                                CHECK(data.atOrBefore(query) == (after == expected.begin()
                                    ? std::nullopt : std::optional{*std::prev(after)}));
                            }
                        }
                    }
                }
    }
}

TEST_CASE("Design flattening offsets and instance tree", "[ir][design]") {
    Design d;
    ModuleBody leaf;
    leaf.name = "leaf";
    const NetId lclk = leaf.addNet(makeNet("clk", 1, NetKind::Wire, PortDir::In));
    const NetId lq = leaf.addNet(makeNet("q", 2, NetKind::Variable, PortDir::Out));
    leaf.ports = {{"clk", PortDir::In, lclk}, {"q", PortDir::Out, lq}};
    Register r;
    r.q = leaf.netSig(lq);
    r.d = SigSpec::constant(0, 2);
    r.clock = {leaf.netSig(lclk), Edge::Pos};
    leaf.registers.push_back(r);
    const ModuleId leafId = d.addBody(std::move(leaf));

    ModuleBody top;
    top.name = "top";
    const NetId tclk = top.addNet(makeNet("clk", 1, NetKind::Wire, PortDir::In));
    const NetId tw = top.addNet(makeNet("w", 4));
    top.children.push_back({"u0", leafId, "leaf", {{"clk", PortDir::In, lclk, top.netSig(tclk)}, {"q", PortDir::Out, lq, SigSpec::net(tw, 2)}}, {}, {}, {}, {}});
    top.children.push_back({"g[1].u1", leafId, "leaf", {{"clk", PortDir::In, lclk, top.netSig(tclk)}, {"q", PortDir::Out, lq, SigSpec::net(tw, 2, 2)}}, {}, {}, {}, {}});
    top.children.push_back({"u_bb", ModuleId{}, "missing", {}, {}, {}, {}, {}});
    const ModuleId topId = d.addBody(std::move(top));

    d.addTop(topId);
    REQUIRE(d.instances.size() == 3); // unresolved child has no node
    const auto& t = d.instance(d.tops.at(0));
    CHECK(t.hierPath == "top");
    REQUIRE(t.children.size() == 2);
    const auto& u1 = d.instance(t.children[1]);
    CHECK(u1.hierPath == "top.g[1].u1");
    CHECK(u1.childIndex == 1);
    CHECK(d.findInstance("top.u0").has_value());

    // Flattened Id spaces do not overlap.
    const auto& u0 = d.instance(t.children[0]);
    CHECK(u0.netBase != u1.netBase);
    CHECK((u0.registerBase + 1 == u1.registerBase || u1.registerBase + 1 == u0.registerBase));

    auto st = d.stats();
    CHECK(st.instances == 3);
    CHECK(st.uniqueBodies == 2);
    CHECK(st.registers == 2);
    CHECK(st.registerBits == 4);
    CHECK(st.nets == 2 + 2 + 2);
}

TEST_CASE("Dump renders declared bit indices and all object kinds", "[ir][dump]") {
    ModuleBody b;
    b.name = "m";
    b.params = "#(W=4)";
    Net down = makeNet("a", 8, NetKind::Wire, PortDir::In);
    down.msb = 8;
    down.lsb = 1; // a[8:1]
    const NetId a = b.addNet(down);
    Net up = makeNet("c", 4, NetKind::Variable);
    up.msb = 0;
    up.lsb = 3;   // c[0:3]
    up.attrs.push_back({"ASYNC_REG", "\"TRUE\""});
    const NetId c = b.addNet(up);
    const NetId clk = b.addNet(makeNet("clk", 1, NetKind::Wire, PortDir::In));

    Cell add;
    add.kind = CellKind::Add;
    add.width = 4;
    add.inputs = {SigSpec::net(a, 4, 4), SigSpec::constant(1, 4)};
    const SigSpec sum = b.addCell(add);

    b.connections.push_back({SigSpec::net(c, 2, 0), SigSpec::net(a, 2, 0), ConnKind::Assign, {}});
    Register r;
    r.q = b.netSig(c);
    r.d = sum;
    r.clock = {b.netSig(clk), Edge::Neg};
    r.asyncResets.push_back({b.netSig(clk), false, SigSpec::constant(0, 4)});
    b.registers.push_back(r);

    const auto text = dumpBody(b);
    INFO(text);
    CHECK(text.find("module m#(W=4)") != std::string::npos);
    CHECK(text.find("input wire [8:1] a") != std::string::npos);
    CHECK(text.find("var [0:3] c (* ASYNC_REG = \"TRUE\" *)") != std::string::npos);
    CHECK(text.find("cell $add$0 [4] = add(A=a[8:5], B=4'b0001)") != std::string::npos);
    CHECK(text.find("assign c[2:3] = a[2:1]") != std::string::npos);
    CHECK(text.find("reg c <= $add$0 @(negedge clk) arst(!clk -> 4'b0000)") != std::string::npos);
    CHECK(formatSig(b, [&] {
              SigSpec s = SigSpec::net(a, 1);
              s.append(SigSpec::constant(2, 2));
              return s;
          }()) == "{2'b10, a[1]}");
}
