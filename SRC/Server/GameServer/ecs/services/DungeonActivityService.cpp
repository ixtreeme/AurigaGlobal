#include "../../core/stdafx.h"
#include "DungeonActivityService.hpp"
#include "MapWorld.hpp"
#include "../../dungeon/dungeon.h"
#include "../../mission_pass/MissionPassEvents.hpp"
#include "../SpatialHelpers.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"

namespace ecs {
namespace {
void FinishDungeonActivity(activity::Handle handle, const activity::Payload& task) {
    auto* slots = g_registry.valid(task.owner) ? g_registry.try_get<DungeonActivitySlots>(task.owner) : nullptr;
    if (!slots) return;
    const auto found = slots->values.find(task.kind);
    if (found != slots->values.end() && found->second == handle) slots->values.erase(found);
}
}
bool DungeonMapCurrent(entt::entity dungeon, map::MapHandle map) {
    MapWorld::instance().MapRuntime().RequireOwner();
    const auto* state = DungeonSystem::Find(dungeon);
    return state && state->mapHandle == map && DungeonSystem::IsValid(dungeon);
}
bool CompleteDungeonRun(entt::entity dungeon) {
    MapWorld::instance().MapRuntime().RequireOwner(); map::queries::RequireMutable();
    if (!DungeonSystem::IsValid(dungeon)) return false;
    const auto* state = DungeonSystem::Find(dungeon);
    const auto map = state->mapHandle; const auto index = state->mapIndex;
    AurigaMissionPass::Events::Complete(map,index);
    return DungeonMapCurrent(dungeon,map);
}
void ForEachDungeonPC(entt::entity dungeon, const std::function<void(entt::entity)>& visitor) {
    MapWorld::instance().MapRuntime().RequireOwner();
    const auto* state = DungeonSystem::Find(dungeon);
    if (!state || !visitor) return;
    const auto map = state->mapHandle;
    auto visit = [&](entt::entity actor) {
        if (DungeonMapCurrent(dungeon, map) && PlayerRuntime::IsPC(actor)) visitor(actor);
    };
    if (DungeonMapCurrent(dungeon, map)) ecs::ForEachInMap(g_registry, map, visit);
}
bool IsDungeonActivityCurrent(activity::Handle handle, const activity::Payload& task) {
    MapWorld::instance().MapRuntime().RequireOwner();
    const auto* dungeon = DungeonSystem::Find(task.owner);
    const auto* slots = dungeon ? g_registry.try_get<DungeonActivitySlots>(task.owner) : nullptr;
    if (!dungeon || dungeon->mapHandle != task.map || !slots) return false;
    const auto found = slots->values.find(task.kind);
    return found != slots->values.end() && found->second == handle && DungeonSystem::IsValid(task.owner);
}
bool CancelDungeonActivity(entt::entity dungeon, uint32_t slot) {
    map::queries::RequireMutable();
    if (auto* world = MapWorld::instance_ptr()) world->MapRuntime().RequireOwner();
    auto* slots = g_registry.valid(dungeon) ? g_registry.try_get<DungeonActivitySlots>(dungeon) : nullptr;
    if (!slots) return false;
    const auto found = slots->values.find(slot);
    if (found == slots->values.end()) return false;
    const auto handle = found->second; slots->values.erase(found);
    if (auto* world = MapWorld::instance_ptr()) world->Activities().Cancel(handle);
    return true;
}
activity::Handle ScheduleDungeonActivity(entt::entity dungeon, uint32_t slot, int64_t delay,
    activity::Runtime::Callback callback, std::array<int64_t,6> values) {
    map::queries::RequireMutable();
    MapWorld::instance().MapRuntime().RequireOwner();
    if (!DungeonSystem::IsValid(dungeon)) return {};
    const auto map = DungeonSystem::Find(dungeon)->mapHandle;
    CancelDungeonActivity(dungeon, slot);
    if (!DungeonSystem::IsValid(dungeon) || DungeonSystem::Find(dungeon)->mapHandle != map) return {};
    if (!g_registry.all_of<DungeonActivitySlots>(dungeon)) {
        const DungeonActivitySlots empty;
        g_registry.storage<DungeonActivitySlots>().push(dungeon,&empty);
    }
    if (!DungeonSystem::IsValid(dungeon) || !g_registry.all_of<DungeonActivitySlots>(dungeon)) return {};
    if (DungeonSystem::Find(dungeon)->mapHandle != map) return {};
    auto& runtime = MapWorld::instance().Activities();
    auto& slots = g_registry.get<DungeonActivitySlots>(dungeon).values;
    if (const auto found = slots.find(slot); found != slots.end()) {
        const auto winner = found->second;
        const auto payload = runtime.Read(winner);
        if (payload && payload->owner == dungeon && payload->map == map && payload->kind == slot) return winner;
        slots.erase(found);
    }
    activity::Payload task; task.map = map; task.owner = dungeon; task.kind = slot; task.values = values;
    const auto handle = runtime.Schedule(task, MapActivityDeadline(delay), std::move(callback), FinishDungeonActivity);
    try { g_registry.get<DungeonActivitySlots>(dungeon).values[slot] = handle; }
    catch (...) { runtime.Cancel(handle); throw; }
    return handle;
}
}
