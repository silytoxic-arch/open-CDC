#pragma once

#include "engine/Acceptance.h"
#include "engine/ClockPairs.h"
#include "engine/ProjectConfig.h"
#include "gui/AnalysisController.h"

#include <QByteArray>
#include <QMainWindow>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QAction;
class QCloseEvent;
class QComboBox;
class QDockWidget;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QLabel;
class QLineEdit;
class QProgressBar;
class QSettings;
class QTableView;
class QTextBrowser;
class QTimer;
class QToolButton;
class QTreeView;
class QTreeWidget;
class QTreeWidgetItem;
class QModelIndex;

namespace opencdc::gui {

enum class AnalysisReportFormat;
class CdcPathView;
class ClockView;
class HierarchyModel;
class MessageModel;
class OutputPortView;
class SkippedConnectionView;
class WaiverView;
class SchematicView;
class ViolationView;
class SourceViewer;
class WaiverDialog;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    /// Restores local project history and the saved window layout.
    void restorePreferences(QSettings& settings);

    /// Loads a project synchronously without analyzing it. Shows errors in Messages.
    bool openProject(const QString& path, const QStringList& gowinNetlists = {});
    /// Opens a project and analyzes it. On macOS, returns whether the request was queued.
    bool openProjectAndAnalyze(const QString& path, const QStringList& gowinNetlists = {});
#if defined(__APPLE__)
    [[nodiscard]] static bool supportsProjectDocument(const QString& path);
    void queueProjectDocument(const QString& path);
#endif
    /// Activates the configuration and clears results. Saves first when a
    /// destination is given, leaving the current project open on save failure.
    bool setProject(engine::ProjectConfig config, const QString& destination = {});
    /// Writes the current project to `path` and makes it the project file.
    bool saveProjectAs(const QString& path);
    [[nodiscard]] const std::optional<engine::ProjectConfig>& project() const { return project_; }
    void runAnalysis();

    // Accessors used by the headless self-test (--smoke-test).
    [[nodiscard]] QTreeWidget* projectTree() const { return projectTree_; }
    [[nodiscard]] QTreeView* hierarchyTree() const { return hierarchyTree_; }
    [[nodiscard]] QTableView* messageTable() const { return messageTable_; }
    [[nodiscard]] SourceViewer* sourceViewer() const { return sourceViewer_; }
    [[nodiscard]] ClockView* clockView() const { return clockView_; }
    [[nodiscard]] CdcPathView* pathView() const { return pathView_; }
    [[nodiscard]] ViolationView* violationView() const { return violationView_; }
    [[nodiscard]] OutputPortView* outputView() const { return outputView_; }
    [[nodiscard]] SkippedConnectionView* skippedConnectionView() const { return skippedConnectionView_; }
    [[nodiscard]] WaiverView* waiverView() const { return waiverView_; }
    [[nodiscard]] SchematicView* schematicView() const { return schematicView_; }
    [[nodiscard]] AnalysisController* controller() const { return controller_; }
    [[nodiscard]] const AnalysisController::ResultPtr& lastResult() const { return lastResult_; }

    /// Jumps the source viewer to the location stored on an item (if any).
    bool jumpToItemLocation(const QTreeWidgetItem* item);
    bool jumpToItemLocation(const QModelIndex& index);
    /// Filters the CDC path table to paths whose registers are inside the
    /// hierarchy-tree instance `item`.
    bool showInstancePaths(const QModelIndex& index);
    /// Writes the HTML report / the CSV tables of the last result. Empty on success.
    QString exportHtmlReport(const QString& file) const;
    QString exportCsv(const QString& dir) const;
#if defined(__APPLE__)
    /// Recover an interrupted export and show its outcome. Empty on success.
    QString recoverCsvExport(const QString& dir);
#endif
    /// Writes the suggested constraints (engine::suggestConstraints) of the last result.
    QString exportSuggestedSdc(const QString& file) const;
    /// Export from the current analysis. On macOS, an empty string means the job was queued.
    QString startReportExport(AnalysisReportFormat format, const QString& destination);

    /// The dialog that collects a waiver for hit `hit` of path `pathId` /
    /// for output crossing `index` of the last result (null if there is none).
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForHit(std::size_t pathId, std::size_t hit);
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForOutput(std::size_t index);
    /// Waiver dialog for hit `hit`'s rule on every crossing that the timing
    /// exception of path `pathId` covers (null when none covers it).
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForException(std::size_t pathId, std::size_t hit);
    /// Adds a waiver to `file`, saves a new project reference when needed,
    /// and analyzes again. Returns an error
    /// message, empty on success. The project must have been saved to a file.
    QString addWaiver(const cdc::WaiverRecord& waiver, const QString& file);
    /// The dialog that edits waiver `id` of the last result (null if unknown).
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForEdit(const QString& id);
    /// Edits or removes the selected definition if it still matches its
    /// revision, then analyzes again. Returns an error message, empty on success.
    QString updateWaiver(const QString& id, const cdc::WaiverRecord& waiver);
    QString removeWaiver(const cdc::WaiverRecord& selected);

protected:
    void closeEvent(QCloseEvent* event) override;
#if defined(__APPLE__)
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
#endif

private slots:
    void onRunAnalysis();
    void onOpenProject();
    void onOpenGowinNetlistProject();
    void onNewProject();
    void onEditProject();
    void onSaveProjectAs();
    void onAnalysisStarted();
#if defined(__APPLE__)
    void onAnalysisCancelling();
    void onOpenProjectFromFolder();
    void onProjectReadWaiting(const QString& path);
    void onRecoverProjectFolder();
#endif
    void onAnalysisProgress(const QString& stage, double fraction);
    void onAnalysisFinished(opencdc::gui::AnalysisController::ResultPtr result);
    void onAbout();

private:
    std::unique_ptr<WaiverDialog> waiverDialog(cdc::WaiverRecord proposal, const QString& what);
    [[nodiscard]] bool canEditWaivers() const;
    void execWaiverDialog(std::unique_ptr<WaiverDialog> dialog);
    [[nodiscard]] const cdc::WaiverRecord* findWaiver(const QString& id) const;
    [[nodiscard]] std::vector<std::string> waiverIds() const;
    void createActions();
    void createSourceSearch();
    void rebuildRecentProjects();
    void rememberProject(const QString& path, const QStringList& gowinNetlists = {});
    void createDocks();
    QDockWidget* addDock(const QString& title, const QString& objectName, QWidget* widget,
                         Qt::DockWidgetArea area);
    void showProjectInfo();
    void updateProjectExplorerResults(const engine::AnalysisResult& result);
    void showPathDock();
    [[nodiscard]] bool isBusy() const;
    QString reportExportError(AnalysisReportFormat format, const QString& destination) const;
    QString exportReportNow(AnalysisReportFormat format, const QString& destination) const;
#if defined(__APPLE__)
    void beginBackgroundExport(const QString& destination, std::function<QString()> work);
#endif
    bool persistProject(engine::ProjectConfig& config, const QString& path);
    void activateProject(engine::ProjectConfig config);
    void showProjectError(const Diagnostic& diagnostic, const QString& status);
    void revealMessage(const QModelIndex& index);
    void clearAnalysisResult();
    void populateResult(const engine::AnalysisResult& result, bool keepReviewVisible, bool selectInitialViolation);
    void filterMessages(engine::AcceptanceFinding::DiagnosticMatcher matches);
    void updateActions();
    bool applyOpenedProject(const QString& path, const QStringList& gowinNetlists, Result<engine::ProjectConfig> loaded);
#if defined(__APPLE__)
    void scheduleProjectDocument();
    void scheduleProjectFolderRecovery();
    void showProjectLoading(const QString& status, const QString& notice);
    std::optional<engine::ProjectConfig> prepareProjectAnalysis(const std::filesystem::path& file,
                                                               Result<engine::ProjectConfig> loaded);
    void setPreviousResultNotice(const QString& reason = {});
    void showPagedReport(const QString& anchor = {});
    void onReportExportFinished();
    void showAnalysisErrors();
    void applyMessageSearch();
    void resetMessageSearch();
    void setMessageReviewActive(bool active);
#endif

    std::optional<engine::ProjectConfig> project_;
    AnalysisController* controller_;
    QPointer<QSettings> settings_;
    QByteArray defaultPanelLayout_;
    bool closeAfterWork_ = false;
    AnalysisController::ResultPtr lastResult_;
    engine::AcceptanceResult lastAcceptance_;
#if defined(__APPLE__)
    struct VendorProjectSource {
        std::filesystem::path entry;
        std::vector<std::filesystem::path> gowinNetlists;
    };
    std::optional<VendorProjectSource> vendorSource_;
    struct ProjectLoadRequest {
        QString path;
        QStringList netlists;
        bool reload = false;
        std::uint64_t generation = 0;
    };
    std::optional<ProjectLoadRequest> loadingProjectRequest_;
    struct ProjectFolderRecoveryRequest {
        ProjectLoadRequest project;
        QString directory;
        QString input;
    };
    std::optional<ProjectFolderRecoveryRequest> folderRecoveryRequest_;
    QString waitingProjectInput_;
    bool folderRecoveryScheduled_ = false;
    std::uint64_t projectLoadGeneration_ = 0;
    QToolButton* recoverProjectFolderButton_ = nullptr;

    std::vector<engine::ClockPairSummary> reportClockPairs_;
    std::vector<std::pair<std::string, std::size_t>> reportRuleHits_;
    std::uint64_t reviewPathRevision_ = 0;
    std::size_t reportUnsupportedPage_ = 0;
    std::size_t reportLoopCutPage_ = 0;
    std::size_t reportClockPairPage_ = 0;
    std::size_t reportStructurePage_ = 0;
    QString reportBeforeUnsupported_;
    QString reportBeforeClockPairs_;
    QString reportStructureHeading_;
    QString reportAfterStructures_;
    QFutureWatcher<QString> reportExportWatcher_;
    QString reportExportDestination_;
    QString pendingProjectDocument_;
    QTimer* projectDocumentTimer_ = nullptr;
    QAction* recoverCsvAction_ = nullptr;
#endif

    SourceViewer* sourceViewer_;
    QTreeWidget* projectTree_;
    QTreeView* hierarchyTree_;
    HierarchyModel* hierarchyModel_;
    QTableView* messageTable_;
    MessageModel* messageModel_;
    QTextBrowser* reportView_;
#if defined(__APPLE__)
    QLabel* previousResultNotice_ = nullptr;
    std::function<void()> skippedClockReturn_;
    QLineEdit* messageSearch_ = nullptr;
    QComboBox* messageSeverity_ = nullptr;
    QLabel* messageReviewLabel_ = nullptr;
    std::optional<std::pair<int, int>> messageReviewSelection_;
#endif
    QToolButton* messageFilterClear_ = nullptr;
    ClockView* clockView_ = nullptr;
    CdcPathView* pathView_ = nullptr;
    ViolationView* violationView_ = nullptr;
    OutputPortView* outputView_ = nullptr;
    SkippedConnectionView* skippedConnectionView_ = nullptr;
    WaiverView* waiverView_ = nullptr;
    SchematicView* schematicView_ = nullptr;
    QDockWidget* schematicDock_ = nullptr;
    QDockWidget* messagesDock_ = nullptr;
    QDockWidget* pathDock_ = nullptr;
    QDockWidget* violationDock_ = nullptr;
    QLabel* statusLabel_;
    QToolButton* strictStatus_;
    QProgressBar* progressBar_;
    QMenu* recentProjectsMenu_ = nullptr;
    QMenu* viewMenu_ = nullptr;

    QAction* openAction_ = nullptr;
#if defined(__APPLE__)
    QAction* openProjectFolderAction_ = nullptr;
#endif
    QAction* openGowinNetlistAction_ = nullptr;
    QAction* newProjectAction_ = nullptr;
    QAction* editProjectAction_ = nullptr;
    QAction* saveProjectAsAction_ = nullptr;
    QAction* runAction_ = nullptr;
    QAction* cancelAction_ = nullptr;
    QAction* exportHtmlAction_ = nullptr;
#if defined(__APPLE__)
    QAction* exportJsonAction_ = nullptr;
#endif
    QAction* exportCsvAction_ = nullptr;
    QAction* exportSdcAction_ = nullptr;
};

} // namespace opencdc::gui
