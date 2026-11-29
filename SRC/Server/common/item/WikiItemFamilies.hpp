#pragma once
#include "ItemCatalog.hpp"
#include "WikiCatalogPolicy.hpp"
#include <set>

namespace auriga::item
{
// Imported exact states can have distinct native keys. Only unambiguous native
// +N -> +(N+1) recipe edges join them; transformations back to +0 stay separate.
inline std::map<ItemKey, ItemKey> WikiItemFamilies(const ItemCatalog& catalog)
{
    std::map<ItemKey, std::set<ItemKey>> predecessors, successors;
    for (const auto& recipe : catalog.RefinementRecipes())
    {
        if (recipe.source == recipe.target || recipe.source.Category() != recipe.target.Category() ||
            std::uint32_t{recipe.sourceLevel} + 1 != recipe.targetLevel) continue;
        const auto* a = catalog.Find(recipe.source); const auto* b = catalog.Find(recipe.target);
        if (!a || !b || a->base.retired || b->base.retired || a->category.index() != b->category.index() ||
            !IsWikiPublishedCode(a->base.contentCode) || !IsWikiPublishedCode(b->base.contentCode)) continue;
        const auto* from = catalog.FindRefinement(a->base.refinementProfile);
        const auto* to = catalog.FindRefinement(b->base.refinementProfile);
        if (!from || !to || to->Data().kind != RefinementKind::ExactState ||
            from->Data().maxLevel != recipe.sourceLevel || to->Data().maxLevel != recipe.targetLevel) continue;
        const auto* sourceRule = catalog.FindDefinitionRules(recipe.source, recipe.sourceLevel);
        const auto* targetRule = catalog.FindDefinitionRules(recipe.target, recipe.targetLevel);
        if ((sourceRule && !sourceRule->available) || (targetRule && !targetRule->available)) continue;
        predecessors[recipe.target].insert(recipe.source); successors[recipe.source].insert(recipe.target);
    }
    std::map<ItemKey, ItemKey> parents, roots;
    for (const auto& [target, candidates] : predecessors)
        if (candidates.size() == 1 && successors[*candidates.begin()].size() == 1)
            parents.emplace(target, *candidates.begin());
    for (const auto& [key, entry] : catalog.Entries())
    {
        auto root = key;
        // Levels strictly decrease, so cycles cannot occur in this graph.
        while (parents.contains(root)) root = parents.at(root);
        roots.emplace(key, root);
    }
    return roots;
}
}
