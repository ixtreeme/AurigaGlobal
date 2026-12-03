#include "stdafx.h"
#include "war_map.h"
#include "../ecs/services/MapInstanceService.hpp"
#include "../ecs/services/MapActivityService.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/AffectSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/QuestSystem.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/components/social_components.hpp"
#include "../ecs/components/dirty_components.hpp"
#include "../ecs/EventDispatcher.hpp"
#include "../ecs/events.hpp"
#include "char_manager.h"
#include "affect.h"
#include "config.h"
#include "desc.h"
#include "desc_manager.h"
#include "guild_manager.h"
#include "buffer_manager.h"
#include "packet.h"
#include <Core/Logging.hpp>
#include <algorithm>
#include <cstdarg>
#include <utility>

namespace {
using Handle = ecs::activity::Handle;
using Payload = ecs::activity::Payload;
using Slot = Handle ecs::WarMapState::*;
enum ActivityKind : uint32_t { BeginActivity = 1, TimeoutActivity = 2, EndActivity = 3, ResetActivity = 4 };
void Mutable() {
    ecs::MapWorld::instance().MapRuntime().RequireOwner();
    ecs::map::queries::RequireMutable();
}
std::vector<entt::entity> Members(entt::entity war) {
    const auto* state = WarMapSystem::Find(war);
    return state ? std::vector<entt::entity>(state->members.begin(), state->members.end()) : std::vector<entt::entity>{};
}
bool StillMember(entt::entity war, entt::entity actor) {
    const auto* state = WarMapSystem::Find(war);
    return state && !state->destroying && g_registry.valid(actor) && state->members.contains(actor);
}
void Cancel(entt::entity war, Slot slot) {
    auto* state = WarMapSystem::Find(war);
    if (!state) return;
    const auto handle = state->*slot;
    state->*slot = {};
    if (handle) ecs::MapWorld::instance().Activities().Cancel(handle);
}
bool Current(entt::entity war, const Payload& payload, Slot slot, Handle activity) {
    const auto* state = WarMapSystem::Find(war);
    return state && !state->destroying && state->instance == payload.map && state->*slot == activity &&
        WarMapSystem::IsValid(war);
}
int64_t Dispatch(Handle handle, const Payload& payload) {
    const auto war = payload.owner;
    if (payload.kind == BeginActivity) {
        if (!Current(war, payload, &ecs::WarMapState::beginEvent, handle)) return 0;
        const auto index = WarMapSystem::GetMapIndex(war);
        WarMapSystem::CheckWarEnd(war);
        if (!Current(war, payload, &ecs::WarMapState::beginEvent, handle)) return 0;
        g_dispatcher.trigger(ecs::EvWarBegin{static_cast<uint32_t>(index)});
        return Current(war, payload, &ecs::WarMapState::beginEvent, handle) ? PASSES_PER_SEC(10) : 0;
    }
    if (payload.kind == EndActivity) {
        if (!Current(war, payload, &ecs::WarMapState::endEvent, handle)) return 0;
        if (payload.values[0] == 0) {
            auto values = payload.values; values[0] = 1;
            ecs::MapWorld::instance().Activities().SetValues(handle, values);
            WarMapSystem::ExitAll(war);
            return Current(war, payload, &ecs::WarMapState::endEvent, handle) ? PASSES_PER_SEC(5) : 0;
        }
        const auto index = WarMapSystem::GetMapIndex(war);
        WarMapSystem::Find(war)->endEvent = {};
        g_dispatcher.trigger(ecs::EvWarEnd{static_cast<uint32_t>(index)});
        if (auto* manager = CWarMapManager::instance_ptr()) manager->DestroyWarMap(war);
        else WarMapSystem::Destroy(war);
        return 0;
    }
    if (payload.kind == TimeoutActivity) {
        if (!Current(war, payload, &ecs::WarMapState::timeoutEvent, handle)) return 0;
        const auto index = WarMapSystem::GetMapIndex(war);
        WarMapSystem::Find(war)->timeoutEvent = {};
        WarMapSystem::Timeout(war);
        if (WarMapSystem::IsValid(war)) g_dispatcher.trigger(ecs::EvWarTimeout{static_cast<uint32_t>(index)});
        return 0;
    }
    if (payload.kind == ResetActivity) {
        if (!Current(war, payload, &ecs::WarMapState::resetFlagEvent, handle)) return 0;
        WarMapSystem::Find(war)->resetFlagEvent = {};
        WarMapSystem::AddFlag(war, 0);
        if (WarMapSystem::IsValid(war)) WarMapSystem::AddFlag(war, 1);
    }
    return 0;
}
void Schedule(entt::entity war, Slot slot, uint32_t kind, int64_t delay) {
    const auto* state = WarMapSystem::Find(war);
    if (!state || state->destroying) return;
    Payload payload; payload.map = state->instance; payload.owner = war; payload.kind = kind;
    const auto handle = ecs::MapWorld::instance().Activities().Schedule(payload, ecs::MapActivityDeadline(delay), Dispatch);
    auto* current = WarMapSystem::Find(war);
    if (!current || current->destroying || current->instance != payload.map) {
        ecs::MapWorld::instance().Activities().Cancel(handle); return;
    }
    const auto previous = current->*slot;
    current->*slot = handle;
    if (previous) ecs::MapWorld::instance().Activities().Cancel(previous);
}
bool ClearRelation(entt::entity actor, entt::entity war) {
    if (!g_registry.valid(actor)) return false;
    if (auto* membership = g_registry.try_get<ecs::DungeonMembership>(actor); membership && membership->warMap == war) {
        membership->warMap = entt::null;
        return true;
    }
    return false;
}
void UpdateUserCount(entt::entity war) {
    const auto* state = WarMapSystem::Find(war);
    if (!state || state->destroying) return;
    char observers[30], counts[128];
    snprintf(observers, sizeof(observers), "ObserverCount %d", state->observerCount);
    snprintf(counts, sizeof(counts), "WarUC %u %d %u %d %d", state->teams[0].guildId,
        int(state->teams[0].joiners.size()), state->teams[1].guildId, int(state->teams[1].joiners.size()), state->observerCount);
    for (auto actor : Members(war)) {
        if (!StillMember(war, actor)) continue;
        ecs::ChatSystem::Send(actor, CHAT_TYPE_COMMAND, "%s", observers);
        if (StillMember(war, actor)) ecs::ChatSystem::Send(actor, CHAT_TYPE_COMMAND, "%s", counts);
    }
}
uint32_t GuildOf(entt::entity actor) {
    auto* guild = ecs::SocialSystem::GetGuild(actor);
    return guild ? guild->GetID() : 0;
}
void RemoveFlagActor(entt::entity war, uint8_t side, bool base, bool dead) {
    auto* state = WarMapSystem::Find(war);
    if (!state || side >= 2) return;
    auto& field = base ? state->teams[side].flagBase : state->teams[side].flag;
    const auto actor = std::exchange(field, entt::null);
    ClearRelation(actor, war);
    if (!g_registry.valid(actor)) return;
    if (dead) CombatSystem::Dead(actor, entt::null, true);
    else ecs::PlayerRuntime::DestroyCharacter(actor);
}
}

namespace WarMapSystem {
ecs::WarMapState* Find(entt::entity war) {
    return war != entt::null && g_registry.valid(war) ? g_registry.try_get<ecs::WarMapState>(war) : nullptr;
}
bool IsValid(entt::entity war) {
    const auto* state = Find(war);
    return state && !state->destroying && ecs::MapInstances().Current(state->instance);
}
ecs::map::MapHandle InstanceHandle(entt::entity war) {
    const auto* state = Find(war); return state ? state->instance : ecs::map::MapHandle{};
}
entt::entity Create(ecs::map::PublishedMap instance, const TGuildWarInfo& info,
    const TWarMapInfo& mapInfo, uint32_t firstGuild, uint32_t secondGuild) {
    Mutable();
    if (!ecs::MapInstances().Current(instance.map)) return entt::null;
    const auto war = g_registry.create();
    try {
        ecs::WarMapState state;
        state.instance = instance.map; state.info = mapInfo; state.info.lMapIndex = instance.index;
        state.warInfo = info; state.teams[0].guildId = firstGuild; state.teams[1].guildId = secondGuild;
        state.startTime = get_dword_time();
        g_registry.emplace<ecs::WarMapState>(war, std::move(state));
    } catch (...) {
        if (g_registry.valid(war)) g_registry.destroy(war);
        throw;
    }
    if (IsValid(war)) return war;
    if (g_registry.valid(war)) g_registry.destroy(war);
    return entt::null;
}
void Initialize(entt::entity war) {
    Mutable();
    if (!IsValid(war)) return;
    const auto first = GetGuildID(war, 0), second = GetGuildID(war, 1);
    CGuildManager::instance().TouchGuild(first);
    if (!IsValid(war)) return;
    CGuildManager::instance().TouchGuild(second);
    if (!IsValid(war)) return;
    Schedule(war, &ecs::WarMapState::beginEvent, BeginActivity, PASSES_PER_SEC(60));
    if (GetType(war) == WAR_MAP_TYPE_FLAG) {
        AddFlagBase(war, 0); AddFlagBase(war, 1); AddFlag(war, 0); AddFlag(war, 1);
    }
}
void Destroy(entt::entity war) {
    Mutable();
    auto* state = Find(war);
    if (!state || state->destroying) return;
    const auto instance = state->instance;
    const auto members = std::vector<entt::entity>(state->members.begin(), state->members.end());
    const std::array flags{state->teams[0].flag, state->teams[0].flagBase, state->teams[1].flag, state->teams[1].flagBase};
    state->destroying = true; state->ended = true;
    state->members.clear(); state->memberSides.clear();
    ecs::MapWorld::instance().Activities().CancelOwner(war);
    for (auto actor : members) {
        if (!ClearRelation(actor, war)) continue;
        if (g_registry.valid(actor)) if (auto* desc = ecs::PlayerRuntime::GetDesc(actor)) DESC_MANAGER::instance().DestroyDesc(desc);
    }
    for (auto actor : flags) {
        const auto* membership = g_registry.valid(actor) ? g_registry.try_get<ecs::DungeonMembership>(actor) : nullptr;
        if (membership && membership->warMap != entt::null && membership->warMap != war) continue;
        ClearRelation(actor, war);
        if (g_registry.valid(actor)) ecs::PlayerRuntime::DestroyCharacter(actor);
    }
    if (g_registry.valid(war)) g_registry.destroy(war);
    ecs::MapInstances().Retire(instance);
}
entt::entity GetMemberMap(entt::entity actor) {
    if (!g_registry.valid(actor)) return entt::null;
    const auto* membership = g_registry.try_get<ecs::DungeonMembership>(actor);
    return membership && IsValid(membership->warMap) ? membership->warMap : entt::null;
}
void SetMemberMap(entt::entity actor, entt::entity war) {
    if (!g_registry.valid(actor)) return;
    Mutable();
    if (war != entt::null && !IsValid(war)) return;
    const auto* previous = g_registry.try_get<ecs::DungeonMembership>(actor);
    const auto old = previous ? previous->warMap : entt::null;
    if (old == war) return;
    g_registry.get_or_emplace<ecs::DungeonMembership>(actor);
    if (!g_registry.valid(actor) || !g_registry.all_of<ecs::DungeonMembership>(actor)) return;
    if (g_registry.get<ecs::DungeonMembership>(actor).warMap != old) return;
    g_registry.get<ecs::DungeonMembership>(actor).warMap = entt::null;
    if (Find(old)) DecMember(old, actor);
    if (!g_registry.valid(actor)) return;
    const auto* current = g_registry.try_get<ecs::DungeonMembership>(actor);
    if (current && current->warMap != entt::null) return;
    if (war != entt::null && IsValid(war)) {
        g_registry.get_or_emplace<ecs::DungeonMembership>(actor);
        if (!g_registry.valid(actor) || !g_registry.all_of<ecs::DungeonMembership>(actor) || !IsValid(war)) return;
        if (g_registry.get<ecs::DungeonMembership>(actor).warMap != entt::null) return;
        g_registry.get<ecs::DungeonMembership>(actor).warMap = war;
        IncMember(war, actor);
    }
    if (g_registry.valid(actor)) g_registry.emplace_or_replace<ecs::DirtyTag>(actor);
}
bool GetTeamIndex(entt::entity war, uint32_t guild, uint8_t& side) {
    const auto* state = Find(war); if (!state) return false;
    for (uint8_t i = 0; i < 2; ++i) if (state->teams[i].guildId == guild) { side = i; return true; }
    return false;
}
uint32_t GetGuildID(entt::entity war, uint8_t side) {
    const auto* state = Find(war); return state && side < 2 ? state->teams[side].guildId : 0;
}
CGuild* GetGuild(entt::entity war, uint8_t side) {
    const auto guild = GetGuildID(war, side); return guild ? CGuildManager::instance().FindGuild(guild) : nullptr;
}
uint8_t GetType(entt::entity war) { const auto* state = Find(war); return state ? state->info.bType : WAR_MAP_TYPE_NORMAL; }
int32_t GetMapIndex(entt::entity war) { const auto* state = Find(war); return state ? state->info.lMapIndex : 0; }
uint32_t GetGuildOpponent(entt::entity war, entt::entity actor) {
    uint8_t side; return GetTeamIndex(war, GuildOf(actor), side) ? GetGuildID(war, !side) : 0;
}
uint32_t GetWinnerGuild(entt::entity war) {
    const auto* state = Find(war);
    if (!state || state->teams[0].score == state->teams[1].score) return 0;
    return state->teams[state->teams[0].score > state->teams[1].score ? 0 : 1].guildId;
}
void IncMember(entt::entity war, entt::entity actor) {
    Mutable();
    if (!IsValid(war) || !ecs::PlayerRuntime::IsPC(actor)) return;
    auto* state = Find(war);
    if (state->members.contains(actor)) return;
    const auto guild = GuildOf(actor);
    bool participant = ecs::QuestSystem::GetFlag(actor, "war.is_war_member") > 0;
    uint8_t side{};
    if (participant && !GetTeamIndex(war, guild, side)) {
        ecs::QuestSystem::SetFlag(actor, "war.is_war_member", 0); participant = false;
    }
    if (!IsValid(war) || !g_registry.valid(actor)) return;
    const auto* relation = g_registry.try_get<ecs::DungeonMembership>(actor);
    if (!relation || relation->warMap != war) return;
    state = Find(war);
    if (!state->members.insert(actor).second) return;
    state->memberSides[actor] = participant ? side : 2;
    if (participant) {
        ++state->teams[side].memberCount;
        state->teams[side].joiners.insert(ecs::PlayerRuntime::GetPlayerID(actor));
        Cancel(war, &ecs::WarMapState::timeoutEvent);
    } else {
        ++state->observerCount;
        ecs::PlayerRuntime::SetObserverMode(actor, true);
#ifdef TEXTS_IMPROVEMENT
        if (StillMember(war, actor)) ecs::ChatSystem::SendNew(actor, CHAT_TYPE_INFO, 255, "");
        if (StillMember(war, actor)) ecs::ChatSystem::SendNew(actor, CHAT_TYPE_INFO, 448, "");
#endif
    }
    UpdateUserCount(war);
    if (!StillMember(war, actor)) return;
    SendWarPacket(war, ecs::PlayerRuntime::GetDesc(actor));
    if (StillMember(war, actor)) SendScorePacket(war, 0, ecs::PlayerRuntime::GetDesc(actor));
    if (StillMember(war, actor)) SendScorePacket(war, 1, ecs::PlayerRuntime::GetDesc(actor));
}
void DecMember(entt::entity war, entt::entity actor) {
    Mutable();
    auto* state = Find(war); if (!state || !state->members.erase(actor)) return;
    const auto it = state->memberSides.find(actor);
    const auto side = it == state->memberSides.end() ? uint8_t(2) : it->second;
    if (it != state->memberSides.end()) state->memberSides.erase(it);
    if (side < 2) state->teams[side].memberCount = std::max(0, state->teams[side].memberCount - 1);
    else state->observerCount = std::max(0, state->observerCount - 1);
    const bool flags = state->info.bType == WAR_MAP_TYPE_FLAG;
    if (g_registry.valid(actor) && side < 2) {
        if (flags) if (auto* affect = AffectSystem::FindAffect(actor, AFFECT_WAR_FLAG)) {
            const auto carriedGuild = affect->lApplyValue;
            uint8_t carried;
            if (GetTeamIndex(war, carriedGuild, carried)) AddFlag(war, carried, ecs::PlayerRuntime::GetX(actor), ecs::PlayerRuntime::GetY(actor));
            if (g_registry.valid(actor)) AffectSystem::RemoveAffect(actor, AFFECT_WAR_FLAG);
        }
        CheckWarEnd(war);
        if (g_registry.valid(actor)) ecs::QuestSystem::SetFlag(actor, "war.is_war_member", 0);
    } else if (g_registry.valid(actor)) ecs::PlayerRuntime::SetObserverMode(actor, false);
    UpdateUserCount(war);
}
void ExitAll(entt::entity war) {
    Mutable();
    for (auto actor : Members(war)) if (StillMember(war, actor) && ecs::PlayerRuntime::IsPC(actor)) ecs::MovementSystem::ExitToSavedLocation(actor);
}
int GetRewardGold(entt::entity war, uint8_t winner) {
    const auto* state = Find(war); if (!state || winner >= 2) return 0;
    return state->warInfo.iWarPrice + (state->teams[winner].potionPrice * state->warInfo.iWinnerPotionRewardPctToWinner) / 100 +
        (state->teams[!winner].potionPrice * state->warInfo.iLoserPotionRewardPctToWinner) / 100;
}
void Draw(entt::entity war) {
    const auto* state = Find(war); if (!state || state->destroying) return;
    const auto first = state->teams[0].guildId, second = state->teams[1].guildId;
    CGuildManager::instance().RequestWarOver(first, second, 0, 0);
}
void CheckWarEnd(entt::entity war) {
    Mutable();
    const auto* state = Find(war);
    if (!state || state->destroying || state->ended) return;
    if (state->teams[0].memberCount && state->teams[1].memberCount) { CheckScore(war); return; }
    if (state->timedOut || state->timeoutEvent) return;
    Schedule(war, &ecs::WarMapState::timeoutEvent, TimeoutActivity, PASSES_PER_SEC(60));
#ifdef TEXTS_IMPROVEMENT
    if (IsValid(war)) Notice(war, CHAT_TYPE_NOTICE, 701, "");
    if (IsValid(war)) Notice(war, CHAT_TYPE_NOTICE, 702, "");
#endif
}
void Timeout(entt::entity war) {
    Mutable();
    Cancel(war, &ecs::WarMapState::timeoutEvent);
    auto* state = Find(war);
    if (!state || state->destroying || state->timedOut || state->ended) return;
    state->timedOut = true;
    const auto first = state->teams[0].guildId, second = state->teams[1].guildId;
    uint32_t winner{}, loser{}; int reward{};
    const bool early = get_dword_time() - state->startTime < 60000 * 5;
    if (!early) {
        int side = !state->teams[0].memberCount ? 1 : !state->teams[1].memberCount ? 0 : -1;
        winner = side < 0 ? GetWinnerGuild(war) : state->teams[side].guildId;
        if (winner == first) { loser = second; reward = GetRewardGold(war, 0); }
        else if (winner == second) { loser = first; reward = GetRewardGold(war, 1); }
    }
#ifdef TEXTS_IMPROVEMENT
    if (early) Notice(war, CHAT_TYPE_NOTICE, 703, "");
#endif
    if (IsValid(war)) CGuildManager::instance().RequestWarOver(winner ? winner : first, winner ? loser : second, winner, reward);
}
void Packet(entt::entity war, const void* data, int size) {
    for (auto actor : Members(war)) if (StillMember(war, actor)) if (auto* desc = ecs::PlayerRuntime::GetDesc(actor)) desc->Packet(data, size);
}
#ifdef TEXTS_IMPROVEMENT
void Notice(entt::entity war, uint8_t type, uint32_t index, const char* format, ...) {
    char buffer[256]; va_list arguments; va_start(arguments, format);
    vsnprintf(buffer, sizeof(buffer), format, arguments); va_end(arguments);
    for (auto actor : Members(war)) if (StillMember(war, actor)) ecs::ChatSystem::SendNew(actor, type, index, "%s", buffer);
}
#endif
void SendWarPacket(entt::entity war, LPDESC desc) {
    if (!desc || !IsValid(war)) return;
    const auto first = GetGuildID(war, 0), second = GetGuildID(war, 1);
    auto* guild = CGuildManager::instance().FindGuild(first); if (!guild) return;
    TPacketGCGuild header{}; TPacketGCGuildWar payload{};
    header.header = HEADER_GC_GUILD; header.subheader = GUILD_SUBHEADER_GC_WAR; header.size = sizeof(header) + sizeof(payload);
    payload.dwGuildSelf = first; payload.dwGuildOpp = second;
    payload.bType = guild->GetGuildWarType(second); payload.bWarState = guild->GetGuildWarState(second);
    desc->BufferedPacket(&header, sizeof(header)); desc->Packet(&payload, sizeof(payload));
}
void SendScorePacket(entt::entity war, uint8_t side, LPDESC desc) {
    const auto* state = Find(war); if (!state || side >= 2) return;
    const auto first = state->teams[side].guildId, second = state->teams[!side].guildId;
    const int32_t score = state->teams[side].score;
    TPacketGCGuild header{}; header.header = HEADER_GC_GUILD; header.subheader = GUILD_SUBHEADER_GC_WAR_SCORE;
    header.size = sizeof(header) + sizeof(uint32_t) * 2 + sizeof(int32_t);
    TEMP_BUFFER buffer; buffer.write(&header, sizeof(header)); buffer.write(&first, sizeof(first));
    buffer.write(&second, sizeof(second)); buffer.write(&score, sizeof(score));
    if (desc) desc->Packet(buffer.read_peek(), buffer.size()); else Packet(war, buffer.read_peek(), buffer.size());
}
void UpdateScore(entt::entity war, uint32_t firstGuild, int firstScore, uint32_t secondGuild, int secondScore) {
    Mutable();
    for (const auto& [guild, score] : {std::pair{firstGuild, firstScore}, std::pair{secondGuild, secondScore}}) {
        uint8_t side; if (!GetTeamIndex(war, guild, side)) continue;
        auto* state = Find(war); if (!state || state->destroying || state->ended) return;
        if (state->teams[side].score != score) { state->teams[side].score = score; SendScorePacket(war, side); }
    }
    CheckScore(war);
}
bool CheckScore(entt::entity war) {
    Mutable();
    auto* state = Find(war); if (!state || state->destroying) return false;
    if (state->ended || state->scoreRequested) return true;
    if (get_dword_time() - state->startTime < 30000 || state->teams[0].score == state->teams[1].score) return false;
    const int threshold = test_server ? state->warInfo.iEndScore / 10 : state->warInfo.iEndScore;
    const int side = state->teams[0].score >= threshold ? 0 : state->teams[1].score >= threshold ? 1 : -1;
    if (side < 0) return false;
    const auto winner = state->teams[side].guildId, loser = state->teams[!side].guildId;
    const auto reward = GetRewardGold(war, side);
    state->scoreRequested = true;
    CGuildManager::instance().RequestWarOver(winner, loser, winner, reward); return true;
}
bool SetEnded(entt::entity war) {
    Mutable();
    auto* state = Find(war); if (!state || state->destroying || state->ended) return false;
    Schedule(war, &ecs::WarMapState::endEvent, EndActivity, PASSES_PER_SEC(10));
    state = Find(war); if (!state || state->destroying) return false;
    state->ended = true;
    Cancel(war, &ecs::WarMapState::beginEvent); Cancel(war, &ecs::WarMapState::timeoutEvent); Cancel(war, &ecs::WarMapState::resetFlagEvent);
    RemoveFlagActor(war, 0, false, false); RemoveFlagActor(war, 0, true, false);
    RemoveFlagActor(war, 1, false, false); RemoveFlagActor(war, 1, true, false);
    return true;
}
void OnKill(entt::entity war, entt::entity killer, entt::entity victim) {
    Mutable();
    const auto* state = Find(war); if (!state || state->destroying || state->ended) return;
    const auto type = state->info.bType;
    const auto killerGuild = GuildOf(killer), victimGuild = GuildOf(victim);
    uint8_t side;
    if (!GetTeamIndex(war, killerGuild, side) || !GetTeamIndex(war, victimGuild, side)) return;
    if (type == WAR_MAP_TYPE_NORMAL) SendGuildWarScore(killerGuild, victimGuild, 1, ecs::PointSystem::GetLevel(victim));
    else if (type == WAR_MAP_TYPE_FLAG && g_registry.valid(victim)) {
        if (auto* affect = AffectSystem::FindAffect(victim, AFFECT_WAR_FLAG)) {
            const auto guild = affect->lApplyValue;
            if (GetTeamIndex(war, guild, side)) AddFlag(war, side, ecs::PlayerRuntime::GetX(victim), ecs::PlayerRuntime::GetY(victim));
            if (g_registry.valid(victim)) AffectSystem::RemoveAffect(victim, AFFECT_WAR_FLAG);
        }
    }
}
void AddFlagBase(entt::entity war, uint8_t side, uint32_t x, uint32_t y) {
    Mutable();
    const auto* state = Find(war); if (!state || state->destroying || state->ended || side >= 2 || state->teams[side].flagBase != entt::null) return;
    const auto instance = state->instance; const auto index = state->info.lMapIndex; const auto guild = state->teams[side].guildId;
    if (!x) { x = state->info.posStart[side].x; y = state->info.posStart[side].y; }
    const auto actor = CHARACTER_MANAGER::instance().SpawnMobEntity(warmap::WAR_FLAG_BASE_VNUM, index, x, y, 0);
    auto* current = Find(war);
    if (!current || current->destroying || current->ended || current->instance != instance || current->teams[side].flagBase != entt::null) {
        if (g_registry.valid(actor)) ecs::PlayerRuntime::DestroyCharacter(actor); return;
    }
    if (!g_registry.valid(actor)) return;
    current->teams[side].flagBase = actor;
    ecs::PointSystem::Set(actor, POINT_STAT, guild);
    if (g_registry.valid(actor) && IsValid(war)) ecs::SocialSystem::SetWarMap(actor, war);
}
void AddFlag(entt::entity war, uint8_t side, uint32_t x, uint32_t y) {
    Mutable();
    const auto* state = Find(war); if (!state || state->destroying || state->ended || side >= 2 || state->teams[side].flag != entt::null) return;
    const auto instance = state->instance; const auto index = state->info.lMapIndex; const auto guild = state->teams[side].guildId;
    if (!x) { x = state->info.posStart[side].x; y = state->info.posStart[side].y; }
    const auto actor = CHARACTER_MANAGER::instance().SpawnMobEntity(side ? warmap::WAR_FLAG_VNUM1 : warmap::WAR_FLAG_VNUM0, index, x, y, 0);
    auto* current = Find(war);
    if (!current || current->destroying || current->ended || current->instance != instance || current->teams[side].flag != entt::null) {
        if (g_registry.valid(actor)) ecs::PlayerRuntime::DestroyCharacter(actor); return;
    }
    if (!g_registry.valid(actor)) return;
    current->teams[side].flag = actor;
    ecs::PointSystem::Set(actor, POINT_STAT, guild);
    if (g_registry.valid(actor) && IsValid(war)) ecs::SocialSystem::SetWarMap(actor, war);
}
void RemoveFlag(entt::entity war, uint8_t side) { Mutable(); RemoveFlagActor(war, side, false, true); }
bool IsFlagOnBase(entt::entity war, uint8_t side) {
    const auto* state = Find(war); if (!state || side >= 2) return false;
    const auto actor = state->teams[side].flag; const auto position = state->info.posStart[side];
    return g_registry.valid(actor) && ecs::PlayerRuntime::GetX(actor) == position.x && ecs::PlayerRuntime::GetY(actor) == position.y;
}
void ResetFlag(entt::entity war) {
    Mutable();
    const auto* state = Find(war);
    if (!state || state->destroying || state->ended || state->info.bType != WAR_MAP_TYPE_FLAG || state->resetFlagEvent) return;
    Schedule(war, &ecs::WarMapState::resetFlagEvent, ResetActivity, PASSES_PER_SEC(10));
    for (auto actor : Members(war)) if (StillMember(war, actor) && AffectSystem::FindAffect(actor, AFFECT_WAR_FLAG)) AffectSystem::RemoveAffect(actor, AFFECT_WAR_FLAG);
    RemoveFlag(war, 0); RemoveFlag(war, 1);
}
}

CWarMapManager::CWarMapManager() {
    memberDestroyed_ = g_registry.on_destroy<ecs::DungeonMembership>().connect<&CWarMapManager::MemberDestroyed>(*this);
}
void CWarMapManager::MemberDestroyed(entt::registry& actors, entt::entity actor) {
    const auto war = actors.get<ecs::DungeonMembership>(actor).warMap;
    auto* state = WarMapSystem::Find(war);
    if (!state || !state->members.contains(actor)) return;
    Mutable();
    state->members.erase(actor);
    const auto found = state->memberSides.find(actor);
    const auto side = found == state->memberSides.end() ? uint8_t(2) : found->second;
    if (found != state->memberSides.end()) state->memberSides.erase(found);
    if (side < 2) state->teams[side].memberCount = std::max(0, state->teams[side].memberCount - 1);
    else state->observerCount = std::max(0, state->observerCount - 1);
    // Actor pools may already be gone during registry.destroy. Only the
    // captured controller side is needed; no actor gameplay getters run here.
    if (!state->destroying && WarMapSystem::IsValid(war)) {
        WarMapSystem::CheckWarEnd(war);
        UpdateUserCount(war);
    }
}
CWarMapManager::~CWarMapManager() {
    if (!ecs::MapWorld::instance_ptr()) return;
    std::vector<entt::entity> snapshot;
    for (const auto& [index, war] : maps_) snapshot.push_back(war);
    for (auto war : snapshot) DestroyWarMap(war);
}
bool CWarMapManager::LoadWarMapInfo(const char*) {
    TWarMapInfo normal{}; normal.bType = WAR_MAP_TYPE_NORMAL; normal.lMapIndex = 110;
    normal.posStart[0] = {48 * 733, 52 * 430, 0}; normal.posStart[1] = {183 * 288, 206 * 25, 0}; normal.posStart[2] = {141 * 100 + 32000, 117 * 100, 0};
    TWarMapInfo flag{}; flag.bType = WAR_MAP_TYPE_FLAG; flag.lMapIndex = 111;
    flag.posStart[0] = {68 * 100 + 57600, 69 * 100, 0}; flag.posStart[1] = {171 * 100 + 57600, 182 * 100, 0}; flag.posStart[2] = {122 * 100 + 57600, 131 * 100, 0};
    definitions_.insert_or_assign(normal.lMapIndex, normal); definitions_.insert_or_assign(flag.lMapIndex, flag); return true;
}
const TWarMapInfo* CWarMapManager::GetWarMapInfo(int32_t index) {
    if (index >= 10000) index /= 10000;
    const auto it = definitions_.find(index); return it == definitions_.end() ? nullptr : &it->second;
}
bool CWarMapManager::IsWarMap(int32_t index) { return GetWarMapInfo(index) != nullptr; }
bool CWarMapManager::GetStartPosition(int32_t index, uint8_t side, PIXEL_POSITION& position) {
    const auto* info = GetWarMapInfo(index); if (!info || side >= 3) return false;
    position = info->posStart[side]; return true;
}
int32_t CWarMapManager::CreateWarMap(const TGuildWarInfo& info, uint32_t firstGuild, uint32_t secondGuild) {
    Mutable();
    const auto* borrowed = GetWarMapInfo(info.lMapIndex); if (!borrowed) return 0;
    const auto definition = *borrowed;
    const auto instance = ecs::MapInstances().Create(ecs::MapWorld::instance().MapRuntime().Find(info.lMapIndex));
    if (!instance) return 0;
    entt::entity war = entt::null;
    try {
        war = WarMapSystem::Create(instance, info, definition, firstGuild, secondGuild);
        if (war == entt::null) { ecs::MapInstances().Retire(instance.map); return 0; }
        maps_.insert_or_assign(instance.index, war);
        WarMapSystem::Initialize(war);
        if (WarMapSystem::IsValid(war)) return instance.index;
        DestroyWarMap(war);
        return 0;
    } catch (...) {
        if (war != entt::null) DestroyWarMap(war); else ecs::MapInstances().Retire(instance.map);
        throw;
    }
}
void CWarMapManager::DestroyWarMap(entt::entity war) {
    Mutable();
    const auto index = WarMapSystem::GetMapIndex(war);
    if (const auto it = maps_.find(index); it != maps_.end() && it->second == war) maps_.erase(it);
    WarMapSystem::Destroy(war);
}
void CWarMapManager::OnMapDrained(ecs::map::MapHandle instance) {
    Mutable();
    std::vector<entt::entity> snapshot;
    for (const auto& [index, war] : maps_) {
        const auto* state = WarMapSystem::Find(war);
        if (state && !state->destroying && state->instance == instance) snapshot.push_back(war);
    }
    for (auto war : snapshot) {
        const auto* state = WarMapSystem::Find(war);
        if (state && !state->destroying && state->instance == instance) DestroyWarMap(war);
    }
}
entt::entity CWarMapManager::Find(int32_t index) {
    const auto it = maps_.find(index);
    return it != maps_.end() && WarMapSystem::IsValid(it->second) ? it->second : entt::null;
}
int CWarMapManager::CountWarMap() {
    return int(std::count_if(maps_.begin(), maps_.end(), [](const auto& pair) { return WarMapSystem::IsValid(pair.second); }));
}
void CWarMapManager::OnShutdown() { for_each([](entt::entity war) { WarMapSystem::Draw(war); }); }
