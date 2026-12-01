#include "stdafx.h"
#include <Core/Logging.hpp>
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "config.h"
#include "questmanager.h"
#undef sys_err
#ifndef _WIN32
#define sys_err(fmt, args...) quest::CQuestManager::instance().QuestErrorFmt(__FUNCTION__, __LINE__, FMT_STRING(fmt), ##args)
#else
#define sys_err(fmt, ...) quest::CQuestManager::instance().QuestErrorFmt(__FUNCTION__, __LINE__, FMT_STRING(fmt), __VA_ARGS__)
#endif
#include "../ecs/services/MapWorld.hpp"
#include "guild.h"
#include "db.h"
#include "building.h"

namespace quest
{
	//
	// "building" Lua functions
	//
	ALUA(building_get_land_id)
	{
		using namespace building;

		if (!lua_isnumber(L, 1) || !lua_isnumber(L, 2) || !lua_isnumber(L, 3))
		{
			sys_err("invalid argument");
			lua_pushnumber(L, 0);
			return 1;
		}

		CLand * pkLand = CManager::instance().FindLand((int) lua_tonumber(L, 1), (int) lua_tonumber(L, 2), (int) lua_tonumber(L, 3));
		lua_pushnumber(L, pkLand ? pkLand->GetID() : 0);
		return 1;
	}

	ALUA(building_get_land_info)
	{
		int price = 1000000000;
		int owner = 1000000000;
		int level_limit = 1000000000;

		if (lua_isnumber(L, 1))
		{
			using namespace building;

			CLand * pkLand = CManager::instance().FindLand((uint32_t) lua_tonumber(L, 1));

			if (pkLand)
			{
				const TLand & t = pkLand->GetData();

				price = t.dwPrice;
				owner = t.dwGuildID;
				level_limit = t.bGuildLevelLimit;
			}
		}
		else
			sys_err("invalid argument");

		lua_pushnumber(L, price);
		lua_pushnumber(L, owner);
		lua_pushnumber(L, level_limit);
		return 3;
	}

	ALUA(building_set_land_owner)
	{
		if (!lua_isnumber(L, 1) || !lua_isnumber(L, 2))
		{
			sys_err("invalid argument");
			return 0;
		}

		using namespace building;

		CLand * pkLand = CManager::instance().FindLand((uint32_t) lua_tonumber(L, 1));

		if (pkLand)
		{
			if (pkLand->GetData().dwGuildID == 0)
				pkLand->SetOwner((uint32_t) lua_tonumber(L, 2));
		}

		return 0;
	}

	ALUA(building_has_land)
	{
		using namespace building;

		if (!lua_isnumber(L, 1))
		{
			sys_err("invalid argument");
			lua_pushboolean(L, true);
			return 1;
		}

		/*
		if (CManager::instance().FindLandByGuild((uint32_t) lua_tonumber(L, 1)))
			lua_pushboolean(L, true);
		else
			lua_pushboolean(L, false);
		*/

		std::unique_ptr<SQLMsg> pmsg(DBManager::instance().DirectQuery("SELECT COUNT(*) FROM land%s WHERE guild_id = %d", get_table_postfix(), (uint32_t)lua_tonumber(L,1)));

		if ( pmsg->Get()->uiNumRows > 0 )
		{
			MYSQL_ROW row = pmsg->Get()->FetchRow();

			int	count = 0;
			str_to_number(count, row[0]);

			if (count == 0)
			{
				lua_pushboolean(L, false);
			}
			else
			{
				lua_pushboolean(L, true);
			}
		}
		else
		{
			lua_pushboolean(L, true);
		}

		return 1;
	}

	ALUA(building_reconstruct)
	{
		using namespace building;

		uint32_t dwNewBuilding = (uint32_t)lua_tonumber(L, 1);

		CQuestManager& q = CQuestManager::instance();

		const entt::entity npcEntity = q.GetCurrentNPCEntity();

		if (npcEntity == entt::null)
			return 0;

		CGuild* pGuild = ecs::SocialSystem::GetGuild(npcEntity);
		if (!pGuild)
			return 0;

		CLand* pLand = CManager::instance().FindLandByGuild(pGuild->GetID());
		if (!pLand)
			return 0;

		const entt::entity object = pLand->FindObjectByNPC(npcEntity);
		if (object == entt::null)
			return 0;

		ObjectSystem::Reconstruct(object, dwNewBuilding);

		return 0;
	}

	ALUA(building_upgrade_altar)
	{
		int valid = 0;
		const auto prototype = lua_tointegerx(L, 1, &valid);
		auto& quest = CQuestManager::instance();
		const auto* state = quest.GetCurrentState();
		if (!valid || !std::in_range<uint32_t>(prototype) || !lua_isyieldable(L) ||
			quest.IsInOtherPCBlock() || !state || state->co != L)
		{
			lua_pushboolean(L, false);
			return 1;
		}
		const auto character = quest.GetCurrentCharacter();
		const auto pid = ecs::PlayerRuntime::GetPlayerID(character);
		if (!building::RequestAltarUpgrade(character, quest.GetCurrentNPCEntity(), static_cast<uint32_t>(prototype),
			[pid, coroutine = L](bool ok) { CQuestManager::instance().ResumeTypedItems(pid, coroutine, ok); }))
		{
			lua_pushboolean(L, false);
			return 1;
		}
		lua_settop(L, 0);
		lua_pushliteral(L, "typed_items");
		return lua_yieldk(L, 1, 0, [](lua_State* thread, int, lua_KContext) { return lua_gettop(thread); });
	}

	void RegisterBuildingFunctionTable()
	{
		luaL_reg functions[] =
		{
			{ "get_land_id",	building_get_land_id	},
			{ "get_land_info",	building_get_land_info	},
			{ "set_land_owner",	building_set_land_owner	},
			{ "has_land",	building_has_land	},
			{ "reconstruct",	building_reconstruct	},
			{ "upgrade_altar", building_upgrade_altar },
			{nullptr, nullptr}
		};

		CQuestManager::instance().AddLuaFunctionTable("building", functions);
	}
};


