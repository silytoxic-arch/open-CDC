#include "gui/MainWindow.h"
#include "gui/ColumnSizing.h"
#include "gui/ProjectEditor.h"
#include "gui/ReportExport.h"

#include "core/PathUtil.h"
#include "core/Version.h"
#include "engine/Acceptance.h"
#include "engine/ClockPairs.h"
#include "engine/FileList.h"
#include "engine/Report.h"
#include "engine/ReportPaths.h"
#include "rules/RuleEngine.h"
#include "gui/CdcViews.h"
#include "gui/ClockView.h"
#include "gui/HierarchyModel.h"
#include "gui/MessageModel.h"
#include "gui/SchematicView.h"
#include "gui/SourceViewer.h"
#include "gui/WaiverDialog.h"
#include "rules/Waiver.h"
#include "engine/WaiverFile.h"

#include <QAction>

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QStyle>
#include <QTableView>
#include <QTextBrowser>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVariant>
#include <QVBoxLayout>

#if defined(__APPLE__)
#include <QComboBox>
#include <QSignalBlocker>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#endif

#include <algorithm>
#include <map>
#include <set>
#include <span>
#include <utility>

namespace opencdc::gui {

namespace {

constexpr int kFileRole = Qt::UserRole;
constexpr int kLineRole = Qt::UserRole + 1;
enum ProjectAnalysisItem { ProjectModules = QTreeWidgetItem::UserType, ProjectIncludes, ProjectSearchedLibraries };
constexpr int kWindowLayoutVersion = 1;
const auto kWindowGeometry = QStringLiteral("mainWindow/geometry");
const auto kWindowState = QStringLiteral("mainWindow/state");
const auto kRecentProjects = QStringLiteral("projects/recent");
constexpr qsizetype kRecentProjectLimit = 10;
#if defined(__APPLE__)
constexpr std::size_t kReportPageRows = 100;
#endif

QString qs(const std::string& s) {
    return QString::fromStdString(s); // all OpenCDC strings are UTF-8
}

QString qs(const std::filesystem::path& p) {
    return QString::fromStdString(toUtf8(p));
}

QString chooseProjectSavePath(QWidget* parent, const QString& title, const engine::ProjectConfig& config) {
#if defined(__APPLE__)
    const QFileInfo suggested(config.projectFile.empty() ? qs(config.name) + QStringLiteral(".ocdc")
                                                         : qs(config.projectFile));
    const auto directory = config.projectFile.empty() ? QString{} : suggested.absolutePath();
    QFileDialog dialog(parent, title, directory, MainWindow::tr("OpenCDC projects (*.ocdc *.ocdc.json)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix(QStringLiteral("ocdc"));
    dialog.selectFile(suggested.fileName());
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString{};
#else
    const auto suggested = config.projectFile.empty() ? qs(config.name) + QStringLiteral(".ocdc.json")
                                                      : qs(config.projectFile);
    return QFileDialog::getSaveFileName(parent, title, suggested, MainWindow::tr("OpenCDC projects (*.ocdc.json *.ocdc)"));
#endif
}

QString clockPairTable(std::span<const engine::ClockPairSummary> pairs, [[maybe_unused]] std::size_t first = 0) {
    QString html = QStringLiteral("<table border='1' cellspacing='0' cellpadding='3'><tr><th>") +
                   MainWindow::tr("Source clock") + "</th><th>" + MainWindow::tr("Destination clock") +
                   "</th><th>" + MainWindow::tr("Relation") + "</th><th>" + MainWindow::tr("Paths") +
                   "</th><th>" + MainWindow::tr("Synchronized") + "</th><th>" + MainWindow::tr("Violations") +
                   "</th><th>" + MainWindow::tr("Potential risk") + "</th><th>" + MainWindow::tr("Needs review") +
                   "</th></tr>";
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        const auto& pair = pairs[i];
        auto pathCount = QString::number(pair.paths);
#if defined(__APPLE__)
        pathCount = QStringLiteral("<a href=\"opencdc-clock-pair:%1\">%2</a>").arg(first + i).arg(pathCount);
#endif
        html += "<tr><td>" + qs(pair.srcClock).toHtmlEscaped() + "</td><td>" + qs(pair.dstClock).toHtmlEscaped() +
                "</td><td>" + qs(pair.relation) + "</td><td>" + pathCount + "</td><td>" +
                QString::number(pair.synchronized) + "</td><td>" + QString::number(pair.violations) + "</td><td>" +
                QString::number(pair.potentialRisk) + "</td><td>" + QString::number(pair.needsReview) + "</td></tr>";
    }
    return html + "</table>";
}

QString unsupportedHeading(std::size_t count) {
    return QStringLiteral("<p><a name=\"unsupported\"></a><b>") +
           MainWindow::tr("Not analyzed / approximated (%1)").arg(count) + "</b></p>";
}

QString unsupportedTable(std::span<const ir::UnsupportedItem> items, std::size_t first = 0) {
    QString html = QStringLiteral("<table border='1' cellspacing='0' cellpadding='3'><tr><th>") +
                   MainWindow::tr("Code") + "</th><th>" + MainWindow::tr("Module") + "</th><th>" +
                   MainWindow::tr("What") + "</th><th>" + MainWindow::tr("Location") + "</th></tr>";
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        html += "<tr><td>" + qs(item.code).toHtmlEscaped() + "</td><td>" + qs(item.module).toHtmlEscaped() +
                "</td><td>" + qs(item.what).toHtmlEscaped() + "</td><td>";
        if (!item.loc.file.empty())
            html += "<a href=\"opencdc-unsupported:" + QString::number(first + i) + "\">" +
                    qs(toString(item.loc)).toHtmlEscaped() + "</a>";
        html += "</td></tr>";
    }
    return html + "</table>";
}

QString loopCutTable(const engine::AnalysisResult& result, std::size_t first, std::size_t count) {
    QString html = QStringLiteral("<table border='1' cellspacing='0' cellpadding='3'><tr><th>") +
                   MainWindow::tr("Dependency") + "</th><th>" + MainWindow::tr("Dependent output") + "</th></tr>";
    const auto siteCell = [&](const cdc::LoopCutEndpoint& site, const QString& role, std::size_t index) {
        QString cell = qs(cdc::loopEndpointName(*result.view, site)).toHtmlEscaped();
        if (!site.outputBit)
            cell += " " + MainWindow::tr("(whole cell)");
        const auto& location = cdc::loopEndpointLocation(*result.view, site);
        if (!location.file.empty())
            cell += "<br><a href=\"opencdc-loop-" + role + ":" + QString::number(index) + "\">" +
                    qs(toString(location)).toHtmlEscaped() + "</a>";
        return "<td>" + cell + "</td>";
    };
    const auto& cuts = result.cdc->combinationalLoopCuts;
    for (std::size_t i = first; i < first + count; ++i)
        html += "<tr>" + siteCell(cuts[i].dependency, QStringLiteral("dependency"), i) +
                siteCell(cuts[i].dependent, QStringLiteral("dependent"), i) + "</tr>";
    return html + "</table>";
}

QString structureCountsTable(std::span<const cdc::SyncStructure> structures) {
    std::map<std::string, std::size_t> byType;
    for (const auto& structure : structures)
        ++byType[std::string(cdc::toString(structure.type))];
    QString html = "<table border='1' cellspacing='0' cellpadding='3'><tr><th>" + MainWindow::tr("Type") +
                   "</th><th>" + MainWindow::tr("Count") + "</th></tr>";
    for (const auto& [type, count] : byType)
        html += "<tr><td>" + qs(type) + "</td><td>" + QString::number(count) + "</td></tr>";
    return html + "</table>";
}

QString structureTable(std::span<const cdc::SyncStructure> structures, [[maybe_unused]] std::size_t first = 0) {
    QString html = QStringLiteral("<table border='1' cellspacing='0' cellpadding='3'><tr><th>#</th><th>") +
                   MainWindow::tr("Type") + "</th><th>" + MainWindow::tr("Name") + "</th><th>" +
                   MainWindow::tr("Clocks") + "</th><th>" + MainWindow::tr("Status") + "</th><th>" +
                   MainWindow::tr("Paths") + "</th></tr>";
    for (std::size_t i = 0; i < structures.size(); ++i) {
        const auto& structure = structures[i];
        QString paths;
#if defined(__APPLE__)
        paths = QString::number(structure.paths.size());
        if (!structure.paths.empty())
            paths = QStringLiteral("<a href=\"opencdc-structure:%1\">%2</a>").arg(first + i).arg(paths);
#else
        QStringList ids;
        for (const auto id : structure.paths)
            ids << QStringLiteral("#%1").arg(id);
        paths = ids.join(QLatin1Char(' '));
#endif
        html += "<tr><td>S" + QString::number(structure.id) + "</td><td>" + qs(cdc::toString(structure.type)) +
                "</td><td>" + qs(structure.name).toHtmlEscaped() + "</td><td>" +
                qs(structure.srcClock).toHtmlEscaped() + " &rarr; " +
                qs(structure.dstClock).toHtmlEscaped() + "</td><td>" +
                qs(cdc::toString(structure.status)) + "</td><td>" + paths + "</td></tr>";
    }
    return html + "</table>";
}

#if defined(__APPLE__)
std::size_t unsupportedCount(const engine::AnalysisResult& result) {
    return result.design ? result.design->unsupported.size() : 0;
}

std::size_t loopCutCount(const engine::AnalysisResult& result) {
    return result.view && result.cdc ? result.cdc->combinationalLoopCuts.size() : 0;
}

std::size_t structureCount(const engine::AnalysisResult& result) {
    return result.cdc ? result.cdc->structures.size() : 0;
}

QString reportPageLinks(const QString& scheme, const QString& range, std::size_t page, std::size_t lastPage) {
    QStringList links;
    const auto pageLink = [&](std::size_t target, const QString& label) {
        return QStringLiteral("<a href=\"%1:%2\">%3</a>").arg(scheme).arg(target).arg(label.toHtmlEscaped());
    };
    if (page > 1)
        links << pageLink(0, MainWindow::tr("First"));
    if (page > 0)
        links << pageLink(page - 1, MainWindow::tr("Previous"));
    if (page < lastPage)
        links << pageLink(page + 1, MainWindow::tr("Next"));
    if (page + 1 < lastPage)
        links << pageLink(lastPage, MainWindow::tr("Last"));
    return "<p>" + range + " &middot; " + links.join(QStringLiteral(" | ")) + "</p>";
}
#endif

std::vector<std::filesystem::path> filesystemPaths(const QStringList& files) {
    std::vector<std::filesystem::path> paths;
    paths.reserve(static_cast<std::size_t>(files.size()));
    for (const auto& file : files)
        paths.push_back(fromUtf8(file.toStdString()));
    return paths;
}

#if defined(__APPLE__)
QString droppedProjectPath(const QDropEvent& event) {
    if (!event.possibleActions().testFlag(Qt::CopyAction))
        return {};
    const auto urls = event.mimeData()->urls();
    if (urls.size() != 1 || !urls.first().isLocalFile())
        return {};
    const QFileInfo file(urls.first().toLocalFile());
    return MainWindow::supportsProjectDocument(file.filePath()) && file.isFile() ? file.filePath() : QString();
}

bool sameAnalysisOptions(const engine::AnalysisOptions& previous, const engine::AnalysisOptions& current) {
    return previous.unknownClockRelation == current.unknownClockRelation &&
           previous.minSyncStages == current.minSyncStages &&
           previous.reconvergenceDepth == current.reconvergenceDepth &&
           previous.blackBoxUnknownModules == current.blackBoxUnknownModules &&
           previous.deepestRootTop == current.deepestRootTop && previous.gowinPrimitives == current.gowinPrimitives &&
           previous.waiverExpiryWarningDays == current.waiverExpiryWarningDays;
}

// Configuration input paths are retained separately for output protection.
bool sameLoadedProject(const engine::ProjectConfig& previous, const engine::ProjectConfig& current) {
    return previous.importedFrom == current.importedFrom && previous.name == current.name &&
           previous.top == current.top && previous.language == current.language &&
           previous.automaticLanguage == current.automaticLanguage &&
           previous.verilogFilesSystemVerilog == current.verilogFilesSystemVerilog &&
           previous.sources == current.sources && previous.sourceLibraries == current.sourceLibraries &&
           previous.verilogLibraryFiles == current.verilogLibraryFiles &&
           previous.verilogLibrarySearch == current.verilogLibrarySearch &&
           previous.includeDirs == current.includeDirs && previous.parameters == current.parameters &&
           previous.constraints == current.constraints && previous.constraintScopes == current.constraintScopes &&
           previous.constraintDialect == current.constraintDialect && previous.waivers == current.waivers &&
           previous.vivadoClockReports == current.vivadoClockReports &&
           previous.vivadoIpClockConfigs == current.vivadoIpClockConfigs &&
           previous.tclSourceDirs == current.tclSourceDirs && previous.ipRepositories == current.ipRepositories &&
           sameAnalysisOptions(previous.options, current.options) &&
           std::ranges::equal(previous.defines, current.defines, [](const auto& a, const auto& b) {
               return a.name == b.name && a.value == b.value;
           }) &&
           std::ranges::equal(previous.importNotes, current.importNotes, [](const auto& a, const auto& b) {
               return a.code == b.code && a.severity == b.severity && a.message == b.message &&
                      a.location == b.location && a.notes == b.notes;
           });
}
#endif

void setLocation(QTreeWidgetItem* item, const SourceLocation& loc) {
    if (!loc.file.empty()) {
        item->setData(0, kFileRole, qs(loc.file));
        item->setData(0, kLineRole, static_cast<int>(loc.line));
        item->setToolTip(0, qs(toString(loc)));
    }
}

void updateProjectAnalysisGroup(QTreeWidgetItem* root, ProjectAnalysisItem type, const QString& title,
                                const QList<QTreeWidgetItem*>& rows, bool visible) {
    QTreeWidgetItem* group = nullptr;
    for (int row = 0; row < root->childCount(); ++row) {
        auto* item = root->child(row);
        if (item->type() == type) {
            group = item;
            break;
        }
    }
    if (!visible) {
        delete group;
        return;
    }
    const bool expanded = group ? group->isExpanded() : type != ProjectIncludes;
    if (!group)
        group = new QTreeWidgetItem(root, {title}, type);
    auto* tree = root->treeWidget();
    const auto* selected = tree->currentItem();
    QTreeWidgetItem* replacement = nullptr;
    if (selected && selected->parent() == group) {
        const auto match = std::ranges::find_if(rows, [selected](const QTreeWidgetItem* row) {
            return row->text(0) == selected->text(0) && row->text(1) == selected->text(1) &&
                   row->data(0, kFileRole) == selected->data(0, kFileRole) &&
                   row->data(0, kLineRole) == selected->data(0, kLineRole);
        });
        if (match != rows.end())
            replacement = *match;
    }
    qDeleteAll(group->takeChildren());
    group->setText(1, QString::number(rows.size()));
    group->addChildren(rows);
    group->setExpanded(expanded);
    if (replacement)
        tree->setCurrentItem(replacement);
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent),
      controller_(new AnalysisController(this)),
      sourceViewer_(new SourceViewer(this)),
      projectTree_(new QTreeWidget(this)),
      hierarchyTree_(new QTreeView(this)),
      hierarchyModel_(new HierarchyModel(hierarchyTree_)),
      messageTable_(new QTableView(this)),
      messageModel_(new MessageModel(messageTable_)),
      reportView_(new QTextBrowser(this)),
      statusLabel_(new QLabel(this)),
      strictStatus_(new QToolButton(this)),
      progressBar_(new QProgressBar(this)) {
    setWindowTitle(tr("OpenCDC Analyzer"));
    resize(1400, 900);
#if defined(__APPLE__)
    setAcceptDrops(true);
    projectDocumentTimer_ = new QTimer(this);
    projectDocumentTimer_->setSingleShot(true);
    connect(projectDocumentTimer_, &QTimer::timeout, this, [this] {
        if (pendingProjectDocument_.isEmpty() || closeAfterWork_ || isBusy())
            return;
        if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) {
            projectDocumentTimer_->start(100);
            return;
        }
        openProjectAndAnalyze(std::exchange(pendingProjectDocument_, QString{}));
    });
    // Route Finder drops over the read-only editor to the project window.
    sourceViewer_->setAcceptDrops(false);
    sourceViewer_->viewport()->setAcceptDrops(false);
    sourceViewer_->setPlaceholderText(tr("Drop a project file here, or double-click a module, instance or message to show its source."));
#endif
    createActions();
    createDocks();

    statusBar()->addWidget(statusLabel_, 1);
    statusLabel_->setObjectName(QStringLiteral("analysisStatus"));
    statusLabel_->setTextFormat(Qt::PlainText);
#if defined(__APPLE__)
    recoverProjectFolderButton_ = new QToolButton(this);
    recoverProjectFolderButton_->setObjectName(QStringLiteral("recoverProjectFolder"));
    recoverProjectFolderButton_->setText(tr("Choose Project Folder..."));
    recoverProjectFolderButton_->setAutoRaise(true);
    recoverProjectFolderButton_->setToolTip(tr("Cancel this pending read, choose its engineering folder, and retry the same project."));
    recoverProjectFolderButton_->hide();
    statusBar()->addPermanentWidget(recoverProjectFolderButton_);
    connect(recoverProjectFolderButton_, &QToolButton::clicked, this, &MainWindow::onRecoverProjectFolder);
#endif

    strictStatus_->setObjectName(QStringLiteral("strictCdcStatus"));
    strictStatus_->setAutoRaise(true);
    strictStatus_->setToolTip(tr("Show Strict CDC details in the Report view"));
    statusBar()->addPermanentWidget(strictStatus_);
    progressBar_->setRange(0, 100);
    progressBar_->setMaximumWidth(220);
    progressBar_->setVisible(false);
    statusBar()->addPermanentWidget(progressBar_);
    statusLabel_->setText(tr("No project loaded"));

    connect(controller_, &AnalysisController::started, this, &MainWindow::onAnalysisStarted);
#if defined(__APPLE__)
    connect(controller_, &AnalysisController::cancellationRequested, this, &MainWindow::onAnalysisCancelling);
    connect(controller_, &AnalysisController::projectReadWaiting, this, &MainWindow::onProjectReadWaiting);
    connect(&reportExportWatcher_, &QFutureWatcher<QString>::finished, this, &MainWindow::onReportExportFinished);
#endif
    connect(controller_, &AnalysisController::progress, this, &MainWindow::onAnalysisProgress);
    connect(controller_, &AnalysisController::finished, this, &MainWindow::onAnalysisFinished);
    connect(sourceViewer_, &SourceViewer::fileChanged, this, [this](const QString& file) {
        if (!file.isEmpty())
            setWindowTitle(tr("OpenCDC Analyzer - %1").arg(QFileInfo(file).fileName()));
        else if (project_)
            setWindowTitle(tr("OpenCDC Analyzer - %1").arg(qs(project_->name)));
        else
            setWindowTitle(tr("OpenCDC Analyzer"));
    });
    updateActions();
}

MainWindow::~MainWindow() {
#if defined(__APPLE__)
    if (reportExportWatcher_.isRunning())
        reportExportWatcher_.waitForFinished();
#endif
}

void MainWindow::restorePreferences(QSettings& settings) {
    settings_ = &settings;
    rebuildRecentProjects();
    if (defaultPanelLayout_.isEmpty()) {
        defaultPanelLayout_ = saveState(kWindowLayoutVersion);
        viewMenu_->addSeparator();
        auto* reset = viewMenu_->addAction(tr("Restore Default Panel Layout"), this, [this] {
            restoreState(defaultPanelLayout_, kWindowLayoutVersion);
        });
        reset->setObjectName(QStringLiteral("restoreDefaultPanelLayout"));
    }
    const auto savedState = settings.value(kWindowState).toByteArray();
    if (!savedState.isEmpty() && !restoreState(savedState, kWindowLayoutVersion))
        restoreState(defaultPanelLayout_, kWindowLayoutVersion);
    const auto savedGeometry = settings.value(kWindowGeometry).toByteArray();
    if (!savedGeometry.isEmpty()) {
        const auto defaultGeometry = geometry();
        const auto defaultWindowState = windowState();
        if (!restoreGeometry(savedGeometry)) {
            setGeometry(defaultGeometry);
            setWindowState(defaultWindowState);
        }
    }
}

void MainWindow::createActions() {
    auto* fileMenu = menuBar()->addMenu(tr("&File"));
    openAction_ = fileMenu->addAction(style()->standardIcon(QStyle::SP_DialogOpenButton),
                                      tr("&Open Project..."), this, &MainWindow::onOpenProject);
    openAction_->setShortcut(QKeySequence::Open);
#if defined(__APPLE__)
    openProjectFolderAction_ = fileMenu->addAction(tr("Open Project from Folder..."), this,
                                                   &MainWindow::onOpenProjectFromFolder);
    openProjectFolderAction_->setObjectName(QStringLiteral("openProjectFromFolder"));
    openProjectFolderAction_->setToolTip(tr("Choose the project folder in the system picker, then select the project file. "
                                            "Use this when opening a project alone does not give access to its dependencies."));
#endif
    openGowinNetlistAction_ = fileMenu->addAction(tr("Open Gowin Project with Netlists..."), this,
                                                 &MainWindow::onOpenGowinNetlistProject);
#if defined(__APPLE__)
    recentProjectsMenu_ = fileMenu->addMenu(tr("Open Recent"));
    recentProjectsMenu_->setObjectName(QStringLiteral("recentProjects"));
#endif
    newProjectAction_ = fileMenu->addAction(style()->standardIcon(QStyle::SP_FileIcon), tr("&New Project..."), this,
                                           &MainWindow::onNewProject);
    newProjectAction_->setShortcut(QKeySequence::New);
    newProjectAction_->setObjectName(QStringLiteral("newProject"));
    editProjectAction_ = fileMenu->addAction(tr("&Edit Project..."), this, &MainWindow::onEditProject);
    editProjectAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    saveProjectAsAction_ = fileMenu->addAction(tr("Save Project &As..."), this, &MainWindow::onSaveProjectAs);
    saveProjectAsAction_->setShortcut(QKeySequence::SaveAs);
    saveProjectAsAction_->setObjectName(QStringLiteral("saveProjectAs"));
    fileMenu->addSeparator();
    exportHtmlAction_ = fileMenu->addAction(tr("Export &HTML Report..."), this, [this] {
        const QString file = QFileDialog::getSaveFileName(this, tr("Export HTML report"),
                                                          QStringLiteral("cdc-report.html"), tr("HTML files (*.html)"));
        if (file.isEmpty())
            return;
        if (const auto error = startReportExport(AnalysisReportFormat::Html, file); !error.isEmpty())
            QMessageBox::warning(this, tr("Export"), error);
    });
#if defined(__APPLE__)
    exportJsonAction_ = fileMenu->addAction(tr("Export &JSON Report..."), this, [this] {
        const QString file = QFileDialog::getSaveFileName(this, tr("Export JSON report"),
                                                          QStringLiteral("cdc-report.json"), tr("JSON files (*.json)"));
        if (file.isEmpty())
            return;
        if (const auto error = startReportExport(AnalysisReportFormat::Json, file); !error.isEmpty())
            QMessageBox::warning(this, tr("Export"), error);
    });
    exportJsonAction_->setObjectName(QStringLiteral("exportJsonReport"));
#endif
    exportCsvAction_ = fileMenu->addAction(tr("Export &CSV..."), this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Directory for paths.csv, violations.csv, waivers.csv and outputs.csv"));
        if (dir.isEmpty())
            return;
        if (const auto error = startReportExport(AnalysisReportFormat::Csv, dir); !error.isEmpty())
            QMessageBox::warning(this, tr("Export"), error);
    });
#if defined(__APPLE__)
    recoverCsvAction_ = fileMenu->addAction(tr("Recover CSV Export..."), this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Directory of the interrupted CSV export"));
        if (dir.isEmpty())
            return;
        if (const auto error = recoverCsvExport(dir); !error.isEmpty())
            QMessageBox::warning(this, tr("Recover CSV Export"), error);
    });
    recoverCsvAction_->setObjectName(QStringLiteral("recoverCsvExport"));
#endif
    exportSdcAction_ = fileMenu->addAction(tr("Export Suggested &Constraints..."), this, [this] {
        const QString file = QFileDialog::getSaveFileName(this, tr("Export suggested constraints"),
                                                          QStringLiteral("suggested.sdc"),
                                                          tr("Constraints (*.sdc *.xdc)"));
        if (file.isEmpty())
            return;
        if (const auto error = startReportExport(AnalysisReportFormat::Sdc, file); !error.isEmpty())
            QMessageBox::warning(this, tr("Export"), error);
    });
    fileMenu->addSeparator();
    auto* quitAction = fileMenu->addAction(tr("E&xit"), this, &QWidget::close);
    quitAction->setObjectName(QStringLiteral("quitApplication"));
    quitAction->setShortcut(QKeySequence::Quit);

#if defined(__APPLE__)
    createSourceSearch();
    auto* go = menuBar()->addMenu(tr("&Go"));
    auto* previous = go->addAction(tr("Previous Source Location"), sourceViewer_, &SourceViewer::goBack);
    auto* next = go->addAction(tr("Next Source Location"), sourceViewer_, &SourceViewer::goForward);
    previous->setObjectName(QStringLiteral("previousSourceLocation"));
    next->setObjectName(QStringLiteral("nextSourceLocation"));
    previous->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_BracketLeft));
    next->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_BracketRight));
    previous->setEnabled(false);
    next->setEnabled(false);
    connect(sourceViewer_, &SourceViewer::historyChanged, this, [this, previous, next] {
        previous->setEnabled(sourceViewer_->canGoBack());
        next->setEnabled(sourceViewer_->canGoForward());
    });
    connect(sourceViewer_, &SourceViewer::sourceUnavailable, this, [this](const QString& file) {
        statusBar()->showMessage(tr("Cannot open %1").arg(file), 5000);
    });
    connect(sourceViewer_, &SourceViewer::sourceAnchorChanged, this, [this](const QString& file) {
        statusBar()->showMessage(tr("Source changed since this location was saved. Showing %1.").arg(file), 5000);
    });
#else
    setCentralWidget(sourceViewer_);
#endif

    auto* analysisMenu = menuBar()->addMenu(tr("&Analysis"));
    runAction_ = analysisMenu->addAction(style()->standardIcon(QStyle::SP_MediaPlay), tr("&Run"),
                                         this, &MainWindow::onRunAnalysis);
    runAction_->setObjectName(QStringLiteral("runAnalysis"));
    runAction_->setShortcut(Qt::Key_F5);
    cancelAction_ = analysisMenu->addAction(style()->standardIcon(QStyle::SP_MediaStop), tr("&Cancel"),
                                            controller_, &AnalysisController::cancel);
    cancelAction_->setObjectName(QStringLiteral("cancelAnalysis"));

    viewMenu_ = menuBar()->addMenu(tr("&View"));

    auto* helpMenu = menuBar()->addMenu(tr("&Help"));
    helpMenu->addAction(tr("&About OpenCDC"), this, &MainWindow::onAbout);

    auto* toolbar = addToolBar(tr("Main"));
    toolbar->setObjectName("mainToolbar");
    toolbar->addAction(openAction_);
    toolbar->addAction(editProjectAction_);
    toolbar->addAction(runAction_);
    toolbar->addAction(cancelAction_);
}

void MainWindow::createSourceSearch() {
    auto* pane = new QWidget(this);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* bar = new QWidget(pane);
    bar->setObjectName(QStringLiteral("sourceSearch"));
    auto* controls = new QHBoxLayout(bar);
    controls->setContentsMargins(4, 4, 4, 4);
    auto* query = new QLineEdit(bar);
    query->setObjectName(QStringLiteral("sourceSearchQuery"));
    query->setPlaceholderText(tr("Find in source"));
    query->setAccessibleName(tr("Find in source"));
    query->setClearButtonEnabled(true);
    auto* caseSensitive = new QCheckBox(tr("Match case"), bar);
    caseSensitive->setObjectName(QStringLiteral("sourceSearchMatchCase"));
    auto* previous = new QPushButton(tr("Previous"), bar);
    previous->setObjectName(QStringLiteral("sourceSearchPrevious"));
    auto* next = new QPushButton(tr("Next"), bar);
    next->setObjectName(QStringLiteral("sourceSearchNext"));
    auto* status = new QLabel(bar);
    status->setObjectName(QStringLiteral("sourceSearchStatus"));
    auto* close = new QToolButton(bar);
    close->setObjectName(QStringLiteral("sourceSearchClose"));
    close->setIcon(style()->standardIcon(QStyle::SP_TitleBarCloseButton));
    close->setToolTip(tr("Close source search"));
    close->setAccessibleName(tr("Close source search"));
    controls->addWidget(query, 1);
    controls->addWidget(caseSensitive);
    controls->addWidget(previous);
    controls->addWidget(next);
    controls->addWidget(status);
    controls->addWidget(close);
    bar->hide();
    layout->addWidget(bar);
    layout->addWidget(sourceViewer_, 1);
    setCentralWidget(pane);

    auto* edit = menuBar()->addMenu(tr("&Edit"));
    auto* findAction = edit->addAction(tr("Find in Source..."), this, [bar, query] {
        bar->show();
        query->setFocus(Qt::ShortcutFocusReason);
        query->selectAll();
    });
    findAction->setObjectName(QStringLiteral("findInSource"));
    findAction->setShortcut(QKeySequence::Find);
    findAction->setEnabled(false);

    const auto find = [this, query, caseSensitive, status](QTextDocument::FindFlags flags) {
        if (query->text().isEmpty())
            return;
        if (caseSensitive->isChecked())
            flags |= QTextDocument::FindCaseSensitively;
        status->setText(sourceViewer_->findText(query->text(), flags) ? QString() : tr("No matches"));
    };
    connect(next, &QPushButton::clicked, this, [find] { find({}); });
    connect(previous, &QPushButton::clicked, this, [find] { find(QTextDocument::FindBackward); });
    connect(query, &QLineEdit::returnPressed, this, [find] { find({}); });
    auto* back = new QShortcut(bar);
    back->setKeys({QKeySequence(Qt::SHIFT | Qt::Key_Return), QKeySequence(Qt::SHIFT | Qt::Key_Enter)});
    back->setContext(Qt::WidgetWithChildrenShortcut);
    connect(back, &QShortcut::activated, this, [find] { find(QTextDocument::FindBackward); });
    const auto hideSearch = [this, bar] {
        bar->hide();
        sourceViewer_->setFocus(Qt::ShortcutFocusReason);
    };
    connect(close, &QToolButton::clicked, this, hideSearch);
    new QShortcut(Qt::Key_Escape, bar, this, hideSearch, Qt::WidgetWithChildrenShortcut);

    previous->setEnabled(false);
    next->setEnabled(false);
    connect(query, &QLineEdit::textChanged, this, [previous, next, status](const QString& text) {
        previous->setEnabled(!text.isEmpty());
        next->setEnabled(!text.isEmpty());
        status->clear();
    });
    connect(caseSensitive, &QCheckBox::toggled, status, &QLabel::clear);
    connect(sourceViewer_, &QPlainTextEdit::textChanged, status, &QLabel::clear);
    connect(sourceViewer_, &SourceViewer::fileChanged, this, [findAction, bar](const QString& file) {
        findAction->setEnabled(!file.isEmpty());
        if (file.isEmpty())
            bar->hide();
    });
}

QDockWidget* MainWindow::addDock(const QString& title, const QString& objectName, QWidget* widget,
                                 Qt::DockWidgetArea area) {
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(objectName);
    dock->setWidget(widget);
    addDockWidget(area, dock);
    viewMenu_->addAction(dock->toggleViewAction());
    return dock;
}

void MainWindow::createDocks() {
    // Project Explorer: files and modules.
    projectTree_->setHeaderLabels({tr("Item"), tr("Details")});
    makeResizable(projectTree_->header());
    auto* projectDock = addDock(tr("Project Explorer"), "projectExplorer", projectTree_, Qt::LeftDockWidgetArea);

    // Design Hierarchy: elaborated instance tree.
    hierarchyTree_->setModel(hierarchyModel_);
    hierarchyTree_->setUniformRowHeights(true);
    hierarchyTree_->header()->setResizeContentsPrecision(500);
    hierarchyTree_->setContextMenuPolicy(Qt::CustomContextMenu);
    makeResizable(hierarchyTree_->header());
    auto* hierDock = addDock(tr("Design Hierarchy"), "designHierarchy", hierarchyTree_, Qt::LeftDockWidgetArea);
    tabifyDockWidget(projectDock, hierDock);
    projectDock->raise();
    resizeDocks({projectDock}, {420}, Qt::Horizontal);

    connect(projectTree_, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem* item, int) { jumpToItemLocation(item); });
    connect(hierarchyTree_, &QTreeView::doubleClicked, this,
            [this](const QModelIndex& index) { jumpToItemLocation(index); });
    connect(hierarchyTree_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& pos) {
        const QPersistentModelIndex index(hierarchyTree_->indexAt(pos));
        if (!index.isValid() || !lastResult_ || !lastResult_->cdc)
            return;
        QMenu menu(this);
        menu.addAction(tr("Show CDC paths in this instance"), this, [this, index] { showInstancePaths(index); });
        menu.addAction(tr("Go to source"), this, [this, index] { jumpToItemLocation(index); });
        menu.exec(hierarchyTree_->viewport()->mapToGlobal(pos));
    });

    clockView_ = new ClockView(this);
    connect(clockView_, &ClockView::locationActivated, this,
            [this](const QString& file, int line) { sourceViewer_->showLocation(file, line); });
#if defined(__APPLE__)
    connect(clockView_, &ClockView::exportPrepared, this, &MainWindow::beginBackgroundExport);
#endif
    auto* clockDock = addDock(tr("Clock Domains"), "clockDomains", clockView_, Qt::RightDockWidgetArea);
    schematicView_ = new SchematicView(this);
    connect(schematicView_, &SchematicView::locationActivated, this,
            [this](const QString& file, int line) { sourceViewer_->showLocation(file, line); });
#if defined(__APPLE__)
    connect(schematicView_, &SchematicView::exportPrepared, this, &MainWindow::beginBackgroundExport);
#endif
    auto* schematicDock = addDock(tr("CDC Schematic"), "cdcSchematic", schematicView_, Qt::RightDockWidgetArea);
    schematicDock_ = schematicDock;
    tabifyDockWidget(clockDock, schematicDock);
    clockDock->raise();
    resizeDocks({clockDock}, {460}, Qt::Horizontal);

    // Messages: diagnostics with double-click jump to source.
    messageTable_->setModel(messageModel_);
    makeResizable(messageTable_->horizontalHeader());
    messageTable_->horizontalHeader()->setSectionsMovable(false);
    messageTable_->horizontalHeader()->setResizeContentsPrecision(200);
    messageTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    messageTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    messageTable_->verticalHeader()->setVisible(false);
    const auto openMessageSource = [this](const QModelIndex& index) {
        const auto* diagnostic = messageModel_->diagnosticAt(index.row());
        if (diagnostic && !diagnostic->location.file.empty())
            sourceViewer_->showLocation(qs(diagnostic->location.file), static_cast<int>(diagnostic->location.line));
    };
    connect(messageTable_, &QTableView::doubleClicked, this, openMessageSource);
    auto* messagePane = new QWidget(this);
    auto* messageLayout = new QVBoxLayout(messagePane);
    messageLayout->setContentsMargins(0, 0, 0, 0);
    auto* messageActions = new QHBoxLayout;
#if defined(__APPLE__)
    messageSearch_ = new QLineEdit(messagePane);
    messageSearch_->setObjectName(QStringLiteral("searchMessages"));
    messageSearch_->setAccessibleName(tr("Search messages"));
    messageSearch_->setPlaceholderText(tr("Search messages"));
    messageSearch_->setToolTip(tr("Search diagnostic codes, messages, notes and source paths"));
    messageSearch_->setClearButtonEnabled(true);
    messageActions->addWidget(messageSearch_, 1);
    messageSeverity_ = new QComboBox(messagePane);
    messageSeverity_->setObjectName(QStringLiteral("messageSeverity"));
    messageSeverity_->setAccessibleName(tr("Message severity"));
    messageSeverity_->addItem(tr("All severities"));
    messageSeverity_->addItem(tr("Info"), static_cast<int>(Severity::Info));
    messageSeverity_->addItem(tr("Warning"), static_cast<int>(Severity::Warning));
    messageSeverity_->addItem(tr("Error"), static_cast<int>(Severity::Error));
    messageSeverity_->addItem(tr("Fatal"), static_cast<int>(Severity::Fatal));
    messageActions->addWidget(messageSeverity_);
    messageReviewLabel_ = new QLabel(tr("Strict CDC messages"), messagePane);
    messageReviewLabel_->hide();
    messageActions->addWidget(messageReviewLabel_);
    connect(messageSearch_, &QLineEdit::textChanged, this, &MainWindow::applyMessageSearch);
    connect(messageSeverity_, &QComboBox::currentIndexChanged, this, &MainWindow::applyMessageSearch);
#endif
    auto* openSource = new QToolButton(messagePane);
    openSource->setObjectName(QStringLiteral("openMessageSource"));
    openSource->setText(tr("Open source"));
    openSource->setEnabled(false);
    messageActions->addWidget(openSource);
    messageFilterClear_ = new QToolButton(messagePane);
    messageFilterClear_->setObjectName(QStringLiteral("clearMessageFilter"));
    messageFilterClear_->setText(tr("Show all messages"));
    messageFilterClear_->hide();
    messageActions->addWidget(messageFilterClear_);
#if !defined(__APPLE__)
    messageActions->addStretch();
#endif
    messageLayout->addLayout(messageActions);
    messageLayout->addWidget(messageTable_, 1);
    connect(openSource, &QToolButton::clicked, this, [this, openMessageSource] {
        openMessageSource(messageTable_->currentIndex());
    });
    connect(messageTable_->selectionModel(), &QItemSelectionModel::currentChanged, openSource,
            [this, openSource](const QModelIndex& index) {
        const auto* diagnostic = messageModel_->diagnosticAt(index.row());
        openSource->setEnabled(diagnostic && !diagnostic->location.file.empty());
    });
    connect(messageModel_, &QAbstractItemModel::modelReset, openSource, [openSource] { openSource->setEnabled(false); });
    connect(messageFilterClear_, &QToolButton::clicked, this, [this] { filterMessages(nullptr); });
    messagesDock_ = addDock(tr("Messages"), "messages", messagePane, Qt::BottomDockWidgetArea);

    pathView_ = new CdcPathView(this);
    violationView_ = new ViolationView(this);
    auto jump = [this](const QString& file, int line) { sourceViewer_->showLocation(file, line); };
    connect(pathView_, &CdcPathView::locationActivated, this, jump);
#if defined(__APPLE__)
    connect(pathView_, &CdcPathView::instanceActivated, this, [this, hierDock](const QString& hierPath) {
        const auto index = hierarchyModel_->indexForPath(hierPath.toStdString());
        if (!index.isValid())
            return;
        hierDock->show();
        hierDock->raise();
        std::vector<QModelIndex> ancestors;
        for (auto parent = index.parent(); parent.isValid(); parent = parent.parent())
            ancestors.push_back(parent);
        for (auto parent = ancestors.rbegin(); parent != ancestors.rend(); ++parent)
            hierarchyTree_->expand(*parent);
        hierarchyTree_->setCurrentIndex(index);
        hierarchyTree_->scrollTo(index, QAbstractItemView::PositionAtCenter);
        hierarchyTree_->setFocus();
    });
#endif
    connect(violationView_, &ViolationView::locationActivated, this, jump);
    auto* pathDock = addDock(tr("CDC Paths"), "cdcPaths", pathView_, Qt::BottomDockWidgetArea);
    auto* violationDock = addDock(tr("Rule Violations"), "ruleViolations", violationView_, Qt::BottomDockWidgetArea);
    outputView_ = new OutputPortView(this);
    connect(outputView_, &OutputPortView::locationActivated, this, jump);
    auto* outputDock = addDock(tr("Output Ports"), "outputPorts", outputView_, Qt::BottomDockWidgetArea);
    skippedConnectionView_ = new SkippedConnectionView(this);
    connect(skippedConnectionView_, &SkippedConnectionView::locationActivated, this, jump);
    auto* skippedDock = addDock(tr("Skipped Connections"), "skippedConnections", skippedConnectionView_,
                                Qt::BottomDockWidgetArea);
    waiverView_ = new WaiverView(this);
    connect(waiverView_, &WaiverView::locationActivated, this, jump);
    auto* waiverDock = addDock(tr("Waivers"), "waivers", waiverView_, Qt::BottomDockWidgetArea);
    connect(waiverView_, &WaiverView::editRequested, this, [this](const QString& id) {
        auto dlg = waiverDialogForEdit(id);
        if (!dlg || dlg->exec() != QDialog::Accepted)
            return;
        if (const QString err = updateWaiver(id, dlg->waiver()); !err.isEmpty())
            QMessageBox::warning(this, tr("Edit Waiver"), err);
    });
    connect(waiverView_, &WaiverView::removeRequested, this, [this](const QString& id) {
        const auto* w = findWaiver(id);
        if (!w)
            return;
        const auto selected = *w;
        if (QMessageBox::question(this, tr("Remove Waiver"),
                                  tr("Remove waiver %1 from %2?").arg(id, qs(selected.loc.file))) != QMessageBox::Yes)
            return;
        if (const QString err = removeWaiver(selected); !err.isEmpty())
            QMessageBox::warning(this, tr("Remove Waiver"), err);
    });
    connect(violationView_, &ViolationView::waiveRequested, this,
            [this](std::size_t pathId, std::size_t hit) { execWaiverDialog(waiverDialogForHit(pathId, hit)); });
    connect(violationView_, &ViolationView::waiveExceptionRequested, this,
            [this](std::size_t pathId, std::size_t hit) { execWaiverDialog(waiverDialogForException(pathId, hit)); });
    connect(outputView_, &OutputPortView::waiveRequested, this,
            [this](std::size_t index) { execWaiverDialog(waiverDialogForOutput(index)); });
    pathDock_ = pathDock;
    violationDock_ = violationDock;
#if defined(__APPLE__)
    connect(clockView_, &ClockView::pathsRequested, this, [this](const engine::ClockDomainPair& pair) {
        showPathDock();
        pathView_->setClockDomainPairFilter(pair);
    });
    connect(clockView_, &ClockView::cdcFindingsRequested, this,
            [this](const QString& scope, const std::vector<std::size_t>& paths, const ClockReviewScope& review) {
                showPathDock();
                pathView_->showClockFindings(scope, paths, review);
            });
    const auto showClockDock = [clockDock] {
        clockDock->show();
        clockDock->raise();
    };
    const auto showClock = [this, showClockDock](clock::ClockId clock) {
        showClockDock();
        clockView_->showClock(clock);
    };
    connect(pathView_, &CdcPathView::clockActivated, this, showClock);
    connect(skippedConnectionView_, &SkippedConnectionView::clockActivated, this, [this, showClock](clock::ClockId clock) {
        skippedConnectionView_->setClockReturnAvailable(false);
        skippedClockReturn_ = {};
        showClock(clock);
    });
    connect(skippedConnectionView_, &SkippedConnectionView::clockReturnRequested, this, [this, showClockDock] {
        skippedConnectionView_->setClockReturnAvailable(false);
        auto restore = std::exchange(skippedClockReturn_, {});
        showClockDock();
        if (restore)
            restore();
    });
    connect(pathView_, &CdcPathView::clockRelationActivated, this, [this, showClockDock](const engine::ClockDomainPair& pair) {
        showClockDock();
        clockView_->showClockRelation(pair);
    });
    connect(pathView_, &CdcPathView::clockFlowActivated, this, [this, showClockDock](const ClockFlowScope& flow) {
        showClockDock();
        clockView_->showClockFlow(flow);
    });
#endif
    connect(violationView_, &ViolationView::pathActivated, this, [this](std::size_t id) {
        showPathDock();
        pathView_->showPath(id);
    });
#if defined(__APPLE__)
    connect(pathView_, &CdcPathView::pathSelected, this, [this] { ++reviewPathRevision_; });
    connect(pathView_, &CdcPathView::pathSelectionCleared, this, [this] { ++reviewPathRevision_; });
    const auto syncReviewedViolation = [this] {
        if (violationView_->visibleRegion().isEmpty())
            return;
        if (const auto hit = violationView_->currentHit())
            pathView_->showPath(hit->first);
        else {
            pathView_->clearPathSelection();
            schematicView_->clearPath();
        }
    };
    connect(violationView_, &ViolationView::hitSelectionChanged, this, syncReviewedViolation);
    connect(violationDock, &QDockWidget::visibilityChanged, this, [this, syncReviewedViolation](bool visible) {
        // Tab and floating-dock geometry settles after the visibility notification.
        // Later navigation or another tab switch takes precedence over this notification.
        if (visible) {
            const auto revision = reviewPathRevision_;
            QTimer::singleShot(0, this, [this, revision, syncReviewedViolation] {
                if (reviewPathRevision_ == revision)
                    syncReviewedViolation();
            });
        }
    });
#endif
    // The schematic follows the selected path (from the path table, a
    // violation, a structure link or a hierarchy filter).
    connect(pathView_, &CdcPathView::pathSelected, schematicView_, &SchematicView::showPath);
    connect(pathView_, &CdcPathView::pathSelectionCleared, schematicView_, &SchematicView::clearPath);
    using SkippedScope = SkippedConnectionView::Scope;
    const auto showSkipped = [this, skippedDock](SkippedScope scope, bool incompleteEvidence = false) {
#if defined(__APPLE__)
        skippedConnectionView_->setClockReturnAvailable(false);
        skippedClockReturn_ = {};
#endif
        skippedDock->show();
        skippedDock->raise();
        if (incompleteEvidence)
            skippedConnectionView_->showIncompleteBlackBoxEvidence();
        else
            skippedConnectionView_->setScope(scope);
    };
#if defined(__APPLE__)
    connect(outputView_, &OutputPortView::reviewTimedOutputCoverage, this, [showSkipped] {
        showSkipped(SkippedScope::TimedOutput);
    });
    connect(clockView_, &ClockView::blackBoxSkipsRequested, this,
            [this, skippedDock](BlackBoxClockScope scope, const BlackBoxSkipRows& rows) {
        skippedClockReturn_ = clockView_->captureDiagramReturn();
        skippedDock->show();
        skippedDock->raise();
        skippedConnectionView_->showBlackBoxClockScope(scope, rows);
        skippedConnectionView_->setClockReturnAvailable(true);
    });
    connect(clockView_, &ClockView::blackBoxSourceRequested, this,
            [this, skippedDock](const clock::BlackBoxClockSource& source) {
        auto returnView = clockView_->captureDiagramReturn();
        skippedClockReturn_ = {};
        skippedConnectionView_->setClockReturnAvailable(false);
        if (skippedConnectionView_->selectBlackBoxSource(source)) {
            skippedClockReturn_ = std::move(returnView);
            skippedConnectionView_->setClockReturnAvailable(true);
            skippedDock->show();
            skippedDock->raise();
            auto* table = skippedConnectionView_->table();
            table->scrollTo(table->currentIndex());
            table->setFocus(Qt::OtherFocusReason);
        } else if (!source.location.file.empty()) {
            sourceViewer_->showLocation(qs(source.location.file), static_cast<int>(source.location.line));
        }
    });
#endif
    reportView_->setObjectName(QStringLiteral("analysisReport"));
    reportView_->setOpenLinks(false);
    const auto reviewReportLink = [this, outputDock, clockDock, showSkipped](const QUrl& link) {
        if (!lastResult_)
            return;
        if (link.scheme() == QStringLiteral("opencdc-unknown-modules") && lastResult_->cdc &&
            !lastResult_->cdc->uncheckedModuleConnections.empty()) {
            showSkipped(SkippedScope::UnknownModule);
            return;
        }
        if (link.scheme() == QStringLiteral("opencdc-black-box-outputs")) {
            if (link.path() == QStringLiteral("incomplete") && skippedConnectionView_->incompleteBlackBoxEvidenceCount())
                showSkipped(SkippedScope::BlackBoxOutput, true);
            else if (link.path() == QStringLiteral("skipped") && skippedConnectionView_->blackBoxConnectionCount())
                showSkipped(SkippedScope::BlackBoxOutput);
            return;
        }
#if defined(__APPLE__)
        const auto changePage = [&](std::size_t total, std::size_t& current, const QString& anchor) {
            bool ok = false;
            const auto page = link.path().toULongLong(&ok);
            if (ok && total != 0 && page <= (total - 1) / kReportPageRows) {
                current = static_cast<std::size_t>(page);
                showPagedReport(anchor);
            }
        };
        const auto scheme = link.scheme();
        if (scheme == QStringLiteral("opencdc-rule")) {
            const auto rule = link.path();
            const auto summary = std::ranges::find(reportRuleHits_, rule.toStdString(),
                                                   &decltype(reportRuleHits_)::value_type::first);
            if (summary != reportRuleHits_.end()) {
                violationDock_->show();
                violationDock_->raise();
                violationView_->reviewReportRule(rule);
            }
            return;
        }
        if (scheme == QStringLiteral("opencdc-unsupported-page")) {
            changePage(unsupportedCount(*lastResult_), reportUnsupportedPage_, QStringLiteral("unsupported"));
            return;
        }
        if (scheme == QStringLiteral("opencdc-loop-cut-page")) {
            changePage(loopCutCount(*lastResult_), reportLoopCutPage_, QStringLiteral("loop-cuts"));
            return;
        }
        if (scheme == QStringLiteral("opencdc-clock-pair-page")) {
            changePage(reportClockPairs_.size(), reportClockPairPage_, QStringLiteral("clock-pairs"));
            return;
        }
        if (scheme == QStringLiteral("opencdc-structure-page")) {
            changePage(structureCount(*lastResult_), reportStructurePage_, QStringLiteral("structures"));
            return;
        }
        if (scheme == QStringLiteral("opencdc-structure")) {
            bool ok = false;
            const auto index = link.path().toULongLong(&ok);
            if (ok && index < structureCount(*lastResult_) && !lastResult_->cdc->structures[index].paths.empty()) {
                showPathDock();
                pathView_->showStructure(static_cast<std::size_t>(index));
            }
            return;
        }
        if (scheme == QStringLiteral("opencdc-clock-pair")) {
            bool ok = false;
            const auto index = link.path().toULongLong(&ok);
            if (ok && index < reportClockPairs_.size()) {
                showPathDock();
                pathView_->setClockPairFilter(reportClockPairs_[static_cast<std::size_t>(index)]);
            }
            return;
        }
#endif
        const bool dependency = link.scheme() == QStringLiteral("opencdc-loop-dependency");
        if (dependency || link.scheme() == QStringLiteral("opencdc-loop-dependent")) {
            bool ok = false;
            const auto index = link.path().toULongLong(&ok);
            if (ok && lastResult_->view && lastResult_->cdc && index < lastResult_->cdc->combinationalLoopCuts.size()) {
                const auto& cut = lastResult_->cdc->combinationalLoopCuts[index];
                const auto& location = cdc::loopEndpointLocation(*lastResult_->view,
                                                                 dependency ? cut.dependency : cut.dependent);
                sourceViewer_->showLocation(qs(location.file), static_cast<int>(location.line));
            }
            return;
        }
        if (link.scheme() == QStringLiteral("opencdc-unsupported") && lastResult_->design) {
            bool ok = false;
            const auto index = link.path().toULongLong(&ok);
            const auto& unsupported = lastResult_->design->unsupported;
            if (ok && index < unsupported.size()) {
                const auto& location = unsupported[index].loc;
                sourceViewer_->showLocation(qs(location.file), static_cast<int>(location.line));
            }
            return;
        }
        if (link.scheme() != QStringLiteral("opencdc-blocker"))
            return;
        const auto code = link.path().toStdString();
        const auto finding = std::ranges::find(lastAcceptance_.blockers, code, &engine::AcceptanceFinding::code);
        if (finding == lastAcceptance_.blockers.end())
            return;
        if (finding->matchesDiagnostic)
            filterMessages(finding->matchesDiagnostic);
        else if (finding->matchesPath) {
            showPathDock();
            pathView_->setBlockerFilter(finding->matchesPath);
        }
        else if (finding->matchesOutput) {
            outputDock->show();
            outputDock->raise();
#if defined(__APPLE__)
            outputView_->reviewReportOutputs(finding->matchesOutput);
#else
            outputView_->showUnwaived();
#endif
        }
        using Section = engine::AcceptanceFinding::Section;
        switch (finding->section) {
            case Section::IncompleteStages:
                reportView_->scrollToAnchor(QStringLiteral("first-incomplete-stage"));
                break;
            case Section::UnsupportedRtl:
                reportView_->scrollToAnchor(QStringLiteral("unsupported"));
                break;
            case Section::UnresolvedRegisters:
                clockDock->show();
                clockDock->raise();
                clockView_->showUnresolvedRegisters();
                break;
            case Section::SkippedSources:
            case Section::SkippedDestinations:
            case Section::SkippedOutputs:
                showSkipped(finding->section == Section::SkippedOutputs ? SkippedScope::TimedOutput
                    : finding->section == Section::SkippedSources ? SkippedScope::Source : SkippedScope::Destination);
                break;
            case Section::LoopCuts:
                reportView_->scrollToAnchor(QStringLiteral("loop-cuts"));
                break;
            case Section::None:
                break;
        }
    };
    connect(reportView_, &QTextBrowser::anchorClicked, this, reviewReportLink);
#if defined(__APPLE__)
    auto* reportPane = new QWidget(this);
    auto* reportLayout = new QVBoxLayout(reportPane);
    reportLayout->setContentsMargins(0, 0, 0, 0);
    reportLayout->setSpacing(0);
    previousResultNotice_ = new QLabel(reportPane);
    previousResultNotice_->setObjectName(QStringLiteral("previousAnalysisNotice"));
    previousResultNotice_->setTextFormat(Qt::PlainText);
    previousResultNotice_->setWordWrap(true);
    previousResultNotice_->setContentsMargins(6, 4, 6, 4);
    previousResultNotice_->hide();
    reportLayout->addWidget(previousResultNotice_);
    reportLayout->addWidget(reportView_, 1);
    auto* reportDock = addDock(tr("Report"), "report", reportPane, Qt::BottomDockWidgetArea);
    connect(clockView_, &ClockView::analysisStopRequested, reportDock, [this, reportDock] {
        if (!lastResult_)
            return;
        if (lastResult_->hasErrors()) {
            showAnalysisErrors();
            return;
        }
        reportDock->show();
        reportDock->raise();
        reportView_->scrollToAnchor(QStringLiteral("first-incomplete-stage"));
    });
#else
    auto* reportDock = addDock(tr("Report"), "report", reportView_, Qt::BottomDockWidgetArea);
#endif
#if defined(__APPLE__)
    connect(clockView_, &ClockView::coverageRequested, strictStatus_, &QToolButton::click);
    connect(clockView_, &ClockView::coverageFindingRequested, this,
            [this, reportDock, reviewReportLink](const QString& code) {
        auto returnView = clockView_->captureDiagramReturn();
        skippedClockReturn_ = {};
        skippedConnectionView_->setClockReturnAvailable(false);
        reportDock->show();
        reportDock->raise();
        reviewReportLink(QUrl(QStringLiteral("opencdc-blocker:") + code));
        const auto finding = std::ranges::find(lastAcceptance_.blockers, code.toStdString(), &engine::AcceptanceFinding::code);
        if (finding != lastAcceptance_.blockers.end()) {
            using Section = engine::AcceptanceFinding::Section;
            const bool skipped = finding->section == Section::SkippedSources ||
                finding->section == Section::SkippedDestinations || finding->section == Section::SkippedOutputs;
            skippedConnectionView_->setClockReturnAvailable(skipped);
            if (skipped)
                skippedClockReturn_ = std::move(returnView);
        }
    });
#endif
    connect(strictStatus_, &QToolButton::clicked, reportDock, [this, reportDock] {
        reportDock->show();
        reportDock->raise();
        reportView_->verticalScrollBar()->setValue(0);
    });
    tabifyDockWidget(messagesDock_, pathDock);
    tabifyDockWidget(pathDock, violationDock);
    tabifyDockWidget(violationDock, outputDock);
    tabifyDockWidget(outputDock, skippedDock);
    tabifyDockWidget(skippedDock, waiverDock);
    tabifyDockWidget(waiverDock, reportDock);
    messagesDock_->raise();
}

bool MainWindow::isBusy() const {
#if defined(__APPLE__)
    if (!reportExportDestination_.isEmpty())
        return true;
#endif
    return controller_->isRunning();
}

QString MainWindow::reportExportError(AnalysisReportFormat format, const QString& destination) const {
#if defined(__APPLE__)
    if (controller_->isRunning())
        return tr("Wait for analysis to finish before exporting a report.");
    if (!reportExportDestination_.isEmpty())
        return tr("Wait for the current export to finish.");
#endif
    if (destination.isEmpty())
        return tr("Choose a destination before exporting a report.");
    if (format == AnalysisReportFormat::Sdc && (!lastResult_ || !lastResult_->clocks))
        return tr("Run clock analysis before exporting suggested constraints.");
    if (!lastResult_ || !project_)
        return tr("Run analysis before exporting a report.");
    return {};
}

QString MainWindow::exportReportNow(AnalysisReportFormat format, const QString& destination) const {
    if (const auto error = reportExportError(format, destination); !error.isEmpty())
        return error;
    return writeAnalysisReport(format, destination, *lastResult_, engine::reportProjectPaths(*project_), lastAcceptance_);
}

QString MainWindow::exportHtmlReport(const QString& file) const {
    return exportReportNow(AnalysisReportFormat::Html, file);
}

QString MainWindow::exportSuggestedSdc(const QString& file) const {
    return exportReportNow(AnalysisReportFormat::Sdc, file);
}

QString MainWindow::exportCsv(const QString& dir) const {
    return exportReportNow(AnalysisReportFormat::Csv, dir);
}

QString MainWindow::startReportExport(AnalysisReportFormat format, const QString& destination) {
#if defined(__APPLE__)
    if (const auto error = reportExportError(format, destination); !error.isEmpty())
        return error;
    auto work = [format, destination, result = lastResult_, project = engine::reportProjectPaths(*project_),
                 acceptance = lastAcceptance_] {
        return writeAnalysisReport(format, destination, *result, project, acceptance);
    };
    beginBackgroundExport(destination, std::move(work));
    return {};
#else
    return exportReportNow(format, destination);
#endif
}

#if defined(__APPLE__)
void MainWindow::beginBackgroundExport(const QString& destination, std::function<QString()> work) {
    reportExportDestination_ = destination;
    statusBar()->clearMessage();
    statusLabel_->setText(tr("Exporting to %1...").arg(destination));
    progressBar_->setRange(0, 0);
    progressBar_->setVisible(true);
    updateActions();
    reportExportWatcher_.setFuture(QtConcurrent::run(std::move(work)));
}

void MainWindow::onReportExportFinished() {
    const auto error = reportExportWatcher_.result();
    const auto destination = std::exchange(reportExportDestination_, QString{});
    const bool closeRequested = std::exchange(closeAfterWork_, false);
    progressBar_->setVisible(false);
    updateActions();
    if (!error.isEmpty()) {
        showProjectError({"REPORT-EXPORT", Severity::Error, error.toStdString(), {destination.toStdString()}, {}},
                         tr("Could not export to %1").arg(destination));
        return;
    }
    statusLabel_->setText(tr("Exported to %1").arg(destination));
    if (closeRequested)
        close();
}

QString MainWindow::recoverCsvExport(const QString& dir) {
    if (!reportExportDestination_.isEmpty())
        return tr("Wait for the current export to finish.");
    const auto recovery = engine::recoverCsvReports(fromUtf8(dir.toStdString()));
    if (!recovery)
        return qs(recovery.error().message);
    switch (recovery.value()) {
        case ReportRecovery::NoPendingExport:
            statusLabel_->setText(tr("No interrupted CSV export in %1").arg(dir));
            break;
        case ReportRecovery::RestoredPrevious:
            statusLabel_->setText(tr("Restored the previous CSV reports in %1").arg(dir));
            break;
        case ReportRecovery::KeptPublished:
            statusLabel_->setText(tr("Kept the published CSV reports and removed temporary files in %1").arg(dir));
            break;
    }
    return {};
}
#endif

void MainWindow::showPathDock() {
    pathDock_->show();
    pathDock_->raise();
}

bool MainWindow::showInstancePaths(const QModelIndex& index) {
    if (!index.isValid() || !lastResult_ || !lastResult_->cdc || !lastResult_->design)
        return false;
    const auto instance = hierarchyModel_->designInstance(index);
    if (!instance.valid())
        return false;
    showPathDock();
    pathView_->setInstanceFilter(instance);
    return true;
}

void MainWindow::rebuildRecentProjects() {
    if (!recentProjectsMenu_ || !settings_)
        return;
    recentProjectsMenu_->clear();
    const auto entries = settings_->value(kRecentProjects).toList().mid(0, kRecentProjectLimit);
    for (const auto& value : entries) {
        const auto entry = value.toMap();
        const auto file = entry.value(QStringLiteral("file")).toString();
        if (file.isEmpty() || !QDir::isAbsolutePath(file))
            continue;
        const auto netlists = entry.value(QStringLiteral("netlists")).toStringList();
        auto label = QDir::toNativeSeparators(file);
        label.replace(u'&', QStringLiteral("&&"));
        recentProjectsMenu_->addAction(label, this, [this, file, netlists] {
            openProjectAndAnalyze(file, netlists);
        });
    }
    if (!recentProjectsMenu_->isEmpty()) {
        recentProjectsMenu_->addSeparator();
        auto* clear = recentProjectsMenu_->addAction(tr("Clear Recent Projects"), this, [this] {
            if (!settings_)
                return;
            settings_->remove(kRecentProjects);
            settings_->sync();
            QMetaObject::invokeMethod(this, &MainWindow::rebuildRecentProjects, Qt::QueuedConnection);
        });
        clear->setObjectName(QStringLiteral("clearRecentProjects"));
    }
    updateActions();
}

void MainWindow::rememberProject(const QString& path, const QStringList& gowinNetlists) {
    if (!recentProjectsMenu_ || !settings_)
        return;
    const auto file = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    auto entries = settings_->value(kRecentProjects).toList();
    entries.removeIf([&file](const QVariant& value) {
        return value.toMap().value(QStringLiteral("file")).toString() == file;
    });
    entries.prepend(QVariantMap{{QStringLiteral("file"), file},
                                {QStringLiteral("netlists"), gowinNetlists}});
    settings_->setValue(kRecentProjects, entries.mid(0, kRecentProjectLimit));
    settings_->sync();
    // A recent-menu action can be the caller. Rebuild after its signal returns.
    QMetaObject::invokeMethod(this, &MainWindow::rebuildRecentProjects, Qt::QueuedConnection);
}

bool MainWindow::openProject(const QString& path, const QStringList& gowinNetlists) {
    if (isBusy())
        return false;
    return applyOpenedProject(path, gowinNetlists,
                              engine::loadProjectFile(fromUtf8(path.toStdString()), {}, filesystemPaths(gowinNetlists)));
}

bool MainWindow::openProjectAndAnalyze(const QString& path, const QStringList& gowinNetlists) {
    if (path.isEmpty() || isBusy())
        return false;
#if defined(__APPLE__)
    const auto entry = fromUtf8(QFileInfo(path).absoluteFilePath().toStdString());
    folderRecoveryRequest_.reset();
    loadingProjectRequest_ = ProjectLoadRequest{qs(entry), gowinNetlists, false, ++projectLoadGeneration_};
    waitingProjectInput_.clear();
    controller_->loadAndStart(entry, filesystemPaths(gowinNetlists), [this, path, gowinNetlists](auto loaded)
                             -> std::optional<engine::ProjectConfig> {
        if (!applyOpenedProject(path, gowinNetlists, std::move(loaded)))
            return std::nullopt;
        return *project_;
    });
    showProjectLoading(tr("Opening project..."), tr("Another project is being opened."));
#else
    if (!openProject(path, gowinNetlists))
        return false;
    runAnalysis();
#endif
    return true;
}

#if defined(__APPLE__)
bool MainWindow::supportsProjectDocument(const QString& path) {
    const QFileInfo file(path);
    return file.isAbsolute() && !file.isDir() &&
           (file.suffix().compare(QStringLiteral("ocdc"), Qt::CaseInsensitive) == 0 ||
            file.suffix().compare(QStringLiteral("json"), Qt::CaseInsensitive) == 0 ||
            engine::isVendorProjectFile(fromUtf8(path.toStdString())));
}

void MainWindow::queueProjectDocument(const QString& path) {
    if (closeAfterWork_)
        return;
    // A repeat Finder event for the waiting document must leave its recovery action usable.
    if (loadingProjectRequest_ && !waitingProjectInput_.isEmpty() && loadingProjectRequest_->path == path)
        return;
    folderRecoveryRequest_.reset();
    ++projectLoadGeneration_;
    pendingProjectDocument_ = path;
    updateActions();
}

void MainWindow::scheduleProjectDocument() {
    if (pendingProjectDocument_.isEmpty() || closeAfterWork_)
        return;
    // The newer document can arrive before or after the slow input is reported.
    // Cancel only the waiting load. Its completion schedules the latest document.
    if (loadingProjectRequest_ && !waitingProjectInput_.isEmpty()) {
        controller_->cancel();
        return;
    }
    if (!isBusy() && !projectDocumentTimer_->isActive())
        projectDocumentTimer_->start(0);
}
#endif

bool MainWindow::applyOpenedProject(const QString& path, const QStringList& gowinNetlists,
                                    Result<engine::ProjectConfig> loaded) {
    if (!loaded) {
        auto status = tr("Failed to load project %1").arg(path);
#if defined(__APPLE__)
        if (lastResult_)
            status = tr("%1. Showing previous results.").arg(status);
        setPreviousResultNotice(tr("The requested project could not be opened."));
#endif
        showProjectError(loaded.error(), status);
        return false;
    }
#if defined(__APPLE__)
    vendorSource_.reset();
    if (!loaded.value().importedFrom.empty()) {
        // A Quartus import can resolve a QPF entry to a different QSF for each run.
        vendorSource_ = VendorProjectSource{fromUtf8(QFileInfo(path).absoluteFilePath().toStdString()),
                                            filesystemPaths(gowinNetlists)};
    }
#endif
    activateProject(std::move(loaded).value());
    rememberProject(path, gowinNetlists);
    statusLabel_->setText(project_->importedFrom.empty()
                              ? tr("Project '%1' loaded").arg(qs(project_->name))
                              : tr("Vendor project '%1' imported (Save As writes it as an OpenCDC project)")
                                    .arg(qs(project_->name)));
    return true;
}

bool MainWindow::setProject(engine::ProjectConfig config, const QString& destination) {
    if (isBusy() || (!destination.isEmpty() && !persistProject(config, destination)))
        return false;
#if defined(__APPLE__)
    vendorSource_.reset();
#endif
    activateProject(std::move(config));
    if (!destination.isEmpty())
        rememberProject(destination);
    return true;
}

void MainWindow::activateProject(engine::ProjectConfig config) {
#if defined(__APPLE__)
    folderRecoveryRequest_.reset();
    ++projectLoadGeneration_;
#endif

    project_ = std::move(config);
#if defined(__APPLE__)
    statusBar()->clearMessage();
    resetMessageSearch();
#endif
    sourceViewer_->clearLocation();
    clearAnalysisResult();
    statusLabel_->setText(tr("Project '%1'").arg(qs(project_->name)));
    updateActions();
}

void MainWindow::clearAnalysisResult() {
    lastResult_.reset();
    lastAcceptance_ = {};
#if defined(__APPLE__)
    reportClockPairs_.clear();
    reportRuleHits_.clear();
    reportUnsupportedPage_ = 0;
    reportLoopCutPage_ = 0;
    reportClockPairPage_ = 0;
    reportStructurePage_ = 0;
    reportBeforeUnsupported_.clear();
    reportBeforeClockPairs_.clear();
    reportStructureHeading_.clear();
    reportAfterStructures_.clear();
    setPreviousResultNotice();
#endif
    messageModel_->setResult({});
#if defined(__APPLE__)
    setMessageReviewActive(false);
#else
    messageFilterClear_->hide();
#endif
    hierarchyModel_->setResult({});
    reportView_->clear();
    clockView_->clear();
    pathView_->clear();
    violationView_->clear();
    outputView_->clear();
    skippedConnectionView_->setResult(nullptr);
    waiverView_->clear();
    schematicView_->clear();
    showProjectInfo();
}

bool MainWindow::persistProject(engine::ProjectConfig& config, const QString& path) {
#if defined(__APPLE__)
    const auto requested = fromUtf8(path.toStdString());
    if (pathContainsNul(requested)) {
        const Diagnostic error{"PRJ-WRITE", Severity::Error, "project save path contains NUL", {toUtf8(requested)}, {}};
        showProjectError(error, tr("Could not save the project: the destination path contains NUL."));
        return false;
    }
#endif
    const auto file = fromUtf8(QFileInfo(path).absoluteFilePath().toStdString()).lexically_normal();
#if defined(__APPLE__)
    if (const auto error = engine::saveEditedProject(config, file, project_ ? &*project_ : nullptr, lastResult_.get())) {
        showProjectError(*error, tr("Could not save the project to %1 (%2)").arg(qs(file), qs(error->message)));
        return false;
    }
#else
    const std::string json = engine::projectToJson(config, file.parent_path());
    auto resolved = engine::resolveProjectFileListDraft(config, json, file.parent_path());
    if (!resolved) {
        showProjectError(resolved.error(), tr("Invalid file list in project %1").arg(qs(file)));
        return false;
    }
    QSaveFile out(qs(file));
    const auto size = static_cast<qint64>(json.size());
    if (!out.open(QIODevice::WriteOnly) || out.write(json.data(), size) != size || !out.commit()) {
        showProjectError({"PRJ-WRITE", Severity::Error, out.errorString().toStdString(), {toUtf8(file)}, {}},
                         tr("Could not save the project to %1 (%2)").arg(qs(file), out.errorString()));
        return false;
    }
    if (resolved.value() && !config.fileListInputs)
        config = std::move(*resolved.value());
#endif
    // an imported project is now an OpenCDC project of its own
    config.projectFile = file;
    config.importedFrom.clear();
    std::erase_if(config.importNotes, [](const auto& note) { return !engine::isFileListDiagnostic(note); });
    return true;
}

bool MainWindow::saveProjectAs(const QString& path) {
    if (path.isEmpty() || !project_ || isBusy() || !persistProject(*project_, path))
        return false;
#if defined(__APPLE__)
    vendorSource_.reset();
    clockView_->setActiveProject(engine::reportProjectPaths(*project_));
#endif
    schematicView_->setActiveProject(engine::reportProjectPaths(*project_));
    projectTree_->topLevelItem(0)->setText(1, qs(project_->projectFile));
    statusLabel_->setText(tr("Project saved to %1").arg(qs(project_->projectFile)));
    rememberProject(path);
    return true;
}

namespace {
QString projectDir(const std::optional<engine::ProjectConfig>& p) {
    if (p && !p->projectFile.empty())
        return QString::fromStdString(toUtf8(p->projectDirectory()));
    if (p && !p->importedFrom.empty())
        return QString::fromStdString(toUtf8(p->importedFrom.parent_path()));
    return QString();
}
} // namespace

bool MainWindow::canEditWaivers() const {
#if defined(__APPLE__)
    if (isBusy())
        return false;
#endif
    return project_ && lastResult_ && lastResult_->cdc;
}

std::unique_ptr<WaiverDialog> MainWindow::waiverDialog(cdc::WaiverRecord proposal, const QString& what) {
    std::vector<std::string> taken;
    for (const auto& w : lastResult_->cdc->waivers)
        taken.push_back(w.id);
    QStringList files;
    for (const auto& f : project_->waivers)
        files << qs(f);
    const QString dir = projectDir(project_);
    const QString newFile = dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("waivers.json"));
    return std::make_unique<WaiverDialog>(std::move(proposal), what, files, newFile, taken, this);
}

std::unique_ptr<WaiverDialog> MainWindow::waiverDialogForHit(std::size_t pathId, std::size_t hit) {
    if (!canEditWaivers() || pathId >= lastResult_->cdc->paths.size())
        return nullptr;
    const auto& p = lastResult_->cdc->paths[pathId];
    if (hit >= p.hits.size() || !p.fingerprintVerified)
        return nullptr;
    const auto& h = p.hits[hit];
    return waiverDialog(engine::waiverFor(p, h), tr("Waive <b>%1</b> on path #%2: %3 &rarr; %4<br/><small>%5</small>")
                                                     .arg(qs(h.ruleId))
                                                     .arg(p.id)
                                                     .arg(qs(p.srcName).toHtmlEscaped(), qs(p.dstName).toHtmlEscaped(),
                                                          qs(h.message).toHtmlEscaped()));
}

std::unique_ptr<WaiverDialog> MainWindow::waiverDialogForException(std::size_t pathId, std::size_t hit) {
    if (!canEditWaivers() || pathId >= lastResult_->cdc->paths.size())
        return nullptr;
    const auto& p = lastResult_->cdc->paths[pathId];
    if (hit >= p.hits.size() || p.timingException.empty())
        return nullptr;
    const auto& h = p.hits[hit];
    const cdc::WaiverRecord proposal = engine::waiverForException(p, h);
    // what it would cover now: open hits of this rule on the crossings the exception covers
    std::size_t hits = 0, paths = 0;
    for (const auto& q : lastResult_->cdc->paths) {
        bool any = false;
        for (const auto& qh : q.hits)
            if (qh.waiver.empty() && rules::covers(proposal, q, qh, lastResult_->cdc->nodes)) {
                ++hits;
                any = true;
            }
        paths += any ? 1U : 0U;
    }
    return waiverDialog(proposal,
                        tr("Waive <b>%1</b> on every crossing that <span style=\"font-family:monospace\">%2</span> "
                           "covers: now %3 rule hit(s) on %4 path(s)")
                            .arg(qs(h.ruleId), qs(engine::shortException(p)).toHtmlEscaped())
                            .arg(hits)
                            .arg(paths));
}

std::unique_ptr<WaiverDialog> MainWindow::waiverDialogForOutput(std::size_t index) {
    if (!canEditWaivers() || index >= lastResult_->cdc->outputs.size())
        return nullptr;
    const auto& o = lastResult_->cdc->outputs[index];
    if (!o.fingerprintVerified)
        return nullptr;
    QStringList ports;
    for (const auto& port : o.ports)
        ports << qs(port).toHtmlEscaped();
    return waiverDialog(engine::waiverFor(o),
                        tr("Waive <b>CDC-OUTPUT-CLOCK</b> for %1 output(s) timed against %2, driven from %3"
                           "<br/><small>%4</small>")
                            .arg(ports.size())
                            .arg(qs(o.outClock).toHtmlEscaped(), qs(o.srcClock).toHtmlEscaped(), ports.join(", ")));
}

void MainWindow::execWaiverDialog(std::unique_ptr<WaiverDialog> dialog) {
    if (!dialog)
        return;
    if (project_ && project_->projectFile.empty()) {
        QMessageBox::information(this, tr("Add Waiver"), tr("Save the project first: waivers are stored in a "
                                                              "waiver file listed by the project."));
        return;
    }
    if (dialog->exec() != QDialog::Accepted)
        return;
    if (const QString err = addWaiver(dialog->waiver(), dialog->file()); !err.isEmpty())
        QMessageBox::warning(this, tr("Add Waiver"), err);
}

const cdc::WaiverRecord* MainWindow::findWaiver(const QString& id) const {
    if (!canEditWaivers())
        return nullptr;
    const auto it = std::ranges::find(lastResult_->cdc->waivers, id.toStdString(), &cdc::WaiverRecord::id);
    return it == lastResult_->cdc->waivers.end() ? nullptr : &*it;
}

std::vector<std::string> MainWindow::waiverIds() const {
    std::vector<std::string> ids;
    if (project_)
        for (auto& definition : engine::projectWaiverDefinitions(project_->waivers))
            ids.push_back(std::move(definition.id));
    return ids;
}

std::unique_ptr<WaiverDialog> MainWindow::waiverDialogForEdit(const QString& id) {
    const auto* w = findWaiver(id);
    if (!w)
        return nullptr;
    return std::make_unique<WaiverDialog>(*w, waiverIds(), this);
}

QString MainWindow::updateWaiver(const QString& id, const cdc::WaiverRecord& waiver) {
    if (!waiver.revision)
        return tr("Analyze the project again before editing waiver %1.").arg(id);
    if (isBusy())
        return tr("Wait for the current operation to finish.");
    if (const auto err =
            engine::updateWaiver(fromUtf8(waiver.loc.file), id.toStdString(), waiver, waiverIds(), waiver.revision);
        !err.empty())
        return qs(err);
    statusLabel_->setText(tr("Waiver %1 updated").arg(qs(waiver.id)));
    clearAnalysisResult();
    runAnalysis();
    return {};
}

QString MainWindow::removeWaiver(const cdc::WaiverRecord& selected) {
    if (!selected.revision)
        return tr("Analyze the project again before removing waiver %1.").arg(qs(selected.id));
    if (isBusy())
        return tr("Wait for the current operation to finish.");
    if (const auto err = engine::removeWaiver(fromUtf8(selected.loc.file), selected.id, selected.revision); !err.empty())
        return qs(err);
    statusLabel_->setText(tr("Waiver %1 removed").arg(qs(selected.id)));
    clearAnalysisResult();
    runAnalysis();
    return {};
}

QString MainWindow::addWaiver(const cdc::WaiverRecord& waiver, const QString& file) {
    if (!project_)
        return tr("No project is open.");
    if (project_->projectFile.empty())
        return tr("Save the project first: waivers are stored in a waiver file listed by the project.");
    if (isBusy())
        return tr("Wait for the current operation to finish.");
    auto cfg = *project_;
    const auto added = engine::addAndSaveProjectWaiver(cfg, waiver, fromUtf8(file.toStdString()));
    if (!added.error.empty())
        return qs(added.error);
    if (added.projectError) {
        messageModel_->append(*added.projectError);
        return qs(added.projectError->message);
    }
    project_ = std::move(cfg);
    statusLabel_->setText(tr("Waiver %1 added to %2").arg(qs(added.id), qs(added.file)));
    clearAnalysisResult();
    runAnalysis();
    return {};
}

void MainWindow::onNewProject() {
    if (isBusy())
        return;
    engine::ProjectConfig cfg;
    cfg.name = "new_project";
    cfg.automaticLanguage = true;
    ProjectEditor editor(cfg, projectDir(project_), this);
    editor.setWindowTitle(tr("New Project"));
    while (editor.exec() == QDialog::Accepted) {
        auto config = editor.config();
        const auto path = chooseProjectSavePath(this, tr("Save New Project"), config);
        if (path.isEmpty())
            return;
        if (setProject(std::move(config), path)) {
            runAnalysis();
            return;
        }
        QMessageBox::warning(this, tr("Save New Project"), statusLabel_->text());
    }
}

void MainWindow::onEditProject() {
    if (!project_ || isBusy())
        return;
    ProjectEditor editor(*project_, projectDir(project_), this);
    const QString destination = qs(project_->projectFile);
    while (editor.exec() == QDialog::Accepted) {
        if (setProject(editor.config(), destination)) {
            runAnalysis();
            return;
        }
        QMessageBox::warning(this, tr("Save Project"), statusLabel_->text());
    }
}

void MainWindow::onSaveProjectAs() {
    if (!project_)
        return;
    const auto path = chooseProjectSavePath(this, tr("Save Project As"), *project_);
    if (!path.isEmpty())
        saveProjectAs(path);
}

void MainWindow::showProjectInfo() {
    projectTree_->clear();
    if (!project_)
        return;
    auto* root = new QTreeWidgetItem(
        projectTree_, {qs(project_->name), project_->projectFile.empty() && !project_->importedFrom.empty()
                                               ? tr("imported from %1").arg(qs(project_->importedFrom))
                                               : qs(project_->projectFile)});
    root->setExpanded(true);

    new QTreeWidgetItem(root, {tr("Language"), qs(project_->languageSummary())});
    auto* sources = new QTreeWidgetItem(root, {tr("Sources"),
        QString::number(project_->sources.size() + project_->verilogLibraryFiles.size())});
    for (std::size_t i = 0; i < project_->sources.size(); ++i) {
        const auto& s = project_->sources[i];
        QString name = qs(s.filename());
        if (frontend::isVhdlFile(s)) {
            const std::string lib = i < project_->sourceLibraries.size() && !project_->sourceLibraries[i].empty()
                                        ? project_->sourceLibraries[i]
                                        : std::string("work");
            name += QStringLiteral("  [VHDL, library %1]").arg(qs(lib));
        }
        auto* item = new QTreeWidgetItem(sources, {name, qs(s)});
        setLocation(item, {toUtf8(s), 1, 1});
    }
    for (const auto& file : project_->verilogLibraryFiles) {
        auto* item = new QTreeWidgetItem(sources, {tr("%1  [Verilog library]").arg(qs(file.filename())), qs(file)});
        setLocation(item, {toUtf8(file), 1, 1});
    }
    if (!project_->parameters.empty()) {
        auto* pars = new QTreeWidgetItem(root, {tr("Top parameters / generics"), QString()});
        for (const auto& [n, v] : project_->parameters)
            new QTreeWidgetItem(pars, {qs(n), qs(v)});
    }
    sources->setExpanded(true);

    if (const auto& search = project_->verilogLibrarySearch; !search.directories.empty()) {
        QStringList extensions;
        for (const auto& extension : search.extensions)
            extensions.push_back(qs(extension));
        auto* libraries = new QTreeWidgetItem(root, {tr("Verilog library directories"),
            extensions.isEmpty() ? QStringLiteral(".v, .sv") : extensions.join(QStringLiteral(", "))});
        for (const auto& directory : search.directories)
            new QTreeWidgetItem(libraries, {qs(directory.filename()), qs(directory)});
    }
    if (!project_->includeDirs.empty()) {
        auto* incs = new QTreeWidgetItem(root, {tr("Include directories"), QString()});
        for (const auto& d : project_->includeDirs)
            new QTreeWidgetItem(incs, {qs(d.filename()), qs(d)});
    }
    if (!project_->constraints.empty()) {
        auto* cons = new QTreeWidgetItem(root, {tr("Constraints"), QString::number(project_->constraints.size())});
        for (const auto& c : project_->constraints) {
            auto* item = new QTreeWidgetItem(cons, {qs(c.filename()), qs(c)});
            setLocation(item, {toUtf8(c), 1, 1});
        }
    }
    fitColumns(projectTree_, 400);
}

void MainWindow::updateProjectExplorerResults(const engine::AnalysisResult& result) {
    QList<QTreeWidgetItem*> modules;
    QList<QTreeWidgetItem*> includes;
    QList<QTreeWidgetItem*> libraries;
    if (result.elaboration) {
        const auto& elaboration = *result.elaboration;
        for (const auto& definition : elaboration.definitions) {
            auto* item = new QTreeWidgetItem({qs(definition.name), qs(definition.kind)});
            setLocation(item, definition.location);
            modules.append(item);
        }

        // Files pulled in through `include are listed separately.
        std::set<std::string> sources;
        for (const auto& source : result.project.sources)
            sources.insert(toUtf8(source.lexically_normal()));
        for (const auto& source : result.project.verilogLibraryFiles)
            sources.insert(toUtf8(source.lexically_normal()));
        for (const auto& file : elaboration.searchedVerilogLibraryFiles) {
            sources.insert(toUtf8(file.lexically_normal()));
            auto* item = new QTreeWidgetItem({qs(file.filename()), qs(file)});
            setLocation(item, {toUtf8(file), 1, 1});
            libraries.append(item);
        }
        for (const auto& file : elaboration.parsedFiles) {
            if (!sources.contains(toUtf8(file.lexically_normal()))) {
                auto* item = new QTreeWidgetItem({qs(file.filename()), qs(file)});
                setLocation(item, {toUtf8(file), 1, 1});
                includes.append(item);
            }
        }
    }
    auto* root = projectTree_->topLevelItem(0);
    updateProjectAnalysisGroup(root, ProjectModules, tr("Modules"), modules, result.elaboration.has_value());
    updateProjectAnalysisGroup(root, ProjectSearchedLibraries, tr("Resolved Verilog library files"), libraries,
                               !libraries.isEmpty());
    updateProjectAnalysisGroup(root, ProjectIncludes, tr("Included files"), includes, !includes.isEmpty());
}

void MainWindow::runAnalysis() {
    if (!project_ || isBusy())
        return;
#if defined(__APPLE__)
    folderRecoveryRequest_.reset();
    ++projectLoadGeneration_;
#endif
    controller_->start(*project_);
}

void MainWindow::onRunAnalysis() {
#if defined(__APPLE__)
    if (!project_ || isBusy())
        return;
    const bool native = !project_->projectFile.empty();
    if (native || vendorSource_) {
        const auto file = native ? project_->projectFile : vendorSource_->entry;
        folderRecoveryRequest_.reset();
        loadingProjectRequest_ = ProjectLoadRequest{qs(file), {}, true, ++projectLoadGeneration_};
        waitingProjectInput_.clear();
        controller_->loadAndStart(file, native ? std::vector<std::filesystem::path>{} : vendorSource_->gowinNetlists,
                                  [this, file](auto loaded) { return prepareProjectAnalysis(file, std::move(loaded)); });
        showProjectLoading(tr("Reloading project..."), tr("The project is being reloaded for analysis."));
        return;
    }
#endif
    runAnalysis();
}

#if defined(__APPLE__)
std::optional<engine::ProjectConfig> MainWindow::prepareProjectAnalysis(const std::filesystem::path& file,
                                                                      Result<engine::ProjectConfig> loaded) {
    if (!loaded) {
        clearAnalysisResult();
        showProjectError(loaded.error(), tr("Failed to reload project %1").arg(qs(file)));
        return std::nullopt;
    }
    auto next = std::move(loaded).value();
    const auto& previous = project_->manifestRevision;
    const auto& current = next.manifestRevision;
    const bool manifestChanged = !project_->projectFile.empty() &&
                                 (!previous || !current || previous->target != current->target ||
                                  previous->contents != current->contents);
    std::set<std::filesystem::path> inputs(next.configurationInputs.begin(), next.configurationInputs.end());
    for (const auto& input : project_->configurationInputs) {
        if (inputs.insert(input).second)
            next.configurationInputs.push_back(input);
    }
    if (manifestChanged || !sameLoadedProject(*project_, next))
        activateProject(std::move(next));
    else {
        project_ = std::move(next);
        clockView_->setActiveProject(engine::reportProjectPaths(*project_));
        schematicView_->setActiveProject(engine::reportProjectPaths(*project_));
    }
    return *project_;
}
#endif

namespace {
QString chooseProjectFile(QWidget* parent, const QString& directory = {}) {
    return QFileDialog::getOpenFileName(
        parent, MainWindow::tr("Open Project"), directory,
        MainWindow::tr("OpenCDC and vendor projects (*.ocdc.json *.ocdc *.json *.xpr *.qpf *.qsf *.gprj *.ldf *.core);;"
           "OpenCDC projects (*.ocdc.json *.ocdc *.json);;Vivado projects (*.xpr);;Quartus projects (*.qpf *.qsf);;Gowin projects (*.gprj);;Lattice Diamond projects (*.ldf);;FuseSoC cores (*.core)"));
}
}

void MainWindow::onOpenProject() {
    openProjectAndAnalyze(chooseProjectFile(this));
}

#if defined(__APPLE__)
void MainWindow::onOpenProjectFromFolder() {
    if (isBusy())
        return;
    const auto initial = project_ && !project_->projectFile.empty()
        ? QFileInfo(qs(project_->projectFile)).absolutePath() : QString{};
    const auto folder = QFileDialog::getExistingDirectory(this,
        tr("Choose the project folder containing HDL and file lists"), initial);
    if (!folder.isEmpty())
        openProjectAndAnalyze(chooseProjectFile(this, folder));
}

void MainWindow::onProjectReadWaiting(const QString& path) {
    waitingProjectInput_ = path;
    statusLabel_->setToolTip(path.isEmpty() ? QString{} : QStringLiteral("<qt>%1</qt>").arg(path.toHtmlEscaped()));
    if (path.isEmpty() && loadingProjectRequest_ && controller_->isRunning() &&
        !controller_->isCancellationRequested() && !closeAfterWork_)
        statusLabel_->setText(lastResult_ ? tr("Loading project... Showing previous results.") : tr("Loading project..."));
    updateActions();
}

void MainWindow::onRecoverProjectFolder() {
    if (waitingProjectInput_.isEmpty() || !loadingProjectRequest_ || closeAfterWork_ ||
        loadingProjectRequest_->generation != projectLoadGeneration_ ||
        !controller_->isRunning() || controller_->isCancellationRequested())
        return;
    folderRecoveryRequest_ = ProjectFolderRecoveryRequest{
        *loadingProjectRequest_, QFileInfo(waitingProjectInput_).absolutePath(), waitingProjectInput_};
    controller_->cancel();
}

void MainWindow::scheduleProjectFolderRecovery() {
    if (!folderRecoveryRequest_ || folderRecoveryScheduled_ || closeAfterWork_ || isBusy())
        return;
    folderRecoveryScheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        folderRecoveryScheduled_ = false;
        if (!folderRecoveryRequest_ || closeAfterWork_ || isBusy() || !isVisible())
            return;
        if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) {
            folderRecoveryScheduled_ = true;
            QTimer::singleShot(100, this, [this] {
                folderRecoveryScheduled_ = false;
                scheduleProjectFolderRecovery();
            });
            return;
        }
        const auto recovery = std::exchange(folderRecoveryRequest_, std::nullopt).value();
        const auto& request = recovery.project;
        if (request.generation != projectLoadGeneration_)
            return;
        const auto folder = QFileDialog::getExistingDirectory(this,
            tr("Choose the folder containing the waiting project input"), recovery.directory);
        if (folder.isEmpty() || closeAfterWork_ || !isVisible() || !pendingProjectDocument_.isEmpty() ||
            request.generation != projectLoadGeneration_ || isBusy())
            return;
        controller_->allowFreshProjectInputRead(fromUtf8(recovery.input.toStdString()));
        if (request.reload)
            onRunAnalysis();
        else
            openProjectAndAnalyze(request.path, request.netlists);
    });
}

#endif

#if defined(__APPLE__)
void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    dragMoveEvent(event);
}

void MainWindow::dragMoveEvent(QDragMoveEvent* event) {
    if (isBusy() || droppedProjectPath(*event).isEmpty()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (isBusy()) {
        event->ignore();
        return;
    }
    const auto path = droppedProjectPath(*event);
    if (!openProjectAndAnalyze(path)) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
}
#endif

void MainWindow::onOpenGowinNetlistProject() {
    const QString project = QFileDialog::getOpenFileName(this, tr("Open Gowin Project"), {},
                                                          tr("Gowin projects (*.gprj *.GPRJ)"));
    if (project.isEmpty())
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Select Gowin Netlists"));
    dialog.resize(640, 320);
    auto* layout = new QVBoxLayout(&dialog);
    auto* files = new QListWidget(&dialog);
    files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(files);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, &dialog);
    auto* add = buttons->addButton(tr("Add Netlists..."), QDialogButtonBox::ActionRole);
    auto* remove = buttons->addButton(tr("Remove Selected"), QDialogButtonBox::ActionRole);
    auto* open = buttons->button(QDialogButtonBox::Open);
    open->setEnabled(false);
    remove->setEnabled(false);
    layout->addWidget(buttons);

    const QDir directory(QFileInfo(project).absolutePath());
    connect(add, &QPushButton::clicked, &dialog, [&dialog, directory, files, open] {
        const auto selected = QFileDialog::getOpenFileNames(
            &dialog, tr("Add Gowin Netlists"), directory.absolutePath(), tr("Gowin Verilog netlists (*.vo *.VO)"));
        for (const auto& file : selected) {
            const QString path = directory.relativeFilePath(file);
            if (files->findItems(path, Qt::MatchExactly).isEmpty())
                files->addItem(path);
        }
        open->setEnabled(files->count() > 0);
    });
    connect(files, &QListWidget::itemSelectionChanged, remove,
            [files, remove] { remove->setEnabled(!files->selectedItems().isEmpty()); });
    connect(remove, &QPushButton::clicked, &dialog, [files, open] {
        for (auto* item : files->selectedItems())
            delete item;
        open->setEnabled(files->count() > 0);
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;

    QStringList netlists;
    for (int row = 0; row < files->count(); ++row)
        netlists.push_back(files->item(row)->text());
    openProjectAndAnalyze(project, netlists);
}

void MainWindow::onAnalysisStarted() {
#if defined(__APPLE__)
    loadingProjectRequest_.reset();
    waitingProjectInput_.clear();
    statusLabel_->setToolTip({});
    statusBar()->clearMessage();
    statusLabel_->setText(lastResult_ ? tr("Analyzing... Showing previous results.") : tr("Analyzing..."));
    setPreviousResultNotice(tr("The latest analysis is running."));
    progressBar_->setRange(0, 100);
#else
    statusLabel_->setText(tr("Analyzing..."));
#endif
    progressBar_->setValue(0);
    progressBar_->setVisible(true);
    updateActions();
}

#if defined(__APPLE__)
void MainWindow::showProjectLoading(const QString& status, const QString& notice) {
    statusBar()->clearMessage();
    statusLabel_->setText(lastResult_ ? tr("%1 Showing previous results.").arg(status) : status);
    setPreviousResultNotice(notice);
    progressBar_->setRange(0, 0);
    progressBar_->setVisible(true);
    updateActions();
}

void MainWindow::setPreviousResultNotice(const QString& reason) {
    if (lastResult_ && !reason.isEmpty()) {
        previousResultNotice_->setText(tr("Showing results from %1 (UTC). %2")
                                           .arg(qs(lastResult_->startedAtUtc), reason));
        previousResultNotice_->show();
    }
    else {
        previousResultNotice_->hide();
    }
}

void MainWindow::onAnalysisCancelling() {
    waitingProjectInput_.clear();
    statusLabel_->setToolTip({});
    if (closeAfterWork_)
        return;
    statusBar()->clearMessage();
    statusLabel_->setText(lastResult_ ? tr("Cancelling analysis... Showing previous results.") : tr("Cancelling analysis..."));
    setPreviousResultNotice(tr("Cancellation requested for the latest analysis."));
    progressBar_->setRange(0, 0);
    updateActions();
}
#endif

void MainWindow::closeEvent(QCloseEvent* event) {
#if defined(__APPLE__)
    folderRecoveryRequest_.reset();
    pendingProjectDocument_.clear();
    projectDocumentTimer_->stop();
#endif
    if (!isBusy()) {
        QMainWindow::closeEvent(event);
        if (event->isAccepted() && settings_) {
            settings_->setValue(kWindowGeometry, saveGeometry());
            settings_->setValue(kWindowState, saveState(kWindowLayoutVersion));
            settings_->sync();
        }
        return;
    }
    event->ignore();
    if (closeAfterWork_)
        return;
    closeAfterWork_ = true;
#if defined(__APPLE__)
    statusBar()->clearMessage();
    if (!reportExportDestination_.isEmpty()) {
        statusLabel_->setText(tr("Finishing export before closing..."));
        updateActions();
        return;
    }
#endif
    controller_->cancel();
    statusLabel_->setText(tr("Cancelling analysis before closing..."));
    updateActions();
}

void MainWindow::onAnalysisProgress(const QString& stage, double fraction) {
    if (!controller_->isRunning() || closeAfterWork_)
        return;
#if defined(__APPLE__)
    if (controller_->isCancellationRequested())
        return;
    statusLabel_->setText(lastResult_ ? tr("%1 (showing previous results)").arg(stage) : stage);
#else
    statusLabel_->setText(stage);
#endif
    progressBar_->setValue(static_cast<int>(fraction * 100.0));
}

void MainWindow::onAnalysisFinished(AnalysisController::ResultPtr result) {
#if defined(__APPLE__)
    loadingProjectRequest_.reset();
    waitingProjectInput_.clear();
    statusLabel_->setToolTip({});
#endif
    progressBar_->setVisible(false);
    if (closeAfterWork_) {
        closeAfterWork_ = false;
        close();
        return;
    }
    if (result && result->wasCancelled()) {
#if defined(__APPLE__)
        statusLabel_->setText(lastResult_ ? tr("Analysis cancelled. Showing previous results.")
                                           : tr("Analysis cancelled. No results available."));
        setPreviousResultNotice(tr("The latest analysis was cancelled."));
        if (lastResult_)
            strictStatus_->setText(lastAcceptance_.passed() ? tr("Previous Strict CDC passed")
                                                             : tr("Previous Strict CDC blocked"));
#else
        statusLabel_->setText(tr("Analysis cancelled"));
#endif
    }
    else if (result) {
        bool keepReviewVisible = false;
        bool firstResult = !lastResult_;
#if defined(__APPLE__)
        // Any existing CDC result can be under review, including ordinary paths,
        // reports or messages. A rerun should not change the active dock.
        firstResult = !lastResult_ || !lastResult_->cdc;
        keepReviewVisible = !firstResult;
#endif
        lastResult_ = std::move(result);
        populateResult(*lastResult_, keepReviewVisible, firstResult);
    }
    updateActions();
}

void MainWindow::populateResult(const engine::AnalysisResult& result, bool keepReviewVisible, bool selectInitialViolation) {
#if defined(__APPLE__)
    reportClockPairs_ = engine::summarizeClockPairsForReview(result);
    reportRuleHits_ = result.cdc ? rules::countHits(*result.cdc) : decltype(reportRuleHits_){};
    reportUnsupportedPage_ = 0;
    reportLoopCutPage_ = 0;
    reportClockPairPage_ = 0;
    reportStructurePage_ = 0;
    reportBeforeClockPairs_.clear();
    reportStructureHeading_.clear();
    setPreviousResultNotice();
#endif
    sourceViewer_->refreshCurrentFile();
    messageModel_->setResult(lastResult_);
#if defined(__APPLE__)
    setMessageReviewActive(false);
#else
    messageFilterClear_->hide();
#endif
    fitColumns(messageTable_, 700);

    hierarchyModel_->setResult(lastResult_);
#if defined(__APPLE__)
    clockView_->setActiveProject(engine::reportProjectPaths(*project_));
#endif
    clockView_->setResult(lastResult_);
    schematicView_->setResult(lastResult_, engine::reportProjectPaths(*project_));
    pathView_->setResult(lastResult_);
    violationView_->setResult(lastResult_);
    outputView_->setResult(lastResult_);
#if defined(__APPLE__)
    skippedConnectionView_->setResult(lastResult_, *clockView_);
#else
    skippedConnectionView_->setResult(lastResult_);
#endif
    waiverView_->setResult(lastResult_);
    if (result.elaboration) {
        hierarchyTree_->expandToDepth(1);
        fitColumns(hierarchyTree_, 400);
    }
    updateProjectExplorerResults(result);

    // Report view: run summary (File > Export HTML Report writes the full report).
    QString html = tr("<h3>Analysis run</h3><p>Project <b>%1</b>, started %2 (UTC), %3 s</p>")
                       .arg(qs(result.project.name).toHtmlEscaped(), qs(result.startedAtUtc))
                       .arg(result.elapsedSeconds, 0, 'f', 2);
    if (result.clocks && !result.clocks->multicyclePaths.empty()) {
        const auto& paths = result.clocks->multicyclePaths;
        const auto matched = std::ranges::count_if(paths, &clock::MulticycleAssessment::matched);
        html += tr("<p>Matched selectors for %1 of %2 multicycle paths. Export the HTML report for declarations.</p>")
                    .arg(matched).arg(paths.size());
    }
    if (result.cdc && !result.cdc->uncheckedModuleConnections.empty()) {
        const auto coverage = engine::summarizeUnknownModules(result.cdc->uncheckedModuleConnections);
        html += tr("<p><a href=\"opencdc-unknown-modules:coverage\">View unknown module coverage</a> · "
                   "Unknown module types: %1 · Instances: %2 · Ports connected to design signals: %3<br>"
                   "Internal paths and crossings through these black boxes were not checked.</p>")
                    .arg(coverage.instancesByModule.size()).arg(coverage.instances).arg(coverage.connectedPorts);
    }
    if (const auto count = skippedConnectionView_->blackBoxConnectionCount())
        html += tr("<p><a href=\"opencdc-black-box-outputs:skipped\">Review skipped connections from black-box outputs (%1)</a></p>")
                    .arg(count);
    if (const auto count = skippedConnectionView_->incompleteBlackBoxEvidenceCount())
        html += tr("<p><a href=\"opencdc-black-box-outputs:incomplete\">"
                   "Review incomplete black-box driver evidence (%1)</a></p>").arg(count);
    lastAcceptance_ = engine::evaluateAcceptance(result);
    const auto& acceptance = lastAcceptance_;
    strictStatus_->setText(acceptance.passed() ? tr("Strict CDC passed") : tr("Strict CDC blocked"));
    html += tr("<h3>Strict CDC</h3><p><b>%1</b> &middot; Policy version %2</p>")
                .arg(acceptance.passed() ? tr("Passed") : tr("Blocked"))
                .arg(engine::AcceptanceResult::policyVersion);
    if (!acceptance.passed()) {
        html += "<table border='1' cellspacing='0' cellpadding='3'><tr><th>" + tr("Blocker code") + "</th><th>" +
                tr("Count") + "</th><th>" + tr("Reason") + "</th><th>" + tr("Details") + "</th></tr>";
        for (const auto& finding : acceptance.blockers) {
            const QString code = qs(std::string(finding.code)).toHtmlEscaped();
            html += "<tr><td>" + code + "</td><td>" + QString::number(finding.count) + "</td><td>" +
                    qs(std::string(finding.message)).toHtmlEscaped() + "</td><td>";
            QString action;
            if (finding.matchesDiagnostic)
                action = tr("View messages");
            else if (finding.matchesPath)
                action = tr("View paths");
            else if (finding.matchesOutput)
                action = tr("View outputs");
            using Section = engine::AcceptanceFinding::Section;
            switch (finding.section) {
                case Section::IncompleteStages: action = tr("View stage"); break;
                case Section::UnsupportedRtl: action = tr("View RTL details"); break;
                case Section::UnresolvedRegisters: action = tr("View registers"); break;
                case Section::SkippedSources:
                case Section::SkippedDestinations:
                case Section::SkippedOutputs: action = tr("View skipped connections"); break;
                case Section::LoopCuts: action = tr("View loop cuts"); break;
                case Section::None: break;
            }
            if (!action.isEmpty())
                html += "<a href=\"opencdc-blocker:" + code + "\">" + action + "</a>";
            html += "</td></tr>";
        }
        html += "</table>";
    }
    html += "<h3>" + tr("Analysis stages") + "</h3>";
    html += "<table border='1' cellspacing='0' cellpadding='3'><tr><th>" + tr("Stage") + "</th><th>" +
            tr("Status") + "</th><th>" + tr("Detail") + "</th></tr>";
    bool linkedIncomplete = false;
    for (const auto& s : result.stages) {
        html += "<tr><td>";
        if (!linkedIncomplete && s.status != engine::StageStatus::Completed) {
            html += "<a name=\"first-incomplete-stage\"></a>";
            linkedIncomplete = true;
        }
        html += qs(s.name).toHtmlEscaped() + "</td><td>" + qs(std::string(engine::toString(s.status))) +
                "</td><td>" + qs(s.detail).toHtmlEscaped() + "</td></tr>";
    }
    html += "</table>";
    if (result.design) {
        const auto st = result.design->stats();
        html += tr("<h3>RTL extraction</h3><p>%1 module bodies, %2 instances, %3 registers (%4 bits), "
                   "%5 latches, %6 combinational cells.</p>")
                    .arg(st.uniqueBodies)
                    .arg(st.instances)
                    .arg(st.registers)
                    .arg(st.registerBits)
                    .arg(st.latches)
                    .arg(st.cells);
        if (result.design->unsupported.empty())
            html += "<p>" + tr("All constructs were modelled; nothing was left unanalyzed.") + "</p>";
#if !defined(__APPLE__)
        else
            html += unsupportedHeading(result.design->unsupported.size()) + unsupportedTable(result.design->unsupported);
#endif
    }
#if defined(__APPLE__)
    reportBeforeUnsupported_ = std::exchange(html, QString{});
#endif
    if (result.cdc) {
        const auto& st = result.cdc->stats;
#if !defined(__APPLE__)
        const auto& cuts = result.cdc->combinationalLoopCuts;
        if (result.view && !cuts.empty()) {
            constexpr std::size_t limit = 500;
            html += QStringLiteral("<h3><a name=\"loop-cuts\"></a>") + tr("Combinational loop cuts") + "</h3>";
            if (cuts.size() > limit)
                html += "<p>" + tr("Showing %1 of %2 cuts. JSON includes the full list.")
                                   .arg(limit).arg(cuts.size()) + "</p>";
            html += loopCutTable(result, 0, std::min(limit, cuts.size()));
        }
#endif
        html += tr("<h3>CDC analysis</h3><p>%1 crossing path(s): %2 synchronized, %3 unsynchronized; %4 "
                   "synchronizer structure(s), %5 reset synchronizer(s), %6 reconvergence point(s); %7 path(s) "
                   "between clocks with an unknown relation.</p>")
                    .arg(st.paths)
                    .arg(st.synchronized)
                    .arg(st.unsynchronized)
                    .arg(result.cdc->structures.size())
                    .arg(st.resetSynchronizers)
                    .arg(st.reconvergencePoints)
                    .arg(st.unknownRelation);
        html += "<p>" + tr("Paths by review status: %1 violation, %2 potential risk, %3 needs review, %4 safe.")
                            .arg(result.pathsWithReviewStatus(cdc::AnalysisStatus::Violation))
                            .arg(result.pathsWithReviewStatus(cdc::AnalysisStatus::PotentialRisk))
                            .arg(result.pathsWithReviewStatus(cdc::AnalysisStatus::NeedsReview))
                            .arg(result.pathsWithReviewStatus(cdc::AnalysisStatus::Safe)) +
                "</p>";
        html += "<table border='1' cellspacing='0' cellpadding='3'><tr><th>" + tr("Rule") + "</th><th>" +
                tr("Hits") + "</th></tr>";
#if defined(__APPLE__)
        const auto& ruleHits = reportRuleHits_;
#else
        const auto ruleHits = rules::countHits(*result.cdc);
#endif
        for (const auto& [id, n] : ruleHits) {
            auto count = QString::number(n);
            const auto rule = qs(id).toHtmlEscaped();
#if defined(__APPLE__)
            count = QStringLiteral("<a href=\"opencdc-rule:%1\">%2</a>").arg(rule, count);
#endif
            html += "<tr><td>" + rule + "</td><td>" + count + "</td></tr>";
        }
        html += "</table>";
#if defined(__APPLE__)
        reportBeforeClockPairs_ = std::exchange(html, QString{});
#else
        const auto pairs = engine::summarizeClockPairsForReview(result);
        if (!pairs.empty())
            html += "<p><b>" + tr("Crossings by clock pair") + "</b></p>" + clockPairTable(pairs);
#endif
        const auto& structures = result.cdc->structures;
        constexpr std::size_t kStructureSummaryThreshold = 300;
        if (!structures.empty()) {
#if defined(__APPLE__)
            reportStructureHeading_ = QStringLiteral("<p><a name=\"structures\"></a><b>") +
                                      tr("Synchronizer structures") + "</b></p>";
            if (structures.size() > kStructureSummaryThreshold)
                reportStructureHeading_ += structureCountsTable(structures);
#else
            html += "<p><b>" + tr("Synchronizer structures") + "</b>";
            if (structures.size() > kStructureSummaryThreshold)
                html += " (" + tr("%1 in total; the path table lists them per path").arg(structures.size()) +
                        ")</p>" + structureCountsTable(structures);
            else
                html += "</p>" + structureTable(structures);
#endif
        }
        html += "<p>" +
                tr("Not checked: %1 source(s) without a clock domain (inputs need set_input_delay -clock).")
                    .arg(st.excludedNoDomainSources) +
                "</p>";
    }
    html += "<p><i>" + tr("The full report with path details and schematics: File > Export HTML Report; tables: "
                          "File > Export CSV.");
#if defined(__APPLE__)
    html += " " + tr("Export structured evidence with File > Export JSON Report.");
#endif
    html += "</i></p>";
#if defined(__APPLE__)
    reportAfterStructures_ = std::move(html);
    showPagedReport();
#else
    reportView_->setHtml(html);
#endif

#if defined(__APPLE__)
    if (!result.cdc) {
        const auto firstError = std::ranges::find_if(result.diagnostics, &Diagnostic::isError);
        if (firstError == result.diagnostics.end()) {
            statusLabel_->setText(tr("Analysis stopped before CDC. See Report for the analysis stages."));
        } else {
            const auto errors = result.count(Severity::Error) + result.count(Severity::Fatal);
            statusLabel_->setText(tr("Analysis stopped before CDC. Errors: %1. See Messages.").arg(errors));
            const auto sourceRow = static_cast<int>(firstError - result.diagnostics.begin());
            const auto index = messageModel_->indexForSourceRow(sourceRow, 0);
            if (index.isValid())
                revealMessage(index);
            else
                showAnalysisErrors();
        }
        return;
    }
#endif
    const auto errors = result.count(Severity::Error) + result.count(Severity::Fatal);
    const auto violations = result.violations(Severity::Error) + result.violations(Severity::Warning);
    statusLabel_->setText(tr("Analysis finished: %1 error(s), %2 warning(s); %3 CDC path(s), %4 rule violation(s), "
                             "%5 potential risk(s), %6 need review")
                              .arg(errors)
                              .arg(result.count(Severity::Warning))
                              .arg(result.cdc ? result.cdc->paths.size() : 0)
                              .arg(violations)
                              .arg(result.pathsWithReviewStatus(cdc::AnalysisStatus::PotentialRisk))
                              .arg(result.pathsWithReviewStatus(cdc::AnalysisStatus::NeedsReview)));
    if (!keepReviewVisible) {
        if (violations > 0) {
            violationDock_->raise();
#if defined(__APPLE__)
            if (selectInitialViolation) {
                if (const auto hit = violationView_->currentHit())
                    pathView_->showPath(hit->first);
            }
#endif
        }
        else if (result.cdc && !result.cdc->paths.empty())
            pathDock_->raise();
        if (result.cdc && !result.cdc->paths.empty())
            schematicDock_->raise();
    }
}

#if defined(__APPLE__)
void MainWindow::showPagedReport(const QString& anchor) {
    QString html = reportBeforeUnsupported_;
    const auto appendPage = [&](std::size_t total, std::size_t page, const QString& heading,
                                const QString& scheme, const QString& range, const auto& table) {
        if (total == 0)
            return;
        const auto first = page * kReportPageRows;
        const auto count = std::min(kReportPageRows, total - first);
        const auto lastPage = (total - 1) / kReportPageRows;
        html += heading;
        if (lastPage != 0)
            html += reportPageLinks(scheme, range.arg(first + 1).arg(first + count).arg(total), page, lastPage);
        html += table(first, count);
    };

    const auto rtlCount = unsupportedCount(*lastResult_);
    appendPage(rtlCount, reportUnsupportedPage_, unsupportedHeading(rtlCount),
               QStringLiteral("opencdc-unsupported-page"), tr("Showing RTL entries %1–%2 of %3"),
               [&](std::size_t first, std::size_t count) {
                   return unsupportedTable(std::span{lastResult_->design->unsupported}.subspan(first, count), first);
               });
    appendPage(loopCutCount(*lastResult_), reportLoopCutPage_,
               QStringLiteral("<h3><a name=\"loop-cuts\"></a>") + tr("Combinational loop cuts") + "</h3>",
               QStringLiteral("opencdc-loop-cut-page"), tr("Showing loop cuts %1–%2 of %3"),
               [&](std::size_t first, std::size_t count) { return loopCutTable(*lastResult_, first, count); });
    html += reportBeforeClockPairs_;
    appendPage(reportClockPairs_.size(), reportClockPairPage_,
               QStringLiteral("<p><a name=\"clock-pairs\"></a><b>") + tr("Crossings by clock pair") + "</b></p>",
               QStringLiteral("opencdc-clock-pair-page"), tr("Showing clock pairs %1–%2 of %3"),
               [&](std::size_t first, std::size_t count) {
                   return clockPairTable(std::span{reportClockPairs_}.subspan(first, count), first);
               });
    appendPage(structureCount(*lastResult_), reportStructurePage_, reportStructureHeading_,
               QStringLiteral("opencdc-structure-page"), tr("Showing synchronizer structures %1–%2 of %3"),
               [&](std::size_t first, std::size_t count) {
                   return structureTable(std::span{lastResult_->cdc->structures}.subspan(first, count), first);
               });
    reportView_->setHtml(html + reportAfterStructures_);
    if (!anchor.isEmpty())
        reportView_->scrollToAnchor(anchor);
}
#endif

void MainWindow::showProjectError(const Diagnostic& diagnostic, const QString& status) {
    filterMessages(nullptr);
#if defined(__APPLE__)
    resetMessageSearch();
#endif
    messageModel_->append(diagnostic);
    statusLabel_->setText(status);
    revealMessage(messageModel_->index(messageModel_->rowCount() - 1, 0));
}

void MainWindow::revealMessage(const QModelIndex& index) {
    messagesDock_->show();
    messagesDock_->raise();
    messageTable_->setCurrentIndex(index);
}

void MainWindow::filterMessages(engine::AcceptanceFinding::DiagnosticMatcher matches) {
    const auto previous = messageTable_->currentIndex();
    auto sourceRow = messageModel_->sourceRow(previous.row());
    auto sourceColumn = previous.column();
#if defined(__APPLE__)
    if (matches && !messageReviewSelection_ && messageModel_->hasSearch())
        messageReviewSelection_.emplace(sourceRow, sourceColumn);
    if (!matches && messageReviewSelection_) {
        sourceRow = messageReviewSelection_->first;
        sourceColumn = messageReviewSelection_->second;
    }
    setMessageReviewActive(matches != nullptr);
#else
    messageFilterClear_->setVisible(matches != nullptr);
#endif
    messageModel_->setFilter(matches);
    if (!matches && sourceRow >= 0)
#if defined(__APPLE__)
        messageTable_->setCurrentIndex(messageModel_->indexForSourceRow(sourceRow, sourceColumn));
#else
        messageTable_->setCurrentIndex(messageModel_->index(sourceRow, sourceColumn));
#endif
    if (matches && messageModel_->rowCount() > 0) {
        messagesDock_->show();
        messagesDock_->raise();
        const auto first = messageModel_->index(0, 0);
        messageTable_->setCurrentIndex(first);
        messageTable_->scrollTo(first);
        messageTable_->setFocus();
    }
}

#if defined(__APPLE__)
void MainWindow::showAnalysisErrors() {
    filterMessages([](const Diagnostic& diagnostic) { return diagnostic.isError(); });
    messageReviewLabel_->setText(tr("Analysis errors (%1)").arg(messageModel_->rowCount()));
}

void MainWindow::applyMessageSearch() {
    const auto current = messageTable_->currentIndex();
    const auto source = messageModel_->sourceRow(current.row());
    const auto column = current.column();
    const auto severity = messageSeverity_->currentData();
    messageModel_->setSearch(messageSearch_->text(),
                             severity.isValid() ? std::optional{static_cast<Severity>(severity.toInt())} : std::nullopt);
    messageTable_->setCurrentIndex(messageModel_->indexForSourceRow(source, column));
}

void MainWindow::resetMessageSearch() {
    const QSignalBlocker searchSignals(messageSearch_);
    const QSignalBlocker severitySignals(messageSeverity_);
    messageSearch_->clear();
    messageSeverity_->setCurrentIndex(0);
    messageModel_->setSearch({}, std::nullopt);
}

void MainWindow::setMessageReviewActive(bool active) {
    if (!active)
        messageReviewSelection_.reset();
    messageSearch_->setVisible(!active);
    messageSeverity_->setVisible(!active);
    messageReviewLabel_->setText(tr("Strict CDC messages"));
    messageReviewLabel_->setVisible(active);
    messageFilterClear_->setText(messageReviewSelection_ ? tr("Back to message filters") : tr("Show all messages"));
    messageFilterClear_->setVisible(active);
}
#endif

bool MainWindow::jumpToItemLocation(const QTreeWidgetItem* item) {
    if (!item)
        return false;
    const QString file = item->data(0, kFileRole).toString();
    if (file.isEmpty())
        return false;
    return sourceViewer_->showLocation(file, item->data(0, kLineRole).toInt());
}

bool MainWindow::jumpToItemLocation(const QModelIndex& index) {
    if (!index.isValid())
        return false;
    const QString file = index.data(HierarchyModel::FileRole).toString();
    return !file.isEmpty() && sourceViewer_->showLocation(file, index.data(HierarchyModel::LineRole).toInt());
}

void MainWindow::updateActions() {
    const bool running = controller_->isRunning();
    const bool busy = isBusy();
    openAction_->setEnabled(!busy);
#if defined(__APPLE__)
    openProjectFolderAction_->setEnabled(!busy);
    const bool canRecoverFolder = running && !closeAfterWork_ && !controller_->isCancellationRequested() &&
                                  loadingProjectRequest_ && !waitingProjectInput_.isEmpty() &&
                                  loadingProjectRequest_->generation == projectLoadGeneration_;
    recoverProjectFolderButton_->setVisible(canRecoverFolder);
    recoverProjectFolderButton_->setEnabled(canRecoverFolder);
    scheduleProjectFolderRecovery();
#endif
    newProjectAction_->setEnabled(!busy);
    openGowinNetlistAction_->setEnabled(!busy);
    if (recentProjectsMenu_)
        recentProjectsMenu_->setEnabled(!busy && !recentProjectsMenu_->isEmpty());
    runAction_->setEnabled(project_.has_value() && !busy);
    editProjectAction_->setEnabled(project_.has_value() && !busy);
    saveProjectAsAction_->setEnabled(project_.has_value() && !busy);
#if defined(__APPLE__)
    cancelAction_->setEnabled(running && !closeAfterWork_ && !controller_->isCancellationRequested());
#else
    cancelAction_->setEnabled(running && !closeAfterWork_);
#endif
    strictStatus_->setVisible(lastResult_ != nullptr && !running);
    exportHtmlAction_->setEnabled(lastResult_ != nullptr && !busy);
    exportCsvAction_->setEnabled(lastResult_ != nullptr && !busy);
    exportSdcAction_->setEnabled(lastResult_ != nullptr && lastResult_->clocks != nullptr && !busy);
#if defined(__APPLE__)
    exportJsonAction_->setEnabled(lastResult_ != nullptr && !busy);
    recoverCsvAction_->setEnabled(reportExportDestination_.isEmpty());
    clockView_->setExportAllowed(!busy);
    schematicView_->setExportAllowed(!busy);
    violationView_->setWaiverEditingAllowed(!busy);
    outputView_->setWaiverEditingAllowed(!busy);
    waiverView_->setWaiverEditingAllowed(!busy);
    scheduleProjectDocument();
#endif
}

void MainWindow::onAbout() {
    QMessageBox::about(this, tr("About OpenCDC Analyzer"),
                       tr("<h3>OpenCDC Analyzer %1</h3>"
                          "<p>FPGA clock domain crossing static analysis.</p>"
                          "<p>Implemented: project loading, Verilog parsing and elaboration (slang), "
                          "RTL extraction (registers, resets, enables, latches), "
                          "SDC/XDC clock constraints, clock domain analysis, CDC paths, flop-chain, qualified-data, "
                          "toggle, Gray, handshake, asynchronous FIFO and reset synchronizers, reconvergence, "
                          "rules CDC-001..CDC-010. "
                          "CDC schematic with SVG/PNG export, waivers, HTML/CSV reports.</p>"
                          "<p>Uses Qt %2 (LGPLv3) and slang (MIT).</p>")
                           .arg(QString::fromLatin1(kVersionString), QString::fromLatin1(qVersion())));
}

} // namespace opencdc::gui
