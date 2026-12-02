#include "../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorMembership.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <functional>
#include <future>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ecs::map;
int checks{};
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
Geometry Grid(int x = 3, int y = 3) { return {0, 0, x * SectorSize, y * SectorSize, CellSize}; }
void Retire(Runtime& world, Bootstrap& bootstrap, MapHandle map, bool recycle = false) {
    Check(world.BeginDrain(map) && bootstrap.Retire(map, recycle), "fixture retirement failed");
}
void LayoutAndOwnership() {
    Check(Bootstrap::Grid(Grid(2, 2)) == std::vector<uint32_t>{0,1,65536,65537}, "aligned grid differs");
    Check(Bootstrap::Grid({100,300,6401,12801,50}) == std::vector<uint32_t>{0,1,65536,65537,131072,131073,131074,196609}, "historical irregular edge footprint changed");
    Check(Bootstrap::Grid({12800,0,6400,6401,50}) == std::vector<uint32_t>{2,65538,262147}, "historical asymmetric corner footprint changed");
    Check(Bootstrap::Grid({0,0,0,6400,50}).empty() && Bootstrap::Grid({INT32_MAX,0,6400,6400,50}).empty(), "invalid geometry accepted");
    Runtime world; Bootstrap bootstrap(world);
    const auto created = bootstrap.Create(1, 1, Grid());
    Check(bool(created) && created.index == 1 && world.MapCount() == 1 && world.SectorCount() == 9, "owned publication failed");
    const auto center = world.Sector(created.map, 65537);
    std::vector<uint32_t> neighbors;
    for (const auto& neighbor : world.ReadSector(center).neighborhood->values) {
        Check(world.Valid(neighbor.sector) && world.CaptureSector(neighbor.sector).map == created.map, "neighbor not bound to map generation");
        neighbors.push_back(*world.PackageOf(neighbor.sector));
    }
    Check(neighbors == std::vector<uint32_t>{65537,65536,65538,1,131073,131072,2,0,131074}, "one-ring order changed");
    const auto* hood = world.ReadSector(center).neighborhood;
    Check(hood->activationOrder.size() == hood->values.size(), "activation order omitted neighbors");
    for (uint32_t i = 0; i < hood->values.size(); ++i)
        Check(hood->activationOrder[i] == i, "activation order differs from deterministic topology");
    Check(!bootstrap.Retire(created.map) && world.Valid(created.map), "active map retired without draining");
    Retire(world, bootstrap, created.map);
    Check(!world.MapCount() && !world.SectorCount() && !world.Valid(center), "retirement leaked ECS state");
    Check(!bootstrap.Retire(created.map), "stale map retired twice");
}
void FailureCleanup() {
    Runtime world; Bootstrap bootstrap(world);
    const auto source = bootstrap.Create(1, 1, Grid(2, 2));
    Check(bool(source), "invalid publication fixture failed");
    const auto before = world.Capture(source.map);
    for (int i = 0; i < 32; ++i) {
        Check(!bootstrap.Create(1, 1, Grid()) && !bootstrap.Create(0, 1, Grid()) &&
            !bootstrap.Create(2, 0, Grid()) && !bootstrap.Create(2, 2, Grid(0, 1)),
            "duplicate or invalid map published");
        Check(!bootstrap.Clone({}) && !bootstrap.Clone(source.map, 0) && !bootstrap.Clone(source.map, 10001),
            "invalid clone policy published");
        Check(world.MapCount() == 1 && world.SectorCount() == 4 && world.Current(before) &&
            world.PrivateCandidate(source.map, 1) == 10000,
            "rejected publication leaked rows, consumed capacity or invalidated source");
    }
    const auto clone = bootstrap.Clone(source.map, 1);
    Check(clone && !bootstrap.Clone(source.map, 1) && world.MapCount() == 2 && world.SectorCount() == 8,
        "capacity rejection changed publication state");
    Retire(world, bootstrap, clone.map, true);
    Retire(world, bootstrap, source.map);
    Check(!world.MapCount() && !world.SectorCount(), "rejected publication cleanup leaked rows");
}
void CloneAndIndices() {
    {
        Runtime world; Bootstrap bootstrap(world); Terrain terrain(world);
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
        Check(!bootstrap.Clone(source.map, 0) && !bootstrap.Clone(source.map, 10001) && !bootstrap.Clone(replacement.map),
            "invalid clone policy changed ECS state");
        const auto raid = bootstrap.Create(107, 107, Grid(1, 1));
        const auto only = bootstrap.Clone(raid.map, 1);
        Check(only.index == 1070000 && !bootstrap.Clone(raid.map, 1), "single-instance capacity changed");
        Retire(world, bootstrap, only.map);
        Check(bootstrap.Clone(raid.map, 1).index == 1070000, "capacity did not recover after retirement");
        Retire(world, bootstrap, source.map);
        Check(terrain.Get(world.Sector(replacement.map, 0), 0, 0) == 2 && !bootstrap.Clone(source.map), "clone depends on retired source allocation");
    }
}
void ReentrantDrain() {
    Runtime world; Bootstrap bootstrap(world);
    entt::registry actors; Membership membership(world, actors);
    const auto source = bootstrap.Create(1, 1, Grid(2, 1));
    const auto first = world.Sector(source.map, 0), second = world.Sector(source.map, 1);
    for (int x : {100, SectorSize + 100}) {
        const auto actor = actors.create();
        actors.emplace<ecs::Position>(actor, x, 100, 0); actors.emplace<ecs::MapIndex>(actor, 1);
        Check(membership.Insert(membership.At(1, x, 100), actor), "reentrant drain fixture insert failed");
    }
    struct Context { Runtime& world; Bootstrap& bootstrap; Membership& membership; MapHandle map; SectorHandle first, second; int callbacks{}; };
    Context context{world, bootstrap, membership, source.map, first, second};
    MembershipHooks hooks{}; hooks.context = &context;
    hooks.disposeCharacter = [](void* p, entt::registry& actors, entt::entity actor) {
        auto& c = *static_cast<Context*>(p); ++c.callbacks;
        Check(c.world.Find(1) == c.map && c.world.IsDraining(c.map), "callback lost draining identity");
        Check(c.world.ReadLifecycle(c.first)->closed && c.world.ReadLifecycle(c.second)->closed,
            "callback observed a partially open map");
        Check(!c.bootstrap.Clone(c.map) && !c.bootstrap.Create(1, 1, Grid()),
            "callback reused a draining source/index");
        Check(!lifecycle::Drain(c.world, c.membership, c.map), "recursive drain emitted callbacks");
        if (c.callbacks == 1) {
            Check(!c.bootstrap.Retire(c.map), "callback retired map while another sector still had members");
            const auto unrelated = c.bootstrap.Create(2, 2, Grid(1, 1));
            Check(bool(unrelated), "callback could not publish an independent map");
            Retire(c.world, c.bootstrap, unrelated.map);
        }
        actors.destroy(actor);
    };
    membership.Configure(hooks);
    Check(lifecycle::Drain(world, membership, source.map) && context.callbacks == 2,
        "reentrant drain missed or duplicated callbacks");
    Check(actors.storage<entt::entity>().free_list() == 0 && bootstrap.Retire(source.map),
        "reentrant drain left actors or failed retirement");
    const auto fresh = bootstrap.Create(1, 1, Grid(2, 1));
    Check(fresh && fresh.map != source.map && !world.Valid(first) && !world.Valid(second),
        "reentrant lifecycle revived stale generations");
    Retire(world, bootstrap, fresh.map);
}
void GuardsAndChurn() {
    {
        Runtime world; Bootstrap bootstrap(world);
        const auto source = bootstrap.Create(1, 1, Grid(1, 1));
        {
            queries::ReadScope scope;
            bool rejected = false;
            try { bootstrap.Clone(source.map); } catch (const std::logic_error&) { rejected = true; }
            Check(rejected && world.MapCount() == 1 && world.SectorCount() == 1, "read-only clone changed ECS state");
            rejected = false;
            try { bootstrap.Create(2, 2, Grid()); } catch (const std::logic_error&) { rejected = true; }
            Check(rejected && world.MapCount() == 1 && world.SectorCount() == 1, "read-only creation changed ECS state");
        }
        auto worker = std::async(std::launch::async, [&] {
            try { bootstrap.Clone(source.map); } catch (const std::logic_error&) { return true; }
            return false;
        });
        Check(worker.get() && world.MapCount() == 1 && world.SectorCount() == 1, "worker accessed live map resources");
        SectorHandle stale;
        for (int i = 0; i < 256; ++i) {
            const auto map = bootstrap.Clone(source.map, 1);
            Check(bool(map) && world.Sector(map.map, 0) != stale && !world.Valid(stale), "churn revived sector generation");
            stale = world.Sector(map.map, 0);
            Retire(world, bootstrap, map.map);
            Check(world.MapCount() == 1 && world.SectorCount() == 1, "churn leaked ECS entities");
        }
    }
}
void OwnedDrainGuard() {
    Runtime world; Bootstrap bootstrap(world);
    entt::registry actors; Membership membership(world, actors);
    const auto map = bootstrap.Create(1, 1, Grid(1, 1));
    const auto actor = actors.create();
    actors.emplace<ecs::Position>(actor, 100, 100, 0); actors.emplace<ecs::MapIndex>(actor, 1);
    Check(membership.Insert(world.Sector(map.map, 0), actor), "owned drain fixture insert failed");
    Check(world.BeginDrain(map.map) && !bootstrap.Retire(map.map) && world.Valid(map.map),
        "owned map retired before member drain");
    membership.Drain(world.Sector(map.map, 0));
    Check(!actors.valid(actor) && bootstrap.Retire(map.map) && !world.MapCount() && !world.SectorCount(),
        "owned drained map did not release ECS rows");
}
void EntityOnlyWorld() {
    Runtime world; Bootstrap bootstrap(world);
    const auto source = bootstrap.Create(1, 1, Grid(2, 2));
    Check(source && world.Valid(source.map), "ECS world did not publish the source generation");
    for (auto sector : world.Capture(source.map).sectors) {
        Check(world.Valid(sector) && world.CaptureSector(sector).map == source.map, "ECS sector has an invalid parent generation");
        const auto* hood = world.ReadSector(sector).neighborhood;
        for (size_t i = 0; i < hood->values.size(); ++i)
            Check(hood->activationOrder[i] == i && world.Valid(hood->values[i].sector),
                "ECS topology/activation order differs");
    }
    Terrain terrain(world); const auto origin = world.Sector(source.map, 0);
    terrain.Bind(origin, std::vector<uint32_t>(TerrainPage::Cells, 2));
    const auto clone = bootstrap.Clone(source.map);
    const auto target = world.Sector(clone.map, 0);
    Check(clone && world.Capture(clone.map).templateMap == source.map,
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
        EntityOnlyWorld(); LayoutAndOwnership(); FailureCleanup(); CloneAndIndices(); ReentrantDrain(); GuardsAndChurn(); OwnedDrainGuard();
        std::cout << "MAP_BOOTSTRAP_PASSED checks=" << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
