
#include "stdafx.h"
#include "../ecs/SpatialHelpers.hpp"
#include "../item/TypedDungeonEntry.hpp"
#include "../mission_pass/MissionPassEvents.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/systems/QuestSystem.hpp"

#ifdef ENABLE_CPP_DUNGEON_RAZOR93

#include "NightmareDungeonRazor93.h"

#include <unordered_map>
#include <functional>
#include <cstdio>

#include "char_interface.hpp"
#include "char_manager.h"
#include "config.h"
#include "desc.h"
#include "party.h"
#include "../ecs/services/MapWorld.hpp"
#include "dungeon.h"
#include "questmanager.h"
#include "log.h"
#include "../ecs/services/DungeonActivityService.hpp"
#include "../ecs/CharacterAccessors.hpp"

namespace
{
    // ---------- CONFIG (from nightmare_zone_razor93.lua) ----------
    constexpr int32_t kOriginalMap = 373;
    constexpr int32_t kPrivateMin = 3730000;
    constexpr int32_t kPrivateMax = 3740000;

    constexpr uint32_t kEntryNpcVnum = 20088;

    // Requirements
    constexpr int32_t  kMinLevel = 82;
    constexpr int32_t  kMaxLevel = 102;
    constexpr std::string_view kEntryTicketCode = "catalog.6.entry_permit_ecc50f34dded";
    constexpr int32_t  kEntryItemCount = 1;
    constexpr int32_t  kCooldownSeconds = 1200;

    // Rejoin
    constexpr int32_t kRejoinSeconds = 300;
    constexpr int32_t kRejoinX = 211300; // pc.warp(211300, 174100, rejoinIDX)
    constexpr int32_t kRejoinY = 174100;

    // Time limit
    constexpr int32_t kTimeLimitSeconds = 1799;

    // Waves
    constexpr uint32_t kWave1Vnum = 8042;
    constexpr uint32_t kWave2Vnum = 8043;
    constexpr uint32_t kWave3Vnum = 8041;
    constexpr uint32_t kBossVnum = 4203;

    constexpr int32_t kBossX = 568;
    constexpr int32_t kBossY = 247;

    constexpr int32_t kExitNpcX = 563;
    constexpr int32_t kExitNpcY = 247;

    constexpr uint32_t kBonusMobVnum = 2598;

    struct Pos { int32_t x; int32_t y; };
    constexpr Pos kWavePos[6] =
    {
        {604, 276},
        {574, 289},
        {542, 261},
        {550, 228},
        {570, 212},
        {602, 223},
    };

    // Dungeon flags
    constexpr const char* kFlagFloor = "floor";        // lua: floor=2
    constexpr const char* kFlagWasCompleted = "was_completed";
    constexpr const char* kFlagStep2 = "step2";        // 8042 remaining
    constexpr const char* kFlagStep = "step";         // 8043 remaining
    constexpr const char* kFlagStep1 = "step1";        // 8041 remaining

    // PC quest flags (rejoin + cooldown)
    constexpr const char* kQfCooldown = "nightmare_zone_razor93_prepare.cooldown";
    constexpr const char* kQfDisconnect = "nightmare_zone_razor93_prepare.disconnect";
    constexpr const char* kQfIdx = "nightmare_zone_razor93_prepare.idx";
    constexpr const char* kQfCh = "nightmare_zone_razor93_prepare.ch";

    constexpr int32_t kAntiSpamDelay = 1;

    inline bool IsNightmareDungeonMap(int32_t mapIndex)
    {
        return (mapIndex >= kPrivateMin && mapIndex < kPrivateMax);
    }

    inline void ChatToDungeon(entt::entity d, const char* fmt, ...)
    {
        char buffer[512]; va_list ap; va_start(ap, fmt);
        vsnprintf(buffer, sizeof(buffer), fmt, ap); va_end(ap);
        ecs::ForEachDungeonPC(d, [&](entt::entity actor) { ecs::ChatSystem::Send(actor, CHAT_TYPE_INFO, "%s", buffer); });
    }
    constexpr uint32_t kPrepareActivity = 0x1600, kEndActivity = 0x1601;
    int64_t nm_prepare_event(ecs::activity::Handle, const ecs::activity::Payload&);
    int64_t nm_end_event(ecs::activity::Handle, const ecs::activity::Payload&);

    struct CNightmareImpl
    {
        void CancelAll(entt::entity d)
        {
            ecs::CancelDungeonActivity(d, kPrepareActivity);
            ecs::CancelDungeonActivity(d, kEndActivity);
        }

        void ClearDungeon(entt::entity d, bool exitLobby)
        {
            if (!DungeonSystem::IsValid(d)) return;
            const auto map = DungeonSystem::Find(d)->mapHandle;
            CancelAll(d);
            DungeonSystem::KillAll(d);
            if (!ecs::DungeonMapCurrent(d, map)) return;
            DungeonSystem::ClearRegen(d);
            if (exitLobby)
                DungeonSystem::ExitAllLobby(d, 1);
        }

        void SchedulePrepare(entt::entity d, int32_t delaySec)
        { ecs::ScheduleDungeonActivity(d, kPrepareActivity, PASSES_PER_SEC(delaySec), nm_prepare_event); }
        void ScheduleEnd(entt::entity d, int32_t delaySec)
        { ecs::ScheduleDungeonActivity(d, kEndActivity, PASSES_PER_SEC(delaySec), nm_end_event); }

        void StartWave1(entt::entity d)
        {
            if (!DungeonSystem::IsValid(d)) return;
            const auto map = DungeonSystem::Find(d)->mapHandle;
            const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
            if (d == entt::null)
                return;

            DungeonSystem::SetFlag(d, kFlagStep2, 6);
            DungeonSystem::SetFlag(d, kFlagStep, 0);
            DungeonSystem::SetFlag(d, kFlagStep1, 0);

            for (int i = 0; i < 6 && ecs::DungeonMapCurrent(d, map); ++i)
                DungeonSystem::SpawnMob(d, kWave1Vnum, kWavePos[i].x, kWavePos[i].y);

            ChatToDungeon(d, "[Nightmare] Wave 1 started.");
        }

        void SpawnWave2(entt::entity d)
        {
            if (!DungeonSystem::IsValid(d)) return;
            const auto map = DungeonSystem::Find(d)->mapHandle;
            const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
            if (d == entt::null)
                return;

            DungeonSystem::SetFlag(d, kFlagStep, 6);
            for (int i = 0; i < 6 && ecs::DungeonMapCurrent(d, map); ++i)
                DungeonSystem::SpawnMob(d, kWave2Vnum, kWavePos[i].x, kWavePos[i].y);

            ChatToDungeon(d, "[Nightmare] Wave 2 started.");
        }

        void SpawnWave3(entt::entity d)
        {
            if (!DungeonSystem::IsValid(d)) return;
            const auto map = DungeonSystem::Find(d)->mapHandle;
            const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
            if (d == entt::null)
                return;

            DungeonSystem::SetFlag(d, kFlagStep1, 6);
            for (int i = 0; i < 6 && ecs::DungeonMapCurrent(d, map); ++i)
                DungeonSystem::SpawnMob(d, kWave3Vnum, kWavePos[i].x, kWavePos[i].y);

            ChatToDungeon(d, "[Nightmare] Wave 3 started.");
        }

        void SpawnBoss(entt::entity d)
        {
            if (!DungeonSystem::IsValid(d)) return;
            const auto map = DungeonSystem::Find(d)->mapHandle;
            const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
            if (d == entt::null)
                return;

            DungeonSystem::SpawnMob(d, kBossVnum, kBossX, kBossY);
            if (!ecs::DungeonMapCurrent(d, map)) return;
            ChatToDungeon(d, "[Nightmare] The boss has appeared!");
        }

        void Complete(entt::entity d)
        {
            if (!DungeonSystem::IsValid(d)) return;
            const auto map = DungeonSystem::Find(d)->mapHandle;
            const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
            if (d == entt::null)
                return;

            if (DungeonSystem::GetFlag(d, kFlagWasCompleted) != 0)
                return;

            DungeonSystem::SetFlag(d, kFlagWasCompleted, 1);

            CancelAll(d);
            ecs::CompleteDungeonRun(d);

            DungeonSystem::KillAll(d);
            if (!ecs::DungeonMapCurrent(d, map)) return;
            DungeonSystem::ClearRegen(d);

            DungeonSystem::SpawnMob(d, kEntryNpcVnum, kExitNpcX, kExitNpcY);

            const int32_t bonus = 10 + quest::CQuestManager::instance().GetEventFlag("dungeon_bonus");
            if (number(1, 100) <= bonus)
                DungeonSystem::SpawnMob(d, kBonusMobVnum, kExitNpcX, kExitNpcY);

            ChatToDungeon(d, "[Nightmare] Completed!");
        }
    };

    CNightmareImpl s_nm;

    int64_t nm_prepare_event(ecs::activity::Handle handle, const ecs::activity::Payload& task)
    {
        if (!ecs::IsDungeonActivityCurrent(handle, task)) return 0;
        s_nm.StartWave1(task.owner);
        return 0;
    }
    int64_t nm_end_event(ecs::activity::Handle handle, const ecs::activity::Payload& task)
    {
        if (!ecs::IsDungeonActivityCurrent(handle, task)) return 0;
        ChatToDungeon(task.owner, "[Nightmare] Time is over. Exiting...");
        if (ecs::IsDungeonActivityCurrent(handle, task)) s_nm.ClearDungeon(task.owner, true);
        return 0;
    }

    // ---------------- Entrance checks ----------------
    inline bool CheckLevel(entt::entity ch)
    {
        if (!ecs::PlayerRuntime::IsValid(ch))
            return false;
        const int32_t lv = ecs::PointSystem::GetLevel(ch);
        return (lv >= kMinLevel && lv <= kMaxLevel);
    }

    inline int32_t CooldownRemain(entt::entity ch)
    {
        const time_t now = get_global_time();
        const int32_t until = ecs::QuestSystem::GetFlag(ch, kQfCooldown);
        return (until > now) ? (until - now) : 0;
    }

    inline void SetCooldown(entt::entity ch)
    {
        ecs::QuestSystem::SetFlag(ch, kQfCooldown, get_global_time() + kCooldownSeconds);
    }

    inline bool HasEntryItem(entt::entity ch)
    {
        return (TypedDungeonTicketCount(ch, kEntryTicketCode) >= kEntryItemCount);
    }

    inline void FormatCooldown(int32_t sec, char* out, size_t outSz)
    {
        const int32_t h = sec / 3600;
        const int32_t m = (sec % 3600) / 60;
        snprintf(out, outSz, "%dh %dm", h, m);
    }

    inline void SetDisconnectFlags(entt::entity ch, int32_t mapIndex)
    {
        ecs::QuestSystem::SetFlag(ch, kQfDisconnect, get_global_time() + kRejoinSeconds);
        ecs::QuestSystem::SetFlag(ch, kQfIdx, mapIndex);
        ecs::QuestSystem::SetFlag(ch, kQfCh, (int32_t)g_bChannel);
    }

    inline void ClearRejoinFlags(entt::entity ch)
    {
        ecs::QuestSystem::SetFlag(ch, kQfDisconnect, 0);
        ecs::QuestSystem::SetFlag(ch, kQfIdx, 0);
        ecs::QuestSystem::SetFlag(ch, kQfCh, 0);
    }
} // anon namespace

CNightmareDungeonRazor93& CNightmareDungeonRazor93::instance()
{
    static CNightmareDungeonRazor93 s;
    return s;
}

void CNightmareDungeonRazor93::OnPlayerDisconnect(entt::entity character)
{
    if (!ecs::PlayerRuntime::IsPC(character))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(character);
    if (!IsNightmareDungeonMap(idx))
        return;

    SetDisconnectFlags(character, idx);
}

void CNightmareDungeonRazor93::OnPlayerLogin(entt::entity character)
{
    if (!ecs::PlayerRuntime::IsPC(character))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(character);
    if (!IsNightmareDungeonMap(idx))
        return;

    // store for rejoin checks (lua)
    ecs::QuestSystem::SetFlag(character, kQfIdx, idx);
    ecs::QuestSystem::SetFlag(character, kQfCh, (int32_t)g_bChannel);

    const entt::entity d = CDungeonManager::instance().FindByMapIndex(idx);
    if (d == entt::null)
        return;

    ecs::SocialSystem::SetDungeon(character, d);

    if (DungeonSystem::GetFlag(d, kFlagFloor) == 0)
    {
        DungeonSystem::SetFlag(d, kFlagFloor, 2);
        DungeonSystem::SetFlag(d, kFlagWasCompleted, 0);

        s_nm.SchedulePrepare(d, 1);
        s_nm.ScheduleEnd(d, kTimeLimitSeconds);
    }
}

void CNightmareDungeonRazor93::OnMobKilled(entt::entity killer, entt::entity victim)
{
    if (!ecs::PlayerRuntime::IsValid(killer) || !ecs::PlayerRuntime::IsValid(victim) ||
        !ecs::PlayerRuntime::IsPC(killer) ||
        ecs::PlayerRuntime::GetMapIndex(killer) != ecs::PlayerRuntime::GetMapIndex(victim))
        return;

    if (!ecs::PlayerRuntime::IsValid(victim) || !ecs::PlayerRuntime::IsPC(killer))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(killer);
    if (!IsNightmareDungeonMap(idx))
        return;

    const entt::entity d = CDungeonManager::instance().FindByMapIndex(idx);
    if (d == entt::null || DungeonSystem::GetFlag(d, kFlagFloor) != 2)
        return;

    const uint32_t vnum = ecs::PlayerRuntime::GetRaceNum(victim);

    if (vnum == kBossVnum)
    {
        s_nm.Complete(d);
        return;
    }

    if (vnum == kWave1Vnum)
    {
        int32_t s = DungeonSystem::GetFlag(d, kFlagStep2);
        if (s > 0)
        {
            DungeonSystem::SetFlag(d, kFlagStep2, --s);
            if (s == 0)
                s_nm.SpawnWave2(d);
        }
        return;
    }

    if (vnum == kWave2Vnum)
    {
        int32_t s = DungeonSystem::GetFlag(d, kFlagStep);
        if (s > 0)
        {
            DungeonSystem::SetFlag(d, kFlagStep, --s);
            if (s == 0)
                s_nm.SpawnWave3(d);
        }
        return;
    }

    if (vnum == kWave3Vnum)
    {
        int32_t s = DungeonSystem::GetFlag(d, kFlagStep1);
        if (s > 0)
        {
            DungeonSystem::SetFlag(d, kFlagStep1, --s);
            if (s == 0)
                s_nm.SpawnBoss(d);
        }
        return;
    }
}

bool CNightmareDungeonRazor93::OnClickNpc(entt::entity character)
{
    if(TypedDungeonEntryPending(character))return true;
    if (!ecs::PlayerRuntime::IsPC(character))
        return false;

    if (!ecs::PlayerRuntime::CanWarp(character))
        return true;

    const time_t now = get_global_time();
    const int32_t mapIdx = ecs::PlayerRuntime::GetMapIndex(character);

    // We normally warp members from the leader's current map. If the NPC is clicked
    // inside a completed instance, we restart by warping everyone from that instance.
    int32_t originMapForWarp = mapIdx;
    bool fromCompletedInside = false;

    // If clicked inside a completed instance, allow restarting (lua behavior).
    // If clicked inside an active run, do nothing.
    if (IsNightmareDungeonMap(mapIdx))
    {
        const entt::entity cur = CDungeonManager::instance().FindByMapIndex(mapIdx);
        if (cur != entt::null && DungeonSystem::GetFlag(cur, kFlagWasCompleted) != 0)
        {
            fromCompletedInside = true;
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] Restarting the dungeon...");
            // Continue with the normal entrance flow below.
        }
        else
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] You are already inside.");
            return true;
        }
    }

    // Rejoin flow (lua: disconnect window + same channel + not completed)
    const int32_t disconnectUntil = ecs::QuestSystem::GetFlag(character, kQfDisconnect);
    const int32_t rejoinIdx = ecs::QuestSystem::GetFlag(character, kQfIdx);
    const int32_t rejoinCh = ecs::QuestSystem::GetFlag(character, kQfCh);

    if (disconnectUntil > now && rejoinIdx > 0 && rejoinCh == (int32_t)g_bChannel)
    {
        if (IsNightmareDungeonMap(rejoinIdx))
        {
            const entt::entity d = CDungeonManager::instance().FindByMapIndex(rejoinIdx);
            if (d != entt::null && DungeonSystem::GetFlag(d, kFlagWasCompleted) == 0 && DungeonSystem::GetFlag(d, kFlagFloor) == 2)
            {
                ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] Rejoining...");
                if (ecs::MovementSystem::WarpSet(character, kRejoinX, kRejoinY, rejoinIdx))
                    ecs::QuestSystem::SetFlag(character, kQfDisconnect, 0);
                return true;
            }
        }
    }

    // Anti-spam per channel (simple 5s lock)
    char antiSpamFlag[64];
    snprintf(antiSpamFlag, sizeof(antiSpamFlag), "nightmare_razor93_%d", (int)g_bChannel);
    const int64_t antiSpamUntil = quest::CQuestManager::instance().GetEventFlag(antiSpamFlag);
    if (antiSpamUntil > now)
    {
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] Please wait a moment.");
        return true;
    }
    quest::CQuestManager::instance().SetEventFlag(antiSpamFlag, now + kAntiSpamDelay);

    // Party rules
    const entt::entity party = ecs::SocialSystem::GetParty(character);
    if (party != entt::null && PartySystem::GetLeaderPID(party) != ecs::PlayerRuntime::GetPlayerID(character))
    {
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] Only the party leader can enter.");
        return true;
    }

    // Entrance checks (everyone who is on the leader's map will be warped)
    bool ok = true;
    const char* badName = nullptr;
    enum { BAD_NONE, BAD_LEVEL, BAD_ITEM, BAD_COOLDOWN } badType = BAD_NONE;
    int32_t badVal = 0;

    auto checkMember = [&](entt::entity m){
            if (!ok || !ecs::PlayerRuntime::IsPC(m))
                return;

            if (!CheckLevel(m))
            {
                ok = false;
                badName = ecs::PlayerRuntime::GetName(m).data();
                badType = BAD_LEVEL;
                badVal = ecs::PointSystem::GetLevel(m);
                return;
            }

            const int32_t rem = CooldownRemain(m);
            if (rem > 0)
            {
                ok = false;
                badName = ecs::PlayerRuntime::GetName(m).data();
                badType = BAD_COOLDOWN;
                badVal = rem;
                return;
            }

            if (!HasEntryItem(m))
            {
                ok = false;
                badName = ecs::PlayerRuntime::GetName(m).data();
                badType = BAD_ITEM;
                return;
            }
        };

    if (party == entt::null)
        checkMember(character);
    else
        PartySystem::ForEachOnMapMember(party, checkMember, originMapForWarp);

    if (!ok)
    {
        if (badType == BAD_LEVEL)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] %s has an invalid level (Lv%d). Required: %d-%d.",
                badName ? badName : "Someone", badVal, kMinLevel, kMaxLevel);
            return true;
        }
        if (badType == BAD_COOLDOWN)
        {
            char cdBuf[64];
            FormatCooldown(badVal, cdBuf, sizeof(cdBuf));
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] %s is still on cooldown (%s).", badName ? badName : "Someone", cdBuf);
            return true;
        }
        if (badType == BAD_ITEM)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] %s doesn't have the entry item.", badName ? badName : "Someone");
            return true;
        }

        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] Entry check failed.");
        return true;
    }

    // Create dungeon instance
    auto prepare=[=]() -> std::optional<TypedDungeonEntryPlan> {
    const entt::entity d = CDungeonManager::instance().Create(kOriginalMap);
    if (d == entt::null)
        return std::nullopt;

    DungeonSystem::SetFlag(d, kFlagFloor, 0); // OnPlayerLogin will initialize to floor 2 and schedule waves/timer
    DungeonSystem::SetFlag(d, kFlagWasCompleted, 0);

        TypedDungeonEntryPlan plan;plan.dungeon=d;plan.cancel=[d]{CancelTypedDungeonPreflight(d);};plan.publish=[=]{
    // Set cooldown and return location after the ticket has been spent
    auto applyMember = [&](entt::entity m){
            if (!ecs::PlayerRuntime::IsPC(m))
                return;

            SetCooldown(m);

            // Save current position as return point for ExitAllLobby.
            // When restarting from inside a completed instance, keep the original return point.
            if (!fromCompletedInside)
                ecs::MovementSystem::SetWarpLocation(m, ecs::PlayerRuntime::GetMapIndex(m), (int32_t)(ecs::PlayerRuntime::GetX(m) / 100), (int32_t)(ecs::PlayerRuntime::GetY(m) / 100));
        };

    if (party == entt::null)
    {
        applyMember(character);
        DungeonSystem::Join_Coords(d, character, 2113, 1729, kOriginalMap);
    }
    else
    {
        PartySystem::ForEachOnMapMember(party, applyMember, originMapForWarp);
        DungeonSystem::JoinParty_Coords(d, party, 2113, 1729, originMapForWarp);
    }

    // Clear rejoin flags for the leader (members will be set on logout if needed)
    ClearRejoinFlags(character);

    ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "[Nightmare] Entering...");
        };return plan;
    };
    if (!BeginTypedDungeonEntry(character,"dungeon.nightmare.entry",kEntryTicketCode,kEntryItemCount,[](entt::entity pc){return CheckLevel(pc) && CooldownRemain(pc)==0;},prepare))
        ecs::ChatSystem::Send(character,CHAT_TYPE_INFO,"A teljes csapatnak készen kell állnia, és a belépőnek a hátizsákban kell lennie.");
    return true;
}

#endif // ENABLE_CPP_DUNGEON_RAZOR93

