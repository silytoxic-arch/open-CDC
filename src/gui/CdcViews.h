#pragma once

#include "engine/Acceptance.h"
#include "engine/AnalysisSession.h"
#include "engine/ClockPairs.h"
#include "gui/ClockReview.h"

#include <QWidget>

#include <optional>
#include <variant>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QPlainTextEdit;
class QTableView;
class QSortFilterProxyModel;
class QTextBrowser;
class QUrl;

namespace opencdc::gui {

class ClockView;

namespace detail {
class PathModel;
class PathFilter;
class HitModel;
class HitFilter;
class OutputModel;
class OutputFilter;
class WaiverModel;
class WaiverFilter;
class SkippedConnectionModel;
class SkippedConnectionFilter;
using PathClockPair = std::variant<engine::ClockPairSummary, engine::ClockDomainPair>;
} // namespace detail

/// CDC Path Viewer: every crossing path with its clocks, registers,
/// synchronizer verdict and status; the details pane shows the full
/// hierarchical path (source clock -> crossing logic -> destination clock),
/// the checked synchronizer conditions, unverified protocol conditions,
/// rule hits and fix suggestions. The table is a model/view pair (no item
/// per cell), so that 10^5..10^6 paths stay responsive.
class CdcPathView final : public QWidget {
    Q_OBJECT

public:
    explicit CdcPathView(QWidget* parent = nullptr);

    void clear();
    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    /// Selects a path and shows its details. On macOS, a hidden path opens in a temporary view.
    void showPath(std::size_t id);
#if defined(__APPLE__)
    /// Clears the current path without changing the path filters.
    void clearPathSelection();
    /// Temporarily shows all paths listed for one synchronizer structure.
    void showStructure(std::size_t index);
    /// Temporarily reviews CDC findings in a clock tree or direction.
    void showClockFindings(const QString& scope, const std::vector<std::size_t>& paths,
                           const ClockReviewScope& review);
    [[nodiscard]] bool reviewingClockFindings() const { return focusedPaths_ && focusedPaths_->review.has_value(); }
#endif

    [[nodiscard]] QTableView* table() const { return table_; }
    [[nodiscard]] QTextBrowser* details() const { return details_; }
    /// Paths in the table (all of them, filtered or not).
    [[nodiscard]] int rowCount() const;
    [[nodiscard]] QComboBox* syncFilter() const { return syncFilter_; }
    [[nodiscard]] QComboBox* exceptionFilter() const { return exceptionFilter_; }

    /// Matches source, destination, crossing signal or outputs from the earliest observed bit.
    void setTextFilter(const QString& text);
    /// Restricts paths to crossings with an endpoint in the instance subtree.
    void setInstanceFilter(ir::InstanceId instance);
    void setBlockerFilter(engine::AcceptanceFinding::PathMatcher matches);
    void setClockPairFilter(const engine::ClockPairSummary& pair);
#if defined(__APPLE__)
    void setClockDomainPairFilter(const engine::ClockDomainPair& pair);
#endif
    [[nodiscard]] int visibleRows() const;

    /// Path whose details are shown (none before the first selection).
    [[nodiscard]] std::optional<std::size_t> currentPath() const { return current_; }

signals:
    void locationActivated(const QString& file, int line);
#if defined(__APPLE__)
    void instanceActivated(const QString& hierPath);
    void clockActivated(clock::ClockId clock);
    void clockRelationActivated(const engine::ClockDomainPair& pair);
    void clockFlowActivated(const ClockFlowScope& flow);
#endif
    /// The details pane now shows path `pathId` (selection or showPath()).
    void pathSelected(std::size_t pathId);
    void pathSelectionCleared();

private:
    void applyFilter();
    void applyFilterSelecting(std::optional<std::size_t> preferred);
    void updateFilterControls();
    void setPathClockPair(detail::PathClockPair pair);
    void selectVisiblePath(const QModelIndex& index);
    void showDetails(std::size_t id);
    void renderDetails(std::size_t id);
#if defined(__APPLE__)
    void focusPaths(std::vector<std::size_t> ids, std::optional<std::size_t> structure = {}, QString scope = {},
                    std::optional<ClockReviewScope> review = {});
    void chooseDestinationInstance(const cdc::CdcPath& path);
    void openClockEvidence(const QUrl& url);
#endif

    std::optional<std::size_t> current_;

    std::shared_ptr<const engine::AnalysisResult> result_;
    QComboBox* clockFilter_;
    QComboBox* statusFilter_;
    QComboBox* syncFilter_;
    QComboBox* exceptionFilter_;
    QLineEdit* textFilter_;
    QPushButton* clearBlocker_;
    QPushButton* clearInstance_;
    QPushButton* clearClockPair_;
    QLabel* scopeLabel_;
#if defined(__APPLE__)
    QPushButton* restorePathFilters_;
    struct FocusedPaths {
        std::vector<std::size_t> ids;
        std::optional<std::size_t> previous;
        std::optional<std::size_t> structure;
        QString scope;
        std::optional<ClockReviewScope> review;
    };
    std::optional<FocusedPaths> focusedPaths_;
    std::uint64_t clockEvidenceRevision_ = 0;
#endif
    engine::AcceptanceFinding::PathMatcher blockerMatcher_ = nullptr;
    ir::InstanceId instanceFilter_;
    std::optional<detail::PathClockPair> clockPairFilter_;
    QLabel* countLabel_;
    detail::PathModel* model_;
    detail::PathFilter* filter_;
    QTableView* table_;
    QTextBrowser* details_;
};

/// Rule Violation Viewer: one row per rule hit, filterable by rule, severity,
/// status and clock; shows the rule's purpose and fix suggestion.
class ViolationView final : public QWidget {
    Q_OBJECT

public:
    explicit ViolationView(QWidget* parent = nullptr);

    void clear();
    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    void setWaiverEditingAllowed(bool allowed);
#if defined(__APPLE__)
    /// Temporarily reviews all hits for one rule, with a way back to the current filters.
    void reviewReportRule(const QString& rule);
#endif

    [[nodiscard]] QTableView* table() const { return table_; }
    /// Rule hits in the table (all of them, filtered or not).
    [[nodiscard]] int rowCount() const;
    [[nodiscard]] int visibleRows() const;
    [[nodiscard]] QComboBox* ruleFilter() const { return ruleFilter_; }
    [[nodiscard]] QComboBox* severityFilter() const { return severityFilter_; }
    [[nodiscard]] QComboBox* waiverFilter() const { return waiverFilter_; }
    [[nodiscard]] QComboBox* exceptionFilter() const { return exceptionFilter_; }
    /// The selected rule hit (path id, hit index), if any.
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> currentHit() const;
    /// "Waive...": enabled for a selected hit that no waiver covers.
    [[nodiscard]] QPushButton* waiveButton() const { return waiveButton_; }
    /// "Waive by timing exception...": enabled for such a hit whose crossing a
    /// timing exception of the constraints covers.
    [[nodiscard]] QPushButton* waiveExceptionButton() const { return waiveExceptionButton_; }

signals:
#if defined(__APPLE__)
    /// A row or filter changed the hit currently being reviewed.
    void hitSelectionChanged();
#endif
    void locationActivated(const QString& file, int line);
    void pathActivated(std::size_t pathId);
    /// The user asked to waive hit `hit` of path `pathId`.
    void waiveRequested(std::size_t pathId, std::size_t hit);
    /// The user asked to waive hit `hit`'s rule on every crossing the timing
    /// exception of path `pathId` covers.
    void waiveExceptionRequested(std::size_t pathId, std::size_t hit);

private:
    void applyFilter();
    void applyFilterSelecting(const QModelIndex& selected, bool selectFirst);
    void updateSelection();
    void showRule(std::size_t pathId, std::size_t hit);
#if defined(__APPLE__)
    void updateReportRuleControls();
#endif

    std::shared_ptr<const engine::AnalysisResult> result_;
    bool waiverEditingAllowed_ = true;
    QComboBox* ruleFilter_;
    QComboBox* severityFilter_;
    QComboBox* statusFilter_;
    QComboBox* clockFilter_;
    QComboBox* waiverFilter_;
    QComboBox* exceptionFilter_;
    QPushButton* waiveButton_;
    QPushButton* waiveExceptionButton_;
#if defined(__APPLE__)
    struct ReportRuleReview {
        QString rule;
        std::optional<std::pair<std::size_t, std::size_t>> previousHit;
    };
    std::optional<ReportRuleReview> reportRuleReview_;
    QLabel* reportRuleLabel_;
    QPushButton* backToRuleFilters_;
#endif
    QLabel* countLabel_;
    detail::HitModel* model_;
    detail::HitFilter* filter_;
    QTableView* table_;
    QTextBrowser* ruleInfo_;
};

/// Output Ports: outputs driven asynchronously to the clock their
/// set_output_delay names (rule CDC-OUTPUT-CLOCK), one row per constraint and
/// driver clock, waived ones with their waiver; double-click opens the
/// set_output_delay command.
class OutputPortView final : public QWidget {
    Q_OBJECT

public:
    explicit OutputPortView(QWidget* parent = nullptr);

    void clear();
    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    void setWaiverEditingAllowed(bool allowed);
    void showUnwaived();
#if defined(__APPLE__)
    /// Temporarily reviews the output rows selected by a Strict CDC finding.
    void reviewReportOutputs(engine::AcceptanceFinding::OutputMatcher matches);
#endif

    [[nodiscard]] QTableView* table() const { return table_; }
    [[nodiscard]] QComboBox* waiverFilter() const { return waiverFilter_; }
    /// Records in the table (all of them, filtered or not).
    [[nodiscard]] int rowCount() const;
    [[nodiscard]] int visibleRows() const;
    [[nodiscard]] QTextBrowser* details() const { return details_; }
    /// Index (in CdcResult::outputs) of the selected record, if any.
    [[nodiscard]] std::optional<std::size_t> currentOutput() const;
    /// "Waive...": enabled for a selected record that no waiver covers.
    [[nodiscard]] QPushButton* waiveButton() const { return waiveButton_; }

signals:
    void locationActivated(const QString& file, int line);
    /// The user asked to waive output crossing `index` (CdcResult::outputs).
    void waiveRequested(std::size_t index);
#if defined(__APPLE__)
    void reviewTimedOutputCoverage();
#endif

private:
    void applyFilter();
    void applyFilterSelecting(const QModelIndex& selected, bool selectFirst);
    void showDetails();
    void updateSelection();
    void updateWaiverAction();
#if defined(__APPLE__)
    void updateReportOutputControls();
#endif

    std::shared_ptr<const engine::AnalysisResult> result_;
    bool waiverEditingAllowed_ = true;
    QComboBox* waiverFilter_;
    QPushButton* waiveButton_;
#if defined(__APPLE__)
    struct ReportOutputReview {
        engine::AcceptanceFinding::OutputMatcher matches;
        std::optional<std::size_t> previousOutput;
    };
    std::optional<ReportOutputReview> reportOutputReview_;
    QLabel* reportOutputLabel_;
    QPushButton* backToOutputFilters_;
    QPushButton* timedOutputCoverage_ = nullptr;
#endif
    QLabel* countLabel_;
    QTableView* table_;
    detail::OutputModel* model_;
    detail::OutputFilter* filter_;
    QTextBrowser* details_;
};

/// Clock-domain coverage for dependencies skipped by the CDC analyzer.
class SkippedConnectionView final : public QWidget {
    Q_OBJECT

public:
    enum class Scope { All, Source, Destination, TimedOutput, UnknownModule, BlackBoxOutput };

    explicit SkippedConnectionView(QWidget* parent = nullptr);
    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    void setScope(Scope scope);
#if defined(__APPLE__)
    void setResult(std::shared_ptr<const engine::AnalysisResult> result, const ClockView& clocks);
    void showBlackBoxClockScope(BlackBoxClockScope scope, const BlackBoxSkipRows& rows);
    [[nodiscard]] bool selectBlackBoxSource(const clock::BlackBoxClockSource& source);
    [[nodiscard]] bool reviewingBlackBoxOutputs() const;
    void setClockReturnAvailable(bool available);
#endif
    void showIncompleteBlackBoxEvidence();
    [[nodiscard]] std::size_t blackBoxConnectionCount() const;
    [[nodiscard]] std::size_t incompleteBlackBoxEvidenceCount() const;
    [[nodiscard]] QTableView* table() const { return table_; }

signals:
    void locationActivated(const QString& file, int line);
#if defined(__APPLE__)
    void clockActivated(clock::ClockId clock);
    void clockReturnRequested();
#endif

private:
#if defined(__APPLE__)
    void locateConnectionClock(const QModelIndex& index);
    void updateClockLocation();
    [[nodiscard]] QModelIndex sourceIndex(const QModelIndex& index) const;
    void clearSearch();
    void updateSearchView(const QModelIndex& previous);
#endif
    void showScope(Scope scope, int driverChoice, int evidenceChoice = 0);
    void refreshScope();

    QComboBox* scope_;
    QWidget* driverFilter_;
    QComboBox* driver_;
    QComboBox* driverEvidence_;
    QWidget* familyScope_;
    QLabel* familyLabel_;
    QPushButton* reviewInstance_;
#if defined(__APPLE__)
    QPushButton* locateClock_ = nullptr;
    QPushButton* returnClock_ = nullptr;
    QLineEdit* search_ = nullptr;
    detail::SkippedConnectionFilter* searchProxy_ = nullptr;
    QString scopeCountText_;
    QPlainTextEdit* explanation_ = nullptr;
#endif
    QLabel* count_;
    QLabel* driverHint_;
    detail::SkippedConnectionModel* model_;
    QTableView* table_;
    std::vector<int> boundaryDriverChoices_;
    std::optional<BlackBoxClockScope> blackBoxClockScope_;
};

/// Waivers: every waiver of the project with its selectors, reason, use
/// count and state (active, unused, expired); Edit... and Remove change its
/// waiver file; double-click opens the waiver in its file.
class WaiverView final : public QWidget {
    Q_OBJECT

public:
    explicit WaiverView(QWidget* parent = nullptr);

    void clear();
    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    void setWaiverEditingAllowed(bool allowed);

    [[nodiscard]] QTableView* table() const { return table_; }
    [[nodiscard]] QComboBox* stateFilter() const { return stateFilter_; }
    [[nodiscard]] QPushButton* editButton() const { return editButton_; }
    [[nodiscard]] QPushButton* removeButton() const { return removeButton_; }
    [[nodiscard]] int rowCount() const;
    [[nodiscard]] int visibleRows() const;
    /// Id of the selected waiver ("" if none).
    [[nodiscard]] QString currentId() const;
    /// Selects the row of waiver `id`; false if it is not in the table.
    bool selectWaiver(const QString& id);
    /// "active", "unused", "expiring" (used, expires within the warning
    /// period) or "expired".
    [[nodiscard]] static QString stateOf(const cdc::WaiverRecord& w);

signals:
    void locationActivated(const QString& file, int line);
    void editRequested(const QString& id);
    void removeRequested(const QString& id);

private:
    void applyFilter();
    void applyFilterSelecting(const QModelIndex& selected, bool selectFirst);
    void updateActions();

    bool waiverEditingAllowed_ = true;
    QComboBox* stateFilter_;
    QPushButton* editButton_;
    QPushButton* removeButton_;
    QLabel* countLabel_;
    QTableView* table_;
    detail::WaiverModel* model_;
    detail::WaiverFilter* filter_;
};

} // namespace opencdc::gui
