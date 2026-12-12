#include "gui/MessageModel.h"

#include <QString>

#if defined(__APPLE__)
#include <algorithm>
#endif

namespace opencdc::gui {

namespace {

QString severityText(Severity severity) {
    switch (severity) {
        case Severity::Info: return QObject::tr("Info");
        case Severity::Warning: return QObject::tr("Warning");
        case Severity::Error: return QObject::tr("Error");
        case Severity::Fatal: return QObject::tr("Fatal");
    }
    return {};
}

} // namespace

void MessageModel::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
    beginResetModel();
    result_ = std::move(result);
    additional_.clear();
#if defined(__APPLE__)
    blocker_ = nullptr;
    rebuildFilteredRows();
#else
    filteredRows_.reset();
#endif
    endResetModel();
}

void MessageModel::append(Diagnostic diagnostic) {
#if defined(__APPLE__)
    if (blocker_ || !matchesSearch(diagnostic)) {
        additional_.push_back(std::move(diagnostic));
        return;
    }
#endif
    const auto source = analysisCount() + static_cast<int>(additional_.size());
    const auto row = rowCount();
    beginInsertRows({}, row, row);
    additional_.push_back(std::move(diagnostic));
    if (filteredRows_)
        filteredRows_->push_back(source);
    endInsertRows();
}

void MessageModel::setFilter(engine::AcceptanceFinding::DiagnosticMatcher matches) {
#if defined(__APPLE__)
    if (blocker_ == matches)
        return;
    beginResetModel();
    blocker_ = matches;
    rebuildFilteredRows();
    endResetModel();
#else
    if (!matches && !filteredRows_)
        return;
    std::optional<std::vector<int>> rows;
    if (matches) {
        rows.emplace();
        const auto count = analysisCount();
        for (int i = 0; i < count; ++i)
            if (matches(result_->diagnostics[static_cast<std::size_t>(i)]))
                rows->push_back(i);
    }
    beginResetModel();
    filteredRows_ = std::move(rows);
    endResetModel();
#endif
}

#if defined(__APPLE__)
void MessageModel::setSearch(QString query, std::optional<Severity> severity) {
    query = query.trimmed();
    if (query_ == query && severity_ == severity)
        return;
    // Only reuse rows if the new predicates imply the old ones. For an
    // extended query, use ASCII prefixes so Unicode matching stays with Qt.
    const bool refine = !blocker_ && filteredRows_ && (!severity_ || severity_ == severity) &&
                        (query_.isEmpty() || query == query_ ||
                         (query.startsWith(query_) &&
                          std::ranges::all_of(query, [](QChar c) { return c.unicode() < 0x80; })));
    query_ = std::move(query);
    severity_ = severity;
    if (blocker_)
        return;
    beginResetModel();
    if (refine)
        std::erase_if(*filteredRows_, [this](int source) { return !matchesSearch(sourceDiagnostic(source)); });
    else
        rebuildFilteredRows();
    endResetModel();
}

QModelIndex MessageModel::indexForSourceRow(int source, int column) const {
    if (!filteredRows_)
        return index(source, column);
    const auto& rows = *filteredRows_;
    const auto iter = std::ranges::lower_bound(rows, source);
    return iter != rows.end() && *iter == source ? index(static_cast<int>(iter - rows.begin()), column) : QModelIndex{};
}

bool MessageModel::matchesSearch(const Diagnostic& diagnostic) const {
    if (severity_ && diagnostic.severity != *severity_)
        return false;
    if (query_.isEmpty())
        return true;
    const auto contains = [this](const std::string& text) {
        return QString::fromStdString(text).contains(query_, Qt::CaseInsensitive);
    };
    return contains(diagnostic.code) || contains(diagnostic.message) ||
           std::ranges::any_of(diagnostic.notes, contains) || contains(diagnostic.location.file);
}

void MessageModel::rebuildFilteredRows() {
    if (!blocker_ && !hasSearch()) {
        filteredRows_.reset();
        return;
    }
    auto& rows = filteredRows_.emplace();
    const auto count = analysisCount();
    for (int i = 0; i < count; ++i) {
        const auto& diagnostic = result_->diagnostics[static_cast<std::size_t>(i)];
        if (blocker_ ? blocker_(diagnostic) : matchesSearch(diagnostic))
            rows.push_back(i);
    }
    if (!blocker_) {
        for (std::size_t i = 0; i < additional_.size(); ++i)
            if (matchesSearch(additional_[i]))
                rows.push_back(count + static_cast<int>(i));
    }
}
#endif

int MessageModel::analysisCount() const {
    return result_ ? static_cast<int>(result_->diagnostics.size()) : 0;
}

int MessageModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid())
        return 0;
    return filteredRows_ ? static_cast<int>(filteredRows_->size())
                         : analysisCount() + static_cast<int>(additional_.size());
}

int MessageModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : 4;
}

int MessageModel::sourceRow(int row) const {
    if (row < 0 || row >= rowCount())
        return -1;
    return filteredRows_ ? (*filteredRows_)[static_cast<std::size_t>(row)] : row;
}

const Diagnostic* MessageModel::diagnosticAt(int row) const {
    const auto source = sourceRow(row);
    return source < 0 ? nullptr : &sourceDiagnostic(source);
}

const Diagnostic& MessageModel::sourceDiagnostic(int source) const {
    const auto count = analysisCount();
    if (source < count)
        return result_->diagnostics[static_cast<std::size_t>(source)];
    return additional_[static_cast<std::size_t>(source - count)];
}

QVariant MessageModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || (role != Qt::DisplayRole && !(role == Qt::ToolTipRole && index.column() == 2)))
        return {};
    const auto* diagnostic = diagnosticAt(index.row());
    if (!diagnostic)
        return {};
    switch (index.column()) {
        case 0: return severityText(diagnostic->severity);
        case 1: return QString::fromStdString(diagnostic->code);
        case 2: {
            QString message = QString::fromStdString(diagnostic->message);
            for (const auto& note : diagnostic->notes)
                message += QStringLiteral("\n  note: ") + QString::fromStdString(note);
            return message;
        }
        case 3: return QString::fromStdString(toString(diagnostic->location));
        default: return {};
    }
}

QVariant MessageModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
        case 0: return tr("Severity");
        case 1: return tr("Code");
        case 2: return tr("Message");
        case 3: return tr("Location");
        default: return {};
    }
}

} // namespace opencdc::gui
