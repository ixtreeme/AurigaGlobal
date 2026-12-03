#include "../../core/stdafx.h"
#include "MapWaveService.hpp"
#ifdef ENABLE_EVENT_MANAGER
#include "MapWorld.hpp"
#include "../map/SectorQueries.hpp"
#include "../Registry.hpp"
#include "../CharacterAccessors.hpp"
#include "../components/spatial_components.hpp"
#include "../components/identity_components.hpp"
#include "../components/transform_components.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../systems/CombatSystem.hpp"
#include "../../entity/char_manager.h"
#include "../../core/config.h"
#include "../../core/utils.h"
#include <Core/Logging.hpp>
#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <stdexcept>
#include <utility>

namespace ecs::wave {
namespace {
struct Definition { uint8_t eventIndex; uint32_t vnum; const char* name; };
constexpr std::array definitions{Definition{TANAKA_EVENT,5000,"Tanaka"},Definition{GOLDEN_FROG_EVENT,124,"Golden Frogs"}};
Runtime* systemRuntime{};
uint64_t nextRuntime{};
State* Raw(entt::entity entity) { return g_registry.valid(entity)?g_registry.try_get<State>(entity):nullptr; }
const Definition* DefinitionOf(uint8_t index) {
    const auto found=std::find_if(definitions.begin(),definitions.end(),[index](const auto& value){return value.eventIndex==index;});
    return found==definitions.end()?nullptr:&*found;
}
bool SameEvent(const TEventManagerData& a,const TEventManagerData& b) {
    return a.eventID==b.eventID&&a.eventIndex==b.eventIndex&&a.startTime==b.startTime&&a.endTime==b.endTime&&
        a.empireFlag==b.empireFlag&&a.channelFlag==b.channelFlag&&a.eventStatus==b.eventStatus&&
        a.eventTypeOnlyStart==b.eventTypeOnlyStart&&std::equal(std::begin(a.value),std::end(a.value),std::begin(b.value));
}
bool SameActivation(const TEventManagerData& a,const TEventManagerData& b) {
    return a.eventID==b.eventID&&a.eventIndex==b.eventIndex&&a.startTime==b.startTime&&a.channelFlag==b.channelFlag&&a.empireFlag==b.empireFlag;
}
std::optional<TEventManagerData> Active(uint8_t index) {
    auto* manager=CHARACTER_MANAGER::instance_ptr();
    const auto* event=manager?manager->CheckEventIsActive(index,0):nullptr;
    return event?std::optional<TEventManagerData>{*event}:std::nullopt;
}
bool ActiveMap(map::MapHandle map,int32_t index) {
    auto* world=MapWorld::instance_ptr();
    return world&&map&&world->MapRuntime().Valid(map)&&!world->MapRuntime().IsDraining(map)&&world->MapRuntime().Find(index)==map;
}
map::MapHandle ActorMap(entt::entity actor) {
    auto* world=MapWorld::instance_ptr();
    if(!world||!g_registry.valid(actor))return {};
    return world->MapRuntime().ReadSector(world->MembershipOps().OwnerOf(actor)).map;
}
bool Relation(entt::entity actor,entt::entity controller,map::MapHandle map) {
    const auto* member=g_registry.valid(actor)?g_registry.try_get<Member>(actor):nullptr;
    return member&&member->controller==controller&&member->map==map;
}
void Detach(entt::entity actor,entt::entity controller,map::MapHandle map) {
    if(auto* state=Raw(controller);state&&state->data.map==map)state->members.erase(actor);
    if(Relation(actor,controller,map))g_registry.remove<Member>(actor);
}
bool AtSource(entt::entity actor,const Snapshot& value,bool allowUnplaced=false) {
    if(!ecs::IsCharacter(actor)||!g_registry.all_of<MapIndex,RaceState>(actor)||g_registry.all_of<SpatialRetiring>(actor)||
        ecs::PlayerRuntime::GetMapIndex(actor)!=value.mapIndex||ecs::PlayerRuntime::GetRaceNum(actor)!=value.mobVnum)return false;
    const auto map=ActorMap(actor);
    return map==value.map||(allowUnplaced&&!map);
}
void DiscardSpawn(entt::entity actor,const Snapshot& value) {
    if(!ecs::IsCharacter(actor))return;
    // A spawn callback may adopt the returned entity into another controller.
    if(const auto* member=g_registry.try_get<Member>(actor);member&&
        (member->controller!=value.entity||member->map!=value.map))return;
    if(!AtSource(actor,value,true))return;
    if(Relation(actor,value.entity,value.map))Detach(actor,value.entity,value.map);
    // Member removal is observable: the callback may transfer or adopt this actor.
    if(!AtSource(actor,value,true)||g_registry.all_of<Member>(actor))return;
    if(auto* manager=CHARACTER_MANAGER::instance_ptr())manager->DestroyCharacter(actor);
}
uint64_t PollDeadline(uint64_t pulse,bool next) {
    const uint64_t period=uint64_t(std::max(1,passes_per_sec));
    const uint64_t remaining=period-pulse%period;
    const uint64_t delay=next?remaining:remaining%period;
    return pulse>std::numeric_limits<uint64_t>::max()-delay?std::numeric_limits<uint64_t>::max():pulse+delay;
}
Runtime& System() { static Runtime runtime;systemRuntime=&runtime;return runtime; }
}

Runtime::Runtime():owner_(std::this_thread::get_id()) {
    Mutable();identity_=++nextRuntime;
    stateDestroy_=g_registry.on_destroy<State>().connect<&Runtime::OnStateDestroy>(*this);
}
Runtime::~Runtime() {
    shuttingDown_=true;
    try{Clear();}catch(const std::exception& e){LOG_ERROR("Map wave cleanup: {}",e.what());}catch(...){LOG_ERROR("Map wave cleanup failed");}
    if(systemRuntime==this)systemRuntime=nullptr;
}
void Runtime::Owner() const {
    if(std::this_thread::get_id()!=owner_)throw std::logic_error("map wave runtime accessed from non-owner thread");
    if(auto* world=MapWorld::instance_ptr())world->MapRuntime().RequireOwner();
}
void Runtime::Mutable() const { Owner();map::queries::RequireMutable(); }
entt::entity Runtime::Find(uint8_t index) const {
    Owner();const auto found=controllers_.find(index);if(found==controllers_.end())return entt::null;
    const auto* state=Raw(found->second);
    return state&&!state->closing&&state->runtime==identity_&&state->data.entity==found->second?found->second:entt::entity(entt::null);
}
bool Runtime::Current(const Snapshot& snapshot) const {
    Owner();
    const auto matches=[&] {
        const auto* state=Raw(snapshot.entity);
        return state&&!state->closing&&state->runtime==identity_&&state->data.entity==snapshot.entity&&
            state->data.revision==snapshot.revision&&state->data.map==snapshot.map&&state->data.mapIndex==snapshot.mapIndex&&
            state->data.mobVnum==snapshot.mobVnum&&SameEvent(state->data.event,snapshot.event)&&
            Find(snapshot.event.eventIndex)==snapshot.entity&&ActiveMap(snapshot.map,snapshot.mapIndex);
    };
    if(!matches())return false;
    const auto source=Active(snapshot.event.eventIndex);
    return source&&SameEvent(*source,snapshot.event)&&matches();
}
std::optional<Snapshot> Runtime::Read(entt::entity entity) const {
    Owner();const auto* state=Raw(entity);if(!state||state->data.entity!=entity)return {};
    auto snapshot=state->data;if(!Current(snapshot))return {};
    state=Raw(entity);if(!state)return {};
    snapshot=state->data;
    snapshot.members.assign(state->members.begin(),state->members.end());return snapshot;
}
void Runtime::Close(entt::entity controller) {
    auto* state=Raw(controller);if(!state||state->runtime!=identity_||state->closing)return;
    state->closing=true;const auto value=state->data;const auto members=std::exchange(state->members,{});
    const auto found=controllers_.find(value.event.eventIndex);
    if(found!=controllers_.end()&&found->second==controller)controllers_.erase(found);
    std::exception_ptr failure;
    for(const auto actor:members) {
        if(!Relation(actor,controller,value.map))continue;
        try {
            Detach(actor,controller,value.map);
            // Revalidate after on_destroy<Member>, never reuse a pre-callback decision.
            if(AtSource(actor,value,true)&&!g_registry.all_of<Member>(actor))
                if(auto* manager=CHARACTER_MANAGER::instance_ptr())manager->DestroyCharacter(actor);
        }
        catch(...){if(!failure)failure=std::current_exception();}
    }
    if(failure)std::rethrow_exception(failure);
}
void Runtime::OnStateDestroy(entt::registry&,entt::entity controller) {
    try{Close(controller);}catch(const std::exception& e){LOG_ERROR("Map wave retirement: {}",e.what());}catch(...){LOG_ERROR("Map wave retirement failed");}
}
void Runtime::Destroy(entt::entity controller) {
    Mutable();const auto* state=Raw(controller);if(!state||state->runtime!=identity_||state->closing)return;
    std::exception_ptr failure;try{Close(controller);}catch(...){failure=std::current_exception();}
    if(const auto* current=Raw(controller);current&&current->runtime==identity_)g_registry.destroy(controller);
    if(failure)std::rethrow_exception(failure);
}
void Runtime::Clear() {
    Mutable();if(clearing_)return;
    clearing_=true;struct Guard { bool& value;~Guard(){value=false;} } guard{clearing_};++epoch_;pulse_=0;
    const auto controllers=std::exchange(controllers_,{});std::exception_ptr failure;
    for(const auto& [index,entity]:controllers)try{Destroy(entity);}catch(...){if(!failure)failure=std::current_exception();}
    if(failure)std::rethrow_exception(failure);
}
entt::entity Runtime::Create(uint8_t index,const TEventManagerData& event,map::MapHandle map,uint64_t pulse) {
    const auto* definition=DefinitionOf(index);
    if(!definition||clearing_||shuttingDown_||Find(index)!=entt::null||!ActiveMap(map,1))return entt::null;
    const auto epoch=epoch_;
    const auto entity=g_registry.create();Snapshot data;data.entity=entity;data.map=map;data.event=event;
    data.revision=1;data.nextPollPulse=PollDeadline(pulse,false);data.mobVnum=definition->vnum;data.name=definition->name;
    State initial;initial.data=data;initial.runtime=identity_;
    const auto discard=[&] {
        if(!g_registry.valid(entity))return;
        if(const auto* state=Raw(entity);state&&state->runtime==identity_&&!state->closing)Destroy(entity);
        else g_registry.destroy(entity); // the full, unpublished candidate generation is still ours
    };
    try {
        g_registry.storage<State>().push(entity,&initial);
        const auto active=Active(index);const auto* state=Raw(entity);
        if(epoch!=epoch_||!state||state->runtime!=identity_||state->closing||state->data.entity!=entity||state->data.map!=map||
            !SameEvent(state->data.event,event)||state->data.mobVnum!=definition->vnum||state->data.name!=definition->name||
            !state->members.empty()||state->data.hadWave||state->data.nextRetryTime||state->data.revision!=1||
            state->data.nextPollPulse!=data.nextPollPulse||
            Find(index)!=entt::null||!active||!SameEvent(*active,event)||!ActiveMap(map,1)) {discard();return entt::null;}
        controllers_.emplace(index,entity);
        if(!Current(data)){discard();return entt::null;}
        return entity;
    } catch(...) {discard();throw;}
}
void Runtime::Spawn(const Snapshot& value) {
    if(!Current(value))return;
    const auto* geometry=MapWorld::instance().MapRuntime().GeometryOf(value.map);
    if(!geometry)return;
    const auto baseX=geometry->baseX,baseY=geometry->baseY;
    const auto count=value.event.value[0]?std::clamp<uint32_t>(value.event.value[0],1,1000):300;
    int spawned{};
    for(int tx=81;tx<=450&&spawned<int(count);tx+=20) {
        for(int ty=66;ty<=450&&spawned<int(count);ty+=20) {
            if(tx>=249&&tx<=298&&ty>=233&&ty<=278)continue;
            if(!Current(value))return;
            const int64_t x=int64_t(baseX)+tx*100,y=int64_t(baseY)+ty*100;
            if(!std::in_range<int32_t>(x)||!std::in_range<int32_t>(y))continue;
            const auto actor=CHARACTER_MANAGER::instance().SpawnMobEntity(value.mobVnum,value.mapIndex,int32_t(x),int32_t(y),0,true,-1,true);
            if(!Current(value)){DiscardSpawn(actor,value);return;}
            if(!ecs::IsCharacter(actor))continue;
            if(!AtSource(actor,value)||g_registry.all_of<Member>(actor)){DiscardSpawn(actor,value);continue;}
            const Member relation{value.entity,value.map};
            try{g_registry.storage<Member>().push(actor,&relation);}catch(...){DiscardSpawn(actor,value);throw;}
            if(!Current(value)||!Relation(actor,value.entity,value.map)||!AtSource(actor,value)) {DiscardSpawn(actor,value);if(!Current(value))return;continue;}
            Raw(value.entity)->members.insert(actor);++spawned;
        }
    }
    if(!Current(value))return;
    if(spawned) {
        Raw(value.entity)->data.hadWave=true;Raw(value.entity)->data.nextRetryTime=0;
        const auto notice="[Event] "+std::to_string(spawned)+" "+value.name+" have been spawned!";
        SendNoticeMap(notice.c_str(),value.mapIndex,true);
        if(!Current(value))return;
        SendNoticeMap("No new spawns will occur until you kill the last one!",value.mapIndex,true);
        if(!Current(value))return;
        BroadcastNotice("!! EVENT STARTED!! ENTER:MAP1-->URIEL!!",true);
    } else {
        const auto now=int64_t(get_global_time());
        Raw(value.entity)->data.nextRetryTime=now>std::numeric_limits<int64_t>::max()-5?std::numeric_limits<int64_t>::max():now+5;
    }
}
void Runtime::UpdateOne(uint8_t index,uint64_t pulse) {
    const auto epoch=epoch_;const auto active=Active(index);if(epoch!=epoch_)return;
    auto controller=Find(index);auto* world=MapWorld::instance_ptr();
    const auto map=world?world->MapRuntime().Find(1):map::MapHandle{};
    if(!active||!ActiveMap(map,1)) {if(controller!=entt::null)Destroy(controller);return;}
    if(controller!=entt::null) {
        const auto* state=Raw(controller);
        if(state->data.map!=map||!SameActivation(state->data.event,*active)) {
            Destroy(controller);
            if(epoch!=epoch_)return; // Explicit Clear from a destruction callback wins.
            controller=entt::null;
        }
    }
    if(epoch!=epoch_)return;
    if(controller==entt::null)controller=Create(index,*active,map,pulse);
    if(controller==entt::null)return;
    auto* state=Raw(controller);
    if(!SameEvent(state->data.event,*active)) {state->data.event=*active;++state->data.revision;}
    const auto snapshot=Read(controller);if(!snapshot)return;
    if(pulse<snapshot->nextPollPulse)return;
    // The owner loop can batch heartbeat pulses. Dispatch a missed boundary
    // once, then skip directly to the next aligned deadline without catch-up.
    Raw(controller)->data.nextPollPulse=PollDeadline(pulse,true);
    if(snapshot->nextRetryTime&&int64_t(get_global_time())<snapshot->nextRetryTime)return;
    const auto before=snapshot->members.size();
    for(const auto actor:snapshot->members) {
        if(!Current(*snapshot))return;
        const bool alive=Relation(actor,controller,map)&&AtSource(actor,*snapshot)&&!CombatSystem::IsDead(actor);
        if(!Current(*snapshot))return;
        if(!alive)Detach(actor,controller,map);
    }
    if(!Current(*snapshot))return;
    if(snapshot->hadWave&&before&&Raw(controller)->members.empty()) {
        SendNoticeMap("[Event] Event map clear!",1,true);
        if(!Current(*snapshot))return;
    }
    if(Raw(controller)->members.empty())Spawn(*snapshot);
}
void Runtime::Update(int pulse) {
    Mutable();if(updating_||clearing_||shuttingDown_)return;
    updating_=true;struct Guard {bool& value;~Guard(){value=false;}}guard{updating_};const auto epoch=epoch_;
    const uint64_t elapsed=uint32_t(uint32_t(pulse)-uint32_t(pulse_));
    pulse_=pulse_>std::numeric_limits<uint64_t>::max()-elapsed?std::numeric_limits<uint64_t>::max():pulse_+elapsed;
    const auto now=pulse_;
    for(const auto& definition:definitions){if(epoch!=epoch_)break;UpdateOne(definition.eventIndex,now);}
}
void NotifyDeath(entt::entity actor) {
    if(auto* world=MapWorld::instance_ptr())world->MapRuntime().RequireOwner();
    map::queries::RequireMutable();
    const auto* member=g_registry.valid(actor)?g_registry.try_get<Member>(actor):nullptr;if(!member)return;
    const auto relation=*member;auto* state=Raw(relation.controller);
    if(state&&!state->closing&&state->data.entity==relation.controller&&state->data.map==relation.map)state->members.erase(actor);
    if(Relation(actor,relation.controller,relation.map))g_registry.remove<Member>(actor);
}
void Runtime::NotifyDeath(entt::entity actor) {Mutable();wave::NotifyDeath(actor);}
void Update(int pulse) {
    if(auto* world=MapWorld::instance_ptr())world->MapRuntime().RequireOwner();
    map::queries::RequireMutable();System().Update(pulse);
}
void Clear() {if(systemRuntime)systemRuntime->Clear();}
}
#endif // ENABLE_EVENT_MANAGER
