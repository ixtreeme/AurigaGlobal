#include "stdafx.h"
#include "MapWorld.hpp"
#include "MapWorldHooks.hpp"
#include "../components/ai_components.hpp"
#include "../Registry.hpp"

ecs::MapWorld::MapWorld()
{
    MembershipOps().Configure(MapGameplayHooks());
    spawnOriginConnection_ = g_registry.on_destroy<ecs::RegenOrigin>().connect<&MapWorld::SpawnOriginDestroyed>(*this);
}

ecs::MapWorld::~MapWorld() = default;

void ecs::MapWorld::SpawnOriginDestroyed(entt::registry& actors, entt::entity actor) {
    const auto origin = actors.get<ecs::RegenOrigin>(actor).regen;
    spawnRuntime_.ConfirmLink(origin, actor);
    spawnRuntime_.Release(origin);
}
