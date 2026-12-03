#include "MissionDungeon.hpp"
namespace auriga::mission
{
DungeonSync DungeonController::Sync(uint32_t pid,const MissionRuntime::Checkpoint &checkpoint,
    const DefinitionRegistry &registry,const std::map<std::string,DungeonBinding> &bindings,Timestamp now)
{
    DungeonSync sync;
    if(bindings.empty())return sync;
    for (const auto &[instance,saved]:checkpoint.instances)
    {
        const auto binding=bindings.find(saved.mission);
        if (binding==bindings.end()) continue;
        const auto key=std::make_pair(pid,saved.mission);
        auto found=runs_.find(key);
        if(saved.status!=MissionStatus::Active && (found==runs_.end() || found->second.instance!=instance))continue;
        const auto graph=registry.Get(saved.mission,saved.version);
        if (!graph) continue;
        const auto entry=graph->Find(binding->second.entryNode),done=graph->Find(binding->second.completeNode);
        if (entry==NoNode || done==NoNode) {if(saved.status==MissionStatus::Active)sync.abort.push_back(instance);continue;}
        const bool complete=saved.nodes[done].status==NodeStatus::Completed;
        if (saved.status!=MissionStatus::Active || complete)
        {
            if (found!=runs_.end() && found->second.instance==instance) world_.close(pid,found->second,complete);
            continue;
        }
        if (found!=runs_.end() && found->second.instance!=instance)
        {sync.abort.push_back(instance);continue;}
        if (found==runs_.end())
        {
            if (saved.nodes[entry].status==NodeStatus::Completed)
            {sync.abort.push_back(instance);continue;}
            if (saved.nodes[entry].status!=NodeStatus::Active) continue;
            if (!world_.canEnter(pid))
            {
                if (now-saved.nodes[entry].activatedAt>30000) sync.abort.push_back(instance);
                continue;
            }
            auto created=world_.create(pid,saved.mission,instance,binding->second,now);
            if (!created) {sync.abort.push_back(instance);continue;}
            found=runs_.emplace(key,std::move(*created)).first;
        }
        auto &run=found->second;
        if (run.closing || !world_.exists(run))
        {sync.abort.push_back(instance);continue;}
        if (world_.inside(pid,run))
        {
            if (saved.nodes[entry].status==NodeStatus::Active) sync.arrivals.push_back("dungeon."+saved.mission+".entered");
        }
        else if (now-run.created>30000) sync.abort.push_back(instance);
    }
    return sync;
}

std::optional<std::string> DungeonController::KillSubject(uint32_t pid,uint32_t race,int32_t victimMap) const
{
    for (auto it=runs_.lower_bound({pid,{}});it!=runs_.end() && it->first.first==pid;++it)
    {
        const auto &run=it->second;
        if (run.pid==pid && !run.closing && run.map==victimMap && world_.exists(run) && world_.inside(pid,run))
            return "dungeon."+run.mission+".mob."+std::to_string(race);
    }
    return {};
}
void DungeonController::Cleanup()
{
    for (auto it=runs_.begin();it!=runs_.end();)
        if (world_.cleanup(it->second)) it=runs_.erase(it); else ++it;
}
}
