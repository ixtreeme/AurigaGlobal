#pragma once
#include "MissionRuntime.hpp"
#include <entt/entity/entity.hpp>
#include <nlohmann/json_fwd.hpp>
#include <functional>

namespace auriga::mission
{
struct DungeonSpawn { uint32_t race=0, count=0; int32_t x=0,y=0; };
struct DungeonBinding
{
    int32_t map=0, entryX=0, entryY=0;
    std::string entryNode, completeNode;
    std::vector<DungeonSpawn> spawns;
};
DungeonBinding ParseDungeonBinding(const nlohmann::json &, const CompiledDefinition &);
struct DungeonSync { std::vector<std::string> arrivals; std::vector<InstanceId> abort; };
struct DungeonRun
{
    uint32_t pid=0,dungeon=0;
    std::string mission;
    InstanceId instance=0;
    int32_t map=0;
    Timestamp created=0;
    bool closing=false,success=false;
    int32_t exitMap=0,exitX=0,exitY=0;
};
struct DungeonWorld
{
    std::function<bool(uint32_t)> canEnter;
    std::function<std::optional<DungeonRun>(uint32_t,const std::string&,InstanceId,const DungeonBinding&,Timestamp)> create;
    std::function<bool(uint32_t,const DungeonRun&)> inside;
    std::function<bool(const DungeonRun&)> exists;
    std::function<void(uint32_t,DungeonRun&,bool)> close;
    std::function<bool(DungeonRun&)> cleanup;
};
// The same controller runs against the actual ECS world and deterministic local fixtures.
class DungeonController
{
    DungeonWorld world_;
    std::map<std::pair<uint32_t,std::string>,DungeonRun> runs_;
public:
    explicit DungeonController(DungeonWorld world):world_(std::move(world)){}
    DungeonSync Sync(uint32_t,const MissionRuntime::Checkpoint&,const DefinitionRegistry&,
        const std::map<std::string,DungeonBinding>&,Timestamp);
    std::optional<std::string> KillSubject(uint32_t,uint32_t,int32_t) const;
    void Cleanup();
};
// Called on the game thread, using only the last durably committed checkpoint.
DungeonSync SyncMissionDungeons(entt::entity, const MissionRuntime::Checkpoint &,
    const DefinitionRegistry &, const std::map<std::string,DungeonBinding> &, Timestamp);
std::optional<std::string> MissionDungeonKillSubject(entt::entity, uint32_t race, int32_t victimMap);
void TickMissionDungeonCleanup();
}
