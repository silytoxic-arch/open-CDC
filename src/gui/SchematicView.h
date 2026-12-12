#pragma once

#include "engine/AnalysisSession.h"
#include "engine/ReportPaths.h"
#include "schematic/Schematic.h"

#include <QGraphicsView>
#include <QWidget>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QGraphicsScene;
class QImage;
class QLabel;
class QToolButton;

namespace opencdc::gui {

/// Graphics view with wheel zoom and drag panning.
class SchematicCanvas final : public QGraphicsView {
    Q_OBJECT

public:
    static constexpr int kNodeIdRole = 0;
    [[nodiscard]] std::optional<std::size_t> nodeIdAt(const QPoint& position) const;

    explicit SchematicCanvas(QWidget* parent = nullptr);
    /// Zooms by `factor`; a user zoom stops automatic fitting.
    void zoomBy(double factor);
    /// Fits the drawing into the view and keeps fitting on resize until the user zooms.
    void fit();
    /// Keeps a large drawing readable. The entry gives its left edge and vertical center.
    void fitReadable(QPointF entry, double minimumScale = 0.90);
    /// Fits the width and lets tall drawings scroll vertically.
    /// When a focus height is given, also keeps that centered region fully visible.
    void fitWidth(std::optional<double> center = {}, double focusHeight = 0);
    /// Reveals a row without moving the horizontal viewport.
    void revealVertically(double top, double height);

    struct ColumnHeading {
        double left;
        double width;
        QString title;
    };
    /// Shows headings above the viewport, aligned with the graph's horizontal coordinates.
    void setColumnHeadings(std::vector<ColumnHeading> headings);

    struct ViewState {
        bool fitAll;
        double scale;
        QPointF center;
    };
    [[nodiscard]] std::optional<ViewState> savedView() const;
    void restoreView(const ViewState& view, QPointF offset = {});

signals:
    void nodeClicked(std::size_t nodeId);
    void nodeDoubleClicked(std::size_t nodeId);

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    void applyFit();
    void syncColumnHeadings();
    enum class FitMode { All, Readable, Width, Manual };
    FitMode fitMode_ = FitMode::All;
    QPointF fitEntry_;
    double fitMinimumScale_ = 0.90;
    std::optional<double> fitWidthCenter_;
    double fitWidthFocusHeight_ = 0;
    QWidget* columnHeadingBar_;
    std::vector<ColumnHeading> columnHeadings_;
    std::vector<QLabel*> columnHeadingLabels_;
    struct NodePress { std::size_t id; QPoint position; };
    std::optional<NodePress> nodePress_;
    bool fitting_ = false;
};

/// CDC Schematic Viewer: the registers, logic and synchronizer stages around
/// the selected CDC path, laid out left to right (schematic::layout), colored
/// by clock domain. Crossing edges are drawn in the color of the path status;
/// the destination register's border shows the path status. Double-clicking
/// a node jumps to its source.
class SchematicView final : public QWidget {
    Q_OBJECT

public:
    explicit SchematicView(QWidget* parent = nullptr);

    void clear();
    void setResult(std::shared_ptr<const engine::AnalysisResult> result, engine::ReportProjectPaths activeProject);
    void setActiveProject(engine::ReportProjectPaths paths) { activeProject_ = std::move(paths); }
    void setExportAllowed(bool allowed);
    /// Builds, lays out and draws the schematic of path `id`.
    void showPath(std::size_t id);
    /// Clears the drawing and export selection while keeping the analysis result.
    void clearPath();
    /// Writes the current schematic as PNG or SVG. Empty on success.
    QString exportPng(const QString& file);
    QString exportSvg(const QString& file);
#if defined(__APPLE__)
    enum class ExportFormat { Png, Svg };
    /// Captures the schematic and submits the export to the window. Empty when queued.
    QString startExport(ExportFormat format, const QString& file);
#endif

    [[nodiscard]] std::optional<std::size_t> currentPath() const { return current_; }
    [[nodiscard]] const schematic::Schematic& schematic() const { return schematic_; }
    [[nodiscard]] QGraphicsScene* scene() const { return scene_; }
    /// Number of drawn register/logic/input boxes (dummy nodes excluded).
    [[nodiscard]] int drawnNodes() const { return drawnNodes_; }
    [[nodiscard]] int drawnEdges() const { return drawnEdges_; }
    [[nodiscard]] QColor clockColor(const std::string& clock);

signals:
    void locationActivated(const QString& file, int line);
#if defined(__APPLE__)
    void exportPrepared(const QString& file, std::function<QString()> work);
#endif

private:
    QString exportAvailabilityError() const;
    QString reportPathError(const QString& file) const;
    QString renderPng(const QString& file, QImage& image) const;
    void draw();
    void updateLegend();
    void updateExportActions();

    std::shared_ptr<const engine::AnalysisResult> result_;
    engine::ReportProjectPaths activeProject_;
    std::unique_ptr<schematic::SchematicFactory> factory_;
    std::optional<std::size_t> current_;
    schematic::Schematic schematic_;
    std::map<std::string, QColor> clockColors_;
    QLabel* title_;
    QLabel* legend_;
    QToolButton* fitButton_;
    QToolButton* exportButton_;
    QToolButton* svgButton_;
    SchematicCanvas* canvas_;
    QGraphicsScene* scene_;
    int drawnNodes_ = 0;
    int drawnEdges_ = 0;
    bool exportAllowed_ = true;
};

} // namespace opencdc::gui
