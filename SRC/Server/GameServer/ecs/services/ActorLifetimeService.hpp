#pragma once
#include "../map/MapActivityHandle.hpp"
#include "../map/MapHandles.hpp"
#include <entt/entt.hpp>
#include <array>
#include <cstdint>
#include <optional>

namespace ecs::actor_lifetime {
enum class Kind : uint8_t { Idle, Ore, Campfire };
struct Slot {
    activity::Handle task;
    map::MapHandle source;
    int32_t mapIndex{};
    bool closing{};
    bool operator==(const Slot&) const = default;
};
struct State {
    static constexpr bool in_place_delete = true;
    std::array<Slot,3> slots;
    bool removing{};
};
struct Snapshot {
    entt::entity actor{entt::null};
    Kind kind{};
    activity::Handle task;
    map::MapHandle source;
    int32_t mapIndex{};
};
bool StartIdle(entt::entity actor);
bool StartOre(entt::entity actor);
bool StartCampfire(entt::entity actor);
void Stop(entt::entity actor);
void Stop(entt::entity actor,Kind kind);
std::optional<Snapshot> Read(entt::entity actor,Kind kind);
bool Current(const Snapshot& snapshot);
}
