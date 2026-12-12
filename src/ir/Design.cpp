#include "ir/Design.h"
#include "core/Progress.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace opencdc::ir {

std::string_view toString(PortDir d) noexcept {
    switch (d) {
        case PortDir::None: return "none";
        case PortDir::In: return "input";
        case PortDir::Out: return "output";
        case PortDir::InOut: return "inout";
    }
    return "?";
}

std::string_view toString(NetKind k) noexcept {
    switch (k) {
        case NetKind::Wire: return "wire";
        case NetKind::Variable: return "var";
        case NetKind::Temp: return "temp";
    }
    return "?";
}

std::string_view toString(CellKind k) noexcept {
    switch (k) {
        case CellKind::Not: return "not";
        case CellKind::Neg: return "neg";
        case CellKind::ReduceAnd: return "reduce_and";
        case CellKind::ReduceOr: return "reduce_or";
        case CellKind::ReduceXor: return "reduce_xor";
        case CellKind::LogicNot: return "logic_not";
        case CellKind::ToTwoState: return "to_two_state";
        case CellKind::And: return "and";
        case CellKind::Or: return "or";
        case CellKind::Xor: return "xor";
        case CellKind::Xnor: return "xnor";
        case CellKind::Add: return "add";
        case CellKind::Sub: return "sub";
        case CellKind::Mul: return "mul";
        case CellKind::Div: return "div";
        case CellKind::Mod: return "mod";
        case CellKind::Pow: return "pow";
        case CellKind::Shl: return "shl";
        case CellKind::Shr: return "shr";
        case CellKind::Sshr: return "sshr";
        case CellKind::Eq: return "eq";
        case CellKind::Ne: return "ne";
        case CellKind::EqWild: return "eq_wild";
        case CellKind::EqWildRight: return "eq_wild_right";
        case CellKind::CaseEq: return "case_eq";
        case CellKind::CaseZEq: return "casez_eq";
        case CellKind::CaseXEq: return "casex_eq";
        case CellKind::Lt: return "lt";
        case CellKind::Le: return "le";
        case CellKind::Gt: return "gt";
        case CellKind::Ge: return "ge";
        case CellKind::LogicAnd: return "logic_and";
        case CellKind::LogicOr: return "logic_or";
        case CellKind::Mux: return "mux";
        case CellKind::DynSelect: return "dyn_select";
        case CellKind::DynInsert: return "dyn_insert";
        case CellKind::Resolve: return "resolve";
        case CellKind::CaseInferredDefault: return "case_inferred_default";
        case CellKind::CaseZInferredDefault: return "casez_inferred_default";
        case CellKind::Opaque: return "opaque";
    }
    return "?";
}

std::optional<bool> caseBitMatch(CellKind kind, std::optional<Logic> lhs,
                                 std::optional<Logic> rhs) noexcept {
    if (((kind == CellKind::CaseZEq || kind == CellKind::CaseXEq) && (lhs == Logic::Z || rhs == Logic::Z)) ||
        (kind == CellKind::CaseXEq && (lhs == Logic::X || rhs == Logic::X)))
        return true;
    if (lhs && rhs)
        return lhs == rhs;
    return std::nullopt;
}

bool caseDefaultNeedsMatch(CellKind kind, Logic value) noexcept {
    return value == Logic::X || (kind == CellKind::CaseInferredDefault && value == Logic::Z);
}

std::size_t inputCount(CellKind k) noexcept {
    switch (k) {
        case CellKind::Not:
        case CellKind::Neg:
        case CellKind::ReduceAnd:
        case CellKind::ReduceOr:
        case CellKind::ReduceXor:
        case CellKind::ToTwoState:
        case CellKind::LogicNot: return 1;
        case CellKind::Mux:
        case CellKind::DynInsert: return 3;
        case CellKind::Resolve:
        case CellKind::Opaque: return 0;
        default: return 2;
    }
}

BitDep bitDependency(CellKind k) noexcept {
    switch (k) {
        case CellKind::Not:
        case CellKind::ToTwoState:
        case CellKind::And:
        case CellKind::Or:
        case CellKind::Xor:
        case CellKind::Xnor:
        case CellKind::Mux:
        case CellKind::Resolve: return BitDep::Bitwise;
        default: return BitDep::Full;
    }
}

std::int32_t Net::indexOf(std::uint32_t offset) const noexcept {
    const auto off = static_cast<std::int32_t>(offset);
    return msb >= lsb ? lsb + off : lsb - off;
}

const Attribute* Net::findAttr(std::string_view attrName) const noexcept {
    auto it = std::ranges::find_if(attrs, [&](const Attribute& a) { return a.name == attrName; });
    return it == attrs.end() ? nullptr : &*it;
}

NetId ModuleBody::addNet(Net n) {
    nets.push_back(std::move(n));
    return NetId{static_cast<std::uint32_t>(nets.size() - 1)};
}

NetId ModuleBody::addTemp(std::string tempName, std::uint32_t width) {
    Net n;
    n.name = "$" + tempName + "$" + std::to_string(tempCounter_++);
    n.width = width;
    n.msb = static_cast<std::int32_t>(width) - 1;
    n.lsb = 0;
    n.kind = NetKind::Temp;
    return addNet(std::move(n));
}

SigSpec ModuleBody::addCell(Cell cell) {
    assert(cell.width > 0);
    const NetId out = addTemp(std::string(toString(cell.kind)), cell.width);
    nets.back().loc = cell.origin;
    cell.output = out;
    cells.push_back(std::move(cell));
    return netSig(out);
}

void ModuleBody::visitDrivenSignals(const std::function<void(const SigSpec&)>& visit) const {
    for (const auto& reg : registers)
        visit(reg.q);
    for (const auto& latch : latches)
        visit(latch.q);
    for (const auto& conn : connections)
        visit(conn.lhs);
    for (const auto& port : ports)
        if (port.dir == PortDir::In || port.dir == PortDir::InOut)
            visit(netSig(port.net));
    for (const auto& child : children)
        for (const auto& port : child.ports)
            if (port.dir != PortDir::In)
                visit(port.driveActual.empty() ? port.actual : port.driveActual);
}

std::optional<NetId> ModuleBody::findNet(std::string_view netName) const {
    for (std::size_t i = 0; i < nets.size(); ++i) {
        if (nets[i].name == netName)
            return NetId{static_cast<std::uint32_t>(i)};
    }
    return std::nullopt;
}

ModuleId Design::addBody(ModuleBody b) {
    bodies.push_back(std::move(b));
    return ModuleId{static_cast<std::uint32_t>(bodies.size() - 1)};
}

InstanceId Design::addInstance(std::string name, std::string hierPath, ModuleId bodyId, InstanceId parent,
                               std::size_t childIndex) {
    InstanceNode node;
    node.name = std::move(name);
    node.hierPath = std::move(hierPath);
    node.body = bodyId;
    node.parent = parent;
    node.childIndex = childIndex;
    const auto& b = body(bodyId);
    node.netBase = nextNet_;
    node.cellBase = nextCell_;
    node.registerBase = nextReg_;
    nextNet_ += b.nets.size();
    nextCell_ += b.cells.size();
    nextReg_ += b.registers.size();
    instances.push_back(std::move(node));
    const InstanceId id{static_cast<std::uint32_t>(instances.size() - 1)};
    if (parent.valid())
        instances[parent.index()].children.push_back(id);
    return id;
}

namespace {

// An explicitly resolved internal net can be driven by several child outputs or assigns.
// Choosing one driver (including via an unstable equal-range sort) loses CDC
// sources. Give each contribution its own wire, then join corresponding bits
// with a conservative resolution cell. This is a dependency model, not a
// four-state/strength simulator; a constant driver must not erase other inputs.
// Inout pads retain DesignView's separate inside/outside handling.
void resolveInternalDrivers(ModuleBody& body) {
    if (std::ranges::none_of(body.nets, &Net::resolvedDrivers))
        return;
    struct Contribution {
        std::uint32_t lo, width;
        NetId wire;
    };
    const auto netCount = body.nets.size();
    std::vector<std::vector<Contribution>> drivers(netCount);
    auto collect = [&](const SigSpec& sig) {
        for (const auto& ch : sig.chunks())
            if (!ch.isConst() && body.net(ch.net).resolvedDrivers &&
                body.net(ch.net).dir != PortDir::InOut && body.net(ch.net).dir != PortDir::In)
                drivers[ch.net.index()].push_back({ch.offset, ch.width, {}});
    };
    for (const auto& c : body.connections)
        collect(c.lhs);
    for (const auto& child : body.children)
        for (const auto& port : child.ports)
            if (port.dir == PortDir::Out || port.dir == PortDir::InOut)
                collect(port.driveActual.empty() ? port.actual : port.driveActual);
    std::vector<bool> multiple(netCount, false);
    bool any = false;
    for (std::size_t n = 0; n < netCount; ++n) {
        auto& ds = drivers[n];
        std::ranges::sort(ds, {}, &Contribution::lo);
        std::uint32_t end = 0;
        for (const auto& d : ds) {
            if (d.lo < end)
                any = multiple[n] = true;
            end = std::max(end, d.lo + d.width);
        }
        ds.clear();
    }
    if (!any)
        return;
    auto redirect = [&](SigSpec& sig) {
        SigSpec replacement;
        for (const auto& ch : sig.chunks()) {
            if (ch.isConst() || ch.net.index() >= netCount || !multiple[ch.net.index()]) {
                replacement.append(ch);
                continue;
            }
            const auto wire = body.addTemp("driver", ch.width);
            drivers[ch.net.index()].push_back({ch.offset, ch.width, wire});
            replacement.append(SigSpec::net(wire, ch.width));
        }
        sig = std::move(replacement);
    };
    for (auto& c : body.connections)
        redirect(c.lhs);
    for (auto& child : body.children)
        for (auto& port : child.ports)
            if (port.dir == PortDir::Out)
                redirect(port.actual);
            else if (port.dir == PortDir::InOut && port.driveActual.empty()) {
                auto output = port.actual;
                redirect(output);
                if (output != port.actual)
                    port.driveActual = std::move(output);
            }
    for (std::size_t n = 0; n < netCount; ++n) {
        if (!multiple[n])
            continue;
        const auto& ds = drivers[n];
        std::vector<std::uint32_t> boundaries;
        for (const auto& d : ds) {
            boundaries.push_back(d.lo);
            boundaries.push_back(d.lo + d.width);
        }
        std::ranges::sort(boundaries);
        boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());
        for (std::size_t b = 1; b < boundaries.size(); ++b) {
            const auto lo = boundaries[b - 1], width = boundaries[b] - lo;
            Cell cell;
            cell.kind = CellKind::Resolve;
            cell.width = width;
            cell.origin = body.nets[n].loc;
            for (const auto& d : ds)
                if (lo >= d.lo && lo < d.lo + d.width)
                    cell.inputs.push_back(SigSpec::net(d.wire, width, lo - d.lo));
            if (cell.inputs.empty())
                continue;
            auto value = cell.inputs.size() == 1 ? cell.inputs.front() : body.addCell(std::move(cell));
            body.connections.push_back({SigSpec::net(NetId{static_cast<std::uint32_t>(n)}, width, lo),
                                        std::move(value), ConnKind::Assign, body.nets[n].loc});
        }
    }
}

} // namespace

InstanceId Design::addTop(ModuleId topBody, const CancellationToken* cancellation) {
    for (auto& b : bodies) {
        if (cancellation)
            cancellation->checkpoint();
        resolveInternalDrivers(b);
    }
    const auto& tb = body(topBody);
    const InstanceId top = addInstance(tb.name, tb.name, topBody, InstanceId{}, 0);
    tops.push_back(top);

    // Iterative depth-first expansion (deep hierarchies must not overflow the stack).
    std::vector<InstanceId> stack{top};
    while (!stack.empty()) {
        if (cancellation)
            cancellation->checkpoint();
        const InstanceId cur = stack.back();
        stack.pop_back();
        const ModuleId curBody = instances[cur.index()].body;
        const std::string curPath = instances[cur.index()].hierPath;
        const auto childCount = body(curBody).children.size();
        std::vector<InstanceId> created;
        for (std::size_t i = 0; i < childCount; ++i) {
            if (cancellation)
                cancellation->checkpoint();
            const auto& child = body(curBody).children[i];
            if (!child.body.valid())
                continue; // unknown module: listed in ChildInstance, no subtree
            created.push_back(addInstance(child.name, curPath + "." + child.name, child.body, cur, i));
        }
        for (auto it = created.rbegin(); it != created.rend(); ++it)
            stack.push_back(*it);
    }
    return top;
}

DesignStats Design::stats() const {
    DesignStats s;
    s.uniqueBodies = bodies.size();
    s.instances = instances.size();
    s.unsupported = unsupported.size();
    for (const auto& inst : instances) {
        const auto& b = body(inst.body);
        s.nets += b.nets.size();
        s.cells += b.cells.size();
        s.registers += b.registers.size();
        s.latches += b.latches.size();
        for (const auto& r : b.registers)
            s.registerBits += r.q.width();
    }
    return s;
}

std::optional<InstanceId> Design::findInstance(std::string_view hierPath) const {
    for (std::size_t i = 0; i < instances.size(); ++i) {
        if (instances[i].hierPath == hierPath)
            return InstanceId{static_cast<std::uint32_t>(i)};
    }
    return std::nullopt;
}

} // namespace opencdc::ir
