#pragma once

#include <entt/entt.hpp>
#include <cstdint>
#include <map>
#include <span>
#include <thread>
#include <unordered_map>
#include <vector>

class SECTREE;
class SECTREE_MAP;

namespace ecs::map {

// Handles belong to this world registry, never to the character registry.
struct MapHandle {
    entt::entity entity{entt::null};
    uint64_t world{};
    explicit operator bool() const { return entity != entt::null; }
    bool operator==(const MapHandle&) const = default;
};
struct SectorHandle {
    entt::entity entity{entt::null};
    uint64_t world{};
    explicit operator bool() const { return entity != entt::null; }
    bool operator==(const SectorHandle&) const = default;
};

enum class Phase : uint8_t { Active, Draining };
struct Identity { int32_t index{}, sourceIndex{}; };
struct Geometry {
    int32_t baseX{}, baseY{}, width{}, height{}, cellScale{};
    int32_t spawnX{}, spawnY{}, spawnZ{};
    bool operator==(const Geometry&) const = default;
};
struct Lifecycle { Phase phase{Phase::Active}; uint64_t revision{1}; };
struct MapFacade { SECTREE_MAP* value{}; };
struct SectorIdentity { MapHandle map; uint32_t package{}; };
struct SectorFacade { SECTREE* value{}; };
struct SectorIndex { std::map<uint32_t, SectorHandle> values; };
struct SectorBinding { uint32_t package; SECTREE* facade; };

// Value-only metadata may be passed to workers. Resolution and all mutations
// stay on the owner. Future zone ownership must use the same lifetime token.
struct Snapshot {
    MapHandle map;
    Identity identity;
    Geometry geometry;
    Lifecycle lifecycle;
    std::vector<SectorHandle> sectors;
};

class Runtime {
public:
    Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    MapHandle Publish(int32_t index, int32_t sourceIndex, Geometry geometry,
        SECTREE_MAP* facade, std::span<const SectorBinding> sectors);
    MapHandle Find(int32_t index) const;
    bool Valid(MapHandle map) const;
    bool Valid(SectorHandle sector) const;
    SECTREE_MAP* Resolve(MapHandle map) const;
    SECTREE* Resolve(SectorHandle sector) const;
    SectorHandle Sector(MapHandle map, uint32_t package) const;
    SECTREE* Lookup(int32_t index, uint32_t package) const;
    std::vector<SECTREE*> Sectors(MapHandle map) const;
    Snapshot Capture(MapHandle map) const;
    bool Current(const Snapshot& snapshot) const;
    bool BeginDrain(MapHandle map);
    bool Retire(MapHandle map);
    size_t MapCount() const;
    size_t SectorCount() const;

private:
    void Owner() const;
    bool HasMap(MapHandle map) const;
    bool HasSector(SectorHandle sector) const;
    entt::registry registry_;
    // The registry owns these pools. Their addresses are stable for this
    // non-movable runtime's lifetime; no component values are mirrored here.
    entt::storage<SectorIndex>* sectorIndices_;
    entt::storage<SectorFacade>* sectorFacades_;
    std::unordered_map<int32_t, MapHandle> index_;
    std::thread::id owner_;
    uint64_t world_;
};
}
