#include "stdafx.h"
#include "TypedRecovery.hpp"
#include "TypedContainerOpening.hpp"
#include "TypedInventorySync.hpp"
#include "TypedDrops.hpp"
#include "ItemStore.hpp"
#include "ItemCatalogRuntime.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/ResourceAdmission.hpp"
#include "../ecs/components/status_components.hpp"
#include "../ecs/components/quest_components.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../ecs/systems/PlayerItemActions.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/SessionSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../quest/questpc.h"
#include "../entity/char_manager.h"
#include "../entity/mob_manager.h"
#include "../ecs/SpatialHelpers.hpp"
#include "../network/desc.h"
#include "../core/packet.h"
#include "../core/config.h"
#include <item/ContainerOpening.hpp>
#include <Core/Logging.hpp>
#include <algorithm>
#include <chrono>
#include <openssl/rand.h>
#include <tuple>

namespace
{
namespace items=auriga::item;namespace store=items::runtime;using Status=items::ContainerOpeningStatus;
// EnTT component names must remain unique across translation units.
struct TypedContainerOpeningSession
{
    std::shared_ptr<const items::ItemCatalog> rewards;
    std::uint64_t token=0;items::ItemOwnerFence fence{};
    std::optional<items::PersistentItem> box,key;std::vector<std::uint64_t> keys;std::vector<std::uint16_t> won;
    std::chrono::steady_clock::time_point expires=std::chrono::steady_clock::now()+std::chrono::minutes(5);
    std::optional<items::ContainerBatchResult> batch;
    bool pending=false,attempted=false;Status status=Status::Ready;
};
std::uint64_t Nonce(){std::uint64_t n=0;while(!n)if(RAND_bytes(reinterpret_cast<unsigned char*>(&n),sizeof(n))!=1)return 0;return n;}
std::optional<std::array<std::uint8_t,16>> Operation()
{std::array<std::uint8_t,16> op{};if(RAND_bytes(op.data(),static_cast<int>(op.size()))!=1 || std::ranges::all_of(op,[](auto byte){return byte==0;}))return {};return op;}
std::uint32_t Draw(std::uint32_t bound)
{
    // Rejection sampling avoids modulo bias. Public nonces never expose a
    // predictable PRNG state shared with the loot draw.
    if(!bound)return 0;const auto range=std::uint64_t(UINT32_MAX)+1;const auto limit=range-range%bound;std::uint32_t value=0;
    do{if(RAND_bytes(reinterpret_cast<unsigned char*>(&value),sizeof(value))!=1)return bound;}while(value>=limit);
    return value%bound;
}
entt::entity Current(std::uint32_t pid,std::uint64_t token)
{const auto e=CHARACTER_MANAGER::instance().FindEntityByPID(pid);const auto* login=e!=entt::null && g_registry.valid(e) ? g_registry.try_get<ecs::TypedItemLogin>(e) : nullptr;return login && login->token==token ? e : entt::null;}
bool Admitted(entt::entity e)
{
    if(!g_registry.valid(e) || !ecs::PlayerRuntime::IsPC(e) || CombatSystem::IsDead(e) || !PlayerItemActions::CanHandleItems(e,false,false,true) ||
       ecs::SocialSystem::HasExchange(e) || ecs::SessionSystem::IsSafeboxOpen(e) || ecs::SessionSystem::IsCubeOpen(e) ||
       ecs::SocialSystem::GetMyShop(e)!=entt::null || ecs::SocialSystem::GetShopOwner(e)!=entt::null || !g_registry.all_of<ecs::TypedItems,ecs::TypedItemLogin>(e))return false;
    const auto* flags=g_registry.try_get<ecs::StatusFlags>(e);if(flags && (flags->isObserverMode || flags->isStunned))return false;
    const auto* quest=g_registry.try_get<ecs::QuestPCState>(e);if(!quest || !quest->pc || quest->pc->IsRunning())return false;
#ifdef ENABLE_RESTRICT_GM_PERMISSIONS
    if(ecs::PlayerRuntime::GetGMLevel(e)>GM_PLAYER && ecs::PlayerRuntime::GetGMLevel(e)<GM_IMPLEMENTOR)return false;
#endif
    const auto* desc=ecs::PlayerRuntime::GetDesc(e);return desc && desc->IsPhase(PHASE_GAME);
}
bool WorldTargetsReady(const items::ItemCatalog& c,items::ItemKey key)
{
    const auto* entry=c.Find(key);const auto* box=entry ? std::get_if<items::ItemContainerRow>(&entry->category) : nullptr;const auto* loot=box && box->lootProfile ? c.FindLoot(*box->lootProfile) : nullptr;if(!loot)return false;
    for(const auto& reward:loot->Data().entries) {
        if(reward.kind==items::LootRewardKind::SpawnMonster && !CMobManager::instance().Get(static_cast<uint32_t>(reward.amount)))return false;
        if(reward.kind==items::LootRewardKind::SpawnMonsterGroup){auto* group=CMobManager::instance().GetGroup(static_cast<uint32_t>(reward.amount));if(!group || !group->GetMemberCount() || std::ranges::any_of(group->GetMemberVector(),[](auto id){return !CMobManager::instance().Get(id);}))return false;}
    }
    return true;
}
items::ContainerActor Actor(entt::entity e,const items::ItemCatalog& c,items::ItemKey box)
{return {static_cast<std::uint16_t>(ecs::PointSystem::GetLevel(e)),static_cast<std::uint8_t>(ecs::PlayerRuntime::GetJob(e)),static_cast<std::uint8_t>(ecs::PlayerRuntime::GetSex(e)),ecs::PlayerRuntime::GetPosition(e)==POS_FIGHTING,ecs::MapHandleForIndex(ecs::PlayerRuntime::GetMapIndex(e)) && WorldTargetsReady(c,box)};}
void ApplyWorldRewards(std::span<const items::ContainerWorldReward> rewards,int32_t map,int32_t x,int32_t y)
{
    for(const auto& reward:rewards) {
        if(reward.kind==items::LootRewardKind::SpawnMonster){const auto mob=CHARACTER_MANAGER::instance().SpawnMobEntity(reward.definition,map,x+number(-500,500),y+number(-500,500),0,true,-1);if(mob!=entt::null)CombatSystem::SetAggressive(mob);}
        else if(reward.kind==items::LootRewardKind::SpawnMonsterGroup)CHARACTER_MANAGER::instance().SpawnGroup(reward.definition,map,x-number(300,500),y-number(300,500),x+number(300,500),y+number(300,500),{},true);
    }
}
Status Refusal(items::ContainerOpeningError e)
{
    switch(e){case items::ContainerOpeningError::Denied:return Status::Denied;case items::ContainerOpeningError::KeyRequired:return Status::KeyRequired;
    case items::ContainerOpeningError::WrongKey:return Status::WrongKey;case items::ContainerOpeningError::NoRoom:return Status::NoRoom;
    case items::ContainerOpeningError::WalletLimit:return Status::WalletLimit;case items::ContainerOpeningError::Unsupported:return Status::Unsupported;
    case items::ContainerOpeningError::Level:return Status::Level;case items::ContainerOpeningError::Unavailable:return Status::Busy;default:return Status::Invalid;}
}
void Reply(entt::entity e,Status status)
{
    if(!g_registry.valid(e))return;const auto* s=g_registry.try_get<TypedContainerOpeningSession>(e);
    const auto c=s && s->rewards?s->rewards:store::CurrentDropCatalog();if(!c)return;
    const auto packet=items::EncodeContainerOpening(*c,s ? s->token : 0,s && s->box ? &*s->box : nullptr,s && s->key ? &*s->key : nullptr,
        s ? s->fence.revision : 0,status,s ? std::span<const std::uint64_t>(s->keys) : std::span<const std::uint64_t>{},
        s && status==Status::Opened ? std::span<const std::uint16_t>(s->won) : std::span<const std::uint16_t>{},
        s && status==Status::Opened ? s->batch : std::nullopt);
    if(status==Status::Opened || status==Status::Failed)SendTypedInventory(e);
    auto* desc=g_registry.valid(e) ? ecs::PlayerRuntime::GetDesc(e) : nullptr;
    if(desc && desc->IsPhase(PHASE_GAME) && packet)
    {
        if(status==Status::Ready)ecs::ChatSystem::Send(e,CHAT_TYPE_COMMAND,"typed_chest_batch 1");
        desc->LargePacket(packet->data(),static_cast<int>(packet->size()));
    }
}
void Close(entt::entity e)
{if(!g_registry.valid(e))return;const auto* s=g_registry.try_get<TypedContainerOpeningSession>(e);if(s && s->pending){Reply(e,Status::Pending);return;}g_registry.remove<TypedContainerOpeningSession>(e);Reply(e,Status::Closed);}
}
bool TypedContainerOpeningActive(entt::entity e)
{
    return g_registry.valid(e) && g_registry.all_of<TypedContainerOpeningSession>(e);
}
void CloseIdleTypedContainerOpening(entt::entity e)
{
    const auto* session=g_registry.valid(e)?g_registry.try_get<TypedContainerOpeningSession>(e):nullptr;
    if(session && !session->pending)Close(e);
}
void TickTypedContainerOpening()
{
    const auto now=std::chrono::steady_clock::now();
    std::vector<entt::entity> closed;
    for(const auto [e,session]:g_registry.view<TypedContainerOpeningSession>().each())
        if(!session.pending && (now>=session.expires || !Admitted(e)))closed.push_back(e);
    for(auto e:closed)Close(e);
}
bool HandleTypedContainerOpeningPacket(entt::entity e,const char* data)
{
    static_assert(sizeof(TPacketCGTypedContainerOpening)==26);const auto r=*reinterpret_cast<const TPacketCGTypedContainerOpening*>(data);if(!g_registry.valid(e))return true;
    auto* s=g_registry.try_get<TypedContainerOpeningSession>(e);if(s && s->pending){Reply(e,Status::Pending);return true;}
    const auto base=store::CurrentCatalog();
    const auto c=r.action!=1 && s && s->rewards?s->rewards:store::CurrentDropCatalog();if(!base || !c)return true;
    if(r.action==1)
    {
        if(r.session){Reply(e,Status::Invalid);return true;}
        if(!Admitted(e)){Reply(e,Status::Denied);return true;}
        if(g_registry.all_of<ecs::TypedItemBusy>(e)){Reply(e,Status::Busy);return true;}
        const auto* typed=g_registry.try_get<ecs::TypedItems>(e);const auto id=items::ItemInstanceId::Create(r.box);
        const auto box=id ? std::ranges::find(typed->state.items,*id,&items::PersistentItem::id) : typed->state.items.end();
        const auto* entry=box!=typed->state.items.end() ? c->Find(box->key) : nullptr;const auto* row=entry ? std::get_if<items::ItemContainerRow>(&entry->category) : nullptr;
        if(!row || !items::ContainerItemUsable(*box,typed->state.fence.owner)){g_registry.remove<TypedContainerOpeningSession>(e);Reply(e,Status::Invalid);return true;}
        TypedContainerOpeningSession next;next.rewards=c;next.token=Nonce();if(!next.token){g_registry.remove<TypedContainerOpeningSession>(e);Reply(e,Status::Failed);return true;}next.fence=typed->state.fence;next.box=*box;
        if(row->kind==items::ContainerKind::Locked)
        {
            std::vector<const items::PersistentItem*> candidates;
            for(const auto& item:typed->state.items)
            {const auto* itemEntry=c->Find(item.key);const auto* key=itemEntry ? std::get_if<items::ItemContainerKeyRow>(&itemEntry->category) : nullptr;
             if(key && key->lockId==row->lockId && items::ContainerItemUsable(item,next.fence.owner) && !itemEntry->base.retired)candidates.push_back(&item);}
            std::ranges::sort(candidates,{},[](const auto* item){return std::tuple{item->placement->storageId,item->placement->anchor,item->id};});
            for(const auto* key:candidates)next.keys.push_back(key->id.Value());
            if(!r.key && !candidates.empty())next.key=*candidates.front();
        }
        if(r.key){const auto keyId=items::ItemInstanceId::Create(r.key);const auto found=keyId ? std::ranges::find(typed->state.items,*keyId,&items::PersistentItem::id) : typed->state.items.end();if(found!=typed->state.items.end())next.key=*found;}
        const auto checked=items::CheckContainerOpening(*c,{*id,next.key ? std::optional(next.key->id) : std::nullopt,Actor(e,*c,next.box->key),TypedItemEffectNow()},next.fence.owner,typed->state.items);
        next.status=checked ? Status::Ready : Refusal(checked.error());
        if(r.key && (!next.key || next.key->id.Value()!=r.key))next.status=Status::WrongKey;
        g_registry.emplace_or_replace<TypedContainerOpeningSession>(e,std::move(next));s=g_registry.try_get<TypedContainerOpeningSession>(e);if(s)Reply(e,s->status);return true;
    }
    const bool batch=r.action==4;
    if(!s || s->token!=r.session || !s->box || s->box->id.Value()!=r.box ||
        (!batch && (s->key ? s->key->id.Value() : 0)!=r.key)){Reply(e,Status::Stale);return true;}
    if(r.action==3){Close(e);return true;}
    if((r.action!=2 && !batch) || (batch && (!r.key || r.key>items::ContainerBatchLimit)))
    {Reply(e,Status::Invalid);return true;}
    if(s->attempted){Reply(e,s->status);return true;}
    s->attempted=true;
    s->expires=std::chrono::steady_clock::now()+std::chrono::minutes(5);
    if(!Admitted(e)){s->status=Status::Denied;Reply(e,s->status);return true;}
    if(g_registry.all_of<ecs::TypedItemBusy>(e)){s->status=Status::Busy;Reply(e,s->status);return true;}
    auto permit=ecs::resource_admission::Enter({e},auriga::resource_admission::Operation::ItemUse);
    if(!permit || !permit->Current()){s=g_registry.try_get<TypedContainerOpeningSession>(e);if(s){s->status=Status::Denied;Reply(e,s->status);}return true;}
    s=g_registry.try_get<TypedContainerOpeningSession>(e);const auto* typed=g_registry.try_get<ecs::TypedItems>(e);const auto* login=g_registry.try_get<ecs::TypedItemLogin>(e);
    if(!s || s->token!=r.session || !typed || !login || !Admitted(e))return true;
    if(g_registry.all_of<ecs::TypedItemBusy>(e)){s->status=Status::Busy;Reply(e,s->status);return true;}
    const auto stillMatches=[&](const items::PersistentItem& item){
        const auto i=std::ranges::find(typed->state.items,item.id,&items::PersistentItem::id);
        return i!=typed->state.items.end() && *i==item;
    };
    if(!stillMatches(*s->box) || (s->key && !stillMatches(*s->key)))
    {s->status=Status::Stale;Reply(e,s->status);return true;}
    // Check space, wallet and rewards against the current state. Unrelated revisions
    // must not invalidate an unchanged chest and key.
    s->fence=typed->state.fence;
#ifdef ENABLE_NEWSTUFF
    const bool plain=std::get<items::ItemContainerRow>(c->Find(s->box->key)->category).kind==items::ContainerKind::Use;
    if(plain && g_BoxUseTimeLimitValue && std::uint32_t(get_dword_time()-ecs::PlayerRuntime::GetBoxUseTime(e))<g_BoxUseTimeLimitValue){s->status=Status::Cooldown;Reply(e,s->status);return true;}
#endif
    const auto operation=Operation();if(!operation){s->status=Status::Failed;Reply(e,s->status);return true;}
    const items::ContainerOpeningRequest opening{s->box->id,s->key ? std::optional(s->key->id) : std::nullopt,
        Actor(e,*c,s->box->key),TypedItemEffectNow()};
    auto batchUnits=batch?static_cast<std::uint32_t>(r.key):1u;
#ifdef ENABLE_NEWSTUFF
    // An explicit gameplay cooldown still applies per chest.
    if(plain && g_BoxUseTimeLimitValue)batchUnits=1;
#endif
    const auto ids=store::PeekInstanceIds(items::MaxItemCommitItems);
    auto plan=[&]() -> std::expected<items::ContainerOpeningPlan,items::ContainerOpeningError> {
        if(!batch)return items::MakeContainerOpeningCommit(*base,*operation,s->fence,typed->state.storages,
            typed->state.items,typed->state.wallets,opening,ids,Draw,c.get());
        auto result=items::MakeContainerBatchCommit(*base,*operation,s->fence,typed->state.storages,
            typed->state.items,typed->state.wallets,opening,batchUnits,ids,Draw,c.get());
        if(!result)return std::unexpected(result.error());
        s->batch=items::ContainerBatchResult{result->opened,result->stop?Refusal(*result->stop):Status::Ready};
        return std::move(result->plan);
    }();
    if(!plan){s->status=Refusal(plan.error());Reply(e,s->status);return true;}
    const auto fence=s->fence;const auto pid=ecs::PlayerRuntime::GetPlayerID(e);const auto token=login->token;const auto nonce=s->token;
    const bool gift=std::get<items::ItemContainerRow>(c->Find(s->box->key)->category).kind==items::ContainerKind::Use;
    auto held=std::make_shared<auriga::resource_admission::Permit>(std::move(*permit));if(!held->Current())return true;
    store::SpendInstanceIds(std::ranges::count_if(plan->commit.items,[](const auto& change){return !change.before;}));
    s->pending=true;s->status=Status::Pending;s->won=plan->won;g_registry.insert<ecs::TypedItemBusy>(&e,&e+1);
    if(Current(pid,token)!=e || !held->Current()){if(Current(pid,token)==e){g_registry.remove<ecs::TypedItemBusy>(e);if(auto* s=g_registry.try_get<TypedContainerOpeningSession>(e);s && s->token==nonce){s->pending=false;s->status=Status::Failed;Reply(e,s->status);}}return true;}
    const auto complete=[pid,token,nonce,held,gift,opened=s->batch?s->batch->opened:1u,world=std::move(plan->worldRewards),received=std::move(plan->received),map=ecs::PlayerRuntime::GetMapIndex(e),x=ecs::PlayerRuntime::GetX(e),y=ecs::PlayerRuntime::GetY(e)](store::CommitOutcome outcome) {
        // The world result belongs to the completed opening, even if its owner
        // disconnected while SQL committed. Receipt replay never spawns again.
        items::DispatchContainerWorldRewards(world,outcome.write.has_value(),outcome.write && outcome.write->replay,[&](const auto& reward){ApplyWorldRewards(std::span(&reward,1),map,x,y);});
        const auto e=Current(pid,token);if(e==entt::null)return;
        if(outcome.state)g_registry.emplace_or_replace<ecs::TypedItems>(e,std::move(*outcome.state));if(Current(pid,token)!=e)return;g_registry.remove<ecs::TypedItemBusy>(e);if(Current(pid,token)!=e)return;
        if(outcome.write && gift)
        {
#ifdef ENABLE_NEWSTUFF
            ecs::PlayerRuntime::SetBoxUseTime(e,get_dword_time());
#endif
#ifdef ENABLE_RANKING
            const auto points=ecs::PlayerRuntime::GetRankPoints(e,17);if(points<=INT64_MAX-opened)ecs::PlayerRuntime::SetRankPoints(e,17,points+opened);
#endif
        }
        if(Current(pid,token)!=e)return;
        if(auto* s=g_registry.try_get<TypedContainerOpeningSession>(e);s && s->token==nonce){s->pending=false;s->status=outcome.write ? Status::Opened : Status::Failed;Reply(e,s->status);}else SendTypedInventory(e);
        if(outcome.write && Current(pid,token)==e)store::SendItemReceipts(e,received);
        PumpTypedItemGrants(e);
    };
    if(!store::RequestCommit(fence.owner,fence.sessionGeneration,std::move(plan->commit),complete))
    {g_registry.remove<ecs::TypedItemBusy>(e);if(auto* s=g_registry.try_get<TypedContainerOpeningSession>(e);s && s->token==nonce){s->pending=false;s->status=Status::Failed;Reply(e,s->status);}}
    return true;
}
