#include "core/PathUtil.h"
#include "engine/Report.h"
#include "engine/ReportPaths.h"
#include "engine/SdcSuggest.h"
#include "gui/ReportExport.h"

#include <QCoreApplication>

#if defined(__APPLE__)
#    include "engine/ResultJson.h"
#    include <ostream>
#else
#    include <QFile>
#    include <QSaveFile>
#endif

namespace opencdc::gui {

namespace {

QString reportWriteError(const QString& file, const QString& detail) {
    return QCoreApplication::translate("ReportExport", "Could not write %1 (%2)").arg(file, detail);
}

} // namespace

#if defined(__APPLE__)
QString writeReportStream(const QString& file, const std::function<void(std::ostream&)>& render, FileWriteMode mode) {
    const auto failure = writeFileAtomically(fromUtf8(file.toStdString()), render, mode);
    if (!failure)
        return {};
    auto detail = QString::fromUtf8(failure->action.data(), static_cast<qsizetype>(failure->action.size()));
    if (failure->detail)
        detail += QStringLiteral(": ") + QString::fromStdString(failure->detail.message());
    return reportWriteError(file, detail);
}
#endif

QString writeAnalysisReport(AnalysisReportFormat format, const QString& destination,
                            const engine::AnalysisResult& result, const engine::ReportProjectPaths& project,
                            const engine::AcceptanceResult& acceptance) {
    const auto path = fromUtf8(destination.toStdString());
    std::vector<std::filesystem::path> files;
    if (format == AnalysisReportFormat::Csv) {
        for (const auto& report : engine::kCsvReports)
            files.push_back(path / report.name);
    }
    else {
        files.push_back(path);
    }
    if (const auto error = engine::reportPathError(result, project, files))
        return QString::fromStdString(*error);
    switch (format) {
        case AnalysisReportFormat::Html:
#if defined(__APPLE__)
            return writeReportStream(destination, [&](std::ostream& out) {
                engine::writeHtmlReport(result, out, {}, &acceptance);
            }, FileWriteMode::ReplaceTarget);
#else
            return writeReportFile(destination, engine::toHtmlReport(result, {}, &acceptance),
                                   FileWriteMode::ReplaceTarget);
#endif
        case AnalysisReportFormat::Sdc:
            return writeReportFile(destination, engine::suggestConstraints(result).text);
#if defined(__APPLE__)
        case AnalysisReportFormat::Json:
            return writeReportStream(destination, [&](std::ostream& out) {
                engine::writeJson(result, out, 2, &acceptance);
                out << '\n';
            }, FileWriteMode::ReplaceTarget);
#endif
        case AnalysisReportFormat::Csv:
#if defined(__APPLE__)
            if (const auto error = engine::writeCsvReports(result, path))
                return QString::fromStdString(*error);
#else
            for (std::size_t i = 0; i < files.size(); ++i) {
                const auto text = engine::kCsvReports[i].render(result);
                if (const auto error = writeReportFile(QString::fromStdString(toUtf8(files[i])), text); !error.isEmpty())
                    return error;
            }
#endif
            return {};
    }
    return QCoreApplication::translate("ReportExport", "Unknown report format.");
}

QString writeReportFile(const QString& file, std::string_view bytes, FileWriteMode mode) {
#if defined(__APPLE__)
    return writeReportStream(file, [&](std::ostream& out) {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }, mode);
#else
    const auto size = static_cast<qint64>(bytes.size());
    if (mode == FileWriteMode::ReplaceTarget) {
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(bytes.data(), size) != size || !out.commit())
            return reportWriteError(file, out.errorString());
        return {};
    }
    QFile out(file);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(bytes.data(), size) != size ||
        !out.flush())
        return reportWriteError(file, out.errorString());
    return {};
#endif
}

} // namespace opencdc::gui
