#include "gui/HierarchyModel.h"

#include <QColor>
#include <QString>

namespace opencdc::gui {

void HierarchyModel::setResult(std::shared_ptr<const engine::AnalysisResult> result) {
    beginResetModel();
    nodes_ = decltype(nodes_){};
    instances_ = decltype(instances_){};
    registersByBody_ = decltype(registersByBody_){};
    crossings_ = decltype(crossings_){};
    result_ = result && result->elaboration ? std::move(result) : nullptr;
    if (result_) {
        const auto& elaboration = *result_->elaboration;
        nodes_.reserve(elaboration.instanceCount);
        instances_.reserve(elaboration.instanceCount);
        for (const auto& top : elaboration.topInstances)
            nodes_.push_back({&top, kRoot});
        // Breadth-first keeps the children of each node contiguous.
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            const auto& instance = *nodes_[i].instance;
            instances_.try_emplace(instance.hierPath, InstanceEntry{i});
            nodes_[i].firstChild = nodes_.size();
            for (const auto& child : instance.children)
                nodes_.push_back({&child, i});
        }
        if (result_->design) {
            indexDesignInstances(*result_->design);
            if (result_->cdc)
                countCdcPaths(*result_->design, *result_->cdc);
        }
    }
    endResetModel();
}

void HierarchyModel::indexDesignInstances(const ir::Design& design) {
    registersByBody_.reserve(design.bodies.size());
    for (const auto& body : design.bodies) {
        std::uint64_t bits = 0;
        for (const auto& reg : body.registers)
            bits += reg.q.width();
        registersByBody_.push_back({body.registers.size(), bits});
    }
    for (std::size_t i = 0; i < design.instances.size(); ++i) {
        const auto entry = instances_.find(design.instances[i].hierPath);
        if (entry != instances_.end() && !entry->second.designId.valid())
            entry->second.designId = ir::InstanceId{static_cast<ir::InstanceId::ValueType>(i)};
    }
}

void HierarchyModel::countCdcPaths(const ir::Design& design, const cdc::CdcResult& cdc) {
    for (const auto& path : cdc.paths) {
        const bool issue = path.status == cdc::AnalysisStatus::Violation ||
                           path.status == cdc::AnalysisStatus::PotentialRisk;
        const auto countDestination = [&](std::size_t endpoint) {
            auto id = cdc.nodes.at(endpoint).first.inst;
            while (id.valid()) {
                const auto& instance = design.instance(id);
                auto& count = crossings_[instance.hierPath];
                // A grouped reset may reach several registers under this instance.
                if (count.lastPath == path.id)
                    break;
                count.lastPath = path.id;
                ++count.paths;
                count.issues += issue ? 1 : 0;
                id = instance.parent;
            }
        };
        countDestination(path.dstRegister);
        for (const auto member : path.groupMemberNodes)
            countDestination(member);
    }
}

QModelIndex HierarchyModel::index(int row, int column, const QModelIndex& parent) const {
    if (!hasIndex(row, column, parent))
        return {};
    const auto first = parent.isValid() ? nodes_.at(parent.internalId()).firstChild : 0;
    return createIndex(row, column, static_cast<quintptr>(first + static_cast<std::size_t>(row)));
}

QModelIndex HierarchyModel::parent(const QModelIndex& index) const {
    if (!index.isValid())
        return {};
    return instanceIndex(nodes_.at(index.internalId()).parent);
}

QModelIndex HierarchyModel::indexForPath(std::string_view hierPath) const {
    const auto entry = instances_.find(hierPath);
    return entry == instances_.end() ? QModelIndex{} : instanceIndex(entry->second.treeNode);
}

ir::InstanceId HierarchyModel::designInstance(const QModelIndex& index) const {
    if (!index.isValid() || index.model() != this || index.internalId() >= nodes_.size())
        return {};
    return instances_.at(nodes_[index.internalId()].instance->hierPath).designId;
}

QModelIndex HierarchyModel::instanceIndex(std::size_t id) const {
    if (id == kRoot)
        return {};
    const auto parentId = nodes_.at(id).parent;
    const auto first = parentId == kRoot ? 0 : nodes_.at(parentId).firstChild;
    return createIndex(static_cast<int>(id - first), 0, static_cast<quintptr>(id));
}

int HierarchyModel::rowCount(const QModelIndex& parent) const {
    if (!parent.isValid())
        return result_ ? static_cast<int>(result_->elaboration->topInstances.size()) : 0;
    return parent.column() == 0 ? static_cast<int>(nodes_.at(parent.internalId()).instance->children.size()) : 0;
}

int HierarchyModel::columnCount(const QModelIndex&) const {
    return 5;
}

QVariant HierarchyModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid())
        return {};
    const auto& instance = *nodes_.at(index.internalId()).instance;
    const int column = index.column();
    switch (role) {
        case FileRole: return QString::fromStdString(instance.location.file);
        case LineRole: return static_cast<int>(instance.location.line);
        case PathRole: return QString::fromStdString(instance.hierPath);
        case Qt::ToolTipRole:
            if (column == 0 && !instance.location.file.empty())
                return QString::fromStdString(toString(instance.location));
            if (column == 1)
                return QString::fromStdString(instance.hierPath);
            return {};
        case Qt::TextAlignmentRole:
            return column >= 2 ? QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter) : QVariant{};
        case Qt::ForegroundRole:
            if (column == 4)
                if (const auto it = crossings_.find(instance.hierPath); it != crossings_.end() && it->second.issues > 0)
                    return QColor(0xd0, 0x20, 0x20);
            return {};
        case Qt::DisplayRole: break;
        default: return {};
    }
    if (column == 0)
        return QString::fromStdString(instance.name);
    if (column == 1)
        return QString::fromStdString(instance.definition);
    if (column == 2) {
        const auto id = designInstance(index);
        if (id.valid()) {
            const auto body = result_->design->instance(id).body;
            const auto& count = registersByBody_.at(body.index());
            return QStringLiteral("%1 (%2 bits)").arg(count.count).arg(count.bits);
        }
        return {};
    }
    if (const auto it = crossings_.find(instance.hierPath); it != crossings_.end())
        return QString::number(column == 3 ? it->second.paths : it->second.issues);
    return {};
}

QVariant HierarchyModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal)
        return {};
    if (role == Qt::ToolTipRole) {
        if (section == 3)
            return tr("Distinct CDC paths with a destination in this instance or its descendants");
        if (section == 4)
            return tr("Of those, paths with status violation or potential risk");
    }
    if (role != Qt::DisplayRole)
        return {};
    switch (section) {
        case 0: return tr("Instance");
        case 1: return tr("Module");
        case 2: return tr("Registers");
        case 3: return tr("CDC paths");
        case 4: return tr("Issues");
        default: return {};
    }
}

} // namespace opencdc::gui
