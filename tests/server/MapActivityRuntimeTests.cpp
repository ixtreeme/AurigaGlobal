#include "../../SRC/Server/GameServer/ecs/map/MapActivityRuntime.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace ecs::activity;
int checks{};
void Check(bool good, const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
const Runtime::Validate valid = [](const Payload&) { return true; };
const Runtime::Callback stop = [](Handle, const Payload&) { return int64_t{}; };
Payload Data(uint32_t kind = 1) {
    Payload payload;
    payload.map = {entt::entity{1}, 17}; payload.owner = entt::entity{7}; payload.kind = kind;
    payload.values = {1, 2, 3, 4, 5, 6}; payload.text = "activity text";
    return payload;
}
void IdentityAndPayloadCopies() {
    Runtime world, other;
    Check(!world.Schedule(Data(), 1, {}) && world.Size() == 0 && world.Pulse() == 0, "empty callback published activity");
    const auto task = world.Schedule(Data(), 5, stop);
    Check(task && world.Valid(task) && !other.Valid(task) && world.Size() == 1, "activity registry identity invalid");
    auto copy = world.Read(task);
    Check(copy && copy->text == "activity text" && copy->values[5] == 6 && copy->owner == entt::entity{7}, "payload copy changed fields");
    copy->text = "changed"; copy->values[0] = 100;
    Check(world.Read(task)->text == "activity text" && world.Read(task)->values[0] == 1, "payload copy mutated stored state");
    Check(world.Cancel(task) && !world.Cancel(task) && !world.Read(task), "cancellation was not idempotent");
    const auto replacement = world.Schedule(Data(), 5, stop);
    Check(replacement != task && !world.Reschedule(task, 1) && !world.SetValues(task, {}), "activity generation was reused");
    Check(!other.Cancel(replacement) && !other.Read(replacement), "cross-world activity accepted");
    world.Clear(); const auto fresh = world.Schedule(Data(), 5, stop);
    Check(fresh != replacement && !world.Valid(replacement), "clear revived a retired generation");
}
void DueOrderingAndLateDispatch() {
    Runtime world;
    std::vector<uint32_t> calls;
    const Runtime::Callback repeat = [&](Handle, const Payload& payload) { calls.push_back(payload.kind); return int64_t{10}; };
    const auto first = world.Schedule(Data(1), 5, repeat);
    const auto second = world.Schedule(Data(2), 5, repeat);
    const auto third = world.Schedule(Data(3), 5, repeat);
    world.Update(4, valid); Check(calls.empty() && world.Pulse() == 4, "activity dispatched before deadline");
    world.Update(5, valid); Check(calls == std::vector<uint32_t>{1,2,3}, "equal deadline order was unstable");
    calls.clear(); world.Update(100, valid);
    Check(calls == std::vector<uint32_t>{1,2,3}, "late update replayed missed intervals");
    calls.clear(); world.Update(100, valid); world.Update(109, valid);
    Check(calls.empty(), "late repetition anchored to an old deadline");
    world.Update(110, valid); Check(calls == std::vector<uint32_t>{1,2,3}, "recurring deadline was lost");
    world.Cancel(first); world.Cancel(second); world.Cancel(third);
    world.Schedule(Data(4), 111, [&](Handle, const Payload&) { calls.push_back(4); return int64_t{}; });
    world.Update(111, valid);
    Check(world.Size() == 0 && calls.back() == 4, "zero callback return did not stop activity");
}
void WrappedTaskVersionKeepsCurrentDeadlineOrder() {
    Runtime world;
    constexpr size_t keeperCount = 1500;
    int keeperCalls{};
    for (size_t i = 0; i < keeperCount; ++i)
        Check(bool(world.Schedule(Data(), 100000, [&](Handle, const Payload&) { ++keeperCalls; return int64_t{}; })),
            "task-version ordering keeper fixture failed");
    std::vector<uint32_t> calls;
    const Runtime::Callback record = [&](Handle, const Payload& payload) {
        calls.push_back(payload.kind); return int64_t{};
    };
    // Both are initially alive, so their entity indexes differ. A is retired
    // before its handle is churned; B must keep precedence over fresh A.
    const auto retired = world.Schedule(Data(1), 100, record);
    const auto sentinel = world.Schedule(Data(2), 100, record);
    Check(retired && sentinel && retired != sentinel && world.Cancel(retired), "task-version ordering fixture failed");
    Handle wrapped;
    size_t publications{};
    for (; publications < 10000; ++publications) {
        const auto fresh = world.Schedule(Data(3), 100, record);
        Check(bool(fresh), "task-version ordering churn failed");
        if (fresh == retired) {
            wrapped = fresh; ++publications; break;
        }
        Check(world.Cancel(fresh), "task-version ordering churn left an unwanted task");
    }
    Check(wrapped && world.Valid(wrapped) && world.Size() == keeperCount + 2,
        "task-version ordering fixture did not reach a finite handle wrap");
    // The keepers prevent compaction from removing the original stale A entry.
    Check(world.PendingDeadlines() == keeperCount + 2 + publications,
        "task-version ordering fixture compacted its stale deadline history");
    world.Update(100, valid);
    Check(calls == std::vector<uint32_t>{2,3} && keeperCalls == 0,
        "a wrapped task inherited an obsolete deadline's earlier tie order");
    Check(!world.Valid(sentinel) && !world.Valid(wrapped) && world.Size() == keeperCount,
        "wrapped deadline duplicated dispatch or retired future keepers");
    world.Update(100, valid);
    Check(calls.size() == 2 && keeperCalls == 0, "wrapped deadline dispatched again at the same pulse");
    world.Clear();
    Check(world.Size() == 0 && world.PendingDeadlines() == 0, "wrapped deadline fixture cleanup left tasks");
}
void ExplicitRescheduleAndPhase() {
    Runtime world;
    int calls{};
    Handle task;
    task = world.Schedule(Data(), 10, [&](Handle h, const Payload& payload) {
        ++calls;
        if (calls == 1) {
            auto values = payload.values; values[0] = 50;
            Check(world.SetValues(h, values), "callback phase update failed");
            return int64_t{3};
        }
        Check(payload.values[0] == 50 && payload.text == "activity text", "phase update did not persist across automatic reschedule");
        if (calls == 2) { world.Reschedule(h, 30); return int64_t{}; }
        if (calls == 3) { world.Reschedule(h, 40); return int64_t{999}; }
        world.Cancel(h); return int64_t{999};
    });
    world.Update(10, valid); world.Update(12, valid); Check(calls == 1, "phase mutation canceled or accelerated repeat");
    world.Update(13, valid); Check(calls == 2 && world.Valid(task), "zero return overrode explicit callback reschedule");
    world.Update(29, valid); Check(calls == 2, "explicit reschedule fired early");
    world.Update(30, valid); world.Update(39, valid); Check(calls == 3, "automatic delay overwrote explicit callback reschedule");
    world.Update(40, valid); Check(calls == 4 && !world.Valid(task), "canceled callback revived through return delay");
    calls = 0;
    const auto replaced = world.Schedule(Data(), 45, [&](Handle, const Payload&) { ++calls; return int64_t{}; });
    world.Reschedule(replaced, 50); world.Update(45, valid); Check(!calls, "stale reschedule entry dispatched");
    world.Update(50, valid); Check(calls == 1, "current reschedule entry disappeared");
}
void CallbackReentryAndReplacement() {
    Runtime world;
    int outerCalls{}, innerCalls{};
    Handle created;
    const auto outer = world.Schedule(Data(), 10, [&](Handle h, const Payload&) {
        ++outerCalls; world.Cancel(h);
        created = world.Schedule(Data(2), 10, [&](Handle, const Payload&) { ++innerCalls; return int64_t{}; });
        world.Update(1000, valid);
        Check(world.Pulse() == 10, "recursive update advanced runtime pulse");
        return int64_t{1};
    });
    world.Update(10, valid);
    Check(outerCalls == 1 && innerCalls == 0 && !world.Valid(outer) && world.Valid(created),
        "callback replacement dispatched recursively or inherited old repeat");
    world.Update(10, valid); Check(innerCalls == 1 && world.Size() == 0, "new due callback was lost instead of deferred");
    int resets{};
    const auto immediate = world.Schedule(Data(), 20, [&](Handle h, const Payload&) {
        ++resets; world.Reschedule(h, 20); return int64_t{1};
    });
    world.Update(20, valid); Check(resets == 1, "same-pulse callback reschedule spun indefinitely");
    world.Update(20, valid); Check(resets == 2, "deferred same-pulse reset was lost");
    world.Cancel(immediate);
    Handle afterClear;
    world.Schedule(Data(), 30, [&](Handle, const Payload&) {
        world.Clear(); afterClear = world.Schedule(Data(), 30, stop); return int64_t{100};
    });
    world.Update(30, valid);
    Check(world.Size() == 1 && world.Valid(afterClear), "clear/recreate callback was overwritten by old activity");
    world.Update(30, valid); Check(world.Size() == 0, "clear/recreate deadline was not retained");
}
void ScopedCancellationAndStaleSources() {
    Runtime world;
    auto a = Data(), b = Data(), c = Data(); b.map.world = 18; c.owner = entt::entity{8};
    const auto first = world.Schedule(a, 1, stop), second = world.Schedule(b, 1, stop), third = world.Schedule(c, 1, stop);
    Check(world.CancelOwner(entt::null) == 0 && world.CancelMap({}) == 0, "empty ownership canceled unrelated activities");
    Check(world.CancelMap(a.map) == 2 && !world.Valid(first) && !world.Valid(third) && world.Valid(second), "map cancellation ignored generation boundary");
    Check(world.CancelOwner(a.owner) == 1 && world.Size() == 0, "owner cancellation missed scoped activity");
    ecs::map::Runtime maps; ecs::map::Bootstrap bootstrap(maps); entt::registry actors;
    auto map = bootstrap.Create(41, 41, {0,0,6400,6400,50});
    auto owner = actors.create(); Payload payload; payload.map = map.map; payload.owner = owner;
    const Runtime::Validate current = [&](const Payload& p) {
        return (!p.map || (maps.Valid(p.map) && !maps.IsDraining(p.map))) &&
            (p.owner == entt::null || actors.valid(p.owner));
    };
    int calls{};
    const Runtime::Callback callback = [&](Handle, const Payload&) { ++calls; return int64_t{}; };
    const auto staleOwner = world.Schedule(payload, 5, callback);
    actors.destroy(owner); owner = actors.create(); payload.owner = owner;
    const auto freshOwner = world.Schedule(payload, 5, callback);
    world.Update(5, current);
    Check(calls == 1 && !world.Valid(staleOwner) && !world.Valid(freshOwner), "recycled owner revived stale callback");
    const auto staleMap = world.Schedule(payload, 10, callback);
    Check(maps.BeginDrain(map.map) && bootstrap.Retire(map.map), "map lifetime fixture retirement failed");
    map = bootstrap.Create(41, 41, {0,0,6400,6400,50}); payload.map = map.map;
    world.Schedule(payload, 10, callback); world.Update(10, current);
    Check(calls == 2 && !world.Valid(staleMap), "same-index map replacement revived old activity");
    const auto draining = world.Schedule(payload, 15, callback); maps.BeginDrain(map.map);
    world.Update(15, current);
    Check(calls == 2 && !world.Valid(draining), "draining map reached callback");
}
void PostCallbackValidationAndExceptions() {
    Runtime world;
    bool active = true;
    const auto invalidated = world.Schedule(Data(), 1, [&](Handle, const Payload&) { active = false; return int64_t{10}; });
    world.Update(1, [&](const Payload&) { return active; });
    Check(!world.Valid(invalidated), "post-callback source invalidation rescheduled activity");
    const auto failed = world.Schedule(Data(), 2, [](Handle, const Payload&) -> int64_t { throw std::runtime_error("activity"); });
    int following{};
    world.Schedule(Data(), 2, [&](Handle, const Payload&) { ++following; return int64_t{}; });
    bool caught{};
    try { world.Update(2, valid); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && !world.Valid(failed) && !following, "throwing activity retained orphan state or dispatched following callback");
    world.Update(2, valid); Check(following == 1, "throwing callback lost another due activity");
    int attempts{};
    const auto preserved = world.Schedule(Data(), 3, [&](Handle h, const Payload&) -> int64_t {
        if (++attempts == 1) { world.Reschedule(h, 4); throw std::runtime_error("explicit repeat"); }
        return 0;
    });
    caught = false;
    try { world.Update(3, valid); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && world.Valid(preserved), "callback exception discarded explicit reschedule");
    world.Update(4, valid); Check(attempts == 2 && !world.Valid(preserved), "explicit exception recovery deadline lost");
}
void BoundedHeapAndClock() {
    Runtime world;
    int calls{};
    const auto task = world.Schedule(Data(), 100000, [&](Handle, const Payload&) { ++calls; return int64_t{}; });
    for (int i = 0; i < 10000; ++i) world.Reschedule(task, 100000 + i);
    Check(world.PendingDeadlines() <= 128, "stale deadline heap was not bounded");
    world.Update(109998, valid); Check(!calls, "compacted heap dispatched stale deadline");
    world.Update(109999, valid); Check(calls == 1 && world.Size() == 0, "heap compaction lost current deadline");
    world.Clear(); Check(world.PendingDeadlines() == 0 && world.Pulse() == 109999, "clear reset clock or retained heap");
    world.Update(10, valid); Check(world.Pulse() == 109999, "older update moved activity clock backwards");
    const auto maximum = std::numeric_limits<int64_t>::max();
    const auto overflow = world.Schedule(Data(), maximum - 5, [&](Handle, const Payload&) { ++calls; return int64_t{10}; });
    world.Update(maximum - 5, valid); Check(calls == 2, "near-limit deadline did not dispatch");
    world.Update(maximum - 1, valid); Check(calls == 2, "deadline overflow wrapped into past");
    world.Update(maximum, valid); Check(calls == 3 && world.Valid(overflow), "saturated deadline was lost");
    world.Clear();
}
void FinishOwnershipAndReentry() {
    Runtime world;
    int finishes{}, callbacks{};
    const auto finish = [&](Handle h, const Payload& payload) {
        ++finishes;
        Check(!world.Valid(h) && !world.Read(h) && !world.Cancel(h), "finish ran before task retirement");
        Check(payload.text == "activity text" && payload.values[0] == 1, "finish lost copied payload");
    };
    const auto invalid = world.Schedule(Data(), 1, [&](Handle, const Payload&) { ++callbacks; return int64_t{}; }, finish);
    world.Update(1, [](const Payload&) { return false; });
    Check(!callbacks && finishes == 1 && !world.Cancel(invalid), "invalid task did not finish exactly once");
    world.Schedule(Data(), 2, stop, finish); world.Update(2, valid);
    Check(finishes == 2, "zero-return task did not finish");
    const auto throwing = world.Schedule(Data(), 3, [](Handle, const Payload&) -> int64_t { throw std::runtime_error("finish"); }, finish);
    bool caught{};
    try { world.Update(3, valid); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && finishes == 3 && !world.Valid(throwing), "throwing task skipped or repeated finish");
    Handle sibling, successor;
    const auto first = world.Schedule(Data(), 10, stop, [&](Handle h, const Payload&) {
        ++finishes; Check(!world.Valid(h), "reentrant finish observed live task");
        world.Cancel(sibling); world.Clear();
        successor = world.Schedule(Data(), 10, stop, finish);
    });
    sibling = world.Schedule(Data(), 10, stop, finish);
    Check(world.Cancel(first) && finishes == 5 && world.Size() == 1 && world.Valid(successor),
        "finish cancellation/clear lost successor or duplicated peer completion");
    world.Update(10, valid); Check(finishes == 6 && world.Size() == 0, "finish-created successor deadline was lost");
    world.Schedule(Data(), 11, stop, finish); world.Schedule(Data(), 11, stop, finish);
    world.Clear(); Check(finishes == 8 && world.PendingDeadlines() == 0, "explicit clear skipped finish callbacks");
    {
        Runtime passive;
        passive.Schedule(Data(), 1, stop, [&](Handle, const Payload&) { ++finishes; });
    }
    Check(finishes == 8, "runtime destructor invoked external finish callbacks");
}
void AccessGuards() {
    Runtime world; const auto task = world.Schedule(Data(), 1, stop);
    {
        ecs::map::queries::ReadScope scope;
        Check(world.Read(task).has_value() && world.Pulse() == 0, "read scope rejected payload/clock read");
        int rejected{};
        for (const auto& mutation : std::vector<std::function<void()>>{
            [&] { world.Schedule(Data(), 1, stop); }, [&] { world.Cancel(task); }, [&] { world.Reschedule(task, 2); },
            [&] { world.SetValues(task, {}); }, [&] { world.CancelMap(Data().map); },
            [&] { world.CancelOwner(Data().owner); }, [&] { world.Clear(); }, [&] { world.Update(1, valid); }}) {
            try { mutation(); } catch (const std::logic_error&) { ++rejected; }
        }
        Check(rejected == 8 && world.Size() == 1, "read-only map traversal allowed activity mutation");
    }
    auto worker = std::async(std::launch::async, [&] {
        int rejected{};
        try { world.Read(task); } catch (const std::logic_error&) { ++rejected; }
        try { world.Reschedule(task, 2); } catch (const std::logic_error&) { ++rejected; }
        try { world.Pulse(); } catch (const std::logic_error&) { ++rejected; }
        return rejected;
    });
    Check(worker.get() == 3, "worker accessed live map activity registry");
}
}
int main() {
    try {
        IdentityAndPayloadCopies(); DueOrderingAndLateDispatch(); WrappedTaskVersionKeepsCurrentDeadlineOrder(); ExplicitRescheduleAndPhase();
        CallbackReentryAndReplacement(); ScopedCancellationAndStaleSources();
        PostCallbackValidationAndExceptions(); BoundedHeapAndClock(); FinishOwnershipAndReentry(); AccessGuards();
        std::cout << "MAP_ACTIVITY_RUNTIME_PASSED checks=" << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << "MAP_ACTIVITY_RUNTIME_FAILED " << error.what() << '\n'; return 1; }
}
