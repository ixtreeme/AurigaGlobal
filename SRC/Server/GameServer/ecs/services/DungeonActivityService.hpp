#pragma once
#include "MapActivityService.hpp"
#include <unordered_map>

namespace ecs {
struct DungeonActivitySlots {
    std::unordered_map<uint32_t, activity::Handle> values;
};
activity::Handle ScheduleDungeonActivity(entt::entity dungeon, uint32_t slot, int64_t delay,
    activity::Runtime::Callback callback, std::array<int64_t,6> values = {});
bool CancelDungeonActivity(entt::entity dungeon, uint32_t slot);
bool IsDungeonActivityCurrent(activity::Handle handle, const activity::Payload& task);
bool DungeonMapCurrent(entt::entity dungeon, map::MapHandle map);
bool CompleteDungeonRun(entt::entity dungeon);
void ForEachDungeonPC(entt::entity dungeon, const std::function<void(entt::entity)>& visitor);
}
