#pragma once
#include "PersistentItems.hpp"

namespace auriga::item
{
// GM issuance uses the ordinary durable inventory transaction. Overrides are
// explicit and restricted to non-stackable equipment; drops/rewards never opt in.
inline constexpr std::uint16_t GmItemGrantOutcome = 0x474d;
struct GmItemCustomization
{
    std::optional<InstanceAttributes> attributes;
    std::optional<std::array<StoneSocketSlot, EquipmentStoneSockets>> stones;
    std::optional<AccessorySocketState> accessory;
    bool Empty() const noexcept { return !attributes && !stones && !accessory; }
};
bool ValidateGmItemCustomization(const ItemCatalog&, ItemKey, const GmItemCustomization&);
bool ValidateGmItemGrantCommit(const ItemCatalog&, const ItemCommit&);
std::expected<ItemCommit, ItemPersistenceError> MakeGmItemGrantCommit(const ItemCatalog&,
    std::array<std::uint8_t,16> operationId, ItemOwnerFence,
    std::span<const ItemStorageLayout>, std::span<const PersistentItem>, const ItemGrant&,
    std::span<const ItemInstanceId>, const GmItemCustomization&);
}
