#include "gui/CdcViews.h"

#include "engine/Report.h"
#if defined(__APPLE__)
#include "gui/ClockView.h"

#include <QMenu>
#include <QPersistentModelIndex>
#include <QPlainTextEdit>
#endif
#include "gui/ColumnSizing.h"

#include "rules/RuleEngine.h"
#include "rules/Waiver.h"

#include <QByteArray>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStringListModel>
#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <set>
#include <span>
#include <unordered_map>

namespace opencdc::gui {

namespace {

constexpr int kIdRole = Qt::UserRole;       ///< path id
constexpr int kSortRole = Qt::UserRole + 2;  ///< numbers sort as numbers
constexpr int kSkippedClockColumn = 6;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}
QString qs(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
QString esc(const std::string& s) {
    return qs(s).toHtmlEscaped();
}

QColor statusColor(cdc::AnalysisStatus s) {
    switch (s) {
        case cdc::AnalysisStatus::Safe: return QColor(200, 235, 200);
        case cdc::AnalysisStatus::NeedsReview: return QColor(255, 235, 160);
        case cdc::AnalysisStatus::PotentialRisk: return QColor(255, 210, 160);
        case cdc::AnalysisStatus::Violation: return QColor(255, 180, 180);
    }
    return {};
}

QComboBox* combo(QWidget* parent, const QString& all) {
    auto* c = new QComboBox(parent);
    c->addItem(all, QString());
    c->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    return c;
}

/// Plain clock name without the "(negedge)" suffix.
std::string_view baseClock(std::string_view name) {
    return name.substr(0, name.find(" ("));
}

bool clockAccepts(std::string_view filter, const cdc::CdcPath& path) {
    return filter.empty() || baseClock(path.srcClockName) == filter || baseClock(path.dstClockName) == filter;
}

bool matchesClockPair(const detail::PathClockPair& pair, const cdc::CdcPath& path) {
    return std::visit([&](const auto& group) { return group.matches(path); }, pair);
}

bool hasClock(const clock::ClockModel* model, clock::ClockId id) {
    return model && id.valid() && id.index() < model->clocks.size();
}


QString locText(const SourceLocation& l) {
    return qs(toString(l));
}

QString timingExceptionText(const cdc::CdcPath& path) {
#if defined(__APPLE__)
    if (path.combinedTimingExceptionCoverage)
        return QCoreApplication::translate("CdcViews", "Combined coverage");
#endif
    return qs(engine::shortException(path));
}

#if defined(__APPLE__)
QString timingExceptionHtml(const cdc::CdcPath& path) {
    const auto [first, second] = path.timingExceptionClauses();
    auto text = qs(first).toHtmlEscaped();
    if (!second.empty())
        text += QStringLiteral("<br/>") + qs(second).toHtmlEscaped();
    return text;
}

QString timingExceptionToolTip(const cdc::CdcPath& path) {
    if (path.combinedTimingExceptionCoverage)
        return QCoreApplication::translate("CdcViews", "Different timing exceptions jointly cover the analyzed dependencies.");
    return path.timingException.empty() ? QString() : QStringLiteral("<qt>%1</qt>").arg(timingExceptionHtml(path));
}

std::string_view instancePath(const engine::AnalysisResult& result, std::size_t node) {
    if (!result.design || node >= result.cdc->nodes.size())
        return {};
    const auto id = result.cdc->nodes[node].first.inst;
    return id.valid() && id.index() < result.design->instances.size()
               ? std::string_view(result.design->instance(id).hierPath)
               : std::string_view{};
}
#endif

} // namespace

// ============================================================================
// Table models (one row per path / per rule hit; nothing is copied)
// ============================================================================

namespace detail {

bool exceptionAccepts(const QString& filter, const cdc::CdcPath& p) {
    if (filter.isEmpty())
        return true;
#if defined(__APPLE__)
    if (filter == QLatin1String("pending"))
        return p.unresolvedEndpointException.has_value();
    const bool covered = p.hasConfirmedTimingExceptionCoverage();
#else
    const bool covered = !p.timingException.empty();
#endif
    if (filter == QLatin1String("covered"))
        return covered;
    if (filter == QLatin1String("uncovered"))
        return !covered;
    return true;
}

void addExceptionItems(QComboBox* c) {
#if defined(__APPLE__)
    c->addItem(QCoreApplication::translate("CdcViews", "Confirmed exception coverage"), QStringLiteral("covered"));
    c->addItem(QCoreApplication::translate("CdcViews", "No confirmed exception coverage"), QStringLiteral("uncovered"));
    c->addItem(QCoreApplication::translate("CdcViews", "Unresolved endpoint exception"), QStringLiteral("pending"));
    c->setToolTip(QCoreApplication::translate(
        "CdcViews", "Review crossings with confirmed timing exception coverage or an unresolved endpoint exception."));
#else
    c->addItem(QCoreApplication::translate("CdcViews", "Covered by a timing exception"), QStringLiteral("covered"));
    c->addItem(QCoreApplication::translate("CdcViews", "Not covered by a timing exception"), QStringLiteral("uncovered"));
    c->setToolTip(QCoreApplication::translate(
        "CdcViews", "Crossings that a set_false_path / set_max_delay of the constraints covers: declared quasi-static "
                    "by the designer, still checked"));
#endif
}

/// Re-runs a proxy's row filter (the API changed in Qt 6.10).
template <typename Proxy>
void refilter(Proxy* proxy) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    proxy->beginFilterChange();
    proxy->endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    proxy->invalidateRowsFilter();
#endif
}

class PathModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;

    void setResult(std::shared_ptr<const engine::AnalysisResult> r, std::span<const std::size_t> focused = {}) {
        beginResetModel();
        result_ = std::move(r);
        focused_.assign(focused.begin(), focused.end());
        sortKeys_ = std::vector<std::optional<QString>>{};
        sortColumn_ = -1;
        endResetModel();
    }

    bool setFocusedPaths(std::span<const std::size_t> paths) {
        if (std::ranges::equal(focused_, paths))
            return false;
        beginResetModel();
        focused_.assign(paths.begin(), paths.end());
        endResetModel();
        return true;
    }

    [[nodiscard]] bool hasFocusedPaths() const { return !focused_.empty(); }

    [[nodiscard]] QModelIndex indexForPath(std::size_t id) const {
        if (!hasFocusedPaths())
            return index(static_cast<int>(id), 0);
        const auto found = std::ranges::lower_bound(focused_, id);
        return found != focused_.end() && *found == id ? index(static_cast<int>(found - focused_.begin()), 0)
                                                       : QModelIndex{};
    }

    [[nodiscard]] const cdc::CdcPath& path(int row) const { return result_->cdc->paths[pathIndex(row)]; }

    [[nodiscard]] const cdc::ObservedOutput* output(const cdc::CdcPath& path) const {
        return result_->cdc->observedOutputFor(path);
    }

    [[nodiscard]] int totalPaths() const {
        return result_ && result_->cdc ? static_cast<int>(result_->cdc->paths.size()) : 0;
    }

    [[nodiscard]] bool touchesInstance(const cdc::CdcPath& path, ir::InstanceId scope) const {
        const auto& design = *result_->design;
        const auto& nodes = result_->cdc->nodes;
        const auto belongs = [&](std::size_t endpoint) {
            for (auto instance = nodes.at(endpoint).first.inst; instance.valid();
                 instance = design.instance(instance).parent) {
                if (instance == scope)
                    return true;
            }
            return false;
        };
        return belongs(path.srcNode) || belongs(path.dstRegister) ||
               std::ranges::any_of(path.groupMemberNodes, belongs);
    }

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override {
        if (parent.isValid())
            return 0;
        return hasFocusedPaths() ? static_cast<int>(focused_.size()) : totalPaths();
    }
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 13; }

    [[nodiscard]] QVariant headerData(int section, Qt::Orientation o, int role) const override {
        static const QStringList kHeaders{CdcPathView::tr("#"),           CdcPathView::tr("Review status"),
                                          CdcPathView::tr("Source clock"), CdcPathView::tr("Dest. clock"),
                                          CdcPathView::tr("Source"),       CdcPathView::tr("Destination"),
                                          CdcPathView::tr("Crossing signal"), CdcPathView::tr("Width"),
                                          CdcPathView::tr("Pin"),          CdcPathView::tr("Synchronizer"),
                                          CdcPathView::tr("Sync status"),  CdcPathView::tr("Rules"),
                                          CdcPathView::tr("Timing exception")};
        if (o == Qt::Horizontal && role == Qt::DisplayRole && section >= 0 && section < kHeaders.size())
            return kHeaders[section];
        return {};
    }

    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount())
            return {};
        const auto source = pathIndex(index.row());
        const auto& p = result_->cdc->paths[source];
        switch (role) {
            case Qt::ToolTipRole:
                if (index.column() == 1) {
                    const auto reasons = engine::pathReviewReasons(*result_->cdc, p);
                    if (!reasons.empty()) {
                        QStringList lines;
                        for (const auto& reason : reasons)
                            lines.push_back(qs(reason));
                        lines.push_back(qs(engine::ruleCheckSummary(p)));
                        return QStringLiteral("<qt>%1</qt>").arg(lines.join(QLatin1Char('\n')).toHtmlEscaped()
                            .replace(QLatin1Char('\n'), QStringLiteral("<br>")));
                    }
                }
#if defined(__APPLE__)
                if (index.column() == 12)
                    return timingExceptionToolTip(p);
#endif
                [[fallthrough]];
            case Qt::DisplayRole: return text(p, index.column());
            case kIdRole: return static_cast<qulonglong>(p.id);
            case kSortRole: return sortValue(p, source, index.column());
            case Qt::BackgroundRole:
                return index.column() == 1 ? QVariant(statusColor(p.reviewStatus())) : QVariant();
            case Qt::ForegroundRole:
                return index.column() == 1 ? QVariant(QColor(20, 20, 20)) : QVariant();
            default: return {};
        }
    }

private:
    [[nodiscard]] std::size_t pathIndex(int row) const {
        const auto index = static_cast<std::size_t>(row);
        return hasFocusedPaths() ? focused_[index] : index;
    }

    QVariant sortValue(const cdc::CdcPath& path, std::size_t source, int column) const {
        if (column != sortColumn_) {
            sortKeys_.clear();
            sortColumn_ = column;
        }
        if (column == 0)
            return static_cast<qulonglong>(path.id);
        if (column == 7)
            return path.width;
        if (column < 2 || column > 6)
            return text(path, column);

        // Qt compares each row repeatedly. Decode the immutable names once for
        // the current column and let Qt apply its existing ordering to them.
        if (sortKeys_.empty())
            sortKeys_.resize(static_cast<std::size_t>(totalPaths()));
        auto& key = sortKeys_[source];
        if (!key)
            key = text(path, column);
        return *key;
    }

    static QString text(const cdc::CdcPath& p, int column) {
        switch (column) {
            case 0: return QString::number(p.id);
            case 1: return qs(cdc::toString(p.reviewStatus()));
            case 2: return qs(p.srcClockName);
            case 3: return qs(p.dstClockName);
            case 4: return qs(p.srcName);
            case 5: return qs(p.dstName);
            case 6: return qs(p.crossingSignal);
            case 7: return QString::number(p.width);
            case 8: return qs(cdc::toString(p.pin));
            case 9: return qs(cdc::toString(p.syncType));
            case 10: return qs(cdc::toString(p.syncStatus));
            case 11: {
                QStringList rules;
                for (const auto& h : p.hits)
                    rules << qs(h.ruleId);
                return rules.join(QLatin1String(", "));
            }
            case 12: return timingExceptionText(p);
            default: return {};
        }
    }

    std::shared_ptr<const engine::AnalysisResult> result_;
    std::vector<std::size_t> focused_;
    mutable std::vector<std::optional<QString>> sortKeys_;
    mutable int sortColumn_ = -1;
};

class PathFilter final : public QSortFilterProxyModel {
public:
    explicit PathFilter(PathModel* model, QObject* parent) : QSortFilterProxyModel(parent), model_(model) {
        setSourceModel(model);
        setSortRole(kSortRole);
    }
    void set(QString clock, QString status, QString sync, QString text, QString exception,
             engine::AcceptanceFinding::PathMatcher blocker, ir::InstanceId instance,
             const std::optional<PathClockPair>& clockPair, std::span<const std::size_t> focusedPaths) {
        clock_ = clock.toStdString();
        status_ = status.toStdString();
        sync_ = sync.toStdString();
        text_ = std::move(text);
        extraMatches_.clear();
        asciiText_.clear();
        if (!text_.isEmpty() && std::ranges::all_of(text_, [](QChar c) { return c.unicode() < 0x80; }))
            asciiText_ = text_.toLatin1();
        exception_ = std::move(exception);
        blocker_ = blocker;
        instance_ = instance;
        clockPair_ = clockPair;
        // A source reset applies the new filters against the selected rows only.
        if (!model_->setFocusedPaths(focusedPaths) && !model_->hasFocusedPaths())
            refilter(this);
    }
    friend void refilter<PathFilter>(PathFilter*);

    // A wide fanout can be shared by many visible paths. Search it once per
    // filter change and keep the first matching declaration for the details.
    [[nodiscard]] const cdc::OutputEndpoint* extraMatch(const cdc::ObservedOutput& output) const {
        const auto* ports = output.additionalOutputs.get();
        if (!ports || text_.isEmpty() || blocker_ || clockPair_ || model_->hasFocusedPaths())
            return nullptr;
        const auto [it, inserted] = extraMatches_.try_emplace(ports, nullptr);
        if (inserted) {
            for (const auto& port : *ports) {
                if (containsText(port.name)) {
                    it->second = &port;
                    break;
                }
            }
        }
        return it->second;
    }

protected:
    [[nodiscard]] bool filterAcceptsRow(int row, const QModelIndex&) const override {
        if (model_->hasFocusedPaths())
            return true;
        const auto& p = model_->path(row);
        if (blocker_)
            return blocker_(p);
        if (clockPair_)
            return matchesClockPair(*clockPair_, p);
        if (!clockAccepts(clock_, p))
            return false;
        if (!status_.empty() && cdc::toString(p.reviewStatus()) != status_)
            return false;
        if (!sync_.empty() && cdc::toString(p.syncType) != sync_)
            return false;
        if (!exceptionAccepts(exception_, p))
            return false;
        if (instance_.valid() && !model_->touchesInstance(p, instance_))
            return false;
        if (text_.isEmpty() || containsText(p.srcName) || containsText(p.dstName) || containsText(p.crossingSignal))
            return true;
        const auto* output = model_->output(p);
        return output && (containsText(output->name) ||
                          std::ranges::any_of(output->otherOutputs, [&](const auto& port) {
                              return containsText(port.name);
                          }) || extraMatch(*output));
    }

private:
    [[nodiscard]] bool containsText(std::string_view value) const {
        if (!asciiText_.isEmpty() && std::ranges::all_of(value, [](unsigned char c) { return c < 0x80; })) {
            const QLatin1StringView name(value.data(), static_cast<qsizetype>(value.size()));
            return name.contains(QLatin1StringView(asciiText_), Qt::CaseInsensitive);
        }
        return qs(value).contains(text_, Qt::CaseInsensitive);
    }

    PathModel* model_;
    std::string clock_, status_, sync_;
    QString text_, exception_;
    QByteArray asciiText_;
    mutable std::unordered_map<const std::vector<cdc::OutputEndpoint>*, const cdc::OutputEndpoint*> extraMatches_;
    engine::AcceptanceFinding::PathMatcher blocker_ = nullptr;
    ir::InstanceId instance_;
    std::optional<PathClockPair> clockPair_;
};

enum class DriverEvidenceFilter { All, Complete, Incomplete };

class SkippedConnectionModel final : public QAbstractTableModel {
public:
    using Scope = SkippedConnectionView::Scope;
    using QAbstractTableModel::QAbstractTableModel;

    void setResult(std::shared_ptr<const engine::AnalysisResult> result) {
        beginResetModel();
        result_ = std::move(result);
        scope_ = Scope::All;
        driver_.reset();
        clockScopedRows_.reset();
        evidenceFilter_ = DriverEvidenceFilter::All;
        beforeEvidenceFilter_ = 0;
        incompleteBlackBoxEvidenceCount_ = 0;
        blackBoxRows_ = {};
        filteredBlackBoxRows_ = {};
        if (result_ && result_->cdc) {
            const auto& cdc = *result_->cdc;
            const auto collect = [this, &cdc](const auto& rows, auto& indices) {
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    const auto& row = rows[i];
                    if (cdc.nodes.at(row.source).kind == cdc::SourceKind::BlackBox) {
                        indices.push_back(i);
                        incompleteBlackBoxEvidenceCount_ += !cdc::hasCompleteBlackBoxDriverEvidence(row.blackBoxDrivers);
                    }
                }
            };
            collect(cdc.skippedFromUnclockedSources, blackBoxRows_.storage);
            collect(cdc.skippedToTimedOutputs, blackBoxRows_.outputs);
        }
        endResetModel();
    }

    [[nodiscard]] std::size_t blackBoxConnectionCount() const {
        return blackBoxRows_.count();
    }

    [[nodiscard]] std::size_t incompleteBlackBoxEvidenceCount() const { return incompleteBlackBoxEvidenceCount_; }

    [[nodiscard]] const clock::ClockModel* clockModel() const {
        return result_ ? result_->clocks.get() : nullptr;
    }

    [[nodiscard]] std::span<const cdc::UncheckedModuleConnection> unknownModuleBoundaries() const {
        if (result_ && result_->cdc)
            return result_->cdc->uncheckedModuleConnections;
        return {};
    }

#if defined(__APPLE__)
    [[nodiscard]] std::optional<std::size_t> uniqueBlackBoxBoundary(std::string_view instance, std::string_view module,
                                                                    const SourceLocation* location = nullptr) const {
        const auto rows = unknownModuleBoundaries();
        const auto matches = [&](const auto& row) {
            return row.instance == instance && row.module == module && (!location || row.location == *location);
        };
        const auto first = std::ranges::find_if(rows, matches);
        if (first == rows.end() || std::ranges::any_of(first + 1, rows.end(), [&](const auto& row) {
                return matches(row) && row.driver != first->driver;
            }))
            return std::nullopt;
        return static_cast<std::size_t>(first - rows.begin());
    }
#endif

    void setScope(Scope scope, std::optional<cdc::BlackBoxDriver> driver, DriverEvidenceFilter evidence) {
        if (scope == scope_ && driver == driver_ && evidence == evidenceFilter_ && !clockScopedRows_)
            return;
        beginResetModel();
        scope_ = scope;
        driver_ = driver;
        clockScopedRows_.reset();
        evidenceFilter_ = evidence;
        filterBlackBoxRows();
        endResetModel();
    }

    void showBlackBoxClockRows(const BlackBoxSkipRows& rows, DriverEvidenceFilter evidence) {
        beginResetModel();
        scope_ = Scope::BlackBoxOutput;
        driver_.reset();
        clockScopedRows_ = rows;
        evidenceFilter_ = evidence;
        filterBlackBoxRows();
        endResetModel();
    }

    void setClockEvidenceFilter(DriverEvidenceFilter evidence) {
        if (evidence == evidenceFilter_)
            return;
        beginResetModel();
        evidenceFilter_ = evidence;
        filterBlackBoxRows();
        endResetModel();
    }

    [[nodiscard]] std::size_t beforeEvidenceFilter() const { return beforeEvidenceFilter_; }

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override {
        if (parent.isValid() || !result_ || !result_->cdc)
            return 0;
        if (scope_ == Scope::UnknownModule)
            return static_cast<int>(unknownModuleBoundaries().size());
        return static_cast<int>(sourceRows() + destinationRows() + outputRows());
    }

    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override {
        if (parent.isValid())
            return 0;
        if (scope_ == Scope::UnknownModule)
            return 5;
        if (outputRows() != 0)
            return 9;
        return result_ && result_->cdc && (sourceRows() != 0 || destinationRows() != 0) ? 7 : 6;
    }

    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        static const QStringList moduleHeaders{SkippedConnectionView::tr("Instance"), SkippedConnectionView::tr("Module"),
                                               SkippedConnectionView::tr("Port"), SkippedConnectionView::tr("Connected signal"),
                                               SkippedConnectionView::tr("Location")};
        if (scope_ == Scope::UnknownModule && orientation == Qt::Horizontal && role == Qt::DisplayRole &&
            section >= 0 && section < moduleHeaders.size())
            return moduleHeaders[section];
        static const QStringList headers{SkippedConnectionView::tr("Source"), SkippedConnectionView::tr("Source kind"),
                                         SkippedConnectionView::tr("Destination"), SkippedConnectionView::tr("Input"),
                                         SkippedConnectionView::tr("Missing clock domain"),
                                         SkippedConnectionView::tr("Destination kind"),
                                         SkippedConnectionView::tr("Capture / reference clock"),
                                         SkippedConnectionView::tr("Constraint location"),
                                         SkippedConnectionView::tr("Unverified checks")};
        if (scope_ == Scope::BlackBoxOutput && orientation == Qt::Horizontal && role == Qt::DisplayRole && section == 1)
            return SkippedConnectionView::tr("Driving black box");
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole && section >= 0 && section < headers.size())
            return headers[section];
        return {};
    }

    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount())
            return {};
        if (scope_ == Scope::UnknownModule) {
            const auto& entry = result_->cdc->uncheckedModuleConnections.at(static_cast<std::size_t>(index.row()));
            if (role == Qt::ToolTipRole)
                return SkippedConnectionView::tr("Internal paths and crossings through this black box were not checked.");
            if (role != Qt::DisplayRole)
                return {};
            switch (index.column()) {
                case 0: return qs(entry.instance);
                case 1: return qs(entry.module);
                case 2: return qs(entry.port);
                case 3: return entry.signal.empty() ? SkippedConnectionView::tr("No connected design signal")
                                                    : qs(entry.signal);
                case 4: return qs(toString(entry.location));
                default: return {};
            }
        }
        if (scope_ == Scope::BlackBoxOutput && index.column() == 1 &&
            (role == Qt::DisplayRole || role == Qt::ToolTipRole))
            return blackBoxDriverLabels(index.row());
        if (role == Qt::ToolTipRole && (index.column() == 0 || index.column() == 2 || index.column() == 7))
            return qs(toString(location(index)));
        if (role != Qt::DisplayRole)
            return {};
        const auto& nodes = result_->cdc->nodes;
        if (const auto* output = outputRow(index.row())) {
            const auto& source = nodes.at(output->source);
            switch (index.column()) {
                case 0: return qs(source.name);
                case 1: return qs(cdc::toString(source.kind));
                case 2: return qs(output->port);
                case 4: return qs(cdc::toString(cdc::MissingClock::Source));
                case 5: return SkippedConnectionView::tr("output port");
                case kSkippedClockColumn:
                    return SkippedConnectionView::tr("%1 (%2)").arg(qs(output->clock), qs(output->edgeName()));
                case 7: return qs(toString(output->constraintLocation));
                case 8: return qs(output->checksName());
                default: return {};
            }
        }
        const auto& entry = row(index.row());
        switch (index.column()) {
            case 0: return qs(cdc::skippedSourceName(result_->view.get(), nodes.at(entry.source), entry));
            case 1: return qs(cdc::toString(nodes.at(entry.source).kind));
            case 2: return qs(nodes.at(entry.destination).name);
            case 3: return qs(entry.pinName());
            case 4: return qs(cdc::toString(entry.missingClock));
            case 5: return qs(cdc::toString(nodes.at(entry.destination).kind));
            case kSkippedClockColumn:
                if (const auto* capture = registerCapture(entry))
                    return qs(cdc::skippedCaptureClocks(*result_->clocks, *capture));
                return {};
            default: return {};
        }
    }

#if defined(__APPLE__)
    [[nodiscard]] QString explanation(const QModelIndex& index) const {
        if (!index.isValid() || index.row() >= rowCount())
            return {};
        if (scope_ == Scope::UnknownModule) {
            const auto& entry = unknownModuleBoundaries()[static_cast<std::size_t>(index.row())];
            return SkippedConnectionView::tr("%1 (%2): internal paths and crossings through this black box were not checked.")
                .arg(qs(entry.instance), qs(entry.module));
        }
        const auto& nodes = result_->cdc->nodes;
        if (const auto* output = outputRow(index.row()))
            return SkippedConnectionView::tr("Not checked: %1\nUnverified output checks: %2")
                .arg(qs(cdc::skippedClockReason(clockModel(), nodes.at(output->source), nullptr, cdc::MissingClock::Source)),
                     qs(output->checksName()));
        const auto& entry = row(index.row());
        return SkippedConnectionView::tr("Not checked: %1").arg(qs(cdc::skippedClockReason(
            clockModel(), nodes.at(entry.source), &nodes.at(entry.destination), entry.missingClock)));
    }

    [[nodiscard]] std::vector<clock::ClockId> clocksAt(const QModelIndex& index) const {
        const auto* model = clockModel();
        if (!index.isValid() || index.row() >= rowCount() || !model || scope_ == Scope::UnknownModule)
            return {};
        if (const auto* output = outputRow(index.row())) {
            if (const auto clock = cdc::skippedOutputReferenceClock(model, *output))
                return {*clock};
            return {};
        }
        std::vector<clock::ClockId> clocks;
        if (const auto* capture = registerCapture(row(index.row())))
            for (const auto& edge : capture->clocks)
                if (hasClock(model, edge.clock) && std::ranges::find(clocks, edge.clock) == clocks.end())
                    clocks.push_back(edge.clock);
        return clocks;
    }
#endif

    [[nodiscard]] const SourceLocation& location(const QModelIndex& index) const {
        if (scope_ == Scope::UnknownModule)
            return result_->cdc->uncheckedModuleConnections.at(static_cast<std::size_t>(index.row())).location;
        if (scope_ == Scope::BlackBoxOutput && index.column() == 1) {
            const auto& evidence = driverEvidence(index.row());
            if (result_->view && evidence && evidence->complete && evidence->drivers.size() == 1)
                return cdc::blackBoxDriverInfo(*result_->view, evidence->drivers.front()).location;
            static const SourceLocation noUniqueLocation;
            return noUniqueLocation;
        }
        if (const auto* output = outputRow(index.row())) {
            if (index.column() == 7)
                return output->constraintLocation;
            if (index.column() >= 2)
                return output->portLocation;
            return result_->cdc->nodes.at(output->source).loc;
        }
        const auto& entry = row(index.row());
        return result_->cdc->nodes.at(index.column() < 2 ? entry.source : entry.destination).loc;
    }

private:
    [[nodiscard]] const clock::RegisterClocking* registerCapture(const cdc::SkippedConnection& entry) const {
        const auto& nodes = result_->cdc->nodes;
        return cdc::skippedRegisterCapture(result_->clocks.get(), nodes.at(entry.source).kind,
                                           nodes.at(entry.destination), entry);
    }

    [[nodiscard]] const BlackBoxSkipRows& scopedBlackBoxRows() const {
        return clockScopedRows_ ? *clockScopedRows_ : blackBoxRows_;
    }

    [[nodiscard]] const BlackBoxSkipRows& displayedBlackBoxRows() const {
        return driver_ || evidenceFilter_ != DriverEvidenceFilter::All ? filteredBlackBoxRows_ : scopedBlackBoxRows();
    }

    void filterBlackBoxRows() {
        filteredBlackBoxRows_.storage.clear();
        filteredBlackBoxRows_.outputs.clear();
        beforeEvidenceFilter_ = 0;
        if (scope_ != Scope::BlackBoxOutput || !result_ || !result_->cdc)
            return;
        const auto& candidates = scopedBlackBoxRows();
        if (!driver_ && evidenceFilter_ == DriverEvidenceFilter::All) {
            beforeEvidenceFilter_ = candidates.count();
            return;
        }
        const auto filter = [this](const auto& rows, const auto& indices, auto& selected) {
            for (const auto index : indices) {
                const auto& evidence = rows[index].blackBoxDrivers;
                if (driver_ && (!evidence || std::ranges::find(evidence->drivers, *driver_) == evidence->drivers.end()))
                    continue;
                ++beforeEvidenceFilter_;
                const bool complete = cdc::hasCompleteBlackBoxDriverEvidence(evidence);
                if (evidenceFilter_ == DriverEvidenceFilter::All ||
                    complete == (evidenceFilter_ == DriverEvidenceFilter::Complete))
                    selected.push_back(index);
            }
        };
        filter(result_->cdc->skippedFromUnclockedSources, candidates.storage, filteredBlackBoxRows_.storage);
        filter(result_->cdc->skippedToTimedOutputs, candidates.outputs, filteredBlackBoxRows_.outputs);
    }

    [[nodiscard]] const std::optional<cdc::BlackBoxDriverEvidence>& driverEvidence(int index) const {
        const auto* output = outputRow(index);
        return output ? output->blackBoxDrivers : row(index).blackBoxDrivers;
    }

    [[nodiscard]] QString blackBoxDriverLabels(int index) const {
        const auto& evidence = driverEvidence(index);
        if (!result_->view || !evidence || evidence->drivers.empty())
            return SkippedConnectionView::tr("Driver could not be determined");
        QStringList names;
        for (const auto& driver : evidence->drivers) {
            const auto info = cdc::blackBoxDriverInfo(*result_->view, driver);
            names << SkippedConnectionView::tr("%1 (%2)").arg(qs(info.instance), qs(info.module));
        }
        if (!evidence->complete)
            names << SkippedConnectionView::tr("Driver evidence incomplete");
        return names.join(QStringLiteral(" · "));
    }

    [[nodiscard]] std::size_t sourceRows() const {
        if (scope_ == Scope::BlackBoxOutput)
            return displayedBlackBoxRows().storage.size();
        return scope_ == Scope::All || scope_ == Scope::Source ? result_->cdc->skippedFromUnclockedSources.size() : 0;
    }

    [[nodiscard]] std::size_t destinationRows() const {
        return scope_ == Scope::All || scope_ == Scope::Destination ? result_->cdc->skippedToUnclockedDestinations.size() : 0;
    }

    [[nodiscard]] std::size_t outputRows() const {
        if (!result_ || !result_->cdc)
            return 0;
        if (scope_ == Scope::BlackBoxOutput)
            return displayedBlackBoxRows().outputs.size();
        return scope_ == Scope::All || scope_ == Scope::TimedOutput ? result_->cdc->skippedToTimedOutputs.size() : 0;
    }

    [[nodiscard]] const cdc::SkippedOutputConnection* outputRow(int i) const {
        const auto index = static_cast<std::size_t>(i);
        const auto storage = sourceRows() + destinationRows();
        if (index < storage)
            return nullptr;
        const auto output = index - storage;
        return &result_->cdc->skippedToTimedOutputs.at(scope_ == Scope::BlackBoxOutput
                                                         ? displayedBlackBoxRows().outputs.at(output) : output);
    }

    [[nodiscard]] const cdc::SkippedConnection& row(int i) const {
        const auto n = static_cast<std::size_t>(i);
        const auto& c = *result_->cdc;
        const auto sourceCount = sourceRows();
        if (n < sourceCount)
            return c.skippedFromUnclockedSources.at(scope_ == Scope::BlackBoxOutput
                                                      ? displayedBlackBoxRows().storage.at(n) : n);
        return c.skippedToUnclockedDestinations.at(n - sourceCount);
    }

    std::shared_ptr<const engine::AnalysisResult> result_;
    BlackBoxSkipRows blackBoxRows_;
    BlackBoxSkipRows filteredBlackBoxRows_;
    std::optional<BlackBoxSkipRows> clockScopedRows_;
    std::optional<cdc::BlackBoxDriver> driver_;
    DriverEvidenceFilter evidenceFilter_ = DriverEvidenceFilter::All;
    std::size_t beforeEvidenceFilter_ = 0;
    std::size_t incompleteBlackBoxEvidenceCount_ = 0;
    Scope scope_ = Scope::All;
};

#if defined(__APPLE__)
/// Literal matching avoids the regular-expression engine for every displayed cell.
class SkippedConnectionFilter final : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    void setQuery(const QString& query) {
        if (query_ == query)
            return;
        query_ = query;
        // Rebuild the row map once. Incremental insertion of many interleaved matches
        // becomes expensive when switching from a sparse result to all rows.
        invalidate();
    }
private:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
        if (query_.isEmpty())
            return true;
        const auto* model = sourceModel();
        for (int column = 0; column < model->columnCount(parent); ++column)
            if (model->data(model->index(row, column, parent), Qt::DisplayRole)
                    .toString().contains(query_, Qt::CaseInsensitive))
                return true;
        return false;
    }
    QString query_;
};
#endif

class HitModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    struct Row {
        std::size_t path;
        std::size_t hit;
    };

    void setResult(std::shared_ptr<const engine::AnalysisResult> r) {
        beginResetModel();
        result_ = std::move(r);
        rows_.clear();
        if (result_ && result_->cdc)
            for (const auto& p : result_->cdc->paths)
                for (std::size_t k = 0; k < p.hits.size(); ++k)
                    rows_.push_back({p.id, k});
        endResetModel();
    }
    [[nodiscard]] const Row& row(int r) const { return rows_[static_cast<std::size_t>(r)]; }
    [[nodiscard]] const cdc::CdcPath& path(int r) const { return result_->cdc->paths[row(r).path]; }
    [[nodiscard]] const cdc::RuleHit& hit(int r) const { return path(r).hits[row(r).hit]; }

#if defined(__APPLE__)
    [[nodiscard]] QModelIndex indexForHit(std::pair<std::size_t, std::size_t> hit) const {
        const auto key = [](const Row& row) { return std::pair{row.path, row.hit}; };
        const auto row = std::ranges::lower_bound(rows_, hit, {}, key);
        return row != rows_.end() && key(*row) == hit
                   ? index(static_cast<int>(row - rows_.begin()), 0) : QModelIndex{};
    }
#endif

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(rows_.size());
    }
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 10; }

    [[nodiscard]] QVariant headerData(int section, Qt::Orientation o, int role) const override {
        static const QStringList kHeaders{ViolationView::tr("Rule"),         ViolationView::tr("Severity"),
                                          ViolationView::tr("Status"),       ViolationView::tr("Message"),
                                          ViolationView::tr("Source clock"), ViolationView::tr("Dest. clock"),
                                          ViolationView::tr("Destination"),  ViolationView::tr("Location"),
                                          ViolationView::tr("Waiver"),       ViolationView::tr("Timing exception")};
        if (o == Qt::Horizontal && role == Qt::DisplayRole && section >= 0 && section < kHeaders.size())
            return kHeaders[section];
        return {};
    }

    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount())
            return {};
        const auto& p = path(index.row());
        const auto& h = hit(index.row());
        switch (role) {
            case Qt::ToolTipRole:
#if defined(__APPLE__)
                if (index.column() == 9)
                    return timingExceptionToolTip(p);
#endif
                [[fallthrough]];
            case Qt::DisplayRole:
            case kSortRole: return text(p, h, index.column());
            case kIdRole: return static_cast<qulonglong>(p.id);
            case Qt::BackgroundRole:
                return index.column() == 2 && h.waiver.empty() ? QVariant(statusColor(h.status)) : QVariant();
            case Qt::ForegroundRole:
                if (index.column() != 2)
                    return {};
                return h.waiver.empty() ? QColor(20, 20, 20) : QColor(0x70, 0x70, 0x70);
            default: return {};
        }
    }

private:
    static QString text(const cdc::CdcPath& p, const cdc::RuleHit& h, int column) {
        switch (column) {
            case 0: return qs(h.ruleId);
            case 1: return qs(toString(h.severity));
            case 2:
                return h.waiver.empty() ? qs(cdc::toString(h.status))
                                        : ViolationView::tr("waived (%1)").arg(qs(cdc::toString(h.status)));
            case 3: return qs(h.message);
            case 4: return qs(p.srcClockName);
            case 5: return qs(p.dstClockName);
            case 6: return qs(p.dstName);
            case 7: return locText(p.dstLoc);
            case 8: return qs(h.waiver);
            case 9: return timingExceptionText(p);
            default: return {};
        }
    }

    std::shared_ptr<const engine::AnalysisResult> result_;
    std::vector<Row> rows_;
};

class HitFilter final : public QSortFilterProxyModel {
public:
    explicit HitFilter(HitModel* model, QObject* parent) : QSortFilterProxyModel(parent), model_(model) {
        setSourceModel(model);
        setSortRole(kSortRole);
    }
    void set(QString rule, QString severity, QString status, QString clock, QString waiver, QString exception) {
        rule_ = rule.toStdString();
        severity_ = severity.toStdString();
        status_ = status.toStdString();
        clock_ = clock.toStdString();
        waiver_ = waiver.toStdString();
        exception_ = std::move(exception);
        refilter(this);
    }
    friend void refilter<HitFilter>(HitFilter*);

protected:
    [[nodiscard]] bool filterAcceptsRow(int row, const QModelIndex&) const override {
        const auto& p = model_->path(row);
        const auto& h = model_->hit(row);
        if (waiver_ == "open" && !h.waiver.empty())
            return false;
        if (waiver_ == "waived" && h.waiver.empty())
            return false;
        if (!exceptionAccepts(exception_, p))
            return false;
        return (rule_.empty() || h.ruleId == rule_) &&
               (severity_.empty() || toString(h.severity) == severity_) &&
               (status_.empty() || cdc::toString(h.status) == status_) && clockAccepts(clock_, p);
    }

private:
    HitModel* model_;
    std::string rule_, severity_, status_, clock_, waiver_;
    QString exception_;
};

} // namespace detail

namespace {

void setupTable(QTableView* t) {
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(t->fontMetrics().height() + 6); // uniform rows: no per-row sizing
    t->horizontalHeader()->setResizeContentsPrecision(500);                    // sample rows when fitting columns
}

#if defined(__APPLE__)
template <class T, class Predicate>
std::optional<std::size_t> uniqueMatchingRow(const std::vector<T>& rows, const Predicate& matches) {
    const auto first = std::ranges::find_if(rows, matches);
    if (first == rows.end() || std::find_if(std::next(first), rows.end(), matches) != rows.end())
        return std::nullopt;
    return static_cast<std::size_t>(first - rows.begin());
}

template <class Crossing>
std::optional<std::size_t> restoreVerifiedCrossing(const std::vector<Crossing>& before,
                                                   const std::vector<Crossing>& after, std::size_t selected) {
    if (selected >= before.size())
        return std::nullopt;
    const auto& previous = before[selected];
    if (!previous.fingerprintVerified || previous.fingerprint.empty())
        return std::nullopt;
    const auto matches = [&](const Crossing& crossing) {
        return crossing.fingerprintVerified && crossing.fingerprint == previous.fingerprint;
    };
    if (uniqueMatchingRow(before, matches) != selected)
        return std::nullopt;
    return uniqueMatchingRow(after, matches);
}

std::optional<std::size_t> restoreSelectedPath(const engine::AnalysisResult* before, const engine::AnalysisResult* after,
                                               std::optional<std::size_t> selected) {
    if (!selected || !before || !before->cdc || !after || !after->cdc)
        return std::nullopt;
    return restoreVerifiedCrossing(before->cdc->paths, after->cdc->paths, *selected);
}

std::optional<std::pair<std::size_t, std::size_t>>
restoreSelectedRuleHit(const engine::AnalysisResult* before, const engine::AnalysisResult* after,
                       std::optional<std::pair<std::size_t, std::size_t>> selected) {
    if (!selected)
        return std::nullopt;
    const auto nextPath = restoreSelectedPath(before, after, selected->first);
    if (!nextPath)
        return std::nullopt;
    const auto& previous = before->cdc->paths[selected->first].hits;
    if (selected->second >= previous.size())
        return std::nullopt;
    const auto matches = [&](const cdc::RuleHit& hit) { return hit.ruleId == previous[selected->second].ruleId; };
    if (uniqueMatchingRow(previous, matches) != selected->second)
        return std::nullopt;
    if (const auto hit = uniqueMatchingRow(after->cdc->paths[*nextPath].hits, matches))
        return std::pair{*nextPath, *hit};
    return std::nullopt;
}
#endif

} // namespace

// ============================================================================
// CdcPathView
// ============================================================================

CdcPathView::CdcPathView(QWidget* parent)
    : QWidget(parent), clockFilter_(combo(this, tr("All clocks"))), statusFilter_(combo(this, tr("All statuses"))),
      syncFilter_(combo(this, tr("All synchronizers"))), exceptionFilter_(combo(this, tr("With or without timing exception"))),
      textFilter_(new QLineEdit(this)), clearBlocker_(new QPushButton(tr("Clear blocker filter"), this)),
      clearInstance_(new QPushButton(tr("Clear instance filter"), this)),
      clearClockPair_(new QPushButton(tr("Clear clock pair filter"), this)), scopeLabel_(new QLabel(this)),
#if defined(__APPLE__)
      restorePathFilters_(new QPushButton(tr("Back to filtered paths"), this)),
#endif
      countLabel_(new QLabel(this)),
      model_(new detail::PathModel(this)), filter_(new detail::PathFilter(model_, this)), table_(new QTableView(this)),
      details_(new QTextBrowser(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    auto* bar = new QHBoxLayout();
    textFilter_->setPlaceholderText(tr("Find register, signal or output"));
    textFilter_->setObjectName(QStringLiteral("cdcPathSearch"));
    textFilter_->setAccessibleName(tr("Filter CDC paths by register, signal or output"));
    textFilter_->setClearButtonEnabled(true);
    textFilter_->setToolTip(tr("Search names without case sensitivity. Includes all output bits fed by the earliest "
                               "observed register bit, including outputs omitted from the diagram."));
    clockFilter_->setObjectName(QStringLiteral("pathClockFilter"));
    for (const auto s : {cdc::AnalysisStatus::Violation, cdc::AnalysisStatus::NeedsReview,
                         cdc::AnalysisStatus::PotentialRisk, cdc::AnalysisStatus::Safe})
        statusFilter_->addItem(qs(cdc::toString(s)), qs(cdc::toString(s)));
    for (const auto s : {cdc::SyncType::None, cdc::SyncType::SingleFlop, cdc::SyncType::TwoFlop, cdc::SyncType::ThreeFlop,
                         cdc::SyncType::MultiFlop, cdc::SyncType::QualifiedData, cdc::SyncType::Toggle,
                         cdc::SyncType::Gray, cdc::SyncType::Handshake, cdc::SyncType::AsyncFifo,
                         cdc::SyncType::ResetSync})
        syncFilter_->addItem(qs(cdc::toString(s)), qs(cdc::toString(s)));
    bar->addWidget(clockFilter_);
    bar->addWidget(statusFilter_);
    bar->addWidget(syncFilter_);
    detail::addExceptionItems(exceptionFilter_);
    bar->addWidget(exceptionFilter_);
    bar->addWidget(textFilter_, 1);
    clearBlocker_->setObjectName(QStringLiteral("clearPathBlocker"));
    clearInstance_->setObjectName(QStringLiteral("clearPathInstance"));
    bar->addWidget(clearBlocker_);
    bar->addWidget(clearInstance_);
    clearClockPair_->setObjectName(QStringLiteral("clearClockPairFilter"));
    scopeLabel_->setObjectName(QStringLiteral("pathReviewScope"));
    scopeLabel_->setTextFormat(Qt::PlainText);
    scopeLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(scopeLabel_, 1);
    bar->addWidget(clearClockPair_);
#if defined(__APPLE__)
    restorePathFilters_->setObjectName(QStringLiteral("restorePathFilters"));
    bar->addWidget(restorePathFilters_);
#endif
    bar->addWidget(countLabel_);
    layout->addLayout(bar);

    auto* split = new QSplitter(Qt::Horizontal, this);
    table_->setModel(filter_);
    setupTable(table_);
    table_->setSortingEnabled(true);
    table_->sortByColumn(0, Qt::AscendingOrder);
    makeResizable(table_->horizontalHeader());
    split->addWidget(table_);
    details_->setOpenLinks(false);
    split->addWidget(details_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    layout->addWidget(split, 1);

    connect(clockFilter_, &QComboBox::currentIndexChanged, this, &CdcPathView::applyFilter);
    connect(statusFilter_, &QComboBox::currentIndexChanged, this, &CdcPathView::applyFilter);
    connect(syncFilter_, &QComboBox::currentIndexChanged, this, &CdcPathView::applyFilter);
    connect(exceptionFilter_, &QComboBox::currentIndexChanged, this, &CdcPathView::applyFilter);
    connect(textFilter_, &QLineEdit::textChanged, this, &CdcPathView::applyFilter);
    connect(clearBlocker_, &QPushButton::clicked, this, [this] { setBlockerFilter(nullptr); });
    connect(clearClockPair_, &QPushButton::clicked, this, [this] { setBlockerFilter(nullptr); });
    connect(clearInstance_, &QPushButton::clicked, this, [this] { setInstanceFilter({}); });
#if defined(__APPLE__)
    connect(restorePathFilters_, &QPushButton::clicked, this, [this] {
        if (!focusedPaths_)
            return;
        const auto previous = focusedPaths_->previous;
        focusedPaths_.reset();
        updateFilterControls();
        applyFilterSelecting(previous);
    });
#endif
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& current) {
                if (current.isValid())
                    showDetails(current.data(kIdRole).toULongLong());
            });
    connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        if (!result_ || !result_->cdc || !index.isValid())
            return;
        const auto id = index.data(kIdRole).toULongLong();
        const auto& p = result_->cdc->paths.at(id);
        const int column = index.column();
        const auto& loc = (column == 2 || column == 4) ? p.srcLoc : p.dstLoc;
        if (!loc.file.empty())
            emit locationActivated(qs(loc.file), static_cast<int>(loc.line));
    });
    connect(details_, &QTextBrowser::anchorClicked, this, [this](const QUrl& url) {
        bool ok = false;
        if (url.scheme() == QStringLiteral("path")) {
            const auto id = url.path().toULongLong(&ok);
            if (ok)
                showPath(id);
            return;
        }
#if defined(__APPLE__)
        if (url.scheme() == QStringLiteral("opencdc-clock")) {
            openClockEvidence(url);
            return;
        }
        if (url.scheme() == QStringLiteral("structure")) {
            const auto index = url.path().toULongLong(&ok);
            if (ok && current_ && result_ && result_->cdc && *current_ < result_->cdc->paths.size() &&
                index < result_->cdc->structures.size() && result_->cdc->paths[*current_].structure == index) {
                showStructure(static_cast<std::size_t>(index));
                table_->setFocus(Qt::OtherFocusReason);
            }
            return;
        }
        if (url.scheme() == QStringLiteral("instance")) {
            if (!current_ || !result_ || !result_->cdc || *current_ >= result_->cdc->paths.size())
                return;
            const auto& path = result_->cdc->paths[*current_];
            if (url.path() == QStringLiteral("destinations"))
                chooseDestinationInstance(path);
            else if (url.path() == QStringLiteral("source") || url.path() == QStringLiteral("destination")) {
                const auto owner = instancePath(*result_, url.path() == QStringLiteral("source")
                                                              ? path.srcNode : path.dstRegister);
                if (!owner.empty())
                    emit instanceActivated(qs(owner));
            }
            return;
        }
#endif
        if (url.scheme() != QStringLiteral("loc"))
            return;
        const int line = url.path().toInt(&ok);
        const auto file = url.fragment(QUrl::FullyDecoded);
        if (ok && line >= 0 && !file.isEmpty())
            emit locationActivated(file, line);
    });
    clear();
}

void CdcPathView::clear() {
    result_.reset();
    current_.reset();
    model_->setResult(nullptr);
    details_->setHtml(tr("<p>No CDC analysis result.</p>"));
    countLabel_->clear();
    instanceFilter_ = {};
    setBlockerFilter(nullptr);
    clockFilter_->blockSignals(true);
    while (clockFilter_->count() > 1)
        clockFilter_->removeItem(1);
    clockFilter_->blockSignals(false);
}

void CdcPathView::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
#if defined(__APPLE__)
    // Project activation clears this view before a new project's first result.
    // A retained result belongs to the same loaded project.
    const auto clock = clockFilter_->currentData();
    const auto* before = result_ ? result_->clocks.get() : nullptr;
    const auto* after = result ? result->clocks.get() : nullptr;
    auto pair = clockPairFilter_;
    if (pair) {
        if (auto* domains = std::get_if<engine::ClockDomainPair>(&*pair)) {
            domains->launch = correspondingClock(before, after, domains->launch);
            domains->capture = correspondingClock(before, after, domains->capture);
            if (!domains->launch.valid() || !domains->capture.valid())
                pair.reset();
        }
    }
    const auto previousSelection = focusedPaths_ ? focusedPaths_->previous : current_;
    const auto preferred = restoreSelectedPath(result_.get(), result.get(), previousSelection);
    const auto priorBlocker = reviewingClockFindings() ? blockerMatcher_ : nullptr;
    std::optional<FocusedPaths> retained;
    auto selection = preferred;
    if (reviewingClockFindings() && result && result->cdc) {
        if (const auto review = correspondingClockReview(before, after, *focusedPaths_->review)) {
            const auto* flow = std::get_if<ClockFlowScope>(&*review);
            auto paths = flow ? clockFlowPaths(*result, *flow) : clockTreePaths(*result, std::get<ClockTreeScope>(*review));
            if (!paths.empty()) {
                std::ranges::sort(paths);
                const auto names = clockReviewNames(after);
                auto label = flow ? clockFlowLabel(*flow, names) : clockTreeLabel(std::get<ClockTreeScope>(*review), names);
                retained = FocusedPaths{std::move(paths), preferred, {}, std::move(label), review};
                selection = restoreSelectedPath(result_.get(), result.get(), current_);
            }
        }
    }
    std::optional<ir::InstanceId> instance;
    if (instanceFilter_.valid() && result_ && result_->design && result && result->design) {
        const auto& previous = result_->design->instance(instanceFilter_);
        instance = result->design->findInstance(previous.hierPath);
    }
#endif
    clear();
    result_ = std::move(result);
    if (!result_ || !result_->cdc) {
        details_->setHtml(tr("<p>CDC analysis did not run (see Messages).</p>"));
        return;
    }
    if (result_->clocks) {
        clockFilter_->blockSignals(true);
        for (const auto& c : result_->clocks->clocks)
            clockFilter_->addItem(qs(c.name), qs(c.name));
#if defined(__APPLE__)
        if (const auto index = clockFilter_->findData(clock); index > 0)
            clockFilter_->setCurrentIndex(index);
#endif
        clockFilter_->blockSignals(false);
    }
#if defined(__APPLE__)
    instanceFilter_ = instance.value_or(ir::InstanceId{});
    blockerMatcher_ = priorBlocker;
    if (pair && std::ranges::any_of(result_->cdc->paths, [&](const auto& path) { return matchesClockPair(*pair, path); }))
        clockPairFilter_ = pair;
    focusedPaths_ = std::move(retained);
    updateFilterControls();
#endif
    std::span<const std::size_t> focused;
#if defined(__APPLE__)
    if (focusedPaths_)
        focused = focusedPaths_->ids;
#endif
    model_->setResult(result_, focused);
    fitColumns(table_, 500);
    for (int c : {4, 5, 6})
        table_->setColumnWidth(c, std::min(table_->columnWidth(c), 260));
#if defined(__APPLE__)
    applyFilterSelecting(selection);
#else
    applyFilter();
#endif
}

void CdcPathView::setTextFilter(const QString& text) {
    const QSignalBlocker blocker(textFilter_);
    textFilter_->setText(text);
#if defined(__APPLE__)
    if (focusedPaths_) {
        setBlockerFilter(nullptr);
        return;
    }
#endif
    if (blockerMatcher_ || clockPairFilter_)
        setBlockerFilter(nullptr);
    else
        applyFilter();
}

void CdcPathView::setInstanceFilter(ir::InstanceId instance) {
    if (instance.valid()) {
        if (!result_ || !result_->design || instance.index() >= result_->design->instances.size())
            return;
        const QSignalBlocker blocker(textFilter_);
        textFilter_->clear();
    }
    instanceFilter_ = instance;
    setBlockerFilter(nullptr);
}

void CdcPathView::setBlockerFilter(engine::AcceptanceFinding::PathMatcher matches) {
    blockerMatcher_ = matches;
    clockPairFilter_.reset();
#if defined(__APPLE__)
    focusedPaths_.reset();
#endif
    updateFilterControls();
    applyFilter();
}

void CdcPathView::setClockPairFilter(const engine::ClockPairSummary& pair) {
    setPathClockPair(pair);
}

#if defined(__APPLE__)
void CdcPathView::setClockDomainPairFilter(const engine::ClockDomainPair& pair) {
    if (!result_ || !result_->clocks || !pair.launch.valid() || !pair.capture.valid() ||
        std::max(pair.launch.index(), pair.capture.index()) >= result_->clocks->clocks.size())
        return;
    setPathClockPair(pair);
}
#endif

void CdcPathView::setPathClockPair(detail::PathClockPair pair) {
#if defined(__APPLE__)
    focusedPaths_.reset();
#endif
    blockerMatcher_ = nullptr;
    clockPairFilter_ = std::move(pair);
    updateFilterControls();
    applyFilter();
}

void CdcPathView::updateFilterControls() {
#if defined(__APPLE__)
    const bool focused = focusedPaths_.has_value();
    restorePathFilters_->setVisible(focused);
#else
    constexpr bool focused = false;
#endif
    const bool pairActive = !focused && clockPairFilter_.has_value();
    const bool blockerActive = !focused && blockerMatcher_ != nullptr;
    const bool manual = !focused && !blockerActive && !pairActive;
    for (QWidget* control : std::initializer_list<QWidget*>{clockFilter_, statusFilter_, syncFilter_, exceptionFilter_, textFilter_})
        control->setVisible(manual);
    clearBlocker_->setVisible(blockerActive);
    const bool instanceActive = manual && instanceFilter_.valid();
    if (instanceActive)
        clearInstance_->setToolTip(tr("Paths with an endpoint inside %1")
                                       .arg(qs(result_->design->instance(instanceFilter_).hierPath)));
    clearInstance_->setVisible(instanceActive);
    QString label;
    if (pairActive) {
        if (const auto* group = std::get_if<engine::ClockPairSummary>(&*clockPairFilter_)) {
            label = tr("%1 → %2 (%3)").arg(qs(group->srcClock), qs(group->dstClock), qs(group->relation));
        }
        else {
            const auto& pair = std::get<engine::ClockDomainPair>(*clockPairFilter_);
            const auto& clocks = *result_->clocks;
            label = tr("%1 → %2").arg(qs(clocks.clock(pair.launch).name), qs(clocks.clock(pair.capture).name));
        }
    }
#if defined(__APPLE__)
    else if (focused) {
        label = focusedPaths_->scope;
    }
#endif
    scopeLabel_->setText(label);
    scopeLabel_->setToolTip(label.isEmpty() ? QString{} : QStringLiteral("<qt>%1</qt>").arg(label.toHtmlEscaped()));
    scopeLabel_->setVisible(!label.isEmpty());
    clearClockPair_->setVisible(pairActive);
}

int CdcPathView::rowCount() const {
    return model_->totalPaths();
}

int CdcPathView::visibleRows() const {
    return filter_->rowCount();
}

void CdcPathView::applyFilter() {
    applyFilterSelecting(current_);
}

void CdcPathView::applyFilterSelecting(std::optional<std::size_t> preferred) {
    const auto previous = current_;
    std::span<const std::size_t> focused;
#if defined(__APPLE__)
    if (focusedPaths_)
        focused = focusedPaths_->ids;
#endif
    {
        // The proxy can change its current row during refiltering. Publish only the final selection.
        const QSignalBlocker blocker(table_->selectionModel());
        filter_->set(clockFilter_->currentData().toString(), statusFilter_->currentData().toString(),
                     syncFilter_->currentData().toString(), textFilter_->text().trimmed(),
                     exceptionFilter_->currentData().toString(), blockerMatcher_, instanceFilter_, clockPairFilter_, focused);
    }
    if (!result_ || !result_->cdc)
        return;
    countLabel_->setText(tr("%1 of %2 paths").arg(filter_->rowCount()).arg(model_->totalPaths()));
    auto index = preferred ? filter_->mapFromSource(model_->indexForPath(*preferred)) : QModelIndex{};
    if (!index.isValid())
        index = filter_->index(0, 0);
    selectVisiblePath(index);
    if (current_ && current_ == previous) {
        // A different output bit can match without changing the selected path.
        const auto* output = model_->output(result_->cdc->paths[*current_]);
        if (output && output->additionalOutputs)
            renderDetails(*current_);
    }
    if (index.isValid() && current_ != previous)
        table_->scrollTo(index);
}

void CdcPathView::selectVisiblePath(const QModelIndex& index) {
    table_->setCurrentIndex(index);
    if (index.isValid()) {
        const auto id = index.data(kIdRole).toULongLong();
        if (current_ != id)
            showDetails(id);
        return;
    }
    const bool hadPath = current_.has_value();
    current_.reset();
    details_->setHtml(model_->totalPaths() == 0 ? tr("<p><b>No clock domain crossings were found.</b></p>")
                                             : tr("<p>No paths match the filter.</p>"));
    if (hadPath)
        emit pathSelectionCleared();
}

void CdcPathView::showPath(std::size_t id) {
    if (result_ && result_->cdc && id < result_->cdc->paths.size()) {
        auto index = filter_->mapFromSource(model_->indexForPath(id));
#if defined(__APPLE__)
        if (!index.isValid()) {
            focusPaths({id});
            return;
        }
#else
        if (!index.isValid() && (blockerMatcher_ || clockPairFilter_)) {
            setBlockerFilter(nullptr);
            index = filter_->mapFromSource(model_->index(static_cast<int>(id), 0));
        }
        if (!index.isValid()) { // hidden by a filter: show everything
            instanceFilter_ = {};
            clearInstance_->hide();
            for (auto* c : {clockFilter_, statusFilter_, syncFilter_, exceptionFilter_}) {
                c->blockSignals(true);
                c->setCurrentIndex(0);
                c->blockSignals(false);
            }
            textFilter_->blockSignals(true);
            textFilter_->clear();
            textFilter_->blockSignals(false);
            applyFilter();
            index = filter_->mapFromSource(model_->index(static_cast<int>(id), 0));
        }
#endif
        if (index.isValid()) {
            selectVisiblePath(index);
            table_->scrollTo(index);
        }
    }
}

#if defined(__APPLE__)
void CdcPathView::clearPathSelection() {
    selectVisiblePath({});
    details_->setHtml(tr("<p>Select a CDC path to review it.</p>"));
}

void CdcPathView::showStructure(std::size_t index) {
    if (!result_ || !result_->cdc || index >= result_->cdc->structures.size())
        return;
    const auto& structure = result_->cdc->structures[index];
    if (!structure.paths.empty() && (!focusedPaths_ || focusedPaths_->structure != structure.id))
        focusPaths(structure.paths, structure.id, tr("Synchronizer S%1").arg(structure.id));
}

void CdcPathView::showClockFindings(const QString& scope, const std::vector<std::size_t>& paths,
                                   const ClockReviewScope& review) {
    if (result_ && result_->cdc && !paths.empty() && std::ranges::all_of(paths, [&](std::size_t id) {
            return id < result_->cdc->paths.size() && result_->cdc->paths[id].reviewStatus() != cdc::AnalysisStatus::Safe;
        }))
        focusPaths(paths, {}, scope, review);
}

void CdcPathView::focusPaths(std::vector<std::size_t> ids, std::optional<std::size_t> structure, QString scope,
                            std::optional<ClockReviewScope> review) {
    const auto previous = focusedPaths_ ? focusedPaths_->previous : current_;
    if (!std::ranges::is_sorted(ids))
        std::ranges::sort(ids);
    ids.erase(std::ranges::unique(ids).begin(), ids.end());
    focusedPaths_ = FocusedPaths{std::move(ids), previous, structure, std::move(scope), std::move(review)};
    updateFilterControls();
    applyFilter();
}

void CdcPathView::chooseDestinationInstance(const cdc::CdcPath& path) {
    const auto snapshot = result_;
    const auto selected = current_;
    std::set<std::string_view> instances;
    const auto add = [&](std::size_t node) {
        const auto owner = instancePath(*snapshot, node);
        if (!owner.empty())
            instances.insert(owner);
    };
    add(path.dstRegister);
    for (const auto node : path.groupMemberNodes)
        add(node);
    if (instances.size() < 2)
        return;
    QStringList names;
    names.reserve(static_cast<qsizetype>(instances.size()));
    for (const auto owner : instances)
        names.append(qs(owner));

    QDialog chooser(this);
    chooser.setObjectName(QStringLiteral("pathDestinationInstances"));
    chooser.setWindowTitle(tr("Destination Instances"));
    chooser.resize(540, 360);
    auto* layout = new QVBoxLayout(&chooser);
    auto* input = new QLineEdit(&chooser);
    input->setPlaceholderText(tr("Filter by instance name"));
    input->setAccessibleName(tr("Filter by instance name"));
    layout->addWidget(input);
    auto* list = new QListView(&chooser);
    list->setUniformItemSizes(true);
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    auto* filter = new QSortFilterProxyModel(list);
    filter->setSourceModel(new QStringListModel(names, filter));
    filter->setFilterCaseSensitivity(Qt::CaseInsensitive);
    list->setModel(filter);
    layout->addWidget(list);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, &chooser);
    auto* open = buttons->button(QDialogButtonBox::Open);
    open->setText(tr("Show Instance"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &chooser, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &chooser, &QDialog::reject);
    connect(list, &QListView::doubleClicked, &chooser, &QDialog::accept);
    connect(list->selectionModel(), &QItemSelectionModel::currentChanged, open,
            [open](const QModelIndex& index) { open->setEnabled(index.isValid()); });
    connect(input, &QLineEdit::textChanged, &chooser, [list, filter, open](const QString& text) {
        filter->setFilterFixedString(text);
        const auto first = filter->index(0, 0);
        list->setCurrentIndex(first);
        open->setEnabled(first.isValid());
    });
    list->setCurrentIndex(filter->index(0, 0));
    input->setFocus();
    if (chooser.exec() == QDialog::Accepted && result_ == snapshot && current_ == selected) {
        const auto name = list->currentIndex().data().toString();
        if (!name.isEmpty())
            emit instanceActivated(name);
    }
}
#endif

#if defined(__APPLE__)
void CdcPathView::openClockEvidence(const QUrl& url) {
    bool ok = false;
    const auto revision = url.path().toULongLong(&ok);
    if (!ok || revision != clockEvidenceRevision_ || !current_ || !result_ || !result_->cdc ||
        *current_ >= result_->cdc->paths.size())
        return;
    const auto& path = result_->cdc->paths[*current_];
    const auto* model = result_->clocks.get();
    const bool launch = !path.srcUnclocked && hasClock(model, path.srcClock.clock);
    const bool capture = hasClock(model, path.dstClock.clock);
    const auto target = url.fragment();
    if (target == QStringLiteral("launch") && launch)
        emit clockActivated(path.srcClock.clock);
    else if (target == QStringLiteral("capture") && capture)
        emit clockActivated(path.dstClock.clock);
    else if (target == QStringLiteral("relation") && launch && capture)
        emit clockRelationActivated({path.srcClock.clock, path.dstClock.clock});
    else if (target == QStringLiteral("flow")) {
        if (const auto status = clockFlowFindingStatus(path))
            emit clockFlowActivated({clockFlowKey(path, model), *status});
    }
}
#endif

void CdcPathView::showDetails(std::size_t id) {
    if (!result_ || !result_->cdc || id >= result_->cdc->paths.size())
        return;
    current_ = id;
    emit pathSelected(id);
    renderDetails(id);
}

void CdcPathView::renderDetails(std::size_t id) {
#if defined(__APPLE__)
    ++clockEvidenceRevision_;
#endif
    const auto& p = result_->cdc->paths[id];
    auto locLink = [](const SourceLocation& l) -> QString {
        if (l.file.empty())
            return {};
        QUrl url;
        url.setScheme(QStringLiteral("loc"));
        url.setPath(QString::number(l.line));
        url.setFragment(qs(l.file), QUrl::DecodedMode);
        return QStringLiteral(" <a href=\"%1\">%2</a>")
            .arg(url.toString(QUrl::FullyEncoded).toHtmlEscaped(), locText(l).toHtmlEscaped());
    };
    QString h = QStringLiteral("<h3>Path #%1 &mdash; <span style='background:%2'>&nbsp;%3&nbsp;</span></h3>")
                    .arg(p.id)
                    .arg(statusColor(p.reviewStatus()).name(), qs(cdc::toString(p.reviewStatus())));
    const auto reasons = engine::pathReviewReasons(*result_->cdc, p);
    for (const auto& reason : reasons)
        h += QStringLiteral("<p style='background:#ffeba0;color:#141414'>%1</p>").arg(qs(reason).toHtmlEscaped());
    if (!reasons.empty())
        h += QStringLiteral("<p><b>%1</b> %2</p>").arg(tr("Rule checks:").toHtmlEscaped(), qs(engine::ruleCheckSummary(p)).toHtmlEscaped());
    QString relReason;
    const auto* model = result_->clocks.get();
    const bool launch = !p.srcUnclocked && hasClock(model, p.srcClock.clock);
    const bool capture = hasClock(model, p.dstClock.clock);
    if (p.srcUnclocked)
        relReason = tr("the source is an input without clock domain: asynchronous to every clock");
    else if (launch && capture)
        relReason = qs(model->reason(p.srcClock.clock, p.dstClock.clock));
    h += "<table cellspacing='0' cellpadding='2'>";
    auto row = [&](const QString& k, const QString& v) { h += "<tr><td><b>" + k + "</b></td><td>" + v + "</td></tr>"; };
    const auto boundaryRows = [&](const cdc::ChainRecognitionLimit* limit, const QString& kind) {
        if (!limit)
            return;
        const auto stage = [&](const std::string& name, const SourceLocation& location) {
            return esc(name) + (!location.file.empty() && location.line > 0
                ? locLink(location) : tr(" (source location unavailable)").toHtmlEscaped());
        };
        row(tr("%1: last checked stage").arg(kind).toHtmlEscaped(), stage(limit->lastStage, limit->lastLocation));
        row(tr("%1: first unchecked stage").arg(kind).toHtmlEscaped(), stage(limit->nextStage, limit->nextLocation));
    };
    boundaryRows(result_->cdc->dataRecognitionLimitFor(p), tr("Data chain"));
    boundaryRows(result_->cdc->resetRecognitionLimitFor(p), tr("Reset chain"));
    if (p.syncStages)
        row(tr("Synchronizer"), qs(cdc::toString(p.syncType)) + tr(", %1 stage(s)").arg(p.syncStages));
    if (const auto* output = result_->cdc->observedOutputFor(p)) {
        const auto endpoint = [&](const auto& port) {
            return esc(port.name) + QStringLiteral(" · ") +
                   qs(cdc::outputConnectionLabel(port.connection)).toHtmlEscaped() + locLink(port.loc);
        };
        if (const auto* match = filter_->extraMatch(*output))
            row(tr("First matching output outside diagram"), endpoint(*match));
        row(tr("Earliest observed output"), endpoint(*output));
        row(tr("Output sampling"), esc(engine::outputSamplingSummary(*output, p, result_->project.options.minSyncStages)));
        const auto& stage = output->stages.back();
        row(tr("Observed register"), esc(stage.name) +
            (stage.node < result_->cdc->nodes.size() ? locLink(result_->cdc->nodes[stage.node].loc) : QString{}));
        if (!output->otherOutputs.empty()) {
            QStringList ports;
            for (const auto& port : output->otherOutputs)
                ports << endpoint(port);
            if (output->outputsOmitted)
                ports << tr("<b>More output bits omitted.</b>");
            row(tr("Other outputs from this register bit"), ports.join(QStringLiteral("<br>")));
        }
        row(tr("Output evidence scope"), tr("One earliest register bit is shown. External interface timing is not verified."));
    }
    auto launchText = esc(p.srcClockName);
    auto captureText = esc(p.dstClockName);
#if defined(__APPLE__)
    const auto clockLink = [revision = clockEvidenceRevision_](const QString& target, const QString& text,
                                                               const QString& description) {
        return QStringLiteral("<a href=\"opencdc-clock:%1#%2\" title=\"%3\">%4</a>")
            .arg(revision).arg(target, description.toHtmlEscaped(), text);
    };
    if (launch)
        launchText = clockLink(QStringLiteral("launch"), launchText, tr("Show launch clock in Clock Tree"));
    if (capture)
        captureText = clockLink(QStringLiteral("capture"), captureText, tr("Show capture clock in Clock Tree"));
#endif
    row(tr("Source clock"), launchText);
    row(tr("Destination clock"), captureText);
    auto relationLabel = tr("Clock relation");
    auto relation = qs(clock::toString(p.relation));
#if defined(__APPLE__)
    if (launch && capture) {
        const auto clockPair = model->relation(p.srcClock.clock, p.dstClock.clock);
        if (clockPair != p.relation) {
            row(tr("Path clock relation"), relation);
            relationLabel = tr("Clock-pair relation");
            relation = qs(clock::toString(clockPair));
        }
        relation = clockLink(QStringLiteral("relation"), relation, tr("Show this direction in Relations"));
    }
#endif
    row(relationLabel, relation + " &mdash; " + relReason.toHtmlEscaped());
#if defined(__APPLE__)
    if (clockFlowFindingStatus(p))
        row(tr("CDC direction"), clockLink(QStringLiteral("flow"), tr("Show in CDC Flows").toHtmlEscaped(),
                                           tr("Locate the direction for this path")));
#endif
    auto source = esc(p.srcName) + locLink(p.srcLoc);
    auto destination = esc(p.dstName) + locLink(p.dstLoc);
#if defined(__APPLE__)
    const auto link = [](const QString& target, const QString& text) {
        return QStringLiteral(" <a href=\"instance:%1\">%2</a>").arg(target, text.toHtmlEscaped());
    };
    if (!instancePath(*result_, p.srcNode).empty())
        source += link(QStringLiteral("source"), tr("Show in Hierarchy"));
    const auto owner = instancePath(*result_, p.dstRegister);
    if (!owner.empty())
        destination += link(QStringLiteral("destination"), tr("Show in Hierarchy"));
#endif
    row(tr("Source"), source);
    row(tr("Destination"), destination);
    row(tr("Pin"), qs(cdc::toString(p.pin)));
    row(tr("Crossing signal"), esc(p.crossingSignal));
    row(tr("Width / class"), QString::number(p.width) + " / " + qs(cdc::toString(p.cls)));
#if defined(__APPLE__)
    if (!p.timingException.empty())
        row(tr("Applied timing exceptions"), timingExceptionHtml(p));
    if (p.combinedTimingExceptionCoverage)
        row(tr("Timing exception coverage"), timingExceptionText(p));
    if (p.unresolvedEndpointException)
        row(tr("Unresolved endpoint exception"),
            tr("Coverage could not be confirmed.").toHtmlEscaped() + locLink(*p.unresolvedEndpointException));
#endif
    row(tr("Fingerprint"), qs(p.fingerprint));
    if (p.groupSize > 1) {
        QStringList m;
        for (const auto& g : p.groupMembers)
            m << esc(g);
        if (p.groupSize > p.groupMembers.size())
            m << QStringLiteral("&hellip;");
        auto group = QString::number(p.groupSize) + ": " + m.join(QLatin1String(", "));
#if defined(__APPLE__)
        if (!owner.empty() && std::ranges::any_of(p.groupMemberNodes, [&](std::size_t node) {
                const auto member = instancePath(*result_, node);
                return !member.empty() && member != owner;
            }))
            group += link(QStringLiteral("destinations"), tr("Choose destination instance…"));
#endif
        row(tr("Grouped registers"), group);
    }
    if (p.structure < result_->cdc->structures.size()) {
        const auto& st = result_->cdc->structures[p.structure];
#if defined(__APPLE__)
        constexpr std::size_t kPreviewPaths = 8;
        const auto shown = std::min(st.paths.size(), kPreviewPaths);
#else
        const auto shown = st.paths.size();
#endif
        QStringList ids;
        for (std::size_t i = 0; i < shown; ++i)
            ids << QStringLiteral("<a href=\"path:%1\">#%1</a>").arg(st.paths[i]);
        auto links = ids.join(QLatin1Char(' '));
#if defined(__APPLE__)
        if (shown < st.paths.size())
            links += QStringLiteral(" &middot; <a href=\"structure:%1\">%2</a>")
                         .arg(p.structure)
                         .arg(tr("View all %1 structure paths").arg(st.paths.size()).toHtmlEscaped());
#endif
        row(tr("Structure"), QStringLiteral("S%1 %2 '%3' &mdash; paths ").arg(st.id).arg(qs(cdc::toString(st.type)), esc(st.name)) +
                                 links);
    }
    h += "</table>";

    h += "<h4>" + tr("Path: source clock &rarr; crossing logic &rarr; destination clock") + "</h4><ol>";
    for (std::size_t i = 0; i < p.steps.size(); ++i) {
        const auto& s = p.steps[i];
        QString text = esc(s.name);
        const bool reg = s.kind == "register";
        const bool logic = s.kind.starts_with("logic:");
        if (reg)
            text = "<b>" + text + "</b>";
        if (logic)
            text = "<span style='color:#b04000'><b>" + qs(s.kind.substr(6)) + "</b> " + text + "</span>";
        QString clockTag;
        if (i == 0)
            clockTag = " <i>[" + esc(p.srcClockName) + "]</i>";
        if (i + 1 == p.steps.size())
            clockTag = " <i>[" + esc(p.dstClockName) + "]</i>";
        h += "<li>" + text + " <small>(" + qs(logic ? std::string("logic") : s.kind) + ")</small>" + clockTag +
             locLink(s.loc) + "</li>";
    }
    h += "</ol>";

    h += "<h4>" + tr("Synchronizer") + "</h4><p>" + qs(cdc::toString(p.syncType));
    if (p.syncStages > 0)
        h += tr(", %1 stage(s)").arg(p.syncStages);
    h += " &mdash; <b>" + qs(cdc::toString(p.syncStatus)) + "</b></p>";
    if (!p.syncRegisters.empty()) {
        QStringList regs;
        for (const auto& r : p.syncRegisters)
            regs << esc(r);
        h += "<p>" + tr("Registers: ") + regs.join(QLatin1String(" &rarr; ")) + "</p>";
    }
    if (const auto* control = result_->cdc->qualifierControlFor(p)) {
        h += "<h4>" + tr("Qualifier control dependencies") + "</h4>";
        h += "<p>" + tr("Register-input dependencies; protocol timing is not verified.") + "</p><ul>";
        for (const auto& dependency : control->dependencies) {
            const auto location = [&](const cdc::QualifierRegister& stage) {
                return stage.node < result_->cdc->nodes.size() ? locLink(result_->cdc->nodes[stage.node].loc) : QString{};
            };
            h += "<li>" + esc(dependency.source.name) + " [" + esc(dependency.source.clock) + "]" + location(dependency.source) +
                 " &rarr; " + esc(dependency.target.name) + "." + qs(cdc::toString(dependency.pin)) + " [" +
                 esc(dependency.target.clock) + "]" + location(dependency.target) + " &mdash; " +
                 (dependency.direct ? (dependency.inverted ? tr("inverted wire") : tr("wire"))
                              : tr("through combinational logic; other inputs omitted")) + "</li>";
        }
        h += "</ul>";
        if (!control->complete)
            h += "<p><b>" + tr("Control trace incomplete: bounded dependency examples only.") + "</b></p>";
    }
    if (!p.conditions.empty()) {
        h += "<ul>";
        for (const auto& c : p.conditions)
            h += QStringLiteral("<li><span style='color:%1'>%2</span> %3</li>")
                     .arg(c.satisfied ? "#007000" : "#c00000", c.satisfied ? "&#10004;" : "&#10008;", esc(c.text));
        h += "</ul>";
    }
    if (!p.unverified.empty()) {
        h += "<p><b>" + tr("Not verified statically:") + "</b></p><ul>";
        for (const auto& u : p.unverified)
            h += "<li>" + esc(u) + "</li>";
        h += "</ul>";
    }
    for (const auto& n : p.notes)
        h += "<p><i>" + esc(n) + "</i></p>";

    auto pathLink = [&](std::size_t other) {
        const auto& o = result_->cdc->paths.at(other);
        return QStringLiteral("<a href=\"path:%1\">#%1</a> ").arg(other) + esc(o.srcName);
    };
    if (!p.reconvergences.empty() || !p.mixedClocks.empty() || !p.splitWith.empty() || p.sourceMayPulse) {
        h += "<h4>" + tr("Advanced checks") + "</h4><ul>";
        for (const auto& rv : p.reconvergences) {
            QStringList others;
            for (const auto other : rv.paths)
                if (other < result_->cdc->paths.size())
                    others << pathLink(other);
            h += "<li>" + tr("Reconverges at <b>%1</b> (%2 register level(s) after the synchronizers) with: ")
                              .arg(esc(rv.at))
                              .arg(rv.depth) +
                 others.join(QLatin1String(", ")) + locLink(rv.loc) + "</li>";
        }
        if (!p.splitWith.empty()) {
            QStringList others;
            for (const auto other : p.splitWith)
                if (other < result_->cdc->paths.size())
                    others << pathLink(other);
            h += "<li>" + tr("Other bits of the same source synchronized separately: ") +
                 others.join(QLatin1String(", ")) +
                 (p.bitsCombined ? tr(" &mdash; read together") : tr(" &mdash; not read together")) + "</li>";
        }
        if (!p.mixedClocks.empty()) {
            QStringList c;
            for (const auto& m : p.mixedClocks)
                c << esc(m);
            h += "<li>" + tr("Logic also combines signals from: ") + c.join(QLatin1String(", ")) + "</li>";
        }
        if (p.sourceMayPulse)
            h += "<li>" + tr("Source can pulse for a single cycle (no hold path)") + "</li>";
        h += "</ul>";
    }

    h += "<h4>" + tr("Rule hits") + "</h4>";
    if (p.hits.empty()) {
        h += "<p>" + tr("None.") + "</p>";
    }
    else {
        const auto registry = rules::RuleRegistry::standard();
        for (const auto& hit : p.hits) {
            h += "<p><b>" + esc(hit.ruleId) + "</b> (" + qs(toString(hit.severity)) + ", " +
                 qs(cdc::toString(hit.status)) + "): " + esc(hit.message) + "</p>";
            if (const auto* rule = registry.find(hit.ruleId))
                h += "<p style='margin-left:16px'><i>" + tr("Fix: ") + "</i>" + esc(rule->meta().fixSuggestion) +
                     "</p>";
        }
    }
    details_->setHtml(h);
}

// ============================================================================
// ViolationView
// ============================================================================

ViolationView::ViolationView(QWidget* parent)
    : QWidget(parent), ruleFilter_(combo(this, tr("All rules"))), severityFilter_(combo(this, tr("All severities"))),
      statusFilter_(combo(this, tr("All statuses"))), clockFilter_(combo(this, tr("All clocks"))),
      waiverFilter_(combo(this, tr("Waived and not waived"))),
      exceptionFilter_(combo(this, tr("With or without timing exception"))),
      waiveButton_(new QPushButton(tr("Waive..."), this)),
      waiveExceptionButton_(new QPushButton(tr("Waive by timing exception..."), this)),
#if defined(__APPLE__)
      reportRuleLabel_(new QLabel(this)),
      backToRuleFilters_(new QPushButton(tr("Back to rule filters"), this)),
#endif
      countLabel_(new QLabel(this)), model_(new detail::HitModel(this)), filter_(new detail::HitFilter(model_, this)), table_(new QTableView(this)),
      ruleInfo_(new QTextBrowser(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    auto* bar = new QHBoxLayout();
    clockFilter_->setObjectName(QStringLiteral("violationClockFilter"));
    const auto registry = rules::RuleRegistry::standard();
    for (const auto& r : registry.rules())
        ruleFilter_->addItem(qs(r->meta().id), qs(r->meta().id));
    for (const auto s : {Severity::Error, Severity::Warning, Severity::Info})
        severityFilter_->addItem(qs(toString(s)), qs(toString(s)));
    for (const auto s : {cdc::AnalysisStatus::Violation, cdc::AnalysisStatus::NeedsReview,
                         cdc::AnalysisStatus::PotentialRisk})
        statusFilter_->addItem(qs(cdc::toString(s)), qs(cdc::toString(s)));
    bar->addWidget(ruleFilter_);
    bar->addWidget(severityFilter_);
    bar->addWidget(statusFilter_);
    bar->addWidget(clockFilter_);
    waiverFilter_->addItem(tr("Not waived"), QStringLiteral("open"));
    waiverFilter_->addItem(tr("Waived"), QStringLiteral("waived"));
    bar->addWidget(waiverFilter_);
    detail::addExceptionItems(exceptionFilter_);
    bar->addWidget(exceptionFilter_);
#if defined(__APPLE__)
    reportRuleLabel_->setTextFormat(Qt::PlainText);
    backToRuleFilters_->setObjectName(QStringLiteral("backToRuleFilters"));
    bar->addWidget(reportRuleLabel_);
    bar->addWidget(backToRuleFilters_);
    connect(backToRuleFilters_, &QPushButton::clicked, this, [this] {
        if (!reportRuleReview_)
            return;
        const auto previous = reportRuleReview_->previousHit;
        reportRuleReview_.reset();
        updateReportRuleControls();
        applyFilterSelecting(previous ? model_->indexForHit(*previous) : QModelIndex{}, false);
        table_->setFocus(Qt::OtherFocusReason);
    });
#endif
    waiveButton_->setToolTip(tr("Add a waiver for the selected rule hit (its rule and the path fingerprint) to the "
                                "project's waiver file"));
    waiveButton_->setEnabled(false);
    bar->addWidget(waiveButton_);
    waiveExceptionButton_->setToolTip(
        tr("Add a waiver for the selected rule on every crossing that the same timing exception of the constraints "
           "(set_false_path / set_max_delay) covers"));
    waiveExceptionButton_->setEnabled(false);
    bar->addWidget(waiveExceptionButton_);
    bar->addStretch(1);
    bar->addWidget(countLabel_);
    layout->addLayout(bar);

    auto* split = new QSplitter(Qt::Horizontal, this);
    table_->setModel(filter_);
    setupTable(table_);
    makeResizable(table_->horizontalHeader());
    split->addWidget(table_);
    ruleInfo_->setOpenLinks(false);
    split->addWidget(ruleInfo_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    layout->addWidget(split, 1);

    for (auto* c : {ruleFilter_, severityFilter_, statusFilter_, clockFilter_, waiverFilter_, exceptionFilter_})
        connect(c, &QComboBox::currentIndexChanged, this, &ViolationView::applyFilter);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this] {
        updateSelection();
#if defined(__APPLE__)
        emit hitSelectionChanged();
#endif
    });
    connect(waiveButton_, &QPushButton::clicked, this, [this] {
        if (const auto h = currentHit())
            emit waiveRequested(h->first, h->second);
    });
    connect(waiveExceptionButton_, &QPushButton::clicked, this, [this] {
        if (const auto h = currentHit())
            emit waiveExceptionRequested(h->first, h->second);
    });
    connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        if (!result_ || !result_->cdc || !index.isValid())
            return;
        const auto id = index.data(kIdRole).toULongLong();
        const auto& p = result_->cdc->paths.at(id);
        emit pathActivated(id);
        if (!p.dstLoc.file.empty())
            emit locationActivated(qs(p.dstLoc.file), static_cast<int>(p.dstLoc.line));
    });
    clear();
}

std::optional<std::pair<std::size_t, std::size_t>> ViolationView::currentHit() const {
    const auto current = filter_->mapToSource(table_->currentIndex());
    if (!result_ || !result_->cdc || !current.isValid())
        return std::nullopt;
    const auto& r = model_->row(current.row());
    return std::pair{r.path, r.hit};
}

void ViolationView::clear() {
#if defined(__APPLE__)
    reportRuleReview_.reset();
    updateReportRuleControls();
#endif
    waiveButton_->setEnabled(false);
    waiveExceptionButton_->setEnabled(false);
    result_.reset();
    model_->setResult(nullptr);
    ruleInfo_->setHtml(tr("<p>No rule results.</p>"));
    countLabel_->clear();
    clockFilter_->blockSignals(true);
    while (clockFilter_->count() > 1)
        clockFilter_->removeItem(1);
    clockFilter_->blockSignals(false);
}

void ViolationView::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
#if defined(__APPLE__)
    // Refreshing a result restores selection but must not navigate away from another review.
    const QSignalBlocker selectionNotifications(this);
    const auto clock = clockFilter_->currentData();
    const bool selectFirst = !result_ || !result_->cdc;
    const auto previous = reportRuleReview_ ? reportRuleReview_->previousHit : currentHit();
    const auto restored = restoreSelectedRuleHit(result_.get(), result.get(), previous);
#endif
    clear();
    result_ = std::move(result);
    if (!result_ || !result_->cdc) {
        ruleInfo_->setHtml(tr("<p>CDC analysis did not run (see Messages).</p>"));
        return;
    }
    if (result_->clocks) {
        clockFilter_->blockSignals(true);
        for (const auto& c : result_->clocks->clocks)
            clockFilter_->addItem(qs(c.name), qs(c.name));
#if defined(__APPLE__)
        if (const auto index = clockFilter_->findData(clock); index > 0)
            clockFilter_->setCurrentIndex(index);
#endif
        clockFilter_->blockSignals(false);
    }
    model_->setResult(result_);
    fitColumns(table_, 500);
#if defined(__APPLE__)
    applyFilterSelecting(restored ? model_->indexForHit(*restored) : QModelIndex{}, selectFirst);
    if (const auto index = table_->currentIndex(); restored && index.isValid())
        table_->scrollTo(index);
#else
    applyFilter();
#endif
}

int ViolationView::rowCount() const {
    return model_->rowCount();
}

int ViolationView::visibleRows() const {
    return filter_->rowCount();
}

#if defined(__APPLE__)
void ViolationView::reviewReportRule(const QString& rule) {
    if (!result_ || !result_->cdc || rule.isEmpty())
        return;
    if (!reportRuleReview_ || reportRuleReview_->rule != rule) {
        const auto previous = reportRuleReview_ ? reportRuleReview_->previousHit : currentHit();
        reportRuleReview_ = ReportRuleReview{rule, previous};
        updateReportRuleControls();
        applyFilter();
    }
    table_->setFocus(Qt::OtherFocusReason);
}

void ViolationView::updateReportRuleControls() {
    const bool reviewing = reportRuleReview_.has_value();
    for (auto* control : {ruleFilter_, severityFilter_, statusFilter_, clockFilter_, waiverFilter_, exceptionFilter_})
        control->setVisible(!reviewing);
    reportRuleLabel_->setText(reviewing ? tr("Rule %1").arg(reportRuleReview_->rule) : QString{});
    reportRuleLabel_->setVisible(reviewing);
    backToRuleFilters_->setVisible(reviewing);
}
#endif

void ViolationView::applyFilter() {
    applyFilterSelecting(filter_->mapToSource(table_->currentIndex()), true);
}

void ViolationView::applyFilterSelecting(const QModelIndex& selected, bool selectFirst) {
    if (!result_ || !result_->cdc)
        return;
    {
        const QSignalBlocker blocker(table_->selectionModel());
#if defined(__APPLE__)
        if (reportRuleReview_)
            filter_->set(reportRuleReview_->rule, {}, {}, {}, {}, {});
        else
#endif
            filter_->set(ruleFilter_->currentData().toString(), severityFilter_->currentData().toString(),
                         statusFilter_->currentData().toString(), clockFilter_->currentData().toString(),
                         waiverFilter_->currentData().toString(), exceptionFilter_->currentData().toString());
        auto next = filter_->mapFromSource(selected);
        if (!next.isValid() && selectFirst)
            next = filter_->index(0, 0);
        table_->setCurrentIndex(next);
    }
    // Publish only the final hit, including a reused proxy row or an empty result.
    updateSelection();
#if defined(__APPLE__)
    emit hitSelectionChanged();
#endif
    countLabel_->setText(tr("%1 of %2 hits").arg(filter_->rowCount()).arg(model_->rowCount()));
}

void ViolationView::setWaiverEditingAllowed(bool allowed) {
    if (waiverEditingAllowed_ == allowed)
        return;
    waiverEditingAllowed_ = allowed;
    if (result_ && result_->cdc)
        updateSelection();
}

void ViolationView::updateSelection() {
    const auto hit = currentHit();
    if (!hit) {
        waiveButton_->setEnabled(false);
        waiveExceptionButton_->setEnabled(false);
        if (model_->rowCount() == 0)
            ruleInfo_->setHtml(tr("<p><b>No rule violations.</b></p>"));
        else if (filter_->rowCount() == 0)
            ruleInfo_->setHtml(tr("<p>No rule hits match the filter.</p>"));
        else
            ruleInfo_->setHtml(tr("<p>Select a rule hit to review it.</p>"));
        return;
    }
    const auto& path = result_->cdc->paths.at(hit->first);
    const bool open = waiverEditingAllowed_ && path.hits.at(hit->second).waiver.empty();
    showRule(hit->first, hit->second);
    waiveButton_->setEnabled(open && path.fingerprintVerified);
    waiveExceptionButton_->setEnabled(open && !path.timingException.empty());
}

void ViolationView::showRule(std::size_t pathId, std::size_t hit) {
    if (!result_ || !result_->cdc)
        return;
    const auto& h = result_->cdc->paths.at(pathId).hits.at(hit);
    const auto registry = rules::RuleRegistry::standard();
    QString html = "<h3>" + esc(h.ruleId) + "</h3><p>" + esc(h.message) + "</p>";
    if (!h.waiver.empty()) {
        for (const auto& w : result_->cdc->waivers)
            if (w.id == h.waiver) {
                html += "<p style='background:#eeeeee'><b>" + tr("Waived by %1").arg(esc(w.id)) + "</b>: " +
                        esc(w.reason);
                if (!w.author.empty())
                    html += " &mdash; " + esc(w.author);
                if (!w.expires.empty())
                    html += tr(" (expires %1)").arg(esc(w.expires));
                html += "<br/><small>" + esc(toString(w.loc)) + "</small></p>";
            }
    }
    if (const auto* r = registry.find(h.ruleId)) {
        const auto& m = r->meta();
        html += "<p><b>" + esc(m.title) + "</b></p>";
        html += "<p><b>" + tr("Purpose: ") + "</b>" + esc(m.purpose) + "</p>";
        html += "<p><b>" + tr("Applies to: ") + "</b>" + esc(m.applicability) + "</p>";
        html += "<p><b>" + tr("Limits: ") + "</b>" + esc(m.falsePositiveNotes) + "</p>";
        html += "<p><b>" + tr("Fix: ") + "</b>" + esc(m.fixSuggestion) + "</p>";
    }
    html += "<p><i>" + tr("Double-click the row to open the path and the source.") + "</i></p>";
    ruleInfo_->setHtml(html);
}

SkippedConnectionView::SkippedConnectionView(QWidget* parent)
    : QWidget(parent), scope_(combo(this, tr("All skipped connections"))), driverFilter_(new QWidget(this)),
      driver_(new QComboBox(driverFilter_)), driverEvidence_(new QComboBox(this)),
      familyScope_(new QWidget(this)), familyLabel_(new QLabel(familyScope_)),
      reviewInstance_(new QPushButton(tr("Review instance outputs"), this)),
      count_(new QLabel(this)), driverHint_(new QLabel(this)),
      model_(new detail::SkippedConnectionModel(this)), table_(new QTableView(this)) {
    auto* layout = new QVBoxLayout(this);
    auto* bar = new QHBoxLayout;
    scope_->addItem(tr("Unclocked source"), static_cast<int>(Scope::Source));
    scope_->addItem(tr("Clocked source to unclocked destination"), static_cast<int>(Scope::Destination));
    scope_->addItem(tr("Timed output without a source clock"), static_cast<int>(Scope::TimedOutput));
    scope_->addItem(tr("Unknown module boundaries"), static_cast<int>(Scope::UnknownModule));
    scope_->addItem(tr("Black-box outputs"), static_cast<int>(Scope::BlackBoxOutput));
    reviewInstance_->setObjectName(QStringLiteral("reviewSkippedBlackBoxInstance"));
    reviewInstance_->setToolTip(tr("Show skipped connections driven by the selected black-box instance"));
    count_->setObjectName(QStringLiteral("skippedConnectionCount"));
    bar->addWidget(scope_);
    bar->addWidget(reviewInstance_);
#if defined(__APPLE__)
    returnClock_ = new QPushButton(tr("Back to clock diagram"), this);
    returnClock_->setObjectName(QStringLiteral("returnFromSkippedToClock"));
    returnClock_->setToolTip(tr("Return to the clock diagram without changing its filters or view"));
    bar->addWidget(returnClock_);
    connect(returnClock_, &QPushButton::clicked, this, &SkippedConnectionView::clockReturnRequested);
    locateClock_ = new QPushButton(tr("Locate clock"), this);
    locateClock_->setObjectName(QStringLiteral("locateSkippedConnectionClock"));
    locateClock_->setToolTip(tr("Open the capture or reference clock of the selected connection in Clock Tree"));
    bar->addWidget(locateClock_);
    connect(locateClock_, &QPushButton::clicked, this, [this] { locateConnectionClock(table_->currentIndex()); });
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("skippedConnectionSearch"));
    search_->setAccessibleName(tr("Search skipped connections"));
    search_->setPlaceholderText(tr("Find instance, signal or clock"));
    search_->setToolTip(tr("Match ordinary text in every displayed column, without case sensitivity."));
    search_->setClearButtonEnabled(true);
    search_->setMinimumWidth(180);
    bar->addWidget(search_, 1);
#else
    bar->addStretch();
#endif
    bar->addWidget(count_);
    layout->addLayout(bar);
    auto* filterLayout = new QHBoxLayout(driverFilter_);
    filterLayout->setContentsMargins(0, 0, 0, 0);
    auto* driverLabel = new QLabel(tr("Driving instance"), driverFilter_);
    driverLabel->setBuddy(driver_);
    driver_->setObjectName(QStringLiteral("skippedBlackBoxInstance"));
    driver_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    driver_->setMinimumContentsLength(16);
    filterLayout->addWidget(driverLabel);
    filterLayout->addWidget(driver_, 1);
    driverEvidence_->setObjectName(QStringLiteral("skippedBlackBoxDriverEvidence"));
    driverEvidence_->setAccessibleName(tr("Black-box driver evidence"));
    driverEvidence_->addItem(tr("All driver evidence"), static_cast<int>(detail::DriverEvidenceFilter::All));
    driverEvidence_->addItem(tr("Complete driver evidence"), static_cast<int>(detail::DriverEvidenceFilter::Complete));
    driverEvidence_->addItem(tr("Incomplete driver evidence"), static_cast<int>(detail::DriverEvidenceFilter::Incomplete));
    driverEvidence_->setToolTip(tr("Incomplete evidence includes partially attributed connections and connections "
                                   "whose driving instance could not be determined."));
    auto* filters = new QHBoxLayout;
    filters->addWidget(driverFilter_, 1);
    filters->addWidget(driverEvidence_);
    filters->addStretch();
    layout->addLayout(filters);
    auto* familyLayout = new QHBoxLayout(familyScope_);
    familyLayout->setContentsMargins(0, 0, 0, 0);
    familyLabel_->setObjectName(QStringLiteral("skippedBlackBoxClockFamily"));
    familyLabel_->setTextFormat(Qt::PlainText);
    familyLabel_->setWordWrap(true);
    familyLayout->addWidget(familyLabel_, 1);
    auto* clearFamily = new QPushButton(tr("All black boxes"), familyScope_);
    clearFamily->setObjectName(QStringLiteral("clearSkippedBlackBoxFamily"));
    connect(clearFamily, &QPushButton::clicked, this, [this] { setScope(Scope::BlackBoxOutput); });
    familyLayout->addWidget(clearFamily);
    layout->addWidget(familyScope_);
    driverHint_->setText(tr("Connections with unidentified drivers are available under All black boxes."));
    driverHint_->setWordWrap(true);
    layout->addWidget(driverHint_);
#if defined(__APPLE__)
    searchProxy_ = new detail::SkippedConnectionFilter(this);
    searchProxy_->setSourceModel(model_);
    table_->setModel(searchProxy_);
#else
    table_->setModel(model_);
#endif
    setupTable(table_);
    makeResizable(table_->horizontalHeader());
    layout->addWidget(table_, 1);
#if defined(__APPLE__)
    explanation_ = new QPlainTextEdit(this);
    explanation_->setObjectName(QStringLiteral("skippedConnectionExplanation"));
    explanation_->setAccessibleName(tr("Unchecked connection details"));
    explanation_->setReadOnly(true);
    explanation_->setFixedHeight(76);
    explanation_->hide();
    layout->addWidget(explanation_);
#endif
    connect(scope_, &QComboBox::currentIndexChanged, this, &SkippedConnectionView::refreshScope);
    connect(driver_, &QComboBox::currentIndexChanged, this, &SkippedConnectionView::refreshScope);
    connect(driverEvidence_, &QComboBox::currentIndexChanged, this, &SkippedConnectionView::refreshScope);
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& current) {
        reviewInstance_->setEnabled(current.isValid());
#if defined(__APPLE__)
        updateClockLocation();
#endif
    });
#if defined(__APPLE__)
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) {
        const auto previous = sourceIndex(table_->currentIndex());
        searchProxy_->setQuery(text);
        updateSearchView(previous);
    });
#endif
    connect(reviewInstance_, &QPushButton::clicked, this, [this] {
#if defined(__APPLE__)
        const auto row = sourceIndex(table_->currentIndex()).row();
#else
        const auto row = table_->currentIndex().row();
#endif
        if (scope_->currentData().toInt() == static_cast<int>(Scope::UnknownModule) && row >= 0)
            showScope(Scope::BlackBoxOutput, boundaryDriverChoices_.at(static_cast<std::size_t>(row)));
    });
    connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        if (!index.isValid())
            return;
#if defined(__APPLE__)
        if (index.column() == kSkippedClockColumn) {
            locateConnectionClock(index);
            return;
        }
#endif
#if defined(__APPLE__)
        const auto source = sourceIndex(index);
#else
        const auto source = index;
#endif
        if (!source.isValid())
            return;
        const auto& location = model_->location(source);
        if (!location.file.empty())
            emit locationActivated(qs(location.file), static_cast<int>(location.line));
    });
    setResult(nullptr);
}

void SkippedConnectionView::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
#if defined(__APPLE__)
    setClockReturnAvailable(false);
    clearSearch();
#endif
    model_->setResult(std::move(result));
    const QSignalBlocker blockDriver(driver_);
    driver_->clear();
    driver_->addItem(tr("All black boxes"));
    const auto boundaries = model_->unknownModuleBoundaries();
    boundaryDriverChoices_.clear();
    boundaryDriverChoices_.reserve(boundaries.size());
    for (std::size_t i = 0; i < boundaries.size(); ++i) {
        const auto& boundary = boundaries[i];
        if (i == 0 || boundary.driver != boundaries[i - 1].driver)
            driver_->addItem(tr("%1 (%2)").arg(qs(boundary.instance), qs(boundary.module)),
                             QVariant::fromValue<qulonglong>(i));
        boundaryDriverChoices_.push_back(driver_->count() - 1);
    }
    setScope(Scope::All);
}

void SkippedConnectionView::setScope(Scope scope) {
    showScope(scope, 0);
}

#if defined(__APPLE__)
QModelIndex SkippedConnectionView::sourceIndex(const QModelIndex& index) const {
    if (!index.isValid() || index.model() != searchProxy_ || index.row() >= searchProxy_->rowCount() ||
        index.column() >= searchProxy_->columnCount())
        return {};
    return searchProxy_->mapToSource(index);
}

void SkippedConnectionView::clearSearch() {
    search_->clear();
}

void SkippedConnectionView::updateSearchView(const QModelIndex& previous) {
    const auto rows = searchProxy_->rowCount();
    if (search_->text().isEmpty())
        count_->setText(scopeCountText_);
    else {
        auto count = tr("%1 of %2 matching rows").arg(rows).arg(model_->rowCount());
        if (scope_->currentData().toInt() == static_cast<int>(Scope::UnknownModule))
            count += tr(" · Internal paths unavailable");
        count_->setText(count);
    }
    auto selected = searchProxy_->mapFromSource(previous);
    if (!selected.isValid())
        selected = searchProxy_->index(0, 0);
    table_->setCurrentIndex(selected);
    reviewInstance_->setEnabled(selected.isValid());
    updateClockLocation();
}

void SkippedConnectionView::updateClockLocation() {
    const auto index = sourceIndex(table_->currentIndex());
    const auto details = model_->explanation(index);
    if (explanation_->toPlainText() != details)
        explanation_->setPlainText(details);
    explanation_->setVisible(!details.isEmpty());
    locateClock_->setEnabled(!model_->clocksAt(index).empty());
}

void SkippedConnectionView::locateConnectionClock(const QModelIndex& index) {
    const auto clocks = model_->clocksAt(sourceIndex(index));
    if (clocks.empty())
        return;
    if (clocks.size() == 1) {
        emit clockActivated(clocks.front());
        return;
    }
    const QPersistentModelIndex row(index);
    const auto names = clockReviewNames(model_->clockModel());
    QMenu menu(this);
    for (const auto clock : clocks) {
        auto name = names[clock.index()];
        auto* action = menu.addAction(name.replace(u'&', QStringLiteral("&&")));
        action->setData(clock.value);
    }
    const auto* choice = menu.exec(locateClock_->mapToGlobal(locateClock_->rect().bottomLeft()));
    if (choice && row.isValid())
        emit clockActivated(clock::ClockId{choice->data().toUInt()});
}

void SkippedConnectionView::setClockReturnAvailable(bool available) {
    returnClock_->setVisible(available);
    returnClock_->setEnabled(available);
}

bool SkippedConnectionView::reviewingBlackBoxOutputs() const {
    return scope_->currentData().toInt() == static_cast<int>(Scope::BlackBoxOutput);
}

void SkippedConnectionView::setResult(std::shared_ptr<const engine::AnalysisResult> result, const ClockView& clocks) {
    if (!reviewingBlackBoxOutputs() || !result || !result->cdc) {
        setResult(std::move(result));
        return;
    }
    const auto query = search_->text();
    const auto evidenceChoice = driverEvidence_->currentIndex();
    auto clockScope = blackBoxClockScope_;
    if (clockScope)
        clockScope->clock = correspondingClock(model_->clockModel(), result->clocks.get(), clockScope->clock);
    const auto driverChoice = driver_->currentData();
    std::optional<std::pair<std::string, std::string>> instance;
    if (!clockScope && driverChoice.isValid()) {
        const auto& row = model_->unknownModuleBoundaries()[driverChoice.toULongLong()];
        if (model_->uniqueBlackBoxBoundary(row.instance, row.module))
            instance.emplace(row.instance, row.module);
    }
    setResult(std::move(result));
    if (clockScope) {
        if (const auto* rows = clocks.blackBoxSkips(*clockScope)) {
            const QSignalBlocker blockEvidence(driverEvidence_);
            driverEvidence_->setCurrentIndex(evidenceChoice);
            showBlackBoxClockScope(*clockScope, *rows);
        } else {
            setScope(Scope::BlackBoxOutput);
        }
    } else if (driverChoice.isValid()) {
        const auto match = instance ? model_->uniqueBlackBoxBoundary(instance->first, instance->second) : std::nullopt;
        if (match)
            showScope(Scope::BlackBoxOutput, boundaryDriverChoices_.at(*match), evidenceChoice);
        else
            setScope(Scope::BlackBoxOutput);
    } else {
        showScope(Scope::BlackBoxOutput, 0, evidenceChoice);
    }
    search_->setText(query);
}

void SkippedConnectionView::showBlackBoxClockScope(BlackBoxClockScope scope, const BlackBoxSkipRows& rows) {
    clearSearch();
    const QSignalBlocker blockScope(scope_);
    const QSignalBlocker blockDriver(driver_);
    scope_->setCurrentIndex(static_cast<int>(Scope::BlackBoxOutput));
    driver_->setCurrentIndex(0);
    blackBoxClockScope_ = scope;
    const auto name = qs(model_->clockModel()->clock(scope.clock).name);
    familyLabel_->setText(scope.family ? tr("Capture or reference family · %1").arg(name)
                                      : tr("Capture or reference clock · %1").arg(name));
    const auto evidence = static_cast<detail::DriverEvidenceFilter>(driverEvidence_->currentData().toInt());
    model_->showBlackBoxClockRows(rows, evidence);
    refreshScope();
}

bool SkippedConnectionView::selectBlackBoxSource(const clock::BlackBoxClockSource& source) {
    const auto match = model_->uniqueBlackBoxBoundary(source.instance, source.module, &source.location);
    if (!match)
        return false;
    const auto rows = model_->unknownModuleBoundaries();
    const auto first = rows.begin() + static_cast<std::ptrdiff_t>(*match);
    const auto signal = std::ranges::find_if(first, rows.end(), [&](const auto& row) {
        return row.driver == first->driver && row.signal == source.signalName;
    });
    const auto row = signal == rows.end() ? first : signal;
    setScope(Scope::UnknownModule);
    table_->setCurrentIndex(searchProxy_->mapFromSource(model_->index(static_cast<int>(row - rows.begin()), 0)));
    return true;
}
#endif

void SkippedConnectionView::showIncompleteBlackBoxEvidence() {
    showScope(Scope::BlackBoxOutput, 0,
              driverEvidence_->findData(static_cast<int>(detail::DriverEvidenceFilter::Incomplete)));
}

void SkippedConnectionView::showScope(Scope scope, int driverChoice, int evidenceChoice) {
#if defined(__APPLE__)
    clearSearch();
#endif
    const QSignalBlocker blockScope(scope_);
    const QSignalBlocker blockDriver(driver_);
    scope_->setCurrentIndex(static_cast<int>(scope));
    driver_->setCurrentIndex(driverChoice);
    const QSignalBlocker blockEvidence(driverEvidence_);
    driverEvidence_->setCurrentIndex(evidenceChoice);
    blackBoxClockScope_.reset();
    refreshScope();
}

void SkippedConnectionView::refreshScope() {
    const auto scope = static_cast<Scope>(scope_->currentData().toInt());
    const bool byOutputs = scope == Scope::BlackBoxOutput;
    const bool byBoundary = scope == Scope::UnknownModule;
    if (!byOutputs) {
        blackBoxClockScope_.reset();
        const QSignalBlocker blockEvidence(driverEvidence_);
        driverEvidence_->setCurrentIndex(0);
    }
    const bool byClock = blackBoxClockScope_.has_value();
    if (!byClock)
        familyLabel_->clear();
    std::optional<cdc::BlackBoxDriver> selectedDriver;
    if (byOutputs && driver_->currentData().isValid())
        selectedDriver = model_->unknownModuleBoundaries()[driver_->currentData().toULongLong()].driver;
    const auto evidence = static_cast<detail::DriverEvidenceFilter>(driverEvidence_->currentData().toInt());
    if (byClock)
        model_->setClockEvidenceFilter(evidence);
    else
        model_->setScope(scope, selectedDriver, evidence);
    driver_->setToolTip(driver_->currentText());
    driverFilter_->setVisible(byOutputs && !byClock && driver_->count() > 1);
    driverEvidence_->setVisible(byOutputs &&
                                (model_->blackBoxConnectionCount() != 0 || evidence != detail::DriverEvidenceFilter::All));
    familyScope_->setVisible(byClock);
    driverHint_->setVisible(selectedDriver.has_value());
    reviewInstance_->setVisible(byBoundary);
    const auto rows = model_->rowCount();
    if (byBoundary)
        count_->setText(tr("%n row(s) · Internal paths unavailable", nullptr, rows));
    else if (evidence != detail::DriverEvidenceFilter::All)
        count_->setText(tr("%1 of %2 skipped connections").arg(rows).arg(model_->beforeEvidenceFilter()));
    else if (selectedDriver)
        count_->setText(rows > 0 ? tr("%n attributed connection(s)", nullptr, rows)
                                : tr("No attributed skipped connections"));
    else
        count_->setText(tr("%n skipped connection(s)", nullptr, rows));
    fitColumns(table_, 400);
#if defined(__APPLE__)
    scopeCountText_ = count_->text();
    locateClock_->setVisible(!byBoundary);
    updateSearchView({});
#else
    table_->setCurrentIndex(model_->index(0, 0));
    reviewInstance_->setEnabled(rows != 0);
#endif
}

std::size_t SkippedConnectionView::blackBoxConnectionCount() const {
    return model_->blackBoxConnectionCount();
}

std::size_t SkippedConnectionView::incompleteBlackBoxEvidenceCount() const {
    return model_->incompleteBlackBoxEvidenceCount();
}

// ---------------------------------------------------------------------------
// Output ports
// ---------------------------------------------------------------------------

namespace {
QString joined(const std::vector<std::string>& v, std::size_t max = 4) {
    QStringList parts;
    for (std::size_t i = 0; i < v.size() && i < max; ++i)
        parts << qs(v[i]);
    if (v.size() > max)
        parts << OutputPortView::tr("(+%1 more)").arg(v.size() - max);
    return parts.join(QStringLiteral(", "));
}
} // namespace

namespace detail {

class OutputModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;

    void setResult(std::shared_ptr<const engine::AnalysisResult> result) {
        beginResetModel();
        result_ = std::move(result);
        endResetModel();
    }

    [[nodiscard]] const cdc::OutputCrossing& output(int row) const {
        return result_->cdc->outputs[static_cast<std::size_t>(row)];
    }

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() || !result_ || !result_->cdc ? 0 : static_cast<int>(result_->cdc->outputs.size());
    }

    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 8; }

    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        static const QStringList headers{OutputPortView::tr("Output port"), OutputPortView::tr("Driven by"),
                                         OutputPortView::tr("Driver clock"), OutputPortView::tr("Output delay clock"),
                                         OutputPortView::tr("Relation"), OutputPortView::tr("Constraint"),
                                         OutputPortView::tr("Fingerprint"), OutputPortView::tr("Waiver")};
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole && section >= 0 && section < headers.size())
            return headers[section];
        return {};
    }

    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount())
            return {};
        const auto& o = output(index.row());
        if (role == Qt::BackgroundRole && o.waiver.empty())
            return statusColor(cdc::AnalysisStatus::PotentialRisk);
        if (role != Qt::DisplayRole)
            return {};
        switch (index.column()) {
            case 0: return joined(o.ports);
            case 1: return joined(o.sources);
            case 2: return qs(o.srcClock);
            case 3: return qs(o.outClock);
            case 4: return qs(clock::toString(o.relation));
            case 5: return o.loc.file.empty() ? QString{} : locText(o.loc);
            case 6: return qs(o.fingerprint);
            case 7: return qs(o.waiver);
            default: return {};
        }
    }

private:
    std::shared_ptr<const engine::AnalysisResult> result_;
};

class OutputFilter final : public QSortFilterProxyModel {
public:
    explicit OutputFilter(OutputModel* model, QObject* parent) : QSortFilterProxyModel(parent), model_(model) {
        setSourceModel(model);
    }

    void setMode(const QString& mode, engine::AcceptanceFinding::OutputMatcher matches = nullptr) {
        const auto next = mode.isEmpty() ? std::optional<bool>{} : std::optional{mode == QStringLiteral("waived")};
        if (waived_ == next && matches_ == matches)
            return;
        waived_ = next;
        matches_ = matches;
        refilter(this);
    }
    friend void refilter<OutputFilter>(OutputFilter*);

protected:
    [[nodiscard]] bool filterAcceptsRow(int row, const QModelIndex&) const override {
        if (matches_)
            return matches_(model_->output(row));
        return !waived_ || *waived_ == !model_->output(row).waiver.empty();
    }

private:
    const OutputModel* model_;
    std::optional<bool> waived_;
    engine::AcceptanceFinding::OutputMatcher matches_ = nullptr;
};

} // namespace detail

OutputPortView::OutputPortView(QWidget* parent)
    : QWidget(parent), waiverFilter_(combo(this, tr("Waived and not waived"))),
      waiveButton_(new QPushButton(tr("Waive..."), this)),
#if defined(__APPLE__)
      reportOutputLabel_(new QLabel(tr("Strict CDC output crossings"), this)),
      backToOutputFilters_(new QPushButton(tr("Back to output filters"), this)),
#endif
      countLabel_(new QLabel(this)),
      table_(new QTableView(this)), model_(new detail::OutputModel(this)),
      filter_(new detail::OutputFilter(model_, this)), details_(new QTextBrowser(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    auto* bar = new QHBoxLayout();
    waiverFilter_->addItem(tr("Not waived"), QStringLiteral("open"));
    waiverFilter_->addItem(tr("Waived"), QStringLiteral("waived"));
    bar->addWidget(waiverFilter_);
#if defined(__APPLE__)
    backToOutputFilters_->setObjectName(QStringLiteral("backToOutputFilters"));
    bar->addWidget(reportOutputLabel_);
    bar->addWidget(backToOutputFilters_);
    connect(backToOutputFilters_, &QPushButton::clicked, this, [this] {
        if (!reportOutputReview_)
            return;
        const auto previous = reportOutputReview_->previousOutput;
        reportOutputReview_.reset();
        updateReportOutputControls();
        applyFilterSelecting(previous ? model_->index(static_cast<int>(*previous), 0) : QModelIndex{}, false);
        table_->setFocus(Qt::OtherFocusReason);
    });
#endif
    waiveButton_->setToolTip(tr("Add a waiver for the selected output (rule CDC-OUTPUT-CLOCK and its fingerprint) "
                                "to the project's waiver file"));
    waiveButton_->setEnabled(false);
    bar->addWidget(waiveButton_);
    bar->addStretch(1);
    bar->addWidget(countLabel_);
    layout->addLayout(bar);
#if defined(__APPLE__)
    timedOutputCoverage_ = new QPushButton(this);
    timedOutputCoverage_->setObjectName(QStringLiteral("reviewTimedOutputCoverage"));
    layout->addWidget(timedOutputCoverage_, 0, Qt::AlignLeft);
    connect(timedOutputCoverage_, &QPushButton::clicked, this, &OutputPortView::reviewTimedOutputCoverage);
#endif
    table_->setModel(filter_);
    setupTable(table_);
    makeResizable(table_->horizontalHeader());
    table_->horizontalHeader()->setResizeContentsPrecision(200);
    auto* split = new QSplitter(Qt::Horizontal, this);
    split->addWidget(table_);
    details_->setOpenLinks(false);
    split->addWidget(details_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    layout->addWidget(split, 1);
    connect(waiverFilter_, &QComboBox::currentIndexChanged, this, &OutputPortView::applyFilter);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, &OutputPortView::updateSelection);
    connect(waiveButton_, &QPushButton::clicked, this, [this] {
        if (const auto i = currentOutput())
            emit waiveRequested(*i);
    });
    connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        const auto source = filter_->mapToSource(index);
        if (!source.isValid())
            return;
        const auto& o = model_->output(source.row());
        if (!o.loc.file.empty())
            emit locationActivated(qs(o.loc.file), static_cast<int>(o.loc.line));
    });
    clear();
}

std::optional<std::size_t> OutputPortView::currentOutput() const {
    const auto source = filter_->mapToSource(table_->currentIndex());
    if (!source.isValid())
        return std::nullopt;
    return static_cast<std::size_t>(source.row());
}

void OutputPortView::updateSelection() {
    showDetails();
    updateWaiverAction();
}

void OutputPortView::setWaiverEditingAllowed(bool allowed) {
    waiverEditingAllowed_ = allowed;
    updateWaiverAction();
}

void OutputPortView::updateWaiverAction() {
    const auto selected = currentOutput();
    waiveButton_->setEnabled(waiverEditingAllowed_ && selected &&
                             result_->cdc->outputs.at(*selected).fingerprintVerified &&
                             result_->cdc->outputs.at(*selected).waiver.empty());
}

void OutputPortView::clear() {
    waiveButton_->setEnabled(false);
#if defined(__APPLE__)
    reportOutputReview_.reset();
    updateReportOutputControls();
    timedOutputCoverage_->hide();
#endif
    result_.reset();
    model_->setResult({});
    countLabel_->clear();
    details_->setHtml(tr("<p>No output port results.</p>"));
}

void OutputPortView::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
#if defined(__APPLE__)
    const bool selectFirst = !result_ || !result_->cdc;
    std::optional<std::size_t> restored;
    const auto previous = reportOutputReview_ ? reportOutputReview_->previousOutput : currentOutput();
    if (previous && result_ && result_->cdc && result && result->cdc)
        restored = restoreVerifiedCrossing(result_->cdc->outputs, result->cdc->outputs, *previous);
#endif
    clear();
    result_ = std::move(result);
    if (!result_ || !result_->cdc) {
        details_->setHtml(tr("<p>CDC analysis did not run (see Messages).</p>"));
        return;
    }
    const auto& outs = result_->cdc->outputs;
#if defined(__APPLE__)
    const auto unverified = result_->cdc->skippedToTimedOutputs.size();
    if (unverified != 0) {
        timedOutputCoverage_->setText(tr("Review timed output connections without a source clock (%1)").arg(unverified));
        timedOutputCoverage_->show();
    }
#endif
    model_->setResult(result_);
    fitColumns(table_, 400);
#if defined(__APPLE__)
    applyFilterSelecting(restored ? model_->index(static_cast<int>(*restored), 0) : QModelIndex{}, selectFirst);
    if (const auto index = table_->currentIndex(); restored && index.isValid())
        table_->scrollTo(index);
    if (outs.empty())
        details_->setHtml(tr("<p>No timed output crossings were reported.</p>"));
#else
    applyFilter();
    if (outs.empty())
        details_->setHtml(tr("<p><b>No output port is driven asynchronously to its output delay clock.</b></p>"
                             "<p>Outputs are checked against the clock of their <tt>set_output_delay</tt>.</p>"));
#endif
}

void OutputPortView::showUnwaived() {
    waiverFilter_->setCurrentIndex(waiverFilter_->findData(QStringLiteral("open")));
    const auto current = table_->currentIndex();
    if (current.isValid())
        table_->scrollTo(current);
}

#if defined(__APPLE__)
void OutputPortView::reviewReportOutputs(engine::AcceptanceFinding::OutputMatcher matches) {
    if (!result_ || !result_->cdc || !matches)
        return;
    if (!reportOutputReview_ || reportOutputReview_->matches != matches) {
        const auto previous = reportOutputReview_ ? reportOutputReview_->previousOutput : currentOutput();
        reportOutputReview_ = ReportOutputReview{matches, previous};
        updateReportOutputControls();
        applyFilter();
    }
    table_->setFocus(Qt::OtherFocusReason);
}

void OutputPortView::updateReportOutputControls() {
    const bool reviewing = reportOutputReview_.has_value();
    waiverFilter_->setVisible(!reviewing);
    reportOutputLabel_->setVisible(reviewing);
    backToOutputFilters_->setVisible(reviewing);
}
#endif

int OutputPortView::rowCount() const {
    return model_->rowCount();
}

int OutputPortView::visibleRows() const {
    return filter_->rowCount();
}

void OutputPortView::applyFilter() {
    applyFilterSelecting(filter_->mapToSource(table_->currentIndex()), true);
}

void OutputPortView::applyFilterSelecting(const QModelIndex& selected, bool selectFirst) {
    {
        const QSignalBlocker blocker(table_->selectionModel());
        engine::AcceptanceFinding::OutputMatcher matches = nullptr;
#if defined(__APPLE__)
        if (reportOutputReview_)
            matches = reportOutputReview_->matches;
#endif
        filter_->setMode(waiverFilter_->currentData().toString(), matches);
    }
    if (!result_ || !result_->cdc)
        return;
    auto next = filter_->mapFromSource(selected);
    if (!next.isValid() && selectFirst)
        next = filter_->index(0, 0);
    const int currentRow = table_->currentIndex().row();
    table_->setCurrentIndex(next);
    // A filter can replace the output at the current proxy row.
    if (currentRow == next.row())
        updateSelection();
    countLabel_->setText(tr("%1 of %2 outputs").arg(visibleRows()).arg(rowCount()));
}

void OutputPortView::showDetails() {
    const auto selected = currentOutput();
    if (!selected) {
        if (rowCount() > 0)
            details_->setHtml(visibleRows() == 0 ? tr("<p>No outputs match the filter.</p>")
                                                 : tr("<p>Select an output crossing.</p>"));
        return;
    }
    const auto& o = result_->cdc->outputs.at(*selected);
    QString html = "<h3>CDC-OUTPUT-CLOCK</h3><p>" +
                   tr("Timed against <b>%1</b> (set_output_delay), driven from <b>%2</b> (%3).")
                       .arg(esc(o.outClock), esc(o.srcClock), qs(clock::toString(o.relation))) +
                   "</p><p><b>" + tr("Ports") + "</b><br/>";
    for (const auto& p : o.ports)
        html += esc(p) + "<br/>";
    html += "</p><p><b>" + tr("Drivers") + "</b><br/>";
    for (const auto& s : o.sources)
        html += esc(s) + "<br/>";
    html += "</p>";
    if (!o.waiver.empty()) {
        for (const auto& w : result_->cdc->waivers)
            if (w.id == o.waiver) {
                html += "<p style='background:#eeeeee'><b>" + tr("Waived by %1").arg(esc(w.id)) + "</b>: " +
                        esc(w.reason);
                if (!w.author.empty())
                    html += " &mdash; " + esc(w.author);
                html += "</p>";
            }
    }
    else if (o.fingerprintVerified) {
        html += "<p>" + tr("Drive the output from the clock it is timed against, or exempt it with "
                           "<tt>set_false_path -to</tt> (or a waiver for rule CDC-OUTPUT-CLOCK with fingerprint "
                           "<tt>%1</tt>) if the receiver synchronizes it.")
                            .arg(esc(o.fingerprint)) +
                "</p>";
    }
    if (!o.fingerprintVerified)
        html += "<p>" + tr("The output source bits could not be fully verified for a fingerprint waiver.") + "</p>";
    details_->setHtml(html);
}

// ---------------------------------------------------------------------------
// Waivers
// ---------------------------------------------------------------------------

namespace detail {

class WaiverModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;

    void setResult(std::shared_ptr<const engine::AnalysisResult> result) {
        beginResetModel();
        result_ = std::move(result);
        endResetModel();
    }

#if defined(__APPLE__)
    [[nodiscard]] bool hasResult() const { return result_ && result_->cdc; }
#endif

    [[nodiscard]] const cdc::WaiverRecord& waiver(int row) const {
        return result_->cdc->waivers[static_cast<std::size_t>(row)];
    }

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() || !result_ || !result_->cdc ? 0 : static_cast<int>(result_->cdc->waivers.size());
    }

    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 9; }

    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        static const QStringList headers{WaiverView::tr("Id"), WaiverView::tr("State"), WaiverView::tr("Uses"),
                                         WaiverView::tr("Rule"), WaiverView::tr("Selects"), WaiverView::tr("Reason"),
                                         WaiverView::tr("Author"), WaiverView::tr("Expires"), WaiverView::tr("Defined in")};
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole && section >= 0 && section < headers.size())
            return headers[section];
        return {};
    }

    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || index.row() >= rowCount())
            return {};
        const auto& w = waiver(index.row());
        if (role == Qt::BackgroundRole && rules::waiverState(w) != "active")
            return statusColor(cdc::AnalysisStatus::NeedsReview);
        if (role != Qt::DisplayRole)
            return {};
        switch (index.column()) {
            case 0: return qs(w.id);
            case 1: return WaiverView::stateOf(w);
            case 2: return QString::number(w.uses);
            case 3: return qs(w.rule);
            case 4: {
                QStringList selectors;
                if (!w.fingerprint.empty())
                    selectors << WaiverView::tr("fingerprint %1").arg(qs(w.fingerprint));
                if (!w.source.empty())
                    selectors << WaiverView::tr("source %1").arg(qs(w.source));
                if (!w.destination.empty())
                    selectors << WaiverView::tr("destination %1").arg(qs(w.destination));
                if (!w.timingException.empty())
                    selectors << WaiverView::tr("timing exception %1").arg(qs(w.timingException));
                return selectors.join(QStringLiteral("; "));
            }
            case 5: return qs(w.reason);
            case 6: return qs(w.author);
            case 7:
                if (w.expiresInDays < 0)
                    return qs(w.expires);
                if (w.expiresInDays == 0)
                    return WaiverView::tr("%1 (today)").arg(qs(w.expires));
                return WaiverView::tr("%1 (in %2 days)").arg(qs(w.expires)).arg(w.expiresInDays);
            case 8: return locText(w.loc);
            default: return {};
        }
    }

private:
    std::shared_ptr<const engine::AnalysisResult> result_;
};

class WaiverFilter final : public QSortFilterProxyModel {
public:
    explicit WaiverFilter(WaiverModel* model, QObject* parent) : QSortFilterProxyModel(parent), model_(model) {
        setSourceModel(model);
    }

    void setState(std::string state) {
        if (state_ == state)
            return;
        state_ = std::move(state);
        refilter(this);
    }
    friend void refilter<WaiverFilter>(WaiverFilter*);

protected:
    [[nodiscard]] bool filterAcceptsRow(int row, const QModelIndex&) const override {
        return state_.empty() || rules::waiverState(model_->waiver(row)) == state_;
    }

private:
    const WaiverModel* model_;
    std::string state_;
};

} // namespace detail

WaiverView::WaiverView(QWidget* parent)
    : QWidget(parent), stateFilter_(combo(this, tr("All waivers"))), editButton_(new QPushButton(tr("Edit..."), this)),
      removeButton_(new QPushButton(tr("Remove"), this)), countLabel_(new QLabel(this)),
      table_(new QTableView(this)), model_(new detail::WaiverModel(this)),
      filter_(new detail::WaiverFilter(model_, this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    auto* bar = new QHBoxLayout();
    stateFilter_->addItem(tr("Active"), QStringLiteral("active"));
    stateFilter_->addItem(tr("Unused (stale or too narrow)"), QStringLiteral("unused"));
    stateFilter_->addItem(tr("Expiring soon"), QStringLiteral("expiring"));
    stateFilter_->addItem(tr("Expired"), QStringLiteral("expired"));
    bar->addWidget(stateFilter_);
    editButton_->setToolTip(tr("Change the id, reason, author or expiry date of the selected waiver"));
    removeButton_->setToolTip(tr("Remove the selected waiver from its waiver file"));
    bar->addWidget(editButton_);
    bar->addWidget(removeButton_);
    bar->addStretch(1);
    bar->addWidget(countLabel_);
    layout->addLayout(bar);
    table_->setModel(filter_);
    setupTable(table_);
    makeResizable(table_->horizontalHeader());
    table_->horizontalHeader()->setResizeContentsPrecision(200);
    layout->addWidget(table_, 1);
    connect(stateFilter_, &QComboBox::currentIndexChanged, this, &WaiverView::applyFilter);
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, &WaiverView::updateActions);
    connect(editButton_, &QPushButton::clicked, this, [this] {
        if (const QString id = currentId(); !id.isEmpty())
            emit editRequested(id);
    });
    connect(removeButton_, &QPushButton::clicked, this, [this] {
        if (const QString id = currentId(); !id.isEmpty())
            emit removeRequested(id);
    });
    connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        const auto source = filter_->mapToSource(index);
        if (!source.isValid())
            return;
        const auto& w = model_->waiver(source.row());
        if (!w.loc.file.empty())
            emit locationActivated(qs(w.loc.file), static_cast<int>(w.loc.line));
    });
    clear();
}

QString WaiverView::stateOf(const cdc::WaiverRecord& w) {
    return qs(rules::waiverState(w));
}

void WaiverView::clear() {
    model_->setResult({});
    countLabel_->clear();
    updateActions();
}

void WaiverView::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
    if (!result || !result->cdc) {
        clear();
        return;
    }
#if defined(__APPLE__)
    const bool selectFirst = !model_->hasResult();
    std::optional<std::size_t> restored;
    if (const auto previous = filter_->mapToSource(table_->currentIndex()); previous.isValid()) {
        const auto& old = model_->waiver(previous.row());
        const auto& waivers = result->cdc->waivers;
        if (old.revision) {
            const auto row = uniqueMatchingRow(waivers, [&](const auto& waiver) { return waiver.id == old.id; });
            if (row) {
                const auto& revision = waivers[*row].revision;
                if (revision && revision->file == old.revision->file && revision->entry == old.revision->entry)
                    restored = row;
            }
        }
    }
#endif
    model_->setResult(std::move(result));
    fitColumns(table_, 360);
#if defined(__APPLE__)
    applyFilterSelecting(restored ? model_->index(static_cast<int>(*restored), 0) : QModelIndex{}, selectFirst);
    if (const auto current = table_->currentIndex(); restored && current.isValid())
        table_->scrollTo(current);
#else
    applyFilter();
#endif
}

int WaiverView::rowCount() const {
    return model_->rowCount();
}

int WaiverView::visibleRows() const {
    return filter_->rowCount();
}

QString WaiverView::currentId() const {
    const auto source = filter_->mapToSource(table_->currentIndex());
    return source.isValid() ? qs(model_->waiver(source.row()).id) : QString{};
}

bool WaiverView::selectWaiver(const QString& id) {
    const auto key = id.toStdString();
    for (int row = 0; row < model_->rowCount(); ++row) {
        if (model_->waiver(row).id != key)
            continue;
        if (const auto index = filter_->mapFromSource(model_->index(row, 0)); index.isValid()) {
            table_->setCurrentIndex(index);
            return true;
        }
    }
    return false;
}

void WaiverView::applyFilter() {
    applyFilterSelecting(filter_->mapToSource(table_->currentIndex()), true);
}

void WaiverView::applyFilterSelecting(const QModelIndex& selected, bool selectFirst) {
    {
        const QSignalBlocker blocker(table_->selectionModel());
        filter_->setState(stateFilter_->currentData().toString().toStdString());
    }
    auto next = filter_->mapFromSource(selected);
    if (!next.isValid() && selectFirst)
        next = filter_->index(0, 0);
    table_->setCurrentIndex(next);
    updateActions();
    countLabel_->setText(tr("%1 of %2 waivers").arg(visibleRows()).arg(rowCount()));
}

void WaiverView::setWaiverEditingAllowed(bool allowed) {
    waiverEditingAllowed_ = allowed;
    updateActions();
}

void WaiverView::updateActions() {
    const bool any = waiverEditingAllowed_ && !currentId().isEmpty();
    editButton_->setEnabled(any);
    removeButton_->setEnabled(any);
}

} // namespace opencdc::gui
