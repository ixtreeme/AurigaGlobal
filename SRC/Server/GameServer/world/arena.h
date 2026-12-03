#pragma once
#include "lua_incl.h"
#include "char_manager.h"
#include "../ecs/map/MapActivityHandle.hpp"
#include "../ecs/map/MapHandles.hpp"
#include <entt/entt.hpp>
#include <map>
#include <vector>

enum MEMBER_IDENTITY { MEMBER_NO, MEMBER_DUELIST, MEMBER_OBSERVER, MEMBER_MAX };
namespace ecs {
struct ArenaState {
    static constexpr bool in_place_delete = true;
    entt::entity arenaMap{entt::null};
    map::MapHandle map;
    uint32_t mapIndex{}, pidA{}, pidB{}, setCount{}, scoreA{}, scoreB{};
    PIXEL_POSITION startA{}, startB{}, observer{};
    std::map<uint32_t, entt::entity> observers;
    activity::Handle step{}, timeout{};
    uint64_t revision{};
    bool ending{}, resolvingRound{};
};
struct ArenaMapState {
    static constexpr bool in_place_delete = true;
    uint32_t mapIndex{};
    std::vector<entt::entity> arenas;
};
}
namespace ArenaSystem {
ecs::ArenaState* Find(entt::entity arena);
bool IsLive(entt::entity arena);
entt::entity GetPlayerA(entt::entity arena);
entt::entity GetPlayerB(entt::entity arena);
void EndDuel(entt::entity arena);
void OnDisconnect(entt::entity arena, uint32_t pid);
void RemoveObserver(entt::entity arena, uint32_t pid);
void SendPacketToObserver(entt::entity arena, const void* data, int size);
#ifdef TEXTS_IMPROVEMENT
void SendChatPacketToObserver(entt::entity arena, uint8_t type, uint32_t text, const char* format, ...);
#endif
bool StartDuel(entt::entity arena, entt::entity from, entt::entity to, int sets, int minutes = 5);
bool CanAttack(entt::entity arena, uint32_t first, uint32_t second);
bool OnDead(entt::entity arena, uint32_t killer, uint32_t victim);
}
// Durable map index -> controller entity directory only. Mutable duel/map state
// belongs exclusively to the game registry and actor links contain generations.
class CArenaManager : public singleton<CArenaManager> {
    std::map<uint32_t, entt::entity> maps_;
public:
    bool Initialize();
    void Destroy();
    bool StartDuel(entt::entity from, entt::entity to, int sets, int minutes = 5);
    bool AddArena(uint32_t map, uint16_t ax, uint16_t ay, uint16_t bx, uint16_t by);
    void SendArenaMapListTo(entt::entity character);
    void EndAllDuel();
    bool EndDuel(uint32_t pid);
    void GetDuelList(lua_State* state);
    bool CanAttack(entt::entity attacker, entt::entity victim);
    bool OnDead(entt::entity killer, entt::entity victim);
    bool AddObserver(entt::entity character, uint32_t map, uint16_t x, uint16_t y);
    bool RegisterObserverPtr(entt::entity character, uint32_t map, uint16_t x, uint16_t y);
    bool IsArenaMap(uint32_t map);
    MEMBER_IDENTITY IsMember(uint32_t map, uint32_t pid);
    bool IsLiveArena(entt::entity arena);
};
