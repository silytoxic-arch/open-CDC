#pragma once
// Private to the slang adapter: converts slang's elaborated AST into the
// OpenCDC Design IR. Not part of any public interface.

#include "core/Diagnostic.h"
#include "core/Progress.h"
#include "core/SourceLocation.h"
#include "frontend/Frontend.h"
#include "frontend/MixedSupport.h"
#include "ir/BodyEditor.h"
#include "ir/Design.h"

#include <slang/ast/Compilation.h>
#include <slang/ast/Expression.h>
#include <slang/ast/expressions/OperatorExpressions.h>
#include <slang/ast/Statement.h>
#include <slang/ast/symbols/BlockSymbols.h>
#include <slang/ast/symbols/CompilationUnitSymbols.h>
#include <slang/ast/symbols/InstanceSymbols.h>
#include <slang/ast/symbols/MemberSymbols.h>
#include <slang/ast/symbols/ValueSymbol.h>
#include <slang/text/SourceManager.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace opencdc::frontend::detail {

namespace sast = slang::ast;

/// Map from symbols to values that iterates in insertion order (pointer-keyed
/// hash maps would make the IR depend on memory layout).
template <class V>
class OrderedSymMap {
public:
    using Key = const sast::ValueSymbol*;

    V* find(Key k) {
        auto it = index_.find(k);
        return it == index_.end() ? nullptr : &items_[it->second].second;
    }
    const V* find(Key k) const {
        auto it = index_.find(k);
        return it == index_.end() ? nullptr : &items_[it->second].second;
    }
    V& operator[](Key k) {
        auto [it, inserted] = index_.try_emplace(k, items_.size());
        if (inserted)
            items_.emplace_back(k, V{});
        return items_[it->second].second;
    }
    [[nodiscard]] auto begin() const { return items_.begin(); }
    [[nodiscard]] auto end() const { return items_.end(); }
    [[nodiscard]] bool empty() const { return items_.empty(); }
    /// Removes the entries whose key satisfies `pred` (the order of the rest is kept).
    template <class Pred>
    void eraseIf(Pred pred) {
        std::vector<std::pair<Key, V>> kept;
        for (auto& item : items_)
            if (!pred(item.first))
                kept.push_back(std::move(item));
        items_ = std::move(kept);
        index_.clear();
        for (std::size_t i = 0; i < items_.size(); ++i)
            index_.emplace(items_[i].first, i);
    }

private:
    std::vector<std::pair<Key, V>> items_;
    std::unordered_map<Key, std::size_t> index_;
};

using BitMask = std::vector<bool>;

/// Symbolic state of a procedural block during execution.
struct ProcState {
    OrderedSymMap<ir::SigSpec> cur; ///< values visible to reads (blocking semantics)
    OrderedSymMap<ir::SigSpec> nba; ///< pending non-blocking next values
    OrderedSymMap<BitMask> any;     ///< bits written on at least one path
    OrderedSymMap<BitMask> all;     ///< bits written on every path
    std::unordered_set<const sast::ValueSymbol*> blockingWritten;
    std::unordered_set<const sast::ValueSymbol*> nbaWritten;
    bool returned = false;          ///< function body executed `return`
};

/// slang location -> OpenCDC location (macro expansions map to the point of use).
SourceLocation convertLocation(const slang::SourceManager& sm, slang::SourceLocation loc);

/// One assignment destination: bits [offset, offset+width) of a symbol, or
/// a dynamically indexed element inside region [offset, offset+regionWidth).
struct LTarget {
    const sast::ValueSymbol* sym = nullptr;
    std::uint32_t offset = 0;
    std::uint32_t width = 0;
    std::uint32_t lowDiscard = 0;   ///< Low RHS bits outside the destination.
    std::uint32_t highDiscard = 0;  ///< High RHS bits outside the destination.
    bool twoState = false;          ///< Integral destination with two-state storage.
    bool dynamic = false;
    ir::SigSpec index;
    std::int32_t indexAdjustment = 0;
    bool clipPartialWrite = false;
    std::uint32_t unitWidth = 0;    ///< width of one indexable element (index granularity)
    bool indexSigned = false;
    std::uint32_t regionWidth = 0;
    std::int32_t left = 0;
    std::int32_t right = 0;
    bool sub = false;               ///< dynamic: only [subOffset, +width) of the element is written
    std::uint32_t subOffset = 0;
    /// dynamic: the written part of the element is itself selected by a variable
    /// index (mem[i][j]); subOffset is then unused
    bool subDynamic = false;
    ir::SigSpec subIndex;
    bool subIndexSigned = false;
    std::int32_t subIndexAdjustment = 0;
    bool subClipPartialWrite = false;
    std::uint32_t subUnitWidth = 0;
    std::int32_t subLeft = 0;
    std::int32_t subRight = 0;
    /// subDynamic: only [subInnerOffset, +width) of the selected part is written
    /// (mem[i][j][0]); subElemWidth is the width of that part
    bool subInner = false;
    std::uint32_t subInnerOffset = 0;
    std::uint32_t subElemWidth = 0;

    std::uint32_t writeWidth() const { return width - lowDiscard - highDiscard; }
};

LTarget wholeTarget(const sast::ValueSymbol* sym, std::uint32_t width);

class IrBuilder;

/// Builds one ModuleBody from one (canonical) slang instance body.
class BodyBuilder {
public:
    BodyBuilder(IrBuilder& owner, const sast::InstanceBodySymbol& body);
    ir::ModuleBody build();
    [[nodiscard]] std::unordered_map<const sast::Symbol*, ir::NetId> takeNetMap() { return std::move(netOf_); }

    // ---- shared helpers (IrBuilder.cpp) ----
    ir::SigSpec lower(const sast::Expression& e);
    /// The current value of a compound assignment's target (a op= b: slang's
    /// right-hand side is "LValueReference op b").
    std::vector<ir::SigSpec> lvalueRef_;
    std::optional<std::vector<LTarget>> lvalue(const sast::Expression& e);
    std::optional<ir::SigSpec> staticTargetBits(const LTarget& target);
    ir::SigSpec bindTwoStateOutputs(const std::vector<LTarget>& targets, const ir::SigSpec& actual,
                                   slang::SourceLocation where);
    ir::SigSpec coerceTwoState(ir::SigSpec signal, slang::SourceLocation where);
    ir::SigSpec coerceFlatType(ir::SigSpec signal, const sast::Type& type, slang::SourceLocation where);
    ir::SigSpec cell(ir::CellKind kind, std::vector<ir::SigSpec> inputs, std::uint32_t width,
                     slang::SourceLocation loc, bool isSigned = false);
    ir::SigSpec emit(ir::Cell c);
    ir::SigSpec toBool(const ir::SigSpec& s, slang::SourceLocation loc);
    ir::SigSpec opaque(const sast::Expression& e, const std::string& what);
    void unsupported(const std::string& code, const std::string& what, slang::SourceLocation loc);
    void warn(const std::string& code, Severity sev, const std::string& msg, slang::SourceLocation loc);
    [[nodiscard]] SourceLocation loc(slang::SourceLocation l) const;
    [[nodiscard]] std::uint32_t widthOf(const sast::ValueSymbol& sym) const;
    std::optional<ir::NetId> netFor(const sast::ValueSymbol& sym);

private:
    // declarations and structure (IrBuilder.cpp)
    void declarePorts();
    void declareScope(const sast::Scope& scope);
    void lowerScope(const sast::Scope& scope);
    void lowerMember(const sast::Symbol& member);
    void lowerContinuousAssign(const sast::ContinuousAssignSymbol& ca);
    void lowerNetInitializer(const sast::ValueSymbol& sym, const sast::Expression* init);
    void lowerInstance(const sast::InstanceSymbol& inst);
    void lowerPrimitive(const sast::PrimitiveInstanceSymbol& prim);
    void lowerUninstantiated(const sast::UninstantiatedDefSymbol& u);
    ir::SigSpec lowerForeignOutput(const sast::Expression& expr, const sast::UninstantiatedDefSymbol& u,
                                   const VhdlPortDeclaration& formal);
    ir::SigSpec lowerForeignInput(const sast::Expression& expr, const sast::UninstantiatedDefSymbol& instance,
                                  const VhdlPortDeclaration& formal, std::uint32_t width);
    void lowerForeignWildcard(const sast::UninstantiatedDefSymbol& u, std::string_view entityKey,
                              slang::SourceRange range, ir::ChildInstance& child);
    std::string relativeName(const sast::Symbol& sym) const;
    bool isModuleLevelStorage(const sast::ValueSymbol& sym) const;

    // SystemVerilog interfaces (IrBuilder.cpp): an interface instance is
    // flattened into the body that declares it ("ia.data"); a module with an
    // interface port gets one port per interface member it uses ("b.data").
    struct IfaceRef {
        const sast::InstanceSymbol* inst = nullptr; ///< the interface instance
        std::string rel;                            ///< member path inside it
    };
    [[nodiscard]] std::optional<IfaceRef> ifaceRef(const sast::Symbol& sym) const;
    /// The variable/net a value reference designates when it is reachable here
    /// (modport ports resolved to the interface member), or nullptr.
    const sast::ValueSymbol* ifaceTarget(const sast::ValueSymbol& sym);
    /// The connection expression of a modport port with an explicit
    /// expression (".g(gray)"), or nullptr.
    [[nodiscard]] const sast::Expression* modportExpression(const sast::ValueSymbol& sym) const;
    void lowerInterfaceInstance(const sast::InstanceSymbol& inst);
    void bindInterfacePort(const sast::PortConnection& pc, ir::ChildInstance& ci, ir::ModuleId cid);
    void finishVirtualPorts();

    // expressions (IrBuilder.cpp)
    ir::SigSpec lowerImpl(const sast::Expression& e);
    ir::SigSpec lowerUnary(const sast::Expression& e);
    ir::SigSpec lowerBinary(const sast::Expression& e);
    ir::SigSpec wildcardEqual(const ir::SigSpec& lhs, const ir::SigSpec& rhs, bool isSigned,
                              slang::SourceLocation location);
    /// `v` matches the item of an `inside` set or a `case ... inside` item: a value
    /// range [lo:hi] ($ for no bound) compares, a value is a wildcard equality (its x and
    /// z bits match anything). nullopt: not analyzed (tolerance ranges, unpacked arrays).
    std::optional<ir::SigSpec> insideItem(const ir::SigSpec& v, bool vSigned, const sast::Expression& item,
                                          slang::SourceLocation l);
    ir::SigSpec lowerSelect(const sast::Expression& e);
    ir::SigSpec lowerCall(const sast::Expression& e);
    /// The bitstream of a streaming concatenation ({>>{a, b}}, {<<8{x}}); nullopt: not analyzed
    /// (a `with` clause, an operand that is not integral).
    std::optional<ir::SigSpec> lowerStream(const sast::StreamingConcatenationExpression& s);
    /// `v` is the internal signal of an output port of a direct child instance whose
    /// connection is the whole port: that connection (read through a hierarchical name).
    const sast::Expression* childOutputConnection(const sast::ValueSymbol& v);
    std::optional<ir::SigSpec> tryConstant(const sast::Expression& e);
    bool lvalueInto(const sast::Expression& e, std::vector<LTarget>& out);

public:
    // procedural lowering (ProcessLowering.cpp)
    ir::SigSpec read(const sast::ValueSymbol& sym);
    void assignTargets(const std::vector<LTarget>& targets, const ir::SigSpec& value, bool nonBlocking,
                       slang::SourceLocation l);
    ir::SigSpec inlineFunction(const sast::Expression& call);

private:
    void lowerProcedure(const sast::ProceduralBlockSymbol& pb);
    void lowerInitial(const sast::Statement& body, slang::SourceLocation l);
    void lowerComb(const sast::Statement& body, bool intendedLatch, slang::SourceLocation l);
    void lowerSequential(const sast::Statement& body,
                         std::vector<std::pair<ir::Edge, const sast::Expression*>> events, slang::SourceLocation l);
    void exec(const sast::Statement& s, ProcState& st);
    void execExpressionStatement(const sast::Expression& e, ProcState& st);
    void execCase(const sast::Statement& s, ProcState& st);
    [[nodiscard]] ir::SigSpec exactMatchInputs(const ir::SigSpec& condition) const;
    [[nodiscard]] bool caseCovers(ir::CellKind comparison, const ir::SigSpec& selector,
                                  const std::vector<ir::ConstBits>& items) const;
    void execFor(const sast::Statement& s, ProcState& st);
    void execWhile(const sast::Statement& s, ProcState& st);
    int quiet_ = 0; ///< > 0: a trial run (execWhile's bound): no diagnostics
    void execTaskCall(const sast::CallExpression& call, ProcState& st, slang::SourceLocation l);
    void merge(const ir::SigSpec& cond, ProcState& thenSt, ProcState& elseSt, ProcState& out,
               slang::SourceLocation l);
    ir::SigSpec defaultValue(const sast::ValueSymbol& sym);
    ir::SigSpec nbaBase(const ProcState& st, const sast::ValueSymbol& sym);
    struct ResetCondition {
        ir::SigSpec signal;
        bool activeHigh;
        std::optional<bool> nonBinaryActive;
    };
    std::optional<ResetCondition> resetCondition(const sast::Expression& cond);

    IrBuilder& owner_;
    const sast::InstanceBodySymbol& sym_;
    ir::ModuleBody body_;
    std::string prefix_; ///< hierarchical path prefix of symbols in this body ("top.u_rx.")
    bool deferDriverChecks_ = false; ///< explicitly connected VHDL outputs receive their direction during binding
    std::unordered_map<const sast::Symbol*, ir::NetId> netOf_;
    ir::BodyEditor ed_{body_}; ///< cell creation, control extraction, cleanup (shared with the VHDL frontend)
    /// memories (unpacked arrays) written by several procedural blocks (a true
    /// dual-port RAM): each writing block writes its own copy.
    struct SharedMemory {
        std::vector<const sast::ProceduralBlockSymbol*> writers;
        std::vector<ir::NetId> copies; ///< aligned with writers; copies[0] is the declared net
        ir::NetId defaultRead; ///< read without a process-local blocking update
    };
    struct SharedRead {
        const sast::ValueSymbol* memory;
        ir::NetId result;
        std::optional<ir::NetId> writer;
        ir::SigSpec own;
    };
    std::unordered_map<const sast::ValueSymbol*, SharedMemory> sharedMem_;
    std::vector<SharedRead> sharedReads_;
    std::unordered_set<ir::NetId> unverifiedInitialValues_;
    struct InitialState {
        BitMask known;
        BitMask processWrites;
    };
    std::unordered_map<ir::NetId, InitialState> initialStates_;
    const sast::ProceduralBlockSymbol* curBlock_ = nullptr; ///< the block being lowered
    bool inInitial_ = false; ///< lowering an initial block (power-up values)
    void findSharedMemories(const sast::Scope& scope);
    /// the copy of a shared memory written by the block being lowered
    std::optional<ir::NetId> ownCopy(const sast::ValueSymbol& s) const;
    /// Reserve a read until the written regions of each copy are known.
    ir::SigSpec sharedRead(const sast::ValueSymbol& s, const ir::SigSpec& own);
    void resolveSharedReads();
    void loadMemoryFile(const sast::CallExpression& call);
    void materializeInitialValues();
    void lowerProcedureBody(const sast::ProceduralBlockSymbol& pb);
    /// conditions of the enclosing 'if ... else if' chain (lowering an else branch)
    std::vector<ir::SigSpec> elseChain_;
    bool elseChainUnique_ = false; ///< the chain is unique / priority if
    std::unordered_set<const sast::ValueSymbol*> loopVars_;     ///< variables used as for-loop indices
    /// Combinational block: variables assigned both ways, whose non-blocking
    /// assignments are lowered as blocking ones (synthesis semantics)
    std::unordered_set<const sast::ValueSymbol*> nbaAsBlocking_;
    ProcState* proc_ = nullptr;                                 ///< non-null inside procedural code
    int inlineDepth_ = 0;
    const sast::ValueSymbol* retVar_ = nullptr;                 ///< return variable of the function being inlined
    std::unordered_map<const sast::Symbol*, std::string> portOfIface_; ///< interface instance -> port name
    struct VirtualPort {
        ir::NetId net;
        std::string name;
        bool byUse = false; ///< the instance is on several interface ports: no single modport direction
    };
    std::unordered_set<const sast::Symbol*> ifaceOnSeveralPorts_; ///< e.g. .s_axis_event(e), .m_axis_event(e)
    std::vector<VirtualPort> virtualPorts_;
    std::unordered_map<const sast::Symbol*, ir::PortDir> modportDir_; ///< interface member -> modport direction
    std::unordered_set<std::uint32_t> drivenByChild_;                 ///< nets driven through a child's interface port
};

/// Drives the conversion of the whole design.
class IrBuilder {
public:
    IrBuilder(const slang::SourceManager& sm, DiagnosticSink& sink, const FrontendInput& input);
    /// Definitions provided by another language (mixed designs): instances of
    /// them are kept as unresolved children with their parameters and ports.
    void setForeignDefinitions(std::set<std::string> names, const VhdlPortDeclarations* vhdlPorts,
                               const VhdlInputWidthResolver& inputWidths) {
        foreign_ = std::move(names);
        vhdlPorts_ = vhdlPorts;
        vhdlInputWidths_ = inputWidths;
        mixed_ = true;
    }
    [[nodiscard]] bool mixed() const noexcept { return mixed_; }
    void setBlackBoxUnknown(bool b) noexcept { blackBoxUnknown_ = b; }
    void setVendorModels(const std::set<std::string>& models) { vendorModels_ = &models; }
    [[nodiscard]] bool isVendorModel(const std::string& name) const {
        return vendorModels_ && vendorModels_->contains(name);
    }
    [[nodiscard]] bool blackBoxUnknown() const noexcept { return blackBoxUnknown_; }
    [[nodiscard]] const std::set<std::string>& foreignDefinitions() const noexcept { return foreign_; }
    [[nodiscard]] const std::vector<VhdlPortDeclaration>* foreignPorts(std::string_view key) const;
    [[nodiscard]] std::vector<std::uint32_t> foreignInputWidths(const ir::ChildInstance& instance) const {
        return vhdlInputWidths_ ? vhdlInputWidths_(instance) : std::vector<std::uint32_t>{};
    }

    std::shared_ptr<ir::Design> build(const sast::RootSymbol& root);

    // ---- used by BodyBuilder ----
    ir::ModuleId bodyFor(const sast::InstanceSymbol& inst);
    [[nodiscard]] const std::unordered_map<const sast::Symbol*, ir::NetId>& netMap(ir::ModuleId id) const {
        return netMaps_.at(id.index());
    }
    [[nodiscard]] SourceLocation loc(slang::SourceLocation l) const;
    void report(Diagnostic d) { sink_.report(std::move(d)); }
    void checkpoint() const { input_.checkpoint(); }
    [[nodiscard]] const FrontendInput& input() const { return input_; }
    DiagnosticSink& sink() { return sink_; }
    ir::Design& design() { return *design_; }

private:
    const slang::SourceManager& sm_;
    DiagnosticSink& sink_;
    const FrontendInput& input_;
    std::shared_ptr<ir::Design> design_;
    std::unordered_map<const sast::InstanceBodySymbol*, ir::ModuleId> built_;
    std::vector<std::unordered_map<const sast::Symbol*, ir::NetId>> netMaps_;
    int depth_ = 0;
    std::set<std::string> foreign_;
    const std::set<std::string>* vendorModels_ = nullptr;
    const VhdlPortDeclarations* vhdlPorts_ = nullptr;
    VhdlInputWidthResolver vhdlInputWidths_;
    bool mixed_ = false;
    bool blackBoxUnknown_ = false;
};

} // namespace opencdc::frontend::detail
