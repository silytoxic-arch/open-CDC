#include "clock/ClockModel.h"

#include "constraints/Sdc.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace opencdc::clock {

namespace {

std::size_t sharedReasonIndex(std::size_t a, std::size_t b) {
    const auto [first, last] = std::minmax(a, b);
    return last * (last + 1) / 2 + first;
}

} // namespace

std::string formatDelayValue(const DelayAssessment& limit) {
    if (!limit.value)
        return {};
    char buffer[64];
    const auto converted = std::to_chars(buffer, buffer + sizeof buffer, *limit.value);
    if (converted.ec != std::errc{})
        return {};
    return std::string(buffer, converted.ptr) + " " + limit.unit;
}

std::string_view toString(ClockKind k) noexcept {
    switch (k) {
        case ClockKind::Primary: return "primary";
        case ClockKind::Constraint: return "constraint";
        case ClockKind::Generated: return "generated";
        case ClockKind::Divider: return "divider";
        case ClockKind::Gated: return "gated";
        case ClockKind::Mux: return "mux";
        case ClockKind::BlackBox: return "black-box";
    }
    return "?";
}

std::string_view toString(ClockRelation r) noexcept {
    switch (r) {
        case ClockRelation::Same: return "same";
        case ClockRelation::Synchronous: return "synchronous";
        case ClockRelation::Asynchronous: return "asynchronous";
        case ClockRelation::Exclusive: return "exclusive";
        case ClockRelation::Unknown: return "unknown";
    }
    return "?";
}

void ClockModel::initRelations() {
    const std::size_t n = clocks.size();
    rel_.assign(n * n, ClockRelation::Unknown);
    relReason_.assign(n * (n + 1) / 2, std::string());
    directionalEvidence_.clear();
    relationSourceLocations_.clear();
    sharedRelationSourceIds_.clear();
    groupConflicts_.clear();
    unverifiedTiming_.clear();
    for (std::size_t i = 0; i < n; ++i) {
        rel_[i * n + i] = ClockRelation::Same;
        relReason_[sharedReasonIndex(i, i)] = "same clock";
    }
}

RelationSourceId ClockModel::registerRelationSources(const SourceLocation& first, const SourceLocation& second) {
    if (!first.valid() && !second.valid())
        return {};
    const RelationSourceId id{static_cast<std::uint32_t>(relationSourceLocations_.size())};
    auto& locations = relationSourceLocations_.emplace_back();
    if (first.valid())
        locations.push_back(first);
    if (second.valid() && second != first)
        locations.push_back(second);
    return id;
}

void ClockModel::setSharedRelationSources(std::size_t pair, RelationSourceId sources) {
    if (sharedRelationSourceIds_.empty() && sources.valid())
        sharedRelationSourceIds_.resize(relReason_.size());
    if (!sharedRelationSourceIds_.empty())
        sharedRelationSourceIds_[pair] = sources;
}

RelationSourceId ClockModel::sharedRelationSources(std::size_t pair) const {
    return sharedRelationSourceIds_.empty() ? RelationSourceId{} : sharedRelationSourceIds_[pair];
}

void ClockModel::setRelation(ClockId a, ClockId b, ClockRelation r, std::string why, RelationSourceId sources) {
    const auto n = clocks.size();
    const auto forward = a.index() * n + b.index();
    const auto reverse = b.index() * n + a.index();
    const auto pair = sharedReasonIndex(a.index(), b.index());
    relReason_[pair] = std::move(why);
    setSharedRelationSources(pair, sources);
    if (!directionalEvidence_.empty()) {
        directionalEvidence_.erase(forward);
        directionalEvidence_.erase(reverse);
    }
    rel_[forward] = r;
    rel_[reverse] = r;
}

void ClockModel::setDirectionalRelation(ClockId source, ClockId destination, ClockRelation r, std::string why,
                                        RelationSourceId sources) {
    const auto index = source.index() * clocks.size() + destination.index();
    const auto pair = sharedReasonIndex(source.index(), destination.index());
    if (source == destination) {
        relReason_[pair] = std::move(why);
        setSharedRelationSources(pair, sources);
    }
    else if (relReason_[pair] == why && sharedRelationSources(pair) == sources)
        directionalEvidence_.erase(index);
    else
        directionalEvidence_.insert_or_assign(index, DirectionalEvidence{std::move(why), sources});
    rel_[index] = r;
}

bool ClockModel::hasUnknownRelation(ClockId a, ClockId b) const {
    return relation(a, b) == ClockRelation::Unknown || relation(b, a) == ClockRelation::Unknown;
}

void ClockModel::setGroupConflict(ClockId a, ClockId b, std::string reason, RelationSourceId sources) {
    groupConflicts_.insert(std::minmax(a, b));
    setRelation(a, b, ClockRelation::Unknown, std::move(reason), sources);
}

bool ClockModel::hasGroupConflict(ClockId a, ClockId b) const {
    return groupConflicts_.contains(std::minmax(a, b));
}

void ClockModel::setUnverifiedTiming(ClockId a, ClockId b, std::string reason, RelationSourceId sources) {
    unverifiedTiming_.emplace(a, b);
    unverifiedTiming_.emplace(b, a);
    setRelation(a, b, ClockRelation::Unknown, std::move(reason), sources);
}

void ClockModel::setDirectionalUnverifiedTiming(ClockId source, ClockId destination, std::string reason,
                                               RelationSourceId sources) {
    unverifiedTiming_.emplace(source, destination);
    setDirectionalRelation(source, destination, ClockRelation::Unknown, std::move(reason), sources);
}

bool ClockModel::permitsSyncInference(ClockId source, ClockId destination) const {
    return !hasGroupConflict(source, destination) && !unverifiedTiming_.contains({source, destination});
}

const SourceLocation* ClockModel::unresolvedClockExceptionAt(
    const ClockEdge& source, const ClockEdge& destination, unsigned checks) const {
    for (const auto& exception : unresolvedScopedClockExceptions) {
        if (!(exception.checks & checks) ||
            (exception.fromEdge && source.edge != *exception.fromEdge) ||
            (exception.toEdge && destination.edge != *exception.toEdge))
            continue;
        const auto confirmed = [](const auto& selection, ClockId id) {
            return selection.any || std::ranges::find(selection.confirmed, id) != selection.confirmed.end();
        };
        const bool from = confirmed(exception.from, source.clock);
        const bool to = confirmed(exception.to, destination.clock);
        if (from && to && !exception.inactive)
            continue;
        if ((from || std::ranges::find(exception.from.possible, source.clock) != exception.from.possible.end()) &&
            (to || std::ranges::find(exception.to.possible, destination.clock) != exception.to.possible.end()))
            return &exception.location;
    }
    return nullptr;
}

bool ClockModel::permitsSyncInference(const ClockEdge& source, const ClockEdge& destination, unsigned checks) const {
    return permitsSyncInference(source.clock, destination.clock) &&
           !unresolvedClockExceptionAt(source, destination, checks);
}

ClockRelation ClockModel::relation(ClockId a, ClockId b) const {
    return rel_.at(a.index() * clocks.size() + b.index());
}

const std::string& ClockModel::reason(ClockId a, ClockId b) const {
    if (const auto it = directionalEvidence_.find(a.index() * clocks.size() + b.index());
        it != directionalEvidence_.end())
        return it->second.reason;
    return relReason_.at(sharedReasonIndex(a.index(), b.index()));
}

std::span<const SourceLocation> ClockModel::relationSources(ClockId source, ClockId destination) const {
    const auto directional = directionalEvidence_.find(source.index() * clocks.size() + destination.index());
    const auto id = directional != directionalEvidence_.end() ? directional->second.sources
        : sharedRelationSources(sharedReasonIndex(source.index(), destination.index()));
    if (!id.valid())
        return {};
    return relationSourceLocations_.at(id.index());
}

std::optional<ClockId> ClockModel::find(std::string_view name) const {
    for (std::size_t i = 0; i < clocks.size(); ++i)
        if (clocks[i].name == name)
            return ClockId{static_cast<std::uint32_t>(i)};
    for (std::size_t i = 0; i < clocks.size(); ++i)
        if (std::ranges::find(clocks[i].aliases, name) != clocks[i].aliases.end())
            return ClockId{static_cast<std::uint32_t>(i)};
    // a pattern (set_input_delay -clock [get_clocks {*DDR3_PLL5*clk[2]}], BrianHG DDR3): the
    // first clock whose name or one of whose aliases matches
    if (name.find_first_of("*?") != std::string_view::npos)
        for (std::size_t i = 0; i < clocks.size(); ++i)
            if (constraints::globMatch(name, clocks[i].name) ||
                std::ranges::any_of(clocks[i].aliases, [&](const std::string& a) { return constraints::globMatch(name, a); }))
                return ClockId{static_cast<std::uint32_t>(i)};
    return std::nullopt;
}

ClockId ClockModel::root(ClockId id) const {
    ClockId cur = id;
    for (std::size_t guard = 0; guard <= clocks.size(); ++guard) {
        const ClockId m = clock(cur).master;
        if (!m.valid())
            return cur;
        cur = m;
    }
    return cur; // master cycle: stop
}

std::optional<double> ClockModel::verifiedPeriod(ClockId id) const {
    const auto period = clock(id).periodNs;
    if (!period || !std::isfinite(*period) || *period <= 0)
        return std::nullopt;
    for (std::size_t depth = 0; depth < clocks.size(); ++depth) {
        const auto& current = clock(id);
        if (!current.masterTimingKnown() || current.generatorPeriodUnverified)
            return std::nullopt;
        if (!current.master.valid())
            return period;
        id = current.master;
    }
    return std::nullopt;
}

std::size_t ClockModel::resolvedRegisters() const {
    return static_cast<std::size_t>(std::ranges::count_if(
        registers, [](const RegisterClocking& r) { return r.status == ClockStatus::Resolved; }));
}

std::size_t ClockModel::unresolvedRegisters() const {
    return registers.size() - resolvedRegisters();
}

bool clockMatches(std::string_view pattern, const Clock& c) {
    if (constraints::globMatch(pattern, c.name))
        return true;
    return std::ranges::any_of(c.aliases, [&](const std::string& a) { return constraints::globMatch(pattern, a); });
}

} // namespace opencdc::clock
