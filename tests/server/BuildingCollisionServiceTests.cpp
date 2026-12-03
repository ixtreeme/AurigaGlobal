#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/services/BuildingCollisionService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include "../../SRC/Server/GameServer/ecs/components/spatial_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <Core/Logging.hpp>
#include <functional>
#include <future>
#include <iostream>
#include <source_location>
#include <stdexcept>

// Real leases, terrain/raster/COW, map membership and activity dispatch. Only
// optional operation leaves are controlled to model atomic refusal/exception
// and reentrant callbacks. The ordinary path calls production TerrainRegion.
entt::registry g_registry;
int passes_per_sec=25;
LPHEART thecore_heart=nullptr;
int64_t thecore_pulse(){std::abort();}

namespace {
namespace collision=ecs::building_collision;
namespace map=ecs::map;
constexpr uint32_t Object=1u<<7, Other=1u<<5;
const map::TerrainRegionRect Border{6350,100,6500,250,0};
const map::TerrainRegionRect Local{1000,1000,1200,1300,45};
int checks{};
void Check(bool good,const char* why,std::source_location at=std::source_location::current()) {
    ++checks;if(!good)throw std::runtime_error(std::string(why)+" at "+std::to_string(at.line()));
}
enum class Outcome { Real, Refuse, Throw };
struct Fixture;
Fixture* active{};
bool Set(map::MapHandle,const map::TerrainRegionRect&,uint32_t);
bool Remove(map::MapHandle,const map::TerrainRegionRect&,uint32_t);

struct Fixture {
    ecs::MapWorld world;
    map::MapHandle source, otherMap;
    Outcome setOutcome=Outcome::Real,removeOutcome=Outcome::Real;
    int sets{},removes{};
    uint32_t nextID=1;
    std::function<void()> beforeSet,afterSet,beforeRemove,afterRemove;
    Fixture() {
        active=this;
        source=Publish(1);otherMap=Publish(2);
        Bind(source);Bind(otherMap);
        collision::Configure({Set,Remove});
    }
    ~Fixture() {
        beforeSet={};afterSet={};beforeRemove={};afterRemove={};
        setOutcome=removeOutcome=Outcome::Real;
        try {collision::Clear();}catch(...) {}
        world.Activities().Clear();g_registry.clear();
        collision::Configure();active=nullptr;
    }
    map::MapHandle Publish(int index) {
        auto& runtime=world.MapRuntime();const int base=index==1?0:12800;
        const map::SectorBinding sectors[]{{map::SectorPackageAt(base,0)},{map::SectorPackageAt(base+6400,0)}};
        if(!runtime.Metadata().Region(index))Check(runtime.Metadata().Define({index,"collision_"+std::to_string(index),{base,0,12800,6400,50}}),"map metadata fixture failed");
        const auto result=runtime.Publish(index,index,{base,0,12800,6400,50},sectors);
        Check(bool(result),"collision map fixture failed");return result;
    }
    void Bind(map::MapHandle value,uint32_t flags=Other) {
        const std::vector<uint32_t> cells(map::TerrainPage::Cells,flags);
        for(const auto sector:world.MapRuntime().Capture(value).sectors)
            Check(world.TerrainOps().Bind(sector,cells),"collision terrain fixture bind failed");
    }
    entt::entity Building(int index=1) {
        const auto entity=g_registry.create();const auto where=index==1?source:otherMap;
        auto& state=g_registry.emplace<ecs::BuildingState>(entity);state.map=where;state.objectId=nextID++;state.vnum=14000;
        const int base=index==1?0:12800;
        g_registry.emplace<ecs::SpatialKindTag>(entity,ecs::SpatialKind::Building);
        g_registry.emplace<ecs::Position>(entity,base+1000,1000,0);g_registry.emplace<ecs::MapIndex>(entity,index);
        Check(world.MembershipOps().Insert(world.MapRuntime().Locate(index,base+1000,1000),entity),"collision building membership failed");
        return entity;
    }
    collision::Handle Apply(entt::entity building,const map::TerrainRegionRect& region=Local,map::MapHandle value={}) {
        Check(collision::Apply(building,value?value:source,region,Object),"valid collision apply refused");
        const auto lease=collision::Find(building);const auto state=collision::Read(lease);
        Check(lease&&state&&state->applied&&!state->pending&&state->building==building,"collision lease was not published after terrain apply");
        return lease;
    }
    void Advance(int64_t delta) {ecs::UpdateMapActivities(world.Activities().Pulse()+delta);}
    uint32_t At(int32_t x,int32_t y,int index=1) {return world.TerrainOps().At(index,x,y);}
    bool Blocked(map::MapHandle value,const map::TerrainRegionRect& region=Local) {return map::TerrainRegion(world.MapRuntime()).Check(value,region,Object);}
    std::vector<uint32_t> UnbindRight() {
        const auto right=world.MapRuntime().Sector(source,1);const auto snapshot=world.TerrainOps().Capture(right);
        Check(bool(snapshot.page),"right terrain fixture missing before unbind");
        std::vector<uint32_t> cells(map::TerrainPage::Cells);
        for(uint32_t row=0;row<map::TerrainPage::Side;++row)
            Check(snapshot.page->CopyRow(row,std::span(cells).subspan(row*map::TerrainPage::Side,map::TerrainPage::Side)),"right terrain fixture copy failed");
        auto* terrain=world.MapRuntime().Access(right).terrain;terrain->attributes.reset();++terrain->revision;
        return cells;
    }
    void RestoreRight(const std::vector<uint32_t>& cells) {
        Check(world.TerrainOps().Bind(world.MapRuntime().Sector(source,1),cells),"right terrain restore failed");
    }
    void RetireSource() {
        Check(map::lifecycle::Drain(world.MapRuntime(),world.MembershipOps(),source),"collision map drain failed");
        Check(world.MapRuntime().Retire(source),"collision map retirement failed");
    }
};
bool Set(map::MapHandle value,const map::TerrainRegionRect& region,uint32_t flags) {
    auto& f=*active;++f.sets;
    if(f.beforeSet){auto callback=f.beforeSet;callback();}
    if(f.setOutcome==Outcome::Refuse)return false;
    if(f.setOutcome==Outcome::Throw)throw std::bad_alloc();
    const bool result=map::TerrainRegion(f.world.MapRuntime()).Set(value,region,flags);
    if(f.afterSet){auto callback=f.afterSet;callback();}
    return result;
}
bool Remove(map::MapHandle value,const map::TerrainRegionRect& region,uint32_t flags) {
    auto& f=*active;++f.removes;
    if(f.beforeRemove){auto callback=f.beforeRemove;callback();}
    if(f.removeOutcome==Outcome::Refuse)return false;
    if(f.removeOutcome==Outcome::Throw)throw std::bad_alloc();
    const bool result=map::TerrainRegion(f.world.MapRuntime()).Remove(value,region,flags);
    if(f.afterRemove){auto callback=f.afterRemove;callback();}
    return result;
}
bool RefusedApply(entt::entity owner,map::MapHandle value,const map::TerrainRegionRect& rectangle=Local) {
    try {return !collision::Apply(owner,value,rectangle,Object);}
    catch(const std::exception&) {return true;}
}
void NormalOwnershipAndNoopRelease() {
    Fixture f;const auto owner=f.Building();const auto lease=f.Apply(owner);
    Check(lease.entity!=owner&&g_registry.all_of<collision::State>(lease.entity)&&g_registry.all_of<collision::Link>(owner),"collision authority remained on the spatial building");
    const auto copy=*collision::Read(lease);auto changed=copy;changed.applied=false;changed.building=entt::null;
    Check(collision::Read(lease)->applied&&collision::Read(lease)->building==owner,"Read exposed borrowed collision state");
    Check(f.Blocked(f.source)&&f.sets==1,"terrain collision was not applied exactly once");
    Check(collision::Release(owner)&&!collision::Read(lease)&&!collision::Find(owner),"successful collision release retained its owner/lease");
    Check(g_registry.valid(owner)&&!f.Blocked(f.source),"collision release destroyed actor or retained terrain flags");
    const auto removed=f.removes;Check(collision::Release(owner)&&f.removes==removed,"idempotent release repeated old terrain cleanup");
    Check(collision::Clear()&&f.world.Activities().Size()==0,"empty collision service leaked its watchdog");
}

void MissingTerrainRetainsCleanupUntilRebind() {
    Fixture f;const auto owner=f.Building();const auto lease=f.Apply(owner,Border);
    const auto right=f.UnbindRight();const auto beforeLeft=f.world.TerrainOps().Capture(f.world.MapRuntime().Sector(f.source,0));
    Check(!collision::Release(owner),"incomplete region removal was reported successful");
    const auto pending=collision::Read(lease);
    Check(pending&&pending->applied&&pending->pending&&!collision::Find(owner),"failed cleanup lost its independently owned collision footprint");
    Check(f.world.TerrainOps().Current(beforeLeft)&&f.At(6350,100)==(Other|Object),"failed atomic cleanup partly cleared first sector");
    Check(!collision::CanPlace(f.source),"pending collision allowed a new placement on its map");
    const auto newcomer=f.Building();Check(RefusedApply(newcomer,f.source,Border)&&!collision::Find(newcomer),"pending cleanup admitted a competing collision lease");
    Check(f.world.Activities().Size()==1,"pending cleanup did not use exactly one watchdog");
    const auto attempts=f.removes;f.Advance(24);
    Check(collision::Read(lease)&&f.removes==attempts,"cleanup retried before its one-second deadline");
    f.RestoreRight(right);f.Advance(1);
    Check(!collision::Read(lease)&&f.At(6350,100)==Other&&f.At(6400,100)==Other,"rebound terrain did not clear both original footprint pages");
    Check(collision::CanPlace(f.source)&&collision::Apply(newcomer,f.source,Border,Object),"completed cleanup kept map placement blocked");
    collision::Retry();Check(f.At(6350,100)==(Other|Object)&&f.At(6400,100)==(Other|Object),"old retry erased a newly admitted building footprint");
    Check(collision::Release(newcomer),"replacement collision release failed");
}

void RawBuildingLossKeepsIndependentLease() {
    Fixture f;const auto owner=f.Building();const auto lease=f.Apply(owner,Border);const auto right=f.UnbindRight();
    g_registry.destroy(owner);
    const auto pending=collision::Read(lease);
    Check(pending&&pending->pending&&pending->applied&&!g_registry.valid(owner),"raw building destruction discarded cleanup state");
    const auto fresh=f.Building();Check(fresh!=owner&&RefusedApply(fresh,f.source,Border),"raw entity reuse adopted old cleanup or bypassed map fence");
    f.RestoreRight(right);f.Advance(25);
    Check(!collision::Read(lease)&&g_registry.valid(fresh)&&!f.Blocked(f.source,Border),"raw-owner retry destroyed successor or leaked collision");
    const auto next=f.Apply(fresh,Border);collision::Retry();
    Check(collision::Read(next)&&f.Blocked(f.source,Border),"retired raw-owner lease replayed against a successor");
}

void FailedAndThrowingRemovalRetryPolicy() {
    for(const auto mode:{Outcome::Refuse,Outcome::Throw}) {
        Fixture f;const auto a=f.Building(),b=f.Building();const auto first=f.Apply(a,Local);
        const map::TerrainRegionRect elsewhere{2000,1000,2200,1300,90};const auto second=f.Apply(b,elsewhere);
        f.removeOutcome=mode;
        Check(!collision::Release(a)&&!collision::Release(b),"failed/throwing removal escaped as successful cleanup");
        Check(collision::Read(first)->pending&&collision::Read(second)->pending&&f.world.Activities().Size()==1,"pending cleanup did not retain both leases behind one watchdog");
        const auto before=f.removes;f.Advance(25*300);
        Check(f.removes>before&&f.removes<=before+2,"late watchdog produced a catch-up cleanup burst");
        Check(collision::Read(first)&&collision::Read(second)&&f.Blocked(f.source,Local)&&f.Blocked(f.source,elsewhere),"retry refusal consumed active collision ownership");
        Check(collision::CanPlace(f.otherMap),"one map's pending cleanup blocked an unrelated map generation");
        f.removeOutcome=Outcome::Real;f.Advance(25);
        Check(!collision::Read(first)&&!collision::Read(second)&&!f.Blocked(f.source,Local)&&!f.Blocked(f.source,elsewhere),"cleanup did not recover after operation failure cleared");
    }
}

void SetFailuresLeaveNoCollisionOrLease() {
    for(const auto mode:{Outcome::Refuse,Outcome::Throw}) {
        Fixture f;const auto owner=f.Building();f.setOutcome=mode;
        Check(RefusedApply(owner,f.source)&&g_registry.valid(owner)&&!collision::Find(owner),"failed collision apply leaked actor link or destroyed actor");
        Check(!f.Blocked(f.source)&&g_registry.view<collision::State>().begin()==g_registry.view<collision::State>().end(),"failed collision apply left terrain or an orphan lease");
        Check(collision::Clear()&&f.world.Activities().Size()==0,"failed apply leaked watchdog work");
    }
    Fixture f;const auto owner=f.Building();const auto right=f.UnbindRight();
    Check(RefusedApply(owner,f.source,Border)&&f.At(6350,100)==Other&&!collision::Find(owner),"real atomic Set refusal left partial building collision");
    f.RestoreRight(right);Check(collision::CanPlace(f.source),"unapplied failed lease blocked future admission");
}

void ConstructorRemovalAndAllocationFailure() {
    for(int phase=0;phase<4;++phase) {
        Fixture f;const auto owner=f.Building();
        struct Observer {
            int phase;entt::entity owner;
            void Run(entt::registry& reg,entt::entity lease) {
                if(phase==0)reg.destroy(owner);
                else if(phase==1)reg.remove<collision::State>(lease);
                else if(phase==2)throw std::bad_alloc();
                else reg.get<collision::State>(lease).counted=true;
            }
        } observer{phase,owner};
        entt::scoped_connection connection=g_registry.on_construct<collision::State>().connect<&Observer::Run>(observer);
        Check(RefusedApply(owner,f.source),"constructor invalidation was admitted as a live collision");
        Check(f.sets==0&&!f.Blocked(f.source),"terrain was written before collision ownership survived construction");
        Check(g_registry.view<collision::State>().begin()==g_registry.view<collision::State>().end(),"constructor rollback leaked collision state");
        Check(g_registry.storage<entt::entity>().free_list()==size_t(phase==0?0:1),"constructor rollback leaked an empty controller entity");
        if(phase!=0)Check(g_registry.valid(owner)&&!collision::Find(owner),"constructor rollback destroyed the unrelated building lifetime");
        connection.release();
        const auto retryOwner=g_registry.valid(owner)?owner:f.Building();f.Apply(retryOwner);
        Check(collision::Clear()&&f.world.Activities().Size()==0,"constructor rollback poisoned admission or the service lease/watchdog count");
    }
    Fixture f;const auto owner=f.Building();
    struct LinkObserver {void Run(entt::registry&,entt::entity building){collision::Release(building);}} observer;
    entt::scoped_connection connection=g_registry.on_construct<collision::Link>().connect<&LinkObserver::Run>(observer);
    Check(RefusedApply(owner,f.source)&&f.sets==0&&!f.Blocked(f.source),"Link constructor release did not cancel its unpublished apply");
}

void SetCallbackOwnerLossAndReentry() {
    for(bool failedCleanup:{false,true}) {
        Fixture f;const auto owner=f.Building();collision::Handle captured;
        f.afterSet=[&] {
            captured=collision::Find(owner);Check(bool(captured),"committing terrain leaf lacked a preallocated ECS owner");
            g_registry.destroy(owner);
        };
        if(failedCleanup)f.removeOutcome=Outcome::Refuse;
        Check(RefusedApply(owner,f.source),"apply reported success after callback destroyed its building");
        f.afterSet={};
        if(failedCleanup) {
            Check(collision::Read(captured)&&collision::Read(captured)->pending&&f.Blocked(f.source),"post-commit owner loss forgot failed cleanup");
            f.removeOutcome=Outcome::Real;f.Advance(25);
        }
        Check(!collision::Read(captured)&&!f.Blocked(f.source),"post-commit owner loss left a collision orphan");
    }
    Fixture f;const auto owner=f.Building();const auto lease=f.Apply(owner);
    bool entered{};
    f.beforeRemove=[&] {
        if(entered)return;
        entered=true;collision::Release(owner);collision::Retry();
    };
    const auto before=f.removes;
    Check(collision::Release(owner)&&entered&&!collision::Read(lease)&&f.removes==before+1,"reentrant cleanup ran the same removal more than once");
}

void CleanupCallbackAdoptionPreservesNewWork() {
    Fixture f;const auto old=f.Building(),next=f.Building();const auto lease=f.Apply(old);
    struct Adoption {
        Fixture& fixture;entt::entity target;bool attempted{},adopted{};
        void Run(entt::registry&,entt::entity) {
            if(attempted)return;attempted=true;
            adopted=collision::Apply(target,fixture.source,Local,Object);
        }
    } adoption{f,next};
    entt::scoped_connection connection=g_registry.on_destroy<collision::Link>().connect<&Adoption::Run>(adoption);
    Check(collision::Release(old)&&adoption.attempted&&!collision::Read(lease)&&g_registry.valid(next),"cleanup callback lost object identities");
    Check(!adoption.adopted,"Link removal callback admitted new collision before the old removal finished");
    connection.release();
    if(!adoption.adopted)Check(collision::Apply(next,f.source,Local,Object),"finished cleanup did not allow deferred replacement");
    const auto newLease=collision::Find(next);collision::Retry();f.Advance(25);
    Check(newLease&&collision::Read(newLease)&&f.Blocked(f.source),"old cleanup cleared callback-adopted collision work");
}

void RetiredMapCannotClearReplacement() {
    Fixture f;const auto owner=f.Building();const auto lease=f.Apply(owner,Border);f.removeOutcome=Outcome::Refuse;
    Check(!collision::Release(owner)&&collision::Read(lease)->pending,"stale-map fixture did not retain pending state");
    const auto old=f.source;f.RetireSource();f.source=f.Publish(1);f.Bind(f.source);
    Check(f.source!=old,"reused map index did not change generation");
    const auto fresh=f.Building();f.removeOutcome=Outcome::Real;
    Check(collision::CanPlace(f.source),"old map generation blocked replacement map admission");
    const auto current=f.Apply(fresh,Border);collision::Retry();f.Advance(25);
    Check(!collision::Read(lease)&&collision::Read(current)&&f.At(6350,100)==(Object|Other)&&f.At(6400,100)==(Object|Other),"retired-map cleanup mutated new map generation");
    Check(!collision::CanPlace(old),"retired map was admitted as a placement target");
}

void OrdinaryDetachAndMapDrainLifecycle() {
    Fixture f;const auto owner=f.Building();const auto lease=f.Apply(owner);
    auto& members=f.world.MembershipOps();const auto sector=members.OwnerOf(owner);
    Check(bool(sector),"detach fixture lost its original membership");
    const auto removes=f.removes;
    members.Remove(sector,owner);
    const auto detached=collision::Read(lease);
    Check(!members.OwnerOf(owner)&&!g_registry.all_of<ecs::SectorPlacement>(owner),"ordinary membership removal did not detach the building");
    Check(detached&&detached->applied&&!detached->pending&&collision::Find(owner)==lease&&f.Blocked(f.source),"reversible active-map detach released collision ownership");
    f.Advance(25);
    Check(collision::Read(lease)&&f.removes==removes&&f.Blocked(f.source),"watchdog treated ordinary active-map detach as final retirement");
    Check(members.Insert(sector,owner)&&collision::Find(owner)==lease,"ordinary membership reinsertion replaced its retained collision lease");
    const auto old=f.source;
    Check(map::lifecycle::Drain(f.world.MapRuntime(),members,old),"actual map drain failed");
    Check(g_registry.valid(owner)&&!members.OwnerOf(owner)&&!g_registry.all_of<ecs::SectorPlacement>(owner),"map drain destroyed its non-character building or kept membership");
    Check(!collision::Read(lease)&&!collision::Find(owner)&&!g_registry.all_of<collision::Link>(owner),"map drain retained an applied collision lease after spatial detach");
    Check(f.world.Activities().Size()==0&&f.removes==removes,"map drain retained its collision watchdog or wrote closed terrain");
    Check(f.world.MapRuntime().Retire(old),"drained source map did not retire");
    f.source=f.Publish(1);f.Bind(f.source);const auto replacement=f.Building();const auto current=f.Apply(replacement);
    collision::Retry();f.Advance(25);
    Check(f.source!=old&&collision::Read(current)&&f.Blocked(f.source)&&g_registry.valid(owner),"old drain cleanup reached replacement-map collision or old building lifetime");
}

void ClearRetainsFailedCleanupAndGuards() {
    Fixture f;const auto owner=f.Building();const auto lease=f.Apply(owner);f.removeOutcome=Outcome::Refuse;
    Check(!collision::Clear()&&collision::Read(lease)&&collision::Read(lease)->pending,"terminal clear discarded a failed active-map cleanup");
    {
        map::queries::ReadScope scope;int rejected{};
        try{collision::Apply(owner,f.source,Local,Object);}catch(const std::logic_error&){++rejected;}
        try{collision::Release(owner);}catch(const std::logic_error&){++rejected;}
        try{collision::CanPlace(f.source);}catch(const std::logic_error&){++rejected;}
        try{collision::Retry();}catch(const std::logic_error&){++rejected;}
        try{collision::Clear();}catch(const std::logic_error&){++rejected;}
        Check(rejected==5&&collision::Read(lease)->pending,"read-only traversal entered collision mutation/admission");
    }
    const auto rejected=std::async(std::launch::async,[&] {
        int count{};
        try{collision::Find(owner);}catch(const std::logic_error&){++count;}
        try{collision::Read(lease);}catch(const std::logic_error&){++count;}
        try{collision::Apply(owner,f.source,Local,Object);}catch(const std::logic_error&){++count;}
        try{collision::CanPlace(f.source);}catch(const std::logic_error&){++count;}
        try{collision::Retry();}catch(const std::logic_error&){++count;}
        return count;
    }).get();
    Check(rejected==5&&collision::Read(lease)->pending,"worker accessed live collision state or mutated its queue");
    f.removeOutcome=Outcome::Real;
    Check(collision::Clear()&&!collision::Read(lease)&&f.world.Activities().Size()==0,"recovered clear left cleanup ownership/watchdog behind");
}
}

namespace ecs {MapWorld::MapWorld()=default;MapWorld::~MapWorld()=default;}
std::shared_ptr<spdlog::logger> logging::GetLogger(){static auto value=std::make_shared<spdlog::logger>("building-collision-test");return value;}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(){return logging::GetLogger();}
int main(){try{
    const auto run=[](const char* name,auto fn){std::cerr<<"[building-collision] "<<name<<'\n';fn();};
    run("NormalOwnershipAndNoopRelease",NormalOwnershipAndNoopRelease);
    run("MissingTerrainRetainsCleanupUntilRebind",MissingTerrainRetainsCleanupUntilRebind);
    run("RawBuildingLossKeepsIndependentLease",RawBuildingLossKeepsIndependentLease);
    run("FailedAndThrowingRemovalRetryPolicy",FailedAndThrowingRemovalRetryPolicy);
    run("SetFailuresLeaveNoCollisionOrLease",SetFailuresLeaveNoCollisionOrLease);
    run("ConstructorRemovalAndAllocationFailure",ConstructorRemovalAndAllocationFailure);
    run("SetCallbackOwnerLossAndReentry",SetCallbackOwnerLossAndReentry);
    run("CleanupCallbackAdoptionPreservesNewWork",CleanupCallbackAdoptionPreservesNewWork);
    run("RetiredMapCannotClearReplacement",RetiredMapCannotClearReplacement);
    run("OrdinaryDetachAndMapDrainLifecycle",OrdinaryDetachAndMapDrainLifecycle);
    run("ClearRetainsFailedCleanupAndGuards",ClearRetainsFailedCleanupAndGuards);
    Check(g_registry.view<collision::State>().begin()==g_registry.view<collision::State>().end(),"building collision fixture leaked an ECS lease");
    std::cout<<"Building collision service: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Building collision service failure: "<<error.what()<<'\n';return 1;}}
