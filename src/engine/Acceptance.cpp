#include "engine/Acceptance.h"

#include "engine/AnalysisSession.h"

#include <algorithm>

namespace opencdc::engine {

AcceptanceResult evaluateAcceptance(const AnalysisResult& result) {
    AcceptanceResult check;
    auto add = [&](std::string_view code, std::size_t count, std::string_view message) {
        if (count != 0)
            check.blockers.push_back({code, message, count});
    };

    add("analysis-errors", result.count(Severity::Error) + result.count(Severity::Fatal), "Analysis errors");
    add("analysis-warnings", result.count(Severity::Warning), "Analysis warnings");
    const auto incomplete = std::ranges::count_if(result.stages, [](const StageReport& stage) {
        return stage.status != StageStatus::Completed;
    });
    add("incomplete-stages", static_cast<std::size_t>(incomplete), "Analysis stages that did not complete");
    add("cdc-unavailable", result.cdc ? 0u : 1u, "CDC results unavailable");
    add("no-clocks", result.clocks && result.clocks->clocks.empty() ? 1u : 0u, "No clock domains were found");
    add("clock-policy-assumes-relation", result.project.options.unknownClockRelation != UnknownClockPolicy::Report ? 1u : 0u,
        "The project must report unknown clock relations");
    if (result.design)
        add("unsupported-rtl", result.design->unsupported.size(), "Unsupported RTL items");
    if (result.clocks) {
        const auto unresolved = std::ranges::count_if(result.clocks->registers, [](const auto& reg) {
            return reg.status == clock::ClockStatus::Unresolved;
        });
        add("unresolved-registers", static_cast<std::size_t>(unresolved), "Registers with unresolved clocks");
    }
    // Some omissions are informational rather than warnings.
    auto diagnosticCount = [&](std::string_view code) {
        return static_cast<std::size_t>(std::ranges::count(result.diagnostics, code, &Diagnostic::code));
    };
    add("ignored-primitive-ports", diagnosticCount("FE-PRIMITIVE-PORT"), "Primitive port connections that were omitted");
    add("ignored-primitive-parameters", diagnosticCount("FE-PRIMITIVE-PARAM"), "Primitive parameters that were omitted");
    add("unmatched-constraints", diagnosticCount("CON-UNMATCHED"), "Constraint diagnostics for unmatched targets");
    // A timing exception with -quiet may reduce an ignored option to an informational diagnostic.
    add("ignored-constraint-options", diagnosticCount("CON-UNKNOWN-OPTION") + diagnosticCount("CON-UNSUPPORTED-OPTION"),
        "Unknown or unsupported constraint options");

    if (result.cdc) {
        const auto& stats = result.cdc->stats;
        add("excluded-sources", stats.excludedNoDomainSources, "Sources skipped because they have no clock domain");
        add("excluded-destinations", stats.excludedUnclockedDestinations, "Connections skipped at unclocked destinations");
        add("unknown-clock-crossings", stats.unknownRelation, "Crossings with unknown clock relations");
        add("combinational-loops", stats.combLoops, "Combinational loops cut during analysis");
        const auto unverifiedProtocols = std::ranges::count_if(result.cdc->paths, [](const cdc::CdcPath& path) {
            return path.syncStatus == cdc::SyncStatus::ProtocolUnverified || !path.unverified.empty();
        });
        add("unverified-protocol-paths", static_cast<std::size_t>(unverifiedProtocols),
            "Paths with unverified protocol conditions");
        add("paths-need-review", result.pathsWithStatus(cdc::AnalysisStatus::NeedsReview), "Paths needing review");
        add("paths-at-risk", result.pathsWithStatus(cdc::AnalysisStatus::PotentialRisk), "Paths at potential risk");
        add("violating-paths", result.pathsWithStatus(cdc::AnalysisStatus::Violation), "Paths with unwaived violations");
        add("output-crossings", stats.outputCrossings, "Unwaived output clock crossings");
    }
    return check;
}

} // namespace opencdc::engine
