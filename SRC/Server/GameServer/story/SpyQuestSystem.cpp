#include "../core/stdafx.h"
#include "SpyQuestSystem.hpp"
#include "SpyQuestRules.hpp"
#include "SpyQuestState.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include "SpyQuestNavigation.hpp"
#include "../ecs/services/EntityNetworkDispatch.hpp"
#include "../ecs/systems/NetworkSyncSystem.hpp"
#include "../core/config.h"
#include "../combat/battle.h"
#include "../ecs/Registry.hpp"
#include "../ecs/components/identity_components.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../ecs/systems/MountSystem.hpp"
#include "../ecs/systems/VisibilitySystem.hpp"
#include "../entity/char_manager.h"
#include "../entity/mob_manager.h"
#include "../ecs/services/MapWorld.hpp"
#include "../core/locale_service.h"
#include "../core/JsonFile.h"
#include "../core/utils.h"
#include "../core/packet.h"
#include "../core/vector.h"
#include "../command/gm.h"
#include "../command/cmd.h"
#include <sstream>
#include <random>
namespace SpyQuest {
namespace {
namespace P=ecs::PlayerRuntime;namespace M=ecs::MovementSystem;
using State::Run;using State::Phase;
State::RunIndex runs{g_registry};
const ecs::map::Runtime* ActiveMaps(){const auto* world=ecs::MapWorld::instance_ptr();return world?&world->MapRuntime():nullptr;}
struct MapRuntimeBinding {MapRuntimeBinding(){Hooks::mapRuntime=&ActiveMaps;}} mapRuntimeBinding;
bool loaded=false,enabled=false,ticking=false;uint32_t clock=0;Navigation navigation;
void Mutable(){ecs::MapWorld::instance().MapRuntime().RequireOwner();ecs::map::queries::RequireMutable();}
int64_t Now(){return get_global_time();}
bool MapCurrent(ecs::map::MapHandle handle,int map){auto& runtime=ecs::MapWorld::instance().MapRuntime();return runtime.Valid(handle)&&!runtime.IsDraining(handle)&&runtime.Find(map)==handle;}
// Execution context is a non-owning stack. A nested reconnect may legitimately
// resume the PID's controller, but the outer frame must stop using its old PC.
struct Operation {
 static inline Operation* active{};
 entt::entity owner,player;Operation* previous;
 Operation(entt::entity controller,entt::entity participant):owner(controller),player(participant),previous(active){active=this;}
 ~Operation(){active=previous;}
};
bool Current(const Run& r){
 if(r.closing||runs.Find(r.owner)!=&r||!State::MapCurrent(ecs::MapWorld::instance().MapRuntime(),r))return false;
 for(auto* frame=Operation::active;frame;frame=frame->previous)if(frame->owner==r.owner)return g_registry.valid(frame->player)&&P::FindByPlayerID(r.pid)==frame->player&&P::GetMapIndex(frame->player)==r.map;
 return true;
}
entt::entity Player(const Run& r){return P::FindByPlayerID(r.pid);}
bool Owned(const Run& r,entt::entity e){const auto* actor=g_registry.valid(e)?g_registry.try_get<Actor>(e):nullptr;return actor&&actor->controller==r.owner&&actor->owner==r.pid;}
bool Live(const Run& r,entt::entity e){
 if(!Current(r)||!g_registry.valid(e)||P::GetMapIndex(e)!=r.map)return false;
 if(const auto* actor=g_registry.try_get<Actor>(e))return actor->controller==r.owner&&actor->owner==r.pid;
 return P::IsPC(e)&&P::GetPlayerID(e)==r.pid&&Player(r)==e;
}
template<class Action> bool Act(Run& r,entt::entity target,Action&& action){if(!Live(r,target))return false;std::forward<Action>(action)();return Live(r,target);}
template<class... Args> bool Send(Run& r,entt::entity p,const char* format,Args... args){return Act(r,p,[&]{ecs::ChatSystem::Send(p,CHAT_TYPE_COMMAND,format,args...);});}
void Notice(entt::entity p,const char* key){if(g_registry.valid(p))ecs::ChatSystem::Send(p,CHAT_TYPE_COMMAND,"spy_notice %s",key);}
bool Notice(Run& r,entt::entity p,const char* key){return Send(r,p,"spy_notice %s",key);}
void Load(){loaded=true;nlohmann::json d;
 if(JsonFile::Load(LocaleService_GetBasePath()+"/spy_quest.json",d))enabled=d.value("schema_version",0)==1&&d.value("enabled",false);
 if(enabled&&!navigation.Load(LocaleService_GetBasePath()+"/spy_quest.nav")){enabled=false;LOG_ERROR("SPY_QUEST_NAV missing or invalid; quest disabled");}
 LOG_INFO("SPY_QUEST_CONFIG enabled={}",enabled);
}
Cell Position(entt::entity e){return {P::GetX(e)/100,P::GetY(e)/100};}
Cell Local(ecs::map::MapHandle handle,int map,Cell c){if(!MapCurrent(handle,map))return {-1,-1};const auto* r=ecs::MapWorld::instance().MapRuntime().Metadata().Region(map);return r?Cell{c.x-r->MinX()/100,c.y-r->MinY()/100}:Cell{-1,-1};}
bool Step(ecs::map::MapHandle handle,int map,Cell a,Cell b){return MapCurrent(handle,map)&&navigation.Step(Local(handle,map,a),Local(handle,map,b));}
bool Walk(ecs::map::MapHandle handle,int map,Cell c,bool fight=false){
 if(!MapCurrent(handle,map)||!navigation.Walk(Local(handle,map,c)))return false;
 int x=c.x*100+50,y=c.y*100+50;const auto s=ecs::MapWorld::instance().MapRuntime().Locate(map,x,y);
 if(!s||(ecs::MapWorld::instance().TerrainOps().Get(s,x,y)&(ATTR_BLOCK|ATTR_OBJECT|(fight?ATTR_BANPK:0))))return false;
 // Sample the player's footprint too, not merely the NPC's centre point.
 for(auto d:{Cell{-25,0},Cell{25,0},Cell{0,-25},Cell{0,25}})if(ecs::MapWorld::instance().TerrainOps().Get(s,x+d.x,y+d.y)&(ATTR_BLOCK|ATTR_OBJECT))return false;
 return true;
}
bool Walk(const Run& r,Cell c,bool fight=false){return Current(r)&&Walk(r.mapHandle,r.map,c,fight);}
bool Line(const Run& r,Cell a,Cell b){if(!Current(r))return false;int steps=std::max(std::abs(a.x-b.x),std::abs(a.y-b.y));
 Cell previous=a;for(int i=0;i<=steps;i++){Cell c{a.x+(b.x-a.x)*i/std::max(1,steps),a.y+(b.y-a.y)*i/std::max(1,steps)};if(!Walk(r,c)||!Step(r.mapHandle,r.map,previous,c))return false;previous=c;}return true;}
RouteSearch Search(const Run& r,Cell start,Cell goal){return RouteSearch(start,goal,[handle=r.mapHandle,map=r.map](Cell c){return Walk(handle,map,c);},[handle=r.mapHandle,map=r.map](Cell a,Cell b){return Step(handle,map,a,b);});}
bool StatePacket(Run& r){auto p=Player(r);if(!Live(r,p)||!P::GetDesc(p))return false;r.lastSent=Now();
 return Send(r,p,"spy_state %u %d %u %u %d",r.nonce,static_cast<int>(r.phase),Owned(r,r.guard)?P::GetPacketVID(r.guard):0,Owned(r,r.balso)?P::GetPacketVID(r.balso):0,r.suspicion);
}
void Destroy(entt::entity e){if(g_registry.valid(e))CHARACTER_MANAGER::instance().DestroyCharacter(e);}
void DestroyOwned(const Run& r,entt::entity e){if(Owned(r,e))Destroy(e);}
void Unlock(const Run& r,entt::entity p){const auto* lock=g_registry.valid(p)?g_registry.try_get<CinematicLock>(p):nullptr;if(lock&&lock->controller==r.owner)g_registry.remove<CinematicLock>(p);}
void Clean(Run& r){
 // Detach before external leaves. Cleanup may synchronously admit a new run for
 // the same PID; only the old controller's actor/lock relations are disposable.
 const auto guard=std::exchange(r.guard,entt::null),balso=std::exchange(r.balso,entt::null);
 const auto p=Player(r);Unlock(r,p);
 if(g_registry.valid(p))ecs::ChatSystem::Send(p,CHAT_TYPE_COMMAND,"spy_end %u",r.nonce);
 DestroyOwned(r,guard);DestroyOwned(r,balso);
}
void Close(Run& r){runs.Close(r.owner,Clean);}
bool Pose(Run& r,entt::entity p,int x,int y,int kind){
 if(!Act(r,p,[&]{M::Sync(p,x,y);}))return false;
 if(!Send(r,p,"spy_pose %u %d %d %d",r.nonce,x,y,kind))return false;
 return Act(r,p,[&]{NetworkSyncSystem::BroadcastSyncPacket(g_registry,p);});
}
bool Ability(Run& r,const char* name){if(!Live(r,r.guard))return false;return Send(r,Player(r),"spy_ability %u %u %s",r.nonce,P::GetPacketVID(r.guard),name);}
bool BeginScene(Run& r,entt::entity p){
 r.approach=Search(r,Position(p),{r.meeting.x-2,r.meeting.y});
 if(!Act(r,p,[&]{M::Stop(p);}))return false;
 if(!ClaimCinematicLock(g_registry,p,r.owner)||!Live(r,p))return false;
 r.phase=Phase::Cinematic;r.changed=Now();r.sceneStage=0;return StatePacket(r);
}
entt::entity Spawn(Run& r,uint32_t race,Cell c,uint8_t role){
 if(!Current(r))return entt::null;
 const auto e=CHARACTER_MANAGER::instance().SpawnMobEntity(race,r.map,c.x*100+50,c.y*100+50,0,false,0,false);
 if(!g_registry.valid(e))return entt::null;
 if(!Current(r)){Destroy(e);return entt::null;}
 const Actor actor{r.pid,role,false,{},r.owner};g_registry.storage<Actor>().push(e,&actor);
 if(!Live(r,e)){DiscardActorCandidate(g_registry,e,r.owner,r.pid,Destroy);return entt::null;}
 if(!Act(r,e,[&]{M::SetNowWalking(e,true);})){DiscardActorCandidate(g_registry,e,r.owner,r.pid,Destroy);return entt::null;}
 bool shown=false;if(!Act(r,e,[&]{shown=M::Show(e,r.map,c.x*100+50,c.y*100+50,0,false);})||!shown){DiscardActorCandidate(g_registry,e,r.owner,r.pid,Destroy);return entt::null;}
 return e;
}
bool Plan(Run& r,entt::entity p){
 if(!Live(r,p))return false;const auto* region=ecs::MapWorld::instance().MapRuntime().Metadata().Region(r.map);if(!region||region->name!="metin2_map_main_razor93")return false;
 Cell start=Position(p);Cell low{region->MinX()/100+12,region->MinY()/100+12},high{region->MaxX()/100-12,region->MaxY()/100-12};
 std::vector<Cell> goals;
 // Prefer the closest map edge, with several reachable meeting spots along it.
 for(int inset:{0,15,30,50})for(int offset:{0,30,-30,60,-60,100,-100}){
  goals.push_back({low.x+inset,std::clamp(start.y+offset,low.y,high.y)});goals.push_back({high.x-inset,std::clamp(start.y+offset,low.y,high.y)});
  goals.push_back({std::clamp(start.x+offset,low.x,high.x),low.y+inset});goals.push_back({std::clamp(start.x+offset,low.x,high.x),high.y-inset});
 }
 std::sort(goals.begin(),goals.end(),[&](Cell a,Cell b){return Distance(start,a)<Distance(start,b);});
 for(Cell goal:goals){if(Distance(start,goal)<40||!Walk(r,goal,true))continue;
  bool clear=true;for(int x=-3;x<=3;x++)for(int y=-3;y<=3;y++)if(!Walk(r,{goal.x+x,goal.y+y},true))clear=false;
  if(clear)r.goals.push_back(goal);
 }if(r.goals.empty())return false;
 r.start=start;r.meeting=r.goals.front();r.search=Search(r,start,r.meeting);
 r.phase=Phase::Planning;r.changed=Now();return true;
}
bool Fight(Run& r){
 const auto p=Player(r),guard=r.guard;if(!Live(r,p)||!Live(r,guard))return false;
 Unlock(r,p);if(!Live(r,p)||!Live(r,guard))return false;r.phase=Phase::Combat;r.changed=Now();
 const auto* original=CMobManager::instance().Get(20354);if(!original)return false;
 auto prototype=std::make_shared<CMob>(*original);auto& t=prototype->m_table;
 t.bType=CHAR_TYPE_MONSTER;t.bBattleType=BATTLE_TYPE_MELEE;t.bEmpire=0;t.bLevel=std::clamp<int>(ecs::PointSystem::GetLevel(p),5,150);
 t.dwMaxHP=std::clamp<uint64_t>(ecs::PointSystem::GetMaxHP(p)*3,1000,500000);t.dwDamageRange[0]=50+t.bLevel*2;t.dwDamageRange[1]=80+t.bLevel*3;
 t.dwExp=t.dwGoldMin=t.dwGoldMax=t.dwDropItemVnum=t.dwResurrectionVnum=t.dwSummonVnum=0;t.dwAIFlag=0;t.wDef=t.bLevel;
 t.bStr=t.bLevel;t.bDex=t.bLevel;t.bCon=t.bLevel;t.fDamMultiply=1;t.sAttackSpeed=100;t.sMovingSpeed=100;t.wAttackRange=180;t.bRegenPercent=0;t.bRegenCycle=0;
 g_registry.get<Actor>(guard).prototype=prototype;
 if(!Act(r,guard,[&]{P::SetProto(guard,prototype.get());}))return false;
 if(!Act(r,guard,[&]{g_registry.remove<ecs::TagNPC>(guard);}))return false;
 if(!Act(r,guard,[&]{if(!g_registry.all_of<ecs::TagMonster>(guard))g_registry.storage<ecs::TagMonster>().push(guard);})||!g_registry.all_of<ecs::TagMonster>(guard))return false;
 g_registry.get<Actor>(guard).fighting=true;
 if(!Act(r,guard,[&]{M::SetNowWalking(guard,false);}))return false;r.abilityAt=Now()+4;
 // Reencode(viewer) refreshes what that entity sees, not its observers.
 if(!Act(r,guard,[&]{ecs::EntityNetworkDispatch::SendRemove(g_registry,guard,p);})||!Live(r,p))return false;
 if(!Act(r,guard,[&]{ecs::EntityNetworkDispatch::SendInsert(g_registry,guard,p);})||!Live(r,p))return false;
 if(!Act(r,p,[&]{CombatSystem::SetTarget(p,guard);}))return false;return StatePacket(r);
}
bool Stop(Run& r,entt::entity e){return Act(r,e,[&]{M::Stop(e);});}
bool Rotate(Run& r,entt::entity e,int x,int y){return Act(r,e,[&]{M::SetRotationToXY(e,x,y);});}
bool Move(Run& r,entt::entity e,int x,int y){
 bool moving=false;if(!Act(r,e,[&]{moving=M::Goto(e,x,y);}))return false;
 return !moving||Act(r,e,[&]{M::SendMovePacket(e,FUNC_WAIT,0,0,0,0);});
}
void TickRun(Run& r,uint32_t now,size_t routeBudget){
 const auto p=Player(r);Operation operation{r.owner,p};bool remove=false;
 if(!Live(r,p)||!P::GetDesc(p)||CombatSystem::IsDead(p)||Now()-r.started>1200)remove=true;
 else if(r.phase==Phase::Offer){if(Now()-r.changed>60)remove=true;}
 else if(r.phase==Phase::Planning){
  if(!r.search){Close(r);return;}const auto result=r.search->Step(routeBudget);
  if(Now()-r.changed>120){if(!Notice(r,p,"SPY_NO_ROUTE"))return;remove=true;}
  else if(result==RouteSearch::Result::Failed){
   if(++r.goalIndex<r.goals.size()){r.meeting=r.goals[r.goalIndex];r.search=Search(r,r.start,r.meeting);}
   else{if(!Notice(r,p,"SPY_NO_ROUTE"))return;remove=true;}
  }else if(result==RouteSearch::Result::Found){
   r.route=r.search->route;r.search.reset();r.escapeWaypoint=r.route.size()>1?r.route.size()-2:0;
   if(r.route.empty()||Distance(Position(p),r.route.front())>25){if(!Notice(r,p,"SPY_NO_ROUTE"))return;remove=true;}
   if(!Live(r,r.guard))remove=true;
   else if(!remove){r.phase=Phase::Following;r.waypoint=std::min<size_t>(1,r.route.size()-1);r.changed=Now();r.followGraceUntil=Now()+25;
    if(!Notice(r,p,"SPY_HEADSTART")||!StatePacket(r))return;}
  }
 }else if(r.phase==Phase::Following){
  if(!Live(r,r.guard))remove=true;
  else{
   const int distance=Distance(Position(p),Position(r.guard))*100;
   if(distance>8500){if(!r.farSince)r.farSince=Now();if(Now()-r.farSince>25){if(!Notice(r,p,"SPY_LOST"))return;remove=true;}}else r.farSince=0;
   if(Now()!=r.changed){
    r.changed=Now();const float angle=GetDegreeFromPositionXY(P::GetX(r.guard),P::GetY(r.guard),P::GetX(p),P::GetY(p));
    const bool front=std::abs(std::remainder(double(angle-P::GetRotation(r.guard)),360.0))<70;
    if(distance>=5000)r.followGraceUntil=0;
    r.suspicion=Now()<r.followGraceUntil?0:Suspicion(r.suspicion,distance,front,Line(r,Position(p),Position(r.guard)));
    if(!StatePacket(r)||!Live(r,r.guard))return;
   }
   if(r.suspicion>=100){if(!Notice(r,p,"SPY_CAUGHT"))return;remove=true;}
   else if(r.suspicion>40){if(!Stop(r,r.guard)||!Rotate(r,r.guard,P::GetX(p),P::GetY(p)))return;}
   else if(r.waypoint<r.route.size()){
    const Cell next=r.route[r.waypoint];
    if(std::hypot(double(P::GetX(r.guard)-next.x*100-50),double(P::GetY(r.guard)-next.y*100-50))<=25){
     ++r.waypoint;
     if(r.waypoint+1<r.route.size()){
      const Cell direction{r.route[r.waypoint].x-next.x,r.route[r.waypoint].y-next.y};const size_t limit=std::min(r.route.size()-1,r.waypoint+6);
      while(r.waypoint<limit&&r.route[r.waypoint+1].x-r.route[r.waypoint].x==direction.x&&r.route[r.waypoint+1].y-r.route[r.waypoint].y==direction.y)++r.waypoint;
     }
    }else if(!Walk(r,next)){if(!Notice(r,p,"SPY_NO_ROUTE"))return;remove=true;}
    else if(!Rotate(r,r.guard,next.x*100+50,next.y*100+50)||!Move(r,r.guard,next.x*100+50,next.y*100+50))return;
   }else{
    const auto balso=Spawn(r,20020,{r.meeting.x+2,r.meeting.y},1);if(!Current(r))return;r.balso=balso;
    if(!Live(r,balso))remove=true;
    else{
     r.phase=Phase::Meeting;r.changed=Now();
     if(!Stop(r,r.guard)||!Live(r,balso)||!Rotate(r,r.guard,P::GetX(balso),P::GetY(balso))||!Live(r,p)||!Live(r,balso))return;
     if(!Rotate(r,balso,P::GetX(r.guard),P::GetY(r.guard))||!StatePacket(r))return;
    }
   }
  }
 }else if(r.phase==Phase::Meeting){
  if(!Live(r,r.guard)||!Live(r,r.balso))remove=true;
  else if(std::hypot(double(P::GetX(p)-P::GetX(r.guard)),double(P::GetY(p)-P::GetY(r.guard)))<=2000){if(!BeginScene(r,p))return;}
  else if(Now()-r.changed>120){if(!Notice(r,p,"SPY_LOST"))return;remove=true;}
 }else if(r.phase==Phase::Cinematic){
  if(!Live(r,r.guard)||!Live(r,r.balso))remove=true;
  else if(r.sceneStage==0){
   if(Now()-r.changed>45){if(!Notice(r,p,"SPY_NO_ROUTE"))return;remove=true;}
   else if(r.approach){
    const auto result=r.approach->Step(routeBudget);
    if(result==RouteSearch::Result::Failed){if(!Notice(r,p,"SPY_NO_ROUTE"))return;remove=true;}
    else if(result==RouteSearch::Result::Found){r.approachRoute=r.approach->route;r.approach.reset();r.approachPoint=1;}
   }else if(r.approachPoint<r.approachRoute.size()){
    const Cell next=r.approachRoute[r.approachPoint];const double dx=next.x*100+50-P::GetX(p),dy=next.y*100+50-P::GetY(p),distance=std::hypot(dx,dy);
    if(distance<=65){if(!Pose(r,p,next.x*100+50,next.y*100+50,1))return;++r.approachPoint;}
    else if(!Pose(r,p,P::GetX(p)+int(dx/distance*65),P::GetY(p)+int(dy/distance*65),1))return;
   }else{
    if(!Stop(r,p)||!Live(r,r.guard)||!Rotate(r,p,P::GetX(r.guard),P::GetY(r.guard))||!Live(r,r.guard))return;
    if(!Rotate(r,r.guard,P::GetX(p),P::GetY(p)))return;
    r.sceneStage=1;r.changed=Now();if(!Send(r,p,"spy_scene %u 1",r.nonce))return;
   }
  }else{
   const int elapsed=Now()-r.changed;
   if(elapsed>=3&&!r.aura){r.aura=true;if(!Ability(r,"aura"))return;}
   if(elapsed>=6&&r.sceneStage==1){r.sceneStage=2;if(!Ability(r,"pierce"))return;}
   if(elapsed>=7&&!r.knocked){
    if(!Live(r,r.guard)||!Live(r,p))return;r.knocked=true;
    const double dx=P::GetX(p)-P::GetX(r.guard),dy=P::GetY(p)-P::GetY(r.guard),distance=std::max(1.0,std::hypot(dx,dy));const Cell from=Position(p);Cell last=from;
    for(int cm=50;cm<=400;cm+=50){const Cell next{int(P::GetX(p)+dx/distance*cm)/100,int(P::GetY(p)+dy/distance*cm)/100};if(!Line(r,from,next)||!Walk(r,next,true))break;last=next;}
    if(!Pose(r,p,last.x*100+50,last.y*100+50,2))return;
   }
   if(elapsed>=9&&Live(r,r.balso)){
    if(r.route.empty()||r.escapeWaypoint>=r.route.size()){Close(r);return;}const Cell next=r.route[r.escapeWaypoint];
    if(!Act(r,r.balso,[&]{M::SetNowWalking(r.balso,false);}))return;
    if(std::hypot(double(P::GetX(r.balso)-next.x*100-50),double(P::GetY(r.balso)-next.y*100-50))<=55&&r.escapeWaypoint)--r.escapeWaypoint;
    else if(!Move(r,r.balso,next.x*100+50,next.y*100+50))return;
   }
   if(elapsed>=13){const auto balso=std::exchange(r.balso,entt::null);DestroyOwned(r,balso);if(!Current(r)||!Fight(r))return;}
  }
 }else if(r.phase==Phase::Combat){
  if(!Live(r,r.guard)){if(!Notice(r,p,"SPY_LOST"))return;remove=true;}
  else if(Distance(Position(p),r.meeting)>35){if(!Notice(r,p,"SPY_LOST"))return;remove=true;}
  else if(r.pendingAbility>=0&&int32_t(now-r.hitAt)>=0){
   const int ability=r.pendingAbility;r.pendingAbility=-1;
   if(Line(r,Position(r.guard),Position(p))&&Distance(Position(p),Position(r.guard))<=(ability>=2?8:4)){
    int64_t damage=std::max(1,CalcMeleeDamage(r.guard,p,ability==0,false));damage=damage*(ability==0?160:ability==1?130:145)/100;
    if(!Live(r,p)||!Live(r,r.guard)||!Act(r,p,[&]{CombatSystem::Damage(p,r.guard,damage,ability>=2?DAMAGE_TYPE_MAGIC:DAMAGE_TYPE_MELEE);}))return;
   }
  }else if((!r.busyUntil||int32_t(now-r.busyUntil)>=0)&&Now()!=r.changed){
   r.changed=Now();const double d=std::hypot(double(P::GetX(p)-P::GetX(r.guard)),double(P::GetY(p)-P::GetY(r.guard)));
   if(d>170){const Cell next=Position(p);if(Line(r,Position(r.guard),next)&&(!Rotate(r,r.guard,P::GetX(p),P::GetY(p))||!Live(r,p)||!Move(r,r.guard,P::GetX(p),P::GetY(p))))return;}
   else{
    if(!Stop(r,r.guard)||!Live(r,p)||!Rotate(r,r.guard,P::GetX(p),P::GetY(p)))return;
    if(Now()>=r.abilityAt){
     static const char* abilities[]={"pierce","ninja","sura","shaman"};r.pendingAbility=r.ability++%4;
     if(!Ability(r,abilities[r.pendingAbility]))return;r.abilityAt=Now()+6;r.hitAt=now+650;r.busyUntil=now+2000;
    }else{
     if(!Send(r,p,"spy_strike %u %u",r.nonce,P::GetPacketVID(r.guard))||!Live(r,r.guard))return;
     if(!Act(r,r.guard,[&]{M::SendMovePacket(r.guard,FUNC_ATTACK,0,P::GetX(r.guard),P::GetY(r.guard),0);})||!Live(r,p))return;
     if(!Act(r,r.guard,[&]{CombatSystem::Attack(r.guard,p,0);}))return;
    }
   }
  }
 }else if(r.phase==Phase::Return&&Now()-r.changed>5){const auto guard=std::exchange(r.guard,entt::null);DestroyOwned(r,guard);if(!Current(r))return;}
 if(remove){if(Live(r,p))Notice(r,p,"SPY_RETRY");if(!r.closing)Close(r);}
 else if(Current(r)&&r.phase!=Phase::Offer&&Now()-r.lastSent>=5)StatePacket(r);
}
}
bool Click(entt::entity p,entt::entity npc){
 Mutable();if(!loaded)Load();if(!enabled||!g_registry.valid(npc)||P::GetRaceNum(npc)!=9006)return false;
 if(!g_registry.valid(p)||!P::IsPC(p)||CombatSystem::IsDead(p)||P::GetMapIndex(p)!=P::GetMapIndex(npc)||Distance(Position(p),Position(npc))>5)return true;
 const auto map=P::GetMapIndex(p);const auto handle=ecs::MapWorld::instance().MapRuntime().Find(map);if(!MapCurrent(handle,map))return true;
 const auto* region=ecs::MapWorld::instance().MapRuntime().Metadata().Region(map);if(!region||region->name!="metin2_map_main_razor93"){Notice(p,"SPY_WRONG_MAP");return true;}
 if(P::GetQuestFlag(p,"spy_exposure.status")==3){Notice(p,"SPY_ALREADY_DONE");return true;}
 const auto pid=P::GetPlayerID(p);auto previous=runs.Acquire(pid);
 if(previous&&Current(*previous)&&previous->phase!=Phase::Offer&&previous->phase!=Phase::Return){StatePacket(*previous);return true;}
 if(runs.Size()>=16&&!previous){Notice(p,"SPY_BUSY");return true;}
 if(previous)Close(*previous);
 // Cleanup observers may have accepted another offer for this PID already.
 if(auto winner=runs.Acquire(pid)){if(Current(*winner))StatePacket(*winner);return true;}
 if(!g_registry.valid(p)||!g_registry.valid(npc)||P::GetMapIndex(p)!=map||P::GetMapIndex(npc)!=map||!MapCurrent(handle,map))return true;
 Run value;value.pid=pid;value.map=map;value.mapHandle=handle;value.giver=npc;value.started=value.changed=Now();
 value.nonce=std::random_device{}();if(!value.nonce)value.nonce=1;
 auto lease=runs.Acquire(runs.Create(std::move(value)));if(!lease)return true;Operation operation{lease->owner,p};
 if(!Send(*lease,p,"spy_offer %u %d",lease->nonce,P::GetQuestFlag(p,"spy_exposure.status")==2?1:0)&&!lease->closing)Close(*lease);
 return true;
}
void Command(entt::entity p,const char* args){
 Mutable();if(!loaded)Load();if(!enabled||!g_registry.valid(p)||!P::IsPC(p))return;
 std::istringstream request(args?args:"");std::string first;request>>first;
 if(first=="reset"&&P::GetGMLevel(p)>=GM_LOW_WIZARD){runs.Close(P::GetPlayerID(p),Clean);if(g_registry.valid(p)){P::SetQuestFlag(p,"spy_exposure.status",0);Notice(p,"SPY_RETRY");}return;}
 auto lease=runs.Acquire(P::GetPlayerID(p));if(!lease)return;auto& r=*lease;Operation operation{r.owner,p};
 if(!Live(r,p)){Close(r);return;}
 std::istringstream in(args?args:"");std::string action;uint32_t nonce=0;in>>action>>nonce;if(nonce!=r.nonce)return;
 if(action=="cancel"){Close(r);return;}
 if(action!="accept"||r.phase!=Phase::Offer||Now()-r.changed>60)return;
 if(!g_registry.valid(r.giver)||P::GetMapIndex(r.giver)!=r.map||Distance(Position(p),Position(r.giver))>5||CombatSystem::IsDead(p))return;
 if(P::GetQuestFlag(p,"spy_exposure.status")==2){P::SetQuestFlag(p,"spy_exposure.status",3);if(Current(r))Notice(r,p,"SPY_COMPLETE");if(!r.closing)Close(r);return;}
 if(MountSystem::GetMountVnum(p)){Notice(r,p,"SPY_DISMOUNT");return;}
 if(!Plan(r,p)){Notice(r,p,"SPY_NO_ROUTE");if(!r.closing)Close(r);return;}
 const auto guard=Spawn(r,20354,r.start,0);if(!Current(r))return;r.guard=guard;if(!Live(r,guard)){Close(r);return;}
 P::SetQuestFlag(p,"spy_exposure.status",1);if(!Live(r,p))return;
 if(Notice(r,p,"SPY_PLANNING"))StatePacket(r);
}
void Tick(){
 Mutable();Hooks::death=&OnDeath;
 if(!loaded)Load();if(!enabled||ticking)return;const uint32_t now=get_dword_time();if(now-clock<200)return;clock=now;
 ticking=true;struct Reset{~Reset(){ticking=false;}} reset;
 const auto snapshot=runs.Snapshot();const size_t routeBudget=std::clamp<size_t>(4096/std::max<size_t>(1,snapshot.size()),128,2048);
 for(const auto owner:snapshot){auto lease=runs.Acquire(owner);if(!lease)continue;
  if(Current(*lease))TickRun(*lease,now,routeBudget);
  if(!lease->closing&&(!Current(*lease)||!Live(*lease,Player(*lease))))Close(*lease);
 }
}
void OnDeath(entt::entity victim,entt::entity killer){
 Mutable();const auto* actor=g_registry.valid(victim)?g_registry.try_get<Actor>(victim):nullptr;
 if(!actor||!actor->fighting||!g_registry.valid(killer)||P::GetPlayerID(killer)!=actor->owner)return;
 const auto controller=actor->controller;auto lease=runs.Acquire(controller);if(!lease)return;auto& r=*lease;Operation operation{r.owner,killer};
 if(!Live(r,killer)||!Owned(r,victim)||r.guard!=victim||r.phase!=Phase::Combat)return;
 P::SetQuestFlag(killer,"spy_exposure.status",2);if(!Live(r,killer)||!Owned(r,victim))return;
 r.phase=Phase::Return;r.changed=Now();if(StatePacket(r))Notice(r,killer,"SPY_RETURN");
}
}
ACMD(do_spyquest){SpyQuest::Command(character,argument);}
