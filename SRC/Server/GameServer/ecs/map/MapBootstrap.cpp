#include "MapBootstrap.hpp"
#include "SectorCoordinates.hpp"
#include "SectorQueries.hpp"
#include <algorithm>
#include <array>
#include <set>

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
    queries::RequireMutable(); runtime_.RequireOwner();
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
    // Clone inputs share a coherent set of terrain pages. Subsequent writes
    // detach through terrain copy-on-write.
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
    std::vector<SectorBinding> bindings; bindings.reserve(seeds.size());
    for (auto& seed : seeds) bindings.push_back({seed.package, &seed.state});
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
        // Activation effects follow the deterministic origin/neighbor order.
        for (uint32_t j = 0; j < neighbors.values.size(); ++j) neighbors.activationOrder.push_back(j);
    }
    const auto map = runtime_.PublishOwned(index, sourceIndex, geometry, bindings, source ? source->map : MapHandle{});
    if (!map) return {};
    // Publication performed every fallible allocation. Finish topology with
    // generation-bearing handles; these assignments cannot run callbacks.
    for (size_t i = 0; i < bindings.size(); ++i) {
        const auto& binding = bindings[i];
        const auto sector = runtime_.Sector(map, binding.package);
        const auto state = runtime_.Access(sector);
        for (size_t j = 0; j < state.neighborhood->values.size(); ++j)
            state.neighborhood->values[j].sector = runtime_.Sector(map, seeds[i].neighborPackages[j]);
    }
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
