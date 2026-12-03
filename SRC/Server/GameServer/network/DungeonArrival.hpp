#pragma once
#include "../ecs/components/transform_components.hpp"
#include <entt/entity/fwd.hpp>
#include <functional>

namespace auriga::item::runtime { struct LoginLoad; }
namespace dungeon_arrival {
void PrepareLogin(entt::entity, int savedMap, ecs::ExitPosition exit);
void InventoryLoaded(entt::entity, const auriga::item::runtime::LoginLoad&);
void QuestLoaded(entt::entity);
bool WaitForLoginState(entt::entity, std::function<void()> resume);
bool ReturningToPublicMap(entt::entity);

// Hold gameplay input while settling the reservation against actual ECS placement.
void Place(entt::entity, int targetMap, std::function<bool()> place, std::function<void()> entered);
}
