#pragma once

#include "constraints/TimingBoundary.h"
#include "core/Diagnostic.h"
#include "core/SourceLocation.h"
#include "graph/DesignView.h"

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace opencdc::constraints {

inline constexpr char kUnmodeledClockConstraintCode[] = "CON-UNMODELED-CLOCK-CONSTRAINT";
inline constexpr char kTclClockCollectionCode[] = "CON-TCL-CLOCK-COLLECTION";

[[nodiscard]] inline bool isUnresolvedTclConstraint(const Diagnostic& diagnostic) {
    return diagnostic.code == kTclClockCollectionCode || diagnostic.code.starts_with("CON-TCL-DEFERRED-");
}

enum class ObjectKind : std::uint8_t { Port, Pin, Net, Clock, Cell };

struct ClockQuery;
using ClockQueryRef = std::shared_ptr<const ClockQuery>;
using ClockProperty = std::variant<std::string, double>;
using ClockPropertyLookup = std::function<std::optional<ClockProperty>(const std::string&)>;
using TclClockProperties = std::map<std::string, ClockProperty, std::less<>>;

struct TclClockEvidence {
    std::vector<graph::BitRef> endpoints; ///< physical query endpoints bound to this particular clock
    std::shared_ptr<const TclClockProperties> properties{}; ///< optional captured model properties
};
using TclClockEvidenceRef = std::shared_ptr<const TclClockEvidence>;

struct TclClockMember {
    std::string name;
    graph::BitRef source; ///< valid for identities confirmed by clock analysis
    std::uint64_t declarationId = 0; ///< nonzero for a specific SDC declaration
    TclClockEvidenceRef evidence{};
};

struct TclClockBinding {
    TclClockMember member;
    TclClockProperties properties;
};

struct TclClockBindings {
    std::unordered_map<graph::BitRef, std::shared_ptr<const TclClockBinding>, graph::BitRefHash> endpoints;
    std::set<std::uint64_t> unverifiedDeclaredPeriods;
};

enum class TclClockReadProperty : std::uint8_t {
    Period, Waveform, DutyCycle, Name, Type, IsGenerated, IsUserGenerated, IsVirtual, MasterClock
};
using TclClockNameTargets = std::vector<std::array<std::uint32_t, 3>>;
using TclClockReadValue = std::variant<double, std::vector<double>, std::string, TclClockNameTargets>;

/// Normalize all targets of a declared clock whose name is exposed as Tcl text.
[[nodiscard]] TclClockNameTargets tclClockNameTargets(std::span<const graph::BitRef> sources);

[[nodiscard]] std::string_view tclClockReadPropertyName(TclClockReadProperty property);
[[nodiscard]] std::string_view tclClockType(bool generated, bool virtualClock);

/// The timing value Tcl can observe, in nanoseconds or as a duty percentage.
[[nodiscard]] std::optional<TclClockReadValue> tclClockTimingValue(
    TclClockReadProperty property, double period, std::span<const double> waveform, bool defaultWaveform);
[[nodiscard]] bool tclClockReadValuesMatch(const TclClockReadValue& observed, const TclClockReadValue& current);

/// A clock property exposed to Tcl before subsequent declarations. A physical origin
/// distinguishes an inferred clock from a declaration reusing its display name.
struct TclClockRead {
    std::string name;
    graph::BitRef source;
    bool inferred;
    TclClockReadProperty property;
    TclClockReadValue value; ///< Declared names carry their complete target set.

    friend bool operator<(const TclClockRead& a, const TclClockRead& b) {
        return std::tie(a.name, a.source.inst.value, a.source.net.value, a.source.bit, a.inferred, a.property, a.value) <
               std::tie(b.name, b.source.inst.value, b.source.net.value, b.source.bit, b.inferred, b.property, b.value);
    }
};

/// A design object returned by get_ports / get_pins / get_nets / get_clocks.
struct Object {
    ObjectKind kind = ObjectKind::Net;
    std::string name;                ///< matched name (for clocks: the name pattern)
    std::vector<graph::BitRef> bits; ///< resolved bits (empty for clocks and hierarchical cells)
    std::int32_t item = -1;          ///< cells / pins: resolver table index (register, instance or port)
    bool instance = false;           ///< cells: a hierarchical instance (no bits)
    std::string pin{};               ///< flip-flop pins: C, D, Q, CE, CLR, PRE, R, S (bits: the signal on the pin)
    ir::PortDir direction = ir::PortDir::None; ///< declared direction of a port or instance interface pin
    bool scopedPort = false;          ///< selected as a port relative to a scoped instance
    std::size_t scopeLength = 0;      ///< owner prefix of a port name, including its slash
    ClockQueryRef clockQuery{};        ///< clock collection evaluated after clock tracing
    bool exactClockName = false;       ///< a clock already selected by Tcl iteration
    std::shared_ptr<const std::vector<TclClockMember>> clockMembers{}; ///< Tcl snapshot when selection is known
    graph::BitRef clockSource{};       ///< optional physical identity paired with an exact clock name
    std::uint64_t clockDeclarationId = 0; ///< declaration matched before Tcl continued
    bool physicalClockSelection = false; ///< this selector includes a physical endpoint query
    std::optional<std::uint64_t> clockDeclarationLimit{}; ///< newest declaration visible to a named get_clocks selector
    TclClockEvidenceRef clockEvidence{}; ///< saved query evidence when extracted as an exact object
    [[nodiscard]] bool hasPhysicalClockSnapshot() const noexcept {
        return physicalClockSelection && clockMembers != nullptr;
    }
};

struct ClockQuery {
    std::vector<Object> candidates;
    std::function<bool(std::string_view, std::uint64_t)> nameMatches;
    std::function<std::optional<bool>(const ClockPropertyLookup&)> filter;
    bool includeGenerated = false;
};

enum class PeriodSelection { Single, Minimum, Maximum };
using ClockPeriodLookup = std::function<std::optional<double>(std::span<const Object>, PeriodSelection)>;

struct TimingNumber {
    double value;
    bool integer = false;
};

struct DeferredTimingValue {
    std::function<std::optional<TimingNumber>(const ClockPeriodLookup&)> evaluate;
    unsigned nodes = 1;
    std::vector<std::shared_ptr<const std::vector<Object>>> periodOperands{};
};
using DeferredTimingValueRef = std::shared_ptr<const DeferredTimingValue>;
struct DelayLimit {
    /// A null deferred expression cannot be evaluated by the clock model.
    std::variant<double, DeferredTimingValueRef> value;
    std::string unit = "ns";
    std::string from, to;
};

struct MulticycleSelector {
    std::string option;
    std::string selection;
    std::vector<ClockQueryRef> clockQueries;
};

struct MulticyclePath {
    SourceLocation location;
    std::string scope;
    long long cycles;
    bool hold;
    bool start;
    bool quiet;
    bool partialSelectors = false;
    std::string transition;
    std::vector<MulticycleSelector> selectors;
};

struct DeclaredDelayLimit {
    DelayLimit limit;
    SourceLocation location;
    bool clockScope = false;
    TimingBoundary boundary = TimingBoundary::None;
    std::vector<Object> clockEndpoints{};
};

/// Quartus collections (names with '|' as hierarchy separator, registers
/// named after their HDL signal).
enum class QuartusKind : std::uint8_t {
    Registers, ///< get_registers
    Keepers,   ///< get_keepers: registers and ports
    Nodes,     ///< get_nodes: registers and ports
    Cells,     ///< get_cells: registers and instances
    Pins,      ///< get_pins: instance ports, register pins (clk d q ena clrn prn sclr)
};

enum class QuartusPinSearch { Absolute, Hierarchical, Compatibility };

/// Resolves object patterns against a design. Patterns use Tcl glob syntax
/// (* and ?), '/' (or '.') as hierarchy separator, and an optional bit
/// select suffix: data[3], data[*].
class IObjectResolver {
public:
    IObjectResolver() = default;
    IObjectResolver(const IObjectResolver&) = delete;
    IObjectResolver& operator=(const IObjectResolver&) = delete;
    virtual ~IObjectResolver() = default;

    virtual std::vector<Object> ports(std::string_view pattern, bool nocase) = 0;
    virtual std::vector<Object> scopedPorts(std::string_view, std::string_view, bool) { return {}; }
    /// Individual port bits with their declared indices, for name filtering.
    virtual std::vector<Object> portBits(const Object& port) { return {port}; }
    virtual std::vector<Object> pins(std::string_view pattern, bool hierarchical, bool nocase) = 0;
    virtual std::vector<Object> nets(std::string_view pattern, bool hierarchical, bool nocase) = 0;
    /// Resolve one literal nextpnr name in Yosys' dotted hierarchy spelling.
    virtual std::vector<Object> nextpnrNets(std::string_view) { return {}; }
#if defined(__APPLE__)
    virtual std::vector<Object> netBits(const Object& net) { return {net}; }
    virtual bool netPropertyKnown(std::string_view prop) { return prop == "NAME"; }
    virtual std::optional<std::string> netProperty(const Object& net, std::string_view prop) {
        return prop == "NAME" ? std::optional(net.name) : std::nullopt;
    }
    virtual std::vector<Object> matchingPins(std::string_view, bool, bool,
                                             const std::function<bool(std::string_view)>&) { return {}; }
    virtual std::vector<Object> matchingNets(std::string_view, bool,
                                             const std::function<bool(std::string_view)>&) { return {}; }
#endif
    /// Top-level I/O bits directly connected to a scoped port bit in the requested direction.
    virtual std::vector<graph::BitRef> connectedTopPorts(const graph::BitRef&, ir::PortDir) { return {}; }
    /// Flip-flop cells "<reg>_reg" (bits: Q) and hierarchical instances (no
    /// bits); none by default.
    virtual std::vector<Object> cells(std::string_view /*pattern*/, bool /*hierarchical*/, bool /*nocase*/) {
        return {};
    }
    /// Cells whose full name (or, with `hierarchical`, a trailing part of it)
    /// matches the ECMAScript regular expression; vector registers also match
    /// per bit ("x_reg[3]"). Throws std::regex_error on a bad expression.
    virtual std::vector<Object> cellsRegexp(std::string_view /*regex*/, bool /*hierarchical*/, bool /*nocase*/) {
        return {};
    }
    /// Cells below an instance, matched by name relative to that instance.
    virtual std::vector<Object> scopedCellsRegexp(std::string_view /*scope*/, std::string_view /*regex*/,
                                                  bool /*nocase*/) {
        return {};
    }
    /// Whether cells can have this property (NAME, PARENT, REF_NAME,
    /// ORIG_REF_NAME, IS_SEQUENTIAL, or an HDL attribute present in the design).
    virtual bool cellPropertyKnown(std::string_view /*prop*/) { return false; }
    /// Value of a property of a cell returned by cells(); nullopt if the cell
    /// does not have it (e.g. REF_NAME of a flip-flop).
    virtual std::optional<std::string> cellProperty(const Object& /*cell*/, std::string_view /*prop*/) {
        return std::nullopt;
    }
    /// Clock bits of the flip-flops of a cell (empty for instances).
    virtual std::vector<graph::BitRef> cellClocks(const Object& /*cell*/) { return {}; }
    /// The bits as physical nets: a net that only passes a signal on (through port connections and
    /// assignments) is the net where the signal starts, a top-level input port or the output of a
    /// register or cell. Nextpnr's clock constraints name such nets ("uart_i.sys_clk_i" for the
    /// board clock, "video_clk" for a divider's output).
    virtual std::vector<graph::BitRef> physicalNet(std::vector<graph::BitRef> bits) { return bits; }
    /// Nearest declared clock reached through aliases and inverters, and its polarity at the input bit.
    virtual std::optional<std::pair<graph::BitRef, bool>> clockReferenceSource(
        const graph::BitRef& bit, const std::function<bool(const graph::BitRef&)>& isClockSource) {
        if (isClockSource(bit))
            return std::pair{bit, false};
        return std::nullopt;
    }
    /// Whether every bit is driven by a register or a cell of the design (a clock there is derived
    /// from the clock of that logic).
    virtual bool drivenByLogic(const std::vector<graph::BitRef>& /*bits*/) { return false; }
    virtual bool hasRegisterClockSource(const graph::BitRef&) { return false; }
    virtual bool hasAsynchronousRegisterClock(const graph::BitRef&) { return false; }
    virtual bool hasUnusableClockSource(const graph::BitRef&) { return false; }
    /// The flip-flop cells of a vector register cell, one per bit, named as
    /// Vivado names them ("x_reg[3]"); other cells are returned unchanged.
    virtual std::vector<Object> cellBits(const Object& cell) { return {cell}; }
    /// "instance (definition)" of a black-box instance (a module or IP the
    /// design does not define) whose path the pattern starts with.
    virtual std::optional<std::string> blackBoxContaining(std::string_view /*pattern*/) { return std::nullopt; }

    // Netlist traversal (get_pins/get_nets/get_cells -of_objects)
    /// Pins of a cell: flip-flop pins, or the ports of an instance.
    virtual std::vector<Object> cellPins(const Object& /*cell*/) { return {}; }
    /// Nets on pins (all segments).
    virtual std::vector<Object> pinNets(const Object& /*pin*/) { return {}; }
    /// Flip-flop pins on a net: drivers (Q) and loads (D, C, CE, resets).
    virtual std::vector<Object> netPins(const Object& /*net*/) { return {}; }
    /// Flip-flop loads reached through an instance pin.
    virtual std::vector<Object> portLoads(const Object& /*pin*/) { return {}; }
#if defined(__APPLE__)
    virtual TimingBoundary timingBoundary(const Object&) const { return TimingBoundary::None; }
#endif
    /// The cell of a pin (flip-flop or instance).
    virtual std::vector<Object> pinCells(const Object& /*pin*/) { return {}; }
    /// Quartus-style query. The search mode applies to pin names.
    virtual std::vector<Object> quartus(std::string_view /*pattern*/, QuartusKind /*kind*/, bool /*nocase*/,
                                        QuartusPinSearch /*search*/ = QuartusPinSearch::Absolute) {
        return {};
    }
    /// Pin properties: NAME, REF_PIN_NAME, DIRECTION, IS_LEAF, IS_CLOCK,
    /// IS_ENABLE, IS_PRESET, IS_CLEAR, IS_SET, IS_RESET.
    virtual bool pinPropertyKnown(std::string_view /*prop*/) { return false; }
    /// Definition names of the top-level modules (scoped constraints may be
    /// scoped to the top).
    virtual std::vector<std::string> topModules() { return {}; }
    virtual std::optional<std::string> pinProperty(const Object& /*pin*/, std::string_view /*prop*/) {
        return std::nullopt;
    }
};

/// Resolver over a flattened design (Vivado-style names: instance levels
/// joined with '/', top module name omitted; register pins "<reg>_reg/Q" and
/// "<reg>_reg/C" are mapped to the register output and clock).
class DesignObjectResolver final : public IObjectResolver {
public:
    explicit DesignObjectResolver(const graph::DesignView& view, bool gowinFlatPinPaths = false);
    std::optional<std::string> blackBoxContaining(std::string_view pattern) override;

    std::vector<Object> ports(std::string_view pattern, bool nocase) override;
    std::vector<Object> scopedPorts(std::string_view scope, std::string_view pattern, bool nocase) override;
    std::vector<Object> portBits(const Object& port) override;
    std::vector<graph::BitRef> connectedTopPorts(const graph::BitRef& bit, ir::PortDir direction) override;
    std::vector<Object> pins(std::string_view pattern, bool hierarchical, bool nocase) override;
    std::vector<Object> cells(std::string_view pattern, bool hierarchical, bool nocase) override;
    std::vector<Object> cellsRegexp(std::string_view regex, bool hierarchical, bool nocase) override;
    std::vector<Object> scopedCellsRegexp(std::string_view scope, std::string_view regex, bool nocase) override;
    bool cellPropertyKnown(std::string_view prop) override;
    std::optional<std::string> cellProperty(const Object& cell, std::string_view prop) override;
    std::vector<graph::BitRef> cellClocks(const Object& cell) override;
    std::vector<graph::BitRef> physicalNet(std::vector<graph::BitRef> bits) override;
    std::optional<std::pair<graph::BitRef, bool>> clockReferenceSource(
        const graph::BitRef& bit, const std::function<bool(const graph::BitRef&)>& isClockSource) override;
    bool drivenByLogic(const std::vector<graph::BitRef>& bits) override;
    bool hasRegisterClockSource(const graph::BitRef& bit) override;
    bool hasAsynchronousRegisterClock(const graph::BitRef& bit) override;
    bool hasUnusableClockSource(const graph::BitRef& bit) override;
    std::vector<Object> cellBits(const Object& cell) override;
    std::vector<Object> cellPins(const Object& cell) override;
    std::vector<Object> pinNets(const Object& pin) override;
    std::vector<Object> netPins(const Object& net) override;
    std::vector<Object> portLoads(const Object& pin) override;
#if defined(__APPLE__)
    TimingBoundary timingBoundary(const Object& pin) const override;
#endif
    std::vector<Object> pinCells(const Object& pin) override;
    std::vector<Object> quartus(std::string_view pattern, QuartusKind kind, bool nocase,
                                QuartusPinSearch search = QuartusPinSearch::Absolute) override;
    bool pinPropertyKnown(std::string_view prop) override;
    std::optional<std::string> pinProperty(const Object& pin, std::string_view prop) override;
    std::vector<Object> nets(std::string_view pattern, bool hierarchical, bool nocase) override;
    std::vector<Object> nextpnrNets(std::string_view name) override;
#if defined(__APPLE__)
    std::vector<Object> netBits(const Object& net) override;
    bool netPropertyKnown(std::string_view prop) override;
    std::optional<std::string> netProperty(const Object& net, std::string_view prop) override;
    std::vector<Object> matchingPins(std::string_view scope, bool hierarchical, bool localOnly,
                                     const std::function<bool(std::string_view)>& matches) override;
    std::vector<Object> matchingNets(std::string_view scope, bool hierarchical,
                                     const std::function<bool(std::string_view)>& matches) override;
#endif
    std::vector<std::string> topModules() override;

private:
    struct CellInfo {
        std::string parent;                            ///< instance path, '/'-separated ("" at the top)
        std::string ref;                               ///< instances: definition name
        const std::vector<ir::Attribute>* attrs = nullptr;
        const ir::Register* reg = nullptr;             ///< registers
        ir::InstanceId inst;                           ///< registers
        std::uint32_t qOffset = 0;                     ///< registers: first Q bit of the register (bit of its net)
    };
    /// Pins of register `r` restricted to the Q bits `qbits` (named after `cellName`).
    std::vector<Object> registerPins(std::size_t r, const std::string& cellName, const std::vector<graph::BitRef>& qbits);
    std::string bitCellName(std::size_t r, const graph::BitRef& q) const; ///< "x_reg[3]" or "x_reg"
    void buildLoads();
    std::vector<Object> connectedRegisterPins(const std::vector<graph::BitRef>& bits, bool throughPort);
    void buildInstances();
    struct Named {
        std::string name; ///< full relative name, '/'-separated hierarchy
        graph::BitRef first;
        std::uint32_t width = 1;
        std::int32_t msb = 0;
        std::int32_t lsb = 0;
        bool indexable = false;
        bool vector = false; ///< registers: declared as a vector (Vivado names its flip-flops x_reg[i], also for one bit)
        std::vector<graph::BitRef> explicitBits; ///< for register clock pins (C): one bit
        ir::PortDir direction = ir::PortDir::None;
        std::size_t scopeLength = 0; ///< prefix length of the owning instance, including its slash
        bool arrayElement = false; ///< index is already part of the port name
    };
    /// A whole vector register split into one object per bit ("x_reg[3]").
    std::vector<Object> perBit(const Object& reg);
    std::vector<Object> matchingCellsRegexp(std::string_view regex, bool hierarchical, bool nocase,
                                            std::string_view prefix);
    enum class IndexedMatch { Group, Members };
    std::vector<Object> match(std::span<const Named> items, ObjectKind kind, std::string_view pattern,
                              bool hierarchical, bool nocase, std::string_view scope = {},
                              IndexedMatch indexed = IndexedMatch::Group,
                              QuartusPinSearch search = QuartusPinSearch::Compatibility,
                              bool matchRegisterAliases = false) const;
    std::optional<Object> gowinFlatPin(std::string_view pattern, bool nocase) const;
    void buildNames();      ///< ports, nets and instance pins (on first use)
    void buildRegisters();  ///< "<name>_reg" entries per register (on first register-pin query)

    const graph::DesignView& view_;
    std::unordered_map<graph::BitRef, bool, graph::BitRefHash> unusableClockSources_;
    bool gowinFlatPinPaths_ = false;
    bool namesBuilt_ = false;
    bool registersBuilt_ = false;
    std::vector<Named> ports_;
    std::vector<Named> nets_;
    std::vector<std::string> nextpnrPrefixes_;
#if defined(__APPLE__)
    std::optional<std::set<std::string, std::less<>>> netAttributeNames_;
#endif
    std::vector<Named> pins_;
    /// Lazily index aliases from an instance output bit to its connected top-level outputs.
    std::optional<std::unordered_map<graph::BitRef, std::vector<graph::BitRef>, graph::BitRefHash>> topOutputs_;
    // An empty index marks an ambiguous alias from distinct flattened pins.
    std::map<std::string, std::optional<std::size_t>, std::less<>> gowinPinAliases_;
    std::vector<Named> regs_;      ///< per register: name "<prefix><net>_reg", bits = Q
    std::unordered_map<std::size_t, std::string> registerAliases_;
    std::vector<graph::BitRef> regClock_; ///< clock bit of regs_[i]
    std::vector<CellInfo> regInfo_;       ///< parallel to regs_
    bool instancesBuilt_ = false;
    std::vector<std::string> insts_;      ///< hierarchical instance names (tops excluded)
    std::unordered_map<std::string, std::string> vivadoInsts_; ///< model path -> Vivado's path (OPENCDC_VIVADO_NAME)
    std::vector<CellInfo> instInfo_;      ///< parallel to insts_
    std::set<std::string, std::less<>> attrNames_; ///< upper-case attribute names on registers/instances
    bool loadsBuilt_ = false;
    bool quartusBuilt_ = false;
    std::vector<Named> qregs_;  ///< regs_ with Quartus names ("u|sig", "u|sig[3]"), same order
    std::vector<Named> qpins_;  ///< pins_ with Quartus names, same order
    std::vector<std::string> qinsts_; ///< insts_ with Quartus names
    std::vector<Named> qregsFull_;    ///< qregs_ with "entity:instance" levels ("sync2:u_s|s1_reg")
    std::vector<Named> qpinsFull_;
    std::vector<std::string> qinstsFull_;
    void buildQuartus();
    /// Driver bit -> flip-flop loads: register, pin name, Q bit, local input bit.
    std::map<std::tuple<int, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>,
             std::vector<std::tuple<std::size_t, std::string, graph::BitRef, graph::BitRef>>>
        loads_;
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> regsByNet_; ///< (inst, net) -> regs_ indices
};

/// Tcl glob match (* ? and backslash escape).
[[nodiscard]] bool globMatch(std::string_view pattern, std::string_view text, bool nocase = false);

/// Vivado spelling for an HDL object path with a supported escaped identifier.
[[nodiscard]] std::string vivadoObjectName(const std::string& name);

struct ClockEdgeSelection {
    std::array<std::uint32_t, 3> indices; ///< 1-based rise, fall, and next rise on the master
    std::array<double, 3> shiftsNs{};
};

struct GeneratedClockTiming {
    double periodNs;
    std::vector<double> waveform; ///< empty when the period is known but the waveform is unavailable
    bool nominalPeriod = false;   ///< a ratio whose source waveform cannot be verified
};

struct ClockDef {
    std::string name;
    std::vector<graph::BitRef> sources;  ///< empty = virtual clock
    std::vector<std::string> sourceNames;
    std::optional<double> periodNs;
    std::vector<double> waveform;
    bool add = false;
    // create_generated_clock
    bool generated = false;
    std::vector<graph::BitRef> masterSource;
    bool sourcePinWaveform = false; ///< Quartus interprets waveform options at the -source pin
    std::vector<Object> masterClocks; ///< named clocks or objects from get_clocks -of_objects
    std::optional<ClockEdgeSelection> edgeSelection;
    std::optional<double> dutyCyclePercent;
    std::optional<double> phaseDegrees;
    std::optional<double> offsetNs;
    int divideBy = 1;
    int multiplyBy = 1;
    bool invert = false;
    SourceLocation loc;
    std::uint64_t declarationId = 0;

    /// Resolve timing from the master. Unknown source polarity preserves only a numeric period.
    [[nodiscard]] std::optional<GeneratedClockTiming> timingFromMaster(
        double masterPeriod, std::span<const double> masterWaveform, bool defaultMasterWaveform,
        std::optional<bool> sourceInverted = false) const;
};

enum class GroupKind : std::uint8_t { Asynchronous, LogicallyExclusive, PhysicallyExclusive };

struct ClockGroups {
    std::string name;
    GroupKind kind = GroupKind::Asynchronous;
    std::vector<std::vector<std::string>> groups; ///< clock name patterns, resolved after clock analysis
    /// per group (parallel to `groups`, may be shorter): the clocks on these
    /// nets, pins or ports belong to the group (get_clocks -of_objects)
    std::vector<std::vector<graph::BitRef>> memberBits;
    std::vector<std::vector<ClockQueryRef>> memberQueries;
    SourceLocation loc;
};

/// Clock identities selected during a discarded Tcl evaluation.
struct TclClockSelectionScope {
    std::vector<std::string> names;
    std::vector<graph::BitRef> targets;
};

struct TclClockGroupScope {
    std::vector<TclClockSelectionScope> groups;
    SourceLocation loc;
};

/// set_false_path / set_max_delay -datapath_only between clocks
/// (-from [get_clocks a] -to [get_clocks b]): the crossings from a to b are
/// handled as asynchronous by the designer.
struct ClockException {
    std::string command;                  ///< "set_false_path" / "set_max_delay -datapath_only"
    std::vector<std::string> from;        ///< clock name patterns
    std::vector<std::string> to;
    std::vector<graph::BitRef> fromBits;  ///< get_clocks -of_objects
    std::vector<graph::BitRef> toBits;
    std::vector<ClockQueryRef> fromQueries, toQueries;
    SourceLocation loc;
    std::optional<DelayLimit> maxDelay{};
};

/// Whether the exception names a port or one or more pins of a destination register.
enum class EndpointRole : std::uint8_t { Any, Data, Enable, SyncClear, SyncSet, AsyncClear, AsyncPreset, Port };

struct PathEndpoint {
    graph::BitRef bit; ///< register Q bit (or port)
    EndpointRole role = EndpointRole::Any;
    graph::BitRef control{}; ///< signal on a named asynchronous control pin
    friend bool operator==(const PathEndpoint&, const PathEndpoint&) = default;
};

struct PathWaypoints {
    std::vector<graph::BitRef> bits; ///< net, instance pin or register Q bits
    std::vector<PathEndpoint> registerInputs; ///< owning register bits, distinct from the signal that feeds them
    friend bool operator==(const PathWaypoints&, const PathWaypoints&) = default;
};

struct FalsePathScope {
    static constexpr unsigned Setup = 1;
    static constexpr unsigned Hold = 2;
    static constexpr unsigned Both = Setup | Hold;

    std::optional<ir::Edge> fromEdge, toEdge; ///< edges at the named clocks
    unsigned checks = Both;
    [[nodiscard]] bool isRestricted() const noexcept { return fromEdge || toEdge || checks != Both; }
    friend bool operator==(const FalsePathScope&, const FalsePathScope&) = default;
};

/// set_false_path / set_max_delay -datapath_only between registers, pins,
/// ports or clocks, including false paths limited to clock edges or timing checks
/// (-from [get_cells a_reg] -to [get_cells b_reg], -from <clock> -to
/// <registers>, -to <reset pins> alone): the designer has constrained these
/// crossings; their clock relation counts as asynchronous. An empty side
/// (no -from or no -to) matches everything.
struct PathException {
    std::string command;
    std::vector<graph::BitRef> from;  ///< register Q bits or top-level input ports
    std::vector<graph::BitRef> fromPins; ///< instance pins that the dependency must traverse
    std::vector<PathEndpoint> to;     ///< port bits or register Q bits with the pins named
    std::vector<std::string> fromClocks; ///< clock name patterns
    std::vector<std::string> toClocks;
    std::vector<graph::BitRef> fromClockBits; ///< get_clocks -of_objects
    std::vector<graph::BitRef> toClockBits;
    std::vector<ClockQueryRef> fromClockQueries, toClockQueries;
    FalsePathScope scope;
    [[nodiscard]] bool hasFrom() const noexcept {
        return !from.empty() || !fromPins.empty() || !fromClocks.empty() || !fromClockBits.empty() || !fromClockQueries.empty();
    }
    [[nodiscard]] bool hasTo() const noexcept {
        return !to.empty() || !toClocks.empty() || !toClockBits.empty() || !toClockQueries.empty();
    }
    SourceLocation loc;
    std::optional<DelayLimit> maxDelay{};
    std::vector<PathWaypoints> through; ///< ordered waypoints, alternatives within each group
};

/// Evidence from a provisional timing exception, never applied as a cut.
struct TclPathExceptionScope {
    PathException path;
    TclClockSelectionScope from, to;
    bool anyFrom, anyTo;

    [[nodiscard]] bool hasEndpoints() const noexcept {
        return !path.from.empty() || !path.fromPins.empty() || !path.to.empty() || !path.through.empty();
    }
};

/// set_input_delay -clock <clk> <ports>: assigns input ports to a clock
/// domain for CDC analysis. Deferred values must resolve to a finite number.
struct InputDelay {
    static constexpr unsigned MinSlots = 0b0011;
    static constexpr unsigned MaxSlots = 0b1100;
    static constexpr unsigned RiseSlots = 0b0101;
    static constexpr unsigned FallSlots = 0b1010;
    static constexpr unsigned AllSlots = MinSlots | MaxSlots;

    [[nodiscard]] static constexpr unsigned checksForSlots(unsigned slots) noexcept {
        return (slots & MaxSlots ? FalsePathScope::Setup : 0u) | (slots & MinSlots ? FalsePathScope::Hold : 0u);
    }

    std::string clock;                 ///< clock name (resolved after clock analysis)
    std::vector<graph::BitRef> clockBits; ///< -clock [get_clocks -of_objects ...]: the clock on these bits
    ClockQueryRef clockQuery;
    std::optional<graph::BitRef> referencePin; ///< -reference_pin: the pin or port where the clock is observed
    std::string referenceName;
    std::optional<graph::BitRef> lpfLaunchClock; ///< CLKNET/CLKPORT when CLKOUT specifies the observation point
    std::vector<graph::BitRef> bits;
    std::vector<std::string> portNames;
    bool clockFall = false;
    bool add = false;
    unsigned slots = AllSlots;          ///< one bit per min/max and rising/falling data transition
    SourceLocation loc;
    std::optional<DeferredTimingValueRef> deferredValue; ///< null expression means the value is unavailable
};

/// set_output_delay -clock <clk> <ports>: the clock the receiver of these
/// output ports samples them with (delay values are not used). The drivers
/// of the ports must be synchronous to it.
using OutputDelay = InputDelay;

struct PortDelayTarget {
    graph::BitRef bit;
    unsigned slots;
};

struct PortDelayReference {
    std::string clock;
    graph::BitRef source;
    ir::Edge edge;
    std::optional<graph::BitRef> pin;
};

/// Previously effective I/O timing retained as review evidence during Tcl replay.
struct TclIoDelayScope {
    std::vector<PortDelayTarget> targets;
    SourceLocation loc;
    PortDelayReference reference;
    bool input;
};

struct TclReplayScopes {
    std::vector<TclClockGroupScope> groups;
    std::vector<TclPathExceptionScope> exceptions;
    std::vector<TclIoDelayScope> ioDelays;
};

/// Matched I/O delay endpoints without an explicit clock or reference pin.
struct UnreferencedPortDelay {
    ir::PortDir direction;
    std::vector<graph::BitRef> bits;
    SourceLocation loc;
    bool quiet;
    unsigned slots = InputDelay::AllSlots;
    std::optional<DeferredTimingValueRef> deferredValue;
};

/// The subset of SDC/XDC that clock and CDC analysis use.
struct ConfiguredIpClock {
    double periodNs;
    SourceLocation loc;
};

/// Evidence retained for a declaration after its replacement.
struct RetiredClock {
    std::vector<graph::BitRef> sources;
    std::optional<double> verifiedPeriod;
    bool generated;
};

struct ConstraintSet {
    /// Verified periods of opaque PCIe user-clock outputs, independent of the reference clocks.
    std::unordered_map<graph::BitRef, ConfiguredIpClock, graph::BitRefHash> configuredIpClocks;
    std::vector<ClockDef> clocks;
    std::unordered_map<std::uint64_t, RetiredClock> retiredClocks;
    std::map<std::string, SourceLocation, std::less<>> fitterJtagClocks; ///< declarations on a TCK port absent from RTL
    std::vector<ClockGroups> groups;
    TclReplayScopes discardedTclScopes;
    std::vector<InputDelay> inputDelays;
    std::vector<OutputDelay> outputDelays;
    std::vector<UnreferencedPortDelay> unreferencedPortDelays;
    std::vector<ClockException> clockExceptions;
    std::vector<PathException> pathExceptions;
    std::vector<DeclaredDelayLimit> clockInclusiveMaxDelays;
    std::vector<DeclaredDelayLimit> boundaryMaxDelays;
    std::vector<DeclaredDelayLimit> minDelays;
    std::vector<MulticyclePath> multicyclePaths;
    bool hasVivadoMulticycles = false;
    bool hasSkippedClockGroups = false; ///< a clock group command could not be parsed or applied by the reader
    std::map<std::string, int> ignoredCommands; ///< command -> occurrences (reported, not applied)
    std::vector<std::filesystem::path> files;
    bool quartus = false; ///< explicitly selected or detected from a Quartus-only command
    std::uint64_t lastClockDeclarationId = 0;
    std::map<TclClockRead, std::uint64_t> tclClockReads; ///< declaration count at first use
};

struct PortFalsePathCoverage {
    std::unordered_map<graph::BitRef, unsigned, graph::BitRefHash> input, output;
};

/// Unqualified endpoint false paths that cover complete setup or hold checks.
[[nodiscard]] PortFalsePathCoverage portFalsePathCoverage(const ConstraintSet& constraints,
                                                         const CancellationToken& cancel);

/// Check omitted references after all constraint files and their exceptions have been read.
void reportUnreferencedPortDelays(const ConstraintSet& constraints, const graph::DesignView& view,
                                 DiagnosticSink& sink, const CancellationToken& cancel);

/// Read declarative Vivado PCIe configuration files without evaluating Tcl.
bool readVivadoIpClockConfigs(const std::vector<std::filesystem::path>& files, const graph::DesignView& view,
                               ConstraintSet& out, DiagnosticSink& sink, const CancellationToken& cancel);

struct SdcOptions {
    /// Directories searched for relative `source` paths after the directory
    /// of the file that runs `source` (e.g. the directory Quartus or Vivado
    /// runs the scripts from).
    std::vector<std::filesystem::path> sourceDirs;
    /// The constraints of a Quartus project: a plain name where an object is
    /// expected (set_false_path -to {cfg[*]}) is a collection of keepers, as
    /// Quartus reads it. Plain names with '|' (Quartus hierarchy) are read so in
    /// any project.
    bool quartus = false;
    const CancellationToken* cancellation = nullptr;
    /// Checks the RTL of a generated clock before its timing is used in Tcl.
    /// The indices name the generated clock and its master in the current set.
    std::function<bool(const ConstraintSet&, std::size_t, std::size_t)> unverifiedClockControl = {};
    /// Supplies proven connected clocks after tracing the current declarations.
    std::function<TclClockBindings(const ConstraintSet&)> traceClockBindings = {};
    const std::set<TclClockRead>* invalidatedClockReads = nullptr;
    bool deferAllClockReads = false;
};

/// Reads the constraint files of one analysis into one ConstraintSet. All
/// files share one Tcl interpreter, as in Vivado and Quartus: variables and
/// procedures defined in one file are visible in the files read after it.
/// Diagnostics: CON-PARSE, CON-OPEN, CON-INCLUDE-CYCLE, CON-INCLUDE-DEPTH, CON-UNKNOWN-OPTION, CON-UNSUPPORTED-OPTION,
/// CON-UNSUPPORTED-COMMAND, CON-UNKNOWN-COMMAND, CON-UNMATCHED, CON-IGNORED,
/// CON-DUPLICATE-CLOCK, CON-CLOCK-GROUP-CONTINUATION.
class SdcReader {
public:
    SdcReader(IObjectResolver& resolver, ConstraintSet& out, DiagnosticSink& sink, SdcOptions options = {});
    SdcReader(const SdcReader&) = delete;
    SdcReader& operator=(const SdcReader&) = delete;
    ~SdcReader();

    /// Interprets SDC/XDC text (a Tcl subset) named `fileName` (a path when
    /// it runs `source` with relative paths).
    void parse(std::string_view text, const std::string& fileName);
    /// Reads and interprets a file. Returns false if it cannot be read.
    bool readFile(const std::filesystem::path& file);
    /// Reads a scoped constraint file (Vivado read_xdc -ref <module>): it is
    /// run once in every instance of `scopeRef`, with names relative to the
    /// instance; get_ports names the instance's ports.
    bool readFile(const std::filesystem::path& file, const std::string& scopeRef);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// One file with its own interpreter (see SdcReader).
void parseSdc(std::string_view text, const std::string& fileName, IObjectResolver& resolver, ConstraintSet& out,
              DiagnosticSink& sink);

/// Reads one file with its own interpreter (see SdcReader). Returns false if
/// the file cannot be read.
bool readSdcFile(const std::filesystem::path& file, IObjectResolver& resolver, ConstraintSet& out,
                 DiagnosticSink& sink);

} // namespace opencdc::constraints
