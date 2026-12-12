#include "engine/Acceptance.h"

#include "engine/AnalysisSession.h"
#include "engine/FileList.h"

#include <algorithm>

namespace opencdc::engine {

AcceptanceResult evaluateAcceptance(const AnalysisResult& result) {
    AcceptanceResult check;
    auto add = [&](std::string_view code, std::size_t count, std::string_view message,
                   AcceptanceFinding::DiagnosticMatcher diagnostic = nullptr,
                   AcceptanceFinding::PathMatcher path = nullptr, AcceptanceFinding::OutputMatcher output = nullptr) {
        if (count != 0)
            check.blockers.push_back({code, message, count, diagnostic, path, output});
    };
    auto addDiagnostics = [&](std::string_view code, std::string_view message, AcceptanceFinding::DiagnosticMatcher match) {
        add(code, static_cast<std::size_t>(std::ranges::count_if(result.diagnostics, match)), message, match);
    };
    using Section = AcceptanceFinding::Section;
    auto addSection = [&](std::string_view code, std::size_t count, std::string_view message, Section section) {
        if (count != 0)
            check.blockers.push_back({code, message, count, nullptr, nullptr, nullptr, section});
    };

    addDiagnostics("analysis-errors", "Analysis errors", [](const Diagnostic& d) { return d.isError(); });
    addDiagnostics("analysis-warnings", "Analysis warnings", [](const Diagnostic& d) {
        return d.severity == Severity::Warning;
    });
    const auto incomplete = std::ranges::count_if(result.stages, [](const StageReport& stage) {
        return stage.status != StageStatus::Completed;
    });
    addSection("incomplete-stages", static_cast<std::size_t>(incomplete), "Analysis stages that did not complete",
               Section::IncompleteStages);
    addSection("cdc-unavailable", result.cdc ? 0u : 1u, "CDC results unavailable",
               incomplete > 0 ? Section::IncompleteStages : Section::None);
    add("no-clocks", result.clocks && result.clocks->clocks.empty() ? 1u : 0u, "No clock domains were found");
    add("clock-policy-assumes-relation", result.project.options.unknownClockRelation != UnknownClockPolicy::Report ? 1u : 0u,
        "The project must report unknown clock relations");
    if (result.design)
        addSection("unsupported-rtl", result.design->unsupported.size(), "Unsupported RTL items", Section::UnsupportedRtl);
    if (result.clocks) {
        const auto unresolved = std::ranges::count_if(result.clocks->registers, [](const auto& reg) {
            return reg.status == clock::ClockStatus::Unresolved;
        });
        addSection("unresolved-registers", static_cast<std::size_t>(unresolved), "Registers with unresolved clocks",
                   result.design ? Section::UnresolvedRegisters : Section::None);
    }
    // Some omissions are informational rather than warnings.
    addDiagnostics("ignored-file-list-options", "File list options that require review",
                   [](const Diagnostic& d) { return d.code == kIgnoredFileListOptionCode; });
    addDiagnostics("unconfirmed-top-selection",
                   "Automatic top selection omitted other root modules. Set the intended top explicitly or analyze all roots.",
                   [](const Diagnostic& d) { return d.code == "FE-AUTO-TOP"; });
    addDiagnostics("ignored-primitive-ports", "Primitive port connections that were omitted",
                   [](const Diagnostic& d) { return d.code == "FE-PRIMITIVE-PORT"; });
    addDiagnostics("ignored-primitive-parameters", "Primitive parameters that were omitted",
                   [](const Diagnostic& d) { return d.code == "FE-PRIMITIVE-PARAM"; });
    addDiagnostics("unmodeled-primitive-behavior", "Primitive interfaces with unverified internal behavior",
                   [](const Diagnostic& d) { return d.code == "FE-PRIMITIVE-INTERFACE"; });
    addDiagnostics("unmatched-constraints", "Constraint diagnostics for unmatched targets",
                   [](const Diagnostic& d) { return d.code == "CON-UNMATCHED"; });
    // A timing exception with -quiet may reduce an ignored option to an informational diagnostic.
    addDiagnostics("ignored-constraint-options", "Unknown or unsupported constraint options", [](const Diagnostic& d) {
        return d.code == "CON-UNKNOWN-OPTION" || d.code == "CON-UNSUPPORTED-OPTION";
    });
    addDiagnostics("unmodeled-clock-constraints", "Skipped mode and clock propagation constraints require review",
                   [](const Diagnostic& d) { return d.code == constraints::kUnmodeledClockConstraintCode; });
    addDiagnostics("unresolved-tcl-constraints", "Tcl constraints require review before their effects can be verified",
                   constraints::isUnresolvedTclConstraint);
    addDiagnostics("unreferenced-port-delays", "I/O delays with no clock reference on non-excepted ports",
                   [](const Diagnostic& d) { return d.code == "CON-PORT-DELAY-NO-REFERENCE"; });
    addDiagnostics("undriven-dependencies", "Undriven nets reached during CDC analysis",
                   [](const Diagnostic& d) { return d.code == "CDC-UNDRIVEN"; });
    addDiagnostics("out-of-range-indexed-reads", "Indexed reads with a possible invalid address",
                   [](const Diagnostic& d) {
                       return d.code == "CDC-INDEX-OUT-OF-RANGE" || d.code == "CLK-INDEX-OUT-OF-RANGE" ||
                              d.code == "CDC-INDEX-NONBINARY" || d.code == "CLK-INDEX-NONBINARY";
                   });

    if (result.cdc) {
        const auto& stats = result.cdc->stats;
        auto addPaths = [&](std::string_view code, std::string_view message, AcceptanceFinding::PathMatcher match) {
            add(code, static_cast<std::size_t>(std::ranges::count_if(result.cdc->paths, match)), message, nullptr, match);
        };
        addSection("excluded-sources", stats.excludedNoDomainSources, "Sources skipped because they have no clock domain",
                   Section::SkippedSources);
        addSection("excluded-destinations", stats.excludedUnclockedDestinations,
                   "Connections skipped at unclocked destinations", Section::SkippedDestinations);
        addSection("unverified-output-connections", result.cdc->skippedToTimedOutputs.size(),
                   "Timed output connections with no source clock domain", Section::SkippedOutputs);
        add("unknown-clock-crossings", stats.unknownRelation, "Crossings with unknown clock relations", nullptr,
            [](const cdc::CdcPath& path) { return path.relation == clock::ClockRelation::Unknown; });
        addSection("combinational-loops", stats.combLoops, "Combinational loops cut during analysis",
                   result.view && !result.cdc->combinationalLoopCuts.empty() ? Section::LoopCuts : Section::None);
        // A lowered structural minimum is not device timing or reliability evidence.
        // Check actual structure and exposed readers; a longer chain can still expose its first stage.
        if (result.project.options.minSyncStages == 1)
            addPaths("single-stage-synchronization",
                     cdc::kSingleStageReviewReason,
                     [](const cdc::CdcPath& path) {
                         return path.isSingleStageSynchronization() || path.singleStageReviewRequired;
                     });
        addPaths("unverified-protocol-paths", "Paths with unverified protocol conditions", [](const cdc::CdcPath& path) {
            return path.hasUnverifiedProtocol();
        });
        addPaths("paths-need-review", "Paths needing review",
                 [](const cdc::CdcPath& path) { return path.status == cdc::AnalysisStatus::NeedsReview; });
        addPaths("paths-at-risk", "Paths at potential risk",
                 [](const cdc::CdcPath& path) { return path.status == cdc::AnalysisStatus::PotentialRisk; });
        addPaths("violating-paths", "Paths with unwaived violations",
                 [](const cdc::CdcPath& path) { return path.status == cdc::AnalysisStatus::Violation; });
        add("output-crossings", stats.outputCrossings, "Unwaived output clock crossings", nullptr, nullptr,
            [](const cdc::OutputCrossing& output) { return output.waiver.empty(); });
    }
    return check;
}

} // namespace opencdc::engine
