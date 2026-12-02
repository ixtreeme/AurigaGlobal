#include "stdafx.h"
#include "../ecs/services/DungeonActivityService.hpp"
#include <utility>
#include "../ecs/SpatialHelpers.hpp"
#include "../item/TypedDungeonEntry.hpp"
#include "../mission_pass/MissionPassEvents.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/systems/QuestSystem.hpp"

#include "EasterDungeon.h"

#include <functional>
#include <cstdio>
#include <cstdarg>

#include "char_interface.hpp"
#include "char_manager.h"
#include "config.h"
#include "desc.h"
#include "party.h"
#include "../ecs/services/MapWorld.hpp"
#include "dungeon.h"
#include "cmd.h"
#include "log.h"
#include "../ecs/EventDispatcher.hpp"
#include "../ecs/events.hpp"
#include "../ecs/CharacterAccessors.hpp"

namespace {
constexpr uint32_t kActivityPrepare = 0x1000;
constexpr uint32_t kActivityExit = 0x1001;
constexpr uint32_t kActivityCheck = 0x1002;
constexpr uint32_t kActivityToF2 = 0x1003;
}

namespace
{
    // ---------- CONFIG ----------
    constexpr int32_t kEasterOriginalMap = 366;
    constexpr int32_t kPrivateMin = 3660000;
    constexpr int32_t kPrivateMax = 3670000;

    // Separate NPC recommended so Valentine and Easter can coexist.
    // Change this if 20013 is already used in your mob_proto.
    constexpr uint32_t kEntryNpcVnum = 9308;

    // Same entry item as Valentine by default. Change if needed.
    constexpr std::string_view kEntryTicketCode = "catalog.10.empty_basket_91293abed792";

    // Gameplay (same as Valentine)
    constexpr uint32_t kFloor1StoneVnum = 8461;  // stones
    constexpr uint32_t kFloor2MetinVnum = 8462;  // metins
    constexpr uint32_t kFloor2MobVnum = 4097;    // monsters
    constexpr uint32_t kBossVnum = 4103;

    // Easter map template:
    // BasePosition 716800 25600 -> base global cell: 7168 / 256
    constexpr int32_t kBaseCellX = 7168;
    constexpr int32_t kBaseCellY = 256;

    // Valentine's local layout ported onto map 366.
    // These local coordinates were reconstructed from the Valentine dungeon layout.
    constexpr int32_t kEnterLocalX = 89;
    constexpr int32_t kEnterLocalY = 74;

    constexpr int32_t kFloor2LocalX = 303;
    constexpr int32_t kFloor2LocalY = 358;

    constexpr int32_t kBossLocalX = 352;
    constexpr int32_t kBossLocalY = 357;

    // JOIN / WARP coords must be GLOBAL CELL coordinates on this source.
    constexpr int32_t kEnterX = kBaseCellX + kEnterLocalX;   // 7249
    constexpr int32_t kEnterY = kBaseCellY + kEnterLocalY;   // 491

    constexpr int32_t kFloor2X = kBaseCellX + kFloor2LocalX; // 7468
    constexpr int32_t kFloor2Y = kBaseCellY + kFloor2LocalY; // 545

    constexpr int32_t kBossX = kBaseCellX + kBossLocalX;     // 7476
    constexpr int32_t kBossY = kBaseCellY + kBossLocalY;     // 569

    constexpr int32_t kPrepareDelay = 1;
    constexpr int32_t kRejoinSeconds = 300;
    constexpr int32_t kCooldownSeconds = 1;

    constexpr int32_t kMinLevel = 40;
    constexpr int32_t kMaxLevel = 0; // 0 = no max

    // Dungeon flags (stored in CDungeon)
    constexpr const char* kFlagFloor = "easter_floor";
    constexpr const char* kFlagStep = "easter_step";
    constexpr const char* kFlagBossVid = "easter_boss";
    constexpr const char* kFlagCompleted = "easter_done";

    // Added: for broadcast message
    constexpr const char* kFlagIsParty = "easter_party";
    constexpr const char* kFlagLeaderPid = "easter_leader_pid";

    // Floor2 settle/retry
    constexpr const char* kFlagF2Retry = "easter_f2_retry";

    // Floor1 -> Floor2 delayed transition
    constexpr const char* kFlagF1ToF2 = "easter_f1_to_f2";

    inline bool IsInRange(int32_t v, int32_t lo, int32_t hi) { return v >= lo && v < hi; }

    // ---- Chat helpers ----
    inline void ChatToChar(entt::entity ch, const char* fmt, ...)
    {
        if (!ecs::PlayerRuntime::IsValid(ch))
            return;

        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);

        ecs::ChatSystem::Send(ch, CHAT_TYPE_INFO, "%s", buf);
    }



    inline void ForEachPcOnMap(ecs::map::MapHandle mapHandle, const std::function<void(entt::entity)>& fn)
    {
        const auto snapshot = ecs::MapWorld::instance().MapRuntime().Capture(mapHandle);
        if (!snapshot.map) return;
        const auto dungeon = CDungeonManager::instance().FindByMapIndex(snapshot.identity.index);
        if (ecs::DungeonMapCurrent(dungeon, mapHandle)) ecs::ForEachDungeonPC(dungeon, fn);
    }
    inline void ForEachPcOnMap(int32_t index, const std::function<void(entt::entity)>& fn)
    {
        ForEachPcOnMap(ecs::MapHandleForIndex(index), fn);
    }


    inline void ChatToMap(ecs::map::MapHandle mapHandle, const char* fmt, ...)
{
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);

        ForEachPcOnMap(mapHandle, [&](entt::entity pc){
                if (ecs::PlayerRuntime::IsValid(pc))
                    ecs::ChatSystem::Send(pc, CHAT_TYPE_INFO, "%s", buf);
            });
    }
template<class... Args>
void ChatToMap(int32_t index, const char* fmt, Args... args) { ChatToMap(ecs::MapHandleForIndex(index), fmt, args...); }

    inline bool GetMapBaseTiles(ecs::map::MapHandle mapHandle, int32_t& baseX, int32_t& baseY)
    {
        const auto* geometry = ecs::MapWorld::instance().MapRuntime().GeometryOf(mapHandle);
        if (!geometry)
            return false;
        baseX = geometry->baseX / 100;
        baseY = geometry->baseY / 100;
        return true;
    }
    inline bool GetMapBaseTiles(int32_t index, int32_t& x, int32_t& y) { return GetMapBaseTiles(ecs::MapHandleForIndex(index), x, y); }

    // CDungeon::SpawnMob() expects LOCAL tile coords, but we only know GLOBAL coords.
    inline entt::entity SpawnMobGlobal(entt::entity d, uint32_t vnum, int32_t gx, int32_t gy, int32_t dir = 0)
    {
        if (!DungeonSystem::IsValid(d))
            return entt::null;

        int32_t baseX = 0, baseY = 0;
        if (!GetMapBaseTiles(DungeonSystem::Find(d)->mapHandle, baseX, baseY))
            return entt::null;

        const int32_t lx = gx - baseX;
        const int32_t ly = gy - baseY;
        return DungeonSystem::SpawnMob(d, (int32_t)vnum, lx, ly, dir);
    }

    // ---- Count helper: how many mobs/metins remain on map (by vnum) ----


    inline int CountMobVnumOnMap(ecs::map::MapHandle mapHandle, uint32_t vnum)
    {
        const auto snapshot = ecs::MapWorld::instance().MapRuntime().Capture(mapHandle);
        if (!snapshot.map) return 0;
        const auto dungeon = CDungeonManager::instance().FindByMapIndex(snapshot.identity.index);
        return ecs::DungeonMapCurrent(dungeon, mapHandle) ? DungeonSystem::CountMonster(dungeon, vnum) : 0;
    }
inline int CountMobVnumOnMap(int32_t mapIndex, uint32_t vnum) { return CountMobVnumOnMap(ecs::MapHandleForIndex(mapIndex), vnum); }

    struct FCooldownCheck
    {
        int32_t now;
        const char* qfCooldown;
        bool ok;
        const char* name;
        int32_t remain;

        FCooldownCheck(int32_t n, const char* qf) : now(n), qfCooldown(qf), ok(true), name(nullptr), remain(0) {}

        void operator()(entt::entity chEntity)
        {
            if (!ecs::PlayerRuntime::IsPC(chEntity))
                return;

            const int32_t until = ecs::QuestSystem::GetFlag(chEntity, qfCooldown);
            if (until > now && ok)
            {
                ok = false;
                name = ecs::PlayerRuntime::GetName(chEntity).data();
                remain = until - now;
            }
        }
    };

    struct FEntryItemCheck
    {
        bool ok = true;
        const char* name = nullptr;

        void operator()(entt::entity chEntity)
        {
            if (!ecs::PlayerRuntime::IsPC(chEntity))
                return;

            if (TypedDungeonTicketCount(chEntity, kEntryTicketCode) < 1 && ok)
            {
                ok = false;
                name = ecs::PlayerRuntime::GetName(chEntity).data();
            }
        }
    };
}

// ------------------ Event plumbing ------------------
class CEasterDungeonImpl
{
public:

    void CancelAll(entt::entity d)
    {
        ecs::CancelDungeonActivity(d, kActivityPrepare);
        ecs::CancelDungeonActivity(d, kActivityExit);
        ecs::CancelDungeonActivity(d, kActivityCheck);
        ecs::CancelDungeonActivity(d, kActivityToF2);
    }

    void ClearDungeon(entt::entity d)
    {
        if (!DungeonSystem::IsValid(d)) return;
        const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
        const auto mapHandle = DungeonSystem::Find(d)->mapHandle;
        CancelAll(d);
        if (d == entt::null)
            return;

        DungeonSystem::SetFlag(d, kFlagCompleted, 1);
        DungeonSystem::KillAll(d);
        DungeonSystem::ClearRegen(d);
        DungeonSystem::ExitAllLobby(d, 1);
        }

    void StartFloor1(entt::entity d)
    {
        if (!DungeonSystem::IsValid(d)) return;
        const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
        const auto mapHandle = DungeonSystem::Find(d)->mapHandle;
        if (d == entt::null)
        {
            CancelAll(d);
            return;
        }

        DungeonSystem::SetFlag(d, kFlagFloor, 1);
        DungeonSystem::SetFlag(d, kFlagStep, 11);
        DungeonSystem::SetFlag(d, kFlagCompleted, 0);
        DungeonSystem::SetFlag(d, kFlagBossVid, 0);

        DungeonSystem::SetFlag(d, kFlagF2Retry, 0);
        DungeonSystem::SetFlag(d, kFlagF1ToF2, 0);

        // Stones around the entry position (11 db)
        SpawnMobGlobal(d, kFloor1StoneVnum, 7291, 329);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7323, 383);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7278, 398);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7236, 361);

        SpawnMobGlobal(d, kFloor1StoneVnum, 7289, 324);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7330, 352);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7306, 402);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7250, 384);

        SpawnMobGlobal(d, kFloor1StoneVnum, 7279, 346);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7295, 382);
        SpawnMobGlobal(d, kFloor1StoneVnum, 7267, 384);

        // TASK INFO
        ChatToMap(mapHandle, "Husvet: Feladat #1: Oljetek meg az osszes kovet (11 db).");
        ChatToMap(mapHandle, "Husvet: Ha kesz, 10 mp mulva indul a 2. emelet.");
        }

    void StartFloor2(entt::entity d)
    {
        if (!DungeonSystem::IsValid(d)) return;
        const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
        const auto mapHandle = DungeonSystem::Find(d)->mapHandle;
        if (d == entt::null)
            return;

        DungeonSystem::KillAll(d);
        DungeonSystem::ClearRegen(d);

        DungeonSystem::SetFlag(d, kFlagFloor, 2);
        DungeonSystem::SetFlag(d, kFlagStep, 0); // floor2-n nem szamolunk, maradekot nezunk
        DungeonSystem::SetFlag(d, kFlagF2Retry, 0);

        // Teleport everyone inside the instance to floor2 location
        DungeonSystem::JumpAll(d, DungeonSystem::GetMapIndex(d), kFloor2X, kFloor2Y);

        // Metins around floor2 center
        SpawnMobGlobal(d, kFloor2MetinVnum, 7476, 625);
        SpawnMobGlobal(d, kFloor2MetinVnum, 7545, 584);
        SpawnMobGlobal(d, kFloor2MetinVnum, 7595, 643);
        SpawnMobGlobal(d, kFloor2MetinVnum, 7572, 602);
        SpawnMobGlobal(d, kFloor2MetinVnum, 7519, 659);
        SpawnMobGlobal(d, kFloor2MetinVnum, 7485, 638);

        // Monsters - FIX POZICIOK (11 db, GLOBAL TILE)
        static const int32_t mobs[11][2] =
        {
            { 7506, 625 },
            { 7488, 582 },
            { 7556, 589 },
            { 7544, 638 },
            { 7509, 652 },
            { 7495, 609 },
            { 7532, 585 },
            { 7541, 617 },
            { 7532, 650 },
            { 7495, 647 },
            { 7480, 609 },
        };

        for (int i = 0; i < 11; ++i)
            SpawnMobGlobal(d, kFloor2MobVnum, mobs[i][0], mobs[i][1]);

        // TASK INFO
        ChatToMap(mapHandle, "Husvet: Feladat #2: Oljetek meg az osszes metint es szornyet.");
        ChatToMap(mapHandle, "Husvet: A boss csak akkor jon, ha minden le van olve.");
        }

    void SpawnBoss(entt::entity d)
    {
        if (!DungeonSystem::IsValid(d)) return;
        const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
        const auto mapHandle = DungeonSystem::Find(d)->mapHandle;
        if (d == entt::null)
            return;

        // dupla spawn vedelem
        if (DungeonSystem::GetFlag(d, kFlagFloor) != 2)
            return;

        // ha mar valamiert be van allitva boss vid, ne spawnolj ujra
        if (DungeonSystem::GetFlag(d, kFlagBossVid) != 0)
            return;

        DungeonSystem::SetFlag(d, kFlagFloor, 3);
        DungeonSystem::SetFlag(d, kFlagStep, 0);

        const entt::entity boss = SpawnMobGlobal(d, kBossVnum, kBossX, kBossY);
        DungeonSystem::SetFlag(d, kFlagBossVid, (int32_t)ecs::PlayerRuntime::GetPacketVID(boss));

        ChatToMap(mapHandle, "Husvet: A boss megjelent! Feladat #3: Oljtek meg a bosst.");
        }

    void Complete(entt::entity d)
    {
        if (!DungeonSystem::IsValid(d)) return;
        const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
        const auto mapHandle = DungeonSystem::Find(d)->mapHandle;
        if (d == entt::null)
            return;

        if (DungeonSystem::GetFlag(d, kFlagCompleted) != 0)
            return;

        DungeonSystem::SetFlag(d, kFlagCompleted, 1);

        ecs::CancelDungeonActivity(d, kActivityCheck);
        if (ecs::DungeonMapCurrent(d, mapHandle)) ecs::CompleteDungeonRun(d);
        ecs::CancelDungeonActivity(d, kActivityToF2);

        const time_t now = get_global_time();
        ForEachPcOnMap(mapHandle, [&](entt::entity ch){
                if (!ecs::PlayerRuntime::IsValid(ch))
                    return;

                ecs::QuestSystem::SetFlag(ch, "easter_dungeon.disconnect", 0);
                ecs::QuestSystem::SetFlag(ch, "easter_dungeon.idx", 0);
                ecs::QuestSystem::SetFlag(ch, "easter_dungeon.ch", 0);
                ecs::QuestSystem::SetFlag(ch, "easter_dungeon.enter_time", 0);
                ecs::QuestSystem::SetFlag(ch, "easter_dungeon.cooldown", now + kCooldownSeconds);
            });

        // --- Broadcast: solo vs party ---
        const bool isPartyRun = (DungeonSystem::GetFlag(d, kFlagIsParty) != 0);
        const int32_t leaderPid = DungeonSystem::GetFlag(d, kFlagLeaderPid);

        const char* leaderName = nullptr;
        ForEachPcOnMap(mapHandle, [&](entt::entity pc){
                if (leaderName)
                    return;
                if (!ecs::PlayerRuntime::IsPC(pc))
                    return;

                if (leaderPid <= 0 || (int32_t)ecs::PlayerRuntime::GetPlayerID(pc) == leaderPid)
                    leaderName = ecs::PlayerRuntime::GetName(pc).data();
            });

        if (!leaderName)
            leaderName = "valaki";

        char notice[256];
        if (isPartyRun)
            std::snprintf(notice, sizeof(notice), "%s es csoportja teljesitette a Husvet dungeont!", leaderName);
        else
            std::snprintf(notice, sizeof(notice), "%s befejezte a Husvet dungeont!", leaderName);

        SendNotice(notice);

        // Boss halal utan spawnolja az NPC-t, hogy ujra tudjanak menni
        SpawnMobGlobal(d, kEntryNpcVnum, kBossX, kBossY);

        // TASK INFO
        ChatToMap(mapHandle, "Husvet: Kesz! 30 mp loot/potolas, utana kidob a rendszer.");
        ChatToMap(mapHandle, "Husvet: Az NPC-n ujra tudod inditani (ha van belepo item es nincs cooldown).");

        // Loot + "kipotolas" ido (30 mp), utana kidob mindenkit
        ScheduleExit(d, 30);
        }

    void SchedulePrepare(entt::entity d, int32_t seconds);

    void ScheduleExit(entt::entity d, int32_t seconds);

    void ScheduleCheckFloor2(entt::entity d, int32_t seconds);

    void ScheduleToFloor2(entt::entity d, int32_t seconds);
};

static CEasterDungeonImpl s_easter;

int64_t easter_dungeon_prepare_event(ecs::activity::Handle handle, const ecs::activity::Payload& task)
{
    if (!ecs::IsDungeonActivityCurrent(handle, task)) return 0;
    const auto d = task.owner;
    const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
    const auto mapHandle = task.map;
    s_easter.StartFloor1(d);
    if (DungeonSystem::IsValid(d)) g_dispatcher.trigger(ecs::EvDungeonPrepare { d });
    return 0;
}

int64_t easter_dungeon_exit_event(ecs::activity::Handle handle, const ecs::activity::Payload& task)
{
    if (!ecs::IsDungeonActivityCurrent(handle, task)) return 0;
    const auto d = task.owner;
    const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
    const auto mapHandle = task.map;
    s_easter.ClearDungeon(d);
    if (DungeonSystem::IsValid(d)) g_dispatcher.trigger(ecs::EvDungeonEnd { d });
    return 0;
}

// floor2 settle check event (retry, mert kill utani torles/spawn tickkel kesobb jonhet)
int64_t easter_dungeon_check_event(ecs::activity::Handle handle, const ecs::activity::Payload& task)
{
    if (!ecs::IsDungeonActivityCurrent(handle, task)) return 0;
    const auto d = task.owner;
    const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
    const auto mapHandle = task.map;
    if (d == entt::null)
        return 0;

    if (DungeonSystem::GetFlag(d, "easter_floor") != 2)
        return 0;

    const int metins = CountMobVnumOnMap(mapHandle, kFloor2MetinVnum);
    const int mobs = CountMobVnumOnMap(mapHandle, kFloor2MobVnum);

    if (metins == 0 && mobs == 0)
    {
        DungeonSystem::SetFlag(d, "easter_f2_retry", 0);
        s_easter.SpawnBoss(d);
        if (DungeonSystem::IsValid(d)) g_dispatcher.trigger(ecs::EvDungeonPrepare { d });
        return 0;
    }

    int retry = DungeonSystem::GetFlag(d, "easter_f2_retry");
    if (retry < 10)
    {
        DungeonSystem::SetFlag(d, "easter_f2_retry", retry + 1);
        s_easter.ScheduleCheckFloor2(d, 1);
    }

    return 0;
}

// floor1 -> floor2 delay event (10 mp)
int64_t easter_dungeon_to_floor2_event(ecs::activity::Handle handle, const ecs::activity::Payload& task)
{
    if (!ecs::IsDungeonActivityCurrent(handle, task)) return 0;
    const auto d = task.owner;
    const int32_t mapIndex = DungeonSystem::GetMapIndex(d);
    const auto mapHandle = task.map;
    if (d == entt::null)
        return 0;

    if (DungeonSystem::GetFlag(d, "easter_done") != 0)
        return 0;

    if (DungeonSystem::GetFlag(d, "easter_floor") != 1)
        return 0;

    s_easter.StartFloor2(d);
    if (DungeonSystem::IsValid(d)) g_dispatcher.trigger(ecs::EvDungeonPrepare { d });
    return 0;
}

void CEasterDungeonImpl::SchedulePrepare(entt::entity d, int32_t seconds)
{
    ecs::ScheduleDungeonActivity(d, kActivityPrepare, PASSES_PER_SEC(seconds), easter_dungeon_prepare_event);
}

void CEasterDungeonImpl::ScheduleExit(entt::entity d, int32_t seconds)
{
    ecs::ScheduleDungeonActivity(d, kActivityExit, PASSES_PER_SEC(seconds), easter_dungeon_exit_event);
}

void CEasterDungeonImpl::ScheduleCheckFloor2(entt::entity d, int32_t seconds)
{
    ecs::ScheduleDungeonActivity(d, kActivityCheck, PASSES_PER_SEC(seconds), easter_dungeon_check_event);
}

void CEasterDungeonImpl::ScheduleToFloor2(entt::entity d, int32_t seconds)
{
    ecs::ScheduleDungeonActivity(d, kActivityToF2, PASSES_PER_SEC(seconds), easter_dungeon_to_floor2_event);
}

// ------------------ Public facade ------------------

CEasterDungeon& CEasterDungeon::instance()
{
    static CEasterDungeon inst;
    return inst;
}

bool CEasterDungeon::IsEasterDungeonMap(int32_t mapIndex) const
{
    return IsInRange(mapIndex, kPrivateMin, kPrivateMax);
}

void CEasterDungeon::OnPlayerDisconnect(entt::entity character)
{
    if (!ecs::PlayerRuntime::IsPC(character))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(character);
    if (!IsEasterDungeonMap(idx))
        return;

    ecs::QuestSystem::SetFlag(character, "easter_dungeon.disconnect", get_global_time() + kRejoinSeconds);
    ecs::QuestSystem::SetFlag(character, "easter_dungeon.idx", idx);
    ecs::QuestSystem::SetFlag(character, "easter_dungeon.ch", (int32_t)g_bChannel);
}

void CEasterDungeon::OnPlayerLogin(entt::entity character)
{
    if (!ecs::PlayerRuntime::IsPC(character))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(character);
    if (!IsEasterDungeonMap(idx))
        return;

    const entt::entity d = CDungeonManager::instance().FindByMapIndex(idx);
    if (d == entt::null)
    {
        ecs::MovementSystem::ExitToSavedLocation(character);
        return;
    }

    ecs::SocialSystem::SetDungeon(character, d);

    // Task reminder on login (rejoin)
    if (DungeonSystem::GetFlag(d, kFlagCompleted) == 0)
    {
        const int floor = DungeonSystem::GetFlag(d, kFlagFloor);
        if (floor == 1)
        {
            ChatToChar(character, "Easter: Task #1: Destroy all stones. Remaining: %d", DungeonSystem::GetFlag(d, kFlagStep));
        }
        else if (floor == 2)
        {
            const int metins = CountMobVnumOnMap(idx, kFloor2MetinVnum);
            const int mobs = CountMobVnumOnMap(idx, kFloor2MobVnum);
           // ChatToChar(ch, "Easter: Task #2: Metins + monsters. Metins left: %d, monsters left: %d", metins, mobs);
        }
        else if (floor == 3)
        {
            ChatToChar(character, "Easter: Task #3: Kill the boss!");
        }
    }
    else
    {
        ChatToChar(character, "Easter: Dungeon complete. Click the NPC to start again.");
    }

    if (DungeonSystem::GetFlag(d, kFlagFloor) == 0)
        s_easter.SchedulePrepare(d, 1);
}

void CEasterDungeon::OnMobKilled(entt::entity killer, entt::entity victim)
{
    if (!ecs::PlayerRuntime::IsValid(killer) || !ecs::PlayerRuntime::IsValid(victim) ||
        !ecs::PlayerRuntime::IsPC(killer) ||
        ecs::PlayerRuntime::GetMapIndex(killer) != ecs::PlayerRuntime::GetMapIndex(victim))
        return;

    if (!ecs::PlayerRuntime::IsValid(killer) || !ecs::PlayerRuntime::IsValid(victim))
        return;
    if (!ecs::PlayerRuntime::IsPC(killer))
        return;

    if (!(ecs::PlayerRuntime::IsMonster(victim) || ecs::PlayerRuntime::IsStone(victim)))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(victim);
    if (!IsEasterDungeonMap(idx))
        return;

    const entt::entity d = CDungeonManager::instance().FindByMapIndex(idx);
    if (d == entt::null)
        return;

    const uint32_t vnum = ecs::PlayerRuntime::GetRaceNum(victim);
    const int32_t floor = DungeonSystem::GetFlag(d, kFlagFloor);

    // ---------------- Floor 1: stones countdown -> floor2 10 mp kesleltetessel ----------------
    if (vnum == kFloor1StoneVnum && floor == 1)
    {
        int32_t s = DungeonSystem::GetFlag(d, kFlagStep) - 1;
        if (s < 0)
            s = 0;
        DungeonSystem::SetFlag(d, kFlagStep, s);

        ChatToMap(idx, "Husvet: Hatralevo kov: %d", s);

        if (s == 0)
        {
            if (DungeonSystem::GetFlag(d, kFlagF1ToF2) == 0)
            {
                DungeonSystem::SetFlag(d, kFlagF1ToF2, 1);
                ChatToMap(idx, "Husvet: Kesz! 10 mp mulva indul a 2. emelet.");
                s_easter.ScheduleToFloor2(d, 10);
            }
        }
        return;
    }

    // ---------------- Floor 2: settle-check (delay) + task progress info ----------------
    if (floor == 2 && (vnum == kFloor2MetinVnum || vnum == kFloor2MobVnum))
    {
        // progress info (killernek)
        int metins = CountMobVnumOnMap(idx, kFloor2MetinVnum);
        int mobs = CountMobVnumOnMap(idx, kFloor2MobVnum);

        //ChatToChar(killer, "Easter: Metins left: %d, monsters left: %d", metins, mobs);

        DungeonSystem::SetFlag(d, kFlagF2Retry, 0);
        s_easter.ScheduleCheckFloor2(d, 1);
        return;
    }

    // ---------------- Boss ----------------
    if (vnum == kBossVnum && floor == 3)
    {
        s_easter.Complete(d);
        return;
    }
}

bool CEasterDungeon::OnClickNpc(entt::entity character)
{
    if(TypedDungeonEntryPending(character))return true;
    if (!ecs::PlayerRuntime::IsPC(character))
        return false;

    if (!ecs::PlayerRuntime::CanWarp(character))
        return true;

    const int32_t mapIdx = ecs::PlayerRuntime::GetMapIndex(character);

    // If clicked inside the dungeon while run is active -> exit to saved location.
    if (IsEasterDungeonMap(mapIdx))
    {
        const entt::entity cur = CDungeonManager::instance().FindByMapIndex(mapIdx);
        if (cur != entt::null && DungeonSystem::GetFlag(cur, kFlagCompleted) == 0)
        {
            ecs::MovementSystem::ExitToSavedLocation(character);
            return true;
        }
        // completed -> allow starting a new run from the same NPC
    }

    const time_t now = get_global_time();

    // Rejoin flow
    const int32_t rejoinUntil = ecs::QuestSystem::GetFlag(character, "easter_dungeon.disconnect");
    if (rejoinUntil > now)
    {
        const int32_t rejoinIdx = ecs::QuestSystem::GetFlag(character, "easter_dungeon.idx");
        const int32_t rejoinCh = ecs::QuestSystem::GetFlag(character, "easter_dungeon.ch");

        if (rejoinIdx >= kPrivateMin && rejoinIdx < kPrivateMax)
        {
            if (rejoinCh != 0 && rejoinCh != (int32_t)g_bChannel)
            {
                ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "You were in Easter Dungeon on a different channel. Channel: %d", rejoinCh);
                return true;
            }

            const entt::entity d = CDungeonManager::instance().FindByMapIndex(rejoinIdx);
            if (d != entt::null && DungeonSystem::GetFlag(d, kFlagCompleted) == 0)
            {
                ecs::MovementSystem::SaveExitLocation(character);
                const bool firstFloor = DungeonSystem::GetFlag(d, kFlagFloor) <= 1;
                ecs::MovementSystem::WarpSet(character, (firstFloor ? kEnterX : kFloor2X) * 100,
                    (firstFloor ? kEnterY : kFloor2Y) * 100, rejoinIdx);
                return true;
            }
        }
    }

    // Level check
    if (kMinLevel > 0 && ecs::PointSystem::GetLevel(character) < kMinLevel)
    {
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Easter: minimum level is %d.", kMinLevel);
        return true;
    }
    if (kMaxLevel > 0 && ecs::PointSystem::GetLevel(character) > kMaxLevel)
    {
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Easter: maximum level is %d.", kMaxLevel);
        return true;
    }

    // Cooldown
    const int32_t cdUntil = ecs::QuestSystem::GetFlag(character, "easter_dungeon.cooldown");
    if (cdUntil > now)
    {
        const int32_t remain = cdUntil - now;
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Easter: you must wait %d seconds.", remain);
        return true;
    }

    const entt::entity party = ecs::SocialSystem::GetParty(character);
    if (party != entt::null && PartySystem::GetLeaderPID(party) != ecs::PlayerRuntime::GetPlayerID(character))
    {
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Only the party leader can start Easter Dungeon.");
        return true;
    }

    // Party level check: everyone who will enter must meet level requirement (same map as leader)
    if (party != entt::null)
    {
        bool ok = true;
        const char* badName = nullptr;
        int32_t badLevel = 0;

        ForEachPcOnMap(ecs::PlayerRuntime::GetMapIndex(character), [&](entt::entity m){
            if (!ok || !ecs::PlayerRuntime::IsPC(m) || ecs::SocialSystem::GetParty(m) != party)
                return;

            if ((kMinLevel > 0 && ecs::PointSystem::GetLevel(m) < kMinLevel) || (kMaxLevel > 0 && ecs::PointSystem::GetLevel(m) > kMaxLevel))
            {
                ok = false;
                badName = ecs::PlayerRuntime::GetName(m).data();
                badLevel = ecs::PointSystem::GetLevel(m);
                return;
            }
        });

        if (!ok)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "%s has an invalid level (Lv%d). Required: %d-%d.", badName ? badName : "A party member", badLevel, kMinLevel, kMaxLevel);
            return true;
        }
    }

    // Party cooldown: everyone must be off cooldown
    if (party != entt::null)
    {
        FCooldownCheck f(now, "easter_dungeon.cooldown");
        ForEachPcOnMap(ecs::PlayerRuntime::GetMapIndex(character), [&](entt::entity m){
            if (!ecs::PlayerRuntime::IsPC(m) || ecs::SocialSystem::GetParty(m) != party)
                return;
            f(m);
        });
if (!f.ok)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "%s is still on cooldown (%d seconds).", f.name ? f.name : "valaki", f.remain);
            return true;
        }
    }

    constexpr const char* entryItemName = "Empty basket";

    // Entry item check
    if (party == entt::null)
    {
        if (TypedDungeonTicketCount(character, kEntryTicketCode) < 1)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Easter: required to enter: %s (x1).", entryItemName);
            return true;
        }
    }
    else
    {
        FEntryItemCheck it;
        ForEachPcOnMap(ecs::PlayerRuntime::GetMapIndex(character), [&](entt::entity m){
            if (!ecs::PlayerRuntime::IsPC(m) || ecs::SocialSystem::GetParty(m) != party)
                return;
            it(m);
        });
if (!it.ok)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "%s doesn't have the entry item: %s (x1).",
                it.name ? it.name : "valaki", entryItemName);
            return true;
        }
    }

    // Create dungeon instance
    auto prepare=[=]() -> std::optional<TypedDungeonEntryPlan> {
    const entt::entity d = CDungeonManager::instance().Create(kEasterOriginalMap);
    if (d == entt::null)
    {
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Easter: failed to create the dungeon.");
        return std::nullopt;
    }

    // Initialize dungeon flags
    DungeonSystem::SetFlag(d, kFlagFloor, 0);
    DungeonSystem::SetFlag(d, kFlagCompleted, 0);
    DungeonSystem::SetFlag(d, kFlagStep, 0);
    DungeonSystem::SetFlag(d, kFlagBossVid, 0);
    DungeonSystem::SetFlag(d, kFlagIsParty, party != entt::null ? 1 : 0);
    DungeonSystem::SetFlag(d, kFlagLeaderPid, (int32_t)ecs::PlayerRuntime::GetPlayerID(character));
    DungeonSystem::SetFlag(d, kFlagF2Retry, 0);
    DungeonSystem::SetFlag(d, kFlagF1ToF2, 0);

        TypedDungeonEntryPlan plan;plan.dungeon=d;plan.cancel=[d]{CancelTypedDungeonPreflight(d);};plan.publish=[=]{
    // The entry transaction has already spent the tickets.
    auto applyMember = [&](entt::entity m){
            if (!ecs::PlayerRuntime::IsPC(m))
                return;

            ecs::QuestSystem::SetFlag(m, "easter_dungeon.disconnect", 0);
            ecs::QuestSystem::SetFlag(m, "easter_dungeon.idx", DungeonSystem::GetMapIndex(d));
            ecs::QuestSystem::SetFlag(m, "easter_dungeon.ch", (int32_t)g_bChannel);
            ecs::QuestSystem::SetFlag(m, "easter_dungeon.enter_time", now);
        };

    if (party == entt::null)
    {
        applyMember(character);
        DungeonSystem::Join_Coords(d, character, kEnterX, kEnterY, kEasterOriginalMap);
    }
    else
    {
        ForEachPcOnMap(ecs::PlayerRuntime::GetMapIndex(character), [&](entt::entity m){
            if (!ecs::PlayerRuntime::IsPC(m) || ecs::SocialSystem::GetParty(m) != party)
                return;
            applyMember(m);
        });
        DungeonSystem::JoinParty_Coords(d, party, kEnterX, kEnterY, ecs::PlayerRuntime::GetMapIndex(character));
    }

    // Small hint right after enter
    ChatToChar(character, "Easter: The dungeon is starting. Please wait 1 second...");

    // Start floor1 after short delay
    // OnPlayerLogin starts preparation after the first member reaches GAME.
        };return plan;
    };
    if (!BeginTypedDungeonEntry(character,"dungeon.easter.entry",kEntryTicketCode,1,[](entt::entity pc){const auto level=ecs::PointSystem::GetLevel(pc);return (kMinLevel==0 || level>=kMinLevel) && (kMaxLevel==0 || level<=kMaxLevel) && ecs::QuestSystem::GetFlag(pc,"easter_dungeon.cooldown")<=get_global_time();},prepare))
        ecs::ChatSystem::Send(character,CHAT_TYPE_INFO,"A teljes csapatnak készen kell állnia, és a belépőnek a hátizsákban kell lennie.");
    return true;
}

