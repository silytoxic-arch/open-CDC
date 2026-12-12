#pragma once

#include "engine/AnalysisSession.h"

#include <QAbstractItemModel>

#include <cstdint>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace opencdc::gui {

/// Presents the elaboration tree without constructing a widget item for each instance.
class HierarchyModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    using QAbstractItemModel::QAbstractItemModel;
    enum Role { FileRole = Qt::UserRole, LineRole, PathRole };

    void setResult(std::shared_ptr<const engine::AnalysisResult> result);
    [[nodiscard]] QModelIndex indexForPath(std::string_view hierPath) const;
    /// Returns the corresponding IR instance, if the elaborated row has one.
    [[nodiscard]] ir::InstanceId designInstance(const QModelIndex& index) const;
    [[nodiscard]] QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    [[nodiscard]] QModelIndex parent(const QModelIndex& index) const override;
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    static constexpr auto kRoot = std::numeric_limits<std::size_t>::max();
    struct Node {
        const frontend::InstanceInfo* instance;
        std::size_t parent;
        std::size_t firstChild = 0;
    };
    struct RegisterCount {
        std::size_t count = 0;
        std::uint64_t bits = 0;
    };
    struct InstanceEntry {
        std::size_t treeNode;
        ir::InstanceId designId{};
    };
    struct CdcCount {
        std::size_t paths = 0;
        std::size_t issues = 0;
        std::size_t lastPath = std::numeric_limits<std::size_t>::max();
    };
    void indexDesignInstances(const ir::Design& design);
    void countCdcPaths(const ir::Design& design, const cdc::CdcResult& cdc);
    [[nodiscard]] QModelIndex instanceIndex(std::size_t id) const;

    std::shared_ptr<const engine::AnalysisResult> result_;
    std::vector<Node> nodes_;
    std::unordered_map<std::string_view, InstanceEntry> instances_;
    std::vector<RegisterCount> registersByBody_;
    std::unordered_map<std::string_view, CdcCount> crossings_;
};

} // namespace opencdc::gui
