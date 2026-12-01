#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/SpatialHelpers.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <future>
#include <iostream>
#include <stdexcept>

entt::registry g_registry;
SECTREE_MANAGER::SECTREE_MANAGER() = default;
SECTREE_MANAGER::~SECTREE_MANAGER() = default;

namespace {
using namespace ecs::map;
namespace q = ecs::map::queries;
int checks{};
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
template<class T> T* Opaque(uintptr_t value) { return reinterpret_cast<T*>(value); }
struct World {
    SECTREE_MANAGER manager;
    Runtime& runtime = manager.MapRuntime();
    MapHandle map;
    SectorHandle a, b;
    World() { Publish(); }
    void Publish() {
        const SectorBinding bindings[]{{0, Opaque<SECTREE>(16)}, {1, Opaque<SECTREE>(32)}};
        map = runtime.Publish(3, 3, {}, Opaque<SECTREE_MAP>(48), bindings);
        Check(bool(map), "helper fixture publication failed");
        a = runtime.Sector(map, 0); b = runtime.Sector(map, 1);
        runtime.Access(a).neighborhood->values = {{Opaque<SECTREE>(0xdead), a}, {Opaque<SECTREE>(0xdead), b}};
        runtime.Access(b).neighborhood->values = {{Opaque<SECTREE>(0xdead), b}, {Opaque<SECTREE>(0xdead), a}};
    }
    entt::entity Add(SectorHandle target) {
        const auto e = g_registry.create();
        g_registry.emplace<ecs::Position>(e, target == a ? 100 : 6500, 100, 0);
        g_registry.emplace<ecs::MapIndex>(e, 3);
        g_registry.emplace<ecs::SpatialKindTag>(e, ecs::SpatialKind::TypedLoot);
        Check(manager.MembershipOps().Insert(target, e), "helper fixture insertion failed");
        return e;
    }
    size_t Walk(entt::entity source) {
        size_t count{};
        ecs::ForEachAround(g_registry, source, [&](entt::entity) { ++count; });
        return count;
    }
};
void PublishedOwnership() {
    World w;
    const auto actor = w.Add(w.a), neighbor = w.Add(w.b);
    Check(ecs::SectorHandleAt(3, 100, 100) == w.a && ecs::SectorHandleAt(3, 6500, 100) == w.b,
        "coordinate lookup did not return ECS sector identities");
    Check(!ecs::SectorHandleAt(99, 100, 100), "missing map produced a sector");
    Check(w.Walk(actor) == 2, "helper required native neighborhood pointers");
    for (const SectorHandle invalid : {SectorHandle{}, w.b, SectorHandle{w.a.entity, w.a.world + 1}}) {
        g_registry.get<ecs::SectorPlacement>(actor).owner = invalid;
        Check(w.Walk(actor) == 0, "invalid ownership recovered from coordinates or another sector");
        ecs::RemoveFromSector(g_registry, actor);
        Check(w.runtime.ReadMembers(w.a)->values.contains(actor) && q::Owner(w.runtime, g_registry, neighbor) == w.b,
            "invalid ownership removed a different sector membership");
    }
    g_registry.get<ecs::SectorPlacement>(actor).owner = w.a;
    Check(w.Walk(actor) == 2, "restored ownership lost the neighborhood");
    bool blocked = false;
    q::VisitAround(w.runtime, g_registry, w.a, [&](entt::entity) {
        try { ecs::RemoveFromSector(g_registry, actor); }
        catch (const std::logic_error&) { blocked = true; }
    });
    Check(blocked && q::Owner(w.runtime, g_registry, actor) == w.a, "helper bypassed read-only mutation guard");
    Check(std::async(std::launch::async, [&] {
        try { w.Walk(entt::null); } catch (const std::logic_error&) { return true; } return false;
    }).get(), "query helper read the actor registry on a worker thread");
    Check(std::async(std::launch::async, [&] {
        try { ecs::RemoveFromSector(g_registry, entt::null); } catch (const std::logic_error&) { return true; } return false;
    }).get(), "removal helper bypassed owner-thread enforcement");
    Check(w.runtime.BeginDrain(w.map) && w.Walk(actor) == 2, "draining hid members before cleanup");
    ecs::RemoveFromSector(g_registry, actor);
    Check(!q::Owner(w.runtime, g_registry, actor) && !g_registry.all_of<ecs::SectorPlacement>(actor), "helper failed to detach during drain");
    ecs::RemoveFromSector(g_registry, neighbor);
    Check(w.runtime.Retire(w.map), "helper fixture retirement failed");
    g_registry.clear();
}
void CallbackAndReuse() {
    World w;
    const auto actor = w.Add(w.a), peer = w.Add(w.b);
    size_t visited{};
    ecs::ForEachAround(g_registry, actor, [&](entt::entity current) {
        ++visited;
        ecs::RemoveFromSector(g_registry, current == actor ? peer : actor);
    });
    Check(visited == 1, "helper visited a member removed by an earlier callback");
    g_registry.clear();
    const auto staleActor = w.Add(w.a);
    const auto staleOwner = w.a;
    Check(w.runtime.BeginDrain(w.map) && w.runtime.Retire(w.map), "unowned fixture retirement failed");
    w.Publish();
    const auto replacement = w.Add(w.a);
    Check(w.a != staleOwner && w.Walk(staleActor) == 0, "map/address reuse revived an old owner");
    ecs::RemoveFromSector(g_registry, staleActor);
    Check(q::Owner(w.runtime, g_registry, replacement) == w.a, "stale removal detached a replacement map member");
    g_registry.destroy(staleActor);
    Check(w.Walk(staleActor) == 0, "retired actor generation entered the query");
    g_registry.clear();
}
void WholeMapQueries() {
    World w;
    const auto a = w.Add(w.a), b = w.Add(w.b);
    Check(ecs::MapHandleForIndex(3) == w.map && !ecs::MapHandleForIndex(99), "map lookup did not use ECS identity");
    const SectorBinding binding{0, Opaque<SECTREE>(64)};
    const auto otherMap = w.runtime.Publish(99, 99, {}, Opaque<SECTREE_MAP>(80), std::span(&binding, 1));
    const auto foreign = g_registry.create();
    g_registry.emplace<ecs::Position>(foreign, 100, 100, 0); g_registry.emplace<ecs::MapIndex>(foreign, 99);
    Check(w.manager.MembershipOps().Insert(w.runtime.Sector(otherMap, 0), foreign), "second map fixture insertion failed");
    std::vector<entt::entity> found;
    ecs::ForEachInMap(g_registry, w.map, [&](entt::entity e) { found.push_back(e); });
    Check(found.size() == 2 && std::find(found.begin(), found.end(), foreign) == found.end(), "whole-map query crossed map boundaries");
    size_t invalidVisits{};
    ecs::ForEachInMap(g_registry, {w.map.entity, w.map.world + 1}, [&](entt::entity) { ++invalidVisits; });
    ecs::ForEachInMap(g_registry, {}, [&](entt::entity) { ++invalidVisits; });
    Check(invalidVisits == 0, "empty/foreign map queried actor members");
    Check(std::async(std::launch::async, [&] {
        try { ecs::MapHandleForIndex(3); } catch (const std::logic_error&) { return true; } return false;
    }).get(), "worker entered map-index lookup");
    Check(std::async(std::launch::async, [&] {
        try { ecs::ForEachInMap(g_registry, {}, [](entt::entity) {}); }
        catch (const std::logic_error&) { return true; } return false;
    }).get(), "empty map bypassed worker rejection");

    size_t movedVisits{};
    ecs::ForEachInMap(g_registry, w.map, [&](entt::entity current) {
        ++movedVisits;
        const auto later = current == a ? b : a;
        const auto target = q::Owner(w.runtime, g_registry, current);
        g_registry.get<ecs::Position>(later).x = target == w.a ? 100 : 6500;
        Check(w.manager.MembershipOps().Insert(target, later), "callback relocation failed");
    });
    Check(movedVisits == 1, "whole-map snapshot visited a relocated captured sector member");
    size_t spawnVisits{};
    ecs::ForEachInMap(g_registry, w.map, [&](entt::entity) { if (++spawnVisits == 1) w.Add(w.a); });
    Check(spawnVisits == 2, "new actor joined a running whole-map snapshot");

    const auto retired = w.map;
    size_t retirementVisits{};
    ecs::ForEachInMap(g_registry, retired, [&](entt::entity) {
        ++retirementVisits;
        Check(w.runtime.BeginDrain(retired) && w.runtime.Retire(retired), "callback retirement failed");
        w.Publish(); w.Add(w.a);
    });
    Check(retirementVisits == 1 && retired != w.map, "callback queried a replacement map generation");
    size_t staleVisits{};
    ecs::ForEachInMap(g_registry, retired, [&](entt::entity) { ++staleVisits; });
    Check(staleVisits == 0, "retired map handle recovered through index/address reuse");
    Check(q::Owner(w.runtime, g_registry, foreign) == w.runtime.Sector(otherMap, 0), "map retirement detached a foreign member");
    g_registry.clear();
}
}
int main() {
    try { PublishedOwnership(); CallbackAndReuse(); WholeMapQueries(); std::cout << "SPATIAL_HELPERS_PASSED checks=" << checks << '\n'; return 0; }
    catch (const std::exception& error) { std::cerr << "SPATIAL_HELPERS_FAILED " << error.what() << '\n'; return 1; }
}
