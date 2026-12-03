#include "../../core/stdafx.h"
#include "GroundLootService.hpp"
#include "MapActivityService.hpp"
#include "MapWorld.hpp"
#include "SpatialService.hpp"
#include "../Registry.hpp"
#include "../map/SectorQueries.hpp"
#include "../components/spatial_components.hpp"
#include "../components/transform_components.hpp"
#include "../../core/config.h"
#include <algorithm>
#include <chrono>
#include <limits>
#include <map>
#include <queue>
#include <unordered_map>

namespace ecs::ground_loot {
namespace {
Hooks hooks;
std::unordered_map<uint32_t,Handle> byVid;
std::map<std::array<uint8_t,16>,Handle> byCurrency;
bool clearing{};
struct WallDeadline {
    int64_t at{};
    Handle owner;
    activity::Handle task;
};
struct LaterWall {
    bool operator()(const WallDeadline& a,const WallDeadline& b) const {return a.at>b.at;}
};
using WallQueue=std::priority_queue<WallDeadline,std::vector<WallDeadline>,LaterWall>;
WallQueue wallDeadlines;
activity::Handle bridge;
void RefreshBridge();
void TrackWall(Handle owner,activity::Handle task,int64_t at,int64_t pulse);
void Owner() { if(auto* world=MapWorld::instance_ptr())world->MapRuntime().RequireOwner(); }
void Mutable() { Owner();map::queries::RequireMutable(); }
State* Raw(Handle handle) { return g_registry.valid(handle.entity)?g_registry.try_get<State>(handle.entity):nullptr; }
int64_t Now() {
    return hooks.nowMs?hooks.nowMs():std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
int64_t Delay(int64_t ms) {
    const auto rate=int64_t(std::max(1,passes_per_sec));
    if(ms> (std::numeric_limits<int64_t>::max()-999)/rate)return std::numeric_limits<int64_t>::max();
    return std::max<int64_t>(1,(std::max<int64_t>(0,ms)*rate+999)/1000);
}
map::MapHandle VisualMap(entt::entity visual) {
    auto* world=MapWorld::instance_ptr();if(!world||!g_registry.valid(visual))return {};
    return world->MapRuntime().ReadSector(SpatialService::Owner(g_registry,visual)).map;
}
bool Linked(Handle handle,const State& state) {
    const auto* link=g_registry.valid(state.visual)?g_registry.try_get<VisualLink>(state.visual):nullptr;
    return link&&link->controller==handle;
}
bool Source(const State& state) {
    auto* world=MapWorld::instance_ptr();if(!world||!state.source||state.lost)return false;
    const auto& maps=world->MapRuntime();
    return maps.Valid(state.source)&&!maps.IsDraining(state.source)&&maps.Find(state.mapIndex)==state.source;
}
bool AtSource(Handle handle,const State& state) {
    if(!Linked(handle,state)||!Source(state))return false;
    const auto* index=g_registry.try_get<MapIndex>(state.visual);
    return index&&index->value==state.mapIndex&&VisualMap(state.visual)==state.source;
}
void EraseIndexes(Handle handle,const State& state) {
    if(const auto it=byVid.find(state.vid);it!=byVid.end()&&it->second==handle)byVid.erase(it);
    if(state.currency) {
        const auto it=byCurrency.find(state.currency->operation);
        if(it!=byCurrency.end()&&it->second==handle)byCurrency.erase(it);
    }
}
void CancelTask(Handle handle) {
    auto* state=Raw(handle);if(!state)return;
    const auto task=state->task;state->task={};state->deadlineMs=0;state->deadlinePulse=0;
    if(task)if(auto* world=MapWorld::instance_ptr())world->Activities().Cancel(task);
    RefreshBridge();
}
void Finish(activity::Handle task,const activity::Payload& payload) {
    const Handle handle{payload.owner};auto* state=Raw(handle);
    if(state&&state->task==task) {state->task={};state->deadlineMs=0;state->deadlinePulse=0;}
    RefreshBridge();
}
bool WallCurrent(const WallDeadline& entry) {
    const auto* state=Raw(entry.owner);auto* world=MapWorld::instance_ptr();
    return state&&!state->retiring&&!state->pending&&state->task==entry.task&&state->deadlineMs==entry.at&&
        world&&world->Activities().Valid(entry.task);
}
void PruneWall() {while(!wallDeadlines.empty()&&!WallCurrent(wallDeadlines.top()))wallDeadlines.pop();}
void BridgeFinished(activity::Handle task,const activity::Payload&) {if(bridge==task)bridge={};}
int64_t BridgeTick(activity::Handle task,const activity::Payload&) {
    if(bridge!=task)return 0;
    const auto now=Now();auto* world=MapWorld::instance_ptr();if(!world)return 0;
    PruneWall();
    while(!wallDeadlines.empty()&&wallDeadlines.top().at<=now) {
        const auto due=wallDeadlines.top();wallDeadlines.pop();
        if(WallCurrent(due)) {
            // A batched update may already contain the original exact pulse.
            // Only pull a future pulse deadline forward; never postpone due work.
            auto* state=Raw(due.owner);
            if(state&&state->deadlinePulse>world->Activities().Pulse()) {
                state->deadlinePulse=MapActivityDeadline(1);
                world->Activities().Reschedule(due.task,state->deadlinePulse);
            }
        }
        PruneWall();
    }
    return wallDeadlines.empty()?0:Delay(std::min<int64_t>(1000,std::max<int64_t>(1,wallDeadlines.top().at-now)));
}
void RefreshBridge() {
    auto* world=MapWorld::instance_ptr();if(!world) {bridge={};return;}
    PruneWall();
    if(wallDeadlines.empty()||clearing) {
        const auto old=bridge;bridge={};if(old)world->Activities().Cancel(old);return;
    }
    if(bridge&&world->Activities().Valid(bridge))return;
    bridge={};
    activity::Payload payload;
    const auto wait=std::min<int64_t>(1000,std::max<int64_t>(1,wallDeadlines.top().at-Now()));
    bridge=world->Activities().Schedule(payload,MapActivityDeadline(Delay(wait)),BridgeTick,BridgeFinished);
}
void TrackWall(Handle owner,activity::Handle task,int64_t at,int64_t pulse) {
    auto* state=Raw(owner);if(!state||state->retiring||state->pending||state->task!=task)return;
    state->deadlineMs=at;state->deadlinePulse=pulse;wallDeadlines.push({at,owner,task});
    if(wallDeadlines.size()>64+4*byVid.size()) {
        std::vector<WallDeadline> live;live.reserve(byVid.size());
        while(!wallDeadlines.empty()) {const auto value=wallDeadlines.top();wallDeadlines.pop();if(WallCurrent(value))live.push_back(value);}
        wallDeadlines=WallQueue(LaterWall{},std::move(live));
    }
    RefreshBridge();
}
bool CleanupAllowed(Handle handle,const State& state) {
    if(!g_registry.valid(state.visual)||!Linked(handle,state))return false;
    const auto actual=VisualMap(state.visual);
    const auto* index=g_registry.try_get<MapIndex>(state.visual);
    return (!actual||actual==state.source)&&(!index||index->value==state.mapIndex);
}
void CleanupVisual(Handle handle,const State& state) {
    if(!Linked(handle,state))return;
    const bool owned=CleanupAllowed(handle,state);
    g_registry.remove<VisualLink>(state.visual);
    // A component observer may have adopted/transferred the visual. Old work
    // cannot remove the new link, map membership or entity generation.
    if(!owned||!g_registry.valid(state.visual)||g_registry.all_of<VisualLink>(state.visual))return;
    const auto actual=VisualMap(state.visual);
    const auto* index=g_registry.try_get<MapIndex>(state.visual);
    if((actual&&actual!=state.source)||(index&&index->value!=state.mapIndex))return;
    SpatialService::RemoveEntity(g_registry,state.visual);
    if(!g_registry.valid(state.visual)||g_registry.all_of<VisualLink>(state.visual))return;
    const auto after=VisualMap(state.visual);
    const auto* afterIndex=g_registry.try_get<MapIndex>(state.visual);
    if(after||(afterIndex&&afterIndex->value!=state.mapIndex))return;
    g_registry.destroy(state.visual);
}
void Removed(entt::registry&,entt::entity entity) {
    Mutable();
    const Handle handle{entity};auto* state=Raw(handle);if(!state||state->retiring)return;
    const auto saved=*state;state->retiring=true;
    EraseIndexes(handle,saved);CancelTask(handle);CleanupVisual(handle,saved);
}
void Lost(Handle handle) {
    Mutable();
    auto* state=Raw(handle);if(!state||state->retiring)return;
    state->lost=true;state->retryMs=0;++state->revision;
    Schedule(handle);
}
void LinkRemoved(entt::registry& reg,entt::entity visual) {
    if(const auto* link=reg.try_get<VisualLink>(visual))Lost(link->controller);
}
void PlacementRemoved(entt::registry& reg,entt::entity visual) {
    if(const auto* link=reg.try_get<VisualLink>(visual))Lost(link->controller);
}
void Connect() {
    static entt::scoped_connection stateConnection{g_registry.on_destroy<State>().connect<&Removed>()};
    static entt::scoped_connection linkConnection{g_registry.on_destroy<VisualLink>().connect<&LinkRemoved>()};
    static entt::scoped_connection placementConnection{g_registry.on_destroy<SectorPlacement>().connect<&PlacementRemoved>()};
}
int64_t RepeatPulse(int64_t delay) {
    auto* world=MapWorld::instance_ptr();const auto pulse=world?world->Activities().Pulse():0;
    return pulse>std::numeric_limits<int64_t>::max()-delay?std::numeric_limits<int64_t>::max():pulse+delay;
}
int64_t Tick(activity::Handle task,const activity::Payload& payload) {
    const Handle handle{payload.owner};auto saved=Read(handle);
    if(!saved||saved->retiring||saved->task!=task||saved->pending)return 0;
    try {
    const auto now=Now();
    if(!AtSource(handle,*saved)||auriga::item::GroundLootExpired(saved->loot,now)) {
        if(!saved->ownedId) {Retire(handle);return 0;}
        if(hooks.expireOwned)hooks.expireOwned(handle);
        const auto current=Read(handle);
        // SQL queue/admission failure retries at the existing one-second
        // cadence. An accepted operation pauses until its completion rearms.
        if(current&&current->task==task&&!current->pending) {const auto delay=Delay(1000);TrackWall(handle,task,now+1000,RepeatPulse(delay));return delay;}
        return 0;
    }
    if(!saved->reservedClaimMs&&saved->loot.claimPid&&!auriga::item::GroundClaimActive(saved->loot,now)) {
        auto* state=Raw(handle);if(!state||state->task!=task)return 0;
        state->loot.claimPid=0;++state->revision;
        if(hooks.clearClaim)hooks.clearClaim(handle);
        saved=Read(handle);if(!saved||saved->task!=task||saved->pending)return 0;
    }
    auto due=saved->loot.expiresMs;
    if(!saved->reservedClaimMs&&saved->loot.claimPid)due=std::min(due,saved->loot.claimEndsMs);
    due=std::max(due,saved->retryMs);
    const auto delay=Delay(std::max<int64_t>(1,due-now));
    TrackWall(handle,task,due,RepeatPulse(delay));
    return delay;
    } catch(...) {
        const auto current=Read(handle);
        if(current&&current->task==task&&!current->pending) {
            if(current->ownedId)Raw(handle)->retryMs=Now()+1000;
            Schedule(handle);
        }
        throw;
    }
}
}
void Configure(Hooks value) { Mutable();hooks=std::move(value);Connect(); }
Handle Find(uint32_t vid) {
    Owner();const auto it=byVid.find(vid);if(it==byVid.end())return {};
    const auto* state=Raw(it->second);
    return state&&!state->retiring&&state->vid==vid?it->second:Handle{};
}
Handle FindCurrency(const std::array<uint8_t,16>& operation) {
    Owner();const auto it=byCurrency.find(operation);if(it==byCurrency.end())return {};
    const auto* state=Raw(it->second);
    return state&&!state->retiring&&state->currency&&state->currency->operation==operation?it->second:Handle{};
}
std::optional<State> Read(Handle handle) {
    Owner();const auto* state=Raw(handle);return state&&!state->retiring?std::optional<State>{*state}:std::nullopt;
}
bool SourceCurrent(Handle handle) {const auto state=Read(handle);return state&&Source(*state);}
bool Placed(Handle handle) {const auto state=Read(handle);return state&&AtSource(handle,*state);}
void Schedule(Handle handle) {
    Mutable();CancelTask(handle);auto saved=Read(handle);
    if(!saved||saved->pending||clearing)return;
    auto* world=MapWorld::instance_ptr();if(!world)return;
    const auto now=Now();auto due=saved->loot.expiresMs;
    if(!saved->reservedClaimMs&&saved->loot.claimPid)due=std::min(due,saved->loot.claimEndsMs);
    if(!AtSource(handle,*saved))due=now;
    due=std::max(due,saved->retryMs);
    activity::Payload payload;payload.owner=handle.entity;payload.values[0]=saved->vid;
    // Deliberately not map-bound: committed escrow cleanup outlives that map.
    const auto pulse=MapActivityDeadline(Delay(due-now));
    const auto task=world->Activities().Schedule(payload,pulse,Tick,Finish);
    if(auto* current=Raw(handle);current&&!current->retiring) {current->task=task;TrackWall(handle,task,due,pulse);}
    else world->Activities().Cancel(task);
}
Handle Create(State state) {
    Mutable();Connect();
    if(clearing||!state.vid||!state.source||state.mapIndex<=0||!g_registry.valid(state.visual)||
       g_registry.any_of<VisualLink>(state.visual)||Find(state.vid)||
       (state.currency&&FindCurrency(state.currency->operation)))return {};
    const Handle handle{g_registry.create()};
    state.task={};state.revision=1;state.operation=state.pending?1:0;state.retiring=false;state.lost=false;state.retryMs=0;state.deadlineMs=0;state.deadlinePulse=0;
    const State original=state;
    try {
        g_registry.storage<State>().push(handle.entity,&state);
        const auto saved=Read(handle);if(!saved) {if(g_registry.valid(handle.entity))g_registry.destroy(handle.entity);return {};}
        if(saved->visual!=original.visual||saved->vid!=original.vid||saved->source!=original.source||
           saved->mapIndex!=original.mapIndex||saved->sourcePid!=original.sourcePid||saved->ownedId!=original.ownedId||
           saved->pending!=original.pending||saved->operation!=original.operation||saved->task||saved->lost||
           bool(saved->currency)!=bool(original.currency)||
           (saved->currency&&saved->currency->operation!=original.currency->operation)) {
            // Constructor observers cannot redirect this unpublished record's
            // identity. Rollback uses the original visual/map, never their target.
            CancelTask(handle);
            if(auto* current=Raw(handle))*current=original;
            Retire(handle);return {};
        }
        if(Find(saved->vid)||(saved->currency&&FindCurrency(saved->currency->operation))) {Retire(handle);return {};}
        byVid.emplace(saved->vid,handle);
        if(saved->currency)byCurrency.emplace(saved->currency->operation,handle);
        const VisualLink link{handle};g_registry.storage<VisualLink>().push(saved->visual,&link);
        if(!Placed(handle)) {Retire(handle);return {};}
        Schedule(handle);
        return Read(handle)?handle:Handle{};
    } catch(...) {
        CancelTask(handle);
        if(auto* current=Raw(handle))*current=original;
        Retire(handle);
        if(g_registry.valid(handle.entity)&&!g_registry.all_of<State>(handle.entity))g_registry.destroy(handle.entity);
        throw;
    }
}
bool Write(Handle handle,uint64_t expectedRevision,State replacement) {
    Mutable();auto* state=Raw(handle);
    if(!state||state->retiring||state->revision!=expectedRevision||replacement.visual!=state->visual||
       replacement.vid!=state->vid||replacement.source!=state->source||replacement.mapIndex!=state->mapIndex||
       replacement.task!=state->task||replacement.operation!=state->operation||replacement.pending!=state->pending||
       replacement.lost!=state->lost||replacement.retiring||replacement.retryMs!=state->retryMs||replacement.deadlineMs!=state->deadlineMs||replacement.deadlinePulse!=state->deadlinePulse||replacement.revision!=state->revision)return false;
    const auto previousCurrency=state->currency;
    if(replacement.currency&&(!previousCurrency||previousCurrency->operation!=replacement.currency->operation))
        if(const auto current=FindCurrency(replacement.currency->operation);current&&current!=handle)return false;
    if(previousCurrency&&(!replacement.currency||previousCurrency->operation!=replacement.currency->operation)) {
        const auto found=byCurrency.find(previousCurrency->operation);if(found!=byCurrency.end()&&found->second==handle)byCurrency.erase(found);
    }
    if(replacement.currency)byCurrency[replacement.currency->operation]=handle;
    replacement.revision=state->revision+1;*state=std::move(replacement);Schedule(handle);return bool(Read(handle));
}
std::optional<uint64_t> Begin(Handle handle) {
    Mutable();auto* state=Raw(handle);if(!state||state->retiring||state->pending)return std::nullopt;
    if(state->operation==std::numeric_limits<uint64_t>::max())return std::nullopt;
    state->pending=true;state->retryMs=0;++state->operation;++state->revision;const auto operation=state->operation;
    CancelTask(handle);return operation;
}
bool OperationCurrent(Handle handle,uint64_t operation) {
    const auto state=Read(handle);return state&&state->pending&&operation&&state->operation==operation;
}
bool Complete(Handle handle,uint64_t operation) {
    Mutable();if(!OperationCurrent(handle,operation))return false;
    auto* state=Raw(handle);state->pending=false;++state->revision;
    if(state->ownedId&&(!AtSource(handle,*state)||auriga::item::GroundLootExpired(state->loot,Now())))state->retryMs=Now()+1000;
    Schedule(handle);return bool(Read(handle));
}
bool Retire(Handle handle) {
    Mutable();auto* state=Raw(handle);if(!state||state->retiring)return false;
    const auto saved=*state;state->retiring=true;
    EraseIndexes(handle,saved);CancelTask(handle);
    g_registry.remove<State>(handle.entity);
    CleanupVisual(handle,saved);
    // State-removal observers may explicitly publish another controller here.
    if(g_registry.valid(handle.entity)&&!g_registry.all_of<State>(handle.entity))g_registry.destroy(handle.entity);
    return true;
}
void Clear() {
    Mutable();const bool previous=clearing;clearing=true;
    std::vector<Handle> remove;for(const auto entity:g_registry.view<State>())remove.push_back({entity});
    try {for(const auto handle:remove)Retire(handle);}catch(...) {clearing=previous;throw;}
    clearing=previous;RefreshBridge();
}
}
