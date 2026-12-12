// VHDL sequential statements, processes and concurrent assignments.
//
// A process is executed symbolically: variables take their new value
// immediately, signal assignments are collected as next values, if/case
// branches are merged with multiplexers. Loops are unrolled (their bounds
// are static); return / exit / next are handled with execution conditions
// ("alive"), so code after them only takes effect on the paths that did not
// leave. The result is turned into registers (clocked processes), plain
// connections or latches (combinational processes).

#include "frontend/vhdl/VhdlElab.h"

#include <algorithm>
#include <functional>

namespace opencdc::vhdl {

namespace {

using ir::SigSpec;

SigSpec one() {
    return SigSpec::constant(1, 1);
}
SigSpec zero() {
    return SigSpec::constant(0, 1);
}
bool isOne(const SigSpec& s) {
    auto c = s.asConst();
    return c && c->width() == 1 && (*c)[0] == ir::Logic::L1;
}
bool isZero(const SigSpec& s) {
    auto c = s.asConst();
    return c && c->width() == 1 && (*c)[0] == ir::Logic::L0;
}

void markBits(BitMask& m, std::uint32_t total, std::uint32_t off, std::uint32_t w) {
    if (m.size() < total)
        m.resize(total, false);
    for (std::uint32_t i = off; i < off + w && i < total; ++i)
        m[i] = true;
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> runs(const BitMask& m) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
    std::uint32_t i = 0;
    const auto n = static_cast<std::uint32_t>(m.size());
    while (i < n) {
        if (!m[i]) {
            ++i;
            continue;
        }
        std::uint32_t j = i;
        while (j < n && m[j])
            ++j;
        out.emplace_back(i, j - i);
        i = j;
    }
    return out;
}

// Copy or skip consecutive pieces without starting over at the first chunk.
struct SignalCursor {
    std::vector<ir::SigChunk>::const_iterator chunk;
    std::uint32_t offset = 0;

    void advance(std::uint32_t width, SigSpec* copy = nullptr) {
        while (width != 0) {
            const auto count = std::min(width, chunk->width - offset);
            if (copy) {
                if (chunk->isConst())
                    copy->append({{}, 0, count, chunk->constant.extract(offset, count)});
                else
                    copy->append({chunk->net, chunk->offset + offset, count, {}});
            }
            width -= count;
            offset += count;
            if (offset == chunk->width) {
                ++chunk;
                offset = 0;
            }
        }
    }
};

} // namespace

// ---------------------------------------------------------------------------
// helpers on conditions
// ---------------------------------------------------------------------------

namespace {

struct CondOps {
    Elaborator& E;
    Loc l;
    SigSpec andB(const SigSpec& a, const SigSpec& b) const {
        if (isZero(a) || isZero(b))
            return zero();
        if (isOne(a))
            return b;
        if (isOne(b))
            return a;
        return E.cell(ir::CellKind::And, {a, b}, 1, l);
    }
    SigSpec orB(const SigSpec& a, const SigSpec& b) const {
        if (isOne(a) || isOne(b))
            return one();
        if (isZero(a))
            return b;
        if (isZero(b))
            return a;
        return E.cell(ir::CellKind::Or, {a, b}, 1, l);
    }
    SigSpec notB(const SigSpec& a) const {
        if (isOne(a))
            return zero();
        if (isZero(a))
            return one();
        return E.cell(ir::CellKind::Not, {a}, 1, l);
    }
};

} // namespace

// ---------------------------------------------------------------------------
// Assignment
// ---------------------------------------------------------------------------

SigSpec Elaborator::assignIndexed(const Target& target, const SigSpec& base, const SigSpec& value,
                                  BitMask& written, Loc loc) {
    if (!body || !body->ed) {
        error("VHDL-NOT-STATIC", "variable index in a constant context", loc);
        return base;
    }
    std::uint32_t slots = 1;
    std::uint64_t lastEnd = static_cast<std::uint64_t>(target.regionOffset) + target.subOffset + target.width;
    for (const auto& axis : target.axes) {
        const auto length = axis.range.length();
        if (slots > kMaxObjectBits / length) {
            unsupported("IR-UNSUPPORTED-TARGET", "indexed assignment exceeds the supported array width", loc);
            return base;
        }
        slots *= static_cast<std::uint32_t>(length);
        lastEnd += (length - 1) * axis.stride;
    }
    if (lastEnd > base.width() || slots > base.width() / target.width) {
        unsupported("IR-UNSUPPORTED-TARGET", "indexed assignment does not match the available array bits", loc);
        return base;
    }

    // Coalesce the innermost contiguous axes. Visit the remaining spans in
    // physical LSB order, both for packing and for writing the result back.
    std::uint32_t runWidth = target.width;
    std::size_t spaced = 0;
    for (; spaced < target.axes.size(); ++spaced) {
        const auto& axis = target.axes[spaced];
        const auto length = static_cast<std::uint32_t>(axis.range.length());
        if (length > 1 && axis.stride != runWidth)
            break;
        runWidth *= length;
    }
    const auto blocks = (slots * target.width) / runWidth;
    auto visit = [&](auto&& span) {
        std::uint32_t previousEnd = 0;
        for (std::uint32_t block = 0; block < blocks; ++block) {
            checkpoint();
            auto digits = block;
            auto offset = target.regionOffset + target.subOffset;
            for (std::size_t d = spaced; d < target.axes.size(); ++d) {
                const auto& axis = target.axes[d];
                const auto length = static_cast<std::uint32_t>(axis.range.length());
                offset += (digits % length) * axis.stride;
                digits /= length;
            }
            span(offset, offset - previousEnd);
            previousEnd = offset + runWidth;
        }
        return previousEnd;
    };
    SigSpec packed;
    SignalCursor packer{base.chunks().begin()};
    visit([&](std::uint32_t, std::uint32_t gap) {
        packer.advance(gap);
        packer.advance(runWidth, &packed);
    });

    using ir::CellKind;
    auto k32 = [](std::int64_t n) { return SigSpec::constant(static_cast<std::uint64_t>(n), 32); };
    SigSpec flat;
    SigSpec valid = one();
    const CondOps conds{*this, loc};
    for (auto axis = target.axes.rbegin(); axis != target.axes.rend(); ++axis) {
        const IntRange& range = axis->range;
        const auto bits = std::max(32U, axis->index.width());
        const SigSpec index = axis->index.resized(bits, axis->isSigned);
        const auto low = SigSpec::constant(static_cast<std::uint64_t>(range.low()), bits);
        const auto high = SigSpec::constant(static_cast<std::uint64_t>(range.high()), bits);
        const auto inRange = range.left == range.right
                                 ? cell(CellKind::Eq, {index, low}, 1, loc)
                                 : conds.andB(cell(CellKind::Le, {low, index}, 1, loc, axis->isSigned),
                                              cell(CellKind::Le, {index, high}, 1, loc, axis->isSigned));
        valid = conds.andB(valid, inRange);
        if (range.left == range.right)
            continue;
        const auto right = k32(range.right);
        const auto ix = index.resized(32, false);
        auto position = cell(CellKind::Sub,
                             range.ascending ? std::vector<SigSpec>{right, ix} : std::vector<SigSpec>{ix, right},
                             32, loc);
        if (flat.empty())
            flat = std::move(position);
        else
            flat = cell(CellKind::Add,
                        {cell(CellKind::Mul, {flat, k32(static_cast<std::int64_t>(range.length()))}, 32, loc), position},
                        32, loc);
    }

    // Reject an out-of-range index on any axis before the flattened write.
    // In particular, the inner index may not carry into the neighboring row.
    ir::Cell insert;
    insert.kind = CellKind::DynInsert;
    insert.width = packed.width();
    insert.elemWidth = target.width;
    insert.isSigned = true;
    insert.rangeLeft = static_cast<std::int32_t>(slots - 1);
    insert.rangeRight = 0;
    insert.origin = srcLoc(loc);
    insert.inputs = {std::move(packed), mux(valid, k32(-1), flat.empty() ? k32(0) : flat, loc), value};
    const auto inserted = body->ed->emit(std::move(insert));

    SigSpec result;
    SignalCursor oldBits{base.chunks().begin()};
    SignalCursor newBits{inserted.chunks().begin()};
    const auto last = visit([&](std::uint32_t offset, std::uint32_t gap) {
        oldBits.advance(gap, &result);
        oldBits.advance(runWidth);
        newBits.advance(runWidth, &result);
        markBits(written, base.width(), offset, runWidth);
    });
    oldBits.advance(base.width() - last, &result);
    return result;
}

void Elaborator::assign(const std::vector<Target>& targets, const SVal& value, bool signal, Ctx& ctx, Loc l) {
    if (!ctx.st) {
        error("VHDL-ASSIGN", "assignment outside a process", l);
        return;
    }
    ProcState& st = *ctx.st;
    if (isZero(st.alive))
        return;
    if (targets.size() > 1 || (targets.size() == 1 && targets.front().sliceElement)) {
        // aggregate target (or the elements of a variable-offset slice, also a
        // slice of one element): split the value, left target = most significant bits
        SigSpec bits = bitsOf(value, l);
        std::uint32_t total = 0;
        for (const auto& t : targets)
            total += t.width;
        if (bits.width() != total) {
            error("VHDL-LENGTH", "aggregate target has " + std::to_string(total) + " bit(s), value has " +
                                     std::to_string(bits.width()),
                  l);
            return;
        }
        // least significant part first (same register order as a Verilog concatenation target)
        std::uint32_t lo = 0;
        for (auto it = targets.rbegin(); it != targets.rend(); ++it) {
            Target one = *it;
            one.sliceElement = false;
            assign({one}, makeBits(it->type, bits.extract(lo, it->width)), signal, ctx, l);
            lo += it->width;
        }
        return;
    }
    if (targets.empty())
        return;
    const Target& t = targets.front();
    Object& o = object(t.object);
    if (signal && o.formalSignal)
        signal = false; // written in the procedure, copied to the signal actual at its end
    if (signal != o.isSignal) {
        error("VHDL-ASSIGN", std::string(signal ? "signal assignment (<=) to variable '" : "variable assignment (:=) to signal '") +
                                 o.name + "'",
              l);
        return;
    }
    if (o.isPort && o.mode == Mode::In) {
        error("VHDL-ASSIGN", "assignment to input port '" + o.name + "'", l);
        return;
    }
    if (o.implicitGuard) {
        error("VHDL-ASSIGN", "assignment to implicit signal '" + o.name + "'", l);
        return;
    }
    if (o.guardedSignal) {
        unsupported("IR-UNSUPPORTED-GUARDED", "assignment to guarded signal '" + o.name + "'", l);
        return;
    }
    SVal v = t.type ? convert(value, t.type, ctx, l) : value;
    if (!v.valid())
        return;
    const auto W = bitWidth(*o.type);
    // whole-object assignment of a known value: keep the value (also for
    // types without hardware representation, e.g. real variables)
    if (!signal && v.known() && !t.dynamic && !t.masked && t.offset == 0 && (!W || t.width == *W) &&
        isOne(st.alive)) {
        SVal nv = v;
        nv.type = o.type;
        // a part that covers every bit (the only field of a record, r.d := x):
        // the value takes the object's shape through its bits
        if (W && t.type && &t.type->baseType() != &o.type->baseType())
            nv = makeBits(o.type, bitsOf(v, l));
        st.cur[t.object] = nv;
        if (W) {
            markBits(st.any[t.object], *W, 0, *W);
            markBits(st.all[t.object], *W, 0, *W);
        }
        return;
    }
    if (!W) {
        error("VHDL-NO-HARDWARE", "'" + o.name + "' of type '" + o.type->name + "' has no hardware representation", l);
        return;
    }
    SigSpec base;
    if (signal) {
        if (const SigSpec* n = st.nba.find(t.object))
            base = *n;
        else
            base = o.storage;
    }
    else if (!t.dynamic && !t.masked && t.offset == 0 && t.width == *W && isOne(st.alive)) {
        // the whole variable is overwritten: its previous value is not read
        base = SigSpec::allX(*W);
    }
    else {
        const bool saved = ownRead_; // a write modifies this writer's copy of a shared memory
        ownRead_ = true;
        base = bitsOf(readObject(t.object, ctx, l), l);
        ownRead_ = saved;
    }
    if (base.width() != *W)
        base = base.resized(*W, false);
    SigSpec vb = bitsOf(v, l);
    SigSpec nb;
    if (t.masked) {
        // each element of the region: the value's element when its index is
        // within [maskLow, maskHigh], otherwise unchanged
        if (vb.width() != t.regionWidth) {
            error("VHDL-LENGTH", "value has " + std::to_string(vb.width()) + " bit(s), target '" + o.name +
                                     "' has " + std::to_string(t.regionWidth),
                  l);
            return;
        }
        SigSpec region = base.extract(t.regionOffset, t.regionWidth);
        const auto n = t.range.length();
        for (std::uint64_t p = 0; p < n; ++p) {
            const std::int64_t index = t.range.ascending ? t.range.left + static_cast<std::int64_t>(p)
                                                         : t.range.left - static_cast<std::int64_t>(p);
            const SigSpec k = SigSpec::constant(static_cast<std::uint64_t>(index), 32);
            const SigSpec in = cell(ir::CellKind::LogicAnd,
                                    {cell(ir::CellKind::Le, {t.maskLow, k}, 1, l, true),
                                     cell(ir::CellKind::Le, {k, t.maskHigh}, 1, l, true)},
                                    1, l);
            const auto off = static_cast<std::uint32_t>((n - 1 - p) * t.elemWidth);
            region = region.replaced(off, mux(in, region.extract(off, t.elemWidth), vb.extract(off, t.elemWidth), l));
        }
        nb = base.replaced(t.regionOffset, region);
    }
    else if (!t.dynamic) {
        if (vb.width() != t.width) {
            error("VHDL-LENGTH", "value has " + std::to_string(vb.width()) + " bit(s), target '" + o.name + "' part has " +
                                     std::to_string(t.width),
                  l);
            return;
        }
        nb = base.replaced(t.offset, vb);
    }
    else if (!t.axes.empty()) {
        if (vb.width() != t.width || t.width == 0) {
            error("VHDL-LENGTH", "value has " + std::to_string(vb.width()) + " bit(s), target part of '" + o.name +
                                     "' has " + std::to_string(t.width),
                  l);
            return;
        }
        nb = assignIndexed(t, base, vb, st.any[t.object], l);
    }
    else {
        SigSpec elem = vb.resized(t.elemWidth, false);
        if (t.sub) {
            // part of the element: read the element, replace the part, write it back
            if (vb.width() != t.width) {
                error("VHDL-LENGTH", "value has " + std::to_string(vb.width()) + " bit(s), target part of '" + o.name +
                                         "' has " + std::to_string(t.width),
                      l);
                return;
            }
            ir::Cell s;
            s.kind = ir::CellKind::DynSelect;
            s.inputs = {base.extract(t.regionOffset, t.regionWidth), t.index};
            s.width = t.elemWidth;
            s.elemWidth = t.elemWidth;
            s.isSigned = t.indexSigned;
            s.rangeLeft = static_cast<std::int32_t>(t.range.left);
            s.rangeRight = static_cast<std::int32_t>(t.range.right);
            s.origin = srcLoc(l);
            if (!body || !body->ed) {
                error("VHDL-NOT-STATIC", "variable index in a constant context", l);
                return;
            }
            elem = body->ed->emit(std::move(s)).replaced(t.subOffset, vb);
        }
        ir::Cell c;
        c.kind = ir::CellKind::DynInsert;
        c.inputs = {base.extract(t.regionOffset, t.regionWidth), t.index, elem};
        c.width = t.regionWidth;
        c.elemWidth = t.elemWidth;
        c.isSigned = t.indexSigned;
        c.rangeLeft = static_cast<std::int32_t>(t.range.left);
        c.rangeRight = static_cast<std::int32_t>(t.range.right);
        c.origin = srcLoc(l);
        SigSpec region;
        if (body && body->ed)
            region = body->ed->emit(std::move(c));
        else {
            error("VHDL-NOT-STATIC", "variable index in a constant context", l);
            return;
        }
        nb = base.replaced(t.regionOffset, region);
    }
    if (!isOne(st.alive))
        nb = mux(st.alive, base, nb, l);
    if (signal)
        st.nba[t.object] = nb;
    else
        st.cur[t.object] = makeBits(o.type, nb);
    if (!t.axes.empty()) {
        (void)st.all[t.object];
        return;
    }
    const std::uint32_t off = t.dynamic || t.masked ? t.regionOffset : t.offset;
    const std::uint32_t w = t.dynamic || t.masked ? t.regionWidth : t.width;
    markBits(st.any[t.object], *W, off, w);
    if (!t.dynamic && !t.masked && isOne(st.alive))
        markBits(st.all[t.object], *W, off, w);
    else
        (void)st.all[t.object];
}

// ---------------------------------------------------------------------------
// Merge
// ---------------------------------------------------------------------------

void Elaborator::mergeStates(const ir::SigSpec& cond, ProcState& t, ProcState& f, ProcState& out, Loc l) {
    auto pick = [&](const SigSpec& a, const SigSpec& b) { return mux(cond, a, b, l); }; // a: cond false
    Ctx dummy;
    // variables
    auto varValue = [&](ProcState& s, int idx) -> SVal {
        if (const SVal* v = s.cur.find(idx))
            return *v;
        Object& o = object(idx);
        if (!o.storage.empty()) {
            o.readInitial = true;
            return SVal{o.type, std::nullopt, o.storage};
        }
        return o.initial.valid() ? o.initial : initialValue(o, l);
    };
    std::vector<int> vars;
    for (const auto& [k, v] : t.cur)
        vars.push_back(k);
    for (const auto& [k, v] : f.cur)
        if (std::ranges::find(vars, k) == vars.end())
            vars.push_back(k);
    for (int idx : vars) {
        SVal a = varValue(f, idx);
        SVal b = varValue(t, idx);
        if (a.known() && b.known() && *a.value == *b.value) {
            out.cur[idx] = a;
            continue;
        }
        if (!a.valid() || !b.valid())
            continue;
        if (!bitWidth(*object(idx).type)) {
            error("VHDL-NOT-STATIC", "variable '" + object(idx).name + "' of type '" + object(idx).type->name +
                                         "' depends on a non-static condition",
                  l);
            out.cur[idx] = a;
            continue;
        }
        out.cur[idx] = makeBits(object(idx).type, pick(bitsOf(a, l), bitsOf(b, l)));
    }
    // signals
    std::vector<int> sigs;
    for (const auto& [k, v] : t.nba)
        sigs.push_back(k);
    for (const auto& [k, v] : f.nba)
        if (std::ranges::find(sigs, k) == sigs.end())
            sigs.push_back(k);
    for (int idx : sigs) {
        const SigSpec* a = f.nba.find(idx);
        const SigSpec* b = t.nba.find(idx);
        SigSpec av = a ? *a : object(idx).storage;
        SigSpec bv = b ? *b : object(idx).storage;
        out.nba[idx] = av == bv ? av : pick(av, bv);
    }
    // masks
    auto mergeMasks = [](OrderedMap<int, BitMask>& tm, OrderedMap<int, BitMask>& fm, OrderedMap<int, BitMask>& om,
                         bool isAll) {
        std::vector<int> keys;
        for (const auto& [k, v] : tm)
            keys.push_back(k);
        for (const auto& [k, v] : fm)
            if (std::ranges::find(keys, k) == keys.end())
                keys.push_back(k);
        for (int k : keys) {
            const BitMask* a = tm.find(k);
            const BitMask* b = fm.find(k);
            const std::size_t n = std::max(a ? a->size() : 0, b ? b->size() : 0);
            BitMask m(n, false);
            for (std::size_t i = 0; i < n; ++i) {
                const bool av = a && i < a->size() && (*a)[i];
                const bool bv = b && i < b->size() && (*b)[i];
                m[i] = isAll ? (av && bv) : (av || bv);
            }
            om[k] = std::move(m);
        }
    };
    mergeMasks(t.any, f.any, out.any, false);
    mergeMasks(t.all, f.all, out.all, true);
    out.alive = t.alive == f.alive ? t.alive : pick(f.alive, t.alive);
    out.returned = t.returned == f.returned ? t.returned : pick(f.returned, t.returned);
    out.loops = t.loops;
    for (std::size_t k = 0; k < out.loops.size() && k < f.loops.size(); ++k) {
        if (t.loops[k].exit != f.loops[k].exit)
            out.loops[k].exit = pick(f.loops[k].exit, t.loops[k].exit);
        if (t.loops[k].skip != f.loops[k].skip)
            out.loops[k].skip = pick(f.loops[k].skip, t.loops[k].skip);
    }
    if (t.retValue.valid() && f.retValue.valid()) {
        if (t.retValue.known() && f.retValue.known() && *t.retValue.value == *f.retValue.value)
            out.retValue = t.retValue;
        else if (!bitWidth(*t.retValue.type))
            out.retValue = isOne(cond) ? t.retValue : f.retValue;
        else
            out.retValue = makeBits(t.retValue.type, pick(bitsOf(f.retValue, l), bitsOf(t.retValue, l)));
    }
    else {
        out.retValue = t.retValue.valid() ? t.retValue : f.retValue;
    }
    (void)dummy;
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

void Elaborator::execList(const std::vector<StmtPtr>& list, Ctx& ctx) {
    for (const auto& s : list) {
        if (ctx.st && isZero(ctx.st->alive))
            return;
        exec(*s, ctx);
    }
}

namespace {

/// Recomputes "alive" from the innermost loop frame and the return flag.
SigSpec frameAlive(const ProcState& st, const CondOps& ops, std::size_t upto) {
    SigSpec a = upto < st.loops.size() ? st.loops[upto].aliveStart : one();
    for (std::size_t k = 0; k <= upto && k < st.loops.size(); ++k)
        a = ops.andB(a, ops.andB(ops.notB(st.loops[k].exit), ops.notB(st.loops[k].skip)));
    return ops.andB(a, ops.notB(st.returned));
}

} // namespace

void Elaborator::exec(const Stmt& s, Ctx& ctx) {
    if (ctx.sawUnsupportedWait())
        return;
    checkpoint();
    ProcState& st = *ctx.st;
    const CondOps ops{*this, s.loc};
    auto condBit = [&](const Expr& c) -> SVal {
        SVal v = eval(c, ctx, std_.boolean);
        if (v.valid() && v.type->baseTag() == TypeTag::StdUlogic)
            v = makeBits(std_.boolean, bitsOf(v, c.loc)); // VHDL-2008 implicit ??
        else if (v.valid() && v.type->baseTag() != TypeTag::Boolean && v.type->baseTag() != TypeTag::Bit)
            error("VHDL-TYPE", "condition must be boolean, not '" + v.type->name + "'", c.loc);
        return v;
    };

    switch (s.kind) {
        case StmtKind::Null:
        case StmtKind::Assert:
        case StmtKind::Report:
        case StmtKind::Ignored: return;

        case StmtKind::VariableAssign:
        case StmtKind::SignalAssign: {
            const bool signal = s.kind == StmtKind::SignalAssign;
            std::vector<Target> tg;
            const Type* tt = nullptr;
            // a slice target with variable bounds is understood for (others => x) values
            auto othersOnly = [](const Expr* v) {
                return v && v->kind == ExprKind::Aggregate && v->elements.size() == 1 &&
                       v->elements[0].choices.size() == 1 && v->elements[0].choices[0] &&
                       v->elements[0].choices[0]->kind == ExprKind::Others;
            };
            othersValue_ = s.form == Stmt::Form::Simple && s.alts.size() == 1 && !s.alts[0].wave.empty() &&
                           othersOnly(s.alts[0].wave[0].value.get());
            const bool okTargets = targets(*s.target, ctx, tg, &tt);
            othersValue_ = false;
            if (!okTargets)
                return;
            if (!tt && tg.size() > 1) {
                // aggregate target: the value's type comes from the right-hand side
            }
            auto valueOf = [&](const AssignAlt& a) -> SVal {
                if (a.wave.empty())
                    return SVal{};
                if (a.wave.size() > 1 && !reported_.contains("wave:" + std::to_string(s.loc.line)))
                    reported_.insert("wave:" + std::to_string(s.loc.line));
                if (!a.wave[0].value)
                    return SVal{};
                return eval(*a.wave[0].value, ctx, tt);
            };
            if (s.form == Stmt::Form::Simple) {
                if (s.alts.empty() || s.alts[0].unaffected)
                    return;
                SVal v = valueOf(s.alts[0]);
                if (v.valid())
                    assign(tg, v, signal, ctx, s.loc);
                return;
            }
            // conditional / selected forms: an if / case over the same target
            std::vector<SigSpec> conds;
            if (s.form == Stmt::Form::Selected) {
                SVal sel = eval(*s.selector, ctx, nullptr);
                for (const auto& a : s.alts) {
                    SigSpec c = zero();
                    for (const auto& ch : a.choices) {
                        if (ch->kind == ExprKind::Others) {
                            c = one();
                            break;
                        }
                        SigSpec m;
                        if (ch->kind == ExprKind::Range || ch->kind == ExprKind::Subtype) {
                            auto r = discreteRange(*ch, ctx);
                            if (!r)
                                continue;
                            SVal lo = makeConst(sel.type, Value::integer(r->low()));
                            SVal hi = makeConst(sel.type, Value::integer(r->high()));
                            std::vector<SVal> a1{sel, lo};
                            std::vector<SVal> a2{sel, hi};
                            m = ops.andB(bitsOf(applyPredefined(Op::Ge, a1, std_.boolean, ctx, ch->loc), ch->loc),
                                         bitsOf(applyPredefined(Op::Le, a2, std_.boolean, ctx, ch->loc), ch->loc));
                        }
                        else {
                            SVal cv = convert(eval(*ch, ctx, sel.type), sel.type, ctx, ch->loc);
                            if (s.matching) {
                                m = cell(ir::CellKind::EqWild, {bitsOf(sel, ch->loc), bitsOf(cv, ch->loc)}, 1, ch->loc);
                            }
                            else {
                                std::vector<SVal> args{sel, cv};
                                m = bitsOf(applyPredefined(Op::Eq, args, std_.boolean, ctx, ch->loc), ch->loc);
                            }
                        }
                        c = ops.orB(c, m);
                    }
                    conds.push_back(c);
                }
                // as for case statements, VHDL requires the choices to cover every
                // value of the selector's subtype: the last alternative takes the rest
                // (encodings outside the subtype do not occur), no latch
                if (!conds.empty())
                    conds.back() = one();
            }
            else {
                for (const auto& a : s.alts)
                    conds.push_back(a.cond ? bitsOf(condBit(*a.cond), a.loc) : one());
                // conditions that together cover every two-state value (H40 = '1' and
                // e = '0' ... H40 = '0' and e = '1'): the last one takes the rest, as
                // synthesis reads it (no latch)
                if (conds.size() > 1 && s.alts.back().cond && !s.alts.back().unaffected && body && body->ed) {
                    ir::SigSpec any = conds.front();
                    for (std::size_t k = 1; k < conds.size(); ++k)
                        any = ops.orB(any, conds[k]);
                    if (body->ed->alwaysTrue(any))
                        conds.back() = one();
                }
            }
            // fold from the last alternative: v = c0 ? v0 : (c1 ? v1 : ... hold)
            ProcState saved = st;
            std::vector<ProcState> branchStates;
            // execute as nested if/else so that partial assignment semantics are kept
            std::function<void(std::size_t, ProcState&)> run = [&](std::size_t k, ProcState& state) {
                if (k >= s.alts.size())
                    return;
                const auto& a = s.alts[k];
                const SigSpec& c = conds[k];
                Ctx c2 = ctx;
                c2.st = &state;
                if (isOne(c)) {
                    if (!a.unaffected) {
                        SVal v = valueOf(a);
                        if (v.valid())
                            assign(tg, v, signal, c2, a.loc);
                    }
                    return;
                }
                if (isZero(c)) {
                    run(k + 1, state);
                    return;
                }
                ProcState tst = state;
                Ctx ct = ctx;
                ct.st = &tst;
                if (!a.unaffected) {
                    SVal v = valueOf(a);
                    if (v.valid())
                        assign(tg, v, signal, ct, a.loc);
                }
                ProcState fst = state;
                run(k + 1, fst);
                ProcState merged;
                mergeStates(c, tst, fst, merged, a.loc);
                state = std::move(merged);
            };
            run(0, st);
            (void)saved;
            return;
        }

        case StmtKind::If: {
            std::function<void(std::size_t, ProcState&)> run = [&](std::size_t k, ProcState& state) {
                if (k >= s.branches.size())
                    return;
                const IfBranch& b = s.branches[k];
                Ctx c2 = ctx;
                c2.st = &state;
                if (!b.cond) {
                    execList(b.body, c2);
                    return;
                }
                SVal cv = condBit(*b.cond);
                if (!cv.valid())
                    return;
                if (cv.known()) {
                    if (cv.value->i != 0)
                        execList(b.body, c2);
                    else
                        run(k + 1, state);
                    return;
                }
                const SigSpec c = toBool(bitsOf(cv, b.loc), b.loc);
                ProcState tst = state;
                Ctx ct = ctx;
                ct.st = &tst;
                execList(b.body, ct);
                ProcState fst = state;
                run(k + 1, fst);
                ProcState merged;
                mergeStates(c, tst, fst, merged, b.loc);
                state = std::move(merged);
            };
            run(0, st);
            return;
        }

        case StmtKind::Case: {
            SVal sel = eval(*s.selector, ctx, nullptr);
            if (!sel.valid())
                return;
            // conditions per alternative
            std::vector<SigSpec> conds;
            std::vector<bool> isOthers;
            std::optional<std::size_t> staticPick;
            for (std::size_t k = 0; k < s.caseAlts.size(); ++k) {
                const CaseAlt& a = s.caseAlts[k];
                SigSpec c = zero();
                bool others = false;
                for (const auto& ch : a.choices) {
                    if (ch->kind == ExprKind::Others) {
                        others = true;
                        continue;
                    }
                    SigSpec m;
                    bool range = ch->kind == ExprKind::Range || ch->kind == ExprKind::Subtype;
                    if (!range && (ch->kind == ExprKind::Simple || ch->kind == ExprKind::Selected)) {
                        auto syms = resolveName(*ch, ctx, true);
                        range = !syms.empty() && syms.front()->kind == SymKind::Type;
                    }
                    if (range) {
                        auto r = discreteRange(*ch, ctx);
                        if (!r)
                            continue;
                        SVal lo = makeConst(sel.type, Value::integer(r->low()));
                        SVal hi = makeConst(sel.type, Value::integer(r->high()));
                        std::vector<SVal> a1{sel, lo};
                        std::vector<SVal> a2{sel, hi};
                        m = ops.andB(bitsOf(applyPredefined(Op::Ge, a1, std_.boolean, ctx, ch->loc), ch->loc),
                                     bitsOf(applyPredefined(Op::Le, a2, std_.boolean, ctx, ch->loc), ch->loc));
                    }
                    else {
                        // a string choice whose length differs from the selector's: an error in IEEE 1076,
                        // a warning that the choice never matches in other tools (Quartus "choice is
                        // outside the range of the select"); Digilent usb2device mixes 6- and 7-bit choices
                        if ((ch->kind == ExprKind::String || ch->kind == ExprKind::BitString) && sel.type &&
                            sel.type->isArray() && sel.type->indexRanges.size() == 1 && sel.type->indexRanges[0] &&
                            sel.type->indexRanges[0]->length() != ch->text.size()) {
                            warn("VHDL-LENGTH",
                                    "case choice has " + std::to_string(ch->text.size()) + " element(s), the selector " +
                                        std::to_string(sel.type->indexRanges[0]->length()) +
                                        ": the choice never matches (an error in IEEE 1076)",
                                    ch->loc);
                            continue;
                        }
                        SVal cv = convert(eval(*ch, ctx, sel.type), sel.type, ctx, ch->loc);
                        if (!cv.valid())
                            continue;
                        if (s.matching) {
                            m = cell(ir::CellKind::EqWild, {bitsOf(sel, ch->loc), bitsOf(cv, ch->loc)}, 1, ch->loc);
                        }
                        else {
                            std::vector<SVal> args{sel, cv};
                            m = bitsOf(applyPredefined(Op::Eq, args, std_.boolean, ctx, ch->loc), ch->loc);
                        }
                    }
                    c = ops.orB(c, m);
                }
                if (others)
                    c = one();
                if (sel.known() && isOne(c) && !staticPick)
                    staticPick = k;
                conds.push_back(c);
                isOthers.push_back(others);
            }
            if (sel.known()) {
                if (staticPick) {
                    Ctx c2 = ctx;
                    execList(s.caseAlts[*staticPick].body, c2);
                }
                return;
            }
            // VHDL requires the choices to cover every value of the selector's
            // subtype: when no earlier alternative matched, the last one does
            // (encodings outside the subtype, such as the fourth code of a
            // three-literal enumeration, do not occur)
            if (!conds.empty())
                conds.back() = one();
            // a final 'when others' after choices that already cover every two-state
            // value (all 8 codes of a 3-bit selector, then 'when others => null'):
            // it only stands for the non-binary values ('X', 'Z' ...), which hardware
            // does not have; the last explicit alternative takes the rest
            if (conds.size() > 1 && isOthers.back() && s.caseAlts.back().choices.size() == 1 && body && body->ed) {
                SigSpec any = conds.front();
                for (std::size_t k = 1; k + 1 < conds.size(); ++k)
                    any = ops.orB(any, conds[k]);
                if (body->ed->alwaysTrue(any)) {
                    conds[conds.size() - 2] = one();
                    conds.back() = zero();
                }
            }
            std::function<void(std::size_t, ProcState&)> run = [&](std::size_t k, ProcState& state) {
                if (k >= s.caseAlts.size())
                    return;
                Ctx c2 = ctx;
                c2.st = &state;
                if (isOne(conds[k])) {
                    execList(s.caseAlts[k].body, c2);
                    return;
                }
                if (isZero(conds[k])) {
                    run(k + 1, state);
                    return;
                }
                ProcState tst = state;
                Ctx ct = ctx;
                ct.st = &tst;
                execList(s.caseAlts[k].body, ct);
                ProcState fst = state;
                run(k + 1, fst);
                ProcState merged;
                mergeStates(conds[k], tst, fst, merged, s.caseAlts[k].loc);
                state = std::move(merged);
            };
            run(0, st);
            return;
        }

        case StmtKind::Loop: {
            ProcState::LoopFrame frame;
            frame.label = s.label.key;
            frame.aliveStart = st.alive;
            frame.exit = zero();
            frame.skip = zero();
            st.loops.push_back(frame);
            const std::size_t me = st.loops.size() - 1;
            std::uint64_t iter = 0;
            auto beginIteration = [&]() {
                st.loops[me].skip = zero();
                st.alive = frameAlive(st, ops, me);
            };
            auto tooMany = [&]() {
                if (ctx.sawUnsupportedWait())
                    return true;
                if (++iter > opts_.maxLoopIterations) {
                    error("VHDL-LOOP", "loop runs more than " + std::to_string(opts_.maxLoopIterations) +
                                           " iterations (or its exit condition is not static)",
                          s.loc);
                    return true;
                }
                return false;
            };
            if (s.loopKind == Stmt::LoopKind::For) {
                const Type* it = nullptr;
                auto r = discreteRange(*s.range, ctx, &it);
                if (r) {
                    Scope* ls = newScope(ctx.scope, ctx.scope->label);
                    Symbol* var = newSymbol(SymKind::Constant, s.loopVar.key, s.loopVar.text, s.loopVar.loc);
                    var->type = it ? it : std_.integer;
                    ls->add(var);
                    Ctx lc = ctx;
                    lc.scope = ls;
                    for (std::uint64_t k = 0; k < r->length(); ++k) {
                        if (tooMany())
                            break;
                        beginIteration();
                        if (isZero(st.alive))
                            break;
                        var->value = makeConst(var->type, Value::integer(r->indexAt(k)));
                        execList(s.body, lc);
                    }
                }
            }
            else {
                for (;;) {
                    if (tooMany())
                        break;
                    beginIteration();
                    if (isZero(st.alive))
                        break;
                    if (s.loopKind == Stmt::LoopKind::While) {
                        SVal c = condBit(*s.cond);
                        if (!c.valid() || isZero(st.alive)) // the condition read a file: the subprogram stopped
                            break;
                        if (!c.known()) {
                            unsupported("IR-UNSUPPORTED-LOOP", "while loop whose condition is not static", s.loc);
                            break;
                        }
                        if (c.value->i == 0)
                            break;
                    }
                    execList(s.body, ctx);
                    if (s.loopKind == Stmt::LoopKind::Plain && !isZero(st.loops[me].exit) &&
                        !isOne(st.loops[me].exit) && iter > 1024) {
                        unsupported("IR-UNSUPPORTED-LOOP", "loop whose exit condition is not static", s.loc);
                        break;
                    }
                    if (isOne(st.loops[me].exit))
                        break;
                }
            }
            // after the loop: paths that exited continue
            st.loops.pop_back();
            st.alive = st.loops.empty() ? ops.andB(frame.aliveStart, ops.notB(st.returned))
                                        : ops.andB(frame.aliveStart, frameAlive(st, ops, st.loops.size() - 1));
            if (st.loops.empty() && !isOne(frame.aliveStart))
                st.alive = ops.andB(frame.aliveStart, ops.notB(st.returned));
            return;
        }

        case StmtKind::Next:
        case StmtKind::Exit: {
            SigSpec c = st.alive;
            if (s.cond) {
                SVal cv = condBit(*s.cond);
                if (!cv.valid())
                    return;
                c = ops.andB(c, toBool(bitsOf(cv, s.loc), s.loc));
            }
            if (st.loops.empty()) {
                error("VHDL-LOOP", std::string(s.kind == StmtKind::Next ? "next" : "exit") + " outside a loop", s.loc);
                return;
            }
            std::size_t target = st.loops.size() - 1;
            if (!s.loopLabel.empty()) {
                bool found = false;
                for (std::size_t k = st.loops.size(); k-- > 0;)
                    if (st.loops[k].label == s.loopLabel.key) {
                        target = k;
                        found = true;
                        break;
                    }
                if (!found) {
                    error("VHDL-LOOP", "no enclosing loop labelled '" + s.loopLabel.text + "'", s.loc);
                    return;
                }
            }
            for (std::size_t k = target + 1; k < st.loops.size(); ++k)
                st.loops[k].exit = ops.orB(st.loops[k].exit, c);
            if (s.kind == StmtKind::Exit)
                st.loops[target].exit = ops.orB(st.loops[target].exit, c);
            else
                st.loops[target].skip = ops.orB(st.loops[target].skip, c);
            st.alive = ops.andB(st.alive, ops.notB(c));
            return;
        }

        case StmtKind::Return: {
            if (s.value) {
                SVal v = eval(*s.value, ctx, ctx.returnType);
                if (ctx.returnType)
                    v = convert(v, ctx.returnType, ctx, s.loc);
                if (!v.valid())
                    return;
                if (!st.retValue.valid() || isOne(st.alive)) {
                    st.retValue = v;
                }
                else if (bitWidth(*v.type)) {
                    st.retValue = makeBits(v.type, mux(st.alive, bitsOf(st.retValue, s.loc), bitsOf(v, s.loc), s.loc));
                }
                else {
                    error("VHDL-NOT-STATIC", "function returns a '" + v.type->name + "' under a non-static condition",
                          s.loc);
                }
            }
            st.returned = ops.orB(st.returned, st.alive);
            st.alive = zero();
            return;
        }

        case StmtKind::Wait:
            warn("VHDL-WAIT", "unsupported nested wait statement; enclosing process is not analyzed", s.loc);
            if (ctx.unsupportedWait)
                *ctx.unsupportedWait = true;
            return;

        case StmtKind::ProcCall: {
            const Expr& call = *s.call;
            const Expr* name = &call;
            static const std::vector<Assoc> none;
            const std::vector<Assoc>* args = &none;
            if (call.kind == ExprKind::Call) {
                name = call.prefix.get();
                args = &call.args;
            }
            auto syms = resolveName(*name, ctx);
            if (syms.empty())
                return;
            Symbol* p = chooseSubprogram(syms, *args, nullptr, false, ctx, s.loc);
            if (!p)
                return;
            std::vector<SVal> values;
            std::vector<std::vector<Target>> outs;
            if (!evalArgs(*p, *args, ctx, s.loc, values, outs))
                return;
            callSubprogram(*p, values, outs, nullptr, ctx, s.loc);
            return;
        }

        default:
            error("VHDL-STATEMENT", "concurrent statement inside a process", s.loc);
            return;
    }
}

// ---------------------------------------------------------------------------
// Clock edges
// ---------------------------------------------------------------------------

std::optional<std::pair<ir::SigSpec, ir::Edge>> Elaborator::clockEdge(const Expr& e, Ctx& ctx,
                                                                      std::vector<const Expr*>* rest) {
    if (rest)
        rest->clear();
    const Expr* x = &e;
    while (x->parenthesized && false)
        break;
    // rising_edge(clk) / falling_edge(clk)
    if (x->kind == ExprKind::Call && x->args.size() == 1 &&
        (x->prefix->kind == ExprKind::Simple || x->prefix->kind == ExprKind::Selected)) {
        auto syms = resolveName(*x->prefix, ctx, true);
        for (Symbol* s : syms) {
            if (s->kind == SymKind::Subprogram && (s->builtin == Builtin::RisingEdge || s->builtin == Builtin::FallingEdge)) {
                SVal clk = eval(*x->args[0].actual, ctx, nullptr);
                if (!clk.valid())
                    return std::nullopt;
                return std::make_pair(bitsOf(clk, x->loc).extract(0, 1),
                                      s->builtin == Builtin::RisingEdge ? ir::Edge::Pos : ir::Edge::Neg);
            }
        }
        return std::nullopt;
    }
    if (x->kind != ExprKind::Binary || x->op != Op::And)
        return std::nullopt;
    // clk'event and clk = '1'   (either order), not clk'stable and clk = '1'
    auto isEvent = [&](const Expr& a) -> const Expr* {
        if (a.kind == ExprKind::Attribute && a.ident.key == "event")
            return a.prefix.get();
        if (a.kind == ExprKind::Unary && a.op == Op::Not && a.lhs->kind == ExprKind::Attribute &&
            a.lhs->ident.key == "stable")
            return a.lhs->prefix.get();
        return nullptr;
    };
    auto level = [&](const Expr& a, const Expr& sig) -> std::optional<bool> {
        if (a.kind != ExprKind::Binary || a.op != Op::Eq)
            return std::nullopt;
        auto sameName = [](const Expr& p, const Expr& q) {
            return p.kind == q.kind && p.kind == ExprKind::Simple && p.ident.key == q.ident.key;
        };
        const Expr* lit = nullptr;
        if (sameName(*a.lhs, sig))
            lit = a.rhs.get();
        else if (sameName(*a.rhs, sig))
            lit = a.lhs.get();
        if (!lit || lit->kind != ExprKind::Character)
            return std::nullopt;
        if (lit->ident.key == "'1'")
            return true;
        if (lit->ident.key == "'0'")
            return false;
        return std::nullopt;
    };
    const Expr* ev = isEvent(*x->lhs);
    const Expr* other = x->rhs.get();
    if (!ev) {
        ev = isEvent(*x->rhs);
        other = x->lhs.get();
    }
    if (ev) {
        if (auto lv = level(*other, *ev)) {
            SVal clk = eval(*ev, ctx, nullptr);
            if (!clk.valid())
                return std::nullopt;
            return std::make_pair(bitsOf(clk, x->loc).extract(0, 1), *lv ? ir::Edge::Pos : ir::Edge::Neg);
        }
    }
    // EDGE and enable / enable and EDGE, also with several enables
    // (f32c: rising_edge(clk) and clk_enable = '1' and (not C_cache or dmem_cache_wait = '0'))
    std::vector<const Expr*> r;
    if (auto ce = clockEdge(*x->lhs, ctx, &r)) {
        if (rest) {
            *rest = std::move(r);
            rest->push_back(x->rhs.get());
        }
        return ce;
    }
    if (auto ce = clockEdge(*x->rhs, ctx, &r)) {
        if (rest) {
            *rest = std::move(r);
            rest->push_back(x->lhs.get());
        }
        return ce;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// Processes
// ---------------------------------------------------------------------------

namespace {

/// Splits the object's bit range [off, off+w) at net boundaries of its storage.
template <class F>
void forEachNetPiece(const SigSpec& storage, std::uint32_t off, std::uint32_t w, F&& fn) {
    std::uint32_t pos = 0;
    for (const auto& ch : storage.chunks()) {
        const std::uint32_t lo = std::max(pos, off);
        const std::uint32_t hi = std::min(pos + ch.width, off + w);
        if (lo < hi)
            fn(lo, hi - lo);
        pos += ch.width;
    }
}

} // namespace

void Elaborator::findSharedMemories(const std::vector<StmtPtr>& stmts, Scope& archScope) {
    // the variables of the architecture (shared) that a process assigns
    std::map<int, std::vector<const Stmt*>> writers;
    std::function<void(const std::vector<StmtPtr>&, std::set<int>&)> assigned =
        [&](const std::vector<StmtPtr>& list, std::set<int>& out) {
            for (const auto& sp : list) {
                const Stmt& s = *sp;
                if (s.kind == StmtKind::VariableAssign && s.target) {
                    const Expr* tgt = s.target.get();
                    while (tgt && (tgt->kind == ExprKind::Call ||
                                    tgt->kind == ExprKind::Selected) && tgt->prefix)
                        tgt = tgt->prefix.get();
                    if (tgt && tgt->kind == ExprKind::Simple)
                        if (const auto* syms = archScope.local(tgt->ident.key))
                            for (const Symbol* sym : *syms)
                                if (sym->kind == SymKind::Variable && sym->object >= 0 && sym->type &&
                                    sym->type->kind == TypeKind::Array)
                                    out.insert(sym->object);
                }
                for (const auto& b : s.branches)
                    assigned(b.body, out);
                for (const auto& a : s.caseAlts)
                    assigned(a.body, out);
                assigned(s.body, out);
            }
        };
    std::function<void(const std::vector<StmtPtr>&, Scope&)> walk = [&](const std::vector<StmtPtr>& list,
                                                                        Scope& sc) {
        for (const auto& sp : list) {
            const Stmt& s = *sp;
            if (s.kind == StmtKind::Process) {
                std::set<int> objs;
                assigned(s.body, objs);
                for (int o : objs)
                    writers[o].push_back(&s);
            }
            else if (s.kind == StmtKind::IfGenerate) {
                // every branch (the conditions are evaluated later, in their scopes): a writer in a
                // branch not taken keeps a copy that nothing drives, tied to 0 after the elaboration
                for (const auto& br : s.branches)
                    walk(br.body, sc);
            }
            else if (s.kind == StmtKind::Block || s.kind == StmtKind::ForGenerate) {
                walk(s.body, sc);
            }
            else if (s.kind == StmtKind::CaseGenerate) {
                for (const auto& a : s.caseAlts)
                    walk(a.body, sc);
            }
        }
    };
    walk(stmts, archScope);
    for (auto& [idx, list] : writers) {
        if (list.size() < 2)
            continue;
        SharedMemory m;
        m.writers = list;
        m.used.assign(list.size(), false);
        const Object& o = object(idx);
        m.copies.push_back(o.storage);
        for (std::size_t k = 1; k < list.size(); ++k) {
            SigSpec copy;
            for (const auto& ch : o.storage.chunks()) {
                if (ch.isConst()) {
                    copy.append(ch);
                    continue;
                }
                ir::Net n = body->body.net(ch.net);
                n.name += "#" + std::to_string(k + 1);
                const ir::NetId id = body->body.addNet(std::move(n));
                body->netOwner[static_cast<std::uint32_t>(id.index())] = static_cast<std::uint32_t>(idx);
                copy.append(SigSpec::net(id, ch.width, ch.offset));
            }
            m.copies.push_back(std::move(copy));
        }
        sharedMem_.emplace(idx, std::move(m));
    }
}

void Elaborator::lowerProcess(const Stmt& p, Scope& scope) {
    // a writer of a shared memory works on its own copy (restored when the outermost call ends)
    struct ProcGuard {
        Elaborator& e;
        const Stmt* saved;
        std::vector<std::pair<int, SigSpec>> restore;
        ~ProcGuard() {
            for (auto& [idx, st] : restore)
                e.object(idx).storage = std::move(st);
            e.curProc_ = saved;
        }
    } procGuard{*this, curProc_, {}};
    if (!curProc_) {
        curProc_ = &p;
        for (auto& [idx, m] : sharedMem_)
            for (std::size_t k = 0; k < m.writers.size(); ++k)
                if (m.writers[k] == &p) {
                    procGuard.restore.emplace_back(idx, object(idx).storage);
                    object(idx).storage = m.copies[k];
                    m.used[k] = true;
                }
    }
    // only clocked ifs (f32c: if falling_edge(clk) ... end if; if rising_edge(clk) and en1 then ... end if;
    // if rising_edge(clk) and en2 then ... end if;): one clocked process per clock edge, whose body holds
    // the ifs of that edge in order, each under its enables (a later assignment still wins)
    if (p.decls.empty() && p.body.size() >= 2) {
        struct Member {
            const Stmt* ifs;
            const Expr* edge;                 // the edge term of the condition
            std::vector<const Expr*> enables; // the other terms
        };
        struct Group {
            std::pair<SigSpec, ir::Edge> clock;
            std::vector<Member> members;
        };
        std::vector<Group> groups;
        bool split = true;
        for (const auto& st0 : p.body) {
            if (st0->kind != StmtKind::If || st0->branches.size() != 1 || !st0->branches[0].cond) {
                split = false;
                break;
            }
            ProcState probeSt;
            probeSt.alive = one();
            probeSt.returned = zero();
            Ctx probe;
            probe.scope = &scope;
            probe.st = &probeSt;
            std::vector<const Expr*> rest;
            auto ce = clockEdge(*st0->branches[0].cond, probe, &rest);
            // the edge term: the conjunct that is an edge alone
            const Expr* edge = nullptr;
            std::function<void(const Expr&)> find = [&](const Expr& x) {
                std::vector<const Expr*> r;
                if (edge || !clockEdge(x, probe, &r))
                    return;
                if (r.empty())
                    edge = &x;
                else if (x.kind == ExprKind::Binary && x.op == Op::And) {
                    find(*x.lhs);
                    find(*x.rhs);
                }
            };
            if (ce)
                find(*st0->branches[0].cond);
            if (!ce || !edge) {
                split = false;
                break;
            }
            auto g = std::ranges::find_if(groups, [&](const Group& x) { return x.clock == *ce; });
            if (g == groups.end()) {
                groups.push_back({*ce, {}});
                g = std::prev(groups.end());
            }
            g->members.push_back({st0.get(), edge, std::move(rest)});
        }
        if (split) {
            const std::string base = p.label.empty() ? "proc" + std::to_string(body->processCounter++) : p.label.text;
            for (std::size_t k = 0; k < groups.size(); ++k) {
                // non-owning views of the AST, released below
                std::vector<ExprPtr*> borrowedExprs;
                std::vector<std::pair<std::vector<StmtPtr>*, std::size_t>> borrowedStmts; // vectors grow: indexes
                Stmt part;
                part.kind = StmtKind::Process;
                part.loc = groups[k].members.front().ifs->loc;
                part.label.text = groups.size() == 1 ? base : base + "_" + std::to_string(k);
                part.label.key = part.label.text;
                std::ranges::transform(part.label.key, part.label.key.begin(),
                                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                auto outer = std::make_unique<Stmt>();
                outer->kind = StmtKind::If;
                outer->loc = part.loc;
                IfBranch ob;
                ob.loc = part.loc;
                ob.cond.reset(const_cast<Expr*>(groups[k].members.front().edge));
                outer->branches.push_back(std::move(ob));
                borrowedExprs.push_back(&outer->branches.back().cond);
                for (const auto& m : groups[k].members) {
                    std::vector<StmtPtr>* into = &outer->branches.back().body;
                    for (const Expr* en : m.enables) {
                        auto inner = std::make_unique<Stmt>();
                        inner->kind = StmtKind::If;
                        inner->loc = m.ifs->loc;
                        IfBranch ib;
                        ib.loc = m.ifs->loc;
                        ib.cond.reset(const_cast<Expr*>(en));
                        inner->branches.push_back(std::move(ib));
                        borrowedExprs.push_back(&inner->branches.back().cond);
                        into->push_back(std::move(inner));
                        into = &into->back()->branches.back().body;
                    }
                    for (const auto& st1 : m.ifs->branches[0].body) {
                        into->push_back(StmtPtr(st1.get()));
                        borrowedStmts.emplace_back(into, into->size() - 1);
                    }
                }
                part.body.push_back(std::move(outer));
                lowerProcess(part, scope);
                for (auto* e : borrowedExprs)
                    (void)e->release();
                for (const auto& [vec, idx] : borrowedStmts)
                    (void)(*vec)[idx].release();
            }
            return;
        }
    }
    const std::string label = p.label.empty() ? "proc" + std::to_string(body->processCounter++) : p.label.text;
    Scope* ps = newScope(&scope, label);
    ProcState st;
    st.alive = one();
    st.returned = zero();
    Ctx ctx;
    ctx.scope = ps;
    ctx.st = &st;
    bool unsupportedWait = false;
    ctx.unsupportedWait = &unsupportedWait;
    elaborateDeclarativePart(*ps, p.decls, ctx);
    const Loc l = p.loc;
    const SourceLocation origin = srcLoc(l);

    // --- find the clocked structure -------------------------------------
    struct AsyncBranch {
        const Expr* cond;
        const std::vector<StmtPtr>* body;
    };
    std::vector<AsyncBranch> asyncs;
    const std::vector<StmtPtr>* clockedBody = nullptr;
    std::vector<const Stmt*> prefix; // statements before the clocked if (variables only)
    std::vector<const Stmt*> tail; // signal assignments after the clocked if that read process variables
    std::vector<const Expr*> enableExprs; // all must hold
    std::optional<std::pair<SigSpec, ir::Edge>> clock;
    const auto& stmts = p.body;
    const bool hasSensitivityList = p.sensitivityAll || !p.sensitivity.empty();
    const Stmt* supportedWait = nullptr;
    std::size_t clockedIndex = stmts.size();
    if (!stmts.empty() && stmts.front()->kind == StmtKind::Wait) {
        // process ... begin wait until rising_edge(clk); ... end process;
        const Stmt& first = *stmts.front();
        if (!hasSensitivityList && first.cond && !first.value && first.sensitivity.empty()) {
            clock = clockEdge(*first.cond, ctx, &enableExprs);
            if (clock) {
                supportedWait = &first;
                clockedIndex = 0;
            }
        }
    }
    else {
        for (std::size_t k = 0; k < stmts.size() && !clock; ++k) {
            const Stmt& s = *stmts[k];
            if (s.kind != StmtKind::If)
                continue;
            for (std::size_t b = 0; b < s.branches.size(); ++b) {
                if (!s.branches[b].cond) {
                    // if rst = '1' then ... else if rising_edge(clk) then ... end if; end if;
                    // (the CSI-2 receiver's I2C controller): the nested if is an elsif
                    const auto& eb = s.branches[b].body;
                    if (b == 0 || eb.size() != 1 || eb[0]->kind != StmtKind::If || eb[0]->branches.empty() ||
                        !eb[0]->branches[0].cond)
                        break;
                    const Stmt& inner = *eb[0];
                    std::vector<const Expr*> rest;
                    auto ce = clockEdge(*inner.branches[0].cond, ctx, &rest);
                    if (!ce)
                        break;
                    clock = ce;
                    enableExprs = std::move(rest);
                    clockedIndex = k;
                    clockedBody = &inner.branches[0].body;
                    for (std::size_t a = 0; a < b; ++a)
                        asyncs.push_back({s.branches[a].cond.get(), &s.branches[a].body});
                    if (inner.branches.size() > 1 && !inner.branches[1].body.empty())
                        warn("VHDL-CLOCKED-ELSE", "statements after the clock edge branch of a clocked process are ignored",
                             inner.branches[1].loc);
                    break;
                }
                std::vector<const Expr*> rest;
                auto ce = clockEdge(*s.branches[b].cond, ctx, &rest);
                if (!ce)
                    continue;
                clock = ce;
                enableExprs = std::move(rest);
                clockedIndex = k;
                clockedBody = &s.branches[b].body;
                for (std::size_t a = 0; a < b; ++a)
                    asyncs.push_back({s.branches[a].cond.get(), &s.branches[a].body});
                if (b + 1 < s.branches.size() && !s.branches[b + 1].body.empty())
                    warn("VHDL-CLOCKED-ELSE", "statements after the clock edge branch of a clocked process are ignored",
                         s.branches[b + 1].loc);
                break;
            }
        }
        // if rising_edge(clk) then ... end if;
        // if rst = '1' then q <= INIT; end if;   -- later statement wins: asynchronous reset
        if (clock && clockedBody) {
            for (std::size_t k = clockedIndex + 1; k < stmts.size(); ++k) {
                const Stmt& s = *stmts[k];
                if (s.kind == StmtKind::If && s.branches.size() == 1 && s.branches[0].cond &&
                    !clockEdge(*s.branches[0].cond, ctx, nullptr)) {
                    asyncs.insert(asyncs.begin(), {s.branches[0].cond.get(), &s.branches[0].body});
                    continue;
                }
                if (s.kind == StmtKind::Null || s.kind == StmtKind::Wait)
                    continue;
                // sig <= var; after the clocked if (SURF: macMaster <= varMaster): the
                // variable keeps the value of the last clock edge, so the signal is a
                // function of the variable's register. Only process variables and
                // constants may be read there: a signal read would be sampled on both edges.
                if (s.kind == StmtKind::SignalAssign && s.form == Stmt::Form::Simple && s.alts.size() == 1 &&
                    !s.alts[0].wave.empty() && s.alts[0].wave[0].value && tailReadsOnlyVariables(s, *ps, ctx)) {
                    tail.push_back(&s);
                    continue;
                }
                warn("VHDL-CLOCKED-TAIL",
                     "statement after the clocked if of process '" + label +
                         "' is ignored (only 'if <reset> then ... end if' and signal assignments of process variables are "
                         "understood there)",
                     s.loc);
            }
        }
    }

    if (!hasSensitivityList && !clock && !stmts.empty() && stmts.back()->kind == StmtKind::Wait) {
        const Stmt& last = *stmts.back();
        // An unconditional terminal "wait on" acts as a sensitivity list.
        // An otherwise empty process with a bare wait never drives anything.
        if (!last.cond && !last.value && (!last.sensitivity.empty() || stmts.size() == 1))
            supportedWait = &last;
    }
    for (const auto& stmt : stmts) {
        if (stmt->kind == StmtKind::Wait && stmt.get() != supportedWait) {
            warn("VHDL-TESTBENCH", "process '" + label + "' uses an unsupported wait statement; process is not analyzed",
                 stmt->loc);
            return;
        }
    }

    // a combinational process: the objects written by it, from the final state
    auto emitCombinational = [&](ProcState& ps0) {
        for (const auto& [idx, anyMask] : ps0.any) {
            Object& o = object(idx);
            if (o.storage.empty())
                continue;
            SigSpec value;
            if (o.isSignal) {
                const SigSpec* v = ps0.nba.find(idx);
                if (!v)
                    continue;
                value = *v;
            }
            else {
                if (!o.readInitial)
                    continue; // variable written before every read: no storage
                const SVal* v = ps0.cur.find(idx);
                if (!v)
                    continue;
                value = bitsOf(*v, l);
            }
            const BitMask* allMask = ps0.all.find(idx);
            const auto W = o.storage.width();
            BitMask comb(W, false);
            BitMask latch(W, false);
            for (std::uint32_t i = 0; i < W && i < anyMask.size(); ++i) {
                if (!anyMask[i])
                    continue;
                // Bits written on every path: plain logic. For a variable this
                // holds too: its earlier value is only read where some bit is
                // read before being written (then the expression loops back).
                const bool full = allMask && i < allMask->size() && (*allMask)[i];
                if (full)
                    comb[i] = true;
                else
                    latch[i] = true;
            }
            for (const auto& [ro, rw] : runs(comb))
                forEachNetPiece(o.storage, ro, rw, [&](std::uint32_t off, std::uint32_t w) {
                    body->body.connections.push_back(
                        {o.storage.extract(off, w), value.extract(off, w), ir::ConnKind::Process, origin});
                });
            for (const auto& [ro, rw] : runs(latch))
                forEachNetPiece(o.storage, ro, rw, [&](std::uint32_t off, std::uint32_t w) {
                    body->ed->addLatch({o.storage.extract(off, w), value.extract(off, w), origin}, true);
                });
        }
    };

    if (!clock) {
        // ---------------- combinational process ----------------
        for (const auto& stmt : stmts) {
            if (stmt.get() == supportedWait || isZero(st.alive) || unsupportedWait)
                break;
            exec(*stmt, ctx);
        }
        if (!unsupportedWait)
            emitCombinational(st);
        return;
    }

    // ---------------- clocked process ----------------
    if (clock->first.width() != 1 || clock->first.empty()) {
        error("VHDL-CLOCK", "clock of process '" + label + "' is not a 1-bit signal", l);
        return;
    }
    // statements before the clocked if (typically none)
    for (std::size_t k = 0; k < clockedIndex && k < stmts.size(); ++k) {
        exec(*stmts[k], ctx);
    }
    ProcState pre = st;
    ProcState clocked = pre;
    {
        Ctx cc = ctx;
        cc.st = &clocked;
        if (clockedBody) {
            execList(*clockedBody, cc);
        }
        else {
            // wait-until form: the rest of the process body
            for (std::size_t k = 1; k < stmts.size(); ++k)
                exec(*stmts[k], cc);
        }
    }
    if (unsupportedWait)
        return;
    // "if RST_ASYNC_G and rst = '1' then" with a false generic: no asynchronous reset
    std::erase_if(asyncs, [&](const AsyncBranch& a) {
        Ctx c0 = ctx;
        ProcState scratch = pre;
        c0.st = &scratch;
        const SVal c = eval(*a.cond, c0, std_.boolean);
        return c.known() && c.value->kind == Value::Kind::Int && c.value->i == 0;
    });
    // "if FIXED_G then q <= comb; elsif rising_edge(clk) then ..." with a true
    // generic: the first branch is always taken, the process is combinational
    if (!asyncs.empty()) {
        Ctx c0 = ctx;
        ProcState scratch = pre;
        c0.st = &scratch;
        const SVal c = eval(*asyncs.front().cond, c0, std_.boolean);
        if (c.known() && c.value->kind == Value::Kind::Int && c.value->i != 0) {
            ProcState comb = pre;
            Ctx cc = ctx;
            cc.st = &comb;
            execList(*asyncs.front().body, cc);
            if (!unsupportedWait)
                emitCombinational(comb);
            return;
        }
    }
    std::vector<ProcState> asyncStates(asyncs.size(), pre);
    struct Ctrl {
        SigSpec signal;
        bool activeHigh;
    };
    std::vector<Ctrl> ctrls;
    for (std::size_t k = 0; k < asyncs.size(); ++k) {
        Ctx ac = ctx;
        ac.st = &asyncStates[k];
        SVal c = eval(*asyncs[k].cond, ac, std_.boolean);
        SigSpec bit = toBool(bitsOf(c, l), l);
        bool high = true;
        // strip inverters: not rst_n / rst_n = '0'
        for (int guard = 0; guard < 4 && bit.width() == 1 && bit.chunks().size() == 1 && !bit.chunks()[0].isConst();
             ++guard) {
            const ir::Cell* drv = body->ed->driverOf(bit.chunks()[0].net);
            if (!drv || (drv->kind != ir::CellKind::Not && drv->kind != ir::CellKind::LogicNot) ||
                drv->inputs[0].width() != 1)
                break;
            bit = drv->inputs[0];
            high = !high;
        }
        ctrls.push_back({bit, high});
        execList(*asyncs[k].body, ac);
        if (unsupportedWait)
            return;
    }
    SigSpec enable;
    for (const Expr* en : enableExprs) {
        SVal ev = eval(*en, ctx, std_.boolean);
        const SigSpec b = toBool(bitsOf(ev, l), l);
        enable = enable.width() == 0 ? b : cell(ir::CellKind::And, {enable, b}, 1, l);
    }

    // signal assignments after the clocked if: executed on the variables' registers
    ProcState tailSt;
    tailSt.alive = one();
    tailSt.returned = zero();
    if (!tail.empty()) {
        Ctx tc = ctx;
        tc.st = &tailSt;
        for (const Stmt* t : tail)
            exec(*t, tc);
    }
    if (unsupportedWait)
        return;

    // objects written in any part
    std::vector<int> objs;
    auto collect = [&](const ProcState& s) {
        for (const auto& [idx, m] : s.any)
            if (std::ranges::find(objs, idx) == objs.end())
                objs.push_back(idx);
    };
    collect(clocked);
    for (const auto& s : asyncStates)
        collect(s);

    for (int idx : objs) {
        Object& o = object(idx);
        if (o.storage.empty())
            continue;
        const auto W = o.storage.width();
        auto finalValue = [&](const ProcState& s) -> SigSpec {
            if (o.isSignal) {
                if (const SigSpec* v = s.nba.find(idx))
                    return *v;
                return o.storage;
            }
            if (const SVal* v = s.cur.find(idx))
                return bitsOf(*v, l);
            return o.storage;
        };
        if (!o.isSignal && !o.readInitial)
            continue; // variable never read before written: combinational inside the process
        BitMask any(W, false);
        auto orMask = [&](const ProcState& s) {
            if (const BitMask* m = s.any.find(idx))
                for (std::size_t i = 0; i < m->size() && i < W; ++i)
                    any[i] = any[i] || (*m)[i];
        };
        orMask(clocked);
        for (const auto& s : asyncStates)
            orMask(s);
        std::vector<std::uint32_t> signature(W, 0);
        std::vector<SigSpec> resetValues(std::min<std::size_t>(asyncStates.size(), 32));
        for (std::size_t k = 0; k < resetValues.size(); ++k) {
            if (const BitMask* written = asyncStates[k].any.find(idx)) {
                resetValues[k] = finalValue(asyncStates[k]).resized(W, false);
                ir::addAsyncWriteMask(signature, 1U << k, *written, o.storage, resetValues[k]);
            }
        }
        SigSpec d = finalValue(clocked).resized(W, false);
        if (!enable.empty())
            d = mux(enable, o.storage, d, l);
        for (const auto& [ro, rw] : runs(any)) {
            std::uint32_t start = ro;
            for (std::uint32_t i = ro + 1; i <= ro + rw; ++i) {
                if (i != ro + rw && signature[i] == signature[start])
                    continue;
                forEachNetPiece(o.storage, start, i - start, [&](std::uint32_t off, std::uint32_t w) {
                    ir::Register r;
                    r.q = o.storage.extract(off, w);
                    r.d = d.extract(off, w);
                    r.clock = {clock->first, clock->second};
                    r.origin = origin;
#if defined(__APPLE__)
                    if (o.isSignal && !body->prefix.empty()) {
                        const auto& stored = body->body.net(r.q.chunks().front().net).name;
                        const auto scoped = body->prefix + o.name;
                        // A generate can drive an outer signal. Its storage
                        // keeps the declaration name and the cell can be scoped.
                        const bool outer = stored == o.name ||
                            (stored.ends_with("." + o.name) &&
                             scoped.starts_with(std::string_view(stored).substr(0, stored.size() - o.name.size())));
                        if (outer && stored != scoped) {
                            const auto alias = scoped + "_reg";
                            auto& names = body->body.registerAliases;
                            const auto [it, added] = body->registerAliases.try_emplace(
                                alias, ir::RegisterAliasId{static_cast<std::uint32_t>(names.size())});
                            if (added)
                                names.push_back(alias);
                            r.constraintAlias = it->second;
                        }
                    }
#endif
                    SigSpec holdPermit;
                    for (std::size_t k = 0; k < resetValues.size(); ++k) {
                        const auto& [signal, activeHigh] = ctrls[k];
                        if (!(signature[off] & (1U << k))) {
                            const auto permit = activeHigh ? cell(ir::CellKind::Not, {signal}, 1, l) : signal;
                            holdPermit = holdPermit.empty() ? permit
                                : cell(ir::CellKind::And, {holdPermit, permit}, 1, l);
                            continue;
                        }
                        SigSpec value = resetValues[k].extract(off, w);
                        if (!value.isFullyConst())
                            warn("VHDL-ASYNC-LOAD",
                                 "asynchronous branch loads a non-constant value into '" + o.name + "'", l);
                        SigSpec qualified;
                        if (!holdPermit.empty()) {
                            const auto active = activeHigh ? signal : cell(ir::CellKind::Not, {signal}, 1, l);
                            qualified = cell(ir::CellKind::And, {holdPermit, active}, 1, l);
                        }
                        r.asyncResets.push_back({signal, activeHigh, std::move(value), std::nullopt, qualified});
                    }
                    body->ed->extractControls(r, origin, r.d == r.q ? SigSpec{} : holdPermit);
                    body->body.registers.push_back(std::move(r));
                });
                start = i;
            }
        }
    }
    for (const auto& [idx, anyMask] : tailSt.any) {
        Object& o = object(idx);
        const SigSpec* v = tailSt.nba.find(idx);
        if (!o.isSignal || o.storage.empty() || !v)
            continue;
        if (std::ranges::find(objs, idx) != objs.end()) {
            warn("VHDL-CLOCKED-TAIL", "'" + o.name + "' is assigned inside and after the clocked if of process '" +
                                          label + "'; the assignment after it is ignored",
                 l);
            continue;
        }
        const BitMask* allMask = tailSt.all.find(idx);
        BitMask full(o.storage.width(), false);
        for (std::uint32_t i = 0; i < full.size() && i < anyMask.size(); ++i)
            full[i] = anyMask[i] && allMask && i < allMask->size() && (*allMask)[i];
        for (const auto& [ro, rw] : runs(full))
            forEachNetPiece(o.storage, ro, rw, [&](std::uint32_t off, std::uint32_t w) {
                body->body.connections.push_back(
                    {o.storage.extract(off, w), v->extract(off, w), ir::ConnKind::Process, origin});
            });
    }
}

bool Elaborator::tailReadsOnlyVariables(const Stmt& s, Scope& scope, Ctx& /*ctx*/) {
    // every name read by the value: a process variable, a constant, a function,
    // a type or an enumeration literal (no signal)
    bool ok = true;
    bool variable = false;
    std::function<void(const Expr*)> walk = [&](const Expr* e) {
        if (!e || !ok)
            return;
        if (e->kind == ExprKind::Simple) {
            for (Symbol* sym : lookup(scope, e->ident.key)) {
                if (sym->kind == SymKind::Signal)
                    ok = false;
                variable = variable || sym->kind == SymKind::Variable;
            }
            return;
        }
        walk(e->prefix.get());
        walk(e->lhs.get());
        walk(e->rhs.get());
        for (const auto& a : e->args)
            walk(a.actual.get());
        for (const auto& el : e->elements) {
            walk(el.value.get());
            for (const auto& ch : el.choices)
                walk(ch.get());
        }
    };
    walk(s.alts[0].wave[0].value.get());
    // the target itself is a signal; its index expressions must not read signals either
    if (s.target && s.target->kind == ExprKind::Call)
        for (const auto& a : s.target->args)
            walk(a.actual.get());
    return ok && variable; // a copy of a process variable (a constant there is not the idiom)
}

void Elaborator::lowerConcurrentAssign(const Stmt& s, Scope& scope) {
    // x <= v when rising_edge(clk) [and en] [else unaffected]; (VHDL-93 register), and
    // x <= r when rst = '1' else v when rising_edge(clk); (asynchronous reset): the
    // equivalent clocked process  if c1 then x <= v1; elsif ... elsif rising_edge(clk)
    // then x <= vn; end if;  (the last condition is the clock edge)
    if (!s.guarded && s.form == Stmt::Form::Conditional && !s.alts.empty()) {
        std::size_t n = s.alts.size();
        if (n >= 2 && !s.alts[n - 1].cond && s.alts[n - 1].unaffected)
            --n; // else unaffected
        bool shape = n >= 1;
        for (std::size_t k = 0; k < n && shape; ++k)
            shape = s.alts[k].cond && !s.alts[k].unaffected;
        ProcState probeSt;
        probeSt.alive = one();
        probeSt.returned = zero();
        Ctx probe;
        probe.scope = &scope;
        probe.st = &probeSt;
        if (shape && clockEdge(*s.alts[n - 1].cond, probe, nullptr)) {
            // non-owning views of the AST, released below
            Stmt proc;
            proc.kind = StmtKind::Process;
            proc.loc = s.loc;
            proc.label = s.label;
            auto ifs = std::make_unique<Stmt>();
            ifs->kind = StmtKind::If;
            ifs->loc = s.loc;
            for (std::size_t k = 0; k < n; ++k) {
                IfBranch br;
                br.loc = s.alts[k].loc;
                br.cond.reset(s.alts[k].cond.get());
                auto asg = std::make_unique<Stmt>();
                asg->kind = StmtKind::SignalAssign;
                asg->loc = s.loc;
                asg->form = Stmt::Form::Simple;
                asg->target.reset(s.target.get());
                AssignAlt a;
                a.loc = s.alts[k].loc;
                for (const auto& w : s.alts[k].wave) {
                    WaveElem we;
                    we.value.reset(w.value.get());
                    we.after.reset(w.after.get());
                    a.wave.push_back(std::move(we));
                }
                asg->alts.push_back(std::move(a));
                br.body.push_back(std::move(asg));
                ifs->branches.push_back(std::move(br));
            }
            proc.body.push_back(std::move(ifs));
            lowerProcess(proc, scope);
            Stmt& i = *proc.body.front();
            for (auto& br : i.branches) {
                Stmt& as = *br.body.front();
                for (auto& w : as.alts.front().wave) {
                    (void)w.value.release();
                    (void)w.after.release();
                }
                (void)as.target.release();
                (void)br.cond.release();
            }
            return;
        }
    }
    // A concurrent assignment is a process sensitive to everything it reads.
    ProcState st;
    st.alive = one();
    st.returned = zero();
    Ctx ctx;
    ctx.scope = &scope;
    ctx.st = &st;
    if (s.guarded) {
        const auto guards = lookup(scope, "guard");
        if (guards.empty() || guards.front()->kind != SymKind::Signal || !guards.front()->type ||
            guards.front()->type->baseTag() != TypeTag::Boolean) {
            error("VHDL-GUARD", "guarded assignment requires a visible BOOLEAN signal GUARD", s.loc);
            return;
        }
        Expr name;
        name.kind = ExprKind::Simple;
        name.ident = {"GUARD", "guard", s.loc};
        name.loc = s.loc;
        const SVal guard = eval(name, ctx, std_.boolean);
        if (!guard.valid())
            return;
        st.alive = bitsOf(guard, s.loc);
        if (isZero(st.alive))
            return;
    }
    Stmt seq;
    // reuse the sequential execution of the same assignment forms
    seq.kind = StmtKind::SignalAssign;
    seq.loc = s.loc;
    seq.form = s.form;
    seq.matching = s.matching;
    // non-owning views of the AST: copy the pointers into a temporary
    // statement and release them afterwards
    seq.target.reset(s.target.get());
    seq.selector.reset(s.selector.get());
    for (const auto& a : s.alts) {
        AssignAlt c;
        c.unaffected = a.unaffected;
        c.loc = a.loc;
        c.cond.reset(a.cond.get());
        for (const auto& w : a.wave) {
            WaveElem we;
            we.value.reset(w.value.get());
            we.after.reset(w.after.get());
            c.wave.push_back(std::move(we));
        }
        for (const auto& ch : a.choices)
            c.choices.emplace_back(ch.get());
        seq.alts.push_back(std::move(c));
    }
    exec(seq, ctx);
    (void)seq.target.release();
    (void)seq.selector.release();
    for (auto& a : seq.alts) {
        (void)a.cond.release();
        for (auto& w : a.wave) {
            (void)w.value.release();
            (void)w.after.release();
        }
        for (auto& ch : a.choices)
            (void)ch.release();
    }
    const SourceLocation origin = srcLoc(s.loc);
    for (const auto& [idx, anyMask] : st.any) {
        Object& o = object(idx);
        const SigSpec* v = st.nba.find(idx);
        if (!v || o.storage.empty())
            continue;
        const BitMask* allMask = st.all.find(idx);
        const auto W = o.storage.width();
        BitMask comb(W, false);
        BitMask latch(W, false);
        for (std::uint32_t i = 0; i < W && i < anyMask.size(); ++i) {
            if (!anyMask[i])
                continue;
            if (allMask && i < allMask->size() && (*allMask)[i])
                comb[i] = true;
            else
                latch[i] = true;
        }
        for (const auto& [ro, rw] : runs(comb))
            forEachNetPiece(o.storage, ro, rw, [&](std::uint32_t off, std::uint32_t w) {
                body->body.connections.push_back(
                    {o.storage.extract(off, w), v->extract(off, w), ir::ConnKind::Assign, origin});
            });
        for (const auto& [ro, rw] : runs(latch))
            forEachNetPiece(o.storage, ro, rw, [&](std::uint32_t off, std::uint32_t w) {
                body->ed->addLatch({o.storage.extract(off, w), v->extract(off, w), origin}, true);
            });
    }
}

} // namespace opencdc::vhdl
