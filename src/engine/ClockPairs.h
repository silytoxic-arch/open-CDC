#pragma once

#include "engine/AnalysisSession.h"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace opencdc::engine {

/// A matrix cell identifies directed clock domains. Edges and path-specific
/// relations remain properties of the crossings within that cell.
struct ClockDomainPair {
    clock::ClockId launch;
    clock::ClockId capture;
    auto operator<=>(const ClockDomainPair&) const = default;

    [[nodiscard]] bool matches(const cdc::CdcPath& path) const noexcept {
        return launch.valid() && capture.valid() && !path.srcUnclocked &&
               path.srcClock.clock == launch && path.dstClock.clock == capture;
    }
};

[[nodiscard]] std::map<ClockDomainPair, std::size_t> countClockDomainPaths(const cdc::CdcResult& cdc);

/// Crossings between one source clock and one destination clock: how many
/// there are and what became of them. Shows at a glance where the paths
/// that need attention come from (for example all review paths from one
/// unconstrained clock).
struct ClockPairSummary {
    std::string srcClock;
    std::string dstClock;
    std::string relation;           ///< asynchronous / unknown / ...
    std::size_t paths = 0;
    std::size_t synchronized = 0;   ///< necessary conditions verified or protocol unverified
    std::size_t violations = 0;     ///< status violation
    std::size_t potentialRisk = 0;
    std::size_t needsReview = 0;

    [[nodiscard]] bool matches(const cdc::CdcPath& path) const noexcept {
        return srcClock == path.srcClockName && dstClock == path.dstClockName &&
               relation == clock::toString(path.relation);
    }
};

/// One entry per (source clock, destination clock, path relation), most paths first.
/// Empty when CDC analysis did not run.
[[nodiscard]] std::vector<ClockPairSummary> summarizeClockPairs(const cdc::CdcResult& cdc);
[[nodiscard]] std::vector<ClockPairSummary> summarizeClockPairs(const AnalysisResult& result);
/// Counts for readable review surfaces; leaves the rule-status summaries unchanged.
[[nodiscard]] std::vector<ClockPairSummary> summarizeClockPairsForReview(const cdc::CdcResult& cdc);
[[nodiscard]] std::vector<ClockPairSummary> summarizeClockPairsForReview(const AnalysisResult& result);

} // namespace opencdc::engine
