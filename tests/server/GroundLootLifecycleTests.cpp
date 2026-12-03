#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/services/GroundLootService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/SpatialService.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/components/spatial_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <Core/Logging.hpp>
#include <functional>
#include <future>
#include <iostream>
#include <stdexcept>
#include <vector>

// Exercise the production controller, non-owning indexes and deadline queue.
// The clock, claim packet and owned-item SQL admission are controlled leaves;
// map identity, map draining and spatial membership are real production code.
entt::registry g_registry;
int passes_per_sec=25;
LPHEART thecore_heart=nullptr;
int64_t thecore_pulse(){std::abort();}

namespace {
namespace ground=ecs::ground_loot;
namespace items=auriga::item;
using Handle=ground::Handle;
using State=ground::State;
int checks{};
int64_t nowMs{};
std::function<void(entt::entity)> onRemove;
std::vector<entt::entity> removed;

void Check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}

struct Fixture {
    ecs::MapWorld world;
    int claims{},expirations{};
    std::function<void(Handle)> onClaim,onExpire;
    std::function<void()> onClock;
    int64_t startedAt{},startedPulse{};
    Fixture(){
        nowMs=1'000'000;startedAt=nowMs;startedPulse=world.Activities().Pulse();
        Check(bool(Publish(1))&&bool(Publish(2)),"ground fixture map publication failed");
        ground::Configure({[this]{if(onClock){auto fn=onClock;fn();}return nowMs;},
            [this](Handle handle){++claims;const auto state=ground::Read(handle);Check(state&&state->loot.claimPid==0,"claim notification preceded authoritative claim removal");if(onClaim){auto fn=onClaim;fn(handle);}},
            [this](Handle handle){++expirations;if(onExpire){auto fn=onExpire;fn(handle);}}});
    }
    ~Fixture(){
        onRemove={};onClaim={};onExpire={};onClock={};
        ground::Clear();world.Activities().Clear();g_registry.clear();removed.clear();
    }
    ecs::map::MapHandle Publish(int index){
        const int base=index==1?0:12800;auto& maps=world.MapRuntime();
        ecs::map::SectorBinding binding{ecs::map::SectorPackageAt(base,0),nullptr};
        if(!maps.Metadata().Region(index))Check(maps.Metadata().Define({index,"ground_"+std::to_string(index),{base,0,6400,6400,50}}),"ground map metadata failed");
        return maps.Publish(index,index,{base,0,6400,6400,50},std::span(&binding,1));
    }
    void Advance(int64_t ms){
        nowMs+=ms;
        ecs::UpdateMapActivities(startedPulse+(nowMs-startedAt)*passes_per_sec/1000);
    }
    entt::entity Visual(int map=1,bool published=true){
        const auto entity=g_registry.create();const int x=map==1?1000:13800;
        g_registry.emplace<ecs::SpatialKindTag>(entity,ecs::SpatialKind::TypedLoot);
        g_registry.emplace<ecs::Position>(entity,x,1000,0);
        g_registry.emplace<ecs::MapIndex>(entity,map);
        if(published)g_registry.emplace<ecs::TypedLootView>(entity,123u,std::vector<std::byte>{std::byte{226}},"claimant");
        Check(world.MembershipOps().Insert(world.MapRuntime().Locate(map,x,1000),entity),"ground visual placement failed");
        return entity;
    }
    State Data(uint32_t vid,bool claimed=true,bool published=true){
        State state{Visual(1,published),{{items::ItemKey::Create(6,2).value(),0,5},claimed?77u:0u,nowMs+items::GroundClaimMs,nowMs+items::GroundLifetimeMs}};
        state.vid=vid;state.source=world.MapRuntime().Find(1);state.mapIndex=1;return state;
    }
    Handle Create(uint32_t vid,bool claimed=true){
        const auto handle=ground::Create(Data(vid,claimed));
        Check(bool(handle)&&ground::Find(vid)==handle,"ground controller creation/index failed");return handle;
    }
    void Drain(ecs::map::MapHandle map){
        Check(ecs::map::lifecycle::Drain(world.MapRuntime(),world.MembershipOps(),map),"ground fixture map drain failed");
        Check(world.MapRuntime().Retire(map),"ground fixture map retirement failed");
    }
};

void ClaimsAndNaturalExpiry(){
    Fixture f;const auto handle=f.Create(101);const auto born=*ground::Read(handle);const auto visual=born.visual;
    Check(handle.entity!=visual&&g_registry.all_of<State>(handle.entity)&&g_registry.all_of<ground::VisualLink>(visual),"item state did not live on a separate linked ECS controller");
    Check(ground::Placed(handle)&&ground::SourceCurrent(handle)&&bool(born.task),"fresh ground controller is not placed/scheduled");
    f.Advance(59'960);Check(f.claims==0&&ground::Read(handle)->loot.claimPid==77,"claim cleared before sixty seconds");
    f.Advance(40);Check(f.claims==1&&ground::Read(handle)->loot.claimPid==0&&ground::Find(101)==handle,"sixty-second claim did not clear without retiring loot");
    f.Advance(239'960);Check(bool(ground::Read(handle))&&g_registry.valid(visual),"loot retired before five minutes");
    f.Advance(40);Check(!ground::Read(handle)&&!ground::Find(101)&&!g_registry.valid(visual)&&f.world.Activities().Size()==0,"five-minute loot expiry leaked visual, controller, index or activity");
    f.Advance(900'000);Check(f.claims==1&&f.expirations==0&&!ground::Retire(handle),"ordinary expiry repeated or entered owned SQL cleanup");
}

void ClaimVariantsAndLateDispatch(){
    Fixture f;
    auto open=f.Data(201,false);const auto unclaimed=ground::Create(std::move(open));
    auto longer=f.Data(202);longer.loot.claimEndsMs=nowMs+items::GroundLifetimeMs;const auto extended=ground::Create(std::move(longer));
    f.Advance(60'000);Check(f.claims==0&&ground::Read(extended)->loot.claimPid==77,"open or explicitly long dungeon claim used default sixty seconds");
    f.Advance(240'000);Check(!ground::Read(unclaimed)&&!ground::Read(extended)&&f.claims==0,"expiry emitted an unnecessary ownership-clear after retirement");
    const auto late=f.Create(203);f.Advance(600'000);
    Check(!ground::Read(late)&&f.claims==0&&f.world.Activities().Size()==0,"late update replayed a lapsed claim before final expiry");
}

void OptimisticWritesAndOperationTickets(){
    Fixture f;const auto handle=f.Create(301);const auto original=*ground::Read(handle);auto copy=original;
    copy.loot.grant.count=9;copy.sourcePid=77;copy.ownedId=12345;
    Check(ground::Write(handle,original.revision,copy),"current optimistic payload edit failed");
    const auto after=*ground::Read(handle);
    Check(after.loot.grant.count==9&&after.sourcePid==77&&after.ownedId==12345&&after.revision!=original.revision,"payload edit failed to own its state/revision");
    Check(!ground::Write(handle,original.revision,original)&&ground::Read(handle)->loot.grant.count==9,"stale snapshot overwrote current payload");
    for(int field=0;field<5;++field){
        auto bad=*ground::Read(handle);
        if(field==0)++bad.vid;if(field==1)bad.visual=entt::null;if(field==2)bad.source={};if(field==3)bad.mapIndex=2;if(field==4)++bad.operation;
        Check(!ground::Write(handle,bad.revision,bad),"payload edit changed controller identity/operation");
    }
    const auto first=ground::Begin(handle);
    Check(first&&ground::OperationCurrent(handle,*first)&&ground::Read(handle)->pending&&!ground::Begin(handle),"pending operation ticket did not exclude duplicate admission");
    Check(!ground::Complete(handle,*first+1)&&ground::Read(handle)->pending,"wrong operation completed pending work");
    f.Advance(600'000);Check(ground::Read(handle)->pending&&f.expirations==0,"deadline ran SQL cleanup during an in-flight operation");
    Check(ground::Complete(handle,*first)&&!ground::Complete(handle,*first)&&!ground::OperationCurrent(handle,*first),"operation completion was not one-shot");
    const auto second=ground::Begin(handle);Check(second&&*second!=*first&&!ground::Complete(handle,*first)&&ground::OperationCurrent(handle,*second),"old completion adopted a newer operation");
    Check(ground::Complete(handle,*second),"new operation could not complete");
    f.onExpire=[&](Handle h){const auto ticket=ground::Begin(h);Check(ticket.has_value(),"expiry SQL retry could not acquire operation");};
    f.Advance(1000);Check(f.expirations==1&&ground::Read(handle)->pending,"completed expired owned work was not retried through SQL");
}

void PendingWorkSurvivesVisualAndMapLoss(){
    for(bool rawVisual:{false,true})for(bool success:{false,true}){
        Fixture f;auto state=f.Data(401);state.sourcePid=77;state.ownedId=999;const auto handle=ground::Create(std::move(state));
        const auto before=*ground::Read(handle);const auto ticket=ground::Begin(handle);Check(ticket.has_value(),"pending loss fixture admission failed");
        if(rawVisual)g_registry.destroy(before.visual);else f.Drain(before.source);
        Check(ground::Find(401)==handle&&ground::Read(handle)->pending&&ground::OperationCurrent(handle,*ticket)&&!ground::Placed(handle),"spatial/map loss discarded pending durable state");
        if(!rawVisual){const auto freshMap=f.Publish(1);Check(freshMap!=before.source&&!ground::SourceCurrent(handle),"old ground work adopted same-index map generation");}
        f.Advance(600'000);Check(f.expirations==0&&ground::Read(handle)->pending,"lost pending work performed concurrent expiry");
        Check(ground::Complete(handle,*ticket),"detached pending operation lost its matching completion");
        if(success){Check(ground::Retire(handle)&&!ground::Read(handle)&&!ground::Find(401),"successful detached pickup failed to retire exact controller");}
        else{
            f.onExpire=[&](Handle h){const auto retry=ground::Begin(h);Check(retry.has_value(),"detached durable retry could not begin");Check(ground::Retire(h),"inline detached expiry could not retire");};
            f.Advance(1000);Check(f.expirations==1&&!ground::Read(handle)&&!ground::Find(401),"failed detached operation did not clean up through owned expiry");
        }
        Check(f.world.Activities().Size()==0,"detached terminal operation left a timer");
    }
}

void GenerationAndIndexReuse(){
    Fixture f;const auto old=f.Create(501);const auto previous=*ground::Read(old);const auto nextVisual=f.Visual();
    auto duplicate=f.Data(501);const auto duplicateVisual=duplicate.visual;
    Check(!ground::Create(std::move(duplicate))&&ground::Find(501)==old,"duplicate VID replaced a live controller");
    if(g_registry.valid(duplicateVisual))g_registry.destroy(duplicateVisual);
    g_registry.destroy(old.entity);
    Check(!ground::Find(501)&&!ground::Read(old)&&!g_registry.valid(previous.visual)&&!f.world.Activities().Valid(previous.task),"raw nonpending controller destruction leaked indexes/visual/deadline");
    State fresh{nextVisual,previous.loot};fresh.vid=501;fresh.source=previous.source;fresh.mapIndex=1;
    const auto successor=ground::Create(std::move(fresh));
    Check(successor&&successor!=old&&!ground::Read(old)&&ground::Find(501)==successor,"full entity generation was not enforced after VID reuse");
    Check(!ground::Retire(old)&&!ground::Complete(old,1)&&ground::Read(successor),"old handle retired/completed successor controller");
    f.Advance(300'000);Check(!ground::Find(501),"successor lifetime did not expire independently");
}

void CurrencyOperationIndexes(){
    Fixture f;items::CurrencyDropIntent currency;currency.operation[0]=7;currency.core="fixture";currency.run=3;currency.owner=77;currency.amount=99;currency.createdAtMs=1;currency.expiresAtMs=300001;currency.nowAtMs=1;currency.map=1;currency.x=1000;currency.y=1000;currency.create=true;
    auto state=f.Data(601,false);state.currency=currency;const auto first=ground::Create(std::move(state));
    Check(first&&ground::FindCurrency(currency.operation)==first,"currency operation did not index its ECS controller");
    auto duplicate=f.Data(602,false);duplicate.currency=currency;const auto visual=duplicate.visual;
    Check(!ground::Create(std::move(duplicate))&&ground::FindCurrency(currency.operation)==first&&!ground::Find(602),"currency replay published a second operation controller");
    if(g_registry.valid(visual))g_registry.destroy(visual);
    Check(ground::Retire(first)&&!ground::FindCurrency(currency.operation),"currency retirement left stale operation index");
    auto fresh=f.Data(603,false);fresh.currency=currency;const auto successor=ground::Create(std::move(fresh));
    Check(successor&&successor!=first&&ground::FindCurrency(currency.operation)==successor&&!ground::Retire(first),"old currency handle adopted replay successor");
    auto edit=*ground::Read(successor);edit.currency->operation[0]=8;const auto operation=edit.currency->operation;
    Check(ground::Write(successor,edit.revision,edit)&&!ground::FindCurrency(currency.operation)&&ground::FindCurrency(operation)==successor,"currency payload edit did not move its non-owning operation index");
    auto collision=f.Data(604,false);collision.currency=currency;const auto other=ground::Create(std::move(collision));
    edit=*ground::Read(other);edit.currency->operation=operation;
    Check(!ground::Write(other,edit.revision,edit)&&ground::FindCurrency(currency.operation)==other&&ground::FindCurrency(operation)==successor,"currency operation edit stole another controller's index");
}

void ClaimAndExpiryReentry(){
    Fixture f;const auto first=f.Create(701);Handle replacement;
    f.onClaim=[&](Handle h){Check(ground::Retire(h),"claim callback could not retire old controller");replacement=f.Create(701);};
    f.Advance(60'000);
    Check(replacement&&replacement!=first&&ground::Find(701)==replacement&&ground::Read(replacement)->loot.claimPid==77&&f.world.Activities().Size()==2,"old claim dispatch erased/replayed a reentrant same-VID successor or its wall-clock bridge");
    f.onClaim={};auto own=f.Data(702,false);own.sourcePid=77;own.ownedId=321;own.loot.expiresMs=nowMs+1000;const auto owned=ground::Create(std::move(own));
    Handle ownedSuccessor;
    f.onExpire=[&](Handle h){const auto operation=ground::Begin(h);Check(operation.has_value(),"inline SQL admission failed");Check(ground::Complete(h,*operation),"inline SQL completion failed");Check(ground::Retire(h),"inline SQL retirement failed");ownedSuccessor=f.Create(702,false);};
    f.Advance(1000);
    Check(f.expirations==1&&ownedSuccessor&&ownedSuccessor!=owned&&ground::Find(702)==ownedSuccessor&&ground::Read(ownedSuccessor)&&!ground::Read(owned),"inline SQL completion overwrote or retired reentrant successor");
    f.Advance(1000);Check(f.expirations==1,"old expired task repeated after inline replacement");
}

void RawVisualReuseAndReadCopies(){
    Fixture f;const auto handle=f.Create(801);auto copy=*ground::Read(handle);const auto oldVisual=copy.visual;
    copy.loot.grant.count=123;copy.reservedClaimName="modified copy";
    Check(ground::Read(handle)->loot.grant.count==5&&ground::Read(handle)->reservedClaimName.empty(),"Read exposed mutable controller state");
    g_registry.destroy(oldVisual);const auto fresh=f.Visual();
    Check(fresh!=oldVisual&&g_registry.valid(fresh)&&!ground::Placed(handle),"destroyed visual identity was silently reused");
    f.Advance(1000);
    Check(!ground::Read(handle)&&g_registry.valid(fresh),"old visual loss destroyed a recycled visual generation");
}

void ReservedPublicationStartsNewDeadlines(){
    Fixture f;auto state=f.Data(851,true,false);const auto visual=state.visual;
    state.pending=true;state.reservedClaimMs=60'000;state.reservedClaimName="gatherer";state.reservedView={std::byte{226},std::byte{3}};
    const auto handle=ground::Create(std::move(state));const auto reserved=*ground::Read(handle);
    Check(handle&&reserved.operation&&reserved.pending&&reserved.reservedClaimMs==60'000&&!g_registry.all_of<ecs::TypedLootView>(visual),"reservation was visible or lacked its pending operation");
    f.Advance(600'000);Check(ground::OperationCurrent(handle,reserved.operation)&&f.claims==0&&f.expirations==0&&!g_registry.all_of<ecs::TypedLootView>(visual),"reserved SQL work expired or published before commit");
    auto publish=*ground::Read(handle);publish.loot.claimEndsMs=nowMs+publish.reservedClaimMs;publish.loot.expiresMs=nowMs+items::GroundLifetimeMs;
    g_registry.emplace<ecs::TypedLootView>(visual,publish.vid,publish.reservedView,publish.reservedClaimName);
    publish.reservedView.clear();publish.reservedClaimName.clear();publish.reservedClaimMs=0;
    Check(ground::Write(handle,publish.revision,publish)&&ground::Complete(handle,reserved.operation),"matching reservation commit failed to publish/reset lifetime");
    f.Advance(59'960);Check(f.claims==0&&ground::Read(handle)->loot.claimPid==77,"reserved delay consumed the published claim window");
    f.Advance(40);Check(f.claims==1&&ground::Read(handle)->loot.claimPid==0,"published reservation did not clear claim after a fresh sixty seconds");
    f.Advance(240'000);Check(!ground::Read(handle)&&!g_registry.valid(visual),"published reservation did not expire after a fresh five minutes");
    auto abort=f.Data(852,true,false);abort.pending=true;abort.reservedClaimMs=60'000;const auto failed=ground::Create(std::move(abort));
    Check(ground::Retire(failed)&&!ground::Find(852),"failed reservation could not roll back its controller");
}

void OwnedRetryAndTransferPolicy(){
    {
        Fixture f;auto state=f.Data(861,false);state.sourcePid=77;state.ownedId=44;state.loot.expiresMs=nowMs+1000;const auto handle=ground::Create(std::move(state));
        f.Advance(1000);Check(f.expirations==1&&ground::Read(handle)&&!ground::Read(handle)->pending,"failed owned admission removed its durable cleanup state");
        f.Advance(960);Check(f.expirations==1,"owned cleanup retried earlier than one second");
        f.Advance(40);Check(f.expirations==2,"owned cleanup did not retry after one second");
        f.Advance(600'000);Check(f.expirations==3,"late owned retry generated a catch-up burst");
        f.onExpire=[&](Handle h){const auto ticket=ground::Begin(h);Check(ticket.has_value(),"owned retry did not begin pending SQL");};
        f.Advance(1000);Check(f.expirations==4&&ground::Read(handle)->pending,"accepted owned SQL failed to pause retries");
        f.Advance(600'000);Check(f.expirations==4,"in-flight owned SQL was admitted twice");
    }
    {
        Fixture f;const auto handle=f.Create(862);const auto state=*ground::Read(handle);auto& members=f.world.MembershipOps();
        members.Remove(members.OwnerOf(state.visual),state.visual);
        Check(members.Insert(f.world.MapRuntime().Locate(1,1000,1000),state.visual),"ground transfer fixture could not reinsert visual");
        Check(!ground::SourceCurrent(handle)&&!ground::Placed(handle),"detached visual silently revived old source ownership");
        f.Advance(1000);Check(!ground::Read(handle)&&!g_registry.valid(state.visual),"lost same-map visual retained stale loot state");
    }
    {
        Fixture f;const auto handle=f.Create(863);const auto state=*ground::Read(handle);auto& members=f.world.MembershipOps();
        members.Remove(members.OwnerOf(state.visual),state.visual);g_registry.get<ecs::MapIndex>(state.visual).value=2;g_registry.get<ecs::Position>(state.visual)={13800,1000,0};
        Check(members.Insert(f.world.MapRuntime().Locate(2,13800,1000),state.visual),"ground transfer fixture second-map insert failed");
        f.Advance(1000);
        Check(!ground::Read(handle)&&g_registry.valid(state.visual)&&members.OwnerOf(state.visual)==f.world.MapRuntime().Locate(2,13800,1000)&&!g_registry.all_of<ground::VisualLink>(state.visual),"old ground cleanup destroyed transferred visual or retained old relation");
    }
}

void WallDeadlinesSurviveHeartbeatCatchupCap(){
    for(bool owned:{false,true}){
        Fixture f;auto state=f.Data(865,false);const auto visual=state.visual;
        if(owned){state.sourcePid=77;state.ownedId=45;}
        const auto handle=ground::Create(std::move(state));const auto pulse=f.world.Activities().Pulse();
        f.onExpire=[&](Handle h){const auto operation=ground::Begin(h);Check(operation.has_value(),"post-stall owned expiry could not begin SQL cleanup");ground::Retire(h);};
        // The real core consumes at most thirty seconds of pulses after a long
        // stall. Ground lifetime is steady-clock based and must retain that
        // wall deadline rather than inheriting the discarded pulse backlog.
        nowMs+=600'000;ecs::UpdateMapActivities(pulse+30*passes_per_sec);
        nowMs+=1000;ecs::UpdateMapActivities(pulse+31*passes_per_sec);
        Check(!ground::Read(handle)&&!ground::Find(865)&&!g_registry.valid(visual),"steady-clock expiry waited for pulses discarded by the thirty-second heartbeat cap");
        Check(f.expirations==(owned?1:0)&&f.claims==0,"wall-clock expiry repeated SQL cleanup or emitted a stale claim");
    }
    {
        Fixture f;const auto handle=f.Create(866);const auto pulse=f.world.Activities().Pulse();
        nowMs+=120'000;ecs::UpdateMapActivities(pulse+30*passes_per_sec);
        nowMs+=1000;ecs::UpdateMapActivities(pulse+31*passes_per_sec);
        Check(f.claims==1&&ground::Read(handle)&&ground::Read(handle)->loot.claimPid==0,"post-stall wall deadline did not release an elapsed claim");
        Check(f.expirations==0,"post-stall claim release entered owned SQL cleanup");
        nowMs+=180'000;ecs::UpdateMapActivities(pulse+61*passes_per_sec);
        nowMs+=1000;ecs::UpdateMapActivities(pulse+62*passes_per_sec);
        Check(!ground::Read(handle)&&f.claims==1,"wall-clock claim processing lost its later expiry deadline");
    }
    {
        Fixture f;auto state=f.Data(867,false);state.sourcePid=77;state.ownedId=46;
        const auto handle=ground::Create(std::move(state));const auto operation=ground::Begin(handle);const auto pulse=f.world.Activities().Pulse();
        Check(operation.has_value(),"post-stall pending fixture admission failed");
        nowMs+=600'000;ecs::UpdateMapActivities(pulse+30*passes_per_sec);
        nowMs+=1000;ecs::UpdateMapActivities(pulse+31*passes_per_sec);
        Check(ground::OperationCurrent(handle,*operation)&&f.expirations==0,"wall-clock bridge reissued SQL work already in flight during a stall");
        Check(ground::Complete(handle,*operation),"post-stall SQL completion lost its operation fence");
        f.onExpire=[&](Handle h){ground::Retire(h);};nowMs+=1000;ecs::UpdateMapActivities(pulse+32*passes_per_sec);
        Check(f.expirations==1&&!ground::Read(handle),"post-stall failed SQL completion lost its wall-clock expiry retry");
    }
}

void ConstructionAndCleanupReentry(){
    for(bool throwing:{false,true}){
        Fixture f;auto data=f.Data(871);const auto visual=data.visual;bool invoked{};
        struct Observer {
            bool throwing;bool& invoked;
            void Run(entt::registry& reg,entt::entity entity){
                if(invoked)return;invoked=true;
                if(throwing)throw std::runtime_error("injected ground state construction failure");
                reg.remove<State>(entity);
            }
        } observer{throwing,invoked};
        bool caught{};Handle result;
        {entt::scoped_connection connection=g_registry.on_construct<State>().connect<&Observer::Run>(observer);
            try{result=ground::Create(std::move(data));}catch(const std::runtime_error&){caught=true;}}
        Check(invoked&&caught==throwing&&!result&&!ground::Find(871)&&f.world.Activities().Size()==0,"removed/throwing state constructor leaked index or timer");
        Check(g_registry.valid(visual),"failed pre-link controller construction destroyed caller-owned visual");
    }
    {
        Fixture f;auto data=f.Data(874);const auto visual=data.visual;
        struct Transfer {
            Fixture& fixture;
            void Run(entt::registry& reg,entt::entity visual){
                auto& membership=fixture.world.MembershipOps();membership.Remove(membership.OwnerOf(visual),visual);
                reg.get<ecs::MapIndex>(visual).value=2;reg.get<ecs::Position>(visual)={13800,1000,0};
                Check(membership.Insert(fixture.world.MapRuntime().Locate(2,13800,1000),visual),"link construction callback transfer failed");
            }
        } observer{f};
        Handle result;{entt::scoped_connection connection=g_registry.on_construct<ground::VisualLink>().connect<&Transfer::Run>(observer);result=ground::Create(std::move(data));}
        Check(!result&&!ground::Find(874)&&g_registry.valid(visual)&&!g_registry.all_of<ground::VisualLink>(visual)&&f.world.MembershipOps().OwnerOf(visual)==f.world.MapRuntime().Locate(2,13800,1000)&&f.world.Activities().Size()==0,
            "failed link publication destroyed transferred visual or leaked old controller");
    }
    {
        Fixture f;const auto old=f.Create(872);const auto previous=*ground::Read(old);Handle replacement;
        onRemove=[&](entt::entity visual){
            onRemove={};g_registry.get<ecs::MapIndex>(visual).value=2;g_registry.get<ecs::Position>(visual)={13800,1000,0};
            Check(f.world.MembershipOps().Insert(f.world.MapRuntime().Locate(2,13800,1000),visual),"cleanup callback transfer failed");
            State next{visual,previous.loot};next.vid=873;next.source=f.world.MapRuntime().Find(2);next.mapIndex=2;
            replacement=ground::Create(std::move(next));Check(bool(replacement),"cleanup callback could not adopt transferred visual");
        };
        Check(ground::Retire(old)&&replacement&&ground::Find(873)==replacement&&ground::Placed(replacement)&&g_registry.valid(previous.visual),"old retirement erased callback-adopted visual/controller");
        Check(!ground::Find(872)&&!ground::Read(old)&&!f.world.Activities().Valid(previous.task),"old cleanup retained its index or timer after transfer");
    }
}

void ConstructorIdentityCannotRedirectPublication(){
    for(int field=0;field<10;++field){
        Fixture f;auto state=f.Data(877);const auto originalVisual=state.visual;const auto other=f.Visual(2);
        struct Stomp {
            int field;entt::entity other;ecs::map::MapHandle otherMap;
            void Run(entt::registry& reg,entt::entity entity){
                auto& state=reg.get<State>(entity);
                if(field==0)state.visual=other;if(field==1)state.vid=999;if(field==2)state.source=otherMap;
                if(field==3)state.mapIndex=2;if(field==4)state.sourcePid=88;if(field==5)state.ownedId=44;
                if(field==6)state.pending=true;if(field==7)state.operation=99;
                if(field==8)state.task={entt::entity{100},123};
                if(field==9){items::CurrencyDropIntent currency;currency.operation[0]=42;state.currency=currency;}
            }
        } observer{field,other,f.world.MapRuntime().Find(2)};
        Handle handle;{entt::scoped_connection connection=g_registry.on_construct<State>().connect<&Stomp::Run>(observer);handle=ground::Create(std::move(state));}
        std::array<uint8_t,16> operation{};operation[0]=42;
        Check(!handle&&!ground::Find(877)&&!ground::Find(999)&&!ground::FindCurrency(operation)&&f.world.Activities().Size()==0,
            "constructor observer redirected unpublished ground identity or left indexed work");
        Check(g_registry.valid(other)&&f.world.MembershipOps().OwnerOf(other)==f.world.MapRuntime().Locate(2,13800,1000)&&!g_registry.all_of<ground::VisualLink>(other),
            "constructor rollback destroyed/adopted observer-target visual");
        Check(g_registry.valid(originalVisual),"pre-link constructor rollback retired caller-owned original visual");
    }
}

void ThrowingLeavesDoNotStrandWork(){
    {
        Fixture f;const auto handle=f.Create(881);
        f.onClaim=[](Handle){throw std::runtime_error("injected ownership packet failure");};
        bool caught{};try{f.Advance(60'000);}catch(const std::runtime_error&){caught=true;}
        Check(caught&&ground::Read(handle)&&ground::Read(handle)->loot.claimPid==0,"throwing claim notification lost authoritative claim transition");
        f.onClaim={};f.Advance(240'000);
        Check(!ground::Read(handle)&&!ground::Find(881)&&f.world.Activities().Size()==0,"throwing claim notification stranded five-minute expiry");
    }
    {
        Fixture f;auto state=f.Data(882,false);state.sourcePid=77;state.ownedId=44;state.loot.expiresMs=nowMs+1000;const auto handle=ground::Create(std::move(state));
        f.onExpire=[](Handle){throw std::runtime_error("injected owned SQL admission failure");};
        bool caught{};try{f.Advance(1000);}catch(const std::runtime_error&){caught=true;}
        Check(caught&&ground::Read(handle)&&!ground::Read(handle)->pending,"throwing owned admission destroyed or locked durable cleanup state");
        f.onExpire=[&](Handle h){const auto ticket=ground::Begin(h);Check(ticket.has_value(),"throwing owned admission did not permit retry");ground::Retire(h);};
        f.Advance(1000);
        Check(f.expirations==2&&!ground::Read(handle)&&f.world.Activities().Size()==0,"throwing owned admission stranded retry work");
    }
    {
        Fixture f;auto state=f.Data(883,false);state.sourcePid=77;state.ownedId=45;state.loot.expiresMs=nowMs+1000;const auto handle=ground::Create(std::move(state));
        std::optional<uint64_t> operation;
        f.onExpire=[&](Handle h){operation=ground::Begin(h);throw std::runtime_error("injected failure after SQL admission");};
        bool caught{};try{f.Advance(1000);}catch(const std::runtime_error&){caught=true;}
        Check(caught&&operation&&ground::OperationCurrent(handle,*operation),"throw after SQL admission lost the in-flight operation fence");
        f.Advance(600'000);Check(f.expirations==1&&ground::OperationCurrent(handle,*operation),"throw after SQL admission reissued pending durable work");
        Check(ground::Complete(handle,*operation),"throw after admission lost matching completion");
        f.onExpire=[&](Handle h){ground::Retire(h);};f.Advance(1000);
        Check(f.expirations==2&&!ground::Read(handle),"completed post-throw owned operation did not retry cleanup");
    }
    {
        Fixture f;const auto old=f.Create(884);Handle fresh;
        f.onClaim=[&](Handle h){ground::Retire(h);fresh=f.Create(884);throw std::runtime_error("injected failure after replacement");};
        bool caught{};try{f.Advance(60'000);}catch(const std::runtime_error&){caught=true;}
        Check(caught&&fresh&&fresh!=old&&ground::Find(884)==fresh&&ground::Read(fresh)->loot.claimPid==77&&f.world.Activities().Size()==2,"exception recovery erased/rearmed a callback-created successor or its wall-clock bridge");
        f.onClaim={};f.Advance(300'000);Check(!ground::Read(fresh),"callback-created successor lost its independent natural expiry");
    }
}

void AccessGuards(){
    Fixture f;const auto handle=f.Create(901);const auto state=*ground::Read(handle);
    {ecs::map::queries::ReadScope scope;bool rejected{};try{ground::Begin(handle);}catch(const std::logic_error&){rejected=true;}Check(rejected&&!ground::Read(handle)->pending,"read-only traversal admitted an item operation");}
    {ecs::map::queries::ReadScope scope;bool rejected{};try{ground::Retire(handle);}catch(const std::logic_error&){rejected=true;}Check(rejected&&ground::Read(handle),"read-only traversal retired ground state");}
    {ecs::map::queries::ReadScope scope;bool rejected{};try{ground::Write(handle,state.revision,state);}catch(const std::logic_error&){rejected=true;}Check(rejected,"read-only traversal edited ground state");}
    Check(std::async(std::launch::async,[&]{try{ground::Read(handle);}catch(const std::logic_error&){return true;}return false;}).get(),"worker read ground ECS state");
    Check(std::async(std::launch::async,[&]{try{ground::Find(901);}catch(const std::logic_error&){return true;}return false;}).get(),"worker read VID index");
    Check(std::async(std::launch::async,[&]{try{ground::Begin(handle);}catch(const std::logic_error&){return true;}return false;}).get(),"worker began ground mutation");
    Check(std::async(std::launch::async,[&]{try{ground::Retire(handle);}catch(const std::logic_error&){return true;}return false;}).get(),"worker retired ground state");
}
}

namespace ecs {MapWorld::MapWorld()=default;MapWorld::~MapWorld()=default;}
namespace ecs::SpatialService {
map::SectorHandle Owner(const entt::registry& reg,entt::entity entity){
    Check(&reg==&g_registry,"ground service queried a different actor registry");return MapWorld::instance().MembershipOps().OwnerOf(entity);
}
void RemoveEntity(entt::registry& reg,entt::entity entity){
    Check(&reg==&g_registry,"ground service removed from a different actor registry");
    removed.push_back(entity);auto& membership=MapWorld::instance().MembershipOps();
    if(const auto owner=membership.OwnerOf(entity))membership.Remove(owner,entity);
    if(onRemove){auto fn=onRemove;fn(entity);}
}
}
std::shared_ptr<spdlog::logger> logging::GetLogger(){static auto value=std::make_shared<spdlog::logger>("ground-loot-test");return value;}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(){return logging::GetLogger();}

int main(){try{
    const auto run=[](const char* name,auto fn){std::cerr<<"[ground-loot] "<<name<<'\n';fn();};
    run("ClaimsAndNaturalExpiry",ClaimsAndNaturalExpiry);run("ClaimVariantsAndLateDispatch",ClaimVariantsAndLateDispatch);
    run("OptimisticWritesAndOperationTickets",OptimisticWritesAndOperationTickets);run("PendingWorkSurvivesVisualAndMapLoss",PendingWorkSurvivesVisualAndMapLoss);
    run("GenerationAndIndexReuse",GenerationAndIndexReuse);run("CurrencyOperationIndexes",CurrencyOperationIndexes);
    run("ClaimAndExpiryReentry",ClaimAndExpiryReentry);run("RawVisualReuseAndReadCopies",RawVisualReuseAndReadCopies);
    run("ReservedPublicationStartsNewDeadlines",ReservedPublicationStartsNewDeadlines);run("OwnedRetryAndTransferPolicy",OwnedRetryAndTransferPolicy);
    run("WallDeadlinesSurviveHeartbeatCatchupCap",WallDeadlinesSurviveHeartbeatCatchupCap);
    run("ConstructionAndCleanupReentry",ConstructionAndCleanupReentry);run("ConstructorIdentityCannotRedirectPublication",ConstructorIdentityCannotRedirectPublication);
    run("ThrowingLeavesDoNotStrandWork",ThrowingLeavesDoNotStrandWork);run("AccessGuards",AccessGuards);
    Check(g_registry.view<State>().begin()==g_registry.view<State>().end(),"ground fixture leaked ECS controller state");
    std::cout<<"Ground loot lifecycle: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Ground loot lifecycle failure: "<<error.what()<<'\n';return 1;}}
