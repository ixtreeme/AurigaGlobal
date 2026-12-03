#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/world/arena.h"
#include "../../SRC/Server/GameServer/world/BattleArena.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapPopulationService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/components/social_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/VisibilitySystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/network/db.h"
#include "../../SRC/Server/GameServer/quest/questmanager.h"
#include "../../SRC/Server/GameServer/core/packet.h"
#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>

entt::registry g_registry;
namespace {
HEART fixtureHeart{};int64_t base{};
int checks{},monsterCount{},regenLoads{},stoneSpawns{},bossSpawns{},reencodes{},recoveries{};
struct Actor { uint32_t pid{}; DESC* descriptor{}; bool observer{}; int position{},pkMode{},potion{}; int64_t hp{10},sp{5}; };
std::map<const DESC*,std::vector<std::vector<uint8_t>>> packets;
std::vector<entt::entity> warps;
std::vector<uint32_t> notices;
std::vector<ecs::map::MapHandle> countedMaps, monsterPurgedMaps, stonePurgedMaps;
std::function<void()> onMonsterPurge;
std::map<std::string,int64_t> flags;
std::function<void(entt::entity)> onWarp,onShow,onChat;
std::function<void(const DESC*)> onPacket;
std::function<void(uint32_t)> onNotice;
void Check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
[[noreturn]] void Unexpected(){throw std::runtime_error("unexpected arena fixture service");}
Actor& Data(entt::entity e){Check(g_registry.valid(e)&&g_registry.all_of<Actor>(e),"arena leaf received a retired/non-player generation");return g_registry.get<Actor>(e);}
void Invoke(const std::function<void(entt::entity)>& callback,entt::entity actor){if(callback){const auto copy=callback;copy(actor);}}
entt::entity Make(uint32_t pid,DESC* descriptor=nullptr,int map=9001){
    const auto actor=g_registry.create();g_registry.emplace<Actor>(actor,pid,descriptor);g_registry.emplace<ecs::TagCharacter>(actor);
    g_registry.emplace<ecs::MapIndex>(actor,map);g_registry.emplace<ecs::Position>(actor,map==190?691000:10000,map==190?248900:10000,0);
    return actor;
}
size_t ArenaCount(){size_t count{};for(const auto actor:g_registry.view<ecs::ArenaState>()){(void)actor;++count;}return count;}
entt::entity OnlyArena(){Check(ArenaCount()==1,"fixture expected one ECS arena");return *g_registry.view<ecs::ArenaState>().begin();}
void Run(int64_t relative){fixtureHeart.pulse=static_cast<int>(base+relative);ecs::UpdateMapActivities(fixtureHeart.pulse);}
void Reset(CArenaManager& arenas,CBattleArena& battle){
    onWarp=onShow=onChat={};onPacket={};onNotice={};onMonsterPurge={};
    battle.End();arenas.Destroy();ecs::ClearMapActivities();g_registry.clear();
    base=ecs::MapWorld::instance().Activities().Pulse();fixtureHeart.pulse=static_cast<int>(base);
    packets.clear();warps.clear();notices.clear();countedMaps.clear();monsterPurgedMaps.clear();stonePurgedMaps.clear();
    flags.clear();flags["arena_potion_limit_count"]=30;
    monsterCount=regenLoads=stoneSpawns=bossSpawns=reencodes=recoveries=0;
}
void DuelLifecycle(CArenaManager& arenas,CBattleArena& battle,DESC& aDesc,DESC& bDesc,DESC& observerDesc){
    Reset(arenas,battle);
    Check(arenas.AddArena(9001,100,100,110,100)&&!arenas.AddArena(9001,100,100,110,100),"arena duplicate geometry accepted");
    const auto a=Make(1,&aDesc),b=Make(2,&bDesc);
    Check(!arenas.StartDuel(a,a,2,1)&&!arenas.StartDuel(a,b,0,1)&&arenas.StartDuel(a,b,2,1),"duel admission/set policy differs");
    const auto arena=OnlyArena();
    Check(warps.size()==2&&ecs::MapWorld::instance().Activities().Size()==2,"duel did not arm ready and timeout activities");
    Check(arenas.IsMember(9001,1)==MEMBER_DUELIST&&!arenas.CanAttack(a,a)&&arenas.CanAttack(a,b),"duelist identity/attack admission differs");
    Run(249);Check(ecs::PlayerRuntime::GetArena(a)==entt::null,"duel readiness ran before ten seconds");
    Run(250);Check(ecs::PlayerRuntime::GetArena(a)==arena&&ecs::PlayerRuntime::GetArena(b)==arena&&Data(a).potion==30&&Data(b).potion==30,"ready phase lost ECS relations or potion limit");
    Run(500);
    Check(packets[&aDesc].size()==1&&packets[&bDesc].size()==1&&packets[&aDesc].back().size()==sizeof(TPacketGCDuelStart)+4,"duel start was not sent to both peers");
    uint32_t opponent{};std::memcpy(&opponent,packets[&aDesc].back().data()+sizeof(TPacketGCDuelStart),4);Check(opponent==1002,"duel opponent VID changed");
    const auto observer=Make(3,&observerDesc);
    Check(arenas.AddObserver(observer,9001,105,100)&&arenas.RegisterObserverPtr(observer,9001,105,100)&&arenas.IsMember(9001,3)==MEMBER_OBSERVER,"observer admission/registration failed");
    ecs::PlayerRuntime::SetArenaObserverMode(observer,true);
    const uint8_t sample[]{135,1};ArenaSystem::SendPacketToObserver(arena,sample,2);
    Check(packets[&observerDesc].size()==1,"observer packet delivery failed");
    Check(!ArenaSystem::OnDead(arena,1,77)&&arenas.OnDead(a,b)&&g_registry.get<ecs::ArenaState>(arena).scoreA==1,"round score/member validation differs");
    Run(750);Check(reencodes==2&&Data(a).hp==100&&Data(b).hp==100,"round restart did not restore/reencode both actors");
    Check(arenas.OnDead(a,b)&&g_registry.get<ecs::ArenaState>(arena).scoreA==2,"winning round did not reach set target");
    Run(1000);
    Check(ecs::PlayerRuntime::GetArena(a)==entt::null&&ecs::PlayerRuntime::GetArena(b)==entt::null&&ecs::PlayerRuntime::GetArena(observer)==entt::null&&!Data(observer).observer,"duel completion retained actor/observer relations");
    Check(g_registry.get<ecs::ArenaState>(arena).pidA==0&&ecs::MapWorld::instance().Activities().Size()==0&&warps.size()==6,"duel completion did not clear activities or return all participants");
}
void TimeoutsAndGenerations(CArenaManager& arenas,CBattleArena& battle,DESC& aDesc,DESC& bDesc){
    Reset(arenas,battle);arenas.AddArena(9001,100,100,110,100);const auto a=Make(1,&aDesc),b=Make(2,&bDesc);
    Check(arenas.StartDuel(a,b,5,1),"timeout fixture duel failed");const auto arena=OnlyArena();
    Run(250);Run(500);Run(1500);
    Check(packets[&aDesc].size()==2&&packets[&bDesc].size()==2&&packets[&aDesc].back().size()==sizeof(TPacketGCDuelStart)&&packets[&bDesc].back().size()==sizeof(TPacketGCDuelStart),"timeout did not stop both duel endpoints");
    Run(1750);Check(ecs::MapWorld::instance().Activities().Size()==0&&!g_registry.get<ecs::ArenaState>(arena).pidA,"timeout did not complete its return-home stage");
    Check(arenas.StartDuel(a,b,2,1),"disconnect fixture failed");ArenaSystem::OnDisconnect(arena,1);
    Check(!g_registry.get<ecs::ArenaState>(arena).pidA&&ecs::MapWorld::instance().Activities().Size()==0,"disconnect abandoned live arena timers");
    Check(arenas.StartDuel(a,b,2,1),"owner generation fixture failed");
    const auto before=notices.size();g_registry.destroy(arena);
    const auto replacement=g_registry.create();Check(replacement!=arena&&!ArenaSystem::IsLive(arena),"retired arena generation remained live");
    Run(4000);Check(notices.size()==before&&ecs::MapWorld::instance().Activities().Size()==0,"stale owner timer entered a recycled controller");
}
void CallbackRetirement(CArenaManager& arenas,CBattleArena& battle,DESC& aDesc,DESC& bDesc,DESC& observerDesc){
    Reset(arenas,battle);arenas.AddArena(9001,100,100,110,100);const auto a=Make(1,&aDesc),b=Make(2,&bDesc);
    onWarp=[&](entt::entity){arenas.Destroy();};
    Check(!arenas.StartDuel(a,b,2,1)&&ArenaCount()==0&&ecs::MapWorld::instance().Activities().Size()==0,"warp callback retirement published an arena timer");
    onWarp={};arenas.AddArena(9001,100,100,110,100);Check(arenas.StartDuel(a,b,2,1),"packet callback fixture failed");
    const auto arena=OnlyArena();const auto observer=Make(3,&observerDesc);arenas.AddObserver(observer,9001,105,100);arenas.RegisterObserverPtr(observer,9001,105,100);
    onPacket=[&](const DESC*){arenas.Destroy();};const uint8_t sample[]{135,1};ArenaSystem::SendPacketToObserver(arena,sample,2);
    Check(!ArenaSystem::IsLive(arena)&&ecs::MapWorld::instance().Activities().Size()==0,"observer callback retained a destroyed controller");
    onPacket={};
}
void BattleLifecycle(CArenaManager& arenas,CBattleArena& battle){
    Reset(arenas,battle);test_server=true;
    Check(!battle.Start(0)&&!battle.Start(4)&&battle.Start(1)&&!battle.Start(1)&&battle.IsRunning(),"battle event admission differs");
    const auto owner=battle.StateEntity();const auto original=g_registry.get<ecs::BattleArenaState>(owner).event;
    battle.ForceEnd();const auto forced=g_registry.get<ecs::BattleArenaState>(owner).event;battle.ForceEnd();
    Check(forced!=original&&!ecs::MapWorld::instance().Activities().Valid(original)&&g_registry.get<ecs::BattleArenaState>(owner).event==forced,"forced battle end lost its cancellable activity handle");
    const auto player=Make(1,nullptr,190);auto& world=ecs::MapWorld::instance();
    Check(world.MembershipOps().Insert(world.MapRuntime().Locate(190,691000,248900),player),"battle player fixture insertion failed");
    Run(125);Run(1625);Check(bossSpawns==1,"battle progression did not spawn the last boss");Run(3125);Run(4625);
    Check(!battle.IsRunning()&&flags["battle_arena"]==0&&warps==std::vector<entt::entity>{player},"battle completion did not return its participant or close the event");
    Check(battle.Start(1),"battle cancellation fixture failed");battle.End();const auto noticesBefore=notices.size();Run(20000);
    Check(notices.size()==noticesBefore&&ecs::MapWorld::instance().Activities().Size()==0,"battle End abandoned a live event");
    onNotice=[&](uint32_t){battle.End();};Check(!battle.Start(1)&&!battle.IsRunning(),"battle start ignored notice-time cancellation");onNotice={};test_server=false;
}
void BattlePopulation(CArenaManager& arenas,CBattleArena& battle) {
    Reset(arenas,battle); test_server=true;
    auto& world=ecs::MapWorld::instance();
    const auto source=world.MapRuntime().Find(190);
    Check(battle.Start(1),"battle population fixture did not start"); battle.ForceEnd();
    auto event=g_registry.get<ecs::BattleArenaState>(battle.StateEntity()).event;
    std::array<int64_t,6> values{}; values[0]=3; values[1]=4;
    Check(world.Activities().SetValues(event,values),"battle population stage publication failed"); monsterCount=1;
    Run(125); Run(1625);
    Check(countedMaps==std::vector<ecs::map::MapHandle>{source}&&monsterPurgedMaps==std::vector<ecs::map::MapHandle>{source}&&stonePurgedMaps.empty(),
        "battle wave count/purge lost the captured map generation");

    Reset(arenas,battle); Check(battle.Start(1),"battle final purge fixture did not start"); battle.ForceEnd();
    event=g_registry.get<ecs::BattleArenaState>(battle.StateEntity()).event;
    values={}; values[0]=7; values[1]=5;
    Check(world.Activities().SetValues(event,values),"battle final purge stage publication failed"); monsterCount=1;
    Run(125);
    Check(countedMaps==std::vector<ecs::map::MapHandle>{source}&&monsterPurgedMaps==std::vector<ecs::map::MapHandle>{source}&&stonePurgedMaps==std::vector<ecs::map::MapHandle>{source},
        "battle final count/monster/stone purge lost the captured map generation");

    Reset(arenas,battle); Check(battle.Start(1),"battle purge reentry fixture did not start"); battle.ForceEnd();
    event=g_registry.get<ecs::BattleArenaState>(battle.StateEntity()).event;
    Check(world.Activities().SetValues(event,values),"battle reentry purge stage publication failed"); monsterCount=1;
    onMonsterPurge=[&] {
        auto& maps=world.MapRuntime();
        Check(maps.BeginDrain(source)&&maps.Retire(source),"battle purge source retirement failed");
        const auto replacement=ecs::map::Bootstrap(maps).Create(190,190,{688000,245000,12800,12800,50});
        Check(replacement&&replacement.map!=source,"battle purge replacement did not change generation");
    };
    Run(125);
    Check(monsterPurgedMaps==std::vector<ecs::map::MapHandle>{source}&&stonePurgedMaps.empty()&&!battle.IsRunning(),
        "battle purge continued into a replacement map generation");
    onMonsterPurge={}; test_server=false;
}
void BattleMapReentry(CArenaManager& arenas,CBattleArena& battle) {
    Reset(arenas,battle); test_server=true;
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    const auto fixture=ecs::map::Bootstrap(maps).Create(191,191,{740000,245000,12800,12800,50});
    Check(bool(fixture),"battle replacement fixture publication failed");
    Check(battle.Start(2),"battle replacement fixture did not start");
    onNotice=[&](uint32_t id) {
        if(id!=550)return;
        Check(maps.BeginDrain(fixture.map)&&maps.Retire(fixture.map),"battle callback map retirement failed");
        Check(bool(ecs::map::Bootstrap(maps).Create(191,191,{740000,245000,12800,12800,50})),"battle callback replacement failed");
    };
    Run(1500); Run(3000); Run(3250);
    Check(regenLoads==0&&ecs::MapWorld::instance().Activities().Size()==0,
        "battle notice callback loaded regen into replacement map");
    onNotice={};
    Check(!battle.IsRunning()&&battle.Start(2),"retired battle map left its ECS event permanently locked");
    battle.End(); test_server=false;
}
void IdleArenaMapReplacement(CArenaManager& arenas,CBattleArena& battle,DESC& aDesc,DESC& bDesc) {
    Reset(arenas,battle);arenas.AddArena(9001,100,100,110,100);
    const auto a=Make(1,&aDesc),b=Make(2,&bDesc);
    Check(arenas.StartDuel(a,b,1,1),"idle replacement fixture duel failed");
    const auto arena=OnlyArena(); ArenaSystem::EndDuel(arena);
    auto& maps=ecs::MapWorld::instance().MapRuntime(); const auto old=maps.Find(9001);
    Check(maps.BeginDrain(old)&&maps.Retire(old),"idle arena map retirement failed");
    const auto fresh=ecs::map::Bootstrap(maps).Create(9001,9001,{0,0,25600,12800,50});
    Check(fresh&&fresh.map!=old&&arenas.StartDuel(a,b,1,1),"idle arena definition could not bind a replacement map");
    Check(g_registry.get<ecs::ArenaState>(arena).map==fresh.map,"arena rebound to wrong map generation");
    Run(250); Run(500);
    Check(ecs::PlayerRuntime::GetArena(a)==arena&&packets[&aDesc].size()==1,"rebound arena did not deliver a playable duel");
}

void MapGeneration(CArenaManager& arenas,CBattleArena& battle,DESC& aDesc,DESC& bDesc){
    Reset(arenas,battle);arenas.AddArena(9001,100,100,110,100);const auto a=Make(1,&aDesc),b=Make(2,&bDesc);Check(arenas.StartDuel(a,b,2,1),"map generation fixture failed");
    const auto old=ecs::MapWorld::instance().MapRuntime().Find(9001);auto& maps=ecs::MapWorld::instance().MapRuntime();
    Check(maps.BeginDrain(old)&&maps.Retire(old),"arena map retirement failed");
    const auto fresh=ecs::map::Bootstrap(maps).Create(9001,9001,{0,0,25600,12800,50});Check(fresh&&fresh.map!=old,"arena map generation did not change");
    const auto count=notices.size();Run(2000);Check(notices.size()==count&&packets.empty()&&ecs::PlayerRuntime::GetArena(a)==entt::null&&ecs::MapWorld::instance().Activities().Size()==0,"old arena activity entered the replacement map");
    const auto beforeCleanup=warps.size(); ArenaSystem::EndDuel(OnlyArena());
    Check(warps.size()==beforeCleanup,"stale arena cleanup warped actors from replacement map");
    Check(arenas.StartDuel(a,b,1,1),"retired active arena could not be reused after cleanup");
}
}
LPHEART thecore_heart=&fixtureHeart;int passes_per_sec=25;int test_server=0;
int64_t thecore_pulse(){return fixtureHeart.pulse;}
uint32_t g_start_position[4][2]={{0,0},{100,200},{300,400},{500,600}};
char g_nation_name[4][32]={{0},"red","yellow","blue"};
UINT g_start_map[4]={0,1,2,3};
uint32_t arena_return_position[4][2]={{0,0},{100,200},{300,400},{500,600}};
const std::string& LocaleService_GetMapPath(){static const std::string path="arena-test";return path;}
ecs::MapWorld::MapWorld()=default;ecs::MapWorld::~MapWorld()=default;
CHARACTER_MANAGER::CHARACTER_MANAGER()=default;CHARACTER_MANAGER::~CHARACTER_MANAGER()=default;
entt::entity CHARACTER_MANAGER::FindEntityByPID(uint32_t pid){for(auto [e,a]:g_registry.view<Actor>().each())if(a.pid==pid)return e;return entt::null;}
entt::entity CHARACTER_MANAGER::SpawnMobRange(uint32_t,int32_t,int,int,int,int,bool,bool,bool){++stoneSpawns;return entt::null;}
entt::entity CHARACTER_MANAGER::SpawnMobEntity(uint32_t vnum,int32_t,int32_t,int32_t,int32_t,bool,int,bool){if(vnum==8616)++bossSpawns;return entt::null;}
size_t ecs::map_population::CountMonsters(ecs::map::MapHandle map){countedMaps.push_back(map);return monsterCount;}
void ecs::map_population::PurgeMonsters(ecs::map::MapHandle map){monsterPurgedMaps.push_back(map);monsterCount=0;if(onMonsterPurge){const auto callback=onMonsterPurge;callback();}}
void ecs::map_population::PurgeStones(ecs::map::MapHandle map){stonePurgedMaps.push_back(map);}
bool regen_do(const char*,int32_t,int,int,entt::entity,bool){++regenLoads;return true;}
CAsyncSQL::CAsyncSQL():m_queueLane(0){}CAsyncSQL::~CAsyncSQL()=default;
CSemaphore::CSemaphore()=default;CSemaphore::~CSemaphore()=default;
namespace quest{CQuestManager::CQuestManager()=default;CQuestManager::~CQuestManager()=default;NPC::NPC()=default;NPC::~NPC()=default;PC::PC():m_RunningQuestState(nullptr){}PC::~PC()=default;
int64_t CQuestManager::GetEventFlag(const std::string& flag){return flags[flag];}void CQuestManager::RequestSetEventFlag(const std::string& flag,int64_t value){flags[flag]=value;}}
namespace ecs::PlayerRuntime {
bool IsPC(entt::entity e){return g_registry.valid(e)&&g_registry.all_of<Actor>(e);}bool IsValid(entt::entity e){return IsPC(e);}
uint32_t GetPlayerID(entt::entity e){return Data(e).pid;}uint32_t GetPacketVID(entt::entity e){return Data(e).pid+1000;}
std::string_view GetName(entt::entity e){Data(e);return "arena-player";}uint8_t GetEmpire(entt::entity e){Data(e);return 1;}uint8_t GetGMLevel(entt::entity e){Data(e);return GM_PLAYER;}
int32_t GetMapIndex(entt::entity e){Data(e);return g_registry.get<ecs::MapIndex>(e).value;}
LPDESC GetDesc(entt::entity e){return Data(e).descriptor;}void StartRecoveryEvent(entt::entity e){Data(e);++recoveries;}void SetPosition(entt::entity e,int p){Data(e).position=p;}
void SetPotionLimit(entt::entity e,int count){Data(e).potion=count;}
void SetArena(entt::entity e,entt::entity arena){Data(e);g_registry.get_or_emplace<ecs::ArenaMembership>(e).arena=arena;}
entt::entity GetArena(entt::entity e){if(!IsPC(e))return entt::null;const auto* m=g_registry.try_get<ecs::ArenaMembership>(e);return m&&ArenaSystem::IsLive(m->arena)?m->arena:entt::null;}
void SetArenaObserverMode(entt::entity e,bool b){Data(e).observer=b;}
entt::entity FindByPlayerID(uint32_t pid){return CHARACTER_MANAGER::instance().FindEntityByPID(pid);}
}
namespace ecs::PointSystem {
uint64_t GetMaxHP(entt::entity e){Data(e);return 100;}uint64_t GetMaxSP(entt::entity e){Data(e);return 50;}
int64_t Get(entt::entity e,uint8_t type){return type==POINT_HP?Data(e).hp:Data(e).sp;}
void Change(entt::entity e,uint8_t type,int64_t value,bool,bool
#ifdef __ENABLE_BLOCK_EXP__
,bool
#endif
){if(type==POINT_HP)Data(e).hp+=value;else Data(e).sp+=value;}
}
void CombatSystem::SetPKMode(entt::entity e,uint8_t mode){Data(e).pkMode=mode;}
void ecs::VisibilitySystem::Reencode(entt::entity e){Data(e);++reencodes;}
void ecs::MovementSystem::SaveExitLocation(entt::entity e){Data(e);}
bool ecs::MovementSystem::WarpSet(entt::entity e,int32_t x,int32_t y,int32_t map){Data(e);warps.push_back(e);if(map)g_registry.get<ecs::MapIndex>(e).value=map;auto& p=g_registry.get<ecs::Position>(e);p.x=x;p.y=y;Invoke(onWarp,e);return true;}
bool ecs::MovementSystem::Show(entt::entity e,int32_t map,int32_t x,int32_t y,int32_t,bool){Data(e);g_registry.get<ecs::MapIndex>(e).value=map;auto& p=g_registry.get<ecs::Position>(e);p.x=x;p.y=y;Invoke(onShow,e);return true;}
void ecs::ChatSystem::Send(entt::entity e,uint8_t,const char*,...){Data(e);Invoke(onChat,e);}
void ecs::ChatSystem::SendNew(entt::entity e,uint8_t,uint32_t text,const char*,...){Data(e);notices.push_back(text);Invoke(onChat,e);}
void BroadcastNoticeNew(uint8_t,uint8_t,int32_t,uint32_t id,const char*,...){notices.push_back(id);if(onNotice){const auto callback=onNotice;callback(id);}}
void SendNoticeNew(uint8_t,uint8_t,int32_t,uint32_t id,const char*,...){notices.push_back(id);if(onNotice){const auto callback=onNotice;callback(id);}}
DESC::DESC(){m_socketHandle=1;m_accountTable={};}DESC::~DESC()=default;
void DESC::Packet(const void* data,int size){Check(data&&size>0,"invalid arena packet");const auto* bytes=static_cast<const uint8_t*>(data);packets[this].emplace_back(bytes,bytes+size);if(onPacket){const auto callback=onPacket;callback(this);}}
void DESC::SetPhase(int phase){Check(phase==PHASE_GAME,"unexpected arena descriptor phase");}
void DESC::Destroy(){Unexpected();}void DESC::OnInput(){Unexpected();}void DESC::OnPeerGone(){Unexpected();}void DESC::OnBytesWritten(std::size_t){Unexpected();}
CInputProcessor::CInputProcessor()=default;bool CInputProcessor::Process(DESC*,const void*,int,int&){Unexpected();}void CInputProcessor::Handshake(DESC*,const char*){Unexpected();}
CInputHandshake::CInputHandshake()=default;CInputHandshake::~CInputHandshake()=default;int CInputHandshake::Analyze(DESC*,uint8_t,const char*){Unexpected();}
int CInputLogin::Analyze(DESC*,uint8_t,const char*){Unexpected();}int CInputMain::Analyze(DESC*,uint8_t,const char*){Unexpected();}int CInputDead::Analyze(DESC*,uint8_t,const char*){Unexpected();}
int CInputDB::Analyze(DESC*,uint8_t,const char*){Unexpected();}bool CInputDB::Process(DESC*,const void*,int,int&){Unexpected();}
CInputP2P::CInputP2P()=default;int CInputP2P::Analyze(DESC*,uint8_t,const char*){Unexpected();}
CPacketInfo::CPacketInfo():m_pCurrentPacket(nullptr),m_dwStartTime(0){}CPacketInfo::~CPacketInfo()=default;
CPacketInfoCG::CPacketInfoCG()=default;CPacketInfoGG::CPacketInfoGG()=default;
CPacketInfoCG::~CPacketInfoCG()=default;CPacketInfoGG::~CPacketInfoGG()=default;
int main(){
    ecs::MapWorld world;CHARACTER_MANAGER characters;quest::CQuestManager quests;CArenaManager arenas;CBattleArena battle;DESC a,b,observer;
    if(!ecs::map::Bootstrap(world.MapRuntime()).Create(9001,9001,{0,0,25600,12800,50})||!ecs::map::Bootstrap(world.MapRuntime()).Create(190,190,{688000,245000,12800,12800,50}))return 1;
    fixtureHeart.passes_per_sec=25;
    try{DuelLifecycle(arenas,battle,a,b,observer);TimeoutsAndGenerations(arenas,battle,a,b);CallbackRetirement(arenas,battle,a,b,observer);BattleLifecycle(arenas,battle);BattlePopulation(arenas,battle);BattleMapReentry(arenas,battle);IdleArenaMapReplacement(arenas,battle,a,b);MapGeneration(arenas,battle,a,b);Reset(arenas,battle);std::cout<<"ARENA_LIFECYCLE_PASSED checks="<<checks<<'\n';return 0;}
    catch(const std::exception& e){std::cerr<<"ARENA_LIFECYCLE_FAILED "<<e.what()<<'\n';Reset(arenas,battle);return 1;}
}
