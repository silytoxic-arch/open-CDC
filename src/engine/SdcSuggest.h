#pragma once

#include "engine/AnalysisSession.h"

#include <cstddef>
#include <string>

namespace opencdc::engine {

/// Suggestions based on the clock model of an analysis result:
/// clocks the design uses without a constraint, generated clocks for fabric
/// dividers, and clock groups for the clock families whose relation is
/// unknown. Every guess is marked "TODO" (a period nobody knows) or "VERIFY"
/// (an assumption about the design), so the text is a starting point for a
/// review, never a substitute for one.
struct SdcSuggestion {
    std::string text;                ///< SDC/XDC subset that OpenCDC and Vivado read
    std::size_t clocks = 0;          ///< create_clock / create_generated_clock lines
    std::size_t groups = 0;          ///< set_clock_groups lines
    std::size_t todos = 0;           ///< periods that must be filled in
    std::size_t withheldClockNames = 0; ///< clock declarations that would change an existing clock selection
    std::size_t withheldClockPeriods = 0; ///< clock declarations that would fill a period used by a retained timing expression
    std::size_t withheldClockTargets = 0; ///< clock declarations without uniquely resolved targets
    std::size_t coveredPairs = 0;   ///< unknown clock pairs addressed by the proposed groups
    std::size_t unknownPairCount = 0; ///< all clock pairs with an unresolved direction
};

/// Empty text when the result has no clock analysis.
[[nodiscard]] SdcSuggestion suggestConstraints(const AnalysisResult& result);

} // namespace opencdc::engine
