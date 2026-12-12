// Mixed-language designs: VHDL entities instantiated from Verilog and
// Verilog modules instantiated from VHDL. Values cross the language border
// as ir::InstanceParam (integral bits, strings, reals); ports are bound by
// name (any case) or position, with Verilog assignment sizing.

#include "frontend/vhdl/VhdlElab.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <iterator>

namespace opencdc::vhdl {

namespace {

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/// Verilog strings are integers: 8 bits per character, first character in
/// the most significant byte; leading zero bytes are padding.
std::optional<std::string> bitsToString(const ir::ConstBits& b) {
    if (!b.isFullyDefined() || b.width() % 8 != 0)
        return std::nullopt;
    std::string out;
    for (std::uint32_t byte = b.width() / 8; byte-- > 0;) {
        unsigned c = 0;
        for (std::uint32_t k = 0; k < 8; ++k)
            if (b[byte * 8 + k] == ir::Logic::L1)
                c |= 1U << k;
        if (c == 0 && out.empty())
            continue;
        if (c < 0x20 || c >= 0x7f)
            return std::nullopt;
        out += static_cast<char>(c);
    }
    return out;
}

std::optional<std::int64_t> bitsToInt(const ir::InstanceParam& p) {
    if (!p.bits)
        return std::nullopt;
    if (p.isSigned)
        return p.bits->toInt();
    auto u = p.bits->toUint();
    if (!u || *u > static_cast<std::uint64_t>(INT64_MAX))
        return std::nullopt;
    return static_cast<std::int64_t>(*u);
}

} // namespace

// ---------------------------------------------------------------------------
// Values across the border
// ---------------------------------------------------------------------------

SVal Elaborator::fromForeign(const ir::InstanceParam& p, const std::string& generic, const Type* t, Loc l) {
    if (!p.bits && !p.str && !p.real) {
        // the instance gives a value that OpenCDC cannot read (IR-UNSUPPORTED-PARAM)
        error("VHDL-GENERIC", "the value of generic '" + generic + "' given by the instance is not known", l);
        return {};
    }
    if (!t) {
        error("VHDL-GENERIC", "generic without a type", l);
        return {};
    }
    const Type& B = t->baseType();
    auto bad = [&](const std::string& what) {
        error("VHDL-GENERIC", "parameter value for '" + generic + "' cannot be converted to '" + t->name + "' (" +
                                  what + ")",
              l);
        return SVal{};
    };
    if (B.isIntegerLike() || B.kind == TypeKind::Physical) {
        if (p.str)
            return bad("a string");
        auto v = bitsToInt(p);
        if (!v && p.real)
            v = static_cast<std::int64_t>(std::llround(*p.real));
        if (!v)
            return bad("not an integer");
        return makeConst(t, Value::integer(*v));
    }
    if (B.isRealLike()) {
        if (p.str)
            return bad("a string");
        if (p.real)
            return makeConst(t, Value::real(*p.real));
        if (auto v = bitsToInt(p))
            return makeConst(t, Value::real(static_cast<double>(*v)));
        return bad("not a number");
    }
    if (B.tag == TypeTag::Boolean) {
        if (p.str) {
            const std::string s = lower(*p.str);
            if (s == "true")
                return makeConst(t, Value::integer(1));
            if (s == "false")
                return makeConst(t, Value::integer(0));
        }
        if (p.bits && p.bits->isFullyDefined())
            return makeConst(t, Value::integer(p.bits->isZero() ? 0 : 1));
        return bad("not a boolean");
    }
    if (B.tag == TypeTag::StdUlogic || B.tag == TypeTag::Bit) {
        if (!p.bits || p.bits->width() == 0)
            return bad("not a bit");
        return makeBits(t, ir::SigSpec::constant(p.bits->extract(0, 1)));
    }
    if (B.isStringLike() && B.element && B.element->baseTag() == TypeTag::Character) {
        std::optional<std::string> s = p.str;
        if (!s && p.bits)
            s = bitsToString(*p.bits);
        if (!s)
            return bad("not a string");
        return evalStringLiteral(*s, t, l);
    }
    if (B.isLogicVector()) {
        if (!p.bits)
            return bad("not a vector");
        std::uint32_t w = p.bits->width();
        const Type* ct = t;
        if (t->isFullyConstrained()) {
            w = bitWidth(*t).value_or(w);
        }
        else {
            const Type* it = t->indexTypes.empty() ? std_.natural : t->indexTypes.front();
            (void)it;
            ct = types.constrainedArray(t, {IntRange{static_cast<std::int64_t>(w) - 1, 0, false}});
        }
        ir::SigSpec bits = ir::SigSpec::constant(*p.bits).resized(w, p.isSigned);
        return makeBits(ct, bits);
    }
    return bad("unsupported generic type");
}

std::optional<ir::InstanceParam> Elaborator::toForeign(const SVal& v) {
    if (!v.known() || !v.type)
        return std::nullopt;
    const Type& B = v.type->baseType();
    ir::InstanceParam p;
    if (B.isIntegerLike() || B.kind == TypeKind::Physical) {
        p.bits = ir::ConstBits::fromUint(static_cast<std::uint64_t>(v.value->i), 32);
        p.isSigned = true;
        return p;
    }
    if (B.isRealLike()) {
        p.real = v.value->r;
        return p;
    }
    if (B.tag == TypeTag::Boolean) {
        p.bits = ir::ConstBits::fromUint(v.value->i ? 1 : 0, 32);
        p.isSigned = true;
        return p;
    }
    if (B.isStringLike() && B.element && B.element->baseTag() == TypeTag::Character) {
        std::string s;
        for (const auto& e : v.value->elems) {
            const auto& keys = B.element->baseType().enumInfo->keys;
            const auto i = static_cast<std::size_t>(e.i);
            s += i < keys.size() && keys[i].size() == 3 ? keys[i][1] : '?';
        }
        p.str = s;
        return p;
    }
    if (auto bits = encode(*v.type, *v.value)) {
        p.bits = *bits;
        p.isSigned = B.tag == TypeTag::Signed || B.tag == TypeTag::ArithSigned;
        return p;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// VHDL entity instantiated from another language
// ---------------------------------------------------------------------------

Scope* Elaborator::bindForeignGenerics(const DesignUnit& entity, const std::string& lib,
                                      const std::vector<ir::InstanceParam>& params, std::string& canon,
                                      std::string& text) {
    foreignParams_ = &params;
    Scope* scope = bindGenerics(entity, lib, nullptr, nullptr, nullptr, entity.loc, canon, text).entity;
    foreignParams_ = nullptr;
    return scope;
}

std::vector<std::uint32_t> Elaborator::foreignInputWidths(const ir::ChildInstance& instance) {
    std::string lib;
    const auto* e = findEntity("work", lower(instance.definition), &lib);
    if (!e)
        return {};
    std::string canon;
    std::string text;
    Scope* scope = bindForeignGenerics(*e, lib, instance.unresolvedParams, canon, text);
    if (!scope)
        return {};
    std::vector<std::uint32_t> widths;
    for (const auto& p : portSpecs(e->ports, scope))
        widths.push_back(p.mode == Mode::In && p.type && p.type->isFullyConstrained()
                             ? bitWidth(*p.type).value_or(0)
                             : 0);
    return widths;
}

ir::ModuleId Elaborator::foreignEntity(const std::string& name, const std::vector<ir::InstanceParam>& params,
                                       const SourceLocation& where) {
    if (!design_)
        design_ = opts_.design ? opts_.design : std::make_shared<ir::Design>();
    std::string libName;
    const DesignUnit* e = findEntity("work", lower(name), &libName);
    if (!e)
        return {};
    const DesignUnit* a = defaultArchitecture(libName, *e);
    if (!a) {
        warn("VHDL-ARCHITECTURE", "entity '" + e->name.text + "' has no architecture", e->loc);
        return {};
    }
    std::string canon;
    std::string text;
    const int before = errors_;
    Scope* gs = bindForeignGenerics(*e, libName, params, canon, text);
    if (!gs) {
        if (errors_ > before)
            sink_.report({"VHDL-MIXED", Severity::Error,
                          "cannot bind the parameters of the instance of VHDL entity '" + e->name.text + "'", where, {}});
        return {};
    }
    auto specs = portSpecs(e->ports, gs);
    for (const auto& ps : specs)
        if (ps.type && !ps.type->isFullyConstrained()) {
            error("VHDL-UNCONSTRAINED", "port '" + ps.display + "' of '" + e->name.text +
                                            "' is unconstrained; it cannot be instantiated from Verilog",
                  ps.loc);
            return {};
        }
    Scope defaultScope = *gs;
    const auto id = bodyFor(*e, *a, libName, gs, specs, canon, text, e->loc);
    if (id.valid()) {
        auto& defaults = entityPorts_.at(id.index()).foreignDefaults;
        if (!defaults)
            defaults = std::move(defaultScope);
    }
    return id;
}

std::vector<Elaborator::ForeignPort> Elaborator::foreignPorts(ir::ModuleId id) const {
    std::vector<ForeignPort> out;
    auto si = entityPorts_.find(id.index());
    auto pi = portPieces_.find(id.index());
    if (si == entityPorts_.end() || pi == portPieces_.end())
        return out;
    for (const auto& ps : si->second.specs) {
        ForeignPort fp;
        fp.name = ps.display;
        fp.dir = ps.mode == Mode::In ? ir::PortDir::In : ps.mode == Mode::InOut ? ir::PortDir::InOut : ir::PortDir::Out;
        if (ps.type) {
            fp.width = bitWidth(*ps.type).value_or(0);
            const auto tag = ps.type->baseTag();
            fp.isSigned = tag == TypeTag::Signed || tag == TypeTag::ArithSigned || isSignedInteger(*ps.type);
        }
        out.push_back(std::move(fp));
    }
    for (std::size_t k = 0; k < pi->second.size(); ++k) {
        const PortPiece& p = pi->second[k];
        if (p.port < out.size())
            out[p.port].pieces.emplace_back(k, p.offset);
    }
    return out;
}

ir::SigSpec Elaborator::foreignPortDefault(ir::ModuleId id, std::size_t port) {
    auto& formals = entityPorts_.at(id.index());
    const auto& spec = formals.specs.at(port);
    auto bits = inputPortDefault(spec, &formals.foreignDefaults.value());
    if (bits.empty() || !bits.isFullyConst() || bits.width() != bitWidth(*spec.type).value_or(0))
        return {};
    return bits;
}

// ---------------------------------------------------------------------------
// Verilog module instantiated from VHDL
// ---------------------------------------------------------------------------

std::optional<std::vector<ir::InstanceParam>> Elaborator::bindForeignParameters(
    const Stmt& s, Scope& scope, const std::string& module, const std::vector<std::string>& foreignNames,
    const Symbol* componentDecl, Scope*& componentScope) {
    const bool lenient = opts_.lenientModules.contains(lower(module));
    const std::string moduleDescription = "Verilog module '" + module + "'";
    const std::string owner = componentDecl ? "component '" + componentDecl->display + "'" : moduleDescription;
    std::vector<std::string> foreignKeys;
    std::ranges::transform(foreignNames, std::back_inserter(foreignKeys), lower);
    const auto keys = componentDecl ? genericFormalKeys(componentDecl->component->generics) : foreignKeys;
    const int before = errors_;
    const bool direct = !componentDecl && !lenient;
    const auto actuals = collectGenericActuals(s.genericMap, direct ? foreignNames : keys, owner);
    if (!lenient) {
        auto allowed = keys;
        if (direct)
            allowed.insert(allowed.end(), foreignNames.begin(), foreignNames.end());
        checkGenericNames(actuals, allowed, owner);
    }
    if (errors_ != before)
        return std::nullopt;

    Ctx ctx{.scope = &scope, .constOnly = true};
    std::vector<ir::InstanceParam> parameters;
    auto parameterName = [&](const std::string& key, const std::string& spelling, Loc loc,
                             const std::string& positionalName = std::string()) -> std::optional<std::string> {
        if (!positionalName.empty())
            return positionalName;
        if (lenient)
            return spelling;
        const auto match = std::ranges::find(foreignKeys, key);
        if (match == foreignKeys.end()) {
            error("VHDL-GENERIC-MAP", moduleDescription + " has no parameter matching generic '" + spelling + "'", loc);
            return std::nullopt;
        }
        if (std::find(std::next(match), foreignKeys.end(), key) != foreignKeys.end()) {
            error("VHDL-GENERIC-MAP", "generic '" + spelling + "' matches multiple parameters of " +
                                         moduleDescription, loc);
            return std::nullopt;
        }
        return foreignNames[static_cast<std::size_t>(match - foreignKeys.begin())];
    };
    auto addValue = [&](const std::string& name, const std::string& spelling, const SVal& value, Loc loc) {
        if (!value.known()) {
            error("VHDL-GENERIC", "the value of generic '" + spelling + "' for " + moduleDescription + " is not static",
                  loc);
            return false;
        }
        auto converted = toForeign(value);
        if (!converted) {
            error("VHDL-GENERIC", "value of generic '" + spelling + "' of type '" + value.type->name +
                                     "' cannot be passed to " + moduleDescription, loc);
            return false;
        }
        converted->name = name;
        parameters.push_back(std::move(*converted));
        return true;
    };

    if (componentDecl && !lenient) {
        const auto& declarations = componentDecl->component->generics;
        componentScope = newScope(componentDecl->declScope, owner);
        if (!bindGenericInterface(declarations, *componentScope, owner, actuals, &ctx, nullptr, s.loc))
            return std::nullopt;
        for (const auto& declaration : declarations)
            for (const auto& name : declaration.names) {
                const auto actual = actuals.find(name.key);
                const Loc location = actual == actuals.end() ? name.loc : actual->second.front().location;
                const auto& symbol = *componentScope->local(name.key)->front();
                if (symbol.kind != SymKind::Constant) {
                    unsupported("IR-UNSUPPORTED-GENERIC", "non-value generic '" + name.text + "' for " +
                                                              moduleDescription, location);
                    return std::nullopt;
                }
                const auto target = parameterName(name.key, name.text, location);
                if (!target || !addValue(*target, name.text, symbol.value, location))
                    return std::nullopt;
            }
        return parameters;
    }

    std::set<std::string> associated;
    for (const auto& [key, entries] : actuals) {
        const auto& actual = entries.front();
        if (actual.formal) {
            unsupported("IR-UNSUPPORTED-GENERIC", "partial generic association for " + moduleDescription,
                        actual.location);
            return std::nullopt;
        }
        const std::string spelling = actual.designator && actual.designator->kind == ExprKind::Simple
            ? actual.designator->ident.text : key;
        const auto target = parameterName(key, spelling, actual.location,
                                         direct && !actual.designator ? key : std::string());
        if (!target)
            return std::nullopt;
        if (!associated.insert(*target).second) {
            error("VHDL-GENERIC-MAP", "parameter '" + *target + "' of " + moduleDescription +
                                        " is associated more than once", actual.location);
            return std::nullopt;
        }
        if (!actual.expr || actual.expr->kind == ExprKind::Open)
            continue;
        // Some vendor stubs declare aggregate-valued settings only to match
        // their public interface. The models already use their own defaults.
        if (lenient && actual.expr->kind == ExprKind::Aggregate)
            continue;
        const auto* expected = actual.expr->kind == ExprKind::String ? std_.string
                              : actual.expr->kind == ExprKind::BitString ? std_.stdLogicVector : nullptr;
        const auto value = eval(*actual.expr, ctx, expected);
        if (!value.valid() || !addValue(*target, spelling, value, actual.location))
            return std::nullopt;
    }
    return parameters;
}

void Elaborator::elaborateForeignInstance(const Stmt& s, Scope& scope, const std::string& module,
                                          const Symbol* componentDecl) {
    const std::string instName = body->prefix + s.label.text;
    Ctx pctx;
    pctx.scope = &scope;
    const bool lenient = opts_.lenientModules.contains(lower(module));

    ir::ChildInstance ci;
    ci.name = instName;
    ci.definition = module;
    ci.loc = srcLoc(s.loc);
    ci.attrs = labelAttributes(scope, s.label.key);
    Scope* componentScope = nullptr;
    std::vector<ir::InstanceParam> params;
    if (!s.genericMap.empty() || (componentDecl && !componentDecl->component->generics.empty() && !lenient)) {
        const auto* names = opts_.foreignParameterNames(module);
        if (!names) {
            // The model declaration will be available in the next round.
            body->initialWritesUnverified = true;
            body->body.children.push_back(std::move(ci));
            return;
        }
        auto values = bindForeignParameters(s, scope, module, *names, componentDecl, componentScope);
        if (!values)
            return;
        params = std::move(*values);
    }
    const ir::ChildInstance* foreign = opts_.resolveForeign(module, params);
    if (!foreign) {
        // requested; available in the next elaboration round
        body->initialWritesUnverified = true;
        ci.unresolvedParams = std::move(params);
        body->body.children.push_back(std::move(ci));
        return;
    }
    ci.body = foreign->body;
    const ir::ModuleBody& cb = design_->body(ci.body);
    const auto& ports = cb.ports;
    const std::string portOwner = componentDecl ? "VHDL component '" + componentDecl->display + "'"
                                                 : "Verilog module '" + module + "'";
    std::vector<ir::SigSpec> actual(ports.size());
    std::vector<bool> given(ports.size(), false);
    std::vector<std::uint32_t> openBits(ports.size(), 0);
    std::vector<const Ident*> componentPorts;
    std::map<std::string, const InterfaceDecl*> componentDeclarations;
    if (componentDecl)
        for (const auto& port : componentDecl->component->ports)
            for (const auto& name : port.names) {
                componentPorts.push_back(&name);
                componentDeclarations.emplace(name.key, &port);
            }
    auto ensureComponentScope = [&]() {
        if (componentScope)
            return true;
        const std::string owner = "component '" + componentDecl->display + "'";
        Scope* local = newScope(componentDecl->declScope, owner);
        if (!bindGenericMap(componentDecl->component->generics, *local, owner, s.genericMap, pctx, s.loc))
            return false;
        componentScope = local;
        return true;
    };
    std::map<const InterfaceDecl*, const Type*> componentTypes;
    auto componentType = [&](const InterfaceDecl& declaration) {
        auto [entry, inserted] = componentTypes.try_emplace(&declaration, nullptr);
        if (inserted && declaration.subtype && ensureComponentScope()) {
            Ctx typeCtx{.scope = componentScope, .constOnly = true};
            entry->second = subtype(*declaration.subtype, typeCtx);
        }
        return entry->second;
    };

    // The selected region of a flat port and its current array or struct view.
    struct Formal {
        std::size_t port = 0;
        std::uint32_t offset = 0; ///< normalized bits within the port
        std::uint32_t width = 0;
        const ir::PortShape* shape = nullptr;
        bool sliced = false;
        bool isSigned = false;
        std::optional<IntRange> indices; ///< left-to-right indices of a selectable range
        const Type* localType = nullptr; ///< VHDL component view for a partial association
    };
    auto shapedFormal = [](std::size_t port, std::uint32_t offset, const ir::PortShape& shape) {
        const auto indices = shape.array
            ? IntRange{shape.array->left, shape.array->right, shape.array->left < shape.array->right}
            : IntRange{static_cast<std::int64_t>(shape.width) - 1, 0, false};
        return Formal{port, offset, shape.width, &shape, false, shape.isSigned, indices};
    };
    auto wholePort = [&](std::size_t index) {
        const auto& port = ports[index];
        if (port.shape)
            return shapedFormal(index, 0, *port.shape);
        const auto& net = cb.net(port.net);
        return Formal{index, 0, net.width, nullptr, false, net.isSigned, IntRange{net.msb, net.lsb, net.msb < net.lsb}};
    };
    auto localFormal = [](std::size_t port, std::uint32_t offset, std::uint32_t width, const Type& type) {
        const auto indices = type.isArray() && type.indexRanges.size() == 1 ? type.indexRanges.front() : std::nullopt;
        const bool isSigned = type.baseTag() == TypeTag::Signed || isSignedInteger(type);
        return Formal{port, offset, width, nullptr, false, isSigned, indices, &type};
    };
    std::vector<std::vector<AssociatedRange>> associated(ports.size());
    Ctx indexCtx = pctx;
    indexCtx.constOnly = true;
    auto staticInt = [&](const Expr& e) -> std::optional<std::int64_t> {
        SVal v = eval(e, indexCtx, std_.integer);
        if (!v.valid() || !v.known() || !v.type->baseType().isIntegerLike()) {
            error("VHDL-PORT-MAP", "the index of a formal of " + portOwner + " is not static", e.loc);
            return std::nullopt;
        }
        return v.value->i;
    };
    // A direct positional association uses the Verilog index. A component
    // position, however, first selects a VHDL formal and then binds by name.
    std::map<std::string, std::vector<std::size_t>> portsByName;
    for (std::size_t i = 0; i < ports.size(); ++i)
        portsByName[lower(ports[i].name)].push_back(i);
    std::set<std::string> ambiguousPorts;
    const auto ambiguousPort = [&](const std::string& key, const std::vector<std::size_t>& matches, Loc loc) {
        if (matches.size() < 2)
            return false;
        if (ambiguousPorts.insert(key).second) {
            std::vector<std::string> notes;
            for (const auto i : matches)
                notes.push_back("port '" + ports[i].name + "' at " + toString(cb.net(ports[i].net).loc));
            notes.emplace_back("Give the ports distinct names in a Verilog wrapper.");
            error("FE-MIXED-AMBIGUOUS", "instance '" + instName + "': '" + key +
                  "' matches multiple ports of Verilog module '" + module + "' ignoring case", loc, std::move(notes));
        }
        return true;
    };
    auto namedPort = [&](const Ident& name, Loc loc, bool selected = false) -> std::optional<Formal> {
        if (const auto it = portsByName.find(name.key); it != portsByName.end()) {
            if (ambiguousPort(name.key, it->second, loc))
                return std::nullopt;
            const auto i = it->second.front();
            if (!selected || !componentDecl)
                return wholePort(i);
            const auto declaration = componentDeclarations.find(name.key);
            if (declaration == componentDeclarations.end()) {
                // Built-in vendor packages can be visibility stubs. The
                // model supplies the layout for ports left out of the stub.
                if (lenient)
                    return wholePort(i);
                error("VHDL-PORT-MAP", portOwner + " has no port '" + name.text + "'", loc);
                return std::nullopt;
            }
            const auto* type = componentType(*declaration->second);
            const auto width = type ? bitWidth(*type) : std::nullopt;
            if (!width) {
                unsupported("IR-UNSUPPORTED-PORT", "partial association of VHDL component port '" + name.text +
                                                        "' without a fixed layout", loc);
                return std::nullopt;
            }
            const auto foreignWidth = cb.net(ports[i].net).width;
            if (*width != foreignWidth) {
                error("VHDL-MIXED-WIDTH", "partial association of VHDL component port '" + name.text +
                                              "' uses " + std::to_string(*width) + " bits, the corresponding port of '" +
                                              module + "' has " + std::to_string(foreignWidth) + " bits", loc);
                return std::nullopt;
            }
            return localFormal(i, 0, *width, *type);
        }
        if (lenient) {
            sink_.report({"FE-PRIMITIVE-PORT", Severity::Info,
                          "port '" + name.text + "' of vendor primitive '" + module +
                              "' is not modelled; its connection is ignored",
                          srcLoc(loc), {}});
            return std::nullopt;
        }
        error("VHDL-PORT-MAP", "Verilog module '" + module + "' has no port '" + name.text + "'", loc);
        return std::nullopt;
    };
    std::function<std::optional<Formal>(const Expr&, bool)> formalOf = [&](const Expr& f, bool selected)
        -> std::optional<Formal> {
        if (f.kind == ExprKind::Simple)
            return namedPort(f.ident, f.loc, selected);
        if (f.kind == ExprKind::Selected && f.prefix) {
            auto base = formalOf(*f.prefix, true);
            if (!base)
                return std::nullopt;
            if (base->localType && base->localType->kind == TypeKind::Record) {
                std::uint32_t offset = base->offset + base->width;
                for (const auto& field : base->localType->fields) {
                    const auto width = bitWidth(*field.type).value();
                    offset -= width;
                    if (field.key == f.ident.key)
                        return localFormal(base->port, offset, width, *field.type);
                }
            }
            if (base->shape && !base->sliced) {
                const ir::PortShape::Field* match = nullptr;
                std::vector<std::string> candidates;
                for (const auto& field : base->shape->fields) {
                    if (lower(field.name) != f.ident.key)
                        continue;
                    match = &field;
                    candidates.push_back("field '" + field.name + "' at bit offset " +
                                         std::to_string(base->offset + field.offset));
                }
                if (candidates.size() > 1) {
                    error("FE-MIXED-AMBIGUOUS", "instance '" + instName + "': '" + f.ident.text +
                          "' matches multiple fields of port '" + ports[base->port].name +
                          "' of Verilog module '" + module + "' ignoring case", f.loc, std::move(candidates));
                    return std::nullopt;
                }
                if (match)
                    return shapedFormal(base->port, base->offset + match->offset, *match->shape);
            }
            error("VHDL-PORT-MAP", "port '" + ports[base->port].name + "' of " + portOwner +
                                       " has no field '" + f.ident.text + "' in the selected region",
                  f.loc);
            return std::nullopt;
        }
        if (f.kind == ExprKind::Call && f.prefix && f.args.size() == 1 && f.args[0].actual && !f.args[0].formal) {
            auto base = formalOf(*f.prefix, true);
            if (!base)
                return std::nullopt;
            const std::string portName = "port '" + ports[base->port].name + "' of " + portOwner;
            if (!base->indices) {
                error("VHDL-PORT-MAP", "cannot select from a single bit of " + portName, f.loc);
                return std::nullopt;
            }
            const IntRange& indices = *base->indices;
            const auto* element = base->shape && base->shape->array ? base->shape->array->element.get() : nullptr;
            const auto* localElement = base->localType ? base->localType->element : nullptr;
            if (base->localType && !base->localType->indexTypes.front()->isIntegerLike()) {
                unsupported("IR-UNSUPPORTED-PORT", "selection with non-integer indices of " + portName, f.loc);
                return std::nullopt;
            }
            const std::uint32_t elementWidth = localElement ? bitWidth(*localElement).value()
                                              : element ? element->width : 1;
            const auto elements = indices.length();
            if (elements * elementWidth != base->width) {
                unsupported("IR-UNSUPPORTED-PORT", "selection of a non-flat range of " + portName, f.loc);
                return std::nullopt;
            }
            auto rel = [&](std::int64_t i) -> std::optional<std::uint32_t> {
                if (!indices.contains(i)) {
                    error("VHDL-PORT-MAP", "index " + std::to_string(i) + " is outside the selected range of " + portName,
                          f.loc);
                    return std::nullopt;
                }
                return static_cast<std::uint32_t>((elements - 1 - indices.positionOf(i)) * elementWidth);
            };
            const Expr& a = *f.args[0].actual;
            if (isSliceRange(a, indexCtx)) {
                const Type* indexType = nullptr;
                const auto slice = discreteRange(a, indexCtx, &indexType);
                if (!slice)
                    return std::nullopt;
                if (!indexType || !indexType->isIntegerLike()) {
                    error("VHDL-PORT-MAP", "the slice of " + portName + " requires integer indices", f.loc);
                    return std::nullopt;
                }
                // A singleton Verilog declaration has no distinct direction.
                if (slice->ascending != indices.ascending &&
                    (base->localType || indices.left != indices.right || base->sliced)) {
                    error("VHDL-PORT-MAP", "slice direction differs from the direction of " + portName, f.loc);
                    return std::nullopt;
                }
                if (slice->isNull()) {
                    base->width = 0;
                }
                else {
                    auto high = rel(slice->left);
                    auto low = high ? rel(slice->right) : std::nullopt;
                    if (!low)
                        return std::nullopt;
                    base->offset += *low;
                    base->width = *high - *low + elementWidth;
                }
                base->indices = *slice;
                if (base->localType)
                    base->localType = types.constrainedArray(base->localType, {*slice});
                base->sliced = true;
                base->isSigned = false;
                return base;
            }
            auto i = staticInt(a);
            auto o = i ? rel(*i) : std::nullopt;
            if (!o)
                return std::nullopt;
            if (localElement)
                return localFormal(base->port, base->offset + *o, elementWidth, *localElement);
            if (element && (element->array || !element->fields.empty() || elementWidth > 1))
                return shapedFormal(base->port, base->offset + *o, *element);
            return Formal{base->port, base->offset + *o, elementWidth, nullptr, false,
                          element && element->isSigned, std::nullopt};
        }
        unsupported("IR-UNSUPPORTED-PORT", "formal of " + portOwner + " in an unsupported form", f.loc);
        return std::nullopt;
    };

    std::size_t pos = 0;
    const auto positionalPorts = componentDecl ? componentPorts.size() : ports.size();
    std::optional<Loc> firstNamed;
    const std::string orderError = "port association after a named association for " + portOwner;
    for (const auto& a : s.portMap) {
        if (!checkAssociationOrder(a, firstNamed, "VHDL-PORT-MAP", orderError))
            continue;
        std::optional<Formal> fm;
        if (!a.formal) {
            if (pos < positionalPorts)
                fm = componentDecl ? namedPort(*componentPorts[pos], a.loc) : wholePort(pos);
            else
                error("VHDL-PORT-MAP", "too many port associations for " + portOwner, a.loc);
            ++pos;
        }
        else {
            fm = formalOf(*a.formal, false);
        }
        if (!fm)
            continue;
        if (const auto earlier = recordAssociationRange(associated[fm->port], fm->offset, fm->width, a.loc)) {
            error("VHDL-PORT-MAP", "overlapping associations for port '" + ports[fm->port].name +
                                       "' of Verilog module '" + module + "'", a.loc,
                  {"first overlapping association at " + toString(srcLoc(*earlier))});
            continue;
        }
        if (!a.actual || a.actual->kind == ExprKind::Open) {
            openBits[fm->port] += fm->width;
            continue;
        }
        const Expr* act = a.actual->kind == ExprKind::Inertial ? a.actual->lhs.get() : a.actual.get();
        const auto& port = ports[fm->port];
        const std::uint32_t pw = cb.net(port.net).width;
        const std::uint32_t w = fm->width;
        const bool partial = w != pw;
        ir::SigSpec bits;
        std::optional<std::uint32_t> actualWidth;
        if (port.dir == ir::PortDir::In) {
            const Type* expected = fm->localType;
            if (!expected && componentDecl && !lenient) {
                const auto declaration = componentDeclarations.find(lower(port.name));
                if (declaration != componentDeclarations.end()) {
                    expected = componentType(*declaration->second);
                    if (!expected) {
                        unsupported("IR-UNSUPPORTED-PORT", "input '" + port.name + "' of " + portOwner +
                                                                " has no resolved type", a.loc);
                        continue;
                    }
                }
            }
            if (!expected) {
                TypeSet ts = typesOf(*act, pctx);
                if (ts.types.size() == 1 && bitWidth(*ts.types.front())) {
                    expected = ts.types.front();
                }
                else {
                    const IntRange fallback = w == 0 ? IntRange{0, 1, false} : IntRange{w - 1, 0, false};
                    const auto range = fm->indices && fm->indices->length() == w ? *fm->indices : fallback;
                    const bool vectorLiteral = fm->shape && fm->shape->array &&
                        (act->kind == ExprKind::Aggregate || act->kind == ExprKind::String ||
                         act->kind == ExprKind::BitString);
                    expected = w == 1 && !vectorLiteral ? std_.stdLogic
                                                       : types.constrainedArray(std_.stdLogicVector, {range});
                }
            }
            SVal v = eval(*act, pctx, expected);
            if (!v.valid())
                continue;
            if (w == 0)
                actualWidth = bitWidth(*v.type);
            else {
                const bool sgn = v.type->baseTag() == TypeTag::Signed || isSignedInteger(*v.type);
                bits = bitsOf(v, a.loc).resized(w, sgn);
            }
        }
        else {
            std::vector<Target> tg;
            if (!targets(*act, pctx, tg))
                continue;
            bool ok = true;
            for (auto it = tg.rbegin(); it != tg.rend(); ++it) {
                const Object& o = object(it->object);
                if (it->dynamic || !o.isSignal || (it->width != 0 && o.storage.empty())) {
                    ok = false;
                    break;
                }
                bits.append(o.storage.extract(it->offset, it->width));
            }
            if (!ok) {
                unsupported("IR-UNSUPPORTED-PORT", "output port '" + port.name + "' of '" + instName +
                                                       "' connected to an unsupported expression",
                            a.loc);
                continue;
            }
            actualWidth = bits.width();
            if (w != 0 && port.dir == ir::PortDir::InOut && bits.width() != w) {
                error("VHDL-MIXED-WIDTH", "bidirectional port '" + port.name + "' of Verilog module '" + module +
                                              "' has " + std::to_string(w) + " bit(s), the actual has " +
                                              std::to_string(bits.width()),
                      a.loc);
                continue;
            }
            if (w != 0 && bits.width() > w)
                bits = frontend::detail::bindOutputExtension(body->body, bits, w, fm->isSigned, srcLoc(a.loc));
            else if (bits.width() < w)
                bits.append(ir::SigSpec::allX(w - bits.width())); // constant bits drive nothing
        }
        if (w == 0) {
            if (actualWidth != 0)
                error("VHDL-MIXED-WIDTH", "null formal slice of port '" + port.name + "' of Verilog module '" +
                                              module + "' requires a zero-width actual", a.loc);
            continue;
        }
        if (!partial) {
            actual[fm->port] = bits;
        }
        else {
            if (!given[fm->port])
                actual[fm->port] = ir::SigSpec::allX(pw);
            actual[fm->port] = actual[fm->port].replaced(fm->offset, bits);
        }
        given[fm->port] = true;
    }
    for (std::size_t k = 0; k < ports.size(); ++k) {
        ir::PortBinding pb;
        pb.port = ports[k].name;
        pb.dir = ports[k].dir;
        pb.childNet = ports[k].net;
        if (given[k])
            pb.actual = actual[k];
        else if (pb.dir == ir::PortDir::In) {
            const auto width = cb.net(pb.childNet).width;
            const bool omitted = associated[k].empty();
            const auto componentPort = componentDeclarations.empty() || (!omitted && openBits[k] != width)
                ? componentDeclarations.end() : componentDeclarations.find(lower(pb.port));
            const auto* decl = componentPort == componentDeclarations.end() ? nullptr : componentPort->second;
            if (decl && decl->init && (decl->mode == Mode::In || decl->mode == Mode::None)) {
                // An omitted component input still binds by name. Never fan
                // its default out to two different Verilog inputs.
                if (ambiguousPort(componentPort->first, portsByName.at(componentPort->first), decl->loc))
                    continue;
                PortSpec defaultPort;
                defaultPort.type = componentType(*decl);
                defaultPort.defaultExpr = decl->init.get();
                defaultPort.loc = decl->loc;
                const auto bits = inputPortDefault(defaultPort, componentScope);
                if (!bits.empty() && bits.isFullyConst()) {
                    const auto& type = *defaultPort.type;
                    const bool sgn = type.baseTag() == TypeTag::Signed || isSignedInteger(type);
                    pb.actual = bits.resized(width, sgn);
                }
                else {
                    unsupported("IR-UNSUPPORTED-PORT",
                                "default value for input port '" + pb.port + "' of VHDL component '" +
                                    componentDecl->display + "'", decl->loc);
                }
            }
            else if (omitted) {
                // The wrapper's Verilog default only supplies an omitted port.
                const auto def = std::ranges::find(foreign->ports, pb.port, &ir::PortBinding::port);
                if (def != foreign->ports.end()) {
                    if (def->actual.isFullyConst() && def->actual.width() == width)
                        pb.actual = def->actual;
                    else
                        unsupported("IR-UNSUPPORTED-PORT",
                                    "default value for input port '" + pb.port + "' of Verilog module '" + module +
                                        "'", s.loc);
                }
            }
        }
        ci.ports.push_back(std::move(pb));
    }
    body->body.children.push_back(std::move(ci));
}

} // namespace opencdc::vhdl
