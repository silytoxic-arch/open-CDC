#pragma once

#include "engine/Acceptance.h"
#include "engine/AnalysisSession.h"

#include <QAbstractTableModel>

#include <memory>
#include <optional>
#include <vector>

namespace opencdc::gui {

/// Presents analysis diagnostics in order, plus diagnostics from desktop operations.
class MessageModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    using QAbstractTableModel::QAbstractTableModel;

    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    void append(Diagnostic diagnostic);
    void setFilter(engine::AcceptanceFinding::DiagnosticMatcher matches);
#if defined(__APPLE__)
    void setSearch(QString query, std::optional<Severity> severity);
    [[nodiscard]] bool hasSearch() const { return severity_.has_value() || !query_.isEmpty(); }
    [[nodiscard]] QModelIndex indexForSourceRow(int source, int column) const;
#endif

    [[nodiscard]] int sourceRow(int row) const;
    [[nodiscard]] const Diagnostic* diagnosticAt(int row) const;
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    [[nodiscard]] int analysisCount() const;
    [[nodiscard]] const Diagnostic& sourceDiagnostic(int source) const;
#if defined(__APPLE__)
    [[nodiscard]] bool matchesSearch(const Diagnostic& diagnostic) const;
    void rebuildFilteredRows();

    QString query_;
    std::optional<Severity> severity_;
    engine::AcceptanceFinding::DiagnosticMatcher blocker_ = nullptr;
#endif

    std::shared_ptr<const engine::AnalysisResult> result_;
    std::vector<Diagnostic> additional_;
    std::optional<std::vector<int>> filteredRows_;
};

} // namespace opencdc::gui
