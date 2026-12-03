#include "../core/stdafx.h"
#include "../ecs/services/CharacterTimerService.hpp"
#include "../ecs/services/MapInstanceService.hpp"
#include "../ecs/services/MapLocationService.hpp"
#include "../ecs/services/MapFileService.hpp"
#include "../ecs/services/SpawnService.hpp"
#include "../world/regen.h"
#include "../dungeon/dungeon.h"
#include "../social/party.h"
#include "../network/desc_client.h"
#include "AISearchExperiment.hpp"
#include "../ecs/ai/AISearchSnapshot.hpp"
#include "../ecs/ai/AIRuntime.hpp"
#include "../ecs/ai/AIRuntimeHooks.hpp"
#include "../ecs/ai/AIDueQueue.hpp"
#include "../ecs/components/character_runtime_components.hpp"
#include "../ecs/systems/AISystem.hpp"
#include "../entity/char_manager.h"
#include "../quest/questmanager.h"
#include "../core/locale_service.h"
#include <Core/heart.h>
#include "../ecs/ai/AISearchBatch.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/SpatialHelpers.hpp"
#include "../ecs/map/TerrainRegion.hpp"
#include "../ecs/map/SectorCoordinates.hpp"
#include "../ecs/services/SpatialService.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/components/ai_components.hpp"
#include "../ecs/components/identity_components.hpp"
#include "../ecs/components/status_components.hpp"
#include "../ecs/components/vital_components.hpp"
#include "../ecs/components/combat_components.hpp"
#include "../ecs/components/transform_components.hpp"
#include "../ecs/components/visibility_components.hpp"
#include "../ecs/systems/AffectSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../combat/affect.h"
#include "../ecs/services/MapWorld.hpp"
#include "lzo_manager.h"
#include "../core/config.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <unordered_map>
#include <stdexcept>

namespace nexoria::benchmark {
namespace {
namespace ai=ecs::ai_search;
using Clock=std::chrono::steady_clock;
double Ms(Clock::time_point start){return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
void Require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
void Seed(unsigned seed) {
#ifdef _WIN32
    std::srand(seed);
#else
    srandom(seed);
#endif
}

// Every accessor and sector walk below runs on the owner. Workers only receive
// the value-only ai::Snapshot. This is an offline selection-phase experiment,
// not a replacement for sequential FSM/combat side effects.
using ecs::ai_search::live::ReadActor;
using ecs::ai_search::live::ReadQuery;
using ecs::ai_search::live::Captured;
using ecs::ai_search::live::Current;
Captured Capture(std::span<const entt::entity> sources,int radius)
{
    std::vector<ecs::ai_search::live::Request> requests;
    for(auto e:sources)requests.push_back({e,radius});
    return ecs::ai_search::live::Capture(requests);
}
void ResolveSerialFallbacks(const Captured& snapshot,std::span<entt::entity> results)
{
    for(size_t i=0;i<results.size();++i)if(snapshot.values.queries[i].serialOnly)
        results[i]=CombatSystem::FindVictim(snapshot.values.queries[i].self,snapshot.values.queries[i].maxDistance);
}
struct World {
    std::vector<entt::entity> actors,sources;
    ~World(){Clear();}
    void Clear(){
        for(auto e:actors)if(g_registry.valid(e))ecs::RemoveFromSector(g_registry,e);
        g_registry.clear();actors.clear();sources.clear();
    }
    entt::entity Add(int map,int x,int y,bool monster,uint32_t flags=0)
    {
        auto e=g_registry.create();actors.push_back(e);
        g_registry.emplace<ecs::TagCharacter>(e);g_registry.emplace<ecs::CharacterType>(e,uint8_t(monster?CHAR_TYPE_MONSTER:CHAR_TYPE_PC));
        if(monster)g_registry.emplace<ecs::TagMonster>(e);
        // Register membership before TagPC: this offline fixture freezes the
        // sector activation counters, so inserting a target cannot wake a live
        // FSM. Add the real PC type tag afterwards; affect invariants require
        // it. No session or network endpoint is installed.
        g_registry.emplace<ecs::Position>(e,ecs::Position{x,y,0});g_registry.emplace<ecs::MapIndex>(e,map);
        g_registry.emplace<ecs::SpatialKindTag>(e,ecs::SpatialKind::Character);g_registry.emplace<ecs::Health>(e,ecs::Health{50,100});
        // Fixture traits must not depend on recycled EnTT generation bits or
        // on how many correctness tests ran before the performance matrix.
        const auto ordinal=actors.size()-1;
        g_registry.emplace<ecs::LevelComponent>(e,1+int(ordinal%120));g_registry.emplace<ecs::EmpireComponent>(e,uint8_t(1+ordinal%3));
        g_registry.emplace<ecs::StatusFlags>(e,ecs::StatusFlags{});g_registry.emplace<ecs::ImmunityFlags>(e);
        auto& affect=g_registry.emplace<ecs::AffectList>(e);
        if(flags&1)affect.flags.Set(AFF_INVISIBILITY);
        if(flags&2)g_registry.emplace<ecs::DeadTag>(e);
        if(flags&4)affect.flags.Set(AFF_TERROR);
        auto& ai=g_registry.emplace<ecs::AIFlags>(e,ecs::AIFlags{});ai.isAggressive=true;
        g_registry.emplace<ecs::CombatTarget>(e);
        const auto sector=ecs::SectorHandleAt(map,x,y);Require(sector && ecs::MapWorld::instance().MembershipOps().Insert(sector,e),"fixture sector insertion failed");
        if(!monster)g_registry.emplace<ecs::TagPC>(e);
        return e;
    }
};
void PrepareMaps(const std::filesystem::path& root,ecs::MapWorld& maps)
{
    const auto marker=root/".ai-search-fixture";
    Require(!std::filesystem::exists(root) || std::filesystem::is_empty(root) || std::filesystem::exists(marker),
        "refusing to overwrite a directory not owned by the AI experiment");
    AllowAISearchExperimentMaps();std::filesystem::create_directories(root);
    std::ofstream(marker)<<"Auriga offline AI search fixture v1\n";
    std::ofstream(root/"index.json")<<R"({"maps":[{"index":9001,"name":"dense"},{"index":9002,"name":"sparse"}]})";
    for(const auto& [name,side]:std::vector<std::pair<std::string,int>>{{"dense",1},{"sparse",4}}) {
        auto dir=root/name;std::filesystem::create_directories(dir);
        std::ofstream(dir/"setting.json")<<"{\"cell_scale\":200,\"map_size\":["<<side<<","<<side<<"],\"base_position\":[0,0]}";
        std::ofstream(dir/"town.json")<<R"({"spawn":[1,1]})";
        // Search does not query terrain attributes. An empty attribute grid is
        // intentional; actual native sector membership/neighbours are retained.
        std::ofstream attr(dir/"server_attr",std::ios::binary);int zero=0;attr.write(reinterpret_cast<char*>(&zero),4);attr.write(reinterpret_cast<char*>(&zero),4);
        for(const auto* regen:{"regen.json","npc.json","boss.json","stone.json"})std::ofstream(dir/regen)<<R"({"regens":[]})";
        std::ofstream(dir/"dungeon.json")<<R"({"positions":[]})";
    }
    Require(ecs::map_files::LoadWorld((root/"index.json").string().c_str(),root.string().c_str())==1,"fixture map construction failed");
    Require(maps.MapRuntime().Find(9001) && maps.MapRuntime().Find(9002),"fixture maps not registered");
}
uint64_t Apply(World& world,std::span<const entt::entity> results)
{
    uint64_t checksum=1469598103934665603ull;
    for(size_t i=0;i<results.size();++i){
        Require(results[i]==entt::null || g_registry.valid(results[i]),"invalid selected target");
        g_registry.get<ecs::CombatTarget>(world.sources[i]).target=results[i];
        checksum=(checksum^entt::to_integral(results[i]))*1099511628211ull;
    }
    return checksum;
}
struct Measurement { double total=0,capture=0,compute=0,validate=0,apply=0;uint64_t checksum=0;size_t actors=0,groups=0,fallback=0,pairs=0; };
Measurement Execute(World& world,int radius,ai::WorkerPool* pool,bool legacy,std::span<entt::entity> output)
{
    Measurement m;const auto start=Clock::now();
    if(legacy) {
        for(size_t i=0;i<world.sources.size();++i)output[i]=CombatSystem::FindVictim(world.sources[i],radius);
        m.compute=Ms(start);auto phase=Clock::now();m.checksum=Apply(world,output);m.apply=Ms(phase);
    }else{
        auto snapshot=Capture(world.sources,radius);m.capture=Ms(start);auto phase=Clock::now();
        if(pool)pool->Run(snapshot.values,output);else ai::SelectSerial(snapshot.values,output);
        m.compute=Ms(phase);phase=Clock::now();Require(Current(snapshot),"fixture changed during worker calculation");
        ResolveSerialFallbacks(snapshot,output);m.validate=Ms(phase);phase=Clock::now();m.checksum=Apply(world,output);m.apply=Ms(phase);
        m.actors=snapshot.values.actors.size();m.groups=snapshot.values.neighborhoods.size();
        for(const auto& q:snapshot.values.queries)if(q.neighborhood<snapshot.values.neighborhoods.size()) {
            m.pairs+=snapshot.values.neighborhoods[q.neighborhood].members.size();m.fallback+=q.serialOnly;
        }
    } // Snapshot allocations are also released inside total time.
    m.total=Ms(start);return m;
}
void Differential(World& world,int radius=5000)
{
    std::vector<entt::entity> reference(world.sources.size()),actual(reference.size());
    auto old=Execute(world,radius,nullptr,true,reference);
    for(unsigned workers:{0,1,2,4,8}) {
        ai::WorkerPool pool(workers);auto result=Execute(world,radius,workers?&pool:nullptr,false,actual);
        Require(actual==reference && result.checksum==old.checksum,"native serial/worker target mismatch");
    }
}
void NativeChecks()
{
    World world;auto self=world.Add(9001,1000,1000,true);world.sources={self};
    auto nearest=world.Add(9001,1050,1000,false),distant=world.Add(9001,1300,1000,false);
    Require(CombatSystem::FindVictim(self,500)==nearest,"native nearest fixture invalid");Differential(world);
    for(auto flag:{AFF_EUNHYUNG,AFF_INVISIBILITY,AFF_REVIVE_INVISIBLE,AFF_TERROR}) {
        auto& a=g_registry.get<ecs::AffectList>(nearest);a.flags.Set(flag);Differential(world);a.flags.Reset(flag);
    }
    auto& ai=g_registry.get<ecs::AIFlags>(self);ai.isNoAttackChunjo=true;Differential(world);ai.isNoAttackChunjo=false;
    auto snapshot=Capture(world.sources,5000);g_registry.get<ecs::Position>(nearest).x+=1;Require(!Current(snapshot),"moved candidate accepted by snapshot validation");g_registry.get<ecs::Position>(nearest).x-=1;
    snapshot=Capture(world.sources,5000);g_registry.get<ecs::LevelComponent>(distant).value+=1;Require(!Current(snapshot),"changed nonselected candidate accepted");
    snapshot=Capture(world.sources,5000);auto newcomer=world.Add(9001,1001,1000,false);Require(!Current(snapshot),"new neighborhood member was not detected");Differential(world);
    snapshot=Capture(world.sources,5000);ecs::RemoveFromSector(g_registry,newcomer);g_registry.destroy(newcomer);
    auto replacement=world.Add(9001,1001,1000,false);Require(replacement!=newcomer && !Current(snapshot),"recycled entity accepted by snapshot validation");Differential(world);
    auto building=world.Add(9001,6100,1000,false);g_registry.get<ecs::CharacterType>(building).value=CHAR_TYPE_BUILDING;
    g_registry.remove<ecs::TagPC>(building);g_registry.emplace<ecs::TagNPC>(building);
    g_registry.get<ecs::AffectList>(building).flags.Set(AFF_BUILDING_UPGRADE);g_registry.get<ecs::Health>(self).current=51;
    Require(CombatSystem::FindVictim(self,500)==building,"construction preference fixture invalid");Differential(world);
    g_registry.get<ecs::Health>(self).current=50;Differential(world);
    g_registry.get<ecs::AffectList>(building).flags.Reset(AFF_BUILDING_UPGRADE);
    g_registry.get<ecs::AffectList>(nearest).flags.Set(AFF_TERROR);g_registry.get<ecs::ImmunityFlags>(nearest).flags|=IMMUNE_TERROR;
    auto risky=Capture(world.sources,5000);
#ifdef ENABLE_IMMUNE_PERC
    Require(risky.values.queries[0].serialOnly,"random immunity must fall back to owner execution");
#endif
    // Reset the legacy RNG before each ordered fallback comparison.
    std::vector<entt::entity> reference(1),actual(1);Seed(731);Execute(world,5000,nullptr,true,reference);
    Seed(731);Execute(world,5000,nullptr,false,actual);Require(reference==actual,"owner immunity fallback changed the result");
    snapshot=Capture(world.sources,-1);ai::SelectSerial(snapshot.values,actual);Require(actual[0]==entt::null,"negative range accepted");
    snapshot=Capture(world.sources,5000);ai.isNoAttackShinsu=!ai.isNoAttackShinsu;Require(!Current(snapshot),"changed source AI flags accepted");ai.isNoAttackShinsu=!ai.isNoAttackShinsu;
    snapshot=Capture(world.sources,5000);g_registry.get<ecs::Health>(self).current=51;Require(!Current(snapshot),"changed source construction preference accepted");
    std::cout<<"AI_SEARCH_NATIVE_TESTS_PASSED\n";
}
void NativeRandomChecks()
{
    size_t comparisons=0;
    for(unsigned seed:{19,71,731,2026}) {
        World world;std::mt19937 random(seed);const int map=seed%2?9001:9002;
        const int side=map==9001?5000:100000;
        for(int i=0;i<512;++i) {
            auto e=world.Add(map,200+int(random()%side),200+int(random()%side),i<64 || i%5==0,
                i<64?0u:(i%7==0?1u:0u)|(i%11==0?2u:0u)|(i%13==0?4u:0u));
            if(i<64) {
                world.sources.push_back(e);auto& flags=g_registry.get<ecs::AIFlags>(e);
                flags.isAggressive=i%2==0;flags.isAttackMob=i%3==0;
                flags.isNoAttackShinsu=i%5==0;flags.isNoAttackChunjo=i%7==0;flags.isNoAttackJinno=i%11==0;
                g_registry.get<ecs::Health>(e).current=50+i%2;
            }else if(i%61==0) {
                g_registry.remove<ecs::TagPC,ecs::TagMonster>(e);g_registry.emplace<ecs::TagNPC>(e);
                g_registry.get<ecs::CharacterType>(e).value=CHAR_TYPE_BUILDING;
                g_registry.get<ecs::AffectList>(e).flags.Set(AFF_BUILDING_UPGRADE);
            }
        }
        for(int radius:{-1,0,500,5000}) {
            auto snapshot=Capture(world.sources,radius);
            for(size_t i=0;i<snapshot.values.queries.size();++i)
                if(!snapshot.values.queries[i].serialOnly)
                    Require(ecs::ai_search::live::CurrentQuery(snapshot,i),"fast input projection differs from native accessors");
            Differential(world,radius);comparisons+=world.sources.size()*5;
        }
    }
    std::cout<<"AI_SEARCH_NATIVE_RANDOM_PASSED target_comparisons="<<comparisons<<"\n";
}

void RuntimeChecks()
{
    World world;auto self=world.Add(9001,1000,1000,true);world.sources={self};
    const auto target=world.Add(9001,1100,1000,false);
    const auto other=world.Add(9001,1200,1000,false);
    const auto mob=world.Add(9001,1300,1000,true);
    std::vector<ecs::ai_search::live::Request> requests{{self,5000}};
    auto frame=std::make_unique<ecs::ai_runtime::SearchFrame>(requests,nullptr,0);
    entt::entity result=entt::null;
    Require(frame->TryGet(self,5000,result) && result==CombatSystem::FindVictim(self,5000),"runtime initial target mismatch");
    g_registry.get<ecs::LevelComponent>(mob).value+=1;
    Require(frame->TryGet(self,5000,result),"irrelevant filtered NPC inputs invalidated query");
    g_registry.get<ecs::Position>(other).x=1001;
    Require(!frame->TryGet(self,5000,result),"changed nonselected target accepted");
    frame=std::make_unique<ecs::ai_runtime::SearchFrame>(requests,nullptr,0);
    g_registry.get<ecs::AffectList>(target).flags.Set(AFF_INVISIBILITY);
    Require(!frame->TryGet(self,5000,result),"changed target visibility accepted");
    frame=std::make_unique<ecs::ai_runtime::SearchFrame>(requests,nullptr,0);
    world.Add(9001,1000,1001,false);
    Require(!frame->TryGet(self,5000,result),"new actor in neighbourhood accepted");
    frame=std::make_unique<ecs::ai_runtime::SearchFrame>(requests,nullptr,0);
    g_registry.get<ecs::AIFlags>(self).isNoAttackShinsu=true;
    Require(!frame->TryGet(self,5000,result),"changed source filter accepted");
    frame=std::make_unique<ecs::ai_runtime::SearchFrame>(requests,nullptr,0);
    g_registry.get<ecs::CharacterType>(mob).value=CHAR_TYPE_BUILDING;
    g_registry.get<ecs::AffectList>(mob).flags.Set(AFF_BUILDING_UPGRADE);
    Require(!frame->TryGet(self,5000,result),"new construction site skipped as ordinary NPC");
    frame=std::make_unique<ecs::ai_runtime::SearchFrame>(requests,nullptr,0);
    const auto previousLevel=g_registry.get<ecs::LevelComponent>(other).value;
    g_registry.remove<ecs::LevelComponent>(other);
    g_registry.emplace<ecs::LevelComponent>(other,previousLevel);
    Require(!frame->TryGet(self,5000,result),"component storage reuse accepted stale input pointers");
    frame=std::make_unique<ecs::ai_runtime::SearchFrame>(requests,nullptr,0);
    ecs::RemoveFromSector(g_registry,target);g_registry.destroy(target);
    const auto reused=world.Add(9001,1100,1000,false);
    Require(reused!=target && !frame->TryGet(self,5000,result),"recycled target accepted by runtime");
    for(unsigned count:{0,2,4,8}) {
        ecs::ai_search::WorkerPool pool(count);
        ecs::ai_runtime::SearchFrame parallel(requests,&pool,0,true);
        if(parallel.TryGet(self,5000,result))Require(result==CombatSystem::FindVictim(self,5000),"runtime worker result mismatch");
    }
    std::cout<<"AI_RUNTIME_NATIVE_CHECKS_PASSED\n";
}
struct TickProof {
    double totalMs=0;
    uint64_t checksum=1469598103934665603ull, calls=0, visits=0;
    double captureMs=0,computeMs=0,validateMs=0;
    size_t hits=0,fallbacks=0;
    unsigned actualWorkers=0;
};
struct TickScenario { const char* name;int actors,sources,players,map,period;bool sleeping;int frames=64; };
struct PulseFixture {
    HEART heart{};LPHEART previous=thecore_heart;
    PulseFixture(){heart.passes_per_sec=25;thecore_heart=&heart;}
    ~PulseFixture(){thecore_heart=previous;}
};
TickProof RunTicks(World& world,const TickScenario& spec,unsigned workers,bool queue,bool batch)
{
    ecs::ai_runtime::Configure(workers,batch,queue);
    struct Cleanup { ~Cleanup(){ecs::ai_runtime::Shutdown();} } cleanup;
    PulseFixture clock;
    ecs::ai_runtime::DueQueue deadlines;
    std::vector<entt::entity> ready;
    for(size_t i=0;i<world.sources.size();++i) {
        const auto e=world.sources[i];
        g_registry.get<ecs::AIStateMachine>(e)={ecs::AIFSMState::Idle,ecs::AIFSMState::Idle,false};
        g_registry.get<ecs::CombatTarget>(e).target=entt::null;
        auto& state=g_registry.get<ecs::AIState>(e);
        state.stateDuration=spec.period;
        state.nextStatePulse=spec.sleeping?1000+uint32_t(i%250):uint32_t(i%spec.period);
        g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position=POS_STANDING;
        deadlines.Schedule(e,state.nextStatePulse);
    }
    // Trace bookkeeping must not add another registry lookup to every idle
    // reference visit. Fixture AIState components are stable for this replay.
    uint32_t highest=0;
    for(auto e:world.sources)highest=std::max(highest,entt::to_entity(e));
    std::vector<const ecs::AIState*> traceState(highest+1,nullptr);
    for(auto e:world.sources)traceState[entt::to_entity(e)]=&g_registry.get<ecs::AIState>(e);
    Seed(731);TickProof proof;const auto start=Clock::now();
    for(int tick=0;tick<spec.frames;++tick) {
        clock.heart.pulse=tick;
        if(queue) {deadlines.Collect(tick,ready);std::sort(ready.begin(),ready.end(),[](auto a,auto b){return entt::to_integral(a)<entt::to_integral(b);});}
        else ready=world.sources;
        {
            ecs::ai_runtime::FrameScope frame(ready);
            for(auto e:ready) {
                ++proof.visits;
                const bool due=uint32_t(tick)>=traceState[entt::to_entity(e)]->nextStatePulse;
                AISystem::UpdateStateMachine(e);
                if(!due) {
                    // Same retry as CharacterManager: an immediate sentinel
                    // may be collected before the FSM's first real deadline.
                    if(queue)deadlines.Schedule(e,AIHelpers::GetNextStatePulse(e));
                    continue;
                }
                ++proof.calls;
                proof.checksum=(proof.checksum^entt::to_integral(e)^uint64_t(tick))*1099511628211ull;
                proof.checksum=(proof.checksum^entt::to_integral(g_registry.get<ecs::CombatTarget>(e).target))*1099511628211ull;
                proof.checksum=(proof.checksum^AIHelpers::GetNextStatePulse(e))*1099511628211ull;
                if(queue)deadlines.Schedule(e,AIHelpers::GetNextStatePulse(e));
                // Rearm acquisition: measure native idle-to-fight decisions,
                // not a full damage/quest/network simulation.
                g_registry.get<ecs::AIStateMachine>(e)={ecs::AIFSMState::Idle,ecs::AIFSMState::Idle,false};
                g_registry.get<ecs::CombatTarget>(e).target=entt::null;
                g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position=POS_STANDING;
            }
        }
        const auto stats=ecs::ai_runtime::LastSearchStats();
        proof.captureMs+=stats.captureMs;proof.computeMs+=stats.computeMs;proof.validateMs+=stats.validateMs;
        proof.hits+=stats.hits;proof.fallbacks+=stats.fallbacks;proof.actualWorkers=std::max(proof.actualWorkers,stats.workers);
    }
    proof.totalMs=Ms(start);return proof;
}
void RuntimeMatrix(CMobManager& mobs)
{
    const auto* proto=mobs.Get(990001);Require(proto,"benchmark prototype missing");
    std::cout<<"AI_TICKS,scenario,sample,mode,workers,actors,sources,players,frames,total_ms,calls,visits,checksum,capture_ms,compute_ms,validate_ms,hits,fallbacks,actual_workers\n";
    const std::array<TickScenario,4> scenarios{{
        {"sleeping",10032,10000,32,9001,125,true},
        {"mixed_sparse",10000,1000,64,9002,50,false},
        {"mixed_dense",3000,1000,32,9001,50,false},
        {"burst_dense",3000,1000,32,9001,1,false,4}}};
    for(const auto& spec:scenarios) {
        World world;std::mt19937 random(731);const int side=spec.map==9002?100000:5000;
        for(int i=0;i<spec.actors;++i) {
            const bool monster=i<spec.actors-spec.players;
            const auto e=world.Add(spec.map,200+int(random()%side),200+int(random()%side),monster);
            if(i<spec.sources) {
                world.sources.push_back(e);
                g_registry.emplace<ecs::MobDataRef>(e,ecs::MobDataRef{proto,990001});
                g_registry.emplace<ecs::AIState>(e);
                g_registry.emplace<ecs::AIStateMachine>(e);
                auto& flags=g_registry.emplace<ecs::CharacterRuntimeFlagsComponent>(e);
                flags.position=POS_STANDING;flags.aiFlag=AIFLAG_NOMOVE;
            }
        }
        std::sort(world.sources.begin(),world.sources.end(),[](auto a,auto b){return entt::to_integral(a)<entt::to_integral(b);});
        const auto reference=RunTicks(world,spec,0,false,false);
        for(int sample=-1;sample<5;++sample)for(int turn=0;turn<6;++turn) {
            const int mode=(turn+sample+6)%6;
            const unsigned workers=mode<3?0:mode==3?2:mode==4?4:8;
            const auto result=RunTicks(world,spec,workers,mode!=0,mode>=2);
            if(result.calls!=reference.calls || result.checksum!=reference.checksum) {
                std::cerr<<"AI_TRACE_MISMATCH scenario="<<spec.name<<" sample="<<sample<<" mode="<<mode<<" calls="<<result.calls<<" expected_calls="<<reference.calls
                    <<" checksum="<<result.checksum<<" expected_checksum="<<reference.checksum<<'\n';
                throw std::runtime_error("AI tick target/deadline trace differs from serial reference");
            }
            if(sample<0)continue;
            std::cout<<"AI_TICKS,"<<spec.name<<","<<sample<<","<<(mode==0?"scan_native":mode==1?"queue_native":mode==2?"queue_serial":"queue_pool")
                <<","<<workers<<","<<spec.actors<<","<<spec.sources<<","<<spec.players<<","<<spec.frames<<","<<result.totalMs<<","<<result.calls<<","<<result.visits<<","<<result.checksum
                <<","<<result.captureMs<<","<<result.computeMs<<","<<result.validateMs<<","<<result.hits<<","<<result.fallbacks<<","<<result.actualWorkers<<std::endl;
        }
    }
}
void RunMatrix(bool mobHeavyOnly)
{
    std::array<unsigned,4> counts{1,2,4,8};std::vector<std::unique_ptr<ai::WorkerPool>> pools;
    for(auto count:counts){auto start=Clock::now();pools.push_back(std::make_unique<ai::WorkerPool>(count));std::cout<<"AI_POOL_START,"<<count<<","<<Ms(start)<<"\n";}
    std::cout<<"AI_BENCH,scenario,sample,mode,workers,actors,queries,total_ms,capture_ms,compute_ms,validate_ms,apply_ms,snapshot_actors,groups,pairs,fallback,checksum,players,monsters\n";
    struct Scenario { const char* name;int actors,queries,map,players=-1; };
    for(const auto& s:std::array<Scenario,11>{{{"tiny",64,16,9001},{"sparse",10000,1000,9002},{"dense",3000,1000,9001},{"dense_heavy",10000,2000,9001},
        {"mob_1",1000,1,9001,8},{"mob_2",1000,2,9001,8},{"mob_4",1000,4,9001,8},{"mob_8",1000,8,9001,8},
        {"mob_few",1000,16,9001,8},{"mob_sparse",10000,1000,9002,64},{"mob_dense",3000,1000,9001,32}}}) {
        if(mobHeavyOnly!=(s.players>=0))continue;
        World world;size_t players=0;std::mt19937 random(731);const int side=s.map==9002 ? 100000 : 5000;
        for(int i=0;i<s.actors;++i) {
            const bool monster=s.players>=0 ? i<s.actors-s.players : i<s.queries || i%5==0;
            if(!monster)++players;
            auto e=world.Add(s.map,200+int(random()%side),200+int(random()%side),monster,
                i<s.queries ? 0u : (i%37==0?1u:0u)|(i%53==0?2u:0u)|(i%79==0?4u:0u));
            if(i<s.queries)world.sources.push_back(e);
        }
        std::vector<entt::entity> reference(world.sources.size()),actual(reference.size());Execute(world,5000,nullptr,true,reference);
        for(int sample=-2;sample<9;++sample)for(int turn=0;turn<6;++turn) {
            const int mode=(turn+sample+12)%6;ai::WorkerPool* pool=mode>=2 ? pools[mode-2].get() : nullptr;
            auto m=Execute(world,5000,pool,mode==0,actual);Require(actual==reference,"benchmark target choice diverged from native search");
            if(sample<0)continue;
            std::cout<<"AI_BENCH,"<<s.name<<","<<sample<<","<<(mode==0?"native":mode==1?"snapshot_serial":"snapshot_pool")<<","<<(pool?pool->WorkerCount():0)<<","<<s.actors<<","<<s.queries
                <<","<<m.total<<","<<m.capture<<","<<m.compute<<","<<m.validate<<","<<m.apply<<","<<m.actors<<","<<m.groups<<","<<m.pairs<<","<<m.fallback<<","<<m.checksum<<","<<players<<","<<(s.actors-players)<<std::endl;
        }
    }
}
}

#include "../../../../tests/server/MapLifecycleBenchmark.inc"
#include "../../../../tests/server/PublishedTerrainBenchmark.inc"
int RunNativeBootstrapChecks(const std::string& fixtureRoot) {
    const auto root = std::filesystem::absolute(fixtureRoot);
    Require(!std::filesystem::exists(root) || std::filesystem::is_empty(root) ||
        std::filesystem::exists(root / ".bootstrap-fixture"), "refusing to overwrite an unrelated bootstrap fixture");
    std::filesystem::create_directories(root / "map");
    std::ofstream(root / ".bootstrap-fixture") << "Auriga native bootstrap fixture\n";
    std::ofstream(root / "index.json") << R"({"maps":[{"index":9001,"name":"map"}]})";
    std::ofstream(root / "map/setting.json") << R"({"cell_scale":200,"map_size":[1,1],"base_position":[0,0]})";
    std::ofstream(root / "map/town.json") << R"({"spawn":[1,1]})";
    for (const auto* name : {"regen.json","npc.json","boss.json","stone.json"}) std::ofstream(root / "map" / name) << R"({"regens":[]})";
    std::ofstream(root / "map/dungeon.json") << R"({"positions":[]})";
    AllowAISearchExperimentMaps(); test_server = false; LZOManager compression;
    for (int cycle = 0; cycle < 8; ++cycle) {
        const bool valid = cycle % 2;
        {
            std::ofstream file(root / "map/server_attr", std::ios::binary);
            if (valid) { const uint32_t words[]{0,0}; file.write(reinterpret_cast<const char*>(words), sizeof(words)); }
            else { const uint32_t words[]{1,1,UINT32_MAX}; file.write(reinterpret_cast<const char*>(words), sizeof(words)); }
        }
        // Character services die first. ECS world destruction must release
        // its remaining public entities without calling dead gameplay services.
        ecs::MapWorld maps;
        {
            CHARACTER_MANAGER characters;
            const auto result = ecs::map_files::LoadWorld((root / "index.json").string().c_str(), root.string().c_str());
            if (!valid) {
                Require(result == 0 && maps.MapRuntime().MapCount() == 0 && maps.MapRuntime().SectorCount() == 0 && !maps.MapRuntime().Find(9001),
                    "failed terrain boot leaked a published map/lease");
            } else {
                Require(result == 1 && maps.MapRuntime().MapCount() == 1 && maps.MapRuntime().SectorCount() == 16, "valid owned boot failed");
                const auto index = ecs::MapInstances().Create(maps.MapRuntime().Find(9001)).index;
                Require(index == 90010000, "fresh runtime reused another world's private cursor");
                ecs::MapInstances().Retire(maps.MapRuntime().Find(index));
                Require(maps.MapRuntime().MapCount() == 1 && maps.MapRuntime().SectorCount() == 16, "native lease retirement leaked map state");
            }
        }
    }
    std::cout << "MAP_BOOTSTRAP_NATIVE_PASSED cycles=8 failed_boot_rollback=1 passive_shutdown=1 private_cursor=1\n";
    return 0;
}
#include "../../../../tests/server/SpawnLifecycleChecks.inc"
#include "../../../../tests/server/PureMapWorldChecks.inc"
int RunMapRuntimeExperiment(const std::string& fixtureRoot)
{
    try {
        Require(g_registry.storage<entt::entity>().size() == 0, "map test requires an unstarted world");
        if (std::getenv("AURIGA_SPAWN_LIFECYCLE_VERIFY")) return RunSpawnLifecycleChecks(fixtureRoot);
        if (std::getenv("AURIGA_PURE_MAP_WORLD_VERIFY")) return RunPureMapWorldChecks(fixtureRoot);
        if (std::getenv("AURIGA_MAP_BOOTSTRAP_VERIFY")) return RunNativeBootstrapChecks(fixtureRoot);
        test_server = false;
        LZOManager compression; ecs::MapWorld maps; CHARACTER_MANAGER characters;
        PrepareMaps(std::filesystem::absolute(fixtureRoot), maps);
        if (const auto* mode = std::getenv("AURIGA_PUBLISHED_TERRAIN_BENCHMARK")) return BenchmarkPublishedTerrain(maps, std::string_view(mode) != "verify");
        if (std::getenv("AURIGA_MAP_LIFECYCLE_BENCHMARK")) return BenchmarkMapLifecycle(maps);
        auto& runtime = maps.MapRuntime();
        auto& catalog = runtime.Metadata();
        Require(catalog.DefinitionCount() == 2, "map boot did not populate ECS catalog");
        const auto root = std::filesystem::absolute(fixtureRoot);
        std::ofstream(root / "remote-setting.json") << R"({"base_position":[1000000,2000000],"map_size":[1,2],"cell_scale":50})";
        std::ofstream(root / "remote-town.json") << R"({"spawn":[3,4],"empire_spawn":[[5,6],[7,8],[9,10]]})";
        std::ofstream(root / "remote-areas.json") << R"({"positions":[{"name":"entry","x":10,"y":20,"sx":2,"sy":3,"dir":90}]})";
        ecs::map::MapSettings remote;
        Require(ecs::map_files::ReadSettings(9003, (root / "remote-setting.json").string().c_str(), remote) &&
            ecs::map_files::ReadRegion(maps.MapRuntime(), (root / "remote-town.json").string().c_str(), remote, "remote"), "remote catalog bootstrap failed");
        ecs::map_files::ReadAreas(maps.MapRuntime(), 9003, (root / "remote-areas.json").string().c_str());
        const auto* remoteDefinition = catalog.Region(9003);
        Require(remoteDefinition && remoteDefinition->geometry == remote.geometry && !runtime.Find(9003) &&
            catalog.DefinitionCount() == 3 && runtime.MapCount() == 2, "remote metadata incorrectly depends on local simulation");
        PIXEL_POSITION spawn{};
        Require(catalog.Spawn(90030000, spawn) && spawn.x == 1000300 && spawn.y == 2000400 &&
            catalog.Recall(90030000, 2, spawn) && spawn.x == 1000700 && spawn.y == 2000800,
            "native spawn units or empire/private mapping changed");
        Require(catalog.FindPartial("rem") == remoteDefinition && catalog.IndexAt(1000000, 2000000) == 9003 &&
            catalog.Areas(9003).at("entry").sx == 8 && catalog.Areas(9003).at("entry").ey == 23,
            "native region/dungeon-area load differs");
        std::ofstream(root / "invalid-setting.json") << R"({"map_size":[2147483647,2147483647],"cell_scale":2147483647})";
        ecs::map::MapSettings invalid;
        Require(!ecs::map_files::ReadSettings(9004, (root / "invalid-setting.json").string().c_str(), invalid),
            "overflowing map size accepted");
        const auto baseHandle = runtime.Find(9001);
        const auto baseSnapshot = runtime.Capture(baseHandle);
        Require(baseSnapshot.identity.index == 9001 && runtime.Current(baseSnapshot), "base map not in ECS");
        const auto* geometry = runtime.GeometryOf(baseHandle);
        Require(geometry == runtime.GeometryOf(baseHandle) && *geometry == catalog.Region(9001)->geometry,
            "native map kept shadow geometry");
        catalog.AddNpc(9001, 1, uint32_t(20001), 100, 200);
        Require(runtime.MapCount() == 2, "wrong initial map count");
        const auto initialSectors = runtime.SectorCount();
        for (auto handle : baseSnapshot.sectors) {
            const auto state = runtime.ReadSector(handle);
            std::vector<ecs::map::SectorHandle> expected, actual;
            for (const auto& neighbor : state.neighborhood->values) expected.push_back(neighbor.sector);
            for (auto index : state.neighborhood->activationOrder) actual.push_back(state.neighborhood->values.at(index).sector);
            Require(actual == expected && !actual.empty() && actual.front() == handle,
                "activation bootstrap changed deterministic ECS topology order");
        }
        const auto sectorCount = baseSnapshot.sectors.size();
        // Exercise the real compressed terrain loader, independently of the
        // empty grids deliberately retained by the AI timing fixture.
        const auto terrainFile = root / "terrain-server_attr";
        {
            std::ofstream file(terrainFile, std::ios::binary);
            const int side = 2;
            file.write(reinterpret_cast<const char*>(&side), 4); file.write(reinterpret_cast<const char*>(&side), 4);
            std::vector<uint32_t> cells(ecs::map::TerrainPage::Cells);
            std::vector<uint8_t> compressed(compression.GetMaxCompressedSize(cells.size() * sizeof(uint32_t)));
            for (int page = 0; page < 4; ++page) {
                for (uint32_t i = 0; i < cells.size(); ++i)
                    cells[i] = page == 0 ? 2 : 2 | ((i % 2) ? (page == 1 ? 128 : page == 2 ? 256 : 65536) : 0);
                lzo_uint size = compressed.size();
                Require(compression.Compress(reinterpret_cast<const uint8_t*>(cells.data()), cells.size() * sizeof(uint32_t), compressed.data(), &size), "terrain fixture compression failed");
                const uint32_t bytes = uint32_t(size);
                file.write(reinterpret_cast<const char*>(&bytes), 4); file.write(reinterpret_cast<const char*>(compressed.data()), bytes);
            }
        }
        ecs::map::MapSettings terrainSettings{9001, *runtime.GeometryOf(baseHandle)};
        Require(ecs::map_files::ReadTerrain(maps.MapRuntime(), baseHandle, terrainFile.string().c_str(), terrainSettings), "compressed terrain loading failed");
        for (int page = 0; page < 4; ++page) {
            const auto loaded = maps.MapRuntime().Locate(9001, (page % 2) * ecs::map::SectorSize + 50, (page / 2) * ecs::map::SectorSize);
            const auto* attributes = runtime.ReadTerrain(loaded);
            const size_t bytes = page == 0 ? 4 : ecs::map::TerrainPage::Cells * (page == 1 ? 1 : page == 2 ? 2 : 4);
            Require(loaded && attributes && attributes->attributes && attributes->attributes->DataBytes() == bytes, "loaded terrain encoding differs");
            const auto flags = page == 0 ? 2 : 2 | (page == 1 ? 128 : page == 2 ? 256 : 65536);
            Require(maps.TerrainOps().Get(loaded, 50, 0) == flags, "loaded terrain flags differ");
        }
        const auto validTerrain = maps.TerrainOps().Capture(maps.MapRuntime().Locate(9001, 0, 0));
        const auto malformedTerrain = root / "terrain-malformed";
        {
            std::ofstream file(malformedTerrain, std::ios::binary);
            const uint32_t words[]{1, 1, UINT32_MAX};
            file.write(reinterpret_cast<const char*>(words), sizeof(words));
        }
        Require(!ecs::map_files::ReadTerrain(maps.MapRuntime(), baseHandle, malformedTerrain.string().c_str(), terrainSettings) && maps.TerrainOps().Current(validTerrain),
            "malformed compressed length accepted or changed terrain");
        const auto source = maps.MapRuntime().Locate(9001, 100, 100);
        Require(maps.TerrainOps().Bind(source, std::vector<uint32_t>(ecs::map::TerrainPage::Cells)), "source terrain bind failed");
        Require(maps.TerrainOps().Set(source, 100 / ecs::map::CellSize, 100 / ecs::map::CellSize, ATTR_WATER), "source terrain write failed");
        const int index = ecs::MapInstances().Create(maps.MapRuntime().Find(9001)).index;
        Require(index >= 10000, "private-map clone failed");
        const auto cloneHandle = runtime.Find(index);
        const auto cloneSnapshot = runtime.Capture(cloneHandle);
        const auto* cloneGeometry = runtime.GeometryOf(cloneHandle);
        Require(cloneGeometry && cloneGeometry != geometry && *cloneGeometry == *geometry,
            "private map geometry is not an independent matching ECS row");
        catalog.AddNpc(index, 2, uint32_t(20002), 300, 400);
        catalog.AddBoss(index, 3, uint32_t(402), 500, 600, 60);
        catalog.AddArea(index, "temporary", {});
        const auto targetHandle = maps.MapRuntime().Locate(index, 100, 100);
        Require(targetHandle == runtime.Locate(index, ecs::map::SectorPackageAt(100, 100)), "ECS sector lookup differs");
        const auto initialSector = runtime.CaptureSector(targetHandle);
        Require(runtime.Current(initialSector) && initialSector.neighbors.size() == 4,
            "published sector neighborhood not projected from ECS");
        for (auto neighbor : initialSector.neighbors)
            Require(runtime.Valid(neighbor) && runtime.CaptureSector(neighbor).map == cloneHandle,
                "neighbor is not bound to its generation-aware map");
        Require(cloneSnapshot.identity.index == index && cloneSnapshot.identity.sourceIndex == 9001,
            "private map identity not rebound");
        Require(runtime.MapCount() == 3 && runtime.SectorCount() == initialSectors + sectorCount, "clone ECS count differs");
        Require(runtime.Valid(targetHandle) && maps.MapRuntime().Locate(index, 100, 100) == targetHandle, "sector lookup differs");
        Require(runtime.ReadTerrain(targetHandle)->attributes.get() == runtime.ReadTerrain(source)->attributes.get(), "clone no longer shares terrain");
        Require(maps.TerrainOps().Set(targetHandle, 100 / ecs::map::CellSize, 100 / ecs::map::CellSize, ATTR_BLOCK), "clone terrain write failed");
        Require(runtime.ReadTerrain(targetHandle)->attributes.get() != runtime.ReadTerrain(source)->attributes.get() && !(maps.TerrainOps().Get(source, 100, 100) & ATTR_BLOCK),
            "terrain copy-on-write changed origin");
        const auto terrainView = maps.TerrainOps().Capture(targetHandle);
        Require(maps.TerrainOps().Set(targetHandle, 2, 2, 0x80000000u), "high terrain flag write failed");
        Require(maps.TerrainOps().Get(targetHandle, 100, 100) == (0x80000000u | ATTR_BLOCK | ATTR_WATER) &&
            (maps.TerrainOps().Get(targetHandle, 100, 100) >> 8) == 0x800000 &&
            terrainView.Get(100, 100) == (ATTR_BLOCK | ATTR_WATER) && !maps.TerrainOps().Current(terrainView),
            "native compact terrain lost high flags or changed saved page");
        Require(maps.TerrainOps().Remove(targetHandle, 2, 2, 0x80000000u), "terrain flag removal failed");
        Require(!maps.TerrainOps().Set(targetHandle, 128, 2, ATTR_BLOCK), "out-of-bounds terrain write accepted");
        Require(maps.TerrainOps().Get(targetHandle, 100, 100) == (ATTR_BLOCK | ATTR_WATER) && maps.TerrainOps().Get(source, 100, 100) == ATTR_WATER,
            "native terrain removal/bounds changed source");
        Require(!ecs::map::Bootstrap(runtime).Create(index, 9001, *runtime.GeometryOf(cloneHandle)), "duplicate map publication accepted");

        World actors;
        const auto interruptedMap = ecs::MapInstances().Create(maps.MapRuntime().Find(9001)).index;
        const auto interruptedSector = maps.MapRuntime().Locate(interruptedMap, 100, 100);
        const auto preparingActor = g_registry.create(); actors.actors.push_back(preparingActor);
        g_registry.emplace<ecs::SpatialKindTag>(preparingActor, ecs::SpatialKind::Building);
        struct RetireDuringPreparation {
            ecs::MapWorld& maps; int index; entt::entity actor;
            void Constructed(entt::registry&, entt::entity entity) { if (entity == actor) ecs::MapInstances().Retire(maps.MapRuntime().Find(index)); }
        } interrupt{maps, interruptedMap, preparingActor};
        {
            entt::scoped_connection observer{g_registry.on_construct<ecs::VisibilityDirty>().connect<&RetireDuringPreparation::Constructed>(interrupt)};
            Require(!ecs::SpatialService::InsertEntity(g_registry, preparingActor, interruptedMap, 100, 100, 0) &&
                !runtime.Valid(interruptedSector) && !g_registry.any_of<ecs::SectorPlacement, ecs::SpatialEntity, ecs::ViewActiveTag>(preparingActor),
                "spatial insertion used a facade retired by preparation");
        }
        auto member = actors.Add(index, 100, 100, true);
        Require(g_registry.get<ecs::SectorPlacement>(member).owner == targetHandle &&
            runtime.CaptureSector(targetHandle).members == std::vector{member}, "membership is not ECS-backed");
        auto outsider = actors.Add(9001, 200, 200, true);
        const auto unplaced = g_registry.create(); actors.actors.push_back(unplaced);
        g_registry.emplace<ecs::Position>(unplaced, ecs::Position{100, 100, 0});
        g_registry.emplace<ecs::MapIndex>(unplaced, index);
        bool cloneBlocked = false, insertBlocked = false;
        ecs::map::queries::VisitAround(runtime, g_registry, targetHandle, [&](entt::entity) {
            try { ecs::MapInstances().Create(maps.MapRuntime().Find(9001)).index; } catch (const std::logic_error&) { cloneBlocked = true; }
            try { maps.MembershipOps().Insert(targetHandle, unplaced); } catch (const std::logic_error&) { insertBlocked = true; }
        });
        Require(cloneBlocked && insertBlocked && runtime.MapCount() == 3 &&
            !g_registry.any_of<ecs::SectorPlacement, ecs::SpatialEntity, ecs::ViewActiveTag>(unplaced),
            "read-only query changed membership or leaked a private-map construction");
        const auto directMembers = ecs::map::queries::Around(runtime, g_registry, targetHandle);
        static_assert(sizeof(ecs::map::queries::Member) == 16);
        Require(directMembers.values.size() == 1 && directMembers.values[0].entity == member &&
            directMembers.values[0].Owner() == targetHandle, "published query lost ECS identity");
        auto directDetach = actors.Add(index, 150, 150, true);
        const auto beforeDetach = runtime.CaptureSector(targetHandle);
        const auto detachEpoch = ecs::ai_runtime::spatialEpoch;
        g_registry.remove<ecs::SectorPlacement>(directDetach);
        Require(!runtime.ReadMembers(targetHandle)->values.contains(directDetach) && ecs::ai_runtime::spatialEpoch != detachEpoch,
            "direct ECS placement removal did not invalidate spatial snapshots");
        Require(!runtime.Current(beforeDetach), "direct detach did not advance membership revision");

        // The general AI fixture attaches TagPC after insertion to freeze
        // counters. Reinsert this player with TagPC already present to exercise
        // actual activation, movement between sectors and direct detach.
        auto player = actors.Add(index, 200, 200, false);
        maps.MembershipOps().Remove(targetHandle, player);
        const auto beforePlayer = runtime.CaptureSector(targetHandle);
        Require(maps.MembershipOps().Insert(targetHandle, player) && runtime.CaptureSector(targetHandle).nearbyPlayers == 1 &&
            !runtime.Current(beforePlayer), "player activation not stored in ECS");
        g_registry.get<ecs::Position>(player) = {12900, 100, 0};
        const auto destination = maps.MapRuntime().Locate(index, 12900, 100);
        Require(destination && maps.MembershipOps().Insert(destination, player), "cross-sector membership transfer failed");
        auto destinationState = runtime.CaptureSector(destination);
        Require(destinationState.members == std::vector{player} && destinationState.nearbyPlayers == 1 &&
            runtime.CaptureSector(targetHandle).nearbyPlayers == 0 && !runtime.ReadMembers(targetHandle)->values.contains(player),
            "player transfer left stale membership or activation");
        g_registry.remove<ecs::SectorPlacement>(player);
        Require(runtime.CaptureSector(destination).nearbyPlayers == 0 &&
            !runtime.Current(destinationState), "direct player detach left activation awake");
        // Keep this test focused on spatial removal, with no quest/session leaf
        // services. ECS membership still performs the real detach callbacks.
        g_registry.get<ecs::SpatialKindTag>(member).kind = ecs::SpatialKind::Building;
        g_registry.get<ecs::Position>(outsider) = {100, 100, 0};
        g_registry.get<ecs::MapIndex>(outsider).value = index;
        const ecs::ai_search::live::Request request{member, 5000};
        const auto aiSnapshot = ecs::ai_search::live::Capture(std::span(&request, 1));
        Require(ecs::ai_search::live::CurrentQuery(aiSnapshot, 0), "fresh AI snapshot not usable on ECS map");
        struct DrainProbe {
            ecs::MapWorld& maps; int index; ecs::map::SectorHandle targetHandle;
            entt::entity member, outsider; ecs::map::Snapshot snapshot;
            const ecs::ai_search::live::Captured& aiSnapshot; int callbacks{};
            void Detached(entt::registry&, entt::entity entity) {
                if (entity != member) return;
                ++callbacks;
                Require(!maps.MapRuntime().Current(snapshot), "map snapshot stayed current in teardown");
                Require(ecs::ai_runtime::spatialEpoch != aiSnapshot.spatialEpoch, "map teardown did not invalidate AI epoch");
                Require(!ecs::ai_search::live::CurrentQuery(aiSnapshot, 0), "AI snapshot stayed current in map teardown");
                Require(maps.MapRuntime().Locate(index, 100, 100) == targetHandle, "lookup retired before callback finished");
                for (auto sector : snapshot.sectors)
                    Require(maps.MapRuntime().Access(sector).lifecycle->closed, "callback saw a partly open map");
                const auto before = maps.TerrainOps().Get(targetHandle, 100, 100);
                Require(!maps.TerrainOps().Set(targetHandle, 2, 2, ATTR_OBJECT), "draining map accepted terrain write");
                Require(maps.TerrainOps().Get(targetHandle, 100, 100) == before, "draining map accepted terrain mutation");
                Require(!maps.MembershipOps().Insert(targetHandle, outsider), "callback entered a draining map");
                ecs::MapInstances().Retire(maps.MapRuntime().Find(index)); // reentrant destroy must be a no-op
            }
        } probe{maps, index, targetHandle, member, outsider, cloneSnapshot, aiSnapshot};
        entt::scoped_connection connection{g_registry.on_destroy<ecs::SectorPlacement>().connect<&DrainProbe::Detached>(probe)};
        ecs::MapInstances().Retire(maps.MapRuntime().Find(index));
        Require(probe.callbacks == 1, "native detach callback did not run exactly once");
        Require(!runtime.Find(index) && !runtime.Valid(cloneHandle) && !runtime.Valid(targetHandle), "private map survived teardown");
        Require(!runtime.Current(cloneSnapshot) && runtime.Current(baseSnapshot), "wrong map snapshot invalidated");
        int retiredVisits = 0;
        auto countRetired = [&](entt::entity) { ++retiredVisits; };
        directMembers.ForEach(runtime, g_registry, countRetired);
        Require(retiredVisits == 0, "ECS query visited a retired private map");
        Require(runtime.MapCount() == 2 && runtime.SectorCount() == initialSectors, "private teardown leaked ECS state");
        Require(catalog.Npcs(index).empty() && catalog.Bosses(index).empty() && catalog.Areas(index).empty() &&
            catalog.Npcs(9001).size() == 1 && catalog.RecordCount() == 3, "native retirement leaked/crossed metadata");
        ecs::MapInstances().Retire(maps.MapRuntime().Find(index));
        // A captured query must reject a retired generation after the actor
        // has entered a different, live sector.
        g_registry.get<ecs::Position>(member) = {100, 100, 0};
        g_registry.get<ecs::MapIndex>(member).value = 9001;
        Require(maps.MembershipOps().Insert(source, member), "generation test reinsert failed");
        ecs::map::queries::Members stale;
        stale.values.push_back({member, targetHandle.entity, targetHandle.world});
        int staleVisits = 0;
        auto visitStale = [&](entt::entity) { ++staleVisits; };
        stale.ForEach(runtime, g_registry, visitStale);
        Require(staleVisits == 0 && ecs::map::queries::Owner(runtime, g_registry, member) == source, "retired snapshot visited a replacement sector");
        for (int n = 0; n < 128; ++n) {
            const int next = ecs::MapInstances().Create(maps.MapRuntime().Find(9001)).index;
            Require(next >= 10000, "repeated clone failed");
            auto handle = runtime.Find(next);
            Require(handle != cloneHandle, "stale map generation reused");
            ecs::MapInstances().Retire(maps.MapRuntime().Find(next));
            Require(runtime.GeometryOf(baseHandle) == geometry &&
                *geometry == catalog.Region(9001)->geometry && catalog.Region(9003) == remoteDefinition,
                "private churn moved live geometry/catalog definition");
        }
        Require(runtime.MapCount() == 2 && runtime.SectorCount() == initialSectors, "repeated clone leaked ECS state");
        Require((maps.TerrainOps().Get(source, 100, 100) & ATTR_WATER) && runtime.ReadMembers(source)->values.contains(member), "private retirement corrupted base ECS state");
        const int leavingMap = ecs::MapInstances().Create(maps.MapRuntime().Find(9001)).index;
        Require(leavingMap >= 10000, "detach callback map creation failed");
        const auto leavingSector = maps.MapRuntime().Locate(leavingMap, 100, 100);
        auto leavingPlayer = actors.Add(leavingMap, 100, 100, false);
        maps.MembershipOps().Remove(leavingSector, leavingPlayer);
        Require(maps.MembershipOps().Insert(leavingSector, leavingPlayer), "counted player reinsert failed");
        struct RetireOnDetach {
            ecs::MapWorld& maps; int map; entt::entity player;
            void Detached(entt::registry&, entt::entity entity) {
                if (entity == player) ecs::MapInstances().Retire(maps.MapRuntime().Find(map));
            }
        } retire{maps, leavingMap, leavingPlayer};
        entt::scoped_connection retirement{g_registry.on_destroy<ecs::SectorPlacement>().connect<&RetireOnDetach::Detached>(retire)};
        maps.MembershipOps().Remove(leavingSector, leavingPlayer);
        Require(!runtime.Find(leavingMap) && !g_registry.all_of<ecs::SectorPlacement>(leavingPlayer),
            "player detach callback did not safely retire the map");
        std::cout << "MAP_RUNTIME_NATIVE_PASSED clones=131 reentrant_teardown=1 terrain_cow=1 sector_ecs=1 generations=1 retire_on_player_detach=1 catalog=1 remote_definition=1 instance_metadata_cleanup=1 geometry_borrow=1 ecs_queries=1 readonly_mutation_guard=1 membership_ecs=1 activation_order=1 retire_during_prepare=1 terrain_ecs=1 terrain_flags=1 map_drain_ecs=1\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "MAP_RUNTIME_NATIVE_FAILED " << error.what() << '\n'; return 1;
    }
}

int RunAIRuntimeExperiment(const std::string& fixtureRoot,bool measure)
{
    try {
        Require(g_registry.storage<entt::entity>().size()==0,"AI runtime experiment requires an unstarted world");
        test_server=false;passes_per_sec=25;
        LZOManager compression;ecs::MapWorld maps;CHARACTER_MANAGER characters;
        quest::CQuestManager quests;CMobManager mobs;
        const auto root=std::filesystem::absolute(fixtureRoot);
        PrepareMaps(root,maps);
        std::ofstream(root/"group.json")<<R"({"groups":[]})";
        std::ofstream(root/"group_group.json")<<R"({"groups":[]})";
        Require(LocaleService_InitFlat(root.string(),"utf8mb4"),"fixture locale failed");
        TMobTable table{};table.dwVnum=990001;table.bType=CHAR_TYPE_MONSTER;table.wAggressiveSight=20000;
        Require(mobs.Initialize(&table,1),"fixture mob prototype failed");
        NativeChecks();NativeRandomChecks();RuntimeChecks();
        if(measure)RuntimeMatrix(mobs);
        std::cout<<"AI_RUNTIME_EXPERIMENT_PASSED\n";return 0;
    }catch(const std::exception& error){ecs::ai_runtime::Shutdown();std::cerr<<"AI_RUNTIME_EXPERIMENT_FAILED "<<error.what()<<'\n';return 1;}
}
int RunAISearchExperiment(const std::string& fixtureRoot,bool measure,bool mobHeavyOnly)
{
    try {
        Require(g_registry.storage<entt::entity>().size()==0,"AI experiment requires an empty, unstarted world");
        test_server=false;LZOManager compression;ecs::MapWorld maps;PrepareMaps(std::filesystem::absolute(fixtureRoot),maps);
        NativeChecks();NativeRandomChecks();if(measure)RunMatrix(mobHeavyOnly);
        std::cout<<"AI_SEARCH_EXPERIMENT_PASSED\n";return 0;
    }catch(const std::exception& error){std::cerr<<"AI_SEARCH_EXPERIMENT_FAILED "<<error.what()<<"\n";return 1;}
}
}
