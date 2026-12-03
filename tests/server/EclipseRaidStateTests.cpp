#include "../../SRC/Server/GameServer/raid/EclipseRaidState.hpp"
#include "../../SRC/Server/GameServer/raid/EclipseRaidSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorMembership.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace EclipseRaid::RuntimeState;
int checks{};
void Check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
Run Fresh(uint32_t id,ecs::map::MapHandle map){Run run;run.id=id;run.map=4300001;run.mapHandle=map;run.members.push_back({7});run.scheduler.Add(10,EclipseRaid::Mechanic::Strike,5,20);return run;}
struct Fixture {
    entt::registry actors;ecs::map::Runtime maps;RunIndex index{actors};
    ecs::map::MapHandle map{maps.Publish(4300001,430,{}, {})};
};
struct Source final:SourceRuntime {
    Run& run;int& detached;int& destroyed;size_t& roster;
    Source(Run& r,int& d,int& dead,size_t& n):run(r),detached(d),destroyed(dead),roster(n){}
    ~Source()override{++destroyed;}
    void Detach()override{++detached;roster=run.members.size();}
    bool Update(uint32_t)override{return true;}
    void Attacked(entt::entity,int64_t)override{}
    void Died(entt::entity)override{}
};
void OwnershipAndDeferredClose(){
    Fixture f;const auto owner=f.index.Create(Fresh(1,f.map));Check(owner!=entt::null,"raid creation failed");
    auto* original=f.index.Find(owner);Check(original&&original->scheduler.timers.size()==1&&original->members.size()==1,"raid state was not stored in ECS");
    EclipseRaid::Actor relation;relation.run=1;relation.controller=owner;relation.incarnation=original->incarnation;
    int detached{},destroyed{};size_t roster{};original->source=std::make_shared<Source>(*original,detached,destroyed,roster);original->source->Bind(original);
    {Run copy=*original;Check(f.index.Create(copy)==entt::null,"active-source candidate was accepted as a new controller");}
    Check(detached==0&&original->source,"copied/candidate run retired its live ECS source");
    entt::entity successor=entt::null;
    {
        auto first=f.index.Acquire(owner);auto second=f.index.Acquire(1u);
        Check(first&&second&&first->leases==2,"nested leases did not pin the ECS run");
        SourceHold source(first->source);
        bool interrupted=false;
        try {
            Call call(f.actors,f.maps,*first);
            Call::Invoke([&]{
                Check(f.index.Close(owner,[](Run& run){ResetSource(run.source,&run);}),"raid close failed");
                Check(!f.index.Find(owner)&&f.actors.valid(owner)&&first->closing,"close did not remove routing before callbacks");
                successor=f.index.Create(Fresh(1,f.map));
                Check(successor!=entt::null&&successor!=owner,"same public raid ID could not be reused safely");
            });
        }catch(const Interrupted&){interrupted=true;}
        Check(interrupted&&detached==1&&roster==1&&destroyed==0,"closing callback did not interrupt while retaining source/state lifetime");
        Check(!f.index.Close(owner,[](Run&){}),"old owner close reached successor");
        Check(relation.controller!=successor&&relation.incarnation!=f.index.Find(successor)->incarnation,"old actor relation rebound reused public ID");
    }
    Check(!f.actors.valid(owner)&&destroyed==1&&f.index.Find(1u)->owner==successor,"last lease did not retire only its original owner");
    auto replacement=f.index.Acquire(successor);auto moved=f.index.Acquire(successor);moved=std::move(replacement);
    Check(moved&&moved->leases==1,"lease move assignment leaked a pin");
    f.index.Close(successor,[](Run&){});
}
void MapAndLeafGenerations(){
    Fixture f;const auto owner=f.index.Create(Fresh(2,f.map));auto lease=f.index.Acquire(owner);
    const auto actor=f.actors.create();lease->members[0].actor=actor;
    bool interrupted=false,after=false;int publications{},cleanup{};
    try {
        Call call(f.actors,f.maps,*lease);
        Call::Invoke([&]{Check(f.maps.BeginDrain(f.map)&&f.maps.Retire(f.map),"raid map retirement failed");});
        after=true;
    }catch(const Interrupted&){interrupted=true;}
    Check(interrupted&&!after&&!MapCurrent(f.maps,*lease),"map retirement resumed stale encounter algorithm");
    const auto fresh=f.maps.Publish(4300001,430,{},{});Check(fresh&&fresh!=f.map,"raid map fixture did not reuse index with new generation");
    {
        Call call(f.actors,f.maps,*lease);Call::NoThrow safe;
        Call::Invoke([&]{++publications;});
        Call::CleanupActor(actor,[&]{++cleanup;});
    }
    Check(publications==0&&cleanup==1,"stale-map cleanup either published or lost original actor effect release");
    f.actors.destroy(actor);const auto newActor=f.actors.create();
    {
        Call call(f.actors,f.maps,*lease);Call::NoThrow safe;
        Call::CleanupActor(actor,[&]{++cleanup;});
    }
    Check(newActor!=actor&&cleanup==1,"cleanup reached a recycled participant entity");
    f.index.Close(owner,[](Run&){});
}
void SourceDetachBeforeRawOwnerRemoval(){
    Fixture f;const auto owner=f.index.Create(Fresh(3,f.map));auto lease=f.index.Acquire(owner);
    int detached{},destroyed{};size_t roster{};lease->source=std::make_shared<Source>(*lease,detached,destroyed,roster);lease->source->Bind(lease.Get());
    {
        SourceHold source(lease->source);bool interrupted=false;
        try {Call call(f.actors,f.maps,*lease);Call::Invoke([&]{f.actors.destroy(owner);});}
        catch(const Interrupted&){interrupted=true;}
        Check(interrupted&&!lease&&detached==1&&roster==1&&destroyed==0,"raw owner removal did not detach source while roster was alive");
    }
    Check(destroyed==1,"retained source survived its last callback pin");
    const auto replacement=f.index.Create(Fresh(3,f.map));Check(replacement!=owner&&f.index.Find(3u)->owner==replacement,"removed owner blocked public ID replacement");
}
void CapturedSubjectOwnership(){
    entt::registry actors;ecs::map::Runtime maps;RunIndex index{actors};ecs::map::Membership membership{maps,actors};
    ecs::map::SectorBinding binding{0};
    const auto map=maps.Publish(4300001,430,{},std::span(&binding,1));
    const auto otherMap=maps.Publish(4300002,430,{},std::span(&binding,1));
    const auto owner=index.Create(Fresh(8,map));auto lease=index.Acquire(owner);
    auto foreignValue=Fresh(9,otherMap);foreignValue.map=4300002;const auto foreign=index.Create(std::move(foreignValue));
    const auto npc=actors.create();actors.emplace<ecs::MapIndex>(npc,4300001);
    EclipseRaid::Actor relation;relation.run=8;relation.controller=owner;relation.incarnation=lease->incarnation;relation.publishing=true;
    actors.emplace<EclipseRaid::Actor>(npc,relation);
    bool interrupted=false;int damage{},cleanup{};
    {
        Call call(actors,maps,*lease,Ownership(actors,maps,index,*lease));
        try{::EclipseRaid::Callbacks::InvokeActor(npc,[&]{++damage;actors.get<EclipseRaid::Actor>(npc).controller=foreign;});}
        catch(const Interrupted&){interrupted=true;}
        Call::NoThrow safe;::EclipseRaid::Callbacks::CleanupActor(npc,[&]{++cleanup;});
    }
    Check(interrupted&&damage==1&&cleanup==0&&actors.valid(npc),"live actor transfer continued old encounter or let cleanup touch foreign ownership");
    actors.get<EclipseRaid::Actor>(npc).controller=owner;
    const auto pc=actors.create();actors.emplace<ecs::MapIndex>(pc,4300001);actors.emplace<ecs::Position>(pc,100,100,0);lease->members[0].actor=pc;lease->members[0].entering=false;
    Check(membership.Insert(maps.Sector(map,0),pc),"raid participant membership fixture failed");
    interrupted=false;
    {
        Call call(actors,maps,*lease,Ownership(actors,maps,index,*lease));
        try{::EclipseRaid::Callbacks::InvokeActor(pc,[&]{
            actors.get<ecs::MapIndex>(pc).value=4300002;
            Check(membership.Insert(maps.Sector(otherMap,0),pc),"participant transfer fixture failed");
        });}catch(const Interrupted&){interrupted=true;}
    }
    Check(interrupted&&actors.valid(pc),"still-valid participant map transfer resumed old controller leaves");
    // Explicit rejoin captures the current origin; unrelated old source leaves
    // remain rejected, while the authorized admission warp is permitted.
    lease->members[0].entering=true;lease->members[0].entryIndex=4300002;lease->members[0].entryMap=otherMap;
    int admissions{};
    {Call call(actors,maps,*lease,Ownership(actors,maps,index,*lease));Call::InvokeActor(pc,[&]{++admissions;},false);}
    Check(admissions==1,"authorized member rejoin was rejected after return to origin map");
    auto foreignLease=index.Acquire(foreign);foreignLease->members[0].actor=pc;
    {
        Call call(actors,maps,*lease,Ownership(actors,maps,index,*lease));Call::NoThrow safe;
        Call::CleanupActor(pc,[&]{++cleanup;});
    }
    Check(cleanup==0,"retired participant cleanup removed successor controller effects");
    // Destructive cleanup uses the same policy and must preserve an adopted NPC.
    actors.get<EclipseRaid::Actor>(npc).controller=foreign;
    {Call call(actors,maps,*lease,Ownership(actors,maps,index,*lease));Call::NoThrow safe;Call::CleanupActor(npc,[&]{actors.destroy(npc);});}
    Check(actors.valid(npc),"destructive cleanup removed an actor adopted by a foreign controller");
}
void OutsideCallSourceCleanup(){
    Fixture f;const auto owner=f.index.Create(Fresh(10,f.map));auto* run=f.index.Find(owner);
    const auto foreign=f.index.Create(Fresh(11,f.map));
    const auto npc=f.actors.create(),pc=f.actors.create();
    f.actors.emplace<ecs::MapIndex>(npc,4300001);
    EclipseRaid::Actor relation;relation.controller=owner;relation.incarnation=run->incarnation;relation.publishing=true;
    f.actors.emplace<EclipseRaid::Actor>(npc,relation);run->members[0].actor=pc;
    int detached{},effects{},despawns{};
    struct CleanupSource final:SourceRuntime {
        entt::registry& actors;entt::entity npc,pc;int& detached;int& effects;int& despawns;
        CleanupSource(entt::registry& a,entt::entity n,entt::entity p,int& d,int& e,int& s):actors(a),npc(n),pc(p),detached(d),effects(e),despawns(s){}
        void Detach()override{++detached;::EclipseRaid::Callbacks::CleanupActor(npc,[&]{++despawns;actors.destroy(npc);});::EclipseRaid::Callbacks::CleanupActor(pc,[&]{++effects;});}
        bool Update(uint32_t)override{return true;}void Attacked(entt::entity,int64_t)override{}void Died(entt::entity)override{}
    };
    run->source=std::make_shared<CleanupSource>(f.actors,npc,pc,detached,effects,despawns);
    const Ownership ownership(f.actors,f.maps,f.index,*run);
    run->source->Bind(run,[ownership](uint64_t actor){return ownership(static_cast<entt::entity>(actor),true);});
    auto held=run->source;
    f.actors.get<EclipseRaid::Actor>(npc).controller=foreign;
    f.index.Find(foreign)->members[0].actor=pc;
    Check(::EclipseRaid::Callbacks::Scope::current_==nullptr,"outside-call cleanup fixture had an active scope");
    f.actors.destroy(owner);
    Check(detached==1&&despawns==0&&effects==0&&f.actors.valid(npc)&&f.actors.valid(pc),
        "raw owner destruction outside a call cleaned foreign actor/player state");
}
void ConstructionAndReadWalk(){
    Fixture f;
    struct Remove {void Made(entt::registry& actors,entt::entity e){actors.remove<Run>(e);}} remove;
    const auto before=f.actors.storage<entt::entity>().free_list();
    {entt::scoped_connection observer{f.actors.on_construct<Run>().connect<&Remove::Made>(remove)};
     Check(f.index.Create(Fresh(4,f.map))==entt::null,"removed construction component was revived");}
    Check(f.actors.storage<entt::entity>().free_list()==before&&f.index.Size()==0,"rejected construction leaked owner/directory state");
    struct Recursive {
        RunIndex& index;ecs::map::MapHandle map;bool entered{};entt::entity winner{entt::null};
        void Made(entt::registry&,entt::entity){if(!entered){entered=true;winner=index.Create(Fresh(5,map));}}
    } recursive{f.index,f.map};
    {entt::scoped_connection observer{f.actors.on_construct<Run>().connect<&Recursive::Made>(recursive)};
     Check(f.index.Create(Fresh(5,f.map))==entt::null,"outer publication replaced constructor's winning run");}
    Check(recursive.winner!=entt::null&&f.index.Find(5u)->owner==recursive.winner&&f.index.Size()==1,"recursive publication lost its indexed winner");
    bool createRejected=false,closeRejected=false;
    {ecs::map::queries::ReadScope read;
     try{f.index.Create(Fresh(6,f.map));}catch(const std::logic_error&){createRejected=true;}
     try{f.index.Close(recursive.winner,[](Run&){});}catch(const std::logic_error&){closeRejected=true;}}
    Check(createRejected&&closeRejected&&f.index.Find(5u),"raid controller mutation escaped read-walk protection");
}
}
int main(){try{OwnershipAndDeferredClose();MapAndLeafGenerations();SourceDetachBeforeRawOwnerRemoval();CapturedSubjectOwnership();OutsideCallSourceCleanup();ConstructionAndReadWalk();std::cout<<"ECLIPSE_RAID_STATE_PASSED checks="<<checks<<'\n';}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
