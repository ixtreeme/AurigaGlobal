#include "../../core/stdafx.h"
#include "ActorLifetimeService.hpp"
#include "MapActivityService.hpp"
#include "MapWorld.hpp"
#include "../Registry.hpp"
#include "../EntityInvariants.hpp"
#include "../map/SectorQueries.hpp"
#include "../components/character_runtime_components.hpp"
#include "../components/combat_components.hpp"
#include "../components/identity_components.hpp"
#include "../components/spatial_components.hpp"
#include "../systems/CombatSystem.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../../entity/char_manager.h"
#include "../../world/mining.h"
#include "../../world/fishing.h"
#include "../../core/config.h"
#include "../../core/utils.h"
#include <algorithm>
#include <string>

namespace ecs::actor_lifetime {
namespace {
bool ValidKind(Kind kind) { return static_cast<unsigned>(kind)<3; }
size_t Index(Kind kind) { return static_cast<size_t>(kind); }
void Owner() { if(auto* world=MapWorld::instance_ptr())world->MapRuntime().RequireOwner(); }
void Mutable() { Owner();map::queries::RequireMutable(); }
State* Raw(entt::entity actor) { return g_registry.valid(actor)?g_registry.try_get<State>(actor):nullptr; }
bool Basic(entt::entity actor) {
    return Invariants::HasAnyTypeTag(g_registry,actor)&&!g_registry.all_of<SpatialRetiring>(actor);
}
int32_t MapIndexOf(entt::entity actor) {
    const auto* index=g_registry.valid(actor)?g_registry.try_get<MapIndex>(actor):nullptr;
    return index?index->value:0;
}
map::MapHandle ActorMap(entt::entity actor) {
    auto* world=MapWorld::instance_ptr();if(!world||!g_registry.valid(actor))return {};
    return world->MapRuntime().ReadSector(map::queries::Owner(world->MapRuntime(),g_registry,actor)).map;
}
bool AtSource(const Snapshot& value) {
    if(!Basic(value.actor)||MapIndexOf(value.actor)!=value.mapIndex)return false;
    const auto owner=ActorMap(value.actor);
    if(!value.source)return value.kind==Kind::Idle&&value.mapIndex==0&&!owner;
    auto* world=MapWorld::instance_ptr();if(!world)return false;
    const auto& maps=world->MapRuntime();
    // Hidden/pre-Show actors have no membership but still expire, as before.
    return maps.Valid(value.source)&&!maps.IsDraining(value.source)&&maps.Find(value.mapIndex)==value.source&&
        (!owner||owner==value.source);
}
bool Matches(const Snapshot& value) {
    const auto* state=Raw(value.actor);if(!state||state->removing||!ValidKind(value.kind))return false;
    const auto& slot=state->slots[Index(value.kind)];
    return !slot.closing&&slot.task==value.task&&slot.source==value.source&&slot.mapIndex==value.mapIndex;
}
bool Empty(const std::array<Slot,3>& slots) {
    return std::none_of(slots.begin(),slots.end(),[](const Slot& slot){return bool(slot.task);});
}
Snapshot Value(entt::entity actor,Kind kind,const Slot& slot) {
    return {actor,kind,slot.task,slot.source,slot.mapIndex};
}
void Removed(entt::registry&,entt::entity actor) {
    auto* state=Raw(actor);if(!state||state->removing)return;
    const auto slots=state->slots;state->removing=true;state->slots={};
    if(auto* world=MapWorld::instance_ptr())
        for(const auto& slot:slots)if(slot.task)world->Activities().Cancel(slot.task);
}
void Connect() {
    static entt::scoped_connection connection{g_registry.on_destroy<State>().connect<&Removed>()};
}
bool Detach(const Snapshot& value) {
    auto* state=Raw(value.actor);
    if(!state||state->removing||!ValidKind(value.kind)||state->slots[Index(value.kind)].task!=value.task)return false;
    // The full activity generation owns this slot even if an observer changed
    // its source fields. A genuinely newer task has a different handle.
    state->slots[Index(value.kind)]={};
    if(Empty(state->slots)) {
        state->removing=true;
        g_registry.remove<State>(value.actor);
    }
    return true;
}
void Finish(activity::Handle task,const activity::Payload& payload) {
    const auto kind=static_cast<Kind>(payload.kind);if(!ValidKind(kind))return;
    Detach({payload.owner,kind,task,payload.map,static_cast<int32_t>(payload.values[0])});
}
void CancelExpected(const Snapshot& value) {
    Detach(value);
    if(auto* world=MapWorld::instance_ptr())world->Activities().Cancel(value.task);
}
int64_t Delay(int seconds) { return int64_t(std::max(1,passes_per_sec))*seconds; }
struct RaceValue {
    bool present{};
    uint32_t base{},polymorph{};
    bool operator==(const RaceValue&) const = default;
};
RaceValue Race(entt::entity actor) {
    const auto* value=g_registry.valid(actor)?g_registry.try_get<RaceState>(actor):nullptr;
    return value?RaceValue{true,value->baseRace,value->polymorphRace}:RaceValue{};
}
bool RightRace(const Snapshot& value,const RaceValue& expected) {
    const auto race=PlayerRuntime::GetRaceNum(value.actor);
    if(!AtSource(value)||Race(value.actor)!=expected)return false;
    const bool accepted=value.kind==Kind::Ore?mining::IsVeinOfOre(race):race==fishing::CAMPFIRE_MOB;
    return accepted&&AtSource(value)&&Race(value.actor)==expected;
}
bool SameRemainder(entt::entity actor,const std::array<Slot,3>& remaining) {
    const auto* state=Raw(actor);
    return Empty(remaining)?!state:state&&!state->removing&&state->slots==remaining;
}
bool HasVictim(entt::entity actor) {
    const auto* target=g_registry.try_get<CombatTarget>(actor);
    return target&&Invariants::HasAnyTypeTag(g_registry,target->target);
}
int64_t Tick(activity::Handle task,const activity::Payload& payload) {
    const auto kind=static_cast<Kind>(payload.kind);if(!ValidKind(kind))return 0;
    const auto value=Read(payload.owner,kind);
    if(!value||value->task!=task||value->source!=payload.map||value->mapIndex!=payload.values[0])return 0;
    const auto race=Race(value->actor);
    if(kind==Kind::Idle) {
        const auto victim=CombatSystem::GetVictim(value->actor);
        if(!Current(*value))return 0;
        if(victim!=entt::null)return Delay(300);
        const auto* name=g_registry.try_get<PlayerName>(value->actor);
        const std::string copiedName=name?name->value:std::string{};
        LOG_INFO("DESTROY_WHEN_IDLE: {}",copiedName);
    } else if(!RightRace(*value,race))return 0;
    if(!Current(*value))return 0;
    if(kind==Kind::Idle&&HasVictim(value->actor))return Delay(300);
    auto remaining=Raw(value->actor)->slots;remaining[Index(kind)]={};
    // Detach before actor retirement. Removal callbacks may transfer the actor
    // or publish new lifetime work; neither can be destroyed by this old task.
    CancelExpected(*value);
    if(!AtSource(*value)||!SameRemainder(value->actor,remaining))return 0;
    if(kind==Kind::Idle&&HasVictim(value->actor)) {
        StartIdle(value->actor);
        return 0;
    }
    if(kind!=Kind::Idle&&Race(value->actor)!=race)return 0;
    CHARACTER_MANAGER::instance().DestroyCharacter(value->actor);
    return 0;
}
bool Start(entt::entity actor,Kind kind) {
    Mutable();if(!ValidKind(kind)||!Basic(actor))return false;
    auto* world=MapWorld::instance_ptr();if(!world)return false;
    const auto index=MapIndexOf(actor);
    const auto source=index>0?world->MapRuntime().Find(index):map::MapHandle{};
    Snapshot expected{actor,kind,{},source,index};if(!AtSource(expected))return false;
    if(Read(actor,kind))return true;
    if(const auto* state=Raw(actor);state&&state->removing)return false;
    Stop(actor,kind);
    if(Read(actor,kind))return true; // An explicit callback-created successor wins.
    if(!AtSource(expected))return false;
    if(const auto* state=Raw(actor);state&&(state->removing||state->slots[Index(kind)].task))return false;
    int seconds=kind==Kind::Idle?300:40;
    if(kind!=Kind::Idle) {
        const auto race=Race(actor);
        if(!RightRace(expected,race)||!AtSource(expected))return false;
        if(Read(actor,kind))return true;
        if(kind==Kind::Ore)seconds=number(7*60,15*60);
        if(!AtSource(expected)||Race(actor)!=race)return false;
        // Admission callbacks may have armed a newer task.
        if(Read(actor,kind))return true;
        if(const auto* state=Raw(actor);state&&(state->removing||state->slots[Index(kind)].task))return false;
    }
    Connect();
    activity::Payload payload;payload.owner=actor;payload.map=source;payload.kind=static_cast<uint32_t>(kind);payload.values[0]=index;
    const auto task=world->Activities().Schedule(payload,MapActivityDeadline(Delay(seconds)),Tick,Finish);
    expected.task=task;
    try {
        const Slot slot{task,source,index,false};
        if(auto* state=Raw(actor))state->slots[Index(kind)]=slot;
        else {State candidate{};candidate.slots[Index(kind)]=slot;g_registry.storage<State>().push(actor,&candidate);}
        if(!Current(expected)){CancelExpected(expected);return false;}
        return true;
    } catch(...) {CancelExpected(expected);throw;}
}
}

bool Current(const Snapshot& value) {
    Owner();auto* world=MapWorld::instance_ptr();
    return ValidKind(value.kind)&&value.task&&Matches(value)&&AtSource(value)&&world&&world->Activities().Valid(value.task);
}
std::optional<Snapshot> Read(entt::entity actor,Kind kind) {
    Owner();const auto* state=Raw(actor);if(!state||state->removing||!ValidKind(kind))return {};
    const auto value=Value(actor,kind,state->slots[Index(kind)]);
    return Current(value)?std::optional<Snapshot>{value}:std::nullopt;
}
void Stop(entt::entity actor,Kind kind) {
    Mutable();const auto* state=Raw(actor);if(!state||state->removing||!ValidKind(kind))return;
    const auto value=Value(actor,kind,state->slots[Index(kind)]);if(value.task)CancelExpected(value);
}
void Stop(entt::entity actor) {
    Mutable();const auto* state=Raw(actor);if(!state||state->removing)return;
    const auto slots=state->slots;
    for(size_t index=0;index<slots.size();++index)if(slots[index].task)
        CancelExpected(Value(actor,static_cast<Kind>(index),slots[index]));
}
bool StartIdle(entt::entity actor) { return Start(actor,Kind::Idle); }
bool StartOre(entt::entity actor) { return Start(actor,Kind::Ore); }
bool StartCampfire(entt::entity actor) { return Start(actor,Kind::Campfire); }
}
