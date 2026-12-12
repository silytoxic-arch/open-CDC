#include "engine/AnalysisSession.h"
#include "gui/ClockReview.h"

#include <QCoreApplication>
#include <QHash>

#include <algorithm>
#include <ranges>
#include <utility>

namespace opencdc::gui {

std::vector<ClockFamilyMember> clockFamilyMembers(const clock::ClockModel& clocks) {
    const auto count = clocks.clocks.size();
    std::vector<ClockFamilyMember> members(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto parent = clocks.clocks[i].master;
        if (parent.valid() && parent.index() < count)
            members[i].parent = parent;
    }
    std::vector<bool> visited(count);
    std::vector<clock::ClockId> chain;
    for (std::size_t i = 0; i < count; ++i) {
        auto id = clock::ClockId{static_cast<std::uint32_t>(i)};
        while (id.valid() && !members[id.index()].root.valid() && !visited[id.index()]) {
            visited[id.index()] = true;
            chain.push_back(id);
            id = members[id.index()].parent;
        }
        if (id.valid() && !members[id.index()].root.valid()) {
            // Detach only cycle members. A clock outside the cycle keeps its direct source.
            auto cursor = id;
            do {
                auto& member = members[cursor.index()];
                member.root = cursor;
                cursor = std::exchange(member.parent, clock::ClockId{});
            } while (cursor != id);
        }
        for (const auto entry : std::views::reverse(chain)) {
            auto& member = members[entry.index()];
            if (!member.root.valid())
                member.root = member.parent.valid() ? members[member.parent.index()].root : entry;
        }
        chain.clear();
    }
    return members;
}

clock::ClockId correspondingClock(const clock::ClockModel* before, const clock::ClockModel* after, clock::ClockId id) {
    if (!before || !after || !id.valid() || id.index() >= before->clocks.size())
        return {};
    if (before == after)
        return id;
    const auto& original = before->clock(id);
    const auto matches = [&](const clock::Clock& candidate) {
        return candidate.name == original.name && candidate.sourceName == original.sourceName &&
               candidate.kind == original.kind;
    };
    if (std::ranges::count_if(before->clocks, matches) != 1)
        return {};
    clock::ClockId found;
    for (std::size_t i = 0; i < after->clocks.size(); ++i) {
        if (!matches(after->clocks[i]))
            continue;
        if (found.valid())
            return {};
        found = clock::ClockId{static_cast<std::uint32_t>(i)};
    }
    return found;
}

ClockFlowKey clockFlowKey(const cdc::CdcPath& path, const clock::ClockModel* clocks) {
    const auto known = [&](clock::ClockId id) {
        return clocks && id.valid() && id.index() < clocks->clocks.size() ? id : clock::ClockId{};
    };
    return {path.srcUnclocked ? clock::ClockId{} : known(path.srcClock.clock),
            known(path.dstClock.clock), path.srcUnclocked};
}

std::optional<ClockFlowStatus> clockFlowFindingStatus(const cdc::CdcPath& path) {
    if (path.reviewStatus() == cdc::AnalysisStatus::Safe)
        return std::nullopt;
    return path.reviewStatus() == cdc::AnalysisStatus::Violation ? ClockFlowStatus::Violations : ClockFlowStatus::Review;
}

std::optional<ClockFlowKey> correspondingFlow(const clock::ClockModel* before, const clock::ClockModel* after,
                                              ClockFlowKey key) {
    const auto launch = correspondingClock(before, after, key.launch);
    const auto capture = correspondingClock(before, after, key.capture);
    if ((key.launch.valid() && !launch.valid()) || (key.capture.valid() && !capture.valid()))
        return std::nullopt;
    return ClockFlowKey{launch, capture, key.unclocked};
}

std::optional<ClockReviewScope> correspondingClockReview(const clock::ClockModel* before, const clock::ClockModel* after,
                                                        const ClockReviewScope& scope) {
    if (const auto* flow = std::get_if<ClockFlowScope>(&scope)) {
        if (const auto key = correspondingFlow(before, after, flow->key))
            return ClockFlowScope{*key, flow->status};
    } else {
        auto tree = std::get<ClockTreeScope>(scope);
        tree.clock = correspondingClock(before, after, tree.clock);
        if (tree.clock.valid())
            return tree;
    }
    return std::nullopt;
}

std::vector<std::size_t> clockFlowPaths(const engine::AnalysisResult& result, const ClockFlowScope& scope) {
    std::vector<std::size_t> paths;
    if (!result.cdc)
        return paths;
    for (const auto& path : result.cdc->paths) {
        const auto status = clockFlowFindingStatus(path);
        if (status && (scope.status == ClockFlowStatus::All || scope.status == *status) &&
            clockFlowKey(path, result.clocks.get()) == scope.key)
            paths.push_back(path.id);
    }
    return paths;
}

std::vector<std::size_t> clockTreePaths(const engine::AnalysisResult& result, const ClockTreeScope& scope) {
    std::vector<std::size_t> paths;
    if (!result.cdc || !result.clocks || !scope.clock.valid() || scope.clock.index() >= result.clocks->clocks.size())
        return paths;
    const auto family = scope.family ? clockFamilyMembers(*result.clocks) : std::vector<ClockFamilyMember>{};
    if (scope.family && family[scope.clock.index()].root != scope.clock)
        return paths;
    const auto inScope = [&](clock::ClockId id) {
        return id.valid() && (scope.family ? family[id.index()].root : id) == scope.clock;
    };
    for (const auto& path : result.cdc->paths) {
        const auto status = clockFlowFindingStatus(path);
        if (!status || (scope.status != ClockFlowStatus::All && scope.status != *status))
            continue;
        const auto key = clockFlowKey(path, result.clocks.get());
        if (inScope(key.launch) || inScope(key.capture))
            paths.push_back(path.id);
    }
    return paths;
}

std::vector<QString> clockReviewNames(const clock::ClockModel* clocks) {
    if (!clocks)
        return {};
    std::vector<QString> names;
    names.reserve(clocks->clocks.size());
    QHash<QString, int> counts;
    for (const auto& clk : clocks->clocks) {
        names.push_back(QString::fromStdString(clk.name));
        ++counts[names.back()];
    }
    for (std::size_t i = 0; i < names.size(); ++i)
        if (counts.value(names[i]) > 1)
            names[i] = QCoreApplication::translate("ClockTopology", "%1 (#%2)").arg(names[i]).arg(i);
    return names;
}

QString clockFlowEndpointName(const ClockFlowKey& key, bool launch, std::span<const QString> names) {
    const auto id = launch ? key.launch : key.capture;
    if (id.valid() && id.index() < names.size())
        return names[id.index()];
    if (launch && key.unclocked)
        return QCoreApplication::translate("ClockTopology", "Unclocked reset input");
    return launch ? QCoreApplication::translate("ClockTopology", "Unresolved launch clock")
                  : QCoreApplication::translate("ClockTopology", "Unresolved capture clock");
}

namespace {

QString withStatus(QString label, ClockFlowStatus status) {
    if (status == ClockFlowStatus::Violations)
        label += QCoreApplication::translate("ClockTopology", " (%1)")
                     .arg(QCoreApplication::translate("ClockTopology", "Violations only"));
    else if (status == ClockFlowStatus::Review)
        label += QCoreApplication::translate("ClockTopology", " (%1)")
                     .arg(QCoreApplication::translate("ClockTopology", "Review only"));
    return label;
}

} // namespace

QString clockFlowLabel(const ClockFlowScope& scope, std::span<const QString> names) {
    return withStatus(QCoreApplication::translate("ClockTopology", "CDC findings %1 → %2")
                          .arg(clockFlowEndpointName(scope.key, true, names), clockFlowEndpointName(scope.key, false, names)),
                      scope.status);
}

QString clockTreeLabel(const ClockTreeScope& scope, std::span<const QString> names) {
    const auto label = scope.family ? QCoreApplication::translate("ClockTopology", "CDC findings for clock family %1")
                                    : QCoreApplication::translate("ClockTopology", "CDC findings for clock %1");
    return withStatus(label.arg(names[scope.clock.index()]), scope.status);
}

} // namespace opencdc::gui
