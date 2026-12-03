#include "stdafx.h"
#include "MissionDungeon.hpp"
#include "../dungeon/dungeon.h"
#include "../dungeon/DungeonUiEvents.hpp"
#include "../ecs/SpatialHelpers.hpp"
#include "../ecs/map/MapIndex.hpp"
#include "../world/LocalWarp.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/components/quest_components.hpp"
#include "../entity/char_manager.h"
#include "../network/desc.h"
#include "../item/ItemStore.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <stdexcept>

namespace auriga::mission
{
namespace
{
namespace P=ecs::PlayerRuntime;
using Run=DungeonRun;
bool Inside(entt::entity e,const Run &run)
{
    const auto dungeon=CDungeonManager::instance().Find(run.dungeon);
    if (!g_registry.valid(e) || P::GetMapIndex(e)!=run.map || !DungeonSystem::IsValid(dungeon)) return false;
    const auto* state=DungeonSystem::Find(dungeon);
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    const auto sector=maps.ReadSector(ecs::map::queries::Owner(maps,g_registry,e));
    return state->mapIndex==run.map && sector && sector.map==state->mapHandle;
}
bool CanEnter(entt::entity e)
{
    const auto* desc=g_registry.valid(e)?P::GetDesc(e):nullptr;
    return desc && desc->IsPhase(PHASE_GAME) && P::CanWarp(e) && !P::IsWarping(e)
        && !CombatSystem::IsDead(e) && !CombatSystem::IsStun(e) && !P::IsObserverMode(e)
        && !ecs::map::IsPrivateIndex(P::GetMapIndex(e)) && ecs::SocialSystem::GetParty(e)==entt::null
        && !g_registry.all_of<ecs::TypedItemBusy>(e);
}
std::optional<Run> Create(entt::entity player,const std::string &mission,InstanceId instance,
                          const DungeonBinding &binding,Timestamp now)
{
    const auto dungeon=CDungeonManager::instance().Create(binding.map);
    if (!DungeonSystem::IsValid(dungeon)) return {};
    const auto id=DungeonSystem::GetId(dungeon);
    const auto mapIndex=DungeonSystem::GetMapIndex(dungeon);
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    const auto owner=DungeonSystem::Find(dungeon)->mapHandle;
    const auto* map=maps.GeometryOf(owner);
    const auto contains=[&](int64_t x,int64_t y){
        if(x<INT32_MIN || x>INT32_MAX || y<INT32_MIN || y>INT32_MAX)return false;
        const auto sector=maps.ReadSector(maps.Locate(mapIndex,int32_t(x),int32_t(y)));
        return sector && sector.map==owner;
    };
    if (!map) {CDungeonManager::instance().Destroy(id);return {};}
    const int64_t x=int64_t(map->baseX)+int64_t(binding.entryX)*100;
    const int64_t y=int64_t(map->baseY)+int64_t(binding.entryY)*100;
    if (!contains(x,y))
    {CDungeonManager::instance().Destroy(id);return {};}
    for (const auto &spawn:binding.spawns)
        for (uint32_t i=0;i<spawn.count;++i)
        {
            const auto localX=spawn.x+int32_t(i%4)*2,localY=spawn.y+int32_t(i/4)*2;
            const int64_t worldX=int64_t(map->baseX)+int64_t(localX)*100;
            const int64_t worldY=int64_t(map->baseY)+int64_t(localY)*100;
            if (!contains(worldX,worldY) ||
                DungeonSystem::SpawnMob(dungeon,int32_t(spawn.race),localX,localY,0)==entt::null)
            {CDungeonManager::instance().Destroy(id);return {};}
        }
    if (!CanEnter(player)) {CDungeonManager::instance().Destroy(id);return {};}
    // No entry fee is taken by this first solo template. World publication
    // happens only after Mission start has been committed to the durable store.
    Run run{P::GetPlayerID(player),id,mission,instance,mapIndex,now};
    run.exitMap=P::GetMapIndex(player);run.exitX=P::GetX(player);run.exitY=P::GetY(player);
    if (!ecs::MovementSystem::WarpSetWithSavedExit(player,int32_t(x),int32_t(y),mapIndex))
    {CDungeonManager::instance().Destroy(id);return {};}
    if (DungeonSystem::IsValid(dungeon)) ecs::SocialSystem::SetDungeon(player,dungeon);
    return run;
}
void Close(entt::entity player,Run &run,bool success)
{
    if (run.closing) return;
    run.closing=true;run.success=success;
    if (success) {
        const auto dungeon=CDungeonManager::instance().Find(run.dungeon);
        const auto* state=DungeonSystem::Find(dungeon);
        if (state && state->mapIndex==run.map && DungeonSystem::IsValid(dungeon))
            DungeonUi::Events::Complete(state->mapHandle,run.map);
    }
    if (Inside(player,run) && !P::IsWarping(player)) ecs::MovementSystem::WarpSet(player,run.exitX,run.exitY,run.exitMap);
}
}


namespace
{
DungeonController &Controller()
{
    static DungeonController controller({
        [](uint32_t pid){return CanEnter(CHARACTER_MANAGER::instance().FindEntityByPID(pid));},
        [](uint32_t pid,const std::string &code,InstanceId id,const DungeonBinding &b,Timestamp now){return Create(CHARACTER_MANAGER::instance().FindEntityByPID(pid),code,id,b,now);},
        [](uint32_t pid,const Run &run){
            const auto e=CHARACTER_MANAGER::instance().FindEntityByPID(pid);
            if (!Inside(e,run)) return false;
            ecs::SocialSystem::SetDungeon(e,CDungeonManager::instance().Find(run.dungeon));return true;
        },
        [](const Run &run){const auto d=CDungeonManager::instance().Find(run.dungeon);return DungeonSystem::IsValid(d) && DungeonSystem::GetMapIndex(d)==run.map;},
        [](uint32_t pid,Run &run,bool success){Close(CHARACTER_MANAGER::instance().FindEntityByPID(pid),run,success);},
        [](Run &run){
            const auto dungeon=CDungeonManager::instance().Find(run.dungeon);
            if (!DungeonSystem::IsValid(dungeon) || DungeonSystem::GetMapIndex(dungeon)!=run.map) return true;
            if (run.closing) {
                const auto e=CHARACTER_MANAGER::instance().FindEntityByPID(run.pid);
                if (Inside(e,run) && !P::IsWarping(e)) ecs::MovementSystem::WarpSet(e,run.exitX,run.exitY,run.exitMap);
                if (!DungeonSystem::HasLivePlayers(dungeon)){CDungeonManager::instance().Destroy(run.dungeon);return true;}
            }
            return false;
        }
    });
    return controller;
}
}
DungeonSync SyncMissionDungeons(entt::entity player,const MissionRuntime::Checkpoint &checkpoint,
    const DefinitionRegistry &registry,const std::map<std::string,DungeonBinding> &bindings,Timestamp now)
{return Controller().Sync(P::GetPlayerID(player),checkpoint,registry,bindings,now);}
std::optional<std::string> MissionDungeonKillSubject(entt::entity player,uint32_t race,int32_t victimMap)
{return Controller().KillSubject(P::GetPlayerID(player),race,victimMap);}
void TickMissionDungeonCleanup(){Controller().Cleanup();}
}
