#include "MapRuntime.hpp"
#include "SectorQueries.hpp"
#include "../ai/AIRuntimeHooks.hpp"
#include <atomic>
#include <stdexcept>
#include <unordered_set>

namespace ecs::map {
namespace { std::atomic<uint64_t> nextWorld{1}; struct PrivateCursor { int next{}; }; }
Runtime::Runtime()
    : sectorIndices_(&registry_.storage<SectorIndex>()),
      sectorFacades_(&registry_.storage<SectorFacade>()),
      sectorIdentities_(&registry_.storage<SectorIdentity>()),
      sectorMembers_(&registry_.storage<SectorMembers>()),
      sectorNeighborhoods_(&registry_.storage<SectorNeighborhood>()),
      sectorActivations_(&registry_.storage<SectorActivation>()),
      sectorTerrains_(&registry_.storage<SectorTerrain>()),
      sectorLifecycles_(&registry_.storage<SectorLifecycle>()),
      owner_(std::this_thread::get_id()), world_(nextWorld.fetch_add(1)) {}
void Runtime::Owner() const {
    if (std::this_thread::get_id() != owner_)
        throw std::logic_error("map runtime accessed outside its owner thread");
}
bool Runtime::HasMap(MapHandle map) const {
    return map.world == world_ && registry_.valid(map.entity) &&
        registry_.all_of<Identity, Geometry, Lifecycle, MapFacade, SectorIndex>(map.entity);
}
bool Runtime::HasSector(SectorHandle sector) const {
    return sector.world == world_ && registry_.valid(sector.entity) &&
        registry_.all_of<SectorIdentity, SectorFacade>(sector.entity);
}
MapHandle Runtime::Publish(int32_t index, int32_t sourceIndex, Geometry geometry,
    SECTREE_MAP* facade, std::span<const SectorBinding> sectors, MapAllocation* allocation, MapHandle templateMap) {
    Owner();
    queries::RequireMutable();
    if (index <= 0 || sourceIndex <= 0 || !facade || index_.contains(index)) return {};
    if (templateMap && (!HasMap(templateMap) || IsDraining(templateMap) || sourceIndex >= 10000 ||
        registry_.get<Identity>(templateMap.entity).index != sourceIndex || index < 10000 || index / 10000 != sourceIndex)) return {};
    if (allocation && (allocation->map != facade || allocation->sectors.size() != sectors.size())) return {};
    if (allocation) for (size_t i = 0; i < sectors.size(); ++i)
        if (allocation->sectors[i] != sectors[i].facade) return {};
    // Validate before allocating any ECS state; a failed publication is invisible.
    std::unordered_set<uint32_t> packages;
    std::unordered_set<SECTREE*> pointers;
    for (const auto& sector : sectors)
        if (!sector.facade || !packages.insert(sector.package).second ||
            !pointers.insert(sector.facade).second) return {};
    MapHandle map{registry_.create(), world_};
    std::vector<entt::entity> created;
    try {
        registry_.emplace<Identity>(map.entity, index, sourceIndex);
        if (templateMap) registry_.emplace<InstanceOrigin>(map.entity, templateMap);
        registry_.emplace<Geometry>(map.entity, geometry);
        registry_.emplace<Lifecycle>(map.entity);
        registry_.emplace<PrivateCursor>(map.entity);
        registry_.emplace<MapFacade>(map.entity, facade);
        auto& table = registry_.emplace<SectorIndex>(map.entity).values;
        created.reserve(sectors.size());
        for (const auto& binding : sectors) {
            auto entity = registry_.create();
            created.push_back(entity);
            registry_.emplace<SectorIdentity>(entity, map, binding.package);
            registry_.emplace<SectorFacade>(entity, binding.facade);
            registry_.emplace<SectorMembers>(entity);
            registry_.emplace<SectorNeighborhood>(entity);
            registry_.emplace<SectorActivation>(entity);
            registry_.emplace<SectorTerrain>(entity);
            registry_.emplace<SectorLifecycle>(entity);
            if (binding.seed) {
                auto& seed = *binding.seed;
                auto& neighborhood = registry_.get<SectorNeighborhood>(entity);
                neighborhood.values.swap(seed.neighborhood.values);
                neighborhood.activationOrder.swap(seed.neighborhood.activationOrder);
                neighborhood.revision = seed.neighborhood.revision;
                registry_.get<SectorTerrain>(entity) = std::move(seed.terrain);
            }
            table.emplace(binding.package, SectorHandle{entity, world_});
        }
        if (allocation) registry_.emplace<MapAllocation>(map.entity, std::move(*allocation));
        index_.emplace(index, map);
    } catch (...) {
        for (auto entity : created) registry_.destroy(entity);
        registry_.destroy(map.entity);
        throw;
    }
    ai_runtime::SpatialChanged();
    return map;
}
std::optional<uint32_t> Runtime::PackageOf(SectorHandle sector) const {
    Owner();
    if (sector.world != world_ || !sectorIdentities_->contains(sector.entity)) return {};
    return sectorIdentities_->get(sector.entity).package;
}
std::optional<int32_t> Runtime::PrivateCandidate(MapHandle source, int capacity) const {
    Owner();
    if (!HasMap(source) || capacity < 1 || capacity > 10000 || IsDraining(source)) return {};
    const auto index = registry_.get<Identity>(source.entity).index;
    if (index <= 0 || index >= 10000) return {};
    int next = registry_.get<PrivateCursor>(source.entity).next;
    if (next >= capacity) next = 0;
    for (int i = 0; i < capacity; ++i, next = (next + 1) % capacity)
        if (!index_.contains(index * 10000 + next)) return index * 10000 + next;
    return {};
}
void Runtime::CommitPrivate(MapHandle source, int32_t index, int capacity) {
    queries::RequireMutable(); Owner();
    if (HasMap(source) && capacity > 0 && capacity <= 10000 &&
        index / 10000 == registry_.get<Identity>(source.entity).index)
        registry_.get<PrivateCursor>(source.entity).next = (index % 10000 + 1) % capacity;
}
void Runtime::RecyclePrivate(MapHandle source, int32_t index) {
    queries::RequireMutable(); Owner();
    if (!HasMap(source) || IsDraining(source)) return;
    const auto sourceIndex = registry_.get<Identity>(source.entity).index;
    if (index < 10000 || index / 10000 != sourceIndex) return;
    auto& next = registry_.get<PrivateCursor>(source.entity).next;
    if (index % 10000 < next) next = index % 10000;
}
MapHandle Runtime::Find(int32_t index) const {
    Owner(); auto it = index_.find(index); return it == index_.end() ? MapHandle{} : it->second;
}
bool Runtime::Valid(MapHandle map) const { Owner(); return HasMap(map); }
bool Runtime::Valid(SectorHandle sector) const { Owner(); return HasSector(sector); }
const Geometry* Runtime::GeometryOf(MapHandle map) const {
    Owner(); return map.world == world_ ? registry_.try_get<Geometry>(map.entity) : nullptr;
}
const Geometry* Runtime::GeometryOf(int32_t index) const { return GeometryOf(Find(index)); }
SECTREE_MAP* Runtime::Resolve(MapHandle map) const {
    Owner();
    if (map.world != world_) return nullptr;
    // EnTT try_get checks the complete generation. The private registry only
    // exposes fully published maps; checking every metadata pool again in each
    // spatial lookup repeats work for every actor in the neighbourhood.
    const auto* facade = registry_.try_get<MapFacade>(map.entity);
    return facade ? facade->value : nullptr;
}
SECTREE* Runtime::Resolve(SectorHandle sector) const {
    Owner();
    if (sector.world != world_ || !sectorFacades_->contains(sector.entity)) return nullptr;
    return sectorFacades_->get(sector.entity).value;
}
SectorAccess Runtime::Access(SectorHandle sector) {
    queries::RequireMutable();
    Owner(); if (sector.world != world_ || !sectorMembers_->contains(sector.entity)) return {};
    // Publication/retirement are private and have no callbacks: a visible
    // member component implies the complete sector. Pool addresses are stable;
    // validate the full generation once, then borrow their in-place rows.
    return {&sectorMembers_->get(sector.entity), &sectorNeighborhoods_->get(sector.entity),
        &sectorActivations_->get(sector.entity), &sectorTerrains_->get(sector.entity),
        &sectorLifecycles_->get(sector.entity)};
}
SectorRead Runtime::ReadSector(SectorHandle sector) const {
    Owner();
    if (sector.world != world_ || !sectorIdentities_->contains(sector.entity)) return {};
    return {sectorIdentities_->get(sector.entity).map, &sectorMembers_->get(sector.entity),
        &sectorNeighborhoods_->get(sector.entity)};
}
const SectorMembers* Runtime::ReadMembers(SectorHandle sector) const {
    Owner(); return sector.world == world_ && sectorMembers_->contains(sector.entity) ? &sectorMembers_->get(sector.entity) : nullptr;
}
const SectorTerrain* Runtime::ReadTerrain(SectorHandle sector) const {
    Owner(); return sector.world == world_ && sectorTerrains_->contains(sector.entity) ? &sectorTerrains_->get(sector.entity) : nullptr;
}
const SectorLifecycle* Runtime::ReadLifecycle(SectorHandle sector) const {
    Owner(); return sector.world == world_ && sectorLifecycles_->contains(sector.entity) ? &sectorLifecycles_->get(sector.entity) : nullptr;
}
SectorHandle Runtime::Locate(int32_t index, uint32_t package) const {
    Owner();
    const auto map = index_.find(index); if (map == index_.end()) return {};
    const auto& sectors = sectorIndices_->get(map->second.entity).values;
    const auto sector = sectors.find(package);
    return sector == sectors.end() ? SectorHandle{} : sector->second;
}
SectorSnapshot Runtime::CaptureSector(SectorHandle sector) const {
    Owner(); SectorSnapshot result;
    if (!HasSector(sector)) return result;
    result.sector = sector;
    result.map = registry_.get<SectorIdentity>(sector.entity).map;
    const auto& members = registry_.get<SectorMembers>(sector.entity);
    const auto& neighbors = registry_.get<SectorNeighborhood>(sector.entity);
    const auto& activation = registry_.get<SectorActivation>(sector.entity);
    const auto& lifecycle = registry_.get<SectorLifecycle>(sector.entity);
    result.membershipRevision = members.revision;
    result.neighborhoodRevision = neighbors.revision;
    result.activationRevision = activation.revision;
    result.nearbyPlayers = activation.nearbyPlayers;
    result.destroying = lifecycle.destroying; result.closed = lifecycle.closed;
    result.members.reserve(members.values.size());
    for (const auto& [entity, pc] : members.values) result.members.push_back(entity);
    result.neighbors.reserve(neighbors.values.size());
    for (const auto& neighbor : neighbors.values) result.neighbors.push_back(neighbor.sector);
    return result;
}
bool Runtime::Current(const SectorSnapshot& snapshot) const {
    Owner();
    if (!HasSector(snapshot.sector) || !HasMap(snapshot.map) ||
        registry_.get<SectorIdentity>(snapshot.sector.entity).map != snapshot.map ||
        registry_.get<Lifecycle>(snapshot.map.entity).phase != Phase::Active) return false;
    const auto& lifecycle = registry_.get<SectorLifecycle>(snapshot.sector.entity);
    return !snapshot.closed && !snapshot.destroying && !lifecycle.closed && !lifecycle.destroying &&
        registry_.get<SectorMembers>(snapshot.sector.entity).revision == snapshot.membershipRevision &&
        registry_.get<SectorNeighborhood>(snapshot.sector.entity).revision == snapshot.neighborhoodRevision &&
        registry_.get<SectorActivation>(snapshot.sector.entity).revision == snapshot.activationRevision;
}
SectorHandle Runtime::Sector(MapHandle map, uint32_t package) const {
    Owner(); if (map.world != world_) return {};
    const auto* sectors = registry_.try_get<SectorIndex>(map.entity);
    if (!sectors) return {};
    const auto& values = sectors->values;
    auto it = values.find(package); return it == values.end() ? SectorHandle{} : it->second;
}
SECTREE* Runtime::Lookup(int32_t index, uint32_t package) const {
    Owner();
    // Neighbourhood walks resolve many consecutive members of the same sector.
    // This one-entry read cache borrows the ECS facade, keyed by world and the
    // existing AI/spatial epoch. Every publication, drain and retirement bumps
    // that epoch, so neither index reuse nor allocator address reuse can revive
    // an old facade. Live registry access remains owner-only, even on a hit.
    struct LastLookup {
        uint64_t world{}, epoch{};
        int32_t index{};
        uint32_t package{};
        SECTREE* facade{};
    };
    static thread_local LastLookup last;
    if (last.world == world_ && last.epoch == ai_runtime::spatialEpoch &&
        last.index == index && last.package == package) return last.facade;
    const auto map = index_.find(index);
    SECTREE* result = nullptr;
    // Both indexes are private to this owner. Publication is atomic and retire
    // has no external callbacks, so their handles always reference live ECS
    // components, including throughout the callback-bearing draining phase.
    if (map != index_.end()) {
        const auto& sectors = sectorIndices_->get(map->second.entity).values;
        const auto sector = sectors.find(package);
        if (sector != sectors.end()) result = sectorFacades_->get(sector->second.entity).value;
    }
    last = {world_, ai_runtime::spatialEpoch, index, package, result};
    return result;
}
std::vector<SECTREE*> Runtime::Sectors(MapHandle map) const {
    Owner(); std::vector<SECTREE*> result;
    if (!HasMap(map)) return result;
    const auto& values = registry_.get<SectorIndex>(map.entity).values;
    result.reserve(values.size());
    for (const auto& [key, sector] : values) result.push_back(Resolve(sector));
    return result;
}
Snapshot Runtime::Capture(MapHandle map) const {
    Owner(); Snapshot result{};
    if (!HasMap(map)) return result;
    result.map = map;
    result.identity = registry_.get<Identity>(map.entity);
    if (const auto* origin = registry_.try_get<InstanceOrigin>(map.entity)) result.templateMap = origin->source;
    result.geometry = registry_.get<Geometry>(map.entity);
    result.lifecycle = registry_.get<Lifecycle>(map.entity);
    const auto& values = registry_.get<SectorIndex>(map.entity).values;
    result.sectors.reserve(values.size());
    for (const auto& [key, sector] : values) result.sectors.push_back(sector);
    return result;
}
bool Runtime::Current(const Snapshot& snapshot) const {
    Owner(); return HasMap(snapshot.map) && snapshot.lifecycle.phase == Phase::Active &&
        registry_.get<Lifecycle>(snapshot.map.entity).phase == Phase::Active &&
        registry_.get<Lifecycle>(snapshot.map.entity).revision == snapshot.lifecycle.revision;
}
bool Runtime::BeginDrain(MapHandle map) {
    queries::RequireMutable();
    Owner(); if (!HasMap(map)) return false;
    auto& life = registry_.get<Lifecycle>(map.entity);
    if (life.phase != Phase::Active) return false;
    life.phase = Phase::Draining; ++life.revision;
    for (const auto& [package, sector] : registry_.get<SectorIndex>(map.entity).values)
        sectorLifecycles_->get(sector.entity).closed = true;
    ai_runtime::SpatialChanged(); return true;
}
bool Runtime::IsDraining(MapHandle map) const {
    Owner();
    const auto* life = map.world == world_ ? registry_.try_get<Lifecycle>(map.entity) : nullptr;
    return life && life->phase == Phase::Draining;
}
bool Runtime::Retire(MapHandle map) {
    queries::RequireMutable();
    Owner(); if (!HasMap(map) || registry_.get<Lifecycle>(map.entity).phase != Phase::Draining) return false;
    const auto index = registry_.get<Identity>(map.entity).index;
    const auto& sectors = registry_.get<SectorIndex>(map.entity).values;
    // Owned production maps must finish draining before their passive facades
    // can be released. Low-level unowned fixtures retain their identity-only API.
    if (registry_.all_of<MapAllocation>(map.entity))
        for (const auto& [key, sector] : sectors)
            if (!sectorMembers_->get(sector.entity).values.empty()) return false;
    for (const auto& [key, sector] : sectors) registry_.destroy(sector.entity);
    index_.erase(index);
    registry_.destroy(map.entity);
    metadata_.RetireInstance(index);
    ai_runtime::SpatialChanged(); return true;
}
size_t Runtime::MapCount() const { Owner(); return index_.size(); }
size_t Runtime::SectorCount() const { Owner(); return registry_.view<SectorIdentity>().size(); }
}
