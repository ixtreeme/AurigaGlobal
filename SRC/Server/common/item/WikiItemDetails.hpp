#pragma once
#include "TypedItemDetails.hpp"
#include "WikiItemFamilies.hpp"
#include <algorithm>

namespace auriga::item
{
// Wiki GC205 v2 suffix: available levels {native key, level, displayed level}, followed
// by the canonical GC227 metadata packet. Inventory and Wiki share stat resolution.
inline std::expected<std::vector<std::byte>, TypedInventoryWireError> EncodeWikiItemDetails(
    const ItemCatalog& catalog, ItemKey key)
{
    const auto* entry = catalog.Find(key);
    const auto* profile = entry ? catalog.FindRefinement(entry->base.refinementProfile) : nullptr;
    if (!profile || entry->base.retired) return std::unexpected(TypedInventoryWireError::MissingCatalogItem);
    std::vector<ItemGrant> states;
    const auto families = WikiItemFamilies(catalog);
    const auto root = families.at(key);
    std::vector<std::byte> bytes;
    const auto put = [&](std::uint64_t value, unsigned width) {
        for (unsigned i = 0; i < width; ++i) bytes.push_back(std::byte((value >> (8 * i)) & 255));
    };
    put(0, 2);
    for (const auto& [member, family] : families)
    {
        if (family != root) continue;
        const auto* base = catalog.Find(member);
        const auto* refinement = catalog.FindRefinement(base->base.refinementProfile);
        for (const auto& level : refinement->Data().levels)
        {
            const auto* rule = catalog.FindDefinitionRules(member, level.level);
            if (rule && !rule->available) continue;
            states.push_back(ItemGrant{member, level.level, 1});
        }
    }
    std::ranges::sort(states, [](const auto& a, const auto& b) { return a.refinementLevel < b.refinementLevel; });
    for (const auto& state : states)
    {
        const auto* rule = catalog.FindDefinitionRules(state.key, state.refinementLevel);
        const auto display = std::uint32_t{state.refinementLevel} + (rule ? rule->displayRefinementOffset : 0);
        if (states.size() > 4096 || display > 65535) return std::unexpected(TypedInventoryWireError::TooLarge);
        put(static_cast<std::uint16_t>(state.key.Category()), 2); put(state.key.LocalId(), 4);
        put(state.refinementLevel, 2); put(display, 2);
    }
    bytes[0] = std::byte(states.size() & 255); bytes[1] = std::byte(states.size() >> 8);
    const auto details = EncodeTypedItemDetails(catalog, {}, false, states);
    if (!details) return std::unexpected(details.error());
    if (bytes.size() + 4 + details->size() + 19 > (1u << 20)) return std::unexpected(TypedInventoryWireError::TooLarge);
    put(details->size(), 4);
    bytes.insert(bytes.end(), details->begin(), details->end());
    return bytes;
}
}
