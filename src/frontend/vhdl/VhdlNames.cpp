// VHDL expressions, part 2: evaluation of names, literals, aggregates,
// attributes, indexing, calls (overload resolution and inlining) and
// assignment targets.

#include "frontend/vhdl/VhdlElab.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <span>
#include <unordered_set>
#include <utility>

namespace opencdc::vhdl {

namespace {

std::uint64_t arrayLength(const Type& t) {
    std::uint64_t n = 1;
    for (const auto& r : t.indexRanges)
        n *= r ? r->length() : 0;
    return n;
}

bool isRangeChoice(const Expr& e) {
    return e.kind == ExprKind::Range || e.kind == ExprKind::Subtype ||
           (e.kind == ExprKind::Attribute && (e.ident.key == "range" || e.ident.key == "reverse_range"));
}

std::optional<IntRange> integerBounds(const SVal& value) {
    if (!value.type || !value.type->isIntegerLike())
        return std::nullopt;
    if (value.known() && value.value->kind == Value::Kind::Int)
        return IntRange{value.value->i, value.value->i, true};
    const auto& type = *value.type;
    if (type.kind != TypeKind::Integer || !type.constrained || type.range.isNull() || value.bits.empty() ||
        std::ranges::any_of(value.bits.chunks(), [](const auto& chunk) {
            return chunk.isConst() && !chunk.constant.isFullyDefined();
        }))
        return std::nullopt;
    return type.range;
}

std::optional<bool> compareIntegerBounds(Op op, const SVal& lhs, const SVal& rhs) {
    if (lhs.known() && rhs.known())
        return std::nullopt; // Ordinary constant evaluation handles this case.
    const auto a = integerBounds(lhs);
    const auto b = integerBounds(rhs);
    if (!a || !b)
        return std::nullopt;
    const auto decided = [](bool alwaysTrue, bool alwaysFalse) -> std::optional<bool> {
        if (alwaysTrue == alwaysFalse)
            return std::nullopt;
        return alwaysTrue;
    };
    const auto amin = a->low(), amax = a->high(), bmin = b->low(), bmax = b->high();
    switch (op) {
        case Op::Lt: return decided(amax < bmin, amin >= bmax);
        case Op::Le: return decided(amax <= bmin, amin > bmax);
        case Op::Gt: return decided(amin > bmax, amax <= bmin);
        case Op::Ge: return decided(amin >= bmax, amax < bmin);
        case Op::Eq:
        case Op::Ne: {
            const bool equal = amin == amax && amin == bmin && bmin == bmax;
            const bool disjoint = amax < bmin || bmax < amin;
            return op == Op::Eq ? decided(equal, disjoint) : decided(disjoint, equal);
        }
        default: return std::nullopt;
    }
}

} // namespace

bool Elaborator::isSliceRange(const Expr& e, Ctx& ctx) {
    if (isRangeChoice(e))
        return true;
    if (e.kind != ExprKind::Simple && e.kind != ExprKind::Selected)
        return false;
    const auto syms = resolveName(e, ctx, true);
    return !syms.empty() && syms.front()->kind == SymKind::Type && syms.front()->type &&
           syms.front()->type->isDiscrete();
}

std::optional<Value> Elaborator::constValue(const Expr& e, Ctx& ctx, const Type* expected) {
    SVal v = eval(e, ctx, expected);
    if (!v.known())
        return std::nullopt;
    return v.value;
}

std::optional<std::int64_t> Elaborator::constInt(const Expr& e, Ctx& ctx, const Type* expected) {
    SVal v = eval(e, ctx, expected);
    if (!v.known() || v.value->kind != Value::Kind::Int)
        return std::nullopt;
    return v.value->i;
}

std::optional<std::size_t> Elaborator::arrayAttributeDimension(const Expr& e, const Type& type, Ctx& ctx) {
    std::int64_t dimension = 1;
    if (!e.args.empty()) {
        const SVal value = eval(*e.args.front().actual, ctx, std_.integer);
        dimension = value.known() && value.type->isIntegerLike() && value.value->kind == Value::Kind::Int
                        ? value.value->i : 0;
    }
    if (dimension < 1 || static_cast<std::uint64_t>(dimension) > type.indexRanges.size()) {
        error("VHDL-ATTRIBUTE", "'" + e.ident.text + " requires a static integer dimension in 1 to " +
                                    std::to_string(type.indexRanges.size()), e.loc);
        return std::nullopt;
    }
    return static_cast<std::size_t>(dimension - 1);
}

// ---------------------------------------------------------------------------
// Element access
// ---------------------------------------------------------------------------

SVal Elaborator::indexValue(const SVal& arr, const std::vector<SVal>& idx, Loc l) {
    const Type& T = *arr.type;
    if (!T.isArray() || idx.size() != T.indexTypes.size()) {
        error("VHDL-INDEX", "'" + T.name + "' cannot be indexed with " + std::to_string(idx.size()) + " index(es)", l);
        return SVal{};
    }
    const Type* et = T.element;
    const auto ew = bitWidth(*et);
    const bool allKnown = std::ranges::all_of(idx, [](const SVal& v) { return v.known(); });
    if (allKnown) {
        std::uint64_t flat = 0;
        for (std::size_t d = 0; d < idx.size(); ++d) {
            if (!T.indexRanges[d]) {
                error("VHDL-INDEX", "index into an unconstrained array", l);
                return SVal{};
            }
            const IntRange& r = *T.indexRanges[d];
            const std::int64_t i = idx[d].value->i;
            if (!r.contains(i)) {
                error("VHDL-INDEX", "index " + std::to_string(i) + " is outside the range " + std::to_string(r.left) +
                                        (r.ascending ? " to " : " downto ") + std::to_string(r.right) + " of '" +
                                        T.name + "'",
                      l);
                return SVal{et, std::nullopt, ir::SigSpec::allX(ew.value_or(1))};
            }
            flat = flat * r.length() + r.positionOf(i);
        }
        if (arr.known())
            return makeConst(et, arr.value->elems.at(flat));
        if (!ew)
            return SVal{et, std::nullopt, {}};
        const auto n = arrayLength(T);
        const auto off = static_cast<std::uint32_t>((n - 1 - flat) * *ew);
        return makeBits(et, bitsOf(arr, l).extract(off, *ew));
    }
    if (idx.size() > 1)
        return indexMultidimensional(arr, idx, l);
    if (idx.empty() || !T.indexRanges[0] || !ew) {
        std::vector<ir::SigSpec> ins{bitsOf(arr, l)};
        for (const auto& i : idx)
            ins.push_back(bitsOf(i, l));
        return opaque(et, std::move(ins), "multi-dimensional indexing with a variable index", l);
    }
    const IntRange& r = *T.indexRanges[0];
    ir::Cell c;
    c.kind = ir::CellKind::DynSelect;
    c.inputs = {bitsOf(arr, l), bitsOf(idx[0], l)};
    c.width = *ew;
    c.elemWidth = *ew;
    c.isSigned = isSignedInteger(*idx[0].type);
    c.rangeLeft = static_cast<std::int32_t>(r.left);
    c.rangeRight = static_cast<std::int32_t>(r.right);
    c.origin = srcLoc(l);
    if (!body || !body->ed) {
        error("VHDL-NOT-STATIC", "index is not static", l);
        return SVal{et, std::nullopt, ir::SigSpec::allX(*ew)};
    }
    return makeBits(et, body->ed->emit(std::move(c)));
}

SVal Elaborator::indexMultidimensional(const SVal& array, const std::vector<SVal>& indices, Loc loc) {
    const Type& type = *array.type;
    const Type* element = type.element;
    const auto elementWidth = bitWidth(*element);
    auto unsupportedRead = [&](const std::string& reason) {
        unsupported("IR-UNSUPPORTED-INDEX", reason, loc);
        std::vector<ir::SigSpec> inputs{bitsOf(array, loc)};
        for (const auto& index : indices) {
            if (index.valid())
                inputs.push_back(bitsOf(index, loc));
        }
        return opaque(element, std::move(inputs), reason, loc);
    };
    if (!elementWidth || *elementWidth == 0)
        return unsupportedRead("multidimensional read has no fixed element layout");
    if (!body || !body->ed) {
        error("VHDL-NOT-STATIC", "index is not static", loc);
        return SVal{element, std::nullopt, ir::SigSpec::allX(*elementWidth)};
    }

    struct DynamicDimension {
        IntRange bounds;
        std::uint32_t length;
        std::uint32_t stride;
        ir::SigSpec selector;
        bool isSigned;
    };
    std::vector<DynamicDimension> dynamic;
    std::uint32_t width = *elementWidth;
    std::uint32_t fixedOffset = 0;
    std::uint32_t blockWidth = 0;
    std::size_t innerDynamicCount = 0;
    for (std::size_t d = indices.size(); d-- > 0;) {
        const auto& bounds = type.indexRanges[d];
        const auto& index = indices[d];
        if (!index.valid())
            return {};
        if (!bounds || bounds->isNull()) {
            error("VHDL-INDEX", "cannot index an unconstrained or empty dimension " + std::to_string(d + 1) +
                                    " of '" + type.name + "'", loc);
            return SVal{element, std::nullopt, ir::SigSpec::allX(*elementWidth)};
        }
        const auto span = static_cast<std::uint64_t>(bounds->high()) - static_cast<std::uint64_t>(bounds->low());
        if (span >= kMaxObjectBits || width > kMaxObjectBits / (span + 1))
            return unsupportedRead("multidimensional read exceeds the supported array width");
        const auto length = static_cast<std::uint32_t>(span + 1);
        if (index.known()) {
            const auto value = index.value->i;
            if (!bounds->contains(value)) {
                error("VHDL-INDEX", "index " + std::to_string(value) + " is outside dimension " +
                                        std::to_string(d + 1) + " of '" + type.name + "'", loc);
                return SVal{element, std::nullopt, ir::SigSpec::allX(*elementWidth)};
            }
            fixedOffset += static_cast<std::uint32_t>(length - 1 - bounds->positionOf(value)) * width;
            if (blockWidth == 0) {
                blockWidth = width;
                innerDynamicCount = dynamic.size();
            }
        }
        else {
            if (!std::in_range<std::int32_t>(bounds->left) || !std::in_range<std::int32_t>(bounds->right) ||
                index.type->baseTag() == TypeTag::StdUlogic)
                return unsupportedRead("multidimensional read cannot represent the selector of dimension " +
                                       std::to_string(d + 1));
            auto selector = bitsOf(index, loc);
            if (selector.empty())
                return unsupportedRead("multidimensional read has no selector bits for dimension " +
                                       std::to_string(d + 1));
            dynamic.push_back({*bounds, length, width, std::move(selector), isSignedInteger(*index.type)});
        }
        width *= length;
    }
    auto data = bitsOf(array, loc);
    if (data.width() != width)
        return unsupportedRead("multidimensional read does not match the available array bits");

    if (blockWidth != 0) {
        // Restrict fixed axes before emitting dynamic selects. The innermost
        // fixed axis defines contiguous blocks, visited from LSB to MSB.
        ir::SigSpec selected;
        auto chunk = data.chunks().begin();
        std::uint32_t chunkStart = 0;
        std::uint32_t blocks = 1;
        for (std::size_t d = innerDynamicCount; d < dynamic.size(); ++d)
            blocks *= dynamic[d].length;
        for (std::uint32_t block = 0; block < blocks; ++block) {
            checkpoint();
            auto remaining = block;
            auto start = fixedOffset;
            for (std::size_t d = innerDynamicCount; d < dynamic.size(); ++d) {
                start += (remaining % dynamic[d].length) * dynamic[d].stride;
                remaining /= dynamic[d].length;
            }
            const auto end = start + blockWidth;
            while (start < end) {
                const auto chunkEnd = chunkStart + chunk->width;
                if (start < chunkEnd) {
                    const auto offset = start - chunkStart;
                    const auto count = std::min(end, chunkEnd) - start;
                    if (chunk->isConst())
                        selected.append({{}, 0, count, chunk->constant.extract(offset, count)});
                    else
                        selected.append({chunk->net, chunk->offset + offset, count, {}});
                    start += count;
                }
                if (start >= chunkEnd) {
                    chunkStart = chunkEnd;
                    ++chunk;
                }
            }
        }
        data = std::move(selected);
    }
    for (auto dimension = dynamic.rbegin(); dimension != dynamic.rend(); ++dimension) {
        ir::Cell select;
        select.kind = ir::CellKind::DynSelect;
        select.width = data.width() / dimension->length;
        select.elemWidth = select.width;
        select.inputs = {std::move(data), std::move(dimension->selector)};
        select.isSigned = dimension->isSigned;
        select.rangeLeft = static_cast<std::int32_t>(dimension->bounds.left);
        select.rangeRight = static_cast<std::int32_t>(dimension->bounds.right);
        select.origin = srcLoc(loc);
        data = body->ed->emit(std::move(select));
    }
    return makeBits(element, data);
}

SVal Elaborator::sliceValue(const SVal& arr, const IntRange& r, Loc l) {
    const Type& T = *arr.type;
    if (!T.isArray() || T.indexTypes.size() != 1 || !T.indexRanges[0]) {
        error("VHDL-SLICE", "'" + T.name + "' cannot be sliced", l);
        return SVal{};
    }
    const IntRange& ar = *T.indexRanges[0];
    const Type* st = types.constrainedArray(&T, {r});
    if (r.isNull())
        return makeConst(st, Value::composite({}));
    if (r.ascending != ar.ascending) {
        error("VHDL-SLICE", "slice direction differs from the direction of '" + T.name + "'", l);
        return SVal{};
    }
    if (!ar.contains(r.left) || !ar.contains(r.right)) {
        error("VHDL-SLICE", "slice " + std::to_string(r.left) + (r.ascending ? " to " : " downto ") +
                                std::to_string(r.right) + " is outside the range of '" + T.name + "'",
              l);
        return SVal{st, std::nullopt, ir::SigSpec::allX(bitWidth(*st).value_or(1))};
    }
    const std::uint64_t p0 = ar.positionOf(r.left);
    const std::uint64_t p1 = ar.positionOf(r.right);
    if (arr.known())
        return makeConst(st, Value::composite(std::vector<Value>(arr.value->elems.begin() + static_cast<std::ptrdiff_t>(p0),
                                                                arr.value->elems.begin() + static_cast<std::ptrdiff_t>(p1) + 1)));
    const auto ew = bitWidth(*T.element).value_or(1);
    const auto n = ar.length();
    const auto off = static_cast<std::uint32_t>((n - 1 - p1) * ew);
    const auto w = static_cast<std::uint32_t>((p1 - p0 + 1) * ew);
    return makeBits(st, bitsOf(arr, l).extract(off, w));
}

namespace {

bool sameExpr(const Expr* a, const Expr* b) {
    if (!a || !b)
        return a == b;
    if (a->kind != b->kind || a->ident.key != b->ident.key || a->op != b->op || a->text != b->text ||
        a->ival != b->ival || a->rval != b->rval || a->args.size() != b->args.size() ||
        a->elements.size() != b->elements.size() || a->subtype || b->subtype)
        return false;
    if (!sameExpr(a->prefix.get(), b->prefix.get()) || !sameExpr(a->lhs.get(), b->lhs.get()) ||
        !sameExpr(a->rhs.get(), b->rhs.get()))
        return false;
    for (std::size_t k = 0; k < a->args.size(); ++k)
        if (!sameExpr(a->args[k].formal.get(), b->args[k].formal.get()) ||
            !sameExpr(a->args[k].actual.get(), b->args[k].actual.get()))
            return false;
    return a->elements.empty();
}

} // namespace

std::optional<std::int64_t> Elaborator::sliceSpan(const Expr& range, Ctx& ctx) {
    if (range.kind != ExprKind::Range)
        return std::nullopt;
    // e = k * base + c with k, c static (base null: e itself is static)
    struct Linear {
        const Expr* base = nullptr;
        std::int64_t k = 0;
        std::int64_t c = 0;
    };
    std::function<Linear(const Expr&)> linear = [&](const Expr& e) -> Linear {
        if (e.kind == ExprKind::Integer)
            return Linear{nullptr, 0, e.ival};
        if (e.kind == ExprKind::Binary && (e.op == Op::Add || e.op == Op::Sub || e.op == Op::Mul)) {
            const Linear a = linear(*e.lhs);
            const Linear b = linear(*e.rhs);
            if (e.op == Op::Mul) {
                if (!a.base)
                    return Linear{b.base, a.c * b.k, a.c * b.c};
                if (!b.base)
                    return Linear{a.base, a.k * b.c, a.c * b.c};
                return Linear{&e, 1, 0};
            }
            const std::int64_t sign = e.op == Op::Add ? 1 : -1;
            if (!a.base || !b.base || sameExpr(a.base, b.base))
                return Linear{a.base ? a.base : b.base, a.k + sign * b.k, a.c + sign * b.c};
            return Linear{&e, 1, 0};
        }
        if (auto v = constInt(e, ctx))
            return Linear{nullptr, 0, *v};
        return Linear{&e, 1, 0};
    };
    const Linear lf = linear(*range.lhs);
    const Linear rt = linear(*range.rhs);
    if (!lf.base || !rt.base || !sameExpr(lf.base, rt.base) || lf.k != rt.k)
        return std::nullopt;
    return range.dir == RangeDir::To ? rt.c - lf.c : lf.c - rt.c;
}

std::optional<SVal> Elaborator::dynamicSlice(const SVal& arr, const Expr& range, Ctx& ctx, Loc l) {
    if (range.kind != ExprKind::Range || !body || !body->ed)
        return std::nullopt;
    const Type& T = *arr.type;
    if (!T.isArray() || T.indexTypes.size() != 1 || !T.indexRanges[0])
        return std::nullopt;
    const auto spanOpt = sliceSpan(range, ctx);
    if (!spanOpt)
        return std::nullopt;
    const std::int64_t span = *spanOpt;
    const bool ascending = range.dir == RangeDir::To;
    const IntRange& ar = *T.indexRanges[0];
    if (span < 0 || ascending != ar.ascending || static_cast<std::uint64_t>(span) >= ar.length())
        return std::nullopt;
    const auto ew = bitWidth(*T.element);
    if (!ew)
        return std::nullopt;
    const Type* it = T.indexTypes.front();
    const SVal right = convert(eval(*range.rhs, ctx, it), it, ctx, l);
    const auto n = static_cast<std::uint64_t>(span) + 1;
    // the subtype keeps the array's own bounds shifted to the slice length
    const IntRange sr = ar.ascending ? IntRange{ar.left, ar.left + static_cast<std::int64_t>(n) - 1, true}
                                     : IntRange{ar.right + static_cast<std::int64_t>(n) - 1, ar.right, false};
    const Type* st = types.constrainedArray(&T, {sr});
    ir::Cell c;
    c.kind = ir::CellKind::DynSelect;
    c.inputs = {bitsOf(arr, l), bitsOf(right, l)}; // the right bound is the element at the lowest bit offset
    c.width = static_cast<std::uint32_t>(n * *ew);
    c.elemWidth = *ew;
    c.isSigned = isSignedInteger(*right.type);
    c.rangeLeft = static_cast<std::int32_t>(ar.left);
    c.rangeRight = static_cast<std::int32_t>(ar.right);
    c.origin = srcLoc(l);
    return makeBits(st, body->ed->emit(std::move(c)));
}

SVal Elaborator::fieldValue(const SVal& rec, std::size_t field, Loc l) {
    const Type& T = *rec.type;
    const Type* ft = T.fields[field].type;
    if (rec.known())
        return makeConst(ft, rec.value->elems.at(field));
    std::uint32_t off = 0;
    for (std::size_t k = field + 1; k < T.fields.size(); ++k)
        off += bitWidth(*T.fields[k].type).value_or(0);
    return makeBits(ft, bitsOf(rec, l).extract(off, bitWidth(*ft).value_or(0)));
}

// ---------------------------------------------------------------------------
// Literals and aggregates
// ---------------------------------------------------------------------------

SVal Elaborator::evalStringLiteral(const std::string& text, const Type* expected, Loc l) {
    const Type* T = expected && expected->isArray() && expected->indexTypes.size() == 1 ? expected : std_.string;
    const Type& E = T->element->baseType();
    if (E.kind != TypeKind::Enum || !E.enumInfo) {
        error("VHDL-TYPE", "string literal for non-character array type '" + T->name + "'", l);
        return SVal{};
    }
    std::vector<Value> elems;
    elems.reserve(text.size());
    for (const char c : text) {
        const std::string key = std::string("'") + c + "'";
        const auto& keys = E.enumInfo->keys;
        auto it = std::ranges::find(keys, key);
        if (it == keys.end()) {
            error("VHDL-TYPE", "character '" + std::string(1, c) + "' is not a literal of '" + E.name + "'", l);
            return SVal{};
        }
        elems.push_back(Value::integer(it - keys.begin()));
    }
    const auto n = static_cast<std::int64_t>(elems.size());
    const Type* rt = T;
    if (T->indexRanges[0]) {
        if (static_cast<std::uint64_t>(n) != T->indexRanges[0]->length()) {
            error("VHDL-LENGTH", "string literal has " + std::to_string(n) + " element(s), '" + T->name + "' has " +
                                     std::to_string(T->indexRanges[0]->length()),
                  l);
            return SVal{T, std::nullopt, ir::SigSpec::allX(bitWidth(*T).value_or(1))};
        }
    }
    else {
        const Type* it = T->indexTypes[0];
        const std::int64_t left = it->constrained ? it->range.left : 0;
        const bool asc = it->constrained ? it->range.ascending : true;
        rt = types.constrainedArray(T, {asc ? IntRange{left, left + n - 1, true} : IntRange{left, left - n + 1, false}});
    }
    return makeConst(rt, Value::composite(std::move(elems)));
}

SVal Elaborator::evalAggregate(const Expr& e, Ctx& ctx, const Type* expected) {
    if (!expected || !expected->isComposite()) {
        error("VHDL-AGGREGATE", "the type of this aggregate cannot be determined from its context", e.loc);
        return SVal{};
    }
    const Type& T = *expected;
    std::span<const ElementAssoc> elements = e.elements;
    const Expr* othersValue = nullptr;
    const Expr* othersChoice = nullptr;
    for (const auto& association : elements)
        for (const auto& choice : association.choices) {
            if (choice->kind != ExprKind::Others)
                continue;
            if (&association != &elements.back() || association.choices.size() != 1) {
                error("VHDL-AGGREGATE", "'others' must be the only choice of the final aggregate association",
                      choice->loc);
                return {};
            }
            othersValue = association.value.get();
            othersChoice = choice.get();
        }
    if (othersChoice)
        elements = elements.first(elements.size() - 1);

    if (T.kind == TypeKind::Record) {
        std::vector<SVal> vals(T.fields.size());
        std::vector<std::optional<Loc>> assigned(T.fields.size());
        auto assignField = [&](std::size_t field, const Expr& value, Loc location) {
            if (assigned[field]) {
                error("VHDL-AGGREGATE", "record field '" + T.fields[field].display +
                                           "' is associated more than once", location,
                      {"first association at " + toString(srcLoc(*assigned[field]))});
                return false;
            }
            assigned[field] = location;
            vals[field] = eval(value, ctx, T.fields[field].type);
            return true;
        };
        std::size_t pos = 0;
        bool named = false;
        for (const auto& el : elements) {
            if (el.choices.empty()) {
                if (named) {
                    error("VHDL-AGGREGATE", "a positional record aggregate association follows a named association",
                          el.loc);
                    return {};
                }
                if (pos >= T.fields.size()) {
                    error("VHDL-AGGREGATE", "too many elements for record '" + T.name + "'", el.loc);
                    return {};
                }
                if (!assignField(pos++, *el.value, el.loc))
                    return {};
                continue;
            }
            named = true;
            const Type* fieldType = nullptr;
            for (const auto& ch : el.choices) {
                if (ch->kind != ExprKind::Simple) {
                    error("VHDL-AGGREGATE", "record aggregate choices must be field names", ch->loc);
                    return {};
                }
                auto it = std::ranges::find(T.fields, ch->ident.key, &FieldInfo::key);
                if (it == T.fields.end()) {
                    error("VHDL-AGGREGATE", "'" + T.name + "' has no field '" + ch->ident.text + "'", ch->loc);
                    return {};
                }
                if (fieldType && fieldType != &it->type->baseType()) {
                    error("VHDL-AGGREGATE", "fields in one record aggregate association must have the same type",
                          ch->loc);
                    return {};
                }
                fieldType = &it->type->baseType();
                if (!assignField(static_cast<std::size_t>(it - T.fields.begin()), *el.value, ch->loc))
                    return {};
            }
        }
        if (othersChoice) {
            const Type* fieldType = nullptr;
            for (std::size_t k = 0; k < T.fields.size(); ++k) {
                if (assigned[k])
                    continue;
                const auto* type = &T.fields[k].type->baseType();
                if (fieldType && fieldType != type) {
                    error("VHDL-AGGREGATE", "fields selected by 'others' must have the same type", othersChoice->loc);
                    return {};
                }
                fieldType = type;
                assignField(k, *othersValue, othersChoice->loc);
            }
            if (!fieldType) {
                error("VHDL-AGGREGATE", "'others' must select at least one record field", othersChoice->loc);
                return {};
            }
        }
        bool known = true;
        for (std::size_t k = 0; k < vals.size(); ++k) {
            if (!vals[k].valid()) {
                error("VHDL-AGGREGATE", "field '" + T.fields[k].display + "' of '" + T.name + "' is not given", e.loc);
                return SVal{};
            }
            vals[k] = convert(vals[k], T.fields[k].type, ctx, e.loc);
            known = known && vals[k].known();
        }
        if (known) {
            std::vector<Value> v;
            for (auto& x : vals)
                v.push_back(*x.value);
            return makeConst(&T, Value::composite(std::move(v)));
        }
        ir::SigSpec bits;
        for (std::size_t k = vals.size(); k-- > 0;)
            bits.append(bitsOf(vals[k], e.loc)); // last field at the LSB end
        return makeBits(&T, bits);
    }

    // arrays
    const std::size_t dims = T.indexTypes.size();
    const Type* elemT = T.element;
    if (dims > 1) {
        // array of the remaining dimensions
        Type sub = T;
        sub.base = nullptr;
        sub.isSubtype = false;
        sub.indexTypes.erase(sub.indexTypes.begin());
        sub.indexRanges.erase(sub.indexRanges.begin());
        sub.name = T.name + "(row)";
        elemT = types.make(std::move(sub));
    }
    const Type* indexType = T.indexTypes[0];
    struct ArrayChoice {
        IntRange range;
        const Expr* expression;
        Loc location;
        bool isRange;
    };
    std::vector<ArrayChoice> named;
    std::vector<SVal> positional;
    bool anyNamed = false;
    const bool soleChoice = e.elements.size() == 1 && e.elements.front().choices.size() == 1;
    for (const auto& el : elements) {
        if (el.choices.empty()) {
            // VHDL-2008: an element may be an array of the aggregate's type
            TypeSet ts = typesOf(*el.value, ctx);
            if (dims == 1 && !ts.accepts(*elemT) && ts.accepts(T) && !ts.anyAggregate) {
                SVal piece = eval(*el.value, ctx, &T.baseType());
                if (piece.valid() && piece.type->isArray() && piece.type->indexRanges[0]) {
                    const auto n = arrayLength(*piece.type);
                    if (n > kMaxObjectBits || positional.size() > kMaxObjectBits - n) {
                        error("VHDL-TOO-WIDE", "aggregate exceeds the supported element count", el.loc);
                        return {};
                    }
                    for (std::uint64_t k = 0; k < n; ++k) {
                        SVal ix = makeConst(piece.type->indexTypes[0],
                                            Value::integer(piece.type->indexRanges[0]->indexAt(k)));
                        positional.push_back(indexValue(piece, {ix}, el.loc));
                    }
                }
                continue;
            }
            if (positional.size() == kMaxObjectBits) {
                error("VHDL-TOO-WIDE", "aggregate exceeds the supported element count", el.loc);
                return {};
            }
            positional.push_back(eval(*el.value, ctx, elemT));
            continue;
        }
        for (const auto& ch : el.choices) {
            anyNamed = true;
            std::optional<IntRange> range;
            if (isRangeChoice(*ch)) {
                range = discreteRange(*ch, ctx);
                if (!range)
                    continue;
            }
            else if (ch->kind == ExprKind::Simple || ch->kind == ExprKind::Selected) {
                // A discrete subtype name is also a range choice.
                auto syms = resolveName(*ch, ctx, true);
                if (!syms.empty() && syms.front()->kind == SymKind::Type && syms.front()->type->isDiscrete())
                    range = syms.front()->type->range;
            }
            if (range) {
                if (range->isNull() && !soleChoice) {
                    error("VHDL-AGGREGATE", "a null range must be the sole choice in an array aggregate", ch->loc);
                    return {};
                }
                named.push_back({*range, el.value.get(), ch->loc, true});
            }
            else {
                auto i = constInt(*ch, ctx, indexType);
                if (!i) {
                    error("VHDL-AGGREGATE", "aggregate choice is not static", ch->loc);
                    continue;
                }
                named.push_back({IntRange{*i, *i, true}, el.value.get(), ch->loc, false});
            }
        }
    }
    if (anyNamed && !positional.empty()) {
        error("VHDL-AGGREGATE", "aggregate mixes positional and named associations", e.loc);
        return SVal{};
    }
    // bounds
    IntRange r;
    const bool nullChoice = named.size() == 1 && named.front().range.isNull();
    if (T.indexRanges[0]) {
        r = *T.indexRanges[0];
        if (nullChoice && !r.isNull()) {
            error("VHDL-LENGTH", "null aggregate cannot fill a nonempty array", named.front().location);
            return {};
        }
    }
    else if (othersValue) {
        error("VHDL-AGGREGATE", "'others' in an aggregate of unconstrained type '" + T.name + "' needs a constrained context",
              e.loc);
        return SVal{};
    }
    else if (!anyNamed) {
        const std::int64_t left = indexType->constrained ? indexType->range.left : 0;
        const bool asc = indexType->constrained ? indexType->range.ascending : true;
        const auto n = static_cast<std::int64_t>(positional.size());
        r = asc ? IntRange{left, left + n - 1, true} : IntRange{left, left - n + 1, false};
    }
    else if (named.empty()) {
        error("VHDL-AGGREGATE", "cannot determine the bounds of an unconstrained aggregate with no resolved indices",
              e.loc);
        return SVal{};
    }
    else if (nullChoice) {
        r = named.front().range;
    }
    else {
        std::int64_t lo = named.front().range.low();
        std::int64_t hi = named.front().range.high();
        for (const auto& choice : named) {
            lo = std::min(lo, choice.range.low());
            hi = std::max(hi, choice.range.high());
        }
        const bool asc = indexType->constrained ? indexType->range.ascending : true;
        r = asc ? IntRange{lo, hi, true} : IntRange{hi, lo, false};
    }
    // Subtract in unsigned arithmetic so extreme, individually valid bounds
    // cannot overflow before the size limit is checked.
    if (!r.isNull() && static_cast<std::uint64_t>(r.high()) - static_cast<std::uint64_t>(r.low()) >= kMaxObjectBits) {
        error("VHDL-TOO-WIDE", "aggregate of more than " + std::to_string(kMaxObjectBits) + " elements",
              e.loc);
        return SVal{};
    }
    const std::uint64_t n = r.length();
    std::vector<SVal> slots(n);
    std::vector<Loc> rowLocations(dims > 1 ? n : 0, e.loc);
    std::vector<const Loc*> assigned(anyNamed ? n : 0, nullptr);
    if (!anyNamed) {
        if (positional.size() > n || (positional.size() < n && !othersValue)) {
            error("VHDL-LENGTH", "aggregate has " + std::to_string(positional.size()) + " element(s), '" + T.name +
                                     "' needs " + std::to_string(n),
                  e.loc);
            return SVal{};
        }
        for (std::size_t k = 0; k < positional.size(); ++k) {
            slots[k] = std::move(positional[k]);
            if (dims > 1)
                rowLocations[k] = elements[k].loc;
        }
    }
    else {
        for (const auto& choice : named) {
            if (choice.range.isNull())
                continue;
            for (const auto bound : {choice.range.left, choice.range.right})
                if (!r.contains(bound)) {
                    error("VHDL-AGGREGATE", "aggregate index " + std::to_string(bound) + " is outside the range of '" +
                                                T.name + "'", choice.location);
                    return {};
                }
            const auto count = choice.range.length();
            // With a range choice, a value of the aggregate's type supplies
            // its elements in range order instead of broadcasting one value.
            TypeSet ts;
            if (dims == 1 && choice.isRange)
                ts = typesOf(*choice.expression, ctx);
            const bool spread = dims == 1 && choice.isRange && !ts.accepts(*elemT) &&
                                ts.accepts(T) && !ts.anyAggregate;
            const auto* valueType = spread ? types.constrainedArray(&T, {choice.range}) : elemT;
            auto value = eval(*choice.expression, ctx, valueType);
            if (spread) {
                if (!value.valid() || !value.type->isArray() || !value.type->indexRanges[0])
                    return {};
                if (arrayLength(*value.type) != count) {
                    error("VHDL-LENGTH", "aggregate element has " + std::to_string(arrayLength(*value.type)) +
                                             " element(s), its choice " + std::to_string(count), choice.location);
                    return {};
                }
            }
            for (std::uint64_t k = 0; k < count; ++k) {
                const auto index = choice.range.indexAt(k);
                const auto slot = r.positionOf(index);
                if (assigned[slot]) {
                    error("VHDL-AGGREGATE", "array index " + std::to_string(index) + " is associated more than once",
                          choice.location, {"first association at " + toString(srcLoc(*assigned[slot]))});
                    return {};
                }
                assigned[slot] = &choice.location;
                if (dims > 1)
                    rowLocations[slot] = choice.location;
                if (spread) {
                    const auto ix = makeConst(value.type->indexTypes[0],
                                              Value::integer(value.type->indexRanges[0]->indexAt(k)));
                    slots[slot] = indexValue(value, {ix}, choice.location);
                }
                else {
                    slots[slot] = value;
                }
            }
        }
    }
    if (othersValue) {
        SVal ov;
        for (std::size_t k = 0; k < slots.size(); ++k) {
            if (anyNamed ? assigned[k] != nullptr : k < positional.size())
                continue;
            if (!ov.valid())
                ov = eval(*othersValue, ctx, elemT);
            slots[k] = ov;
            if (dims > 1)
                rowLocations[k] = othersChoice->loc;
        }
    }
    if (dims > 1)
        return assembleArrayRows(T, *elemT, r, slots, rowLocations, e.loc);

    const Type* rt = T.indexRanges[0] ? &T : types.constrainedArray(&T, {r});
    bool known = true;
    const Type* actualElem = nullptr;
    for (auto& s : slots) {
        if (!s.valid()) {
            error("VHDL-AGGREGATE", "aggregate does not give a value for every element of '" + T.name + "'", e.loc);
            return SVal{};
        }
        if (elemT->isFullyConstrained() || !s.type)
            s = convert(s, elemT, ctx, e.loc);
        else if (!actualElem)
            actualElem = s.type;
        known = known && s.known();
    }
    if (actualElem && !rt->element->isFullyConstrained()) {
        Type copy = *rt;
        copy.element = actualElem;
        rt = types.make(std::move(copy));
    }
    if (known) {
        std::vector<Value> v;
        v.reserve(slots.size());
        for (auto& s : slots)
            v.push_back(*s.value);
        return makeConst(rt, Value::composite(std::move(v)));
    }
    ir::SigSpec bits;
    for (std::size_t k = slots.size(); k-- > 0;)
        bits.append(bitsOf(slots[k], e.loc));
    return makeBits(rt, bits);
}

SVal Elaborator::assembleArrayRows(const Type& expected, const Type& declaredRow, IntRange outer,
                                  const std::vector<SVal>& rows, const std::vector<Loc>& locations, Loc loc) {
    for (std::size_t k = 0; k < rows.size(); ++k)
        if (!rows[k].valid()) {
            error("VHDL-AGGREGATE", "multidimensional aggregate needs a value for every subaggregate", locations[k]);
            return {};
        }

    const Type& first = rows.empty() ? declaredRow : *rows.front().type;
    const Loc firstLocation = rows.empty() ? loc : locations.front();
    if (!first.isArray() || first.indexRanges.size() != declaredRow.indexRanges.size() ||
        !first.isFullyConstrained()) {
        error("VHDL-AGGREGATE", "cannot determine the inner bounds of multidimensional aggregate '" +
                                   expected.name + "'", firstLocation);
        return {};
    }
    const auto elemWidth = bitWidth(*first.element);
    for (std::size_t k = 0; k < rows.size(); ++k) {
        const Type& row = *rows[k].type;
        if (row.indexRanges != first.indexRanges) {
            error("VHDL-AGGREGATE", "subaggregate bounds differ within multidimensional array '" + expected.name + "'",
                  locations[k], {"first subaggregate at " + toString(srcLoc(firstLocation))});
            return {};
        }
        if (!row.isArray() || &row.element->baseType() != &expected.element->baseType() ||
            bitWidth(*row.element) != elemWidth) {
            error("VHDL-AGGREGATE", "incompatible subaggregate element type for '" + expected.name + "'", locations[k]);
            return {};
        }
    }

    std::vector<IntRange> ranges{outer};
    for (std::size_t d = 0; d < first.indexRanges.size(); ++d) {
        const auto& actual = *first.indexRanges[d];
        const auto& constraint = expected.indexRanges[d + 1];
        if (constraint && constraint->length() != actual.length()) {
            error("VHDL-LENGTH", "subaggregate length does not match dimension " + std::to_string(d + 2) +
                                     " of '" + expected.name + "'", firstLocation);
            return {};
        }
        ranges.push_back(constraint.value_or(actual));
    }
    const bool empty = std::ranges::any_of(ranges, &IntRange::isNull);
    std::uint64_t count = empty ? 0 : 1;
    if (!empty)
        for (const auto& range : ranges) {
            const auto span = static_cast<std::uint64_t>(range.high()) - static_cast<std::uint64_t>(range.low());
            if (span >= kMaxObjectBits || count > kMaxObjectBits / (span + 1)) {
                error("VHDL-TOO-WIDE", "multidimensional aggregate exceeds the supported element count", loc);
                return {};
            }
            count *= span + 1;
        }
    if (!elemWidth || (count && *elemWidth > kMaxObjectBits / count)) {
        error("VHDL-TOO-WIDE", "multidimensional aggregate has no supported bit layout", loc);
        return {};
    }
    const Type* result = types.constrainedArray(&expected, std::move(ranges));
    if (!result->element->isFullyConstrained()) {
        Type resolved = *result;
        resolved.element = first.element;
        result = types.make(std::move(resolved));
    }
    if (std::ranges::all_of(rows, [](const SVal& row) { return row.known(); })) {
        std::vector<Value> flat;
        flat.reserve(count);
        for (const auto& row : rows)
            flat.insert(flat.end(), row.value->elems.begin(), row.value->elems.end());
        return makeConst(result, Value::composite(std::move(flat)));
    }
    ir::SigSpec bits;
    for (auto row = rows.rbegin(); row != rows.rend(); ++row)
        bits.append(bitsOf(*row, loc));
    return makeBits(result, bits);
}

// ---------------------------------------------------------------------------
// Attributes
// ---------------------------------------------------------------------------

SVal Elaborator::evalAttribute(const Expr& e, Ctx& ctx, const Type* expected) {
    const std::string& a = e.ident.key;
    const Expr& pre = *e.prefix;
    // type-mark prefix?
    const Type* markType = nullptr;
    std::vector<Symbol*> preSyms;
    if (pre.kind == ExprKind::Simple || pre.kind == ExprKind::Selected) {
        preSyms = resolveName(pre, ctx, true);
        if (!preSyms.empty() && preSyms.front()->kind == SymKind::Type)
            markType = preSyms.front()->type;
    }
    else if (pre.kind == ExprKind::Attribute && (pre.ident.key == "base" || pre.ident.key == "subtype" ||
                                                 pre.ident.key == "element")) {
        markType = typeMark(pre, ctx);
    }
    auto prefixType = [&]() -> const Type* {
        if (markType)
            return markType;
        if (!preSyms.empty()) {
            Symbol* s = preSyms.front();
            if ((s->kind == SymKind::Constant || s->kind == SymKind::Signal || s->kind == SymKind::Variable) && s->type &&
                s->type->isFullyConstrained())
                return s->type;
            if (s->kind == SymKind::Constant && s->value.valid())
                return s->value.type;
        }
        // evaluate the prefix for its (constrained) type
        Ctx c2 = ctx;
        SVal v = eval(pre, c2, nullptr);
        return v.type;
    };
    if (a == "length" || a == "high" || a == "low" || a == "left" || a == "right" || a == "ascending" ||
        a == "range" || a == "reverse_range") {
        const Type* T = prefixType();
        if (!T)
            return SVal{};
        if (T->isArray()) {
            const auto d = arrayAttributeDimension(e, *T, ctx);
            if (!d)
                return SVal{};
            if (!T->indexRanges[*d]) {
                error("VHDL-ATTRIBUTE", "'" + e.ident.text + " of an unconstrained array", e.loc);
                return SVal{};
            }
            const IntRange& r = *T->indexRanges[*d];
            const Type* it = T->indexTypes[*d];
            if (a == "length")
                return makeConst(std_.univInt, Value::integer(static_cast<std::int64_t>(r.length())));
            if (a == "ascending")
                return makeConst(std_.boolean, Value::integer(r.ascending ? 1 : 0));
            const std::int64_t v = a == "high" ? r.high() : a == "low" ? r.low() : a == "left" ? r.left : r.right;
            return makeConst(it->isIntegerLike() ? std_.univInt : it, Value::integer(v));
        }
        if (T->isScalar()) {
            if (!e.args.empty()) {
                error("VHDL-ATTRIBUTE", "'" + e.ident.text + " of a scalar has no dimension parameter", e.loc);
                return SVal{};
            }
            if (T->isRealLike()) {
                const RealRange& r = T->rrange;
                const double v = a == "high"   ? std::max(r.left, r.right)
                                 : a == "low"  ? std::min(r.left, r.right)
                                 : a == "left" ? r.left
                                               : r.right;
                return makeConst(T, Value::real(v));
            }
            const IntRange& r = T->range;
            if (a == "ascending")
                return makeConst(std_.boolean, Value::integer(r.ascending ? 1 : 0));
            if (a == "length")
                return makeConst(std_.univInt, Value::integer(static_cast<std::int64_t>(r.length())));
            const std::int64_t v = a == "high" ? r.high() : a == "low" ? r.low() : a == "left" ? r.left : r.right;
            return makeConst(T, Value::integer(v));
        }
        error("VHDL-ATTRIBUTE", "'" + e.ident.text + " is not defined for '" + T->name + "'", e.loc);
        return SVal{};
    }
    if (a == "pos") {
        const Type* T = markType;
        if (!T || e.args.empty())
            return SVal{};
        SVal v = eval(*e.args.front().actual, ctx, T);
        if (v.known())
            return makeConst(std_.univInt, Value::integer(v.value->i));
        return makeBits(std_.integer, bitsOf(v, e.loc).resized(32, isSignedInteger(*T)));
    }
    if (a == "val" || a == "succ" || a == "pred" || a == "leftof" || a == "rightof") {
        const Type* T = markType;
        if (!T || e.args.empty())
            return SVal{};
        SVal v = eval(*e.args.front().actual, ctx, a == "val" ? std_.integer : T);
        if (!v.known()) {
            if (a == "val")
                return makeBits(T, bitsOf(v, e.loc).resized(bitWidth(*T).value_or(1), false));
            return opaque(T, {bitsOf(v, e.loc)}, "'" + e.ident.text, e.loc);
        }
        std::int64_t i = v.value->i;
        const bool asc = T->range.ascending;
        if (a == "succ")
            ++i;
        else if (a == "pred")
            --i;
        else if (a == "rightof")
            i += asc ? 1 : -1;
        else if (a == "leftof")
            i -= asc ? 1 : -1;
        return makeConst(T, Value::integer(i));
    }
    if (a == "image" || a == "simple_name" || a == "path_name" || a == "instance_name" || a == "value")
        return SVal{a == "value" ? markType : std_.string, std::nullopt, {}};
    if (a == "event" || a == "stable" || a == "last_value" || a == "delayed" || a == "active" || a == "quiet" ||
        a == "last_event" || a == "last_active" || a == "transaction" || a == "driving" || a == "driving_value") {
        SVal v = eval(pre, ctx, nullptr);
        unsupported("IR-UNSUPPORTED-ATTRIBUTE",
                    "signal attribute '" + e.ident.text + " outside a recognized clock condition", e.loc);
        const Type* rt = (a == "last_value" || a == "delayed" || a == "driving_value") ? v.type : std_.boolean;
        return opaque(rt, {bitsOf(v, e.loc)}, "'" + e.ident.text, e.loc);
    }
    // user-defined attribute of a named entity
    for (Symbol* s : preSyms)
        for (const auto& [name, val] : s->attributes)
            if (name == a)
                return val;
    (void)expected;
    error("VHDL-ATTRIBUTE", "attribute '" + e.ident.text + "' is not defined for this prefix", e.loc);
    return SVal{};
}

// ---------------------------------------------------------------------------
// Calls
// ---------------------------------------------------------------------------

bool Elaborator::mapArgs(Symbol& sub, const std::vector<Assoc>& args, std::vector<const Expr*>& perFormal) {
    if (sub.builtin == Builtin::Ignored && sub.params.empty()) {
        // textio / simulation routines are declared without a profile: any
        // arguments are accepted and not evaluated
        perFormal.clear();
        return true;
    }
    resolveParams(sub);
    perFormal.assign(sub.params.size(), nullptr);
    std::vector<bool> given(sub.params.size(), false);
    std::size_t pos = 0;
    bool namedSeen = false;
    for (const auto& a : args) {
        if (!a.formal) {
            if (namedSeen || pos >= sub.params.size())
                return false;
            perFormal[pos] = a.actual.get();
            given[pos] = true;
            ++pos;
            continue;
        }
        namedSeen = true;
        if (a.formal->kind != ExprKind::Simple)
            return false; // partial / converted formals: not supported for subprograms
        std::size_t k = 0;
        for (; k < sub.params.size(); ++k)
            if (sub.params[k].key == a.formal->ident.key)
                break;
        if (k == sub.params.size() || given[k])
            return false;
        perFormal[k] = a.actual.get();
        given[k] = true;
    }
    for (std::size_t k = 0; k < sub.params.size(); ++k) {
        if (perFormal[k] && perFormal[k]->kind == ExprKind::Open)
            perFormal[k] = nullptr;
        if (!perFormal[k] && !sub.params[k].defaultExpr && sub.params[k].mode == Mode::In)
            return false;
    }
    return true;
}

Symbol* Elaborator::chooseSubprogram(const std::vector<Symbol*>& syms, const std::vector<Assoc>& args,
                                     const Type* expected, bool functions, Ctx& ctx, Loc l, bool quiet) {
    std::vector<TypeSet> argSets;
    argSets.reserve(args.size());
    for (const auto& a : args)
        argSets.push_back(a.actual && a.actual->kind != ExprKind::Open ? typesOf(*a.actual, ctx) : TypeSet{});
    struct Fit {
        Symbol* sym;
        int score;
    };
    std::vector<Fit> fits;
    for (Symbol* s : syms) {
        if (s->kind != SymKind::Subprogram || s->isFunction != functions || s->implicitOp)
            continue;
        std::vector<const Expr*> map;
        if (!mapArgs(*s, args, map))
            continue;
        bool ok = true;
        int score = 0;
        for (std::size_t k = 0; k < map.size() && ok; ++k) {
            if (!map[k])
                continue;
            // find the actual's TypeSet
            std::size_t ai = 0;
            for (; ai < args.size(); ++ai)
                if (args[ai].actual.get() == map[k])
                    break;
            const TypeSet& ts = argSets[ai];
            if (!s->params[k].type) {
                ok = false;
                break;
            }
            if (ts.empty()) {
                // names we cannot type (e.g. unknown); accept but do not score
                continue;
            }
            ok = ts.accepts(*s->params[k].type);
            for (const Type* t : ts.types)
                if (&t->baseType() == &s->params[k].type->baseType())
                    ++score;
        }
        if (ok)
            fits.push_back({s, score});
    }
    if (fits.empty()) {
        if (!quiet && !syms.empty())
            error("VHDL-NO-OVERLOAD",
                  "no visible " + std::string(functions ? "function" : "procedure") + " '" + syms.front()->display +
                      "' matches the arguments",
                  l);
        return nullptr;
    }
    if (expected && fits.size() > 1) {
        std::vector<Fit> byResult;
        for (const auto& f : fits)
            if (f.sym->type && (&f.sym->type->baseType() == &expected->baseType() ||
                                (f.sym->type->isIntegerLike() && expected->isIntegerLike() &&
                                 f.sym->type->kind == TypeKind::UniversalInteger)))
                byResult.push_back(f);
        if (!byResult.empty())
            fits = std::move(byResult);
    }
    if (fits.size() > 1) {
        int best = -1;
        for (const auto& f : fits)
            best = std::max(best, f.score);
        std::erase_if(fits, [&](const Fit& f) { return f.score != best; });
    }
    if (fits.size() > 1) {
        // the same subprogram reached twice (alias / two use clauses) is not ambiguous
        auto sameProfile = [](const Symbol* a, const Symbol* b) {
            if (a->params.size() != b->params.size() || a->type != b->type)
                return false;
            for (std::size_t k = 0; k < a->params.size(); ++k)
                if (a->params[k].type != b->params[k].type)
                    return false;
            return a->builtin == b->builtin && a->decl == b->decl &&
                   a->genericSubprogram == b->genericSubprogram && a->genericOperator == b->genericOperator;
        };
        std::vector<Fit> uniq;
        for (const auto& f : fits)
            if (std::ranges::none_of(uniq, [&](const Fit& u) { return sameProfile(u.sym, f.sym); }))
                uniq.push_back(f);
        fits = std::move(uniq);
    }
    if (fits.size() > 1 && !quiet) {
        const std::string key = "amb:" + fits.front().sym->key + ":" + std::to_string(l.file) + ":" + std::to_string(l.line);
        if (!reported_.contains(key)) {
            reported_.insert(key);
            warn("VHDL-AMBIGUOUS", "call of '" + fits.front().sym->display + "' is ambiguous (" +
                                       std::to_string(fits.size()) + " candidates); using the first visible one",
                 l);
        }
    }
    return fits.front().sym;
}

bool Elaborator::evalArgs(Symbol& sub, const std::vector<Assoc>& args, Ctx& ctx, Loc l, std::vector<SVal>& values,
                          std::vector<std::vector<Target>>& outTargets) {
    std::vector<const Expr*> map;
    if (!mapArgs(sub, args, map))
        return false;
    values.assign(sub.params.size(), SVal{});
    outTargets.assign(sub.params.size(), {});
    for (std::size_t k = 0; k < sub.params.size(); ++k) {
        const ParamInfo& p = sub.params[k];
        if (p.mode == Mode::Out || p.mode == Mode::InOut || p.mode == Mode::Buffer) {
            if (!map[k])
                continue;
            if (!targets(*map[k], ctx, outTargets[k])) {
                error("VHDL-TARGET", "actual of out parameter '" + p.display + "' is not a signal or variable", l);
                continue;
            }
            if (p.mode == Mode::InOut)
                values[k] = convert(eval(*map[k], ctx, p.type), p.type, ctx, l);
            continue;
        }
        if (map[k]) {
            values[k] = convert(eval(*map[k], ctx, p.type), p.type, ctx, l);
        }
        else if (p.defaultExpr) {
            Ctx c2 = ctx;
            c2.scope = p.defaultScope ? p.defaultScope : ctx.scope;
            values[k] = convert(eval(*p.defaultExpr, c2, p.type), p.type, c2, l);
        }
    }
    return true;
}

SVal Elaborator::callSubprogram(Symbol& sym, std::vector<SVal>& args, std::vector<std::vector<Target>>& outTargets,
                                const Type* result, Ctx& ctx, Loc l) {
    if (sym.genericSubprogram || sym.genericOperator != Op::None) {
        if (ctx.constOnly && sym.isFunction && !sym.pure) {
            error("VHDL-NOT-STATIC", "impure generic function '" + sym.display + "' used in a static expression", l);
            return {};
        }
        if (sym.genericSubprogram)
            return callSubprogram(*sym.genericSubprogram, args, outTargets, sym.genericSubprogram->type, ctx, l);
        return applyPredefined(sym.genericOperator, args, sym.type, ctx, l);
    }
    if (sym.builtin != Builtin::None || (!sym.decl && sym.paramsResolved)) {
        if (!sym.isFunction && sym.builtin == Builtin::Ignored) {
            // a file read inside a subprogram: the file's contents are not
            // read, so the subprogram stops here and its result is unknown
            static const std::unordered_set<std::string> reads{"readline", "read", "hread", "oread", "sread"};
            if (ctx.inlineDepth > 0 && ctx.st && reads.contains(sym.key)) {
                ++fileReads_;
                ctx.st->returned = ir::SigSpec::constant(1, 1);
                ctx.st->alive = ir::SigSpec::constant(0, 1);
            }
            return SVal{};
        }
        if (sym.builtin == Builtin::Ignored && sym.key == "endfile" && ctx.inlineDepth > 0 && ctx.st) {
            // endfile(f) in a function that reads a file (f32c rom.vhd: a ROM initialized from an SREC
            // file): the contents are not read, so the function stops here, its result unknown
            ++fileReads_;
            ctx.st->returned = ir::SigSpec::constant(1, 1);
            ctx.st->alive = ir::SigSpec::constant(0, 1);
            return SVal{std_.boolean, std::nullopt, ir::SigSpec::allX(1)};
        }
        return callBuiltin(sym.builtin, sym, args, result, ctx, l);
    }
    if (!sym.body) {
        // body in a package body not yet elaborated
        for (auto& [key, pkg] : packages)
            if (&pkg->scope == sym.declScope) {
                if (pkg->inProgress)
                    elaborateEarlyBodies(*pkg, sym.key);
                else
                    elaboratePackageBody(*pkg);
            }
    }
    if (!sym.body) {
        error("VHDL-NO-BODY", "subprogram '" + sym.display + "' has no body", l);
        return SVal{result, std::nullopt, {}};
    }
    if (ctx.inlineDepth >= static_cast<int>(opts_.maxInlineDepth)) {
        error("VHDL-RECURSION", "subprogram '" + sym.display + "' nests deeper than " +
                                    std::to_string(opts_.maxInlineDepth) + " calls (recursion?)",
              l);
        return SVal{result, std::nullopt, {}};
    }
    Scope* fs = newScope(sym.bodyScope, ctx.scope->label);
    Ctx fctx;
    fctx.scope = fs;
    fctx.constOnly = ctx.constOnly;
    fctx.inlineDepth = ctx.inlineDepth + 1;
    fctx.unsupportedWait = ctx.unsupportedWait;
    // parameters
    std::vector<int> outObjects(sym.params.size(), -1);
    for (std::size_t k = 0; k < sym.params.size(); ++k) {
        const ParamInfo& p = sym.params[k];
        const bool out = p.mode == Mode::Out || p.mode == Mode::InOut || p.mode == Mode::Buffer;
        const Type* pt = args[k].valid() && p.type && !p.type->isFullyConstrained() ? args[k].type : p.type;
        if (out && !outTargets[k].empty() && pt && !pt->isFullyConstrained()) {
            // unconstrained out parameter: take the actual's subtype
            const Target& t0 = outTargets[k].front();
            if (outTargets[k].size() == 1 && t0.type)
                pt = t0.type;
        }
        if (!out && (p.cls == InterfaceDecl::Class::Constant || p.cls == InterfaceDecl::Class::Signal ||
                     p.cls == InterfaceDecl::Class::Default || p.cls == InterfaceDecl::Class::File)) {
            Symbol* s = newSymbol(SymKind::Constant, p.key, p.display, l);
            s->type = pt;
            s->value = args[k];
            if (s->value.valid())
                s->value.type = pt ? pt : s->value.type;
            fs->add(s);
            continue;
        }
        Object o;
        o.name = p.display;
        o.type = pt;
        o.loc = l;
        o.initial = args[k].valid() ? args[k] : (pt ? initialValue(o, l) : SVal{});
        o.formalSignal = out && p.cls == InterfaceDecl::Class::Signal;
        const int idx = addObject(std::move(o));
        outObjects[k] = idx;
        Symbol* s = newSymbol(SymKind::Variable, p.key, p.display, l);
        s->type = pt;
        s->object = idx;
        fs->add(s);
    }
    elaborateDeclarativePart(*fs, sym.body->decls, fctx);

    if (sym.isFunction) {
        ProcState st;
        st.alive = ir::SigSpec::constant(1, 1);
        st.returned = ir::SigSpec::constant(0, 1);
        fctx.st = &st;
        fctx.returnType = result ? result : sym.type;
        const auto reads = fileReads_;
        execList(sym.body->body, fctx);
        if (fileReads_ != reads)
            return SVal{fctx.returnType, std::nullopt, {}}; // depends on a file's contents
        if (!st.retValue.valid()) {
            error("VHDL-NO-RETURN", "function '" + sym.display + "' ended without a return statement", l);
            return SVal{result, std::nullopt, {}};
        }
        return st.retValue;
    }

    // procedure: runs in the caller's process state
    ProcState local;
    ProcState* st = ctx.st;
    if (!st) {
        local.alive = ir::SigSpec::constant(1, 1);
        local.returned = ir::SigSpec::constant(0, 1);
        st = &local;
    }
    const ir::SigSpec savedAlive = st->alive;
    const ir::SigSpec savedReturned = st->returned;
    st->returned = ir::SigSpec::constant(0, 1);
    fctx.st = st;
    execList(sym.body->body, fctx);
    st->alive = savedAlive;
    st->returned = savedReturned;
    if (fctx.sawUnsupportedWait())
        return SVal{};
    // copy out parameters back to the actuals
    for (std::size_t k = 0; k < sym.params.size(); ++k) {
        if (outObjects[k] < 0 || outTargets[k].empty())
            continue;
        const BitMask* written = st->any.find(outObjects[k]);
        if (!written || std::ranges::none_of(*written, [](bool b) { return b; }))
            continue;
        SVal v = readObject(outObjects[k], fctx, l);
        const bool signal = sym.params[k].cls == InterfaceDecl::Class::Signal;
        assign(outTargets[k], v, signal, ctx, l);
    }
    return SVal{};
}

SVal Elaborator::evalCall(const Expr& e, Ctx& ctx, const Type* expected) {
    const Expr& pre = *e.prefix;
    std::vector<Symbol*> syms;
    if (pre.kind == ExprKind::Simple || pre.kind == ExprKind::Selected) {
        const bool fieldSel = pre.kind == ExprKind::Selected &&
                              [&] {
                                  auto pp = pre.prefix->kind == ExprKind::Simple || pre.prefix->kind == ExprKind::Selected
                                                ? resolveName(*pre.prefix, ctx, true)
                                                : std::vector<Symbol*>{};
                                  return pp.empty() || (pp.front()->kind != SymKind::Library &&
                                                        pp.front()->kind != SymKind::Package);
                              }();
        if (!fieldSel)
            syms = resolveName(pre, ctx);
        if (!fieldSel && syms.empty())
            return SVal{expected, std::nullopt, {}};
    }
    // type conversion
    if (!syms.empty() && syms.front()->kind == SymKind::Type) {
        const Type* T = syms.front()->type;
        if (e.args.size() != 1) {
            error("VHDL-CONVERSION", "type conversion takes one operand", e.loc);
            return SVal{};
        }
        const Expr& operand = *e.args[0].actual;
        TypeSet ts = typesOf(operand, ctx);
        const Type* ot = ts.types.size() == 1 ? ts.types.front() : nullptr;
        if (!ot && ts.univInt && !ts.univReal)
            ot = std_.univInt;
        if (!ot && ts.univReal)
            ot = std_.univReal;
        if (!ot && (ts.anyString || ts.anyAggregate))
            ot = T; // literal operand: typed by the conversion's target
        if (!ot && ts.types.size() > 1) {
            // prefer a closely related candidate
            for (const Type* t : ts.types)
                if ((t->isArray() && T->isArray()) || (t->isScalar() && T->isScalar()))
                    ot = t;
        }
        SVal v = eval(operand, ctx, ot);
        return convert(v, T, ctx, e.loc, /*implicit=*/false);
    }
    // function call
    if (!syms.empty() && syms.front()->kind == SymKind::Subprogram) {
        Symbol* f = chooseSubprogram(syms, e.args, expected, true, ctx, e.loc, /*quiet=*/true);
        if (f) {
            std::vector<SVal> args;
            std::vector<std::vector<Target>> outs;
            if (!evalArgs(*f, e.args, ctx, e.loc, args, outs))
                return SVal{};
            return callSubprogram(*f, args, outs, f->type, ctx, e.loc);
        }
        // parameterless function whose result is indexed: f(3)
        for (Symbol* s : syms) {
            if (s->kind != SymKind::Subprogram || !s->isFunction)
                continue;
            resolveParams(*s);
            if (!std::ranges::all_of(s->params, [](const ParamInfo& p) { return p.defaultExpr; }) || !s->type ||
                !s->type->isArray())
                continue;
            std::vector<SVal> args;
            std::vector<std::vector<Target>> outs;
            static const std::vector<Assoc> none;
            if (!evalArgs(*s, none, ctx, e.loc, args, outs))
                continue;
            SVal arr = callSubprogram(*s, args, outs, s->type, ctx, e.loc);
            Expr fake(ExprKind::Call, e.loc);
            (void)fake;
            std::vector<SVal> idx;
            for (const auto& a : e.args)
                idx.push_back(eval(*a.actual, ctx, arr.type->indexTypes.front()));
            return indexValue(arr, idx, e.loc);
        }
        chooseSubprogram(syms, e.args, expected, true, ctx, e.loc, /*quiet=*/false); // report
        return SVal{expected, std::nullopt, {}};
    }
    // indexing / slicing of a value
    SVal arr = eval(pre, ctx, nullptr);
    if (!arr.valid())
        return SVal{};
    if (!arr.type->isArray()) {
        error("VHDL-INDEX", "'" + arr.type->name + "' is not an array and cannot be indexed", e.loc);
        return SVal{};
    }
    if (e.args.size() == 1 && isSliceRange(*e.args[0].actual, ctx)) {
        const Expr& re = *e.args[0].actual;
        if (re.kind == ExprKind::Range && !arr.known() &&
            (!constInt(*re.lhs, ctx) || !constInt(*re.rhs, ctx)))
            if (auto v = dynamicSlice(arr, re, ctx, e.loc))
                return *v;
        auto r = discreteRange(re, ctx);
        if (!r)
            return SVal{};
        return sliceValue(arr, *r, e.loc);
    }
    std::vector<SVal> idx;
    for (std::size_t k = 0; k < e.args.size(); ++k) {
        const Type* it = k < arr.type->indexTypes.size() ? arr.type->indexTypes[k] : std_.integer;
        idx.push_back(convert(eval(*e.args[k].actual, ctx, it), it, ctx, e.loc));
    }
    return indexValue(arr, idx, e.loc);
}

SVal Elaborator::evalOperator(const Expr& e, Ctx& ctx, const Type* expected) {
    const Op op = e.op;
    const bool binary = e.kind == ExprKind::Binary;
    std::vector<TypeSet> sets;
    sets.push_back(typesOf(*e.lhs, ctx));
    if (binary)
        sets.push_back(typesOf(*e.rhs, ctx));
    std::vector<Candidate> cands = predefinedCandidates(op, sets, expected);
    const bool reduction = op == Op::RedAnd || op == Op::RedOr || op == Op::RedNand || op == Op::RedNor ||
                           op == Op::RedXor || op == Op::RedXnor;
    std::string key = std::string("\"") + opSymbol(op) + "\"";
    (void)reduction;
    for (Symbol* f : lookup(*ctx.scope, key)) {
        if (f->kind != SymKind::Subprogram || !f->isFunction || f->implicitOp)
            continue;
        resolveParams(*f);
        Candidate c;
        c.sym = f;
        for (const auto& p : f->params)
            c.params.push_back(p.type);
        c.result = f->type;
        cands.push_back(std::move(c));
    }
    Candidate chosen;
    if (!resolveOverload(cands, sets, expected, std::string("operator \"") + opSymbol(op) + "\"", e.loc, chosen)) {
        auto w = expected ? bitWidth(*expected) : std::nullopt;
        return SVal{expected, std::nullopt, w ? ir::SigSpec::allX(*w) : ir::SigSpec{}};
    }
    std::vector<SVal> args;
    const SVal lhs = eval(*e.lhs, ctx, chosen.params[0]);
    args.push_back(convert(lhs, chosen.params[0], ctx, e.loc));
    // short-circuit boolean and/or (also avoids evaluating guarded expressions)
    if (binary && !chosen.sym && args[0].known() && args[0].type && args[0].type->baseTag() == TypeTag::Boolean) {
        const bool lv = args[0].value->i != 0;
        if ((op == Op::And && !lv) || (op == Op::Or && lv))
            return makeConst(std_.boolean, Value::integer(lv ? 1 : 0));
        if ((op == Op::Nand && !lv) || (op == Op::Nor && lv))
            return makeConst(std_.boolean, Value::integer(lv ? 0 : 1));
    }
    if (binary) {
        const SVal rhs = eval(*e.rhs, ctx, chosen.params[1]);
        args.push_back(convert(rhs, chosen.params[1], ctx, e.loc));
        // Predefined comparisons are resolved on the base type. Use the
        // operands' original subtypes to prove comparisons over their ranges.
        if (!ctx.constOnly && !chosen.sym && chosen.result == std_.boolean && chosen.params[0]->isIntegerLike())
            if (const auto value = compareIntegerBounds(op, lhs, rhs))
                return makeConst(std_.boolean, Value::integer(*value));
    }
    if (std::ranges::any_of(args, [](const SVal& v) { return !v.valid(); })) {
        auto w = chosen.result ? bitWidth(*chosen.result) : std::nullopt;
        return SVal{chosen.result, std::nullopt, w ? ir::SigSpec::allX(*w) : ir::SigSpec{}};
    }
    if (chosen.sym) {
        std::vector<std::vector<Target>> outs(args.size());
        return callSubprogram(*chosen.sym, args, outs, chosen.result, ctx, e.loc);
    }
    return applyPredefined(op, args, chosen.result, ctx, e.loc);
}

// ---------------------------------------------------------------------------
// eval
// ---------------------------------------------------------------------------

SVal Elaborator::eval(const Expr& e, Ctx& ctx, const Type* expected) {
    switch (e.kind) {
        case ExprKind::Integer:
            if (e.overflow)
                error("VHDL-RANGE", "integer literal " + e.text + " does not fit in 64 bits", e.loc);
            if (expected && expected->isRealLike())
                return makeConst(expected, Value::real(static_cast<double>(e.ival)));
            return makeConst(std_.univInt, Value::integer(e.ival));
        case ExprKind::Real: return makeConst(std_.univReal, Value::real(e.rval));
        case ExprKind::Physical: {
            for (Symbol* u : lookup(*ctx.scope, e.ident.key)) {
                if (u->kind != SymKind::Unit)
                    continue;
                double n = 1;
                if (e.lhs)
                    n = e.lhs->kind == ExprKind::Real ? e.lhs->rval : static_cast<double>(e.lhs->ival);
                return makeConst(u->type, Value::integer(static_cast<std::int64_t>(std::llround(n * static_cast<double>(u->pos)))));
            }
            error("VHDL-UNDECLARED", "unit '" + e.ident.text + "' is not declared", e.loc);
            return SVal{};
        }
        case ExprKind::Character: {
            auto syms = lookup(*ctx.scope, e.ident.key);
            Symbol* pick = nullptr;
            for (Symbol* s : syms) {
                if (s->kind != SymKind::EnumLiteral)
                    continue;
                if (expected && &s->type->baseType() == &expected->baseType()) {
                    pick = s;
                    break;
                }
                if (!pick)
                    pick = s;
            }
            if (!pick) {
                error("VHDL-UNDECLARED", "character literal " + e.ident.text + " is not visible", e.loc);
                return SVal{};
            }
            return makeConst(expected && &pick->type->baseType() == &expected->baseType() ? expected : pick->type,
                             Value::integer(pick->pos));
        }
        case ExprKind::String:
        case ExprKind::BitString: {
            const Type* t = expected;
            if (!t || !t->isArray())
                t = e.kind == ExprKind::BitString ? std_.bitVector : std_.string;
            SVal v = evalStringLiteral(e.text, t, e.loc);
            if (e.kind == ExprKind::BitString && e.bitWidth == 0 && !v.valid() && t != std_.bitVector)
                v = evalStringLiteral(e.text, std_.bitVector, e.loc);
            return v;
        }
        case ExprKind::Null:
            return SVal{expected, std::nullopt, {}};
        case ExprKind::Aggregate: return evalAggregate(e, ctx, expected);
        case ExprKind::Qualified: {
            const Type* T = typeMark(*e.prefix, ctx);
            if (!T)
                return SVal{};
            SVal v = eval(*e.lhs, ctx, T);
            return convert(v, T, ctx, e.loc);
        }
        case ExprKind::Unary:
        case ExprKind::Binary: return evalOperator(e, ctx, expected);
        case ExprKind::Call: return evalCall(e, ctx, expected);
        case ExprKind::Attribute: return evalAttribute(e, ctx, expected);
        case ExprKind::Simple:
        case ExprKind::Selected: {
            if (e.kind == ExprKind::Selected) {
                auto pp = e.prefix->kind == ExprKind::Simple || e.prefix->kind == ExprKind::Selected
                              ? resolveName(*e.prefix, ctx, true)
                              : std::vector<Symbol*>{};
                if (pp.empty() || (pp.front()->kind != SymKind::Library && pp.front()->kind != SymKind::Package)) {
                    SVal rec = eval(*e.prefix, ctx, nullptr);
                    if (!rec.valid())
                        return SVal{};
                    if (rec.type->kind != TypeKind::Record) {
                        error("VHDL-SELECT", "'" + rec.type->name + "' is not a record (selecting '" + e.ident.text + "')",
                              e.loc);
                        return SVal{};
                    }
                    auto it = std::ranges::find(rec.type->fields, e.ident.key, &FieldInfo::key);
                    if (it == rec.type->fields.end()) {
                        error("VHDL-SELECT", "record '" + rec.type->name + "' has no field '" + e.ident.text + "'", e.loc);
                        return SVal{};
                    }
                    return fieldValue(rec, static_cast<std::size_t>(it - rec.type->fields.begin()), e.loc);
                }
            }
            auto syms = resolveName(e, ctx);
            if (syms.empty())
                return SVal{};
            Symbol* s = syms.front();
            switch (s->kind) {
                case SymKind::Constant:
                    if (s->deferred && !s->value.valid())
                        for (auto& [key, pkg] : packages)
                            if (&pkg->scope == s->declScope) {
                                elaboratePackageBody(*pkg);
                                break;
                            }
                    if (!s->value.valid()) {
                        error("VHDL-NO-VALUE", "constant '" + s->display + "' has no value", e.loc);
                        return SVal{s->type, std::nullopt, {}};
                    }
                    if (s->storageScope != (body ? body->storageScope : nullptr) &&
                        std::ranges::any_of(s->value.bits.chunks(), [](const auto& chunk) { return !chunk.isConst(); })) {
                        unsupported("IR-UNSUPPORTED-GENERIC-CAPTURE", "constant '" + s->display +
                                        "' refers to storage of a different VHDL instance", e.loc);
                        return SVal{s->type, std::nullopt, ir::SigSpec::allX(s->value.bits.width())};
                    }
                    if (s->type && s->value.type != s->type && s->type->isFullyConstrained()) {
                        SVal v = s->value;
                        v.type = s->type;
                        return v;
                    }
                    return s->value;
                case SymKind::Signal:
                case SymKind::Variable:
                    if (s->object < 0) {
                        error("VHDL-NO-HARDWARE", "'" + s->display + "' (declared in a package) is not supported here",
                              e.loc);
                        return SVal{s->type, std::nullopt, {}};
                    }
                    if (s->storageScope != (body ? body->storageScope : nullptr)) {
                        unsupported("IR-UNSUPPORTED-GENERIC-CAPTURE", "'" + s->display +
                                        "' belongs to a different VHDL instance", e.loc);
                        const auto width = s->type ? bitWidth(*s->type).value_or(0) : 0;
                        return SVal{s->type, std::nullopt, ir::SigSpec::allX(width)};
                    }
                    return readObject(s->object, ctx, e.loc);
                case SymKind::Alias: {
                    Ctx c2 = ctx;
                    c2.scope = s->aliasScope;
                    SVal v = eval(*s->aliasTarget, c2, s->type);
                    if (s->type && s->type->isFullyConstrained() && v.valid() && v.type != s->type)
                        v = convert(v, s->type, ctx, e.loc, false);
                    return v;
                }
                case SymKind::EnumLiteral: {
                    Symbol* pick = s;
                    for (Symbol* c : syms)
                        if (c->kind == SymKind::EnumLiteral && expected && &c->type->baseType() == &expected->baseType())
                            pick = c;
                    return makeConst(pick->type, Value::integer(pick->pos));
                }
                case SymKind::Subprogram: {
                    static const std::vector<Assoc> none;
                    Symbol* f = chooseSubprogram(syms, none, expected, true, ctx, e.loc);
                    if (!f)
                        return SVal{};
                    std::vector<SVal> args;
                    std::vector<std::vector<Target>> outs;
                    if (!evalArgs(*f, none, ctx, e.loc, args, outs))
                        return SVal{};
                    return callSubprogram(*f, args, outs, f->type, ctx, e.loc);
                }
                case SymKind::Unit: return makeConst(s->type, Value::integer(s->pos));
                default:
                    error("VHDL-NOT-VALUE", "'" + s->display + "' is not a value", e.loc);
                    return SVal{};
            }
        }
        case ExprKind::External:
            unsupported("IR-UNSUPPORTED-EXTERNAL-NAME", "VHDL-2008 external name", e.loc);
            return opaque(e.subtype ? subtype(*e.subtype, ctx) : expected, {}, "external name", e.loc);
        case ExprKind::Inertial: return eval(*e.lhs, ctx, expected);
        default:
            error("VHDL-NOT-VALUE", "expected an expression", e.loc);
            return SVal{};
    }
}

// ---------------------------------------------------------------------------
// Targets
// ---------------------------------------------------------------------------

bool Elaborator::extendIndexedTarget(Target& target, const std::vector<SVal>& indices, Loc loc) {
    const Type& type = *target.type;
    const auto elementWidth = bitWidth(*type.element);
    auto unsupportedTarget = [&](const std::string& reason) {
        unsupported("IR-UNSUPPORTED-TARGET", reason, loc);
        return false;
    };
    if (!elementWidth || *elementWidth == 0)
        return unsupportedTarget("indexed assignment has no fixed element layout");

    auto representable = [](const IntRange& range) {
        return std::in_range<std::int32_t>(range.left) && std::in_range<std::int32_t>(range.right);
    };
    std::uint32_t offset = target.dynamic ? target.regionOffset + target.subOffset : target.offset;
    std::uint32_t stride = *elementWidth;
    std::vector<Target::IndexedAxis> axes;
    for (std::size_t d = indices.size(); d-- > 0;) {
        const auto& range = type.indexRanges[d];
        const auto& index = indices[d];
        if (!range || range->isNull()) {
            error("VHDL-INDEX", "cannot write an element of unconstrained or empty dimension " +
                                    std::to_string(d + 1) + " of '" + type.name + "'", loc);
            return false;
        }
        const auto span = static_cast<std::uint64_t>(range->high()) - static_cast<std::uint64_t>(range->low());
        if (span >= kMaxObjectBits || stride > kMaxObjectBits / (span + 1))
            return unsupportedTarget("indexed assignment exceeds the supported array width");

        if (index.known()) {
            const auto value = index.value->i;
            if (!range->contains(value)) {
                error("VHDL-INDEX", "index " + std::to_string(value) + " is outside dimension " +
                                        std::to_string(d + 1) + " of '" + type.name + "'", loc);
                return false;
            }
            offset += static_cast<std::uint32_t>(span - range->positionOf(value)) * stride;
        }
        else {
            auto bits = bitsOf(index, loc);
            if (!representable(*range) || index.type->baseTag() == TypeTag::StdUlogic || bits.empty())
                return unsupportedTarget("indexed assignment cannot represent the selector of dimension " +
                                         std::to_string(d + 1));
            axes.push_back({*range, std::move(bits), stride, isSignedInteger(*index.type)});
        }
        stride *= static_cast<std::uint32_t>(span + 1);
    }
    if (!target.axes.empty()) {
        for (auto& axis : target.axes)
            axes.push_back(std::move(axis));
    }
    else if (target.dynamic) {
        if (target.sliceElement || target.range.isNull() || !representable(target.range) ||
            !target.indexIsOrdinal || target.index.empty() || target.elemWidth == 0)
            return unsupportedTarget("indexed assignment cannot represent its outer selector");
        axes.push_back({target.range, std::move(target.index), target.elemWidth, target.indexSigned});
    }

    target.axes = std::move(axes);
    target.dynamic = true;
    target.regionOffset = offset;
    target.sub = false;
    target.subOffset = 0;
    target.type = type.element;
    target.width = *elementWidth;
    return true;
}

bool Elaborator::targets(const Expr& e, Ctx& ctx, std::vector<Target>& out, const Type** typeOut) {
    auto setType = [&](const Type* t) {
        if (typeOut)
            *typeOut = t;
    };
    switch (e.kind) {
        case ExprKind::Simple: {
            auto syms = resolveName(e, ctx);
            if (syms.empty())
                return false;
            Symbol* s = syms.front();
            if (s->kind == SymKind::Alias) {
                Ctx c2 = ctx;
                c2.scope = s->aliasScope;
                return targets(*s->aliasTarget, c2, out, typeOut);
            }
            if ((s->kind != SymKind::Signal && s->kind != SymKind::Variable) || s->object < 0) {
                error("VHDL-TARGET", "'" + s->display + "' cannot be assigned", e.loc);
                return false;
            }
            if (s->storageScope != (body ? body->storageScope : nullptr)) {
                unsupported("IR-UNSUPPORTED-GENERIC-CAPTURE", "assignment to '" + s->display +
                                "' in a different VHDL instance", e.loc);
                return false;
            }
            Target t;
            t.object = s->object;
            t.type = object(s->object).type;
            t.width = bitWidth(*t.type).value_or(0);
            out.push_back(t);
            setType(t.type);
            return true;
        }
        case ExprKind::Selected: {
            auto pp = e.prefix->kind == ExprKind::Simple || e.prefix->kind == ExprKind::Selected
                          ? resolveName(*e.prefix, ctx, true)
                          : std::vector<Symbol*>{};
            if (!pp.empty() && (pp.front()->kind == SymKind::Library || pp.front()->kind == SymKind::Package)) {
                auto syms = resolveName(e, ctx);
                if (syms.empty())
                    return false;
                error("VHDL-TARGET", "'" + syms.front()->display + "' (declared in a package) cannot be assigned here",
                      e.loc);
                return false;
            }
            std::vector<Target> base;
            const Type* bt = nullptr;
            if (!targets(*e.prefix, ctx, base, &bt) || base.size() != 1)
                return false;
            Target t = base.front();
            if (!t.type || t.type->kind != TypeKind::Record) {
                error("VHDL-SELECT", "selecting '" + e.ident.text + "' from a non-record target", e.loc);
                return false;
            }
            auto it = std::ranges::find(t.type->fields, e.ident.key, &FieldInfo::key);
            if (it == t.type->fields.end()) {
                error("VHDL-SELECT", "record '" + t.type->name + "' has no field '" + e.ident.text + "'", e.loc);
                return false;
            }
            std::uint32_t off = 0;
            for (auto f = it + 1; f != t.type->fields.end(); ++f)
                off += bitWidth(*f->type).value_or(0);
            if (t.dynamic) {
                // field of a dynamically indexed element (mem(i).f)
                t.sub = true;
                t.subOffset += off;
            }
            else {
                t.offset += off;
            }
            t.type = it->type;
            t.width = bitWidth(*t.type).value_or(0);
            out.push_back(t);
            setType(t.type);
            return true;
        }
        case ExprKind::Call: {
            std::vector<Target> base;
            if (!targets(*e.prefix, ctx, base) || base.size() != 1)
                return false;
            Target t = base.front();
            const Type* T = t.type;
            if (!T || !T->isArray()) {
                error("VHDL-INDEX", "indexing a non-array target", e.loc);
                return false;
            }
            // part of a dynamically indexed element (mem(i)(7 downto 0)): static offsets inside the element
            std::uint32_t& off = t.dynamic ? t.subOffset : t.offset;
            const auto ew = bitWidth(*T->element).value_or(0);
            if (e.args.size() == 1 && isSliceRange(*e.args[0].actual, ctx)) {
                const Expr& re = *e.args[0].actual;
                // a variable offset with a fixed width (v((i+1)*8-1 downto i*8) <= x): one
                // dynamic element target per element, left to right
                if (re.kind == ExprKind::Range && T->indexRanges[0] && T->indexTypes.size() == 1 && body &&
                    body->ed && (!constInt(*re.lhs, ctx) || !constInt(*re.rhs, ctx))) {
                    const IntRange& ar = *T->indexRanges[0];
                    const auto span = sliceSpan(re, ctx);
                    if (span && *span >= 0 && static_cast<std::uint64_t>(*span) < ar.length() &&
                        (re.dir == RangeDir::To) == ar.ascending && ew > 0) {
                        if (t.dynamic || t.sub) {
                            unsupported("IR-UNSUPPORTED-TARGET", "two variable indexes in one assignment target", e.loc);
                            return false;
                        }
                        const Type* it = T->indexTypes.front();
                        const SVal right = convert(eval(*re.rhs, ctx, it), it, ctx, e.loc);
                        const ir::SigSpec rightBits = bitsOf(right, e.loc).resized(32, isSignedInteger(*right.type));
                        const auto n = static_cast<std::uint64_t>(*span) + 1;
                        for (std::uint64_t m = 0; m < n; ++m) {
                            // descending (L downto R): L = R + n-1 first; ascending (L to R): L = R - (n-1) first
                            const std::int64_t delta = ar.ascending ? -static_cast<std::int64_t>(n - 1 - m)
                                                                    : static_cast<std::int64_t>(n - 1 - m);
                            Target d = t;
                            d.dynamic = true;
                            d.sliceElement = true;
                            d.index = delta == 0 ? rightBits
                                                 : cell(ir::CellKind::Add,
                                                        {rightBits, ir::SigSpec::constant(static_cast<std::uint64_t>(delta), 32)},
                                                        32, e.loc, true);
                            d.indexSigned = true;
                            d.elemWidth = ew;
                            d.regionOffset = t.offset;
                            d.regionWidth = t.width;
                            d.range = ar;
                            d.type = T->element;
                            d.width = ew;
                            out.push_back(d);
                        }
                        const IntRange sr = ar.ascending
                                                ? IntRange{ar.left, ar.left + static_cast<std::int64_t>(n) - 1, true}
                                                : IntRange{ar.right + static_cast<std::int64_t>(n) - 1, ar.right, false};
                        setType(types.constrainedArray(T, {sr}));
                        return true;
                    }
                }
                // variable bounds, value (others => x): every element of the array
                // whose index lies between the bounds (SURF: tKeep(conv_integer(n) downto 0) := (others => '1'))
                if (othersValue_ && re.kind == ExprKind::Range && T->indexRanges[0] && T->indexTypes.size() == 1 &&
                    body && body->ed && !t.dynamic && !t.sub && ew > 0 &&
                    (!constInt(*re.lhs, ctx) || !constInt(*re.rhs, ctx))) {
                    const IntRange& ar = *T->indexRanges[0];
                    if ((re.dir == RangeDir::To) != ar.ascending) {
                        error("VHDL-SLICE", "slice direction differs from the direction of '" + T->name + "'", e.loc);
                        return false;
                    }
                    const Type* it = T->indexTypes.front();
                    auto bound = [&](const Expr& x) {
                        const SVal v = convert(eval(x, ctx, it), it, ctx, e.loc);
                        return bitsOf(v, e.loc).resized(32, isSignedInteger(*v.type));
                    };
                    const ir::SigSpec left = bound(*re.lhs);
                    const ir::SigSpec right = bound(*re.rhs);
                    t.masked = true;
                    t.maskLow = ar.ascending ? left : right;
                    t.maskHigh = ar.ascending ? right : left;
                    t.elemWidth = ew;
                    t.regionOffset = t.offset;
                    t.regionWidth = t.width;
                    t.range = ar;
                    t.type = types.constrainedArray(T, {ar});
                    out.push_back(t);
                    setType(t.type);
                    return true;
                }
                auto r = discreteRange(re, ctx);
                if (!r || !T->indexRanges[0])
                    return false;
                const IntRange& ar = *T->indexRanges[0];
                if (r->isNull()) {
                    setType(types.constrainedArray(T, {*r})); // nothing to assign, but the value is typed
                    return true;
                }
                if (!ar.contains(r->left) || !ar.contains(r->right) || r->ascending != ar.ascending) {
                    error("VHDL-SLICE", "slice target outside the range of '" + T->name + "'", e.loc);
                    return false;
                }
                const auto p1 = ar.positionOf(r->right);
                const auto p0 = ar.positionOf(r->left);
                off += static_cast<std::uint32_t>((ar.length() - 1 - p1) * ew);
                t.sub = t.sub || t.dynamic;
                t.width = static_cast<std::uint32_t>((p1 - p0 + 1) * ew);
                t.type = types.constrainedArray(T, {*r});
                out.push_back(t);
                setType(t.type);
                return true;
            }
            if (e.args.size() != T->indexTypes.size()) {
                error("VHDL-INDEX", "wrong number of indexes for '" + T->name + "'", e.loc);
                return false;
            }
            std::vector<SVal> idx;
            for (std::size_t k = 0; k < e.args.size(); ++k)
                idx.push_back(convert(eval(*e.args[k].actual, ctx, T->indexTypes[k]), T->indexTypes[k], ctx, e.loc));
            // an index that could not be evaluated (already reported) has no type
            if (std::ranges::any_of(idx, [](const SVal& v) { return !v.valid() || !v.type; })) {
                error("VHDL-INDEX", "the index of this assignment target cannot be evaluated", e.loc);
                return false;
            }
            if (std::ranges::all_of(idx, [](const SVal& v) { return v.known(); })) {
                std::uint64_t flat = 0;
                for (std::size_t d = 0; d < idx.size(); ++d) {
                    if (!T->indexRanges[d]) {
                        error("VHDL-INDEX", "index into an unconstrained assignment target", e.loc);
                        return false;
                    }
                    const IntRange& r = *T->indexRanges[d];
                    if (!r.contains(idx[d].value->i)) {
                        error("VHDL-INDEX", "index " + std::to_string(idx[d].value->i) + " outside the range of '" +
                                                T->name + "'",
                              e.loc);
                        return false;
                    }
                    flat = flat * r.length() + r.positionOf(idx[d].value->i);
                }
                const auto n = std::accumulate(T->indexRanges.begin(), T->indexRanges.end(), std::uint64_t{1},
                                               [](std::uint64_t a, const auto& r) { return a * r->length(); });
                off += static_cast<std::uint32_t>((n - 1 - flat) * ew);
                t.sub = t.sub || t.dynamic;
                t.width = ew;
                t.type = T->element;
                out.push_back(t);
                setType(t.type);
                return true;
            }
            if (idx.size() != 1 || t.dynamic) {
                if (!extendIndexedTarget(t, idx, e.loc))
                    return false;
                setType(t.type);
                out.push_back(std::move(t));
                return true;
            }
            Target d = t;
            d.dynamic = true;
            d.index = bitsOf(idx[0], e.loc);
            d.indexSigned = isSignedInteger(*idx[0].type);
            d.indexIsOrdinal = idx[0].type->baseTag() != TypeTag::StdUlogic;
            d.elemWidth = ew;
            d.regionOffset = t.offset;
            d.regionWidth = t.width;
            d.range = *T->indexRanges[0];
            d.type = T->element;
            d.width = ew;
            out.push_back(d);
            setType(d.type);
            return true;
        }
        case ExprKind::Aggregate: {
            // (a, b, c) <= value : each element is a target, left to right
            for (const auto& el : e.elements) {
                if (!el.choices.empty()) {
                    unsupported("IR-UNSUPPORTED-TARGET", "named aggregate as assignment target", e.loc);
                    return false;
                }
                if (!targets(*el.value, ctx, out))
                    return false;
            }
            setType(nullptr);
            return true;
        }
        default: break;
    }
    if (e.parenthesized)
        return false;
    error("VHDL-TARGET", "this expression cannot be assigned", e.loc);
    return false;
}

} // namespace opencdc::vhdl
