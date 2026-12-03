#include "../../SRC/Server/GameServer/story/CaravanState.hpp"
#include "../../SRC/Server/GameServer/story/CaravanQuestSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace CaravanQuest;
using namespace CaravanQuest::State;
int checks{};
void Check(bool good, const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
Run Session(uint32_t id) { Run run; run.id = id; run.leader = 7; run.members.push_back(Member{7}); return run; }

void ComponentsOwnSessionValues() {
    entt::registry registry; RunIndex index(registry);
    const auto owner = index.Create(Session(12));
    Check(owner != entt::null && index.Size() == 1, "session creation failed");
    auto lease = index.Acquire(12u);
    Check(lease.Get() == &registry.get<Run>(owner) && lease->owner == owner, "index does not resolve authoritative component");
    auto* stable = lease.Get();
    lease->vehicle.hp = 821; lease->phase = Phase::Travelling; lease->members.front().ready = true;
    for (uint32_t id = 100; id < 600; ++id) Check(index.Create(Session(id)) != entt::null, "run pool growth failed");
    Check(index.Find(12u) == stable && stable->vehicle.hp == 821 && stable->members.front().ready,
        "component pool growth moved or lost active session values");
    Check(index.Create(Session(12)) == entt::null && index.Create(Session(0)) == entt::null, "duplicate/zero public ID admitted");
    Check(index.Close(100u, [](Run&) {}) && index.Find(12u) == stable && registry.valid(owner), "unrelated close moved leased state");
}
void ReentrantCloseDefersDestruction() {
    entt::registry registry; RunIndex index(registry); const auto old = index.Create(Session(44));
    entt::entity replacement = entt::null; int cleanup{};
    {
        auto outer = index.Acquire(old);
        {
            auto nested = index.Acquire(44u);
            Check(index.Close(old, [&](Run& run) {
                ++cleanup;
                Check(run.closing && registry.valid(old) && index.Find(44u) == nullptr, "closing session stayed publicly reachable");
                Check(!index.Close(old, [&](Run&) { ++cleanup; }), "nested close ran cleanup twice");
                replacement = index.Create(Session(44));
                Check(replacement != entt::null && replacement != old, "replacement run was not generation distinct");
            }), "close rejected current controller");
            Check(registry.valid(old) && nested->closing && outer.Get() == nested.Get(), "close destroyed a component still used by callback callers");
        }
        Check(registry.valid(old) && index.Find(44u)->owner == replacement, "nested lease cleanup damaged replacement");
        Check(!index.Close(old, [](Run&) {}), "stale controller closed a reused public ID");
        Check(index.Snapshot() == std::vector<entt::entity>{replacement}, "closing owner remained in traversal snapshot");
    }
    Check(!registry.valid(old) && registry.valid(replacement) && cleanup == 1, "last lease did not destroy exactly the retired controller");
    const auto actor = registry.create(); registry.emplace<Actor>(actor).owner = old;
    Check(index.Find(registry.get<Actor>(actor).owner) == nullptr, "old actor relation reached replacement by public ID");
    Check(index.Close(replacement, [](Run&) {}) && !registry.valid(replacement), "unleased close leaked controller");
}
void ThrowingCallbacksAndDirectDestruction() {
    entt::registry registry; RunIndex index(registry); const auto owner = index.Create(Session(90));
    bool caught{};
    try { auto lease = index.Acquire(owner); index.Close(owner, [](Run&) { throw std::runtime_error("callback"); }); }
    catch (const std::runtime_error&) { caught = true; }
    Check(caught && !registry.valid(owner) && index.Size() == 0, "exception leaked a closing run or its index");
    const auto first = index.Create(Session(90)); registry.destroy(first);
    Check(index.Find(90u) == nullptr && !index.Acquire(first), "destroyed component remained reachable");
    const auto second = index.Create(Session(90));
    Check(second != first && index.Find(90u)->owner == second && !index.Close(first, [](Run&) {}), "recycled controller accepted stale owner");
    const auto snapshot = index.Snapshot(); int visited{};
    for (auto captured : snapshot) { auto lease = index.Acquire(captured); if (!lease) continue; ++visited; index.Close(captured, [&](Run&) { index.Create(Session(91)); }); }
    Check(visited == 1 && index.Size() == 1 && index.Find(91u), "callback-created session joined the captured traversal");
}
struct ConstructionObserver {
    RunIndex& index; bool entered{}; int mode{};
    entt::entity candidate{entt::null}, replacement{entt::null};
    void Created(entt::registry& registry, entt::entity entity) {
        if (entered) return; entered = true; candidate = entity;
        if (mode == 0) registry.remove<Run>(entity);
        else if (mode == 1) registry.get<Run>(entity).id = 999;
        else {
            if (mode == 3) registry.destroy(entity);
            replacement = index.Create(Session(55));
        }
    }
};
void ConstructionObserversCannotLeakCandidates() {
    for (int mode = 0; mode != 4; ++mode) {
        entt::registry registry; RunIndex index(registry); ConstructionObserver observer{index, false, mode};
        entt::scoped_connection connection{registry.on_construct<Run>().connect<&ConstructionObserver::Created>(observer)};
        const auto result = index.Create(Session(55));
        Check(result == entt::null && !registry.valid(observer.candidate), "construction observer left its rejected candidate alive");
        if (mode < 2) Check(index.Size() == 0 && registry.storage<entt::entity>().free_list() == 0, "removed or changed component leaked an empty controller/index");
        else Check(index.Size() == 1 && registry.valid(observer.replacement) && index.Find(55u)->owner == observer.replacement,
            "outer publication destroyed or overwrote the reentrant winner");
    }
}
struct RiderObserver {
    int mode{}; entt::entity replacement{entt::null};
    void Created(entt::registry& registry, entt::entity actor) {
        if (mode == 0) registry.remove<Rider>(actor);
        else if (mode == 1) registry.destroy(actor);
        else registry.replace<Rider>(actor, Rider{66, replacement});
    }
};
void RiderObserversPreserveForeignRelations() {
    for (int mode = 0; mode != 3; ++mode) {
        entt::registry registry; RunIndex index(registry);
        const auto owner = index.Create(Session(55)), other = index.Create(Session(66)), actor = registry.create();
        RiderObserver observer{mode, other};
        entt::scoped_connection connection{registry.on_construct<Rider>().connect<&RiderObserver::Created>(observer)};
        Check(!AttachRider(registry, actor, 55, owner), "rider attachment accepted observer removal/replacement");
        if (mode == 2) {
            Check(registry.get<Rider>(actor).owner == other && !AttachRider(registry, actor, 55, owner), "old run overwrote reentrant foreign rider relation");
            Check(AttachRider(registry, actor, 66, other), "same live relation was not idempotent");
        }
    }
    entt::registry registry; RunIndex index(registry); const auto owner = index.Create(Session(55)), actor = registry.create();
    Check(AttachRider(registry, actor, 55, owner) && AttachRider(registry, actor, 55, owner), "ordinary boarding was not idempotent");
    index.Close(owner, [](Run&) {});
    Check(!AttachRider(registry, actor, 55, owner), "stale controller remained a boarding authority");
}
void MapsAndActorRetriesKeepFullGenerations() {
    ecs::map::Runtime maps, foreign; ecs::map::Bootstrap bootstrap(maps), foreignBootstrap(foreign);
    const ecs::map::Geometry geometry{0, 0, 6400, 6400, 50};
    const auto initial = bootstrap.Create(420, 420, geometry); const auto other = foreignBootstrap.Create(420, 420, geometry);
    Run run = Session(1); run.map = 420; run.mapHandle = initial.map;
    Check(State::MapCurrent(maps, run) && !State::MapCurrent(foreign, run), "session accepted foreign world or rejected live map");
    run.mapHandle = other.map; Check(!State::MapCurrent(maps, run), "equal routing index replaced world ownership"); run.mapHandle = initial.map;
    Fixture fixture{initial.map}; Drain drain{initial.map, 420};
    Check(maps.BeginDrain(initial.map) && !State::MapCurrent(maps, run), "draining map still accepted a gameplay phase");
    Check(bootstrap.Retire(initial.map), "fixture retirement failed"); const auto replacement = bootstrap.Create(420, 420, geometry);
    Check(replacement && replacement.map != initial.map && !State::MapCurrent(maps, run), "same-index map revived stale session");
    Check(!maps.Valid(fixture.map) && !maps.Valid(drain.map) && drain.index == replacement.index,
        "fixture or drain record lost original map generation");
    run.mapHandle = replacement.map; Check(State::MapCurrent(maps, run), "new run rejected replacement map generation");
    entt::registry actors; const auto first = actors.create(); actors.emplace<ReturnRetry>(first, 500);
    Check(actors.get<ReturnRetry>(first).after == 500, "retry deadline not stored on PC"); actors.destroy(first); const auto reconnect = actors.create();
    Check(reconnect != first && !actors.any_of<ReturnRetry>(reconnect), "recycled/reconnected PC inherited retired entity retry state");
}
}
int main() {
    try { ComponentsOwnSessionValues(); ReentrantCloseDefersDestruction(); ThrowingCallbacksAndDirectDestruction(); ConstructionObserversCannotLeakCandidates(); RiderObserversPreserveForeignRelations(); MapsAndActorRetriesKeepFullGenerations(); }
    catch (const std::exception& error) { std::cerr << "FAIL after " << checks << " checks: " << error.what() << '\n'; return 1; }
    std::cout << "CaravanStateTests PASS checks=" << checks << '\n';
}
