#include "../core/stdafx.h"
#include "../ecs/services/MapInstanceService.hpp"
#include "../ecs/services/SpatialService.hpp"
#include "CaravanQuestSystem.hpp"
#include "CaravanRules.hpp"
#include "CaravanState.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include "CaravanInstanceRules.hpp"
#include "CaravanVoiceTiming.hpp"
#include "CaravanEncounterRules.hpp"
#include "SpyQuestNavigation.hpp"
#include "../core/JsonFile.h"
#include "../core/locale_service.h"
#include "../core/utils.h"
#include "../command/cmd.h"
#include "../command/gm.h"
#include "../entity/char_manager.h"
#include "../entity/mob_manager.h"
#include "../ecs/Registry.hpp"
#include "../ecs/components/identity_components.hpp"
#include "../ecs/components/combat_components.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/NetworkSyncSystem.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../ecs/systems/MountSystem.hpp"
#include "../social/party.h"
#include "../ecs/services/MapWorld.hpp"
#include <sstream>
#include <random>
#include <set>

namespace CaravanQuest {
namespace {
namespace P=ecs::PlayerRuntime;namespace M=ecs::MovementSystem;
using State::Member; using State::Run;
State::RunIndex runs{g_registry};
std::vector<SpyQuest::Cell> route;SpyQuest::Navigation nav;bool loaded=false,enabled=false;uint32_t previous=0;
int templateIndex=ForestTemplate,maxRuns=32;std::string entryMap="metin2_map_main_razor93";SpyQuest::Cell entryPosition{23,28};
// Private sectors retain their template's world coordinates, but catalog.Region only
// indexes public templates. Always normalize before resolving the coordinate base.
const ecs::map::Definition* Region(int map){return ecs::MapWorld::instance().MapRuntime().Metadata().Region(TemplateOf(map));}
bool InForest(int map){return ForestMap(map);}
bool MapCurrent(ecs::map::MapHandle map){auto& runtime=ecs::MapWorld::instance().MapRuntime();return runtime.Valid(map)&&!runtime.IsDraining(map);}
bool MapCurrent(const Run& r){return State::MapCurrent(ecs::MapWorld::instance().MapRuntime(),r);}
bool Current(const Run& r){return !r.closing&&MapCurrent(r);}
void Mutable(){ecs::MapWorld::instance().MapRuntime().RequireOwner();ecs::map::queries::RequireMutable();}
int64_t Now(){return get_global_time();}
bool Valid(entt::entity e){return e!=entt::null&&g_registry.valid(e);}
entt::entity Player(const Member& m){return P::FindByPlayerID(m.pid);}
float Distance(entt::entity a,entt::entity b){if(!Valid(a)||!Valid(b))return 1e9f;return std::hypot(float(P::GetX(a)-P::GetX(b)),float(P::GetY(a)-P::GetY(b)))*.01f;}
void Notice(entt::entity p,const char* key){if(Valid(p))ecs::ChatSystem::Send(p,CHAT_TYPE_COMMAND,"cv_notice %s",key);}
void Destroy(entt::entity e){if(Valid(e))CHARACTER_MANAGER::instance().DestroyCharacter(e);}
Run* For(uint32_t pid){for(auto owner:runs.Snapshot()){auto& r=*runs.Find(owner);if(!Current(r))continue;if(r.phase==Phase::Failed&&Now()-r.changed>=6)continue;for(auto& m:r.members)if(m.pid==pid&&!m.released)return &r;}return nullptr;}
Member* Participant(Run& r,uint32_t pid){for(auto& m:r.members)if(m.pid==pid)return &m;return nullptr;}
void Load(){loaded=true;nlohmann::json j;
 if(JsonFile::Load(LocaleService_GetBasePath()+"/caravan_quest.json",j)&&j.value("schema_version",0)==1&&j.value("enabled",false)&&j.value("map","")=="auriga_caravan_forest"&&j.value("template_index",0)==420){
  maxRuns=std::clamp(j.value("max_runs",32),1,128);
  if(nav.Load(LocaleService_GetBasePath()+"/caravan_forest.nav")){
   for(auto& p:j["route"])route.push_back({p.at(0).get<int>(),p.at(1).get<int>()});enabled=route.size()>100;
   for(size_t i=0;i<route.size()&&enabled;i++){auto c=route[i];for(int x=-2;x<=2;x++)for(int y=-2;y<=2;y++)if(!nav.Walk({c.x+x,c.y+y}))enabled=false;if(i&&!nav.Step(route[i-1],c))enabled=false;}
  }
 }LOG_INFO("CARAVAN_QUEST_CONFIG enabled={} points={} private_template={}",enabled,route.size(),templateIndex);
}
std::pair<int,int> Global(int map,SpyQuest::Cell c){auto* region=Region(map);return region?std::pair{region->MinX()+c.x*100+50,region->MinY()+c.y*100+50}:std::pair{0,0};}
bool Walk(ecs::map::MapHandle handle,int map,int x,int y){if(!MapCurrent(handle)||ecs::MapWorld::instance().MapRuntime().Find(map)!=handle)return false;auto* region=Region(map);if(!region)return false;SpyQuest::Cell c{(x-region->MinX())/100,(y-region->MinY())/100};
 for(int dx=-2;dx<=2;dx++)for(int dy=-2;dy<=2;dy++)if(!nav.Walk({c.x+dx,c.y+dy}))return false;
 const auto sector=ecs::MapWorld::instance().MapRuntime().Locate(map,x,y);return sector&&!(ecs::MapWorld::instance().TerrainOps().Get(sector,x,y)&(ATTR_BLOCK|ATTR_OBJECT|ATTR_BANPK));}
bool Landing(ecs::map::MapHandle handle,int map,int x,int y){if(!MapCurrent(handle)||ecs::MapWorld::instance().MapRuntime().Find(map)!=handle)return false;auto* region=Region(map);if(!region||!nav.Walk({(x-region->MinX())/100,(y-region->MinY())/100}))return false;const auto sector=ecs::MapWorld::instance().MapRuntime().Locate(map,x,y);return sector&&!(ecs::MapWorld::instance().TerrainOps().Get(sector,x,y)&(ATTR_BLOCK|ATTR_OBJECT));}
entt::entity Spawn(uint32_t race,ecs::map::MapHandle handle,int map,int x,int y,uint32_t id,uint8_t role,entt::entity owner=entt::null){if(!MapCurrent(handle)||ecs::MapWorld::instance().MapRuntime().Find(map)!=handle||(owner!=entt::null&&(!runs.Find(owner)||!Current(*runs.Find(owner)))))return entt::null;auto e=CHARACTER_MANAGER::instance().SpawnMobEntity(race,map,x,y,0,false,0,false);if(!Valid(e))return entt::null;
 auto current=[&]{return Valid(e)&&MapCurrent(handle)&&ecs::MapWorld::instance().MapRuntime().Find(map)==handle&&(owner==entt::null||(runs.Find(owner)&&Current(*runs.Find(owner))));};
 if(!current()){Destroy(e);return entt::null;}
 auto original=CMobManager::instance().Get(race);if(!original){Destroy(e);return entt::null;}auto proto=std::make_shared<CMob>(*original);auto& t=proto->m_table;
 t.dwExp=t.dwGoldMin=t.dwGoldMax=t.dwDropItemVnum=t.dwResurrectionVnum=t.dwSummonVnum=0;t.dwAIFlag=0;t.bRegenPercent=0;
 Actor actor{id,role,proto,get_dword_time()};actor.owner=owner;g_registry.storage<Actor>().push(e,&actor);
 auto ours=[&]{const auto* installed=Valid(e)?g_registry.try_get<Actor>(e):nullptr;return current()&&installed&&installed->owner==owner&&installed->run==id&&installed->role==role&&installed->prototype==proto&&P::GetMapIndex(e)==map;};
 auto abort=[&]{const auto* installed=Valid(e)?g_registry.try_get<Actor>(e):nullptr;if(!installed||(installed->owner==owner&&installed->prototype==proto))Destroy(e);return entt::null;};
 if(!ours())return abort();P::SetProto(e,proto.get());if(!ours())return abort();M::SetNowWalking(e,false);
 if(!ours()||!M::Show(e,map,x,y,0,false)||!ours())return abort();return e;}
void EnsureFixtures(int map){if(map>=10000)return;const auto handle=ecs::MapWorld::instance().MapRuntime().Find(map);if(!MapCurrent(handle))return;
 for(auto owner:g_registry.view<State::Fixture>()){const auto fixture=g_registry.get<State::Fixture>(owner);if(fixture.map==handle&&(fixture.spawning||Valid(fixture.giver)))return;}
 const auto owner=g_registry.create();const State::Fixture pending{handle,entt::null,true};g_registry.storage<State::Fixture>().push(owner,&pending);if(!Valid(owner)||!g_registry.all_of<State::Fixture>(owner)){if(Valid(owner))g_registry.destroy(owner);return;}auto start=Global(map,entryPosition);auto a=Spawn(20042,handle,map,start.first+300,start.second,0,3);
 auto* fixture=Valid(owner)?g_registry.try_get<State::Fixture>(owner):nullptr;if(!fixture||fixture->map!=handle||!MapCurrent(handle)){Destroy(a);if(fixture)g_registry.destroy(owner);return;}
 fixture->giver=a;fixture->spawning=false;if(!Valid(a))g_registry.destroy(owner);}
void ValidateInstances(){static bool done=false;if(done||!ecs::MapWorld::instance().MapRuntime().GeometryOf(templateIndex))return;done=true;
 auto& manager=ecs::MapWorld::instance();const auto firstMap=ecs::MapInstances().Create(manager.MapRuntime().Find(templateIndex));const auto secondMap=ecs::MapInstances().Create(manager.MapRuntime().Find(templateIndex));int a=firstMap.index,b=secondMap.index;bool pass=a>=10000&&b>=10000&&a!=b;
 entt::entity first=entt::null,second=entt::null;auto start=Global(templateIndex,route.front());
 if(pass){first=Spawn(20042,firstMap.map,a,start.first,start.second,0,3);second=Spawn(20042,secondMap.map,b,start.first,start.second,0,3);
  pass=Valid(first)&&Valid(second)&&P::GetMapIndex(first)==a&&P::GetMapIndex(second)==b&&manager.MapRuntime().Locate(a,start.first,start.second)!=manager.MapRuntime().Locate(b,start.first,start.second);
  for(auto c:route){auto point=Global(templateIndex,c);if(!Walk(firstMap.map,a,point.first,point.second)||!Walk(secondMap.map,b,point.first,point.second)){pass=false;break;}}
 }
 Destroy(first);Destroy(second);if(a)ecs::MapInstances().Retire(firstMap.map);if(b)ecs::MapInstances().Retire(secondMap.map);
 if(pass)LOG_INFO("CARAVAN_INSTANCE_PROOF PASS isolated_maps={} {} route_samples={}",a,b,route.size());
 else{enabled=false;LOG_ERROR("CARAVAN_INSTANCE_PROOF FAILED; caravan admission disabled");}
}
void ReturnHome(entt::entity p){if(!Valid(p)||!P::GetDesc(p))return;const auto from=P::GetMapIndex(p);auto* retry=g_registry.try_get<State::ReturnRetry>(p);if(retry&&retry->after>Now())return;if(retry)retry->after=Now()+5;else{const State::ReturnRetry pending{Now()+5};g_registry.storage<State::ReturnRetry>().push(p,&pending);}if(!Valid(p)||P::GetMapIndex(p)!=from)return;
 int map=P::GetQuestFlag(p,"caravan_food.return_map"),x=P::GetQuestFlag(p,"caravan_food.return_x"),y=P::GetQuestFlag(p,"caravan_food.return_y");
 // Return coordinates are server-written; stale private destinations are never reused.
 auto* region=Region(map);if(map>0&&map<10000&&!InForest(map)&&region&&x>=region->MinX()&&x<region->MaxX()&&y>=region->MinY()&&y<region->MaxY()){if(M::WarpSet(p,x,y,map))return;}
 if(Valid(p)&&P::GetMapIndex(p)==from)M::GoHome(p);
}
bool Present(Run& r,Member& m){if(!Current(r))return false;auto p=Player(m);if(m.released||m.mode<0||!Valid(p)||!P::GetDesc(p)||P::GetMapIndex(p)!=r.map||CombatSystem::IsDead(p)||MountSystem::GetMountVnum(p)||P::GetRaceNum(p)>=8||Distance(p,r.giver)>20)return false;auto victim=CombatSystem::GetVictim(p);return !Valid(victim)||CombatSystem::IsDead(victim);}
void SetPhase(Run& r,Phase phase){if(!Current(r))return;++r.revision;r.phase=phase;r.changed=Now();r.changedTick=get_dword_time();}
bool SameRider(entt::entity p,const Run& r){const auto* rider=Valid(p)?g_registry.try_get<Rider>(p):nullptr;return rider&&rider->owner==r.owner;}
bool OtherRider(entt::entity p,const Run& r){const auto* rider=Valid(p)?g_registry.try_get<Rider>(p):nullptr;return rider&&rider->owner!=r.owner;}
void CleanupMember(Run& r,Member& m){if(m.released)return;m.released=true;auto p=Player(m);if(!Valid(p))return;
 if(SameRider(p,r)){g_registry.remove<Rider>(p);if(!Valid(p)||OtherRider(p,r))return;M::Stop(p);if(!Valid(p)||OtherRider(p,r))return;
  if(MapCurrent(r)&&P::GetMapIndex(p)==r.map&&!CombatSystem::IsDead(p)){
   size_t index=size_t(&m-r.members.data());float side=index%2?-2.4f:2.4f,forward=1.f-float(index),angle=r.vehicle.yaw*float(M_PI)/180;int x=int(r.x+(std::cos(angle)*side+std::sin(angle)*forward)*100),y=int(r.y+(std::sin(angle)*side-std::cos(angle)*forward)*100);bool moved=false;
   if(Landing(r.mapHandle,r.map,x,y)){M::Sync(p,x,y);moved=true;}else for(auto offset:{std::pair{400,0},std::pair{-400,0},std::pair{0,400},std::pair{0,-400}})if(Walk(r.mapHandle,r.map,int(r.x)+offset.first,int(r.y)+offset.second)){M::Sync(p,int(r.x)+offset.first,int(r.y)+offset.second);moved=true;break;}
   if(!Valid(p)||OtherRider(p,r))return;if(moved&&MapCurrent(r))NetworkSyncSystem::BroadcastSyncPacket(g_registry,p);
  }
 }if(!Valid(p)||OtherRider(p,r))return;ecs::ChatSystem::Send(p,CHAT_TYPE_COMMAND,"cv_release %u",r.id);
 if(Valid(p)&&!OtherRider(p,r)&&r.privateMap&&MapCurrent(r)&&P::GetMapIndex(p)==r.map)ReturnHome(p);
}
void DestroyOwned(const Run& r,entt::entity e){const auto* actor=Valid(e)?g_registry.try_get<Actor>(e):nullptr;if(actor&&actor->owner==r.owner)Destroy(e);}
void DespawnEnemies(Run& r){++r.revision;auto enemies=std::move(r.enemies);r.enemies.clear();r.hazards.clear();for(auto e:enemies)DestroyOwned(r,e);}
void RunNotice(Run& r,const char* key){const auto revision=r.revision;for(auto& m:r.members){if(!Current(r)||r.revision!=revision)return;Notice(Player(m),key);}}
void Fail(Run& r,const char* key){if(!Current(r)||r.phase==Phase::Failed||r.phase==Phase::Complete)return;r.failure=key;r.vehicle.speed=0;SetPhase(r,Phase::Failed);DespawnEnemies(r);RunNotice(r,key);}
template<class... Args> bool Frame(Run& r,entt::entity p,const char* format,Args... args){if(!Current(r))return false;if(!Valid(p))return true;const auto revision=r.revision;ecs::ChatSystem::Send(p,CHAT_TYPE_COMMAND,format,args...);return Current(r)&&r.revision==revision;}
void Send(Run& r,bool force=false){if(!Current(r)||r.sending)return;struct SendScope{Run& run;SendScope(Run& value):run(value){run.sending=true;}~SendScope(){run.sending=false;}} scope(r);uint32_t now=get_dword_time();if(!force&&now-r.lastSend<200)return;r.lastSend=now;
 auto giver=Valid(r.giver)?P::GetPacketVID(r.giver):0,receiver=Valid(r.receiver)?P::GetPacketVID(r.receiver):0,cart=Valid(r.cart)?P::GetPacketVID(r.cart):0;
 std::set<uint32_t> seen;std::vector<entt::entity> players;for(auto p:g_registry.view<ecs::PlayerID>())players.push_back(p);for(auto p:players){
  if(!Current(r))return;if(!Valid(p))continue;
  if(!P::GetDesc(p)||P::GetMapIndex(p)!=r.map)continue;auto pid=P::GetPlayerID(p);auto* own=Participant(r,pid);
  bool nearby=Valid(r.cart)?Distance(p,r.cart)<90:Distance(p,r.giver)<90;if(!own&&!nearby)continue;seen.insert(pid);
  if(!Frame(r,p,"cv_frame %u %d %u %d %d %d %d %d %d %u %u %u",r.id,int(r.phase),cart,int(r.x),int(r.y),int(r.vehicle.yaw*100),int(r.vehicle.speed*100),r.vehicle.hp,int(r.vehicle.risk*100),giver,receiver,now-r.changedTick))return;
  if(!r.failure.empty())if(!Frame(r,p,"cv_reason %u %s",r.id,r.failure.c_str()))return;
  if(r.phase==Phase::Arrival)if(!Frame(r,p,"cv_stage %u %d",r.id,r.arrivalStage))return;
  if(r.phase==Phase::Travelling){
   const auto enemies=r.enemies;for(auto e:enemies)if(Valid(e)&&!CombatSystem::IsDead(e)){const auto* actor=g_registry.try_get<Actor>(e);if(!actor||actor->owner!=r.owner)continue;const auto a=*actor;if(a.boardMode)if(!Frame(r,p,"cv_enemy %u %u %d %d %d %d %u",r.id,P::GetPacketVID(e),a.boardMode,a.fromX,a.fromY,a.deckSlot,now-a.moveAt))return;}
   const auto hazards=r.hazards;for(const auto& h:hazards)if(!Frame(r,p,"cv_hazard %u %u %d %d %d %d %u",r.id,h.id,int(h.x*100),int(h.y*100),int(h.fromX*100),int(h.fromY*100),now-h.created))return;
  }
  int ready=0;for(size_t i=0;i<r.members.size();i++){auto& m=r.members[i];auto member=Player(m);bool present=Present(r,m);if(m.ready&&present)ready++;
   if(!Frame(r,p,"cv_member %u %zu %u %u %d %d %d %d %d %u",r.id,i,Valid(member)?P::GetPacketVID(member):0,Valid(member)?P::GetRaceNum(member):0,m.mode,int(m.x*100),int(m.z*100),m.ready?1:0,present?1:0,std::min<uint32_t>(60000,now-m.seatChanged)))return;
  }
  if(own&&!own->released&&own->mode>=0&&!(r.phase==Phase::Failed&&Now()-r.changed>=6)){if(!Frame(r,p,"cv_you %u %u %d %zu",r.id,own->pid==r.leader?1:0,ready,r.members.size()))return;
   if(r.phase==Phase::Travelling){std::ostringstream points;for(size_t k=r.waypoint;k<std::min(route.size(),r.waypoint+60);k+=5){auto v=Global(r.map,route[k]);points<<' '<<v.first<<' '<<v.second;}if(!Frame(r,p,"cv_route %u%s",r.id,points.str().c_str()))return;}
  }
 }
 const auto previousViewers=r.viewers;for(auto pid:previousViewers)if(!seen.count(pid)){auto p=P::FindByPlayerID(pid);if(Valid(p))if(!Frame(r,p,"cv_end %u",r.id))return;}r.viewers=std::move(seen);
}
void Retire(Run& r){for(auto& m:r.members)CleanupMember(r,m);auto viewers=std::move(r.viewers);r.viewers.clear();for(auto pid:viewers){auto p=P::FindByPlayerID(pid);if(Valid(p))ecs::ChatSystem::Send(p,CHAT_TYPE_COMMAND,"cv_end %u",r.id);}DespawnEnemies(r);
 const auto cart=std::exchange(r.cart,entt::null),giver=std::exchange(r.giver,entt::null),receiver=std::exchange(r.receiver,entt::null);DestroyOwned(r,cart);
 if(r.privateMap){DestroyOwned(r,giver);DestroyOwned(r,receiver);bool queued=false;for(auto owner:g_registry.view<State::Drain>())if(g_registry.get<State::Drain>(owner).map==r.mapHandle){queued=true;break;}if(!queued&&MapCurrent(r)){auto owner=g_registry.create();const State::Drain pending{r.mapHandle,r.map};g_registry.storage<State::Drain>().push(owner,&pending);if(Valid(owner)&&!g_registry.all_of<State::Drain>(owner))g_registry.destroy(owner);}LOG_INFO("CARAVAN_INSTANCE_RETIRE run={} map={}",r.id,r.map);}}
bool EnterForest(Run& r){
 // The entry host owns both the template and all state for the private run.
 if(!Current(r)||r.entering||r.phase!=Phase::Offer||!ecs::MapWorld::instance().MapRuntime().GeometryOf(templateIndex))return false;
 const auto entry=r.mapHandle;auto admitting=[&]{return Current(r)&&r.phase==Phase::Offer&&r.mapHandle==entry;};
 struct AdmissionScope{Run& run;AdmissionScope(Run& value):run(value){run.entering=true;}~AdmissionScope(){run.entering=false;}} scope(r);
 for(auto& m:r.members)if(!Present(r,m))return false;
 const auto instanceMap=ecs::MapInstances().Create(ecs::MapWorld::instance().MapRuntime().Find(templateIndex));const int instance=instanceMap.index;
 if(!instance)return false;if(!admitting()){ecs::MapInstances().Retire(instanceMap.map);return false;}
 const auto start=Global(instance,route.front()),end=Global(instance,route.back());
 const auto cart=Spawn(20042,instanceMap.map,instance,start.first,start.second,r.id,1,r.owner);
 const auto giver=admitting()?Spawn(20042,instanceMap.map,instance,start.first+300,start.second,r.id,3,r.owner):entt::null;
 const auto receiver=admitting()?Spawn(20015,instanceMap.map,instance,end.first+300,end.second,r.id,3,r.owner):entt::null;
 auto abort=[&]{DestroyOwned(r,cart);DestroyOwned(r,giver);DestroyOwned(r,receiver);ecs::MapInstances().Retire(instanceMap.map);return false;};
 if(!admitting()||!MapCurrent(instanceMap.map)||!Valid(cart)||!Valid(giver)||!Valid(receiver))return abort();
 auto viewers=std::move(r.viewers);r.viewers.clear();for(auto pid:viewers){auto p=P::FindByPlayerID(pid);if(!Frame(r,p,"cv_end %u",r.id)||!admitting())return abort();}
 r.map=instance;r.privateMap=true;r.mapHandle=instanceMap.map;r.cart=cart;r.giver=giver;r.receiver=receiver;r.x=start.first;r.y=start.second;
 auto next=Global(instance,route[6]);r.vehicle.yaw=std::atan2(float(next.first-start.first),float(start.second-next.second))*180/float(M_PI);
 SetPhase(r,Phase::Waiting);
 for(size_t i=0;i<r.members.size();i++){if(!Current(r)||r.phase!=Phase::Waiting)return false;auto& m=r.members[i];auto p=Player(m);if(!Valid(p)){Fail(r,"CV_GROUP_PRESENT");return false;}m.entering=true;m.missing=Now();
  const int oldMap=P::GetMapIndex(p),oldX=P::GetX(p),oldY=P::GetY(p);
  P::SetQuestFlag(p,"caravan_food.return_map",oldMap);if(!Current(r)||!Valid(p))return false;
  P::SetQuestFlag(p,"caravan_food.return_x",oldX);if(!Current(r)||!Valid(p))return false;
  P::SetQuestFlag(p,"caravan_food.return_y",oldY);if(!Current(r)||!Valid(p))return false;
  M::SaveExitLocation(p);if(!Current(r)||!Valid(p))return false;
  if(!M::WarpSet(p,start.first+500+int(i)*150,start.second,instance)){Fail(r,"CV_UNAVAILABLE");return false;}
 }
 if(!Current(r))return false;LOG_INFO("CARAVAN_INSTANCE_ENTER run={} map={} members={}",r.id,instance,r.members.size());return true;
}
void Board(Run& r){const auto phase=r.phase;for(size_t i=0;i<r.members.size();i++){if(!Current(r)||r.phase!=phase)return;auto& m=r.members[i];auto p=Player(m);if(!Valid(p)||m.mode<0||m.missing||OtherRider(p,r))continue;
 (void)State::AttachRider(g_registry,p,r.id,r.owner);if(!Current(r)||r.phase!=phase||!SameRider(p,r))return;
 M::Stop(p);if(!Current(r)||r.phase!=phase||!SameRider(p,r))return;m.mode=int(i);m.seatChanged=get_dword_time();m.x=i==1?-.55f:i==2?.55f:0;m.z=i==0?1.05f:-1.7f;
}}
void SyncRiders(Run& r){const auto phase=r.phase;float yaw=r.vehicle.yaw*float(M_PI)/180;for(auto& m:r.members){if(!Current(r)||r.phase!=phase)return;auto p=Player(m);if(!SameRider(p,r)||P::GetMapIndex(p)!=r.map)continue;
 float ox=m.mode==0?0:m.x,oz=m.mode==0?1.05f:m.z;int x=int(r.x+(std::cos(yaw)*ox+std::sin(yaw)*oz)*100),y=int(r.y+(std::sin(yaw)*ox-std::cos(yaw)*oz)*100);
 M::Sync(p,x,y);if(!Current(r)||r.phase!=phase)return;if(SameRider(p,r))NetworkSyncSystem::BroadcastSyncPacket(g_registry,p);
}}
bool Travelling(const Run& r){return Current(r)&&r.phase==Phase::Travelling;}
bool EnemyCurrent(const Run& r,entt::entity e){const auto* actor=Valid(e)?g_registry.try_get<Actor>(e):nullptr;return Travelling(r)&&actor&&actor->owner==r.owner&&P::GetMapIndex(e)==r.map&&!CombatSystem::IsDead(e);}
bool ConfigureEnemy(Run& r,entt::entity e,bool special){if(!EnemyCurrent(r,e))return false;auto proto=g_registry.get<Actor>(e).prototype;auto player=Player(r.members.front());if(!proto||!Valid(player)){DestroyOwned(r,e);return false;}auto& t=proto->m_table;
 t.bLevel=std::clamp(ecs::PointSystem::GetLevel(player),5,150);const auto hp=ecs::PointSystem::GetMaxHP(player);
 t.dwMaxHP=std::clamp<uint64_t>(special?hp:hp/2,special?800:300,special&&P::GetRaceNum(e)==691?100000:50000);
 if(!special)t.wDef=t.bLevel/2;t.dwDamageRange[0]=20;t.dwDamageRange[1]=40;t.sMovingSpeed=180;r.enemies.push_back(e);
 P::SetProto(e,proto.get());if(!EnemyCurrent(r,e)){DestroyOwned(r,e);return false;}
 ecs::PointSystem::Compute(e);if(!EnemyCurrent(r,e)){DestroyOwned(r,e);return false;}
 P::SetHP(e,t.dwMaxHP);return EnemyCurrent(r,e);
}
void Wave(Run& r){if(!Travelling(r)||r.enemies.size()>=size_t(BanditLimit(int(r.members.size()))))return;auto target=route[std::min(route.size()-1,r.waypoint+15)];auto pos=Global(r.map,target);
 for(int i=0;i<int(r.members.size())+1;i++){if(!Travelling(r)||r.enemies.size()>=size_t(BanditLimit(int(r.members.size()))))break;int x=pos.first+(i%2?500:-500),y=pos.second+(i/2)*300;if(!Walk(r.mapHandle,r.map,x,y))continue;
  auto e=Spawn(Encounter::Pursuers[(Now()/15+i)%Encounter::Pursuers.size()],r.mapHandle,r.map,x,y,r.id,2,r.owner);if(Valid(e))ConfigureEnemy(r,e,false);
 }}
entt::entity Special(Run& r,uint32_t race,int x,int y){if(!Travelling(r))return entt::null;auto e=Spawn(race,r.mapHandle,r.map,x,y,r.id,2,r.owner);return Valid(e)&&ConfigureEnemy(r,e,true)?e:entt::null;}
void Thrower(Run& r,int x,int y,uint32_t now){auto e=Special(r,657,x,y);if(!Valid(e))return;auto& a=g_registry.get<Actor>(e);a.boardMode=5;a.moveAt=now;a.expires=now+28000;a.fromX=x;a.fromY=y;}
template<class Action> bool CartStep(Run& r,Action&& action){const auto phase=r.phase;const auto cart=r.cart;auto ours=[&]{const auto* actor=Valid(cart)?g_registry.try_get<Actor>(cart):nullptr;return Current(r)&&r.phase==phase&&r.cart==cart&&actor&&actor->owner==r.owner&&P::GetMapIndex(cart)==r.map;};if(!ours())return false;action();return ours();}
template<class Action> bool EnemyStep(Run& r,entt::entity e,Action&& action){if(!EnemyCurrent(r,e))return false;action();return EnemyCurrent(r,e);}
void Encounters(Run& r,uint32_t now){if(!Travelling(r))return;
 r.hazards.erase(std::remove_if(r.hazards.begin(),r.hazards.end(),[now](const auto& h){return h.Expired(now);}),r.hazards.end());
 for(size_t i=0;i<r.hazards.size();i++)if(r.hazards[i].TryHit(now,r.x*.01f,r.y*.01f)){r.vehicle.hp=std::max(0,r.vehicle.hp-850);r.vehicle.speed*=.55f;RunNotice(r,"CV_OBSTACLE_HIT");if(!Travelling(r))return;}
 if(Encounter::Due(r.encounter,float(r.waypoint)/float(route.size()-1))){
  unsigned stage=r.encounter++;size_t centerIndex=std::min(route.size()-1,r.waypoint+28);auto center=Global(r.map,route[centerIndex]),forward=Global(r.map,route[std::min(route.size()-1,centerIndex+6)]);float yaw=std::atan2(float(forward.first-center.first),float(center.second-forward.second));
  if(Encounter::CanyonStage(stage)){RunNotice(r,"CV_CANYON_AMBUSH");if(!Travelling(r))return;int side=stage==1?-1:1;int x=center.first+int(std::cos(yaw)*side*750),y=center.second+int(std::sin(yaw)*side*750);auto e=Special(r,side<0?655:656,x,y);if(EnemyCurrent(r,e)){auto& actor=g_registry.get<Actor>(e);actor.boardMode=3;actor.deckSlot=0;actor.moveAt=now;actor.expires=now+20000;actor.fromX=x;actor.fromY=y;}
   // One jumper and one thrower on opposite shoulders of the road.
   Thrower(r,center.first-int(std::cos(yaw)*side*450),center.second-int(std::sin(yaw)*side*450),now);RunNotice(r,"CV_ROCK_WARNING");}
  else if(stage==2){RunNotice(r,"CV_WARLORD");Special(r,691,center.first,center.second);}
  else{RunNotice(r,"CV_ROCK_WARNING");if(!Travelling(r))return;if(stage==4){RunNotice(r,"CV_WARLORD");Special(r,691,center.first,center.second);}int side=stage==0?1:-1;Thrower(r,center.first+int(std::cos(yaw)*side*700),center.second+int(std::sin(yaw)*side*700),now);}
 }
 if(!Travelling(r))return;const auto enemies=r.enemies;int aboard=0;bool used[Encounter::MaxBoarders]={};
 for(auto e:enemies)if(EnemyCurrent(r,e)){const auto& actor=g_registry.get<Actor>(e);if(actor.boardMode==1||actor.boardMode==2||actor.boardMode==4){aboard++;if(actor.deckSlot>=0&&actor.deckSlot<Encounter::MaxBoarders)used[actor.deckSlot]=true;}}
 for(auto e:enemies){if(!Travelling(r))return;if(!EnemyCurrent(r,e))continue;auto actor=g_registry.get<Actor>(e);const float distance=Distance(e,r.cart);
  if(actor.boardMode==3||actor.boardMode==5){
   if(P::GetRaceNum(e)==657){if(int32_t(now-actor.expires)>=0){g_registry.get<Actor>(e).boardMode=0;continue;}
    if(int32_t(now-actor.attackAt)>=0&&distance<48&&r.hazards.size()<5){g_registry.get<Actor>(e).attackAt=now+6500;
     if(!EnemyStep(r,e,[&]{M::SetRotationToXY(e,int(r.x),int(r.y));})||!EnemyStep(r,e,[&]{M::SendMovePacket(e,FUNC_ATTACK,0,P::GetX(e),P::GetY(e),0);}))return;
     size_t impactIndex=r.waypoint;float ahead=0;while(impactIndex+1<route.size()&&ahead<Encounter::ImpactLeadMetres(r.vehicle.speed)){ahead+=std::hypot(float(route[impactIndex+1].x-route[impactIndex].x),float(route[impactIndex+1].y-route[impactIndex].y));impactIndex++;}
     auto point=Global(r.map,route[impactIndex]);float angle=r.vehicle.yaw*float(M_PI)/180;float side=Encounter::ImpactLane(r.nextHazard);int x=point.first+int(std::cos(angle)*side*100),y=point.second+int(std::sin(angle)*side*100);
     if(Landing(r.mapHandle,r.map,x,y))r.hazards.push_back({r.nextHazard++,now,x*.01f,y*.01f,P::GetX(e)*.01f,P::GetY(e)*.01f,false});}
    continue;
   }
   if(distance>11){if(int32_t(now-actor.expires)>=0){g_registry.get<Actor>(e).boardMode=0;}else continue;}
   else if(aboard<Encounter::MaxBoarders&&Encounter::BoardingReady(now,r.nextBoardAt)){int slot=0;while(slot<Encounter::MaxBoarders&&used[slot])slot++;auto& value=g_registry.get<Actor>(e);value.deckSlot=slot;used[slot]=true;aboard++;value.boardMode=4;value.moveAt=now;r.nextBoardAt=now+Encounter::BoardingCooldownMs;
    if(!EnemyStep(r,e,[&]{M::Stop(e);}))return;RunNotice(r,"CV_BOARDERS");if(!EnemyCurrent(r,e))return;}
   else continue;
  }
  actor=g_registry.get<Actor>(e);
  if(actor.boardMode==0&&Encounter::BoardingReady(now,r.nextBoardAt)&&Encounter::Boardable(true,true,distance,aboard)&&P::GetRaceNum(e)!=654&&P::GetRaceNum(e)!=691){int slot=0;while(slot<Encounter::MaxBoarders&&used[slot])slot++;auto& value=g_registry.get<Actor>(e);value.deckSlot=slot;used[slot]=true;aboard++;value.boardMode=1;value.moveAt=now;r.nextBoardAt=now+Encounter::BoardingCooldownMs;value.fromX=P::GetX(e);value.fromY=P::GetY(e);
   if(!EnemyStep(r,e,[&]{M::Stop(e);}))return;RunNotice(r,"CV_BOARDERS");if(!EnemyCurrent(r,e))return;}
  actor=g_registry.get<Actor>(e);
  if(actor.boardMode==1||actor.boardMode==2||actor.boardMode==4){float duration=actor.boardMode==4?Encounter::LeapSeconds:Encounter::ClimbSeconds;if(actor.boardMode!=2&&now-actor.moveAt>=uint32_t(duration*1000)){auto& value=g_registry.get<Actor>(e);value.boardMode=2;value.moveAt=now;}
   float angle=r.vehicle.yaw*float(M_PI)/180,x=Encounter::DeckX(actor.deckSlot),z=Encounter::DeckZ(actor.deckSlot);
   if(!EnemyStep(r,e,[&]{M::Sync(e,int(r.x+(std::cos(angle)*x+std::sin(angle)*z)*100),int(r.y+(std::sin(angle)*x-std::cos(angle)*z)*100));})||!EnemyStep(r,e,[&]{NetworkSyncSystem::BroadcastSyncPacket(g_registry,e);}))return;
   actor=g_registry.get<Actor>(e);if(actor.boardMode==2&&int32_t(now-actor.attackAt)>=0){g_registry.get<Actor>(e).attackAt=now+1700;
    if(!EnemyStep(r,e,[&]{M::SetRotation(e,r.vehicle.yaw+180);})||!EnemyStep(r,e,[&]{M::SendMovePacket(e,FUNC_ATTACK,0,P::GetX(e),P::GetY(e),0);}))return;r.vehicle.hp=std::max(0,r.vehicle.hp-65);}
  }
 }
}
}
bool Locked(entt::entity p){const auto* rider=Valid(p)?g_registry.try_get<Rider>(p):nullptr;const auto* run=rider?runs.Find(rider->owner):nullptr;return run&&Current(*run)&&run->id==rider->run;}
bool Defending(entt::entity p){if(!Locked(p))return false;auto* r=runs.Find(g_registry.get<Rider>(p).owner);auto* m=Participant(*r,P::GetPlayerID(p));return m&&r->phase==Phase::Travelling&&m->mode==3&&get_dword_time()-m->seatChanged>=1200;}
const CMob* Prototype(entt::entity e){auto* a=Valid(e)?g_registry.try_get<Actor>(e):nullptr;return a&&a->prototype?a->prototype.get():nullptr;}
bool AllowCombat(entt::entity attacker,entt::entity victim){
 if(Locked(victim))return false;
 for(auto pair:{std::pair{attacker,victim},std::pair{victim,attacker}})if(Valid(pair.first))if(auto* a=g_registry.try_get<Actor>(pair.first)){
  if(a->role!=2)return false;auto* run=runs.Find(a->owner);if(!run||!Current(*run)||run->phase!=Phase::Travelling)return false;
  if(!Valid(pair.second))return false;auto* id=g_registry.try_get<ecs::PlayerID>(pair.second);if(!id)return false;auto* m=Participant(*run,id->pid);if(!m||m->mode<3)return false;
 }
 if(Locked(attacker)){auto* r=runs.Find(g_registry.get<Rider>(attacker).owner);auto* m=Participant(*r,P::GetPlayerID(attacker));if(!m||r->phase!=Phase::Travelling||m->mode<3)return false;}
 return true;
}
bool Click(entt::entity p,entt::entity npc){Mutable();if(!loaded)Load();if(!enabled||!Valid(p)||!Valid(npc)||P::GetRaceNum(npc)!=20042||P::GetMapIndex(npc)!=P::GetMapIndex(p))return false;
 auto* region=Region(P::GetMapIndex(p));if(!region||region->name!=entryMap||P::GetMapIndex(p)>=10000)return false;
 if(!P::IsPC(p)||CombatSystem::IsDead(p)||Distance(p,npc)>5)return true;
 auto pid=P::GetPlayerID(p);if(auto* existing=For(pid)){auto lease=runs.Acquire(existing->owner);if(lease)Send(*lease,true);return true;}
 if(P::GetQuestFlag(p,"caravan_food.completed")){Notice(p,"CV_ALREADY_DONE");return true;}
 if(runs.Size()>=size_t(maxRuns)||!ecs::MapWorld::instance().MapRuntime().GeometryOf(templateIndex)){Notice(p,"CV_UNAVAILABLE");return true;}
 Run r;r.leader=pid;r.map=P::GetMapIndex(p);r.mapHandle=ecs::MapWorld::instance().MapRuntime().Find(r.map);if(!MapCurrent(r))return true;r.giver=npc;r.started=r.changed=Now();r.changedTick=get_dword_time();r.id=std::random_device{}();while(!r.id||runs.Find(r.id))r.id=std::random_device{}();
 auto party=PartySystem::GetCharacterParty(p);auto* state=PartySystem::Find(party);
 if(state){if(state->leaderPID!=pid){Notice(p,"CV_LEADER_ONLY");return true;}if(state->members.size()>3){Notice(p,"CV_GROUP_LIMIT");return true;}
  for(auto& [memberId,row]:state->members){if(For(memberId)){Notice(p,"CV_MEMBER_BUSY");return true;}auto member=P::FindByPlayerID(memberId);if(!Valid(member)||!P::GetDesc(member)||P::GetMapIndex(member)!=r.map||CombatSystem::IsDead(member)){Notice(p,"CV_GROUP_PRESENT");return true;}r.members.push_back(Member{memberId});}
 }else r.members.push_back(Member{pid});
 std::stable_sort(r.members.begin(),r.members.end(),[pid](auto& a,auto& b){return a.pid==pid&&b.pid!=pid;});r.x=P::GetX(npc);r.y=P::GetY(npc);
 const auto owner=runs.Create(std::move(r));auto lease=runs.Acquire(owner);if(lease)Send(*lease,true);return true;
}
void Command(entt::entity p,const char* args){Mutable();if(!loaded)Load();if(!enabled||!Valid(p)||!P::IsPC(p))return;std::istringstream in(args?args:"");std::string action;uint32_t id=0;in>>action;
 if(action=="reset"&&P::GetGMLevel(p)>=GM_LOW_WIZARD){auto* r=For(P::GetPlayerID(p));if(r){auto owner=r->owner;runs.Close(owner,Retire);}if(Valid(p))P::SetQuestFlag(p,"caravan_food.completed",0);Notice(p,"CV_RESET");return;}
 if(action=="setup"&&P::GetGMLevel(p)>=GM_LOW_WIZARD){auto* region=ecs::MapWorld::instance().MapRuntime().Metadata().Region(P::GetMapIndex(p));if(region&&region->name=="metin2_map_main_razor93")EnsureFixtures(P::GetMapIndex(p));return;}
 if(action=="start"&&P::GetGMLevel(p)>=GM_LOW_WIZARD){auto* region=Region(P::GetMapIndex(p));if(region&&region->name==entryMap&&P::GetMapIndex(p)<10000&&!For(P::GetPlayerID(p))){const int map=P::GetMapIndex(p);const auto handle=ecs::MapWorld::instance().MapRuntime().Find(map);EnsureFixtures(map);if(!Valid(p)||P::GetMapIndex(p)!=map||!MapCurrent(handle))return;auto pos=Global(map,entryPosition);M::WarpSet(p,pos.first+500,pos.second,0);}return;}
 in>>id;auto lease=runs.Acquire(id);if(!lease||!Current(*lease))return;auto& r=*lease;auto* m=Participant(r,P::GetPlayerID(p));if(!m||m->released||m->mode<0)return;
 if(action=="cancel"){Fail(r,"CV_CANCELLED");return;}
 if(r.phase==Phase::Offer&&m->pid==r.leader){if(action=="later"){SetPhase(r,Phase::Later);Send(r,true);return;}if(action=="decline"){SetPhase(r,Phase::Declined);Send(r,true);return;}
  if(action=="accept"){if(r.entering)return;if(!EnterForest(r)){if(!Current(r))return;Notice(p,"CV_GROUP_PRESENT");if(r.privateMap)Fail(r,"CV_UNAVAILABLE");}Send(r,true);}return;}
 if(action=="ready"&&(r.phase==Phase::Waiting||r.phase==Phase::Countdown)){m->ready=Present(r,*m);Send(r,true);return;}
 if(r.phase!=Phase::Travelling||!Locked(p))return;
 if(action=="seat"){
  if(get_dword_time()-m->seatChanged<1200)return;m->seatChanged=get_dword_time();
  if(m->mode<3){m->mode=3;m->x=m->x<0?-.7f:.7f;m->z=-.5f;r.throttle=.4f;}
  else{for(int seat=0;seat<3;seat++){bool occupied=false;for(auto& other:r.members)if(&other!=m&&other.mode==seat)occupied=true;if(!occupied){m->mode=seat;m->x=seat==1?-.55f:seat==2?.55f:0;m->z=seat==0?1.05f:-1.7f;break;}}}
  Send(r,true);return;
 }
 if(action=="input"){uint32_t now=get_dword_time();if(now-m->lastInput<80||now-m->seatChanged<1200)return;m->lastInput=now;float a=0,b=0;in>>a>>b;if(!std::isfinite(a)||!std::isfinite(b))return;
  if(m->mode==0){r.throttle=std::clamp(a,0.f,1.f);r.steer=std::clamp(b,-1.f,1.f);}else if(m->mode==3){m->x=std::clamp(m->x+std::clamp(a,-1.f,1.f)*.14f,-.7f,.7f);m->z=std::clamp(m->z+std::clamp(b,-1.f,1.f)*.14f,-1.6f,.3f);}
 }
}
void Tick(){Mutable();static bool ticking=false;if(ticking)return;struct TickScope{bool& flag;TickScope(bool& value):flag(value){flag=true;}~TickScope(){flag=false;}} scope(ticking);if(!loaded)Load();if(!enabled)return;auto now=get_dword_time();if(now-previous<200)return;float dt=std::min(.25f,(now-previous)*.001f);previous=now;
 ValidateInstances();if(!enabled)return;
 std::vector<entt::entity> fixtureOwners;for(auto owner:g_registry.view<State::Fixture>())fixtureOwners.push_back(owner);
 for(auto owner:fixtureOwners){const auto* record=Valid(owner)?g_registry.try_get<State::Fixture>(owner):nullptr;if(!record)continue;const auto fixture=*record;
  if(!MapCurrent(fixture.map)||(!fixture.spawning&&!Valid(fixture.giver))){g_registry.destroy(owner);Destroy(fixture.giver);}}
 std::vector<entt::entity> activePlayers;for(auto p:g_registry.view<ecs::PlayerID>())activePlayers.push_back(p);
 for(auto p:activePlayers){if(!Valid(p)||!P::GetDesc(p)||!ecs::SpatialService::Owner(g_registry,p))continue;int map=P::GetMapIndex(p);auto* region=Region(map);if(region&&region->name==entryMap&&map<10000)EnsureFixtures(map);
  if(!Valid(p))continue;map=P::GetMapIndex(p);if(InForest(map)){auto* run=For(P::GetPlayerID(p));auto* member=run?Participant(*run,P::GetPlayerID(p)):nullptr;if(!run||!Admitted(map,run->map,run->privateMap,member!=nullptr,member&&member->released))ReturnHome(p);}else g_registry.remove<State::ReturnRetry>(p);
 }
 for(auto owner:runs.Snapshot()){auto lease=runs.Acquire(owner);if(!lease)continue;auto& r=*lease;if(!Current(r)){runs.Close(r.owner,Retire);continue;}
  auto update=[&]() -> bool {bool remove=false;
  if(Now()-r.started>1800&&r.phase!=Phase::Failed)Fail(r,"CV_TIMEOUT");
  int alive=0;for(auto& m:r.members){if(!Current(r))return false;auto p=Player(m);bool valid=Valid(p)&&P::GetDesc(p)&&P::GetMapIndex(p)==r.map&&!CombatSystem::IsDead(p);
   if(m.entering){if(valid)m.entering=false;else if(Now()-r.changed<60)continue;else{m.entering=false;Fail(r,"CV_GROUP_PRESENT");}}
   if(!valid&&Valid(p)&&(P::GetMapIndex(p)!=r.map||CombatSystem::IsDead(p))){CleanupMember(r,m);if(!Current(r))return false;m.mode=-1;}
   if(valid&&m.mode>=0&&!m.released){alive++;if(m.missing&&r.phase==Phase::Travelling&&!OtherRider(p,r))(void)State::AttachRider(g_registry,p,r.id,r.owner);if(!Current(r))return false;m.missing=0;}else{if(!m.missing)m.missing=Now();if(Valid(p))if(auto* rider=g_registry.try_get<Rider>(p);rider&&rider->owner==r.owner)g_registry.remove<Rider>(p);if(r.phase==Phase::Travelling&&Now()-m.missing>30){m.ready=false;m.mode=-1;CleanupMember(r,m);}}
  }
  if(!Current(r))return false;bool reconnecting=false;for(auto& member:r.members)if(member.entering||(member.missing&&Now()-member.missing<=30))reconnecting=true;
  if(!alive&&!reconnecting&&r.phase!=Phase::Failed)Fail(r,"CV_NO_PLAYERS");
  if(!Current(r))return false;if(r.phase==Phase::Offer){if(Now()-r.changed>120)remove=true;}
  else if(r.phase==Phase::Waiting||r.phase==Phase::Countdown){int ready=0;bool present=true;for(auto& m:r.members){bool here=Present(r,m);if(!here)m.ready=false;present&=here;if(m.ready)ready++;}
   bool all=ReadyToStart(int(r.members.size()),ready,present);if(r.phase==Phase::Waiting&&all)SetPhase(r,Phase::Countdown);else if(r.phase==Phase::Countdown&&!all)SetPhase(r,Phase::Waiting);
   else if(r.phase==Phase::Countdown&&Now()-r.changed>=3){if(!Valid(r.cart)){Fail(r,"CV_UNAVAILABLE");}else{Board(r);if(!Current(r)||r.phase!=Phase::Countdown)return false;SetPhase(r,Phase::Loading);}}
  }else if(r.phase==Phase::Loading){SyncRiders(r);if(!Current(r)||r.phase!=Phase::Loading)return false;if(Now()-r.changed>=DialogueTiming::LoadingEnd){SetPhase(r,Phase::Travelling);r.lastWave=Now();}}
  else if(r.phase==Phase::Travelling){
   if(!Valid(r.cart))Fail(r,"CV_DESTROYED");else{
    bool assembled=true;for(auto& member:r.members)if(member.mode>=0&&member.missing)assembled=false;
    auto goal=Global(r.map,route.back());if(std::hypot(r.x-goal.first,r.y-goal.second)<=2000&&assembled){SetPhase(r,Phase::Arrival);Board(r);if(!Current(r)||r.phase!=Phase::Arrival)return false;DespawnEnemies(r);}
    else{
     size_t closest=r.waypoint;float best=1e20f;for(size_t index=r.waypoint>2?r.waypoint-2:0;index<std::min(route.size(),r.waypoint+15);index++){auto pt=Global(r.map,route[index]);float distance=std::hypot(r.x-pt.first,r.y-pt.second);if(distance<best){best=distance;closest=index;}}r.waypoint=std::max(r.waypoint,closest);
     auto* region=Region(r.map);if(!region){Fail(r,"CV_UNAVAILABLE");return false;}float desired=RoadHeading(route,r.waypoint,(r.x-region->MinX())*.01f,(r.y-region->MinY())*.01f,r.vehicle.speed);bool driver=false;for(auto& m:r.members)if(m.mode==0&&Valid(Player(m))&&!CombatSystem::IsDead(Player(m)))driver=true;
     r.vehicle.Step(dt,r.throttle,desired+(driver?r.steer*24:0),driver);float angle=r.vehicle.yaw*float(M_PI)/180;float nx=r.x+std::sin(angle)*r.vehicle.speed*dt*100,ny=r.y-std::cos(angle)*r.vehicle.speed*dt*100;
     if(Walk(r.mapHandle,r.map,int(nx),int(ny))){r.x=nx;r.y=ny;if(!CartStep(r,[&]{M::Sync(r.cart,int(nx),int(ny));})||!CartStep(r,[&]{M::SetRotation(r.cart,r.vehicle.yaw);})||!CartStep(r,[&]{NetworkSyncSystem::BroadcastSyncPacket(g_registry,r.cart);}))return false;}else{r.vehicle.speed=0;r.steer=0;}
     SyncRiders(r);if(!Travelling(r))return false;if(r.vehicle.cargoLost)Fail(r,"CV_CARGO_LOST");
     if(!Travelling(r))return false;
     if(Now()-r.lastWave>=15){r.lastWave=Now();Wave(r);}if(!Travelling(r))return false;
     r.enemies.erase(std::remove_if(r.enemies.begin(),r.enemies.end(),[](auto e){return !Valid(e)||CombatSystem::IsDead(e);}),r.enemies.end());
     Encounters(r,now);if(!Travelling(r))return false;
     const auto enemies=r.enemies;for(auto e:enemies){if(!Travelling(r))return false;if(!EnemyCurrent(r,e)||g_registry.get<Actor>(e).boardMode)continue;bool archer=P::GetRaceNum(e)==654;float side=(P::GetPacketVID(e)%2?1.f:-1.f)*(archer?3.5f:2.1f),offset=float(P::GetPacketVID(e)%3)-1;float angle=r.vehicle.yaw*float(M_PI)/180;
      int tx=int(r.x+(std::cos(angle)*side+std::sin(angle)*offset)*100),ty=int(r.y+(std::sin(angle)*side-std::cos(angle)*offset)*100);const auto actor=g_registry.get<Actor>(e);
      if(std::hypot(float(P::GetX(e)-tx),float(P::GetY(e)-ty))>120){if(!Walk(r.mapHandle,r.map,tx,ty))continue;bool going=false;if(!EnemyStep(r,e,[&]{going=M::Goto(e,tx,ty);}))return false;if(!going)continue;if(!EnemyStep(r,e,[&]{M::SendMovePacket(e,FUNC_WAIT,0,0,0,0);}))return false;}
      else if(int32_t(now-actor.attackAt)>=0){g_registry.get<Actor>(e).attackAt=now+(archer?1600:1000);if(!EnemyStep(r,e,[&]{M::Stop(e);})||!EnemyStep(r,e,[&]{M::SetRotationToXY(e,int(r.x),int(r.y));})||!EnemyStep(r,e,[&]{M::SendMovePacket(e,FUNC_ATTACK,0,P::GetX(e),P::GetY(e),0);}))return false;
       if(archer)for(auto pid:r.viewers){auto viewer=P::FindByPlayerID(pid);if(Valid(viewer))if(!Frame(r,viewer,"cv_shot %u %u",r.id,P::GetPacketVID(e)))return false;}
       r.vehicle.hp=std::max(0,r.vehicle.hp-(25+int(r.members.size())*8));}
     }
     if(r.vehicle.hp<=0)Fail(r,"CV_DESTROYED");
    }
   }
  }else if(r.phase==Phase::Arrival){
   if(r.arrivalStage==0){auto goal=Global(r.map,route.back());
    if(std::hypot(r.x-goal.first,r.y-goal.second)<=300){r.arrivalStage=1;r.vehicle.speed=0;r.changed=Now();r.changedTick=now;}
    else if(Now()-r.changed>30)Fail(r,"CV_UNAVAILABLE");
    else{size_t closest=r.waypoint;float best=1e20f;for(size_t index=r.waypoint>2?r.waypoint-2:0;index<std::min(route.size(),r.waypoint+15);index++){auto point=Global(r.map,route[index]);float distance=std::hypot(r.x-point.first,r.y-point.second);if(distance<best){best=distance;closest=index;}}r.waypoint=std::max(r.waypoint,closest);
     auto* region=Region(r.map);if(!region){Fail(r,"CV_UNAVAILABLE");return false;}float desired=RoadHeading(route,r.waypoint,(r.x-region->MinX())*.01f,(r.y-region->MinY())*.01f,r.vehicle.speed);r.vehicle.Step(dt,0,desired,false);float angle=r.vehicle.yaw*float(M_PI)/180,nx=r.x+std::sin(angle)*r.vehicle.speed*dt*100,ny=r.y-std::cos(angle)*r.vehicle.speed*dt*100;
     if(Walk(r.mapHandle,r.map,int(nx),int(ny))){r.x=nx;r.y=ny;if(!CartStep(r,[&]{M::Sync(r.cart,int(nx),int(ny));})||!CartStep(r,[&]{M::SetRotation(r.cart,r.vehicle.yaw);})||!CartStep(r,[&]{NetworkSyncSystem::BroadcastSyncPacket(g_registry,r.cart);}))return false;}else r.vehicle.speed=0;SyncRiders(r);if(!Current(r)||r.phase!=Phase::Arrival)return false;
    }
   }else if(Now()-r.changed>=DialogueTiming::ArrivalEnd){for(auto& m:r.members){if(!Current(r)||r.phase!=Phase::Arrival)return false;auto p=Player(m);if(Valid(p)&&m.mode>=0&&!m.missing&&P::GetMapIndex(p)==r.map){P::SetQuestFlag(p,"caravan_food.completed",1);if(!Current(r)||r.phase!=Phase::Arrival)return false;if(!Frame(r,p,"cv_notice %s","CV_COMPLETE"))return false;}CleanupMember(r,m);}SetPhase(r,Phase::Complete);}}
  else if(r.phase==Phase::Failed){if(Now()-r.changed>=6)for(auto& m:r.members){if(!Current(r))return false;CleanupMember(r,m);}if(Now()-r.changed>=150)remove=true;}
  else if(r.phase==Phase::Complete||r.phase==Phase::Later||r.phase==Phase::Declined){float duration=r.phase==Phase::Declined?DialogueTiming::DeclineEnd:r.phase==Phase::Later?DialogueTiming::LaterEnd:8.f;if(Now()-r.changed>=duration)remove=true;}
  return remove;};
  const bool remove=update();if(remove||!Current(r)){runs.Close(r.owner,Retire);}else Send(r);
 }
 // WarpSet removes sector membership immediately, but wait for every player to
 // leave logically too. Instance retirement must never disconnect a returning PC.
 std::vector<entt::entity> drains;for(auto owner:g_registry.view<State::Drain>())drains.push_back(owner);
 for(auto owner:drains){const auto* record=Valid(owner)?g_registry.try_get<State::Drain>(owner):nullptr;if(!record)continue;const auto drain=*record;
  if(!ecs::MapInstances().Current(drain.map)){g_registry.destroy(owner);continue;}bool occupied=false;
  std::vector<entt::entity> players;for(auto p:g_registry.view<ecs::PlayerID>())players.push_back(p);
  for(auto p:players){if(!ecs::MapInstances().Current(drain.map))break;if(Valid(p)&&P::GetMapIndex(p)==drain.index){occupied=true;ReturnHome(p);}}
  if(!occupied&&ecs::MapInstances().Current(drain.map))ecs::MapInstances().Retire(drain.map);
  if(Valid(owner)&&(!occupied||!ecs::MapInstances().Current(drain.map)))g_registry.destroy(owner);
 }
}
void OnDeath(entt::entity victim,entt::entity){Mutable();if(!Valid(victim))return;if(auto* actor=g_registry.try_get<Actor>(victim))if(actor->role==1){auto lease=runs.Acquire(actor->owner);if(lease&&Current(*lease))Fail(*lease,"CV_DESTROYED");}}
}
ACMD(do_caravan){CaravanQuest::Command(character,argument);}
