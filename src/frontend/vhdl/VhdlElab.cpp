// VHDL elaboration: design hierarchy (entities, architectures, generics,
// port maps, generate statements, blocks) and storage (signals, ports,
// process variables) of each unique body.

#include "frontend/vhdl/VhdlElab.h"

#include "frontend/vhdl/VhdlParser.h"

#include <algorithm>
#include <bit>
#include <numeric>
#include <set>

namespace opencdc::vhdl {

using ir::SigSpec;

// ---------------------------------------------------------------------------
// Construction, diagnostics
// ---------------------------------------------------------------------------

Elaborator::Elaborator(std::vector<SourceFileEntry>& files, DiagnosticSink& sink, ElabOptions opts)
    : files_(files), sink_(sink), opts_(std::move(opts)) {
    checkpoint();
    root = newScope(nullptr, "root");
    createBuiltins();
    indexLibraries();
}

Elaborator::~Elaborator() = default;

SourceLocation Elaborator::srcLoc(Loc l) const {
    SourceLocation out;
    if (!l.valid() || l.file >= files_.size())
        return out;
    out.file = files_[l.file].path;
    out.line = l.line;
    out.column = l.col;
    return out;
}

void Elaborator::error(const std::string& code, const std::string& msg, Loc l, std::vector<std::string> notes) {
    const std::string key = "E" + code + msg + std::to_string(l.file) + ":" + std::to_string(l.line) + ":" +
                            std::to_string(l.col);
    if (!reported_.insert(key).second)
        return;
    ++errors_;
    sink_.report({code, Severity::Error, msg, srcLoc(l), std::move(notes)});
}

void Elaborator::warn(const std::string& code, const std::string& msg, Loc l, Severity sev) {
    if (body && (code == "VHDL-CLOCKED-ELSE" || code == "VHDL-CLOCKED-TAIL" ||
                 code == "VHDL-TESTBENCH" || code == "VHDL-WAIT"))
        body->initialWritesUnverified = true;
    const std::string key = "W" + code + msg + std::to_string(l.file) + ":" + std::to_string(l.line) + ":" +
                            std::to_string(l.col);
    if (!reported_.insert(key).second)
        return;
    sink_.report({code, sev, msg, srcLoc(l), {}});
}

void Elaborator::unsupported(const std::string& code, const std::string& what, Loc l) {
    if (body)
        body->initialWritesUnverified = true;
    const std::string key = "U" + code + what + std::to_string(l.file) + ":" + std::to_string(l.line) + ":" +
                            std::to_string(l.col);
    if (!reported_.insert(key).second)
        return;
    if (design_)
        design_->unsupported.push_back({code, body ? body->body.name : std::string(), what, srcLoc(l)});
    sink_.report({code, Severity::Warning, what + " (not analyzed; modelled conservatively where possible)",
                  srcLoc(l), {}});
}

// ---------------------------------------------------------------------------
// Storage
// ---------------------------------------------------------------------------

namespace {

ir::PortDir dirOf(Mode m) {
    switch (m) {
        case Mode::In: return ir::PortDir::In;
        case Mode::Out:
        case Mode::Buffer: return ir::PortDir::Out;
        case Mode::InOut: return ir::PortDir::InOut;
        default: return ir::PortDir::None;
    }
}

std::int32_t clamp32(std::int64_t v) {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(v, INT32_MIN, INT32_MAX));
}

} // namespace

int Elaborator::createStorageObject(const std::string& name, const Type* t, bool signal, Mode mode, Loc l,
                                    const std::vector<ir::Attribute>& attrs, const SVal* init) {
    Object o;
    o.name = name;
    o.type = t;
    o.isSignal = signal;
    o.isPort = mode != Mode::None;
    o.mode = mode;
    o.loc = l;
    std::optional<Value> initValue;
    if (init && init->valid()) {
        Ctx c;
        c.scope = root;
        c.constOnly = true;
        SVal v = convert(*init, t, c, l);
        if (v.known()) {
            initValue = *v.value;
            o.initial = v;
        }
        else if (v.valid()) {
            unsupported("IR-UNSUPPORTED-INIT", "non-constant initial value of '" + name + "'", l);
        }
    }
    if (!o.initial.valid())
        o.initial = initialValue(o, l);
    const int idx = static_cast<int>(body->objects.size());
    const auto W = bitWidth(*t);
    if (!W) {
        if (signal)
            unsupported("IR-UNSUPPORTED-TYPE", "signal '" + name + "' of type '" + t->name + "'", l);
        body->objects.push_back(std::move(o));
        return idx;
    }
    if (*W == 0) {
        body->objects.push_back(std::move(o));
        return idx;
    }
    if (*W > kMaxObjectBits) {
        error("VHDL-TOO-WIDE", "'" + name + "' has " + std::to_string(*W) + " bits (more than " +
                                   std::to_string(kMaxObjectBits) + ")",
              l);
        body->objects.push_back(std::move(o));
        return idx;
    }
    std::function<SigSpec(const std::string&, const Type&, const std::optional<Value>&)> leaf =
        [&](const std::string& n, const Type& ty, const std::optional<Value>& iv) -> SigSpec {
        if (ty.kind == TypeKind::Record && !ty.fields.empty()) {
            SigSpec s;
            for (std::size_t k = ty.fields.size(); k-- > 0;) {
                std::optional<Value> fv;
                if (iv && iv->kind == Value::Kind::Composite && k < iv->elems.size())
                    fv = iv->elems[k];
                SigSpec f = leaf(n + "." + ty.fields[k].display, *ty.fields[k].type, fv);
                s.append(f);
            }
            return s;
        }
        const std::uint32_t w = bitWidth(ty).value_or(0);
        if (w == 0)
            return {};
        ir::Net net;
        net.name = n;
        net.width = w;
        net.kind = signal ? ir::NetKind::Wire : ir::NetKind::Variable;
        net.dir = dirOf(mode);
        net.loc = srcLoc(l);
        net.attrs = attrs;
        net.msb = clamp32(static_cast<std::int64_t>(w) - 1);
        net.lsb = 0;
        if (ty.kind == TypeKind::Array && ty.indexRanges.size() == 1 && ty.indexRanges[0]) {
            const IntRange& r = *ty.indexRanges[0];
            if (ty.element && ty.element->isScalar() && bitWidth(*ty.element).value_or(0) == 1) {
                net.msb = clamp32(r.left);
                net.lsb = clamp32(r.right);
                net.vector = true;
                net.isSigned = ty.baseTag() == TypeTag::Signed || ty.baseTag() == TypeTag::ArithSigned;
            }
            else if (ty.element) {
                // array of vectors / records: a memory-like array (element granularity)
                net.arrayDepth = static_cast<std::uint32_t>(r.length());
                net.elemWidth = bitWidth(*ty.element).value_or(0);
                net.msb = clamp32(r.left);
                net.lsb = clamp32(r.right);
                if (net.arrayDepth == 0 || net.elemWidth == 0 || net.arrayDepth * net.elemWidth != w) {
                    net.arrayDepth = 0;
                    net.elemWidth = 0;
                    net.msb = clamp32(static_cast<std::int64_t>(w) - 1);
                    net.lsb = 0;
                }
                else if (ty.element->kind == TypeKind::Array && ty.element->indexRanges.size() == 1 &&
                         ty.element->indexRanges.front() && ty.element->element && ty.element->element->isScalar() &&
                         bitWidth(*ty.element->element) == 1) {
                    const auto& elementRange = *ty.element->indexRanges.front();
                    net.arrayElementShape = ir::Net::ArrayElementShape{true, clamp32(elementRange.left),
                                                                     clamp32(elementRange.right)};
                }
            }
        }
        else if (ty.kind == TypeKind::Array && ty.indexRanges.size() > 1 && ty.element) {
            net.elemWidth = bitWidth(*ty.element).value_or(0);
            net.arrayDepth = net.elemWidth ? w / net.elemWidth : 0;
            if (net.arrayDepth * net.elemWidth != w) {
                net.arrayDepth = 0;
                net.elemWidth = 0;
            }
        }
        else if (ty.isIntegerLike()) {
            net.isSigned = isSignedInteger(ty);
        }
        if (iv) {
            if (auto bits = encode(ty, *iv))
                net.init = *bits;
        }
        const ir::NetId id = body->body.addNet(std::move(net));
        body->netOwner[static_cast<std::uint32_t>(id.index())] = static_cast<std::uint32_t>(idx);
        return SigSpec::net(id, w);
    };
    o.storage = leaf(name, *t, initValue);
    body->objects.push_back(std::move(o));
    return idx;
}

void Elaborator::elaborateDeclarativePart(Scope& scope, const std::vector<DeclPtr>& decls, Ctx& ctx) {
    for (const auto& d : decls)
        declare(scope, *d, ctx);
}

// ---------------------------------------------------------------------------
// Library units
// ---------------------------------------------------------------------------

const DesignUnit* Elaborator::findEntity(const std::string& lib, const std::string& name, std::string* foundLib) {
    if (LibraryUnits* l = library(lib)) {
        if (auto it = l->entities.find(name); it != l->entities.end()) {
            if (foundLib)
                *foundLib = lib;
            return it->second;
        }
    }
    // Unqualified project and mixed-language lookups can search other libraries.
    for (auto& [ln, l] : libraries) {
        if (auto it = l.entities.find(name); it != l.entities.end()) {
            if (foundLib)
                *foundLib = ln;
            return it->second;
        }
    }
    return nullptr;
}

const DesignUnit* Elaborator::useVisibleEntity(const Scope& scope, const std::string& name, std::string& foundLib,
                                              bool& ambiguous) {
    const DesignUnit* visible = nullptr;
    for (const Scope* s = &scope; s; s = s->parent) {
        for (const auto& [libName, unit] : s->usedLibraryUnits) {
            if (!unit.empty() && unit != name)
                continue;
            if (const auto* units = library(libName)) {
                if (const auto it = units->entities.find(name); it != units->entities.end()) {
                    if (visible && visible != it->second) {
                        ambiguous = true;
                        return nullptr;
                    }
                    visible = it->second;
                    foundLib = libName;
                }
            }
        }
    }
    ambiguous = false;
    return visible;
}

const DesignUnit* Elaborator::defaultComponentEntity(const Symbol& component, const Scope& scope,
                                                      std::string& foundLib) {
    bool ambiguous = false;
    if (const auto* visible = useVisibleEntity(scope, component.key, foundLib, ambiguous))
        return visible;
    const std::string& target = component.declScope ? component.declScope->workLibrary : scope.workLibrary;
    if (const auto* units = library(target)) {
        if (const auto it = units->entities.find(component.key); it != units->entities.end()) {
            foundLib = target;
            return it->second;
        }
    }
    // Generated synthesis wrappers sometimes omit use clauses for a child in
    // another library. Keep that binding only when the entity is unique.
    const DesignUnit* fallback = nullptr;
    const std::string* fallbackLibrary = nullptr;
    for (const auto& [libName, units] : libraries) {
        const auto it = units.entities.find(component.key);
        if (it == units.entities.end())
            continue;
        if (fallback)
            return nullptr;
        fallback = it->second;
        fallbackLibrary = &libName;
    }
    if (fallbackLibrary)
        foundLib = *fallbackLibrary;
    return fallback;
}

const DesignUnit* Elaborator::defaultArchitecture(const std::string& lib, const DesignUnit& entity) {
    LibraryUnits* l = library(lib);
    if (!l)
        return nullptr;
    auto it = l->architectures.find(entity.name.key);
    if (it == l->architectures.end() || it->second.empty())
        return nullptr;
    return it->second.back(); // most recently analyzed
}

const DesignUnit* Elaborator::namedArchitecture(const DesignUnit& entity, const std::string& key) {
    if (const auto* units = library(entity.library)) {
        if (auto it = units->architectures.find(entity.name.key); it != units->architectures.end()) {
            const auto& archs = it->second;
            const auto arch = std::ranges::find(archs.rbegin(), archs.rend(), key,
                                                [](const DesignUnit* unit) { return unit->name.key; });
            if (arch != archs.rend())
                return *arch;
        }
    }
    return nullptr;
}

std::vector<frontend::detail::VhdlPortDeclaration> Elaborator::foreignPortDeclarations(const std::string& key) {
    std::vector<frontend::detail::VhdlPortDeclaration> declarations;
    if (const auto* entity = findEntity("work", key, nullptr)) {
        for (const auto& port : entity->ports) {
            const auto direction = port.mode == Mode::None ? ir::PortDir::In : dirOf(port.mode);
            for (const auto& name : port.names)
                declarations.push_back({name.text, direction, direction == ir::PortDir::In && port.init != nullptr});
        }
    }
    return declarations;
}

// ---------------------------------------------------------------------------
// Generics and ports
// ---------------------------------------------------------------------------

namespace {

/// Base port/generic name of a formal designator ("p", "p(3)", "p.f").
const Expr* formalBase(const Expr* e) {
    while (e && (e->kind == ExprKind::Call || e->kind == ExprKind::Selected))
        e = e->prefix.get();
    return e && e->kind == ExprKind::Simple ? e : nullptr;
}

ExprPtr interfaceNameExpr(const Ident& name) {
    auto expr = std::make_unique<Expr>(ExprKind::Simple, name.loc);
    expr->ident = name;
    return expr;
}

void appendGenericBounds(std::string& key, const Type& type) {
    if (type.isArray()) {
        for (const auto& range : type.indexRanges) {
            if (range)
                key += "[" + std::to_string(range->left) + (range->ascending ? " to " : " downto ") +
                       std::to_string(range->right) + "]";
        }
        appendGenericBounds(key, *type.element);
    }
    else if (type.kind == TypeKind::Record) {
        for (const auto& field : type.fields)
            appendGenericBounds(key, *field.type);
    }
}

void appendGenericValue(std::string& key, const Value& value) {
    switch (value.kind) {
        case Value::Kind::None: key += "?;"; break;
        case Value::Kind::Int: key += "i" + std::to_string(value.i) + ";"; break;
        case Value::Kind::Real: key += "r" + std::to_string(std::bit_cast<std::uint64_t>(value.r)) + ";"; break;
        case Value::Kind::Composite:
            key += '(';
            for (const auto& member : value.elems)
                appendGenericValue(key, member);
            key += ')';
            break;
    }
}

} // namespace

bool Elaborator::checkAssociationOrder(const Assoc& association, std::optional<Loc>& firstNamed, const char* code,
                                       std::string_view description) {
    if (association.formal) {
        if (!firstNamed)
            firstNamed = association.loc;
        return true;
    }
    if (!firstNamed)
        return true;
    error(code, "positional " + std::string(description), association.loc,
          {"first named association at " + toString(srcLoc(*firstNamed))});
    return false;
}

std::optional<Loc> Elaborator::recordAssociationRange(std::vector<AssociatedRange>& ranges, std::uint32_t first,
                                                     std::uint32_t width, Loc location) {
    if (width == 0)
        return std::nullopt;
    const auto end = first + width;
    const auto earlier = std::ranges::find_if(ranges, [&](const AssociatedRange& r) {
        return first < r.end && r.first < end;
    });
    if (earlier != ranges.end())
        return earlier->location;
    ranges.push_back({first, end, location});
    return std::nullopt;
}

std::vector<std::string> Elaborator::genericFormalKeys(const std::vector<InterfaceDecl>& declarations) {
    std::vector<std::string> keys;
    for (const auto& declaration : declarations)
        for (const auto& name : declaration.names)
            keys.push_back(name.key);
    return keys;
}

Elaborator::GenericActuals Elaborator::collectGenericActuals(
    const std::vector<Assoc>& associations, const std::vector<std::string>& positional,
    const std::string& interfaceName, Scope* scope, bool incrementalLayer) {
    GenericActuals result;
    std::size_t pos = 0;
    std::optional<Loc> firstNamed;
    const std::string orderError = "generic association after a named association for " + interfaceName;
    for (const auto& a : associations) {
        if (!checkAssociationOrder(a, firstNamed, "VHDL-GENERIC-MAP", orderError))
            continue;
        std::string key;
        const Expr* part = nullptr;
        if (!a.formal) {
            if (pos >= positional.size()) {
                error("VHDL-GENERIC-MAP", "too many generics in the generic map of " + interfaceName, a.loc);
                continue;
            }
            key = positional[pos++];
        }
        else if (a.formal->kind == ExprKind::String) {
            key = a.formal->text;
            std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            key = "\"" + key + "\"";
        }
        else {
            const Expr* base = formalBase(a.formal.get());
            if (!base) {
                unsupported("IR-UNSUPPORTED-GENERIC", "generic association with this formal", a.loc);
                continue;
            }
            key = base->ident.key;
            if (base != a.formal.get())
                part = a.formal.get();
        }
        auto& group = result[key];
        if (!group.empty() && (!part || !group.front().formal)) {
            error("VHDL-GENERIC-MAP", "generic '" + key + "' of " + interfaceName +
                                         " is associated more than once", a.loc,
                  {"first association at " + toString(srcLoc(group.front().location))});
            continue;
        }
        group.push_back({part, a.actual.get(), a.loc, scope, incrementalLayer, a.formal.get()});
    }
    return result;
}

void Elaborator::checkGenericNames(const GenericActuals& values, const std::vector<std::string>& positional,
                                   const std::string& interfaceName, std::optional<Loc> fallback) {
    for (const auto& [key, group] : values)
        if (std::ranges::find(positional, key) == positional.end())
            error("VHDL-GENERIC-MAP", interfaceName + " has no generic '" + key + "'",
                  fallback.value_or(group.front().location));
}

bool Elaborator::bindGenericInterface(const std::vector<InterfaceDecl>& decls, Scope& scope,
                                      const std::string& interfaceName, const GenericActuals& values, Ctx* sourceCtx,
                                      const Scope* componentValues, Loc l, const ForeignGenericActuals& foreign) {
    Ctx formalCtx;
    formalCtx.scope = &scope;
    formalCtx.constOnly = true;
    Ctx actualCtx = sourceCtx ? *sourceCtx : formalCtx;
    actualCtx.constOnly = true;
    for (const auto& g : decls) {
        const bool isType = g.cls == InterfaceDecl::Class::Type;
        const Type* declared = g.subtype ? subtype(*g.subtype, formalCtx) : nullptr;
        for (const auto& n : g.names) {
            const auto* bound = componentValues ? componentValues->local(n.key) : nullptr;
            Symbol* mapped = bound && !bound->empty() ? bound->front() : nullptr;
            const auto group = values.find(n.key);
            const GenericActual* first = nullptr;
            if (group != values.end()) {
                const auto& entries = group->second;
                const auto increment = std::ranges::find(entries, true, &GenericActual::incremental);
                first = increment == entries.end() ? &entries.front() : &*increment;
            }
            Ctx effectiveCtx = actualCtx;
            if (first && first->scope)
                effectiveCtx.scope = first->scope;
            const Loc location = first && sourceCtx ? first->location : l;
            const bool supplied = first && first->expr && first->expr->kind != ExprKind::Open;
            if (g.cls == InterfaceDecl::Class::Package) {
                if (first && first->formal) {
                    error("VHDL-GENERIC-MAP", "generic package '" + n.text + "' cannot be associated in parts",
                          location);
                    return false;
                }
                if (first && first->incremental) {
                    unsupported("IR-UNSUPPORTED-GENERIC", "incremental association of generic package '" +
                                    n.text + "'", location);
                    return false;
                }
                if (!bindInterfacePackage(scope, g, supplied ? first->expr : nullptr, effectiveCtx,
                                          first ? nullptr : mapped, location))
                    return false;
                continue;
            }
            if (g.subprogram) {
                if (first && first->formal) {
                    error("VHDL-GENERIC-MAP", "generic subprogram '" + n.text + "' cannot be associated in parts",
                          location);
                    return false;
                }
                if (first && first->incremental) {
                    unsupported("IR-UNSUPPORTED-GENERIC", "incremental association of generic subprogram '" +
                                    n.text + "'", location);
                    return false;
                }
                if (foreign.contains(n.key) && !first && !mapped) {
                    error("VHDL-GENERIC-MAP", "generic subprogram '" + n.text + "' requires a VHDL name", location);
                    return false;
                }
                if (!bindInterfaceSubprogram(scope, g, supplied ? first->expr : nullptr, effectiveCtx,
                                            first ? nullptr : mapped, location))
                    return false;
                continue;
            }
            Symbol* formal = newSymbol(isType ? SymKind::Type : SymKind::Constant, n.key, n.text, n.loc);
            const int before = errors_;
            if (mapped && (mapped->kind != formal->kind ||
                           (!isType && mapped->type && declared &&
                            &mapped->type->baseType() != &declared->baseType()))) {
                error("VHDL-GENERIC-MAP", "component and entity have incompatible declarations for generic '" +
                                              n.text + "'",
                      l, {"component generic declared at " + toString(srcLoc(mapped->loc)),
                          "entity generic declared at " + toString(srcLoc(n.loc))});
                return false;
            }
            if (isType) {
                const std::string label = "type generic '" + n.text + "' of " + interfaceName;
                if (first && first->formal) {
                    error("VHDL-GENERIC-MAP", label + " cannot be associated in parts", location,
                          {"generic declared at " + toString(srcLoc(n.loc))});
                    return false;
                }
                if (mapped && !first)
                    formal->type = mapped->type;
                else if (supplied) {
                    const Expr& expr = *first->expr;
                    if (expr.kind == ExprKind::Subtype && expr.text.empty() && expr.subtype)
                        formal->type = subtype(*expr.subtype, effectiveCtx);
                    else
                        formal->type = constrainedSubtypeMark(expr, effectiveCtx);
                }
                if (errors_ > before)
                    return false;
                if (!formal->type) {
                    error("VHDL-GENERIC-MAP", label + " requires a subtype actual", location,
                          {"generic declared at " + toString(srcLoc(n.loc))});
                    return false;
                }
                scope.add(formal);
                continue;
            }

            const bool partial = first && first->formal;
            auto evalAsDeclared = [&](const Expr& expr, Ctx& ctx) {
                return convert(eval(expr, ctx, declared), declared, ctx, expr.loc);
            };
            if (mapped && !first) {
                formal->value = convert(mapped->value, declared, formalCtx, l);
            }
            else if (partial) {
                const SVal fallback = g.init ? evalAsDeclared(*g.init, formalCtx) : SVal{};
                if (errors_ == before)
                    formal->value = bindGenericParts(n, declared, fallback, group->second, actualCtx);
            }
            else if (supplied) {
                formal->value = evalAsDeclared(*first->expr, effectiveCtx);
            }
            else if (auto it = foreign.find(n.key); !first && !componentValues && it != foreign.end()) {
                formal->value = fromForeign(*it->second, n.text, declared, l);
            }
            else if (g.init) {
                formal->value = evalAsDeclared(*g.init, formalCtx);
            }
            if (errors_ > before)
                return false;
            if (!formal->value.known()) {
                std::string reason = formal->value.valid() ? " is not static" : " has no value or default";
                error("VHDL-GENERIC", "generic '" + n.text + "' of " + interfaceName + reason, location,
                      {"generic declared at " + toString(srcLoc(n.loc))});
                return false;
            }
            formal->type = declared && declared->isFullyConstrained() ? declared : formal->value.type;
            scope.add(formal);
        }
    }
    return true;
}

bool Elaborator::bindGenericMap(const std::vector<InterfaceDecl>& formals, Scope& scope,
                                const std::string& owner, const std::vector<Assoc>& map, Ctx& caller, Loc loc) {
    const int before = errors_;
    const auto keys = genericFormalKeys(formals);
    const auto actuals = collectGenericActuals(map, keys, owner);
    checkGenericNames(actuals, keys, owner);
    return errors_ == before && bindGenericInterface(formals, scope, owner, actuals, &caller, nullptr, loc);
}

Elaborator::GenericScopes Elaborator::bindGenerics(const DesignUnit& entity, const std::string& lib,
                                                   const std::vector<Assoc>* map, const Symbol* component,
                                                   Ctx* parent, Loc l, std::string& canon, std::string& params,
                                                   const Scope::ComponentBinding* configuration,
                                                   const Scope::ComponentBinding* incremental) {
    const int errorsBefore = errors_;
    Scope* gs = newScope(root, lib + "." + entity.name.text);
    gs->workLibrary = lib;
    applyContext(*gs, entity.context, lib);

    const std::string entityName = "entity '" + entity.name.text + "'";
    const std::string owner = component ? "component '" + component->display + "'" : entityName;
    const auto& order = component ? component->component->generics : entity.generics;
    const auto positional = genericFormalKeys(order);
    GenericActuals actuals = map ? collectGenericActuals(*map, positional, owner) : GenericActuals{};
    if (errors_ > errorsBefore)
        return {};
    std::vector<ExprPtr> overrideExprs;
    if (!parent) {
        for (const auto& [name, text] : opts_.generics) {
            std::vector<ParseMessage> msgs;
            ExprPtr e = parseVhdlExpression(text, msgs);
            if (!e) {
                error("VHDL-GENERIC", "cannot parse the value '" + text + "' of generic '" + name + "'", l);
                continue;
            }
            std::string key = name;
            std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            actuals[key] = {{nullptr, e.get(), l}};
            overrideExprs.push_back(std::move(e));
        }
    }
    // generic values from an instance in another language (mixed designs)
    ForeignGenericActuals foreign;
    if (foreignParams_) {
        std::vector<std::string> order2;
        for (const auto& g : entity.generics)
            if (g.cls != InterfaceDecl::Class::Type)
                for (const auto& n : g.names)
                    order2.push_back(n.key);
        std::size_t pos = 0;
        for (const auto& fp : *foreignParams_) {
            std::string key = fp.name;
            std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (key.empty()) {
                if (pos >= order2.size()) {
                    error("VHDL-GENERIC-MAP", "too many parameters for entity '" + entity.name.text + "'", l);
                    continue;
                }
                key = order2[pos++];
            }
            foreign[key] = &fp;
        }
    }
    checkGenericNames(actuals, positional, owner, parent ? std::nullopt : std::optional{l});
    for (const auto& [key, fp] : foreign)
        if (std::ranges::find(positional, key) == positional.end())
            error("VHDL-GENERIC-MAP", entityName + " has no generic '" + fp->name + "'", l);
    if (errors_ > errorsBefore)
        return {};

    const bool explicitBinding = configuration && !configuration->spec->genericMap.empty();
    const bool incrementalGenerics = incremental && !incremental->spec->genericMap.empty();
    Scope* local = nullptr;
    if (component) {
        if (!explicitBinding) {
            const auto formals = genericFormalKeys(entity.generics);
            for (const auto& g : order)
                for (const auto& n : g.names)
                    if (std::ranges::find(formals, n.key) == formals.end())
                        error("VHDL-GENERIC-MAP", "generic '" + n.text + "' of " + owner + " has no matching formal in " +
                                                      entityName,
                              l, {"component generic declared at " + toString(srcLoc(n.loc))});
            if (errors_ > errorsBefore)
                return {};
        }
        local = newScope(component->declScope, owner);
        if (!bindGenericInterface(order, *local, owner, actuals, parent, nullptr, l, foreign))
            return {};
    }
    if (explicitBinding || incrementalGenerics) {
        const auto entityKeys = genericFormalKeys(entity.generics);
        Ctx bindingCtx;
        bindingCtx.scope = bindingScope(*configuration, *local);
        auto remap = collectGenericActuals(configuration->spec->genericMap, entityKeys, entityName, bindingCtx.scope);
        checkGenericNames(remap, entityKeys, entityName);
        // Materialize default name associations so a partial incremental
        // actual can replace just the selected elements of the local value.
        std::vector<ExprPtr> implicitActuals;
        if (!explicitBinding) {
            for (const auto& generic : order)
                for (const auto& name : generic.names) {
                    implicitActuals.push_back(interfaceNameExpr(name));
                    remap[name.key].push_back({nullptr, implicitActuals.back().get(), name.loc, bindingCtx.scope});
                }
        }
        if (incrementalGenerics) {
            auto* scope = bindingScope(*incremental, *local);
            const auto extra = collectGenericActuals(incremental->spec->genericMap, entityKeys, entityName, scope, true);
            checkGenericNames(extra, entityKeys, entityName);
            for (const auto& [key, entries] : extra) {
                auto& group = remap[key];
                group.insert(group.end(), entries.begin(), entries.end());
            }
        }
        if (errors_ > errorsBefore)
            return {};
        if (!bindGenericInterface(entity.generics, *gs, entityName, remap, &bindingCtx, explicitBinding ? nullptr : local,
                                  l, foreign))
            return {};
    }
    else {
        const GenericActuals noExplicitActuals;
        if (!bindGenericInterface(entity.generics, *gs, entityName, local ? noExplicitActuals : actuals, parent, local, l, foreign))
            return {};
    }

    for (const auto& g : entity.generics) {
        for (const auto& n : g.names) {
            const auto* values = gs->local(n.key);
            if (!values || values->empty())
                continue;
            const Symbol& formal = *values->front();
            if (formal.kind == SymKind::Type) {
                // A declared type or subtype has a stable arena address. A
                // display name can be shared by unrelated scopes and subtypes.
                const auto id = genericTypeIds_.try_emplace(formal.type, genericTypeIds_.size()).first->second;
                canon += n.key + "=type:" + std::to_string(id) + ";";
                continue;
            }
            if (formal.kind == SymKind::Subprogram) {
                canon += n.key;
                if (formal.genericSubprogram) {
                    const auto id = genericSubprogramIds_.try_emplace(formal.genericSubprogram,
                                                                     genericSubprogramIds_.size()).first->second;
                    canon += "=subprogram:" + std::to_string(id) + ";";
                }
                else {
                    canon += "=operator:" + std::to_string(static_cast<int>(formal.genericOperator)) + ";";
                }
                if (!params.empty())
                    params += ", ";
                params += n.text + "=" + (formal.genericSubprogram ? formal.genericSubprogram->display
                                                                    : std::string(opSymbol(formal.genericOperator)));
                continue;
            }
            if (formal.kind == SymKind::Package) {
                const auto id = genericPackageIds_.try_emplace(formal.package, genericPackageIds_.size()).first->second;
                canon += n.key + "=package:" + std::to_string(id) + ";";
                if (!params.empty())
                    params += ", ";
                params += n.text + "=" + formal.package->name;
                continue;
            }
            const std::string text = formatValue(*formal.value.type, *formal.value.value);
            canon += n.key;
            appendGenericBounds(canon, *formal.value.type);
            canon += '=';
            appendGenericValue(canon, *formal.value.value);
            canon += ';';
            if (!params.empty())
                params += ", ";
            params += n.text + "=" + text;
        }
    }
    if (!params.empty())
        params = "#(" + params + ")";
    return {gs, local};
}

std::vector<Elaborator::PortSpec> Elaborator::portSpecs(const std::vector<InterfaceDecl>& ports, Scope* scope) {
    std::vector<PortSpec> out;
    Ctx ctx;
    ctx.scope = scope;
    ctx.constOnly = true;
    for (const auto& p : ports) {
        const Type* t = p.subtype ? subtype(*p.subtype, ctx) : nullptr;
        for (const auto& n : p.names) {
            PortSpec ps;
            ps.key = n.key;
            ps.display = n.text;
            ps.mode = p.mode == Mode::None ? Mode::In : p.mode;
            ps.type = t;
            ps.defaultExpr = p.init.get();
            ps.loc = n.loc;
            ps.guardedSignal = p.bus;
            out.push_back(std::move(ps));
        }
    }
    return out;
}

ir::SigSpec Elaborator::inputPortDefault(const PortSpec& p, Scope* scope) {
    if (p.mode != Mode::In || !p.defaultExpr || !p.type)
        return {};
    Ctx ctx;
    ctx.scope = scope;
    ctx.constOnly = true;
    SVal value = eval(*p.defaultExpr, ctx, p.type);
    if (!value.valid())
        return {};
    value = convert(value, p.type, ctx, p.loc);
    return bitsOf(value, p.loc);
}

// ---------------------------------------------------------------------------
// Bodies
// ---------------------------------------------------------------------------

void Elaborator::materializeInitialSignals() {
    if (body->initialWritesUnverified)
        return;
    auto& module = body->body;
    std::unordered_map<ir::NetId, BitMask> unwritten;
    for (std::size_t i = 0; i < module.nets.size(); ++i) {
        checkpoint();
        const auto& net = module.nets[i];
        // Process variables and their shared-memory copies use the process
        // state. Signal initialization is explicit only where Net::init exists.
        if (net.kind == ir::NetKind::Wire && net.init && net.init->width() == net.width)
            unwritten.emplace(ir::NetId{static_cast<std::uint32_t>(i)}, BitMask(net.width, true));
    }
    if (unwritten.empty())
        return;

    module.visitDrivenSignals([&](const SigSpec& driven) {
        for (const auto& part : driven.chunks()) {
            if (part.isConst())
                continue;
            if (const auto found = unwritten.find(part.net); found != unwritten.end()) {
                auto& mask = found->second;
                const auto end = std::min<std::size_t>(mask.size(), part.offset + part.width);
                if (part.offset < end)
                    std::fill(mask.begin() + static_cast<BitMask::difference_type>(part.offset),
                              mask.begin() + static_cast<BitMask::difference_type>(end), false);
            }
        }
    });
    for (std::size_t i = 0; i < module.nets.size(); ++i) {
        const ir::NetId id{static_cast<std::uint32_t>(i)};
        const auto found = unwritten.find(id);
        if (found == unwritten.end())
            continue;
        const auto& net = module.net(id);
        const auto& mask = found->second;
        const auto canTie = [&](std::uint32_t bit) {
            const auto value = (*net.init)[bit];
            return mask[bit] && (value == ir::Logic::L0 || value == ir::Logic::L1);
        };
        for (std::uint32_t first = 0; first < net.width;) {
            checkpoint();
            if (!canTie(first)) {
                ++first;
                continue;
            }
            auto end = first + 1;
            while (end < net.width && canTie(end))
                ++end;
            const auto width = end - first;
            module.connections.push_back({SigSpec::net(id, width, first),
                SigSpec::constant(net.init->extract(first, width)), ir::ConnKind::Assign, net.loc});
            first = end;
        }
    }
}

ir::ModuleId Elaborator::bodyFor(const DesignUnit& entity, const DesignUnit& arch, const std::string& lib,
                                 Scope* entityScope, const std::vector<PortSpec>& ports, const std::string& canon,
                                 const std::string& params, Loc instLoc, ConfigurationSelection selection) {
    checkpoint();
    std::string key = canon;
    for (const auto& p : ports) {
        if (p.type && p.type->isArray() && !p.type->indexRanges.empty() && p.type->indexRanges[0]) {
            key += "|" + p.key + ":" + std::to_string(p.type->indexRanges[0]->left) +
                   (p.type->indexRanges[0]->ascending ? "to" : "downto") +
                   std::to_string(p.type->indexRanges[0]->right);
        }
    }
    const Loc configurationLoc = selection.block ? selection.block->loc : Loc{};
    const BodyKey bk{lib, entity.name.key, arch.name.key, key,
                     {configurationLoc.file, configurationLoc.line, configurationLoc.col}};
    if (auto it = bodies_.find(bk); it != bodies_.end())
        return it->second;
    if (depth_ > 256) {
        error("VHDL-DEPTH", "instance hierarchy too deep (> 256 levels; recursive instantiation?)", instLoc);
        return {};
    }
    ++depth_;
    BodyState bs;
    bs.body.name = entity.name.text;
    bs.body.params = params;
    bs.body.loc = srcLoc(entity.loc);
    bs.entityKey = entity.name.key;
    bs.storageScope = entityScope;
    bs.ed = std::make_unique<ir::BodyEditor>(bs.body, "process");
    BodyState* saved = body;
    std::vector<Object> savedFrames;
    savedFrames.swap(frameObjects);
    body = &bs;

    std::vector<PortPiece> pieces;
    Ctx ectx;
    ectx.scope = entityScope;
    for (std::size_t k = 0; k < ports.size(); ++k) {
        const PortSpec& p = ports[k];
        if (!p.type)
            continue;
        if (!p.type->isFullyConstrained()) {
            error("VHDL-UNCONSTRAINED", "port '" + p.display + "' of '" + entity.name.text +
                                            "' is unconstrained and not associated with a constrained actual",
                  p.loc);
            continue;
        }
        SVal init;
        if (p.defaultExpr && p.mode != Mode::In) {
            Ctx c = ectx;
            c.constOnly = true;
            init = eval(*p.defaultExpr, c, p.type);
        }
        Symbol* s = newSymbol(SymKind::Signal, p.key, p.display, p.loc);
        s->type = p.type;
        s->object = createStorageObject(p.display, p.type, true, p.mode, p.loc, {}, init.valid() ? &init : nullptr);
        object(s->object).guardedSignal = p.guardedSignal;
        if (p.guardedSignal)
            unsupported("IR-UNSUPPORTED-GUARDED", "guarded port '" + p.display + "'", p.loc);
        entityScope->add(s);
        const Object& o = object(s->object);
        std::uint32_t off = 0;
        for (const auto& ch : o.storage.chunks()) {
            if (!ch.isConst()) {
                bs.body.ports.push_back({bs.body.net(ch.net).name, dirOf(p.mode), ch.net});
                pieces.push_back({k, off, ch.width});
            }
            off += ch.width;
        }
    }
    elaborateDeclarativePart(*entityScope, entity.decls, ectx);

    Scope* as = newScope(entityScope, entity.name.text + "(" + arch.name.text + ")");
    as->workLibrary = lib;
    applyContext(*as, arch.context, lib);
    Ctx actx;
    actx.scope = as;
    elaborateDeclarativePart(*as, arch.decls, actx);
    {
        auto savedShared = std::move(sharedMem_); // a body elaborated inside another one
        sharedMem_.clear();
        findSharedMemories(arch.stmts, *as);
        elaborateConcurrent(arch.stmts, *as, selection);
        // the copies of writers that were not elaborated: constant 0 (the reads XOR them)
        for (const auto& [idx, m] : sharedMem_)
            for (std::size_t k = 1; k < m.copies.size(); ++k)
                if (!m.used[k])
                    for (const auto& ch : m.copies[k].chunks())
                        if (!ch.isConst())
                            body->body.connections.push_back({ir::SigSpec::net(ch.net, ch.width, ch.offset),
                                                              ir::SigSpec::constant(0, ch.width), ir::ConnKind::Assign,
                                                              srcLoc(arch.name.loc)});
        sharedMem_ = std::move(savedShared);
    }

    materializeInitialSignals();
    // inputs must not be driven inside
    bs.ed->finish(sink_, [](const std::vector<std::uint32_t>&) {});
    body = saved;
    frameObjects.swap(savedFrames);
    --depth_;
    const ir::ModuleId id = design_->addBody(std::move(bs.body));
    bodies_.emplace(bk, id);
    portPieces_[id.index()] = std::move(pieces);
    entityPorts_.emplace(id.index(), EntityPorts{ports, std::nullopt});
    return id;
}

// ---------------------------------------------------------------------------
// Concurrent statements
// ---------------------------------------------------------------------------

void Elaborator::validateConfigurationLabels(const std::vector<StmtPtr>& stmts, Scope& scope) {
    Ctx ctx;
    ctx.scope = &scope;
    for (const auto& binding : scope.componentBindings) {
        std::set<std::string> labels;
        for (const auto& label : binding.spec->labels) {
            if (!labels.insert(label.key).second) {
                error("VHDL-CONFIGURATION", "duplicate instance label '" + label.text + "' in configuration specification",
                      label.loc);
                continue;
            }
            const auto target = std::ranges::find_if(stmts, [&](const StmtPtr& stmt) {
                return stmt->label.key == label.key;
            });
            if (target == stmts.end() || (*target)->kind != StmtKind::Instance ||
                (*target)->unitKind != Stmt::UnitKind::Component || !(*target)->unit ||
                resolveComponent(*(*target)->unit, ctx) != binding.component) {
                error("VHDL-CONFIGURATION", "label '" + label.text + "' does not name an instance of component '" +
                                               binding.component->display + "' in this scope", label.loc);
            }
        }
    }
}

std::pair<const Scope::ComponentBinding*, const Scope::ComponentBinding*> Elaborator::componentBindings(
    const Stmt& instance, const Symbol& component, const Scope& scope) {
    const Scope::ComponentBinding* local = nullptr;
    const Scope::ComponentBinding* external = nullptr;
    for (const auto& binding : scope.componentBindings) {
        if (binding.component != &component)
            continue;
        const ConfigurationSpec& spec = *binding.spec;
        if (spec.selection == ConfigurationSpec::Selection::Labels &&
            std::ranges::find(spec.labels, instance.label.key, &Ident::key) == spec.labels.end())
            continue;
        auto*& chosen = binding.declaration ? external : local;
        if (chosen) {
            if (spec.selection != ConfigurationSpec::Selection::Others)
                error("VHDL-CONFIGURATION", "instance '" + body->prefix + instance.label.text +
                                               "' has overlapping configuration specifications", spec.loc,
                      {"earlier specification at " + toString(srcLoc(chosen->spec->loc))});
            continue;
        }
        chosen = &binding;
    }
    return {local, external};
}

void Elaborator::elaborateConcurrent(const std::vector<StmtPtr>& stmts, Scope& scope, ConfigurationSelection selection) {
    Scope* configurationScope = applyConfiguration(selection, scope, stmts);
    validateConfigurationLabels(stmts, scope);
    for (const auto& sp : stmts) {
        checkpoint();
        const Stmt& s = *sp;
        switch (s.kind) {
            case StmtKind::Process: lowerProcess(s, scope); break;
            case StmtKind::ConcAssign: lowerConcurrentAssign(s, scope); break;
            case StmtKind::ConcProcCall: {
                // [11.4] the equivalent process: sensitive to the signals the call
                // reads (process (all)), its body the same call as a sequential
                // statement (T80_ALU: AddSub(BusA(3 downto 0), ..., Q_v(3 downto 0), HalfCarry_v);)
                Stmt proc;
                proc.kind = StmtKind::Process;
                proc.loc = s.loc;
                proc.label = s.label;
                proc.sensitivityAll = true;
                auto call = std::make_unique<Stmt>();
                call->kind = StmtKind::ProcCall;
                call->loc = s.loc;
                call->call.reset(s.call.get()); // non-owning view, released below
                proc.body.push_back(std::move(call));
                lowerProcess(proc, scope);
                (void)proc.body.front()->call.release();
                break;
            }
            case StmtKind::Instance: elaborateInstance(s, scope); break;
            case StmtKind::Block: {
                const std::string blockName = body->prefix + s.label.text;
                Scope* bsc = newScope(&scope, s.label.text);
                Ctx caller;
                caller.scope = &scope;
                if (!bindGenericMap(s.generics, *bsc, "block '" + blockName + "'", s.genericMap, caller, s.loc) ||
                    (!s.ports.empty() && !elaborateBlockPorts(s, *bsc, caller, blockName)) ||
                    (s.cond && !elaborateBlockGuard(*s.cond, *bsc, caller, blockName)))
                    break;
                Ctx c;
                c.scope = bsc;
                const std::string savedPrefix = body->prefix;
                body->prefix = blockName + ".";
                elaborateDeclarativePart(*bsc, s.decls, c);
                elaborateConcurrent(s.body, *bsc, nestedConfiguration(selection, s));
                body->prefix = savedPrefix;
                break;
            }
            case StmtKind::ForGenerate: {
                Ctx c;
                c.scope = &scope;
                const Type* it = nullptr;
                auto r = discreteRange(*s.range, c, &it);
                if (!r)
                    break;
                if (r->length() > opts_.maxLoopIterations) {
                    error("VHDL-GENERATE", "generate '" + s.label.text + "' has too many iterations", s.loc);
                    break;
                }
                const std::string savedPrefix = body->prefix;
                const auto configurations = configurationScope
                    ? indexedConfigurations(*selection.block, s, *configurationScope, *r, it)
                    : std::vector<std::pair<const BlockConfiguration*, IntRange>>{};
                for (std::uint64_t k = 0; k < r->length(); ++k) {
                    checkpoint();
                    const std::int64_t v = r->indexAt(k);
                    Scope* gsc = newScope(&scope, s.label.text);
                    Symbol* var = newSymbol(SymKind::Constant, s.loopVar.key, s.loopVar.text, s.loopVar.loc);
                    var->type = it ? it : std_.integer;
                    var->value = makeConst(var->type, Value::integer(v));
                    gsc->add(var);
                    std::string idx = std::to_string(v);
                    if (var->type->kind == TypeKind::Enum && var->type->enumInfo &&
                        static_cast<std::size_t>(v) < var->type->enumInfo->display.size())
                        idx = var->type->enumInfo->display[static_cast<std::size_t>(v)];
                    body->prefix = savedPrefix + s.label.text + "[" + idx + "].";
                    Ctx gc;
                    gc.scope = gsc;
                    elaborateDeclarativePart(*gsc, s.decls, gc);
                    const auto match = std::ranges::find_if(configurations, [&](const auto& cfg) {
                        return cfg.second.contains(v);
                    });
                    const auto nested = match == configurations.end()
                        ? ConfigurationSelection{} : ConfigurationSelection{selection.declaration, match->first};
                    elaborateConcurrent(s.body, *gsc, nested);
                }
                body->prefix = savedPrefix;
                break;
            }
            case StmtKind::IfGenerate: {
                Ctx c;
                c.scope = &scope;
                for (const auto& b : s.branches) {
                    bool take = !b.cond;
                    if (b.cond) {
                        SVal v = eval(*b.cond, c, std_.boolean);
                        if (!v.valid())
                            break;
                        if (!v.known()) {
                            error("VHDL-GENERATE", "if-generate condition is not static", b.loc);
                            break;
                        }
                        take = v.value->i != 0;
                    }
                    if (!take)
                        continue;
                    Scope* gsc = newScope(&scope, s.label.text);
                    const std::string savedPrefix = body->prefix;
                    body->prefix += s.label.text + ".";
                    Ctx gc;
                    gc.scope = gsc;
                    elaborateDeclarativePart(*gsc, b.decls, gc);
                    const bool first = &b == &s.branches.front() && b.altLabel.empty();
                    elaborateConcurrent(b.body, *gsc, nestedConfiguration(selection, s, &b.altLabel, first));
                    body->prefix = savedPrefix;
                    break;
                }
                break;
            }
            case StmtKind::CaseGenerate: {
                Ctx c;
                c.scope = &scope;
                SVal sel = eval(*s.selector, c, nullptr);
                if (!sel.valid())
                    break;
                if (!sel.known()) {
                    error("VHDL-GENERATE", "case-generate expression is not static", s.loc);
                    break;
                }
                const CaseAlt* chosen = nullptr;
                for (const auto& a : s.caseAlts) {
                    for (const auto& ch : a.choices) {
                        if (ch->kind == ExprKind::Others) {
                            chosen = &a;
                            break;
                        }
                        if (ch->kind == ExprKind::Range) {
                            auto r = discreteRange(*ch, c);
                            if (r && sel.value->kind == Value::Kind::Int && r->contains(sel.value->i)) {
                                chosen = &a;
                                break;
                            }
                            continue;
                        }
                        SVal cv = eval(*ch, c, sel.type);
                        if (cv.known() && convert(cv, sel.type, c, ch->loc).value == sel.value) {
                            chosen = &a;
                            break;
                        }
                    }
                    if (chosen)
                        break;
                }
                if (!chosen)
                    break;
                Scope* gsc = newScope(&scope, s.label.text);
                const std::string savedPrefix = body->prefix;
                body->prefix += s.label.text + ".";
                Ctx gc;
                gc.scope = gsc;
                elaborateDeclarativePart(*gsc, chosen->decls, gc);
                elaborateConcurrent(chosen->body, *gsc, nestedConfiguration(selection, s, &chosen->altLabel, false));
                body->prefix = savedPrefix;
                break;
            }
            case StmtKind::ConcAssert:
            case StmtKind::Ignored:
            case StmtKind::Null: break;
            default: error("VHDL-STATEMENT", "sequential statement in a concurrent region", s.loc); break;
        }
    }
}

// ---------------------------------------------------------------------------
// Instances
// ---------------------------------------------------------------------------

namespace {

struct FormalPart {
    std::uint32_t offset = 0;
    std::uint32_t width = 0;
    const Type* type = nullptr;
};

} // namespace

std::vector<Elaborator::PortConnection> Elaborator::bindPorts(
    std::vector<PortSpec>& specs, const std::vector<Assoc>& map, Ctx& pctx, Scope& defaults,
    const std::string& instName, const std::string& owner, Loc loc, const Decl* component, Scope* componentGenerics,
    std::map<int, BitMask>* bindingCoverage, std::optional<PortMap> incremental, bool blockMap) {
    const bool checkPortTypeAndMode = bindingCoverage || blockMap;
    struct PortAssociation {
        std::size_t port = 0;
        const Expr* formal = nullptr; ///< partial formal (null: whole port)
        const Expr* actual = nullptr;
        const Type* formalConversion = nullptr;
        Loc loc;
        bool incremental;
    };
    std::vector<PortAssociation> assocs;
    std::vector<bool> mentioned(specs.size(), false);
    std::vector<std::string> positional;
    std::map<std::string, std::pair<const Expr*, Loc>> componentPorts;
    if (component) {
        for (const auto& p : component->ports)
            for (const auto& n : p.names) {
                positional.push_back(n.key);
                componentPorts.emplace(n.key, std::pair{p.init.get(), n.loc});
            }
    }
    else {
        for (const auto& p : specs)
            positional.push_back(p.key);
    }
    auto specIndex = [&](const std::string& key) -> std::optional<std::size_t> {
        for (std::size_t k = 0; k < specs.size(); ++k)
            if (specs[k].key == key)
                return k;
        return std::nullopt;
    };
    const int errorsBeforePortMap = errors_;
    const std::string orderError = "port association after a named association in '" + instName + "'";
    auto collect = [&](const std::vector<Assoc>& associations, Ctx& ctx, bool incrementalLayer) {
        std::size_t pos = 0;
        std::optional<Loc> firstNamed;
        for (const auto& a : associations) {
            if (!checkAssociationOrder(a, firstNamed, "VHDL-PORT-MAP", orderError))
                continue;
            std::string key;
            const Expr* partial = nullptr;
            const Type* formalConversion = nullptr;
            if (!a.formal) {
                if (pos >= positional.size()) {
                    error("VHDL-PORT-MAP", "too many ports in the port map of '" + instName + "'", a.loc);
                    continue;
                }
                key = positional[pos++];
            }
            else {
                const Expr* b = formalBase(a.formal.get());
                if (!b) {
                    unsupported("IR-UNSUPPORTED-PORT", "port association with this formal", a.loc);
                    continue;
                }
                key = b->ident.key;
                if (b != a.formal.get())
                    partial = a.formal.get();
            }
            auto k = specIndex(key);
            if (!k) {
                // formal in a conversion: f(port) => actual
                if (a.formal && a.formal->kind == ExprKind::Call && a.formal->args.size() == 1 &&
                    a.formal->args[0].actual && a.formal->args[0].actual->kind == ExprKind::Simple &&
                    specIndex(a.formal->args[0].actual->ident.key)) {
                    // a type conversion between closely related array types (signed(q_a) =>
                    // x, SNES DSP.vhd) keeps the bits: the whole port
                    const auto conv = a.formal->prefix ? resolveName(*a.formal->prefix, ctx, true)
                                                       : std::vector<Symbol*>{};
                    if (!conv.empty() && conv.front()->kind == SymKind::Type && conv.front()->type &&
                        conv.front()->type->isArray()) {
                        k = specIndex(a.formal->args[0].actual->ident.key);
                        partial = nullptr;
                        formalConversion = conv.front()->type;
                    }
                    else {
                        unsupported("IR-UNSUPPORTED-PORT",
                                    "conversion function in the formal part of a port association", a.loc);
                        continue;
                    }
                }
            }
            if (!k) {
                error("VHDL-PORT-MAP", owner + " has no port '" + key + "'", a.loc);
                continue;
            }
            const Expr* actual = a.actual.get();
            if (actual && actual->kind == ExprKind::Open)
                actual = nullptr;
            if (actual && actual->kind == ExprKind::Inertial)
                actual = actual->lhs.get();
            mentioned[*k] = true;
            assocs.push_back({*k, partial, actual, formalConversion, a.loc, incrementalLayer});
        }
    };
    collect(map, pctx, false);
    Ctx incrementalCtx = pctx;
    if (incremental) {
        incrementalCtx.scope = &incremental->scope;
        collect(incremental->associations, incrementalCtx, true);
    }
    const bool resolvedPortMap = errors_ == errorsBeforePortMap;
    auto defaultDecl = [&](const PortSpec& p) {
        const auto local = componentPorts.find(p.key);
        return local == componentPorts.end() ? std::pair{p.defaultExpr, p.loc} : local->second;
    };
    // unconstrained formals take the actual's constraint
    for (const auto& as : assocs) {
        Ctx& source = as.incremental ? incrementalCtx : pctx;
        PortSpec& p = specs[as.port];
        if (as.formal || !as.actual || !p.type || p.type->isFullyConstrained())
            continue;
        const Type* at = nullptr;
        if (p.mode == Mode::In) {
            TypeSet ts = typesOf(*as.actual, source);
            if (ts.types.size() == 1)
                at = ts.types.front();
            if (!at || !at->isFullyConstrained()) {
                SVal v = eval(*as.actual, source, p.type);
                at = v.type;
            }
        }
        else {
            std::vector<Target> tg;
            if (!targets(*as.actual, source, tg, &at))
                at = nullptr;
        }
        if (at && at->isArray() && p.type->isArray() && at->isFullyConstrained()) {
            std::vector<IntRange> rs;
            for (const auto& r : at->indexRanges)
                rs.push_back(*r);
            p.type = types.constrainedArray(p.type, rs);
        }
    }

    // ---- actual bits per formal ----------------------------------------
    std::vector<PortConnection> connections(specs.size());
    for (std::size_t k = 0; k < specs.size(); ++k) {
        const std::uint32_t W = specs[k].type ? bitWidth(*specs[k].type).value_or(0) : 0;
        if (blockMap && W > kMaxObjectBits) {
            error("VHDL-TOO-WIDE", "port '" + specs[k].display + "' of " + owner + " has " +
                                      std::to_string(W) + " bits (more than " + std::to_string(kMaxObjectBits) + ")",
                  specs[k].loc);
            return {};
        }
        connections[k].bits = SigSpec::allX(W);
        connections[k].connected.assign(W, false);
    }
    std::function<std::optional<FormalPart>(const Expr&, const Type&, Ctx&)> part =
        [&](const Expr& e, const Type& type, Ctx& indexCtx) -> std::optional<FormalPart> {
        if (e.kind == ExprKind::Simple)
            return FormalPart{0, bitWidth(type).value_or(0), &type};
        if (e.kind == ExprKind::Selected) {
            auto b = part(*e.prefix, type, indexCtx);
            if (!b || b->type->kind != TypeKind::Record)
                return std::nullopt;
            std::uint32_t off = 0;
            for (std::size_t f = b->type->fields.size(); f-- > 0;) {
                const auto fw = bitWidth(*b->type->fields[f].type).value_or(0);
                if (b->type->fields[f].key == e.ident.key)
                    return FormalPart{b->offset + off, fw, b->type->fields[f].type};
                off += fw;
            }
            return std::nullopt;
        }
        if (e.kind == ExprKind::Call && e.args.size() == 1 && e.args[0].actual) {
            auto b = part(*e.prefix, type, indexCtx);
            if (!b || !b->type->isArray() || b->type->indexRanges.size() != 1 || !b->type->indexRanges[0])
                return std::nullopt;
            const IntRange& r = *b->type->indexRanges[0];
            const std::uint32_t ew = bitWidth(*b->type->element).value_or(0);
            const std::uint64_t len = r.length();
            const Expr& ix = *e.args[0].actual;
            if (ix.kind == ExprKind::Range || ix.kind == ExprKind::Attribute || ix.kind == ExprKind::Subtype) {
                auto sr = discreteRange(ix, indexCtx);
                if (!sr || sr->isNull() || !r.contains(sr->low()) || !r.contains(sr->high()) ||
                    (checkPortTypeAndMode && sr->ascending != r.ascending))
                    return std::nullopt;
                const std::uint64_t p1 = r.positionOf(sr->left);
                const std::uint64_t p2 = r.positionOf(sr->right);
                const std::uint64_t hiPos = std::max(p1, p2);
                const std::uint64_t n = sr->length();
                return FormalPart{b->offset + static_cast<std::uint32_t>((len - 1 - hiPos) * ew),
                                  static_cast<std::uint32_t>(n * ew), types.constrainedArray(b->type, {*sr})};
            }
            auto v = constInt(ix, indexCtx);
            if (!v || !r.contains(*v))
                return std::nullopt;
            const std::uint64_t ps = r.positionOf(*v);
            return FormalPart{b->offset + static_cast<std::uint32_t>((len - 1 - ps) * ew), ew, b->type->element};
        }
        return std::nullopt;
    };
    const auto keepsPortBits = [](const Type& from, const Type& to, std::uint32_t width) {
        return closelyRelatedArrays(from, to) && (!to.isFullyConstrained() || bitWidth(to) == width);
    };
    std::vector<std::vector<AssociatedRange>> associated(specs.size());
    std::vector<std::vector<AssociatedRange>> incrementalRanges(incremental ? specs.size() : 0);
    std::vector<std::vector<AssociatedRange>> primaryConnected(incremental ? specs.size() : 0);
    for (const auto& as : assocs) {
        Ctx& source = as.incremental ? incrementalCtx : pctx;
        Ctx indexCtx = source;
        if (blockMap)
            indexCtx.scope = &defaults;
        if (checkPortTypeAndMode)
            indexCtx.constOnly = true;
        const PortSpec& p = specs[as.port];
        if (!p.type || !bitWidth(*p.type))
            continue;
        FormalPart fp{0, bitWidth(*p.type).value_or(0), p.type};
        if (as.formal) {
            auto r = part(*as.formal, *p.type, indexCtx);
            if (!r) {
                unsupported("IR-UNSUPPORTED-PORT", "partial association of port '" + p.display + "'", as.loc);
                connections[as.port].bad = true;
                continue;
            }
            fp = *r;
        }
        auto& ranges = as.incremental ? incrementalRanges[as.port] : associated[as.port];
        if (const auto earlier = recordAssociationRange(ranges, fp.offset, fp.width, as.loc)) {
            error("VHDL-PORT-MAP", "overlapping associations for port '" + p.display + "' of '" + instName + "'",
                  as.loc, {"first overlapping association at " + toString(srcLoc(*earlier))});
            connections[as.port].bad = true;
            continue;
        }
        if (as.incremental && fp.width != 0) {
            const auto& prior = primaryConnected[as.port];
            const auto conflict = std::ranges::find_if(prior, [&](const AssociatedRange& range) {
                return fp.offset < range.end && range.first < fp.offset + fp.width;
            });
            if (conflict != prior.end()) {
                error("VHDL-PORT-MAP", "incremental binding cannot reconnect port '" + p.display + "' of '" +
                                          instName + "'", as.loc,
                      {"primary association at " + toString(srcLoc(conflict->location))});
                connections[as.port].bad = true;
                continue;
            }
        }
        if (!as.actual) {
            const auto [defaultExpr, declaration] = defaultDecl(p);
            if (!incremental && p.mode == Mode::In && !defaultExpr) {
                error("VHDL-PORT-MAP", "input port '" + p.display + "' of '" + instName +
                                          "' has no default for an association to open",
                      as.loc, {"port declared at " + toString(srcLoc(declaration))});
                connections[as.port].bad = true;
            }
            continue;
        }
        SigSpec bits;
        const Type* mappedType = fp.type;
        if (checkPortTypeAndMode && as.formalConversion) {
            if ((p.mode != Mode::Out && p.mode != Mode::Buffer) ||
                !keepsPortBits(*fp.type, *as.formalConversion, fp.width)) {
                const std::string description = blockMap ? "port '" + p.display + "' of " + owner
                    : "entity port '" + p.display + "' in the binding of '" + instName + "'";
                unsupported("IR-UNSUPPORTED-PORT", "conversion on " + description, as.loc);
                connections[as.port].bad = true;
                continue;
            }
            mappedType = as.formalConversion;
        }
        const Expr* actualPort = as.actual;
        const Type* actualConversion = nullptr;
        if (bindingCoverage && p.mode == Mode::In && as.actual->kind == ExprKind::Call &&
            as.actual->args.size() == 1 && !as.actual->args.front().formal) {
            const auto prefix = resolveName(*as.actual->prefix, source, true);
            if (!prefix.empty() && prefix.front()->kind == SymKind::Type) {
                actualPort = as.actual->args.front().actual.get();
                actualConversion = prefix.front()->type;
            }
        }
        const Expr* actualBase = bindingCoverage ? formalBase(actualPort) : nullptr;
        const auto* local = actualBase ? source.scope->local(actualBase->ident.key) : nullptr;
        auto coverage = local ? bindingCoverage->find(local->front()->object)
                              : std::map<int, BitMask>::iterator{};
        if (local && coverage != bindingCoverage->end()) {
            // A component actual already carries the proper instance bits (or
            // defaults). Compose the two maps without introducing IR drivers.
            const Object& port = object(coverage->first);
            const auto actualPart = part(*actualPort, *port.type, indexCtx);
            if (!actualPart) {
                unsupported("IR-UNSUPPORTED-PORT", "non-static or unsupported selection of component port '" +
                                port.name + "' in the binding of '" + instName + "'", as.loc);
                connections[as.port].bad = true;
                continue;
            }
            if (actualConversion && !keepsPortBits(*actualPart->type, *actualConversion, actualPart->width)) {
                unsupported("IR-UNSUPPORTED-PORT", "conversion on component port '" + port.name +
                                "' in the binding of '" + instName + "'", as.loc);
                connections[as.port].bad = true;
                continue;
            }
            const Type* actualType = actualConversion ? actualConversion : actualPart->type;
            if (&actualType->baseType() != &mappedType->baseType() ||
                (p.mode != Mode::In && port.mode == Mode::In)) {
                error("VHDL-PORT-MAP", "incompatible mode or type for component port '" + port.name +
                                          "' and entity port '" + p.display + "' of '" + instName + "'", as.loc);
                connections[as.port].bad = true;
                continue;
            }
            bits = port.storage.extract(actualPart->offset, actualPart->width);
            if (bits.width() == fp.width)
                std::fill_n(coverage->second.begin() + actualPart->offset, actualPart->width, true);
        }
        else if (p.mode == Mode::In) {
            SVal v = eval(*as.actual, source, fp.type);
            if (!v.valid()) {
                connections[as.port].bad = true;
                continue;
            }
            v = convert(v, fp.type, source, as.loc);
            if (!v.valid()) {
                connections[as.port].bad = true;
                continue;
            }
            bits = bitsOf(v, as.loc);
        }
        else {
            std::vector<Target> tg;
            const Type* tt = nullptr;
            if (!targets(*as.actual, source, tg, &tt)) {
                connections[as.port].bad = true;
                continue;
            }
            if (checkPortTypeAndMode && tt && &tt->baseType() != &mappedType->baseType()) {
                const std::string description = blockMap ? "port '" + p.display + "' of " + owner
                    : "entity port '" + p.display + "' of '" + instName + "'";
                error("VHDL-PORT-MAP", "incompatible actual type for " + description, as.loc);
                connections[as.port].bad = true;
                continue;
            }
            bool ok = true;
            for (auto it = tg.rbegin(); it != tg.rend(); ++it) {
                if (it->dynamic) {
                    ok = false;
                    break;
                }
                const Object& o = object(it->object);
                if (o.implicitGuard || (!bindingCoverage && o.isPort && (o.mode == Mode::In || o.mode == Mode::Linkage))) {
                    error("VHDL-PORT-MAP", "port '" + p.display + "' of '" + instName +
                                              "' cannot drive port '" + o.name + "'", as.loc);
                    connections[as.port].bad = true;
                    break;
                }
                if (!o.isSignal || o.storage.empty() || (bindingCoverage && o.mode == Mode::In)) {
                    ok = false;
                    break;
                }
                bits.append(o.storage.extract(it->offset, it->width));
            }
            if (connections[as.port].bad)
                continue;
            if (!ok) {
                unsupported("IR-UNSUPPORTED-PORT",
                            "output port '" + p.display + "' of '" + instName + "' connected to an unsupported expression",
                            as.loc);
                connections[as.port].bad = true;
                continue;
            }
        }
        if (bits.width() != fp.width) {
            error("VHDL-LENGTH", "port '" + p.display + "' has " + std::to_string(fp.width) +
                                     " bit(s), its actual has " + std::to_string(bits.width()),
                  as.loc);
            connections[as.port].bad = true;
            continue;
        }
        if (incremental && !as.incremental)
            recordAssociationRange(primaryConnected[as.port], fp.offset, fp.width, as.loc);
        connections[as.port].bits = connections[as.port].bits.replaced(fp.offset, bits);
        for (std::uint32_t i = 0; i < fp.width; ++i)
            connections[as.port].connected[fp.offset + i] = true;
    }
    // Individually associated inputs must cover the formal. Explicitly open
    // parts take the corresponding bits of the declaration's default.
    for (std::size_t k = 0; k < specs.size(); ++k) {
        const PortSpec& p = specs[k];
        if (p.mode != Mode::In || connections[k].bad)
            continue;
        const auto [defaultExpr, declaration] = defaultDecl(p);
        if (resolvedPortMap && !mentioned[k] && !defaultExpr) {
            error("VHDL-PORT-MAP", "required input port '" + p.display + "' of '" + instName + "' is unassociated",
                  loc, {"port declared at " + toString(srcLoc(declaration))});
            continue;
        }
        const auto& ranges = associated[k];
        const auto width = connections[k].bits.width();
        auto covered = std::accumulate(ranges.begin(), ranges.end(), std::uint32_t{0},
                                       [](std::uint32_t count, const AssociatedRange& range) {
                                           return count + range.end - range.first;
                                       });
        Loc coverageLoc = ranges.empty() ? loc : ranges.front().location;
        if (incremental) {
            const auto& additions = incrementalRanges[k];
            if (ranges.empty() && !additions.empty())
                coverageLoc = additions.front().location;
            for (const auto& addition : additions) {
                covered += addition.end - addition.first;
                for (const auto& primary : ranges) {
                    const auto first = std::max(primary.first, addition.first);
                    const auto end = std::min(primary.end, addition.end);
                    if (first < end)
                        covered -= end - first;
                }
            }
        }
        if (covered != 0 && covered != width) {
            error("VHDL-PORT-MAP", "partial associations for input port '" + p.display + "' of '" + instName +
                                      "' cover " + std::to_string(covered) + " of " + std::to_string(width) + " bits",
                  coverageLoc, {"port declared at " + toString(srcLoc(declaration))});
            connections[k].bad = true;
            continue;
        }
        if (incremental && !defaultExpr &&
            std::ranges::find(connections[k].connected, false) != connections[k].connected.end()) {
            error("VHDL-PORT-MAP", "input port '" + p.display + "' of '" + instName +
                                      "' remains open after incremental binding and has no default",
                  coverageLoc, {"port declared at " + toString(srcLoc(declaration))});
            connections[k].bad = true;
            continue;
        }
        if (!defaultExpr || !p.type)
            continue;
        auto& mask = connections[k].connected;
        auto unconnected = std::ranges::find(mask, false);
        if (unconnected == mask.end())
            continue;
        Scope* defaultScope = componentGenerics && defaultExpr != p.defaultExpr ? componentGenerics : &defaults;
        PortSpec defaultPort = p;
        defaultPort.defaultExpr = defaultExpr;
        defaultPort.loc = declaration;
        const SigSpec defaultBits = inputPortDefault(defaultPort, defaultScope);
        if (defaultBits.width() != width)
            continue;
        while (unconnected != mask.end()) {
            const auto nextConnected = std::find(unconnected, mask.end(), true);
            const auto offset = static_cast<std::uint32_t>(unconnected - mask.begin());
            const auto count = static_cast<std::uint32_t>(nextConnected - unconnected);
            connections[k].bits = connections[k].bits.replaced(offset, defaultBits.extract(offset, count));
            std::fill(unconnected, nextConnected, true);
            unconnected = std::find(nextConnected, mask.end(), false);
        }
    }

    return connections;
}

bool Elaborator::elaborateBlockPorts(const Stmt& block, Scope& scope, Ctx& caller, const std::string& name) {
    const std::string owner = "block '" + name + "'";
    const int before = errors_;
    auto specs = portSpecs(block.ports, &scope);
    if (errors_ != before)
        return false;
    const auto linkage = std::ranges::find(specs, Mode::Linkage, &PortSpec::mode);
    if (linkage != specs.end()) {
        unsupported("IR-UNSUPPORTED-BLOCK", "linkage port '" + linkage->display + "' of " + owner, linkage->loc);
        return false;
    }
    const auto connections = bindPorts(specs, block.portMap, caller, scope, name, owner, block.loc,
                                       nullptr, nullptr, nullptr, std::nullopt, true);
    if (errors_ != before || std::ranges::any_of(connections, &PortConnection::bad))
        return false;

    for (std::size_t k = 0; k < specs.size(); ++k) {
        const PortSpec& p = specs[k];
        if (!p.type || !p.type->isFullyConstrained()) {
            error("VHDL-UNCONSTRAINED", "port '" + p.display + "' of " + owner +
                                            " requires a constrained subtype or actual", p.loc);
            return false;
        }
        if (!bitWidth(*p.type)) {
            unsupported("IR-UNSUPPORTED-PORT", "unrepresentable port '" + p.display + "' of " + owner, p.loc);
            return false;
        }
        const auto& connected = connections[k].connected;
        const bool complete = std::ranges::all_of(connected, std::identity{});
        if (!complete && (p.mode == Mode::In || std::ranges::any_of(connected, std::identity{}))) {
            error("VHDL-PORT-MAP", "port '" + p.display + "' of " + owner + " is only partially connected", p.loc);
            return false;
        }
    }

    for (std::size_t k = 0; k < specs.size(); ++k) {
        const PortSpec& p = specs[k];
        const auto& connection = connections[k];
        const std::string portName = name + "." + p.display;
        const bool connected = std::ranges::any_of(connection.connected, std::identity{});
        int id;
        if (p.mode == Mode::InOut && connected) {
            // The connected formal reads the actual's effective value and
            // drives the same storage. Two directed edges would form a loop.
            Object port;
            port.name = portName;
            port.type = p.type;
            port.isSignal = true;
            port.storage = connection.bits;
            port.loc = p.loc;
            id = addObject(std::move(port));
        }
        else {
            SVal init;
            if (p.mode != Mode::In && p.defaultExpr) {
                Ctx defaults;
                defaults.scope = &scope;
                defaults.constOnly = true;
                init = eval(*p.defaultExpr, defaults, p.type);
            }
            id = createStorageObject(portName, p.type, true, Mode::None, p.loc, {}, init.valid() ? &init : nullptr);
            const auto& local = object(id).storage;
            if (connected && local.width() == connection.bits.width() && !local.empty()) {
                if (p.mode == Mode::In)
                    body->body.connections.push_back({local, connection.bits, ir::ConnKind::Assign, srcLoc(p.loc)});
                else
                    body->body.connections.push_back({connection.bits, local, ir::ConnKind::Assign, srcLoc(p.loc)});
            }
        }
        object(id).isPort = true;
        object(id).mode = p.mode;
        object(id).guardedSignal = p.guardedSignal;
        if (p.guardedSignal)
            unsupported("IR-UNSUPPORTED-GUARDED", "guarded port '" + portName + "'", p.loc);
        Symbol* s = newSymbol(SymKind::Signal, p.key, p.display, p.loc);
        s->type = p.type;
        s->object = id;
        scope.add(s);
    }
    return errors_ == before;
}

bool Elaborator::elaborateBlockGuard(const Expr& condition, Scope& scope, Ctx& caller, const std::string& name) {
    const int before = errors_;
    const SVal value = eval(condition, caller, std_.boolean);
    if (!value.valid() || errors_ != before)
        return false;
    if (value.type->baseTag() != TypeTag::Boolean) {
        error("VHDL-GUARD", "block guard condition must have type BOOLEAN", condition.loc);
        return false;
    }
    const SigSpec bits = bitsOf(value, condition.loc);
    const std::string signalName = name + ".GUARD";
    int id;
    if (value.known()) {
        Object constantGuard;
        constantGuard.name = signalName;
        constantGuard.type = std_.boolean;
        constantGuard.isSignal = true;
        constantGuard.storage = bits;
        constantGuard.loc = condition.loc;
        id = addObject(std::move(constantGuard));
    }
    else {
        id = createStorageObject(signalName, std_.boolean, true, Mode::None, condition.loc, {}, nullptr);
        body->body.connections.push_back({object(id).storage, bits, ir::ConnKind::Assign, srcLoc(condition.loc)});
    }
    object(id).implicitGuard = true;
    Symbol* guard = newSymbol(SymKind::Signal, "guard", "GUARD", condition.loc);
    guard->type = std_.boolean;
    guard->object = id;
    scope.add(guard);
    return true;
}

std::optional<std::vector<Elaborator::PortConnection>> Elaborator::bindConfigurationPorts(
    std::vector<PortSpec>& specs, const Stmt& instance, Ctx& caller, const Scope::ComponentBinding& binding,
    Scope& componentGenerics, Scope& entityGenerics, const std::string& instanceName, const std::string& entityName,
    const Scope::ComponentBinding* incremental) {
    const int before = errors_;
    const std::string componentName = "component '" + binding.component->display + "'";
    auto localPorts = portSpecs(binding.component->component->ports, &componentGenerics);
    auto local = bindPorts(localPorts, instance.portMap, caller, componentGenerics, instanceName,
                           componentName, instance.loc);
    if (errors_ != before || std::ranges::any_of(local, &PortConnection::bad))
        return std::nullopt;

    Ctx ctx;
    ctx.scope = bindingScope(binding, componentGenerics);

    std::map<int, BitMask> coverage;
    for (std::size_t k = 0; k < localPorts.size(); ++k) {
        const PortSpec& p = localPorts[k];
        if (!p.type || !bitWidth(*p.type)) {
            unsupported("IR-UNSUPPORTED-PORT", "unrepresentable component port '" + p.display +
                            "' in the binding of '" + instanceName + "'", p.loc);
            return std::nullopt;
        }
        Object port;
        port.name = p.display;
        port.type = p.type;
        port.isSignal = true;
        port.mode = p.mode;
        port.loc = p.loc;
        port.storage = std::move(local[k].bits);
        const auto& connected = local[k].connected;
        if (p.mode != Mode::In && std::ranges::find(connected, false) != connected.end()) {
            // An open component output can still connect two entity ports
            // to each other within this instance.
            const int internal = createStorageObject(instanceName + "$binding$" + p.display, p.type,
                                                     true, Mode::None, p.loc, {}, nullptr);
            const auto& storage = object(internal).storage;
            auto first = std::ranges::find(connected, false);
            while (first != connected.end()) {
                const auto next = std::find(first, connected.end(), true);
                const auto offset = static_cast<std::uint32_t>(first - connected.begin());
                const auto width = static_cast<std::uint32_t>(next - first);
                port.storage = port.storage.replaced(offset, storage.extract(offset, width));
                first = std::find(next, connected.end(), false);
            }
        }
        Symbol* s = newSymbol(SymKind::Signal, p.key, p.display, p.loc);
        s->type = p.type;
        s->object = addObject(std::move(port));
        ctx.scope->add(s);
        coverage.emplace(s->object, BitMask(connected.size(), false));
    }

    std::vector<Assoc> implicitMap;
    if (binding.spec->portMap.empty()) {
        for (const auto& port : binding.component->component->ports)
            for (const auto& name : port.names)
                implicitMap.push_back({interfaceNameExpr(name), interfaceNameExpr(name), name.loc});
    }
    std::optional<PortMap> additions;
    if (incremental && !incremental->spec->portMap.empty())
        additions.emplace(PortMap{incremental->spec->portMap, *bindingScope(*incremental, *ctx.scope)});
    const auto& map = implicitMap.empty() ? binding.spec->portMap : implicitMap;
    auto connections = bindPorts(specs, map, ctx, entityGenerics, instanceName,
                                 entityName, binding.spec->loc, nullptr, nullptr, &coverage, additions);
    if (errors_ != before || std::ranges::any_of(connections, &PortConnection::bad))
        return std::nullopt;
    for (const auto& [id, bits] : coverage) {
        const auto count = static_cast<std::size_t>(std::ranges::count(bits, true));
        if (count != bits.size()) {
            const Object& port = object(id);
            error("VHDL-PORT-MAP", "configuration of '" + instanceName + "' maps " + std::to_string(count) +
                                      " of " + std::to_string(bits.size()) + " bits of component port '" +
                                      port.name + "'", binding.spec->loc,
                  {"component port declared at " + toString(srcLoc(port.loc))});
        }
    }
    if (errors_ != before)
        return std::nullopt;
    return connections;
}

void Elaborator::elaborateInstance(const Stmt& s, Scope& scope) {
    const std::string instName = body->prefix + s.label.text;
    Ctx pctx;
    pctx.scope = &scope;

    // ---- what is instantiated ----------------------------------------
    std::string libName = scope.workLibrary;
    std::string unitKey;
    std::string unitText;
    const Expr* u = s.unit.get();
    if (u && u->kind == ExprKind::Selected) {
        if (u->prefix->kind == ExprKind::Simple) {
            libName = u->prefix->ident.key == "work" ? scope.workLibrary : u->prefix->ident.key;
        }
        unitKey = u->ident.key;
        unitText = u->ident.text;
    }
    else if (u) {
        unitKey = u->ident.key;
        unitText = u->ident.text;
    }
    const Decl* component = nullptr;
    const Symbol* componentDecl = nullptr;
    const Scope::ComponentBinding* configurationBinding = nullptr;
    const Scope::ComponentBinding* incrementalBinding = nullptr;
    const ConfigurationSpec* configured = nullptr;
    const DesignUnit* entity = nullptr;
    const DesignUnit* arch = nullptr;
    ConfigurationSelection selection;
    const Ident* architecture = &s.architecture;
    std::string entityLib = libName;
    switch (s.unitKind) {
        case Stmt::UnitKind::Entity: {
            LibraryUnits* l = library(libName);
            if (l)
                if (auto it = l->entities.find(unitKey); it != l->entities.end())
                    entity = it->second;
            break;
        }
        case Stmt::UnitKind::Component: {
            componentDecl = u ? resolveComponent(*u, pctx) : nullptr;
            if (componentDecl) {
                component = componentDecl->component;
                const auto [local, external] = componentBindings(s, *componentDecl, scope);
                configurationBinding = local;
                if (external) {
                    selection = {external->declaration, external->spec->block.get()};
                    if (external->spec->hasBinding()) {
                        if (local)
                            incrementalBinding = external;
                        else
                            configurationBinding = external;
                    }
                }
                if (configurationBinding)
                    configured = configurationBinding->spec;
            }
            if (!component)
                warn("VHDL-COMPONENT", "component '" + unitText + "' is not declared; binding by name", s.loc);
            if (!configured) {
                entity = componentDecl ? defaultComponentEntity(*componentDecl, scope, entityLib)
                                       : findEntity(scope.workLibrary, unitKey, &entityLib);
                break;
            }
            if (configured->aspect == ConfigurationSpec::Aspect::None) {
                error("VHDL-CONFIGURATION", "a configuration without a primary binding requires an explicit entity aspect",
                      configured->loc);
                return;
            }
            const auto* increment = incrementalBinding ? incrementalBinding->spec : nullptr;
            auto invalidIncrement = [&] {
                error("VHDL-CONFIGURATION", "incremental binding of '" + instName +
                                               "' must retain the primary entity and architecture or configuration",
                      increment->loc, {"primary binding at " + toString(srcLoc(configured->loc))});
            };
            if (increment && (configured->aspect == ConfigurationSpec::Aspect::Open ||
                  (increment->aspect != ConfigurationSpec::Aspect::None && increment->aspect != configured->aspect))) {
                invalidIncrement();
                return;
            }
            if (configured->aspect == ConfigurationSpec::Aspect::Open) {
                if (!configured->genericMap.empty() || !configured->portMap.empty() || selection.block) {
                    error("VHDL-CONFIGURATION", "maps and nested blocks require a bound component",
                          configured->loc);
                    return;
                }
                break;
            }
            if (configured->aspect == ConfigurationSpec::Aspect::Configuration) {
                if (selection.block) {
                    error("VHDL-CONFIGURATION", "a configuration reference cannot also specify an architecture block",
                          selection.block->loc);
                    return;
                }
                const auto* declaration = referencedConfiguration(*configured->unit, *configurationBinding->actualScope);
                if (!declaration)
                    return;
                if (increment && increment->unit &&
                    referencedConfiguration(*increment->unit, *incrementalBinding->actualScope) != declaration) {
                    invalidIncrement();
                    return;
                }
                std::tie(entity, arch) = configurationTarget(*declaration);
                if (!entity)
                    return;
                entityLib = declaration->library;
                selection = {declaration, declaration->configuration.get()};
                break;
            }

            entity = configuredEntity(*configured->unit, *configurationBinding->actualScope);
            if (!entity)
                return;
            if (increment && increment->unit &&
                (increment->architecture.key != configured->architecture.key ||
                 configuredEntity(*increment->unit, *incrementalBinding->actualScope) != entity)) {
                invalidIncrement();
                return;
            }
            entityLib = entity->library;
            architecture = &configured->architecture;
            break;
        }
        case Stmt::UnitKind::Configuration: {
            if (!u)
                return;
            const auto* declaration = referencedConfiguration(*u, scope);
            if (!declaration)
                return;
            std::tie(entity, arch) = configurationTarget(*declaration);
            if (!entity)
                return;
            entityLib = declaration->library;
            selection = {declaration, declaration->configuration.get()};
            break;
        }
    }
    if (entity && !arch) {
        if (!architecture->empty()) {
            arch = namedArchitecture(*entity, architecture->key);
            if (!arch)
                error("VHDL-ARCHITECTURE", "entity '" + entity->name.text + "' has no architecture '" +
                                               architecture->text + "'",
                      configured ? architecture->loc : s.loc);
        }
        else {
            arch = defaultArchitecture(entityLib, *entity);
            if (!arch)
                warn("VHDL-ARCHITECTURE", "entity '" + entity->name.text + "' has no architecture", s.loc);
        }
    }
    if (selection.block && !arch) {
        error("VHDL-CONFIGURATION", "a block configuration requires a bound entity and architecture", selection.block->loc);
        return;
    }
    if (arch && !configurationMatchesArchitecture(selection, *arch))
        return;
    if (selection.block && selection.block->parent) {
        const auto [it, inserted] = body->configuredArchitectures.try_emplace(selection.block, arch);
        if (!inserted && it->second != arch) {
            error("VHDL-CONFIGURATION", "the component instances in a block configuration must bind to the same architecture",
                  selection.block->loc);
            return;
        }
    }
    if (!entity && !configured && opts_.resolveForeign) {
        if (auto it = opts_.foreignModules.find(unitKey); it != opts_.foreignModules.end()) {
            const auto& candidates = it->second;
            if (candidates.size() > 1) {
                std::vector<std::string> notes;
                for (const auto& d : candidates)
                    notes.push_back(d.kind + " '" + d.name + "' declared at " + toString(d.location));
                notes.emplace_back("Use a uniquely named Verilog wrapper or supply only the intended definition.");
                error("FE-MIXED-AMBIGUOUS", "instance '" + instName + "' of '" + unitText +
                      "' matches multiple Verilog definitions ignoring case", s.loc, std::move(notes));
                return;
            }
            elaborateForeignInstance(s, scope, candidates.front().name, componentDecl);
            return;
        }
        if (!unitKey.empty() && opts_.unresolvedForeignModule)
            opts_.unresolvedForeignModule(unitKey);
    }
    if (!entity || !arch) {
        const bool leftOpen = configured && configured->aspect == ConfigurationSpec::Aspect::Open;
        const std::string unresolved = leftOpen
            ? "instance '" + instName + "' left open by configuration specification"
            : "instance '" + instName + "' of unknown entity/component '" + unitText + "'";
        if (!opts_.blackBoxUnknownModules) {
            error("IR-UNRESOLVED-INSTANCE", unresolved, s.loc,
                  {"Supply the missing HDL implementation or select Black box in the project settings."});
            return;
        }
        if (!component)
            body->initialWritesUnverified = true;
        ir::ChildInstance ci;
        ci.name = instName;
        ci.definition = unitText.empty() ? "?" : unitText;
        ci.opaqueDefinition = ci.definition;
        ci.loc = srcLoc(s.loc);
        // Preserve the interface of a component or an entity without an
        // architecture. Only declared outputs are bound as known drivers.
        const auto* ports = component ? &component->ports : entity ? &entity->ports : nullptr;
        std::vector<std::pair<std::string, Mode>> formals;
        if (ports)
            for (const auto& p : *ports)
                for (const auto& n : p.names)
                    formals.emplace_back(n.key, p.mode == Mode::None ? Mode::In : p.mode);
        for (std::size_t pos = 0; pos < s.portMap.size(); ++pos) {
            const auto& a = s.portMap[pos];
            if (!a.actual || a.actual->kind == ExprKind::Open)
                continue;
            ir::PortBinding pb;
            if (!ports) {
                // Without formal types, record directly visible signals. The
                // shared IR preserves their unknown direction.
                if (a.actual->kind != ExprKind::Simple || (a.formal && a.formal->kind != ExprKind::Simple))
                    continue;
                const auto actualSymbols = resolveName(*a.actual, pctx, true);
                if (actualSymbols.size() != 1 || actualSymbols.front()->kind != SymKind::Signal ||
                    actualSymbols.front()->object < 0)
                    continue;
                pb.port = a.formal ? a.formal->ident.key : "#" + std::to_string(pos + 1);
                pb.actual = object(actualSymbols.front()->object).storage;
                if (!pb.actual.empty())
                    ci.ports.push_back(std::move(pb));
                continue;
            }
            auto formal = formals.end();
            if (!a.formal && pos < formals.size())
                formal = formals.begin() + static_cast<std::ptrdiff_t>(pos);
            else if (a.formal && a.formal->kind == ExprKind::Simple)
                formal = std::ranges::find(formals, a.formal->ident.key, &std::pair<std::string, Mode>::first);
            if (formal == formals.end()) {
                body->initialWritesUnverified = true;
                continue;
            }
            pb.port = formal->first;
            if (formal->second == Mode::In) {
                // Names can be evaluated without the black box's formal type.
                const auto k = a.actual->kind;
                if (k != ExprKind::Simple && k != ExprKind::Selected && k != ExprKind::Call)
                    continue;
                const auto v = eval(*a.actual, pctx, nullptr);
                if (!v.valid())
                    continue;
                pb.dir = ir::PortDir::In;
                pb.actual = bitsOf(v, a.actual->loc);
            }
            else if (formal->second == Mode::Out || formal->second == Mode::Buffer || formal->second == Mode::InOut) {
                std::vector<Target> tg;
                if (!targets(*a.actual, pctx, tg) || tg.size() != 1 || tg.front().dynamic || tg.front().object < 0) {
                    body->initialWritesUnverified = true;
                    continue;
                }
                const Target& t = tg.front();
                const ir::SigSpec& storage = object(t.object).storage;
                if (t.offset + t.width > storage.width() || t.width == 0) {
                    body->initialWritesUnverified = true;
                    continue;
                }
                pb.dir = formal->second == Mode::InOut ? ir::PortDir::InOut : ir::PortDir::Out;
                body->initialWritesUnverified |= pb.dir == ir::PortDir::InOut;
                pb.actual = storage.extract(t.offset, t.width);
            }
            else {
                body->initialWritesUnverified |= formal->second != Mode::None;
                continue;
            }
            if (!pb.actual.empty())
                ci.ports.push_back(std::move(pb));
        }
        body->body.children.push_back(std::move(ci));
        if (design_)
            design_->unsupported.push_back({"IR-UNRESOLVED-INSTANCE", body->body.name,
                                            unresolved,
                                            srcLoc(s.loc)});
        warn("IR-UNRESOLVED-INSTANCE", unresolved + " (treated as a black box)", s.loc);
        return;
    }

    // ---- generics ------------------------------------------------------
    std::string canon;
    std::string params;
    const auto [gs, componentGenerics] =
        bindGenerics(*entity, entityLib, &s.genericMap, componentDecl, &pctx, s.loc, canon, params,
                     configurationBinding, incrementalBinding);
    if (!gs)
        return;
    auto specs = portSpecs(entity->ports, gs);
    const std::string entityName = "entity '" + entity->name.text + "'";
    const bool explicitPorts = (configured && !configured->portMap.empty()) ||
                               (incrementalBinding && !incrementalBinding->spec->portMap.empty());
    auto connections = explicitPorts
        ? bindConfigurationPorts(specs, s, pctx, *configurationBinding, *componentGenerics, *gs, instName, entityName,
                                 incrementalBinding)
        : std::optional{bindPorts(specs, s.portMap, pctx, *gs, instName, entityName, s.loc, component, componentGenerics)};
    if (!connections)
        return;

    const ir::ModuleId cid = bodyFor(*entity, *arch, entityLib, gs, specs, canon, params, s.loc, selection);
    if (!cid.valid())
        return;

    ir::ChildInstance ci;
    ci.name = instName;
    ci.definition = entity->name.text;
    ci.body = cid;
    ci.loc = srcLoc(s.loc);
    ci.attrs = labelAttributes(scope, s.label.key);
    const auto& childPorts = design_->body(cid).ports;
    const auto& pieces = portPieces_[cid.index()];
    for (std::size_t k = 0; k < childPorts.size() && k < pieces.size(); ++k) {
        const PortPiece& pc = pieces[k];
        ir::PortBinding pb;
        pb.port = childPorts[k].name;
        pb.dir = childPorts[k].dir;
        pb.childNet = childPorts[k].net;
        if (pc.port < connections->size()) {
            const auto& connection = (*connections)[pc.port];
            if (!connection.bad && pc.offset + pc.width <= connection.connected.size() &&
                std::any_of(connection.connected.begin() + pc.offset,
                            connection.connected.begin() + pc.offset + pc.width, [](bool bit) { return bit; }))
                pb.actual = connection.bits.extract(pc.offset, pc.width);
        }
        ci.ports.push_back(std::move(pb));
    }
    body->body.children.push_back(std::move(ci));
}

// ---------------------------------------------------------------------------
// Top level
// ---------------------------------------------------------------------------

namespace {

frontend::InstanceInfo makeInfo(const ir::Design& d, ir::InstanceId id) {
    const auto& n = d.instance(id);
    frontend::InstanceInfo info;
    info.name = n.name;
    info.definition = d.body(n.body).name;
    info.hierPath = n.hierPath;
    if (n.parent.valid()) {
        const auto& pb = d.body(d.instance(n.parent).body);
        if (n.childIndex < pb.children.size())
            info.location = pb.children[n.childIndex].loc;
    }
    else {
        info.location = d.body(n.body).loc;
    }
    for (auto c : n.children)
        info.children.push_back(makeInfo(d, c));
    return info;
}

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

const DesignUnit* Elaborator::configurationTop(const std::string& name) const {
    const std::string key = lower(name);
    if (const auto dot = key.find('.'); dot != std::string::npos)
        return namedConfiguration(key.substr(0, dot), key.substr(dot + 1));
    if (const auto* unit = namedConfiguration("work", key))
        return unit;
    const DesignUnit* found = nullptr;
    for (const auto& [lib, units] : libraries) {
        if (const auto it = units.configurations.find(key); it != units.configurations.end()) {
            if (found)
                return nullptr; // library qualification is required
            found = it->second;
        }
    }
    return found;
}

bool Elaborator::hasConfigurationTop(const std::string& name) const {
    return configurationTop(name) != nullptr;
}

void Elaborator::collectInstantiated(const std::vector<StmtPtr>& stmts, const std::string& lib,
                                     std::set<std::string>& out) const {
    for (const auto& s : stmts) {
        if (s->kind == StmtKind::Instance && s->unit) {
            if (s->unitKind == Stmt::UnitKind::Configuration) {
                const Expr& name = *s->unit;
                const bool qualified = name.kind == ExprKind::Selected && name.prefix->kind == ExprKind::Simple &&
                                       name.prefix->ident.key != "work";
                if (const auto* declaration = namedConfiguration(qualified ? name.prefix->ident.key : lib,
                                                                  name.ident.key))
                    out.insert(declaration->entity.key);
            }
            else {
                out.insert(s->unit->ident.key);
            }
        }
        collectInstantiated(s->body, lib, out);
        for (const auto& b : s->branches)
            collectInstantiated(b.body, lib, out);
        for (const auto& a : s->caseAlts)
            collectInstantiated(a.body, lib, out);
    }
}

std::vector<ir::Attribute> Elaborator::labelAttributes(const Scope& scope, const std::string& label) const {
    for (const Scope* sc = &scope; sc; sc = sc->parent)
        if (auto it = sc->labelAttrs.find(label); it != sc->labelAttrs.end())
            return it->second;
    return {};
}

std::set<std::string> Elaborator::instantiatedNames() const {
    std::set<std::string> out;
    for (const auto& [ln, lib] : libraries)
        for (const auto& [k, archs] : lib.architectures)
            for (const DesignUnit* a : archs)
                collectInstantiated(a->stmts, ln, out);
    return out;
}

std::vector<frontend::DefinitionInfo> Elaborator::definitions() const {
    std::vector<frontend::DefinitionInfo> out;
    for (const auto& [ln, lib] : libraries)
        for (const auto& [k, e] : lib.entities)
            out.push_back({e->name.text, "entity", srcLoc(e->loc)});
    std::ranges::sort(out, [](const auto& a, const auto& b) { return a.name < b.name; });
    return out;
}

std::shared_ptr<ir::Design> Elaborator::run(frontend::ElaborationSummary& summary) {
    checkpoint();
    design_ = opts_.design ? opts_.design : std::make_shared<ir::Design>();
    summary.definitions = definitions();
    for (const ir::ModuleId id : elaborateTops())
        design_->addTop(id, opts_.cancellation);
    for (auto top : design_->tops)
        summary.topInstances.push_back(makeInfo(*design_, top));
    summary.instanceCount = design_->instances.size();
    return design_;
}

std::vector<ir::ModuleId> Elaborator::elaborateTops() {
    if (!design_)
        design_ = opts_.design ? opts_.design : std::make_shared<ir::Design>();
    std::vector<ir::ModuleId> result;
    // top selection
    struct Top {
        std::string lib;
        const DesignUnit* entity = nullptr;
        const DesignUnit* arch = nullptr;
        ConfigurationSelection configuration;
    };
    std::vector<Top> tops;
    if (const auto* declaration = configurationTop(opts_.top)) {
        const auto [entity, arch] = configurationTarget(*declaration);
        if (!entity)
            return result;
        tops.push_back({declaration->library, entity, arch, {declaration, declaration->configuration.get()}});
    }
    else if (!opts_.top.empty()) {
        std::string t = lower(opts_.top);
        std::string archName;
        if (auto p = t.find('('); p != std::string::npos && t.back() == ')') {
            archName = t.substr(p + 1, t.size() - p - 2);
            t = t.substr(0, p);
        }
        std::string libName;
        if (auto p = t.find('.'); p != std::string::npos) {
            libName = t.substr(0, p);
            t = t.substr(p + 1);
        }
        std::string found;
        const DesignUnit* e = findEntity(libName.empty() ? "work" : libName, t, &found);
        if (!e || (!libName.empty() && found != libName)) {
            sink_.report({"VHDL-TOP", Severity::Error, "top entity or configuration '" + opts_.top + "' not found", {}, {}});
            ++errors_;
            return result;
        }
        const auto* a = archName.empty() ? defaultArchitecture(found, *e) : namedArchitecture(*e, archName);
        if (!a) {
            sink_.report({"VHDL-TOP", Severity::Error, "top entity '" + opts_.top + "' has no (such) architecture",
                          srcLoc(e->loc), {}});
            ++errors_;
            return result;
        }
        tops.push_back({found, e, a, {}});
    }
    else {
        std::set<std::string> instantiated;
        for (const auto& [ln, lib] : libraries)
            for (const auto& [k, archs] : lib.architectures)
                for (const DesignUnit* a : archs)
                    collectInstantiated(a->stmts, ln, instantiated);
        for (const auto& [ln, lib] : libraries) {
            for (const auto& [k, e] : lib.entities) {
                if (instantiated.contains(k) || opts_.excludeTops.contains(k))
                    continue;
                const DesignUnit* a = defaultArchitecture(ln, *e);
                if (!a)
                    continue;
                bool generic = false;
                for (const auto& g : e->generics)
                    if (!g.init && g.cls != InterfaceDecl::Class::Type)
                        generic = true;
                if (generic) {
                    warn("VHDL-TOP", "entity '" + e->name.text +
                                         "' is not instantiated but has generics without defaults; not elaborated as a top",
                         e->loc, Severity::Info);
                    continue;
                }
                tops.push_back({ln, e, a, {}});
            }
        }
    }

    for (const auto& t : tops) {
        std::string canon;
        std::string params;
        Scope* gs = bindGenerics(*t.entity, t.lib, nullptr, nullptr, nullptr, t.entity->loc, canon, params).entity;
        if (!gs)
            continue;
        auto specs = portSpecs(t.entity->ports, gs);
        const ir::ModuleId id = bodyFor(*t.entity, *t.arch, t.lib, gs, specs, canon, params, t.entity->loc,
                                       t.configuration);
        if (id.valid())
            result.push_back(id);
    }
    return result;
}

} // namespace opencdc::vhdl
