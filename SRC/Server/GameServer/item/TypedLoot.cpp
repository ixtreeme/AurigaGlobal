#include "../mission/TypedMissionRuntime.hpp"
#include "TypedSoulClock.hpp"
#include "TypedCostumes.hpp"
#include "stdafx.h"
#include "TypedLoot.hpp"
#include "TypedMoney.hpp"
#include "TypedPrivateShops.hpp"
#include "TypedDungeonItems.hpp"
#include "TypedGathering.hpp"
#include "TypedCompanions.hpp"
#include "TypedShop.hpp"
#include "TypedTrade.hpp"
#include "TypedCraft.hpp"
#include "TypedItemMissions.hpp"
#include "TypedContainerOpening.hpp"
#include "TypedTokenRedemption.hpp"
#include "TypedSocketMaintenance.hpp"
#include "TypedAttributes.hpp"
#include "TypedEquipment.hpp"
#include "TypedAccessoryClock.hpp"
#include "TypedRecovery.hpp"
#include "ItemCatalogRuntime.hpp"
#include "TypedItemOps.hpp"
#include "TypedDrops.hpp"
#include "ItemStore.hpp"
#include "TypedInventorySync.hpp"
#include "../ecs/ResourceAdmission.hpp"
#include "../ecs/systems/PlayerItemActions.hpp"
#include "../ecs/components/quest_components.hpp"
#include "../quest/questpc.h"
#include <item/OwnedGround.hpp>
#include <random>
#include <set>
#include <memory>
#include <exception>
#include <utility>
#include "../core/packet.h"
#include "../ecs/Registry.hpp"
#include "../ecs/SpatialHelpers.hpp"
#include "../ecs/components/spatial_components.hpp"
#include "../ecs/components/transform_components.hpp"
#include "../ecs/services/SpatialService.hpp"
#include "../ecs/systems/VisibilitySystem.hpp"
#include "../ecs/services/GroundLootService.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/ViewSystem.hpp"
#include "../entity/char_manager.h"
#include "../world/BattleArena.h"

#include <Core/Logging.hpp>
#include <item/ItemCatalog.hpp>
#include <item/TypedGround.hpp>
#include <item/TypedPickupReceipt.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
namespace items = auriga::item;

namespace ground = ecs::ground_loot;
void ExpireOwned(ground::Handle handle);

std::uint32_t AllocateGroundVid()
{
	static std::uint32_t last = 0;
	if (last == UINT32_MAX)
		return 0;
	return ++last;
}

std::int64_t NowMs()
{
	using namespace std::chrono;
	return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// Refusals at most once in 3 s per character: the client's auto-pickup asks
// four times a second.
bool MayTell(std::uint32_t pid)
{
	static std::unordered_map<std::uint32_t, std::int64_t> last;
	const auto now = NowMs();
	auto& at = last[pid];
	if (at && now - at < 3'000)
		return false;
	at = now;
	return true;
}

void Tell(entt::entity character, const char* text)
{
	if (MayTell(ecs::PlayerRuntime::GetPlayerID(character)))
		ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "%s", text);
}

void ClearClaim(ground::Handle handle)
{
    const auto entry=ground::Read(handle);if(!entry||!ground::Placed(handle))return;
    auto* view=g_registry.try_get<ecs::TypedLootView>(entry->visual);
    if(!view||view->claimName.empty())return;
    view->claimName.clear();
    TPacketGCItemOwnership packet{};
    packet.bHeader=HEADER_GC_ITEM_OWNERSHIP;packet.dwVID=entry->vid;
    ecs::ViewSystem::PacketView(entry->visual,&packet,sizeof(packet));
}
void SetupGroundLoot() {
    static const bool configured=[] {
        ground::Configure({NowMs,ClearClaim,ExpireOwned});return true;
    }();
    (void)configured;
}

// Keep the established pickup distance for typed loot.
bool InReach(entt::entity loot, entt::entity character)
{
	const auto* where = g_registry.try_get<ecs::Position>(loot);
	const auto* map = g_registry.try_get<ecs::MapIndex>(loot);
	if (!where || !map || map->value != ecs::PlayerRuntime::GetMapIndex(character))
		return false;
	const std::int64_t dx = std::abs(std::int64_t(where->x) - ecs::PlayerRuntime::GetX(character));
	const std::int64_t dy = std::abs(std::int64_t(where->y) - ecs::PlayerRuntime::GetY(character));
	return std::max(dx, dy) + std::min(dx, dy) / 2 <= 2400;
}
} // namespace

namespace {
void DiscardUnlinked(entt::entity visual,ecs::map::MapHandle source,int32_t mapIndex) {
    if(!g_registry.valid(visual)||g_registry.all_of<ground::VisualLink>(visual))return;
    const auto atSource=[&] {
        auto* world=ecs::MapWorld::instance_ptr();if(!world||!g_registry.valid(visual))return false;
        const auto actual=world->MapRuntime().ReadSector(ecs::SpatialService::Owner(g_registry,visual)).map;
        const auto* index=g_registry.try_get<ecs::MapIndex>(visual);
        return (!actual||actual==source)&&(!index||index->value==mapIndex);
    };
    if(!atSource())return;
    ecs::SpatialService::RemoveEntity(g_registry,visual);
    if(g_registry.valid(visual)&&!g_registry.all_of<ground::VisualLink>(visual)&&!ecs::SpatialService::Owner(g_registry,visual)&&atSource())g_registry.destroy(visual);
}
bool PublishGround(ground::Handle handle) {
    auto entry=ground::Read(handle);
    if(!entry||!ground::Placed(handle))return false;
    if(!g_registry.all_of<ecs::TypedLootView>(entry->visual)) {
        const ecs::TypedLootView view{entry->vid,entry->reservedView,entry->reservedClaimName};
        g_registry.storage<ecs::TypedLootView>().push(entry->visual,&view);
        if(!ground::Placed(handle))return false;
    }
    ecs::VisibilitySystem::Refresh(g_registry,entry->visual);
    entry=ground::Read(handle);if(!entry||!ground::Placed(handle))return false;
    const auto revision=entry->revision;entry->reservedView.clear();entry->reservedClaimName.clear();
    return ground::Write(handle,revision,std::move(*entry));
}
}
static std::uint32_t CreateLoot(const items::ItemGrant& grant,std::int32_t mapIndex,std::int32_t x,std::int32_t y,
    std::int32_t z,entt::entity claimant,bool publish,std::uint64_t claimMs=items::GroundClaimMs)
{
    SetupGroundLoot();
    const auto catalog=items::runtime::CurrentCatalog();
    const auto* item=catalog?catalog->Find(grant.key):nullptr;
    auto* world=ecs::MapWorld::instance_ptr();
    const auto source=world?world->MapRuntime().Find(mapIndex):ecs::map::MapHandle{};
    if(!item||!grant.count||mapIndex<=0||!source||!claimMs||claimMs>items::GroundLifetimeMs)return 0;
    const auto vid=AllocateGroundVid();if(!vid)return 0;
    const auto* appearance=item->base.appearanceProfile?catalog->FindAppearance(*item->base.appearanceProfile):nullptr;
    auto insert=items::EncodeTypedGround({vid,x,y,z,grant.key,grant.refinementLevel,grant.count,item->base.contentCode,
        catalog->CurrencyMode(grant.key)==items::CurrencyTokenMode::GroundGold?grant.currencyAmount.value_or(grant.count):0,
        item->base.nameKey,appearance?appearance->modelAsset:""});
    if(!insert) {
        LOG_ERROR("TypedLoot: {} cannot be shown on the ground (error {})",item->base.contentCode,static_cast<int>(insert.error()));
        return 0;
    }
    const bool claimed=claimant!=entt::null&&g_registry.valid(claimant)&&ecs::PlayerRuntime::IsPC(claimant)&&
        !CBattleArena::IsBattleArenaMap(mapIndex);
    const auto claimPid=claimed?ecs::PlayerRuntime::GetPlayerID(claimant):0u;
    const std::string claimName=claimed?std::string(ecs::PlayerRuntime::GetName(claimant)):std::string{};
    const auto now=NowMs();
    const items::GroundLoot loot{grant,claimPid,now+static_cast<int64_t>(claimMs),now+items::GroundLifetimeMs};
    const auto visual=g_registry.create();ground::Handle handle;
    try {
        const ecs::SpatialKindTag kind{ecs::SpatialKind::TypedLoot};
        g_registry.storage<ecs::SpatialKindTag>().push(visual,&kind);
        if(!g_registry.valid(visual)||!ecs::SpatialService::InsertEntity(g_registry,visual,static_cast<uint32_t>(mapIndex),x,y,z)) {
            DiscardUnlinked(visual,source,mapIndex);return 0;
        }
        ground::State entry{visual,loot};entry.vid=vid;entry.source=source;entry.mapIndex=mapIndex;
        entry.pending=!publish;entry.reservedView=std::move(*insert);entry.reservedClaimName=claimName;
        handle=ground::Create(std::move(entry));
        if(!handle) {DiscardUnlinked(visual,source,mapIndex);return 0;}
        if(publish&&!PublishGround(handle)) {ground::Retire(handle);return 0;}
        LOG_INFO("TypedLoot: {} x{} (+{}) on map {} at {},{} vid {} claim {}",item->base.contentCode,grant.count,
            grant.refinementLevel,mapIndex,x,y,vid,claimPid);
        return ground::Read(handle)?vid:0;
    } catch(...) {
        if(handle)ground::Retire(handle);
        else DiscardUnlinked(visual,source,mapIndex);
        throw;
    }
}

bool DropTypedLoot(const items::ItemGrant& grant,std::int32_t map,std::int32_t x,std::int32_t y,std::int32_t z,entt::entity claimant,std::uint64_t claimMs)
{ return CreateLoot(grant,map,x,y,z,claimant,true,claimMs)!=0; }

std::uint32_t ReserveTypedLoot(const items::ItemGrant& grant,std::int32_t map,std::int32_t x,std::int32_t y,
    std::int32_t z,entt::entity claimant,std::uint64_t claimMs)
{
    const auto vid=CreateLoot(grant,map,x,y,z,claimant,false,claimMs);
    const auto handle=ground::Find(vid);auto entry=ground::Read(handle);if(!entry)return 0;
    const auto revision=entry->revision;entry->reservedClaimMs=claimMs;
    if(!ground::Write(handle,revision,std::move(*entry))) {ground::Retire(handle);return 0;}
    return vid;
}

bool ResolveReservedTypedLoot(std::uint32_t vid,bool committed)
{
    SetupGroundLoot();
    const auto handle=ground::Find(vid);auto entry=ground::Read(handle);
    if(!entry||!entry->reservedClaimMs||!entry->pending)return false;
    if(!committed||!ground::Placed(handle)) {ground::Retire(handle);return false;}
    const auto operation=entry->operation;const auto revision=entry->revision;const auto now=NowMs();
    entry->loot.claimEndsMs=now+entry->reservedClaimMs;entry->loot.expiresMs=now+items::GroundLifetimeMs;
    entry->reservedClaimMs=0;
    if(!ground::Write(handle,revision,std::move(*entry))||!PublishGround(handle)||!ground::Complete(handle,operation)) {
        ground::Retire(handle);return false;
    }
    return true;
}

namespace
{
void ExpireOwned(ground::Handle handle);
bool PickupOwned(entt::entity character,ground::Handle handle);
bool GroundAdmission(entt::entity character);
}

namespace {
void SendTypedPickupReceipt(entt::entity receiver, const items::ItemGrant& grant)
{
    const auto catalog=items::runtime::CurrentCatalog();
    if(!g_registry.valid(receiver)||!catalog)return;
    const auto* entry=catalog->Find(grant.key);
    if(!entry||catalog->CurrencyMode(grant.key)==items::CurrencyTokenMode::GroundGold)return;
    if(const auto text=items::TypedPickupReceipt(grant,entry->base.nameKey))
        ecs::ChatSystem::SendNew(receiver,CHAT_TYPE_INFO_ITEM,102,"%s",text->c_str());
}
}
bool PickupTypedLoot(entt::entity character,std::uint32_t vid)
{
    SetupGroundLoot();
    const auto handle=ground::Find(vid);auto entry=ground::Read(handle);if(!entry)return false;
    if(!ecs::PlayerRuntime::IsPC(character)||CombatSystem::IsDead(character)||ecs::PlayerRuntime::IsObserverMode(character))return true;
    if(entry->pending)return true;
    if(entry->ownedId)return PickupOwned(character,handle);
    const auto now=NowMs();
    if(!ground::Placed(handle)||items::GroundLootExpired(entry->loot,now)) {ground::Retire(handle);return true;}
    if(!InReach(entry->visual,character))return true;
    const auto picker=ecs::PlayerRuntime::GetPlayerID(character);
    entt::entity claimant=entt::null;bool claimantInParty=false;
    if(items::GroundClaimActive(entry->loot,now)&&entry->loot.claimPid!=picker) {
        claimant=CHARACTER_MANAGER::instance().FindEntityByPID(entry->loot.claimPid);
        const auto party=ecs::SocialSystem::GetParty(character);
        claimantInParty=claimant!=entt::null&&ecs::PlayerRuntime::IsPC(claimant)&&party!=entt::null&&ecs::SocialSystem::GetParty(claimant)==party;
    }
    const auto decision=items::DecideGroundPickup(entry->loot,now,picker,claimantInParty);
    if(decision==items::GroundPickup::Refused) {Tell(character,"Ez a zsákmány még nem a tiéd.");return true;}
    const auto receiver=decision==items::GroundPickup::Claimant?claimant:character;
    const auto* receiverLogin=g_registry.try_get<ecs::TypedItemLogin>(receiver);
    const auto receiptToken=receiverLogin?receiverLogin->token:0;
    const auto receiptGrant=entry->loot.grant;const auto currency=entry->currency;
    const auto catalog=items::runtime::CurrentCatalog();
    const bool money=catalog&&catalog->CurrencyMode(receiptGrant.key)==items::CurrencyTokenMode::GroundGold;
    if(money&&!GroundAdmission(character))return true;
    if(!ground::Placed(handle))return true;
    // Mark pending before entering a leaf that is permitted to complete inline.
    const auto operation=ground::Begin(handle);if(!operation)return true;
    const auto done=[handle,operation=*operation,receiver,receiptToken,receiptGrant](bool written) {
        if(!ground::OperationCurrent(handle,operation))return;
        if(written) {
            const auto* login=g_registry.valid(receiver)?g_registry.try_get<ecs::TypedItemLogin>(receiver):nullptr;
            if(login&&login->token==receiptToken)SendTypedPickupReceipt(receiver,receiptGrant);
            if(ground::OperationCurrent(handle,operation))ground::Retire(handle);
        } else ground::Complete(handle,operation);
    };
    std::expected<void,TypedGrantRefusal> sent;
    try {
        sent=money?RequestTypedGoldCredit(receiver,receiptGrant.currencyAmount.value_or(receiptGrant.count),currency,done):
            RequestTypedItemGrant(receiver,receiptGrant,done);
    } catch(...) {ground::Complete(handle,*operation);throw;}
    if(sent)return true;
    ground::Complete(handle,*operation);
    switch(sent.error()) {
    case TypedGrantRefusal::Busy:break;
    case TypedGrantRefusal::NoRoom:Tell(character,money?"Elérted a Yang-egyenleg felső határát.":"Nincs elég hely az inventoryban.");break;
    case TypedGrantRefusal::NotEnabled:Tell(character,"Az új tárgyrendszer ennél a karakternél nincs bekapcsolva.");break;
    case TypedGrantRefusal::Invalid:case TypedGrantRefusal::NoIds:
        LOG_ERROR("TypedLoot: vid {} cannot be picked up by pid {} (refusal {})",vid,picker,static_cast<int>(sent.error()));
        Tell(character,"Ez a zsákmány most nem vehető fel.");break;
    }
    return true;
}

void CollectNearbyPetLoot(entt::entity owner,entt::entity pet)
{
    SetupGroundLoot();
    if(!g_registry.valid(pet)||!GroundAdmission(owner))return;
    const auto pid=ecs::PlayerRuntime::GetPlayerID(owner);const auto now=NowMs();uint32_t candidate=0;
    ecs::SpatialService::ForEachAround(g_registry,pet,500,[&](entt::entity entity) {
        const auto* view=g_registry.try_get<ecs::TypedLootView>(entity);
        if(!view||!InReach(entity,owner)||(candidate&&candidate<=view->vid))return;
        const auto handle=ground::Find(view->vid);const auto entry=ground::Read(handle);
        if(!entry||entry->visual!=entity||entry->pending||!ground::Placed(handle))return;
        if(!items::GroundLootExpired(entry->loot,now)&&(!items::GroundClaimActive(entry->loot,now)||entry->loot.claimPid==pid))candidate=entry->vid;
    });
    if(candidate)PickupTypedLoot(owner,candidate);
}

void TickTypedLoot()
{
    TickTypedMoney();
    TickTypedPrivateShops();
    TickTypedDungeonCleanup();
    TickTypedGathering();
	TickTypedCompanions();TickTypedCostumes();TickTypedSouls();
	TickTypedItemRefreshes();
    // Admit a pending dungeon warp before starting the next recovery commit.
    // An active automatic potion otherwise takes TypedItemBusy on every tick
    // before Mission can observe the owner between durable item operations.
    TickTypedMissionRuntime();
    TickTypedRecovery();TickTypedAccessoryClocks();
	TickTypedEquipment();
	TickTypedShops();
	TickTypedTrades();
	TickTypedCrafting();
    TickTypedItemMissions();
    TickTypedContainerOpening();
    TickTypedTokenRedemption();
    TickTypedSocketMaintenance();
    TickTypedAttributes();
    // Ground claims/expiry are scheduled by the ECS service; no global loot scan.
}

namespace
{
namespace runtime = items::runtime;
namespace persistence = items::persistence;
using Lock = std::pair<std::uint32_t,std::uint64_t>;

std::array<std::uint8_t,16> GroundOperation()
{
	static std::mt19937_64 random{std::random_device{}()};
	std::array<std::uint8_t,16> op{}; for(auto& b:op)b=static_cast<std::uint8_t>(random()); op[0]|=1; return op;
}
entt::entity Online(std::uint32_t pid)
{
	auto e=CHARACTER_MANAGER::instance().FindEntityByPID(pid);
	return e!=entt::null && g_registry.valid(e) ? e : entt::null;
}
std::vector<Lock> LockOwners(std::uint32_t source,std::uint32_t receiver)
{
	std::vector<Lock> locks;
	for(auto pid:{source,receiver})
	{
		if(!pid || (pid==source && !locks.empty()))continue;
		const auto e=Online(pid); if(e==entt::null)continue;
		const auto* login=g_registry.try_get<ecs::TypedItemLogin>(e);
		if(login && g_registry.all_of<ecs::TypedItems>(e))
		{
			if(g_registry.all_of<ecs::TypedItemBusy>(e))return {};
			locks.emplace_back(pid,login->token);
		}
	}
	for(const auto& [pid,token]:locks)g_registry.emplace_or_replace<ecs::TypedItemBusy>(Online(pid));
	return locks;
}
void FinishOwners(std::vector<std::expected<persistence::LoadedItemOwner,items::ItemPersistenceError>> states,const std::vector<Lock>& locks)
{
	std::set<std::uint32_t> refresh;
	for(auto& state:states)if(state)
	{
		const auto pid=static_cast<std::uint32_t>(state->fence.owner.id);const auto e=Online(pid);
		if(e==entt::null) NotifyRemoteTypedItemOwner(*state);
		auto* current=e!=entt::null ? g_registry.try_get<ecs::TypedItems>(e) : nullptr;
		// Also handles a source that logged in while the transfer was pending.
		if(current && current->state.fence.sessionGeneration==state->fence.sessionGeneration && current->state.fence.revision<=state->fence.revision)
		{ g_registry.emplace_or_replace<ecs::TypedItems>(e,std::move(*state));refresh.insert(pid); }
	}
	for(const auto& [pid,token]:locks)
	{
		const auto e=Online(pid);const auto* login=e!=entt::null ? g_registry.try_get<ecs::TypedItemLogin>(e) : nullptr;
		if(login && login->token==token){g_registry.remove<ecs::TypedItemBusy>(e);refresh.insert(pid);}
	}
	for(auto pid:refresh){const auto e=Online(pid);SendTypedInventory(e);PumpTypedItemGrants(e);}
}
void GroundFailure(ground::Handle handle,uint64_t operation,const std::vector<Lock>& locks) {
    std::exception_ptr output;
    try {FinishOwners({},locks);}catch(...) {output=std::current_exception();}
    ground::Complete(handle,operation);
    if(output)std::rethrow_exception(output);
}
std::optional<items::ItemPlacement> FreeGroundPosition(const items::ItemCatalog& catalog,
	const persistence::LoadedItemOwner& state,const items::PersistentItem& item,items::ItemStorageKind kind)
{
	const auto* d=catalog.Find(item.key);if(!d)return {};
	for(const auto& layout:state.storages)
	{
		if(layout.storage.kind!=kind || (kind==items::ItemStorageKind::TradeEscrow && layout.storage.id!=items::OwnedGroundStorageId))continue;
		std::set<std::uint32_t> occupied;
		for(const auto& existing:state.items)if(existing.placement && existing.placement->kind==kind && existing.placement->storageId==layout.storage.id)
		{
			const auto cells=items::OccupiedItemCells(catalog,existing,layout);if(!cells)return {};
			occupied.insert(cells->begin(),cells->end());
		}
		const auto page=std::uint32_t{layout.columns}*layout.rows;
		for(std::uint32_t at=0;at<std::uint64_t{page}*layout.pages;++at)
		{
			if(at%page%layout.columns+d->base.width>layout.columns || at%page/layout.columns+d->base.height>layout.rows)continue;
			bool free=true;
			for(unsigned y=0;y<d->base.height;++y)for(unsigned x=0;x<d->base.width;++x)
				if(occupied.contains(at+y*layout.columns+x))free=false;
			if(free)return items::ItemPlacement{kind,layout.storage.id,at};
		}
	}
	return {};
}
bool GroundAdmission(entt::entity character)
{
	if(!g_registry.valid(character) || !ecs::PlayerRuntime::IsPC(character) || CombatSystem::IsDead(character) ||
		ecs::PlayerRuntime::IsObserverMode(character) || !PlayerItemActions::CanHandleItems(character))return false;
	const auto* quest=g_registry.try_get<ecs::QuestPCState>(character);
	return quest && quest->pc && !quest->pc->IsRunning();
}

void TransferOwned(ground::Handle handle,entt::entity picker)
{
    const auto entry=ground::Read(handle);if(!entry||entry->pending||!entry->ownedId)return;
    const auto receiver=picker==entt::null?0u:ecs::PlayerRuntime::GetPlayerID(picker);
    for(auto pid:{entry->sourcePid,receiver})if(const auto e=Online(pid);e!=entt::null&&g_registry.all_of<ecs::TypedItemBusy>(e))return;
    const auto* receiving=picker!=entt::null?g_registry.try_get<ecs::TypedItems>(picker):nullptr;
    if(receiver&&!receiving)return;
    const auto session=receiving?receiving->state.fence.sessionGeneration:0;
    const auto source=entry->sourcePid;const auto grant=entry->loot.grant;const auto vid=entry->vid;
    const auto id=items::ItemInstanceId::Create(entry->ownedId);const auto run=runtime::ItemStore::Instance().GroundRun();
    if(!id||!run)return;
    const auto operation=ground::Begin(handle);if(!operation)return;
    auto locks=LockOwners(source,receiver);
    if(!ground::OperationCurrent(handle,*operation)||(receiver&&std::ranges::none_of(locks,[receiver](const Lock& lock){return lock.first==receiver;}))) {
        ground::Complete(handle,*operation);FinishOwners({},locks);return;
    }
    const auto planDelivered=std::make_shared<bool>(false),finished=std::make_shared<bool>(false);
    bool queued{};
    try {
    queued=runtime::ItemStore::Instance().Submit([handle,operation=*operation,vid,source,receiver,session,grant,id=*id,run=*run,op=GroundOperation(),locks,planDelivered,finished](CAsyncSQL& sql,const items::ItemCatalog& catalog)->runtime::ItemStore::Completion {
        try {
        auto owner=persistence::LoadCurrentItemOwner(sql,catalog,{items::ItemOwnerKind::Character,source});
        std::expected<items::ItemCommit,items::ItemPersistenceError> commit=std::unexpected(items::ItemPersistenceError::SqlFailure);
        std::vector<runtime::OwnerRead> reads{{{items::ItemOwnerKind::Character,source},0}};
        if(!owner)commit=std::unexpected(owner.error());
        else if(!receiver)commit=items::MakeGroundExpireCommit(catalog,op,owner->fence,owner->storages,owner->items,id);
        else {
            auto target=source==receiver?owner:persistence::LoadItemOwner(sql,catalog,{items::ItemOwnerKind::Character,receiver},session);
            if(!target)commit=std::unexpected(target.error());
            else if(target->fence.sessionGeneration!=session)commit=std::unexpected(items::ItemPersistenceError::InvalidFence);
            else {
                const auto original=std::ranges::find(owner->items,id,&items::PersistentItem::id);
                if(original==owner->items.end())commit=std::unexpected(items::ItemPersistenceError::MissingItem);
                else if(const auto place=FreeGroundPosition(catalog,*target,*original,items::ItemStorageKind::Inventory)) {
                    auto layouts=owner->storages;auto all=owner->items;
                    if(source!=receiver) {layouts.insert(layouts.end(),target->storages.begin(),target->storages.end());all.insert(all.end(),target->items.begin(),target->items.end());reads.push_back({target->fence.owner,session});}
                    commit=items::MakeGroundPickupCommit(catalog,op,owner->fence,target->fence,layouts,all,id,*place);
                } else commit=std::unexpected(items::ItemPersistenceError::InvalidPlacement);
            }
        }
        if(commit) {commit->ground=run;commit->ground->instance=id.Value();commit->ground->create=false;}
        return [handle,operation,vid,receiver,grant,locks,planDelivered,finished,reads=std::move(reads),commit=std::move(commit)]() mutable {
            if(std::exchange(*planDelivered,true))return;
            auto failure=[&] {if(std::exchange(*finished,true))return;GroundFailure(handle,operation,locks);};
            try {
            if(!ground::OperationCurrent(handle,operation)) {failure();return;}
            if(!commit) {
                if(const auto e=Online(receiver);e!=entt::null&&commit.error()==items::ItemPersistenceError::InvalidPlacement)Tell(e,"Nincs elég hely az inventoryban.");
                else LOG_ERROR("OwnedGround: vid {} planning refused (error {})",vid,static_cast<int>(commit.error()));
                failure();return;
            }
            if(!runtime::RequestCommitMany(std::move(reads),std::move(*commit),[handle,operation,vid,locks,receiver,grant,finished](runtime::MultiCommitOutcome outcome) mutable {
                if(std::exchange(*finished,true))return;
                std::exception_ptr output;
                try {FinishOwners(std::move(outcome.states),locks);}catch(...) {output=std::current_exception();}
                if(ground::OperationCurrent(handle,operation)) {
                    if(outcome.write) {
                        try {
                            const auto target=Online(receiver);const auto fence=std::ranges::find(locks,receiver,&Lock::first);
                            const auto* login=target!=entt::null?g_registry.try_get<ecs::TypedItemLogin>(target):nullptr;
                            if(login&&fence!=locks.end()&&login->token==fence->second)SendTypedPickupReceipt(target,grant);
                        } catch(...) {if(!output)output=std::current_exception();}
                        if(ground::OperationCurrent(handle,operation))ground::Retire(handle);
                    } else {
                        ground::Complete(handle,operation);
                        LOG_ERROR("OwnedGround: vid {} write refused (error {})",vid,static_cast<int>(outcome.write.error()));
                    }
                }
                if(output)std::rethrow_exception(output);
            }))failure();
            } catch(...) {failure();throw;}
        };
        } catch(...) {
            // ItemStore logs an escaping worker exception and has no failure
            // receipt. Return an explicit owner-thread completion instead.
            return [handle,operation,locks,planDelivered,finished] {
                if(std::exchange(*planDelivered,true)||std::exchange(*finished,true))return;
                GroundFailure(handle,operation,locks);
            };
        }
    });
    } catch(...) {
        if(!std::exchange(*finished,true))GroundFailure(handle,*operation,locks);
        throw;
    }
    if(!queued&&!std::exchange(*finished,true))GroundFailure(handle,*operation,locks);
}
void ExpireOwned(ground::Handle handle) {TransferOwned(handle,entt::null);}
bool PickupOwned(entt::entity character,ground::Handle handle)
{
    const auto entry=ground::Read(handle);if(!entry)return true;
    if(!ground::Placed(handle)||items::GroundLootExpired(entry->loot,NowMs())) {ExpireOwned(handle);return true;}
    if(GroundAdmission(character)&&InReach(entry->visual,character)&&ground::Placed(handle))TransferOwned(handle,character);
    return true;
}
}

void RequestTypedItemDrop(entt::entity character,std::uint64_t itemId,std::uint32_t units)
{
    SetupGroundLoot();
    if(!GroundAdmission(character))return;
    const auto permission=ecs::resource_admission::Enter({character},auriga::resource_admission::Operation::GroundDrop);
    if(!permission||!permission->Current())return;
    const auto* typed=g_registry.try_get<ecs::TypedItems>(character);const auto* login=g_registry.try_get<ecs::TypedItemLogin>(character);
    const auto catalog=runtime::CurrentCatalog();const auto run=runtime::ItemStore::Instance().GroundRun();
    if(!typed||!login||!catalog||!run||g_registry.all_of<ecs::TypedItemBusy>(character))return;
    const auto id=items::ItemInstanceId::Create(itemId);if(!id)return;
    const auto source=std::ranges::find(typed->state.items,*id,&items::PersistentItem::id);if(source==typed->state.items.end())return;
    const auto place=FreeGroundPosition(*catalog,typed->state,*source,items::ItemStorageKind::TradeEscrow);if(!place)return;
    const bool split=units&&units<source->count;const auto ids=split?runtime::PeekInstanceIds(1):std::vector<items::ItemInstanceId>{};
    if(split&&ids.empty())return;
    auto commit=items::MakeGroundDropCommit(*catalog,GroundOperation(),typed->state.fence,typed->state.storages,typed->state.items,*id,*place,units,split?std::optional(ids.front()):std::nullopt);
    if(!commit) {Tell(character,"Ez a tárgy nem dobható el, vagy érvénytelen a darabszám.");SendTypedInventory(character);return;}
    static std::unordered_map<uint32_t,int64_t> nextDrop;
    const auto pid=ecs::PlayerRuntime::GetPlayerID(character);const auto now=NowMs();
    if(nextDrop[pid]>now)return;nextDrop[pid]=now+250;
    const auto fence=typed->state.fence;const auto token=login->token;
    auto droppedGrant=items::ItemGrant{source->key,source->refinementLevel,units?units:source->count};droppedGrant.currencyAmount=source->currencyAmount;
    const auto vid=CreateLoot(droppedGrant,ecs::PlayerRuntime::GetMapIndex(character),ecs::PlayerRuntime::GetX(character),
        ecs::PlayerRuntime::GetY(character),ecs::PlayerRuntime::GetZ(character),entt::null,false);
    const auto handle=ground::Find(vid);auto entry=ground::Read(handle);
    if(!entry) {Tell(character,"Itt nem lehet tárgyat a földre tenni.");return;}
    const auto* currentLogin=g_registry.valid(character)?g_registry.try_get<ecs::TypedItemLogin>(character):nullptr;
    const auto* currentItems=g_registry.valid(character)?g_registry.try_get<ecs::TypedItems>(character):nullptr;
    if(!currentLogin||currentLogin->token!=token||!currentItems||currentItems->state.fence!=fence||!permission->Current()) {ground::Retire(handle);return;}
    const auto dropped=split?ids.front().Value():itemId;const auto operation=entry->operation;const auto revision=entry->revision;
    entry->ownedId=dropped;entry->sourcePid=pid;
    if(!ground::Write(handle,revision,std::move(*entry))) {ground::Retire(handle);return;}
    commit->ground=*run;commit->ground->instance=dropped;commit->ground->create=true;
    if(split)runtime::SpendInstanceIds(1);
    g_registry.emplace_or_replace<ecs::TypedItemBusy>(character);
    currentLogin=g_registry.valid(character)?g_registry.try_get<ecs::TypedItemLogin>(character):nullptr;
    currentItems=g_registry.valid(character)?g_registry.try_get<ecs::TypedItems>(character):nullptr;
    if(!ground::OperationCurrent(handle,operation)||!currentLogin||currentLogin->token!=token||!currentItems||
       currentItems->state.fence!=fence||!permission->Current()) {ground::Retire(handle);FinishOwners({},{{pid,token}});return;}
    const auto finished=std::make_shared<bool>(false);
    bool queued{};
    try {
        queued=runtime::RequestCommit(fence.owner,fence.sessionGeneration,std::move(*commit),[handle,operation,pid,token,finished](runtime::CommitOutcome outcome) mutable {
            if(std::exchange(*finished,true))return;
            std::exception_ptr output;
            try {
                std::vector<std::expected<persistence::LoadedItemOwner,items::ItemPersistenceError>> states;states.push_back(std::move(outcome.state));
                FinishOwners(std::move(states),{{pid,token}});
            } catch(...) {output=std::current_exception();}
            if(ground::OperationCurrent(handle,operation)) {
                if(!outcome.write) {
                    ground::Retire(handle);
                    if(!output)if(const auto e=Online(pid);e!=entt::null)if(const auto* login=g_registry.try_get<ecs::TypedItemLogin>(e);login&&login->token==token)Tell(e,"A tárgy eldobása nem sikerült.");
                } else {
                    try {
                        auto current=ground::Read(handle);
                        if(current) {
                            const auto revision=current->revision;current->loot.expiresMs=NowMs()+items::GroundLifetimeMs;
                            if(ground::Write(handle,revision,std::move(*current))) {
                                const bool published=ground::Placed(handle)&&PublishGround(handle);
                                if(ground::Complete(handle,operation)&&!published)ExpireOwned(handle);
                            } else ground::Complete(handle,operation);
                        }
                    } catch(...) {
                        ground::Complete(handle,operation);
                        if(!output)output=std::current_exception();
                    }
                }
            }
            if(output)std::rethrow_exception(output);
        });
    } catch(...) {if(!std::exchange(*finished,true)) {ground::Retire(handle);FinishOwners({},{{pid,token}});}throw;}
    if(!queued&&!std::exchange(*finished,true)) {if(ground::OperationCurrent(handle,operation))ground::Retire(handle);FinishOwners({},{{pid,token}});}
}

static_assert(sizeof(TPacketCGTypedItemDrop)==13,"CG_TYPED_ITEM_DROP wire size");
bool HandleTypedItemDropPacket(entt::entity character,const char* data)
{
	const auto* packet=reinterpret_cast<const TPacketCGTypedItemDrop*>(data);
	RequestTypedItemDrop(character,packet->qwItemId,packet->dwCount);return true;
}

namespace {
std::uint64_t CurrencyUtc() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
}
bool ReserveTypedCurrencyDrop(const items::CurrencyDropIntent& intent) {
    SetupGroundLoot();
    if(!items::ValidCurrencyDropIntent(intent))return false;
    if(ground::FindCurrency(intent.operation))return true;
    const auto catalog=items::runtime::CurrentCatalog();const auto key=catalog?catalog->CurrencyKey(items::CurrencyTokenMode::GroundGold):std::nullopt;
    const auto now=CurrencyUtc();if(!key||now>=intent.expiresAtMs)return false;
    items::ItemGrant grant{*key,0,1};grant.currencyAmount=intent.amount;
    const auto vid=CreateLoot(grant,intent.map,intent.x,intent.y,intent.z,entt::null,false);
    const auto handle=ground::Find(vid);auto entry=ground::Read(handle);if(!entry)return false;
    const auto revision=entry->revision;entry->currency=intent;entry->loot.expiresMs=NowMs()+static_cast<int64_t>(intent.expiresAtMs-now);
    if(!ground::Write(handle,revision,std::move(*entry))) {ground::Retire(handle);return false;}
    return true;
}
void PublishTypedCurrencyDrop(const items::CurrencyDropIntent& intent) {
    SetupGroundLoot();
    auto handle=ground::FindCurrency(intent.operation);
    if(!handle) {if(!ReserveTypedCurrencyDrop(intent))return;handle=ground::FindCurrency(intent.operation);}
    const auto entry=ground::Read(handle);if(!entry)return;
    if(CurrencyUtc()>=intent.expiresAtMs||!ground::Placed(handle)) {ground::Retire(handle);return;}
    if(g_registry.all_of<ecs::TypedLootView>(entry->visual))return;
    const auto operation=entry->operation;
    if(!PublishGround(handle)) {ground::Retire(handle);return;}
    ground::Complete(handle,operation);
}
void CancelTypedCurrencyDrop(const items::CurrencyDropIntent& intent) {
    SetupGroundLoot();ground::Retire(ground::FindCurrency(intent.operation));
}
