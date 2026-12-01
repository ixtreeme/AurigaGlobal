#include "MapBootstrap.hpp"
#include "SectorCoordinates.hpp"
#include "SectorQueries.hpp"
#include <algorithm>
#include <array>
#include <memory>
#include <set>
#include <unordered_set>

namespace ecs::map {
namespace {
uint32_t Package(int64_t x, int64_t y) { return uint16_t(x) | (uint32_t(uint16_t(y)) << 16); }
constexpr std::array<std::pair<int, int>, 8> offsets{{{-1,0},{1,0},{0,-1},{0,1},{-1,1},{1,-1},{-1,-1},{1,1}}};
}
std::vector<uint32_t> Bootstrap::Grid(const Geometry& geometry) {
    if (!Catalog::ValidGeometry(geometry)) return {};
    const int64_t endX = int64_t(geometry.baseX) + geometry.width, endY = int64_t(geometry.baseY) + geometry.height;
    std::set<uint32_t> packages;
    for (int64_t x = geometry.baseX; x < endX; x += SectorSize)
        for (int64_t y = geometry.baseY; y < endY; y += SectorSize) packages.insert(Package(x / SectorSize, y / SectorSize));
    // Preserve the published footprint of the historical edge construction,
    // including its asymmetric corner rule; changing map coverage is separate.
    if (endX % SectorSize) packages.insert(Package(endX / SectorSize + 1, endY / SectorSize));
    if (endY % SectorSize) packages.insert(Package(endX / SectorSize, (int64_t(geometry.baseX) + geometry.height) / SectorSize + 1));
    return {packages.begin(), packages.end()};
}
PublishedMap Bootstrap::Create(int32_t index, int32_t sourceIndex, const Geometry& geometry) {
    queries::RequireMutable(); runtime_.Find(index); // Owner check precedes all preparation/allocation hooks.
    if (index <= 0 || sourceIndex <= 0 || runtime_.Find(index)) return {};
    const auto preparedGeometry = geometry;
    const auto packages = Grid(preparedGeometry); if (packages.empty()) return {};
    std::vector<Seed> seeds; seeds.reserve(packages.size());
    for (auto package : packages) seeds.push_back({package, {}});
    return Publish(index, sourceIndex, preparedGeometry, seeds);
}
PublishedMap Bootstrap::Clone(MapHandle source, int capacity) {
    queries::RequireMutable();
    const auto snapshot = runtime_.Capture(source);
    const auto index = runtime_.PrivateCandidate(source, capacity);
    if (!snapshot.map || !index) return {};
    std::vector<Seed> seeds; seeds.reserve(snapshot.sectors.size());
    // Capture every page before calling allocation adapters. Reentrant source
    // writes detach from this coherent point-in-time clone input.
    for (auto sector : snapshot.sectors) {
        const auto package = runtime_.PackageOf(sector);
        const auto* terrain = runtime_.ReadTerrain(sector);
        if (!package || !terrain) return {};
        Seed seed{*package, {}}; seed.state.terrain = *terrain; seed.state.terrain.clone = true;
        seeds.push_back(std::move(seed));
    }
    auto result = Publish(*index, snapshot.identity.index, snapshot.geometry, seeds, &snapshot);
    if (result) runtime_.CommitPrivate(source, result.index, capacity);
    return result;
}
PublishedMap Bootstrap::Publish(int32_t index, int32_t sourceIndex, const Geometry& geometry,
    std::vector<Seed>& seeds, const Snapshot* source) {
    const bool native = adapters_.newMap || adapters_.newSector || adapters_.freeMap || adapters_.freeSector || adapters_.bindMap || adapters_.bindSector;
    if (native && (!adapters_.newMap || !adapters_.newSector || !adapters_.freeMap || !adapters_.freeSector ||
        !adapters_.bindMap || !adapters_.bindSector)) return {};
    MapAllocation allocation;
    allocation.context = adapters_.context; allocation.freeMap = adapters_.freeMap; allocation.freeSector = adapters_.freeSector;
    if (native) allocation.sectors.reserve(seeds.size());
    std::vector<SectorBinding> bindings; bindings.reserve(seeds.size());
    std::unordered_set<void*> unique; if (native) unique.reserve(seeds.size());
    if (native) { allocation.map = adapters_.newMap(adapters_.context); if (!allocation.map) return {}; }
    for (auto& seed : seeds) {
        if (!native) { bindings.push_back({seed.package, nullptr, &seed.state}); continue; }
        auto* sector = adapters_.newSector(adapters_.context); if (!sector) return {};
        if (static_cast<void*>(sector) == static_cast<void*>(allocation.map)) return {};
        const auto release = [&](void* value) { adapters_.freeSector(adapters_.context, value); };
        std::unique_ptr<void, decltype(release)> pending(sector, release);
        if (!unique.insert(sector).second) { pending.release(); return {}; }
        allocation.sectors.push_back(pending.release());
        bindings.push_back({seed.package, sector, &seed.state});
    }
    if ((source && !runtime_.Current(*source)) || runtime_.Find(index)) return {};
    // Topology is derived from ECS input packages, never native map lookups.
    for (size_t i = 0; i < seeds.size(); ++i) {
        auto& neighbors = seeds[i].state.neighborhood;
        neighbors.values.reserve(9); neighbors.activationOrder.reserve(9);
        seeds[i].neighborPackages[0] = bindings[i].package;
        neighbors.values.push_back({{}});
        const auto package = seeds[i].package;
        const int x = int16_t(package & 0xffff) * SectorSize, y = int16_t(package >> 16) * SectorSize;
        for (auto [dx, dy] : offsets) {
            // Match the native unsigned coordinate lookup at negative edges.
            const auto adjacent = Package(uint32_t(x + dx * SectorSize) / SectorSize, uint32_t(y + dy * SectorSize) / SectorSize);
            const auto it = std::lower_bound(bindings.begin(), bindings.end(), adjacent,
                [](const auto& binding, uint32_t value) { return binding.package < value; });
            if (it != bindings.end() && it->package == adjacent) {
                seeds[i].neighborPackages[neighbors.values.size()] = adjacent;
                neighbors.values.push_back({{}});
            }
        }
        // Normal worlds use deterministic topology order for activation effects.
        // Offline diagnostics additionally preserve the historical pointer order.
        if (!native) {
            for (uint32_t j = 0; j < neighbors.values.size(); ++j) neighbors.activationOrder.push_back(j);
            continue;
        }
        // Diagnostic order is derived from transient allocation addresses;
        // no address cache enters the ECS neighborhood component.
        std::vector<void*> addresses;
        for (size_t j=0;j<neighbors.values.size();++j) {
            const auto package=seeds[i].neighborPackages[j];
            const auto binding=std::lower_bound(bindings.begin(),bindings.end(),package,
                [](const auto& value,uint32_t key){return value.package<key;});
            addresses.push_back(binding->facade);
        }
        std::unordered_set<void*> order;
        for (auto* address : addresses) order.insert(address);
        for (auto* value : order) neighbors.activationOrder.push_back(uint32_t(std::find(addresses.begin(),addresses.end(),value)-addresses.begin()));

    }
    const auto map = runtime_.Publish(index, sourceIndex, geometry, allocation.map, bindings, &allocation, source ? source->map : MapHandle{});
    if (!map) return {};
    // Publication performed every fallible allocation. Binding adapters only
    // assign borrowed rows and must not run gameplay or registry callbacks.
    const auto* mapGeometry = runtime_.GeometryOf(map);
    for (size_t i = 0; i < bindings.size(); ++i) {
        const auto& binding = bindings[i];
        const auto sector = runtime_.Sector(map, binding.package);
        const auto state = runtime_.Access(sector);
        for (size_t j = 0; j < state.neighborhood->values.size(); ++j)
            state.neighborhood->values[j].sector = runtime_.Sector(map, seeds[i].neighborPackages[j]);
        if (native) adapters_.bindSector(binding.facade, binding.package, sector, state);
    }
    if (native) adapters_.bindMap(runtime_.Resolve(map), runtime_, map, mapGeometry);
    return {map, index};
}
bool Bootstrap::Retire(MapHandle map, bool recyclePrivateIndex) {
    queries::RequireMutable();
    if (!recyclePrivateIndex) return runtime_.Retire(map);
    const auto snapshot = runtime_.Capture(map);
    if (!snapshot.map || snapshot.lifecycle.phase != Phase::Draining || !runtime_.Retire(map)) return false;
    if (recyclePrivateIndex) runtime_.RecyclePrivate(snapshot.templateMap, snapshot.identity.index);
    return true;
}
}
