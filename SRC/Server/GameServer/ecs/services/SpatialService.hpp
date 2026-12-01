#pragma once

#include <functional>

#include <entt/entt.hpp>

#include "../map/MapHandles.hpp"

namespace ecs::SpatialService {

// Commit ECS membership; call UpdateSectree after installing spawn state.
bool InsertEntity(entt::registry& reg, entt::entity e, uint32_t mapIndex, int32_t x, int32_t y, int32_t z);
void RemoveEntity(entt::registry& reg, entt::entity e);
void UpdateSectree(entt::registry& reg, entt::entity e);

void ForEachAround(entt::registry& reg, entt::entity source, int32_t range, const std::function<void(entt::entity)>& callback);
map::SectorHandle Owner(const entt::registry& reg, entt::entity e);
void ForEachInMap(entt::registry& reg, uint32_t mapIndex, const std::function<void(entt::entity)>& callback);

} // namespace ecs::SpatialService
