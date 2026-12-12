#pragma once
// VHDL semantic analysis and elaboration into the Design IR (private to the
// VHDL frontend).
//
// One engine does both constant evaluation and hardware lowering: every
// expression evaluates to an SVal that carries a compile-time Value when
// all its inputs are known (generics, constants, loop indices, literals)
// and IR bits otherwise. Generic-dependent declarations (widths, generate
// ranges, constant tables, user functions such as log2ceil) are therefore
// evaluated with the same code that lowers process logic.
//
// Analysis is lazy: design units are looked up in the library index on
// first use, so files may be listed in any order.

#include "core/Diagnostic.h"
#include "core/Result.h"
#include "core/TextEncoding.h"
#include "frontend/MixedSupport.h"
#include "frontend/vhdl/VhdlAst.h"
#include "frontend/vhdl/VhdlTypes.h"
#include "ir/BodyEditor.h"
#include "ir/Design.h"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <numeric>
#include <set>
#include <tuple>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace opencdc::vhdl {

// ---------------------------------------------------------------------------
// Symbols and scopes
// ---------------------------------------------------------------------------

struct Scope;
struct PackageInfo;
class Elaborator;

/// Symbolic value: a compile-time Value and/or hardware bits.
struct SVal {
    const Type* type = nullptr;
    std::optional<Value> value;
    ir::SigSpec bits;
    [[nodiscard]] bool known() const noexcept { return value.has_value(); }
    [[nodiscard]] bool valid() const noexcept { return type != nullptr; }
};

enum class SymKind : std::uint8_t {
    Type,
    Constant,      ///< constants, generics, loop indices, function parameters bound to values
    Signal,        ///< signals and ports
    Variable,
    EnumLiteral,
    Subprogram,
    Alias,
    Component,
    Package,
    Library,
    AttributeDecl,
    Unit,          ///< physical unit
    File,
};

/// Native semantics of predefined/IEEE subprograms.
enum class Builtin : std::uint16_t {
    None,
    // std_logic_1164
    RisingEdge, FallingEdge, ToBit, ToBitVector, ToStdULogic, ToStdLogicVector, ToStdULogicVector,
    ToX01, ToX01Z, ToUX01, IsX, Resolved,
    LogicAnd, LogicOr, LogicNand, LogicNor, LogicXor, LogicXnor, LogicNot,     ///< std_ulogic(_vector) operators
    // numeric_std / numeric_bit / std_logic_arith / std_logic_unsigned / numeric_std_unsigned
    ToInteger, ToUnsigned, ToSigned, Resize, ShiftLeft, ShiftRight, RotateLeft, RotateRight, StdMatch, To01,
    NumAdd, NumSub, NumMul, NumDiv, NumMod, NumRem, NumNeg, NumAbs,
    NumEq, NumNe, NumLt, NumLe, NumGt, NumGe,
    NumSll, NumSrl, NumRol, NumRor, NumSla, NumSra,
    ConvInteger, ConvUnsigned, ConvSigned, ConvStdLogicVector, Ext, Sxt, Shl, Shr,
    FindLeftmost, FindRightmost,
    // matching operators (VHDL-2008)
    MatchEq, MatchNe, MatchLt, MatchLe, MatchGt, MatchGe, Condition,
    // reduction functions (std_logic_misc / VHDL-2008 operators)
    AndReduce, OrReduce, XorReduce, NandReduce, NorReduce, XnorReduce,
    // std.standard (VHDL-2008)
    Minimum, Maximum, ToString, ToHString, ToOString,
    // math_real (constant evaluation only)
    MathCeil, MathFloor, MathRound, MathTrunc, MathLog2, MathLog10, MathLog, MathExp, MathSqrt, MathRealPow,
    MathSign, MathRealMin, MathRealMax, MathRealAbs, MathRealMod, MathSin, MathCos,
    // textio and simulation-only routines: accepted, no hardware
    Ignored,
};

struct ParamInfo {
    std::string key;
    std::string display;
    InterfaceDecl::Class cls = InterfaceDecl::Class::Constant;
    Mode mode = Mode::In;
    const Type* type = nullptr;
    const Expr* defaultExpr = nullptr;
    Scope* defaultScope = nullptr;
};

struct Symbol {
    SymKind kind = SymKind::Constant;
    std::string key;
    std::string display;
    Loc loc;
    const Type* type = nullptr;      ///< object/literal type, type of a type symbol, function return type

    SVal value;                      ///< Constant (value may be unknown inside inlined subprograms)
    bool deferred = false;           ///< deferred constant waiting for its package-body value
    int object = -1;                 ///< Signal / Variable: object index in the current body or frame
    const Scope* storageScope = nullptr; ///< origin of runtime storage and signal-valued constants
    std::int64_t pos = 0;            ///< EnumLiteral position; Unit multiplier

    // subprograms
    bool isFunction = false;
    bool pure = true;
    const Subprogram* decl = nullptr;
    Scope* declScope = nullptr;      ///< where the subprogram or component is declared
    const Subprogram* body = nullptr;
    Scope* bodyScope = nullptr;      ///< scope in which the body is declared
    std::vector<ParamInfo> params;
    bool paramsResolved = false;
    Builtin builtin = Builtin::None;
    bool implicitOp = false;         ///< operator implicitly declared with a type (not used for lookup)
    Symbol* genericSubprogram = nullptr; ///< implementation of a generic subprogram
    Op genericOperator = Op::None;       ///< predefined operator bound to a generic subprogram

    // alias
    const Expr* aliasTarget = nullptr;
    Scope* aliasScope = nullptr;
    const SubtypeIndication* aliasSubtype = nullptr;

    // component / package / library
    const Decl* component = nullptr;
    PackageInfo* package = nullptr;
    std::string library;

    // user-defined attributes specified for this named entity
    std::vector<std::pair<std::string, SVal>> attributes;
};

struct Scope {
    struct ComponentBinding {
        const Symbol* component;
        const ConfigurationSpec* spec;
        Scope* actualScope;
        const DesignUnit* declaration = nullptr; ///< null for a local configuration specification
    };

    Scope* parent = nullptr;
    std::unordered_map<std::string, std::vector<Symbol*>> names;
    std::vector<std::string> order;            ///< declaration order of keys (deterministic iteration)
    std::vector<Scope*> usedAll;               ///< "use pkg.all"
    std::vector<std::pair<Scope*, std::string>> usedItems; ///< "use pkg.item"
    std::vector<std::pair<std::string, std::string>> usedLibraryUnits; ///< library and selected unit, empty unit = all
    std::vector<ComponentBinding> componentBindings;
    std::vector<std::string> libraries;        ///< library clauses visible here
    std::string workLibrary = "work";          ///< library that "work" denotes
    std::string label;                         ///< for messages
    PackageInfo* packageInstance = nullptr;    ///< active specialization of a package template
    /// Attribute specifications for statement labels ("of u_sync : label is ...").
    std::map<std::string, std::vector<ir::Attribute>> labelAttrs;

    void add(Symbol* s);
    [[nodiscard]] const std::vector<Symbol*>* local(const std::string& key) const;
};

struct PackageInfo {
    std::string library;
    std::string name;
    const DesignUnit* decl = nullptr;
    const DesignUnit* body = nullptr;
    const DesignUnit* templateDecl = nullptr;  ///< declaration used by a package instantiation
    Scope scope;
    Scope bodyScope;
    bool builtin = false;
    bool elaborated = false;
    bool inProgress = false;
    bool bodyElaborated = false;
    bool bodyScopeReady = false;
    /// Subprogram bodies bound before the package body (called while the
    /// package declaration was still being elaborated).
    std::set<const Decl*> earlyBodies;
};

// ---------------------------------------------------------------------------
// Library index
// ---------------------------------------------------------------------------

struct LibraryUnits {
    std::map<std::string, const DesignUnit*> entities;
    std::map<std::string, std::vector<const DesignUnit*>> architectures; ///< by entity key, analysis order
    std::map<std::string, const DesignUnit*> packages;
    std::map<std::string, const DesignUnit*> packageBodies;
    std::map<std::string, const DesignUnit*> configurations;
    std::map<std::string, const DesignUnit*> contexts;
};

/// A file of a VHDL compilation: its library and parsed contents.
struct SourceFileEntry {
    std::string path;     ///< UTF-8
    std::string library;  ///< logical library (lower case)
    std::string text;
    DesignFile ast;
};

// ---------------------------------------------------------------------------
// Process / subprogram execution state
// ---------------------------------------------------------------------------

/// Map that iterates in insertion order (deterministic IR).
template <class K, class V>
class OrderedMap {
public:
    V* find(const K& k) {
        auto it = index_.find(k);
        return it == index_.end() ? nullptr : &items_[it->second].second;
    }
    const V* find(const K& k) const {
        auto it = index_.find(k);
        return it == index_.end() ? nullptr : &items_[it->second].second;
    }
    V& operator[](const K& k) {
        auto [it, inserted] = index_.try_emplace(k, items_.size());
        if (inserted)
            items_.emplace_back(k, V{});
        return items_[it->second].second;
    }
    [[nodiscard]] auto begin() const { return items_.begin(); }
    [[nodiscard]] auto end() const { return items_.end(); }
    [[nodiscard]] bool empty() const { return items_.empty(); }

private:
    std::vector<std::pair<K, V>> items_;
    std::unordered_map<K, std::size_t> index_;
};

using BitMask = std::vector<bool>;

struct ProcState {
    OrderedMap<int, SVal> cur;           ///< variables: current value
    OrderedMap<int, ir::SigSpec> nba;    ///< signals: scheduled next value
    OrderedMap<int, BitMask> any;        ///< bits written on some path
    OrderedMap<int, BitMask> all;        ///< bits written on every path
    ir::SigSpec alive;                   ///< condition under which statements execute (1 bit)
    ir::SigSpec returned;                ///< a return has executed (1 bit)
    struct LoopFrame {
        std::string label;
        ir::SigSpec aliveStart;          ///< alive when the loop was entered
        ir::SigSpec exit;                ///< exit taken (stays set)
        ir::SigSpec skip;                ///< next taken in the current iteration
    };
    std::vector<LoopFrame> loops;
    SVal retValue;                       ///< function result so far
};

/// A signal, port or variable of the body being built, or a local variable /
/// parameter of an inlined subprogram (no storage).
struct Object {
    std::string name;
    const Type* type = nullptr;
    bool isSignal = false;
    bool isPort = false;
    bool implicitGuard = false;   ///< read-only Boolean associated with a block condition
    bool guardedSignal = false;   ///< guarded target with disconnection semantics
    Mode mode = Mode::None;
    ir::SigSpec storage;           ///< canonical bits over the object's nets (empty: no hardware)
    SVal initial;                  ///< variables: value at the start of an activation
    bool readInitial = false;      ///< process variable: its stored value was read
    /// local copy of a signal-class out parameter of a procedure: the body assigns
    /// it with <=; the value is copied to the actual (a signal assignment) at the end
    bool formalSignal = false;
    Loc loc;
};

/// Context of one evaluation.
struct Ctx {
    Scope* scope = nullptr;
    ProcState* st = nullptr;       ///< inside a process or inlined subprogram
    bool constOnly = false;        ///< no hardware may be created
    int inlineDepth = 0;
    const Type* returnType = nullptr;
    bool* unsupportedWait = nullptr; ///< shared by the branches and calls of a process

    [[nodiscard]] bool sawUnsupportedWait() const { return unsupportedWait && *unsupportedWait; }
};

/// Assignment destination: bits [offset, offset+width) of an object's
/// canonical value, or a dynamically indexed element.
struct Target {
    struct IndexedAxis {
        IntRange range;
        ir::SigSpec index;
        std::uint32_t stride; ///< physical bit distance between consecutive elements
        bool isSigned;
    };

    int object = -1;
    std::uint32_t offset = 0;
    std::uint32_t width = 0;
    const Type* type = nullptr;    ///< type of the targeted part
    bool dynamic = false;
    ir::SigSpec index;             ///< dynamic: index value
    bool indexSigned = false;
    bool indexIsOrdinal = true;
    std::uint32_t elemWidth = 0;
    std::uint32_t regionOffset = 0;
    std::uint32_t regionWidth = 0;
    IntRange range;                ///< dynamic: index range of the region
    /// Inner axis first. For this layout regionOffset is the offset of the first candidate.
    std::vector<IndexedAxis> axes;
    bool sub = false;              ///< dynamic: only part of the element ([subOffset, +width))
    std::uint32_t subOffset = 0;
    /// A slice with variable bounds (v(n downto 0) := (others => '1')): the
    /// elements of the region whose index is in [maskLow, maskHigh] (32-bit
    /// signed) take the value's element; the value covers the whole region.
    bool masked = false;
    bool sliceElement = false; ///< one element of a variable-offset slice: takes its part of the value bitwise
    ir::SigSpec maskLow, maskHigh;
};

// ---------------------------------------------------------------------------
// Elaborator
// ---------------------------------------------------------------------------

/// Possible types of an expression before overload resolution.
struct TypeSet {
    std::vector<const Type*> types;
    bool univInt = false;
    bool univReal = false;
    bool anyString = false;
    bool anyAggregate = false;
    bool anyNull = false;
    [[nodiscard]] bool empty() const noexcept {
        return types.empty() && !univInt && !univReal && !anyString && !anyAggregate && !anyNull;
    }
    void add(const Type* t);
    void merge(const TypeSet& o);
    [[nodiscard]] bool accepts(const Type& t) const;
};

/// Candidate of overload resolution.
struct Candidate {
    Symbol* sym = nullptr;           ///< null for predefined operators
    Op predef = Op::None;            ///< predefined operator
    std::vector<const Type*> params; ///< parameter types
    const Type* result = nullptr;
};

struct ElabOptions {
    std::string top;                 ///< entity name, "lib.entity" or "entity(arch)"
    std::uint32_t maxLoopIterations = 1U << 20;
    std::uint32_t maxInlineDepth = 64;
    /// Generic overrides of the top entity (name, VHDL expression).
    std::vector<std::pair<std::string, std::string>> generics;
    bool blackBoxUnknownModules = true;

    // ---- mixed-language designs ----
    /// Design to add the bodies to (shared with the Verilog frontend); null: a new one.
    std::shared_ptr<ir::Design> design;
    /// Case-sensitive Verilog definitions grouped by their VHDL lookup key.
    std::map<std::string, std::vector<frontend::DefinitionInfo>> foreignModules;
    /// Notify the mixed linker when neither language has defined this unit.
    std::function<void(std::string_view)> unresolvedForeignModule;
    /// Non-local parameter names in declaration order. A model may need
    /// another round before its declaration is available.
    std::function<const std::vector<std::string>*(const std::string& module)> foreignParameterNames;
    /// Wrapper instance for these parameter values, including omitted input
    /// defaults; null if it must be requested for the next elaboration round.
    std::function<const ir::ChildInstance*(const std::string& module, const std::vector<ir::InstanceParam>& params)>
        resolveForeign;
    /// Entities that must not be inferred as tops (instantiated from Verilog).
    std::set<std::string> excludeTops;
    /// Lower-case names of vendor primitive models: associations with ports
    /// they do not model are ignored (FE-PRIMITIVE-PORT information).
    std::set<std::string> lenientModules;
    const CancellationToken* cancellation = nullptr;
};

struct ConfigurationSelection {
    const DesignUnit* declaration = nullptr;
    const BlockConfiguration* block = nullptr;
};

/// One unique elaborated body, including its configuration and generic values.
struct BodyKey {
    std::string library;
    std::string entity;
    std::string architecture;
    std::string generics; ///< canonical generic values
    std::tuple<std::uint32_t, std::uint32_t, std::uint32_t> configurationLocation;
    friend bool operator<(const BodyKey& a, const BodyKey& b) {
        return std::tie(a.library, a.entity, a.architecture, a.generics, a.configurationLocation) <
               std::tie(b.library, b.entity, b.architecture, b.generics, b.configurationLocation);
    }
};

/// Reads and parses VHDL files into their libraries (missing / empty
/// library: "work"). Syntax messages go to `sink`; the value is false if
/// any file has syntax errors.
Result<bool> loadSources(const std::vector<std::filesystem::path>& paths, const std::vector<std::string>& libraries,
                         DiagnosticSink& sink, std::vector<SourceFileEntry>& files,
                         const CancellationToken* cancellation, SourceFileReads* reads);

class Elaborator {
public:
    Elaborator(std::vector<SourceFileEntry>& files, DiagnosticSink& sink, ElabOptions opts);
    ~Elaborator();

    /// Elaborates the top entity and everything below it.
    std::shared_ptr<ir::Design> run(frontend::ElaborationSummary& summary);
    /// Elaborates the selected or inferred top entities into the design
    /// (without adding instance trees); returns their bodies.
    std::vector<ir::ModuleId> elaborateTops();
    [[nodiscard]] std::vector<frontend::DefinitionInfo> definitions() const;
    [[nodiscard]] bool hasConfigurationTop(const std::string& name) const;

    // ---- mixed-language designs (VhdlMixed.cpp) ----------------------------
    /// A VHDL port as seen from another language.
    struct ForeignPort {
        std::string name;
        ir::PortDir dir = ir::PortDir::In;
        std::uint32_t width = 0;
        bool isSigned = false;
        std::vector<std::pair<std::size_t, std::uint32_t>> pieces; ///< (child port index, offset)
    };
    /// Formal names and directions before generic-dependent types are specialized.
    [[nodiscard]] std::vector<frontend::detail::VhdlPortDeclaration> foreignPortDeclarations(const std::string& key);
    /// Packed input widths in declaration order, evaluated without elaborating the architecture.
    [[nodiscard]] std::vector<std::uint32_t> foreignInputWidths(const ir::ChildInstance& instance);
    /// Body of entity `name` (default architecture) for parameter values
    /// written in another language; invalid on errors.
    ir::ModuleId foreignEntity(const std::string& name, const std::vector<ir::InstanceParam>& params,
                               const SourceLocation& where);
    [[nodiscard]] std::vector<ForeignPort> foreignPorts(ir::ModuleId id) const;
    /// Default of an omitted input, evaluated with the body's specialized generics.
    [[nodiscard]] ir::SigSpec foreignPortDefault(ir::ModuleId id, std::size_t port);
    /// Entity keys instantiated anywhere in the VHDL sources.
    [[nodiscard]] std::set<std::string> instantiatedNames() const;

    [[nodiscard]] bool hadErrors() const noexcept { return errors_ > 0; }

    // ---- shared by the implementation files ----------------------------
    void error(const std::string& code, const std::string& msg, Loc l, std::vector<std::string> notes = {});
    void warn(const std::string& code, const std::string& msg, Loc l, Severity sev = Severity::Warning);
    void unsupported(const std::string& code, const std::string& what, Loc l);
    [[nodiscard]] SourceLocation srcLoc(Loc l) const;
    void checkpoint() const {
        if (opts_.cancellation)
            opts_.cancellation->checkpoint();
    }

    TypeArena types;
    std::deque<Symbol> symbols;
    std::deque<Scope> scopes;
    Symbol* newSymbol(SymKind k, const std::string& key, const std::string& display, Loc l);
    Scope* newScope(Scope* parent, std::string label = {});

    // predefined types (std.standard, ieee)
    struct Std {
        const Type* boolean = nullptr;
        const Type* bit = nullptr;
        const Type* character = nullptr;
        const Type* severity = nullptr;
        const Type* integer = nullptr;
        const Type* natural = nullptr;
        const Type* positive = nullptr;
        const Type* real = nullptr;
        const Type* time = nullptr;
        const Type* string = nullptr;
        const Type* bitVector = nullptr;
        const Type* booleanVector = nullptr;
        const Type* integerVector = nullptr;
        const Type* univInt = nullptr;
        const Type* univReal = nullptr;
        const Type* stdUlogic = nullptr;
        const Type* stdLogic = nullptr;
        const Type* stdUlogicVector = nullptr;
        const Type* stdLogicVector = nullptr;
        const Type* unsignedT = nullptr;
        const Type* signedT = nullptr;
        const Type* bitUnsigned = nullptr;
        const Type* bitSigned = nullptr;
        const Type* arithUnsigned = nullptr;
        const Type* arithSigned = nullptr;
    } std_;

    // ---- library & packages (VhdlScope.cpp) ------------------------------
    void indexLibraries();
    PackageInfo* findPackage(const std::string& lib, const std::string& name, Loc l);
    void elaboratePackage(PackageInfo& p);
    bool instantiatePackage(PackageInfo& p, const Expr& target, const std::vector<Assoc>& map, Ctx& caller, Loc loc);
    bool bindInterfacePackage(Scope& scope, const InterfaceDecl& declaration, const Expr* actual,
                              Ctx& caller, Symbol* implicit, Loc location);
    void elaboratePackageBody(PackageInfo& p);
    void preparePackageBodyScope(PackageInfo& p);
    /// Binds only the bodies of subprogram `key` (package declaration in progress).
    void elaborateEarlyBodies(PackageInfo& p, const std::string& key);
    void applyContext(Scope& scope, const std::vector<ContextItem>& items, const std::string& workLib);
    void applyUse(Scope& scope, const Expr& name, Loc location);
    void declare(Scope& scope, const Decl& d, Ctx& ctx);
    const Type* elaborateTypeDef(Scope& scope, const Ident& name, const TypeDef& def, Ctx& ctx);
    const Type* subtype(const SubtypeIndication& s, Ctx& ctx);
    const Type* typeMark(const Expr& mark, Ctx& ctx);
    const Type* constrainedSubtypeMark(const Expr& mark, Ctx& ctx);
    void resolveParams(Symbol& sub);
    bool bindInterfaceSubprogram(Scope& scope, const InterfaceDecl& declaration, const Expr* actual,
                                 Ctx& caller, Symbol* implicit, Loc location);
    void bindSubprogramBody(Scope& scope, Symbol& def);
    std::vector<Symbol*> lookup(Scope& scope, const std::string& key);
    std::vector<Symbol*> lookupSelected(const Expr& name, Ctx& ctx, bool quiet = false);
    std::vector<Symbol*> resolveName(const Expr& name, Ctx& ctx, bool quiet = false);
    const Symbol* resolveComponent(const Expr& name, Ctx& ctx);
    LibraryUnits* library(const std::string& name);
    std::map<std::string, LibraryUnits> libraries;
    std::map<std::pair<std::string, std::string>, std::unique_ptr<PackageInfo>> packages;
    Scope* root = nullptr;           ///< holds library symbols
    Scope* standardScope = nullptr;  ///< std.standard (implicitly used everywhere)

    // ---- builtins (VhdlBuiltins.cpp) --------------------------------------
    void createBuiltins();
    bool isBuiltinPackage(const std::string& lib, const std::string& name) const;
    PackageInfo* builtinPackage(const std::string& lib, const std::string& name);
    SVal callBuiltin(Builtin b, const Symbol& sym, std::vector<SVal>& args, const Type* result, Ctx& ctx, Loc l);

    // ---- expressions (VhdlExpr.cpp) ---------------------------------------
    TypeSet typesOf(const Expr& e, Ctx& ctx);
    SVal eval(const Expr& e, Ctx& ctx, const Type* expected);
    std::optional<Value> constValue(const Expr& e, Ctx& ctx, const Type* expected);
    std::optional<std::int64_t> constInt(const Expr& e, Ctx& ctx, const Type* expected = nullptr);
    std::optional<std::size_t> arrayAttributeDimension(const Expr& e, const Type& type, Ctx& ctx);
    std::optional<IntRange> discreteRange(const Expr& e, Ctx& ctx, const Type** indexType = nullptr);
    /// An index argument that is a discrete range: `a to b`, `x'range`, a
    /// subtype indication, or the name of a discrete subtype
    /// (`d(FIELD_C)` with `subtype FIELD_C is natural range 7 downto 4`).
    bool isSliceRange(const Expr& e, Ctx& ctx);
    bool targets(const Expr& e, Ctx& ctx, std::vector<Target>& out, const Type** type = nullptr);
    bool extendIndexedTarget(Target& target, const std::vector<SVal>& indices, Loc loc);
    /// The value of a signal assignment after the clocked if reads process variables and no signal.
    bool tailReadsOnlyVariables(const Stmt& s, Scope& scope, Ctx& ctx);
    SVal convert(const SVal& v, const Type* to, Ctx& ctx, Loc l, bool implicit = true);
    static bool closelyRelatedArrays(const Type& a, const Type& b);
    ir::SigSpec bitsOf(const SVal& v, Loc l);
    SVal makeConst(const Type* t, Value v);
    SVal makeBits(const Type* t, ir::SigSpec bits);
    ir::SigSpec cell(ir::CellKind k, std::vector<ir::SigSpec> in, std::uint32_t w, Loc l, bool isSigned = false);
    ir::SigSpec toBool(const ir::SigSpec& s, Loc l);
    ir::SigSpec mux(const ir::SigSpec& sel, const ir::SigSpec& whenFalse, const ir::SigSpec& whenTrue, Loc l);
    bool resolveOverload(std::vector<Candidate>& cands, const std::vector<TypeSet>& argSets, const Type* expected,
                         const std::string& what, Loc l, Candidate& chosen, bool quiet = false);
    std::vector<Candidate> predefinedCandidates(Op op, const std::vector<TypeSet>& sets, const Type* expected);
    SVal applyPredefined(Op op, std::vector<SVal>& args, const Type* result, Ctx& ctx, Loc l);
    SVal callSubprogram(Symbol& sym, std::vector<SVal>& args, std::vector<std::vector<Target>>& outTargets,
                        const Type* result, Ctx& ctx, Loc l);
    SVal readObject(int obj, Ctx& ctx, Loc l);
    /// Maps actuals to the formals of `sub` (nullptr: default / open);
    /// false if the association list does not fit.
    bool mapArgs(Symbol& sub, const std::vector<Assoc>& args, std::vector<const Expr*>& perFormal);
    /// Overload resolution for a call by name.
    Symbol* chooseSubprogram(const std::vector<Symbol*>& syms, const std::vector<Assoc>& args, const Type* expected,
                             bool functions, Ctx& ctx, Loc l, bool quiet = false);
    /// Evaluates the actuals of a call to `sub` (defaults, out-parameter targets).
    bool evalArgs(Symbol& sub, const std::vector<Assoc>& args, Ctx& ctx, Loc l, std::vector<SVal>& values,
                  std::vector<std::vector<Target>>& outTargets);
    SVal indexValue(const SVal& arr, const std::vector<SVal>& idx, Loc l);
    SVal indexMultidimensional(const SVal& array, const std::vector<SVal>& indices, Loc loc);
    SVal sliceValue(const SVal& arr, const IntRange& r, Loc l);
    /// a(x + k downto x): a slice whose bounds vary but whose length is
    /// static. nullopt when the range is not of that form.
    std::optional<SVal> dynamicSlice(const SVal& arr, const Expr& range, Ctx& ctx, Loc l);
    /// Number of elements minus one of a slice `range` whose bounds are
    /// k * x + c with the same non-static x and k (a variable offset, a fixed
    /// width: `v((i+1)*8-1 downto i*8)`); nullopt otherwise.
    std::optional<std::int64_t> sliceSpan(const Expr& range, Ctx& ctx);
    SVal fieldValue(const SVal& rec, std::size_t field, Loc l);
    SVal evalAggregate(const Expr& e, Ctx& ctx, const Type* expected);
    SVal assembleArrayRows(const Type& expected, const Type& declaredRow, IntRange outer,
                           const std::vector<SVal>& rows, const std::vector<Loc>& locations, Loc loc);
    SVal evalStringLiteral(const std::string& text, const Type* expected, Loc l);
    SVal evalAttribute(const Expr& e, Ctx& ctx, const Type* expected);
    SVal evalCall(const Expr& e, Ctx& ctx, const Type* expected);
    SVal evalOperator(const Expr& e, Ctx& ctx, const Type* expected);
    SVal opaque(const Type* t, std::vector<ir::SigSpec> inputs, const std::string& what, Loc l);

    // ---- statements and processes (VhdlStmt.cpp) --------------------------
    void exec(const Stmt& s, Ctx& ctx);
    void execList(const std::vector<StmtPtr>& list, Ctx& ctx);
    void assign(const std::vector<Target>& targets, const SVal& value, bool signal, Ctx& ctx, Loc l);
    ir::SigSpec assignIndexed(const Target& target, const ir::SigSpec& base, const ir::SigSpec& value,
                              BitMask& written, Loc loc);
    void mergeStates(const ir::SigSpec& cond, ProcState& t, ProcState& f, ProcState& out, Loc l);
    void lowerProcess(const Stmt& p, Scope& scope);
    /// Shared variables of an array type written by several processes (f32c bram_true2p_1clk:
    /// a true dual-port RAM, one process per port): each writer gets its own copy of the
    /// storage, and every read sees all copies (as the vendor memory models)
    void findSharedMemories(const std::vector<StmtPtr>& stmts, Scope& archScope);
    void lowerConcurrentAssign(const Stmt& s, Scope& scope);
    SVal initialValue(const Object& o, Loc l);
    std::optional<std::pair<ir::SigSpec, ir::Edge>> clockEdge(const Expr& e, Ctx& ctx, std::vector<const Expr*>* rest);

    // ---- bodies & hierarchy (VhdlElab.cpp) --------------------------------
    struct BodyState {
        ir::ModuleBody body;
        std::unique_ptr<ir::BodyEditor> ed;
        std::vector<Object> objects;
        std::string prefix;          ///< generate/block name prefix ("g[2].")
        std::unordered_map<std::string, ir::RegisterAliasId> registerAliases;
        std::string entityKey;
        const Scope* storageScope = nullptr;
        std::unordered_map<std::uint32_t, std::uint32_t> netOwner; ///< net -> object (for attributes)
        std::map<const BlockConfiguration*, const DesignUnit*> configuredArchitectures;
        int processCounter = 0;
        bool initialWritesUnverified = false; ///< some potential writes did not produce IR drivers
    };
    BodyState* body = nullptr;       ///< body under construction
    struct SharedMemory {
        std::vector<const Stmt*> writers;
        std::vector<ir::SigSpec> copies; ///< parallel to writers; copies[0] is the object's storage
        std::vector<bool> used;          ///< the writer was elaborated (not in a generate branch not taken)
    };
    std::map<int, SharedMemory> sharedMem_; ///< object -> writers, for the architecture being elaborated
    const Stmt* curProc_ = nullptr;         ///< the process statement being lowered (as written)
    bool ownRead_ = false;                  ///< readObject: only the current writer's copy
    std::vector<Object> frameObjects; ///< subprogram locals (no storage); indices offset by kFrameBase
    static constexpr int kFrameBase = 1 << 24;
    static constexpr std::uint32_t kMaxObjectBits = 1U << 24; ///< guards against absurd generic values
    Object& object(int idx);
    int addObject(Object o);
    int createStorageObject(const std::string& name, const Type* t, bool signal, Mode mode, Loc l,
                            const std::vector<ir::Attribute>& attrs, const SVal* init);
    void materializeInitialSignals();
    void elaborateDeclarativePart(Scope& scope, const std::vector<DeclPtr>& decls, Ctx& ctx);
    void elaborateConcurrent(const std::vector<StmtPtr>& stmts, Scope& scope, ConfigurationSelection selection = {});
    void validateConfigurationLabels(const std::vector<StmtPtr>& stmts, Scope& scope);
    std::pair<const Scope::ComponentBinding*, const Scope::ComponentBinding*> componentBindings(
        const Stmt& instance, const Symbol& component, const Scope& scope);
    const DesignUnit* namedConfiguration(const std::string& lib, const std::string& key) const;
    const DesignUnit* configurationTop(const std::string& name) const;
    const DesignUnit* referencedConfiguration(const Expr& name, const Scope& scope);
    const DesignUnit* configuredEntity(const Expr& name, const Scope& scope);
    std::pair<const DesignUnit*, const DesignUnit*> configurationTarget(const DesignUnit& declaration);
    bool configurationMatchesArchitecture(ConfigurationSelection selection, const DesignUnit& architecture);
    Scope* applyConfiguration(ConfigurationSelection selection, Scope& scope, const std::vector<StmtPtr>& stmts);
    ConfigurationSelection nestedConfiguration(ConfigurationSelection selection, const Stmt& stmt,
                                               const Ident* alternative = nullptr, bool allowUnselected = true);
    std::vector<std::pair<const BlockConfiguration*, IntRange>> indexedConfigurations(
        const BlockConfiguration& block, const Stmt& stmt, Scope& scope, const IntRange& range, const Type* indexType);
    void elaborateInstance(const Stmt& s, Scope& scope);
    /// Port of an entity with its (constrained) type for one instantiation.
    struct PortSpec {
        std::string key;
        std::string display;
        Mode mode = Mode::In;
        const Type* type = nullptr;
        const Expr* defaultExpr = nullptr;
        Loc loc;
        bool guardedSignal = false;
    };
    struct PortConnection {
        ir::SigSpec bits;
        BitMask connected;
        bool bad = false;
    };
    struct EntityPorts {
        std::vector<PortSpec> specs;
        std::optional<Scope> foreignDefaults; ///< scope before port and entity declarations are added
    };
    /// Child port net -> part of the formal port object (parallel to ModuleBody::ports).
    struct PortPiece {
        std::size_t port = 0;        ///< index into the entity's PortSpec list
        std::uint32_t offset = 0;
        std::uint32_t width = 0;
    };
    struct AssociatedRange {
        std::uint32_t first;
        std::uint32_t end;
        Loc location;
    };
    bool checkAssociationOrder(const Assoc& association, std::optional<Loc>& firstNamed, const char* code,
                               std::string_view description);
    /// Keep the first association to each bit, including explicitly open bits.
    static std::optional<Loc> recordAssociationRange(std::vector<AssociatedRange>& ranges, std::uint32_t first,
                                                     std::uint32_t width, Loc location);
    struct GenericActual {
        const Expr* formal; ///< null for an entire generic
        const Expr* expr;
        Loc location;
        Scope* scope = nullptr;
        bool incremental = false;
        const Expr* designator = nullptr; ///< original named formal, including a whole name
    };
    using GenericActuals = std::map<std::string, std::vector<GenericActual>>;
    using ForeignGenericActuals = std::map<std::string, const ir::InstanceParam*>;
    static std::vector<std::string> genericFormalKeys(const std::vector<InterfaceDecl>& declarations);
    GenericActuals collectGenericActuals(const std::vector<Assoc>& associations,
                                         const std::vector<std::string>& positional, const std::string& owner,
                                         Scope* scope = nullptr, bool incrementalLayer = false);
    void checkGenericNames(const GenericActuals& values, const std::vector<std::string>& positional,
                           const std::string& owner, std::optional<Loc> fallback = std::nullopt);
    bool bindGenericInterface(const std::vector<InterfaceDecl>& declarations, Scope& scope, const std::string& owner,
                              const GenericActuals& values, Ctx* sourceCtx, const Scope* componentValues, Loc loc,
                              const ForeignGenericActuals& foreign = {});
    bool bindGenericMap(const std::vector<InterfaceDecl>& formals, Scope& scope, const std::string& owner,
                        const std::vector<Assoc>& map, Ctx& caller, Loc loc);
    SVal bindGenericParts(const Ident& name, const Type* type, const SVal& initial,
                          const std::vector<GenericActual>& actuals, Ctx& parent);
    struct GenericScopes {
        Scope* entity = nullptr;
        Scope* component = nullptr;
    };
    /// Evaluate instance actuals in the caller and defaults where declared.
    /// In a component instance, bind the local interface before the entity.
    /// The entity scope is null if a required static value cannot be bound.
    GenericScopes bindGenerics(const DesignUnit& entity, const std::string& lib, const std::vector<Assoc>* map,
                                const Symbol* component, Ctx* parent, Loc l, std::string& canon, std::string& params,
                                const Scope::ComponentBinding* configuration = nullptr,
                                const Scope::ComponentBinding* incremental = nullptr);
    Scope* bindForeignGenerics(const DesignUnit& entity, const std::string& lib,
                               const std::vector<ir::InstanceParam>& params, std::string& canon, std::string& text);
    std::vector<PortSpec> portSpecs(const std::vector<InterfaceDecl>& ports, Scope* scope);
    ir::SigSpec inputPortDefault(const PortSpec& p, Scope* scope);
    Scope* bindingScope(const Scope::ComponentBinding& binding, const Scope& local);
    struct PortMap {
        const std::vector<Assoc>& associations;
        Scope& scope;
    };
    std::vector<PortConnection> bindPorts(std::vector<PortSpec>& specs, const std::vector<Assoc>& map, Ctx& caller,
                                          Scope& defaults, const std::string& instance, const std::string& owner,
                                          Loc loc, const Decl* implicitComponent = nullptr,
                                          Scope* componentDefaults = nullptr,
                                          std::map<int, BitMask>* bindingCoverage = nullptr,
                                          std::optional<PortMap> incremental = std::nullopt, bool blockMap = false);
    bool elaborateBlockPorts(const Stmt& block, Scope& scope, Ctx& caller, const std::string& name);
    bool elaborateBlockGuard(const Expr& condition, Scope& scope, Ctx& caller, const std::string& name);
    std::optional<std::vector<PortConnection>> bindConfigurationPorts(
        std::vector<PortSpec>& specs, const Stmt& instance, Ctx& caller, const Scope::ComponentBinding& binding,
        Scope& componentGenerics, Scope& entityGenerics, const std::string& instanceName, const std::string& entityName,
        const Scope::ComponentBinding* incremental);
    ir::ModuleId bodyFor(const DesignUnit& entity, const DesignUnit& arch, const std::string& lib, Scope* entityScope,
                         const std::vector<PortSpec>& ports, const std::string& canon, const std::string& params,
                         Loc instLoc, ConfigurationSelection selection = {});
    const DesignUnit* findEntity(const std::string& lib, const std::string& name, std::string* foundLib);
    const DesignUnit* useVisibleEntity(const Scope& scope, const std::string& name, std::string& foundLib,
                                       bool& ambiguous);
    const DesignUnit* defaultComponentEntity(const Symbol& component, const Scope& scope, std::string& foundLib);
    const DesignUnit* defaultArchitecture(const std::string& lib, const DesignUnit& entity);
    const DesignUnit* namedArchitecture(const DesignUnit& entity, const std::string& key);
    void collectInstantiated(const std::vector<StmtPtr>& stmts, const std::string& lib, std::set<std::string>& out) const;
    void elaborateForeignInstance(const Stmt& s, Scope& scope, const std::string& module,
                                  const Symbol* componentDecl);
    std::optional<std::vector<ir::InstanceParam>> bindForeignParameters(
        const Stmt& s, Scope& scope, const std::string& module, const std::vector<std::string>& foreignNames,
        const Symbol* componentDecl, Scope*& componentScope);
    /// Attributes specified for the label of an instance statement.
    std::vector<ir::Attribute> labelAttributes(const Scope& scope, const std::string& label) const;
    SVal fromForeign(const ir::InstanceParam& p, const std::string& generic, const Type* t, Loc l);
    std::optional<ir::InstanceParam> toForeign(const SVal& v);
    const std::vector<ir::InstanceParam>* foreignParams_ = nullptr;
    std::map<std::size_t, std::vector<PortPiece>> portPieces_; ///< by ModuleId index
    std::map<std::size_t, EntityPorts> entityPorts_;          ///< by ModuleId index

    std::unordered_map<const Type*, std::size_t> genericTypeIds_; ///< arena type identity in encounter order
    std::unordered_map<const Symbol*, std::size_t> genericSubprogramIds_;
    std::unordered_map<const PackageInfo*, std::size_t> genericPackageIds_;
    std::map<BodyKey, ir::ModuleId> bodies_;
    std::shared_ptr<ir::Design> design_;
    std::vector<SourceFileEntry>& files_;
    DiagnosticSink& sink_;
    ElabOptions opts_;
    int errors_ = 0;
    int depth_ = 0;
    std::unordered_set<std::string> reported_;
    /// The assignment being executed assigns an (others => x) aggregate: a
    /// slice target may then have variable bounds (Target::masked).
    bool othersValue_ = false;
    /// textio reads executed so far: a function that reads a file has a
    /// result that is not known at elaboration time
    std::uint64_t fileReads_ = 0;
};

} // namespace opencdc::vhdl
