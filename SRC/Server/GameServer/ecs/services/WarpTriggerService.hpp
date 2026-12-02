#pragma once
#include "../map/MapActivityHandle.hpp"
#include "../map/MapHandles.hpp"
#include <entt/entt.hpp>
#include <cstdint>
#include <optional>

namespace ecs::warp_trigger {
struct State {
    static constexpr bool in_place_delete = true;
    activity::Handle task;
    map::MapHandle source;
    bool closing{};
};
struct Snapshot {
    entt::entity actor{entt::null};
    activity::Handle task;
    map::MapHandle source;
    int32_t mapIndex{};
};
bool Start(entt::entity actor);
void Stop(entt::entity actor);
std::optional<Snapshot> Read(entt::entity actor);
bool Current(const Snapshot& snapshot);
}
