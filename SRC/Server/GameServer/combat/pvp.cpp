#include "stdafx.h"
#include <Core/Logging.hpp>
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/AffectSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/QuestSystem.hpp"
#include "../ecs/systems/MountSystem.hpp"
#include "../ecs/systems/NetworkSyncSystem.hpp"
#include "../item/TypedEquipmentView.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "constants.h"
#include "pvp.h"
#include "crc32.h"
#include "packet.h"
#include "desc.h"
#include "desc_manager.h"
#include "char_interface.hpp"
#include "char_manager.h"
#include "config.h"
#include "../ecs/services/MapWorld.hpp"
#include "buffer_manager.h"
#include "locale_service.h"
#include "../ecs/CharacterAccessors.hpp"
#include <fmt/format.h>

#ifdef ENABLE_PVP_ADVANCED
	#include "affect.h"
	#include "party.h"
	#include "guild.h"
	#include "skill.h"
#ifdef __PET_SYSTEM__
	#include "PetSystem.h"
#endif
#endif

using namespace std;

#ifdef ENABLE_PVP_ADVANCED

struct TPVPDuelEventInfo : ecs::timers::Data
{
	entt::entity ch { entt::null };
	entt::entity victim { entt::null };
	uint32_t crc{};
	uint8_t state;

	TPVPDuelEventInfo() : ch(), victim(), state(0) {}
};

struct TPVPCheckDisconnect : ecs::timers::Data
{
	entt::entity ch { entt::null };
	entt::entity victim { entt::null };

	TPVPCheckDisconnect() : ch(), victim() {}
};

static ecs::timers::Handle m_pCheckDisconnect = nullptr;

int32_t pvp_check_disconnect(ecs::timers::Context event, int32_t processing_time)
{
	if (!event || !ecs::timers::Valid(event.handle))
		return 0;

	if (event.Info() == nullptr)
		return 0;

	TPVPCheckDisconnect* info = dynamic_cast<TPVPCheckDisconnect*>(event.Info());

	if (info == nullptr)
	{
		LOG_ERROR("disconnect_event> <Factor> Null pointer");
		return 0;
	}

	const entt::entity characterA = ecs::IsCharacter(info->ch) ? info->ch : entt::null;
	const entt::entity characterB = ecs::IsCharacter(info->victim) ? info->victim : entt::null;
    const auto current = [&] { return ecs::timers::Valid(event.handle) && m_pCheckDisconnect == event.handle &&
        (characterA == entt::null || ecs::IsCharacter(characterA)) && (characterB == entt::null || ecs::IsCharacter(characterB)); };
    if (!current()) return 0;

	if (characterA == entt::null && characterB == entt::null)
	{
		return 0;
	}

	if (characterA == entt::null)
	{
		const char* szTableStaticPvP[] = {BLOCK_CHANGEITEM, BLOCK_BUFF, BLOCK_POTION, BLOCK_RIDE, BLOCK_PET, BLOCK_POLY, BLOCK_PARTY, BLOCK_EXCHANGE_, BET_WINNER, CHECK_IS_FIGHT};

		int betMoney = ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[8]);

		if (betMoney > 0)
		{
			ecs::PointSystem::Change(characterB, POINT_GOLD, betMoney, true);
			if (!current()) return 0;
#ifdef TEXTS_IMPROVEMENT
			ecs::ChatSystem::SendNew(characterB, CHAT_TYPE_INFO, 514, "");
            if (!current()) return 0;
#endif
		}

		char buf[CHAT_MAX_LEN + 1];
		snprintf(buf, sizeof(buf), "BINARY_Duel_Delete");
		ecs::ChatSystem::Send(characterB, CHAT_TYPE_COMMAND, "%s", buf);
		if (!current()) return 0;

		for (unsigned int i = 0; i < _countof(szTableStaticPvP); i++) {
			ecs::QuestSystem::SetFlag(characterB, szTableStaticPvP[i], 0);
			if (!current()) return 0;
		}

#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(characterB, CHAT_TYPE_INFO, 513, "");
        if (!current()) return 0;
#endif
		if (m_pCheckDisconnect == event.handle) ecs::timers::Cancel(&m_pCheckDisconnect);
		return 0;
	}

	if (characterB == entt::null)
	{
		const char* szTableStaticPvP[] = {BLOCK_CHANGEITEM, BLOCK_BUFF, BLOCK_POTION, BLOCK_RIDE, BLOCK_PET, BLOCK_POLY, BLOCK_PARTY, BLOCK_EXCHANGE_, BET_WINNER, CHECK_IS_FIGHT};

		int betMoney = ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[8]);

		if (betMoney > 0)
		{
			ecs::PointSystem::Change(characterA, POINT_GOLD, betMoney, true);
			if (!current()) return 0;
#ifdef TEXTS_IMPROVEMENT
			ecs::ChatSystem::SendNew(characterA, CHAT_TYPE_INFO, 514, "");
            if (!current()) return 0;
#endif
		}

		char buf[CHAT_MAX_LEN + 1];
		snprintf(buf, sizeof(buf), "BINARY_Duel_Delete");
		ecs::ChatSystem::Send(characterA, CHAT_TYPE_COMMAND, "%s", buf);
		if (!current()) return 0;

		for (unsigned int i = 0; i < _countof(szTableStaticPvP); i++) {
			ecs::QuestSystem::SetFlag(characterA, szTableStaticPvP[i], 0);
			if (!current()) return 0;
		}

#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(characterA, CHAT_TYPE_INFO, 513, "");
        if (!current()) return 0;
#endif
		if (m_pCheckDisconnect == event.handle) ecs::timers::Cancel(&m_pCheckDisconnect);
		return 0;
	}

	return PASSES_PER_SEC(1);
}

int32_t pvp_duel_counter(ecs::timers::Context event, int32_t processing_time)
{

	if (!event || !ecs::timers::Valid(event.handle))
		return 0;

	if (event.Info() == nullptr)
		return 0;

	TPVPDuelEventInfo* info = dynamic_cast<TPVPDuelEventInfo*>(event.Info());

	if (info == nullptr)
	{
		LOG_ERROR("ready_to_start_event> <Factor> Null pointer");
		return 0;
	}

    const auto owner = [&]() -> CPVP* {
        if (!ecs::timers::Valid(event.handle)) return nullptr;
        auto* duel = CPVPManager::instance().Find(info->crc);
        return duel && duel->OwnsDuelTimer(event.handle) ? duel : nullptr;
    };
	const entt::entity characterA = ecs::IsCharacter(info->ch) ? info->ch : entt::null;
	const entt::entity characterB = ecs::IsCharacter(info->victim) ? info->victim : entt::null;

	if (characterA == entt::null)
	{
		LOG_ERROR("Duel: Duel start event info is null.");
		return 0;
	}

	if (characterB == entt::null)
	{
		LOG_ERROR("Duel: Duel start event info is null.");
		return 0;
	}

    const auto current = [&] { return owner() && ecs::IsCharacter(characterA) && ecs::IsCharacter(characterB); };
    if (!current()) return 0;
	switch (info->state)
	{
		case 0:
		{
			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterA, "D:/ymir work/ui/game/pvp_advanced/3.mse");
			if (!current()) return 0;
			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterB, "D:/ymir work/ui/game/pvp_advanced/3.mse");
			if (!current()) return 0;

			info->state++;
			return PASSES_PER_SEC(1); break;
		}
		case 1:
		{
			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterA, "D:/ymir work/ui/game/pvp_advanced/2.mse");
			if (!current()) return 0;
			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterB, "D:/ymir work/ui/game/pvp_advanced/2.mse");
			if (!current()) return 0;
			info->state++;
			return PASSES_PER_SEC(1);
			break;
		}
		case 2:
		{
			if ((ecs::PlayerRuntime::GetDuelOption(characterA, "BlockParty")) && (ecs::PlayerRuntime::GetDuelOption(characterB, "BlockParty")))
			{
				const entt::entity chParty = ecs::SocialSystem::GetParty(characterA);
				const entt::entity victimParty = ecs::SocialSystem::GetParty(characterB);

				if (chParty != entt::null)
					PartySystem::Quit(chParty, (ecs::PlayerRuntime::GetPlayerID(characterA)));
				if (!current()) return 0;

				if (victimParty != entt::null)
					PartySystem::Quit(victimParty, (ecs::PlayerRuntime::GetPlayerID(characterB)));
				if (!current()) return 0;
			}

			if ((ecs::PlayerRuntime::GetDuelOption(characterA, "BlockPet")) && (ecs::PlayerRuntime::GetDuelOption(characterB, "BlockPet")))
			{
#ifdef __PET_SYSTEM__
				PetSystem::UnsummonAll(characterA);
				if (!current()) return 0;
				PetSystem::UnsummonAll(characterB);
				if (!current()) return 0;
#endif
			}

			if ((ecs::PlayerRuntime::GetDuelOption(characterA, "BlockPoly")) && (ecs::PlayerRuntime::GetDuelOption(characterB, "BlockPoly")))
			{
				if (AffectSystem::IsPolymorphed(characterA)) {
					AffectSystem::SetPolymorph(characterA, 0);
					if (!current()) return 0;
					AffectSystem::RemoveAffect(characterA, AFFECT_POLYMORPH);
					if (!current()) return 0;
				}

				if (AffectSystem::IsPolymorphed(characterB)) {
					AffectSystem::SetPolymorph(characterB, 0);
					if (!current()) return 0;
					AffectSystem::RemoveAffect(characterB, AFFECT_POLYMORPH);
					if (!current()) return 0;
				}
			}

			if ((ecs::PlayerRuntime::GetDuelOption(characterA, "BlockRide")) && (ecs::PlayerRuntime::GetDuelOption(characterB, "BlockRide")))
			{
				if (AffectSystem::FindAffect(characterA, AFFECT_MOUNT)) {
					AffectSystem::RemoveAffect(characterA, AFFECT_MOUNT);
					if (!current()) return 0;
					AffectSystem::RemoveAffect(characterA, AFFECT_MOUNT_BONUS);
					if (!current()) return 0;
					MountSystem::SetMountVnum(characterA, 0);
					if (!current()) return 0;
				}

				if (AffectSystem::FindAffect(characterB, AFFECT_MOUNT)) {
					AffectSystem::RemoveAffect(characterB, AFFECT_MOUNT);
					if (!current()) return 0;
					AffectSystem::RemoveAffect(characterB, AFFECT_MOUNT_BONUS);
					if (!current()) return 0;
					MountSystem::SetMountVnum(characterB, 0);
					if (!current()) return 0;
				}

				if (MountSystem::IsHorseRiding(characterA))
					MountSystem::StopRiding(characterA);
				if (!current()) return 0;

				if (MountSystem::IsHorseRiding(characterB))
					MountSystem::StopRiding(characterB);
				if (!current()) return 0;

				if (MountSystem::GetSummonedHorse(characterA) != entt::null)
					MountSystem::SummonHorse(characterA, false);
				if (!current()) return 0;

				if (MountSystem::GetSummonedHorse(characterB) != entt::null)
					MountSystem::SummonHorse(characterB, false);
				if (!current()) return 0;
			}

			int m_nTableSkill[] = {94,95,96,109,110,111};

			for (unsigned int i = 0; i < _countof(m_nTableSkill); i++)
			{
				if ((ecs::PlayerRuntime::GetDuelOption(characterA, "BlockBuff")) && (ecs::PlayerRuntime::GetDuelOption(characterB, "BlockBuff")))
				{
					if (ecs::PlayerRuntime::GetJob(characterA) != JOB_SHAMAN)
						AffectSystem::RemoveAffect(characterA, m_nTableSkill[i]);
					if (!current()) return 0;

					if (ecs::PlayerRuntime::GetJob(characterB) != JOB_SHAMAN)
						AffectSystem::RemoveAffect(characterB, m_nTableSkill[i]);
					if (!current()) return 0;
				}
			}

			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterA, "D:/ymir work/ui/game/pvp_advanced/1.mse");
			if (!current()) return 0;
			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterB, "D:/ymir work/ui/game/pvp_advanced/1.mse");
			if (!current()) return 0;

			info->state++;
			return PASSES_PER_SEC(1);
			break;
		}
		case 3:
		{
			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterA, "D:/ymir work/ui/game/pvp_advanced/go.mse");
			if (!current()) return 0;
			NetworkSyncSystem::BroadcastSpecificEffect(g_registry, characterB, "D:/ymir work/ui/game/pvp_advanced/go.mse");
			if (!current()) return 0;

			info->state++;
			return PASSES_PER_SEC(1);
			break;
		}
		case 4:
		{
			const char* szTableStaticPvP[] = {BLOCK_CHANGEITEM, BLOCK_BUFF, BLOCK_POTION, BLOCK_RIDE, BLOCK_PET, BLOCK_POLY, BLOCK_PARTY, BLOCK_EXCHANGE_, BET_WINNER, CHECK_IS_FIGHT};

			const char* chA_Name = ecs::PlayerRuntime::GetName(characterA).data();
			const char* chB_Name = ecs::PlayerRuntime::GetName(characterB).data();

			int chA_Level = (ecs::PointSystem::GetLevel(characterA));
			int chB_Level = (ecs::PointSystem::GetLevel(characterB));

			uint32_t chA_Race = (ecs::PlayerRuntime::GetRaceNum(characterA));
			uint32_t chB_Race = (ecs::PlayerRuntime::GetRaceNum(characterB));

			int64_t chA_[] = {(ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[0])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[1])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[2])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[3])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[4])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[5])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[6])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[7])), (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[8]))};
			int64_t chB_[] = {(ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[0])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[1])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[2])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[3])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[4])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[5])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[6])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[7])), (ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[8]))};

			const auto chACommand = fmt::format("BINARY_Duel_LiveInterface {} {} {} {} {} {} {} {} {} {} {} {}", chB_Name, chB_Level, chB_Race, chA_[0], chA_[1], chA_[2], chA_[3], chA_[4], chA_[5], chA_[6], chA_[7], chA_[8]);
			const auto chBCommand = fmt::format("BINARY_Duel_LiveInterface {} {} {} {} {} {} {} {} {} {} {} {}", chA_Name, chA_Level, chA_Race, chB_[0], chB_[1], chB_[2], chB_[3], chB_[4], chB_[5], chB_[6], chB_[7], chB_[8]);

			ecs::ChatSystem::Send(characterA, CHAT_TYPE_COMMAND, "%s", chACommand.c_str());
			if (!current()) return 0;
			ecs::ChatSystem::Send(characterB, CHAT_TYPE_COMMAND, "%s", chBCommand.c_str());
			if (!current()) return 0;

			ecs::PlayerRuntime::SetHP(characterA, ecs::PointSystem::GetMaxHP(characterA));
			if (!current()) return 0;
			ecs::PlayerRuntime::SetHP(characterB, ecs::PointSystem::GetMaxHP(characterB));
			if (!current()) return 0;

			owner()->Packet();
			return 0;
			break;
		}
		default:
		{
			return 0;
			break;
		}
	}
}
#endif

CPVP::CPVP(uint32_t dwPID1, uint32_t dwPID2)
{
	if (dwPID1 > dwPID2)
	{
		m_players[0].dwPID = dwPID1;
		m_players[1].dwPID = dwPID2;
		m_players[0].bAgree = true;
	}
	else
	{
		m_players[0].dwPID = dwPID2;
		m_players[1].dwPID = dwPID1;
		m_players[1].bAgree = true;
	}

	uint32_t adwID[2];
	adwID[0] = m_players[0].dwPID;
	adwID[1] = m_players[1].dwPID;
	m_dwCRC = GetFastHash((const char *) &adwID, 8);
	m_bRevenge = false;

	SetLastFightTime();
}

CPVP::CPVP(CPVP & k)
{
	m_players[0] = k.m_players[0];
	m_players[1] = k.m_players[1];

	m_dwCRC = k.m_dwCRC;
	m_bRevenge = k.m_bRevenge;

	SetLastFightTime();
}

CPVP::~CPVP()
{
#ifdef ENABLE_PVP_ADVANCED
    ecs::timers::Cancel(m_pAdvancedDuelTimer);
#endif
}

void CPVP::Packet(bool bDelete)
{
	if (!m_players[0].dwVID || !m_players[1].dwVID)
	{
		if (bDelete)
			LOG_ERROR("null vid when removing {} {}", m_players[0].dwVID, m_players[0].dwVID);

		return;
	}

	TPacketGCPVP pack;

	pack.bHeader = HEADER_GC_PVP;

	if (bDelete)
	{
		pack.bMode = PVP_MODE_NONE;
		pack.dwVIDSrc = m_players[0].dwVID;
		pack.dwVIDDst = m_players[1].dwVID;
	}
	else if (IsFight())
	{
		pack.bMode = PVP_MODE_FIGHT;
		pack.dwVIDSrc = m_players[0].dwVID;
		pack.dwVIDDst = m_players[1].dwVID;
	}
	else
	{
		pack.bMode = m_bRevenge ? PVP_MODE_REVENGE : PVP_MODE_AGREE;

		if (m_players[0].bAgree)
		{
			pack.dwVIDSrc = m_players[0].dwVID;
			pack.dwVIDDst = m_players[1].dwVID;
		}
		else
		{
			pack.dwVIDSrc = m_players[1].dwVID;
			pack.dwVIDDst = m_players[0].dwVID;
		}
	}

	const DESC_MANAGER::DESC_SET & c_rSet = DESC_MANAGER::instance().GetClientSet();
	DESC_MANAGER::DESC_SET::const_iterator it = c_rSet.begin();

	while (it != c_rSet.end())
	{
		LPDESC d = *it++;

		if (d->IsPhase(PHASE_GAME) || d->IsPhase(PHASE_DEAD))
			d->Packet(&pack, sizeof(pack));
	}
}

bool CPVP::Agree(uint32_t dwPID)
{

	m_players[m_players[0].dwPID != dwPID ? 1 : 0].bAgree = true;

#ifdef ENABLE_PVP_ADVANCED
	if (IsFight())
	{
		if (m_pAdvancedDuelTimer != nullptr)
		{
			ecs::timers::Cancel(&m_pAdvancedDuelTimer);
		}

		if (m_pCheckDisconnect != nullptr)
		{
			ecs::timers::Cancel(&m_pCheckDisconnect);
		}

		const entt::entity characterA = CHARACTER_MANAGER::Instance().FindEntityByPID(dwPID);
		const entt::entity characterB = CHARACTER_MANAGER::Instance().FindEntityByPID(m_players[m_players[0].dwPID != dwPID ? 0 : 1].dwPID);
		if (!ecs::IsCharacter(characterA) || !ecs::IsCharacter(characterB)) {
			return false;
		}

		ecs::QuestSystem::SetFlag(characterA, "pvp.timed", 0);
		ecs::QuestSystem::SetFlag(characterB, "pvp.timed", 0);
		const char* szTableStaticPvP[] = {BLOCK_CHANGEITEM, BLOCK_BUFF, BLOCK_POTION, BLOCK_RIDE, BLOCK_PET, BLOCK_POLY, BLOCK_PARTY, BLOCK_EXCHANGE_, BET_WINNER, CHECK_IS_FIGHT};

		if (ecs::QuestSystem::GetFlag(characterA, szTableStaticPvP[9]) != 1 && ecs::QuestSystem::GetFlag(characterB, szTableStaticPvP[9]) != 1)
		{
			ecs::PlayerRuntime::SetDuelOption(characterA, "IsFight", 1);
			ecs::PlayerRuntime::SetDuelOption(characterB, "IsFight", 1);
		}

		{
			auto info = ecs::timers::MakeData<TPVPDuelEventInfo>();
			info->ch = characterA;
			info->victim = characterB;
			info->state = 0;
			info->crc = GetCRC();

			m_pAdvancedDuelTimer = ecs::timers::Schedule(pvp_duel_counter, std::move(info), PASSES_PER_SEC(1));
		}

		{
			auto info = ecs::timers::MakeData<TPVPCheckDisconnect>();
			info->ch = characterA;
			info->victim = characterB;

			m_pCheckDisconnect = ecs::timers::Schedule(pvp_check_disconnect, std::move(info), PASSES_PER_SEC(1));
		}

		return true;
	}
#else
	if (IsFight())
	{
		Packet();
		return true;
	}
#endif

	return false;
}

bool CPVP::IsFight()
{
	return (m_players[0].bAgree == m_players[1].bAgree) && m_players[0].bAgree;
}

void CPVP::Win(uint32_t dwPID)
{
	int iSlot = m_players[0].dwPID != dwPID ? 1 : 0;

	m_bRevenge = true;

	m_players[iSlot].bAgree = true;
	m_players[!iSlot].bCanRevenge = true;
	m_players[!iSlot].bAgree = false;

	Packet();
}

bool CPVP::CanRevenge(uint32_t dwPID)
{
	return m_players[m_players[0].dwPID != dwPID ? 1 : 0].bCanRevenge;
}

void CPVP::SetVID(uint32_t dwPID, uint32_t dwVID)
{
	if (m_players[0].dwPID == dwPID)
		m_players[0].dwVID = dwVID;
	else
		m_players[1].dwVID = dwVID;
}

void CPVP::SetLastFightTime()
{
	m_dwLastFightTime = get_dword_time();
}

uint32_t CPVP::GetLastFightTime()
{
	return m_dwLastFightTime;
}

CPVPManager::CPVPManager()
{
}

CPVPManager::~CPVPManager()
{
}

#ifdef ENABLE_PVP_ADVANCED
void RemoveStateFull(entt::entity character)
{
	if (ecs::IsCharacter(character))
	{
		const char* szTableStaticPvP[] = {BLOCK_CHANGEITEM, BLOCK_BUFF, BLOCK_POTION, BLOCK_RIDE, BLOCK_PET, BLOCK_POLY, BLOCK_PARTY, BLOCK_EXCHANGE_, BET_WINNER, CHECK_IS_FIGHT};

		for (unsigned int i = 0; i < _countof(szTableStaticPvP); i++)
		{
			char buf[CHAT_MAX_LEN + 1];
			snprintf(buf, sizeof(buf), "BINARY_Duel_Delete");

			ecs::ChatSystem::Send(character, CHAT_TYPE_COMMAND, "%s", buf);
			ecs::QuestSystem::SetFlag(character, szTableStaticPvP[i], 0);
		}
	}
}

void CPVPManager::Decline(entt::entity character, entt::entity victim)
{
	if (ecs::IsCharacter(character) && ecs::IsCharacter(victim))
	{
		RemoveStateFull(character);
		RemoveStateFull(victim);
	}

	CPVPSetMap::iterator it = m_map_pkPVPSetByID.find((ecs::PlayerRuntime::GetPlayerID(character)));

	if (it == m_map_pkPVPSetByID.end())
		return;

	//bool found = false;

	std::unordered_set<CPVP*>::iterator it2 = it->second.begin();

	while (it2 != it->second.end()) {
		CPVP * pkPVP = *it2++;
		uint32_t dwCompanionPID;

		if (pkPVP->m_players[0].dwPID == (ecs::PlayerRuntime::GetPlayerID(character)))
			dwCompanionPID = pkPVP->m_players[1].dwPID;
		else
			dwCompanionPID = pkPVP->m_players[0].dwPID;

		if (dwCompanionPID == (ecs::PlayerRuntime::GetPlayerID(victim)))
		{
			if (pkPVP->IsFight())
			{
#ifdef TEXTS_IMPROVEMENT
				ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 511, "");
#endif
				return;
			}

			pkPVP->Packet(true);
			// Delete frees pkPVP, so the timestamp write must happen first.
			pkPVP->SetLastFightTime();
			Delete(pkPVP);
			//found = true;

			RemoveStateFull(character);
			RemoveStateFull(victim);
#ifdef TEXTS_IMPROVEMENT
			ecs::ChatSystem::SendNew(victim, CHAT_TYPE_INFO, 512, "%s", ecs::PlayerRuntime::GetName(character).data());
#endif
		}
	}
}
#endif

void CPVPManager::Insert(entt::entity character, entt::entity victim)
{
	if (CombatSystem::IsDead(character) || CombatSystem::IsDead(victim))
		return;

	CPVP kPVP((ecs::PlayerRuntime::GetPlayerID(character)), (ecs::PlayerRuntime::GetPlayerID(victim)));

	CPVP * pkPVP;

	if ((pkPVP = Find(kPVP.m_dwCRC)))
	{
#ifdef TEXTS_IMPROVEMENT
		if (pkPVP->Agree((ecs::PlayerRuntime::GetPlayerID(character)))) {
			ecs::ChatSystem::SendNew(victim, CHAT_TYPE_INFO, 115, "%s", ecs::PlayerRuntime::GetName(character).data());
			ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 115, "%s", ecs::PlayerRuntime::GetName(victim).data());
		}
#endif
		return;
	}

	pkPVP = new CPVP(kPVP);

	pkPVP->SetVID((ecs::PlayerRuntime::GetPlayerID(character)), ecs::PlayerRuntime::GetPacketVID(character));
	pkPVP->SetVID((ecs::PlayerRuntime::GetPlayerID(victim)), ecs::PlayerRuntime::GetPacketVID(victim));

	m_map_pkPVP.insert(map<uint32_t, CPVP *>::value_type(pkPVP->m_dwCRC, pkPVP));

	m_map_pkPVPSetByID[(ecs::PlayerRuntime::GetPlayerID(character))].insert(pkPVP);
	m_map_pkPVPSetByID[(ecs::PlayerRuntime::GetPlayerID(victim))].insert(pkPVP);

	pkPVP->Packet();

#ifdef TEXTS_IMPROVEMENT
	ecs::ChatSystem::SendNew(victim, CHAT_TYPE_INFO, 17, "%s", ecs::PlayerRuntime::GetName(character).data());
	ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 118, "%s", ecs::PlayerRuntime::GetName(victim).data());
#endif

	// NOTIFY_PVP_MESSAGE
	LPDESC pkVictimDesc = ecs::PlayerRuntime::GetDesc(victim);
#ifdef ENABLE_PVP_ADVANCED
	if (pkVictimDesc)
	{
		const char* szTableStaticPvP[] = {BLOCK_CHANGEITEM, BLOCK_BUFF, BLOCK_POTION, BLOCK_RIDE, BLOCK_PET, BLOCK_POLY, BLOCK_PARTY, BLOCK_EXCHANGE_, BET_WINNER, CHECK_IS_FIGHT};

		int64_t mTable[] = {(ecs::QuestSystem::GetFlag(character, szTableStaticPvP[0])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[1])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[2])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[3])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[4])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[5])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[6])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[7])), (ecs::QuestSystem::GetFlag(character, szTableStaticPvP[8]))};

		CGuild * g = ecs::SocialSystem::GetGuild(character);

		const char* m_Name = ecs::PlayerRuntime::GetName(character).data();
		const char* m_GuildName = "-";

		const auto m_Vid = ecs::PlayerRuntime::GetPacketVID(character);
		int m_Level = (ecs::PointSystem::GetLevel(character));
		const auto m_PlayTime = ecs::PointSystem::GetReal(character, POINT_PLAYTIME);
		const int64_t m_MaxHP = static_cast<int64_t>(ecs::PointSystem::GetMaxHP(character));
		const int64_t m_MaxSP = static_cast<int64_t>(ecs::PointSystem::GetMaxSP(character));
		const auto PVP_BLOCK_VIEW_EQUIPMENT = ecs::QuestSystem::GetFlag(character, BLOCK_EQUIPMENT_);

		uint32_t m_Race = (ecs::PlayerRuntime::GetRaceNum(character));

		const auto command = fmt::format("BINARY_Duel_Request {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {}", m_Vid, m_Name, g ? g->GetName() : m_GuildName, m_Level, m_Race, m_PlayTime, m_MaxHP, m_MaxSP, mTable[0], mTable[1], mTable[2], mTable[3], mTable[4], mTable[5], mTable[6], mTable[7], mTable[8]);
		ecs::ChatSystem::Send(victim, CHAT_TYPE_COMMAND, "%s", command.c_str());

		if (PVP_BLOCK_VIEW_EQUIPMENT < 1)
			SendTypedEquipmentView(character, victim, EquipmentViewContext::Duel);
	}
}
#endif

#ifdef ENABLE_NEWSTUFF
bool CPVPManager::IsFighting(uint32_t dwPID)
{
	CPVPSetMap::iterator it = m_map_pkPVPSetByID.find(dwPID);

	if (it == m_map_pkPVPSetByID.end())
		return false;

	std::unordered_set<CPVP*>::iterator it2 = it->second.begin();

	while (it2 != it->second.end())
	{
		CPVP * pkPVP = *it2++;
		if (pkPVP->IsFight())
			return true;
	}

	return false;
}
#endif

void CPVPManager::ConnectEx(entt::entity character, bool bDisconnect)
{
	const auto it = m_map_pkPVPSetByID.find((ecs::PlayerRuntime::GetPlayerID(character)));

	if (it == m_map_pkPVPSetByID.end())
		return;

	uint32_t dwVID = bDisconnect ? 0 : ecs::PlayerRuntime::GetPacketVID(character);

	auto it2 = it->second.begin();

	while (it2 != it->second.end())
	{
		CPVP * pkPVP = *it2++;
		pkPVP->SetVID((ecs::PlayerRuntime::GetPlayerID(character)), dwVID);
	}
}

void CPVPManager::Connect(entt::entity character)
{
	ConnectEx(character, false);
}

void CPVPManager::Disconnect(entt::entity character)
{
#ifdef ENABLE_PVP_ADVANCED
	const auto it = m_map_pkPVPSetByID.find((ecs::PlayerRuntime::GetPlayerID(character)));

	if (it == m_map_pkPVPSetByID.end())
		return;

	auto it2 = it->second.begin();

	while (it2 != it->second.end()) {
		CPVP * pkPVP = *it2++;
		pkPVP->Packet(true);
		Delete(pkPVP);
	}
#endif
}

void CPVPManager::GiveUp(entt::entity character, uint32_t dwKillerPID) // This method is calling from no where yet.
{
	CPVPSetMap::iterator it = m_map_pkPVPSetByID.find((ecs::PlayerRuntime::GetPlayerID(character)));

	if (it == m_map_pkPVPSetByID.end())
		return;

	LOG_INFO("PVPManager::Dead {}", (ecs::PlayerRuntime::GetPlayerID(character)));
	std::unordered_set<CPVP*>::iterator it2 = it->second.begin();

	while (it2 != it->second.end())
	{
		CPVP * pkPVP = *it2++;

		uint32_t dwCompanionPID;

		if (pkPVP->m_players[0].dwPID == (ecs::PlayerRuntime::GetPlayerID(character)))
			dwCompanionPID = pkPVP->m_players[1].dwPID;
		else
			dwCompanionPID = pkPVP->m_players[0].dwPID;

		if (dwCompanionPID != dwKillerPID)
			continue;

		pkPVP->SetVID((ecs::PlayerRuntime::GetPlayerID(character)), 0);

		m_map_pkPVPSetByID.erase(dwCompanionPID);

		it->second.erase(pkPVP);

		if (it->second.empty())
			m_map_pkPVPSetByID.erase(it);

		m_map_pkPVP.erase(pkPVP->m_dwCRC);

		pkPVP->Packet(true);
		delete pkPVP;
		break;
	}
}

bool CPVPManager::Dead(entt::entity character, uint32_t dwKillerPID)
{
	CPVPSetMap::iterator it = m_map_pkPVPSetByID.find((ecs::PlayerRuntime::GetPlayerID(character)));

	if (it == m_map_pkPVPSetByID.end())
		return false;

	bool found = false;

	LOG_INFO("PVPManager::Dead {}", (ecs::PlayerRuntime::GetPlayerID(character)));
	std::unordered_set<CPVP*>::iterator it2 = it->second.begin();

	while (it2 != it->second.end())
	{
		CPVP * pkPVP = *it2++;

		uint32_t dwCompanionPID;

		if (pkPVP->m_players[0].dwPID == (ecs::PlayerRuntime::GetPlayerID(character)))
			dwCompanionPID = pkPVP->m_players[1].dwPID;
		else
			dwCompanionPID = pkPVP->m_players[0].dwPID;

		if (dwCompanionPID == dwKillerPID)
		{
			if (pkPVP->IsFight())
			{
				pkPVP->SetLastFightTime();
#ifdef ENABLE_PVP_ADVANCED
				pkPVP->Packet(true);
				Delete(pkPVP);
#else
				pkPVP->Win(dwKillerPID);
#endif
				found = true;
				break;
			}
			else if (get_dword_time() - pkPVP->GetLastFightTime() <= 15000)
			{
				found = true;
				break;
			}
		}
	}

	return found;
}

bool CPVPManager::CanAttack(entt::entity character, entt::entity victim, bool bIsFarmMap)
{
	switch (ecs::PlayerRuntime::GetCharType(victim))
	{
		case CHAR_TYPE_NPC:
		case CHAR_TYPE_WARP:
		case CHAR_TYPE_GOTO:
			return false;
	}

	if (character == victim)
		return false;

	if (ecs::PlayerRuntime::IsNPC(victim) && ecs::PlayerRuntime::IsNPC(character) && !ecs::PlayerRuntime::IsGuardNPC(character))
		return false;
	// Non-PC combat stays allowed during the migration window.
	// The mount restriction below only gates PC-vs-PC combat.
	if (!(ecs::PlayerRuntime::IsPC(victim)) || !(ecs::PlayerRuntime::IsPC(character)))
		return true;
	if (MountSystem::IsHorseRiding(character))
	{
		if (MountSystem::GetHorseLevel(character) > 0 && 1 == MountSystem::GetHorseGrade(character))
			return false;
	}
	else
	{
		const uint32_t mountVnum = MountSystem::GetMountVnum(character);
		eMountType eIsMount = GetMountLevelByVnum(mountVnum, false);
		switch (eIsMount)
		{
			case MOUNT_TYPE_NONE:
			case MOUNT_TYPE_COMBAT:
			case MOUNT_TYPE_MILITARY:
				break;
			case MOUNT_TYPE_NORMAL:
			default:
				if (test_server)
					LOG_TRACE("CanUseSkill: Mount can't attack. vnum({}) type({})", mountVnum, static_cast<int>(eIsMount));
				return false;
				break;
		}
	}

	if (ecs::PlayerRuntime::IsObserverMode(victim) || ecs::PlayerRuntime::IsObserverMode(character))
		return false;

	{
		uint8_t bMapEmpire = ecs::MapWorld::instance().MapRuntime().Metadata().Empire(ecs::PlayerRuntime::GetMapIndex(character));

		if ( ((CombatSystem::GetPKMode(character) == PK_MODE_PROTECT) && ((ecs::PlayerRuntime::GetEmpire(character)) == bMapEmpire)) ||
				((CombatSystem::GetPKMode(victim) == PK_MODE_PROTECT) && ((ecs::PlayerRuntime::GetEmpire(victim)) == bMapEmpire)) )
		{
			return false;
		}
	}

	if ((ecs::PlayerRuntime::GetEmpire(character)) != (ecs::PlayerRuntime::GetEmpire(victim)))
	{
		// @warme005
		{
			if ( CombatSystem::GetPKMode(character) == PK_MODE_PROTECT || CombatSystem::GetPKMode(victim) == PK_MODE_PROTECT )
			{
				return false;


			}
		}

			if (bIsFarmMap == true)
				return false;
		return true;
	}

	bool beKillerMode = false;

	if (ecs::SocialSystem::GetParty(victim) != entt::null && ecs::SocialSystem::GetParty(victim) == ecs::SocialSystem::GetParty(character))
	{
		return false;
		// Cannot attack same party on any pvp model
	}
	else
	{
		if (CombatSystem::IsKillerMode(victim))
		{
			return true;
		}


		switch (CombatSystem::GetPKMode(character))
		{
			case PK_MODE_PEACE:
			case PK_MODE_REVENGE:
				// Cannot attack same guild
				if (ecs::SocialSystem::GetGuild(victim) && ecs::SocialSystem::GetGuild(victim) == ecs::SocialSystem::GetGuild(character))
					break;

				/*if (CombatSystem::GetPKMode(character) == PK_MODE_REVENGE)
				{
					if (CombatSystem::GetAlignment(character) < 0 && CombatSystem::GetAlignment(victim) >= 0)
					{
						CombatSystem::SetKillerMode(character, true);
						return true;
					}
					else if (CombatSystem::GetAlignment(character) >= 0 && CombatSystem::GetAlignment(victim) < 0)
						return true;
				}
				break;*/

			case PK_MODE_GUILD:
				// Same implementation from PK_MODE_FREE except for attacking same guild
				if (!ecs::SocialSystem::GetGuild(character) || (ecs::SocialSystem::GetGuild(victim) != ecs::SocialSystem::GetGuild(character)))
				{
					CombatSystem::SetKillerMode(character, true);
					return true;
				}
				break;

			case PK_MODE_FREE:

				CombatSystem::SetKillerMode(character, true);

				return true;
				break;
		}
	}

	CPVP kPVP((ecs::PlayerRuntime::GetPlayerID(character)), (ecs::PlayerRuntime::GetPlayerID(victim)));
	CPVP * pkPVP = Find(kPVP.m_dwCRC);

	if (!pkPVP || !pkPVP->IsFight())
	{
		if (beKillerMode)
			CombatSystem::SetKillerMode(character, true);

		return (beKillerMode);
	}

	pkPVP->SetLastFightTime();
	return true;
}

CPVP * CPVPManager::Find(uint32_t dwCRC)
{
	map<uint32_t, CPVP *>::iterator it = m_map_pkPVP.find(dwCRC);

	if (it == m_map_pkPVP.end())
		return nullptr;

	return it->second;
}

void CPVPManager::Delete(CPVP * pkPVP)
{
	map<uint32_t, CPVP *>::iterator it = m_map_pkPVP.find(pkPVP->m_dwCRC);

	if (it == m_map_pkPVP.end())
		return;

	m_map_pkPVP.erase(it);
	m_map_pkPVPSetByID[pkPVP->m_players[0].dwPID].erase(pkPVP);
	m_map_pkPVPSetByID[pkPVP->m_players[1].dwPID].erase(pkPVP);

	delete pkPVP;
}

void CPVPManager::SendList(LPDESC d)
{
	map<uint32_t, CPVP *>::iterator it = m_map_pkPVP.begin();

	uint32_t dwVID = ecs::PlayerRuntime::GetPacketVID(d->GetEntity());

	TPacketGCPVP pack;

	pack.bHeader = HEADER_GC_PVP;

	while (it != m_map_pkPVP.end())
	{
		CPVP * pkPVP = (it++)->second;

		if (!pkPVP->m_players[0].dwVID || !pkPVP->m_players[1].dwVID)
			continue;

		if (pkPVP->IsFight())
		{
			pack.bMode = PVP_MODE_FIGHT;
			pack.dwVIDSrc = pkPVP->m_players[0].dwVID;
			pack.dwVIDDst = pkPVP->m_players[1].dwVID;
		}
		else
		{
			pack.bMode = pkPVP->m_bRevenge ? PVP_MODE_REVENGE : PVP_MODE_AGREE;

			if (pkPVP->m_players[0].bAgree)
			{
				pack.dwVIDSrc = pkPVP->m_players[0].dwVID;
				pack.dwVIDDst = pkPVP->m_players[1].dwVID;
			}
			else
			{
				pack.dwVIDSrc = pkPVP->m_players[1].dwVID;
				pack.dwVIDDst = pkPVP->m_players[0].dwVID;
			}
		}

		d->Packet(&pack, sizeof(pack));
		LOG_TRACE("PVPManager::SendList {} {}", pack.dwVIDSrc, pack.dwVIDDst);

		if (pkPVP->m_players[0].dwVID == dwVID)
		{
			const entt::entity ch = CHARACTER_MANAGER::instance().FindEntity(pkPVP->m_players[1].dwVID);
			const entt::entity character = ch;
			if (ch != entt::null && ecs::PlayerRuntime::GetDesc(character))
			{
				LPDESC d = ecs::PlayerRuntime::GetDesc(character);
				d->Packet(&pack, sizeof(pack));
			}
		}
		else if (pkPVP->m_players[1].dwVID == dwVID)
		{
			const entt::entity ch = CHARACTER_MANAGER::instance().FindEntity(pkPVP->m_players[0].dwVID);
			const entt::entity character = ch;
			if (ch != entt::null && ecs::PlayerRuntime::GetDesc(character))
			{
				LPDESC d = ecs::PlayerRuntime::GetDesc(character);
				d->Packet(&pack, sizeof(pack));
			}
		}
	}
}

void CPVPManager::Process()
{
	map<uint32_t, CPVP *>::iterator it = m_map_pkPVP.begin();

	while (it != m_map_pkPVP.end())
	{
		CPVP * pvp = (it++)->second;

		if (get_dword_time() - pvp->GetLastFightTime() > 600000)
		{
			pvp->Packet(true);
			Delete(pvp);
		}
	}
}

