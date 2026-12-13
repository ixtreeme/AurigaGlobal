#include "stdafx.h"
#include "TypedMoney.hpp"
#include "TypedLoot.hpp"
#include "TypedDrops.hpp"
#include "TypedInventorySync.hpp"
#include "ItemCatalogRuntime.hpp"
#include "ItemStore.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/ResourceAdmission.hpp"
#include "../ecs/components/quest_components.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../quest/questpc.h"
#include "../entity/char_manager.h"
#include <algorithm>
#include "../network/desc.h"
#include <SQL/AsyncSQL.h>
#include <Core/Logging.hpp>
#include <openssl/rand.h>
#include <item/TypedGround.hpp>
#include <item/NativeMoneyWire.hpp>
#include <charconv>
#include <chrono>
namespace {
namespace item=auriga::item;namespace store=item::runtime;
bool currencyRecoveryPending=false;
template<class T> bool ReadCurrencyField(const char* text,T& value){if(!text)return false;const std::string_view s(text);const auto parsed=std::from_chars(s.data(),s.data()+s.size(),value);return parsed.ec==std::errc{} && parsed.ptr==s.data()+s.size();}
std::uint64_t Utc(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
std::array<std::uint8_t,16> Operation(){std::array<std::uint8_t,16> op{};if(RAND_bytes(op.data(),op.size())!=1)return {};return op;}
entt::entity Current(std::uint32_t pid,std::uint64_t token){auto e=CHARACTER_MANAGER::instance().FindEntityByPID(pid);const auto* l=g_registry.valid(e)?g_registry.try_get<ecs::TypedItemLogin>(e):nullptr;return l && l->token==token?e:entt::null;}
const item::ItemWallet* Gold(const item::persistence::LoadedItemOwner& s){for(const auto& w:s.wallets)if(w.owner==s.fence.owner && w.currency==item::WalletCurrency::Gold)return &w;return nullptr;}
}
void QueueTypedGold(entt::entity e,std::uint64_t amount){
    const auto c=store::CurrentCatalog();const auto key=c?c->CurrencyKey(item::CurrencyTokenMode::GroundGold):std::nullopt;
    if(!key || !amount || amount>INT64_MAX)return;item::ItemGrant grant{*key,0,1};grant.currencyAmount=amount;QueueTypedItemGrant(e,grant);
}
std::expected<void,TypedGrantRefusal> RequestTypedGoldCredit(entt::entity e,std::uint64_t amount,std::optional<item::CurrencyDropIntent> claim,std::function<void(bool)> done){
    auto* typed=g_registry.valid(e)?g_registry.try_get<ecs::TypedItems>(e):nullptr;const auto* login=g_registry.valid(e)?g_registry.try_get<ecs::TypedItemLogin>(e):nullptr;const auto c=store::CurrentCatalog();
    const auto key=c?c->CurrencyKey(item::CurrencyTokenMode::GroundGold):std::nullopt;if(!typed || !login || !key)return std::unexpected(TypedGrantRefusal::NotEnabled);
    if(g_registry.all_of<ecs::TypedItemBusy>(e))return std::unexpected(TypedGrantRefusal::Busy);const auto* wallet=Gold(typed->state);if(!wallet)return std::unexpected(TypedGrantRefusal::Invalid);
    auto commit=item::MakeGroundCurrencyCredit(*c,Operation(),typed->state.fence,*wallet,*key,amount,GOLD_MAX);
    if(!commit)return std::unexpected(commit.error()==item::MoneyError::WalletFull?TypedGrantRefusal::NoRoom:TypedGrantRefusal::Invalid);
    if(claim){claim->create=false;claim->nowAtMs=Utc();commit->currencyDrop=std::move(claim);if(!item::ValidateItemCommit(*c,*commit))return std::unexpected(TypedGrantRefusal::Invalid);}
    const auto pid=ecs::PlayerRuntime::GetPlayerID(e);const auto token=login->token;const auto fence=typed->state.fence;g_registry.emplace_or_replace<ecs::TypedItemBusy>(e);
    if(!store::RequestCommit(fence.owner,fence.sessionGeneration,std::move(*commit),[pid,token,done=std::move(done)](store::CommitOutcome result)mutable{
        const auto e=Current(pid,token);if(e!=entt::null){if(result.state)g_registry.emplace_or_replace<ecs::TypedItems>(e,std::move(*result.state));if(Current(pid,token)==e)g_registry.remove<ecs::TypedItemBusy>(e);if(Current(pid,token)==e)SendTypedInventory(e);}
        if(done)done(result.write.has_value());if(e!=entt::null)PumpTypedItemGrants(e);
    })){g_registry.remove<ecs::TypedItemBusy>(e);return std::unexpected(TypedGrantRefusal::NotEnabled);}return {};
}
bool RequestTypedQuestGoldChange(entt::entity e,std::int64_t delta,std::function<void(bool)> done){
    const auto c=store::CurrentCatalog();const auto* typed=g_registry.valid(e)?g_registry.try_get<ecs::TypedItems>(e):nullptr;const auto* login=g_registry.valid(e)?g_registry.try_get<ecs::TypedItemLogin>(e):nullptr;
    const auto* q=g_registry.valid(e)?g_registry.try_get<ecs::QuestPCState>(e):nullptr;auto* d=g_registry.valid(e)?ecs::PlayerRuntime::GetDesc(e):nullptr;
    if(!c||!typed||!login||!q||!q->pc||!q->pc->IsRunning()||!d||!d->IsPhase(PHASE_GAME)||g_registry.all_of<ecs::TypedItemBusy>(e))return false;
    const auto* wallet=Gold(typed->state);if(!wallet)return false;
    auto commit=item::MakeQuestGoldChange(*c,Operation(),typed->state.fence,*wallet,delta,GOLD_MAX);if(!commit)return false;
    const auto pid=ecs::PlayerRuntime::GetPlayerID(e);const auto token=login->token;const auto fence=typed->state.fence;
    auto permission=ecs::resource_admission::Enter({e},auriga::resource_admission::Operation::ItemUse);if(!permission||!permission->Current()||Current(pid,token)!=e)return false;
    auto held=std::make_shared<auriga::resource_admission::Permit>(std::move(*permission));g_registry.emplace_or_replace<ecs::TypedItemBusy>(e);
    if(!store::RequestCommit(fence.owner,fence.sessionGeneration,std::move(*commit),[pid,token,done=std::move(done),held](store::CommitOutcome result)mutable{
        auto e=Current(pid,token);if(e==entt::null)return;if(result.state)g_registry.emplace_or_replace<ecs::TypedItems>(e,std::move(*result.state));if(Current(pid,token)!=e)return;
        g_registry.remove<ecs::TypedItemBusy>(e);held.reset();SendTypedInventory(e);if(Current(pid,token)!=e)return;
        if(done)done(result.write.has_value());if(Current(pid,token)==e)PumpTypedItemGrants(e);
    })){if(Current(pid,token)==e)g_registry.remove<ecs::TypedItemBusy>(e);return false;}return true;
}
namespace {
bool RequestGayaChange(entt::entity character, std::int64_t delta, std::function<void(bool)> done)
{
    if (!g_registry.valid(character) || !ecs::PlayerRuntime::IsPC(character) ||
        g_registry.all_of<ecs::TypedItemBusy>(character))
        return false;
    const auto catalog = store::CurrentCatalog();
    const auto* items = g_registry.try_get<ecs::TypedItems>(character);
    const auto* login = g_registry.try_get<ecs::TypedItemLogin>(character);
    const auto* desc = ecs::PlayerRuntime::GetDesc(character);
    if (!catalog || !items || !login || !desc || !desc->IsPhase(PHASE_GAME))
        return false;
    const auto& wallets = items->state.wallets;
    const auto wallet = std::ranges::find(wallets, item::WalletCurrency::Gaya, &item::ItemWallet::currency);
    if (wallet == wallets.end())
        return false;
    const auto fence = items->state.fence;
    auto commit = item::MakeQuestGayaChange(*catalog, Operation(), fence, *wallet, delta, GAYA_MAX - 1);
    if (!commit)
        return false;

    const auto pid = ecs::PlayerRuntime::GetPlayerID(character);
    const auto token = login->token;
    auto permission = ecs::resource_admission::Enter({character}, auriga::resource_admission::Operation::ItemUse);
    if (!permission || !permission->Current() || Current(pid, token) != character)
        return false;
    auto held = std::make_shared<auriga::resource_admission::Permit>(std::move(*permission));
    g_registry.emplace_or_replace<ecs::TypedItemBusy>(character);
    if (store::RequestCommit(fence.owner, fence.sessionGeneration, std::move(*commit),
        [pid, token, done = std::move(done), held](store::CommitOutcome result) mutable {
            const auto current = Current(pid, token);
            if (current == entt::null)
                return;
            if (result.state)
                g_registry.emplace_or_replace<ecs::TypedItems>(current, std::move(*result.state));
            if (Current(pid, token) != current)
                return;
            g_registry.remove<ecs::TypedItemBusy>(current);
            held.reset();
            SendTypedInventory(current);
            if (Current(pid, token) != current)
                return;
            if (done)
                done(result.write.has_value());
            if (Current(pid, token) == current)
                PumpTypedItemGrants(current);
        }))
        return true;
    if (Current(pid, token) == character)
        g_registry.remove<ecs::TypedItemBusy>(character);
    return false;
}
}

bool RequestTypedQuestGayaChange(entt::entity character, std::int64_t delta, std::function<void(bool)> done)
{
    const auto* quest = g_registry.valid(character) ? g_registry.try_get<ecs::QuestPCState>(character) : nullptr;
    return quest && quest->pc && quest->pc->IsRunning() && RequestGayaChange(character, delta, std::move(done));
}

bool RequestTypedAdminGayaChange(entt::entity gm, entt::entity target, std::int64_t delta, std::function<void(bool)> done)
{
    if (!ecs::PlayerRuntime::IsPC(gm) || ecs::PlayerRuntime::GetGMLevel(gm) < GM_IMPLEMENTOR)
        return false;
    const auto* desc = ecs::PlayerRuntime::GetDesc(gm);
    return desc && desc->IsPhase(PHASE_GAME) && RequestGayaChange(target, delta, std::move(done));
}

bool HandleTypedMoneyPacket(entt::entity e,const char* data)
{
    if(!item::DecodeNativeMoneyRequest(std::as_bytes(std::span(data,item::NativeMoneyRequestBodySize))))
        return false;
    auto* desc=g_registry.valid(e)?ecs::PlayerRuntime::GetDesc(e):nullptr;
    if(!desc || !desc->IsPhase(PHASE_GAME))return true;

    // Keep the old request framed and dismiss its dialog without issuing a quote or changing the wallet.
    const auto* items=g_registry.try_get<ecs::TypedItems>(e);
    const auto* wallet=items?Gold(items->state):nullptr;
    const auto reply=item::EncodeNativeMoney({item::NativeMoneyStatus::Closed,0,0,
        wallet?wallet->balance:0,items?items->state.fence.revision:0,GOLD_MAX});
    if(reply)desc->LargePacket(reply->data(),static_cast<int>(reply->size()));
    return true;
}
void TickTypedMoney(){
    // Reconstruct a committed drop even when its original completion was lost.
    static std::uint64_t next=0;const auto now=Utc();if(currencyRecoveryPending || now<next)return;next=now+1000;
    const auto run=store::ItemStore::Instance().GroundRun();if(!run)return;currencyRecoveryPending=true;
    if(!store::ItemStore::Instance().Submit([run=*run,now](CAsyncSQL& db,const item::ItemCatalog&)->store::ItemStore::Completion{
        std::vector<item::CurrencyDropIntent> drops;
        std::unique_ptr<SQLMsg> rows(db.DirectQueryPrepared("SELECT operation_id,owner_id,amount,map_index,x,y,z,created_at_ms,expires_at_ms FROM player.item_currency_ground WHERE BINARY core_key=? AND run_generation=? AND claimed_operation IS NULL AND expires_at_ms>? ORDER BY created_at_ms LIMIT 4096",{SqlParam::Blob(run.core),SqlParam::UInt(run.run),SqlParam::UInt(now)}));
        bool valid=rows && !rows->uiSQLErrno && rows->Get();
        if(valid)for(auto row=rows->Get()->FetchRow();row;row=rows->Get()->FetchRow()){
            const auto lengths=rows->Get()->FetchLengths();if(!lengths || lengths[0]!=16){valid=false;break;}
            item::CurrencyDropIntent d;std::memcpy(d.operation.data(),row[0],16);d.core=run.core;d.run=run.run;d.nowAtMs=now;
            if(!ReadCurrencyField(row[1],d.owner)||!ReadCurrencyField(row[2],d.amount)||!ReadCurrencyField(row[3],d.map)||!ReadCurrencyField(row[4],d.x)||!ReadCurrencyField(row[5],d.y)||!ReadCurrencyField(row[6],d.z)||!ReadCurrencyField(row[7],d.createdAtMs)||!ReadCurrencyField(row[8],d.expiresAtMs)||!item::ValidCurrencyDropIntent(d)){valid=false;break;}drops.push_back(std::move(d));
        }
        return [valid,drops=std::move(drops)](){currencyRecoveryPending=false;if(!valid){LOG_ERROR("TypedMoney: currency ground recovery query failed");return;}for(const auto& d:drops)PublishTypedCurrencyDrop(d);};
    }))currencyRecoveryPending=false;
}
