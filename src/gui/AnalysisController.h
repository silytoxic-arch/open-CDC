#pragma once

#include "engine/AnalysisSession.h"
#include "engine/ProjectConfig.h"

#include <QFutureWatcher>
#include <QObject>
#include <QString>

#include <memory>
#if defined(__APPLE__)
#include <functional>
#include <optional>
#endif

namespace opencdc::gui {

/// Runs the analysis engine on a worker thread and reports back on the GUI
/// thread through Qt signals. The engine itself knows nothing about Qt.
class AnalysisController final : public QObject {
    Q_OBJECT

public:
    using ResultPtr = std::shared_ptr<const engine::AnalysisResult>;

    explicit AnalysisController(QObject* parent = nullptr);
    ~AnalysisController() override;

    [[nodiscard]] bool isRunning() const;
    [[nodiscard]] bool isCancellationRequested() const;

#if defined(__APPLE__)
    /// Loads a project on a worker. The callback applies the result on the GUI thread before analysis.
    using PrepareAnalysis = std::function<std::optional<engine::ProjectConfig>(Result<engine::ProjectConfig>)>;
    /// After an explicit folder choice, retry without waiting for an older OS call.
    /// The retired call remains counted against the four-read capacity.
    void allowFreshProjectInputRead(const std::filesystem::path& file);
    void loadAndStart(std::filesystem::path entry, std::vector<std::filesystem::path> gowinNetlists,
                      PrepareAnalysis prepare);
#endif

public slots:
    void start(const opencdc::engine::ProjectConfig& config);
    void cancel();

signals:
    void started();
    void cancellationRequested();
    void progress(const QString& stage, double fraction);
#if defined(__APPLE__)
    void projectReadWaiting(const QString& path); ///< empty once the read resumes
#endif
    void finished(opencdc::gui::AnalysisController::ResultPtr result);

private:
    void startWorker(engine::ProjectConfig config);
    void complete(ResultPtr result);
    QFutureWatcher<ResultPtr> watcher_;
    std::shared_ptr<CancellationToken> cancel_;
#if defined(__APPLE__)
    using LoadResult = std::optional<Result<engine::ProjectConfig>>;
    QFutureWatcher<LoadResult> loadWatcher_;
    PrepareAnalysis prepare_;
#endif
};

} // namespace opencdc::gui

Q_DECLARE_METATYPE(opencdc::gui::AnalysisController::ResultPtr)
