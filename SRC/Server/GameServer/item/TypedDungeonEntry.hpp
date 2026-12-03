#pragma once
#include <entt/entity/entity.hpp>
#include <cstdint>
#include <item/DungeonEntryState.hpp>
#include <functional>
#include <optional>
#include <string_view>
struct lua_State;
struct TypedDungeonEntryPlan {
    entt::entity dungeon = entt::null;
    int32_t x = 0, y = 0; // world cells, as accepted by Join_Coords
    std::function<void(entt::entity)> beforeWarp;
    std::function<void(entt::entity)> entered;
    std::function<void()> handedOff;
    std::function<void()> start;
    std::function<void()> cancel;
    bool Dispatch(entt::entity member, int32_t origin) const;
    bool PublishFree(entt::entity leader) const;
};
struct TypedDungeonQuestEntry
{
    lua_State* coroutine = nullptr;
    std::string_view alternateTicket;
    std::function<void(bool)> completed;
};
bool HasTypedDungeonInventory(entt::entity);
bool TypedDungeonEntryPending(entt::entity);
void CancelTypedDungeonPreflight(entt::entity);
std::uint64_t TypedDungeonTicketCount(entt::entity,std::string_view code);
// The caller supplies the existing authored level/cooldown rules and prepares
// an empty dungeon only after all unspent entry tickets have been reserved.
bool BeginTypedDungeonEntry(entt::entity,std::string_view gate,std::string_view ticketCode,std::uint32_t units,
 std::function<bool(entt::entity)> eligible,std::function<std::optional<TypedDungeonEntryPlan>()> preflight,
 TypedDungeonQuestEntry quest = {});
namespace auriga::item::runtime {bool DeferDungeonEntryLogin(std::uint32_t,std::function<void()>);}

// These hooks are called on the map owner thread. A reservation identifies one
// incarnation of a paid run even when its integer map index is later recycled.
std::optional<auriga::item::DungeonEntryDestination> PendingDungeonArrival(uint32_t pid, int32_t mapIndex);
bool ValidateTypedDungeonHandoff(entt::entity character, int32_t targetMap,
                                const std::optional<auriga::item::DungeonEntryDestination>& liveOffer);
bool TypedDungeonMapAdmits(uint32_t pid, int32_t mapIndex);
void AbandonTypedDungeonArrival(uint32_t pid, const auriga::item::DungeonEntryDestination& destination);
void ResolveTypedDungeonArrival(entt::entity character, const auriga::item::DungeonEntryDestination& destination,
                                bool arrived, std::function<void(bool)> done);
