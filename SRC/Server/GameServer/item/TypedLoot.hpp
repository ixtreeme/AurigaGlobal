#pragma once
// Typed ground loot on this server (item system F4 C7c, IC-035).
//
// Ground item/claim/deadline state belongs to an ECS controller. Its separate
// spatial visual can disappear while pending SQL cleanup remains authoritative.
// Generated loot becomes an item instance on confirmed pickup; inventory drops
// retain their concrete escrow instance until confirmed pickup or expiry.
#include <cstdint>
#include <entt/entity/fwd.hpp>
#include <item/PersistentItems.hpp>

// Puts an item state on the ground at (x, y) on a map. With a claimant the
// loot is theirs for 60 s by default (explicit dungeon claims may be longer,
// never on battle arena maps); it vanishes after 5
// minutes. False when the place is not on a loaded map.
bool DropTypedLoot(const auriga::item::ItemGrant& grant, std::int32_t mapIndex, std::int32_t x, std::int32_t y,
	std::int32_t z, entt::entity claimant,std::uint64_t claimMs=60000);
// A gathered item is visible and collectible only after the gathering write succeeds.
std::uint32_t ReserveTypedLoot(const auriga::item::ItemGrant&, std::int32_t mapIndex, std::int32_t x, std::int32_t y,
    std::int32_t z, entt::entity claimant, std::uint64_t claimMs);
bool ResolveReservedTypedLoot(std::uint32_t vid, bool committed);
bool ReserveTypedCurrencyDrop(const auriga::item::CurrencyDropIntent&);
void PublishTypedCurrencyDrop(const auriga::item::CurrencyDropIntent&);
void CancelTypedCurrencyDrop(const auriga::item::CurrencyDropIntent&);
// CG_ITEM_PICKUP for a typed loot VID. True when the VID is typed loot
// (handled, whatever the outcome); false lets the legacy pickup run.
bool PickupTypedLoot(entt::entity character, std::uint32_t vid);
void CollectNearbyPetLoot(entt::entity owner, entt::entity pet);
// Existing item-domain tick aggregator; ground deadlines are scheduled by ECS.
void TickTypedLoot();
// CG_TYPED_ITEM_DROP (228): concrete inventory instance, 0 means whole stack.
void RequestTypedItemDrop(entt::entity character, std::uint64_t id, std::uint32_t units);
bool HandleTypedItemDropPacket(entt::entity character, const char* data);
