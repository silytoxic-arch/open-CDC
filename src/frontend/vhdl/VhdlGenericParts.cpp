#include "frontend/vhdl/VhdlElab.h"

#include <algorithm>
#include <span>

namespace opencdc::vhdl {
namespace {

std::optional<std::uint32_t> arraySize(const Type& type, std::uint32_t limit) {
    std::uint32_t size = 1;
    for (const auto& range : type.indexRanges) {
        if (!range || (size != 0 && range->length() > limit / size))
            return std::nullopt;
        size *= static_cast<std::uint32_t>(range->length());
    }
    return size;
}

std::optional<std::uint32_t> scalarCount(const Type& type, std::uint32_t limit) {
    if (type.isArray()) {
        const auto size = arraySize(type, limit);
        const auto item = scalarCount(*type.element, limit);
        if (!size || !item || (*item != 0 && *size > limit / *item))
            return std::nullopt;
        return *size * *item;
    }
    if (type.kind == TypeKind::Record) {
        std::uint32_t size = 0;
        for (const auto& field : type.fields) {
            const auto count = scalarCount(*field.type, limit - size);
            if (!count)
                return std::nullopt;
            size += *count;
        }
        return size;
    }
    return limit > 0 ? std::optional<std::uint32_t>(1) : std::nullopt;
}

// Keep the full static values of the scalar members, including enumeration
// values that share the same HDL bit encoding and types with no bit encoding.
bool flatten(const Type& type, const Value& value, std::span<Value>& out) {
    if (type.isArray()) {
        if (value.kind != Value::Kind::Composite || value.elems.size() != arraySize(type, UINT32_MAX))
            return false;
        return std::ranges::all_of(value.elems, [&](const Value& element) { return flatten(*type.element, element, out); });
    }
    if (type.kind == TypeKind::Record) {
        if (value.kind != Value::Kind::Composite || type.fields.size() != value.elems.size())
            return false;
        for (std::size_t i = 0; i < type.fields.size(); ++i)
            if (!flatten(*type.fields[i].type, value.elems[i], out))
                return false;
        return true;
    }
    if (out.empty() || (value.kind != Value::Kind::Int && value.kind != Value::Kind::Real))
        return false;
    out.front() = value;
    out = out.subspan(1);
    return true;
}

Value unflatten(const Type& type, std::span<const Value>& in) {
    if (type.isArray()) {
        const auto count = arraySize(type, UINT32_MAX).value();
        std::vector<Value> elements;
        elements.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i)
            elements.push_back(unflatten(*type.element, in));
        return Value::composite(std::move(elements));
    }
    if (type.kind == TypeKind::Record) {
        std::vector<Value> fields;
        fields.reserve(type.fields.size());
        for (const auto& field : type.fields)
            fields.push_back(unflatten(*field.type, in));
        return Value::composite(std::move(fields));
    }
    Value result = in.front();
    in = in.subspan(1);
    return result;
}

struct GenericPart {
    const Type* type;
    std::uint32_t first; ///< scalar member offset in declaration order
};

} // namespace

SVal Elaborator::bindGenericParts(const Ident& name, const Type* type, const SVal& initial,
                                  const std::vector<GenericActual>& actuals, Ctx& parent) {
    Ctx staticCtx = parent;
    staticCtx.constOnly = true;
    const std::string label = "generic '" + name.text + "'";
    auto invalid = [&](const std::string& message, Loc loc) {
        error("VHDL-GENERIC-MAP", message + " for " + label, loc,
              {"generic declared at " + toString(srcLoc(name.loc))});
    };
    auto arrayIndex = [&](const Expr& index, const Type* indexType) -> std::optional<IntRange> {
        if (isSliceRange(index, staticCtx))
            return discreteRange(index, staticCtx);
        if (const auto i = constInt(index, staticCtx, indexType))
            return IntRange{*i, *i, true};
        return std::nullopt;
    };
    auto selectScope = [&](const GenericActual& actual) {
        staticCtx.scope = actual.scope ? actual.scope : parent.scope;
    };
    auto hasValue = [](const GenericActual& actual) {
        return actual.expr && actual.expr->kind != ExprKind::Open;
    };
    auto evaluate = [&](const GenericActual& actual, const Type* expected) {
        return convert(eval(*actual.expr, staticCtx, expected), expected, staticCtx, actual.location);
    };

    // A whole primary actual establishes the bounds of an unconstrained
    // generic even if an incremental association replaces some of its value.
    const GenericActual* inferredFrom = nullptr;
    SVal inferredValue;
    if (type && !type->isFullyConstrained()) {
        const auto whole = std::ranges::find_if(actuals, [&](const GenericActual& actual) {
            return !actual.formal && hasValue(actual);
        });
        if (whole != actuals.end()) {
            selectScope(*whole);
            const int before = errors_;
            inferredValue = evaluate(*whole, type);
            if (errors_ != before)
                return {};
            if (inferredValue.type && inferredValue.type->isFullyConstrained()) {
                type = inferredValue.type;
                inferredFrom = &*whole;
            }
        }
    }

    // For an unconstrained vector, the individual formal indices establish the
    // bounds, and the index subtype of the array type establishes the direction.
    if (type && type->isArray() && type->indexRanges.size() == 1 && !type->indexRanges.front()) {
        const Type* indexType = type->indexTypes.front();
        std::optional<IntRange> bounds;
        for (const auto& actual : actuals) {
            selectScope(actual);
            const Expr* outer = actual.formal;
            if (!outer)
                continue;
            while (outer->prefix && outer->prefix->kind != ExprKind::Simple)
                outer = outer->prefix.get();
            if (outer->kind != ExprKind::Call || outer->args.size() != 1 || !outer->args[0].actual)
                break;
            const auto index = arrayIndex(*outer->args[0].actual, indexType);
            if (!index || (!index->isNull() && (!indexType->range.contains(index->low()) ||
                                               !indexType->range.contains(index->high())))) {
                invalid("index or slice is outside the index subtype or is not static", actual.location);
                return {};
            }
            if (index->isNull())
                continue;
            const auto lo = bounds ? std::min(bounds->low(), index->low()) : index->low();
            const auto hi = bounds ? std::max(bounds->high(), index->high()) : index->high();
            bounds = indexType->range.ascending ? IntRange{lo, hi, true} : IntRange{hi, lo, false};
        }
        if (bounds)
            type = types.constrainedArray(type, {*bounds});
    }
    const auto count = type ? scalarCount(*type, kMaxObjectBits) : std::nullopt;
    if (!count) {
        invalid("cannot determine a finite composite subtype", actuals.front().location);
        return {};
    }
    std::function<std::optional<GenericPart>(const Expr&)> resolve = [&](const Expr& f) -> std::optional<GenericPart> {
        if (f.kind == ExprKind::Simple)
            return GenericPart{type, 0};
        if (!f.prefix)
            return std::nullopt;
        const auto base = resolve(*f.prefix);
        if (!base)
            return std::nullopt;
        if (f.kind == ExprKind::Selected && base->type->kind == TypeKind::Record) {
            std::uint32_t first = base->first;
            for (const auto& field : base->type->fields) {
                if (field.key == f.ident.key)
                    return GenericPart{field.type, first};
                first += scalarCount(*field.type, kMaxObjectBits).value();
            }
        }
        if (f.kind == ExprKind::Call && base->type->isArray() && f.args.size() == base->type->indexRanges.size()) {
            const auto item = scalarCount(*base->type->element, kMaxObjectBits).value();
            std::uint32_t index = 0;
            for (std::size_t i = 0; i < f.args.size(); ++i) {
                const Expr* selector = f.args[i].actual.get();
                const IntRange& range = *base->type->indexRanges[i];
                if (!selector || f.args[i].formal)
                    return std::nullopt;
                if (f.args.size() == 1 && isSliceRange(*selector, staticCtx)) {
                    const auto slice = discreteRange(*selector, staticCtx);
                    if (!slice || (!slice->isNull() && (slice->ascending != range.ascending ||
                          !range.contains(slice->left) || !range.contains(slice->right))))
                        return std::nullopt;
                    const auto first = slice->isNull() ? 0 : static_cast<std::uint32_t>(range.positionOf(slice->left));
                    return GenericPart{types.constrainedArray(base->type, {*slice}), base->first + first * item};
                }
                const auto value = constInt(*selector, staticCtx, base->type->indexTypes[i]);
                if (!value || !range.contains(*value))
                    return std::nullopt;
                index = index * static_cast<std::uint32_t>(range.length()) +
                        static_cast<std::uint32_t>(range.positionOf(*value));
            }
            return GenericPart{base->type->element, base->first + index * item};
        }
        return std::nullopt;
    };

    struct PartActual {
        const GenericActual* association;
        GenericPart part;
        std::uint32_t width;
    };
    std::vector<PartActual> parts;
    std::vector<AssociatedRange> primaryRanges;
    std::vector<AssociatedRange> incrementalRanges;
    for (const auto& actual : actuals) {
        selectScope(actual);
        const auto part = actual.formal ? resolve(*actual.formal) : std::optional{GenericPart{type, 0}};
        if (!part) {
            invalid("invalid or non-static subelement or slice", actual.location);
            return {};
        }
        const auto width = scalarCount(*part->type, kMaxObjectBits).value();
        auto& ranges = actual.incremental ? incrementalRanges : primaryRanges;
        if (const auto previous = recordAssociationRange(ranges, part->first, width, actual.location)) {
            error("VHDL-GENERIC-MAP", "overlapping associations for " + label, actual.location,
                  {"first overlapping association at " + toString(srcLoc(*previous))});
            return {};
        }
        parts.push_back({&actual, *part, width});
    }

    std::vector<Value> values(*count);
    for (const auto& [association, part, width] : parts) {
        const auto& actual = *association;
        auto dest = std::span(values).subspan(part.first, width);
        if (!hasValue(actual)) {
            if (actual.incremental)
                std::ranges::fill(dest, Value{});
            continue;
        }
        if (!actual.incremental && !incrementalRanges.empty()) {
            // Ranges in the incremental map are disjoint. Skip overwritten
            // actuals entirely, including those replaced by explicit open.
            std::uint32_t replaced = 0;
            for (const auto& range : incrementalRanges) {
                const auto first = std::max(range.first, part.first);
                const auto end = std::min(range.end, part.first + width);
                if (first < end)
                    replaced += end - first;
            }
            if (replaced == width)
                continue;
        }
        selectScope(actual);
        const int errorsBefore = errors_;
        const auto value = association == inferredFrom ? inferredValue : evaluate(actual, part.type);
        if (errors_ > errorsBefore)
            return {};
        if (!value.known() || !flatten(*part.type, *value.value, dest) || !dest.empty()) {
            invalid("actual must be a static value of the selected subtype", actual.location);
            return {};
        }
    }
    if (std::ranges::any_of(values, &Value::isNone)) {
        if (!initial.known()) {
            invalid("missing actual or default for one or more subelements", actuals.front().location);
            return {};
        }
        std::vector<Value> defaults(*count);
        std::span dest(defaults);
        if (!flatten(*type, *initial.value, dest) || !dest.empty()) {
            invalid("default does not match the bounds inferred from the associations", actuals.front().location);
            return {};
        }
        for (std::size_t i = 0; i < values.size(); ++i)
            if (values[i].isNone())
                values[i] = std::move(defaults[i]);
    }
    std::span<const Value> source(values);
    return makeConst(type, unflatten(*type, source));
}

} // namespace opencdc::vhdl
