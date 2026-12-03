#include "../../SRC/Server/GameServer/mission/MissionPackage.hpp"
#include "../../SRC/Server/GameServer/mission/MissionCheckpointCodec.hpp"
#include "../../SRC/Server/GameServer/mission/MissionDungeon.hpp"
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
using namespace auriga::mission;
namespace {
unsigned checks=0;
void Check(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}
bool Applied(const OperationResult& r){return r.code==ResultCode::Applied || r.code==ResultCode::NoChange;}
}
int main(int argc,char** argv)
{
 try {
  Check(argc==4,"usage: MissionStudioDungeonTests PACKAGE RUNTIME_CONFIG SNAPSHOTS");
  auto package=LoadPackageFile(argv[1]);Check(bool(package),"load authored dungeon package");
  nlohmann::json config;std::ifstream(argv[2])>>config;
  std::vector<Definition> defs;for(const auto& g:package.package->Graphs())defs.push_back(g->Source());
  DefinitionRegistry registry;Check(registry.Activate(defs).status==Publication::Status::Published,"activate dungeon mission");
  Check(defs.size()==1,"one dungeon fixture");const auto& d=defs.front();const auto graph=registry.Get(d.id,d.version);
  const auto& row=config.at("missions").at(0);const auto binding=ParseDungeonBinding(row.at("dungeon"),*graph);
  Check(binding.spawns.size()==2 && binding.spawns[0].count+binding.spawns[1].count==4,"spawn contract follows the parameterized objectives");
  auto invalid=row.at("dungeon");invalid["complete_node"]="missing";
  bool rejected=false;try{ParseDungeonBinding(invalid,*graph);}catch(const std::exception&){rejected=true;}
  Check(rejected,"reject a binding to a different compiled graph");
  nlohmann::json snapshots=nlohmann::json::array();
  for(bool timeout:{false,true}){
   CharacterSession owner{9001,1};auto runtime=std::make_unique<MissionRuntime>(registry,owner);Timestamp now=100;uint64_t event=0;
   bool inside=false,exists=false,canEnter=true,successful=false;unsigned created=0,closed=0,destroyed=0;
   const int32_t privateMap=10001;
   DungeonWorld world{
    [&](uint32_t pid){return canEnter && pid==9001;},
    [&](uint32_t pid,const std::string& code,InstanceId id,const DungeonBinding& b,Timestamp time)->std::optional<DungeonRun>{
      Check(b.spawns.size()==2,"world receives the reviewed spawn contract");++created;exists=true;
      return DungeonRun{pid,77,code,id,privateMap,time};},
    [&](uint32_t pid,const DungeonRun& run){return pid==9001 && inside && run.map==privateMap;},
    [&](const DungeonRun&){return exists;},
    [&](uint32_t,DungeonRun& run,bool success){if(run.closing)return;run.closing=true;++closed;successful=success;},
    [&](DungeonRun& run){if(!exists)return true;if(run.closing && !inside){exists=false;++destroyed;return true;}return false;}
   };
   DungeonController controller(world);
   const std::map<std::string,DungeonBinding> bindings{{d.id,binding}};
   controller.Sync(9001,runtime->Save(),registry,bindings,now);
   Check(created==0,"no world effect before a committed mission start");
   auto send=[&](EventKind kind,const std::string& subject,uint64_t count=1,const std::string& choice=""){
     ++now;++event;Check(Applied(runtime->Dispatch({owner,{83,event},now,kind,subject,count,choice},now)),"trusted event dispatch");};
   auto state=[&](const std::string& id){return runtime->Inspect(1)->nodes[graph->Find(id)];};
   auto record=[&](const char* stage){
    nlohmann::json nodes=nlohmann::json::array();
    for(const auto& n:graph->Nodes()){
     const auto p=state(n.value.id);if(p.status==NodeStatus::Dormant)continue;
     if(n.value.kind!=NodeKind::Objective && n.value.kind!=NodeKind::Timer && n.value.kind!=NodeKind::Reward)continue;
     nodes.push_back({{"id",n.value.id},{"kind",uint8_t(n.value.kind)},{"state",uint8_t(p.status)},
       {"counter",p.counter},{"goal",n.value.objective.goal},{"deadline",p.deadline},{"event",uint8_t(n.value.objective.event)}});
    }
    const auto instance=runtime->Inspect(1);
    snapshots.push_back({{"stage",stage},{"order",timeout?"timeout":"success"},{"mission",d.id},{"version",d.version},
      {"observedAt",now},{"state",instance->status==MissionStatus::Failed?4:instance->status==MissionStatus::Completed?3:
        runtime->PendingActions().empty()?1:2},{"nodes",nodes}});
   };
   Check(Applied(runtime->Start(d.id,d.version,1,now)),"start repeatable dungeon");
   for(const auto& n:graph->Nodes())if(n.value.kind==NodeKind::Objective && n.value.objective.event==EventKind::DialogueChoiceCommitted && state(n.value.id).status==NodeStatus::Active)
      send(EventKind::DialogueChoiceCommitted,n.value.objective.subject,1,"OK");
   Check(state(binding.entryNode).status==NodeStatus::Active,"entry needs an authoritative world arrival");record("entry");
   auto worldState=controller.Sync(9001,runtime->Save(),registry,bindings,now);
   Check(created==1 && worldState.arrivals.empty(),"committed start prepares one private map and waits for actual arrival");
   Check(!controller.KillSubject(9001,101,privateMap),"pending warp cannot credit a dungeon kill");
   controller.Sync(9001,runtime->Save(),registry,bindings,now);
   Check(created==1,"repeated ticks cannot create duplicate maps or enemies");
   send(EventKind::AreaDiscovered,"dungeon.other.entered");
   Check(state(binding.entryNode).status==NodeStatus::Active,"another dungeon cannot satisfy entry");
   inside=true;
   worldState=controller.Sync(9001,runtime->Save(),registry,bindings,now);
   Check(worldState.arrivals.size()==1,"authoritative membership publishes one entry fact");
   Check(!controller.KillSubject(9002,101,privateMap) && !controller.KillSubject(9001,101,privateMap+1),"another character or map cannot publish scoped kill credit");
   Check(controller.KillSubject(9001,101,privateMap)=="dungeon."+d.id+".mob.101","actual instance emits the matching scoped kill key");
   send(EventKind::AreaDiscovered,worldState.arrivals.front());
   std::vector<Node> goals;std::string timer;
   for(const auto& n:graph->Nodes()){
    if(n.value.kind==NodeKind::Objective && n.value.objective.subject.starts_with("dungeon."+d.id+".mob."))goals.push_back(n.value);
    if(n.value.kind==NodeKind::Timer && state(n.value.id).status==NodeStatus::Active)timer=n.value.id;
   }
   Check(goals.size()==2 && !timer.empty(),"both goals and the shared deadline activate after arrival");
   for(const auto& goal:goals)Check(state(goal.id).status==NodeStatus::Active,"parallel target activated");
   for(const auto& goal:goals){auto p=goal.objective.subject.rfind("mob.");send(goal.objective.event,goal.objective.subject.substr(p),goal.objective.goal);}
   for(const auto& goal:goals)Check(state(goal.id).counter==0,"outside-world kills cannot advance scoped dungeon goals");
   const Timestamp deadline=state(timer).deadline;record("parallel");
   const auto& first=goals.front();send(first.objective.event,first.objective.subject,1);
   auto encoded=EncodeCheckpoint(runtime->Save(),registry);Check(bool(encoded),"persist partial dungeon counters and deadline");
   auto decoded=DecodeCheckpoint(encoded.bytes,registry);Check(bool(decoded),"decode dungeon checkpoint");
   owner.session=2;runtime=std::make_unique<MissionRuntime>(registry,owner);
   now=timeout?deadline:deadline-1000;
   Check(Applied(runtime->Restore(*decoded.checkpoint,now)),"reconnect restores the authoritative deadline");
   DungeonController restarted(world);
   if(!timeout)Check(restarted.Sync(9001,runtime->Save(),registry,bindings,now).abort==std::vector<InstanceId>{1},"a server restart cannot invent a replacement for an entered map");
   if(timeout){
    Check(runtime->Inspect(1)->status==MissionStatus::Failed && runtime->PendingActions().empty(),"offline timeout fails the mission without reward");
    Check(state(binding.completeNode).status!=NodeStatus::Completed,"timeout cannot publish successful world completion");
    for(const auto& goal:goals)Check(state(goal.id).status!=NodeStatus::Active,"timeout cancels unfinished goals");
    record("timeout");
    controller.Sync(9001,runtime->Save(),registry,bindings,now);
    Check(closed==1 && !successful,"durable timeout requests failure exit exactly once");
   }else{
    Check(state(timer).deadline==deadline && state(timer).status==NodeStatus::Active,"reconnect preserves timer identity and deadline");record("partial_restored");
    for(auto i=goals.rbegin();i!=goals.rend();++i){const auto remaining=i->objective.goal-state(i->id).counter;if(remaining)send(i->objective.event,i->objective.subject,remaining);}
    Check(state(binding.completeNode).status==NodeStatus::Completed,"all parallel goals publish the durable exit marker");
    Check(state(timer).status==NodeStatus::Cancelled && runtime->PendingActions().empty(),"winning work cancels the deadline before return and reward");record("cleared");
    controller.Sync(9001,runtime->Save(),registry,bindings,now);
    Check(closed==1 && successful,"durable success marker requests world completion and exit");
    send(EventKind::NpcInteracted,"npc."+std::to_string(row.at("npc_race").get<uint32_t>()));
    auto actions=runtime->PendingActions();Check(actions.size()==1,"reward unlocks once after return to the giver");record("reward");
    now=deadline+1000;Check(Applied(runtime->Acknowledge(actions.front(),now)),"cancelled deadline cannot revoke the earned reward");
    Check(runtime->Inspect(1)->status==MissionStatus::Completed,"successful dungeon mission completes");record("completed");
   }
   controller.Sync(9001,runtime->Save(),registry,bindings,now);
   Check(closed==1 && !controller.KillSubject(9001,101,privateMap),"closing is idempotent and stops further kill credit");
   controller.Cleanup();Check(destroyed==0,"map cannot be destroyed while the player is still inside");
   inside=false;controller.Cleanup();Check(destroyed==1,"empty private map is retired after warp completion");
   controller.Cleanup();Check(destroyed==1,"world retirement executes once");
   Check(Applied(runtime->Start(d.id,d.version,2,++now)),"success or timeout permits a new repeatable run");
   Check(runtime->Inspect(2)->nodes[graph->Find(binding.completeNode)].status==NodeStatus::Dormant,"repeat cannot inherit the previous completion marker");
  }
  std::ofstream out(argv[3]);out<<nlohmann::json{{"checks",checks},{"snapshots",snapshots}}.dump(2);
  Check(bool(out),"write dungeon evidence for Unity");std::cout<<"Mission Studio dungeon: "<<checks<<" checks passed\n";return 0;
 }catch(const std::exception& error){std::cerr<<"FAILED: "<<error.what()<<'\n';return 1;}
}
