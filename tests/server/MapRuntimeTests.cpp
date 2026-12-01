#include "../../SRC/Server/GameServer/ecs/map/MapRuntime.hpp"
#include "../../SRC/Server/GameServer/ecs/ai/AIRuntimeHooks.hpp"
#include <future>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
int checks{};
void Check(bool value, const char* message) {
    ++checks; if (!value) throw std::runtime_error(message);
}
// Opaque adapters: this suite tests ECS identity/lifecycle, never dereferences
// these addresses. The GameServer CLI suite uses real maps and real sectors.
template<class T> T* Adapter(uintptr_t id) { return reinterpret_cast<T*>(id); }
using namespace ecs::map;
void CheckLifecycle() {
    Runtime world, other;
    Geometry geometry{100, 200, 6400, 12800, 50, 150, 250, 0};
    SectorBinding bindings[]{{7, Adapter<SECTREE>(16)}, {9, Adapter<SECTREE>(32)}};
    const auto epoch = ecs::ai_runtime::spatialEpoch;
    auto map = world.Publish(1, 1, geometry, Adapter<SECTREE_MAP>(48), bindings);
    Check(bool(map), "publication failed");
    Check(world.MapCount() == 1 && world.SectorCount() == 2, "wrong ECS counts");
    Check(ecs::ai_runtime::spatialEpoch == epoch + 1, "AI snapshot not invalidated");
    Check(world.Find(1) == map && world.Resolve(map) == Adapter<SECTREE_MAP>(48), "map lookup failed");
    auto sector = world.Sector(map, 7);
    Check(world.Valid(sector) && world.Resolve(sector) == bindings[0].facade, "sector lookup failed");
    Check(world.Lookup(1, 7) == bindings[0].facade && !world.Lookup(1, 99) && !world.Lookup(99, 7), "direct lookup differs");
    Check(world.Lookup(1, 7) == bindings[0].facade && world.Lookup(1, 7) == bindings[0].facade, "repeated lookup differs");
    Check(!other.Lookup(1, 7) && world.Lookup(1, 7) == bindings[0].facade, "lookup cache crossed world boundary");
    Check(!world.Sector(map, 99) && !world.Find(99), "unknown identity resolved");
    Check(!other.Valid(map) && !other.Valid(sector), "cross-world handle accepted");
    auto snapshot = world.Capture(map);
    Check(snapshot.geometry == geometry && snapshot.identity.index == 1 && snapshot.sectors.size() == 2, "snapshot differs");
    Check(world.Current(snapshot), "fresh snapshot rejected");
    Check(!world.Retire(map), "active map retired without draining");
    Check(!world.Publish(1, 1, geometry, Adapter<SECTREE_MAP>(64), {}), "duplicate map accepted");
    SectorBinding duplicates[]{{7, Adapter<SECTREE>(16)}, {7, Adapter<SECTREE>(32)}};
    Check(!world.Publish(2, 1, geometry, Adapter<SECTREE_MAP>(64), duplicates), "duplicate package accepted");
    duplicates[1] = {9, duplicates[0].facade};
    Check(!world.Publish(2, 1, geometry, Adapter<SECTREE_MAP>(64), duplicates), "duplicate sector adapter accepted");
    duplicates[1] = {9, nullptr};
    Check(!world.Publish(2, 1, geometry, Adapter<SECTREE_MAP>(64), duplicates), "null sector accepted");
    Check(world.MapCount() == 1 && world.SectorCount() == 2, "failed publication leaked state");
    Check(!world.Publish(0, 1, geometry, Adapter<SECTREE_MAP>(64), {}), "invalid map index accepted");
    Check(world.BeginDrain(map) && !world.BeginDrain(map), "draining is not idempotent");
    Check(!world.Current(snapshot) && !world.Current(world.Capture(map)), "draining snapshot accepted");
    Check(world.Resolve(map) && world.Resolve(sector), "callback lookups lost during drain");
    Check(world.Lookup(1, 7) == bindings[0].facade, "direct callback lookup lost during drain");
    Check(!world.Publish(1, 1, geometry, Adapter<SECTREE_MAP>(64), {}), "draining map index reused");
    Check(world.Retire(map) && !world.Retire(map), "retirement is not idempotent");
    Check(!world.Valid(map) && !world.Valid(sector) && !world.Find(1), "retired handle resolved");
    Check(!world.Resolve(map) && !world.Resolve(sector) && !world.Sector(map, 7), "retired lookup resolved");
    Check(!world.Lookup(1, 7), "direct lookup survived retirement");
    Check(world.MapCount() == 0 && world.SectorCount() == 0, "retirement leaked state");
    auto replacement = world.Publish(1, 1, geometry, Adapter<SECTREE_MAP>(48), bindings);
    Check(bool(replacement) && replacement != map && !world.Current(snapshot), "recycled map accepted stale snapshot");
    Check(world.Sector(replacement, 7) != sector, "sector generation reused");
    Check(!world.Resolve(map) && !world.Resolve(sector) && !world.Sector(map, 7), "recycled lookup accepted old generation");
    const auto safeCopy = world.Capture(replacement);
    auto worker = std::async(std::launch::async, [&world, safeCopy] {
        Check(safeCopy.sectors.size() == 2, "worker copy corrupt");
        try { world.Lookup(1, 7); } catch (const std::logic_error&) { return true; }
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
            Check(world.Resolve(it->second) != nullptr, "drain callback lost adapter");
            Check(world.Retire(it->second), "random retire failed");
            stale.push_back(std::move(snapshot)); expected.erase(it);
        } else {
            SectorBinding binding{42, Adapter<SECTREE>(uintptr_t(index) * 16)};
            auto map = world.Publish(index, index, {}, Adapter<SECTREE_MAP>(uintptr_t(index) * 32), std::span(&binding, 1));
            Check(bool(map), "random publication failed"); expected.emplace(index, map);
        }
        Check(world.MapCount() == expected.size() && world.SectorCount() == expected.size(), "random index diverged");
        Check(world.Lookup(index, 42) == (expected.contains(index) ? Adapter<SECTREE>(uintptr_t(index) * 16) : nullptr), "random direct lookup diverged");
        Check(world.Lookup(index, 42) == (expected.contains(index) ? Adapter<SECTREE>(uintptr_t(index) * 16) : nullptr), "random repeated lookup diverged");
        if (!stale.empty()) Check(!world.Current(stale[random() % stale.size()]), "stale map revived");
    }
    for (auto [index, map] : expected) Check(world.BeginDrain(map) && world.Retire(map), "stress cleanup failed");
    Check(world.MapCount() == 0 && world.SectorCount() == 0, "stress leaked ECS state");
}
void SectorStorage() {
    Runtime world;
    SectorBinding first{7, Adapter<SECTREE>(16)}, second{9, Adapter<SECTREE>(32)};
    auto a = world.Publish(201, 201, {}, Adapter<SECTREE_MAP>(48), std::span(&first, 1));
    auto b = world.Publish(202, 202, {}, Adapter<SECTREE_MAP>(64), std::span(&second, 1));
    const auto* pinnedGeometry = world.GeometryOf(b);
    auto handle = world.Sector(b, 9);
    const auto pinned = world.Access(handle);
    Check(bool(pinned), "sector components missing");
    auto actor = static_cast<entt::entity>(123);
    pinned.members->values.emplace(actor, true); ++pinned.members->revision;
    pinned.neighborhood->values.push_back({second.facade, handle}); ++pinned.neighborhood->revision;
    pinned.activation->nearbyPlayers = 3; ++pinned.activation->revision;
    pinned.terrain->clone = true;
    auto snapshot = world.CaptureSector(handle);
    Check(snapshot.members == std::vector{actor} && snapshot.neighbors == std::vector{handle} &&
        snapshot.nearbyPlayers == 3 && snapshot.map == b && world.Current(snapshot), "sector projection differs");
    Check(world.BeginDrain(a) && world.Retire(a), "unrelated map retirement failed");
    Check(world.GeometryOf(b) == pinnedGeometry, "retirement moved another map's geometry");
    for (int n = 0; n < 512; ++n) {
        auto temporary = world.Publish(203, 203, {}, Adapter<SECTREE_MAP>(80), std::span(&first, 1));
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
}
int main() {
    try { CheckLifecycle(); Stress(); SectorStorage(); std::cout << "MAP_RUNTIME_PASSED checks=" << checks << '\n'; return 0; }
    catch (const std::exception& e) { std::cerr << "MAP_RUNTIME_FAILED " << e.what() << '\n'; return 1; }
}
