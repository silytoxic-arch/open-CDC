// Structural part of the slang -> Design IR conversion: declarations,
// continuous assignments, instances, primitives and expression lowering.
// Procedural code is in ProcessLowering.cpp.

#include "frontend/slang_adapter/IrBuilder.h"
#include "frontend/MixedSupport.h"

#include "ir/ConstFold.h"
#include "ir/Dump.h"

#include <slang/ast/ASTVisitor.h>
#include <slang/ast/EvalContext.h>
#include <slang/ast/expressions/AssignmentExpressions.h>
#include <slang/ast/expressions/AssertionExpr.h>
#include <slang/ast/expressions/CallExpression.h>
#include <slang/ast/expressions/LiteralExpressions.h>
#include <slang/syntax/AllSyntax.h>
#include <slang/ast/expressions/ConversionExpression.h>
#include <slang/ast/expressions/LiteralExpressions.h>
#include <slang/ast/expressions/MiscExpressions.h>
#include <slang/ast/expressions/OperatorExpressions.h>
#include <slang/ast/expressions/SelectExpressions.h>
#include <slang/ast/symbols/AttributeSymbol.h>
#include <slang/ast/symbols/ParameterSymbols.h>
#include <slang/ast/symbols/PortSymbols.h>
#include <slang/ast/symbols/SubroutineSymbols.h>
#include <slang/ast/symbols/VariableSymbols.h>
#include <slang/ast/types/AllTypes.h>
#include <slang/ast/types/Type.h>
#include <slang/ast/types/NetType.h>
#include <slang/numeric/SVInt.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

namespace opencdc::frontend::detail {

using namespace opencdc::ir;

// ============================================================================
// Helpers
// ============================================================================

SourceLocation convertLocation(const slang::SourceManager& sm, slang::SourceLocation l) {
    if (!l.valid())
        return {};
    l = sm.getFullyExpandedLoc(l);
    if (!l.valid())
        return {};
    SourceLocation out;
    const auto& full = sm.getFullPath(l.buffer());
    if (full.empty()) {
        out.file = std::string(sm.getFileName(l));
    }
    else {
        const auto u8 = full.generic_u8string();
        out.file.assign(u8.begin(), u8.end());
    }
    out.line = static_cast<std::uint32_t>(sm.getLineNumber(l));
    out.column = static_cast<std::uint32_t>(sm.getColumnNumber(l));
    return out;
}

namespace {

ConstBits fromSVInt(const slang::SVInt& v, std::uint32_t width) {
    std::vector<Logic> bits(width, Logic::L0);
    const auto vw = v.getBitWidth();
    for (std::uint32_t i = 0; i < width; ++i) {
        if (i >= vw) {
            bits[i] = (v.isSigned() && vw > 0 && v[static_cast<std::int32_t>(vw - 1)].value == 1) ? Logic::L1
                                                                                                 : Logic::L0;
            continue;
        }
        const slang::logic_t b = v[static_cast<std::int32_t>(i)];
        if (b.value == slang::logic_t::z.value)
            bits[i] = Logic::Z;
        else if (b.isUnknown())
            bits[i] = Logic::X;
        else
            bits[i] = b.value ? Logic::L1 : Logic::L0;
    }
    return ConstBits(std::move(bits));
}

/// An unpacked type stored as a flat vector: integral, or fixed-size unpacked
/// arrays and unpacked structs of such types. Arrays keep the left element most
/// significant; an unpacked struct keeps its first field at bit 0 (slang's
/// FieldSymbol::bitOffset).
bool flatUnpacked(const slang::ast::Type& type) {
    const auto& t = type.getCanonicalType();
    if (t.isIntegral())
        return true;
    if (t.isUnpackedArray() && t.isFixedSize())
        return t.getArrayElementType() && flatUnpacked(*t.getArrayElementType());
    if (t.isUnpackedStruct()) {
        const auto& st = t.as<slang::ast::UnpackedStructType>();
        return !st.fields.empty() && std::ranges::all_of(st.fields, [](const slang::ast::FieldSymbol* f) {
            return flatUnpacked(f->getType());
        });
    }
    return false;
}

std::uint32_t typeWidth(const slang::ast::Type& t) {
    if (t.isIntegral())
        return t.getBitWidth();
    if (flatUnpacked(t))
        return static_cast<std::uint32_t>(t.getBitstreamWidth());
    return 0;
}

/// A constant of a flat unpacked type (a localparam table) in the storage
/// layout of flatUnpacked().
std::optional<ConstBits> flatConstant(const slang::ConstantValue& cv, const slang::ast::Type& type) {
    const auto& t = type.getCanonicalType();
    if (t.isIntegral()) {
        if (!cv.isInteger())
            return std::nullopt;
        return fromSVInt(cv.integer(), t.getBitWidth());
    }
    if (!cv.isUnpacked() || !flatUnpacked(t))
        return std::nullopt;
    const auto elems = cv.elements();
    ConstBits out;
    if (t.isUnpackedArray()) {
        const auto* et = t.getArrayElementType();
        for (auto it = elems.rbegin(); it != elems.rend(); ++it) { // first (left) element most significant
            auto b = flatConstant(*it, *et);
            if (!b)
                return std::nullopt;
            out.append(*b);
        }
    }
    else {
        const auto& fields = t.as<slang::ast::UnpackedStructType>().fields;
        if (fields.size() != elems.size())
            return std::nullopt;
        for (std::size_t i = 0; i < fields.size(); ++i) { // first field at bit 0
            auto b = flatConstant(elems[i], fields[i]->getType());
            if (!b)
                return std::nullopt;
            out.append(*b);
        }
    }
    if (out.width() != typeWidth(t))
        return std::nullopt;
    return out;
}

std::uint32_t exprWidth(const slang::ast::Expression& e) {
    return typeWidth(*e.type);
}

PortDir convertDir(slang::ast::ArgumentDirection d) {
    switch (d) {
        case slang::ast::ArgumentDirection::In: return PortDir::In;
        case slang::ast::ArgumentDirection::Out: return PortDir::Out;
        case slang::ast::ArgumentDirection::InOut:
        case slang::ast::ArgumentDirection::Ref: return PortDir::InOut;
    }
    return PortDir::None;
}

/// Index range and element width of something that can be selected from.
struct SelectInfo {
    std::int32_t left = 0;
    std::int32_t right = 0;
    std::uint32_t elemWidth = 1;
};

std::optional<SelectInfo> selectInfo(const slang::ast::Type& type) {
    const auto& t = type.getCanonicalType();
    if (t.isPackedArray() || (t.isUnpackedArray() && t.isFixedSize())) {
        auto r = t.getFixedRange();
        const auto* elem = t.getArrayElementType();
        if (!elem)
            return std::nullopt;
        const std::uint32_t ew = typeWidth(*elem);
        if (ew == 0)
            return std::nullopt;
        return SelectInfo{r.left, r.right, ew};
    }
    if (t.isIntegral()) {
        return SelectInfo{static_cast<std::int32_t>(t.getBitWidth()) - 1, 0, 1};
    }
    return std::nullopt;
}

/// Verilog string literals are integers; show attribute values written as
/// strings ("TRUE") as strings again.
std::string attributeText(const slang::ConstantValue& v) {
    if (v.isString())
        return "\"" + v.str() + "\"";
    if (v.isInteger()) {
        const auto& i = v.integer();
        const auto w = i.getBitWidth();
        if (w >= 8 && w % 8 == 0 && !i.hasUnknown()) {
            std::string text;
            bool printable = true;
            for (std::uint32_t byte = w / 8; byte-- > 0 && printable;) {
                unsigned c = 0;
                for (std::uint32_t b = 0; b < 8; ++b)
                    if (i[static_cast<std::int32_t>(byte * 8 + b)].value == 1)
                        c |= 1U << b;
                if (c == 0 && text.empty())
                    continue; // leading zero padding
                printable = c >= 0x20 && c < 0x7f;
                text += static_cast<char>(c);
            }
            if (printable && !text.empty())
                return "\"" + text + "\"";
        }
    }
    return v.toString();
}

std::optional<std::int64_t> constIndex(const SigSpec& s, bool isSigned) {
    auto c = s.asConst();
    if (!c || c->width() == 0 || c->width() > 64)
        return std::nullopt;
    if (isSigned)
        return c->toInt();
    auto u = c->toUint();
    if (!u || *u > static_cast<std::uint64_t>(INT64_MAX))
        return std::nullopt;
    return static_cast<std::int64_t>(*u);
}

} // namespace

// ============================================================================
// IrBuilder
// ============================================================================

IrBuilder::IrBuilder(const slang::SourceManager& sm, DiagnosticSink& sink, const CancellationToken* cancellation)
    : sm_(sm), sink_(sink), cancellation_(cancellation) {}

SourceLocation IrBuilder::loc(slang::SourceLocation l) const {
    return convertLocation(sm_, l);
}

std::shared_ptr<Design> IrBuilder::build(const sast::RootSymbol& root) {
    design_ = std::make_shared<Design>();
    for (const auto* top : root.topInstances) {
        const ModuleId id = bodyFor(*top);
        if (id.valid())
            design_->addTop(id, cancellation_);
    }
    return design_;
}

ModuleId IrBuilder::bodyFor(const sast::InstanceSymbol& inst) {
    checkpoint();
    const sast::InstanceBodySymbol* b = inst.getCanonicalBody();
    if (!b)
        b = &inst.body;
    if (auto it = built_.find(b); it != built_.end())
        return it->second;

    if (++depth_ > 512) {
        --depth_;
        report({"IR-UNSUPPORTED-DEPTH", Severity::Error, "instance hierarchy too deep (> 512 levels)",
                loc(inst.location), {}});
        return {};
    }
    BodyBuilder builder(*this, *b);
    ModuleBody mb = builder.build();
    --depth_;
    const ModuleId id = design_->addBody(std::move(mb));
    netMaps_.push_back(builder.takeNetMap());
    built_.emplace(b, id);
    return id;
}

// ============================================================================
// BodyBuilder: declarations and structure
// ============================================================================

BodyBuilder::BodyBuilder(IrBuilder& owner, const sast::InstanceBodySymbol& body) : owner_(owner), sym_(body) {
    if (body.parentInstance)
        prefix_ = body.parentInstance->getHierarchicalPath() + ".";
}

SourceLocation BodyBuilder::loc(slang::SourceLocation l) const {
    return owner_.loc(l);
}

void BodyBuilder::unsupported(const std::string& code, const std::string& what, slang::SourceLocation l) {
    if (quiet_ > 0)
        return;
    const auto where = loc(l);
    owner_.design().unsupported.push_back({code, body_.name, what, where});
    owner_.report({code, Severity::Warning, what + " (not analyzed; modelled conservatively where possible)", where, {}});
}

void BodyBuilder::warn(const std::string& code, Severity sev, const std::string& msg, slang::SourceLocation l) {
    if (quiet_ > 0)
        return;
    owner_.report({code, sev, msg, loc(l), {}});
}

std::string BodyBuilder::relativeName(const sast::Symbol& s) const {
    std::string path = s.getHierarchicalPath();
    if (!prefix_.empty() && path.starts_with(prefix_))
        return path.substr(prefix_.size());
    return std::string(s.name);
}

ModuleBody BodyBuilder::build() {
    body_.name = std::string(sym_.getDefinition().name);
    body_.loc = loc(sym_.getDefinition().location);

    std::string params;
    for (const auto& m : sym_.members()) {
        if (m.kind != sast::SymbolKind::Parameter)
            continue;
        const auto& p = m.as<sast::ParameterSymbol>();
        if (!p.isPortParam())
            continue;
        if (!params.empty())
            params += ", ";
        params += std::string(p.name) + "=" + p.getValue().toString();
    }
    if (!params.empty())
        body_.params = "#(" + params + ")";

    declarePorts();
    declareScope(sym_);
    findSharedMemories(sym_);
    lowerScope(sym_);
    finishVirtualPorts();
    ed_.finish(owner_.sink(), [this](const std::vector<std::uint32_t>& remap) {
        for (auto& [sym, id] : netOf_)
            id = NetId{remap[id.index()]};
    });
    return std::move(body_);
}

bool BodyBuilder::isModuleLevelStorage(const sast::ValueSymbol& s) const {
    if (s.kind == sast::SymbolKind::Variable) {
        if (s.as<sast::VariableSymbol>().lifetime == sast::VariableLifetime::Automatic)
            return false;
    }
    else if (s.kind != sast::SymbolKind::Net) {
        return false;
    }
    // Function/task locals are never storage of the module.
    for (const sast::Scope* sc = s.getParentScope(); sc; sc = sc->asSymbol().getParentScope()) {
        const auto& owner = sc->asSymbol();
        if (owner.kind == sast::SymbolKind::Subroutine)
            return false;
        if (&owner == &sym_)
            return true;
    }
    return true;
}

std::uint32_t BodyBuilder::widthOf(const sast::ValueSymbol& s) const {
    if (auto it = netOf_.find(&s); it != netOf_.end())
        return body_.net(it->second).width;
    return typeWidth(s.getType());
}

namespace {
void collectFields(const sast::Type& t, const std::string& prefix, std::uint32_t base, std::vector<ir::NetField>& out) {
    if (t.kind != sast::SymbolKind::PackedStructType)
        return;
    for (const auto& f : t.as<sast::PackedStructType>().membersOfType<sast::FieldSymbol>()) {
        const auto& ft = f.getType().getCanonicalType();
        ir::NetField nf;
        nf.name = prefix + std::string(f.name);
        nf.offset = base + static_cast<std::uint32_t>(f.bitOffset);
        nf.width = static_cast<std::uint32_t>(ft.getBitWidth());
        out.push_back(nf);
        collectFields(ft, nf.name + ".", nf.offset, out);
    }
}
} // namespace

namespace {
/// Elements of an interface instance array (nested arrays flattened) with
/// their index suffix: {"[0]", ia[0]}, {"[1]", ia[1]}.
std::vector<std::pair<std::string, const sast::Symbol*>> interfaceArrayElements(const sast::Symbol& array) {
    std::vector<std::pair<std::string, const sast::Symbol*>> out;
    // the trailing "[i][j]" of an element's path
    auto indexSuffix = [](const std::string& path) {
        std::size_t start = path.size();
        while (start > 0 && path[start - 1] == ']') {
            const auto open = path.rfind('[', start - 1);
            if (open == std::string::npos)
                break;
            start = open;
        }
        return path.substr(start);
    };
    std::vector<const sast::Symbol*> work{&array};
    while (!work.empty()) {
        const auto* a = work.back();
        work.pop_back();
        for (const auto* e : a->as<sast::InstanceArraySymbol>().elements) {
            if (e->kind == sast::SymbolKind::InstanceArray)
                work.push_back(e);
            else if (e->kind == sast::SymbolKind::Instance)
                out.emplace_back(indexSuffix(e->getHierarchicalPath()), e);
        }
    }
    return out;
}
} // namespace

std::optional<NetId> BodyBuilder::netFor(const sast::ValueSymbol& s) {
    if (auto it = netOf_.find(&s); it != netOf_.end())
        return it->second;
    if (!isModuleLevelStorage(s))
        return std::nullopt;

    // members of interfaces: flattened here, or reached through an interface port
    std::optional<std::string> virtualName;
    bool byUse = false;
    if (auto r = ifaceRef(s)) {
        const std::string ipath = r->inst->getHierarchicalPath();
        if (prefix_.empty() || !(ipath + ".").starts_with(prefix_)) {
            auto it = portOfIface_.find(r->inst);
            if (it == portOfIface_.end())
                return std::nullopt; // another instance's interface: a plain hierarchical reference
            virtualName = it->second + "." + r->rel;
            byUse = ifaceOnSeveralPorts_.contains(r->inst);
        }
    }

    const auto& t = s.getType().getCanonicalType();
    Net n;
    n.name = virtualName ? *virtualName : relativeName(s);
    n.kind = s.kind == sast::SymbolKind::Net ? NetKind::Wire : NetKind::Variable;
    if (s.kind == sast::SymbolKind::Net) {
        const auto kind = s.as<sast::NetSymbol>().netType.netKind;
        using NK = sast::NetType;
        n.resolvedDrivers = kind == NK::Tri || kind == NK::Tri0 || kind == NK::Tri1 ||
                            kind == NK::WAnd || kind == NK::WOr || kind == NK::TriAnd || kind == NK::TriOr;
    }
    n.loc = loc(s.location);
    if (t.isIntegral()) {
        n.width = t.getBitWidth();
        n.isSigned = t.isSigned();
        n.msb = static_cast<std::int32_t>(n.width) - 1;
        n.lsb = 0;
        if (t.isPackedArray()) {
            const auto* elem = t.getArrayElementType();
            if (elem && elem->getBitWidth() == 1) {
                auto r = t.getFixedRange();
                n.msb = r.left;
                n.lsb = r.right;
                n.vector = true;
            }
        }
        if (t.kind == sast::SymbolKind::PackedStructType)
            collectFields(t, "", 0, n.fields);
    }
    else if (t.isUnpackedArray() && t.isFixedSize()) {
        const auto* elem = t.getArrayElementType();
        // a multi-dimensional unpacked array (wire [7:0] a [1:0][3:0]): an array of
        // the inner arrays, each element as wide as the whole inner array; a
        // select of the outer dimension gives the inner array, selected again
        const auto* inner = elem;
        while (inner && inner->getCanonicalType().isUnpackedArray() && inner->getCanonicalType().isFixedSize())
            inner = inner->getCanonicalType().getArrayElementType();
        if (!elem || !inner || !flatUnpacked(*inner)) {
            unsupported("IR-UNSUPPORTED-TYPE",
                        "array '" + std::string(s.name) + "' with non-integral or multi-dimensional elements",
                        s.location);
            return std::nullopt;
        }
        auto r = t.getFixedRange();
        n.elemWidth = typeWidth(*elem);
        n.arrayDepth = r.width();
        n.width = n.elemWidth * n.arrayDepth;
        n.msb = r.left;
        n.lsb = r.right;
    }
    else if (t.isUnpackedStruct() && flatUnpacked(t)) {
        n.width = typeWidth(t);
        n.msb = static_cast<std::int32_t>(n.width) - 1;
        n.lsb = 0;
    }
    else {
        unsupported("IR-UNSUPPORTED-TYPE",
                    "signal '" + std::string(s.name) + "' of type '" + t.toString() + "'", s.location);
        return std::nullopt;
    }
    if (n.width == 0)
        return std::nullopt;

    if (const auto* scope = s.getParentScope()) {
        for (const auto* attr : scope->getCompilation().getAttributes(s))
            n.attrs.push_back({std::string(attr->name), attributeText(attr->getValue())});
    }

    const NetId id = body_.addNet(std::move(n));
    netOf_.emplace(&s, id);
    if (virtualName)
        virtualPorts_.push_back({id, *virtualName, byUse});
    return id;
}

std::optional<BodyBuilder::IfaceRef> BodyBuilder::ifaceRef(const sast::Symbol& s) const {
    for (const sast::Scope* sc = s.getParentScope(); sc; sc = sc->asSymbol().getParentScope()) {
        const auto& owner = sc->asSymbol();
        if (owner.kind != sast::SymbolKind::InstanceBody)
            continue;
        const auto& body = owner.as<sast::InstanceBodySymbol>();
        if (!body.parentInstance || !body.parentInstance->isInterface())
            return std::nullopt;
        const std::string ipath = body.parentInstance->getHierarchicalPath() + ".";
        const std::string spath = s.getHierarchicalPath();
        if (!spath.starts_with(ipath))
            return std::nullopt;
        return IfaceRef{body.parentInstance, spath.substr(ipath.size())};
    }
    return std::nullopt;
}

const sast::Expression* BodyBuilder::modportExpression(const sast::ValueSymbol& sym) const {
    // modport m (input .g(gray[3:0])): the expression over interface members
    if (sym.kind != sast::SymbolKind::ModportPort)
        return nullptr;
    const auto& mp = sym.as<sast::ModportPortSymbol>();
    return mp.explicitConnection ? mp.getConnectionExpr() : nullptr;
}

const sast::ValueSymbol* BodyBuilder::ifaceTarget(const sast::ValueSymbol& sym) {
    const sast::ValueSymbol* s = &sym;
    if (s->kind == sast::SymbolKind::ModportPort) {
        const auto& mp = s->as<sast::ModportPortSymbol>();
        if (!mp.internalSymbol || !mp.internalSymbol->isValue())
            return nullptr; // modport expressions are not modelled
        s = &mp.internalSymbol->as<sast::ValueSymbol>();
        modportDir_.emplace(s, convertDir(mp.direction));
    }
    if (s->kind != sast::SymbolKind::Net && s->kind != sast::SymbolKind::Variable)
        return nullptr;
    if (!ifaceRef(*s))
        return nullptr;
    return netFor(*s) ? s : nullptr;
}

void BodyBuilder::lowerInterfaceInstance(const sast::InstanceSymbol& inst) {
    // the interface's signals and logic become part of this body ("ia.data")
    declareScope(inst.body);
    lowerScope(inst.body);
    for (const auto* pc : inst.getPortConnections()) {
        if (pc->port.kind != sast::SymbolKind::Port) {
            unsupported("IR-UNSUPPORTED-PORT", "interface port of interface instance '" + relativeName(inst) + "'",
                        inst.location);
            continue;
        }
        const auto& ps = pc->port.as<sast::PortSymbol>();
        const auto* expr = pc->getExpression();
        if (!ps.internalSymbol || !ps.internalSymbol->isValue() || !expr ||
            expr->kind == sast::ExpressionKind::EmptyArgument)
            continue;
        auto net = netFor(ps.internalSymbol->as<sast::ValueSymbol>());
        if (!net)
            continue;
        if (ps.direction == sast::ArgumentDirection::In) {
            const SigSpec v = lower(*expr).resized(body_.net(*net).width, false);
            body_.connections.push_back({body_.netSig(*net), v, ConnKind::Assign, loc(inst.location)});
        }
        else {
            const sast::Expression* lv = expr;
            if (expr->kind == sast::ExpressionKind::Assignment && expr->as<sast::AssignmentExpression>().isLValueArg())
                lv = &expr->as<sast::AssignmentExpression>().left();
            if (auto targets = lvalue(*lv))
                assignTargets(*targets, body_.netSig(*net), false, inst.location);
        }
    }
}

namespace {
/// Member `rel` ("data", "g.x") of an interface instance.
const sast::ValueSymbol* interfaceMember(const sast::InstanceSymbol& inst, const std::string& rel) {
    const sast::Scope* scope = &inst.body;
    std::size_t pos = 0;
    while (scope) {
        const auto dot = rel.find('.', pos);
        const std::string seg = rel.substr(pos, dot == std::string::npos ? std::string::npos : dot - pos);
        const sast::Symbol* sym = scope->find(seg);
        if (!sym)
            return nullptr;
        if (dot == std::string::npos)
            return sym->isValue() ? &sym->as<sast::ValueSymbol>() : nullptr;
        scope = sym->isScope() ? &sym->as<sast::Scope>() : nullptr;
        pos = dot + 1;
    }
    return nullptr;
}
} // namespace

void BodyBuilder::bindInterfacePort(const sast::PortConnection& pc, ChildInstance& ci, ModuleId cid) {
    const auto& ip = pc.port.as<sast::InterfacePortSymbol>();
    const auto conn = pc.getIfaceConn();
    if (!conn.first || !cid.valid() ||
        (conn.first->kind != sast::SymbolKind::Instance && conn.first->kind != sast::SymbolKind::InstanceArray)) {
        unsupported("IR-UNSUPPORTED-PORT", "interface port '" + std::string(ip.name) + "' of '" + ci.name + "'",
                    pc.port.location);
        return;
    }
    // "" -> the instance, or "[i]" -> element i of an interface array
    std::vector<std::pair<std::string, const sast::Symbol*>> elems;
    if (conn.first->kind == sast::SymbolKind::Instance)
        elems.emplace_back("", conn.first);
    else
        elems = interfaceArrayElements(*conn.first);
    const std::string name(ip.name);
    for (const auto& p : owner_.design().body(cid).ports) {
        if (!p.name.starts_with(name))
            continue;
        const sast::InstanceSymbol* inst = nullptr;
        std::string rel;
        for (const auto& [suffix, e] : elems) {
            const std::string head = name + suffix + ".";
            if (p.name.starts_with(head)) {
                inst = &e->as<sast::InstanceSymbol>();
                rel = p.name.substr(head.size());
                break;
            }
        }
        if (!inst)
            continue;
        const auto* member = interfaceMember(*inst, rel);
        auto net = member ? netFor(*member) : std::nullopt;
        PortBinding pb;
        pb.port = p.name;
        pb.dir = p.dir;
        pb.childNet = p.net;
        if (!net) {
            unsupported("IR-UNSUPPORTED-PORT", "interface member '" + p.name + "' of '" + ci.name + "'",
                        pc.port.location);
        }
        else {
            pb.actual = body_.netSig(*net);
            if (p.dir != PortDir::In)
                drivenByChild_.insert(net->value);
        }
        ci.ports.push_back(std::move(pb));
    }
}

void BodyBuilder::finishVirtualPorts() {
    if (virtualPorts_.empty())
        return;
    std::unordered_set<std::uint32_t> written = drivenByChild_;
    auto mark = [&](const SigSpec& sig) {
        for (const auto& ch : sig.chunks())
            if (!ch.isConst())
                written.insert(ch.net.value);
    };
    for (const auto& c : body_.connections)
        mark(c.lhs);
    for (const auto& r : body_.registers)
        mark(r.q);
    for (const auto& l : body_.latches)
        mark(l.q);
    for (const auto& ch : body_.children)
        for (const auto& pb : ch.ports)
            if (pb.dir == PortDir::Out)
                mark(pb.actual);
    for (const auto& vp : virtualPorts_) {
        // modport direction when one applies, otherwise how this body uses it
        PortDir dir = written.contains(vp.net.value) ? PortDir::Out : PortDir::In;
        // an interface instance on two ports of this module (an input of one modport, an
        // output of the other: taxi cndm's event loopback): as this body uses it
        for (const auto& [sym, d] : vp.byUse ? decltype(modportDir_){} : modportDir_) {
            auto it = netOf_.find(sym);
            if (it != netOf_.end() && it->second == vp.net && d != PortDir::InOut)
                dir = d;
        }
        body_.net(vp.net).dir = dir;
        body_.ports.push_back({vp.name, dir, vp.net});
    }
}

void BodyBuilder::declarePorts() {
    for (const auto* p : sym_.getPortList()) {
        if (p->kind == sast::SymbolKind::InterfacePort) {
            const auto conn = p->as<sast::InterfacePortSymbol>().getConnection();
            if (conn.first && conn.first->kind == sast::SymbolKind::Instance) {
                if (!portOfIface_.emplace(conn.first, std::string(p->name)).second)
                    ifaceOnSeveralPorts_.insert(conn.first); // one instance on two ports: named after the first
                continue; // ports per used member: finishVirtualPorts()
            }
            if (conn.first && conn.first->kind == sast::SymbolKind::InstanceArray) {
                for (const auto& [suffix, elem] : interfaceArrayElements(*conn.first))
                    if (!portOfIface_.emplace(elem, std::string(p->name) + suffix).second)
                        ifaceOnSeveralPorts_.insert(elem);
                continue;
            }
            unsupported("IR-UNSUPPORTED-PORT", "interface port '" + std::string(p->name) + "' (unconnected)",
                        p->location);
            continue;
        }
        if (p->kind != sast::SymbolKind::Port) {
            unsupported("IR-UNSUPPORTED-PORT", "port '" + std::string(p->name) + "' (multi-port)", p->location);
            continue;
        }
        const auto& ps = p->as<sast::PortSymbol>();
        if (!ps.internalSymbol || !ps.internalSymbol->isValue()) {
            if (!ps.isNullPort)
                unsupported("IR-UNSUPPORTED-PORT", "port '" + std::string(ps.name) + "' with explicit port expression",
                            ps.location);
            continue;
        }
        auto net = netFor(ps.internalSymbol->as<sast::ValueSymbol>());
        if (!net)
            continue;
        body_.net(*net).dir = convertDir(ps.direction);
        body_.ports.push_back({std::string(ps.name), convertDir(ps.direction), *net});
    }
}

void BodyBuilder::declareScope(const sast::Scope& scope) {
    for (const auto& m : scope.members()) {
        owner_.checkpoint();
        switch (m.kind) {
            case sast::SymbolKind::Net:
            case sast::SymbolKind::Variable: (void)netFor(m.as<sast::ValueSymbol>()); break;
            case sast::SymbolKind::GenerateBlock:
                if (!m.as<sast::GenerateBlockSymbol>().isUninstantiated)
                    declareScope(m.as<sast::GenerateBlockSymbol>());
                break;
            case sast::SymbolKind::GenerateBlockArray:
                for (const auto* e : m.as<sast::GenerateBlockArraySymbol>().entries)
                    if (!e->isUninstantiated)
                        declareScope(*e);
                break;
            default: break;
        }
    }
}

void BodyBuilder::lowerScope(const sast::Scope& scope) {
    for (const auto& m : scope.members())
        lowerMember(m);
}

void BodyBuilder::lowerMember(const sast::Symbol& m) {
    owner_.checkpoint();
    switch (m.kind) {
        case sast::SymbolKind::ContinuousAssign: lowerContinuousAssign(m.as<sast::ContinuousAssignSymbol>()); break;
        case sast::SymbolKind::Net:
        case sast::SymbolKind::Variable:
            if (m.as<sast::ValueSymbol>().getInitializer())
                lowerNetInitializer(m.as<sast::ValueSymbol>());
            break;
        case sast::SymbolKind::ProceduralBlock: lowerProcedure(m.as<sast::ProceduralBlockSymbol>()); break;
        case sast::SymbolKind::Instance: lowerInstance(m.as<sast::InstanceSymbol>()); break;
        case sast::SymbolKind::InstanceArray:
            for (const auto* e : m.as<sast::InstanceArraySymbol>().elements)
                lowerMember(*e);
            break;
        case sast::SymbolKind::PrimitiveInstance: lowerPrimitive(m.as<sast::PrimitiveInstanceSymbol>()); break;
        case sast::SymbolKind::GenerateBlock:
            if (!m.as<sast::GenerateBlockSymbol>().isUninstantiated)
                lowerScope(m.as<sast::GenerateBlockSymbol>());
            break;
        case sast::SymbolKind::GenerateBlockArray:
            for (const auto* e : m.as<sast::GenerateBlockArraySymbol>().entries)
                lowerMember(*e);
            break;
        case sast::SymbolKind::UninstantiatedDef: lowerUninstantiated(m.as<sast::UninstantiatedDefSymbol>()); break;
        default: break; // parameters, genvars, functions, typedefs, ports ... carry no logic
    }
}

void BodyBuilder::lowerContinuousAssign(const sast::ContinuousAssignSymbol& ca) {
    const auto& e = ca.getAssignment();
    if (e.kind != sast::ExpressionKind::Assignment)
        return; // slang reported the error already
    const auto& a = e.as<sast::AssignmentExpression>();
    auto targets = lvalue(a.left());
    SigSpec rhs = lower(a.right());
    if (targets)
        assignTargets(*targets, rhs, false, ca.location);
}

void BodyBuilder::lowerNetInitializer(const sast::ValueSymbol& s) {
    const auto* init = s.getInitializer();
    auto net = netFor(s);
    if (!init || !net)
        return;
    SigSpec value = lower(*init).resized(body_.net(*net).width, false);
    if (s.kind == sast::SymbolKind::Net) {
        body_.connections.push_back({body_.netSig(*net), value, ConnKind::Assign, loc(s.location)});
    }
    else if (auto c = value.asConst()) {
        body_.net(*net).init = *c; // variable initializer = power-up value
    }
    else {
        unsupported("IR-UNSUPPORTED-INIT", "non-constant initializer of variable '" + std::string(s.name) + "'",
                    s.location);
    }
}

void BodyBuilder::lowerInstance(const sast::InstanceSymbol& inst) {
    if (inst.isInterface()) {
        lowerInterfaceInstance(inst);
        return;
    }
    if (!inst.isModule()) {
        unsupported("IR-UNSUPPORTED-INSTANCE",
                    "instance '" + std::string(inst.name) + "' of interface/program '" +
                        std::string(inst.getDefinition().name) + "'",
                    inst.location);
        return;
    }
    const ModuleId cid = owner_.bodyFor(inst);
    ChildInstance ci;
    ci.name = relativeName(inst);
    ci.definition = std::string(inst.getDefinition().name);
    ci.body = cid;
    ci.loc = loc(inst.location);
    if (const auto* scope = inst.getParentScope()) {
        for (const auto* attr : scope->getCompilation().getAttributes(inst))
            ci.attrs.push_back({std::string(attr->name), attributeText(attr->getValue())});
    }

    for (const auto* pc : inst.getPortConnections()) {
        if (pc->port.kind == sast::SymbolKind::InterfacePort) {
            bindInterfacePort(*pc, ci, cid);
            continue;
        }
        if (pc->port.kind != sast::SymbolKind::Port) {
            unsupported("IR-UNSUPPORTED-PORT", "multi-port connection on '" + ci.name + "'", inst.location);
            continue;
        }
        const auto& ps = pc->port.as<sast::PortSymbol>();
        PortBinding pb;
        pb.port = std::string(ps.name);
        pb.dir = convertDir(ps.direction);
        if (cid.valid()) {
            for (const auto& p : owner_.design().body(cid).ports) {
                if (p.name == pb.port) {
                    pb.childNet = p.net;
                    break;
                }
            }
        }
        const auto* expr = pc->getExpression();
        // an output connected to a constant: reported by the frontend (FE-OUTPUT-PORT-CONSTANT),
        // the connection is left open as in Vivado
        if (expr && pb.dir != PortDir::In && expr->bad())
            expr = nullptr;
        if (expr && expr->kind != sast::ExpressionKind::EmptyArgument) {
            if (pb.dir == PortDir::In) {
                pb.actual = lower(*expr);
            }
            else {
                const sast::Expression* lv = expr;
                if (expr->kind == sast::ExpressionKind::Assignment &&
                    expr->as<sast::AssignmentExpression>().isLValueArg())
                    lv = &expr->as<sast::AssignmentExpression>().left();
                if (auto targets = lvalue(*lv)) {
                    for (const auto& t : *targets) {
                        auto n = t.dynamic ? std::nullopt : netFor(*t.sym);
                        if (!n) {
                            unsupported("IR-UNSUPPORTED-PORT",
                                        "output port '" + pb.port + "' of '" + ci.name +
                                            "' connected to an unsupported expression",
                                        expr->sourceRange.start());
                            pb.actual = {};
                            break;
                        }
                        pb.actual.append(SigSpec::net(*n, t.width, t.offset));
                    }
                }
            }
        }
        ci.ports.push_back(std::move(pb));
    }
    body_.children.push_back(std::move(ci));
}

void BodyBuilder::lowerUninstantiated(const sast::UninstantiatedDefSymbol& u) {
    // Unknown module: either an error (reported by slang) or, in a mixed-
    // language design, an entity of the other language. Keep the parameter
    // values and port actuals as written so it can be bound later.
    ChildInstance ci;
    ci.name = relativeName(u);
    ci.definition = std::string(u.definitionName);
    ci.loc = loc(u.location);
    if (const auto* scope = u.getParentScope()) {
        for (const auto* attr : scope->getCompilation().getAttributes(u))
            ci.attrs.push_back({std::string(attr->name), attributeText(attr->getValue())});
    }
    std::string key = ci.definition;
    std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (key == "opencdc_async_source") {
        // Built-in black box of the primitive models: its single output is a
        // signal without a clock domain (e.g. the LOCKED output of an MMCM).
        const auto conns = u.getPortConnections();
        PortBinding pb;
        pb.port = "O";
        pb.dir = PortDir::Out;
        if (!conns.empty() && conns[0] && conns[0]->kind == sast::AssertionExprKind::Simple) {
            const auto& e = conns[0]->as<sast::SimpleAssertionExpr>().expr;
            if (e.kind != sast::ExpressionKind::EmptyArgument && !e.bad())
                pb.actual = lower(e);
        }
        ci.ports.push_back(std::move(pb));
        body_.children.push_back(std::move(ci));
        return;
    }
    if (owner_.foreignDefinitions().contains(key)) { // VHDL names are case-insensitive
        // parameter values: bound again from the syntax (slang binds them
        // against an unknown destination type, which fails for operators)
        std::vector<std::pair<std::string, const slang::syntax::ExpressionSyntax*>> pexprs;
        if (const auto* syn = u.getSyntax(); syn && syn->parent &&
                                             syn->parent->kind == slang::syntax::SyntaxKind::HierarchyInstantiation) {
            const auto& his = syn->parent->as<slang::syntax::HierarchyInstantiationSyntax>();
            if (his.parameters) {
                for (const auto* pa : his.parameters->parameters) {
                    if (pa->kind == slang::syntax::SyntaxKind::OrderedParamAssignment)
                        pexprs.emplace_back(std::string(), pa->as<slang::syntax::OrderedParamAssignmentSyntax>().expr);
                    else if (pa->kind == slang::syntax::SyntaxKind::NamedParamAssignment &&
                             pa->as<slang::syntax::NamedParamAssignmentSyntax>().expr)
                        pexprs.emplace_back(
                            std::string(pa->as<slang::syntax::NamedParamAssignmentSyntax>().name.valueText()),
                            pa->as<slang::syntax::NamedParamAssignmentSyntax>().expr);
                }
            }
        }
        for (const auto& [pname, psyn] : pexprs) {
            InstanceParam ip;
            ip.name = pname;
            const auto* scope = u.getParentScope();
            if (!psyn || !scope)
                continue;
            sast::ASTContext actx(*scope, sast::LookupLocation::after(u));
            const auto& e = sast::Expression::bind(*psyn, actx);
            sast::EvalContext ctx(actx);
            auto cv = e.eval(ctx);
            // a parameter of the enclosing module set by a defparam: its value (binding its
            // name again does not see the override)
            if (!cv && psyn->kind == slang::syntax::SyntaxKind::IdentifierName) {
                const auto* sym = scope->find(psyn->as<slang::syntax::IdentifierNameSyntax>().identifier.valueText());
                if (sym && sym->kind == sast::SymbolKind::Parameter)
                    cv = sym->as<sast::ParameterSymbol>().getValue();
            }
            if (cv.isInteger()) {
                ip.bits = fromSVInt(cv.integer(), static_cast<std::uint32_t>(cv.integer().getBitWidth()));
                ip.isSigned = cv.integer().isSigned();
                if (e.kind == sast::ExpressionKind::StringLiteral)
                    ip.str = std::string(e.as<sast::StringLiteral>().getValue());
            }
            else if (cv.isString()) {
                ip.str = cv.str();
            }
            else if (cv.isReal()) {
                ip.real = static_cast<double>(cv.real());
            }
            else {
                unsupported("IR-UNSUPPORTED-PARAM",
                            "non-constant parameter value at instance '" + ci.name + "' of '" + ci.definition + "'",
                            u.location);
                // kept without a value: the following ordered parameters keep their position
                if (!pname.empty())
                    continue;
            }
            ci.unresolvedParams.push_back(std::move(ip));
        }
        const auto conns = u.getPortConnections();
        const auto pnames = u.getPortNames();
        for (std::size_t k = 0; k < conns.size(); ++k) {
            PortBinding pb;
            pb.port = k < pnames.size() ? std::string(pnames[k]) : std::string();
            pb.dir = PortDir::None;
            const auto* ae = conns[k];
            if (ae && ae->kind == sast::AssertionExprKind::Simple) {
                const auto& e = ae->as<sast::SimpleAssertionExpr>().expr;
                if (e.kind != sast::ExpressionKind::EmptyArgument && !e.bad())
                    pb.actual = lower(e);
            }
            else if (ae) {
                unsupported("IR-UNSUPPORTED-PORT", "port connection of '" + ci.name + "' is not an expression",
                            u.location);
            }
            ci.ports.push_back(std::move(pb));
        }
    }
    else {
        if (owner_.mixed()) { // slang does not report unknown modules in mixed designs
            if (owner_.blackBoxUnknown())
                owner_.report({"FE-BLACKBOX-MODULE", Severity::Warning,
                               "unknown module '" + ci.definition + "': instance '" + std::string(u.name) +
                                   "' is analyzed as a black box (signals it alone connects are its outputs: "
                                   "without a clock domain as data, a clock of their own as clocks; crossings "
                                   "through it are not checked)",
                               ci.loc, {}});
            else
                owner_.report({"FE-UNKNOWN-MODULE", Severity::Error,
                               "unknown module '" + ci.definition + "' (neither Verilog nor VHDL)", ci.loc,
                               {std::string(kUnknownModuleHint)}});
        }
        ci.definition = "?";
        owner_.design().unsupported.push_back(
            {"IR-UNRESOLVED-INSTANCE", body_.name, "instance '" + std::string(u.name) + "' of an unknown module",
             loc(u.location)});
        if (owner_.blackBoxUnknown()) {
            // its connections, direction unknown: what nothing else drives is its output
            const auto conns = u.getPortConnections();
            const auto pnames = u.getPortNames();
            for (std::size_t k = 0; k < conns.size(); ++k) {
                PortBinding pb;
                pb.port = k < pnames.size() ? std::string(pnames[k]) : std::string();
                pb.dir = PortDir::None;
                if (const auto* ae = conns[k]; ae && ae->kind == sast::AssertionExprKind::Simple) {
                    const auto& e = ae->as<sast::SimpleAssertionExpr>().expr;
                    if (e.kind != sast::ExpressionKind::EmptyArgument && !e.bad())
                        pb.actual = lower(e);
                }
                ci.ports.push_back(std::move(pb));
            }
        }
    }
    body_.children.push_back(std::move(ci));
}

void BodyBuilder::lowerPrimitive(const sast::PrimitiveInstanceSymbol& prim) {
    const std::string kind(prim.primitiveType.name);
    auto conns = prim.getPortConnections();
    auto outTargets = [&](const sast::Expression* e) -> std::optional<std::vector<LTarget>> {
        if (!e)
            return std::nullopt;
        if (e->kind == sast::ExpressionKind::Assignment && e->as<sast::AssignmentExpression>().isLValueArg())
            e = &e->as<sast::AssignmentExpression>().left();
        return lvalue(*e);
    };

    static const std::map<std::string, std::pair<CellKind, bool>> nInput = {
        {"and", {CellKind::And, false}},  {"nand", {CellKind::And, true}}, {"or", {CellKind::Or, false}},
        {"nor", {CellKind::Or, true}},    {"xor", {CellKind::Xor, false}}, {"xnor", {CellKind::Xor, true}},
    };
    if (auto it = nInput.find(kind); it != nInput.end() && conns.size() >= 2) {
        SigSpec acc = lower(*conns[1]).resized(1, false);
        for (std::size_t i = 2; i < conns.size(); ++i)
            acc = cell(it->second.first, {acc, lower(*conns[i]).resized(1, false)}, 1, prim.location);
        if (it->second.second)
            acc = cell(CellKind::Not, {acc}, 1, prim.location);
        if (auto t = outTargets(conns[0]))
            assignTargets(*t, acc.resized(static_cast<std::uint32_t>(
                                               std::max<std::size_t>(1, t->empty() ? 1 : (*t)[0].width)), false),
                          false, prim.location);
        return;
    }
    if ((kind == "buf" || kind == "not") && conns.size() >= 2) {
        SigSpec in = lower(*conns.back()).resized(1, false);
        if (kind == "not")
            in = cell(CellKind::Not, {in}, 1, prim.location);
        for (std::size_t i = 0; i + 1 < conns.size(); ++i) {
            if (auto t = outTargets(conns[i]))
                assignTargets(*t, in, false, prim.location);
        }
        return;
    }
    unsupported("IR-UNSUPPORTED-PRIMITIVE", "primitive/UDP '" + kind + "' instance '" + std::string(prim.name) + "'",
                prim.location);
}

// ============================================================================
// Driver checks and cleanup
// ============================================================================




// ============================================================================
// Expressions
// ============================================================================



SigSpec BodyBuilder::emit(Cell c) {
    return ed_.emit(std::move(c));
}

SigSpec BodyBuilder::cell(CellKind kind, std::vector<SigSpec> inputs, std::uint32_t width, slang::SourceLocation l,
                          bool isSigned) {
    return ed_.cell(kind, std::move(inputs), width, loc(l), isSigned);
}

SigSpec BodyBuilder::toBool(const SigSpec& s, slang::SourceLocation l) {
    return ed_.toBool(s, loc(l));
}

SigSpec BodyBuilder::opaque(const sast::Expression& e, const std::string& what) {
    const std::uint32_t w = exprWidth(e);
    unsupported("IR-UNSUPPORTED-EXPR", what, e.sourceRange.start());
    if (w == 0)
        return {};
    // Conservatively keep connectivity: the result depends on every signal read.
    std::vector<SigSpec> inputs;
    std::unordered_set<const sast::ValueSymbol*> seen;
    auto visitor = sast::makeVisitor([&](auto&, const sast::NamedValueExpression& nv) {
        if (seen.insert(&nv.symbol).second &&
            (nv.symbol.kind == sast::SymbolKind::Net || nv.symbol.kind == sast::SymbolKind::Variable ||
             nv.symbol.kind == sast::SymbolKind::FormalArgument)) {
            SigSpec v = read(nv.symbol);
            if (!v.empty())
                inputs.push_back(std::move(v));
        }
    });
    e.visit(visitor);
    Cell c;
    c.kind = CellKind::Opaque;
    c.inputs = std::move(inputs);
    c.width = w;
    c.label = what;
    c.origin = loc(e.sourceRange.start());
    return ed_.addUnique(std::move(c));
}

std::optional<SigSpec> BodyBuilder::tryConstant(const sast::Expression& e) {
    const std::uint32_t w = exprWidth(e);
    if (w == 0)
        return std::nullopt;
    if (const auto* cv = e.getConstant(); cv && cv->isInteger())
        return SigSpec::constant(fromSVInt(cv->integer(), w));
    return std::nullopt;
}

SigSpec BodyBuilder::lower(const sast::Expression& e) {
    const std::uint32_t w = exprWidth(e);
    if (auto c = tryConstant(e))
        return *c;
    SigSpec s = lowerImpl(e);
    if (s.width() != w && w > 0 && !s.empty())
        s = s.resized(w, e.type->isSigned());
    return s;
}

SigSpec BodyBuilder::lowerImpl(const sast::Expression& e) {
    using EK = sast::ExpressionKind;
    const std::uint32_t w = exprWidth(e);
    switch (e.kind) {
        case EK::LValueReference:
            if (!lvalueRef_.empty())
                return lvalueRef_.back().resized(w, e.type->isSigned());
            return opaque(e, "reference to an assignment target outside a compound assignment");
        case EK::IntegerLiteral:
            return SigSpec::constant(fromSVInt(e.as<sast::IntegerLiteral>().getValue(), w));
        case EK::UnbasedUnsizedIntegerLiteral:
            return SigSpec::constant(fromSVInt(e.as<sast::UnbasedUnsizedIntegerLiteral>().getValue(), w));
        case EK::StringLiteral: // "abc": 8 bits per character, the first one most significant
            if (const auto& cv = e.as<sast::StringLiteral>().getIntValue(); w > 0 && cv.isInteger())
                return SigSpec::constant(fromSVInt(cv.integer(), w));
            return opaque(e, "string literal");
        case EK::NamedValue: {
            const auto& s = e.as<sast::NamedValueExpression>().symbol;
            switch (s.kind) {
                case sast::SymbolKind::Net:
                case sast::SymbolKind::Variable:
                case sast::SymbolKind::FormalArgument: return read(s);
                default: {
                    // parameters, enum values, genvars: constant-evaluate
                    sast::EvalContext ctx(sym_);
                    auto cv = e.eval(ctx);
                    if (cv.isInteger())
                        return SigSpec::constant(fromSVInt(cv.integer(), w));
                    if (auto bits = flatConstant(cv, *e.type)) // localparam table
                        return SigSpec::constant(std::move(*bits));
                    return opaque(e, "reference to '" + std::string(s.name) + "'");
                }
            }
        }
        case EK::HierarchicalValue: {
            if (const auto* x = modportExpression(e.as<sast::HierarchicalValueExpression>().symbol))
                return lower(*x).resized(w, false);
            if (const auto* t = ifaceTarget(e.as<sast::HierarchicalValueExpression>().symbol))
                return read(*t).resized(w, false);
            // a name in a generate block of this same module (ao486_MiSTer mt32pi.sv:
            // clk_rate[0].cnt): an ordinary read of that net
            {
                const auto& hs = e.as<sast::HierarchicalValueExpression>().symbol;
                const sast::Scope* sc = hs.getParentScope();
                while (sc && sc->asSymbol().kind != sast::SymbolKind::InstanceBody)
                    sc = sc->asSymbol().getParentScope();
                if (sc && &sc->asSymbol() == &sym_ &&
                    (hs.kind == sast::SymbolKind::Net || hs.kind == sast::SymbolKind::Variable) && netFor(hs))
                    return read(hs).resized(w, e.type->isSigned());
            }
            // an output port of a direct child instance (nestang nes_tang20k.v: uart_demux.write):
            // the signal its connection drives in this module
            if (const auto* x = childOutputConnection(e.as<sast::HierarchicalValueExpression>().symbol))
                return lower(*x).resized(w, e.type->isSigned());
            return opaque(e, "hierarchical reference '" +
                                 std::string(e.as<sast::HierarchicalValueExpression>().symbol.name) + "'");
        }
        case EK::UnaryOp: return lowerUnary(e);
        case EK::BinaryOp: return lowerBinary(e);
        case EK::Inside: { // x inside {a, [b:c]}: one of the items matches
            const auto& in = e.as<sast::InsideExpression>();
            const SigSpec v = lower(in.left());
            SigSpec acc;
            for (const auto* item : in.rangeList()) {
                auto m = insideItem(v, in.left().type->isSigned(), *item, e.sourceRange.start());
                if (!m)
                    return opaque(e, "'inside' with an item of type '" + item->type->toString() + "'");
                acc = acc.empty() ? *m : cell(CellKind::Or, {acc, *m}, 1, e.sourceRange.start());
            }
            return (acc.empty() ? SigSpec::constant(0, 1) : acc).resized(w, false);
        }
        case EK::ConditionalOp: {
            const auto& c = e.as<sast::ConditionalExpression>();
            if (c.conditions.size() != 1 || c.conditions[0].pattern)
                return opaque(e, "conditional expression with patterns");
            SigSpec cond = toBool(lower(*c.conditions[0].expr), e.sourceRange.start());
            SigSpec t = lower(c.left());
            SigSpec f = lower(c.right());
            return cell(CellKind::Mux, {f, t, cond}, w, e.sourceRange.start());
        }
        case EK::Concatenation: {
            SigSpec out;
            auto ops = e.as<sast::ConcatenationExpression>().operands();
            for (auto it = ops.rbegin(); it != ops.rend(); ++it) // last operand = least significant
                out.append(lower(**it));
            return out;
        }
        case EK::Replication: {
            const auto& r = e.as<sast::ReplicationExpression>();
            auto count = lower(r.count()).asConst();
            auto n = count ? count->toUint() : std::nullopt;
            if (!n)
                return opaque(e, "replication with non-constant count");
            return lower(r.concat()).repeated(static_cast<std::uint32_t>(*n));
        }
        case EK::SimpleAssignmentPattern:
        case EK::StructuredAssignmentPattern:
        case EK::ReplicatedAssignmentPattern: {
            // '{a, b, c}: the elements in declaration order, the first one at the
            // left index; arrays and packed structs are stored with the left element
            // most significant, as a concatenation ('{default: 0} and '{n{...}}
            // resolved by slang into the element list)
            if (w == 0)
                return opaque(e, "assignment pattern of type '" + e.type->toString() + "'");
            std::uint64_t repl = 1;
            if (e.kind == EK::ReplicatedAssignmentPattern) {
                auto count = lower(e.as<sast::ReplicatedAssignmentPatternExpression>().count()).asConst();
                auto n = count ? count->toUint() : std::nullopt;
                if (!n)
                    return opaque(e, "assignment pattern with non-constant replication count");
                repl = *n;
            }
            const auto elems = static_cast<const sast::AssignmentPatternExpressionBase&>(e).elements();
            std::vector<SigSpec> parts;
            for (const auto* x : elems)
                parts.push_back(lower(*x));
            SigSpec out;
            const bool structOrder = e.type->getCanonicalType().isUnpackedStruct(); // first field at bit 0
            for (std::uint64_t r = 0; r < repl; ++r) {
                if (structOrder)
                    for (const auto& p : parts)
                        out.append(p);
                else
                    for (auto it = parts.rbegin(); it != parts.rend(); ++it) // last element = least significant
                        out.append(*it);
            }
            if (out.width() != w)
                return opaque(e, "assignment pattern of " + std::to_string(out.width()) + " bit(s) for '" +
                                     e.type->toString() + "'");
            return out;
        }
        case EK::ElementSelect:
        case EK::RangeSelect:
        case EK::MemberAccess: return lowerSelect(e);
        case EK::Conversion: {
            const auto& c = e.as<sast::ConversionExpression>();
            const auto& op = c.operand();
            if (op.kind == EK::Streaming && e.type->isIntegral()) {
                // a stream assigned to a wider target is left-justified (IEEE 1800 11.4.14)
                auto bits = lowerStream(op.as<sast::StreamingConcatenationExpression>());
                if (!bits || bits->width() > w)
                    return opaque(e, "streaming concatenation of type '" + e.type->toString() + "'");
                SigSpec out = SigSpec::constant(0, w - bits->width());
                out.append(*bits);
                return out;
            }
            if (!op.type->isIntegral() || !e.type->isIntegral()) {
                if (typeWidth(*op.type) == w && w > 0)
                    return lower(op); // e.g. unpacked array to same-size array
                return opaque(e, "conversion from '" + op.type->toString() + "' to '" + e.type->toString() + "'");
            }
            return lower(op).resized(w, op.type->isSigned());
        }
        case EK::Call: return lowerCall(e);
        case EK::Streaming: {
            auto bits = lowerStream(e.as<sast::StreamingConcatenationExpression>());
            if (!bits || bits->width() != w)
                return opaque(e, "streaming concatenation of type '" + e.type->toString() + "'");
            return *bits;
        }
        case EK::EmptyArgument: return {};
        default:
            return opaque(e, "expression kind '" + std::string(sast::toString(e.kind)) + "'");
    }
}

SigSpec BodyBuilder::lowerUnary(const sast::Expression& e) {
    using Op = sast::UnaryOperator;
    const auto& u = e.as<sast::UnaryExpression>();
    const std::uint32_t w = exprWidth(e);
    const auto l = e.sourceRange.start();
    switch (u.op) {
        case Op::Plus: return lower(u.operand());
        case Op::Minus: return cell(CellKind::Neg, {lower(u.operand())}, w, l, e.type->isSigned());
        case Op::BitwiseNot: return cell(CellKind::Not, {lower(u.operand())}, w, l);
        case Op::BitwiseAnd: return cell(CellKind::ReduceAnd, {lower(u.operand())}, 1, l).resized(w, false);
        case Op::BitwiseOr: return cell(CellKind::ReduceOr, {lower(u.operand())}, 1, l).resized(w, false);
        case Op::BitwiseXor: return cell(CellKind::ReduceXor, {lower(u.operand())}, 1, l).resized(w, false);
        case Op::BitwiseNand:
            return cell(CellKind::Not, {cell(CellKind::ReduceAnd, {lower(u.operand())}, 1, l)}, 1, l).resized(w, false);
        case Op::BitwiseNor:
            return cell(CellKind::Not, {cell(CellKind::ReduceOr, {lower(u.operand())}, 1, l)}, 1, l).resized(w, false);
        case Op::BitwiseXnor:
            return cell(CellKind::Not, {cell(CellKind::ReduceXor, {lower(u.operand())}, 1, l)}, 1, l).resized(w, false);
        case Op::LogicalNot: return cell(CellKind::LogicNot, {lower(u.operand())}, 1, l).resized(w, false);
        default: return opaque(e, "increment/decrement inside an expression");
    }
}

namespace {

std::optional<CellKind> binaryKind(sast::BinaryOperator op) {
    using Op = sast::BinaryOperator;
    switch (op) {
        case Op::Add: return CellKind::Add;
        case Op::Subtract: return CellKind::Sub;
        case Op::Multiply: return CellKind::Mul;
        case Op::Divide: return CellKind::Div;
        case Op::Mod: return CellKind::Mod;
        case Op::BinaryAnd: return CellKind::And;
        case Op::BinaryOr: return CellKind::Or;
        case Op::BinaryXor: return CellKind::Xor;
        case Op::BinaryXnor: return CellKind::Xnor;
        case Op::Equality:
        case Op::CaseEquality: return CellKind::Eq;
        case Op::Inequality:
        case Op::CaseInequality: return CellKind::Ne;
        case Op::WildcardEquality: return CellKind::EqWild;
        case Op::GreaterThanEqual: return CellKind::Ge;
        case Op::GreaterThan: return CellKind::Gt;
        case Op::LessThanEqual: return CellKind::Le;
        case Op::LessThan: return CellKind::Lt;
        case Op::LogicalAnd: return CellKind::LogicAnd;
        case Op::LogicalOr: return CellKind::LogicOr;
        case Op::LogicalShiftLeft:
        case Op::ArithmeticShiftLeft: return CellKind::Shl;
        case Op::LogicalShiftRight: return CellKind::Shr;
        case Op::ArithmeticShiftRight: return CellKind::Sshr;
        case Op::Power: return CellKind::Pow;
        default: return std::nullopt;
    }
}

bool isComparison(CellKind k) {
    switch (k) {
        case CellKind::Eq:
        case CellKind::Ne:
        case CellKind::EqWild:
        case CellKind::Lt:
        case CellKind::Le:
        case CellKind::Gt:
        case CellKind::Ge:
        case CellKind::LogicAnd:
        case CellKind::LogicOr: return true;
        default: return false;
    }
}

} // namespace

SigSpec BodyBuilder::lowerBinary(const sast::Expression& e) {
    using Op = sast::BinaryOperator;
    const auto& b = e.as<sast::BinaryExpression>();
    const std::uint32_t w = exprWidth(e);
    const auto l = e.sourceRange.start();
    SigSpec lhs = lower(b.left());
    SigSpec rhs = lower(b.right());
    const bool isSigned = b.left().type->isSigned() && b.right().type->isSigned();

    switch (b.op) {
        case Op::WildcardInequality:
            return cell(CellKind::Not, {cell(CellKind::EqWild, {lhs, rhs}, 1, l)}, 1, l).resized(w, false);
        case Op::LogicalImplication:
            return cell(CellKind::LogicOr, {cell(CellKind::LogicNot, {lhs}, 1, l), rhs}, 1, l).resized(w, false);
        case Op::LogicalEquivalence:
            return cell(CellKind::Eq, {toBool(lhs, l), toBool(rhs, l)}, 1, l).resized(w, false);
        default: break;
    }
    auto kind = binaryKind(b.op);
    if (!kind)
        return opaque(e, "binary operator '" + std::string(sast::toString(b.op)) + "'");
    if (isComparison(*kind))
        return cell(*kind, {lhs, rhs}, 1, l, isSigned).resized(w, false);
    if (*kind == CellKind::Sshr || *kind == CellKind::Shl || *kind == CellKind::Shr)
        return cell(*kind, {lhs, rhs}, w, l, b.left().type->isSigned());
    return cell(*kind, {lhs, rhs}, w, l, isSigned);
}

std::optional<SigSpec> BodyBuilder::insideItem(const SigSpec& v, bool vSigned, const sast::Expression& item,
                                               slang::SourceLocation l) {
    if (v.empty())
        return std::nullopt;
    // both operands at the wider width, sign-extended only when both are signed
    auto compare = [&](CellKind k, const sast::Expression& bound) -> SigSpec {
        SigSpec b = lower(bound);
        const bool sgn = vSigned && bound.type->isSigned();
        const std::uint32_t w = std::max(v.width(), b.width());
        return cell(k, {v.resized(w, sgn), b.resized(w, sgn)}, 1, l, sgn);
    };
    if (item.kind == sast::ExpressionKind::ValueRange) {
        const auto& r = item.as<sast::ValueRangeExpression>();
        if (r.rangeKind != sast::ValueRangeKind::Simple || !r.left().type->isIntegral() ||
            !r.right().type->isIntegral())
            return std::nullopt;
        const bool openLow = r.left().unwrapImplicitConversions().kind == sast::ExpressionKind::UnboundedLiteral;
        const bool openHigh = r.right().unwrapImplicitConversions().kind == sast::ExpressionKind::UnboundedLiteral;
        if (openLow && openHigh)
            return SigSpec::constant(1, 1);
        if (openLow)
            return compare(CellKind::Le, r.right());
        if (openHigh)
            return compare(CellKind::Ge, r.left());
        return cell(CellKind::LogicAnd, {compare(CellKind::Ge, r.left()), compare(CellKind::Le, r.right())}, 1, l);
    }
    if (!item.type->isIntegral())
        return std::nullopt;
    SigSpec b = lower(item);
    const bool sgn = vSigned && item.type->isSigned();
    const std::uint32_t w = std::max(v.width(), b.width());
    SigSpec a = v.resized(w, sgn);
    b = b.resized(w, sgn);
    const auto bc = b.asConst();
    if (const auto ac = a.asConst(); ac && bc && ac->isFullyDefined() && bc->isFullyDefined())
        return SigSpec::constant(*ac == *bc ? 1 : 0, 1);
    return cell(bc && bc->isFullyDefined() ? CellKind::Eq : CellKind::EqWild, {a, b}, 1, l);
}

SigSpec BodyBuilder::lowerSelect(const sast::Expression& e) {
    const std::uint32_t w = exprWidth(e);
    const auto l = e.sourceRange.start();

    if (e.kind == sast::ExpressionKind::MemberAccess) {
        const auto& ma = e.as<sast::MemberAccessExpression>();
        if (ma.member.kind != sast::SymbolKind::Field || !flatUnpacked(*ma.value().type))
            return opaque(e, "member access on a non-packed type");
        const auto off = ma.member.as<sast::FieldSymbol>().bitOffset;
        SigSpec base = lower(ma.value());
        if (off + w > base.width())
            return opaque(e, "member access out of range");
        return base.extract(static_cast<std::uint32_t>(off), w);
    }

    const sast::Expression& valueExpr = e.kind == sast::ExpressionKind::ElementSelect
                                            ? e.as<sast::ElementSelectExpression>().value()
                                            : e.as<sast::RangeSelectExpression>().value();
    auto info = selectInfo(*valueExpr.type);
    if (!info)
        return opaque(e, "select from type '" + valueExpr.type->toString() + "'");
    SigSpec base = lower(valueExpr);

    auto staticSlice = [&](std::int64_t lowIndex, std::int64_t highIndex) -> SigSpec {
        // bits of elements lowIndex..highIndex (declared indices, any order)
        auto o1 = elementOffset(lowIndex, info->left, info->right);
        auto o2 = elementOffset(highIndex, info->left, info->right);
        if (!o1 || !o2)
            return SigSpec::allX(w);
        const std::uint32_t off = std::min(*o1, *o2) * info->elemWidth;
        if (off + w > base.width())
            return SigSpec::allX(w);
        return base.extract(off, w);
    };
    auto dynamicSelect = [&](SigSpec index, bool idxSigned) -> SigSpec {
        Cell c;
        c.kind = CellKind::DynSelect;
        c.inputs = {base, std::move(index)};
        c.width = w;
        c.isSigned = idxSigned;
        c.elemWidth = info->elemWidth;
        c.rangeLeft = info->left;
        c.rangeRight = info->right;
        c.origin = loc(l);
        return emit(std::move(c));
    };

    if (e.kind == sast::ExpressionKind::ElementSelect) {
        const auto& sel = e.as<sast::ElementSelectExpression>().selector();
        SigSpec idx = lower(sel);
        if (auto ci = constIndex(idx, sel.type->isSigned()))
            return staticSlice(*ci, *ci);
        return dynamicSelect(std::move(idx), sel.type->isSigned());
    }

    const auto& rs = e.as<sast::RangeSelectExpression>();
    SigSpec leftSig = lower(rs.left());
    auto leftConst = constIndex(leftSig, rs.left().type->isSigned());
    if (rs.getSelectionKind() == sast::RangeSelectionKind::Simple) {
        auto rightConst = constIndex(lower(rs.right()), rs.right().type->isSigned());
        if (!leftConst || !rightConst)
            return opaque(e, "range select with non-constant bounds");
        return staticSlice(*leftConst, *rightConst);
    }
    // Indexed part-select: base +: count / base -: count
    auto countConst = constIndex(lower(rs.right()), false);
    if (!countConst || *countConst <= 0)
        return opaque(e, "indexed part-select with non-constant width");
    const std::int64_t count = *countConst;
    const bool up = rs.getSelectionKind() == sast::RangeSelectionKind::IndexedUp;
    if (leftConst) {
        const std::int64_t other = up ? *leftConst + count - 1 : *leftConst - count + 1;
        return staticSlice(*leftConst, other);
    }
    // Dynamic base: compute the declared index of the least significant element.
    const bool descending = info->left >= info->right;
    const bool needsAdjust = (up && !descending) || (!up && descending);
    SigSpec lsbIndex = leftSig;
    if (needsAdjust) {
        const auto iw = leftSig.width();
        lsbIndex = cell(up ? CellKind::Add : CellKind::Sub,
                        {leftSig, SigSpec::constant(static_cast<std::uint64_t>(count - 1), iw)}, iw, l);
    }
    return dynamicSelect(std::move(lsbIndex), rs.left().type->isSigned());
}

const sast::Expression* BodyBuilder::childOutputConnection(const sast::ValueSymbol& v) {
    const sast::Scope* sc = v.getParentScope();
    if (!sc || sc->asSymbol().kind != sast::SymbolKind::InstanceBody)
        return nullptr;
    const auto* inst = sc->asSymbol().as<sast::InstanceBodySymbol>().parentInstance;
    if (!inst)
        return nullptr;
    // the instance is in this module (directly or in its generate blocks)
    const sast::Scope* up = inst->getParentScope();
    while (up && up->asSymbol().kind != sast::SymbolKind::InstanceBody)
        up = up->asSymbol().getParentScope();
    if (!up || &up->asSymbol() != &sym_)
        return nullptr;
    for (const auto* pc : inst->getPortConnections()) {
        if (pc->port.kind != sast::SymbolKind::Port)
            continue;
        const auto& ps = pc->port.as<sast::PortSymbol>();
        if (ps.internalSymbol != &v || ps.direction != sast::ArgumentDirection::Out)
            continue;
        const auto* expr = pc->getExpression();
        if (!expr || expr->bad() || expr->kind == sast::ExpressionKind::EmptyArgument)
            return nullptr;
        if (expr->kind == sast::ExpressionKind::Assignment && expr->as<sast::AssignmentExpression>().isLValueArg())
            expr = &expr->as<sast::AssignmentExpression>().left();
        // the connection must carry the whole port, unchanged
        if (expr->type && v.getType().isMatching(*expr->type))
            return expr;
        return nullptr;
    }
    return nullptr;
}

std::optional<SigSpec> BodyBuilder::lowerStream(const sast::StreamingConcatenationExpression& s) {
    // the bitstream: the operands left to right (the first one most significant)
    SigSpec stream;
    const auto parts = s.streams();
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        if (it->withExpr)
            return std::nullopt;
        const auto& op = *it->operand;
        if (op.kind == sast::ExpressionKind::Streaming) {
            auto inner = lowerStream(op.as<sast::StreamingConcatenationExpression>());
            if (!inner)
                return std::nullopt;
            stream.append(*inner);
        }
        else if (op.type->isIntegral()) {
            stream.append(lower(op));
        }
        else {
            return std::nullopt;
        }
    }
    const auto n = s.getSliceSize();
    if (n == 0 || stream.width() == 0)
        return stream; // >>: as written
    // <<: blocks of n bits from the right end, the first block becomes the most significant
    const std::uint32_t width = stream.width();
    const std::uint32_t blocks = static_cast<std::uint32_t>((width + n - 1) / n);
    SigSpec out;
    for (std::uint32_t k = blocks; k-- > 0;) {
        const std::uint32_t lo = static_cast<std::uint32_t>(k * n);
        out.append(stream.extract(lo, std::min<std::uint32_t>(width, static_cast<std::uint32_t>(lo + n)) - lo));
    }
    return out;
}

SigSpec BodyBuilder::lowerCall(const sast::Expression& e) {
    const auto& call = e.as<sast::CallExpression>();
    const std::uint32_t w = exprWidth(e);
    if (call.isSystemCall()) {
        const auto name = call.getSubroutineName();
        if ((name == "$signed" || name == "$unsigned") && call.arguments().size() == 1)
            return lower(*call.arguments()[0]).resized(w, call.arguments()[0]->type->isSigned());
        sast::EvalContext ctx(sym_);
        auto cv = e.eval(ctx);
        if (cv.isInteger())
            return SigSpec::constant(fromSVInt(cv.integer(), w));
        return opaque(e, "system function '" + std::string(name) + "'");
    }
    // Constant user-function calls (e.g. clog2 helpers) fold to constants.
    {
        sast::EvalContext ctx(sym_);
        auto cv = e.eval(ctx);
        if (cv.isInteger())
            return SigSpec::constant(fromSVInt(cv.integer(), w));
    }
    return inlineFunction(e);
}

// ============================================================================
// LValues
// ============================================================================

std::optional<std::vector<LTarget>> BodyBuilder::lvalue(const sast::Expression& e) {
    std::vector<LTarget> out;
    if (!lvalueInto(e, out)) {
        unsupported("IR-UNSUPPORTED-LVALUE", "assignment target '" + std::string(sast::toString(e.kind)) + "'",
                    e.sourceRange.start());
        return std::nullopt;
    }
    return out;
}

bool BodyBuilder::lvalueInto(const sast::Expression& e, std::vector<LTarget>& out) {
    using EK = sast::ExpressionKind;
    switch (e.kind) {
        case EK::HierarchicalValue: {
            if (const auto* x = modportExpression(e.as<sast::HierarchicalValueExpression>().symbol))
                return lvalueInto(*x, out);
            const auto* t = ifaceTarget(e.as<sast::HierarchicalValueExpression>().symbol);
            if (!t)
                return false;
            const auto w = widthOf(*t);
            if (w == 0)
                return false;
            out.push_back(wholeTarget(t, w));
            return true;
        }
        case EK::NamedValue: {
            const auto& s = e.as<sast::NamedValueExpression>().symbol;
            if (s.kind != sast::SymbolKind::Net && s.kind != sast::SymbolKind::Variable &&
                s.kind != sast::SymbolKind::FormalArgument)
                return false;
            const auto w = widthOf(s);
            if (w == 0)
                return false;
            out.push_back(wholeTarget(&s, w));
            return true;
        }
        case EK::Concatenation: {
            auto ops = e.as<sast::ConcatenationExpression>().operands();
            for (auto it = ops.rbegin(); it != ops.rend(); ++it)
                if (!lvalueInto(**it, out))
                    return false;
            return true;
        }
        case EK::SimpleAssignmentPattern: {
            // '{a, b} as a target (taxi: .xcvr_txp('{sfp_tx_p}) on an output array port): the
            // elements in order, the first one at the left index, stored as a concatenation
            auto ops = e.as<sast::SimpleAssignmentPatternExpression>().elements();
            for (auto it = ops.rbegin(); it != ops.rend(); ++it) {
                // slang gives each element of a target pattern as `element = <its part>`
                const sast::Expression* el = *it;
                if (el->kind == EK::Assignment)
                    el = &el->as<sast::AssignmentExpression>().left();
                if (!lvalueInto(*el, out))
                    return false;
            }
            return true;
        }
        case EK::Conversion: return lvalueInto(e.as<sast::ConversionExpression>().operand(), out);
        case EK::MemberAccess: {
            const auto& ma = e.as<sast::MemberAccessExpression>();
            if (ma.member.kind != sast::SymbolKind::Field || !flatUnpacked(*ma.value().type))
                return false;
            std::vector<LTarget> inner;
            if (!lvalueInto(ma.value(), inner) || inner.size() != 1 || inner[0].dynamic)
                return false;
            LTarget t = inner[0];
            t.offset += static_cast<std::uint32_t>(ma.member.as<sast::FieldSymbol>().bitOffset);
            t.width = exprWidth(e);
            out.push_back(t);
            return true;
        }
        case EK::ElementSelect:
        case EK::RangeSelect: {
            const auto& valueExpr = e.kind == EK::ElementSelect ? e.as<sast::ElementSelectExpression>().value()
                                                                : e.as<sast::RangeSelectExpression>().value();
            std::vector<LTarget> inner;
            if (!lvalueInto(valueExpr, inner) || inner.size() != 1)
                return false;
            auto info = selectInfo(*valueExpr.type);
            if (!info)
                return false;
            LTarget t = inner[0];
            const std::uint32_t w = exprWidth(e);
            if (t.dynamic && t.subDynamic && !t.subInner) {
                // mem[i][j][0], mem[i][j][7:0] (nestang packet_picker.sv): a static part of the
                // variably selected part of a dynamically indexed element
                std::optional<std::int64_t> i1, i2;
                if (e.kind == EK::ElementSelect) {
                    const auto& sel = e.as<sast::ElementSelectExpression>().selector();
                    i1 = i2 = constIndex(lower(sel), sel.type->isSigned());
                }
                else {
                    const auto& rs = e.as<sast::RangeSelectExpression>();
                    i1 = constIndex(lower(rs.left()), rs.left().type->isSigned());
                    const auto r = constIndex(lower(rs.right()), rs.right().type->isSigned());
                    if (i1 && r) {
                        if (rs.getSelectionKind() == sast::RangeSelectionKind::Simple)
                            i2 = r;
                        else if (*r > 0)
                            i2 = rs.getSelectionKind() == sast::RangeSelectionKind::IndexedUp ? *i1 + *r - 1
                                                                                              : *i1 - *r + 1;
                    }
                }
                if (!i1 || !i2)
                    return false;
                const auto o1 = elementOffset(*i1, info->left, info->right);
                const auto o2 = elementOffset(*i2, info->left, info->right);
                if (!o1 || !o2)
                    return false;
                t.subInner = true;
                t.subInnerOffset = std::min(*o1, *o2) * info->elemWidth;
                t.subElemWidth = t.width;
                if (t.subInnerOffset + w > t.subElemWidth)
                    return false;
                t.width = w;
                out.push_back(t);
                return true;
            }
            if (t.dynamic) {
                // mem[i][7:0], mem[i][k*8 +: 8]: a static part of a dynamically indexed element
                if (t.sub || t.width != t.unitWidth)
                    return false;
                std::optional<std::int64_t> i1, i2;
                if (e.kind == EK::ElementSelect) {
                    const auto& sel = e.as<sast::ElementSelectExpression>().selector();
                    SigSpec idx = lower(sel);
                    i1 = i2 = constIndex(idx, sel.type->isSigned());
                    if (!i1 && w == info->elemWidth) {
                        // mem[i][j] with a variable j (C64_MiSTer iecdrv_misc.sv, opl3fm.sv):
                        // read-modify-write of element i at a variable position
                        t.sub = true;
                        t.subDynamic = true;
                        t.subIndex = std::move(idx);
                        t.subIndexSigned = sel.type->isSigned();
                        t.subLeft = info->left;
                        t.subRight = info->right;
                        t.width = w;
                        out.push_back(t);
                        return true;
                    }
                }
                else {
                    const auto& rs = e.as<sast::RangeSelectExpression>();
                    i1 = constIndex(lower(rs.left()), rs.left().type->isSigned());
                    const auto r = constIndex(lower(rs.right()), rs.right().type->isSigned());
                    if (i1 && r) {
                        if (rs.getSelectionKind() == sast::RangeSelectionKind::Simple)
                            i2 = r;
                        else if (*r > 0)
                            i2 = rs.getSelectionKind() == sast::RangeSelectionKind::IndexedUp ? *i1 + *r - 1
                                                                                              : *i1 - *r + 1;
                    }
                }
                if (!i1 || !i2)
                    return false;
                const auto o1 = elementOffset(*i1, info->left, info->right);
                const auto o2 = elementOffset(*i2, info->left, info->right);
                if (!o1 || !o2)
                    return false;
                t.sub = true;
                t.subOffset = std::min(*o1, *o2) * info->elemWidth;
                t.width = w;
                if (t.subOffset + t.width > t.unitWidth)
                    return false;
                out.push_back(t);
                return true;
            }

            auto setStatic = [&](std::int64_t i1, std::int64_t i2) -> bool {
                auto o1 = elementOffset(i1, info->left, info->right);
                auto o2 = elementOffset(i2, info->left, info->right);
                if (!o1 || !o2)
                    return false;
                t.offset += std::min(*o1, *o2) * info->elemWidth;
                t.width = w;
                return true;
            };

            if (e.kind == EK::ElementSelect) {
                const auto& sel = e.as<sast::ElementSelectExpression>().selector();
                SigSpec idx = lower(sel);
                if (auto ci = constIndex(idx, sel.type->isSigned())) {
                    if (!setStatic(*ci, *ci)) {
                        warn("IR-OUT-OF-RANGE", Severity::Warning, "constant index out of range; assignment ignored",
                             e.sourceRange.start());
                        t.width = 0;
                    }
                }
                else {
                    t.dynamic = true;
                    t.index = std::move(idx);
                    t.indexSigned = sel.type->isSigned();
                    t.regionWidth = t.width;
                    t.width = w;
                    t.unitWidth = info->elemWidth;
                    t.left = info->left;
                    t.right = info->right;
                }
                out.push_back(t);
                return true;
            }
            const auto& rs = e.as<sast::RangeSelectExpression>();
            SigSpec leftSig = lower(rs.left());
            auto leftConst = constIndex(leftSig, rs.left().type->isSigned());
            auto rightConst = constIndex(lower(rs.right()), rs.right().type->isSigned());
            if (!leftConst && rightConst && *rightConst > 0 &&
                rs.getSelectionKind() != sast::RangeSelectionKind::Simple) {
                // x[base +: N] <= ... with a variable base: dynamic insert of
                // N elements starting at the least significant element.
                const bool up = rs.getSelectionKind() == sast::RangeSelectionKind::IndexedUp;
                const bool descending = info->left >= info->right;
                SigSpec lsbIndex = leftSig;
                if ((up && !descending) || (!up && descending)) {
                    const auto iw = leftSig.width();
                    lsbIndex = cell(up ? CellKind::Add : CellKind::Sub,
                                    {leftSig, SigSpec::constant(static_cast<std::uint64_t>(*rightConst - 1), iw)}, iw,
                                    e.sourceRange.start());
                }
                t.dynamic = true;
                t.index = std::move(lsbIndex);
                t.indexSigned = rs.left().type->isSigned();
                t.regionWidth = t.width;
                t.width = w;
                t.unitWidth = info->elemWidth;
                t.left = info->left;
                t.right = info->right;
                out.push_back(t);
                return true;
            }
            if (!leftConst || !rightConst)
                return false; // non-constant simple range as assignment target
            std::int64_t other = *rightConst;
            if (rs.getSelectionKind() == sast::RangeSelectionKind::IndexedUp)
                other = *leftConst + *rightConst - 1;
            else if (rs.getSelectionKind() == sast::RangeSelectionKind::IndexedDown)
                other = *leftConst - *rightConst + 1;
            if (!setStatic(*leftConst, other))
                return false;
            out.push_back(t);
            return true;
        }
        default: return false;
    }
}

} // namespace opencdc::frontend::detail
