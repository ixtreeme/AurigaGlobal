#include "stdafx.h"
#include "DungeonRanking.hpp"
#include "../network/db.h"
#include "../core/utils.h"
#include <functional>
namespace DungeonRanking {
	// Non blocking ranking write: the read runs on the DB worker, the write is
// issued from the result callback.
static void DungeonRankUpdateCallback(SQLMsg* msg, uint32_t accId, int32_t pid, int32_t dungeonIndex, int32_t runTime, int32_t runDamage)
{
	if (msg && msg->Get() && msg->Get()->uiNumRows > 0)
	{
		MYSQL_ROW row = msg->Get()->FetchRow();
		int32_t lasttime = 0, lastdamage = 0;
		str_to_number(lasttime, row[0]);
		str_to_number(lastdamage, row[1]);

		lasttime = runTime > lasttime ? lasttime : runTime;
		lastdamage = runDamage > lastdamage ? runDamage : lastdamage;

		DBManager::instance().Query("UPDATE dungeon_ranking SET completed=completed+1, time=%d, damage=%d WHERE pid=%u AND dungeon_index=%d", lasttime, lastdamage, pid, dungeonIndex);
	}
	else
	{
		DBManager::instance().Query("INSERT INTO dungeon_ranking (acc_id, pid, dungeon_index, completed, time, damage) VALUES ('%u', '%d', '%d', '%d', '%d', '%d')", accId, pid, dungeonIndex, 1, runTime, runDamage);
	}
}

void Update(int32_t pid, int32_t dungeonIndex, int32_t runTime, int32_t runDamage, uint32_t accId)
{
	DBManager::instance().FuncQuery(std::bind(&DungeonRankUpdateCallback, std::placeholders::_1, accId, pid, dungeonIndex, runTime, runDamage),
		"SELECT time, damage FROM dungeon_ranking WHERE pid=%u AND dungeon_index=%d", pid, dungeonIndex);
}

}
