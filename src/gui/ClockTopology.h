#pragma once

#include "clock/ClockModel.h"
#include "engine/ReportPaths.h"
#include "gui/ClockReview.h"
#include "gui/SchematicView.h"

#include <QByteArray>
#include <QLineF>
#include <QPolygonF>
#include <QRectF>
#include <QStringList>
#include <QWidget>

#include <array>
#include <functional>

class QAction;
class QComboBox;
class QGraphicsPathItem;
class QGraphicsScene;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QStandardItemModel;
class QToolButton;
class QTreeWidget;

namespace opencdc::engine {
struct AnalysisResult;
}

namespace opencdc::gui {

class ClockTopology final : public QWidget {
    Q_OBJECT

public:
    explicit ClockTopology(QWidget* parent = nullptr);

    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    void setActiveProject(engine::ReportProjectPaths paths);
    void setExportAllowed(bool allowed);
    /// Captures a manual viewport for return after a dock layout change.
    [[nodiscard]] std::function<void()> captureReturnView() const;
    /// Reveals the family's selected clock and centers its card.
    void focusClock(clock::ClockId clock);
    /// Reveals a path's direction and temporarily bypasses filters that hide it.
    void focusFlow(const ClockFlowScope& flow);
    /// Returns the skipped rows for a clock or family root, including an empty scope.
    [[nodiscard]] const BlackBoxSkipRows* blackBoxSkips(BlackBoxClockScope scope) const;

    enum class SvgScope { Diagram, ClockContext, FlowSelection, FamilyOverview, FilteredFamilyOverview, FamilyTimingReview };
    /// Writes a diagram as an SVG. Returns an error on failure.
    [[nodiscard]] QString exportSvg(const QString& file, SvgScope scope = SvgScope::Diagram) const;
    /// Captures every matching flow page and queues a self-contained HTML report.
    [[nodiscard]] QString startFlowReport(const QString& file);

signals:
    void clockActivated(std::size_t index);
    void coverageRequested();
    void coverageFindingRequested(const QString& code);
    /// A negative index keeps that side of the selected relation.
    void relationRequested(int launch, int capture);
    void cdcFindingsRequested(const QString& scope, const std::vector<std::size_t>& paths,
                              const ClockReviewScope& review);
    void blackBoxSkipsRequested(BlackBoxClockScope scope, const BlackBoxSkipRows& rows);
    void blackBoxSourceRequested(const clock::BlackBoxClockSource& source);
    void clockSourceLocationRequested(const QString& file, int line);
    void exportPrepared(const QString& file, std::function<QString()> work);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class SummaryStyle { Plain, ReviewLinks, Badges };
    enum class TreeFilter { AllClocks, Findings, Violations, Review, BlackBoxSkips, UnknownPeriods };

    struct Findings {
        std::size_t violations = 0;
        std::size_t review = 0;
        bool operator==(const Findings&) const = default;
        [[nodiscard]] std::size_t total() const { return violations + review; }
        [[nodiscard]] QString text(ClockFlowStatus status = ClockFlowStatus::All) const;
        [[nodiscard]] QString summary(ClockFlowStatus filter, SummaryStyle style) const;
        [[nodiscard]] Findings matching(ClockFlowStatus status) const;
        [[nodiscard]] const char* color(ClockFlowStatus status = ClockFlowStatus::All) const;
    };

    struct Branch {
        clock::ClockId parent;
        clock::ClockId root;
        std::vector<clock::ClockId> children;
        std::optional<double> period;
        Findings clockFindings;
        Findings familyFindings; ///< Used on family roots.
        BlackBoxSkipRows clockBlackBoxSkips;
        BlackBoxSkipRows familyBlackBoxSkips;
        std::size_t clockFindingOffset = 0;
        std::size_t familyFindingOffset = 0;
        std::size_t subtreeSize = 1;
        bool review = false;
        bool subtreeHasViolations = false;
        bool subtreeNeedsReview = false;
        bool subtreeHasBlackBoxSkips = false;
        std::size_t subtreeUnknownPeriods = 0;
        [[nodiscard]] bool subtreeHasFindings(ClockFlowStatus status) const {
            return (status != ClockFlowStatus::Review && subtreeHasViolations)
                || (status != ClockFlowStatus::Violations && subtreeNeedsReview);
        }
    };

    struct Card {
        struct IncomingLink { std::size_t source; double branchX; };

        clock::ClockId id;
        QRectF bounds;
        QStringList name;
        QString kind;
        QString timing;
        QString tooltip;
        QString blackBoxLabel;
        QStringList blackBoxSourceLines;
        QStringList ambiguousBlackBoxSignals;
        std::size_t blackBoxSkips;
        Findings findings;
        QString timingReview;
        std::optional<IncomingLink> incoming;
        QGraphicsPathItem* item = nullptr;
    };

    struct FindingBadge {
        QRectF bounds;
        QPointF baseline;
        QString text;
        const char* color;
        const char* fill;
    };

    struct Link {
        enum class Kind { Trunk, Source, Review };
        QLineF line;
        Kind kind;
        [[nodiscard]] const char* color() const;
        [[nodiscard]] double width() const;
    };

    struct FocusedTree {
        QRectF bounds;
        std::vector<Card> cards;
        std::vector<Link> links;
        QStringList columns;
    };

    struct TreeSvgCard {
        QRectF bounds;
        QStringList name;
        QString kind;
        QString timing;
        QString tooltip;
        QString fullName;
        QString blackBoxLabel;
        QStringList blackBoxSourceLines;
        QStringList ambiguousBlackBoxSignals;
        std::size_t blackBoxSkips;
        Findings findings;
        QString timingReview;
        bool root;
        bool selected;
    };

    struct TreeSvg {
        QRectF bounds;
        QString name;
        QString summary;
        std::optional<Findings> findings;
        ClockFlowStatus status;
        std::size_t unknownPeriods;
        bool context;
        std::vector<TreeSvgCard> cards;
        std::vector<Link> links;
        std::vector<QPolygonF> sourceChain;
        QStringList columns;
    };

    struct FamilyOverviewRow {
        clock::ClockId root;
        QString name;
        std::size_t clocks;
        std::size_t timingReview;
        Findings findings;
        std::size_t blackBoxSkips;
        std::size_t driverReview;
        QString matchingClock;
    };

    struct FamilyOverview {
        std::vector<FamilyOverviewRow> rows;
        QString summary;
        QString cdcNote;
        QString blackBoxNote;
        QString driverNote;
        QString filterNote;
    };

    struct FamilyTimingRow {
        clock::ClockId id;
        QString name;
        QString reason;
        QString source;
    };

    struct FamilyTimingReview {
        QString summary;
        std::vector<FamilyTimingRow> rows;
    };

    struct SvgExport {
        std::shared_ptr<const engine::AnalysisResult> result;
        engine::ReportProjectPaths project;
        std::function<QByteArray()> render;

        [[nodiscard]] QString write(const QString& file) const;
    };

    struct FamilyViewState {
        SchematicCanvas::ViewState view;
        QSize size;
        QRectF bounds;
        QPoint scroll;
    };

    struct Flow {
        ClockFlowKey key;
        Findings findings;
        std::vector<std::size_t> pathIndices;
    };

    struct FlowDiagram {
        QString title;
        QString filters;
        Findings totals;
        ClockFlowStatus status;
    };

    struct FlowRow {
        std::size_t index;
        ClockFlowKey key;
        QString launch;
        QString capture;
        QStringList launchLabel;
        QStringList captureLabel;
        Findings findings;
        bool launchMember;
        bool captureMember;
        bool selected;
    };

    struct IsolatedFlow {
        ClockFlowScope scope;
        std::size_t previousPage;
        std::optional<ClockFlowKey> previousSelection;
        bool compareReverse;
    };

    struct FlowQuery {
        QString either;
        QString launch;
        QString capture;
        [[nodiscard]] bool isEmpty() const { return either.isEmpty() && launch.isEmpty() && capture.isEmpty(); }
    };

    void updateCoverageNoticeHeight();
    void drawFamily(std::optional<ClockFlowKey> anchor = {}, clock::ClockId timingSelection = {});
    void updateFamilyChoices(clock::ClockId selected);
    [[nodiscard]] clock::ClockId selectedFamily() const;
    [[nodiscard]] QString timingReviewLabel(clock::ClockId id) const;
    [[nodiscard]] Card makeClockCard(clock::ClockId id, QPointF center, ClockFlowStatus status = ClockFlowStatus::All) const;
    [[nodiscard]] TreeFilter treeFilter() const;
    [[nodiscard]] bool hasTreeFilters() const;
    [[nodiscard]] static bool showsFamilyCdcFindings(TreeFilter filter);
    [[nodiscard]] static ClockFlowStatus treeCdcStatus(TreeFilter filter);
    [[nodiscard]] bool treeIncludes(clock::ClockId id, TreeFilter filter) const;
    [[nodiscard]] ClockFlowStatus displayedTreeStatus() const;
    void appendClockLinks(std::span<Card> cards, std::size_t sourceIndex, std::span<const std::size_t> targets,
                          std::vector<Link>& links) const;
    void drawTreeItems(QGraphicsScene& scene, std::span<Card> cards, std::span<const Link> links) const;
    [[nodiscard]] static std::vector<QPolygonF> sourceChain(std::span<const Card> cards, clock::ClockId selected);
    [[nodiscard]] static std::vector<FindingBadge> treeBadges(const Findings& findings, QRectF card);
    [[nodiscard]] FocusedTree focusedTree() const;
    const Card* selectTreeClock(clock::ClockId clock);
    void activateVisibleTreeClock(clock::ClockId clock);
    static void updateFindingMenu(QToolButton& button, QMenu& menu, QAction& violations, QAction& review,
                                  const Findings& findings);
    void updateTreeSelection();
    [[nodiscard]] bool canReviewBlackBoxSource(const clock::BlackBoxClockSource& source) const;
    void reviewSelectedClockSource();
    bool handleTreeKey(const QKeyEvent& key);
    void describeTreeNavigation();
    [[nodiscard]] bool showingClockContext() const;
    [[nodiscard]] QString clockContextSummary() const;
    [[nodiscard]] std::size_t unknownPeriodCount(std::span<const Card> cards) const;
    [[nodiscard]] static QString unknownPeriodNote(std::size_t count);
    [[nodiscard]] QString treeLinkLegend() const;
    void showClockContext();
    void leaveClockContext();
    void updateTreeFindingsButton();
    void chooseSvgDestination(SvgScope scope);
    [[nodiscard]] QString prepareSvgExport(SvgScope scope, SvgExport& job) const;
    [[nodiscard]] static QByteArray renderTreeSvg(const TreeSvg& tree);
    [[nodiscard]] FamilyOverview projectFamilyOverview() const;
    [[nodiscard]] FamilyOverview filteredFamilyOverview() const;
    [[nodiscard]] FamilyTimingReview familyTimingReview() const;
    void showFamilyOverview(clock::ClockId preferred = {});
    [[nodiscard]] bool showingFilteredOverview() const;
    void applyOverviewFilters();
    void showOverviewTiming(clock::ClockId preferred = {});
    [[nodiscard]] clock::ClockId selectedOverviewFamily() const;
    [[nodiscard]] clock::ClockId selectedOverviewClock() const;
    [[nodiscard]] clock::ClockId selectedOverviewTimingClock() const;
    [[nodiscard]] qulonglong overviewTimingCount() const;
    void openOverviewTiming();
    void backToOverviewFamilies();
    void openOverviewClock(clock::ClockId clock);
    void updateOverviewActions();
    void requestOverviewFindings(ClockFlowStatus status);
    void requestOverviewBlackBoxSkips();
    void requestBlackBoxSkips(BlackBoxClockScope scope);
    void openOverviewDriverReview();
    [[nodiscard]] static QByteArray renderFamilyOverview(const FamilyOverview& overview);
    [[nodiscard]] static QByteArray renderFamilyTimingReview(const FamilyTimingReview& review);
    void drawFlows(clock::ClockId root, std::optional<ClockFlowKey> anchor);
    void locateClock(clock::ClockId clock);
    void setClockNames(const clock::ClockModel* model);
    [[nodiscard]] clock::ClockId clockSearchMatch() const;
    void collectFlows();
    void matchFlows(clock::ClockId root);
    void requestFlow(std::size_t index);
    void openFlowMenu(std::size_t index, const QPoint& position);
    void selectDisplayedFlow(std::size_t index);
    void selectFlowPosition(std::size_t position);
    void showFlowSelection(const Flow* flow);
    [[nodiscard]] const Flow* displayedFlow(std::size_t index) const;
    [[nodiscard]] bool comparingFlows() const;
    void isolateFlow(const ClockFlowScope& scope, bool compareReverse = false);
    void showFlow(const ClockFlowKey& key);
    void leaveIsolatedFlow();
    [[nodiscard]] std::optional<std::size_t> flowIndex(const ClockFlowKey& key) const;
    [[nodiscard]] clock::ClockId selectedFlowRoot() const;
    [[nodiscard]] FlowQuery flowQuery() const;
    [[nodiscard]] bool matchesFlow(const Flow& flow, clock::ClockId root, ClockFlowStatus status,
                                   const FlowQuery& query) const;
    [[nodiscard]] std::span<const std::size_t> pageFlows() const;
    [[nodiscard]] std::optional<std::size_t> flowRow(const ClockFlowKey& key) const;
    [[nodiscard]] ClockFlowStatus flowStatus() const;
    [[nodiscard]] FlowDiagram flowDiagram(clock::ClockId root) const;
    [[nodiscard]] std::vector<FlowRow> flowRows(std::span<const std::size_t> indices, clock::ClockId root) const;
    [[nodiscard]] static QStringList flowSummary(const FlowDiagram& diagram, std::span<const FlowRow> rows,
                                                 std::size_t first, std::size_t total,
                                                 SummaryStyle style = SummaryStyle::Plain);
    enum class FlowSvgMode { Diagram, DirectionIndex };
    [[nodiscard]] static QByteArray renderFlowPage(const FlowDiagram& diagram, std::span<const FlowRow> rows,
                                                   std::size_t first, std::size_t total, QGraphicsScene* scene,
                                                   FlowSvgMode svgMode = FlowSvgMode::Diagram);
    void openClockMenu(const QPoint& position);
    void updateExportButton();
    void focusNextReview();
    void indexCdcFindings();
    void indexBlackBoxSkips();
    void requestDisplayedTreeFindings(ClockFlowStatus status);
    void requestCdcFindings(clock::ClockId id, bool family, ClockFlowStatus status = ClockFlowStatus::All);
    /// Returns the distinct known clocks or families touched by a path.
    [[nodiscard]] std::array<clock::ClockId, 2> pathScopes(const ClockFlowKey& key, bool family) const;

    std::shared_ptr<const engine::AnalysisResult> result_;
    engine::ReportProjectPaths activeProject_;
    std::vector<Branch> branches_;
    std::vector<std::size_t> treeFindingRows_;
    bool treeFindingRowsAreIds_ = true;
    std::vector<clock::ClockId> roots_;
    std::vector<clock::ClockId> reviewClocks_;
    std::vector<clock::ClockId> unconfirmedDriverClocks_;
    std::vector<Card> cards_;
    std::vector<Link> links_;
    std::vector<Flow> flows_;
    std::vector<QString> clockNames_;
    std::vector<QStringList> clockLabels_;
    std::vector<std::size_t> matchedFlows_;
    Findings matchedFindings_;
    bool flowsCollected_ = false;
    bool flowFilterDirty_ = true;
    std::size_t flowPage_ = 0;
    std::optional<ClockFlowKey> viewedFlow_;
    std::optional<IsolatedFlow> isolatedFlow_;
    bool flowDisplayed_ = false;
    QString familySummary_;
    QString familyLegend_;
    std::optional<FamilyViewState> familyViewBeforeContext_;
    clock::ClockId focusedClock_;
    QGraphicsPathItem* focusedCard_ = nullptr;
    QGraphicsPathItem* familySourceChain_ = nullptr;
    QWidget* familyControls_;
    QComboBox* family_;
    QComboBox* diagram_;
    QWidget* zoomControls_;
    QWidget* overviewToolbarSpace_;
    QWidget* clockSearchBar_;
    QLineEdit* clockSearch_;
    QToolButton* locateClock_;
    QToolButton* contextView_;
    QComboBox* treeFilter_;
    QStandardItemModel* clockChoices_;
    QWidget* flowFilters_;
    QComboBox* flowScope_;
    QComboBox* flowStatus_;
    QToolButton* filterByEndpoint_;
    QLineEdit* flowSearch_;
    QWidget* flowEndpoints_;
    QLineEdit* launchSearch_;
    QLineEdit* captureSearch_;
    QLabel* legend_;
    QLabel* coverageNotice_;
    QStringList coverageCodes_;
    QToolButton* review_;
    QToolButton* cdcFindings_;
    QToolButton* previousFlowPage_;
    QToolButton* nextFlowPage_;
    QToolButton* restoreFlowFilters_;
    QGraphicsScene* scene_;
    QGraphicsScene* contextScene_;
    SchematicCanvas* canvas_;
    QWidget* familyOverviewPane_;
    QWidget* overviewFilters_;
    QLineEdit* overviewSearch_;
    QComboBox* overviewStatus_;
    QLabel* overviewMatchCount_;
    QTreeWidget* familyOverviewTable_;
    QTreeWidget* overviewTimingTable_;
    QToolButton* openOverviewFamily_;
    QToolButton* reviewOverviewTiming_;
    QToolButton* reviewOverviewDrivers_;
    QToolButton* backToOverviewFamilies_;
    QToolButton* locateOverviewTimingClock_;
    QToolButton* reviewOverviewPaths_;
    QToolButton* reviewOverviewBlackBox_;
    QMenu* overviewReviewMenu_;
    QAction* overviewViolations_;
    QAction* overviewReview_;
    std::optional<std::array<bool, 3>> overviewColumns_;
    std::optional<int> overviewFamilyWidthBeforeMatch_;
    clock::ClockId overviewTimingRoot_;
    QWidget* treeSelection_;
    QPlainTextEdit* treeSelectionName_;
    QToolButton* reviewClockSource_;
    QToolButton* reviewClockSkips_;
    QToolButton* selectedClockFindings_;
    QMenu* selectedClockFindingsMenu_;
    QAction* selectedClockViolations_;
    QAction* selectedClockReview_;
    QPlainTextEdit* flowSelection_;
    QToolButton* export_;
    QMenu* exportMenu_;
    QAction* exportFlowSelection_;
    QMenu* treeExportMenu_;
    QAction* exportFamily_;
    QAction* exportContext_;
    QAction* exportOverview_;
    QMenu* overviewExportMenu_;
    bool exportAllowed_ = true;
    std::uint64_t drawingGeneration_ = 0;
};

} // namespace opencdc::gui
