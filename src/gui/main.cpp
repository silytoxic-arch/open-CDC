// opencdc-gui - Qt6 desktop front end of OpenCDC Analyzer.
//
//   opencdc-gui [project.ocdc.json]
//   opencdc-gui --smoke-test <project.ocdc.json>   (headless self-test, used by CTest)
//   opencdc-gui --edit-test <project.ocdc.json>    (headless project editing self-test)
//   opencdc-gui --waive-test <project.ocdc.json>   (headless waiver self-test, on a copy of the project)

#include "core/Version.h"
#include "engine/Acceptance.h"
#include "engine/FileList.h"
#include "gui/CdcViews.h"
#include "gui/ClockView.h"
#include "gui/MainWindow.h"
#include "gui/ProjectEditor.h"

#include <QDir>
#include "core/PathUtil.h"
#include "frontend/Frontend.h"
#include "gui/HierarchyModel.h"
#include "gui/MessageModel.h"
#include "gui/ReportExport.h"
#include "gui/SchematicView.h"
#include "gui/SourceViewer.h"
#include "gui/WaiverDialog.h"
#include "engine/WaiverFile.h"

#if defined(__APPLE__)
#    include <QAbstractProxyModel>
#    include "core/FilePairRecovery.h"
#    include "engine/Report.h"
#    include "engine/ResultJson.h"
#    include "gui/ClockTopology.h"
#    include <QByteArrayList>
#    include <QCheckBox>
#    include <QClipboard>
#    include <QCompleter>
#    include <QDialogButtonBox>
#    include <QDragEnterEvent>
#    include <QFileDialog>
#    include <QFileOpenEvent>
#    include <QGraphicsItem>
#    include <QGraphicsScene>
#    include <QPen>
#    include <QJsonArray>
#    include <QSortFilterProxyModel>
#    include <QJsonDocument>
#    include <QJsonObject>
#    include <QKeyEvent>
#    include <QInputMethodEvent>
#    include <QLabel>
#    include <QLineEdit>
#    include <QListView>
#    include <QMimeData>
#    include <QPainterPath>
#    include <QPlainTextEdit>
#    include <QProcess>
#    include <QSemaphore>
#    include <QStatusBar>
#    include <QTextDocument>
#    include <QTextDocumentFragment>
#    include <QTextTable>
#    include <QThreadPool>
#    include <QXmlStreamReader>
#    include <array>
#    include <csignal>
#    include <sys/resource.h>
#    include <sys/stat.h>
#    include <sys/xattr.h>
#    include <unistd.h>
#endif

#include <QApplication>
#include <QMessageBox>
#include <QAction>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMenu>
#include <QSaveFile>
#include <QScreen>
#include <QSettings>

#include <algorithm>
#include <compare>
#include <set>
#include <QPixmap>
#include <QTextBrowser>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QImage>
#include <QTreeWidget>
#include <QComboBox>
#include <QLineEdit>
#include <QCryptographicHash>
#include <QCommandLineParser>
#include <QDockWidget>
#include <QHeaderView>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextTable>
#include <QTimer>
#include <QToolButton>
#include <QToolBar>
#include <QTreeWidget>

#include <cstdio>

namespace {

using opencdc::gui::MainWindow;

int fail(const char* what) {
    std::fprintf(stderr, "GUI smoke test FAILED: %s\n", what);
    return 1;
}

#if defined(__APPLE__)
class DesktopApplication final : public QApplication {
public:
    using QApplication::QApplication;

    void setDocumentWindow(MainWindow& window) {
        window_ = &window;
        if (!pendingDocument_.isEmpty())
            window.queueProjectDocument(std::exchange(pendingDocument_, QString{}));
    }

protected:
    bool event(QEvent* event) override {
        if (event->type() == QEvent::FileOpen) {
            const auto& open = *static_cast<QFileOpenEvent*>(event);
            const auto url = open.url();
            const auto path = url.isLocalFile() ? url.toLocalFile() : url.isEmpty() ? open.file() : QString{};
            if (MainWindow::supportsProjectDocument(path)) {
                if (window_)
                    window_->queueProjectDocument(path);
                else
                    pendingDocument_ = path;
                return true;
            }
        }
        return QApplication::event(event);
    }

private:
    QPointer<MainWindow> window_;
    QString pendingDocument_;
};

QUrl pathClockLink(const QTextBrowser& details, const QString& role) {
    for (auto block = details.document()->begin(); block.isValid(); block = block.next())
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QUrl link(it.fragment().charFormat().anchorHref());
            if (link.scheme() == QStringLiteral("opencdc-clock") && link.fragment() == role)
                return link;
        }
    return {};
}

bool hasHighlightedFlow(const opencdc::gui::SchematicCanvas& canvas, std::size_t index, bool wholeRow = false) {
    const auto items = canvas.scene()->items();
    return std::ranges::any_of(items, [&](const QGraphicsItem* item) {
        const auto* row = qgraphicsitem_cast<const QGraphicsRectItem*>(item);
        const auto id = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
        if (!row || !id.isValid() || id.toULongLong() != index || row->pen().widthF() <= 1.5)
            return false;
        const auto viewport = canvas.viewport()->rect();
        const auto bounds = item->sceneBoundingRect();
        return wholeRow ? viewport.contains(canvas.mapFromScene(bounds).boundingRect())
                        : viewport.contains(canvas.mapFromScene(bounds.center()));
    });
}

bool chooseClockDiagramAction(opencdc::gui::ClockTopology& topology, opencdc::gui::SchematicCanvas& canvas,
                             std::size_t index, const QString& label, bool shouldOffer = true,
                             const std::function<void()>& beforeChoose = {}) {
    const auto items = canvas.scene()->items();
    const auto node = std::ranges::find_if(items, [&](const QGraphicsItem* item) {
        const auto id = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
        return id.isValid() && id.toULongLong() == index;
    });
    if (node == items.end())
        return false;
    const auto position = canvas.mapFromScene((*node)->sceneBoundingRect().center());
    if (!canvas.viewport()->rect().contains(position))
        return false;

    bool opened = false;
    bool offered = false;
    QTimer choose;
    QObject::connect(&choose, &QTimer::timeout, &topology, [&] {
        for (auto* menu : topology.findChildren<QMenu*>()) {
            if (!menu->isVisible())
                continue;
            opened = true;
            const auto actions = menu->actions();
            const auto action = std::ranges::find(actions, label, &QAction::text);
            offered = action != actions.end();
            if (offered && shouldOffer) {
                if (beforeChoose)
                    beforeChoose();
                menu->setActiveAction(*action);
                QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(menu, &enter);
            }
            menu->close();
        }
    });
    QTimer timeout;
    QObject::connect(&timeout, &QTimer::timeout, &topology, [&] {
        for (auto* menu : topology.findChildren<QMenu*>())
            menu->close();
    });
    choose.setSingleShot(true);
    timeout.setSingleShot(true);
    choose.start(0);
    timeout.start(2000);
    emit canvas.customContextMenuRequested(position);
    return opened && offered == shouldOffer;
}
#endif

int countModules(QTreeWidget* tree) {
    auto* root = tree->topLevelItem(0);
    if (!root)
        return 0;
    for (int i = 0; i < root->childCount(); ++i) {
        if (root->child(i)->text(0) == QObject::tr("Modules"))
            return root->child(i)->childCount();
    }
    return 0;
}

/// Items that show a clock (clock role set), at any depth.
int countClockItems(QTreeWidget* tree) {
    int count = 0;
    std::vector<QTreeWidgetItem*> work;
    for (int i = 0; i < tree->topLevelItemCount(); ++i)
        work.push_back(tree->topLevelItem(i));
    while (!work.empty()) {
        auto* it = work.back();
        work.pop_back();
        if (it->data(0, Qt::UserRole + 2).isValid())
            ++count;
        for (int c = 0; c < it->childCount(); ++c)
            work.push_back(it->child(c));
    }
    return count;
}

/// The paths checked one by one: all of them for small designs, an evenly
/// spread sample of large ones (each check redraws the whole UI state).
std::vector<const opencdc::cdc::CdcPath*> samplePaths(const opencdc::engine::AnalysisResult& result,
                                                      std::size_t limit = 400) {
    std::vector<const opencdc::cdc::CdcPath*> out;
    const auto& paths = result.cdc->paths;
    const std::size_t step = paths.size() <= limit ? 1 : (paths.size() + limit - 1) / limit;
    for (std::size_t i = 0; i < paths.size(); i += step)
        out.push_back(&paths[i]);
    return out;
}

/// Every hit is listed; filtering by a rule shows exactly that rule's hits.
bool checkWaiverView(MainWindow& window, const opencdc::engine::AnalysisResult& result);

/// Output Ports view: one row per output crossing, the waiver filter splits
/// waived and open ones, the waiver column and details match the record, and
/// a double-click opens the set_output_delay command.
bool checkOutputPorts(MainWindow& window, const opencdc::engine::AnalysisResult& result) {
    auto* view = window.outputView();
    const auto& outs = result.cdc->outputs;
    if (view->rowCount() != static_cast<int>(outs.size()))
        return false;
    const auto waived = std::ranges::count_if(outs, [](const auto& o) { return !o.waiver.empty(); });
    auto* f = view->waiverFilter();
    f->setCurrentIndex(f->findData(QStringLiteral("open")));
    const int open = view->visibleRows();
    f->setCurrentIndex(f->findData(QStringLiteral("waived")));
    const int closed = view->visibleRows();
    f->setCurrentIndex(0);
    if (open != static_cast<int>(outs.size() - static_cast<std::size_t>(waived)) || closed != waived ||
        view->visibleRows() != view->rowCount())
        return false;
    auto* table = view->table();
    const auto* model = table->model();
    for (int r = 0; r < view->rowCount(); ++r) {
        const auto& o = outs[static_cast<std::size_t>(r)];
        if (model->index(r, 7).data().toString() != QString::fromStdString(o.waiver) ||
            model->index(r, 3).data().toString() != QString::fromStdString(o.outClock))
            return false;
        const auto index = model->index(r, 0);
        table->setCurrentIndex(index);
        const QString details = view->details()->toPlainText();
        if (!details.contains(QString::fromStdString(o.outClock)) ||
            (!o.waiver.empty() && !details.contains(QStringLiteral("Waived by ") + QString::fromStdString(o.waiver))))
            return false;
        emit table->doubleClicked(index);
        if (window.sourceViewer()->highlightedLine() != static_cast<int>(o.loc.line) ||
            !QFileInfo(window.sourceViewer()->currentFile()).fileName().endsWith(
                QFileInfo(QString::fromStdString(o.loc.file)).fileName()))
            return false;
    }
    return true;
}

bool checkViolationFilter(MainWindow& window, const opencdc::engine::AnalysisResult& result) {
    auto* view = window.violationView();
    std::size_t total = 0;
    for (const auto& p : result.cdc->paths)
        total += p.hits.size();
    if (view->rowCount() != static_cast<int>(total))
        return false;
    auto* details = view->findChild<QTextBrowser*>();
    if (!details)
        return false;
    const auto selectedHitMatches = [&] {
        const auto selected = view->currentHit();
        if (!selected)
            return view->visibleRows() == 0 && !view->waiveButton()->isEnabled() &&
                   !view->waiveExceptionButton()->isEnabled() &&
                   (total == 0 || details->toPlainText().contains(QStringLiteral("No rule hits match")));
        const auto& path = result.cdc->paths.at(selected->first);
        const auto& hit = path.hits.at(selected->second);
        const bool open = hit.waiver.empty();
        return view->visibleRows() > 0 && details->toPlainText().contains(QString::fromStdString(hit.ruleId)) &&
               view->waiveButton()->isEnabled() == (open && path.fingerprintVerified) &&
               view->waiveExceptionButton()->isEnabled() == (open && !path.timingException.empty());
    };
    if (total > 0) {
        auto* table = view->table();
        const auto row = table->model()->index(table->model()->rowCount() - 1, 0);
        table->setCurrentIndex(row);
        const auto selected = view->currentHit();
        const int rule = view->ruleFilter()->findData(row.data());
        if (rule > 0) {
            view->ruleFilter()->setCurrentIndex(rule);
            if (view->currentHit() != selected)
                return (fail("a violation filter discarded a still-visible selection"), false);
            view->ruleFilter()->setCurrentIndex(0);
        }
    }
    for (int i = 1; i < view->ruleFilter()->count(); ++i) {
        view->ruleFilter()->setCurrentIndex(i);
        const QString rule = view->ruleFilter()->currentData().toString();
        std::size_t expected = 0;
        for (const auto& p : result.cdc->paths)
            for (const auto& h : p.hits)
                expected += QString::fromStdString(h.ruleId) == rule ? 1U : 0U;
        if (view->visibleRows() != static_cast<int>(expected))
            return false;
        if (!selectedHitMatches())
            return (fail("violation filtering left stale details or waiver controls"), false);
    }
    view->ruleFilter()->setCurrentIndex(0);
    // Waiver filter: "Waived" shows exactly the waived hits.
    auto* wf = view->waiverFilter();
    for (int i = 0; i < wf->count(); ++i)
        if (wf->itemData(i).toString() == QLatin1String("waived")) {
            wf->setCurrentIndex(i);
            const int visible = view->visibleRows();
            wf->setCurrentIndex(0);
            // (waivedHits() also counts waived output crossings: they are in the Output Ports view)
            std::size_t waivedPathHits = 0;
            for (const auto& p : result.cdc->paths)
                waivedPathHits += static_cast<std::size_t>(
                    std::ranges::count_if(p.hits, [](const auto& h) { return !h.waiver.empty(); }));
            if (visible != static_cast<int>(waivedPathHits))
                return false;
        }
    if (!selectedHitMatches())
        return (fail("clearing a violation filter did not restore visible hit controls"), false);
    if (total > 0)
        std::puts("Verified violation filters synchronize details and waiver controls");
    return true;
}

/// Every path's details render (with structure and reconvergence sections
/// where the analysis has them), and the synchronizer-type filter shows
/// exactly the paths of each type.
bool checkPathDetails(MainWindow& window, const opencdc::engine::AnalysisResult& result) {
    auto* view = window.pathView();
    bool checkedSource = false;
    for (const auto* pp : samplePaths(result)) {
        const auto& p = *pp;
        view->showPath(p.id);
        const QString html = view->details()->toHtml();
        if (!html.contains(QStringLiteral("Path #%1").arg(p.id)))
            return false;
        if (p.structure < result.cdc->structures.size() && !html.contains(QStringLiteral("S%1 ").arg(p.structure)))
            return false;
        if (!p.reconvergences.empty() && !html.contains(QStringLiteral("Reconverges at")))
            return false;
        if (p.groupSize > 1 && !html.contains(QStringLiteral("Grouped registers")))
            return false;
        if (const auto* output = result.cdc->observedOutputFor(p)) {
            const auto details = view->details()->toPlainText().simplified();
            const auto labelled = [&](const auto& port) {
                const auto label = opencdc::cdc::outputConnectionLabel(port.connection);
                return details.contains(QString::fromStdString(port.name).simplified() +
                                        QStringLiteral(" · ") + QString::fromUtf8(label));
            };
            if (!labelled(*output) || !std::ranges::all_of(output->otherOutputs, labelled))
                return (fail("output connection labels do not match the selected path"), false);
        }
#if defined(__APPLE__)
        if (pathClockLink(*view->details(), QStringLiteral("flow")).isEmpty() !=
            (p.reviewStatus() == opencdc::cdc::AnalysisStatus::Safe))
            return (fail("the Path Details flow link did not match its CDC status"), false);
        if (p.srcUnclocked && result.clocks && p.dstClock.clock.valid() &&
            (pathClockLink(*view->details(), QStringLiteral("capture")).isEmpty() ||
             !pathClockLink(*view->details(), QStringLiteral("launch")).isEmpty() ||
             !pathClockLink(*view->details(), QStringLiteral("relation")).isEmpty()))
            return (fail("an unclocked reset path did not keep just its capture-clock link"), false);
#endif
        if (checkedSource)
            continue;
        QList<QUrl> links;
        for (auto block = view->details()->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QUrl link(it.fragment().charFormat().anchorHref());
                if (link.scheme() == QStringLiteral("loc"))
                    links.append(link);
            }
        std::vector<const opencdc::SourceLocation*> locations{&p.srcLoc, &p.dstLoc};
        if (const auto* output = result.cdc->observedOutputFor(p)) {
            locations.push_back(&output->loc);
            for (const auto& port : output->otherOutputs)
                locations.push_back(&port.loc);
            const auto node = output->stages.back().node;
            if (node < result.cdc->nodes.size())
                locations.push_back(&result.cdc->nodes[node].loc);
        }
        for (const auto* location : locations) {
            if (location->file.empty())
                continue;
            const auto found = std::ranges::find_if(links, [&](const QUrl& link) {
                return link.path() == QString::number(location->line) &&
                       link.fragment(QUrl::FullyDecoded) == QString::fromStdString(location->file);
            });
            if (found == links.end())
                return (fail("path details omitted an exact source or output evidence link"), false);
            const QUrl link = *found;
            const auto file = QString::fromStdString(location->file);
            if (!location->line || !QFileInfo(file).isFile())
                continue;
            emit view->details()->anchorClicked(link);
            auto* source = window.sourceViewer();
            if (source->currentFile() != file || source->highlightedLine() != static_cast<int>(location->line))
                return (fail("path detail source link did not open its exact file and line"), false);
            checkedSource = true;
        }
    }
    auto* filter = view->syncFilter();
    for (int i = 1; i < filter->count(); ++i) {
        filter->setCurrentIndex(i);
        const QString type = filter->currentData().toString();
        int expected = 0;
        for (const auto& p : result.cdc->paths)
            expected += QString::fromUtf8(opencdc::cdc::toString(p.syncType).data()) == type ? 1 : 0;
        if (view->visibleRows() != expected)
            return false;
    }
    filter->setCurrentIndex(0);
    if (checkedSource) {
        const auto file = window.sourceViewer()->currentFile();
        const auto line = window.sourceViewer()->highlightedLine();
        emit view->details()->anchorClicked(QUrl(QStringLiteral("loc:invalid#not-a-source")));
        emit view->details()->anchorClicked(QUrl(QStringLiteral("loc:12")));
        if (window.sourceViewer()->currentFile() != file || window.sourceViewer()->highlightedLine() != line)
            return (fail("a malformed source link changed the current source"), false);
        std::puts("Verified CDC path detail source links open the exact file and line");
    }
    if (result.cdc->paths.size() > 1) {
        const auto related = result.cdc->paths.back().id;
        emit view->details()->anchorClicked(QUrl(QStringLiteral("path:%1").arg(related)));
        if (view->currentPath() != related)
            return (fail("a related path link did not select its crossing"), false);
        emit view->details()->anchorClicked(QUrl(QStringLiteral("path:invalid")));
        if (view->currentPath() != related)
            return (fail("a malformed path link changed the current crossing"), false);
    }
    return true;
}

/// The schematic follows the selected path and draws every node and edge of
/// the model; the hierarchy counts CDC paths per instance subtree and its
/// instance filter shows exactly those paths; the schematic exports as PNG.
bool checkSchematicAndHierarchy(MainWindow& window, const opencdc::engine::AnalysisResult& result) {
    auto* sv = window.schematicView();
    for (const auto* pp : samplePaths(result)) {
        const auto& p = *pp;
        window.pathView()->showPath(p.id);
        if (sv->currentPath() != p.id)
            return (fail("schematic does not follow the selected path"), false);
        const auto& s = sv->schematic();
        const auto real = std::ranges::count_if(s.nodes, [](const opencdc::schematic::Node& n) {
            return n.kind != opencdc::schematic::NodeKind::Dummy;
        });
        if (real < 2 || sv->drawnNodes() != static_cast<int>(real) ||
            sv->drawnEdges() != static_cast<int>(s.edges.size()) || !s.find(p.srcName) || !s.find(p.dstName))
            return (fail("schematic drawing does not match its model"), false);
    }
    if (!result.cdc->paths.empty()) {
        // Own directory per process: the GUI tests run in parallel.
        const QTemporaryDir dir;
        if (!dir.isValid())
            return (fail("could not create the schematic export directory"), false);
        auto* paths = window.pathView();
        const auto& last = result.cdc->paths.back();
        paths->showPath(last.id);
        paths->setTextFilter(QString::fromStdString(last.srcName));
        if (paths->currentPath() != last.id || sv->currentPath() != last.id)
            return (fail("filtering reset a path that remained visible"), false);

        const auto checkEmptySelection = [&] {
            const auto png = dir.filePath(QStringLiteral("filtered.png"));
            const auto svg = dir.filePath(QStringLiteral("filtered.svg"));
            if (sv->exportPng(png).isEmpty() || sv->exportSvg(svg).isEmpty() ||
                QFileInfo::exists(png) || QFileInfo::exists(svg))
                return (fail("a path filter with zero matches exported the previous schematic"), false);
            if (paths->visibleRows() != 0 || paths->table()->currentIndex().isValid() || paths->currentPath() ||
                sv->currentPath() || sv->drawnNodes() || sv->drawnEdges() ||
                !paths->details()->toPlainText().contains(QStringLiteral("No paths match")))
                return (fail("a path filter with zero matches kept a previous selection"), false);
            return true;
        };
        const auto checkRestoredSelection = [&] {
            const auto first = paths->table()->model()->index(0, 0);
            const auto id = first.data().toULongLong();
            return first.isValid() && paths->table()->currentIndex().row() == first.row() &&
                   paths->currentPath() == id && sv->currentPath() == id && sv->drawnNodes() > 0;
        };
        paths->setTextFilter(QStringLiteral("OPENCDC_ABSENT_PATH_FILTER_REGRESSION"));
        if (!checkEmptySelection())
            return false;
        paths->setTextFilter({});
        if (!checkRestoredSelection())
            return (fail("clearing a text filter did not restore selection and schematic"), false);
        paths->setBlockerFilter([](const opencdc::cdc::CdcPath&) { return false; });
        if (!checkEmptySelection())
            return false;
        paths->setBlockerFilter(nullptr);
        if (!checkRestoredSelection())
            return (fail("clearing a blocker filter did not restore selection and schematic"), false);
        std::puts("Verified empty path filters clear details and prevent stale schematic exports");

        const QString png = dir.filePath(QStringLiteral("schematic.png"));
        if (!sv->exportPng(png).isEmpty() || QImage(png).isNull())
            return (fail("schematic PNG export failed"), false);
        const QString svg = dir.filePath(QStringLiteral("schematic.svg"));
        if (!sv->exportSvg(svg).isEmpty() || QFileInfo(svg).size() < 200)
            return (fail("schematic SVG export failed"), false);
        const QString html = dir.filePath(QStringLiteral("report.html"));
        const QString sdc = dir.filePath(QStringLiteral("suggested.sdc"));
        if (!window.exportSuggestedSdc(sdc).isEmpty() || QFileInfo(sdc).size() < 100)
            return (fail("suggested constraints export failed"), false);
        if (!window.exportHtmlReport(html).isEmpty() || QFileInfo(html).size() < 2000 ||
            !window.exportCsv(dir.path()).isEmpty() ||
            !QFileInfo::exists(dir.filePath(QStringLiteral("violations.csv"))) ||
            !QFileInfo::exists(dir.filePath(QStringLiteral("waivers.csv"))) ||
            !QFileInfo::exists(dir.filePath(QStringLiteral("outputs.csv"))))
            return (fail("report export failed"), false);
    }
    const auto* model = window.hierarchyTree()->model();
    if (!result.elaboration || model->rowCount() != static_cast<int>(result.elaboration->topInstances.size()))
        return (fail("hierarchy roots do not match the elaboration result"), false);
    const auto top = model->index(0, 0);
    auto node = top;
    const auto* expected = &result.elaboration->topInstances.front();
    while (node.isValid()) {
        const int rows = model->rowCount(node);
        if (node.data().toString().toStdString() != expected->name ||
            node.siblingAtColumn(1).data().toString().toStdString() != expected->definition ||
            node.data(opencdc::gui::HierarchyModel::PathRole).toString().toStdString() != expected->hierPath ||
            rows != static_cast<int>(expected->children.size()))
            return (fail("a hierarchy row does not match its elaborated instance"), false);
        if (rows == 0)
            break;
        const auto first = model->index(0, 0, node);
        const auto last = model->index(rows - 1, 0, node);
        if (first.parent() != node || last.parent() != node ||
            first.data().toString().toStdString() != expected->children.front().name ||
            last.data().toString().toStdString() != expected->children.back().name)
            return (fail("hierarchy child order or parent linkage is wrong"), false);
        if (model->rowCount(first) == 0) {
            node = last;
            expected = &expected->children.back();
        }
        else {
            node = first;
            expected = &expected->children.front();
        }
    }
    // Compare the visible rows with the case-sensitive owners in the result.
    // A reset path may represent destination registers in several instances.
    const auto& cdc = *result.cdc;
    auto* view = window.pathView();
    const auto* table = view->table()->model();
    auto* clearInstance = view->findChild<QPushButton*>(QStringLiteral("clearPathInstance"));
    if (!clearInstance || !clearInstance->isHidden())
        return (fail("the instance filter should start cleared"), false);
    auto* pathsDock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    if (!pathsDock)
        return (fail("the CDC Paths panel is missing"), false);
    bool reopenedFromViolation = false;
    auto* hitTable = window.violationView()->table();
    const auto hitRow = hitTable->model()->index(0, 0);
    if (hitRow.isValid()) {
        hitTable->setCurrentIndex(hitRow);
        const auto hit = window.violationView()->currentHit();
        pathsDock->close();
        emit hitTable->doubleClicked(hitRow);
        if (!hit || pathsDock->isHidden() || view->currentPath() != hit->first)
            return (fail("activating a violation did not reopen the CDC Paths panel"), false);
        reopenedFromViolation = true;
    }
    for (const auto& path : cdc.paths) {
        if (path.groupMemberNodes.size() + 1 != path.groupSize)
            return (fail("a grouped reset is missing its destination indices"), false);
        for (std::size_t i = 1; i < path.groupMembers.size(); ++i)
            if (cdc.nodes.at(path.groupMemberNodes.at(i - 1)).name != path.groupMembers[i])
                return (fail("a grouped reset points to the wrong destination"), false);
    }
    bool checkedOutsideNavigation = false;
    bool reopenedFromInstance = false;
    std::vector<QModelIndex> items;
    for (int row = 0; row < model->rowCount() && row < 200; ++row)
        items.push_back(model->index(row, 0));
    for (std::size_t i = 0; i < items.size() && i < 200; ++i) {
        const auto item = items[i];
        const auto hier = item.data(opencdc::gui::HierarchyModel::PathRole).toString().toStdString();
        if (!result.design || !result.design->findInstance(hier))
            continue;
        const std::string prefix = hier + ".";
        const auto belongs = [&](std::size_t endpoint) {
            const auto instance = cdc.nodes.at(endpoint).first.inst;
            if (!instance.valid())
                return false;
            const auto& owner = result.design->instance(instance).hierPath;
            return owner == hier || owner.starts_with(prefix);
        };
        std::set<std::size_t> expectedPaths;
        std::optional<std::size_t> outsidePath;
        std::size_t expectedDestinations = 0;
        std::size_t expectedIssues = 0;
        for (const auto& path : cdc.paths) {
            const bool destination = belongs(path.dstRegister) ||
                                     std::ranges::any_of(path.groupMemberNodes, belongs);
            if (destination) {
                ++expectedDestinations;
                if (path.status == opencdc::cdc::AnalysisStatus::Violation ||
                    path.status == opencdc::cdc::AnalysisStatus::PotentialRisk)
                    ++expectedIssues;
            }
            if (destination || belongs(path.srcNode))
                expectedPaths.insert(path.id);
            else if (!outsidePath)
                outsidePath = path.id;
        }
        const auto destinations = item.siblingAtColumn(3).data().toULongLong();
        const auto issues = item.siblingAtColumn(4).data().toULongLong();
        if (destinations != expectedDestinations || issues != expectedIssues) {
            const auto message = "hierarchy counts for " + hier + " were " + std::to_string(destinations) + " paths, " +
                                 std::to_string(issues) + " issues; expected " + std::to_string(expectedDestinations) +
                                 " paths, " + std::to_string(expectedIssues) + " issues";
            return (fail(message.c_str()), false);
        }
        if (!reopenedFromInstance)
            pathsDock->close();
        if (!window.showInstancePaths(item) || pathsDock->isHidden() || clearInstance->isHidden())
            return (fail("instance navigation did not reopen the CDC Paths panel"), false);
        reopenedFromInstance = true;
        for (int row = 0; row < table->rowCount(); ++row) {
            const auto id = table->index(row, 0).data().toULongLong();
            if (expectedPaths.erase(id) != 1)
                return (fail(("instance filter includes an unrelated path for " + hier).c_str()), false);
        }
        if (!expectedPaths.empty())
            return (fail(("instance filter hides paths of " + hier).c_str()), false);
        if (table->rowCount() == 0 && (view->currentPath() || sv->currentPath()))
            return (fail("an empty instance scope retained a previous path"), false);
        if (!checkedOutsideNavigation && outsidePath) {
            const int scopedRows = view->visibleRows();
            view->setBlockerFilter([](const opencdc::cdc::CdcPath&) { return true; });
            if (!clearInstance->isHidden() || view->visibleRows() != view->rowCount())
                return (fail("the blocker filter did not supersede the instance scope"), false);
            view->setBlockerFilter(nullptr);
            if (clearInstance->isHidden() || view->visibleRows() != scopedRows)
                return (fail("clearing the blocker did not restore the instance scope"), false);
#if defined(__APPLE__)
            const auto scopedSelection = view->currentPath();
            auto* restore = view->findChild<QPushButton*>(QStringLiteral("restorePathFilters"));
            view->showPath(*outsidePath);
            if (!restore || restore->isHidden() || !clearInstance->isHidden() ||
                view->visibleRows() != 1 || view->currentPath() != outsidePath)
                return (fail("navigation did not isolate a path outside the instance filter"), false);
            restore->click();
            if (!restore->isHidden() || clearInstance->isHidden() || view->visibleRows() != scopedRows ||
                view->currentPath() != scopedSelection)
                return (fail("returning did not restore the instance filter and selection"), false);
#else
            view->showPath(*outsidePath);
            if (!clearInstance->isHidden() || view->visibleRows() != view->rowCount() ||
                view->currentPath() != outsidePath || !window.showInstancePaths(item))
                return (fail("navigation did not clear an incompatible instance filter"), false);
#endif
            checkedOutsideNavigation = true;
        }
        for (int row = 0; row < model->rowCount(item) && items.size() < 200; ++row)
            items.push_back(model->index(row, 0, item));
    }
    clearInstance->click();
    if (!clearInstance->isHidden() || view->visibleRows() != view->rowCount())
        return (fail("clearing the instance filter did not restore the full path table"), false);
    if (reopenedFromViolation && reopenedFromInstance)
        std::puts("Verified violation and hierarchy navigation reopen a hidden CDC Paths panel");
    return true;
}

/// Exercises the real GUI flow: open project -> background analysis ->
/// populate views -> jump to source. Exit code 0 means every check passed.
int runSmokeTest(MainWindow& window, const QString& project, const QString& screenshot, const QStringList& netlists) {
    if (!window.openProject(project, netlists))
        return fail("project could not be loaded");

    int exitCode = -1;
    QElapsedTimer clock;
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &window,
                     [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
                         const auto loadedMs = clock.elapsed(); // analysis + view population
                         exitCode = 0;
                         const auto* hierarchy = window.hierarchyTree()->model();
                         const auto top = hierarchy->index(0, 0);
                         if (!result || !result->elaboration) {
                             exitCode = fail("no elaboration result");
                         }
                         else if (!top.isValid() || result->elaboration->topInstances.empty()) {
                             exitCode = fail("hierarchy view is empty");
                         }
                         else if (hierarchy->rowCount(top) != static_cast<int>(result->elaboration->topInstances.front().children.size())) {
                             exitCode = fail("top-level children do not match the elaborated hierarchy");
                         }
                         else if (countModules(window.projectTree()) !=
                                  static_cast<int>(result->elaboration->definitions.size())) {
                             exitCode = fail("module list does not match the elaboration result");
                         }
                         else if (result->design && !top.siblingAtColumn(2).data().isValid()) {
                             exitCode = fail("register column is empty although the Design IR exists");
                         }
                         else if (result->clocks &&
                                  window.clockView()->matrix()->model()->rowCount() !=
                                      static_cast<int>(result->clocks->clocks.size())) {
                             exitCode = fail("clock relation matrix does not match the clock model");
                         }
                         else if (result->clocks && countClockItems(window.clockView()->tree()) !=
                                                        static_cast<int>(result->clocks->clocks.size())) {
                             exitCode = fail("clock tree does not show every clock exactly once");
                         }
                         else if (result->cdc && window.pathView()->rowCount() !=
                                                     static_cast<int>(result->cdc->paths.size())) {
                             exitCode = fail("CDC path table does not match the analysis result");
                         }
                         else if (result->cdc && !checkWaiverView(window, *result)) {
                             exitCode = fail("the Waivers view or its state filter does not match the result");
                         }
                         else if (result->cdc && !checkOutputPorts(window, *result)) {
                             exitCode = fail("output port table, its filter or its details do not match the result");
                         }
                         else if (result->cdc && !checkViolationFilter(window, *result)) {
                             exitCode = fail("rule violation table or its filter does not match the analysis result");
                         }
                         else if (result->cdc && !checkPathDetails(window, *result)) {
                             exitCode = fail("CDC path details or the synchronizer filter do not match the result");
                         }
                         else if (result->cdc && !checkSchematicAndHierarchy(window, *result)) {
                             exitCode = 1;
                         }
                         else if (window.messageTable()->model()->rowCount() !=
                                  static_cast<int>(result->diagnostics.size())) {
                             exitCode = fail("message view does not match diagnostics");
                         }
                         else {
                             // A flat design only has the root instance.
                             const auto inst = hierarchy->rowCount(top) ? hierarchy->index(0, 1, top) : top.siblingAtColumn(1);
                             if (!window.jumpToItemLocation(inst))
                                 exitCode = fail("jump to source failed");
                             else if (window.sourceViewer()->highlightedLine() !=
                                      inst.data(opencdc::gui::HierarchyModel::LineRole).toInt())
                                 exitCode = fail("source viewer highlighted the wrong line");
                         }
                         if (exitCode == 0) {
                             // every data column can be resized by dragging its divider
                             for (auto* h : window.findChildren<QHeaderView*>()) {
                                 if (h->orientation() != Qt::Horizontal)
                                     continue;
                                 for (int c = 0; c + 1 < h->count(); ++c)
                                     if (h->sectionResizeMode(c) != QHeaderView::Interactive) {
                                         exitCode = fail("a table column cannot be resized by dragging");
                                         break;
                                     }
                             }
                         }
                         if (exitCode == 0 && !screenshot.isEmpty()) {
                             for (const char* dock : {"designHierarchy", "cdcPaths", "cdcSchematic"})
                                 if (auto* d = window.findChild<QDockWidget*>(QString::fromLatin1(dock)))
                                     d->raise();
                             window.hierarchyTree()->expandAll();
                             // Show a protocol synchronizer in the details pane if there is one.
                             if (result->cdc)
                                 for (const auto type : {opencdc::cdc::SyncType::AsyncFifo,
                                                         opencdc::cdc::SyncType::Handshake})
                                     if (auto it = std::ranges::find(result->cdc->paths, type,
                                                                     &opencdc::cdc::CdcPath::syncType);
                                         it != result->cdc->paths.end()) {
                                         window.pathView()->showPath(it->id);
                                         break;
                                     }
                             window.resize(1600, 1150);
                             if (auto* paths = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths")))
                                 window.resizeDocks({paths}, {560}, Qt::Vertical);
                             if (auto* sch = window.findChild<QDockWidget*>(QStringLiteral("cdcSchematic"))) {
                                 window.resizeDocks({sch}, {900}, Qt::Horizontal);
                                 if (const auto selected = window.pathView()->currentPath())
                                     window.schematicView()->showPath(*selected);
                             }
                             window.show();
                             if (!window.grab().save(screenshot))
                                 exitCode = fail("could not save screenshot");
                         }
                         if (exitCode == 0) {
                             std::printf("GUI smoke test passed: %d top instance(s), %d module(s), "
                                         "%d message(s), %d CDC path(s), %d rule hit(s), %d output crossing(s), "
                                         "jumped to %s:%d; "
                                         "analysis and views ready in %lld ms\n",
                                         hierarchy->rowCount(),
                                         countModules(window.projectTree()), window.messageTable()->model()->rowCount(),
                                         window.pathView()->rowCount(),
                                         window.violationView()->rowCount(), window.outputView()->rowCount(),
                                         qPrintable(window.sourceViewer()->currentFile()),
                                         window.sourceViewer()->highlightedLine(),
                                         static_cast<long long>(loadedMs));
                         }
                         QApplication::exit(exitCode);
                     });

    QTimer::singleShot(0, &window, [&window, &clock] {
        clock.start();
        window.runAnalysis();
    });
    // Safety net: never hang CI.
    QTimer::singleShot(600000, &window, [] {
        std::fprintf(stderr, "GUI smoke test FAILED: timeout\n");
        QApplication::exit(1);
    });
    return QApplication::exec();
}

int runCancellationTest(MainWindow& window, const QString& project) {
    if (!window.openProject(project))
        return fail("cancellation test project could not be loaded");
    const QTemporaryDir sourceDirectory;
    if (!sourceDirectory.isValid())
        return fail("could not create the cancellation source fixture");
    const auto sourceFile = sourceDirectory.filePath(QStringLiteral("extra.v"));
    const QByteArray original = "// initial contents\nmodule opencdc_refresh_fixture; endmodule\n";
    const QByteArray changed = "// externally replaced\n// inserted line\nmodule opencdc_refresh_fixture; endmodule\n";
    const auto saveSource = [&](const QByteArray& contents) {
        QSaveFile file(sourceFile);
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
    };
    auto config = *window.project();
    config.sources.push_back(opencdc::fromUtf8(sourceFile.toStdString()));
    config.sourceLibraries.resize(config.sources.size());
    auto* source = window.sourceViewer();
    if (!saveSource(original) || !window.setProject(std::move(config)) || !source->showLocation(sourceFile, 2))
        return fail("could not display the cancellation source fixture");
    auto* controller = window.controller();
    auto* cancel = window.findChild<QAction*>(QStringLiteral("cancelAnalysis"));
    auto* strictStatus = window.findChild<QToolButton*>(QStringLiteral("strictCdcStatus"));
    auto* pathsDock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    if (!cancel || cancel->isEnabled() || !strictStatus || !strictStatus->isHidden() || !pathsDock)
        return fail("Cancel and Strict CDC status must reflect the initial idle state");
    pathsDock->close();

    enum class Run {
        InitialCancellation,
        Initial,
        Cancelling,
#if defined(__APPLE__)
        CancelBeforePublication,
#endif
        Retry,
        MissingSource
    };
#if defined(__APPLE__)
    Run run = Run::InitialCancellation;
    auto* status = window.findChild<QLabel*>(QStringLiteral("analysisStatus"));
    auto* notice = window.findChild<QLabel*>(QStringLiteral("previousAnalysisNotice"));
    if (!status || !notice || !notice->isHidden())
        return fail("the report showed provenance before any analysis");
    int cancellationRequests = 0;
#else
    Run run = Run::Initial;
#endif
    opencdc::gui::AnalysisController::ResultPtr published;
    QString publishedStatus;
    QObject observation;
    const auto startRun = [&] {
        window.runAnalysis();
#if defined(__APPLE__)
        if (run == Run::CancelBeforePublication) {
            // Hold the GUI event loop so the completed worker result cannot be delivered yet.
            if (!QThreadPool::globalInstance()->waitForDone(10000) || !controller->isRunning() || !cancel->isEnabled()) {
                QApplication::exit(fail("could not hold the worker's result before delivery"));
                return;
            }
            cancel->trigger();
        }
#endif
    };
#if defined(__APPLE__)
    QObject::connect(controller, &opencdc::gui::AnalysisController::cancellationRequested, &observation,
                     [&] { ++cancellationRequests; });
#endif
    QObject::connect(controller, &opencdc::gui::AnalysisController::started, &observation, [&] {
        if (!controller->isRunning() || !cancel->isEnabled() || !strictStatus->isHidden()) {
            QApplication::exit(fail("Cancel must be enabled and the Strict CDC status hidden during analysis"));
            return;
        }
#if defined(__APPLE__)
        if (published) {
            emit controller->progress(QStringLiteral("Test stage"), 0.1);
            if (window.lastResult() != published || notice->isHidden() ||
                !notice->text().contains(QString::fromStdString(published->startedAtUtc)) ||
                !notice->text().contains(QStringLiteral("analysis is running")) ||
                !status->text().contains(QStringLiteral("showing previous results"))) {
                const auto details = QStringLiteral("the running analysis did not identify its previous displayed result "
                                                    "(notice hidden=%1, expected time=%2, notice=%3, status=%4)")
                    .arg(notice->isHidden())
                    .arg(QString::fromStdString(published->startedAtUtc), notice->text(), status->text());
                QApplication::exit(fail(qPrintable(details)));
                return;
            }
        }
        else if (!notice->isHidden()) {
            QApplication::exit(fail("the first analysis claimed a previous report"));
            return;
        }
#endif
        if (run == Run::Cancelling || run == Run::InitialCancellation) {
            cancel->trigger();
#if defined(__APPLE__)
            if (cancel->isEnabled() || !controller->isCancellationRequested()) {
                QApplication::exit(fail("Cancel remained enabled while the worker was stopping"));
                return;
            }
            const auto requestCount = cancellationRequests;
            controller->cancel();
            emit controller->progress(QStringLiteral("Stale queued progress"), 0.9);
            if (cancellationRequests != requestCount || !status->text().startsWith(QStringLiteral("Cancelling")) ||
                (published && (notice->isHidden() ||
                               !notice->text().contains(QStringLiteral("Cancellation requested"))))) {
                QApplication::exit(fail("queued progress or a repeated request replaced the cancellation state"));
                return;
            }
#endif
        }
    });
    QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &observation,
                     [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
                         if (!result || controller->isRunning() || cancel->isEnabled() ||
                             strictStatus->isHidden() == static_cast<bool>(window.lastResult())) {
                             QApplication::exit(fail("analysis must return to idle after each run"));
                             return;
                         }
                         if (!pathsDock->isHidden()) {
                             QApplication::exit(fail("analysis reopened a manually hidden CDC Paths panel"));
                             return;
                         }
                         switch (run) {
                             case Run::InitialCancellation:
#if defined(__APPLE__)
                                 if (!result->wasCancelled() || window.lastResult() || !notice->isHidden() ||
                                     status->text() != QStringLiteral("Analysis cancelled. No results available.")) {
                                     QApplication::exit(fail("cancelling the first run implied that a result existed"));
                                     return;
                                 }
#endif
                                 run = Run::Initial;
                                 break;
                             case Run::Initial:
                                 if (!result->cdc || window.lastResult() != result) {
                                     QApplication::exit(fail("initial result was not published"));
                                     return;
                                 }
                                 if (source->highlightedLine() != 2 || source->toPlainText() != QString::fromUtf8(original) ||
                                     !saveSource(changed)) {
                                     QApplication::exit(fail("could not replace the source after the first run"));
                                     return;
                                 }
                                 published = result;
                                 publishedStatus = strictStatus->text();
                                 run = Run::Cancelling;
                                 break;
                             case Run::Cancelling:
#if defined(__APPLE__)
                             case Run::CancelBeforePublication:
#endif
                                 if (!result->wasCancelled() || result->cdc || window.lastResult() != published ||
                                     source->highlightedLine() != 2 ||
                                     source->toPlainText() != QString::fromUtf8(original)) {
#if defined(__APPLE__)
                                     if (run == Run::CancelBeforePublication) {
                                         QApplication::exit(fail("cancellation before publication replaced the previous complete result"));
                                         return;
                                     }
#endif
                                     QApplication::exit(fail("cancelled run replaced the previous complete result"));
                                     return;
                                 }
#if defined(__APPLE__)
                                 if (notice->isHidden() || !notice->text().contains(QString::fromStdString(published->startedAtUtc)) ||
                                     !notice->text().contains(QStringLiteral("analysis was cancelled")) ||
                                     status->text() != QStringLiteral("Analysis cancelled. Showing previous results.") ||
                                     strictStatus->text() != QStringLiteral("Previous ") + publishedStatus) {
                                     QApplication::exit(fail("a retained report or verdict appeared to be current after cancellation"));
                                     return;
                                 }
#else
                                 if (strictStatus->text() != publishedStatus) {
                                     QApplication::exit(fail("cancelling replaced the previous Strict CDC verdict"));
                                     return;
                                 }
#endif
#if defined(__APPLE__)
                                 run = run == Run::Cancelling ? Run::CancelBeforePublication : Run::Retry;
#else
                                 run = Run::Retry;
#endif
                                 break;
                             case Run::Retry:
                                 if (result->wasCancelled() || !result->cdc || result == published ||
                                     window.lastResult() != result) {
                                     QApplication::exit(fail("retry did not publish a new complete result"));
                                     return;
                                 }
#if defined(__APPLE__)
                                 if (!notice->isHidden() || strictStatus->text().startsWith(QStringLiteral("Previous ")) ||
                                     controller->isCancellationRequested() || cancellationRequests != 3) {
                                     QApplication::exit(fail("a completed retry retained previous or cancelling state"));
                                     return;
                                 }
#endif
                                 if (source->currentFile() != sourceFile ||
                                     source->toPlainText() != QString::fromUtf8(changed) || source->highlightedLine() != 0) {
                                     QApplication::exit(fail("completed analysis left the pre-analysis text in the source viewer"));
                                     return;
                                 }
                                 if (!source->showLocation(sourceFile, 3) || source->highlightedLine() != 3 ||
                                     !QFile::remove(sourceFile)) {
                                     QApplication::exit(fail("could not jump into or remove the refreshed source"));
                                     return;
                                 }
                                 published = result;
                                 run = Run::MissingSource;
                                 break;
                             case Run::MissingSource:
                                 if (result->wasCancelled() || window.lastResult() != result ||
                                     !source->currentFile().isEmpty() || source->highlightedLine() != 0 ||
                                     !source->toPlainText().contains(sourceFile) ||
                                     source->toPlainText().contains(QStringLiteral("module opencdc_refresh_fixture"))) {
                                     QApplication::exit(fail("a missing source was still displayed after analysis"));
                                     return;
                                 }
                                 if (!saveSource(changed) || !source->showLocation(sourceFile, 3) ||
                                     source->highlightedLine() != 3 || source->toPlainText() != QString::fromUtf8(changed)) {
                                     QApplication::exit(fail("source navigation could not reopen the restored file"));
                                     return;
                                 }
                                 std::puts("Verified completed analysis refreshes replaced or missing source files");
#if defined(__APPLE__)
                                 std::puts("Verified cancellation state and provenance of retained analysis results");
#endif
                                 QApplication::exit(0);
                                 return;
                         }
                         QTimer::singleShot(0, &observation, startRun);
                     });
    QTimer::singleShot(0, &observation, startRun);
    QTimer::singleShot(20000, &observation, [] { QApplication::exit(fail("cancellation test timed out")); });
    return QApplication::exec();
}

#if defined(__APPLE__)
int runReadOnlyReviewTest(MainWindow& window, const QString& fixtures) {
    QTemporaryDir output;
    if (!output.isValid())
        return fail("could not create a temporary report directory");
    auto* controller = window.controller();
    auto* violations = window.violationView();
    auto* outputs = window.outputView();
    auto* waivers = window.waiverView();
    auto* schematic = window.schematicView();
    const auto run = [&] {
        QEventLoop analysis;
        opencdc::gui::AnalysisController::ResultPtr result;
        QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &analysis, [&](auto delivered) {
            result = std::move(delivered);
            analysis.quit();
        });
        QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
        window.runAnalysis();
        analysis.exec();
        return result;
    };
    window.show();
    for (const bool rules : {true, false}) {
        const auto name = rules ? QStringLiteral("compound_waiver_setup") : QStringLiteral("timed_output_mixed");
        if (!window.openProject(QDir(fixtures).filePath(name + ".ocdc.json")))
            return fail("could not open the read-only review fixture");
        const auto* ruleDetails = violations->findChild<QTextBrowser*>();
        if (!ruleDetails)
            return fail("could not find the rule details pane");
        const auto emptyRuleDetails = ruleDetails->toPlainText();
        bool keptEmptyRuleDetails = false;
        QObject firstRun;
        QObject::connect(controller, &opencdc::gui::AnalysisController::started, &firstRun, [&] {
            keptEmptyRuleDetails = ruleDetails->toPlainText() == emptyRuleDetails;
        }, Qt::SingleShotConnection);
        const auto previous = run();
        if (!previous || !previous->cdc || window.lastResult() != previous)
            return fail("could not publish the first review result");
        if (!keptEmptyRuleDetails)
            return fail("starting the first analysis changed the empty rule details");
        if (rules) {
            if (!violations->currentHit() || !violations->waiveButton()->isEnabled() ||
                !violations->waiveExceptionButton()->isEnabled() || waivers->currentId().isEmpty() ||
                !waivers->editButton()->isEnabled() || !waivers->removeButton()->isEnabled() ||
                !schematic->currentPath())
                return fail("the rule fixture lacks an eligible hit, waiver or schematic");
        }
        else if (!outputs->currentOutput() || !outputs->waiveButton()->isEnabled()) {
            return fail("the output fixture lacks an eligible crossing");
        }

        const auto area = output.filePath(name);
        if (!QDir().mkpath(area))
            return fail("could not prepare a report subdirectory");
        const auto target = [area](const QString& name) { return QDir(area).filePath(name); };
        bool checked = false;
        QObject observation;
        QObject::connect(controller, &opencdc::gui::AnalysisController::started, &observation, [&] {
            const auto html = target(QStringLiteral("blocked.html"));
            if (window.exportHtmlReport(html).isEmpty() || QFileInfo::exists(html)) {
                fail("the previous HTML report could still be written during analysis");
                controller->cancel();
                return;
            }
            const auto csv = target(QStringLiteral("paths.csv"));
            const auto sdc = target(QStringLiteral("blocked.sdc"));
            const auto png = target(QStringLiteral("blocked.png"));
            const auto svg = target(QStringLiteral("blocked.svg"));
            if (window.exportCsv(area).isEmpty() || window.exportSuggestedSdc(sdc).isEmpty() ||
                (rules && (schematic->exportPng(png).isEmpty() || schematic->exportSvg(svg).isEmpty())) ||
                QFileInfo::exists(csv) || QFileInfo::exists(sdc) || QFileInfo::exists(png) || QFileInfo::exists(svg)) {
                fail("a previous report or schematic was written during analysis");
                controller->cancel();
                return;
            }
            if (rules) {
                auto* pngButton = schematic->findChild<QToolButton*>(QStringLiteral("exportSchematicPng"));
                auto* svgButton = schematic->findChild<QToolButton*>(QStringLiteral("exportSchematicSvg"));
                violations->table()->setCurrentIndex({});
                violations->table()->setCurrentIndex(violations->table()->model()->index(0, 0));
                waivers->stateFilter()->setCurrentIndex(waivers->stateFilter()->findData(QStringLiteral("expired")));
                waivers->stateFilter()->setCurrentIndex(0);
                window.pathView()->setTextFilter(QStringLiteral("absent review pause filter"));
                window.pathView()->setTextFilter({});
                const auto hit = violations->currentHit();
                if (!hit || waivers->currentId().isEmpty() || !schematic->currentPath() ||
                    !pngButton || !svgButton || pngButton->isEnabled() || svgButton->isEnabled() ||
                    violations->waiveButton()->isEnabled() || violations->waiveExceptionButton()->isEnabled() ||
                    waivers->editButton()->isEnabled() || waivers->removeButton()->isEnabled() ||
                    window.waiverDialogForHit(hit->first, hit->second) ||
                    window.waiverDialogForException(hit->first, hit->second) ||
                    window.waiverDialogForEdit(waivers->currentId())) {
                    fail("review navigation re-enabled writes or stopped working during analysis");
                    controller->cancel();
                    return;
                }
            }
            else {
                auto* filter = outputs->waiverFilter();
                filter->setCurrentIndex(filter->findData(QStringLiteral("waived")));
                filter->setCurrentIndex(0);
                const auto crossing = outputs->currentOutput();
                if (!crossing || outputs->waiveButton()->isEnabled() || window.waiverDialogForOutput(*crossing)) {
                    fail("output navigation re-enabled waiver editing during analysis");
                    controller->cancel();
                    return;
                }
            }
            controller->cancel();
            if ((rules && (violations->waiveButton()->isEnabled() || waivers->editButton()->isEnabled())) ||
                (!rules && outputs->waiveButton()->isEnabled()) ||
                window.exportHtmlReport(html).isEmpty() || QFileInfo::exists(html)) {
                fail("cancelling permitted a write before the worker stopped");
                return;
            }
            checked = true;
        });
        const auto cancelled = run();
        if (!checked || !cancelled || !cancelled->wasCancelled() || window.lastResult() != previous)
            return fail("cancelling the read-only review did not preserve its previous result");
        if ((rules && (!violations->waiveButton()->isEnabled() || !violations->waiveExceptionButton()->isEnabled() ||
                       !waivers->editButton()->isEnabled() || !waivers->removeButton()->isEnabled() ||
                       !schematic->exportPng(target(QStringLiteral("restored.png"))).isEmpty() ||
                       !schematic->exportSvg(target(QStringLiteral("restored.svg"))).isEmpty())) ||
            (!rules && !outputs->waiveButton()->isEnabled()) ||
            !window.exportHtmlReport(target(QStringLiteral("restored.html"))).isEmpty() ||
            !window.exportCsv(area).isEmpty() ||
            !window.exportSuggestedSdc(target(QStringLiteral("restored.sdc"))).isEmpty())
            return fail("the completed cancellation did not restore eligible review actions");
    }
    std::puts("Verified retained results remain browsable with exports and waiver edits paused during analysis");
    return 0;
}

int runWaiverTableTest(const QString& requested) {
    using namespace opencdc;
    bool ok = false;
    const int count = requested.toInt(&ok);
    if (!ok || count < 8 || count > 100000)
        return fail("specify a waiver-table size from 8 to 100000");
    auto result = std::make_shared<engine::AnalysisResult>();
    auto cdcResult = std::make_shared<cdc::CdcResult>();
    cdcResult->waivers.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const auto suffix = std::to_string(i);
        cdc::WaiverRecord waiver;
        waiver.id = "W-" + suffix;
        waiver.rule = "CDC-001";
        waiver.fingerprint = "fingerprint-" + suffix;
        waiver.source = "top.source_" + suffix;
        waiver.reason = "Reviewed crossing " + suffix;
        waiver.author = "test author";
        waiver.loc = {"waivers.json", static_cast<std::uint32_t>(i + 1), 1};
        if (i % 4 == 1)
            waiver.expired = true;
        if (i % 4 >= 2)
            waiver.uses = 2;
        if (i % 4 == 2) {
            waiver.expires = "2030-01-01";
            waiver.expiresInDays = 0;
        }
        cdcResult->waivers.push_back(std::move(waiver));
    }
    auto& last = cdcResult->waivers.back();
    last.uses = 2;
    last.expired = false;
    last.expiresInDays = -1;
    result->cdc = cdcResult;

    gui::WaiverView view;
    QElapsedTimer timer;
    timer.start();
    view.setResult(result);
    std::printf("Waivers setup for %d records: %.3f ms\n", count, static_cast<double>(timer.nsecsElapsed()) / 1e6);
    QTableView* table = view.table();
    if (view.rowCount() != count || view.visibleRows() != count || view.currentId() != QStringLiteral("W-0") ||
        !view.editButton()->isEnabled() || !view.removeButton()->isEnabled())
        return fail("the waiver table did not select its first record");
    if (qobject_cast<QTableWidget*>(table))
        return fail("the waiver table still stores a Qt item for each cell");

    const auto* model = table->model();
    const auto lastId = QString::fromStdString(last.id);
    if (!view.selectWaiver(lastId))
        return fail("the waiver table could not select the last record");
    auto* filter = view.stateFilter();
    const auto setFilter = [filter](const QString& state) { filter->setCurrentIndex(filter->findData(state)); };
    setFilter(QStringLiteral("active"));
    const auto activeIndex = table->currentIndex();
    if (view.currentId() != lastId || view.selectWaiver(QStringLiteral("W-1")) ||
        activeIndex.siblingAtColumn(4).data().toString() !=
            QStringLiteral("fingerprint %1; source %2").arg(QString::fromStdString(last.fingerprint),
                                                           QString::fromStdString(last.source)) ||
        activeIndex.siblingAtColumn(5).data().toString() != QString::fromStdString(last.reason))
        return fail("filtering did not retain the original waiver and its displayed fields");
    QString edited, removed, source;
    int line = 0;
    QObject::connect(&view, &gui::WaiverView::editRequested, &view, [&](const QString& id) { edited = id; });
    QObject::connect(&view, &gui::WaiverView::removeRequested, &view, [&](const QString& id) { removed = id; });
    QObject::connect(&view, &gui::WaiverView::locationActivated, &view,
                     [&](const QString& file, int row) { source = file; line = row; });
    view.editButton()->click();
    view.removeButton()->click();
    emit table->doubleClicked(activeIndex);
    if (edited != lastId || removed != lastId || source != QStringLiteral("waivers.json") || line != count)
        return fail("opening, editing or removing a filtered waiver targeted another record");

    view.setWaiverEditingAllowed(false);
    setFilter(QStringLiteral("expired"));
    if (view.currentId() != QStringLiteral("W-1") || view.editButton()->isEnabled() || view.removeButton()->isEnabled())
        return fail("a filtered waiver remained editable in read-only mode");
    setFilter(QStringLiteral("expiring"));
    if (view.currentId() != QStringLiteral("W-2") ||
        table->currentIndex().siblingAtColumn(7).data().toString() != QStringLiteral("2030-01-01 (today)"))
        return fail("the expiry filter lost the original waiver date");
    filter->setCurrentIndex(0);
    auto single = std::make_shared<engine::AnalysisResult>();
    auto singleCdc = std::make_shared<cdc::CdcResult>();
    singleCdc->waivers.push_back(last);
    single->cdc = singleCdc;
    const QPersistentModelIndex old(model->index(0, 0));
    view.setResult(single);
    view.setWaiverEditingAllowed(true);
    setFilter(QStringLiteral("unused"));
    if (old.isValid() || view.visibleRows() != 0 || !view.currentId().isEmpty() ||
        view.editButton()->isEnabled() || view.removeButton()->isEnabled())
        return fail("a replacement result or empty filter retained an actionable waiver");
    std::puts("Verified lazy waiver rows, status filters and operation identity");
    return 0;
}

int runOutputTableTest(const QString& requested) {
    using namespace opencdc;
    bool ok = false;
    const auto count = requested.toInt(&ok);
    if (!ok || count < 8 || count > 100000)
        return fail("specify an output-table size from 8 to 100000");
    auto result = std::make_shared<engine::AnalysisResult>();
    auto crossings = std::make_shared<cdc::CdcResult>();
    cdc::WaiverRecord waiver;
    waiver.id = "W-Existing";
    waiver.reason = "existing waiver reason";
    crossings->waivers.push_back(waiver);
    for (int i = 0; i < count; ++i) {
        const auto id = std::to_string(i);
        cdc::OutputCrossing output;
        output.ports = {"output_" + id};
        output.sources = {"launch_" + id};
        output.srcClock = "launch";
        output.outClock = "capture";
        output.relation = clock::ClockRelation::Asynchronous;
        output.loc = {"output.sdc", static_cast<std::uint32_t>(i + 1), 1};
        output.fingerprint = "fingerprint_" + id;
        output.fingerprintVerified = i % 5 != 0;
        if (i % 4 == 1)
            output.waiver = waiver.id;
        crossings->outputs.push_back(std::move(output));
    }
    crossings->outputs.back().waiver.clear();
    crossings->outputs.back().fingerprintVerified = true;
    result->cdc = crossings;

    gui::OutputPortView view;
    QElapsedTimer timer;
    timer.start();
    view.setResult(result);
    std::printf("Output Ports setup for %d crossings: %.3f ms\n", count,
                static_cast<double>(timer.nsecsElapsed()) / 1e6);
    QTableView* table = view.table();
    if (view.rowCount() != count || view.visibleRows() != count || view.currentOutput() != 0 ||
        view.waiveButton()->isEnabled())
        return fail("the initial output table or unverified waiver eligibility was incorrect");
    if (qobject_cast<QTableWidget*>(table))
        return fail("the output table still stores a Qt item for each cell");

    const auto* model = table->model();
    table->setCurrentIndex(model->index(count - 1, 0));
    auto* filter = view.waiverFilter();
    const auto setFilter = [filter](const QString& mode) { filter->setCurrentIndex(filter->findData(mode)); };
    setFilter(QStringLiteral("open"));
    const auto lastPort = QStringLiteral("output_%1").arg(count - 1);
    if (view.currentOutput() != static_cast<std::size_t>(count - 1) ||
        !view.waiveButton()->isEnabled() || !view.details()->toPlainText().contains(lastPort))
        return fail("filtering discarded an eligible selected output");
    QString file;
    int line = 0;
    QObject::connect(&view, &gui::OutputPortView::locationActivated, &view,
                     [&](const QString& source, int row) { file = source; line = row; });
    emit table->doubleClicked(table->currentIndex());
    if (file != QStringLiteral("output.sdc") || line != count)
        return fail("a filtered output did not open the original constraint line");
    view.setWaiverEditingAllowed(false);
    if (view.waiveButton()->isEnabled())
        return fail("a read-only output retained its waiver action");
    setFilter(QStringLiteral("waived"));
    if (view.currentOutput() != 1 || view.waiveButton()->isEnabled() ||
        !view.details()->toPlainText().contains(QStringLiteral("existing waiver reason")))
        return fail("the waived filter lost the row identity or waiver explanation");
    filter->setCurrentIndex(0);
    if (view.currentOutput() != 1 || view.visibleRows() != count)
        return fail("clearing the filter lost the selected waived output");

    auto single = std::make_shared<engine::AnalysisResult>();
    auto singleCrossing = std::make_shared<cdc::CdcResult>();
    singleCrossing->outputs.push_back(crossings->outputs.back());
    single->cdc = singleCrossing;
    const QPersistentModelIndex old(table->currentIndex());
    view.setResult(single);
    view.setWaiverEditingAllowed(true);
    setFilter(QStringLiteral("waived"));
    if (old.isValid() || view.currentOutput() || view.visibleRows() != 0 || view.waiveButton()->isEnabled() ||
        !view.details()->toPlainText().contains(QStringLiteral("No outputs match the filter.")))
        return fail("an empty filter or replacement result left stale output details");
    const auto makeResult = [](std::vector<cdc::OutputCrossing> outputs) {
        auto next = std::make_shared<engine::AnalysisResult>();
        auto cdc = std::make_shared<cdc::CdcResult>();
        cdc->outputs = std::move(outputs);
        next->cdc = std::move(cdc);
        return next;
    };
    const auto companion = crossings->outputs.at(2);
    const auto added = crossings->outputs.at(3);
    const auto waived = crossings->outputs.at(1);
    const auto selected = crossings->outputs.back();
    const auto before = makeResult({companion, waived, selected});
    setFilter(QStringLiteral("open"));
    const auto selectOriginal = [&] {
        view.clear();
        view.setResult(before);
        table->setCurrentIndex(model->index(1, 0));
        return view.currentOutput() == 2 && view.waiveButton()->isEnabled();
    };
    if (!selectOriginal())
        return fail("could not select a verified output under the open waiver filter");
    auto moved = selected;
    moved.loc.line += 10;
    view.setResult(makeResult({waived, companion, added, moved}));
    if (view.currentOutput() != 3 || view.visibleRows() != 3 || !view.waiveButton()->isEnabled() ||
        filter->currentData().toString() != QStringLiteral("open") ||
        !view.details()->toPlainText().contains(lastPort))
        return fail("rerunning reselected another output or lost the previous waiver filter");
    emit table->doubleClicked(table->currentIndex());
    if (file != QStringLiteral("output.sdc") || line != static_cast<int>(moved.loc.line))
        return fail("the restored output did not open its refreshed constraint line");

    const auto selectionCleared = [&] {
        return !view.currentOutput() && view.visibleRows() > 0 && !view.waiveButton()->isEnabled() &&
               view.details()->toPlainText().contains(QStringLiteral("Select an output crossing."));
    };
    view.setResult(makeResult({companion, added}));
    if (!selectionCleared() || !selectOriginal())
        return fail("a removed output kept a different waiver target selected");
    view.setResult(makeResult({companion, moved, moved}));
    if (!selectionCleared() || !selectOriginal())
        return fail("multiple verified matches selected an arbitrary output waiver target");
    moved.fingerprintVerified = false;
    view.setResult(makeResult({companion, moved}));
    if (!selectionCleared() || !selectOriginal())
        return fail("an unverified output fingerprint restored a waiver target");
    moved.fingerprintVerified = true;
    moved.waiver = waiver.id;
    view.setResult(makeResult({companion, moved}));
    if (!selectionCleared())
        return fail("an output excluded by the active filter selected another waiver target");
    table->setCurrentIndex(model->index(0, 0));
    if (view.currentOutput() != 0 || !view.waiveButton()->isEnabled())
        return fail("an explicit selection could not choose a new output waiver target");

    std::puts("Verified lazy output rows, waiver eligibility and filtered constraint navigation");
    std::puts("Verified output review restoration and disabled waivers for stale selection");
    return 0;
}

int runMessageModelTest() {
    using namespace opencdc;
    auto result = std::make_shared<engine::AnalysisResult>();
    result->diagnostics = {{"INFO", Severity::Info, "status", {}, {}},
                           {"CDC", Severity::Warning, "crossing", {"clk.sdc", 12, 4}, {"source clock", "Étage 顶层"}},
                           {"OTHER", Severity::Error, "separate diagnostic", {}, {}}};
    gui::MessageModel model;
    model.setResult(result);
    const QPersistentModelIndex old(model.index(1, 0));
    const auto matches = [](const Diagnostic& diagnostic) { return diagnostic.code == "CDC"; };
    model.append({"PRJ-WRITE", Severity::Error, "could not save", {"project.ocdc.json"}, {}});
    model.setFilter(matches);
    const auto message = model.index(0, 2);
    if (old.isValid() || model.rowCount() != 1 || model.sourceRow(0) != 1 ||
        model.diagnosticAt(0) != &result->diagnostics[1] || model.diagnosticAt(1) ||
        message.data().toString() != QStringLiteral("crossing\n  note: source clock\n  note: Étage 顶层") ||
        message.data(Qt::ToolTipRole) != message.data() ||
        model.index(0, 3).data().toString() != QStringLiteral("clk.sdc:12:4"))
        return fail("the filtered message model did not preserve diagnostics, notes and source positions");
    model.append({"PRJ-OPEN", Severity::Error, "could not open", {}, {}});
    if (model.rowCount() != 1)
        return fail("an unrelated desktop diagnostic changed the Strict CDC count");
    model.setFilter(matches);
    if (model.rowCount() != 1)
        return fail("a reapplied blocker filter included an unrelated operation error");
    model.setFilter(nullptr);
    if (model.rowCount() != 5 || model.diagnosticAt(3)->code != "PRJ-WRITE" || model.diagnosticAt(4)->code != "PRJ-OPEN")
        return fail("clearing the filter did not restore the original diagnostic order");
    model.setSearch(QStringLiteral(" étage 顶层 "), Severity::Warning);
    if (model.rowCount() != 1 || model.indexForSourceRow(1, 2) != model.index(0, 2))
        return fail("search did not match a Unicode note case-insensitively");
    model.setSearch(QStringLiteral("CLK.SDC"), Severity::Warning);
    if (model.rowCount() != 1 || model.sourceRow(0) != 1)
        return fail("search did not match the diagnostic source path");
    model.setSearch(QStringLiteral("could not"), Severity::Error);
    model.append({"PRJ-PARSE", Severity::Error, "bad input", {}, {}});
    model.append({"REPORT-EXPORT", Severity::Error, "could not write", {}, {"Kelvin"}});
    if (model.rowCount() != 3 || model.sourceRow(0) != 3 || model.sourceRow(1) != 4 || model.sourceRow(2) != 6 ||
        model.indexForSourceRow(5, 1).isValid())
        return fail("the search did not apply to previously appended and newly inserted diagnostics");
    model.setSearch(QStringLiteral("could not w"), Severity::Error);
    if (model.rowCount() != 1 || model.sourceRow(0) != 6)
        return fail("extending the search lost its matching appended diagnostic");
    model.setSearch(QStringLiteral("could not"), Severity::Error);
    if (model.rowCount() != 3 || model.sourceRow(0) != 3 || model.sourceRow(1) != 4)
        return fail("shortening the search did not recover earlier source rows");
    model.setSearch(QStringLiteral("kelv"), std::nullopt);
    model.setSearch(QStringLiteral("kelvin"), Severity::Error);
    if (model.rowCount() != 1 || model.sourceRow(0) != 6)
        return fail("an ASCII refinement lost the Unicode Kelvin match");
    model.setSearch(QStringLiteral("kelvin"), Severity::Warning);
    if (model.rowCount() != 0)
        return fail("switching severity retained an excluded diagnostic");
    model.setFilter(matches);
    model.setSearch(QStringLiteral("étage"), std::nullopt);
    if (model.rowCount() != 1 || model.sourceRow(0) != 1)
        return fail("a manual search edit changed an active blocker filter");
    model.setFilter(nullptr);
    if (model.rowCount() != 1 || model.sourceRow(0) != 1)
        return fail("leaving the blocker did not apply the changed manual search");
    model.setSearch({}, std::nullopt);
    const QPersistentModelIndex unfiltered(model.index(4, 1));
    model.setResult({});
    model.setFilter(matches);
    if (model.rowCount() != 0 || unfiltered.isValid())
        return fail("replacing the result did not clear old messages and indexes");
    std::puts("Verified lazy Messages rendering, filtering and operation diagnostics");
    return 0;
}

int runClockRegisterReviewTest(const QString& clockCount) {
    using namespace opencdc;
    bool ok = false;
    const int count = clockCount.toInt(&ok);
    if (!ok || count < 2 || count > 128)
        return fail("specify a clock register fixture size from 2 to 128");
    constexpr int page = 500;
    constexpr int registers = page + 2;
    auto clocks = std::make_shared<clock::ClockModel>();
    clocks->clocks.resize(static_cast<std::size_t>(count));
    clocks->clocks[1].master = clock::ClockId{0};
    clocks->initRelations();
    auto design = std::make_shared<ir::Design>();
    ir::ModuleBody body;
    body.name = "bank";
    for (int r = 0; r < registers; ++r) {
        ir::Net signal;
        signal.name = "q_" + std::to_string(r);
        signal.width = 1;
        ir::Register reg;
        reg.q = body.netSig(body.addNet(std::move(signal)));
        reg.origin = {"bank.sv", static_cast<std::uint32_t>(r + 2), 1};
        body.registers.push_back(std::move(reg));
    }
    const auto bodyId = design->addBody(std::move(body));
    for (int group = 0; group <= count; ++group) {
        ir::InstanceNode instance;
        instance.hierPath = "top.bank_" + std::to_string(group);
        instance.body = bodyId;
        instance.registerBase = clocks->registers.size();
        design->instances.push_back(std::move(instance));
        if (group < count)
            clocks->clocks[static_cast<std::size_t>(group)].name = "clock_" + std::to_string(group);
        for (int r = 0; r < registers; ++r) {
            clock::RegisterClocking reg;
            if (group == count) {
                reg.status = clock::ClockStatus::Constant;
                reg.reason = "fixed clock pin";
            }
            else {
                reg.status = clock::ClockStatus::Resolved;
                reg.clocks.push_back({clock::ClockId{static_cast<std::uint32_t>(group)},
                                      group == 1 ? ir::Edge::Neg : ir::Edge::Pos});
                if (r == registers - 1)
                    reg.gated = reg.muxed = true;
            }
            clocks->registers.push_back(std::move(reg));
        }
    }
    auto result = std::make_shared<engine::AnalysisResult>();
    result->clocks = clocks;
    result->design = design;
    gui::ClockView view;
    QElapsedTimer timer;
    timer.start();
    view.setResult(result);
    std::printf("Clock register tree setup for %d groups of %d registers: %.3f ms\n", count + 1, registers,
                static_cast<double>(timer.nsecsElapsed()) / 1e6);

    auto* tree = view.tree();
    view.resize(900, 650);
    view.show();
    view.activateWindow();
    tree->setFocus();
    QApplication::processEvents();
    auto* first = tree->topLevelItem(0);
    auto* constant = tree->topLevelItem(tree->topLevelItemCount() - 1);
    if (!first || !constant || countClockItems(tree) != count || first->childCount() != 2 ||
        constant->childCount() != 1 || constant->text(5).toInt() != registers)
        return fail("setting results constructed register rows before review");
    auto* derived = first->child(0);
    if (derived->text(0) != QStringLiteral("clock_1") || !first->isExpanded() || derived->childCount() != 1)
        return fail("lazy register entries changed the derived clock hierarchy");

    QString openedFile;
    int openedLine = 0;
    QObject::connect(&view, &gui::ClockView::locationActivated, &view, [&](const QString& file, int line) {
        openedFile = file;
        openedLine = line;
    });
    for (const auto& [group, number] : {std::pair{first, 0}, std::pair{derived, 1}, std::pair{constant, count}}) {
        const int nested = group == first ? 1 : 0;
        if (group->isExpanded())
            tree->collapseItem(group);
        tree->expandItem(group);
        if (group->childCount() != nested + page + 1 ||
            group->child(nested)->text(0) != QStringLiteral("top.bank_%1.q_0").arg(number))
            return fail("expanding a group did not load the first register page");
        const auto* previous = group->child(nested + page - 1);
        if (previous->text(0) != QStringLiteral("top.bank_%1.q_499").arg(number))
            return fail("the first page changed register order");
        tree->setCurrentItem(group->child(group->childCount() - 1));
        QKeyEvent activate(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(tree, &activate);
        if (group->childCount() != nested + registers || group->child(nested + page - 1) != previous ||
            tree->currentItem() != group->child(nested + page))
            return fail("loading more registers did not append the final page in place");
        auto* last = group->child(group->childCount() - 1);
        if (last->text(0) != QStringLiteral("top.bank_%1.q_501").arg(number))
            return fail("late register missing or shown under the wrong instance");
        if (group == constant) {
            if (last->text(2) != QStringLiteral("fixed clock pin") || last->toolTip(0) != last->text(2))
                return fail("the constant-clock reason was lost");
        }
        else if (last->text(1) != (group == derived ? QStringLiteral("negedge, gated, clock selection or combining")
                                                  : QStringLiteral("posedge, gated, clock selection or combining"))) {
            return fail("clock edge or register annotations were lost");
        }
        emit tree->itemDoubleClicked(last, 0);
        if (openedFile != QStringLiteral("bank.sv") || openedLine != registers + 1)
            return fail("the final register did not open its own source location");
    }

    view.clear();
    if (tree->topLevelItemCount() != 0)
        return fail("clearing the result left stale clock register groups");
    view.setResult(result);
    first = tree->topLevelItem(0);
    if (!first || first->childCount() != 2)
        return fail("reloading the result retained register rows from an earlier review");
    std::puts("Verified complete clock register review, derived groups and source navigation");
    return 0;
}

int runMaxDelayLimitsTableTest(const QString& requested) {
    using namespace opencdc;
    bool ok = false;
    const int count = requested.toInt(&ok);
    if (!ok || count < 3 || count > 100000)
        return fail("specify 3 to 100000 maximum delay assessments");

    auto clocks = std::make_shared<clock::ClockModel>();
    clocks->maxDelayLimits.resize(static_cast<std::size_t>(count));
    for (int row = 0; row < count; ++row) {
        auto& limit = clocks->maxDelayLimits[static_cast<std::size_t>(row)];
        limit.location = {"constraints & clocks.sdc", static_cast<std::uint32_t>(row + 1), 4};
        limit.from = "src_" + std::to_string(row);
        limit.to = "dst_" + std::to_string(row);
        limit.unit = "ns";
        limit.value = 2.5;
    }
    auto& first = clocks->maxDelayLimits.front();
    first.clockScope = true;
    first.clockInclusive = true;
    first.from.clear();
    auto& last = clocks->maxDelayLimits.back();
    last.to.clear();
    last.value.reset();
    last.deferred = true;
    clocks->maxDelayLimits[1].location = {};
    clocks->maxDelayLimits[1].boundary = constraints::TimingBoundary::ConfigurationClock;
    if (count > 3)
        clocks->maxDelayLimits[2].boundary = constraints::TimingBoundary::PhyReset;
    clocks->minDelayLimits.push_back({{"hold.xdc", 7, 0}, "src_pin", "dst_pin", "ns", -0.125});
    auto result = std::make_shared<engine::AnalysisResult>();
    result->clocks = clocks;
    result->design = std::make_shared<ir::Design>();

    gui::ClockView view;
    QElapsedTimer timer;
    timer.start();
    view.setResult(result);
    std::printf("Max-delay table setup for %d limits: %.3f ms\n", count,
                static_cast<double>(timer.nsecsElapsed()) / 1e6);
    QTableView* table = view.maxDelayTable();
    if (qobject_cast<QTableWidget*>(table))
        return fail("the max-delay table still stores a Qt item for each cell");
    auto* tabs = view.findChild<QTabWidget*>();
    const int tab = tabs ? tabs->indexOf(table) : -1;
    const auto* model = table->model();
    if (tab < 0 || !tabs->isTabVisible(tab) || tabs->tabText(tab) != QStringLiteral("Delay limits") ||
        model->rowCount() != count + 1 || model->columnCount() != 6 ||
        table->horizontalHeader()->sectionResizeMode(0) != QHeaderView::Interactive)
        return fail("the max-delay tab lost rows or interactive column widths");

    const QStringList headings{"Scope", "From", "To", "Limit", "Value source", "Location"};
    const QStringList firstCells{"Clock (clock-inclusive)", "Any", "dst_0", "2.5 ns", "Literal", "constraints & clocks.sdc:1:4"};
    const QStringList lastCells{"Path", QStringLiteral("src_%1").arg(count - 1), "Any", "Unresolved",
                                "Tcl expression", QStringLiteral("constraints & clocks.sdc:%1:4").arg(count)};
    for (int col = 0; col < 6; ++col) {
        const auto firstCell = model->index(0, col);
        const auto lastCell = model->index(count - 1, col);
        if (model->headerData(col, Qt::Horizontal).toString() != headings.at(col) ||
            firstCell.data().toString() != firstCells.at(col) || firstCell.data(Qt::ToolTipRole).toString() != firstCells.at(col) ||
            lastCell.data().toString() != lastCells.at(col) || lastCell.data(Qt::ToolTipRole).toString() != lastCells.at(col))
            return fail("the max-delay table changed scopes, values, locations, or tooltips");
    }

    if (model->index(1, 0).data().toString() != QStringLiteral("Path (configuration clock)"))
        return fail("a configuration clock delay lost its boundary label");
    if (count > 3 && model->index(2, 0).data().toString() != QStringLiteral("Path (PHY reset)"))
        return fail("a PHY reset delay lost its boundary label");
    QString file;
    int line = 0;
    QObject::connect(&view, &gui::ClockView::locationActivated, &view, [&](const QString& next, int row) {
        file = next;
        line = row;
    });
    emit table->doubleClicked(model->index(1, 3));
    if (!file.isEmpty())
        return fail("a maximum delay without a source location emitted a jump");
    const QPersistentModelIndex old(model->index(count - 1, 5));
    emit table->doubleClicked(old);
    if (file != QStringLiteral("constraints & clocks.sdc") || line != count)
        return fail("a distant maximum delay opened another row's constraint");
    const auto minimum = model->index(count, 3);
    emit table->doubleClicked(minimum);
    if (model->index(count, 0).data().toString() != QStringLiteral("Path (minimum)") ||
        minimum.data().toString() != QStringLiteral("-0.125 ns") ||
        file != QStringLiteral("hold.xdc") || line != 7)
        return fail("the minimum delay lost its label, signed value, or source location");

    auto empty = std::make_shared<engine::AnalysisResult>();
    empty->clocks = std::make_shared<clock::ClockModel>();
    empty->design = result->design;
    view.setResult(empty);
    if (old.isValid() || model->rowCount() != 0 || tabs->isTabVisible(tab))
        return fail("replacing the result left stale maximum delays or a visible empty tab");
    view.setResult(result);
    if (!tabs->isTabVisible(tab) || model->rowCount() != count + 1 ||
        model->index(count - 1, 3).data().toString() != QStringLiteral("Unresolved"))
        return fail("restoring the result did not restore distant maximum delays");
    std::puts("Verified lazy maximum delay rows, constraint source navigation and result reset");
    return 0;
}

int runClockMatrixTest(const QString& clockCount, const QString& screenshot) {
    using namespace opencdc;
    bool ok = false;
    const auto count = clockCount.toInt(&ok);
    if (!ok || count < 3 || count > 2000)
        return fail("specify a clock matrix size from 3 to 2000");
    auto clocks = std::make_shared<clock::ClockModel>();
    clocks->clocks.resize(static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < clocks->clocks.size(); ++i)
        clocks->clocks[i].name = "clock_" + std::to_string(i);
    clocks->initRelations();
    const clock::ClockId first{0};
    const clock::ClockId last{static_cast<std::uint32_t>(count - 1)};
    clocks->setRelation(first, clock::ClockId{1}, clock::ClockRelation::Synchronous, "shared source");
    clocks->setDirectionalRelation(last, first, clock::ClockRelation::Asynchronous, "launch-to-capture exception");
    clocks->setDirectionalRelation(first, last, clock::ClockRelation::Unknown, "reverse direction unverified");
    auto result = std::make_shared<engine::AnalysisResult>();
    result->clocks = clocks;
    result->design = std::make_shared<ir::Design>();

    opencdc::gui::ClockView view;
    QElapsedTimer timer;
    timer.start();
    view.setResult(result);
    std::printf("Clock relation view setup for %d clocks: %.3f ms\n", count,
                static_cast<double>(timer.nsecsElapsed()) / 1e6);

    QTableView* matrix = view.matrix();
    const auto* model = matrix->model();
    const auto forward = model->index(count - 1, 0);
    const auto reverse = model->index(0, count - 1);
    const auto lastName = QStringLiteral("clock_%1").arg(count - 1);
    const auto forwardTip = QStringLiteral("%1 → clock_0: asynchronous\nlaunch-to-capture exception").arg(lastName);
    const auto reverseTip = QStringLiteral("clock_0 → %1: unknown\nreverse direction unverified").arg(lastName);
    const auto* summary = view.findChild<QLabel*>();
    const auto unknown = count * (count - 1) / 2 - 1;
    if (model->rowCount() != count || model->columnCount() != count ||
        model->headerData(0, Qt::Horizontal).toString() != QStringLiteral("clock_0") ||
        model->headerData(count - 1, Qt::Vertical).toString() != lastName ||
        model->data(forward).toString() != QStringLiteral("async") ||
        model->data(reverse).toString() != QStringLiteral("?") ||
        model->data(model->index(count - 1, count - 1)).toString() != QStringLiteral("=") ||
        model->data(forward, Qt::BackgroundRole) == model->data(reverse, Qt::BackgroundRole) ||
        model->data(forward, Qt::ToolTipRole).toString() != forwardTip ||
        model->data(reverse, Qt::ToolTipRole).toString() != reverseTip ||
        !summary || !summary->text().contains(QStringLiteral("%1 clock pair(s) with unknown relation").arg(unknown)))
        return fail("clock matrix headers, relations, directional evidence or summary did not match");
    if (qobject_cast<QTableWidget*>(matrix))
        return fail("the loaded clock matrix still stores a Qt item for every relation");
    if (matrix->horizontalHeader()->sectionResizeMode(0) != QHeaderView::Interactive ||
        matrix->horizontalHeader()->stretchLastSection() || matrix->columnWidth(count - 1) > 300)
        return fail("clock matrix columns are not independently sized");
    auto* launch = view.findChild<QComboBox*>(QStringLiteral("relationLaunchClock"));
    auto* capture = view.findChild<QComboBox*>(QStringLiteral("relationCaptureClock"));
    auto* swap = view.findChild<QToolButton*>(QStringLiteral("swapRelationClocks"));
    auto* evidence = view.findChild<QTextBrowser*>(QStringLiteral("clockRelationEvidence"));
    if (!launch || !capture || !swap || !evidence || launch->model() != capture->model() || launch->count() != count)
        return fail("the clock relation selectors are missing clocks or use separate copies");
    if (!evidence->toPlainText().contains(QStringLiteral("clock_0 ↔ clock_1: synchronous")) ||
        evidence->toPlainText().count(QStringLiteral("shared source")) != 1)
        return fail("symmetric timing evidence was not combined");

    capture->setCurrentIndex(0);
    emit capture->activated(0);
    launch->setEditText(lastName.mid(1));
    auto* completer = launch->completer();
    completer->setCompletionPrefix(lastName.mid(1));
    if (completer->completionCount() != 1 || !completer->currentIndex().isValid())
        return fail("clock name search did not find the distant clock by a substring");
    emit completer->activated(completer->currentIndex());
    if (matrix->currentIndex() != forward || evidence->toPlainText() != forwardTip + '\n' + reverseTip)
        return fail("choosing launch and capture clocks did not select their directional evidence");
    swap->click();
    if (matrix->currentIndex() != reverse || launch->currentIndex() != 0 || capture->currentIndex() != count - 1 ||
        evidence->toPlainText() != reverseTip + '\n' + forwardTip)
        return fail("swapping launch and capture changed the wrong direction");
    launch->setEditText(QStringLiteral("no clock matches this search"));
    emit launch->lineEdit()->editingFinished();
    if (launch->currentText() != QStringLiteral("clock_0") || matrix->currentIndex() != reverse)
        return fail("an uncommitted clock search replaced the selected relation");
    matrix->setCurrentIndex(forward);
    if (launch->currentIndex() != count - 1 || capture->currentIndex() != 0)
        return fail("selecting a matrix cell did not update both clock selectors");

    const QPersistentModelIndex old(forward);
    view.clear();
    if (old.isValid() || model->rowCount() || model->columnCount() || launch->count() || capture->count() ||
        swap->isEnabled() || !evidence->toPlainText().isEmpty())
        return fail("clearing the clock matrix left old relation indexes available");
    view.setResult(result);
    if (model->data(model->index(count - 1, 0)).toString() != QStringLiteral("async"))
        return fail("reloading the clock matrix failed to expose its distant relation");
    if (!screenshot.isEmpty()) {
        auto* tabs = view.findChild<QTabWidget*>();
        tabs->setCurrentWidget(matrix->parentWidget());
        view.resize(900, 650);
        view.show();
        matrix->setCurrentIndex(model->index(count - 1, 0));
        matrix->scrollTo(matrix->currentIndex());
        QApplication::processEvents();
        if (!matrix->parentWidget()->grab().save(screenshot))
            return fail("could not save the clock relation preview");
    }
    std::puts("Verified clock matrix headers, directional evidence and result reset");
    std::puts("Verified searchable clock selection, matrix navigation and direction swap");
    return 0;
}

int runClockTopologyTest(const QString& screenshot, const QString& project) {
    using opencdc::clock::ClockId;
    auto clocks = std::make_shared<opencdc::clock::ClockModel>();
    auto& values = clocks->clocks;
    values.resize(8);
    const auto setup = [&](std::size_t index, const char* name, opencdc::clock::ClockKind kind,
                           opencdc::clock::ClockId master, double period) {
        auto& clock = values[index];
        clock.name = name;
        clock.kind = kind;
        clock.master = master;
        clock.periodNs = period;
    };
    using enum opencdc::clock::ClockKind;
    setup(0, "REF & OSC", Primary, {}, 40);
    setup(1, "top.clock_distribution/generated_system_clock", Generated, ClockId{0}, 8);
    setup(2, "sysclk90", Generated, ClockId{1}, 8);
    setup(3, "candidate", Generated, ClockId{0}, 32);
    setup(4, "candidate_div", Divider, ClockId{3}, 64);
    setup(5, "virtual_rx", Constraint, {}, 8);
    setup(6, "cycle_a", Generated, ClockId{7}, 8);
    setup(7, "cycle_b", Generated, ClockId{6}, 8);
    values[2].posedgeRegisters = 26;
    values[3].generatorPeriodUnverified = true;
    clocks->initRelations();
    clocks->setRelation(ClockId{0}, ClockId{1}, opencdc::clock::ClockRelation::Synchronous, "verified master");
    clocks->setUnverifiedTiming(ClockId{0}, ClockId{3}, "generator period conflict");
    auto result = std::make_shared<opencdc::engine::AnalysisResult>();
    result->clocks = clocks;
    result->design = std::make_shared<opencdc::ir::Design>();

    opencdc::gui::ClockView view;
    auto* topology = view.findChild<opencdc::gui::ClockTopology*>();
    auto* families = view.findChild<QComboBox*>(QStringLiteral("clockTopologyFamily"));
    auto* summary = view.findChild<QLabel*>(QStringLiteral("clockTopologySummary"));
    auto* button = view.findChild<QToolButton*>(QStringLiteral("exportClockTopology"));
    auto* nextReview = view.findChild<QToolButton*>(QStringLiteral("clockTopologyNextReview"));
    auto* cdcReview = view.findChild<QToolButton*>(QStringLiteral("clockTopologyCdcFindings"));
    auto* diagram = view.findChild<QComboBox*>(QStringLiteral("clockTopologyDiagram"));
    auto* nextFlow = view.findChild<QToolButton*>(QStringLiteral("nextClockFlowPage"));
    auto* previousFlow = view.findChild<QToolButton*>(QStringLiteral("previousClockFlowPage"));
    auto* flowScope = view.findChild<QComboBox*>(QStringLiteral("clockFlowScope"));
    auto* flowStatus = view.findChild<QComboBox*>(QStringLiteral("clockFlowStatus"));
    auto* flowSearch = view.findChild<QLineEdit*>(QStringLiteral("clockFlowSearch"));
    auto* flowSelection = view.findChild<QPlainTextEdit*>(QStringLiteral("clockFlowSelection"));
    auto* byEndpoint = view.findChild<QToolButton*>(QStringLiteral("clockFlowFilterByEndpoint"));
    auto* launchSearch = view.findChild<QLineEdit*>(QStringLiteral("clockFlowLaunchSearch"));
    auto* captureSearch = view.findChild<QLineEdit*>(QStringLiteral("clockFlowCaptureSearch"));
    auto* restoreFlow = view.findChild<QToolButton*>(QStringLiteral("restoreClockFlowFilters"));
    if (!topology || !families || !summary || !button || !nextReview || !cdcReview || !diagram || !nextFlow ||
        !previousFlow || !flowScope || !flowStatus || !flowSearch || !byEndpoint || !launchSearch || !captureSearch ||
        !restoreFlow || !flowSelection)
        return fail("clock tree controls are missing");
    auto* reportAction = topology->findChild<QAction*>(QStringLiteral("exportClockFlowReport"));
    auto* selectionAction = topology->findChild<QAction*>(QStringLiteral("exportClockFlowSelection"));
    auto* contextAction = topology->findChild<QAction*>(QStringLiteral("exportClockContext"));
    if (!reportAction || !selectionAction || !contextAction)
        return fail("a clock diagram export action is missing");
    using SvgScope = opencdc::gui::ClockTopology::SvgScope;
    view.setResult(result);
    if (families->count() != 4 || families->currentText() != QStringLiteral("REF & OSC (5 clocks)") ||
        !summary->text().contains(QStringLiteral("5 clocks shown · 26 clock-register assignments · Clocks to verify 2")) ||
        !button->isEnabled() || cdcReview->isEnabled() || nextReview->text() != QStringLiteral("Next timing review (4)"))
        return fail("clock tree did not group its master chains or count unverified branches");

    auto* coverage = view.findChild<QLabel*>(QStringLiteral("clockCoverageNotice"));
    if (!coverage || coverage->isHidden() || !coverage->text().contains("CDC analysis unavailable"))
        return fail("missing CDC results were not identified above the clock diagram");
    auto complete = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    complete->cdc = std::make_shared<opencdc::cdc::CdcResult>();
    complete->project.name = "SVG <A> & Round 1";
    complete->project.top = "bridge_svg";
    complete->startedAtUtc = "2026-02-03T04:05:06Z";
    view.setResult(complete);
    if (!coverage->isHidden() || coverage->minimumHeight() != 0)
        return fail("a clock diagram without coverage gaps retained an old coverage warning or its height");
    const QTemporaryDir coverageExports;
    const auto checkCoverageSvg = [&](SvgScope scope, bool expected, const QString& name) {
        const auto file = screenshot.isEmpty() ? coverageExports.filePath(name)
            : QFileInfo(screenshot).dir().filePath(name);
        if (!topology->exportSvg(file, scope).isEmpty())
            return false;
        QFile input(file);
        if (!input.open(QIODevice::ReadOnly))
            return false;
        QXmlStreamReader xml(input.readAll());
        int notices = 0;
        double bottom = 0;
        bool insideNotice = false;
        QString originText;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement()) {
                const auto attrs = xml.attributes();
                if (xml.name() == QLatin1StringView("svg")) {
                    const auto box = attrs.value("viewBox").toString().split(' ', Qt::SkipEmptyParts);
                    if (box.size() != 4)
                        return false;
                    bottom = box[1].toDouble() + box[3].toDouble();
                }
                if (attrs.value("class") == QLatin1StringView("project-coverage-notice")) {
                    ++notices;
                    insideNotice = true;
                }
                if (attrs.value("class") == QLatin1StringView("analysis-origin-notice"))
                    insideNotice = true;
                if (insideNotice && xml.name() == QLatin1StringView("text") &&
                    xml.attributes().value("y").toDouble() >= bottom)
                    return false;
                if (attrs.value("class") == QLatin1StringView("analysis-origin"))
                    originText += xml.readElementText() + ' ';
            }
        }
        if (name == QStringLiteral("coverage-complete.svg") &&
            (!originText.contains("SVG <A> & Round 1") || !originText.contains("Top bridge_svg") ||
             !originText.contains("2026-02-03T04:05:06Z")))
            return false;
        return !xml.hasError() && notices == (expected ? 1 : 0) && originText.contains("OpenCDC");
    };
    if (!checkCoverageSvg(SvgScope::FamilyOverview, false, "coverage-complete.svg"))
        return fail("a complete project received a coverage warning in its SVG");

    auto incomplete = std::make_shared<opencdc::engine::AnalysisResult>(*complete);
    auto skipped = std::make_shared<opencdc::cdc::CdcResult>(*complete->cdc);
    skipped->stats.excludedNoDomainSources = 3;
    incomplete->cdc = skipped;
    auto incompleteDesign = std::make_shared<opencdc::ir::Design>();
    incompleteDesign->unsupported.push_back({"IR-UNRESOLVED-INSTANCE", "top", "unknown module", {}});
    incomplete->design = incompleteDesign;
    view.setResult(incomplete);
    for (int mode : {0, 1, 2}) {
        diagram->setCurrentIndex(mode);
        if (coverage->isHidden() || !coverage->text().contains("Unsupported RTL items (1)") ||
            !coverage->text().contains("Sources skipped because they have no clock domain (3)") ||
            !coverage->text().contains("coverage-finding:unsupported-rtl") ||
            !coverage->text().contains("coverage-finding:excluded-sources"))
            return fail("changing diagram modes hid the project coverage gaps");
    }
    topology->focusClock(ClockId{0});
    for (const auto scope : {SvgScope::Diagram, SvgScope::ClockContext, SvgScope::FamilyOverview}) {
        diagram->setCurrentIndex(0);
        if (!checkCoverageSvg(scope, true, QStringLiteral("coverage-gap-%1.svg").arg(static_cast<int>(scope))))
            return fail("a standalone clock SVG omitted or clipped its project coverage warning");
    }
    int coverageRequests = 0;
    const auto coverageConnection = QObject::connect(&view, &opencdc::gui::ClockView::coverageRequested,
                                                    &view, [&] { ++coverageRequests; });
    emit coverage->linkActivated(QStringLiteral("coverage"));
    if (coverageRequests != 1)
        return fail("the diagram coverage link did not request the report");
    QStringList requestedCoverage;
    const auto findingConnection = QObject::connect(&view, &opencdc::gui::ClockView::coverageFindingRequested,
        &view, [&](const QString& code) { requestedCoverage << code; });
    emit coverage->linkActivated(QStringLiteral("coverage-finding:unsupported-rtl"));
    emit coverage->linkActivated(QStringLiteral("coverage-finding:excluded-sources"));
    emit coverage->linkActivated(QStringLiteral("coverage-finding:unrelated"));
    if (requestedCoverage != QStringList{"unsupported-rtl", "excluded-sources"} || coverageRequests != 1)
        return fail("coverage details did not carry only the current finding codes");
    view.setResult(complete);
    emit coverage->linkActivated(QStringLiteral("coverage-finding:excluded-sources"));
    if (requestedCoverage.size() != 2)
        return fail("a complete replacement accepted an old coverage link");
    view.setResult(incomplete);
    if (!screenshot.isEmpty() && project.isEmpty()) {
        diagram->setCurrentIndex(1);
        view.resize(1100, 740);
        view.show();
        QApplication::processEvents();
        const QFileInfo shot(screenshot);
        if (!view.grab().save(shot.dir().filePath(shot.completeBaseName() + "-coverage.png")))
            return fail("could not capture the diagram coverage warning");
    }
    view.setResult(nullptr);
    if (!coverage->isHidden() || !coverage->text().isEmpty())
        return fail("resetting the project retained old coverage information");
    emit coverage->linkActivated(QStringLiteral("coverage"));
    emit coverage->linkActivated(QStringLiteral("coverage-finding:excluded-sources"));
    if (coverageRequests != 1 || requestedCoverage.size() != 2)
        return fail("a cleared project accepted a stale coverage request");
    QObject::disconnect(coverageConnection);
    QObject::disconnect(findingConnection);
    view.setResult(result);
    diagram->setCurrentIndex(0);

    emit topology->clockActivated(2);
    if (!view.tree()->currentItem() || view.tree()->currentItem()->text(0) != QStringLiteral("sysclk90"))
        return fail("clock tree activation did not select the matching register group");
    auto* tabs = view.findChild<QTabWidget*>();
    auto* canvas = view.findChild<opencdc::gui::SchematicCanvas*>(QStringLiteral("clockTopologyCanvas"));
    auto* evidence = view.findChild<QTextBrowser*>(QStringLiteral("clockRelationEvidence"));
    auto* treeSearch = topology->findChild<QLineEdit*>(QStringLiteral("clockTopologySearch"));
    auto* locate = topology->findChild<QToolButton*>(QStringLiteral("locateClockTopologyMatch"));
    auto* contextView = topology->findChild<QToolButton*>(QStringLiteral("clockTopologyContextView"));
    auto* selectedName = topology->findChild<QPlainTextEdit*>(QStringLiteral("clockTreeSelectedName"));
    auto* copyName = topology->findChild<QToolButton*>(QStringLiteral("copyClockTreeName"));
    auto* selectedReview = topology->findChild<QToolButton*>(QStringLiteral("reviewSelectedClockPaths"));
    auto* treeFilter = topology->findChild<QComboBox*>(QStringLiteral("clockTreeFilter"));
    auto* familySvgAction = topology->findChild<QAction*>(QStringLiteral("exportWholeClockFamily"));
    auto* overviewAction = topology->findChild<QAction*>(QStringLiteral("exportClockFamilyOverview"));
    auto* overviewTable = topology->findChild<QTreeWidget*>(QStringLiteral("clockFamilyOverviewTable"));
    auto* overviewSearch = topology->findChild<QLineEdit*>(QStringLiteral("clockFamilyOverviewSearch"));
    auto* overviewStatus = topology->findChild<QComboBox*>(QStringLiteral("clockFamilyOverviewStatus"));
    auto* overviewMatchCount = topology->findChild<QLabel*>(QStringLiteral("clockFamilyOverviewMatchCount"));
    auto* openOverviewFamily = topology->findChild<QToolButton*>(QStringLiteral("openOverviewClockFamily"));
    auto* reviewOverviewFamily = topology->findChild<QToolButton*>(QStringLiteral("reviewOverviewClockFamily"));
    auto* reviewOverviewTiming = topology->findChild<QToolButton*>(QStringLiteral("reviewOverviewTiming"));
    auto* reviewOverviewDrivers = topology->findChild<QToolButton*>(QStringLiteral("reviewOverviewClockDrivers"));
    auto* timingOverviewTable = topology->findChild<QTreeWidget*>(QStringLiteral("clockFamilyTimingReviewTable"));
    auto* backToOverviewFamilies = topology->findChild<QToolButton*>(QStringLiteral("backToOverviewFamilies"));
    auto* locateOverviewTiming = topology->findChild<QToolButton*>(QStringLiteral("locateOverviewTimingClock"));
    const int overviewMode = diagram->findText(QStringLiteral("Family Overview"));
    if (!tabs || !canvas || !evidence || !treeSearch || !locate || !treeSearch->completer() ||
        !contextView || !treeFilter || !familySvgAction || !overviewAction || !overviewTable || !openOverviewFamily ||
        !overviewSearch || !overviewStatus || !overviewMatchCount ||
        !reviewOverviewFamily || !reviewOverviewTiming || !reviewOverviewDrivers || !timingOverviewTable || !backToOverviewFamilies ||
        !locateOverviewTiming || overviewMode < 0)
        return fail("clock tree could not reach the relationship view");
    view.resize(1150, 750);
    view.show();
    QApplication::processEvents();
    if (!selectedName || !selectedName->isReadOnly() || !copyName)
        return fail("the desktop clock tree did not offer a copyable full name for the selected clock");
    const auto highlightedClock = [&](ClockId id, bool wholeCard = false) {
        const auto items = canvas->scene()->items();
        return std::ranges::any_of(items, [&](const QGraphicsItem* item) {
            const auto* card = qgraphicsitem_cast<const QGraphicsPathItem*>(item);
            const auto node = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
            if (!card || !node.isValid() || node.toUInt() != id.index() || card->pen().widthF() <= 3)
                return false;
            const auto viewport = canvas->viewport()->rect();
            const auto bounds = item->sceneBoundingRect();
            return wholeCard ? viewport.contains(canvas->mapFromScene(bounds).boundingRect())
                             : viewport.contains(canvas->mapFromScene(bounds.center()));
        });
    };
    const auto selectedClock = [&](ClockId id) {
        const auto* row = view.tree()->currentItem();
        return row && row->data(0, Qt::UserRole + 2).toUInt() == id.index() && highlightedClock(id);
    };
    const auto showsName = [&](const QString& name) {
        return selectedName->isVisible() && copyName->isVisible() && selectedName->toPlainText() == name;
    };
    const auto sendKey = [](QWidget* target, Qt::Key code, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                            bool repeat = false) {
        QKeyEvent key(QEvent::KeyPress, code, modifiers, {}, repeat);
        QApplication::sendEvent(target, &key);
    };
    tabs->setCurrentWidget(topology);
    canvas->setFocus();
    canvas->zoomBy(1.2);
    const auto treeZoom = canvas->transform().m11();
    for (const auto& [key, expected] : {std::pair{Qt::Key_Right, ClockId{0}}, {Qt::Key_Right, ClockId{1}},
                                       {Qt::Key_Down, ClockId{3}}, {Qt::Key_Right, ClockId{4}},
                                       {Qt::Key_Left, ClockId{3}}, {Qt::Key_Up, ClockId{1}}}) {
        sendKey(canvas, key);
        if (!selectedClock(expected) || qAbs(canvas->transform().m11() - treeZoom) > 0.001)
            return fail("keyboard navigation did not highlight the adjacent clock at the current zoom");
    }
    sendKey(canvas, Qt::Key_Left, Qt::ShiftModifier);
    if (!selectedClock(ClockId{1}) || !canvas->accessibleDescription().contains(QStringLiteral("Left")))
        return fail("the clock tree captured a modified key or lost its keyboard instructions");
    const auto flowPosition = [&](std::size_t index) -> std::optional<QPoint> {
        for (const auto* item : canvas->scene()->items()) {
            const auto id = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
            if (id.isValid() && id.toULongLong() == index) {
                const auto position = canvas->mapFromScene(item->sceneBoundingRect().center());
                if (canvas->viewport()->rect().contains(position))
                    return position;
                break;
            }
        }
        return std::nullopt;
    };
    const auto sendFlowMouse = [&](QEvent::Type type, QPoint position, Qt::MouseButton button, Qt::MouseButtons down) {
        QMouseEvent event(type, QPointF(position), QPointF(canvas->viewport()->mapToGlobal(position)),
                          button, down, Qt::NoModifier);
        QApplication::sendEvent(canvas->viewport(), &event);
    };
    treeSearch->setText(QStringLiteral("  VIRTUAL_ "));
    QKeyEvent locateWithReturn(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(treeSearch, &locateWithReturn);
    if (!selectedClock(ClockId{5}) || !families->currentText().startsWith(QStringLiteral("virtual_rx")))
        return fail("a partial clock name did not locate its family, card and register group");
    treeSearch->setText(QStringLiteral("cycle_"));
    if (locate->isEnabled() || !selectedClock(ClockId{5}))
        return fail("an ambiguous clock query selected a match without confirmation");
    treeSearch->setText(QStringLiteral("candidate"));
    locate->click();
    if (!selectedClock(ClockId{3}))
        return fail("an exact clock name did not take precedence over partial matches");
    auto duplicateModel = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    duplicateModel->clocks[5].name = duplicateModel->clocks[2].name;
    auto duplicateResult = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    duplicateResult->clocks = duplicateModel;
    view.setResult(duplicateResult);
    treeSearch->setText(QStringLiteral("sysclk90"));
    auto* clockCompletions = treeSearch->completer();
    clockCompletions->setCompletionPrefix(treeSearch->text());
    const auto secondClock = clockCompletions->completionModel()->index(1, 0);
    if (locate->isEnabled() || clockCompletions->completionCount() != 2 ||
        secondClock.data().toString() != QStringLiteral("sysclk90 (#5)"))
        return fail("clock search did not distinguish duplicate names");
    emit clockCompletions->activated(secondClock);
    if (!selectedClock(ClockId{5}) || !showsName(QStringLiteral("sysclk90")))
        return fail("a clock completion selected the wrong duplicate or family");
    if (QApplication::platformName() == QStringLiteral("offscreen")) {
        copyName->click();
        if (QApplication::clipboard()->text() != QStringLiteral("sysclk90"))
            return fail("the copy button included the displayed duplicate-clock identifier");
    }
    const auto duplicateCards = canvas->scene()->items();
    if (!std::ranges::any_of(duplicateCards, [](const QGraphicsItem* item) {
            const auto* text = qgraphicsitem_cast<const QGraphicsSimpleTextItem*>(item);
            return text && text->text() == QStringLiteral("sysclk90 (#5)");
        }))
        return fail("the selected duplicate did not display its clock identifier on the card");

    const std::string laneHead = R"(top.u_ddr3.\gw3_top/u_ddr_phy_top/u_ddr_phy_wds/data_lane_gen[)";
    const std::string laneTail = "].u_ddr_phy_data_lane/u_ddr_phy_data_io/u_ddrphy_synchronizer/"
                                 "u_delayed_output_gate/u_dqs&_buffer .DQSW270";
    auto laneClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    laneClocks->clocks[1].name = laneHead + '0' + laneTail;
    laneClocks->clocks[3].name = laneHead + '1' + laneTail;
    auto laneCdc = std::make_shared<opencdc::cdc::CdcResult>();
    for (const auto id : {ClockId{1}, ClockId{3}}) {
        auto& finding = laneCdc->paths.emplace_back();
        finding.id = laneCdc->paths.size() - 1;
        finding.srcClock.clock = ClockId{0};
        finding.dstClock.clock = id;
        finding.status = opencdc::cdc::AnalysisStatus::NeedsReview;
    }
    auto laneResult = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    laneResult->clocks = laneClocks;
    laneResult->cdc = laneCdc;
    auto incompleteFlows = std::make_shared<opencdc::engine::AnalysisResult>(*laneResult);
    incompleteFlows->design = incompleteDesign;
    view.setResult(incompleteFlows);
    diagram->setCurrentIndex(1);
    if (!checkCoverageSvg(SvgScope::Diagram, true, "coverage-flow.svg"))
        return fail("the CDC direction SVG omitted its coverage warning");
    view.setResult(laneResult);
    topology->focusClock(ClockId{0});
    const auto firstLaneName = QString::fromStdString(laneClocks->clocks[1].name);
    const auto secondLaneName = QString::fromStdString(laneClocks->clocks[3].name);
    const auto clockPosition = flowPosition(3);
    if (!clockPosition || !showsName(QStringLiteral("REF & OSC")))
        return fail("the clock tree did not expose the programmatically selected source clock");
    sendFlowMouse(QEvent::MouseButtonPress, *clockPosition, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseMove, *clockPosition + QPoint(QApplication::startDragDistance() + 2, 0),
                  Qt::NoButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *clockPosition, Qt::LeftButton, Qt::NoButton);
    if (!highlightedClock(ClockId{0}) || !showsName(QStringLiteral("REF & OSC")))
        return fail("panning the clock tree changed the selected clock");
    const auto clickedClock = flowPosition(3);
    if (!clickedClock)
        return fail("the clock card left the viewport after a short pan");
    const auto clockZoom = canvas->transform().m11();
    sendFlowMouse(QEvent::MouseButtonPress, *clickedClock, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *clickedClock, Qt::LeftButton, Qt::NoButton);
    if (!selectedClock(ClockId{3}) || !showsName(secondLaneName) || qAbs(canvas->transform().m11() - clockZoom) > 0.001)
        return fail("single-click selection did not expose the exact clock name at the current zoom");
    const auto selectedPosition = flowPosition(3);
    if (!selectedPosition)
        return fail("the selected clock did not remain in the viewport");
    emit topology->clockActivated(0);
    sendFlowMouse(QEvent::MouseButtonPress, *selectedPosition, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *selectedPosition, Qt::LeftButton, Qt::NoButton);
    if (!selectedClock(ClockId{3}) || !showsName(secondLaneName))
        return fail("clicking the selected clock did not restore its register selection");
    sendKey(canvas, Qt::Key_Up);
    if (!selectedClock(ClockId{1}) || !showsName(firstLaneName))
        return fail("keyboard selection left the copy panel on a different clock");
    if (QApplication::platformName() == QStringLiteral("offscreen")) {
        copyName->click();
        if (QApplication::clipboard()->text() != firstLaneName)
            return fail("copying an abbreviated clock lost its complete HDL name");
    }
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        if (!topology->grab().save(shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-tree-selected.png"))))
            return fail("could not save the selected clock preview");
    }
    const auto* familyScene = canvas->scene();
    contextView->click();
    sendKey(canvas, Qt::Key_Left);
    if (canvas->scene() == familyScene || !selectedClock(ClockId{0}) || !showsName(QStringLiteral("REF & OSC")))
        return fail("direct connections did not update the full name during keyboard navigation");
    const auto neighbor = flowPosition(3);
    if (!neighbor)
        return fail("a directly derived clock was outside the viewport");
    sendFlowMouse(QEvent::MouseButtonPress, *neighbor, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *neighbor, Qt::LeftButton, Qt::NoButton);
    sendFlowMouse(QEvent::MouseButtonDblClick, *neighbor, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *neighbor, Qt::LeftButton, Qt::NoButton);
    if (canvas->scene() == familyScene || !selectedClock(ClockId{3}) || !showsName(secondLaneName))
        return fail("clicking a direct neighbor did not update the full name or navigated twice");
    contextView->click();
    topology->focusClock(ClockId{0});
    const QTemporaryDir labelsDir;
    if (!labelsDir.isValid())
        return fail("could not save the long clock label test exports");
    for (const auto mode : {0, 1}) {
        diagram->setCurrentIndex(mode);
        QFile drawing(labelsDir.filePath(QStringLiteral("clock-labels-%1.svg").arg(mode)));
        if (!topology->exportSvg(drawing.fileName()).isEmpty() || !drawing.open(QIODevice::ReadOnly))
            return fail("could not export the diagram with long clock names");
        const auto svg = drawing.readAll();
        if (!svg.contains(">…data_lane_gen[0]…</text>") || !svg.contains(">…data_lane_gen[1]…</text>") ||
            svg.count(">DQSW270</text>") != 2 ||
            !svg.contains(QString::fromStdString(laneClocks->clocks[1].name).toHtmlEscaped().toUtf8()) ||
            !svg.contains(QString::fromStdString(laneClocks->clocks[3].name).toHtmlEscaped().toUtf8()))
            return fail("long clock labels lost the distinct hierarchy segments or full names in SVG");
    }
    flowStatus->setCurrentIndex(2);
    const auto lanePosition = flowPosition(0);
    if (!lanePosition || flowSelection->isVisible() || selectionAction->isEnabled() ||
        selectedName->isVisible() || copyName->isVisible() || !selectedName->toPlainText().isEmpty())
        return fail("a CDC direction was not ready for mouse selection");
    sendFlowMouse(QEvent::MouseButtonPress, *lanePosition, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseMove, *lanePosition + QPoint(QApplication::startDragDistance() + 2, 0),
                  Qt::NoButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *lanePosition, Qt::LeftButton, Qt::NoButton);
    if (selectionAction->isEnabled() || hasHighlightedFlow(*canvas, 0) || flowSelection->isVisible())
        return fail("panning the CDC diagram selected a direction");
    sendFlowMouse(QEvent::MouseButtonPress, *lanePosition, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *lanePosition, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    const auto expectedDirection = QStringLiteral("Selected direction · CDC review 1\nREF & OSC → %1")
        .arg(QString::fromStdString(laneClocks->clocks[1].name));
    const QTextCursor directionCursor(flowSelection->document()->findBlockByNumber(1));
    if (!hasHighlightedFlow(*canvas, 0) || !selectionAction->isEnabled() || !flowSelection->isReadOnly() ||
        !flowSelection->isVisible() || flowSelection->toPlainText() != expectedDirection ||
        !flowSelection->viewport()->rect().contains(flowSelection->cursorRect(directionCursor)))
        return fail("single-click selection clipped the clock names or lost the review count or SVG action");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto selectionShot = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-selected-direction.png"));
        if (!topology->grab().save(selectionShot))
            return fail("could not save the selected CDC direction preview");
    }
    const auto diagramOutputPath = [&](const QString& suffix) {
        if (screenshot.isEmpty() || !project.isEmpty())
            return labelsDir.filePath(suffix);
        const QFileInfo shot(screenshot);
        return shot.dir().filePath(shot.completeBaseName() + QLatin1Char('-') + suffix);
    };
    const auto svgTextByClass = [](const QString& path, QLatin1StringView cssClass, QList<QPointF>* baselines = nullptr) {
        QFile drawing(path);
        if (!drawing.open(QIODevice::ReadOnly))
            return QStringList{};
        QXmlStreamReader reader(&drawing);
        QStringList names;
        while (!reader.atEnd()) {
            reader.readNext();
            if (!reader.isStartElement() || reader.attributes().value(QLatin1StringView("class")) != cssClass)
                continue;
            const bool grouped = reader.name() == QLatin1StringView("g");
            if (grouped && !reader.readNextStartElement())
                continue;
            if (reader.name() != QLatin1StringView("text"))
                continue;
            const auto x = reader.attributes().value(QLatin1StringView("x")).toDouble();
            auto y = reader.attributes().value(QLatin1StringView("y")).toDouble();
            if (baselines)
                baselines->emplace_back(x, y);
            auto label = reader.readElementText();
            while (grouped && reader.readNextStartElement()) {
                const auto nextY = reader.attributes().value(QLatin1StringView("y")).toDouble();
                if (reader.name() != QLatin1StringView("text") || nextY <= y ||
                    reader.attributes().value(QLatin1StringView("x")).toDouble() != x)
                    return QStringList{};
                label += reader.readElementText();
                y = nextY;
            }
            names << label;
        }
        return reader.hasError() ? QStringList{} : names;
    };
    const auto selectedLong = diagramOutputPath(QStringLiteral("full-direction.svg"));
    constexpr auto fullClockName = QLatin1StringView("full-clock-name");
    constexpr auto clockTreeTitle = QLatin1StringView("clock-tree-title");
    constexpr auto overviewNames = QLatin1StringView("clock-family-overview-name");
    constexpr auto overviewClocks = QLatin1StringView("clock-family-overview-clocks");
    constexpr auto overviewTiming = QLatin1StringView("clock-family-overview-timing");
    constexpr auto overviewViolations = QLatin1StringView("clock-family-overview-violations");
    constexpr auto overviewReview = QLatin1StringView("clock-family-overview-review");
    const auto lane0 = QString::fromStdString(laneClocks->clocks[1].name);
    const auto lane1 = QString::fromStdString(laneClocks->clocks[3].name);
    const auto multipleDirections = diagramOutputPath(QStringLiteral("full-multiple-directions.svg"));
    if (!topology->exportSvg(multipleDirections).isEmpty() ||
        svgTextByClass(multipleDirections, fullClockName) != QStringList{lane0, lane1})
        return fail("the multi-direction SVG kept full clock names only in tooltips");
    if (!topology->exportSvg(selectedLong, SvgScope::FlowSelection).isEmpty() ||
        svgTextByClass(selectedLong, fullClockName) != QStringList{lane0})
        return fail("the selected-direction SVG did not print the exact shortened clock name as text");

    auto reciprocalCdc = std::make_shared<opencdc::cdc::CdcResult>(*laneCdc);
    reciprocalCdc->paths[0].srcClock.clock = ClockId{3};
    reciprocalCdc->paths[1].srcClock.clock = ClockId{1};
    auto reciprocalResult = std::make_shared<opencdc::engine::AnalysisResult>(*laneResult);
    reciprocalResult->cdc = reciprocalCdc;
    topology->setResult(reciprocalResult);
    const auto comparedLong = diagramOutputPath(QStringLiteral("full-comparison.svg"));
    if (!chooseClockDiagramAction(*topology, *canvas, 0, QStringLiteral("Compare both directions")) ||
        !topology->exportSvg(comparedLong).isEmpty())
        return fail("could not export both directions between clocks with abbreviated labels");
    auto comparedNames = svgTextByClass(comparedLong, fullClockName);
    comparedNames.sort();
    if (comparedNames != QStringList{lane0, lane1})
        return fail("the comparison SVG lost or repeated a full clock name");
    view.setResult(laneResult);
    topology->focusClock(ClockId{0});
    const auto derivedNamesDrawing = diagramOutputPath(QStringLiteral("tree-full-derived.svg"));
    if (!topology->exportSvg(derivedNamesDrawing, SvgScope::ClockContext).isEmpty())
        return fail("could not export a clock context with long derived clock names");
    auto derivedNames = svgTextByClass(derivedNamesDrawing, fullClockName);
    derivedNames.sort();
    if (derivedNames != QStringList{lane0, lane1})
        return fail("direct connections omitted or repeated an abbreviated derived clock");
    topology->focusClock(ClockId{2});
    const auto sourceNameDrawing = diagramOutputPath(QStringLiteral("tree-full-source.svg"));
    if (!topology->exportSvg(sourceNameDrawing, SvgScope::ClockContext).isEmpty() ||
        svgTextByClass(sourceNameDrawing, fullClockName) != QStringList{lane0})
        return fail("direct connections omitted the abbreviated source clock or included a sibling");
    topology->focusClock(ClockId{1});
    const auto selectedTitleDrawing = diagramOutputPath(QStringLiteral("tree-full-selected.svg"));
    if (!topology->exportSvg(selectedTitleDrawing, SvgScope::ClockContext).isEmpty() ||
        svgTextByClass(selectedTitleDrawing, clockTreeTitle) != QStringList{lane0} ||
        !svgTextByClass(selectedTitleDrawing, fullClockName).isEmpty())
        return fail("the selected clock's wrapped title lost its name or repeated it in the index");
    auto longRootClocks = std::make_shared<opencdc::clock::ClockModel>(*laneClocks);
    longRootClocks->clocks[0].name = "root." + laneClocks->clocks[1].name;
    longRootClocks->clocks[4].name = "top.u_clk_divider/" + std::string(100, 'W') + ".phase";
    const auto dividerName = QString::fromStdString(longRootClocks->clocks[4].name);
    auto longRootResult = std::make_shared<opencdc::engine::AnalysisResult>(*laneResult);
    longRootResult->clocks = longRootClocks;
    view.setResult(longRootResult);
    topology->focusClock(ClockId{0});
    const auto rootTitleDrawing = diagramOutputPath(QStringLiteral("tree-full-family.svg"));
    constexpr auto nameIndexNote = QLatin1StringView("tree-name-index-note");
    QList<QPointF> namePositions;
    if (!topology->exportSvg(rootTitleDrawing).isEmpty() ||
        svgTextByClass(rootTitleDrawing, clockTreeTitle) != QStringList{QString::fromStdString(longRootClocks->clocks[0].name)} ||
        svgTextByClass(rootTitleDrawing, fullClockName, &namePositions) != QStringList{lane0, lane1, dividerName} ||
        svgTextByClass(rootTitleDrawing, nameIndexNote) != QStringList{QStringLiteral("Full clock names below")})
        return fail("the family SVG did not display an index of abbreviated descendant names alongside its full title");
    const auto longOverview = diagramOutputPath(QStringLiteral("family-overview-long-name.svg"));
    if (!topology->exportSvg(longOverview, SvgScope::FamilyOverview).isEmpty() ||
        !svgTextByClass(longOverview, overviewNames).contains(QString::fromStdString(longRootClocks->clocks[0].name)))
        return fail("the clock family overview lost a wrapped family name");
    if (namePositions[0].x() >= namePositions[1].x() || namePositions[0].y() != namePositions[1].y() ||
        namePositions[2].x() != namePositions[0].x() || namePositions[2].y() <= namePositions[1].y())
        return fail("the wide family SVG did not group full names into two columns");
    treeFilter->setCurrentIndex(3);
    const auto filteredNamesDrawing = diagramOutputPath(QStringLiteral("tree-full-filtered.svg"));
    namePositions.clear();
    if (!topology->exportSvg(filteredNamesDrawing).isEmpty() ||
        svgTextByClass(filteredNamesDrawing, fullClockName, &namePositions) != QStringList{lane0, lane1} ||
        namePositions[0].x() != namePositions[1].x() || namePositions[0].y() >= namePositions[1].y())
        return fail("the narrow filtered SVG changed its clock scope or split the name index into columns");
    treeFilter->setCurrentIndex(0);
    auto opaqueClocks = std::make_shared<opencdc::clock::ClockModel>(*longRootClocks);
    const auto opaqueInstance = "top.<opaque>&/" + std::string(105, 'W') + ".u_osc";
    opaqueClocks->clocks[0].periodNs.reset();
    opaqueClocks->clocks[0].blackBoxSources = {{"top.osc[0]", opaqueInstance, "unknown_osc", {}},
                                               {"top.osc[1]", opaqueInstance, "unknown_osc", {}}};
    opaqueClocks->clocks[1].blackBoxSources = {{"top.ip_a", "top.u_a", "first_ip", {"opaque.v", 12, 1}},
                                               {"top.ip_b", "top.u_b", "second_ip", {"opaque.v", 13, 1}}};
    auto opaqueResult = std::make_shared<opencdc::engine::AnalysisResult>(*longRootResult);
    opaqueResult->clocks = opaqueClocks;
    view.setResult(opaqueResult);
    topology->focusClock(ClockId{0});
    const auto opaqueDrawing = diagramOutputPath(QStringLiteral("tree-black-box-instances.svg"));
    constexpr auto opaqueCardLabel = QLatin1StringView("clock-tree-black-box-label");
    constexpr auto opaqueFooterEntry = QLatin1StringView("clock-tree-black-box-instance");
    const auto oneInstance = QString::fromStdString(opaqueInstance) + QStringLiteral(" (unknown_osc) → top.osc[0], top.osc[1]");
    const auto firstSource = QStringLiteral("top.u_a (first_ip) → top.ip_a");
    const auto secondSource = QStringLiteral("top.u_b (second_ip) → top.ip_b");
    if (!topology->exportSvg(opaqueDrawing).isEmpty() ||
        svgTextByClass(opaqueDrawing, opaqueFooterEntry) != QStringList{oneInstance, firstSource, secondSource})
        return fail("the family SVG did not print full black-box names or repeated an instance for multiple output bits");
    const auto unknownPeriods = QStringLiteral("Unknown periods 1");
    constexpr auto unknownPeriodCount = QLatin1StringView("clock-tree-unknown-period-count");
    if (!summary->text().contains(unknownPeriods) ||
        svgTextByClass(opaqueDrawing, unknownPeriodCount) != QStringList{QStringLiteral("1")})
        return fail("the desktop and family SVG summaries did not count the missing period");
    const auto opaqueLabels = svgTextByClass(opaqueDrawing, opaqueCardLabel);
    if (opaqueLabels.size() != 2 || !opaqueLabels.front().contains(u'…') ||
        opaqueLabels.back() != QStringLiteral("2 black-box instances"))
        return fail("the SVG clock cards did not summarize one or several black-box instances");
    const auto items = canvas->scene()->items();
    const auto visibleOwner = std::ranges::find_if(items, [](const auto* item) {
        const auto* text = qgraphicsitem_cast<const QGraphicsSimpleTextItem*>(item);
        return text && text->text() == QStringLiteral("2 black-box instances");
    });
    if (visibleOwner == items.end() || !(*visibleOwner)->parentItem() ||
        !(*visibleOwner)->parentItem()->sceneBoundingRect().contains((*visibleOwner)->sceneBoundingRect()))
        return fail("the desktop clock card did not fit the black-box instance label");
    topology->focusClock(ClockId{1});
    auto* reviewClockSource = topology->findChild<QToolButton*>(QStringLiteral("reviewClockSource"));
    if (!reviewClockSource || !reviewClockSource->isVisible())
        return fail("the selected clock did not offer a black-box source review action");
    std::string reviewedInstance;
    const auto reviewConnection = QObject::connect(topology, &opencdc::gui::ClockTopology::blackBoxSourceRequested,
                                                    &view, [&](const auto& source) { reviewedInstance = source.instance; });
    QTimer pickSource;
    pickSource.setSingleShot(true);
    QObject::connect(&pickSource, &QTimer::timeout, topology, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu)
            return;
        const auto actions = menu->actions();
        if (actions.size() == 2 && actions[0]->text().contains(QStringLiteral("top.u_a")) &&
            actions[1]->text().contains(QStringLiteral("top.u_b"))) {
            menu->setActiveAction(actions[1]);
            sendKey(menu, Qt::Key_Return);
        }
        menu->close();
    });
    QTimer dismissSourceMenu;
    dismissSourceMenu.setSingleShot(true);
    QObject::connect(&dismissSourceMenu, &QTimer::timeout, topology, [] {
        if (auto* popup = QApplication::activePopupWidget())
            popup->close();
    });
    pickSource.start(0);
    dismissSourceMenu.start(2000);
    reviewClockSource->click();
    dismissSourceMenu.stop();
    QObject::disconnect(reviewConnection);
    if (reviewedInstance != "top.u_b")
        return fail("the clock source menu did not review the chosen black-box instance");
    topology->focusClock(ClockId{0});
    if (!screenshot.isEmpty() && project.isEmpty()) {
        QApplication::processEvents();
        if (!topology->grab().save(diagramOutputPath(QStringLiteral("tree-black-box-instances.png"))))
            return fail("could not save the clock tree with black-box instances");
    }
    topology->focusClock(ClockId{2});
    const auto opaqueContext = diagramOutputPath(QStringLiteral("tree-black-box-context.svg"));
    if (!topology->exportSvg(opaqueContext, SvgScope::ClockContext).isEmpty() ||
        svgTextByClass(opaqueContext, opaqueFooterEntry) != QStringList{firstSource, secondSource})
        return fail("the SVG clock context included black-box instances outside its direct connections");
    if (!svgTextByClass(opaqueContext, unknownPeriodCount).isEmpty())
        return fail("the context export counted the unknown period of an out-of-scope ancestor");
    // Clock-only analysis can expose missing periods before CDC results exist.
    auto periodClocks = std::make_shared<opencdc::clock::ClockModel>(*longRootClocks);
    periodClocks->clocks[2].periodNs.reset();
    auto periodResult = std::make_shared<opencdc::engine::AnalysisResult>(*longRootResult);
    periodResult->clocks = periodClocks;
    periodResult->cdc.reset();
    view.setResult(periodResult);
    topology->focusClock(ClockId{0});
    if (treeFilter->isHidden() || !summary->text().contains(QStringLiteral("href=\"clock-unknown-periods\"")))
        return fail("the clock-only family did not offer a missing-period filter");
    emit summary->linkActivated(QStringLiteral("clock-unknown-periods"));
    const auto periodDrawing = diagramOutputPath(QStringLiteral("tree-unknown-periods.svg"));
    std::set<unsigned> periodNodes;
    for (const auto* item : canvas->scene()->items()) {
        const auto id = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
        if (id.isValid())
            periodNodes.insert(id.toUInt());
    }
    if (treeFilter->currentText() != QStringLiteral("Unknown periods only") ||
        periodNodes != std::set<unsigned>{0, 1, 2} || !topology->exportSvg(periodDrawing).isEmpty() ||
        svgTextByClass(periodDrawing, unknownPeriodCount) != QStringList{QStringLiteral("1")} ||
        !svgTextByClass(periodDrawing, QLatin1StringView("clock-tree-review-count")).isEmpty())
        return fail("the missing-period tree did not isolate the unknown clock and its two ancestors");
    const auto knownFamily = families->findData(5u);
    if (knownFamily < 0)
        return fail("missing known-period control family");
    families->setCurrentIndex(knownFamily);
    if (!summary->text().contains(QStringLiteral("All clocks in this family have a reported period")) ||
        !canvas->scene()->items().isEmpty() || familySvgAction->isEnabled() || !overviewAction->isEnabled() ||
        topology->exportSvg(diagramOutputPath(QStringLiteral("empty-periods.svg"))).isEmpty())
        return fail("a family with known periods retained the previous filtered diagram");
    treeFilter->setCurrentIndex(0);
    auto sharedClocks = std::make_shared<opencdc::clock::ClockModel>(*opaqueClocks);
    const auto longSharedSignal = "top.<shared>&/" + std::string(104, 'S') + ".clk";
    sharedClocks->clocks[0].ambiguousBlackBoxSources = {{longSharedSignal, {}}};
    sharedClocks->clocks[1].ambiguousBlackBoxSources = {{"top.shared_input", {}}};
    auto sharedResult = std::make_shared<opencdc::engine::AnalysisResult>(*opaqueResult);
    sharedResult->clocks = sharedClocks;
    view.setResult(sharedResult);
    topology->focusClock(ClockId{0});
    const auto sharedDrawing = diagramOutputPath(QStringLiteral("tree-black-box-unconfirmed.svg"));
    constexpr auto unconfirmedLabel = QLatin1StringView("clock-tree-black-box-unconfirmed");
    constexpr auto unconfirmedSignal = QLatin1StringView("clock-tree-black-box-signal");
    const auto warning = QStringLiteral("Black-box driver unconfirmed");
    if (!topology->exportSvg(sharedDrawing).isEmpty() ||
        svgTextByClass(sharedDrawing, unconfirmedLabel) != QStringList{warning, warning} ||
        svgTextByClass(sharedDrawing, unconfirmedSignal) !=
            QStringList{QString::fromStdString(longSharedSignal), QStringLiteral("top.shared_input")} ||
        !svgTextByClass(sharedDrawing, QLatin1StringView("clock-tree-summary")).join(u' ').contains(
            QStringLiteral("Clocks with unconfirmed drivers 2")) ||
        svgTextByClass(sharedDrawing, opaqueFooterEntry) != QStringList{oneInstance, firstSource, secondSource})
        return fail("the family SVG did not separate unconfirmed sources from identified black-box instances");
    const auto sharedItems = canvas->scene()->items();
    const auto paintedWarning = std::ranges::find_if(sharedItems, [&warning](const auto* item) {
        const auto* text = qgraphicsitem_cast<const QGraphicsSimpleTextItem*>(item);
        return text && text->text() == warning && text->brush().color() == QColor(QStringLiteral("#963f14"));
    });
    if (paintedWarning == sharedItems.end() || !(*paintedWarning)->parentItem() ||
        !(*paintedWarning)->parentItem()->sceneBoundingRect().contains((*paintedWarning)->sceneBoundingRect()))
        return fail("the desktop clock card did not fit its unconfirmed-driver warning");
    topology->focusClock(ClockId{2});
    const auto sharedContext = diagramOutputPath(QStringLiteral("tree-black-box-unconfirmed-context.svg"));
    if (!topology->exportSvg(sharedContext, SvgScope::ClockContext).isEmpty() ||
        svgTextByClass(sharedContext, unconfirmedLabel) != QStringList{warning} ||
        svgTextByClass(sharedContext, unconfirmedSignal) != QStringList{QStringLiteral("top.shared_input")})
        return fail("the SVG clock context did not limit unconfirmed sources to its direct connections");

    auto sharedClockOnly = std::make_shared<opencdc::engine::AnalysisResult>(*sharedResult);
    sharedClockOnly->cdc.reset();
    view.setResult(sharedClockOnly);
    diagram->setCurrentIndex(overviewMode);
    const int driverFilter = overviewStatus->findText(QStringLiteral("Unconfirmed drivers"));
    constexpr int driverColumn = 7;
    const auto sharedRootName = QString::fromStdString(sharedClocks->clocks[0].name);
    const auto sharedFamilies = overviewTable->findItems(sharedRootName, Qt::MatchExactly);
    const auto unaffectedFamilies = overviewTable->findItems(QStringLiteral("virtual_rx"), Qt::MatchExactly);
    if (driverFilter < 0 || !overviewStatus->model()->index(driverFilter, 0).flags().testFlag(Qt::ItemIsEnabled) ||
        overviewTable->isColumnHidden(driverColumn) || sharedFamilies.size() != 1 || unaffectedFamilies.size() != 1 ||
        sharedFamilies.front()->text(driverColumn) != QStringLiteral("2") ||
        unaffectedFamilies.front()->text(driverColumn) != QStringLiteral("0"))
        return fail("the clock-only overview did not count unconfirmed drivers separately by family");
    overviewTable->setCurrentItem(unaffectedFamilies.front());
    emit overviewTable->itemActivated(unaffectedFamilies.front(), driverColumn);
    if (reviewOverviewDrivers->isVisible() || diagram->currentIndex() != overviewMode)
        return fail("a family with no unconfirmed driver opened driver review");
    overviewStatus->setCurrentIndex(driverFilter);
    const auto driverOverview = diagramOutputPath(QStringLiteral("family-overview-unconfirmed-drivers.svg"));
    constexpr auto overviewDrivers = QLatin1StringView("clock-family-overview-drivers");
    if (!unaffectedFamilies.front()->isHidden() || overviewTable->currentItem() != sharedFamilies.front() ||
        !reviewOverviewDrivers->isVisible() ||
        !topology->exportSvg(driverOverview, SvgScope::FilteredFamilyOverview).isEmpty() ||
        svgTextByClass(driverOverview, overviewNames) != QStringList{sharedRootName} ||
        svgTextByClass(driverOverview, overviewDrivers) != QStringList{QStringLiteral("2")})
        return fail("the driver filter did not preserve the same family and count in the desktop and SVG");
    overviewSearch->setText(QStringLiteral("virtual"));
    if (reviewOverviewDrivers->isVisible() || overviewMatchCount->text() != QStringLiteral("No matching clock families"))
        return fail("an empty search and driver-filter intersection left a hidden driver review available");
    overviewSearch->clear();
    bool offeredClocks = false;
    QTimer pickDriver;
    pickDriver.setSingleShot(true);
    QObject::connect(&pickDriver, &QTimer::timeout, topology, [&] {
        for (auto* menu : topology->findChildren<QMenu*>()) {
            if (!menu->isVisible())
                continue;
            const auto actions = menu->actions();
            const auto candidate = std::ranges::find_if(actions, [&](const auto* action) {
                return QString(action->text()).replace(QStringLiteral("&&"), QStringLiteral("&")) == lane0;
            });
            if (actions.size() == 2 && candidate != actions.end() &&
                (*candidate)->toolTip().contains(QStringLiteral("top.shared_input"))) {
                offeredClocks = true;
                menu->setActiveAction(*candidate);
                sendKey(menu, Qt::Key_Return);
            }
            menu->close();
        }
    });
    QTimer dismissDriverMenu;
    dismissDriverMenu.setSingleShot(true);
    QObject::connect(&dismissDriverMenu, &QTimer::timeout, topology, [&] {
        if (auto* popup = QApplication::activePopupWidget())
            popup->close();
    });
    pickDriver.start(0);
    dismissDriverMenu.start(2000);
    reviewOverviewDrivers->click();
    dismissDriverMenu.stop();
    if (!offeredClocks || !selectedClock(ClockId{1}) || !showsName(lane0))
        return fail("reviewing multiple drivers did not offer and locate the selected clock");
    diagram->setCurrentIndex(overviewMode);
    if (overviewStatus->currentIndex() != driverFilter || !reviewOverviewDrivers->isVisible())
        return fail("returning to the overview did not restore the driver filter");
    view.setResult(longRootResult);
    if (overviewStatus->currentIndex() != 0 || !overviewTable->isColumnHidden(driverColumn) ||
        reviewOverviewDrivers->isVisible())
        return fail("reanalyzing without unconfirmed drivers left a stale driver filter or action");

    view.clear();
    if (!treeSearch->text().isEmpty() || locate->isEnabled() || clockCompletions->completionCount() != 0 ||
        flowSelection->isVisible())
        return fail("clearing the project left stale clock searches, suggestions, or direction details");
    view.setResult(result);
    if (!chooseClockDiagramAction(*topology, *canvas, 3, QStringLiteral("Review relation from master")) ||
        tabs->currentWidget() != view.matrix()->parentWidget() ||
        view.matrix()->currentIndex() != view.matrix()->model()->index(0, 3) ||
        !evidence->toPlainText().contains(QStringLiteral("generator period conflict")))
        return fail("reviewing a clock master link did not open its timing relation");
    emit topology->relationRequested(2, -1);
    emit topology->relationRequested(-1, 1);
    if (view.matrix()->currentIndex() != view.matrix()->model()->index(2, 1))
        return fail("using individual clocks did not retain the opposite side of the selected relation");
    tabs->setCurrentWidget(topology);

    const QTemporaryDir dir;
    const auto path = dir.filePath(QStringLiteral("clock-family.svg"));
    if (!dir.isValid() || !topology->exportSvg(path).isEmpty())
        return fail("clock tree SVG export failed");
    const auto read = [&] {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    const auto original = read();
    constexpr auto sourceChainClass = "class=\"clock-tree-source-chain\"";
    const auto renderedSourceChain = [&] {
        for (const auto* item : canvas->scene()->items())
            if (const auto* trace = qgraphicsitem_cast<const QGraphicsPathItem*>(item); trace && item->zValue() < 0)
                return trace->path();
        return QPainterPath{};
    };
    const auto clockCardBounds = [&](ClockId clock) {
        for (const auto* item : canvas->scene()->items()) {
            const auto id = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
            if (id.isValid() && id.toUInt() == clock.index())
                if (const auto* card = qgraphicsitem_cast<const QGraphicsPathItem*>(item))
                    return card->path().boundingRect();
        }
        return QRectF{};
    };
    const auto svgRoot = original.first(original.indexOf('>') + 1);
    if (!svgRoot.contains("viewBox=") || !svgRoot.contains("width=") || !svgRoot.contains("height=") ||
        !svgRoot.contains("style=\"max-width:100%;max-height:100%;height:auto\""))
        return fail("the clock tree SVG did not retain intrinsic dimensions and a viewport fit");
    if (!original.contains("REF &amp; OSC") || !original.contains("125 MHz") || !original.contains("26 regs") ||
        !original.contains("5 clocks shown · 26 clock-register assignments") || !original.contains(">Source link</text>") ||
        !original.contains(">Timing to verify</text>") || !original.contains("top.clock_distribution/generated_system_clock") ||
        original.contains(">top.clock_distribution/generated_system_clock</text>") || original.contains("…") ||
        original.contains("Full clock names") ||
        !original.contains("generator period conflict") || original.count("stroke-dasharray") != 3 ||
        original.count("<polygon") != 4 ||
        original.count("Period unverified") != 4 ||
        original.contains("31.25 MHz") || original.contains("virtual_rx") || original.contains(sourceChainClass) ||
        !renderedSourceChain().isEmpty())
        return fail("clock tree SVG lost clock evidence or presented a disputed period as verified");
    constexpr auto timingReason = QLatin1StringView("clock-timing-reason");
    constexpr auto timingCount = QLatin1StringView("clock-tree-timing-count");
    constexpr auto timingReasons = QLatin1StringView("clock-tree-timing-reasons");
    constexpr auto timingClock = QLatin1StringView("clock-tree-timing-clock");
    constexpr auto timingMore = QLatin1StringView("clock-tree-timing-more");
    constexpr auto timingName = QLatin1StringView("clock-tree-timing-name");
    constexpr auto violationCount = QLatin1StringView("clock-tree-violation-count");
    constexpr auto reviewCount = QLatin1StringView("clock-tree-review-count");
    const auto generatorReasons = QStringList{QStringLiteral("Generator period unverified"),
                                               QStringLiteral("Upstream timing unverified")};
    const auto generatorClocks = QStringList{QStringLiteral("candidate — Generator period unverified"),
                                              QStringLiteral("candidate_div — Upstream timing unverified")};
    if (svgTextByClass(path, timingReason) != generatorReasons ||
        svgTextByClass(path, timingCount) != QStringList{QStringLiteral("2")} ||
        svgTextByClass(path, timingClock) != generatorClocks || !svgTextByClass(path, timingMore).isEmpty() ||
        !svgTextByClass(path, violationCount).isEmpty() || !svgTextByClass(path, reviewCount).isEmpty())
        return fail("the family SVG timing summary or generator and downstream evidence was incorrect");
    view.setActiveProject({opencdc::fromUtf8(path.toStdString())});
    if (!topology->exportSvg(path).contains(QStringLiteral("would overwrite project input")) ||
        !topology->exportSvg(path, SvgScope::FamilyOverview).contains(QStringLiteral("would overwrite project input")) || read() != original)
        return fail("clock tree SVG export did not protect the active project file");
    view.setActiveProject({});
    if (contextAction->isEnabled() || topology->exportSvg(path, SvgScope::ClockContext).isEmpty() || read() != original)
        return fail("clock context export was available without a selected clock");
    const auto timingOverview = diagramOutputPath(QStringLiteral("family-overview-clock-only.svg"));
    if (!button->menu() || !button->menu()->actions().contains(overviewAction) || !overviewAction->isEnabled() ||
        !topology->exportSvg(timingOverview, SvgScope::FamilyOverview).isEmpty() ||
        svgTextByClass(timingOverview, overviewNames) != QStringList{QStringLiteral("REF & OSC"),
            QStringLiteral("cycle_a"), QStringLiteral("cycle_b"), QStringLiteral("virtual_rx")} ||
        svgTextByClass(timingOverview, overviewClocks) != QStringList{QStringLiteral("5"),
            QStringLiteral("1"), QStringLiteral("1"), QStringLiteral("1")} ||
        svgTextByClass(timingOverview, overviewTiming) != QStringList{QStringLiteral("2"),
            QStringLiteral("1"), QStringLiteral("1"), QStringLiteral("0")} ||
        !svgTextByClass(timingOverview, overviewViolations).isEmpty() ||
        !svgTextByClass(timingOverview, overviewReview).isEmpty())
        return fail("the clock-only overview did not rank and show every family without CDC counts");
    diagram->setCurrentIndex(overviewMode);
    const auto visibleOverviewNames = [&] {
        QStringList names;
        for (int row = 0; row < overviewTable->topLevelItemCount(); ++row) {
            const auto* item = overviewTable->topLevelItem(row);
            if (!item->isHidden())
                names << item->text(0);
        }
        return names;
    };
    if (!overviewTable->isVisible() || canvas->isVisible() || overviewTable->topLevelItemCount() != 4 ||
        reviewOverviewFamily->isVisible() ||
        !overviewTable->isColumnHidden(3) || !overviewTable->isColumnHidden(4) ||
        diagram->model()->index(1, 0).flags().testFlag(Qt::ItemIsEnabled) ||
        !overviewTable->currentItem() || overviewTable->currentItem()->text(0) != QStringLiteral("REF & OSC") ||
        !button->isEnabled() || button->menu() || button->popupMode() == QToolButton::MenuButtonPopup)
        return fail("the desktop family overview was unavailable or showed CDC counts before CDC analysis");
    if (!overviewSearch->isVisible() || !overviewStatus->isVisible() || overviewMatchCount->isVisible() ||
        overviewStatus->model()->index(2, 0).flags().testFlag(Qt::ItemIsEnabled) ||
        overviewStatus->model()->index(3, 0).flags().testFlag(Qt::ItemIsEnabled))
        return fail("clock-only overview offered CDC filters or hid the family search");
    overviewSearch->setText(QStringLiteral("  VIRTUAL  "));
    if (visibleOverviewNames() != QStringList{QStringLiteral("virtual_rx")} ||
        overviewMatchCount->text() != QStringLiteral("1 of 4 families") || !overviewMatchCount->isVisible())
        return fail("family search did not match a case-insensitive literal name");
    overviewStatus->setCurrentIndex(1);
    if (!visibleOverviewNames().isEmpty() || overviewMatchCount->text() != QStringLiteral("No matching clock families") ||
        openOverviewFamily->isEnabled() || reviewOverviewTiming->isEnabled())
        return fail("an empty intersection left a hidden family available to open");
    constexpr auto filteredSummary = QLatin1StringView("filtered-clock-family-summary");
    constexpr auto filteredCriteria = QLatin1StringView("filtered-clock-family-criteria");
    const auto emptyFilteredSvg = diagramOutputPath(QStringLiteral("family-overview-empty-filter.svg"));
    const auto longQuery = QStringLiteral("missing <&> ") + QString(115, u'W');
    overviewSearch->setText(longQuery);
    if (!topology->exportSvg(emptyFilteredSvg, SvgScope::FilteredFamilyOverview).isEmpty() ||
        !svgTextByClass(emptyFilteredSvg, overviewNames).isEmpty() ||
        svgTextByClass(emptyFilteredSvg, filteredSummary) !=
            QStringList{QStringLiteral("No matching clock families · 4 in project")} ||
        svgTextByClass(emptyFilteredSvg, filteredCriteria) !=
            QStringList{QStringLiteral("Search “%1” · Status Clocks to verify").arg(longQuery)})
        return fail("the empty overview SVG lost its filter criteria or included hidden families");
    overviewSearch->setText(QStringLiteral("ref"));
    if (visibleOverviewNames() != QStringList{QStringLiteral("REF & OSC")})
        return fail("the timing filter did not find the family matching the search");
    if (!reviewOverviewTiming->isVisible() || !reviewOverviewTiming->isEnabled() ||
        reviewOverviewTiming->text() != QStringLiteral("Timing review (2)"))
        return fail("the clock-only overview did not offer timing review");
    reviewOverviewTiming->click();
    constexpr auto familyTimingSummary = QLatin1StringView("clock-family-timing-summary");
    constexpr auto familyTimingNames = QLatin1StringView("clock-family-timing-name");
    constexpr auto familyTimingReasons = QLatin1StringView("clock-family-timing-reason");
    constexpr auto familyTimingSources = QLatin1StringView("clock-family-timing-source");
    const auto timingRow = [&](int index) {
        const auto* row = timingOverviewTable->topLevelItem(index);
        return row ? QStringList{row->text(0), row->text(1), row->text(2)} : QStringList{};
    };
    if (!timingOverviewTable->isVisible() || overviewTable->isVisible() || !backToOverviewFamilies->isVisible() ||
        !locateOverviewTiming->isEnabled() || reviewOverviewTiming->isVisible() || overviewSearch->isVisible() ||
        !button->isEnabled() || timingOverviewTable->topLevelItemCount() != 2 ||
        timingRow(0) != QStringList{QStringLiteral("candidate"), QStringLiteral("Generator period unverified"),
                                    QStringLiteral("REF & OSC")} ||
        timingRow(1) != QStringList{QStringLiteral("candidate_div"), QStringLiteral("Upstream timing unverified"),
                                    QStringLiteral("candidate")})
        return fail("the family timing review did not show the affected clocks, causes and direct sources");
    if (timingOverviewTable->columnWidth(0) <= timingOverviewTable->fontMetrics().horizontalAdvance(timingRow(1).front()) ||
        !Qt::mightBeRichText(summary->text()) ||
        QTextDocumentFragment::fromHtml(summary->text()).toPlainText() != QStringLiteral("REF & OSC · Clocks to verify (2)"))
        return fail("the timing review truncated a short clock name or displayed raw character escapes");
    const auto timingReviewSvg = diagramOutputPath(QStringLiteral("family-timing-review.svg"));
    if (!button->menu() || !button->menu()->actions().contains(overviewAction) || !overviewAction->isEnabled() ||
        !topology->exportSvg(timingReviewSvg, SvgScope::FamilyTimingReview).isEmpty() ||
        svgTextByClass(timingReviewSvg, familyTimingSummary) != QStringList{QStringLiteral("REF & OSC · Clocks to verify (2)")} ||
        svgTextByClass(timingReviewSvg, familyTimingNames) != QStringList{timingRow(0)[0], timingRow(1)[0]} ||
        svgTextByClass(timingReviewSvg, familyTimingReasons) != generatorReasons ||
        svgTextByClass(timingReviewSvg, familyTimingSources) != QStringList{timingRow(0)[2], timingRow(1)[2]})
        return fail("the timing review SVG lost its family, clock names, reasons or direct sources");
    view.setActiveProject({opencdc::fromUtf8(timingReviewSvg.toStdString())});
    if (!topology->exportSvg(timingReviewSvg, SvgScope::FamilyTimingReview).contains(
            QStringLiteral("would overwrite project input")))
        return fail("timing review SVG export did not protect the active project file");
    view.setActiveProject({});
    backToOverviewFamilies->click();
    if (!overviewTable->isVisible() || timingOverviewTable->isVisible() ||
        overviewTable->currentItem()->text(0) != QStringLiteral("REF & OSC") ||
        !button->menu() || !button->menu()->actions().contains(overviewAction) ||
        topology->exportSvg(timingReviewSvg, SvgScope::FamilyTimingReview).isEmpty())
        return fail("returning from timing review lost the selected clock family");
    if (overviewSearch->text() != QStringLiteral("ref") || overviewStatus->currentIndex() != 1 ||
        visibleOverviewNames() != QStringList{QStringLiteral("REF & OSC")})
        return fail("returning from timing review reset the family overview filters");
    overviewSearch->clear();
    overviewStatus->setCurrentIndex(0);
    if (button->menu() || topology->exportSvg(emptyFilteredSvg, SvgScope::FilteredFamilyOverview).isEmpty())
        return fail("the filtered SVG scope remained available after clearing the filters");
    auto wrappedTimingClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    wrappedTimingClocks->clocks[3].name = "top.<root>&/" + std::string(110, 'W');
    const auto wrappedName = QString::fromStdString(wrappedTimingClocks->clocks[3].name);
    auto wrappedTimingResult = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    wrappedTimingResult->clocks = wrappedTimingClocks;
    view.setResult(wrappedTimingResult);
    reviewOverviewTiming->click();
    const auto wrappedTimingSvg = diagramOutputPath(QStringLiteral("family-timing-wrapped.svg"));
    if (!topology->exportSvg(wrappedTimingSvg, SvgScope::FamilyTimingReview).isEmpty() ||
        svgTextByClass(wrappedTimingSvg, familyTimingNames) != QStringList{wrappedName, QStringLiteral("candidate_div")} ||
        svgTextByClass(wrappedTimingSvg, familyTimingSources) != QStringList{QStringLiteral("REF & OSC"), wrappedName})
        return fail("the timing review SVG clipped a long clock or direct source name");
    view.setResult(result);
    backToOverviewFamilies->click();
    overviewSearch->setText(QStringLiteral("ref"));
    sendKey(overviewSearch, Qt::Key_Return);
    if (diagram->currentIndex() != 0 || overviewTable->isVisible() || !canvas->isVisible() ||
        !families->isEnabled() || !selectedClock(ClockId{0}))
        return fail("returning to the clock tree did not restore its diagram controls");
    diagram->setCurrentIndex(overviewMode);
    constexpr int matchColumn = 5;
    constexpr auto overviewMatch = QLatin1StringView("clock-family-overview-match");
    const auto unfilteredFamilyWidth = overviewTable->columnWidth(0);
    overviewSearch->setText(QStringLiteral(" CANDIDATE "));
    QApplication::processEvents();
    if (visibleOverviewNames() != QStringList{QStringLiteral("REF & OSC")} ||
        overviewTable->isColumnHidden(matchColumn) || !overviewTable->currentItem() ||
        overviewTable->currentItem()->text(matchColumn) != QStringLiteral("candidate (+1)") ||
        openOverviewFamily->text() != QStringLiteral("Open matching clock") ||
        overviewTable->horizontalScrollBar()->maximum() != 0)
        return fail("family search did not show the exact derived clock and the additional match");
    openOverviewFamily->click();
    if (diagram->currentIndex() != 0 || !selectedClock(ClockId{3}))
        return fail("opening a family search match did not select the generated clock");
    diagram->setCurrentIndex(overviewMode);
    overviewSearch->setText(QStringLiteral("candidate_DIV"));
    const auto filteredClockSvg = diagramOutputPath(QStringLiteral("family-overview-derived-clock.svg"));
    if (!overviewTable->currentItem() || overviewTable->currentItem()->text(matchColumn) != QStringLiteral("candidate_div") ||
        !topology->exportSvg(filteredClockSvg, SvgScope::FilteredFamilyOverview).isEmpty() ||
        svgTextByClass(filteredClockSvg, overviewNames) != QStringList{QStringLiteral("REF & OSC")} ||
        svgTextByClass(filteredClockSvg, overviewMatch) != QStringList{QStringLiteral("Matching clock: candidate_div")})
        return fail("the filtered SVG lost the matched generated clock or its family");
    if (!screenshot.isEmpty()) {
        QApplication::processEvents();
        if (!topology->grab().save(diagramOutputPath(QStringLiteral("family-overview-derived-clock.png"))))
            return fail("could not save the derived-clock search preview");
    }
    sendKey(overviewSearch, Qt::Key_Return);
    if (diagram->currentIndex() != 0 || !selectedClock(ClockId{4}))
        return fail("the search keyboard shortcut did not open the matched generated clock");
    diagram->setCurrentIndex(overviewMode);
    view.setResult(wrappedTimingResult);
    overviewSearch->setText(QStringLiteral("top.<root>&/"));
    if (!overviewTable->currentItem() || overviewTable->currentItem()->text(matchColumn) != wrappedName ||
        !topology->exportSvg(filteredClockSvg, SvgScope::FilteredFamilyOverview).isEmpty() ||
        svgTextByClass(filteredClockSvg, overviewMatch) != QStringList{QStringLiteral("Matching clock: %1").arg(wrappedName)})
        return fail("family search lost part of a long clock name or escaped characters in its SVG");
    view.setResult(result);
    overviewSearch->clear();
    if (!overviewTable->isColumnHidden(matchColumn) || visibleOverviewNames().size() != 4 ||
        overviewTable->columnWidth(0) != unfilteredFamilyWidth)
        return fail("clearing the clock search did not restore the unfiltered family table");
    topology->focusClock(ClockId{3});
    if (!button->menu() || !button->menu()->actions().contains(contextAction) ||
        !topology->exportSvg(path, SvgScope::ClockContext).isEmpty())
        return fail("selecting a clock did not provide its direct-connections export");
    const auto candidateSvg = read();
    if (!candidateSvg.contains(">Direct source</text>") || !candidateSvg.contains(">Selected clock</text>") ||
        !candidateSvg.contains(">Directly derived</text>") || !candidateSvg.contains("Clock context for candidate") ||
        !candidateSvg.contains(">REF &amp; OSC</text>") || !candidateSvg.contains(">candidate_div</text>") ||
        !candidateSvg.contains("generator period conflict") || candidateSvg.contains("sysclk90") ||
        candidateSvg.count("<polygon") != 2 || candidateSvg.count("stroke-dasharray") != 3 ||
        candidateSvg.count(sourceChainClass) != 1 || !candidateSvg.contains(">Selected source chain</text>") ||
        candidateSvg.count("stroke-width=\"3.4\"") != 1)
        return fail("the clock context did not preserve the selected clock, direct neighbors or timing evidence");
    if (svgTextByClass(path, timingReason) != generatorReasons ||
        svgTextByClass(path, timingCount) != QStringList{QStringLiteral("2")} ||
        svgTextByClass(path, timingClock) != generatorClocks)
        return fail("the direct-connections SVG lost the selected clock's and child's timing reasons");
    view.setActiveProject({opencdc::fromUtf8(path.toStdString())});
    if (!topology->exportSvg(path, SvgScope::ClockContext).contains(QStringLiteral("would overwrite project input")) ||
        read() != candidateSvg)
        return fail("clock context export overwrote a protected project input");
    view.setActiveProject({});
    topology->focusClock(ClockId{4});
    const auto rootBounds = clockCardBounds(ClockId{0});
    const auto sourceBounds = clockCardBounds(ClockId{3});
    const auto leafBounds = clockCardBounds(ClockId{4});
    const auto branchX = (rootBounds.right() + sourceBounds.left()) / 2;
    QPainterPath expectedChain;
    expectedChain.moveTo(sourceBounds.right(), sourceBounds.center().y());
    expectedChain.lineTo(leafBounds.left(), leafBounds.center().y());
    expectedChain.moveTo(rootBounds.right(), rootBounds.center().y());
    expectedChain.lineTo(branchX, rootBounds.center().y());
    expectedChain.lineTo(branchX, sourceBounds.center().y());
    expectedChain.lineTo(sourceBounds.left(), sourceBounds.center().y());
    const auto chainSvg = diagramOutputPath(QStringLiteral("tree-source-chain.svg"));
    if (leafBounds.isEmpty() || renderedSourceChain() != expectedChain ||
        !topology->exportSvg(chainSvg).isEmpty())
        return fail("the source trace did not follow the selected branch through its shared trunk");
    QFile tracedDrawing(chainSvg);
    if (!tracedDrawing.open(QIODevice::ReadOnly))
        return fail("could not read the SVG source chain");
    const auto tracedSvg = tracedDrawing.readAll();
    if (tracedSvg.count(sourceChainClass) != 2 || tracedSvg.count("stroke-dasharray") != 3 ||
        tracedSvg.lastIndexOf(sourceChainClass) > tracedSvg.indexOf("<polygon"))
        return fail("the SVG source trace changed the uncertainty markers or covered the original arrows");

    topology->focusClock(ClockId{0});
    if (!renderedSourceChain().isEmpty() || !topology->exportSvg(path, SvgScope::ClockContext).isEmpty())
        return fail("could not export a selected clock with multiple directly derived children");
    const auto rootContext = read();
    if (!rootContext.contains("Direct sources 0 · Directly derived 2") || rootContext.contains(">Direct source</text>") ||
        !rootContext.contains("top.clock_distribution/generated_system_clock") ||
        !rootContext.contains(">candidate</text>") || rootContext.contains("candidate_div") ||
        rootContext.count("<polygon") != 2 || rootContext.contains(sourceChainClass))
        return fail("root clock context omitted a direct child or included a deeper descendant");
    if (svgTextByClass(path, timingReason) != QStringList{generatorReasons.front()} ||
        svgTextByClass(path, timingCount) != QStringList{QStringLiteral("1")} ||
        svgTextByClass(path, timingClock) != QStringList{generatorClocks.front()})
        return fail("root clock context showed a timing reason for a clock outside the diagram");

    auto issueClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    issueClocks->clocks[1].masterTimingIssue = opencdc::clock::MasterTimingIssue::MuxSelection;
    issueClocks->clocks[2].masterTimingIssue = opencdc::clock::MasterTimingIssue::RegisterPeriodConflict;
    issueClocks->clocks[4].generatorPeriodUnverified = true; // Propagated from clock 3.
    issueClocks->clocks[5].periodNs.reset();
    auto issueResult = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    issueResult->clocks = issueClocks;
    view.setResult(issueResult);
    topology->focusClock(ClockId{0});
    const auto muxReason = QStringLiteral("Clock mux selection unverified");
    const auto captureReason = QStringLiteral("Period conflicts with capture rate");
    const auto sceneItems = canvas->scene()->items();
    for (const auto& reason : {muxReason, captureReason}) {
        if (!std::ranges::any_of(sceneItems, [&](const QGraphicsItem* item) {
                const auto* text = qgraphicsitem_cast<const QGraphicsSimpleTextItem*>(item);
                return text && text->parentItem() && text->text() == reason &&
                       text->parentItem()->sceneBoundingRect().contains(text->sceneBoundingRect());
            }))
            return fail("the on-screen reason was missing or extended outside its clock card");
    }
    const auto timingDrawing = diagramOutputPath(QStringLiteral("tree-timing-reasons.svg"));
    if (!topology->exportSvg(timingDrawing).isEmpty() ||
        svgTextByClass(timingDrawing, timingReason) !=
            QStringList{muxReason, generatorReasons.front(), captureReason, generatorReasons.back()} ||
        svgTextByClass(timingDrawing, timingCount) != QStringList{QStringLiteral("4")} ||
        svgTextByClass(timingDrawing, timingClock) != QStringList{
            QStringLiteral("top.clock_distribution/generated_system_clock — Clock mux selection unverified"),
            generatorClocks.front(), QStringLiteral("sysclk90 — Period conflicts with capture rate"),
            generatorClocks.back()})
        return fail("the family SVG did not display local master timing issues at the affected clocks");
    topology->focusClock(ClockId{6});
    if (!topology->exportSvg(path).isEmpty() || svgTextByClass(path, timingReason) !=
            QStringList{QStringLiteral("Master clock cycle")})
        return fail("the detached cycle root was assigned a different timing reason");
    topology->focusClock(ClockId{5});
    if (!topology->exportSvg(path).isEmpty() || !read().contains(">Period unknown ·") ||
        !svgTextByClass(path, timingReason).isEmpty() || !svgTextByClass(path, timingClock).isEmpty())
        return fail("the SVG assigned a timing issue to an unaffected clock with no period evidence");

    auto busyClocks = std::make_shared<opencdc::clock::ClockModel>();
    busyClocks->clocks.resize(8);
    busyClocks->clocks[0].name = "oscillator";
    for (std::size_t i = 1; i < busyClocks->clocks.size(); ++i) {
        auto& clock = busyClocks->clocks[i];
        clock.name = "review_" + std::to_string(i);
        clock.master = ClockId{0};
        clock.masterTimingIssue = opencdc::clock::MasterTimingIssue::MuxSelection;
    }
    const auto longTimingName = QStringLiteral("divider/") + QString(100, QLatin1Char('W')) + QStringLiteral(".clk");
    busyClocks->clocks[6].name = longTimingName.toStdString();
    busyClocks->clocks[7].name = "review_7<&>";
    busyClocks->initRelations();
    auto busyResult = std::make_shared<opencdc::engine::AnalysisResult>();
    busyResult->clocks = busyClocks;
    view.setResult(busyResult);
    topology->focusClock(ClockId{7});
    const auto timingOverflow = diagramOutputPath(QStringLiteral("tree-timing-overflow.svg"));
    if (!topology->exportSvg(timingOverflow).isEmpty())
        return fail("could not export the clock timing index with additional entries");
    QList<QPointF> headerPositions;
    QList<QPointF> footerPositions;
    const auto headingEntries = svgTextByClass(timingOverflow, timingClock, &headerPositions);
    const auto footerNames = svgTextByClass(timingOverflow, timingName, &footerPositions);
    if (headingEntries.size() != 5 || headingEntries.front() != QStringLiteral("review_7<&> — ") + muxReason ||
        footerNames != QStringList{QStringLiteral("review_5"), longTimingName} ||
        !svgTextByClass(timingOverflow, fullClockName).isEmpty() ||
        svgTextByClass(timingOverflow, timingCount) != QStringList{QStringLiteral("7")} ||
        svgTextByClass(timingOverflow, timingReasons) != QStringList{QStringLiteral("7 × Clock mux selection unverified")} ||
        svgTextByClass(timingOverflow, timingMore) != QStringList{QStringLiteral("More clocks to verify below (2)")} ||
        headerPositions.back().y() >= footerPositions.front().y())
        return fail("the timing index did not prioritize the selected clock or keep complete names in its footer");
    topology->focusClock(ClockId{6});
    if (!topology->exportSvg(path).isEmpty() ||
        svgTextByClass(path, timingClock).value(0) != longTimingName + QStringLiteral(" — ") + muxReason)
        return fail("the SVG did not wrap the selected long clock name in the timing index");

    view.setResult(result);
    topology->focusClock(ClockId{0});

    const auto displayedClocks = [&] {
        std::set<unsigned> ids;
        for (const auto* item : canvas->scene()->items()) {
            const auto id = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
            if (id.isValid())
                ids.insert(id.toUInt());
        }
        return ids;
    };
    topology->focusClock(ClockId{3});
    canvas->zoomBy(1.3);
    QApplication::processEvents();
    const auto fullView = canvas->savedView();
    auto* fullScene = canvas->scene();
    const auto restoredFamilyView = [&] {
        const auto restored = canvas->savedView();
        return canvas->scene() == fullScene && fullView && restored && displayedClocks().size() == 5 &&
               qAbs(restored->scale - fullView->scale) <= 0.001 &&
               QLineF(restored->center, fullView->center).length() <= 3;
    };
    contextView->click();
    QApplication::processEvents();
    if (!fullView || canvas->scene() == fullScene || displayedClocks() != std::set<unsigned>{0, 3, 4} ||
        !highlightedClock(ClockId{3}) || !button->menu() || !button->menu()->actions().contains(familySvgAction) ||
        !summary->text().contains(QStringLiteral("Direct sources 1 · Directly derived 1")))
        return fail("direct connections did not show the selected clock, its neighbors and export choices");
    auto* columnBar = canvas->findChild<QWidget*>(QStringLiteral("schematicColumnHeadings"));
    if (!columnBar || !columnBar->isVisible() || columnBar->findChildren<QLabel*>().size() != 3 ||
        columnBar->geometry().bottom() + 1 != canvas->viewport()->geometry().top())
        return fail("the source, selected and derived headings did not appear above the graph");
    contextView->click();
    QApplication::processEvents();
    if (!restoredFamilyView() || columnBar->isVisible())
        return fail("exiting direct connections changed the family zoom or position");
    contextView->click();
    emit canvas->nodeClicked(4);
    if (canvas->scene() == fullScene || displayedClocks() != std::set<unsigned>{3, 4} || !selectedClock(ClockId{4}))
        return fail("activating a neighbor did not move the scope and register selection to that clock");
    view.setResult(std::make_shared<opencdc::engine::AnalysisResult>(*result));
    if (canvas->scene() == fullScene || !highlightedClock(ClockId{4}) ||
        displayedClocks() != std::set<unsigned>{3, 4})
        return fail("rerunning lost the selected clock's direct-connections view");
    contextView->click();
    QApplication::processEvents();
    if (!restoredFamilyView())
        return fail("returning from direct connections did not restore the family zoom and position");
    contextView->click();
    treeSearch->setText(QStringLiteral("virtual_rx"));
    locate->click();
    if (canvas->scene() == fullScene || !selectedClock(ClockId{5}) || displayedClocks() != std::set<unsigned>{5})
        return fail("locating a clock in another family did not update the context view");
    families->setCurrentIndex(families->findText(QStringLiteral("REF & OSC (5 clocks)")));
    if (canvas->scene() != fullScene || contextView->isEnabled() || displayedClocks().size() != 5)
        return fail("manually switching families kept a context without a selected clock");
    topology->focusClock(ClockId{0});

    const auto virtualFamily = families->findText(QStringLiteral("virtual_rx (1 clocks)"));
    const auto cycle = families->findText(QStringLiteral("cycle_a (1 clocks)"));
    if (virtualFamily < 0 || cycle < 0)
        return fail("virtual and cyclic clocks must be independently accessible");
    for (const auto& name : {QStringLiteral("candidate"), QStringLiteral("candidate_div"), QStringLiteral("cycle_a")}) {
        nextReview->click();
        if (!view.tree()->currentItem() || view.tree()->currentItem()->text(0) != name)
            return fail("timing review navigation did not select the next clock in or beyond the family");
    }
    if (families->currentIndex() != cycle)
        return fail("timing review navigation did not open the selected clock's family");
    families->setCurrentIndex(virtualFamily);
    if (contextAction->isEnabled() || contextView->isEnabled() || !topology->exportSvg(path).isEmpty() ||
        !read().contains("Virtual clock") || read().contains("REF &amp; OSC"))
        return fail("switching families kept nodes from the previous drawing");
    families->setCurrentIndex(cycle);
    if (!summary->text().contains(QStringLiteral("Clocks to verify 1")) ||
        !topology->exportSvg(path).isEmpty() || read().contains("<polygon"))
        return fail("the clock tree presented a cyclic master dependency as a verified link");
    topology->focusClock(ClockId{6});
    if (!topology->exportSvg(path, SvgScope::ClockContext).isEmpty() ||
        !read().contains("Direct sources 0 · Directly derived 0") || read().contains("<polygon"))
        return fail("the selected-clock SVG introduced a cyclic source arrow");
    view.setExportAllowed(false);
    if (button->isEnabled() || overviewAction->isEnabled() || topology->exportSvg(path).isEmpty() ||
        topology->exportSvg(path, SvgScope::ClockContext).isEmpty() || topology->exportSvg(path, SvgScope::FamilyOverview).isEmpty())
        return fail("the clock tree allowed exports while the application was busy");
    view.setExportAllowed(true);
    view.clear();
    if (families->count() || button->isEnabled() || nextReview->isEnabled() || topology->exportSvg(path).isEmpty() ||
        topology->exportSvg(path, SvgScope::FamilyOverview).isEmpty())
        return fail("clock tree reset left an export from the previous analysis available");

    auto largeModel = std::make_shared<opencdc::clock::ClockModel>();
    largeModel->clocks.resize(24);
    largeModel->clocks[0].name = "root";
    for (std::uint32_t i = 1; i < largeModel->clocks.size(); ++i) {
        largeModel->clocks[i].name = "derived_" + std::to_string(i);
        largeModel->clocks[i].master = ClockId{i - 1};
    }
    largeModel->initRelations();
    auto largeResult = std::make_shared<opencdc::engine::AnalysisResult>();
    largeResult->clocks = largeModel;
    topology->setResult(largeResult);
    QApplication::processEvents();
    const auto tools = topology->findChildren<QToolButton*>();
    const auto fit = std::ranges::find(tools, QStringLiteral("Fit all"), &QToolButton::text);
    if (fit == tools.end() || canvas->transform().m11() < 0.89 ||
        !canvas->viewport()->rect().contains(canvas->mapFromScene(QRectF(0, 0, 244, 100)).boundingRect()))
        return fail("the large clock family did not show the whole root card at a readable scale");
    (*fit)->click();
    if (canvas->transform().m11() >= 0.89 ||
        !canvas->viewport()->rect().contains(canvas->mapFromScene(QPointF(23 * 316 + 122, 50))))
        return fail("fitting the complete family did not show the end of the large clock chain");
    if (!topology->exportSvg(path).isEmpty())
        return fail("exporting the large clock family failed");
    const auto longChainSvg = read();
    if (!longChainSvg.contains(">derived_23</text>") || longChainSvg.count("<polygon") != 23)
        return fail("the large family SVG lost clocks or arrows after fitting its view");
    treeSearch->setText(QStringLiteral("DERIVED_23"));
    locate->click();
    if (!highlightedClock(ClockId{23}) || canvas->transform().m11() < 0.89 || !topology->exportSvg(path).isEmpty() ||
        read().count("stroke-width=\"3.4\"") != 1)
        return fail("locating an offscreen clock failed to bring it into view or emphasize it in the SVG");
    auto refreshedTree = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    refreshedTree->clocks = std::make_shared<opencdc::clock::ClockModel>(*largeModel);
    topology->setResult(refreshedTree);
    if (!highlightedClock(ClockId{23}) || treeSearch->text() != QStringLiteral("DERIVED_23"))
        return fail("refreshing the result lost the clock search or selected clock");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto stem = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-clock-search"));
        QApplication::processEvents();
        if (!topology->grab().save(stem + QStringLiteral(".png")) ||
            !topology->exportSvg(stem + QStringLiteral(".svg")).isEmpty())
            return fail("could not save the clock search preview and SVG");
    }
    topology->focusClock(ClockId{22});
    if (!topology->exportSvg(path, SvgScope::ClockContext).isEmpty())
        return fail("could not export direct neighbors in the large clock family");
    const auto longContext = read();
    QXmlStreamReader contextXml(longContext);
    if (!contextXml.readNextStartElement() || contextXml.name() != QStringLiteral("svg") ||
        contextXml.attributes().value(QStringLiteral("width")).toDouble() >= 1000 ||
        longContext.count("<polygon") != 2 || !longContext.contains(">derived_21</text>") ||
        !longContext.contains(">derived_22</text>") || !longContext.contains(">derived_23</text>") ||
        longContext.contains(">derived_20</text>"))
        return fail("the context SVG did not compact the long clock chain to the three relevant cards");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        if (!topology->exportSvg(shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-clock-context.svg")),
                                 SvgScope::ClockContext).isEmpty())
            return fail("could not save the focused clock context SVG");
    }

    auto fanoutClocks = std::make_shared<opencdc::clock::ClockModel>(*largeModel);
    for (std::size_t i = 1; i < fanoutClocks->clocks.size(); ++i)
        fanoutClocks->clocks[i].master = ClockId{0};
    fanoutClocks->initRelations();
    auto fanout = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    fanout->clocks = fanoutClocks;
    topology->setResult(fanout);
    topology->focusClock(ClockId{0});
    contextView->click();
    view.resize(700, 650);
    QApplication::processEvents();
    auto* clockSplit = qobject_cast<QSplitter*>(tabs->parentWidget());
    if (!clockSplit || clockSplit->indexOf(tabs) != 1)
        return fail("the clock tree could not be resized with the register pane splitter");
    const auto tallPaneSizes = clockSplit->sizes();
    const auto tallViewportHeight = canvas->viewport()->height();
    const auto labels = columnBar->findChildren<QLabel*>();
    if (!columnBar->isVisible() || labels.size() != 2 || !highlightedClock(ClockId{0}, true) ||
        canvas->verticalScrollBar()->maximum() == 0 || canvas->horizontalScrollBar()->maximum() != 0)
        return fail("the tall direct-connections graph lost its headings, selected clock or width fit");
    const auto tallContextScale = canvas->transform().m11();
    const auto resizeClockPane = [&](const QList<int>& sizes) {
        clockSplit->setSizes(sizes);
        QApplication::processEvents();
    };
    // Shrink the actual drawing pane through its splitter, since the window's
    // minimum height depends on the platform style and can clamp a resize.
    const QList<int> shortPaneSizes{clockSplit->height(), 1};
    resizeClockPane(shortPaneSizes);
    const auto shortViewportHeight = canvas->viewport()->height();
    if (shortViewportHeight <= 0 || shortViewportHeight >= tallViewportHeight)
        return fail("the splitter did not produce a shorter drawing viewport");
    if (!highlightedClock(ClockId{0}, true) || canvas->verticalScrollBar()->maximum() == 0 ||
        canvas->horizontalScrollBar()->maximum() != 0 || canvas->transform().m11() >= tallContextScale)
        return fail("a short direct-connections viewport clipped its selected clock or lost scrolling");
    resizeClockPane(tallPaneSizes);
    if (canvas->viewport()->height() != tallViewportHeight || !highlightedClock(ClockId{0}, true) ||
        qAbs(canvas->transform().m11() - tallContextScale) > 0.02)
        return fail("enlarging the direct-connections viewport did not restore its readable scale");
    const auto baseHeading = columnBar->geometry();
    for (const auto edge : {canvas->verticalScrollBar()->minimum(), canvas->verticalScrollBar()->maximum()}) {
        canvas->verticalScrollBar()->setValue(edge);
        if (columnBar->geometry() != baseHeading || !columnBar->isVisible() ||
            labels.front()->text() != QStringLiteral("Selected clock") ||
            labels.back()->text() != QStringLiteral("Directly derived"))
            return fail("scrolling a tall context moved or hid its column headings");
    }
    canvas->zoomBy(2.0);
    auto* horizontal = canvas->horizontalScrollBar();
    if (horizontal->maximum() == 0)
        return fail("manual zoom did not expose horizontal scrolling of the context");
    const auto manualContextScale = canvas->transform().m11();
    const auto manualViewportHeight = canvas->viewport()->height();
    resizeClockPane(shortPaneSizes);
    if (canvas->viewport()->height() >= manualViewportHeight ||
        qAbs(canvas->transform().m11() - manualContextScale) > 0.001 || horizontal->maximum() == 0)
        return fail("shortening the direct-connections viewport changed manual zoom");
    resizeClockPane(tallPaneSizes);
    for (const auto edge : {horizontal->minimum(), horizontal->maximum()}) {
        horizontal->setValue(edge);
        const auto selectedX = canvas->mapFromScene(QPointF(13, 0)).x();
        const auto derivedX = canvas->mapFromScene(QPointF(316 + 13, 0)).x();
        if (labels.front()->x() != selectedX || labels.back()->x() != derivedX)
            return fail("zooming or panning horizontally misaligned the column headings");
    }
    contextView->click();
    view.resize(1150, 750);
    QApplication::processEvents();

    auto unevenClocks = std::make_shared<opencdc::clock::ClockModel>();
    constexpr std::array<std::uint32_t, 12> masters{0, 0, 0, 2, 2, 2, 2, 3, 3, 5, 8, 8};
    unevenClocks->clocks.resize(masters.size() + 1);
    unevenClocks->clocks[0].name = "compact_root";
    for (std::size_t i = 0; i < masters.size(); ++i) {
        auto& clock = unevenClocks->clocks[i + 1];
        clock.name = "compact_clock_" + std::to_string(i + 1);
        clock.master = ClockId{masters[i]};
    }
    unevenClocks->initRelations();
    auto unevenFindings = std::make_shared<opencdc::cdc::CdcResult>();
    auto& unevenPath = unevenFindings->paths.emplace_back();
    unevenPath.srcClock.clock = ClockId{1};
    unevenPath.dstClock.clock = ClockId{5};
    unevenPath.status = opencdc::cdc::AnalysisStatus::Violation;
    auto unevenResult = std::make_shared<opencdc::engine::AnalysisResult>();
    unevenResult->clocks = unevenClocks;
    unevenResult->cdc = unevenFindings;
    topology->setResult(unevenResult);
    std::vector<QRectF> cardBounds;
    std::vector<QLineF> branchTrunks;
    for (const auto* item : canvas->scene()->items()) {
        if (item->data(opencdc::gui::SchematicCanvas::kNodeIdRole).isValid())
            cardBounds.push_back(item->sceneBoundingRect());
        else if (const auto* segment = qgraphicsitem_cast<const QGraphicsLineItem*>(item)) {
            const auto line = segment->line();
            if (line.x1() == line.x2() && line.y1() < line.y2())
                branchTrunks.push_back(line);
        }
    }
    std::ranges::sort(cardBounds, {}, [](const QRectF& card) { return std::pair{card.center().x(), card.top()}; });
    std::ranges::sort(branchTrunks, {}, [](const QLineF& line) { return std::pair{line.x1(), line.y1()}; });
    if (cardBounds.size() != unevenClocks->clocks.size() || branchTrunks.size() != 4 ||
        canvas->scene()->sceneRect().height() >= 825)
        return fail("the uneven clock family did not fit into shared vertical space");
    for (std::size_t i = 1; i < cardBounds.size(); ++i) {
        if (cardBounds[i - 1].center().x() == cardBounds[i].center().x() &&
            cardBounds[i].top() - cardBounds[i - 1].bottom() < 20)
            return fail("compacting the clock tree brought cards in one column too close");
    }
    for (std::size_t i = 1; i < branchTrunks.size(); ++i) {
        if (branchTrunks[i - 1].x1() == branchTrunks[i].x1() && branchTrunks[i - 1].y2() >= branchTrunks[i].y1())
            return fail("compacting the clock tree merged unrelated branch trunks");
    }
    const auto compactDrawing = diagramOutputPath(QStringLiteral("tree-compact.svg"));
    if (!topology->exportSvg(compactDrawing).isEmpty())
        return fail("could not export the compact clock family");
    topology->focusClock(ClockId{2});
    contextView->click();
    if (displayedClocks() != std::set<unsigned>{0, 2, 4, 5, 6, 7} || canvas->scene()->sceneRect().height() >= 550)
        return fail("direct connections did not fit mixed card heights in one column");
    contextView->click();
    treeFilter->setCurrentIndex(2);
    if (displayedClocks() != std::set<unsigned>{0, 1, 2, 5} || canvas->scene()->sceneRect().height() >= 300)
        return fail("filtering the compact clock family did not keep both affected endpoints and their source chain");
    view.clear();

    auto findings = std::make_shared<opencdc::cdc::CdcResult>();
    using enum opencdc::cdc::AnalysisStatus;
    const auto addPath = [&](ClockId launch, ClockId capture, opencdc::cdc::AnalysisStatus status,
                             bool unclocked = false, bool waived = false) {
        auto& path = findings->paths.emplace_back();
        path.id = findings->paths.size() - 1;
        path.srcClock.clock = launch;
        path.dstClock.clock = capture;
        path.status = status;
        path.srcUnclocked = unclocked;
        path.waived = waived;
    };
    addPath(ClockId{0}, ClockId{1}, Violation);
    addPath(ClockId{5}, ClockId{2}, NeedsReview);
    addPath(ClockId{5}, ClockId{4}, Violation, true);
    addPath(ClockId{3}, ClockId{3}, PotentialRisk);
    addPath(ClockId{0}, ClockId{5}, Safe, false, true);
    for (int i = 0; i < 3; ++i)
        addPath({}, ClockId{6}, Violation);
    auto withFindings = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    withFindings->cdc = findings;
    view.setResult(withFindings);
    const auto summaryText = [&] { return QTextDocumentFragment::fromHtml(summary->text()).toPlainText(); };
    if (!families->currentText().startsWith(QStringLiteral("cycle_a (")) ||
        !summaryText().contains(QStringLiteral("CDC violations 3 · CDC review 0")))
        return fail("the first family did not prioritize the most CDC violations");
    if (!treeFilter->isVisible())
        return fail("the clock tree did not offer the CDC findings filter");
    const auto cdcOverview = diagramOutputPath(QStringLiteral("family-overview.svg"));
    if (!topology->exportSvg(cdcOverview, SvgScope::FamilyOverview).isEmpty() ||
        svgTextByClass(cdcOverview, overviewNames) != QStringList{QStringLiteral("cycle_a"), QStringLiteral("REF & OSC"),
            QStringLiteral("virtual_rx"), QStringLiteral("cycle_b")} ||
        svgTextByClass(cdcOverview, overviewViolations) != QStringList{QStringLiteral("3"), QStringLiteral("2"),
            QStringLiteral("0"), QStringLiteral("0")} ||
        svgTextByClass(cdcOverview, overviewReview) != QStringList{QStringLiteral("0"), QStringLiteral("2"),
            QStringLiteral("1"), QStringLiteral("0")})
        return fail("the project overview did not rank findings or count cross-family paths in each affected family");
    QFile overviewDrawing(cdcOverview);
    if (!overviewDrawing.open(QIODevice::ReadOnly))
        return fail("could not read the clock family overview");
    const auto overviewSnapshot = overviewDrawing.readAll();
    overviewDrawing.close();
    if (!overviewSnapshot.contains("A CDC path counts once in each family it touches."))
        return fail("the family overview did not describe how cross-family paths are counted");

    treeFilter->setCurrentIndex(3);
    diagram->setCurrentIndex(overviewMode);
    QStringList overviewTableNames;
    for (int i = 0; i < overviewTable->topLevelItemCount(); ++i)
        overviewTableNames << overviewTable->topLevelItem(i)->text(0);
    if (!overviewTable->isVisible() || families->isEnabled() || treeFilter->isVisible() ||
        overviewTableNames != svgTextByClass(cdcOverview, overviewNames) ||
        overviewTable->isColumnHidden(3) || overviewTable->isColumnHidden(4) ||
        overviewTable->topLevelItem(0)->text(3) != QStringLiteral("3") ||
        overviewTable->topLevelItem(2)->text(4) != QStringLiteral("1"))
        return fail("the desktop overview did not match the project ranking and findings in the SVG");
    overviewStatus->setCurrentIndex(2);
    if (visibleOverviewNames() != QStringList{QStringLiteral("cycle_a"), QStringLiteral("REF & OSC")})
        return fail("the family violation filter omitted or included the wrong families");
    overviewStatus->setCurrentIndex(3);
    if (visibleOverviewNames() != QStringList{QStringLiteral("REF & OSC"), QStringLiteral("virtual_rx")})
        return fail("the family CDC review filter omitted or included the wrong families");
    auto skipClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    skipClocks->registers.emplace_back().clocks = {{ClockId{0}, opencdc::ir::Edge::Pos},
                                                   {ClockId{2}, opencdc::ir::Edge::Neg},
                                                   {ClockId{2}, opencdc::ir::Edge::Pos},
                                                   {ClockId{5}, opencdc::ir::Edge::Pos}};
    auto skipRows = std::make_shared<opencdc::cdc::CdcResult>(*findings);
    skipRows->nodes.resize(3);
    skipRows->nodes[0].kind = opencdc::cdc::SourceKind::BlackBox;
    skipRows->nodes[2].kind = opencdc::cdc::SourceKind::Latch;
    skipRows->skippedFromUnclockedSources = {{0, 1, opencdc::cdc::Pin::Data, opencdc::cdc::MissingClock::Source},
                                             {0, 2, std::nullopt, opencdc::cdc::MissingClock::Both}};
    skipRows->skippedToTimedOutputs.push_back({0, "fixture.out", {}, "sysclk90", opencdc::ir::Edge::Pos, {}, true, true});
    auto skipResult = std::make_shared<opencdc::engine::AnalysisResult>(*withFindings);
    skipResult->clocks = skipClocks;
    skipResult->cdc = skipRows;
    view.setResult(skipResult);
    const int skipFilter = overviewStatus->findText(QStringLiteral("Black-box skips"));
    if (skipFilter < 0 || !overviewStatus->model()->index(skipFilter, 0).flags().testFlag(Qt::ItemIsEnabled))
        return fail("the overview did not offer a black-box coverage filter");
    overviewStatus->setCurrentIndex(skipFilter);
    const auto skipDrawing = diagramOutputPath(QStringLiteral("family-overview-black-box-skips.svg"));
    constexpr auto skipCounts = QLatin1StringView("clock-family-overview-black-box-skips");
    if (visibleOverviewNames() != QStringList{QStringLiteral("REF & OSC"), QStringLiteral("virtual_rx")} ||
        !topology->exportSvg(skipDrawing, SvgScope::FilteredFamilyOverview).isEmpty() ||
        svgTextByClass(skipDrawing, skipCounts) != QStringList{QStringLiteral("2"), QStringLiteral("1")})
        return fail("family coverage counted a shared clock branch twice or included an unclocked latch");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        QApplication::processEvents();
        if (!topology->grab().save(diagramOutputPath(QStringLiteral("family-overview-black-box-skips.png"))))
            return fail("could not save the black-box coverage overview");
    }
    topology->focusClock(ClockId{2});
    auto* reviewClockSkips = topology->findChild<QToolButton*>(QStringLiteral("reviewSelectedClockBlackBoxSkips"));
    const auto* rootSkips = topology->blackBoxSkips({ClockId{0}, false});
    const auto* childSkips = topology->blackBoxSkips({ClockId{2}, false});
    const auto* virtualSkips = topology->blackBoxSkips({ClockId{5}, false});
    if (!reviewClockSkips || !reviewClockSkips->isVisible() || reviewClockSkips->text() != QStringLiteral("Review skips (2)") ||
        !rootSkips || rootSkips->storage != std::vector<std::size_t>{0} || !rootSkips->outputs.empty() ||
        !childSkips || childSkips->storage != std::vector<std::size_t>{0} || childSkips->outputs != std::vector<std::size_t>{0} ||
        !virtualSkips || virtualSkips->storage != std::vector<std::size_t>{0})
        return fail("individual clocks did not count storage and timed skips once per clock");
    const auto cardItems = canvas->scene()->items();
    const auto childCoverage = std::ranges::find_if(cardItems, [](const auto* item) {
        const auto* text = qgraphicsitem_cast<const QGraphicsSimpleTextItem*>(item);
        return text && text->text() == QStringLiteral("Black-box skips 2");
    });
    if (childCoverage == cardItems.end() || !(*childCoverage)->parentItem() ||
        !(*childCoverage)->parentItem()->sceneBoundingRect().contains((*childCoverage)->sceneBoundingRect()))
        return fail("the selected clock did not visibly fit its black-box skip count on its card");
    bool requestedExact = false;
    const auto exactConnection = QObject::connect(topology, &opencdc::gui::ClockTopology::blackBoxSkipsRequested,
        &view, [&](opencdc::gui::BlackBoxClockScope scope, const opencdc::gui::BlackBoxSkipRows& rows) {
            requestedExact = scope.clock == ClockId{2} && !scope.family && &rows == childSkips;
        });
    reviewClockSkips->click();
    QObject::disconnect(exactConnection);
    if (!requestedExact)
        return fail("reviewing the selected clock requested the family scope or a different clock");
    const auto exactDrawing = diagramOutputPath(QStringLiteral("clock-black-box-skips.svg"));
    constexpr auto exactSkipCounts = QLatin1StringView("clock-tree-black-box-skips");
    if (!topology->exportSvg(exactDrawing, SvgScope::ClockContext).isEmpty() ||
        svgTextByClass(exactDrawing, exactSkipCounts) != QStringList{QStringLiteral("Black-box skips 2")})
        return fail("the focused SVG included black-box counts from outside the selected clock context");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        contextView->click();
        QApplication::processEvents();
        if (!topology->grab().save(diagramOutputPath(QStringLiteral("clock-black-box-skips.png"))))
            return fail("could not save the selected clock's black-box coverage");
        contextView->click();
    }
    topology->focusClock(ClockId{1});
    if (!reviewClockSkips->isHidden())
        return fail("a clock with no skipped connections offered a stale review action");
    const auto previousTreeFilter = treeFilter->currentIndex();
    const auto coverageTreeFilter = treeFilter->findText(QStringLiteral("Black-box skips only"));
    if (coverageTreeFilter < 0)
        return fail("the clock tree did not offer a black-box skip scope");
    treeFilter->setCurrentIndex(coverageTreeFilter);
    if (displayedClocks() != std::set<unsigned>{0, 1, 2} ||
        !summaryText().contains(QStringLiteral("Black-box coverage · 2 skipped connections · 3 clocks")) ||
        !families->itemText(0).startsWith(QStringLiteral("Black-box skips 2")) ||
        !families->itemText(1).startsWith(QStringLiteral("Black-box skips 1")))
        return fail("the coverage scope did not retain source chains, de-duplicate rows or prioritize matching families");
    topology->focusClock(ClockId{0});
    contextView->click();
    if (displayedClocks() != std::set<unsigned>{0, 1, 3} ||
        contextView->text() != QStringLiteral("Back to black-box view"))
        return fail("direct connections did not show all neighboring clocks or offer to restore the coverage scope");
    contextView->click();
    if (displayedClocks() != std::set<unsigned>{0, 1, 2} || treeFilter->currentIndex() != coverageTreeFilter)
        return fail("returning from direct connections lost the coverage scope");
    topology->focusClock(ClockId{0});
    sendKey(canvas, Qt::Key_Right);
    sendKey(canvas, Qt::Key_Right);
    if (!selectedClock(ClockId{2}))
        return fail("keyboard navigation lost the covered derived clock and its source chain");
    requestedExact = false;
    const auto keyboardReview = QObject::connect(topology, &opencdc::gui::ClockTopology::blackBoxSkipsRequested,
        &view, [&](opencdc::gui::BlackBoxClockScope scope, const opencdc::gui::BlackBoxSkipRows& rows) {
            requestedExact = scope.clock == ClockId{2} && !scope.family && &rows == childSkips;
        });
    sendKey(canvas, Qt::Key_Return);
    QObject::disconnect(keyboardReview);
    if (!requestedExact)
        return fail("Return did not open skipped connections for the reviewed clock");
    const auto filteredCoverageDrawing = diagramOutputPath(QStringLiteral("filtered-black-box-clock-tree.svg"));
    if (!topology->exportSvg(filteredCoverageDrawing).isEmpty() ||
        svgTextByClass(filteredCoverageDrawing, exactSkipCounts) !=
            QStringList{QStringLiteral("Black-box skips 1"), QStringLiteral("Black-box skips 2")} ||
        !svgTextByClass(filteredCoverageDrawing, QLatin1StringView("clock-tree-summary")).join(u' ').contains(
            QStringLiteral("Black-box coverage · 2 skipped connections · 3 clocks")))
        return fail("the filtered SVG did not describe the same subset and skip count as the desktop tree");
    if (!screenshot.isEmpty() && project.isEmpty() &&
        !topology->grab().save(diagramOutputPath(QStringLiteral("filtered-black-box-clock-tree.png"))))
        return fail("could not save the filtered black-box clock tree preview");
    families->setCurrentIndex(families->findData(ClockId{6}.value));
    if (!displayedClocks().empty() || !summaryText().contains(QStringLiteral("No black-box skips for this clock family.")))
        return fail("the coverage scope did not explain an empty family");
    treeSearch->setText(QStringLiteral("candidate"));
    locate->click();
    if (!selectedClock(ClockId{3}) || treeFilter->currentIndex() != 0 || displayedClocks().size() != 5)
        return fail("locating an uncovered clock did not return to its complete family");
    treeSearch->clear();
    auto ambiguousSkipClocks = std::make_shared<opencdc::clock::ClockModel>(*skipClocks);
    ambiguousSkipClocks->clocks[6].name = ambiguousSkipClocks->clock(ClockId{2}).name;
    auto ambiguousSkips = std::make_shared<opencdc::engine::AnalysisResult>(*skipResult);
    ambiguousSkips->clocks = ambiguousSkipClocks;
    view.setResult(ambiguousSkips);
    const auto* formerReference = topology->blackBoxSkips({ClockId{2}, false});
    const auto* duplicateReference = topology->blackBoxSkips({ClockId{6}, false});
    if (!formerReference || formerReference->storage != std::vector<std::size_t>{0} || !formerReference->outputs.empty() ||
        !duplicateReference || !duplicateReference->outputs.empty())
        return fail("the clock tree assigned an ambiguous timed output to a same-name reference clock");
    view.setResult(skipResult);
    treeFilter->setCurrentIndex(coverageTreeFilter);
    view.setResult(withFindings);
    if (treeFilter->currentIndex() != coverageTreeFilter || !displayedClocks().empty() ||
        !summaryText().contains(QStringLiteral("No black-box skips for this clock family.")))
        return fail("reanalyzing after the last skip vanished did not preserve an accurate empty coverage view");
    treeFilter->setCurrentIndex(previousTreeFilter);
    diagram->setCurrentIndex(overviewMode);
    view.setResult(withFindings);
    if (overviewStatus->currentIndex() != 0 || !overviewTable->isColumnHidden(6))
        return fail("reanalyzing without black-box coverage did not clear the stale filter");
    overviewStatus->setCurrentIndex(3);
    overviewSearch->setText(QStringLiteral("virtual"));
    view.setResult(std::make_shared<opencdc::engine::AnalysisResult>(*withFindings));
    const auto projectFromFilter = diagramOutputPath(QStringLiteral("family-overview-from-filtered.svg"));
    const auto filteredExport = diagramOutputPath(QStringLiteral("family-overview-filtered.svg"));
    if (overviewStatus->currentIndex() != 3 || overviewSearch->text() != QStringLiteral("virtual") ||
        visibleOverviewNames() != QStringList{QStringLiteral("virtual_rx")} ||
        !topology->exportSvg(projectFromFilter, SvgScope::FamilyOverview).isEmpty() ||
        svgTextByClass(projectFromFilter, overviewNames) != overviewTableNames)
        return fail("refresh lost the filters or the project overview SVG lost filtered-out families");
    if (!topology->exportSvg(filteredExport, SvgScope::FilteredFamilyOverview).isEmpty() ||
        svgTextByClass(filteredExport, overviewNames) != visibleOverviewNames() ||
        svgTextByClass(filteredExport, overviewReview) != QStringList{QStringLiteral("1")} ||
        svgTextByClass(filteredExport, filteredSummary) != QStringList{QStringLiteral("1 of 4 clock families shown")} ||
        svgTextByClass(filteredExport, filteredCriteria) !=
            QStringList{QStringLiteral("Search “virtual” · Status CDC review paths")})
        return fail("the filtered overview SVG did not preserve the displayed rows, counts and criteria");
    overviewSearch->clear();
    view.setResult(result);
    if (overviewStatus->currentIndex() != 0 || visibleOverviewNames().size() != 4 ||
        overviewStatus->model()->index(3, 0).flags().testFlag(Qt::ItemIsEnabled))
        return fail("the overview retained a CDC filter after the results were removed");
    view.setResult(withFindings);
    overviewTable->setCurrentItem(overviewTable->topLevelItem(3));
    if (!reviewOverviewFamily->isVisible() || reviewOverviewFamily->isEnabled() || reviewOverviewFamily->menu())
        return fail("a family without CDC findings offered a path review action");
    overviewTable->setCurrentItem(overviewTable->topLevelItem(2));
    if (!reviewOverviewFamily->isEnabled() || reviewOverviewFamily->menu() ||
        reviewOverviewFamily->text() != QStringLiteral("Review paths (1)"))
        return fail("a family with one review path offered the wrong review action");
    emit overviewTable->itemActivated(overviewTable->currentItem(), 2);
    if (!overviewTable->isVisible() || reviewOverviewTiming->isEnabled() || timingOverviewTable->isVisible())
        return fail("a CDC finding alone opened timing review");
    const int overviewColumnWidth = overviewTable->columnWidth(0) - 12;
    overviewTable->setColumnWidth(0, overviewColumnWidth);
    view.setResult(std::make_shared<opencdc::engine::AnalysisResult>(*withFindings));
    if (diagram->currentIndex() != overviewMode || !overviewTable->currentItem() ||
        overviewTable->currentItem()->text(0) != QStringLiteral("virtual_rx") || !openOverviewFamily->isEnabled() ||
        overviewTable->columnWidth(0) != overviewColumnWidth)
        return fail("the overview lost the selected family or adjusted column width after refresh");
    openOverviewFamily->click();
    if (diagram->currentIndex() != 0 || treeFilter->currentIndex() != 0 || overviewTable->isVisible() ||
        displayedClocks() != std::set<unsigned>{5} || !selectedClock(ClockId{5}))
        return fail("opening a family from the overview did not reveal its complete clock tree");
    diagram->setCurrentIndex(overviewMode);
    overviewTable->setCurrentItem(overviewTable->topLevelItem(1));
    overviewTable->setFocus(Qt::OtherFocusReason);
    sendKey(overviewTable, Qt::Key_Return);
    if (diagram->currentIndex() != 0 || displayedClocks().size() != 5 || !selectedClock(ClockId{0}))
        return fail("the selected family could not be opened with the keyboard");

    treeFilter->setCurrentIndex(3);
    diagram->setCurrentIndex(overviewMode);
    emit overviewTable->itemActivated(overviewTable->topLevelItem(1), 2);
    if (!timingOverviewTable->isVisible() || reviewOverviewFamily->isVisible() || treeFilter->currentIndex() != 3)
        return fail("opening timing details changed the CDC controls or tree filter");
    timingOverviewTable->setCurrentItem(timingOverviewTable->topLevelItem(1));
    auto refreshedTiming = std::make_shared<opencdc::engine::AnalysisResult>(*withFindings);
    refreshedTiming->clocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    view.setResult(refreshedTiming);
    if (!timingOverviewTable->isVisible() || !timingOverviewTable->currentItem() ||
        timingOverviewTable->currentItem()->text(0) != QStringLiteral("candidate_div"))
        return fail("reanalysis lost the selected timing review clock");
    auto resolvedClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    resolvedClocks->clocks[3].generatorPeriodUnverified = false;
    auto resolvedTiming = std::make_shared<opencdc::engine::AnalysisResult>(*withFindings);
    resolvedTiming->clocks = resolvedClocks;
    view.setResult(resolvedTiming);
    if (!timingOverviewTable->isVisible() || timingOverviewTable->topLevelItemCount() != 0 ||
        !backToOverviewFamilies->isEnabled() || locateOverviewTiming->isEnabled() ||
        !summaryText().contains(QStringLiteral("No clocks to verify in REF & OSC")))
        return fail("cleared timing issues did not leave a usable empty family review");
    const auto clearedTimingSvg = diagramOutputPath(QStringLiteral("family-timing-cleared.svg"));
    if (!topology->exportSvg(clearedTimingSvg, SvgScope::FamilyTimingReview).isEmpty() ||
        svgTextByClass(clearedTimingSvg, familyTimingSummary) != QStringList{QStringLiteral("No clocks to verify in REF & OSC.")} ||
        !svgTextByClass(clearedTimingSvg, familyTimingNames).isEmpty())
        return fail("the empty timing review SVG retained old rows or lost its family");
    view.setResult(withFindings);
    timingOverviewTable->setCurrentItem(timingOverviewTable->topLevelItem(1));
    timingOverviewTable->setFocus(Qt::OtherFocusReason);
    sendKey(timingOverviewTable, Qt::Key_Return);
    if (diagram->currentIndex() != 0 || treeFilter->currentIndex() != 0 || timingOverviewTable->isVisible() ||
        displayedClocks().size() != 5 || !selectedClock(ClockId{4}) ||
        !topology->exportSvg(path).isEmpty() || read().count(sourceChainClass) != 2)
        return fail("locating a clock from timing review did not show its complete family and source chain");
    diagram->setCurrentIndex(overviewMode);
    reviewOverviewTiming->click();
    auto reparentedRootClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    reparentedRootClocks->clocks[0].master = ClockId{5};
    auto mergedFamily = std::make_shared<opencdc::engine::AnalysisResult>(*withFindings);
    mergedFamily->clocks = reparentedRootClocks;
    view.setResult(mergedFamily);
    if (!overviewTable->isVisible() || timingOverviewTable->isVisible() || !overviewTable->currentItem() ||
        overviewTable->currentItem()->text(0) != QStringLiteral("virtual_rx"))
        return fail("timing review stayed open after its clock family merged into another family");
    diagram->setCurrentIndex(0);

    auto branchFindings = std::make_shared<opencdc::cdc::CdcResult>();
    branchFindings->paths = {findings->paths[1], findings->paths[3]};
    branchFindings->paths[0].id = 0;
    branchFindings->paths[1].id = 1;
    branchFindings->paths[1].waived = true;
    branchFindings->paths[1].status = Safe;
    auto branchResult = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    branchResult->cdc = branchFindings;
    view.setResult(branchResult);
    topology->focusClock(ClockId{0});
    treeFilter->setCurrentIndex(1);
    if (displayedClocks() != std::set<unsigned>{0, 1, 2} || !highlightedClock(ClockId{0}) ||
        !summaryText().contains(QStringLiteral("Findings view · 3 clocks")) ||
        !summaryText().contains(QStringLiteral("CDC violations 0 · CDC review 1")) ||
        !topology->exportSvg(path).isEmpty())
        return fail("the findings view did not keep the affected clock and its source chain");
    const auto branchSvg = read();
    if (branchSvg.count("<polygon") != 2 || !branchSvg.contains("Findings view · 3 clocks") ||
        svgTextByClass(path, timingCount) != QStringList{QStringLiteral("0")} ||
        !svgTextByClass(path, timingClock).isEmpty() || !svgTextByClass(path, timingName).isEmpty() ||
        svgTextByClass(path, violationCount) != QStringList{QStringLiteral("0")} ||
        svgTextByClass(path, reviewCount) != QStringList{QStringLiteral("1")} ||
        !branchSvg.contains(">sysclk90</text>") || branchSvg.contains(">candidate</text>"))
        return fail("the findings SVG omitted an affected branch or included a waived sibling");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto stem = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-tree-findings"));
        if (!topology->exportSvg(stem + QStringLiteral(".svg")).isEmpty())
            return fail("could not save the findings view SVG sample");
    }
    contextView->click();
    if (displayedClocks() != std::set<unsigned>{0, 1, 3} || treeFilter->isVisible() ||
        contextView->text() != QStringLiteral("Back to findings view") ||
        !topology->exportSvg(path, SvgScope::ClockContext).isEmpty() || !read().contains(">candidate</text>"))
        return fail("a filtered family omitted an unflagged direct neighbor in the context view");
    emit canvas->nodeClicked(3);
    if (treeFilter->currentIndex() != 1 || !selectedClock(ClockId{3}) ||
        displayedClocks() != std::set<unsigned>{0, 3, 4} ||
        contextView->text() != QStringLiteral("Back to findings view") ||
        !topology->exportSvg(path).isEmpty() || !read().contains("Findings view · 3 clocks") ||
        read().contains(">candidate</text>"))
        return fail("browsing an unflagged neighbor changed the filtered family or its SVG");
    view.setResult(std::make_shared<opencdc::engine::AnalysisResult>(*branchResult));
    if (treeFilter->currentIndex() != 1 || !selectedClock(ClockId{3}) ||
        displayedClocks() != std::set<unsigned>{0, 3, 4})
        return fail("rerunning lost the focused neighbor or the family filter");
    contextView->click();
    if (!treeFilter->isVisible() || treeFilter->currentIndex() != 1 ||
        displayedClocks() != std::set<unsigned>{0, 1, 2} || contextView->isEnabled())
        return fail("leaving direct connections lost the filtered family view");
    treeSearch->setText(QStringLiteral("candidate_div"));
    locate->click();
    if (treeFilter->currentIndex() != 0 || !selectedClock(ClockId{4}) || displayedClocks().size() != 5)
        return fail("locating a hidden clock did not reveal and highlight it in its full family");
    treeFilter->setCurrentIndex(1);
    if (displayedClocks() != std::set<unsigned>{0, 1, 2} || contextView->isEnabled())
        return fail("enabling the filter kept a selection for a hidden clock");
    topology->focusClock(ClockId{2});
    auto resolvedBranch = std::make_shared<opencdc::engine::AnalysisResult>(*branchResult);
    resolvedBranch->cdc = std::make_shared<opencdc::cdc::CdcResult>();
    contextView->click();
    view.setResult(resolvedBranch);
    if (treeFilter->currentIndex() != 1 || !selectedClock(ClockId{2}) ||
        displayedClocks() != std::set<unsigned>{1, 2} || !button->isEnabled() || familySvgAction->isEnabled() ||
        topology->exportSvg(path).isEmpty() || !topology->exportSvg(path, SvgScope::ClockContext).isEmpty() ||
        !read().contains(">sysclk90</text>"))
        return fail("resolving all findings disabled the direct SVG or reset the filtered family");
    contextView->click();
    if (!treeFilter->isVisible() || treeFilter->currentIndex() != 1 || !displayedClocks().empty() ||
        !button->isEnabled() || familySvgAction->isEnabled() || !overviewAction->isEnabled() || contextView->isEnabled() ||
        !summaryText().contains(QStringLiteral("No CDC violations or review paths")))
        return fail("returning to the resolved family did not show the empty findings view");
    treeFilter->setCurrentIndex(0);
    if (displayedClocks().size() != 5)
        return fail("releasing the findings filter did not restore all family clocks");
    view.clear();
    view.setResult(withFindings);
    auto* relationPaths = view.findChild<QPushButton*>(QStringLiteral("showRelationPaths"));
    auto* relationFlow = view.findChild<QPushButton*>(QStringLiteral("showRelationFlow"));
    view.showClockRelation({ClockId{0}, ClockId{5}});
    if (!relationPaths || !relationFlow || !relationPaths->isEnabled() || relationFlow->isEnabled())
        return fail("a safe-only clock direction offered a CDC findings arrow");
    view.showClock(ClockId{5});
    treeFilter->setCurrentIndex(3);
    if (!families->currentText().startsWith(QStringLiteral("CDC review 1 · virtual_rx")))
        return fail("the filtered clock family was unavailable before opening the relation");
    view.showClockRelation({ClockId{5}, ClockId{2}});
    relationFlow->click();
    if (diagram->currentIndex() != 1 || !families->currentText().startsWith(QStringLiteral("virtual_rx (")) ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC violations 0 · CDC review 1")))
        return fail("opening a relation from the filtered clock tree left its family labels in tree mode");
    diagram->setCurrentIndex(0);
    treeFilter->setCurrentIndex(0);
    diagram->setCurrentIndex(1);
    flowStatus->setCurrentIndex(2);
    view.showClockRelation({ClockId{5}, ClockId{2}});
    if (!relationFlow->isEnabled())
        return fail("a clock direction with review findings did not offer the flow diagram");
    relationFlow->click();
    if (tabs->currentWidget() != topology || !restoreFlow->isHidden() ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC review 1")))
        return fail("locating a direction unnecessarily replaced its complete review filter");
    flowStatus->setCurrentIndex(0);
    QString scope;
    std::vector<std::size_t> requested;
    QObject::connect(topology, &opencdc::gui::ClockTopology::cdcFindingsRequested, &view,
                     [&](const QString& label, const std::vector<std::size_t>& ids) {
                         scope = label;
                         requested = ids;
                     });
    topology->focusClock(ClockId{0});
    treeFilter->setCurrentIndex(2);
    if (families->itemText(0) != QStringLiteral("CDC violations 3 · cycle_a") ||
        families->currentText() != QStringLiteral("CDC violations 2 · REF & OSC"))
        return fail("the family selector did not show only the active violation counts");
    sendKey(canvas, Qt::Key_Right);
    sendKey(canvas, Qt::Key_Right);
    if (!selectedClock(ClockId{1}) || treeFilter->currentIndex() != 2)
        return fail("keyboard navigation entered a hidden branch or cleared the violations filter");
    sendKey(canvas, Qt::Key_Down);
    if (!selectedReview || selectedReview->isVisible() || selectedReview->isEnabled())
        return fail("the selected-clock path action was missing or offered paths outside the current verdict");
    sendKey(canvas, Qt::Key_Right);
    if (!selectedReview->isVisible() || !selectedReview->isEnabled() || selectedReview->menu() ||
        selectedReview->popupMode() == QToolButton::MenuButtonPopup ||
        selectedReview->text() != QStringLiteral("Review paths (1)"))
        return fail("the selected clock did not expose its one matching violation");
    selectedReview->click();
    if (!selectedClock(ClockId{4}) || requested != std::vector<std::size_t>{2} ||
        scope != QStringLiteral("CDC findings for clock candidate_div (Violations only)"))
        return fail("clicking the selected-clock action opened the wrong path or verdict");
    requested.clear();
    sendKey(canvas, Qt::Key_Return, Qt::NoModifier, true);
    if (!requested.empty())
        return fail("an auto-repeated Return opened the selected clock's paths");
    sendKey(canvas, Qt::Key_Return);
    if (!selectedClock(ClockId{4}) || requested != std::vector<std::size_t>{2} ||
        scope != QStringLiteral("CDC findings for clock candidate_div (Violations only)"))
        return fail("the keyboard opened a different clock or verdict in CDC Paths");
    contextView->click();
    sendKey(canvas, Qt::Key_Left);
    if (!selectedClock(ClockId{3}) || treeFilter->isVisible() || treeFilter->currentIndex() != 2)
        return fail("the local view did not follow its source at the keyboard");
    selectedReview->click();
    if (selectedReview->isHidden() || requested != std::vector<std::size_t>{3} ||
        scope != QStringLiteral("CDC findings for clock candidate"))
        return fail("direct connections did not expose the selected clock's local review scope");
    sendKey(canvas, Qt::Key_Right);
    if (!selectedClock(ClockId{4}))
        return fail("the local view did not follow its derived clock at the keyboard");
    contextView->click();
    topology->focusClock(ClockId{0});
    cdcReview->click();
    if (displayedClocks() != std::set<unsigned>{0, 1, 3, 4} ||
        requested != std::vector<std::size_t>{0, 2} ||
        scope != QStringLiteral("CDC findings for clock family REF & OSC (Violations only)") ||
        summary->text().contains("href='clock-review'") ||
        !topology->exportSvg(path).isEmpty())
        return fail("the violations-only tree did not agree with its path review and legend");
    const auto violationTree = read();
    if (!violationTree.contains("Violations only · 4 clocks") ||
        svgTextByClass(path, violationCount) != QStringList{QStringLiteral("2")} ||
        !svgTextByClass(path, reviewCount).isEmpty() || violationTree.contains(">Review 1</text>") ||
        violationTree.contains(">sysclk90</text>") || violationTree.count("<polygon") != 3)
        return fail("the violations-only SVG retained review-only findings or lost a necessary source");
    if (!chooseClockDiagramAction(*topology, *canvas, 3, QStringLiteral("Open CDC review paths (1)"), false))
        return fail("an ancestor without violations offered review paths under the violations filter");
    const auto violationTreePath = diagramOutputPath(QStringLiteral("tree-violations.svg"));
    if (!topology->exportSvg(violationTreePath).isEmpty())
        return fail("could not save the violation tree viewport export");

    treeFilter->setCurrentIndex(3);
    const auto reviewFamilies = QStringList{QStringLiteral("CDC review 2 · REF & OSC"),
                                            QStringLiteral("CDC review 1 · virtual_rx"),
                                            QStringLiteral("CDC review 0 · cycle_a"),
                                            QStringLiteral("CDC review 0 · cycle_b")};
    const auto familyChoices = [&] {
        QStringList choices;
        for (int i = 0; i < families->count(); ++i)
            choices << families->itemText(i);
        return choices;
    };
    if (familyChoices() != reviewFamilies || families->currentIndex() != 0 ||
        !highlightedClock(ClockId{0}))
        return fail("the review selector did not prioritize matching families or retain the selected clock");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        families->showPopup();
        QApplication::processEvents();
        const auto preview = families->view()->grab();
        families->hidePopup();
        if (!preview.save(diagramOutputPath(QStringLiteral("tree-review-families.png"))))
            return fail("could not save the filtered clock family selector preview");
    }
    families->setCurrentIndex(1);
    cdcReview->click();
    if (displayedClocks() != std::set<unsigned>{5} || requested != std::vector<std::size_t>{1})
        return fail("the second ranked review family opened a different clock tree or path");
    families->setCurrentIndex(2);
    if (!button->isEnabled() || familySvgAction->isEnabled() || !displayedClocks().empty() ||
        !summaryText().contains(QStringLiteral("No CDC review paths for this clock family")) ||
        !topology->exportSvg(path, SvgScope::FamilyOverview).isEmpty() || read() != overviewSnapshot)
        return fail("an empty family filter lost the project overview or changed its scope");
    diagram->setCurrentIndex(1);
    if (!families->currentText().startsWith(QStringLiteral("cycle_a (")) ||
        !summaryText().contains(QStringLiteral("CDC violations 3")))
        return fail("switching diagrams transferred the row index instead of the selected family");
    diagram->setCurrentIndex(0);
    if (familyChoices() != reviewFamilies || families->currentIndex() != 2)
        return fail("returning to the filtered tree lost the family selection");
    topology->focusClock(ClockId{0});
    view.setResult(std::make_shared<opencdc::engine::AnalysisResult>(*withFindings));
    cdcReview->click();
    emit summary->linkActivated(QStringLiteral("clock-violations"));
    if (treeFilter->currentIndex() != 3 || familyChoices() != reviewFamilies || families->currentIndex() != 0 ||
        displayedClocks() != std::set<unsigned>{0, 1, 2, 3} ||
        requested != std::vector<std::size_t>{1, 3} ||
        scope != QStringLiteral("CDC findings for clock family REF & OSC (Review only)") ||
        summary->text().contains("href='clock-violations'") ||
        !topology->exportSvg(path).isEmpty())
        return fail("the review-only tree did not preserve the active status across analysis updates");
    const auto reviewTree = read();
    if (!reviewTree.contains("Review only · 4 clocks") ||
        svgTextByClass(path, reviewCount) != QStringList{QStringLiteral("2")} ||
        !svgTextByClass(path, violationCount).isEmpty() || reviewTree.contains(">Violations 1</text>") ||
        reviewTree.contains(">candidate_div</text>") || reviewTree.count("<polygon") != 3)
        return fail("the review-only SVG retained a violation-only branch or badge");
    const auto reviewTreePath = diagramOutputPath(QStringLiteral("tree-review-only.svg"));
    if (!topology->exportSvg(reviewTreePath).isEmpty())
        return fail("could not save the review tree viewport export");
    contextView->click();
    if (treeFilter->isVisible() || !topology->exportSvg(path, SvgScope::ClockContext).isEmpty() ||
        !read().contains("Selected clock · CDC violations 1 · CDC review 0.") ||
        !topology->exportSvg(path).isEmpty() || read().contains("CDC violations"))
        return fail("direct connections did not keep their full status scope and the separate filtered family export");
    contextView->click();
    treeFilter->setCurrentIndex(0);
    cdcReview->click();
    if (requested != std::vector<std::size_t>{0, 1, 2, 3} ||
        scope != QStringLiteral("CDC findings for clock family REF & OSC") ||
        !summaryText().contains(QStringLiteral("CDC violations 2 · CDC review 2")) ||
        !topology->exportSvg(path).isEmpty())
        return fail("the family CDC findings did not match their review scope or export");
    const auto familySvg = read();
    if (familySvg.count(">Violations 1</text>") != 3 || familySvg.count(">Review 1</text>") != 2 ||
        svgTextByClass(path, violationCount) != QStringList{QStringLiteral("2")} ||
        svgTextByClass(path, reviewCount) != QStringList{QStringLiteral("2")} ||
        familySvg.contains(">Violations 0</text>") || familySvg.contains(">Review 0</text>"))
        return fail("the SVG CDC counts lost endpoint evidence or double counted a shared endpoint");
    if (!summary->text().contains("href='clock-review'") || !summary->text().contains("href='clock-violations'") ||
        !summary->textInteractionFlags().testFlag(Qt::LinksAccessibleByKeyboard))
        return fail("the clock family summary did not expose keyboard-accessible status links");
    emit summary->linkActivated(QStringLiteral("clock-review"));
    if (requested != std::vector<std::size_t>{1, 3} ||
        scope != QStringLiteral("CDC findings for clock family REF & OSC (Review only)"))
        return fail("review navigation omitted a potential risk or included a violation");
    if (!topology->exportSvg(path, SvgScope::ClockContext).isEmpty() ||
        !read().contains("CDC counts for selected clock") ||
        svgTextByClass(path, violationCount) != QStringList{QStringLiteral("1")} ||
        svgTextByClass(path, reviewCount) != QStringList{QStringLiteral("0")})
        return fail("the clock context counted findings from the entire family");
    contextView->click();
    if (!cdcReview->isHidden() || !selectedReview->isEnabled() ||
        selectedReview->text() != QStringLiteral("Review paths (1)") ||
        !summaryText().contains(QStringLiteral("CDC violations 1 · CDC review 0")))
        return fail("the context view did not surface the selected clock's findings");
    selectedReview->click();
    if (requested != std::vector<std::size_t>{0} ||
        scope != QStringLiteral("CDC findings for clock REF & OSC"))
        return fail("the context review action opened findings from outside the selected clock");
    if (summary->text().contains("href='clock-review'"))
        return fail("the selected clock with zero review paths offered a review link");
    emit summary->linkActivated(QStringLiteral("clock-violations"));
    if (requested != std::vector<std::size_t>{0} ||
        scope != QStringLiteral("CDC findings for clock REF & OSC (Violations only)"))
        return fail("the selected-clock summary opened the wrong violation scope");
    contextView->click();
    topology->focusClock(ClockId{3});
    if (!chooseClockDiagramAction(*topology, *canvas, 3, QStringLiteral("Review CDC paths (1)")) ||
        scope != QStringLiteral("CDC findings for clock candidate") || requested != std::vector<std::size_t>{3})
        return fail("opening a clock's CDC findings included another clock's paths");
    if (!chooseClockDiagramAction(*topology, *canvas, 3, QStringLiteral("Open CDC review paths (1)")) ||
        !chooseClockDiagramAction(*topology, *canvas, 3, QStringLiteral("Review CDC violations (0)"), false) ||
        scope != QStringLiteral("CDC findings for clock candidate (Review only)") ||
        requested != std::vector<std::size_t>{3})
        return fail("the clock menu did not isolate a potential-risk path");
    topology->focusClock(ClockId{5});
    cdcReview->click();
    if (requested != std::vector<std::size_t>{1} ||
        !summaryText().contains(QStringLiteral("CDC violations 0 · CDC review 1")))
        return fail("the virtual family counted an unclocked launch or a safe waived path");

    auto remappedFindings = std::make_shared<opencdc::cdc::CdcResult>();
    remappedFindings->paths.assign(findings->paths.begin(), findings->paths.begin() + 5);
    const std::array<std::size_t, 5> remappedIds{41, 19, 12, 7, 2};
    for (std::size_t row = 0; row < remappedIds.size(); ++row)
        remappedFindings->paths[row].id = remappedIds[row];
    auto remappedTree = std::make_shared<opencdc::engine::AnalysisResult>(*withFindings);
    remappedTree->cdc = remappedFindings;
    view.setResult(remappedTree);
    topology->focusClock(ClockId{0});
    cdcReview->click();
    if (requested != std::vector<std::size_t>{41, 19, 12, 7})
        return fail("clock family review reordered path identities or repeated an internal crossing");
    emit summary->linkActivated(QStringLiteral("clock-violations"));
    if (requested != std::vector<std::size_t>{41, 12})
        return fail("clock family review did not preserve the violation order");
    emit summary->linkActivated(QStringLiteral("clock-review"));
    if (requested != std::vector<std::size_t>{19, 7})
        return fail("clock family review did not preserve the review order");
    topology->focusClock(ClockId{3});
    selectedReview->click();
    if (requested != std::vector<std::size_t>{7})
        return fail("a same-clock crossing was repeated or used its analysis row as the path ID");
    topology->focusClock(ClockId{5});
    cdcReview->click();
    if (requested != std::vector<std::size_t>{19})
        return fail("the indexed virtual family counted an unclocked launch or a safe waived path");
    view.setResult(withFindings);
    cdcReview->click();
    if (requested != std::vector<std::size_t>{1})
        return fail("clock family review retained path IDs from the previous result");

    diagram->setCurrentIndex(1);
    view.setResult(std::make_shared<opencdc::engine::AnalysisResult>(*withFindings));
    if (diagram->currentIndex() != 1 || !families->currentText().startsWith(QStringLiteral("virtual_rx (")) ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC violations 0 · CDC review 1")))
        return fail("refreshing the selected family returned to the highest-ranked family");
    topology->focusClock(ClockId{7});
    if (cdcReview->isEnabled() || !summaryText().contains(QStringLiteral("CDC violations 0 · CDC review 0")))
        return fail("the clock tree carried another family's CDC findings into an empty scope");
    diagram->setCurrentIndex(1);
    if (button->isEnabled() || columnBar->isVisible() ||
        !summary->text().contains(QStringLiteral("No CDC violations or review paths")))
        return fail("an empty CDC flow scope retained a previous export or column headings");
    topology->focusClock(ClockId{0});
    if (diagram->currentIndex() != 0 || columnBar->isVisible())
        return fail("focusing a clock did not switch from CDC flows to the source tree without column headings");
    diagram->setCurrentIndex(1);
    if (!topology->exportSvg(path).isEmpty())
        return fail("could not export the selected family's CDC directions");
    const auto directionSvg = read();
    if (directionSvg.count(">Launch</text>") != 1 || directionSvg.count(">Capture</text>") != 1 ||
        !directionSvg.contains("Directions 1–4 of 4") || !directionSvg.contains("Unclocked reset input → candidate_div") ||
        !directionSvg.contains("virtual_rx → sysclk90") || directionSvg.count("<polygon") != 4)
        return fail("the directional SVG lost its headings, an unclocked reset, an external endpoint, or an arrow");
    if (selectionAction->isEnabled() || directionSvg.contains("class=\"flow-selection\"") ||
        topology->exportSvg(path, SvgScope::FlowSelection).isEmpty() || read() != directionSvg)
        return fail("exporting a direction without a selection replaced the full-page SVG");
    const auto relationAction = QStringLiteral("Review clock relation");
    flowSearch->setText(QStringLiteral("Unclocked reset input"));
    const auto unclockedItems = canvas->scene()->items();
    const auto unclockedRow = std::ranges::find_if(unclockedItems, [](const QGraphicsItem* item) {
        return item->data(opencdc::gui::SchematicCanvas::kNodeIdRole).isValid();
    });
    if (unclockedRow == unclockedItems.end() ||
        !chooseClockDiagramAction(*topology, *canvas,
            (*unclockedRow)->data(opencdc::gui::SchematicCanvas::kNodeIdRole).toULongLong(), relationAction, false))
        return fail("an unclocked reset arrow offered a clock-to-clock relation");
    flowSearch->clear();
    view.setActiveProject({opencdc::fromUtf8(path.toStdString())});
    if (!topology->exportSvg(path).contains(QStringLiteral("would overwrite project input")) || read() != directionSvg)
        return fail("the directional SVG export could overwrite a project input");
    view.setActiveProject({});

    flowScope->setCurrentIndex(1);
    if (families->isEnabled() || !summaryText().contains(QStringLiteral("Directions 1–5 of 5 · CDC violations 5 · CDC review 2")))
        return fail("the project flow count missed a family or double counted a crossing");
    flowSearch->setText(QStringLiteral("  CYCLE_A "));
    if (!summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC violations 3 · CDC review 0")) ||
        !topology->exportSvg(path).isEmpty() || !read().contains("Project CDC flows") ||
        !read().contains("Clock search CYCLE_A") || !read().contains("Unresolved launch clock → cycle_a"))
        return fail("the project SVG lost the clock search, direction, or matched result count");
    if (!chooseClockDiagramAction(*topology, *canvas, 0, relationAction, false) ||
        !chooseClockDiagramAction(*topology, *canvas, 0, QStringLiteral("Review CDC paths (3)")) ||
        requested != std::vector<std::size_t>{5, 6, 7} ||
        scope != QStringLiteral("CDC findings Unresolved launch clock → cycle_a"))
        return fail("the unresolved direction menu did not preserve its findings scope");
    flowScope->setCurrentIndex(0);
    if (button->isEnabled() || !families->isEnabled() || !summary->text().contains(QStringLiteral("No CDC flows match")))
        return fail("switching back to the selected family included another family's matches");
    topology->focusFlow({{ClockId{}, ClockId{6}, false}, opencdc::gui::ClockFlowStatus::Violations});
    if (restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC violations 3")))
        return fail("a direction outside the selected family could not be highlighted");
    restoreFlow->click();
    flowSearch->clear();

    auto pagedCdc = std::make_shared<opencdc::cdc::CdcResult>();
    const auto addFlow = [](opencdc::cdc::CdcResult& cdc, std::uint32_t launch, std::uint32_t capture,
                            opencdc::cdc::AnalysisStatus status) {
        auto& path = cdc.paths.emplace_back();
        path.id = cdc.paths.size() - 1;
        path.fingerprint = "synthetic-flow-" + std::to_string(path.id);
        path.srcClock.clock = ClockId{launch};
        path.dstClock.clock = ClockId{capture};
        path.status = status;
    };
    for (std::uint32_t id = 1; id <= 17; ++id)
        addFlow(*pagedCdc, 0, id, Violation);
    addFlow(*pagedCdc, 1, 0, Violation);
    addFlow(*pagedCdc, 0, 1, NeedsReview);
    addFlow(*pagedCdc, 0, 1, Safe);
    largeResult->cdc = pagedCdc;
    topology->setResult(largeResult);
    const auto openFlow = [&](std::size_t index) {
        const auto position = flowPosition(index);
        if (!position)
            return false;
        sendFlowMouse(QEvent::MouseButtonDblClick, *position, Qt::LeftButton, Qt::LeftButton);
        return true;
    };
    if (!nextFlow->isEnabled() || previousFlow->isEnabled() ||
        !summaryText().contains(QStringLiteral("Directions 1–16 of 18")))
        return fail("the CDC flow page did not limit the number of displayed directions");
    view.resize(540, 700);
    QApplication::processEvents();
    const auto narrowBounds = canvas->mapFromScene(canvas->scene()->itemsBoundingRect()).boundingRect();
    if (canvas->viewport()->width() >= 650 || narrowBounds.left() < 0 ||
        narrowBounds.right() >= canvas->viewport()->width() || canvas->horizontalScrollBar()->maximum() != 0 ||
        canvas->verticalScrollBar()->maximum() == 0)
        return fail("a tall flow page clipped the endpoints or lost vertical scrolling in a narrow pane");
    auto flowHeaders = columnBar->findChildren<QLabel*>();
    const auto flowHeaderArea = columnBar->geometry();
    if (!columnBar->isVisible() || flowHeaders.size() != 2 ||
        flowHeaderArea.bottom() + 1 != canvas->viewport()->geometry().top())
        return fail("the CDC flow headings were not fixed above the canvas");
    for (const auto edge : {canvas->verticalScrollBar()->minimum(), canvas->verticalScrollBar()->maximum()}) {
        canvas->verticalScrollBar()->setValue(edge);
        if (columnBar->geometry() != flowHeaderArea || flowHeaders.front()->text() != QStringLiteral("Launch") ||
            flowHeaders.back()->text() != QStringLiteral("Capture"))
            return fail("scrolling a CDC flow page hid or moved its column headings");
    }
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto flowShot = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-flow-headings.png"));
        if (!topology->grab().save(flowShot))
            return fail("could not save the scrolled CDC flow preview");
    }
    const auto lastRow = flowPosition(15);
    if (!lastRow || flowSelection->isVisible())
        return fail("the CDC flow page was not ready to select its last row");
    sendFlowMouse(QEvent::MouseButtonPress, *lastRow, Qt::LeftButton, Qt::LeftButton);
    sendFlowMouse(QEvent::MouseButtonRelease, *lastRow, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    if (!flowSelection->isVisible() || !hasHighlightedFlow(*canvas, 15, true) ||
        canvas->horizontalScrollBar()->maximum() != 0)
        return fail("showing the direction details displaced or clipped the clicked row at the bottom of the page");

    const auto originalMinimumHeight = canvas->minimumHeight();
    const auto originalMaximumHeight = canvas->maximumHeight();
    const auto roomyScale = canvas->transform().m11();
    canvas->setFixedHeight(62);
    QApplication::processEvents();
    if (!hasHighlightedFlow(*canvas, 15, true) || canvas->transform().m11() >= roomyScale ||
        canvas->horizontalScrollBar()->maximum() != 0 || canvas->verticalScrollBar()->maximum() == 0)
        return fail("a short flow viewport clipped the selected row or lost vertical scrolling");
    sendKey(canvas, Qt::Key_Down);
    if (!hasHighlightedFlow(*canvas, 16, true) || !previousFlow->isEnabled())
        return fail("keyboard paging clipped the selected direction in a short viewport");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto compactShot = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-short-direction.png"));
        const QRect selectionArea(canvas->mapTo(topology, QPoint{}),
                                  flowSelection->mapTo(topology, flowSelection->rect().bottomRight()));
        if (!topology->grab(selectionArea).save(compactShot))
            return fail("could not save the short selected-direction preview");
    }
    sendKey(canvas, Qt::Key_Up);
    if (!hasHighlightedFlow(*canvas, 15, true) || previousFlow->isEnabled())
        return fail("returning to the previous short page lost the selected direction");
    canvas->setMinimumHeight(originalMinimumHeight);
    canvas->setMaximumHeight(originalMaximumHeight);
    QApplication::processEvents();
    if (!hasHighlightedFlow(*canvas, 15, true) || qAbs(canvas->transform().m11() - roomyScale) > 0.02)
        return fail("enlarging the flow viewport did not restore the direction's readable scale");
    flowSearch->setText(QStringLiteral("root"));
    flowSearch->clear();
    QApplication::processEvents();
    flowHeaders = columnBar->findChildren<QLabel*>();
    if (flowHeaders.size() != 2)
        return fail("resetting the flow selection lost the two endpoint headings");
    canvas->zoomBy(2.0);
    if (horizontal->maximum() == 0)
        return fail("zooming the CDC flow page did not expose horizontal scrolling");
    for (const auto edge : {horizontal->minimum(), horizontal->maximum()}) {
        horizontal->setValue(edge);
        const auto launch = canvas->mapFromScene(QPointF(20 + 13, 0)).x();
        const auto capture = canvas->mapFromScene(QPointF(20 + 244 + 232 + 13, 0)).x();
        if (flowHeaders.front()->x() != launch || flowHeaders.back()->x() != capture)
            return fail("zooming or panning misaligned the CDC flow headings");
    }
    topology->focusFlow({{ClockId{0}, ClockId{16}, false}, opencdc::gui::ClockFlowStatus::Violations});
    if (!hasHighlightedFlow(*canvas, 15) || canvas->verticalScrollBar()->value() == 0 ||
        canvas->horizontalScrollBar()->maximum() != 0)
        return fail("locating a direction below the viewport did not scroll it into view");
    canvas->setFocus();
    canvas->zoomBy(1.6);
    horizontal->setValue(horizontal->maximum() / 3);
    const auto reviewView = canvas->savedView();
    sendKey(canvas, Qt::Key_Down);
    const auto nextPageView = canvas->savedView();
    if (!reviewView || !nextPageView || !hasHighlightedFlow(*canvas, 16) || !flowPosition(16) ||
        !previousFlow->isEnabled() || nextFlow->isEnabled() ||
        qAbs(reviewView->scale - nextPageView->scale) > 0.001 ||
        qAbs(reviewView->center.x() - nextPageView->center.x()) > 3)
        return fail("the down key did not select the next page's first direction or preserve manual zoom and pan");
    sendKey(canvas, Qt::Key_End);
    sendKey(canvas, Qt::Key_Down);
    if (!hasHighlightedFlow(*canvas, 17) || !flowPosition(17))
        return fail("the last direction was not visible at the keyboard navigation boundary");
    sendKey(canvas, Qt::Key_Up);
    sendKey(canvas, Qt::Key_Up);
    if (!hasHighlightedFlow(*canvas, 15) || !flowPosition(15) || previousFlow->isEnabled())
        return fail("the up key did not return to the previous page's last direction");
    sendKey(canvas, Qt::Key_Home);
    sendKey(canvas, Qt::Key_Up);
    sendKey(canvas, Qt::Key_Down, Qt::ShiftModifier);
    sendKey(flowSearch, Qt::Key_Down);
    if (!hasHighlightedFlow(*canvas, 0) || !flowPosition(0))
        return fail("the first direction was lost at the boundary or when a different control handled the arrow key");
    flowStatus->setCurrentIndex(2);
    sendKey(canvas, Qt::Key_Down);
    if (!hasHighlightedFlow(*canvas, 0) || !selectionAction->isEnabled() ||
        !flowSelection->toPlainText().contains(QStringLiteral("Selected direction · CDC review 1")))
        return fail("keyboard selection did not follow the active review filter");
    sendKey(canvas, Qt::Key_Return);
    if (requested != std::vector<std::size_t>{18} || scope != QStringLiteral("CDC findings root → derived_1 (Review only)"))
        return fail("the return key opened findings outside the keyboard-selected direction and filter");
    flowStatus->setCurrentIndex(0);
    flowSearch->setText(QStringLiteral("root"));
    flowSearch->clear();
    (*fit)->click();
    const auto fitAllScale = canvas->transform().m11();
    topology->setResult(largeResult);
    if (qAbs(canvas->transform().m11() - fitAllScale) > 0.015 ||
        !canvas->viewport()->rect().contains(canvas->mapFromScene(canvas->scene()->itemsBoundingRect()).boundingRect()))
        return fail("refreshing the same flow page lost the requested Fit all view");
    view.resize(1150, 750);
    QApplication::processEvents();
    if (!openFlow(0) || !hasHighlightedFlow(*canvas, 0) || requested != std::vector<std::size_t>{0, 18} ||
        scope != QStringLiteral("CDC findings root → derived_1"))
        return fail("a directed flow included a safe or reverse path");
    const auto compareAction = QStringLiteral("Compare both directions");
    if (!chooseClockDiagramAction(*topology, *canvas, 0, compareAction))
        return fail("the forward arrow did not offer a two-direction comparison");
    const auto reverseAction = QStringLiteral("Show reverse direction");
    if (restoreFlow->isHidden() || nextFlow->isVisible() || previousFlow->isVisible() ||
        !summaryText().contains(QStringLiteral("Directions 1–2 of 2 · CDC violations 2 · CDC review 1")) ||
        !summary->text().contains(QStringLiteral("Both directions · All findings")) ||
        !hasHighlightedFlow(*canvas, 0) || !chooseClockDiagramAction(*topology, *canvas, 0, reverseAction) ||
        !hasHighlightedFlow(*canvas, 17) || !summary->text().contains(QStringLiteral("Both directions · All findings")))
        return fail("the pair comparison did not show both directions or keep them visible while switching");
    const QFileInfo comparisonShot(screenshot);
    const auto pairStem = screenshot.isEmpty() || !project.isEmpty() ? dir.filePath(QStringLiteral("comparison"))
        : comparisonShot.dir().filePath(comparisonShot.completeBaseName() + QStringLiteral("-comparison"));
    QFile pairDrawing(pairStem + QStringLiteral(".svg"));
    if (!topology->exportSvg(pairDrawing.fileName()).isEmpty() || !pairDrawing.open(QIODevice::ReadOnly))
        return fail("could not export the direction comparison");
    const auto pairSvg = pairDrawing.readAll();
    if (!pairSvg.contains("<title>CDC direction comparison</title>") ||
        !pairSvg.contains("<title>root → derived_1\nCDC violations 1 · CDC review 1</title>") ||
        !pairSvg.contains("<title>derived_1 → root\nCDC violations 1 · CDC review 0</title>") ||
        pairSvg.count("<polygon") != 2 || pairSvg.contains("derived_17"))
        return fail("the pair SVG combined the findings or included an unrelated arrow");
    if (!screenshot.isEmpty() && project.isEmpty() && !topology->grab().save(pairStem + QStringLiteral(".png")))
        return fail("could not save the direction comparison preview");
    if (!openFlow(17) || requested != std::vector<std::size_t>{17} || !openFlow(0) ||
        requested != std::vector<std::size_t>{0, 18})
        return fail("the pair comparison opened findings from the other direction");
    topology->setResult(std::make_shared<opencdc::engine::AnalysisResult>(*largeResult));
    if (restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) ||
        !summary->text().contains(QStringLiteral("Both directions · All findings")))
        return fail("refreshing the results lost a valid direction comparison");
    auto oneWayCdc = std::make_shared<opencdc::cdc::CdcResult>(*pagedCdc);
    oneWayCdc->paths[17].status = Safe;
    auto oneWay = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    oneWay->cdc = oneWayCdc;
    topology->setResult(oneWay);
    if (!restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) ||
        !summaryText().contains(QStringLiteral("Directions 1–16 of 17")))
        return fail("a removed reverse finding did not restore the original filtered view");
    topology->setResult(largeResult);
    if (!chooseClockDiagramAction(*topology, *canvas, 0, reverseAction))
        return fail("the forward arrow did not offer a jump to its reverse direction");
    if (nextFlow->isEnabled() || !previousFlow->isEnabled() || !topology->exportSvg(path).isEmpty() ||
        !read().contains("Directions 17–18 of 18") || !hasHighlightedFlow(*canvas, 17) || !restoreFlow->isHidden())
        return fail("locating a flow did not highlight the correct arrow and export its page");
    const auto highlights = [](const QByteArray& svg, const QByteArray& direction) {
        const auto title = svg.indexOf("<title>" + direction + '\n');
        const auto marker = svg.indexOf("class=\"flow-selection\"");
        return title >= 0 && marker > title && marker < svg.indexOf("</g>", title) &&
               svg.lastIndexOf("class=\"flow-selection\"") == marker;
    };
    if (!highlights(read(), "derived_1 → root") || !selectionAction->isEnabled() || !button->menu() ||
        !button->menu()->actions().contains(selectionAction))
        return fail("the current-page SVG did not preserve the highlighted direction");
    const auto selectionPath = dir.filePath(QStringLiteral("selected-flow.svg"));
    if (!topology->exportSvg(selectionPath, SvgScope::FlowSelection).isEmpty())
        return fail("could not export the selected CDC direction");
    QFile selectionFile(selectionPath);
    if (!selectionFile.open(QIODevice::ReadOnly))
        return fail("could not open the selected CDC direction SVG");
    const auto selectionSvg = selectionFile.readAll();
    if (!highlights(selectionSvg, "derived_1 → root") || !selectionSvg.contains("Selected CDC direction") ||
        !selectionSvg.contains("CDC violations 1") || selectionSvg.contains("root → derived_17") ||
        selectionSvg.count("<polygon") != 1)
        return fail("the compact SVG included another direction or used the full page counts");
    view.setActiveProject({opencdc::fromUtf8(selectionPath.toStdString())});
    if (!topology->exportSvg(selectionPath, SvgScope::FlowSelection).contains("would overwrite project input"))
        return fail("the selected direction SVG could overwrite a project input");
    view.setActiveProject({});
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto stem = shot.dir().filePath(shot.completeBaseName());
        if (!topology->exportSvg(stem + QStringLiteral("-selected-flow.svg"), SvgScope::FlowSelection).isEmpty() ||
            !topology->exportSvg(stem + QStringLiteral("-selected-flow-page.svg")).isEmpty())
            return fail("could not save the selected direction and full-page SVGs");
    }
    emit canvas->nodeDoubleClicked(0);
    if (requested != std::vector<std::size_t>{0, 18})
        return fail("an off-page CDC flow changed the selected path scope");
    if (!openFlow(17) || requested != std::vector<std::size_t>{17} ||
        scope != QStringLiteral("CDC findings derived_1 → root"))
        return fail("the reverse CDC flow did not select only its own path");
    if (!openFlow(16) || !topology->exportSvg(path).isEmpty() ||
        !highlights(read(), "root → derived_17") || !openFlow(17))
        return fail("the page SVG retained an earlier selection after opening a different arrow");
    if (!chooseClockDiagramAction(*topology, *canvas, 16, reverseAction, false) ||
        !chooseClockDiagramAction(*topology, *canvas, 16, compareAction, false))
        return fail("a one-way flow offered a reverse direction with no findings");
    if (!chooseClockDiagramAction(*topology, *canvas, 17, relationAction, true, [&] {
            flowSearch->setText(QStringLiteral("absent clock name"));
        }) || tabs->currentWidget() != topology)
        return fail("a flow hidden while its menu was open changed the clock relation");
    flowSearch->setText(QStringLiteral("absent clock name"));
    byEndpoint->click();
    launchSearch->setText(QStringLiteral("  DERIVED_1 "));
    captureSearch->setText(QStringLiteral("ROOT "));
    topology->setResult(largeResult);
    if (!byEndpoint->isChecked() || flowSearch->isVisible() || !launchSearch->isVisible() ||
        !captureSearch->isVisible() || !summaryText().contains(QStringLiteral("Directions 1–1 of 1")) ||
        !topology->exportSvg(path).isEmpty() || !openFlow(17) || requested != std::vector<std::size_t>{17})
        return fail("the endpoint filter lost or reversed its selected direction after refresh");
    const auto endpointSvg = read();
    if (!endpointSvg.contains("Launch clock search DERIVED_1 · Capture clock search ROOT") ||
        endpointSvg.contains("root → derived_1") || endpointSvg.contains("absent clock name"))
        return fail("the SVG did not capture only the active endpoint filters and direction");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto stem = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-endpoints"));
        QApplication::processEvents();
        if (!topology->grab().save(stem + QStringLiteral(".png")) ||
            !topology->exportSvg(stem + QStringLiteral(".svg")).isEmpty())
            return fail("could not save the endpoint filter preview and SVG");
    }
    if (!chooseClockDiagramAction(*topology, *canvas, 17, reverseAction) || restoreFlow->isHidden() ||
        !hasHighlightedFlow(*canvas, 0) || launchSearch->isVisible() ||
        requested != std::vector<std::size_t>{17})
        return fail("the reverse jump did not isolate a direction outside the endpoint filters");
    restoreFlow->click();
    if (!restoreFlow->isHidden() || !launchSearch->isVisible() || !hasHighlightedFlow(*canvas, 17) ||
        launchSearch->text() != QStringLiteral("  DERIVED_1 ") || captureSearch->text() != QStringLiteral("ROOT "))
        return fail("the reverse jump did not restore the previous direction and endpoint filters");
    captureSearch->setText(QStringLiteral("derived_17"));
    if (button->isEnabled() || !summary->text().contains(QStringLiteral("No CDC flows match")))
        return fail("a match for only one endpoint survived a two-endpoint search");
    topology->focusFlow({{ClockId{0}, ClockId{1}, false}, opencdc::gui::ClockFlowStatus::Violations});
    if (restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) || launchSearch->isVisible())
        return fail("locating a direction could not temporarily bypass the endpoint filters");
    restoreFlow->click();
    if (!restoreFlow->isHidden() || !captureSearch->isVisible() ||
        !summary->text().contains(QStringLiteral("No CDC flows match")))
        return fail("returning from a path did not restore the endpoint filter");
    captureSearch->setText(QStringLiteral("ROOT"));
    launchSearch->clear();
    if (!openFlow(17) || requested != std::vector<std::size_t>{17})
        return fail("a capture-only search did not open its matching direction");
    byEndpoint->click();
    if (!flowSearch->isVisible() || launchSearch->isVisible() || flowSearch->text() != QStringLiteral("absent clock name") ||
        !summary->text().contains(QStringLiteral("No CDC flows match")))
        return fail("returning to either-clock search lost the previous query");
    flowSearch->setText(QStringLiteral(" DERIVED_17 "));
    if (!summaryText().contains(QStringLiteral("Directions 1–1 of 1")) || previousFlow->isVisible() || nextFlow->isVisible())
        return fail("searching from the last page did not reset pagination");
    emit canvas->nodeDoubleClicked(17);
    if (requested != std::vector<std::size_t>{17} || scope != QStringLiteral("CDC findings derived_1 → root"))
        return fail("a direction hidden by search was still clickable");
    if (!openFlow(16) || requested != std::vector<std::size_t>{16})
        return fail("a direction selected after searching did not open the matching path");
    flowSearch->clear();
    flowStatus->setCurrentIndex(2);
    if (!summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC review 1")) ||
        !chooseClockDiagramAction(*topology, *canvas, 0, QStringLiteral("Review CDC paths (1)")) ||
        requested != std::vector<std::size_t>{18} ||
        scope != QStringLiteral("CDC findings root → derived_1 (Review only)") || !topology->exportSvg(path).isEmpty())
        return fail("the review filter kept a violating or safe path on the selected direction");
    const auto reviewSvg = read();
    if (!reviewSvg.contains(">CDC review 1</text>") || reviewSvg.contains("CDC violations") ||
        reviewSvg.count("stroke-dasharray=") != 1 || reviewSvg.count("<polygon") != 1)
        return fail("the review SVG did not distinguish its review-only arrow");
    if (!chooseClockDiagramAction(*topology, *canvas, 0, compareAction) || restoreFlow->isHidden() ||
        !summaryText().contains(QStringLiteral("Directions 1–2 of 2 · CDC violations 2 · CDC review 1")) ||
        !topology->exportSvg(selectionPath, SvgScope::FlowSelection).isEmpty())
        return fail("review-only filters hid findings from the explicit comparison");
    restoreFlow->click();
    if (!restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) || flowStatus->currentIndex() != 2 ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC review 1")))
        return fail("leaving a comparison did not restore the original direction and verdict filter");
    if (!chooseClockDiagramAction(*topology, *canvas, 0, reverseAction) || restoreFlow->isHidden() ||
        !hasHighlightedFlow(*canvas, 17) || flowStatus->currentIndex() != 2 ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC violations 1")))
        return fail("the reverse jump did not show the other direction's available findings");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const QFileInfo shot(screenshot);
        const auto stem = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-reverse"));
        QApplication::processEvents();
        if (!topology->grab().save(stem + QStringLiteral(".png")) ||
            !topology->exportSvg(stem + QStringLiteral(".svg")).isEmpty())
            return fail("could not save the isolated reverse direction");
    }
    restoreFlow->click();
    if (!restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) || flowStatus->currentIndex() != 2 ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC review 1")))
        return fail("back from the reverse violation did not restore the original review-only direction");
    flowStatus->setCurrentIndex(1);
    if (!summaryText().contains(QStringLiteral("Directions 1–16 of 18 · This page · CDC violations 16")) ||
        !summaryText().contains(QStringLiteral("All matching directions · CDC violations 18")) ||
        !openFlow(0) || requested != std::vector<std::size_t>{0} ||
        !topology->exportSvg(path).isEmpty())
        return fail("the violation filter retained a review path or lost the pagination");
    const auto violatingSvg = read();
    if (!violatingSvg.contains("Violations only") || violatingSvg.contains("CDC review") ||
        violatingSvg.contains("stroke-dasharray=") || violatingSvg.count("<polygon") != 16)
        return fail("the filtered SVG claimed review counts or included directions from another page");
    QTextDocument pagedSummary;
    pagedSummary.setHtml(summary->text());
    const auto pageCount = pagedSummary.find(QStringLiteral("CDC violations 16"));
    const auto scopeCount = pagedSummary.find(QStringLiteral("CDC violations 18"));
    if (pageCount.isNull() || scopeCount.isNull() || pageCount.selectionStart() >= scopeCount.selectionStart() ||
        pageCount.charFormat().background().color() != QColor(QStringLiteral("#fce8eb")) ||
        scopeCount.charFormat().background().color() != pageCount.charFormat().background().color() ||
        pagedSummary.toPlainText().contains(QStringLiteral("CDC review")))
        return fail("the paged flow summary lost the violation badges or the filtered page and scope counts");

    flowScope->setCurrentIndex(1);
    flowSearch->setText(QStringLiteral("root"));
    nextFlow->click();
    if (!openFlow(17) || requested != std::vector<std::size_t>{17})
        return fail("the reverse direction could not be selected on its original page");
    topology->focusFlow({{ClockId{0}, ClockId{1}, false}, opencdc::gui::ClockFlowStatus::Review});
    topology->setResult(std::make_shared<opencdc::engine::AnalysisResult>(*largeResult));
    if (restoreFlow->isHidden() || button->menu() || !hasHighlightedFlow(*canvas, 0) ||
        !summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC review 1")))
        return fail("rerunning lost the highlighted direction or its isolated review status");
    const auto isolatedPath = dir.filePath(QStringLiteral("isolated-flow.svg"));
    QFile isolatedFile(isolatedPath);
    if (!topology->exportSvg(isolatedPath, SvgScope::FlowSelection).isEmpty() ||
        !isolatedFile.open(QIODevice::ReadOnly))
        return fail("could not export the isolated direction");
    const auto isolatedSvg = isolatedFile.readAll();
    if (!highlights(isolatedSvg, "root → derived_1") || !isolatedSvg.contains("CDC review 1") ||
        isolatedSvg.contains("CDC violations") || isolatedSvg.count("stroke-dasharray=") != 1)
        return fail("exporting the selected direction lost its isolated review filter");
    auto withoutReview = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    auto revisedCdc = std::make_shared<opencdc::cdc::CdcResult>(*pagedCdc);
    revisedCdc->paths[18].status = Safe;
    withoutReview->cdc = revisedCdc;
    topology->setResult(withoutReview);
    if (!restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 17) ||
        flowStatus->currentIndex() != 1 || flowSearch->text() != QStringLiteral("root") ||
        !summaryText().contains(QStringLiteral("Directions 17–18 of 18")))
        return fail("a removed isolated finding did not restore the previous direction, filters and page");
    topology->setResult(largeResult);
    if (!openFlow(17) || requested != std::vector<std::size_t>{17})
        return fail("the restored flow page opened a different direction");

    std::function<QString()> writeFlowReport;
    QObject::connect(topology, &opencdc::gui::ClockTopology::exportPrepared, &view,
                     [&](const QString&, std::function<QString()> work) { writeFlowReport = std::move(work); });
    const auto shot = QFileInfo(screenshot);
    const auto reportFile = screenshot.isEmpty() || !project.isEmpty() ? dir.filePath(QStringLiteral("flows.html"))
        : shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-all-flows.html"));
    if (!button->menu() || !button->menu()->actions().contains(reportAction))
        return fail("the SVG button did not expose the full CDC flow export");
    view.setActiveProject({opencdc::fromUtf8(path.toStdString())});
    if (!topology->startFlowReport(path).contains(QStringLiteral("would overwrite project input")) || writeFlowReport ||
        read() != violatingSvg)
        return fail("the flow report could overwrite a protected project input");
    view.setActiveProject({});
    if (!topology->startFlowReport(reportFile).isEmpty() || !writeFlowReport ||
        !summaryText().contains(QStringLiteral("Directions 17–18 of 18")))
        return fail("preparing the full report failed or moved away from the visible page");
    flowSearch->setText(QStringLiteral("no such direction"));
    if (topology->startFlowReport(reportFile).isEmpty())
        return fail("an empty flow scope allowed a report from the previous result");
    if (const auto error = writeFlowReport(); !error.isEmpty())
        return fail("the captured full report could not be written after changing the search");
    QFile savedReport(reportFile);
    if (!savedReport.open(QIODevice::ReadOnly))
        return fail("the full flow report was not published");
    const auto html = savedReport.readAll();
    if (html.contains("<aside class=\"project-coverage-summary\">") ||
        html.contains("class=\"project-coverage-notice\""))
        return fail("a fully covered offline report acquired a stale coverage notice");
    if (html.count("<section id=\"page-") != 2 || html.count("<polygon") != 18 ||
        !html.contains("id=\"page-2\"") || !html.contains("href=\"#page-2\"") ||
        !html.contains("Directions 1–16 of 18 · This page · CDC violations 16") ||
        !html.contains("Directions 17–18 of 18 · This page · CDC violations 2") ||
        html.count(">All matching directions · CDC violations 18</text>") != 2 ||
        !html.contains("Project CDC flows") || !html.contains("Violations only · Clock search root") ||
        !html.contains("derived_1 → root") || html.contains("CDC review") || html.contains("no such direction"))
        return fail("the HTML export lost a page, a direction or its captured filters");
    if (!html.contains("id=\"direction-search\"") || html.contains("class=\"flow-selection\"") ||
        !html.contains("href=\"#direction-18\">derived_1 → root</a><span>CDC violations 1</span>") ||
        html.count("class=\"flow-target\"") != 18 ||
        html.indexOf("id=\"direction-18\"") <= html.indexOf("id=\"page-2\""))
        return fail("the direction index lost the last directed entry, its page or highlight");
    if (html.count("data-reverse=\"direction-") != 2 ||
        !html.contains("data-direction=\"direction-1\" data-reverse=\"direction-18\"") ||
        !html.contains("data-direction=\"direction-18\" data-reverse=\"direction-1\""))
        return fail("the offline report did not expose comparisons for the reciprocal pair across pages");
    if (!html.contains("id=\"save-comparison\" download=\"cdc-direction-comparison.svg\"") ||
        !html.contains("data-svg-scope=\"Project CDC flows · Violations only · Clock search root · Project ") ||
        !html.contains("Analyzed Time unavailable") ||
        html.contains("<template id=\"clock-names-heading\""))
        return fail("the offline comparison cannot save a standalone SVG with its captured scope");
    if (html.count("class=\"flow-size\" aria-pressed=\"false\"") != 3 ||
        html.count("class=\"flow-viewport\" role=\"region\" tabindex=\"0\"") != 3 ||
        !html.contains("aria-controls=\"comparison-drawing\"") ||
        !html.contains("aria-controls=\"page-1-diagram\"") || !html.contains("aria-controls=\"page-2-diagram\"") ||
        !html.contains("id=\"page-2-diagram\" aria-label=\"CDC diagram on page 2\""))
        return fail("the offline report lost an actual-size control or its diagram region");
    if (html.count("aria-label=\"Save SVG for ") != 18 ||
        !html.contains("data-direction=\"direction-17\" aria-label=\"Save SVG for root → derived_17\""))
        return fail("the offline index did not offer single-direction SVGs on every page");
    for (int number = 1; number <= 18; ++number) {
        const auto anchor = QByteArray("direction-") + QByteArray::number(number) + '"';
        if (html.count("href=\"#" + anchor) != 1 || html.count("id=\"" + anchor) != 1)
            return fail("a direction index link has no unique SVG target");
    }
    if (html.contains("id=\"direction-verdict\"") || html.count("<li data-violation") != 18 ||
        html.contains("<li data-review"))
        return fail("the offline index lost the one-verdict export scope");

    auto indexFindings = std::make_shared<opencdc::cdc::CdcResult>(*pagedCdc);
    indexFindings->paths[17].status = NeedsReview;
    addFlow(*indexFindings, 0, 18, NeedsReview);
    auto indexResult = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    indexResult->cdc = indexFindings;
    indexResult->design = incompleteDesign;
    indexResult->project.name = "Board <A> & Rev 1";
    indexResult->project.top = "bridge_top";
    indexResult->startedAtUtc = "2026-01-02T03:04:05Z";
    std::function<QString()> writeIndexReport;
    opencdc::gui::ClockTopology indexView;
    QObject::connect(&indexView, &opencdc::gui::ClockTopology::exportPrepared, &indexView,
                     [&](const QString&, std::function<QString()> work) { writeIndexReport = std::move(work); });
    auto* indexDiagram = indexView.findChild<QComboBox*>(QStringLiteral("clockTopologyDiagram"));
    if (!indexDiagram)
        return fail("the report verdict fixture has no diagram selector");
    indexView.setResult(indexResult);
    indexDiagram->setCurrentIndex(1);
    QFile indexReport(diagramOutputPath(QStringLiteral("verdict-index.html")));
    if (!indexView.startFlowReport(indexReport.fileName()).isEmpty() || !writeIndexReport)
        return fail("could not capture the report origin");
    indexView.setResult(complete);
    if (!writeIndexReport().isEmpty() || !indexReport.open(QIODevice::ReadOnly))
        return fail("could not generate the offline index with mixed verdicts");
    const auto indexHtml = indexReport.readAll();
    if (!indexHtml.contains("id=\"analysis-origin\"") ||
        !indexHtml.contains("Board &lt;A&gt; &amp; Rev 1") || indexHtml.contains("Board <A>") ||
        !indexHtml.contains("Top bridge_top") || !indexHtml.contains("2026-01-02T03:04:05Z"))
        return fail("the offline report lost or failed to escape its captured analysis origin");
    if (indexHtml.count("class=\"project-coverage-summary\"") != 1 ||
        indexHtml.count("class=\"project-coverage-notice\"") != 2 ||
        !indexHtml.contains("Unsupported RTL items (1)") ||
        !indexHtml.contains("data-origin-y="))
        return fail("the offline header and both SVG pages lost their captured coverage scope");
    if (!indexHtml.contains("id=\"direction-verdict\"") || indexHtml.count("<li data-violation") != 17 ||
        indexHtml.count("<li data-review") != 2 ||
        !indexHtml.contains("<li data-violation data-review><a href=\"#direction-1\">root → derived_1</a>") ||
        !indexHtml.contains("<li data-review><a href=\"#direction-19\">derived_1 → root</a>") ||
        !indexHtml.contains("data-direction=\"direction-1\" data-reverse=\"direction-19\"") ||
        indexHtml.indexOf("id=\"direction-19\"") <= indexHtml.indexOf("id=\"page-2\""))
        return fail("the offline index lost an exported verdict or a reciprocal direction on the second page");

    auto longPagedClocks = std::make_shared<opencdc::clock::ClockModel>(*largeResult->clocks);
    const auto lane2 = QString::fromStdString(laneHead + '2' + laneTail);
    longPagedClocks->clocks[0].name = lane0.toStdString();
    longPagedClocks->clocks[1].name = lane1.toStdString();
    longPagedClocks->clocks[17].name = lane2.toStdString();
    auto longPagedResult = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    longPagedResult->clocks = longPagedClocks;
    opencdc::gui::ClockTopology longReportView;
    auto* longDiagram = longReportView.findChild<QComboBox*>(QStringLiteral("clockTopologyDiagram"));
    auto* longScope = longReportView.findChild<QComboBox*>(QStringLiteral("clockFlowScope"));
    auto* longStatus = longReportView.findChild<QComboBox*>(QStringLiteral("clockFlowStatus"));
    auto* longSearch = longReportView.findChild<QLineEdit*>(QStringLiteral("clockFlowSearch"));
    auto* longNext = longReportView.findChild<QToolButton*>(QStringLiteral("nextClockFlowPage"));
    if (!longDiagram || !longScope || !longStatus || !longSearch || !longNext)
        return fail("the long-name report filters were unavailable");
    longReportView.setResult(longPagedResult);
    longDiagram->setCurrentIndex(1);
    longStatus->setCurrentIndex(1);
    longSearch->setText(lane0);
    const auto longFlowPath = diagramOutputPath(QStringLiteral("full-flow-scope.svg"));
    const auto longFamilyTitle = QStringLiteral("CDC flows for %1").arg(lane0);
    const auto longFlowFilter = QStringLiteral("Violations only · Clock search %1").arg(lane0);
    if (!longReportView.exportSvg(longFlowPath).isEmpty() ||
        svgTextByClass(longFlowPath, QLatin1StringView("flow-svg-title")) != QStringList{longFamilyTitle} ||
        svgTextByClass(longFlowPath, QLatin1StringView("flow-svg-note")) != QStringList{longFlowFilter})
        return fail("the visible SVG header truncated its family name or search filter");
    const auto secondFlowPath = diagramOutputPath(QStringLiteral("full-flow-page-2.svg"));
    longNext->click();
    if (!longReportView.exportSvg(secondFlowPath).isEmpty() ||
        svgTextByClass(longFlowPath, fullClockName) != QStringList{lane0, lane1} ||
        svgTextByClass(secondFlowPath, fullClockName) != QStringList{lane0, lane2, lane1})
        return fail("an exported flow page lost names, repeated names, or listed clocks outside that page");
    std::function<QString()> writeLongReport;
    QObject::connect(&longReportView, &opencdc::gui::ClockTopology::exportPrepared, &longReportView,
                     [&](const QString&, std::function<QString()> work) { writeLongReport = std::move(work); });
    const auto longReportPath = diagramOutputPath(QStringLiteral("full-names-offline.html"));
    QFile longReport(longReportPath);
    if (!longReportView.startFlowReport(longReportPath).isEmpty() || !writeLongReport ||
        !writeLongReport().isEmpty() || !longReport.open(QIODevice::ReadOnly))
        return fail("could not export a paginated offline comparison with long clock names");
    const auto longHtml = longReport.readAll();
    if (!longHtml.contains("<template id=\"flow-svg-caption\"") ||
        longHtml.count("class=\"flow-svg-title\"") != 2 || longHtml.count("class=\"flow-svg-note\"") != 2)
        return fail("the offline pages or downloadable SVG lost the wrapped flow scope");
    const auto namesStart = longHtml.indexOf("<template id=\"clock-names-heading\"");
    const auto namesEnd = longHtml.indexOf("<section id=\"direction-comparison\"", namesStart);
    if (namesStart < 0 || namesEnd < namesStart || longHtml.count("<template id=\"clock-name-") != 3 ||
        !longHtml.contains("data-launch-name=\"1\" data-capture-name=\"2\"><a href=\"#direction-1\"") ||
        !longHtml.contains("data-launch-name=\"2\" data-capture-name=\"1\"><a href=\"#direction-18\"") ||
        !longHtml.contains("data-launch-name=\"1\" data-capture-name=\"3\"><a href=\"#direction-17\"") ||
        longHtml.indexOf("id=\"direction-18\"") <= longHtml.indexOf("id=\"page-2\""))
        return fail("the offline report did not reuse per-clock names across the single and reciprocal directions");
    const auto names = longHtml.mid(namesStart, namesEnd - namesStart);
    if (names.count("class=\"full-clock-name\"") != 3 || !names.contains(">Full clock names</text>") ||
        !names.contains("data_lane_gen[0]") || !names.contains("data_lane_gen[1]") || !names.contains("data_lane_gen[2]") ||
        names.count("u_dqs&amp;_buffer") != 3)
        return fail("the offline comparison legend lost full endpoint text or escaped characters");
    const auto firstPage = longHtml.indexOf("<section id=\"page-1\"");
    const auto secondPage = longHtml.indexOf("<section id=\"page-2\"", firstPage);
    if (firstPage < 0 || secondPage < firstPage ||
        longHtml.mid(firstPage, secondPage - firstPage).count("class=\"full-clock-name\"") != 2 ||
        longHtml.mid(secondPage).count("class=\"full-clock-name\"") != 3)
        return fail("the offline pages lost the full names of their own visible clocks");
    flowSearch->setText(QStringLiteral("root"));
    nextFlow->click();
    if (!openFlow(17))
        return fail("the reverse direction could not be reopened after exporting");

    opencdc::gui::CdcPathView pathReview;
    pathReview.setTextFilter(QStringLiteral("absent synthetic path"));
    pathReview.setResult(largeResult);
    pathReview.setBlockerFilter([](const opencdc::cdc::CdcPath&) { return false; });
    using opencdc::gui::ClockFlowScope;
    using opencdc::gui::ClockFlowStatus;
    const ClockFlowScope reverse{{ClockId{1}, ClockId{0}, false}, ClockFlowStatus::Violations};
    pathReview.table()->sortByColumn(0, Qt::DescendingOrder);
    pathReview.showClockFindings(scope, {17, 17}, reverse);
    const auto* pathProxy = qobject_cast<const QAbstractProxyModel*>(pathReview.table()->model());
    if (!pathProxy || pathProxy->sourceModel()->rowCount() != 1 ||
        pathReview.rowCount() != static_cast<int>(pagedCdc->paths.size()) ||
        pathReview.visibleRows() != 1 || pathReview.currentPath() != 17)
        return fail("the initial path review missed the selected reverse direction");

    auto refreshedClocks = std::make_shared<opencdc::clock::ClockModel>(*largeModel);
    std::swap(refreshedClocks->clocks[1], refreshedClocks->clocks[20]);
    const auto remapClock = [](ClockId id) {
        if (id == ClockId{1})
            return ClockId{20};
        if (id == ClockId{20})
            return ClockId{1};
        return id;
    };
    for (auto& clock : refreshedClocks->clocks)
        clock.master = remapClock(clock.master);
    refreshedClocks->initRelations();
    auto refreshedCdc = std::make_shared<opencdc::cdc::CdcResult>(*pagedCdc);
    for (auto& crossing : refreshedCdc->paths) {
        crossing.srcClock.clock = remapClock(crossing.srcClock.clock);
        crossing.dstClock.clock = remapClock(crossing.dstClock.clock);
    }
    auto extra = refreshedCdc->paths[17];
    extra.fingerprint = "new-reverse-path";
    refreshedCdc->paths.insert(refreshedCdc->paths.begin(), extra);
    for (std::size_t i = 0; i < refreshedCdc->paths.size(); ++i)
        refreshedCdc->paths[i].id = i;
    auto refreshed = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    refreshed->clocks = refreshedClocks;
    refreshed->cdc = refreshedCdc;
    topology->setResult(refreshed);
    if (flowScope->currentIndex() != 1 || flowStatus->currentIndex() != 1 || flowSearch->text() != QStringLiteral("root") ||
        !summaryText().contains(QStringLiteral("Directions 1–16 of 18 · This page · CDC violations 17")) ||
        !summaryText().contains(QStringLiteral("All matching directions · CDC violations 19")) || !openFlow(0) ||
        scope != QStringLiteral("CDC findings derived_1 → root (Violations only)") ||
        requested != std::vector<std::size_t>{0, 18})
        return fail("refreshing a reordered result lost the selected direction's new page or filters");
    pathReview.setResult(refreshed);
    if (pathProxy->sourceModel()->rowCount() != 2 || pathReview.visibleRows() != 2 ||
        pathReview.currentPath() != 18 || pathProxy->index(0, 0).data(Qt::UserRole).toULongLong() != 18)
        return fail("refreshing a selected direction reused old path IDs or selected the new path by position");
    auto ambiguousClocks = std::make_shared<opencdc::clock::ClockModel>(*refreshedClocks);
    ambiguousClocks->clocks.push_back(refreshedClocks->clocks[20]);
    ambiguousClocks->initRelations();
    auto ambiguous = std::make_shared<opencdc::engine::AnalysisResult>(*refreshed);
    ambiguous->clocks = ambiguousClocks;
    if (opencdc::gui::correspondingClock(ambiguousClocks.get(), refreshedClocks.get(), ClockId{20}).valid())
        return fail("merging identical previous clocks rebound one of the ambiguous endpoints");
    pathReview.setResult(ambiguous);
    auto* back = pathReview.findChild<QPushButton*>(QStringLiteral("restorePathFilters"));
    auto* blocker = pathReview.findChild<QPushButton*>(QStringLiteral("clearPathBlocker"));
    if (!back || !blocker || !back->isHidden() || blocker->isHidden() || pathReview.visibleRows() || pathReview.currentPath() ||
        pathProxy->sourceModel()->rowCount() != pathReview.rowCount())
        return fail("an ambiguous clock match kept a scoped review or lost its prior path filter");
    pathReview.setResult(refreshed);
    pathReview.showClockFindings(scope, requested, ClockFlowScope{{ClockId{20}, ClockId{0}, false}, ClockFlowStatus::Violations});
    auto resolvedCdc = std::make_shared<opencdc::cdc::CdcResult>(*refreshedCdc);
    resolvedCdc->paths[0].status = Safe;
    resolvedCdc->paths[18].status = Safe;
    auto resolved = std::make_shared<opencdc::engine::AnalysisResult>(*refreshed);
    resolved->cdc = resolvedCdc;
    pathReview.setResult(resolved);
    if (!back->isHidden() || pathReview.visibleRows() || pathReview.currentPath())
        return fail("resolved paths remained in an active violation review after refresh");

    using opencdc::gui::ClockTreeScope;
    auto* reviewScopeLabel = pathReview.findChild<QLabel*>(QStringLiteral("pathReviewScope"));
    if (!reviewScopeLabel)
        return fail("the clock review scope label is missing");
    pathReview.setResult(largeResult);
    pathReview.showClockFindings(QStringLiteral("CDC findings for clock derived_1 (Violations only)"), {0, 17},
                                ClockTreeScope{ClockId{1}, false, ClockFlowStatus::Violations});
    pathReview.showPath(17);
    pathReview.setResult(refreshed);
    if (back->isHidden() || pathReview.visibleRows() != 3 || pathReview.currentPath() != 18 ||
        reviewScopeLabel->text() != QStringLiteral("CDC findings for clock derived_1 (Violations only)"))
        return fail("the clock tree review reused an old clock or path ID");
    pathReview.setResult(ambiguous);
    if (!back->isHidden() || pathReview.visibleRows() || pathReview.currentPath())
        return fail("matching an ambiguous clock kept its tree review");

    pathReview.setResult(withFindings);
    pathReview.showClockFindings(QStringLiteral("CDC findings for clock family REF & OSC (Review only)"), {1, 3},
                                ClockTreeScope{ClockId{0}, true, ClockFlowStatus::Review});
    auto detachedClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    detachedClocks->clocks[3].master = {};
    detachedClocks->initRelations();
    auto detached = std::make_shared<opencdc::engine::AnalysisResult>(*withFindings);
    detached->clocks = detachedClocks;
    pathReview.setResult(detached);
    if (back->isHidden() || pathReview.visibleRows() != 1 || pathReview.currentPath() != 1 ||
        reviewScopeLabel->text() != QStringLiteral("CDC findings for clock family REF & OSC (Review only)"))
        return fail("the retained family review included findings from a detached clock");
    auto mergedClocks = std::make_shared<opencdc::clock::ClockModel>(*detachedClocks);
    mergedClocks->clocks[0].master = ClockId{5};
    mergedClocks->initRelations();
    auto merged = std::make_shared<opencdc::engine::AnalysisResult>(*detached);
    merged->clocks = mergedClocks;
    pathReview.setResult(merged);
    if (!back->isHidden() || pathReview.visibleRows() || pathReview.currentPath())
        return fail("merging a family into another retained a review with a broader scope");

    auto rankingCdc = std::make_shared<opencdc::cdc::CdcResult>(*pagedCdc);
    addFlow(*rankingCdc, 0, 1, Violation);
    for (std::uint32_t id = 2; id <= 17; ++id)
        addFlow(*rankingCdc, 0, id, NeedsReview);
    addFlow(*rankingCdc, 0, 17, NeedsReview);
    addFlow(*rankingCdc, 0, 17, NeedsReview);
    auto ranking = std::make_shared<opencdc::engine::AnalysisResult>(*largeResult);
    ranking->cdc = rankingCdc;
    topology->setResult(ranking);
    flowStatus->setCurrentIndex(2);
    if (!summaryText().contains(QStringLiteral("Directions 1–16 of 17 · This page · CDC review 18")) ||
        !summaryText().contains(QStringLiteral("All matching directions · CDC review 19")) ||
        !topology->exportSvg(path).isEmpty())
        return fail("the first review page did not distinguish page findings from the filtered total");
    const auto rankedSvg = read();
    const auto highestReview = rankedSvg.indexOf("root → derived_17\n");
    const auto highestViolation = rankedSvg.indexOf("root → derived_1\n");
    if (highestReview < 0 || highestViolation <= highestReview || rankedSvg.contains("CDC violations"))
        return fail("review-only directions did not prioritize the visible review counts");
    nextFlow->click();
    if (!previousFlow->isEnabled() ||
        !summaryText().contains(QStringLiteral("Directions 17–17 of 17 · This page · CDC review 1")) ||
        !summaryText().contains(QStringLiteral("All matching directions · CDC review 19")))
        return fail("moving to the last review page reused the first page's findings");
    if (!screenshot.isEmpty() && project.isEmpty()) {
        const auto stem = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-review-page"));
        QApplication::processEvents();
        if (!topology->grab().save(stem + QStringLiteral(".png")) ||
            !topology->exportSvg(stem + QStringLiteral(".svg")).isEmpty())
            return fail("could not save the last filtered review page and SVG");
    }
    flowSearch->setText(QStringLiteral("derived_17"));
    if (!summaryText().contains(QStringLiteral("Directions 1–1 of 1 · CDC review 3")) ||
        summary->text().contains(QStringLiteral("All matching directions")) ||
        !topology->exportSvg(path).isEmpty() || read().contains("This page"))
        return fail("a one-direction search retained counts or pagination from its previous scope");

    auto escapedClocks = std::make_shared<opencdc::clock::ClockModel>(*clocks);
    escapedClocks->clocks[0].name = "SRC <&>";
    auto escapedResult = std::make_shared<opencdc::engine::AnalysisResult>(*withFindings);
    escapedResult->clocks = escapedClocks;
    topology->setResult(escapedResult);
    flowSearch->clear();
    flowStatus->setCurrentIndex(0);
    const auto escapedPath = dir.filePath(QStringLiteral("escaped-directions.html"));
    writeFlowReport = {};
    if (!topology->startFlowReport(escapedPath).isEmpty() || !writeFlowReport || !writeFlowReport().isEmpty())
        return fail("could not export clock names with markup characters");
    QFile escapedReport(escapedPath);
    if (!escapedReport.open(QIODevice::ReadOnly))
        return fail("could not read the escaped direction index");
    const auto escapedHtml = escapedReport.readAll();
    if (!escapedHtml.contains(">SRC &lt;&amp;&gt; → top.clock_distribution/generated_system_clock</a>") ||
        escapedHtml.contains("SRC <&>"))
        return fail("the direction index did not preserve clock names as plain text");
    if (escapedHtml.contains("data-reverse=") || !escapedHtml.contains("aria-label=\"Save SVG for Unclocked reset input → candidate_div\""))
        return fail("the offline report did not offer the correct export actions for nonreciprocal directions");

    view.clear();
    ClockId projectContext;
    std::optional<opencdc::gui::ClockFlowKey> projectDirection;
    std::vector<QString> projectClockNames;
    if (project.isEmpty()) {
        view.setResult(withFindings);
        topology->focusClock(ClockId{0});
    }
    else {
        diagram->setCurrentIndex(0);
        const auto config = opencdc::engine::loadProjectFile(opencdc::fromUtf8(project.toStdString()));
        if (!config)
            return fail("could not open the clock tree preview project");
        opencdc::engine::AnalysisSession session;
        opencdc::NullProgressSink progress;
        opencdc::CancellationToken cancel;
        view.setActiveProject(opencdc::engine::reportProjectPaths(config.value()));
        const auto analyzed = session.run(config.value(), progress, cancel);
        view.setResult(analyzed);
        if (!button->isEnabled())
            return fail("the analyzed project had no clock tree to preview");
        const auto& projectClocks = analyzed->clocks->clocks;
        const auto derived = std::ranges::find_if(projectClocks, [](const auto& clock) { return clock.master.valid(); });
        const auto index = derived == projectClocks.end() ? 0u
            : static_cast<std::uint32_t>(derived - projectClocks.begin());
        projectContext = ClockId{index};
        if (analyzed->cdc && !screenshot.isEmpty()) {
            std::set<opencdc::gui::ClockFlowKey> directions;
            for (const auto& finding : analyzed->cdc->paths) {
                const auto key = opencdc::gui::clockFlowKey(finding, analyzed->clocks.get());
                if (key.launch.valid() && key.capture.valid() && key.launch != key.capture &&
                    opencdc::gui::clockFlowFindingStatus(finding))
                    directions.insert(key);
            }
            const auto pair = std::ranges::find_if(directions, [&](const auto& key) {
                return directions.contains({key.capture, key.launch, false});
            });
            if (pair != directions.end()) {
                projectDirection = *pair;
                projectClockNames = opencdc::gui::clockReviewNames(analyzed->clocks.get());
            }
        }
        std::printf("Analyzed clock tree preview: %s\n", qPrintable(summary->text()));
    }
    if (!screenshot.isEmpty()) {
        view.resize(1150, 750);
        view.show();
        QApplication::processEvents();
        const QFileInfo preview(screenshot);
        const auto svgPath = preview.dir().filePath(preview.completeBaseName() + QStringLiteral(".svg"));
        const auto overviewPath = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-project-overview.svg"));
        if (!topology->grab().save(screenshot) || !topology->exportSvg(svgPath).isEmpty() ||
            !topology->exportSvg(overviewPath, SvgScope::FamilyOverview).isEmpty())
            return fail("could not save the clock tree preview, SVG, and project family overview");
        diagram->setCurrentIndex(overviewMode);
        QApplication::processEvents();
        const auto nativeOverview = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-native-overview.png"));
        if (!overviewTable->isVisible() || !topology->grab().save(nativeOverview))
            return fail("could not save the desktop family overview preview");
        overviewStatus->setCurrentIndex(1);
        QApplication::processEvents();
        const auto filteredOverview = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-filtered-overview"));
        if (!topology->grab().save(filteredOverview + QStringLiteral(".png")) ||
            !topology->exportSvg(filteredOverview + QStringLiteral(".svg"), SvgScope::FilteredFamilyOverview).isEmpty())
            return fail("could not save the filtered family overview preview");
        overviewStatus->setCurrentIndex(0);
        const auto familyCount = overviewTable->topLevelItemCount();
        const auto firstFamily = std::max(0, overviewTable->indexOfTopLevelItem(overviewTable->currentItem()));
        for (int offset = 0; offset < familyCount; ++offset) {
            auto* family = overviewTable->topLevelItem((firstFamily + offset) % familyCount);
            if (family->text(2).toULongLong() == 0)
                continue;
            emit overviewTable->itemActivated(family, 2);
            QApplication::processEvents();
            const auto timingView = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-timing-review"));
            if (!timingOverviewTable->isVisible() || !topology->grab().save(timingView + QStringLiteral(".png")) ||
                !topology->exportSvg(timingView + QStringLiteral(".svg"), SvgScope::FamilyTimingReview).isEmpty())
                return fail("could not save the family timing review preview");
            break;
        }
        diagram->setCurrentIndex(0);
        if (diagram->model()->index(1, 0).flags().testFlag(Qt::ItemIsEnabled)) {
            diagram->setCurrentIndex(1);
            QApplication::processEvents();
            const auto stem = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-flows"));
            if (button->isEnabled() &&
                (!topology->grab().save(stem + QStringLiteral(".png")) ||
                 !topology->exportSvg(stem + QStringLiteral(".svg")).isEmpty()))
                return fail("could not save the CDC flow preview and SVG");
            flowScope->setCurrentIndex(1);
            QApplication::processEvents();
            const auto projectStem = stem + QStringLiteral("-project");
            if (button->isEnabled() &&
                (!topology->grab().save(projectStem + QStringLiteral(".png")) ||
                 !topology->exportSvg(projectStem + QStringLiteral(".svg")).isEmpty()))
                return fail("could not save the project CDC flow preview and SVG");
            if (projectDirection) {
                topology->focusFlow({*projectDirection, ClockFlowStatus::All});
                const auto selectedIndex = [&]() -> std::optional<std::size_t> {
                    const auto items = canvas->scene()->items();
                    for (const auto* item : items) {
                        const auto* rect = qgraphicsitem_cast<const QGraphicsRectItem*>(item);
                        const auto id = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
                        if (rect && id.isValid() && rect->pen().widthF() > 1.5)
                            return static_cast<std::size_t>(id.toULongLong());
                    }
                    return std::nullopt;
                };
                const auto& launch = projectClockNames[projectDirection->launch.index()];
                const auto& capture = projectClockNames[projectDirection->capture.index()];
                const auto expected = QStringLiteral("%1 → %2").arg(capture, launch).toHtmlEscaped().toUtf8();
                const auto selected = selectedIndex();
                QFile reverseSvg(stem + QStringLiteral("-reverse.svg"));
                if (!selected || !chooseClockDiagramAction(*topology, *canvas, *selected, reverseAction) ||
                    !topology->exportSvg(reverseSvg.fileName(), SvgScope::FlowSelection).isEmpty() ||
                    !reverseSvg.open(QIODevice::ReadOnly) || !highlights(reverseSvg.readAll(), expected))
                    return fail("the analyzed project did not open and export its reverse direction");
                const auto reversed = selectedIndex();
                QFile comparison(stem + QStringLiteral("-comparison.svg"));
                if (!reversed || !chooseClockDiagramAction(*topology, *canvas, *reversed, compareAction) ||
                    !topology->exportSvg(comparison.fileName()).isEmpty() || !comparison.open(QIODevice::ReadOnly))
                    return fail("the analyzed project did not open and export its direction comparison");
                const auto drawing = comparison.readAll();
                const auto forwardTitle = QStringLiteral("%1 → %2").arg(launch, capture).toHtmlEscaped().toUtf8();
                if (drawing.count("<polygon") != 2 || !drawing.contains("<title>" + forwardTitle + '\n') ||
                    !highlights(drawing, expected))
                    return fail("the analyzed project comparison did not show both expected arrows");
                std::printf("Verified project direction comparison: %s ⇄ %s\n", qPrintable(launch), qPrintable(capture));
                restoreFlow->click();
                const auto projectReport = projectStem + QStringLiteral(".html");
                writeFlowReport = {};
                if (!topology->startFlowReport(projectReport).isEmpty() || !writeFlowReport || !writeFlowReport().isEmpty())
                    return fail("could not export the analyzed project's offline direction report");
            }
        }
        if (projectContext.valid()) {
            topology->focusClock(projectContext);
            const auto chainPath = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-source-chain.svg"));
            const auto contextPath = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-clock-context.svg"));
            if (!topology->exportSvg(chainPath).isEmpty() ||
                !topology->exportSvg(contextPath, SvgScope::ClockContext).isEmpty())
                return fail("could not save the project's selected clock tree and context SVGs");
            view.resize(620, 700);
            contextView->click();
            QApplication::processEvents();
            const auto contextShot = preview.dir().filePath(preview.completeBaseName() + QStringLiteral("-clock-context.png"));
            if (!highlightedClock(projectContext) || canvas->horizontalScrollBar()->maximum() != 0 ||
                !topology->grab().save(contextShot))
                return fail("the compact context view did not fit or produce a preview");
        }
    }
    std::puts("Verified readable clock tree layout, review navigation, SVG labels and legend, and result reset");
    std::puts("Verified clock search across families, duplicate names, SVG focus, and refresh");
    std::puts("Verified selected-clock SVG, direct neighbors, disputed timing, and compact geometry");
    std::puts("Verified direct-connections browsing, scoped findings and restoring the family viewport");
    std::puts("Verified CDC findings counts and path scopes by clock family");
    std::puts("Verified directed CDC flows, safe path exclusion, pagination, and SVG");
    std::puts("Verified project-wide CDC search, status-filtered paths, and filtered SVG");
    std::puts("Verified direction and selected path remapping after clock and path reorder, with ambiguous matches rejected");
    std::puts("Verified narrow-width flow fit, vertical scrolling, and Fit all persistence");
    std::puts("Verified all filtered directions export as two SVG pages without changing the viewport");
    std::puts("Verified current-page and single-direction SVGs preserve the selected arrow");
    std::puts("Verified a unique report link and highlight target for each indexed direction");
    std::puts("Verified visible review ranking and separate page and scope totals in the diagram and exports");
    std::puts("Verified launch and capture filters, reverse direction exclusion, refresh, and SVG");
    std::puts("Verified reverse jumps across pages and filters, with restoration of the prior direction");
    return 0;
}

int runClockPairReviewTest(MainWindow& window, const QString& project, const QString& screenshot) {
    if (!window.openProject(project))
        return fail("could not open the mixed clock-pair fixture");
    window.show();
    QEventLoop analysis;
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    window.runAnalysis();
    analysis.exec();
    const auto result = window.lastResult();
    if (!result || !result->cdc || result->cdc->paths.size() != 2)
        return fail("the fixture did not produce both CDC paths");
    const auto groups = opencdc::engine::summarizeClockPairs(*result);
    if (groups.size() != 2 || groups[0].relation != "asynchronous" || groups[1].relation != "unknown")
        return fail("the fixture did not yield separate clock-pair relations");
    auto* reportDock = window.findChild<QDockWidget*>(QStringLiteral("report"));
    auto* pathDock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    auto* report = reportDock ? reportDock->findChild<QTextBrowser*>(QStringLiteral("analysisReport")) : nullptr;
    auto* paths = window.pathView();
    auto* clear = paths->findChild<QPushButton*>(QStringLiteral("clearClockPairFilter"));
    auto* clearBlocker = paths->findChild<QPushButton*>(QStringLiteral("clearPathBlocker"));
    if (!report || !pathDock || !clear || !clearBlocker)
        return fail("the clock-pair report or scope controls are missing");
    QList<QUrl> links;
    for (auto block = report->document()->begin(); block.isValid(); block = block.next())
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const QUrl link(fragment.charFormat().anchorHref());
            if (link.scheme() != QStringLiteral("opencdc-clock-pair"))
                continue;
            if (link.path() != QString::number(links.size()) || fragment.text() != QStringLiteral("1"))
                return fail("the report link did not label the correct group count");
            links.append(link);
        }
    if (links.size() != 2)
        return fail("the report did not expose one path link per relation");

    paths->setTextFilter(QStringLiteral("absent clock pair review filter"));
    auto* clocks = window.clockView();
    auto* matrix = clocks->matrix();
    auto* clockTabs = clocks->findChild<QTabWidget*>();
    auto* clockDock = window.findChild<QDockWidget*>(QStringLiteral("clockDomains"));
    auto* showPaths = clocks->findChild<QPushButton*>(QStringLiteral("showRelationPaths"));
    auto* showFlow = clocks->findChild<QPushButton*>(QStringLiteral("showRelationFlow"));
    auto* swap = clocks->findChild<QToolButton*>(QStringLiteral("swapRelationClocks"));
    if (!clockTabs || !clockDock || !showPaths || !showFlow || !swap)
        return fail("the relation-to-path controls are missing");
    const auto& firstPath = result->cdc->paths.front();
    const opencdc::engine::ClockDomainPair direction{firstPath.srcClock.clock, firstPath.dstClock.clock};
    const auto matrixCell = matrix->model()->index(static_cast<int>(direction.launch.index()),
                                                   static_cast<int>(direction.capture.index()));
    if (!matrixCell.isValid() || !std::ranges::all_of(result->cdc->paths, [&](const auto& path) {
            return direction.matches(path);
        }))
        return fail("the mixed relation fixture did not share one directed matrix cell");
    clockDock->show();
    clockDock->raise();
    clockTabs->setCurrentWidget(matrix->parentWidget());
    matrix->setCurrentIndex(matrixCell);
    pathDock->close();
    if (!showFlow->isEnabled() || !showPaths->isEnabled() || showPaths->text() != QStringLiteral("Show 2 CDC paths"))
        return fail("the matrix cell did not count both path-specific relations");
    showPaths->click();
    if (pathDock->isHidden() || clear->isHidden() || paths->visibleRows() != 2 || !paths->currentPath() ||
        window.schematicView()->currentPath() != paths->currentPath())
        return fail("the matrix cell did not open both CDC paths and their schematic");
    swap->click();
    if (showFlow->isEnabled() || showPaths->isEnabled() ||
        showPaths->text() != QStringLiteral("No CDC paths") || paths->visibleRows() != 2)
        return fail("a clock cell with no paths could replace the previous path scope");
    const auto reviewedPath = *paths->currentPath();
    auto* details = paths->details();
    const auto launchLink = pathClockLink(*details, QStringLiteral("launch"));
    const auto captureLink = pathClockLink(*details, QStringLiteral("capture"));
    const auto relationLink = pathClockLink(*details, QStringLiteral("relation"));
    if (launchLink.isEmpty() || captureLink.isEmpty() || relationLink.isEmpty())
        return fail("the path details omitted clock evidence links");
    clockDock->close();
    emit details->anchorClicked(relationLink);
    if (clockDock->isHidden() || clockTabs->currentWidget() != matrix->parentWidget() ||
        matrix->currentIndex() != matrixCell || paths->currentPath() != reviewedPath || paths->visibleRows() != 2)
        return fail("the path relation link changed the review scope or opened the wrong matrix direction");

    auto* topology = clocks->findChild<opencdc::gui::ClockTopology*>();
    auto* canvas = clocks->findChild<opencdc::gui::SchematicCanvas*>(QStringLiteral("clockTopologyCanvas"));
    if (!topology || !canvas)
        return fail("the clock links could not find Clock Tree");
    const auto focused = [&](opencdc::clock::ClockId clock) {
        const auto* row = clocks->tree()->currentItem();
        if (clockTabs->currentWidget() != topology || !row || row->data(0, Qt::UserRole + 2).toUInt() != clock.index())
            return false;
        const auto items = canvas->scene()->items();
        return std::ranges::any_of(items, [&](const QGraphicsItem* item) {
            const auto* card = qgraphicsitem_cast<const QGraphicsPathItem*>(item);
            const auto data = item->data(opencdc::gui::SchematicCanvas::kNodeIdRole);
            return card && data.isValid() && data.toULongLong() == clock.index() && card->pen().widthF() > 3;
        });
    };
    emit details->anchorClicked(launchLink);
    if (!focused(direction.launch))
        return fail("the launch link did not reveal its clock family and register group");
    emit details->anchorClicked(captureLink);
    if (!focused(direction.capture))
        return fail("the capture link did not switch to its own clock family");
    paths->showPath(result->cdc->paths.back().id == reviewedPath ? firstPath.id : result->cdc->paths.back().id);
    emit details->anchorClicked(launchLink);
    if (!focused(direction.capture))
        return fail("a clock link from an old path changed the current review");
    paths->showPath(reviewedPath);
    const auto selectedBeforeRun = paths->currentPath();
    window.runAnalysis();
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    analysis.exec();
    if (!window.lastResult() || window.lastResult() == result || clear->isHidden() || paths->visibleRows() != 2 ||
        paths->currentPath() != selectedBeforeRun)
        return fail("rerunning discarded the matching directed clock scope");
    clear->click();
    if (!clear->isHidden() || paths->visibleRows() != 0 || paths->currentPath())
        return fail("closing the directed clock scope did not restore the manual path filters");

    for (qsizetype index = 0; index < links.size(); ++index) {
        pathDock->close();
        emit report->anchorClicked(links[index]);
        const auto selected = paths->currentPath();
        if (pathDock->isHidden() || clear->isHidden() || !clearBlocker->isHidden() || paths->visibleRows() != 1 ||
            !selected || !groups[static_cast<std::size_t>(index)].matches(result->cdc->paths.at(*selected)) ||
            window.schematicView()->currentPath() != selected)
            return fail("the report opened an unrelated clock-pair path or lost its schematic");
        emit report->anchorClicked(QUrl(QStringLiteral("opencdc-clock-pair:9999")));
        if (paths->currentPath() != selected || paths->visibleRows() != 1)
            return fail("an invalid clock-pair report link changed the current scope");
    }
    clear->click();
    if (!clear->isHidden() || paths->visibleRows() != 0 || paths->currentPath() || window.schematicView()->currentPath())
        return fail("clearing the clock pair did not restore the previous path filters");

    paths->setBlockerFilter([](const opencdc::cdc::CdcPath&) { return false; });
    emit report->anchorClicked(links.first());
    if (clear->isHidden() || !clearBlocker->isHidden() || paths->visibleRows() != 1)
        return fail("the selected clock pair did not supersede the previous blocker");
    paths->setBlockerFilter([](const opencdc::cdc::CdcPath&) { return false; });
    if (!clear->isHidden() || clearBlocker->isHidden() || paths->visibleRows() != 0)
        return fail("blocker navigation did not supersede the clock pair");
    emit report->anchorClicked(links.first());
    const auto other = std::ranges::find_if(result->cdc->paths, [&](const auto& path) {
        return groups[1].matches(path);
    });
    if (other == result->cdc->paths.end())
        return fail("the unknown clock group lost its matching path");
    const auto pairSelection = paths->currentPath();
    auto* restore = paths->findChild<QPushButton*>(QStringLiteral("restorePathFilters"));
    paths->showPath(other->id);
    if (!restore || restore->isHidden() || !clear->isHidden() || paths->currentPath() != other->id)
        return fail("direct path navigation could not review a path outside the clock pair");
    restore->click();
    if (!restore->isHidden() || clear->isHidden() || paths->visibleRows() != 1 || paths->currentPath() != pairSelection)
        return fail("returning did not restore the clock pair and its selected path");
    clear->click();
    clocks->showClock(direction.launch);
    auto* findingsReview = topology->findChild<QToolButton*>(QStringLiteral("clockTopologyCdcFindings"));
    auto* selectedClockReview = topology->findChild<QToolButton*>(QStringLiteral("reviewSelectedClockPaths"));
    auto* findingsSummary = topology->findChild<QLabel*>(QStringLiteral("clockTopologySummary"));
    auto* contextView = topology->findChild<QToolButton*>(QStringLiteral("clockTopologyContextView"));
    auto* scopeLabel = paths->findChild<QLabel*>(QStringLiteral("pathReviewScope"));
    if (!findingsReview || !findingsSummary || !contextView || !scopeLabel || !findingsReview->isEnabled() ||
        !QTextDocumentFragment::fromHtml(findingsSummary->text()).toPlainText().contains(
            QStringLiteral("CDC violations 1 · CDC review 1")))
        return fail("the clock tree did not surface the actual path verdicts");
    const auto findingsSummaryText = [&] {
        return QTextDocumentFragment::fromHtml(findingsSummary->text()).toPlainText();
    };
    const auto checkTreeBadges = [&](bool fullyVisible = false) {
        for (const auto* item : canvas->scene()->items()) {
            if (item->data(opencdc::gui::SchematicCanvas::kNodeIdRole).toUInt() != direction.launch.index() ||
                !item->data(opencdc::gui::SchematicCanvas::kNodeIdRole).isValid())
                continue;
            const QGraphicsSimpleTextItem* violations = nullptr;
            const QGraphicsSimpleTextItem* review = nullptr;
            for (const auto* child : item->childItems()) {
                if (const auto* text = qgraphicsitem_cast<const QGraphicsSimpleTextItem*>(child)) {
                    if (text->text() == QStringLiteral("Violations 1"))
                        violations = text;
                    if (text->text() == QStringLiteral("Review 1"))
                        review = text;
                }
            }
            return violations && review && violations->brush().color().name() == QStringLiteral("#a02537") &&
                review->brush().color().name() == QStringLiteral("#963f14") &&
                !violations->sceneBoundingRect().intersects(review->sceneBoundingRect()) &&
                item->sceneBoundingRect().contains(violations->sceneBoundingRect()) &&
                item->sceneBoundingRect().contains(review->sceneBoundingRect()) &&
                (!fullyVisible ||
                 canvas->viewport()->rect().contains(canvas->mapFromScene(item->sceneBoundingRect()).boundingRect()));
        }
        return false;
    };
    if (!checkTreeBadges())
        return fail("the clock card did not display distinct, readable violation and review badges");
    QTemporaryDir exportDir;
    const QFileInfo shot(screenshot);
    const auto treeStem = screenshot.isEmpty() ? exportDir.filePath(QStringLiteral("mixed"))
        : shot.dir().filePath(shot.completeBaseName());
    const auto checkTreeSvg = [&](const QString& suffix, opencdc::gui::ClockTopology::SvgScope scope) {
        QFile drawing(treeStem + suffix + QStringLiteral(".svg"));
        if (!topology->exportSvg(drawing.fileName(), scope).isEmpty() || !drawing.open(QIODevice::ReadOnly))
            return false;
        QXmlStreamReader xml(&drawing);
        bool violations = false;
        bool review = false;
        bool totalViolations = false;
        bool totalReview = false;
        while (!xml.atEnd()) {
            if (xml.readNext() != QXmlStreamReader::StartElement || xml.name() != QStringLiteral("text"))
                continue;
            const auto color = xml.attributes().value(QStringLiteral("fill")).toString();
            const auto cssClass = xml.attributes().value(QStringLiteral("class")).toString();
            const auto text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
            violations |= text == QStringLiteral("Violations 1") && color == QStringLiteral("#a02537");
            review |= text == QStringLiteral("Review 1") && color == QStringLiteral("#963f14");
            totalViolations |= cssClass == QStringLiteral("clock-tree-violation-count") &&
                text == QStringLiteral("1") && color == QStringLiteral("#a02537");
            totalReview |= cssClass == QStringLiteral("clock-tree-review-count") &&
                text == QStringLiteral("1") && color == QStringLiteral("#963f14");
        }
        return !xml.hasError() && violations && review && totalViolations && totalReview;
    };
    using TreeSvgScope = opencdc::gui::ClockTopology::SvgScope;
    if (!exportDir.isValid() || !checkTreeSvg(QStringLiteral("-tree"), TreeSvgScope::Diagram))
        return fail("the mixed clock family SVG lost the result colors from the cards or summary");
    contextView->click();
    if (!checkTreeBadges() || !checkTreeSvg(QStringLiteral("-tree-context"), TreeSvgScope::ClockContext))
        return fail("the direct-connections diagram lost the selected clock badges");
    QApplication::processEvents();
    const auto* headings = canvas->findChild<QWidget*>(QStringLiteral("schematicColumnHeadings"));
    const auto labels = headings ? headings->findChildren<QLabel*>() : QList<QLabel*>{};
    if (!headings || !headings->isVisible() || labels.size() != 1 ||
        labels.front()->text() != QStringLiteral("Selected clock") ||
        !headings->rect().contains(labels.front()->geometry()) ||
        headings->geometry().bottom() + 1 != canvas->viewport()->geometry().top())
        return fail("the direct-connections view clipped the selected clock heading");
    if (!checkTreeBadges(true))
        return fail("the compact direct-connections viewport clipped the selected clock or its CDC badges");
    if (!screenshot.isEmpty()) {
        QApplication::processEvents();
        if (!topology->grab().save(treeStem + QStringLiteral("-tree-context.png")))
            return fail("could not save the clock tree badges preview");
    }
    contextView->click();
    pathDock->close();
    findingsReview->click();
    if (pathDock->isHidden() || restore->isHidden() || scopeLabel->text() != QStringLiteral("CDC findings for clock family A") ||
        paths->visibleRows() != 2 || !paths->currentPath() || paths->currentPath() != window.schematicView()->currentPath())
        return fail("using the clock tree did not open its CDC findings and schematic");
    restore->click();
    if (!restore->isHidden() || paths->visibleRows() || paths->currentPath())
        return fail("leaving the clock family's findings did not restore the manual filter");
    if (!selectedClockReview || selectedClockReview->isHidden() || !selectedClockReview->isEnabled() ||
        selectedClockReview->text() != QStringLiteral("Review paths (2)") || !selectedClockReview->menu() ||
        selectedClockReview->popupMode() != QToolButton::MenuButtonPopup)
        return fail("the selected clock did not expose its mixed findings beside its name");
    selectedClockReview->click();
    if (pathDock->isHidden() || restore->isHidden() || scopeLabel->text() != QStringLiteral("CDC findings for clock A") ||
        paths->visibleRows() != 2 || !paths->currentPath() || paths->currentPath() != window.schematicView()->currentPath())
        return fail("the selected-clock action did not open its CDC paths and schematic");
    using FindingsStatus = opencdc::gui::ClockFlowStatus;
    const auto showingFinding = [&](const QString& expected, FindingsStatus verdict) {
        const auto selected = paths->currentPath();
        const auto displayed = window.lastResult();
        return !pathDock->isHidden() && !restore->isHidden() && paths->visibleRows() == 1 && selected &&
            displayed && displayed->cdc && scopeLabel->text() == expected &&
            window.schematicView()->currentPath() == selected &&
            opencdc::gui::clockFlowFindingStatus(displayed->cdc->paths.at(*selected)) == verdict;
    };
    const auto selectedVerdicts = selectedClockReview->menu()->actions();
    if (selectedVerdicts.size() != 2 || selectedVerdicts[0]->text() != QStringLiteral("Review CDC violations (1)") ||
        selectedVerdicts[1]->text() != QStringLiteral("Open CDC review paths (1)"))
        return fail("the selected-clock path menu did not offer the two observed verdicts");
    selectedVerdicts[0]->trigger();
    if (!showingFinding(QStringLiteral("CDC findings for clock A (Violations only)"), FindingsStatus::Violations))
        return fail("the selected-clock path menu did not open the violations for that clock");
    selectedVerdicts[1]->trigger();
    if (!showingFinding(QStringLiteral("CDC findings for clock A (Review only)"), FindingsStatus::Review))
        return fail("the selected-clock path menu did not open the review paths for that clock");
    if (!chooseClockDiagramAction(*topology, *canvas, direction.launch.index(),
                                  QStringLiteral("Review CDC violations (1)")) ||
        !showingFinding(QStringLiteral("CDC findings for clock A (Violations only)"), FindingsStatus::Violations))
        return fail("the mixed clock menu did not open only its violation paths");
    emit findingsSummary->linkActivated(QStringLiteral("clock-review"));
    if (!showingFinding(QStringLiteral("CDC findings for clock family A (Review only)"), FindingsStatus::Review))
        return fail("the family summary did not switch the path list to the review paths");
    contextView->click();
    emit findingsSummary->linkActivated(QStringLiteral("clock-review"));
    if (!showingFinding(QStringLiteral("CDC findings for clock A (Review only)"), FindingsStatus::Review))
        return fail("the context summary did not limit review to the selected clock");
    const auto beforeTreeReview = window.lastResult();
    const auto treeFingerprint = beforeTreeReview->cdc->paths.at(*paths->currentPath()).fingerprint;
    window.runAnalysis();
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    analysis.exec();
    const auto afterTreeReview = window.lastResult();
    if (!afterTreeReview || afterTreeReview == beforeTreeReview ||
        !showingFinding(QStringLiteral("CDC findings for clock A (Review only)"), FindingsStatus::Review) ||
        afterTreeReview->cdc->paths.at(*paths->currentPath()).fingerprint != treeFingerprint ||
        contextView->text() != QStringLiteral("Back to full family"))
        return fail("rerunning lost the selected clock's finding scope or path");
    contextView->click();
    restore->click();
    if (!restore->isHidden() || paths->visibleRows() || paths->currentPath())
        return fail("leaving the status-filtered clock review did not restore the manual filters");
    auto* diagram = topology->findChild<QComboBox*>(QStringLiteral("clockTopologyDiagram"));
    if (!diagram || !diagram->isEnabled())
        return fail("the analyzed project has no directed CDC flow view");

    auto* overviewTable = topology->findChild<QTreeWidget*>(QStringLiteral("clockFamilyOverviewTable"));
    auto* overviewReview = topology->findChild<QToolButton*>(QStringLiteral("reviewOverviewClockFamily"));
    auto* familyFilter = topology->findChild<QComboBox*>(QStringLiteral("clockTreeFilter"));
    const auto overviewMode = diagram->findText(QStringLiteral("Family Overview"));
    if (!overviewTable || !overviewReview || !familyFilter || overviewMode < 0)
        return fail("the clock topology did not expose review actions in its family overview");
    familyFilter->setCurrentIndex(3);
    diagram->setCurrentIndex(overviewMode);
    const auto familyRows = overviewTable->findItems(QStringLiteral("A"), Qt::MatchExactly);
    if (familyRows.size() != 1)
        return fail("the family overview did not show the mixed CDC fixture's source family");
    auto* overviewRow = familyRows.front();
    overviewTable->setCurrentItem(overviewRow);
    if (!overviewReview->isEnabled() || !overviewReview->menu() ||
        overviewReview->text() != QStringLiteral("Review paths (2)"))
        return fail("the family overview did not offer both verdicts for its selected family");
    pathDock->close();
    emit overviewTable->itemActivated(overviewRow, 3);
    if (!showingFinding(QStringLiteral("CDC findings for clock family A (Violations only)"), FindingsStatus::Violations) ||
        diagram->currentIndex() != overviewMode || familyFilter->currentIndex() != 3)
        return fail("activating the overview violation count did not open that family's violations in place");
    emit overviewTable->itemActivated(overviewRow, 4);
    if (!showingFinding(QStringLiteral("CDC findings for clock family A (Review only)"), FindingsStatus::Review) ||
        !overviewTable->isVisible())
        return fail("activating the overview review count did not open that family's review paths in place");
    const auto overviewActions = overviewReview->menu()->actions();
    if (overviewActions.size() != 2 || overviewActions[0]->text() != QStringLiteral("Review CDC violations (1)") ||
        overviewActions[1]->text() != QStringLiteral("Open CDC review paths (1)"))
        return fail("the overview review menu did not offer the two observed verdicts");
    overviewActions[0]->trigger();
    if (!showingFinding(QStringLiteral("CDC findings for clock family A (Violations only)"), FindingsStatus::Violations))
        return fail("the overview menu did not apply the violation filter");
    overviewReview->click();
    if (pathDock->isHidden() || paths->visibleRows() != 2 || !paths->currentPath() ||
        scopeLabel->text() != QStringLiteral("CDC findings for clock family A") || diagram->currentIndex() != overviewMode)
        return fail("the overview review action inherited a tree filter or closed the overview");
    if (!screenshot.isEmpty()) {
        QApplication::processEvents();
        if (!window.grab().save(treeStem + QStringLiteral("-review-overview.png")))
            return fail("could not save the overview CDC review preview");
    }
    restore->click();
    if (!restore->isHidden() || paths->visibleRows() || paths->currentPath())
        return fail("closing the overview path review did not restore the previous path filters");
    familyFilter->setCurrentIndex(0);

    diagram->setCurrentIndex(1);
    const QString violation = QStringLiteral("CDC violations 1");
    const QString review = QStringLiteral("CDC review 1");
    const QGraphicsSimpleTextItem* violationBadge = nullptr;
    const QGraphicsSimpleTextItem* reviewBadge = nullptr;
    for (const auto* item : canvas->scene()->items()) {
        if (const auto* text = qgraphicsitem_cast<const QGraphicsSimpleTextItem*>(item)) {
            if (text->text() == violation)
                violationBadge = text;
            if (text->text() == review)
                reviewBadge = text;
        }
    }
    if (!violationBadge || !reviewBadge || violationBadge->brush() == reviewBadge->brush() ||
        violationBadge->sceneBoundingRect().bottom() >= reviewBadge->sceneBoundingRect().top())
        return fail("the mixed CDC direction did not show two distinct, non-overlapping badges");
    const auto violationColor = violationBadge->brush().color();
    const auto reviewColor = reviewBadge->brush().color();
    QTextDocument flowSummary;
    flowSummary.setHtml(findingsSummary->text());
    const auto summaryBadge = [&](const QString& label, const QColor& ink, const QColor& fill) {
        const auto count = flowSummary.find(label);
        const auto format = count.charFormat();
        return !count.isNull() && format.foreground().color() == ink && format.background().color() == fill &&
               format.fontWeight() >= QFont::Bold && !format.isAnchor();
    };
    if (!summaryBadge(violation, violationColor, QColor(QStringLiteral("#fce8eb"))) ||
        !summaryBadge(review, reviewColor, QColor(QStringLiteral("#fff1df"))))
        return fail("the flow summary did not visually distinguish the two verdict counts");
    const QGraphicsLineItem* violationLine = nullptr;
    const QGraphicsLineItem* reviewLine = nullptr;
    int arrowHeads = 0;
    for (const auto* item : canvas->scene()->items()) {
        if (const auto* line = qgraphicsitem_cast<const QGraphicsLineItem*>(item)) {
            if (line->pen().color() == violationColor && line->pen().style() == Qt::SolidLine)
                violationLine = line;
            if (line->pen().color() == reviewColor && !line->pen().dashPattern().isEmpty())
                reviewLine = line;
        }
        if (qgraphicsitem_cast<const QGraphicsPolygonItem*>(item))
            ++arrowHeads;
    }
    if (!violationLine || !reviewLine || arrowHeads != 1 ||
        violationLine->parentItem() != reviewLine->parentItem() ||
        !qFuzzyCompare(violationLine->line().x1(), reviewLine->line().x1()) ||
        reviewLine->line().y1() - violationLine->line().y1() <= violationLine->pen().widthF() ||
        reviewLine->line().x2() >= violationLine->line().x2())
        return fail("the mixed CDC direction did not visibly show both verdicts on one arrow");
    const auto mixedStem = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-mixed"));
    const auto mixedPath = screenshot.isEmpty() ? exportDir.filePath(QStringLiteral("mixed.svg"))
                                                : mixedStem + QStringLiteral(".svg");
    QFile mixedSvg(mixedPath);
    if (!exportDir.isValid() || !topology->exportSvg(mixedPath).isEmpty() || !mixedSvg.open(QIODevice::ReadOnly))
        return fail("could not export the mixed CDC direction as SVG");
    QXmlStreamReader svg(&mixedSvg);
    bool svgViolation = false;
    bool svgReview = false;
    bool svgSolid = false;
    bool svgDashed = false;
    int svgHeads = 0;
    while (!svg.atEnd()) {
        if (svg.readNext() != QXmlStreamReader::StartElement)
            continue;
        if (svg.name() == QStringLiteral("line")) {
            const auto attributes = svg.attributes();
            const auto stroke = attributes.value(QStringLiteral("stroke"));
            const auto dashed = attributes.hasAttribute(QStringLiteral("stroke-dasharray"));
            svgSolid |= stroke == violationColor.name() && !dashed;
            svgDashed |= stroke == reviewColor.name() && dashed;
        } else if (svg.name() == QStringLiteral("polygon")) {
            ++svgHeads;
        } else if (svg.name() == QStringLiteral("text")) {
            const auto fill = svg.attributes().value(QStringLiteral("fill")).toString();
            const auto label = svg.readElementText();
            svgViolation |= label == violation && fill == violationColor.name();
            svgReview |= label == review && fill == reviewColor.name();
        }
    }
    if (svg.hasError() || !svgViolation || !svgReview || !svgSolid || !svgDashed || svgHeads != 1)
        return fail("the mixed SVG did not preserve both status badges and strokes on one arrow");
    if (!screenshot.isEmpty()) {
        QApplication::processEvents();
        if (!topology->grab().save(mixedStem + QStringLiteral(".png")))
            return fail("could not save the mixed flow badges preview");
    }
    pathDock->close();
    emit canvas->nodeDoubleClicked(0);
    if (pathDock->isHidden() || restore->isHidden() || scopeLabel->text() != QStringLiteral("CDC findings A → b") ||
        paths->visibleRows() != 2 || !paths->currentPath() || paths->currentPath() != window.schematicView()->currentPath())
        return fail("the directed CDC flow did not reveal both actual path verdicts and their schematic");
    restore->click();
    if (paths->visibleRows() || paths->currentPath())
        return fail("leaving a directed CDC flow did not restore the manual filter");
    auto* flowScope = topology->findChild<QComboBox*>(QStringLiteral("clockFlowScope"));
    auto* flowStatus = topology->findChild<QComboBox*>(QStringLiteral("clockFlowStatus"));
    auto* flowSearch = topology->findChild<QLineEdit*>(QStringLiteral("clockFlowSearch"));
    auto* byEndpoint = topology->findChild<QToolButton*>(QStringLiteral("clockFlowFilterByEndpoint"));
    auto* launchSearch = topology->findChild<QLineEdit*>(QStringLiteral("clockFlowLaunchSearch"));
    auto* captureSearch = topology->findChild<QLineEdit*>(QStringLiteral("clockFlowCaptureSearch"));
    auto* restoreFlow = topology->findChild<QToolButton*>(QStringLiteral("restoreClockFlowFilters"));
    if (!flowScope || !flowStatus || !flowSearch || !byEndpoint || !launchSearch || !captureSearch || !restoreFlow)
        return fail("the directed CDC filter controls are unavailable");
    flowScope->setCurrentIndex(1);
    flowSearch->setText(QStringLiteral("B"));
    clocks->showClockRelation(direction);
    if (!showFlow->isEnabled() || clockTabs->currentWidget() != matrix->parentWidget())
        return fail("the relation matrix did not expose the selected CDC direction");
    const auto selectedCell = matrix->currentIndex();
    showFlow->click();
    const auto mixedFindings = QStringLiteral("CDC violations 1 · CDC review 1");
    if (clockTabs->currentWidget() != topology || !hasHighlightedFlow(*canvas, 0) ||
        !restoreFlow->isHidden() || !findingsSummaryText().contains(mixedFindings) ||
        matrix->currentIndex() != selectedCell || paths->visibleRows() || paths->currentPath())
        return fail("the matrix did not highlight its direction without changing the path review or clock pair");
    flowStatus->setCurrentIndex(1);
    clocks->showClockRelation(direction);
    showFlow->click();
    if (restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) ||
        !findingsSummaryText().contains(mixedFindings) || flowStatus->currentIndex() != 1)
        return fail("a matrix direction lost findings hidden by the previous status filter");
    if (!screenshot.isEmpty()) {
        QApplication::processEvents();
        const auto matrixFlowShot = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-relation-flow.png"));
        if (!topology->grab().save(matrixFlowShot))
            return fail("could not save the matrix-to-flow navigation preview");
    }
    matrix->setCurrentIndex(matrix->model()->index(selectedCell.column(), selectedCell.row()));
    canvas->zoomBy(1.08);
    QApplication::processEvents();
    const auto flowView = canvas->savedView();
    if (!chooseClockDiagramAction(*topology, *canvas, 0, QStringLiteral("Review clock relation")) ||
        clockTabs->currentWidget() != matrix->parentWidget() || matrix->currentIndex() != selectedCell ||
        paths->visibleRows() || paths->currentPath())
        return fail("a flow arrow did not open the same directed timing relation");
    if (!screenshot.isEmpty()) {
        QApplication::processEvents();
        const auto relationShot = shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-flow-relation.png"));
        if (!matrix->parentWidget()->grab().save(relationShot))
            return fail("could not save the flow-to-relation evidence preview");
    }
    clockTabs->setCurrentWidget(topology);
    QApplication::processEvents();
    const auto returnedView = canvas->savedView();
    if (!flowView || !returnedView || restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) ||
        qAbs(returnedView->scale - flowView->scale) > 0.001 ||
        QLineF(returnedView->center, flowView->center).length() > 3)
        return fail("checking a direction's timing relation moved its flow view");
    restoreFlow->click();
    if (!restoreFlow->isHidden() || !findingsSummaryText().contains(QStringLiteral("CDC violations 1")) ||
        findingsSummaryText().contains(QStringLiteral("CDC review")) || flowSearch->text() != QStringLiteral("B"))
        return fail("returning from a matrix direction did not restore the existing flow filters");
    paths->showPath(other->id);
    const auto flowLink = pathClockLink(*details, QStringLiteral("flow"));
    if (flowLink.isEmpty())
        return fail("the review path has no direction link");
    flowSearch->setText(QStringLiteral("absent clock direction"));
    flowStatus->setCurrentIndex(1);
    diagram->setCurrentIndex(0);
    clockDock->close();
    emit details->anchorClicked(flowLink);
    if (clockDock->isHidden() || clockTabs->currentWidget() != topology || diagram->currentIndex() != 1 ||
        restoreFlow->isHidden() || flowSearch->isVisible() || flowStatus->currentIndex() != 1 ||
        paths->currentPath() != other->id || !hasHighlightedFlow(*canvas, 0) ||
        !findingsSummaryText().contains(QStringLiteral("CDC review 1")) ||
        !findingsSummaryText().contains(QStringLiteral("Selected clock direction")))
        return fail("a review path did not open and highlight its direction outside the filters");
    restoreFlow->click();
    if (!restoreFlow->isHidden() || !flowSearch->isVisible() ||
        flowSearch->text() != QStringLiteral("absent clock direction") ||
        !findingsSummaryText().contains(QStringLiteral("No CDC flows match these filters")))
        return fail("returning from the selected path did not restore the original flow filters");
    flowScope->setCurrentIndex(1);
    flowSearch->setText(QStringLiteral("B"));
    flowStatus->setCurrentIndex(0);
    emit details->anchorClicked(flowLink);
    if (restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) || paths->currentPath() != other->id ||
        flowStatus->currentIndex() != 0 || !findingsSummaryText().contains(QStringLiteral("CDC review 1")) ||
        findingsSummaryText().contains(QStringLiteral("CDC violations")))
        return fail("opening a review path in a mixed direction also showed violations");
    const auto reviewDirectionPath = screenshot.isEmpty() ? exportDir.filePath(QStringLiteral("review-direction.svg"))
        : shot.dir().filePath(shot.completeBaseName() + QStringLiteral("-review-direction.svg"));
    QFile reviewDirection(reviewDirectionPath);
    if (!topology->exportSvg(reviewDirection.fileName()).isEmpty() || !reviewDirection.open(QIODevice::ReadOnly))
        return fail("could not export the review direction from the mixed flow");
    const auto reviewDirectionSvg = reviewDirection.readAll();
    if (!reviewDirectionSvg.contains("Selected CDC direction") || !reviewDirectionSvg.contains("Review only") ||
        !reviewDirectionSvg.contains("CDC review 1") || reviewDirectionSvg.contains("CDC violations") ||
        reviewDirectionSvg.contains("Project CDC flows"))
        return fail("the SVG did not preserve the review-only direction and title");
    emit canvas->nodeDoubleClicked(0);
    if (paths->visibleRows() != 1 || paths->currentPath() != other->id ||
        scopeLabel->text() != QStringLiteral("CDC findings A → b (Review only)"))
        return fail("opening the isolated arrow did not preserve the review path scope");
    restoreFlow->click();
    if (!restoreFlow->isHidden() || !findingsSummaryText().contains(mixedFindings) ||
        flowSearch->text() != QStringLiteral("B"))
        return fail("returning from an isolated verdict did not restore the mixed direction");
    flowStatus->setCurrentIndex(2);
    emit details->anchorClicked(pathClockLink(*details, QStringLiteral("flow")));
    if (!restoreFlow->isHidden() || !hasHighlightedFlow(*canvas, 0) || paths->currentPath() != other->id)
        return fail("a matching path did not highlight its arrow in the existing flow view");
    restore->click();
    for (const auto& [filter, expected, label] :
         {std::tuple{1, opencdc::cdc::AnalysisStatus::Violation, QStringLiteral("Violations only")},
          std::tuple{2, opencdc::cdc::AnalysisStatus::NeedsReview, QStringLiteral("Review only")}}) {
        flowStatus->setCurrentIndex(filter);
        emit canvas->nodeDoubleClicked(0);
        const auto selected = paths->currentPath();
        const auto shown = window.lastResult();
        if (paths->visibleRows() != 1 || !selected || shown->cdc->paths.at(*selected).status != expected ||
            !scopeLabel->text().endsWith(label + QLatin1Char(')')))
            return fail("project flow search did not carry its status filter to CDC Paths");
    }
    const auto beforeFlow = window.lastResult();
    const auto fingerprint = beforeFlow->cdc->paths.at(*paths->currentPath()).fingerprint;
    const auto reverseCell = matrix->model()->index(static_cast<int>(direction.capture.index()),
                                                    static_cast<int>(direction.launch.index()));
    matrix->setCurrentIndex(reverseCell);
    clockDock->raise();
    pathDock->raise();
    window.resize(1200, 800);
    window.resizeDocks({clockDock}, {470}, Qt::Horizontal);
    QApplication::processEvents();
    const auto flowFits = [&] {
        const auto bounds = canvas->mapFromScene(canvas->scene()->itemsBoundingRect()).boundingRect();
        return canvas->viewport()->width() < 615 && canvas->viewport()->rect().contains(bounds) &&
               canvas->horizontalScrollBar()->maximum() == 0;
    };
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run || !run->isEnabled() || clocks->visibleRegion().isEmpty() || paths->visibleRegion().isEmpty() || !flowFits())
        return fail("the narrow clock pane did not display both endpoints before rerunning");
    const auto beforeRunFlowLink = pathClockLink(*details, QStringLiteral("flow"));
    run->trigger();
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    analysis.exec();
    const auto current = window.lastResult();
    if (!current || current == beforeFlow || diagram->currentIndex() != 1 || flowScope->currentIndex() != 1 ||
        flowStatus->currentIndex() != 2 || flowSearch->text() != QStringLiteral("B") ||
        matrix->currentIndex().row() != reverseCell.row() || matrix->currentIndex().column() != reverseCell.column() ||
        showFlow->isEnabled() ||
        restore->isHidden() || paths->visibleRows() != 1 || !paths->currentPath() ||
        current->cdc->paths.at(*paths->currentPath()).fingerprint != fingerprint ||
        scopeLabel->text() != QStringLiteral("CDC findings A → b (Review only)") ||
        window.schematicView()->currentPath() != paths->currentPath() ||
        clocks->visibleRegion().isEmpty() || paths->visibleRegion().isEmpty() || !flowFits())
        return fail("rerunning lost the CDC flow filters, path selection, relation direction, or schematic");
    diagram->setCurrentIndex(0);
    emit details->anchorClicked(beforeRunFlowLink);
    if (beforeRunFlowLink.isEmpty() || diagram->currentIndex() != 0)
        return fail("an outdated details link opened a direction after rerunning");
    emit details->anchorClicked(pathClockLink(*details, QStringLiteral("flow")));
    if (diagram->currentIndex() != 1 || !hasHighlightedFlow(*canvas, 0) || !flowFits())
        return fail("the refreshed path link did not highlight a fully visible direction");
    if (!screenshot.isEmpty()) {
        if (!window.grab().save(screenshot))
            return fail("could not save the refreshed clock evidence screenshot");
    }
    canvas->zoomBy(1.9);
    canvas->centerOn({530, 70});
    QApplication::processEvents();
    const auto manualScale = canvas->transform().m11();
    const auto manualCenter = canvas->mapToScene(canvas->viewport()->rect().center());
    if (canvas->horizontalScrollBar()->maximum() == 0)
        return fail("the zoomed flow did not expose a horizontal scrollbar");
    run->trigger();
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    analysis.exec();
    if (window.lastResult() == current || qAbs(canvas->transform().m11() - manualScale) > 0.001 ||
        QLineF(manualCenter, canvas->mapToScene(canvas->viewport()->rect().center())).length() > 3 ||
        paths->visibleRows() != 1 || !paths->currentPath())
        return fail("rerunning lost a manually zoomed and panned CDC direction");
    byEndpoint->click();
    launchSearch->setText(QStringLiteral("A"));
    captureSearch->setText(QStringLiteral("B"));
    QApplication::processEvents();
    if (!flowFits())
        return fail("endpoint filtering clipped the clock diagram in a narrow dock");
    const auto reportPath = exportDir.filePath(QStringLiteral("review.html"));
    if (!exportDir.isValid() || !topology->startFlowReport(reportPath).isEmpty() || run->isEnabled() ||
        topology->startFlowReport(exportDir.filePath(QStringLiteral("overlap.html"))).isEmpty())
        return fail("the full flow report did not use the guarded background export");
    QEventLoop exporting;
    QObject::connect(run, &QAction::changed, &exporting, [&] {
        if (run->isEnabled())
            exporting.quit();
    });
    const auto readFlowReport = [&](const QString& path) -> QByteArray {
        if (!run->isEnabled()) {
            QTimer timeout;
            timeout.setSingleShot(true);
            QObject::connect(&timeout, &QTimer::timeout, &exporting, &QEventLoop::quit);
            timeout.start(15000);
            exporting.exec();
        }
        QFile exported(path);
        return run->isEnabled() && exported.open(QIODevice::ReadOnly) ? exported.readAll() : QByteArray{};
    };
    const auto reportHtml = readFlowReport(reportPath);
    if (reportHtml.count("<section id=\"page-") != 1 || reportHtml.count("<polygon") != 1 ||
        !reportHtml.contains("Review only · Launch clock search A · Capture clock search B") ||
        !reportHtml.contains("A → b") || reportHtml.count("stroke-dasharray=") != 1 ||
        reportHtml.contains("stroke=\"" + violationColor.name().toLatin1() + '"') ||
        paths->visibleRows() != 1 || !paths->currentPath())
        return fail("the installed flow report lost a review filter or changed the selected path");
    flowStatus->setCurrentIndex(0);
    const auto mixedReport = screenshot.isEmpty() ? exportDir.filePath(QStringLiteral("mixed.html"))
                                                  : mixedStem + QStringLiteral(".html");
    if (!topology->startFlowReport(mixedReport).isEmpty())
        return fail("could not start the mixed flow report");
    const auto mixedHtml = readFlowReport(mixedReport);
    if (mixedHtml.count("<polygon") != 1 || mixedHtml.count("stroke-dasharray=") != 1 ||
        !mixedHtml.contains("stroke=\"" + violationColor.name().toLatin1() + '"') ||
        !mixedHtml.contains("stroke=\"" + reviewColor.name().toLatin1() + '"'))
        return fail("the mixed flow report did not preserve both strokes on one arrow");
    restore->click();
    if (paths->visibleRows() || paths->currentPath())
        return fail("closing the filtered project directions did not restore the manual filter");
    emit report->anchorClicked(links.first());
    if (!window.openProject(project) || !clear->isHidden() || !flowSearch->text().isEmpty() || flowStatus->currentIndex() != 0 ||
        byEndpoint->isChecked() || !launchSearch->text().isEmpty() || !captureSearch->text().isEmpty() || showFlow->isEnabled())
        return fail("opening a project did not clear the clock-pair report scope");
    pathDock->close();
    emit report->anchorClicked(links.first());
    if (!pathDock->isHidden() || paths->currentPath())
        return fail("a cleared report reopened a stale clock-pair result");
    std::puts("Verified relation-specific clock-pair report navigation and restoring prior path filters");
    std::puts("Verified matrix-to-CDC navigation across different path relations and result refresh");
    std::puts("Verified matrix-to-flow navigation for the exact clock direction and all findings");
    std::puts("Verified flow-to-relation navigation retains the direction, viewport and path review");
    std::puts("Verified CDC-to-clock direction and launch/capture tree navigation");
    std::puts("Verified clock tree findings open CDC Paths and restore the prior filter");
    std::puts("Verified directed CDC flow opens the corresponding paths and restores their filters");
    std::puts("Verified separate violation and review badges and strokes in the mixed diagram, SVG, and HTML");
    std::puts("Verified Path Details locates and highlights the arrow, then restores prior flow filters");
    std::puts("Verified a real rerun preserves the flow filters, directed path and matrix selections, and schematic");
    std::puts("Verified both endpoints in a narrow dock and manual zoom and pan after rerun");
    std::puts("Verified the filtered flow report uses background export and keeps its review scope");
    return 0;
}

template <class Predicate>
bool waitForDesktopCondition(const Predicate& predicate) {
    if (predicate())
        return true;
    QEventLoop loop;
    QTimer check;
    QObject::connect(&check, &QTimer::timeout, &loop, [&] {
        if (predicate())
            loop.quit();
    });
    check.start(5);
    QTimer::singleShot(15000, &loop, &QEventLoop::quit);
    loop.exec();
    return predicate();
}

int runClockPairPagesTest(MainWindow& window, const QString& requested, int cuts = 0) {
    bool ok = false;
    const int clocks = requested.toInt(&ok);
    if (!ok || clocks < 12 || clocks > 80)
        return fail("specify 12 to 80 clocks for the report pagination fixture");
    const int crossings = clocks * (clocks - 1);
    QByteArrayList names;
    QByteArray constraints;
    QByteArray groups = "set_clock_groups -asynchronous";
    for (int i = 0; i < clocks; ++i) {
        names << "clk_" + QByteArray::number(i);
        constraints += "create_clock -name " + names.back() + " -period 10 [get_ports " + names.back() + "]\n";
        groups += " -group {" + names.back() + "}";
    }
    constraints += groups + "\n";
    if (cuts > 0)
        constraints += "set_output_delay -clock " + names.front() + " 0 [get_ports {loop_out[*]}]\n";
    const auto loopOut = cuts > 0 ? ", output wire [" + QByteArray::number(cuts - 1) + ":0] loop_out" : QByteArray{};
    QByteArray rtl = "module lane(input wire clk, input wire d, output reg q);\n"
                     "always @(posedge clk) q <= d;\nendmodule\n"
                     "module top(input wire d, input wire " + names.join(", ") +
                     ", output wire [" + QByteArray::number(crossings - 1) + ":0] q" + loopOut + ");\n"
                     "wire [" + QByteArray::number(clocks - 1) + ":0] launch;\n";
    int index = 0;
    for (int i = 0; i < clocks; ++i) {
        const auto launch = "launch[" + QByteArray::number(i) + "]";
        rtl += "lane tx_" + QByteArray::number(i) + "(" + names[i] + ", d, " + launch + ");\n";
        for (int j = 0; j < clocks; ++j) {
            if (i == j)
                continue;
            const auto id = QByteArray::number(index++);
            rtl += "lane rx_" + id + "(" + names[j] + ", " + launch + ", q[" + id + "]);\n";
        }
    }
    if (cuts > 0) {
        rtl += "wire [" + QByteArray::number(cuts - 1) + ":0] loop_feedback;\n";
        for (int i = 0; i < cuts; ++i) {
            const auto bit = "[" + QByteArray::number(i) + "]";
            rtl += "assign loop_out" + bit + " = loop_feedback" + bit + " ^ d;\n";
            rtl += "assign loop_feedback" + bit + " = loop_out" + bit + " & d;\n";
        }
    }
    rtl += "endmodule\n";
    const QTemporaryDir dir;
    const auto write = [&](const QString& name, const QByteArray& content) {
        QFile file(dir.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
    };
    const auto project = dir.filePath(QStringLiteral("pairs.ocdc.json"));
    if (!dir.isValid() || !write("design.v", rtl) || !write("clocks.sdc", constraints) ||
        !write("pairs.ocdc.json", R"({"format":"opencdc-project","version":1,"top":"top",
                                      "sources":["design.v"],"constraints":["clocks.sdc"]})") ||
        !window.openProject(project))
        return fail("could not prepare the clock pair pagination fixture");

    QEventLoop analysis;
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
    QTimer::singleShot(60000, &analysis, &QEventLoop::quit);
    QElapsedTimer timer;
    timer.start();
    window.runAnalysis();
    analysis.exec();
    std::printf("Clock pair report ready for %d pairs: %lld ms\n", crossings, static_cast<long long>(timer.elapsed()));
    const auto result = window.lastResult();
    if (!result || !result->cdc || result->cdc->paths.size() != static_cast<std::size_t>(crossings))
        return fail("the pagination fixture did not produce the expected crossings");
    const auto pairs = opencdc::engine::summarizeClockPairs(*result);
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    if (!report || pairs.size() != static_cast<std::size_t>(crossings))
        return fail("the report or its clock pair summary was missing");

    const auto links = [report](const QString& scheme) {
        QStringList urls;
        for (auto block = report->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QUrl link(it.fragment().charFormat().anchorHref());
                if (link.scheme() == scheme)
                    urls << link.path();
            }
        return urls;
    };
    constexpr int pageSize = 100;
    const auto checkPage = [&](int first, int count) {
        const auto rows = links(QStringLiteral("opencdc-clock-pair"));
        if (rows.size() != count)
            return false;
        for (int i = 0; i < count; ++i)
            if (rows.at(i) != QString::number(first + i))
                return false;
        return true;
    };
    const auto page = [report](int number) {
        emit report->anchorClicked(QUrl(QStringLiteral("opencdc-clock-pair-page:%1").arg(number)));
    };
    const auto pageScheme = QStringLiteral("opencdc-clock-pair-page");
    const auto last = (crossings - 1) / pageSize;
    if (!checkPage(0, pageSize) || links(pageScheme).contains(QStringLiteral("0")) ||
        !links(pageScheme).contains(QStringLiteral("1")) || !links(pageScheme).contains(QString::number(last)))
        return fail("the clock pair report did not bound the first page and expose navigation");
    page(1);
    const auto secondEnd = std::min(crossings, 2 * pageSize);
    const auto secondRange = QStringLiteral("Showing clock pairs %1–%2 of %3")
                                 .arg(pageSize + 1).arg(secondEnd).arg(crossings);
    if (!checkPage(pageSize, secondEnd - pageSize) || !report->toPlainText().contains(secondRange))
        return fail("the next report page did not show the correct row range");
    page(last);
    const int offset = last * pageSize;
    if (!checkPage(offset, crossings - offset) || !links(pageScheme).contains(QStringLiteral("0")) ||
        links(pageScheme).contains(QString::number(last)) ||
        !report->toPlainText().contains(QStringLiteral("Strict CDC")) ||
        !report->toPlainText().contains(QStringLiteral("The full report with path details")))
        return fail("the final page lost its global crossing links or other report sections");
    page(last + 1);
    if (!checkPage(offset, crossings - offset))
        return fail("an out-of-range report page changed the displayed summary");
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-clock-pair:%1").arg(crossings - 1)));
    const auto selected = window.pathView()->currentPath();
    if (!selected || window.pathView()->visibleRows() != 1 || !pairs.back().matches(result->cdc->paths.at(*selected)))
        return fail("opening a clock pair on the final page selected the wrong crossing");
    if (cuts > 0) {
        const auto& evidence = result->cdc->combinationalLoopCuts;
        const auto cutPage = [report](int number) {
            emit report->anchorClicked(QUrl(QStringLiteral("opencdc-loop-cut-page:%1").arg(number)));
        };
        const auto dependency = QStringLiteral("opencdc-loop-dependency");
        const auto dependent = QStringLiteral("opencdc-loop-dependent");
        const auto cutPageScheme = QStringLiteral("opencdc-loop-cut-page");
        const auto expectCuts = [&](int first, int count) {
            const auto deps = links(dependency);
            const auto consumers = links(dependent);
            if (deps.size() != count || deps != consumers)
                return false;
            for (int i = 0; i < count; ++i)
                if (deps.at(i) != QString::number(first + i))
                    return false;
            return true;
        };
        if (evidence.size() != static_cast<std::size_t>(cuts))
            return fail("the analysis did not produce the expected combinational loop cuts");
        if (!expectCuts(0, pageSize) || !links(cutPageScheme).contains(QStringLiteral("1")) ||
            !links(cutPageScheme).contains(QStringLiteral("5")) ||
            !report->toPlainText().contains(QStringLiteral("Showing loop cuts 1–100 of %1").arg(cuts)))
            return fail("the loop-cut report did not bound its first page and expose later cuts");
        cutPage(1);
        if (!expectCuts(pageSize, pageSize))
            return fail("the second loop-cut page lost endpoint indexes");
        cutPage(5);
        if (!expectCuts(500, cuts - 500) || !checkPage(offset, crossings - offset))
            return fail("the last loop-cut page did not expose all final cuts or preserve the clock-pair page");
        cutPage(6);
        cutPage(-1);
        if (!expectCuts(500, cuts - 500))
            return fail("an invalid loop-cut page changed the current report");
        for (const auto& [kind, endpoint] : {std::pair{dependency, &evidence.back().dependency},
                                             std::pair{dependent, &evidence.back().dependent}}) {
            const auto& site = opencdc::cdc::loopEndpointLocation(*result->view, *endpoint);
            emit report->anchorClicked(QUrl(kind + u':' + QString::number(cuts - 1)));
            if (window.sourceViewer()->currentFile() != QString::fromStdString(site.file) ||
                window.sourceViewer()->highlightedLine() != static_cast<int>(site.line))
                return fail("a late loop-cut link did not select its own source endpoint");
        }
        page(0);
        if (!expectCuts(500, cuts - 500))
            return fail("changing the clock-pair page reset the loop-cut page");
        cutPage(0);
        if (!expectCuts(0, pageSize))
            return fail("returning to the first loop-cut page changed the row order");

        auto* jsonAction = window.findChild<QAction*>(QStringLiteral("exportJsonReport"));
        QFile exported(dir.filePath(QStringLiteral("loop-evidence.json")));
        if (!jsonAction || !jsonAction->isEnabled() ||
            !window.startReportExport(opencdc::gui::AnalysisReportFormat::Json, exported.fileName()).isEmpty() ||
            !waitForDesktopCondition([&] { return jsonAction->isEnabled(); }) || !exported.open(QIODevice::ReadOnly))
            return fail("could not export JSON evidence for the bounded loop report");
        const auto json = QJsonDocument::fromJson(exported.readAll()).object();
        const auto rows = json.value(QStringLiteral("cdc")).toObject().value(QStringLiteral("combinationalLoopCuts")).toArray();
        const auto blockers = json.value(QStringLiteral("acceptance")).toObject().value(QStringLiteral("blockers")).toArray();
        const auto lastCutLocation = rows.isEmpty() ? QJsonObject{}
            : rows.last().toObject().value(QStringLiteral("dependent")).toObject().value(QStringLiteral("location")).toObject();
        const auto& expectedLocation = opencdc::cdc::loopEndpointLocation(*result->view, evidence.back().dependent);
        if (rows.size() != cuts || lastCutLocation.value(QStringLiteral("line")).toInt() != static_cast<int>(expectedLocation.line) ||
            !std::ranges::any_of(blockers, [&](const QJsonValue& row) {
                const auto blocker = row.toObject();
                return blocker.value(QStringLiteral("code")).toString() == QStringLiteral("combinational-loops") &&
                       blocker.value(QStringLiteral("count")).toInt() == cuts;
            }))
            return fail("JSON omitted a late loop cut or its Strict CDC blocker");
        std::puts("Verified desktop JSON includes every loop cut and its acceptance blocker");
    }
    page(0);
    if (!checkPage(0, pageSize) || window.pathView()->currentPath() != selected)
        return fail("returning to the first report page changed the selected crossing");

    if (clocks <= 20) {
        QFile exported(dir.filePath(QStringLiteral("report.html")));
        if (!window.exportHtmlReport(exported.fileName()).isEmpty() || !exported.open(QIODevice::ReadOnly))
            return fail("could not export the full clock pair report");
        const auto html = exported.readAll();
        const auto heading = html.indexOf("id=\"pairs\"");
        const auto end = html.indexOf("</table>", heading);
        if (heading < 0 || end < 0 || html.mid(heading, end - heading).count("<tr><td>") != crossings)
            return fail("the exported report did not contain every clock pair");
    }
    if (!window.openProject(project))
        return fail("could not replace the report's project");
    page(last);
    if (cuts > 0)
        emit report->anchorClicked(QUrl(QStringLiteral("opencdc-loop-cut-page:5")));
    if (!report->toPlainText().isEmpty() || window.pathView()->currentPath())
        return fail("a stale page link restored a cleared clock pair report");
    if (cuts > 0)
        std::puts("Verified all loop-cut pages, both final endpoints and independent clock-pair navigation");
    else
        std::puts("Verified bounded clock pair pages, stable crossing links and complete export");
    return 0;
}

int runExceptionCoverageTest(MainWindow& window, const QString& fixtureDirectory) {
    struct Case {
        const char* project;
        bool combined;
        bool pending;
    };
    const std::array cases{Case{"combined_exception_split", true, false},
                           Case{"combined_exception_missing_hold", false, false},
                           Case{"combined_exception_reset", true, false},
                           Case{"compound_waiver_shared", false, false},
                           Case{"endpoint_evidence_split_mixed", false, true}};
    auto* paths = window.pathView();
    auto* hits = window.violationView();
    window.show();
    for (const auto& entry : cases) {
        const auto manifest = QDir(fixtureDirectory).filePath(QString::fromLatin1(entry.project) + ".ocdc.json");
        if (!window.openProject(manifest))
            return fail("could not open the timing exception coverage fixture");
        QEventLoop analysis;
        QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
        QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
        window.runAnalysis();
        analysis.exec();
        const auto result = window.lastResult();
        if (!result || !result->cdc || result->cdc->paths.empty())
            return fail("the timing exception fixture did not produce CDC paths");
        if (entry.combined && (result->cdc->paths.size() != 1 ||
                               !result->cdc->paths.front().timingException.empty() ||
                               std::ranges::none_of(result->cdc->paths.front().notes, [](std::string_view note) {
                                   return note.starts_with("different timing exceptions");
                               })))
            return fail("the joint coverage fixture did not exercise separate timing exceptions");

        std::size_t pendingCount = 0;
        for (const auto& path : result->cdc->paths)
            pendingCount += path.unresolvedEndpointException.has_value() ? 1u : 0u;
        if ((pendingCount != 0) != entry.pending)
            return fail("the fixture did not exercise the expected unresolved endpoint coverage");
        for (const auto& mode : {QStringLiteral("covered"), QStringLiteral("uncovered"), QStringLiteral("pending")}) {
            const int pathChoice = paths->exceptionFilter()->findData(mode);
            const int ruleChoice = hits->exceptionFilter()->findData(mode);
            if (pathChoice < 0 || ruleChoice < 0)
                return fail("a timing exception review filter is missing");
            paths->exceptionFilter()->setCurrentIndex(pathChoice);
            hits->exceptionFilter()->setCurrentIndex(ruleChoice);
            std::set<std::size_t> expectedPaths;
            std::size_t expectedHits = 0;
            for (const auto& path : result->cdc->paths) {
                const bool covered = entry.combined || !path.timingException.empty();
                const bool matches = mode == QStringLiteral("pending") ? path.unresolvedEndpointException.has_value()
                    : covered == (mode == QStringLiteral("covered"));
                if (matches) {
                    expectedPaths.insert(path.id);
                    expectedHits += path.hits.size();
                }
            }
            if (paths->visibleRows() != static_cast<int>(expectedPaths.size()) ||
                hits->visibleRows() != static_cast<int>(expectedHits)) {
                std::fprintf(stderr, "%s, %s: %d paths and %d hits, expected %zu and %zu\n", entry.project,
                             qPrintable(mode), paths->visibleRows(), hits->visibleRows(), expectedPaths.size(), expectedHits);
                return fail("timing exception filters disagreed with confirmed or pending coverage");
            }
            for (int row = 0; row < paths->visibleRows(); ++row)
                if (!expectedPaths.contains(paths->table()->model()->index(row, 0).data().toULongLong()))
                    return fail("the path filter displayed an unrelated path");
            for (int row = 0; row < hits->visibleRows(); ++row) {
                hits->table()->setCurrentIndex(hits->table()->model()->index(row, 0));
                const auto selected = hits->currentHit();
                if (!selected || !expectedPaths.contains(selected->first))
                    return fail("the rule filter displayed a hit on an unrelated path");
            }
            if (entry.combined && mode == QStringLiteral("covered") &&
                (paths->table()->model()->index(0, 12).data().toString() != QStringLiteral("Combined coverage") ||
                 hits->table()->model()->index(0, 9).data().toString() != QStringLiteral("Combined coverage") ||
                 !paths->details()->toPlainText().contains(QStringLiteral("Combined coverage")) ||
                 hits->waiveExceptionButton()->isEnabled()))
                return fail("joint coverage was not shown or incorrectly enabled a shared exception waiver");
        }
        paths->exceptionFilter()->setCurrentIndex(0);
        hits->exceptionFilter()->setCurrentIndex(0);
    }
    std::puts("Verified joint timing coverage, pending endpoint filters and exact waiver eligibility");
    return 0;
}

#if defined(__APPLE__)
opencdc::gui::AnalysisController::ResultPtr runDesktopAnalysis(MainWindow& window, QAction& run, bool cancel = false,
                                                              int timeoutMs = 15000);
#endif

bool checkViolationSchematicSelection(MainWindow& window) {
    auto* view = window.violationView();
    auto* table = view->table();
    if (view->visibleRows() < 3 || view->visibleRegion().isEmpty())
        return (fail("violation selection fixture needs three visible hits"), false);
    const auto source = window.sourceViewer()->currentFile();
    const auto pathPanelVisible = !window.pathView()->visibleRegion().isEmpty();
    const auto matches = [&] {
        const auto hit = view->currentHit();
        return hit && window.pathView()->currentPath() == hit->first &&
               window.schematicView()->currentPath() == hit->first &&
               window.sourceViewer()->currentFile() == source &&
               (!window.pathView()->visibleRegion().isEmpty()) == pathPanelVisible;
    };
    table->setCurrentIndex(table->model()->index(0, 0));
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QApplication::sendEvent(table, &down);
    if (table->currentIndex().row() != 1 || !matches())
        return (fail("keyboard violation selection left a different schematic or opened source/path panel"), false);
    const auto row = table->model()->index(2, 0);
    table->scrollTo(row);
    const auto position = table->visualRect(row).center();
    for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, QPointF(position), QPointF(table->viewport()->mapToGlobal(position)),
                          Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        QApplication::sendEvent(table->viewport(), &event);
    }
    if (table->currentIndex().row() != 2 || !matches())
        return (fail("mouse violation selection left a different schematic"), false);
    auto* severity = view->severityFilter();
    const auto noHits = severity->findData(QStringLiteral("info"));
    if (noHits < 0)
        return (fail("missing info severity filter"), false);
    severity->setCurrentIndex(noHits);
    if (view->visibleRows() || view->currentHit() || window.schematicView()->currentPath() ||
        window.pathView()->currentPath())
        return (fail("empty violation filter kept a stale schematic or path"), false);
    for (const auto* name : {"exportSchematicPng", "exportSchematicSvg"}) {
        const auto* button = window.schematicView()->findChild<QToolButton*>(QString::fromLatin1(name));
        if (!button || button->isEnabled())
            return (fail("empty violation filter left schematic export enabled"), false);
    }
    if (window.schematicView()->drawnNodes() || window.schematicView()->drawnEdges())
        return (fail("empty violation filter kept the previous drawing"), false);
    severity->setCurrentIndex(0);
    if (!matches())
        return (fail("restoring violation filters did not select the matching schematic"), false);
    const auto firstPath = view->currentHit()->first;
    const auto sourceClock = table->model()->index(0, 4).data().toString();
    const auto captureClock = table->model()->index(0, 5).data().toString();
    auto* clocks = view->findChild<QComboBox*>(QStringLiteral("violationClockFilter"));
    int otherClock = -1;
    for (int i = 1; clocks && i < clocks->count(); ++i) {
        const auto clock = clocks->itemData(i).toString();
        if (clock != sourceClock && clock != captureClock) {
            otherClock = i;
            break;
        }
    }
    if (otherClock < 0)
        return (fail("violation selection fixture needs another clock domain"), false);
    clocks->setCurrentIndex(otherClock);
    if (table->currentIndex().row() != 0 || !matches() || view->currentHit()->first == firstPath)
        return (fail("reused proxy row did not update the reviewed schematic"), false);
    clocks->setCurrentIndex(0);
    // Changing a hidden table must not override a path being reviewed elsewhere.
    auto* paths = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    auto* violations = window.findChild<QDockWidget*>(QStringLiteral("ruleViolations"));
    paths->raise();
    QApplication::processEvents();
    window.pathView()->showPath(0);
    table->setCurrentIndex(table->model()->index(1, 0));
    if (window.pathView()->currentPath() != 0 || window.schematicView()->currentPath() != 0)
        return (fail("hidden violation selection replaced the current path review"), false);
    violations->raise();
    QApplication::processEvents();
    if (!matches())
        return (fail("returning to the violation tab kept another path schematic"), false);
    table->setCurrentIndex(table->model()->index(0, 0));
    if (!matches())
        return (fail("visible violation review did not resume selection tracking"), false);
    // A pending visibility callback must not run after the user returns to paths.
    paths->raise();
    violations->raise();
    paths->raise();
    window.pathView()->showPath(0);
    QApplication::processEvents();
    if (window.pathView()->currentPath() != 0 || window.schematicView()->currentPath() != 0)
        return (fail("a delayed violation visibility callback replaced another review"), false);
    severity->setCurrentIndex(noHits);
    if (window.schematicView()->currentPath() != 0)
        return (fail("a hidden empty violation filter replaced another review"), false);
    violations->raise();
    QApplication::processEvents();
    if (window.schematicView()->currentPath() || window.pathView()->currentPath())
        return (fail("returning to an empty violation view kept another schematic"), false);
    severity->setCurrentIndex(0);
    if (!matches())
        return (fail("restoring returned violation view lost schematic selection"), false);
    return true;
}

int runReviewContextTest(MainWindow& window, const QString& project) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run || !window.openProject(project))
        return fail("could not prepare review context fixture");
    window.resize(1600, 1100);
    window.show();
    auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || result->cdc->paths.empty())
        return fail("review context fixture did not produce CDC paths");
    QApplication::processEvents();
    for (const auto* name : {"cdcPaths", "messages", "report", "outputPorts", "waivers", "skippedConnections", "ruleViolations"}) {
        auto* dock = window.findChild<QDockWidget*>(QString::fromLatin1(name));
        if (!dock)
            return fail("missing review dock");
        dock->show();
        dock->raise();
        QApplication::processEvents();
        if (dock->widget()->visibleRegion().isEmpty())
            return fail("could not activate review dock");
        if (dock != window.findChild<QDockWidget*>(QStringLiteral("ruleViolations")))
            window.pathView()->showPath(0);
        const auto before = window.pathView()->currentPath();
        const auto hit = window.violationView()->currentHit();
        result = runDesktopAnalysis(window, *run);
        QApplication::processEvents();
        if (!result || result->wasCancelled() || window.lastResult() != result ||
            dock->widget()->visibleRegion().isEmpty() || window.pathView()->currentPath() != before ||
            window.schematicView()->currentPath() != before || window.violationView()->currentHit() != hit) {
            std::fprintf(stderr, "Review dock: %s\n", name);
            return fail("successful reanalysis replaced the active review dock or selection");
        }
    }
    auto* violations = window.findChild<QDockWidget*>(QStringLiteral("ruleViolations"));
    auto* paths = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    violations->close();
    paths->raise();
    QApplication::processEvents();
    window.pathView()->showPath(0);
    result = runDesktopAnalysis(window, *run);
    QApplication::processEvents();
    if (!result || !violations->isHidden() || paths->widget()->visibleRegion().isEmpty() ||
        window.pathView()->currentPath() != 0 || window.schematicView()->currentPath() != 0)
        return fail("reanalysis reopened a closed review dock or replaced the chosen path");
    violations->setFloating(true);
    violations->show();
    QApplication::processEvents();
    const auto hit = window.violationView()->currentHit();
    if (!hit || window.schematicView()->currentPath() != hit->first || window.pathView()->currentPath() != hit->first)
        return fail("opening a floating violation dock did not restore its schematic");
    std::puts("Verified seven review docks and selections across reanalysis, closed dock and floating violation review");
    return 0;
}

int runResultScaleTest(MainWindow& window, const QString& project, const QString& screenshot) {
    if (!window.openProject(project))
        return fail("could not load the result scale fixture");
    auto* controller = window.controller();
    auto* cancel = window.findChild<QAction*>(QStringLiteral("cancelAnalysis"));
    if (!cancel)
        return fail("missing Cancel action for scale test");
    QElapsedTimer elapsed, cancellation;
    QTimer heartbeat;
    heartbeat.setInterval(20);
    qint64 lastTick = 0, maximumGap = 0, readyMs = 0, firstPaintMs = 0;
    double initialAnalysisSeconds = 0;
    bool cancelling = false, requested = false, reviewing = false;
    std::optional<std::size_t> reviewedPath;
    opencdc::gui::AnalysisController::ResultPtr published;
    const auto tick = [&] {
        if (elapsed.isValid()) {
            const auto now = elapsed.elapsed();
            maximumGap = std::max(maximumGap, now - lastTick);
            lastTick = now;
        }
    };
    QObject::connect(&heartbeat, &QTimer::timeout, &window, tick);
    QObject::connect(controller, &opencdc::gui::AnalysisController::progress, &window,
                     [&](const QString& stage, double) {
        if (cancelling && !requested && stage == QStringLiteral("CDC path analysis")) {
            requested = true;
            cancellation.start();
            cancel->trigger();
        }
    });
    QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &window,
                     [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
        tick();
        if (reviewing) {
            if (!result || result->wasCancelled() || window.lastResult() != result ||
                window.pathView()->currentPath() != reviewedPath ||
                window.schematicView()->currentPath() != reviewedPath) {
                QApplication::exit(fail("successful reanalysis replaced the selected review path"));
                return;
            }
            published = result;
            reviewing = false;
            cancelling = true;
            QTimer::singleShot(0, &window, [&] { window.runAnalysis(); });
            return;
        }
        if (cancelling) {
            if (!requested || !result || !result->wasCancelled() || controller->isRunning() || cancel->isEnabled() ||
                window.lastResult() != published ||
                window.pathView()->rowCount() != static_cast<int>(published->cdc->paths.size())) {
                QApplication::exit(fail("scale cancellation replaced prior results or did not finish"));
                return;
            }
            struct rusage usage {};
            getrusage(RUSAGE_SELF, &usage);
            const auto json = QJsonDocument(QJsonObject{
                {"registers", static_cast<qint64>(published->design->stats().registers)},
                {"paths", static_cast<qint64>(published->cdc->paths.size())},
                {"analysisSeconds", initialAnalysisSeconds}, {"analysisAndViewsMs", readyMs},
                {"firstPaintMs", firstPaintMs}, {"maxEventLoopGapMs", maximumGap},
                {"cancelLatencyMs", cancellation.elapsed()}, {"previousResultPreserved", true}, {"reviewSelectionPreserved", true},
                {"peakRssBytes", static_cast<qint64>(usage.ru_maxrss)}}).toJson(QJsonDocument::Compact);
            std::printf("%s\n", json.constData());
            QApplication::exit(0);
            return;
        }
        readyMs = elapsed.elapsed();
        if (!result || !result->elaboration || !result->design || !result->clocks || !result->cdc || window.lastResult() != result ||
            window.pathView()->rowCount() != static_cast<int>(result->cdc->paths.size()) ||
            window.clockView()->matrix()->model()->rowCount() != static_cast<int>(result->clocks->clocks.size()) ||
            countModules(window.projectTree()) != static_cast<int>(result->elaboration->definitions.size())) {
            QApplication::exit(fail("large result views do not match the completed analysis"));
            return;
        }
        published = result;
        initialAnalysisSeconds = result->elapsedSeconds;
        QTimer::singleShot(0, &window, [&] {
            const auto hit = window.violationView()->currentHit();
            if (hit && (window.pathView()->currentPath() != hit->first ||
                        window.schematicView()->currentPath() != hit->first)) {
                QApplication::exit(fail("initial violation selection and schematic show different paths"));
                return;
            }
            const auto frame = window.grab();
            firstPaintMs = elapsed.elapsed();
            tick();
            if (frame.isNull() || (!screenshot.isEmpty() && !frame.save(screenshot))) {
                QApplication::exit(fail("could not paint the result scale window"));
                return;
            }
            if (!checkViolationSchematicSelection(window)) {
                QApplication::exit(1);
                return;
            }
            if (published->cdc->paths.size() < 2 || !hit) {
                QApplication::exit(fail("scale fixture needs a violation and another review path"));
                return;
            }
            reviewedPath = hit->first == 0 ? 1 : 0;
            window.pathView()->showPath(*reviewedPath);
            reviewing = true;
            QTimer::singleShot(0, &window, [&] { window.runAnalysis(); });
        });
    });
    window.resize(1600, 1100);
    window.show();
    QTimer::singleShot(0, &window, [&] {
        elapsed.start();
        heartbeat.start();
        window.runAnalysis();
    });
    QTimer::singleShot(120000, &window, [&] {
        controller->cancel();
        QApplication::exit(fail("result scale test timed out"));
    });
    return QApplication::exec();
}

int runSkippedSearchBenchmark(const QString& value) {
    bool ok = false;
    const auto rows = value.toUInt(&ok);
    if (!ok || rows < 16 || rows > 250000 || rows % 16 != 0)
        return fail("benchmark rows must be a multiple of 16 between 16 and 250000");
    auto cdc = std::make_shared<opencdc::cdc::CdcResult>();
    cdc->uncheckedModuleConnections.reserve(rows);
    for (unsigned i = 0; i < rows; ++i) {
        const auto group = std::to_string(i / 16);
        const auto bit = std::to_string(i % 16);
        cdc->uncheckedModuleConnections.push_back({"top.generated_" + group + ".u_ip", "opaque_bridge_桥",
            "out_" + bit, "top.bus_" + group + "[" + bit + "]", {"fixture.v", i + 1, 1},
            {opencdc::ir::InstanceId{0}, i / 16}});
    }
    auto result = std::make_shared<opencdc::engine::AnalysisResult>();
    result->cdc = cdc;
    opencdc::gui::SkippedConnectionView view;
    QElapsedTimer timer;
    timer.start();
    view.setResult(result);
    view.setScope(opencdc::gui::SkippedConnectionView::Scope::UnknownModule);
    const auto setupMs = timer.nsecsElapsed() / 1000000.0;
    view.resize(1100, 600);
    view.show();
    QApplication::processEvents();
    auto* search = view.findChild<QLineEdit*>(QStringLiteral("skippedConnectionSearch"));
    if (!search)
        return fail("missing search control for scale measurement");
    auto* proxy = static_cast<QSortFilterProxyModel*>(view.table()->model());
    QSortFilterProxyModel reference;
    reference.setSourceModel(proxy->sourceModel());
    reference.setFilterKeyColumn(-1);
    reference.setFilterCaseSensitivity(Qt::CaseInsensitive);
    QJsonArray measurements;
    for (unsigned repeat = 0; repeat < 3; ++repeat) {
        for (const auto& [query, expected] : std::array{
                std::pair{QStringLiteral("top.generated_"), rows},
                std::pair{QStringLiteral("OUT_15"), rows / 16},
                std::pair{QStringLiteral("[15]"), rows / 16},
                std::pair{QStringLiteral("桥"), rows},
                std::pair{QStringLiteral("not-a-field"), 0u},
                std::pair{QString{}, rows}}) {
            timer.restart();
            search->setText(query);
            const auto matched = view.table()->model()->rowCount();
            const auto ms = timer.nsecsElapsed() / 1000000.0;
            if (matched != static_cast<int>(expected) || view.table()->currentIndex().isValid() != (expected != 0))
                return fail("large search returned the wrong rows or selection state");
            if (rows <= 20000) {
                reference.setFilterFixedString(query);
                if (reference.rowCount() != matched)
                    return fail("literal search disagrees with reference result count");
                for (int row = 0; row < matched; ++row)
                    if (proxy->mapToSource(proxy->index(row, 0)) != reference.mapToSource(reference.index(row, 0)))
                        return fail("literal search disagrees with reference source rows");
            }
            measurements.append(QJsonObject{{"query", query}, {"repeat", static_cast<int>(repeat)},
                {"ms", ms}, {"matches", matched}});
        }
    }
    // Exercise real editing events after timings, including an IME preedit that
    // must not change the committed query or invalidate the selected source row.
    search->clear();
    const auto selectedSource = proxy->sourceModel()->index(15, 0);
    view.table()->setCurrentIndex(proxy->mapFromSource(selectedSource));
    int layouts = 0;
    const auto layoutConnection = QObject::connect(proxy, &QAbstractItemModel::layoutChanged, &view, [&] { ++layouts; });
    const auto key = [&](int code, const QString& text = {}) {
        QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier, text);
        QApplication::sendEvent(search, &press);
        QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier, text);
        QApplication::sendEvent(search, &release);
    };
    const auto checkEditing = [&] {
        reference.setFilterFixedString(search->text());
        if (proxy->rowCount() != reference.rowCount() ||
            proxy->mapToSource(view.table()->currentIndex()) != selectedSource)
            return false;
        for (int row = 0; row < proxy->rowCount(); ++row)
            if (proxy->mapToSource(proxy->index(row, 0)) != reference.mapToSource(reference.index(row, 0)))
                return false;
        return true;
    };
    for (const auto character : QStringLiteral("OUT_15")) {
        const auto before = layouts;
        key(character.unicode(), QString(character));
        if (layouts != before + 1 || !checkEditing())
            return fail("typing filtered twice or changed the matching selected source");
    }
    while (!search->text().isEmpty()) {
        const auto before = layouts;
        key(Qt::Key_Backspace);
        if (layouts != before + 1 || !checkEditing())
            return fail("backspace filtered twice or changed the matching selected source");
    }
    const auto beforePreedit = layouts;
    QInputMethodEvent preedit(QStringLiteral("qiao"), {});
    QApplication::sendEvent(search, &preedit);
    if (!search->text().isEmpty() || layouts != beforePreedit || !checkEditing())
        return fail("uncommitted input-method text changed the search results");
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("桥"));
    QApplication::sendEvent(search, &commit);
    if (search->text() != QStringLiteral("桥") || layouts != beforePreedit + 1 || !checkEditing())
        return fail("input-method commit lost results or the selected source");
    search->clear();
    if (layouts != beforePreedit + 2 || !checkEditing())
        return fail("clearing input-method search lost results or filtered twice");
    QObject::disconnect(layoutConnection);
    struct rusage usage {};
    getrusage(RUSAGE_SELF, &usage);
    const auto json = QJsonDocument(QJsonObject{{"editingEventsVerified", true},
        {"rows", static_cast<int>(rows)}, {"setupMs", setupMs},
        {"peakRssBytes", static_cast<qint64>(usage.ru_maxrss)}, {"measurements", measurements}}).toJson(QJsonDocument::Compact);
    std::printf("%s\n", json.constData());
    return 0;
}

int runOutputCoverageTest(MainWindow& window, const QString& fixtureDirectory, const QString& screenshot) {
    {
        auto cdc = std::make_shared<opencdc::cdc::CdcResult>();
        cdc->nodes.resize(4);
        cdc->nodes[0].name = "top.stage";
        cdc->nodes[1].name = "top.q_pos";
        cdc->nodes[1].index = 1;
        cdc->nodes[2].name = "top.q_neg";
        cdc->nodes[2].index = 2;
        cdc->nodes[3].name = "top.held";
        cdc->nodes[3].kind = opencdc::cdc::SourceKind::Latch;
        for (unsigned destination = 1; destination < 4; ++destination)
            cdc->skippedFromUnclockedSources.push_back({0, destination, opencdc::cdc::Pin::Data,
                                                       opencdc::cdc::MissingClock::Source});
        cdc->skippedToUnclockedDestinations.push_back({1, 0, opencdc::cdc::Pin::Data,
                                                      opencdc::cdc::MissingClock::Destination});
        auto clocks = std::make_shared<opencdc::clock::ClockModel>();
        clocks->clocks.resize(1);
        clocks->clocks[0].name = "capture";
        clocks->registers.resize(3);
        clocks->registers[0].reason = "clock net '<missing_clk>' is undriven";
        cdc->uncheckedModuleConnections.push_back({"top.u_fake", "opaque", "out", "bus", {},
                                                   {opencdc::ir::InstanceId{0}, 0}});
        for (unsigned index = 1; index < 3; ++index) {
            clocks->registers[index].status = opencdc::clock::ClockStatus::Resolved;
            clocks->registers[index].clocks.push_back({opencdc::clock::ClockId{0},
                index == 1 ? opencdc::ir::Edge::Pos : opencdc::ir::Edge::Neg});
        }
        auto result = std::make_shared<opencdc::engine::AnalysisResult>();
        result->cdc = cdc;
        result->clocks = clocks;
        opencdc::gui::SkippedConnectionView probe;
        probe.setResult(result);
        probe.setScope(opencdc::gui::SkippedConnectionView::Scope::Source);
        const auto* model = probe.table()->model();
        if (model->index(0, 6).data().toString() != QStringLiteral("capture (rising)") ||
            model->index(1, 6).data().toString() != QStringLiteral("capture (falling)") ||
            !model->index(2, 6).data().toString().isEmpty())
            return fail("skipped register source hid known capture clocks or invented a latch edge");
        auto* explanation = probe.findChild<QPlainTextEdit*>(QStringLiteral("skippedConnectionExplanation"));
        if (!explanation || !explanation->isReadOnly() ||
            !explanation->toPlainText().contains(QStringLiteral("Source clock domain unavailable for top.stage")) ||
            !explanation->toPlainText().contains(QStringLiteral("clock net '<missing_clk>' is undriven")))
            return fail("skipped source did not expose its raw clock trace reason");
        probe.setScope(opencdc::gui::SkippedConnectionView::Scope::Destination);
        if (!explanation->toPlainText().contains(QStringLiteral("Destination clock domain unavailable for top.stage")))
            return fail("skipped destination retained the wrong endpoint reason");
        if (model->columnCount() != 7 || model->index(0, 6).data().toString() != QStringLiteral("unresolved clock"))
            return fail("the unclocked destination scope hid its capture clock status");
        probe.setScope(opencdc::gui::SkippedConnectionView::Scope::Source);
        auto* search = probe.findChild<QLineEdit*>(QStringLiteral("skippedConnectionSearch"));
        auto* locate = probe.findChild<QPushButton*>(QStringLiteral("locateSkippedConnectionClock"));
        std::optional<opencdc::clock::ClockId> activated;
        QObject::connect(&probe, &opencdc::gui::SkippedConnectionView::clockActivated, &probe,
                         [&](opencdc::clock::ClockId clock) { activated = clock; });
        search->setText(QStringLiteral("q_neg"));
        locate->click();
        if (model->rowCount() != 1 || !activated || activated->index() != 0)
            return fail("filtered skipped register dependency did not navigate to its capture clock");
        search->setText(QStringLiteral("no-matching-reason"));
        if (!explanation->toPlainText().isEmpty() || !explanation->isHidden())
            return fail("empty skipped connection search retained stale clock details");
        search->clear();
        if (explanation->isHidden() || explanation->toPlainText().isEmpty())
            return fail("clearing skipped search did not restore current clock details");
        probe.setScope(opencdc::gui::SkippedConnectionView::Scope::UnknownModule);
        if (!explanation->toPlainText().contains(QStringLiteral("top.u_fake (opaque)")) ||
            !explanation->toPlainText().contains(QStringLiteral("were not checked")) ||
            explanation->toPlainText().contains(QStringLiteral("missing_clk")))
            return fail("unknown boundary retained an unrelated clock trace or omitted its unchecked warning");
    }
    struct Case {
        const char* project;
        std::size_t crossings;
        std::string_view unverifiedChecks;
    };
    const std::array cases{Case{"timed_output_unclocked", 0, "setup and hold"},
                           Case{"timed_output_mixed", 1, "setup and hold"},
                           Case{"timed_output_partial_exception", 0, "hold"},
                           Case{"timed_output_constant", 0, {}}};
    window.show();
    auto* outputs = window.outputView();
    auto* coverage = outputs->findChild<QPushButton*>(QStringLiteral("reviewTimedOutputCoverage"));
    auto* outputDock = window.findChild<QDockWidget*>(QStringLiteral("outputPorts"));
    auto* skippedDock = window.findChild<QDockWidget*>(QStringLiteral("skippedConnections"));
    auto* skipped = window.skippedConnectionView();
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    auto* back = outputs->findChild<QPushButton*>(QStringLiteral("backToOutputFilters"));
    if (!outputDock || !skippedDock || !report || !back)
        return fail("the output review panels are missing");

    for (const auto& entry : cases) {
        const auto project = QDir(fixtureDirectory).filePath(QString::fromLatin1(entry.project) + ".ocdc.json");
        if (!window.openProject(project) || (coverage && !coverage->isHidden()))
            return fail("opening a project did not reset previous output coverage");
        QEventLoop analysis;
        QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
        QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
        window.runAnalysis();
        analysis.exec();
        const auto result = window.lastResult();
        if (!result || !result->cdc || result->cdc->outputs.size() != entry.crossings)
            return fail("the timed output fixture did not produce the expected crossings");
        const auto& rows = result->cdc->skippedToTimedOutputs;
        if (rows.size() != (entry.unverifiedChecks.empty() ? 0u : 1u))
            return fail("the fixture did not produce the expected unverified output dependencies");
        if (report->toPlainText().contains(QStringLiteral("Review skipped connections from black-box outputs")))
            return fail("ordinary unclocked inputs were displayed as black-box outputs");

        outputDock->show();
        outputDock->raise();
        const auto summary = outputs->details()->toPlainText();
        if (entry.crossings == 0 && !summary.contains(QStringLiteral("No timed output crossings were reported."))) {
            std::fprintf(stderr, "%s output summary: %s\n", entry.project, qPrintable(summary));
            return fail("the empty output view did not distinguish reported crossings from output coverage");
        }
        if (!coverage || coverage->isHidden() != rows.empty())
            return fail("the output view did not indicate whether source-clock coverage was incomplete");
        if (rows.empty())
            continue;
        const auto& row = rows.front();
        if (row.checksName() != entry.unverifiedChecks || !coverage->text().contains(QString::number(rows.size())))
            return fail("the fixture or the coverage action lost the expected check count");

        auto* filter = outputs->waiverFilter();
        filter->setCurrentIndex(filter->findData(QStringLiteral("waived")));
        if (outputs->visibleRows() != 0 || coverage->isHidden())
            return fail("the findings filter hid the independent coverage warning");
        if (entry.crossings != 0) {
            emit report->anchorClicked(QUrl(QStringLiteral("opencdc-blocker:output-crossings")));
            if (outputs->visibleRows() != static_cast<int>(entry.crossings) || coverage->isHidden() || back->isHidden())
                return fail("the report scope hid the independent coverage action");
        }
        skipped->setScope(opencdc::gui::SkippedConnectionView::Scope::Source);
        skippedDock->close();
        coverage->click();
        auto* table = skipped->table();
        const auto* model = table->model();
        if (skippedDock->isHidden() || model->rowCount() != static_cast<int>(rows.size()) ||
            model->index(0, 2).data().toString().toStdString() != row.port ||
            model->index(0, 8).data().toString().toStdString() != entry.unverifiedChecks)
            return fail("the coverage action did not reopen the timed-output rows and show the remaining checks");
        emit table->doubleClicked(model->index(0, 7));
        if (window.sourceViewer()->currentFile() != QString::fromStdString(row.constraintLocation.file) ||
            window.sourceViewer()->highlightedLine() != static_cast<int>(row.constraintLocation.line))
            return fail("the coverage detail did not open the original output constraint");
        if (entry.crossings != 0) {
            back->click();
            if (outputs->visibleRows() != 0 || coverage->isHidden() || !back->isHidden())
                return fail("returning from the report scope lost the previous empty output filter");
        }
        filter->setCurrentIndex(0);
    }
    QTemporaryDir unknownModuleProject;
    if (!unknownModuleProject.isValid())
        return fail("could not create the unknown module project");
    const auto write = [&](const QString& name, const QByteArray& contents) {
        QFile file(unknownModuleProject.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
    };
    if (!write(QStringLiteral("opaque.ocdc.json"),
               R"({"format":"opencdc-project","version":1,"top":"top","sources":["top.v"],"constraints":["clocks.sdc"]})") ||
        !write(QStringLiteral("top.v"),
               "module top(input clk, input d, output reg q, q_hi, q_expr, from_input, latched, "
               "output reg [1:0] q_pair, output timed_q, output direct, output reg q_clock);\n"
               "wire [2:0] unrecovered;\n"
               "opaque_ip u_core(.clock(clk), .data_in(d), .data_out(unrecovered[0]));\n"
               "opaque_ip u_other(.clock(clk), .data_in(d), .data_out(unrecovered[2]));\n"
               "always @(posedge clk) q <= unrecovered[0];\n"
               "always @(posedge clk) q_hi <= unrecovered[2];\n"
               "always @(posedge clk) q_pair <= {unrecovered[2], unrecovered[0]};\n"
               "always @(posedge clk) q_expr <= ^{unrecovered[2], unrecovered[0]};\n"
               "always @(posedge clk) from_input <= d;\n"
               "always @* if (d) latched <= ^{unrecovered[2], unrecovered[0]};\n"
               "assign timed_q = ^{unrecovered[2], unrecovered[0]};\n"
               "assign direct = d;\n"
               "opaque_ip u_idle(.data_out(unrecovered[1]));\n"
               "wire ip_clk;\n"
               "missing_osc u_clk(.clk_out(ip_clk));\n"
               "always @(posedge ip_clk) q_clock <= d;\n"
               "endmodule\n") ||
        !write(QStringLiteral("clocks.sdc"),
               "create_clock -name clk -period 10 [get_ports clk]\n"
               "set_output_delay -clock clk 1 [get_ports timed_q]\n"
               "set_output_delay -clock clk 1 [get_ports direct]\n") ||
        !window.openProject(unknownModuleProject.filePath(QStringLiteral("opaque.ocdc.json"))))
        return fail("could not open the unknown module project");
    QEventLoop analysis;
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    window.runAnalysis();
    analysis.exec();
    if (!window.lastResult() || !window.lastResult()->cdc ||
        !report->toPlainText().contains(QStringLiteral("View unknown module coverage")) ||
        !report->toPlainText().contains(QStringLiteral("Unknown module types: 2 · Instances: 4 · Ports connected to design signals: 8")))
        return fail("the default black box policy did not expose the coverage link");
    auto* clockView = window.clockView();
    auto* clockTree = clockView->tree();
    const auto clockRows = clockTree->findItems(QStringLiteral("top.ip_clk"), Qt::MatchExactly);
    if (clockRows.size() != 1 || clockRows.front()->text(2) != QStringLiteral("top.ip_clk · top.u_clk") ||
        !clockRows.front()->toolTip(2).contains(QStringLiteral("top.u_clk (missing_osc)")))
        return fail("the clock domain did not identify its black-box driver");
    emit clockTree->itemDoubleClicked(clockRows.front(), 2);
    if (window.sourceViewer()->highlightedLine() != 15)
        return fail("the clock source did not open its black-box instantiation");
    emit clockTree->itemDoubleClicked(clockRows.front(), 0);
    if (window.sourceViewer()->highlightedLine() != 14)
        return fail("the clock name did not retain its original declaration link");
#if defined(__APPLE__)
    const auto blackBoxClock = window.lastResult()->clocks->find("top.ip_clk");
    auto* topology = clockView->findChild<opencdc::gui::ClockTopology*>();
    if (!blackBoxClock || !topology)
        return fail("the opaque clock is missing from the clock tree");
    topology->focusClock(*blackBoxClock);
    const auto drawing = unknownModuleProject.filePath(QStringLiteral("opaque-clock.svg"));
    if (!topology->exportSvg(drawing, opencdc::gui::ClockTopology::SvgScope::ClockContext).isEmpty())
        return fail("could not export the opaque clock's SVG context");
    QFile svg(drawing);
    if (!svg.open(QIODevice::ReadOnly))
        return fail("could not read the opaque clock's SVG context");
    const auto clockSvg = svg.readAll();
    if (!clockSvg.contains("class=\"clock-tree-unknown-period-count\"") || !clockSvg.contains(">Unknown periods</text>") ||
        !clockSvg.contains("class=\"clock-tree-black-box-label\">Black box · top.u_clk</text>") ||
        !clockSvg.contains("class=\"clock-tree-black-box-instance\"") || !clockSvg.contains(">top.u_clk (missing_osc) → top.ip_clk</"))
        return fail("the SVG clock context did not show the black-box source in both the card and printable index");
    auto* reviewClockSource = topology->findChild<QToolButton*>(QStringLiteral("reviewClockSource"));
    auto* clockDock = window.findChild<QDockWidget*>(QStringLiteral("clockDomains"));
    if (!reviewClockSource || !clockDock)
        return fail("the clock diagram did not expose its black-box source review");
    clockDock->show();
    clockDock->raise();
    skippedDock->close();
    reviewClockSource->click();
    auto* coverageTable = skipped->table();
    const auto boundary = coverageTable->currentIndex();
    if (skippedDock->isHidden() || !boundary.isValid() ||
        boundary.siblingAtColumn(0).data().toString() != QStringLiteral("top.u_clk") ||
        boundary.siblingAtColumn(3).data().toString() != QStringLiteral("top.ip_clk"))
        return fail("the diagram did not select the exact opaque clock boundary");
    const auto ordinary = window.lastResult()->clocks->find("clk");
    if (!ordinary)
        return fail("the fixture is missing its constrained primary clock");
    topology->focusClock(*ordinary);
    if (!reviewClockSource->isHidden())
        return fail("an ordinary clock offered a stale black-box review action");
#endif
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-unknown-modules:coverage")));
    auto* table = skipped->table();
    const auto* model = table->model();
    auto* reviewInstance = skipped->findChild<QPushButton*>(QStringLiteral("reviewSkippedBlackBoxInstance"));
    auto* driverFilter = skipped->findChild<QComboBox*>(QStringLiteral("skippedBlackBoxInstance"));
    auto* skippedCount = skipped->findChild<QLabel*>(QStringLiteral("skippedConnectionCount"));
    if (!reviewInstance || !driverFilter || !skippedCount || skippedDock->isHidden() || model->rowCount() != 8 ||
        model->index(2, 0).data().toString() != QStringLiteral("top.u_core") ||
        model->index(2, 1).data().toString() != QStringLiteral("opaque_ip") ||
        model->index(2, 2).data().toString() != QStringLiteral("data_out") ||
        model->index(2, 3).data().toString() != QStringLiteral("top.unrecovered[0]"))
        return fail("the unknown module coverage link did not show the instance and its skipped boundary");
#if defined(__APPLE__)
    auto* skippedSearch = skipped->findChild<QLineEdit*>(QStringLiteral("skippedConnectionSearch"));
    if (!skippedSearch)
        return fail("missing skipped connection search");
    skippedSearch->setText(QStringLiteral("UNRECOVERED[2]"));
    if (model->rowCount() != 1 || model->index(0, 0).data().toString() != QStringLiteral("top.u_other") ||
        !skippedCount->text().contains(QStringLiteral("1 of 8 matching rows")) ||
        !skippedCount->text().contains(QStringLiteral("Internal paths unavailable")))
        return fail("literal case-insensitive boundary search lost its exact match or coverage warning");
    emit table->doubleClicked(model->index(0, 4));
    if (window.sourceViewer()->highlightedLine() != 4)
        return fail("filtered boundary navigation opened the unfiltered first row");
    reviewInstance->click();
    if (!skippedSearch->text().isEmpty() || driverFilter->currentText() != QStringLiteral("top.u_other (opaque_ip)") ||
        model->rowCount() != 5)
        return fail("filtered instance review selected an unrelated black box or retained a hiding query");
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-unknown-modules:coverage")));
    skippedSearch->setText(QStringLiteral("no-such-instance[7]"));
    auto* searchLocate = skipped->findChild<QPushButton*>(QStringLiteral("locateSkippedConnectionClock"));
    if (model->rowCount() != 0 || table->currentIndex().isValid() || reviewInstance->isEnabled() ||
        !searchLocate || searchLocate->isEnabled())
        return fail("an empty search kept row navigation enabled");
    skippedSearch->clear();
    if (model->rowCount() != 8)
        return fail("clearing boundary search did not restore all rows");
#endif
    emit table->doubleClicked(model->index(2, 4));
    if (window.sourceViewer()->highlightedLine() != 3)
        return fail("unknown module coverage did not open the instantiation");
    if (!report->toPlainText().contains(QStringLiteral("Review skipped connections from black-box outputs (6)")) ||
        report->toHtml().contains(QStringLiteral("opencdc-black-box-outputs:incomplete")))
        return fail("the report did not distinguish complete evidence from incomplete driver evidence");
    const auto value = [model](int row, int column) { return model->index(row, column).data().toString(); };
    const auto destinationRow = [&](const QString& name) {
        for (int row = 0; row < model->rowCount(); ++row)
            if (value(row, 2) == name)
                return row;
        return -1;
    };
    const auto low = QStringLiteral("top.u_core (opaque_ip)");
    const auto high = QStringLiteral("top.u_other (opaque_ip)");
    const auto idle = QStringLiteral("top.u_idle (opaque_ip)");
    table->setCurrentIndex(model->index(2, 0));
    if (reviewInstance->isHidden() || !reviewInstance->isEnabled())
        return fail("the selected unknown instance did not offer output coverage review");
    reviewInstance->click();
    if (driverFilter->isHidden() || driverFilter->currentText() != low || driverFilter->count() != 5 ||
        model->rowCount() != 5 || destinationRow(QStringLiteral("top.q")) < 0 ||
        destinationRow(QStringLiteral("top.q_pair")) < 0)
        return fail("opening a boundary did not isolate its instance's proven skipped connections");
    driverFilter->setCurrentIndex(driverFilter->findText(high));
    const auto selectedTimedRow = destinationRow(QStringLiteral("top.timed_q"));
    if (model->rowCount() != 5 || destinationRow(QStringLiteral("top.q_hi")) < 0 ||
        destinationRow(QStringLiteral("top.q_pair")) < 0 || destinationRow(QStringLiteral("top.latched")) < 0 ||
        selectedTimedRow < 0)
        return fail("instance coverage omitted shared or timed rows, or included an unproven connection");
    emit table->doubleClicked(model->index(selectedTimedRow, 7));
    if (QFileInfo(window.sourceViewer()->currentFile()).fileName() != QStringLiteral("clocks.sdc") ||
        window.sourceViewer()->highlightedLine() != 2)
        return fail("the filtered timed output did not retain constraint navigation");
    driverFilter->setCurrentIndex(driverFilter->findText(idle));
    if (model->rowCount() != 0 || skippedCount->text() != QStringLiteral("No attributed skipped connections"))
        return fail("an instance with no proven output evidence did not show a coverage-specific empty state");
    skippedDock->close();
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-black-box-outputs:skipped")));
    if (driverFilter->currentIndex() != 0)
        return fail("the report's project-wide link kept the previous instance filter");
    const int qRow = destinationRow(QStringLiteral("top.q"));
    const int highRow = destinationRow(QStringLiteral("top.q_hi"));
    const int pairRow = destinationRow(QStringLiteral("top.q_pair"));
    const int expressionRow = destinationRow(QStringLiteral("top.q_expr"));
    const int latchRow = destinationRow(QStringLiteral("top.latched"));
    const int timedRow = destinationRow(QStringLiteral("top.timed_q"));
    if (skippedDock->isHidden() || model->rowCount() != 6 || qRow < 0 || highRow < 0 || pairRow < 0 ||
        expressionRow < 0 || latchRow < 0 || timedRow < 0 || value(qRow, 1) != low || value(highRow, 1) != high ||
        value(timedRow, 8) != QStringLiteral("setup and hold"))
        return fail("the black-box scope lost a skipped endpoint or included a primary input");
    for (const auto row : {pairRow, expressionRow, latchRow, timedRow}) {
        const auto drivers = value(row, 1).split(QStringLiteral(" · "));
        if (drivers.size() != 2 || !drivers.contains(low) || !drivers.contains(high))
            return fail("black-box coverage omitted a proven driver or included an unread bit");
    }
#if defined(__APPLE__)
    skippedSearch->setText(QStringLiteral("TOP.Q_HI"));
    if (model->rowCount() != 1 || value(0, 2) != QStringLiteral("top.q_hi"))
        return fail("destination search did not isolate the skipped connection");
    emit table->doubleClicked(model->index(0, 1));
    if (window.sourceViewer()->highlightedLine() != 4)
        return fail("filtered driver navigation opened the wrong instance");
    emit table->doubleClicked(model->index(0, 2));
    if (window.sourceViewer()->highlightedLine() != 6)
        return fail("filtered destination navigation opened the wrong register");
    std::optional<opencdc::clock::ClockId> filteredClock;
    const auto clockConnection = QObject::connect(skipped, &opencdc::gui::SkippedConnectionView::clockActivated,
        &window, [&](auto clock) { filteredClock = clock; });
    searchLocate->click();
    QObject::disconnect(clockConnection);
    if (filteredClock != ordinary)
        return fail("filtered clock location did not use the matched connection");
    driverFilter->setCurrentIndex(driverFilter->findText(low));
    if (model->rowCount() != 0 || skippedSearch->text() != QStringLiteral("TOP.Q_HI"))
        return fail("manual instance filtering did not intersect the active query");
    driverFilter->setCurrentIndex(0);
    skippedSearch->setText(QStringLiteral("clocks.sdc"));
    if (model->rowCount() != 1 || value(0, 2) != QStringLiteral("top.timed_q"))
        return fail("constraint filename search did not isolate the timed connection");
    emit table->doubleClicked(model->index(0, 7));
    if (QFileInfo(window.sourceViewer()->currentFile()).fileName() != QStringLiteral("clocks.sdc") ||
        window.sourceViewer()->highlightedLine() != 2)
        return fail("filtered constraint navigation opened the wrong line");
    skippedSearch->setText(QStringLiteral("no-search-result"));
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-black-box-outputs:skipped")));
    if (!skippedSearch->text().isEmpty() || model->rowCount() != 6)
        return fail("a report coverage request retained an unrelated search");
#endif
    emit table->doubleClicked(model->index(highRow, 1));
    if (window.sourceViewer()->highlightedLine() != 4)
        return fail("the black-box driver did not open its instantiation");
    emit table->doubleClicked(model->index(qRow, 2));
    if (window.sourceViewer()->highlightedLine() != 5)
        return fail("the black-box storage coverage did not open its destination register");
    emit table->doubleClicked(model->index(timedRow, 7));
    if (QFileInfo(window.sourceViewer()->currentFile()).fileName() != QStringLiteral("clocks.sdc") ||
        window.sourceViewer()->highlightedLine() != 2)
        return fail("the black-box output coverage did not open its timing constraint");
#if defined(__APPLE__)
    auto* clockDiagram = topology->findChild<QComboBox*>(QStringLiteral("clockTopologyDiagram"));
    auto* familyTable = topology->findChild<QTreeWidget*>(QStringLiteral("clockFamilyOverviewTable"));
    auto* reviewFamily = topology->findChild<QToolButton*>(QStringLiteral("reviewOverviewBlackBoxSkips"));
    auto* familyLabel = skipped->findChild<QLabel*>(QStringLiteral("skippedBlackBoxClockFamily"));
    auto* clearFamily = skipped->findChild<QPushButton*>(QStringLiteral("clearSkippedBlackBoxFamily"));
    auto* returnClock = skipped->findChild<QPushButton*>(QStringLiteral("returnFromSkippedToClock"));
    if (!clockDiagram || !familyTable || !reviewFamily || !familyLabel || !clearFamily || !returnClock ||
        !returnClock->isHidden())
        return fail("the family overview did not expose black-box coverage navigation");
    clockDiagram->setCurrentIndex(clockDiagram->findText(QStringLiteral("Family Overview")));
    const auto family = familyTable->findItems(QStringLiteral("clk"), Qt::MatchExactly);
    const auto none = familyTable->findItems(QStringLiteral("top.ip_clk"), Qt::MatchExactly);
    constexpr int coverageColumn = 6;
    if (family.size() != 1 || none.size() != 1 || familyTable->isColumnHidden(coverageColumn) ||
        family.front()->text(coverageColumn) != QStringLiteral("5") || none.front()->text(coverageColumn) != QStringLiteral("0"))
        return fail("black-box coverage counts did not follow the known capture and reference clocks");
    familyTable->setCurrentItem(family.front());
    skippedDock->close();
    skippedSearch->setText(QStringLiteral("no-match-before-clock-review"));
    reviewFamily->click();
    if (!skippedSearch->text().isEmpty())
        return fail("a clock family coverage request retained an unrelated search");
    const auto scopedRegister = destinationRow(QStringLiteral("top.q"));
    if (skippedDock->isHidden() || model->rowCount() != 5 || scopedRegister < 0 ||
        destinationRow(QStringLiteral("top.latched")) >= 0 || destinationRow(QStringLiteral("top.timed_q")) < 0 ||
        value(scopedRegister, 6) != QStringLiteral("clk (rising)") || !familyLabel->text().endsWith(QStringLiteral("clk")))
        return fail("family coverage navigation did not open the exact rows with their capture clocks");
    if (returnClock->isHidden() || !returnClock->isEnabled())
        return fail("family skip review did not offer a clock diagram return");
    const auto familyMode = clockDiagram->currentIndex();
    const auto familyName = familyTable->currentItem()->text(0);
    returnClock->click();
    if (!returnClock->isHidden() || returnClock->isEnabled() || clockDiagram->currentIndex() != familyMode ||
        !familyTable->currentItem() || familyTable->currentItem()->text(0) != familyName)
        return fail("returning from family skips changed the diagram mode or family selection");
    reviewFamily->click();
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-black-box-outputs:skipped")));
    if (!returnClock->isHidden())
        return fail("a report review retained an unrelated clock return action");
    reviewFamily->click();
    clearFamily->click();
    if (model->rowCount() != 6 || destinationRow(QStringLiteral("top.latched")) < 0 || !familyLabel->text().isEmpty())
        return fail("clearing the family scope did not restore all black-box skips");
    auto* reviewExact = topology->findChild<QToolButton*>(QStringLiteral("reviewSelectedClockBlackBoxSkips"));
    topology->focusClock(*ordinary);
    skippedDock->close();
    if (!reviewExact || reviewExact->isHidden() || reviewExact->text() != QStringLiteral("Review skips (5)"))
        return fail("the clock tree did not show the selected clock's black-box coverage action");
    auto* originCanvas = topology->findChild<opencdc::gui::SchematicCanvas*>(QStringLiteral("clockTopologyCanvas"));
    auto* originSearch = topology->findChild<QLineEdit*>(QStringLiteral("clockTopologySearch"));
    auto* originDock = window.findChild<QDockWidget*>(QStringLiteral("clockDomains"));
    if (!originCanvas || !originSearch || !originDock)
        return fail("missing clock return view controls");
    originSearch->setText(QStringLiteral("clk"));
    originCanvas->zoomBy(1.125);
    originCanvas->centerOn(originCanvas->sceneRect().center() + QPointF(60, 40));
    QApplication::processEvents();
    const auto originCenter = originCanvas->mapToScene(originCanvas->viewport()->rect().center());
    const auto originTransform = originCanvas->transform();
    const auto originMode = clockDiagram->currentIndex();
    reviewExact->click();
    if (skippedDock->isHidden() || model->rowCount() != 5 || destinationRow(QStringLiteral("top.latched")) >= 0 ||
        destinationRow(QStringLiteral("top.timed_q")) < 0 ||
        familyLabel->text() != QStringLiteral("Capture or reference clock · clk"))
        return fail("the selected clock did not open its storage and timed output skips");
    if (returnClock->isHidden())
        return fail("selected clock skips did not retain the clock return action");
    QApplication::processEvents();
    auto* coverageNotice = topology->findChild<QLabel*>(QStringLiteral("clockCoverageNotice"));
    if (!coverageNotice || coverageNotice->isHidden() ||
        coverageNotice->height() < coverageNotice->heightForWidth(coverageNotice->width()))
        return fail("the narrow clock coverage notice clipped its wrapped details or report link");
    if (!screenshot.isEmpty()) {
        skippedSearch->setText(QStringLiteral("top.q_hi"));
        QApplication::processEvents();
        if (model->rowCount() != 1 || !window.grab().save(screenshot))
            return fail("cannot capture the filtered skipped-connection review");
        skippedSearch->clear();
    }
    originDock->close();
    returnClock->click();
    QApplication::processEvents();
    if (originDock->isHidden() || !returnClock->isHidden() || returnClock->isEnabled() ||
        originSearch->text() != QStringLiteral("clk") || clockDiagram->currentIndex() != originMode ||
        originCanvas->transform() != originTransform ||
        QLineF(originCenter, originCanvas->mapToScene(originCanvas->viewport()->rect().center())).length() > 2.0)
        return fail("returning to the clock diagram reset its search, mode, pan or zoom");
    originSearch->clear();
    reviewExact->click();
    const auto otherClock = window.lastResult()->clocks->find("top.ip_clk");
    if (!otherClock)
        return fail("missing alternate clock for stale viewport validation");
    topology->focusClock(*otherClock);
    originCanvas->zoomBy(1.2);
    const auto changedTransform = originCanvas->transform();
    returnClock->click();
    QApplication::processEvents();
    if (originCanvas->transform() != changedTransform)
        return fail("a changed diagram received an old review viewport");
    topology->focusClock(*ordinary);
    reviewExact->click();
    auto* locateSkippedClock = skipped->findChild<QPushButton*>(QStringLiteral("locateSkippedConnectionClock"));
    const auto clockRow = destinationRow(QStringLiteral("top.q"));
    if (!locateSkippedClock || clockRow < 0)
        return fail("cannot prepare an explicit clock navigation");
    table->setCurrentIndex(model->index(clockRow, 0));
    locateSkippedClock->click();
    if (!returnClock->isHidden())
        return fail("locating a new clock retained the earlier return action");
    clockDiagram->setCurrentIndex(clockDiagram->findText(QStringLiteral("Family Overview")));
#endif
    skipped->setScope(opencdc::gui::SkippedConnectionView::Scope::All);
    const auto& cdc = *window.lastResult()->cdc;
    const auto fullRows = cdc.skippedFromUnclockedSources.size() + cdc.skippedToUnclockedDestinations.size() +
                          cdc.skippedToTimedOutputs.size();
    if (model->rowCount() != static_cast<int>(fullRows) || fullRows <= 6)
        return fail("the black-box filter changed the full skipped connections list");
    if (value(destinationRow(QStringLiteral("top.from_input")), 1) != QStringLiteral("input"))
        return fail("the full skipped connections list did not restore the primary input row");
#if defined(__APPLE__)
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    const auto originalFamily = window.lastResult()->clocks->find("clk");
    reviewFamily->click();
    skippedSearch->setText(QStringLiteral("top.q"));
    if (!run || !originalFamily || !write(QStringLiteral("clocks.sdc"),
                                          "create_clock -name added -period 6 [get_ports d]\n"
                                          "create_clock -name clk -period 10 [get_ports clk]\n"
                                          "set_input_delay -clock added 1 [get_ports d]\n"
                                          "set_output_delay -clock added 1 [get_ports timed_q]\n"))
        return fail("could not revise the capture clock and timed output constraint");
    const auto rerun = runDesktopAnalysis(window, *run);
    const auto refreshedFamily = rerun && rerun->clocks ? rerun->clocks->find("clk") : std::nullopt;
    if (!refreshedFamily || refreshedFamily == originalFamily)
        return fail("the rerun fixture did not change the clock ID");
    if (!rerun->cdc || rerun->cdc->paths.empty())
        return fail("the rerun fixture did not produce a CDC path that could switch result tabs");
    if (skipped->visibleRegion().isEmpty() || model->rowCount() != 4 || destinationRow(QStringLiteral("top.q")) < 0 ||
        destinationRow(QStringLiteral("top.timed_q")) >= 0 || !familyLabel->text().endsWith(QStringLiteral("clk")))
        return fail("rerunning did not keep the matching clock family's updated black-box skips visible");
    if (!returnClock->isHidden() || returnClock->isEnabled())
        return fail("a new analysis retained a stale clock return action");
    if (skippedSearch->text() != QStringLiteral("top.q"))
        return fail("rerunning a retained black-box review lost its search");
    skippedSearch->clear();

    QFile source(unknownModuleProject.filePath(QStringLiteral("top.v")));
    if (!source.open(QIODevice::ReadOnly))
        return fail("could not read the fixture before moving the capture registers");
    auto shifted = source.readAll();
    source.close();
    shifted.replace("@(posedge clk)", "@(posedge d)");
    const auto originalLabel = familyLabel->text();
    if (!write(QStringLiteral("top.v"), shifted) || !runDesktopAnalysis(window, *run) ||
        model->rowCount() != 0 || familyLabel->text() != originalLabel)
        return fail("the matching clock family did not stay scoped after its last skipped connection moved");

    if (!write(QStringLiteral("clocks.sdc"),
               "create_clock -name renamed -period 10 [get_ports clk]\n"
               "set_output_delay -clock renamed 1 [get_ports timed_q]\n") || !runDesktopAnalysis(window, *run) ||
        !familyLabel->text().isEmpty() || model->rowCount() != 6 ||
        destinationRow(QStringLiteral("top.latched")) < 0 || destinationRow(QStringLiteral("top.timed_q")) < 0 ||
        destinationRow(QStringLiteral("top.from_input")) >= 0)
        return fail("a removed clock family did not fall back to the new project's black-box skips");

    const auto evidenceManifest = QStringLiteral("evidence.ocdc.json");
    const auto evidenceConstraint = QStringLiteral("evidence.sdc");
    const auto evidenceFile = QStringLiteral("evidence.v");
    const QByteArray evidenceRtl =
        "module top(input clk, other_clk, d, output reg low, disputed, captured, output reg [4:0] whole, output timed);\n"
        "wire [4:0] bus;\n"
        "missing_ip first(.data(bus));\n"
        "missing_ip second(.tap(bus[2:1]));\n"
        "always @(posedge clk) begin low <= bus[0]; disputed <= bus[1]; whole <= bus; end\n"
        "reg launch;\n"
        "always @(posedge clk) launch <= d;\n"
        "always @(posedge other_clk) captured <= launch;\n"
        "assign timed = bus[2];\n"
        "endmodule\n";
    const QByteArray evidenceClocks =
        "create_clock -name clk -period 10 [get_ports clk]\n"
        "create_clock -name other_clk -period 16 [get_ports other_clk]\n"
        "set_clock_groups -asynchronous -group {clk} -group {other_clk}\n";
    if (!write(evidenceManifest,
               R"({"format":"opencdc-project","version":1,"top":"top","sources":["evidence.v"],"constraints":["evidence.sdc"]})") ||
        !write(evidenceFile, evidenceRtl) ||
        !write(evidenceConstraint, evidenceClocks + "set_output_delay -clock clk 1 [get_ports timed]\n") ||
        !window.openProject(unknownModuleProject.filePath(evidenceManifest)) || !runDesktopAnalysis(window, *run))
        return fail("could not produce complete, partial and unidentified black-box driver evidence");
    auto* evidence = skipped->findChild<QComboBox*>(QStringLiteral("skippedBlackBoxDriverEvidence"));
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-black-box-outputs:skipped")));
    if (!evidence || evidence->isHidden() || evidence->currentIndex() != 0 || model->rowCount() != 4)
        return fail("project-wide black-box skips did not expose all evidence by default");
    const auto completeEvidence = evidence->findText(QStringLiteral("Complete driver evidence"));
    const auto incompleteEvidence = evidence->findText(QStringLiteral("Incomplete driver evidence"));
    evidence->setCurrentIndex(completeEvidence);
    if (model->rowCount() != 1 || destinationRow(QStringLiteral("top.low")) != 0 ||
        skippedCount->text() != QStringLiteral("1 of 4 skipped connections"))
        return fail("complete evidence filtering omitted a proven driver or included an uncertain connection");
    evidence->setCurrentIndex(incompleteEvidence);
    const auto partial = destinationRow(QStringLiteral("top.whole"));
    const auto unknown = destinationRow(QStringLiteral("top.disputed"));
    const auto unknownTimed = destinationRow(QStringLiteral("top.timed"));
    if (model->rowCount() != 3 || partial < 0 || unknown < 0 || unknownTimed < 0 ||
        !value(partial, 1).contains(QStringLiteral("Driver evidence incomplete")) ||
        value(unknown, 1) != QStringLiteral("Driver could not be determined") ||
        value(unknownTimed, 8) != QStringLiteral("setup and hold") ||
        skippedCount->text() != QStringLiteral("3 of 4 skipped connections"))
        return fail("incomplete evidence filtering did not include partial and unidentified storage and output connections");
    driverFilter->setCurrentIndex(driverFilter->findText(QStringLiteral("top.first (missing_ip)")));
    if (model->rowCount() != 1 || destinationRow(QStringLiteral("top.whole")) != 0 ||
        skippedCount->text() != QStringLiteral("1 of 2 skipped connections"))
        return fail("the driver and evidence filters did not compose without claiming unidentified connections");
    skippedSearch->setText(QStringLiteral("top.whole"));
    evidence->setCurrentIndex(completeEvidence);
    if (model->rowCount() != 0 || skippedSearch->text() != QStringLiteral("top.whole"))
        return fail("driver evidence changes did not retain and intersect the query");
    evidence->setCurrentIndex(incompleteEvidence);
    if (model->rowCount() != 1 || destinationRow(QStringLiteral("top.whole")) != 0 ||
        skippedCount->text() != QStringLiteral("1 of 1 matching rows"))
        return fail("the query omitted an incomplete driver match or counted the wrong scope");
    skippedSearch->clear();
    if (skippedCount->text() != QStringLiteral("1 of 2 skipped connections"))
        return fail("clearing search lost the evidence-only count");
    const QUrl incompleteLink(QStringLiteral("opencdc-black-box-outputs:incomplete"));
    if (!report->toHtml().contains(incompleteLink.toString()) ||
        !report->toPlainText().contains(QStringLiteral("Review incomplete black-box driver evidence (3)")))
        return fail("the report did not count the unique incomplete storage and timed-output skips");
    evidence->setCurrentIndex(completeEvidence);
    skippedDock->close();
    emit report->anchorClicked(incompleteLink);
    if (skippedDock->isHidden() || evidence->currentIndex() != incompleteEvidence ||
        driverFilter->currentIndex() != 0 || model->rowCount() != 3 || destinationRow(QStringLiteral("top.low")) >= 0)
        return fail("the report did not open project-wide incomplete evidence from a narrower instance scope");
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-black-box-outputs:skipped")));
    if (evidence->currentIndex() != 0 || driverFilter->currentIndex() != 0 || model->rowCount() != 4)
        return fail("opening the full report scope retained a narrower evidence or driver filter");
    clockDiagram->setCurrentIndex(clockDiagram->findText(QStringLiteral("Family Overview")));
    const auto evidenceFamily = familyTable->findItems(QStringLiteral("clk"), Qt::MatchExactly);
    if (evidenceFamily.size() != 1)
        return fail("could not find the clock family for the evidence fixture");
    familyTable->setCurrentItem(evidenceFamily.front());
    reviewFamily->click();
    evidence->setCurrentIndex(incompleteEvidence);
    if (!familyLabel->text().endsWith(QStringLiteral("clk")) || model->rowCount() != 3 || evidence->isHidden() ||
        !write(evidenceConstraint, evidenceClocks) ||
        !runDesktopAnalysis(window, *run) || evidence->currentIndex() != incompleteEvidence ||
        model->rowCount() != 2 || destinationRow(QStringLiteral("top.timed")) >= 0 ||
        skippedCount->text() != QStringLiteral("2 of 3 skipped connections"))
        return fail("refreshing a clock family did not preserve the evidence filter and update its denominator");
    clearFamily->click();
    if (!familyLabel->text().isEmpty() || evidence->currentIndex() != 0 || model->rowCount() != 3)
        return fail("clearing the family did not restore all project-wide driver evidence");
    const auto exactEvidenceClock = window.lastResult()->clocks->find("clk");
    if (!exactEvidenceClock)
        return fail("the evidence project is missing its capture clock");
    topology->focusClock(*exactEvidenceClock);
    reviewExact->click();
    evidence->setCurrentIndex(incompleteEvidence);
    if (familyLabel->text() != QStringLiteral("Capture or reference clock · clk") ||
        !runDesktopAnalysis(window, *run) || evidence->currentIndex() != incompleteEvidence ||
        familyLabel->text() != QStringLiteral("Capture or reference clock · clk") || model->rowCount() != 2)
        return fail("rerunning changed the exact clock and evidence filter into a family review");
    clearFamily->click();

    clockDock->close();
    const auto firstLabel = QStringLiteral("top.first (missing_ip)");
    driverFilter->setCurrentIndex(driverFilter->findText(firstLabel));
    evidence->setCurrentIndex(incompleteEvidence);
    const auto sourceDriver = [](const auto& result, std::string_view instance) -> std::optional<opencdc::cdc::BlackBoxDriver> {
        if (!result || !result->cdc)
            return std::nullopt;
        const auto& boundaries = result->cdc->uncheckedModuleConnections;
        const auto match = std::ranges::find(boundaries, instance, &opencdc::cdc::UncheckedModuleConnection::instance);
        return match == boundaries.end() ? std::nullopt : std::optional{match->driver};
    };
    const auto oldDriver = sourceDriver(window.lastResult(), "top.first");
    QByteArray reordered = evidenceRtl;
    reordered.replace("missing_ip first(.data(bus));\nmissing_ip second(.tap(bus[2:1]));",
                      "missing_ip second(.tap(bus[2:1]));\nmissing_ip first(.data(bus));");
    if (!oldDriver || model->rowCount() != 1 || destinationRow(QStringLiteral("top.whole")) != 0 ||
        !write(evidenceFile, reordered))
        return fail("could not set up the black-box instance review before Run");
    const auto instanceRerun = runDesktopAnalysis(window, *run);
    const auto newDriver = sourceDriver(instanceRerun, "top.first");
    if (!newDriver || newDriver == oldDriver || instanceRerun->cdc->paths.empty())
        return fail("the rerun fixture did not reorder the black-box identities and keep a CDC crossing");
    if (skipped->visibleRegion().isEmpty() || driverFilter->currentText() != firstLabel ||
        evidence->currentIndex() != incompleteEvidence || model->rowCount() != 1 ||
        destinationRow(QStringLiteral("top.whole")) != 0 ||
        skippedCount->text() != QStringLiteral("1 of 2 skipped connections"))
        return fail("Run did not preserve the instance and evidence review with its fresh driver identity");
    reordered.replace("missing_ip first(", "missing_ip replacement(");
    if (!write(evidenceFile, reordered) || !runDesktopAnalysis(window, *run) || skipped->visibleRegion().isEmpty() ||
        driverFilter->currentIndex() != 0 || evidence->currentIndex() != 0 || model->rowCount() != 3)
        return fail("a renamed black box did not fall back to the current project coverage");
    evidence->setCurrentIndex(incompleteEvidence);
    if (!runDesktopAnalysis(window, *run) || skipped->visibleRegion().isEmpty() ||
        driverFilter->currentIndex() != 0 || evidence->currentIndex() != incompleteEvidence || model->rowCount() != 2)
        return fail("Run did not retain project-wide incomplete black-box evidence review");

    if (!window.openProject(QDir(fixtureDirectory).filePath(QStringLiteral("opaque_vhdl.ocdc.json"))) ||
        !runDesktopAnalysis(window, *run) ||
        !report->toPlainText().contains(QStringLiteral("View unknown module coverage")))
        return fail("the VHDL black box did not open a coverage review in the desktop report");
    const auto vhdlClock = window.lastResult()->clocks->find("top.ip_clk");
    if (!vhdlClock)
        return fail("the VHDL component clock was not inferred");
    clockDock->show();
    clockDock->raise();
    topology->focusClock(*vhdlClock);
    reviewClockSource->click();
    const auto vhdlBoundary = table->currentIndex();
    if (!vhdlBoundary.isValid() || vhdlBoundary.row() != 1 ||
        vhdlBoundary.siblingAtColumn(0).data().toString() != QStringLiteral("top.u_ip"))
        return fail("the VHDL clock action located the wrong port in its black-box boundary");
    if (model->rowCount() != 3 || value(1, 0) != QStringLiteral("top.u_ip") ||
        value(1, 1) != QStringLiteral("MissingIP") || value(1, 2) != QStringLiteral("generated_clk") ||
        value(1, 3) != QStringLiteral("top.ip_clk"))
        return fail("the coverage view did not identify the VHDL component and its connected clock port");
    emit table->doubleClicked(model->index(1, 4));
    if (QFileInfo(window.sourceViewer()->currentFile()).fileName() != QStringLiteral("opaque_vhdl.vhd") ||
        window.sourceViewer()->highlightedLine() != 7)
        return fail("the VHDL coverage detail did not navigate to the component instance");
    table->setCurrentIndex(model->index(1, 0));
    reviewInstance->click();
    const auto vhdlTimedOutput = destinationRow(QStringLiteral("top.tq"));
    if (model->rowCount() != 2 || destinationRow(QStringLiteral("top.q")) < 0 || vhdlTimedOutput < 0 ||
        value(vhdlTimedOutput, 1) != QStringLiteral("top.u_ip (MissingIP)"))
        return fail("the VHDL instance review did not include its skipped register and timed output");

    const auto navigationProject = QStringLiteral("clock_navigation.ocdc.json");
    if (!write(navigationProject,
               R"({"format":"opencdc-project","version":1,"top":"top","sources":["clock_navigation.v"],
                   "constraints":["clock_navigation.sdc"]})") ||
        !write(QStringLiteral("clock_navigation.v"),
               "module top(input clock_in, enable, output reg q, latched, output timed);\n"
               "wire ip_out; opaque ip(.out(ip_out));\n"
               "always @(posedge clock_in) q <= ip_out;\n"
               "always @* if (enable) latched <= ip_out;\n"
               "assign timed = ip_out; endmodule\n") ||
        !write(QStringLiteral("clock_navigation.sdc"),
               "create_clock -name capture_a -period 10 [get_ports clock_in]\n"
               "create_clock -add -name capture_b -period 12 [get_ports clock_in]\n"
               "set_output_delay -clock capture_a 1 [get_ports timed]\n") ||
        !window.openProject(unknownModuleProject.filePath(navigationProject)) || !runDesktopAnalysis(window, *run))
        return fail("could not prepare the two-capture-clock navigation fixture");
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-black-box-outputs:skipped")));
    auto* locateClock = skipped->findChild<QPushButton*>(QStringLiteral("locateSkippedConnectionClock"));
    const auto registerClockRow = destinationRow(QStringLiteral("top.q"));
    const auto latchClockRow = destinationRow(QStringLiteral("top.latched"));
    const auto outputClockRow = destinationRow(QStringLiteral("top.timed"));
    if (!locateClock || registerClockRow < 0 || latchClockRow < 0 || outputClockRow < 0 ||
        !value(registerClockRow, 6).contains(QStringLiteral("capture_a (rising), capture_b (rising)")))
        return fail("the skipped connection table did not offer both actual capture clocks");
    auto* currentClock = topology->findChild<QPlainTextEdit*>(QStringLiteral("clockTreeSelectedName"));
    clockDock->close();
    table->setCurrentIndex(model->index(registerClockRow, 6));
    if (locateClock->isHidden() || !locateClock->isEnabled() || !currentClock)
        return fail("a skipped register connection could not locate its clock in the diagram");
    bool offeredClockChoices = false;
    QTimer chooseClock;
    chooseClock.setSingleShot(true);
    QObject::connect(&chooseClock, &QTimer::timeout, table, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu)
            return;
        const auto actions = menu->actions();
        if (actions.size() == 2 && actions[0]->text() == QStringLiteral("capture_a") &&
            actions[1]->text() == QStringLiteral("capture_b")) {
            offeredClockChoices = true;
            menu->setActiveAction(actions[1]);
            QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
            QApplication::sendEvent(menu, &key);
        }
        menu->close();
    });
    QTimer dismissClockMenu;
    dismissClockMenu.setSingleShot(true);
    QObject::connect(&dismissClockMenu, &QTimer::timeout, table, [] {
        if (auto* popup = QApplication::activePopupWidget())
            popup->close();
    });
    chooseClock.start(0);
    dismissClockMenu.start(2000);
    locateClock->click();
    dismissClockMenu.stop();
    if (!offeredClockChoices || clockDock->isHidden() || currentClock->toPlainText() != QStringLiteral("capture_b") ||
        skippedDock->isHidden() || table->currentIndex().row() != registerClockRow)
        return fail("choosing a capture clock did not locate it or lost the current skipped row");
    table->setCurrentIndex(model->index(outputClockRow, 6));
    emit table->doubleClicked(table->currentIndex());
    if (currentClock->toPlainText() != QStringLiteral("capture_a"))
        return fail("the timed output reference clock did not navigate directly from its table cell");
    emit table->doubleClicked(model->index(outputClockRow, 7));
    if (QFileInfo(window.sourceViewer()->currentFile()).fileName() != QStringLiteral("clock_navigation.sdc") ||
        window.sourceViewer()->highlightedLine() != 3)
        return fail("clock navigation replaced the timed output constraint link");
    const auto previousSource = window.sourceViewer()->currentFile();
    clockDock->close();
    table->setCurrentIndex(model->index(latchClockRow, 6));
    emit table->doubleClicked(table->currentIndex());
    if (locateClock->isEnabled() || !clockDock->isHidden() || window.sourceViewer()->currentFile() != previousSource)
        return fail("a latch without a known clock triggered a clock or source jump from the clock column");
    clockDock->show();
    clockDock->raise();

    if (!window.openProject(QDir(fixtureDirectory).filePath(QStringLiteral("pcie_ip_shared.ocdc.json"))) ||
        !runDesktopAnalysis(window, *run))
        return fail("could not analyze the shared PCIe clock in the desktop");
    const auto sharedRows = clockTree->findItems(QStringLiteral("top.usr"), Qt::MatchExactly);
    if (sharedRows.size() != 1 ||
        sharedRows.front()->text(2) != QStringLiteral("top.usr · Black-box driver unconfirmed") ||
        !sharedRows.front()->toolTip(2).contains(QStringLiteral("Multiple black boxes connect to top.usr")) ||
        sharedRows.front()->text(3) != QStringLiteral("-"))
        return fail("the clock list did not show the shared PCIe driver warning and its unknown period");
    emit clockTree->itemDoubleClicked(sharedRows.front(), 2);
    if (QFileInfo(window.sourceViewer()->currentFile()).fileName() != QStringLiteral("pcie_ip_shared.v") ||
        window.sourceViewer()->highlightedLine() != 2)
        return fail("the clock source warning did not navigate to the shared signal declaration");
    clockDiagram->setCurrentIndex(clockDiagram->findText(QStringLiteral("Family Overview")));
    const auto sharedPcieOverview = familyTable->findItems(QStringLiteral("top.usr"), Qt::MatchExactly);
    constexpr int pcieDriverColumn = 7;
    if (sharedPcieOverview.size() != 1 || familyTable->isColumnHidden(pcieDriverColumn) ||
        sharedPcieOverview.front()->text(pcieDriverColumn) != QStringLiteral("1"))
        return fail("the shared PCIe clock did not appear under driver review in the project overview");
    familyTable->setCurrentItem(sharedPcieOverview.front(), pcieDriverColumn);
    QKeyEvent reviewDriver(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(familyTable, &reviewDriver);
    const auto* driverClockSelection = topology->findChild<QPlainTextEdit*>(QStringLiteral("clockTreeSelectedName"));
    if (clockDiagram->currentText() != QStringLiteral("Clock Tree") || !driverClockSelection ||
        driverClockSelection->toPlainText() != QStringLiteral("top.usr"))
        return fail("the project overview did not locate its sole shared PCIe clock on Return");
    skippedDock->close();
    const auto constraintsPath = QDir(fixtureDirectory).filePath(QStringLiteral("opaque_vhdl.sdc"));
    window.sourceViewer()->showLocation(constraintsPath, 1);
    reviewClockSource->click();
    if (!skippedDock->isHidden() || QFileInfo(window.sourceViewer()->currentFile()).fileName() !=
                                      QStringLiteral("pcie_ip_shared.v") ||
        window.sourceViewer()->highlightedLine() != 2)
        return fail("the shared clock action did not open its signal without attributing a black-box instance");
#endif
    std::puts("Verified timed output and black-box coverage links, filtered endpoints and source navigation");
    return 0;
}

int runPathEvidenceTest(MainWindow& window, const QString& project) {
    if (!window.openProject(project))
        return fail("could not open the path timing evidence fixture");
    window.show();
    QEventLoop analysis;
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    window.runAnalysis();
    analysis.exec();
    const auto result = window.lastResult();
    if (!result || !result->clocks || !result->cdc || result->cdc->paths.empty())
        return fail("the timing evidence fixture did not produce CDC paths");

    auto* view = window.pathView();
    bool testedDifferentRelations = false;
    for (const auto& path : result->cdc->paths) {
        view->showPath(path.id);
        auto* doc = view->details()->document();
        QTextTable* table = nullptr;
        for (auto* frame : doc->rootFrame()->childFrames())
            if ((table = qobject_cast<QTextTable*>(frame)))
                break;
        if (!table)
            return fail("CDC path details did not expose their summary table");
        const auto text = [table](int row, int column) {
            const auto cell = table->cellAt(row, column);
            auto cursor = cell.firstCursorPosition();
            cursor.setPosition(cell.lastCursorPosition().position(), QTextCursor::KeepAnchor);
            return cursor.selectedText().replace(QChar::LineSeparator, u'\n').replace(QChar::ParagraphSeparator, u'\n');
        };
        const auto field = [&](const QString& name) {
            for (int row = 0; row < table->rows(); ++row)
                if (text(row, 0) == name)
                    return text(row, 1);
            return QString();
        };
        const auto relation = [](opencdc::clock::ClockRelation r) {
            return QString::fromStdString(std::string(opencdc::clock::toString(r)));
        };
        if (!path.srcUnclocked) {
            const auto pairRelation = result->clocks->relation(path.srcClock.clock, path.dstClock.clock);
            const auto pairReason = QString::fromStdString(result->clocks->reason(path.srcClock.clock, path.dstClock.clock));
            const auto evidence = relation(pairRelation) + QStringLiteral(" — ") + pairReason;
            if (path.relation != pairRelation) {
                testedDifferentRelations = true;
                if (field(QStringLiteral("Path clock relation")) != relation(path.relation) ||
                    field(QStringLiteral("Clock-pair relation")) != evidence) {
                    std::fprintf(stderr, "Displayed: %s; path relation: %s; clock pair: %s\n",
                                 qPrintable(field(QStringLiteral("Clock relation"))),
                                 qPrintable(relation(path.relation)), qPrintable(evidence));
                    return fail("the path classification and clock-pair evidence were conflated");
                }
            }
            else if (field(QStringLiteral("Clock relation")) != evidence ||
                     !field(QStringLiteral("Clock-pair relation")).isEmpty()) {
                return fail("ordinary clock-pair evidence did not match the clock model");
            }
        }

        const auto [first, second] = path.timingExceptionClauses();
        const auto utf8 = [](std::string_view value) {
            return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
        };
        auto expectedException = utf8(first);
        if (!second.empty())
            expectedException += u'\n' + utf8(second);
        const auto exceptionColumn = view->table()->currentIndex().siblingAtColumn(12);
        QTextDocument tooltip;
        tooltip.setHtml(exceptionColumn.data(Qt::ToolTipRole).toString());
        if (!exceptionColumn.isValid() || field(QStringLiteral("Applied timing exceptions")) != expectedException ||
            (!path.combinedTimingExceptionCoverage && tooltip.toPlainText() != expectedException))
            return fail("the applied timing evidence lost a clause or its original constraint location");

        const auto pending = field(QStringLiteral("Unresolved endpoint exception"));
        if (!path.unresolvedEndpointException) {
            if (!pending.isEmpty())
                return fail("the details showed an unresolved exception for a path without one");
            continue;
        }
        const auto& location = *path.unresolvedEndpointException;
        const auto file = QString::fromStdString(location.file);
        const auto line = static_cast<int>(location.line);
        QUrl link;
        for (auto block = doc->begin(); block.isValid() && link.isEmpty(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QUrl candidate(it.fragment().charFormat().anchorHref());
                if (candidate.scheme() == QStringLiteral("loc") && candidate.fragment(QUrl::FullyDecoded) == file &&
                    candidate.path() == QString::number(line)) {
                    link = candidate;
                    break;
                }
            }
        if (!pending.contains(QStringLiteral("Coverage could not be confirmed")) || link.isEmpty())
            return fail("uncertain endpoint evidence had no explanation or source link");
        emit view->details()->anchorClicked(link);
        if (window.sourceViewer()->currentFile() != file || window.sourceViewer()->highlightedLine() != line)
            return fail("the unresolved exception link did not open the original constraint");
    }
    if (!testedDifferentRelations)
        return fail("fixture did not exercise separate path and clock-pair relations");
    std::puts("Verified CDC timing evidence separates path classification, applied constraints and pending coverage");
    return 0;
}

int runPathHierarchyTest(MainWindow& window, const QString& project) {
    if (!window.openProject(project))
        return fail("could not open the path hierarchy fixture");
    window.show();
    QEventLoop analysis;
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
    QTimer::singleShot(15000, &analysis, &QEventLoop::quit);
    window.runAnalysis();
    analysis.exec();
    const auto result = window.lastResult();
    if (!result || !result->design || !result->cdc)
        return fail("the path hierarchy fixture did not complete CDC analysis");

    auto* tree = window.hierarchyTree();
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("designHierarchy"));
    auto* view = window.pathView();
    if (!dock)
        return fail("the Design Hierarchy panel is missing");
    const auto pathRole = opencdc::gui::HierarchyModel::PathRole;
    const auto& cdc = *result->cdc;
    const auto instance = [&](std::size_t node) {
        const auto id = cdc.nodes.at(node).first.inst;
        return id.valid() ? QString::fromStdString(result->design->instance(id).hierPath) : QString();
    };
    const auto hasLink = [view](const QUrl& link) {
        for (auto block = view->details()->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                if (QUrl(it.fragment().charFormat().anchorHref()) == link)
                    return true;
        return false;
    };
    const auto reveals = [&](const QUrl& link, const QString& expected, std::size_t selectedPath) {
        if (!hasLink(link))
            return false;
        dock->close();
        tree->collapseAll();
        const int rows = view->visibleRows();
        emit view->details()->anchorClicked(link);
        const auto index = tree->currentIndex();
        if (!index.isValid() || index.data(pathRole).toString() != expected || dock->isHidden() ||
            view->currentPath() != selectedPath || window.schematicView()->currentPath() != selectedPath ||
            view->visibleRows() != rows)
            return false;
        for (auto parent = index.parent(); parent.isValid(); parent = parent.parent())
            if (!tree->isExpanded(parent))
                return false;
        return true;
    };

    const QUrl source(QStringLiteral("instance:source"));
    const QUrl destination(QStringLiteral("instance:destination"));
    const QUrl destinations(QStringLiteral("instance:destinations"));
    for (const auto& owner : {QStringLiteral("top.u_rx"), QStringLiteral("top.U_RX"), QStringLiteral("top.pair.right")}) {
        const auto crossing = std::ranges::find_if(cdc.paths, [&](const auto& path) {
            return path.pin == opencdc::cdc::Pin::Data && instance(path.dstRegister) == owner;
        });
        if (crossing == cdc.paths.end())
            return fail("the fixture did not contain the destination crossing");
        view->setTextFilter(QString::fromStdString(crossing->dstName));
        view->showPath(crossing->id);
        if (!reveals(source, QStringLiteral("top.u_tx"), crossing->id) ||
            !reveals(destination, owner, crossing->id) || hasLink(destinations))
            return fail("path details did not reveal the exact source and destination instances");
    }
    view->setTextFilter({});

    const auto group = std::ranges::find_if(cdc.paths, [](const auto& path) {
        return path.groupSize > path.groupMembers.size() && !path.groupMembers.empty();
    });
    if (group == cdc.paths.end() || group->groupMemberNodes.size() < group->groupMembers.size())
        return fail("the fixture had no grouped destination beyond the preview");
    const auto chosen = instance(group->groupMemberNodes.at(group->groupMembers.size() - 1));
    if (chosen.isEmpty() || chosen == instance(group->dstRegister))
        return fail("the grouped destination beyond the preview has no distinct owner");
    view->showPath(group->id);
    if (!hasLink(destinations))
        return fail("path details did not provide navigation to all grouped destinations");
    bool checkedPicker = false;
    QTimer respondToPicker;
    respondToPicker.setSingleShot(true);
    QObject::connect(&respondToPicker, &QTimer::timeout, &window, [&] {
        auto* dialog = window.findChild<QDialog*>(QStringLiteral("pathDestinationInstances"));
        auto* input = dialog ? dialog->findChild<QLineEdit*>() : nullptr;
        auto* list = dialog ? dialog->findChild<QListView*>() : nullptr;
        auto* buttons = dialog ? dialog->findChild<QDialogButtonBox*>() : nullptr;
        if (!input || !list || !buttons) {
            if (auto* active = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                active->reject();
            return;
        }
        auto* open = buttons->button(QDialogButtonBox::Open);
        input->setText(QStringLiteral("absent hierarchy regression"));
        if (!open || open->isEnabled() || list->model()->rowCount() != 0) {
            dialog->reject();
            return;
        }
        input->setText(chosen);
        if (list->model()->rowCount() != 1 || list->currentIndex().data().toString() != chosen || !open->isEnabled()) {
            dialog->reject();
            return;
        }
        checkedPicker = true;
        open->click();
    });
    respondToPicker.start(0);
    if (!reveals(destinations, chosen, group->id) || !checkedPicker)
        return fail("the grouped destination picker did not reveal the omitted instance");

    const auto previous = tree->currentIndex();
    emit view->details()->anchorClicked(QUrl(QStringLiteral("instance:bogus")));
    view->setTextFilter(QStringLiteral("absent path hierarchy regression"));
    emit view->details()->anchorClicked(source);
    if (tree->currentIndex() != previous || view->currentPath())
        return fail("an invalid or stale hierarchy link changed the selection");
    std::puts("Verified CDC path hierarchy links and destinations beyond the grouped preview");
    return 0;
}

int runProjectDropTest(MainWindow& window, const QString& native, const QString& vendor) {
    QTemporaryDir temporary;
    const QDir directory(temporary.path());
    const auto linked = directory.filePath(QStringLiteral("工程 & link.OCDC.JSON"));
    const auto target = directory.filePath(QStringLiteral("target.ocdc.json"));
    const auto malformed = directory.filePath(QStringLiteral("invalid.ocdc.json"));
    const auto unrelated = directory.filePath(QStringLiteral("unrelated.sv"));
    const auto folder = directory.filePath(QStringLiteral("folder.json"));
    const auto fsPath = [](const QString& path) { return opencdc::fromUtf8(path.toStdString()); };
    auto loaded = opencdc::engine::loadProjectFile(fsPath(native));
    if (!temporary.isValid() || !loaded || !QFileInfo::exists(vendor) ||
        opencdc::engine::saveProjectFile(loaded.value(), fsPath(target)) ||
        !QFile::link(target, linked) || !directory.mkdir(folder))
        return fail("could not set up the project drop fixtures");
    for (const auto& path : {malformed, unrelated}) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write("{}") != 2)
            return fail("could not write an invalid drop fixture");
    }

    QSettings settings(directory.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    window.show();
    window.restorePreferences(settings);
    QApplication::processEvents();
    auto* viewport = window.sourceViewer()->viewport();
    auto* recent = window.findChild<QMenu*>(QStringLiteral("recentProjects"));
    auto* controller = window.controller();
    if (!recent)
        return fail("could not find project history");

    struct Drop {
        bool entered = false;
        bool moved = false;
        Qt::DropAction action = Qt::IgnoreAction;
    };
    const auto drop = [viewport](const QList<QUrl>& urls, Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction) {
        QMimeData mime;
        if (!urls.isEmpty())
            mime.setUrls(urls);
        else
            mime.setText(QStringLiteral("a selection of source text"));
        const auto point = viewport->rect().center();
        QDragEnterEvent enter(point, actions, &mime, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(viewport, &enter);
        if (!enter.isAccepted())
            return Drop{};
        QDragMoveEvent move(point, actions, &mime, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(viewport, &move);
        if (!move.isAccepted())
            return Drop{true};
        QDropEvent release(point, actions, &mime, Qt::LeftButton, Qt::ShiftModifier);
        QApplication::sendEvent(viewport, &release);
        return Drop{true, true, release.isAccepted() ? release.dropAction() : Qt::IgnoreAction};
    };
    const auto waitForFinish = [&] {
        if (!controller->isRunning())
            return false;
        QEventLoop analysis;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, &analysis, &QEventLoop::quit);
        QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
        timeout.start(15000);
        analysis.exec();
        return !controller->isRunning();
    };
    const auto waitForAnalysis = [&] {
        if (!waitForFinish())
            return false;
        const auto& result = window.lastResult();
        return result && result->cdc && !result->hasErrors();
    };
    const auto nativeUrl = QUrl::fromLocalFile(linked);
    const auto vendorUrl = QUrl::fromLocalFile(vendor);
    auto* pool = QThreadPool::globalInstance();
    const auto threadCount = pool->maxThreadCount();
    pool->setMaxThreadCount(1);
    const auto gate = std::make_shared<QSemaphore>();
    pool->start([gate] { gate->acquire(); });
    const auto started = drop({nativeUrl}).action == Qt::CopyAction && controller->isRunning();
    const auto blocked = !drop({vendorUrl}).entered;
    const auto beforeRead = !window.project() && !recent->isEnabled();
    loaded.value().name += " after drop";
    const auto updated = !opencdc::engine::saveProjectFile(loaded.value(), fsPath(target));
    gate->release();
    pool->setMaxThreadCount(threadCount);
    if (!started || !blocked || !beforeRead || !updated)
        return fail("a native drop read or activated the manifest before the background worker was available");
    if (!waitForAnalysis() || window.lastResult()->project.projectFile != fsPath(linked) ||
        window.lastResult()->project.name != loaded.value().name)
        return fail("the dropped native project did not use the manifest read by the background worker");
    QApplication::processEvents();
    const auto nativeLabel = QString(linked).replace(u'&', QStringLiteral("&&"));
    if (recent->actions().size() != 3 || recent->actions().first()->text() != nativeLabel)
        return fail("the dropped native project was not recorded in history");

    const auto original = window.lastResult();
    const auto row = window.messageTable()->model()->rowCount();
    if (drop({}).entered || drop({QUrl(QStringLiteral("https://example.invalid/sample.ocdc.json"))}).entered ||
        drop({QUrl::fromLocalFile(unrelated)}).entered || drop({QUrl::fromLocalFile(folder)}).entered ||
        drop({nativeUrl, vendorUrl}).entered || drop({vendorUrl}, Qt::MoveAction).entered ||
        window.lastResult() != original || window.messageTable()->model()->rowCount() != row)
        return fail("an unsupported, remote, multi-file or move-only drag changed the project");
    const auto invalid = drop({QUrl::fromLocalFile(malformed)});
    if (!invalid.entered || !invalid.moved || invalid.action != Qt::CopyAction || !waitForFinish() ||
        window.lastResult() != original || window.messageTable()->model()->rowCount() != row + 1 ||
        window.messageTable()->model()->index(row, 1).data().toString() != QStringLiteral("PRJ-SCHEMA") ||
        recent->actions().first()->text() != nativeLabel)
        return fail("an invalid manifest did not preserve the previous project and show its error");

    auto* cancel = window.findChild<QAction*>(QStringLiteral("cancelAnalysis"));
    if (!cancel)
        return fail("could not find Cancel for the pending project open");
    pool->setMaxThreadCount(1);
    const auto cancelGate = std::make_shared<QSemaphore>();
    pool->start([cancelGate] { cancelGate->acquire(); });
    const auto opening = drop({vendorUrl}).action == Qt::CopyAction && cancel->isEnabled();
    cancel->trigger();
    const auto cancelling = controller->isRunning() && controller->isCancellationRequested() && !cancel->isEnabled();
    cancelGate->release();
    pool->setMaxThreadCount(threadCount);
    if (!opening || !cancelling || !waitForFinish() || window.lastResult() != original ||
        window.project()->projectFile != fsPath(linked) || recent->actions().first()->text() != nativeLabel ||
        !window.exportHtmlReport(directory.filePath(QStringLiteral("retained.html"))).isEmpty())
        return fail("cancelling a pending project open did not preserve the current project and its exports");

    if (drop({vendorUrl}).action != Qt::CopyAction || !waitForAnalysis() ||
        window.lastResult()->project.importedFrom != fsPath(vendor))
        return fail("a supported vendor file could not be dropped after analysis");
    QApplication::processEvents();
    const auto actions = recent->actions();
    if (actions.size() != 4 || actions[0]->text() != vendor || actions[1]->text() != nativeLabel ||
        !QFileInfo::exists(linked) || !QFileInfo::exists(vendor))
        return fail("drop history or filesystem entries changed unexpectedly");
    std::puts("Verified native and vendor project drops, copy semantics and rejection paths");
    return 0;
}

int runSourceHistoryTest(MainWindow& window, const QString& project) {
    QTemporaryDir directory;
    const auto first = directory.filePath(QStringLiteral("source & 控制.sv"));
    const auto second = directory.filePath(QStringLiteral("next.sv"));
    const auto third = directory.filePath(QStringLiteral("third.xdc"));
    const auto missing = directory.filePath(QStringLiteral("missing.sv"));
    const auto save = [](const QString& path, const QByteArray& text) {
        QSaveFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit();
    };
    const QByteArray initial = "module top;\nwire start;\nwire bridge;\nwire finish;\nendmodule\n";
    if (!directory.isValid() || !save(first, initial) || !save(second, initial) ||
        !save(third, "# third source\n"))
        return fail("could not write source history fixtures");
    auto* source = window.sourceViewer();
    const auto at = [source](const QString& path, int line) {
        return source->currentFile() == path && source->highlightedLine() == line;
    };
    window.show();
    if (!source->showLocation(first, 2) || source->showLocation(missing, 3) || !at(first, 2))
        return fail("a failed source jump replaced the currently displayed source");
    if (!window.statusBar()->currentMessage().contains(missing))
        return fail("the window did not report the failed jump");
    auto* back = window.findChild<QAction*>(QStringLiteral("previousSourceLocation"));
    auto* forward = window.findChild<QAction*>(QStringLiteral("nextSourceLocation"));
    if (!back || !forward || back->isEnabled() || forward->isEnabled() ||
        back->shortcut() != QKeySequence(Qt::CTRL | Qt::Key_BracketLeft) ||
        forward->shortcut() != QKeySequence(Qt::CTRL | Qt::Key_BracketRight))
        return fail("the source navigation controls or shortcuts were incorrect for one location");

    if (!source->showLocation(first, 4) || !source->showLocation(second, 3) ||
        !back->isEnabled() || forward->isEnabled())
        return fail("successful jumps did not populate the source history");
    back->trigger();
    if (!at(first, 4) || !forward->isEnabled() || !source->showLocation(first, 4) || !forward->isEnabled())
        return fail("a repeated jump to the current location damaged forward history");
    back->trigger();
    if (!at(first, 2) || back->isEnabled() || !forward->isEnabled())
        return fail("previous location did not reach the first jump");
    forward->trigger();
    if (!at(first, 4))
        return fail("next location did not restore the other line in the same file");
    forward->trigger();
    if (!at(second, 3) || forward->isEnabled())
        return fail("next location did not reopen the next file");

    if (!source->showLocation(third, 1) || !QFile::remove(second))
        return fail("could not remove a file from the middle of the history");
    back->trigger();
    if (!at(first, 4) || !window.statusBar()->currentMessage().contains(second))
        return fail("history did not skip and report the missing source file");
    forward->trigger();
    if (!at(third, 1) || forward->isEnabled())
        return fail("pruning a missing entry damaged the following location");
    back->trigger();
    if (!source->showLocation(first, 3) || forward->isEnabled())
        return fail("a new jump did not replace the forward branch");
    if (!source->showLocation(third, 1) || !save(first, QByteArray("// shifted declaration\n") + initial))
        return fail("could not change a source away from the current location");
    back->trigger();
    if (!at(first, 0) || !source->toPlainText().startsWith(QStringLiteral("// shifted declaration")))
        return fail("a historical anchor applied an old line to changed source bytes");
    forward->trigger();
    if (!at(third, 1) || !QFile::remove(third))
        return fail("could not remove the displayed history location");
    source->refreshCurrentFile();
    if (!source->currentFile().isEmpty() || !back->isEnabled())
        return fail("refreshing a missing source did not leave a route back to earlier locations");
    back->trigger();
    if (!at(first, 0))
        return fail("history could not recover the previous file after a failed refresh");

    source->clearLocation();
    if (!save(first, initial) || !source->showLocation(first, 2) || !source->showLocation(first, 4) ||
        !save(first, initial))
        return fail("could not replace the displayed file with identical contents");
    back->trigger();
    if (!at(first, 2))
        return fail("replacing the displayed file with identical contents lost its saved line");
    forward->trigger();
    if (!at(first, 4) || !save(first, QByteArray("// updated while visible\n") + initial))
        return fail("could not change the displayed file after recording two locations");
    back->trigger();
    if (!at(first, 0) || !source->toPlainText().startsWith(QStringLiteral("// updated while visible")))
        return fail("same-file history used a stale source buffer after an external replacement");
    if (!window.statusBar()->currentMessage().contains(QStringLiteral("Source changed")))
        return fail("the window did not explain why the saved line highlight was removed");
    forward->trigger();
    if (!at(first, 0))
        return fail("forward applied an anchor from the old version of the displayed source");

    bool unchangedFileStamp = false;
    const auto editInPlace = [&](const QByteArray& replacement) {
        QFile updated(first);
        struct stat original {};
        if (!updated.open(QIODevice::ReadWrite) || ::fstat(updated.handle(), &original) != 0 ||
            original.st_size != replacement.size() || updated.write(replacement) != replacement.size() || !updated.flush())
            return false;
        const timespec savedTimes[]{original.st_atimespec, original.st_mtimespec};
        struct stat edited {};
        if (::futimens(updated.handle(), savedTimes) != 0 || ::fstat(updated.handle(), &edited) != 0 ||
            edited.st_ino != original.st_ino || edited.st_size != original.st_size ||
            edited.st_mtimespec.tv_sec != original.st_mtimespec.tv_sec ||
            edited.st_mtimespec.tv_nsec != original.st_mtimespec.tv_nsec)
            return false;
        if (edited.st_ctimespec.tv_sec == original.st_ctimespec.tv_sec &&
            edited.st_ctimespec.tv_nsec == original.st_ctimespec.tv_nsec)
            unchangedFileStamp = true;
        return true;
    };
    if (!editInPlace("// changed while visible\n" + initial) || !source->showLocation(first, 3) || !at(first, 3) ||
        !source->toPlainText().startsWith(QStringLiteral("// changed while visible")))
        return fail("a new location reused stale source text after an in-place edit");
    const auto revision = source->document()->revision();
    if (!source->showLocation(first, 4) || !at(first, 4) || source->document()->revision() != revision)
        return fail("an unchanged file was redrawn while jumping between lines");
    if (!editInPlace("// altered while visible\n" + initial))
        return fail("could not edit the displayed file in place before restoring a saved line");
    back->trigger();
    if (!at(first, 0) || !source->toPlainText().startsWith(QStringLiteral("// altered while visible")))
        return fail("history reapplied a stale line after an in-place edit");
    if (!source->showLocation(first, 4) || !editInPlace("// revised while visible\n" + initial))
        return fail("could not edit the highlighted source before refreshing it");
    source->refreshCurrentFile();
    if (!at(first, 0) || !source->toPlainText().startsWith(QStringLiteral("// revised while visible")))
        return fail("refresh kept stale contents or a stale highlight after an in-place edit");
    if (unchangedFileStamp)
        std::puts("Verified in-place edits with unchanged inode, size, mtime and ctime");

    source->clearLocation();
    if (!save(second, initial) || !source->showLocation(second, 2) ||
        !source->showLocation(first, 2) || !source->showLocation(first, 4) || !QFile::remove(first))
        return fail("could not remove the displayed file after adding it to history");
    if (source->showLocation(first, 3) || !at(first, 4) ||
        !window.statusBar()->currentMessage().contains(first))
        return fail("a jump to a deleted current file did not report the error and preserve the display");
    back->trigger();
    if (!at(second, 2) || back->isEnabled() || !forward->isEnabled())
        return fail("same-file history did not skip an entry for the deleted displayed file");
    forward->trigger();
    if (!at(second, 2) || forward->isEnabled())
        return fail("forward history revisited a deleted source");

    source->clearLocation();
    QByteArray manyLines;
    for (int n = 1; n <= 105; ++n)
        manyLines += "// example " + QByteArray::number(n) + '\n';
    if (!save(first, manyLines))
        return fail("could not set up a bounded history");
    for (int n = 1; n <= 105; ++n)
        if (!source->showLocation(first, n))
            return fail("a same-file history jump failed");
    for (int n = 0; n < 99; ++n) {
        if (!back->isEnabled())
            return fail("source history dropped entries before its limit");
        back->trigger();
    }
    if (!at(first, 6) || back->isEnabled() || !forward->isEnabled())
        return fail("source history did not retain the last 100 locations");
    if (!window.openProject(project) || !source->currentFile().isEmpty() ||
        back->isEnabled() || forward->isEnabled())
        return fail("changing projects did not clear source navigation history");
    std::puts("Verified source history across diagnostic jumps, changed and missing files, and project switches");
    return 0;
}

int runSourceSearchTest(MainWindow& window) {
    QTemporaryDir directory;
    const auto first = directory.filePath(QStringLiteral("clocks.sv"));
    const auto second = directory.filePath(QStringLiteral("next.sv"));
    const auto save = [](const QString& file, const QByteArray& text) {
        QSaveFile output(file);
        return output.open(QIODevice::WriteOnly) && output.write(text) == text.size() && output.commit();
    };
    if (!directory.isValid() ||
        !save(first, "module clocks;\nwire [1:0] clk_data;\nwire [1:0] CLK_DATA;\n"
                     "wire result = clk_data[0]; // 时钟\nendmodule\n") ||
        !save(second, "module another; wire clk_data; endmodule\n"))
        return fail("could not write the source search fixtures");

    auto* source = window.sourceViewer();
    auto* action = window.findChild<QAction*>(QStringLiteral("findInSource"));
    auto* bar = window.findChild<QWidget*>(QStringLiteral("sourceSearch"));
    auto* query = window.findChild<QLineEdit*>(QStringLiteral("sourceSearchQuery"));
    auto* caseSensitive = window.findChild<QCheckBox*>(QStringLiteral("sourceSearchMatchCase"));
    auto* previous = window.findChild<QPushButton*>(QStringLiteral("sourceSearchPrevious"));
    auto* next = window.findChild<QPushButton*>(QStringLiteral("sourceSearchNext"));
    auto* status = window.findChild<QLabel*>(QStringLiteral("sourceSearchStatus"));
    auto* close = window.findChild<QToolButton*>(QStringLiteral("sourceSearchClose"));
    if (!action || !bar || !query || !caseSensitive || !previous || !next || !status || !close)
        return fail("the source search action or controls are missing");

    window.show();
    window.activateWindow();
    QApplication::processEvents();
    // Global shortcuts require an active window. Cocoa may leave another app in front.
    const bool receivesShortcuts = window.isActiveWindow();
    if (action->isEnabled() || !bar->isHidden() || action->shortcut() != QKeySequence(QKeySequence::Find))
        return fail("the find command was enabled without a file or has the wrong shortcut");
    if (!source->showLocation(first, 2) || !action->isEnabled())
        return fail("opening a source file did not enable Find in Source");
    const auto press = [](QWidget* widget, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(widget, &event);
    };
    source->setFocus();
    if (receivesShortcuts) {
        const auto shortcut = action->shortcut()[0];
        press(source, shortcut.key(), shortcut.keyboardModifiers());
    }
    else {
        action->trigger();
    }
    if (bar->isHidden() || window.focusWidget() != query || previous->isEnabled() || next->isEnabled())
        return fail("the find action did not focus an empty search bar");

    const auto matches = [source](int line, const QString& text) {
        const auto cursor = source->textCursor();
        return cursor.blockNumber() + 1 == line && cursor.selectedText() == text;
    };
    const auto word = QStringLiteral("clk_data");
    query->setText(word);
    press(query, Qt::Key_Return);
    if (!matches(2, word))
        return fail("Return did not find the first occurrence");
    next->click();
    if (!matches(3, QStringLiteral("CLK_DATA")))
        return fail("case-insensitive search did not find the uppercase occurrence");
    if (receivesShortcuts)
        press(query, Qt::Key_Return, Qt::ShiftModifier);
    else
        previous->click();
    if (!matches(2, word))
        return fail("Shift-Return did not search backwards");
    previous->click();
    if (!matches(4, word))
        return fail("previous did not wrap to the last occurrence");
    next->click();
    if (!matches(2, word))
        return fail("next did not wrap to the first occurrence");
    caseSensitive->setChecked(true);
    next->click();
    if (!matches(4, word) || source->highlightedLine() != 2)
        return fail("case-sensitive search did not skip uppercase or preserve the diagnostic line");

    const auto literal = QStringLiteral("clk_data[0]");
    query->setText(literal);
    next->click();
    if (!matches(4, literal))
        return fail("the search did not treat brackets literally");
    query->setText(QStringLiteral("时钟"));
    next->click();
    if (!matches(4, query->text()))
        return fail("the search did not find the Unicode comment");
    query->setText(QStringLiteral("absent"));
    next->click();
    if (status->text() != QStringLiteral("No matches") || !matches(4, QStringLiteral("时钟")))
        return fail("a missing match changed the current source selection");

    if (!source->showLocation(second, 1) || !status->text().isEmpty() || query->text() != QStringLiteral("absent"))
        return fail("switching source files did not reset the find status and keep the query");
    query->setText(word);
    next->click();
    if (!matches(1, word) || source->currentFile() != second)
        return fail("search did not use the newly displayed file");
    if (receivesShortcuts)
        press(query, Qt::Key_Escape);
    else
        close->click();
    if (!bar->isHidden() || window.focusWidget() != source || !matches(1, word))
        return fail("closing the search did not return focus to the matching source text");
    action->trigger();
    source->clearLocation();
    if (action->isEnabled() || !bar->isHidden())
        return fail("clearing the source left the search active");
    std::puts("Verified source search navigation, wrapping, literal matches and file changes");
    return 0;
}

int runWindowLayoutTest(MainWindow& window, const QString& file) {
    const bool checking = QFileInfo::exists(file);
    QSettings settings(file, QSettings::IniFormat);
    auto* paths = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    auto* messages = window.findChild<QDockWidget*>(QStringLiteral("messages"));
    auto* report = window.findChild<QDockWidget*>(QStringLiteral("report"));
    auto* toolbar = window.findChild<QToolBar*>(QStringLiteral("mainToolbar"));
    if (!paths || !messages || !report || !toolbar)
        return fail("the layout test could not find the dock panels or toolbar");
    window.show();
    const auto defaultArea = window.dockWidgetArea(paths);
    const auto defaultToolbarArea = window.toolBarArea(toolbar);
    const auto defaultSize = window.size();
    const auto hasDefaultPanels = [&] {
        return window.dockWidgetArea(paths) == defaultArea && !paths->isHidden() && !report->isFloating() &&
               window.tabifiedDockWidgets(paths).contains(messages) && window.toolBarArea(toolbar) == defaultToolbarArea;
    };
    window.restorePreferences(settings);

    if (checking && !settings.contains(QStringLiteral("selfTest/size"))) {
        if (!hasDefaultPanels() || window.size() != defaultSize)
            return fail("invalid saved layout changed the defaults");
        std::puts("Verified invalid layout falls back to defaults");
        return 0;
    }
    const auto sizeBeforeEvents = window.size();
    QApplication::processEvents();
    if (checking) {
        const auto expectedSize = settings.value(QStringLiteral("selfTest/size")).toSize();
        const auto expectedPosition = settings.value(QStringLiteral("selfTest/position")).toPoint();
        const auto available = window.screen()->availableGeometry();
        const bool fits = available.contains(QRect(expectedPosition, expectedSize));
        // Offscreen screens can be narrower than the main window's minimum width.
        const bool positionRestored = fits ? window.pos() == expectedPosition
                                          : available.intersects(window.frameGeometry());
        if (window.size() != expectedSize || !positionRestored) {
            std::fprintf(stderr, "Geometry after relaunch is %dx%d at %d,%d, expected %dx%d at %d,%d\n",
                         window.width(), window.height(), window.x(), window.y(),
                         expectedSize.width(), expectedSize.height(), expectedPosition.x(), expectedPosition.y());
            std::fprintf(stderr, "Before processing native events: %dx%d\n",
                         sizeBeforeEvents.width(), sizeBeforeEvents.height());
            return fail("relaunch did not restore the window geometry");
        }
        if (settings.value(QStringLiteral("selfTest/reset")).toBool()) {
            if (!hasDefaultPanels())
                return fail("relaunch did not keep the default panel layout");
            std::puts("Verified default panel layout persists across relaunch");
            return 0;
        }
        if (window.dockWidgetArea(paths) != Qt::RightDockWidgetArea || !paths->isHidden())
            return fail("relaunch did not restore the dock placement and hidden state");
        if (window.toolBarArea(toolbar) != Qt::BottomToolBarArea)
            return fail("relaunch did not restore the toolbar placement");
        std::puts("Verified saved layout is restored in a new process");

        auto* reset = window.findChild<QAction*>(QStringLiteral("restoreDefaultPanelLayout"));
        if (!reset)
            return fail("the default panel layout action is missing");
        report->setFloating(true);
        report->show();
        QApplication::processEvents();
        if (!report->isFloating())
            return fail("the report panel did not float before reset");
        const auto before = window.geometry();
        reset->trigger();
        QApplication::processEvents();
        if (!hasDefaultPanels() || window.geometry() != before)
            return fail("the reset did not restore default panels at the current window geometry");
        std::puts("Verified window layout reset restored the default panels");
    }
    else {
        window.addDockWidget(Qt::RightDockWidgetArea, paths);
        paths->hide();
        window.addToolBar(Qt::BottomToolBarArea, toolbar);
        const auto available = window.screen()->availableGeometry();
        window.resize(QSize(1120, 720).boundedTo(available.size() - QSize(80, 80)));
        window.move(available.topLeft() + QPoint(20, 20));
    }
    QApplication::processEvents();
    const auto savedSize = window.size();
    const auto savedPosition = window.pos();
    if (!checking && savedSize == defaultSize)
        return fail("the layout test did not change the window size");
    if (!window.close() || !QFileInfo::exists(file))
        return fail("closing the desktop did not persist its layout");
    settings.setValue(QStringLiteral("selfTest/size"), savedSize);
    settings.setValue(QStringLiteral("selfTest/position"), savedPosition);
    settings.setValue(QStringLiteral("selfTest/reset"), checking);
    settings.sync();
    if (!checking)
        std::puts("Verified closing saved the desktop layout");
    return 0;
}

int runRecentProjectsTest(MainWindow& window, const QString& file, const QString& project,
                          const QStringList& netlists) {
    QSettings settings(file, QSettings::NativeFormat);
    const auto phaseKey = QStringLiteral("selfTest/phase");
    const int phase = settings.value(phaseKey).toInt();
    const QDir directory(QFileInfo(file).absolutePath());
    const auto copy = [&directory](int number) {
        return directory.filePath(QStringLiteral("copy-%1.ocdc.json").arg(number));
    };
    const auto linked = directory.filePath(QStringLiteral("linked & recent.ocdc.json"));
    const auto linkedLabel = directory.filePath(QStringLiteral("linked && recent.ocdc.json"));
    const auto fsPath = [](const QString& path) { return opencdc::fromUtf8(path.toStdString()); };

    window.show();
    window.restorePreferences(settings);
    auto* recent = window.findChild<QMenu*>(QStringLiteral("recentProjects"));
    if (!recent)
        return fail("the Open Recent menu is missing");
    QApplication::processEvents();
    if (phase == 2) {
        if (recent->isEnabled() || !recent->isEmpty())
            return fail("cleared project history returned after relaunch");
        std::puts("Verified cleared project history stays empty after relaunch");
        return 0;
    }
    if (phase == 0) {
        if (recent->isEnabled() || !recent->isEmpty())
            return fail("the new project history was not empty");
        if (!window.openProject(QDir::current().relativeFilePath(project), netlists) ||
            !window.setProject(*window.project(), copy(0)))
            return fail("the initial import or native project save failed");
        for (int index = 1; index <= 10; ++index) {
            if (!window.saveProjectAs(copy(index)))
                return fail("could not save a project for the history limit");
        }
        const auto source = fsPath(copy(9));
        std::error_code linkError;
        std::filesystem::create_symlink(source, fsPath(linked), linkError);
        if (linkError || !window.openProject(linked) ||
            !window.openProject(project, netlists) || !window.openProject(linked))
            return fail("could not reopen the Gowin project and linked entry");
        QApplication::processEvents();
        const auto actions = recent->actions();
        if (!recent->isEnabled() || actions.size() != 12 || actions[0]->text() != linkedLabel ||
            actions[1]->text() != project || actions[2]->text() != copy(10) ||
            actions[9]->text() != copy(3) || !actions[10]->isSeparator())
            return fail("recent entries did not preserve order, uniqueness, spelling and the ten-project limit");
        settings.setValue(phaseKey, 1);
        settings.sync();
        std::puts("Verified successful project opens and saves populate a bounded recent menu");
        return settings.status() == QSettings::NoError ? 0 : fail("could not persist recent projects");
    }

    const auto actions = recent->actions();
    if (!recent->isEnabled() || actions.size() != 12 || actions[0]->text() != linkedLabel ||
        actions[1]->text() != project || actions[2]->text() != copy(10))
        return fail("relaunch did not restore the recent projects");
    if (!window.openProject(copy(10)))
        return fail("could not open the native project before testing a missing entry");
    QApplication::processEvents();
    auto* controller = window.controller();
    QEventLoop analysis;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &analysis, &QEventLoop::quit);
    QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &analysis, &QEventLoop::quit);
    const auto waitForFinish = [&] {
        if (!controller->isRunning())
            return false;
        timeout.start(15000);
        analysis.exec();
        timeout.stop();
        return !controller->isRunning();
    };
    const auto reopened = recent->actions();
    const auto before = window.messageTable()->model()->rowCount();
    reopened[1]->trigger();
    if (!waitForFinish() || !window.project() || window.project()->projectFile != fsPath(copy(10)) ||
        window.messageTable()->model()->rowCount() != before + 1 ||
        recent->actions().first()->text() != copy(10))
        return fail("opening a missing entry did not preserve the current project and order");

    bool started = false;
    QObject::connect(controller, &opencdc::gui::AnalysisController::started, &analysis, [&] {
        started = !recent->isEnabled();
    });
    recent->actions()[2]->trigger();
    if (recent->isEnabled() || !waitForFinish() || !started)
        return fail("selecting a recent project did not start analysis with the menu disabled");
    const auto result = window.lastResult();
    if (!result || !result->cdc || result->hasErrors() || result->project.importedFrom != fsPath(project))
        return fail("the reopened Gowin project did not analyze successfully");
    const auto sourceDir = fsPath(QFileInfo(project).absolutePath());
    for (const auto& netlist : netlists) {
        const auto expected = sourceDir / fsPath(netlist);
        if (std::find(result->project.sources.begin(), result->project.sources.end(), expected) ==
            result->project.sources.end())
            return fail("the reopened project omitted a selected Gowin netlist");
    }
    QApplication::processEvents();
    if (!recent->isEnabled() || recent->actions().first()->text() != project)
        return fail("the completed recent project did not move to the top");
    auto* clear = recent->findChild<QAction*>(QStringLiteral("clearRecentProjects"));
    if (!clear)
        return fail("the Clear Recent Projects action is missing");
    clear->trigger();
    QApplication::processEvents();
    if (recent->isEnabled() || !recent->isEmpty() || window.lastResult() != result)
        return fail("clearing recent projects disturbed the active analysis");
    settings.setValue(phaseKey, 2);
    settings.sync();
    std::puts("Verified relaunch restores recent projects and the selected Gowin netlists");
    return settings.status() == QSettings::NoError ? 0 : fail("could not clear recent projects");
}

int runCloseAnalysisTest(MainWindow& window, const QString& project) {
    if (!window.openProject(project))
        return fail("close test project could not be loaded");
    auto* controller = window.controller();
    auto* quit = window.findChild<QAction*>(QStringLiteral("quitApplication"));
    auto* cancel = window.findChild<QAction*>(QStringLiteral("cancelAnalysis"));
    if (!quit || !cancel)
        return fail("close test actions are missing");

    QApplication::setQuitOnLastWindowClosed(false);
    window.show();
    if (!window.close() || window.isVisible())
        return fail("an idle window failed to close immediately");
    window.show();
    QApplication::setQuitOnLastWindowClosed(true);
    const QTemporaryDir layoutDirectory;
    if (!layoutDirectory.isValid())
        return fail("could not prepare a layout file for the close test");
    QSettings layout(layoutDirectory.filePath(QStringLiteral("layout.ini")), QSettings::IniFormat);
    window.restorePreferences(layout);

    // Keep the analysis queued while the GUI handles close and a later event.
    auto* pool = QThreadPool::globalInstance();
    const int previousThreadCount = pool->maxThreadCount();
    pool->setMaxThreadCount(1);
    const auto gate = std::make_shared<QSemaphore>();
    pool->start([gate] { gate->acquire(); });
    bool processedWhileClosing = false;
    bool finished = false;
    QObject observation;
    const auto stop = [](const char* reason) { QApplication::exit(fail(reason)); };
    QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &observation,
                     [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
        if (!processedWhileClosing || !result || !result->wasCancelled() || controller->isRunning() ||
            window.isVisible() || window.lastResult())
            return stop("the application did not close after analysis cancellation completed");
        finished = true;
    });
    QTimer::singleShot(0, &observation, [&] {
        window.runAnalysis();
        if (!controller->isRunning() || !cancel->isEnabled())
            return stop("the close test did not start an analysis");
        quit->trigger();
        if (!window.isVisible() || !controller->isRunning())
            return stop("Quit hid the window while analysis was still running");
        if (window.close() || cancel->isEnabled())
            return stop("repeated close did not wait for the same cancellation");
        QApplication::quit();
        QTimer::singleShot(0, &observation, [&] {
            if (!window.isVisible() || !controller->isRunning())
                return stop("the window closed before the queued analysis could stop");
            if (QFileInfo::exists(layout.fileName()))
                return stop("the layout was saved before the close was accepted");
            processedWhileClosing = true;
            gate->release();
        });
    });
    QTimer::singleShot(20000, &observation, [&] { stop("analysis close test timed out"); });
    const int rc = QApplication::exec();
    gate->release();
    pool->setMaxThreadCount(previousThreadCount);
    if (rc != 0)
        return rc;
    if (!finished)
        return fail("the event loop exited before analysis cancellation completed");
    if (!layout.contains(QStringLiteral("mainWindow/state")))
        return fail("closing after analysis did not save the desktop layout");
    std::puts("Verified close waits asynchronously for a running analysis to stop");
    return 0;
}

int runManifestRefreshTest(MainWindow& window, const QString& project) {
    namespace fs = std::filesystem;
    namespace engine = opencdc::engine;
    const QTemporaryDir dir;
    const auto selected = dir.filePath(QStringLiteral("selected.ocdc.json"));
    const auto original = dir.filePath(QStringLiteral("board.ocdc.json"));
    const auto redirected = dir.filePath(QStringLiteral("redirected.ocdc.json"));
    const auto path = [](const QString& file) { return opencdc::fromUtf8(file.toStdString()); };
    const auto link = [&](const QString& target) {
        std::error_code error;
        fs::remove(path(selected), error);
        fs::create_symlink(path(target).filename(), path(selected), error);
        return !error;
    };
    if (!dir.isValid() || !window.openProject(project) || !window.saveProjectAs(original) ||
        !link(original) || !window.openProject(selected))
        return fail("could not prepare the linked manifest fixture");
    auto changed = *window.project();
    changed.name += " externally updated";
    const auto waiverFile = path(dir.filePath(QStringLiteral("external-waivers.json")));
    changed.waivers.push_back(waiverFile);
    opencdc::cdc::WaiverRecord waiver;
    waiver.id = "W-ExternalManifest";
    waiver.rule = "CDC-TEST-UNMATCHED";
    waiver.reason = "added through an external manifest edit";
    if (!engine::appendWaiver(waiverFile, waiver, {}).empty())
        return fail("could not prepare the external waiver file");

    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* status = window.findChild<QToolButton*>(QStringLiteral("strictCdcStatus"));
    if (!run || !status)
        return fail("could not find the desktop Run action");
    auto* controller = window.controller();
    enum class Stage { Initial, Unchanged, Changed, Updated, Retargeted, Redirected, Invalid, Restored };
    Stage stage = Stage::Initial;
    opencdc::gui::AnalysisController::ResultPtr published;
    QObject observation;
    QObject::connect(controller, &opencdc::gui::AnalysisController::started, &observation, [&] {
        if (stage == Stage::Unchanged || stage == Stage::Changed || stage == Stage::Retargeted)
            controller->cancel();
    });
    const auto updated = [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
        return !result->wasCancelled() && result->cdc && window.lastResult() == result &&
               result->project.name == changed.name &&
               std::ranges::find(result->cdc->waivers, waiver.id, &opencdc::cdc::WaiverRecord::id) !=
                   result->cdc->waivers.end();
    };
    QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &observation,
                     [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
        const auto stop = [](const char* reason) { QApplication::exit(fail(reason)); };
        if (!run->isEnabled() || (!result && stage != Stage::Invalid))
            return stop("analysis did not return to idle");
        switch (stage) {
            case Stage::Initial:
                if (result->wasCancelled() || !result->cdc || window.lastResult() != result)
                    return stop("could not publish the original project's result");
                published = result;
                stage = Stage::Unchanged;
                break;
            case Stage::Unchanged:
                if (!result->wasCancelled() || window.lastResult() != published || status->isHidden())
                    return stop("an unchanged manifest did not retain results after cancellation");
                if (engine::saveProjectFile(changed, path(original)))
                    return stop("could not replace the on-disk project");
                stage = Stage::Changed;
                break;
            case Stage::Changed:
                if (!result->wasCancelled() || window.project()->name != changed.name ||
                    window.lastResult() || !status->isHidden())
                    return stop("Run used the old manifest after an external save");
                stage = Stage::Updated;
                break;
            case Stage::Updated:
                if (!updated(result) || !QFile::copy(original, redirected) || !link(redirected))
                    return stop("Run did not analyze the updated manifest or could not redirect its link");
                stage = Stage::Retargeted;
                break;
            case Stage::Retargeted:
                if (!result->wasCancelled() || window.lastResult() || !status->isHidden() ||
                    !window.project()->manifestRevision ||
                    window.project()->manifestRevision->target != fs::canonical(path(redirected)))
                    return stop("Run did not refresh an identical manifest after its link moved");
                stage = Stage::Redirected;
                break;
            case Stage::Redirected: {
                if (!updated(result))
                    return stop("Run did not publish the redirected manifest's results");
                QSaveFile invalid(redirected);
                if (!invalid.open(QIODevice::WriteOnly) || invalid.write("{") != 1 || !invalid.commit())
                    return stop("could not invalidate the manifest on disk");
                stage = Stage::Invalid;
                break;
            }
            case Stage::Invalid: {
                const auto* messages = window.messageTable()->model();
                if (result || controller->isRunning() || window.lastResult() || !status->isHidden() ||
                    messages->rowCount() != 1 || messages->index(0, 1).data().toString() != QStringLiteral("PRJ-PARSE") ||
                    window.exportHtmlReport(dir.filePath(QStringLiteral("obsolete.html"))).isEmpty())
                    return stop("Run accepted an invalid current manifest or exposed an obsolete result");
                if (engine::saveProjectFile(changed, path(redirected)))
                    return stop("could not restore the manifest");
                stage = Stage::Restored;
                break;
            }
            case Stage::Restored:
                if (!updated(result))
                    return stop("Run did not analyze the repaired manifest");
                std::puts("Verified Run refreshes changed manifests and rejects invalid ones");
                QApplication::exit(0);
                return;
        }
        QTimer::singleShot(0, &observation, [run] { run->trigger(); });
    });
    QTimer::singleShot(0, &observation, [run] { run->trigger(); });
    QTimer::singleShot(20000, &observation, [] { QApplication::exit(fail("manifest refresh test timed out")); });
    return QApplication::exec();
}

opencdc::gui::AnalysisController::ResultPtr runDesktopAnalysis(MainWindow& window, QAction& run, bool cancel, int timeoutMs) {
    auto* controller = window.controller();
    QEventLoop loop;
    opencdc::gui::AnalysisController::ResultPtr result;
    if (cancel)
        QObject::connect(controller, &opencdc::gui::AnalysisController::started, &loop,
                         [controller] { controller->cancel(); });
    QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &loop, [&](auto current) {
        result = std::move(current);
        loop.quit();
    });
    run.trigger();
    if (controller->isRunning()) {
        QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return result;
}

int runClockRelationSourceTest(MainWindow& window, const QString& project, const QString& screenshot) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* clocks = window.clockView();
    auto* evidence = clocks->findChild<QTextBrowser*>(QStringLiteral("clockRelationEvidence"));
    auto* swap = clocks->findChild<QToolButton*>(QStringLiteral("swapRelationClocks"));
    auto* clockDock = window.findChild<QDockWidget*>(QStringLiteral("clockDomains"));
    if (!run || !evidence || !swap || !clockDock || !window.openProject(project))
        return fail("could not prepare clock relation source navigation");
    window.show();
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->clocks || result->project.constraints.size() != 1)
        return fail("the relation source fixture did not produce clock analysis");
    const auto a = result->clocks->find("A");
    const auto b = result->clocks->find("B");
    if (!a || !b)
        return fail("the fixture did not resolve both clocks");

    const auto source = QString::fromStdString(opencdc::toUtf8(result->project.constraints.front()));
    QFile constraint(source);
    if (!constraint.open(QIODevice::ReadOnly))
        return fail("could not read the original constraint fixture");
    const auto lines = constraint.readAll().split('\n');
    const auto lineOf = [&](QByteArrayView command) {
        const auto row = std::ranges::find_if(lines, [&](const auto& line) { return line.startsWith(command); });
        return row == lines.end() ? 0 : static_cast<int>(row - lines.begin()) + 1;
    };
    const int exceptionLine = lineOf("set_false_path ");
    const int masterLine = lineOf("create_generated_clock ");
    if (!exceptionLine || !masterLine || exceptionLine == masterLine)
        return fail("the fixture needs separate exception and generated-clock declarations");

    const auto linksFromEvidence = [&] {
        QList<QUrl> links;
        for (auto block = evidence->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QUrl link(it.fragment().charFormat().anchorHref());
                if (link.scheme() == QStringLiteral("opencdc-relation-source"))
                    links.append(link);
            }
        return links;
    };
    clockDock->show();
    clockDock->raise();
    clocks->showClockRelation({*a, *b});
    const auto forward = linksFromEvidence();
    if (forward.size() != 2 || !evidence->toPlainText().contains(QStringLiteral("A → B: asynchronous")) ||
        !evidence->toPlainText().contains(QStringLiteral("B → A: synchronous")))
        return fail("the directional relation did not display both source links");
    const auto* viewer = window.sourceViewer();
    const auto atLine = [&](int line) { return viewer->currentFile() == source && viewer->highlightedLine() == line; };
    emit evidence->anchorClicked(forward.front());
    if (!atLine(exceptionLine))
        return fail("the asynchronous relation did not open its false path declaration");
    swap->click();
    const auto backward = linksFromEvidence();
    if (backward.size() != 2 || forward.front() == backward.front())
        return fail("swapping directions did not publish new source links");
    emit evidence->anchorClicked(forward.front());
    if (!atLine(exceptionLine))
        return fail("a source link from the previous selection redirected the viewer");
    emit evidence->anchorClicked(backward.front());
    if (!atLine(masterLine))
        return fail("the reverse relation did not open the generated clock definition");
    emit evidence->anchorClicked(backward.back());
    if (!atLine(exceptionLine))
        return fail("the second link lost the forward direction's exception after swapping");

    if (!screenshot.isEmpty()) {
        clocks->showClockRelation({*a, *b});
        window.resize(1280, 830);
        QApplication::processEvents();
        if (!window.grab().save(screenshot))
            return fail("could not save the relation source navigation preview");
    }
    std::puts("Verified clock relation source links open the exact declarations in both directions");
    return 0;
}

int runMessageSearchTest(MainWindow& window, const QString& project) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("messages"));
    auto* search = window.findChild<QLineEdit*>(QStringLiteral("searchMessages"));
    auto* severity = window.findChild<QComboBox*>(QStringLiteral("messageSeverity"));
    auto* back = window.findChild<QToolButton*>(QStringLiteral("clearMessageFilter"));
    auto* openSource = window.findChild<QToolButton*>(QStringLiteral("openMessageSource"));
    if (!search || !severity || !run || !report || !dock || !back || !openSource || !window.openProject(project))
        return fail("could not prepare the desktop Messages search");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || result->diagnostics.size() != 3)
        return fail("the fixture did not produce three diagnostics");
    auto* table = window.messageTable();
    const auto* model = table->model();
    const auto code = [model](int row) { return model->index(row, 1).data().toString(); };
    search->setText(QStringLiteral("  con-unmatched  "));
    if (model->rowCount() != 1 || code(0) != QStringLiteral("CON-UNMATCHED"))
        return fail("case-insensitive code search did not select the constraint diagnostic");
    const auto info = severity->findData(static_cast<int>(opencdc::Severity::Info));
    const auto warning = severity->findData(static_cast<int>(opencdc::Severity::Warning));
    if (info < 0 || warning < 0)
        return fail("Messages severity choices are missing");
    table->setCurrentIndex(model->index(0, 2));
    severity->setCurrentIndex(info);
    if (model->rowCount() != 0 || table->currentIndex().isValid() || openSource->isEnabled())
        return fail("an empty search left a hidden diagnostic available for source navigation");
    severity->setCurrentIndex(warning);
    table->setCurrentIndex(model->index(0, 2));
    openSource->click();
    const auto& location = result->diagnostics.front().location;
    if (window.sourceViewer()->currentFile() != QString::fromStdString(location.file) ||
        window.sourceViewer()->highlightedLine() != static_cast<int>(location.line))
        return fail("the filtered diagnostic did not navigate to the original constraint");

    const QUrl warningLink(QStringLiteral("opencdc-blocker:analysis-warnings"));
    if (!report->toHtml().contains(warningLink.toString()))
        return fail("the fixture did not expose its Strict CDC warning blocker");
    dock->hide();
    emit report->anchorClicked(warningLink);
    if (dock->isHidden() || !search->isHidden() || !severity->isHidden() || back->isHidden() ||
        model->rowCount() != 2 || code(1) != QStringLiteral("CDC-OUTPUT-CLOCK"))
        return fail("the warning blocker did not override the manual search");
    table->setCurrentIndex(model->index(1, 0));
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-blocker:unmatched-constraints")));
    back->click();
    if (search->isHidden() || severity->isHidden() || !back->isHidden() || severity->currentIndex() != warning ||
        search->text() != QStringLiteral("  con-unmatched  ") || model->rowCount() != 1 ||
        table->currentIndex() != model->index(0, 2) || !openSource->isEnabled())
        return fail("returning from successive blockers did not restore the manual search and selection");

    emit report->anchorClicked(warningLink);
    const auto refreshed = runDesktopAnalysis(window, *run);
    if (!refreshed || refreshed == result || !back->isHidden() || search->isHidden() || model->rowCount() != 1 ||
        code(0) != QStringLiteral("CON-UNMATCHED") || table->currentIndex().isValid() || openSource->isEnabled())
        return fail("rerunning did not preserve the manual search and clear the obsolete selection");
    search->setText(QStringLiteral("no-diagnostic-matches-this"));
    if (window.openProject(project + QStringLiteral(".missing")) || model->rowCount() != 4 ||
        table->currentIndex().row() != 3 || code(3) != QStringLiteral("PRJ-OPEN"))
        return fail("a failed project open was hidden by the previous search");
    if (!window.openProject(project) || !search->text().isEmpty() || severity->currentIndex() != 0 ||
        model->rowCount() != 0 || openSource->isEnabled())
        return fail("activating a project retained filters or diagnostics from the previous project");
    std::puts("Verified desktop Messages search, Strict CDC scope, and source navigation");
    return 0;
}

int runMessageSearchScaleTest(MainWindow& window, const QString& project) {
    using namespace opencdc;
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* search = window.findChild<QLineEdit*>(QStringLiteral("searchMessages"));
    if (!run || !search || !window.openProject(project))
        return fail("could not open the diagnostic search benchmark fixture");
    const auto result = runDesktopAnalysis(window, *run, false, 60000);
    if (!result || !result->clocks || result->clocks->clocks.size() < 100 || result->diagnostics.empty())
        return fail("the diagnostic search benchmark needs at least 100 clocks and analysis messages");
    auto* table = window.messageTable();
    const auto* model = qobject_cast<const gui::MessageModel*>(table->model());
    if (!model)
        return fail("the Messages view has no diagnostics model");

    const auto lastClock = result->clocks->clocks.size() - 1;
    const auto query = [](std::size_t suffix) { return QStringLiteral("CLK_%1").arg(suffix); };
    const auto broad = query(lastClock / 100);
    const auto narrow = query(lastClock);
    const auto missing = narrow + QStringLiteral(" no_matching_signal");
    const auto selected = std::ranges::find_if(result->diagnostics, [&](const auto& d) {
        return QString::fromStdString(d.message).contains(narrow, Qt::CaseInsensitive);
    });
    if (selected == result->diagnostics.end())
        return fail("no diagnostic contains the final clock name");
    const auto sourceRow = static_cast<int>(selected - result->diagnostics.begin());
    const auto verify = [&](const QString& needle) {
        const auto contains = [&](const std::string& value) {
            return QString::fromStdString(value).contains(needle, Qt::CaseInsensitive);
        };
        int row = 0;
        for (std::size_t i = 0; i < result->diagnostics.size(); ++i) {
            const auto& d = result->diagnostics[i];
            if (contains(d.code) || contains(d.message) || std::ranges::any_of(d.notes, contains) ||
                contains(d.location.file)) {
                if (model->sourceRow(row++) != static_cast<int>(i))
                    return false;
            }
        }
        return model->rowCount() == row;
    };
    QElapsedTimer timer;
    qint64 elapsed = 0;
    for (int trial = 0; trial < 3; ++trial) {
        search->setText(broad);
        if (!verify(broad))
            return fail("broadening the diagnostic query did not restore all matching rows");
        table->setCurrentIndex(model->indexForSourceRow(sourceRow, 2));
        for (const auto& needle : {query(lastClock / 10), narrow, missing}) {
            timer.start();
            search->setText(needle);
            elapsed += timer.nsecsElapsed();
            const auto currentSource = model->sourceRow(table->currentIndex().row());
            if (!verify(needle) || currentSource != (needle == missing ? -1 : sourceRow))
                return fail("refining the diagnostic query changed Qt's matches or source row order");
        }
    }
    search->setText({});
    if (model->rowCount() != static_cast<int>(result->diagnostics.size()))
        return fail("clearing the diagnostic query did not restore all source rows");
    std::printf("Message search: %zu diagnostics, 9 refinements in %lld us\n",
                result->diagnostics.size(), static_cast<long long>(elapsed / 1000));
    return 0;
}

int runOutputBlockerReviewTest(MainWindow& window, const QString& project) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("outputPorts"));
    if (!run || !report || !dock || !window.openProject(project))
        return fail("could not prepare the output blocker review fixture");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || result->cdc->outputs.size() != 2)
        return fail("the fixture did not produce two output crossings");
    const QUrl link(QStringLiteral("opencdc-blocker:output-crossings"));
    const auto acceptance = opencdc::engine::evaluateAcceptance(*result);
    const auto blocker = std::ranges::find(acceptance.blockers, std::string_view("output-crossings"),
                                           &opencdc::engine::AcceptanceFinding::code);
    if (blocker == acceptance.blockers.end() || !blocker->matchesOutput || blocker->count != 1 ||
        !report->toHtml().contains(link.toString()))
        return fail("the report did not expose the expected output blocker");

    auto* view = window.outputView();
    auto* filter = view->waiverFilter();
    auto* table = view->table();
    const auto waived = QStringLiteral("waived");
    filter->setCurrentIndex(filter->findData(waived));
    const auto original = view->currentOutput();
    if (!original || view->visibleRows() != 1 || result->cdc->outputs[*original].waiver != "W-LED" ||
        view->waiveButton()->isEnabled())
        return fail("the fixture did not establish a waived output selection");
    dock->hide();
    emit report->anchorClicked(link);
    if (filter->currentData().toString() != waived)
        return fail("the Strict CDC output link replaced the current waiver filter");

    auto* back = view->findChild<QPushButton*>(QStringLiteral("backToOutputFilters"));
    const auto current = view->currentOutput();
    if (!back || back->isHidden() || !filter->isHidden() || dock->isHidden() || !current ||
        view->visibleRows() != static_cast<int>(blocker->count) ||
        !blocker->matchesOutput(result->cdc->outputs[*current]) || !view->waiveButton()->isEnabled())
        return fail("the temporary scope did not show the matching output and its waiver action");
    const auto& loc = result->cdc->outputs[*current].loc;
    emit table->doubleClicked(table->currentIndex());
    if (loc.file.empty() || window.sourceViewer()->currentFile() != QString::fromStdString(loc.file) ||
        window.sourceViewer()->highlightedLine() != static_cast<int>(loc.line))
        return fail("the scoped output did not open its constraint source");
    emit report->anchorClicked(link);
    back->click();
    if (view->currentOutput() != original || view->visibleRows() != 1 ||
        filter->currentData().toString() != waived || filter->isHidden() || !back->isHidden() ||
        view->waiveButton()->isEnabled())
        return fail("the return action did not restore the waived output and its filter");

    table->setCurrentIndex({});
    emit report->anchorClicked(link);
    back->click();
    if (view->currentOutput() || view->waiveButton()->isEnabled() || view->visibleRows() != 1)
        return fail("returning from a scope with no previous selection enabled a stale output");
    table->setCurrentIndex(table->model()->index(0, 0));
    emit report->anchorClicked(link);
    const auto rerun = runDesktopAnalysis(window, *run);
    if (!rerun || rerun == result || !back->isHidden() || view->currentOutput() != original ||
        filter->currentData().toString() != waived || view->waiveButton()->isEnabled())
        return fail("a rerun did not restore the original verified output selection");

    if (!window.openProject(project))
        return fail("could not reopen the output blocker fixture");
    dock->hide();
    emit report->anchorClicked(link);
    if (!dock->isHidden() || !back->isHidden() || view->currentOutput())
        return fail("a stale output blocker link reopened cleared results");
    std::puts("Verified Strict CDC output scope, constraint navigation and filter restoration");
    return 0;
}

int runRuleReportReviewTest(MainWindow& window, const QString& project) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("ruleViolations"));
    if (!run || !report || !dock || !window.openProject(project))
        return fail("could not prepare the rule report fixture");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc)
        return fail("the rule report fixture did not analyze");

    const auto linkFor = [&](const QString& rule) {
        for (auto block = report->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto fragment = it.fragment();
                const QUrl url(fragment.charFormat().anchorHref());
                if (url.scheme() == QStringLiteral("opencdc-rule") && url.path() == rule)
                    return std::pair{url, fragment.text().toInt()};
            }
        return std::pair{QUrl{}, 0};
    };
    const auto waivedRule = QStringLiteral("CDC-005");
    const auto openRule = QStringLiteral("CDC-006");
    const auto savedRule = QStringLiteral("CDC-004");
    const auto [waivedLink, waivedCount] = linkFor(waivedRule);
    const auto [openLink, openCount] = linkFor(openRule);
    if (waivedLink.isEmpty() || openLink.isEmpty())
        return fail("the report rule counts are missing navigation links");
    if (waivedCount != 2 || openCount != 1)
        return fail("the fixture did not show the expected rule counts");

    auto* violations = window.violationView();
    auto* table = violations->table();
    auto* ruleFilter = violations->ruleFilter();
    auto* waiverFilter = violations->waiverFilter();
    auto* back = violations->findChild<QPushButton*>(QStringLiteral("backToRuleFilters"));
    if (!back)
        return fail("the rule review return control is missing");
    const auto savedWaiver = QStringLiteral("open");
    ruleFilter->setCurrentIndex(ruleFilter->findData(savedRule));
    waiverFilter->setCurrentIndex(waiverFilter->findData(savedWaiver));
    const int savedRows = violations->visibleRows();
    table->setCurrentIndex(table->model()->index(savedRows - 1, 0));
    const auto savedHit = violations->currentHit();
    const bool savedWaiveEnabled = violations->waiveButton()->isEnabled();
    if (!savedHit || savedRows != 2)
        return fail("could not establish the original rule filters and selection");
    const auto scopesOnly = [&](const QString& rule, int count) {
        if (violations->visibleRows() != count || back->isHidden() || !ruleFilter->isHidden() ||
            ruleFilter->currentData().toString() != savedRule || waiverFilter->currentData().toString() != savedWaiver)
            return false;
        for (int row = 0; row < count; ++row)
            if (table->model()->index(row, 0).data().toString() != rule)
                return false;
        return true;
    };
    dock->hide();
    emit report->anchorClicked(QUrl(QStringLiteral("opencdc-rule:CDC-001")));
    if (!dock->isHidden() || !back->isHidden())
        return fail("a rule with no hits opened a review");

    emit report->anchorClicked(waivedLink);
    if (dock->isHidden() || !scopesOnly(waivedRule, waivedCount) || !violations->currentHit() ||
        violations->waiveButton()->isEnabled() || violations->waiveExceptionButton()->isEnabled())
        return fail("rule navigation lost waived hits or offered edits for an already waived hit");
    emit report->anchorClicked(openLink);
    const auto selected = violations->currentHit();
    if (!scopesOnly(openRule, openCount) || !selected)
        return fail("switching rule links did not review the new rule");
    emit table->doubleClicked(table->currentIndex());
    if (window.pathView()->currentPath() != selected->first || window.schematicView()->currentPath() != selected->first)
        return fail("the reviewed rule hit did not open its path and schematic");
    back->click();
    if (violations->visibleRows() != savedRows || violations->currentHit() != savedHit || !back->isHidden() ||
        ruleFilter->isHidden() || violations->waiveButton()->isEnabled() != savedWaiveEnabled)
        return fail("returning did not restore the previous rule filters and hit");

    table->setCurrentIndex({});
    emit report->anchorClicked(waivedLink);
    back->click();
    if (violations->currentHit() || violations->waiveButton()->isEnabled() || violations->visibleRows() != savedRows)
        return fail("returning from report review invented a previous selection");
    table->setCurrentIndex(table->model()->index(savedRows - 1, 0));
    emit report->anchorClicked(waivedLink);
    const auto rerun = runDesktopAnalysis(window, *run);
    if (!rerun || rerun == result || !back->isHidden() || violations->currentHit() != savedHit ||
        violations->visibleRows() != savedRows)
        return fail("rerunning from report review did not restore the verified original rule hit");

    if (!window.openProject(project))
        return fail("could not reopen the rule report fixture");
    dock->hide();
    emit report->anchorClicked(openLink);
    if (!dock->isHidden() || !back->isHidden() || violations->currentHit())
        return fail("a stale rule link reopened results after a project switch");
    std::puts("Verified rule report links, waived hits, path review and filter restoration");
    return 0;
}

int runReviewFilterTest(MainWindow& window, const QString& project) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run || !window.openProject(project))
        return fail("could not open the review filter fixture");
    const auto result = runDesktopAnalysis(window, *run, false, 60000);
    if (!result || !result->cdc || result->cdc->paths.empty())
        return fail("the review filter fixture did not produce paths");

    auto* paths = window.pathView();
    auto* violations = window.violationView();
    auto* pathClock = paths->findChild<QComboBox*>(QStringLiteral("pathClockFilter"));
    auto* hitClock = violations->findChild<QComboBox*>(QStringLiteral("violationClockFilter"));
    if (!pathClock || !hitClock || pathClock->count() < 3 || hitClock->count() != pathClock->count())
        return fail("the review filter fixture needs two named clocks");
    const auto& allPaths = result->cdc->paths;
    const auto baseClock = [](const std::string& name) {
        const auto text = QString::fromStdString(name);
        const auto suffix = text.indexOf(QStringLiteral(" ("));
        return suffix < 0 ? text : text.left(suffix);
    };
    for (int i : {1, pathClock->count() - 1}) {
        const auto clock = pathClock->itemData(i).toString();
        const auto hitIndex = hitClock->findData(clock);
        if (hitIndex < 1)
            return fail("the path and rule clock filters disagree");
        pathClock->setCurrentIndex(i);
        hitClock->setCurrentIndex(hitIndex);
        int expectedPaths = 0;
        int expectedHits = 0;
        for (const auto& path : allPaths)
            if (baseClock(path.srcClockName) == clock || baseClock(path.dstClockName) == clock) {
                ++expectedPaths;
                expectedHits += static_cast<int>(path.hits.size());
            }
        if (paths->visibleRows() != expectedPaths || violations->visibleRows() != expectedHits)
            return fail("clock filtering no longer agrees with the Qt text comparison");
    }
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 12; ++i) {
        const int index = i % 2 == 0 ? 1 : pathClock->count() - 1;
        pathClock->setCurrentIndex(index);
        hitClock->setCurrentIndex(hitClock->findData(pathClock->itemData(index)));
    }
    const auto clockTime = timer.nsecsElapsed() / 1000;
    pathClock->setCurrentIndex(0);
    hitClock->setCurrentIndex(0);
    timer.restart();
    for (int i = 0; i < 12; ++i)
        paths->setTextFilter(QStringLiteral("OPENCDC_REVIEW_FILTER_ABSENT_%1").arg(i));
    const auto textTime = timer.nsecsElapsed() / 1000;
    if (paths->visibleRows() != 0 || paths->currentPath())
        return fail("an unmatched search retained a path");
    const auto hits = violations->visibleRows();

    const auto orderedPaths = [](const opencdc::gui::CdcPathView& view, int column, Qt::SortOrder order,
                                 QCryptographicHash* identities = nullptr) {
        const auto* model = view.table()->model();
        const bool numeric = column == 0 || column == 7;
        QString previous;
        std::vector<bool> seen(static_cast<std::size_t>(model->rowCount()));
        for (int row = 0; row < model->rowCount(); ++row) {
            const auto key = model->index(row, column).data().toString();
            if (row != 0) {
                const auto comparison = numeric ? previous.toULongLong() <=> key.toULongLong()
                                                : QString::compare(previous, key) <=> 0;
                if (order == Qt::AscendingOrder ? comparison > 0 : comparison < 0)
                    return false;
            }
            const auto id = model->index(row, 0).data(Qt::UserRole).toULongLong();
            if (identities) {
                if (id >= seen.size() || seen[id])
                    return false;
                seen[id] = true;
                identities->addData(QByteArrayView(reinterpret_cast<const char*>(&id), sizeof(id)));
            }
            previous = key;
        }
        return true;
    };
    const auto checkText = [](opencdc::gui::CdcPathView& view, const auto& candidates, const QString& query) {
        const auto needle = query.trimmed();
        const auto contains = [&](const std::string& value) {
            return QString::fromStdString(value).contains(needle, Qt::CaseInsensitive);
        };
        std::vector<std::size_t> expected;
        for (const auto& path : candidates)
            if (contains(path.srcName) || contains(path.dstName) || contains(path.crossingSignal))
                expected.push_back(path.id);
        view.setTextFilter(query);
        const auto* model = view.table()->model();
        if (static_cast<std::size_t>(model->rowCount()) != expected.size())
            return false;
        for (int row = 0; row < model->rowCount(); ++row)
            if (model->index(row, 0).data(Qt::UserRole).toULongLong() != expected[static_cast<std::size_t>(row)])
                return false;
        return true;
    };
    if (!checkText(*paths, allPaths, u' ' + QString::fromStdString(allPaths.back().dstName).toUpper() + u' '))
        return fail("a real destination search no longer agrees with Qt");

    opencdc::gui::CdcPathView textView;
    auto unicodeResult = std::make_shared<opencdc::engine::AnalysisResult>();
    auto cdc = std::make_shared<opencdc::cdc::CdcResult>();
    cdc->paths.resize(7);
    cdc->paths[0].srcName = "top.ascii.Kelvin";
    cdc->paths[1].dstName = "top.Årdal.Kelvin";
    cdc->paths[2].crossingSignal = "信号_Σ";
    cdc->paths[3].srcName = "top.\xf0\x90\x80\x80";
    cdc->paths[4].srcName = "top.\xee\x80\x80";
    cdc->paths[5].srcName = "top.\xff";
    cdc->paths[6].srcName = cdc->paths[0].srcName;
    for (std::size_t i = 0; i < cdc->paths.size(); ++i) {
        cdc->paths[i].id = i;
        cdc->paths[i].width = i % 2 == 0 ? 10 : 2;
    }
    unicodeResult->cdc = cdc;
    textView.setResult(std::move(unicodeResult));
    for (const auto& query : {QStringLiteral(" kelviN "), QStringLiteral("ÅRDAL"), QStringLiteral("KELVIN"),
                              QStringLiteral("信号_σ"), QStringLiteral("missing"), QString{}})
        if (!checkText(textView, cdc->paths, query))
            return fail("the review filter changed Qt's UTF-8 name matching");

    for (const int column : {4, 7, 0}) {
        for (const auto order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
            textView.table()->sortByColumn(column, order);
            if (!orderedPaths(textView, column, order))
                return fail("the path sort disagreed with Qt's decoded text order or numeric order");
        }
    }
    textView.table()->sortByColumn(4, Qt::AscendingOrder);
    textView.setTextFilter(QStringLiteral("Kelvin"));
    textView.setTextFilter({});
    if (!orderedPaths(textView, 4, Qt::AscendingOrder))
        return fail("reinserting filtered paths lost the active ordering");
    auto replacement = std::make_shared<opencdc::engine::AnalysisResult>();
    auto replacementCdc = std::make_shared<opencdc::cdc::CdcResult>(*cdc);
    std::swap(replacementCdc->paths[3].srcName, replacementCdc->paths[5].srcName);
    replacement->cdc = std::move(replacementCdc);
    textView.setResult(std::move(replacement));
    if (!orderedPaths(textView, 4, Qt::AscendingOrder))
        return fail("replacing a result kept the previous sort keys");

    paths->setTextFilter({});
    paths->showPath(allPaths.back().id);
    QCryptographicHash orderHash(QCryptographicHash::Sha256);
    qint64 coldTime = 0;
    qint64 reverseTime = 0;
    for (const int column : {4, 5, 6}) {
        for (const auto order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
            timer.restart();
            paths->table()->sortByColumn(column, order);
            (order == Qt::AscendingOrder ? coldTime : reverseTime) += timer.nsecsElapsed();
            if (paths->currentPath() != allPaths.back().id ||
                paths->visibleRows() != static_cast<int>(allPaths.size()) ||
                !orderedPaths(*paths, column, order, &orderHash))
                return fail("sorting the real path list lost a path, the selected ID or the decoded name order");
        }
    }
    std::printf("Review filters: %zu paths, %d hits, clock changes %lld us, text searches %lld us\n",
                allPaths.size(), hits, static_cast<long long>(clockTime), static_cast<long long>(textTime));
    std::printf("Path sorts: %zu paths, name column changes %lld us, reversals %lld us, row order %s\n",
                allPaths.size(), static_cast<long long>(coldTime / 1000), static_cast<long long>(reverseTime / 1000),
                orderHash.result().toHex().constData());
    std::puts("Verified review clock filters, UTF-8 matching and exact visible path IDs");
    return 0;
}

int runHierarchyLookupTest(MainWindow& window, const QString& project) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run || !window.openProject(project))
        return fail("could not open the hierarchy lookup fixture");
    const auto result = runDesktopAnalysis(window, *run);
    const auto* model = qobject_cast<const opencdc::gui::HierarchyModel*>(window.hierarchyTree()->model());
    if (!result || !result->elaboration || !model || model->rowCount() == 0)
        return fail("the fixture produced no hierarchy");

    const auto first = model->index(0, 0);
    auto last = model->index(model->rowCount() - 1, 0);
    for (int children = model->rowCount(last); children > 0; children = model->rowCount(last))
        last = model->index(children - 1, 0, last);
    const auto path = [](const QModelIndex& index) {
        return index.data(opencdc::gui::HierarchyModel::PathRole).toString().toStdString();
    };
    const auto firstPath = path(first);
    const auto lastPath = path(last);
    const auto missing = lastPath + ".OPENCDC_ABSENT_LOOKUP_FIXTURE";
    constexpr int repeats = 500;
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < repeats; ++i) {
        if (model->indexForPath(firstPath) != first || model->indexForPath(lastPath) != last ||
            model->indexForPath(missing).isValid())
            return fail("a hierarchy lookup returned an incorrect row");
    }
    std::printf("Hierarchy lookup: %zu instances, %d queries in %lld us\n",
                result->elaboration->instanceCount, repeats * 3, static_cast<long long>(timer.nsecsElapsed() / 1000));
    for (const auto& row : {first, last}) {
        const auto id = model->designInstance(row.siblingAtColumn(1));
        if (id.valid() != (result->design && result->design->findInstance(path(row)).has_value()) ||
            (id.valid() && result->design->instance(id).hierPath != path(row)))
            return fail("the hierarchy row did not map to its corresponding IR instance");
    }
    opencdc::gui::HierarchyModel partial;
    auto partialResult = std::make_shared<opencdc::engine::AnalysisResult>();
    auto& elaboration = partialResult->elaboration.emplace();
    elaboration.topInstances.push_back({"unresolved", "unresolved", "unresolved", {}, {}});
    elaboration.instanceCount = 1;
    partial.setResult(std::move(partialResult));
    const auto unresolved = partial.indexForPath("unresolved");
    if (!unresolved.isValid() || partial.designInstance(unresolved).valid() ||
        model->designInstance(unresolved).valid() || unresolved.siblingAtColumn(2).data().isValid())
        return fail("a hierarchy entry without IR gained an incorrect design identity");
    const QPersistentModelIndex old(last);
    if (!window.openProject(project) || old.isValid() || model->indexForPath(lastPath).isValid())
        return fail("reopening the project kept stale hierarchy rows");
    std::puts("Verified exact hierarchy lookup, parent identity and result reset");
    return 0;
}

template <class ShowDialog>
bool chooseSaveDestination(const QString& file, const ShowDialog& showDialog,
                           const std::function<void()>& beforeAccept = {}) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTimer chooser;
    bool selected = false;
    QObject::connect(&chooser, &QTimer::timeout, &chooser, [&] {
        if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
            chooser.stop();
            if (beforeAccept)
                beforeAccept();
            auto* name = dialog->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"));
            if (!name)
                return;
            dialog->selectFile(file);
            name->setText(QFileInfo(file).fileName());
            QObject::connect(dialog, &QDialog::accepted, &chooser, [&] { selected = true; });
            QMetaObject::invokeMethod(dialog, "accept");
        }
    });
    QTimer cancelPicker;
    QObject::connect(&cancelPicker, &QTimer::timeout, &cancelPicker, [] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            dialog->reject();
    });
    chooser.start(5);
    cancelPicker.start(3000);
    showDialog();
    return selected;
}

int runProjectSaveDialogTest(DesktopApplication& app, MainWindow& window, const QString& project,
                             const QString& vendor) {
    auto* newProject = window.findChild<QAction*>(QStringLiteral("newProject"));
    auto* saveAs = window.findChild<QAction*>(QStringLiteral("saveProjectAs"));
    const auto fixture = opencdc::engine::loadProjectFile(opencdc::fromUtf8(project.toStdString()));
    const QTemporaryDir dir;
    if (!newProject || !saveAs || !fixture || !dir.isValid())
        return fail("could not prepare the macOS project save test");
    QStringList sources;
    for (const auto& source : fixture.value().sources)
        sources << QString::fromStdString(opencdc::toUtf8(source));
    QStringList constraints;
    for (const auto& path : fixture.value().constraints)
        constraints << QString::fromStdString(opencdc::toUtf8(path));
    const auto currentSuggestion = [] {
        const auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        return dialog ? dialog->selectedFiles().value(0) : QString{};
    };
    const auto currentProject = [&](const QString& path) {
        return window.project() &&
               window.project()->projectFile == opencdc::fromUtf8(path.toStdString());
    };
    QTimer editor;
    QObject::connect(&editor, &QTimer::timeout, &editor, [&] {
        if (auto* settings = qobject_cast<opencdc::gui::ProjectEditor*>(QApplication::activeModalWidget())) {
            editor.stop();
            settings->addSources(sources);
            settings->addConstraints(constraints);
            for (const auto& include : fixture.value().includeDirs)
                settings->addIncludeDir(QString::fromStdString(opencdc::toUtf8(include)));
            settings->accept();
        }
    });
    QString suggestion;
    const auto captureSuggestion = [&] { suggestion = currentSuggestion(); };
    const auto created = dir.filePath(QStringLiteral("new_project.ocdc"));
    editor.start(5);
    const bool picked = chooseSaveDestination(dir.filePath(QStringLiteral("new_project")),
                                               [&] { newProject->trigger(); }, captureSuggestion);
    if (!suggestion.endsWith(QStringLiteral("/new_project.ocdc")))
        return fail("New Project did not suggest a Finder project filename");
    if (!picked || !currentProject(created))
        return fail("New Project did not append the Finder suffix to the typed name");
    if (!waitForDesktopCondition([&] { return !window.controller()->isRunning(); }) ||
        !window.lastResult() || !window.lastResult()->cdc)
        return fail("New Project did not analyze the saved Finder project");

    const auto legacy = dir.filePath(QStringLiteral("legacy.ocdc.json"));
    if (!chooseSaveDestination(legacy, [&] { saveAs->trigger(); }) || !currentProject(legacy))
        return fail("Save Project As did not preserve an explicit legacy suffix");
    const auto newName = dir.filePath(QStringLiteral("另存 & copy"));
    const auto saved = newName + QStringLiteral(".ocdc");
    if (!chooseSaveDestination(newName, [&] { saveAs->trigger(); }, captureSuggestion) ||
        suggestion != legacy || !currentProject(saved) || !QFileInfo::exists(legacy) || QFileInfo::exists(newName))
        return fail("Save Project As did not preserve the legacy suggestion or add the Finder suffix");

    if (!window.openProject(legacy))
        return fail("the legacy copy could not be reopened");
    app.setDocumentWindow(window);
    QFileOpenEvent event(QUrl::fromLocalFile(saved));
    if (!QCoreApplication::sendEvent(&app, &event) ||
        !waitForDesktopCondition([&] {
            return currentProject(saved) && !window.controller()->isRunning() &&
                   window.lastResult() && window.lastResult()->cdc;
        }) ||
        window.project()->sources != fixture.value().sources ||
        window.project()->constraints != fixture.value().constraints ||
        window.project()->includeDirs != fixture.value().includeDirs)
        return fail("the saved Finder project did not reopen with its original inputs");

    if (!window.openProject(vendor) || !window.project() || window.project()->importedFrom.empty() ||
        !window.project()->projectFile.empty())
        return fail("could not open the vendor import for a first save");
    const auto vendorSuggestion = QString::fromStdString(window.project()->name) + QStringLiteral(".ocdc");
    const auto importName = dir.filePath(QStringLiteral("vendor copy"));
    const auto imported = importName + QStringLiteral(".ocdc");
    if (!chooseSaveDestination(importName, [&] { saveAs->trigger(); }, captureSuggestion) ||
        QFileInfo(suggestion).fileName() != vendorSuggestion || !currentProject(imported) || !QFileInfo::exists(imported))
        return fail("the first save of a vendor import did not use the Finder suffix");
    std::puts("Verified project save suggestions, suffixes, and reopening the saved Finder project");
    return 0;
}

int runProjectFileOpenTest(DesktopApplication& app, MainWindow& window, const QString& project) {
    const auto send = [&](const QUrl& url) {
        QFileOpenEvent event(url);
        return QCoreApplication::sendEvent(&app, &event);
    };
    const auto open = [&](const QString& path) { return send(QUrl::fromLocalFile(path)); };
    const auto finished = [&](const QString& path) {
        return !window.controller()->isRunning() && window.lastResult() && window.lastResult()->cdc &&
               window.project() && window.project()->projectFile == opencdc::fromUtf8(path.toStdString());
    };
    if (!open(project))
        return fail("the application ignored the macOS file-open event before the window was ready");
    app.setDocumentWindow(window);
    if (!waitForDesktopCondition([&] { return finished(project); }))
        return fail("the queued startup event did not open and analyze the project");

    const QTemporaryDir dir;
    const auto earlier = dir.filePath(QStringLiteral("earlier.ocdc"));
    const auto superseded = dir.filePath(QStringLiteral("superseded.ocdc"));
    const auto latest = dir.filePath(QStringLiteral("工程 & latest.ocdc"));
    if (!dir.isValid() || !window.project() ||
        opencdc::engine::saveProjectFile(*window.project(), opencdc::fromUtf8(earlier.toStdString())) ||
        !QFile::copy(earlier, superseded) || !QFile::link(earlier, latest))
        return fail("could not prepare the macOS file-open fixtures");
    auto* pool = QThreadPool::globalInstance();
    const auto threads = pool->maxThreadCount();
    const auto gate = std::make_shared<QSemaphore>();
    pool->setMaxThreadCount(1);
    pool->start([gate] { gate->acquire(); });
    const bool requested = open(earlier);
    QApplication::processEvents();
    const bool queued = window.controller()->isRunning() && open(superseded) && open(latest);
    const bool rejected = !send(QUrl(QStringLiteral("https://example.invalid/unrelated.ocdc"))) &&
                          !open(dir.filePath(QStringLiteral("unrelated.v")));
    gate->release();
    pool->setMaxThreadCount(threads);
    if (!requested || !queued || !rejected || !waitForDesktopCondition([&] { return finished(latest); }))
        return fail("the running application lost the latest local project or accepted an unsupported URL");

    window.show();
    // A newer Finder document must be usable while an older OS open is still blocked.
    const auto blocked = dir.filePath("blocked.ocdc");
    const auto pipe = dir.filePath("waiting.f");
    QFile manifest(blocked);
    const QByteArray contents(R"({"format":"opencdc-project","version":1,"sources":["waiting.f"]})");
    auto* recover = window.findChild<QToolButton*>("recoverProjectFolder");
    if (!recover || !manifest.open(QIODevice::WriteOnly) || manifest.write(contents) != contents.size() ||
        ::mkfifo(QFile::encodeName(pipe).constData(), 0600) != 0)
        return fail("cannot prepare a blocked Finder document");
    manifest.close();
    const auto beforeWait = window.lastResult();
    if (!open(blocked) || !waitForDesktopCondition([&] { return recover->isVisible(); }))
        return fail("a blocked Finder open did not offer folder recovery");
    const bool duplicate = open(blocked) && recover->isVisible() && !window.controller()->isCancellationRequested();
    const bool replaced = open(superseded) && open(latest) && waitForDesktopCondition([&] {
        return finished(latest) && window.lastResult() != beforeWait && !recover->isVisible();
    });
    QFile writer(pipe);
    if (!writer.open(QIODevice::ReadWrite) || !duplicate || !replaced)
        return fail("a waiting Finder document lost recovery or blocked the latest file-open event");
    writer.close();
    // A replacement can also arrive before the wait notification reaches the window.
    if (!open(blocked) || !waitForDesktopCondition([&] { return window.controller()->isRunning(); }) ||
        !open(earlier) || !waitForDesktopCondition([&] { return finished(earlier); }))
        return fail("an early Finder request was stranded when the previous input began waiting");
    if (!writer.open(QIODevice::ReadWrite))
        return fail("cannot release the second blocked Finder read");
    writer.close();
    if (!open(latest) || !waitForDesktopCondition([&] { return finished(latest); }))
        return fail("could not restore the latest Finder document after a blocked read");

    QDialog modal(&window);
    modal.setModal(true);
    modal.show();
    if (!open(earlier))
        return fail("the application ignored a project while a modal was open");
    QApplication::processEvents();
    if (!finished(latest))
        return fail("a project replaced the active result while a modal was open");
    modal.reject();
    if (!waitForDesktopCondition([&] { return finished(earlier); }))
        return fail("the modal's queued project did not open after the dialog closed");

    auto* messages = window.findChild<QDockWidget*>(QStringLiteral("messages"));
    auto* status = window.findChild<QLabel*>(QStringLiteral("analysisStatus"));
    auto* notice = window.findChild<QLabel*>(QStringLiteral("previousAnalysisNotice"));
    auto* clockDock = window.findChild<QDockWidget*>(QStringLiteral("clockDomains"));
    auto* clockSummary = window.findChild<QLabel*>(QStringLiteral("clockAnalysisSummary"));
    auto* search = window.findChild<QLineEdit*>(QStringLiteral("searchMessages"));
    auto* back = window.findChild<QToolButton*>(QStringLiteral("clearMessageFilter"));
    const auto* diagnostics = qobject_cast<const opencdc::gui::MessageModel*>(window.messageTable()->model());
    if (!messages || !status || !notice || !clockDock || !clockSummary || !search || !back || !diagnostics)
        return fail("could not find the file-open failure diagnostics");
    const auto missingProject = dir.filePath(QStringLiteral("missing HDL.ocdc"));
    const auto missingRtl = dir.filePath(QStringLiteral("缺失 HDL.v"));
    auto config = *window.project();
    config.sources = {opencdc::fromUtf8(missingRtl.toStdString())};
    // This negative fixture replaces the declared sources as well as the resolved
    // ones; otherwise saveProjectFile preserves the original file-list inputs.
    config.fileListInputs.reset();
    config.sourceLibraries.clear();
    if (opencdc::engine::saveProjectFile(config, opencdc::fromUtf8(missingProject.toStdString())))
        return fail("could not write the project with missing HDL");
    messages->hide();
    if (!open(missingProject) || !waitForDesktopCondition([&] {
            return !window.controller()->isRunning() && window.lastResult() && window.lastResult()->hasErrors() &&
                   window.lastResult()->project.projectFile == opencdc::fromUtf8(missingProject.toStdString());
        }) ||
        !status->text().contains(QStringLiteral("Analysis stopped before CDC")) ||
        !messages->isVisible() || window.messageTable()->visibleRegion().isEmpty())
        return fail("a missing HDL file did not surface a failed analysis and its Messages panel");
    const auto* missing = diagnostics->diagnosticAt(window.messageTable()->currentIndex().row());
    if (!missing || missing->code != "FE-FILE-NOT-FOUND" ||
        !QString::fromStdString(missing->message).contains(missingRtl))
        return fail("the missing HDL diagnostic was not selected with its full path");
    clockDock->show();
    clockDock->raise();
    QTextDocument clockErrorDetails;
    clockErrorDetails.setHtml(clockSummary->toolTip());
    if (clockSummary->textFormat() != Qt::RichText ||
        !clockSummary->text().contains(QStringLiteral(R"(href="analysis-stop")")) ||
        !clockSummary->text().contains(QStringLiteral("FE-FILE-NOT-FOUND")) ||
        !clockErrorDetails.toPlainText().contains(missingRtl) ||
        !clockSummary->textInteractionFlags().testFlag(Qt::LinksAccessibleByKeyboard))
        return fail("the Clock Domains panel did not identify or link to the missing HDL error");
    const auto query = QStringLiteral("unrelated message filter");
    search->setText(query);
    messages->hide();
    emit clockSummary->linkActivated(QStringLiteral("analysis-stop"));
    if (!messages->isVisible() || window.messageTable()->visibleRegion().isEmpty() || back->isHidden() ||
        diagnostics->diagnosticAt(window.messageTable()->currentIndex().row()) != missing)
        return fail("the Clock Domains error link did not reopen the first error over an unrelated filter");
    back->click();
    if (search->isHidden() || search->text() != query || diagnostics->rowCount() != 0)
        return fail("leaving analysis error review did not restore the previous Messages search");
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    const auto rerun = run ? runDesktopAnalysis(window, *run) : nullptr;
    if (!rerun || rerun->cdc || !rerun->hasErrors() || back->isHidden() ||
        diagnostics->rowCount() != static_cast<int>(rerun->count(opencdc::Severity::Error) +
                                                     rerun->count(opencdc::Severity::Fatal)) ||
        !diagnostics->diagnosticAt(window.messageTable()->currentIndex().row()) ||
        !diagnostics->diagnosticAt(window.messageTable()->currentIndex().row())->isError())
        return fail("a failed rerun did not reveal its errors over the existing search");
    back->click();
    if (search->isHidden() || search->text() != query || diagnostics->rowCount() != 0)
        return fail("a failed rerun discarded the existing message filters");
    if (!open(latest) || !waitForDesktopCondition([&] { return finished(latest); }) ||
        clockSummary->text().contains(QStringLiteral("analysis-stop")) || !clockSummary->toolTip().isEmpty() ||
        clockSummary->textInteractionFlags() != Qt::NoTextInteraction)
        return fail("a valid project did not clear the Clock Domains error link after recovery");

    const auto malformed = dir.filePath(QStringLiteral("损坏 <b>.ocdc"));
    QSaveFile corrupted(malformed);
    if (!corrupted.open(QIODevice::WriteOnly) || corrupted.write("{") != 1 || !corrupted.commit())
        return fail("could not create the malformed project");
    const auto previous = window.lastResult();
    if (!open(malformed) || !waitForDesktopCondition([&] {
            return !window.controller()->isRunning() && status->text().contains(malformed);
        }) ||
        !finished(latest) || window.lastResult() != previous || notice->isHidden() ||
        status->textFormat() != Qt::PlainText || !status->text().contains(QStringLiteral("Showing previous results.")) ||
        !notice->text().contains(QStringLiteral("The requested project could not be opened.")))
        return fail("a malformed project did not identify the retained result");
    const auto* invalid = diagnostics->diagnosticAt(window.messageTable()->currentIndex().row());
    if (!invalid || invalid->code != "PRJ-PARSE" || invalid->location.file != malformed.toStdString())
        return fail("the malformed manifest diagnostic did not identify the requested file");
    const auto unknown = dir.filePath(QStringLiteral("参数字段 <&>.ocdc"));
    QSaveFile schema(unknown);
    const QByteArray schemaText(R"({
  "format":"opencdc-project","version":1,"sources":["missing.f"],
  "paramters":{"UNSAFE":1}
})");
    if (!schema.open(QIODevice::WriteOnly) || schema.write(schemaText) != schemaText.size() || !schema.commit())
        return fail("could not write an unknown project field fixture");
    if (!open(unknown) || !waitForDesktopCondition([&] {
            return !window.controller()->isRunning() && status->text().contains(unknown);
        }) || !finished(latest) || window.lastResult() != previous || notice->isHidden())
        return fail("an unknown project field changed the active project or previous results");
    const auto* schemaError = diagnostics->diagnosticAt(window.messageTable()->currentIndex().row());
    if (!schemaError || schemaError->code != "PRJ-SCHEMA" || schemaError->location.file != unknown.toStdString() ||
        schemaError->location.line != 3 || schemaError->message.find("paramters") == std::string::npos)
        return fail("the unknown field did not identify its manifest, line and name before reading missing.f");
    const auto nulPath = dir.filePath(QStringLiteral("错误路径 <&>.ocdc"));
    const QByteArray nulText(R"({
  "format":"opencdc-project","version":1,
  "sources":["prefix.v\u0000ignored"]
})");
    QSaveFile invalidPath(nulPath);
    if (!invalidPath.open(QIODevice::WriteOnly) || invalidPath.write(nulText) != nulText.size() || !invalidPath.commit())
        return fail("could not write an embedded NUL path fixture");
    if (!open(nulPath) || !waitForDesktopCondition([&] {
            return !window.controller()->isRunning() && status->text().contains(nulPath);
        }) || !finished(latest) || window.lastResult() != previous || notice->isHidden())
        return fail("an embedded NUL path replaced the active project or previous result");
    const auto* nulError = diagnostics->diagnosticAt(window.messageTable()->currentIndex().row());
    if (!nulError || nulError->code != "PRJ-SCHEMA" || nulError->location.file != nulPath.toStdString() ||
        nulError->location.line != 3 || nulError->message.find("NUL") == std::string::npos)
        return fail("the invalid path did not identify the manifest and line before frontend analysis");
    QFile manifestBefore(latest);
    if (!manifestBefore.open(QIODevice::ReadOnly))
        return fail("cannot read the active manifest before an invalid save");
    const auto originalManifest = manifestBefore.readAll();
    manifestBefore.close();
    auto invalidSave = latest;
    invalidSave += QChar{};
    invalidSave += QStringLiteral("ignored");
    if (window.saveProjectAs(invalidSave) || !finished(latest) || window.lastResult() != previous)
        return fail("a NUL save target replaced the project or analysis result");
    auto normalizedSave = dir.path() + QStringLiteral("/discarded");
    normalizedSave += QChar{};
    normalizedSave += QStringLiteral("ignored/../") + QFileInfo(latest).fileName();
    if (window.saveProjectAs(normalizedSave) || !finished(latest) || window.lastResult() != previous)
        return fail("a NUL component erased by parent normalization was accepted for saving");
    QFile manifestAfter(latest);
    if (!manifestAfter.open(QIODevice::ReadOnly) || manifestAfter.readAll() != originalManifest)
        return fail("an invalid save modified its prefix manifest");
    if (!open(earlier) || !waitForDesktopCondition([&] { return finished(earlier); }) || !notice->isHidden())
        return fail("opening a valid project did not clear the project failure notice");
    std::puts("Verified startup, running, modal, and recoverable macOS project file-open events");
    return 0;
}

void observeNativeProjectFileOpens(MainWindow& window, const QString& receipt) {
    const auto record = [&window, receipt](const QString& phase, const QString& waitingInput = QString{}) {
        const QJsonObject status{{"version", 1}, {"phase", phase}, {"waitingInput", waitingInput},
                                 {"running", window.controller()->isRunning()},
                                 {"cancelling", window.controller()->isCancellationRequested()}};
        const auto bytes = QJsonDocument(status).toJson(QJsonDocument::Compact);
        QSaveFile output(receipt + QStringLiteral(".status.json"));
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit())
            QApplication::exit(fail("could not record the native file-open status"));
    };
    record(QStringLiteral("idle"));
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::projectReadWaiting, &window,
                     [record](const QString& path) {
        record(path.isEmpty() ? QStringLiteral("loading") : QStringLiteral("waiting-input"), path);
    });
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::started, &window,
                     [record] { record(QStringLiteral("analyzing")); });
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::cancellationRequested, &window,
                     [record] { record(QStringLiteral("cancelling")); });
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &window,
                     [&window, receipt, record](const auto& result) {
        record(QStringLiteral("finished"));
        if (!result || !result->cdc || result != window.lastResult() || !window.project())
            return;
        const auto path = QByteArray::fromStdString(opencdc::toUtf8(window.project()->projectFile));
        QSaveFile output(receipt);
        if (!output.open(QIODevice::WriteOnly) || output.write(path) != path.size() || !output.commit())
            QApplication::exit(fail("could not record the native file-open result"));
    });
}

int runNativeProjectFileOpenTest(DesktopApplication& app, MainWindow& window, const QString& receipt) {
    observeNativeProjectFileOpens(window, receipt);
    window.show();
    app.setDocumentWindow(window);
    return QApplication::exec();
}

int runBackgroundSchematicExportTest(MainWindow& window, const QString& project) {
    const QTemporaryDir dir;
    const auto manifest = dir.filePath(QStringLiteral("active.ocdc.json"));
    if (!dir.isValid() || !window.openProject(project) || !window.saveProjectAs(manifest))
        return fail("could not prepare the background schematic export fixture");
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run)
        return fail("the Run action is missing");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || result->cdc->paths.size() < 2)
        return fail("the schematic fixture did not produce two paths");
    window.show();
    auto* schematic = window.schematicView();
    auto* pngButton = schematic->findChild<QToolButton*>(QStringLiteral("exportSchematicPng"));
    auto* svgButton = schematic->findChild<QToolButton*>(QStringLiteral("exportSchematicSvg"));
    if (!pngButton || !svgButton)
        return fail("the schematic export buttons are missing");
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    auto* pool = QThreadPool::globalInstance();
    const auto threads = pool->maxThreadCount();
    const auto first = result->cdc->paths.front().id;
    const auto second = result->cdc->paths.back().id;
    window.pathView()->showPath(first);

    const auto expectedFile = dir.filePath(QStringLiteral("expected.png"));
    const auto png = dir.filePath(QStringLiteral("schematic.png"));
    if (!schematic->exportPng(expectedFile).isEmpty())
        return fail("could not take the first path's reference image");
    pool->setMaxThreadCount(1);
    const auto gate = std::make_shared<QSemaphore>();
    pool->start([gate] { gate->acquire(); });
    const bool picked = chooseSaveDestination(png, [&] { pngButton->click(); });
    const bool queued = picked && !pngButton->isEnabled() && !svgButton->isEnabled() &&
                        !run->isEnabled() && !QFileInfo::exists(png);
    window.pathView()->showPath(second);
    gate->release();
    pool->setMaxThreadCount(threads);
    if (!queued)
        return fail("the PNG toolbar wrote its file synchronously");
    if (schematic->currentPath() != second || !waitForDesktopCondition([&] { return run->isEnabled(); }) ||
        read(png).isEmpty() || read(png) != read(expectedFile))
        return fail("the background PNG lost the original schematic while navigating");

    const auto original = read(manifest);
    const auto alias = dir.filePath(QStringLiteral("protected.svg"));
    if (original.isEmpty() || !QFile::link(manifest, alias) ||
        !schematic->startExport(opencdc::gui::SchematicView::ExportFormat::Svg, alias).isEmpty() ||
        !waitForDesktopCondition([&] { return run->isEnabled(); }) ||
        read(manifest) != original || read(alias) != original)
        return fail("the background SVG did not preserve a linked project input");
    const auto* messages = window.messageTable()->model();
    if (messages->index(messages->rowCount() - 1, 1).data().toString() != QStringLiteral("REPORT-EXPORT"))
        return fail("the protected schematic destination did not produce an export diagnostic");

    const auto expectedSvg = dir.filePath(QStringLiteral("expected.svg"));
    const auto svg = dir.filePath(QStringLiteral("schematic.svg"));
    if (!schematic->exportSvg(expectedSvg).isEmpty())
        return fail("could not take the second path's reference drawing");
    QApplication::setQuitOnLastWindowClosed(false);
    pool->setMaxThreadCount(1);
    const auto svgGate = std::make_shared<QSemaphore>();
    pool->start([svgGate] { svgGate->acquire(); });
    const bool svgPicked = chooseSaveDestination(svg, [&] { svgButton->click(); });
    const bool deferredClose = svgPicked && !QFileInfo::exists(svg) && !window.close() && window.isVisible();
    window.pathView()->showPath(first);
    svgGate->release();
    pool->setMaxThreadCount(threads);
    if (!deferredClose || schematic->currentPath() != first ||
        !waitForDesktopCondition([&] { return !window.isVisible(); }) || read(svg).isEmpty() ||
        read(svg) != read(expectedSvg))
        return fail("the background SVG lost its original drawing or did not finish before close");

    std::puts("Verified background schematic PNG and SVG snapshots, input protection and deferred close");
    return 0;
}

int runBackgroundClockSvgExportTest(MainWindow& window, const QString& project) {
    using namespace opencdc::gui;
    using Scope = ClockTopology::SvgScope;
    const QTemporaryDir dir;
    const auto manifest = dir.filePath(QStringLiteral("active.ocdc.json"));
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!dir.isValid() || !run || !window.openProject(project) || !window.saveProjectAs(manifest))
        return fail("could not prepare the background clock SVG fixture");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || !result->clocks)
        return fail("the clock SVG fixture did not produce clock and CDC results");
    const auto crossing = std::ranges::find_if(result->cdc->paths, [&](const auto& path) {
        const auto key = clockFlowKey(path, result->clocks.get());
        return key.launch.valid() && key.capture.valid() && key.launch != key.capture && clockFlowFindingStatus(path);
    });
    if (crossing == result->cdc->paths.end())
        return fail("the clock SVG fixture did not produce a CDC finding between known clocks");
    const auto key = clockFlowKey(*crossing, result->clocks.get());
    const ClockFlowScope flow{key, *clockFlowFindingStatus(*crossing)};

    auto* clocks = window.clockView();
    auto* topology = clocks->findChild<ClockTopology*>();
    auto* svg = clocks->findChild<QToolButton*>(QStringLiteral("exportClockTopology"));
    auto* context = clocks->findChild<QAction*>(QStringLiteral("exportClockContext"));
    auto* direction = clocks->findChild<QAction*>(QStringLiteral("exportClockFlowSelection"));
    if (!topology || !svg || !context || !direction)
        return fail("the clock SVG controls are missing");
    QApplication::setQuitOnLastWindowClosed(false);
    window.show();
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    const auto original = read(manifest);
    if (original.isEmpty())
        return fail("could not read the active clock SVG test manifest");
    auto* pool = QThreadPool::globalInstance();
    const auto threads = pool->maxThreadCount();
    enum class Scenario { Navigate, NavigateInPicker, ProtectInput, Close };
    const auto check = [&](const QString& name, Scope scope, const std::function<void()>& request,
                           Scenario scenario = Scenario::Navigate) {
        const auto reference = dir.filePath(name + QStringLiteral("-expected.svg"));
        const auto destination = dir.filePath(name + QStringLiteral(".svg"));
        if (const auto error = topology->exportSvg(reference, scope); !error.isEmpty())
            return fail(qPrintable(name + QStringLiteral(": ") + error));
        pool->setMaxThreadCount(1);
        const auto gate = std::make_shared<QSemaphore>();
        pool->start([gate] { gate->acquire(); });
        const std::function<void()> navigate = [&] { clocks->showClock(key.capture); };
        const bool changeDuringPicker = scenario == Scenario::NavigateInPicker;
        const bool picked = changeDuringPicker ? chooseSaveDestination(destination, request, navigate)
                                               : chooseSaveDestination(destination, request);
        const bool queued = picked && !svg->isEnabled() && !run->isEnabled() && !QFileInfo::exists(destination);
        if (queued && !changeDuringPicker)
            navigate();
        const bool protect = scenario == Scenario::ProtectInput;
        const bool close = scenario == Scenario::Close;
        const bool linked = !protect || (queued && QFile::link(manifest, destination));
        const bool deferredClose = !close || (queued && !window.close() && window.isVisible());
        gate->release();
        pool->setMaxThreadCount(threads);
        if (!queued)
            return fail(qPrintable(name + QStringLiteral(" SVG was not queued on the export worker")));
        if (!deferredClose || !waitForDesktopCondition([&] { return close ? !window.isVisible() : run->isEnabled(); }))
            return fail("the clock SVG did not complete in the background");
        if (protect) {
            const auto* messages = window.messageTable()->model();
            if (!linked || read(manifest) != original || read(destination) != original ||
                messages->index(messages->rowCount() - 1, 1).data().toString() != QStringLiteral("REPORT-EXPORT"))
                return fail("the clock SVG did not protect a project input linked after it was queued");
        } else {
            const auto actual = read(destination);
            const auto expected = read(reference);
            if (actual.isEmpty() || actual != expected) {
                if (const auto* status = window.findChild<QLabel*>(QStringLiteral("analysisStatus")))
                    std::fprintf(stderr, "%s\n", qPrintable(status->text()));
                const auto first = std::mismatch(actual.cbegin(), actual.cend(), expected.cbegin(), expected.cend());
                const auto offset = first.first - actual.cbegin();
                std::fprintf(stderr, "Expected at byte %td: %.100s\nActual: %.100s\n", offset,
                             expected.constData() + offset, actual.constData() + offset);
                return fail(qPrintable(name + QStringLiteral(" SVG did not preserve the original diagram")));
            }
        }
        return 0;
    };
    clocks->showClock(key.launch);
    if (const auto status = check(QStringLiteral("family"), Scope::Diagram, [&] { svg->click(); }))
        return status;
    clocks->showClock(key.launch);
    if (const auto status = check(QStringLiteral("context"), Scope::ClockContext, [&] { context->trigger(); }))
        return status;
    clocks->showClockFlow(flow);
    if (const auto status = check(QStringLiteral("flow-page"), Scope::Diagram, [&] { svg->click(); },
                                  Scenario::NavigateInPicker))
        return status;
    clocks->showClock(key.launch);
    if (const auto status = check(QStringLiteral("protected"), Scope::Diagram, [&] { svg->click(); },
                                  Scenario::ProtectInput))
        return status;
    auto* diagram = topology->findChild<QComboBox*>(QStringLiteral("clockTopologyDiagram"));
    auto* review = topology->findChild<QToolButton*>(QStringLiteral("reviewOverviewTiming"));
    auto* projectOverview = topology->findChild<QAction*>(QStringLiteral("exportClockFamilyOverview"));
    if (!diagram || !review || !projectOverview)
        return fail("the family timing export controls are missing");
    const auto overviewMode = diagram->findText(QStringLiteral("Family Overview"));
    if (overviewMode < 0)
        return fail("the clock family overview mode is missing");
    auto timingClocks = std::make_shared<opencdc::clock::ClockModel>(*result->clocks);
    timingClocks->clocks[key.capture.index()].generatorPeriodUnverified = true;
    auto timingResult = std::make_shared<opencdc::engine::AnalysisResult>(*result);
    timingResult->clocks = timingClocks;
    clocks->setResult(timingResult);
    clocks->showClock(key.capture);
    diagram->setCurrentIndex(overviewMode);
    if (!review->isEnabled())
        return fail("the timing review export fixture has no timing review");
    review->click();
    if (const auto status = check(QStringLiteral("family-timing"), Scope::FamilyTimingReview, [&] { svg->click(); },
                                  Scenario::NavigateInPicker))
        return status;
    diagram->setCurrentIndex(overviewMode);
    review->click();
    if (const auto status = check(QStringLiteral("project-overview-from-timing"), Scope::FamilyOverview,
                                  [&] { projectOverview->trigger(); }))
        return status;
    clocks->setResult(result);
    auto* overviewSearch = topology->findChild<QLineEdit*>(QStringLiteral("clockFamilyOverviewSearch"));
    if (!overviewSearch)
        return fail("the family overview search is missing");
    diagram->setCurrentIndex(overviewMode);
    overviewSearch->setText(QString::fromStdString(result->clocks->clock(key.capture).name));
    if (const auto status = check(QStringLiteral("filtered-overview"), Scope::FilteredFamilyOverview,
                                  [&] { svg->click(); }, Scenario::NavigateInPicker))
        return status;
    diagram->setCurrentIndex(overviewMode);
    if (const auto status = check(QStringLiteral("project-overview-from-filter"), Scope::FamilyOverview,
                                  [&] { projectOverview->trigger(); }))
        return status;
    clocks->showClockFlow(flow);
    if (const auto status = check(QStringLiteral("direction"), Scope::FlowSelection, [&] { direction->trigger(); },
                                  Scenario::Close))
        return status;
    std::puts("Verified background clock SVG snapshots, project input protection and deferred close");
    return 0;
}

int runSchematicPngBoundsTest(MainWindow& window, const QString& project) {
    const QTemporaryDir directory;
    const auto file = directory.filePath(QStringLiteral("schematic.png"));
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!directory.isValid() || !run || !window.openProject(project))
        return fail("could not open the schematic PNG fixture");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || result->cdc->paths.empty())
        return fail("the schematic PNG fixture did not produce paths");
    auto* schematic = window.schematicView();
    schematic->showPath(0);
    auto* scene = schematic->scene();
    const auto ordinarySize = (scene->sceneRect().size() * 2).toSize();
    if (!schematic->exportPng(file).isEmpty() || QImage(file).size() != ordinarySize)
        return fail("normal PNG export lost its two-times raster size");

    const QColor nearColor(193, 26, 41);
    const QColor farColor(16, 90, 123);
    const auto render = [&](const QRectF& bounds) {
        scene->clear();
        const auto w = bounds.width();
        const auto h = bounds.height();
        scene->addRect(0.08 * w, 0.15 * h, 0.12 * w, 0.25 * h, QPen(Qt::NoPen), QBrush(nearColor));
        scene->addRect(0.78 * w, 0.65 * h, 0.14 * w, 0.25 * h, QPen(Qt::NoPen), QBrush(farColor));
        scene->setSceneRect(bounds);
        return schematic->exportPng(file).isEmpty() ? QImage(file) : QImage{};
    };
    const auto checkImage = [&](const QImage& image, const QRectF& bounds) {
        if (image.isNull())
            return false;
        const double scale = std::min(image.width() / bounds.width(), image.height() / bounds.height());
        const auto colorAt = [&](double x, double y) {
            return image.pixelColor(static_cast<int>(x * bounds.width() * scale),
                                    static_cast<int>(y * bounds.height() * scale));
        };
        const bool farPainted = colorAt(0.85, 0.75) == farColor;
        std::printf("Schematic PNG %d x %d, far marker %s\n", image.width(), image.height(),
                    farPainted ? "painted" : "missing");
        return image.width() <= 32760 && image.height() <= 32760 &&
               static_cast<qint64>(image.width()) * image.height() <= 32000000 &&
               colorAt(0.14, 0.27) == nearColor && farPainted;
    };
    const QRectF wide(0, 0, 20000, 160);
    if (!checkImage(render(wide), wide))
        return fail("large PNG used an oversized raster or clipped the distant schematic content");
    const QRectF area(0, 0, 5200, 4600);
    if (!checkImage(render(area), area))
        return fail("large-area PNG exceeded its raster budget or lost schematic content");

    QFile previous(file);
    if (!previous.open(QIODevice::ReadOnly))
        return fail("could not read the existing PNG");
    const auto saved = previous.readAll();
    previous.close();
    scene->setSceneRect(0, 0, 0, 160);
    if (saved.isEmpty() || schematic->exportPng(file).isEmpty() || !previous.open(QIODevice::ReadOnly) ||
        previous.readAll() != saved)
        return fail("an invalid PNG raster replaced the previous export");
    std::puts("Verified bounded schematic PNG dimensions, distant content and failure preservation");
    return 0;
}

int runWaiverReviewRerunTest(MainWindow& window, const QString& project) {
    using namespace opencdc;
    const QTemporaryDir dir;
    const auto waiverFile = dir.filePath(QStringLiteral("waiver review.json"));
    const auto manifest = dir.filePath(QStringLiteral("review.ocdc.json"));
    const QByteArray companion = R"({"id":"W-CFG","rule":"CDC-008","source":"cdc_advanced.a_cfg","reason":"reviewed configuration"})";
    const QByteArray selected = R"({"id":"W-START-MODE","rule":"CDC-005","source":"cdc_advanced.a_*","destination":"cdc_advanced.u_*.meta","reason":"reviewed control","comment":"original note"})";
    const QByteArray unused = R"({"id":"W-OTHER","rule":"CDC-006","source":"absent","reason":"another review"})";
    const auto write = [&](std::initializer_list<QByteArray> entries) {
        QByteArray text = "{\"format\":\"opencdc-waivers\",\"version\":1,\"waivers\":[\n";
        for (const auto& entry : entries) {
            if (text.back() != '\n')
                text += ",\n";
            text += entry;
        }
        text += "\n]}\n";
        QSaveFile file(waiverFile);
        return file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit();
    };
    if (!dir.isValid() || !window.openProject(project) || !write({companion, selected}))
        return fail("could not prepare the on-disk waiver fixture");
    auto config = *window.project();
    config.waivers = {fromUtf8(waiverFile.toStdString())};
    if (!window.setProject(std::move(config), manifest))
        return fail("could not save the temporary waiver review project");

    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* view = window.waiverView();
    const auto chosenId = QStringLiteral("W-START-MODE");
    if (!run || !runDesktopAnalysis(window, *run) || !view->selectWaiver(chosenId))
        return fail("could not analyze and select the original waiver");
    const auto original = window.waiverDialogForEdit(chosenId);
    if (!original || !original->waiver().revision || original->waiver().revision->entry.find("original note") == std::string::npos)
        return fail("the selected waiver did not have a tracked definition");
    auto* filter = view->stateFilter();
    filter->setCurrentIndex(filter->findData(QStringLiteral("active")));
    if (view->currentId() != chosenId || view->visibleRows() != 2)
        return fail("the fixture did not have two active waivers");

    if (!write({companion, unused, selected}) || !runDesktopAnalysis(window, *run))
        return fail("could not rerun with the waiver at a different source row");
    if (view->currentId() != chosenId || view->visibleRows() != 2 ||
        filter->currentData().toString() != QStringLiteral("active") ||
        !view->editButton()->isEnabled() || !view->removeButton()->isEnabled())
        return fail("rerunning selected another waiver instead of retaining the original definition");
    emit view->table()->doubleClicked(view->table()->currentIndex());
    if (QFileInfo(window.sourceViewer()->currentFile()).canonicalFilePath() != QFileInfo(waiverFile).canonicalFilePath() ||
        window.sourceViewer()->highlightedLine() != 4)
        return fail("the restored waiver did not open its moved definition");

    QByteArray changed = selected;
    changed.replace("original note", "changed externally");
    const auto requireExplicitSelection = [&] {
        return view->currentId().isEmpty() && view->visibleRows() > 0 &&
               !view->editButton()->isEnabled() && !view->removeButton()->isEnabled();
    };
    if (!write({companion, unused, changed}) || !runDesktopAnalysis(window, *run) || !requireExplicitSelection())
        return fail("externally editing a definition retained an actionable selection");
    if (!view->selectWaiver(chosenId) || !view->editButton()->isEnabled() || !view->removeButton()->isEnabled())
        return fail("explicitly selecting the changed waiver did not restore its actions");
    const auto updated = window.waiverDialogForEdit(chosenId);
    if (!updated || !updated->waiver().revision || updated->waiver().revision->entry.find("changed externally") == std::string::npos)
        return fail("the edit dialog did not open the new saved revision");
    if (!write({companion, unused}) || !runDesktopAnalysis(window, *run) || !requireExplicitSelection())
        return fail("removing the selected waiver left another entry actionable");
    std::puts("Verified waiver rerun restoration and explicit edit targets after definition changes");
    return 0;
}

int runPathReviewRerunTest(MainWindow& window) {
    using namespace opencdc;
    const QTemporaryDir dir;
    const auto write = [&](const QString& name, const QByteArray& contents) {
        QSaveFile file(dir.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
    };
    const auto source = [&](int added, bool removeSelected = false) {
        QByteArray rtl = "module capture(input clk, d, output reg q); always @(posedge clk) q <= d; endmodule\n"
                         "module top(input ca,cb,d, output [3:0] q);\nwire launch;\ncapture source(ca,d,launch);\n";
        for (int i = 0; i < added; ++i) {
            const auto key = QByteArray::number(i);
            rtl += "capture extra_" + key + "(cb,launch,q[" + key + "]);\n";
        }
        rtl += "capture keep_first(cb,launch,q[2]);\n";
        if (!removeSelected)
            rtl += "capture keep_second(cb,launch,q[3]);\n";
        return write(QStringLiteral("design.v"), rtl + "endmodule\n");
    };
    const auto constraints = [&](const QByteArray& captureClock) {
        return write(QStringLiteral("clocks.sdc"), "create_clock -name a -period 10 [get_ports ca]\n"
                     "create_clock -name " + captureClock + " -period 11 [get_ports cb]\n"
                     "set_clock_groups -asynchronous -group a -group " + captureClock + "\n");
    };
    const auto project = dir.filePath(QStringLiteral("review.ocdc.json"));
    if (!dir.isValid() || !source(0) || !constraints("b") ||
        !write(QStringLiteral("review.ocdc.json"),
               R"({"format":"opencdc-project","version":1,"top":"top","sources":["design.v"],"constraints":["clocks.sdc"]})") ||
        !window.openProject(project))
        return fail("could not create the path review rerun fixture");
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* paths = window.pathView();
    auto* violations = window.violationView();
    auto* violationClock = violations->findChild<QComboBox*>(QStringLiteral("violationClockFilter"));
    auto* clocks = paths->findChild<QComboBox*>(QStringLiteral("pathClockFilter"));
    auto* clearInstance = paths->findChild<QPushButton*>(QStringLiteral("clearPathInstance"));
    auto* clearPair = paths->findChild<QPushButton*>(QStringLiteral("clearClockPairFilter"));
    auto* restore = paths->findChild<QPushButton*>(QStringLiteral("restorePathFilters"));
    if (!run || !clocks || !violationClock || !clearInstance || !clearPair || !restore)
        return fail("the path review controls are missing");
    const auto initial = runDesktopAnalysis(window, *run);
    if (!initial || !initial->cdc || initial->cdc->paths.size() != 2)
        return fail("the initial design did not produce two crossings");
    const auto locate = [](const gui::AnalysisController::ResultPtr& result) -> const cdc::CdcPath* {
        if (!result || !result->cdc)
            return nullptr;
        const auto& rows = result->cdc->paths;
        const auto it = std::ranges::find(rows, "top.keep_second.q", &cdc::CdcPath::dstName);
        return it == rows.end() ? nullptr : &*it;
    };
    const auto* original = locate(initial);
    const int clockIndex = clocks->findData(QStringLiteral("b"));
    if (!original || !original->fingerprintVerified || original->fingerprint.empty() || clockIndex < 1)
        return fail("the fixture did not produce a verified path and its destination clock");
    clocks->setCurrentIndex(clockIndex);
    paths->showPath(original->id);
    const auto rule = QStringLiteral("CDC-002");
    const int violationClockIndex = violationClock->findData(QStringLiteral("b"));
    const int ruleIndex = violations->ruleFilter()->findData(rule);
    if (ruleIndex < 1 || violationClockIndex < 1 || original->hits.size() != 1 ||
        original->hits.front().ruleId != "CDC-002")
        return fail("the fixture did not produce the expected rule hit");
    violations->ruleFilter()->setCurrentIndex(ruleIndex);
    violationClock->setCurrentIndex(violationClockIndex);
    auto* hits = violations->table();
    const auto* hitModel = hits->model();
    for (int row = 0; row < hitModel->rowCount(); ++row) {
        if (hitModel->index(row, 6).data().toString() == QStringLiteral("top.keep_second.q"))
            hits->setCurrentIndex(hitModel->index(row, 0));
    }
    if (violations->currentHit() != std::pair{original->id, std::size_t{0}} || !violations->waiveButton()->isEnabled())
        return fail("could not select the original rule hit");
    if (!source(1))
        return fail("could not insert a crossing before the selected path");
    const auto refreshed = runDesktopAnalysis(window, *run);
    const auto* moved = locate(refreshed);
    if (!moved || moved->id == original->id || moved->fingerprint != original->fingerprint)
        return fail("the rerun fixture did not move the selected path with a stable fingerprint");
    const auto selected = [&](std::size_t id) {
        return paths->currentPath() == id && window.schematicView()->currentPath() == id;
    };
    if (clocks->currentData().toString() != QStringLiteral("b") || !selected(moved->id))
        return fail("rerunning the project lost the clock filter or the verified path selection");
    if (violationClock->currentData().toString() != QStringLiteral("b") ||
        violations->ruleFilter()->currentData().toString() != rule ||
        violations->currentHit() != std::pair{moved->id, std::size_t{0}} ||
        !violations->waiveButton()->isEnabled())
        return fail("rerunning lost the violation clock or reselected a different rule hit");

    const auto instance = refreshed->design->findInstance("top.keep_second");
    if (!instance)
        return fail("the selected path has no reviewable destination instance");
    paths->setInstanceFilter(*instance);
    paths->showPath(refreshed->cdc->paths.front().id);
    if (restore->isHidden() || !source(2))
        return fail("could not set up an open temporary path review");
    const auto second = runDesktopAnalysis(window, *run);
    const auto* movedAgain = locate(second);
    if (!movedAgain || movedAgain->id == moved->id || !selected(movedAgain->id) ||
        paths->visibleRows() != 1 || clearInstance->isHidden() || !restore->isHidden() ||
        clocks->currentData().toString() != QStringLiteral("b"))
        return fail("rerunning did not restore the original instance and end the temporary review");

    const auto pairs = engine::summarizeClockPairs(*second);
    if (pairs.size() != 1)
        return fail("the fixture did not produce one directed clock pair");
    paths->setClockPairFilter(pairs.front());
    const auto unchanged = runDesktopAnalysis(window, *run);
    const auto* same = locate(unchanged);
    if (!same || !selected(same->id) || clearPair->isHidden() || paths->visibleRows() != 4)
        return fail("rerunning lost the directed clock pair or its selection");
    if (!source(2, true) || !constraints("renamed"))
        return fail("could not remove the selected path and rename its clock");
    const auto removed = runDesktopAnalysis(window, *run);
    if (!removed || !removed->cdc || removed->cdc->paths.size() != 3 || locate(removed) ||
        !clearInstance->isHidden() || !clearPair->isHidden() || clocks->currentIndex() != 0 ||
        paths->visibleRows() != 3 || !selected(removed->cdc->paths.front().id))
        return fail("rerunning retained a removed clock, instance or stale path selection");
    const auto* ruleDetails = violations->findChild<QTextBrowser*>();
    if (violationClock->currentIndex() != 0 || violations->currentHit() || violations->visibleRows() != 3 ||
        violations->waiveButton()->isEnabled() || violations->waiveExceptionButton()->isEnabled() ||
        !ruleDetails || !ruleDetails->toPlainText().contains(QStringLiteral("Select a rule hit")))
        return fail("a removed rule hit left an unrelated crossing selected or waiver actions enabled");

    gui::ViolationView duplicateHits;
    duplicateHits.setResult(initial);
    auto* duplicateTable = duplicateHits.table();
    duplicateTable->setCurrentIndex(duplicateTable->model()->index(static_cast<int>(original->id), 0));
    if (duplicateHits.currentHit() != std::pair{original->id, std::size_t{0}})
        return fail("could not select the rule hit for the ambiguity check");
    auto ambiguous = std::make_shared<engine::AnalysisResult>(*initial);
    auto clonedCdc = std::make_shared<cdc::CdcResult>(*initial->cdc);
    auto& duplicate = clonedCdc->paths.at(original->id).hits;
    duplicate.push_back(duplicate.front());
    ambiguous->cdc = std::move(clonedCdc);
    duplicateHits.setResult(ambiguous);
    if (duplicateHits.currentHit() || duplicateHits.visibleRows() != 3 || duplicateHits.waiveButton()->isEnabled())
        return fail("ambiguous duplicate rule hits selected an arbitrary waiver target");
    if (!window.openProject(project) || paths->currentPath())
        return fail("opening a project retained the previous review selection");
    std::puts("Verified path review restoration on rerun by clock, instance, pair and unique fingerprint");
    std::puts("Verified rule hit restoration and cleared waiver actions for missing or ambiguous hits");
    return 0;
}

int runPathFilterReturnTest(MainWindow& window, const QString& project) {
    if (!window.openProject(project))
        return fail("could not open the path navigation fixture");
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run)
        return fail("the Run action is missing");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || result->cdc->paths.size() < 3)
        return fail("the fixture did not produce enough paths for filter navigation");
    auto* paths = window.pathView();
    auto* violations = window.violationView();
    auto* schematic = window.schematicView();
    const auto visibleIds = [&] {
        std::vector<std::size_t> ids;
        const auto* model = paths->table()->model();
        for (int row = 0; row < model->rowCount(); ++row)
            ids.push_back(model->index(row, 0).data().toULongLong());
        return ids;
    };
    const auto& previous = result->cdc->paths.front();
    paths->setTextFilter(QString::fromStdString(previous.dstName));
    paths->showPath(previous.id);
    const auto before = visibleIds();
    if (before.empty() || before.size() >= result->cdc->paths.size() || paths->currentPath() != previous.id)
        return fail("the fixture did not retain a filtered selection");
    auto* hitTable = violations->table();
    QModelIndex target;
    std::optional<std::size_t> first, second;
    for (int row = 0; row < hitTable->model()->rowCount(); ++row) {
        const auto index = hitTable->model()->index(row, 0);
        hitTable->setCurrentIndex(index);
        const auto hit = violations->currentHit();
        if (!hit || std::ranges::find(before, hit->first) != before.end())
            continue;
        if (!first) {
            first = hit->first;
            target = index;
        }
        else if (*first != hit->first) {
            second = hit->first;
            break;
        }
    }
    if (!first || !second)
        return fail("the fixture did not produce two rule paths outside the current filter");
    std::vector<std::size_t> selections;
    QObject observation;
    QObject::connect(paths, &opencdc::gui::CdcPathView::pathSelected, &observation,
                     [&](std::size_t id) { selections.push_back(id); });
    emit hitTable->doubleClicked(target);
    const auto& violation = result->cdc->paths.at(*first);
    if (visibleIds() != std::vector{*first} || paths->currentPath() != first ||
        schematic->currentPath() != first || selections != std::vector{*first})
        return fail("opening a filtered-out rule path discarded the filtered review context");
    if (window.sourceViewer()->currentFile() != QString::fromStdString(violation.dstLoc.file) ||
        window.sourceViewer()->highlightedLine() != static_cast<int>(violation.dstLoc.line))
        return fail("the focused violation did not open its own source");
    auto* restore = paths->findChild<QPushButton*>(QStringLiteral("restorePathFilters"));
    if (!restore || restore->isHidden())
        return fail("there is no visible way back to the saved filters");
    selections.clear();
    emit paths->details()->anchorClicked(QUrl(QStringLiteral("path:%1").arg(*second)));
    if (visibleIds() != std::vector{*second} || schematic->currentPath() != second || selections != std::vector{*second})
        return fail("a second direct link published an unrelated path");
    restore->click();
    if (visibleIds() != before || paths->currentPath() != previous.id ||
        schematic->currentPath() != previous.id || !restore->isHidden())
        return fail("returning did not restore the original filter and selection");
    paths->showPath(previous.id);
    if (!restore->isHidden() || visibleIds() != before)
        return fail("opening an already visible path replaced its existing filter");

    paths->setBlockerFilter([](const opencdc::cdc::CdcPath&) { return false; });
    paths->showPath(*first);
    restore->click();
    if (paths->visibleRows() != 0 || paths->currentPath() || schematic->currentPath())
        return fail("restoring an empty blocker scope retained a stale path or schematic");
    paths->showPath(*first);
    if (!window.openProject(project) || !restore->isHidden() || paths->currentPath())
        return fail("opening a project retained an earlier focused path");
    std::puts("Verified direct rule path review and restoring filters, selections and schematic state");
    return 0;
}

int runUnsupportedRtlPagesTest(MainWindow& window, const QString& requested) {
    bool ok = false;
    const int count = requested.toInt(&ok);
    if (!ok || count < 101 || count > 6000)
        return fail("specify 101 to 6000 unsupported RTL references");
    constexpr int pageSize = 100;
    const QTemporaryDir dir;
    const auto write = [&](const QString& name, const QByteArray& contents) {
        QFile file(dir.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
    };
    QByteArray rtl = "module sub(input logic clk_a, d);\nlogic r;\nalways_ff @(posedge clk_a) r <= d;\nendmodule\n"
                     "module top(input logic clk_a, clk_b, d, output logic [" + QByteArray::number(count - 1) + ":0] q);\n";
    for (int i = 0; i < count; ++i) {
        const auto index = QByteArray::number(i);
        rtl += "sub s" + index + "(.clk_a(clk_a), .d(d));\n"
               "always_ff @(posedge clk_b) q[" + index + "] <= s" + index + ".r;\n";
    }
    rtl += "endmodule\n";
    const auto project = dir.filePath(QStringLiteral("unsupported.ocdc.json"));
    if (!dir.isValid() || !write(QStringLiteral("design.sv"), rtl) ||
        !write(QStringLiteral("unsupported.ocdc.json"),
               R"({"format":"opencdc-project","version":1,"top":"top","sources":["design.sv"]})") ||
        !window.openProject(project))
        return fail("could not set up the unsupported RTL report fixture");

    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    if (!run || !report)
        return fail("the Run action or Report view is missing");
    QElapsedTimer timer;
    timer.start();
    const auto result = runDesktopAnalysis(window, *run);
    std::printf("Unsupported RTL report ready for %d rows: %lld ms\n", count, static_cast<long long>(timer.elapsed()));
    if (!result || !result->design || result->design->unsupported.size() != static_cast<std::size_t>(count))
        return fail("the fixture did not produce the expected coverage findings");
    const auto links = [report](const QString& scheme) {
        QStringList urls;
        for (auto block = report->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QUrl link(it.fragment().charFormat().anchorHref());
                if (link.scheme() == scheme)
                    urls << link.path();
            }
        return urls;
    };
    const auto blockers = links(QStringLiteral("opencdc-blocker"));
    const auto pageScheme = QStringLiteral("opencdc-unsupported-page");
    const auto rowScheme = QStringLiteral("opencdc-unsupported");
    const auto activate = [report](const QString& scheme, const QString& target) {
        emit report->anchorClicked(QUrl(scheme + u':' + target));
    };
    const auto checkPage = [&](int page) {
        const auto first = page * pageSize;
        const auto rows = links(rowScheme);
        if (rows.size() != std::min(pageSize, count - first))
            return false;
        for (qsizetype i = 0; i < rows.size(); ++i)
            if (rows.at(i) != QString::number(first + i))
                return false;
        return true;
    };
    if (!blockers.contains(QStringLiteral("unsupported-rtl")) || !checkPage(0) ||
        !links(pageScheme).contains(QStringLiteral("1")))
        return fail("the unsupported RTL report did not bound its first page and expose later rows");
    const auto lastPage = (count - 1) / pageSize;
    for (int page = 1; page <= lastPage; ++page) {
        activate(pageScheme, QString::number(page));
        if (!checkPage(page))
            return fail("an unsupported RTL page lost its global row links");
    }
    activate(pageScheme, QString::number(lastPage + 1));
    activate(pageScheme, QStringLiteral("-1"));
    if (!checkPage(lastPage) || !links(pageScheme).contains(QStringLiteral("0")) ||
        !report->toPlainText().contains(QStringLiteral("Analysis stages")))
        return fail("invalid pagination changed the report or removed its surrounding context");
    activate(rowScheme, QString::number(count - 1));
    const auto& location = result->design->unsupported.back().loc;
    if (window.sourceViewer()->currentFile() != QString::fromStdString(location.file) ||
        window.sourceViewer()->highlightedLine() != static_cast<int>(location.line))
        return fail("the last unsupported RTL link did not open its own source line");

    QFile exported(dir.filePath(QStringLiteral("report.html")));
    if (!window.exportHtmlReport(exported.fileName()).isEmpty() || !exported.open(QIODevice::ReadOnly) ||
        exported.readAll().count("<tr><td>IR-UNSUPPORTED-EXPR</td>") != count)
        return fail("the HTML export did not retain all unsupported RTL rows");
    const auto rerun = runDesktopAnalysis(window, *run);
    if (!rerun || rerun == result || !checkPage(0))
        return fail("rerunning analysis did not reset the unsupported RTL page");
    if (!window.openProject(project))
        return fail("could not clear the unsupported RTL report");
    activate(pageScheme, QString::number(lastPage));
    if (!report->toPlainText().isEmpty())
        return fail("a stale link reopened the cleared unsupported RTL report");
    std::puts("Verified bounded unsupported RTL pages, every source link and complete HTML export");
    return 0;
}

int runSynchronizerPagesTest(MainWindow& window, const QString& advancedProject) {
    constexpr int count = 305;
    constexpr int pageSize = 100;
    const QTemporaryDir dir;
    const auto write = [&](const QString& name, const QByteArray& contents) {
        QFile file(dir.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
    };
    QByteArray rtl = R"(module lane(input wire a, b, d, output reg q);
reg launch;
(* ASYNC_REG = "TRUE" *) reg meta;
always @(posedge a) launch <= d;
always @(posedge b) begin meta <= launch; q <= meta; end
endmodule
module top(input wire clk_a, clk_b, d, output wire [)" + QByteArray::number(count - 1) + ":0] q);\n";
    for (int i = 0; i < count; ++i) {
        const auto n = QByteArray::number(i);
        rtl += "lane u" + n + "(clk_a, clk_b, d, q[" + n + "]);\n";
    }
    rtl += "endmodule\n";
    const auto project = dir.filePath(QStringLiteral("structures.ocdc.json"));
    if (!dir.isValid() || !write(QStringLiteral("design.v"), rtl) ||
        !write(QStringLiteral("clocks.sdc"), R"(create_clock -name clk_a -period 10 [get_ports clk_a]
create_clock -name clk_b -period 13 [get_ports clk_b]
set_clock_groups -asynchronous -group clk_a -group clk_b
)") ||
        !write(QStringLiteral("structures.ocdc.json"),
               R"({"format":"opencdc-project","version":1,"top":"top","sources":["design.v"],"constraints":["clocks.sdc"]})") ||
        !window.openProject(project))
        return fail("could not set up the synchronizer report fixture");

    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    if (!run || !report)
        return fail("the Run action or Report view is missing");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || result->cdc->structures.size() != count || result->cdc->paths.size() != count)
        return fail("the fixture did not produce 305 individual synchronizers");
    const auto links = [report](const QString& scheme) {
        QStringList targets;
        for (auto block = report->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QUrl link(it.fragment().charFormat().anchorHref());
                if (link.scheme() == scheme)
                    targets << link.path();
            }
        return targets;
    };
    const auto pageScheme = QStringLiteral("opencdc-structure-page");
    const auto rowScheme = QStringLiteral("opencdc-structure");
    const auto activate = [report](const QString& scheme, int index) {
        emit report->anchorClicked(QUrl(scheme + u':' + QString::number(index)));
    };
    const auto checkPage = [&](int page) {
        const auto first = page * pageSize;
        const auto rows = links(rowScheme);
        if (rows.size() != std::min(pageSize, count - first))
            return false;
        for (qsizetype i = 0; i < rows.size(); ++i)
            if (rows.at(i) != QString::number(first + i))
                return false;
        return true;
    };
    if (!checkPage(0) || !links(pageScheme).contains(QStringLiteral("1")) ||
        !report->toPlainText().contains(QStringLiteral("Showing synchronizer structures 1–100 of 305")))
        return fail("the large report hides individual synchronizer structures");
    const auto lastPage = (count - 1) / pageSize;
    for (int page = 1; page <= lastPage; ++page) {
        activate(pageScheme, page);
        if (!checkPage(page))
            return fail("a synchronizer page lost its global structure links");
    }
    activate(pageScheme, lastPage + 1);
    activate(pageScheme, -1);
    if (!checkPage(lastPage) || !links(pageScheme).contains(QStringLiteral("0")) ||
        !report->toPlainText().contains(QStringLiteral("Analysis stages")))
        return fail("invalid synchronizer pagination changed the report");

    window.show();
    auto* pathDock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    auto* paths = window.pathView();
    auto* restore = paths->findChild<QPushButton*>(QStringLiteral("restorePathFilters"));
    if (!pathDock || !restore)
        return fail("the path dock or return control is missing");
    const auto before = paths->currentPath();
    pathDock->hide();
    activate(rowScheme, count);
    activate(rowScheme, -1);
    if (!pathDock->isHidden() || paths->currentPath() != before)
        return fail("an invalid synchronizer link changed the path review");
    activate(rowScheme, count - 1);
    const auto lastPath = result->cdc->structures.back().paths.front();
    if (pathDock->isHidden() || paths->visibleRows() != 1 || paths->currentPath() != lastPath ||
        window.schematicView()->currentPath() != lastPath || restore->isHidden())
        return fail("the last synchronizer link did not open its own path");
    restore->click();
    if (paths->visibleRows() != count || paths->currentPath() != before || !restore->isHidden() ||
        !checkPage(lastPage))
        return fail("leaving a structure did not restore the earlier path review and report page");

    QFile exported(dir.filePath(QStringLiteral("report.html")));
    if (!window.exportHtmlReport(exported.fileName()).isEmpty() || !exported.open(QIODevice::ReadOnly))
        return fail("could not read the exported synchronizer report");
    const auto html = exported.readAll();
    for (const auto& structure : result->cdc->structures)
        if (html.count("<tr><td>S" + QByteArray::number(structure.id) + "</td>") != 1)
            return fail("the HTML export did not retain each synchronizer structure");
    activate(rowScheme, count - 1);
    const auto rerun = runDesktopAnalysis(window, *run);
    if (!rerun || rerun == result || !checkPage(0) || !restore->isHidden() ||
        paths->visibleRows() != count || paths->currentPath() != before)
        return fail("rerunning analysis did not reset the synchronizer page and temporary filter");
    if (!window.openProject(advancedProject))
        return fail("could not open the multi-path synchronizer fixture");
    activate(pageScheme, lastPage);
    activate(rowScheme, count - 1);
    if (!report->toPlainText().isEmpty() || paths->currentPath())
        return fail("stale synchronizer links reopened cleared results");
    const auto advanced = runDesktopAnalysis(window, *run);
    if (!advanced || !advanced->cdc)
        return fail("the multi-path synchronizer fixture did not analyze");
    const auto& structures = advanced->cdc->structures;
    if (!links(pageScheme).isEmpty() || links(rowScheme).size() != static_cast<qsizetype>(structures.size()))
        return fail("the small report lost the multi-path synchronizer detail");
    paths->setTextFilter(QStringLiteral("no_matching_synchronizer_fixture_signal"));
    for (auto type : {opencdc::cdc::SyncType::AsyncFifo, opencdc::cdc::SyncType::Handshake}) {
        const auto multi = std::ranges::find(structures, type, &opencdc::cdc::SyncStructure::type);
        if (multi == structures.end() || multi->paths.size() < 2)
            return fail("the fixture is missing a multi-path FIFO or handshake");
        activate(rowScheme, static_cast<int>(multi->id));
        std::vector<std::size_t> visible;
        const auto* model = paths->table()->model();
        for (int row = 0; row < model->rowCount(); ++row)
            visible.push_back(model->index(row, 0).data(Qt::UserRole).toULongLong());
        auto expected = multi->paths;
        std::ranges::sort(expected);
        std::ranges::sort(visible);
        if (visible != expected || !paths->currentPath() ||
            window.schematicView()->currentPath() != paths->currentPath())
            return fail("the structure filter did not show every member of the multi-path synchronizer");
    }
    restore->click();
    if (paths->visibleRows() != 0 || paths->currentPath() || window.schematicView()->currentPath())
        return fail("leaving a multi-path structure did not restore the empty filter");
    std::puts("Verified synchronizer report pagination, exact structure membership and complete HTML export");
    return 0;
}

int runStructurePathPreviewTest(MainWindow& window, const QString& project) {
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run || !window.openProject(project))
        return fail("could not open the structure path preview fixture");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc)
        return fail("the structure path preview fixture did not analyze");

    const auto& structures = result->cdc->structures;
    const auto grayWithPaths = [&](std::size_t count) {
        return std::ranges::find_if(structures, [count](const auto& structure) {
            return structure.type == opencdc::cdc::SyncType::Gray && structure.paths.size() == count;
        });
    };
    constexpr std::size_t previewSize = 8;
    const auto narrow = grayWithPaths(previewSize);
    const auto wide = grayWithPaths(256);
    if (narrow == structures.end() || wide == structures.end())
        return fail("the fixture must produce separate Gray structures of 8 and 256 paths");

    auto* paths = window.pathView();
    auto* details = paths->details();
    auto* restore = paths->findChild<QPushButton*>(QStringLiteral("restorePathFilters"));
    if (!restore)
        return fail("the path filter restoration control is missing");
    const auto structureLinks = [details] {
        std::vector<QUrl> links;
        for (auto label = details->document()->begin(); label.isValid(); label = label.next()) {
            if (label.text() != QStringLiteral("Structure"))
                continue;
            if (const auto* table = QTextCursor(label).currentTable()) {
                const auto cell = table->cellAt(table->cellAt(label.position()).row(), 1);
                const auto end = cell.lastCursorPosition().position();
                for (auto block = cell.firstCursorPosition().block(); block.isValid() && block.position() <= end;
                     block = block.next()) {
                    for (auto it = block.begin(); !it.atEnd(); ++it) {
                        const auto href = it.fragment().charFormat().anchorHref();
                        if (!href.isEmpty())
                            links.emplace_back(href);
                    }
                }
                break;
            }
        }
        return links;
    };
    const auto hasPreview = [](const std::vector<QUrl>& links, const opencdc::cdc::SyncStructure& structure) {
        if (links.size() < previewSize)
            return false;
        for (std::size_t i = 0; i < previewSize; ++i)
            if (links[i] != QUrl(QStringLiteral("path:%1").arg(structure.paths[i])))
                return false;
        return true;
    };
    const auto lastPath = wide->paths.back();
    paths->setTextFilter(QString::fromStdString(result->cdc->paths.at(lastPath).dstName));
    if (paths->visibleRows() != 1 || paths->currentPath() != lastPath)
        return fail("the fixture did not narrow the path list to its final Gray member");
    const auto links = structureLinks();
    if (links.size() != previewSize + 1 || !hasPreview(links, *wide)) {
        std::fprintf(stderr, "The wide structure detail rendered %zu path links\n", links.size());
        return fail("the wide structure detail did not bound its preview");
    }
    const auto allPaths = links.back();
    if (allPaths != QUrl(QStringLiteral("structure:%1").arg(wide->id)) ||
        !details->toPlainText().contains(QStringLiteral("View all 256 structure paths")))
        return fail("the wide structure detail is missing its complete membership link");

    emit details->anchorClicked(QUrl(QStringLiteral("structure:%1").arg(narrow->id)));
    if (paths->visibleRows() != 1 || !restore->isHidden())
        return fail("a structure link could open a group unrelated to the selected path");
    emit details->anchorClicked(allPaths);
    auto expected = wide->paths;
    std::ranges::sort(expected);
    std::vector<std::size_t> visible;
    const auto* model = paths->table()->model();
    for (int row = 0; row < model->rowCount(); ++row)
        visible.push_back(model->index(row, 0).data(Qt::UserRole).toULongLong());
    std::ranges::sort(visible);
    if (visible != expected || paths->currentPath() != lastPath || restore->isHidden() ||
        window.schematicView()->currentPath() != lastPath)
        return fail("opening the complete structure lost a member or the current selection");
    paths->showPath(wide->paths.front());
    emit details->anchorClicked(allPaths);
    if (paths->visibleRows() != static_cast<int>(wide->paths.size()) ||
        paths->currentPath() != wide->paths.front() ||
        window.schematicView()->currentPath() != wide->paths.front())
        return fail("reopening the complete structure reset the selected path");
    restore->click();
    if (paths->visibleRows() != 1 || paths->currentPath() != lastPath || !restore->isHidden() ||
        window.schematicView()->currentPath() != lastPath)
        return fail("leaving the structure did not restore the former filter, path and schematic");

    paths->setTextFilter({});
    paths->showPath(narrow->paths.front());
    const auto narrowLinks = structureLinks();
    if (narrowLinks.size() != previewSize || !hasPreview(narrowLinks, *narrow))
        return fail("the boundary-size structure lost direct path links");
    emit details->anchorClicked(narrowLinks.back());
    if (paths->currentPath() != narrow->paths.back())
        return fail("a direct link in the small preview did not select the correct path");
    if (!window.openProject(project))
        return fail("could not clear the previous structure fixture result");
    emit details->anchorClicked(allPaths);
    if (paths->currentPath() || !restore->isHidden())
        return fail("a stale structure link reopened cleared results");
    std::puts("Verified bounded structure paths, complete membership and restored review");
    return 0;
}

int runSchematicIndexTest(const QString& project) {
    const auto config = opencdc::engine::loadProjectFile(opencdc::fromUtf8(project.toStdString()));
    if (!config)
        return fail("could not open the schematic index fixture");
    opencdc::NullProgressSink sink;
    const auto result = opencdc::engine::AnalysisSession{}.run(config.value(), sink, opencdc::CancellationToken{});
    if (!result || !result->cdc || result->hasErrors())
        return fail("the schematic index fixture did not analyze");

    opencdc::gui::SchematicView view;
    auto* png = view.findChild<QToolButton*>(QStringLiteral("exportSchematicPng"));
    auto* svg = view.findChild<QToolButton*>(QStringLiteral("exportSchematicSvg"));
    if (!png || !svg)
        return fail("the schematic export controls are missing");
    QElapsedTimer timer;
    timer.start();
    view.setResult(result, opencdc::engine::reportProjectPaths(config.value()));
    const auto publication = static_cast<long long>(timer.nsecsElapsed() / 1000);
    timer.restart();
    view.showPath(0);
    const auto firstDrawing = static_cast<long long>(timer.nsecsElapsed() / 1000);
    const auto& cdc = *result->cdc;
    if (!cdc.paths.empty()) {
        const auto& path = cdc.paths.front();
        const auto& drawing = view.schematic();
        if (view.currentPath() != path.id || !drawing.find(path.srcName) || !drawing.find(path.dstName) ||
            view.drawnNodes() == 0 || !png->isEnabled() || !svg->isEnabled())
            return fail("the first schematic did not open with its analysis endpoints");
        const auto bytes = opencdc::schematic::toSvg(drawing, cdc);
        const auto digest = QCryptographicHash::hash(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())),
                                                     QCryptographicHash::Sha256);
        std::printf("Schematic index SVG SHA-256: %s\n", digest.toHex().constData());
    }
    else if (view.currentPath() || view.drawnNodes() || view.drawnEdges() || png->isEnabled() || svg->isEnabled())
        return fail("an analysis without crossings incorrectly enabled schematic export");

    auto empty = std::make_shared<opencdc::engine::AnalysisResult>();
    empty->cdc = std::make_shared<opencdc::cdc::CdcResult>();
    view.setResult(std::move(empty), {});
    view.showPath(0);
    if (view.currentPath() || view.drawnNodes() || view.drawnEdges() || png->isEnabled() || svg->isEnabled())
        return fail("an empty result retained the previous drawing or its export controls");

    std::printf("Schematic index: %zu nodes, %zu paths, publication %lld us, first path %lld us\n",
                cdc.nodes.size(), cdc.paths.size(), publication, firstDrawing);
    std::puts("Verified first schematic, empty results and export control reset");
    return 0;
}

int runSchematicPathBudgetTest(MainWindow& window, const QString& project) {
    using namespace opencdc::schematic;
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run || !window.openProject(project))
        return fail("could not open the schematic path limit fixture");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc)
        return fail("the schematic path limit fixture did not analyze");
    const auto& cdc = *result->cdc;
    const auto wide = std::ranges::max_element(cdc.structures, {}, [](const auto& structure) {
        return structure.paths.size();
    });
    const auto narrow = std::ranges::find_if(cdc.structures, [](const auto& structure) {
        return structure.paths.size() == 8;
    });
    const BuildOptions defaults;
    if (wide == cdc.structures.end() || narrow == cdc.structures.end() || wide->paths.size() <= defaults.maxPaths)
        return fail("the fixture is missing the large and small synchronizer groups");

    const SchematicFactory factory(cdc);
    const SvgRenderer renderer(cdc);
    QCryptographicHash signatures(QCryptographicHash::Sha256);
    for (const auto* group : {&*narrow, &*wide}) {
        const auto focus = group->paths.back();
        for (auto budget : {std::size_t{0}, std::size_t{1}, group == &*narrow ? group->paths.size() : defaults.maxPaths}) {
            const BuildOptions options{budget};
            auto drawing = factory.build(focus, options);
            auto expected = group->paths;
            std::erase(expected, focus);
            expected.insert(expected.begin(), focus);
            const bool truncated = expected.size() > budget;
            expected.resize(std::min(expected.size(), budget));
            if (drawing.paths != expected || drawing.truncated != truncated || drawing.focusPath != focus)
                return fail("the drawing did not preserve path order or the exact truncation boundary");
            if (budget != 0) {
                layout(drawing);
                const auto svg = renderer.render(drawing);
                signatures.addData(QByteArrayView(svg.data(), static_cast<qsizetype>(svg.size())));
            }
        }
    }

    constexpr std::size_t repetitions = 160;
    QElapsedTimer timer;
    timer.start();
    for (std::size_t i = 0; i < repetitions; ++i) {
        const auto focus = wide->paths[wide->paths.size() - 1 - i % wide->paths.size()];
        const auto drawing = factory.build(focus);
        if (drawing.paths.size() != defaults.maxPaths || drawing.paths.front() != focus ||
            !drawing.truncated || drawing.nodes.empty())
            return fail("a large structure escaped the schematic path limit");
    }
    const auto elapsed = static_cast<long long>(timer.nsecsElapsed() / 1000);
    std::printf("Schematic path limit: %zu members, %zu builds in %lld us\n", wide->paths.size(), repetitions, elapsed);
    std::printf("Schematic SVG SHA-256: %s\n", signatures.result().toHex().constData());
    std::puts("Verified schematic path order, complete pin evidence and exact truncation");
    return 0;
}

int runBackgroundReportExportTest(MainWindow& window, const QString& project) {
    using opencdc::gui::AnalysisReportFormat;
    const QTemporaryDir dir;
    const auto manifest = dir.filePath(QStringLiteral("active.ocdc.json"));
    if (!dir.isValid() || !window.openProject(project) || !window.saveProjectAs(manifest))
        return fail("could not prepare the background report export fixture");
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run)
        return fail("could not find the Run action");
    auto* jsonAction = window.findChild<QAction*>(QStringLiteral("exportJsonReport"));
    if (!jsonAction)
        return fail("the desktop File menu does not offer JSON report export");
    if (jsonAction->isEnabled())
        return fail("JSON export was enabled without an analysis result");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || !result->clocks || !jsonAction->isEnabled())
        return fail("the report export fixture did not produce exportable results");
    window.show();
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    auto* pool = QThreadPool::globalInstance();
    const int threadCount = pool->maxThreadCount();
    const auto html = dir.filePath(QStringLiteral("analysis.html"));
    const auto other = dir.filePath(QStringLiteral("second.html"));
    pool->setMaxThreadCount(1);
    const auto gate = std::make_shared<QSemaphore>();
    pool->start([gate] { gate->acquire(); });
    const auto requested = window.startReportExport(AnalysisReportFormat::Html, html);
    const bool pending = requested.isEmpty() && !QFileInfo::exists(html) && !run->isEnabled() &&
                         window.lastResult() == result && !window.openProject(project) &&
                         !window.startReportExport(AnalysisReportFormat::Html, other).isEmpty() &&
                         !window.exportHtmlReport(other).isEmpty();
    bool processed = false;
    QObject timerContext;
    QTimer::singleShot(0, &timerContext, [&] {
        processed = window.isVisible() && !QFileInfo::exists(html);
        gate->release();
    });
    const auto completed = waitForDesktopCondition([&] { return run->isEnabled(); });
    gate->release();
    pool->setMaxThreadCount(threadCount);
    if (!pending || !processed || !completed || !read(html).contains("Strict CDC") || QFileInfo::exists(other))
        return fail("report export did not queue the write and keep the window responsive");

    const auto original = read(manifest);
    if (original.isEmpty() || !window.startReportExport(AnalysisReportFormat::Html, manifest).isEmpty() ||
        window.close() || !waitForDesktopCondition([&] { return run->isEnabled(); }) || !window.isVisible() ||
        read(manifest) != original || window.lastResult() != result)
        return fail("a rejected report export did not preserve the protected project and open window");
    const auto* messages = window.messageTable()->model();
    if (messages->index(messages->rowCount() - 1, 1).data().toString() != QStringLiteral("REPORT-EXPORT"))
        return fail("the rejected report destination did not produce an export diagnostic");

    const auto json = dir.filePath(QStringLiteral("cdc-report.json"));
    pool->setMaxThreadCount(1);
    const auto jsonGate = std::make_shared<QSemaphore>();
    pool->start([jsonGate] { jsonGate->acquire(); });
    const bool selectedDestination = chooseSaveDestination(json, [&] { jsonAction->trigger(); });
    const bool jsonQueued = selectedDestination && !jsonAction->isEnabled() && !run->isEnabled() &&
                            !QFileInfo::exists(json) && window.lastResult() == result;
    jsonGate->release();
    pool->setMaxThreadCount(threadCount);
    if (!jsonQueued || !waitForDesktopCondition([&] { return jsonAction->isEnabled(); }))
        return fail("the File menu did not queue JSON evidence export in the background");

    const auto jsonBytes = read(json);
    QJsonParseError parseError;
    const auto evidence = QJsonDocument::fromJson(jsonBytes, &parseError).object();
    if (parseError.error != QJsonParseError::NoError) {
        std::fprintf(stderr, "JSON parse error: %s\n", qPrintable(parseError.errorString()));
        return fail("the desktop export did not write valid JSON");
    }
    const auto expected = opencdc::engine::evaluateAcceptance(*result);
    const auto acceptance = evidence.value(QStringLiteral("acceptance")).toObject();
    const auto clockAnalysis = evidence.value(QStringLiteral("clockAnalysis")).toObject();
    const auto clockCount = static_cast<qsizetype>(result->clocks->clocks.size());
    const auto relationCount = clockCount * (clockCount - 1) / 2;
    if (evidence.value(QStringLiteral("format")).toString() != QString::fromLatin1(opencdc::engine::kResultFormatName) ||
        evidence.value(QStringLiteral("formatVersion")).toInt() != opencdc::engine::kResultFormatVersion ||
        evidence.value(QStringLiteral("startedAtUtc")).toString() != QString::fromStdString(result->startedAtUtc) ||
        clockAnalysis.value(QStringLiteral("clocks")).toArray().size() != clockCount ||
        clockAnalysis.value(QStringLiteral("relations")).toArray().size() != relationCount ||
        evidence.value(QStringLiteral("diagnostics")).toArray().size() != static_cast<qsizetype>(result->diagnostics.size()) ||
        evidence.value(QStringLiteral("cdc")).toObject().value(QStringLiteral("paths")).toArray().size() !=
            static_cast<qsizetype>(result->cdc->paths.size()) ||
        acceptance.value(QStringLiteral("policyVersion")).toInt() != opencdc::engine::AcceptanceResult::policyVersion ||
        acceptance.value(QStringLiteral("passed")).toBool(!expected.passed()) != expected.passed() ||
        acceptance.value(QStringLiteral("blockers")).toArray().size() != static_cast<qsizetype>(expected.blockers.size()))
        return fail("the JSON export omitted the displayed analysis or Strict CDC evidence");

    const auto alias = dir.filePath(QStringLiteral("protected-input.json"));
    if (!QFile::link(manifest, alias) || !window.startReportExport(AnalysisReportFormat::Json, alias).isEmpty() ||
        !waitForDesktopCondition([&] { return jsonAction->isEnabled(); }) || read(manifest) != original ||
        read(alias) != original || window.lastResult() != result ||
        messages->index(messages->rowCount() - 1, 1).data().toString() != QStringLiteral("REPORT-EXPORT"))
        return fail("JSON export did not protect an aliased project manifest");
    if (!window.startReportExport(AnalysisReportFormat::Json, json).isEmpty() ||
        !waitForDesktopCondition([&] { return jsonAction->isEnabled(); }) || read(json) != jsonBytes)
        return fail("replacing an existing JSON report did not retain the full result");
    std::puts("Verified desktop JSON menu, acceptance evidence and atomic export protection");

    const auto sdc = dir.filePath(QStringLiteral("suggested.sdc"));
    if (!window.startReportExport(AnalysisReportFormat::Sdc, sdc).isEmpty() ||
        !waitForDesktopCondition([&] { return run->isEnabled(); }) || read(sdc).isEmpty())
        return fail("suggested constraints were not published by the background export");

    QApplication::setQuitOnLastWindowClosed(false);
    pool->setMaxThreadCount(1);
    const auto closeGate = std::make_shared<QSemaphore>();
    pool->start([closeGate] { closeGate->acquire(); });
    const bool waitForClose = window.startReportExport(AnalysisReportFormat::Csv, dir.path()).isEmpty() &&
                              !window.close() && window.isVisible();
    closeGate->release();
    pool->setMaxThreadCount(threadCount);
    if (!waitForClose || !waitForDesktopCondition([&] { return !window.isVisible(); }))
        return fail("closing did not wait for the background CSV export");
    for (const auto& report : opencdc::engine::kCsvReports)
        if (read(dir.filePath(QString::fromLatin1(report.name))).isEmpty())
            return fail("a CSV report was missing after deferred close");
    std::puts("Verified background report export, input protection and deferred close");
    return 0;
}

int runProjectReadCapacityTest(MainWindow& window, const QString& project, bool retireInputs = false) {
    QTemporaryDir dir;
    auto* run = window.findChild<QAction*>("runAnalysis");
    auto* cancel = window.findChild<QAction*>("cancelAnalysis");
    auto* status = window.findChild<QLabel*>("analysisStatus");
    auto* controller = window.controller();
    if (!dir.isValid() || !run || !cancel || !status || !window.openProject(project))
        return fail("cannot prepare the project read capacity test");
    window.show();
    const auto previous = runDesktopAnalysis(window, *run);
    if (!previous || !previous->cdc)
        return fail("missing previous result for read capacity recovery");
    QStringList pipes;
    std::vector<std::unique_ptr<QFile>> writers;
    struct ReleaseBlockedReads {
        const QStringList& pipes;
        ~ReleaseBlockedReads() {
            // Always pair pending FIFO opens, even after a failed assertion.
            std::vector<std::unique_ptr<QFile>> cleanup;
            for (const auto& path : pipes) {
                auto writer = std::make_unique<QFile>(path);
                if (writer->open(QIODevice::ReadWrite))
                    cleanup.push_back(std::move(writer));
            }
        }
    } cleanup{pipes};
    for (int i = 0; i < 4; ++i) {
        const auto pipe = dir.filePath(QStringLiteral("waiting-%1.f").arg(i));
        const auto manifest = dir.filePath(QStringLiteral("pending-%1.ocdc").arg(i));
        QFile json(manifest);
        const auto text = QStringLiteral(R"({"format":"opencdc-project","version":1,"sources":["waiting-%1.f"]})")
                              .arg(i).toUtf8();
        if (::mkfifo(QFile::encodeName(pipe).constData(), 0600) != 0 ||
            !json.open(QIODevice::WriteOnly) || json.write(text) != text.size())
            return fail("cannot prepare a capacity fixture");
        pipes << pipe;
        json.close();
        if (!window.openProjectAndAnalyze(manifest) || !waitForDesktopCondition([&] {
                return cancel->isEnabled() && status->text().contains(QFileInfo(pipe).fileName());
            }))
            return fail("a pending read was not identified before cancellation");
        cancel->trigger();
        if (!waitForDesktopCondition([&] { return !controller->isRunning(); }) || window.lastResult() != previous)
            return fail("cancelling a capacity fixture changed results or left the controller busy");
        if (retireInputs)
            controller->allowFreshProjectInputRead(opencdc::fromUtf8(pipe.toStdString()));
    }
    if (!window.openProjectAndAnalyze(project) ||
        !waitForDesktopCondition([&] { return !controller->isRunning(); }) || window.lastResult() != previous)
        return fail("read capacity exhaustion replaced the previous result or left a busy controller");
    const auto* messages = window.messageTable()->model();
    bool capacityError = false;
    for (int row = 0; row < messages->rowCount(); ++row)
        capacityError |= messages->index(row, 1).data().toString() == QStringLiteral("PRJ-OPEN") &&
                         messages->index(row, 2).data().toString().contains(QStringLiteral("Previous file reads"));
    if (!capacityError)
        return fail("a fifth unresolved read was not rejected with the capacity diagnostic");
    for (const auto& pipe : pipes) {
        auto writer = std::make_unique<QFile>(pipe);
        if (!writer->open(QIODevice::ReadWrite))
            return fail("cannot release a pending read");
        writers.push_back(std::move(writer));
    }
    QElapsedTimer retry;
    retry.start();
    qint64 lastAttempt = -100;
    if (!waitForDesktopCondition([&] {
            if (controller->isRunning())
                return false;
            if (window.lastResult() != previous)
                return window.lastResult() && window.lastResult()->cdc;
            if (retry.elapsed() - lastAttempt >= 50) {
                lastAttempt = retry.elapsed();
                window.openProjectAndAnalyze(project);
            }
            return false;
        }) || window.project()->projectFile != opencdc::fromUtf8(project.toStdString()))
        return fail("read slots did not recover after the pending OS calls returned");
    std::puts(retireInputs
        ? "Verified retired OS reads still consume four slots, capacity errors preserve results, and only completed OS calls release capacity"
        : "Verified four cancelled OS reads are bounded, capacity errors preserve results, and released slots permit analysis");
    return 0;
}

int runProjectReadRetryTest(MainWindow& window, const QString& project) {
    QTemporaryDir dir;
    auto* run = window.findChild<QAction*>("runAnalysis");
    auto* cancel = window.findChild<QAction*>("cancelAnalysis");
    auto* status = window.findChild<QLabel*>("analysisStatus");
    auto* controller = window.controller();
    if (!dir.isValid() || !run || !cancel || !status || !window.openProject(project))
        return fail("cannot prepare the repeated read test");
    const auto write = [](const QString& path, const QByteArray& text) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
    };
    const auto pipe = dir.filePath("shared.f");
    const auto releasePath = dir.filePath("release.fifo");
    const auto manifest = dir.filePath("retry.ocdc");
    if (::mkfifo(QFile::encodeName(pipe).constData(), 0600) != 0 ||
        ::link(QFile::encodeName(pipe).constData(), QFile::encodeName(releasePath).constData()) != 0 ||
        !write(manifest, R"({"format":"opencdc-project","version":1,"top":"retry_top","sources":["shared.f"],"constraints":["clocks.sdc"]})") ||
        !write(dir.filePath("clocks.sdc"), "create_clock -name A -period 10 [get_ports clk_a]\ncreate_clock -name B -period 13 [get_ports clk_b]\nset_clock_groups -asynchronous -group A -group B\nset_input_delay -clock A 0 [get_ports d]\n") ||
        !write(dir.filePath("payload.v"), "module retry_top(input clk_a,clk_b,d,output y);reg a,m,s;always @(posedge clk_a)a<=d;always @(posedge clk_b)begin m<=a;s<=m;end assign y=s;endmodule"))
        return fail("cannot create the repeated read FIFO and replacement fixtures");
    struct ReleaseRead {
        QString path;
        ~ReleaseRead() {
            QFile writer(path);
            // RDWR never waits for a reader, including failure cleanup.
            (void)writer.open(QIODevice::ReadWrite);
        }
    } release{releasePath};
    window.show();
    auto previous = runDesktopAnalysis(window, *run);
    if (!previous || !previous->cdc)
        return fail("missing previous result for the repeated read test");
    const auto waitForInput = [&] {
        return waitForDesktopCondition([&] {
            return controller->isRunning() && cancel->isEnabled() && status->text().contains("shared.f");
        });
    };
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (!window.openProjectAndAnalyze(manifest) || !waitForInput())
            return fail("retrying the same blocked input exhausted read capacity or lost waiting status");
        cancel->trigger();
        if (!waitForDesktopCondition([&] {return !controller->isRunning();}) || window.lastResult() != previous)
            return fail("cancelling a repeated input lost previous results or left a busy worker");
    }
    if (!window.openProjectAndAnalyze(project) ||
        !waitForDesktopCondition([&] {return !controller->isRunning();}) || !window.lastResult() ||
        !window.lastResult()->cdc || window.lastResult() == previous)
        return fail("retries of one blocked input prevented analysis of an unrelated readable project");
    previous = window.lastResult();
    if (!window.openProjectAndAnalyze(manifest) || !waitForInput())
        return fail("cannot wait for a fresh retry before replacing the input");
    // Keep the original pipe alive via its hard link. Replace the requested
    // path before releasing the old open, so stale bytes/inodes cannot pass.
    if (!QFile::remove(pipe) || !write(pipe, "payload.v\n"))
        return fail("cannot replace the blocked file list with current contents");
    QFile writer(releasePath);
    if (!writer.open(QIODevice::ReadWrite) || writer.write("obsolete-and-missing.v\n") < 0 || !writer.flush())
        return fail("cannot release the obsolete pending input");
    if (!waitForDesktopCondition([&] {return !controller->isRunning();}) || !window.lastResult() ||
        window.lastResult() == previous || !window.lastResult()->cdc ||
        window.lastResult()->project.top != "retry_top" || window.lastResult()->hasErrors())
        return fail("a fresh retry reused stale contents or the cancelled request's exception");
    const auto& paths = window.lastResult()->cdc->paths;
    if (!std::ranges::any_of(paths, [](const auto& path) {
            return path.srcName == "retry_top.a" && path.dstName == "retry_top.m" && path.syncStages == 2;
        }))
        return fail("the replacement input did not produce its real two-stage CDC result");
    std::puts("Verified six same-file cancellations preserve capacity and results, unrelated projects remain readable, and retry reads the replacement inode instead of stale bytes or cancellation");
    return 0;
}

int runBlockedProjectReadTest(MainWindow& window, const QString& project) {
    QTemporaryDir dir;
    const auto manifest = dir.filePath("blocked.ocdc");
    const auto nested = dir.filePath("waiting.f");
    const auto write = [](const QString& path, const QByteArray& bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    if (!dir.isValid() || !write(manifest, R"({"format":"opencdc-project","version":1,"sources":["outer.f"]})") ||
        !write(dir.filePath("outer.f"), "-f waiting.f") || ::mkfifo(QFile::encodeName(nested).constData(), 0600) != 0)
        return fail("cannot prepare a nested file list with a blocked open");
    auto* run = window.findChild<QAction*>("runAnalysis");
    auto* cancel = window.findChild<QAction*>("cancelAnalysis");
    auto* status = window.findChild<QLabel*>("analysisStatus");
    auto* controller = window.controller();
    if (!run || !cancel || !status || !window.openProject(project))
        return fail("cannot prepare the blocked project test");
    QApplication::setQuitOnLastWindowClosed(false);
    window.show();
    auto previous = runDesktopAnalysis(window, *run);
    if (!previous || !previous->cdc)
        return fail("missing initial result for the blocked project test");
    for (const bool close : {false, true}) {
        // There is no FIFO writer until after the UI has cancelled or closed.
        // This exercises an OS call already in flight, not just a queued job.
        if (!window.openProjectAndAnalyze(manifest) || !waitForDesktopCondition([&] {
                return status->text().contains("waiting.f") && cancel->isEnabled();
            }))
            return fail("the UI did not identify the file list waiting for access");
        QElapsedTimer elapsed;
        elapsed.start();
        if (close)
            window.close();
        else
            cancel->trigger();
        const auto finished = waitForDesktopCondition([&] { return !controller->isRunning(); });
        const auto delay = elapsed.elapsed();
        if (!finished || delay > 2000 || window.isVisible() == close || window.lastResult() != previous)
            return fail("blocked file access delayed cancellation or replaced the previous result");
        std::printf("Blocked project %s completed in %lld ms.\n", close ? "close" : "cancel",
                    static_cast<long long>(delay));
        if (!close) {
            const auto retry = runDesktopAnalysis(window, *run);
            if (!retry || !retry->cdc || window.lastResult() != retry || retry == previous)
                return fail("a cancelled project read interfered with retry");
            previous = retry;
        }
        // Retry must complete even while the old system call remains blocked.
        QFile writer(nested);
        if (!writer.open(QIODevice::ReadWrite))
            return fail("cannot release the blocked test reader");
        writer.close();
    }
    return 0;
}

int runResetReaderSchematicTest(MainWindow& window, const QString& directory, const QString& screenshot) {
    using namespace opencdc::schematic;
    auto* run = window.findChild<QAction*>("runAnalysis");
    if (!run)
        return fail("missing Run action for reset reader schematic");
    const auto files = QDir(directory).entryList({QStringLiteral("*.ocdc.json")}, QDir::Files, QDir::Name);
    if (files.size() != 60)
        return fail("reset reader schematic needs its 60-project matrix");
    window.show();
    for (const auto& file : files) {
        const auto parts = file.section(u'.', 0, 0).split(u'_');
        const auto tap = parts.value(2).toUInt();
        if (!window.openProject(QDir(directory).filePath(file)))
            return fail("cannot open internal reader schematic fixture");
        const auto result = runDesktopAnalysis(window, *run);
        if (!result || !result->cdc)
            return fail("missing internal reader analysis");
        const auto found = std::ranges::find_if(result->cdc->paths, [](const auto& p) {return p.srcName == "top.rst_n";});
        if (found == result->cdc->paths.end())
            return fail("missing original reset group");
        const auto* readers = result->cdc->internalReadersFor(*found);
        auto* paths = window.pathView();
        paths->showPath(found->id);
        auto* view = window.schematicView();
        view->showPath(found->id);
        const auto& drawing = view->schematic();
        const auto reader = std::ranges::find(drawing.nodes, NodeKind::Reader, &Node::kind);
        if (tap == 3) {
            if (readers || reader != drawing.nodes.end())
                return fail("a final-stage consumer was invented as an intermediate reader");
            continue;
        }
        if (!readers || readers->examples.size() != 1 || reader == drawing.nodes.end())
            return fail("missing exact internal reader endpoint");
        const auto& evidence = readers->examples.front();
        const auto expectedClock = parts[0] == QStringLiteral("foreign") ? "C" :
                                   parts[0] == QStringLiteral("opposite") ? "B (negedge)" : "B";
        const auto expectedStage = "top.s" + std::to_string(tap) + (parts[0] == QStringLiteral("packed") ? "[1]" : "");
        if (evidence.samples != tap || evidence.stageName != expectedStage || reader->clock != expectedClock ||
            reader->loc != result->cdc->nodes[evidence.node].loc || reader->status != found->reviewStatus())
            return fail("reader lost its bit, sample, actual clock, source declaration or review status");
        const auto edge = std::ranges::find(drawing.edges, EdgeKind::Reader, &Edge::kind);
        if (edge == drawing.edges.end() || edge->to != reader->id ||
            drawing.nodes[edge->from].name != "top.s" + std::to_string(tap) ||
            (parts[0] == QStringLiteral("logic")) != edge->label.starts_with("logic:"))
            return fail("reader dependency names the wrong stage or hides combinational wiring");
        const auto svg = toSvg(drawing, *result->cdc);
        if (svg.find("Internal reader examples") == std::string::npos || svg.find("Reader</text>") == std::string::npos)
            return fail("exported SVG omitted reader scope or endpoint");
        auto* canvas = view->findChild<opencdc::gui::SchematicCanvas*>();
        QString sourceFile;
        int sourceLine = 0;
        const auto connection = QObject::connect(view, &opencdc::gui::SchematicView::locationActivated, view,
            [&](const QString& next, int line) {sourceFile = next;sourceLine = line;});
        if (!canvas)
            return fail("missing reader canvas");
        if (canvas->transform().m11() < 0.89)
            return fail("internal reader diagram shrank below its readable scale");
        emit canvas->nodeDoubleClicked(reader->id);
        QObject::disconnect(connection);
        if (sourceFile != QString::fromStdString(reader->loc.file) || sourceLine != static_cast<int>(reader->loc.line))
            return fail("reader endpoint did not navigate to its declaration");
        if (file == QStringLiteral("packed_2_2.ocdc.json") && !screenshot.isEmpty()) {
            if (auto* dock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"))) {dock->show();dock->raise();}
            QApplication::processEvents();
            if (!window.grab().save(screenshot))
                return fail("cannot capture reset reader schematic");
            QFile output(screenshot + QStringLiteral(".svg"));
            if (!output.open(QIODevice::WriteOnly) || output.write(svg.data(), static_cast<qint64>(svg.size())) != static_cast<qint64>(svg.size()))
                return fail("cannot save reset reader SVG");
        }
    }
    std::puts("Verified 60 reset reader schematics: exact samples/bits/pins, actual clock and edge, logic dependencies, source navigation, SVG and final-stage controls");
    return 0;
}

int runEquivalentControlSchematicTest(MainWindow& window, const QString& directory, const QString& screenshot) {
    using namespace opencdc::schematic;
    auto* run = window.findChild<QAction*>("runAnalysis");
    QFile manifest(QDir(directory).filePath(QStringLiteral("verified.json")));
    if (!run || !manifest.open(QIODevice::ReadOnly))
        return fail("missing equivalent-control fixtures or Run action");
    const auto cases = QJsonDocument::fromJson(manifest.readAll()).object().value(QStringLiteral("cases")).toArray();
    if (cases.size() != 182)
        return fail("equivalent-control schematic needs its 182-project matrix");
    window.show();
    for (const auto& fixture : cases) {
        const auto name = fixture.toObject().value(QStringLiteral("name")).toString();
        const auto kind = name.section(u'_', -1);
        const bool equivalent = kind == QStringLiteral("equivalent") || kind == QStringLiteral("composite") ||
                                kind == QStringLiteral("reader") || kind == QStringLiteral("foreign");
        const auto project = QDir(directory).filePath(name + QStringLiteral("/project.ocdc.json"));
        if (!window.openProject(project))
            return fail("cannot open equivalent-control schematic fixture");
        const auto result = runDesktopAnalysis(window, *run);
        if (!result || !result->cdc)
            return fail("missing equivalent-control analysis");
        const auto root = std::ranges::find_if(result->cdc->paths, [](const auto& p) {return p.srcName == "top.rst_n";});
        if (root == result->cdc->paths.end())
            return fail("missing reset path in equivalent-control fixture");
        window.pathView()->showPath(root->id);
        auto* view = window.schematicView();
        view->showPath(root->id);
        const auto& drawing = view->schematic();
        const auto* readers = result->cdc->internalReadersFor(*root);
        const auto count = readers ? std::ranges::count(readers->examples, true, &opencdc::cdc::InternalResetReader::equivalentDataSample) : 0;
        if (count != (equivalent ? 1 : 0))
            return fail("equivalence metadata does not match the fixture");
        const auto stage = std::ranges::find_if(drawing.nodes, [](const auto& n) {return (n.roles & kEquivalentControl) != 0;});
        const auto svg = toSvg(drawing, *result->cdc);
        auto* title = view->findChild<QLabel*>(QStringLiteral("schematicPathSummary"));
        if (!title || title->text().contains(QStringLiteral("no additional sampling stage")) != equivalent ||
            (svg.find("Same data</text>") != std::string::npos) != equivalent)
            return fail("equivalent-control explanation missing or applied to a normal reader");
        if (equivalent) {
            const auto evidence = std::ranges::find(readers->examples, true, &opencdc::cdc::InternalResetReader::equivalentDataSample);
            if (stage == drawing.nodes.end() || stage->kind != NodeKind::Register ||
                stage->name != result->cdc->nodes[evidence->node].name ||
                stage->loc != result->cdc->nodes[evidence->node].loc || endpointLabel(*stage, &*root) != "Same data")
                return fail("equivalent control duplicated or lost its actual register");
            const auto control = std::ranges::find_if(drawing.edges, [&](const auto& e) {
                return e.to == stage->id && e.kind == EdgeKind::Reader;
            });
            const auto chain = std::ranges::find_if(drawing.edges, [&](const auto& e) {
                return e.to == stage->id && e.kind == EdgeKind::Chain;
            });
            if (control == drawing.edges.end() || chain == drawing.edges.end() ||
                control->label.find("SRST = D") == std::string::npos ||
                control->points.front().y == chain->points.front().y || control->points.back().y == chain->points.back().y)
                return fail("data and equivalent-control routes overlap or hide the real control");
            const auto normalReaders = std::ranges::count(drawing.nodes, NodeKind::Reader, &Node::kind);
            if (normalReaders != (kind == QStringLiteral("foreign") ? 1 : 0))
                return fail("equivalent-control view duplicated a stage or discarded a foreign reader");
            auto* canvas = view->findChild<opencdc::gui::SchematicCanvas*>();
            QString source;
            int line = 0;
            const auto connection = QObject::connect(view, &opencdc::gui::SchematicView::locationActivated, view,
                [&](const QString& file, int row) {source = file;line = row;});
            if (!canvas)
                return fail("missing equivalent-control canvas");
            emit canvas->nodeDoubleClicked(stage->id);
            QObject::disconnect(connection);
            if (canvas->transform().m11() < (kind == QStringLiteral("foreign") ? 0.89 : 0.74))
                return fail("equivalent-control diagram became unreadable");
            if (source != QString::fromStdString(stage->loc.file) || line != static_cast<int>(stage->loc.line))
                return fail("reused stage did not navigate to its real source");
        } else if (stage != drawing.nodes.end()) {
            return fail("unproven control received the equivalent badge");
        }
        if (name == QStringLiteral("verilog_2_2_0_3_equivalent") && !screenshot.isEmpty()) {
            if (auto* dock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"))) {dock->show();dock->raise();}
            QApplication::processEvents();
            if (!window.grab().save(screenshot))
                return fail("cannot capture equivalent-control schematic");
            QFile output(screenshot + QStringLiteral(".svg"));
            if (!output.open(QIODevice::WriteOnly) || output.write(svg.data(), static_cast<qint64>(svg.size())) != static_cast<qint64>(svg.size()))
                return fail("cannot save equivalent-control SVG");
        }
    }
    std::puts("Verified 182 equivalent-control schematics: typed proof, reused stages, distinct data/control ports, ordinary readers, source navigation and SVG");
    return 0;
}

bool boundarySourceMatches(opencdc::gui::CdcPathView& view, const QString& label,
                           const std::string& name, const opencdc::SourceLocation* expected) {
    auto* browser = view.details();
    const auto cursor = browser->document()->find(label);
    const auto* table = cursor.currentTable();
    if (cursor.isNull() || !table) {
        std::fprintf(stderr, "Boundary row missing: %s\n", qPrintable(label));
        return false;
    }
    const auto labelCell = table->cellAt(cursor);
    const auto cell = table->cellAt(labelCell.row(), labelCell.column() + 1);
    auto text = cell.firstCursorPosition();
    text.setPosition(cell.lastCursorPosition().position(), QTextCursor::KeepAnchor);
    if (!text.selectedText().contains(QString::fromStdString(name)))
        return false;
    QList<QUrl> links;
    for (auto block = cell.firstCursorPosition().block(); block.isValid() &&
         block.position() <= cell.lastCursorPosition().position(); block = block.next())
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto href = it.fragment().charFormat().anchorHref();
            if (!href.isEmpty())
                links.push_back(QUrl(href));
        }
    if (!expected) {
        const bool valid = links.empty() && text.selectedText().contains(QStringLiteral("source location unavailable"));
        if (!valid)
            std::fprintf(stderr, "Boundary fallback mismatch: %s\n", qPrintable(text.selectedText()));
        return valid;
    }
    if (links.size() != 1 || links.front().scheme() != QStringLiteral("loc") ||
        links.front().path() != QString::number(expected->line) ||
        links.front().fragment(QUrl::FullyDecoded) != QString::fromStdString(expected->file)) {
        std::fprintf(stderr, "Boundary link mismatch: %s (%lld links), expected %s:%u\n",
                     qPrintable(text.selectedText()), static_cast<long long>(links.size()), expected->file.c_str(), expected->line);
        return false;
    }
    QString file;
    int line = -1;
    const auto connection = QObject::connect(&view, &opencdc::gui::CdcPathView::locationActivated, &view,
        [&](const QString& path, int row) {file = path;line = row;});
    emit browser->anchorClicked(links.front());
    QObject::disconnect(connection);
    return file == QString::fromStdString(expected->file) && line == static_cast<int>(expected->line);
}

bool boundaryFallbacksMatch(const opencdc::engine::AnalysisResult& result, const opencdc::cdc::CdcPath& path,
                            const QString& kind) {
    opencdc::gui::CdcPathView view;
    const auto chain = kind == QStringLiteral("data") ? QStringLiteral("Data chain") : QStringLiteral("Reset chain");
    for (int mode = 0; mode < 4; ++mode) {
        auto copy = std::make_shared<opencdc::engine::AnalysisResult>(result);
        auto cdc = std::make_shared<opencdc::cdc::CdcResult>(*result.cdc);
        copy->cdc = cdc;
        auto& limit = kind == QStringLiteral("data") ? cdc->dataRecognitionLimits.at(path.id)
                                                    : cdc->resetRecognitionLimits.at(path.id);
        limit.lastStage += " <&>";
        limit.nextStage += " <&>";
        limit.lastLocation.file += " <&> #?%20 中文";
        limit.nextLocation.file += " <&> #?%20 中文";
        if (mode == 1)
            limit.lastLocation = {};
        else if (mode == 2)
            limit.nextLocation = {};
        else if (mode == 3) {
            auto conflict = cdc->nodes.front();
            conflict.name = limit.lastStage;
            conflict.loc = {"wrong source.v", 999, 1};
            cdc->nodes.push_back(conflict);
        }
        view.setResult(copy);
        view.showPath(path.id);
        if (!boundarySourceMatches(view, chain + QStringLiteral(": last checked stage"), limit.lastStage,
                                   mode == 1 ? nullptr : &limit.lastLocation) ||
            !boundarySourceMatches(view, chain + QStringLiteral(": first unchecked stage"), limit.nextStage,
                                   mode == 2 ? nullptr : &limit.nextLocation))
            return false;
    }
    auto clean = std::make_shared<opencdc::engine::AnalysisResult>(result);
    auto cdc = std::make_shared<opencdc::cdc::CdcResult>(*result.cdc);
    cdc->dataRecognitionLimits.clear();
    cdc->resetRecognitionLimits.clear();
    clean->cdc = cdc;
    view.clear();
    view.setResult(clean);
    view.showPath(path.id);
    return !view.details()->toPlainText().contains(QStringLiteral(": last checked stage")) &&
           !view.details()->toPlainText().contains(QStringLiteral(": first unchecked stage"));
}

bool reviewContextMatches(MainWindow& window, const opencdc::engine::AnalysisResult& result,
                          const opencdc::cdc::CdcPath& path,
                          const opencdc::cdc::ChainRecognitionLimit* limit, const QString& kind) {
    const auto details = window.pathView()->details()->toPlainText();
    const auto tooltip = window.pathView()->table()->currentIndex().siblingAtColumn(1).data(Qt::ToolTipRole).toString();
    if (details.contains(QStringLiteral("Rule status: safe")) || tooltip.contains(QStringLiteral("Rule status: safe")))
        return false;
    if (limit) {
        static bool fallbacksChecked = false;
        if (!fallbacksChecked) {
            if (!boundaryFallbacksMatch(result, path, kind))
                return false;
            fallbacksChecked = true;
        }
        const auto chain = kind == QStringLiteral("data") ? QStringLiteral("Data chain") : QStringLiteral("Reset chain");
        const auto expectedLocation = [&](const std::string& name) -> const opencdc::SourceLocation* {
            for (const auto& node : result.cdc->nodes) {
                if (node.name == name)
                    return &node.loc;
                if (result.view && node.kind == opencdc::cdc::SourceKind::Register && node.width > 1)
                    for (std::uint32_t bit = 0; bit < node.width; ++bit)
                        if (result.view->name({node.first.inst, node.first.net, node.first.bit + bit}) == name)
                            return &node.loc;
            }
            return nullptr;
        };
        for (const auto& [name, role] : {std::pair{limit->lastStage, QStringLiteral("last checked stage")},
                                       std::pair{limit->nextStage, QStringLiteral("first unchecked stage")}}) {
            const auto* location = expectedLocation(name);
            if (!location || !boundarySourceMatches(*window.pathView(), chain + QStringLiteral(": ") + role, name, location))
                return false;
        }
        const auto scope = QStringLiteral("Only the first 64 %1 stages were checked").arg(kind);
        for (const auto& text : {details, tooltip})
            if (!text.contains(scope) || !text.contains(QString::fromStdString(limit->lastStage)) ||
                !text.contains(QString::fromStdString(limit->nextStage)))
                return false;
        opencdc::engine::HtmlReportOptions options;
        options.schematics = false;
        const auto html = opencdc::engine::toHtmlReport(result, options);
        if (html.find("<th>Review reasons</th>") == std::string::npos ||
            html.find(scope.toStdString()) == std::string::npos || html.find("<svg") != std::string::npos)
            return false;
    }
    if (path.singleStageReviewRequired &&
        (!details.contains(QString::fromUtf8(opencdc::cdc::kSingleStageReviewReason.data())) ||
         !tooltip.contains(QString::fromUtf8(opencdc::cdc::kSingleStageReviewReason.data()))))
        return false;
    if ((limit || path.hasUnverifiedProtocol() || path.singleStageReviewRequired) &&
        path.status == opencdc::cdc::AnalysisStatus::Safe &&
        (!details.contains(QStringLiteral("No unwaived rule violations")) ||
         !tooltip.contains(QStringLiteral("No unwaived rule violations"))))
        return false;
    return true;
}

int runDeepResetSchematicTest(MainWindow& window, const QString& directory, const QString& screenshot) {
    using namespace opencdc::schematic;
    auto* run = window.findChild<QAction*>("runAnalysis");
    QFile manifest(QDir(directory).filePath(QStringLiteral("verified.json")));
    if (!run || !manifest.open(QIODevice::ReadOnly))
        return fail("missing deep reset fixtures or Run action");
    const auto cases = QJsonDocument::fromJson(manifest.readAll()).object().value(QStringLiteral("cases")).toArray();
    if (cases.size() != 288)
        return fail("deep reset schematic needs its 288-project matrix");
    window.show();
    for (const auto& fixture : cases) {
        const auto entry = fixture.toObject();
        const auto name = entry.value(QStringLiteral("name")).toString();
        const auto depth = static_cast<unsigned>(entry.value(QStringLiteral("depth")).toInt());
        const auto minimum = static_cast<unsigned>(entry.value(QStringLiteral("minimum")).toInt());
        const auto kind = entry.value(QStringLiteral("kind")).toString();
        const auto project = QDir(directory).filePath(name + QStringLiteral("/project.ocdc.json"));
        if (!window.openProject(project))
            return fail("cannot open deep reset fixture");
        const auto result = runDesktopAnalysis(window, *run);
        if (!result || !result->cdc || result->project.options.minSyncStages != minimum)
            return fail("missing deep reset result or wrong minimum");
        const auto root = std::ranges::find_if(result->cdc->paths, [](const auto& p) {
            return p.srcName == "top.rst_n" && p.syncType == opencdc::cdc::SyncType::ResetSync;
        });
        if (root == result->cdc->paths.end() || root->syncStages != std::min(depth, 64U))
            return fail("deep reset result lost its actual recognized depth");
        if (root->singleStageReviewRequired != (kind == QStringLiteral("early") && minimum == 1))
            return fail("single-stage review was lost on a longer chain");
        window.pathView()->showPath(root->id);
        auto* view = window.schematicView();
        view->showPath(root->id);
        const auto& drawing = view->schematic();
        const auto* limit = result->cdc->resetRecognitionLimitFor(*root);
        if (!reviewContextMatches(window, *result, *root, limit, QStringLiteral("reset")))
            return fail("path details, tooltip and standalone HTML disagree about review scope");
        const bool limited = depth > 64;
        auto* title = view->findChild<QLabel*>(QStringLiteral("schematicPathSummary"));
        const auto svg = toSvg(drawing, *result->cdc);
        if (!title || bool(limit) != limited || title->text().contains(QStringLiteral("Recognition limit:")) != limited ||
            (svg.find("Recognition limit:") != std::string::npos) != limited)
            return fail("recognition bound missing or falsely applied to an exact 64-stage chain");
        if (limit && (limit->stages != 64 || limit->lastStage != root->syncRegisters.back() || limit->nextStage.empty()))
            return fail("recognition bound names the wrong checked prefix or continuation");
        const auto* observed = result->cdc->observedOutputFor(*root);
        const auto expectedObserved = kind == QStringLiteral("early") ? std::max(1U, minimum - 1) : depth;
        const bool shouldObserve = expectedObserved <= 64;
        if (bool(observed) != shouldObserve)
            return fail("an unchecked tail was presented as an observed output");
        if (observed) {
            if (observed->stages.size() != expectedObserved)
                return fail("observed output did not retain its actual stage count");
            const auto summary = opencdc::engine::outputSamplingSummary(*observed, *root, minimum);
            if (!window.pathView()->details()->toPlainText().contains(QString::fromStdString(summary)))
                return fail("deep output details omit configured minimum or full depth");
            const auto output = std::ranges::find(drawing.nodes, NodeKind::Output, &Node::kind);
            if (output == drawing.nodes.end() || output->observedStages != expectedObserved)
                return fail("deep output schematic disagrees with observed evidence");
        }
        auto* canvas = view->findChild<opencdc::gui::SchematicCanvas*>();
        if (!canvas || (drawing.nodes.size() > 8 && depth > 8 && canvas->transform().m11() < 0.89))
            return fail("long reset diagram shrank below its readable scale");
        if (!screenshot.isEmpty() && (name == QStringLiteral("verilog_words_9_8_normal") ||
                                     name == QStringLiteral("verilog_words_65_8_normal"))) {
            if (auto* dock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"))) {dock->show();dock->raise();}
            QApplication::processEvents();
            const auto output = name.contains(QStringLiteral("_65_")) ? screenshot + QStringLiteral(".limit.png") : screenshot;
            if (!window.grab().save(output))
                return fail("cannot capture deep reset diagram");
            QFile image(output + QStringLiteral(".svg"));
            if (!image.open(QIODevice::WriteOnly) || image.write(svg.data(), static_cast<qint64>(svg.size())) != static_cast<qint64>(svg.size()))
                return fail("cannot save deep reset SVG");
        }
    }
    std::puts("Verified 288 deep reset schematics: actual depth, observed output, configured minimum, honest limits and readable long diagrams");
    return 0;
}

int runQualifierClockViewTest(MainWindow& window, const QString& directory, const QString& screenshot) {
    QFile input(QDir(directory).filePath(QStringLiteral("verified.json")));
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run || !input.open(QIODevice::ReadOnly))
        return fail("missing qualifier capture-clock fixtures or Run action");
    const auto cases = QJsonDocument::fromJson(input.readAll()).object().value(QStringLiteral("cases")).toArray();
    if (cases.size() != 320)
        return fail("qualifier capture-clock view needs its 320-project matrix");
    window.show();
    for (const auto& value : cases) {
        const auto fixture = value.toObject();
        const auto name = fixture.value(QStringLiteral("name")).toString();
        const bool qualified = fixture.value(QStringLiteral("qualified")).toBool();
        if (!window.openProject(QDir(directory).filePath(name + QStringLiteral("/project.ocdc.json"))))
            return fail("cannot open qualifier capture-clock view fixture");
        const auto result = runDesktopAnalysis(window, *run);
        if (!result || !result->cdc)
            return fail("missing qualifier capture-clock view result");
        const auto payload = std::ranges::find_if(result->cdc->paths, [](const auto& path) {
            return path.srcName == "top.data" && path.dstName == "top.q" && path.pin == opencdc::cdc::Pin::Data;
        });
        if (payload == result->cdc->paths.end() ||
            (payload->syncType == opencdc::cdc::SyncType::QualifiedData) != qualified)
            return fail("the view fixture did not retain its qualified/unsafe data path");
        const auto expected = qualified ? opencdc::cdc::AnalysisStatus::NeedsReview : opencdc::cdc::AnalysisStatus::Violation;
        window.pathView()->showPath(payload->id);
        auto* schematic = window.schematicView();
        schematic->showPath(payload->id);
        const auto& drawing = schematic->schematic();
        const auto* destination = drawing.find(payload->dstName);
        auto* title = schematic->findChild<QLabel*>(QStringLiteral("schematicPathSummary"));
        const auto text = window.pathView()->details()->toPlainText();
        const auto qualifierEdges = std::ranges::count(drawing.edges, opencdc::schematic::EdgeKind::Qualifier,
                                                       &opencdc::schematic::Edge::kind);
        const auto qualifierNodes = std::ranges::count_if(drawing.nodes, [](const auto& node) {
            return (node.roles & opencdc::schematic::kQualifier) != 0;
        });
        if (payload->reviewStatus() != expected || !destination || destination->status != expected ||
            !title || !title->text().contains(QString::fromStdString(std::string(opencdc::schematic::pathStatusLabel(expected)))) ||
            text.contains(QStringLiteral("Protocol conditions remain unverified")) != qualified ||
            bool(qualifierEdges) != qualified || bool(qualifierNodes) != qualified)
            return fail("details or schematic presented an unrelated qualifier as valid or lost a review status");
        if (qualified) {
            const auto* control = result->cdc->qualifierControlFor(*payload);
            if (!control || !control->complete || !text.contains(QStringLiteral("Qualifier control dependencies")))
                return fail("missing actual qualifier control evidence in details");
            const auto* root = drawing.find(control->root.name);
            if (!root || root->clock != control->root.clock || !root->loc.valid())
                return fail("qualifier root lost its actual sampling clock or source link");
            const bool delayed = fixture.value(QStringLiteral("delayed")).toBool();
            const auto* state = drawing.find("top.delay");
            if (bool(state) != delayed || (state && (!(state->roles & opencdc::schematic::kQualifierState) || !state->loc.valid())))
                return fail("retimed qualifier omitted its physical control register");
            if (delayed && std::ranges::any_of(drawing.edges, [&](const auto& edge) {
                    return edge.kind == opencdc::schematic::EdgeKind::Qualifier && edge.from == root->id &&
                           edge.to == destination->id;
                }))
                return fail("retimed qualifier fabricated a direct control connection to capture");
        }
        if (!qualified && !text.contains(QStringLiteral("CDC-003")))
            return fail("the unsafe data path did not show its own violation");
        if (!screenshot.isEmpty() && (name == QStringLiteral("verilog_0_0_0_independent_hold") ||
                                     name == QStringLiteral("vhdl_1_1_1_generated_mask"))) {
            if (auto* dock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"))) {dock->show();dock->raise();}
            QApplication::processEvents();
            if (!window.grab().save(screenshot + (qualified ? QStringLiteral(".review.png") : QStringLiteral(".violation.png"))))
                return fail("cannot capture qualifier clock review/violation view");
        }
    }
    std::puts("Verified 320 qualifier clock views: actual control FFs and sampling clocks, source links, review/violation status and no fabricated direct control edges");
    return 0;
}

int runDeepDataSchematicTest(MainWindow& window, const QString& directory, const QString& screenshot) {
    using namespace opencdc::schematic;
    auto* run = window.findChild<QAction*>("runAnalysis");
    QFile manifest(QDir(directory).filePath(QStringLiteral("verified.json")));
    if (!run || !manifest.open(QIODevice::ReadOnly))
        return fail("missing deep data fixtures or Run action");
    const auto cases = QJsonDocument::fromJson(manifest.readAll()).object().value(QStringLiteral("cases")).toArray();
    if (cases.size() != 360)
        return fail("deep data schematic needs its 360-project matrix");
    window.show();
    for (const auto& fixture : cases) {
        const auto entry = fixture.toObject();
        const auto name = entry.value(QStringLiteral("name")).toString();
        const auto depth = static_cast<unsigned>(entry.value(QStringLiteral("depth")).toInt());
        const auto minimum = static_cast<unsigned>(entry.value(QStringLiteral("minimum")).toInt());
        const auto kind = entry.value(QStringLiteral("kind")).toString();
        const auto project = QDir(directory).filePath(name + QStringLiteral("/project.ocdc.json"));
        if (!window.openProject(project))
            return fail("cannot open deep data fixture");
        const auto result = runDesktopAnalysis(window, *run);
        if (!result || !result->cdc || result->project.options.minSyncStages != minimum)
            return fail("missing deep data result or wrong minimum");
        const auto root = std::ranges::find_if(result->cdc->paths, [](const auto& p) {
            return p.srcName == "top.a" && p.pin == opencdc::cdc::Pin::Data;
        });
        if (root == result->cdc->paths.end() || root->syncStages != std::min(depth, 64U))
            return fail("deep data result lost its actual recognized depth");
        if (root->singleStageReviewRequired != ((kind == QStringLiteral("early") || kind == QStringLiteral("first")) && minimum == 1))
            return fail("single-stage review was lost on a longer chain");
        if (kind == QStringLiteral("qualified") && depth <= 64 && depth >= minimum) {
            const auto payload = std::ranges::find_if(result->cdc->paths, [](const auto& p) { return p.srcName == "top.payload"; });
            if (payload == result->cdc->paths.end() || payload->syncType != opencdc::cdc::SyncType::QualifiedData ||
                payload->syncStatus != opencdc::cdc::SyncStatus::ProtocolUnverified)
                return fail("qualified data lost its independent protocol review");
        }
        window.pathView()->showPath(root->id);
        auto* view = window.schematicView();
        view->showPath(root->id);
        const auto& drawing = view->schematic();
        const auto* limit = result->cdc->dataRecognitionLimitFor(*root);
        if (!reviewContextMatches(window, *result, *root, limit, QStringLiteral("data")))
            return fail("path details, tooltip and standalone HTML disagree about review scope");
        const bool limited = depth > 64;
        auto* title = view->findChild<QLabel*>(QStringLiteral("schematicPathSummary"));
        const auto svg = toSvg(drawing, *result->cdc);
        if (!title || bool(limit) != limited || title->text().contains(QStringLiteral("Recognition limit:")) != limited ||
            (svg.find("Recognition limit:") != std::string::npos) != limited)
            return fail("recognition bound missing or falsely applied to an exact 64-stage chain");
        if (limit && (limit->stages != 64 || limit->lastStage != root->syncRegisters.back() || limit->nextStage.empty()))
            return fail("recognition bound names the wrong checked prefix or continuation");
        const auto* observed = result->cdc->observedOutputFor(*root);
        const auto expectedObserved = static_cast<unsigned>(entry.value(QStringLiteral("observed")).toInt());
        const bool shouldObserve = expectedObserved <= 64;
        if (bool(observed) != shouldObserve)
            return fail("an unchecked tail was presented as an observed output");
        if (observed) {
            if (observed->stages.size() != expectedObserved)
                return fail("observed output did not retain its actual stage count");
            const auto summary = opencdc::engine::outputSamplingSummary(*observed, *root, minimum);
            if (!window.pathView()->details()->toPlainText().contains(QString::fromStdString(summary)))
                return fail("deep output details omit configured minimum or full depth");
            const auto output = std::ranges::find(drawing.nodes, NodeKind::Output, &Node::kind);
            if (output == drawing.nodes.end() || output->observedStages != expectedObserved)
                return fail("deep output schematic disagrees with observed evidence");
        }
        auto* canvas = view->findChild<opencdc::gui::SchematicCanvas*>();
        if (!canvas || (drawing.nodes.size() > 8 && depth > 8 && canvas->transform().m11() < 0.89))
            return fail("long reset diagram shrank below its readable scale");
        if (!screenshot.isEmpty() && (name == QStringLiteral("verilog_words_9_8_normal") ||
                                     name == QStringLiteral("verilog_words_65_8_normal"))) {
            if (auto* dock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"))) {dock->show();dock->raise();}
            QApplication::processEvents();
            const auto output = name.contains(QStringLiteral("_65_")) ? screenshot + QStringLiteral(".limit.png") : screenshot;
            if (!window.grab().save(output))
                return fail("cannot capture deep data diagram");
            QFile image(output + QStringLiteral(".svg"));
            if (!image.open(QIODevice::WriteOnly) || image.write(svg.data(), static_cast<qint64>(svg.size())) != static_cast<qint64>(svg.size()))
                return fail("cannot save deep data SVG");
        }
    }
    std::puts("Verified 360 deep data schematics: actual depth, observed output, configured minimum, honest limits and readable long diagrams");
    return 0;
}

int runMultistageOutputTest(MainWindow& window, const QString& directory, const QString& screenshot) {
    using namespace opencdc::schematic;
    auto* run = window.findChild<QAction*>("runAnalysis");
    if (!run)
        return fail("missing Run action for multistage output");
    window.show();
    int checked = 0;
    for (unsigned depth = 3; depth <= 8; ++depth) {
        for (const auto* kind : {"data", "reset", "packed"}) {
            for (unsigned tap = 1; tap <= depth + 1; ++tap) {
                const auto name = QStringLiteral("%1_%2_%3.ocdc.json").arg(QString::fromLatin1(kind)).arg(depth).arg(tap);
                if (!window.openProject(QDir(directory).filePath(name)))
                    return fail("cannot open multistage output fixture");
                const auto result = runDesktopAnalysis(window, *run);
                if (!result || !result->cdc || result->cdc->paths.size() != 1)
                    return fail("missing multistage output path");
                const auto& path = result->cdc->paths.front();
                const auto* output = result->cdc->observedOutputFor(path);
                const auto observed = tap > depth ? depth : tap;
                if (!output || output->stages.size() != observed || path.syncStages != depth)
                    return fail("observed and recognized depth disagree with the physical chain");
                const auto expectedRegister = "top.s" + std::to_string(observed);
                const auto& observedRegister = output->stages.back().name;
                if (std::string_view(kind) != "packed" && observedRegister != expectedRegister)
                    return fail("scalar output evidence names the wrong physical register");
                if (std::string_view(kind) == "packed" && observed < depth &&
                    observedRegister != expectedRegister + "[1]")
                    return fail("early packed output evidence replaced the observed bit with the group representative");
                if (observed < depth && output->name != "top.tapped")
                    return fail("early output evidence names a later output");
                auto* paths = window.pathView();
                paths->showPath(path.id);
                const auto details = paths->details()->toPlainText();
                const auto summary = opencdc::engine::outputSamplingSummary(*output, path, depth);
                if (!details.contains(QString::fromStdString(summary)) ||
                    !details.contains(QStringLiteral("Earliest observed output")) ||
                    !details.contains(QString::fromStdString(output->name)) ||
                    !details.contains(QString::fromStdString(output->stages.back().name)) ||
                    !details.contains(QStringLiteral("External interface timing is not verified")))
                    return fail("path details omit actual output samples, required depth or scope");
                auto* view = window.schematicView();
                view->showPath(path.id);
                const auto& drawing = view->schematic();
                const auto node = std::ranges::find(drawing.nodes, NodeKind::Output, &Node::kind);
                if (node == drawing.nodes.end() || node->observedStages != observed || !node->clock.empty())
                    return fail("multistage output schematic has wrong depth or invented receiver clock");
                opencdc::engine::HtmlReportOptions options;
                options.schematics = false;
                if (opencdc::engine::toHtmlReport(*result, options).find(summary) == std::string::npos)
                    return fail("standalone HTML without schematics omits output sample depth");
                if (depth == 3 && tap == 2 && std::string_view(kind) == "data" && !screenshot.isEmpty()) {
                    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
                    if (!dock)
                        return fail("missing CDC Paths panel for output evidence capture");
                    dock->show();
                    dock->raise();
                    QApplication::processEvents();
                    if (!window.grab().save(screenshot))
                        return fail("cannot capture multistage output details");
                }
                ++checked;
            }
        }
    }
    if (checked != 117)
        return fail("multistage output test did not cover all depths and taps");
    std::puts("Verified 117 multistage output detail views and schematics with sample/minimum/chain evidence and standalone HTML");
    return 0;
}

int runOutputObservationTest(MainWindow& window, const QString& directory, const QString& screenshot) {
    using namespace opencdc::schematic;
    auto* run = window.findChild<QAction*>("runAnalysis");
    if (!run)
        return fail("missing Run action for output observation");
    for (const auto* name : {"tap", "clean", "constant", "negative", "default_tap", "reset_tap", "reset_clean",
                              "reset_constant", "packed_lo", "packed_hi", "packed_clean", "packed_constant",
                              "vhdl_tap", "vhdl_clean"}) {
        const auto stem = QString::fromLatin1(name);
        if (!window.openProject(QDir(directory).filePath(stem + QStringLiteral(".ocdc.json"))))
            return fail("cannot open output observation fixture");
        const auto result = runDesktopAnalysis(window, *run);
        if (!result || !result->cdc || result->cdc->paths.size() != 1)
            return fail("missing output observation path");
        const auto& path = result->cdc->paths.front();
        const bool early = stem == QStringLiteral("tap") || stem == QStringLiteral("negative") ||
            stem == QStringLiteral("default_tap") || stem.endsWith(QStringLiteral("_tap")) ||
            stem == QStringLiteral("packed_lo") || stem == QStringLiteral("packed_hi");
        const auto stages = early ? 1U : 2U;
        const auto* observed = result->cdc->observedOutputFor(path);
        if (!observed || observed->stages.size() != stages)
            return fail("output observation lost its actual sample depth");
        auto* paths = window.pathView();
        paths->setTextFilter(QString::fromStdString(observed->name));
        if (paths->visibleRows() != 1 || paths->currentPath() != path.id)
            return fail("search by observed output name lost its synchronizer");
        paths->setTextFilter({});
        auto* view = window.schematicView();
        view->showPath(path.id);
        const auto& drawing = view->schematic();
        const auto output = std::ranges::find(drawing.nodes, NodeKind::Output, &Node::kind);
        if (output == drawing.nodes.end() || output->observedStages != stages || !output->clock.empty() ||
            output->status != path.reviewStatus() || !output->loc.valid())
            return fail("output endpoint lost its stage, review evidence or source location");
        const auto edge = std::ranges::find(drawing.edges, EdgeKind::Output, &Edge::kind);
        if (edge == drawing.edges.end() || edge->to != output->id ||
            drawing.nodes[edge->from].name.find(early ? ".m" : ".s") == std::string::npos)
            return fail("output endpoint is connected to the wrong synchronizer stage");
        const auto svg = toSvg(drawing, *result->cdc);
        const auto label = observedOutputLabel(*observed);
        auto* title = view->findChild<QLabel*>("schematicPathSummary");
        if (!title || !title->text().contains(QString::fromStdString(label).toHtmlEscaped()) ||
            svg.find(label) == std::string::npos)
            return fail("GUI and SVG disagree on output observation");
        QString activatedFile;
        int activatedLine = 0;
        const auto connection = QObject::connect(view, &opencdc::gui::SchematicView::locationActivated, view,
            [&](const QString& file, int line) { activatedFile = file; activatedLine = line; });
        auto* canvas = view->findChild<opencdc::gui::SchematicCanvas*>();
        if (!canvas)
            return fail("missing output observation canvas");
        const auto navigates = [&](const Node& node) {
            activatedFile.clear();
            activatedLine = 0;
            emit canvas->nodeDoubleClicked(node.id);
            return node.loc.valid() && activatedFile == QString::fromStdString(node.loc.file) &&
                   activatedLine == static_cast<int>(node.loc.line);
        };
        if (!navigates(*output))
            return fail("output endpoint did not navigate to its source declaration");
        if (stem == QStringLiteral("clean") || stem == QStringLiteral("reset_clean") ||
            stem == QStringLiteral("vhdl_clean")) {
            if (observed->otherOutputs.size() != 1 || observed->outputsOmitted)
                return fail("a shared second-stage output was lost");
            const auto& other = observed->otherOutputs.front();
            const auto* extra = drawing.find("output:" + other.name);
            window.pathView()->showPath(path.id);
            const auto details = window.pathView()->details()->toPlainText();
            if (!extra || extra->id == output->id || extra->observedStages != stages || !navigates(*extra) ||
                !details.contains(QStringLiteral("Other outputs from this register bit")) ||
                !details.contains(QString::fromStdString(other.name)))
                return fail("an additional output was missing from path details or source navigation");
        }
        QObject::disconnect(connection);
    }
    std::puts("Verified 14 observed output schematics: exact first/second stage, reset bits, constant controls, VHDL, source navigation and SVG");
    if (!window.openProject(QDir(directory).filePath(QStringLiteral("search.ocdc.json"))))
        return fail("cannot open output search fixture");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc || result->cdc->paths.size() != 2)
        return fail("expected two independent synchronizers for output search");
    auto* paths = window.pathView();
    auto* search = paths->findChild<QLineEdit*>(QStringLiteral("cdcPathSearch"));
    if (!search || !search->isClearButtonEnabled())
        return fail("missing CDC path search field");
    const auto selected = [&](const QString& query, const char* destination, const QString& label) {
        search->setText(query);
        const auto id = paths->currentPath();
        return paths->visibleRows() == 1 && id && window.schematicView()->currentPath() == id &&
               result->cdc->paths.at(*id).dstName == destination &&
               paths->details()->toPlainText().simplified().contains(label);
    };
    if (!selected(QStringLiteral(" TOP.TAPS[15] "), "top.m", QStringLiteral("top.taps[15] · Direct output")) ||
        !selected(QStringLiteral("taps[8]"), "top.m", QStringLiteral("top.taps[8] · Direct output")))
        return fail("output filter missed a drawn port");
    if (!selected(QStringLiteral("Taps[1]"), "top.m", QStringLiteral("top.taps[1] · Inverted output")) ||
        !selected(QStringLiteral("top.taps[0]"), "top.m", QStringLiteral("top.taps[0] · Output via logic")) ||
        paths->details()->toPlainText().contains(QStringLiteral("top.taps[1]")))
        return fail("output search lost a hidden bit or kept the previous match");
    if (!selected(QStringLiteral("debug_probe"), "top.m", QStringLiteral("top.debug_probe · Inverted output")))
        return fail("search by omitted scalar port failed");
    QUrl declaration;
    for (auto block = paths->details()->document()->begin(); block.isValid(); block = block.next()) {
        if (!block.text().contains(QStringLiteral("top.debug_probe")))
            continue;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QUrl link(it.fragment().charFormat().anchorHref());
            if (link.scheme() == QStringLiteral("loc"))
                declaration = link;
        }
    }
    emit paths->details()->anchorClicked(declaration);
    if (declaration.isEmpty() || window.sourceViewer()->highlightedLine() != 2 ||
        window.sourceViewer()->currentFile() != QDir(directory).filePath(QStringLiteral("search.v")))
        return fail("omitted output link did not open its own source declaration");
    if (!screenshot.isEmpty()) {
        auto* dock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
        if (!dock)
            return fail("missing CDC Paths panel");
        dock->show();
        dock->raise();
        QApplication::processEvents();
        if (!window.grab().save(screenshot))
            return fail("cannot capture the output filter");
    }
    if (!selected(QStringLiteral("unrelated"), "top.n", QStringLiteral("top.unrelated · Direct output")))
        return fail("second-stage output search did not switch paths");
    for (const auto& query : {QStringLiteral("top.masked"), QStringLiteral("top.stable"), QStringLiteral("taps[16]")}) {
        paths->setTextFilter(query);
        if (paths->visibleRows() || paths->currentPath() || window.schematicView()->currentPath())
            return fail("output search matched a masked bit, later stage or out-of-range bit");
    }
    paths->setTextFilter(QStringLiteral("taps[0]"));
    paths->setTextFilter({});
    if (paths->visibleRows() != 2 || paths->details()->toPlainText().contains(QStringLiteral("top.taps[0]")))
        return fail("clearing the output filter kept a hidden match");
    std::puts("Verified observed output searches, omitted bits, exact matches and cleared selections");
    return 0;
}

int runProtocolReviewTest(MainWindow& window, const QString& project, const QString& screenshot, bool singleStage = false) {
    if (!window.openProject(project))
        return fail("cannot open the protocol review fixture");
    auto* run = window.findChild<QAction*>("runAnalysis");
    if (!run)
        return fail("missing Run action for protocol review");
    const auto result = runDesktopAnalysis(window, *run);
    if (!result || !result->cdc)
        return fail("missing protocol review analysis");
    const auto& paths = result->cdc->paths;
    const auto pending = std::ranges::find_if(paths, [singleStage](const auto& p) {
        return p.status == opencdc::cdc::AnalysisStatus::Safe &&
               (singleStage ? p.singleStageReviewRequired : p.hasUnverifiedProtocol());
    });
    const auto clean = std::ranges::find_if(paths, [](const auto& p) {
        return p.reviewStatus() == opencdc::cdc::AnalysisStatus::Safe;
    });
    if (pending == paths.end() || clean == paths.end())
        return fail("fixture needs a protocol assumption and a verified synchronizer control");
    const std::string_view reason = singleStage ? opencdc::cdc::kSingleStageReviewReason
                                                : "Protocol conditions remain unverified";
    const auto detailReason = singleStage ? QString::fromStdString(std::string(reason))
                                         : QStringLiteral("Protocol conditions remain unverified");
    auto* analysisStatus = window.findChild<QLabel*>("analysisStatus");
    const auto expectedReview = result->pathsWithReviewStatus(opencdc::cdc::AnalysisStatus::NeedsReview);
    if (!analysisStatus || !analysisStatus->text().contains(QStringLiteral("%1 need review").arg(expectedReview)))
        return fail("the summary count omitted protocol review");
    opencdc::engine::HtmlReportOptions reportOptions;
    reportOptions.schematics = false;
    reportOptions.maxPaths = 1;
    const auto report = opencdc::engine::toHtmlReport(*result, reportOptions);
    if (report.find("id=\"p" + std::to_string(pending->id) + "\"") == std::string::npos ||
        report.find(reason) == std::string::npos ||
        report.find("<th>Rule checks</th>") == std::string::npos)
        return fail("the limited HTML report hid the protocol-only path or its rule evidence");
    auto* view = window.pathView();
    QComboBox* status = nullptr;
    for (auto* combo : view->findChildren<QComboBox*>())
        if (combo->findData(QStringLiteral("safe")) >= 0)
            status = combo;
    if (!status)
        return fail("missing path status filter");
    const auto visible = [&](std::size_t id) {
        for (int row = 0; row < view->table()->model()->rowCount(); ++row)
            if (view->table()->model()->index(row, 0).data(Qt::UserRole).toULongLong() == id)
                return true;
        return false;
    };
    window.show();
    view->showPath(pending->id);
    const auto index = view->table()->currentIndex().siblingAtColumn(1);
    if (index.data().toString() != QStringLiteral("needs-review") ||
        index.data(Qt::BackgroundRole).value<QColor>() != QColor(255, 235, 160) ||
        !view->details()->toPlainText().contains(QStringLiteral("No unwaived rule violations")) ||
        !view->details()->toPlainText().contains(detailReason))
        return fail("a protocol assumption still appears safe or lost its independent rule evidence");
    status->setCurrentIndex(status->findData(QStringLiteral("safe")));
    if (visible(pending->id) || !visible(clean->id))
        return fail("safe filtering retained an unverified protocol or hid the clean synchronizer");
    status->setCurrentIndex(status->findData(QStringLiteral("needs-review")));
    if (!visible(pending->id) || visible(clean->id))
        return fail("review filtering missed protocol evidence or included the clean synchronizer");
    status->setCurrentIndex(0);
    const opencdc::gui::ClockFlowScope scope{opencdc::gui::clockFlowKey(*pending, result->clocks.get()),
                                            opencdc::gui::ClockFlowStatus::Review};
    const auto ids = opencdc::gui::clockFlowPaths(*result, scope);
    if (std::ranges::find(ids, pending->id) == ids.end() ||
        opencdc::gui::clockFlowFindingStatus(*clean).has_value())
        return fail("clock review omitted a protocol assumption or included a clean path");
    view->showClockFindings(singleStage ? QStringLiteral("Single-stage review") : QStringLiteral("Protocol review"), ids, scope);
    if (!view->reviewingClockFindings() || !visible(pending->id))
        return fail("clock review did not open its pending protocol path");
    view->showPath(pending->id);
    auto* schematic = window.schematicView();
    schematic->showPath(pending->id);
    auto* title = schematic->findChild<QLabel*>("schematicPathSummary");
    if (!title || !title->text().contains(QStringLiteral("Needs review")) ||
        title->text().contains(QStringLiteral(">Safe</b>")))
        return fail("the schematic header still presents unverified protocol as safe");
    if (singleStage && !title->text().contains(detailReason))
        return fail("the schematic omitted the single-stage review reason");
    const auto svg = opencdc::schematic::toSvg(schematic->schematic(), *result->cdc);
    if (svg.find("Needs review</tspan>") == std::string::npos || svg.find("Safe</tspan>") != std::string::npos ||
        pending->status != opencdc::cdc::AnalysisStatus::Safe)
        return fail("SVG review evidence differs from the GUI or changed the rule result");
    if (singleStage && svg.find(reason) == std::string::npos)
        return fail("the SVG omitted the single-stage review reason");
    QApplication::processEvents();
    if (!screenshot.isEmpty() && !window.grab().save(screenshot))
        return fail("cannot capture protocol review presentation");
    if (singleStage && !screenshot.isEmpty()) {
        QFile output(screenshot + QStringLiteral(".svg"));
        if (!output.open(QIODevice::WriteOnly) ||
            output.write(svg.data(), static_cast<qint64>(svg.size())) != static_cast<qint64>(svg.size()))
            return fail("cannot save the single-stage SVG review artifact");
    }
    std::puts(singleStage
        ? "Verified single-stage review table, safe/review filters, clock navigation, schematic and SVG with clean control"
        : "Verified protocol review table, safe/review filters, clock navigation, schematic and SVG with clean control");
    return 0;
}

int runProjectFolderRecoveryTest(MainWindow& window, const QString& project, const QString& screenshot,
                                 bool externalInput = false, bool keepOldRead = false) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setQuitOnLastWindowClosed(false);
    QTemporaryDir dir;
    QTemporaryDir external;
    const auto manifest = dir.filePath("recovery.ocdc");
    const auto nested = (externalInput ? external : dir).filePath("waiting <&>.f");
    const auto expectedFolder = QFileInfo(nested).absolutePath();
    const auto write = [](const QString& path, const QByteArray& bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    auto* run = window.findChild<QAction*>("runAnalysis");
    auto* recover = window.findChild<QToolButton*>("recoverProjectFolder");
    auto* status = window.findChild<QLabel*>("analysisStatus");
    auto* controller = window.controller();
    if (!dir.isValid() || !external.isValid() || !run || !recover || !status || !window.openProject(project))
        return fail("cannot prepare the folder recovery test");
    const auto receipt = dir.filePath("native-open-receipt");
    observeNativeProjectFileOpens(window, receipt);
    const auto nativeStatus = [&] {
        QFile input(receipt + QStringLiteral(".status.json"));
        return input.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(input.readAll()).object() : QJsonObject{};
    };
    window.show();
    bool unexpectedDialog = false;
    QTimer errorGuard;
    QObject::connect(&errorGuard, &QTimer::timeout, &window, [&] {
        if (auto* error = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            unexpectedDialog = true;
            error->reject();
        }
    });
    errorGuard.start(50);
    auto before = runDesktopAnalysis(window, *run);
    if (!before || !before->cdc)
        return fail("missing previous results for folder recovery");
    auto copy = *window.project();
    copy.fileListInputs.reset();
    QByteArray list = "-f \"" + nested.toUtf8() + "\"\n";
    for (const auto& source : copy.sources) {
        auto name = QString::fromStdString(opencdc::toUtf8(source));
        name.replace(u'"', QStringLiteral("\\\""));
        list += '"' + name.toUtf8() + "\"\n";
    }
    copy.name = "Recovered project";
    copy.sources = {opencdc::fromUtf8(dir.filePath("outer.f").toStdString())};
    if (!write(dir.filePath("outer.f"), list) ||
        opencdc::engine::saveProjectFile(copy, opencdc::fromUtf8(manifest.toStdString())))
        return fail("cannot write a recoverable project");
    const auto block = [&] {
        QFile::remove(nested);
        return ::mkfifo(QFile::encodeName(nested).constData(), 0600) == 0;
    };
    struct HeldReads {
        QStringList aliases;
        std::vector<std::unique_ptr<QFile>> writers;
        bool releaseAll() {
            while (writers.size() < static_cast<std::size_t>(aliases.size())) {
                auto writer = std::make_unique<QFile>(aliases[static_cast<qsizetype>(writers.size())]);
                if (!writer->open(QIODevice::ReadWrite))
                    return false;
                writers.push_back(std::move(writer));
            }
            return true;
        }
        ~HeldReads() {(void)releaseAll();}
    } held;
    const auto release = [&](bool replace) {
        if (replace && keepOldRead) {
            const auto alias = dir.filePath(QStringLiteral("retired-%1.fifo").arg(held.aliases.size()));
            if (::link(QFile::encodeName(nested).constData(), QFile::encodeName(alias).constData()) != 0)
                return false;
            held.aliases << alias;
            // The original open remains blocked on this inode. Only the
            // requested path changes, just as access can change independently
            // of whether an older OS call has returned.
            return QFile::remove(nested) && write(nested, {});
        }
        QFile writer(nested);
        if (!writer.open(QIODevice::ReadWrite))
            return false;
        writer.close();
        return !replace || (QFile::remove(nested) && write(nested, {}));
    };
    const auto waiting = [&] {
        return waitForDesktopCondition([&] { return recover->isVisible() && recover->isEnabled(); }) &&
               status->textFormat() == Qt::PlainText && status->toolTip().contains(nested.toHtmlEscaped()) &&
               nativeStatus().value("phase") == QStringLiteral("waiting-input") &&
               nativeStatus().value("waitingInput") == nested && nativeStatus().value("running").toBool();
    };
    const auto choose = [&](bool accept) {
        bool seen = false, correct = true;
        QTimer picker;
        QObject::connect(&picker, &QTimer::timeout, &window, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog || seen)
                return;
            seen = true;
            correct &= !controller->isRunning() && window.lastResult() == before &&
                       dialog->fileMode() == QFileDialog::Directory &&
                       dialog->directory().canonicalPath() == QDir(expectedFolder).canonicalPath();
            if (!accept) {
                dialog->reject();
                return;
            }
            correct &= release(true);
            dialog->setDirectory(expectedFolder);
            if (auto* edit = dialog->findChild<QLineEdit*>("fileNameEdit"))
                edit->setText(expectedFolder);
            QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        });
        bool timedOut = false;
        QTimer watchdog;
        watchdog.setSingleShot(true);
        QObject::connect(&watchdog, &QTimer::timeout, &window, [&] {
            timedOut = true;
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        watchdog.start(5000);
        picker.start(10);
        recover->click();
        const bool completed = waitForDesktopCondition([&] {
            return seen && !QApplication::activeModalWidget() && !controller->isRunning();
        });
        return completed && correct && !timedOut && !unexpectedDialog &&
               recover->isHidden() && status->toolTip().isEmpty() &&
               nativeStatus().value("phase") == QStringLiteral("finished") &&
               nativeStatus().value("waitingInput").toString().isEmpty() && !nativeStatus().value("running").toBool();
    };
    if (!block() || !window.openProjectAndAnalyze(manifest) || !waiting())
        return fail("pending read did not offer folder recovery and its full escaped path");
    if (!screenshot.isEmpty() && !window.grab().save(screenshot))
        return fail("cannot capture the pending-read recovery UI");
    if (!choose(false) || window.lastResult() != before || window.project()->name != before->project.name ||
        !release(false))
        return fail("cancelling folder recovery changed the previous project or result");
    if (!window.openProjectAndAnalyze(manifest) || !waiting() || !choose(true) ||
        !window.lastResult() || window.lastResult() == before || window.project()->name != copy.name)
        return fail("folder recovery did not retry the original project");
    before = window.lastResult();
    if (keepOldRead) {
        run->trigger();
        if (!waitForDesktopCondition([&] {return !controller->isRunning();}) || window.lastResult() == before)
            return fail("ordinary reload was still tied to the retired blocked input");
        before = window.lastResult();
    }
    if (!block())
        return fail("cannot block a project reload");
    run->trigger();
    if (!waiting() || !choose(true) || window.lastResult() == before || window.project()->name != copy.name)
        return fail("folder recovery did not retry the original reload");
    before = window.lastResult();
    if (!held.releaseAll())
        return fail("cannot release retired input calls after successful recovery");

    // A later Finder request wins over a picker queued by the cancelled load.
    auto newer = before->project;
    newer.sources = before->project.sources;
    newer.fileListInputs.reset();
    newer.name = "Newer document";
    const auto newerPath = dir.filePath("newer.ocdc");
    if (opencdc::engine::saveProjectFile(newer, opencdc::fromUtf8(newerPath.toStdString())) ||
        !block() || !window.openProjectAndAnalyze(manifest) || !waiting())
        return fail("cannot prepare a later document request");
    recover->click();
    window.queueProjectDocument(newerPath);
    if (!waitForDesktopCondition([&] {
            return !controller->isRunning() && window.project()->name == newer.name && !QApplication::activeModalWidget();
        }) || !release(false))
        return fail("a stale folder recovery overrode the newer document");
    before = window.lastResult();
    if (!block() || !window.openProjectAndAnalyze(manifest) || !waiting())
        return fail("cannot prepare a close during recovery");
    recover->click();
    window.close();
    if (!waitForDesktopCondition([&] { return !controller->isRunning(); }) || window.isVisible() ||
        QApplication::activeModalWidget() || window.lastResult() != before || !release(false))
        return fail("closing left a stale recovery picker or replaced previous results");
    if (unexpectedDialog)
        return fail("folder recovery produced an unexpected error dialog");
    std::printf("Verified %s pending-input folder recovery, cancellation, original open/reload retry, later documents and close\n",
                externalInput ? "external" : "same-directory");
    return externalInput ? 0 : runProjectFolderRecoveryTest(window, project,
        screenshot.isEmpty() ? screenshot : screenshot + QStringLiteral(".external.png"), true, keepOldRead);
}



int runProjectFolderOpenTest(MainWindow& window, const QString& project) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QTemporaryDir dir;
    if (!dir.isValid() || !window.openProject(project))
        return fail("could not prepare the folder-open fixture");
    window.show();
    auto* action = window.findChild<QAction*>("openProjectFromFolder");
    auto* run = window.findChild<QAction*>("runAnalysis");
    if (!action || !run)
        return fail("the folder-open action is missing");
    const auto before = runDesktopAnalysis(window, *run);
    if (!before || !before->cdc)
        return fail("could not prepare the previous analysis result");
    const auto manifest = dir.filePath("folder project.ocdc");
    auto copy = before->project;
    copy.name = "Opened from a project folder";
    if (opencdc::engine::saveProjectFile(copy, opencdc::fromUtf8(manifest.toStdString())))
        return fail("could not write the folder-open project copy");
    const auto choose = [&](int stopAfter) {
        int dialogs = 0;
        QPointer<QFileDialog> previous;
        bool expectedFolder = true;
        QTimer picker;
        QObject::connect(&picker, &QTimer::timeout, &window, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            if (dialog != previous) {
                previous = dialog;
                ++dialogs;
            }
            if (dialogs == stopAfter) {
                dialog->reject();
                return;
            }
            if (dialogs == 1) {
                expectedFolder &= dialog->fileMode() == QFileDialog::Directory;
                dialog->setDirectory(dir.path());
            } else {
                expectedFolder &= dialog->directory().absolutePath() == dir.path();
                dialog->selectFile(manifest);
            }
            if (auto* name = dialog->findChild<QLineEdit*>(QStringLiteral("fileNameEdit")))
                name->setText(dialogs == 1 ? dir.path() : QFileInfo(manifest).fileName());
            QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        });
        bool timedOut = false;
        QTimer watchdog;
        watchdog.setSingleShot(true);
        QObject::connect(&watchdog, &QTimer::timeout, &window, [&] {
            timedOut = true;
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        watchdog.start(5000);
        picker.start(10);
        action->trigger();
        return !timedOut && expectedFolder && dialogs == (stopAfter == 1 ? 1 : 2);
    };
    for (const int cancelAt : {1, 2})
        if (!choose(cancelAt) || window.lastResult() != before || window.controller()->isRunning() ||
            window.project()->name != before->project.name)
            return fail("cancelling a folder or project picker changed the current project");
    if (!choose(0) || action->isEnabled() ||
        !waitForDesktopCondition([&] { return !window.controller()->isRunning(); }) ||
        !window.lastResult() || window.lastResult() == before || !window.lastResult()->cdc ||
        window.project()->name != copy.name || !action->isEnabled())
        return fail("opening from the chosen folder did not run analysis and restore the action");
    std::puts("Verified folder selection, both cancellation paths, project analysis and busy-state recovery");
    return 0;
}

int runBackgroundReloadTest(MainWindow& window, const QString& project) {
    const QTemporaryDir dir;
    const auto manifest = dir.filePath(QStringLiteral("active.ocdc.json"));
    if (!dir.isValid() || !window.openProject(project) || !window.saveProjectAs(manifest))
        return fail("could not prepare the project reload fixture");
    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    auto* cancel = window.findChild<QAction*>(QStringLiteral("cancelAnalysis"));
    auto* status = window.findChild<QLabel*>(QStringLiteral("analysisStatus"));
    if (!run || !cancel || !status)
        return fail("could not find the project reload controls");
    auto* controller = window.controller();
    const auto initial = runDesktopAnalysis(window, *run);
    if (!initial || !initial->cdc || window.lastResult() != initial)
        return fail("could not publish results before project reload");
    auto replacement = *window.project();
    replacement.name += " after reload";
    if (opencdc::engine::saveProjectFile(replacement, opencdc::fromUtf8(manifest.toStdString())))
        return fail("could not replace the project on disk");

    window.show();
    auto* pool = QThreadPool::globalInstance();
    const int threadCount = pool->maxThreadCount();
    const auto runQueued = [&](bool close) {
        const auto previous = window.lastResult();
        const auto projectName = window.project()->name;
        pool->setMaxThreadCount(1);
        const auto gate = std::make_shared<QSemaphore>();
        pool->start([gate] { gate->acquire(); });
        QEventLoop loop;
        bool analysisStarted = false;
        opencdc::gui::AnalysisController::ResultPtr result;
        QObject::connect(controller, &opencdc::gui::AnalysisController::started, &loop, [&] { analysisStarted = true; });
        QObject::connect(controller, &opencdc::gui::AnalysisController::finished, &loop, [&](auto value) {
            result = std::move(value);
            loop.quit();
        });
        run->trigger();
        const bool waiting = controller->isRunning() && !analysisStarted && cancel->isEnabled() &&
                             !run->isEnabled() && window.lastResult() == previous && window.project()->name == projectName &&
                             status->text().contains(QStringLiteral("Reloading project")) &&
                             !window.exportHtmlReport(dir.filePath(QStringLiteral("not-written.html"))).isEmpty();
        bool cancelledWhileWaiting = false;
        QTimer::singleShot(0, &loop, [&] {
            if (close)
                window.close();
            else
                cancel->trigger();
            cancelledWhileWaiting = window.isVisible() && controller->isRunning() &&
                                    !cancel->isEnabled() && !analysisStarted;
            gate->release();
        });
        QTimer::singleShot(15000, &loop, &QEventLoop::quit);
        loop.exec();
        gate->release();
        pool->setMaxThreadCount(threadCount);
        return waiting && cancelledWhileWaiting && result && result->wasCancelled() && !analysisStarted &&
               !controller->isRunning() && window.lastResult() == previous;
    };
    if (!runQueued(false) || !window.isVisible() || !run->isEnabled())
        return fail("Run did not keep the GUI responsive and results read-only during the queued reload");
    const auto resumed = runDesktopAnalysis(window, *run);
    if (!resumed || !resumed->cdc || window.lastResult() != resumed || resumed->project.name != replacement.name)
        return fail("Run did not analyze the reloaded project after cancellation");
    QApplication::setQuitOnLastWindowClosed(false);
    if (!runQueued(true) || window.isVisible())
        return fail("closing during project reload did not wait for cancellation to finish");
    std::puts("Verified project reload stays responsive through cancel, close and retry");
    return 0;
}

int runFileListRefreshTest(MainWindow& window) {
    const QTemporaryDir dir;
    const auto canonical = dir.isValid() ? QDir(dir.path()).canonicalPath() : QString{};
    if (canonical.isEmpty())
        return fail("could not create the nested file list fixture directory");
    const QDir fixture(canonical);
    const auto manifest = fixture.filePath(QStringLiteral("project.ocdc.json"));
    const auto rootList = fixture.filePath(QStringLiteral("sources.f"));
    const auto selectedList = fixture.filePath(QStringLiteral("selected list.f"));
    const auto nestedList = fixture.filePath(QStringLiteral("rtl.f"));
    const auto replacementList = fixture.filePath(QStringLiteral("replacement.f"));
    const auto original = fixture.filePath(QStringLiteral("original.v"));
    const auto replacement = fixture.filePath(QStringLiteral("replacement.v"));
    const auto systemVerilog = fixture.filePath(QStringLiteral("replacement RTL.sv"));
    const auto libraryFile = fixture.filePath(QStringLiteral("auxiliary library.v"));
    const auto header = fixture.filePath(QStringLiteral("extra definitions.vh"));
    const auto write = [](const QString& path, const QByteArray& contents) {
        QSaveFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
    };
    constexpr auto rtl = R"(module top(input a_clk, input b_clk, input d, output reg q);
    reg launch;
    always @(posedge a_clk) launch <= d;
    `ifdef SECOND_STAGE
    reg stage;
    always @(posedge b_clk) begin stage <= launch; q <= stage; end
    `else
    always @(posedge b_clk) q <= launch;
    `endif
endmodule
)";
    const auto clocks = fixture.filePath(QStringLiteral("clocks.sdc"));
    const auto searchedFile = fixture.filePath(QStringLiteral("searched cells/library_marker.v"));
    QByteArray originalRtl = QByteArray("`include \"extra definitions.vh\"\n") + rtl;
    originalRtl.replace("endmodule", "    library_marker u_library();\nendmodule");
    QByteArray svRtl(rtl);
    svRtl.replace("always @", "always_ff @");
    svRtl.replace("output reg", "output logic");
    svRtl.replace("reg launch;", "logic launch;");
    svRtl.replace("reg stage;", "logic stage;");
    QString nextList = QStringLiteral("selected list.f");
    for (int depth = 40; depth > 0; --depth) {
        const auto name = QStringLiteral("depth-%1.f").arg(depth);
        if (!write(fixture.filePath(name), "-f \"" + nextList.toUtf8() + "\"\n"))
            return fail("could not create the deep file list fixture");
        nextList = name;
    }
    if (!QDir(fixture.path()).mkdir(QStringLiteral("searched cells")) ||
        !write(searchedFile, "module library_marker; endmodule\n") || !write(original, originalRtl) ||
        !write(header, "// included by the original source\n") || !write(replacement, rtl) ||
        !write(systemVerilog, svRtl) || !write(libraryFile, "module file_list_unused; endmodule\n") ||
        !write(rootList, "-f \"" + nextList.toUtf8() + "\" -v \"auxiliary library.v\"\n"
                         "-y \"searched cells\" +libext+.v\n") ||
        !write(nestedList, "original.v\n") ||
        !QFile::link(nestedList, selectedList) ||
        !write(clocks,
               "create_clock -name A -period 10 [get_ports a_clk]\n"
               "create_clock -name B -period 20 [get_ports b_clk]\n"
               "set_clock_groups -asynchronous -group {A} -group {B}\n"))
        return fail("could not prepare the nested file list fixture");

    opencdc::engine::ProjectConfig newProject;
    newProject.name = "file-list editor fixture";
    newProject.top = "top";
    newProject.automaticLanguage = true;
    newProject.constraints = {opencdc::fromUtf8(clocks.toStdString())};
    opencdc::gui::ProjectEditor newEditor(newProject, canonical);
    newEditor.addSources({rootList});
    if (!window.setProject(newEditor.config(), manifest) || !window.project()->fileListInputs ||
        window.project()->sources != std::vector{opencdc::fromUtf8(original.toStdString())} || !window.openProject(manifest))
        return fail("saving an added file list did not load its HDL sources");
    opencdc::gui::ProjectEditor editor(*window.project(), canonical);
    const auto* declaredSources = editor.sourceTable();
    auto edited = editor.config();
    if (declaredSources->rowCount() != 1 || declaredSources->item(0, 0)->text() != QStringLiteral("sources.f") ||
        declaredSources->item(0, 1)->flags().testFlag(Qt::ItemIsEditable) ||
        edited.sources != std::vector{opencdc::fromUtf8(rootList.toStdString())} || !edited.automaticLanguage)
        return fail("the reopened editor did not show the original file list");
    edited.name = "saved from the editor";
    if (!window.setProject(std::move(edited), manifest))
        return fail("could not save the file list through the project editor");

    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run)
        return fail("could not find the desktop Run action");
    auto* controller = window.controller();
    const auto analyze = [&](bool cancel = false) { return runDesktopAnalysis(window, *run, cancel); };
    const auto published = [&](const auto& result, const QString& file, const char* destination) {
        const auto source = opencdc::fromUtf8(file.toStdString());
        return result && window.lastResult() == result && !result->hasErrors() && result->elaboration && result->cdc &&
               result->project.sources == std::vector{source} &&
               std::ranges::find(result->elaboration->parsedFiles, source) != result->elaboration->parsedFiles.end() &&
               result->cdc->paths.size() == 1 && result->cdc->paths.front().dstName == destination;
    };
    const auto initial = analyze();
    if (!published(initial, original, "top.q"))
        return fail("the original nested file list did not produce the expected crossing");
    auto* explorerDock = window.findChild<QDockWidget*>(QStringLiteral("projectExplorer"));
    auto* explorer = explorerDock ? qobject_cast<QTreeWidget*>(explorerDock->widget()) : nullptr;
    if (!explorer)
        return fail("could not find Project Explorer after the first analysis");
    window.show();
    explorerDock->show();
    explorerDock->raise();
    QApplication::processEvents();
    const auto group = [explorer](const QString& title) -> QTreeWidgetItem* {
        const auto* root = explorer->topLevelItem(0);
        for (int row = 0; root && row < root->childCount(); ++row) {
            auto* item = root->child(row);
            if (item->text(0) == title)
                return item;
        }
        return nullptr;
    };
    const auto sourcesTitle = QStringLiteral("Sources");
    const auto modulesTitle = QStringLiteral("Modules");
    const auto includesTitle = QStringLiteral("Included files");
    auto* sources = group(sourcesTitle);
    auto* modules = group(modulesTitle);
    auto* includes = group(includesTitle);
    if (!sources || !sources->isExpanded() || sources->childCount() != 2 ||
        sources->child(0)->text(0) != QStringLiteral("original.v") || !modules || !modules->isExpanded() ||
        sources->child(1)->data(0, Qt::UserRole).toString() != libraryFile ||
        !includes || includes->isExpanded() || includes->childCount() != 1 ||
        includes->child(0)->data(0, Qt::UserRole).toString() != header)
        return fail("Project Explorer did not show the configured source and separate include group");
    const auto libraryGroupTitle = QStringLiteral("Resolved Verilog library files");
    auto* libraries = group(libraryGroupTitle);
    if (!libraries || !libraries->isExpanded() || libraries->childCount() != 1 ||
        libraries->child(0)->data(0, Qt::UserRole).toString() != searchedFile)
        return fail("Project Explorer did not show the resolved Verilog source");
    emit explorer->itemDoubleClicked(libraries->child(0), 0);
    if (window.sourceViewer()->currentFile() != searchedFile ||
        !window.exportHtmlReport(searchedFile).contains("would overwrite project input"))
        return fail("the resolved Verilog source could not be opened or was not protected from export");
    auto* source = sources->child(0);
    const auto visibleSource = explorer->visualItemRect(source);
    if (explorer->visibleRegion().isEmpty() || !explorer->viewport()->rect().intersects(visibleSource))
        return fail("the configured HDL file was hidden in Project Explorer");
    explorer->setCurrentItem(source);
    emit explorer->itemDoubleClicked(source, 0);
    if (window.sourceViewer()->currentFile() != original)
        return fail("the visible source did not open its HDL file");
    explorer->setColumnWidth(0, 317);
    const auto width = explorer->columnWidth(0);
    modules->setExpanded(false);
    const auto rerun = analyze();
    if (!published(rerun, original, "top.q") || group(sourcesTitle) != sources ||
        explorer->currentItem() != source || explorer->columnWidth(0) != width ||
        group(modulesTitle) != modules || modules->isExpanded())
        return fail("reanalysis lost the selected source, resized column or collapsed module group");
    includes = group(includesTitle);
    if (!includes || includes->childCount() != 1)
        return fail("reanalysis duplicated or removed the included file");
    includes->setExpanded(true);
    explorer->setCurrentItem(includes->child(0));
    const auto includeRerun = analyze();
    if (!published(includeRerun, original, "top.q") || group(includesTitle) != includes ||
        !includes->isExpanded() || explorer->currentItem() != includes->child(0))
        return fail("reanalysis lost the expanded include group or selected included file");
    if (!write(nestedList, "# comment only\noriginal.v\n"))
        return fail("could not add a file list comment");
    const auto unchanged = analyze(true);
    if (!unchanged || !unchanged->wasCancelled() || window.lastResult() != includeRerun)
        return fail("an equivalent file list did not retain the previous result on cancellation");

    if (!write(nestedList, "replacement.v\n"))
        return fail("could not change the nested file list source");
    const auto changed = analyze(true);
    if (!changed || !changed->wasCancelled() || window.lastResult() ||
        window.project()->sources != std::vector{opencdc::fromUtf8(replacement.toStdString())})
        return fail("a changed nested file list did not replace the active sources and retire the previous result");
    if (!published(analyze(), replacement, "top.q"))
        return fail("Run did not analyze the replacement source from the nested file list");
    sources = group(sourcesTitle);
    if (!sources || !sources->isExpanded() || sources->childCount() != 2 ||
        sources->child(0)->text(0) != QStringLiteral("replacement.v") || group(includesTitle) || group(libraryGroupTitle))
        return fail("a changed source list retained stale file rows in Project Explorer");

    if (!write(nestedList, "+define+SECOND_STAGE\nreplacement.v\n") ||
        !published(analyze(), replacement, "top.stage"))
        return fail("a macro-only file list change did not reach elaboration");

    const auto beforeRedirect = window.lastResult();
    window.schematicView()->showPath(0);
    if (!write(replacementList, "+define+SECOND_STAGE\nreplacement.v\n") ||
        !QFile::remove(selectedList) || !QFile::link(replacementList, selectedList))
        return fail("could not redirect the nested file list");
    const auto wouldOverwrite = [&](const QString& input) {
        return window.exportHtmlReport(input).contains("would overwrite project input");
    };
    if (!wouldOverwrite(selectedList) || !wouldOverwrite(replacementList) || !wouldOverwrite(nestedList) ||
        !wouldOverwrite(libraryFile) ||
        !window.schematicView()->exportSvg(replacementList).contains("would overwrite project input"))
        return fail("a report could overwrite a retargeted file list before Run");
    const auto redirected = analyze(true);
    if (!redirected || !redirected->wasCancelled() || window.lastResult() != beforeRedirect)
        return fail("an equivalent file list redirect lost the previous result");
    if (!wouldOverwrite(replacementList) || !wouldOverwrite(nestedList) ||
        !window.schematicView()->exportSvg(replacementList).contains("would overwrite project input"))
        return fail("an equivalent file list redirect did not protect both lists from report exports");

    if (!write(replacementList, "+unhandled\n+define+SECOND_STAGE\nreplacement.v\n"))
        return fail("could not change file list diagnostics");
    const auto diagnosed = analyze();
    if (!published(diagnosed, replacement, "top.stage") ||
        !std::ranges::any_of(diagnosed->diagnostics, [](const auto& diagnostic) {
            return diagnostic.code == "PRJ-FILELIST" && diagnostic.notes.size() == 1 &&
                   diagnostic.notes.front().ends_with("+unhandled");
        }))
        return fail("Run did not publish the changed file list diagnostic");
    auto* report = window.findChild<QTextBrowser*>(QStringLiteral("analysisReport"));
    const auto optionLink = QStringLiteral("opencdc-blocker:ignored-file-list-options");
    auto* messages = window.messageTable();
    if (!report || !report->toHtml().contains(optionLink))
        return fail("the strict report did not link to the ignored file list options");
    emit report->anchorClicked(QUrl(optionLink));
    const auto message = messages->model()->index(0, 1);
    if (messages->model()->rowCount() != 1 || message.data().toString() != QStringLiteral("PRJ-FILELIST-OPTION"))
        return fail("the file list blocker did not select its diagnostic");
    emit messages->doubleClicked(message);
    if (QFileInfo(window.sourceViewer()->currentFile()).canonicalFilePath() != QFileInfo(replacementList).canonicalFilePath() ||
        window.sourceViewer()->highlightedLine() != 1)
        return fail("the file list diagnostic did not open the original option");

    if (!QFile::remove(replacementList))
        return fail("could not remove the nested file list");
    if (analyze() || controller->isRunning() || window.lastResult() ||
        window.messageTable()->model()->rowCount() != 1 ||
        window.messageTable()->model()->index(0, 1).data().toString() != QStringLiteral("PRJ-FILELIST"))
        return fail("Run accepted a missing nested file list or retained its report");
    if (!write(replacementList, "original.v\n") || !published(analyze(), original, "top.q"))
        return fail("Run did not recover after the nested file list was restored");

    sources = group(sourcesTitle);
    modules = group(modulesTitle);
    if (!sources || !modules || sources->childCount() != 2)
        return fail("Project Explorer did not recover after restoring the file list");
    source = sources->child(0);
    explorer->setCurrentItem(source);
    const auto saved = fixture.filePath(QStringLiteral("saved.ocdc"));
    if (!window.saveProjectAs(saved) || explorer->topLevelItem(0)->text(1) != saved ||
        group(sourcesTitle) != sources || group(modulesTitle) != modules || explorer->currentItem() != source)
        return fail("Save As did not preserve the source selection and analysis groups");
    if (!write(replacementList, "+define+SECOND_STAGE\n\"replacement RTL.sv\"\n") ||
        !window.openProject(saved) || !published(analyze(), systemVerilog, "top.stage") ||
        window.project()->language != opencdc::frontend::LanguageStd::SystemVerilog2017)
        return fail("Save As did not retain the file list, its compile options or automatic language");
    const auto svProject = fixture.filePath(QStringLiteral("new-sv.ocdc"));
    if (!window.setProject(newEditor.config(), svProject) ||
        window.project()->language != opencdc::frontend::LanguageStd::SystemVerilog2017 ||
        !published(analyze(), systemVerilog, "top.stage"))
        return fail("adding a file list did not infer SystemVerilog from the expanded sources");
    opencdc::gui::ProjectEditor languageEditor(*window.project(), canonical);
    auto* standard = languageEditor.findChild<QComboBox*>(QStringLiteral("projectLanguage"));
    if (!standard || standard->currentData().isValid())
        return fail("the project editor did not reopen with automatic language selected");
    const auto fixedLanguage = static_cast<int>(opencdc::frontend::LanguageStd::Verilog2005);
    standard->setCurrentIndex(standard->findData(fixedLanguage));
    const auto fixed = languageEditor.config();
    if (fixed.automaticLanguage || fixed.language != opencdc::frontend::LanguageStd::Verilog2005)
        return fail("the language selector did not apply the explicit standard");
    opencdc::gui::ProjectEditor withoutList(*window.project(), canonical);
    withoutList.removeSource(0);
    withoutList.addSources({original});
    const auto flat = fixture.filePath(QStringLiteral("direct.ocdc"));
    if (!window.setProject(withoutList.config(), flat) || window.project()->fileListInputs ||
        !window.project()->verilogLibraryFiles.empty() ||
        std::ranges::any_of(window.project()->importNotes, opencdc::engine::isFileListDiagnostic) ||
        !published(analyze(), original, "top.q") || window.project()->language != opencdc::frontend::LanguageStd::Verilog2001)
        return fail("replacing a file list with a direct source retained its generated options or diagnostics");
    std::puts("Verified Run refreshes nested file lists, macros and output protection");
    std::puts("Verified Project Explorer keeps source selection, column width and analysis group state");
    return 0;
}

int runVendorRefreshTest(MainWindow& window) {
    const QTemporaryDir dir;
    const auto qpf = dir.filePath(QStringLiteral("board.qpf"));
    const auto gprj = dir.filePath(QStringLiteral("board.gprj"));
    const auto settings = dir.filePath(QStringLiteral("impl/board_process_config.json"));
    const auto originalSettings = dir.filePath(QStringLiteral("impl/original.json"));
    const auto alternateSettings = dir.filePath(QStringLiteral("impl/alternate.json"));
    const auto save = dir.filePath(QStringLiteral("saved.ocdc.json"));
    const auto write = [](const QString& path, const QByteArray& contents) {
        QSaveFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size() && file.commit();
    };
    const auto revision = [&](const QByteArray& name) {
        return write(qpf, "PROJECT_REVISION = \"" + name + "\"\n");
    };
    const auto qsf = [&](const QString& name) {
        return write(dir.filePath(name + ".qsf"),
                     "set_global_assignment -name TOP_LEVEL_ENTITY " + name.toUtf8() + "\n"
                     "set_global_assignment -name VERILOG_FILE design.v\n"
                     "set_global_assignment -name SDC_FILE clocks.sdc\n");
    };
    const auto selectTop = [&](const QByteArray& name) {
        const auto target = name == "original" ? originalSettings : alternateSettings;
        return (!QFileInfo::exists(settings) || QFile::remove(settings)) && QFile::link(target, settings);
    };
    const auto design = [](const QByteArray& name) {
        return "module " + name + "(input clk, input d, output reg q);\n"
             "always @(posedge clk) q <= d;\nendmodule\n";
    };
    if (!dir.isValid() || !QDir(dir.path()).mkdir(QStringLiteral("impl")) ||
        !write(dir.filePath("clocks.sdc"), "create_clock -name base -period 10 [get_ports clk]\n") ||
        !write(dir.filePath("design.v"), design("original") + design("alternate")) ||
        !write(dir.filePath("netlist.v"), "module incorrect; endmodule\n") ||
        !write(dir.filePath("netlist.vo"), design("original") + design("alternate")) ||
        !qsf("original") || !qsf("alternate") || !revision("original") ||
        !write(gprj, R"(<Project><FileList><File path="netlist.v" type="file.verilog" enable="1"/>
                          <File path="clocks.sdc" type="file.sdc" enable="1"/></FileList></Project>)") ||
        !write(originalSettings, "{\"TopModule\":\"original\"}\n") ||
        !write(alternateSettings, "{\"TopModule\":\"alternate\"}\n") ||
        !selectTop("original") || !window.openProject(qpf))
        return fail("could not prepare the vendor project refresh fixtures");

    auto* run = window.findChild<QAction*>(QStringLiteral("runAnalysis"));
    if (!run)
        return fail("could not find the desktop Run action");
    const auto analyze = [&](bool cancel = false) { return runDesktopAnalysis(window, *run, cancel); };
    const auto published = [&](const auto& result, const char* top) {
        return result && window.lastResult() == result && !result->hasErrors() && result->cdc &&
               result->elaboration && result->elaboration->topInstances.size() == 1 &&
               result->elaboration->topInstances.front().name == top && result->project.top == top;
    };
    const auto initial = analyze();
    if (!published(initial, "original"))
        return fail("the first Quartus revision did not produce a result");
    const auto unchanged = analyze(true);
    if (!unchanged || !unchanged->wasCancelled() || window.lastResult() != initial)
        return fail("an unchanged vendor project did not retain its previous result");
    if (!revision("alternate"))
        return fail("could not change the selected Quartus revision");
    const auto changed = analyze(true);
    if (!changed || !changed->wasCancelled() || window.lastResult() || window.project()->top != "alternate")
        return fail("Run did not refresh the original QPF entry after the current revision changed");
    if (!published(analyze(), "alternate"))
        return fail("Run did not elaborate the alternate Quartus revision");

    if (!revision("missing"))
        return fail("could not set a missing Quartus revision");
    if (analyze() || window.lastResult() || window.controller()->isRunning() ||
        window.messageTable()->model()->rowCount() != 1 ||
        window.messageTable()->model()->index(0, 1).data().toString() != QStringLiteral("PRJ-OPEN") ||
        window.exportHtmlReport(dir.filePath("obsolete.html")).isEmpty())
        return fail("Run accepted a missing QSF or left an obsolete report available");
    if (!revision("original") || !published(analyze(), "original"))
        return fail("Run did not recover the Quartus project after restoring its revision");

    if (!window.openProject(gprj, {QStringLiteral("netlist.vo")}) || !published(analyze(), "original") ||
        !selectTop("alternate"))
        return fail("could not prepare the Gowin synthesis settings change");
    const auto wouldOverwrite = [&](const QString& input) {
        return window.exportHtmlReport(input).contains("would overwrite project input");
    };
    if (!wouldOverwrite(settings) || !wouldOverwrite(alternateSettings) || !wouldOverwrite(originalSettings))
        return fail("a report could overwrite retargeted Gowin settings before Run");
    const auto gowin = analyze();
    if (!published(gowin, "alternate") || gowin->project.sources.size() != 1 ||
        gowin->project.sources.front().filename() != "netlist.vo")
        return fail("Run did not refresh Gowin settings with the selected netlist");
    if (!QFile::remove(dir.filePath("netlist.vo")))
        return fail("could not remove the selected Gowin netlist");
    if (analyze() || window.lastResult() || window.messageTable()->model()->rowCount() != 1 ||
        window.messageTable()->model()->index(0, 1).data().toString() != QStringLiteral("PRJ-GPRJ-NETLIST"))
        return fail("Run silently fell back to the unselected Gowin HDL");
    if (!write(dir.filePath("netlist.vo"), design("original") + design("alternate")) ||
        !published(analyze(), "alternate"))
        return fail("Run did not recover the restored Gowin netlist");

    auto draft = *window.project();
    draft.top = "original";
    if (!window.setProject(draft) || !published(analyze(), "original"))
        return fail("Run discarded an unsaved desktop edit of a vendor configuration");
    if (!window.openProject(gprj, {QStringLiteral("netlist.vo")}) || !window.saveProjectAs(save) ||
        !selectTop("original") || !published(analyze(), "alternate"))
        return fail("a native Save As project still followed the original vendor configuration");
    if (!wouldOverwrite(settings) || !wouldOverwrite(originalSettings) || !wouldOverwrite(alternateSettings))
        return fail("Save As lost protection for the original or current Gowin settings");

    std::puts("Verified Run refreshes vendor projects and retains explicit Gowin netlists");
    return 0;
}
#endif

int runAcceptanceTest(MainWindow& window, const QString& project) {
    if (!window.openProject(project))
        return fail("Strict CDC test project could not be loaded");
    auto* status = window.findChild<QToolButton*>(QStringLiteral("strictCdcStatus"));
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("report"));
    auto* browser = dock ? dock->findChild<QTextBrowser*>(QStringLiteral("analysisReport")) : nullptr;
    auto* messagesDock = window.findChild<QDockWidget*>(QStringLiteral("messages"));
    auto* clear = window.findChild<QToolButton*>(QStringLiteral("clearMessageFilter"));
    auto* openSource = window.findChild<QToolButton*>(QStringLiteral("openMessageSource"));
    auto* messages = window.messageTable();
    const auto* messageModel = messages->model();
    auto* pathsDock = window.findChild<QDockWidget*>(QStringLiteral("cdcPaths"));
    auto* outputsDock = window.findChild<QDockWidget*>(QStringLiteral("outputPorts"));
    auto* clocksDock = window.findChild<QDockWidget*>(QStringLiteral("clockDomains"));
    auto* skippedDock = window.findChild<QDockWidget*>(QStringLiteral("skippedConnections"));
    auto* paths = window.pathView();
    auto* outputs = window.outputView();
    auto* clearPath = paths->findChild<QPushButton*>(QStringLiteral("clearPathBlocker"));
    if (!status || !status->isHidden() || !browser || !messagesDock || !clear || !clear->isHidden() || !openSource)
        return fail("Strict CDC status or Report view is incorrect before analysis");
    if (!pathsDock || !outputsDock || !clocksDock || !skippedDock || !clearPath || !clearPath->isHidden())
        return fail("Strict CDC crossing views are incorrect before analysis");

    auto check = [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
        if (!result || window.lastResult() != result || status->isHidden())
            return fail("the analysis did not publish its Strict CDC status");
        const auto acceptance = opencdc::engine::evaluateAcceptance(*result);
        const auto verdict = acceptance.passed() ? QStringLiteral("Passed") : QStringLiteral("Blocked");
        const auto version = opencdc::engine::AcceptanceResult::policyVersion;
        const auto text = browser->toPlainText().simplified();
        const auto expected = QStringLiteral("Strict CDC %1 · Policy version %2").arg(verdict).arg(version);
        if (status->text() != QStringLiteral("Strict CDC %1").arg(verdict.toLower()) || !text.contains(expected))
            return fail("the Strict CDC verdict or policy version does not match the analysis");
        if (result->clocks && (!result->clocks->maxDelayLimits.empty() || !result->clocks->minDelayLimits.empty())) {
            const auto& maxima = result->clocks->maxDelayLimits;
            const auto& minima = result->clocks->minDelayLimits;
            auto* table = window.clockView()->maxDelayTable();
            const auto* model = table->model();
            const auto verifyLimit = [&](const auto& limits, std::size_t row) {
                if (limits.empty())
                    return true;
                const auto& first = limits.front();
                const auto value = first.value
                    ? QString::fromStdString(opencdc::clock::formatDelayValue(first))
                    : QStringLiteral("Unresolved");
                const auto index = model->index(static_cast<int>(row), 3);
                if (index.data().toString() != value)
                    return false;
                const auto file = QString::fromStdString(first.location.file);
                if (!first.location.valid() || !QFileInfo(file).isFile())
                    return true;
                emit table->doubleClicked(index);
                return window.sourceViewer()->currentFile() == file &&
                       window.sourceViewer()->highlightedLine() == static_cast<int>(first.location.line);
            };
            if (static_cast<std::size_t>(model->rowCount()) != maxima.size() + minima.size() ||
                !verifyLimit(maxima, 0) || !verifyLimit(minima, maxima.size()))
                return fail("the delay limits table lost a value or source location");
        }

        dock->hide();
        status->click();
        if (!dock->isVisible())
            return fail("the Strict CDC status did not open the Report view");

        QTemporaryDir dir;
        QFile html(dir.filePath(QStringLiteral("report.html")));
        if (!dir.isValid() || !window.exportHtmlReport(html.fileName()).isEmpty() || !html.open(QIODevice::ReadOnly))
            return fail("could not export the Strict CDC report");
        const auto exported = QString::fromUtf8(html.readAll());
        const auto htmlVerdict = QStringLiteral(">%1</b> &middot; Policy version %2").arg(verdict).arg(version);
        if (!exported.contains(QStringLiteral(R"(id="strict-cdc")")) || !exported.contains(htmlVerdict))
            return fail("exported report does not contain the Strict CDC verdict and policy version");
        if (result->clocks && !result->clocks->maxDelayLimits.empty() &&
            !exported.contains(QStringLiteral(R"(id="max-delay-limits")")))
            return fail("the exported report lacks the max-delay limits");
        if (result->clocks && !result->clocks->minDelayLimits.empty() &&
            !exported.contains(QStringLiteral(R"(id="min-delay-limits")")))
            return fail("the exported report lacks the min-delay limits");
        if (result->clocks && !result->clocks->multicyclePaths.empty() &&
            (!text.contains(QStringLiteral("multicycle paths. Export the HTML report")) ||
             !exported.contains(QStringLiteral(R"(id="multicycle-paths")"))))
            return fail("the report summary or export lacks the multicycle declarations");

        QStringList links;
        for (auto block = browser->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                if (const auto href = it.fragment().charFormat().anchorHref(); !href.isEmpty())
                    links.push_back(href);
        QString filteredLink;
        std::string summary = status->text().toStdString();
        for (const auto& finding : acceptance.blockers) {
            const auto code = QString::fromStdString(std::string(finding.code));
            const auto count = QString::number(finding.count);
            const auto reason = QString::fromStdString(std::string(finding.message));
            if (!text.contains(QStringLiteral("%1 %2 %3").arg(code, count, reason)) ||
                !exported.contains(QStringLiteral("<code>%1</code></td><td>%2</td><td>%3</td>")
                                       .arg(code.toHtmlEscaped(), count, reason.toHtmlEscaped())))
                return fail("Strict CDC blocker code, count or reason does not match the analysis");
            summary += " " + code.toStdString() + "=" + count.toStdString();
            const QString href = QStringLiteral("opencdc-blocker:%1").arg(code);
            using Section = opencdc::engine::AcceptanceFinding::Section;
            if (links.contains(href) != (finding.matchesDiagnostic || finding.matchesPath ||
                                         finding.matchesOutput || finding.section != Section::None))
                return fail("the Report links do not match the available blocker details");
            const auto openDiagramFinding = [&] {
                auto* notice = window.clockView()->findChild<QLabel*>(QStringLiteral("clockCoverageNotice"));
                const auto link = QStringLiteral("coverage-finding:") + code;
                if (!notice || notice->isHidden() || !notice->text().contains(link))
                    return false;
                dock->hide();
                skippedDock->hide();
                clocksDock->hide();
                emit notice->linkActivated(link);
                auto* back = window.skippedConnectionView()->findChild<QPushButton*>(QStringLiteral("returnFromSkippedToClock"));
                const bool skipped = finding.section == Section::SkippedSources ||
                    finding.section == Section::SkippedDestinations || finding.section == Section::SkippedOutputs;
                if (!back || back->isHidden() == skipped || back->isEnabled() != skipped)
                    return false;
                if (skipped) {
                    back->click();
                    if (!clocksDock->isVisible() || !back->isHidden() || back->isEnabled())
                        return false;
                    clocksDock->hide();
                    emit notice->linkActivated(link);
                }
                return true;
            };
            if (finding.section == Section::IncompleteStages || finding.section == Section::UnsupportedRtl ||
                finding.section == Section::LoopCuts) {
                QString target = QStringLiteral("first-incomplete-stage");
                if (finding.section == Section::UnsupportedRtl)
                    target = QStringLiteral("unsupported");
                else if (finding.section == Section::LoopCuts)
                    target = QStringLiteral("loop-cuts");
                if (!exported.contains(QStringLiteral("href=\"#%1\"").arg(target)) ||
                    !exported.contains(QStringLiteral("id=\"%1\"").arg(target)))
                    return fail("the exported report has no coverage section target");
                status->click();
                emit browser->anchorClicked(QUrl(href));
                if (finding.section != Section::IncompleteStages && (!openDiagramFinding() || !dock->isVisible()))
                    return fail("the diagram coverage link did not reveal its Report section");
                auto* scroll = browser->verticalScrollBar();
                if (scroll->maximum() > 0 && scroll->value() == 0)
                    return fail("the blocker did not scroll to its Report section");
                if (finding.section == Section::UnsupportedRtl) {
                    const auto& rows = result->design->unsupported;
                    for (std::size_t i = 0; i < rows.size(); ++i) {
                        const auto& loc = rows[i].loc;
                        if (loc.line == 0 || !QFileInfo(QString::fromStdString(loc.file)).isFile())
                            continue;
                        const auto source = QStringLiteral("opencdc-unsupported:%1").arg(i);
                        if (!links.contains(source))
                            return fail("an unsupported RTL entry lacks its source link");
                        emit browser->anchorClicked(QUrl(source));
                        if (window.sourceViewer()->currentFile() != QString::fromStdString(loc.file) ||
                            window.sourceViewer()->highlightedLine() != static_cast<int>(loc.line))
                            return fail("the unsupported RTL source link did not open its location");
                        break;
                    }
                }
                if (finding.section == Section::LoopCuts) {
                    const auto& cuts = result->cdc->combinationalLoopCuts;
                    if (cuts.size() != finding.count)
                        return fail("the loop cut list does not match the blocker count");
                    const auto& first = cuts.front();
                    for (const auto& [site, phrase] : {std::pair{&first.dependency, "opencdc-loop-dependency:0"},
                                                       std::pair{&first.dependent, "opencdc-loop-dependent:0"}}) {
                        const auto& loc = opencdc::cdc::loopEndpointLocation(*result->view, *site);
                        const auto file = QString::fromStdString(loc.file);
                        if (loc.line == 0 || !QFileInfo(file).isFile())
                            continue;
                        const auto source = QString::fromLatin1(phrase);
                        if (!links.contains(source))
                            return fail("a loop cut lacks its source link");
                        emit browser->anchorClicked(QUrl(source));
                        if (window.sourceViewer()->currentFile() != file ||
                            window.sourceViewer()->highlightedLine() != static_cast<int>(loc.line))
                            return fail("a loop cut opened the wrong source location");
                    }
                }
            }
            if (finding.section == Section::UnresolvedRegisters) {
                if (!exported.contains(QStringLiteral("href=\"#unresolved-registers\"")) ||
                    !exported.contains(QStringLiteral("id=\"unresolved-registers\"")))
                    return fail("the exported report has no unresolved register list");
                emit browser->anchorClicked(QUrl(href));
                if (!openDiagramFinding())
                    return fail("the diagram coverage notice omitted its detail action");
                auto* tree = window.clockView()->tree();
                auto* selected = tree->currentItem();
                auto* group = selected ? selected->parent() : nullptr;
                auto* load = window.clockView()->findChild<QPushButton*>(QStringLiteral("loadUnresolvedRegisters"));
                const int initial = static_cast<int>(std::min<std::size_t>(finding.count, 500));
                if (!clocksDock->isVisible() || !group || !group->isExpanded() ||
                    group->text(5).toULongLong() != finding.count || group->childCount() != initial || !load)
                    return fail("the blocker did not open the unresolved-only clock group");
                if (finding.count > 500) {
                    if (load->isHidden())
                        return fail("additional unresolved registers cannot be loaded");
                    load->click();
                    if (group->childCount() != static_cast<int>(std::min<std::size_t>(finding.count, 1000)))
                        return fail("loading more unresolved registers did not append the next page");
                }
                if (static_cast<std::size_t>(group->childCount()) == finding.count && !load->isHidden())
                    return fail("the load button remained after all unresolved registers were visible");
                auto* item = group->child(group->childCount() - 1);
                const auto file = item->data(0, Qt::UserRole).toString();
                const auto line = item->data(0, Qt::UserRole + 1).toInt();
                if (line > 0 && QFileInfo(file).isFile()) {
                    emit tree->itemDoubleClicked(item, 0);
                    if (window.sourceViewer()->currentFile() != file || window.sourceViewer()->highlightedLine() != line)
                        return fail("the unresolved register did not open its source line");
                }
            }
            if (finding.section == Section::SkippedSources || finding.section == Section::SkippedDestinations) {
                const bool source = finding.section == Section::SkippedSources;
                const auto anchor = source ? QStringLiteral("skipped-sources") : QStringLiteral("skipped-destinations");
                if (!exported.contains(QStringLiteral("href=\"#%1\"").arg(anchor)) ||
                    !exported.contains(QStringLiteral("id=\"%1\"").arg(anchor)))
                    return fail("the exported report lacks the skipped connection target");
                emit browser->anchorClicked(QUrl(href));
                if (!openDiagramFinding())
                    return fail("the diagram coverage notice omitted its detail action");
                auto* table = window.skippedConnectionView()->table();
                const auto& cdc = *result->cdc;
                const auto& rows = source ? cdc.skippedFromUnclockedSources : cdc.skippedToUnclockedDestinations;
                if (!skippedDock->isVisible() || rows.empty() ||
                    static_cast<std::size_t>(table->model()->rowCount()) != rows.size())
                    return fail("the blocker did not display the skipped connections in its scope");
                const auto& first = rows.front();
                if (table->model()->index(0, 3).data().toString().toStdString() != first.pinName() ||
                    table->model()->index(0, 5).data().toString().toStdString() !=
                        opencdc::cdc::toString(cdc.nodes.at(first.destination).kind))
                    return fail("the skipped connection table omitted the input or destination kind");
                if (const auto* capture =
                        opencdc::cdc::skippedRegisterCapture(result->clocks.get(), cdc.nodes.at(first.source).kind,
                                                             cdc.nodes.at(first.destination), first);
                    capture && table->model()->index(0, 6).data().toString().toStdString() !=
                        opencdc::cdc::skippedCaptureClocks(*result->clocks, *capture))
                    return fail("the skipped input did not show its capture clock and edge");
                for (const int column : {0, 2}) {
                    const auto& node = cdc.nodes.at(column == 0 ? first.source : first.destination);
                    const auto index = table->model()->index(0, column);
                    const auto file = QString::fromStdString(node.loc.file);
                    const auto name = column == 0
                        ? opencdc::cdc::skippedSourceName(result->view.get(), node, first) : node.name;
                    if (index.data().toString() != QString::fromStdString(name))
                        return fail("the skipped connection table showed an unrelated endpoint");
                    if (node.loc.line > 0 && QFileInfo(file).isFile()) {
                        emit table->doubleClicked(index);
                        if (window.sourceViewer()->currentFile() != file ||
                            window.sourceViewer()->highlightedLine() != static_cast<int>(node.loc.line))
                            return fail("the skipped connection endpoint did not reveal its source");
                    }
                }
            }
            if (finding.section == Section::SkippedOutputs) {
                if (!exported.contains(QStringLiteral("href=\"#skipped-timed-outputs\"")) ||
                    !exported.contains(QStringLiteral("id=\"skipped-timed-outputs\"")))
                    return fail("the exported report lacks the timed output details");
                emit browser->anchorClicked(QUrl(href));
                if (!openDiagramFinding())
                    return fail("the diagram coverage notice omitted its detail action");
                auto* table = window.skippedConnectionView()->table();
                const auto& cdc = *result->cdc;
                const auto& rows = cdc.skippedToTimedOutputs;
                if (!skippedDock->isVisible() || rows.empty() ||
                    static_cast<std::size_t>(table->model()->rowCount()) != rows.size())
                    return fail("the blocker did not show the unverified timed output connections");
                const auto& row = rows.front();
                const auto& source = cdc.nodes.at(row.source);
                if (table->model()->index(0, 0).data().toString().toStdString() != source.name ||
                    table->model()->index(0, 2).data().toString().toStdString() != row.port ||
                    !table->model()->index(0, 6).data().toString().contains(QString::fromStdString(row.clock)) ||
                    table->model()->index(0, 8).data().toString().toStdString() != row.checksName())
                    return fail("the timed output table omitted its endpoints, clock or unverified checks");
                for (const auto& [column, loc] : {std::pair{0, &source.loc}, std::pair{2, &row.portLocation},
                                                   std::pair{7, &row.constraintLocation}}) {
                    const auto file = QString::fromStdString(loc->file);
                    if (loc->line > 0 && QFileInfo(file).isFile()) {
                        emit table->doubleClicked(table->model()->index(0, column));
                        if (window.sourceViewer()->currentFile() != file ||
                            window.sourceViewer()->highlightedLine() != static_cast<int>(loc->line))
                            return fail("the timed output table opened an unrelated source line");
                    }
                }
            }
            if (finding.matchesPath) {
                paths->setTextFilter(QStringLiteral("nonexistent-blocker-test-signal"));
                pathsDock->close();
                emit browser->anchorClicked(QUrl(href));
                if (clearPath->isHidden() || !pathsDock->isVisible() ||
                    static_cast<std::size_t>(paths->visibleRows()) != finding.count)
                    return fail("the blocker did not open the exact CDC Paths subset");
                const auto* model = paths->table()->model();
                for (int row = 0; row < model->rowCount(); ++row) {
                    bool ok = false;
                    const auto id = model->index(row, 0).data().toULongLong(&ok);
                    if (!ok || id >= result->cdc->paths.size() || !finding.matchesPath(result->cdc->paths[id]))
                        return fail("the filtered path table includes an unrelated crossing");
                }
                const auto selected = paths->currentPath();
                if (!selected || !finding.matchesPath(result->cdc->paths.at(*selected)))
                    return fail("the path details do not belong to the blocker");
                clearPath->click();
                if (!clearPath->isHidden() || paths->visibleRows() != 0)
                    return fail("clearing the blocker did not restore the previous path filters");
                paths->setTextFilter({});
            }
            if (finding.matchesOutput) {
                auto* waiverFilter = outputs->waiverFilter();
                waiverFilter->setCurrentIndex(waiverFilter->findData(QStringLiteral("waived")));
                emit browser->anchorClicked(QUrl(href));
                const auto selected = outputs->currentOutput();
                if (!outputsDock->isVisible() || static_cast<std::size_t>(outputs->visibleRows()) != finding.count ||
                    !selected || !finding.matchesOutput(result->cdc->outputs.at(*selected)))
                    return fail("the output blocker did not show unwaived output crossings");
            }
            if (finding.matchesDiagnostic || finding.matchesPath)
                filteredLink = href;
            if (!finding.matchesDiagnostic)
                continue;

            emit browser->anchorClicked(QUrl(href));
            if (clear->isHidden() || !messagesDock->isVisible())
                return fail("the blocker link did not open filtered Messages");
            int relevant = 0;
            int sourceRow = -1;
            const opencdc::SourceLocation* sourceLocation = nullptr;
            for (const auto& diagnostic : result->diagnostics) {
                if (!finding.matchesDiagnostic(diagnostic))
                    continue;
                if (messageModel->index(relevant, 1).data().toString() != QString::fromStdString(diagnostic.code) ||
                    messageModel->index(relevant, 3).data().toString() != QString::fromStdString(toString(diagnostic.location)))
                    return fail("the Messages filter does not match the blocker in analysis order");
                if (!sourceLocation && diagnostic.location.line > 0 &&
                    QFileInfo(QString::fromStdString(diagnostic.location.file)).isFile()) {
                    sourceRow = relevant;
                    sourceLocation = &diagnostic.location;
                }
                ++relevant;
            }
            if (relevant != messageModel->rowCount() || static_cast<std::size_t>(relevant) != finding.count)
                return fail("the Messages filter count does not match the blocker");
            if (sourceLocation) {
                messages->setCurrentIndex(messageModel->index(sourceRow, 0));
                openSource->click();
                if (window.sourceViewer()->currentFile() != QString::fromStdString(sourceLocation->file) ||
                    window.sourceViewer()->highlightedLine() != static_cast<int>(sourceLocation->line))
                    return fail("activating the diagnostic did not reveal its source");
            }
            clear->click();
            if (!clear->isHidden() || static_cast<std::size_t>(messageModel->rowCount()) != result->diagnostics.size())
                return fail("clearing the Messages filter did not restore all diagnostics");
            if (sourceLocation && (!openSource->isEnabled() ||
                messages->currentIndex().siblingAtColumn(3).data().toString() != QString::fromStdString(toString(*sourceLocation))))
                return fail("clearing the Messages filter did not retain the selected diagnostic");
        }

        if (!filteredLink.isEmpty())
            emit browser->anchorClicked(QUrl(filteredLink));
        const QPersistentModelIndex oldRoot(window.hierarchyTree()->model()->index(0, 0));
        window.setProject(*window.project());
        if (!status->isHidden() || !browser->toPlainText().isEmpty() || !clear->isHidden() ||
            !clearPath->isHidden() || messageModel->rowCount() != 0 || openSource->isEnabled() || oldRoot.isValid() ||
            window.hierarchyTree()->model()->rowCount() != 0)
            return fail("replacing the project retained the previous Strict CDC result");
        std::puts(summary.c_str());
        return 0;
    };
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &window,
                     [&](const auto& result) { QApplication::exit(check(result)); });
    QTimer::singleShot(0, &window, [&window] { window.runAnalysis(); });
    QTimer::singleShot(20000, &window, [] { QApplication::exit(fail("Strict CDC test timed out")); });
    window.show();
    return QApplication::exec();
}

#if defined(__APPLE__)
bool checkExportWriteFailure(MainWindow& window, const QTemporaryDir& dir) {
    const auto output = dir.filePath(QStringLiteral("report write test"));
    if (!QDir().mkdir(output))
        return false;
    const QDir destination(output);
    const auto html = destination.filePath(QStringLiteral("report.html"));
    const auto sdc = destination.filePath(QStringLiteral("previous.sdc"));
    const auto alias = destination.filePath(QStringLiteral("suggested.sdc"));
    const auto svg = destination.filePath(QStringLiteral("schematic.svg"));
    const auto png = destination.filePath(QStringLiteral("schematic.png"));
    const auto csv = destination.filePath(QStringLiteral("paths.csv"));
    QStringList files{html, sdc, svg, png};
    for (const auto& report : opencdc::engine::kCsvReports)
        files.push_back(destination.filePath(QString::fromLatin1(report.name)));
    const QByteArray prior(32768, '#');
    for (const auto& file : files) {
        QFile old(file);
        if (!old.open(QIODevice::WriteOnly) || old.write(prior) != prior.size() || !old.flush())
            return false;
    }
    std::error_code linkError;
    std::filesystem::create_symlink("previous.sdc", opencdc::fromUtf8(alias.toStdString()), linkError);
    if (linkError)
        return false;
    const auto sdcPath = opencdc::fromUtf8(sdc.toStdString());
    const auto compressed = destination.filePath(QStringLiteral("compressed.sdc"));
    const auto compressedPath = opencdc::fromUtf8(compressed.toStdString());
    struct stat status {};
    const bool hasCompression =
        QProcess::execute(QStringLiteral("/usr/bin/ditto"), {QStringLiteral("--hfsCompression"), sdc, compressed}) == 0 &&
        ::stat(compressedPath.c_str(), &status) == 0 && (status.st_flags & UF_COMPRESSED);
    if (hasCompression) {
        std::filesystem::rename(compressedPath, sdcPath, linkError);
        if (linkError || ::chmod(sdcPath.c_str(), 0640) != 0 ||
            ::setxattr(sdcPath.c_str(), "org.opencdc.test", "keep", 4, 0, 0) != 0)
            return false;
    }

    auto* schematic = window.schematicView();
    const auto& paths = window.lastResult()->cdc->paths;
    if (!paths.empty())
        schematic->showPath(paths.front().id);
    const bool draw = !paths.empty();
    const auto exportReports = [&] {
        return std::array{window.exportHtmlReport(html), window.exportSuggestedSdc(alias),
                          window.exportCsv(output), draw ? schematic->exportSvg(svg) : QString(),
                          draw ? schematic->exportPng(png) : QString()};
    };
    const auto newFile = destination.filePath(QStringLiteral("new.sdc"));
    struct rlimit original {};
    if (::getrlimit(RLIMIT_FSIZE, &original) != 0)
        return false;
    auto limit = original;
    limit.rlim_cur = 0;
    const auto handler = std::signal(SIGXFSZ, SIG_IGN);
    if (handler == SIG_ERR)
        return false;
    if (::setrlimit(RLIMIT_FSIZE, &limit) != 0) {
        std::signal(SIGXFSZ, handler);
        return false;
    }
    const auto failures = exportReports();
    const auto newFailure = window.exportSuggestedSdc(newFile);
    const bool restored = ::setrlimit(RLIMIT_FSIZE, &original) == 0;
    std::signal(SIGXFSZ, handler);
    if (!restored)
        return false;
    const std::array destinations{html, alias, csv, svg, png};
    for (std::size_t i = 0; i < (draw ? destinations.size() : 3); ++i)
        if (!failures[i].contains(destinations[i]))
            return false;
    bool intact = !QFileInfo::exists(newFile);
    if (!intact)
        std::fprintf(stderr, "Failed export left a new file: %s\n", qPrintable(newFile));
    for (const auto& file : files) {
        QFile old(file);
        if (!old.open(QIODevice::ReadOnly) || old.readAll() != prior) {
            std::fprintf(stderr, "Failed export changed an existing file: %s\n", qPrintable(file));
            intact = false;
        }
    }
    if (!intact || !newFailure.contains(newFile) ||
        !std::filesystem::is_symlink(opencdc::fromUtf8(alias.toStdString()), linkError))
        return false;
    if (hasCompression && (::stat(sdcPath.c_str(), &status) != 0 || !(status.st_flags & UF_COMPRESSED)))
        return false;
    const auto violationTable = destination.filePath(QStringLiteral("violations.csv"));
    const auto outputTable = destination.filePath(QStringLiteral("unknown_module_boundaries.csv"));
    if (!QFile::remove(violationTable))
        return false;
    if (QProcess::execute(QStringLiteral("/bin/chmod"),
                          {QStringLiteral("+a"), QStringLiteral("everyone deny delete"), outputTable}) == 0) {
        const auto error = window.exportCsv(output);
        if (QProcess::execute(QStringLiteral("/bin/chmod"), {QStringLiteral("-N"), outputTable}) != 0 ||
            !error.contains(QStringLiteral("cannot publish report")) || !error.contains(outputTable) ||
            QFileInfo::exists(violationTable))
            return false;
        for (const auto* name : {"paths.csv", "waivers.csv", "outputs.csv", "skipped_connections.csv", "unknown_module_boundaries.csv"}) {
            QFile old(destination.filePath(QString::fromLatin1(name)));
            if (!old.open(QIODevice::ReadOnly) || old.readAll() != prior)
                return false;
        }
        if (!destination.entryList({QStringLiteral(".opencdc-report-*")}, QDir::Files | QDir::Hidden).isEmpty())
            return false;
        std::puts("Verified desktop CSV group rollback");
    }
    for (const auto& error : exportReports())
        if (!error.isEmpty())
            return false;
    for (const auto& file : files) {
        if (!draw && (file == svg || file == png))
            continue;
        QFile saved(file);
        if (!saved.open(QIODevice::ReadOnly) || saved.size() <= 0 || saved.readAll() == prior)
            return false;
    }
    if ((draw && QImage(png).isNull()) ||
        !std::filesystem::is_symlink(opencdc::fromUtf8(alias.toStdString()), linkError) ||
        !destination.entryList({QStringLiteral(".opencdc-report-*")}, QDir::Files | QDir::Hidden).isEmpty())
        return false;
    if (hasCompression) {
        std::array<char, 4> attr{};
        if (::stat(sdcPath.c_str(), &status) != 0 || (status.st_flags & UF_COMPRESSED) ||
            (status.st_mode & 0777) != 0640 ||
            ::getxattr(sdcPath.c_str(), "org.opencdc.test", attr.data(), attr.size(), 0, 0) !=
                static_cast<ssize_t>(attr.size()) ||
            std::string_view(attr.data(), attr.size()) != "keep")
            return false;
        std::puts("Verified compressed desktop report failure and replacement");
    }
    std::puts("Verified desktop export write failure protection");
    return true;
}

bool checkExportProtection(MainWindow& window, const QString& analyzed, const QTemporaryDir& dir) {
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    const auto original = read(analyzed);
    const auto analyzedTarget = QFileInfo(analyzed).canonicalFilePath();
    const auto savedAs = dir.filePath(QStringLiteral("export guard save as.ocdc.json"));
    if (original.isEmpty() || !window.saveProjectAs(savedAs))
        return false;
    const auto saved = read(savedAs);
    const auto suggestedAlias = dir.filePath(QStringLiteral("suggested.sdc"));
    const auto output = dir.filePath(QStringLiteral("outputs.csv"));
    const auto path = [](const QString& file) { return opencdc::fromUtf8(file.toStdString()); };
    std::error_code ec;
    std::filesystem::create_symlink(path(savedAs).filename(), path(suggestedAlias), ec);
    if (ec)
        return false;
    std::filesystem::create_hard_link(path(savedAs), path(output), ec);
    if (ec)
        return false;
    const auto inputConflict = [](const QString& message, const QString& outputPath, const QString& inputPath) {
        return message.contains(QStringLiteral("would overwrite project input")) &&
               message.contains(outputPath) && message.contains(inputPath);
    };
    if (!inputConflict(window.exportHtmlReport(analyzed), analyzed, analyzed) ||
        !inputConflict(window.exportSuggestedSdc(suggestedAlias), suggestedAlias, savedAs) ||
        !inputConflict(window.exportCsv(dir.path()), output, savedAs))
        return false;
    if (!window.lastResult()->cdc->paths.empty()) {
        const auto* result = window.lastResult().get();
        auto* schematic = window.schematicView();
        schematic->showPath(result->cdc->paths.front().id);
        if (!inputConflict(schematic->exportSvg(savedAs), savedAs, savedAs) ||
            !inputConflict(schematic->exportPng(savedAs), savedAs, savedAs))
            return false;
    }
    if (read(analyzed) != original || saved.isEmpty() || read(savedAs) != saved ||
        !std::filesystem::is_symlink(path(suggestedAlias), ec) ||
        !std::filesystem::equivalent(path(output), path(savedAs), ec) ||
        QFileInfo::exists(dir.filePath(QStringLiteral("paths.csv"))) ||
        QFileInfo::exists(dir.filePath(QStringLiteral("violations.csv"))) ||
        QFileInfo::exists(dir.filePath(QStringLiteral("waivers.csv"))))
        return false;
    const auto aliases = dir.filePath(QStringLiteral("csv aliases"));
    if (!QDir().mkdir(aliases))
        return false;
    for (const auto* name : {"paths.csv", "outputs.csv"}) {
        std::filesystem::create_symlink("new.csv", path(aliases) / name, ec);
        if (ec)
            return false;
    }
    const auto conflict = window.exportCsv(aliases);
    if (!conflict.contains(QStringLiteral("conflicts with report output")) ||
        !conflict.contains(QStringLiteral("paths.csv")) || !conflict.contains(QStringLiteral("outputs.csv")) ||
        QFileInfo::exists(QDir(aliases).filePath(QStringLiteral("new.csv"))) ||
        QFileInfo::exists(QDir(aliases).filePath(QStringLiteral("violations.csv"))) ||
        QFileInfo::exists(QDir(aliases).filePath(QStringLiteral("waivers.csv"))))
        return false;
    for (const auto* name : {"skipped_connections.csv", "unknown_module_boundaries.csv"}) {
        const auto folder = dir.filePath(QString::fromLatin1(name) + QStringLiteral(" input alias"));
        if (!QDir().mkdir(folder))
            return false;
        const auto target = QDir(folder).filePath(QString::fromLatin1(name));
        std::filesystem::create_symlink(path(savedAs), path(target), ec);
        if (ec || !inputConflict(window.exportCsv(folder), target, savedAs) || read(savedAs) != saved ||
            QDir(folder).entryList(QDir::Files | QDir::NoDotAndDotDot).size() != 1)
            return false;
    }
    std::puts("Verified desktop export destination protection");

    const auto savedEntry = dir.filePath(QStringLiteral("saved project link.ocdc.json"));
    std::filesystem::create_symlink(path(savedAs).filename(), path(savedEntry), ec);
    if (ec || !window.saveProjectAs(savedEntry))
        return false;
    // Re-link the CSV destination to the now-published manifest inode.
    if (!std::filesystem::remove(path(output), ec) || ec)
        return false;
    std::filesystem::create_hard_link(path(savedAs), path(output), ec);
    if (ec)
        return false;
    const auto savedTarget = QFileInfo(savedEntry).canonicalFilePath();
    const auto replacement = dir.filePath(QStringLiteral("new link target.ocdc.json"));
    QFile replacementFile(replacement);
    const QByteArray marker = "live manifest target\n";
    if (!replacementFile.open(QIODevice::WriteOnly) || replacementFile.write(marker) != marker.size())
        return false;
    replacementFile.close();
    for (const auto& entry : {analyzed, savedEntry}) {
        if (!std::filesystem::is_symlink(path(entry), ec) || !std::filesystem::remove(path(entry), ec) || ec)
            return false;
        std::filesystem::create_symlink(path(replacement).filename(), path(entry), ec);
        if (ec)
            return false;
    }
    const auto analyzedError = window.exportHtmlReport(analyzedTarget);
    const auto savedError = window.exportSuggestedSdc(suggestedAlias);
    if (!inputConflict(analyzedError, analyzedTarget, analyzedTarget) ||
        !inputConflict(savedError, suggestedAlias, savedTarget)) {
        std::fprintf(stderr, "Retargeted manifest bytes preserved (analyzed / saved): %d / %d\n",
                     read(analyzedTarget) == original, read(savedTarget) == saved);
        return false;
    }
    if (!inputConflict(window.exportHtmlReport(replacement), replacement, savedEntry) ||
        !inputConflict(window.exportCsv(dir.path()), output, savedTarget))
        return false;
    if (!window.lastResult()->cdc->paths.empty()) {
        auto* schematic = window.schematicView();
        if (!inputConflict(schematic->exportSvg(savedTarget), savedTarget, savedTarget) ||
            !inputConflict(schematic->exportPng(analyzedTarget), analyzedTarget, analyzedTarget))
            return false;
    }
    if (read(analyzedTarget) != original || read(savedTarget) != saved || read(replacement) != marker ||
        QFileInfo::exists(dir.filePath(QStringLiteral("paths.csv"))) ||
        QFileInfo::exists(dir.filePath(QStringLiteral("violations.csv"))) ||
        QFileInfo::exists(dir.filePath(QStringLiteral("waivers.csv"))) ||
        !window.exportHtmlReport(dir.filePath(QStringLiteral("independent report.html"))).isEmpty())
        return false;
    if (!std::filesystem::remove(path(analyzed), ec) || ec)
        return false;
    std::filesystem::create_symlink(path(analyzedTarget).filename(), path(analyzed), ec);
    if (ec)
        return false;
    std::puts("Verified desktop report protection for retargeted manifest links");
    return window.saveProjectAs(analyzed);
}

bool checkCompressedProjectSave(MainWindow& window, const QString& saved, const QTemporaryDir& dir) {
    const auto plain = dir.filePath(QStringLiteral("padded board.ocdc.json"));
    const auto compressed = dir.filePath(QStringLiteral("compressed board.ocdc.json"));
    QFile project(saved);
    QFile padded(plain);
    if (!project.open(QIODevice::ReadOnly) || !padded.open(QIODevice::WriteOnly))
        return false;
    const auto bytes = project.readAll();
    const QByteArray padding(32768, ' ');
    if (bytes.isEmpty() || padded.write(bytes) != bytes.size() || padded.write(padding) != padding.size() ||
        !padded.flush())
        return false;
    padded.close();

    const auto path = opencdc::fromUtf8(compressed.toStdString());
    struct stat status {};
    const int ditto = QProcess::execute(QStringLiteral("/usr/bin/ditto"),
                                       {QStringLiteral("--hfsCompression"), plain, compressed});
    if (ditto == 0 && ::stat(path.c_str(), &status) != 0)
        return false;
    if (ditto != 0 || !(status.st_flags & UF_COMPRESSED)) {
        std::puts("Skipped compressed project save because ditto did not create a compressed fixture");
        return true;
    }
    if (!window.openProject(compressed))
        return false;
    auto changed = *window.project();
    ++changed.options.waiverExpiryWarningDays;
    if (!window.setProject(changed, compressed) || !window.openProject(compressed) ||
        window.project()->options.waiverExpiryWarningDays != changed.options.waiverExpiryWarningDays ||
        ::stat(path.c_str(), &status) != 0 || (status.st_flags & UF_COMPRESSED))
        return false;
    std::puts("Verified compressed desktop project save");
    return window.openProject(saved);
}

bool checkProjectSaveGuards(MainWindow& window, const QString& saved, const QTemporaryDir& dir) {
    using namespace opencdc;
    const auto file = fromUtf8(saved.toStdString());
    const auto original = *window.project();
    std::error_code ec;

    QFile input(dir.filePath(QStringLiteral("protected-save-input.v")));
    const QByteArray rtl = "module save_input; endmodule\n";
    if (!input.open(QIODevice::WriteOnly) || input.write(rtl) != rtl.size())
        return false;
    input.close();
    const auto inputAlias = dir.filePath(QStringLiteral("input-backed project.ocdc.json"));
    const auto source = fromUtf8(input.fileName().toStdString());
    std::filesystem::create_symlink(source.filename(), fromUtf8(inputAlias.toStdString()), ec);
    if (ec)
        return false;
    auto draft = original;
    draft.sources.push_back(source);
    const int inputRow = window.messageTable()->model()->rowCount();
    if (window.setProject(draft, inputAlias) || window.project()->projectFile != file ||
        window.messageTable()->model()->rowCount() != inputRow + 1 ||
        window.messageTable()->model()->index(inputRow, 1).data().toString() != QStringLiteral("PRJ-WRITE") ||
        !window.messageTable()->model()->index(inputRow, 2).data().toString().contains(QStringLiteral("would overwrite project input")) ||
        !input.open(QIODevice::ReadOnly) || input.readAll() != rtl)
        return false;
    input.close();
    std::puts("Verified desktop project save protects inputs");

    const auto alias = dir.filePath(QStringLiteral("links/shortcuts/linked board.ocdc.json"));
    const auto aliasPath = fromUtf8(alias.toStdString());
    std::filesystem::create_directories(aliasPath.parent_path(), ec);
    if (ec)
        return false;
    std::filesystem::create_symlink(std::filesystem::path("../..") / file.filename(), aliasPath, ec);
    if (ec)
        return false;
    QFile record(QString::fromStdString(toUtf8(detail::journalPath(file))));
    if (!record.open(QIODevice::WriteOnly) || record.write("pending", 7) != 7)
        return false;
    record.close();
    for (const auto& name : {saved, alias}) {
        const auto row = window.messageTable()->model()->rowCount();
        if (window.saveProjectAs(name) || window.messageTable()->model()->rowCount() != row + 1 ||
            window.messageTable()->model()->index(row, 1).data().toString() != QStringLiteral("PRJ-RECOVER"))
            return false;
    }
    if (!record.open(QIODevice::ReadOnly) || record.readAll() != "pending")
        return false;
    record.close();
    if (!record.remove())
        return false;

    auto external = original;
    external.options.waiverExpiryWarningDays = 8; // the fixture saved 7, so the file length is unchanged
    if (engine::saveProjectFile(external, file))
        return false;
    auto stale = original;
    stale.name = "stale editor";
    const auto row = window.messageTable()->model()->rowCount();
    if (window.setProject(stale, saved) || window.messageTable()->model()->rowCount() != row + 1 ||
        window.messageTable()->model()->index(row, 1).data().toString() != QStringLiteral("PRJ-STALE"))
        return false;
    const auto copy = dir.filePath(QStringLiteral("editor copy.ocdc.json"));
    if (!window.saveProjectAs(copy))
        return false;
    const auto copied = engine::loadProjectFile(fromUtf8(copy.toStdString()));
    if (!copied || copied.value().name != original.name)
        return false;
    if (!window.openProject(saved) || window.project()->options.waiverExpiryWarningDays != 8)
        return false;
    auto fresh = *window.project();
    fresh.options.waiverExpiryWarningDays = original.options.waiverExpiryWarningDays;
    if (!window.setProject(fresh, saved) || !window.saveProjectAs(saved) || !window.saveProjectAs(alias))
        return false;
    if (!std::filesystem::is_symlink(aliasPath) || !window.openProject(alias) ||
        window.project()->sources != fresh.sources || window.project()->constraints != fresh.constraints ||
        !window.openProject(saved) || window.project()->sources != fresh.sources ||
        window.project()->constraints != fresh.constraints)
        return false;
    std::puts("Verified cross-directory linked desktop project save");
    return true;
}
#endif

/// Project editing: the editor shows the project as loaded and gives it back
/// unchanged; removing, re-adding and re-labelling a source, adding a
/// parameter and a constraint, saving under a new name and reopening keeps
/// every edit; the saved project analyzes like the original.
int runEditTest(MainWindow& window, const QString& project, const QStringList& netlists, const QString& screenshot) {
#if defined(__APPLE__)
    const QTemporaryDir csvDirectory;
    const auto* recover = window.findChild<QAction*>(QStringLiteral("recoverCsvExport"));
    if (!csvDirectory.isValid() || !recover || !recover->isEnabled() ||
        !window.recoverCsvExport(csvDirectory.path()).isEmpty() ||
        window.recoverCsvExport(csvDirectory.filePath(QStringLiteral("missing"))).isEmpty() ||
        window.project() || window.lastResult())
        return fail("CSV recovery is unavailable without a project");
    std::puts("Verified desktop CSV recovery without an open project");
#endif
    if (!window.openProject(project, netlists))
        return fail("project could not be loaded");
    const auto orig = *window.project();
    opencdc::gui::ProjectEditor editor(orig, QString());
    if (editor.sourceTable()->rowCount() != static_cast<int>(orig.sources.size()) ||
        editor.constraintTable()->rowCount() != static_cast<int>(orig.constraints.size()))
        return fail("project editor does not show the project");
    auto same = editor.config();
    if (opencdc::engine::projectToJson(same, {}) != opencdc::engine::projectToJson(orig, {}) ||
        same.projectFile != orig.projectFile || same.importedFrom != orig.importedFrom ||
        same.importNotes.size() != orig.importNotes.size())
        return fail("project editor changes a project it did not edit");
    auto* selector = editor.findChild<QComboBox*>(QStringLiteral("constraintDialect"));
    if (!selector || selector->count() != 2 ||
        selector->currentData().toInt() != static_cast<int>(orig.constraintDialect))
        return fail("the editor does not show the current constraint dialect");
    const int originalDialect = selector->currentIndex();
    selector->setCurrentIndex(1 - originalDialect);
    if (editor.config().constraintDialect == orig.constraintDialect)
        return fail("changing the constraint dialect does not update the project");
    selector->setCurrentIndex(originalDialect);
    if (orig.sources.empty())
        return fail("project has no sources");

    const auto last = static_cast<int>(orig.sources.size()) - 1;
    const auto lastFile = QString::fromStdString(opencdc::toUtf8(orig.sources.back()));
    const QFileInfo lastInfo(lastFile);
    const auto* sourceTable = editor.sourceTable();
    if (sourceTable->item(last, 0)->text() != lastInfo.fileName() ||
        sourceTable->item(last, 0)->toolTip() != QDir::toNativeSeparators(lastFile) ||
        sourceTable->item(last, 2)->text().isEmpty())
        return fail("the loaded editor did not visibly show the filename and folder");
    if (!screenshot.isEmpty()) {
        auto* tabs = editor.findChild<QTabWidget*>();
        if (!tabs)
            return fail("the source editor tab is missing");
        tabs->setCurrentIndex(1);
        editor.show();
        QApplication::processEvents();
        if (!editor.grab().save(screenshot))
            return fail("could not save the source editor preview");
        editor.hide();
    }

    const QTemporaryDir sourceFixture;
    if (!sourceFixture.isValid())
        return fail("could not create the source list fixture");
    const QDir root(QFileInfo(sourceFixture.path()).canonicalFilePath());
    opencdc::engine::ProjectConfig fileList;
    fileList.name = "source list fixture";
    fileList.projectFile = opencdc::fromUtf8(root.filePath(QStringLiteral("files.ocdc.json")).toStdString());
    opencdc::gui::ProjectEditor newEditor(fileList, root.path());
    const auto a = root.filePath(QStringLiteral("board one/shared.vhd"));
    const auto b = root.filePath(QStringLiteral("board two/shared.vhd"));
    const auto longName = QString(80, u'W') + QStringLiteral(".sv");
    const auto c = root.filePath(longName);
    const auto external = QDir::cleanPath(root.filePath(QStringLiteral("../external/outside.v")));
    auto* selectedPath = newEditor.findChild<QLineEdit*>(QStringLiteral("selectedSourcePath"));
    auto* sourceTabs = newEditor.findChild<QTabWidget*>();
    if (!selectedPath || !selectedPath->isReadOnly() || !selectedPath->text().isEmpty() || !sourceTabs)
        return fail("the source editor did not offer a read-only path for the selected file");
    newEditor.addSources({a, b, a, c, external});
    if (selectedPath->text() != QDir::toNativeSeparators(a))
        return fail("adding sources did not display the first added file's full path");
    newEditor.setSourceLibrary(1, QStringLiteral("board_two"));
    newEditor.moveSource(1, -1);
    auto* table = newEditor.sourceTable();
    const auto fresh = newEditor.config();
    if (table->rowCount() != 4 || table->item(0, 0)->text() != QStringLiteral("shared.vhd") ||
        table->item(1, 0)->text() != QStringLiteral("shared.vhd") ||
        table->item(0, 2)->text() != QStringLiteral("board two") ||
        table->item(1, 2)->text() != QStringLiteral("board one") ||
        table->item(2, 0)->text() != longName || table->item(2, 2)->text() != QStringLiteral(".") ||
        table->item(3, 2)->text() != QDir::toNativeSeparators(QFileInfo(external).path()) ||
        selectedPath->text() != QDir::toNativeSeparators(b) ||
        fresh.sources != std::vector{opencdc::fromUtf8(b.toStdString()), opencdc::fromUtf8(a.toStdString()),
                                      opencdc::fromUtf8(c.toStdString()), opencdc::fromUtf8(external.toStdString())} ||
        fresh.sourceLibraries.front() != "board_two")
        return fail("adding or reordering new sources lost visible filenames, full paths, or libraries");
    sourceTabs->setCurrentIndex(1);
    newEditor.show();
    QApplication::processEvents();
    if (table->viewport()->width() - table->horizontalHeader()->sectionViewportPosition(2) < 100 ||
        table->columnWidth(0) >= table->fontMetrics().horizontalAdvance(longName))
        return fail("a long source filename hid the folder column");
    if (selectedPath->width() < table->viewport()->width() - 100)
        return fail("the full path field did not expand with the source table");
    table->setCurrentCell(2, 1);
    selectedPath->selectAll();
    if (selectedPath->selectedText() != QDir::toNativeSeparators(c))
        return fail("the full path of a long source filename cannot be selected");
    while (table->rowCount())
        newEditor.removeSource(0);
    if (!selectedPath->text().isEmpty())
        return fail("clearing the source list retained a stale full path");
    newEditor.hide();
    if (opencdc::engine::saveProjectFile(fresh, fresh.projectFile))
        return fail("could not save the source list fixture");
    const auto savedFileList = opencdc::engine::loadProjectFile(fresh.projectFile);
    if (!savedFileList || savedFileList.value().sources != fresh.sources ||
        savedFileList.value().sourceLibraries != fresh.sourceLibraries)
        return fail("reopening the source list changed paths, order, or libraries");
    opencdc::gui::ProjectEditor reopenedSources(savedFileList.value(), root.path());
    const auto* reopenedPath = reopenedSources.findChild<QLineEdit*>(QStringLiteral("selectedSourcePath"));
    if (!reopenedPath || reopenedPath->text() != QDir::toNativeSeparators(b) ||
        reopenedSources.sourceTable()->item(0, 2)->text() != QStringLiteral("board two"))
        return fail("the reopened source list lost the selected file's folder or full path");

    // the module of a scoped constraint file is edited in the constraints
    // table and kept through save and reopen; a name that is no module is refused
    if (!orig.constraints.empty()) {
        const QString before = editor.constraintTable()->item(0, 1) ? editor.constraintTable()->item(0, 1)->text()
                                                                     : QString();
        editor.setConstraintScope(0, QStringLiteral("not a module"));
        if (editor.validationError().isEmpty())
            return fail("a module name with spaces is accepted for scoped constraints");
        editor.setConstraintScope(0, QStringLiteral("opencdc_scope_test"));
        if (!editor.validationError().isEmpty())
            return fail("a scoped constraint module is refused");
        const auto scoped = editor.config();
        if (scoped.constraintScopes.size() != orig.constraints.size() ||
            scoped.constraintScopes.front() != "opencdc_scope_test" || scoped.constraints != orig.constraints)
            return fail("the scoped constraint module is not in the configuration");
        const QTemporaryDir sdir;
        const QString sfile = sdir.filePath(QStringLiteral("scoped.ocdc.json"));
        if (!sdir.isValid() || !window.setProject(scoped, sfile) || !window.openProject(sfile))
            return fail("project with a scoped constraint file could not be saved and reopened");
        if (window.project()->constraintScopes != scoped.constraintScopes)
            return fail("the scoped constraint module is lost on save and reopen");
        opencdc::gui::ProjectEditor reEdit(*window.project(), QString());
        if (!reEdit.constraintTable()->item(0, 1) ||
            reEdit.constraintTable()->item(0, 1)->text() != QStringLiteral("opencdc_scope_test"))
            return fail("the editor does not show the module of a scoped constraint file");
        editor.setConstraintScope(0, before);
        if (opencdc::engine::projectToJson(editor.config(), {}) != opencdc::engine::projectToJson(orig, {}))
            return fail("clearing the scoped constraint module does not restore the project");
    }

    editor.removeSource(last);
    if (editor.validationError().isEmpty() != (orig.sources.size() > 1))
        return fail("validation of the source list is wrong");
    editor.addSources({lastFile, lastFile}); // duplicates are ignored
    editor.setSourceLibrary(last, QStringLiteral("edit_lib"));
    editor.setParameter(QStringLiteral("OPENCDC_EDIT_TEST"), QStringLiteral("1"));
    editor.removeSource(-1);              // no-op
    editor.moveSource(0, -1);             // no-op
    editor.setWaiverExpiryWarningDays(7); // saved as an option, kept on reopen
    if (!orig.constraints.empty())
        editor.addConstraints({QString::fromStdString(opencdc::toUtf8(orig.constraints.front()))}); // duplicate
    // an IP repository is added once (a duplicate is ignored) and saved with the project
    const QString repo = QDir::tempPath();
    editor.addIpRepository(repo);
    editor.addIpRepository(repo);
    if (editor.ipRepositoryList()->count() != static_cast<int>(orig.ipRepositories.size()) + 1)
        return fail("IP repository list is wrong");
    auto edited = editor.config();
    if (edited.ipRepositories.size() != orig.ipRepositories.size() + 1)
        return fail("IP repositories are not reflected in the configuration");
    edited.ipRepositories = orig.ipRepositories;
    if (edited.sources != orig.sources || edited.sourceLibraries.back() != "edit_lib" ||
        edited.constraints != orig.constraints || edited.parameters.size() != orig.parameters.size() + 1 ||
        edited.options.waiverExpiryWarningDays != 7)
        return fail("edits are not reflected in the configuration");

    // Keep the library only if it does not matter (Verilog file) for the analysis check below.
    if (opencdc::frontend::isVhdlFile(edited.sources.back()))
        edited.sourceLibraries.back() = orig.sourceLibraries.back();
    edited.parameters = orig.parameters;
    const QTemporaryDir dir;
    const QString saved = dir.filePath(QStringLiteral("edited board.ocdc.json"));
    if (!dir.isValid())
        return fail("could not create a test directory");
    QFile stagingNeighbor(saved + QStringLiteral(".tmp"));
    if (!stagingNeighbor.open(QIODevice::WriteOnly) || stagingNeighbor.write("keep", 4) != 4)
        return fail("could not create a neighboring file");
    stagingNeighbor.close();
    if (!window.setProject(edited, saved) || !window.saveProjectAs(saved))
        return fail("project could not be saved");
    if (!stagingNeighbor.open(QIODevice::ReadOnly) || stagingNeighbor.readAll() != "keep")
        return fail("saving the project modified a neighboring file");
    stagingNeighbor.close();
    if (!window.openProject(saved))
        return fail("saved project could not be reopened");
#if defined(__APPLE__)
    if (!checkProjectSaveGuards(window, saved, dir))
        return fail("desktop project save bypassed recovery, stale revision, or symbolic link checks");
    if (!checkCompressedProjectSave(window, saved, dir))
        return fail("desktop could not save and reopen a compressed project");
    const auto analyzedEntry = dir.filePath(QStringLiteral("analyzed project link.ocdc.json"));
    std::error_code analysisLinkError;
    std::filesystem::create_symlink(opencdc::fromUtf8(saved.toStdString()).filename(),
                                    opencdc::fromUtf8(analyzedEntry.toStdString()), analysisLinkError);
    if (analysisLinkError || !window.openProject(analyzedEntry))
        return fail("could not open the analyzed project through a symbolic link");
#endif
    const auto re = *window.project();
    if (opencdc::engine::projectToJson(re, {}) != opencdc::engine::projectToJson(edited, {}))
        return fail("reopened project differs from the saved one");

    int exitCode = -1;
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::finished, &window,
                     [&](const opencdc::gui::AnalysisController::ResultPtr& result) {
                         auto check = [&] {
                             if (!result || !result->cdc)
                                 return fail("saved project does not analyze");
#if defined(__APPLE__)
                             if (!checkExportProtection(window, analyzedEntry, dir))
                                 return fail("desktop exports did not protect the analyzed and active project inputs");
                             if (!checkExportWriteFailure(window, dir))
                                 return fail("desktop report write failure did not preserve existing outputs");
#endif
                             auto* source = window.sourceViewer();
                             const QString sourcePath = QString::fromStdString(opencdc::toUtf8(re.sources.front()));
                             if (!source->showLocation(sourcePath, 1))
                                 return fail("could not load a source from the edited project");
                             const int diagnostics = window.messageTable()->model()->rowCount();
                             const QString missing = dir.filePath(QStringLiteral("missing.ocdc.json"));
                             const auto sourceTitle = window.windowTitle();
                             if (window.openProject(missing) || window.lastResult() != result ||
                                 window.project()->projectFile != re.projectFile || source->currentFile() != sourcePath ||
                                 window.messageTable()->model()->rowCount() != diagnostics + 1 ||
                                 window.messageTable()->model()->index(diagnostics, 1).data().toString() != QStringLiteral("PRJ-OPEN"))
                                 return fail("a failed open replaced part of the active project or its results");

                             auto draft = re;
                             draft.name = "edited project";
                             const QString unwritable = dir.filePath(QStringLiteral("missing/dir/x.ocdc.json"));
                             if (window.setProject(draft, unwritable) || window.lastResult() != result ||
                                 window.project()->name != re.name || window.project()->projectFile != re.projectFile ||
                                 source->currentFile() != sourcePath || window.windowTitle() != sourceTitle ||
                                 window.messageTable()->model()->rowCount() != diagnostics + 2 ||
                                 window.messageTable()->model()->index(diagnostics + 1, 1).data().toString() != QStringLiteral("PRJ-WRITE"))
                                 return fail("a failed save activated the draft or discarded the last analysis");

                             const QString retry = dir.filePath(QStringLiteral("retried.ocdc.json"));
                             if (!window.setProject(draft, retry) || window.project()->name != draft.name ||
                                 window.lastResult() || !source->currentFile().isEmpty())
                                 return fail("the saved draft did not replace the active project on retry");
                             if (!source->showLocation(sourcePath, 1) || !window.openProject(project, netlists) ||
                                 window.lastResult() || !source->currentFile().isEmpty() ||
                                 !source->toPlainText().isEmpty() || source->highlightedLine() != 0 ||
                                 window.windowTitle() == sourceTitle)
                                 return fail("changing projects retained a source or result from the old project");
                             std::printf("GUI edit test passed: %zu source(s), %zu constraint file(s), "
                                         "%zu CDC path(s) after save and reopen\n",
                                         result->project.sources.size(), result->project.constraints.size(),
                                         result->cdc->paths.size());
                             return 0;
                         };
                         exitCode = check();
                         QApplication::exit(exitCode);
                     });
    QTimer::singleShot(0, &window, [&window] { window.runAnalysis(); });
    QTimer::singleShot(600000, &window, [] {
        std::fprintf(stderr, "GUI edit test FAILED: timeout\n");
        QApplication::exit(1);
    });
    return QApplication::exec();
}

/// Waivers view: one row per waiver; the state filter counts match the
/// result (unused = no use, expired).
bool checkWaiverView(MainWindow& window, const opencdc::engine::AnalysisResult& result) {
    auto* view = window.waiverView();
    const auto& ws = result.cdc->waivers;
    if (view->rowCount() != static_cast<int>(ws.size()))
        return false;
    auto* f = view->stateFilter();
    f->setCurrentIndex(0);
    if (!ws.empty()) {
        const auto id = QString::fromStdString(ws.back().id);
        if (!view->selectWaiver(id))
            return false;
        f->setCurrentIndex(f->findData(opencdc::gui::WaiverView::stateOf(ws.back())));
        if (view->currentId() != id || !view->editButton()->isEnabled() || !view->removeButton()->isEnabled())
            return (fail("filtering discarded a still-visible waiver"), false);
    }
    for (const char* state : {"active", "unused", "expiring", "expired"}) {
        f->setCurrentIndex(f->findData(QString::fromLatin1(state)));
        const auto expected = std::ranges::count_if(ws, [&](const auto& w) {
            return opencdc::gui::WaiverView::stateOf(w) == QString::fromLatin1(state);
        });
        if (view->visibleRows() != static_cast<int>(expected))
            return false;
        if (expected == 0) {
            if (!view->currentId().isEmpty() || view->table()->currentIndex().isValid() ||
                view->editButton()->isEnabled() || view->removeButton()->isEnabled())
                return (fail("an empty waiver filter retained a hidden selection or active controls"), false);
        }
        else if (view->currentId().isEmpty() || !view->editButton()->isEnabled() || !view->removeButton()->isEnabled())
            return (fail("a waiver filter did not select a visible waiver"), false);
    }
    f->setCurrentIndex(0);
    if (!ws.empty()) {
        if (view->currentId().isEmpty() || !view->editButton()->isEnabled() || !view->removeButton()->isEnabled())
            return (fail("clearing a waiver filter did not restore visible waiver controls"), false);
        std::puts("Verified waiver filters synchronize selection and edit controls");
    }
    return view->visibleRows() == view->rowCount();
}

/// Waivers from the GUI: on a copy of the project (saved into a temporary
/// directory), the first open rule hit is waived through the waiver dialog
/// into a new waiver file (added to the project, which is saved); the
/// analysis runs again and shows it waived; the waiver is edited and then
/// removed in the Waivers view, the hit is open again. Then the first open
/// output crossing is waived. Negative: no reason, a malformed date, a
/// duplicate id when adding and when editing. Cancel the automatic analysis
/// after each successful change, then retry and check the saved result.
int runWaiveTest(MainWindow& window, const QString& project) {
    if (!window.openProject(project))
        return fail("project could not be loaded");
    static QTemporaryDir dir;
    if (!dir.isValid() || !window.saveProjectAs(dir.filePath(QStringLiteral("copy.ocdc.json"))))
        return fail("project copy could not be saved");
    static QString file;
    file = dir.filePath(QStringLiteral("new-waivers.json"));
    enum Stage { Start, HitWaived, Edited, Removed, ExceptionWaived, OutputWaived };
    struct State {
        Stage stage = Start;
        bool retrying = false;
        std::string hitRule, hitFingerprint, hitId, outFingerprint, outId;
        std::string excRule, excException, excId; // waived by timing exception
        std::size_t waivedBefore = 0;
    };
    static State st;
    static MainWindow* win = &window;
    struct Helpers {
        static std::size_t waivedHits(const opencdc::engine::AnalysisResult& r) {
            std::size_t n = 0;
            for (const auto& p : r.cdc->paths)
                n += static_cast<std::size_t>(
                    std::ranges::count_if(p.hits, [](const auto& h) { return !h.waiver.empty(); }));
            return n;
        }
        static const opencdc::cdc::RuleHit* hit(const opencdc::engine::AnalysisResult& r) {
            for (const auto& p : r.cdc->paths)
                if (p.fingerprint == st.hitFingerprint)
                    for (const auto& h : p.hits)
                        if (h.ruleId == st.hitRule)
                            return &h;
            return nullptr;
        }
        // fill and check an add dialog, then add its waiver; "" on success
        static const char* waiveThrough(std::unique_ptr<opencdc::gui::WaiverDialog> dlg, std::string& id) {
            if (!dlg)
                return "no waiver dialog";
            if (dlg->validationError().isEmpty())
                return "a waiver without a reason is accepted";
            dlg->setReason(QStringLiteral("self-test: acceptable"));
            dlg->setExpires(QStringLiteral("2099-1-1"));
            if (dlg->validationError().isEmpty())
                return "a malformed expiry date is accepted";
            dlg->setExpires(QStringLiteral("2099-12-31"));
            if (!dlg->validationError().isEmpty())
                return "a complete waiver is refused";
            auto w = dlg->waiver();
            id = w.id;
            if (!win->addWaiver(w, file).isEmpty())
                return "the waiver could not be added";
            return "";
        }
        // waive an open rule hit by the timing exception covering its crossing;
        // false: no crossing has one
        static bool waiveByException(const opencdc::cdc::CdcResult& c, const char*& err) {
            for (const auto& p : c.paths) {
                if (p.timingException.empty()) {
                    // negative: no exception, no such dialog
                    if (!p.hits.empty() && win->waiverDialogForException(p.id, 0)) {
                        err = "a timing-exception waiver is offered for a crossing without exception";
                        return true;
                    }
                    continue;
                }
                for (std::size_t h = 0; h < p.hits.size(); ++h)
                    if (p.hits[h].waiver.empty()) {
                        auto dlg = win->waiverDialogForException(p.id, h);
                        if (!dlg) {
                            err = "no timing-exception waiver dialog";
                            return true;
                        }
                        const auto proposal = dlg->waiver();
                        if (!proposal.fingerprint.empty() || proposal.rule != p.hits[h].ruleId ||
                            proposal.timingException.find("(*") == std::string::npos) {
                            err = "the timing-exception waiver proposal is not rule + exception";
                            return true;
                        }
                        st.excRule = p.hits[h].ruleId;
                        st.excException = p.timingException;
                        st.stage = ExceptionWaived;
                        err = waiveThrough(std::move(dlg), st.excId);
                        return true;
                    }
            }
            return false;
        }
        // waive the first open output crossing; false: none
        static bool waiveOutput(const opencdc::cdc::CdcResult& c, const char*& err) {
            for (std::size_t i = 0; i < c.outputs.size(); ++i)
                if (c.outputs[i].waiver.empty()) {
                    st.outFingerprint = c.outputs[i].fingerprint;
                    st.stage = OutputWaived;
                    err = waiveThrough(win->waiverDialogForOutput(i), st.outId);
                    return true;
                }
            return false;
        }
    };
    auto finish = [](int code) { QApplication::exit(code); };
    auto done = [finish] {
        if (st.hitRule.empty() && st.outFingerprint.empty())
            return finish(fail("nothing to waive in this project"));
        std::printf("Verified cancelled waiver analysis clears stale results and retries with saved waivers\n");
        std::printf("GUI waive test passed: rule hit %s %s, timing exception %s, output %s %s\n",
                    st.hitRule.empty() ? "-" : st.hitRule.c_str(),
                    st.hitId.empty() ? "" : (st.hitId + " (waived, edited, removed)").c_str(),
                    st.excId.empty() ? "-" : (st.excRule + " " + st.excId).c_str(),
                    st.outFingerprint.empty() ? "-" : st.outFingerprint.c_str(), st.outId.c_str());
        finish(0);
    };
    auto* cancel = window.findChild<QAction*>(QStringLiteral("cancelAnalysis"));
    auto* strictStatus = window.findChild<QToolButton*>(QStringLiteral("strictCdcStatus"));
    if (!cancel || !strictStatus)
        return fail("missing analysis controls for the waiver test");
    QObject::connect(window.controller(), &opencdc::gui::AnalysisController::started, &window, [cancel] {
        if (st.stage != Start && !st.retrying)
            cancel->trigger();
    });
    QObject::connect(
        window.controller(), &opencdc::gui::AnalysisController::finished, &window,
        [&window, strictStatus, finish, done](const opencdc::gui::AnalysisController::ResultPtr& result) {
            if (result && result->wasCancelled()) {
                if (st.stage == Start || st.retrying)
                    return finish(fail("unexpected cancellation in the waiver test"));
                const auto html = dir.filePath(QStringLiteral("cancelled.html"));
                const auto sdc = dir.filePath(QStringLiteral("cancelled.sdc"));
                const auto svg = dir.filePath(QStringLiteral("cancelled.svg"));
                if (window.exportHtmlReport(html).isEmpty() || QFileInfo::exists(html))
                    return finish(fail("cancelled waiver analysis exported a previous HTML report"));
                if (window.exportCsv(dir.path()).isEmpty() || window.exportSuggestedSdc(sdc).isEmpty() ||
                    window.schematicView()->exportSvg(svg).isEmpty() ||
                    QFileInfo::exists(dir.filePath(QStringLiteral("paths.csv"))) || QFileInfo::exists(sdc) ||
                    QFileInfo::exists(svg))
                    return finish(fail("cancelled waiver analysis exported previous data"));
                if (window.lastResult() || !strictStatus->isHidden() || window.hierarchyTree()->model()->rowCount() ||
                    window.pathView()->rowCount() || window.violationView()->rowCount() || window.outputView()->rowCount() ||
                    window.waiverView()->rowCount())
                    return finish(fail("cancelled waiver analysis left previous results visible"));
                st.retrying = true;
                QTimer::singleShot(0, &window, [&window] { window.runAnalysis(); });
                return;
            }
            if (st.stage != Start && !st.retrying)
                return finish(fail("the automatic waiver analysis could not be cancelled"));
            st.retrying = false;
            if (!result || !result->cdc)
                return finish(fail("no CDC result"));
            const auto& c = *result->cdc;
            if (!checkWaiverView(window, *result))
                return finish(fail("the Waivers view or its state filter does not match the result"));
            const char* err = "";
            switch (st.stage) {
                case Start: {
                    st.waivedBefore = Helpers::waivedHits(*result);
                    for (const auto& p : c.paths)
                        for (std::size_t h = 0; h < p.hits.size(); ++h)
                            if (p.hits[h].waiver.empty()) {
                                st.hitRule = p.hits[h].ruleId;
                                st.hitFingerprint = p.fingerprint;
                                st.stage = HitWaived;
                                if (*(err = Helpers::waiveThrough(window.waiverDialogForHit(p.id, h), st.hitId)))
                                    return finish(fail(err));
                                return; // analyzed again
                            }
                    if (!Helpers::waiveOutput(c, err))
                        return done();
                    if (*err)
                        return finish(fail(err));
                    return;
                }
                case HitWaived: {
                    const auto* h = Helpers::hit(*result);
                    if (!h || h->waiver != st.hitId || Helpers::waivedHits(*result) <= st.waivedBefore)
                        return finish(fail("the waived rule hit is not waived after the analysis"));
                    if (!window.project() || std::ranges::none_of(window.project()->waivers, [](const auto& f) {
                            return QFileInfo(QString::fromStdString(opencdc::toUtf8(f))) == QFileInfo(file);
                        }))
                        return finish(fail("the new waiver file is not in the project"));
                    auto reloaded = opencdc::engine::loadProjectFile(window.project()->projectFile);
                    if (!reloaded || reloaded.value().waivers != window.project()->waivers)
                        return finish(fail("the project file does not list the new waiver file"));
#if defined(__APPLE__)
                    if (!window.saveProjectAs(QString::fromStdString(opencdc::toUtf8(window.project()->projectFile))))
                        return finish(fail("saving the project treated its own waiver attachment as an external edit"));
#endif
                    // the Waivers view shows it, used once
                    const QString id = QString::fromStdString(st.hitId);
                    if (!window.waiverView()->selectWaiver(id) || window.waiverView()->currentId() != id)
                        return finish(fail("the new waiver is not in the Waivers view"));
                    // edit: a new reason; negative: an id another waiver has
                    auto dlg = window.waiverDialogForEdit(id);
                    if (!dlg)
                        return finish(fail("no edit dialog"));
                    for (const auto& w : c.waivers)
                        if (w.id != st.hitId) {
                            dlg->setId(QString::fromStdString(w.id));
                            if (dlg->validationError().isEmpty())
                                return finish(fail("editing a waiver to another waiver's id is accepted"));
                            break;
                        }
                    dlg->setId(id);
                    dlg->setReason(QStringLiteral("self-test: edited reason"));
                    if (!dlg->validationError().isEmpty())
                        return finish(fail("an edited waiver is refused"));
                    const auto original = std::ranges::find(c.waivers, st.hitId, &opencdc::cdc::WaiverRecord::id);
                    if (original == c.waivers.end())
                        return finish(fail("the waiver opened for editing has no original entry"));
                    const auto waiverFile = opencdc::fromUtf8(file.toStdString());
                    auto changed = *original;
                    changed.reason = "edited by another process";
                    if (!opencdc::engine::updateWaiver(waiverFile, st.hitId, changed, {}).empty())
                        return finish(fail("could not simulate an external waiver edit"));
                    const auto contents = [&] {
                        QFile record(file);
                        return record.open(QIODevice::ReadOnly) ? record.readAll() : QByteArray{};
                    };
                    const auto externalBytes = contents();
                    if (externalBytes.isEmpty() || !window.updateWaiver(id, dlg->waiver()).contains("changed") ||
                        !window.removeWaiver(*original).contains("changed") || contents() != externalBytes ||
                        window.controller()->isRunning() || window.lastResult() != result)
                        return finish(fail("an external change did not protect the waiver from the open editor"));
                    if (!opencdc::engine::updateWaiver(waiverFile, st.hitId, *original, {}).empty())
                        return finish(fail("could not restore the original waiver"));
                    opencdc::cdc::WaiverRecord unrelated;
                    unrelated.id = "W-OtherEditor";
                    unrelated.rule = "CDC-TEST-UNMATCHED";
                    unrelated.reason = "added by another process";
                    if (!opencdc::engine::appendWaiver(waiverFile, unrelated, {}).empty())
                        return finish(fail("could not add an unrelated waiver"));
                    st.stage = Edited;
                    if (!window.updateWaiver(id, dlg->waiver()).isEmpty())
                        return finish(fail("the waiver could not be updated"));
                    return;
                }
                case Edited: {
                    const auto it = std::ranges::find(c.waivers, st.hitId, &opencdc::cdc::WaiverRecord::id);
                    const auto* h = Helpers::hit(*result);
                    if (it == c.waivers.end() || it->reason != "self-test: edited reason" || !h ||
                        h->waiver != st.hitId)
                        return finish(fail("the edited waiver is not in the result"));
                    const auto unrelated =
                        std::ranges::find(c.waivers, "W-OtherEditor", &opencdc::cdc::WaiverRecord::id);
                    if (unrelated == c.waivers.end() || unrelated->reason != "added by another process")
                        return finish(fail("the waiver edit overwrote an unrelated entry"));
                    std::printf("Verified stale waiver edits and removals preserve external changes\n");
                    st.stage = Removed;
                    if (!window.removeWaiver(*it).isEmpty())
                        return finish(fail("the waiver could not be removed"));
                    return;
                }
                case Removed: {
                    const auto* h = Helpers::hit(*result);
                    if (!h || !h->waiver.empty() ||
                        std::ranges::any_of(c.waivers, [](const auto& w) { return w.id == st.hitId; }))
                        return finish(fail("the removed waiver still applies"));
                    if (Helpers::waiveByException(c, err)) {
                        if (*err)
                            return finish(fail(err));
                        return;
                    }
                    if (!Helpers::waiveOutput(c, err))
                        return done();
                    if (*err)
                        return finish(fail(err));
                    return;
                }
                case ExceptionWaived: {
                    // every hit of the rule on a crossing with this exception is waived
                    // by it, no hit on a crossing without one
                    for (const auto& p : c.paths)
                        for (const auto& h : p.hits) {
                            const bool covered = h.ruleId == st.excRule && p.timingException == st.excException;
                            if (covered && h.waiver != st.excId)
                                return finish(fail("a crossing the timing exception covers is not waived"));
                            if (p.timingException.empty() && h.waiver == st.excId)
                                return finish(fail("a crossing without timing exception is waived by it"));
                        }
                    if (!Helpers::waiveOutput(c, err))
                        return done();
                    if (*err)
                        return finish(fail(err));
                    return;
                }
                case OutputWaived: {
                    const auto it =
                        std::ranges::find(c.outputs, st.outFingerprint, &opencdc::cdc::OutputCrossing::fingerprint);
                    if (it == c.outputs.end() || it->waiver != st.outId)
                        return finish(fail("the waived output crossing is not waived after the analysis"));
                    return done();
                }
            }
        });
    QTimer::singleShot(0, &window, [&window] { window.runAnalysis(); });
    QTimer::singleShot(600000, &window, [] {
        std::fprintf(stderr, "GUI smoke test FAILED: timeout\n");
        QApplication::exit(1);
    });
    return QApplication::exec();
}

} // namespace

int main(int argc, char* argv[]) {
#if defined(__APPLE__)
    DesktopApplication app(argc, argv);
#else
    QApplication app(argc, argv);
#endif
    QApplication::setApplicationName("OpenCDC Analyzer");
    QApplication::setOrganizationName("OpenCDC");
    QApplication::setApplicationVersion(QString::fromLatin1(opencdc::kVersionString));

    QCommandLineParser parser;
    parser.setApplicationDescription("OpenCDC Analyzer GUI");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption smokeOption("smoke-test", "Run a headless GUI self-test on <project> and exit.", "project");
    parser.addOption(smokeOption);
    QCommandLineOption cancelOption("cancel-test", "Run a headless cancellation and retry self-test.", "project");
    parser.addOption(cancelOption);
#if defined(__APPLE__)
    QCommandLineOption manifestRefreshOption("manifest-refresh-test", "Run a headless manifest refresh self-test.",
                                             "project");
    parser.addOption(manifestRefreshOption);
    QCommandLineOption fileListRefreshOption("file-list-refresh-test", "Run the desktop nested file list refresh self-test.");
    parser.addOption(fileListRefreshOption);
    QCommandLineOption vendorRefreshOption("vendor-refresh-test", "Run the desktop vendor project refresh self-test.");
    parser.addOption(vendorRefreshOption);
    QCommandLineOption projectFolderOption("project-folder-open-test", "Test opening a project through its folder.", "project");
    parser.addOption(projectFolderOption);
    QCommandLineOption staleFolderRecoveryOption("project-folder-recovery-pending-test", "Test folder recovery while the original OS read stays blocked.", "project");
    parser.addOption(staleFolderRecoveryOption);
    QCommandLineOption folderRecoveryOption("project-folder-recovery-test", "Test recovery of a pending project read.", "project");
    parser.addOption(folderRecoveryOption);
    QCommandLineOption resetReaderSchematicOption("reset-reader-schematic-test", "Test internal reset reader diagrams.", "directory");
    parser.addOption(resetReaderSchematicOption);
    QCommandLineOption equivalentControlSchematicOption("equivalent-control-schematic-test", "Test equivalent synchronous control diagrams.", "directory");
    parser.addOption(equivalentControlSchematicOption);
    QCommandLineOption qualifierClockViewOption("qualifier-clock-view-test", "Test qualifier capture-clock review and violations.", "directory");
    parser.addOption(qualifierClockViewOption);
    QCommandLineOption deepDataSchematicOption("deep-data-schematic-test", "Test extended data recognition and its scope.", "directory");
    parser.addOption(deepDataSchematicOption);
    QCommandLineOption deepResetSchematicOption("deep-reset-schematic-test", "Test extended reset recognition and its scope.", "directory");
    parser.addOption(deepResetSchematicOption);
    QCommandLineOption multistageOutputOption("multistage-output-test", "Test multi-stage output sampling details.", "directory");
    parser.addOption(multistageOutputOption);
    QCommandLineOption outputObservationOption("output-observation-test", "Test observed output endpoints.", "directory");
    parser.addOption(outputObservationOption);
    QCommandLineOption singleStageReviewOption("single-stage-review-test", "Test single-stage review presentation.", "project");
    parser.addOption(singleStageReviewOption);
    QCommandLineOption protocolReviewOption("protocol-review-test", "Test unverified protocol presentation.", "project");
    parser.addOption(protocolReviewOption);
    QCommandLineOption blockedReadOption("blocked-project-read-test", "Test a pending project file read.", "project");
    parser.addOption(blockedReadOption);
    QCommandLineOption readRetryOption("project-read-retry-test", "Test repeated blocked reads without duplicate OS opens.", "project");
    parser.addOption(readRetryOption);
    QCommandLineOption retiredReadCapacityOption("project-read-retired-capacity-test", "Test that retired input calls still consume bounded capacity.", "project");
    parser.addOption(retiredReadCapacityOption);
    QCommandLineOption readCapacityOption("project-read-capacity-test", "Test bounded pending reads and recovery.", "project");
    parser.addOption(readCapacityOption);
    QCommandLineOption backgroundReloadOption("background-reload-test", "Test cancelling and closing during project reload.",
                                               "project");
    parser.addOption(backgroundReloadOption);
    QCommandLineOption backgroundExportOption("background-export-test", "Run the desktop background export self-test.",
                                              "project");
    parser.addOption(backgroundExportOption);
    QCommandLineOption closeAnalysisOption("close-analysis-test", "Run the desktop analysis close self-test.", "project");
    parser.addOption(closeAnalysisOption);
    QCommandLineOption windowLayoutOption("window-layout-test", "Run a desktop layout persistence self-test.", "ini");
    parser.addOption(windowLayoutOption);
    QCommandLineOption sourceSearchOption("source-search-test", "Run the desktop source search self-test.");
    parser.addOption(sourceSearchOption);
    QCommandLineOption sourceHistoryOption("source-history-test", "Run the desktop source navigation history self-test.",
                                           "project");
    parser.addOption(sourceHistoryOption);
    QCommandLineOption projectDropOption("project-drop-test", "Test desktop project drops with a positional vendor project.",
                                         "opencdc-project");
    parser.addOption(projectDropOption);
    QCommandLineOption projectFileOpenOption("project-file-open-test", "Test macOS project file-open events.", "project");
    parser.addOption(projectFileOpenOption);
    QCommandLineOption projectSaveDialogOption("project-save-dialog-test", "Test macOS project save dialogs.", "project");
    parser.addOption(projectSaveDialogOption);
    QCommandLineOption nativeFileOpenOption("project-file-open-native-test", "Observe native macOS project opens.", "receipt");
    parser.addOption(nativeFileOpenOption);
    QCommandLineOption pathHierarchyOption("path-hierarchy-test", "Run the CDC path hierarchy navigation self-test.",
                                           "project");
    parser.addOption(pathHierarchyOption);
    QCommandLineOption hierarchyLookupOption("hierarchy-lookup-test", "Run the hierarchy lookup self-test.", "project");
    parser.addOption(hierarchyLookupOption);
    QCommandLineOption pathEvidenceOption("path-evidence-test", "Run the CDC path timing evidence self-test.", "project");
    parser.addOption(pathEvidenceOption);
    QCommandLineOption outputCoverageOption("output-coverage-test", "Run the timed output coverage self-test.",
                                             "fixtures");
    parser.addOption(outputCoverageOption);
    QCommandLineOption skippedSearchBenchOption("skipped-search-benchmark", "Measure skipped table search with synthetic rows.", "rows");
    parser.addOption(skippedSearchBenchOption);
    QCommandLineOption reviewContextOption("review-context-test", "Verify review docks and selection across reanalysis.", "project");
    parser.addOption(reviewContextOption);
    QCommandLineOption resultScaleOption("result-scale-test", "Measure visible result loading and CDC cancellation.", "project");
    parser.addOption(resultScaleOption);
    QCommandLineOption exceptionCoverageOption("exception-coverage-test", "Run the timing exception coverage self-test.",
                                                "fixtures");
    parser.addOption(exceptionCoverageOption);
    QCommandLineOption readOnlyReviewOption("read-only-review-test", "Run the busy analysis review self-test.",
                                            "fixtures");
    parser.addOption(readOnlyReviewOption);
    QCommandLineOption clockPairReviewOption("clock-pair-review-test", "Run the clock-pair report navigation self-test.",
                                             "project");
    parser.addOption(clockPairReviewOption);
    QCommandLineOption clockPairPagesOption("clock-pair-pages-test", "Run the clock-pair report pagination self-test.",
                                            "clocks");
    parser.addOption(clockPairPagesOption);
    QCommandLineOption loopCutPagesOption("loop-cut-pages-test", "Run the desktop loop-cut report pagination self-test.");
    parser.addOption(loopCutPagesOption);
    QCommandLineOption unsupportedRtlPagesOption("unsupported-rtl-pages-test", "Run the unsupported RTL pagination self-test.",
                                                 "rows");
    parser.addOption(unsupportedRtlPagesOption);
    QCommandLineOption synchronizerPagesOption("synchronizer-pages-test", "Run the synchronizer report self-test.",
                                               "project");
    parser.addOption(synchronizerPagesOption);
    QCommandLineOption structurePathPreviewOption("structure-path-preview-test",
                                                  "Run the structure path detail self-test.", "project");
    parser.addOption(structurePathPreviewOption);
    QCommandLineOption schematicPathBudgetOption("schematic-budget-test", "Run the schematic path limit self-test.",
                                                 "project");
    parser.addOption(schematicPathBudgetOption);
    QCommandLineOption schematicIndexOption("schematic-index-test", "Run the schematic index self-test.", "project");
    parser.addOption(schematicIndexOption);
    QCommandLineOption pathFilterReturnOption("path-filter-return-test", "Run the direct path review filter self-test.",
                                             "project");
    parser.addOption(pathFilterReturnOption);
    QCommandLineOption reviewFilterOption("review-filter-test", "Run the CDC review filter self-test.", "project");
    parser.addOption(reviewFilterOption);
    QCommandLineOption ruleReportReviewOption("rule-report-review-test", "Run the report rule review self-test.",
                                              "project");
    parser.addOption(ruleReportReviewOption);
    QCommandLineOption outputBlockerReviewOption("output-blocker-review-test", "Run the report output scope self-test.",
                                                 "project");
    parser.addOption(outputBlockerReviewOption);
    QCommandLineOption pathReviewRerunOption("path-review-rerun-test", "Run the path review rerun self-test.");
    parser.addOption(pathReviewRerunOption);
    QCommandLineOption clockMatrixOption("clock-matrix-test", "Run the clock relationship matrix self-test.", "clocks");
    parser.addOption(clockMatrixOption);
    QCommandLineOption clockRelationSourceOption("clock-relation-source-test",
                                                 "Run the clock relation source navigation self-test.", "project");
    parser.addOption(clockRelationSourceOption);
    QCommandLineOption clockTopologyOption("clock-topology-test", "Run the clock tree and SVG export self-test.");
    parser.addOption(clockTopologyOption);
    QCommandLineOption maxDelayLimitsOption("max-delay-limits-test", "Run the desktop maximum delay table self-test.",
                                            "limits");
    parser.addOption(maxDelayLimitsOption);
    QCommandLineOption clockRegisterReviewOption("clock-register-review-test", "Run the clock register review self-test.",
                                                 "clocks");
    parser.addOption(clockRegisterReviewOption);
    QCommandLineOption messageModelOption("message-model-test", "Run the desktop diagnostics model self-test.");
    parser.addOption(messageModelOption);
    QCommandLineOption messageSearchOption("message-search-test", "Run the desktop Messages search self-test.",
                                           "project");
    parser.addOption(messageSearchOption);
    QCommandLineOption messageSearchScaleOption("message-search-scale-test",
                                                "Measure Messages search in a large clock fixture.", "project");
    parser.addOption(messageSearchScaleOption);
    QCommandLineOption outputTableOption("output-table-test", "Run the desktop Output Ports model self-test.", "crossings");
    parser.addOption(outputTableOption);
    QCommandLineOption waiverTableOption("waiver-table-test", "Run the desktop Waivers model self-test.", "records");
    parser.addOption(waiverTableOption);
    QCommandLineOption waiverReviewRerunOption("waiver-review-rerun-test", "Run the saved waiver review rerun self-test.",
                                               "project");
    parser.addOption(waiverReviewRerunOption);
    QCommandLineOption schematicPngBoundsOption("schematic-png-bounds-test", "Run the schematic PNG raster self-test.",
                                                "project");
    parser.addOption(schematicPngBoundsOption);
    QCommandLineOption backgroundSchematicOption("background-schematic-export-test",
                                                "Run the desktop background schematic export self-test.", "project");
    parser.addOption(backgroundSchematicOption);
    QCommandLineOption backgroundClockSvgOption("background-clock-svg-export-test",
                                               "Run the desktop background clock SVG export self-test.", "project");
    parser.addOption(backgroundClockSvgOption);
    QCommandLineOption recentProjectsOption("recent-projects-test", "Run the desktop project history self-test.",
                                             "plist");
    parser.addOption(recentProjectsOption);
#endif
    QCommandLineOption acceptanceOption("acceptance-test", "Run a headless Strict CDC report self-test.", "project");
    parser.addOption(acceptanceOption);
    QCommandLineOption screenshotOption("screenshot", "Save the displayed self-test window to <png>.", "png");
    parser.addOption(screenshotOption);
    QCommandLineOption editOption("edit-test", "Run a headless project editing self-test on <project> and exit.",
                                  "project");
    parser.addOption(editOption);
    QCommandLineOption waiveOption("waive-test", "Run a headless waiver self-test on a copy of <project> and exit.",
                                   "project");
    parser.addOption(waiveOption);
    QCommandLineOption netlistOption("gowin-netlist", "Select a sibling Gowin .vo netlist (project-relative, repeatable).",
                                     "file");
    parser.addOption(netlistOption);
    parser.addPositionalArgument("project", "OpenCDC or vendor project file to open.", "[project]");
    parser.process(app);

    const QStringList netlists = parser.values(netlistOption);
    if (!netlists.isEmpty() && !parser.isSet(smokeOption) && !parser.isSet(editOption) &&
        parser.positionalArguments().isEmpty()) {
        std::fputs("--gowin-netlist requires a Gowin project (.gprj)\n", stderr);
        return 2;
    }
    MainWindow window;

    if (parser.isSet(editOption))
        return runEditTest(window, parser.value(editOption), netlists, parser.value(screenshotOption));
    if (parser.isSet(waiveOption))
        return runWaiveTest(window, parser.value(waiveOption));
    if (parser.isSet(cancelOption))
        return runCancellationTest(window, parser.value(cancelOption));
#if defined(__APPLE__)
    if (parser.isSet(manifestRefreshOption))
        return runManifestRefreshTest(window, parser.value(manifestRefreshOption));
    if (parser.isSet(fileListRefreshOption))
        return runFileListRefreshTest(window);
    if (parser.isSet(vendorRefreshOption))
        return runVendorRefreshTest(window);
    if (parser.isSet(qualifierClockViewOption))
        return runQualifierClockViewTest(window, parser.value(qualifierClockViewOption), parser.value(screenshotOption));
    if (parser.isSet(deepDataSchematicOption))
        return runDeepDataSchematicTest(window, parser.value(deepDataSchematicOption), parser.value(screenshotOption));
    if (parser.isSet(deepResetSchematicOption))
        return runDeepResetSchematicTest(window, parser.value(deepResetSchematicOption), parser.value(screenshotOption));
    if (parser.isSet(equivalentControlSchematicOption))
        return runEquivalentControlSchematicTest(window, parser.value(equivalentControlSchematicOption), parser.value(screenshotOption));
    if (parser.isSet(resetReaderSchematicOption))
        return runResetReaderSchematicTest(window, parser.value(resetReaderSchematicOption), parser.value(screenshotOption));
    if (parser.isSet(multistageOutputOption))
        return runMultistageOutputTest(window, parser.value(multistageOutputOption), parser.value(screenshotOption));
    if (parser.isSet(outputObservationOption))
        return runOutputObservationTest(window, parser.value(outputObservationOption), parser.value(screenshotOption));
    if (parser.isSet(singleStageReviewOption))
        return runProtocolReviewTest(window, parser.value(singleStageReviewOption), parser.value(screenshotOption), true);
    if (parser.isSet(protocolReviewOption))
        return runProtocolReviewTest(window, parser.value(protocolReviewOption), parser.value(screenshotOption));
    if (parser.isSet(staleFolderRecoveryOption))
        return runProjectFolderRecoveryTest(window, parser.value(staleFolderRecoveryOption), parser.value(screenshotOption), false, true);
    if (parser.isSet(folderRecoveryOption))
        return runProjectFolderRecoveryTest(window, parser.value(folderRecoveryOption), parser.value(screenshotOption));
    if (parser.isSet(projectFolderOption))
        return runProjectFolderOpenTest(window, parser.value(projectFolderOption));
    if (parser.isSet(readRetryOption))
        return runProjectReadRetryTest(window, parser.value(readRetryOption));
    if (parser.isSet(retiredReadCapacityOption))
        return runProjectReadCapacityTest(window, parser.value(retiredReadCapacityOption), true);
    if (parser.isSet(readCapacityOption))
        return runProjectReadCapacityTest(window, parser.value(readCapacityOption));
    if (parser.isSet(blockedReadOption))
        return runBlockedProjectReadTest(window, parser.value(blockedReadOption));
    if (parser.isSet(backgroundReloadOption))
        return runBackgroundReloadTest(window, parser.value(backgroundReloadOption));
    if (parser.isSet(backgroundExportOption))
        return runBackgroundReportExportTest(window, parser.value(backgroundExportOption));
    if (parser.isSet(closeAnalysisOption))
        return runCloseAnalysisTest(window, parser.value(closeAnalysisOption));
    if (parser.isSet(windowLayoutOption))
        return runWindowLayoutTest(window, parser.value(windowLayoutOption));
    if (parser.isSet(sourceSearchOption))
        return runSourceSearchTest(window);
    if (parser.isSet(sourceHistoryOption))
        return runSourceHistoryTest(window, parser.value(sourceHistoryOption));
    if (parser.isSet(projectDropOption))
        return runProjectDropTest(window, QDir::cleanPath(parser.value(projectDropOption)),
                                  QDir::cleanPath(parser.positionalArguments().value(0)));
    if (parser.isSet(projectFileOpenOption))
        return runProjectFileOpenTest(app, window, parser.value(projectFileOpenOption));
    if (parser.isSet(projectSaveDialogOption))
        return runProjectSaveDialogTest(app, window, parser.value(projectSaveDialogOption),
                                        parser.positionalArguments().value(0));
    if (parser.isSet(nativeFileOpenOption))
        return runNativeProjectFileOpenTest(app, window, parser.value(nativeFileOpenOption));
    if (parser.isSet(pathHierarchyOption))
        return runPathHierarchyTest(window, parser.value(pathHierarchyOption));
    if (parser.isSet(hierarchyLookupOption))
        return runHierarchyLookupTest(window, parser.value(hierarchyLookupOption));
    if (parser.isSet(pathEvidenceOption))
        return runPathEvidenceTest(window, parser.value(pathEvidenceOption));
    if (parser.isSet(reviewContextOption))
        return runReviewContextTest(window, parser.value(reviewContextOption));
    if (parser.isSet(resultScaleOption))
        return runResultScaleTest(window, parser.value(resultScaleOption), parser.value(screenshotOption));
    if (parser.isSet(skippedSearchBenchOption))
        return runSkippedSearchBenchmark(parser.value(skippedSearchBenchOption));
    if (parser.isSet(outputCoverageOption))
        return runOutputCoverageTest(window, parser.value(outputCoverageOption), parser.value(screenshotOption));
    if (parser.isSet(exceptionCoverageOption))
        return runExceptionCoverageTest(window, parser.value(exceptionCoverageOption));
    if (parser.isSet(readOnlyReviewOption))
        return runReadOnlyReviewTest(window, parser.value(readOnlyReviewOption));
    if (parser.isSet(clockPairReviewOption))
        return runClockPairReviewTest(window, parser.value(clockPairReviewOption), parser.value(screenshotOption));
    if (parser.isSet(clockPairPagesOption))
        return runClockPairPagesTest(window, parser.value(clockPairPagesOption));
    if (parser.isSet(loopCutPagesOption))
        return runClockPairPagesTest(window, QStringLiteral("18"), 503);
    if (parser.isSet(unsupportedRtlPagesOption))
        return runUnsupportedRtlPagesTest(window, parser.value(unsupportedRtlPagesOption));
    if (parser.isSet(synchronizerPagesOption))
        return runSynchronizerPagesTest(window, parser.value(synchronizerPagesOption));
    if (parser.isSet(structurePathPreviewOption))
        return runStructurePathPreviewTest(window, parser.value(structurePathPreviewOption));
    if (parser.isSet(schematicPathBudgetOption))
        return runSchematicPathBudgetTest(window, parser.value(schematicPathBudgetOption));
    if (parser.isSet(schematicIndexOption))
        return runSchematicIndexTest(parser.value(schematicIndexOption));
    if (parser.isSet(pathFilterReturnOption))
        return runPathFilterReturnTest(window, parser.value(pathFilterReturnOption));
    if (parser.isSet(reviewFilterOption))
        return runReviewFilterTest(window, parser.value(reviewFilterOption));
    if (parser.isSet(ruleReportReviewOption))
        return runRuleReportReviewTest(window, parser.value(ruleReportReviewOption));
    if (parser.isSet(outputBlockerReviewOption))
        return runOutputBlockerReviewTest(window, parser.value(outputBlockerReviewOption));
    if (parser.isSet(pathReviewRerunOption))
        return runPathReviewRerunTest(window);
    if (parser.isSet(clockMatrixOption))
        return runClockMatrixTest(parser.value(clockMatrixOption), parser.value(screenshotOption));
    if (parser.isSet(clockRelationSourceOption))
        return runClockRelationSourceTest(window, parser.value(clockRelationSourceOption), parser.value(screenshotOption));
    if (parser.isSet(clockTopologyOption))
        return runClockTopologyTest(parser.value(screenshotOption), parser.positionalArguments().value(0));
    if (parser.isSet(maxDelayLimitsOption))
        return runMaxDelayLimitsTableTest(parser.value(maxDelayLimitsOption));
    if (parser.isSet(clockRegisterReviewOption))
        return runClockRegisterReviewTest(parser.value(clockRegisterReviewOption));
    if (parser.isSet(messageModelOption))
        return runMessageModelTest();
    if (parser.isSet(messageSearchOption))
        return runMessageSearchTest(window, parser.value(messageSearchOption));
    if (parser.isSet(messageSearchScaleOption))
        return runMessageSearchScaleTest(window, parser.value(messageSearchScaleOption));
    if (parser.isSet(outputTableOption))
        return runOutputTableTest(parser.value(outputTableOption));
    if (parser.isSet(waiverTableOption))
        return runWaiverTableTest(parser.value(waiverTableOption));
    if (parser.isSet(waiverReviewRerunOption))
        return runWaiverReviewRerunTest(window, parser.value(waiverReviewRerunOption));
    if (parser.isSet(schematicPngBoundsOption))
        return runSchematicPngBoundsTest(window, parser.value(schematicPngBoundsOption));
    if (parser.isSet(backgroundSchematicOption))
        return runBackgroundSchematicExportTest(window, parser.value(backgroundSchematicOption));
    if (parser.isSet(backgroundClockSvgOption))
        return runBackgroundClockSvgExportTest(window, parser.value(backgroundClockSvgOption));
    if (parser.isSet(recentProjectsOption))
        return runRecentProjectsTest(window, parser.value(recentProjectsOption),
                                     parser.positionalArguments().value(0), netlists);
#endif
    if (parser.isSet(acceptanceOption))
        return runAcceptanceTest(window, parser.value(acceptanceOption));
    if (parser.isSet(smokeOption))
        return runSmokeTest(window, parser.value(smokeOption), parser.value(screenshotOption), netlists);

    window.show();
#if defined(__APPLE__)
    // Apply the saved geometry after Cocoa establishes the dock minimum sizes.
    QSettings preferences;
    window.restorePreferences(preferences);
    app.setDocumentWindow(window);
#endif
    if (!parser.positionalArguments().isEmpty()) {
        const QString project = parser.positionalArguments().first();
        QTimer::singleShot(0, &window, [&window, project, netlists] {
            window.openProjectAndAnalyze(project, netlists);
        });
    }
    return QApplication::exec();
}
