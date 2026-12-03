#include "../../core/stdafx.h"
#include "CharacterTimerService.hpp"
#include "../Registry.hpp"
#include "../components/spatial_components.hpp"
#include "../map/MapActivityRuntime.hpp"
#include "../map/SectorQueries.hpp"
#include <algorithm>
#include <limits>

namespace ecs::character_timers {
namespace {
// Constructed on the process initialization thread, before any worker can win
// a lazy initialization race. It owns no map or registry references at shutdown.
activity::Runtime tasks;
uint64_t nextSerial{1};
bool ValidKind(Kind kind) { return static_cast<unsigned>(kind)<3; }
size_t Index(Kind kind) { return static_cast<size_t>(kind); }
void Owner() { (void)tasks.Pulse(); }
void Mutable() { Owner(); map::queries::RequireMutable(); }
bool Alive(entt::entity actor) {
    return actor!=entt::null && g_registry.valid(actor) && !g_registry.all_of<SpatialRetiring>(actor);
}
State* Raw(entt::entity actor) { return g_registry.valid(actor)?g_registry.try_get<State>(actor):nullptr; }
Slot* Matching(const Snapshot& value) {
    auto* state=Raw(value.actor);
    if(!state||!ValidKind(value.kind))return nullptr;
    auto& slot=state->slots[Index(value.kind)];
    return slot.task==value.task&&slot.context==value.context&&slot.serial==value.serial?&slot:nullptr;
}
bool CancelExpected(const Snapshot& value) {
    if(!ValidKind(value.kind)||!value.task||!value.serial||
        value.serial>uint64_t(std::numeric_limits<int64_t>::max()))return false;
    const auto payload=tasks.Read(value.task);
    // The activity entity's finite version can wrap during constructor or
    // callback reentry. A raw handle must not cancel an unrelated successor.
    if(!payload||payload->owner!=value.actor||payload->kind!=static_cast<uint32_t>(value.kind)||
        payload->values[1]!=static_cast<int64_t>(entt::to_integral(value.context))||
        payload->values[2]!=static_cast<int64_t>(value.serial))return false;
    return tasks.Cancel(value.task);
}
int64_t AddDelay(int64_t now,int64_t delay) {
    delay=std::max<int64_t>(1,delay);
    return now>std::numeric_limits<int64_t>::max()-delay?std::numeric_limits<int64_t>::max():now+delay;
}
void Finish(activity::Handle task,const activity::Payload& payload) {
    const Snapshot value{payload.owner,static_cast<Kind>(payload.kind),task,static_cast<entt::entity>(payload.values[1]),static_cast<uint64_t>(payload.values[2])};
    if(auto* slot=Matching(value))*slot={};
}
void Removed(entt::registry&,entt::entity actor) {
    auto* state=Raw(actor);if(!state||state->closing)return;
    const auto slots=state->slots;state->closing=true;state->slots={};
    for(size_t i=0;i<slots.size();++i) {
        const auto& slot=slots[i];
        if(slot.task)CancelExpected({actor,static_cast<Kind>(i),slot.task,slot.context,slot.serial});
    }
}
void Connect() {
    static entt::scoped_connection connection{g_registry.on_destroy<State>().connect<&Removed>()};
}
int64_t Dispatch(activity::Handle task,const activity::Payload& payload) {
    const Snapshot value{payload.owner,static_cast<Kind>(payload.kind),task,static_cast<entt::entity>(payload.values[1]),static_cast<uint64_t>(payload.values[2])};
    if(!Current(value))return 0;
    auto* slot=Matching(value);if(!slot||!slot->armed||!slot->callback)return 0;
    const auto callback=slot->callback;slot->dispatching=true;
    struct EndDispatch {
        Snapshot value;
        ~EndDispatch() { if(auto* current=Matching(value))current->dispatching=false; }
    } guard{value};
    const auto delay=callback(value);
    slot=Matching(value);
    if(!Current(value)||!slot||!slot->armed||delay<=0)return 0;
    auto values=payload.values;values[0]=AddDelay(tasks.Pulse(),delay);
    tasks.SetValues(task,values);
    return delay;
}
}
int64_t Pulse() { return tasks.Pulse(); }
size_t Size() { return tasks.Size(); }
int64_t Deadline(int64_t delay) {
    const auto now=std::max<int64_t>(tasks.Pulse(),thecore_heart?thecore_pulse():0);
    return AddDelay(now,delay);
}
bool Current(const Snapshot& value) {
    Owner();if(!Latest(value))return false;
    const auto* state=Raw(value.actor);const auto* slot=Matching(value);
    return state&&!state->closing&&slot&&(slot->armed||slot->dispatching)&&tasks.Valid(value.task);
}
bool Latest(const Snapshot& value) {
    Owner();if(!ValidKind(value.kind)||!value.task||!Alive(value.actor))return false;
    const auto* generations=g_registry.try_get<Generations>(value.actor);
    return generations&&value.serial&&generations->latest[Index(value.kind)]==value.task&&
        generations->serials[Index(value.kind)]==value.serial;
}
std::optional<Snapshot> Read(entt::entity actor,Kind kind) {
    Owner();const auto* state=Raw(actor);
    if(!state||state->closing||!ValidKind(kind))return {};
    const auto& slot=state->slots[Index(kind)];
    const Snapshot value{actor,kind,slot.task,slot.context,slot.serial};
    return slot.armed&&Current(value)?std::optional{value}:std::nullopt;
}
bool Schedule(entt::entity actor,Kind kind,int64_t delay,Callback callback,entt::entity context) {
    Mutable();if(!ValidKind(kind)||!callback||!Alive(actor))return false;
    if(nextSerial>uint64_t(std::numeric_limits<int64_t>::max()))return false;
    if(const auto* state=Raw(actor);state&&(state->closing||state->slots[Index(kind)].armed))return false;
    Connect();activity::Payload payload;payload.owner=actor;payload.kind=static_cast<uint32_t>(kind);
    const auto serial=nextSerial++;
    payload.values[0]=Deadline(delay);
    payload.values[1]=static_cast<int64_t>(entt::to_integral(context));
    payload.values[2]=static_cast<int64_t>(serial);
    const auto task=tasks.Schedule(payload,payload.values[0],Dispatch,Finish);
    const Snapshot value{actor,kind,task,context,serial};
    try {
        if(auto* generations=g_registry.try_get<Generations>(actor)) {
            generations->latest[Index(kind)]=task;generations->serials[Index(kind)]=serial;
        }else {Generations candidate{};candidate.latest[Index(kind)]=task;candidate.serials[Index(kind)]=serial;g_registry.storage<Generations>().push(actor,&candidate);}
        if(!Latest(value)||!tasks.Valid(task)){CancelExpected(value);return false;}
        const Slot slot{task,callback,true,false,context,serial};
        if(auto* state=Raw(actor))state->slots[Index(kind)]=slot;
        else {State candidate{};candidate.slots[Index(kind)]=slot;g_registry.storage<State>().push(actor,&candidate);}
        if(!Current(value)){Finish(task,payload);CancelExpected(value);return false;}
        return true;
    }catch(...){Finish(task,payload);CancelExpected(value);throw;}
}
bool Consume(const Snapshot& value) {
    Mutable();if(!Current(value))return false;
    auto* slot=Matching(value);if(!slot||!slot->armed||!slot->dispatching)return false;
    slot->armed=false;return true;
}
bool Cancel(entt::entity actor,Kind kind) {
    Mutable();auto* state=Raw(actor);if(!state||state->closing||!ValidKind(kind))return false;
    auto& slot=state->slots[Index(kind)];if(!slot.armed)return false;
    const Snapshot value{actor,kind,slot.task,slot.context,slot.serial};
    slot={};return CancelExpected(value);
}
void CancelAll(entt::entity actor) {
    Mutable();auto* state=Raw(actor);if(!state||state->closing)return;
    const auto slots=state->slots;state->slots={};
    for(size_t i=0;i<slots.size();++i) {
        const auto& slot=slots[i];
        if(slot.task)CancelExpected({actor,static_cast<Kind>(i),slot.task,slot.context,slot.serial});
    }
}
void Update(int64_t pulse) {
    Mutable();tasks.Update(pulse,[](const activity::Payload& payload){return Alive(payload.owner);});
}
void Clear() { Mutable();tasks.Clear(); }
std::optional<int64_t> Remaining(const Snapshot& value) {
    if(!Current(value))return {};
    const auto payload=tasks.Read(value.task);
    return payload?std::optional{std::max<int64_t>(0,payload->values[0]-tasks.Pulse())}:std::nullopt;
}
}
