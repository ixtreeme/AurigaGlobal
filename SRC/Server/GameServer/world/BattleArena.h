#pragma once
#include "../ecs/map/MapActivityHandle.hpp"
#include "../ecs/map/MapHandles.hpp"
#include <entt/entt.hpp>


const static int nBATTLE_ARENA_MAP[] = { 0, 190, 191, 192 };
const static std::string strRegen[] =
{
	"",
	"/metin2_map_battlearena01/regen00.json",
	"/metin2_map_battlearena02/regen00.json",
	"/metin2_map_battlearena03/regen00.json",
};

enum BATTLEARENA_STATUS
{
	STATUS_CLOSE = 0,
	STATUS_BATTLE,
	STATUS_END,
};

namespace ecs {
struct BattleArenaState {
    static constexpr bool in_place_delete = true;
    activity::Handle event{};
    map::MapHandle map;
    BATTLEARENA_STATUS status{STATUS_CLOSE};
    int mapIndex{}, empire{};
    bool forceEnd{};
};
}
class CBattleArena : public singleton<CBattleArena> {
    entt::entity state_{entt::null};
    ecs::BattleArenaState& State();
public:
    CBattleArena() = default;
    ~CBattleArena();
    entt::entity StateEntity() const { return state_; }
    static bool IsBattleArenaMap(int map);
    bool IsRunning();
    void SetStatus(BATTLEARENA_STATUS status);
    bool Start(int empire);
    void ForceEnd();
    void End();
    void SpawnLastBoss();
    void SpawnRandomStone();
};
