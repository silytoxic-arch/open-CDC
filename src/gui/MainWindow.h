#pragma once

#include "engine/ProjectConfig.h"
#include "gui/AnalysisController.h"

#include <QMainWindow>
#include <QString>

#include <memory>
#include <optional>

class QAction;
class QDockWidget;
class QLabel;
class QProgressBar;
class QTableWidget;
class QTextBrowser;
class QTreeWidget;
class QTreeWidgetItem;

namespace opencdc::gui {

class CdcPathView;
class ClockView;
class OutputPortView;
class WaiverView;
class SchematicView;
class ViolationView;
class SourceViewer;
class WaiverDialog;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

    /// Loads a project file; shows errors in the message view. Returns success.
    bool openProject(const QString& path);
    /// Replaces the current project by an edited configuration (clears results).
    void setProject(engine::ProjectConfig config);
    /// Writes the current project to `path` and makes it the project file.
    bool saveProjectAs(const QString& path);
    [[nodiscard]] const std::optional<engine::ProjectConfig>& project() const { return project_; }
    void runAnalysis();

    // Accessors used by the headless self-test (--smoke-test).
    [[nodiscard]] QTreeWidget* projectTree() const { return projectTree_; }
    [[nodiscard]] QTreeWidget* hierarchyTree() const { return hierarchyTree_; }
    [[nodiscard]] QTableWidget* messageTable() const { return messageTable_; }
    [[nodiscard]] SourceViewer* sourceViewer() const { return sourceViewer_; }
    [[nodiscard]] ClockView* clockView() const { return clockView_; }
    [[nodiscard]] CdcPathView* pathView() const { return pathView_; }
    [[nodiscard]] ViolationView* violationView() const { return violationView_; }
    [[nodiscard]] OutputPortView* outputView() const { return outputView_; }
    [[nodiscard]] WaiverView* waiverView() const { return waiverView_; }
    [[nodiscard]] SchematicView* schematicView() const { return schematicView_; }
    [[nodiscard]] AnalysisController* controller() const { return controller_; }
    [[nodiscard]] const AnalysisController::ResultPtr& lastResult() const { return lastResult_; }

    /// Jumps the source viewer to the location stored on an item (if any).
    bool jumpToItemLocation(const QTreeWidgetItem* item);
    /// Filters the CDC path table to paths whose registers are inside the
    /// hierarchy-tree instance `item`.
    bool showInstancePaths(const QTreeWidgetItem* item);
    /// Writes the HTML report / the CSV tables of the last result.
    bool exportHtmlReport(const QString& file) const;
    bool exportCsv(const QString& dir) const;
    /// Writes an uncapped register inventory on a worker. The result is an error message or empty.
    [[nodiscard]] QFuture<QString> exportRegisterInventory(const QString& file,
                                                           std::shared_ptr<CancellationToken> cancel) const;
    /// Writes the suggested constraints (engine::suggestConstraints) of the last result.
    bool exportSuggestedSdc(const QString& file) const;

    /// The dialog that collects a waiver for hit `hit` of path `pathId` /
    /// for output crossing `index` of the last result (null if there is none).
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForHit(std::size_t pathId, std::size_t hit);
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForOutput(std::size_t index);
    /// Waiver dialog for hit `hit`'s rule on every crossing that the timing
    /// exception of path `pathId` covers (null when none covers it).
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForException(std::size_t pathId, std::size_t hit);
    /// Adds a waiver to `file` (engine::addProjectWaiver), saves the project
    /// when the file is new to it, and analyzes again. Returns an error
    /// message, empty on success. The project must have been saved to a file.
    QString addWaiver(const cdc::WaiverRecord& waiver, const QString& file);
    /// The dialog that edits waiver `id` of the last result (null if unknown).
    [[nodiscard]] std::unique_ptr<WaiverDialog> waiverDialogForEdit(const QString& id);
    /// Rewrites waiver `id` in its file as `waiver` / removes it, then
    /// analyzes again. Return an error message, empty on success.
    QString updateWaiver(const QString& id, const cdc::WaiverRecord& waiver);
    QString removeWaiver(const QString& id);

private slots:
    void onOpenProject();
    void onNewProject();
    void onEditProject();
    void onSaveProjectAs();
    void onAnalysisStarted();
    void onAnalysisProgress(const QString& stage, double fraction);
    void onAnalysisFinished(opencdc::gui::AnalysisController::ResultPtr result);
    void onAbout();
    void onExportRegisterInventory();

private:
    std::unique_ptr<WaiverDialog> waiverDialog(cdc::WaiverRecord proposal, const QString& what);
    void execWaiverDialog(std::unique_ptr<WaiverDialog> dialog);
    [[nodiscard]] const cdc::WaiverRecord* findWaiver(const QString& id) const;
    [[nodiscard]] std::vector<std::string> waiverIds() const;
    void createActions();
    void createDocks();
    QDockWidget* addDock(const QString& title, const QString& objectName, QWidget* widget,
                         Qt::DockWidgetArea area);
    void showProjectInfo();
    void populateResult(const engine::AnalysisResult& result);
    void appendMessage(const Diagnostic& diag);
    void updateActions();

    std::optional<engine::ProjectConfig> project_;
    AnalysisController* controller_;
    AnalysisController::ResultPtr lastResult_;

    SourceViewer* sourceViewer_;
    QTreeWidget* projectTree_;
    QTreeWidget* hierarchyTree_;
    QTableWidget* messageTable_;
    QTextBrowser* reportView_;
    ClockView* clockView_ = nullptr;
    CdcPathView* pathView_ = nullptr;
    ViolationView* violationView_ = nullptr;
    OutputPortView* outputView_ = nullptr;
    WaiverView* waiverView_ = nullptr;
    SchematicView* schematicView_ = nullptr;
    QDockWidget* schematicDock_ = nullptr;
    QDockWidget* pathDock_ = nullptr;
    QDockWidget* violationDock_ = nullptr;
    QLabel* statusLabel_;
    QProgressBar* progressBar_;
    QMenu* viewMenu_ = nullptr;

    QAction* openAction_ = nullptr;
    QAction* editProjectAction_ = nullptr;
    QAction* saveProjectAsAction_ = nullptr;
    QAction* runAction_ = nullptr;
    QAction* cancelAction_ = nullptr;
    QAction* exportHtmlAction_ = nullptr;
    QAction* exportCsvAction_ = nullptr;
    QAction* exportRegisterInventoryAction_ = nullptr;
    bool registerInventoryRunning_ = false;
    QAction* exportSdcAction_ = nullptr;
};

} // namespace opencdc::gui
