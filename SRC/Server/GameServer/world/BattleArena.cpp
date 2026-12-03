#include "stdafx.h"
#include "../ecs/SpatialHelpers.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "config.h"
#include "constants.h"
#include "BattleArena.h"
#include "start_position.h"
#include "char_manager.h"
#include "char_interface.hpp"
#include "../ecs/CharacterAccessors.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/services/MapPopulationService.hpp"
#include "regen.h"
#include "../ecs/services/MapActivityService.hpp"
#include <utility>
#include "questmanager.h"

ecs::BattleArenaState& CBattleArena::State() {
    if (!g_registry.valid(state_) || !g_registry.all_of<ecs::BattleArenaState>(state_)) {
        state_ = g_registry.create(); g_registry.emplace<ecs::BattleArenaState>(state_);
    }
    return g_registry.get<ecs::BattleArenaState>(state_);
}
CBattleArena::~CBattleArena() {
    if (g_registry.valid(state_) && g_registry.all_of<ecs::BattleArenaState>(state_)) {
        if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().CancelOwner(state_);
        g_registry.destroy(state_);
    }
}
namespace {
void FinishBattleActivity(ecs::activity::Handle token,const ecs::activity::Payload& payload) {
    auto* state=g_registry.valid(payload.owner)?g_registry.try_get<ecs::BattleArenaState>(payload.owner):nullptr;
    if(!state||state->event!=token||state->map!=payload.map)return;
    const auto& maps=ecs::MapWorld::instance().MapRuntime();
    if(maps.Valid(payload.map)&&!maps.IsDraining(payload.map))return;
    state->event={};state->map={};state->mapIndex=0;state->empire=0;
    state->status=STATUS_CLOSE;state->forceEnd=false;
    if(auto* quests=quest::CQuestManager::instance_ptr())quests->RequestSetEventFlag("battle_arena",0);
}
}

bool CBattleArena::IsRunning() {
    const auto* state = g_registry.valid(state_) ? g_registry.try_get<ecs::BattleArenaState>(state_) : nullptr;
    const auto* world = ecs::MapWorld::instance_ptr();
    return state && state->status != STATUS_CLOSE && world && world->Activities().Valid(state->event);
}

bool CBattleArena::IsBattleArenaMap(int nMapIndex)
{
	if ( nMapIndex == nBATTLE_ARENA_MAP[1] ||
		nMapIndex == nBATTLE_ARENA_MAP[2] ||
		nMapIndex == nBATTLE_ARENA_MAP[3] )
	{
		return true;
	}

	return false;
}

struct FWarpToHome
{
	void operator() (entt::entity lpCharEntity)
	{
		if ( ecs::IsCharacter(lpCharEntity) == true )
		{
			if ( ecs::PlayerRuntime::IsPC(lpCharEntity) == true )
			{
				if ( !test_server )
				{
					if ( ecs::PlayerRuntime::GetGMLevel(lpCharEntity) != GM_PLAYER ) return;
				}

				int nEmpire = ecs::PlayerRuntime::GetEmpire(lpCharEntity);
				int nMapIndex = EMPIRE_START_MAP(nEmpire);
				int x = EMPIRE_START_X(nEmpire);
				int y = EMPIRE_START_Y(nEmpire);

				ecs::MovementSystem::WarpSet(lpCharEntity, x, y, nMapIndex);
			}
		}
	}
};

void CBattleArena::SetStatus(BATTLEARENA_STATUS status) { State().status = status; }

int64_t battle_arena_event(ecs::activity::Handle token, const ecs::activity::Payload& payload) {
    auto* state = g_registry.valid(payload.owner) ? g_registry.try_get<ecs::BattleArenaState>(payload.owner) : nullptr;
    if (!state || state->event != token) return 0;
    const int mapIndex = state->mapIndex, empire = state->empire;
    auto values = payload.values;
    const auto Still = [&] {
        const auto* current = g_registry.valid(payload.owner) ? g_registry.try_get<ecs::BattleArenaState>(payload.owner) : nullptr;
        const auto& maps = ecs::MapWorld::instance().MapRuntime();
        return current && current->event == token && current->map == payload.map &&
            maps.Valid(payload.map) && !maps.IsDraining(payload.map) && maps.Find(mapIndex) == payload.map &&
            ecs::MapWorld::instance().Activities().Valid(token);
    };
    if (!Still()) return 0;
    const auto Next = [&](int64_t delay) {
        if (!Still()) return int64_t{};
        ecs::MapWorld::instance().Activities().SetValues(token, values); return delay;
    };
		switch (values[0])
		{
			case 0:
				{
					++values[0];
#ifdef TEXTS_IMPROVEMENT
					BroadcastNoticeNew(CHAT_TYPE_NOTICE, 0, 0, 549, "%d", 5);
                    if (!Still()) return 0;
#endif
				}
				return Next(test_server ? PASSES_PER_SEC(60) : PASSES_PER_SEC(60*4));

			case 1:
				{
					++values[0];
#ifdef TEXTS_IMPROVEMENT
					BroadcastNoticeNew(CHAT_TYPE_NOTICE, 0, 0, 549, "%d", 1);
                    if (!Still()) return 0;
#endif
				}
				return Next(test_server ? PASSES_PER_SEC(10) : PASSES_PER_SEC(60));

			case 2:
				{
					++values[0];
					values[1] = 0;

					quest::CQuestManager::instance().RequestSetEventFlag("battle_arena", 0);
                    if (!Still()) return 0;
#ifdef TEXTS_IMPROVEMENT
					BroadcastNoticeNew(CHAT_TYPE_NOTICE, 0, 0, 550, "");
                    if (!Still()) return 0;
#endif
					const ecs::map::Geometry* geometry = ecs::MapWorld::instance().MapRuntime().GeometryOf(payload.map);

					if (geometry)
					{
						std::string strMap = LocaleService_GetMapPath();
						if ( empire > 0 )
						{
							strMap += strRegen[empire];

							regen_do(strMap.c_str(), mapIndex, geometry->baseX, geometry->baseY, entt::null, false);
                    if (!Still()) return 0;
						}
					}
				}
				return Next(test_server ? PASSES_PER_SEC(60*1) : PASSES_PER_SEC(60*5));

			case 3 :
				{
					if ( ecs::map_population::CountMonsters(payload.map) <= 0 )
					{
						values[0] = 6;
#ifdef TEXTS_IMPROVEMENT
						SendNoticeNew(CHAT_TYPE_NOTICE, 0, mapIndex, 591, "");
                    if (!Still()) return 0;
#endif
					}
					else
					{
						values[1]++;

						if ( values[1] >= 5 )
						{
							values[0]++;
#ifdef TEXTS_IMPROVEMENT
							SendNoticeNew(CHAT_TYPE_NOTICE, 0, mapIndex, 592, "");
                    if (!Still()) return 0;
#endif
						}
						else
						{
							CBattleArena::instance().SpawnRandomStone();
						}
					}
				}
				return Next(test_server ? PASSES_PER_SEC(60) : PASSES_PER_SEC(60*5));

			case 4 :
				{
					values[0]++;
#ifdef TEXTS_IMPROVEMENT
					SendNoticeNew(CHAT_TYPE_NOTICE, 0, mapIndex, 593, "");
                    if (!Still()) return 0;
#endif
					ecs::map_population::PurgeMonsters(payload.map);
                    if (!Still()) return 0;
				}
				return Next(PASSES_PER_SEC(30));

			case 5 :
				{
                    ecs::ForEachInMap(g_registry, payload.map, [&](entt::entity actor) {
                        if (Still()) FWarpToHome{}(actor);
                    });
                    if (Still()) CBattleArena::instance().End();
				}
				return 0;

			case 6 :
				{
					values[0]++;
					values[1] = 0;
#ifdef TEXTS_IMPROVEMENT
					SendNoticeNew(CHAT_TYPE_NOTICE, 0, mapIndex, 594, "");
                    if (!Still()) return 0;
#endif
					CBattleArena::instance().SpawnLastBoss();
				}
				return Next(test_server ? PASSES_PER_SEC(60) : PASSES_PER_SEC(60*5));

			case 7 :
				{
					if ( ecs::map_population::CountMonsters(payload.map) <= 0 )
					{
#ifdef TEXTS_IMPROVEMENT
						SendNoticeNew(CHAT_TYPE_NOTICE, 0, mapIndex, 595, "");
                    if (!Still()) return 0;
#endif
						values[0] = 5;
						return Next(PASSES_PER_SEC(60));
					}

					values[1]++;

					if ( values[1] >= 6 )
					{
#ifdef TEXTS_IMPROVEMENT
						SendNoticeNew(CHAT_TYPE_NOTICE, 0, mapIndex, 596, "");
                    if (!Still()) return 0;
#endif
						ecs::map_population::PurgeMonsters(payload.map);
                    if (!Still()) return 0;
						ecs::map_population::PurgeStones(payload.map);
                    if (!Still()) return 0;
						values[0] = 5;
						return Next(PASSES_PER_SEC(60));
					}
					else
					{
						CBattleArena::instance().SpawnRandomStone();
					}
				}
				return Next(test_server ? PASSES_PER_SEC(60) : PASSES_PER_SEC(60*5));
		}

	return 0;
}

bool CBattleArena::Start(int empire) {
    auto& state = State();
    if (state.status != STATUS_CLOSE || empire < 1 || empire > 3) return false;
    const auto map = ecs::MapWorld::instance().MapRuntime().Find(nBATTLE_ARENA_MAP[empire]);
    if (!map || ecs::MapWorld::instance().MapRuntime().IsDraining(map)) return false;
    state.mapIndex = nBATTLE_ARENA_MAP[empire]; state.map = map; state.empire = empire; state.forceEnd = false;
    auto& runtime = ecs::MapWorld::instance().Activities(); runtime.Cancel(state.event);
    ecs::activity::Payload payload; payload.map = map; payload.owner = state_; payload.kind = 3;
    state.event = runtime.Schedule(std::move(payload), ecs::MapActivityDeadline(test_server ? PASSES_PER_SEC(60) : PASSES_PER_SEC(5*60)), battle_arena_event, FinishBattleActivity);
    if (!state.event) { state.status = STATUS_CLOSE; return false; }
    state.status = STATUS_BATTLE;
    const auto token = state.event; const auto owner = state_;
    const auto current = [&] {
        const auto* value = g_registry.valid(owner) ? g_registry.try_get<ecs::BattleArenaState>(owner) : nullptr;
        const auto& maps = ecs::MapWorld::instance().MapRuntime();
        return value && value->event == token && value->map == map && runtime.Valid(token) &&
            maps.Valid(map) && !maps.IsDraining(map);
    };
#ifdef TEXTS_IMPROVEMENT
    BroadcastNoticeNew(CHAT_TYPE_NOTICE, 0, 0, 551, "%s", EMPIRE_NAME(empire));
    if (!current()) return false;
    BroadcastNoticeNew(CHAT_TYPE_NOTICE, 0, 0, 552, "");
    if (!current()) return false;
#endif
    quest::CQuestManager::instance().RequestSetEventFlag("battle_arena", nBATTLE_ARENA_MAP[empire]);
    return current();
}
void CBattleArena::End() {
    auto& state = State();
    const auto event = std::exchange(state.event, {});
    ecs::MapWorld::instance().Activities().Cancel(event);
    state.forceEnd = false; state.mapIndex = 0; state.map = {}; state.empire = 0; state.status = STATUS_CLOSE;
    quest::CQuestManager::instance().RequestSetEventFlag("battle_arena", 0);
}
void CBattleArena::ForceEnd() {
    auto& state = State();
    if (state.forceEnd || state.status == STATUS_CLOSE) return;
    state.forceEnd = true;
    auto& runtime = ecs::MapWorld::instance().Activities(); runtime.Cancel(state.event);
    ecs::activity::Payload payload; payload.map = state.map; payload.owner = state_; payload.kind = 3; payload.values[0] = 3;
    state.event = runtime.Schedule(std::move(payload), ecs::MapActivityDeadline(PASSES_PER_SEC(5)), battle_arena_event, FinishBattleActivity);
}
void CBattleArena::SpawnRandomStone()
{
    const auto state = State();
    if (!state.map || !ecs::MapWorld::instance().MapRuntime().Valid(state.map) || ecs::MapWorld::instance().MapRuntime().IsDraining(state.map)) return;
	static const uint32_t vnum[7] = { 8012, 8013, 8014, 8024, 8025, 8026, 8027 };

	static const int region_info[3][4] = {
	   	{688900, 247600, 692700, 250000},
	   	{740200, 251000, 744200, 247700},
	   	{791400, 250900, 795900, 250400} };

	int idx = state.mapIndex - 190;
	if ( idx < 0 || idx >= 3 ) return;

	CHARACTER_MANAGER::instance().SpawnMobRange(
		   	vnum[number(0, 6)],
            state.mapIndex,
			region_info[idx][0], region_info[idx][1], region_info[idx][2], region_info[idx][3],
			false, true);
}

void CBattleArena::SpawnLastBoss()
{
    const auto state = State();
    if (!state.map || !ecs::MapWorld::instance().MapRuntime().Valid(state.map) || ecs::MapWorld::instance().MapRuntime().IsDraining(state.map)) return;
	static const uint32_t vnum = 8616;

	static const int position[3][2] = {
		{ 691000, 248900 },
		{ 742300, 249000 },
		{ 793600, 249300 } };

	int idx = state.mapIndex - 190;
	if ( idx < 0 || idx >= 3 ) return;

	CHARACTER_MANAGER::instance().SpawnMobEntity(vnum, state.mapIndex, position[idx][0], position[idx][1], 0);
}

