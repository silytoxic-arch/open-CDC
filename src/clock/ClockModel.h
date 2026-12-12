#pragma once

#include "constraints/TimingBoundary.h"
#include "core/Id.h"
#include "core/SourceLocation.h"
#include "graph/DesignView.h"
#include "ir/Design.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace opencdc::clock {

using ClockId = Id<struct ClockTag>;
using RelationSourceId = Id<struct RelationSourceTag>;

enum class ClockKind : std::uint8_t {
    Primary,     ///< top-level input port reached by register clock pins (not constrained)
    Constraint,  ///< defined by create_clock (port, pin, net, or virtual)
    Generated,   ///< defined by create_generated_clock
    Divider,     ///< register output used as a clock (derived, unconstrained)
    Gated,       ///< clock output whose enable can introduce an independent edge
    Mux,         ///< clock mux output whose select can introduce an independent edge
    BlackBox,    ///< output of an unresolved instance used as a clock
};

[[nodiscard]] std::string_view toString(ClockKind k) noexcept;

enum class MasterTimingIssue : std::uint8_t {
    None, SourcePolarity, AsyncRegister, GateControl, MuxSelection, FixedSource, NonBinarySource, UnresolvedSource,
    CyclicMaster, UnavailableMaster, VendorWaveform, RegisterPeriodConflict, RegisterCapturePeriod
};

struct BlackBoxClockSource {
    std::string signalName;
    std::string instance;
    std::string module;
    SourceLocation location;
};

struct AmbiguousBlackBoxClockSource {
    std::string signalName;
    SourceLocation location; ///< declaration of the shared signal
};

struct Clock {
    std::string name;
    ClockKind kind = ClockKind::Primary;
    graph::BitRef source;              ///< invalid for virtual clocks
    std::string sourceName;            ///< hierarchical name of the source bit
    ClockId master;                    ///< the clock it is derived from, including verified LPF ancestry
    MasterTimingIssue masterTimingIssue = MasterTimingIssue::None;
    [[nodiscard]] bool masterTimingKnown() const noexcept { return masterTimingIssue == MasterTimingIssue::None; }
    [[nodiscard]] bool hasUnavailableSource() const noexcept {
        return masterTimingIssue == MasterTimingIssue::FixedSource || masterTimingIssue == MasterTimingIssue::NonBinarySource;
    }
    std::optional<double> periodNs;
    bool generatorPeriodUnverified = false; ///< declared or inherited period conflicts with modeled generator timing
    /// How the period was obtained for a derived clock: periodNs = basis period
    /// x periodRatio, basis = the master clock's name or "the configured input period"
    /// (CLKIN1_PERIOD and the like, when the input clock has no period).
    std::optional<double> periodRatio;
    std::optional<double> modeledDividerRatio; ///< supplied by the divider model even without a known input period
    std::string periodBasis;
    std::vector<double> waveform;
    SourceLocation definedAt;          ///< constraint line, or declaration of the source net
    std::uint64_t declarationId = 0;   ///< SDC declaration identity, zero for inferred clocks
    std::size_t posedgeRegisters = 0;  ///< registers clocked on the rising edge of this clock
    std::size_t negedgeRegisters = 0;
    std::size_t dualEdgeRegisters = 0; ///< registers counted in both edge totals
    std::size_t gatedRegisters = 0;    ///< of which reached through clock gating
    /// Other names constraints may use: Vivado names an MMCM/PLL output clock
    /// after the net on the output pin ("clk_out1_clk_wiz_0").
    std::vector<std::string> aliases;
    /// Direct opaque output drivers. A constraint may name multiple targets.
    std::vector<BlackBoxClockSource> blackBoxSources{};
    /// Direct signals whose driving black-box instance could not be identified.
    std::vector<AmbiguousBlackBoxClockSource> ambiguousBlackBoxSources{};
    [[nodiscard]] std::size_t registers() const noexcept {
        return posedgeRegisters + negedgeRegisters - dualEdgeRegisters;
    }
};

/// The clock's name or one of its aliases matches the glob pattern.
[[nodiscard]] bool clockMatches(std::string_view pattern, const Clock& c);

enum class ClockRelation : std::uint8_t {
    Same,         ///< the same clock
    Synchronous,  ///< derived from a common source (fixed phase relationship)
    Asynchronous, ///< declared asynchronous (set_clock_groups -asynchronous)
    Exclusive,    ///< declared logically/physically exclusive: never active together
    Unknown,      ///< independent sources and no constraint relating them
};

[[nodiscard]] std::string_view toString(ClockRelation r) noexcept;

struct ClockEdge {
    ClockId clock;
    ir::Edge edge = ir::Edge::Pos;
    friend bool operator==(const ClockEdge&, const ClockEdge&) = default;
};

struct UnresolvedClockException {
    struct Selection {
        std::vector<ClockId> confirmed, possible;
        bool any = false;
    };
    Selection from, to;
    std::optional<ir::Edge> fromEdge, toEdge;
    unsigned checks;
    bool inactive; ///< the delay or the provisional exception cannot be used
    SourceLocation location;
};

enum class ClockStatus : std::uint8_t {
    Resolved,   ///< every traced clock branch is known
    Constant,   ///< clock pin is fixed at a binary level
    Unresolved, ///< at least one clock branch is unknown (reason given)
};

/// How one register (all its bits) is clocked.
struct RegisterClocking {
    std::vector<ClockEdge> clocks; ///< known clock branches, including those of an unresolved register
    ClockStatus status = ClockStatus::Unresolved;
    bool gated = false;            ///< clock passes through gating logic
    bool muxed = false;            ///< clock passes through a clock multiplexer
    std::vector<graph::BitRef> gatingSignals;
    std::string reason;            ///< for Unresolved / Constant, or notes

    [[nodiscard]] bool hasFixedClock() const noexcept {
        return status == ClockStatus::Constant && !gated && !muxed;
    }
};

struct DelayAssessment {
    SourceLocation location;
    std::string from, to;
    std::string unit;
    std::optional<double> value;
    bool clockScope = false;
    bool deferred = false;
    bool clockInclusive = false;
    constraints::TimingBoundary boundary = constraints::TimingBoundary::None;
};

[[nodiscard]] std::string formatDelayValue(const DelayAssessment& limit);

struct MulticycleAssessment {
    struct Selector {
        std::string option;
        std::string selection;
        std::vector<std::string> clocks;
    };

    SourceLocation location;
    std::string scope;
    long long cycles;
    bool hold;
    bool start;
    std::string transition;
    bool matched = true; ///< selector resolution only
    std::vector<Selector> selectors;
};

struct ClockFilterObservation {
    ClockId clock;
    ClockId master;
    bool needsGeneratedDeclaration;
    /// Compare with the retained filter result using names and kind from proposed declarations.
    std::function<bool(std::optional<std::string_view>, bool, std::optional<std::string_view>)> changes;
};

/// Result of clock analysis. Immutable after construction.
class ClockModel {
public:
    std::vector<Clock> clocks;
    /// Timing declarations that terminate clock and constant driver walks.
    std::unordered_map<graph::BitRef, std::vector<ClockId>, graph::BitRefHash> declaredClockSources;
    std::vector<RegisterClocking> registers; ///< indexed by DesignView::globalRegister()
    /// Proven levels of register enable and reset inputs, before pin polarity.
    std::unordered_map<graph::BitRef, ir::Logic, graph::BitRefHash> fixedRegisterControlLevels;
    std::size_t latchCount = 0;               ///< level-sensitive elements (domain not analyzed)
    /// Unambiguous reference clocks and source edges for each parsed I/O delay.
    std::vector<std::optional<ClockEdge>> inputDelayClocks;
    std::vector<std::optional<ClockEdge>> outputDelayClocks;
    /// per path exception (ConstraintSet::pathExceptions): the clocks named
    /// by get_clocks -of_objects on its -from and -to sides
    std::vector<std::pair<std::vector<ClockId>, std::vector<ClockId>>> pathExceptionClocks;
    std::vector<UnresolvedClockException> unresolvedScopedClockExceptions;
    std::unordered_map<std::size_t, std::pair<std::vector<ClockId>, std::vector<ClockId>>> unresolvedEndpointClocks;
    /// Indexed by the discarded Tcl exception scopes. Active exception indices stay unchanged.
    std::unordered_map<std::size_t, std::pair<std::vector<ClockId>, std::vector<ClockId>>> discardedTclEndpointClocks;
    std::vector<std::pair<std::vector<ClockId>, std::vector<ClockId>>> clockExceptionClocks;
    std::vector<bool> inactiveClockExceptions; ///< unresolved limits, indexed by ConstraintSet
    std::vector<bool> inactivePathExceptions;
    std::set<ClockId> deferredTimingInputsWithoutPeriod; ///< missing periods used by retained SDC expressions
    std::set<ClockId> clockFilterInputsWithoutPeriod; ///< missing periods that can change retained filter membership
    std::set<ClockId> tclReadInputsWithoutPeriod; ///< missing ancestor periods of timing properties already read by Tcl
    std::unordered_map<std::uint32_t, std::vector<std::shared_ptr<const ClockFilterObservation>>> clockFiltersByClock;
    std::vector<DelayAssessment> maxDelayLimits;
    std::vector<DelayAssessment> minDelayLimits;
    std::vector<MulticycleAssessment> multicyclePaths;

    void initRelations();
    /// Stores source locations once for use by any number of relation cells.
    [[nodiscard]] RelationSourceId registerRelationSources(const SourceLocation& first, const SourceLocation& second = {});
    void setRelation(ClockId a, ClockId b, ClockRelation r, std::string reason, RelationSourceId sources = {});
    void setDirectionalRelation(ClockId source, ClockId destination, ClockRelation r, std::string reason,
                                RelationSourceId sources = {});
    void setGroupConflict(ClockId a, ClockId b, std::string reason, RelationSourceId sources = {});
    void setUnverifiedTiming(ClockId a, ClockId b, std::string reason, RelationSourceId sources = {});
    void setDirectionalUnverifiedTiming(ClockId source, ClockId destination, std::string reason,
                                        RelationSourceId sources = {});
    /// Timing relationship from the launch clock to the capture clock.
    [[nodiscard]] ClockRelation relation(ClockId source, ClockId destination) const;
    [[nodiscard]] const std::string& reason(ClockId source, ClockId destination) const;
    [[nodiscard]] std::span<const SourceLocation> relationSources(ClockId source, ClockId destination) const;
    [[nodiscard]] bool hasUnknownRelation(ClockId a, ClockId b) const;
    [[nodiscard]] bool hasGroupConflict(ClockId a, ClockId b) const;
    /// Whether a generic policy or period match can infer synchronization for an unknown direction.
    [[nodiscard]] bool permitsSyncInference(ClockId source, ClockId destination) const;
    [[nodiscard]] bool permitsSyncInference(const ClockEdge& source, const ClockEdge& destination, unsigned checks) const;
    [[nodiscard]] const SourceLocation* unresolvedClockExceptionAt(
        const ClockEdge& source, const ClockEdge& destination, unsigned checks) const;

    /// The clock named `name` (or with that alias); a pattern with * or ? matches the first
    /// clock whose name or alias matches it.
    [[nodiscard]] std::optional<ClockId> find(std::string_view name) const;
    [[nodiscard]] const Clock& clock(ClockId id) const { return clocks.at(id.index()); }
    [[nodiscard]] std::optional<double> verifiedPeriod(ClockId id) const;
    /// Root of the master chain (itself for non-derived clocks).
    [[nodiscard]] ClockId root(ClockId id) const;

    [[nodiscard]] std::size_t resolvedRegisters() const;
    [[nodiscard]] std::size_t unresolvedRegisters() const;

private:
    void setSharedRelationSources(std::size_t pair, RelationSourceId sources);
    [[nodiscard]] RelationSourceId sharedRelationSources(std::size_t pair) const;

    std::vector<ClockRelation> rel_;
    /// One reason per unordered pair, including self-relations.
    std::vector<std::string> relReason_;
    std::vector<std::vector<SourceLocation>> relationSourceLocations_;
    /// Compact indices share the same triangular layout as the reasons.
    std::vector<RelationSourceId> sharedRelationSourceIds_;
    struct DirectionalEvidence {
        std::string reason;
        RelationSourceId sources;
    };
    std::unordered_map<std::size_t, DirectionalEvidence> directionalEvidence_;
    std::set<std::pair<ClockId, ClockId>> groupConflicts_;
    std::set<std::pair<ClockId, ClockId>> unverifiedTiming_;
};

} // namespace opencdc::clock
