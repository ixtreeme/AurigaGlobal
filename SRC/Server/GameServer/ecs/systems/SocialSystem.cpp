#include "TypedTrade.hpp"
#include "../../core/stdafx.h"
#include "PointSystem.hpp"
#include "PlayerRuntimeSystem.hpp"
#include "CombatSystem.hpp"

#include "SocialSystem.hpp"
#include "../../item/TypedPrivateShops.hpp"
#include "PlayerItemActions.hpp"

#include "../../combat/affect.h"
#include "../../entity/char.h"
#include "../../entity/char_manager.h"
#include "../../core/config.h"
#include "../../network/desc.h"
#include "../../network/desc_client.h"
#include "../../network/db.h"
#include "../../guild/guild.h"
#include "../../guild/guild_manager.h"
#include "../../world/war_map.h"
#include "../../core/log.h"
#include "../../social/marriage.h"
#include "../../social/wedding.h"
#include "../../core/packet.h"
#include "../../social/party.h"
#include "../../core/utils.h"
#include "../../quest/questmanager.h"
#include "../../social/banword.h"
#include "../../network/desc_client.h"
#include "../../network/db.h"
#include "../../core/log.h"
#include "../CharacterAccessors.hpp"
#include "../EntityFactory.hpp"
#include "../Registry.hpp"
#include "../components/dirty_components.hpp"
#include "../components/character_runtime_components.hpp"
#include "../components/social_components.hpp"
#include "../components/status_components.hpp"
#include "ViewSystem.hpp"
#include "MountSystem.hpp"
#include "AffectSystem.hpp"
#include "PlayerItemActions.hpp"
#include "SessionSystem.hpp"
#include "ChatSystem.hpp"
#include "NetworkSyncSystem.hpp"
#include <Core/Logging.hpp>

namespace ecs::SocialSystem {

entt::entity GetParty(entt::entity e)
{
    return PartySystem::GetCharacterParty(e);
}

CGuild* GetGuild(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return nullptr;

    const auto* refs = g_registry.try_get<ecs::SocialRefs>(e);
    if (!refs || !refs->guild || refs->guildId == 0)
        return nullptr;

    // A disbanded guild is deleted; the manager map is the liveness check. The
    // lookup uses the id stored at Set time, so a member that still holds the
    // pointer never dereferences freed memory to find its key.
    if (CGuildManager::instance().FindGuild(refs->guildId) != refs->guild)
        return nullptr;

    return refs->guild;
}

// The dungeon this character is counted against. CHARACTER::m_pkDungeon held
// it and DungeonMembership::dungeon was written by one quest binding alone, so
// every reader of the component but that one saw nothing. One home now, as a
// validated entity handle; the bookkeeping lives in DungeonSystem.
void SetDungeon(entt::entity e, entt::entity pkDungeon)
{
    DungeonSystem::SetMemberDungeon(e, pkDungeon);
}

entt::entity GetDungeon(entt::entity e)
{
    return DungeonSystem::GetMemberDungeon(e);
}

// The membership is only valid while the character is on the dungeon's map.
// Legacy cleared it at entity destruction alone, so an ex-member stayed counted
// and a one-member set could destroy an instance under the rest of the party.
void ClearDungeonIfOtherMap(entt::entity e, int32_t mapIndex)
{
    DungeonSystem::ClearMemberDungeonIfOtherMap(e, mapIndex);
}

void SetWarMap(entt::entity e, entt::entity warMap) { WarMapSystem::SetMemberMap(e, warMap); }

// Who this character is married to, while both are online. CHARACTER held it
// in m_pkChrMarried and MarriageState::partner was written by nothing, which
// is what left pc_is_engaged answering no for everybody.
void SetMarryPartner(entt::entity e, entt::entity partner)
{
    if (e == entt::null || !g_registry.valid(e))
        return;

    auto& marriageState = g_registry.get_or_emplace<ecs::MarriageState>(e);
    marriageState.partner =
        partner != entt::null && g_registry.valid(partner) ? partner : entt::null;

    g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

entt::entity GetMarryPartner(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return entt::null;

    const auto* marriageState = g_registry.try_get<ecs::MarriageState>(e);
    if (!marriageState || marriageState->partner == entt::null ||
        !g_registry.valid(marriageState->partner))
        return entt::null;

    return marriageState->partner;
}

// The wedding map relation is owned by the wedding system; this is the
// existing session-facing entry point over it.
void SetWeddingMap(entt::entity e, entt::entity pMap)
{
    marriage::WeddingSystem::SetMemberMap(e, pMap);
}

entt::entity GetWeddingMap(entt::entity e)
{
    return marriage::WeddingSystem::GetMemberMap(e);
}

entt::entity GetWarMap(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return entt::null;

    const auto* membership = g_registry.try_get<ecs::DungeonMembership>(e);
    return membership && WarMapSystem::IsValid(membership->warMap) ? membership->warMap : entt::null;
}



// When this character last opened a personal shop. The warp block reads it
// to stop a player from shopping and then jumping away.
int GetMyShopTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return 0;
    const auto* warp = g_registry.try_get<ecs::WarpBlockState>(e);
    return warp ? warp->myShopTime : 0;
}

void SetMyShopTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::WarpBlockState>(e).myShopTime = thecore_pulse();
    g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

// When this character last refined. Like the shop time above, it blocks a
// warp for a moment so the trade cannot be escaped mid-way.
// When the safebox was last loaded; the warp block reads it like the shop
// and refine times beside it.
int GetSafeboxLoadTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return 0;
    const auto* warp = g_registry.try_get<ecs::WarpBlockState>(e);
    return warp ? warp->safeboxLoadTime : 0;
}

void SetSafeboxLoadTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::WarpBlockState>(e).safeboxLoadTime = thecore_pulse();
    g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

int GetRefineTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return 0;
    const auto* warp = g_registry.try_get<ecs::WarpBlockState>(e);
    return warp ? warp->refineTime : 0;
}

void SetRefineTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::WarpBlockState>(e).refineTime = thecore_pulse();
    g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

// The guild behind the refine NPC this character is standing at, if any. A
// guild smith charges differently from the town one.




int GetLastBuyTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return 0;
    const auto* timers = g_registry.try_get<ecs::ShopTimers>(e);
    return timers ? timers->lastBuyPulse : 0;
}

void SetLastBuyTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::ShopTimers>(e).lastBuyPulse = thecore_pulse();
}

uint32_t GetLastBuySellTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return 0;
    const auto* timers = g_registry.try_get<ecs::ShopTimers>(e);
    return timers ? timers->lastBuySellTime : 0;
}

void SetLastBuySellTime(entt::entity e, uint32_t when)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::ShopTimers>(e).lastBuySellTime = when;
}

entt::entity GetShop(entt::entity e)
{
	if (e == entt::null || !g_registry.valid(e))
		return entt::null;
	const auto* state = g_registry.try_get<ecs::ShopState>(e);
	if (!state || state->currentShop == entt::null)
		return entt::null;
	return ShopSystem::IsValid(state->currentShop) ? state->currentShop : entt::null;
}

bool GetNoOpenedShop(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return false;
    const auto* shop = g_registry.try_get<ecs::ShopState>(e);
    return shop && shop->noOpenedShop;
}

void SetNoOpenedShop(entt::entity e, bool value)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::ShopState>(e).noOpenedShop = value;
}

bool GetKasmirPaket(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return false;
    const auto* shop = g_registry.try_get<ecs::ShopState>(e);
    return shop && shop->kasmirPaket;
}

void SetKasmirPaket(entt::entity e, bool value)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::ShopState>(e).kasmirPaket = value;
}

// Opening and closing a personal shop. m_pkMyShop and m_bKasmirPaketBaslik
// were a mirror of ShopState::myShop and ::kasmirTitle, which the bodies
// also wrote; the shop sign had the same shape and was fixed with them.




entt::entity GetMyShop(entt::entity e)
{
	if (e == entt::null || !g_registry.valid(e))
		return entt::null;
	const auto* state = g_registry.try_get<ecs::ShopState>(e);
	if (!state || state->myShop == entt::null)
		return entt::null;
	return ShopSystem::IsValid(state->myShop) ? state->myShop : entt::null;
}

entt::entity GetShopOwner(entt::entity e)
{
	if (e == entt::null || !g_registry.valid(e))
		return entt::null;
	const auto* state = g_registry.try_get<ecs::ShopState>(e);
	return state && state->shopOwner != entt::null && g_registry.valid(state->shopOwner)
		? state->shopOwner : entt::null;
}

void SetShopOwner(entt::entity e, entt::entity owner)
{
	if (e == entt::null || !g_registry.valid(e))
		return;
	auto& state = g_registry.get_or_emplace<ecs::ShopState>(e);
	state.shopOwner = owner != entt::null && g_registry.valid(owner) ? owner : entt::null;
	g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

void SetShop(entt::entity e, entt::entity shop)
{
	if (e == entt::null || !g_registry.valid(e))
		return;
	if (shop != entt::null && !ShopSystem::IsValid(shop))
		shop = entt::null;
	auto& state = g_registry.get_or_emplace<ecs::ShopState>(e);
	state.currentShop = shop;
	auto& flags = g_registry.get_or_emplace<ecs::CharacterRuntimeFlagsComponent>(e);
	if (shop != entt::null)
		SET_BIT(flags.instantFlag, INSTANT_FLAG_SHOP);
	else
	{
		REMOVE_BIT(flags.instantFlag, INSTANT_FLAG_SHOP);
		state.shopOwner = entt::null;
	}
	g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

entt::entity GetPartyLeader(entt::entity e)
{
    const entt::entity party = GetParty(e);
    return party != entt::null ? PartySystem::GetLeader(party) : entt::null;
}

void ForEachNearPartyMember(entt::entity e, const std::function<void(entt::entity)>& visitor)
{
    const entt::entity party = GetParty(e);

    if (party != entt::null)
    {
        auto walk = [&visitor](entt::entity member) { visitor(member); };
        PartySystem::ForEachNearMember(party, walk);
    }
}

void ForEachOnlinePartyMember(entt::entity e, const std::function<void(entt::entity)>& visitor)
{
    const entt::entity party = GetParty(e);

    if (party != entt::null)
    {
        auto walk = [&visitor](entt::entity member) { visitor(member); };
        PartySystem::ForEachOnlineMember(party, walk);
    }
}

void ForEachPartyMemberOnMap(entt::entity e, int32_t mapIndex,
    const std::function<void(entt::entity)>& visitor)
{
    const entt::entity party = GetParty(e);

    if (party != entt::null)
    {
        auto walk = [&visitor](entt::entity member) { visitor(member); };
        PartySystem::ForEachOnMapMember(party, walk, mapIndex);
    }
}

// The five minute wait between guild deposits. CHARACTER::m_deposit_pulse and
// GuildDepositState::nextAllowedPulse were two counters for one rule: the mine
// wrote the component, the guild window wrote the field, and neither could see
// the other's, so alternating the two entry points skipped the wait entirely.
bool CanDeposit(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return false;

    const auto* state = g_registry.try_get<ecs::GuildDepositState>(e);
    return !state || state->nextAllowedPulse == 0 ||
        state->nextAllowedPulse < thecore_pulse();
}

void UpdateDepositPulse(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;

    auto& state = g_registry.get_or_emplace<ecs::GuildDepositState>(e);
    state.nextAllowedPulse = thecore_pulse() + PASSES_PER_SEC(60 * 5);
    g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

bool DepositGuildMoney(entt::entity character, CGuild& guild, int64_t gold)
{
    if (!CanDeposit(character))
    {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 493, "");
#endif
        return false;
    }

    if (gold <= 0 || ecs::PointSystem::GetGold(character) < gold)
        return false;

    ecs::PointSystem::Change(character, POINT_GOLD, -gold);

    TPacketGDGuildMoney packet{};
    packet.dwGuild = guild.GetID();
    packet.iGold = gold;
    db_clientdesc->DBPacket(
        HEADER_GD_GUILD_DEPOSIT_MONEY, 0, &packet, sizeof(packet));

    char hint[65];
    snprintf(hint, sizeof(hint), "%u %s", guild.GetID(), guild.GetName());
    LogManager::instance().CharLog(
        character, static_cast<uint32_t>(std::min<int64_t>(gold, UINT32_MAX)), "GUILD_DEPOSIT", hint);
    UpdateDepositPulse(character);

    LOG_INFO("GUILD: DEPOSIT {}:{} player {}[{}] gold {}",
        guild.GetName(), guild.GetID(),
        ecs::PlayerRuntime::GetName(character).data(),
        ecs::PlayerRuntime::GetPlayerID(character), gold);
    return true;
}

} // namespace ecs::SocialSystem

namespace ecs::SocialSystem {

// The party this character belongs to. CHARACTER::m_pkParty, SocialRefs::party
// and PartyMembership::party were three copies of it, kept level only because
// this one setter wrote all three. The party itself is now an entity; a stale
// handle reads as null.
void SetParty(entt::entity e, entt::entity pkParty)
{
    if (e == entt::null || !g_registry.valid(e))
        return;

    if (pkParty != entt::null && !PartySystem::IsValid(pkParty))
        pkParty = entt::null;

    auto& refs = g_registry.get_or_emplace<ecs::SocialRefs>(e);
    const entt::entity previous = refs.party;

    if (pkParty == previous)
        return;

    if (pkParty != entt::null && previous != entt::null)
        LOG_ERROR("{} is trying to reassigning party (current {}, new party {})",
            ecs::PlayerRuntime::GetName(e).data(),
            static_cast<uint32_t>(previous),
            static_cast<uint32_t>(pkParty));

    LOG_TRACE("PARTY set to {}", static_cast<uint32_t>(pkParty));

    const bool isPC = ecs::PlayerRuntime::IsPC(e);

#ifdef ENABLE_BUG_FIXES
    if (GetDungeon(e) != entt::null && isPC && pkParty == entt::null)
        SetDungeon(e, entt::null);
#endif



    refs.party = pkParty;

    if (isPC)
    {
        if (auto* status = g_registry.try_get<ecs::StatusFlags>(e))
        {
            status->isPartyState = (pkParty != entt::null);
            g_registry.emplace_or_replace<ecs::DirtyTag>(e);
        }

        NetworkSyncSystem::UpdatePacket(e);
    }
}

// The guild, in the same shape: three copies, one setter.
void SetGuild(entt::entity e, CGuild* pGuild)
{
    if (e == entt::null || !g_registry.valid(e))
        return;

    auto& refs = g_registry.get_or_emplace<ecs::SocialRefs>(e);
    if (refs.guild == pGuild && refs.guildId == (pGuild ? pGuild->GetID() : 0))
        return;

    refs.guild = pGuild;
    refs.guildId = pGuild ? pGuild->GetID() : 0;
    NetworkSyncSystem::UpdatePacket(e);
}

} // namespace ecs::SocialSystem

struct TPartyJoinEventInfo : ecs::timers::Data
{
    uint32_t dwGuestPID;
    uint32_t dwLeaderPID;
    entt::entity guest{entt::null}, leader{entt::null};

    TPartyJoinEventInfo()
        : dwGuestPID(0)
        , dwLeaderPID(0)
    {
    }
};

int32_t party_request_event(ecs::timers::Context event, int32_t processing_time)
{
    TPartyJoinEventInfo* info = dynamic_cast<TPartyJoinEventInfo*>(event.Info());

    if (info == nullptr)
    {
        LOG_ERROR("party_request_event> <Factor> Null pointer");
        return 0;
    }

    const entt::entity guest = CHARACTER_MANAGER::instance().FindEntityByPID(info->dwGuestPID);

    auto* invitations = ecs::IsCharacter(guest) && guest == info->guest ? g_registry.try_get<ecs::PartyInvitations>(guest) : nullptr;
    if (!ecs::timers::Valid(event.handle) || !invitations || invitations->requestEvent != event.handle || invitations->requestLeader != info->leader) return 0;
    invitations->requestEvent = {};
    invitations->requestLeader = entt::null;
    LOG_INFO("PartyRequestEvent {}", ecs::PlayerRuntime::GetName(guest).data());
    ecs::ChatSystem::Send(guest, CHAT_TYPE_COMMAND, "PartyRequestDenied");

    return 0;
}

bool ecs::SocialSystem::RequestToParty(entt::entity e, entt::entity leaderEntity)
{
    if (!ecs::IsCharacter(e))
        return false;

    entt::entity leader = ecs::PlayerRuntime::IsValid(leaderEntity) ? leaderEntity : entt::null;
    const entt::entity leaderParty = ecs::SocialSystem::GetParty(leaderEntity);
    if (leaderParty != entt::null)
        leader = PartySystem::GetLeader(leaderParty);

    if (leader == entt::null)
    {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 488, "");
#endif
        return false;
    }

    if (const auto* invitations = g_registry.try_get<ecs::PartyInvitations>(e); invitations && invitations->requestEvent)
        return false;

    if (!ecs::PlayerRuntime::GetDesc(e) || !ecs::PlayerRuntime::IsPC(leaderEntity))
        return false;

    if (ecs::PlayerRuntime::IsBlockMode(leader, BLOCK_PARTY_REQUEST))
        return false;

    ecs::SocialSystem::PartyJoinErrCode errcode = ecs::SocialSystem::IsPartyJoinableCondition(leaderEntity, e);

    switch (errcode)
    {
    case ecs::SocialSystem::PERR_NONE:
        break;

    case ecs::SocialSystem::PERR_SERVER:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 208, "");
#endif
        return false;

    case ecs::SocialSystem::PERR_DUNGEON:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 200, "");
#endif
        return false;
    case ecs::SocialSystem::PERR_OBSERVER:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 195, "");
#endif
        return false;

    case ecs::SocialSystem::PERR_LVBOUNDARY:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 194, "");
#endif
        return false;

    case ecs::SocialSystem::PERR_LOWLEVEL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 214, "");
#endif
        return false;

    case ecs::SocialSystem::PERR_HILEVEL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 214, "");
#endif
        return false;

    case ecs::SocialSystem::PERR_ALREADYJOIN:
        return false;

    case ecs::SocialSystem::PERR_PARTYISFULL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 199, "");
#endif
        return false;

    default:
        LOG_ERROR("Do not process party join error({})", errcode);
        return false;
    }

    auto info = ecs::timers::MakeData<TPartyJoinEventInfo>();

    info->dwGuestPID = ecs::PlayerRuntime::GetPlayerID(e);
    info->dwLeaderPID = ecs::PlayerRuntime::GetPlayerID(leaderEntity);
    info->guest = e; info->leader = leaderEntity;
    auto task = ecs::timers::Schedule(party_request_event, std::move(info), PASSES_PER_SEC(10));
    if (!task || !ecs::IsCharacter(e) || !ecs::IsCharacter(leaderEntity)) { ecs::timers::Cancel(task); return false; }
    g_registry.get_or_emplace<ecs::PartyInvitations>(e);
    auto* invitations = g_registry.valid(e) ? g_registry.try_get<ecs::PartyInvitations>(e) : nullptr;
    if (!invitations || invitations->requestEvent) { ecs::timers::Cancel(task); return false; }
    invitations->requestLeader = leaderEntity;
    invitations->requestEvent = task;

    ecs::ChatSystem::Send(leaderEntity, CHAT_TYPE_COMMAND, "PartyRequest %u", ecs::PlayerRuntime::GetPacketVID(e));
#ifdef TEXTS_IMPROVEMENT
    ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 106, "%s", ecs::PlayerRuntime::GetName(leaderEntity).data());
#endif
    return true;
}

void ecs::SocialSystem::DenyToParty(entt::entity e, entt::entity memberEntity)
{
    if (!ecs::IsCharacter(e) || !ecs::IsCharacter(memberEntity))
        return;

    auto* memberInvitations = g_registry.try_get<ecs::PartyInvitations>(memberEntity);

    LOG_INFO("DenyToParty {} member {} {}", ecs::PlayerRuntime::GetName(e), ecs::PlayerRuntime::GetName(memberEntity), memberInvitations ? memberInvitations->requestEvent.serial : 0);

    if (!memberInvitations || !memberInvitations->requestEvent)
        return;

    if (!ecs::timers::Valid(memberInvitations->requestEvent) || memberInvitations->requestLeader != e) return;
    auto request = std::exchange(memberInvitations->requestEvent, {});
    memberInvitations->requestLeader = entt::null;
    ecs::timers::Cancel(request);
    if (!ecs::IsCharacter(e) || !ecs::IsCharacter(memberEntity)) return;

    ecs::ChatSystem::Send(memberEntity, CHAT_TYPE_COMMAND, "PartyRequestDenied");
}

void ecs::SocialSystem::AcceptToParty(entt::entity e, entt::entity memberEntity)
{
    if (!ecs::IsCharacter(e) || !ecs::IsCharacter(memberEntity))
        return;

    auto* memberInvitations = g_registry.try_get<ecs::PartyInvitations>(memberEntity);

    LOG_INFO("AcceptToParty {} member {} {}", ecs::PlayerRuntime::GetName(e), ecs::PlayerRuntime::GetName(memberEntity), memberInvitations ? memberInvitations->requestEvent.serial : 0);

    if (!memberInvitations || !memberInvitations->requestEvent)
        return;

    if (!ecs::timers::Valid(memberInvitations->requestEvent) || memberInvitations->requestLeader != e) return;
    auto request = std::exchange(memberInvitations->requestEvent, {});
    memberInvitations->requestLeader = entt::null;
    ecs::timers::Cancel(request);
    if (!ecs::IsCharacter(e) || !ecs::IsCharacter(memberEntity)) return;

    const entt::entity party = ecs::SocialSystem::GetParty(e);

    if (party != entt::null)
    {
        if (ecs::PlayerRuntime::GetPlayerID(e) != PartySystem::GetLeaderPID(party))
            return;

        ecs::SocialSystem::PartyJoinErrCode errcode = ecs::SocialSystem::IsPartyJoinableCondition(e, memberEntity);
        switch (errcode)
        {
        case ecs::SocialSystem::PERR_NONE: ecs::SocialSystem::PartyJoin(memberEntity, e); return;
        case ecs::SocialSystem::PERR_SERVER:
#ifdef TEXTS_IMPROVEMENT
            ecs::ChatSystem::SendNew(memberEntity, CHAT_TYPE_INFO, 208, "");
#endif
            break;
        case ecs::SocialSystem::PERR_DUNGEON:
#ifdef TEXTS_IMPROVEMENT
            ecs::ChatSystem::SendNew(memberEntity, CHAT_TYPE_INFO, 200, "");
#endif
            break;
        case ecs::SocialSystem::PERR_OBSERVER:
#ifdef TEXTS_IMPROVEMENT
            ecs::ChatSystem::SendNew(memberEntity, CHAT_TYPE_INFO, 195, "");
#endif
            break;
        case ecs::SocialSystem::PERR_LOWLEVEL:
        case ecs::SocialSystem::PERR_LVBOUNDARY:
#ifdef TEXTS_IMPROVEMENT
            ecs::ChatSystem::SendNew(memberEntity, CHAT_TYPE_INFO, 194, "");
#endif
            break;
        case ecs::SocialSystem::PERR_HILEVEL:
#ifdef TEXTS_IMPROVEMENT
            ecs::ChatSystem::SendNew(memberEntity, CHAT_TYPE_INFO, 214, "");
#endif
            break;
        case ecs::SocialSystem::PERR_ALREADYJOIN:
            break;
        case ecs::SocialSystem::PERR_PARTYISFULL:
        {
#ifdef TEXTS_IMPROVEMENT
            ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 199, "");
            ecs::ChatSystem::SendNew(memberEntity, CHAT_TYPE_INFO, 220, "");
#endif
            break;
        }
        default:
            LOG_ERROR("Do not process party join error({})", errcode);
        }
    }

    ecs::ChatSystem::Send(memberEntity, CHAT_TYPE_COMMAND, "PartyRequestDenied");
}

int32_t party_invite_event(ecs::timers::Context event, int32_t processing_time)
{
    TPartyJoinEventInfo* pInfo = dynamic_cast<TPartyJoinEventInfo*>(event.Info());

    if (pInfo == nullptr)
    {
        LOG_ERROR("party_invite_event> <Factor> Null pointer");
        return 0;
    }

    const entt::entity inviter = CHARACTER_MANAGER::instance().FindEntityByPID(pInfo->dwLeaderPID);

    const auto* invitations = ecs::IsCharacter(inviter) && inviter == pInfo->leader ? g_registry.try_get<ecs::PartyInvitations>(inviter) : nullptr;
    if (!ecs::timers::Valid(event.handle) || !invitations) return 0;
    const auto found = invitations->inviteEvents.find(pInfo->dwGuestPID);
    if (found == invitations->inviteEvents.end() || found->second != event.handle) return 0;
    LOG_INFO("PartyInviteEvent {}", ecs::PlayerRuntime::GetName(inviter).data());
    ecs::SocialSystem::PartyInviteDeny(inviter, pInfo->dwGuestPID);

    return 0;
}

void ecs::SocialSystem::PartyInvite(entt::entity e, entt::entity invitee)
{
    if (!ecs::IsCharacter(e))
        return;

    const entt::entity inviteParty = ecs::SocialSystem::GetParty(e);

    if (inviteParty != entt::null && PartySystem::GetLeaderPID(inviteParty) != ecs::PlayerRuntime::GetPlayerID(e))
    {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 218, "");
#endif
        return;
    }
    else if (ecs::PlayerRuntime::IsBlockMode(invitee, BLOCK_PARTY_INVITE))
    {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 192, "%s", ecs::PlayerRuntime::GetName(invitee).data());
#endif
        return;
    }

#ifdef ENABLE_PVP_ADVANCED
    else if ((ecs::PlayerRuntime::GetDuelOption(e, "BlockParty")))
    {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 516, "");
#endif
        return;
    }

    else if ((ecs::PlayerRuntime::GetDuelOption(invitee, "BlockParty")))
    {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 517, "%s", ecs::PlayerRuntime::GetName(invitee).data());
#endif
        return;
    }
#endif

    ecs::SocialSystem::PartyJoinErrCode errcode = ecs::SocialSystem::IsPartyJoinableCondition(e, invitee);

    switch (errcode)
    {
    case ecs::SocialSystem::PERR_NONE:
        break;

    case ecs::SocialSystem::PERR_SERVER:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 208, "");
#endif
        return;
    case ecs::SocialSystem::PERR_DUNGEON:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 200, "");
#endif
        return;
    case ecs::SocialSystem::PERR_OBSERVER:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 195, "");
#endif
        return;
    case ecs::SocialSystem::PERR_LVBOUNDARY:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 194, "");
#endif
        return;
    case ecs::SocialSystem::PERR_LOWLEVEL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 214, "");
#endif
        return;
    case ecs::SocialSystem::PERR_HILEVEL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 214, "");
#endif
        return;
    case ecs::SocialSystem::PERR_ALREADYJOIN:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 210, "%s", ecs::PlayerRuntime::GetName(invitee).data());
#endif
        return;
    case ecs::SocialSystem::PERR_PARTYISFULL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 199, "");
#endif
        return;
    default:
        LOG_ERROR("Do not process party join error({})", errcode);
        return;
    }

    if (const auto* invitations = g_registry.try_get<ecs::PartyInvitations>(e);
        invitations && invitations->inviteEvents.contains(ecs::PlayerRuntime::GetPlayerID(invitee)))
        return;

    auto info = ecs::timers::MakeData<TPartyJoinEventInfo>();

    info->dwGuestPID = ecs::PlayerRuntime::GetPlayerID(invitee);
    info->dwLeaderPID = ecs::PlayerRuntime::GetPlayerID(e);
    info->guest = invitee; info->leader = e;
    const auto pid = info->dwGuestPID;
    auto task = ecs::timers::Schedule(party_invite_event, std::move(info), PASSES_PER_SEC(10));
    if (!task || !ecs::IsCharacter(e) || !ecs::IsCharacter(invitee)) { ecs::timers::Cancel(task); return; }
    g_registry.get_or_emplace<ecs::PartyInvitations>(e);
    auto* invitations = g_registry.valid(e) ? g_registry.try_get<ecs::PartyInvitations>(e) : nullptr;
    if (!invitations || !invitations->inviteEvents.emplace(pid, task).second) { ecs::timers::Cancel(task); return; }

    TPacketGCPartyInvite p;
    p.header = HEADER_GC_PARTY_INVITE;
    p.leader_vid = ecs::PlayerRuntime::GetPacketVID(e);
    ecs::PlayerRuntime::GetDesc(invitee)->Packet(&p, sizeof(p));
}

void ecs::SocialSystem::PartyInviteAccept(entt::entity e, entt::entity invitee)
{
    if (!ecs::IsCharacter(e))
        return;

    auto* invitations = g_registry.try_get<ecs::PartyInvitations>(e);
    if (!invitations || !invitations->inviteEvents.contains(ecs::PlayerRuntime::GetPlayerID(invitee)))
    {
        LOG_INFO("PartyInviteAccept from not invited character({})", ecs::PlayerRuntime::GetName(invitee).data());
        return;
    }

    const auto itFind = invitations->inviteEvents.find(ecs::PlayerRuntime::GetPlayerID(invitee));
    auto task = itFind->second;
    invitations->inviteEvents.erase(itFind);
    ecs::timers::Cancel(task);
    if (!ecs::IsCharacter(e)) return;

    const entt::entity acceptParty = ecs::SocialSystem::GetParty(e);

    if (acceptParty != entt::null && PartySystem::GetLeaderPID(acceptParty) != ecs::PlayerRuntime::GetPlayerID(e))
    {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 218, "");
#endif
        return;
    }

    ecs::SocialSystem::PartyJoinErrCode errcode = ecs::SocialSystem::IsPartyJoinableMutableCondition(e, invitee);

    switch (errcode)
    {
    case ecs::SocialSystem::PERR_NONE:
        break;
    case ecs::SocialSystem::PERR_SERVER:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 208, "");
#endif
        return;
    case ecs::SocialSystem::PERR_DUNGEON:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 201, "");
#endif
        return;
    case ecs::SocialSystem::PERR_OBSERVER:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 195, "");
#endif
        return;
    case ecs::SocialSystem::PERR_LVBOUNDARY:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 194, "");
#endif
        return;
    case ecs::SocialSystem::PERR_LOWLEVEL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 214, "");
#endif
        return;
    case ecs::SocialSystem::PERR_HILEVEL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 214, "");
#endif
        return;
    case ecs::SocialSystem::PERR_ALREADYJOIN:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 212, "");
#endif
        return;
    case ecs::SocialSystem::PERR_PARTYISFULL:
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 199, "");
        ecs::ChatSystem::SendNew(invitee, CHAT_TYPE_INFO, 220, "");
#endif
        return;
    default:
        LOG_ERROR("ignore party join error({})", errcode);
        return;
    }

    if (ecs::SocialSystem::GetParty(e) != entt::null)
        ecs::SocialSystem::PartyJoin(invitee, e);
    else
    {
        const entt::entity pParty = CPartyManager::instance().CreateParty(e);

        PartySystem::Join(pParty, ecs::PlayerRuntime::GetPlayerID(invitee));
        PartySystem::Link(pParty, invitee);
        PartySystem::SendPartyInfoAllToOne(pParty, e);
    }
}

void ecs::SocialSystem::PartyInviteDeny(entt::entity e, uint32_t dwPID)
{
    if (!ecs::IsCharacter(e))
        return;

    auto* invitations = g_registry.try_get<ecs::PartyInvitations>(e);
    if (!invitations || !invitations->inviteEvents.contains(dwPID))
    {
        LOG_INFO("PartyInviteDeny to not exist event(inviter PID: {}, invitee PID: {})", ecs::PlayerRuntime::GetPlayerID(e), dwPID);
        return;
    }

    const auto itFind = invitations->inviteEvents.find(dwPID);
    auto task = itFind->second;
    invitations->inviteEvents.erase(itFind);
    ecs::timers::Cancel(task);
    if (!ecs::IsCharacter(e)) return;
#ifdef TEXTS_IMPROVEMENT
    const entt::entity pchInvitee = CHARACTER_MANAGER::instance().FindEntityByPID(dwPID);
    if (pchInvitee != entt::null) {
        ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 192, "%s", ecs::PlayerRuntime::GetName(pchInvitee).data());
    }
#endif
}

void ecs::SocialSystem::CancelPartyRequest(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;

    if (auto* invitations = g_registry.try_get<ecs::PartyInvitations>(e)) {
        auto task = std::exchange(invitations->requestEvent, {});
        invitations->requestLeader = entt::null;
        ecs::timers::Cancel(task);
    }
}

void ecs::SocialSystem::PartyJoin(entt::entity guest, entt::entity leader)
{
    const entt::entity party = ecs::SocialSystem::GetParty(leader);

    if (party != entt::null) {
#ifdef TEXTS_IMPROVEMENT
        ecs::ChatSystem::SendNew(leader, CHAT_TYPE_INFO, 1249, "%s", ecs::PlayerRuntime::GetName(guest).data());
        ecs::ChatSystem::SendNew(guest, CHAT_TYPE_INFO, 193, "%s", ecs::PlayerRuntime::GetName(leader).data());
#endif
        PartySystem::Join(party, ecs::PlayerRuntime::GetPlayerID(guest));
        PartySystem::Link(party, guest);
    }
}

ecs::SocialSystem::PartyJoinErrCode ecs::SocialSystem::IsPartyJoinableCondition(const entt::entity leader, const entt::entity guest)
{
    return IsPartyJoinableMutableCondition(leader, guest);
}

static bool __party_can_join_by_level(entt::entity leader, entt::entity guest)
{
    int level_limit = 50;
    return (abs(ecs::PointSystem::GetLevel(leader) - ecs::PointSystem::GetLevel(guest)) <= level_limit);
}

ecs::SocialSystem::PartyJoinErrCode ecs::SocialSystem::IsPartyJoinableMutableCondition(const entt::entity leader, const entt::entity guest)
{
    if (!CPartyManager::instance().IsEnablePCParty())
        return PERR_SERVER;
    else if (ecs::SocialSystem::GetDungeon(leader) != entt::null)
        return PERR_DUNGEON;
    else if (ecs::PlayerRuntime::IsObserverMode(guest))
        return PERR_OBSERVER;
    else if (false == __party_can_join_by_level(
		leader, guest))
        return PERR_LVBOUNDARY;
    else if (ecs::SocialSystem::GetParty(guest) != entt::null)
        return PERR_ALREADYJOIN;
    else if (ecs::SocialSystem::GetParty(leader) != entt::null)
    {
        if (PartySystem::GetMemberCount(ecs::SocialSystem::GetParty(leader)) == PARTY_MAX_MEMBER)
            return PERR_PARTYISFULL;
    }

    return PERR_NONE;
}



// ForEachMemberPtr handed this a null pointer for every member not linked to a
// character, and it dereferenced it; the online walk skips those members.
struct FFindReviver
{
    void operator()(entt::entity member)
    {
        if (!ecs::PlayerRuntime::IsMonster(member))
            return;

        if (ecs::PlayerRuntime::IsReviver(member) && reviver != member && !CombatSystem::IsDead(member))
        {
            const TMobTable* mobTable = ecs::PlayerRuntime::GetMobTable(member);
            if (mobTable && number(1, 100) <= mobTable->bRevivePoint)
            {
                HasReviver = true;
                reviver = member;
            }
        }
    }

    entt::entity reviver { entt::null };
    bool HasReviver { false };
};

namespace ecs::SocialSystem {

// Whether a reviver mob stands in this one's party.
bool HasReviverInParty(entt::entity e)
{
    const entt::entity party = GetParty(e);
    if (party == entt::null)
        return false;

    if (PartySystem::GetMemberCount(party) == 1)
        return false;

    FFindReviver f;
    PartySystem::ForEachOnlineMember(party, f);
    return f.HasReviver;
}

void SendGuildName(entt::entity viewer, CGuild* pGuild)
{
    if (nullptr == pGuild || viewer == entt::null || !g_registry.valid(viewer))
        return;

    LPDESC desc = ecs::PlayerRuntime::GetDesc(viewer);
    if (nullptr == desc)
        return;

    auto& known = g_registry.get_or_emplace<ecs::KnownGuilds>(viewer);
    if (!known.ids.insert(pGuild->GetID()).second)
        return;  // already sent to this viewer

    TPacketGCGuildName pack = {};

    pack.header = HEADER_GC_GUILD;
    pack.subheader = GUILD_SUBHEADER_GC_GUILD_NAME;
    pack.size = sizeof(TPacketGCGuildName);
    pack.guildID = pGuild->GetID();
    memcpy(pack.guildName, pGuild->GetName(), GUILD_NAME_MAX_LEN);
#ifdef ENABLE_GUILD_RENEWAL_BY_RAZOR93
    pack.guildLevel = pGuild->GetLevel();
#endif

    desc->Packet(&pack, sizeof(pack));
}

} // namespace ecs::SocialSystem


namespace ecs::SocialSystem {
void CloseMyShop(entt::entity e) { CloseTypedPrivateShop(e); }
}

namespace ecs::SocialSystem { bool HasExchange(entt::entity e) { return g_registry.valid(e) && g_registry.all_of<ecs::TypedTradeActive>(e); } }
