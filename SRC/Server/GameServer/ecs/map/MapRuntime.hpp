#pragma once

#include <entt/entt.hpp>
#include <cstdint>
#include <map>
#include <span>
#include <thread>
#include <unordered_map>
#include <vector>
#include "MapHandles.hpp"
#include "SectorComponents.hpp"
#include "MapCatalog.hpp"
#include "MapAllocation.hpp"
#include <optional>

class SECTREE;
class SECTREE_MAP;

namespace ecs::map {

enum class Phase : uint8_t { Active, Draining };
struct Identity { int32_t index{}, sourceIndex{}; };
struct Lifecycle { Phase phase{Phase::Active}; uint64_t revision{1}; };
struct InstanceOrigin { MapHandle source; };
struct MapFacade { SECTREE_MAP* value{}; };
struct SectorIdentity { MapHandle map; uint32_t package{}; };
struct SectorFacade { SECTREE* value{}; };
struct SectorIndex { std::map<uint32_t, SectorHandle> values; };
struct SectorBinding { uint32_t package; SECTREE* facade; SectorSeed* seed{}; };
struct SectorRead {
    MapHandle map;
    const SectorMembers* members{};
    const SectorNeighborhood* neighborhood{};
    explicit operator bool() const { return members != nullptr; }
};

// Value-only metadata may be passed to workers. Resolution and all mutations
// stay on the owner. Future zone ownership must use the same lifetime token.
struct Snapshot {
    MapHandle map;
    MapHandle templateMap;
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
    // Validate before a query reads the separate actor registry.
    void RequireOwner() const { Owner(); }

    MapHandle Publish(int32_t index, int32_t sourceIndex, Geometry geometry,
        SECTREE_MAP* facade, std::span<const SectorBinding> sectors, MapAllocation* allocation = nullptr,
        MapHandle templateMap = {});
    std::optional<uint32_t> PackageOf(SectorHandle sector) const;
    std::optional<int32_t> PrivateCandidate(MapHandle source, int capacity) const;
    void CommitPrivate(MapHandle source, int32_t index, int capacity);
    void RecyclePrivate(MapHandle source, int32_t index);
    MapHandle Find(int32_t index) const;
    bool Valid(MapHandle map) const;
    bool Valid(SectorHandle sector) const;
    Catalog& Metadata() { Owner(); return metadata_; }
    const Catalog& Metadata() const { Owner(); return metadata_; }
    const Geometry* GeometryOf(MapHandle map) const;
    const Geometry* GeometryOf(int32_t index) const;
    SECTREE_MAP* Resolve(MapHandle map) const;
    SECTREE* Resolve(SectorHandle sector) const;
    SectorHandle Sector(MapHandle map, uint32_t package) const;
    SectorHandle Locate(int32_t index, uint32_t package) const;
    SECTREE* Lookup(int32_t index, uint32_t package) const;
    SectorAccess Access(SectorHandle sector);
    SectorRead ReadSector(SectorHandle sector) const;
    const SectorMembers* ReadMembers(SectorHandle sector) const;
    const SectorTerrain* ReadTerrain(SectorHandle sector) const;
    const SectorLifecycle* ReadLifecycle(SectorHandle sector) const;
    SectorSnapshot CaptureSector(SectorHandle sector) const;
    bool Current(const SectorSnapshot& snapshot) const;
    std::vector<SECTREE*> Sectors(MapHandle map) const;
    Snapshot Capture(MapHandle map) const;
    bool Current(const Snapshot& snapshot) const;
    bool BeginDrain(MapHandle map);
    bool IsDraining(MapHandle map) const;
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
    entt::storage<SectorIdentity>* sectorIdentities_;
    entt::storage<SectorMembers>* sectorMembers_;
    entt::storage<SectorNeighborhood>* sectorNeighborhoods_;
    entt::storage<SectorActivation>* sectorActivations_;
    entt::storage<SectorTerrain>* sectorTerrains_;
    entt::storage<SectorLifecycle>* sectorLifecycles_;
    std::unordered_map<int32_t, MapHandle> index_;
    std::thread::id owner_;
    uint64_t world_;
    Catalog metadata_;
};
}
