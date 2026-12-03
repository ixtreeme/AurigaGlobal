#include "stdafx.h"
#include "arena.h"
#include "../ecs/Registry.hpp"
#include "../ecs/components/social_components.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/services/MapActivityService.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/VisibilitySystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "constants.h"
#include "config.h"
#include "packet.h"
#include "desc.h"
#include "buffer_manager.h"
#include "start_position.h"
#include "questmanager.h"
#include <Core/Logging.hpp>
#include <cstdarg>
#include <utility>

namespace {
using Player = ecs::ArenaState;
using Handle = ecs::activity::Handle;
using Payload = ecs::activity::Payload;
Player* Raw(entt::entity arena) {
    return g_registry.valid(arena) ? g_registry.try_get<Player>(arena) : nullptr;
}
ecs::ArenaMapState* MapState(entt::entity map) {
    return g_registry.valid(map) ? g_registry.try_get<ecs::ArenaMapState>(map) : nullptr;
}
bool Current(entt::entity arena, uint64_t revision) {
    const auto* state = ArenaSystem::Find(arena);
    return state && state->revision == revision && !state->ending;
}
void Cancel(Handle& handle) {
    const auto old = std::exchange(handle, {});
    if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().Cancel(old);
}
bool Member(const Player& state, uint32_t pid) { return pid && (pid == state.pidA || pid == state.pidB); }
std::vector<entt::entity> Arenas(entt::entity map) {
    const auto* state = MapState(map); return state ? state->arenas : std::vector<entt::entity>{};
}
void Notice(entt::entity arena, uint64_t revision, entt::entity first, entt::entity second, uint32_t text, uint32_t observerText = 0) {
#ifdef TEXTS_IMPROVEMENT
    if (Current(arena, revision) && ecs::PlayerRuntime::IsPC(first)) ecs::ChatSystem::SendNew(first, CHAT_TYPE_INFO, text, "");
    if (Current(arena, revision) && ecs::PlayerRuntime::IsPC(second)) ecs::ChatSystem::SendNew(second, CHAT_TYPE_INFO, text, "");
    if (Current(arena, revision)) ArenaSystem::SendChatPacketToObserver(arena, CHAT_TYPE_INFO, observerText ? observerText : text, "");
#endif
}
void DuelPacket(entt::entity player, entt::entity opponent) {
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    auto* desc = ecs::PlayerRuntime::GetDesc(player); if (!desc) return;
    TPacketGCDuelStart packet{}; packet.header = HEADER_GC_DUEL_START;
    packet.wSize = sizeof(packet) + (ecs::PlayerRuntime::IsPC(opponent) ? sizeof(uint32_t) : 0);
    TEMP_BUFFER buffer; buffer.write(&packet, sizeof(packet));
    if (ecs::PlayerRuntime::IsPC(opponent)) {
        const auto vid = ecs::PlayerRuntime::GetPacketVID(opponent); buffer.write(&vid, sizeof(vid));
    }
    desc->Packet(buffer.read_peek(), buffer.size());
}
void Heal(entt::entity player) {
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    ecs::PointSystem::Change(player, POINT_HP, ecs::PointSystem::GetMaxHP(player) - ecs::PointSystem::Get(player, POINT_HP));
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    ecs::PointSystem::Change(player, POINT_SP, ecs::PointSystem::GetMaxSP(player) - ecs::PointSystem::Get(player, POINT_SP));
}
void Restore(entt::entity player) {
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    ecs::PlayerRuntime::StartRecoveryEvent(player);
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    ecs::PlayerRuntime::SetPosition(player, POS_STANDING);
    Heal(player);
}
void Return(entt::entity player, bool observer) {
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    const auto empire = ecs::PlayerRuntime::GetEmpire(player);
    ecs::PlayerRuntime::SetArena(player, entt::null);
    if (!ecs::PlayerRuntime::IsPC(player)) return;
    ecs::PlayerRuntime::SetArenaObserverMode(player, false);
    if (!observer) {
        CombatSystem::SetPKMode(player, PK_MODE_PEACE);
        Restore(player);
    }
    if (ecs::PlayerRuntime::IsPC(player))
        ecs::MovementSystem::WarpSet(player, ARENA_RETURN_POINT_X(empire), ARENA_RETURN_POINT_Y(empire));
}
int64_t Ready(Handle token, const Payload& payload) {
    const auto arena = payload.owner;
    const auto* state = ArenaSystem::Find(arena);
    if (!state || state->step != token || state->ending) return 0;
    const auto revision = state->revision;
    const auto a = ArenaSystem::GetPlayerA(arena), b = ArenaSystem::GetPlayerB(arena);
    if (!ecs::PlayerRuntime::IsPC(a) || !ecs::PlayerRuntime::IsPC(b)) {
        Notice(arena, revision, a, b, 299, 706); ArenaSystem::EndDuel(arena); return 0;
    }
    const auto phase = payload.values[0];
    if (phase == 2) { ArenaSystem::EndDuel(arena); return 0; }
    if (phase == 0) {
        ecs::PlayerRuntime::SetArena(a, arena);
        if (!Current(arena, revision)) return 0;
        ecs::PlayerRuntime::SetArena(b, arena);
        const int count = static_cast<int>(quest::CQuestManager::instance().GetEventFlag("arena_potion_limit_count"));
        for (auto player : {a, b}) {
            if (!Current(arena, revision) || !ecs::PlayerRuntime::IsPC(player)) return 0;
            if (count <= 10000) ecs::PlayerRuntime::SetPotionLimit(player, count);
#ifdef TEXTS_IMPROVEMENT
            if (ecs::PlayerRuntime::IsPC(player)) ecs::ChatSystem::SendNew(player, CHAT_TYPE_INFO, count > 10000 ? 348 : 349, count > 10000 ? "" : "%d", count);
#endif
        }
        Notice(arena, revision, a, b, 222);
        if (!Current(arena, revision)) return 0;
        auto values = payload.values; values[0] = 1;
        ecs::MapWorld::instance().Activities().SetValues(token, values);
        return PASSES_PER_SEC(10);
    }
    if (phase == 3) {
        const auto aPoint = state->startA, bPoint = state->startB;
        for (const auto& pair : {std::pair{a, aPoint}, std::pair{b, bPoint}}) {
            if (!Current(arena, revision) || !ecs::PlayerRuntime::IsPC(pair.first)) return 0;
            ecs::MovementSystem::Show(pair.first, ecs::PlayerRuntime::GetMapIndex(pair.first), pair.second.x * 100, pair.second.y * 100);
            if (!Current(arena, revision) || !ecs::PlayerRuntime::IsPC(pair.first)) return 0;
            if (auto* desc = ecs::PlayerRuntime::GetDesc(pair.first)) desc->SetPhase(PHASE_GAME);
            Restore(pair.first);
            if (!Current(arena, revision)) return 0;
            if (ecs::PlayerRuntime::IsPC(pair.first)) ecs::VisibilitySystem::Reencode(pair.first);
        }
    } else if (phase != 1) { ArenaSystem::EndDuel(arena); return 0; }
    Notice(arena, revision, a, b, 301);
    if (!Current(arena, revision)) return 0;
    DuelPacket(a, b);
    if (!Current(arena, revision)) return 0;
    DuelPacket(b, a);
    if (auto* current = Raw(arena); current && current->step == token) current->step = {};
    return 0;
}
int64_t Timeout(Handle token, const Payload& payload) {
    const auto arena = payload.owner;
    const auto* state = ArenaSystem::Find(arena);
    if (!state || state->timeout != token || state->ending) return 0;
    if (payload.values[0]) { ArenaSystem::EndDuel(arena); return 0; }
    const auto revision = state->revision;
    const auto a = ArenaSystem::GetPlayerA(arena), b = ArenaSystem::GetPlayerB(arena);
    if (!ecs::PlayerRuntime::IsPC(a) || !ecs::PlayerRuntime::IsPC(b)) {
        Notice(arena, revision, a, b, 299, 706); ArenaSystem::EndDuel(arena); return 0;
    }
    Notice(arena, revision, a, b, 224);
    if (!Current(arena, revision)) return 0;
    DuelPacket(a, entt::null);
    if (!Current(arena, revision)) return 0;
    DuelPacket(b, entt::null);
    if (!Current(arena, revision)) return 0;
    auto values = payload.values; values[0] = 1;
    ecs::MapWorld::instance().Activities().SetValues(token, values);
    return PASSES_PER_SEC(10);
}
Handle Schedule(entt::entity arena, int phase, int64_t delay, bool timeout = false) {
    const auto* state = ArenaSystem::Find(arena); if (!state) return {};
    Payload payload; payload.map = state->map; payload.owner = arena; payload.kind = timeout ? 2 : 1; payload.values[0] = phase;
    return ecs::MapWorld::instance().Activities().Schedule(std::move(payload), ecs::MapActivityDeadline(delay), timeout ? Timeout : Ready);
}
}
namespace ArenaSystem {
ecs::ArenaState* Find(entt::entity arena) {
    auto* state = Raw(arena); if (!state) return nullptr;
    if (!MapState(state->arenaMap)) return nullptr;
    if (state->map) {
        auto* world = ecs::MapWorld::instance_ptr();
        if (!world || !world->MapRuntime().Valid(state->map) || world->MapRuntime().IsDraining(state->map)) {
            if (state->pidA || state->pidB || !state->observers.empty() || state->ending) return nullptr;
            Cancel(state->step); Cancel(state->timeout);
            state->map = {}; ++state->revision;
        }
    }
    return state;
}
bool IsLive(entt::entity arena) { return Find(arena) != nullptr; }
entt::entity GetPlayerA(entt::entity arena) {
    const auto* state = Find(arena); return state && state->pidA ? CHARACTER_MANAGER::instance().FindEntityByPID(state->pidA) : entt::null;
}
entt::entity GetPlayerB(entt::entity arena) {
    const auto* state = Find(arena); return state && state->pidB ? CHARACTER_MANAGER::instance().FindEntityByPID(state->pidB) : entt::null;
}
bool StartDuel(entt::entity arena, entt::entity from, entt::entity to, int sets, int minutes) {
    auto* state = Find(arena);
    if (!state || state->ending || state->pidA || state->pidB || from == to ||
        !ecs::PlayerRuntime::IsPC(from) || !ecs::PlayerRuntime::IsPC(to) || sets < 1 || minutes < 1) return false;
    const auto map = ecs::MapWorld::instance().MapRuntime().Find(state->mapIndex);
    if (!map || ecs::MapWorld::instance().MapRuntime().IsDraining(map)) return false;
    state->map = map; state->pidA = ecs::PlayerRuntime::GetPlayerID(from); state->pidB = ecs::PlayerRuntime::GetPlayerID(to);
    state->setCount = static_cast<uint32_t>(sets); state->scoreA = state->scoreB = 0;
    const auto revision = ++state->revision; const auto first = state->startA, second = state->startB;
    Cancel(state->step); Cancel(state->timeout);
    ecs::MovementSystem::WarpSet(from, first.x * 100, first.y * 100);
    if (!Current(arena, revision)) return false;
    ecs::MovementSystem::WarpSet(to, second.x * 100, second.y * 100);
    if (!Current(arena, revision)) return false;
    state = Find(arena); state->step = Schedule(arena, 0, PASSES_PER_SEC(10));
    state->timeout = Schedule(arena, 0, int64_t(minutes) * 60 * std::max(1, passes_per_sec), true);
    if (!state->step || !state->timeout) { EndDuel(arena); return false; }
    Heal(from); if (!Current(arena, revision)) return false; Heal(to);
    return Current(arena, revision);
}
void EndDuel(entt::entity arena) {
    auto* state = Raw(arena); if (!state || state->ending) return;
    const auto snapshot = *state;
    state->ending = true; const auto endingRevision=++state->revision;
    Cancel(state->step); Cancel(state->timeout);
    state->pidA = state->pidB = state->setCount = state->scoreA = state->scoreB = 0;
    state->observers.clear();
    const auto* world = ecs::MapWorld::instance_ptr();
    const auto mapCurrent = [&] {
        const auto* current=Raw(arena);
        return current&&current->ending&&current->revision==endingRevision&&world&&
            world->MapRuntime().Valid(snapshot.map)&&!world->MapRuntime().IsDraining(snapshot.map);
    };
    if (mapCurrent()) {
        const auto a = snapshot.pidA ? CHARACTER_MANAGER::instance().FindEntityByPID(snapshot.pidA) : entt::null;
        const auto b = snapshot.pidB ? CHARACTER_MANAGER::instance().FindEntityByPID(snapshot.pidB) : entt::null;
        Return(a, false); if(mapCurrent())Return(b, false);
        for (const auto& [pid, registered] : snapshot.observers) {
            if(!mapCurrent())break;
            // A registered observer is a full entity generation. Pending warps may
            // resolve their PID, but must have the matching controller relation.
            const auto observer = registered == entt::null ? ecs::PlayerRuntime::FindByPlayerID(pid) : registered;
            if (ecs::PlayerRuntime::IsPC(observer) && ecs::PlayerRuntime::GetArena(observer) == arena) Return(observer, true);
        }
    }
    {
        // Retirement owns ejection. Never look up old PIDs or warp players from
        // a replacement map, and detach relations before this arena can rebind.
        std::vector<entt::entity> detached;
        for (auto [actor, membership] : g_registry.view<ecs::ArenaMembership>().each()) {
            if (membership.arena == arena) { membership.arena = entt::null; detached.push_back(actor); }
        }
        for (const auto actor : detached)
            if (ecs::PlayerRuntime::IsPC(actor)) ecs::PlayerRuntime::SetArenaObserverMode(actor, false);
    }
    if (auto* current = Raw(arena);current&&current->revision==endingRevision) current->ending = false;
}
bool CanAttack(entt::entity arena, uint32_t first, uint32_t second) {
    const auto* state = Find(arena); return state && first && second && first != second &&
        ((state->pidA == first && state->pidB == second) || (state->pidA == second && state->pidB == first));
}
bool OnDead(entt::entity arena, uint32_t killer, uint32_t victim) {
    auto* state = Find(arena);
    if (!state || state->ending || state->resolvingRound || !CanAttack(arena, killer, victim)) return false;
    state->resolvingRound = true;
    struct Guard { entt::entity arena; ~Guard() { if (auto* s = Raw(arena)) s->resolvingRound = false; } } guard{arena};
    const auto revision = state->revision;
    const auto a = GetPlayerA(arena), b = GetPlayerB(arena);
    bool restart = false;
    if (ecs::PlayerRuntime::IsPC(a) && ecs::PlayerRuntime::IsPC(b)) {
        auto& score = state->pidA == killer ? state->scoreA : state->scoreB;
        restart = ++score < state->setCount;
        const auto winner = state->pidA == killer ? a : b;
#ifdef TEXTS_IMPROVEMENT
        const auto name = std::string(ecs::PlayerRuntime::GetName(winner));
        const auto text = restart ? 110 : 109;
        if (Current(arena, revision)) ecs::ChatSystem::SendNew(a, CHAT_TYPE_INFO, text, "%s", name.c_str());
        if (Current(arena, revision) && ecs::PlayerRuntime::IsPC(b)) ecs::ChatSystem::SendNew(b, CHAT_TYPE_INFO, text, "%s", name.c_str());
        if (Current(arena, revision)) SendChatPacketToObserver(arena, CHAT_TYPE_NOTICE, text, "%s", name.c_str());
        if (restart && Current(arena, revision) && ecs::PlayerRuntime::IsPC(a) && ecs::PlayerRuntime::IsPC(b)) {
            const auto nameA = std::string(ecs::PlayerRuntime::GetName(a)), nameB = std::string(ecs::PlayerRuntime::GetName(b));
            const auto pidA = state->pidA, pidB = state->pidB;
            ecs::ChatSystem::SendNew(a, CHAT_TYPE_INFO, 709, "%s#%d#%s#%d", nameA.c_str(), pidA, nameB.c_str(), pidB);
            if (Current(arena, revision) && ecs::PlayerRuntime::IsPC(b)) ecs::ChatSystem::SendNew(b, CHAT_TYPE_INFO, 709, "%s#%d#%s#%d", nameA.c_str(), pidA, nameB.c_str(), pidB);
            if (Current(arena, revision)) SendChatPacketToObserver(arena, CHAT_TYPE_NOTICE, 709, "%s#%d#%s#%d", nameA.c_str(), pidA, nameB.c_str(), pidB);
        }
#endif
        if (!Current(arena, revision)) return true;
        const auto potion = static_cast<int>(quest::CQuestManager::instance().GetEventFlag("arena_potion_limit_count"));
        if (ecs::PlayerRuntime::IsPC(a)) ecs::PlayerRuntime::SetPotionLimit(a, potion);
        if (Current(arena, revision) && ecs::PlayerRuntime::IsPC(b)) ecs::PlayerRuntime::SetPotionLimit(b, potion);
    } else {
#ifdef TEXTS_IMPROVEMENT
        if (Current(arena, revision)) SendChatPacketToObserver(arena, CHAT_TYPE_NOTICE,
            !ecs::PlayerRuntime::IsPC(a) && !ecs::PlayerRuntime::IsPC(b) ? 707 : 708, "");
#endif
    }
    Notice(arena, revision, a, b, restart ? 221 : 223);
    if (!Current(arena, revision)) return true;
    state = Find(arena); Cancel(state->step); state->step = Schedule(arena, restart ? 3 : 2, PASSES_PER_SEC(10));
    return true;
}
void RemoveObserver(entt::entity arena, uint32_t pid) { if (auto* state = Find(arena)) state->observers.erase(pid); }
void OnDisconnect(entt::entity arena, uint32_t pid) {
    const auto* state = Find(arena); if (!state) return;
    if (Member(*state, pid)) {
#ifdef TEXTS_IMPROVEMENT
        const auto other = state->pidA == pid ? GetPlayerB(arena) : GetPlayerA(arena);
        if (ecs::PlayerRuntime::IsPC(other)) ecs::ChatSystem::SendNew(other, CHAT_TYPE_INFO, 232, "");
#endif
        EndDuel(arena);
    } else RemoveObserver(arena, pid);
}
void SendPacketToObserver(entt::entity arena, const void* data, int size) {
    const auto* state = Find(arena); if (!state) return;
    const auto revision = state->revision; const auto observers = state->observers;
    for (const auto& [pid, observer] : observers) {
        if (!Current(arena, revision)) break;
        const auto* current = Find(arena);
        const auto found = current->observers.find(pid);
        if (found == current->observers.end() || found->second != observer || !ecs::PlayerRuntime::IsPC(observer)) continue;
        if (auto* desc = ecs::PlayerRuntime::GetDesc(observer)) desc->Packet(data, size);
    }
}
#ifdef TEXTS_IMPROVEMENT
void SendChatPacketToObserver(entt::entity arena, uint8_t type, uint32_t text, const char* format, ...) {
    char buffer[256]; va_list args; va_start(args, format); vsnprintf(buffer, sizeof(buffer), format, args); va_end(args);
    const auto* state = Find(arena); if (!state) return;
    const auto revision = state->revision; const auto observers = state->observers;
    for (const auto& [pid, observer] : observers) {
        if (!Current(arena, revision)) break;
        const auto* current = Find(arena); const auto found = current->observers.find(pid);
        if (found != current->observers.end() && found->second == observer && ecs::PlayerRuntime::IsPC(observer) && ecs::PlayerRuntime::GetDesc(observer))
            ecs::ChatSystem::SendNew(observer, type, text, "%s", buffer);
    }
}
#endif
}

bool CArenaManager::Initialize() { return true; }
bool CArenaManager::AddArena(uint32_t index, uint16_t ax, uint16_t ay, uint16_t bx, uint16_t by) {
    auto found = maps_.find(index);
    entt::entity map = found == maps_.end() ? entt::null : found->second;
    if (!MapState(map)) {
        map = g_registry.create(); g_registry.emplace<ecs::ArenaMapState>(map, index); maps_[index] = map;
    }
    for (auto arena : Arenas(map)) if (const auto* state = Raw(arena); state &&
        state->startA.x == ax && state->startA.y == ay && state->startB.x == bx && state->startB.y == by) return false;
    const auto arena = g_registry.create(); auto& state = g_registry.emplace<ecs::ArenaState>(arena);
    state.arenaMap = map; state.mapIndex = index;
    state.startA = {ax, ay, 0}; state.startB = {bx, by, 0}; state.observer = {(ax + bx) / 2, (ay + by) / 2, 0};
    MapState(map)->arenas.push_back(arena); return true;
}
void CArenaManager::Destroy() {
    const auto maps = std::exchange(maps_, {});
    for (const auto& [index, map] : maps) {
        for (auto arena : Arenas(map)) {
            ArenaSystem::EndDuel(arena);
            if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().CancelOwner(arena);
            if (g_registry.valid(arena)) g_registry.destroy(arena);
        }
        if (g_registry.valid(map)) g_registry.destroy(map);
    }
}
bool CArenaManager::IsLiveArena(entt::entity arena) {
    const auto* state = ArenaSystem::Find(arena); if (!state) return false;
    const auto found = maps_.find(state->mapIndex); return found != maps_.end() && found->second == state->arenaMap;
}
bool CArenaManager::StartDuel(entt::entity from, entt::entity to, int sets, int minutes) {
    const auto maps = maps_;
    for (const auto& [index, map] : maps) for (auto arena : Arenas(map)) {
        const auto* state = ArenaSystem::Find(arena);
        if (state && !state->pidA && !state->pidB && !state->ending && ArenaSystem::StartDuel(arena, from, to, sets, minutes)) return true;
    }
    return false;
}
void CArenaManager::EndAllDuel() {
    const auto maps = maps_; for (const auto& [index, map] : maps) for (auto arena : Arenas(map)) ArenaSystem::EndDuel(arena);
}
bool CArenaManager::EndDuel(uint32_t pid) {
    const auto maps = maps_;
    for (const auto& [index, map] : maps) for (auto arena : Arenas(map)) if (const auto* state = ArenaSystem::Find(arena); state && Member(*state, pid)) {
        ArenaSystem::EndDuel(arena); return true;
    }
    return false;
}
void CArenaManager::SendArenaMapListTo(entt::entity character) {
    const auto maps = maps_; for (const auto& [index, map] : maps) for (auto arena : Arenas(map)) {
        const auto* state = ArenaSystem::Find(arena); if (!state || !ecs::PlayerRuntime::IsPC(character)) continue;
        const auto snapshot = *state;
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "ArenaMapInfo Map: %d stA(%d, %d) stB(%d, %d)", index, snapshot.startA.x, snapshot.startA.y, snapshot.startB.x, snapshot.startB.y);
    }
}
void CArenaManager::GetDuelList(lua_State* lua) {
    lua_newtable(lua); int row = 1; const auto maps = maps_;
    for (const auto& [index, map] : maps) for (auto arena : Arenas(map)) {
        const auto* state = ArenaSystem::Find(arena); if (!state || !state->pidA || !state->pidB) continue;
        const auto observer = state->observer;
        const auto a = ArenaSystem::GetPlayerA(arena), b = ArenaSystem::GetPlayerB(arena);
        if (!ecs::PlayerRuntime::IsPC(a) || !ecs::PlayerRuntime::IsPC(b)) continue;
        const auto nameA = std::string(ecs::PlayerRuntime::GetName(a)), nameB = std::string(ecs::PlayerRuntime::GetName(b));
        lua_newtable(lua); lua_pushstring(lua, nameA.c_str()); lua_rawseti(lua, -2, 1);
        lua_pushstring(lua, nameB.c_str()); lua_rawseti(lua, -2, 2);
        lua_pushnumber(lua, index); lua_rawseti(lua, -2, 3);
        lua_pushnumber(lua, observer.x); lua_rawseti(lua, -2, 4);
        lua_pushnumber(lua, observer.y); lua_rawseti(lua, -2, 5); lua_rawseti(lua, -2, row++);
    }
}
bool CArenaManager::CanAttack(entt::entity attacker, entt::entity victim) {
    if (!ecs::PlayerRuntime::IsPC(attacker) || !ecs::PlayerRuntime::IsPC(victim) || attacker == victim) return false;
    const auto map = ecs::PlayerRuntime::GetMapIndex(attacker);
    if (map != ecs::PlayerRuntime::GetMapIndex(victim)) return false;
    const auto found = maps_.find(map); if (found == maps_.end()) return false;
    for (auto arena : Arenas(found->second)) if (ArenaSystem::CanAttack(arena, ecs::PlayerRuntime::GetPlayerID(attacker), ecs::PlayerRuntime::GetPlayerID(victim))) return true;
    return false;
}
bool CArenaManager::OnDead(entt::entity killer, entt::entity victim) {
    if (!ecs::PlayerRuntime::IsPC(killer) || !ecs::PlayerRuntime::IsPC(victim)) return false;
    const auto map = ecs::PlayerRuntime::GetMapIndex(killer);
    if (map != ecs::PlayerRuntime::GetMapIndex(victim)) return false;
    const auto found = maps_.find(map); if (found == maps_.end()) return false;
    for (auto arena : Arenas(found->second)) if (ArenaSystem::OnDead(arena, ecs::PlayerRuntime::GetPlayerID(killer), ecs::PlayerRuntime::GetPlayerID(victim))) return true;
    return false;
}
bool CArenaManager::IsArenaMap(uint32_t map) { const auto it = maps_.find(map); return it != maps_.end() && MapState(it->second); }
MEMBER_IDENTITY CArenaManager::IsMember(uint32_t map, uint32_t pid) {
    const auto found = maps_.find(map); if (found == maps_.end() || !pid) return MEMBER_NO;
    for (auto arena : Arenas(found->second)) if (const auto* state = ArenaSystem::Find(arena)) {
        if (state->observers.contains(pid)) return MEMBER_OBSERVER;
        if (Member(*state, pid)) return MEMBER_DUELIST;
    }
    return MEMBER_NO;
}
bool CArenaManager::AddObserver(entt::entity character, uint32_t map, uint16_t x, uint16_t y) {
    if (!ecs::PlayerRuntime::IsPC(character)) return false;
    const auto found = maps_.find(map); if (found == maps_.end()) return false;
    for (auto arena : Arenas(found->second)) if (auto* state = ArenaSystem::Find(arena); state &&
        state->observer.x == x && state->observer.y == y && !state->ending) {
        const auto pid = ecs::PlayerRuntime::GetPlayerID(character); if (!pid) return false;
        state->observers.emplace(pid, entt::null); ecs::PlayerRuntime::SetArena(character, arena);
        ecs::MovementSystem::SaveExitLocation(character);
        if (ArenaSystem::IsLive(arena) && ecs::PlayerRuntime::IsPC(character)) ecs::MovementSystem::WarpSet(character, x * 100, y * 100);
        return ArenaSystem::IsLive(arena);
    }
    return false;
}
bool CArenaManager::RegisterObserverPtr(entt::entity character, uint32_t map, uint16_t x, uint16_t y) {
    if (!ecs::PlayerRuntime::IsPC(character)) return false;
    const auto found = maps_.find(map); if (found == maps_.end()) return false;
    for (auto arena : Arenas(found->second)) if (auto* state = ArenaSystem::Find(arena); state && state->observer.x == x && state->observer.y == y) {
        const auto pid = ecs::PlayerRuntime::GetPlayerID(character); const auto entry = state->observers.find(pid);
        if (entry == state->observers.end()) return false;
        entry->second = character; ecs::PlayerRuntime::SetArena(character, arena); return true;
    }
    return false;
}
