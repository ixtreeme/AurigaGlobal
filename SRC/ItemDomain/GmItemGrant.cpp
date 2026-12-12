#include <item/GmItemGrant.hpp>
#include <item/ItemCatalog.hpp>
#include <algorithm>

namespace auriga::item
{
bool ValidateGmItemCustomization(const ItemCatalog& c, ItemKey key, const GmItemCustomization& options)
{
    const auto* entry = c.Find(key);
    if (!entry || entry->base.retired || !SupportsPersistentGrant(c, *entry)) return false;
    if (options.Empty()) return true;
    if (entry->base.maxStack != 1 || !(std::holds_alternative<ItemWeaponRow>(entry->category) ||
        std::holds_alternative<ItemArmorRow>(entry->category) || std::holds_alternative<ItemAccessoryRow>(entry->category) ||
        std::holds_alternative<ItemCostumeRow>(entry->category))) return false;
    if (options.attributes)
    {
        if (!ValidateInstanceAttributes(c, key, *options.attributes) || options.attributes->lockedSlot) return false;
        const auto* profile = c.FindItemAttributes(key);
        // GM choices use the catalog's published values, never arbitrary stats.
        for (std::size_t slot = 0; slot < AttributeSlots; ++slot)
        {
            const auto& bonus = options.attributes->slots[slot];
            if (!bonus) continue;
            const auto pool = slot < 5 ? AttributePool::Normal : slot < 7 ? AttributePool::Rare : AttributePool::Extra;
            if (!profile || !std::ranges::any_of(profile->candidates, [&](const auto& candidate) {
                return candidate.pool == pool && candidate.bonus == bonus->bonus &&
                    std::ranges::any_of(candidate.values, [&](const auto& value) { return value.value == bonus->valueScaled; });
            })) return false;
        }
    }
    if (options.stones && !ValidateEquipmentStoneSockets(c, key, *options.stones)) return false;
    if (options.stones)
        for (const auto& slot : *options.stones)
            if (slot.stone && (c.Find(*slot.stone)->base.retired ||
                (c.FindDefinitionRules(*slot.stone, slot.refinementLevel) &&
                 !c.FindDefinitionRules(*slot.stone, slot.refinementLevel)->available))) return false;
    if (options.accessory)
    {
        const auto* row = std::get_if<ItemAccessoryRow>(&entry->category);
        const auto* profile = row && row->socketProfile ? c.FindAccessorySocket(*row->socketProfile) : nullptr;
        if (!profile || !ValidateAccessorySocketState(*profile, *options.accessory)) return false;
    }
    return true;
}

bool ValidateGmItemGrantCommit(const ItemCatalog& c, const ItemCommit& commit)
{
    if (commit.outcomeCode != GmItemGrantOutcome) return true;
    if (commit.kind != ItemOperationKind::Grant || commit.owners.size() != 1 || commit.items.empty() ||
        !commit.wallets.empty() || commit.result.size() != 4 || commit.result[0] != static_cast<std::uint8_t>(ItemOperationKind::Grant) ||
        commit.result[1] != 'G' || commit.result[2] != 'M' || !commit.result[3] || commit.result[3] > 7) return false;
    const auto flags = commit.result[3];
    const auto& first = commit.items.front().after;
    for (const auto& change : commit.items)
    {
        const auto& item = change.after;
        if (change.before || item.count != 1 || item.owner != commit.owners.front().owner ||
            item.key != first.key || item.refinementLevel != first.refinementLevel ||
            ((flags & 1) && item.attributes != first.attributes) || ((flags & 2) && item.stones != first.stones) || ((flags & 4) && item.accessory != first.accessory) ||
            !item.placement || item.placement->kind != ItemStorageKind::Inventory) return false;
        GmItemCustomization options;
        if (flags & 1) options.attributes = item.attributes;
        const auto* entry = c.Find(item.key);
        if (!entry) return false;
        if (flags & 2) options.stones = item.stones;
        if (flags & 4) { if (!item.accessory) return false; options.accessory = item.accessory; }
        if (!ValidateGmItemCustomization(c, item.key, options)) return false;
    }
    return true;
}

std::expected<ItemCommit, ItemPersistenceError> MakeGmItemGrantCommit(const ItemCatalog& c,
    std::array<std::uint8_t,16> operationId, ItemOwnerFence owner,
    std::span<const ItemStorageLayout> storages, std::span<const PersistentItem> items,
    const ItemGrant& grant, std::span<const ItemInstanceId> ids, const GmItemCustomization& options)
{
    if (!ValidateGmItemCustomization(c, grant.key, options) || (!options.Empty() && (grant.tryMagic || grant.magicChanceBp))) return std::unexpected(ItemPersistenceError::InvalidAttributes);
    auto commit = MakeGrantCommit(c, operationId, owner, storages, items, grant, ids);
    if (!commit || options.Empty()) return commit;
    for (auto& change : commit->items)
    {
        if (change.before) return std::unexpected(ItemPersistenceError::InvalidChange);
        if (options.attributes) change.after.attributes = *options.attributes;
        if (options.stones) change.after.stones = *options.stones;
        if (options.accessory) change.after.accessory = *options.accessory;
    }
    commit->outcomeCode = GmItemGrantOutcome;
    commit->result = {static_cast<std::uint8_t>(ItemOperationKind::Grant), 'G', 'M',
        static_cast<std::uint8_t>((options.attributes ? 1 : 0) | (options.stones ? 2 : 0) | (options.accessory ? 4 : 0))};
    if (auto valid = ValidateItemCommit(c, *commit); !valid) return std::unexpected(valid.error());
    return commit;
}
}
