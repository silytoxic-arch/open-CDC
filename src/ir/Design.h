#pragma once

#include "core/Id.h"
#include "core/SourceLocation.h"
#include "ir/Const.h"
#include "ir/SigSpec.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace opencdc {
class CancellationToken;
}

namespace opencdc::ir {

using ModuleId = Id<struct ModuleTag>;     ///< unique elaborated module body
using InstanceId = Id<struct InstanceTag>; ///< node of the instance tree
using RegisterAliasId = Id<struct RegisterAliasTag>; ///< optional constraint name in a ModuleBody

enum class PortDir : std::uint8_t { None, In, Out, InOut };
enum class NetKind : std::uint8_t {
    Wire,     ///< net declared with a net type (wire, tri, ...)
    Variable, ///< reg / logic / integer variable
    Temp,     ///< created by the IR builder (cell outputs, port expressions)
};

[[nodiscard]] std::string_view toString(PortDir d) noexcept;
[[nodiscard]] std::string_view toString(NetKind k) noexcept;

struct Attribute {
    std::string name;
    std::string value;
    friend bool operator==(const Attribute&, const Attribute&) = default;
};

/// A named signal inside one module body.
struct Net {
    std::string name;            ///< relative to the body, generate scopes included: "g_bit[2].tmp"
    std::uint32_t width = 1;
    std::int32_t msb = 0;        ///< declared range, used to print bit indices as written
    std::int32_t lsb = 0;
    NetKind kind = NetKind::Wire;
    PortDir dir = PortDir::None;
    bool isSigned = false;
    bool vector = false; ///< declared as a bit vector (std_logic_vector(0 downto 0), logic [0:0]), not a scalar
    /// Unpacked arrays (memories) are flattened: width = elemWidth * depth.
    std::uint32_t arrayDepth = 0; ///< 0 = not an array
    std::uint32_t elemWidth = 0;
    struct ArrayElementShape {
        bool indexed; ///< one packed dimension, including one-bit vectors
        std::int32_t left = 0;
        std::int32_t right = 0;
    };
    std::optional<ArrayElementShape> arrayElementShape; ///< known spelling of an element's port bits
    std::optional<ConstBits> init; ///< declaration initializer (FPGA power-up value)
    std::vector<Attribute> attrs;
    SourceLocation loc;
    bool resolvedDrivers = false; ///< explicitly declared tri/wand/wor net: retain every possible driver
    bool floatsWhenUndriven = false; ///< Verilog wire or tri has value Z with no driver

    /// Declared index of normalized bit `offset` (e.g. 3 for bit offset 3 of [7:0]).
    [[nodiscard]] std::int32_t indexOf(std::uint32_t offset) const noexcept;
    [[nodiscard]] const Attribute* findAttr(std::string_view name) const noexcept;
};

/// Word-level combinational operators.
enum class CellKind : std::uint8_t {
    // unary
    Not, Neg, ReduceAnd, ReduceOr, ReduceXor, LogicNot, ToTwoState,
    // binary
    And, Or, Xor, Xnor, Add, Sub, Mul, Div, Mod, Pow, Shl, Shr, Sshr,
    Eq, Ne, EqWild, EqWildRight, CaseEq, CaseZEq, CaseXEq, Lt, Le, Gt, Ge, LogicAnd, LogicOr,
    // other
    Mux,       ///< Y = S ? B : A                  inputs: A, B, S
    DynSelect, ///< Y = A[index S]                 inputs: A, S
    DynInsert, ///< Y = A with element S := D      inputs: A, S, D
    Resolve,   ///< net resolution: each bit depends on that bit of every possible driver
    CaseInferredDefault,  ///< use the explicit match when a variable comparison bit resolves to X or Z
    CaseZInferredDefault, ///< use the explicit match when a variable comparison bit resolves to X
    Opaque,    ///< unsupported construct; Y conservatively depends on all inputs
};

[[nodiscard]] std::string_view toString(CellKind k) noexcept;
[[nodiscard]] std::size_t inputCount(CellKind k) noexcept; ///< 0 = variable (Opaque)

/// Matches one bit of a case, casez or casex item. An absent value is unresolved.
[[nodiscard]] std::optional<bool> caseBitMatch(CellKind kind, std::optional<Logic> lhs,
                                               std::optional<Logic> rhs) noexcept;
[[nodiscard]] bool caseDefaultNeedsMatch(CellKind kind, Logic value) noexcept;

/// How output bits depend on input bits (used by the dependency graph).
enum class BitDep : std::uint8_t {
    Bitwise, ///< Y[i] depends on A[i], B[i] (and all of S for Mux)
    Full,    ///< every output bit depends on every input bit
};
[[nodiscard]] BitDep bitDependency(CellKind k) noexcept;

enum class IndexedReadFill : std::uint8_t { X, Zero, CastToTwoState, Unspecified };

struct Cell {
    CellKind kind = CellKind::Opaque;
    std::vector<SigSpec> inputs; ///< order defined by kind (A, B, S, D)
    NetId output;                ///< the cell drives the whole Temp net `output`
    std::uint32_t width = 0;     ///< output width
    bool isSigned = false;       ///< signed comparison / shift / division
    /// Dynamic select/insert: element width and the declared index range of A.
    std::uint32_t elemWidth = 0;
    std::int32_t rangeLeft = 0;
    std::int32_t rangeRight = 0;
    std::int32_t indexAdjustment = 0; ///< added to the selector to obtain the least significant declared index
    bool padPartialRead = false;     ///< packed Verilog part-selects retain overlapping bits
    IndexedReadFill indexedReadFill = IndexedReadFill::Unspecified;
    bool clipPartialWrite = false;   ///< packed Verilog writes update only the overlapping bits
    bool ignoreNonBinaryWriteIndex = false; ///< Verilog writes with a proven X/Z index keep their base
    std::string label;           ///< Opaque: what was not understood
    SourceLocation origin;

    bool usesZeroReadPadding() const noexcept {
        return indexedReadFill == IndexedReadFill::Zero || indexedReadFill == IndexedReadFill::CastToTwoState;
    }
    std::optional<Logic> readPadding() const noexcept {
        if (usesZeroReadPadding())
            return Logic::L0;
        if (indexedReadFill == IndexedReadFill::X)
            return Logic::X;
        return std::nullopt;
    }
};

enum class Edge : std::uint8_t { Pos, Neg };

struct ClockSpec {
    SigSpec signal; ///< 1 bit
    Edge edge = Edge::Pos;
};

/// Asynchronous or synchronous reset/set/load control of a register.
struct ResetSpec {
    SigSpec signal;          ///< 1 bit
    bool activeHigh = true;
    SigSpec value;           ///< value loaded into Q (same width as Q); may contain Q bits = "unaffected"
    std::optional<bool> nonBinaryActive = std::nullopt; ///< activity when an exact predicate sees X or Z
    SigSpec qualifiedSignal = {}; ///< active high after applying higher-priority hold branches

    [[nodiscard]] const SigSpec& effectiveSignal() const { return qualifiedSignal.empty() ? signal : qualifiedSignal; }
    [[nodiscard]] bool effectiveActiveHigh() const { return !qualifiedSignal.empty() || activeHigh; }
    [[nodiscard]] std::optional<bool> effectiveNonBinaryActive() const {
        return qualifiedSignal.empty() ? nonBinaryActive : std::nullopt;
    }
};

/// An edge-triggered storage element covering contiguous bits of one variable.
struct Register {
    SigSpec q;                          ///< the variable bits held by this register
    SigSpec d;                          ///< next-state value (enable / sync reset already stripped)
    ClockSpec clock;
    std::vector<ResetSpec> asyncResets; ///< in priority order
    std::optional<ResetSpec> syncReset;
    std::optional<SigSpec> enable;      ///< active-high clock enable
    SourceLocation origin;              ///< the always block
    RegisterAliasId constraintAlias{}; ///< generated process names for signals declared in an outer scope
};

/// A level-sensitive storage element inferred from an incompletely assigned
/// combinational process (or always_latch).
struct Latch {
    SigSpec q;
    SigSpec d; ///< value function, contains Q itself where the latch holds
    SourceLocation origin;
};

enum class ConnKind : std::uint8_t {
    Assign,       ///< continuous assignment / net declaration assignment
    Process,      ///< combinational always block result
    PortExpr,     ///< port connection expression materialized in the parent
};

/// lhs is driven by rhs (lhs only references nets).
struct Connection {
    SigSpec lhs;
    SigSpec rhs;
    ConnKind kind = ConnKind::Assign;
    SourceLocation origin;
};

/// Declared array and packed struct shape for mixed-language port selections.
/// Signal storage remains flat, with the rightmost array element at offset zero.
struct PortShape {
    struct Array {
        std::int32_t left;
        std::int32_t right;
        std::shared_ptr<const PortShape> element;
    };
    struct Field {
        std::string name;
        std::uint32_t offset; ///< normalized within this struct
        std::shared_ptr<const PortShape> shape;
    };
    std::uint32_t width = 0;
    bool isSigned = false;
    std::optional<Array> array;
    std::vector<Field> fields;
};

struct Port {
    std::string name;
    PortDir dir = PortDir::None;
    NetId net;
    std::shared_ptr<const PortShape> shape = {};
};

struct PortBinding {
    std::string port;  ///< port name in the child
    PortDir dir = PortDir::None;
    NetId childNet;    ///< port net inside the child body
    SigSpec actual;    ///< parent-side signal (empty = unconnected)
    SigSpec driveActual = {}; ///< optional output half of a resolved inout; reads still use actual
    bool implicitWildcard = false; ///< unresolved foreign actual must match the formal width
};

/// Parameter value written at an instance of a module/entity that its own
/// frontend could not resolve (bound later to a body of another language).
struct InstanceParam {
    std::string name;                ///< empty: positional
    std::optional<ConstBits> bits;   ///< integral / vector value
    std::optional<std::string> str;  ///< string value
    std::optional<double> real;      ///< real value
    bool isSigned = false;
};

struct ChildInstance {
    std::string name;  ///< relative to the body: "u_sync" or "g_bit[2].u_sync"
    ModuleId body;     ///< invalid for unknown / unsupported modules
    std::string definition;
    /// An unresolved instance retains the visible actuals and any known port
    /// directions. An empty name denotes a positional association.
    std::vector<PortBinding> ports;
    SourceLocation loc;
    std::vector<InstanceParam> unresolvedParams;
    std::vector<Attribute> attrs; ///< attributes of the instance ((* ASYNC_REG *) on a primitive)
    std::string opaqueDefinition; ///< definition name of an unknown HDL implementation treated as a black box
};

/// One unique elaborated module body (a module with a specific parameter set).
/// All Ids inside are local to the body.
struct ModuleBody {
    std::string name;        ///< definition name
    std::string params;      ///< "#(W=8, DEPTH=16)" or empty
    SourceLocation loc;
    bool vendorModel = false; ///< OpenCDC's built-in model of a vendor primitive
    bool vendorInterfaceOnly = false; ///< typed primitive ports with opaque behavior
    bool configuredIpModel = false; ///< generated from an IP configuration by OpenCDC
    std::vector<Net> nets;
    std::vector<Cell> cells;
    std::vector<Register> registers;
    std::vector<std::string> registerAliases;
    std::vector<Latch> latches;
    std::vector<Connection> connections;
    std::vector<Port> ports;
    std::vector<ChildInstance> children;

    NetId addNet(Net net);
    NetId addTemp(std::string name, std::uint32_t width);
    /// Adds a cell driving a fresh Temp net and returns that net as a SigSpec.
    SigSpec addCell(Cell cell);
    /// Storage driven by statements, input ports, or child port bindings.
    void visitDrivenSignals(const std::function<void(const SigSpec&)>& visit) const;

    [[nodiscard]] const Net& net(NetId id) const { return nets.at(id.index()); }
    [[nodiscard]] Net& net(NetId id) { return nets.at(id.index()); }
    [[nodiscard]] SigSpec netSig(NetId id) const { return SigSpec::net(id, net(id).width); }
    [[nodiscard]] std::optional<NetId> findNet(std::string_view name) const;

private:
    std::uint32_t tempCounter_ = 0;
};

/// Node of the elaborated instance tree. Global (flattened) Ids of objects
/// inside the instance are base + local Id.
struct InstanceNode {
    std::string name;      ///< relative to the parent ("u_rx", "g[1].u_s"); top: definition name
    std::string hierPath;  ///< "top.u_rx.g[1].u_s"
    ModuleId body;
    InstanceId parent;
    std::vector<InstanceId> children;
    std::size_t childIndex = 0; ///< index into the parent's ModuleBody::children
    std::uint64_t netBase = 0;
    std::uint64_t cellBase = 0;
    std::uint64_t registerBase = 0;
};

/// Something the IR builder could not (fully) model. Always reported; listed
/// in reports as "not analyzed".
struct UnsupportedItem {
    std::string code;     ///< IR-UNSUPPORTED-*
    std::string module;   ///< body name
    std::string what;
    SourceLocation loc;
};

struct DesignStats {
    std::size_t uniqueBodies = 0;
    std::size_t instances = 0;
    std::uint64_t nets = 0;          ///< flattened
    std::uint64_t cells = 0;         ///< flattened
    std::uint64_t registers = 0;     ///< flattened register objects
    std::uint64_t registerBits = 0;  ///< flattened
    std::uint64_t latches = 0;       ///< flattened
    std::size_t unsupported = 0;
};

/// The complete elaborated design. Immutable once finalize() has been called.
class Design {
public:
    std::vector<ModuleBody> bodies;
    std::vector<InstanceNode> instances;
    std::vector<InstanceId> tops;
    std::vector<UnsupportedItem> unsupported;

    ModuleId addBody(ModuleBody body);
    [[nodiscard]] const ModuleBody& body(ModuleId id) const { return bodies.at(id.index()); }
    [[nodiscard]] ModuleBody& body(ModuleId id) { return bodies.at(id.index()); }
    [[nodiscard]] const InstanceNode& instance(InstanceId id) const { return instances.at(id.index()); }

    /// Normalizes internal resolved nets, builds the instance tree below
    /// `topBody` (recursively via ChildInstance), and assigns flattening offsets.
    InstanceId addTop(ModuleId topBody, const CancellationToken* cancellation = nullptr);

    [[nodiscard]] DesignStats stats() const;
    /// Instance with this hierarchical path, if any.
    [[nodiscard]] std::optional<InstanceId> findInstance(std::string_view hierPath) const;

private:
    InstanceId addInstance(std::string name, std::string hierPath, ModuleId body, InstanceId parent,
                           std::size_t childIndex);
    std::uint64_t nextNet_ = 0;
    std::uint64_t nextCell_ = 0;
    std::uint64_t nextReg_ = 0;
};

} // namespace opencdc::ir
