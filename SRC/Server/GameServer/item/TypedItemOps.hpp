#pragma once
// Player-requested typed item operations (item system F4 C3, IC-034).
//
// The game thread builds the complete commit from the character's current
// typed state with the pure domain builders, hands it to the item store and
// applies the reloaded, authoritative state when the store answers. One
// operation per character at a time; the client always gets the result as a
// fresh GC_TYPED_INVENTORY snapshot (also after a refusal).
#include <cstdint>
#include <expected>
#include <functional>
#include <entt/entity/fwd.hpp>
#include <item/PersistentItems.hpp>
#include <item/GmItemGrant.hpp>

void RequestTypedItemMove(entt::entity character, std::uint64_t itemId, std::uint8_t storageKind, std::uint64_t storageId, std::uint32_t cell);
// CG_TYPED_ITEM_MOVE (225) payload; false when the packet is malformed.
bool HandleTypedItemMovePacket(entt::entity character, const char* data);
void HandleTypedStackSplitPacket(entt::entity character, const char* data);
// Uses one typed item (F4 C5): instant recovery consumables so far. The item
// is spent through the store first; the healing follows its success.
void RequestTypedItemUse(entt::entity character, std::uint64_t itemId);
// CG_TYPED_ITEM_USE (226) payload.
bool HandleTypedItemUsePacket(entt::entity character, const char* data);
// Existing quest dialog answers, bound to the native item instance/session.
bool HandleTypedQuestAnswer(entt::entity character, std::uint8_t answer);
// Refines one typed inventory item with one catalog recipe at a normal smith
// (F4 C6). recipeId 0 picks the only recipe of the item's state. The store
// commits the item, the materials and the Gold wallet in one transaction.
void RequestTypedItemRefine(entt::entity character, std::uint64_t itemId, std::uint32_t recipeId, std::uint32_t npcVid);
// CG_TYPED_ITEM_REFINE (227) payload.
bool HandleTypedItemRefinePacket(entt::entity character, const char* data);
// Gives new units of one item state to the character's inventory (F4 C7a):
// the path drops, purchases and rewards take. The new items' IDs come from the
// store's reserved pool. Nothing is queued when it is refused. Once queued,
// `done` (if any) learns the confirmed write result even after logout. An
// unknown COMMIT stays pending while the store reconciles its original receipt.
enum class TypedGrantRefusal { NotEnabled, Busy, Invalid, NoRoom, NoIds };
std::expected<void, TypedGrantRefusal> RequestTypedItemGrant(entt::entity character, const auriga::item::ItemGrant& grant,
	std::function<void(bool written)> done = {});
std::expected<void, TypedGrantRefusal> RequestTypedGmItemGrant(entt::entity character, const auriga::item::ItemGrant&,
    const auriga::item::GmItemCustomization&, std::function<void(bool written)> done);
