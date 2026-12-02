#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/CharacterTimerService.hpp"
#include "../../SRC/Server/GameServer/ecs/components/spatial_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include <array>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// The production character service and ECS deadline runtime run unchanged.
// Only the process registry and its external heartbeat clock are supplied here.
entt::registry g_registry;
namespace { HEART clockHeart{}; }
LPHEART thecore_heart = &clockHeart;
int64_t thecore_pulse() { return thecore_heart ? thecore_heart->pulse : 0; }

namespace {
namespace ct = ecs::character_timers;
using Kind = ct::Kind;
using Snapshot = ct::Snapshot;
int checks{};
std::vector<Snapshot> fired;
std::function<int64_t(const Snapshot&)> onTick;
void Check(bool good, const char* message, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(message) + " at " + std::to_string(at.line()));
}
int64_t Tick(const Snapshot& value) {
    fired.push_back(value);
    return onTick ? onTick(value) : 0;
}
void Reset() {
    ct::Clear(); g_registry.clear(); fired.clear(); onTick = {};
    clockHeart.pulse = ct::Pulse(); clockHeart.passes_per_sec = 25; thecore_heart = &clockHeart;
    Check(ct::Size() == 0, "reset left queued tasks");
}
entt::entity Actor() {
    const auto actor = g_registry.create();
    g_registry.emplace<ecs::Position>(actor, 100, 200, -77);
    g_registry.emplace<ecs::MapIndex>(actor, 1);
    return actor;
}
Snapshot Timer(entt::entity actor, Kind kind = Kind::Recovery) {
    const auto value = ct::Read(actor, kind);
    Check(bool(value), "expected armed task is missing");
    return *value;
}
void Run(int64_t pulse) { clockHeart.pulse = pulse; ct::Update(pulse); }
template<class F> void RejectMutation(F&& action) {
    bool rejected{};
    try { std::forward<F>(action)(); } catch (const std::logic_error&) { rejected = true; }
    Check(rejected, "read-only traversal allowed character timer mutation");
}
struct Observer {
    std::function<void(entt::registry&, entt::entity)> action;
    void Run(entt::registry& actors, entt::entity actor) { action(actors, actor); }
};

void FirstWorkerAndAccessGuards() {
    // This must precede the first owner-thread call into the service.
    const auto actor = Actor();
    const auto rejected = std::async(std::launch::async, [actor] {
        int count{};
        const auto attempt = [&](auto action) {
            try { action(); } catch (const std::logic_error&) { ++count; }
        };
        attempt([&] { (void)ct::Schedule(actor, Kind::Recovery, 1, Tick); });
        attempt([&] { (void)ct::Read(actor, Kind::Recovery); });
        attempt([&] { (void)ct::Current({}); });
        attempt([&] { (void)ct::Latest({}); });
        attempt([&] { (void)ct::Consume({}); });
        attempt([&] { (void)ct::Cancel(actor, Kind::Recovery); });
        attempt([&] { ct::CancelAll(actor); });
        attempt([&] { ct::Update(1); });
        attempt([&] { ct::Clear(); });
        attempt([&] { (void)ct::Deadline(1); });
        attempt([&] { (void)ct::Pulse(); });
        attempt([&] { (void)ct::Size(); });
        attempt([&] { (void)ct::Remaining({}); });
        return count;
    }).get();
    Check(rejected == 13 && ct::Size() == 0 && !g_registry.all_of<ct::State>(actor),
        "first worker call acquired or touched the owner-thread service");
    Check(ct::Schedule(actor, Kind::Recovery, 5, Tick), "owner failed after rejected worker initialization");
    const auto value = Timer(actor);
    {
        ecs::map::queries::ReadScope scope;
        Check(ct::Read(actor, Kind::Recovery) == value && ct::Current(value) && ct::Latest(value) && ct::Remaining(value) == 5 && ct::Size() == 1,
            "read-only scope refused immutable task inspection");
        RejectMutation([&] { (void)ct::Schedule(actor, Kind::Death, 1, Tick); });
        RejectMutation([&] { (void)ct::Cancel(actor, Kind::Recovery); });
        RejectMutation([&] { ct::CancelAll(actor); });
        RejectMutation([&] { (void)ct::Consume(value); });
        RejectMutation([&] { ct::Update(ct::Pulse()); });
        RejectMutation([&] { ct::Clear(); });
    }
    Check(ct::Current(value) && ct::Size() == 1 && ct::Cancel(actor, Kind::Recovery),
        "rejected mutation changed the armed task");
}

void IndependentKindsAndStableTies() {
    Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
    Check(!ct::Schedule(entt::null, Kind::Recovery, 1, Tick), "null owner accepted");
    Check(!ct::Schedule(actor, static_cast<Kind>(255), 1, Tick), "invalid task kind accepted");
    Check(!ct::Schedule(actor, Kind::Recovery, 1, nullptr), "null callback accepted");
    const auto retired = Actor(); g_registry.destroy(retired);
    Check(!ct::Schedule(retired, Kind::Recovery, 1, Tick) && ct::Size() == 0, "retired actor accepted");
    std::array<Snapshot, 3> saved;
    size_t i{};
    for (const auto kind : {Kind::Recovery, Kind::Death, Kind::Stun}) {
        Check(ct::Schedule(actor, kind, 5, Tick), "independent character kind refused");
        saved[i++] = Timer(actor, kind);
    }
    Check(ct::Size() == 3 && !ct::Schedule(actor, Kind::Recovery, 1, Tick) && ct::Read(actor, Kind::Recovery) == saved[0],
        "duplicate scheduling replaced an armed generation");
    Run(now + 4);
    Check(fired.empty() && ct::Remaining(saved[1]) == 1, "task ran before its deadline");
    Run(now + 5);
    Check(fired == std::vector<Snapshot>(saved.begin(), saved.end()), "equal deadlines lost insertion order or a kind");
    for (const auto& value : saved)
        Check(!ct::Current(value) && !ct::Read(actor, value.kind) && !ct::Remaining(value), "completed generation stayed readable");
    Check(ct::Size() == 0, "one-shot kinds remained queued");
}

void MinimumDelayLateRepeatAndMonotonicPulse() {
    Reset(); const auto actor = Actor(); const auto now = ct::Pulse(); int repeats{};
    onTick = [&](const Snapshot& value) -> int64_t {
        return value.kind == Kind::Recovery && ++repeats < 3 ? 2 : 0;
    };
    Check(ct::Schedule(actor, Kind::Recovery, 0, Tick) && ct::Schedule(actor, Kind::Death, -100, Tick),
        "zero/negative delay was not clamped to one pulse");
    const auto recovery = Timer(actor), death = Timer(actor, Kind::Death);
    Check(ct::Remaining(recovery) == 1 && ct::Remaining(death) == 1, "minimum due interval differs");
    Run(now); Check(fired.empty(), "minimum delay fired immediately");
    Run(now + 1);
    Check(repeats == 1 && fired.size() == 2 && ct::Current(recovery) && ct::Remaining(recovery) == 2,
        "first repeat changed its generation or interval");
    Run(now + 30);
    Check(repeats == 2 && fired.size() == 3 && ct::Remaining(recovery) == 2,
        "late driver replayed catch-up work or repeated from the old deadline");
    Run(now + 30); ct::Update(now + 2);
    Check(repeats == 2 && ct::Pulse() == now + 30 && ct::Remaining(recovery) == 2,
        "duplicate/backward update rewound the clock or repeated work");
    Run(now + 32);
    Check(repeats == 3 && fired.size() == 4 && !ct::Current(recovery) && ct::Size() == 0,
        "repeat completion did not clear the matching slot");
}

void ConsumeContractAndTeardown() {
    Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
    Check(ct::Schedule(actor, Kind::Death, 1, Tick), "consume fixture failed");
    const auto value = Timer(actor, Kind::Death);
    Check(!ct::Consume(value) && ct::Current(value), "non-dispatch code consumed an armed task");
    onTick = [&](const Snapshot& current) -> int64_t {
        Check(current == value && ct::Current(current), "dispatch lost its task identity");
        Check(ct::Consume(current) && !ct::Read(actor, Kind::Death) && ct::Current(current),
            "consume did not hide the armed slot while preserving in-flight ownership");
        Check(!ct::Consume(current) && !ct::Cancel(actor, Kind::Death) && ct::Current(current),
            "ordinary cancel changed an already-consumed callback");
        Check(ct::Remaining(current) == 0, "in-flight due task has a future interval");
        return 100;
    };
    Run(now + 1);
    Check(fired.size() == 1 && !ct::Current(value) && ct::Size() == 0, "consumed callback repeated");

    Reset(); const auto next = Actor(); const auto base = ct::Pulse();
    Check(ct::Schedule(next, Kind::Death, 1, Tick) && ct::Schedule(next, Kind::Stun, 10, Tick), "cancel-all fixture failed");
    const auto old = Timer(next, Kind::Death), peer = Timer(next, Kind::Stun);
    onTick = [&](const Snapshot& current) -> int64_t {
        Check(ct::Consume(current), "teardown callback was not dispatching");
        ct::CancelAll(next);
        Check(!ct::Current(current) && !ct::Current(peer) && ct::Size() == 0,
            "teardown retained consumed or peer task ownership");
        return 100;
    };
    Run(base + 1); Run(base + 50);
    Check(fired.size() == 1 && !ct::Current(old), "teardown work returned after the callback");
}

void SuccessorAndExceptionFences() {
    for (const bool throws : {false, true}) {
        Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
        Check(ct::Schedule(actor, Kind::Death, 1, Tick), "successor fixture failed");
        const auto old = Timer(actor, Kind::Death); std::optional<Snapshot> successor;
        onTick = [&](const Snapshot& current) -> int64_t {
            if (current == old) {
                Check(ct::Consume(current) && ct::Schedule(actor, Kind::Death, 2, Tick), "consumed slot refused a successor");
                successor = Timer(actor, Kind::Death);
                Check(successor->task != old.task && !ct::Current(old) && ct::Current(*successor),
                    "successor did not replace the complete old task generation");
                if (throws) throw std::runtime_error("injected old callback failure");
                return 100;
            }
            Check(successor && current == *successor, "unexpected successor callback");
            return 0;
        };
        bool caught{};
        try { Run(now + 1); } catch (const std::runtime_error&) { caught = true; }
        Check(caught == throws && successor && ct::Read(actor, Kind::Death) == successor && ct::Size() == 1 &&
            ct::Remaining(*successor) == 2, "old completion/unwinding cleared a successor");
        Run(now + 3);
        Check(fired.size() == 2 && !ct::Current(old) && !ct::Current(*successor) && ct::Size() == 0,
            "successor was lost or old work repeated");
    }
    Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
    Check(ct::Schedule(actor, Kind::Recovery, 1, Tick) && ct::Schedule(actor, Kind::Stun, 1, Tick), "throwing fixture failed");
    const auto old = Timer(actor), peer = Timer(actor, Kind::Stun);
    onTick = [&](const Snapshot& value) -> int64_t {
        if (value == old) throw std::runtime_error("injected callback failure");
        return 0;
    };
    bool caught{}; try { Run(now + 1); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && !ct::Current(old) && ct::Current(peer) && ct::Remaining(peer) == 0 && ct::Size() == 1,
        "throwing task stranded itself or discarded another due task");
    Run(now + 1);
    Check(fired.size() == 2 && ct::Size() == 0, "pending peer could not resume after exception");
}

void RawTeardownAndActorReuse() {
    Reset(); auto actor = Actor(); auto now = ct::Pulse();
    Check(ct::Schedule(actor, Kind::Recovery, 5, Tick) && ct::Schedule(actor, Kind::Death, 5, Tick) &&
        ct::Schedule(actor, Kind::Stun, 5, Tick), "raw teardown fixture failed");
    const std::array old{Timer(actor), Timer(actor, Kind::Death), Timer(actor, Kind::Stun)};
    g_registry.remove<ct::State>(actor);
    Check(g_registry.valid(actor) && ct::Size() == 0, "raw State removal retained tasks");
    for (const auto& value : old) Check(!ct::Current(value), "removed State retained a valid snapshot");
    Run(now + 10); Check(fired.empty(), "removed State dispatched old work");
    Check(ct::Schedule(actor, Kind::Recovery, 1, Tick), "fresh State could not be created after removal");
    const auto retiring = Timer(actor); g_registry.destroy(actor);
    const auto replacement = Actor();
    Check(replacement != actor && entt::to_entity(replacement) == entt::to_entity(actor), "fixture did not recycle an entity index");
    Check(!ct::Current(retiring) && !ct::Read(replacement, Kind::Recovery) && ct::Size() == 0,
        "actor destruction or generation reuse revived old work");
    Check(ct::Schedule(replacement, Kind::Recovery, 1, Tick), "recycled actor could not start fresh work");
    const auto fresh = Timer(replacement); Run(ct::Pulse() + 1);
    Check(fired.size() == 1 && fired[0] == fresh && !ct::Current(retiring), "recycled actor received a retired callback");

    Reset(); std::vector<Snapshot> clearing;
    for (int i = 0; i < 4; ++i) {
        actor = Actor();
        for (const auto kind : {Kind::Recovery, Kind::Death, Kind::Stun}) {
            Check(ct::Schedule(actor, kind, 1, Tick), "registry-clear fixture failed");
            clearing.push_back(Timer(actor, kind));
        }
    }
    g_registry.clear();
    Check(ct::Size() == 0, "registry clear left character tasks");
    for (const auto& value : clearing) Check(!ct::Current(value), "registry clear retained a full actor generation");
    Run(ct::Pulse() + 5); Check(fired.empty(), "registry-cleared work dispatched");
}

void PublicationGenerations() {
    Reset(); const auto actor = Actor();
    Check(ct::Schedule(actor, Kind::Death, 1, Tick), "publication generation fixture failed");
    const auto old = Timer(actor, Kind::Death);
    Check(ct::Latest(old) && ct::Cancel(actor, Kind::Death) && !ct::Current(old) && ct::Latest(old),
        "ordinary cancellation erased the non-owning publication stamp");
    Check(ct::Schedule(actor, Kind::Death, 1, Tick), "new publication after cancel failed");
    const auto successor = Timer(actor, Kind::Death);
    ct::CancelAll(actor); g_registry.remove<ct::State>(actor);
    Check(!ct::Latest(old) && ct::Latest(successor) && !ct::Current(successor),
        "State removal forgot a cancelled successor and reauthorized older work");
    Check(ct::Schedule(actor, Kind::Death, 1, Tick), "replacement after raw State removal failed");
    const auto executing = Timer(actor, Kind::Death); std::optional<Snapshot> cancelled;
    onTick = [&](const Snapshot& value) -> int64_t {
        Check(value == executing && ct::Consume(value) && ct::Schedule(actor, Kind::Death, 3, Tick),
            "in-flight publication could not be superseded");
        cancelled = Timer(actor, Kind::Death);
        Check(ct::Cancel(actor, Kind::Death) && !ct::Read(actor, Kind::Death) && !ct::Current(*cancelled) &&
            ct::Latest(*cancelled) && !ct::Latest(value), "cancelled successor did not fence older partial rollback");
        return 100;
    };
    Run(ct::Pulse() + 1);
    Check(cancelled && ct::Size() == 0 && ct::Latest(*cancelled) && !ct::Current(executing),
        "old finish overwrote the latest cancelled publication");
}

void ConstructionObservers() {
    for (int action = 0; action < 6; ++action) {
        Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
        std::optional<Snapshot> original, successor; bool entered{};
        Observer observer{[&](entt::registry& actors, entt::entity current) {
            Check(current == actor && !entered, "constructor callback recursed unexpectedly"); entered = true;
            original = Timer(current);
            if (action == 0) actors.destroy(current);
            else if (action == 1) actors.remove<ct::State>(current);
            else if (action == 2) ct::Cancel(current, Kind::Recovery);
            else if (action == 3) {
                Check(ct::Cancel(current, Kind::Recovery) && ct::Schedule(current, Kind::Recovery, 2, Tick),
                    "constructor could not install an explicit successor");
                successor = Timer(current);
            } else if (action == 4) throw std::runtime_error("injected State construction failure");
            else actors.emplace<ecs::SpatialRetiring>(current);
        }};
        entt::scoped_connection connection{g_registry.on_construct<ct::State>().connect<&Observer::Run>(observer)};
        bool scheduled{}, caught{};
        try { scheduled = ct::Schedule(actor, Kind::Recovery, 1, Tick); }
        catch (const std::runtime_error&) { caught = true; }
        Check(entered && original && !scheduled && caught == (action == 4) && !ct::Current(*original),
            "cancelled/throwing constructor admitted the old generation");
        Check(ct::Size() == (action == 3 ? 1u : 0u), "constructor stranded or duplicated queued work");
        Run(now + 3);
        Check(fired.size() == (action == 3 ? 1u : 0u) && (!successor || fired[0] == *successor),
            "constructor successor was cleared by old cleanup");
    }
}

void ConstructorDrivenUpdates() {
    for (const bool generations : {true, false}) {
        Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
        std::optional<Snapshot> original; bool entered{};
        Observer observer{[&](entt::registry& actors, entt::entity current) {
            Check(current == actor && !entered, "publication update callback recursed"); entered = true;
            if (generations)
                original = Snapshot{actor, Kind::Recovery, actors.get<ct::Generations>(actor).latest[0],
                    entt::null, actors.get<ct::Generations>(actor).serials[0]};
            else original = Timer(actor);
            Run(now + 1);
        }};
        entt::scoped_connection connection;
        if (generations)
            connection = g_registry.on_construct<ct::Generations>().connect<&Observer::Run>(observer);
        else connection = g_registry.on_construct<ct::State>().connect<&Observer::Run>(observer);
        Check(!ct::Schedule(actor, Kind::Recovery, 1, Tick) && entered && original && !ct::Current(*original) && ct::Size() == 0,
            "constructor-driven completion left an admitted generation");
        const auto* raw = g_registry.try_get<ct::State>(actor);
        Check(!ct::Read(actor, Kind::Recovery) && (!raw || !raw->slots[0].armed),
            "already-completed publication left a ghost armed slot");
        Check(fired.size() == (generations ? 0u : 1u), "work dispatched before its owner State was published");
        connection.release();
        Check(ct::Schedule(actor, Kind::Recovery, 1, Tick), "constructor-driven completion blocked restart");
        const auto next = Timer(actor);
        Check(!ct::Latest(*original) && ct::Current(next), "restart reused the completed constructor generation");
        Run(ct::Pulse() + 1);
        Check(fired.back() == next && ct::Size() == 0, "fresh task after constructor completion did not finish");
    }
}

void RetiringAndMapTransfer() {
    Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
    Check(ct::Schedule(actor, Kind::Recovery, 3, Tick), "logical map transfer fixture failed");
    const auto original = Timer(actor);
    g_registry.get<ecs::MapIndex>(actor).value = 410000;
    g_registry.get<ecs::Position>(actor) = {987600, 271100, -120};
    Check(ct::Read(actor, Kind::Recovery) == original && ct::Current(original), "ordinary map/position transfer cancelled character work");
    onTick = [&](const Snapshot& value) -> int64_t {
        Check(value == original && g_registry.get<ecs::MapIndex>(value.actor).value == 410000 &&
            g_registry.get<ecs::Position>(value.actor).z == -120, "callback retained a source-map or position copy");
        return 0;
    };
    Run(now + 3); Check(fired.size() == 1 && ct::Size() == 0, "transferred character did not dispatch exactly once");
    Check(ct::Schedule(actor, Kind::Stun, 2, Tick), "retiring actor fixture failed");
    const auto old = Timer(actor, Kind::Stun);
    g_registry.emplace<ecs::SpatialRetiring>(actor);
    Check(!ct::Current(old) && !ct::Read(actor, Kind::Stun) && !ct::Schedule(actor, Kind::Death, 1, Tick),
        "retiring actor admitted work or kept readable ownership");
    Run(ct::Pulse() + 2);
    Check(fired.size() == 1 && ct::Size() == 0, "retiring actor received a due callback");
}

void CapturedContext() {
    Reset(); const auto actor = Actor(), context = Actor(); const auto now = ct::Pulse();
    Check(ct::Schedule(actor, Kind::Death, 1, Tick, context), "captured context fixture failed");
    const auto original = Timer(actor, Kind::Death);
    Check(original.context == context, "armed read lost the context generation");
    auto wrong = original; wrong.context = entt::null;
    Check(!ct::Current(wrong) && ct::Current(original), "a mismatched context authorized the task");
    g_registry.destroy(context); const auto replacement = Actor();
    Check(replacement != context && entt::to_entity(replacement) == entt::to_entity(context) && ct::Current(original),
        "context lifetime was rebound or incorrectly treated as generic actor lifetime");
    onTick = [&](const Snapshot& value) -> int64_t {
        Check(value == original && value.context == context && value.context != replacement,
            "dispatch replaced the captured context by a reused entity");
        Check(!ct::Consume(wrong) && ct::Current(value), "mismatched context consumed a current callback");
        return 0;
    };
    Run(now + 1); Check(fired.size() == 1 && ct::Size() == 0, "captured context callback did not finish");
}

void TaskVersionWrapCannotReviveSnapshot() {
    Reset(); const auto actor = Actor();
    Check(ct::Schedule(actor, Kind::Recovery, 1, Tick), "task-version wrap fixture failed");
    const auto retired = Timer(actor);
    Check(retired.serial != 0 && ct::Cancel(actor, Kind::Recovery), "initial publication had no independent serial");
    bool wrapped{};
    for (int cycle = 0; cycle < 10000; ++cycle) {
        Check(ct::Schedule(actor, Kind::Recovery, 1, Tick), "task-version churn could not publish fresh work");
        const auto fresh = Timer(actor);
        if (fresh.task == retired.task) {
            wrapped = true;
            // EnTT's finite task-entity version has wrapped on the same living
            // actor. A held Snapshot must still not authorize this successor.
            Check(!ct::Current(retired) && !ct::Latest(retired), "task-entity version wrap revived an old snapshot");
            Check(fresh.serial != 0 && fresh.serial != retired.serial && ct::Current(fresh) && ct::Latest(fresh),
                "independent publication serial failed to authorize only fresh work");
            Check(ct::Cancel(actor, Kind::Recovery), "wrapped successor could not be cancelled");
            break;
        }
        Check(ct::Cancel(actor, Kind::Recovery), "task-version churn left an armed generation");
    }
    Check(wrapped && ct::Size() == 0 && fired.empty(), "fixture did not exercise a finite task-version wrap within 10000 publications");
}

void ConstructorWrappedSuccessorSurvivesCleanup() {
    for (const bool throws : {false, true}) {
        Reset(); const auto actor = Actor();
        std::optional<Snapshot> original, successor; bool entered{};
        Observer observer{[&](entt::registry&, entt::entity current) {
            Check(current == actor && !entered, "constructor wrap callback recursed"); entered = true;
            original = Timer(actor);
            Check(ct::Cancel(actor, Kind::Recovery), "constructor wrap could not cancel the original task");
            for (int cycle = 0; cycle < 10000; ++cycle) {
                Check(ct::Schedule(actor, Kind::Recovery, 1, Tick), "constructor wrap could not publish fresh work");
                const auto fresh = Timer(actor);
                if (fresh.task == original->task) { successor = fresh; break; }
                Check(ct::Cancel(actor, Kind::Recovery), "constructor wrap churn left an armed task");
            }
            Check(successor && successor->serial != original->serial && ct::Current(*successor),
                "constructor wrap did not create an independently identified successor");
            if (throws) throw std::runtime_error("failure after constructor handle wrap");
        }};
        entt::scoped_connection connection{g_registry.on_construct<ct::State>().connect<&Observer::Run>(observer)};
        bool scheduled{}, caught{};
        try { scheduled = ct::Schedule(actor, Kind::Recovery, 1, Tick); }
        catch (const std::runtime_error&) { caught = true; }
        Check(entered && original && successor && !scheduled && caught == throws &&
            ct::Read(actor, Kind::Recovery) == successor && ct::Current(*successor) && !ct::Current(*original) && ct::Size() == 1,
            "old publication cleanup cancelled a raw-handle-aliased constructor successor");
        connection.release();
        Run(ct::Pulse() + 1);
        Check(fired == std::vector<Snapshot>{*successor} && ct::Size() == 0,
            "wrapped constructor successor was lost or dispatched as the old task");
    }
}

void ClockAnchorClearAndSaturation() {
    Reset(); const auto actor = Actor(); const auto now = ct::Pulse();
    clockHeart.pulse = now + 40;
    Check(ct::Deadline(7) == now + 47 && ct::Schedule(actor, Kind::Recovery, 7, Tick), "deadline ignored the current core heartbeat");
    const auto value = Timer(actor);
    Check(ct::Remaining(value) == 47, "remaining interval was not measured from the last queue pulse");
    Run(now + 40); Check(fired.empty() && ct::Remaining(value) == 7, "driver did not consume elapsed clock phase");
    ct::Clear();
    Check(!ct::Current(value) && ct::Size() == 0 && ct::Pulse() == now + 40, "Clear rewound time or kept task ownership");
    clockHeart.pulse = now;
    Check(ct::Deadline(3) == now + 43 && ct::Schedule(actor, Kind::Recovery, 3, Tick), "backward core heartbeat rewound a deadline");
    Run(now + 43); Check(fired.size() == 1 && ct::Size() == 0, "clock-anchored replacement did not dispatch");

    // Last case: the service pulse is deliberately monotonic and cannot reset.
    constexpr auto maximum = std::numeric_limits<int64_t>::max();
    Check(ct::Schedule(actor, Kind::Recovery, maximum, Tick), "saturating deadline fixture failed");
    const auto distantTimer = Timer(actor);
    Check(ct::Deadline(maximum) == maximum && ct::Remaining(distantTimer) == maximum - ct::Pulse(), "future deadline arithmetic overflowed");
    Run(maximum - 1); Check(fired.size() == 1 && ct::Remaining(distantTimer) == 1, "saturated deadline fired early");
    Run(maximum); Check(fired.size() == 2 && !ct::Current(distantTimer) && ct::Size() == 0, "saturated deadline failed to complete");
    Check(ct::Deadline(1) == maximum && ct::Deadline(std::numeric_limits<int64_t>::min()) == maximum,
        "maximum pulse wrapped during delay clamping");
    ct::Clear(); g_registry.clear();
}
}

int main() {
    try {
        FirstWorkerAndAccessGuards(); IndependentKindsAndStableTies(); MinimumDelayLateRepeatAndMonotonicPulse();
        ConsumeContractAndTeardown(); SuccessorAndExceptionFences(); RawTeardownAndActorReuse(); PublicationGenerations();
        ConstructionObservers(); ConstructorDrivenUpdates();
        RetiringAndMapTransfer(); CapturedContext(); TaskVersionWrapCannotReviveSnapshot();
        ConstructorWrappedSuccessorSurvivesCleanup(); ClockAnchorClearAndSaturation();
        std::cout << "Character timer service: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Character timer service failure: " << error.what() << '\n';
        return 1;
    }
}
