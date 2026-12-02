#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWaveService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/CharacterAccessors.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include <Core/Logging.hpp>
#include <algorithm>
#include <functional>
#include <future>
#include <iostream>
#include <map>
#include <limits>
#include <set>
#include <stdexcept>

// Production MapWaveService owns ECS state. These tests use its real map
// runtime and actor registry; only event metadata, spawn/destruction and notice
// delivery are controlled leaves. No legacy VID-based wave implementation is linked.
entt::registry g_registry;
int passes_per_sec = 25;
int test_server = 0;
uint8_t g_bChannel = 1;
namespace {
using Snapshot = ecs::wave::Snapshot;
using Runtime = ecs::wave::Runtime;
int checks{};
time_t now = 1000;
uint32_t nextVID = 100;
struct Actor { uint32_t race{}; bool dead{}; };
struct Spawn { uint32_t race{}; int32_t map{}, x{}, y{}; entt::entity actor{entt::null}; };
struct Notice { std::string text; int32_t map{}; bool global{}; };
std::map<uint8_t,TEventManagerData> events;
std::vector<Spawn> attempts;
std::vector<entt::entity> destroyed;
std::vector<Notice> notices;
std::function<bool(uint32_t,int32_t,int32_t)> acceptSpawn;
std::function<void(entt::entity)> onSpawn, onDestroy;
std::function<void()> onNotice, onLookup;
void Check(bool good,const char* why) { ++checks; if(!good)throw std::runtime_error(why); }
[[noreturn]] void Unexpected() { throw std::runtime_error("unexpected map-wave external service"); }
void Live(entt::entity actor) { Check(ecs::IsCharacter(actor),"wave accessed retired/non-character actor"); }
TEventManagerData Event(uint8_t kind,int count=0,uint16_t id=1) {
    TEventManagerData value{};value.eventID=id;value.eventIndex=kind;value.eventStatus=true;
    value.value[0]=static_cast<uint32_t>(count);return value;
}
void Enable(uint8_t kind,int count=0,uint16_t id=1) { events[kind]=Event(kind,count,id); }
entt::entity Character(uint32_t race,int map=1,int x=8100,int y=6600,uint32_t vid=0) {
    const auto actor=g_registry.create();g_registry.emplace<ecs::TagCharacter>(actor);
    g_registry.emplace<ecs::TagMonster>(actor);g_registry.emplace<ecs::RaceState>(actor,race,0u);g_registry.emplace<ecs::VIDComponent>(actor,vid?vid:nextVID++);
    g_registry.emplace<ecs::MapIndex>(actor,map);g_registry.emplace<ecs::Position>(actor,x,y,0);
    g_registry.emplace<Actor>(actor,race,false);
    auto& membership=ecs::MapWorld::instance().MembershipOps();const auto sector=membership.At(map,x,y);
    Check(bool(sector)&&membership.Insert(sector,actor),"fixture actor did not join the actual ECS sector");
    return actor;
}
size_t Actors() { const auto view=g_registry.view<Actor>();return size_t(std::distance(view.begin(),view.end())); }
size_t Controllers() { const auto view=g_registry.view<ecs::wave::State>();return size_t(std::distance(view.begin(),view.end())); }
ecs::map::MapHandle PublishMap() {
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    if(!maps.Metadata().Region(1))Check(maps.Metadata().Define({1,"map_wave_fixture",{0,0,64000,64000,50}}),"wave map metadata fixture failed");
    std::vector<ecs::map::SectorBinding> sectors;
    for(int x=0;x<64000;x+=6400)for(int y=0;y<64000;y+=6400)
        sectors.push_back({ecs::map::SectorPackageAt(x,y),nullptr});
    return ecs::MapWorld::instance().MapRuntime().Publish(1,1,{0,0,64000,64000,50},sectors);
}
std::optional<Snapshot> Read(Runtime& waves,uint8_t kind=TANAKA_EVENT) { return waves.Read(waves.Find(kind)); }
std::vector<entt::entity> Members(Runtime& waves,uint8_t kind=TANAKA_EVENT) { const auto value=Read(waves,kind);return value?value->members:std::vector<entt::entity>{}; }
struct Fixture {
    Runtime& waves;
    void Reset() {
        onSpawn={};onDestroy={};onNotice={};onLookup={};acceptSpawn={};events.clear();
        waves.Clear();g_registry.clear();attempts.clear();destroyed.clear();notices.clear();now=1000;
        Check(Controllers()==0,"wave reset left an owning ECS controller");
    }
    void Update(int pulse=25) { waves.Update(pulse); }
};
void GridDefaultsAndSnapshots(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT);f.Update(1);
    Check(attempts.empty(),"wave spawned outside the one-second cadence");
    f.Update(25);const auto value=Read(f.waves);
    Check(value&&value->event.eventIndex==TANAKA_EVENT&&value->event.eventID==1&&value->mobVnum==5000&&value->mapIndex==1,
        "Tanaka controller lost its copied event/prototype/map identity");
    Check(value->map==ecs::MapWorld::instance().MapRuntime().Find(1)&&value->entity==f.waves.Find(TANAKA_EVENT)&&value->hadWave,
        "wave did not capture its exact live map/controller generation");
    Check(value->members.size()==300&&attempts.size()==300&&Actors()==300,"default wave did not fill 300 actors");
    Check(attempts.front().x==8100&&attempts.front().y==6600,"wave grid origin changed");
    for(const auto& item:attempts) {
        const int x=item.x/100,y=item.y/100;
        Check(item.race==5000&&item.map==1&&x>=81&&x<=450&&y>=66&&y<=450&&(x-81)%20==0&&(y-66)%20==0,
            "wave left the original tile grid");
        Check(!(x>=249&&x<=298&&y>=233&&y<=278),"wave spawned inside the GM safe rectangle");
    }
    auto copy=*value;copy.name="modified";copy.members.clear();copy.event.value[0]=7;
    Check(Read(f.waves)->members.size()==300&&Read(f.waves)->event.value[0]==0&&Read(f.waves)->name!="modified",
        "read snapshot modified authoritative ECS state");
    const auto count=attempts.size();f.Update(50);Check(attempts.size()==count,"wave refilled while its actors remained alive");
}
void SkippedPulsesCannotStarvePolling(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,1);f.Update(1);f.Update(24);
    Check(attempts.empty(),"initial wave polled before its first one-second deadline");
    f.Update(26);
    Check(attempts.size()==1&&Members(f.waves).size()==1&&Read(f.waves)->nextPollPulse==50,
        "coalesced heartbeat skipped the due-25 poll or failed to advance its aligned deadline");
    auto actor=Members(f.waves).front();g_registry.get<Actor>(actor).dead=true;ecs::wave::NotifyDeath(actor);
    f.Update(27);f.Update(49);
    Check(attempts.size()==1,"wave refilled before the next aligned one-second deadline");
    f.Update(50);
    Check(attempts.size()==2&&Members(f.waves).size()==1&&Read(f.waves)->nextPollPulse==75,
        "wave lost the aligned poll after a delayed heartbeat");
    actor=Members(f.waves).front();g_registry.get<Actor>(actor).dead=true;ecs::wave::NotifyDeath(actor);
    f.Update(1000);
    Check(attempts.size()==3&&Members(f.waves).size()==1&&Read(f.waves)->nextPollPulse==1025,
        "late polling replayed missed waves or failed to advance past the current heartbeat");
    actor=Members(f.waves).front();g_registry.get<Actor>(actor).dead=true;ecs::wave::NotifyDeath(actor);
    f.Update(1000);f.Update(1001);f.Update(1024);
    Check(attempts.size()==3,"duplicate/early heartbeat caused catch-up polling within the same interval");
    f.Update(1025);
    Check(attempts.size()==4&&Members(f.waves).size()==1,"wave stopped polling after a large heartbeat gap");

    // Reproduce a coalesced owner loop whose invocations never land exactly on
    // a multiple of passes_per_sec. The old modulo gate never spawned here.
    f.Reset();Enable(TANAKA_EVENT,1);f.Update(1);
    for(int pulse=26;pulse<=126;pulse+=25) {
        f.Update(pulse);
        Check(attempts.size()==size_t((pulse-1)/25)&&Members(f.waves).size()==1,
            "non-aligned heartbeat sequence starved a due wave poll");
        actor=Members(f.waves).front();g_registry.get<Actor>(actor).dead=true;ecs::wave::NotifyDeath(actor);
    }
    events.clear();f.Update(127);
    Check(Controllers()==0&&!Read(f.waves),"inactive event cleanup waited for the polling deadline");

    // Clear the newly spawned wave synchronously from its notice callback.
    // Even with no surviving members, one late update must not replay all the
    // missed one-second polls and create a burst of replacement waves.
    f.Reset();Enable(TANAKA_EVENT,1);f.Update(1);
    onNotice=[&]{for(auto member:Members(f.waves)){g_registry.get<Actor>(member).dead=true;ecs::wave::NotifyDeath(member);}};
    f.Update(1000);f.Update(1000);
    Check(attempts.size()==1&&Members(f.waves).empty(),"late poll replayed missed waves after callback-time population release");
    f.Update(1025);onNotice={};
    Check(attempts.size()==2,"population release lost the next independent poll after a late update");

    f.Reset();Enable(TANAKA_EVENT,1);f.Update(26);f.Update(49);
    Check(attempts.empty(),"new mid-second activation polled before its first eligible aligned deadline");
    f.Update(51);
    Check(attempts.size()==1&&Read(f.waves)->nextPollPulse==75,
        "new mid-second activation starved when its first deadline was crossed between updates");
}
void PollDeadlineSurvivesPulseWrap(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,1);
    f.Update(static_cast<int32_t>(uint32_t{0xfffffff5u})); // first deadline is 2^32 + 4
    f.Update(static_cast<int32_t>(uint32_t{0xffffffffu}));
    Check(attempts.empty(),"wave fired before its post-wrap aligned deadline");
    f.Update(5);
    const auto value=Read(f.waves);
    Check(attempts.size()==1&&value&&value->nextPollPulse==uint64_t{4294967325ull},
        "32-bit heartbeat wrap starved or truncated the wave polling deadline");
    const auto actor=value->members.front();g_registry.get<Actor>(actor).dead=true;ecs::wave::NotifyDeath(actor);
    f.Update(5);f.Update(28);Check(attempts.size()==1,"wrapped deadline caused a duplicate or premature refill");
    f.Update(29);Check(attempts.size()==2,"wrapped heartbeat lost its next one-second poll");
}
void CountClampsAndGridExhaustion(Fixture& f) {
    for(int count:{1,3,1000,1001}) {
        f.Reset();Enable(TANAKA_EVENT,count);f.Update();
        const auto expected=size_t(count<1000?count:376);
        Check(Read(f.waves)&&Members(f.waves).size()==expected&&attempts.size()==expected,
            "override/clamp/grid-exhaustion changed wave capacity");
    }
    f.Reset();Enable(TANAKA_EVENT,1);int rejected{};
    acceptSpawn=[&](uint32_t,int32_t,int32_t){return rejected++>=10;};f.Update();
    Check(attempts.size()==11&&Members(f.waves).size()==1,"failed grid points counted toward the requested live wave");
}
void RetryAndImmediateStop(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,2);acceptSpawn=[](uint32_t,int32_t,int32_t){return false;};f.Update();
    const auto first=Read(f.waves);Check(first&&first->members.empty()&&attempts.size()==376&&first->nextRetryTime==1005,
        "blocked spawn did not retain a five-second retry");
    now=1004;f.Update(50);Check(attempts.size()==376,"blocked wave retried before its deadline");
    now=1005;f.Update(75);Check(attempts.size()==752,"failed wave did not retry after five seconds");
    events.erase(TANAKA_EVENT);f.Update(76);
    Check(!Read(f.waves)&&Controllers()==0,"event stop waited for retry or one-second spawn cadence");
    f.Reset();Enable(TANAKA_EVENT,2);f.Update();const auto live=Members(f.waves);
    events.clear();f.Update(26);
    Check(destroyed.size()==2&&!Read(f.waves),"inactive event did not clean its entire outstanding wave immediately");
    for(auto actor:live)Check(!g_registry.valid(actor),"inactive wave left a tracked actor alive");
}
void DeathAndPurgeRelease(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,2);f.Update();const auto first=Members(f.waves);
    g_registry.get<Actor>(first[0]).dead=true;ecs::wave::NotifyDeath(first[0]);f.Update(50);
    Check(attempts.size()==2&&Members(f.waves).size()==1,"partial death refilled a nonempty wave");
    g_registry.get<Actor>(first[1]).dead=true;f.waves.NotifyDeath(first[1]);
    const auto noticeCount=notices.size();f.Update(75);
    Check(attempts.size()==4&&Members(f.waves).size()==2,"last death did not release the next wave");
    Check(notices.size()==noticeCount+3,"death-triggered release added a prune-only clear notice");
    const auto second=Members(f.waves);const auto noticeBeforePurge=notices.size();for(auto actor:second)g_registry.destroy(actor);
    const auto before=attempts.size();f.Update(100);
    Check(attempts.size()==before+2&&Members(f.waves).size()==2,"raw actor purge did not release the population");
    Check(notices.size()==noticeBeforePurge+4,"raw purge lost the legacy map-clear notice before refill");
    f.Reset();Enable(GOLDEN_FROG_EVENT,1);f.Update();const auto frog=Members(f.waves,GOLDEN_FROG_EVENT).front();
    g_registry.get<Actor>(frog).dead=true;const auto beforeStone=notices.size();f.Update(50);
    Check(notices.size()==beforeStone+4&&Members(f.waves,GOLDEN_FROG_EVENT).size()==1,
        "pruned stone death lost its legacy map-clear notice and refill");
}
void IndependentKindsAndActivation(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,2,10);Enable(GOLDEN_FROG_EVENT,3,11);f.Update();
    const auto tanaka=Read(f.waves),frogs=Read(f.waves,GOLDEN_FROG_EVENT);
    Check(tanaka&&frogs&&tanaka->entity!=frogs->entity&&tanaka->members.size()==2&&frogs->members.size()==3&&frogs->mobVnum==124,
        "independent calendar events shared a wave controller or members");
    events.erase(TANAKA_EVENT);f.Update(26);
    Check(!Read(f.waves)&&Members(f.waves,GOLDEN_FROG_EVENT)==frogs->members&&destroyed.size()==2,
        "stopping Tanaka changed Golden Frog ownership");
    for(auto actor:frogs->members)Check(g_registry.valid(actor),"one wave cleanup destroyed another event's actor");
    events[GOLDEN_FROG_EVENT].value[0]=1;f.Update(50);
    // A changed definition may replace the old controller immediately; in either
    // case it must preserve only actors with a confirmed current relation.
    const auto updated=Read(f.waves,GOLDEN_FROG_EVENT);
    Check(updated&&updated->event.value[0]==1&&updated->members==frogs->members,
        "active count update killed the outstanding wave or retained a borrowed/stale row");
    for(auto actor:frogs->members)Check(g_registry.valid(actor),"count override retired actors before the previous wave cleared");
}
void IdentityAndUnownedActorSafety(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,1);f.Update();const auto original=Read(f.waves);const auto old=original->members.front();
    const auto vid=g_registry.get<ecs::VIDComponent>(old).value;g_registry.destroy(old);
    const auto replacement=Character(5000,1,8100,6600,vid);
    Check(replacement!=old,"fixture did not recycle an actor generation");
    f.waves.NotifyDeath(old);events.clear();f.Update(26);
    Check(g_registry.valid(replacement)&&std::find(destroyed.begin(),destroyed.end(),replacement)==destroyed.end(),
        "stale VID/entity death or cleanup adopted an unrelated replacement");
    Check(!f.waves.Current(*original),"destroyed controller snapshot remained current");
    f.Reset();Enable(TANAKA_EVENT,1);f.Update();const auto member=Members(f.waves).front();
    const auto stranger=Character(5000);f.waves.NotifyDeath(stranger);
    Check(Members(f.waves)==std::vector<entt::entity>{member},"unowned same-race actor death changed wave membership");
}
void MapGenerationAndUnhosted(Fixture& f) {
    f.Reset();auto& maps=ecs::MapWorld::instance().MapRuntime();const auto old=maps.Find(1);
    Check(maps.BeginDrain(old)&&maps.Retire(old),"wave test map retirement failed");
    Enable(TANAKA_EVENT,1);f.Update();Check(attempts.empty()&&!Read(f.waves),"unhosted map created a simulated wave");
    const auto first=PublishMap();
    Check(bool(first)&&first!=old,"wave map did not publish a new generation");f.Update(50);
    const auto snapshot=Read(f.waves);Check(snapshot&&snapshot->map==first&&snapshot->members.size()==1,"newly hosted map did not receive its own controller");
    const auto actor=snapshot->members.front();Check(maps.BeginDrain(first)&&maps.Retire(first),"captured wave map retirement failed");
    const auto fresh=PublishMap();
    Check(fresh!=first&&!f.waves.Current(*snapshot),"wave snapshot silently adopted a same-index successor map");
    auto& membership=ecs::MapWorld::instance().MembershipOps();const auto& location=g_registry.get<ecs::Position>(actor);
    Check(membership.Insert(membership.At(1,location.x,location.y),actor),"wave fixture actor did not transfer to the successor map generation");
    f.Update(75);const auto successor=Read(f.waves);
    Check(successor&&successor->entity!=snapshot->entity&&successor->map==fresh,"replacement map reused the old controller generation");
    Check(g_registry.valid(actor)&&!g_registry.all_of<ecs::wave::Member>(actor),"old wave cleanup destroyed its transferred actor or kept its obsolete relation");
}
void SpawnCallbackStopAndReplacement(Fixture& f) {
    for(bool replace:{false,true}) {
        f.Reset();Enable(TANAKA_EVENT,3);entt::entity successor=entt::null;bool fired{};
        onSpawn=[&](entt::entity){if(fired)return;fired=true;const auto old=f.waves.Find(TANAKA_EVENT);events.clear();f.waves.Destroy(old);
            if(replace){Enable(TANAKA_EVENT,1,2);f.Update(25);successor=f.waves.Find(TANAKA_EVENT);}};
        f.Update();onSpawn={};
        Check(fired&&attempts.size()==1,"retired wave continued spawning after its spawn callback");
        Check(Actors()==0,"cancelled spawn publication leaked the unconfirmed actor");
        if(replace){f.Update(50);const auto value=Read(f.waves);Check(value&&value->event.eventID==2&&value->members.size()==1,
            "callback-created activation was lost or modified by the old spawn continuation");}
        else Check(!Read(f.waves),"stopped activation retained its original controller");
    }
}
void NoticeAndCleanupReentry(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,2);bool once{};
    onNotice=[&]{if(once)return;once=true;events.clear();f.waves.Clear();};f.Update();onNotice={};
    Check(once&&notices.size()==1&&Actors()==0&&!Read(f.waves),"retired wave continued notice fanout or left spawned actors");
    f.Reset();Enable(TANAKA_EVENT,2);f.Update();const auto old=Read(f.waves);entt::entity successor=entt::null;
    bool replaced{};onDestroy=[&](entt::entity){if(replaced)return;replaced=true;Enable(TANAKA_EVENT,1,2);f.Update(50);successor=f.waves.Find(TANAKA_EVENT);};
    events.clear();f.waves.Destroy(old->entity);onDestroy={};f.Update(75);
    const auto current=Read(f.waves);Check(replaced&&current&&current->entity!=old->entity&&current->event.eventID==2&&current->members.size()==1,
        "cleanup callback lost a replacement activation or adopted its actors");
}
void ActivationReplacementHonorsNestedClear(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,2,1);f.Update();const auto old=*Read(f.waves);
    const auto spawned=attempts.size();bool cleared{};
    Enable(TANAKA_EVENT,1,2);
    onDestroy=[&](entt::entity){if(!cleared){cleared=true;f.waves.Clear();}};
    f.Update(50);onDestroy={};
    Check(cleared&&!g_registry.valid(old.entity)&&Controllers()==0&&Actors()==0,
        "activation replacement revived a controller after its destruction callback cleared the runtime");
    Check(attempts.size()==spawned&&f.waves.Find(TANAKA_EVENT)==entt::null,
        "outer update spawned a new activation after nested clear won");
    f.Update(75);const auto next=Read(f.waves);
    Check(next&&next->entity!=old.entity&&next->event.eventID==2&&next->members.size()==1,
        "nested clear incorrectly disabled the next independent calendar update");
}
void MemberRemovalCanTransferActor(Fixture& f) {
    auto& world=ecs::MapWorld::instance();auto& maps=world.MapRuntime();
    if(!maps.Metadata().Region(2))Check(maps.Metadata().Define({2,"wave_transfer_destination",{128000,0,64000,64000,50}}),
        "wave transfer destination metadata failed");
    if(!maps.Find(2)) {
        std::vector<ecs::map::SectorBinding> sectors;
        for(int x=128000;x<192000;x+=6400)for(int y=0;y<64000;y+=6400)
            sectors.push_back({ecs::map::SectorPackageAt(x,y),nullptr});
        Check(bool(maps.Publish(2,2,{128000,0,64000,64000,50},sectors)),"wave transfer destination publication failed");
    }
    const auto destination=maps.Find(2);
    for(bool discard:{false,true}) {
        f.Reset();Enable(TANAKA_EVENT,1);entt::entity actor=entt::null;int transfers{};
        struct Transfer {
            int& calls;
            void Run(entt::registry& actors,entt::entity entity) {
                ++calls;
                Check(ecs::IsCharacter(entity),"member removal notified after its actor was already destroyed");
                actors.get<ecs::MapIndex>(entity).value=2;
                actors.get<ecs::Position>(entity)={136100,6600,0};
                auto& membership=ecs::MapWorld::instance().MembershipOps();
                Check(membership.Insert(membership.At(2,136100,6600),entity),
                    "member removal callback did not transfer the actual actor membership");
            }
        } transfer{transfers};
        entt::scoped_connection onRemove=g_registry.on_destroy<ecs::wave::Member>().connect<&Transfer::Run>(transfer);
        if(discard) {
            struct Invalidate {
                void Run(entt::registry&,entt::entity) { events.clear(); }
            } invalidate;
            entt::scoped_connection onConstruct=g_registry.on_construct<ecs::wave::Member>().connect<&Invalidate::Run>(invalidate);
            f.Update();
            Check(attempts.size()==1,"discard transfer fixture created more than its original spawn");
            actor=attempts.front().actor;
            const auto candidate=f.waves.Find(TANAKA_EVENT);
            if(candidate!=entt::null)f.waves.Destroy(candidate);
        } else {
            f.Update();const auto old=*Read(f.waves);actor=old.members.front();
            f.waves.Destroy(old.entity);
        }
        Check(transfers==1&&g_registry.valid(actor)&&g_registry.all_of<Actor>(actor),
            "old cleanup destroyed the actor transferred by its Member removal callback");
        Check(g_registry.get<ecs::MapIndex>(actor).value==2&&
            maps.ReadSector(world.MembershipOps().OwnerOf(actor)).map==destination,
            "member removal transfer lost the captured destination generation");
        Check(!g_registry.all_of<ecs::wave::Member>(actor)&&destroyed.empty()&&Controllers()==0,
            "old cleanup retained its relation or issued destruction after transfer");
    }
}
void RawControllerAndConstruction(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,2);f.Update();const auto old=*Read(f.waves);
    g_registry.destroy(old.entity);
    Check(Actors()==0&&!f.waves.Read(old.entity)&&f.waves.Find(TANAKA_EVENT)==entt::null,"raw controller destruction left members/index");
    f.Update(50);Check(Read(f.waves)&&Read(f.waves)->entity!=old.entity,"raw destruction prevented fresh activation publication");
    for(int mode=0;mode<5;++mode) {
        f.Reset();Enable(TANAKA_EVENT,1);
        struct Observer {int mode;void Run(entt::registry& actors,entt::entity entity){
            if(mode==0)actors.remove<ecs::wave::State>(entity);
            if(mode==1)actors.destroy(entity);
            if(mode==2)throw std::runtime_error("injected wave constructor failure");
            if(mode==3)actors.get<ecs::wave::State>(entity).runtime=std::numeric_limits<uint64_t>::max();
            if(mode==4)actors.get<ecs::wave::State>(entity).data.entity=entt::null;
        }} observer{mode};
        entt::scoped_connection connection=g_registry.on_construct<ecs::wave::State>().connect<&Observer::Run>(observer);
        bool caught{};try{f.Update();}catch(const std::runtime_error&){caught=true;}
        Check((mode!=2||caught)&&Controllers()==0&&attempts.empty()&&Actors()==0,
            "constructor observer left a partial controller or started a wave");
    }
}
void LookupRetirementCannotValidateOldState(Fixture& f) {
    for(int mode=0;mode<3;++mode) {
        f.Reset();Enable(TANAKA_EVENT,1);f.Update();const auto old=*Read(f.waves);
        onLookup=[&]{onLookup={};f.waves.Destroy(old.entity);if(mode==2)f.Update(50);};
        if(mode==0)Check(!f.waves.Current(old),"calendar callback retired a controller but its snapshot stayed current");
        else Check(!f.waves.Read(old.entity),"read returned destroyed/replaced state after calendar callback");
        onLookup={};Check(!g_registry.valid(old.entity),"calendar callback did not retire the original controller generation");
        if(mode==2)Check(Read(f.waves)&&Read(f.waves)->entity!=old.entity&&Members(f.waves).size()==1,
            "old snapshot validation erased or adopted its callback-created replacement");
    }
}
void FailuresAndAccessGuards(Fixture& f) {
    f.Reset();Enable(TANAKA_EVENT,1);acceptSpawn=[](uint32_t,int32_t,int32_t)->bool{throw std::runtime_error("spawn failure");};
    bool caught{};try{f.Update();}catch(const std::runtime_error&){caught=true;}
    acceptSpawn={};Check(caught,"spawn exception was hidden");events.clear();f.Update(26);Check(!Read(f.waves),"throwing spawn stranded an unretirable controller");
    f.Reset();Enable(TANAKA_EVENT,2);f.Update();const auto beforeFailure=*Read(f.waves);bool failedDestroy{};
    onDestroy=[&](entt::entity){if(!failedDestroy){failedDestroy=true;throw std::runtime_error("destroy failure");}};
    caught=false;try{f.waves.Destroy(beforeFailure.entity);}catch(const std::runtime_error&){caught=true;}onDestroy={};
    Check(caught&&failedDestroy&&destroyed.size()==2&&!g_registry.valid(beforeFailure.entity),"throwing destruction stranded controller or skipped the remaining cohort");
    for(auto actor:beforeFailure.members)Check(!g_registry.valid(actor)||!g_registry.all_of<ecs::wave::Member>(actor),"throwing cleanup kept an original relation");
    f.Reset();Enable(TANAKA_EVENT,1);f.Update();const auto old=*Read(f.waves);
    {ecs::map::queries::ReadScope scope;bool rejected{};try{f.waves.Clear();}catch(const std::logic_error&){rejected=true;}
        Check(rejected&&f.waves.Current(old),"read-only traversal changed wave state");
        rejected=false;try{ecs::wave::NotifyDeath(old.members.front());}catch(const std::logic_error&){rejected=true;}
        Check(rejected&&Members(f.waves)==old.members,"free death hook mutated wave state inside a read-only traversal");
        rejected=false;try{ecs::wave::Update(25);}catch(const std::logic_error&){rejected=true;}
        Check(rejected&&f.waves.Current(old),"free update initialized/mutated a runtime inside a read-only traversal");}
    Check(std::async(std::launch::async,[&]{try{f.waves.Read(old.entity);}catch(const std::logic_error&){return true;}return false;}).get(),
        "worker thread read live wave state");
    Check(std::async(std::launch::async,[&]{try{ecs::wave::NotifyDeath(old.members.front());}catch(const std::logic_error&){return true;}return false;}).get(),
        "free death hook mutated wave state from a worker thread");
    Check(std::async(std::launch::async,[&]{try{ecs::wave::Update(25);}catch(const std::logic_error&){return true;}return false;}).get(),
        "free update initialized or mutated a runtime on a worker thread");
    f.Reset();Enable(TANAKA_EVENT,1);bool nested{};onSpawn=[&](entt::entity){nested=true;f.Update(25);};f.Update();onSpawn={};
    Check(nested&&attempts.size()==1&&Members(f.waves).size()==1,"nested update multiplied a wave");
}
}

time_t get_global_time(){return now;}
std::shared_ptr<spdlog::logger> logging::GetLogger(){static auto value=std::make_shared<spdlog::logger>("map-wave-test");return value;}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(){return logging::GetLogger();}
ecs::MapWorld::MapWorld()=default;
ecs::MapWorld::~MapWorld()=default;
CHARACTER_MANAGER::CHARACTER_MANAGER()=default;
CHARACTER_MANAGER::~CHARACTER_MANAGER()=default;
const TEventManagerData* CHARACTER_MANAGER::CheckEventIsActive(uint8_t kind,uint8_t empire){
    Check(empire==0,"wave changed calendar empire semantics");if(onLookup){auto fn=onLookup;fn();}
    const auto found=events.find(kind);return found!=events.end()&&found->second.eventStatus&&
        (!found->second.channelFlag||found->second.channelFlag==g_bChannel)?&found->second:nullptr;
}
entt::entity CHARACTER_MANAGER::SpawnMobEntity(uint32_t race,int32_t map,int32_t x,int32_t y,int32_t z,bool spawnMotion,int rotation,bool show){
    Check(z==0&&spawnMotion&&rotation==-1&&show,"wave changed native spawn flags");
    attempts.push_back({race,map,x,y,entt::null});const size_t index=attempts.size()-1;
    if(acceptSpawn&&!acceptSpawn(race,x,y))return entt::null;
    const auto actor=Character(race,map,x,y);attempts[index].actor=actor;
    if(onSpawn){auto fn=onSpawn;fn(actor);}return actor;
}
void CHARACTER_MANAGER::DestroyCharacter(entt::entity actor){
    Live(actor);destroyed.push_back(actor);if(onDestroy){auto fn=onDestroy;fn(actor);}if(g_registry.valid(actor))g_registry.destroy(actor);
}
namespace ecs::PlayerRuntime {
bool IsValid(entt::entity actor){return ecs::IsCharacter(actor);}
uint32_t GetRaceNum(entt::entity actor){Live(actor);return g_registry.get<Actor>(actor).race;}
uint32_t GetPacketVID(entt::entity actor){Live(actor);return g_registry.get<ecs::VIDComponent>(actor).value;}
int32_t GetMapIndex(entt::entity actor){Live(actor);return g_registry.get<ecs::MapIndex>(actor).value;}
}
namespace CombatSystem {bool IsDead(entt::entity actor){Live(actor);return g_registry.get<Actor>(actor).dead;}}
void SendNoticeMap(const char* text,int32_t map,bool big){Check(text&&map==1&&big,"wave changed map notice context");notices.push_back({text,map,false});if(onNotice){auto fn=onNotice;fn();}}
void BroadcastNotice(const char* text,bool big){Check(text&&big,"wave changed global notice flags");notices.push_back({text,0,true});if(onNotice){auto fn=onNotice;fn();}}

int main(){try{
    ecs::MapWorld world;
    Check(bool(PublishMap()),"wave fixture map publication failed");
    CHARACTER_MANAGER characters;
    {Runtime waves;Fixture f{waves};
        const auto run=[&](const char* name,auto fn){std::cerr<<"[map-wave] "<<name<<'\n';fn(f);};
        run("GridDefaultsAndSnapshots",GridDefaultsAndSnapshots);
        run("SkippedPulsesCannotStarvePolling",SkippedPulsesCannotStarvePolling);
        run("PollDeadlineSurvivesPulseWrap",PollDeadlineSurvivesPulseWrap);
        run("CountClampsAndGridExhaustion",CountClampsAndGridExhaustion);
        run("RetryAndImmediateStop",RetryAndImmediateStop);run("DeathAndPurgeRelease",DeathAndPurgeRelease);
        run("IndependentKindsAndActivation",IndependentKindsAndActivation);run("IdentityAndUnownedActorSafety",IdentityAndUnownedActorSafety);
        run("MapGenerationAndUnhosted",MapGenerationAndUnhosted);run("SpawnCallbackStopAndReplacement",SpawnCallbackStopAndReplacement);
        run("NoticeAndCleanupReentry",NoticeAndCleanupReentry);
        run("ActivationReplacementHonorsNestedClear",ActivationReplacementHonorsNestedClear);
        run("MemberRemovalCanTransferActor",MemberRemovalCanTransferActor);
        run("RawControllerAndConstruction",RawControllerAndConstruction);
        run("LookupRetirementCannotValidateOldState",LookupRetirementCannotValidateOldState);
        run("FailuresAndAccessGuards",FailuresAndAccessGuards);f.Reset();Enable(TANAKA_EVENT,2);f.Update();
    }
    Check(Controllers()==0&&Actors()==0,"runtime destructor left controller/member ownership");g_registry.clear();
    std::cout<<"Map wave lifecycle: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Map wave lifecycle failure: "<<error.what()<<'\n';return 1;}}
