#include "../../SRC/Server/GameServer/ecs/map/MapRuntime.hpp"
#include "../../SRC/Server/GameServer/ecs/ai/AIRuntimeHooks.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include <future>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
int checks{};
void Check(bool value, const char* message) {
    ++checks; if (!value) throw std::runtime_error(message);
}
using namespace ecs::map;
void CheckLifecycle() {
    Runtime world, other;
    Geometry geometry{100, 200, 6400, 12800, 50, 150, 250, 0};
    SectorBinding bindings[]{{7}, {9}};
    const auto epoch = ecs::ai_runtime::spatialEpoch;
    auto map = world.Publish(1, 1, geometry, bindings);
    Check(bool(map), "publication failed");
    Check(world.MapCount() == 1 && world.SectorCount() == 2, "wrong ECS counts");
    Check(ecs::ai_runtime::spatialEpoch == epoch + 1, "AI snapshot not invalidated");
    Check(world.Find(1) == map && world.GeometryOf(map) && *world.GeometryOf(map) == geometry, "map lookup failed");
    auto sector = world.Sector(map, 7);
    Check(world.Valid(sector) && world.PackageOf(sector) == 7, "sector lookup failed");
    Check(world.Locate(1, 7) == sector && !world.Locate(1, 99) && !world.Locate(99, 7), "direct lookup differs");
    Check(world.Locate(1, 7) == sector && world.Locate(1, 7) == sector, "repeated lookup differs");
    Check(!other.Locate(1, 7) && world.Locate(1, 7) == sector, "lookup crossed world boundary");
    Check(!world.Sector(map, 99) && !world.Find(99), "unknown identity resolved");
    Check(!other.Valid(map) && !other.Valid(sector), "cross-world handle accepted");
    auto snapshot = world.Capture(map);
    Check(snapshot.geometry == geometry && snapshot.identity.index == 1 && snapshot.sectors.size() == 2, "snapshot differs");
    Check(world.Current(snapshot), "fresh snapshot rejected");
    Check(!world.Retire(map), "active map retired without draining");
    Check(!world.Publish(1, 1, geometry, {}), "duplicate map accepted");
    SectorBinding duplicates[]{{7}, {7}};
    Check(!world.Publish(2, 1, geometry, duplicates), "duplicate package accepted");
    Check(world.MapCount() == 1 && world.SectorCount() == 2, "failed publication leaked state");
    Check(!world.Publish(0, 1, geometry, {}), "invalid map index accepted");
    Check(world.BeginDrain(map) && !world.BeginDrain(map), "draining is not idempotent");
    Check(!world.Current(snapshot) && !world.Current(world.Capture(map)), "draining snapshot accepted");
    Check(world.Find(1) == map && world.Valid(sector), "callback lookups lost during drain");
    Check(world.Locate(1, 7) == sector, "direct callback lookup lost during drain");
    Check(!world.Publish(1, 1, geometry, {}), "draining map index reused");
    Check(world.Retire(map) && !world.Retire(map), "retirement is not idempotent");
    Check(!world.Valid(map) && !world.Valid(sector) && !world.Find(1), "retired handle resolved");
    Check(!world.Valid(map) && !world.Valid(sector) && !world.Sector(map, 7), "retired lookup resolved");
    Check(!world.Locate(1, 7), "direct lookup survived retirement");
    Check(world.MapCount() == 0 && world.SectorCount() == 0, "retirement leaked state");
    auto replacement = world.Publish(1, 1, geometry, bindings);
    Check(bool(replacement) && replacement != map && !world.Current(snapshot), "recycled map accepted stale snapshot");
    Check(world.Sector(replacement, 7) != sector, "sector generation reused");
    Check(!world.Valid(map) && !world.Valid(sector) && !world.Sector(map, 7), "recycled lookup accepted old generation");
    const auto safeCopy = world.Capture(replacement);
    auto worker = std::async(std::launch::async, [&world, safeCopy] {
        Check(safeCopy.sectors.size() == 2, "worker copy corrupt");
        try { world.Locate(1, 7); } catch (const std::logic_error&) { return true; }
        return false;
    });
    Check(worker.get(), "worker accessed live registry");
    Check(world.BeginDrain(replacement) && world.Retire(replacement), "replacement cleanup failed");
}
void Stress() {
    Runtime world; std::mt19937 random(7821);
    std::unordered_map<int, MapHandle> expected;
    std::vector<Snapshot> stale;
    for (int n = 0; n < 10000; ++n) {
        const int index = 1 + random() % 80;
        if (auto it = expected.find(index); it != expected.end()) {
            auto snapshot = world.Capture(it->second);
            Check(world.Current(snapshot), "live randomized map stale");
            Check(world.BeginDrain(it->second), "random drain failed");
            Check(world.Valid(it->second) && world.Find(index) == it->second, "drain callback lost generation lookup");
            Check(world.Retire(it->second), "random retire failed");
            stale.push_back(std::move(snapshot)); expected.erase(it);
        } else {
            SectorBinding binding{42};
            auto map = world.Publish(index, index, {}, std::span(&binding, 1));
            Check(bool(map), "random publication failed"); expected.emplace(index, map);
        }
        Check(world.MapCount() == expected.size() && world.SectorCount() == expected.size(), "random index diverged");
        Check(world.Locate(index, 42) == (expected.contains(index) ? world.Sector(expected.at(index),42) : SectorHandle{}), "random direct lookup diverged");
        Check(world.Locate(index, 42) == (expected.contains(index) ? world.Sector(expected.at(index),42) : SectorHandle{}), "random repeated lookup diverged");
        if (!stale.empty()) Check(!world.Current(stale[random() % stale.size()]), "stale map revived");
    }
    for (auto [index, map] : expected) Check(world.BeginDrain(map) && world.Retire(map), "stress cleanup failed");
    Check(world.MapCount() == 0 && world.SectorCount() == 0, "stress leaked ECS state");
}
void SectorStorage() {
    Runtime world;
    SectorBinding first{7}, second{9};
    auto a = world.Publish(201, 201, {}, std::span(&first, 1));
    auto b = world.Publish(202, 202, {}, std::span(&second, 1));
    const auto* pinnedGeometry = world.GeometryOf(b);
    auto handle = world.Sector(b, 9);
    const auto pinned = world.Access(handle);
    Check(bool(pinned), "sector components missing");
    auto actor = static_cast<entt::entity>(123);
    pinned.members->values.emplace(actor, true); ++pinned.members->revision;
    pinned.neighborhood->values.push_back({handle}); ++pinned.neighborhood->revision;
    pinned.activation->nearbyPlayers = 3; ++pinned.activation->revision;
    pinned.terrain->clone = true;
    auto snapshot = world.CaptureSector(handle);
    Check(snapshot.members == std::vector{actor} && snapshot.neighbors == std::vector{handle} &&
        snapshot.nearbyPlayers == 3 && snapshot.map == b && world.Current(snapshot), "sector projection differs");
    Check(world.BeginDrain(a) && world.Retire(a), "unrelated map retirement failed");
    Check(world.GeometryOf(b) == pinnedGeometry, "retirement moved another map's geometry");
    for (int n = 0; n < 512; ++n) {
        auto temporary = world.Publish(203, 203, {}, std::span(&first, 1));
        Check(bool(temporary) && world.BeginDrain(temporary) && world.Retire(temporary), "component churn failed");
        auto current = world.Access(handle);
        Check(world.GeometryOf(b) == pinnedGeometry, "map churn moved borrowed geometry");
        Check(current.members == pinned.members && current.neighborhood == pinned.neighborhood &&
            current.activation == pinned.activation && current.terrain == pinned.terrain &&
            current.lifecycle == pinned.lifecycle, "retirement moved a live component");
        Check(pinned.members->values.at(actor) && pinned.terrain->clone && world.Current(snapshot),
            "unrelated retirement corrupted pinned sector state");
    }
    ++pinned.members->revision;
    Check(!world.Current(snapshot), "membership version did not invalidate projection");
    snapshot = world.CaptureSector(handle);
    ++pinned.neighborhood->revision;
    Check(!world.Current(snapshot), "topology version did not invalidate projection");
    snapshot = world.CaptureSector(handle);
    ++pinned.activation->revision;
    Check(!world.Current(snapshot), "activation version did not invalidate projection");
    snapshot = world.CaptureSector(handle);
    auto worker = std::async(std::launch::async, [&world, snapshot] {
        if (snapshot.members.size() != 1 || snapshot.neighbors.size() != 1) return false;
        try { world.Current(snapshot); } catch (const std::logic_error&) { return true; }
        return false;
    });
    Check(worker.get(), "sector projection accessed live registry from worker");
    Check(world.BeginDrain(b) && !world.Current(snapshot), "draining sector projection accepted");
    Check(world.Retire(b) && !world.Access(handle) && !world.Current(snapshot), "retired sector access accepted");
}
void PreparedPublication() {
    Runtime world, other;
    SectorSeed seed;
    seed.neighborhood.values.push_back({{}});
    seed.neighborhood.activationOrder.push_back(0);
    seed.neighborhood.revision = 42;
    seed.terrain.attributes = std::make_shared<TerrainPage>(std::vector<uint32_t>(TerrainPage::Cells, 256));
    const auto page = seed.terrain.attributes;
    SectorBinding duplicate[]{{7, &seed}, {7}};
    const auto epoch = ecs::ai_runtime::spatialEpoch;
    Check(!world.Publish(1, 1, {}, duplicate) && !world.MapCount() && !world.SectorCount(),
        "invalid prepared publication leaked ECS entities");
    Check(seed.neighborhood.values.size() == 1 && seed.neighborhood.revision == 42 &&
        seed.terrain.attributes == page && ecs::ai_runtime::spatialEpoch == epoch,
        "rejected publication consumed seed or invalidated readers");
    SectorBinding binding{7, &seed};
    const auto map = world.Publish(1, 1, {}, std::span(&binding, 1));
    const auto sector = world.Sector(map, 7);
    Check(world.ReadTerrain(sector)->attributes == page && world.ReadSector(sector).neighborhood->revision == 42 &&
        world.ReadSector(sector).neighborhood->values.size() == 1,
        "prepared terrain/topology did not transfer to ECS");
    Check(seed.neighborhood.values.empty() && !seed.terrain.attributes,
        "successful publication retained a second staging copy");
    SectorBinding only{0};
    const auto foreign = other.Publish(2, 2, {}, std::span(&only, 1));
    Check(!world.Publish(10000, 1, {}, std::span(&only, 1), foreign) && world.MapCount() == 1,
        "cross-world instance origin accepted");
    Check(world.BeginDrain(map) && !world.Publish(10000, 1, {}, std::span(&only, 1), map),
        "draining template published a new instance");
    Check(world.Retire(map) && page->Get(0, 0) == 256,
        "retirement invalidated a retained immutable terrain page");
}
}
int main() {
    try { CheckLifecycle(); Stress(); SectorStorage(); PreparedPublication(); std::cout << "MAP_RUNTIME_PASSED checks=" << checks << '\n'; return 0; }
    catch (const std::exception& e) { std::cerr << "MAP_RUNTIME_FAILED " << e.what() << '\n'; return 1; }
}
