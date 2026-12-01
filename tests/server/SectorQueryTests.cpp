#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/components/spatial_components.hpp"
#include "../../SRC/Server/GameServer/ecs/ai/AIRuntimeHooks.hpp"
#include <future>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ecs::map;
namespace q = ecs::map::queries;
int checks{};
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
template<class T> T* Opaque(uintptr_t n) { return reinterpret_cast<T*>(n); }
struct World {
    Runtime runtime;
    entt::registry actors;
    MapHandle map;
    SectorHandle a, b, c;
    World() {
        SectorBinding bindings[]{{1, Opaque<SECTREE>(16)}, {2, Opaque<SECTREE>(32)}, {3, Opaque<SECTREE>(48)}};
        map = runtime.Publish(1, 1, {}, Opaque<SECTREE_MAP>(64), bindings);
        a = runtime.Sector(map, 1); b = runtime.Sector(map, 2); c = runtime.Sector(map, 3);
        // Poisoned facade caches prove the ECS walker reads handles/components.
        runtime.Access(a).neighborhood->values = {{Opaque<SECTREE>(0xdead), a}, {Opaque<SECTREE>(0xdead), b}, {nullptr, b}, {nullptr, {}}};
        runtime.Access(b).neighborhood->values = {{nullptr, a}, {nullptr, c}};
        runtime.Access(c).neighborhood->values = {{nullptr, b}};
    }
    entt::entity Add(SectorHandle sector) {
        q::RequireMutable();
        const auto e = actors.create(); actors.emplace<ecs::SectorPlacement>(e, 1, 0u, 0u, sector);
        auto state = runtime.Access(sector); state.members->values.emplace(e, false); ++state.members->revision;
        ecs::ai_runtime::SpatialChanged(); return e;
    }
    void Move(entt::entity e, SectorHandle to) {
        q::RequireMutable();
        auto& placement = actors.get<ecs::SectorPlacement>(e);
        auto from = runtime.Access(placement.owner); from.members->values.erase(e); ++from.members->revision;
        auto target = runtime.Access(to); target.members->values.emplace(e, false); ++target.members->revision;
        placement.owner = to; ecs::ai_runtime::SpatialChanged();
    }
};
std::vector<entt::entity> Visit(const World& world, const q::Members& members) {
    std::vector<entt::entity> result;
    auto add = [&](entt::entity e) { result.push_back(e); };
    members.ForEach(world.runtime, world.actors, add); return result;
}
void OrderingAndIsolation() {
    static_assert(sizeof(q::Member) == 16);
    World w; const auto a1 = w.Add(w.a), a2 = w.Add(w.a), b = w.Add(w.b), c = w.Add(w.c);
    const auto own = q::Around(w.runtime, w.actors, w.a, 0);
    Check(own.values.size() == 2, "zero-ring query omitted local members");
    auto expected = Visit(w, own); expected.push_back(b);
    auto around = q::Around(w.runtime, w.actors, w.a);
    Check(Visit(w, around) == expected, "one-ring order/dedup differs");
    std::vector<entt::entity> readOnly;
    q::VisitAround(w.runtime, w.actors, w.a, [&](entt::entity e) { readOnly.push_back(e); });
    Check(readOnly == expected, "in-place order differs from callback snapshot");
    expected.push_back(c);
    Check(Visit(w, q::Around(w.runtime, w.actors, w.a, 2)) == expected, "breadth-first ring order differs");
    Check(Visit(w, q::Around(w.runtime, w.actors, w.a, 20)) == expected, "cycle/repeated edge duplicated members");
    Check(q::Around(w.runtime, w.actors, w.a, -1).values.empty() && q::Around(w.runtime, w.actors, {}).values.empty(), "invalid origin/ring accepted");
    Check(q::Contains(w.runtime, w.actors, w.a, a1) && !q::Contains(w.runtime, w.actors, w.b, a1), "membership identity differs");
    SectorBinding binding{4, Opaque<SECTREE>(80)};
    const auto other = w.runtime.Publish(2, 2, {}, Opaque<SECTREE_MAP>(96), std::span(&binding, 1));
    const auto remote = w.runtime.Sector(other, 4); const auto outsider = w.Add(remote);
    Runtime different;
    auto alienMap = different.Publish(3, 3, {}, Opaque<SECTREE_MAP>(112), std::span(&binding, 1));
    auto alien = different.Sector(alienMap, 4);
    w.runtime.Access(w.a).neighborhood->values.push_back({nullptr, remote});
    w.runtime.Access(w.a).neighborhood->values.push_back({nullptr, alien});
    Check(Visit(w, q::Around(w.runtime, w.actors, w.a, 10)) == expected, "neighbor escaped its parent map/world");
    const auto all = Visit(w, q::InMap(w.runtime, w.actors, w.map));
    Check(all.size() == 4 && std::find(all.begin(), all.end(), outsider) == all.end(), "map query leaked an instance");
    w.Move(a2, w.c);
    const auto current = Visit(w, around);
    Check(current.size() == 2 && std::find(current.begin(), current.end(), a2) == current.end(), "snapshot visited moved member");
    w.actors.destroy(b); const auto reused = w.Add(w.b);
    Check(reused != b && !q::Contains(w.runtime, w.actors, w.b, b), "actor generation was reused");
    const auto afterReuse = Visit(w, around);
    Check(afterReuse.size() == 1 && afterReuse[0] == a1, "snapshot visited recycled actor");
}
void MutatingCallbacks() {
    World w; w.Add(w.a); w.Add(w.a); w.Add(w.a); w.Add(w.b);
    const auto captured = q::Around(w.runtime, w.actors, w.a);
    int calls{};
    auto retire = [&](entt::entity) {
        ++calls;
        Check(w.runtime.BeginDrain(w.map) && w.runtime.Retire(w.map), "callback retirement failed");
    };
    captured.ForEach(w.runtime, w.actors, retire);
    Check(calls == 1 && Visit(w, captured).empty(), "callback accessed retired cached component");
    SectorBinding replacement{1, Opaque<SECTREE>(16)};
    auto next = w.runtime.Publish(1, 1, {}, Opaque<SECTREE_MAP>(64), std::span(&replacement, 1));
    Check(next != w.map && Visit(w, captured).empty(), "same address/index revived stale query");

    World moving; moving.Add(moving.a); moving.Add(moving.a); moving.Add(moving.a);
    const auto members = q::Around(moving.runtime, moving.actors, moving.a);
    const auto displaced = members.values.at(1).entity;
    std::vector<entt::entity> visited;
    auto move = [&](entt::entity e) {
        visited.push_back(e);
        if (visited.size() == 1) moving.Move(displaced, moving.c);
    };
    members.ForEach(moving.runtime, moving.actors, move);
    Check(visited.size() == 2 && std::find(visited.begin(), visited.end(), displaced) == visited.end(), "callback cache ignored placement change");
}
void OwnerAndReadScope() {
    World w; w.Add(w.a);
    Check(std::async(std::launch::async, [&] {
        try { q::Around(w.runtime, w.actors, {}); } catch (const std::logic_error&) { return true; } return false;
    }).get(), "empty live query bypassed owner check");
    Check(std::async(std::launch::async, [&] {
        try { q::Members empty; auto noop = [](entt::entity) {}; empty.ForEach(w.runtime, w.actors, noop); }
        catch (const std::logic_error&) { return true; } return false;
    }).get(), "empty callback snapshot bypassed owner check");
    bool blocked = false;
    q::VisitAround(w.runtime, w.actors, w.a, [&](entt::entity) {
        try { w.runtime.BeginDrain(w.map); } catch (const std::logic_error&) { blocked = true; }
    });
    Check(blocked && w.runtime.Current(w.runtime.Capture(w.map)), "read walk allowed map retirement");
    try { q::VisitAround(w.runtime, w.actors, w.a, [](entt::entity) { throw std::runtime_error("visitor"); }); }
    catch (const std::runtime_error&) {}
    Check(w.runtime.BeginDrain(w.map) && w.runtime.Retire(w.map), "exception leaked read scope");
}
void ReuseDuringCallback() {
    World w;
    SectorBinding binding{42, Opaque<SECTREE>(128)};
    for (int n = 0; n < 512; ++n) {
        const auto map = w.runtime.Publish(10000, 1, {}, Opaque<SECTREE_MAP>(144), std::span(&binding, 1));
        const auto sector = w.runtime.Sector(map, 42);
        const auto first = w.Add(sector), second = w.Add(sector);
        const auto captured = q::Around(w.runtime, w.actors, sector);
        MapHandle replacement; SectorHandle next; int calls{};
        auto replace = [&](entt::entity) {
            ++calls;
            Check(w.runtime.BeginDrain(map) && w.runtime.Retire(map), "stress callback retirement failed");
            replacement = w.runtime.Publish(10000, 1, {}, Opaque<SECTREE_MAP>(144), std::span(&binding, 1));
            next = w.runtime.Sector(replacement, 42);
            for (const auto actor : {first, second}) {
                w.actors.get<ecs::SectorPlacement>(actor).owner = next;
                w.runtime.Access(next).members->values.emplace(actor, false);
            }
        };
        captured.ForEach(w.runtime, w.actors, replace);
        Check(calls == 1 && next != sector && Visit(w, captured).empty(), "same-index reuse crossed a callback generation");
        Check(Visit(w, q::Around(w.runtime, w.actors, next)).size() == 2, "replacement lost reinserted actors");
        Check(w.runtime.BeginDrain(replacement) && w.runtime.Retire(replacement), "replacement cleanup failed");
        w.actors.destroy(first); w.actors.destroy(second);
    }
}
void ActorOwnership() {
    World w;
    const auto actor = w.Add(w.a);
    Check(q::Owner(w.runtime, w.actors, actor) == w.a, "ECS owner required a native facade");
    Check(!q::Owner(w.runtime, w.actors, entt::null), "null actor has a sector owner");
    auto& placement = w.actors.get<ecs::SectorPlacement>(actor);
    placement.mapIndex = 99; placement.sectorX = 99999;
    Check(q::Owner(w.runtime, w.actors, actor) == w.a, "ownership followed uncommitted position instead of membership");
    placement.owner = w.b;
    Check(!q::Owner(w.runtime, w.actors, actor), "owner accepted a placement without matching membership");
    placement.owner = {w.a.entity, w.a.world + 1};
    Check(!q::Owner(w.runtime, w.actors, actor), "owner crossed runtime identity");
    placement.owner = {};
    Check(!q::Owner(w.runtime, w.actors, actor), "coordinates revived a missing owner");
    placement.owner = w.a;
    Check(std::async(std::launch::async, [&] {
        try { q::Owner(w.runtime, w.actors, entt::null); }
        catch (const std::logic_error&) { return true; } return false;
    }).get(), "missing owner bypassed worker-thread rejection");
    Check(w.runtime.BeginDrain(w.map) && q::Owner(w.runtime, w.actors, actor) == w.a,
        "draining map hid membership before cleanup callbacks");
    Check(w.runtime.ReadLifecycle(w.a)->closed, "ECS lifecycle lost sector closure");
    Check(w.runtime.Retire(w.map) && !q::Owner(w.runtime, w.actors, actor) && !w.runtime.ReadLifecycle(w.a),
        "retired map left a readable owner or lifecycle");
    SectorBinding binding{1, Opaque<SECTREE>(16)};
    const auto replacement = w.runtime.Publish(1, 1, {}, Opaque<SECTREE_MAP>(64), std::span(&binding, 1));
    Check(replacement != w.map && !q::Owner(w.runtime, w.actors, actor), "map/address reuse revived an owner");
}
}
int main() {
    try { OrderingAndIsolation(); MutatingCallbacks(); OwnerAndReadScope(); ReuseDuringCallback(); ActorOwnership(); std::cout << "SECTOR_QUERIES_PASSED checks=" << checks << '\n'; return 0; }
    catch (const std::exception& e) { std::cerr << "SECTOR_QUERIES_FAILED " << e.what() << '\n'; return 1; }
}
