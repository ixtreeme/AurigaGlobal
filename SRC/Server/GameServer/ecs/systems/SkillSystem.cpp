#include "../../item/TypedBooks.hpp"
#include "../../item/TypedQuestItems.hpp"
#include "../../item/TypedUniqueAccessories.hpp"
#include "../../item/ItemStore.hpp"
#include "../../core/stdafx.h"
#include <item/EquipmentChecks.hpp>
#include "../../dungeon/DungeonUiEvents.hpp"
#include "../../combat/DeathRecapEvents.hpp"
#include "../../warrior/WarriorMobility.hpp"
#include "../../core/stdafx.h"
#include "../../benchmark/BenchmarkSession.hpp"
#include "MovementSystem.hpp"
#include "../../raid/EclipseRaidSystem.hpp"
#include <Core/Logging.hpp>
#include "PlayerRuntimeSystem.hpp"
#include "AffectSystem.hpp"

#include <sstream>

#include "SkillSystem.hpp"
#include "../../item/TypedEquipment.hpp"
#include "../../warrior/WarriorSkillSystem.hpp"
#include "PointSystem.hpp"
#include "CombatSystem.hpp"
#include "SocialSystem.hpp"
#include "QuestSystem.hpp"
#include "MountSystem.hpp"
#include "NetworkSyncSystem.hpp"

#include "../../core/utils.h"
#include "../../core/vector.h"
#include "../../entity/char.h"
#include "../../entity/char_manager.h"
#include "../../core/config.h"
#include "../../combat/battle.h"
#include "../../network/desc.h"
#include "../../network/desc_client.h"
#include "../../network/desc_manager.h"
#include "../../core/constants.h"
#include "../../core/log.h"
#include "../../core/packet.h"
#include "../../quest/questmanager.h"
#include "../../combat/skill.h"
#include "../../combat/skill_power.h"
#include "../../combat/affect.h"
#include "../services/MapWorld.hpp"
#include "../../entity/mob_manager.h"
#include "../../world/start_position.h"
#include "../events.hpp"
#include "../EventDispatcher.hpp"
#include "../../social/party.h"
#include "../../core/buffer_manager.h"
#include "../../guild/guild.h"
#include <common/CommonDefines.h>
#ifdef LEADERBOARD_RAZOR93
#include "../../network/db.h"
#endif

#define ENABLE_FORCE2MASTERSKILL

extern bool RaceToJob(unsigned race, unsigned* ret_job);

#include "../SpatialHelpers.hpp"
#include "../EntityFactory.hpp"
#include "../Registry.hpp"
#include "../VIDRegistry.hpp"
#include "../components/dirty_components.hpp"
#include "../components/identity_components.hpp"
#include "../components/skill_components.hpp"
#include "../components/session_components.hpp"
#include "../components/vital_components.hpp"
#include "../CharacterAccessors.hpp"
#include "SessionSystem.hpp"

namespace
{


ecs::SkillLevels* TryGetSkillLevels(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return nullptr;

    return g_registry.try_get<ecs::SkillLevels>(e);
}

const ecs::SkillLevels* TryGetSkillLevels(entt::entity e, int)
{
    if (e == entt::null || !g_registry.valid(e))
        return nullptr;

    return g_registry.try_get<ecs::SkillLevels>(e);
}

void MarkDirty(entt::entity e)
{
    if (e != entt::null && g_registry.valid(e))
        g_registry.emplace_or_replace<ecs::DirtyTag>(e);
}

#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
bool ExpansionUsesBow(entt::entity caster)
{
    const auto weapon = auriga::item::EquippedWeapon(TypedEquipmentView(caster));
    return weapon && weapon->subtype == auriga::item::WeaponSubtype::Bow;
}
double ExpansionStat(entt::entity caster)
{
    auto job=ecs::PlayerRuntime::GetJob(caster);
    return ecs::PointSystem::GetPrecise(caster,job==1?POINT_DX:job>=2?POINT_IQ:POINT_ST);
}
int ExpansionAttack(entt::entity caster,entt::entity victim,bool ignoreRating=false)
{
    if(ecs::PlayerRuntime::GetJob(caster)==3) return CalcMagicDamage(caster,victim);
    if(ExpansionUsesBow(caster)) {

        return CombatSystem::CanShootBow(caster)?CalcArrowDamage(caster, victim,true):0;
    }
    return CalcMeleeDamage(caster,victim,true,ignoreRating);
}
#endif

bool ShouldCheckSkillBookExp(entt::entity character)
{
    return character != entt::null && g_registry.valid(character) &&
        ecs::PointSystem::GetLevel(character) < gPlayerMaxLevel;
}

static const uint32_t s_adwSubSkillVnums[] =
{
    SKILL_LEADERSHIP,
    SKILL_COMBO,
    SKILL_MINING,
    SKILL_LANGUAGE1,
    SKILL_LANGUAGE2,
    SKILL_LANGUAGE3,
    SKILL_POLYMORPH,
    SKILL_HORSE,
    SKILL_HORSE_SUMMON,
    SKILL_HORSE_WILDATTACK,
    SKILL_HORSE_CHARGE,
    SKILL_HORSE_ESCAPE,
    SKILL_HORSE_WILDATTACK_RANGE,
    SKILL_ADD_HP,
    SKILL_RESIST_PENETRATE
#ifdef ENABLE_NEW_SECONDARY_SKILLS
    , NEW_SUPPORT_SKILL_ATTACK,
    NEW_SUPPORT_SKILL_YANG,
    NEW_SUPPORT_SKILL_MONSTERS,
    NEW_SUPPORT_SKILL_HP,
#endif
};

const int SKILL_LIST_COUNT = 6;
static const uint32_t SkillListByJob[JOB_MAX_NUM][SKILL_GROUP_MAX_NUM][SKILL_LIST_COUNT] =
{
	{ {	1,	2,	3,	4,	5,	6	}, {	16,	17,	18,	19,	20,	21	} },
	{ {	31,	32,	33,	34,	35,	36	}, {	46,	47,	48,	49,	50,	51	} },
	{ {	61,	62,	63,	64,	65,	66	}, {	76,	77,	78,	79,	80,	81	} },
	{ {	91,	92,	93,	94,	95,	96	}, {	106,107,108,109,110,111	} },
};

} // namespace

namespace SkillSystem {

time_t GetSkillNextReadTime(entt::entity e, uint32_t skillId)
{
    if (skillId >= SKILL_MAX_NUM)
        return 0;

    const auto* levels = TryGetSkillLevels(e, 0);
    return (levels && levels->loaded) ? levels->levels[skillId].tNextRead : 0;
}

void SetSkillNextReadTime(entt::entity e, uint32_t skillId, time_t when)
{
    if(DeferTypedBookMutation(e,[=]{SkillSystem::SetSkillNextReadTime(e,skillId,when);}))return;
    if (skillId >= SKILL_MAX_NUM)
        return;

    auto* levels = TryGetSkillLevels(e);
    if (!levels || !levels->loaded)
        return;

    levels->levels[skillId].tNextRead = when;
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if (WarriorExpansion::IsSkill(skillId)) WarriorExpansion::PersistReadTime(e,skillId,when);
#endif
    MarkDirty(e);
}

// How long is left before this skill can be read again, in words.
// Dropping a skill one level, as a scroll of oblivion does. The point it
// cost comes back.
bool SkillLevelDown(entt::entity e, uint32_t dwVnum)
{
    if(g_registry.valid(e) && g_registry.all_of<ecs::TypedItems>(e))return false;
    if (WarriorExpansion::IsSkill(dwVnum)) return false;
	if (g_bSkillDisable)
		return false;

	if (AffectSystem::IsPolymorphed(e))
		return false;

	CSkillProto * pkSk = CSkillManager::instance().Get(dwVnum);

	if (!pkSk)
	{
		LOG_ERROR("There is no such skill by number {}", dwVnum);
		return false;
	}

	if (!IsLearnableSkill(e, dwVnum))
		return false;

	if (GetSkillMasterType(e, pkSk->dwVnum) != SKILL_NORMAL)
		return false;

	if (!GetSkillGroup(e))
		return false;

	if (pkSk->dwVnum >= SKILL_MAX_NUM)
		return false;

	if (GetSkillLevel(e, pkSk->dwVnum) == 0)
		return false;

	int idx = POINT_SKILL;
	switch (pkSk->dwType)
	{
		case 0:
			idx = POINT_SUB_SKILL;
			break;
		case 1:
		case 2:
		case 3:
		case 4:
		case 6:
			idx = POINT_SKILL;
			break;
		case 5:
			idx = POINT_HORSE_SKILL;
			break;
		default:
			LOG_ERROR("Wrong skill type {} skill vnum {}", pkSk->dwType, pkSk->dwVnum);
			return false;

	}

	ecs::PointSystem::Change(e, idx, +1);
	SetSkillLevel(e, pkSk->dwVnum, static_cast<uint8_t>(GetSkillLevel(e, pkSk->dwVnum) - 1));

	LOG_INFO("SkillDown: {} {} {} {} type {}", ecs::PlayerRuntime::GetName(e).data(), pkSk->dwVnum, GetSkillMasterType(e, pkSk->dwVnum),
		GetSkillLevel(e, pkSk->dwVnum), pkSk->dwType);
	ecs::SessionSystem::Save(e);

	ecs::PointSystem::Compute(e);
	SendSkillLevelPacket(e);
	return true;
}

void SkillLearnWaitMoreTimeMessage(entt::entity e, uint32_t ms)
{
#ifdef TEXTS_IMPROVEMENT
	if (ms < 3 * 60) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 345, "");
	} else if (ms < 5 * 60) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 264, "");
	} else if (ms < 10 * 60) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 262, "");
	} else if (ms < 30 * 60) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 290, "");
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 263, "");
	} else if (ms < 1 * 3600) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 447, "");
	} else if (ms < 2 * 3600) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 407, "");
	} else if (ms < 3 * 3600) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 464, "");
	} else if (ms < 6 * 3600) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 479, "");
	} else if (ms < 12 * 3600) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 446, "");
	} else if (ms < 18 * 3600) {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 254, "");
	} else {
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 435, "");
	}
#endif
}

int GetSkillLevel(entt::entity e, uint32_t skillId)
{
    if (skillId >= SKILL_MAX_NUM)
        return 0;

    const auto* levels = TryGetSkillLevels(e, 0);
    return (levels && levels->loaded) ? MIN(SKILL_MAX_LEVEL, levels->levels[skillId].bLevel) : 0;
}

// Loading the skill table from a player row, and writing it back out. Both
// go through the one component; nothing keeps a second copy.
void LoadSkillLevels(entt::entity e, const TPlayerSkill* src, uint8_t group)
{
    if (e == entt::null || !g_registry.valid(e) || !src)
        return;

    auto& levels = g_registry.get_or_emplace<ecs::SkillLevels>(e);
    std::copy_n(src, SKILL_MAX_NUM, levels.levels.begin());
    levels.group = group;
    levels.loaded = true;
}

void StoreSkillLevels(entt::entity e, TPlayerSkill* dst)
{
    if (!dst)
        return;

    const auto* levels = TryGetSkillLevels(e, 0);
    if (levels && levels->loaded)
        std::copy_n(levels->levels.begin(), SKILL_MAX_NUM, dst);
    else
        std::fill_n(dst, SKILL_MAX_NUM, TPlayerSkill {});
}

bool HasSkillLevels(entt::entity e)
{
    const auto* levels = TryGetSkillLevels(e, 0);
    return levels && levels->loaded;
}

void SendSkillLevelPacket(entt::entity e)
{
    const auto* levels = TryGetSkillLevels(e, 0);
    const auto* session = e != entt::null && g_registry.valid(e)
        ? g_registry.try_get<ecs::NetworkSession>(e)
        : nullptr;
    if (!levels || !levels->loaded || !session || !session->desc)
        return;

    TPacketGCSkillLevel packet {};
    packet.bHeader = HEADER_GC_SKILL_LEVEL;
    for (size_t i = 0; i < SKILL_MAX_NUM; ++i)
        packet.abSkillLevels[i] = levels->levels[i].bLevel;
    session->desc->Packet(&packet, sizeof(packet));
}

uint8_t GetSkillGroup(entt::entity e)
{
    const auto* levels = TryGetSkillLevels(e, 0);
    if (levels && levels->group != 0)
        return levels->group;

    const auto* points = (e != entt::null && g_registry.valid(e))
        ? g_registry.try_get<ecs::CharacterPoints>(e)
        : nullptr;
    return points ? points->base.skill_group : 0;
}

void SetSkillGroup(entt::entity e, uint8_t skillGroup)
{
    if(DeferTypedBookMutation(e,[=]{SkillSystem::SetSkillGroup(e,skillGroup);}))return;
    if (!g_registry.valid(e) || skillGroup > 2)
        return;
    g_registry.get_or_emplace<ecs::SkillLevels>(e).group = skillGroup;
    if (auto* points = g_registry.try_get<ecs::CharacterPoints>(e))
        points->base.skill_group = skillGroup;
    MarkDirty(e);
    TPacketGCChangeSkillGroup packet {};
    packet.header = HEADER_GC_SKILL_GROUP;
    packet.skill_group = skillGroup;
    if (auto* desc = ecs::PlayerRuntime::GetDesc(e))
        desc->Packet(&packet, sizeof(packet));
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    WarriorExpansion::OnGroupChanged(e);
#endif
}
#ifdef ENABLE_NEW_PASSIVE_SKILLS
bool CanIncreaseSkill(entt::entity e, uint32_t dwVnum, bool book)
{
    if (!g_registry.valid(e) || dwVnum >= SKILL_MAX_NUM)
        return false;
	bool passive = false;
	bool bCan;
	switch (dwVnum) {
		case SKILL_HELP_PALBANG:
			bCan = GetSkillLevel(e, SKILL_PALBANG) < 40 ? false : true;
			break;
		case SKILL_HELP_AMSEOP:
			bCan = GetSkillLevel(e, SKILL_AMSEOP) < 40 ? false : true;
			break;
		case SKILL_HELP_SWAERYUNG:
			bCan = GetSkillLevel(e, SKILL_SWAERYUNG) < 40 ? false : true;
			break;
		case SKILL_HELP_YONGBI:
			bCan = GetSkillLevel(e, SKILL_YONGBI) < 40 ? false : true;
			break;
		case SKILL_HELP_GIGONGCHAM:
			bCan = GetSkillLevel(e, SKILL_GIGONGCHAM) < 40 ? false : true;
			break;
		case SKILL_HELP_HWAJO:
			bCan = GetSkillLevel(e, SKILL_HWAJO) < 40 ? false : true;
			break;
		case SKILL_HELP_MARYUNG:
			bCan = GetSkillLevel(e, SKILL_MARYUNG) < 40 ? false : true;
			break;
		case SKILL_HELP_BYEURAK:
			bCan = GetSkillLevel(e, SKILL_BYEURAK) < 40 ? false : true;
			break;
		case SKILL_ANTI_PALBANG:
		case SKILL_ANTI_AMSEOP:
		case SKILL_ANTI_SWAERYUNG:
		case SKILL_ANTI_YONGBI:
		case SKILL_ANTI_GIGONGCHAM:
		case SKILL_ANTI_HWAJO:
		case SKILL_ANTI_MARYUNG:
		case SKILL_ANTI_BYEURAK:
			{
				if (ecs::PointSystem::GetLevel(e) < 90) {
#ifdef TEXTS_IMPROVEMENT
					ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 92, "");
#endif
					return false;
				}
				else {
					passive = true;
					if (book) {
						bCan = GetSkillLevel(e, dwVnum) < 30 ? true : false;
					} else {
						bCan = true;
					}
					break;
				}
			}
		default:
			bCan = true;
			break;
	}

	if (!bCan && !passive) {
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 93, "");
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 94, "");
#endif
	} else if (!bCan && passive) {
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 423, "");
#endif
	}

	return bCan;
}

#endif

void SetSkillLevel(entt::entity e, uint32_t skillId, uint8_t level)
{
    if(DeferTypedBookMutation(e,[=]{SkillSystem::SetSkillLevel(e,skillId,level);}))return;
    if (skillId >= SKILL_MAX_NUM)
        return;

    auto* levels = TryGetSkillLevels(e);
    if (!levels || !levels->loaded)
        return;

#ifdef ENABLE_NEW_PASSIVE_SKILLS
    if (level != 0 && !CanIncreaseSkill(e, skillId, false))
        return;
    if (skillId >= SKILL_ANTI_PALBANG && skillId <= SKILL_ANTI_BYEURAK && level == 11)
        level = 20;
    // The eligibility check may emit chat; reacquire storage after callbacks.
    levels = TryGetSkillLevels(e);
    if (!levels || !levels->loaded)
        return;
#endif

    if (WarriorExpansion::IsSkill(skillId)) {
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
        if (!WarriorExpansion::CommitLevel(e,skillId,level)) return;
#else
        return;
#endif
    }
    levels->levels[skillId].bLevel = MIN(40, level);

#ifdef ENABLE_NEW_SECONDARY_SKILLS
    if ((level > 10) &&
        ((skillId == NEW_SUPPORT_SKILL_ATTACK) || (skillId == NEW_SUPPORT_SKILL_YANG) ||
         (skillId == NEW_SUPPORT_SKILL_MONSTERS) || (skillId == NEW_SUPPORT_SKILL_HP))) {
        level = 10;
        levels->levels[skillId].bLevel = level;
    }
#endif

    if (level >= 40)
        levels->levels[skillId].bMasterType = SKILL_PERFECT_MASTER;
    else if (level >= 30)
        levels->levels[skillId].bMasterType = SKILL_GRAND_MASTER;
    else if (level >= 20)
        levels->levels[skillId].bMasterType = SKILL_MASTER;
    else
        levels->levels[skillId].bMasterType = SKILL_NORMAL;

    MarkDirty(e);
}

bool IsLearnableSkill(entt::entity e, uint32_t dwSkillVnum)
{
    if (WarriorExpansion::IsSkill(dwSkillVnum)) {
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
        return WarriorExpansion::IsChosen(e,dwSkillVnum) && GetSkillLevel(e,dwSkillVnum)<40;
#else
        return false;
#endif
    }
	const CSkillProto * pkSkill = CSkillManager::instance().Get(dwSkillVnum);

	if (!pkSkill)
		return false;

	if (SkillSystem::GetSkillLevel(e, dwSkillVnum) >= SKILL_MAX_LEVEL)
		return false;

	if (pkSkill->dwType == 0)
	{
		if (SkillSystem::GetSkillLevel(e, dwSkillVnum) >= pkSkill->bMaxLevel)
			return false;

		return true;
	}

	if (pkSkill->dwType == 5)
	{
		if (dwSkillVnum == SKILL_HORSE_WILDATTACK_RANGE && ecs::PlayerRuntime::GetJob(e) != JOB_ASSASSIN)
			return false;

		return true;
	}

	if (SkillSystem::GetSkillGroup(e) == 0)
		return false;

	if (pkSkill->dwType - 1 == ecs::PlayerRuntime::GetJob(e))
		return true;
	if (6 == pkSkill->dwType)
	{
#ifdef ENABLE_NEW_PASSIVE_SKILLS
		return true;
#else
		if (SKILL_7_A_ANTI_TANHWAN <= dwSkillVnum && dwSkillVnum <= SKILL_7_D_ANTI_YONGBI)
		{
			for (int i=0 ; i < 4 ; i++)
			{
				if (unsigned(SKILL_7_A_ANTI_TANHWAN + i) != dwSkillVnum)
				{
					if (0 != SkillSystem::GetSkillLevel(e, SKILL_7_A_ANTI_TANHWAN + i))
					{
						return false;
					}
				}
			}

			return true;
		}

		if (SKILL_8_A_ANTI_GIGONGCHAM <= dwSkillVnum && dwSkillVnum <= SKILL_8_D_ANTI_BYEURAK)
		{
			for (int i=0 ; i < 4 ; i++)
			{
				if (unsigned(SKILL_8_A_ANTI_GIGONGCHAM + i) != dwSkillVnum)
				{
					if (0 != SkillSystem::GetSkillLevel(e, SKILL_8_A_ANTI_GIGONGCHAM + i))
						return false;
				}
			}

			return true;
		}
#endif
	}

	return false;
}

// Mob skills are a property of the prototype, so this needs the table and
// nothing else - the old pair walked m_pkMobData through the character.
bool HasMobSkill(entt::entity e)
{
    const TMobTable* table = ecs::PlayerRuntime::GetMobTable(e);
    if (!table)
        return false;
    for (size_t i = 0; i < MOB_SKILL_MAX_NUM; ++i)
        if (table->Skills[i].dwVnum)
            return true;
    return false;
}

bool CanUseMobSkill(entt::entity e, unsigned int idx)
{
    const TMobSkillInfo* pInfo = SkillSystem::GetMobSkill(e, idx);

    if (!pInfo)
        return false;

    if (SkillSystem::GetMobSkillCooltime(e, idx) > get_dword_time())
        return false;

    if (number(0, 1))
        return false;

    return true;
}

bool CanUseSkill(entt::entity e, uint32_t skillId)
{
    if (e == entt::null || !g_registry.valid(e) || skillId == 0)
        return false;

    #ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if (WarriorExpansion::IsSkill(skillId)) return WarriorExpansion::IsChosen(e,skillId);
#endif
    const uint8_t skillGroup = GetSkillGroup(e);
    if (skillGroup > 0) {
        unsigned job = JOB_WARRIOR;
        if (RaceToJob(ecs::PlayerRuntime::GetRaceNum(e), &job) && job < JOB_MAX_NUM) {
            const uint32_t* pSkill = SkillListByJob[job][skillGroup - 1];
            for (int i = 0; i < SKILL_LIST_COUNT; ++i) {
                if (pSkill[i] == skillId)
                    return true;
            }
        }
    }

    if (MountSystem::IsRiding(e)) {
        const uint32_t mountVnum = MountSystem::GetMountVnum(e);
#ifdef ENABLE_MOUNTSKILL_CHECK
        const eMountType mountType = GetMountLevelByVnum(mountVnum, false);
        if (mountType != MOUNT_TYPE_MILITARY) {
            if (test_server)
                LOG_INFO("CanUseSkill: Mount can't skill. vnum({}) type({})", mountVnum, static_cast<int>(mountType));
            return false;
        }
#endif
        switch (skillId) {
        case SKILL_HORSE_WILDATTACK:
        case SKILL_HORSE_CHARGE:
        case SKILL_HORSE_ESCAPE:
        case SKILL_HORSE_WILDATTACK_RANGE:
            return true;
        default:
            break;
        }
    }

    switch (skillId) {
    case 121: case 122: case 124: case 126: case 127: case 128: case 129: case 130:
    case 131:
    case 151: case 152: case 153: case 154: case 155: case 156: case 157: case 158: case 159:
        return true;
    default:
        return false;
    }
}

namespace
{
TSkillUseInfo* FindSkillUse(entt::entity caster, uint32_t skillId)
{
    if (caster == entt::null || !g_registry.valid(caster) || skillId >= SKILL_MAX_NUM)
        return nullptr;
    auto* runtime = g_registry.try_get<ecs::SkillDamageBonus>(caster);
    if (!runtime)
        return nullptr;
    auto it = runtime->useInfo.find(skillId);
    return it == runtime->useInfo.end() ? nullptr : &it->second;
}

TSkillUseInfo* EnsureSkillUse(entt::entity caster, uint32_t skillId)
{
    if (caster == entt::null || !g_registry.valid(caster) || skillId >= SKILL_MAX_NUM)
        return nullptr;
    return &g_registry.get_or_emplace<ecs::SkillDamageBonus>(caster).useInfo[skillId];
}
}

bool RegisterSkillUse(entt::entity caster, uint32_t skillId, bool grandMaster,
    entt::entity target, uint32_t cooldown, int splashCount, int hitCount, int range)
{
    if (target != entt::null && !g_registry.valid(target))
        return false;
    auto* info = EnsureSkillUse(caster, skillId);
    if (!info || !info->UseSkill(grandMaster, target, cooldown, splashCount, hitCount, range))
        return false;
    info->TargetVIDMap.clear();
    return true;
}

void ResetSkillHitTargets(entt::entity caster, uint32_t skillId)
{
    if (auto* info = EnsureSkillUse(caster, skillId))
        info->TargetVIDMap.clear();
}

void SetSkillMainTarget(entt::entity caster, uint32_t skillId, entt::entity target)
{
    if (target != entt::null && !g_registry.valid(target))
        return;
    if (auto* info = EnsureSkillUse(caster, skillId))
        info->SetMainTargetVID(target);
}

entt::entity GetSkillMainTarget(entt::entity caster, uint32_t skillId)
{
    const auto* info = FindSkillUse(caster, skillId);
    return info && g_registry.valid(info->dwVID) ? info->dwVID : entt::null;
}

uint32_t GetNextSkillUseTime(entt::entity caster, uint32_t skillId)
{
    const auto* info = FindSkillUse(caster, skillId);
    return info && info->bUsed ? info->dwNextSkillUsableTime : 0;
}

bool ConsumeSkillHit(entt::entity caster, uint32_t skillId)
{
    auto* info = FindSkillUse(caster, skillId);
    return info && info->HitOnce(skillId);
}

bool CheckSkillHit(entt::entity attacker, uint8_t skillId, entt::entity target)
{
    if (target == entt::null || !g_registry.valid(target) || attacker == target)
        return false;
    auto* info = FindSkillUse(attacker, skillId);
    if (!info || !info->bUsed)
        return false;

    switch (skillId)
    {
    case SKILL_YONGKWON:
    case SKILL_HWAYEOMPOK:
    case SKILL_DAEJINGAK:
    case SKILL_PAERYONG:
        LOG_INFO("SkillHack: cannot use attack packet for skill({})", skillId);
        return false;
    }

    size_t limit = 1;
    switch (skillId)
    {
    case SKILL_SAMYEON:
    case SKILL_CHARYUN:
        limit = 3;
        break;
    case SKILL_HORSE_WILDATTACK_RANGE: limit = 5; break;
    case SKILL_YEONSA: limit = 7; break;
    case SKILL_HORSE_ESCAPE: limit = 10; break;
    }

    auto& count = info->TargetVIDMap[target];
    if (count >= limit)
    {
        LOG_INFO("SkillHack: Too Many Hit count from SkillID({}) count({})", skillId, count);
        return false;
    }
    ++count;
    return true;
}

int GetUsedSkillMasterType(entt::entity caster, uint32_t skillId)
{
    const int mastery = GetSkillMasterType(caster, skillId);
    const auto* info = FindSkillUse(caster, skillId);
    return mastery < SKILL_GRAND_MASTER || (info && info->isGrandMaster)
        ? mastery : SKILL_MASTER;
}

#ifdef __SKILL_COLOR_SYSTEM__
bool SetSkillColors(entt::entity player, const ecs::SkillColor& colors, bool persist)
{
    if (!ecs::PlayerRuntime::IsPC(player) || (persist && !db_clientdesc))
        return false;

    // Snapshot before publishing. Persistence precedes callbacks that may destroy
    // the entity or perform another color change; no component reference escapes.
    TSkillColor packet {};
    packet.player_id = ecs::PlayerRuntime::GetPlayerID(player);
    std::memcpy(packet.dwSkillColor, colors.data, sizeof(packet.dwSkillColor));
    g_registry.get_or_emplace<ecs::SkillColor>(player) = colors;
    MarkDirty(player);
    if (persist)
        db_clientdesc->DBPacket(HEADER_GD_SKILL_COLOR_SAVE, 0, &packet, sizeof(packet));
    if (ecs::PlayerRuntime::IsPC(player))
        NetworkSyncSystem::UpdatePacket(player);
    return true;
}

struct PersonalPaletteGeneration { std::uint64_t value = 0; };

void ApplyLoadedSkillColors(entt::entity player, ecs::SkillColor colors)
{
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    if (const auto* slots = g_registry.try_get<auriga::item::PersonalSkillPalette>(player))
        for (std::size_t i = 0; i < slots->size(); ++i)
            if (const auto& row = (*slots)[i]) std::ranges::copy(*row, colors.data[i]);
    SetSkillColors(player, colors);
}

void InstallSkillPalette(entt::entity player, const auriga::item::PersonalSkillPalette& palette)
{
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    g_registry.emplace_or_replace<auriga::item::PersonalSkillPalette>(player, palette);
    if (std::ranges::any_of(palette, [](const auto& row){return row.has_value();}))
        ApplyLoadedSkillColors(player, g_registry.get_or_emplace<ecs::SkillColor>(player));
}

bool ChangeSkillColor(entt::entity player, uint8_t slot, const std::array<uint32_t, 5>& colors)
{
    static_assert(ESkillColorLength::MAX_EFFECT_COUNT == 5);
    if (!ecs::PlayerRuntime::IsPC(player) || !db_clientdesc ||
        slot >= ESkillColorLength::MAX_SKILL_COUNT ||
        g_registry.all_of<ecs::SkillColorChangeInProgress>(player))
        return false;

    // Item consumption can invoke callbacks. Reject recursive purchases and
    // resolve the component afresh afterwards, including its entity generation.
    g_registry.emplace<ecs::SkillColorChangeInProgress>(player);
    struct PurchaseGuard
    {
        entt::entity player;
        ~PurchaseGuard()
        {
            if (g_registry.valid(player))
                g_registry.remove<ecs::SkillColorChangeInProgress>(player);
        }
    } guard { player };

    const auto generation = g_registry.get_or_emplace<PersonalPaletteGeneration>(player).value;
    const auto write = RequestTypedSkillColor(player, {slot, colors}, [player, slot, colors, generation](bool written) {
        if (!ecs::PlayerRuntime::IsPC(player) || g_registry.get<PersonalPaletteGeneration>(player).value != generation) return;
        if (written)
        {
            g_registry.get_or_emplace<auriga::item::PersonalSkillPalette>(player)[slot] = colors;
            auto updated = g_registry.get_or_emplace<ecs::SkillColor>(player);
            std::ranges::copy(colors, updated.data[slot]);
            SetSkillColors(player, updated);
        }
#ifdef TEXTS_IMPROVEMENT
        if (ecs::PlayerRuntime::IsPC(player))
            ecs::ChatSystem::SendNew(player, CHAT_TYPE_INFO, written ? 15 : 16, "");
#endif
    });
#ifdef TEXTS_IMPROVEMENT
    if (!write && ecs::PlayerRuntime::IsPC(player))
        ecs::ChatSystem::SendNew(player, CHAT_TYPE_INFO, 16, "");
#endif
    return write.has_value();
}

bool CopyBuffSkillColor(entt::entity caster, entt::entity target, uint32_t skillId)
{
    if (!ecs::PlayerRuntime::IsPC(caster) || !ecs::PlayerRuntime::IsPC(target))
        return false;
    uint8_t source = 0, destination = 0;
    switch (skillId)
    {
    case 94: source = 3; destination = ESkillColorLength::BUFF_BEGIN + 0; break;
    case 95: source = 4; destination = ESkillColorLength::BUFF_BEGIN + 1; break;
    case 96: source = 5; destination = ESkillColorLength::BUFF_BEGIN + 2; break;
    case 110: source = 4; destination = ESkillColorLength::BUFF_BEGIN + 3; break;
    case 111: source = 5; destination = ESkillColorLength::BUFF_BEGIN + 4; break;
    default: return false;
    }
    auto updated = g_registry.get_or_emplace<ecs::SkillColor>(target);
    const auto* colors = g_registry.try_get<ecs::SkillColor>(caster);
    for (size_t i = 0; i < ESkillColorLength::MAX_EFFECT_COUNT; ++i)
        updated.data[destination][i] = colors ? colors->data[source][i] : 0;
    return SetSkillColors(target, updated, true);
}
#endif

int ComputeCooltime(entt::entity e, int time)
{
    return e != entt::null && g_registry.valid(e)
        ? CalculateDuration(ecs::PointSystem::GetPrecise(e, POINT_CASTING_SPEED), time)
        : time;
}

// Whether this character's skills skip their cooldown. Only DisableCooltime
// below sets it, and CHARACTER kept a second copy that its own reads used, so
// calling the entity form changed nothing the skill code looked at.
bool IsCooltimeDisabled(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return false;

    const auto* cooldowns = g_registry.try_get<ecs::SkillCooldowns>(e);
    return cooldowns && cooldowns->disableCooltime;
}

void DisableCooltime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;

    auto& cooldowns = g_registry.get_or_emplace<ecs::SkillCooldowns>(e);
    cooldowns.disableCooltime = true;
    MarkDirty(e);
}

uint32_t GetLastSkillTime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return 0;
    const auto* cooldowns = g_registry.try_get<ecs::SkillCooldowns>(e);
    return cooldowns ? cooldowns->lastSkillTime : 0;
}

void SetLastSkillTime(entt::entity e, uint32_t when)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::SkillCooldowns>(e).lastSkillTime = when;
}

uint32_t GetMobSkillCooltime(entt::entity e, unsigned int idx)
{
    if (idx >= MOB_SKILL_MAX_NUM || e == entt::null || !g_registry.valid(e))
        return 0;
    const auto* cooldowns = g_registry.try_get<ecs::SkillCooldowns>(e);
    return cooldowns ? cooldowns->mob[idx] : 0;
}

void SetMobSkillCooltime(entt::entity e, unsigned int idx, uint32_t when)
{
    if (idx >= MOB_SKILL_MAX_NUM || e == entt::null || !g_registry.valid(e))
        return;
    g_registry.get_or_emplace<ecs::SkillCooldowns>(e).mob[idx] = when;
}

// The prototype a mob was spawned from, or null for anything that has none.
const CMob* MobProtoOf(entt::entity e)
{
    return ecs::PlayerRuntime::GetProto(e);
}

// The skill slot lives on the CMob, gated by the table entry being filled -
// the same two reads CHARACTER::GetMobSkill did.
const TMobSkillInfo* GetMobSkill(entt::entity e, unsigned int idx)
{
    if (idx >= MOB_SKILL_MAX_NUM)
        return nullptr;
    const CMob* mob = MobProtoOf(e);
    if (!mob || mob->m_table.Skills[idx].dwVnum == 0)
        return nullptr;
    return &mob->m_mobSkillInfo[idx];
}

void CancelMobSkillEvent(entt::entity e, int index)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    auto* events = g_registry.try_get<ecs::MobSkillEvents>(e);
    if (!events)
        return;
    if (const auto it = events->pending.find(index); it != events->pending.end()) {
        ecs::timers::Handle existing = it->second;
        events->pending.erase(it);
        ecs::timers::Cancel(existing);
    }
}

void ForgetMobSkillEvent(entt::entity e, int index)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    if (auto* events = g_registry.try_get<ecs::MobSkillEvents>(e))
        events->pending.erase(index);
}

void CancelAllMobSkillEvents(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;
    auto* events = g_registry.try_get<ecs::MobSkillEvents>(e);
    if (!events)
        return;
    auto pendingEvents = std::move(events->pending);
    events->pending.clear();
    for (auto& [index, pending] : pendingEvents) {
        ecs::timers::Handle alive = pending;
        ecs::timers::Cancel(&alive);
    }
}

void ResetMobSkillCooltime(entt::entity e)
{
    if (e == entt::null || !g_registry.valid(e))
        return;

    auto& cooldowns = g_registry.get_or_emplace<ecs::SkillCooldowns>(e);
    cooldowns.mob.fill(0);
    MarkDirty(e);
}

void LearnSkill(entt::entity, uint32_t)
{
}

void SetSkillCooltime(entt::entity, uint32_t, uint32_t, uint32_t)
{
}

bool IsSkillCooltime(entt::entity, uint32_t, uint32_t)
{
    return false;
}

int GetSkillPoint(entt::entity)
{
    return 0;
}

void AddSkillPoint(entt::entity, int)
{
}

int GetSkillMasterType(entt::entity e, uint32_t skillId)
{
    if (skillId >= SKILL_MAX_NUM)
        return SKILL_NORMAL;

    const auto* levels = TryGetSkillLevels(e, 0);
    return (levels && levels->loaded) ? levels->levels[skillId].bMasterType : SKILL_NORMAL;
}

int GetSkillPower(entt::entity caster, uint32_t skillId, uint8_t level)
{
    if (caster == entt::null || !g_registry.valid(caster))
        return 0;
    if (skillId >= SKILL_LANGUAGE1 && skillId <= SKILL_LANGUAGE3 &&
        auriga::item::runtime::HasTypedLanguageRing(caster))
        return 100;
    if (skillId >= GUILD_SKILL_START && skillId <= GUILD_SKILL_END)
    {
        auto* guild = ecs::SocialSystem::GetGuild(caster);
        return guild ? 100 * guild->GetSkillLevel(skillId) / 7 / 7 : 0;
    }

    // Explicit levels use the mob table, including prototypes outside the
    // player's skill array. Only array-indexed player levels need this bound.
    if (!level && skillId >= SKILL_MAX_NUM)
        return 0;
    const auto group = GetSkillGroup(caster);
    const auto job = ecs::PlayerRuntime::GetJob(caster);
    if (!level && (job >= JOB_MAX_NUM || group == 0 || group > 2))
        return 0;
    const int skillLevel = std::clamp(level ? int(level) : GetSkillLevel(caster, skillId),
        0, int(SKILL_MAX_LEVEL));
    return CTableBySkill::instance().GetSkillPowerByLevelFromType(job, group, skillLevel, level != 0);
}

void ComputeSkillPoints(entt::entity)
{
    if (g_bSkillDisable)
        return;
}

static void ResetCharacterSkills(entt::entity e, bool refund)
{
	auto* levels = TryGetSkillLevels(e);
	if (!levels || !levels->loaded)
		return;

#ifdef __SKILL_COLOR_SYSTEM__
    if (!QueueSkillPaletteReset(e, [e](bool written) {
        if (!ecs::PlayerRuntime::IsPC(e)) return;
        if (!written)
        {
            LOG_ERROR("Could not persist skill palette reset for {}", ecs::PlayerRuntime::GetPlayerID(e));
            if (auto* desc = ecs::PlayerRuntime::GetDesc(e)) desc->SetPhase(PHASE_CLOSE);
            return;
        }
        auriga::item::PersonalSkillPalette blank{};
        blank.fill(auriga::item::SkillLayers{});
        InstallSkillPalette(e, blank);
    })) return;
    ++g_registry.get_or_emplace<PersonalPaletteGeneration>(e).value;
#endif
    if (refund)
    {
        ecs::PointSystem::Change(e, POINT_SKILL,
            4 + (ecs::PointSystem::GetLevel(e) - 5) - ecs::PointSystem::Get(e, POINT_SKILL));
        levels = TryGetSkillLevels(e);
        if (!levels || !levels->loaded) return;
    }
	std::vector<std::pair<uint32_t, TPlayerSkill>> preserved;
    // Expansion training uses its own point budget and is not reset/refunded by legacy scrolls.
    for (uint32_t id=WarriorExpansion::FirstSkill;id<=WarriorExpansion::LastSkill;++id)
        preserved.emplace_back(id,levels->levels[id]);
	for (const uint32_t skillId : s_adwSubSkillVnums)
	{
		if (skillId < SKILL_MAX_NUM)
			preserved.emplace_back(skillId, levels->levels[skillId]);
	}

	levels->levels.fill(TPlayerSkill {});
	for (const auto& [skillId, value] : preserved)
		levels->levels[skillId] = value;

	ecs::PointSystem::Compute(e);
	SendSkillLevelPacket(e);
	MarkDirty(e);

#ifdef __SKILL_COLOR_SYSTEM__
	if (!g_registry.valid(e))
		return;
	auto& colors = g_registry.get_or_emplace<ecs::SkillColor>(e);
	std::memset(colors.data, 0, sizeof(colors.data));
	TSkillColor packet {};
	std::memcpy(packet.dwSkillColor, colors.data, sizeof(colors.data));
	packet.player_id = ecs::PlayerRuntime::GetPlayerID(e);
	db_clientdesc->DBPacketHeader(HEADER_GD_SKILL_COLOR_SAVE, 0, sizeof(TSkillColor));
	db_clientdesc->Packet(&packet, sizeof(TSkillColor));
#endif
}

void ResetSkill(entt::entity e)
{
    if (!DeferTypedBookMutation(e, [e]{ ResetSkill(e); })) ResetCharacterSkills(e, false);
}

void ClearSkill(entt::entity e)
{
    if (!DeferTypedBookMutation(e, [e]{ ClearSkill(e); })) ResetCharacterSkills(e, true);
}

void ClearSubSkill(entt::entity e)
{
    if(DeferTypedBookMutation(e,[=]{SkillSystem::ClearSubSkill(e);}))return;
	auto* levels = TryGetSkillLevels(e);
	if (!levels || !levels->loaded)
		return;

	ecs::PointSystem::Change(e, POINT_SUB_SKILL,
		ecs::PointSystem::GetLevel(e) < 10 ? 0 :
		(ecs::PointSystem::GetLevel(e) - 9) - ecs::PointSystem::Get(e, POINT_SUB_SKILL));
	levels = TryGetSkillLevels(e);
	if (!levels || !levels->loaded)
		return;

	const TPlayerSkill clean {};
	for (const uint32_t skillId : s_adwSubSkillVnums)
	{
		if (skillId < SKILL_MAX_NUM)
			levels->levels[skillId] = clean;
	}
	ecs::PointSystem::Compute(e);
	SendSkillLevelPacket(e);
	MarkDirty(e);
}

bool ResetOneSkill(entt::entity e, uint32_t skillId)
{
    if(g_registry.valid(e) && g_registry.all_of<ecs::TypedItemBusy>(e))return false;
    if (WarriorExpansion::IsSkill(skillId)) return false;
	auto* levels = TryGetSkillLevels(e);
	if (!levels || !levels->loaded || skillId >= SKILL_MAX_NUM)
		return false;

	uint8_t level = levels->levels[skillId].bLevel;
	levels->levels[skillId] = TPlayerSkill {};
	ecs::PointSystem::Change(e, POINT_SKILL, std::min<uint8_t>(level, 17));
	LogManager::instance().CharLog(e, skillId, "ONE_SKILL_RESET_BY_SCROLL", "");
	ecs::PointSystem::Compute(e);
	SendSkillLevelPacket(e);
	MarkDirty(e);
	return true;
}

} // namespace SkillSystem

void SkillSystem::SetSkillNextReadTimeCapped(entt::entity e, uint32_t dwVnum, time_t time)
{
#ifdef ENABLE_NEW_PASSIVE_SKILLS
    if ((dwVnum >= SKILL_ANTI_PALBANG) && (dwVnum <= SKILL_ANTI_BYEURAK))
        time = uint32_t(get_global_time() + (3600 * 3));
    else if ((dwVnum >= SKILL_HELP_PALBANG) && (dwVnum <= SKILL_HELP_BYEURAK))
        time = uint32_t(get_global_time() + (3600 * 2));
#endif

    if ((SkillSystem::GetSkillMasterType(e, dwVnum) == SKILL_MASTER) && (dwVnum >= SKILL_SAMYEON) && (dwVnum <= SKILL_JEUNGRYEOK))
        time = uint32_t(get_global_time() + 3600);

    SkillSystem::SetSkillNextReadTime(e, dwVnum, time);
}

bool SkillSystem::LearnGrandMasterSkill(entt::entity e, uint32_t dwSkillVnum)
{
    if(g_registry.valid(e) && g_registry.all_of<ecs::TypedItems>(e))return false;
	CSkillProto * pkSk = CSkillManager::instance().Get(dwSkillVnum);

	if (!pkSk)
		return false;

	if (!SkillSystem::IsLearnableSkill(e, dwSkillVnum))
	{
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 398, "");
#endif
		return false;
	}

	LOG_INFO("learn grand master skill[{}] cur {}, next {}", dwSkillVnum, get_global_time(), SkillSystem::GetSkillNextReadTime(e, dwSkillVnum));

	if (pkSk->dwType == 0)
	{
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 265, "");
#endif
		return false;
	}

	if (SkillSystem::GetSkillMasterType(e, dwSkillVnum) != SKILL_GRAND_MASTER) {
#ifdef TEXTS_IMPROVEMENT
		if (SkillSystem::GetSkillMasterType(e, dwSkillVnum) > SKILL_GRAND_MASTER) {
			ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 422, "");
		} else {
			ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 421, "");
		}
#endif
		return false;
	}

	std::string strTrainSkill;
	{
		std::ostringstream os;
		os << "training_grandmaster_skill.skill" << dwSkillVnum;
		strTrainSkill = os.str();
	}

	uint8_t bLastLevel = SkillSystem::GetSkillLevel(e, dwSkillVnum);
	int idx = MIN(9, SkillSystem::GetSkillLevel(e, dwSkillVnum) - 30);

	LOG_INFO("LearnGrandMasterSkill {} table idx {} value {}", ecs::PlayerRuntime::GetName(e), idx, aiGrandMasterSkillBookCountForLevelUp[idx]);

	int iTotalReadCount = ecs::PlayerRuntime::GetQuestFlag(e, strTrainSkill) + 1;
	ecs::PlayerRuntime::SetQuestFlag(e, strTrainSkill, iTotalReadCount);

	int iMinReadCount = aiGrandMasterSkillBookMinCount[idx];
	int iMaxReadCount = aiGrandMasterSkillBookMaxCount[idx];

	int iBookCount = aiGrandMasterSkillBookCountForLevelUp[idx];

	if (AffectSystem::FindAffect(e, AFFECT_SKILL_BOOK_BONUS))
	{
		if (iBookCount&1)
			iBookCount = iBookCount / 2 + 1;
		else
			iBookCount = iBookCount / 2;

		AffectSystem::RemoveAffect(e, AFFECT_SKILL_BOOK_BONUS);
	}

	int n = number(1, iBookCount);
	LOG_INFO("Number({})", n);

	time_t nextTime = get_global_time() + number(g_dwSkillBookNextReadMin, g_dwSkillBookNextReadMax);

	LOG_INFO("GrandMaster SkillBookCount min {} cur {} max {} (next_time={})", iMinReadCount, iTotalReadCount, iMaxReadCount, nextTime);

	bool bSuccess = n == 2;

	if (iTotalReadCount < iMinReadCount)
		bSuccess = false;
	if (iTotalReadCount > iMaxReadCount)
		bSuccess = true;

	if (bSuccess)
	{
		SkillSystem::SkillLevelUp(e, dwSkillVnum, SkillSystem::SKILL_UP_BY_QUEST);
	}

	SkillSystem::SetSkillNextReadTimeCapped(e, dwSkillVnum, nextTime);

	if (bLastLevel == SkillSystem::GetSkillLevel(e, dwSkillVnum))
	{
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 397, "");
#endif
		LogManager::instance().CharLog(e, dwSkillVnum, "GM_READ_FAIL", "");
		return false;
	}

#ifdef TEXTS_IMPROVEMENT
	ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 304, "");
#endif
	LogManager::instance().CharLog(e, dwSkillVnum, "GM_READ_SUCCESS", "");
	return true;
}

bool SkillSystem::LearnSkillByBook(entt::entity e, uint32_t dwSkillVnum, uint8_t bProb)
{
    if(g_registry.valid(e) && g_registry.all_of<ecs::TypedItems>(e))return false;
	const CSkillProto* pkSk = CSkillManager::instance().Get(dwSkillVnum);

	if (!pkSk)
		return false;

	if (!SkillSystem::IsLearnableSkill(e, dwSkillVnum))
	{
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 398, "");
#endif
		return false;
	}

#ifdef ENABLE_NEW_PASSIVE_SKILLS
	if (!SkillSystem::CanIncreaseSkill(e, dwSkillVnum, true))
		return false;
#endif

	int64_t need_exp = 0;
#ifndef DISABLE_SKILL_BOOK_NEED_EXP
	if (ShouldCheckSkillBookExp(e))
	{
		need_exp = 20000;
		if (ecs::PlayerRuntime::GetExp(e) < need_exp)
		{
#ifdef TEXTS_IMPROVEMENT
			ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 247, "");
#endif
			return false;
		}
	}
#endif
	if (pkSk->dwType != 0)
	{
#ifdef ENABLE_NEW_PASSIVE_SKILLS
		if ((SkillSystem::GetSkillMasterType(e, dwSkillVnum) != SKILL_MASTER) && ((dwSkillVnum < SKILL_ANTI_PALBANG) || (dwSkillVnum > SKILL_ANTI_BYEURAK)))
#else
		if (SkillSystem::GetSkillMasterType(e, dwSkillVnum) != SKILL_MASTER)
#endif
		{
#ifdef TEXTS_IMPROVEMENT
			if (SkillSystem::GetSkillMasterType(e, dwSkillVnum) > SKILL_MASTER) {
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 423, "");
			}
			else {
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 424, "");
			}
#endif
			return false;
		}
	}

#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if (WarriorExpansion::IsSkill(dwSkillVnum)) return WarriorExpansion::ReadBook(e,dwSkillVnum,need_exp);
#endif

#ifdef ENABLE_NEW_SECONDARY_SKILLS
	if ((get_global_time() < SkillSystem::GetSkillNextReadTime(e, dwSkillVnum)) && ((dwSkillVnum == NEW_SUPPORT_SKILL_ATTACK) || (dwSkillVnum == NEW_SUPPORT_SKILL_YANG) || (dwSkillVnum == NEW_SUPPORT_SKILL_MONSTERS) || (dwSkillVnum == NEW_SUPPORT_SKILL_HP))) {
		if (AffectSystem::FindAffect(e, AFFECT_SKILL_NO_BOOK_DELAY))
		{
			AffectSystem::RemoveAffect(e, AFFECT_SKILL_NO_BOOK_DELAY);
#ifdef TEXTS_IMPROVEMENT
			ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 465, "");
#endif
		}
		else
		{
			int iTime = SkillSystem::GetSkillNextReadTime(e, dwSkillVnum) - get_global_time();
			int iHours = iTime / 3600;
			int iMinutes = (iTime - (iHours * 3600)) / 60;
#ifdef TEXTS_IMPROVEMENT
			ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 91, "%d#%d", iHours, iMinutes);
#endif
			return false;
		}
	}

	if ((get_global_time() < SkillSystem::GetSkillNextReadTime(e, dwSkillVnum)) && (dwSkillVnum != NEW_SUPPORT_SKILL_ATTACK) && (dwSkillVnum != NEW_SUPPORT_SKILL_YANG) && (dwSkillVnum != NEW_SUPPORT_SKILL_MONSTERS) && (dwSkillVnum != NEW_SUPPORT_SKILL_HP))
#else
	if (get_global_time() < SkillSystem::GetSkillNextReadTime(e, dwSkillVnum))
#endif
	{
		if (!(test_server && quest::CQuestManager::instance().GetEventFlag("no_read_delay")))
		{
			if (AffectSystem::FindAffect(e, AFFECT_SKILL_NO_BOOK_DELAY))
			{
				AffectSystem::RemoveAffect(e, AFFECT_SKILL_NO_BOOK_DELAY);
#ifdef TEXTS_IMPROVEMENT
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 465, "");
#endif
			}
			else
			{
#ifdef ENABLE_NEW_PASSIVE_SKILLS
				int iTime = SkillSystem::GetSkillNextReadTime(e, dwSkillVnum) - get_global_time();
				int iHours = iTime / 3600;
				int iMinutes = (iTime - (iHours * 3600)) / 60;
#ifdef TEXTS_IMPROVEMENT
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 91, "%d#%d", iHours, iMinutes);
#endif
#else
				SkillSystem::SkillLearnWaitMoreTimeMessage(e, SkillSystem::GetSkillNextReadTime(e, dwSkillVnum) - get_global_time());
#endif
				return false;
			}
		}
	}

	uint8_t bLastLevel = SkillSystem::GetSkillLevel(e, dwSkillVnum);

	if (bProb != 0)
	{
		if (AffectSystem::FindAffect(e, AFFECT_SKILL_BOOK_BONUS))
		{
			bProb += bProb / 2;
			AffectSystem::RemoveAffect(e, AFFECT_SKILL_BOOK_BONUS);
		}

		LOG_INFO("LearnSkillByBook Pct {} prob {}", dwSkillVnum, bProb);

		if (number(1, 100) <= bProb)
		{
			if (test_server)
				LOG_INFO("LearnSkillByBook {} SUCC", dwSkillVnum);

			SkillSystem::SkillLevelUp(e, dwSkillVnum, SkillSystem::SKILL_UP_BY_BOOK);
		}
		else
		{
			if (test_server)
				LOG_INFO("LearnSkillByBook {} FAIL", dwSkillVnum);
		}
	}

#ifdef ENABLE_NEW_PASSIVE_SKILLS
	else if ((dwSkillVnum >= SKILL_ANTI_PALBANG) && (dwSkillVnum <= SKILL_ANTI_BYEURAK) && (bLastLevel < 30)) {
		quest::CQuestManager& q = quest::CQuestManager::instance();
		quest::PC* pPC = q.GetPC(ecs::PlayerRuntime::GetPlayerID(e));
		if (!pPC)
			return false;

		int aiSkillBookCount[30] = {
										1, 1, 1, 2, 2, 2, 3, 3, 3, 4,
										0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
										4, 5, 6, 7, 8, 9, 10, 13, 15, 19
		};

		int needBookCount = aiSkillBookCount[SkillSystem::GetSkillLevel(e, dwSkillVnum)];

		char szFlag[128 + 1];
		memset(szFlag, 0, sizeof(szFlag));
		snprintf(szFlag, sizeof(szFlag), "training_%d.count", dwSkillVnum);

		int iReadCount = pPC->GetFlag(szFlag);
		int percent = 30;

		if (AffectSystem::FindAffect(e, AFFECT_SKILL_BOOK_BONUS)) {
			percent = 20;
			AffectSystem::RemoveAffect(e, AFFECT_SKILL_BOOK_BONUS);
		}
#ifndef DISABLE_SKILL_BOOK_NEED_EXP
		if (need_exp > 0) ecs::PointSystem::Change(e, POINT_EXP, -need_exp);
#endif
		if (number(1, 100) > percent) {
			if (iReadCount >= needBookCount) {
				SkillSystem::SetSkillLevel(e, dwSkillVnum, bLastLevel + 1);

				ecs::PointSystem::Compute(e);
				SkillSystem::SendSkillLevelPacket(e);
				pPC->SetFlag(szFlag, 0);
#ifdef TEXTS_IMPROVEMENT
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 304, "");
#endif
				LogManager::instance().CharLog(e, dwSkillVnum, "READ_SUCCESS", "");
				return true;
			}
			else {
				pPC->SetFlag(szFlag, iReadCount + 1);
#ifdef TEXTS_IMPROVEMENT
				switch (number(1, 3)) {
				case 1:
					ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 319, "");
					break;
				case 2:
					ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 318, "");
					break;
				case 3:
				default:
					ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 320, "");
					break;
				}
#endif

#ifdef TEXTS_IMPROVEMENT
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 492, "%d", (needBookCount - iReadCount));
#endif
				return true;
			}
		}
	}
#endif

#ifdef ENABLE_NEW_SECONDARY_SKILLS
	else if ((dwSkillVnum == NEW_SUPPORT_SKILL_ATTACK) || (dwSkillVnum == NEW_SUPPORT_SKILL_YANG) || (dwSkillVnum == NEW_SUPPORT_SKILL_MONSTERS) || (dwSkillVnum == NEW_SUPPORT_SKILL_HP)) {
		quest::CQuestManager& q = quest::CQuestManager::instance();
		quest::PC* pPC = q.GetPC(ecs::PlayerRuntime::GetPlayerID(e));
		if (!pPC)
			return false;

		int aiSkillBookCount[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, };
		int needBookCount = aiSkillBookCount[SkillSystem::GetSkillLevel(e, dwSkillVnum)];

		char szFlag[128 + 1];
		memset(szFlag, 0, sizeof(szFlag));
		snprintf(szFlag, sizeof(szFlag), "training_%d.count", dwSkillVnum);

		int iReadCount = pPC->GetFlag(szFlag);
		int percent = 30;

		if (AffectSystem::FindAffect(e, AFFECT_SKILL_BOOK_BONUS)) {
			percent = 10;
			AffectSystem::RemoveAffect(e, AFFECT_SKILL_BOOK_BONUS);
		}

#ifndef DISABLE_SKILL_BOOK_NEED_EXP
		 if (need_exp > 0) ecs::PointSystem::Change(e, POINT_EXP, -need_exp);
#endif
		if (number(1, 100) > percent) {
			if (iReadCount >= needBookCount) {
				SkillSystem::SkillLevelUp(e, dwSkillVnum, SkillSystem::SKILL_UP_BY_BOOK);
				pPC->SetFlag(szFlag, 0);
#ifdef TEXTS_IMPROVEMENT
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 304, "");
#endif
				LogManager::instance().CharLog(e, dwSkillVnum, "READ_SUCCESS", "");
				return true;
			}
			else {
				pPC->SetFlag(szFlag, iReadCount + 1);
#ifdef TEXTS_IMPROVEMENT
				switch (number(1, 3)) {
				case 1:
					ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 319, "");
					break;
				case 2:
					ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 318, "");
					break;
				case 3:
				default:
					ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 320, "");
					break;
				}
#endif

#ifdef TEXTS_IMPROVEMENT
				ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 492, "%d", (needBookCount - iReadCount));
#endif
				return true;
			}
		}
	}
#endif

	else
	{
		int idx = MIN(9, SkillSystem::GetSkillLevel(e, dwSkillVnum) - 20);

		LOG_INFO("LearnSkillByBook {} table idx {} value {}", ecs::PlayerRuntime::GetName(e), idx, aiSkillBookCountForLevelUp[idx]);

		{
			int need_bookcount = 0;

#ifndef DISABLE_SKILL_BOOK_NEED_EXP
			 if (need_exp > 0) ecs::PointSystem::Change(e, POINT_EXP, -need_exp);
#endif
			quest::CQuestManager& q = quest::CQuestManager::instance();
			quest::PC* pPC = q.GetPC(ecs::PlayerRuntime::GetPlayerID(e));

			if (pPC)
			{
				char flag[128 + 1];
				memset(flag, 0, sizeof(flag));
				snprintf(flag, sizeof(flag), "traning_master_skill.%u.read_count", dwSkillVnum);

				int read_count = pPC->GetFlag(flag);
				int percent = 30;
				if (AffectSystem::FindAffect(e, AFFECT_SKILL_BOOK_BONUS))
				{
					percent = 0;
					if ((dwSkillVnum >= SKILL_HELP_PALBANG) && (dwSkillVnum <= SKILL_HELP_BYEURAK))
						percent = 20;

					AffectSystem::RemoveAffect(e, AFFECT_SKILL_BOOK_BONUS);
				}

				if (number(1, 100) > percent)
				{
#ifdef ENABLE_MASTER_SKILLBOOK_NO_STEPS
					if (true)
#else
					if (read_count >= need_bookcount)
#endif
					{
						SkillSystem::SkillLevelUp(e, dwSkillVnum, SkillSystem::SKILL_UP_BY_BOOK);
						pPC->SetFlag(flag, 0);

#ifdef TEXTS_IMPROVEMENT
						ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 304, "");
#endif
						LogManager::instance().CharLog(e, dwSkillVnum, "READ_SUCCESS", "");
						return true;
					}
					else
					{
						pPC->SetFlag(flag, read_count + 1);
#ifdef TEXTS_IMPROVEMENT
						switch (number(1, 3)) {
						case 1:
							ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 319, "");
							break;
						case 2:
							ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 318, "");
							break;
						case 3:
						default:
							ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 320, "");
							break;
						}
#endif
#ifdef TEXTS_IMPROVEMENT
						ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 492, "%d", (need_bookcount - read_count));
#endif
						return true;
					}
				}
			}
		}
	}

	if (bLastLevel != SkillSystem::GetSkillLevel(e, dwSkillVnum))
	{
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 304, "");
#endif
		LogManager::instance().CharLog(e, dwSkillVnum, "READ_SUCCESS", "");
	}
	else
	{
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 397, "");
#endif
		LogManager::instance().CharLog(e, dwSkillVnum, "READ_FAIL", "");
	}

	return true;
}

// char_skill.cpp slice E + remaining helpers migrated

bool TSkillUseInfo::HitOnce(uint32_t dwVnum)
{
	if (!bUsed)
		return false;

	LOG_INFO("__HitOnce NextUse {} current {} count {} scount {}", dwNextSkillUsableTime, get_dword_time(), iHitCount, iSplashCount);

	if (dwNextSkillUsableTime && dwNextSkillUsableTime<get_dword_time() && dwVnum != SKILL_MUYEONG && dwVnum != SKILL_HORSE_WILDATTACK
#ifdef ENABLE_NEW_GYEONGGONG_SKILL
	 && dwVnum != SKILL_GYEONGGONG
#endif
	)
	{
		LOG_INFO("__HitOnce can't hit");

		return false;
	}

	if (iHitCount == -1)
	{
		LOG_INFO("__HitOnce OK {} {} {}", dwNextSkillUsableTime, get_dword_time(), iHitCount);
		return true;
	}

	if (iHitCount)
	{
		LOG_INFO("__HitOnce OK {} {} {}", dwNextSkillUsableTime, get_dword_time(), iHitCount);
		iHitCount--;
		return true;
	}
	return false;
}


bool TSkillUseInfo::UseSkill(bool isGrandMaster, entt::entity vid, uint32_t dwCooltime, int splashcount, int hitcount, int range)
{
	uint32_t dwCur = get_dword_time();

	if (bUsed && dwNextSkillUsableTime > dwCur)
	{
		LOG_INFO("cooltime is not over delta {}", dwNextSkillUsableTime - dwCur);
		iHitCount = 0;
		return false;
	}

	this->isGrandMaster = isGrandMaster;
	bUsed = true;

	if (dwCooltime)
		dwNextSkillUsableTime = dwCur + dwCooltime;
	else
		dwNextSkillUsableTime = 0;

	iRange = range;
	iMaxHitCount = iHitCount = hitcount;

	if (test_server)
		LOG_INFO("UseSkill NextUse {}  current {} cooltime {} hitcount {}/{}", dwNextSkillUsableTime, dwCur, dwCooltime, iHitCount, iMaxHitCount);

	dwVID = vid;
	iSplashCount = splashcount;
	return true;
}

int SkillSystem::GetChainLightningMaxCount(entt::entity e)
{
	return aiChainLightningCountBySkillLevel[MIN(SKILL_MAX_LEVEL, SkillSystem::GetSkillLevel(e, SKILL_CHAIN))];
}

int SkillSystem::GetChainLightningIndex(entt::entity e)
{
	const auto* state = (e != entt::null && g_registry.valid(e)) ? g_registry.try_get<ecs::ChainLightningState>(e) : nullptr;
	return state ? state->index : 0;
}

void SkillSystem::IncChainLightningIndex(entt::entity e)
{
	if (e != entt::null && g_registry.valid(e))
		++g_registry.get_or_emplace<ecs::ChainLightningState>(e).index;
}

void SkillSystem::AddChainLightningExcept(entt::entity e, entt::entity target)
{
	if (e != entt::null && g_registry.valid(e))
		g_registry.get_or_emplace<ecs::ChainLightningState>(e).excepts.insert(target);
}

void SkillSystem::ResetChainLightningIndex(entt::entity e)
{
	if (e != entt::null && g_registry.valid(e))
		g_registry.remove<ecs::ChainLightningState>(e);
}

// FFindNearVictim keeps this reference for one sectree walk; nothing in that
// walk adds or removes chain lightning state, so the storage does not move.
const std::unordered_set<entt::entity>& SkillSystem::GetChainLightningExcepts(entt::entity e)
{
	static const std::unordered_set<entt::entity> none;
	const auto* state = (e != entt::null && g_registry.valid(e)) ? g_registry.try_get<ecs::ChainLightningState>(e) : nullptr;
	return state ? state->excepts : none;
}

void SkillSystem::SetAffectedEunhyung(entt::entity e)
{
	if (e == entt::null || !g_registry.valid(e))
		return;

	g_registry.emplace_or_replace<ecs::EunhyungStrike>(e,
		static_cast<uint32_t>(SkillSystem::GetSkillPower(e, SKILL_EUNHYUNG)));
}

void SkillSystem::ClearAffectedEunhyung(entt::entity e)
{
	if (e != entt::null && g_registry.valid(e))
		g_registry.remove<ecs::EunhyungStrike>(e);
}

uint32_t SkillSystem::GetAffectedEunhyung(entt::entity e)
{
	if (e == entt::null || !g_registry.valid(e))
		return 0;

	const auto* strike = g_registry.try_get<ecs::EunhyungStrike>(e);
	return strike ? strike->power : 0;
}



#ifdef ENABLE_NEW_PASSIVE_SKILLS
#endif

void SkillSystem::SkillLevelUp(entt::entity e, uint32_t dwVnum, uint8_t bMethod)
{
    if(DeferTypedBookMutation(e,[=]{SkillSystem::SkillLevelUp(e,dwVnum,bMethod);}))return;
    if (WarriorExpansion::IsSkill(dwVnum)) {
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
        WarriorExpansion::LevelUp(e,dwVnum,bMethod);
#endif
        return;
    }
	if (!SkillSystem::HasSkillLevels(e))
		return;

	if (g_bSkillDisable)
		return;

	if (AffectSystem::IsPolymorphed(e))
	{
#ifdef TEXTS_IMPROVEMENT
		ecs::ChatSystem::SendNew(e, CHAT_TYPE_INFO, 313, "");
#endif
		return;
	}

#ifdef ENABLE_NEW_PASSIVE_SKILLS
	if (!SkillSystem::CanIncreaseSkill(e, dwVnum))
		return;
#endif

	if (SKILL_7_A_ANTI_TANHWAN <= dwVnum && dwVnum <= SKILL_8_D_ANTI_BYEURAK)
	{
		if (0 == SkillSystem::GetSkillLevel(e, dwVnum))
			return;
	}

	const CSkillProto* pkSk = CSkillManager::instance().Get(dwVnum);

	if (!pkSk)
	{
		LOG_ERROR("There is no such skill by number (vnum {})", dwVnum);
		return;
	}

	if (pkSk->dwVnum >= SKILL_MAX_NUM)
	{
		LOG_ERROR("Skill Vnum overflow (vnum {})", dwVnum);
		return;
	}

	if (!SkillSystem::IsLearnableSkill(e, dwVnum))
		return;

	if (pkSk->dwType != 0)
	{
		switch (SkillSystem::GetSkillMasterType(e, pkSk->dwVnum))
		{
			case SKILL_GRAND_MASTER:
				if (bMethod != SKILL_UP_BY_QUEST)
					return;
				break;

			case SKILL_PERFECT_MASTER:
				return;
		}
	}

	if (bMethod == SKILL_UP_BY_POINT)
	{
		if (SkillSystem::GetSkillMasterType(e, pkSk->dwVnum) != SKILL_NORMAL)
			return;

		if (IS_SET(pkSk->dwFlag, SKILL_FLAG_DISABLE_BY_POINT_UP))
			return;
	}
	else if (bMethod == SKILL_UP_BY_BOOK)
	{
		if (pkSk->dwType != 0)
			if (SkillSystem::GetSkillMasterType(e, pkSk->dwVnum) != SKILL_MASTER)
				return;
	}

	if (ecs::PointSystem::GetLevel(e) < pkSk->bLevelLimit)
		return;

	if (pkSk->preSkillVnum)
		if (SkillSystem::GetSkillMasterType(e, pkSk->preSkillVnum) == SKILL_NORMAL &&
			SkillSystem::GetSkillLevel(e, pkSk->preSkillVnum) < pkSk->preSkillLevel)
			return;

	if (!SkillSystem::GetSkillGroup(e))
		return;

	if (bMethod == SKILL_UP_BY_POINT)
	{
		int idx;

		switch (pkSk->dwType)
		{
			case 0:
				idx = POINT_SUB_SKILL;
				break;

			case 1:
			case 2:
			case 3:
			case 4:
			case 6:
				idx = POINT_SKILL;
				break;

			case 5:
				idx = POINT_HORSE_SKILL;
				break;

			default:
				LOG_ERROR("Wrong skill type {} skill vnum {}", pkSk->dwType, pkSk->dwVnum);
				return;
		}

		if (ecs::PointSystem::Get(e, idx) < 1)
			return;

		ecs::PointSystem::Change(e, idx, -1);
	}

	int SkillPointBefore = SkillSystem::GetSkillLevel(e, pkSk->dwVnum);
	SkillSystem::SetSkillLevel(e, pkSk->dwVnum, static_cast<uint8_t>(SkillSystem::GetSkillLevel(e, pkSk->dwVnum) + 1));

	if (pkSk->dwType != 0)
	{
		switch (SkillSystem::GetSkillMasterType(e, pkSk->dwVnum))
		{
			case SKILL_NORMAL:
				if (SkillSystem::GetSkillLevel(e, pkSk->dwVnum) >= 17)
				{
#ifdef ENABLE_FORCE2MASTERSKILL
					SkillSystem::SetSkillLevel(e, pkSk->dwVnum, 20);
#else
					if (ecs::PlayerRuntime::GetQuestFlag(e, "reset_scroll.force_to_master_skill") > 0)
					{
						SkillSystem::SetSkillLevel(e, pkSk->dwVnum, 20);
						ecs::PlayerRuntime::SetQuestFlag(e, "reset_scroll.force_to_master_skill", 0);
					}
					else
					{
						if (number(1, 21 - MIN(20, SkillSystem::GetSkillLevel(e, pkSk->dwVnum))) == 1)
							SkillSystem::SetSkillLevel(e, pkSk->dwVnum, 20);
					}
#endif
				}
				break;

			case SKILL_MASTER:
				if (SkillSystem::GetSkillLevel(e, pkSk->dwVnum) >= 30)
				{
					if (number(1, 31 - MIN(30, SkillSystem::GetSkillLevel(e, pkSk->dwVnum))) == 1)
						SkillSystem::SetSkillLevel(e, pkSk->dwVnum, 30);
				}
				break;

			case SKILL_GRAND_MASTER:
				if (SkillSystem::GetSkillLevel(e, pkSk->dwVnum) >= 40)
				{
					SkillSystem::SetSkillLevel(e, pkSk->dwVnum, 40);
				}
				break;
		}
	}

	char szSkillUp[1024];
	const std::string_view name = ecs::PlayerRuntime::GetName(e);

	snprintf(szSkillUp, sizeof(szSkillUp), "SkillUp: %.*s %u %d %d[Before:%d] type %u",
			static_cast<int>(name.size()), name.data(), pkSk->dwVnum,
			SkillSystem::GetSkillMasterType(e, pkSk->dwVnum),
			SkillSystem::GetSkillLevel(e, pkSk->dwVnum), SkillPointBefore, pkSk->dwType);

	LOG_INFO("{}", szSkillUp);

	LogManager::instance().CharLog(e, pkSk->dwVnum, "SKILLUP", szSkillUp);
	ecs::SessionSystem::Save(e);

	ecs::PointSystem::Compute(e);
	SkillSystem::SendSkillLevelPacket(e);
}


struct FFindNearVictim
{
	FFindNearVictim(entt::entity center, entt::entity attacker,
		const std::unordered_set<entt::entity>& excepts_set = empty_set_)
		: m_center(center),
	m_nextTarget(entt::null),
	m_attacker(attacker),
	m_count(0),
	m_excepts_set(excepts_set)
	{
	}

	void operator ()(entt::entity candidate)
	{
		if (!ecs::IsCharacter(candidate))
			return;

		if (!m_excepts_set.empty()) {
			if (m_excepts_set.find(candidate) != m_excepts_set.end())
				return;
		}

		if (m_center == candidate)
			return;

		if (!battle_is_attackable(m_attacker, candidate))
		{
			return;
		}

		if (abs(ecs::PlayerRuntime::GetX(m_center) - ecs::PlayerRuntime::GetX(candidate)) > 1000 || abs(ecs::PlayerRuntime::GetY(m_center) - ecs::PlayerRuntime::GetY(candidate)) > 1000)
			return;

		float fDist = DISTANCE_APPROX(ecs::PlayerRuntime::GetX(m_center) - ecs::PlayerRuntime::GetX(candidate), ecs::PlayerRuntime::GetY(m_center) - ecs::PlayerRuntime::GetY(candidate));

		if (fDist < 1000)
		{
			++m_count;

			if ((m_count == 1) || number(1, m_count) == 1)
				m_nextTarget = candidate;
		}
	}

	entt::entity GetVictim() const
	{
		return m_nextTarget;
	}

	entt::entity m_center;
	entt::entity m_nextTarget;
	entt::entity m_attacker;
	int		m_count;
	const std::unordered_set<entt::entity>& m_excepts_set;
private:
	static std::unordered_set<entt::entity> empty_set_;
};

std::unordered_set<entt::entity> FFindNearVictim::empty_set_;

struct chain_lightning_event_info : ecs::timers::Data
{
	entt::entity			dwVictim;
	entt::entity			dwChr;

	chain_lightning_event_info()
	: dwVictim(entt::null)
	, dwChr(entt::null)
	{
	}
};

int32_t ChainLightningEvent(ecs::timers::Context event, int32_t processing_time)
{
	chain_lightning_event_info * info = dynamic_cast<chain_lightning_event_info *>( event.Info() );
	const entt::entity victimEntity = info->dwVictim;
	const entt::entity character = info->dwChr;

	entt::entity target = entt::null;

	if (!ecs::IsCharacter(character) || !ecs::IsCharacter(victimEntity))
	{
		LOG_INFO("use chainlighting, but no character");
		return 0;
	}

	LOG_INFO("chainlighting event {}", ecs::PlayerRuntime::GetName(character).data());

	const entt::entity victimParty = ecs::SocialSystem::GetParty(victimEntity);

	if (victimParty != entt::null)
	{
		target = PartySystem::GetNextOwnership(victimParty, entt::null, ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity));
		if (target == victimEntity || !number(0, 2) || SkillSystem::GetChainLightningExcepts(character).count(target) != 0)
			target = entt::null;
	}

	if (target == entt::null)
	{
		// 1. Find Next victim
		FFindNearVictim f(victimEntity, character, SkillSystem::GetChainLightningExcepts(character));

		if (ecs::SpatialService::Owner(g_registry, victimEntity))
		{
			ecs::ForEachAround(g_registry, victimEntity, f);
			// 2. If exist, compute it again
			target = f.GetVictim();
		}
	}

	if (target != entt::null)
	{
		CombatSystem::CreateFly(victimEntity, FLY_CHAIN_LIGHTNING, target);
		if (character != entt::null)
			g_dispatcher.trigger(ecs::EvSkillUsed { character, SKILL_CHAIN });
		SkillSystem::ComputeSkill(character, SKILL_CHAIN, target);
		SkillSystem::AddChainLightningExcept(character, target);
	}
	else
	{
		LOG_INFO("{} use chainlighting, but find victim failed near {}", ecs::PlayerRuntime::GetName(character).data(), ecs::PlayerRuntime::GetName(victimEntity).data());
	}

	return 0;
}

void SetPolyVarForAttack(entt::entity character, CSkillProto * pkSk)
{
    if (const auto* weapon = ClonedWeaponView(character))
    {
        const auto magic = EquipmentScale(weapon->magicalAttackRaw, 1, 1000);
        pkSk->SetPointVar("wep", EquipmentScale(weapon->physicalAttackRaw, 1, 1000));
        pkSk->SetPointVar("mtk", magic);
        pkSk->SetPointVar("mwep", magic);
        return;
    }
    if (HasTypedEquipment(character))
    {
        const auto* stats=TypedEquipmentView(character);
        pkSk->SetPointVar("wep", stats ? EquipmentScale(stats->flat.physicalAttackRaw,1,1000) : 0);
        const auto magic=stats ? EquipmentScale(stats->flat.magicalAttackRaw,1,1000) : 0;
        pkSk->SetPointVar("mtk",magic);pkSk->SetPointVar("mwep",magic);return;
    }

	if (ecs::PlayerRuntime::IsPC(character)) {
        pkSk->SetPointVar("wep", 0);
        pkSk->SetPointVar("mtk", 0);
        pkSk->SetPointVar("mwep", 0);
    }
	else
	{
		const int iWep = ecs::IsCharacter(character)
			? number(CombatSystem::GetMobDamageMin(character), CombatSystem::GetMobDamageMax(character))
			: 0;
		pkSk->SetPointVar("wep", iWep);
		pkSk->SetPointVar("mwep", iWep);
		pkSk->SetPointVar("mtk", iWep);
	}
}

struct FuncSplashDamage
{
	FuncSplashDamage(int x, int y, CSkillProto * pkSk, entt::entity character, int iAmount, int iAG, int iMaxHit, bool bDisableCooltime, uint8_t bUseSkillPower)
		:
		m_x(x), m_y(y), m_pkSk(pkSk),
		m_character(character),
		m_iAmount(iAmount), m_iAG(iAG), m_iCount(0), m_iMaxHit(iMaxHit), m_bDisableCooltime(bDisableCooltime), m_bUseSkillPower(bUseSkillPower)
		{
		}


	void operator () (entt::entity victimEntity)
	{
		const entt::entity chr = m_character;
		const entt::entity chrVictim = victimEntity;

		if (DISTANCE_APPROX(m_x - ecs::PlayerRuntime::GetX(victimEntity), m_y - ecs::PlayerRuntime::GetY(victimEntity)) > m_pkSk->iSplashRange)
		{
			if(test_server)
				LOG_INFO("XXX target too far {}", ecs::PlayerRuntime::GetName(m_character).data());
			return;
		}

		if (!battle_is_attackable(chr, chrVictim))
		{
			if(test_server)
				LOG_INFO("XXX target not attackable {}", ecs::PlayerRuntime::GetName(m_character).data());
			return;
		}

		if (ecs::PlayerRuntime::IsPC(m_character))
			if (!(m_pkSk->dwVnum >= GUILD_SKILL_START && m_pkSk->dwVnum <= GUILD_SKILL_END))
				if (!m_bDisableCooltime && !WarriorExpansion::IsServerHit(m_character,m_pkSk->dwVnum) && !SkillSystem::ConsumeSkillHit(m_character, m_pkSk->dwVnum) && m_pkSk->dwVnum != SKILL_MUYEONG)
				{
					if(test_server)
						LOG_INFO("check guild skill {}", ecs::PlayerRuntime::GetName(m_character).data());
					return;
				}

		++m_iCount;

		int iDam;

		////////////////////////////////////////////////////////////////////////////////
		//float k = 1.0f * m_pkChr->GetSkillPower(m_pkSk->dwVnum) * m_pkSk->bMaxLevel / 100;
		//m_pkSk->kPointPoly2.SetVar("k", 1.0 * m_bUseSkillPower * m_pkSk->bMaxLevel / 100);
		m_pkSk->SetPointVar("k", 1.0 * m_bUseSkillPower * m_pkSk->bMaxLevel / 100);
		m_pkSk->SetPointVar("lv", ecs::PointSystem::GetLevel(m_character));
		m_pkSk->SetPointVar("iq", ecs::PointSystem::GetPrecise(m_character, POINT_IQ));
		m_pkSk->SetPointVar("str", ecs::PointSystem::GetPrecise(m_character, POINT_ST));
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if(WarriorExpansion::IsSkill(m_pkSk->dwVnum)) m_pkSk->SetPointVar("str",ExpansionStat(m_character));
#endif
		m_pkSk->SetPointVar("dex", ecs::PointSystem::GetPrecise(m_character, POINT_DX));
		m_pkSk->SetPointVar("con", ecs::PointSystem::GetPrecise(m_character, POINT_HT));
		m_pkSk->SetPointVar("def", ecs::PointSystem::GetPrecise(m_character, POINT_DEF_GRADE));
		m_pkSk->SetPointVar("odef", ecs::PointSystem::GetPrecise(m_character, POINT_DEF_GRADE) - ecs::PointSystem::GetPrecise(m_character, POINT_DEF_GRADE_BONUS));
		m_pkSk->SetPointVar("horse_level", MountSystem::GetHorseLevel(m_character));

		//int iPenetratePct = (int)(1 + k*4);
		bool bIgnoreDefense = false;

		if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_PENETRATE))
		{
			int iPenetratePct = (int) m_pkSk->kPointPoly2.Eval();

			if ((number(1, 100000000) / 1000000.0) <= iPenetratePct)
				bIgnoreDefense = true;
		}

		bool bIgnoreTargetRating = false;

		if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_IGNORE_TARGET_RATING))
		{
			int iPct = (int) m_pkSk->kPointPoly2.Eval();

			if (number(1, 100) <= iPct)
				bIgnoreTargetRating = true;
		}

		m_pkSk->SetPointVar("ar", CalcAttackRating(chr, chrVictim, bIgnoreTargetRating));

		#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
        if(WarriorExpansion::IsSkill(m_pkSk->dwVnum))
            m_pkSk->SetPointVar("atk",ExpansionAttack(chr,chrVictim,bIgnoreTargetRating));
        else
#endif
        if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_USE_MELEE_DAMAGE))
			m_pkSk->SetPointVar("atk", CalcMeleeDamage(chr, chrVictim, true, bIgnoreTargetRating));
		else if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_USE_ARROW_DAMAGE))
		{

			if (CombatSystem::CanShootBow(m_character))
				m_pkSk->SetPointVar("atk", CalcArrowDamage(chr, chrVictim, true));
			else
				m_pkSk->SetPointVar("atk", 0);
		}

		if (m_pkSk->bPointOn == POINT_MOV_SPEED)
			m_pkSk->kPointPoly.SetVar("maxv", ecs::PointSystem::GetLimitPoint(victimEntity, POINT_MOV_SPEED));

		m_pkSk->SetPointVar("maxhp", ecs::PointSystem::GetMaxHP(victimEntity));
		m_pkSk->SetPointVar("maxsp", ecs::PointSystem::GetMaxSP(victimEntity));

		m_pkSk->SetPointVar("chain", SkillSystem::GetChainLightningIndex(m_character));
		SkillSystem::IncChainLightningIndex(m_character);

		bool bUnderEunhyung = SkillSystem::GetAffectedEunhyung(m_character) > 0;

		m_pkSk->SetPointVar("ek", SkillSystem::GetAffectedEunhyung(m_character)*1./100);
		//SkillSystem::ClearAffectedEunhyung(m_character);
		SetPolyVarForAttack(m_character, m_pkSk);

		int iAmount = 0;

		if (SkillSystem::GetUsedSkillMasterType(m_character, m_pkSk->dwVnum) >= SKILL_GRAND_MASTER)
		{
			iAmount =
#ifdef ENABLE_NEW_GYEONGGONG_SKILL
			m_pkSk->dwVnum == SKILL_GYEONGGONG ? (int) m_pkSk->kPointPoly2.Eval() : (int) m_pkSk->kMasterBonusPoly.Eval();
#else
			(int) m_pkSk->kMasterBonusPoly.Eval();
#endif
			;
		}
		else
		{
			iAmount =
#ifdef ENABLE_NEW_GYEONGGONG_SKILL
		m_pkSk->dwVnum == SKILL_GYEONGGONG ? (int) m_pkSk->kPointPoly2.Eval() : (int) m_pkSk->kPointPoly.Eval()
#else
		(int) m_pkSk->kPointPoly.Eval()
#endif
			;
		}
		////////////////////////////////////////////////////////////////////////////////
		iAmount =
#ifdef ENABLE_NEW_GYEONGGONG_SKILL
		m_pkSk->dwVnum == SKILL_GYEONGGONG ? iAmount : -iAmount
#else
		-iAmount
#endif
		;

		if (m_pkSk->dwVnum == SKILL_AMSEOP)
		{
			float fDelta = GetDegreeDelta(ecs::PlayerRuntime::GetRotation(m_character), ecs::PlayerRuntime::GetRotation(victimEntity));
			float adjust;

			if (fDelta < 35.0f)
			{
				adjust = 1.5f;

				if (bUnderEunhyung)
					adjust += 0.5f;

				if (CombatWeaponSubtype(m_character) == WEAPON_DAGGER)
				{
					adjust += 0.5f;
				}
			}
			else
			{
				adjust = 1.0f;

				if (bUnderEunhyung)
					adjust += 0.5f;

				if (CombatWeaponSubtype(m_character) == WEAPON_DAGGER)
					adjust += 0.5f;
			}

			iAmount = (int) (iAmount * adjust);
		}
		else if (m_pkSk->dwVnum == SKILL_GUNGSIN)
		{
			float adjust = 1.0;

			if (CombatWeaponSubtype(m_character) == WEAPON_DAGGER)
			{
				adjust = 1.35f;
			}

			iAmount = (int) (iAmount * adjust);
		}
		////////////////////////////////////////////////////////////////////////////////
		//LOG_INFO(0, "name: %s skill: %s amount %d to %s", ecs::PlayerRuntime::GetName(m_character).data(), m_pkSk->szName, iAmount, ecs::PlayerRuntime::GetName(victimEntity).data());
		iDam = CalcBattleDamage(iAmount, ecs::PointSystem::GetLevel(m_character), ecs::PointSystem::GetLevel(victimEntity));
		if (ecs::PlayerRuntime::IsPC(m_character) && SkillSystem::GetSkillMainTarget(m_character, m_pkSk->dwVnum) != victimEntity)
		{
			iDam = (int) (iDam * m_pkSk->kSplashAroundDamageAdjustPoly.Eval());
		}

#ifdef ENABLE_NEW_GYEONGGONG_SKILL
		if (m_pkSk->dwVnum == SKILL_GYEONGGONG) {
			iDam = iAmount;
		}
#endif

		EDamageType dt = DAMAGE_TYPE_NONE;

		auto skillAttr=m_pkSk->bSkillAttrType;
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
        if(WarriorExpansion::IsSkill(m_pkSk->dwVnum)) {
            if(ecs::PlayerRuntime::GetJob(m_character)==3) skillAttr=SKILL_ATTR_TYPE_MAGIC;
            else if(ExpansionUsesBow(m_character)) skillAttr=SKILL_ATTR_TYPE_RANGE;
        }
#endif
        switch (skillAttr)
		{
			case SKILL_ATTR_TYPE_NORMAL:
				break;

			case SKILL_ATTR_TYPE_MELEE:
				{
					dt = DAMAGE_TYPE_MELEE;

					if (HasCombatWeapon(m_character)) {
						switch (CombatWeaponSubtype(m_character))
						{
							case WEAPON_SWORD:
							{
								double lValue = ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_SWORD);
#ifdef ENABLE_NEW_BONUS_TALISMAN
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_ATTBONUS_IRR_SPADA);
#endif
#ifdef ENABLE_NEW_COMMON_BONUSES
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_IRR_WEAPON_DEFENSE);
#endif
								lValue = lValue < 0 ? 0 :  lValue;
								iDam = iDam * (100 - lValue) / 100;
								break;
							}
							case WEAPON_TWO_HANDED:
							{
								double lValue = ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_TWOHAND);
#ifdef ENABLE_NEW_BONUS_TALISMAN
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_ATTBONUS_IRR_SPADONE);
#endif
#ifdef ENABLE_NEW_COMMON_BONUSES
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_IRR_WEAPON_DEFENSE);
#endif
								lValue = lValue < 0 ? 0 :  lValue;
								iDam = iDam * (100 - lValue) / 100;
								break;
							}
							case WEAPON_DAGGER:
							{
								double lValue = ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_DAGGER);
#ifdef ENABLE_NEW_BONUS_TALISMAN
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_ATTBONUS_IRR_PUGNALE);
#endif
#ifdef ENABLE_NEW_COMMON_BONUSES
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_IRR_WEAPON_DEFENSE);
#endif
								lValue = lValue < 0 ? 0 :  lValue;
								iDam = iDam * (100 - lValue) / 100;
								break;
							}
							case WEAPON_BELL:
							{
								double lValue = ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_BELL);
#ifdef ENABLE_NEW_BONUS_TALISMAN
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_ATTBONUS_IRR_CAMPANA);
#endif
#ifdef ENABLE_NEW_COMMON_BONUSES
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_IRR_WEAPON_DEFENSE);
#endif
								lValue = lValue < 0 ? 0 :  lValue;
								iDam = iDam * (100 - lValue) / 100;
								break;
							}
							case WEAPON_FAN:
							{
								double lValue = ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_FAN);
#ifdef ENABLE_NEW_BONUS_TALISMAN
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_ATTBONUS_IRR_VENTAGLIO);
#endif
#ifdef ENABLE_NEW_COMMON_BONUSES
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_IRR_WEAPON_DEFENSE);
#endif
								lValue = lValue < 0 ? 0 :  lValue;
								iDam = iDam * (100 - lValue) / 100;
								break;
							}
							case WEAPON_BOW:
							{
								double lValue = ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_BOW);
#ifdef ENABLE_NEW_BONUS_TALISMAN
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_ATTBONUS_IRR_FRECCIA);
#endif
#ifdef ENABLE_NEW_COMMON_BONUSES
								lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_IRR_WEAPON_DEFENSE);
#endif
								lValue = lValue < 0 ? 0 :  lValue;
								iDam = iDam * (100 - lValue) / 100;
								break;
							}
							default:
								break;
						}
					}

					if (!bIgnoreDefense) {
						iDam -= EquipmentEffectiveDefense(m_character, ecs::PointSystem::Get(victimEntity, POINT_DEF_GRADE));
					}

					break;
				}
			case SKILL_ATTR_TYPE_RANGE: {
				dt = DAMAGE_TYPE_RANGE;
				double lValue = ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_BOW);
#ifdef ENABLE_NEW_BONUS_TALISMAN
				lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_ATTBONUS_IRR_FRECCIA);
#endif
#ifdef ENABLE_NEW_COMMON_BONUSES
				lValue -= ecs::PointSystem::GetPrecise(m_character, POINT_IRR_WEAPON_DEFENSE);
#endif
				lValue = lValue < 0 ? 0 : lValue;
				iDam = iDam * (100 - lValue) / 100;
				break;
			}

			case SKILL_ATTR_TYPE_MAGIC:
				dt = DAMAGE_TYPE_MAGIC;
				iDam = CalcAttBonus(chr, chrVictim, iDam);
				//iDam -= ecs::PointSystem::GetPrecise(victimEntity, POINT_MAGIC_DEF_GRADE);
//#ifdef ENABLE_MAGIC_REDUCTION_SYSTEM
//				{
//					double resist_magic = MINMAX(0, ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_MAGIC), 100);
//					double resist_magic_reduction = MINMAX(0, (ecs::PlayerRuntime::GetJob(m_pkChr->GetEntityHandle())==JOB_SURA) ? ecs::PointSystem::GetPrecise(m_character, POINT_RESIST_MAGIC_REDUCTION)/2 : ecs::PointSystem::GetPrecise(m_character, POINT_RESIST_MAGIC_REDUCTION), 50);
//					const int total_res_magic = MINMAX(0, resist_magic - resist_magic_reduction, 100);
//					iDam = iDam * (100 - total_res_magic) / 100;
				iDam = iDam * (100 - (int)(ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_MAGIC) / 2)) / 100;
//#endif
				break;

			default:
				LOG_ERROR("Unknown skill attr type {} vnum {}", m_pkSk->bSkillAttrType, m_pkSk->dwVnum);
				break;
		}

		//
		//
		//
		if (ecs::PlayerRuntime::IsNPC(victimEntity))
		{
			if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_WIND))
			{
				iDam = iDam * (100 - ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_WIND)) / 100;
			}

			if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_ELEC))
			{
				iDam = iDam * (100 - ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_ELEC)) / 100;
			}

			if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_FIRE))
			{
				iDam = iDam * (100 - ecs::PointSystem::GetPrecise(victimEntity, POINT_RESIST_FIRE)) / 100;
			}
		}

		if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_COMPUTE_MAGIC_DAMAGE))
			dt = DAMAGE_TYPE_MAGIC;

		if (CombatSystem::CanBeginFight(victimEntity))
			CombatSystem::BeginFight(victimEntity, m_character);

		if (m_pkSk->dwVnum == SKILL_CHAIN)
			LOG_INFO("{} CHAIN INDEX {} DAM {} DT {}", ecs::PlayerRuntime::GetName(m_character).data(), SkillSystem::GetChainLightningIndex(m_character) - 1, iDam, static_cast<int>(dt));

#ifdef ENABLE_NEW_PASSIVE_SKILLS
		{
			uint8_t HELP_SKILL_ID = 0;
			switch (m_pkSk->dwVnum)
			{
				case SKILL_PALBANG:
					HELP_SKILL_ID = SKILL_HELP_PALBANG;
					break;
				case SKILL_AMSEOP:
					HELP_SKILL_ID = SKILL_HELP_AMSEOP;
					break;
				case SKILL_SWAERYUNG:
					HELP_SKILL_ID = SKILL_HELP_SWAERYUNG;
					break;
				case SKILL_YONGBI:
					HELP_SKILL_ID = SKILL_HELP_YONGBI;
					break;
				case SKILL_GIGONGCHAM:
					HELP_SKILL_ID = SKILL_HELP_GIGONGCHAM;
					break;
				case SKILL_HWAJO:
					HELP_SKILL_ID = SKILL_HELP_HWAJO;
					break;
				case SKILL_MARYUNG:
					HELP_SKILL_ID = SKILL_HELP_MARYUNG;
					break;
				case SKILL_BYEURAK:
					HELP_SKILL_ID = SKILL_HELP_BYEURAK;
					break;
				default:
					break;
			}

			if (HELP_SKILL_ID != 0)
			{
				uint8_t HELP_SKILL_LV = SkillSystem::GetSkillLevel(m_character, HELP_SKILL_ID);
				if (HELP_SKILL_LV != 0)
				{
					CSkillProto* pkSk = CSkillManager::instance().Get(HELP_SKILL_ID);
					if (!pkSk)
						LOG_ERROR("Can't find {} skill in skill_proto.", HELP_SKILL_ID);
					else
					{
						pkSk->SetPointVar("k", 1.0f * SkillSystem::GetSkillPower(m_character, HELP_SKILL_ID) * pkSk->bMaxLevel / 100);

						double IncreaseAmount = pkSk->kPointPoly.Eval();
						LOG_INFO("HELP_SKILL: increase amount: {}, normal damage: {}, increased damage: {}.", IncreaseAmount, iDam, int(iDam * (IncreaseAmount / 100.0)));
						iDam += iDam * (IncreaseAmount / 100.0);
					}
				}
			}
		}

		{
			uint8_t ANTI_SKILL_ID = 0;
			switch (m_pkSk->dwVnum)
			{
				case SKILL_PALBANG:
					ANTI_SKILL_ID = SKILL_ANTI_PALBANG;
					break;
				case SKILL_AMSEOP:
					ANTI_SKILL_ID = SKILL_ANTI_AMSEOP;
					break;
				case SKILL_SWAERYUNG:
					ANTI_SKILL_ID = SKILL_ANTI_SWAERYUNG;
					break;
				case SKILL_YONGBI:
					ANTI_SKILL_ID = SKILL_ANTI_YONGBI;
					break;
				case SKILL_GIGONGCHAM:
					ANTI_SKILL_ID = SKILL_ANTI_GIGONGCHAM;
					break;
				case SKILL_HWAJO:
					ANTI_SKILL_ID = SKILL_ANTI_HWAJO;
					break;
				case SKILL_MARYUNG:
					ANTI_SKILL_ID = SKILL_ANTI_MARYUNG;
					break;
				case SKILL_BYEURAK:
					ANTI_SKILL_ID = SKILL_ANTI_BYEURAK;
					break;
				default:
					break;
			}

			if (ANTI_SKILL_ID != 0)
			{
				uint8_t ANTI_SKILL_LV = SkillSystem::GetSkillLevel(victimEntity, ANTI_SKILL_ID);
				if (ANTI_SKILL_LV != 0)
				{
					CSkillProto* pkSk = CSkillManager::instance().Get(ANTI_SKILL_ID);
					if (!pkSk)
						LOG_ERROR("Can't find {} skill in skill_proto.", ANTI_SKILL_ID);
					else
					{
						pkSk->SetPointVar("k", 1.0f * SkillSystem::GetSkillPower(victimEntity, ANTI_SKILL_ID) * pkSk->bMaxLevel / 100);

						double ResistAmount = pkSk->kPointPoly.Eval();
						LOG_INFO("ANTI_SKILL: resist amount: {}, normal damage: {}, reduced damage: {}.", ResistAmount, iDam, int(iDam * (ResistAmount/100.0)));
						iDam -= iDam * (ResistAmount / 100.0);
					}
				}
			}
		}
#endif

		{
			uint8_t AntiSkillID = 0;

			switch (m_pkSk->dwVnum)
			{
				case SKILL_TANHWAN:		AntiSkillID = SKILL_7_A_ANTI_TANHWAN;		break;
				case SKILL_AMSEOP:		AntiSkillID = SKILL_7_B_ANTI_AMSEOP;		break;
				case SKILL_SWAERYUNG:	AntiSkillID = SKILL_7_C_ANTI_SWAERYUNG;		break;
				case SKILL_YONGBI:		AntiSkillID = SKILL_7_D_ANTI_YONGBI;		break;
				case SKILL_GIGONGCHAM:	AntiSkillID = SKILL_8_A_ANTI_GIGONGCHAM;	break;
				case SKILL_YEONSA:		AntiSkillID = SKILL_8_B_ANTI_YEONSA;		break;
				case SKILL_MAHWAN:		AntiSkillID = SKILL_8_C_ANTI_MAHWAN;		break;
				case SKILL_BYEURAK:		AntiSkillID = SKILL_8_D_ANTI_BYEURAK;		break;
			}

			if (0 != AntiSkillID)
			{
				uint8_t AntiSkillLevel = SkillSystem::GetSkillLevel(victimEntity, AntiSkillID);

				if (0 != AntiSkillLevel)
				{
					CSkillProto* pkSk = CSkillManager::instance().Get(AntiSkillID);
					if (!pkSk)
					{
						LOG_ERROR("There is no anti skill({}) in skill proto", AntiSkillID);
					}
					else
					{
						pkSk->SetPointVar("k", 1.0f * SkillSystem::GetSkillPower(victimEntity, AntiSkillID) * pkSk->bMaxLevel / 100);

						double ResistAmount = pkSk->kPointPoly.Eval();

						LOG_INFO("ANTI_SKILL: Resist({}) Orig({}) Reduce({})", ResistAmount, iDam, int(iDam * (ResistAmount/100.0)));

						iDam -= iDam * (ResistAmount/100.0);
					}
				}
			}
		}



		iDam = WarriorExpansion::ScaleHit(m_character,m_pkSk->dwVnum,iDam);
        if (iDam<=0) return;
        nexoria::benchmark::ScopedSkillContext benchmarkSkillContext(m_pkSk->dwVnum);
		if (!CombatSystem::Damage(victimEntity, m_character, iDam, dt) &&
			!CombatSystem::IsStun(victimEntity))
		{

			if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_REMOVE_GOOD_AFFECT))
			{
#ifdef ENABLE_NULLIFYAFFECT_LIMIT
				int iLevel = ecs::PointSystem::GetLevel(m_character);
				int yLevel = ecs::PointSystem::GetLevel(victimEntity);
				// const float k = 1.0 * m_pkChr->GetSkillPower(m_pkSk->dwVnum, bSkillLevel) * m_pkSk->bMaxLevel / 100;
				int iDifLev = 9;
				if ((iLevel-iDifLev <= yLevel) && (iLevel+iDifLev >= yLevel))
#endif
				{
					int iAmount2 = (int) m_pkSk->kPointPoly2.Eval();
					int iDur2 = (int) m_pkSk->kDurationPoly2.Eval();
					iDur2 += ecs::PointSystem::GetPrecise(m_character, POINT_PARTY_BUFFER_BONUS);

					if (number(1, 100) <= iAmount2)
					{
						AffectSystem::RemoveGoodAffects(victimEntity);
						AffectSystem::AddAffect(victimEntity, m_pkSk->dwVnum, POINT_NONE, 0, AFF_PABEOP, iDur2, 0, true);
					}
				}
			}
			if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_SLOW | SKILL_FLAG_STUN | SKILL_FLAG_FIRE_CONT | SKILL_FLAG_POISON))
			{
				int iPct = (int) m_pkSk->kPointPoly2.Eval();
				int iDur = (int) m_pkSk->kDurationPoly2.Eval();

				iDur += ecs::PointSystem::GetPrecise(m_character, POINT_PARTY_BUFFER_BONUS);

				if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_STUN))
				{
					SkillAttackAffect(chrVictim, iPct, IMMUNE_STUN, AFFECT_STUN, POINT_NONE, 0, AFF_STUN, iDur, m_pkSk->szName);
				}
				else if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_SLOW))
				{
					SkillAttackAffect(chrVictim, iPct, IMMUNE_SLOW, AFFECT_SLOW, POINT_MOV_SPEED, -30, AFF_SLOW, iDur, m_pkSk->szName);
				}
				else if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_FIRE_CONT))
				{
					m_pkSk->SetDurationVar("k", 1.0 * m_bUseSkillPower * m_pkSk->bMaxLevel / 100);
					m_pkSk->SetDurationVar("iq", ecs::PointSystem::GetPrecise(m_character, POINT_IQ));

					iDur = (int)m_pkSk->kDurationPoly2.Eval();
					double bonus = ecs::PointSystem::GetPrecise(m_character, POINT_PARTY_BUFFER_BONUS);

					if (bonus != 0)
					{
						iDur += bonus / 2;
					}

					if (number(1, 100) <= iDur)
					{
						AffectSystem::ApplyFire(victimEntity, m_character, iPct, 5);
					}
				}
				else if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_POISON))
				{
					if (number(1, 100) <= iPct)
						AffectSystem::ApplyPoison(victimEntity, m_character);
				}
			}

			if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_CRUSH | SKILL_FLAG_CRUSH_LONG) &&
				!IS_SET(ecs::PlayerRuntime::GetAIFlag(victimEntity), AIFLAG_NOMOVE))
			{
				float fCrushSlidingLength = 200;

				if (ecs::PlayerRuntime::IsNPC(m_character))
					fCrushSlidingLength = 400;

				if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_CRUSH_LONG))
					fCrushSlidingLength *= 2;

				float fx, fy;
				float degree = GetDegreeFromPositionXY(ecs::PlayerRuntime::GetX(m_character), ecs::PlayerRuntime::GetY(m_character), ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity));

				if (m_pkSk->dwVnum == SKILL_HORSE_WILDATTACK)
				{
					degree -= ecs::PlayerRuntime::GetRotation(m_character);
					degree = fmod(degree, 360.0f) - 180.0f;

					if (degree > 0)
						degree = ecs::PlayerRuntime::GetRotation(m_character) + 90.0f;
					else
						degree = ecs::PlayerRuntime::GetRotation(m_character) - 90.0f;
				}

				GetDeltaByDegree(degree, fCrushSlidingLength, &fx, &fy);
				LOG_INFO("CRUSH! {} -> {} ({} {}) -> ({} {})", ecs::PlayerRuntime::GetName(m_character).data(), ecs::PlayerRuntime::GetName(victimEntity).data(), ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), ecs::PlayerRuntime::GetX(victimEntity) + static_cast<int32_t>(fx), ecs::PlayerRuntime::GetY(victimEntity) + static_cast<int32_t>(fy));
				int32_t tx = ecs::PlayerRuntime::GetX(victimEntity)+static_cast<int32_t>(fx);
				int32_t ty = ecs::PlayerRuntime::GetY(victimEntity)+static_cast<int32_t>(fy);

#ifdef ENABLE_BUG_FIXES
                while ((ecs::MapWorld::instance().TerrainOps().Get(ecs::SpatialService::Owner(g_registry, victimEntity), tx, ty) & (ATTR_BLOCK | ATTR_OBJECT)) && fCrushSlidingLength > 0) {
					if (fCrushSlidingLength >= 10) {
						fCrushSlidingLength -= 10;
					} else {
						fCrushSlidingLength = 0;
					}

					GetDeltaByDegree(degree, fCrushSlidingLength, &fx, &fy);
					tx = ecs::PlayerRuntime::GetX(victimEntity) + static_cast<int32_t>(fx);
					ty = ecs::PlayerRuntime::GetY(victimEntity) + static_cast<int32_t>(fy);
				}
#endif

				ecs::MovementSystem::Sync(victimEntity, tx, ty);
				ecs::MovementSystem::Goto(victimEntity, tx, ty);
				ecs::MovementSystem::CalculateMoveDuration(victimEntity);

				if (ecs::PlayerRuntime::IsPC(m_character) && SkillSystem::GetSkillMainTarget(m_character, m_pkSk->dwVnum) == victimEntity)
				{
					SkillAttackAffect(chrVictim, 1000, IMMUNE_STUN, m_pkSk->dwVnum, POINT_NONE, 0, AFF_STUN, 4, m_pkSk->szName);
				}
				else
				{
					NetworkSyncSystem::BroadcastSyncPacket(g_registry, victimEntity);
				}
			}
		}

		if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_HP_ABSORB))
		{
			int iPct = (int) m_pkSk->kPointPoly2.Eval();
			ecs::PointSystem::Change(m_character, POINT_HP, iDam * iPct / 100);
		}

		if (IS_SET(m_pkSk->dwFlag, SKILL_FLAG_SP_ABSORB))
		{
			int iPct = (int) m_pkSk->kPointPoly2.Eval();
			ecs::PointSystem::Change(m_character, POINT_SP, iDam * iPct / 100);
		}

		if (m_pkSk->dwVnum == SKILL_CHAIN && SkillSystem::GetChainLightningIndex(m_character) < SkillSystem::GetChainLightningMaxCount(m_character))
		{
			auto info = ecs::timers::MakeData<chain_lightning_event_info>();

			info->dwVictim = victimEntity;
			info->dwChr = m_character;

			ecs::timers::Schedule(ChainLightningEvent, std::move(info), passes_per_sec / 5);
		}
		if(test_server)
			LOG_INFO("FuncSplashDamage End :{} ", ecs::PlayerRuntime::GetName(m_character).data());
//#ifdef ENABLE_MAP1_SKILL_MOB
//			DBManager::instance().DirectQuery(
//				"UPDATE player.player "
//				"SET map1_skillmob = GREATEST(map1_skillmob, %d) "
//				"WHERE id=%u",
//				iAmount, ecs::PlayerRuntime::GetPlayerID(m_character));
//
	}

	int		m_x;
	int		m_y;
	CSkillProto * m_pkSk;
	entt::entity m_character;
	int		m_iAmount;
	int		m_iAG;
	int		m_iCount;
	int		m_iMaxHit;
	bool m_bDisableCooltime;
	uint8_t m_bUseSkillPower;


};

struct FuncSplashAffect
{
	FuncSplashAffect(entt::entity ch, int x, int y, int iDist, uint32_t dwVnum, uint8_t bPointOn, int iAmount, uint32_t dwAffectFlag, int iDuration, int iSPCost, bool bOverride, int iMaxHit)
	{
		m_x = x;
		m_y = y;
		m_iDist = iDist;
		m_dwVnum = dwVnum;
		m_bPointOn = bPointOn;
		m_iAmount = iAmount;
		m_dwAffectFlag = dwAffectFlag;
		m_iDuration = iDuration;
		m_iSPCost = iSPCost;
		m_bOverride = bOverride;
		m_attacker = ch;
		m_iMaxHit = iMaxHit;
		m_iCount = 0;
	}

	void operator () (entt::entity target)
	{
		if (m_iMaxHit && m_iMaxHit <= m_iCount)
			return;

		if (ecs::IsCharacter(target))
		{

			if (test_server)
				LOG_INFO("FuncSplashAffect step 1 : name:{} vnum:{} iDur:{}", ecs::PlayerRuntime::GetName(target).data(), m_dwVnum, m_iDuration);
			if (DISTANCE_APPROX(m_x - ecs::PlayerRuntime::GetX(target), m_y - ecs::PlayerRuntime::GetY(target)) < m_iDist)
			{
				if (test_server)
					LOG_INFO("FuncSplashAffect step 2 : name:{} vnum:{} iDur:{}", ecs::PlayerRuntime::GetName(target).data(), m_dwVnum, m_iDuration);
				if (m_dwVnum == SKILL_TUSOK)
					if (CombatSystem::CanBeginFight(target))
						CombatSystem::BeginFight(target, m_attacker);

				if (ecs::PlayerRuntime::IsPC(target) && m_dwVnum == SKILL_TUSOK)
					AffectSystem::AddAffect(target, m_dwVnum, m_bPointOn, m_iAmount, m_dwAffectFlag, m_iDuration/3, m_iSPCost, m_bOverride);
				else
					AffectSystem::AddAffect(target, m_dwVnum, m_bPointOn, m_iAmount, m_dwAffectFlag, m_iDuration, m_iSPCost, m_bOverride);

				m_iCount ++;
			}
		}
	}

	entt::entity m_attacker;
	int		m_x;
	int		m_y;
	int		m_iDist;
	uint32_t	m_dwVnum;
	uint8_t	m_bPointOn;
	int		m_iAmount;
	uint32_t	m_dwAffectFlag;
	int		m_iDuration;
	int		m_iSPCost;
	bool	m_bOverride;
	int         m_iMaxHit;
	int         m_iCount;
};

struct skill_gwihwan_info : ecs::timers::Data
{
	uint32_t pid;
	uint8_t bsklv;

	skill_gwihwan_info()
	: pid( 0 )
	, bsklv( 0 )
	{
	}
};

int32_t skill_gwihwan_event(ecs::timers::Context event, int32_t processing_time)
{
	skill_gwihwan_info* info = dynamic_cast<skill_gwihwan_info*>( event.Info() );

	if ( info == nullptr)
	{
		LOG_ERROR("skill_gwihwan_event> <Factor> Null pointer");
		return 0;
	}

	uint32_t pid = info->pid;
	uint8_t sklv= info->bsklv;
	const entt::entity character = CHARACTER_MANAGER::instance().FindEntityByPID(pid);

	if (!ecs::IsCharacter(character))
		return 0;

	int percent = 20 * sklv - 1;

	if (number(1, 100) <= percent)
	{
		PIXEL_POSITION pos;

		if (ecs::GetRecallPosition(ecs::PlayerRuntime::GetMapIndex(character), ecs::PlayerRuntime::GetEmpire(character), pos))
		{
			LOG_INFO("Recall: {} {} {} -> {} {}", ecs::PlayerRuntime::GetName(character).data(), ecs::PlayerRuntime::GetX(character), ecs::PlayerRuntime::GetY(character), pos.x, pos.y);
			ecs::MovementSystem::WarpSet(character, pos.x, pos.y);
		}
		else
		{
			LOG_ERROR("CHARACTER::UseItem : cannot find spawn position (name {}, {} x {})", ecs::PlayerRuntime::GetName(character).data(), ecs::PlayerRuntime::GetX(character), ecs::PlayerRuntime::GetY(character));
			ecs::MovementSystem::WarpSet(character, EMPIRE_START_X(ecs::PlayerRuntime::GetEmpire(character)), EMPIRE_START_Y(ecs::PlayerRuntime::GetEmpire(character)));
		}
	}
#ifdef TEXTS_IMPROVEMENT
	else {
		ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 241, "");
	}
#endif
	return 0;
}

int SkillSystem::ComputeSkillAtPosition(entt::entity e, uint32_t dwVnum, const PIXEL_POSITION& posTarget, uint8_t bSkillLevel)
{
    DeathRecap::Events::SkillScope recapSkill(dwVnum);
    DungeonUi::Events::HealingScope healingSource(e);
	if (!ecs::IsCharacter(e))
		return BATTLE_NONE;

	const auto character = e;
	if (MountSystem::GetMountVnum(character))
		return BATTLE_NONE;

	if (AffectSystem::IsPolymorphed(character))
		return BATTLE_NONE;

	if (g_bSkillDisable)
		return BATTLE_NONE;

	CSkillProto * pkSk = CSkillManager::instance().Get(dwVnum);

	if (!pkSk)
		return BATTLE_NONE;

	if (test_server)
	{
		LOG_INFO("ComputeSkillAtPosition {} vnum {} x {} y {} level {}", ecs::PlayerRuntime::GetName(e), dwVnum, posTarget.x, posTarget.y, bSkillLevel);
	}

	//if (IS_SET(pkSk->dwFlag, SKILL_FLAG_SELFONLY))
	//	posTarget = GetXYZ();

	if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
		return BATTLE_NONE;

	if (0 == bSkillLevel)
	{
		if ((bSkillLevel = SkillSystem::GetSkillLevel(e, pkSk->dwVnum)) == 0)
		{
			return BATTLE_NONE;
		}
	}

	const float k = 1.0 * SkillSystem::GetSkillPower(character, pkSk->dwVnum, bSkillLevel) * pkSk->bMaxLevel / 100;

	pkSk->SetPointVar("k", k);
	pkSk->kSplashAroundDamageAdjustPoly.SetVar("k", k);

	#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if(WarriorExpansion::IsSkill(pkSk->dwVnum)) { pkSk->SetPointVar("atk",ExpansionAttack(character,character)); }
    else
#endif
    if (IS_SET(pkSk->dwFlag, SKILL_FLAG_USE_MELEE_DAMAGE))
	{
		pkSk->SetPointVar("atk", CalcMeleeDamage(character, character, true, false));
	}
	else if (IS_SET(pkSk->dwFlag, SKILL_FLAG_USE_MAGIC_DAMAGE))
	{
		pkSk->SetPointVar("atk", CalcMagicDamage(character, character));
	}
	else if (IS_SET(pkSk->dwFlag, SKILL_FLAG_USE_ARROW_DAMAGE))
	{
		if (CombatSystem::CanShootBow(character))
		{
			pkSk->SetPointVar("atk", CalcArrowDamage(character, character, true));
		}
		else
		{
			pkSk->SetPointVar("atk", 0);
		}
	}

	if (pkSk->bPointOn == POINT_MOV_SPEED)
	{
		pkSk->SetPointVar("maxv", ecs::PointSystem::GetLimitPoint(e, POINT_MOV_SPEED));
	}

	pkSk->SetPointVar("lv", ecs::PointSystem::GetLevel(e));
	pkSk->SetPointVar("iq", ecs::PointSystem::GetPrecise(e, POINT_IQ));
	pkSk->SetPointVar("str", ecs::PointSystem::GetPrecise(e, POINT_ST));
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if(WarriorExpansion::IsSkill(pkSk->dwVnum)) pkSk->SetPointVar("str",ExpansionStat(e));
#endif
	pkSk->SetPointVar("dex", ecs::PointSystem::GetPrecise(e, POINT_DX));
	pkSk->SetPointVar("con", ecs::PointSystem::GetPrecise(e, POINT_HT));
	pkSk->SetPointVar("maxhp", ecs::PointSystem::GetMaxHP(character));
	pkSk->SetPointVar("maxsp", ecs::PointSystem::GetMaxSP(character));
	pkSk->SetPointVar("chain", 0);
	pkSk->SetPointVar("ar", CalcAttackRating(character, character));
	pkSk->SetPointVar("def", ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE));
	pkSk->SetPointVar("odef", ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE) - ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE_BONUS));
	pkSk->SetPointVar("horse_level", MountSystem::GetHorseLevel(e));

	if (pkSk->bSkillAttrType != SKILL_ATTR_TYPE_NORMAL)
		ecs::MovementSystem::OnMove(e, true);


	SetPolyVarForAttack(character, pkSk);

	pkSk->SetDurationVar("k", k/*bSkillLevel*/);

	int iAmount = (int) pkSk->kPointPoly.Eval();
	int iAmount2 = (int) pkSk->kPointPoly2.Eval();

	// ADD_GRANDMASTER_SKILL
	int iAmount3 = (int) pkSk->kPointPoly3.Eval();

	if (SkillSystem::GetUsedSkillMasterType(character, pkSk->dwVnum) >= SKILL_GRAND_MASTER)
	{
		/*
		   if (iAmount >= 0)
		   iAmount += (int) m_pkSk->kMasterBonusPoly.Eval();
		   else
		   iAmount -= (int) m_pkSk->kMasterBonusPoly.Eval();
		 */
		iAmount = (int) pkSk->kMasterBonusPoly.Eval();
	}

	if (IS_SET(pkSk->dwFlag, SKILL_FLAG_REMOVE_BAD_AFFECT))
	{
		if (number(1, 100) <= iAmount2)
		{
			AffectSystem::RemoveBadAffects(e);
		}
	}
	// END_OF_ADD_GRANDMASTER_SKILL

	if (IS_SET(pkSk->dwFlag, SKILL_FLAG_ATTACK | SKILL_FLAG_USE_MELEE_DAMAGE | SKILL_FLAG_USE_MAGIC_DAMAGE))
	{
		//
		//
		bool bAdded = false;

		if (pkSk->bPointOn == POINT_HP && iAmount < 0)
		{
			int iAG = 0;

			FuncSplashDamage f(posTarget.x, posTarget.y, pkSk, e, iAmount, iAG, pkSk->lMaxHit, SkillSystem::IsCooltimeDisabled(e), SkillSystem::GetSkillPower(character, dwVnum, bSkillLevel));

			if (IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
			{
				if (ecs::SpatialService::Owner(g_registry, e))
					ecs::ForEachAround(g_registry, e, f);
			}
			else
			{
				//if (dwVnum == SKILL_CHAIN) LOG_INFO(0, "CHAIN skill call FuncSplashDamage %s", ecs::PlayerRuntime::GetName(e));
				f(e);
			}
		}
		else
		{
			//if (dwVnum == SKILL_CHAIN) LOG_INFO(0, "CHAIN skill no damage %d %s", iAmount, ecs::PlayerRuntime::GetName(e));
			int iDur = (int) pkSk->kDurationPoly.Eval();

			if (ecs::PlayerRuntime::GetDesc(character) != nullptr)
				if (!(dwVnum >= GUILD_SKILL_START && dwVnum <= GUILD_SKILL_END))
					if (!SkillSystem::IsCooltimeDisabled(e) && !SkillSystem::ConsumeSkillHit(character, dwVnum) && dwVnum != SKILL_MUYEONG)
					{
						//if (dwVnum == SKILL_CHAIN) LOG_INFO(0, "CHAIN skill cannot hit %s", ecs::PlayerRuntime::GetName(e));
						return BATTLE_NONE;
					}


			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

				if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
					AffectSystem::AddAffect(e, pkSk->dwVnum, pkSk->bPointOn, iAmount, pkSk->dwAffectFlag, iDur, 0, true);
				else
				{
					if (ecs::SpatialService::Owner(g_registry, e))
					{
						FuncSplashAffect f(character, posTarget.x, posTarget.y, pkSk->iSplashRange, pkSk->dwVnum, pkSk->bPointOn, iAmount, pkSk->dwAffectFlag, iDur, 0, true, pkSk->lMaxHit);
						ecs::ForEachAround(g_registry, e, f);
					}
				}
				bAdded = true;
			}
		}

		if (pkSk->bPointOn2 != POINT_NONE)
		{
			int iDur = (int) pkSk->kDurationPoly2.Eval();

			LOG_INFO("try second {} {} {}", pkSk->dwVnum, pkSk->bPointOn2, iDur);

			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

				if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
					AffectSystem::AddAffect(e, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, pkSk->dwAffectFlag2, iDur, 0, !bAdded);
				else
				{
					if (ecs::SpatialService::Owner(g_registry, e))
					{
						FuncSplashAffect f(character, posTarget.x, posTarget.y, pkSk->iSplashRange, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, pkSk->dwAffectFlag2, iDur, 0, !bAdded, pkSk->lMaxHit);
						ecs::ForEachAround(g_registry, e, f);
					}
				}
				bAdded = true;
			}
			else
			{
				ecs::PointSystem::Change(e, pkSk->bPointOn2, iAmount2);
			}
		}

		// ADD_GRANDMASTER_SKILL
		if (SkillSystem::GetUsedSkillMasterType(character, pkSk->dwVnum) >= SKILL_GRAND_MASTER && pkSk->bPointOn3 != POINT_NONE)
		{
			int iDur = (int) pkSk->kDurationPoly3.Eval();

			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

				if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
					AffectSystem::AddAffect(e, pkSk->dwVnum, pkSk->bPointOn3, iAmount3, 0 /*pkSk->dwAffectFlag3*/, iDur, 0, !bAdded);
				else
				{
					if (ecs::SpatialService::Owner(g_registry, e))
					{
						FuncSplashAffect f(character, posTarget.x, posTarget.y, pkSk->iSplashRange, pkSk->dwVnum, pkSk->bPointOn3, iAmount3, 0 /*pkSk->dwAffectFlag3*/, iDur, 0, !bAdded, pkSk->lMaxHit);
						ecs::ForEachAround(g_registry, e, f);
					}
				}
			}
			else
			{
				ecs::PointSystem::Change(e, pkSk->bPointOn3, iAmount3);
			}
		}
		// END_OF_ADD_GRANDMASTER_SKILL

		return BATTLE_DAMAGE;
	}
	else
	{
		bool bAdded = false;
		int iDur = (int) pkSk->kDurationPoly.Eval();

		if (iDur > 0)
		{
			iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);
			pkSk->kDurationSPCostPoly.SetVar("k", k/*bSkillLevel*/);

			AffectSystem::AddAffect(e, pkSk->dwVnum,
					  pkSk->bPointOn,
					  iAmount,
					  pkSk->dwAffectFlag,
					  iDur,
					  (int32_t) pkSk->kDurationSPCostPoly.Eval(),
					  !bAdded);

			bAdded = true;
		}
		else
		{
			ecs::PointSystem::Change(e, pkSk->bPointOn, iAmount);
		}

		if (pkSk->bPointOn2 != POINT_NONE)
		{
			int iDur = (int) pkSk->kDurationPoly2.Eval();

			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);
				AffectSystem::AddAffect(e, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, pkSk->dwAffectFlag2, iDur, 0, !bAdded);
				bAdded = true;
			}
			else
			{
				ecs::PointSystem::Change(e, pkSk->bPointOn2, iAmount2);
			}
		}

		// ADD_GRANDMASTER_SKILL
		if (SkillSystem::GetUsedSkillMasterType(character, pkSk->dwVnum) >= SKILL_GRAND_MASTER && pkSk->bPointOn3 != POINT_NONE)
		{
			int iDur = (int) pkSk->kDurationPoly3.Eval();

			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);
				AffectSystem::AddAffect(e, pkSk->dwVnum, pkSk->bPointOn3, iAmount3, 0 /*pkSk->dwAffectFlag3*/, iDur, 0, !bAdded);
			}
			else
			{
				ecs::PointSystem::Change(e, pkSk->bPointOn3, iAmount3);
			}
		}
		// END_OF_ADD_GRANDMASTER_SKILL

		return BATTLE_NONE;
	}
}

#ifdef GROUP_BUFF
struct FComputeSkillParty
{
	FComputeSkillParty(uint32_t dwVnum, entt::entity attacker, uint8_t bSkillLevel = 0)
		: m_dwVnum(dwVnum), m_attacker(attacker), m_bSkillLevel(bSkillLevel)
		{
		}

	void operator () (entt::entity member)
	{
		SkillSystem::ComputeSkill(m_attacker, m_dwVnum, member, m_bSkillLevel);
	}

	uint32_t m_dwVnum;
	entt::entity m_attacker;
	uint8_t m_bSkillLevel;
};

int SkillSystem::ComputeSkillParty(entt::entity e, uint32_t dwVnum, entt::entity victim, uint8_t bSkillLevel)
{
	FComputeSkillParty f(dwVnum, victim, bSkillLevel);
	const entt::entity party = ecs::SocialSystem::GetParty(e);

	if (party != entt::null && PartySystem::GetNearMemberCount(party))
		PartySystem::ForEachNearMember(party, f);
	else
		f(e);

	return BATTLE_NONE;
}
#endif

#ifdef ENABLE_NEW_GYEONGGONG_SKILL
int SkillSystem::ComputeGyeongGongSkill(entt::entity e, uint32_t dwVnum, entt::entity victim, uint8_t bSkillLevel)
{
	if (!ecs::IsCharacter(e))
		return BATTLE_NONE;

	const auto character = e;
	if (AffectSystem::IsPolymorphed(character))
		return BATTLE_NONE;

	if (g_bSkillDisable)
		return BATTLE_NONE;

	CSkillProto* pkSk = CSkillManager::instance().Get(dwVnum);

	if (!pkSk)
		return BATTLE_NONE;

	const entt::entity victimEntity = IS_SET(pkSk->dwFlag, SKILL_FLAG_SELFONLY) ? character : victim;

	if (!ecs::IsCharacter(victimEntity))
	{
		if (test_server)
			LOG_INFO("ComputeGyeongGongSkill: {} Victim == null, skill {}", ecs::PlayerRuntime::GetName(character), dwVnum);

		return BATTLE_NONE;
	}

	if (0 == bSkillLevel)
	{
		if ((bSkillLevel = SkillSystem::GetSkillLevel(e, pkSk->dwVnum)) == 0)
		{
			if (test_server)
				LOG_INFO("ComputeGyeongGongSkill: name:{} vnum:{}  skillLevelBySkill : {} ", ecs::PlayerRuntime::GetName(e), pkSk->dwVnum, bSkillLevel);
			return BATTLE_NONE;
		}
	}

	const float k = 1.0 * SkillSystem::GetSkillPower(character, pkSk->dwVnum, bSkillLevel) * pkSk->bMaxLevel / 100;
	pkSk->SetPointVar("k", k);
	pkSk->kSplashAroundDamageAdjustPoly.SetVar("k", k);

	if (CombatSystem::CanShootBow(character)) {
		pkSk->SetPointVar("atk", CalcArrowDamage(character, victim, true));
	} else {
		pkSk->SetPointVar("atk", CalcMeleeDamage(character, victim, true, false));
	}

	pkSk->SetPointVar("lv", ecs::PointSystem::GetLevel(e));
	pkSk->SetPointVar("iq", ecs::PointSystem::GetPrecise(e, POINT_IQ));
	pkSk->SetPointVar("str", ecs::PointSystem::GetPrecise(e, POINT_ST));
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if(WarriorExpansion::IsSkill(pkSk->dwVnum)) pkSk->SetPointVar("str",ExpansionStat(e));
#endif
	pkSk->SetPointVar("dex", ecs::PointSystem::GetPrecise(e, POINT_DX));
	pkSk->SetPointVar("con", ecs::PointSystem::GetPrecise(e, POINT_HT));
	pkSk->SetPointVar("maxhp", ecs::PointSystem::GetMaxHP(victimEntity));
	pkSk->SetPointVar("maxsp", ecs::PointSystem::GetMaxSP(victimEntity));
	pkSk->SetPointVar("chain", 0);
	pkSk->SetPointVar("ar", CalcAttackRating(character, victim));
	pkSk->SetPointVar("def", ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE));
	pkSk->SetPointVar("odef", ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE) - ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE_BONUS));
	pkSk->SetPointVar("horse_level", MountSystem::GetHorseLevel(e));

	if (pkSk->bSkillAttrType != SKILL_ATTR_TYPE_NORMAL)
		ecs::MovementSystem::OnMove(e, true);


	SetPolyVarForAttack(character, pkSk);
	int iAmount = (int) pkSk->kPointPoly2.Eval();

		// END_OF_ADD_GRANDMASTER_SKILL
	if (iAmount > 0 && dwVnum == SKILL_GYEONGGONG)
	{
		FuncSplashDamage f(ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), pkSk, e, -iAmount, 0, pkSk->lMaxHit, SkillSystem::IsCooltimeDisabled(e), SkillSystem::GetSkillPower(character, dwVnum, bSkillLevel));
		if (ecs::SpatialService::Owner(g_registry, victimEntity))
			ecs::ForEachAround(g_registry, victimEntity, f);
		else
		{
			f(victimEntity);
		}
		return BATTLE_DAMAGE;
	}
	return BATTLE_NONE;
}
#endif

int SkillSystem::ComputeSkill(entt::entity e, uint32_t dwVnum, entt::entity victim, uint8_t bSkillLevel)
{
    DeathRecap::Events::SkillScope recapSkill(dwVnum);
    DungeonUi::Events::HealingScope healingSource(e);
	if (!ecs::IsCharacter(e))
		return BATTLE_NONE;

	const auto character = e;

	const bool bCanUseHorseSkill = MountSystem::CanUseHorseSkill(e);
#ifdef ENABLE_BUG_FIXES
	if(dwVnum != SKILL_MUYEONG) {
		if (false == bCanUseHorseSkill && true == MountSystem::IsRiding(e)) {
			return BATTLE_NONE;
		}
	}
#else
	if (false == bCanUseHorseSkill && true == MountSystem::IsRiding(e))
		return BATTLE_NONE;
#endif

	if (AffectSystem::IsPolymorphed(character))
		return BATTLE_NONE;

	if (g_bSkillDisable)
		return BATTLE_NONE;

	CSkillProto* pkSk = CSkillManager::instance().Get(dwVnum);

	if (!pkSk)
		return BATTLE_NONE;

#ifdef ENABLE_BUG_FIXES
	if(dwVnum != SKILL_MUYEONG) {
		if (bCanUseHorseSkill && pkSk->dwType != SKILL_TYPE_HORSE) {
			return BATTLE_NONE;
		}

		if (!bCanUseHorseSkill && pkSk->dwType == SKILL_TYPE_HORSE) {
			return BATTLE_NONE;
		}
	}
#else
	if (bCanUseHorseSkill && pkSk->dwType != SKILL_TYPE_HORSE)
		return BATTLE_NONE;

	if (!bCanUseHorseSkill && pkSk->dwType == SKILL_TYPE_HORSE)
		return BATTLE_NONE;
#endif

	const entt::entity victimEntity = IS_SET(pkSk->dwFlag, SKILL_FLAG_SELFONLY) ? character : victim;

	if (!ecs::IsCharacter(victimEntity))
	{
		if (test_server)
			LOG_INFO("ComputeSkill: {} Victim == null, skill {}", ecs::PlayerRuntime::GetName(character), dwVnum);

		return BATTLE_NONE;
	}

	if (!((dwVnum==195||dwVnum==196)&&WarriorExpansion::IsServerHit(e,dwVnum)) && pkSk->dwTargetRange && DISTANCE_SQRT(ecs::PlayerRuntime::GetX(e) - ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(e) - ecs::PlayerRuntime::GetY(victimEntity)) >= pkSk->dwTargetRange + 50)
	{
		if (test_server)
			LOG_INFO("ComputeSkill: Victim too far, skill {} : {} to {} (distance {} limit {})", dwVnum, ecs::PlayerRuntime::GetName(e), ecs::PlayerRuntime::GetName(victimEntity).data(), (int32_t)DISTANCE_SQRT(ecs::PlayerRuntime::GetX(e) - ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(e) - ecs::PlayerRuntime::GetY(victimEntity)), pkSk->dwTargetRange);

		return BATTLE_NONE;
	}

	if (0 == bSkillLevel)
	{
		if ((bSkillLevel = SkillSystem::GetSkillLevel(e, pkSk->dwVnum)) == 0)
		{
			if (test_server)
				LOG_INFO("ComputeSkill : name:{} vnum:{}  skillLevelBySkill : {} ", ecs::PlayerRuntime::GetName(e), pkSk->dwVnum, bSkillLevel);
			return BATTLE_NONE;
		}
	}

	if (AffectSystem::IsAffectFlag(victimEntity, AFF_PABEOP) && AffectSystem::IsGoodAffect(dwVnum))
	{
		return BATTLE_NONE;
	}

	const float k = 1.0 * SkillSystem::GetSkillPower(character, pkSk->dwVnum, bSkillLevel) * pkSk->bMaxLevel / 100;

	pkSk->SetPointVar("k", k);
	pkSk->kSplashAroundDamageAdjustPoly.SetVar("k", k);

	if (pkSk->dwType == SKILL_TYPE_HORSE)
	{
		if (CombatSystem::CanShootBow(character))
		{
			pkSk->SetPointVar("atk", CalcArrowDamage(character, victim, true));
		}
		else
		{
			pkSk->SetPointVar("atk", CalcMeleeDamage(character, victim, true, false));
		}
	}
	else
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if(WarriorExpansion::IsSkill(pkSk->dwVnum)) { pkSk->SetPointVar("atk",ExpansionAttack(character,victim)); }
    else
#endif
    if (IS_SET(pkSk->dwFlag, SKILL_FLAG_USE_MELEE_DAMAGE))
	{
		pkSk->SetPointVar("atk", CalcMeleeDamage(character, victim, true, false));
	}
	else if (IS_SET(pkSk->dwFlag, SKILL_FLAG_USE_MAGIC_DAMAGE))
	{
		pkSk->SetPointVar("atk", CalcMagicDamage(character, victim));
	}
	else if (IS_SET(pkSk->dwFlag, SKILL_FLAG_USE_ARROW_DAMAGE))
	{
		if (CombatSystem::CanShootBow(character))
		{
			pkSk->SetPointVar("atk", CalcArrowDamage(character, victim, true));
		}
		else
		{
			pkSk->SetPointVar("atk", 0);
		}
	}

	if (pkSk->bPointOn == POINT_MOV_SPEED)
	{
		pkSk->SetPointVar("maxv", ecs::PointSystem::GetLimitPoint(victimEntity, POINT_MOV_SPEED));
	}

	pkSk->SetPointVar("lv", ecs::PointSystem::GetLevel(e));
	pkSk->SetPointVar("iq", ecs::PointSystem::GetPrecise(e, POINT_IQ));
	pkSk->SetPointVar("str", ecs::PointSystem::GetPrecise(e, POINT_ST));
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if(WarriorExpansion::IsSkill(pkSk->dwVnum)) pkSk->SetPointVar("str",ExpansionStat(e));
#endif
	pkSk->SetPointVar("dex", ecs::PointSystem::GetPrecise(e, POINT_DX));
	pkSk->SetPointVar("con", ecs::PointSystem::GetPrecise(e, POINT_HT));
	pkSk->SetPointVar("maxhp", ecs::PointSystem::GetMaxHP(victimEntity));
	pkSk->SetPointVar("maxsp", ecs::PointSystem::GetMaxSP(victimEntity));
	pkSk->SetPointVar("chain", 0);
	pkSk->SetPointVar("ar", CalcAttackRating(character, victim));
	pkSk->SetPointVar("def", ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE));
	pkSk->SetPointVar("odef", ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE) - ecs::PointSystem::GetPrecise(e, POINT_DEF_GRADE_BONUS));
	pkSk->SetPointVar("horse_level", MountSystem::GetHorseLevel(e));

	if (pkSk->bSkillAttrType != SKILL_ATTR_TYPE_NORMAL)
		ecs::MovementSystem::OnMove(e, true);


	SetPolyVarForAttack(character, pkSk);

	pkSk->kDurationPoly.SetVar("k", k/*bSkillLevel*/);
	pkSk->kDurationPoly2.SetVar("k", k/*bSkillLevel*/);

	int iAmount = (int) pkSk->kPointPoly.Eval();
	int iAmount2 = (int) pkSk->kPointPoly2.Eval();
	int iAmount3 = (int) pkSk->kPointPoly3.Eval();

	if (test_server && ecs::PlayerRuntime::GetDesc(character) != nullptr)
		LOG_INFO("iAmount: {} {} {} , atk:{} skLevel:{} k:{} GetSkillPower({}) MaxLevel:{} Per:{}", iAmount, iAmount2, iAmount3, pkSk->kPointPoly.GetVar("atk"), pkSk->kPointPoly.GetVar("k"), k, SkillSystem::GetSkillPower(character, pkSk->dwVnum, bSkillLevel), pkSk->bMaxLevel, pkSk->bMaxLevel/100);

	// ADD_GRANDMASTER_SKILL
	if (SkillSystem::GetUsedSkillMasterType(character, pkSk->dwVnum) >= SKILL_GRAND_MASTER)
	{
		iAmount = (int) pkSk->kMasterBonusPoly.Eval();
	}
	// END_OF_ADD_GRANDMASTER_SKILL

	//LOG_INFO(0, "XXX SKILL Calc %d Amount %d", dwVnum, iAmount);

	// REMOVE_BAD_AFFECT_BUG_FIX
	if (IS_SET(pkSk->dwFlag, SKILL_FLAG_REMOVE_BAD_AFFECT))
	{
		if (number(1, 100) <= iAmount2)
		{
			AffectSystem::RemoveBadAffects(victimEntity);
		}
	}
	// END_OF_REMOVE_BAD_AFFECT_BUG_FIX

	if (IS_SET(pkSk->dwFlag, SKILL_FLAG_ATTACK | SKILL_FLAG_USE_MELEE_DAMAGE | SKILL_FLAG_USE_MAGIC_DAMAGE) &&
		!(pkSk->dwVnum == SKILL_MUYEONG && victimEntity == character) && !(pkSk->IsChargeSkill() && victimEntity == character))
	{
		bool bAdded = false;

		if (pkSk->bPointOn == POINT_HP && iAmount < 0)
		{
			int iAG = 0;
#ifdef LEADERBOARD_RAZOR93
			CombatSystem::SetSkillHit(e, true);
#endif

			FuncSplashDamage f(ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), pkSk, e, iAmount, iAG, pkSk->lMaxHit, SkillSystem::IsCooltimeDisabled(e), SkillSystem::GetSkillPower(character, dwVnum, bSkillLevel));
			if (IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
			{
				if (ecs::SpatialService::Owner(g_registry, victimEntity))
					ecs::ForEachAround(g_registry, victimEntity, f);
			}
			else
			{
				f(victimEntity);
			}
#ifdef LEADERBOARD_RAZOR93
			CombatSystem::SetSkillHit(e, false);
#endif
		}
		else
		{
			pkSk->kDurationPoly.SetVar("k", k/*bSkillLevel*/);
			int iDur = (int) pkSk->kDurationPoly.Eval();


			if (ecs::PlayerRuntime::GetDesc(character) != nullptr)
				if (!(dwVnum >= GUILD_SKILL_START && dwVnum <= GUILD_SKILL_END))
					if (!SkillSystem::IsCooltimeDisabled(e) && !SkillSystem::ConsumeSkillHit(character, dwVnum) && dwVnum != SKILL_MUYEONG)
					{
						return BATTLE_NONE;
					}

			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

				if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
					AffectSystem::AddAffect(victimEntity, pkSk->dwVnum, pkSk->bPointOn, iAmount, pkSk->dwAffectFlag, iDur, 0, true);
				else
				{
					if (ecs::SpatialService::Owner(g_registry, victimEntity))
					{
						FuncSplashAffect f(character, ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), pkSk->iSplashRange, pkSk->dwVnum, pkSk->bPointOn, iAmount, pkSk->dwAffectFlag, iDur, 0, true, pkSk->lMaxHit);
						ecs::ForEachAround(g_registry, victimEntity, f);
					}
				}
				bAdded = true;
			}
		}

		if (pkSk->bPointOn2 != POINT_NONE && !pkSk->IsChargeSkill())
		{
			pkSk->kDurationPoly2.SetVar("k", k/*bSkillLevel*/);
			int iDur = (int) pkSk->kDurationPoly2.Eval();

			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

				if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
					AffectSystem::AddAffect(victimEntity, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, pkSk->dwAffectFlag2, iDur, 0, !bAdded);
				else
				{
					if (ecs::SpatialService::Owner(g_registry, victimEntity))
					{
						FuncSplashAffect f(character, ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), pkSk->iSplashRange, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, pkSk->dwAffectFlag2, iDur, 0, !bAdded, pkSk->lMaxHit);
						ecs::ForEachAround(g_registry, victimEntity, f);
					}
				}

				bAdded = true;
			}
			else
			{
				ecs::PointSystem::Change(victimEntity, pkSk->bPointOn2, iAmount2);
			}
		}

		// ADD_GRANDMASTER_SKILL
		if (pkSk->bPointOn3 != POINT_NONE && !pkSk->IsChargeSkill() && SkillSystem::GetUsedSkillMasterType(character, pkSk->dwVnum) >= SKILL_GRAND_MASTER)
		{
			pkSk->kDurationPoly3.SetVar("k", k/*bSkillLevel*/);
			int iDur = (int) pkSk->kDurationPoly3.Eval();


			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

				if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
					AffectSystem::AddAffect(victimEntity, pkSk->dwVnum, pkSk->bPointOn3, iAmount3, /*pkSk->dwAffectFlag3*/ 0, iDur, 0, !bAdded);
				else
				{
					if (ecs::SpatialService::Owner(g_registry, victimEntity))
					{
						FuncSplashAffect f(character, ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), pkSk->iSplashRange, pkSk->dwVnum, pkSk->bPointOn3, iAmount3, /*pkSk->dwAffectFlag3*/ 0, iDur, 0, !bAdded, pkSk->lMaxHit);
						ecs::ForEachAround(g_registry, victimEntity, f);
					}
				}

				bAdded = true;
			}
			else
			{
				ecs::PointSystem::Change(victimEntity, pkSk->bPointOn3, iAmount3);
			}
		}
		// END_OF_ADD_GRANDMASTER_SKILL

		return BATTLE_DAMAGE;
	}
	else
	{
		if (dwVnum == SKILL_MUYEONG)
		{
			pkSk->kDurationPoly.SetVar("k", k/*bSkillLevel*/);
			pkSk->kDurationSPCostPoly.SetVar("k", k/*bSkillLevel*/);

			int iDur = (int32_t) pkSk->kDurationPoly.Eval();
			iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

			if (victimEntity == character)
				AffectSystem::AddAffect(e, dwVnum,
						POINT_NONE, 0,
						AFF_MUYEONG,
						iDur,
						(int32_t) pkSk->kDurationSPCostPoly.Eval(),
						true);

			return BATTLE_NONE;
		}

		bool bAdded = false;
		pkSk->kDurationPoly.SetVar("k", k/*bSkillLevel*/);
		int iDur = (int) pkSk->kDurationPoly.Eval();

		if (iDur > 0)
		{
			iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);
			pkSk->kDurationSPCostPoly.SetVar("k", k/*bSkillLevel*/);

			if (pkSk->bPointOn2 != POINT_NONE)
			{
				AffectSystem::RemoveAffect(victimEntity, pkSk->dwVnum);

				int iDur2 = (int) pkSk->kDurationPoly2.Eval();

				if (iDur2 > 0)
				{
					if (test_server)
						LOG_INFO("SKILL_AFFECT: {} {} Dur:{} To:{} Amount:{}", ecs::PlayerRuntime::GetName(e), pkSk->szName, iDur2, pkSk->bPointOn2, iAmount2);

					iDur2 += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);
					AffectSystem::AddAffect(victimEntity, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, pkSk->dwAffectFlag2, iDur2, 0, false);
				}
				else
				{
					ecs::PointSystem::Change(victimEntity, pkSk->bPointOn2, iAmount2);
				}

				uint32_t affact_flag = pkSk->dwAffectFlag;

				// ADD_GRANDMASTER_SKILL
				if ((pkSk->dwVnum == SKILL_CHUNKEON && SkillSystem::GetUsedSkillMasterType(character, pkSk->dwVnum) < SKILL_GRAND_MASTER))
					affact_flag = AFF_CHEONGEUN_WITH_FALL;
				// END_OF_ADD_GRANDMASTER_SKILL

				AffectSystem::AddAffect(victimEntity, pkSk->dwVnum,
						pkSk->bPointOn,
						iAmount,
						affact_flag,
						iDur,
						(int32_t) pkSk->kDurationSPCostPoly.Eval(),
						false);
			}
			else
			{
				if (test_server)
					LOG_INFO("SKILL_AFFECT: {} {} Dur:{} To:{} Amount:{}", ecs::PlayerRuntime::GetName(e), pkSk->szName, iDur, pkSk->bPointOn, iAmount);

				AffectSystem::AddAffect(victimEntity, pkSk->dwVnum,
						pkSk->bPointOn,
						iAmount,
						pkSk->dwAffectFlag,
						iDur,
						(int32_t) pkSk->kDurationSPCostPoly.Eval(),
						// ADD_GRANDMASTER_SKILL
						!bAdded);
				// END_OF_ADD_GRANDMASTER_SKILL
			}

			bAdded = true;
		}
		else
		{
			if (!pkSk->IsChargeSkill())
				ecs::PointSystem::Change(victimEntity, pkSk->bPointOn, iAmount);

			if (pkSk->bPointOn2 != POINT_NONE)
			{
				AffectSystem::RemoveAffect(victimEntity, pkSk->dwVnum);

				int iDur2 = (int) pkSk->kDurationPoly2.Eval();

				if (iDur2 > 0)
				{
					iDur2 += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

					if (pkSk->IsChargeSkill())
						AffectSystem::AddAffect(victimEntity, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, AFF_TANHWAN_DASH, iDur2, 0, false);
					else
						AffectSystem::AddAffect(victimEntity, pkSk->dwVnum, pkSk->bPointOn2, iAmount2, pkSk->dwAffectFlag2, iDur2, 0, false);
				}
				else
				{
					ecs::PointSystem::Change(victimEntity, pkSk->bPointOn2, iAmount2);
				}

			}
		}

		// ADD_GRANDMASTER_SKILL
		if (pkSk->bPointOn3 != POINT_NONE && !pkSk->IsChargeSkill() && SkillSystem::GetUsedSkillMasterType(character, pkSk->dwVnum) >= SKILL_GRAND_MASTER)
		{

			pkSk->kDurationPoly3.SetVar("k", k/*bSkillLevel*/);
			int iDur = (int) pkSk->kDurationPoly3.Eval();

			LOG_INFO("try third {} {} {} {} 1894", pkSk->dwVnum, pkSk->bPointOn3, iDur, iAmount3);

			if (iDur > 0)
			{
				iDur += ecs::PointSystem::GetPrecise(e, POINT_PARTY_BUFFER_BONUS);

				if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_SPLASH))
					AffectSystem::AddAffect(victimEntity, pkSk->dwVnum, pkSk->bPointOn3, iAmount3, /*pkSk->dwAffectFlag3*/ 0, iDur, 0, !bAdded);
				else
				{
					if (ecs::SpatialService::Owner(g_registry, victimEntity))
					{
						FuncSplashAffect f(character, ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), pkSk->iSplashRange, pkSk->dwVnum, pkSk->bPointOn3, iAmount3, /*pkSk->dwAffectFlag3*/ 0, iDur, 0, !bAdded, pkSk->lMaxHit);
						ecs::ForEachAround(g_registry, victimEntity, f);
					}
				}

				bAdded = true;
			}
			else
			{
				ecs::PointSystem::Change(victimEntity, pkSk->bPointOn3, iAmount3);
			}
		}

#ifdef ENABLE_NEW_GYEONGGONG_SKILL
		if (pkSk->bPointOn2 == POINT_NONE && iAmount2 > 0 && dwVnum == SKILL_GYEONGGONG)
		{
			FuncSplashDamage f(ecs::PlayerRuntime::GetX(victimEntity), ecs::PlayerRuntime::GetY(victimEntity), pkSk, e, -iAmount2, 0, pkSk->lMaxHit, SkillSystem::IsCooltimeDisabled(e), SkillSystem::GetSkillPower(character, dwVnum, bSkillLevel));
			if (ecs::SpatialService::Owner(g_registry, victimEntity))
				ecs::ForEachAround(g_registry, victimEntity, f);

			else
			{
				f(victimEntity);
			}
		}
#endif

		// END_OF_ADD_GRANDMASTER_SKILL


		return BATTLE_NONE;
	}
}

bool SkillSystem::UseSkill(entt::entity e, uint32_t dwVnum, entt::entity victim, bool bUseGrandMaster)
{
    if(WarriorMobility::Active(e))return false;
    if (EclipseRaid::MovementLocked(e)) return false;
	if (!ecs::IsCharacter(e))
		return false;

	const auto character = e;
    if (!WarriorExpansion::IsSkill(dwVnum) && WarriorExpansion::IsCasting(e)) return false;
    if (WarriorExpansion::IsSkill(dwVnum)) {
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
        if (!WarriorExpansion::ValidateCast(e,dwVnum,victim)) return false;
#else
        return false;
#endif
    }
	entt::entity victimEntity = victim;
#ifdef ENABLE_BUG_FIXES
	if ((dwVnum == SKILL_GEOMKYUNG || dwVnum == SKILL_GWIGEOM) &&
		!HasCombatWeapon(character))
		return false;
#endif

#ifdef ENABLE_PVP_ADVANCED
	switch (dwVnum)
	{
		case 94:
		case 95:
		case 96:
		case 109:
		case 110:
		case 111:
		{
			if (ecs::IsCharacter(victimEntity))
			{
				if (victimEntity != character && ecs::PlayerRuntime::GetDesc(character) && ecs::PlayerRuntime::GetDesc(victimEntity))
				{
					if (ecs::QuestSystem::GetFlag(victimEntity, BLOCK_BUFF))
					{
#ifdef TEXTS_IMPROVEMENT
						ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 518, "%s", ecs::PlayerRuntime::GetName(victimEntity).data());
#endif
						return false;
					}
				}
			}
		}
		break;
	}
#endif

	if (false == SkillSystem::CanUseSkill(e, dwVnum))
		return false;

	// NO_GRANDMASTER
	if (test_server)
	{
		if (quest::CQuestManager::instance().GetEventFlag("no_grand_master"))
		{
			bUseGrandMaster = false;
		}
	}
	// END_OF_NO_GRANDMASTER

	if (g_bSkillDisable)
		return false;

	if (ecs::PlayerRuntime::IsObserverMode(e))
		return false;

	if (!ecs::MovementSystem::CanMove(e))
		return false;

	if (AffectSystem::IsPolymorphed(character))
		return false;

	const bool bCanUseHorseSkill = MountSystem::CanUseHorseSkill(e);


	if (dwVnum == SKILL_HORSE_SUMMON)
	{
		if (SkillSystem::GetSkillLevel(e, dwVnum) == 0)
			return false;

		return true;
	}

	if (false == bCanUseHorseSkill && true == MountSystem::IsRiding(e))
		return false;

	CSkillProto * pkSk = CSkillManager::instance().Get(dwVnum);
	LOG_INFO("{}: USE_SKILL: {} victim {}", ecs::PlayerRuntime::GetName(character), dwVnum, static_cast<uint32_t>(victimEntity));

	if (!pkSk)
		return false;

	if (bCanUseHorseSkill && pkSk->dwType != SKILL_TYPE_HORSE)
		return BATTLE_NONE;

	if (!bCanUseHorseSkill && pkSk->dwType == SKILL_TYPE_HORSE)
		return BATTLE_NONE;

	if (SkillSystem::GetSkillLevel(e, dwVnum) == 0)
		return false;


	// NO_GRANDMASTER
	if (SkillSystem::GetSkillMasterType(e, dwVnum) < SKILL_GRAND_MASTER)
		bUseGrandMaster = false;
	// END_OF_NO_GRANDMASTER


	if (pkSk->IsChargeSkill())
	{
		if ((AffectSystem::IsAffectFlag(e, AFF_TANHWAN_DASH)) || (ecs::IsCharacter(victimEntity) && victimEntity != character))
		{
			if (!ecs::IsCharacter(victimEntity))
				return false;

			if (!AffectSystem::IsAffectFlag(e, AFF_TANHWAN_DASH))
			{
				if (!SkillSystem::UseSkill(character, dwVnum, character))
					return false;
			}

			SkillSystem::ResetSkillHitTargets(character, dwVnum);
			SkillSystem::SetSkillMainTarget(character, dwVnum, victimEntity);
			SkillSystem::ComputeSkill(e, dwVnum, victimEntity);
			AffectSystem::RemoveAffect(e, dwVnum);
			return true;
		}
	}

	if (dwVnum == SKILL_COMBO)
	{
		const uint8_t comboIndex = CombatSystem::ToggleComboIndex(
			character, SkillSystem::GetSkillLevel(e, SKILL_COMBO));
		ecs::ChatSystem::Send(character, CHAT_TYPE_COMMAND, "combo %d", comboIndex);
		return true;
	}

	if ((0 != pkSk->dwAffectFlag || pkSk->dwVnum == SKILL_MUYEONG) && (pkSk->dwFlag & SKILL_FLAG_TOGGLE) && AffectSystem::RemoveAffect(e, pkSk->dwVnum))
	{
		return true;
	}

	if (AffectSystem::IsAffectFlag(e, AFF_REVIVE_INVISIBLE))
		AffectSystem::RemoveAffect(e, AFFECT_REVIVE_INVISIBLE);

	const float k = 1.0 * SkillSystem::GetSkillPower(character, pkSk->dwVnum) * pkSk->bMaxLevel / 100;

	pkSk->SetPointVar("k", k);
	pkSk->kSplashAroundDamageAdjustPoly.SetVar("k", k);

	pkSk->kCooldownPoly.SetVar("k", k);
	int iCooltime = (int) pkSk->kCooldownPoly.Eval();
	int lMaxHit = pkSk->lMaxHit ? pkSk->lMaxHit : -1;

	pkSk->SetSPCostVar("k", k);

	uint32_t dwCur = get_dword_time();

	if (dwVnum == SKILL_TERROR && SkillSystem::GetNextSkillUseTime(character, dwVnum) > dwCur )
	{
		LOG_INFO(" SKILL_TERROR's Cooltime is not delta over {}", SkillSystem::GetNextSkillUseTime(character, dwVnum) - dwCur);
		return false;
	}

	int iNeededSP = 0;

	if (IS_SET(pkSk->dwFlag, SKILL_FLAG_USE_HP_AS_COST))
	{
		pkSk->SetSPCostVar("maxhp", ecs::PointSystem::GetMaxHP(e));
		pkSk->SetSPCostVar("v", ecs::PlayerRuntime::GetHP(e));
		iNeededSP = (int) pkSk->kSPCostPoly.Eval();

		// ADD_GRANDMASTER_SKILL
		if (SkillSystem::GetSkillMasterType(e, dwVnum) >= SKILL_GRAND_MASTER && bUseGrandMaster)
		{
			iNeededSP = (int) pkSk->kGrandMasterAddSPCostPoly.Eval();
		}
		// END_OF_ADD_GRANDMASTER_SKILL

		if (ecs::PlayerRuntime::GetHP(e) < iNeededSP)
			return false;

		ecs::PointSystem::Change(e, POINT_HP, -iNeededSP);
	}
	else
	{
		// SKILL_FOMULA_REFACTORING
		pkSk->SetSPCostVar("maxhp", ecs::PointSystem::GetMaxHP(e));
		pkSk->SetSPCostVar("maxv", ecs::PointSystem::GetMaxSP(e));
		pkSk->SetSPCostVar("v", ecs::PlayerRuntime::GetSP(e));

		iNeededSP = (int) pkSk->kSPCostPoly.Eval();

		if (SkillSystem::GetSkillMasterType(e, dwVnum) >= SKILL_GRAND_MASTER && bUseGrandMaster)
		{
			iNeededSP = (int) pkSk->kGrandMasterAddSPCostPoly.Eval();
		}
		// END_OF_SKILL_FOMULA_REFACTORING

		if (ecs::PlayerRuntime::GetSP(e) < iNeededSP)
			return false;

#ifdef TEXTS_IMPROVEMENT
		if (test_server) {
			ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 104, "%s#%d", pkSk->szName, iNeededSP);
		}
#endif
		ecs::PointSystem::Change(e, POINT_SP, -iNeededSP);
	}

	if (IS_SET(pkSk->dwFlag, SKILL_FLAG_SELFONLY))
	{
		victimEntity = character;
	}

	if ((pkSk->dwVnum == SKILL_MUYEONG) || (pkSk->IsChargeSkill() && !AffectSystem::IsAffectFlag(e, AFF_TANHWAN_DASH) && !ecs::IsCharacter(victimEntity)))
	{
		victimEntity = character;
	}

	int iSplashCount = 1;
	if (SkillSystem::IsCooltimeDisabled(e))
		SkillSystem::ResetSkillHitTargets(character, dwVnum);
	if (false == SkillSystem::IsCooltimeDisabled(e))
	{
#ifdef ENABLE_NEW_GYEONGGONG_SKILL
		if (dwVnum == SKILL_GYEONGGONG)
		{
			if (false ==
					SkillSystem::RegisterSkillUse(character, dwVnum,
						bUseGrandMaster, (ecs::IsCharacter(victimEntity) && SKILL_HORSE_WILDATTACK != dwVnum) ? victimEntity : entt::null, SkillSystem::ComputeCooltime(character, iCooltime * 1000), iSplashCount, 25000))
			{
				if (test_server)
					ecs::ChatSystem::Send(character, CHAT_TYPE_NOTICE, "cooltime not finished %s %d", pkSk->szName, iCooltime);
				return false;
			}
		}
		else
		{
			if (false ==
					SkillSystem::RegisterSkillUse(character, dwVnum,
						bUseGrandMaster,
						(ecs::IsCharacter(victimEntity) && SKILL_HORSE_WILDATTACK != dwVnum) ? victimEntity : entt::null,
						SkillSystem::ComputeCooltime(character, iCooltime * 1000),
				   		iSplashCount,
				   		lMaxHit))
			{
				if (test_server)
					ecs::ChatSystem::Send(character, CHAT_TYPE_NOTICE, "cooltime not finished %s %d", pkSk->szName, iCooltime);
				return false;
			}

		}
#else
		if (false ==
				SkillSystem::RegisterSkillUse(character, dwVnum,
					bUseGrandMaster,
					(ecs::IsCharacter(victimEntity) && SKILL_HORSE_WILDATTACK != dwVnum) ? victimEntity : entt::null,
				   	SkillSystem::ComputeCooltime(character, iCooltime * 1000),
				   	iSplashCount,
				   	lMaxHit))
		{
			if (test_server)
				ecs::ChatSystem::Send(character, CHAT_TYPE_NOTICE, "cooltime not finished %s %d", pkSk->szName, iCooltime);

			return false;
		}
#endif
	}

#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
    if (WarriorExpansion::IsSkill(dwVnum)) {
        WarriorExpansion::AcceptedCast(e,dwVnum,victimEntity);
        SkillSystem::SetLastSkillTime(character,get_dword_time());
        return true;
    }
#endif
	EclipseRaid::OnSkill(e, dwVnum);

	if (dwVnum == SKILL_CHAIN)
	{
		SkillSystem::ResetChainLightningIndex(e);
		SkillSystem::AddChainLightningExcept(e, victimEntity);
	}

#ifdef GROUP_BUFF
	if (dwVnum == 94 || dwVnum == 95 || dwVnum == 96 || dwVnum == 110 || dwVnum == 111) {
		if (ecs::SocialSystem::GetParty(e) != entt::null && ecs::IsCharacter(victimEntity))
		{
			const entt::entity party = ecs::SocialSystem::GetParty(victimEntity);
			if (party != entt::null && ecs::SocialSystem::GetParty(e) != entt::null) {
				SkillSystem::ComputeSkillParty(character, dwVnum, character);
			}
		}
	}
#endif

#ifdef __SKILL_COLOR_SYSTEM__
    SkillSystem::CopyBuffSkillColor(character, victimEntity, dwVnum);
#endif
	if (ecs::IsCharacter(victimEntity) && ecs::SocialSystem::GetParty(e) != entt::null && (dwVnum == 94 || dwVnum == 95 || dwVnum == 96 || dwVnum == 110 || dwVnum == 111))//razor93---az egesz csoport buffolasa egyszerre------
	{
		if (dwVnum == 66)
		{
			return false;
		}

		if (ecs::SocialSystem::GetParty(victimEntity) != entt::null){
			if (ecs::SocialSystem::GetParty(victimEntity) == ecs::SocialSystem::GetParty(e)){
				SkillSystem::ComputeSkillParty(character, dwVnum, character);
			}
		}
	}//------------------------------------------------------------------2024-12-30------------------------------------------------------------------------------
	if (IS_SET(pkSk->dwFlag, SKILL_FLAG_SELFONLY))
    {
#ifdef ENABLE_WARRIOR_SKILL_EXPANSION
        // Expanded buffs activate on the authoritative release event, like their visual motion.
        if (!WarriorExpansion::IsBuff(dwVnum))
#endif
            SkillSystem::ComputeSkill(e, dwVnum, character);
    }
	else if (!IS_SET(pkSk->dwFlag, SKILL_FLAG_ATTACK))
		SkillSystem::ComputeSkill(e, dwVnum, victimEntity);
	else if (dwVnum == SKILL_BYEURAK)
		SkillSystem::ComputeSkill(e, dwVnum, victimEntity);
	else if (dwVnum == SKILL_MUYEONG || pkSk->IsChargeSkill())
		SkillSystem::ComputeSkill(e, dwVnum, victimEntity);

	SkillSystem::SetLastSkillTime(character, get_dword_time());

	return true;
}

int32_t skill_muyoung_event(ecs::timers::Context event, int32_t processing_time)
{
	char_event_info* info = dynamic_cast<char_event_info*>( event.Info() );

	if ( info == nullptr)
	{
		LOG_ERROR("skill_muyoung_event> <Factor> Null pointer");
		return 0;
	}

	if (!ecs::IsCharacter(info->ch)) { // <Factor>
		return 0;
	}
	const entt::entity character = info->ch;
    const auto current = [&] {
        const auto* timers = g_registry.valid(character) ? g_registry.try_get<ecs::SkillTimers>(character) : nullptr;
        return timers && timers->muyeong == event.handle && ecs::timers::Valid(event.handle);
    };
    if (!current()) return 0;

	if (!AffectSystem::IsAffectFlag(character, AFF_MUYEONG))
	{
		SkillSystem::StopMuyeongEvent(character);
		return 0;
	}

	// 1. Find Victim
	FFindNearVictim f(character, character);
	if (ecs::SpatialService::Owner(g_registry, character))
	{
		ecs::ForEachAround(g_registry, character, f);
		// 2. Shoot!
		if (f.GetVictim() != entt::null)
		{
			CombatSystem::CreateFly(character, FLY_SKILL_MUYEONG, f.GetVictim());
			if (!current()) return 0;
			SkillSystem::ComputeSkill(character, SKILL_MUYEONG, f.GetVictim());
		}
	}

	return current() ? PASSES_PER_SEC(3) : 0;
}

void SkillSystem::StartMuyeongEvent(entt::entity e)
{
	if (!ecs::IsCharacter(e))
		return;

	auto& timers = g_registry.get_or_emplace<ecs::SkillTimers>(e);
	if (ecs::timers::Valid(timers.muyeong))
		return;
	timers.muyeong.reset();

	auto info = ecs::timers::MakeData<char_event_info>();

	info->ch = e;
    auto timer = ecs::timers::Schedule(skill_muyoung_event, std::move(info), PASSES_PER_SEC(1));
    auto* current = ecs::IsCharacter(e) ? g_registry.try_get<ecs::SkillTimers>(e) : nullptr;
    if (current && !current->muyeong && ecs::timers::Valid(timer)) current->muyeong = timer;
    else ecs::timers::Cancel(timer);
}

void SkillSystem::StopMuyeongEvent(entt::entity e)
{
	if (e == entt::null || !g_registry.valid(e))
		return;

    if (auto* timers = g_registry.try_get<ecs::SkillTimers>(e)) {
        auto timer = std::exchange(timers->muyeong, {});
        ecs::timers::Cancel(timer);
    }
}

#ifdef ENABLE_NEW_GYEONGGONG_SKILL
int32_t skill_gyeongGong_event(ecs::timers::Context event, int32_t processing_time)
{
	char_event_info* info = dynamic_cast<char_event_info*>( event.Info() );

	if ( info == nullptr)
	{
		LOG_ERROR("skill_gyeongGong_event> <Factor> Null pointer");
		return 0;
	}

	if (!ecs::IsCharacter(info->ch)) { // <Factor>
		return 0;
	}
	const entt::entity character = info->ch;
    const auto current = [&] {
        const auto* timers = g_registry.valid(character) ? g_registry.try_get<ecs::SkillTimers>(character) : nullptr;
        return timers && timers->gyeongGong == event.handle && ecs::timers::Valid(event.handle);
    };
    if (!current()) return 0;

	if (!AffectSystem::IsAffectFlag(character, AFF_GYEONGGONG))
	{
		SkillSystem::StopGyeongGongEvent(character);
		return 0;
	}

	SkillSystem::ComputeGyeongGongSkill(character, SKILL_GYEONGGONG, character);

	return current() ? PASSES_PER_SEC(2) : 0;
}

void SkillSystem::StartGyeongGongEvent(entt::entity e)
{
	if (!ecs::IsCharacter(e))
		return;

	auto& timers = g_registry.get_or_emplace<ecs::SkillTimers>(e);
	if (ecs::timers::Valid(timers.gyeongGong))
		return;
	timers.gyeongGong.reset();

	auto info = ecs::timers::MakeData<char_event_info>();

	info->ch = e;
    auto timer = ecs::timers::Schedule(skill_gyeongGong_event, std::move(info), PASSES_PER_SEC(1));
    auto* current = ecs::IsCharacter(e) ? g_registry.try_get<ecs::SkillTimers>(e) : nullptr;
    if (current && !current->gyeongGong && ecs::timers::Valid(timer)) current->gyeongGong = timer;
    else ecs::timers::Cancel(timer);
}

void SkillSystem::StopGyeongGongEvent(entt::entity e)
{
	if (e == entt::null || !g_registry.valid(e))
		return;

    if (auto* timers = g_registry.try_get<ecs::SkillTimers>(e)) {
        auto timer = std::exchange(timers->gyeongGong, {});
        ecs::timers::Cancel(timer);
    }
}
#endif

struct mob_skill_event_info : ecs::timers::Data
{
	entt::entity ch { entt::null };
	PIXEL_POSITION pos;
	uint32_t vnum;
	int index;
	uint8_t level;

	mob_skill_event_info()
	: ch()
	, pos()
	, vnum(0)
	, index(0)
	, level(0)
	{
	}
};

int32_t mob_skill_hit_event(ecs::timers::Context event, int32_t processing_time)
{
	mob_skill_event_info * info = dynamic_cast<mob_skill_event_info *>( event.Info() );

	if ( info == nullptr)
	{
		LOG_ERROR("mob_skill_event_info> <Factor> Null pointer");
		return 0;
	}

	// <Factor>
	if (!ecs::IsCharacter(info->ch)) {
		return 0;
	}

	const entt::entity e = info->ch;
	const auto current = [&] {
		const auto* events = ecs::IsCharacter(e) ? g_registry.try_get<ecs::MobSkillEvents>(e) : nullptr;
		if (!events || !ecs::timers::Valid(event.handle)) return false;
		const auto it = events->pending.find(info->index);
		return it != events->pending.end() && it->second == event.handle;
	};
	if (!current()) return 0;
	if (e != entt::null)
		g_dispatcher.trigger(ecs::EvSkillUsed { e, info->vnum });
	if (!current()) return 0;
	SkillSystem::ComputeSkillAtPosition(e, info->vnum, info->pos, info->level);
	if (current()) SkillSystem::ForgetMobSkillEvent(e, info->index);

	return 0;
}

#ifdef __VERSION_162__
struct FHealerParty
{
	explicit FHealerParty(entt::entity healer)
		: m_healer(healer)
	{
	}

	void operator () (entt::entity target)
	{
		const int64_t iRevive = static_cast<int64_t>(ecs::PointSystem::GetMaxHP(m_healer)) / 100 * 15;
		const int64_t curHP = static_cast<int64_t>(ecs::PlayerRuntime::GetHP(target));
		const int64_t maxHP = static_cast<int64_t>(ecs::PointSystem::GetMaxHP(target));
		const int64_t iHP = (maxHP >= curHP + iRevive) ? (curHP + iRevive) : maxHP;
		ecs::PlayerRuntime::SetHP(target, static_cast<uint64_t>(iHP));
		if (iHP>curHP) DungeonUi::Events::Healing(m_healer,target,static_cast<std::uint64_t>(iHP-curHP));
		NetworkSyncSystem::BroadcastEffect(g_registry, target, SE_EFFECT_HEALER);
		LOG_INFO("FHealerParty: {} (entity: {}) heal the HP of {} (entity: {}) with {} (new HP: {}).", ecs::PlayerRuntime::GetName(m_healer).data(), static_cast<uint32_t>(m_healer), ecs::PlayerRuntime::GetName(target).data(), static_cast<uint32_t>(target), iRevive, ecs::PlayerRuntime::GetHP(target));
	}

	entt::entity m_healer;
};
#endif

namespace SkillSystem {

// The mob skill body: cooldowns and pending hits are components, and the hit
// itself is ComputeSkillAtPosition.
bool UseMobSkill(entt::entity e, unsigned int idx)
{
    if (e == entt::null || !g_registry.valid(e) || ecs::PlayerRuntime::IsPC(e))
        return false;

    const TMobSkillInfo* info = GetMobSkill(e, idx);
    if (!info)
        return false;

    const uint32_t vnum = info->dwSkillVnum;
    CSkillProto* proto = CSkillManager::instance().Get(vnum);
    if (!proto)
        return false;

    const float k = 1.0 * GetSkillPower(e, proto->dwVnum, info->bSkillLevel) * proto->bMaxLevel / 100;

    proto->kCooldownPoly.SetVar("k", k);
    const int cooltime = static_cast<int>(proto->kCooldownPoly.Eval() * 1000);

    SetMobSkillCooltime(e, idx, get_dword_time() + cooltime);

    LOG_INFO("USE_MOB_SKILL: {} idx {} vnum {} cooltime {}",
        ecs::PlayerRuntime::GetName(e), idx, vnum, cooltime);

#ifdef __VERSION_162__
    if (ecs::PlayerRuntime::IsMonster(e) && proto->dwVnum == HEALING_SKILL_VNUM) {
        const entt::entity party = ecs::SocialSystem::GetParty(e);
        if (party != entt::null && IS_SET(proto->dwFlag, SKILL_FLAG_PARTY)) {
            FHealerParty heal(e);
            PartySystem::ForEachOnlineMember(party, heal);
        } else {
            // Heal fifteen percent of the maximum, capped at full.
            const int64_t maxHP = ecs::PointSystem::GetMaxHP(e);
            const int64_t revive = maxHP / 100 * 15;
            const int64_t current = ecs::PlayerRuntime::GetHP(e);
            ecs::PlayerRuntime::SetHP(e, maxHP >= current + revive ? current + revive : maxHP);
            NetworkSyncSystem::BroadcastEffect(g_registry, e, SE_EFFECT_HEALER);
            LOG_INFO("FHealer: {} heals for {} (new HP: {}).",
                ecs::PlayerRuntime::GetName(e), revive, ecs::PlayerRuntime::GetHP(e));
        }

        return true;
    }
#endif

    const CMob* mob = MobProtoOf(e);
    if (!mob || mob->m_mobSkillInfo[idx].vecSplashAttack.empty()) {
        LOG_ERROR("No skill hit data for mob {} index {}", ecs::PlayerRuntime::GetName(e), idx);
        return false;
    }

    for (size_t i = 0; i < mob->m_mobSkillInfo[idx].vecSplashAttack.size(); i++) {
        PIXEL_POSITION pos;
        pos.x = ecs::PlayerRuntime::GetX(e);
        pos.y = ecs::PlayerRuntime::GetY(e);
        pos.z = ecs::PlayerRuntime::GetZ(e);

        const TMobSplashAttackInfo& splash = mob->m_mobSkillInfo[idx].vecSplashAttack[i];

        if (splash.dwHitDistance) {
            float fx = 0.0f;
            float fy = 0.0f;
            GetDeltaByDegree(ecs::PlayerRuntime::GetRotation(e), splash.dwHitDistance, &fx, &fy);
            pos.x += static_cast<int32_t>(fx);
            pos.y += static_cast<int32_t>(fy);
        }

        if (splash.dwTiming) {
            if (test_server)
                LOG_INFO("               timing {}ms", splash.dwTiming);

            auto event = ecs::timers::MakeData<mob_skill_event_info>();
            event->ch = e;
            event->pos = pos;
            event->level = info->bSkillLevel;
            event->vnum = vnum;
            event->index = i;

            // A repeat use of the same slot cancels the hit still in flight.
            CancelMobSkillEvent(e, static_cast<int>(i));

            if (!ecs::IsCharacter(e)) return false;
            auto timer = ecs::timers::Schedule(mob_skill_hit_event, std::move(event), PASSES_PER_SEC(splash.dwTiming) / 1000);
            if (!ecs::IsCharacter(e)) {
                ecs::timers::Cancel(timer);
                return false;
            }
            auto& pending = g_registry.get_or_emplace<ecs::MobSkillEvents>(e).pending;
            if (!pending.emplace(static_cast<int>(i), timer).second)
                ecs::timers::Cancel(timer);
        } else {
            SkillSystem::ComputeSkillAtPosition(e, vnum, pos, info->bSkillLevel);
        }
    }

    return true;
}

} // namespace SkillSystem

bool SkillSystem::IsUsableSkillMotion(entt::entity e, uint32_t dwMotionIndex)
{
	uint32_t selfJobGroup = (ecs::PlayerRuntime::GetJob(e)+1) * 10 + SkillSystem::GetSkillGroup(e);
	const uint32_t SKILL_NUM = 158;
	static uint32_t s_anSkill2JobGroup[SKILL_NUM] = {
		0, // common_skill 0
		11, // job_skill 1
		11, // job_skill 2
		11, // job_skill 3
		11, // job_skill 4
		11, // job_skill 5
		11, // job_skill 6
		0, // common_skill 7
		0, // common_skill 8
		0, // common_skill 9
		0, // common_skill 10
		0, // common_skill 11
		0, // common_skill 12
		0, // common_skill 13
		0, // common_skill 14
		0, // common_skill 15
		12, // job_skill 16
		12, // job_skill 17
		12, // job_skill 18
		12, // job_skill 19
		12, // job_skill 20
		12, // job_skill 21
		0, // common_skill 22
		0, // common_skill 23
		0, // common_skill 24
		0, // common_skill 25
		0, // common_skill 26
		0, // common_skill 27
		0, // common_skill 28
		0, // common_skill 29
		0, // common_skill 30
		21, // job_skill 31
		21, // job_skill 32
		21, // job_skill 33
		21, // job_skill 34
		21, // job_skill 35
		21, // job_skill 36
		0, // common_skill 37
		0, // common_skill 38
		0, // common_skill 39
		0, // common_skill 40
		0, // common_skill 41
		0, // common_skill 42
		0, // common_skill 43
		0, // common_skill 44
		0, // common_skill 45
		22, // job_skill 46
		22, // job_skill 47
		22, // job_skill 48
		22, // job_skill 49
		22, // job_skill 50
		22, // job_skill 51
		0, // common_skill 52
		0, // common_skill 53
		0, // common_skill 54
		0, // common_skill 55
		0, // common_skill 56
		0, // common_skill 57
		0, // common_skill 58
		0, // common_skill 59
		0, // common_skill 60
		31, // job_skill 61
		31, // job_skill 62
		31, // job_skill 63
		31, // job_skill 64
		31, // job_skill 65
		31, // job_skill 66
		0, // common_skill 67
		0, // common_skill 68
		0, // common_skill 69
		0, // common_skill 70
		0, // common_skill 71
		0, // common_skill 72
		0, // common_skill 73
		0, // common_skill 74
		0, // common_skill 75
		32, // job_skill 76
		32, // job_skill 77
		32, // job_skill 78
		32, // job_skill 79
		32, // job_skill 80
		32, // job_skill 81
		0, // common_skill 82
		0, // common_skill 83
		0, // common_skill 84
		0, // common_skill 85
		0, // common_skill 86
		0, // common_skill 87
		0, // common_skill 88
		0, // common_skill 89
		0, // common_skill 90
		41, // job_skill 91
		41, // job_skill 92
		41, // job_skill 93
		41, // job_skill 94
		41, // job_skill 95
		41, // job_skill 96
		0, // common_skill 97
		0, // common_skill 98
		0, // common_skill 99
		0, // common_skill 100
		0, // common_skill 101
		0, // common_skill 102
		0, // common_skill 103
		0, // common_skill 104
		0, // common_skill 105
		42, // job_skill 106
		42, // job_skill 107
		42, // job_skill 108
		42, // job_skill 109
		42, // job_skill 110
		42, // job_skill 111
		0, // common_skill 112
		0, // common_skill 113
		0, // common_skill 114
		0, // common_skill 115
		0, // common_skill 116
		0, // common_skill 117
		0, // common_skill 118
		0, // common_skill 119
		0, // common_skill 120
		0, // common_skill 121
		0, // common_skill 122
		0, // common_skill 123
		0, // common_skill 124
		0, // common_skill 125
		0, // common_skill 126
		0, // common_skill 127
		0, // common_skill 128
		0, // common_skill 129
		0, // common_skill 130
		0, // common_skill 131
		0, // common_skill 132
		0, // common_skill 133
		0, // common_skill 134
		0, // common_skill 135
		0, // common_skill 136
		0, // job_skill 137
		0, // job_skill 138
		0, // job_skill 139
		0, // job_skill 140
		0, // common_skill 141
		0, // common_skill 142
		0, // common_skill 143
		0, // common_skill 144
		0, // common_skill 145
		0, // common_skill 146
		0, // common_skill 147
		0, // common_skill 148
		0, // common_skill 149
		0, // common_skill 150
		0, // common_skill 151
		0, // job_skill 152
		0, // job_skill 153
		0, // job_skill 154
		0, // job_skill 155
		0, // job_skill 156
		0, // job_skill 157
	}; // s_anSkill2JobGroup

	const uint32_t MOTION_MAX_NUM 	= 124;
	const uint32_t SKILL_LIST_MAX_COUNT	= 5;
	static uint32_t s_anMotion2SkillVnumList[MOTION_MAX_NUM][SKILL_LIST_MAX_COUNT] =
	{
		{   0,		0,			0,			0,			0		}, //  0

		{   4,		1,			31,			61,			91		}, //  1
		{   4,		2,			32,			62,			92		}, //  2
		{   4,		3,			33,			63,			93		}, //  3
		{   4,		4,			34,			64,			94		}, //  4
		{   4,		5,			35,			65,			95		}, //  5
		{   4,		6,			36,			66,			96		}, //  6
		{   0,		0,			0,			0,			0		}, //  7
		{   0,		0,			0,			0,			0		}, //  8

		{   0,		0,			0,			0,			0		}, //  9
		{   0,		0,			0,			0,			0		}, //  10
		{   0,		0,			0,			0,			0		}, //  11
		{   0,		0,			0,			0,			0		}, //  12
		{   0,		0,			0,			0,			0		}, //  13
		{   0,		0,			0,			0,			0		}, //  14
		{   0,		0,			0,			0,			0		}, //  15

		{   4,		16,			46,			76,			106		}, //  16
		{   4,		17,			47,			77,			107		}, //  17
		{   4,		18,			48,			78,			108		}, //  18
		{   4,		19,			49,			79,			109		}, //  19
		{   4,		20,			50,			80,			110		}, //  20
		{   4,		21,			51,			81,			111		}, //  21
		{   0,		0,			0,			0,			0		}, //  22
		{   0,		0,			0,			0,			0		}, //  23

		{   0,		0,			0,			0,			0		}, //  24
		{   0,		0,			0,			0,			0		}, //  25

		{   4,		1,			31,			61,			91		}, //  26
		{   4,		2,			32,			62,			92		}, //  27
		{   4,		3,			33,			63,			93		}, //  28
		{   4,		4,			34,			64,			94		}, //  29
		{   4,		5,			35,			65,			95		}, //  30
		{   4,		6,			36,			66,			96		}, //  31
		{   0,		0,			0,			0,			0		}, //  32
		{   0,		0,			0,			0,			0		}, //  33

		{   0,		0,			0,			0,			0		}, //  34
		{   0,		0,			0,			0,			0		}, //  35
		{   0,		0,			0,			0,			0		}, //  36
		{   0,		0,			0,			0,			0		}, //  37
		{   0,		0,			0,			0,			0		}, //  38
		{   0,		0,			0,			0,			0		}, //  39
		{   0,		0,			0,			0,			0		}, //  40

		{   4,		16,			46,			76,			106		}, //  41
		{   4,		17,			47,			77,			107		}, //  42
		{   4,		18,			48,			78,			108		}, //  43
		{   4,		19,			49,			79,			109		}, //  44
		{   4,		20,			50,			80,			110		}, //  45
		{   4,		21,			51,			81,			111		}, //  46
		{   0,		0,			0,			0,			0		}, //  47
		{   0,		0,			0,			0,			0		}, //  48

		{   0,		0,			0,			0,			0		}, //  49
		{   0,		0,			0,			0,			0		}, //  50

		{   4,		1,			31,			61,			91		}, //  51
		{   4,		2,			32,			62,			92		}, //  52
		{   4,		3,			33,			63,			93		}, //  53
		{   4,		4,			34,			64,			94		}, //  54
		{   4,		5,			35,			65,			95		}, //  55
		{   4,		6,			36,			66,			96		}, //  56
		{   0,		0,			0,			0,			0		}, //  57
		{   0,		0,			0,			0,			0		}, //  58

		{   0,		0,			0,			0,			0		}, //  59
		{   0,		0,			0,			0,			0		}, //  60
		{   0,		0,			0,			0,			0		}, //  61
		{   0,		0,			0,			0,			0		}, //  62
		{   0,		0,			0,			0,			0		}, //  63
		{   0,		0,			0,			0,			0		}, //  64
		{   0,		0,			0,			0,			0		}, //  65

		{   4,		16,			46,			76,			106		}, //  66
		{   4,		17,			47,			77,			107		}, //  67
		{   4,		18,			48,			78,			108		}, //  68
		{   4,		19,			49,			79,			109		}, //  69
		{   4,		20,			50,			80,			110		}, //  70
		{   4,		21,			51,			81,			111		}, //  71
		{   0,		0,			0,			0,			0		}, //  72
		{   0,		0,			0,			0,			0		}, //  73

		{   0,		0,			0,			0,			0		}, //  74
		{   0,		0,			0,			0,			0		}, //  75

		{   4,		1,			31,			61,			91		}, //  76
		{   4,		2,			32,			62,			92		}, //  77
		{   4,		3,			33,			63,			93		}, //  78
		{   4,		4,			34,			64,			94		}, //  79
		{   4,		5,			35,			65,			95		}, //  80
		{   4,		6,			36,			66,			96		}, //  81
		{   0,		0,			0,			0,			0		}, //  82
		{   0,		0,			0,			0,			0		}, //  83

		{   0,		0,			0,			0,			0		}, //  84
		{   0,		0,			0,			0,			0		}, //  85
		{   0,		0,			0,			0,			0		}, //  86
		{   0,		0,			0,			0,			0		}, //  87
		{   0,		0,			0,			0,			0		}, //  88
		{   0,		0,			0,			0,			0		}, //  89
		{   0,		0,			0,			0,			0		}, //  90

		{   4,		16,			46,			76,			106		}, //  91
		{   4,		17,			47,			77,			107		}, //  92
		{   4,		18,			48,			78,			108		}, //  93
		{   4,		19,			49,			79,			109		}, //  94
		{   4,		20,			50,			80,			110		}, //  95
		{   4,		21,			51,			81,			111		}, //  96
		{   0,		0,			0,			0,			0		}, //  97
		{   0,		0,			0,			0,			0		}, //  98

		{   0,		0,			0,			0,			0		}, //  99
		{   0,		0,			0,			0,			0		}, //  100

		{   1,  152,    0,    0,    0}, //  101
		{   1,  153,    0,    0,    0}, //  102
		{   1,  154,    0,    0,    0}, //  103
		{   1,  155,    0,    0,    0}, //  104
		{   1,  156,    0,    0,    0}, //  105
		{   1,  157,    0,    0,    0}, //  106

		{   0,    0,    0,    0,    0}, //  107
		{   0,    0,    0,    0,    0}, //  108
		{   0,    0,    0,    0,    0}, //  109
		{   0,    0,    0,    0,    0}, //  110
		{   0,    0,    0,    0,    0}, //  111
		{   0,    0,    0,    0,    0}, //  112
		{   0,    0,    0,    0,    0}, //  113
		{   0,    0,    0,    0,    0}, //  114
		{   0,    0,    0,    0,    0}, //  115
		{   0,    0,    0,    0,    0}, //  116
		{   0,    0,    0,    0,    0}, //  117
		{   0,    0,    0,    0,    0}, //  118
		{   0,    0,    0,    0,    0}, //  119
		{   0,    0,    0,    0,    0}, //  120

		{   2,  137,  140,    0,    0}, //  121
		{   1,  138,    0,    0,    0}, //  122
		{   1,  139,    0,    0,    0}, //  123
	};

	if (dwMotionIndex >= MOTION_MAX_NUM)
	{
		LOG_ERROR("OUT_OF_MOTION_VNUM: name={}, motion={}/{}", ecs::PlayerRuntime::GetName(e), dwMotionIndex, MOTION_MAX_NUM);
		return false;
	}

	uint32_t* skillVNums = s_anMotion2SkillVnumList[dwMotionIndex];

	uint32_t skillCount = *skillVNums++;
	if (skillCount >= SKILL_LIST_MAX_COUNT)
	{
		LOG_ERROR("OUT_OF_SKILL_LIST: name={}, count={}/{}", ecs::PlayerRuntime::GetName(e), skillCount, static_cast<int>(SKILL_LIST_MAX_COUNT));
		return false;
	}

	for (uint32_t skillIndex = 0; skillIndex != skillCount; ++skillIndex)
	{
		if (skillIndex >= SKILL_MAX_NUM)
		{
			LOG_ERROR("OUT_OF_SKILL_VNUM: name={}, skill={}/{}", ecs::PlayerRuntime::GetName(e), skillIndex, static_cast<int>(SKILL_MAX_NUM));
			return false;
		}

		uint32_t eachSkillVNum = skillVNums[skillIndex];
		if ( eachSkillVNum != 0 )
		{
			uint32_t eachJobGroup = s_anSkill2JobGroup[eachSkillVNum];

			if (0 == eachJobGroup || eachJobGroup == selfJobGroup)
			{
				// GUILDSKILL_BUG_FIX
				uint32_t eachSkillLevel = 0;

				if (eachSkillVNum >= GUILD_SKILL_START && eachSkillVNum <= GUILD_SKILL_END)
				{
					if (ecs::SocialSystem::GetGuild(e))
						eachSkillLevel = ecs::SocialSystem::GetGuild(e)->GetSkillLevel(eachSkillVNum);
					else
						eachSkillLevel = 0;
				}
				else
				{
					eachSkillLevel = SkillSystem::GetSkillLevel(e, eachSkillVNum);
				}

				if (eachSkillLevel > 0)
				{
					return true;
				}
				// END_OF_GUILDSKILL_BUG_FIX
			}
		}
	}

	return false;
}

eMountType GetMountLevelByVnum(uint32_t dwMountVnum, bool IsNew) // updated to 2014/12/10
{
	if (!dwMountVnum)
		return MOUNT_TYPE_NONE;

	switch (dwMountVnum)
	{
		// ### YES SKILL
		// @fixme116 begin
		case 20107: // normal military horse (no guild)
		case 20108: // normal military horse (guild member)
		case 20109: // normal military horse (guild master)
			if (IsNew)
				return MOUNT_TYPE_NONE;
		// @fixme116 end
		// Classic
		case 20110: // Classic Boar
		case 20111: // Classic Wolf
		case 20112: // Classic Tiger
		case 20113: // Classic Lion
		case 20114: // White Lion
		// Special Lv2
		case 20115: // Wild Battle Boar
		case 20116: // Fight Wolf
		case 20117: // Storm Tiger
		case 20118: // Battle Lion (bugged)
		case 20205: // Wild Battle Boar (alternative)
		case 20206: // Fight Wolf (alternative)
		case 20207: // Storm Tiger (alternative)
		case 20208: // Battle Lion (bugged) (alternative)
		// Royal Tigers
		case 20120: // blue
		case 20121: // dark red
		case 20122: // gold
		case 20123: // green
		case 20124: // pied
		case 20125: // white
		// Royal mounts (Special Lv3)
		case 20209: // Royal Boar
		case 20210: // Royal Wolf
		case 20211: // Royal Tiger
		case 20212: // Royal Lion
		//
		case 20215: // Rudolph m Lv3 (yes skill, yes atk)
		case 20218: // Rudolph f Lv3 (yes skill, yes atk)
		case 20225: // Dyno Lv3 (yes skill, yes atk)
		case 20230: // Turkey Lv3 (yes skill, yes atk)
			return MOUNT_TYPE_MILITARY;
			break;
		// ### NO SKILL YES ATK
		// @fixme116 begin
		case 20101:
		case 20102:
		case 20103:
		case 20104: // normal combat horse (no guild)
		case 20105: // normal combat horse (guild member)
		case 20106: // normal combat horse (guild master)
			if (IsNew)
				return MOUNT_TYPE_NONE;
		// @fixme116 end
		case 20119: // Black Horse (no skill, yes atk)
		case 20214: // Rudolph m Lv2 (no skill, yes atk)
		case 20217: // Rudolph f Lv2 (no skill, yes atk)
		case 20219: // Equus Porphyreus (no skill, yes atk)
		case 20220: // Comet (no skill, yes atk)
		case 20221: // Polar Predator (no skill, yes atk)
		case 20222: // Armoured Panda (no skill, yes atk)
		case 20224: // Dyno Lv2 (no skill, yes atk)
		case 20226: // Nightmare (no skill, yes atk)
		case 20227: // Unicorn (no skill, yes atk)
		case 20229: // Turkey Lv2 (no skill, yes atk)
		case 20231: // Leopard (no skill, yes atk)
		case 20232: // Black Panther (no skill, yes atk)
			return MOUNT_TYPE_COMBAT;
			break;
		// ### NO SKILL NO ATK
		// @fixme116 begin
		//case 20101: // normal beginner horse (no guild)		 // Ixtreeme
		//case 20102: // normal beginner horse (guild member)	 // Ixtreeme
		//case 20103: // normal beginner horse (guild master)	 // Ixtreeme
		//	if (IsNew)											 // Ixtreeme
		//		return MOUNT_TYPE_NONE;							 // Ixtreeme
		// @fixme116 end
		case 20213: // Rudolph m Lv1 (no skill, no atk)
		case 20216: // Rudolph f Lv1 (no skill, no atk)
		// Special Lv1
		case 20201: // Boar Lv1 (no skill, no atk)
		case 20202: // Wolf Lv1 (no skill, no atk)
		case 20203: // Tiger Lv1 (no skill, no atk)
		case 20204: // Lion Lv1 (no skill, no atk)
		//
		case 20223: // Dyno Lv1 (no skill, no atk)
		case 20228: // Turkey Lv1 (no skill, no atk)
			return MOUNT_TYPE_NORMAL;
			break;
		default:
			return MOUNT_TYPE_NONE;
			break;
	}
}
