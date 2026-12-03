#pragma once
#include "../map/MapRuntime.hpp"
#include <cstddef>
#include <functional>

namespace ecs::map_population {
using Dispose = std::function<void(entt::entity)>;

// Stateless map-generation queries over the existing ECS membership snapshot.
// Count preserves the historical monster-type policy, including monster pets.
size_t CountMonsters(const map::Runtime& maps, const entt::registry& actors, map::MapHandle map);
// Purge revalidates each saved actor's sector placement before disposal. The
// callback may destroy/transfer actors or retire/replace the map. Newly created
// actors and replacement map generations are outside the captured traversal.
void PurgeMonsters(const map::Runtime& maps, const entt::registry& actors, map::MapHandle map, const Dispose& dispose);
void PurgeStones(const map::Runtime& maps, const entt::registry& actors, map::MapHandle map, const Dispose& dispose);

// Production binding supplies the authoritative world/actors and native
// character disposal. No integer lookup or parallel population index exists.
size_t CountMonsters(map::MapHandle map);
void PurgeMonsters(map::MapHandle map);
void PurgeStones(map::MapHandle map);
}
