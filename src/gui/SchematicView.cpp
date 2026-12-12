#include "gui/SchematicView.h"
#include "gui/ReportExport.h"

#include "core/PathUtil.h"
#include "engine/ReportPaths.h"

#include <QApplication>
#include <QBuffer>
#include <QFileDialog>
#include <QFontMetricsF>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QResizeEvent>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace opencdc::gui {

using namespace opencdc::schematic;

namespace {

constexpr int kFitFocusPadding = 4;

#if defined(__APPLE__)
QSize pngRasterSize(const QSizeF& source) {
    // Qt's raster engine can clip shapes outside signed 16-bit device coordinates.
    constexpr int maxSide = 32760;
    constexpr qint64 maxPixels = 32'000'000;
    const double width = source.width();
    const double height = source.height();
    if (width <= 0 || height <= 0 || !std::isfinite(width) || !std::isfinite(height))
        return {};

    const auto scale = std::min({2.0, maxSide / width, maxSide / height,
                                 std::sqrt(static_cast<double>(maxPixels) / width / height)});
    if (scale <= 0)
        return {};
    const auto scaled = source * scale;
    const auto rounded = scaled.toSize();
    if (scale == 2.0 && rounded.isValid() &&
        static_cast<qint64>(rounded.width()) * rounded.height() <= maxPixels &&
        rounded.width() <= maxSide && rounded.height() <= maxSide && !rounded.isEmpty())
        return rounded;

    // Round down once scaled to fit the pixel budget.
    return {std::max(1, static_cast<int>(std::floor(scaled.width()))),
            std::max(1, static_cast<int>(std::floor(scaled.height())))};
}
#endif

QString qs(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

QString schematicDestinationError(const QString& file, const engine::AnalysisResult& result,
                                  const engine::ReportProjectPaths& project) {
    if (const auto error = engine::reportPathError(result, project, {fromUtf8(file.toStdString())}))
        return qs(*error);
    return {};
}

QString writePng(const QString& file, const QImage& image) {
    QBuffer encoded;
    if (!encoded.open(QIODevice::WriteOnly) || !image.save(&encoded, "PNG"))
        return SchematicView::tr("Could not encode PNG for %1").arg(file);
    const auto& bytes = encoded.data();
    return writeReportFile(file, {bytes.constData(), static_cast<std::size_t>(bytes.size())});
}

QColor statusColor(cdc::AnalysisStatus s) {
    switch (s) {
        case cdc::AnalysisStatus::Safe: return QColor("#167449");
        case cdc::AnalysisStatus::NeedsReview: return QColor("#8a6400");
        case cdc::AnalysisStatus::PotentialRisk: return QColor("#a64a00");
        case cdc::AnalysisStatus::Violation: return QColor(0xd0, 0x20, 0x20);
    }
    return Qt::black;
}

/// Pastel fills for clock domains, assigned in clock-model order.
const QColor kClockPalette[] = {QColor(0xcf, 0xe2, 0xff), QColor(0xd8, 0xf0, 0xd0), QColor(0xff, 0xe0, 0xc0),
                                QColor(0xec, 0xd8, 0xf5), QColor(0xff, 0xf3, 0xb8), QColor(0xc8, 0xee, 0xee),
                                QColor(0xf8, 0xd0, 0xdc), QColor(0xe2, 0xe2, 0xc8)};

/// "clk_a (negedge)" -> "clk_a"
std::string baseClock(const std::string& name) {
    const auto sp = name.find(' ');
    return sp == std::string::npos ? name : name.substr(0, sp);
}

QPainterPath edgePath(const std::vector<Point>& pts) {
    QPainterPath path(QPointF(pts.front().x, pts.front().y));
    for (std::size_t i = 1; i < pts.size(); ++i) {
        const QPointF a(pts[i - 1].x, pts[i - 1].y);
        const QPointF b(pts[i].x, pts[i].y);
        const double dx = (b.x() - a.x()) * 0.5;
        path.cubicTo(QPointF(a.x() + dx, a.y()), QPointF(b.x() - dx, b.y()), b);
    }
    return path;
}

} // namespace

// ============================================================================
// SchematicCanvas
// ============================================================================

SchematicCanvas::SchematicCanvas(QWidget* parent)
    : QGraphicsView(parent), columnHeadingBar_(new QWidget(this)) {
    setDragMode(QGraphicsView::ScrollHandDrag);
    setRenderHint(QPainter::Antialiasing);
    setRenderHint(QPainter::TextAntialiasing);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setBackgroundBrush(QColor("#f7f9fc"));
    columnHeadingBar_->setObjectName(QStringLiteral("schematicColumnHeadings"));
    columnHeadingBar_->setAutoFillBackground(true);
    auto headingPalette = columnHeadingBar_->palette();
    headingPalette.setColor(QPalette::Window, backgroundBrush().color());
    headingPalette.setColor(QPalette::WindowText, QColor("#4c5e76"));
    columnHeadingBar_->setPalette(headingPalette);
    columnHeadingBar_->hide();
    for (auto* bar : {horizontalScrollBar(), verticalScrollBar()})
        connect(bar, &QScrollBar::actionTriggered, this, [this] {
            if (!fitting_)
                fitMode_ = FitMode::Manual;
        });
}

void SchematicCanvas::zoomBy(double factor) {
    fitMode_ = FitMode::Manual;
    const double current = transform().m11();
    const double next = std::clamp(current * factor, 0.1, 4.0);
    scale(next / current, next / current);
    syncColumnHeadings();
}

void SchematicCanvas::fit() {
    fitMode_ = FitMode::All;
    applyFit();
}

void SchematicCanvas::fitReadable(QPointF entry, double minimumScale) {
    fitEntry_ = entry;
    fitMinimumScale_ = std::clamp(minimumScale, 0.75, 0.90);
    fitMode_ = FitMode::Readable;
    applyFit();
}

void SchematicCanvas::fitWidth(std::optional<double> center, double focusHeight) {
    fitMode_ = FitMode::Width;
    fitWidthCenter_ = center;
    fitWidthFocusHeight_ = focusHeight;
    applyFit();
}

void SchematicCanvas::revealVertically(double top, double height) {
    if (fitMode_ == FitMode::Width) {
        fitWidthCenter_ = top + height / 2;
        fitWidthFocusHeight_ = height;
        if (height * transform().m11() > viewport()->height() - kFitFocusPadding)
            applyFit();
    }
    const auto x = mapToScene(viewport()->rect().center()).x();
    ensureVisible(QRectF(x, top, 1, height), 0, 4);
}

void SchematicCanvas::setColumnHeadings(std::vector<ColumnHeading> headings) {
    if (headings.empty() && columnHeadings_.empty())
        return;
    for (auto* label : columnHeadingLabels_)
        delete label;
    columnHeadingLabels_.clear();
    columnHeadings_ = std::move(headings);
    auto headingFont = font();
    headingFont.setBold(true);
    headingFont.setPixelSize(13);
    for (const auto& heading : columnHeadings_) {
        auto* label = new QLabel(columnHeadingBar_);
        label->setFont(headingFont);
        label->setAccessibleName(heading.title);
        label->setToolTip(heading.title);
        label->show();
        columnHeadingLabels_.push_back(label);
    }

    const bool visible = !columnHeadings_.empty();
    const int height = visible ? QFontMetrics(headingFont).height() + 8 : 0;
    columnHeadingBar_->setFixedHeight(height);
    setViewportMargins(0, height, 0, 0);
    syncColumnHeadings();
    columnHeadingBar_->setVisible(visible);
}

void SchematicCanvas::syncColumnHeadings() {
    if (columnHeadings_.empty())
        return;
    const auto area = viewport()->geometry();
    const auto height = columnHeadingBar_->height();
    columnHeadingBar_->setGeometry(area.left(), area.top() - height, area.width(), height);
    const auto map = viewportTransform();
    for (std::size_t i = 0; i < columnHeadings_.size(); ++i) {
        const auto& heading = columnHeadings_[i];
        auto* label = columnHeadingLabels_[i];
        const int left = qRound(map.map(QPointF(heading.left, 0)).x());
        const int right = qRound(map.map(QPointF(heading.left + heading.width, 0)).x());
        label->setGeometry(left, 0, right - left, height);
        label->setText(label->fontMetrics().elidedText(heading.title, Qt::ElideRight, label->width()));
    }
}

std::optional<SchematicCanvas::ViewState> SchematicCanvas::savedView() const {
    if (fitMode_ != FitMode::All && fitMode_ != FitMode::Manual)
        return std::nullopt;
    return ViewState{fitMode_ == FitMode::All, transform().m11(), mapToScene(viewport()->rect().center())};
}

void SchematicCanvas::restoreView(const ViewState& view, QPointF offset) {
    if (view.fitAll) {
        fit();
        return;
    }
    fitMode_ = FitMode::Manual;
    setTransform(QTransform::fromScale(view.scale, view.scale));
    centerOn(view.center + offset);
    syncColumnHeadings();
}

void SchematicCanvas::applyFit() {
    if (fitting_ || !scene() || scene()->items().isEmpty())
        return;
    const QScopedValueRollback guard(fitting_, true);
    constexpr double readableScale = 0.90;
    constexpr double maxFitScale = 1.25;
    if (fitMode_ == FitMode::Width) {
        const auto area = maximumViewportSize();
        const auto bounds = sceneRect();
        if (bounds.isEmpty() || area.width() < 3 || area.height() < 3)
            return;
        const auto scaleForHeight = static_cast<double>(area.height() - 2) / bounds.height();
        double preferred = std::clamp(scaleForHeight, readableScale, maxFitScale);
        if (fitWidthFocusHeight_ > 0) {
            // Leave two pixels per edge for scroll positioning and outline rounding.
            const auto height = std::max(1, std::min(area.height(), viewport()->height()) - kFitFocusPadding);
            preferred = std::min(preferred, height / fitWidthFocusHeight_);
        }
        double width = static_cast<double>(area.width() - 2);
        if (std::min(preferred, width / bounds.width()) * bounds.height() > area.height() - 2)
            width = std::max(1.0, width - verticalScrollBar()->sizeHint().width());
        // Scroll bars from the previous diagram can still occupy the viewport during a mode switch.
        width = std::min(width, static_cast<double>(std::max(1, viewport()->width() - 2)));
        const auto next = std::min(preferred, width / bounds.width());
        setTransform(QTransform::fromScale(next, next));
        const auto center = fitWidthCenter_.value_or(bounds.top() + viewport()->height() / (2.0 * next));
        centerOn(bounds.center().x(), center);
        syncColumnHeadings();
        return;
    }

    resetTransform();
    fitInView(scene()->itemsBoundingRect().adjusted(-20, -20, 20, 20), Qt::KeepAspectRatio);
    const auto current = transform().m11();
    const auto next = std::clamp(current, fitMode_ == FitMode::Readable ? fitMinimumScale_ : 0.0, maxFitScale);
    if (next != current)
        scale(next / current, next / current);
    if (fitMode_ == FitMode::Readable && current < fitMinimumScale_) {
        centerOn(fitEntry_.x() + viewport()->width() / (2.0 * next), fitEntry_.y());
    }
    syncColumnHeadings();
}

void SchematicCanvas::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    if (fitMode_ != FitMode::Manual)
        applyFit();
    syncColumnHeadings();
}

void SchematicCanvas::scrollContentsBy(int dx, int dy) {
    QGraphicsView::scrollContentsBy(dx, dy);
    syncColumnHeadings();
}

void SchematicCanvas::wheelEvent(QWheelEvent* event) {
    zoomBy(event->angleDelta().y() > 0 ? 1.15 : 1.0 / 1.15);
    event->accept();
}

void SchematicCanvas::mousePressEvent(QMouseEvent* event) {
    nodePress_.reset();
    if (event->button() == Qt::LeftButton) {
        if (const auto id = nodeIdAt(event->pos()))
            nodePress_ = NodePress{*id, event->pos()};
    }
    QGraphicsView::mousePressEvent(event);
}

void SchematicCanvas::mouseMoveEvent(QMouseEvent* event) {
    const auto x = horizontalScrollBar()->value();
    const auto y = verticalScrollBar()->value();
    QGraphicsView::mouseMoveEvent(event);
    if (event->buttons().testFlag(Qt::LeftButton) &&
        (x != horizontalScrollBar()->value() || y != verticalScrollBar()->value())) {
        fitMode_ = FitMode::Manual;
        nodePress_.reset();
    }
    if (nodePress_ && (event->pos() - nodePress_->position).manhattanLength() >= QApplication::startDragDistance())
        nodePress_.reset();
}

void SchematicCanvas::mouseReleaseEvent(QMouseEvent* event) {
    const auto press = std::exchange(nodePress_, std::nullopt);
    const auto clicked = press && event->button() == Qt::LeftButton &&
        (event->pos() - press->position).manhattanLength() < QApplication::startDragDistance() &&
        nodeIdAt(event->pos()) == press->id;
    QGraphicsView::mouseReleaseEvent(event);
    if (clicked)
        emit nodeClicked(press->id);
}

std::optional<std::size_t> SchematicCanvas::nodeIdAt(const QPoint& position) const {
    for (auto* item = itemAt(position); item; item = item->parentItem()) {
        const auto id = item->data(kNodeIdRole);
        if (id.isValid())
            return static_cast<std::size_t>(id.toULongLong());
    }
    return std::nullopt;
}

void SchematicCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (const auto id = nodeIdAt(event->pos())) {
        emit nodeDoubleClicked(*id);
        return;
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

// ============================================================================
// SchematicView
// ============================================================================

SchematicView::SchematicView(QWidget* parent)
    : QWidget(parent), title_(new QLabel(this)), legend_(new QLabel(this)), fitButton_(new QToolButton(this)),
      exportButton_(new QToolButton(this)), svgButton_(new QToolButton(this)), canvas_(new SchematicCanvas(this)), scene_(new QGraphicsScene(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    auto* bar = new QHBoxLayout();
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    title_->setWordWrap(true);
    title_->setObjectName(QStringLiteral("schematicPathSummary"));
    bar->addWidget(title_, 1);
    auto* zoomIn = new QToolButton(this);
    zoomIn->setText(QStringLiteral("+"));
    zoomIn->setToolTip(tr("Zoom in (mouse wheel)"));
    auto* zoomOut = new QToolButton(this);
    zoomOut->setText(QStringLiteral("−"));
    zoomOut->setToolTip(tr("Zoom out (mouse wheel)"));
    fitButton_->setText(tr("Fit"));
    fitButton_->setToolTip(tr("Fit the schematic into the view"));
    exportButton_->setText(tr("PNG…"));
    exportButton_->setObjectName(QStringLiteral("exportSchematicPng"));
    exportButton_->setToolTip(tr("Export the schematic as a PNG image"));
    bar->addWidget(zoomIn);
    bar->addWidget(zoomOut);
    bar->addWidget(fitButton_);
    bar->addWidget(exportButton_);
    svgButton_->setText(tr("SVG\u2026"));
    svgButton_->setObjectName(QStringLiteral("exportSchematicSvg"));
    svgButton_->setToolTip(tr("Export the schematic as an SVG drawing"));
    bar->addWidget(svgButton_);
    layout->addLayout(bar);
    legend_->setTextFormat(Qt::RichText);
    legend_->setWordWrap(true);
    layout->addWidget(legend_);
    canvas_->setScene(scene_);
    layout->addWidget(canvas_, 1);

    connect(zoomIn, &QToolButton::clicked, this, [this] { canvas_->zoomBy(1.25); });
    connect(zoomOut, &QToolButton::clicked, this, [this] { canvas_->zoomBy(1.0 / 1.25); });
    connect(fitButton_, &QToolButton::clicked, canvas_, &SchematicCanvas::fit);
    connect(exportButton_, &QToolButton::clicked, this, [this] {
        const QString file = QFileDialog::getSaveFileName(this, tr("Export schematic"), QStringLiteral("schematic.png"),
                                                          tr("PNG images (*.png)"));
        if (file.isEmpty())
            return;
#if defined(__APPLE__)
        const auto error = startExport(ExportFormat::Png, file);
#else
        const auto error = exportPng(file);
#endif
        if (!error.isEmpty())
            QMessageBox::warning(this, tr("Export schematic"), error);
    });
    connect(svgButton_, &QToolButton::clicked, this, [this] {
        const QString file = QFileDialog::getSaveFileName(this, tr("Export schematic"), QStringLiteral("schematic.svg"),
                                                          tr("SVG drawings (*.svg)"));
        if (file.isEmpty())
            return;
#if defined(__APPLE__)
        const auto error = startExport(ExportFormat::Svg, file);
#else
        const auto error = exportSvg(file);
#endif
        if (!error.isEmpty())
            QMessageBox::warning(this, tr("Export schematic"), error);
    });
    connect(canvas_, &SchematicCanvas::nodeDoubleClicked, this, [this](std::size_t id) {
        if (id >= schematic_.nodes.size())
            return;
        const auto& loc = schematic_.nodes[id].loc;
        if (!loc.file.empty())
            emit locationActivated(qs(loc.file), static_cast<int>(loc.line));
    });
    clear();
}

void SchematicView::clear() {
    factory_.reset();
    result_.reset();
    activeProject_ = {};
    clockColors_.clear();
    clearPath();
}

void SchematicView::clearPath() {
    current_.reset();
    schematic_ = {};
    scene_->clear();
    drawnNodes_ = drawnEdges_ = 0;
    title_->setText(tr("<i>Select a CDC path to show its schematic.</i>"));
    title_->setToolTip({});
    legend_->clear();
    updateExportActions();
}

void SchematicView::setResult(std::shared_ptr<const engine::AnalysisResult> result,
                              engine::ReportProjectPaths activeProject) {
    clear();
    result_ = std::move(result);
    setActiveProject(std::move(activeProject));
    const bool hasPaths = result_ && result_->cdc && !result_->cdc->paths.empty();
    if (hasPaths)
        factory_ = std::make_unique<SchematicFactory>(*result_->cdc);
    if (result_ && result_->clocks) {
        // Alphabetical, like the SVG output (schematic::toSvg).
        std::vector<std::string> names;
        for (const auto& c : result_->clocks->clocks)
            names.push_back(c.name);
        std::ranges::sort(names);
        for (const auto& n : names)
            (void)clockColor(n);
    }
    if (!hasPaths)
        title_->setText(tr("<i>No CDC paths: nothing to draw.</i>"));
}

QColor SchematicView::clockColor(const std::string& clock) {
    if (clock.empty() || clock.starts_with('('))
        return QColor(0xee, 0xee, 0xee);
    const std::string base = baseClock(clock);
    auto it = clockColors_.find(base);
    if (it == clockColors_.end()) {
        const auto n = clockColors_.size() % std::size(kClockPalette);
        it = clockColors_.emplace(base, kClockPalette[n]).first;
    }
    return it->second;
}

void SchematicView::showPath(std::size_t id) {
    if (!result_ || !result_->cdc || id >= result_->cdc->paths.size())
        return;
    current_ = id;
    schematic_ = factory_->build(id);
    LayoutOptions opt;
    const QFontMetricsF fm(font());
    opt.charWidth = std::max(5.0, fm.averageCharWidth() * 1.05);
    opt.nodeHeight = std::max(opt.nodeHeight, fm.height() * 3.1);
    schematic::layout(schematic_, opt);
    draw();
    const auto dependency = std::ranges::find(schematic_.edges, EdgeKind::Reader, &Edge::kind);
    if (dependency != schematic_.edges.end()) {
        const auto& source = schematic_.nodes[dependency->from];
        const auto& reader = schematic_.nodes[dependency->to];
        const bool compactEquivalent = schematic_.nodes.size() <= 8 &&
            std::ranges::all_of(schematic_.edges, [](const auto& edge) {
                return edge.kind != EdgeKind::Reader || edge.equivalentDataSample;
            });
        canvas_->fitReadable(QPointF(source.x - 20, (source.y + source.h / 2 + reader.y + reader.h / 2) / 2),
                             compactEquivalent ? 0.75 : 0.90);
    } else if (schematic_.nodes.size() > 8 && (result_->cdc->paths[id].syncType == cdc::SyncType::ResetSync ||
               result_->cdc->paths[id].syncType == cdc::SyncType::MultiFlop) &&
               result_->cdc->paths[id].syncStages > 8) {
        const schematic::Node* anchor = nullptr;
        for (const auto& edge : schematic_.edges)
            if (edge.kind == EdgeKind::Output) {
                anchor = &schematic_.nodes[edge.from];
                break;
            }
        if (!anchor)
            for (const auto& n : schematic_.nodes)
                if ((n.roles & kSyncStage) && (!anchor || n.x > anchor->x))
                    anchor = &n;
        if (anchor)
            canvas_->fitReadable(QPointF(anchor->x - 20, anchor->y + anchor->h / 2));
        else
            canvas_->fit();
    } else {
        canvas_->fit();
    }
}

void SchematicView::draw() {
    scene_->clear();
    drawnNodes_ = drawnEdges_ = 0;
    const auto& s = schematic_;
    const auto& paths = result_->cdc->paths;
    const auto& selected = paths[s.focusPath];
    QFont small = font();
    small.setPointSizeF(std::max(6.0, small.pointSizeF() * 0.85));
    QFont emphasized = font();
    emphasized.setBold(true);
    QFont endpointFont = small;
    endpointFont.setBold(true);
    static const QColor ink("#24344d");

    // Edges first, so boxes are drawn on top of the line ends.
    for (const auto& e : s.edges) {
        const bool focus = std::ranges::find(e.paths, s.focusPath) != e.paths.end();
        QPen pen(QColor(0x44, 0x44, 0x44), 1.5);
        switch (e.kind) {
            case EdgeKind::Path:
                pen.setColor(statusColor(selected.reviewStatus()));
                pen.setWidthF(3.4);
                break;
            case EdgeKind::Chain: break;
            case EdgeKind::Output:
                pen = QPen(statusColor(selected.reviewStatus()), 2.6);
                break;
            case EdgeKind::Reader:
                pen = QPen(statusColor(selected.reviewStatus()), 2.2, Qt::DashLine);
                break;
            case EdgeKind::Qualifier:
                pen.setColor(QColor(0x1f, 0x5f, 0xbf));
                pen.setStyle(Qt::DashLine);
                break;
            case EdgeKind::Reconvergence:
                pen.setColor(QColor(0x8e, 0x3f, 0xb0));
                pen.setStyle(Qt::DashDotLine);
                break;
        }
        const bool primary = focus && (e.kind == EdgeKind::Path || e.kind == EdgeKind::Output);
        if (!focus)
            pen = QPen(QColor("#a0adbf"), 1.4, pen.style());
        const auto curve = edgePath(e.points);
        if (primary)
            scene_->addPath(curve, QPen(Qt::white, 7.0))->setZValue(1);
        auto* item = scene_->addPath(curve, pen);
        item->setZValue(primary ? 2 : 0);
        QString tip = e.kind == EdgeKind::Path ? tr("crossing path") : e.kind == EdgeKind::Chain ? tr("synchronizer stage")
                      : e.kind == EdgeKind::Output                                        ? tr("observed output")
                      : e.kind == EdgeKind::Reader                                        ? tr("internal register input dependency")
                      : e.kind == EdgeKind::Qualifier                                     ? tr("synchronized qualifier")
                                                                                          : tr("reconvergence");
        if (e.crossesClocks)
            tip += tr(" (clock domain crossing)");
        if (!e.label.empty())
            tip += "\n" + qs(e.label);
        if (!e.detail.empty())
            tip += "\n" + qs(e.detail);
        QStringList ids;
        for (const auto pid : e.paths)
            ids << QStringLiteral("#%1 %2").arg(pid).arg(qs(std::string(cdc::toString(paths[pid].status))));
        tip += "\n" + tr("paths: ") + ids.join(QStringLiteral(", "));
        item->setToolTip(tip);

        // Arrow head at the target end.
        const auto& tip0 = e.points.back();
        const auto& prev = e.points[e.points.size() - 2];
        const double dir = tip0.x >= prev.x ? 1.0 : -1.0;
        QPolygonF head;
        head << QPointF(tip0.x, tip0.y) << QPointF(tip0.x - dir * 9, tip0.y - 4.5)
             << QPointF(tip0.x - dir * 9, tip0.y + 4.5);
        auto* arrow = scene_->addPolygon(head, QPen(pen.color(), 1), QBrush(pen.color()));
        arrow->setZValue(item->zValue());
        if (!e.label.empty() && focus) {
            auto* text = scene_->addSimpleText(qs(e.label), small);
            text->setBrush(ink);
            const auto& p0 = e.points.front();
            text->setPos(p0.x + (dir > 0 ? 6 : -6 - text->boundingRect().width()), p0.y - text->boundingRect().height() - 2);
            auto* backing = scene_->addRect(text->sceneBoundingRect().adjusted(-2, 0, 2, 0), Qt::NoPen, Qt::white);
            backing->setZValue(2.5);
            text->setZValue(3);
        }
        ++drawnEdges_;
    }

    for (const auto& n : s.nodes) {
        if (n.kind == NodeKind::Dummy)
            continue;
        const QRectF r(n.x, n.y, n.w, n.h);
        const auto role = endpointLabel(n, &selected);
        const bool focus = std::ranges::find(n.paths, s.focusPath) != n.paths.end();
        const QColor fill = n.kind == NodeKind::Logic ? QColor(0xf0, 0xf0, 0xf0) : clockColor(n.clock);
        QPen pen(focus ? ink : QColor("#a0adbf"), 1.2);
        if (!role.empty()) {
            pen = QPen((n.kind == NodeKind::Output || n.kind == NodeKind::Reader) ? (focus ? statusColor(n.status) : QColor("#a0adbf"))
                         : n.name == selected.dstName ? statusColor(selected.reviewStatus()) : ink, 2.6);
        }
        else if (n.roles & kReconvergence) {
            pen = QPen(focus ? QColor("#8e3fb0") : QColor("#a0adbf"), 1.8, Qt::DashLine);
        }
        QGraphicsItem* box = nullptr;
        switch (n.kind) {
            case NodeKind::Logic: {
                QPainterPath p;
                p.addRoundedRect(r, n.h / 2.5, n.h / 2.5);
                box = scene_->addPath(p, pen, fill);
                break;
            }
            case NodeKind::Input:
            case NodeKind::Output:
            case NodeKind::BlackBox: {
                QPolygonF poly;
                poly << r.topLeft() << QPointF(r.right() - 12, r.top()) << QPointF(r.right(), r.center().y())
                     << QPointF(r.right() - 12, r.bottom()) << r.bottomLeft();
                box = scene_->addPolygon(poly, pen, fill);
                break;
            }
            case NodeKind::Memory: {
                auto* back = scene_->addRect(r.translated(5, -5), QPen(QColor(0x50, 0x50, 0x50), 1.0), fill.darker(108));
                back->setZValue(3);
                box = scene_->addRect(r, pen, fill);
                break;
            }
            default: {
                box = scene_->addRect(r, pen, fill);
                // Clock pin triangle of a flop.
                QPolygonF clk;
                clk << QPointF(r.left(), r.bottom() - 13) << QPointF(r.left() + 8, r.bottom() - 7)
                    << QPointF(r.left(), r.bottom() - 1);
                auto* tri = scene_->addPolygon(clk, QPen(QColor(0x50, 0x50, 0x50), 1.0));
                tri->setParentItem(box);
                break;
            }
        }
        box->setZValue(4);
        box->setData(SchematicCanvas::kNodeIdRole, QVariant::fromValue<qulonglong>(n.id));
        box->setToolTip(qs(n.detail));
        const auto addText = [&](const QString& value, const QFont& face, const QColor& color, double center) {
            auto* text = scene_->addSimpleText(value, face);
            text->setParentItem(box);
            text->setBrush(color);
            const auto bounds = text->boundingRect();
            text->setPos(r.center().x() - bounds.width() / 2, r.top() + center - bounds.height() / 2);
        };
        if (!role.empty())
            addText(qs(role), endpointFont, pen.color(), 10);
        const bool clocked = !n.clock.empty() && n.kind != NodeKind::Logic;
        const double nameY = role.empty() && clocked ? r.height() / 2 - 6 : r.height() / 2;
        addText(qs(n.label), role.empty() ? font() : emphasized, focus ? ink : QColor("#45566e"), nameY);
        if (clocked)
            addText(qs(n.clock), small, QColor("#45566e"), r.height() - 10);
        else if (n.kind == NodeKind::Reader)
            addText(tr("clock unresolved"), small, pen.color(), r.height() - 10);
        else if (n.kind == NodeKind::Output)
            addText(qs(outputStageLabel(n.observedStages)), small, pen.color(), r.height() - 10);
        ++drawnNodes_;
    }
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-30, -30, 30, 30));

    const auto clockLabel = [this](const std::string& name) {
        return QStringLiteral("<span style='background:%1;color:#24344d'>&nbsp;%2&nbsp;</span>")
            .arg(clockColor(name).name(), qs(name).toHtmlEscaped());
    };
    QString title = tr("<b>Launch</b> %1 &nbsp;→&nbsp; <b>Capture</b> %2<br>"
                       "Path #%3 &nbsp;·&nbsp; <b style='color:%4'>%5</b> &nbsp;·&nbsp; %6 &nbsp;·&nbsp; %7")
        .arg(clockLabel(selected.srcClockName), clockLabel(selected.dstClockName))
        .arg(s.focusPath)
        .arg(statusColor(selected.reviewStatus()).name(), qs(pathStatusLabel(selected.reviewStatus())),
             qs(clock::toString(selected.relation)), qs(pathEvidenceLabel(selected.syncStatus)));
    if (selected.singleStageReviewRequired)
        title += QStringLiteral("<br><span style='color:#7b5c0b'>%1</span>")
                     .arg(qs(cdc::kSingleStageReviewReason).toHtmlEscaped());
    if (const auto* output = result_->cdc->observedOutputFor(selected))
        title += QStringLiteral("<br>%1").arg(qs(observedOutputLabel(*output)).toHtmlEscaped());
    if (const auto* readers = result_->cdc->internalReadersFor(selected)) {
        title += QStringLiteral("<br>%1").arg(qs(internalReaderSummary(*readers)).toHtmlEscaped());
        if (const auto equivalent = equivalentControlSummary(*readers); !equivalent.empty())
            title += QStringLiteral("<br>%1").arg(qs(equivalent).toHtmlEscaped());
    }
    if (const auto* limit = result_->cdc->resetRecognitionLimitFor(selected))
        title += QStringLiteral("<br><span style='color:#7b5c0b'>%1</span>").arg(qs(resetRecognitionSummary(*limit)).toHtmlEscaped());
    if (const auto* limit = result_->cdc->dataRecognitionLimitFor(selected))
        title += QStringLiteral("<br><span style='color:#7b5c0b'>%1</span>").arg(qs(dataRecognitionSummary(*limit)).toHtmlEscaped());
    if (s.qualifierTraceIncomplete)
        title += tr("<br><b>Control trace incomplete: bounded dependency examples only.</b>");
    if (s.truncated)
        title += tr("<br><i>%1 paths shown. Additional related paths are available in CDC Paths.</i>").arg(s.paths.size());
    title_->setToolTip(qs(s.title).toHtmlEscaped());
    title_->setText(title);
    updateLegend();
    updateExportActions();
}

void SchematicView::setExportAllowed(bool allowed) {
    exportAllowed_ = allowed;
    updateExportActions();
}

void SchematicView::updateExportActions() {
    const bool available = exportAllowed_ && current_.has_value();
    exportButton_->setEnabled(available);
    svgButton_->setEnabled(available);
}

void SchematicView::updateLegend() {
    const bool output = std::ranges::any_of(schematic_.edges, [](const auto& e) {
        return e.kind == schematic::EdgeKind::Output;
    });
    const bool readers = std::ranges::any_of(schematic_.edges, [](const auto& e) {
        return e.kind == schematic::EdgeKind::Reader;
    });
    legend_->setText(tr("<b>━━</b> selected crossing &nbsp;·&nbsp; ─ synchronizer stage &nbsp;·&nbsp; "
                        "<span style='color:#1f5fbf'>– – qualifier</span> &nbsp;·&nbsp; "
                        "<span style='color:#8e3fb0'>– · – reconvergence</span>") +
                     (output ? tr(" &nbsp;·&nbsp; → observed output") : QString{}) +
                     (readers ? tr(" &nbsp;·&nbsp; – – internal reader dependency") : QString{}));
}

QString SchematicView::exportAvailabilityError() const {
    if (!exportAllowed_)
        return tr("Wait for the current operation to finish before exporting a schematic.");
    if (!current_ || !result_ || !result_->cdc)
        return tr("Select a CDC path before exporting a schematic.");
    return {};
}

QString SchematicView::reportPathError(const QString& file) const {
    if (const auto error = exportAvailabilityError(); !error.isEmpty())
        return error;
    return schematicDestinationError(file, *result_, activeProject_);
}

QString SchematicView::exportSvg(const QString& file) {
    if (const auto error = reportPathError(file); !error.isEmpty())
        return error;
    return writeReportFile(file, toSvg(schematic_, *result_->cdc));
}

QString SchematicView::exportPng(const QString& file) {
    if (const auto error = reportPathError(file); !error.isEmpty())
        return error;
    QImage image;
    if (const auto error = renderPng(file, image); !error.isEmpty())
        return error;
    return writePng(file, image);
}

QString SchematicView::renderPng(const QString& file, QImage& image) const {
    if (scene_->items().isEmpty())
        return tr("There is no schematic to export.");
    const QRectF src = scene_->sceneRect();
#if defined(__APPLE__)
    const auto size = pngRasterSize(src.size());
    if (size.isEmpty())
        return tr("The schematic has invalid PNG dimensions.");
    const QRectF destination(QPointF(0, 0), QSizeF(size));
#else
    const auto size = (src.size() * 2).toSize();
    const QRectF destination(QPointF(0, 0), src.size() * 2);
#endif
    image = QImage(size, QImage::Format_ARGB32);
    if (image.isNull())
        return tr("Could not allocate the PNG image for %1").arg(file);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    scene_->render(&painter, destination, src);
    painter.end();
    return {};
}

#if defined(__APPLE__)
QString SchematicView::startExport(ExportFormat format, const QString& file) {
    if (file.isEmpty())
        return tr("Choose a destination before exporting a schematic.");
    if (const auto error = exportAvailabilityError(); !error.isEmpty())
        return error;

    std::function<QString()> write;
    if (format == ExportFormat::Png) {
        // Capture the GUI-owned scene before handing the image to the worker.
        QImage image;
        if (const auto error = renderPng(file, image); !error.isEmpty())
            return error;
        write = [file, image = std::move(image)] { return writePng(file, image); };
    } else {
        write = [file, drawing = schematic_, cdc = result_->cdc] {
            return writeReportFile(file, toSvg(drawing, *cdc));
        };
    }
    emit exportPrepared(file, [file, write = std::move(write), result = result_, project = activeProject_] {
        if (const auto error = schematicDestinationError(file, *result, project); !error.isEmpty())
            return error;
        return write();
    });
    return {};
}
#endif

} // namespace opencdc::gui
