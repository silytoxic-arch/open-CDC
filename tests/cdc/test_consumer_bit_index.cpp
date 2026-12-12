#include "cdc/ConsumerBitIndex.h"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <vector>

using namespace opencdc;
using namespace opencdc::cdc;
using opencdc::cdc::detail::ConsumerBitIndex;

TEST_CASE("Consumer bit lookup equals ordered linear filtering for sparse and dense intervals", "[cdc][scale]") {
    CancellationToken cancel;
    for (unsigned mode = 0; mode < 4; ++mode) {
        CAPTURE(mode);
        std::vector<Consumer> consumers;
        std::uint32_t random = 71237;
        for (std::size_t n = 0; n < 256; ++n) {
            random = random * 1664525U + 1013904223U;
            Consumer c;
            c.reg = n;
            c.lo = mode == 1 ? 0 : random % 2048;
            c.hi = mode == 1 ? 2047 : mode == 2 ? c.lo : std::min(2047U, c.lo + random % 5);
            if (mode == 0 && n % 47 == 0) {c.lo = 0;c.hi = 2047;}
            if (mode == 2 && n < 160) {c.lo = 13;c.hi = 13;} // locally dense fallback
            consumers.push_back(c);
        }
        if (mode == 3)
            consumers.resize(17); // the small-list path
        ConsumerBitIndex index(consumers, 2048, cancel);
        for (std::uint32_t bit = 0; bit <= 2048; ++bit) {
            std::vector<std::size_t> expected;
            for (const auto& c : consumers)
                if (c.lo <= bit && bit <= c.hi)
                    expected.push_back(c.reg);
            std::vector<std::size_t> actual;
            index.forEach(bit, [&](const Consumer& c) {actual.push_back(c.reg);return true;});
            REQUIRE(actual == expected);
            actual.clear();
            index.forEach(bit, [&](const Consumer& c) {actual.push_back(c.reg);return actual.size() < 3;});
            expected.resize(std::min<std::size_t>(expected.size(), 3));
            REQUIRE(actual == expected);
        }
    }
}

TEST_CASE("Consumer bit lookup observes cancellation", "[cdc][scale]") {
    CancellationToken cancel;
    std::vector<Consumer> consumers(256);
    for (std::size_t i = 0; i < consumers.size(); ++i)
        consumers[i].lo = consumers[i].hi = static_cast<std::uint32_t>(i);
    ConsumerBitIndex index(consumers, 2048, cancel);
    cancel.cancel();
    CHECK_THROWS_AS(index.forEach(2000, [](const Consumer&) {return true;}), OperationCancelled);
}
