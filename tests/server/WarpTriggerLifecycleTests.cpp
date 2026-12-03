#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/WarpTriggerService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/CharacterAccessors.hpp"
#include "../../SRC/Server/GameServer/ecs/EventDispatcher.hpp"
#include "../../SRC/Server/GameServer/ecs/events.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/components/movement_components.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerItemActions.hpp"
#include <Core/Logging.hpp>
#include <algorithm>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>

// Real portal service, activity queue, map generations and sector membership.
// Only the player admission/movement and dispatcher subscribers are controlled.
entt::registry g_registry;
entt::dispatcher g_dispatcher;
int passes_per_sec=25;
int test_server=0;
LPHEART thecore_heart=nullptr;
int64_t thecore_pulse(){std::abort();}
namespace {
using State=ecs::warp_trigger::State;
using Snapshot=ecs::warp_trigger::Snapshot;
int checks{},hackChecks{},itemChecks{};
struct Admission {bool hack{},items{true};};
struct Action {entt::entity actor;int32_t map{},x{},y{};bool local{};};
std::vector<Action> actions;
std::vector<entt::entity> stops;
std::vector<ecs::EvWarpBegin> begins;
std::function<void(entt::entity)> onHack,onItems,onWarp,onShow,onStop;
std::function<void(const ecs::EvWarpBegin&)> onBegin;
void Check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
[[noreturn]] void Unexpected(){throw std::runtime_error("unexpected portal external service");}
void Live(entt::entity actor){Check(ecs::IsCharacter(actor),"portal accessed a retired/non-character actor");}
int64_t Pulse(){return ecs::MapWorld::instance().Activities().Pulse();}
void Advance(int64_t delta){ecs::UpdateMapActivities(Pulse()+delta);}
int Delay(){return std::max(1,passes_per_sec/2);}
size_t StateCount(){const auto view=g_registry.view<State>();return size_t(std::distance(view.begin(),view.end()));}
ecs::map::MapHandle Publish(int index){
    const int baseX=index==1?0:12800,baseY=index==1?0:25600;
    ecs::map::SectorBinding binding{ecs::map::SectorPackageAt(baseX,baseY),nullptr};
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    if(!maps.Metadata().Region(index))Check(maps.Metadata().Define({index,"portal_fixture_"+std::to_string(index),{baseX,baseY,6400,6400,50}}),"portal metadata fixture failed");
    return maps.Publish(index,index,{baseX,baseY,6400,6400,50},std::span(&binding,1));
}
void Place(entt::entity actor,int map,int x,int y){
    auto& membership=ecs::MapWorld::instance().MembershipOps();
    if(const auto previous=membership.OwnerOf(actor))membership.Remove(previous,actor);
    g_registry.get<ecs::MapIndex>(actor).value=map;g_registry.get<ecs::Position>(actor)={x,y,0};
    const auto sector=membership.At(map,x,y);
    Check(bool(sector)&&membership.Insert(sector,actor),"portal fixture membership placement failed");
}
entt::entity Actor(int map,int x,int y,uint8_t type,uint8_t empire=1,bool placed=true,bool character=true){
    const auto actor=g_registry.create();if(character)g_registry.emplace<ecs::TagCharacter>(actor);
    g_registry.emplace<ecs::CharacterType>(actor,type);g_registry.emplace<ecs::MapIndex>(actor,map);
    g_registry.emplace<ecs::SpatialKindTag>(actor,ecs::SpatialKind::Character);
    g_registry.emplace<ecs::Position>(actor,x,y,0);g_registry.emplace<ecs::EmpireComponent>(actor,empire);
    g_registry.emplace<ecs::PlayerName>(actor,"portal 100 200");g_registry.emplace<ecs::RaceState>(actor,1000u,0u);
    g_registry.emplace<ecs::WarpPosition>(actor,77,88,1);g_registry.emplace<Admission>(actor);
    if(type==CHAR_TYPE_PC)g_registry.emplace<ecs::TagPC>(actor);
    if(placed)Place(actor,map,x,y);return actor;
}
struct Fixture {
    ecs::MapWorld world;
    struct BeginObserver {void Run(const ecs::EvWarpBegin& event){begins.push_back(event);if(onBegin){auto callback=onBegin;callback(event);}}} observer;
    entt::scoped_connection beginConnection;
    Fixture(){Check(bool(Publish(1))&&bool(Publish(2)),"portal maps failed");beginConnection=g_dispatcher.sink<ecs::EvWarpBegin>().connect<&BeginObserver::Run>(observer);}
    ~Fixture(){Reset();}
    void Reset(){onHack={};onItems={};onWarp={};onShow={};onStop={};onBegin={};world.Activities().Clear();g_registry.clear();actions.clear();stops.clear();begins.clear();hackChecks=itemChecks=0;}
    entt::entity Portal(bool local=false,int map=1,bool placed=true){const int bx=map==1?0:12800,by=map==1?0:25600;return Actor(map,bx+1000,by+1000,local?CHAR_TYPE_GOTO:CHAR_TYPE_WARP,1,placed);}
    entt::entity PC(int map=1,int dx=0,int dy=0,uint8_t empire=1){const int bx=map==1?0:12800,by=map==1?0:25600;return Actor(map,bx+1000+dx,by+1000+dy,CHAR_TYPE_PC,empire);}
};
void CadenceDuplicateAndRestart(Fixture& f){
    f.Reset();const auto portal=f.Portal(),pc=f.PC();
    Check(ecs::warp_trigger::Start(portal),"valid warp portal did not start");const auto original=ecs::warp_trigger::Read(portal);
    Check(original&&original->actor==portal&&original->source==f.world.MapRuntime().Find(1)&&original->task,
        "portal state did not capture its exact actor/map/activity identity");
    ecs::warp_trigger::Start(portal);
    Check(f.world.Activities().Size()==1&&ecs::warp_trigger::Read(portal)->task==original->task,"duplicate start replaced or duplicated a live timer");
    Advance(Delay()-1);Check(actions.empty()&&begins.empty(),"portal dispatched before its half-second deadline");Advance(1);
    Check(actions.size()==1&&actions[0].actor==pc&&actions[0].x==10000&&actions[0].y==20000&&!actions[0].local,
        "absolute warp parsing or recipient changed");
    Check(begins.size()==1&&begins[0].entity==portal&&begins[0].mapIndex==1&&begins[0].x==77&&begins[0].y==88,
        "EvWarpBegin lost its original portal context");
    Advance(1000);Check(actions.size()==2&&begins.size()==2,"late portal update caught up missed polls or stopped repeating");
    ecs::UpdateMapActivities(Pulse());Advance(Delay()-1);Check(actions.size()==2,"portal repeated before its late-update-relative deadline");Advance(1);
    Check(actions.size()==3,"portal lost its next independent poll");
    ecs::warp_trigger::Stop(portal);ecs::warp_trigger::Stop(portal);
    Check(!ecs::warp_trigger::Read(portal)&&f.world.Activities().Size()==0&&!f.world.Activities().Valid(original->task),"stop leaked its original activity/state");
    Check(ecs::warp_trigger::Start(portal)&&ecs::warp_trigger::Read(portal)->task!=original->task,"restart reused the cancelled activity generation");
}
void PendingPlacementAndGoto(Fixture& f){
    f.Reset();const auto pending=f.Portal(false,1,false);const auto pc=f.PC();
    Check(ecs::warp_trigger::Start(pending),"prototype-time unplaced portal could not queue its initial poll");
    Place(pending,1,1000,1000);Advance(Delay());Check(actions.size()==1&&actions[0].actor==pc,"portal was not activated after normal Show placement");
    f.Reset();const auto absent=f.Portal(false,1,false);Check(ecs::warp_trigger::Start(absent),"pending portal setup failed");Advance(Delay());
    Check(actions.empty()&&!ecs::warp_trigger::Read(absent)&&f.world.Activities().Size()==0,"unplaced portal did not finish its original task");
    f.Reset();const auto local=f.Portal(true,2),visitor=f.PC(2);
    g_registry.get<ecs::PlayerName>(local).value="local 10 20";
    Check(ecs::warp_trigger::Start(local),"goto portal did not start");Advance(Delay());
    Check(actions.size()==1&&actions[0].actor==visitor&&actions[0].local&&actions[0].map==2&&actions[0].x==13800&&actions[0].y==27600,
        "goto did not add the source map's base coordinates");
    Check(stops==std::vector<entt::entity>{visitor}&&g_registry.get<ecs::Position>(visitor).x==13800,
        "goto did not stop the original actor after successful Show");
}
void RecipientAdmission(Fixture& f){
    f.Reset();const auto portal=f.Portal();const auto accepted=f.PC();const auto neutral=f.PC(1,100,0,0);
    f.PC(1,600,0);f.PC(1,0,0,2);Actor(1,1000,1000,CHAR_TYPE_NPC);
    Actor(1,1000,1000,CHAR_TYPE_PC,1,true,false);
    const auto hacker=f.PC(1,20,0),busy=f.PC(1,30,0);g_registry.get<Admission>(hacker).hack=true;g_registry.get<Admission>(busy).items=false;
    f.PC(2);Check(ecs::warp_trigger::Start(portal),"admission portal setup failed");Advance(Delay());
    std::set<entt::entity> visited;for(const auto& move:actions)visited.insert(move.actor);
    Check(visited==std::set<entt::entity>{accepted,neutral},"portal admitted wrong PC/range/empire/hack/item/map recipients");
    Check(itemChecks==3&&hackChecks==4,"portal changed admission leaf ordering or invoked checks for ineligible actors");
    f.Reset();const auto all=f.Portal();g_registry.get<ecs::EmpireComponent>(all).value=0;const auto foreign=f.PC(1,0,0,3);
    ecs::warp_trigger::Start(all);Advance(Delay());Check(actions.size()==1&&actions[0].actor==foreign,"neutral portal rejected a different empire");
}
void InvalidInputsAndBounds(Fixture& f){
    for(const char* name:{"portal","portal 1","portal one 2","portal 1.5 2","portal +-1 2","portal ++1 2","portal 21474837 1","portal -21474837 1","portal 999999999999999999999999999 2"}){
        f.Reset();const auto portal=f.Portal();f.PC();g_registry.get<ecs::PlayerName>(portal).value=name;
        ecs::warp_trigger::Start(portal);Advance(Delay());Check(actions.empty(),"malformed/overflow portal name issued movement");
    }
    f.Reset();const auto portal=f.Portal();f.PC();g_registry.get<ecs::PlayerName>(portal).value="edge 21474836 -3";
    ecs::warp_trigger::Start(portal);Advance(Delay());Check(actions.size()==1&&actions[0].x==2147483600&&actions[0].y==-300,
        "valid signed coordinate limit was rejected or overflowed");
    f.Reset();const auto local=f.Portal(true,2);f.PC(2);g_registry.get<ecs::PlayerName>(local).value="edge 21474836 1";
    ecs::warp_trigger::Start(local);Advance(Delay());Check(actions.empty(),"goto map-base addition overflow issued movement");
    f.Reset();const auto pc=f.PC();Check(!ecs::warp_trigger::Start(pc)&&!ecs::warp_trigger::Start(entt::null),"nonportal or invalid owner acquired a trigger");
}
void EntityAndMapGenerations(Fixture& f){
    f.Reset();const auto old=f.Portal();f.PC();ecs::warp_trigger::Start(old);const auto task=ecs::warp_trigger::Read(old)->task;
    g_registry.destroy(old);const auto fresh=f.Portal();Check(fresh!=old,"portal fixture failed to recycle owner generation");Advance(Delay());
    Check(actions.empty()&&!g_registry.all_of<State>(fresh)&&!f.world.Activities().Valid(task),"old task adopted a recycled portal entity");
    f.Reset();const auto portal=f.Portal();ecs::warp_trigger::Start(portal);const auto snapshot=*ecs::warp_trigger::Read(portal);auto& maps=f.world.MapRuntime();
    Check(maps.BeginDrain(snapshot.source),"portal drain failed");Advance(Delay());
    Check(!ecs::warp_trigger::Current(snapshot)&&!ecs::warp_trigger::Read(portal)&&actions.empty(),"draining map continued its portal activity");
    Check(maps.Retire(snapshot.source),"portal map retirement failed");const auto replacement=Publish(1);const auto visitor=f.PC();
    Advance(Delay());Check(replacement!=snapshot.source&&actions.empty()&&!ecs::warp_trigger::Read(portal),
        "old task rebound automatically to a same-index map successor");
    Place(portal,1,1000,1000);Check(ecs::warp_trigger::Start(portal),"explicitly placed portal could not bind a new map generation");Advance(Delay());
    Check(actions.size()==1&&actions[0].actor==visitor,"new map generation did not receive its own portal poll");
}
void DispatcherCancellation(Fixture& f){
    f.Reset();const auto portal=f.Portal();f.PC();f.PC(1,10,0);ecs::warp_trigger::Start(portal);
    onBegin=[&](const ecs::EvWarpBegin& event){Check(event.entity==portal,"dispatcher source changed");ecs::warp_trigger::Stop(portal);};Advance(Delay());
    Check(actions.empty()&&f.world.Activities().Size()==0,"EvWarpBegin cancellation continued recipient fanout");
    f.Reset();const auto source=f.Portal();f.PC();ecs::warp_trigger::Start(source);const auto old=*ecs::warp_trigger::Read(source);
    ecs::activity::Handle successor;
    onBegin=[&](const ecs::EvWarpBegin&){onBegin={};ecs::warp_trigger::Stop(source);Check(ecs::warp_trigger::Start(source),"dispatcher restart failed");successor=ecs::warp_trigger::Read(source)->task;};
    Advance(Delay());Check(actions.empty()&&successor&&successor!=old.task&&f.world.Activities().Valid(successor),"old dispatcher continuation erased its restarted task");
    Advance(Delay());Check(actions.size()==1,"restarted portal did not dispatch independently");
}
void AdmissionCallbackRetirement(Fixture& f){
    for(bool items:{false,true})for(int action=0;action<6;++action){
        f.Reset();const auto portal=f.Portal(),pc=f.PC();ecs::warp_trigger::Start(portal);
        auto callback=[&](entt::entity recipient){
            Check(recipient==pc,"admission callback selected wrong recipient");
            if(action==0)g_registry.destroy(pc);
            if(action==1)ecs::warp_trigger::Stop(portal);
            if(action==2)Place(portal,2,13800,26600);
            if(action==3)Place(pc,2,13800,26600);
            if(action==4)g_registry.destroy(portal);
            if(action==5)Check(f.world.MapRuntime().BeginDrain(f.world.MapRuntime().Find(1)),"admission callback map drain failed");
        };
        if(items)onItems=callback;else onHack=callback;
        Advance(Delay());Check(actions.empty(),"admission callback retirement/transfer continued with a stale source or recipient");
        if(action==5){f.Reset();const auto map=f.world.MapRuntime().Find(1);Check(f.world.MapRuntime().Retire(map)&&bool(Publish(1)),"admission callback fixture map replacement failed");}
    }
}
void MovementCallbackRetirement(Fixture& f){
    // The first movement has already happened; a leaf callback may close or
    // transfer the source and must prevent the rest of the captured fanout.
    for(bool local:{false,true})for(int action=0;action<4;++action){
        f.Reset();const auto portal=f.Portal(local);f.PC();f.PC(1,10,0);ecs::warp_trigger::Start(portal);
        if(local)g_registry.get<ecs::PlayerName>(portal).value="goto 15 15";
        auto callback=[&](entt::entity){
            if(action==0)ecs::warp_trigger::Stop(portal);
            if(action==1)g_registry.destroy(portal);
            if(action==2)Place(portal,2,13800,26600);
            if(action==3)Check(f.world.MapRuntime().BeginDrain(f.world.MapRuntime().Find(1)),"movement callback map drain failed");
        };
        if(local)onShow=callback;else onWarp=callback;Advance(Delay());
        Check(actions.size()==1&&f.world.Activities().Size()==0,"movement callback stop/teardown/transfer continued portal fanout");
        if(local)Check(stops.empty(),"goto continuation stopped an actor after source cancellation");
        if(action==3){f.Reset();const auto map=f.world.MapRuntime().Find(1);Check(f.world.MapRuntime().Retire(map)&&bool(Publish(1)),"movement callback fixture map replacement failed");}
    }
    for(bool local:{false,true})for(bool transfer:{false,true}){
        f.Reset();const auto portal=f.Portal(local),pc=f.PC();g_registry.get<ecs::PlayerName>(portal).value="goto 15 15";ecs::warp_trigger::Start(portal);
        auto callback=[&](entt::entity actor){if(transfer)Place(actor,2,13800,26600);else g_registry.destroy(actor);};
        if(local)onShow=callback;else onWarp=callback;Advance(Delay());
        Check(actions.size()==1&&actions[0].actor==pc&&stops.empty(),"movement leaf destroyed/transferred recipient but stale continuation still ran");
    }
    f.Reset();const auto portal=f.Portal(true);f.PC();g_registry.get<ecs::PlayerName>(portal).value="goto 15 15";ecs::warp_trigger::Start(portal);
    onShow=[](entt::entity actor){g_registry.emplace<ecs::MovementDestination>(actor,1600,1700);};Advance(Delay());
    Check(actions.size()==1&&stops.empty(),"goto overwrote a successor movement started during Show");
}
void SameMapConfigurationChangesRefreshNextPoll(Fixture& f){
    // Admission and movement leaves may synchronously edit a gate. The stale
    // fanout must stop, while its same activity captures the new plan next time.
    for(int leaf=0;leaf<4;++leaf)for(int field=0;field<4;++field){
        f.Reset();const bool initiallyLocal=leaf==3;
        const auto portal=f.Portal(initiallyLocal);f.PC();f.PC(1,10,0);
        g_registry.get<ecs::PlayerName>(portal).value="portal 10 10";
        Check(ecs::warp_trigger::Start(portal),"configuration refresh setup failed");const auto original=*ecs::warp_trigger::Read(portal);
        bool edited{};
        auto change=[&](entt::entity){
            if(edited)return;edited=true;
            if(field==0)g_registry.get<ecs::PlayerName>(portal).value="portal 12 12";
            if(field==1)Place(portal,1,1100,1000);
            if(field==2)g_registry.get<ecs::EmpireComponent>(portal).value=0;
            if(field==3)g_registry.get<ecs::CharacterType>(portal).value=initiallyLocal?CHAR_TYPE_WARP:CHAR_TYPE_GOTO;
        };
        if(leaf==0)onHack=change;if(leaf==1)onItems=change;if(leaf==2)onWarp=change;if(leaf==3)onShow=change;
        Advance(Delay());const size_t firstCount=leaf<2?0:1;
        Check(edited&&actions.size()==firstCount,"changed gate continued dispatching its stale plan");
        Check(ecs::warp_trigger::Current(original)&&f.world.Activities().Size()==1&&ecs::warp_trigger::Read(portal)->task==original.task,
            "same-map configuration change permanently retired or replaced its activity");
        onHack={};onItems={};onWarp={};onShow={};
        Advance(Delay()-1);Check(actions.size()==firstCount,"configuration refresh replayed early");Advance(1);
        Check(actions.size()==firstCount+2,"next poll failed to rebuild and execute the changed gate plan");
        const bool expectedLocal=field==3?!initiallyLocal:initiallyLocal;
        for(size_t i=firstCount;i<actions.size();++i)
            Check(actions[i].x==(field==0?1200:1000)&&actions[i].y==(field==0?1200:1000)&&actions[i].local==expectedLocal,
                "next poll used a stale destination or gate type");
    }
}
void GotoPreservesNewerDestinationFreeCommands(Fixture& f){
    for(int change=0;change<4;++change){
        f.Reset();const auto portal=f.Portal(true),pc=f.PC();g_registry.get<ecs::PlayerName>(portal).value="goto 10 10";
        g_registry.emplace<ecs::MovementState>(pc).commandRevision=41;
        ecs::warp_trigger::Start(portal);
        onShow=[&](entt::entity actor){
            auto& movement=g_registry.get<ecs::MovementState>(actor);
            Check(movement.commandRevision==42&&!movement.moveStartTime&&!movement.moveDuration&&movement.moveSpeed==0.0f,
                "Show seam did not model the production destination-clear command");
            if(change==0)++movement.commandRevision; // StopForAttack or an equal-target command.
            if(change==1)movement.moveStartTime=77; // SyncTimingWrite can update timing without a revision.
            if(change==2)movement.moveDuration=88;
            if(change==3)movement.moveSpeed=99.0f;
            Check(!g_registry.all_of<ecs::MovementDestination>(actor),"successor-command fixture unexpectedly has a destination");
        };
        Advance(Delay());Check(actions.size()==1&&actions[0].actor==pc&&stops.empty(),
            "outer goto Stop overwrote a newer destination-free command or timing write");
        const auto& movement=g_registry.get<ecs::MovementState>(pc);
        Check((change!=0||movement.commandRevision==43)&&(change!=1||movement.moveStartTime==77)&&
            (change!=2||movement.moveDuration==88)&&(change!=3||movement.moveSpeed==99.0f),"newer movement state was changed by goto continuation");
    }
}
void ConstructorAndFinishReentry(Fixture& f){
    f.Reset();const auto portal=f.Portal();f.PC();bool once{};ecs::activity::Handle successor;
    struct Construct {
        bool& once;ecs::activity::Handle& successor;
        void Run(entt::registry&,entt::entity actor){if(once)return;once=true;ecs::warp_trigger::Stop(actor);Check(ecs::warp_trigger::Start(actor),"constructor callback restart failed");successor=ecs::warp_trigger::Read(actor)->task;}
    } construct{once,successor};
    {entt::scoped_connection connection=g_registry.on_construct<State>().connect<&Construct::Run>(construct);ecs::warp_trigger::Start(portal);}
    Check(once&&successor&&f.world.Activities().Size()==1&&ecs::warp_trigger::Read(portal)->task==successor,
        "outer construction overwrote or cancelled a callback-created successor");Advance(Delay());Check(actions.size()==1,"constructor successor did not run");
    f.Reset();const auto old=f.Portal();f.PC();ecs::warp_trigger::Start(old);const auto oldTask=ecs::warp_trigger::Read(old)->task;
    entt::entity next=entt::null;
    struct Finish {
        Fixture& fixture;entt::entity& next;
        void Run(entt::registry&,entt::entity){if(next!=entt::null)return;next=fixture.Portal();Check(ecs::warp_trigger::Start(next),"finish callback could not create successor actor task");}
    } finish{f,next};
    {entt::scoped_connection connection=g_registry.on_destroy<State>().connect<&Finish::Run>(finish);f.world.Activities().Cancel(oldTask);}
    Check(next!=entt::null&&next!=old&&ecs::warp_trigger::Read(next)&&f.world.Activities().Size()==1,
        "old task finish removed a callback-created successor");Advance(Delay());Check(actions.size()==1,"finish successor did not run independently");
}
void AccessGuards(Fixture& f){
    f.Reset();const auto portal=f.Portal();
    {ecs::map::queries::ReadScope scope;bool rejected{};try{ecs::warp_trigger::Start(portal);}catch(const std::logic_error&){rejected=true;}
        Check(rejected&&f.world.Activities().Size()==0,"read-only traversal started a portal activity");}
    Check(std::async(std::launch::async,[&]{try{ecs::warp_trigger::Start(portal);}catch(const std::logic_error&){return true;}return false;}).get(),"worker started a live portal trigger");
    Check(ecs::warp_trigger::Start(portal),"access fixture portal start failed");const auto snapshot=*ecs::warp_trigger::Read(portal);
    {ecs::map::queries::ReadScope scope;bool rejected{};try{ecs::warp_trigger::Stop(portal);}catch(const std::logic_error&){rejected=true;}
        Check(rejected&&ecs::warp_trigger::Current(snapshot),"read-only traversal stopped a portal activity");}
    Check(std::async(std::launch::async,[&]{try{ecs::warp_trigger::Read(portal);}catch(const std::logic_error&){return true;}return false;}).get(),"worker read live portal state");
    Check(std::async(std::launch::async,[&]{try{ecs::warp_trigger::Current(snapshot);}catch(const std::logic_error&){return true;}return false;}).get(),"worker validated live portal state");
    Check(std::async(std::launch::async,[&]{try{ecs::warp_trigger::Stop(portal);}catch(const std::logic_error&){return true;}return false;}).get(),"worker stopped live portal state");
    Check(ecs::warp_trigger::Current(snapshot),"rejected worker calls changed the owner portal state");
}
}
namespace ecs {MapWorld::MapWorld()=default;MapWorld::~MapWorld()=default;}
namespace ecs::PlayerRuntime {
bool IsPC(entt::entity actor){return ecs::IsCharacter(actor)&&g_registry.all_of<ecs::TagPC>(actor);}
bool IsWarp(entt::entity actor){const auto* type=g_registry.valid(actor)?g_registry.try_get<ecs::CharacterType>(actor):nullptr;return type&&type->value==CHAR_TYPE_WARP;}
bool IsGoto(entt::entity actor){const auto* type=g_registry.valid(actor)?g_registry.try_get<ecs::CharacterType>(actor):nullptr;return type&&type->value==CHAR_TYPE_GOTO;}
bool IsValid(entt::entity actor){return ecs::IsCharacter(actor);}
uint8_t GetEmpire(entt::entity actor){Live(actor);const auto* value=g_registry.try_get<ecs::EmpireComponent>(actor);return value?value->value:0;}
int32_t GetMapIndex(entt::entity actor){Live(actor);const auto* value=g_registry.try_get<ecs::MapIndex>(actor);return value?value->value:0;}
int32_t GetX(entt::entity actor){Live(actor);return g_registry.get<ecs::Position>(actor).x;}
int32_t GetY(entt::entity actor){Live(actor);return g_registry.get<ecs::Position>(actor).y;}
uint32_t GetRaceNum(entt::entity actor){Live(actor);return g_registry.get<ecs::RaceState>(actor).baseRace;}
std::string_view GetName(entt::entity actor){Live(actor);return g_registry.get<ecs::PlayerName>(actor).value;}
bool IsHack(entt::entity actor,bool,bool){Live(actor);++hackChecks;const auto* state=g_registry.try_get<Admission>(actor);const bool value=state&&state->hack;if(onHack){auto callback=onHack;callback(actor);}return value;}
}
namespace PlayerItemActions {
bool CanHandleItems(entt::entity actor,bool refine,bool observer){Live(actor);Check(!refine&&observer,"portal changed item-admission flags");++itemChecks;const bool value=g_registry.get<Admission>(actor).items;if(onItems){auto callback=onItems;callback(actor);}return value;}
}
namespace ecs::MovementSystem {
ecs::WarpPosition GetWarpLocation(entt::entity actor){Live(actor);return g_registry.get<ecs::WarpPosition>(actor);}
bool WarpSet(entt::entity actor,int32_t x,int32_t y,int32_t map){Live(actor);actions.push_back({actor,map,x,y,false});if(onWarp){auto callback=onWarp;callback(actor);}return true;}
bool Show(entt::entity actor,int32_t map,int32_t x,int32_t y,int32_t z,bool motion){Live(actor);Check(z==INT_MAX&&!motion,"goto changed default Show flags");actions.push_back({actor,map,x,y,true});
    auto& world=ecs::MapWorld::instance();const auto target=world.MapRuntime().Locate(map,x,y);if(target){Place(actor,map,x,y);}
    auto& movement=g_registry.get_or_emplace<ecs::MovementState>(actor);++movement.commandRevision;movement.moveStartTime=movement.moveDuration=0;movement.moveSpeed=0.0f;
    g_registry.remove<ecs::MovementDestination>(actor);if(onShow){auto callback=onShow;callback(actor);}return true;}
void Stop(entt::entity actor){Live(actor);stops.push_back(actor);if(onStop){auto callback=onStop;callback(actor);}}
}
std::shared_ptr<spdlog::logger> logging::GetLogger(){static auto value=std::make_shared<spdlog::logger>("warp-trigger-test");return value;}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(){return logging::GetLogger();}
int main(){try{
    Fixture fixture;const auto run=[&](const char* name,auto fn){std::cerr<<"[warp-trigger] "<<name<<'\n';fn(fixture);};
    run("CadenceDuplicateAndRestart",CadenceDuplicateAndRestart);run("PendingPlacementAndGoto",PendingPlacementAndGoto);
    run("RecipientAdmission",RecipientAdmission);run("InvalidInputsAndBounds",InvalidInputsAndBounds);run("EntityAndMapGenerations",EntityAndMapGenerations);
    run("DispatcherCancellation",DispatcherCancellation);run("AdmissionCallbackRetirement",AdmissionCallbackRetirement);run("MovementCallbackRetirement",MovementCallbackRetirement);
    run("SameMapConfigurationChangesRefreshNextPoll",SameMapConfigurationChangesRefreshNextPoll);run("GotoPreservesNewerDestinationFreeCommands",GotoPreservesNewerDestinationFreeCommands);
    run("ConstructorAndFinishReentry",ConstructorAndFinishReentry);run("AccessGuards",AccessGuards);fixture.Reset();
    Check(StateCount()==0&&fixture.world.Activities().Size()==0,"portal fixture leaked state/activity");
    std::cout<<"Warp trigger lifecycle: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Warp trigger lifecycle failure: "<<error.what()<<'\n';return 1;}}
