#include "../../core/stdafx.h"
#include "MapActivityService.hpp"
#include "MapWorld.hpp"
#include <algorithm>
#include <limits>

namespace ecs {
int64_t MapActivityDeadline(int64_t delay) {
    auto* world = MapWorld::instance_ptr();
    const auto now = std::max<int64_t>(thecore_heart ? thecore_pulse() : 0,
        world ? world->Activities().Pulse() : 0);
    delay = std::max<int64_t>(1, delay);
    return now > std::numeric_limits<int64_t>::max() - delay
        ? std::numeric_limits<int64_t>::max() : now + delay;
}
void UpdateMapActivities(int64_t pulse) {
    auto* world = MapWorld::instance_ptr();
    if (!world) return;
    world->Activities().Update(pulse, [world](const activity::Payload& task) {
        if (task.owner != entt::null && !g_registry.valid(task.owner)) return false;
        const auto& maps = world->MapRuntime();
        return !task.map || (maps.Valid(task.map) && !maps.IsDraining(task.map));
    });
}
void ClearMapActivities() {
    if (auto* world = MapWorld::instance_ptr()) world->Activities().Clear();
}
}
