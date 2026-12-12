#pragma once

#include "clock/ClockModel.h"
#include "core/Diagnostic.h"
#include "core/SourceLocation.h"
#include "graph/DesignView.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace opencdc::cdc {

/// Where a crossing starts: a storage element or a design input.
enum class SourceKind : std::uint8_t { Register, Latch, PrimaryInput, BlackBox };

struct SourceNode {
    SourceKind kind = SourceKind::Register;
    std::size_t index = 0;   ///< global register / latch index (Register, Latch)
    graph::BitRef first;     ///< bit 0 of the node's net range (Q or port net)
    std::uint32_t width = 1;
    std::uint32_t elemWidth = 0; ///< memories (unpacked arrays): bits per element; 0 otherwise
    std::string name;        ///< "top.u_tx.data" or "top.u_tx.data[3:0]"
    SourceLocation loc;
};

/// Functional input of the destination register that the crossing enters.
enum class Pin : std::uint8_t { Data, Enable, SyncReset, AsyncReset };

enum class MissingClock : std::uint8_t { Source, Destination, Both };

struct InputBitEvidence {
    /// Inclusive ranges of physical offsets in the source input port.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
    bool complete = true;
};

struct BlackBoxDriver {
    ir::InstanceId parent;
    std::uint32_t child;
    friend bool operator==(const BlackBoxDriver&, const BlackBoxDriver&) = default;
};

struct BlackBoxDriverEvidence {
    std::vector<BlackBoxDriver> drivers;
    bool complete = true;
};

[[nodiscard]] inline bool hasCompleteBlackBoxDriverEvidence(
    const std::optional<BlackBoxDriverEvidence>& evidence) noexcept {
    return evidence && evidence->complete && !evidence->drivers.empty();
}

struct BlackBoxDriverInfo {
    std::string instance;
    std::string_view module;
    const SourceLocation& location;
};

[[nodiscard]] BlackBoxDriverInfo blackBoxDriverInfo(const graph::DesignView& view, const BlackBoxDriver& driver);

/// A skipped dependency, aggregated per source node and destination storage input.
struct SkippedConnection {
    std::uint32_t source;
    std::uint32_t destination;
    std::optional<Pin> pin; ///< absent for a latch's combined data and hold function
    MissingClock missingClock;
    std::optional<InputBitEvidence> inputBits{}; ///< primary input bits that reach this register input
    std::optional<BlackBoxDriverEvidence> blackBoxDrivers{};

    [[nodiscard]] std::string_view pinName() const noexcept;
};

[[nodiscard]] std::string inputBitRangeName(const graph::DesignView& view, const SourceNode& source,
                                             std::uint32_t first, std::uint32_t last);
[[nodiscard]] std::string skippedSourceName(const graph::DesignView* view, const SourceNode& source,
                                            const SkippedConnection& row);
[[nodiscard]] const clock::RegisterClocking* skippedRegisterCapture(const clock::ClockModel* clocks,
                                                                    SourceKind sourceKind,
                                                                    const SourceNode& destination,
                                                                    const SkippedConnection& row) noexcept;
[[nodiscard]] std::string skippedCaptureClocks(const clock::ClockModel& clocks, const clock::RegisterClocking& capture);
[[nodiscard]] std::string skippedCaptureQualifiers(const clock::RegisterClocking& capture);
/// Explain the missing endpoints, retaining a register's actual clock-trace reason.
[[nodiscard]] std::string skippedClockReason(const clock::ClockModel* clocks, const SourceNode& source,
                                             const SourceNode* destination, MissingClock missing);


/// A driver without a clock domain at a bit covered by an effective output delay.
struct SkippedOutputConnection {
    std::uint32_t source;
    std::string port;
    SourceLocation portLocation;
    std::string clock;
    ir::Edge edge;
    SourceLocation constraintLocation;
    bool setup;
    bool hold;
    std::optional<BlackBoxDriverEvidence> blackBoxDrivers{};

    [[nodiscard]] std::string_view edgeName() const noexcept {
        return edge == ir::Edge::Neg ? "falling" : "rising";
    }
    [[nodiscard]] std::string_view checksName() const noexcept {
        return setup && hold ? "setup and hold" : setup ? "setup" : "hold";
    }
};

/// Timed output records name their reference clock. Navigate only to an exact, unique name.
[[nodiscard]] std::optional<clock::ClockId> skippedOutputReferenceClock(const clock::ClockModel* clocks,
                                                                        const SkippedOutputConnection& output);

/// A visible connection at an unknown module's boundary. The module's internal
/// paths and port timing are unavailable. Empty port/signal fields mark an
/// instance with no connected design signal.
struct UncheckedModuleConnection {
    std::string instance;
    std::string module;
    std::string port;
    std::string signal;
    SourceLocation location;
    BlackBoxDriver driver; ///< Instance identity within this analysis.
};

/// One cell output or alias participating in a dependency cut during cone traversal.
struct LoopCutEndpoint {
    ir::InstanceId instance;
    std::variant<std::uint32_t, ir::NetId> cellOrNet;
    std::optional<std::uint32_t> outputBit; ///< empty for a cone computed for the whole cell
};

struct CombinationalLoopCut {
    LoopCutEndpoint dependency;
    LoopCutEndpoint dependent;
};

[[nodiscard]] std::string loopEndpointName(const graph::DesignView& view, const LoopCutEndpoint& endpoint);
[[nodiscard]] const SourceLocation& loopEndpointLocation(const graph::DesignView& view, const LoopCutEndpoint& endpoint);

enum class SyncType : std::uint8_t {
    None,          ///< no synchronizer
    SingleFlop,    ///< one destination flop, its output used directly
    TwoFlop,
    ThreeFlop,
    MultiFlop,     ///< four or more flops
    QualifiedData, ///< data captured under an enable/select driven by a synchronized control signal
    // Stage 5: protocol-level synchronizers (the flop chain is still described by syncStages)
    Toggle,        ///< single-bit toggle (pulse) synchronizer: the source toggles, the destination synchronizes the level
    Gray,          ///< multi-bit Gray-coded value synchronized bit by bit
    Handshake,     ///< data qualified by a synchronized request whose acknowledge returns through a synchronizer
    AsyncFifo,     ///< memory read qualified by a Gray pointer, with Gray pointers synchronized in both directions
    ResetSync,     ///< asynchronous reset captured by a reset synchronizer (asynchronous assert, synchronous release)
};

/// Three-level synchronizer verdict (see docs/architecture.md §6).
enum class SyncStatus : std::uint8_t {
    NotSynchronized,
    StructureRecognized,         ///< structure found, but a necessary condition failed
    NecessaryConditionsVerified, ///< every statically checkable condition holds
    ProtocolUnverified,          ///< necessary conditions hold; protocol conditions remain (listed)
};

enum class AnalysisStatus : std::uint8_t { Safe, NeedsReview, PotentialRisk, Violation };

enum class CrossingClass : std::uint8_t { SingleBitControl, SingleBitData, MultiBitControl, MultiBitData };

[[nodiscard]] std::string_view toString(SourceKind v) noexcept;
[[nodiscard]] std::string_view toString(Pin v) noexcept;
[[nodiscard]] std::string_view toString(MissingClock v) noexcept;
[[nodiscard]] std::string_view toString(SyncType v) noexcept;
[[nodiscard]] std::string_view toString(SyncStatus v) noexcept;
[[nodiscard]] std::string_view toString(AnalysisStatus v) noexcept;
[[nodiscard]] std::string_view toString(CrossingClass v) noexcept;

/// Condition text of the top-level output fanout check (CDC-002, or CDC-006 for asynchronous resets).
inline constexpr std::string_view kConditionNoEarlyOutput =
    "no stage before the minimum synchronizer depth drives a top-level output";

/// A recognized reset chain must not hide other asynchronously loaded bits in its word/group.
inline constexpr std::string_view kConditionResetBitCoverage =
    "all asynchronously loaded register bits belong to a reset synchronizer";
inline constexpr std::string_view kResetCoverageGapNote = "reset synchronization does not cover ";


/// No top-level output observation was retained for this path.
inline constexpr std::uint32_t kNoOutputObservation = static_cast<std::uint32_t>(-1);

/// Independent review required by a lowered minimum synchronization depth.
inline constexpr std::string_view kSingleStageReviewReason =
    "Single-stage synchronization requires external timing and reliability review";

/// Condition text of the register fanout checks (judged by CDC-002).
inline constexpr std::string_view kConditionNoFirstStageFanout = "the first stage drives only the second stage";
inline constexpr std::string_view kConditionNoIntermediateStageFanout = "intermediate stages drive only the next stage";

/// Condition text of the first-stage logic check (judged by CDC-004).
inline constexpr std::string_view kConditionNoGlitchLogic =
    "the crossing enters the first stage without glitch-prone combinational logic";

/// A checked synchronizer condition and its outcome.
struct Condition {
    std::string text;
    bool satisfied = true;
};

/// One element of the reconstructed path, from source to destination.
struct PathStep {
    std::string name;  ///< hierarchical name, or cell description
    std::string kind;  ///< "register", "net", "port", "input", "logic:<op>"
    SourceLocation loc;
};

struct RuleHit {
    std::string ruleId;  ///< "CDC-001"
    Severity severity = Severity::Warning;
    AnalysisStatus status = AnalysisStatus::Violation;
    std::string message;
    std::string waiver;  ///< id of the waiver that covers this hit ("" = not waived)
};

/// Synchronized signals of different synchronizers that meet again in the
/// destination domain (CDC-005).
struct Reconvergence {
    std::string at;                 ///< register or top-level output where the synchronized signals meet
    SourceLocation loc;
    std::uint32_t depth = 0;        ///< register levels after the synchronizer outputs (0 = first reader)
    std::vector<std::size_t> paths; ///< other paths (ids) whose synchronized signals meet there (at most 16 listed)
    std::size_t partners = 0;       ///< number of such paths (may exceed the listed ones)
    bool topLevelOutput = false;
};

/// One clock domain crossing: a source node feeding (some bits of) one pin
/// of one destination register, between unrelated clocks.
struct CdcPath {
    std::size_t id = 0;
    std::uint32_t srcNode = 0;
    std::size_t dstRegister = 0;   ///< global register index
    Pin pin = Pin::Data;

    clock::ClockEdge srcClock;     ///< the pair that makes this a crossing
    clock::ClockEdge dstClock;
    clock::ClockRelation relation = clock::ClockRelation::Unknown;
    std::string srcClockName;
    std::string dstClockName;

    std::string srcName;
    std::string dstName;
    std::string crossingSignal;    ///< first named signal on the destination side
    SourceLocation srcLoc;
    SourceLocation dstLoc;

    std::uint32_t srcBitLo = 0;    ///< source bits involved (hull)
    std::uint32_t srcBitHi = 0;
    std::vector<std::uint32_t> dstBits; ///< destination register bits (offsets into Q) reached
    bool throughLogic = false;     ///< some bit passes combinational logic (other than inverters)
    bool throughSelect = false;    ///< reaches the destination through a mux/index select
    std::uint32_t width = 1;       ///< max(source bits, destination bits)
    std::uint32_t endpointGroupWidth = 0; ///< physical bus width across separate endpoint exception findings
    CrossingClass cls = CrossingClass::SingleBitData;

    SyncType syncType = SyncType::None;
    std::uint32_t syncStages = 0;
    SyncStatus syncStatus = SyncStatus::NotSynchronized;
    std::vector<Condition> conditions;
    std::vector<std::string> unverified;   ///< protocol conditions that cannot be proven statically
    std::vector<std::string> notes;
    std::optional<SourceLocation> unresolvedEndpointException;
    bool fingerprintVerified = true; ///< scoped dependency identity is complete enough for a fingerprint waiver
    bool combinedTimingExceptionCoverage = false; ///< different exceptions jointly cover the analyzed dependencies
    /// A timing exception of the constraints (set_false_path, set_max_delay
    /// -datapath_only) that covers this crossing although its clock relation is
    /// known: "set_false_path (sys_top.sdc:33)". The designer excludes the path
    /// from timing (typically a quasi-static value); the crossing is still
    /// analyzed and reported.
    std::string timingException;
    static constexpr std::string_view timingExceptionJoin = " and ";
    std::size_t timingExceptionSplit = 0; ///< length of the leading clause when setup and hold differ
    [[nodiscard]] bool hasConfirmedTimingExceptionCoverage() const noexcept {
        return !timingException.empty() || combinedTimingExceptionCoverage;
    }
    [[nodiscard]] std::pair<std::string_view, std::string_view> timingExceptionClauses() const noexcept {
        const std::string_view text = timingException;
        if (timingExceptionSplit == 0)
            return {text, {}};
        return {text.substr(0, timingExceptionSplit), text.substr(timingExceptionSplit + timingExceptionJoin.size())};
    }
    std::vector<std::string> syncRegisters;///< chain stages / qualifier, by name

    std::vector<PathStep> steps;

    // Stage 5 facts (filled by the advanced analysis, judged by the rules)
    bool srcUnclocked = false;        ///< asynchronous reset from an input without clock domain (srcClock unused)
    std::size_t groupSize = 1;        ///< asynchronous reset paths: destination registers grouped into this path
    std::vector<std::string> groupMembers; ///< the first grouped destination registers (by name)
    std::vector<std::uint32_t> groupMemberNodes; ///< all destinations after dstRegister, as indices into CdcResult::nodes
    bool sourceMayPulse = false;      ///< single-bit source register without hold: it can pulse for one cycle
    bool bitsCombined = false;        ///< bit-wise synchronized bits are read together by one register
    std::vector<std::size_t> splitWith; ///< other paths synchronizing other bits of the same source register (at most 16 listed)
    std::size_t splitBits = 0;        ///< number of source bits of that register synchronized separately
    std::vector<std::string> mixedClocks; ///< other source clocks combined with this crossing in its logic
    std::vector<Reconvergence> reconvergences;
    std::size_t structure = static_cast<std::size_t>(-1); ///< index into CdcResult::structures, if any

    std::vector<RuleHit> hits;
    [[nodiscard]] bool toggleEventsNeedReview() const noexcept {
        return syncType == SyncType::Toggle && !unverified.empty();
    }
    [[nodiscard]] bool hasUnverifiedProtocol() const noexcept {
        return syncStatus == SyncStatus::ProtocolUnverified || !unverified.empty();
    }

    [[nodiscard]] bool isSingleStageSynchronization() const noexcept {
        return syncStages == 1 && syncType != SyncType::None;
    }
    /// A lowered minimum accepted a single-stage structure or a first-stage external reader.
    bool singleStageReviewRequired = false;
    AnalysisStatus status = AnalysisStatus::Safe; ///< from unresolved conditions and hits that are not waived
    /// Presentation verdict: a clear rule status does not verify independent review assumptions.
    [[nodiscard]] AnalysisStatus reviewStatus() const noexcept {
        return status == AnalysisStatus::Safe && (hasUnverifiedProtocol() || singleStageReviewRequired)
                   ? AnalysisStatus::NeedsReview : status;
    }
    bool waived = false;           ///< every hit of this path is waived
    std::uint32_t outputObservation = kNoOutputObservation; ///< earliest top-level reader (presentation evidence)
    std::string fingerprint;       ///< stable identity of the covered crossing dependencies
};

struct CdcStats {
    std::size_t paths = 0;
    std::size_t synchronized = 0;      ///< synchronizer recognized and necessary conditions hold
    std::size_t unsynchronized = 0;
    std::size_t synchronizers = 0;     ///< distinct recognized flop chains (by first stage register)
    std::size_t unknownRelation = 0;   ///< paths between clocks with unknown relation
    std::size_t excludedNoDomainSources = 0;   ///< distinct source nodes with skipped dependencies
    std::size_t excludedUnclockedDestinations = 0; ///< skipped dependencies from clocked sources
    std::size_t asyncResetCrossings = 0;       ///< (source, register) connections into asynchronous reset pins that cross
    std::size_t resetSynchronizers = 0;        ///< recognized reset synchronizer chains
    std::size_t reconvergencePoints = 0;       ///< registers where synchronized signals reconverge
    std::size_t waivedHits = 0;                ///< rule hits covered by a waiver
    std::size_t combLoops = 0;
    std::size_t outputCrossings = 0;           ///< output ports driven asynchronously to their set_output_delay clock
};

/// A recognized synchronizer structure, possibly spanning several paths
/// (a handshake has a request, an acknowledge and data paths).
struct SyncStructure {
    std::size_t id = 0;
    SyncType type = SyncType::None;
    std::string name;                    ///< main register (first stage, data register, ...)
    std::string srcClock;
    std::string dstClock;
    SyncStatus status = SyncStatus::NotSynchronized;
    std::vector<std::size_t> paths;      ///< path ids
    std::vector<std::string> registers;  ///< registers that make up the structure
    std::vector<std::string> notes;
};

struct WaiverRevision {
    std::string file;       ///< resolved file read by the analysis
    std::string entry;      ///< parsed JSON object, including auxiliary fields
};

/// A waiver as applied to one analysis (stage 7): which hits it covered.
struct WaiverRecord {
    std::string id;
    std::string rule;        ///< rule id or glob ("" = any rule)
    std::string fingerprint; ///< path fingerprint ("" = any)
    std::string source;      ///< glob on the source name ("" = any)
    std::string destination; ///< glob on the destination name ("" = any)
    /// glob on the timing exception covering the path ("" = any path; otherwise
    /// only paths a set_false_path / set_max_delay covers: "*", "*sys_top.sdc:34*")
    std::string timingException;
    std::string reason;
    std::string author;
    std::string expires;     ///< YYYY-MM-DD, "" = never
    SourceLocation loc;      ///< where the waiver is defined
    bool expired = false;    ///< not applied: expiry date passed
    /// Days until the expiry date (0 = expires today), when it is within the
    /// project's warning period; -1 otherwise.
    std::int32_t expiresInDays = -1;
    std::size_t uses = 0;    ///< rule hits it covers
    std::optional<WaiverRevision> revision; ///< the definition shown in the editor
};

/// An output port timed against a clock (set_output_delay) but driven by
/// registers or inputs of an asynchronous or unrelated clock: one record per
/// constraint and driver clock. Reported as CDC-OUTPUT-CLOCK unless waived.
struct OutputCrossing {
    std::vector<std::string> ports;   ///< hierarchical port names
    std::vector<std::string> sources; ///< driving registers / inputs
    std::string outClock;             ///< the set_output_delay clock
    std::string srcClock;             ///< the drivers' clock
    clock::ClockRelation relation = clock::ClockRelation::Unknown;
    SourceLocation loc;               ///< the set_output_delay command
    std::string fingerprint;          ///< stable identity of the covered output dependencies
    std::string waiver;               ///< id of the waiver that covers it, empty if none
    bool fingerprintVerified = true; ///< dependencies are complete enough for a fingerprint waiver
};

/// Register prefix actually observed by one top-level output, independent of receiving-clock timing.
struct ObservedOutputStage {
    std::string name; ///< includes the physical register bit identity
    std::uint32_t node = 0; ///< source node, for the original declaration location
};
/// Effective dependency from the observed register bit to the output bit.
enum class OutputConnection : std::uint8_t { Unknown, Direct, Inverted, Logic };
[[nodiscard]] std::string_view outputConnectionLabel(OutputConnection connection) noexcept;

struct OutputEndpoint {
    std::string name;
    SourceLocation loc;
    OutputConnection connection = OutputConnection::Unknown;
};
struct ObservedOutput {
    std::string name;
    SourceLocation loc;
    std::vector<ObservedOutputStage> stages; ///< prefix ending at the observed stage
    std::vector<OutputEndpoint> otherOutputs{}; ///< other output bits reading this exact register bit
    bool outputsOmitted = false;
    OutputConnection connection = OutputConnection::Unknown;
    /// Searchable beyond the drawing limit, shared by paths observing the same register bit.
    std::shared_ptr<const std::vector<OutputEndpoint>> additionalOutputs{};
};

/// Exact internal-reader examples, tied to the selected reset bit chain.
struct InternalResetReader {
    std::uint32_t node = 0; ///< actual target register; its source position is stored on that node
    std::uint32_t samples = 0;
    Pin pin = Pin::Data;
    std::string stageName; ///< actual source register bit
    std::string clock; ///< empty when the target clock is unresolved or multiple
    bool direct = false;
    bool inverted = false;
    bool equivalentDataSample = false; ///< proven whole-word next-stage synchronous control equivalence
};
struct InternalResetReaders {
    std::vector<InternalResetReader> examples;
    bool omitted = false;
};

/// A direct continuation was found beyond a synchronizer recognition bound.
struct ChainRecognitionLimit {
    std::uint32_t stages = 0;
    std::string lastStage;
    std::string nextStage;
    SourceLocation lastLocation{}; ///< exact physical register, including packed stages
    SourceLocation nextLocation{};
};

/// Presentation dependencies of the selected data qualifier. These are actual
/// register-input dependencies, not a proof of handshake/protocol timing.
struct QualifierRegister {
    std::uint32_t node = 0;
    std::uint32_t bit = 0;
    std::string name;
    std::string clock;
    std::string samplingEdge = "unknown";
};
struct QualifierDependency {
    QualifierRegister source;
    QualifierRegister target;
    Pin pin = Pin::Data;
    bool direct = false;
    bool inverted = false;
};
struct QualifierControl {
    QualifierRegister root;
    std::vector<QualifierRegister> roots; ///< physical eligible taps actually used by the dependency examples
    std::size_t synchronizerPath = 0;
    std::vector<QualifierDependency> dependencies;
    bool complete = true; ///< false if bounded presentation tracing omitted dependencies
};

/// Result of CDC analysis; filled by the analyzer, then by the rule engine.
struct CdcResult {
    std::vector<SourceNode> nodes;
    std::vector<CdcPath> paths;
    std::vector<SyncStructure> structures;
    std::vector<WaiverRecord> waivers; ///< waivers of the project, with their use counts
    std::vector<OutputCrossing> outputs; ///< output ports driven asynchronously to their output delay clock
    std::vector<SkippedConnection> skippedFromUnclockedSources;
    std::vector<SkippedConnection> skippedToUnclockedDestinations;
    std::vector<SkippedOutputConnection> skippedToTimedOutputs;
    std::vector<UncheckedModuleConnection> uncheckedModuleConnections;
    std::vector<CombinationalLoopCut> combinationalLoopCuts;
    CdcStats stats;
    std::unordered_map<std::size_t, InternalResetReaders> internalResetReaders; ///< presentation evidence by path ID
    [[nodiscard]] const InternalResetReaders* internalReadersFor(const CdcPath& path) const noexcept {
        const auto found = internalResetReaders.find(path.id);
        return found == internalResetReaders.end() ? nullptr : &found->second;
    }
    std::unordered_map<std::size_t, ChainRecognitionLimit> resetRecognitionLimits; ///< sparse presentation evidence by path ID
    [[nodiscard]] const ChainRecognitionLimit* resetRecognitionLimitFor(const CdcPath& path) const noexcept {
        const auto found = resetRecognitionLimits.find(path.id);
        return found == resetRecognitionLimits.end() ? nullptr : &found->second;
    }
    std::unordered_map<std::size_t, ChainRecognitionLimit> dataRecognitionLimits; ///< sparse presentation evidence by path ID
    [[nodiscard]] const ChainRecognitionLimit* dataRecognitionLimitFor(const CdcPath& path) const noexcept {
        const auto found = dataRecognitionLimits.find(path.id);
        return found == dataRecognitionLimits.end() ? nullptr : &found->second;
    }
    std::unordered_map<std::size_t, QualifierControl> qualifierControls; ///< sparse presentation evidence
    [[nodiscard]] const QualifierControl* qualifierControlFor(const CdcPath& path) const noexcept {
        const auto found = qualifierControls.find(path.id);
        return found == qualifierControls.end() ? nullptr : &found->second;
    }
    std::vector<ObservedOutput> outputObservations; ///< not part of the machine report schema
    [[nodiscard]] const ObservedOutput* observedOutputFor(const CdcPath& path) const noexcept {
        return path.outputObservation < outputObservations.size() &&
                       !outputObservations[path.outputObservation].stages.empty()
                   ? &outputObservations[path.outputObservation] : nullptr;
    }
};

} // namespace opencdc::cdc
