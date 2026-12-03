#include "../../core/stdafx.h"
#include "BuildingCollisionService.hpp"
#include "MapActivityService.hpp"
#include "MapWorld.hpp"
#include "../Registry.hpp"
#include "../components/spatial_components.hpp"
#include "../map/SectorQueries.hpp"
#include "../../core/config.h"
#include <algorithm>

namespace ecs::building_collision {
namespace {
Operations operations;
Handle pendingHead, pendingTail;
activity::Handle watchdog;
size_t leases{};
bool clearing{}, retrying{};
struct Preparing;
Preparing* preparation{};

void Owner() { if (auto* world = MapWorld::instance_ptr()) world->MapRuntime().RequireOwner(); }
void Mutable() { Owner(); map::queries::RequireMutable(); }
State* Raw(Handle handle) { return g_registry.valid(handle.entity) ? g_registry.try_get<State>(handle.entity) : nullptr; }
bool Active(map::MapHandle source) {
    auto* world = MapWorld::instance_ptr();
    return world && world->MapRuntime().Valid(source) && !world->MapRuntime().IsDraining(source);
}
bool Same(const map::TerrainRegionRect& a, const map::TerrainRegionRect& b) {
    return a.startX == b.startX && a.startY == b.startY && a.endX == b.endX && a.endY == b.endY && a.rotation == b.rotation;
}
bool Identity(const State& a, const State& b) {
    return a.building == b.building && a.map == b.map && Same(a.region, b.region) && a.flags == b.flags;
}
bool Linked(Handle handle, const State& state) {
    const auto* link = g_registry.valid(state.building) ? g_registry.try_get<Link>(state.building) : nullptr;
    return state.linked && link && link->lease == handle;
}
int64_t Interval() { return std::max<int64_t>(1, passes_per_sec); }
void StopIdleWatchdog() {
    if (leases || preparation) return;
    const auto old = watchdog; watchdog = {};
    if (old) if (auto* world = MapWorld::instance_ptr()) world->Activities().Cancel(old);
}
struct Preparing {
    map::MapHandle map;
    Preparing* previous;
    explicit Preparing(map::MapHandle source) : map(source), previous(preparation) { preparation = this; }
    ~Preparing() {
        preparation = previous;
        // The last task is already detached before scheduler compaction. A
        // compaction allocation failure must not terminate exception rollback.
        try { StopIdleWatchdog(); } catch (...) {}
    }
};
bool PreparingMap(map::MapHandle source) {
    for (auto* frame = preparation; frame; frame = frame->previous) if (frame->map == source) return true;
    return false;
}

void Dequeue(Handle handle) {
    auto* state = Raw(handle); if (!state || !state->pending) return;
    const auto previous = state->previous, next = state->next;
    if (auto* before = Raw(previous); before && before->next == handle) before->next = next;
    if (auto* after = Raw(next); after && after->previous == handle) after->previous = previous;
    if (pendingHead == handle) pendingHead = next;
    if (pendingTail == handle) pendingTail = previous;
    state->previous = {}; state->next = {}; state->pending = false;
}
void Enqueue(Handle handle) {
    auto* state = Raw(handle); if (!state || state->removing || state->pending) return;
    state->pending = true; state->previous = pendingTail; state->next = {};
    if (auto* previous = Raw(pendingTail)) previous->next = handle;
    else pendingHead = handle;
    pendingTail = handle;
}
void Detach(Handle handle) {
    auto* state = Raw(handle); if (!state || !Linked(handle, *state)) return;
    const auto building = state->building; state->linked = false;
    try { g_registry.remove<Link>(building); }
    catch (...) {
        // A throwing removal observer leaves the component in EnTT storage.
        // Retrying later must still detach that exact link before retiring us.
        if (auto* current = Raw(handle)) {
            const auto* link = g_registry.valid(building) ? g_registry.try_get<Link>(building) : nullptr;
            current->linked = link && link->lease == handle;
        }
        throw;
    }
}
void Erase(Handle handle) {
    auto* state = Raw(handle); if (!state || state->removing) return;
    state->removing = true;
    Dequeue(handle);
    std::exception_ptr failure;
    try { Detach(handle); } catch (...) { failure = std::current_exception(); }
    state = Raw(handle); if (!state) return;
    if (state->counted) { state->counted = false; --leases; }
    g_registry.remove<State>(handle.entity);
    if (g_registry.valid(handle.entity) && !g_registry.all_of<State>(handle.entity)) g_registry.destroy(handle.entity);
    StopIdleWatchdog();
    if (failure) std::rethrow_exception(failure);
}
bool Set(const State& state) {
    const auto fn = operations.set;
    return fn ? fn(state.map, state.region, state.flags) :
        map::TerrainRegion{MapWorld::instance().MapRuntime()}.Set(state.map, state.region, state.flags);
}
bool Remove(const State& state) {
    const auto fn = operations.remove;
    return fn ? fn(state.map, state.region, state.flags) :
        map::TerrainRegion{MapWorld::instance().MapRuntime()}.Remove(state.map, state.region, state.flags);
}
bool ReleaseLease(Handle handle) {
    auto* state = Raw(handle); if (!state || state->removing) return true;
    state->releaseRequested = true;
    if (state->applying || state->releasing) return false;
    state->releasing = true;
    const auto saved = *state;
    // Link/removal observers may attempt another building on this map. Keep
    // admission closed until old flags are gone or their pending lease is queued.
    Preparing releasing(saved.map);
    // Drop actor linkage first. The independent lease owns all later cleanup,
    // even if a link-removal observer destroys/recycles the actor.
    try { Detach(handle); } catch (...) {
        state = Raw(handle);
        if (state) { state->releasing = false; if (state->applied) Enqueue(handle); else Erase(handle); }
        return false;
    }
    state = Raw(handle); if (!state || state->removing) return true;
    if (!saved.applied || !Active(saved.map)) { state->releasing = false; Erase(handle); return true; }
    bool removed{};
    try { removed = Remove(saved); } catch (...) { removed = false; }
    state = Raw(handle); if (!state || state->removing) return removed;
    state->releasing = false;
    if (removed || !Active(saved.map)) { state->applied = false; Erase(handle); return true; }
    Enqueue(handle);
    return false;
}
void LinkRemoved(entt::registry& actors, entt::entity building) {
    Mutable();
    const auto* link = actors.try_get<Link>(building); if (!link) return;
    const auto handle = link->lease;
    auto* state = Raw(handle);
    if (!state || state->removing || state->building != building || !state->linked) return;
    state->linked = false;
    ReleaseLease(handle);
}
void PlacementRemoved(entt::registry& actors, entt::entity building) {
    Mutable();
    const auto* link = actors.try_get<Link>(building); if (!link) return;
    const auto handle = link->lease;
    const auto* state = Raw(handle);
    // Normal reversible detach does not retire building collision. Map drain
    // closes admission before membership callbacks, so that source lifetime is
    // already over and its separate lease can be discarded without a scan.
    if (state && !state->removing && state->linked && state->building == building && !Active(state->map))
        ReleaseLease(handle);
}
void StateRemoved(entt::registry&, entt::entity lease) {
    Mutable();
    const Handle handle{lease}; auto* state = Raw(handle); if (!state || state->removing) return;
    // Direct destruction of a service record is terminal infrastructure teardown.
    // Supported actor destruction removes Link and keeps this record alive.
    state->removing = true; Dequeue(handle);
    if (state->counted) { state->counted = false; --leases; }
    try { Detach(handle); } catch (...) {}
    StopIdleWatchdog();
}
void Connect() {
    static entt::scoped_connection linkConnection{g_registry.on_destroy<Link>().connect<&LinkRemoved>()};
    static entt::scoped_connection stateConnection{g_registry.on_destroy<State>().connect<&StateRemoved>()};
    static entt::scoped_connection placementConnection{g_registry.on_destroy<SectorPlacement>().connect<&PlacementRemoved>()};
}
void RetryPending(std::optional<map::MapHandle> source) {
    if (retrying) return;
    struct Guard { bool& active; explicit Guard(bool& value) : active(value) { active = true; } ~Guard() { active = false; } } guard(retrying);
    const auto last = pendingTail;
    auto cursor = pendingHead;
    while (cursor) {
        const auto* state = Raw(cursor); if (!state) break;
        const auto next = state->next;
        if (!source || state->map == *source) ReleaseLease(cursor);
        if (cursor == last) break;
        cursor = next;
    }
}
bool Pending(map::MapHandle source) {
    auto cursor = pendingHead;
    while (cursor) {
        const auto* state = Raw(cursor); if (!state) return true;
        if (state->map == source) return true;
        cursor = state->next;
    }
    return false;
}
void WatchdogFinished(activity::Handle task, const activity::Payload&) { if (watchdog == task) watchdog = {}; }
int64_t WatchdogTick(activity::Handle task, const activity::Payload&) {
    if (watchdog != task) return 0;
    RetryPending(std::nullopt);
    return leases || preparation ? Interval() : 0;
}
void EnsureWatchdog() {
    auto* world = MapWorld::instance_ptr(); if (!world) throw std::logic_error("map world is required for collision ownership");
    if (watchdog && world->Activities().Valid(watchdog)) return;
    watchdog = {};
    // Allocate before the first terrain write. Releasing a failed cleanup only
    // links its existing ECS record into the pending queue.
    watchdog = world->Activities().Schedule({}, MapActivityDeadline(Interval()), WatchdogTick, WatchdogFinished);
}
bool Current(Handle handle, const State& expected) {
    const auto* state = Raw(handle);
    return state && !state->removing && Identity(*state, expected) && Linked(handle, *state) &&
        g_registry.valid(expected.building) && Active(expected.map);
}
void Abort(Handle handle, const State& expected) {
    auto* state = Raw(handle);
    if (!state) {
        if (g_registry.valid(handle.entity)) g_registry.destroy(handle.entity);
        return;
    }
    // No Set has committed on this path. Preserve the service's allocation and
    // source identity rather than an observer-modified destination.
    *state = expected;
    state->applying = false; state->applied = false;
    Erase(handle);
}
}

void Configure(Operations value) { Mutable(); operations = value; Connect(); }
Handle Find(entt::entity building) {
    Owner();
    const auto* link = g_registry.valid(building) ? g_registry.try_get<Link>(building) : nullptr;
    const auto* state = link ? Raw(link->lease) : nullptr;
    return state && !state->removing && state->building == building && state->linked ? link->lease : Handle{};
}
std::optional<State> Read(Handle handle) {
    Owner(); const auto* state = Raw(handle);
    return state && !state->removing ? std::optional<State>{*state} : std::nullopt;
}
bool CanPlace(map::MapHandle source) {
    Mutable();
    if (!Active(source) || clearing || PreparingMap(source)) return false;
    RetryPending(source);
    return Active(source) && !Pending(source) && !PreparingMap(source);
}
bool Release(entt::entity building) {
    Mutable();
    const auto handle = Find(building);
    return !handle || ReleaseLease(handle);
}
bool Apply(entt::entity building, map::MapHandle source, const map::TerrainRegionRect& region, uint32_t flags) {
    Mutable(); Connect();
    if (!g_registry.valid(building) || !CanPlace(source) || !Release(building)) return false;
    if (const auto* link = g_registry.try_get<Link>(building); link && !Raw(link->lease))
        g_registry.remove<Link>(building);
    if (!g_registry.valid(building) || g_registry.all_of<Link>(building) || !Active(source)) return false;
    Preparing preparing(source);
    EnsureWatchdog();
    const Handle handle{g_registry.create()};
    State initial; initial.building = building; initial.map = source; initial.region = region; initial.flags = flags; initial.applying = true;
    try {
        g_registry.storage<State>().push(handle.entity, &initial);
        auto* state = Raw(handle);
        if (!state || !Identity(*state, initial) || state->applied || state->pending || !state->applying || state->linked ||
            state->removing || state->counted || state->releasing || state->previous || state->next ||
            state->releaseRequested || !g_registry.valid(building) || !Active(source)) { Abort(handle, initial); return false; }
        state->counted = true; ++leases;
        state->linked = true;
        initial.counted = true; initial.linked = true;
        const Link link{handle}; g_registry.storage<Link>().push(building, &link);
        if (!Current(handle, initial) || Raw(handle)->releaseRequested) { Abort(handle, initial); return false; }
        EnsureWatchdog();
        bool applied{};
        try { applied = Set(initial); } catch (...) { Abort(handle, initial); throw; }
        state = Raw(handle); if (!state || state->removing) return false;
        state->applying = false; state->applied = applied;
        if (!applied) { Erase(handle); return false; }
        if (!Current(handle, initial) || state->releaseRequested) {
            state->building = initial.building; state->map = initial.map; state->region = initial.region; state->flags = initial.flags;
            ReleaseLease(handle); return false;
        }
        return true;
    } catch (...) {
        Abort(handle, initial);
        if (g_registry.valid(handle.entity) && !g_registry.all_of<State>(handle.entity)) g_registry.destroy(handle.entity);
        throw;
    }
}
void Retry() { Mutable(); RetryPending(std::nullopt); }
bool Clear() {
    Mutable();
    const bool previous = clearing; clearing = true;
    std::vector<Handle> remove;
    try {
        for (const auto entity : g_registry.view<State>()) remove.push_back({entity});
        for (const auto handle : remove) ReleaseLease(handle);
        clearing = previous; StopIdleWatchdog();
        return leases == 0;
    } catch (...) { clearing = previous; throw; }
}
}
