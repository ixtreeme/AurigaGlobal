#include "../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorMembership.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <functional>
#include <future>
#include <iostream>
#include <set>
#include <stdexcept>
#include <unordered_set>

namespace {
using namespace ecs::map;
int checks{};
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
struct Allocator;
// These are deliberately not SECTREE/SECTREE_MAP objects. The kernel can only
// store their opaque addresses and bind generations; native calls are invalid.
struct Dummy {
    Allocator* allocator;
    MapHandle map;
    SectorHandle sector;
    uint32_t package{};
};
struct Allocator {
    std::set<Dummy*> live;
    int attempts{}, failure{}, duplicateAt{}, maps{}, sectors{}, freedMaps{}, freedSectors{}, bindings{};
    bool throwFailure{}, badBinding{};
    Dummy* previous{};
    std::function<void()> onAllocate;
    Dummy* New(bool map) {
        ++attempts;
        if (failure == attempts) { if (throwFailure) throw std::bad_alloc(); return nullptr; }
        const auto callback = std::move(onAllocate); onAllocate = {}; if (callback) callback();
        if (!map && duplicateAt == attempts) return previous;
        auto value = std::make_unique<Dummy>(); value->allocator = this;
        live.insert(value.get()); if (map) ++maps; else ++sectors;
        previous = value.get(); return value.release();
    }
    void Free(Dummy* value, bool map) noexcept {
        if (live.erase(value) != 1) std::terminate();
        if (map) ++freedMaps; else ++freedSectors; delete value;
    }
    MapAdapters Hooks() {
        return {this,
            [](void* p) { return reinterpret_cast<void*>(static_cast<Allocator*>(p)->New(true)); },
            [](void* p) { return reinterpret_cast<void*>(static_cast<Allocator*>(p)->New(false)); },
            [](void* p, void* value) noexcept { static_cast<Allocator*>(p)->Free(reinterpret_cast<Dummy*>(value), true); },
            [](void* p, void* value) noexcept { static_cast<Allocator*>(p)->Free(reinterpret_cast<Dummy*>(value), false); },
            [](void* p, Runtime&, MapHandle handle, const Geometry* geometry) noexcept {
                auto* d = reinterpret_cast<Dummy*>(p); d->map = handle; ++d->allocator->bindings;
                if (!handle || !geometry) d->allocator->badBinding = true;
            },
            [](void* p, uint32_t package, SectorHandle handle, SectorAccess state) noexcept {
                auto* d = reinterpret_cast<Dummy*>(p); d->sector = handle; d->package = package; ++d->allocator->bindings;
                if (!handle || !state || !state.neighborhood || !state.terrain || !state.lifecycle) d->allocator->badBinding = true;
            }};
    }
};
Geometry Grid(int x = 3, int y = 3) { return {0, 0, x * SectorSize, y * SectorSize, CellSize}; }
void Retire(Runtime& world, Bootstrap& bootstrap, MapHandle map, bool recycle = false) {
    Check(world.BeginDrain(map) && bootstrap.Retire(map, recycle), "fixture retirement failed");
}
void LayoutAndOwnership() {
    Check(Bootstrap::Grid(Grid(2, 2)) == std::vector<uint32_t>{0,1,65536,65537}, "aligned grid differs");
    Check(Bootstrap::Grid({100,300,6401,12801,50}) == std::vector<uint32_t>{0,1,65536,65537,131072,131073,131074,196609}, "historical irregular edge footprint changed");
    Check(Bootstrap::Grid({12800,0,6400,6401,50}) == std::vector<uint32_t>{2,65538,262147}, "historical asymmetric corner footprint changed");
    Check(Bootstrap::Grid({0,0,0,6400,50}).empty() && Bootstrap::Grid({INT32_MAX,0,6400,6400,50}).empty(), "invalid geometry accepted");
    Allocator allocation;
    {
        Runtime world; Bootstrap bootstrap(world, allocation.Hooks());
        const auto created = bootstrap.Create(1, 1, Grid());
        Check(bool(created) && created.index == 1 && world.MapCount() == 1 && world.SectorCount() == 9, "owned publication failed");
        Check(allocation.live.size() == 10 && allocation.bindings == 10 && !allocation.badBinding, "binding/ownership differs");
        const auto center = world.Sector(created.map, 65537);
        std::vector<uint32_t> neighbors;
        for (const auto& neighbor : world.ReadSector(center).neighborhood->values) {
            Check(world.Valid(neighbor.sector) && world.CaptureSector(neighbor.sector).map == created.map, "neighbor not rebound to map generation");
            neighbors.push_back(*world.PackageOf(neighbor.sector));
        }
        Check(neighbors == std::vector<uint32_t>{65537,65536,65538,1,131073,131072,2,0,131074}, "one-ring order changed");
        const auto* hood = world.ReadSector(center).neighborhood;
        std::unordered_set<void*> legacy;
        for (const auto& neighbor : hood->values) legacy.insert(world.Resolve(neighbor.sector));
        std::vector<void*> actual;
        for (auto index : hood->activationOrder) actual.push_back(world.Resolve(hood->values[index].sector));
        Check(actual == std::vector<void*>(legacy.begin(), legacy.end()), "activation effect order changed");
        const int attempts = allocation.attempts;
        Check(!bootstrap.Create(1, 1, Grid()) && !bootstrap.Create(0, 1, Grid()) && allocation.attempts == attempts, "invalid/duplicate map allocated");
        Check(!bootstrap.Retire(created.map) && allocation.live.size() == 10, "active map released its lease");
        Retire(world, bootstrap, created.map);
        Check(allocation.live.empty() && allocation.maps == allocation.freedMaps && allocation.sectors == allocation.freedSectors, "retirement leaked/double-freed adapters");
        Check(!bootstrap.Retire(created.map), "stale map retired twice");
        Check(bool(bootstrap.Create(1, 1, Grid())), "shutdown fixture creation failed");
    }
    Check(allocation.live.empty() && allocation.maps == allocation.freedMaps && allocation.sectors == allocation.freedSectors,
        "runtime shutdown did not release public allocations");
}
void FailureCleanup() {
    for (bool throws : {false, true}) for (int failure = 1; failure <= 10; ++failure) {
        Allocator allocation;
        {
            Runtime world; Bootstrap bootstrap(world, allocation.Hooks());
            allocation.failure = failure; allocation.throwFailure = throws;
            bool rejected = false;
            try { rejected = !bootstrap.Create(1, 1, Grid()); } catch (const std::bad_alloc&) { rejected = true; }
            Check(rejected && world.MapCount() == 0 && world.SectorCount() == 0 && allocation.live.empty(), "failed allocation leaked partial publication");
            Check(allocation.bindings == 0 && allocation.maps == allocation.freedMaps && allocation.sectors == allocation.freedSectors, "failed allocation left native resources");
        }
        Check(allocation.live.empty(), "failed runtime shutdown leaked resources");
    }
    Allocator allocation;
    Runtime world; Bootstrap bootstrap(world, allocation.Hooks());
    for (int attempt : {2, 3}) {
        allocation.attempts = 0; allocation.duplicateAt = attempt;
        Check(!bootstrap.Create(1, 1, Grid()) && allocation.live.empty() && !world.MapCount(), "duplicate sector/map allocation double-freed or published");
    }
}
void CloneAndIndices() {
    Allocator allocation;
    {
        Runtime world; Bootstrap bootstrap(world, allocation.Hooks()); Terrain terrain(world);
        const auto source = bootstrap.Create(1, 1, Grid(2, 2));
        const auto sourceSector = world.Sector(source.map, 0);
        const std::vector<uint32_t> cells(TerrainPage::Cells, 2);
        Check(terrain.Bind(sourceSector, cells), "source terrain bind failed");
        // Clone preparation rebuilds topology from source package identities.
        auto first = bootstrap.Clone(source.map, 5), second = bootstrap.Clone(source.map, 5), third = bootstrap.Clone(source.map, 5);
        Check(first.index == 10000 && second.index == 10001 && third.index == 10002, "private index sequence changed");
        const auto cloneSector = world.Sector(first.map, 0);
        Check(terrain.Capture(sourceSector).page == terrain.Capture(cloneSector).page, "clone copied terrain instead of sharing");
        Check(terrain.Set(cloneSector, 0, 0, 1) && terrain.Get(sourceSector, 0, 0) == 2, "private clone changed source terrain");
        Retire(world, bootstrap, second.map);
        Check(bootstrap.Clone(source.map, 5).index == 10003, "non-recycling retirement changed cursor");
        Retire(world, bootstrap, first.map, true);
        const auto replacement = bootstrap.Clone(source.map, 5);
        Check(replacement.index == 10000 && replacement.map != first.map && !world.Valid(cloneSector), "recycled private index revived stale generation");
        const int attempts = allocation.attempts;
        Check(!bootstrap.Clone(source.map, 0) && !bootstrap.Clone(source.map, 10001) && !bootstrap.Clone(replacement.map) && allocation.attempts == attempts,
            "invalid clone policy allocated adapters");
        const auto raid = bootstrap.Create(107, 107, Grid(1, 1));
        const auto only = bootstrap.Clone(raid.map, 1);
        Check(only.index == 1070000 && !bootstrap.Clone(raid.map, 1), "single-instance capacity changed");
        Retire(world, bootstrap, only.map);
        Check(bootstrap.Clone(raid.map, 1).index == 1070000, "capacity did not recover after retirement");
        Retire(world, bootstrap, source.map);
        Check(terrain.Get(world.Sector(replacement.map, 0), 0, 0) == 2 && !bootstrap.Clone(source.map), "clone depends on retired source allocation");
    }
    Check(allocation.live.empty(), "clone shutdown leaked owned facades");
}
void ReentrantAllocation() {
    Allocator allocation;
    Runtime world; Bootstrap bootstrap(world, allocation.Hooks()); Terrain terrain(world);
    auto geometry = Grid(2, 2);
    allocation.onAllocate = [&] { geometry.width = SectorSize; };
    const auto frozenGeometry = bootstrap.Create(2, 2, geometry);
    Check(bool(frozenGeometry) && world.Capture(frozenGeometry.map).geometry.width == 2 * SectorSize &&
        world.Capture(frozenGeometry.map).sectors.size() == 4, "allocation callback changed prepared geometry");
    Retire(world, bootstrap, frozenGeometry.map);
    auto source = bootstrap.Create(1, 1, Grid(1, 1));
    const std::vector<uint32_t> cells(TerrainPage::Cells, 2);
    Check(terrain.Bind(world.Sector(source.map, 0), cells), "reentry source bind failed");
    PublishedMap winner;
    allocation.onAllocate = [&] { winner = bootstrap.Clone(source.map, 3); };
    Check(!bootstrap.Clone(source.map, 3) && winner.index == 10000 && world.MapCount() == 2, "competing publication was overwritten/leaked");
    Check(bootstrap.Clone(source.map, 3).index == 10001, "failed competing clone advanced cursor");
    allocation.onAllocate = [&] { terrain.Set(world.Sector(source.map, 0), 0, 0, 256); };
    const auto frozen = bootstrap.Clone(source.map, 5);
    Check(bool(frozen) && terrain.Get(world.Sector(frozen.map, 0), 0, 0) == 2 && terrain.Get(world.Sector(source.map, 0), 0, 0) == 258,
        "reentrant terrain write changed prepared clone input");
    allocation.onAllocate = [&] {
        Retire(world, bootstrap, source.map);
        source = bootstrap.Create(1, 1, Grid(1, 1));
    };
    const auto oldCount = world.MapCount();
    Check(!bootstrap.Clone(source.map, 5) && world.MapCount() == oldCount, "source replacement revived in-flight clone");
    Check(bootstrap.Clone(source.map, 5).index == 10003, "replacement template cursor or occupied private slots differs");
}
void GuardsAndChurn() {
    Allocator allocation;
    {
        Runtime world; Bootstrap bootstrap(world, allocation.Hooks());
        const auto source = bootstrap.Create(1, 1, Grid(1, 1));
        const int attempts = allocation.attempts;
        {
            queries::ReadScope scope;
            bool rejected = false;
            try { bootstrap.Clone(source.map); } catch (const std::logic_error&) { rejected = true; }
            Check(rejected && allocation.attempts == attempts, "read-only clone allocated before rejection");
            rejected = false;
            try { bootstrap.Create(2, 2, Grid()); } catch (const std::logic_error&) { rejected = true; }
            Check(rejected && allocation.attempts == attempts, "read-only creation allocated");
        }
        auto worker = std::async(std::launch::async, [&] {
            try { bootstrap.Clone(source.map); } catch (const std::logic_error&) { return true; }
            return false;
        });
        Check(worker.get() && allocation.attempts == attempts, "worker allocated live map resources");
        SectorHandle stale;
        for (int i = 0; i < 256; ++i) {
            const auto map = bootstrap.Clone(source.map, 1);
            Check(bool(map) && world.Sector(map.map, 0) != stale && !world.Valid(stale), "churn revived sector generation");
            stale = world.Sector(map.map, 0);
            Retire(world, bootstrap, map.map);
            Check(allocation.live.size() == 2 && world.MapCount() == 1 && world.SectorCount() == 1, "churn leaked allocations");
        }
    }
    Check(allocation.live.empty(), "churn shutdown leaked allocations");
}
void OwnedDrainGuard() {
    for (bool native : {false, true}) {
    Allocator allocation;
    Runtime world; Bootstrap bootstrap(world, native ? allocation.Hooks() : MapAdapters{});
    entt::registry actors; Membership membership(world, actors);
    const auto map = bootstrap.Create(1, 1, Grid(1, 1));
    const auto actor = actors.create();
    actors.emplace<ecs::Position>(actor, 100, 100, 0); actors.emplace<ecs::MapIndex>(actor, 1);
    Check(membership.Insert(world.Sector(map.map, 0), actor), "owned drain fixture insert failed");
    Check(world.BeginDrain(map.map) && !bootstrap.Retire(map.map) && allocation.live.size() == (native ? 2 : 0), "owned map freed before member drain");
    membership.Drain(world.Sector(map.map, 0));
    Check(!actors.valid(actor) && bootstrap.Retire(map.map) && allocation.live.empty(), "owned drained map did not release allocations");
    }
}
void EntityOnlyWorld() {
    Runtime world; Bootstrap bootstrap(world);
    const auto source = bootstrap.Create(1, 1, Grid(2, 2));
    Check(source && !world.Resolve(source.map), "entity-only world allocated an external map");
    for (auto sector : world.Capture(source.map).sectors) {
        Check(world.Valid(sector) && !world.Resolve(sector), "entity-only sector depends on an external object");
        const auto* hood = world.ReadSector(sector).neighborhood;
        for (size_t i = 0; i < hood->values.size(); ++i)
            Check(hood->activationOrder[i] == i && !world.Resolve(hood->values[i].sector) && world.Valid(hood->values[i].sector),
                "entity-only topology/order contains a native dependency");
    }
    Terrain terrain(world); const auto origin = world.Sector(source.map, 0);
    terrain.Bind(origin, std::vector<uint32_t>(TerrainPage::Cells, 2));
    const auto clone = bootstrap.Clone(source.map);
    const auto target = world.Sector(clone.map, 0);
    Check(clone && !world.Resolve(clone.map) && world.Capture(clone.map).templateMap == source.map,
        "entity-only clone lost template generation");
    terrain.Set(target, 2, 3, 128);
    Check(terrain.Get(target, 100, 150) == 130 && terrain.Get(origin, 100, 150) == 2,
        "entity-only clone corrupted source terrain");
    Retire(world, bootstrap, clone.map, true);
    const auto fresh = bootstrap.Clone(source.map);
    Check(fresh.index == clone.index && fresh.map != clone.map, "entity-only generation recycling failed");
    Retire(world, bootstrap, fresh.map); Retire(world, bootstrap, source.map);
    Check(world.MapCount() == 0 && world.SectorCount() == 0, "entity-only lifecycle leaked ECS state");
}
}
int main() {
    try {
        EntityOnlyWorld(); LayoutAndOwnership(); FailureCleanup(); CloneAndIndices(); ReentrantAllocation(); GuardsAndChurn(); OwnedDrainGuard();
        std::cout << "MAP_BOOTSTRAP_PASSED checks=" << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
