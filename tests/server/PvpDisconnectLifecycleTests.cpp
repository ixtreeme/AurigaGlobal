#include "TimerTestHarness.hpp"
// Compile the actual callback body in this fixture TU so its file-local slot
// can be driven without adding a production test hook or public PvP API.
#include "../../SRC/Server/GameServer/combat/pvp.cpp"
#include <functional>
#include <iostream>
#include <stdexcept>

#ifndef ENABLE_PVP_ADVANCED
#error This lifecycle fixture requires the production advanced duel callbacks.
#endif

entt::registry g_registry;
int passes_per_sec=25;
int test_server=0;
namespace {
timer_test::Harness scheduler;
int checks{},commands{},flagWrites{},refunds{};
std::function<void(uint32_t)> onNotice;
std::function<void()> onCommand,onFlag;
entt::entity absent{entt::null},survivor{entt::null};
bool missingFirst{};
ecs::timers::Handle successor;
void Check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
void Live(entt::entity actor){Check(ecs::IsCharacter(actor),"callback used a retired actor after outward reentry");}
entt::entity Character(){const auto e=g_registry.create();g_registry.emplace<ecs::TagCharacter>(e);return e;}
ecs::timers::Handle Arm(){
    auto info=ecs::timers::MakeData<TPVPCheckDisconnect>();
    info->ch=missingFirst?absent:survivor;info->victim=missingFirst?survivor:absent;
    return ecs::timers::Schedule(pvp_check_disconnect,std::move(info),25);
}
void Replace(){
    ecs::timers::Cancel(m_pCheckDisconnect);
    successor=Arm();m_pCheckDisconnect=successor;
}
void Reset(){
    onNotice={};onCommand={};onFlag={};
    ecs::timers::Cancel(m_pCheckDisconnect);scheduler.Clear();g_registry.clear();
    successor={};commands=flagWrites=refunds=0;
}
void Prepare(bool first){
    Reset();missingFirst=first;absent=Character();survivor=Character();g_registry.destroy(absent);
    m_pCheckDisconnect=Arm();
}
void NotificationReentry(bool first,uint32_t notification){
    Prepare(first);const auto original=m_pCheckDisconnect;
    onNotice=[&](uint32_t id){if(id==notification)Replace();};
    Check(scheduler.Invoke(original)==0,"disconnect callback continued its period after notification reentry");
    Check(successor&&m_pCheckDisconnect==successor&&ecs::timers::Valid(successor),"old notification cancelled its successor timer");
    Check(!ecs::timers::Valid(original)&&refunds==1,"notification reentry retained old work or duplicated refund");
    if(notification==514)Check(commands==0&&flagWrites==0,"old refund notification changed the new duel UI or flags");
    else Check(commands==1&&flagWrites>0,"terminal notification skipped original duel cleanup");
}
void RetiredActor(bool first,bool atFlag){
    Prepare(first);const auto original=m_pCheckDisconnect;
    if(atFlag)onFlag=[] {g_registry.destroy(survivor);};
    else onNotice=[](uint32_t id){if(id==514)g_registry.destroy(survivor);};
    Check(scheduler.Invoke(original)==0&&!g_registry.valid(survivor),"retired duel actor kept running");
    Check(refunds==1&&commands==(atFlag?1:0)&&flagWrites==(atFlag?1:0),"callback wrote beyond surviving actor retirement");
}
void CommandReentry(bool first){
    Prepare(first);const auto original=m_pCheckDisconnect;onCommand=[] {Replace();};
    Check(scheduler.Invoke(original)==0&&successor&&ecs::timers::Valid(successor),"command notification lost its replacement timer");
    Check(commands==1&&flagWrites==0,"old command continued into replacement duel flags");
}
void OrdinaryCompletion(bool first){
    Prepare(first);const auto original=m_pCheckDisconnect;
    Check(scheduler.Invoke(original)==0&&!m_pCheckDisconnect&&!ecs::timers::Valid(original),"ordinary disconnect timer did not finish");
    Check(refunds==1&&commands==1&&flagWrites>0,"ordinary refund and duel cleanup changed");
}
}

namespace ecs::timers {
Handle Schedule(Callback callback,std::unique_ptr<Data> data,int64_t delay){return scheduler.Schedule(callback,std::move(data),delay);}
bool Valid(Handle value){return scheduler.Valid(value);}
bool Cancel(Handle& value){return scheduler.Cancel(value);}
bool Cancel(Handle* value){return value&&scheduler.Cancel(*value);}
}
int64_t ecs::QuestSystem::GetFlag(entt::entity actor,std::string_view flag){Live(actor);return flag==BET_WINNER?23:0;}
void ecs::QuestSystem::SetFlag(entt::entity actor,std::string_view,int64_t value){
    Live(actor);Check(value==0,"duel cleanup changed flag reset value");++flagWrites;if(onFlag)onFlag();
}
void ecs::PointSystem::Change(entt::entity actor,uint8_t point,int64_t amount,bool,bool,bool){
    Live(actor);Check(point==POINT_GOLD&&amount==23,"disconnect refund formula changed");++refunds;
}
void ecs::ChatSystem::Send(entt::entity actor,uint8_t type,const char*,...){
    Live(actor);Check(type==CHAT_TYPE_COMMAND,"unexpected duel command category");++commands;if(onCommand)onCommand();
}
void ecs::ChatSystem::SendNew(entt::entity actor,uint8_t type,uint32_t id,const char*,...){
    Live(actor);Check(type==CHAT_TYPE_INFO&&(id==513||id==514),"unexpected duel notice");if(onNotice)onNotice(id);
}

// The production TU also contains the independent countdown/combat API. Its
// external leaves remain explicit failures so this fixture cannot accidentally
// drift from disconnect cleanup into a mocked duel-start implementation.
namespace { [[noreturn]] void UnexpectedLeaf(const char* name){throw std::runtime_error(std::string("unexpected PvP leaf: ")+name);} }
#define UNUSED_LEAF(signature) signature { UnexpectedLeaf(#signature); }
UNUSED_LEAF(LPDESC ecs::PlayerRuntime::GetDesc(entt::entity))
UNUSED_LEAF(uint32_t ecs::PlayerRuntime::GetPlayerID(entt::entity))
UNUSED_LEAF(uint8_t ecs::PlayerRuntime::GetEmpire(entt::entity))
UNUSED_LEAF(uint32_t ecs::PlayerRuntime::GetPacketVID(entt::entity))
UNUSED_LEAF(uint32_t ecs::PlayerRuntime::GetRaceNum(entt::entity))
UNUSED_LEAF(uint8_t ecs::PlayerRuntime::GetJob(entt::entity))
UNUSED_LEAF(std::string_view ecs::PlayerRuntime::GetName(entt::entity))
UNUSED_LEAF(int32_t ecs::PlayerRuntime::GetMapIndex(entt::entity))
UNUSED_LEAF(uint8_t ecs::PlayerRuntime::GetCharType(entt::entity))
UNUSED_LEAF(bool ecs::PlayerRuntime::IsPC(entt::entity))
UNUSED_LEAF(bool ecs::PlayerRuntime::IsNPC(entt::entity))
UNUSED_LEAF(bool ecs::PlayerRuntime::IsGuardNPC(entt::entity))
UNUSED_LEAF(void ecs::PlayerRuntime::SetHP(entt::entity,uint64_t))
UNUSED_LEAF(bool ecs::PlayerRuntime::IsObserverMode(entt::entity))
UNUSED_LEAF(int ecs::PlayerRuntime::GetDuelOption(entt::entity,const char*))
UNUSED_LEAF(void ecs::PlayerRuntime::SetDuelOption(entt::entity,const char*,int))
UNUSED_LEAF(bool CombatSystem::IsDead(entt::entity))
UNUSED_LEAF(void CombatSystem::SetKillerMode(entt::entity,bool))
UNUSED_LEAF(bool CombatSystem::IsKillerMode(entt::entity))
UNUSED_LEAF(uint8_t CombatSystem::GetPKMode(entt::entity))
UNUSED_LEAF(CAffect* AffectSystem::FindAffect(entt::entity,uint32_t,uint8_t))
UNUSED_LEAF(bool AffectSystem::RemoveAffect(entt::entity,uint32_t))
UNUSED_LEAF(void AffectSystem::SetPolymorph(entt::entity,uint32_t,bool))
UNUSED_LEAF(bool AffectSystem::IsPolymorphed(entt::entity))
UNUSED_LEAF(entt::entity ecs::SocialSystem::GetParty(entt::entity))
UNUSED_LEAF(CGuild* ecs::SocialSystem::GetGuild(entt::entity))
UNUSED_LEAF(int MountSystem::GetHorseLevel(entt::entity))
UNUSED_LEAF(int MountSystem::GetHorseGrade(entt::entity))
UNUSED_LEAF(bool MountSystem::StopRiding(entt::entity))
UNUSED_LEAF(eMountType GetMountLevelByVnum(uint32_t,bool))
UNUSED_LEAF(void PartySystem::Quit(entt::entity,uint32_t))
UNUSED_LEAF(void MountSystem::SummonHorse(entt::entity,bool,bool,uint32_t,const char*))
UNUSED_LEAF(uint32_t MountSystem::GetMountVnum(entt::entity))
UNUSED_LEAF(void MountSystem::SetMountVnum(entt::entity,uint32_t))
UNUSED_LEAF(entt::entity MountSystem::GetSummonedHorse(entt::entity))
UNUSED_LEAF(bool MountSystem::IsHorseRiding(entt::entity))
UNUSED_LEAF(void NetworkSyncSystem::BroadcastSpecificEffect(entt::registry&,entt::entity,const char*))
UNUSED_LEAF(void SendTypedEquipmentView(entt::entity,entt::entity,EquipmentViewContext))
UNUSED_LEAF(int64_t ecs::PointSystem::GetReal(entt::entity,uint8_t))
UNUSED_LEAF(uint64_t ecs::PointSystem::GetMaxHP(entt::entity))
UNUSED_LEAF(uint64_t ecs::PointSystem::GetMaxSP(entt::entity))
UNUSED_LEAF(int32_t ecs::PointSystem::GetLevel(entt::entity))
UNUSED_LEAF(unsigned long GetFastHash(const char*,size_t))
UNUSED_LEAF(void DESC::Packet(const void*,int))
UNUSED_LEAF(const DESC_MANAGER::DESC_SET& DESC_MANAGER::GetClientSet())
UNUSED_LEAF(entt::entity CHARACTER_MANAGER::FindEntity(uint32_t))
UNUSED_LEAF(entt::entity CHARACTER_MANAGER::FindEntityByPID(uint32_t))
UNUSED_LEAF(void PetSystem::UnsummonAll(entt::entity))
#undef UNUSED_LEAF

int main(){
    try{
        for(bool first:{false,true}){
            OrdinaryCompletion(first);NotificationReentry(first,513);NotificationReentry(first,514);
            CommandReentry(first);RetiredActor(first,false);RetiredActor(first,true);
        }
        Reset();std::cout<<"PvP disconnect checks passed: "<<checks<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';Reset();return 1;}
}
