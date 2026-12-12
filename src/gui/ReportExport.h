#pragma once

#include "core/AtomicFile.h"

#include <QString>

#include <functional>
#include <iosfwd>
#include <string_view>

namespace opencdc::engine {
struct AcceptanceResult;
struct AnalysisResult;
struct ReportProjectPaths;
}

namespace opencdc::gui {

enum class AnalysisReportFormat {
    Html, Csv, Sdc,
#if defined(__APPLE__)
    Json,
#endif
};

/// Checks and writes a report using one immutable analysis and its active project paths.
QString writeAnalysisReport(AnalysisReportFormat format, const QString& destination,
                            const engine::AnalysisResult& result, const engine::ReportProjectPaths& project,
                            const engine::AcceptanceResult& acceptance);

/// Write a report after checking its destination against the project inputs.
/// Returns an error message, or an empty string on success.
QString writeReportFile(const QString& file, std::string_view bytes,
                        FileWriteMode mode = FileWriteMode::StreamOutput);

#if defined(__APPLE__)
/// Streams a rendered report through the same atomic writer as other report formats.
QString writeReportStream(const QString& file, const std::function<void(std::ostream&)>& render, FileWriteMode mode);
#endif

} // namespace opencdc::gui
