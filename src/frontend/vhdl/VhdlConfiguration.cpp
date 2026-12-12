#include "frontend/vhdl/VhdlElab.h"

#include <algorithm>

namespace opencdc::vhdl {

const DesignUnit* Elaborator::namedConfiguration(const std::string& lib, const std::string& key) const {
    if (const auto units = libraries.find(lib); units != libraries.end())
        if (auto it = units->second.configurations.find(key); it != units->second.configurations.end())
            return it->second;
    return nullptr;
}

const DesignUnit* Elaborator::referencedConfiguration(const Expr& name, const Scope& scope) {
    const DesignUnit* found = nullptr;
    std::string lib = scope.workLibrary;
    if (name.kind == ExprKind::Selected && name.prefix->kind == ExprKind::Simple) {
        if (name.prefix->ident.key != "work")
            lib = name.prefix->ident.key;
    }
    else if (name.kind == ExprKind::Simple) {
        for (const Scope* s = &scope; s; s = s->parent) {
            for (const auto& [usedLib, usedName] : s->usedLibraryUnits) {
                if (!usedName.empty() && usedName != name.ident.key)
                    continue;
                if (const auto* candidate = namedConfiguration(usedLib, name.ident.key)) {
                    if (found && found != candidate) {
                        error("VHDL-CONFIGURATION", "ambiguous configuration '" + name.ident.text + "'", name.loc);
                        return nullptr;
                    }
                    found = candidate;
                }
            }
        }
    }
    else {
        error("VHDL-CONFIGURATION", "configuration name must be simple or library-qualified", name.loc);
        return nullptr;
    }
    if (!found)
        found = namedConfiguration(lib, name.ident.key);
    if (!found)
        error("VHDL-CONFIGURATION", "configuration '" + lib + "." + name.ident.text + "' not found", name.loc);
    return found;
}

const DesignUnit* Elaborator::configuredEntity(const Expr& name, const Scope& scope) {
    std::string lib = scope.workLibrary;
    if (name.kind == ExprKind::Selected && name.prefix->kind == ExprKind::Simple) {
        if (name.prefix->ident.key != "work")
            lib = name.prefix->ident.key;
    }
    else if (name.kind == ExprKind::Simple) {
        bool ambiguous = false;
        if (const auto* unit = useVisibleEntity(scope, name.ident.key, lib, ambiguous))
            return unit;
        if (ambiguous) {
            error("VHDL-CONFIGURATION", "ambiguous configured entity name '" + name.ident.text + "'", name.loc);
            return nullptr;
        }
    }
    else {
        error("VHDL-CONFIGURATION", "configured entity name must be simple or library-qualified", name.loc);
        return nullptr;
    }
    if (const auto* units = library(lib))
        if (const auto it = units->entities.find(name.ident.key); it != units->entities.end())
            return it->second;
    error("VHDL-CONFIGURATION", "entity '" + lib + "." + name.ident.text +
                                   "' in configuration specification not found", name.loc);
    return nullptr;
}

Scope* Elaborator::bindingScope(const Scope::ComponentBinding& binding, const Scope& local) {
    Scope* scope = newScope(binding.actualScope, binding.component->display + " binding");
    scope->names = local.names;
    scope->order = local.order;
    return scope;
}

std::pair<const DesignUnit*, const DesignUnit*> Elaborator::configurationTarget(const DesignUnit& declaration) {
    const std::string& lib = declaration.library;
    const auto& qualifier = declaration.configurationEntityLibrary;
    if (!qualifier.empty() && qualifier.key != "work" && qualifier.key != lib) {
        error("VHDL-CONFIGURATION", "the configuration and its entity must be in the same library", qualifier.loc);
        return {};
    }
    const auto* units = library(lib);
    if (!units)
        return {};
    const auto it = units->entities.find(declaration.entity.key);
    if (it == units->entities.end()) {
        error("VHDL-CONFIGURATION", "configuration '" + declaration.name.text + "' has no entity '" +
                                       lib + "." + declaration.entity.text + "'", declaration.entity.loc);
        return {};
    }
    const auto* entity = it->second;
    const auto* architecture = namedArchitecture(*entity, declaration.configuration->label.key);
    if (!architecture) {
        error("VHDL-CONFIGURATION", "entity '" + entity->name.text + "' has no architecture '" +
                                       declaration.configuration->label.text + "'", declaration.configuration->label.loc);
        return {};
    }
    if (!configurationMatchesArchitecture({&declaration, declaration.configuration.get()}, *architecture))
        return {};
    return {entity, architecture};
}

bool Elaborator::configurationMatchesArchitecture(ConfigurationSelection selection, const DesignUnit& architecture) {
    if (!selection.block)
        return true;
    const auto& block = *selection.block;
    const auto& qualifier = block.library;
    const auto& libraryName = qualifier.key == "work" ? selection.declaration->library : qualifier.key;
    if (block.selector || (!qualifier.empty() && libraryName != architecture.library) ||
        block.label.key != architecture.name.key) {
        error("VHDL-CONFIGURATION", "block configuration '" + block.label.text +
                                       "' does not name the bound architecture '" + architecture.name.text + "'", block.loc);
        return false;
    }
    return true;
}

Scope* Elaborator::applyConfiguration(ConfigurationSelection selection, Scope& scope,
                                       const std::vector<StmtPtr>& stmts) {
    if (!selection.block)
        return nullptr;
    const auto& declaration = *selection.declaration;
    const auto& block = *selection.block;
    Scope* actuals = newScope(root, declaration.name.text);
    applyContext(*actuals, declaration.context, declaration.library);
    Ctx ctx;
    ctx.scope = actuals;
    for (const auto& item : declaration.decls)
        if (item->kind == DeclKind::Use)
            declare(*actuals, *item, ctx);
    actuals->parent = &scope;
    // Carry configuration-language imports across external blocks. The
    // configured architecture supplies the design-language declarations.
    std::vector<const BlockConfiguration*> ancestors;
    for (const auto* entry = &block; entry; entry = entry->parent)
        ancestors.push_back(entry);
    for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it)
        elaborateDeclarativePart(*actuals, (*it)->uses, ctx);

    std::map<const Symbol*, const ConfigurationSpec*> catchAll;
    for (const auto& item : block.components) {
        const Symbol* component = resolveComponent(*item->component, ctx);
        if (!component) {
            error("VHDL-CONFIGURATION", "configuration does not name a declared component", item->component->loc);
            continue;
        }
        if (const auto earlier = catchAll.find(component); earlier != catchAll.end()) {
            error("VHDL-CONFIGURATION", "the all or others configuration must be last for component '" +
                                           component->display + "'", item->loc,
                  {"earlier configuration at " + toString(srcLoc(earlier->second->loc))});
            continue;
        }
        if (item->selection != ConfigurationSpec::Selection::Labels)
            catchAll.emplace(component, item.get());
        scope.componentBindings.push_back({component, item.get(), actuals, &declaration});
    }

    std::set<std::pair<std::string, std::string>> selected;
    for (const auto& entry : block.blocks) {
        const auto it = std::ranges::find_if(stmts, [&](const StmtPtr& stmt) {
            return stmt->label.key == entry->label.key;
        });
        const Stmt* stmt = it == stmts.end() ? nullptr : it->get();
        if (!stmt || !entry->library.empty()) {
            error("VHDL-CONFIGURATION", "no block or generate named '" + entry->label.text + "' in this region",
                  entry->loc);
            continue;
        }
        if (stmt->kind == StmtKind::ForGenerate)
            continue; // check static ranges with the actual iteration range

        const Expr* selector = entry->selector.get();
        bool valid = stmt->kind == StmtKind::Block && !selector;
        if (stmt->kind == StmtKind::IfGenerate) {
            valid = selector ? selector->kind == ExprKind::Simple &&
                                   std::ranges::any_of(stmt->branches, [&](const IfBranch& branch) {
                                       return branch.altLabel.key == selector->ident.key;
                                   })
                             : !stmt->branches.empty() && stmt->branches.front().altLabel.empty();
        }
        if (stmt->kind == StmtKind::CaseGenerate)
            valid = selector && selector->kind == ExprKind::Simple &&
                    std::ranges::any_of(stmt->caseAlts, [&](const CaseAlt& alt) {
                        return alt.altLabel.key == selector->ident.key;
                    });
        if (!valid) {
            error("VHDL-CONFIGURATION", "invalid block or generate selector for '" + entry->label.text + "'",
                  entry->loc);
        }
        else if (!selected.emplace(stmt->label.key, selector ? selector->ident.key : std::string{}).second) {
            error("VHDL-CONFIGURATION", "overlapping block configurations for '" + entry->label.text + "'", entry->loc);
        }
    }
    return actuals;
}

ConfigurationSelection Elaborator::nestedConfiguration(ConfigurationSelection selection, const Stmt& stmt,
                                                      const Ident* alternative, bool allowUnselected) {
    if (selection.block)
        for (const auto& entry : selection.block->blocks)
            if (entry->label.key == stmt.label.key && entry->library.empty() &&
                (entry->selector ? alternative && !alternative->empty() &&
                                       entry->selector->kind == ExprKind::Simple &&
                                       entry->selector->ident.key == alternative->key
                                 : allowUnselected))
                return {selection.declaration, entry.get()};
    return {};
}

std::vector<std::pair<const BlockConfiguration*, IntRange>> Elaborator::indexedConfigurations(
    const BlockConfiguration& block, const Stmt& stmt, Scope& scope, const IntRange& range, const Type* indexType) {
    std::vector<std::pair<const BlockConfiguration*, IntRange>> selected;
    Ctx ctx;
    ctx.scope = &scope;
    ctx.constOnly = true;
    for (const auto& entry : block.blocks) {
        if (entry->label.key != stmt.label.key || !entry->library.empty())
            continue;
        std::optional<IntRange> indices = range;
        if (const auto* selector = entry->selector.get()) {
            const bool isRange = selector->kind == ExprKind::Range || selector->kind == ExprKind::Subtype ||
                                 (selector->kind == ExprKind::Attribute &&
                                  (selector->ident.key == "range" || selector->ident.key == "reverse_range"));
            const auto candidates = selector->kind == ExprKind::Simple || selector->kind == ExprKind::Selected
                ? resolveName(*selector, ctx, true) : std::vector<Symbol*>{};
            if (isRange || (!candidates.empty() && candidates.front()->kind == SymKind::Type)) {
                const Type* type = nullptr;
                indices = discreteRange(*selector, ctx, &type);
                if (type && indexType && &type->baseType() != &indexType->baseType()) {
                    error("VHDL-CONFIGURATION", "generate selector has a different index type", selector->loc);
                    continue;
                }
            }
            else if (const auto index = constInt(*selector, ctx, indexType)) {
                indices = IntRange{*index, *index, true};
            }
            else {
                error("VHDL-CONFIGURATION", "generate selector must be static", selector->loc);
                continue;
            }
        }
        if (!indices || indices->isNull())
            continue;
        if (!range.contains(indices->low()) || !range.contains(indices->high())) {
            error("VHDL-CONFIGURATION", "configuration index for '" + stmt.label.text + "' is out of range", entry->loc);
            continue;
        }
        if (std::ranges::any_of(selected, [&](const auto& earlier) {
                return earlier.second.low() <= indices->high() && indices->low() <= earlier.second.high();
            })) {
            error("VHDL-CONFIGURATION", "overlapping block configurations for '" + stmt.label.text + "'", entry->loc);
            continue;
        }
        selected.emplace_back(entry.get(), *indices);
    }
    return selected;
}

} // namespace opencdc::vhdl
