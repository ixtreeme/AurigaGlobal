#include "../../core/stdafx.h"
#include "MapWarpService.hpp"
#include "MapActivityService.hpp"
#include "MapWorld.hpp"
#include "../SpatialHelpers.hpp"
#include "../AIHelpers.hpp"
#include "../CharacterAccessors.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../systems/MovementSystem.hpp"
#include "../../world/start_position.h"

namespace ecs {
namespace {
int64_t VillageWarp(activity::Handle taskHandle, const activity::Payload& task) {
    auto* world = MapWorld::instance_ptr();
    if (!world) return 0;
    auto visit = [world, taskHandle, source = task.map](entt::entity actor) {
        if (!world->Activities().Valid(taskHandle) || !world->MapRuntime().Valid(source) || world->MapRuntime().IsDraining(source)) return;
        if (!ecs::IsCharacter(actor) || !PlayerRuntime::IsPC(actor)) return;
        const auto empire = PlayerRuntime::GetEmpire(actor);
        if (empire < 1 || empire > 3) return;
        MovementSystem::WarpSet(actor, g_start_position[empire][0], g_start_position[empire][1]);
    };
    ecs::ForEachInMap(g_registry, task.map, visit);
    return 0;
}
}
activity::Handle QueueVillageWarp(map::MapHandle source, int64_t delay) {
    auto* world = MapWorld::instance_ptr();
    if (!world || !world->MapRuntime().Valid(source) || world->MapRuntime().IsDraining(source)) return {};
    activity::Payload task; task.map = source;
    return world->Activities().Schedule(task, MapActivityDeadline(delay), VillageWarp);
}
}
