#include "MapRuntime.hpp"
#include "MapIndex.hpp"
#include "SectorQueries.hpp"
#include "../ai/AIRuntimeHooks.hpp"
#include <atomic>
#include <stdexcept>
#include <unordered_set>

namespace ecs::map {
namespace {
std::atomic<uint64_t> nextWorld{1};
struct PrivateCursor { int next{}; };
// Bootstrapped maps must drain their gameplay membership before retirement.
struct BootstrapOwned {};
}
Runtime::Runtime()
    : sectorIndices_(&registry_.storage<SectorIndex>()),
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
        registry_.all_of<Identity, Geometry, Lifecycle, SectorIndex>(map.entity);
}
bool Runtime::HasSector(SectorHandle sector) const {
    return sector.world == world_ && registry_.valid(sector.entity) &&
        registry_.all_of<SectorIdentity>(sector.entity);
}
MapHandle Runtime::Publish(int32_t index, int32_t sourceIndex, Geometry geometry,
    std::span<const SectorBinding> sectors, MapHandle templateMap) {
    return PublishImpl(index, sourceIndex, geometry, sectors, templateMap, false);
}
MapHandle Runtime::PublishOwned(int32_t index, int32_t sourceIndex, Geometry geometry,
    std::span<const SectorBinding> sectors, MapHandle templateMap) {
    return PublishImpl(index, sourceIndex, geometry, sectors, templateMap, true);
}
MapHandle Runtime::PublishImpl(int32_t index, int32_t sourceIndex, Geometry geometry,
    std::span<const SectorBinding> sectors, MapHandle templateMap, bool bootstrapOwned) {
    Owner();
    queries::RequireMutable();
    if (index <= 0 || sourceIndex <= 0 || index_.contains(index)) return {};
    if (templateMap && (!HasMap(templateMap) || IsDraining(templateMap) || IsPrivateIndex(sourceIndex) ||
        registry_.get<Identity>(templateMap.entity).index != sourceIndex || !IsPrivateIndex(index) || TemplateIndex(index) != sourceIndex)) return {};
    // Validate before allocating any ECS state; a failed publication is invisible.
    std::unordered_set<uint32_t> packages;
    for (const auto& sector : sectors)
        if (!packages.insert(sector.package).second) return {};
    MapHandle map{registry_.create(), world_};
    std::vector<entt::entity> created;
    try {
        registry_.emplace<Identity>(map.entity, index, sourceIndex);
        if (templateMap) registry_.emplace<InstanceOrigin>(map.entity, templateMap);
        registry_.emplace<Geometry>(map.entity, geometry);
        registry_.emplace<Lifecycle>(map.entity);
        registry_.emplace<PrivateCursor>(map.entity);
        if (bootstrapOwned) registry_.emplace<BootstrapOwned>(map.entity);
        auto& table = registry_.emplace<SectorIndex>(map.entity).values;
        created.reserve(sectors.size());
        for (const auto& binding : sectors) {
            auto entity = registry_.create();
            created.push_back(entity);
            registry_.emplace<SectorIdentity>(entity, map, binding.package);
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
    if (!HasMap(source) || capacity < 1 || capacity > PrivateIndexStride || IsDraining(source)) return {};
    const auto index = registry_.get<Identity>(source.entity).index;
    if (index <= 0 || IsPrivateIndex(index)) return {};
    int next = registry_.get<PrivateCursor>(source.entity).next;
    if (next >= capacity) next = 0;
    for (int i = 0; i < capacity; ++i, next = (next + 1) % capacity)
        if (!index_.contains(index * PrivateIndexStride + next)) return index * PrivateIndexStride + next;
    return {};
}
void Runtime::CommitPrivate(MapHandle source, int32_t index, int capacity) {
    queries::RequireMutable(); Owner();
    if (HasMap(source) && capacity > 0 && capacity <= PrivateIndexStride &&
        IsPrivateIndex(index) && TemplateIndex(index) == registry_.get<Identity>(source.entity).index)
        registry_.get<PrivateCursor>(source.entity).next = (index % PrivateIndexStride + 1) % capacity;
}
void Runtime::RecyclePrivate(MapHandle source, int32_t index) {
    queries::RequireMutable(); Owner();
    if (!HasMap(source) || IsDraining(source)) return;
    const auto sourceIndex = registry_.get<Identity>(source.entity).index;
    if (!IsPrivateIndex(index) || TemplateIndex(index) != sourceIndex) return;
    auto& next = registry_.get<PrivateCursor>(source.entity).next;
    if (index % PrivateIndexStride < next) next = index % PrivateIndexStride;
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
    // Every bootstrapped map must finish draining before its ECS rows are released.
    // Low-level unowned identity fixtures retain their explicit retirement API.
    if (registry_.all_of<BootstrapOwned>(map.entity))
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
