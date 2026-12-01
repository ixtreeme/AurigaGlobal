#pragma once
#include "MapHandles.hpp"
#include <memory>
#include <unordered_map>
#include <vector>

class SECTREE;

namespace ecs::map {
class TerrainPage;
// Facades borrow component addresses on the owner thread. EnTT must not move
// another live sector's component when an unrelated sector is retired.
struct SectorMembers {
    static constexpr bool in_place_delete = true;
    std::unordered_map<entt::entity, bool> values; // full entity generation; counted PC
    uint64_t revision{1};
};
struct SectorNeighbor {
    SECTREE* facade{}; // owner-only read cache; kept alive by whole-map draining
    SectorHandle sector;
};
struct SectorNeighborhood {
    static constexpr bool in_place_delete = true;
    std::vector<SectorNeighbor> values;
    // Indices into values, frozen at topology bootstrap to preserve the
    // historical activation callback order without gameplay pointer hashing.
    std::vector<uint32_t> activationOrder;
    uint64_t revision{1};
};
struct SectorActivation {
    static constexpr bool in_place_delete = true;
    int nearbyPlayers{};
    uint64_t revision{1};
};
struct SectorTerrain {
    static constexpr bool in_place_delete = true;
    std::shared_ptr<TerrainPage> attributes;
    uint64_t revision{1};
    bool clone{};
};
struct SectorLifecycle {
    static constexpr bool in_place_delete = true;
    bool destroying{}, closed{};
};

// Standalone/constructing sectors stage their components until map publication.
// Published sectors have no staging copy: the world registry owns all state.
struct SectorStaging {
    SectorMembers members;
    SectorNeighborhood neighborhood;
    SectorActivation activation;
    SectorTerrain terrain;
    SectorLifecycle lifecycle;
};
struct SectorSeed {
    SectorNeighborhood neighborhood;
    SectorTerrain terrain;
};
struct SectorAccess {
    SectorMembers* members{};
    SectorNeighborhood* neighborhood{};
    SectorActivation* activation{};
    SectorTerrain* terrain{};
    SectorLifecycle* lifecycle{};
    explicit operator bool() const { return members != nullptr; }
};

struct SectorSnapshot {
    SectorHandle sector;
    MapHandle map;
    uint64_t membershipRevision{}, neighborhoodRevision{}, activationRevision{};
    std::vector<entt::entity> members;
    std::vector<SectorHandle> neighbors;
    int nearbyPlayers{};
    bool destroying{}, closed{};
};
}
