#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/item/TypedLoot.hpp"
#include "../../SRC/Server/GameServer/item/TypedMoney.hpp"
#include "../../SRC/Server/GameServer/item/ItemStore.hpp"
#include "../../SRC/Server/GameServer/item/ItemCatalogRuntime.hpp"
#include "../../SRC/Server/GameServer/item/TypedInventorySync.hpp"
#include "../../SRC/Server/GameServer/ecs/services/GroundLootService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/SpatialService.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/VisibilitySystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerItemActions.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/ChatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/ViewSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/components/quest_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/spatial_components.hpp"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/world/BattleArena.h"
#include "../../SRC/Server/SQL/AsyncSQL.h"
#include "PersistentItemFixture.hpp"
#include <item/OwnedGround.hpp>
#include <item/TypedGround.hpp>
#include <Core/Logging.hpp>
#include <deque>
#include <map>
#include <source_location>
#include <stdexcept>
#include <iostream>

// Compile with production TypedLoot, GroundLootService, SpatialService and the
// complete map runtime. SQL loads/completions, account lookups and packet output
// are controlled boundaries; the actual domain planners/validation stay linked.
entt::registry g_registry;
int passes_per_sec=25,test_server=0;
LPHEART thecore_heart=nullptr;
int64_t thecore_pulse(){std::abort();}

namespace {
namespace item=auriga::item;
namespace store=item::runtime;
namespace sql=item::persistence;
namespace ground=ecs::ground_loot;
namespace catalog_fixture=item_catalog_fixture;
int checks{},receipts{},goldCalls{},grantCalls{},inventorySends{},pumps{},delegatedTicks{};
uint32_t nextPid=1000;
uint64_t nextItem=10000;
std::shared_ptr<const item::ItemCatalog> catalog;
std::map<uint32_t,entt::entity> online;
std::map<uint64_t,sql::LoadedItemOwner> database;
std::vector<uint32_t> additions,removals;
std::function<void(entt::entity)> onPublish,onInventory;
enum class GrantMode { Deferred, ImmediateSuccess, ImmediateFailure, Refused };
GrantMode grantMode=GrantMode::Deferred;
TypedGrantRefusal refusal=TypedGrantRefusal::NoRoom;
std::deque<std::function<void(bool)>> grants;
bool submitAccepted=true,commitAccepted=true,loadThrows=false;
std::deque<store::ItemStore::Work> work;
struct Commit {
    std::vector<store::OwnerRead> reads;
    item::ItemCommit value;
    std::function<void(store::MultiCommitOutcome)> done;
};
std::deque<Commit> commits;
std::optional<item::CurrencyDropIntent> lastCurrency;
uint64_t lastGold{};
struct Admission {bool dead{},observer{},items{true};entt::entity party{entt::null};};
void Check(bool good,const char* why,std::source_location at=std::source_location::current()) {
    ++checks;if(!good)throw std::runtime_error(std::string(why)+" at "+std::to_string(at.line()));
}
void Live(entt::entity e,std::source_location at=std::source_location::current()){
    const auto why=std::string("external leaf received retired entity: ")+at.function_name();
    Check(g_registry.valid(e),why.c_str(),at);
}
item::ItemKey GoldKey(){return item::ItemKey::Create(item::ItemCategory::CurrencyToken,90001).value();}
std::shared_ptr<const item::ItemCatalog> Catalog(){
    auto source=persistent_item_fixture::Catalog();
    auto base=*std::ranges::find(source.items,catalog_fixture::GoldBar(),&item::ItemBaseRow::key);
    base.key=GoldKey();base.contentCode="currency.ground_gold";base.maxStack=1;
    source.items.push_back(base);source.currencyTokens.push_back({base.key,item::WalletCurrency::Gold,1});
    source.currencyTokenPolicies.push_back({base.key,item::CurrencyTokenMode::GroundGold});
    const auto built=item::BuildItemCatalog(std::move(source));Check(bool(built),"real integration catalog invalid");return *built;
}
ecs::map::MapHandle PublishMap(int index=1){
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    const int base=index==1?0:12800;
    if(!maps.Metadata().Region(index))Check(maps.Metadata().Define({index,"ground_integration_"+std::to_string(index),{base,0,6400,6400,50}}),"map metadata refused");
    const ecs::map::SectorBinding binding{ecs::map::SectorPackageAt(base,0),nullptr};
    return maps.Publish(index,index,{base,0,6400,6400,50},std::span(&binding,1));
}
entt::entity Player(){
    const auto e=g_registry.create();const auto pid=++nextPid;
    g_registry.emplace<ecs::TagCharacter>(e);g_registry.emplace<ecs::TagPC>(e);
    g_registry.emplace<ecs::CharacterType>(e,static_cast<uint8_t>(CHAR_TYPE_PC));
    g_registry.emplace<ecs::PlayerID>(e,pid);g_registry.emplace<ecs::PlayerName>(e,"ground_"+std::to_string(pid));
    g_registry.emplace<Admission>(e);g_registry.emplace<ecs::TypedItemLogin>(e);
    g_registry.get<ecs::TypedItemLogin>(e).token=100+pid;
    item::ItemOwner owner{item::ItemOwnerKind::Character,pid};
    sql::LoadedItemOwner state;state.fence={owner,7,1};
    state.storages={{{owner,item::ItemStorageKind::Inventory,1},5,9,2},{{owner,item::ItemStorageKind::TradeEscrow,item::OwnedGroundStorageId},5,9,2}};
    database[pid]=state;g_registry.emplace<ecs::TypedItems>(e,state);
    auto& quest=g_registry.emplace<ecs::QuestPCState>(e);quest.pc=std::make_unique<quest::PC>();
    g_registry.emplace<ecs::SpatialKindTag>(e,ecs::SpatialKind::Character);
    Check(ecs::SpatialService::InsertEntity(g_registry,e,1,1000,1000,0),"real player membership refused");
    online[pid]=e;return e;
}
item::PersistentItem GiveSource(entt::entity player,uint32_t count=5){
    auto& state=g_registry.get<ecs::TypedItems>(player).state;
    item::PersistentItem value{item::ItemInstanceId::Create(++nextItem).value(),catalog_fixture::Leather(),state.fence.owner};
    value.count=count;value.placement=item::ItemPlacement{item::ItemStorageKind::Inventory,1,0};
    state.items.push_back(value);database[state.fence.owner.id]=state;return value;
}
ground::Handle Latest(){
    ground::Handle answer;uint32_t vid{};
    for(auto e:g_registry.view<ground::State>())if(const auto value=ground::Read({e});value&&value->vid>vid){vid=value->vid;answer={e};}
    return answer;
}
ground::State ReadState(ground::Handle h){const auto value=ground::Read(h);Check(bool(value),"expected ground controller missing");return *value;}
bool Published(ground::Handle h){const auto value=ground::Read(h);return value&&g_registry.valid(value->visual)&&g_registry.all_of<ecs::TypedLootView>(value->visual);}
ground::Handle Drop(entt::entity claimant=entt::null){
    Check(DropTypedLoot({catalog_fixture::Leather(),0,3},1,1000,1000,0,claimant),"actual public drop refused");
    const auto handle=Latest();Check(bool(handle)&&Published(handle),"drop did not publish an ECS ground controller");return handle;
}
void FinishGrant(bool success){Check(!grants.empty(),"no queued grant callback");auto done=std::move(grants.front());grants.pop_front();done(success);}
void RunWork(){
    Check(!work.empty(),"no queued SQL-planning work");auto job=std::move(work.front());work.pop_front();
    CAsyncSQL connection;auto completion=job(connection,*catalog);if(completion)completion();
}
void Apply(const item::ItemCommit& commit){
    Check(bool(item::ValidateItemCommit(*catalog,commit)),"production planner produced invalid commit");
    // Controlled SQL boundary: apply already-validated before/after rows, then
    // return complete authoritative owner snapshots as the real store does.
    for(const auto& change:commit.items){
        if(change.before){auto& old=database.at(change.before->owner.id).items;const auto found=std::ranges::find(old,change.before->id,&item::PersistentItem::id);Check(found!=old.end()&&*found==*change.before,"controlled SQL before row mismatch");old.erase(found);}
        if(!change.after.destroyed)database.at(change.after.owner.id).items.push_back(change.after);
    }
    for(const auto& fence:commit.owners){auto& row=database.at(fence.owner.id);Check(row.fence==fence,"controlled SQL owner fence mismatch");++row.fence.revision;}
}
void FinishCommit(bool success){
    Check(!commits.empty(),"no queued actual commit");auto job=std::move(commits.front());commits.pop_front();
    if(success)Apply(job.value);
    store::MultiCommitOutcome result{success?std::expected<sql::ItemWriteResult,item::ItemPersistenceError>{sql::ItemWriteResult{}}:std::unexpected(item::ItemPersistenceError::SqlFailure),{}};
    for(const auto& read:job.reads)result.states.push_back(database.at(read.owner.id));
    job.done(std::move(result));
}
void LoseMap(){
    auto& world=ecs::MapWorld::instance();const auto old=world.MapRuntime().Find(1);
    ecs::map::lifecycle::Drain(world.MapRuntime(),world.MembershipOps(),old);
    Check(world.MapRuntime().Retire(old),"real map retirement refused");
    Check(bool(PublishMap()),"replacement map failed");
}
struct Fixture {
    ecs::MapWorld world;CHARACTER_MANAGER manager;
    Fixture(){catalog=Catalog();Check(bool(PublishMap())&&bool(PublishMap(2)),"fixture map failed");}
    void Reset(){
        onPublish={};onInventory={};grants.clear();commits.clear();work.clear();
        ground::Clear();world.Activities().Clear();g_registry.clear();online.clear();database.clear();
        additions.clear();removals.clear();receipts=goldCalls=grantCalls=inventorySends=pumps=delegatedTicks=0;
        grantMode=GrantMode::Deferred;submitAccepted=commitAccepted=true;loadThrows=false;lastCurrency.reset();lastGold=0;
    }
    ~Fixture(){Reset();}
};
void SynchronousGrantCompletions(Fixture& f){
    for(bool success:{false,true}){
        f.Reset();const auto pc=Player();const auto loot=Drop();const auto vid=ReadState(loot).vid;
        grantMode=success?GrantMode::ImmediateSuccess:GrantMode::ImmediateFailure;
        Check(PickupTypedLoot(pc,vid),"public pickup was not handled");
        Check(grantCalls==1,"public pickup did not invoke real grant boundary once");
        if(success)Check(!ground::Read(loot)&&receipts==1,"synchronous successful grant did not retire exactly once");
        else {Check(ground::Read(loot)&&!ReadState(loot).pending&&Published(loot),"synchronous refusal left dangling or pending loot");grantMode=GrantMode::ImmediateSuccess;PickupTypedLoot(pc,vid);Check(!ground::Read(loot)&&grantCalls==2,"synchronous failure blocked later pickup");}
    }
}
void AsynchronousGrantAndStaleCallbacks(Fixture& f){
    f.Reset();const auto pc=Player();const auto loot=Drop();const auto vid=ReadState(loot).vid;
    PickupTypedLoot(pc,vid);Check(ReadState(loot).pending&&grantCalls==1,"accepted grant did not fence pending loot");
    PickupTypedLoot(pc,vid);Check(grantCalls==1,"pending pickup queued duplicate grant");
    auto replay=grants.front();FinishGrant(false);Check(!ReadState(loot).pending&&Published(loot),"failed write did not restore collectible loot");
    PickupTypedLoot(pc,vid);Check(ReadState(loot).pending&&grantCalls==2,"failed write could not be retried");
    replay(true);Check(ground::Read(loot)&&ReadState(loot).pending&&receipts==0,"stale completed operation retired newer pickup");
    FinishGrant(true);Check(!ground::Read(loot)&&receipts==1,"confirmed retry did not retire loot once");
    f.Reset();const auto oldPc=Player();const auto oldLoot=Drop();PickupTypedLoot(oldPc,ReadState(oldLoot).vid);
    ground::Retire(oldLoot);const auto successor=Drop();FinishGrant(true);
    Check(ground::Read(successor)&&Published(successor),"old grant callback retired successor ground identity");
    f.Reset();const auto relog=Player();const auto claimed=Drop();PickupTypedLoot(relog,ReadState(claimed).vid);
    ++g_registry.get<ecs::TypedItemLogin>(relog).token;FinishGrant(true);
    Check(!ground::Read(claimed)&&receipts==0,"late old-session receipt reached new login");
}
void GrantAdmissionAndClaims(Fixture& f){
    f.Reset();const auto claimant=Player(),stranger=Player();const auto loot=Drop(claimant);const auto vid=ReadState(loot).vid;
    PickupTypedLoot(stranger,vid);Check(grantCalls==0&&!ReadState(loot).pending,"foreign claimant lock was bypassed");
    const auto party=g_registry.create();g_registry.get<Admission>(claimant).party=party;g_registry.get<Admission>(stranger).party=party;
    PickupTypedLoot(stranger,vid);Check(grantCalls==1&&ReadState(loot).pending,"same-party pickup did not route to claimant");FinishGrant(true);Check(receipts==1&&!ground::Read(loot),"party claim pickup did not complete");
    f.Reset();const auto pc=Player();const auto available=Drop();grantMode=GrantMode::Refused;
    PickupTypedLoot(pc,ReadState(available).vid);Check(!ReadState(available).pending&&Published(available),"immediate queue refusal consumed/blocked loot");
    g_registry.get<Admission>(pc).dead=true;PickupTypedLoot(pc,ReadState(available).vid);Check(grantCalls==1,"dead player queued grant");
    g_registry.get<Admission>(pc).dead=false;g_registry.get<Admission>(pc).observer=true;PickupTypedLoot(pc,ReadState(available).vid);Check(grantCalls==1,"observer queued grant");
    Check(!PickupTypedLoot(pc,UINT32_MAX),"unknown ground VID was claimed by typed handler");
}
void ReservedPublicationAndMapLoss(Fixture& f){
    for(bool committed:{false,true}){
        f.Reset();const auto pc=Player();const auto vid=ReserveTypedLoot({catalog_fixture::Leather(),0,2},1,1000,1000,0,pc,60000);
        Check(vid!=0,"actual reservation failed");const auto handle=ground::Find(vid);
        Check(ReadState(handle).pending&&!Published(handle)&&additions.empty(),"reserved loot leaked a ground ADD");
        PickupTypedLoot(pc,vid);Check(grantCalls==0,"uncommitted reservation was collectible");
        Check(ResolveReservedTypedLoot(vid,committed)==committed,"reservation settlement result differs");
        if(committed){Check(Published(handle)&&!ReadState(handle).pending&&additions.size()==1,"committed reservation did not publish exactly once");Check(!ResolveReservedTypedLoot(vid,true)&&additions.size()==1,"reservation replay republished ground item");}
        else Check(!ground::Read(handle)&&additions.empty(),"failed reservation survived or was published");
    }
    f.Reset();Player();const auto vid=ReserveTypedLoot({catalog_fixture::Leather(),0,2},1,1000,1000,0,entt::null,60000);const auto handle=ground::Find(vid);const auto source=ReadState(handle).source;
    LoseMap();Check(ecs::MapWorld::instance().MapRuntime().Find(1)!=source,"map fixture reused old generation");
    Check(!ResolveReservedTypedLoot(vid,true)&&!ground::Read(handle)&&additions.empty(),"late reservation published into replacement map");
}
void OwnedDropAndPickupFailures(Fixture& f){
    for(bool success:{false,true}){
        f.Reset();const auto source=Player();const auto item=GiveSource(source);
        RequestTypedItemDrop(source,item.id.Value(),0);const auto handle=Latest();
        Check(handle&&!Published(handle)&&ReadState(handle).pending&&commits.size()==1,"owned drop was not reserved until write completion");
        Check(commits.front().value.ground&&commits.front().value.ground->create,"owned drop omitted durable ground creation");
        FinishCommit(success);Check(!g_registry.all_of<ecs::TypedItemBusy>(source),"drop write left player locked");
        if(!success){Check(!ground::Read(handle)&&database.at(ecs::PlayerRuntime::GetPlayerID(source)).items.front().placement->kind==item::ItemStorageKind::Inventory,"failed drop lost source or leaked world loot");continue;}
        Check(Published(handle)&&!ReadState(handle).pending,"confirmed owned drop stayed hidden");
        const auto receiver=Player();PickupTypedLoot(receiver,ReadState(handle).vid);Check(work.size()==1&&ReadState(handle).pending,"owned pickup did not queue fenced planning");RunWork();
        Check(commits.size()==1&&commits.front().value.ground&&!commits.front().value.ground->create,"pickup omitted durable ground removal");
        FinishCommit(false);Check(Published(handle)&&!ReadState(handle).pending&&!g_registry.all_of<ecs::TypedItemBusy>(receiver),"failed pickup lost item or retained lock");
        PickupTypedLoot(receiver,ReadState(handle).vid);RunWork();FinishCommit(true);
        Check(!ground::Read(handle)&&database.at(ecs::PlayerRuntime::GetPlayerID(receiver)).items.size()==1,"owned retry failed to transfer concrete item");
    }
    f.Reset();const auto pc=Player();const auto item=GiveSource(pc);commitAccepted=false;RequestTypedItemDrop(pc,item.id.Value(),0);
    Check(!Latest()&&!g_registry.all_of<ecs::TypedItemBusy>(pc)&&database.at(ecs::PlayerRuntime::GetPlayerID(pc)).items.size()==1,"drop queue rejection leaked loot/lock or changed SQL state");
}
void OwnedMapLossLateCommit(Fixture& f){
    f.Reset();const auto pc=Player();const auto pid=ecs::PlayerRuntime::GetPlayerID(pc);const auto item=GiveSource(pc);RequestTypedItemDrop(pc,item.id.Value(),0);const auto handle=Latest();const auto source=ReadState(handle).source;
    LoseMap();FinishCommit(true);
    Check(additions.empty()&&ground::Read(handle)&&ReadState(handle).source==source&&work.size()==1,"map-lost successful drop forgot durable cleanup or published on successor");
    RunWork();Check(commits.size()==1&&commits.front().value.ground&&!commits.front().value.ground->create,"map-loss cleanup did not prepare real escrow expiry");FinishCommit(true);
    Check(!ground::Read(handle)&&database.at(pid).items.empty(),"late successful map-loss write leaked persisted escrow item");
}
void OwnedCompletionIsolation(Fixture& f){
    // Reentrant inventory output can start newer owner work before the old
    // completion returns. A duplicated old callback must do nothing at all.
    f.Reset();const auto pc=Player();const auto sourceItem=GiveSource(pc);
    RequestTypedItemDrop(pc,sourceItem.id.Value(),0);const auto handle=Latest();
    auto oldDrop=commits.front().done;
    onInventory=[&](entt::entity actor){onInventory={};g_registry.emplace_or_replace<ecs::TypedItemBusy>(actor);++g_registry.get<ecs::TypedItems>(actor).state.fence.revision;};
    FinishCommit(true);Check(g_registry.all_of<ecs::TypedItemBusy>(pc)&&Published(handle),"reentrant inventory work did not retain its busy flag");
    const auto revision=g_registry.get<ecs::TypedItems>(pc).state.fence.revision;
    const auto sends=inventorySends,oldPumps=pumps;const auto state=database.at(ecs::PlayerRuntime::GetPlayerID(pc));
    oldDrop({sql::ItemWriteResult{}, {state}});oldDrop({std::unexpected(item::ItemPersistenceError::SqlFailure), {state}});
    Check(g_registry.all_of<ecs::TypedItemBusy>(pc)&&g_registry.get<ecs::TypedItems>(pc).state.fence.revision==revision&&inventorySends==sends&&pumps==oldPumps&&Published(handle),"duplicate old drop completion released or refreshed a newer owner operation");

    f.Reset();const auto owner=Player();const auto ownedItem=GiveSource(owner);RequestTypedItemDrop(owner,ownedItem.id.Value(),0);const auto owned=Latest();FinishCommit(true);
    const auto picker=Player();PickupTypedLoot(picker,ReadState(owned).vid);RunWork();auto oldPickup=commits.front().done;FinishCommit(false);
    std::vector<std::expected<sql::LoadedItemOwner,item::ItemPersistenceError>> oldStates;
    oldStates.push_back(database.at(ecs::PlayerRuntime::GetPlayerID(owner)));oldStates.push_back(database.at(ecs::PlayerRuntime::GetPlayerID(picker)));
    PickupTypedLoot(picker,ReadState(owned).vid);Check(ReadState(owned).pending&&g_registry.all_of<ecs::TypedItemBusy>(owner)&&g_registry.all_of<ecs::TypedItemBusy>(picker),"owned retry did not acquire its own operation locks");
    const auto before=inventorySends;oldPickup({std::unexpected(item::ItemPersistenceError::SqlFailure),std::move(oldStates)});
    Check(ReadState(owned).pending&&g_registry.all_of<ecs::TypedItemBusy>(owner)&&g_registry.all_of<ecs::TypedItemBusy>(picker)&&inventorySends==before,"duplicate old pickup completion released newer operation locks");
    RunWork();FinishCommit(true);Check(!ground::Read(owned),"new owned pickup did not finish after stale callback");
}
void ConstructorTransferSurvivesFallback(Fixture& f){
    for(bool afterPlacement:{false,true}){
        f.Reset();Player();
        struct Transfer {
            entt::entity moved{entt::null};
            void Run(entt::registry& reg,entt::entity entity){
                if(moved!=entt::null||!reg.all_of<ecs::SpatialKindTag>(entity)||reg.get<ecs::SpatialKindTag>(entity).kind!=ecs::SpatialKind::TypedLoot)return;
                moved=entity;auto& members=ecs::MapWorld::instance().MembershipOps();
                if(const auto old=members.OwnerOf(entity))members.Remove(old,entity);
                reg.get<ecs::MapIndex>(entity).value=2;reg.get<ecs::Position>(entity)={13800,1000,0};
                Check(members.Insert(members.At(2,13800,1000),entity),"constructor callback could not transfer actual ground visual");
            }
        } transfer;
        entt::scoped_connection connection=afterPlacement?
            g_registry.on_construct<ground::VisualLink>().connect<&Transfer::Run>(transfer):
            g_registry.on_construct<ecs::SpatialEntity>().connect<&Transfer::Run>(transfer);
        Check(!DropTypedLoot({catalog_fixture::Leather(),0,1},1,1000,1000,0,entt::null),"transferred construction was reported as original-map drop success");
        Check(transfer.moved!=entt::null&&g_registry.valid(transfer.moved)&&g_registry.get<ecs::MapIndex>(transfer.moved).value==2&&
            ecs::MapWorld::instance().MapRuntime().ReadSector(ecs::SpatialService::Owner(g_registry,transfer.moved)).map==ecs::MapWorld::instance().MapRuntime().Find(2),
            "actual CreateLoot fallback destroyed a constructor-adopted visual");
        Check(!Latest()&&additions.empty(),"transferred constructor retained old controller or published old-map ADD");
    }
}
void PersistenceAndOutputExceptions(Fixture& f){
    f.Reset();const auto owner=Player();const auto sourceItem=GiveSource(owner);
    RequestTypedItemDrop(owner,sourceItem.id.Value(),0);const auto handle=Latest();FinishCommit(true);
    const auto picker=Player();PickupTypedLoot(picker,ReadState(handle).vid);loadThrows=true;
    bool escaped{};try{RunWork();}catch(const std::runtime_error&){escaped=true;}
    Check(!escaped&&!ReadState(handle).pending&&Published(handle)&&!g_registry.all_of<ecs::TypedItemBusy>(owner)&&!g_registry.all_of<ecs::TypedItemBusy>(picker),
        "SQL planning exception escaped its worker or permanently stranded owned pending/locks");
    PickupTypedLoot(picker,ReadState(handle).vid);RunWork();FinishCommit(true);
    Check(!ground::Read(handle),"owned pickup could not retry after SQL planning exception");

    for(bool confirmed:{false,true}){
        f.Reset();const auto source=Player();const auto original=GiveSource(source);
        RequestTypedItemDrop(source,original.id.Value(),0);const auto owned=Latest();FinishCommit(true);
        const auto receiver=Player();PickupTypedLoot(receiver,ReadState(owned).vid);RunWork();
        onInventory=[](entt::entity){throw std::runtime_error("injected inventory output exception");};
        try{FinishCommit(confirmed);}catch(const std::runtime_error&){}
        onInventory={};
        Check(!g_registry.all_of<ecs::TypedItemBusy>(source)&&!g_registry.all_of<ecs::TypedItemBusy>(receiver),"completion output exception retained owner operation locks");
        if(confirmed)Check(!ground::Read(owned)&&database.at(ecs::PlayerRuntime::GetPlayerID(receiver)).items.size()==1,
            "confirmed pickup output exception left collectible duplicate ground item");
        else{
            Check(ground::Read(owned)&&!ReadState(owned).pending&&Published(owned),"failed pickup output exception stranded or discarded durable loot");
            PickupTypedLoot(receiver,ReadState(owned).vid);RunWork();FinishCommit(true);
            Check(!ground::Read(owned),"failed pickup output exception blocked its next attempt");
        }
    }
    f.Reset();const auto pc=Player();const auto pid=ecs::PlayerRuntime::GetPlayerID(pc);const auto item=GiveSource(pc);
    RequestTypedItemDrop(pc,item.id.Value(),0);const auto dropped=Latest();
    onInventory=[](entt::entity){throw std::runtime_error("injected confirmed-drop output exception");};
    try{FinishCommit(true);}catch(const std::runtime_error&){}
    onInventory={};
    Check(!g_registry.all_of<ecs::TypedItemBusy>(pc),"confirmed drop output exception retained owner lock");
    const auto state=ground::Read(dropped);
    if(state)Check(!state->pending&&(Published(dropped)||state->task||!work.empty()||!commits.empty()),
        "confirmed drop output exception stranded pending/invisible unscheduled escrow");
    else Check(database.at(pid).items.empty()||!work.empty()||!commits.empty(),"confirmed drop output exception forgot durable escrow cleanup");
}
void CurrencyReservationAndPickup(Fixture& f){
    f.Reset();const auto pc=Player();const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    item::CurrencyDropIntent intent;intent.operation[0]=42;intent.core="ground-integration";intent.run=1;intent.owner=ecs::PlayerRuntime::GetPlayerID(pc);intent.amount=5'000'000'123ULL;
    intent.createdAtMs=intent.nowAtMs=now;intent.expiresAtMs=now+300000;intent.map=1;intent.x=intent.y=1000;intent.create=true;
    Check(ReserveTypedCurrencyDrop(intent)&&ReserveTypedCurrencyDrop(intent),"valid currency intent reservation/idempotence failed");
    const auto handle=Latest();Check(!Published(handle)&&ReadState(handle).pending,"currency published before successful wallet debit");
    PublishTypedCurrencyDrop(intent);PublishTypedCurrencyDrop(intent);Check(Published(handle)&&additions.size()==1,"currency publish replay duplicated ground ADD");
    const auto& view=g_registry.get<ecs::TypedLootView>(ReadState(handle).visual);const auto decoded=item::DecodeTypedGround(view.insert);
    Check(decoded&&decoded->goldAmount==intent.amount,"ground gold lost its 64-bit amount on actual encoder path");
    PickupTypedLoot(pc,ReadState(handle).vid);Check(goldCalls==1&&grantCalls==0&&lastGold==intent.amount&&lastCurrency&&lastCurrency->operation==intent.operation,"currency pickup bypassed authoritative gold-credit seam");
    FinishGrant(false);Check(!ReadState(handle).pending&&Published(handle),"failed gold credit consumed reserved currency");PickupTypedLoot(pc,ReadState(handle).vid);FinishGrant(true);
    Check(!ground::Read(handle)&&receipts==0,"confirmed gold credit left loot or sent an item receipt");
    intent.operation[0]=43;Check(ReserveTypedCurrencyDrop(intent),"second currency reservation failed");CancelTypedCurrencyDrop(intent);Check(!ground::FindCurrency(intent.operation),"cancelled wallet debit retained currency controller");
    intent.operation[0]=44;intent.expiresAtMs=now-1;Check(!ReserveTypedCurrencyDrop(intent),"expired/malformed currency intent reserved loot");
}
}

namespace ecs {MapWorld::MapWorld()=default;MapWorld::~MapWorld()=default;}
CHARACTER_MANAGER::CHARACTER_MANAGER()=default;
CHARACTER_MANAGER::~CHARACTER_MANAGER()=default;
entt::entity CHARACTER_MANAGER::FindEntityByPID(uint32_t pid){const auto found=online.find(pid);return found!=online.end()&&g_registry.valid(found->second)?found->second:entt::entity(entt::null);}
namespace quest {PC::PC():m_RunningQuestState(nullptr){} PC::~PC()=default;}
void intrusive_ptr_add_ref(EVENT*){throw std::runtime_error("unexpected legacy event in ground fixture");}
void intrusive_ptr_release(EVENT*){std::abort();}
namespace ecs::PlayerRuntime {
bool IsPC(entt::entity e){return g_registry.valid(e)&&g_registry.all_of<ecs::TagPC>(e);}
uint32_t GetPlayerID(entt::entity e){Live(e);return g_registry.get<ecs::PlayerID>(e).pid;}
int32_t GetMapIndex(entt::entity e){Live(e);return g_registry.get<ecs::MapIndex>(e).value;}
int32_t GetX(entt::entity e){Live(e);return g_registry.get<ecs::Position>(e).x;}
int32_t GetY(entt::entity e){Live(e);return g_registry.get<ecs::Position>(e).y;}
int32_t GetZ(entt::entity e){Live(e);return g_registry.get<ecs::Position>(e).z;}
std::string_view GetName(entt::entity e){Live(e);return g_registry.get<ecs::PlayerName>(e).value;}
bool IsObserverMode(entt::entity e){Live(e);return g_registry.get<Admission>(e).observer;}
}
namespace CombatSystem {bool IsDead(entt::entity e){Live(e);return g_registry.get<Admission>(e).dead;}}
namespace PlayerItemActions {bool CanHandleItems(entt::entity e,bool,bool){Live(e);return g_registry.get<Admission>(e).items;}}
namespace ecs::SocialSystem {entt::entity GetParty(entt::entity e){Live(e);return g_registry.get<Admission>(e).party;}}
bool CBattleArena::IsBattleArenaMap(int){return false;}
namespace ecs::VisibilitySystem {
bool IsRemoving(const entt::registry&,entt::entity){return false;}
void Refresh(entt::registry& reg,entt::entity e){
    if(!reg.valid(e))return;
    if(const auto* view=reg.try_get<ecs::TypedLootView>(e)){const auto decoded=item::DecodeTypedGround(view->insert);Check(decoded&&decoded->vid==view->vid,"actual publication encoded invalid ground wire");additions.push_back(view->vid);}
    if(onPublish){auto callback=onPublish;callback(e);}
}
void Remove(entt::registry& reg,entt::entity e){if(const auto* view=reg.valid(e)?reg.try_get<ecs::TypedLootView>(e):nullptr)removals.push_back(view->vid);}
}
namespace ecs::ViewSystem {void PacketView(entt::entity,const void*,int,entt::entity){}}
void ecs::ChatSystem::Send(entt::entity,uint8_t,const char*,...){}
void ecs::ChatSystem::SendNew(entt::entity receiver,uint8_t,uint32_t,const char*,...){Live(receiver);++receipts;}
void SendTypedInventory(entt::entity e){Live(e);++inventorySends;if(onInventory){auto callback=onInventory;callback(e);}}
void PumpTypedItemGrants(entt::entity e){Live(e);++pumps;}
void NotifyRemoteTypedItemOwner(const sql::LoadedItemOwner&){}
std::expected<void,TypedGrantRefusal> RequestTypedItemGrant(entt::entity e,const item::ItemGrant&,std::function<void(bool)> done){
    Live(e);++grantCalls;if(grantMode==GrantMode::Refused)return std::unexpected(refusal);
    if(grantMode==GrantMode::ImmediateSuccess||grantMode==GrantMode::ImmediateFailure)done(grantMode==GrantMode::ImmediateSuccess);else grants.push_back(std::move(done));return {};
}
std::expected<void,TypedGrantRefusal> RequestTypedGoldCredit(entt::entity e,uint64_t amount,std::optional<item::CurrencyDropIntent> intent,std::function<void(bool)> done){
    Live(e);++goldCalls;lastGold=amount;lastCurrency=std::move(intent);grants.push_back(std::move(done));return {};
}
namespace auriga::item::runtime {
std::shared_ptr<const ItemCatalog> CurrentCatalog() noexcept{return catalog;}
ItemStore& ItemStore::Instance(){static ItemStore instance;return instance;}
ItemStore::~ItemStore()=default;
std::optional<ItemGroundChange> ItemStore::GroundRun()const{return ItemGroundChange{"ground-integration",1,1,0,false};}
bool ItemStore::Submit(Work job,std::chrono::milliseconds){if(!submitAccepted)return false;work.push_back(std::move(job));return true;}
std::vector<ItemInstanceId> PeekInstanceIds(size_t count){std::vector<ItemInstanceId> out;for(size_t n=0;n<count;++n)out.push_back(ItemInstanceId::Create(nextItem+n+1).value());return out;}
void SpendInstanceIds(size_t used){nextItem+=used;}
bool RequestCommitMany(std::vector<OwnerRead> reads,ItemCommit value,std::function<void(MultiCommitOutcome)> done){if(!commitAccepted)return false;commits.push_back({std::move(reads),std::move(value),std::move(done)});return true;}
bool RequestCommit(ItemOwner owner,uint64_t session,ItemCommit value,std::function<void(CommitOutcome)> done){
    return RequestCommitMany({{owner,session}},std::move(value),[done=std::move(done)](MultiCommitOutcome result)mutable{Check(result.states.size()==1,"single owner completion shape changed");done({std::move(result.write),std::move(result.states.front())});});
}
}
namespace auriga::item::persistence {
std::expected<LoadedItemOwner,ItemPersistenceError> LoadCurrentItemOwner(CAsyncSQL&,const ItemCatalog&,ItemOwner owner){if(std::exchange(loadThrows,false))throw std::runtime_error("injected worker owner-load exception");const auto found=database.find(owner.id);return found!=database.end()?std::expected<LoadedItemOwner,ItemPersistenceError>{found->second}:std::unexpected(ItemPersistenceError::MissingOwner);}
std::expected<LoadedItemOwner,ItemPersistenceError> LoadItemOwner(CAsyncSQL& connection,const ItemCatalog& c,ItemOwner owner,uint64_t session){auto loaded=LoadCurrentItemOwner(connection,c,owner);if(loaded&&loaded->fence.sessionGeneration!=session)return std::unexpected(ItemPersistenceError::InvalidFence);return loaded;}
}
#define GROUND_TICK_STUB(name) void name(){++delegatedTicks;}
GROUND_TICK_STUB(TickTypedMoney) GROUND_TICK_STUB(TickTypedPrivateShops) GROUND_TICK_STUB(TickTypedDungeonCleanup)
GROUND_TICK_STUB(TickTypedGathering) GROUND_TICK_STUB(TickTypedCompanions) GROUND_TICK_STUB(TickTypedCostumes)
GROUND_TICK_STUB(TickTypedSouls) GROUND_TICK_STUB(TickTypedItemRefreshes) GROUND_TICK_STUB(TickTypedRecovery)
GROUND_TICK_STUB(TickTypedAccessoryClocks) GROUND_TICK_STUB(TickTypedEquipment) GROUND_TICK_STUB(TickTypedShops)
GROUND_TICK_STUB(TickTypedTrades) GROUND_TICK_STUB(TickTypedCrafting) GROUND_TICK_STUB(TickTypedItemMissions)
GROUND_TICK_STUB(TickTypedMissionRuntime) GROUND_TICK_STUB(TickTypedContainerOpening) GROUND_TICK_STUB(TickTypedTokenRedemption)
GROUND_TICK_STUB(TickTypedSocketMaintenance) GROUND_TICK_STUB(TickTypedAttributes)
#undef GROUND_TICK_STUB
std::shared_ptr<spdlog::logger> logging::GetLogger(){static auto value=std::make_shared<spdlog::logger>("ground-integration");return value;}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(){return logging::GetLogger();}
int main(){try{
    Fixture fixture;const auto run=[&](const char* name,auto fn){std::cerr<<"[ground-integration] "<<name<<'\n';fn(fixture);};
    run("SynchronousGrantCompletions",SynchronousGrantCompletions);run("AsynchronousGrantAndStaleCallbacks",AsynchronousGrantAndStaleCallbacks);
    run("GrantAdmissionAndClaims",GrantAdmissionAndClaims);run("ReservedPublicationAndMapLoss",ReservedPublicationAndMapLoss);
    run("OwnedDropAndPickupFailures",OwnedDropAndPickupFailures);run("OwnedMapLossLateCommit",OwnedMapLossLateCommit);run("OwnedCompletionIsolation",OwnedCompletionIsolation);
    run("ConstructorTransferSurvivesFallback",ConstructorTransferSurvivesFallback);run("PersistenceAndOutputExceptions",PersistenceAndOutputExceptions);run("CurrencyReservationAndPickup",CurrencyReservationAndPickup);
    fixture.Reset();Check(!Latest(),"integration fixture leaked ground controller");
    std::cout<<"Ground loot integration: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Ground loot integration failure: "<<error.what()<<'\n';return 1;}}
