#pragma once

#include "engine/AnalysisSession.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <map>
#include <span>
#include <optional>
#include <string>
#include <vector>

#if defined(__APPLE__)
#    include "core/AtomicFile.h"
#endif

namespace opencdc::engine {

struct AcceptanceResult;

struct HtmlReportOptions {
    bool schematics = true;        ///< embed an SVG schematic in every path's details
    std::size_t maxSchematics = 400; ///< beyond this many paths, schematics are left out (size)
    /// Beyond this many paths, the path table, structure table and details
    /// list only the paths that need attention (any rule hit, waived or not,
    /// or a review status other than safe, including unverified protocols), at most this many; the CSV and JSON
    /// outputs always hold every path.
    std::size_t maxPaths = 5000;
};

/// Self-contained HTML report (one file: inline CSS, inline SVG, no
/// scripts needed): run summary, stages, clocks and their relations, rule
/// summary, synchronizer structures, all CDC paths with details (path,
/// synchronizer conditions, rule hits with fix suggestions, waivers,
/// schematic), waivers, diagnostics and constructs that were not analyzed.
/// If supplied, the strict acceptance result is included in the summary.
[[nodiscard]] std::string toHtmlReport(const AnalysisResult& result, const HtmlReportOptions& options = {},
                                       const AcceptanceResult* acceptance = nullptr);
/// Write the same HTML directly to a stream.
void writeHtmlReport(const AnalysisResult& result, std::ostream& out, const HtmlReportOptions& options = {},
                     const AcceptanceResult* acceptance = nullptr);

struct UnknownModuleCoverage {
    std::map<std::string, std::size_t> instancesByModule;
    std::size_t instances = 0;
    std::size_t connectedPorts = 0;
};

[[nodiscard]] UnknownModuleCoverage summarizeUnknownModules(std::span<const cdc::UncheckedModuleConnection> rows);

/// Distinguish the observed output's sample depth from chain length and project minimum.
[[nodiscard]] std::string outputSamplingSummary(const cdc::ObservedOutput& output, const cdc::CdcPath& path,
                                               std::uint32_t minimum);

/// Human-readable review context; independent of raw machine status and strict acceptance.
[[nodiscard]] std::vector<std::string> pathReviewReasons(const cdc::CdcResult& result, const cdc::CdcPath& path);
[[nodiscard]] std::string ruleCheckSummary(const cdc::CdcPath& path);

/// CSV (RFC 4180, UTF-8 with BOM for spreadsheet programs) of all CDC paths.
/// A path's timing exception in short: "set_false_path sys_top.sdc:34".
[[nodiscard]] std::string shortException(const cdc::CdcPath& path);
[[nodiscard]] std::string pathsCsv(const AnalysisResult& result);
/// CSV of all rule hits (one row per hit, waived ones included with their waiver).
[[nodiscard]] std::string violationsCsv(const AnalysisResult& result);
/// CSV of the project's waivers: state (active / expiring / unused /
/// expired), uses, selectors, reason, author, expiry, where defined.
[[nodiscard]] std::string waiversCsv(const AnalysisResult& result);
/// CSV of the output crossings (CDC-OUTPUT-CLOCK), waived ones included with their waiver.
[[nodiscard]] std::string outputsCsv(const AnalysisResult& result);

struct CsvReport {
    const char* name;
    void (*write)(const AnalysisResult&, std::ostream&);

    [[nodiscard]] std::string render(const AnalysisResult& result) const;
};

#if defined(__APPLE__)
/// Complete skipped dependencies and visible unknown-module boundaries.
[[nodiscard]] std::string skippedConnectionsCsv(const AnalysisResult& result);
[[nodiscard]] std::string unknownModuleBoundariesCsv(const AnalysisResult& result);
extern const std::array<CsvReport, 6> kCsvReports;
#else
extern const std::array<CsvReport, 4> kCsvReports;
#endif

#if defined(__APPLE__)
/// Write the CSV set after checking its paths against the analysis inputs.
[[nodiscard]] std::optional<std::string> writeCsvReports(const AnalysisResult& result,
                                                         const std::filesystem::path& directory);
/// Inspect and repair an interrupted CSV batch without an analysis.
[[nodiscard]] Result<ReportRecovery> recoverCsvReports(const std::filesystem::path& directory);
#endif

} // namespace opencdc::engine
