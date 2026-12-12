#pragma once

#include "engine/AnalysisSession.h"
#if defined(__APPLE__)
#include "engine/ClockPairs.h"
#include "engine/ReportPaths.h"
#include "gui/ClockReview.h"
#endif

#include <QWidget>

#include <functional>

class QLabel;
class QComboBox;
class QModelIndex;
class QPushButton;
class QStringListModel;
class QTableView;
class QTableWidget;
class QTabWidget;
class QTextBrowser;
class QTreeWidget;
class QTreeWidgetItem;
class QToolButton;

namespace opencdc::gui {

#if defined(__APPLE__)
class ClockRelationModel;
class MaxDelayModel;
class ClockTopology;
#endif

/// Clock Domain Viewer: clocks with their registers, unresolved clock pins,
/// and the clock relation matrix (with the reason for every relation).
class ClockView final : public QWidget {
    Q_OBJECT

public:
    explicit ClockView(QWidget* parent = nullptr);

    void clear();
    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    void showUnresolvedRegisters();

    [[nodiscard]] QTreeWidget* tree() const { return tree_; }
    [[nodiscard]] QTableView* matrix() const;
    [[nodiscard]] QTableView* maxDelayTable() const;
#if defined(__APPLE__)
    void setActiveProject(engine::ReportProjectPaths paths);
    void setExportAllowed(bool allowed);
    [[nodiscard]] std::function<void()> captureDiagramReturn() const;
    void showClock(clock::ClockId clock);
    void showClockRelation(const engine::ClockDomainPair& pair);
    void showClockFlow(const ClockFlowScope& flow);
    [[nodiscard]] const BlackBoxSkipRows* blackBoxSkips(BlackBoxClockScope scope) const;
#endif

signals:
    /// Emitted on double-click of an item that has a source location.
    void locationActivated(const QString& file, int line);
#if defined(__APPLE__)
    void pathsRequested(const engine::ClockDomainPair& pair);
    void cdcFindingsRequested(const QString& scope, const std::vector<std::size_t>& paths,
                              const ClockReviewScope& review);
    void blackBoxSkipsRequested(BlackBoxClockScope scope, const BlackBoxSkipRows& rows);
    void blackBoxSourceRequested(const clock::BlackBoxClockSource& source);
    void exportPrepared(const QString& file, std::function<QString()> work);
    void analysisStopRequested();
    void coverageRequested();
    void coverageFindingRequested(const QString& code);
#endif

#if defined(__APPLE__)
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
#endif

private:
    void clearTables();
    void loadUnresolvedRegisters();

    struct RegisterIndex {
        std::size_t instance;
        std::size_t local;
    };

#if defined(__APPLE__)
    struct ClockRegister {
        RegisterIndex index;
        ir::Edge edge;
    };
    struct RegisterGroup {
        std::vector<ClockRegister> registers;
        std::size_t loaded = 0;
    };
    struct RelationPathCounts {
        std::size_t total = 0;
        bool hasFindings = false;
    };
    void loadClockRegisterPage(QTreeWidgetItem* group, bool selectFirstNewRow);
    void selectClockRow(std::size_t index);
    void setRelationChoices();
    void selectRelation(int launch, int capture, bool showTab = false);
    void showRelationEvidence(const QModelIndex& index);
    std::vector<RegisterGroup> registerGroups_;
#endif

    std::shared_ptr<const engine::AnalysisResult> result_;
    std::vector<RegisterIndex> unresolvedRegisters_;
    QTreeWidgetItem* unresolvedGroup_ = nullptr;
    QLabel* summary_;
    QPushButton* loadUnresolved_;
    QTreeWidget* tree_;
#if defined(__APPLE__)
    QTableView* matrix_;
    ClockRelationModel* matrixModel_;
#else
    QTableWidget* matrix_;
#endif
    QTabWidget* tables_;
#if defined(__APPLE__)
    QTableView* maxDelayTable_;
    MaxDelayModel* maxDelayModel_;
    ClockTopology* topology_;
    QWidget* relations_;
    QComboBox* launch_;
    QComboBox* capture_;
    QToolButton* swapClocks_;
    QTextBrowser* evidence_;
    QPushButton* relationPaths_;
    QPushButton* relationFlow_;
    QStringListModel* relationNames_;
    std::uint64_t evidenceRevision_ = 0;
    std::vector<SourceLocation> evidenceLinks_;
    std::map<engine::ClockDomainPair, RelationPathCounts> clockPathCounts_;
    std::vector<QTreeWidgetItem*> clockItems_;
#else
    QTableWidget* maxDelayTable_;
#endif
    int maxDelayTab_ = -1;
};

} // namespace opencdc::gui
