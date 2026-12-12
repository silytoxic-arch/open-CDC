#include "gui/ClockView.h"
#include "gui/ColumnSizing.h"

#include "ir/Dump.h"

#if defined(__APPLE__)
#include "gui/ClockTopology.h"

#include <QAbstractTableModel>
#include <QBrush>
#include <QComboBox>
#include <QCompleter>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGridLayout>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QStringListModel>
#include <QTextBrowser>
#include <QToolButton>
#include <QUrl>
#endif
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>

namespace opencdc::gui {

namespace {

constexpr int kFileRole = Qt::UserRole;
constexpr int kLineRole = Qt::UserRole + 1;
constexpr int kClockRole = Qt::UserRole + 2; ///< index of the clock an item shows
#if defined(__APPLE__)
constexpr int kRegisterGroupRole = Qt::UserRole + 3;
constexpr int kLoadRegistersRole = Qt::UserRole + 4;
#endif
constexpr std::size_t kRegisterPageSize = 500;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

void setLocation(QTreeWidgetItem* item, const SourceLocation& loc, int column = 0) {
    if (loc.file.empty())
        return;
    item->setData(column, kFileRole, qs(loc.file));
    item->setData(column, kLineRole, static_cast<int>(loc.line));
}

void addRegisterRow(QTreeWidgetItem* group, const ir::InstanceNode& node, const ir::ModuleBody& body,
                    const ir::Register& reg, const clock::RegisterClocking& clocking, std::optional<ir::Edge> edge) {
    auto* item = new QTreeWidgetItem(group, {qs(node.hierPath + "." + ir::formatSig(body, reg.q))});
    if (edge) {
        QString attr = *edge == ir::Edge::Pos ? QStringLiteral("posedge") : QStringLiteral("negedge");
        if (clocking.gated)
            attr += ClockView::tr(", gated");
        if (clocking.muxed)
            attr += ClockView::tr(", clock selection or combining");
        item->setText(1, attr);
    }
    else {
        item->setText(2, qs(clocking.reason));
        item->setToolTip(0, qs(clocking.reason));
    }
    setLocation(item, reg.origin);
}

const QStringList& maxDelayHeaders() {
    static const QStringList headers{ClockView::tr("Scope"), ClockView::tr("From"), ClockView::tr("To"),
                                     ClockView::tr("Limit"), ClockView::tr("Value source"), ClockView::tr("Location")};
    return headers;
}

const clock::DelayAssessment& delayLimitAt(const clock::ClockModel& clocks, std::size_t row) {
    if (row < clocks.maxDelayLimits.size())
        return clocks.maxDelayLimits[row];
    return clocks.minDelayLimits[row - clocks.maxDelayLimits.size()];
}

QString delayLimitCell(const clock::DelayAssessment& limit, int column, bool minimum) {
    switch (column) {
        case 0:
            if (minimum)
                return limit.clockScope ? ClockView::tr("Clock (minimum)") : ClockView::tr("Path (minimum)");
            if (limit.boundary == constraints::TimingBoundary::ConfigurationClock)
                return ClockView::tr("Path (configuration clock)");
            if (limit.boundary == constraints::TimingBoundary::PhyReset)
                return ClockView::tr("Path (PHY reset)");
            if (limit.clockInclusive)
                return limit.clockScope ? ClockView::tr("Clock (clock-inclusive)") : ClockView::tr("Path (clock-inclusive)");
            return limit.clockScope ? ClockView::tr("Clock") : ClockView::tr("Path");
        case 1: return limit.from.empty() ? ClockView::tr("Any") : qs(limit.from);
        case 2: return limit.to.empty() ? ClockView::tr("Any") : qs(limit.to);
        case 3: return limit.value ? qs(clock::formatDelayValue(limit)) : ClockView::tr("Unresolved");
        case 4: return limit.deferred ? ClockView::tr("Tcl expression") : ClockView::tr("Literal");
        case 5: return qs(toString(limit.location));
        default: return {};
    }
}

QString relationShort(clock::ClockRelation r) {
    switch (r) {
        case clock::ClockRelation::Same: return QStringLiteral("=");
        case clock::ClockRelation::Synchronous: return QStringLiteral("sync");
        case clock::ClockRelation::Asynchronous: return QStringLiteral("async");
        case clock::ClockRelation::Exclusive: return QStringLiteral("excl");
        case clock::ClockRelation::Unknown: return QStringLiteral("?");
    }
    return {};
}

QColor relationColor(clock::ClockRelation r) {
    switch (r) {
        case clock::ClockRelation::Same: return QColor(225, 225, 225);
        case clock::ClockRelation::Synchronous: return QColor(200, 235, 200);
        case clock::ClockRelation::Asynchronous: return QColor(255, 215, 170);
        case clock::ClockRelation::Exclusive: return QColor(210, 220, 245);
        case clock::ClockRelation::Unknown: return QColor(255, 180, 180);
    }
    return {};
}

} // namespace

#if defined(__APPLE__)
namespace {

engine::ClockDomainPair domainsForIndex(const QModelIndex& index) {
    return {clock::ClockId{static_cast<std::uint32_t>(index.row())},
            clock::ClockId{static_cast<std::uint32_t>(index.column())}};
}

QString clockRelationText(const clock::ClockModel& model, clock::ClockId launch, clock::ClockId capture,
                          const QString& launchName, const QString& captureName, bool bothDirections = false) {
    const auto relation = qs(std::string(clock::toString(model.relation(launch, capture))));
    const auto& reason = model.reason(launch, capture);
    const auto heading = (bothDirections ? ClockView::tr("%1 ↔ %2: %3") : ClockView::tr("%1 → %2: %3"))
                             .arg(launchName, captureName, relation);
    return reason.empty() ? heading : heading + QStringLiteral("\n") + qs(reason);
}

} // namespace

class ClockRelationModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;

    void setClocks(std::shared_ptr<const clock::ClockModel> clocks) {
        beginResetModel();
        clocks_ = std::move(clocks);
        endResetModel();
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        return !parent.isValid() && clocks_ ? static_cast<int>(clocks_->clocks.size()) : 0;
    }

    int columnCount(const QModelIndex& parent = {}) const override {
        return rowCount(parent);
    }

    QVariant headerData(int section, Qt::Orientation, int role) const override {
        if ((role != Qt::DisplayRole && role != Qt::ToolTipRole) || section < 0 || section >= rowCount())
            return {};
        return qs(clocks_->clocks[static_cast<std::size_t>(section)].name);
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || !hasIndex(index.row(), index.column()))
            return {};
        const clock::ClockId launch{static_cast<std::uint32_t>(index.row())};
        const clock::ClockId capture{static_cast<std::uint32_t>(index.column())};
        switch (role) {
            case Qt::DisplayRole:
                return relationShort(clocks_->relation(launch, capture));
            case Qt::BackgroundRole:
                return QBrush(relationColor(clocks_->relation(launch, capture)));
            case Qt::ForegroundRole:
                return QBrush(QColor(20, 20, 20));
            case Qt::TextAlignmentRole:
                return Qt::AlignCenter;
            case Qt::ToolTipRole:
                return clockRelationText(*clocks_, launch, capture, qs(clocks_->clock(launch).name),
                                         qs(clocks_->clock(capture).name));
            default:
                return {};
        }
    }

private:
    std::shared_ptr<const clock::ClockModel> clocks_;
};

class MaxDelayModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;

    void setClocks(std::shared_ptr<const clock::ClockModel> clocks) {
        beginResetModel();
        clocks_ = std::move(clocks);
        endResetModel();
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        return !parent.isValid() && clocks_
            ? static_cast<int>(clocks_->maxDelayLimits.size() + clocks_->minDelayLimits.size()) : 0;
    }

    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(maxDelayHeaders().size());
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole && section >= 0 && section < columnCount())
            return maxDelayHeaders().at(section);
        return QAbstractTableModel::headerData(section, orientation, role);
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (index.model() != this || !hasIndex(index.row(), index.column()) ||
            (role != Qt::DisplayRole && role != Qt::ToolTipRole))
            return {};
        const auto row = static_cast<std::size_t>(index.row());
        return delayLimitCell(delayLimitAt(*clocks_, row), index.column(), row >= clocks_->maxDelayLimits.size());
    }

private:
    std::shared_ptr<const clock::ClockModel> clocks_;
};
#endif

ClockView::ClockView(QWidget* parent)
    : QWidget(parent), summary_(new QLabel(this)), loadUnresolved_(new QPushButton(this)),
      tree_(new QTreeWidget(this)),
#if defined(__APPLE__)
      matrix_(new QTableView(this)), matrixModel_(new ClockRelationModel(matrix_)),
#else
      matrix_(new QTableWidget(this)),
#endif
      tables_(new QTabWidget(this)),
#if defined(__APPLE__)
      maxDelayTable_(new QTableView(tables_)), maxDelayModel_(new MaxDelayModel(maxDelayTable_)),
      topology_(new ClockTopology(tables_)), relations_(new QWidget(tables_)),
      launch_(new QComboBox(relations_)), capture_(new QComboBox(relations_)),
      swapClocks_(new QToolButton(relations_)), evidence_(new QTextBrowser(relations_)),
      relationPaths_(new QPushButton(relations_)), relationFlow_(new QPushButton(relations_)),
      relationNames_(new QStringListModel(relations_)) {
#else
      maxDelayTable_(new QTableWidget(tables_)) {
#endif
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    summary_->setWordWrap(true);
#if defined(__APPLE__)
    summary_->setObjectName(QStringLiteral("clockAnalysisSummary"));
    connect(summary_, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link == QStringLiteral("analysis-stop") && result_ && (!result_->clocks || !result_->design))
            emit analysisStopRequested();
    });
#endif
    layout->addWidget(summary_);
    loadUnresolved_->setObjectName(QStringLiteral("loadUnresolvedRegisters"));
    auto* actions = new QHBoxLayout;
    actions->addWidget(loadUnresolved_);
    actions->addStretch();
    layout->addLayout(actions);

    auto* split = new QSplitter(Qt::Vertical, this);
    tree_->setHeaderLabels(
        {tr("Clock / register"), tr("Kind"), tr("Source"), tr("Period"), tr("Frequency"), tr("Registers")});
    makeResizable(tree_->header());
    split->addWidget(tree_);
#if defined(__APPLE__)
    matrix_->setModel(matrixModel_);
    tables_->addTab(topology_, tr("Clock Tree"));
    connect(topology_, &ClockTopology::clockActivated, this, &ClockView::selectClockRow);
    connect(topology_, &ClockTopology::coverageRequested, this, &ClockView::coverageRequested);
    connect(topology_, &ClockTopology::coverageFindingRequested, this, &ClockView::coverageFindingRequested);
    connect(topology_, &ClockTopology::cdcFindingsRequested, this, &ClockView::cdcFindingsRequested);
    connect(topology_, &ClockTopology::blackBoxSkipsRequested, this, &ClockView::blackBoxSkipsRequested);
    connect(topology_, &ClockTopology::blackBoxSourceRequested, this, &ClockView::blackBoxSourceRequested);
    connect(topology_, &ClockTopology::clockSourceLocationRequested, this, &ClockView::locationActivated);
    connect(topology_, &ClockTopology::exportPrepared, this, &ClockView::exportPrepared);
    connect(topology_, &ClockTopology::relationRequested, this, [this](int launch, int capture) {
        selectRelation(launch < 0 ? launch_->currentIndex() : launch,
                       capture < 0 ? capture_->currentIndex() : capture, true);
    });
#endif
    matrix_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    makeResizable(matrix_->horizontalHeader());
#if defined(__APPLE__)
    matrix_->horizontalHeader()->setStretchLastSection(false);
    auto* relationLayout = new QVBoxLayout(relations_);
    relationLayout->setContentsMargins(3, 3, 3, 3);
    auto* picker = new QGridLayout;
    auto* launchLabel = new QLabel(tr("Launch clock"), relations_);
    auto* captureLabel = new QLabel(tr("Capture clock"), relations_);
    launchLabel->setBuddy(launch_);
    captureLabel->setBuddy(capture_);
    picker->addWidget(launchLabel, 0, 0);
    picker->addWidget(captureLabel, 0, 2);
    picker->addWidget(launch_, 1, 0);
    picker->addWidget(swapClocks_, 1, 1);
    picker->addWidget(capture_, 1, 2);
    picker->setColumnStretch(0, 1);
    picker->setColumnStretch(2, 1);
    relationLayout->addLayout(picker);
    launch_->setObjectName(QStringLiteral("relationLaunchClock"));
    capture_->setObjectName(QStringLiteral("relationCaptureClock"));
    for (auto* combo : {launch_, capture_}) {
        combo->setModel(relationNames_);
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
        combo->completer()->setCompletionMode(QCompleter::PopupCompletion);
        combo->completer()->setCaseSensitivity(Qt::CaseInsensitive);
        combo->completer()->setFilterMode(Qt::MatchContains);
        connect(combo->lineEdit(), &QLineEdit::editingFinished, this, [this, combo] {
            const auto index = matrix_->currentIndex();
            if (index.isValid()) {
                const auto clock = combo == launch_ ? index.row() : index.column();
                combo->setEditText(combo->itemText(clock));
            }
        });
    }
    connect(launch_, &QComboBox::activated, this, [this](int launch) {
        selectRelation(launch, capture_->currentIndex());
    });
    connect(capture_, &QComboBox::activated, this, [this](int capture) {
        selectRelation(launch_->currentIndex(), capture);
    });
    swapClocks_->setObjectName(QStringLiteral("swapRelationClocks"));
    swapClocks_->setText(QStringLiteral("⇄"));
    swapClocks_->setToolTip(tr("Swap launch and capture clocks"));
    swapClocks_->setAccessibleName(swapClocks_->toolTip());
    connect(swapClocks_, &QToolButton::clicked, this, [this] {
        selectRelation(capture_->currentIndex(), launch_->currentIndex());
    });
    evidence_->setObjectName(QStringLiteral("clockRelationEvidence"));
    evidence_->setAccessibleName(tr("Clock relation evidence"));
    evidence_->setOpenLinks(false);
    evidence_->setFixedHeight(evidence_->fontMetrics().lineSpacing() * 4 + 12);
    connect(evidence_, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
        if (link.scheme() != QStringLiteral("opencdc-relation-source"))
            return;
        bool validRevision = false;
        bool validIndex = false;
        const auto revision = link.path().toULongLong(&validRevision);
        const auto index = link.fragment().toULongLong(&validIndex);
        if (!validRevision || revision != evidenceRevision_ || !validIndex || index >= evidenceLinks_.size())
            return;
        const auto& source = evidenceLinks_[static_cast<std::size_t>(index)];
        emit locationActivated(qs(source.file), static_cast<int>(source.line));
    });
    relationLayout->addWidget(evidence_);
    relationPaths_->setObjectName(QStringLiteral("showRelationPaths"));
    relationPaths_->setToolTip(tr("Show CDC paths from the selected launch clock to the selected capture clock"));
    relationFlow_->setObjectName(QStringLiteral("showRelationFlow"));
    relationFlow_->setText(tr("Show in CDC Flows"));
    relationFlow_->setToolTip(tr("Highlight the selected direction's violations and review paths in CDC Flows"));
    relationFlow_->setEnabled(false);
    auto* relationActions = new QHBoxLayout;
    relationActions->addWidget(relationPaths_);
    relationActions->addWidget(relationFlow_);
    relationActions->addStretch(1);
    relationLayout->addLayout(relationActions);
    connect(relationPaths_, &QPushButton::clicked, this, [this] {
        const auto index = matrix_->currentIndex();
        if (index.isValid() && relationPaths_->isEnabled())
            emit pathsRequested(domainsForIndex(index));
    });
    connect(relationFlow_, &QPushButton::clicked, this, [this] {
        const auto index = matrix_->currentIndex();
        if (!index.isValid() || !relationFlow_->isEnabled())
            return;
        const auto pair = domainsForIndex(index);
        showClockFlow({{pair.launch, pair.capture, false}, ClockFlowStatus::All});
    });
    matrix_->setAccessibleName(tr("Clock relations, with launch clocks in rows and capture clocks in columns"));
    matrix_->setSelectionMode(QAbstractItemView::SingleSelection);
    relationLayout->addWidget(matrix_, 1);
    connect(matrix_->selectionModel(), &QItemSelectionModel::currentChanged, this, &ClockView::showRelationEvidence);
    tables_->addTab(relations_, tr("Relations"));
    maxDelayTable_->setModel(maxDelayModel_);
    maxDelayTable_->horizontalHeader()->setResizeContentsPrecision(64);
#else
    tables_->addTab(matrix_, tr("Relations"));
    maxDelayTable_->setColumnCount(static_cast<int>(maxDelayHeaders().size()));
    maxDelayTable_->setHorizontalHeaderLabels(maxDelayHeaders());
#endif
    maxDelayTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    maxDelayTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    makeResizable(maxDelayTable_->horizontalHeader());
    maxDelayTab_ = tables_->addTab(maxDelayTable_, tr("Max-delay limits"));
    split->addWidget(tables_);
#if defined(__APPLE__)
    split->setSizes({140, 320});
#endif
    layout->addWidget(split, 1);

    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
        const int locationColumn = item->data(column, kFileRole).isValid() ? column : 0;
        const QString file = item->data(locationColumn, kFileRole).toString();
        if (!file.isEmpty())
            emit locationActivated(file, item->data(locationColumn, kLineRole).toInt());
    });
#if defined(__APPLE__)
    tree_->installEventFilter(this);
    connect(tree_, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* group) {
        const auto key = group->data(0, kRegisterGroupRole);
        if (key.isValid() && registerGroups_[key.toUInt()].loaded == 0)
            loadClockRegisterPage(group, false);
    });
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (item->data(0, kLoadRegistersRole).toBool())
            loadClockRegisterPage(item->parent(), true);
    });
#endif
    connect(loadUnresolved_, &QPushButton::clicked, this, &ClockView::loadUnresolvedRegisters);
    connect(maxDelayTable_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        if (!result_ || !result_->clocks || index.model() != maxDelayTable_->model())
            return;
        const auto row = static_cast<std::size_t>(index.row());
        const auto& clocks = *result_->clocks;
        if (row >= clocks.maxDelayLimits.size() + clocks.minDelayLimits.size())
            return;
        const auto& source = delayLimitAt(clocks, row).location;
        if (!source.file.empty())
            emit locationActivated(qs(source.file), static_cast<int>(source.line));
    });
    clear();
}

QTableView* ClockView::matrix() const {
    return matrix_;
}

QTableView* ClockView::maxDelayTable() const {
    return maxDelayTable_;
}

#if defined(__APPLE__)
void ClockView::selectClockRow(std::size_t index) {
    if (index >= clockItems_.size())
        return;
    auto* clock = clockItems_[index];
    {
        const QSignalBlocker block(tree_);
        for (auto* parent = clock->parent(); parent; parent = parent->parent())
            parent->setExpanded(true);
    }
    tree_->setCurrentItem(clock);
    tree_->scrollToItem(clock);
}

void ClockView::showClock(clock::ClockId clock) {
    if (!clock.valid() || clock.index() >= clockItems_.size())
        return;
    tables_->setCurrentWidget(topology_);
    topology_->focusClock(clock);
    selectClockRow(clock.index());
}

void ClockView::showClockRelation(const engine::ClockDomainPair& pair) {
    if (std::max(pair.launch.index(), pair.capture.index()) >= clockItems_.size())
        return;
    selectRelation(static_cast<int>(pair.launch.index()), static_cast<int>(pair.capture.index()), true);
}

void ClockView::showClockFlow(const ClockFlowScope& flow) {
    tables_->setCurrentWidget(topology_);
    topology_->focusFlow(flow);
}

const BlackBoxSkipRows* ClockView::blackBoxSkips(BlackBoxClockScope scope) const {
    return topology_->blackBoxSkips(scope);
}

void ClockView::setRelationChoices() {
    const auto labels = clockReviewNames(result_ ? result_->clocks.get() : nullptr);
    const QStringList names(labels.begin(), labels.end());
    const QSignalBlocker blockLaunch(launch_);
    const QSignalBlocker blockCapture(capture_);
    relationNames_->setStringList(names);
    launch_->setEnabled(!names.empty());
    capture_->setEnabled(!names.empty());
    swapClocks_->setEnabled(names.size() > 1);
    if (names.empty()) {
        evidence_->clear();
        evidence_->setPlaceholderText(tr("Clock relation evidence appears after analysis."));
        relationPaths_->setText(tr("Show CDC paths"));
        relationPaths_->setEnabled(false);
        relationFlow_->setEnabled(false);
    }
}

void ClockView::selectRelation(int launch, int capture, bool showTab) {
    const auto index = matrixModel_->index(launch, capture);
    if (!index.isValid())
        return;
    if (showTab)
        tables_->setCurrentWidget(relations_);
    if (matrix_->currentIndex() != index)
        matrix_->setCurrentIndex(index);
    else
        showRelationEvidence(index);
    matrix_->scrollTo(index, QAbstractItemView::PositionAtCenter);
}

void ClockView::showRelationEvidence(const QModelIndex& index) {
    ++evidenceRevision_;
    evidenceLinks_.clear();
    if (!index.isValid() || !result_ || !result_->clocks) {
        evidence_->clear();
        relationPaths_->setEnabled(false);
        relationFlow_->setEnabled(false);
        return;
    }
    const QSignalBlocker blockLaunch(launch_);
    const QSignalBlocker blockCapture(capture_);
    launch_->setCurrentIndex(index.row());
    capture_->setCurrentIndex(index.column());
    launch_->setEditText(launch_->itemText(index.row()));
    capture_->setEditText(capture_->itemText(index.column()));

    const auto& model = *result_->clocks;
    const auto pair = domainsForIndex(index);
    const auto [launch, capture] = pair;
    const auto left = launch_->currentText();
    const auto right = capture_->currentText();
    const auto forwardSources = model.relationSources(launch, capture);
    const auto reverseSources = model.relationSources(capture, launch);
    const bool bothDirections = launch != capture && model.relation(launch, capture) == model.relation(capture, launch) &&
                                model.reason(launch, capture) == model.reason(capture, launch) &&
                                std::ranges::equal(forwardSources, reverseSources);
    const auto renderEvidence = [this](const QString& text, std::span<const SourceLocation> sources) {
        auto part = text.toHtmlEscaped().replace('\n', QStringLiteral("<br>"));
        for (const auto& source : sources) {
            const auto caption = QStringLiteral("%1:%2").arg(QFileInfo(qs(source.file)).fileName()).arg(source.line);
            part += QStringLiteral(" &nbsp;<a href=\"opencdc-relation-source:%1#%2\" title=\"%3\">%4</a>")
                        .arg(evidenceRevision_).arg(evidenceLinks_.size())
                        .arg(qs(source.file).toHtmlEscaped(), caption.toHtmlEscaped());
            evidenceLinks_.push_back(source);
        }
        return part;
    };
    auto details = renderEvidence(clockRelationText(model, launch, capture, left, right, bothDirections), forwardSources);
    if (launch != capture && !bothDirections)
        details += QStringLiteral("<br>") + renderEvidence(clockRelationText(model, capture, launch, right, left), reverseSources);
    evidence_->setHtml(details);
    const auto found = clockPathCounts_.find(pair);
    relationPaths_->setEnabled(found != clockPathCounts_.end());
    relationFlow_->setEnabled(found != clockPathCounts_.end() && found->second.hasFindings);
    if (!result_->cdc)
        relationPaths_->setText(tr("CDC paths unavailable"));
    else if (found == clockPathCounts_.end())
        relationPaths_->setText(tr("No CDC paths"));
    else
        relationPaths_->setText(found->second.total == 1 ? tr("Show 1 CDC path")
                                                        : tr("Show %1 CDC paths").arg(found->second.total));
}

void ClockView::setActiveProject(engine::ReportProjectPaths paths) {
    topology_->setActiveProject(std::move(paths));
}

std::function<void()> ClockView::captureDiagramReturn() const {
    return topology_->captureReturnView();
}

void ClockView::setExportAllowed(bool allowed) {
    topology_->setExportAllowed(allowed);
}
#endif

void ClockView::clear() {
#if defined(__APPLE__)
    topology_->setResult(nullptr);
#endif
    clearTables();
}

void ClockView::clearTables() {
    tree_->clear();
    unresolvedGroup_ = nullptr;
    unresolvedRegisters_.clear();
    result_.reset();
    loadUnresolved_->hide();
#if defined(__APPLE__)
    clockItems_.clear();
    registerGroups_.clear();
    clockPathCounts_.clear();
    matrixModel_->setClocks(nullptr);
    showRelationEvidence({});
    setRelationChoices();
    maxDelayModel_->setClocks(nullptr);
    summary_->setTextInteractionFlags(Qt::NoTextInteraction);
    summary_->setTextFormat(Qt::PlainText);
    summary_->setToolTip({});
#else
    matrix_->clear();
    matrix_->setRowCount(0);
    matrix_->setColumnCount(0);
    maxDelayTable_->setRowCount(0);
#endif
    tables_->setTabVisible(maxDelayTab_, false);
    summary_->setText(tr("No clock analysis result."));
}

void ClockView::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
#if defined(__APPLE__)
    const auto previous = matrix_->currentIndex();
    const auto* before = result_ ? result_->clocks.get() : nullptr;
    const auto* after = result ? result->clocks.get() : nullptr;
    engine::ClockDomainPair retained;
    if (previous.isValid()) {
        retained.launch = correspondingClock(before, after, clock::ClockId{static_cast<std::uint32_t>(previous.row())});
        retained.capture = correspondingClock(before, after, clock::ClockId{static_cast<std::uint32_t>(previous.column())});
    }
#endif
    clearTables();
    result_ = std::move(result);
    if (!result_ || !result_->clocks || !result_->design) {
#if defined(__APPLE__)
        topology_->setResult(result_);
        if (result_) {
            const auto error = std::ranges::find_if(result_->diagnostics, &Diagnostic::isError);
            const bool hasError = error != result_->diagnostics.end();
            const auto action = hasError ? tr("Review errors (%1)").arg(qs(error->code))
                                         : tr("View analysis stages");
            summary_->setTextFormat(Qt::RichText);
            summary_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
            summary_->setText(tr("Clock analysis did not run. <a href=\"analysis-stop\">%1</a>")
                                  .arg(action.toHtmlEscaped()));
            if (hasError)
                summary_->setToolTip(Qt::convertFromPlainText(qs(error->message)));
        }
#else
        summary_->setText(tr("Clock analysis did not run (see Messages)."));
#endif
        return;
    }
    const auto& cm = *result_->clocks;
    const auto& d = *result_->design;
    const std::size_t n = cm.clocks.size();
    if (!cm.maxDelayLimits.empty() || !cm.minDelayLimits.empty()) {
#if defined(__APPLE__)
        maxDelayModel_->setClocks(result_->clocks);
#else
        maxDelayTable_->setRowCount(static_cast<int>(cm.maxDelayLimits.size() + cm.minDelayLimits.size()));
        for (int row = 0; row < maxDelayTable_->rowCount(); ++row) {
            const auto index = static_cast<std::size_t>(row);
            const auto& limit = delayLimitAt(cm, index);
            for (int column = 0; column < maxDelayTable_->columnCount(); ++column) {
                const auto text = delayLimitCell(limit, column, index >= cm.maxDelayLimits.size());
                auto* item = new QTableWidgetItem(text);
                item->setToolTip(text);
                maxDelayTable_->setItem(row, column, item);
            }
        }
#endif
        tables_->setTabText(maxDelayTab_, cm.minDelayLimits.empty() ? tr("Max-delay limits") : tr("Delay limits"));
        tables_->setTabVisible(maxDelayTab_, true);
        fitColumns(maxDelayTable_, 320);
    }

    // Registers per clock (and unresolved ones).
#if defined(__APPLE__)
    clockItems_.resize(n, nullptr);
    auto& clockItems = clockItems_;
    registerGroups_.resize(n + 1); // final entry is the constant-clock group
#else
    std::vector<QTreeWidgetItem*> clockItems(n, nullptr);
    std::vector<std::size_t> shown(n, 0);
#endif
    for (std::size_t i = 0; i < n; ++i) {
        const auto& c = cm.clocks[i];
        auto* item = new QTreeWidgetItem(tree_);
        item->setText(0, qs(c.name));
        if (!c.aliases.empty()) {
            QStringList names;
            for (const auto& a : c.aliases)
                names << qs(a);
            item->setToolTip(0, tr("Also matched by constraints as: %1").arg(names.join(QStringLiteral(", "))));
            item->setText(0, item->text(0) + QStringLiteral("  (") + names.join(QStringLiteral(", ")) + QStringLiteral(")"));
        }
        item->setText(1, qs(std::string(clock::toString(c.kind))));
        item->setText(2, qs(c.sourceName));
        const bool ambiguous = !c.ambiguousBlackBoxSources.empty();
        QString sourceLabel;
        QStringList sources;
        if (!c.blackBoxSources.empty()) {
            const auto& first = c.blackBoxSources.front();
            const bool single = c.blackBoxSources.size() == 1;
            sourceLabel = single ? qs(first.instance)
                                 : tr("%n black-box source(s)", nullptr, static_cast<int>(c.blackBoxSources.size()));
            for (const auto& source : c.blackBoxSources)
                sources << tr("%1 (%2) · %3").arg(qs(source.instance), qs(source.module), qs(source.signalName));
            if (!ambiguous && single && !first.location.file.empty()) {
                sources << tr("Double-click to open the black-box instance");
                setLocation(item, first.location, 2);
            }
        }
        if (ambiguous) {
            sourceLabel = tr("Black-box driver unconfirmed");
            for (const auto& source : c.ambiguousBlackBoxSources)
                sources << tr("Multiple black boxes connect to %1. The driving instance is unconfirmed.")
                               .arg(qs(source.signalName));
            const auto& first = c.ambiguousBlackBoxSources.front();
            if (c.ambiguousBlackBoxSources.size() == 1 && !first.location.file.empty()) {
                sources << tr("Double-click to open the shared signal declaration");
                setLocation(item, first.location, 2);
            }
            auto font = item->font(2);
            font.setBold(true);
            item->setFont(2, font);
        }
        if (!sourceLabel.isEmpty()) {
            item->setText(2, tr("%1 · %2").arg(qs(c.sourceName), sourceLabel));
            item->setToolTip(2, QStringLiteral("<span>%1</span>").arg(
                sources.join(QLatin1Char('\n')).toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
        }
        const bool known = c.periodNs && *c.periodNs > 0;
        item->setText(3, known ? QStringLiteral("%1 ns").arg(*c.periodNs) : QStringLiteral("-"));
        item->setText(4, known ? QStringLiteral("%1 MHz").arg(1000.0 / *c.periodNs, 0, 'g', 4) : QStringLiteral("-"));
        item->setData(0, kClockRole, static_cast<int>(i));
#if defined(__APPLE__)
        item->setData(0, kRegisterGroupRole, static_cast<unsigned>(i));
#endif
        QString regs = QString::number(c.registers());
        if (c.negedgeRegisters)
            regs += tr(" (%1 negedge)").arg(c.negedgeRegisters);
        if (c.gatedRegisters)
            regs += tr(", %1 gated").arg(c.gatedRegisters);
        item->setText(5, regs);
        QString tip = tr("%1 clock").arg(qs(std::string(clock::toString(c.kind))));
        if (c.master.valid())
            tip += tr(", derived from '%1'").arg(qs(cm.clock(c.master).name));
        if (c.periodRatio && !c.periodBasis.empty()) {
            const QString how = tr("%1 \u00d7 %2").arg(qs(c.periodBasis)).arg(*c.periodRatio, 0, 'g', 4);
            tip += tr("; period = %1").arg(how);
            item->setToolTip(3, tr("period = %1").arg(how));
            item->setText(3, item->text(3) + QStringLiteral("  (= %1)").arg(how));
        }
        item->setToolTip(0, tip);
        setLocation(item, c.definedAt);
        clockItems[i] = item;
    }
    auto* constants = new QTreeWidgetItem(tree_, {tr("Constant clock registers")});
    std::size_t constantCount = 0;
#if defined(__APPLE__)
    constants->setData(0, kRegisterGroupRole, static_cast<unsigned>(n));
#endif

    for (std::size_t i = 0; i < d.instances.size(); ++i) {
        const auto& node = d.instances[i];
        const auto& body = d.body(node.body);
        for (std::size_t r = 0; r < body.registers.size(); ++r) {
            const auto& rc = cm.registers.at(static_cast<std::size_t>(node.registerBase) + r);
            if (rc.status == clock::ClockStatus::Unresolved)
                unresolvedRegisters_.push_back({i, r});
#if defined(__APPLE__)
            if (rc.status == clock::ClockStatus::Constant) {
                registerGroups_.back().registers.push_back({{i, r}, ir::Edge::Pos});
                ++constantCount;
                continue;
            }
            for (const auto& ce : rc.clocks)
                registerGroups_[ce.clock.index()].registers.push_back({{i, r}, ce.edge});
#else
            const auto& reg = body.registers[r];
            if (rc.status == clock::ClockStatus::Constant) {
                if (constantCount++ < kRegisterPageSize)
                    addRegisterRow(constants, node, body, reg, rc, std::nullopt);
                continue;
            }
            for (const auto& ce : rc.clocks) {
                const auto k = ce.clock.index();
                if (shown[k]++ >= kRegisterPageSize)
                    continue;
                addRegisterRow(clockItems[k], node, body, reg, rc, ce.edge);
            }
#endif
        }
    }
#if defined(__APPLE__)
    const auto addLoader = [](QTreeWidgetItem* group, std::size_t count) {
        if (count == 0)
            return;
        auto* more = new QTreeWidgetItem(group, {tr("Show %1 registers (%2 total)")
                                                   .arg(std::min(count, kRegisterPageSize)).arg(count)});
        more->setData(0, kLoadRegistersRole, true);
    };
    for (std::size_t k = 0; k < n; ++k)
        addLoader(clockItems[k], registerGroups_[k].registers.size());
#else
    for (std::size_t k = 0; k < n; ++k)
        if (shown[k] > kRegisterPageSize)
            new QTreeWidgetItem(clockItems[k],
                                {tr("... %1 more").arg(shown[k] - kRegisterPageSize)});
#endif
    if (constantCount == 0)
        delete constants;
    else {
        constants->setText(5, QString::number(constantCount));
#if defined(__APPLE__)
        addLoader(constants, constantCount);
#else
        if (constantCount > kRegisterPageSize)
            new QTreeWidgetItem(constants, {tr("... %1 more").arg(constantCount - kRegisterPageSize)});
#endif
    }
    if (!unresolvedRegisters_.empty()) {
        unresolvedGroup_ = new QTreeWidgetItem(tree_, {tr("Unresolved clock registers")});
        unresolvedGroup_->setText(5, QString::number(unresolvedRegisters_.size()));
        loadUnresolvedRegisters();
        unresolvedGroup_->setExpanded(false);
    }

    // Derived clocks (generated, dividers, MMCM/PLL outputs) under their master.
    for (std::size_t i = 0; i < n; ++i) {
        const auto m = cm.clocks[i].master;
        if (!m.valid() || m.index() == i)
            continue;
        bool cycle = false; // a master chain that comes back to this clock
        auto a = m;
        for (std::size_t step = 0; a.valid() && step <= n && !cycle; ++step) {
            cycle = a.index() == i;
            a = cm.clocks[a.index()].master;
        }
        if (cycle)
            continue;
        const int top = tree_->indexOfTopLevelItem(clockItems[i]);
        if (top < 0)
            continue;
        tree_->takeTopLevelItem(top);
        clockItems[m.index()]->insertChild(0, clockItems[i]);
#if defined(__APPLE__)
        // Reveal the derived clock without constructing its master's register rows.
        const QSignalBlocker block(tree_);
#endif
        clockItems[m.index()]->setExpanded(true);
    }

    // Relation matrix.
    std::size_t unknown = 0;
#if defined(__APPLE__)
    if (result_->cdc) {
        for (const auto& path : result_->cdc->paths) {
            const engine::ClockDomainPair pair{path.srcClock.clock, path.dstClock.clock};
            if (!pair.matches(path))
                continue;
            auto& counts = clockPathCounts_[pair];
            ++counts.total;
            counts.hasFindings = counts.hasFindings || clockFlowFindingStatus(path).has_value();
        }
    }
    matrixModel_->setClocks(result_->clocks);
    setRelationChoices();
    if (retained.launch.valid() && retained.capture.valid())
        selectRelation(static_cast<int>(retained.launch.index()), static_cast<int>(retained.capture.index()));
    else if (n > 0)
        selectRelation(0, n > 1 ? 1 : 0);
    topology_->setResult(result_);
    for (std::size_t i = 0; i < n; ++i) {
        const clock::ClockId a{static_cast<std::uint32_t>(i)};
        for (std::size_t j = i + 1; j < n; ++j)
            if (cm.hasUnknownRelation(a, clock::ClockId{static_cast<std::uint32_t>(j)}))
                ++unknown;
    }
    // Base the initial width on headers and the short cell labels without scanning cells.
    auto* header = matrix_->horizontalHeader();
    const int minWidth = matrix_->fontMetrics().horizontalAdvance(QStringLiteral("async")) + 16;
    for (int column = 0; column < header->count(); ++column)
        header->resizeSection(column, std::min(300, std::max(minWidth, header->sectionSizeHint(column))));
#else
    matrix_->setRowCount(static_cast<int>(n));
    matrix_->setColumnCount(static_cast<int>(n));
    QStringList names;
    for (const auto& c : cm.clocks)
        names << qs(c.name);
    matrix_->setHorizontalHeaderLabels(names);
    matrix_->setVerticalHeaderLabels(names);
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < n; ++j) {
            const clock::ClockId a{static_cast<std::uint32_t>(i)};
            const clock::ClockId b{static_cast<std::uint32_t>(j)};
            const auto rel = cm.relation(a, b);
            if (i < j && cm.hasUnknownRelation(a, b))
                ++unknown;
            auto* cell = new QTableWidgetItem(relationShort(rel));
            cell->setBackground(relationColor(rel));
            cell->setForeground(QColor(20, 20, 20));
            cell->setTextAlignment(Qt::AlignCenter);
            cell->setToolTip(tr("%1 → %2: %3\n%4")
                                 .arg(names.at(static_cast<qsizetype>(i)), names.at(static_cast<qsizetype>(j)),
                                      qs(std::string(clock::toString(rel))), qs(cm.reason(a, b))));
            matrix_->setItem(static_cast<int>(i), static_cast<int>(j), cell);
        }
    }
#endif

    summary_->setText(tr("%1 clock(s); %2 of %3 registers resolved; %4 clock pair(s) with unknown relation "
                         "(policy: %5). Matrix rows launch data and columns capture it.")
                          .arg(n)
                          .arg(cm.resolvedRegisters())
                          .arg(cm.registers.size())
                          .arg(unknown)
                          .arg(qs(std::string(engine::toString(result_->project.options.unknownClockRelation)))));
    fitColumns(tree_, 400);
#if !defined(__APPLE__)
    fitColumns(matrix_, 300);
#endif
}

#if defined(__APPLE__)
bool ClockView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tree_ && event->type() == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent*>(event)->key();
        auto* item = tree_->currentItem();
        if ((key == Qt::Key_Return || key == Qt::Key_Enter) && item && item->data(0, kLoadRegistersRole).toBool()) {
            loadClockRegisterPage(item->parent(), true);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ClockView::loadClockRegisterPage(QTreeWidgetItem* group, bool selectFirstNewRow) {
    auto& page = registerGroups_[group->data(0, kRegisterGroupRole).toUInt()];
    if (page.loaded >= page.registers.size())
        return;

    // The load row stays last, following any derived clocks and previously loaded rows.
    const int firstChild = group->childCount() - 1;
    std::unique_ptr<QTreeWidgetItem> more(group->takeChild(firstChild));
    const auto end = std::min(page.loaded + kRegisterPageSize, page.registers.size());
    const auto& design = *result_->design;
    for (; page.loaded < end; ++page.loaded) {
        const auto& [key, edge] = page.registers[page.loaded];
        const auto& node = design.instances[key.instance];
        const auto& body = design.body(node.body);
        const auto& reg = body.registers[key.local];
        const auto& rc = result_->clocks->registers.at(static_cast<std::size_t>(node.registerBase) + key.local);
        const auto clockEdge = rc.status == clock::ClockStatus::Constant ? std::nullopt : std::optional{edge};
        addRegisterRow(group, node, body, reg, rc, clockEdge);
    }
    const auto remaining = page.registers.size() - end;
    if (remaining > 0) {
        more->setText(0, tr("Load %1 more registers (%2 left)")
                             .arg(std::min(remaining, kRegisterPageSize)).arg(remaining));
        group->addChild(more.release());
    }
    if (selectFirstNewRow) {
        auto* first = group->child(firstChild);
        tree_->setCurrentItem(first);
        tree_->scrollToItem(first);
    }
}
#endif

void ClockView::showUnresolvedRegisters() {
    if (!unresolvedGroup_ || unresolvedGroup_->childCount() == 0)
        return;
    unresolvedGroup_->setExpanded(true);
    auto* first = unresolvedGroup_->child(0);
    tree_->setCurrentItem(first);
    tree_->scrollToItem(first);
}

void ClockView::loadUnresolvedRegisters() {
    if (!unresolvedGroup_)
        return;
    const auto first = static_cast<std::size_t>(unresolvedGroup_->childCount());
    const auto end = std::min(first + kRegisterPageSize, unresolvedRegisters_.size());
    const auto& design = *result_->design;
    for (auto i = first; i < end; ++i) {
        const auto& key = unresolvedRegisters_[i];
        const auto& node = design.instances[key.instance];
        const auto& body = design.body(node.body);
        const auto& reg = body.registers[key.local];
        const auto& rc = result_->clocks->registers.at(static_cast<std::size_t>(node.registerBase) + key.local);
        addRegisterRow(unresolvedGroup_, node, body, reg, rc, std::nullopt);
    }
    const auto remaining = unresolvedRegisters_.size() - end;
    loadUnresolved_->setVisible(remaining > 0);
    loadUnresolved_->setText(tr("Load %1 more unresolved registers (%2 left)")
                                 .arg(std::min(remaining, kRegisterPageSize)).arg(remaining));
    if (first > 0 && first < end) {
        unresolvedGroup_->setExpanded(true);
        tree_->scrollToItem(unresolvedGroup_->child(static_cast<int>(first)));
    }
}

} // namespace opencdc::gui
