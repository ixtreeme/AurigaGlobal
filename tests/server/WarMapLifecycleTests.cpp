#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/world/war_map.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapInstanceService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/components/social_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/visibility_components.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/QuestSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/ChatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/AffectSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/EventDispatcher.hpp"
#include "../../SRC/Server/GameServer/guild/guild_manager.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/network/desc_manager.h"
#include <Core/Logging.hpp>
#include <Core/heart.h>
#include <iostream>
#include <functional>
#include <memory>
#include <stdexcept>
#include <tuple>

entt::registry g_registry;
entt::dispatcher g_dispatcher;
int passes_per_sec = 25;
int test_server = 0;
HEART testHeart{};
LPHEART thecore_heart = &testHeart;
namespace {
int checks{}, spawnCalls{}, removedFlags{};
uint32_t clockMs{1000}, nextPid{100};
int64_t pulse{};
std::function<void(entt::entity)> onChat;
std::function<void()> onRequest;
std::vector<std::tuple<uint32_t,uint32_t,uint32_t,int32_t>> requests;
std::vector<entt::entity> exited;
std::map<uint32_t,std::unique_ptr<CGuild>> guilds;
struct Actor { uint32_t pid{}, guild{}, race{}; bool pc{true}, observer{}, warMember{true}; int64_t flagGuild{}; };
void Check(bool good, const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
Actor* Data(entt::entity e) { return g_registry.valid(e) ? g_registry.try_get<Actor>(e) : nullptr; }
entt::entity ActorOn(int32_t index, uint32_t guild = 10, bool participant = true, bool pc = true, int32_t x = 40000, int32_t y = 10000) {
    const auto actor = g_registry.create(); g_registry.emplace<Actor>(actor, nextPid++, guild, 0u, pc, false, participant);
    g_registry.emplace<ecs::Position>(actor,x,y,0); g_registry.emplace<ecs::MapIndex>(actor,index);
    g_registry.emplace<ecs::SpatialKindTag>(actor,ecs::SpatialKind::Character);
    g_registry.emplace<ecs::CharacterType>(actor,uint8_t(pc ? CHAR_TYPE_PC : CHAR_TYPE_NPC));
    if (pc) g_registry.emplace<ecs::TagPC>(actor);
    auto& world=ecs::MapWorld::instance(); Check(world.MembershipOps().Insert(world.SectorAt(index,x,y),actor),"actor fixture placement failed");
    return actor;
}
void RemoveSpatial(entt::entity actor) {
    auto& world=ecs::MapWorld::instance();
    if (g_registry.valid(actor)) if (const auto* placement=g_registry.try_get<ecs::SectorPlacement>(actor)) {
        const auto owner=placement->owner; world.MembershipOps().Remove(owner,actor);
    }
}
void DestroyActor(entt::entity actor) { if(g_registry.valid(actor)){RemoveSpatial(actor);g_registry.destroy(actor);} }
void Drive(int64_t at) {
    pulse=at;
    ecs::UpdateMapActivities(at);
}
int32_t NewWar(CWarMapManager& manager, int type = WAR_MAP_TYPE_NORMAL) {
    TGuildWarInfo info{};info.lMapIndex=type==WAR_MAP_TYPE_NORMAL?110:111;info.iEndScore=10;info.iWarPrice=1000;
    info.iWinnerPotionRewardPctToWinner=20;info.iLoserPotionRewardPctToWinner=10;
    return manager.CreateWarMap(info,10,20);
}
void ResetObservations(){onChat={};onRequest={};requests.clear();exited.clear();clockMs=1000;}
}
uint32_t get_dword_time(){return clockMs;}
int64_t thecore_pulse(){return pulse;}
void ContinueOnFatalError(){throw std::runtime_error("unexpected fatal assert");}
void intrusive_ptr_add_ref(EVENT* event){++event->ref_count;}
void intrusive_ptr_release(EVENT* event){if(--event->ref_count==0)delete event;}
namespace logging {
std::shared_ptr<spdlog::logger> GetLogger(){static auto log=std::make_shared<spdlog::logger>("war-map-test");return log;}
std::shared_ptr<spdlog::logger> GetErrorLogger(){return GetLogger();}
}
ecs::MapWorld::MapWorld()=default;
ecs::MapWorld::~MapWorld()=default;
namespace ecs {
map::Instances MapInstances(){auto& world=MapWorld::instance();return {world.MapRuntime(),world.MembershipOps(),{false,true},
    {nullptr,[](void*,map::InstanceEvent event,map::PublishedMap instance) noexcept {
        if(event==map::InstanceEvent::Drained) if(auto* manager=CWarMapManager::instance_ptr()) manager->OnMapDrained(instance.map);
    }}};}
}
CGuildManager::CGuildManager()=default;
CGuildManager::~CGuildManager()=default;
CGuild* CGuildManager::FindGuild(uint32_t id){auto it=guilds.find(id);return it==guilds.end()?nullptr:it->second.get();}
CGuild* CGuildManager::TouchGuild(uint32_t id){auto& guild=guilds[id];if(!guild)guild=std::make_unique<CGuild>(id);return guild.get();}
void CGuildManager::RequestWarOver(uint32_t a,uint32_t b,uint32_t winner,int32_t gold){requests.emplace_back(a,b,winner,gold);if(onRequest){auto f=onRequest;f();}}
void CGuild::Load(uint32_t id){m_data={};m_data.guild_id=id;}
CGuild::~CGuild()=default;
int CGuild::GetGuildWarType(uint32_t){return GUILD_WAR_TYPE_BATTLE;}
int CGuild::GetGuildWarState(uint32_t){return GUILD_WAR_ON_WAR;}
void SendGuildWarScore(uint32_t,uint32_t,int,int){}
CHARACTER_MANAGER::CHARACTER_MANAGER()=default;
CHARACTER_MANAGER::~CHARACTER_MANAGER()=default;
entt::entity CHARACTER_MANAGER::SpawnMobEntity(uint32_t race,int32_t index,int32_t x,int32_t y,int32_t,bool,int,bool){
    ++spawnCalls;auto actor=ActorOn(index,0,false,false,x,y);Data(actor)->race=race;return actor;
}
DESC_MANAGER::DESC_MANAGER()=default;
DESC_MANAGER::~DESC_MANAGER()=default;
void DESC_MANAGER::DestroyDesc(LPDESC,bool){}
void DESC::Packet(const void*,int){}
void DESC::BufferedPacket(const void*,int){}
namespace ecs::PlayerRuntime {
bool IsPC(entt::entity e){auto* a=Data(e);return a&&a->pc;}
uint32_t GetPlayerID(entt::entity e){auto* a=Data(e);if(!a)throw std::runtime_error("read removed actor pool");return a->pid;}
void SetObserverMode(entt::entity e,bool value){if(auto* a=Data(e))a->observer=value;}
DESC* GetDesc(entt::entity){return nullptr;}
int32_t GetX(entt::entity e){return g_registry.valid(e)&&g_registry.all_of<Position>(e)?g_registry.get<Position>(e).x:0;}
int32_t GetY(entt::entity e){return g_registry.valid(e)&&g_registry.all_of<Position>(e)?g_registry.get<Position>(e).y:0;}
void DestroyCharacter(entt::entity e){DestroyActor(e);}
}
namespace ecs::SocialSystem {
CGuild* GetGuild(entt::entity e){auto* a=Data(e);return a?CGuildManager::instance().FindGuild(a->guild):nullptr;}
void SetWarMap(entt::entity e,entt::entity war){WarMapSystem::SetMemberMap(e,war);}
entt::entity GetWarMap(entt::entity e){return WarMapSystem::GetMemberMap(e);}
}
namespace ecs::QuestSystem {
int64_t GetFlag(entt::entity e,std::string_view){auto* a=Data(e);return a&&a->warMember?1:0;}
void SetFlag(entt::entity e,std::string_view,int64_t value){if(auto* a=Data(e))a->warMember=value!=0;}
}
namespace ecs::PointSystem {
int32_t GetLevel(entt::entity){return 1;}
bool Set(entt::entity e,uint8_t,int64_t value){if(auto* a=Data(e)){a->flagGuild=value;return true;}return false;}
}
namespace ecs::MovementSystem {
void ExitToSavedLocation(entt::entity e){exited.push_back(e);WarMapSystem::SetMemberMap(e,entt::null);RemoveSpatial(e);}
}
void ecs::ChatSystem::Send(entt::entity e,uint8_t,const char*,...){if(onChat){auto f=onChat;f(e);}}
void ecs::ChatSystem::SendNew(entt::entity e,uint8_t,uint32_t,const char*,...){if(onChat){auto f=onChat;f(e);}}
namespace AffectSystem {
CAffect* FindAffect(entt::entity,uint32_t,uint8_t){return nullptr;}
bool RemoveAffect(entt::entity,uint32_t){return false;}
}
namespace CombatSystem {
void Dead(entt::entity e,entt::entity,bool){++removedFlags;DestroyActor(e);}
}
namespace {
void MembershipAndScore(CWarMapManager& manager) {
    ResetObservations();const auto index=NewWar(manager);const auto war=manager.Find(index);
    Check(war!=entt::null&&manager.CountWarMap()==1,"war publication missing");
    const auto instance=WarMapSystem::InstanceHandle(war);
    auto first=ActorOn(index,10),second=ActorOn(index,20),observer=ActorOn(index,30,false);
    WarMapSystem::SetMemberMap(first,war);WarMapSystem::SetMemberMap(second,war);WarMapSystem::SetMemberMap(observer,war);
    auto* state=WarMapSystem::Find(war);
    Check(state->members.size()==3&&state->teams[0].memberCount==1&&state->teams[1].memberCount==1&&state->observerCount==1,"team/observer admission differs");
    Check(Data(observer)->observer&&WarMapSystem::GetMemberMap(first)==war,"observer/relation missing");
    WarMapSystem::SetMemberMap(first,war);WarMapSystem::IncMember(war,first);
    Check(state->teams[0].memberCount==1&&state->teams[0].joiners.size()==1,"duplicate admission double-counted");
    Check(!WarMapSystem::CheckScore(war),"war score bypassed30second gate");
    state->teams[0].potionPrice=200;state->teams[1].potionPrice=100;
    Check(WarMapSystem::GetRewardGold(war,0)==1050,"winner potion reward differs");
    clockMs=32000;WarMapSystem::UpdateScore(war,10,10,20,2);
    Check(requests.size()==1&&std::get<2>(requests[0])==10&&std::get<3>(requests[0])==1050,"score/reward request differs");
    Check(WarMapSystem::CheckScore(war)&&requests.size()==1,"score callback requested end twice");
    Check(WarMapSystem::SetEnded(war)&&!WarMapSystem::SetEnded(war),"end transition not idempotent");
    const auto deadline=pulse+PASSES_PER_SEC(10);Drive(deadline);
    Check(exited.size()==3&&WarMapSystem::IsValid(war),"end grace did not exit members first");
    Drive(deadline+PASSES_PER_SEC(5));
    Check(!g_registry.valid(war)&&manager.Find(index)==entt::null&&!ecs::MapWorld::instance().MapRuntime().Valid(instance),"end phase retained controller/private map");
    for(auto e:{first,second,observer})DestroyActor(e);
}
void DestructionAndGeneration(CWarMapManager& manager) {
    ResetObservations();const auto index=NewWar(manager);const auto war=manager.Find(index);
    const auto actor=ActorOn(index,10);WarMapSystem::SetMemberMap(actor,war);
    g_registry.remove<Actor>(actor);g_registry.destroy(actor);
    Check(WarMapSystem::Find(war)->teams[0].memberCount==0&&WarMapSystem::Find(war)->members.empty(),"direct registry destruction left member count");
    const auto oldActivity=WarMapSystem::Find(war)->beginEvent;
    manager.DestroyWarMap(war);
    Check(!ecs::MapWorld::instance().Activities().Valid(oldActivity),"controller retirement retained activity");
    const auto freshIndex=NewWar(manager);const auto replacement=manager.Find(freshIndex);
    Check(freshIndex==index&&replacement!=war,"controller/map index generation did not recycle safely");
    const auto probe=ActorOn(freshIndex);
    g_registry.emplace<ecs::DungeonMembership>(probe).warMap=war;
    Check(WarMapSystem::GetMemberMap(probe)==entt::null,"old controller generation resolved replacement map");
    manager.DestroyWarMap(war);
    Check(manager.Find(freshIndex)==replacement,"stale destruction removed replacement controller");
    DestroyActor(probe);manager.DestroyWarMap(replacement);
}
void TimeoutAndFlags(CWarMapManager& manager) {
    ResetObservations();auto index=NewWar(manager);auto war=manager.Find(index);
    WarMapSystem::CheckWarEnd(war);const auto old=WarMapSystem::Find(war)->timeoutEvent;
    WarMapSystem::Find(war)->timeoutEvent={};WarMapSystem::CheckWarEnd(war);
    const auto fresh=WarMapSystem::Find(war)->timeoutEvent;
    Check(old&&fresh&&old!=fresh,"timeout replacement fixture missing");
    Drive(pulse+PASSES_PER_SEC(60));
    Check(requests.size()==1&&std::get<2>(requests[0])==0&&WarMapSystem::Find(war)->timedOut,"stale timeout fired or early draw differs");
    manager.DestroyWarMap(war);
    const int before=spawnCalls;index=NewWar(manager,WAR_MAP_TYPE_FLAG);war=manager.Find(index);
    auto* state=WarMapSystem::Find(war);
    Check(spawnCalls-before==4&&state->teams[0].flag!=entt::null&&state->teams[1].flagBase!=entt::null,"flag/base bootstrap differs");
    const auto first=state->teams[0].flag;
    Check(Data(first)->flagGuild==10&&WarMapSystem::GetMemberMap(first)==war&&WarMapSystem::IsFlagOnBase(war,0),"flag guild/relation/base differs");
    WarMapSystem::AddFlag(war,0);Check(spawnCalls-before==4,"duplicate flag spawned");
    WarMapSystem::ResetFlag(war);
    Check(!g_registry.valid(first)&&WarMapSystem::Find(war)->resetFlagEvent,"flag reset did not retire old flags");
    Drive(pulse+PASSES_PER_SEC(10));
    Check(WarMapSystem::IsFlagOnBase(war,0)&&WarMapSystem::IsFlagOnBase(war,1)&&!WarMapSystem::Find(war)->resetFlagEvent,"flag reset did not rearm on bases");
    manager.DestroyWarMap(war);Check(manager.CountWarMap()==0,"flag controller survived teardown");
}
void ReentrantAdmission(CWarMapManager& manager) {
    ResetObservations();const auto index=NewWar(manager);const auto war=manager.Find(index);const auto actor=ActorOn(index,10);
    onChat=[&](entt::entity){onChat={};manager.DestroyWarMap(war);};
    WarMapSystem::SetMemberMap(actor,war);
    Check(!g_registry.valid(war)&&WarMapSystem::GetMemberMap(actor)==entt::null,"chat callback retirement retained controller/relation");
    DestroyActor(actor);
    const auto secondIndex=NewWar(manager);const auto second=manager.Find(secondIndex);const auto probe=ActorOn(secondIndex);
    bool blocked{};{ecs::map::queries::ReadScope scope;try{WarMapSystem::SetMemberMap(probe,second);}catch(const std::logic_error&){blocked=true;}}
    Check(blocked&&!g_registry.all_of<ecs::DungeonMembership>(probe)&&WarMapSystem::Find(second)->members.empty(),"read-only admission partially mutated state");
    DestroyActor(probe);manager.DestroyWarMap(second);
}
void ExternalMapRetirement(CWarMapManager& manager) {
    ResetObservations();const auto index=NewWar(manager);const auto war=manager.Find(index);
    const auto instance=WarMapSystem::InstanceHandle(war);
    const auto activity=WarMapSystem::Find(war)->beginEvent;
    const auto actor=ActorOn(index,10);WarMapSystem::SetMemberMap(actor,war);
    Check(ecs::MapInstances().Retire(instance),"external private-map retirement failed");
    Check(!g_registry.valid(war)&&manager.Find(index)==entt::null&&manager.CountWarMap()==0,
        "external retirement retained war controller/index");
    Check(!ecs::MapWorld::instance().Activities().Valid(activity)&&!g_registry.valid(actor),
        "external retirement retained activity or actor membership");
}
}
int main(){try{
    ecs::MapWorld world;CGuildManager guildManager;CHARACTER_MANAGER characters;DESC_MANAGER descriptors;CWarMapManager manager;
    ecs::map::MembershipHooks hooks;
    hooks.removeSpatial=[](void*,entt::registry&,entt::entity e){RemoveSpatial(e);};
    hooks.disposeCharacter=[](void*,entt::registry&,entt::entity e){DestroyActor(e);};
    world.MembershipOps().Configure(hooks);
    for(int index:{110,111})Check(bool(ecs::map::Bootstrap(world.MapRuntime()).Create(index,index,{0,0,100000,100000,50})),"public template publication failed");
    manager.LoadWarMapInfo(nullptr);manager.LoadWarMapInfo(nullptr);
    MembershipAndScore(manager);DestructionAndGeneration(manager);TimeoutAndFlags(manager);ReentrantAdmission(manager);ExternalMapRetirement(manager);
    Check(world.MapRuntime().MapCount()==2&&world.Activities().Size()==0,"war lifecycle leaked map/activity state");
    g_registry.clear();std::cout<<"WAR_MAP_LIFECYCLE_PASSED checks="<<checks<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<"WAR_MAP_LIFECYCLE_FAILED "<<e.what()<<'\n';return 1;}}
