#include "stdafx.h"
#include "../ecs/services/MapInstanceService.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include <Core/Logging.hpp>
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/AffectSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/systems/QuestSystem.hpp"
#include "war_map.h"
#include "../ecs/services/MapWorld.hpp"
#include "char_interface.hpp"
#include "char_manager.h"
#include "affect.h"
#include "config.h"
#include "desc.h"
#include "desc_manager.h"
#include "guild_manager.h"
#include "buffer_manager.h"
#include "db.h"
#include "packet.h"
#include "locale_service.h"
#include "../ecs/EventDispatcher.hpp"
#include "../ecs/events.hpp"
#include "../ecs/EntityFactory.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/systems/CombatSystem.hpp"

// An armed event can fire after retirement and index reuse. Resolve its routing
// index through the manager, then require the captured instance generation.
EVENTINFO(war_map_info)
{
	int iStep;
	int32_t lMapIndex;
    ecs::map::MapHandle instance{};

	war_map_info()
	: iStep( 0 )
	, lMapIndex( 0 )
	{
	}
};

EVENTFUNC(war_begin_event)
{
	war_map_info* info = dynamic_cast<war_map_info*>( event->info );

	if ( info == nullptr)
	{
		LOG_ERROR("war_begin_event> <Factor> Null pointer");
		return 0;
	}

	CWarMap* pMap = CWarMapManager::instance().Find(info->lMapIndex);

	if (pMap == nullptr || pMap->InstanceHandle() != info->instance)
		return 0;

	pMap->CheckWarEnd();
	g_dispatcher.trigger(ecs::EvWarBegin { static_cast<uint32_t>(info->lMapIndex) });
	return PASSES_PER_SEC(10);
}

EVENTFUNC(war_end_event)
{
	war_map_info* info = dynamic_cast<war_map_info*>( event->info );

	if ( info == nullptr)
	{
		LOG_ERROR("war_end_event> <Factor> Null pointer");
		return 0;
	}

	CWarMap* pMap = CWarMapManager::instance().Find(info->lMapIndex);

	if (pMap == nullptr || pMap->InstanceHandle() != info->instance)
		return 0;

	if (info->iStep == 0)
	{
		++info->iStep;
		pMap->ExitAll();
		return PASSES_PER_SEC(5);
	}
	else
	{
		pMap->SetEndEvent(nullptr);
		g_dispatcher.trigger(ecs::EvWarEnd { static_cast<uint32_t>(info->lMapIndex) });
		CWarMapManager::instance().DestroyWarMap(pMap);
		return 0;
	}
}

EVENTFUNC(war_timeout_event)
{
	war_map_info* info = dynamic_cast<war_map_info*>( event->info );

	if ( info == nullptr)
	{
		LOG_ERROR("war_timeout_event> <Factor> Null pointer");
		return 0;
	}

	CWarMap* pMap = CWarMapManager::instance().Find(info->lMapIndex);

	if (pMap == nullptr || pMap->InstanceHandle() != info->instance)
		return 0;

	pMap->Timeout();
	g_dispatcher.trigger(ecs::EvWarTimeout { static_cast<uint32_t>(info->lMapIndex) });
	return 0;
}

void CWarMap::STeamData::Initialize()
{
	dwID = 0;
	pkGuild = nullptr;
	iMemberCount = 0;
	iUsePotionPrice = 0;
	iScore = 0;
	flag = entt::null;
	flagBase = entt::null;

	set_pidJoiner.clear();
}

CWarMap::CWarMap(ecs::map::PublishedMap instance, const TGuildWarInfo & r_info, TWarMapInfo * pkWarMapInfo, uint32_t dwGuildID1, uint32_t dwGuildID2)
{
	const auto lMapIndex = instance.index;
	m_kMapInfo = *pkWarMapInfo;
	m_kMapInfo.lMapIndex = instance.index;
	m_mapHandle = instance.map;

	memcpy(&m_WarInfo, &r_info, sizeof(TGuildWarInfo));

	m_TeamData[0].Initialize();
	m_TeamData[0].dwID = dwGuildID1;
	m_TeamData[0].pkGuild = CGuildManager::instance().TouchGuild(dwGuildID1);

	m_TeamData[1].Initialize();
	m_TeamData[1].dwID = dwGuildID2;
	m_TeamData[1].pkGuild = CGuildManager::instance().TouchGuild(dwGuildID2);
	m_iObserverCount = 0;

	war_map_info* info = AllocEventInfo<war_map_info>();
	info->lMapIndex = GetMapIndex();
    info->instance = m_mapHandle;

	SetBeginEvent(event_create(war_begin_event, info, PASSES_PER_SEC(60)));
	m_pkEndEvent = nullptr;
	m_pkTimeoutEvent = nullptr;
	m_pkResetFlagEvent = nullptr;
	m_bTimeout = false;
	m_dwStartTime = get_dword_time();
	m_bEnded = false;

	if (GetType() == WAR_MAP_TYPE_FLAG)
	{
		AddFlagBase(0);
		AddFlagBase(1);
		AddFlag(0);
		AddFlag(1);
	}
}

CWarMap::~CWarMap()
{
	event_cancel(&m_pkBeginEvent);
	event_cancel(&m_pkEndEvent);
	event_cancel(&m_pkTimeoutEvent);
	event_cancel(&m_pkResetFlagEvent);

	LOG_INFO("WarMap::~WarMap : map index {}", GetMapIndex());

	auto it = m_setMember.begin();

	while (it != m_setMember.end())
	{
		const entt::entity chEntity = *(it++);


		if (ecs::PlayerRuntime::GetDesc(chEntity))
		{
			LOG_INFO("WarMap::~WarMap : disconnecting {}", ecs::PlayerRuntime::GetName(chEntity).data());
			DESC_MANAGER::instance().DestroyDesc(ecs::PlayerRuntime::GetDesc(chEntity));
		}
	}

	m_setMember.clear();
}

void CWarMap::SetBeginEvent(LPEVENT pkEv)
{
	if (m_pkBeginEvent != nullptr) {
		event_cancel(&m_pkBeginEvent);
	}
	if (pkEv != nullptr) {
		m_pkBeginEvent = pkEv;
	}
}

void CWarMap::SetEndEvent(LPEVENT pkEv)
{
	if (m_pkEndEvent != nullptr) {
		event_cancel(&m_pkEndEvent);
	}
	if (pkEv != nullptr) {
		m_pkEndEvent = pkEv;
	}
}

void CWarMap::SetTimeoutEvent(LPEVENT pkEv)
{
	if (m_pkTimeoutEvent != nullptr) {
		event_cancel(&m_pkTimeoutEvent);
	}
	if (pkEv != nullptr) {
		m_pkTimeoutEvent = pkEv;
	}
}

void CWarMap::SetResetFlagEvent(LPEVENT pkEv)
{
	if (m_pkResetFlagEvent != nullptr) {
		event_cancel(&m_pkResetFlagEvent);
	}
	if (pkEv != nullptr) {
		m_pkResetFlagEvent = pkEv;
	}
}

bool CWarMap::GetTeamIndex(uint32_t dwGuildID, uint8_t & bIdx)
{
	if (m_TeamData[0].dwID == dwGuildID)
	{
		bIdx = 0;
		return true;
	}
	else if (m_TeamData[1].dwID == dwGuildID)
	{
		bIdx = 1;
		return true;
	}

	return false;
}

uint32_t CWarMap::GetGuildID(uint8_t bIdx)
{
	assert(bIdx < 2);
	return m_TeamData[bIdx].dwID;
}

CGuild * CWarMap::GetGuild(uint8_t bIdx)
{
	return m_TeamData[bIdx].pkGuild;
}

int32_t CWarMap::GetMapIndex()
{
	return m_kMapInfo.lMapIndex;
}

uint8_t CWarMap::GetType()
{
	return m_kMapInfo.bType;
}

uint32_t CWarMap::GetGuildOpponent(entt::entity ch)
{
	if (ecs::SocialSystem::GetGuild(ch))
	{
		uint32_t gid = ecs::SocialSystem::GetGuild(ch)->GetID();
		uint8_t idx;

		if (GetTeamIndex(gid, idx))
			return m_TeamData[!idx].dwID;
	}
	return 0;
}

uint32_t CWarMap::GetWinnerGuild()
{
	uint32_t win_gid = 0;

	if (m_TeamData[1].iScore > m_TeamData[0].iScore)
	{
		win_gid = m_TeamData[1].dwID;
	}
	else if (m_TeamData[0].iScore > m_TeamData[1].iScore)
	{
		win_gid = m_TeamData[0].dwID;
	}

	return (win_gid);
}



int CWarMap::STeamData::GetAccumulatedJoinerCount()
{
	return set_pidJoiner.size();
}

int CWarMap::STeamData::GetCurJointerCount()
{
	return iMemberCount;
}

void CWarMap::STeamData::AppendMember(entt::entity ch)
{
	set_pidJoiner.insert(ecs::PlayerRuntime::GetPlayerID(ch));
	++iMemberCount;
}

void CWarMap::STeamData::RemoveMember(entt::entity ch)
{
	--iMemberCount;
}


struct FSendUserCount
{
	char buf1[30];
	char buf2[128];

	FSendUserCount(uint32_t g1, int g1_count, uint32_t g2, int g2_count, int observer)
	{
		snprintf(buf1, sizeof(buf1), "ObserverCount %d", observer);
		snprintf(buf2, sizeof(buf2), "WarUC %u %d %u %d %d", g1, g1_count, g2, g2_count, observer);
	}

	void operator() (entt::entity chEntity)
	{
		ecs::ChatSystem::Send(chEntity, CHAT_TYPE_COMMAND, "%s", buf1);
		ecs::ChatSystem::Send(chEntity, CHAT_TYPE_COMMAND, "%s", buf2);
	}
};

void CWarMap::UpdateUserCount()
{
	FSendUserCount f(
			m_TeamData[0].dwID,
			m_TeamData[0].GetAccumulatedJoinerCount(),
			m_TeamData[1].dwID,
			m_TeamData[1].GetAccumulatedJoinerCount(),
			m_iObserverCount);

	std::for_each(m_setMember.begin(), m_setMember.end(), f);
}

void CWarMap::IncMember(entt::entity chEntity)
{
	if (!ecs::PlayerRuntime::IsPC(chEntity))
		return;

	LOG_TRACE("WarMap::IncMember");
	uint32_t gid = 0;

	if (ecs::SocialSystem::GetGuild(chEntity))
		gid = ecs::SocialSystem::GetGuild(chEntity)->GetID();

	bool isWarMember = ecs::QuestSystem::GetFlag(chEntity, "war.is_war_member") > 0 ? true : false;

	if (isWarMember && gid != m_TeamData[0].dwID && gid != m_TeamData[1].dwID)
	{
		ecs::QuestSystem::SetFlag(chEntity, "war.is_war_member", 0);
		isWarMember = false;
	}

	if (isWarMember)
	{
		if (gid == m_TeamData[0].dwID)
		{
			m_TeamData[0].AppendMember(chEntity);

		}
		else if (gid == m_TeamData[1].dwID)
		{
			m_TeamData[1].AppendMember(chEntity);

		}

		event_cancel(&m_pkTimeoutEvent);

		LOG_TRACE("WarMap +m {}(cur:{}, acc:{}) vs {}(cur:{}, acc:{})", m_TeamData[0].dwID, m_TeamData[0].GetCurJointerCount(), m_TeamData[0].GetAccumulatedJoinerCount(), m_TeamData[1].dwID, m_TeamData[1].GetCurJointerCount(), m_TeamData[1].GetAccumulatedJoinerCount());
	}
	else
	{
		++m_iObserverCount;
		LOG_TRACE("WarMap +o {}", m_iObserverCount);
		ecs::PlayerRuntime::SetObserverMode(chEntity, true);
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(chEntity, CHAT_TYPE_INFO, 255, "");
		ecs::ChatSystem::SendNew(chEntity, CHAT_TYPE_INFO, 448, "");
#endif
	}

	UpdateUserCount();

	m_setMember.insert(chEntity);

	LPDESC d = ecs::PlayerRuntime::GetDesc(chEntity);

	SendWarPacket(d);
	SendScorePacket(0, d);
	SendScorePacket(1, d);
}

void CWarMap::DecMember(entt::entity chEntity)
{
	if (!ecs::PlayerRuntime::IsPC(chEntity))
		return;

	LOG_TRACE("WarMap::DecMember");
	uint32_t gid = 0;

	if (ecs::SocialSystem::GetGuild(chEntity))
		gid = ecs::SocialSystem::GetGuild(chEntity)->GetID();

	if (!ecs::PlayerRuntime::IsObserverMode(chEntity))
	{
		if (gid == m_TeamData[0].dwID)
			m_TeamData[0].RemoveMember(chEntity);
		else if (gid == m_TeamData[1].dwID)
			m_TeamData[1].RemoveMember(chEntity);

		if (m_kMapInfo.bType == WAR_MAP_TYPE_FLAG)
		{
			CAffect * pkAff = AffectSystem::FindAffect(chEntity, AFFECT_WAR_FLAG);

			if (pkAff)
			{
				uint8_t idx;

				if (GetTeamIndex(pkAff->lApplyValue, idx))
					AddFlag(idx, ecs::PlayerRuntime::GetX(chEntity), ecs::PlayerRuntime::GetY(chEntity));

				AffectSystem::RemoveAffect(chEntity, AFFECT_WAR_FLAG);
			}
		}

		LOG_TRACE("WarMap -m {}(cur:{}, acc:{}) vs {}(cur:{}, acc:{})", m_TeamData[0].dwID, m_TeamData[0].GetCurJointerCount(), m_TeamData[0].GetAccumulatedJoinerCount(), m_TeamData[1].dwID, m_TeamData[1].GetCurJointerCount(), m_TeamData[1].GetAccumulatedJoinerCount());

		CheckWarEnd();
		ecs::QuestSystem::SetFlag(chEntity, "war.is_war_member", 0);
	}
	else
	{
		--m_iObserverCount;

		LOG_TRACE("WarMap -o {}", m_iObserverCount);
		ecs::PlayerRuntime::SetObserverMode(chEntity, false);
	}

	UpdateUserCount();

	m_setMember.erase(chEntity);
}

struct FExitGuildWar
{
	void operator() (entt::entity chEntity)
	{
		if (ecs::PlayerRuntime::IsPC(chEntity))
		{
			ecs::MovementSystem::ExitToSavedLocation(chEntity);
		}
	}
};

void CWarMap::ExitAll()
{
	FExitGuildWar f;
	std::for_each(m_setMember.begin(), m_setMember.end(), f);
}

void CWarMap::CheckWarEnd()
{
	if (m_bEnded)
		return;

	if (m_TeamData[0].iMemberCount == 0 || m_TeamData[1].iMemberCount == 0)
	{
		if (m_bTimeout)
			return;

		if (m_pkTimeoutEvent)
			return;

#ifdef TEXTS_IMPROVEMENT
		Notice(CHAT_TYPE_NOTICE, 701, "");
		Notice(CHAT_TYPE_NOTICE, 702, "");
#endif
		war_map_info* info = AllocEventInfo<war_map_info>();
		info->lMapIndex = GetMapIndex();
    info->instance = m_mapHandle;

		SetTimeoutEvent(event_create(war_timeout_event, info, PASSES_PER_SEC(60)));
	}
	else
		CheckScore();
}

int CWarMap::GetRewardGold(uint8_t bWinnerIdx)
{
	int iRewardGold = m_WarInfo.iWarPrice;
	iRewardGold += (m_TeamData[bWinnerIdx].iUsePotionPrice * m_WarInfo.iWinnerPotionRewardPctToWinner) / 100;
	iRewardGold += (m_TeamData[bWinnerIdx ? 0 : 1].iUsePotionPrice * m_WarInfo.iLoserPotionRewardPctToWinner) / 100;
	return iRewardGold;
}

void CWarMap::Draw()
{
	CGuildManager::instance().RequestWarOver(m_TeamData[0].dwID, m_TeamData[1].dwID, 0, 0);
}

void CWarMap::Timeout()
{
	SetTimeoutEvent(nullptr);

	if (m_bTimeout)
		return;

	if (m_bEnded)
		return;

	uint32_t dwWinner = 0;
	uint32_t dwLoser = 0;
	int iRewardGold = 0;

	if (get_dword_time() - m_dwStartTime < 60000 * 5)
	{
#ifdef TEXTS_IMPROVEMENT
		Notice(CHAT_TYPE_NOTICE, 703, "");
#endif
		dwWinner = 0;
		dwLoser = 0;
	}
	else
	{
		int iWinnerIdx = -1;

		if (m_TeamData[0].iMemberCount == 0)
			iWinnerIdx = 1;
		else if (m_TeamData[1].iMemberCount == 0)
			iWinnerIdx = 0;

		if (iWinnerIdx == -1)
		{
			dwWinner = GetWinnerGuild();

			if (dwWinner == m_TeamData[0].dwID)
			{
				iRewardGold = GetRewardGold(0);
				dwLoser = m_TeamData[1].dwID;
			}
			else if (dwWinner == m_TeamData[1].dwID)
			{
				iRewardGold = GetRewardGold(1);
				dwLoser = m_TeamData[0].dwID;
			}

			LOG_ERROR("WarMap: member count is not zero, guild1 {} {} guild2 {} {}, winner {}", m_TeamData[0].dwID, m_TeamData[0].iMemberCount, m_TeamData[1].dwID, m_TeamData[1].iMemberCount, dwWinner);
		}
		else
		{
			dwWinner = m_TeamData[iWinnerIdx].dwID;
			dwLoser = m_TeamData[iWinnerIdx == 0 ? 1 : 0].dwID;

			iRewardGold = GetRewardGold(iWinnerIdx);
		}
	}

	LOG_INFO("WarMap: Timeout {} {} winner {} loser {} reward {} map {}", m_TeamData[0].dwID, m_TeamData[1].dwID, dwWinner, dwLoser, iRewardGold, m_kMapInfo.lMapIndex);

	if (dwWinner)
		CGuildManager::instance().RequestWarOver(dwWinner, dwLoser, dwWinner, iRewardGold);
	else
		CGuildManager::instance().RequestWarOver(m_TeamData[0].dwID, m_TeamData[1].dwID, dwWinner, iRewardGold);

	m_bTimeout = true;
}

namespace
{
	struct FPacket
	{
		FPacket(const void * p, int size) : m_pvData(p), m_iSize(size)
		{
		}

		void operator () (entt::entity character)
		{
			ecs::PlayerRuntime::GetDesc(character)->Packet(m_pvData, m_iSize);
		}

		const void * m_pvData;
		int m_iSize;
	};

#ifdef TEXTS_IMPROVEMENT
	struct FNotice
	{
		uint8_t m_type;
		uint32_t m_idx;
		const char * m_format;
		FNotice(uint8_t type, uint32_t idx, const char * format) : m_type(type), m_idx(idx), m_format(format) {}

		void operator() (entt::entity character) {
			ecs::ChatSystem::SendNew(character, m_type, m_idx, "%s", m_format);
		}
	};
#endif
};

#ifdef TEXTS_IMPROVEMENT
void CWarMap::Notice(uint8_t type, uint32_t idx, const char * format, ...)
{
	char chatbuf[256];
	va_list args;
	va_start(args, format);
	vsnprintf(chatbuf, sizeof(chatbuf), format, args);
	va_end(args);

	FNotice f(type, idx, chatbuf);
	std::for_each(m_setMember.begin(), m_setMember.end(), f);
}
#endif

void CWarMap::Packet(const void * p, int size)
{
	FPacket f(p, size);
	std::for_each(m_setMember.begin(), m_setMember.end(), f);
}

void CWarMap::SendWarPacket(LPDESC d)
{
	if (!d)
		return;

	// A disbanded guild has no live object; the manager lookup must not
	// recreate one for a war packet.
	CGuild* pkGuild = CGuildManager::instance().FindGuild(m_TeamData[0].dwID);

	if (!pkGuild)
		return;

	TPacketGCGuild pack;
	TPacketGCGuildWar pack2;

	pack.header		= HEADER_GC_GUILD;
	pack.subheader	= GUILD_SUBHEADER_GC_WAR;
	pack.size		= sizeof(pack) + sizeof(pack2);

	pack2.dwGuildSelf	= m_TeamData[0].dwID;
	pack2.dwGuildOpp	= m_TeamData[1].dwID;
	pack2.bType		= pkGuild->GetGuildWarType(m_TeamData[1].dwID);
	pack2.bWarState	= pkGuild->GetGuildWarState(m_TeamData[1].dwID);

	d->BufferedPacket(&pack, sizeof(pack));
	d->Packet(&pack2, sizeof(pack2));
}

void CWarMap::SendScorePacket(uint8_t bIdx, LPDESC d)
{
	TPacketGCGuild p;

	p.header = HEADER_GC_GUILD;
	p.subheader = GUILD_SUBHEADER_GC_WAR_SCORE;
	p.size = sizeof(p) + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(int32_t);

	TEMP_BUFFER buf;
	buf.write(&p, sizeof(p));
	buf.write(&m_TeamData[bIdx].dwID, sizeof(uint32_t));
	buf.write(&m_TeamData[bIdx ? 0 : 1].dwID, sizeof(uint32_t));
	buf.write(&m_TeamData[bIdx].iScore, sizeof(int32_t));

	if (d)
		d->Packet(buf.read_peek(), buf.size());
	else
		Packet(buf.read_peek(), buf.size());
}

void CWarMap::UpdateScore(uint32_t g1, int score1, uint32_t g2, int score2)
{
	uint8_t idx;

	if (GetTeamIndex(g1, idx))
	{
		if (m_TeamData[idx].iScore != score1)
		{
			m_TeamData[idx].iScore = score1;
			SendScorePacket(idx);
		}
	}

	if (GetTeamIndex(g2, idx))
	{
		if (m_TeamData[idx].iScore != score2)
		{
			m_TeamData[idx].iScore = score2;
			SendScorePacket(idx);
		}
	}

	CheckScore();
}

bool CWarMap::CheckScore()
{
	if (m_bEnded)
		return true;

	if (get_dword_time() - m_dwStartTime < 30000)
		return false;

	if (m_TeamData[0].iScore == m_TeamData[1].iScore)
		return false;

	int iEndScore = m_WarInfo.iEndScore;

	if (test_server) iEndScore /= 10;

	uint32_t dwWinner;
	uint32_t dwLoser;

	if (m_TeamData[0].iScore >= iEndScore)
	{
		dwWinner = m_TeamData[0].dwID;
		dwLoser = m_TeamData[1].dwID;
	}
	else if (m_TeamData[1].iScore >= iEndScore)
	{
		dwWinner = m_TeamData[1].dwID;
		dwLoser = m_TeamData[0].dwID;
	}
	else
		return false;

	int iRewardGold = 0;

	if (dwWinner == m_TeamData[0].dwID)
		iRewardGold = GetRewardGold(0);
	else if (dwWinner == m_TeamData[1].dwID)
		iRewardGold = GetRewardGold(1);

	LOG_INFO("WarMap::CheckScore end score {} guild1 {} score guild2 {} {} score {} winner {} reward {}", iEndScore, m_TeamData[0].dwID, m_TeamData[0].iScore, m_TeamData[1].dwID, m_TeamData[1].iScore, dwWinner, iRewardGold);

	CGuildManager::instance().RequestWarOver(dwWinner, dwLoser, dwWinner, iRewardGold);
	return true;
}

bool CWarMap::SetEnded()
{
	LOG_INFO("WarMap::SetEnded {}", m_kMapInfo.lMapIndex);

	if (m_pkEndEvent)
		return false;

	if (m_TeamData[0].flag != entt::null)
	{
		ecs::SocialSystem::SetWarMap(m_TeamData[0].flag, nullptr);
		ecs::PlayerRuntime::DestroyCharacter(m_TeamData[0].flag);
		m_TeamData[0].flag = entt::null;
	}

	if (m_TeamData[0].flagBase != entt::null)
	{
		ecs::SocialSystem::SetWarMap(m_TeamData[0].flagBase, nullptr);
		ecs::PlayerRuntime::DestroyCharacter(m_TeamData[0].flagBase);
		m_TeamData[0].flagBase = entt::null;
	}

	if (m_TeamData[1].flag != entt::null)
	{
		ecs::SocialSystem::SetWarMap(m_TeamData[1].flag, nullptr);
		ecs::PlayerRuntime::DestroyCharacter(m_TeamData[1].flag);
		m_TeamData[1].flag = entt::null;
	}

	if (m_TeamData[1].flagBase != entt::null)
	{
		ecs::SocialSystem::SetWarMap(m_TeamData[1].flagBase, nullptr);
		ecs::PlayerRuntime::DestroyCharacter(m_TeamData[1].flagBase);
		m_TeamData[1].flagBase = entt::null;
	}

	event_cancel(&m_pkResetFlagEvent);
	m_bEnded = true;

	war_map_info* info = AllocEventInfo<war_map_info>();

	info->lMapIndex = GetMapIndex();
    info->instance = m_mapHandle;
	info->iStep = 0;
	SetEndEvent(event_create(war_end_event, info, PASSES_PER_SEC(10)));
	return true;
}

void CWarMap::OnKill(entt::entity killerEntity, entt::entity chEntity)
{
	if (m_bEnded)
		return;

	uint32_t dwKillerGuild = 0;
	uint32_t dwDeadGuild = 0;

	if (ecs::SocialSystem::GetGuild(killerEntity))
		dwKillerGuild = ecs::SocialSystem::GetGuild(killerEntity)->GetID();

	if (ecs::SocialSystem::GetGuild(chEntity))
		dwDeadGuild = ecs::SocialSystem::GetGuild(chEntity)->GetID();

	uint8_t idx;

	LOG_INFO("WarMap::OnKill {} {}", dwKillerGuild, dwDeadGuild);

	if (!GetTeamIndex(dwKillerGuild, idx))
		return;

	if (!GetTeamIndex(dwDeadGuild, idx))
		return;

	switch (m_kMapInfo.bType)
	{
		case WAR_MAP_TYPE_NORMAL:
			SendGuildWarScore(dwKillerGuild, dwDeadGuild, 1, ecs::PointSystem::GetLevel(chEntity));
			break;

		case WAR_MAP_TYPE_FLAG:
			{
				CAffect * pkAff = AffectSystem::FindAffect(chEntity, AFFECT_WAR_FLAG);

				if (pkAff)
				{
					if (GetTeamIndex(pkAff->lApplyValue, idx))
						AddFlag(idx, ecs::PlayerRuntime::GetX(chEntity), ecs::PlayerRuntime::GetY(chEntity));

					AffectSystem::RemoveAffect(chEntity, AFFECT_WAR_FLAG);
				}
			}
			break;

		default:
			LOG_ERROR("unknown war map type {} index {}", static_cast<int>(m_kMapInfo.bType), m_kMapInfo.lMapIndex);
			break;
	}
}

void CWarMap::AddFlagBase(uint8_t bIdx, uint32_t x, uint32_t y)
{
	if (m_bEnded)
		return;

	assert(bIdx < 2);

	TeamData & r = m_TeamData[bIdx];

	if (r.flagBase != entt::null)
		return;

	if (x == 0)
	{
		x = m_kMapInfo.posStart[bIdx].x;
		y = m_kMapInfo.posStart[bIdx].y;
	}

	r.flagBase = CHARACTER_MANAGER::instance().SpawnMobEntity(warmap::WAR_FLAG_BASE_VNUM, m_kMapInfo.lMapIndex, x, y, 0);
	LOG_INFO("WarMap::AddFlagBase {} {} id {}", static_cast<int>(bIdx), static_cast<uint32_t>(r.flagBase), r.dwID);

	ecs::PointSystem::Set(r.flagBase, POINT_STAT, r.dwID);
	ecs::SocialSystem::SetWarMap(r.flagBase, this);
}

void CWarMap::AddFlag(uint8_t bIdx, uint32_t x, uint32_t y)
{
	if (m_bEnded)
		return;

	assert(bIdx < 2);

	TeamData & r = m_TeamData[bIdx];

	if (r.flag != entt::null)
		return;

	if (x == 0)
	{
		x = m_kMapInfo.posStart[bIdx].x;
		y = m_kMapInfo.posStart[bIdx].y;
	}

	r.flag = CHARACTER_MANAGER::instance().SpawnMobEntity(bIdx == 0 ? warmap::WAR_FLAG_VNUM0 : warmap::WAR_FLAG_VNUM1, m_kMapInfo.lMapIndex, x, y, 0);
	LOG_INFO("WarMap::AddFlag {} {} id {}", static_cast<int>(bIdx), static_cast<uint32_t>(r.flag), r.dwID);

	ecs::PointSystem::Set(r.flag, POINT_STAT, r.dwID);
	ecs::SocialSystem::SetWarMap(r.flag, this);
}

void CWarMap::RemoveFlag(uint8_t bIdx)
{
	assert(bIdx < 2);

	TeamData & r = m_TeamData[bIdx];

	if (r.flag == entt::null)
		return;

	LOG_INFO("WarMap::RemoveFlag {} {}", static_cast<int>(bIdx), static_cast<uint32_t>(r.flag));

	// The flag mob must not keep the war map relation after it leaves the war.
	ecs::SocialSystem::SetWarMap(r.flag, nullptr);

	CombatSystem::Dead(r.flag, entt::null, true);
	r.flag = entt::null;
}

bool CWarMap::IsFlagOnBase(uint8_t bIdx)
{
	assert(bIdx < 2);

	TeamData & r = m_TeamData[bIdx];

	if (r.flag == entt::null)
		return false;

	if (ecs::PlayerRuntime::GetX(r.flag) == m_kMapInfo.posStart[bIdx].x && ecs::PlayerRuntime::GetY(r.flag) == m_kMapInfo.posStart[bIdx].y)
		return true;

	return false;
}

EVENTFUNC(war_reset_flag_event)
{
	war_map_info* info = dynamic_cast<war_map_info*>( event->info );

	if ( info == nullptr)
	{
		LOG_ERROR("war_reset_flag_event> <Factor> Null pointer");
		return 0;
	}

	CWarMap* pMap = CWarMapManager::instance().Find(info->lMapIndex);

	if (pMap == nullptr || pMap->InstanceHandle() != info->instance)
		return 0;

	pMap->AddFlag(0);
	pMap->AddFlag(1);

	pMap->SetResetFlagEvent(nullptr);
	return 0;
}

struct FRemoveFlagAffect
{
	void operator() (entt::entity chEntity)
	{
		if (AffectSystem::FindAffect(chEntity, AFFECT_WAR_FLAG))
			AffectSystem::RemoveAffect(chEntity, AFFECT_WAR_FLAG);
	}
};

void CWarMap::ResetFlag()
{
	if (m_kMapInfo.bType != WAR_MAP_TYPE_FLAG)
		return;

	if (m_pkResetFlagEvent)
		return;

	if (m_bEnded)
		return;

	FRemoveFlagAffect f;
	std::for_each(m_setMember.begin(), m_setMember.end(), f);

	RemoveFlag(0);
	RemoveFlag(1);

	war_map_info* info = AllocEventInfo<war_map_info>();

	info->lMapIndex = GetMapIndex();
    info->instance = m_mapHandle;
	info->iStep = 0;
	SetResetFlagEvent(event_create(war_reset_flag_event, info, PASSES_PER_SEC(10)));
}

/////////////////////////////////////////////////////////////////////////////////
// WarMapManager
/////////////////////////////////////////////////////////////////////////////////
CWarMapManager::CWarMapManager()
{
}

CWarMapManager::~CWarMapManager()
{
	for( std::map<int32_t, TWarMapInfo *>::const_iterator iter = m_map_kWarMapInfo.begin() ; iter != m_map_kWarMapInfo.end() ; ++iter )
	{
		delete iter->second;
	}

	m_map_kWarMapInfo.clear();
}

bool CWarMapManager::LoadWarMapInfo(const char * c_pszFileName)
{
	TWarMapInfo * k;

	k = new TWarMapInfo;
	k->bType = WAR_MAP_TYPE_NORMAL;

	k->lMapIndex = 110;//Razor93
	k->posStart[0].x = 48 * 733 + 0;//368 00---------------35193 22380
	k->posStart[0].y = 52 * 430 + 0;//5200-----------36800x5200 1.pozicio
	k->posStart[1].x = 183 * 288 + 0;//503 00------52818 5071
	k->posStart[1].y = 206 * 25 + 0;//206 00----------50300x20600 2. pozicio
	k->posStart[2].x = 141 * 100 + 32000;//461 00-----
	k->posStart[2].y = 117 * 100 + 0;//117 00---------nez?k pozicioja

	m_map_kWarMapInfo.insert(std::make_pair(k->lMapIndex, k));

	k = new TWarMapInfo;
	k->bType = WAR_MAP_TYPE_FLAG;

	k->lMapIndex = 111;
	k->posStart[0].x = 68 * 100 + 57600;
	k->posStart[0].y = 69 * 100 + 0;
	k->posStart[1].x = 171 * 100 + 57600;
	k->posStart[1].y = 182 * 100 + 0;
	k->posStart[2].x = 122 * 100 + 57600;
	k->posStart[2].y = 131 * 100 + 0;

	m_map_kWarMapInfo.insert(std::make_pair(k->lMapIndex, k));
	return true;
}

bool CWarMapManager::IsWarMap(int32_t lMapIndex)
{
	return GetWarMapInfo(lMapIndex) ? true : false;
}

bool CWarMapManager::GetStartPosition(int32_t lMapIndex, uint8_t bIdx, PIXEL_POSITION & pos)
{
	assert(bIdx < 3);

	TWarMapInfo * pi = GetWarMapInfo(lMapIndex);

	if (!pi)
	{
		LOG_INFO("GetStartPosition FAILED [{}] WarMapInfoSize({})", lMapIndex, m_map_kWarMapInfo.size());

		for (auto it = m_map_kWarMapInfo.begin(); it != m_map_kWarMapInfo.end(); ++it)
		{
			PIXEL_POSITION& cur=it->second->posStart[bIdx];
			LOG_INFO("WarMap[{}]=Pos({}, {})", it->first, cur.x, cur.y);
		}
		return false;
	}

	pos = pi->posStart[bIdx];
	return true;
}

int32_t CWarMapManager::CreateWarMap(const TGuildWarInfo& guildWarInfo, uint32_t dwGuildID1, uint32_t dwGuildID2)
{
	TWarMapInfo * pkInfo = GetWarMapInfo(guildWarInfo.lMapIndex);
	if (!pkInfo)
	{
		LOG_ERROR("GuildWar.CreateWarMap.NOT_FOUND_MAPINFO[{}]", guildWarInfo.lMapIndex);
		return 0;
	}

	const auto instance = ecs::MapInstances().Create(ecs::MapWorld::instance().MapRuntime().Find(guildWarInfo.lMapIndex));
	const auto lMapIndex = instance.index;

	if (lMapIndex)
	{
		m_mapWarMap.insert(std::make_pair(lMapIndex, new CWarMap(instance, guildWarInfo, pkInfo, dwGuildID1, dwGuildID2)));
	}

	return lMapIndex;
}

TWarMapInfo * CWarMapManager::GetWarMapInfo(int32_t lMapIndex)
{
	if (lMapIndex >= 10000)
		lMapIndex /= 10000;

	auto it = m_map_kWarMapInfo.find(lMapIndex);

	if (m_map_kWarMapInfo.end() == it)
		return nullptr;

	return it->second;
}

void CWarMapManager::DestroyWarMap(CWarMap* pMap)
{
	int32_t mapIdx = pMap->GetMapIndex();
	const auto mapHandle = pMap->m_mapHandle;

	LOG_INFO("WarMap::DestroyWarMap : {}", mapIdx);

	if (const auto it = m_mapWarMap.find(mapIdx); it != m_mapWarMap.end() && it->second == pMap) m_mapWarMap.erase(it);
	delete pMap;

	ecs::MapInstances().Retire(mapHandle);
}

CWarMap * CWarMapManager::Find(int32_t lMapIndex)
{
	auto it = m_mapWarMap.find(lMapIndex);

	if (it == m_mapWarMap.end())
		return nullptr;

	return ecs::MapInstances().Current(it->second->InstanceHandle()) ? it->second : nullptr;
}

void CWarMapManager::OnShutdown()
{
	auto it = m_mapWarMap.begin();

	while (it != m_mapWarMap.end())
		(it++)->second->Draw();
}


