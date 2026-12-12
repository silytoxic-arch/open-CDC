// Procedural part of the slang -> Design IR conversion.
//
// Every always/initial block is executed symbolically: each variable maps to
// a SigSpec describing its current value as a function of the block inputs.
// if/case merge points become Mux cells, constant-bound for loops are
// unrolled and user functions are inlined. At the end of the block:
//   * combinational blocks drive their variables through Process connections
//     (incompletely assigned bits become latches),
//   * edge-triggered blocks produce Register objects with clock, asynchronous
//     resets (recognized from the leading if/else chain), synchronous reset
//     and clock enable (recognized from the next-state Mux structure).

#include "frontend/slang_adapter/IrBuilder.h"

#include "ir/ConstFold.h"

#include <slang/ast/ASTVisitor.h>
#include <slang/ast/EvalContext.h>
#include <slang/ast/TimingControl.h>
#include <slang/ast/expressions/AssignmentExpressions.h>
#include <slang/ast/expressions/CallExpression.h>
#include <slang/ast/expressions/ConversionExpression.h>
#include <slang/ast/expressions/MiscExpressions.h>
#include <slang/ast/expressions/OperatorExpressions.h>
#include <slang/ast/statements/ConditionalStatements.h>
#include <slang/ast/statements/LoopStatements.h>
#include <slang/ast/statements/MiscStatements.h>
#include <slang/ast/symbols/SubroutineSymbols.h>
#include <slang/ast/symbols/VariableSymbols.h>
#include <slang/ast/types/Type.h>

#include <algorithm>
#include <map>
#include <set>
#include <utility>
#include <functional>

namespace opencdc::frontend::detail {

using namespace opencdc::ir;

namespace {

constexpr int kMaxLoopIterations = 65536;
// while loops: the trial run that bounds them builds the body's logic once per iteration
constexpr int kMaxWhileIterations = 4096;
constexpr int kMaxInlineDepth = 32;

/// Points the builder's "current procedural state" at a state for a scope.
class ProcGuard {
public:
    ProcGuard(ProcState*& slot, ProcState* value) : slot_(slot), saved_(slot) { slot_ = value; }
    ~ProcGuard() { slot_ = saved_; }
    ProcGuard(const ProcGuard&) = delete;
    ProcGuard& operator=(const ProcGuard&) = delete;

private:
    ProcState*& slot_;
    ProcState* saved_;
};

void markBits(BitMask& mask, std::uint32_t width, std::uint32_t offset, std::uint32_t count) {
    if (mask.size() < width)
        mask.resize(width, false);
    for (std::uint32_t i = offset; i < offset + count && i < mask.size(); ++i)
        mask[i] = true;
}

const sast::Statement& unwrap(const sast::Statement& s) {
    if (s.kind == sast::StatementKind::Block)
        return unwrap(s.as<sast::BlockStatement>().body);
    if (s.kind == sast::StatementKind::List) {
        // declarations without an initializer do nothing: a named block
        // `begin: reg_update integer i; if (!reset_n) ...` (secworks aes)
        const sast::Statement* only = nullptr;
        std::size_t n = 0;
        for (const auto* st : s.as<sast::StatementList>().list) {
            if (st->kind == sast::StatementKind::Empty)
                continue;
            // static ones with an initializer neither: it applies once, at time 0
            if (st->kind == sast::StatementKind::VariableDeclaration &&
                (!st->as<sast::VariableDeclStatement>().symbol.getInitializer() ||
                 st->as<sast::VariableDeclStatement>().symbol.lifetime == sast::VariableLifetime::Static))
                continue;
            only = st;
            ++n;
        }
        if (n == 1)
            return unwrap(*only);
    }
    return s;
}

/// Contiguous runs [offset, width) of set bits.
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

} // namespace

// ============================================================================
// Values
// ============================================================================

namespace {
/// A statement slang marked invalid because it contains an error inside a branch of
/// 'if (constant)' that is never taken (reported as a warning): the statement itself.
const sast::Statement& unwrapInvalid(const sast::Statement& s) {
    const sast::Statement* p = &s;
    while (p->kind == sast::StatementKind::Invalid && p->as<sast::InvalidStatement>().child)
        p = p->as<sast::InvalidStatement>().child;
    return *p;
}

/// The variable at the root of an assignment target (`ram[a]` -> ram).
const sast::ValueSymbol* targetRoot(const sast::Expression& e) {
    switch (e.kind) {
        case sast::ExpressionKind::NamedValue: return &e.as<sast::NamedValueExpression>().symbol;
        case sast::ExpressionKind::ElementSelect: return targetRoot(e.as<sast::ElementSelectExpression>().value());
        case sast::ExpressionKind::RangeSelect: return targetRoot(e.as<sast::RangeSelectExpression>().value());
        case sast::ExpressionKind::MemberAccess: return targetRoot(e.as<sast::MemberAccessExpression>().value());
        default: return nullptr;
    }
}

struct WrittenMemories : sast::ASTVisitor<WrittenMemories, sast::VisitFlags::Statements | sast::VisitFlags::Expressions> {
    std::unordered_set<const sast::ValueSymbol*> found;
    void handle(const sast::AssignmentExpression& e) {
        if (const auto* r = targetRoot(e.left());
            r && r->kind == sast::SymbolKind::Variable && r->getType().getCanonicalType().isUnpackedArray())
            found.insert(r);
        visitDefault(e);
    }
};

struct UnverifiedWrites : sast::ASTVisitor<UnverifiedWrites, sast::VisitFlags::Statements | sast::VisitFlags::Expressions> {
    std::unordered_set<const sast::ValueSymbol*> targets;
    std::unordered_set<const sast::SubroutineSymbol*> visited;

    void add(const sast::Expression& expr) {
        if (const auto* root = targetRoot(expr)) {
            targets.insert(root);
        }
        else if (expr.kind == sast::ExpressionKind::Concatenation) {
            for (const auto* operand : expr.as<sast::ConcatenationExpression>().operands())
                add(*operand);
        }
        else if (expr.kind == sast::ExpressionKind::Conversion) {
            add(expr.as<sast::ConversionExpression>().operand());
        }
    }
    void handle(const sast::AssignmentExpression& assignment) {
        add(assignment.left());
        visitDefault(assignment);
    }
    void handle(const sast::CallExpression& call) {
        if (!call.isSystemCall())
            if (const auto* subroutine = std::get<0>(call.subroutine); subroutine && visited.insert(subroutine).second)
                subroutine->getBody().visit(*this);
        visitDefault(call);
    }
};
} // namespace

void BodyBuilder::findSharedMemories(const sast::Scope& scope) {
    // true dual-port RAM inferred from two always blocks (C64_MiSTer iecdrv_mem: written
    // on clock_a and on clock_b): as for the vendor memory models, each write port
    // writes its own array. Resolve reads after determining which bits each port writes.
    std::unordered_map<const sast::ValueSymbol*, std::vector<const sast::ProceduralBlockSymbol*>> writers;
    std::vector<const sast::ValueSymbol*> order;
    std::function<void(const sast::Scope&)> walk = [&](const sast::Scope& sc) {
        for (const auto& m : sc.members()) {
            if (m.kind == sast::SymbolKind::ProceduralBlock) {
                const auto& pb = m.as<sast::ProceduralBlockSymbol>();
                // clocked writers (registers); a memory written by combinational
                // logic is not a RAM
                if ((pb.procedureKind != sast::ProceduralBlockKind::Always &&
                     pb.procedureKind != sast::ProceduralBlockKind::AlwaysFF) ||
                    unwrapInvalid(pb.getBody()).kind != sast::StatementKind::Timed ||
                    unwrapInvalid(pb.getBody()).as<sast::TimedStatement>().timing.kind ==
                        sast::TimingControlKind::ImplicitEvent)
                    continue;
                WrittenMemories w;
                pb.getBody().visit(w);
                for (const auto* v : w.found) {
                    auto& list = writers[v];
                    if (list.empty())
                        order.push_back(v);
                    list.push_back(&pb);
                }
            }
            else if (m.kind == sast::SymbolKind::GenerateBlock) {
                if (!m.as<sast::GenerateBlockSymbol>().isUninstantiated)
                    walk(m.as<sast::GenerateBlockSymbol>());
            }
            else if (m.kind == sast::SymbolKind::GenerateBlockArray) {
                for (const auto* e : m.as<sast::GenerateBlockArraySymbol>().entries)
                    if (!e->isUninstantiated)
                        walk(*e);
            }
        }
    };
    walk(scope);
    for (const auto* v : order) {
        const auto& list = writers[v];
        auto net = list.size() > 1 ? netFor(*v) : std::nullopt;
        if (!net)
            continue;
        SharedMemory m;
        m.writers = list;
        m.copies.push_back(*net);
        for (std::size_t k = 1; k < list.size(); ++k) {
            ir::Net copy = body_.net(*net);
            copy.name += "#" + std::to_string(k + 1);
            m.copies.push_back(body_.addNet(std::move(copy)));
        }
        sharedMem_.emplace(v, std::move(m));
    }
}

std::optional<NetId> BodyBuilder::ownCopy(const sast::ValueSymbol& s) const {
    const auto it = sharedMem_.find(&s);
    if (it == sharedMem_.end() || !curBlock_)
        return std::nullopt;
    for (std::size_t k = 0; k < it->second.writers.size(); ++k)
        if (it->second.writers[k] == curBlock_)
            return it->second.copies[k];
    return std::nullopt;
}

SigSpec BodyBuilder::sharedRead(const sast::ValueSymbol& s, const SigSpec& own) {
    auto& m = sharedMem_.at(&s);
    const auto mine = ownCopy(s);
    const bool defaultRead = own.empty() || (mine && own == body_.netSig(*mine));
    if (defaultRead && m.defaultRead.valid())
        return body_.netSig(m.defaultRead);

    Net result;
    result.name = "$shared_read$" + std::to_string(sharedReads_.size());
    result.width = body_.net(m.copies.front()).width;
    result.msb = static_cast<std::int32_t>(result.width - 1);
    result.kind = NetKind::Temp;
    result.loc = loc(s.location);
    const auto output = body_.addNet(std::move(result));
    if (defaultRead) {
        m.defaultRead = output;
        sharedReads_.push_back({&s, output, std::nullopt, {}});
    }
    else {
        sharedReads_.push_back({&s, output, mine, own});
    }
    return body_.netSig(output);
}

void BodyBuilder::resolveSharedReads() {
    if (sharedReads_.empty())
        return;
    using Range = std::pair<std::uint32_t, std::uint32_t>;
    std::unordered_map<NetId, std::vector<Range>> coverage;
    for (const auto& [symbol, memory] : sharedMem_)
        for (const auto copy : memory.copies)
            coverage.try_emplace(copy);

    body_.visitDrivenSignals([&](const SigSpec& driven) {
        for (const auto& part : driven.chunks())
            if (!part.isConst())
                if (auto found = coverage.find(part.net); found != coverage.end())
                    found->second.emplace_back(part.offset, part.offset + part.width);
    });
    struct WriteEvent {
        std::uint32_t offset;
        NetId writer;
        int delta;
    };
    struct Slice {
        std::uint32_t first;
        std::uint32_t end;
        std::vector<NetId> writers;
    };
    std::unordered_map<const sast::ValueSymbol*, std::vector<Slice>> layouts;
    for (const auto& read : sharedReads_) {
        owner_.checkpoint();
        const auto& copies = sharedMem_.at(read.memory).copies;
        const auto original = copies.front();
        auto [layout, inserted] = layouts.try_emplace(read.memory);
        if (inserted) {
            std::vector<WriteEvent> events;
            for (const auto copy : copies)
                for (const auto& [first, end] : coverage.at(copy)) {
                    events.push_back({first, copy, 1});
                    events.push_back({end, copy, -1});
                }
            std::ranges::sort(events, {}, &WriteEvent::offset);
            std::map<NetId, int> active;
            std::uint32_t first = 0;
            const auto appendSlice = [&](std::uint32_t end) {
                if (first == end)
                    return;
                std::vector<NetId> writers;
                for (const auto& [writer, count] : active)
                    writers.push_back(writer);
                // Unwritten bits are still reads of the original array.
                if (writers.empty())
                    writers.push_back(original);
                if (!layout->second.empty() && layout->second.back().writers == writers)
                    layout->second.back().end = end;
                else
                    layout->second.push_back({first, end, std::move(writers)});
                first = end;
            };
            for (const auto& event : events) {
                owner_.checkpoint();
                appendSlice(event.offset);
                auto& count = active[event.writer];
                count += event.delta;
                if (count == 0)
                    active.erase(event.writer);
            }
            appendSlice(body_.net(original).width);
        }
        SigSpec value;
        for (const auto& slice : layout->second) {
            const auto width = slice.end - slice.first;
            SigSpec part;
            for (const auto writer : slice.writers) {
                const auto input = writer == read.writer ? read.own.extract(slice.first, width)
                                                         : SigSpec::net(writer, width, slice.first);
                part = part.empty() ? input
                    : cell(CellKind::Xor, {part, input}, width, read.memory->location);
            }
            value.append(part);
        }
        body_.connections.push_back({body_.netSig(read.result), std::move(value), ConnKind::Assign,
                                     loc(read.memory->location)});
    }
}

SigSpec BodyBuilder::defaultValue(const sast::ValueSymbol& s) {
    if (!sharedMem_.empty() && sharedMem_.contains(&s)) {
        if (auto own = ownCopy(s))
            return body_.netSig(*own); // the hold value of this block's copy
        return sharedRead(s, {});
    }
    if (auto n = netFor(s))
        return body_.netSig(*n);
    return SigSpec::allX(widthOf(s));
}

SigSpec BodyBuilder::nbaBase(const ProcState& st, const sast::ValueSymbol& s) {
    if (const auto* v = st.nba.find(&s))
        return *v;
    return defaultValue(s);
}

SigSpec BodyBuilder::read(const sast::ValueSymbol& s) {
    if (!sharedMem_.empty() && sharedMem_.contains(&s) && ownCopy(s)) {
        // a writer of a shared memory reads its own copy (with its blocking writes) and the others
        const auto* v = proc_ ? proc_->cur.find(&s) : nullptr;
        return sharedRead(s, v ? *v : defaultValue(s));
    }
    if (proc_) {
        if (const auto* v = proc_->cur.find(&s))
            return *v;
    }
    return defaultValue(s);
}

void BodyBuilder::assignTargets(const std::vector<LTarget>& targets, const SigSpec& value, bool nonBlocking,
                                slang::SourceLocation l) {
    std::uint32_t total = 0;
    for (const auto& t : targets)
        total += t.width;
    const SigSpec v = value.resized(total, false);

    std::uint32_t pos = 0;
    for (const auto& t : targets) {
        const auto width = t.writeWidth();
        const SigSpec part = v.extract(pos + t.lowDiscard, width);
        pos += t.width;
        if (width == 0)
            continue;
        if (t.dynamic && (hasLiteralNonBinary(t.index) || (t.subDynamic && hasLiteralNonBinary(t.subIndex))))
            continue;
        const bool nb = nonBlocking && !nbaAsBlocking_.contains(t.sym);

        if (!proc_) {
            // Continuous assignment: a static slice of a module net.
            auto net = t.dynamic ? std::nullopt : netFor(*t.sym);
            if (!net) {
                unsupported("IR-UNSUPPORTED-LVALUE",
                            "continuous assignment to '" + std::string(t.sym->name) + "' with a dynamic index", l);
                continue;
            }
            body_.connections.push_back({SigSpec::net(*net, width, t.offset), part, ConnKind::Assign, loc(l)});
            continue;
        }

        ProcState& st = *proc_;
        const std::uint32_t W = widthOf(*t.sym);
        // a constant into a value that is all constant (an initial block clearing a
        // memory element by element: corundum queue_manager.v, 2^13 entries): in place,
        // without copying the whole value for every element
        if (!nb && !t.dynamic && t.offset + width <= W) {
            if (auto* cur = st.cur.find(t.sym); cur && cur->width() == W && cur->overwriteConst(t.offset, part)) {
                markBits(st.all[t.sym], W, t.offset, width);
                markBits(st.any[t.sym], W, t.offset, width);
                st.blockingWritten.insert(t.sym);
                continue;
            }
        }
        SigSpec base;
        if (nb)
            base = nbaBase(st, *t.sym);
        else if (const auto* cur = st.cur.find(t.sym))
            base = *cur;
        else if (auto n = inInitial_ ? netFor(*t.sym) : std::nullopt) {
            // an initial block starts from the power-up value: the declaration's
            // initializer, or unknown; bits it does not assign stay so (and the value
            // stays constant, written in place element by element)
            const auto& init = body_.net(*n).init;
            base = init && init->width() == W ? SigSpec::constant(*init) : SigSpec::allX(W);
            if (!t.dynamic && t.offset + width <= W && base.overwriteConst(t.offset, part)) {
                st.cur[t.sym] = std::move(base);
                markBits(st.all[t.sym], W, t.offset, width);
                markBits(st.any[t.sym], W, t.offset, width);
                st.blockingWritten.insert(t.sym);
                continue;
            }
        }
        else
            base = defaultValue(*t.sym);
        if (base.width() != W)
            base = base.resized(W, false);

        SigSpec next;
        if (!t.dynamic) {
            if (t.offset + width > W)
                continue;
            next = base.replaced(t.offset, part);
            markBits(st.all[t.sym], W, t.offset, width);
            markBits(st.any[t.sym], W, t.offset, width);
        }
        else {
            const SigSpec region = base.extract(t.offset, t.regionWidth);
            SigSpec elem = part;
            if (t.sub) {
                // read-modify-write of the element: only part of it is assigned
                Cell rd;
                rd.kind = CellKind::DynSelect;
                rd.inputs = {region, t.index};
                rd.width = t.unitWidth;
                rd.isSigned = t.indexSigned;
                rd.elemWidth = t.unitWidth;
                rd.rangeLeft = t.left;
                rd.rangeRight = t.right;
                rd.origin = loc(l);
                if (t.subDynamic) {
                    const SigSpec whole = emit(std::move(rd));
                    SigSpec inner = part;
                    if (t.subInner) {
                        // the selected part, read and modified at its static position
                        Cell sel;
                        sel.kind = CellKind::DynSelect;
                        sel.inputs = {whole, t.subIndex};
                        sel.width = t.subElemWidth;
                        sel.isSigned = t.subIndexSigned;
                        sel.elemWidth = t.subUnitWidth;
                        sel.rangeLeft = t.subLeft;
                        sel.rangeRight = t.subRight;
                        sel.indexAdjustment = t.subIndexAdjustment;
                        sel.padPartialRead = t.subClipPartialWrite;
                        sel.origin = loc(l);
                        inner = emit(std::move(sel)).replaced(t.subInnerOffset, part);
                    }
                    Cell in;
                    in.kind = CellKind::DynInsert;
                    in.inputs = {whole, t.subIndex, inner};
                    in.width = t.unitWidth;
                    in.isSigned = t.subIndexSigned;
                    in.elemWidth = t.subUnitWidth;
                    in.rangeLeft = t.subLeft;
                    in.rangeRight = t.subRight;
                    in.indexAdjustment = t.subIndexAdjustment;
                    in.clipPartialWrite = t.subClipPartialWrite;
                    in.ignoreNonBinaryWriteIndex = true;
                    in.origin = loc(l);
                    elem = emit(std::move(in));
                }
                else
                    elem = emit(std::move(rd)).replaced(t.subOffset, part);
            }
            Cell c;
            c.kind = CellKind::DynInsert;
            c.inputs = {region, t.index, elem};
            c.width = t.regionWidth;
            c.isSigned = t.indexSigned;
            c.elemWidth = t.unitWidth;
            c.rangeLeft = t.left;
            c.rangeRight = t.right;
            c.indexAdjustment = t.indexAdjustment;
            c.clipPartialWrite = t.clipPartialWrite;
            c.ignoreNonBinaryWriteIndex = true;
            c.origin = loc(l);
            next = base.replaced(t.offset, emit(std::move(c)));
            markBits(st.any[t.sym], W, t.offset, t.regionWidth); // not "all": only one element is written
            (void)st.all[t.sym];
        }
        if (nb) {
            st.nba[t.sym] = std::move(next);
            st.nbaWritten.insert(t.sym);
        }
        else {
            st.cur[t.sym] = std::move(next);
            st.blockingWritten.insert(t.sym);
        }
    }
}

// ============================================================================
// Statements
// ============================================================================

void BodyBuilder::exec(const sast::Statement& s, ProcState& st) {
    owner_.checkpoint();
    using SK = sast::StatementKind;
    ProcGuard guard(proc_, &st);
    if (st.returned)
        return;
    const auto l = s.sourceRange.start();

    switch (s.kind) {
        case SK::Empty: return;
        case SK::Invalid:
            if (const auto* child = s.as<sast::InvalidStatement>().child) {
                exec(*child, st);
                return;
            }
            break;
        case SK::List:
            for (const auto* item : s.as<sast::StatementList>().list) {
                if (st.returned)
                    break;
                exec(*item, st);
            }
            return;
        case SK::Block: {
            const auto& b = s.as<sast::BlockStatement>();
            if (b.blockKind != sast::StatementBlockKind::Sequential) {
                unsupported("IR-UNSUPPORTED-STMT", "fork/join block", l);
                return;
            }
            exec(b.body, st);
            return;
        }
        case SK::ExpressionStatement: execExpressionStatement(s.as<sast::ExpressionStatement>().expr, st); return;
        case SK::VariableDeclaration: {
            const auto& v = s.as<sast::VariableDeclStatement>().symbol;
            if (v.lifetime == sast::VariableLifetime::Static) {
                // initialized once, at time 0: a power-up value, not an assignment on
                // every execution (always @(posedge clk) begin reg [1:0] dly = 0; ...)
                lowerNetInitializer(v, v.getInitializer());
                return;
            }
            if (const auto* init = v.getInitializer())
                assignTargets({wholeTarget(&v, widthOf(v))}, lower(*init), false, l);
            return;
        }
        case SK::Conditional: {
            const auto& c = s.as<sast::ConditionalStatement>();
            if (c.conditions.size() != 1 || c.conditions[0].pattern) {
                unsupported("IR-UNSUPPORTED-STMT", "if statement with pattern matching", l);
                return;
            }
            const SigSpec cond = toBool(lower(*c.conditions[0].expr), l);
            if (auto k = cond.asConst(); k && k->isFullyDefined()) {
                if (!k->isZero())
                    exec(c.ifTrue, st);
                else if (c.ifFalse)
                    exec(*c.ifFalse, st);
                return;
            }
            // the last 'if' of an 'if ... else if ...' chain without 'else': complete
            // when the chain's conditions together cover every two-state value, or
            // for unique / priority if (an alternative always applies; synthesis
            // reads it so): its body then runs unconditionally (no latch)
            const bool chainUnique = c.check == sast::UniquePriorityCheck::Unique ||
                                     c.check == sast::UniquePriorityCheck::Priority || elseChainUnique_;
            if (!c.ifFalse && (!elseChain_.empty() || chainUnique)) {
                SigSpec any = cond;
                for (const auto& o : elseChain_)
                    any = cell(CellKind::Or, {any, o}, 1, l);
                if (chainUnique || ed_.alwaysTrue(any)) {
                    const auto watched = chainUnique ? SigSpec{} : exactMatchInputs(any);
                    ProcState branch;
                    if (!watched.empty())
                        branch = st;
                    auto saved = std::exchange(elseChain_, {});
                    const bool savedUnique = std::exchange(elseChainUnique_, false);
                    exec(c.ifTrue, watched.empty() ? st : branch);
                    elseChain_ = std::move(saved);
                    elseChainUnique_ = savedUnique;
                    if (!watched.empty()) {
                        const auto guarded = cell(CellKind::CaseInferredDefault, {cond, watched}, 1, l);
                        ProcState merged;
                        merge(guarded, branch, st, merged, l);
                        merged.all = std::move(branch.all);
                        st = std::move(merged);
                    }
                    return;
                }
            }
            ProcState t = st;
            {
                auto saved = std::exchange(elseChain_, {});
                const bool savedUnique = std::exchange(elseChainUnique_, false);
                exec(c.ifTrue, t);
                elseChain_ = std::move(saved);
                elseChainUnique_ = savedUnique;
            }
            ProcState f = st;
            if (c.ifFalse) {
                auto saved = elseChain_;
                const bool savedUnique = elseChainUnique_;
                if (c.ifFalse->kind == sast::StatementKind::Conditional) { // else if
                    elseChain_.push_back(cond);
                    elseChainUnique_ = chainUnique;
                }
                else {
                    elseChain_.clear();
                    elseChainUnique_ = false;
                }
                exec(*c.ifFalse, f);
                elseChain_ = std::move(saved);
                elseChainUnique_ = savedUnique;
            }
            ProcState merged;
            merge(cond, t, f, merged, l);
            st = std::move(merged);
            return;
        }
        case SK::Case: execCase(s, st); return;
        case SK::ForLoop: execFor(s, st); return;
        case SK::WhileLoop: execWhile(s, st); return;
        case SK::RepeatLoop: {
            const auto& r = s.as<sast::RepeatLoopStatement>();
            auto n = lower(r.count).asConst();
            auto count = n ? n->toUint() : std::nullopt;
            if (!count || *count > static_cast<std::uint64_t>(kMaxLoopIterations)) {
                unsupported("IR-UNSUPPORTED-LOOP", "repeat loop without a constant count", l);
                return;
            }
            for (std::uint64_t i = 0; i < *count && !st.returned; ++i)
                exec(r.body, st);
            return;
        }
        case SK::Return: {
            const auto& r = s.as<sast::ReturnStatement>();
            if (r.expr && retVar_)
                assignTargets({wholeTarget(retVar_, widthOf(*retVar_))}, lower(*r.expr), false, l);
            st.returned = true;
            return;
        }
        case SK::ImmediateAssertion:
        case SK::ConcurrentAssertion:
            return; // verification only, no hardware
        default:
            unsupported("IR-UNSUPPORTED-STMT", "statement kind '" + std::string(sast::toString(s.kind)) + "'", l);
            return;
    }
}

void BodyBuilder::execExpressionStatement(const sast::Expression& e, ProcState& st) {
    ProcGuard guard(proc_, &st);
    const auto l = e.sourceRange.start();
    switch (e.kind) {
        case sast::ExpressionKind::Assignment: {
            const auto& a = e.as<sast::AssignmentExpression>();
            auto targets = lvalue(a.left());
            if (!targets)
                return;
            // a op= b: slang's right-hand side is "LValueReference op b", the
            // reference standing for the target's current value
            if (a.isCompound())
                lvalueRef_.push_back(lower(a.left()));
            SigSpec rhs = lower(a.right());
            if (a.isCompound())
                lvalueRef_.pop_back();
            assignTargets(*targets, rhs, a.isNonBlocking(), l);
            return;
        }
        case sast::ExpressionKind::UnaryOp: {
            const auto& u = e.as<sast::UnaryExpression>();
            const bool inc = u.op == sast::UnaryOperator::Preincrement || u.op == sast::UnaryOperator::Postincrement;
            const bool dec = u.op == sast::UnaryOperator::Predecrement || u.op == sast::UnaryOperator::Postdecrement;
            if (!inc && !dec)
                break;
            auto targets = lvalue(u.operand());
            if (!targets)
                return;
            SigSpec cur = lower(u.operand());
            const std::uint32_t w = cur.width();
            SigSpec next = cell(inc ? CellKind::Add : CellKind::Sub, {cur, SigSpec::constant(1, w)}, w, l);
            assignTargets(*targets, next, false, l);
            return;
        }
        case sast::ExpressionKind::Call: {
            const auto& c = e.as<sast::CallExpression>();
            if (c.isSystemCall()) {
                if (c.getSubroutineName() == "$readmemh" || c.getSubroutineName() == "$readmemb")
                    loadMemoryFile(c);
                return;
            }
            if (c.getSubroutineKind() == sast::SubroutineKind::Task) {
                execTaskCall(c, st, l);
                return;
            }
            break;
        }
        default: break;
    }
    (void)lower(e); // evaluated for its side effects (e.g. inlined void function)
}

SigSpec BodyBuilder::exactMatchInputs(const SigSpec& condition) const {
    SigSpec watched;
    std::vector<SigSpec> work{condition};
    std::unordered_set<NetId> visited;
    while (!work.empty()) {
        owner_.checkpoint();
        auto signal = std::move(work.back());
        work.pop_back();
        for (const auto& chunk : signal.chunks()) {
            if (chunk.isConst() || !visited.insert(chunk.net).second)
                continue;
            const auto* driver = ed_.driverOf(chunk.net);
            if (!driver)
                continue;
            if (driver->kind == CellKind::CaseEq) {
                for (const auto& operand : driver->inputs)
                    for (const auto& input : operand.chunks())
                        if (!input.isConst())
                            watched.append(input);
            }
            else {
                work.insert(work.end(), driver->inputs.begin(), driver->inputs.end());
            }
        }
    }
    return watched;
}

bool BodyBuilder::caseCovers(CellKind comparison, const SigSpec& selector,
                             const std::vector<ConstBits>& items) const {
    if (selector.empty() || items.empty())
        return false;
    struct SelectorBit {
        Logic fixed = Logic::L0;
        std::optional<std::size_t> variable;
    };
    std::vector<SelectorBit> bits;
    std::vector<std::pair<NetId, std::uint32_t>> variables;
    const std::size_t maxVariables = comparison == CellKind::CaseZEq ? 12 : 9;
    for (const auto& chunk : selector.chunks()) {
        for (std::uint32_t offset = 0; offset < chunk.width; ++offset) {
            if (offset % 256 == 0)
                owner_.checkpoint();
            if (chunk.isConst()) {
                bits.push_back({chunk.constant[offset], std::nullopt});
                continue;
            }
            // A repeated signal bit (including sign extension) has a single value.
            const auto signal = std::pair{chunk.net, chunk.offset + offset};
            const auto found = std::ranges::find(variables, signal);
            const auto index = static_cast<std::size_t>(found - variables.begin());
            if (found == variables.end()) {
                if (variables.size() == maxVariables)
                    return false;
                variables.push_back(signal);
            }
            bits.push_back({Logic::L0, index});
        }
    }

    // Only casez can omit Z from the proof: on its selector, Z matches every
    // item at that position. An ordinary case must also cover exact Z.
    const std::size_t states = comparison == CellKind::CaseZEq ? 3 : 4;
    std::vector<std::size_t> strides;
    std::size_t combinations = 1;
    for (std::size_t i = 0; i < variables.size(); ++i) {
        strides.push_back(combinations);
        combinations *= states;
    }
    std::vector<bool> covered(combinations, false);
    std::size_t remaining = combinations;
    std::set<std::pair<std::size_t, unsigned>> seenPatterns;
    std::size_t visits = 0;
    for (const auto& item : items) {
        owner_.checkpoint();
        std::vector<std::optional<Logic>> required(variables.size());
        bool possible = true;
        for (std::uint32_t bit = 0; bit < item.width(); ++bit) {
            if (bit % 256 == 0)
                owner_.checkpoint();
            const auto level = item[bit];
            if (caseBitMatch(comparison, std::nullopt, level) == true)
                continue;
            const auto selected = bit < bits.size() ? bits[bit] : SelectorBit{};
            if (!selected.variable)
                possible = caseBitMatch(comparison, selected.fixed, level) == true;
            else {
                auto& previous = required[*selected.variable];
                possible = !previous || previous == level;
                previous = level;
            }
            if (!possible)
                break;
        }
        if (!possible)
            continue;
        std::size_t start = 0;
        unsigned wildcardMask = 0;
        std::vector<std::size_t> wildcardStrides;
        std::size_t choices = 1;
        for (std::size_t i = 0; i < required.size(); ++i) {
            if (required[i])
                start += static_cast<std::size_t>(*required[i]) * strides[i];
            else {
                wildcardMask |= 1U << i;
                wildcardStrides.push_back(strides[i]);
                choices *= states;
            }
        }
        if (choices == combinations)
            return true;
        if (!seenPatterns.emplace(start, wildcardMask).second)
            continue;
        // Bound the proof on large overlapping item sets. Exhausting the
        // budget leaves their explicit guards intact.
        visits += choices;
        if (visits > 8 * combinations)
            return false;
        for (std::size_t n = 0; n < choices; ++n) {
            if (n % 256 == 0)
                owner_.checkpoint();
            auto code = n;
            auto index = start;
            for (const auto stride : wildcardStrides) {
                index += (code % states) * stride;
                code /= states;
            }
            if (!covered[index]) {
                covered[index] = true;
                if (--remaining == 0)
                    return true;
            }
        }
    }
    return false;
}

void BodyBuilder::execCase(const sast::Statement& s, ProcState& st) {
    const auto& c = s.as<sast::CaseStatement>();
    const auto l = s.sourceRange.start();
    using Condition = sast::CaseStatementCondition;
    const bool inside = c.condition == Condition::Inside;
    const bool exact = c.condition == Condition::Normal && c.expr.type->isIntegral();
    const auto comparison = c.condition == Condition::WildcardJustZ ? CellKind::CaseZEq
                          : c.condition == Condition::WildcardXOrZ ? CellKind::CaseXEq
                          : exact ? CellKind::CaseEq : CellKind::Eq;
    const bool symmetricWildcard = comparison == CellKind::CaseZEq || comparison == CellKind::CaseXEq;
    const bool canDeferDefault = !c.defaultCase && (exact || comparison == CellKind::CaseZEq);
    const bool fourStateSelector = c.expr.unwrapImplicitConversions().type->isFourState();
    const SigSpec sel = lower(c.expr);
    std::vector<ConstBits> constantItems;
    SigSpec nonBinaryItemSignals;

    auto itemCond = [&](const sast::CaseStatement::ItemGroup& g) {
        SigSpec acc;
        for (const auto* ie : g.expressions) {
            if (inside) { // case (x) inside [0:3], 5: like x inside {...}
                auto m = insideItem(sel, c.expr.type->isSigned(), *ie, l);
                if (!m) {
                    unsupported("IR-UNSUPPORTED-STMT",
                                "case ... inside with an item of type '" + ie->type->toString() + "'", l);
                    m = cell(CellKind::Opaque, {sel}, 1, l);
                }
                acc = acc.empty() ? *m : cell(CellKind::Or, {acc, *m}, 1, l);
                continue;
            }
            SigSpec v = lower(*ie);
            const std::uint32_t w = std::max(v.width(), sel.width());
            SigSpec a = sel.resized(w, false);
            SigSpec b = v.resized(w, false);
            auto bc = b.asConst();
            const bool fourStateItem = ie->unwrapImplicitConversions().type->isFourState();
            if (canDeferDefault && !bc && fourStateItem)
                for (const auto& chunk : b.chunks())
                    if (!chunk.isConst())
                        nonBinaryItemSignals.append(chunk);
            const auto itemComparison = exact && !fourStateSelector &&
                                                (!fourStateItem || (bc && bc->isFullyDefined()))
                                          ? CellKind::Eq : comparison;
            SigSpec eq;
            if (const auto ac = a.asConst(); itemComparison == CellKind::Eq && ac && bc &&
                                                 ac->isFullyDefined() && bc->isFullyDefined())
                // a constant selector (case (BITS) in C64_MiSTer sid_dac.sv): only the matching
                // item is lowered, the others are not hardware
                eq = SigSpec::constant(*ac == *bc ? 1 : 0, 1);
            else
                eq = cell(itemComparison, {std::move(a), std::move(b)}, 1, l);
            if (canDeferDefault && fourStateSelector && bc)
                constantItems.push_back(std::move(*bc));
            acc = acc.empty() ? eq : cell(CellKind::Or, {acc, eq}, 1, l);
            if (symmetricWildcard)
                if (const auto matched = acc.asConst(); matched && matched->toUint() == 1)
                    break;
        }
        return acc.empty() ? SigSpec::constant(0, 1) : acc;
    };

    const ProcState base = st;
    ProcState result = base;
    if (!symmetricWildcard && c.defaultCase)
        exec(*c.defaultCase, result);
    std::vector<SigSpec> conds;
    bool fixedMatch = false;
    for (const auto& g : c.items) {
        conds.push_back(itemCond(g));
        if (symmetricWildcard)
            if (const auto matched = conds.back().asConst(); matched && matched->toUint() == 1) {
                fixedMatch = true;
                break;
            }
    }
    if (symmetricWildcard && c.defaultCase && !fixedMatch)
        exec(*c.defaultCase, result);
    // unique case / priority case: an item always matches (no match is a violation
    // at run time); synthesis reads it as a full case: the last item takes the rest
    // (unique0 makes no such promise)
    // (* full_case *) (picorv32: case (mem_wordsize) 0, 1, 2 of a 2-bit selector): the
    // values not listed are don't-cares for synthesis, read the same way
    const bool fullCaseAttr = std::ranges::any_of(sym_.getCompilation().getAttributes(c), [](const auto* a) {
        return a->name == "full_case" || a->name == "FULL_CASE";
    });
    if (!c.defaultCase && !fixedMatch && !conds.empty() &&
        (c.check == sast::UniquePriorityCheck::Unique || c.check == sast::UniquePriorityCheck::Priority ||
         fullCaseAttr))
        conds.back() = SigSpec::constant(1, 1);
    bool binaryComplete = false;

    // without a default, the case is still complete when its constant items
    // list every value of a narrow selector (casez/casex: wildcard bits match
    // both values): the last item then needs no condition, so the uncovered
    // rest does not become a latch
    // The selector is extended to the width of the widest item (case (s) 0: ...
    // compares s as 32 bits): its constant-zero upper bits do not vary, only the
    // bits below them count; an item with a 1 there never matches.
    // A sign-extended selector (case ($signed(s)) -1: ...): its upper bits are
    // copies of the sign bit; an item matches only if its upper bits are too.
    std::uint32_t w = sel.width();
    while (w > 0) {
        const auto top = sel.extract(w - 1, 1).asConst();
        if (!top || (*top)[0] != ir::Logic::L0)
            break;
        --w;
    }
    bool signExtended = false;
    if (w == sel.width())
        while (w > 1 && !sel.extract(w - 1, 1).asConst() && sel.extract(w - 1, 1) == sel.extract(w - 2, 1)) {
            --w;
            signExtended = true;
        }
    if (!c.defaultCase && !fixedMatch && !c.items.empty() && w > 0 && w <= 12) {
        std::vector<bool> seen(std::size_t{1} << w, false);
        std::vector<std::optional<Logic>> selectorLevels(w);
        std::uint64_t fixedMask = 0;
        std::uint64_t fixedVal = 0;
        for (std::uint32_t i = 0; i < w; ++i) {
            if (const auto k = sel.bit(i).asConst()) {
                const auto bit = (*k)[0];
                if (exact || symmetricWildcard || bit == Logic::L0 || bit == Logic::L1) {
                    selectorLevels[i] = bit;
                    fixedMask |= std::uint64_t{1} << i;
                    if (bit == Logic::L1)
                        fixedVal |= std::uint64_t{1} << i;
                }
            }
        }
        bool constant = true;
        for (const auto& g : c.items)
            for (const auto* ie : g.expressions) {
                if (ie->kind == sast::ExpressionKind::ValueRange) { // case inside [lo:hi]
                    const auto& r = ie->as<sast::ValueRangeExpression>();
                    const std::uint64_t maxValue = (std::uint64_t{1} << w) - 1;
                    std::uint64_t lo = 0;
                    std::uint64_t hi = maxValue;
                    bool bounded = r.rangeKind == sast::ValueRangeKind::Simple && !signExtended &&
                                   !r.left().type->isSigned() && !r.right().type->isSigned();
                    auto bound = [&](const sast::Expression& x, std::uint64_t& out) {
                        if (x.unwrapImplicitConversions().kind == sast::ExpressionKind::UnboundedLiteral)
                            return;
                        const auto cx = lower(x).asConst();
                        const auto u = cx ? cx->toUint() : std::nullopt;
                        if (u)
                            out = *u;
                        else
                            bounded = false;
                    };
                    if (bounded) {
                        bound(r.left(), lo);
                        bound(r.right(), hi);
                    }
                    if (!bounded) {
                        constant = false;
                        break;
                    }
                    for (std::uint64_t v = lo; v <= std::min(hi, maxValue); ++v)
                        seen[v] = true;
                    continue;
                }
                const auto full = lower(*ie).resized(sel.width(), false).asConst();
                if (!full) {
                    constant = false;
                    break;
                }
                bool never = false; // a 1 (or, in a plain case, x/z) where the selector is 0
                for (std::uint32_t i = w; i < sel.width(); ++i) {
                    const auto b = (*full)[i];
                    if (signExtended) { // the selector's bit here equals its bit w - 1
                        if (b != (*full)[w - 1])
                            never = true;
                        continue;
                    }
                    const bool wild = b != ir::Logic::L0 && b != ir::Logic::L1 &&
                                      (c.condition == sast::CaseStatementCondition::WildcardXOrZ || inside ||
                                       (c.condition == sast::CaseStatementCondition::WildcardJustZ &&
                                        b == ir::Logic::Z));
                    if (b != ir::Logic::L0 && !wild)
                        never = true;
                }
                if (never)
                    continue;
                const auto vc = std::optional<ir::ConstBits>(full->extract(0, w));
                std::uint64_t fixed = 0;
                std::vector<std::uint32_t> dc; // don't-care bit positions
                for (std::uint32_t i = 0; i < w && constant; ++i) {
                    const auto b = (*vc)[i];
                    // A fixed four-state selector must match the item even
                    // when other bits are enumerated as binary values.
                    if ((exact || symmetricWildcard) && selectorLevels[i]) {
                        if (caseBitMatch(comparison, selectorLevels[i], b) == false) {
                            never = true;
                            break;
                        }
                        if (*selectorLevels[i] == Logic::L1)
                            fixed |= std::uint64_t{1} << i;
                        continue;
                    }
                    if (b == ir::Logic::L1)
                        fixed |= std::uint64_t{1} << i;
                    else if (b != ir::Logic::L0) {
                        const bool wild = c.condition == sast::CaseStatementCondition::WildcardXOrZ || inside ||
                                          (c.condition == sast::CaseStatementCondition::WildcardJustZ &&
                                           b == ir::Logic::Z);
                        if (wild)
                            dc.push_back(i);
                        else
                            constant = false; // never matches a two-state value
                    }
                }
                if (!constant)
                    break;
                if (never)
                    continue;
                for (std::uint64_t m = 0; m < (std::uint64_t{1} << dc.size()); ++m) {
                    std::uint64_t v = fixed;
                    for (std::size_t k = 0; k < dc.size(); ++k)
                        if ((m >> k) & 1U)
                            v |= std::uint64_t{1} << dc[k];
                    seen[v] = true;
                }
            }
        bool complete = constant;
        for (std::uint64_t v = 0; complete && v < seen.size(); ++v)
            if ((v & fixedMask) == fixedVal && !seen[v])
                complete = false;
        // a last item that is already constant stays so (a constant selector: an item
        // that never matches is not lowered)
        binaryComplete = complete;
    }
    // otherwise, the items together match every two-state value of the signals the
    // selector is made of (C64_MiSTer NextZ80ALU: case (OP[3] ? EXOP[2:0] : OP[2:0])
    // lists all 8 values; the selector, a 32-bit multiplexer, has no constant upper bits)
    if (!binaryComplete && !c.defaultCase && conds.size() > 1 && !conds.back().isFullyConst()) {
        SigSpec any = conds.front();
        for (std::size_t k = 1; k < conds.size(); ++k)
            any = cell(CellKind::Or, {any, conds[k]}, 1, l);
        binaryComplete = ed_.alwaysTrue(any);
    }
    bool inferredDefault = false;
    if (!c.defaultCase && !conds.empty() && !conds.back().isFullyConst()) {
        if (canDeferDefault && fourStateSelector && caseCovers(comparison, sel, constantItems)) {
            conds.back() = SigSpec::constant(1, 1);
        }
        else if (binaryComplete) {
            if (canDeferDefault) {
                SigSpec unresolved;
                if (fourStateSelector)
                    for (const auto& chunk : sel.chunks())
                        if (!chunk.isConst())
                            unresolved.append(chunk);
                unresolved.append(nonBinaryItemSignals);
                inferredDefault = !unresolved.empty();
                if (inferredDefault) {
                    const auto kind = exact ? CellKind::CaseInferredDefault : CellKind::CaseZInferredDefault;
                    conds.back() = cell(kind, {conds.back(), unresolved}, 1, l);
                }
            }
            if (!inferredDefault)
                conds.back() = SigSpec::constant(1, 1);
        }
    }

    for (std::size_t k = conds.size(); k-- > 0;) {
        const SigSpec& cond = conds[k];
        if (auto kc = cond.asConst(); kc && kc->isFullyDefined()) {
            if (kc->isZero())
                continue;
            ProcState t = base;
            exec(*c.items[k].stmt, t);
            result = std::move(t);
            continue;
        }
        ProcState t = base;
        exec(*c.items[k].stmt, t);
        ProcState merged;
        merge(cond, t, result, merged, l);
        // The binary synthesis coverage still applies to assignment masks.
        // Keeping the guarded data path also preserves real feedback when
        // an instance connection resolves a comparison to X or Z.
        if (inferredDefault && k + 1 == conds.size())
            merged.all = std::move(t.all);
        result = std::move(merged);
    }
    st = std::move(result);
}

void BodyBuilder::execFor(const sast::Statement& s, ProcState& st) {
    ProcGuard guard(proc_, &st);
    const auto& f = s.as<sast::ForLoopStatement>();
    const auto l = s.sourceRange.start();

    for (const auto* v : f.loopVars) {
        loopVars_.insert(v);
        if (const auto* init = v->getInitializer())
            assignTargets({wholeTarget(v, widthOf(*v))}, lower(*init), false, l);
    }
    for (const auto* init : f.initializers) {
        if (init->kind == sast::ExpressionKind::Assignment) {
            const auto& lhs = init->as<sast::AssignmentExpression>().left();
            if (lhs.kind == sast::ExpressionKind::NamedValue)
                loopVars_.insert(&lhs.as<sast::NamedValueExpression>().symbol);
        }
        execExpressionStatement(*init, st);
    }
    if (!f.stopExpr) {
        unsupported("IR-UNSUPPORTED-LOOP", "for loop without a stop condition", l);
        return;
    }
    // The condition may AND a constant bound with a value computed in the body
    // ((i < N) & !found: a break written as a flag): the bound unrolls the loop,
    // the rest guards each iteration; once it is false, the later iterations do
    // not run either (the guard accumulates).
    SigSpec active; // empty: every iteration so far ran
    for (int iter = 0;; ++iter) {
        std::optional<bool> bound;
        SigSpec guardNow;
        std::function<bool(const sast::Expression&)> split = [&](const sast::Expression& c) -> bool {
            const SigSpec v = toBool(lower(c), l);
            if (auto k = v.asConst(); k && k->isFullyDefined()) {
                bound = bound.value_or(true) && !k->isZero();
                return true;
            }
            if (c.kind == sast::ExpressionKind::BinaryOp) {
                const auto& b = c.as<sast::BinaryExpression>();
                if (b.op == sast::BinaryOperator::LogicalAnd ||
                    (b.op == sast::BinaryOperator::BinaryAnd && c.type->isIntegral() && c.type->getBitWidth() == 1))
                    return split(b.left()) && split(b.right());
            }
            if (c.kind == sast::ExpressionKind::Conversion)
                return split(c.as<sast::ConversionExpression>().operand());
            guardNow = guardNow.empty() ? v : cell(CellKind::And, {guardNow, v}, 1, l);
            return true;
        };
        if (!split(*f.stopExpr) || !bound) {
            unsupported("IR-UNSUPPORTED-LOOP", "for loop whose condition is not constant after unrolling", l);
            return;
        }
        if (!*bound)
            return;
        if (iter >= kMaxLoopIterations) {
            unsupported("IR-UNSUPPORTED-LOOP", "for loop exceeds " + std::to_string(kMaxLoopIterations) + " iterations", l);
            return;
        }
        if (!guardNow.empty())
            active = active.empty() ? guardNow : cell(CellKind::And, {active, guardNow}, 1, l);
        if (active.empty()) {
            exec(f.body, st);
        }
        else {
            ProcState t = st;
            exec(f.body, t);
            ProcState merged;
            merge(active, t, st, merged, l);
            st = std::move(merged);
        }
        // the loop variable steps on in every iteration: it stays a constant
        for (const auto* step : f.steps)
            execExpressionStatement(*step, st);
    }
}

// while (c) body, as synthesis tools unroll it: the iterations run while the condition holds.
// The number of iterations is bounded by a trial run in which every iteration runs: the first
// iteration whose condition is constant false there (value >>= 1 until value == 0: after the
// value's width) ends every run, as any run that got so far ran all iterations before it. Up to
// that bound, each iteration runs under the conditions so far (the clogb2 function of Intel's
// width adapter called with a value computed in the design).
void BodyBuilder::execWhile(const sast::Statement& s, ProcState& st) {
    ProcGuard guard(proc_, &st);
    const auto& w = s.as<sast::WhileLoopStatement>();
    const auto l = s.sourceRange.start();
    auto condition = [&](ProcState& state) {
        ProcGuard g(proc_, &state);
        return toBool(lower(w.cond), l);
    };
    auto constant = [](const SigSpec& v) -> std::optional<bool> {
        if (auto k = v.asConst(); k && k->isFullyDefined())
            return !k->isZero();
        return std::nullopt;
    };
    // the bound: a trial run without guards
    int bound = 0;
    {
        ProcState trial = st;
        ++quiet_;
        for (;; ++bound) {
            const auto c = constant(condition(trial));
            if (c && !*c)
                break;
            if (bound >= kMaxWhileIterations || trial.returned) {
                bound = -1;
                break;
            }
            ProcGuard g(proc_, &trial);
            exec(w.body, trial);
        }
        --quiet_;
    }
    if (bound < 0) {
        unsupported("IR-UNSUPPORTED-LOOP",
                    "while loop that does not end within " + std::to_string(kMaxWhileIterations) + " iterations", l);
        return;
    }
    SigSpec active; // empty: every iteration so far ran
    for (int iter = 0; iter < bound && !st.returned; ++iter) {
        const SigSpec c = condition(st);
        if (const auto k = constant(c)) {
            if (!*k)
                return;
        }
        else
            active = active.empty() ? c : cell(CellKind::And, {active, c}, 1, l);
        if (active.empty()) {
            exec(w.body, st);
            continue;
        }
        ProcState t = st;
        {
            ProcGuard g(proc_, &t);
            exec(w.body, t);
        }
        ProcState merged;
        merge(active, t, st, merged, l);
        st = std::move(merged);
    }
}

void BodyBuilder::merge(const SigSpec& cond, ProcState& t, ProcState& f, ProcState& out, slang::SourceLocation l) {
    auto mergeValues = [&](OrderedSymMap<SigSpec>& tm, OrderedSymMap<SigSpec>& fm, OrderedSymMap<SigSpec>& om) {
        auto one = [&](const sast::ValueSymbol* s) {
            if (om.find(s))
                return;
            const SigSpec* tv = tm.find(s);
            const SigSpec* fv = fm.find(s);
            SigSpec a = fv ? *fv : defaultValue(*s);
            SigSpec b = tv ? *tv : defaultValue(*s);
            if (a == b) {
                om[s] = a;
                return;
            }
            const std::uint32_t w = std::max(a.width(), b.width());
            om[s] = cell(CellKind::Mux, {a.resized(w, false), b.resized(w, false), cond}, w, l);
        };
        for (const auto& [s, v] : tm)
            one(s);
        for (const auto& [s, v] : fm)
            one(s);
    };
    mergeValues(t.cur, f.cur, out.cur);
    mergeValues(t.nba, f.nba, out.nba);

    auto mergeMasks = [](OrderedSymMap<BitMask>& tm, OrderedSymMap<BitMask>& fm, OrderedSymMap<BitMask>& om,
                         bool isAll) {
        auto one = [&](const sast::ValueSymbol* s) {
            if (om.find(s))
                return;
            const BitMask* a = tm.find(s);
            const BitMask* b = fm.find(s);
            const std::size_t n = std::max(a ? a->size() : 0, b ? b->size() : 0);
            BitMask m(n, false);
            for (std::size_t i = 0; i < n; ++i) {
                const bool av = a && i < a->size() && (*a)[i];
                const bool bv = b && i < b->size() && (*b)[i];
                m[i] = isAll ? (av && bv) : (av || bv);
            }
            om[s] = std::move(m);
        };
        for (const auto& [s, v] : tm)
            one(s);
        for (const auto& [s, v] : fm)
            one(s);
    };
    mergeMasks(t.any, f.any, out.any, false);
    mergeMasks(t.all, f.all, out.all, true);

    out.blockingWritten = t.blockingWritten;
    out.blockingWritten.insert(f.blockingWritten.begin(), f.blockingWritten.end());
    out.nbaWritten = t.nbaWritten;
    out.nbaWritten.insert(f.nbaWritten.begin(), f.nbaWritten.end());
    if (t.returned != f.returned)
        unsupported("IR-UNSUPPORTED-STMT", "return inside a conditional branch of a function", l);
    out.returned = t.returned && f.returned;
}

// ============================================================================
// Functions
// ============================================================================

SigSpec BodyBuilder::inlineFunction(const sast::Expression& e) {
    const auto& call = e.as<sast::CallExpression>();
    const auto* sub = std::get<0>(call.subroutine);
    const std::uint32_t w = e.type->isIntegral() ? e.type->getBitWidth() : 0;
    if (!sub || sub->subroutineKind != sast::SubroutineKind::Function)
        return opaque(e, "call of task '" + std::string(call.getSubroutineName()) + "' in an expression");
    if (inlineDepth_ >= kMaxInlineDepth)
        return opaque(e, "function recursion deeper than " + std::to_string(kMaxInlineDepth));

    const auto formals = sub->getArguments();
    const auto actuals = call.arguments();
    if (formals.size() != actuals.size())
        return opaque(e, "function call with default arguments");

    ProcState fs;
    // Arguments are evaluated in the caller's context.
    std::vector<SigSpec> argValues;
    for (std::size_t i = 0; i < formals.size(); ++i) {
        if (formals[i]->direction != sast::ArgumentDirection::In)
            return opaque(e, "function '" + std::string(sub->name) + "' with output/inout arguments");
        argValues.push_back(lower(*actuals[i]));
    }
    for (std::size_t i = 0; i < formals.size(); ++i)
        fs.cur[formals[i]] = argValues[i].resized(widthOf(*formals[i]), false);

    const auto* savedRet = retVar_;
    retVar_ = sub->returnValVar;
    ++inlineDepth_;
    exec(sub->getBody(), fs);
    --inlineDepth_;
    retVar_ = savedRet;

    if (sub->returnValVar) {
        if (const auto* v = fs.cur.find(sub->returnValVar))
            return v->resized(w, false);
    }
    return SigSpec::allX(w);
}

// ============================================================================
// Processes
// ============================================================================

namespace {
bool onlyAssertions(const sast::Statement& s) {
    switch (s.kind) {
        case sast::StatementKind::ConcurrentAssertion:
        case sast::StatementKind::ImmediateAssertion:
        case sast::StatementKind::Empty: return true;
        case sast::StatementKind::Block: return onlyAssertions(s.as<sast::BlockStatement>().body);
        case sast::StatementKind::List:
            return std::ranges::all_of(s.as<sast::StatementList>().list,
                                       [](const sast::Statement* x) { return onlyAssertions(*x); });
        default: return false;
    }
}
/// True when the statement waits or is otherwise not hardware: a delay or event
/// control, wait, an event trigger, forever, disable, or a task call (which may
/// wait). Such an always block without an event control is a testbench process.
struct TimingFinder : sast::ASTVisitor<TimingFinder, sast::VisitFlags::Statements | sast::VisitFlags::Expressions> {
    bool found = false;
    void handle(const sast::TimedStatement&) { found = true; }
    void handle(const sast::WaitStatement&) { found = true; }
    void handle(const sast::WaitForkStatement&) { found = true; }
    void handle(const sast::WaitOrderStatement&) { found = true; }
    void handle(const sast::EventTriggerStatement&) { found = true; }
    void handle(const sast::ForeverLoopStatement&) { found = true; }
    void handle(const sast::DisableStatement&) { found = true; }
    void handle(const sast::DisableForkStatement&) { found = true; }
    void handle(const sast::AssignmentExpression& e) {
        if (e.timingControl)
            found = true;
        else
            visitDefault(e);
    }
    void handle(const sast::CallExpression& e) {
        if (!e.isSystemCall() && e.getSubroutineKind() == sast::SubroutineKind::Task) {
            // a task calling a task (BrianHG DDR3: send_cmd calls SET_cas): it waits
            // only if the called task does; a recursive task is not hardware
            const auto* sub = std::get<0>(e.subroutine);
            if (!sub || !inside.insert(sub).second || inside.size() > 16) {
                found = true;
                return;
            }
            sub->getBody().visit(*this);
            inside.erase(sub);
        }
        visitDefault(e);
    }
    std::set<const sast::SubroutineSymbol*> inside; ///< tasks being searched (recursion)
};

bool hasTiming(const sast::Statement& s) {
    TimingFinder f;
    s.visit(f);
    return f.found;
}
} // namespace

void BodyBuilder::execTaskCall(const sast::CallExpression& call, ProcState& st, slang::SourceLocation l) {
    // a task without timing is synthesizable: inlined in the caller's process
    // (FX68K: mySubber(a, b, cin, add, isByte, result, cout, ov)). Its body runs
    // on the caller's state, so it reads the caller's current values and its
    // writes to variables outside it (module variables) take effect as in the
    // caller; its own locals and formals are dropped afterwards, the outputs
    // copied to the actuals.
    const auto* sub = std::get<0>(call.subroutine);
    const std::string name(call.getSubroutineName());
    auto refuse = [&](const std::string& why) {
        unsupported("IR-UNSUPPORTED-STMT", "task call '" + name + "'" + (why.empty() ? "" : ": " + why), l);
    };
    if (!sub || hasTiming(sub->getBody()))
        return refuse("it waits (delay, event control or wait)");
    if (inlineDepth_ >= kMaxInlineDepth)
        return refuse("calls nested deeper than " + std::to_string(kMaxInlineDepth));
    const auto formals = sub->getArguments();
    const auto actuals = call.arguments();
    if (formals.size() != actuals.size())
        return refuse("default arguments");
    // the actual of an output argument: slang binds it as an assignment to the actual
    auto outActual = [](const sast::Expression* a) -> const sast::Expression* {
        return a->kind == sast::ExpressionKind::Assignment ? &a->as<sast::AssignmentExpression>().left() : a;
    };
    for (const auto* f : formals)
        if (f->direction == sast::ArgumentDirection::Ref)
            return refuse("ref argument '" + std::string(f->name) + "'");
    // arguments are evaluated in the caller's state, before the body runs
    std::vector<SigSpec> inputs(formals.size());
    {
        ProcGuard guard(proc_, &st);
        for (std::size_t i = 0; i < formals.size(); ++i)
            if (formals[i]->direction != sast::ArgumentDirection::Out)
                inputs[i] = lower(*outActual(actuals[i])).resized(widthOf(*formals[i]), false);
    }
    ProcState fs = st;
    const bool returned = fs.returned;
    fs.returned = false;
    for (std::size_t i = 0; i < formals.size(); ++i)
        if (formals[i]->direction != sast::ArgumentDirection::Out)
            fs.cur[formals[i]] = inputs[i];
    ++inlineDepth_;
    exec(sub->getBody(), fs);
    --inlineDepth_;
    std::vector<std::optional<SigSpec>> outputs(formals.size());
    for (std::size_t i = 0; i < formals.size(); ++i)
        if (formals[i]->direction == sast::ArgumentDirection::Out ||
            formals[i]->direction == sast::ArgumentDirection::InOut)
            if (const SigSpec* v = fs.cur.find(formals[i]))
                outputs[i] = *v;
    // the task's own locals and formals end with the call
    auto inside = [&](const sast::ValueSymbol* v) {
        for (const auto* sc = v->getParentScope(); sc; sc = sc->asSymbol().getParentScope())
            if (&sc->asSymbol() == sub)
                return true;
        return false;
    };
    fs.cur.eraseIf(inside);
    fs.nba.eraseIf(inside);
    fs.any.eraseIf(inside);
    fs.all.eraseIf(inside);
    std::erase_if(fs.blockingWritten, inside);
    std::erase_if(fs.nbaWritten, inside);
    fs.returned = returned;
    st = std::move(fs);
    ProcGuard guard(proc_, &st); // the outputs are assigned in the caller's process
    for (std::size_t i = 0; i < formals.size(); ++i) {
        if (!outputs[i])
            continue; // not an output, or never written
        auto targets = lvalue(*outActual(actuals[i]));
        if (!targets)
            continue;
        std::uint32_t tw = 0;
        for (const auto& t : *targets)
            tw += t.width;
        assignTargets(*targets, outputs[i]->resized(tw, false), false, l);
    }
}


void BodyBuilder::lowerProcedure(const sast::ProceduralBlockSymbol& pb) {
    const auto unsupportedBefore = owner_.design().unsupported.size();
    lowerProcedureBody(pb);
    if (owner_.design().unsupported.size() != unsupportedBefore) {
        // An unsupported body can contain writes that never became IR drivers.
        UnverifiedWrites writes;
        pb.getBody().visit(writes);
        for (const auto* target : writes.targets)
            if (const auto found = netOf_.find(target); found != netOf_.end())
                unverifiedInitialValues_.insert(found->second);
    }
}

void BodyBuilder::lowerProcedureBody(const sast::ProceduralBlockSymbol& pb) {
    const auto* savedBlock = std::exchange(curBlock_, &pb);
    struct Restore {
        const sast::ProceduralBlockSymbol*& slot;
        const sast::ProceduralBlockSymbol* value;
        ~Restore() { slot = value; }
    } restore{curBlock_, savedBlock};
    using PK = sast::ProceduralBlockKind;
    const auto l = pb.location;
    const auto& body = unwrapInvalid(pb.getBody());
    switch (pb.procedureKind) {
        case PK::Final: return;
        case PK::Initial: lowerInitial(body, l); return;
        case PK::AlwaysComb: lowerComb(body, false, l); return;
        case PK::AlwaysLatch: lowerComb(body, true, l); return;
        case PK::Always:
        case PK::AlwaysFF: break;
    }

    // concurrent assertions (assert property ...) are elaborated as always
    // blocks: verification code, no hardware
    if (onlyAssertions(body))
        return;
    if (body.kind != sast::StatementKind::Timed && !hasTiming(body)) {
        // 'always begin ... end' without an event control: Quartus and Vivado
        // synthesize it as combinational logic (as always @*)
        warn("IR-ALWAYS-NO-EVENT", Severity::Warning,
             "always block without an event control: read as combinational logic (always @*), as synthesis "
             "tools do (use always @* or always_comb)",
             l);
        lowerComb(body, false, l);
        return;
    }
    if (body.kind != sast::StatementKind::Timed) {
        unsupported("IR-UNSUPPORTED-PROCESS",
                    "always block without an event control (" + std::string(sast::toString(body.kind)) + ")", l);
        return;
    }
    const auto& timed = body.as<sast::TimedStatement>();
    const auto& timing = timed.timing;

    std::vector<const sast::SignalEventControl*> events;
    switch (timing.kind) {
        case sast::TimingControlKind::ImplicitEvent: lowerComb(timed.stmt, false, l); return;
        case sast::TimingControlKind::SignalEvent: events.push_back(&timing.as<sast::SignalEventControl>()); break;
        case sast::TimingControlKind::EventList:
            for (const auto* ev : timing.as<sast::EventListControl>().events) {
                if (ev->kind != sast::TimingControlKind::SignalEvent) {
                    unsupported("IR-UNSUPPORTED-PROCESS", "complex event control", l);
                    return;
                }
                events.push_back(&ev->as<sast::SignalEventControl>());
            }
            break;
        default:
            unsupported("IR-UNSUPPORTED-PROCESS", "always block with a delay or unsupported timing control", l);
            return;
    }

    std::size_t edges = 0;
    for (const auto* ev : events) {
        if (ev->iffCondition) {
            unsupported("IR-UNSUPPORTED-PROCESS", "event control with 'iff'", l);
            return;
        }
        if (ev->edge == sast::EdgeKind::BothEdges) {
            unsupported("IR-UNSUPPORTED-PROCESS", "dual-edge ('edge') event control", l);
            return;
        }
        if (ev->edge != sast::EdgeKind::None)
            ++edges;
    }
    if (edges == 0) {
        lowerComb(timed.stmt, false, l); // @(a or b): level-sensitive list
        return;
    }
    if (edges != events.size()) {
        unsupported("IR-UNSUPPORTED-PROCESS", "event list mixing edge and level sensitivity", l);
        return;
    }
    std::vector<std::pair<Edge, const sast::Expression*>> list;
    for (const auto* ev : events)
        list.emplace_back(ev->edge == sast::EdgeKind::PosEdge ? Edge::Pos : Edge::Neg, &ev->expr);
    lowerSequential(timed.stmt, std::move(list), l);
}

void BodyBuilder::lowerInitial(const sast::Statement& body, slang::SourceLocation l) {
    ProcState st;
    const bool savedInitial = std::exchange(inInitial_, true);
    exec(body, st);
    inInitial_ = savedInitial;
    for (const auto& [s, mask] : st.any) {
        auto net = netFor(*s);
        if (!net)
            continue;
        const SigSpec* v = st.cur.find(s);
        if (!v)
            v = st.nba.find(s);
        if (!v)
            continue;
        auto& n = body_.net(*net);
        const auto next = v->width() == n.width ? v->asConst() : std::nullopt;
        auto [entry, inserted] = initialStates_.try_emplace(*net);
        auto& [known, processWrites] = entry->second;
        if (inserted) {
            known.assign(n.width, n.init.has_value());
            processWrites.assign(n.width, false);
        }
        auto values = n.init.value_or(ConstBits(n.width, Logic::X));
        const auto* alwaysWritten = st.all.find(s);
        bool conflict = false;
        for (std::uint32_t bit = 0; bit < n.width && bit < mask.size(); ++bit) {
            if (!mask[bit])
                continue;
            const bool same = next && known[bit] && (*next)[bit] == values[bit];
            const bool unconditional = alwaysWritten && bit < alwaysWritten->size() && (*alwaysWritten)[bit];
            conflict |= processWrites[bit] && known[bit] && next && !same;
            // Separate time-zero processes have no guaranteed order. A later
            // constant assignment cannot resolve a prior ambiguous one.
            known[bit] = next && (unconditional || same) && (!processWrites[bit] || same);
            processWrites[bit] = true;
            values[bit] = known[bit] ? (*next)[bit] : Logic::X;
        }
        if (std::ranges::any_of(known, [](bool bit) { return bit; }))
            n.init = std::move(values);
        else
            n.init.reset();
        if (conflict)
            warn("IR-INITIAL-CONFLICT", Severity::Warning,
                 "initial blocks assign different values to overlapping bits of '" + n.name + "'", l);
        if (!next) {
            warn("IR-INITIAL-IGNORED", Severity::Info,
                 "initial block assigns a non-constant value to '" + n.name + "'; ignored", l);
        }
    }
}

void BodyBuilder::lowerComb(const sast::Statement& body, bool intendedLatch, slang::SourceLocation l) {
    ProcState st;
    exec(body, st);
    // A variable assigned both ways (`x = a; ... x <= 0;`): lower its
    // non-blocking assignments as blocking, as synthesis does. Keeping them
    // apart would make the paths without one hold the old value: a loop.
    std::unordered_set<const sast::ValueSymbol*> mixed;
    for (const auto& [s, mask] : st.any)
        if (st.nbaWritten.contains(s) && st.blockingWritten.contains(s))
            mixed.insert(s);
    if (!mixed.empty()) {
        nbaAsBlocking_ = mixed;
        st = ProcState{};
        exec(body, st);
        nbaAsBlocking_.clear();
    }

    for (const auto& [s, anyMask] : st.any) {
        const SigSpec* nbaV = st.nba.find(s);
        const SigSpec* curV = st.cur.find(s);
        const SigSpec* value = nbaV ? nbaV : curV;
        if (!value)
            continue;
        if (loopVars_.contains(s) && value->isFullyConst())
            continue; // loop index, no hardware
        auto net = netFor(*s);
        if (!net)
            continue;
        if (mixed.contains(s))
            warn("IR-MIXED-ASSIGN", Severity::Warning,
                 "'" + body_.net(*net).name +
                     "' uses both blocking and non-blocking assignments in a combinational block; the non-blocking "
                     "ones are taken as blocking",
                 l);

        const BitMask* allMask = st.all.find(s);
        const auto W = body_.net(*net).width;
        BitMask comb(W, false);
        BitMask latch(W, false);
        for (std::uint32_t i = 0; i < W && i < anyMask.size(); ++i) {
            if (!anyMask[i])
                continue;
            const bool full = allMask && i < allMask->size() && (*allMask)[i];
            if (full && !intendedLatch)
                comb[i] = true;
            else
                latch[i] = true;
        }
        for (const auto& [o, w] : runs(comb))
            body_.connections.push_back({SigSpec::net(*net, w, o), value->extract(o, w), ConnKind::Process, loc(l)});
        // Latch warnings are issued after dead-storage removal (pruneDeadStorage):
        // a "latch" whose output is never read is not hardware.
        for (const auto& [o, w] : runs(latch)) {
            ed_.addLatch({SigSpec::net(*net, w, o), value->extract(o, w), loc(l)}, !intendedLatch);
        }
    }
}

std::optional<BodyBuilder::ResetCondition> BodyBuilder::resetCondition(const sast::Expression& cond) {
    const sast::Expression* e = &cond;
    bool activeHigh = true;
    std::optional<bool> nonBinaryActive;
    for (;;) {
        if (e->kind == sast::ExpressionKind::UnaryOp) {
            const auto& u = e->as<sast::UnaryExpression>();
            if (u.op == sast::UnaryOperator::LogicalNot || u.op == sast::UnaryOperator::BitwiseNot) {
                activeHigh = !activeHigh;
                e = &u.operand();
                continue;
            }
        }
        if (e->kind == sast::ExpressionKind::BinaryOp) {
            const auto& b = e->as<sast::BinaryExpression>();
            const bool eq = b.op == sast::BinaryOperator::Equality || b.op == sast::BinaryOperator::CaseEquality;
            const bool ne = b.op == sast::BinaryOperator::Inequality || b.op == sast::BinaryOperator::CaseInequality;
            if (eq || ne) {
                auto rc = lower(b.right()).asConst();
                auto lc = lower(b.left()).asConst();
                const sast::Expression* other = rc ? &b.left() : (lc ? &b.right() : nullptr);
                const auto& c = rc ? rc : lc;
                if (other && c && c->isFullyDefined()) {
                    const auto& source = other->unwrapImplicitConversions();
                    if (source.type->isIntegral() && source.type->getBitWidth() == 1) {
                        const bool matchesLow = c->isZero();
                        const auto high = SigSpec::constant(1, 1).resized(c->width(), source.type->isSigned());
                        const bool matchesHigh = c == high.asConst();
                        if (matchesLow != matchesHigh) {
                            // Exact equality to a binary value returns 0 for X/Z;
                            // exact inequality returns 1. Apply the outer polarity.
                            if (source.type->isFourState() &&
                                (b.op == sast::BinaryOperator::CaseEquality ||
                                 b.op == sast::BinaryOperator::CaseInequality))
                                nonBinaryActive = ne == activeHigh;
                            if (matchesLow == eq)
                                activeHigh = !activeHigh;
                            e = other;
                            continue;
                        }
                    }
                }
            }
        }
        if (e->kind == sast::ExpressionKind::Conversion &&
            e->as<sast::ConversionExpression>().isImplicit()) {
            e = &e->as<sast::ConversionExpression>().operand();
            continue;
        }
        break;
    }
    SigSpec sig = lower(*e);
    if (sig.width() != 1)
        return std::nullopt;
    return ResetCondition{std::move(sig), activeHigh, nonBinaryActive};
}

void BodyBuilder::lowerSequential(const sast::Statement& body, std::vector<std::pair<Edge, const sast::Expression*>> events,
                                  slang::SourceLocation l) {
    struct AsyncCtrl {
        ResetCondition condition;
        const sast::Statement* branch;
    };
    std::vector<AsyncCtrl> ctrls;

    // Lower event expressions once (continuous context).
    std::vector<std::pair<Edge, SigSpec>> ev;
    for (const auto& [edge, expr] : events)
        ev.emplace_back(edge, lower(*expr));

    // Peel the asynchronous controls: if (rst) ... else if (set) ... else <clocked>
    const sast::Statement* rest = &body;
    bool constantBranch = false; // a constant condition selected the statement (or nothing)
    while (ev.size() > 1) {
        if (!rest && constantBranch)
            return; // if (0) ...: the block assigns nothing
        if (!rest) {
            unsupported("IR-AMBIGUOUS-CLOCK", "edge-sensitive block with several events but no clocked branch", l);
            return;
        }
        const auto& s = unwrap(*rest);
        // if (PARAM) around the reset if (no2usb usb.v: always @(posedge clk or posedge rst)
        // if (IRQ) begin if (rst) ... end): the branch the constant selects
        if (s.kind == sast::StatementKind::Conditional) {
            const auto& c = s.as<sast::ConditionalStatement>();
            if (c.conditions.size() == 1 && !c.conditions[0].pattern) {
                // evaluated, not lowered: no cells for a condition that is not constant
                sast::EvalContext ctx(sym_);
                const auto cv = c.conditions[0].expr->eval(ctx);
                if (cv.isInteger() && !cv.integer().hasUnknown()) {
                    rest = cv.isTrue() ? &c.ifTrue : c.ifFalse;
                    constantBranch = true;
                    continue;
                }
            }
        }
        std::optional<ResetCondition> rc;
        if (s.kind == sast::StatementKind::Conditional) {
            const auto& c = s.as<sast::ConditionalStatement>();
            if (c.conditions.size() == 1 && !c.conditions[0].pattern)
                rc = resetCondition(*c.conditions[0].expr);
        }
        auto match = rc ? std::ranges::find_if(ev, [&](const auto& p) { return p.second == rc->signal; }) : ev.end();
        if (match == ev.end() && rc) {
            const auto& c = s.as<sast::ConditionalStatement>();
            auto predicate = lower(*c.conditions[0].expr);
            match = std::ranges::find_if(ev, [&](const auto& p) { return p.second == predicate; });
            if (match != ev.end())
                *rc = {std::move(predicate), true, std::nullopt};
        }
        if (match == ev.end()) {
            unsupported("IR-AMBIGUOUS-CLOCK",
                        "cannot tell clock from asynchronous control in a block with " + std::to_string(events.size()) +
                            " edge events (expected 'if (reset) ... else ...' testing one of the events)",
                        l);
            return;
        }
        const bool edgeHigh = match->first == Edge::Pos;
        if (edgeHigh != rc->activeHigh)
            warn("IR-RESET-POLARITY", Severity::Warning,
                 "asynchronous control is tested with the opposite polarity of its event edge", l);
        const auto& c = s.as<sast::ConditionalStatement>();
        ctrls.push_back({std::move(*rc), &c.ifTrue});
        ev.erase(match);
        rest = c.ifFalse;
    }

    ClockSpec clock{ev[0].second, ev[0].first};
    if (clock.signal.width() != 1) {
        warn("IR-CLOCK-WIDTH", Severity::Warning, "clock expression is wider than 1 bit; using bit 0", l);
        clock.signal = clock.signal.extract(0, 1);
    }

    ProcState clocked;
    if (rest)
        exec(*rest, clocked);
    std::vector<ProcState> ctrlStates(ctrls.size());
    for (std::size_t k = 0; k < ctrls.size(); ++k)
        exec(*ctrls[k].branch, ctrlStates[k]);

    // Ordered union of written symbols.
    std::vector<const sast::ValueSymbol*> syms;
    std::unordered_set<const sast::ValueSymbol*> seen;
    auto collect = [&](const ProcState& st) {
        for (const auto& [s, m] : st.any)
            if (seen.insert(s).second)
                syms.push_back(s);
    };
    collect(clocked);
    for (const auto& cs : ctrlStates)
        collect(cs);

    auto finalValue = [&](const ProcState& st, const sast::ValueSymbol* s) -> SigSpec {
        if (const auto* v = st.nba.find(s))
            return *v;
        if (const auto* v = st.cur.find(s))
            return *v;
        return defaultValue(*s);
    };
    const auto conditionLevel = [&](const ResetCondition& condition, bool asserted) {
        const auto& signal = condition.signal;
        const bool binaryHigh = condition.activeHigh == asserted;
        if (!condition.nonBinaryActive)
            return binaryHigh ? signal : cell(CellKind::Not, {signal}, 1, l);
        // An exact comparison can make X/Z either active or inactive.
        const bool nonBinaryMatches = *condition.nonBinaryActive == asserted;
        const auto compareBit = SigSpec::constant(binaryHigh != nonBinaryMatches, 1);
        const auto match = cell(CellKind::CaseEq, {signal, compareBit}, 1, l);
        return nonBinaryMatches ? cell(CellKind::Not, {match}, 1, l) : match;
    };

    for (const auto* s : syms) {
        const SigSpec d = finalValue(clocked, s);
        if (loopVars_.contains(s) && d.isFullyConst())
            continue;
        auto net = ownCopy(*s);
        if (!net)
            net = netFor(*s);
        if (!net)
            continue; // automatic local: purely combinational inside the block
        const auto W = body_.net(*net).width;
        if (clocked.nbaWritten.contains(s) && clocked.blockingWritten.contains(s))
            warn("IR-MIXED-ASSIGN", Severity::Warning,
                 "'" + body_.net(*net).name + "' uses both blocking and non-blocking assignments", l);

        BitMask any(W, false);
        auto orMask = [&](const ProcState& st) {
            if (const auto* m = st.any.find(s))
                for (std::size_t i = 0; i < m->size() && i < W; ++i)
                    any[i] = any[i] || (*m)[i];
        };
        orMask(clocked);
        for (const auto& cs : ctrlStates)
            orMask(cs);

        // Split by the branches that can change each bit. An explicit
        // feedback assignment has the same priority effect as an omitted write.
        std::vector<std::uint32_t> signature(W, 0);
        std::vector<SigSpec> resetValues(std::min<std::size_t>(ctrls.size(), 32));
        if (!resetValues.empty()) {
            const auto target = SigSpec::net(*net, W);
            for (std::size_t k = 0; k < resetValues.size(); ++k) {
                if (const auto* written = ctrlStates[k].any.find(s)) {
                    resetValues[k] = finalValue(ctrlStates[k], s).resized(W, false);
                    addAsyncWriteMask(signature, 1U << k, *written, target, resetValues[k]);
                }
            }
        }
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pieces;
        for (const auto& [ro, rw] : runs(any)) {
            std::uint32_t start = ro;
            for (std::uint32_t i = ro + 1; i <= ro + rw; ++i) {
                if (i == ro + rw || signature[i] != signature[start]) {
                    pieces.emplace_back(start, i - start);
                    start = i;
                }
            }
        }

        for (const auto& [o, w] : pieces) {
            Register r;
            r.q = SigSpec::net(*net, w, o);
            r.d = d.resized(W, false).extract(o, w);
            r.clock = clock;
            r.origin = loc(l);
            SigSpec holdPermit;
            for (std::size_t k = 0; k < resetValues.size(); ++k) {
                const auto& condition = ctrls[k].condition;
                if (!(signature[o] & (1U << k))) {
                    const auto permit = conditionLevel(condition, false);
                    holdPermit = holdPermit.empty() ? permit : cell(CellKind::And, {holdPermit, permit}, 1, l);
                    continue;
                }
                SigSpec value = resetValues[k].extract(o, w);
                if (!value.isFullyConst())
                    warn("IR-ASYNC-LOAD", Severity::Warning,
                         "asynchronous control loads a non-constant value into '" + body_.net(*net).name + "'", l);
                const auto qualified = holdPermit.empty() ? SigSpec{} :
                    cell(CellKind::And, {holdPermit, conditionLevel(condition, true)}, 1, l);
                r.asyncResets.push_back({condition.signal, condition.activeHigh, std::move(value),
                                         condition.nonBinaryActive, qualified});
            }
            ed_.extractControls(r, r.origin, r.d == r.q ? SigSpec{} : holdPermit);
            body_.registers.push_back(std::move(r));
        }
    }
}

} // namespace opencdc::frontend::detail
