#include "../../SRC/Server/GameServer/story/SpyQuestState.hpp"
#include "../../SRC/Server/GameServer/story/SpyQuestSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace SpyQuest;
using State::Run;using State::RunIndex;using State::Phase;
int checks{};
const ecs::map::Runtime* activeMaps{};
struct World {
 ecs::map::Runtime maps;ecs::map::Bootstrap bootstrap{maps};
 World(){bootstrap.Create(93,93,{0,0,6400,6400,50});activeMaps=&maps;Hooks::mapRuntime=[]{return activeMaps;};}
 ~World(){activeMaps=nullptr;}
};
void Check(bool good,const char* message){++checks;if(!good)throw std::runtime_error(message);}
Run Session(uint32_t pid){Run run;run.map=93;if(activeMaps)run.mapHandle=activeMaps->Find(93);run.pid=pid;run.nonce=pid+123;run.suspicion=35;return run;}
size_t Count(entt::registry& actors){size_t result{};for(auto owner:actors.view<Run>()){(void)owner;++result;}return result;}
void ComponentsAndReconnect(){
 World world;
 entt::registry actors;RunIndex index{actors};const auto controller=index.Create(Session(7));
 auto lease=index.Acquire(7u);Check(lease&&lease.Get()==&actors.get<Run>(controller),"PID directory does not resolve authoritative ECS state");
 auto* stable=lease.Get();lease->phase=Phase::Following;lease->waypoint=14;
 lease->search.emplace(Cell{0,0},Cell{6,0},[](Cell c){return c.y==0&&c.x>=0&&c.x<=6;});
 for(uint32_t pid=20;pid<84;++pid)Check(index.Create(Session(pid))!=entt::null,"pool growth failed");
 Check(index.Find(7u)==stable&&stable->waypoint==14&&stable->search->Step()==RouteSearch::Result::Found,
  "pool growth moved session or lost incremental path state");
 const auto first=actors.create();actors.emplace<ecs::PlayerID>(first,7u);actors.emplace<ecs::TagPC>(first);
 const auto guard=actors.create();actors.emplace<Actor>(guard,Actor{7,0,true,{},controller});
 Check(CanView(actors,guard,first),"owner cannot see active generation's NPC");
 actors.destroy(first);const auto reconnect=actors.create();actors.emplace<ecs::PlayerID>(reconnect,7u);actors.emplace<ecs::TagPC>(reconnect);
 Check(reconnect!=first&&CanView(actors,guard,reconnect)&&index.Find(7u)==stable,"reconnect lost active PID-scoped encounter");
 Check(index.Create(Session(7))==entt::null&&index.Create(Session(0))==entt::null,"duplicate/zero PID accepted");
}
void CloseReentryAndOldRelations(){
 World world;
 entt::registry actors;RunIndex index{actors};const auto controller=index.Create(Session(7));
 const auto player=actors.create();actors.emplace<ecs::PlayerID>(player,7u);actors.emplace<ecs::TagPC>(player);
 const auto guard=actors.create();actors.emplace<Actor>(guard,Actor{7,0,true,{},controller});
 actors.emplace<CinematicLock>(player,controller);Check(Locked(actors,player),"current encounter does not own cinematic lock");
 entt::entity successor{entt::null};int cleanup{};
 {
  auto outer=index.Acquire(controller);auto nested=index.Acquire(7u);
  Check(index.Close(controller,[&](Run& old){
   ++cleanup;Check(old.closing&&index.Find(7u)==nullptr&&actors.valid(controller),"close did not detach PID before external cleanup");
   Check(!CanView(actors,guard,player)&&!Locked(actors,player),"closing controller retained actor/lock authority");
   successor=index.Create(Session(7));Check(successor!=entt::null&&successor!=controller,"cleanup could not admit a generation-distinct successor");
   actors.get<CinematicLock>(player).controller=successor;
   Check(!index.Close(controller,[](Run&){}),"recursive cleanup disposed twice");
  }),"close rejected active owner");
  Check(outer->closing&&nested.Get()==outer.Get()&&actors.valid(controller),"close destroyed state held by an outer operation");
  Check(Locked(actors,player)&&!CanView(actors,guard,player),"old NPC relation/cleanup adopted replacement PID owner");
  Check(index.Snapshot().size()==1&&index.Snapshot().front()==successor,"closing controller stayed in tick snapshot");
 }
 Check(!actors.valid(controller)&&actors.valid(successor)&&cleanup==1,"last lease did not destroy exactly the retired controller");
 Check(!index.Close(controller,[](Run&){}),"stale controller closed current PID generation");
 actors.destroy(successor);const auto recycled=index.Create(Session(7));
 Check(recycled!=successor&&index.Find(7u)->owner==recycled&&!Locked(actors,player),"recycled entity revived old cinematic ownership");
}
void ExceptionsAndTraversal(){
 World world;
 entt::registry actors;RunIndex index{actors};const auto controller=index.Create(Session(7));bool caught{};
 try{auto lease=index.Acquire(controller);index.Close(controller,[](Run&){throw std::runtime_error("leaf");});}
 catch(const std::runtime_error&){caught=true;}
 Check(caught&&!actors.valid(controller)&&index.Size()==0,"throwing cleanup leaked retired state");
 const auto old=index.Create(Session(7));actors.destroy(old);
 Check(!index.Acquire(old)&&index.Find(7u)==nullptr,"directly disposed component retained index authority");
 const auto current=index.Create(Session(7));const auto snapshot=index.Snapshot();size_t visited{};
 for(auto owner:snapshot){auto lease=index.Acquire(owner);if(!lease)continue;++visited;index.Close(owner,[&](Run&){index.Create(Session(8));});}
 Check(current!=old&&visited==1&&index.Size()==1&&index.Find(8u),"callback-created controller joined captured tick or stale ID blocked replacement");
}
struct ConstructAction{
 RunIndex& index;int mode{};bool entered{};entt::entity winner{entt::null};
 void Created(entt::registry& actors,entt::entity owner){
  if(entered)return;entered=true;
  if(mode==0)actors.remove<Run>(owner);
  else if(mode==1)actors.destroy(owner);
  else if(mode==2)winner=index.Create(Session(7));
  else{actors.destroy(owner);winner=index.Create(Session(7));}
 }
};
void ConstructionObservers(){
 World world;
 for(int mode=0;mode<4;++mode){
  entt::registry actors;RunIndex index{actors};ConstructAction action{index,mode};
  entt::scoped_connection observer{actors.on_construct<Run>().connect<&ConstructAction::Created>(action)};
  const auto created=index.Create(Session(7));
  if(mode<2)Check(created==entt::null&&Count(actors)==0&&index.Size()==0&&actors.storage<entt::entity>().free_list()==0,
   "construction removal/disposal left stale index or empty owner");
  else Check(created==entt::null&&action.winner!=entt::null&&index.Find(7u)->owner==action.winner&&Count(actors)==1,
   "construction reentry overwrote published successor or leaked candidate");
 }
}
struct ActorConstructAction {
 int mode{};entt::entity foreign{entt::null};
 void Created(entt::registry& actors,entt::entity entity){
  if(mode==0)actors.remove<Actor>(entity);
  else if(mode==1)actors.destroy(entity);
  else actors.get<Actor>(entity).controller=foreign;
 }
};
void ActorAttachmentAndForeignLock(){
 World world;entt::registry actors;RunIndex index{actors};
 const auto owner=index.Create(Session(7)),foreign=index.Create(Session(8));
 const auto player=actors.create();actors.emplace<ecs::PlayerID>(player,7u);
 Check(ClaimCinematicLock(actors,player,foreign)&&!ClaimCinematicLock(actors,player,owner)&&actors.get<CinematicLock>(player).controller==foreign,
  "scene stole another live controller's lock");
 index.Close(foreign,[](Run&){});
 Check(ClaimCinematicLock(actors,player,owner)&&actors.get<CinematicLock>(player).controller==owner,"stale lock prevented current scene ownership");
 for(int mode=0;mode<3;++mode){
  ActorConstructAction action{mode,index.Create(Session(100u+mode))};
  entt::scoped_connection observer{actors.on_construct<Actor>().connect<&ActorConstructAction::Created>(action)};
  const auto npc=actors.create();const Actor relation{7,0,false,{},owner};actors.storage<Actor>().push(npc,&relation);
  int disposed{};DiscardActorCandidate(actors,npc,owner,7,[&](entt::entity candidate){++disposed;actors.destroy(candidate);});
  Check(mode<2?!actors.valid(npc)&&disposed==(mode==0?1:0):actors.valid(npc)&&disposed==0&&actors.get<Actor>(npc).controller==action.foreign,
   "failed actor attachment leaked missing relation or destroyed foreign replacement");
 }
}
void InlineMapAuthority(){
 World world;entt::registry actors;RunIndex index{actors};const auto owner=index.Create(Session(7));
 const auto player=actors.create();actors.emplace<ecs::PlayerID>(player,7u);
 const auto guard=actors.create();actors.emplace<Actor>(guard,Actor{7,0,true,{},owner});
 Check(ClaimCinematicLock(actors,player,owner)&&CanView(actors,guard,player),"live controller lost map-bound authority");
 const auto original=world.maps.Find(93);Check(world.maps.BeginDrain(original),"inline map authority drain failed");
 Check(!CanView(actors,guard,player)&&!Locked(actors,player)&&!ActorCurrent(actors,actors.get<Actor>(guard)),"draining map retained visibility/combat/cinematic authority until Tick");
 Check(world.bootstrap.Retire(original),"inline map authority retirement failed");const auto replacement=world.bootstrap.Create(93,93,{0,0,6400,6400,50});
 Check(!CanView(actors,guard,player)&&!Locked(actors,player),"same-index successor revived stale inline authority");
 actors.get<Run>(owner).mapHandle=replacement.map;Check(CanView(actors,guard,player)&&Locked(actors,player),"active map generation incorrectly rejected");
 activeMaps=nullptr;Check(!CanView(actors,guard,player)&&!Locked(actors,player),"missing world provider did not fail closed");
}
void MapAndRouteGenerations(){
 ecs::map::Runtime maps,foreign;ecs::map::Bootstrap bootstrap{maps},other{foreign};
 const ecs::map::Geometry geometry{0,0,6400,6400,50};
 const auto source=bootstrap.Create(93,93,geometry),foreignMap=other.Create(93,93,geometry);
 Run run=Session(7);run.map=93;run.mapHandle=source.map;
 Check(State::MapCurrent(maps,run)&&!State::MapCurrent(foreign,run),"map rule ignored runtime world identity");
 auto captured=run;RouteSearch search({0,0},{6,0},[&maps,captured](Cell c){return State::MapCurrent(maps,captured)&&c.y==0&&c.x>=0&&c.x<=6;});
 Check(search.Step(1)==RouteSearch::Result::Searching,"incremental search fixture completed too early");
 Check(maps.BeginDrain(source.map)&&!State::MapCurrent(maps,run),"draining map retained story authority");
 Check(bootstrap.Retire(source.map),"map retirement fixture failed");const auto replacement=bootstrap.Create(93,93,geometry);
 Check(replacement&&replacement.map!=source.map&&!State::MapCurrent(maps,run),"same map index revived old controller generation");
 Check(search.Step()==RouteSearch::Result::Failed,"captured route predicate crossed into reused map generation");
 run.mapHandle=foreignMap.map;Check(!State::MapCurrent(maps,run),"foreign map handle accepted equal route index");
 run.mapHandle=replacement.map;Check(State::MapCurrent(maps,run),"replacement encounter rejected its own generation");
}
}
int main(){try{ComponentsAndReconnect();CloseReentryAndOldRelations();ExceptionsAndTraversal();ConstructionObservers();ActorAttachmentAndForeignLock();InlineMapAuthority();MapAndRouteGenerations();
 std::cout<<"SPY_QUEST_STATE_PASSED checks="<<checks<<'\n';return 0;
 }catch(const std::exception& error){std::cerr<<"SPY_QUEST_STATE_FAILED after "<<checks<<": "<<error.what()<<'\n';return 1;}}
