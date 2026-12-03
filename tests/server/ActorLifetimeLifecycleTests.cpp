#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/ActorLifetimeService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/CharacterAccessors.hpp"
#include "../../SRC/Server/GameServer/ecs/components/combat_components.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/item/PreparedCampfire.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include <Core/Logging.hpp>
#include <functional>
#include <future>
#include <iostream>
#include <stdexcept>
#include <vector>

// Real actor-lifetime service, activity queue, map generations and membership.
// Destruction and victim/name/race/mining/random boundaries are controlled.
entt::registry g_registry;
int passes_per_sec=25,test_server=0;
LPHEART thecore_heart=nullptr;
int64_t thecore_pulse(){std::abort();}
namespace {
namespace lifetime=ecs::actor_lifetime;
using Kind=lifetime::Kind;
using State=lifetime::State;
int checks{},randomValue=900,randomCalls{},raceCalls{},miningCalls{},showCalls{};
bool showResult=true;
std::vector<entt::entity> destroyed;
std::function<void(entt::entity)> onDestroy,onVictim,onRace,onShow;
std::function<void()> onMining,onRandom;
void Check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
void Live(entt::entity actor){Check(ecs::IsCharacter(actor),"lifetime leaf accessed a retired/non-character actor");}
int64_t Pulse(){return ecs::MapWorld::instance().Activities().Pulse();}
void Advance(int64_t delta){ecs::UpdateMapActivities(Pulse()+delta);}
int Delay(Kind kind){return 25*(kind==Kind::Idle?300:kind==Kind::Ore?randomValue:40);}
bool Start(entt::entity actor,Kind kind){return kind==Kind::Idle?lifetime::StartIdle(actor):kind==Kind::Ore?lifetime::StartOre(actor):lifetime::StartCampfire(actor);}
ecs::map::MapHandle Publish(int index){
    const int base=index==1?0:12800;auto& maps=ecs::MapWorld::instance().MapRuntime();
    ecs::map::SectorBinding binding{ecs::map::SectorPackageAt(base,0),nullptr};
    if(!maps.Metadata().Region(index))Check(maps.Metadata().Define({index,"lifetime_"+std::to_string(index),{base,0,6400,6400,50}}),"lifetime metadata failed");
    return maps.Publish(index,index,{base,0,6400,6400,50},std::span(&binding,1));
}
void Place(entt::entity actor,int map){
    auto& membership=ecs::MapWorld::instance().MembershipOps();if(const auto previous=membership.OwnerOf(actor))membership.Remove(previous,actor);
    const int x=map==1?1000:13800;g_registry.get<ecs::MapIndex>(actor).value=map;g_registry.get<ecs::Position>(actor)={x,1000,0};
    Check(membership.Insert(membership.At(map,x,1000),actor),"lifetime fixture placement failed");
}
entt::entity Actor(bool placed=true,uint32_t race=20047){
    const auto actor=g_registry.create();g_registry.emplace<ecs::TagCharacter>(actor);g_registry.emplace<ecs::TagMonster>(actor);
    g_registry.emplace<ecs::CharacterType>(actor,static_cast<uint8_t>(CHAR_TYPE_MONSTER));g_registry.emplace<ecs::MapIndex>(actor,1);
    g_registry.emplace<ecs::Position>(actor,1000,1000,0);g_registry.emplace<ecs::PlayerName>(actor,"lifetime");
    g_registry.emplace<ecs::RaceState>(actor,race,0u);if(placed)Place(actor,1);return actor;
}
void Retire(entt::entity actor){
    Live(actor);destroyed.push_back(actor);if(onDestroy){auto callback=onDestroy;callback(actor);}
    if(g_registry.valid(actor))g_registry.destroy(actor);
}
struct Fixture {
    ecs::MapWorld world;
    CHARACTER_MANAGER manager;
    Fixture(){Check(bool(Publish(1))&&bool(Publish(2)),"lifetime maps failed");}
    ~Fixture(){Reset();}
    void Reset(){onDestroy={};onVictim={};onRace={};onShow={};onMining={};onRandom={};world.Activities().Clear();g_registry.clear();destroyed.clear();randomValue=900;randomCalls=raceCalls=miningCalls=showCalls=0;showResult=true;}
};
void DeadlinesAndRandomSelection(Fixture& f){
    for(Kind kind:{Kind::Idle,Kind::Ore,Kind::Campfire}){
        f.Reset();const auto actor=Actor(true,kind==Kind::Campfire?12000:20047);Check(Start(actor,kind),"lifetime start failed");const auto state=*lifetime::Read(actor,kind);
        Check(state.actor==actor&&state.kind==kind&&state.source==f.world.MapRuntime().Find(1)&&state.task,"lifetime snapshot identity incorrect");
        Check(Start(actor,kind)&&lifetime::Read(actor,kind)->task==state.task&&f.world.Activities().Size()==1,"duplicate start replaced/reset lifetime");
        Check(randomCalls==(kind==Kind::Ore?1:0),"ore lifetime random duration was redrawn by duplicate start");
        Advance(Delay(kind)-1);Check(destroyed.empty(),"lifetime expired before its original deadline");Advance(1);
        Check(destroyed==std::vector<entt::entity>{actor}&&!g_registry.valid(actor)&&!f.world.Activities().Valid(state.task),"lifetime did not expire exactly once");
        Advance(100000);Check(destroyed.size()==1,"one-shot lifetime caught up or repeated");
    }
    for(int selected:{420,661,900}){
        f.Reset();randomValue=selected;const auto actor=Actor();Check(lifetime::StartOre(actor),"ore RNG boundary setup failed");
        Advance(25*selected-1);Check(destroyed.empty(),"selected ore RNG lifetime expired early");Advance(1);
        Check(destroyed.size()==1&&randomCalls==1,"ore RNG selection was not used exactly");
    }
}
void IdleRetryAndIndependentKinds(Fixture& f){
    f.Reset();const auto actor=Actor(),enemy=Actor();g_registry.emplace<ecs::CombatTarget>(actor).target=enemy;
    lifetime::StartIdle(actor);const auto task=lifetime::Read(actor,Kind::Idle)->task;Advance(7500);
    Check(destroyed.empty()&&f.world.Activities().Valid(task),"engaged actor did not postpone idle destruction");
    Advance(100000);Check(destroyed.empty()&&f.world.Activities().Valid(task),"late idle retry caught up or retired engaged actor");
    g_registry.remove<ecs::CombatTarget>(actor);Advance(7499);Check(destroyed.empty(),"late idle retry lost its relative deadline");Advance(1);
    Check(destroyed==std::vector<entt::entity>{actor},"idle retry failed to retire the actor after combat");
    f.Reset();const auto nameless=Actor();g_registry.remove<ecs::PlayerName>(nameless);lifetime::StartIdle(nameless);Advance(7500);
    Check(destroyed==std::vector<entt::entity>{nameless},"idle retirement required an optional display name");
    f.Reset();const auto mapless=Actor(false);g_registry.remove<ecs::MapIndex>(mapless);Check(lifetime::StartIdle(mapless),"mapless legacy idle actor could not start");Advance(7500);
    Check(destroyed==std::vector<entt::entity>{mapless},"mapless idle actor did not expire");
    f.Reset();const auto both=Actor();lifetime::StartIdle(both);lifetime::StartOre(both);
    const auto ore=lifetime::Read(both,Kind::Ore)->task;Check(f.world.Activities().Size()==2,"independent lifetime kinds shared a slot");
    lifetime::Stop(both,Kind::Idle);Check(!lifetime::Read(both,Kind::Idle)&&lifetime::Read(both,Kind::Ore)->task==ore,"stopping idle cancelled ore");
    Advance(22500);Check(destroyed==std::vector<entt::entity>{both}&&f.world.Activities().Size()==0,"independent ore lifetime was lost");
    f.Reset();const auto all=Actor(true,12000);lifetime::StartIdle(all);lifetime::StartCampfire(all);
    Check(f.world.Activities().Size()==2,"idle and campfire lifetimes did not coexist");Advance(1000);
    Check(destroyed==std::vector<entt::entity>{all}&&f.world.Activities().Size()==0,"first actor death left peer lifetimes alive");
}
void PlacementAndGenerationSafety(Fixture& f){
    for(Kind kind:{Kind::Idle,Kind::Ore,Kind::Campfire}){
        f.Reset();const auto pending=Actor(false,kind==Kind::Campfire?12000:20047);Check(Start(pending,kind),"preplacement lifetime could not start");Place(pending,1);Advance(Delay(kind));
        Check(destroyed==std::vector<entt::entity>{pending},"normally placed pending actor lost its lifetime");
        f.Reset();const auto absent=Actor(false,kind==Kind::Campfire?12000:20047);Check(Start(absent,kind),"unplaced lifetime setup failed");Advance(Delay(kind));
        Check(!g_registry.valid(absent)&&destroyed==std::vector<entt::entity>{absent}&&!lifetime::Read(absent,kind),"unplaced actor lost its legacy lifetime expiration");
        f.Reset();const auto old=Actor(true,kind==Kind::Campfire?12000:20047);Start(old,kind);const auto snapshot=*lifetime::Read(old,kind);g_registry.destroy(old);const auto fresh=Actor();
        Check(old!=fresh&&entt::to_entity(old)==entt::to_entity(fresh),"lifetime fixture failed entity reuse");Advance(Delay(kind));
        Check(g_registry.valid(fresh)&&destroyed.empty()&&!f.world.Activities().Valid(snapshot.task),"old task adopted a recycled actor generation");
        f.Reset();const auto moved=Actor(true,kind==Kind::Campfire?12000:20047);Start(moved,kind);Place(moved,2);Advance(Delay(kind));
        Check(g_registry.valid(moved)&&destroyed.empty()&&!lifetime::Read(moved,kind),"old source lifetime retired a transferred actor");
    }
    f.Reset();const auto actor=Actor();lifetime::StartIdle(actor);const auto old=*lifetime::Read(actor,Kind::Idle);auto& maps=f.world.MapRuntime();
    Check(maps.BeginDrain(old.source),"lifetime map drain failed");Advance(7500);
    Check(g_registry.valid(actor)&&destroyed.empty()&&!lifetime::Read(actor,Kind::Idle),"draining map continued actor lifetime");
    Check(maps.Retire(old.source),"lifetime map retirement failed");const auto replacement=Publish(1);const auto fresh=Actor();Advance(7500);
    Check(replacement!=old.source&&g_registry.valid(fresh)&&destroyed.empty(),"old lifetime adopted same-index map successor");
}
void SourceLeavesRevalidate(Fixture& f){
    for(int leaf=0;leaf<3;++leaf)for(int action=0;action<5;++action){
        f.Reset();const auto actor=Actor();const Kind kind=leaf==0?Kind::Idle:Kind::Ore;Start(actor,kind);const auto old=*lifetime::Read(actor,kind);
        ecs::activity::Handle successor;
        auto callback=[&](entt::entity current){
            onVictim={};onRace={};onMining={};
            if(action==0)g_registry.destroy(current);
            if(action==1)lifetime::Stop(current,kind);
            if(action==2){lifetime::Stop(current,kind);Check(Start(current,kind),"leaf replacement start failed");successor=lifetime::Read(current,kind)->task;}
            if(action==3)Place(current,2);
            if(action==4)throw std::runtime_error("injected lifetime leaf failure");
        };
        if(leaf==0)onVictim=callback;if(leaf==1)onRace=callback;if(leaf==2)onMining=[&]{callback(actor);};
        bool caught{};try{Advance(Delay(kind));}catch(const std::runtime_error&){caught=true;}
        Check(destroyed.empty()&&!f.world.Activities().Valid(old.task),"stale or throwing lifetime leaf retired its owner");
        Check(caught==(action==4),"lifetime leaf exception propagation changed");
        if(action==2)Check(successor&&lifetime::Read(actor,kind)->task==successor&&f.world.Activities().Valid(successor),"old leaf completion erased successor lifetime");
        if(action==4)Check(!lifetime::Read(actor,kind),"throwing lifetime leaf stranded state");
    }
}
void OreAdmissionAndPrototypeChanges(Fixture& f){
    f.Reset();const auto wrong=Actor(true,0);Check(!lifetime::StartOre(wrong)&&randomCalls==0,"non-ore actor consumed RNG or started an ore lifetime");
    f.Reset();const auto actor=Actor();lifetime::StartOre(actor);g_registry.get<ecs::RaceState>(actor).baseRace=0;Advance(22500);
    Check(g_registry.valid(actor)&&destroyed.empty()&&!lifetime::Read(actor,Kind::Ore),"old ore lifetime retired a changed prototype");
    for(bool random:{false,true}){
        f.Reset();const auto source=Actor();auto retire=[&]{g_registry.destroy(source);};if(random)onRandom=retire;else onMining=retire;
        Check(!lifetime::StartOre(source)&&f.world.Activities().Size()==0,"ore admission callback retirement published a stale task");
    }
    for(bool random:{false,true}){
        f.Reset();const auto source=Actor();auto fail=[](){throw std::runtime_error("injected admission failure");};if(random)onRandom=fail;else onMining=fail;
        bool caught{};try{lifetime::StartOre(source);}catch(const std::runtime_error&){caught=true;}
        Check(caught&&g_registry.valid(source)&&!lifetime::Read(source,Kind::Ore)&&f.world.Activities().Size()==0,"throwing ore admission stranded a task");
    }
    f.Reset();const auto changed=Actor();lifetime::StartOre(changed);onRace=[&](entt::entity actor){g_registry.get<ecs::RaceState>(actor).baseRace=0;};Advance(22500);
    Check(g_registry.valid(changed)&&destroyed.empty()&&!lifetime::Read(changed,Kind::Ore),"race callback changed physical prototype but old return value retired actor");
    f.Reset();const auto fire=Actor(true,12000);Check(lifetime::StartCampfire(fire),"campfire lifetime setup failed");g_registry.get<ecs::RaceState>(fire).baseRace=0;Advance(1000);
    Check(g_registry.valid(fire)&&destroyed.empty()&&!lifetime::Read(fire,Kind::Campfire),"campfire lifetime retired a changed prototype");
    f.Reset();const auto raw=g_registry.create();Check(!lifetime::StartIdle(raw)&&!lifetime::StartOre(raw)&&!lifetime::StartCampfire(raw)&&!lifetime::StartIdle(entt::null),"invalid actor acquired a lifetime");
}
void StateRemovalAndConstructorReentry(Fixture& f){
    for(Kind kind:{Kind::Idle,Kind::Ore,Kind::Campfire})for(int action=0;action<3;++action){
        f.Reset();const auto actor=Actor(true,kind==Kind::Campfire?12000:20047);bool once{};ecs::activity::Handle winner;
        struct Construct {std::function<void(entt::registry&,entt::entity)> fn;void Run(entt::registry& reg,entt::entity actor){fn(reg,actor);}} observer{[&](entt::registry& reg,entt::entity current){
            if(once)return;once=true;if(action==0)reg.destroy(current);if(action==1)reg.remove<State>(current);
            if(action==2){Start(current,kind);if(const auto state=lifetime::Read(current,kind))winner=state->task;}
        }};
        {entt::scoped_connection connection=g_registry.on_construct<State>().connect<&Construct::Run>(observer);Start(actor,kind);}
        Check(f.world.Activities().Size()==(action==2?1u:0u),"construction callback leaked or duplicated lifetime");
        if(action==2)Check(winner&&lifetime::Read(actor,kind)->task==winner,"outer start overwrote construction successor");
    }
    f.Reset();const auto failed=Actor();
    struct Throwing {void Run(entt::registry&,entt::entity){throw std::runtime_error("injected state construction failure");}} throwing;
    bool caught{};{entt::scoped_connection connection=g_registry.on_construct<State>().connect<&Throwing::Run>(throwing);try{lifetime::StartIdle(failed);}catch(const std::runtime_error&){caught=true;}}
    Check(caught&&g_registry.valid(failed)&&!lifetime::Read(failed,Kind::Idle)&&f.world.Activities().Size()==0,"throwing construction stranded lifetime state");
    f.Reset();const auto actor=Actor();lifetime::StartIdle(actor);lifetime::StartOre(actor);g_registry.remove<State>(actor);Advance(22500);
    Check(g_registry.valid(actor)&&destroyed.empty()&&f.world.Activities().Size()==0,"removed state left a task that retired its actor");
    f.Reset();const auto source=Actor();lifetime::StartIdle(source);g_registry.remove<ecs::TagCharacter>(source);g_registry.remove<ecs::TagMonster>(source);Advance(7500);
    Check(g_registry.valid(source)&&destroyed.empty()&&f.world.Activities().Size()==0,"untyped lifetime owner was retired or revived");
}
void DestructionAndFinishReentry(Fixture& f){
    f.Reset();const auto old=Actor();lifetime::StartIdle(old);const auto expired=lifetime::Read(old,Kind::Idle)->task;
    entt::entity fresh=entt::null;
    onDestroy=[&](entt::entity actor){
        Check(!lifetime::Read(actor,Kind::Idle),"lifetime was not detached before external destruction");
        lifetime::Stop(actor);fresh=Actor();Check(lifetime::StartIdle(fresh),"destruction callback successor failed");
    };
    Advance(7500);Check(fresh!=entt::null&&g_registry.valid(fresh)&&lifetime::Read(fresh,Kind::Idle)&&!f.world.Activities().Valid(expired)&&destroyed.size()==1,"destruction callback lost successor actor lifetime");
    onDestroy={};Advance(7500);Check(destroyed.size()==2,"destruction successor did not expire independently");
    f.Reset();const auto transferred=Actor();lifetime::StartIdle(transferred);
    struct Transfer {void Run(entt::registry&,entt::entity actor){Place(actor,2);}} transfer;
    {entt::scoped_connection connection=g_registry.on_destroy<State>().connect<&Transfer::Run>(transfer);Advance(7500);}
    Check(g_registry.valid(transferred)&&g_registry.get<ecs::MapIndex>(transferred).value==2&&destroyed.empty(),"state removal callback transferred actor but stale destruction still ran");
    f.Reset();const auto source=Actor();lifetime::StartIdle(source);const auto task=lifetime::Read(source,Kind::Idle)->task;fresh=entt::null;
    struct Finish {entt::entity& fresh;void Run(entt::registry&,entt::entity){if(fresh!=entt::null)return;fresh=Actor();Check(lifetime::StartIdle(fresh),"finish callback start failed");}} finish{fresh};
    {entt::scoped_connection connection=g_registry.on_destroy<State>().connect<&Finish::Run>(finish);f.world.Activities().Cancel(task);}
    Check(fresh!=entt::null&&lifetime::Read(fresh,Kind::Idle)&&f.world.Activities().Size()==1,"finish removed a new full-actor successor");
    f.Reset();const auto throwing=Actor(true,12000);lifetime::StartCampfire(throwing);onDestroy=[](entt::entity){throw std::runtime_error("injected destroy failure");};
    bool caught{};try{Advance(1000);}catch(const std::runtime_error&){caught=true;}
    Check(caught&&g_registry.valid(throwing)&&!lifetime::Read(throwing,Kind::Campfire)&&f.world.Activities().Size()==0,"throwing destruction stranded a lifetime");
}
void IdleExpiryCanEnterCombat(Fixture& f){
    f.Reset();const auto actor=Actor(),enemy=Actor();lifetime::StartIdle(actor);const auto expired=lifetime::Read(actor,Kind::Idle)->task;
    struct EnterCombat {entt::entity actor,enemy;void Run(entt::registry& reg,entt::entity current){if(current==actor)reg.emplace_or_replace<ecs::CombatTarget>(actor).target=enemy;}} observer{actor,enemy};
    {entt::scoped_connection connection=g_registry.on_destroy<State>().connect<&EnterCombat::Run>(observer);Advance(7500);}
    const auto rearmed=lifetime::Read(actor,Kind::Idle);
    Check(g_registry.valid(actor)&&destroyed.empty()&&rearmed&&rearmed->task!=expired&&!f.world.Activities().Valid(expired)&&
        g_registry.get<ecs::CombatTarget>(actor).target==enemy,"expiry observer started combat but actor was retired or combat/lifetime lost");
    Advance(7499);Check(destroyed.empty(),"combat expiry rearm shortened its 300-second deadline");g_registry.remove<ecs::CombatTarget>(actor);Advance(1);
    Check(destroyed==std::vector<entt::entity>{actor},"combat-cleared actor did not retire on its independent rearmed deadline");
}
void AdmissionSuccessorWinsBeforeRandom(Fixture& f){
    for(bool mining:{false,true}){
        f.Reset();const auto actor=Actor();ecs::activity::Handle winner;
        auto arm=[&]{onRace={};onMining={};Check(lifetime::StartOre(actor),"admission callback could not arm winning ore task");winner=lifetime::Read(actor,Kind::Ore)->task;};
        if(mining)onMining=arm;else onRace=[&](entt::entity){arm();};
        Check(lifetime::StartOre(actor)&&winner&&lifetime::Read(actor,Kind::Ore)->task==winner&&f.world.Activities().Size()==1&&randomCalls==1,
            "outer ore admission redrew duration or replaced callback-created winner");
    }
}
void PreparedCampfireTransactions(Fixture& f){
    const auto prepare=[&](entt::entity actor){return typed_world::PreparedCampfire{actor,f.world.MapRuntime().Find(1),1,1000,1000,false};};
    f.Reset();const auto normal=Actor(false,12000);
    {auto pending=prepare(normal);Check(pending.Pending(),"actual prepared campfire did not capture pending actor");pending.Publish();pending.Publish();}
    Check(showCalls==1&&lifetime::Read(normal,Kind::Campfire)&&destroyed.empty(),"prepared campfire failed to publish exactly one lifetime");
    Advance(999);Check(destroyed.empty(),"prepared campfire shortened its 40-second lifetime");Advance(1);Check(destroyed==std::vector<entt::entity>{normal},"published campfire did not expire");
    f.Reset();const auto rollback=Actor(false,12000);{auto pending=prepare(rollback);}
    Check(showCalls==0&&destroyed==std::vector<entt::entity>{rollback},"unpublished campfire did not roll back its actor");
    f.Reset();const auto failed=Actor(false,12000);showResult=false;{auto pending=prepare(failed);pending.Publish();}
    Check(showCalls==1&&destroyed==std::vector<entt::entity>{failed}&&f.world.Activities().Size()==0,"failed Show leaked a campfire actor or lifetime");
    f.Reset();const auto throwing=Actor(false,12000);onShow=[](entt::entity){throw std::runtime_error("injected campfire Show failure");};bool caught{};
    {auto pending=prepare(throwing);try{pending.Publish();}catch(const std::runtime_error&){caught=true;}}
    Check(caught&&destroyed==std::vector<entt::entity>{throwing}&&f.world.Activities().Size()==0,"throwing Show did not roll back campfire exactly once");
    f.Reset();const auto moved=Actor(false,12000);onShow=[](entt::entity actor){Place(actor,2);};{auto pending=prepare(moved);pending.Publish();}
    Check(g_registry.valid(moved)&&g_registry.get<ecs::MapIndex>(moved).value==2&&destroyed.empty()&&!lifetime::Read(moved,Kind::Campfire),"old campfire transaction retired/adopted transferred actor");
    f.Reset();const auto adopted=Actor(false,12000);ecs::activity::Handle winner;
    onShow=[&](entt::entity actor){Check(lifetime::StartCampfire(actor),"Show callback could not adopt campfire");winner=lifetime::Read(actor,Kind::Campfire)->task;};
    {auto pending=prepare(adopted);pending.Publish();}
    Check(winner&&lifetime::Read(adopted,Kind::Campfire)->task==winner&&destroyed.empty()&&f.world.Activities().Size()==1,"campfire transaction overwrote/retired callback-owned lifetime");
    f.Reset();const auto old=Actor(false,12000);entt::entity fresh=entt::null;
    onShow=[&](entt::entity actor){g_registry.destroy(actor);fresh=Actor(false,12000);};{auto pending=prepare(old);pending.Publish();}
    Check(fresh!=entt::null&&fresh!=old&&g_registry.valid(fresh)&&destroyed.empty()&&f.world.Activities().Size()==0,"Show replacement actor was adopted or destroyed by old campfire transaction");
    f.Reset();const auto stale=Actor(false,12000);auto pending=prepare(stale);const auto source=pending.source;
    Check(f.world.MapRuntime().BeginDrain(source)&&f.world.MapRuntime().Retire(source),"campfire fixture old source retirement failed");const auto replacement=Publish(1);
    Place(stale,1);pending.Publish();
    Check(replacement!=source&&showCalls==0&&g_registry.valid(stale)&&destroyed.empty()&&f.world.Activities().Size()==0,"stale campfire source published into or retired a successor-map actor");
    f.Reset();const auto during=Actor(false,12000);const auto captured=f.world.MapRuntime().Find(1);
    onShow=[&](entt::entity actor){Check(f.world.MapRuntime().BeginDrain(captured)&&f.world.MapRuntime().Retire(captured),"Show source retirement failed");Check(bool(Publish(1)),"Show source replacement failed");Place(actor,1);};
    {auto transaction=prepare(during);transaction.Publish();}
    Check(g_registry.valid(during)&&destroyed.empty()&&f.world.Activities().Size()==0,"Show map-generation change adopted or destroyed successor actor");
}
void AccessGuards(Fixture& f){
    f.Reset();const auto actor=Actor();
    {ecs::map::queries::ReadScope scope;bool rejected{};try{lifetime::StartIdle(actor);}catch(const std::logic_error&){rejected=true;}Check(rejected&&f.world.Activities().Size()==0,"read-only traversal started a lifetime");}
    Check(std::async(std::launch::async,[&]{try{lifetime::StartOre(actor);}catch(const std::logic_error&){return true;}return false;}).get(),"worker started a lifetime");
    lifetime::StartIdle(actor);const auto snapshot=*lifetime::Read(actor,Kind::Idle);
    {ecs::map::queries::ReadScope scope;bool rejected{};try{lifetime::Stop(actor);}catch(const std::logic_error&){rejected=true;}Check(rejected&&lifetime::Current(snapshot),"read-only traversal stopped a lifetime");}
    Check(std::async(std::launch::async,[&]{try{lifetime::Read(actor,Kind::Idle);}catch(const std::logic_error&){return true;}return false;}).get(),"worker read lifetime state");
    Check(std::async(std::launch::async,[&]{try{lifetime::Current(snapshot);}catch(const std::logic_error&){return true;}return false;}).get(),"worker validated lifetime state");
    Check(std::async(std::launch::async,[&]{try{lifetime::Stop(actor,Kind::Idle);}catch(const std::logic_error&){return true;}return false;}).get(),"worker stopped a lifetime");
}
}
namespace ecs {MapWorld::MapWorld()=default;MapWorld::~MapWorld()=default;}
CHARACTER_MANAGER::CHARACTER_MANAGER()=default;
CHARACTER_MANAGER::~CHARACTER_MANAGER()=default;
void CHARACTER_MANAGER::DestroyCharacter(entt::entity actor){Retire(actor);}
namespace ecs::PlayerRuntime {
std::string_view GetName(entt::entity){throw std::runtime_error("lifetime service used an external name view instead of copied ECS name");}
uint32_t GetRaceNum(entt::entity actor){Live(actor);++raceCalls;const auto race=g_registry.get<ecs::RaceState>(actor).baseRace;if(onRace){auto callback=onRace;callback(actor);}return race;}
void DestroyCharacter(entt::entity actor){Retire(actor);}
}
namespace ecs::MovementSystem {
bool Show(entt::entity actor,int32_t map,int32_t x,int32_t y,int32_t z,bool motion){
    Live(actor);Check(map==1&&x==1000&&y==1000&&z==0&&!motion,"prepared campfire changed Show arguments");++showCalls;
    if(showResult)Place(actor,map);if(onShow){auto callback=onShow;callback(actor);}return showResult;
}
}
namespace CombatSystem {
entt::entity GetVictim(entt::entity actor){Live(actor);const auto* target=g_registry.try_get<ecs::CombatTarget>(actor);const auto victim=target&&g_registry.valid(target->target)?target->target:entt::entity(entt::null);if(onVictim){auto callback=onVictim;callback(actor);}return victim;}
}
namespace mining {bool IsVeinOfOre(uint32_t race){++miningCalls;if(onMining){auto callback=onMining;callback();}return race==20047;}}
int number_ex(int from,int to,const char*,int){Check(from==420&&to==900,"ore random duration bounds changed");++randomCalls;if(onRandom){auto callback=onRandom;callback();}return randomValue;}
std::shared_ptr<spdlog::logger> logging::GetLogger(){static auto value=std::make_shared<spdlog::logger>("actor-lifetime-test");return value;}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(){return logging::GetLogger();}
int main(){try{
    Fixture fixture;const auto run=[&](const char* name,auto fn){std::cerr<<"[actor-lifetime] "<<name<<'\n';fn(fixture);};
    run("DeadlinesAndRandomSelection",DeadlinesAndRandomSelection);run("IdleRetryAndIndependentKinds",IdleRetryAndIndependentKinds);
    run("PlacementAndGenerationSafety",PlacementAndGenerationSafety);run("SourceLeavesRevalidate",SourceLeavesRevalidate);
    run("OreAdmissionAndPrototypeChanges",OreAdmissionAndPrototypeChanges);run("StateRemovalAndConstructorReentry",StateRemovalAndConstructorReentry);
    run("DestructionAndFinishReentry",DestructionAndFinishReentry);run("IdleExpiryCanEnterCombat",IdleExpiryCanEnterCombat);
    run("AdmissionSuccessorWinsBeforeRandom",AdmissionSuccessorWinsBeforeRandom);run("PreparedCampfireTransactions",PreparedCampfireTransactions);run("AccessGuards",AccessGuards);fixture.Reset();
    Check(fixture.world.Activities().Size()==0&&g_registry.view<State>().begin()==g_registry.view<State>().end(),"lifetime fixture leaked work");
    std::cout<<"Actor lifetime lifecycle: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Actor lifetime lifecycle failure: "<<error.what()<<'\n';return 1;}}
