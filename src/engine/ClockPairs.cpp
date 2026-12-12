#include "engine/ClockPairs.h"

#include <algorithm>
#include <map>
#include <string_view>
#include <tuple>
#include <utility>

namespace opencdc::engine {

std::map<ClockDomainPair, std::size_t> countClockDomainPaths(const cdc::CdcResult& cdc) {
    std::map<ClockDomainPair, std::size_t> counts;
    for (const auto& path : cdc.paths) {
        const ClockDomainPair pair{path.srcClock.clock, path.dstClock.clock};
        if (pair.matches(path))
            ++counts[pair];
    }
    return counts;
}

std::vector<ClockPairSummary> summarizeClockPairs(const AnalysisResult& result) {
    return result.cdc ? summarizeClockPairs(*result.cdc) : std::vector<ClockPairSummary>{};
}

static std::vector<ClockPairSummary> summarizePairs(const cdc::CdcResult& cdc, bool forReview) {
    std::vector<ClockPairSummary> out;
    using Key = std::tuple<std::string_view, std::string_view, clock::ClockRelation>;
    std::map<Key, std::size_t> index;
    for (const auto& p : cdc.paths) {
        const Key key{p.srcClockName, p.dstClockName, p.relation};
        auto [it, added] = index.try_emplace(key, out.size());
        if (added) {
            ClockPairSummary s;
            s.srcClock = p.srcClockName;
            s.dstClock = p.dstClockName;
            s.relation = std::string(clock::toString(p.relation));
            out.push_back(std::move(s));
        }
        auto& s = out[it->second];
        ++s.paths;
        if (p.syncStatus == cdc::SyncStatus::NecessaryConditionsVerified ||
            p.syncStatus == cdc::SyncStatus::ProtocolUnverified)
            ++s.synchronized;
        switch (forReview ? p.reviewStatus() : p.status) {
            case cdc::AnalysisStatus::Violation: ++s.violations; break;
            case cdc::AnalysisStatus::PotentialRisk: ++s.potentialRisk; break;
            case cdc::AnalysisStatus::NeedsReview: ++s.needsReview; break;
            case cdc::AnalysisStatus::Safe: break;
        }
    }
    std::ranges::sort(out, [](const ClockPairSummary& a, const ClockPairSummary& b) {
        if (a.paths != b.paths)
            return a.paths > b.paths;
        return std::tie(a.srcClock, a.dstClock, a.relation) < std::tie(b.srcClock, b.dstClock, b.relation);
    });
    return out;
}

std::vector<ClockPairSummary> summarizeClockPairs(const cdc::CdcResult& cdc) {
    return summarizePairs(cdc, false);
}

std::vector<ClockPairSummary> summarizeClockPairsForReview(const cdc::CdcResult& cdc) {
    return summarizePairs(cdc, true);
}

std::vector<ClockPairSummary> summarizeClockPairsForReview(const AnalysisResult& result) {
    return result.cdc ? summarizeClockPairsForReview(*result.cdc) : std::vector<ClockPairSummary>{};
}

} // namespace opencdc::engine
