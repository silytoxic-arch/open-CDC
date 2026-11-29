#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace opencdc::engine {

struct AnalysisResult;

struct AcceptanceFinding {
    std::string_view code;
    std::string_view message;
    std::size_t count;
};

struct AcceptanceResult {
    static constexpr int policyVersion = 1;
    std::vector<AcceptanceFinding> blockers;

    [[nodiscard]] bool passed() const noexcept { return blockers.empty(); }
};

/// Evaluate the opt-in strict CDC check on an already analyzed design.
[[nodiscard]] AcceptanceResult evaluateAcceptance(const AnalysisResult& result);

} // namespace opencdc::engine
