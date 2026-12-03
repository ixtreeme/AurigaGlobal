#pragma once
#include "../map/MapHandles.hpp"
#include "../map/TerrainRegion.hpp"
#include <entt/entt.hpp>
#include <optional>

namespace ecs::building_collision {
struct Handle {
    entt::entity entity{entt::null};
    explicit operator bool() const { return entity != entt::null; }
    bool operator==(const Handle&) const = default;
};
// Non-spatial ownership survives raw destruction of the building. Only the
// service changes queue/lifetime fields; the actor's Link never owns collision.
struct State {
    static constexpr bool in_place_delete = true;
    entt::entity building{entt::null};
    map::MapHandle map;
    map::TerrainRegionRect region;
    uint32_t flags{};
    Handle previous, next;
    bool applied{}, pending{}, applying{}, releaseRequested{}, linked{}, removing{}, counted{}, releasing{};
};
struct Link { Handle lease; };

// Controlled external leaves use TerrainRegion's strong atomic contract:
// false/exception means no terrain changed; true means the whole write committed.
// Null pointers select the real production TerrainRegion operations.
using Operation = bool (*)(map::MapHandle, const map::TerrainRegionRect&, uint32_t);
struct Operations { Operation set{}, remove{}; };
void Configure(Operations operations = {});

bool Apply(entt::entity building, map::MapHandle map, const map::TerrainRegionRect& region, uint32_t flags);
// A failed removal detaches the actor but retains its independent ECS lease.
// Enqueueing that already allocated lease does not allocate or create a timer.
bool Release(entt::entity building);
// Admission retries only pending cleanup for this map, including forced/altar
// construction. Old cleanup must finish before new collision can occupy it.
bool CanPlace(map::MapHandle map);
void Retry();
Handle Find(entt::entity building);
std::optional<State> Read(Handle lease);
// Explicit service teardown attempts every lease. Active failed cleanup remains
// owned and returns false; retired/draining source maps discard their old lease.
bool Clear();
}
