#pragma once

#include "clock/ClockModel.h"

#include <QString>

#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace opencdc::cdc {
struct CdcPath;
}
namespace opencdc::engine {
struct AnalysisResult;
}

namespace opencdc::gui {

enum class ClockFlowStatus { All, Violations, Review };

struct ClockFlowKey {
    clock::ClockId launch;
    clock::ClockId capture;
    bool unclocked = false;
    auto operator<=>(const ClockFlowKey&) const = default;
};

struct ClockFlowScope {
    ClockFlowKey key;
    ClockFlowStatus status;
};

struct ClockTreeScope {
    clock::ClockId clock;
    bool family;
    ClockFlowStatus status;
};

using ClockReviewScope = std::variant<ClockFlowScope, ClockTreeScope>;

struct ClockFamilyMember {
    clock::ClockId parent;
    clock::ClockId root;
};

struct BlackBoxClockScope {
    clock::ClockId clock;
    bool family;
};

/// Row indices in the skipped storage connections and timed outputs of one analysis.
struct BlackBoxSkipRows {
    std::vector<std::size_t> storage;
    std::vector<std::size_t> outputs;
    [[nodiscard]] std::size_t count() const { return storage.size() + outputs.size(); }
};

[[nodiscard]] std::vector<ClockFamilyMember> clockFamilyMembers(const clock::ClockModel& clocks);

/// Returns a clock only if the previous identity has a unique match.
[[nodiscard]] clock::ClockId correspondingClock(const clock::ClockModel* before, const clock::ClockModel* after,
                                                 clock::ClockId id);
[[nodiscard]] ClockFlowKey clockFlowKey(const cdc::CdcPath& path, const clock::ClockModel* clocks);
[[nodiscard]] std::optional<ClockFlowStatus> clockFlowFindingStatus(const cdc::CdcPath& path);
[[nodiscard]] std::optional<ClockFlowKey> correspondingFlow(const clock::ClockModel* before,
                                                           const clock::ClockModel* after, ClockFlowKey key);
[[nodiscard]] std::optional<ClockReviewScope> correspondingClockReview(const clock::ClockModel* before,
                                                                       const clock::ClockModel* after,
                                                                       const ClockReviewScope& scope);
[[nodiscard]] std::vector<std::size_t> clockFlowPaths(const engine::AnalysisResult& result, const ClockFlowScope& scope);
[[nodiscard]] std::vector<std::size_t> clockTreePaths(const engine::AnalysisResult& result, const ClockTreeScope& scope);
[[nodiscard]] std::vector<QString> clockReviewNames(const clock::ClockModel* clocks);
[[nodiscard]] QString clockFlowEndpointName(const ClockFlowKey& key, bool launch, std::span<const QString> names);
[[nodiscard]] QString clockFlowLabel(const ClockFlowScope& scope, std::span<const QString> names);
[[nodiscard]] QString clockTreeLabel(const ClockTreeScope& scope, std::span<const QString> names);

} // namespace opencdc::gui
