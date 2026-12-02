#include "../../SRC/Server/GameServer/ecs/map/SpawnRuntime.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace ecs::spawn;
int checks{};
void Check(bool good, const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
ecs::map::MapHandle Map(uint32_t entity = 1, uint64_t world = 17) { return {entt::entity{entity}, world}; }
Definition Source(int count = 1, uint32_t interval = 2) {
    Definition definition;
    definition.map = Map(); definition.mapIndex = 41;
    definition.sx = 100; definition.sy = 200; definition.ex = 300; definition.ey = 400;
    definition.maxCount = count; definition.intervalSeconds = interval;
    definition.vnum = 101; definition.global = true;
    return definition;
}
const Runtime::Validate valid = [](const Definition&) { return true; };

void IdentityAndCopies() {
    Runtime world, other;
    auto definition = Source(3); definition.sx = 300; definition.ex = 100;
    const auto first = world.Create(definition);
    Check(first && world.Valid(first) && !other.Valid(first) && world.Size() == 1, "spawn world ownership invalid");
    auto copy = world.Read(first);
    Check(copy && copy->definition.sx == 100 && copy->definition.ex == 300 && !copy->count && !copy->scheduled,
        "spawn definition normalization/default state differs");
    copy->definition.maxCount = 99; copy->count = 99;
    Check(world.Read(first)->definition.maxCount == 3 && !world.Read(first)->count, "record copy mutated registry");
    definition.map = {};
    Check(!world.Create(definition) && world.Size() == 1, "missing map accepted");
    definition = Source(-1);
    Check(!world.Create(definition), "negative capacity accepted");
    Check(world.Erase(first) && !world.Erase(first) && !world.Read(first), "spawn erasure not generation checked");
    const auto replacement = world.Create(Source());
    Check(replacement != first && !world.Release(first) && !world.Schedule(first, 1), "recycled spawn accepted stale handle");
    world.Clear();
    const auto afterClear = world.Create(Source());
    Check(afterClear != replacement && !world.Valid(replacement), "clear revived an old generation");
    const auto foreign = other.Create(Source());
    Check(!world.Read(foreign) && !world.Erase(foreign), "foreign registry spawn accepted");
}
void PopulationAndCallbackReservation() {
    Runtime world;
    const auto handle = world.Create(Source(3));
    int calls{};
    Check(world.Fill(handle, [&](Handle h, const Definition& definition) {
        ++calls;
        Check(world.Read(h)->count == calls && definition.maxCount == 3, "callback did not see reserved capacity");
        return true;
    }) == 3 && world.Read(handle)->count == 3, "initial fill missed capacity");
    world.Fill(handle, [&](Handle, const Definition&) { ++calls; return true; });
    Check(calls == 3, "full record spawned above capacity");
    Check(world.Release(handle) && world.Release(handle) && world.Read(handle)->count == 1, "death did not release logical population");
    calls = 0;
    Check(world.Fill(handle, [&](Handle h, const Definition&) {
        ++calls; Check(world.Read(h)->count == 2, "failed attempt was not reserved"); return false;
    }) == 0 && calls == 2 && world.Read(handle)->count == 1, "failed attempts consumed capacity or retried forever");
    calls = 0;
    Check(world.Fill(handle, [&](Handle h, const Definition&) {
        ++calls; Check(world.Release(h), "immediate actor death lost reservation"); return true;
    }) == 2 && calls == 2 && world.Read(handle)->count == 1, "immediate release refilled without entry bound");
    Check(world.Release(handle) && !world.Release(handle) && world.Read(handle)->count == 0, "population underflowed");
    bool caught{};
    try { world.Fill(handle, [](Handle, const Definition&) -> bool { throw std::runtime_error("spawn failure"); }); }
    catch (const std::runtime_error&) { caught = true; }
    Check(caught && world.Read(handle)->count == 0, "throwing callback leaked reservation");
    Check(world.Fill(handle, [](Handle, const Definition&) { return true; }) == 3, "callback exception left fill permanently guarded");
}
void ConfirmedLinkExceptions() {
    Runtime world;
    const auto actor = entt::entity{11}, previousActor = entt::entity{7};
    const auto seed = [&] {
        const auto handle = world.Create(Source(2));
        int calls{};
        world.Fill(handle, [&](Handle, const Definition&) { return ++calls == 1; });
        Check(world.Read(handle)->count == 1, "link exception seed did not retain one older actor");
        return handle;
    };
    const auto immediate = seed();
    bool caught{};
    try { world.Fill(immediate, [&](Handle h, const Definition&) -> bool {
        world.BeginLink(h, actor);
        // The on_destroy hook confirms this exact actor before releasing it.
        world.ConfirmLink(h, actor); world.Release(h);
        throw std::runtime_error("observer destroyed actor then threw");
    }); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && world.Read(immediate)->count == 1, "post-link destruction exception decremented another live slot");
    const auto installed = seed(); caught = false;
    try { world.Fill(installed, [&](Handle h, const Definition&) -> bool {
        world.BeginLink(h, actor); world.ConfirmLink(h, actor);
        throw std::runtime_error("observer left linked actor then threw");
    }); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && world.Read(installed)->count == 2, "linked actor's exception rolled back its occupied slot");
    const auto unlinked = seed(); caught = false;
    try { world.Fill(unlinked, [&](Handle h, const Definition&) -> bool {
        world.BeginLink(h, actor);
        throw std::bad_alloc();
    }); } catch (const std::bad_alloc&) { caught = true; }
    Check(caught && world.Read(unlinked)->count == 1, "pre-link allocation failure retained reservation");
    const auto previous = seed(); caught = false;
    try { world.Fill(previous, [&](Handle h, const Definition&) -> bool {
        world.BeginLink(h, actor);
        world.ConfirmLink(h, previousActor); world.Release(h);
        throw std::runtime_error("older actor died while new actor failed");
    }); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && world.Read(previous)->count == 0, "older actor destruction falsely confirmed new reservation");
    const auto falseResult = seed();
    Check(world.Fill(falseResult, [&](Handle h, const Definition&) {
        world.BeginLink(h, actor); world.ConfirmLink(h, actor); world.Release(h); return false;
    }) == 1 && world.Read(falseResult)->count == 1, "confirmed false return rolled back an already released reservation");
    // Outside Fill there is no pending reservation to confirm.
    world.BeginLink(unlinked, actor); world.ConfirmLink(unlinked, actor);
    caught = false;
    try { world.Fill(unlinked, [](Handle, const Definition&) -> bool { throw std::bad_alloc(); }); }
    catch (const std::bad_alloc&) { caught = true; }
    Check(caught && world.Read(unlinked)->count == 1, "old/outside confirmation leaked into later attempt");
    const auto parent = world.Create(Source());
    Handle child; caught = false;
    try { world.Fill(parent, [&](Handle h, const Definition&) -> bool {
        world.BeginLink(h, actor); world.ConfirmLink(h, actor);
        child = world.Create(Source());
        world.Fill(child, [&](Handle nested, const Definition&) -> bool {
            world.BeginLink(nested, previousActor); world.ConfirmLink(nested, previousActor);
            throw std::runtime_error("nested linked observer exception");
        });
        return true;
    }); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && world.Read(parent)->count == 1 && world.Read(child)->count == 1,
        "nested callback invalidated parent/child confirmation contexts");
}
void DeadlinesAndLateUpdates() {
    Runtime world;
    const auto first = world.Create(Source()), second = world.Create(Source()), third = world.Create(Source());
    std::vector<Handle> order;
    const Runtime::Spawn spawn = [&](Handle h, const Definition&) { order.push_back(h); return true; };
    for (auto handle : {first, second, third}) Check(world.Schedule(handle, 25), "deadline registration failed");
    world.Update(24, 10, valid, spawn);
    Check(order.empty(), "spawn fired before its deadline");
    world.Update(25, 10, valid, spawn);
    Check(order == std::vector{first, second, third}, "equal deadline order was unstable");
    for (auto handle : order) Check(world.Read(handle)->scheduled && world.Read(handle)->duePulse == 45, "interval did not use pulse rate");
    Check(world.Release(first), "deadline fixture release failed");
    order.clear(); world.Update(1000, 10, valid, spawn);
    Check(order == std::vector{first} && world.Read(first)->duePulse == 1020, "late tick caught up in bursts or anchored to old deadline");
    order.clear(); world.Update(1000, 10, valid, spawn);
    Check(order.empty(), "same pulse repeatedly dispatched recurring record");
    const auto zero = world.Create(Source(1, 0));
    world.Schedule(zero, 1001); world.Update(1001, 10, valid, spawn);
    Check(order == std::vector{zero} && !world.Read(zero)->scheduled, "zero interval did not stop after one scheduled dispatch");
    world.Release(zero); order.clear(); world.Update(1010, 10, valid, spawn);
    Check(order.empty(), "zero interval implicitly rescheduled");
    world.Clear();
    const auto unscheduled = world.Create(Source(1, 0));
    Check(world.Fill(unscheduled, spawn) == 1 && !world.Read(unscheduled)->scheduled, "initial zero-time fill unexpectedly scheduled");
}
void RescheduleAndReset() {
    Runtime world;
    const auto first = world.Create(Source()), second = world.Create(Source());
    world.Schedule(first, 10); world.Schedule(first, 20); world.Schedule(second, 20);
    std::vector<Handle> order;
    world.Update(10, 25, valid, [&](Handle h, const Definition&) { order.push_back(h); return true; });
    Check(order.empty(), "stale deadline dispatched after reschedule");
    world.Update(20, 25, valid, [&](Handle h, const Definition&) {
        order.push_back(h);
        if (h == first) world.Schedule(h, 99);
        return true;
    });
    Check(order == std::vector{first, second} && world.Read(first)->duePulse == 99,
        "callback reschedule was overwritten by recurring interval");
    Check(world.ResetGlobal(99, 200, 30) == 0 && world.ResetGlobal(100, 200, 30) == 2,
        "global reset bounds lost inclusive filtering");
    Check(world.Read(first)->duePulse == 31 && world.Read(second)->duePulse == 31, "global reset did not schedule one pulse later");
    world.Release(first); world.Release(second);
    order.clear();
    world.Update(31, 25, valid, [&](Handle h, const Definition&) {
        order.push_back(h);
        Check(world.ResetGlobal(0, 0, 31) == 1, "reset included actively dispatching global record");
        return true;
    });
    Check(order.size() == 1, "reset during callback fired a stale sibling deadline");
    const auto active = order.front(), sibling = active == first ? second : first;
    Check(world.Read(active)->duePulse == 81 && world.Read(sibling)->duePulse == 32,
        "reset during callback fired stale sibling or was overwritten");
    world.Clear();
    const auto repeated = world.Create(Source());
    world.Schedule(repeated, 1);
    int calls{};
    const Runtime::Spawn immediate = [&](Handle h, const Definition&) {
        ++calls; world.Release(h); world.Schedule(h, 1); return true;
    };
    world.Update(1, 25, valid, immediate);
    Check(calls == 1 && world.Read(repeated)->scheduled, "callback immediate schedule spun in one update");
    world.Update(1, 25, valid, immediate);
    Check(calls == 2, "deferred callback deadline was lost");
}
void ReentrantLifetimeAndValidation() {
    Runtime world;
    const auto first = world.Create(Source(3));
    Handle replacement;
    int calls{};
    Check(world.Fill(first, [&](Handle h, const Definition&) {
        ++calls;
        Check(world.Fill(h, [](Handle, const Definition&) { return true; }) == 0, "recursive fill was not guarded");
        world.Update(0, 25, valid, {});
        world.Erase(h); replacement = world.Create(Source()); world.Schedule(replacement, 0);
        return false;
    }) == 0 && calls == 1 && world.Read(replacement)->count == 0, "callback replacement inherited old reservation");
    world.Update(0, 25, valid, [](Handle, const Definition&) { return true; });
    Check(world.Read(replacement)->count == 1, "callback-created record did not run later");
    world.Clear();
    const auto invalidated = world.Create(Source(3));
    bool active = true;
    world.Schedule(invalidated, 1); calls = 0;
    world.Update(1, 25, [&](const Definition&) { return active; }, [&](Handle, const Definition&) {
        ++calls; active = false; return true;
    });
    Check(calls == 1 && !world.Valid(invalidated), "per-attempt validation spawned after source invalidation");
    const auto one = world.Create(Source()); active = true;
    world.Schedule(one, 2);
    world.Update(2, 25, [&](const Definition&) { return active; }, [&](Handle, const Definition&) { active = false; return true; });
    Check(!world.Valid(one), "post-callback validation rescheduled a stale source");
    const auto erased = world.Create(Source());
    world.Schedule(erased, 3); calls = 0;
    world.Update(3, 25, [](const Definition&) { return false; }, [&](Handle, const Definition&) { ++calls; return true; });
    Check(!calls && !world.Valid(erased), "invalid source reached spawn callback");
}
void NestedInitialFill() {
    Runtime world;
    const auto parent = world.Create(Source());
    Handle child;
    int parentCalls{}, childCalls{};
    const Runtime::Spawn spawn = [&](Handle h, const Definition&) {
        ++parentCalls;
        Check(h == parent, "nested initial fill changed parent handle");
        child = world.Create(Source());
        Check(world.Fill(child, [&](Handle nested, const Definition&) {
            ++childCalls;
            Check(nested == child && world.Fill(parent, [](Handle, const Definition&) { return true; }) == 0,
                "A-to-B-to-A recursion was not blocked");
            world.Update(0, 25, valid, {});
            return true;
        }) == 1, "different rule did not receive immediate initial fill");
        return true;
    };
    Check(world.Fill(parent, spawn) == 1 && parentCalls == 1 && childCalls == 1 && world.Read(child)->count == 1,
        "nested creation delayed initial spawn during Fill");
    world.Clear();
    const auto scheduled = world.Create(Source());
    world.Schedule(scheduled, 10); parentCalls = childCalls = 0;
    world.Update(10, 25, valid, [&](Handle h, const Definition&) {
        ++parentCalls; Check(h == scheduled, "deadline parent handle differs");
        child = world.Create(Source());
        Check(world.Fill(child, [&](Handle, const Definition&) { ++childCalls; return true; }) == 1,
            "deadline callback suppressed another rule's initial fill");
        return true;
    });
    Check(parentCalls == 1 && childCalls == 1 && world.Read(child)->count == 1,
        "nested creation delayed initial spawn during Update");
}
void ClearByOwnerAndExceptions() {
    Runtime world;
    auto a = Source(), b = Source(), c = Source();
    a.dungeon = entt::entity{7}; b.map = Map(2); c.map = Map(1, 18);
    const auto first = world.Create(a), second = world.Create(b), third = world.Create(c);
    world.Schedule(first, 1); world.Schedule(second, 1); world.Schedule(third, 1);
    Check(world.AddException(a.map, 30, 40, 10, 20, 9) && world.IsException(10, 20) && world.IsException(30, 40) &&
        !world.IsException(9, 20), "exception bounds changed");
    Check(world.Size() == 3 && world.EraseDungeon(entt::null) == 0, "exception/null dungeon affected population records");
    Check(world.EraseDungeon(a.dungeon) == 1 && !world.Valid(first) && world.Valid(second), "dungeon clear crossed ownership");
    Check(world.IsException(10, 20), "dungeon clear erased map exception");
    Check(world.EraseMap(a.map) == 0 && !world.IsException(10, 20) && world.Valid(third), "map clear crossed world generation");
    Check(world.EraseMap(b.map) == 1 && !world.Valid(second) && world.Valid(third), "map clear missed owned spawn");
    int calls{};
    world.Update(1, 25, valid, [&](Handle h, const Definition&) { ++calls; Check(h == third, "cleared deadline dispatched"); return true; });
    Check(calls == 1 && world.Size() == 1, "cleared deadline changed scheduler population");
    world.Clear(); Check(world.Size() == 0 && world.PendingDeadlines() == 0, "clear retained schedule entries");
}
void ExceptionRecoveryAndQueueBounds() {
    Runtime world;
    const auto first = world.Create(Source()), second = world.Create(Source());
    world.Schedule(first, 10); world.Schedule(second, 10);
    bool caught{};
    try { world.Update(10, 25, valid, [](Handle, const Definition&) -> bool { throw std::runtime_error("attempt"); }); }
    catch (const std::runtime_error&) { caught = true; }
    Check(caught && world.Read(first)->count == 0 && world.Read(first)->duePulse == 60 && world.Read(second)->duePulse == 10,
        "callback exception lost recurring/remaining deadlines");
    int calls{};
    world.Update(10, 25, valid, [&](Handle h, const Definition&) { ++calls; Check(h == second, "throwing attempt retried too early"); return true; });
    Check(calls == 1, "callback exception lost later due record");
    world.Clear(); const auto handle = world.Create(Source());
    for (int i = 0; i < 10000; ++i) world.Schedule(handle, 100000 + i);
    Check(world.PendingDeadlines() <= 128, "stale deadline queue grew without compaction");
    calls = 0;
    world.Update(109998, 25, valid, [&](Handle, const Definition&) { ++calls; return true; });
    Check(calls == 0, "compacted queue dispatched stale deadline");
    world.Update(109999, 25, valid, [&](Handle, const Definition&) { ++calls; return true; });
    Check(calls == 1, "compacted queue lost current deadline");
    world.Clear(); const auto huge = world.Create(Source(1, UINT32_MAX));
    world.Schedule(huge, std::numeric_limits<int64_t>::max() - 10);
    world.Update(std::numeric_limits<int64_t>::max() - 10, std::numeric_limits<int>::max(), valid,
        [](Handle, const Definition&) { return true; });
    Check(world.Read(huge)->duePulse == std::numeric_limits<int64_t>::max(), "deadline arithmetic overflowed");
}
void AccessGuards() {
    Runtime world;
    const auto handle = world.Create(Source());
    {
        ecs::map::queries::ReadScope scope;
        Check(world.Read(handle).has_value(), "read scope rejected immutable record copy");
        int rejected{};
        for (const auto& mutate : std::vector<std::function<void()>>{
            [&] { world.Create(Source()); }, [&] { world.Schedule(handle, 1); }, [&] { world.Release(handle); },
            [&] { world.Fill(handle, {}); }, [&] { world.Update(1, 25, valid, {}); }, [&] { world.Erase(handle); },
            [&] { world.EraseMap(Map()); }, [&] { world.EraseDungeon(entt::entity{7}); }, [&] { world.Clear(); },
            [&] { world.ResetGlobal(0, 0, 1); }, [&] { world.AddException(Map(), 0, 0, 1, 1, 0); }}) {
            try { mutate(); } catch (const std::logic_error&) { ++rejected; }
        }
        Check(rejected == 11 && world.Size() == 1, "read-only traversal allowed spawn mutation");
        rejected = 0;
        try { world.BeginLink(handle, entt::entity{9}); } catch (const std::logic_error&) { ++rejected; }
        try { world.ConfirmLink(handle, entt::entity{9}); } catch (const std::logic_error&) { ++rejected; }
        Check(rejected == 2, "read-only traversal allowed link handshake mutation");
    }
    auto worker = std::async(std::launch::async, [&] {
        int rejected{};
        try { world.Read(handle); } catch (const std::logic_error&) { ++rejected; }
        try { world.Schedule(handle, 1); } catch (const std::logic_error&) { ++rejected; }
        try { world.IsException(0, 0); } catch (const std::logic_error&) { ++rejected; }
        return rejected;
    });
    Check(worker.get() == 3, "worker accessed live spawn registry");
}
}
int main() {
    try {
        IdentityAndCopies(); PopulationAndCallbackReservation(); ConfirmedLinkExceptions(); DeadlinesAndLateUpdates(); RescheduleAndReset();
        ReentrantLifetimeAndValidation(); NestedInitialFill(); ClearByOwnerAndExceptions(); ExceptionRecoveryAndQueueBounds(); AccessGuards();
        std::cout << "SPAWN_RUNTIME_PASSED checks=" << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << "SPAWN_RUNTIME_FAILED " << error.what() << '\n'; return 1; }
}
