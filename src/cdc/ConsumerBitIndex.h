#pragma once

// Internal to reset-chain recognition. Consumer order remains the graph's
// original order: it determines the selected continuation and bounded examples.
#include "cdc/SeqGraph.h"
#include "core/Progress.h"

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace opencdc::cdc::detail {

class ConsumerBitIndex {
public:
    ConsumerBitIndex(std::span<const Consumer> consumers, std::uint32_t width, const CancellationToken& cancel)
        : consumers_(consumers), cancel_(cancel) {
        if (consumers.size() < 64 || width < 2)
            return;
        std::uint64_t coverage = 0;
        for (std::size_t i = 0; i < consumers.size(); ++i) {
            if (i % 256 == 0)
                cancel_.checkpoint();
            coverage += static_cast<std::uint64_t>(consumers[i].hi) - consumers[i].lo + 1;
        }
        // Broad cones with many real readers benefit from the linear scan.
        if (coverage >= static_cast<std::uint64_t>(width) * consumers.size() / 4)
            return;
        entries_.reserve(consumers.size());
        for (std::size_t i = 0; i < consumers.size(); ++i)
            entries_.push_back({consumers[i].lo, consumers[i].hi, consumers[i].hi, i});
        std::ranges::sort(entries_, [](const Entry& a, const Entry& b) {
            return a.lo < b.lo || (a.lo == b.lo && a.ordinal < b.ordinal);
        });
        cancel_.checkpoint();
        build(0, entries_.size());
    }

    /// Visit exactly the matching source-bit hulls, in original consumer order.
    /// Returning false stops at the same consumer as a filtered linear scan.
    void forEach(std::uint32_t bit, const auto& visitor) const {
        cancel_.checkpoint();
        if (entries_.empty()) {
            scan(bit, visitor);
            return;
        }
        std::vector<std::size_t> matches;
        std::size_t walked = 0;
        if (!query(0, entries_.size(), bit, matches, walked)) {
            scan(bit, visitor);
            return;
        }
        std::ranges::sort(matches);
        for (const auto ordinal : matches)
            if (!visitor(consumers_[ordinal]))
                break;
    }

private:
    struct Entry {
        std::uint32_t lo, hi, subtreeHi;
        std::size_t ordinal;
    };
    std::uint32_t build(std::size_t begin, std::size_t end) {
        if (begin == end)
            return 0;
        const auto mid = begin + (end - begin) / 2;
        auto& entry = entries_[mid];
        entry.subtreeHi = std::max({entry.hi, build(begin, mid), build(mid + 1, end)});
        return entry.subtreeHi;
    }
    bool query(std::size_t begin, std::size_t end, std::uint32_t bit,
               std::vector<std::size_t>& matches, std::size_t& walked) const {
        if (++walked % 256 == 0)
            cancel_.checkpoint();
        if (begin == end)
            return true;
        const auto mid = begin + (end - begin) / 2;
        const auto& entry = entries_[mid];
        if (entry.subtreeHi < bit || entries_[begin].lo > bit)
            return true;
        if (!query(begin, mid, bit, matches, walked))
            return false;
        if (entry.lo <= bit && bit <= entry.hi) {
            matches.push_back(entry.ordinal);
            // A locally dense query also avoids sorting a large result set.
            if (matches.size() > consumers_.size() / 4)
                return false;
        }
        return query(mid + 1, end, bit, matches, walked);
    }
    void scan(std::uint32_t bit, const auto& visitor) const {
        for (std::size_t i = 0; i < consumers_.size(); ++i) {
            if (i % 256 == 0)
                cancel_.checkpoint();
            const auto& c = consumers_[i];
            if (c.lo <= bit && bit <= c.hi && !visitor(c))
                break;
        }
    }
    std::span<const Consumer> consumers_;
    const CancellationToken& cancel_;
    std::vector<Entry> entries_;
};

} // namespace opencdc::cdc::detail
