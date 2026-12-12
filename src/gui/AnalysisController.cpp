#include "gui/AnalysisController.h"

#if defined(__APPLE__)
#    include "core/PathUtil.h"
#    include "engine/FileList.h"
#    include "gui/ProjectInputRead.h"
#endif

#include <QMetaObject>
#if defined(__APPLE__)
#include <QFileInfo>
#endif
#include <QtConcurrent/QtConcurrentRun>

namespace opencdc::gui {

namespace {

/// Forwards engine progress (worker thread) to the controller (GUI thread).
class QueuedProgressSink final : public ProgressSink {
public:
    explicit QueuedProgressSink(AnalysisController* target) : target_(target) {}

    void update(std::string_view stage, double fraction) override {
        // The controller outlives every worker (its destructor waits), and the
        // queued call is dropped by Qt if the context object is gone.
        auto* target = target_;
        const QString text = QString::fromUtf8(stage.data(), static_cast<qsizetype>(stage.size()));
        QMetaObject::invokeMethod(
            target, [target, text, fraction] { emit target->progress(text, fraction); },
            Qt::QueuedConnection);
    }

private:
    AnalysisController* target_;
};

} // namespace

#if defined(__APPLE__)
void AnalysisController::allowFreshProjectInputRead(const std::filesystem::path& file) {
    detail::allowFreshProjectInputRead(file);
}
#endif

AnalysisController::AnalysisController(QObject* parent) : QObject(parent) {
    qRegisterMetaType<ResultPtr>();
    connect(&watcher_, &QFutureWatcher<ResultPtr>::finished, this, [this] {
#if defined(__APPLE__)
        auto result = watcher_.future().takeResult();
        // Cancel stays enabled until the GUI receives the result. The worker may already be done.
        if (isCancellationRequested() && !result->wasCancelled()) {
            auto cancelled = std::make_shared<engine::AnalysisResult>();
            cancelled->stages.push_back({"Result publication", engine::StageStatus::Cancelled,
                                         "cancelled before the desktop published the result"});
            result = std::move(cancelled);
        }
        complete(std::move(result));
#else
        complete(watcher_.result());
#endif
    });
#if defined(__APPLE__)
    connect(&loadWatcher_, &QFutureWatcher<LoadResult>::finished, this, [this] {
        auto prepare = std::move(prepare_);
        auto loaded = loadWatcher_.future().takeResult();
        if (isCancellationRequested() || !loaded) {
            auto cancelled = std::make_shared<engine::AnalysisResult>();
            cancelled->stages.push_back({"Project loading", engine::StageStatus::Cancelled, "cancelled before analysis"});
            complete(std::move(cancelled));
            return;
        }
        auto config = prepare(std::move(*loaded));
        if (config)
            startWorker(std::move(*config));
        else
            complete({});
    });
#endif
}

AnalysisController::~AnalysisController() {
    // Never leave a worker running against a destroyed controller.
    if (cancel_)
        cancel_->cancel();
#if defined(__APPLE__)
    if (loadWatcher_.isRunning())
        loadWatcher_.waitForFinished();
#endif
    if (watcher_.isRunning())
        watcher_.waitForFinished();
}

bool AnalysisController::isRunning() const {
    return cancel_ != nullptr;
}

bool AnalysisController::isCancellationRequested() const {
    return cancel_ && cancel_->cancelled();
}

void AnalysisController::start(const engine::ProjectConfig& config) {
    if (isRunning())
        return;
    cancel_ = std::make_shared<CancellationToken>();
    startWorker(config);
}

#if defined(__APPLE__)
void AnalysisController::loadAndStart(std::filesystem::path entry, std::vector<std::filesystem::path> gowinNetlists,
                                      PrepareAnalysis prepare) {
    if (isRunning())
        return;
    cancel_ = std::make_shared<CancellationToken>();
    prepare_ = std::move(prepare);
    auto token = cancel_;
    loadWatcher_.setFuture(QtConcurrent::run(
        [this, entry = std::move(entry), netlists = std::move(gowinNetlists), token]() -> LoadResult {
            const engine::ProjectInputReader reader{[this, token](const std::filesystem::path& file) {
                bool announced = false;
                const auto postWaiting = [this, token](const QString& path) {
                    QMetaObject::invokeMethod(this, [this, token, path] {
                        if (cancel_ != token || token->cancelled() || !prepare_)
                            return;
                        emit projectReadWaiting(path);
                        if (!path.isEmpty())
                            emit progress(tr("Waiting for %1. Check access prompts, or choose the project folder.")
                                              .arg(QFileInfo(path).fileName()), 0);
                    }, Qt::QueuedConnection);
                };
                auto result = detail::readProjectInput(file, token, [&] {
                    announced = true;
                    postWaiting(QString::fromStdString(toUtf8(file)));
                });
                if (announced)
                    postWaiting({});
                return result;
            }, [token] { token->checkpoint(); }};
            try {
                token->checkpoint();
                return engine::loadProjectFile(entry, {}, netlists, nullptr, &reader);
            }
            catch (const OperationCancelled&) {
                return std::nullopt;
            }
        }));
}
#endif

void AnalysisController::startWorker(engine::ProjectConfig config) {
    auto token = cancel_;
    emit started();
    watcher_.setFuture(QtConcurrent::run([this, config = std::move(config), token]() -> ResultPtr {
        QueuedProgressSink sink(this);
        engine::AnalysisSession session;
        return session.run(config, sink, *token);
    }));
}

void AnalysisController::complete(ResultPtr result) {
    cancel_.reset();
    emit finished(std::move(result));
}

void AnalysisController::cancel() {
    if (!cancel_ || isCancellationRequested())
        return;
    cancel_->cancel();
    emit cancellationRequested();
}

} // namespace opencdc::gui
