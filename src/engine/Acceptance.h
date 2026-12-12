#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace opencdc {
struct Diagnostic;
namespace cdc {
struct CdcPath;
struct OutputCrossing;
}
}

namespace opencdc::engine {

struct AnalysisResult;

struct AcceptanceFinding {
    enum class Section {
        None, IncompleteStages, UnsupportedRtl, UnresolvedRegisters, SkippedSources, SkippedDestinations,
        SkippedOutputs, LoopCuts
    };
    using DiagnosticMatcher = bool (*)(const Diagnostic&);
    using PathMatcher = bool (*)(const cdc::CdcPath&);
    using OutputMatcher = bool (*)(const cdc::OutputCrossing&);

    std::string_view code;
    std::string_view message;
    std::size_t count;
    DiagnosticMatcher matchesDiagnostic = nullptr;
    PathMatcher matchesPath = nullptr;
    OutputMatcher matchesOutput = nullptr;
    Section section = Section::None;
};

struct AcceptanceResult {
    static constexpr int policyVersion = 291;
    std::vector<AcceptanceFinding> blockers;

    [[nodiscard]] bool passed() const noexcept { return blockers.empty(); }
};

/// Evaluate the opt-in strict CDC check on an already analyzed design.
[[nodiscard]] AcceptanceResult evaluateAcceptance(const AnalysisResult& result);

} // namespace opencdc::engine
