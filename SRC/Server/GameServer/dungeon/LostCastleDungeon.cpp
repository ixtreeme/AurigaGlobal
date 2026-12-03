// LostCastleDungeon.cpp
#include "stdafx.h"
#include "../ecs/services/MapLocationService.hpp"
#include "../ecs/SpatialHelpers.hpp"
#include "../item/TypedDungeonEntry.hpp"
#include "../item/TypedDungeonActions.hpp"
#include "../item/TypedDungeonItems.hpp"
#include "../item/TypedLoot.hpp"
#include "../item/TypedCostumes.hpp"
#include "../item/TypedEquipment.hpp"
#include "../ecs/systems/AISystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include <Core/Logging.hpp>
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/SkillSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/systems/QuestSystem.hpp"
#include "LostCastleDungeon.h"
#include "LostCastleCloneState.hpp"
#include "../ecs/services/DungeonActivityService.hpp"
#include "LostCastleLayout.hpp"
#include "LostCastleTerrain.hpp"
#include "JsonFile.h"
#include "../mission_pass/MissionPassEvents.hpp"

#include <nlohmann/json.hpp>

#include <unordered_map>
#include <vector>
#include <string>
#include <functional>
#include <cstdarg>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <utility>

#include "char_interface.hpp"
#include "char_manager.h"
#include "config.h"
#include "desc.h"
#include "party.h"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/map/SectorCoordinates.hpp"
#include "dungeon.h"
#include "packet.h"
#include "log.h"
#include "../ecs/Registry.hpp"
#include "../ecs/EntityFactory.hpp"
#include "mob_manager.h"
#include "pvp.h"
#include "battle.h"
#include "skill.h"
#include "motion.h"
#include "../ecs/CharacterAccessors.hpp"
namespace
{
#define STR_MULTIPLE 50 //player statja szorozva ennyivel lesz a klon statja (HP/SP/DMG/STAT),
    // ---------------- CONFIG ----------------
    constexpr int32_t  kOriginalMap = LostCastleLayout::MapIndex;
    constexpr int32_t  kPrivateMin = LostCastleLayout::PrivateMin;
    constexpr int32_t  kPrivateMax = LostCastleLayout::PrivateMax;

    constexpr uint32_t kEntryNpcVnum = 20021;
    constexpr int32_t kLobbyMap = LostCastleLayout::LobbyMap;
    constexpr int32_t kLobbyX = LostCastleLayout::EntranceGuard.x;
    constexpr int32_t kLobbyY = LostCastleLayout::EntranceGuard.y;
    constexpr std::string_view kEntryTicketCode = "material.arpa";

    constexpr int32_t  kMinLevel = LostCastleLayout::MinimumLevel;
    constexpr int32_t  kMaxLevel = LostCastleLayout::MaximumLevel;

    // Floor1
    constexpr uint32_t kMetinVnum = 8001;
    constexpr int32_t  kFloor1TimeSec = 600;
    constexpr int32_t  kFloor1MetinCount = 2;

    // Spawn metins around the LOCAL entry to avoid invalid coords
    constexpr int32_t  kMetinRadiusX = 350;
    constexpr int32_t  kMetinRadiusY = 350;

    // Floor2
    constexpr uint32_t kStatueVnum = 20433;
    constexpr int32_t  kFloor2TimeSec = 180;
    constexpr const char* kFloor2Regen = "data/dungeon/elveszett_kastely/floor2.json";

    // Floor3
    constexpr uint32_t kCloneBaseMobVnum = 136;
    constexpr int32_t  kFloor3CenterX = LostCastleLayout::Entrance.x;
    constexpr int32_t  kFloor3CenterY = LostCastleLayout::Entrance.y;

    // Floor4
    constexpr const char* kFloor4Regen = "data/dungeon/elveszett_kastely/floor4.json";
    constexpr uint32_t kTotemVnum = 9298;
    constexpr int32_t  kTileDropChancePct = 3;
    constexpr int32_t  kTileStages = static_cast<int32_t>(LostCastleLayout::Tiles.size());

    // Dungeon flags
    constexpr const char* kFlagFloor = "lc_floor";
    constexpr const char* kFlagWasCompleted = "lc_done";
    constexpr const char* kFlagCorrectMetin = "lc_metin_vid";
    constexpr const char* kFlagStatueVid = "lc_statue_vid";
    constexpr const char* kFlagKeyMask = "lc_key_mask";
    constexpr const char* kFlagNextKeyDrop = "lc_next_key_drop";
    constexpr const char* kFlagTotemVid = "lc_totem_vid";
    constexpr const char* kFlagTileStage = "lc_tile_stage";
    constexpr const char* kFlagClonesRemain = "lc_clones_remain";
    constexpr const char* kFlagExitVid = "lc_exit_vid";

    // Rejoin quest flags (per character)
    constexpr const char* kQfDisconnect = "lostcastle.disconnect";
    constexpr const char* kQfIdx = "lostcastle.idx";
    constexpr const char* kQfCh = "lostcastle.ch";

    constexpr int32_t kRejoinSeconds = 300;

    inline bool IsInRange(int32_t v, int32_t lo, int32_t hi) { return v >= lo && v < hi; }

    constexpr int32_t kMetinPos[][2] = {
        { 300, 120 }, { 320, 150 }, { 340, 180 }, { 360, 210 },
        { 380, 240 }, { 400, 270 }, { 420, 300 }, { 440, 330 },
    };

    constexpr int32_t kMetinPosCount = (int32_t)(sizeof(kMetinPos) / sizeof(kMetinPos[0]));

    bool CastleRegensFit(const char* path, int width, int height)
    {
        nlohmann::json document;
        if (!JsonFile::Load(path, document) || !document.contains("regens"))
            return false;

        const auto& regens = document["regens"];
        if (!regens.is_array() || regens.empty())
            return false;

        for (const auto& row : regens)
        {
            if (!row.is_object())
                return false;
            const auto coordinate = [&](const char* field) {
                const auto position = row.find(field);
                return position != row.end() && position->is_number_integer()
                    ? position->get<std::int64_t>() : -1;
            };
            const auto x = coordinate("x"), y = coordinate("y");
            const auto rx = coordinate("range_x"), ry = coordinate("range_y");
            if (rx < 0 || ry < 0 || x < rx || y < ry
                || x >= width || y >= height || rx >= width - x || ry >= height - y)
                return false;
        }
        return true;
    }

    bool CastleLayoutAvailable(int32_t mapIndex)
    {
        auto& maps = ecs::MapWorld::instance();
        const auto* map = maps.MapRuntime().GeometryOf(mapIndex);
        if (!map)
            return false;

        const auto& bounds = *map;
        const int width = bounds.width / 100;
        const int height = bounds.height / 100;
        if (width != LostCastleLayout::MapWidth || height != LostCastleLayout::MapHeight
            || !LostCastleLayout::Fits(width, height) || !CastleRegensFit(kFloor2Regen, width, height)
            || !CastleRegensFit(kFloor4Regen, width, height))
            return false;

        const auto movable = [&](LostCastleLayout::Point point) {
            return ecs::map_location::IsMovable(mapIndex, bounds.baseX + point.x * 100, bounds.baseY + point.y * 100);
        };
        for (const auto point : {LostCastleLayout::Entrance, LostCastleLayout::KeyRoomEntrance,
                LostCastleLayout::Statue, LostCastleLayout::TileRoomEntrance, LostCastleLayout::Totem})
            if (!movable(point))
                return false;

        for (int i = 0; i < kFloor1MetinCount; ++i)
            if (!movable({kMetinPos[i][0], kMetinPos[i][1]}))
                return false;

        // The temporary tiles may only cover initially free cells. Otherwise
        // opening one would remove collision belonging to the base map.
        for (const auto& tile : LostCastleLayout::Tiles)
            for (int y = tile.start.y * 100; y < tile.end.y * 100; y += ecs::map::CellSize)
                for (int x = tile.start.x * 100; x < tile.end.x * 100; x += ecs::map::CellSize)
                    if (!ecs::map_location::IsMovable(mapIndex, bounds.baseX + x, bounds.baseY + y))
                        return false;
        return true;
    }

    void JumpToRoom(entt::entity dungeon, int32_t mapIndex, LostCastleLayout::Point local)
    {
        const auto* map = ecs::MapWorld::instance().MapRuntime().GeometryOf(mapIndex);
        if (!map)
            return;
        const auto world = LostCastleLayout::WorldCell(local, map->baseX, map->baseY);
        DungeonSystem::JumpAll(dungeon, mapIndex, world.x, world.y);
    }

    inline void ForEachPcOnMap(int32_t mapIndex, const std::function<void(entt::entity)>& fn)
    {
        const auto map = ecs::MapWorld::instance().MapRuntime().Find(mapIndex);
        if (!map || ecs::MapWorld::instance().MapRuntime().IsDraining(map)) return;
        const auto dungeon = CDungeonManager::instance().FindByMapIndex(mapIndex);
        if (dungeon != entt::null) {
            if (ecs::DungeonMapCurrent(dungeon,map)) ecs::ForEachDungeonPC(dungeon,fn);
            return;
        }
        ecs::ForEachInMap(g_registry,map,[&](entt::entity actor) {
            const auto& maps=ecs::MapWorld::instance().MapRuntime();
            if(maps.Valid(map)&&!maps.IsDraining(map)&&ecs::IsCharacter(actor)&&ecs::PlayerRuntime::IsPC(actor)) fn(actor);
        });
    }

    inline void BigNoticeMap(int32_t mapIndex, const char* fmt, ...)
    {
        char buf[CHAT_MAX_LEN + 64];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);

        ForEachPcOnMap(mapIndex, [&](entt::entity pc){
            if (ecs::PlayerRuntime::IsValid(pc))
                ecs::ChatSystem::Send(pc, CHAT_TYPE_BIG_NOTICE, "%s", buf);
            });
    }

    inline void SendCommandMap(int32_t mapIndex, const char* fmt, ...)
    {
        char buf[CHAT_MAX_LEN + 64];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);

        ForEachPcOnMap(mapIndex, [&](entt::entity pc){
            if (ecs::PlayerRuntime::GetDesc(pc))
                ecs::ChatSystem::Send(pc, CHAT_TYPE_COMMAND, "%s", buf);
            });
    }

    bool DropCastleItem(entt::entity victim, entt::entity claimant, auriga::item::DungeonUseRole role)
    {
        const auto key = FindTypedDungeonUseKey(role);
        if (!key)
        {
            LOG_ERROR("Lost Castle: typed objective item {} is missing from the catalog", static_cast<unsigned>(role));
            return false;
        }

        namespace Player = ecs::PlayerRuntime;
        return DropTypedLoot({*key, 0, 1}, Player::GetMapIndex(victim),
            Player::GetX(victim), Player::GetY(victim),
            Player::GetZ(victim), claimant, 180000);
    }

    bool ApplyBlockRect(ecs::map::MapHandle source, const LostCastleLayout::Tile& tile, bool block)
    {
        return LostCastleTerrain::ApplyBlockRect(ecs::MapWorld::instance().MapRuntime(), source, tile, block);
    }

    bool InstallCastleWalls(ecs::map::MapHandle source)
    {
        using namespace LostCastleLayout;
        std::vector<int> xs{0, MapWidth}, ys{0, MapHeight};
        for (const auto& room : Rooms)
        {
            xs.insert(xs.end(), {room.start.x, room.end.x});
            ys.insert(ys.end(), {room.start.y, room.end.y});
        }
        const auto order = [](auto& edges) {
            std::sort(edges.begin(), edges.end());
            edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        };
        order(xs);
        order(ys);
        for (std::size_t y = 1; y < ys.size(); ++y)
            for (std::size_t x = 1; x < xs.size(); ++x)
            {
                const Point start{xs[x - 1], ys[y - 1]};
                if (!Walkable(start) && !ApplyBlockRect(source, {start, {xs[x], ys[y]}}, true))
                    return false;
            }
        return std::ranges::all_of(Tiles, [=](const Tile& tile) {
            return ApplyBlockRect(source, tile, true);
        });
    }

    const ecs::LostCastleCloneState* CloneState(entt::entity actor);
    // ---------------- LostCastle clone helpers (anim + move + timed hit) ----------------
    inline int64_t ClampMul10(int64_t v)
    {
        // sanity: do not overflow (and keep within int32-ish ranges where some code still casts)
        const int64_t maxV = 2000000000LL;
        if (v > maxV) return maxV;
        if (v < -maxV) return -maxV;
        return v;
    }

    inline void MulPoint10(entt::entity ch, uint8_t pt)
    {
        if (!ecs::IsCharacter(ch))
            return;
        const int64_t v = ecs::PointSystem::Get(ch, pt);
        const int64_t nv = ClampMul10(v * STR_MULTIPLE);
        ecs::PointSystem::SetReal(ch, pt, nv);
        ecs::PointSystem::Set(ch, pt, nv);
    }

    inline uint32_t CalcMeleeHitDelayMs(entt::entity ch, uint16_t motionIndex)
    {
        if (!ecs::IsCharacter(ch))
            return 220;

        const uint32_t mode = ecs::MovementSystem::GetMotionMode(ch);
        const float durSec = CMotionManager::instance().GetMotionDuration(ecs::PlayerRuntime::GetRaceNum(ch), MAKE_MOTION_KEY(mode, motionIndex));
        uint32_t durMs = (durSec > 0.01f) ? (uint32_t)(durSec * 1000.0f) : 650;

        // Hit generally lands early-mid swing
        uint32_t hit = (durMs * 35) / 100;
        if (hit < 140) hit = 140;
        if (hit > 380) hit = 380;
        return hit;
    }

    inline uint32_t CalcAttackIntervalMs(entt::entity ch)
    {
        if (!ecs::IsCharacter(ch))
            return 700;

        // ATT_SPEED is typically 0..200
        const int as = ecs::PointSystem::GetLimitPoint(ch, POINT_ATT_SPEED);
        int interval = 900 - as * 3;
        if (interval < 350) interval = 350;
        if (interval > 900) interval = 900;
        return (uint32_t)interval;
    }


    void CopyCloneEquipment(entt::entity clone, entt::entity source)
    {
        namespace Player = ecs::PlayerRuntime;
        Player::SetPart(clone, PART_HAIR, Player::GetPart(source, PART_HAIR));
        CopyTypedCostumeAppearance(clone, source);

        if (const auto* stats = TypedEquipmentView(source); stats && stats->weapon)
            g_registry.emplace<ecs::ClonedWeaponStats>(
                clone, *stats->weapon, stats->flat.physicalAttackRaw, stats->flat.magicalAttackRaw);
    }

    inline void LostCastleCloneStartMove(entt::entity cloneEntity, int32_t tx, int32_t ty, uint32_t now)
    {
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity))
            return;

        if (ecs::PlayerRuntime::GetX(cloneEntity) == tx && ecs::PlayerRuntime::GetY(cloneEntity) == ty)
            return;

        AISystem::StartStateMachine(cloneEntity, 1);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;
        ecs::MovementSystem::SetWalkingWithMonsterLog(cloneEntity, false);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;
        ecs::MovementSystem::SetRotationToXY(cloneEntity, tx, ty);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;
        ecs::MovementSystem::Goto(cloneEntity, tx, ty);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;

        // server-controlled chars need explicit MOVE packets
        ecs::MovementSystem::SendMovePacket(cloneEntity, FUNC_MOVE, 0, tx, ty, ecs::MovementSystem::GetCurrentMoveDuration(cloneEntity), now);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;
    }

    inline void LostCastleCloneBroadcastMelee(entt::entity cloneEntity, entt::entity targetEntity, uint8_t motionIndex, uint32_t now)
    {
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity) || !ecs::IsCharacter(targetEntity))
            return;

        ecs::MovementSystem::SetRotationToXY(cloneEntity,
            ecs::PlayerRuntime::GetX(targetEntity), ecs::PlayerRuntime::GetY(targetEntity));
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity) || !ecs::IsCharacter(targetEntity)) return;
        ecs::MovementSystem::Stop(cloneEntity);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;

        // PC swing is broadcast as FUNC_COMBO with motion index (13..21)
        ecs::MovementSystem::SendMovePacket(cloneEntity, FUNC_COMBO, motionIndex, ecs::PlayerRuntime::GetX(cloneEntity), ecs::PlayerRuntime::GetY(cloneEntity), 0, now);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;
        ecs::MovementSystem::OnMove(cloneEntity, true);
    }

    inline void LostCastleCloneBroadcastSkill(entt::entity cloneEntity, entt::entity targetEntity, uint8_t skillVnum, uint32_t now)
    {
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity) || !ecs::IsCharacter(targetEntity))
            return;

        ecs::MovementSystem::SetRotationToXY(cloneEntity,
            ecs::PlayerRuntime::GetX(targetEntity), ecs::PlayerRuntime::GetY(targetEntity));
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity) || !ecs::IsCharacter(targetEntity)) return;
        ecs::MovementSystem::Stop(cloneEntity);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;

        // Skills are broadcast as FUNC_SKILL|skillVnum (see input_main.cpp)
        const uint8_t func = (uint8_t)(FUNC_SKILL | (skillVnum & 0x7F));
        ecs::MovementSystem::SendMovePacket(cloneEntity, func, 0, ecs::PlayerRuntime::GetX(cloneEntity), ecs::PlayerRuntime::GetY(cloneEntity), 0, now);
        if (!ecs::IsCharacter(cloneEntity) || !CloneState(cloneEntity)) return;
        ecs::MovementSystem::OnMove(cloneEntity, true);
    }

}

// ---------------- Events + impl ----------------
namespace
{
    constexpr uint32_t kCastleTimerSlot=0x1900,kCastleCloneSlot=0x1901,kCastleTestSlot=0x1902;
    int64_t lostcastle_timer_event(ecs::activity::Handle,const ecs::activity::Payload&);
    int64_t lostcastle_clone_ai_event(ecs::activity::Handle,const ecs::activity::Payload&);
    const ecs::LostCastleCloneState* CloneState(entt::entity actor) {
        return LostCastleClones::Current(g_registry,actor,ecs::MapWorld::instance().MapRuntime(),
            [](entt::entity dungeon,ecs::map::MapHandle map){return ecs::DungeonMapCurrent(dungeon,map);});
    }
    bool CurrentCloneTask(ecs::activity::Handle handle,const ecs::activity::Payload& payload) {
        if(!ecs::MapWorld::instance().Activities().Valid(handle))return false;
        if(payload.kind==kCastleCloneSlot)return ecs::IsDungeonActivityCurrent(handle,payload);
        const auto* group=g_registry.valid(payload.owner)?g_registry.try_get<ecs::LostCastleCloneGroup>(payload.owner):nullptr;
        return group&&group->activity==handle&&group->map==payload.map&&ecs::MapWorld::instance().MapRuntime().Valid(payload.map)&&!ecs::MapWorld::instance().MapRuntime().IsDraining(payload.map);
    }
    void FinishCloneGroup(ecs::activity::Handle handle,const ecs::activity::Payload& payload) {
        const auto* group=g_registry.valid(payload.owner)?g_registry.try_get<ecs::LostCastleCloneGroup>(payload.owner):nullptr;
        if(group&&group->activity==handle)g_registry.destroy(payload.owner);
    }
    std::vector<entt::entity> ClonesOnMap(int32_t index) {
        std::vector<entt::entity> result;
        for(auto [actor,state]:g_registry.view<const ecs::LostCastleCloneState>().each())if(state.mapIndex==index)result.push_back(actor);
        return result;
    }
    class CLostCastleDungeonImpl {
    public:
        void CancelTimer(int32_t index) {ecs::CancelDungeonActivity(CDungeonManager::instance().FindByMapIndex(index),kCastleTimerSlot);}
        void CancelCloneAI(int32_t index) {
            ecs::CancelDungeonActivity(CDungeonManager::instance().FindByMapIndex(index),kCastleCloneSlot);
            const auto map=ecs::MapWorld::instance().MapRuntime().Find(index);std::vector<ecs::activity::Handle> activities;
            for(auto [owner,group]:g_registry.view<const ecs::LostCastleCloneGroup>().each())if(group.map==map)activities.push_back(group.activity);
            for(auto activity:activities)ecs::MapWorld::instance().Activities().Cancel(activity);
        }
        void ScheduleCloneAI(int32_t index) {
            const auto map=ecs::MapWorld::instance().MapRuntime().Find(index);
            if(!map||ecs::MapWorld::instance().MapRuntime().IsDraining(map))return;
            const int tick=std::max(1,PASSES_PER_SEC(1)/10);const auto dungeon=CDungeonManager::instance().FindByMapIndex(index);
            if(dungeon!=entt::null) {
                const auto* slots=g_registry.try_get<ecs::DungeonActivitySlots>(dungeon);
                if(slots)if(const auto found=slots->values.find(kCastleCloneSlot);found!=slots->values.end()&&ecs::MapWorld::instance().Activities().Valid(found->second))return;
                ecs::ScheduleDungeonActivity(dungeon,kCastleCloneSlot,tick,lostcastle_clone_ai_event);return;
            }
            for(auto [owner,group]:g_registry.view<const ecs::LostCastleCloneGroup>().each())if(group.map==map&&ecs::MapWorld::instance().Activities().Valid(group.activity))return;
            const auto owner=g_registry.create();g_registry.emplace<ecs::LostCastleCloneGroup>(owner,map);
            ecs::activity::Payload payload;payload.map=map;payload.owner=owner;payload.kind=kCastleTestSlot;
            try {
                const auto activity=ecs::MapWorld::instance().Activities().Schedule(payload,ecs::MapActivityDeadline(tick),lostcastle_clone_ai_event,FinishCloneGroup);
                g_registry.get<ecs::LostCastleCloneGroup>(owner).activity=activity;
            } catch(...) {if(g_registry.valid(owner))g_registry.destroy(owner);throw;}
        }
        void ClearClonesOnMap(int32_t index) {
            const auto clones=ClonesOnMap(index);
            for(auto actor:clones)if(g_registry.valid(actor)&&g_registry.all_of<ecs::LostCastleCloneState>(actor)) {
                g_registry.remove<ecs::LostCastleCloneState>(actor);
                if(ecs::IsCharacter(actor))CHARACTER_MANAGER::instance().DestroyCharacter(actor);
            }
        }

        void ClearDungeon(int32_t mapIndex)
        {
            const auto d=CDungeonManager::instance().FindByMapIndex(mapIndex);
            if(!DungeonSystem::IsValid(d))return;
            const auto map=DungeonSystem::Find(d)->mapHandle;
            CancelTimer(mapIndex); CancelCloneAI(mapIndex); ClearClonesOnMap(mapIndex);
            if(!ecs::DungeonMapCurrent(d,map))return;
            DungeonSystem::SetFlag(d,kFlagWasCompleted,1);
            DungeonSystem::KillAll(d);
            if(!ecs::DungeonMapCurrent(d,map))return;
            DungeonSystem::ClearRegen(d);
            if(DungeonSystem::GetFlag(d,kFlagFloor)==4) {
                const auto opened=std::clamp(DungeonSystem::GetFlag(d,kFlagTileStage),0,kTileStages);
                for(int i=opened;i<kTileStages&&ecs::DungeonMapCurrent(d,map);++i)
                    ApplyBlockRect(map,LostCastleLayout::Tiles[i],false);
            }
            if(ecs::DungeonMapCurrent(d,map))DungeonSystem::ExitAllLobby(d,1);
        }

        void ScheduleTimer(entt::entity dungeon,int32_t seconds,int32_t floor) {
            ecs::ScheduleDungeonActivity(dungeon,kCastleTimerSlot,PASSES_PER_SEC(10),lostcastle_timer_event,{seconds,floor});
        }

        void StartFloor1(int32_t mapIndex)
        {
            const entt::entity d = CDungeonManager::instance().FindByMapIndex(mapIndex);
            if (!DungeonSystem::IsValid(d)) return;
            const auto dungeonMap=DungeonSystem::Find(d)->mapHandle;

            DungeonSystem::SetFlag(d, kFlagFloor, 1);
            DungeonSystem::SetFlag(d, kFlagCorrectMetin, 0);

            std::vector<uint32_t> spawnedVids;
            spawnedVids.reserve(kFloor1MetinCount);

            for (int i = 0; i < kFloor1MetinCount && ecs::DungeonMapCurrent(d,dungeonMap); ++i)
            {
                const int idx = i % kMetinPosCount;
                const int32_t x = kMetinPos[idx][0];
                const int32_t y = kMetinPos[idx][1];

                const entt::entity metin = DungeonSystem::SpawnMob(d, (int32_t)kMetinVnum, x, y);
                if (metin == entt::null)
                {
                    LOG_ERROR("[LostCastle] metin spawn fail: vnum={} map={} x={} y={} (i={} idx={})", (unsigned)kMetinVnum, mapIndex, x, y, i, idx);
                    continue;
                }

		spawnedVids.push_back(ecs::PlayerRuntime::GetPacketVID(metin));
            }

            if (spawnedVids.empty())
            {
                LOG_ERROR("[LostCastle] failed to spawn any metins (fixed positions). map={}", mapIndex);
                return;
            }

            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
            const uint32_t correctVid = spawnedVids[number(0, (int)spawnedVids.size() - 1)];
            DungeonSystem::SetFlag(d, kFlagCorrectMetin, (int32_t)correctVid);

            BigNoticeMap(mapIndex, "Elveszett Kastely: %d mp marad meg a megfelelõ metinkõ megtalalasara!", kFloor1TimeSec);
            if(ecs::DungeonMapCurrent(d,dungeonMap))ScheduleTimer(d, kFloor1TimeSec, 1);
        }



        //    DungeonSystem::SetFlag(d, kFlagFloor, 1);
        //    DungeonSystem::SetFlag(d, kFlagCorrectMetin, 0);

        //    std::vector<uint32_t> spawnedVids;
        //    spawnedVids.reserve(kFloor1MetinCount);


        //    int32_t attempts = 0;
        //        ++attempts;

        //        spawnedVids.push_back(ecs::PlayerRuntime::GetPacketVID(metin));
        //        "[LostCastle] failed to spawn any metins map=%d localRect=(%d,%d)-(%d,%d)", mapIndex, minX, minY, maxX, maxY);
        //    DungeonSystem::SetFlag(d, kFlagCorrectMetin, (int32_t)correctVid);

        //    if(ecs::DungeonMapCurrent(d,dungeonMap))ScheduleTimer(d, kFloor1TimeSec, 1);
        //}

        void StartFloor2(int32_t mapIndex)
        {
            const entt::entity d = CDungeonManager::instance().FindByMapIndex(mapIndex);
            if (!DungeonSystem::IsValid(d)) return;
            const auto dungeonMap=DungeonSystem::Find(d)->mapHandle;

            CancelTimer(mapIndex);
            CancelCloneAI(mapIndex);
            ClearClonesOnMap(mapIndex);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;

            DungeonSystem::KillAll(d);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
            DungeonSystem::ClearRegen(d);

            DungeonSystem::SetFlag(d, kFlagFloor, 2);
            DungeonSystem::SetFlag(d, kFlagKeyMask, 0);
            DungeonSystem::SetFlag(d, kFlagNextKeyDrop, 0);
            DungeonSystem::SetFlag(d, kFlagStatueVid, 0);

            JumpToRoom(d, mapIndex, LostCastleLayout::KeyRoomEntrance);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;

            const auto point = LostCastleLayout::Statue;
            const entt::entity statue = DungeonSystem::SpawnMob(d, kStatueVnum, point.x, point.y);
            if (statue != entt::null)
	DungeonSystem::SetFlag(d, kFlagStatueVid, (int32_t)ecs::PlayerRuntime::GetPacketVID(statue));

            DungeonSystem::SpawnRegen(d, kFloor2Regen, true);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;

            BigNoticeMap(mapIndex, "Elveszett Kastely: %d mp van a szobor aktivitasara (5 kulcs)!", kFloor2TimeSec);
            if(ecs::DungeonMapCurrent(d,dungeonMap))ScheduleTimer(d, kFloor2TimeSec, 2);
        }
    void StartFloor3(int32_t mapIndex)
    {
        const entt::entity d = CDungeonManager::instance().FindByMapIndex(mapIndex);
        if (d == entt::null)
            return;

        const auto dungeonMap= DungeonSystem::Find(d)->mapHandle;
        CancelTimer(mapIndex);

        DungeonSystem::KillAll(d);
        if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
        DungeonSystem::ClearRegen(d);

        DungeonSystem::SetFlag(d, kFlagFloor, 3);
        DungeonSystem::SetFlag(d, kFlagClonesRemain, 0);

        JumpToRoom(d, mapIndex, {kFloor3CenterX, kFloor3CenterY});
        if(!ecs::DungeonMapCurrent(d,dungeonMap))return;

        const ecs::map::Geometry* map = ecs::MapWorld::instance().MapRuntime().GeometryOf(mapIndex);
        if (!map)
            return;

        const auto geometry=*map;
        const int32_t baseCellX = geometry.baseX / 100;
        const int32_t baseCellY = geometry.baseY / 100;

        std::vector<entt::entity> members;
        members.reserve(8);
        ecs::ForEachDungeonPC(d, [&](entt::entity pc){
            if (ecs::IsCharacter(pc)) members.push_back(pc); });

        std::sort(members.begin(), members.end(), [](entt::entity a, entt::entity b) {
            return ecs::PlayerRuntime::GetPlayerID(a) < ecs::PlayerRuntime::GetPlayerID(b);
        });

        if (members.empty())
            return;

        // clear old
        CancelCloneAI(mapIndex);
        ClearClonesOnMap(mapIndex);

        int32_t remain = 0;
        constexpr int kMinStep = 2;
        constexpr int kMaxStep = 5;

        for (size_t i = 0; i < members.size(); ++i)
        {
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
            const entt::entity ownerEntity = members[i];
            const entt::entity sourceEntity = members[(i + 1) % members.size()];

            if (!ecs::IsCharacter(ownerEntity) || !ecs::IsCharacter(sourceEntity))
                continue;

            // owner GLOBAL cell -> LOCAL cell (private map uses LOCAL in many APIs)
            const int32_t ox = (ecs::PlayerRuntime::GetX(ownerEntity) / 100) - baseCellX;
            const int32_t oy = (ecs::PlayerRuntime::GetY(ownerEntity) / 100) - baseCellY;

            int32_t sx = ox, sy = oy;
            for (int t = 0; t < 30; ++t)
            {
                int dx = 0, dy = 0;
                switch (number(0, 7))
                {
                    case 0: dx =  1; dy =  0; break;
                    case 1: dx = -1; dy =  0; break;
                    case 2: dx =  0; dy =  1; break;
                    case 3: dx =  0; dy = -1; break;
                    case 4: dx =  1; dy =  1; break;
                    case 5: dx =  1; dy = -1; break;
                    case 6: dx = -1; dy =  1; break;
                    case 7: dx = -1; dy = -1; break;
                }

                const int step = number(kMinStep, kMaxStep);
                sx = ox + dx * step;
                sy = oy + dy * step;

                const int32_t gxTry = geometry.baseX + sx * 100;
                const int32_t gyTry = geometry.baseY + sy * 100;
                if (ecs::MapWorld::instance().SectorAt(mapIndex, gxTry, gyTry))
                    break;
            }

            const int32_t gx = geometry.baseX + sx * 100;
            const int32_t gy = geometry.baseY + sy * 100;

            char evilName[CHARACTER_NAME_MAX_LEN + 1];
            snprintf(evilName, sizeof(evilName), "Gonosz%s", ecs::PlayerRuntime::GetName(sourceEntity).data());

            // FAKE PC (nem mob!) - PID=0, hogy ne keruljon bele PC name/PID map-ekbe
            const entt::entity cloneEntity = CHARACTER_MANAGER::instance().SpawnMobEntity(
                kCloneBaseMobVnum, mapIndex, gx, gy, 0, false, -1, false);

            if (cloneEntity == entt::null)
                continue;

            // Keep monster combat rules and send the player's appearance.
            g_registry.emplace<ecs::LostCastleCloneAppearance>(cloneEntity);
            ecs::PlayerRuntime::SetName(cloneEntity, evilName);
            ecs::PlayerRuntime::SetRace(cloneEntity, static_cast<uint8_t>(g_registry.get<ecs::RaceState>(sourceEntity).baseRace));
            ecs::PlayerRuntime::SetEmpire(cloneEntity, ecs::PlayerRuntime::GetEmpire(sourceEntity));
            CombatSystem::SetPKMode(cloneEntity, PK_MODE_FREE);
            SkillSystem::SetSkillGroup(cloneEntity, SkillSystem::GetSkillGroup(sourceEntity));

            ecs::MovementSystem::SetRotation(cloneEntity, ecs::PlayerRuntime::GetRotation(sourceEntity));

            CopyCloneEquipment(cloneEntity, sourceEntity);

            for (int p = 0; p < POINT_MAX_NUM; ++p)
            {
                ecs::PointSystem::SetReal(cloneEntity, (uint8_t)p, ecs::PointSystem::Get(sourceEntity, (uint8_t)p));
                ecs::PointSystem::Set(cloneEntity, (uint8_t)p, ecs::PointSystem::Get(sourceEntity, (uint8_t)p));
            }

            // 10x erosites (HP/SP/DMG/STAT)
            ecs::PlayerRuntime::SetLevel(cloneEntity, (uint8_t)ecs::PointSystem::GetLevel(sourceEntity));
            ecs::PlayerRuntime::SetMaxHP(cloneEntity, (int64_t)ecs::PointSystem::GetMaxHP(sourceEntity) * STR_MULTIPLE);
            ecs::PlayerRuntime::SetMaxSP(cloneEntity, (int64_t)ecs::PointSystem::GetMaxSP(sourceEntity) * STR_MULTIPLE);
            ecs::PlayerRuntime::SetHP(cloneEntity, (int64_t)ecs::PointSystem::GetMaxHP(sourceEntity) * STR_MULTIPLE);
            ecs::PlayerRuntime::SetSP(cloneEntity, (int64_t)ecs::PointSystem::GetMaxSP(sourceEntity) * STR_MULTIPLE);

            MulPoint10(cloneEntity, POINT_ST);
            MulPoint10(cloneEntity, POINT_HT);
            MulPoint10(cloneEntity, POINT_DX);
            MulPoint10(cloneEntity, POINT_IQ);
            MulPoint10(cloneEntity, POINT_ATT_GRADE);
            MulPoint10(cloneEntity, POINT_DEF_GRADE);
            MulPoint10(cloneEntity, POINT_MAGIC_ATT_GRADE);
            MulPoint10(cloneEntity, POINT_MAGIC_DEF_GRADE);
            MulPoint10(cloneEntity, POINT_WEAPON_MIN);
            MulPoint10(cloneEntity, POINT_WEAPON_MAX);
            CombatSystem::SetKillerMode(cloneEntity, true);

            // Skillek: csak tamado skillek legyenek az AI listaban (<=127 a skill motion packet miatt)
            std::vector<uint8_t> skillList;
            skillList.reserve(32);
            for (uint32_t sv = 1; sv <= 255; ++sv)
            {
                const int lvl = SkillSystem::GetSkillLevel(sourceEntity, sv);
                if (lvl <= 0)
                    continue;

                SkillSystem::SetSkillLevel(cloneEntity, sv, (uint8_t)lvl);

                if (sv > 127)
                    continue;

                CSkillProto* sk = CSkillManager::instance().Get(sv);
                if (!sk)
                    continue;

                if (!IS_SET(sk->dwFlag, SKILL_FLAG_ATTACK))
                    continue;
                if (IS_SET(sk->dwFlag, SKILL_FLAG_SELFONLY) || IS_SET(sk->dwFlag, SKILL_FLAG_TOGGLE))
                    continue;

                skillList.push_back((uint8_t)sv);
            }

            if (!ecs::MovementSystem::Show(cloneEntity, mapIndex, gx, gy, 0))
            {
                CHARACTER_MANAGER::instance().DestroyCharacter(cloneEntity);
                continue;
            }

            // Actor-owned AI state; no retained VID/controller maps.
            if(!ecs::IsCharacter(cloneEntity)||!ecs::IsCharacter(ownerEntity)||!ecs::DungeonMapCurrent(d,dungeonMap))continue;
            ecs::LostCastleCloneState cloneState;
            cloneState.map=dungeonMap;cloneState.mapIndex=mapIndex;cloneState.dungeon=d;
            cloneState.allowedPid=ecs::PlayerRuntime::GetPlayerID(ownerEntity);cloneState.target=ownerEntity;
            cloneState.skills=std::move(skillList);cloneState.nextAction=get_dword_time()+800;
            cloneState.offsetX=static_cast<int16_t>(number(-40,40));cloneState.offsetY=static_cast<int16_t>(number(-40,40));
            g_registry.emplace<ecs::LostCastleCloneState>(cloneEntity,std::move(cloneState));

            ++remain;
        }

        if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
        DungeonSystem::SetFlag(d, kFlagClonesRemain, remain);
        if (remain == 0)
        {
            ClearDungeon(mapIndex);
            return;
        }

        BigNoticeMap(mapIndex, "Elveszett Kastely: Mindenki olje meg a sajat klonjat!");

        // AI tick: mozgas + skill + attack (NO mob state)
        if(ecs::DungeonMapCurrent(d,dungeonMap))ScheduleCloneAI(mapIndex);
    }



        void StartFloor4(int32_t mapIndex)
        {
            const entt::entity d = CDungeonManager::instance().FindByMapIndex(mapIndex);
            if (!DungeonSystem::IsValid(d)) return;
            const auto dungeonMap=DungeonSystem::Find(d)->mapHandle;

            CancelTimer(mapIndex);
            CancelCloneAI(mapIndex);
            ClearClonesOnMap(mapIndex);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;

            DungeonSystem::KillAll(d);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
            DungeonSystem::ClearRegen(d);

            DungeonSystem::SetFlag(d, kFlagFloor, 4);
            DungeonSystem::SetFlag(d, kFlagTileStage, 0);
            DungeonSystem::SetFlag(d, kFlagTotemVid, 0);
            DungeonSystem::SetFlag(d, kFlagExitVid, 0);

            JumpToRoom(d, mapIndex, LostCastleLayout::TileRoomEntrance);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
            DungeonSystem::SpawnRegen(d, kFloor4Regen, false);
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;

            const auto point = LostCastleLayout::Totem;
            const entt::entity totem = DungeonSystem::SpawnMob(d, kTotemVnum, point.x, point.y);
            if (totem != entt::null)
	DungeonSystem::SetFlag(d, kFlagTotemVid, (int32_t)ecs::PlayerRuntime::GetPacketVID(totem));

            SendCommandMap(mapIndex, "lostcastle_tile 0");
            if(!ecs::DungeonMapCurrent(d,dungeonMap))return;
            BigNoticeMap(mapIndex, "Elveszett Kastely: Ork amulett eshet a szörnyekből (3%%). Használd a totem közelében!");
        }

        void OnCloneKilled(entt::entity actor) {
            const auto* current=CloneState(actor);if(!current)return;
            const auto snapshot=*current;g_registry.remove<ecs::LostCastleCloneState>(actor);
            const auto dungeon=snapshot.dungeon;
            if(dungeon==entt::null||!ecs::DungeonMapCurrent(dungeon,snapshot.map))return;
            int32_t remain=DungeonSystem::GetFlag(dungeon,kFlagClonesRemain);
            if(remain>0)--remain;DungeonSystem::SetFlag(dungeon,kFlagClonesRemain,remain);
            if(remain<=0) {
                BigNoticeMap(snapshot.mapIndex,"Elveszett Kastely: Minden klon elpusztult! Kovetkezik a 4. floor.");
                if(ecs::DungeonMapCurrent(dungeon,snapshot.map))StartFloor4(snapshot.mapIndex);
            }
        }

        void SpawnExit(entt::entity dungeon, int32_t mapIndex)
        {
            if (DungeonSystem::GetFlag(dungeon, kFlagExitVid))
                return;

            const auto point = LostCastleLayout::Exit;
            const auto exit = DungeonSystem::SpawnMob(dungeon, kTotemVnum, point.x, point.y);
            if (exit == entt::null)
            {
                LOG_ERROR("Lost Castle: could not spawn the exit totem on map {}", mapIndex);
                return;
            }
            DungeonSystem::SetFlag(dungeon, kFlagExitVid, ecs::PlayerRuntime::GetPacketVID(exit));
            BigNoticeMap(mapIndex, "A híd elkészült. A túloldali totemnél fejezheted be a kazamatát.");
        }

        bool UnlockNextTile(int32_t mapIndex)
        {
            const entt::entity d = CDungeonManager::instance().FindByMapIndex(mapIndex);
            if (!DungeonSystem::IsValid(d))
                return false;
            const auto source = DungeonSystem::Find(d)->mapHandle;
            if (!ecs::DungeonMapCurrent(d, source)) return false;

            int32_t stage = DungeonSystem::GetFlag(d, kFlagTileStage);
            if (stage < 0 || stage >= kTileStages)
                return false;

            if (!ApplyBlockRect(source, LostCastleLayout::Tiles[stage], false) || !ecs::DungeonMapCurrent(d, source))
                return false;

            stage += 1;
            DungeonSystem::SetFlag(d, kFlagTileStage, stage);

            SendCommandMap(mapIndex, "lostcastle_tile %d", stage);
            BigNoticeMap(mapIndex, "Elveszett Kastely: Letettel egy csempet (%d/%d)!", stage, kTileStages);
            if (stage == kTileStages)
                SpawnExit(d, mapIndex);
            return true;
        }

        bool IsClone(uint32_t vid) const {return CloneState(CHARACTER_MANAGER::instance().FindEntity(vid))!=nullptr;}
    };

    static CLostCastleDungeonImpl s_lc;

    int64_t lostcastle_timer_event(ecs::activity::Handle handle,const ecs::activity::Payload& payload) {
        if(!ecs::IsDungeonActivityCurrent(handle,payload))return 0;
        const auto dungeon=payload.owner;const auto index=DungeonSystem::GetMapIndex(dungeon);
        if(DungeonSystem::GetFlag(dungeon,kFlagWasCompleted)!=0||DungeonSystem::GetFlag(dungeon,kFlagFloor)!=payload.values[1])return 0;
        auto values=payload.values;
        if(values[0]>0)BigNoticeMap(index,"Elveszett Kastely: %d mp marad meg!",static_cast<int>(values[0]));
        if(!ecs::IsDungeonActivityCurrent(handle,payload))return 0;
        values[0]-=10;
        if(values[0]<=0) {
            BigNoticeMap(index,"Elveszett Kastely: Lejart az ido! Kilepes a lobbyba.");
            if(ecs::IsDungeonActivityCurrent(handle,payload))s_lc.ClearDungeon(index);
            return 0;
        }
        ecs::MapWorld::instance().Activities().SetValues(handle,values);return PASSES_PER_SEC(10);
    }
    int64_t lostcastle_clone_ai_event(ecs::activity::Handle handle,const ecs::activity::Payload& payload) {
        if(!CurrentCloneTask(handle,payload))return 0;
        const auto mapSnapshot=ecs::MapWorld::instance().MapRuntime().Capture(payload.map);if(!mapSnapshot.map)return 0;
        const auto index=mapSnapshot.identity.index;
        auto clones=ClonesOnMap(index);
        std::erase_if(clones,[&](entt::entity actor) {
            const auto* state=CloneState(actor);
            return !state || state->map!=payload.map || !ecs::IsCharacter(actor) || CombatSystem::IsDead(actor);
        });
        if(clones.empty())return 0;
        if(payload.kind==kCastleCloneSlot&&(DungeonSystem::GetFlag(payload.owner,kFlagWasCompleted)!=0||DungeonSystem::GetFlag(payload.owner,kFlagFloor)!=3))return 0;
        const uint32_t now=get_dword_time();
        for(const auto clone:clones) {
            if(!CurrentCloneTask(handle,payload))break;
            const auto* current=CloneState(clone);
            if(!current||current->map!=payload.map||!ecs::IsCharacter(clone)||CombatSystem::IsDead(clone))continue;
            const auto snapshot=*current;
            const auto target=ecs::PlayerRuntime::FindByPlayerID(snapshot.allowedPid);
            if(!ecs::IsCharacter(target)||!ecs::PlayerRuntime::IsPC(target)||ecs::PlayerRuntime::GetMapIndex(target)!=index||CombatSystem::IsDead(target)) {
                if(CloneState(clone))g_registry.get<ecs::LostCastleCloneState>(clone).Retarget(entt::null);
                continue;
            }
            // Durable owner rejoin may select a new entity; cancel any hit that
            // was prepared for the previous full entity generation first.
            g_registry.get<ecs::LostCastleCloneState>(clone).Retarget(target);
            const int32_t distance=DISTANCE_APPROX(ecs::PlayerRuntime::GetX(target)-ecs::PlayerRuntime::GetX(clone),ecs::PlayerRuntime::GetY(target)-ecs::PlayerRuntime::GetY(clone));
            const bool hadPending=g_registry.get<ecs::LostCastleCloneState>(clone).pending.has_value();
            if(hadPending) {
                const auto pending=g_registry.get<ecs::LostCastleCloneState>(clone).TakePending(target,distance,now);
                if(pending) {
                    bool acted=false;
                    if(pending->isSkill) {
                        acted=SkillSystem::UseSkill(clone,pending->attackType,target,true);
                        if(acted&&CurrentCloneTask(handle,payload)&&CloneState(clone)&&ecs::IsCharacter(target)) {
                            auto* skill=CSkillManager::instance().Get(pending->attackType);
                            if(skill&&IS_SET(skill->dwFlag,SKILL_FLAG_ATTACK)&&pending->attackType!=SKILL_BYEURAK&&pending->attackType!=SKILL_MUYEONG&&!skill->IsChargeSkill())SkillSystem::ComputeSkill(clone,pending->attackType,target,0);
                        }
                    } else acted=CombatSystem::Attack(clone,target,0);
                    if(acted&&CurrentCloneTask(handle,payload)&&CloneState(clone)&&ecs::IsCharacter(target)&&ecs::PlayerRuntime::GetMapIndex(target)==index)ecs::MovementSystem::Motion(target,MOTION_DAMAGE,clone);
                }
                continue;
            }
            constexpr int32_t desired=60;
            if(distance<desired-40||distance>desired+90) {
                const int32_t dx=ecs::PlayerRuntime::GetX(clone)-ecs::PlayerRuntime::GetX(target),dy=ecs::PlayerRuntime::GetY(clone)-ecs::PlayerRuntime::GetY(target);
                const float length=std::max(1.0f,std::sqrt(float(dx)*dx+float(dy)*dy));
                int32_t tx=ecs::PlayerRuntime::GetX(target)+int32_t((dx/length)*desired)+snapshot.offsetX;
                int32_t ty=ecs::PlayerRuntime::GetY(target)+int32_t((dy/length)*desired)+snapshot.offsetY;
                if(!ecs::map_location::IsMovable(index,tx,ty)) {
                    if(distance<desired-40)continue;tx=ecs::PlayerRuntime::GetX(target);ty=ecs::PlayerRuntime::GetY(target);
                }
                LostCastleCloneStartMove(clone,tx,ty,now);continue;
            }
            if(static_cast<int32_t>(now-snapshot.nextAction)<0)continue;
            uint8_t skill=0;
            if(!snapshot.skills.empty()&&number(1,100)<=35)for(int tries=0;tries<5;++tries) {
                const auto candidate=snapshot.skills[number(0,static_cast<int>(snapshot.skills.size()-1))];
                if(candidate&&SkillSystem::CanUseSkill(clone,candidate)){skill=candidate;break;}
                if(!CurrentCloneTask(handle,payload)||!CloneState(clone))break;
            }
            if(!CurrentCloneTask(handle,payload)||!CloneState(clone)||!ecs::IsCharacter(target))continue;
            const auto motion=skill?skill:static_cast<uint8_t>(number(MOTION_NORMAL_ATTACK,MOTION_COMBO_ATTACK_8));
            const auto delay=skill?380:CalcMeleeHitDelayMs(clone,motion);const auto interval=skill?1200:CalcAttackIntervalMs(clone);
            if(skill)LostCastleCloneBroadcastSkill(clone,target,skill,now);else LostCastleCloneBroadcastMelee(clone,target,motion,now);
            if(!CurrentCloneTask(handle,payload)||!CloneState(clone)||!ecs::IsCharacter(target))continue;
            auto& state=g_registry.get<ecs::LostCastleCloneState>(clone);
            state.pending=ecs::LostCastlePendingHit{target,skill,motion,now+delay,skill!=0};state.nextAction=now+interval;
        }
        return std::max(1,PASSES_PER_SEC(1)/10);
    }

}

// ---------------- Public API ----------------
CLostCastleDungeon& CLostCastleDungeon::instance()
{
    static CLostCastleDungeon inst;
    return inst;
}

bool CLostCastleDungeon::IsCloneVID(uint32_t vid) const
{
    return s_lc.IsClone(vid);
}

bool CLostCastleDungeon::IsLostCastleMap(int32_t mapIndex) const
{
    return (mapIndex == kOriginalMap) || IsInRange(mapIndex, kPrivateMin, kPrivateMax);
}


bool CLostCastleDungeon::SpawnTestClones(entt::entity source, entt::entity target, int32_t count)
{
    if (!ecs::IsCharacter(source) || !ecs::PlayerRuntime::IsValid(target))
        return false;
    if (!ecs::PlayerRuntime::IsPC(source) || !ecs::PlayerRuntime::IsPC(target))
        return false;

    if (count <= 0) count = 1;
    if (count > 20) count = 20;

    const int32_t mapIndex = ecs::PlayerRuntime::GetMapIndex(target);
    const auto capturedMap=ecs::MapWorld::instance().MapRuntime().Find(mapIndex);
    if(!capturedMap||ecs::MapWorld::instance().MapRuntime().IsDraining(capturedMap))return false;

    // Spawn near target (global coords)
    int32_t spawned = 0;
    for (int32_t n = 0; n < count; ++n)
    {
        if(!ecs::IsCharacter(source)||!ecs::IsCharacter(target)||!ecs::MapWorld::instance().MapRuntime().Valid(capturedMap)||ecs::MapWorld::instance().MapRuntime().IsDraining(capturedMap))break;
        int32_t gx = ecs::PlayerRuntime::GetX(target);
        int32_t gy = ecs::PlayerRuntime::GetY(target);

        // try random nearby points
        for (int t = 0; t < 25; ++t)
        {
            const int dx = number(-400, 400);
            const int dy = number(-400, 400);
            const int32_t tx = ecs::PlayerRuntime::GetX(target) + dx;
            const int32_t ty = ecs::PlayerRuntime::GetY(target) + dy;
            if (ecs::MapWorld::instance().SectorAt(mapIndex, tx, ty))
            {
                gx = tx;
                gy = ty;
                break;
            }
        }

        char cloneName[CHARACTER_NAME_MAX_LEN + 1];
        // unique name to avoid collisions
        snprintf(cloneName, sizeof(cloneName), "Gonosz %s", ecs::PlayerRuntime::GetName(source).data());

        const entt::entity cloneEntity = CHARACTER_MANAGER::instance().CreateCharacterEntity(cloneName, 0);

        if (cloneEntity == entt::null)
            continue;


        ecs::PlayerRuntime::SetRace(cloneEntity, (uint8_t)ecs::PlayerRuntime::GetRaceNum(source));
        ecs::PlayerRuntime::SetEmpire(cloneEntity, ecs::PlayerRuntime::GetEmpire(source));
        CombatSystem::SetPKMode(cloneEntity, PK_MODE_FREE);
        SkillSystem::SetSkillGroup(cloneEntity, SkillSystem::GetSkillGroup(source));

        ecs::MovementSystem::SetRotation(cloneEntity, ecs::PlayerRuntime::GetRotation(source));

        // look/parts
        CopyCloneEquipment(cloneEntity, source);

        // copy points (NO 10x here - real PvP test)
        for (int p = 0; p < POINT_MAX_NUM; ++p)
        {
            ecs::PointSystem::SetReal(cloneEntity, (uint8_t)p, ecs::PointSystem::Get(source, (uint8_t)p));
            ecs::PointSystem::Set(cloneEntity, (uint8_t)p, ecs::PointSystem::Get(source, (uint8_t)p));
        }
        ecs::PlayerRuntime::SetLevel(cloneEntity, (uint8_t)ecs::PointSystem::GetLevel(source));
        ecs::PlayerRuntime::SetMaxHP(cloneEntity, ecs::PointSystem::GetMaxHP(source)* STR_MULTIPLE);
        ecs::PlayerRuntime::SetMaxSP(cloneEntity, ecs::PointSystem::GetMaxSP(source) * STR_MULTIPLE);
        ecs::PlayerRuntime::SetHP(cloneEntity, ecs::PointSystem::GetMaxHP(source) * STR_MULTIPLE);
        ecs::PlayerRuntime::SetSP(cloneEntity, ecs::PointSystem::GetMaxSP(source) * STR_MULTIPLE);
        CombatSystem::SetKillerMode(cloneEntity, true);

        // Skills (AI uses only ATTACK skills)
        std::vector<uint8_t> skillList;
        skillList.reserve(32);
        for (uint32_t sv = 1; sv <= 255; ++sv)
        {
            const int lvl = SkillSystem::GetSkillLevel(source, sv);
            if (lvl <= 0)
                continue;

            SkillSystem::SetSkillLevel(cloneEntity, sv, (uint8_t)lvl);

            if (sv > 127)
                continue;

            CSkillProto* sk = CSkillManager::instance().Get(sv);
            if (!sk)
                continue;

            if (!IS_SET(sk->dwFlag, SKILL_FLAG_ATTACK))
                continue;
            if (IS_SET(sk->dwFlag, SKILL_FLAG_SELFONLY) || IS_SET(sk->dwFlag, SKILL_FLAG_TOGGLE))
                continue;

            skillList.push_back((uint8_t)sv);
        }

        if (!ecs::MovementSystem::Show(cloneEntity, mapIndex, gx, gy, 0))
        {
            CHARACTER_MANAGER::instance().DestroyCharacter(cloneEntity);
            continue;
        }

        if(!ecs::IsCharacter(cloneEntity)||!ecs::IsCharacter(target)||!ecs::MapWorld::instance().MapRuntime().Valid(capturedMap)||ecs::MapWorld::instance().MapRuntime().IsDraining(capturedMap))continue;
        ecs::LostCastleCloneState cloneState;cloneState.map=capturedMap;cloneState.mapIndex=mapIndex;
        cloneState.dungeon=CDungeonManager::instance().FindByMapIndex(mapIndex);cloneState.allowedPid=ecs::PlayerRuntime::GetPlayerID(target);cloneState.target=target;
        cloneState.skills=std::move(skillList);cloneState.nextAction=get_dword_time()+800;
        cloneState.offsetX=static_cast<int16_t>(number(-40,40));cloneState.offsetY=static_cast<int16_t>(number(-40,40));
        g_registry.emplace<ecs::LostCastleCloneState>(cloneEntity,std::move(cloneState));

        ++spawned;
    }

    if (spawned > 0 && ecs::MapWorld::instance().MapRuntime().Valid(capturedMap) && !ecs::MapWorld::instance().MapRuntime().IsDraining(capturedMap))
        s_lc.ScheduleCloneAI(mapIndex);

    return spawned > 0;
}

void CLostCastleDungeon::PurgeTestClonesOnMap(int32_t mapIndex)
{
    s_lc.CancelCloneAI(mapIndex);
    s_lc.ClearClonesOnMap(mapIndex);
}

void CLostCastleDungeon::PurgeTestClonesForTargetPID(uint32_t targetPid, int32_t mapIndex)
{
    if (!targetPid)
        return;

    std::vector<entt::entity> remove;std::vector<int32_t> maps;
    for(auto [actor,state]:g_registry.view<const ecs::LostCastleCloneState>().each())if(state.allowedPid==targetPid&&(mapIndex==-1||state.mapIndex==mapIndex)){remove.push_back(actor);maps.push_back(state.mapIndex);}
    for(const auto actor:remove)if(g_registry.valid(actor)) {
        g_registry.remove<ecs::LostCastleCloneState>(actor);
        if(ecs::IsCharacter(actor))CHARACTER_MANAGER::instance().DestroyCharacter(actor);
    }
    std::sort(maps.begin(),maps.end());maps.erase(std::unique(maps.begin(),maps.end()),maps.end());
    for(const auto map:maps)if(ClonesOnMap(map).empty())s_lc.CancelCloneAI(map);
}

void CLostCastleDungeon::OnPlayerDisconnect(entt::entity character)
{
    if (!ecs::PlayerRuntime::IsPC(character))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(character);
    if (!IsInRange(idx, kPrivateMin, kPrivateMax))
        return;

    const time_t now = get_global_time();
    ecs::QuestSystem::SetFlag(character, kQfDisconnect, now + kRejoinSeconds);
    ecs::QuestSystem::SetFlag(character, kQfIdx, idx);
    ecs::QuestSystem::SetFlag(character, kQfCh, (int32_t)g_bChannel);
}

bool CLostCastleDungeon::TryHandleNpcClick(entt::entity character, entt::entity npc)
{
    namespace P = ecs::PlayerRuntime;
    const auto map = P::GetMapIndex(npc);
    const auto vnum = P::GetRaceNum(npc);
    const bool entrance = map == kLobbyMap && vnum == kEntryNpcVnum
        && P::GetX(npc) == kLobbyX && P::GetY(npc) == kLobbyY;
    const auto dungeon = IsInRange(map, kPrivateMin, kPrivateMax) && vnum == kTotemVnum
        ? CDungeonManager::instance().FindByMapIndex(map) : entt::null;
    const bool exit = g_registry.valid(dungeon)
        && P::GetPacketVID(npc) == static_cast<std::uint32_t>(DungeonSystem::GetFlag(dungeon, kFlagExitVid));
    const bool bridgeTotem = g_registry.valid(dungeon)
        && DungeonSystem::GetFlag(dungeon, kFlagTileStage) == kTileStages
        && !DungeonSystem::GetFlag(dungeon, kFlagWasCompleted)
        && !DungeonSystem::GetFlag(dungeon, kFlagExitVid)
        && P::GetPacketVID(npc) == static_cast<std::uint32_t>(DungeonSystem::GetFlag(dungeon, kFlagTotemVid));
    if (!entrance && !exit && !bridgeTotem)
        return false;
    if (P::GetMapIndex(character) != map || CombatSystem::IsDead(character)
        || DISTANCE_APPROX(P::GetX(character) - P::GetX(npc), P::GetY(character) - P::GetY(npc)) > 550)
        return true;

    if (exit)
    {
        if (ecs::SocialSystem::GetDungeon(character) == dungeon
            && !DungeonSystem::GetFlag(dungeon, kFlagWasCompleted))
        {
            const auto captured=DungeonSystem::Find(dungeon)->mapHandle;
            ecs::CompleteDungeonRun(dungeon);
            if(ecs::DungeonMapCurrent(dungeon,captured))s_lc.ClearDungeon(map);
        }
        return true;
    }
    if (bridgeTotem)
    {
        if (ecs::SocialSystem::GetDungeon(character) == dungeon)
            s_lc.SpawnExit(dungeon, map);
        return true;
    }
    return OnClickNpc(character);
}

void CLostCastleDungeon::OnPlayerLogin(entt::entity character)
{
    if (!ecs::PlayerRuntime::IsPC(character))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(character);
    if (!IsInRange(idx, kPrivateMin, kPrivateMax))
        return;

    // IMPORTANT: don't set warp location to kOriginalMap here.
    // Lobby is set at entry time (npc click) to where the player came from.
    ecs::QuestSystem::SetFlag(character, kQfIdx, idx);
    ecs::QuestSystem::SetFlag(character, kQfCh, (int32_t)g_bChannel);
    const auto dungeon = CDungeonManager::instance().FindByMapIndex(idx);
    if (g_registry.valid(dungeon) && !DungeonSystem::GetFlag(dungeon, kFlagWasCompleted))
    {
        ecs::SocialSystem::SetDungeon(character, dungeon);
        ecs::QuestSystem::SetFlag(character, kQfDisconnect, 0);
    }
    ecs::ChatSystem::Send(character, CHAT_TYPE_COMMAND, "lostcastle_tile %d",
        DungeonSystem::GetFlag(dungeon, kFlagTileStage));
}

bool CLostCastleDungeon::OnClickNpc(entt::entity character)
{
    if(TypedDungeonEntryPending(character))return true;
    if (!ecs::PlayerRuntime::IsPC(character))
        return false;

    // save "lobby" as where the NPC was clicked (like your flow expects)
    const int32_t lobbyMap = ecs::PlayerRuntime::GetMapIndex(character);
    const int32_t lobbyX = ecs::PlayerRuntime::GetX(character) / 100;
    const int32_t lobbyY = ecs::PlayerRuntime::GetY(character) / 100;

    const auto savedMap = ecs::QuestSystem::GetFlag(character, kQfIdx);
    if (lobbyMap == kLobbyMap && LostCastleLayout::IsPrivateMap(savedMap)
        && ecs::QuestSystem::GetFlag(character, kQfDisconnect) > get_global_time())
    {
        if (ecs::QuestSystem::GetFlag(character, kQfCh) != g_bChannel)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "A folyamatban lévő Elveszett Kastélyhoz az eredeti csatornán csatlakozhatsz vissza.");
            return true;
        }

        const auto dungeon = CDungeonManager::instance().FindByMapIndex(savedMap);
        const auto* map = ecs::MapWorld::instance().MapRuntime().GeometryOf(savedMap);
        if (g_registry.valid(dungeon) && map && !DungeonSystem::GetFlag(dungeon, kFlagWasCompleted))
        {
            const auto floor = DungeonSystem::GetFlag(dungeon, kFlagFloor);
            auto point = LostCastleLayout::Entrance;
            if (floor == 2)
                point = LostCastleLayout::KeyRoomEntrance;
            else if (floor == 4)
                point = LostCastleLayout::TileRoomEntrance;
            const auto world = LostCastleLayout::WorldCell(point, map->baseX, map->baseY);
            DungeonSystem::Join_Coords(dungeon, character, world.x, world.y, lobbyMap);
            return true;
        }
        ecs::QuestSystem::SetFlag(character, kQfDisconnect, 0);
    }

    const entt::entity party = ecs::SocialSystem::GetParty(character);

    if (party != entt::null)
    {
        if (PartySystem::GetLeaderPID(party) != ecs::PlayerRuntime::GetPlayerID(character))
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Csak a party leader indithatja!");
            return true;
        }

        bool ok = true;
        const int32_t leaderMap = ecs::PlayerRuntime::GetMapIndex(character);

        auto check = [&](entt::entity m){
                if (!ecs::PlayerRuntime::IsPC(m))
                    return;

                if (ecs::PlayerRuntime::GetMapIndex(m) != leaderMap)
                {
                    ok = false;
                    return;
                }
                if (ecs::PointSystem::GetLevel(m) < kMinLevel || ecs::PointSystem::GetLevel(m) > kMaxLevel)
                {
                    ok = false;
                    return;
                }
                if (TypedDungeonTicketCount(m, kEntryTicketCode) < LostCastleLayout::TicketCount)
                {
                    ok = false;
                    return;
                }
            };

        PartySystem::ForEachOnlineMember(party, check);

        if (!ok)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Minden tagnak itt kell lennie. Szükséges szint: %d–%d. Belépő: 1 Árpa.", kMinLevel, kMaxLevel);
            return true;
        }
    }
    else
    {
        if (ecs::PointSystem::GetLevel(character) < kMinLevel || ecs::PointSystem::GetLevel(character) > kMaxLevel)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Csak lvl %d-%d kozott lephetsz be!", kMinLevel, kMaxLevel);
            return true;
        }
        if (TypedDungeonTicketCount(character, kEntryTicketCode) < LostCastleLayout::TicketCount)
        {
            ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Szükséges belépő: 1 Árpa.");
            return true;
        }
    }

    // Create + join (Pyramid style)
    auto prepare=[=]() -> std::optional<TypedDungeonEntryPlan> {
    entt::entity d = entt::null;
    return LostCastleTerrain::Preflight([&]() -> std::optional<TypedDungeonEntryPlan> {
    d = CDungeonManager::instance().Create(kOriginalMap);
    if (d == entt::null)
    {
        ecs::ChatSystem::Send(character, CHAT_TYPE_INFO, "Elveszett Kastely: nem sikerult letrehozni a dungeont.");
        return std::nullopt;
    }

    const auto mapIndex = DungeonSystem::GetMapIndex(d);
    const auto dungeonMap = DungeonSystem::Find(d)->mapHandle;
    if (!ecs::DungeonMapCurrent(d, dungeonMap) || !CastleLayoutAvailable(mapIndex) || !InstallCastleWalls(dungeonMap))
    {
        LOG_ERROR("Lost Castle: invalid layout on private map {}", mapIndex);
        return std::nullopt;
    }
    const auto* bounds = ecs::MapWorld::instance().MapRuntime().GeometryOf(dungeonMap);
    if (!bounds || !ecs::DungeonMapCurrent(d, dungeonMap)) return std::nullopt;
    const auto entry = LostCastleLayout::WorldCell(LostCastleLayout::Entrance, bounds->baseX, bounds->baseY);

    DungeonSystem::SetFlag(d, kFlagFloor, 1);
    DungeonSystem::SetFlag(d, kFlagWasCompleted, 0);
    DungeonSystem::SetFlag(d, kFlagCorrectMetin, 0);
    DungeonSystem::SetFlag(d, kFlagKeyMask, 0);
    DungeonSystem::SetFlag(d, kFlagStatueVid, 0);
    DungeonSystem::SetFlag(d, kFlagTotemVid, 0);
    DungeonSystem::SetFlag(d, kFlagTileStage, 0);
    DungeonSystem::SetFlag(d, kFlagClonesRemain, 0);

        TypedDungeonEntryPlan plan;plan.dungeon=d;plan.cancel=[d]{CancelTypedDungeonPreflight(d);};plan.publish=[=]{
    auto applyMember = [&](entt::entity m){
            if (!ecs::PlayerRuntime::IsPC(m))
                return;


            // rejoin flags reset
            ecs::QuestSystem::SetFlag(m, kQfDisconnect, 0);
            ecs::QuestSystem::SetFlag(m, kQfIdx, DungeonSystem::GetMapIndex(d));
            ecs::QuestSystem::SetFlag(m, kQfCh, (int32_t)g_bChannel);

            // exit/lobby
            ecs::MovementSystem::SetWarpLocation(m, lobbyMap, lobbyX, lobbyY);
        };

    if (party == entt::null)
    {
        applyMember(character);

        DungeonSystem::Join_Coords(d, character, entry.x, entry.y, lobbyMap);
    }
    else
    {
        PartySystem::ForEachOnMapMember(party, applyMember, ecs::PlayerRuntime::GetMapIndex(character));

        DungeonSystem::JoinParty_Coords(d, party, entry.x, entry.y, lobbyMap);
    }

    s_lc.StartFloor1(DungeonSystem::GetMapIndex(d));
        };return plan;
    }, [&]{if(d!=entt::null)CancelTypedDungeonPreflight(d);});
    };
    if(!BeginTypedDungeonEntry(character,"dungeon.lost_castle.entry",kEntryTicketCode,LostCastleLayout::TicketCount,[character](entt::entity pc){const auto level=ecs::PointSystem::GetLevel(pc);if(level<kMinLevel || level>kMaxLevel)return false;bool together=true;const auto party=ecs::SocialSystem::GetParty(character);if(party!=entt::null){auto check=[&](entt::entity m){if(ecs::PlayerRuntime::IsPC(m) && ecs::PlayerRuntime::GetMapIndex(m)!=ecs::PlayerRuntime::GetMapIndex(character))together=false;};PartySystem::ForEachOnlineMember(party,check);}return together;},prepare))
        ecs::ChatSystem::Send(character,CHAT_TYPE_INFO,"A teljes csapatnak készen kell állnia, és a belépőnek a hátizsákban kell lennie.");
    return true;
}

void CLostCastleDungeon::OnMobKilled(entt::entity killer, entt::entity victim)
{
    if (!ecs::PlayerRuntime::IsValid(killer) || !ecs::PlayerRuntime::IsValid(victim) ||
        !ecs::PlayerRuntime::IsPC(killer) ||
        ecs::PlayerRuntime::GetMapIndex(killer) != ecs::PlayerRuntime::GetMapIndex(victim))
        return;

    const int32_t idx = ecs::PlayerRuntime::GetMapIndex(victim);
    if (!IsInRange(idx, kPrivateMin, kPrivateMax))
        return;

    const entt::entity d = CDungeonManager::instance().FindByMapIndex(idx);
    if (d == entt::null || DungeonSystem::GetFlag(d, kFlagWasCompleted))
        return;

    const int32_t floor = DungeonSystem::GetFlag(d, kFlagFloor);

    if (floor == 1 && ecs::PlayerRuntime::GetRaceNum(victim) == kMetinVnum)
    {
        const uint32_t correctVid = (uint32_t)DungeonSystem::GetFlag(d, kFlagCorrectMetin);
	if (correctVid && ecs::PlayerRuntime::GetPacketVID(victim) == correctVid)
        {
            BigNoticeMap(idx, "Elveszett Kastely: Megtalaltatok a megfelelõ metinkõvet! Floor2 kovetkezik.");
            s_lc.StartFloor2(idx);
        }
        return;
    }

    if (floor == 2 && ecs::PlayerRuntime::IsMonster(victim))
    {
        using Role = auriga::item::DungeonUseRole;
        const auto used = DungeonSystem::GetFlag(d, kFlagKeyMask);
        const auto next = DungeonSystem::GetFlag(d, kFlagNextKeyDrop);
        for (int offset = 0; offset < 5; ++offset)
        {
            const auto index = (next + offset) % 5;
            if (used & (1 << index))
                continue;
            if (DropCastleItem(victim, killer, static_cast<Role>(static_cast<int>(Role::CastleKey1) + index)))
                DungeonSystem::SetFlag(d, kFlagNextKeyDrop, (index + 1) % 5);
            break;
        }
        return;
    }

    if (floor == 4)
    {
        if (ecs::PlayerRuntime::IsPC(killer) && ecs::PlayerRuntime::IsMonster(victim))
        {
            const uint16_t vnum = ecs::PlayerRuntime::GetRaceNum(victim);
            if (vnum != kTotemVnum && vnum != kStatueVnum)
            {
                if (DungeonSystem::GetFlag(d, kFlagTileStage) < kTileStages && number(1, 100) <= kTileDropChancePct)
                    DropCastleItem(victim, killer, auriga::item::DungeonUseRole::CastleTile);
            }
        }
        return;
    }
}

static std::optional<TypedDungeonAction> PlanCastleAction(entt::entity from,entt::entity npc,auriga::item::DungeonUseRole role){
 namespace P=ecs::PlayerRuntime;using R=auriga::item::DungeonUseRole;
 if(!P::IsPC(from)||!P::IsValid(npc)||P::GetMapIndex(from)!=P::GetMapIndex(npc))return {};
 const auto idx=P::GetMapIndex(from);if(!IsInRange(idx,kPrivateMin,kPrivateMax))return {};
 const auto d=CDungeonManager::instance().FindByMapIndex(idx);if(!g_registry.valid(d))return {};
 const auto floor=DungeonSystem::GetFlag(d,kFlagFloor);
 if(floor==2&&role>=R::CastleKey1&&role<=R::CastleKey5){
  const auto statueVid=static_cast<std::uint32_t>(DungeonSystem::GetFlag(d,kFlagStatueVid));if(!statueVid||P::GetPacketVID(npc)!=statueVid)return {};
  const auto keyIndex=static_cast<unsigned>(role)-static_cast<unsigned>(R::CastleKey1);int32_t mask=DungeonSystem::GetFlag(d,kFlagKeyMask);const int32_t bit=1<<keyIndex;if(mask&bit)return {};
return TypedDungeonAction{100+static_cast<std::uint64_t>(mask), [=]()mutable{
mask |= bit;
        DungeonSystem::SetFlag(d, kFlagKeyMask, mask);

        BigNoticeMap(idx, "Elveszett Kastely: %s megtalalta az egyik kulcsot!", ecs::PlayerRuntime::GetName(from).data());

        if (mask == ((1 << 5) - 1))
        {
            BigNoticeMap(idx, "Elveszett Kastely: Megvan mind az 5 kulcs! Floor3 kovetkezik.");

            ForEachPcOnMap(idx, [&](entt::entity pc){
                if (!ecs::PlayerRuntime::IsValid(pc)) return;
                for (const auto& binding : auriga::item::DungeonUseBindings)
                    if (binding.role >= R::CastleKey1 && binding.role <= R::CastleKey5)
                        QueueTypedDungeonCleanup(pc, binding.code);
                });

            s_lc.StartFloor3(idx);
        }
}};
 }
 if(floor==4&&role==R::CastleTile){const auto vid=static_cast<std::uint32_t>(DungeonSystem::GetFlag(d,kFlagTotemVid));const auto stage=DungeonSystem::GetFlag(d,kFlagTileStage);
  if(!vid||P::GetPacketVID(npc)!=vid||stage<0||stage>=kTileStages)return {};
return TypedDungeonAction{1000+static_cast<std::uint64_t>(stage), [=]()mutable{
if (!s_lc.UnlockNextTile(idx))
            ecs::ChatSystem::Send(from, CHAT_TYPE_INFO, "Mar minden csempe le van teve!");
}};
 }return {};
}
bool CLostCastleDungeon::OnUseTypedItem(entt::entity e,const auriga::item::PersistentItem& item,const auriga::item::ItemCatalog& catalog){
 const auto role=auriga::item::DungeonItemUseRole(catalog,item.key);return UseTypedDungeonAction(e,item,catalog,[role](auto pc,auto npc){return PlanCastleAction(pc,npc,role);});
}

bool CLostCastleDungeon::CheckCloneDamage(entt::entity attacker, entt::entity victim) const
{
    if (!ecs::PlayerRuntime::IsValid(attacker) || !ecs::PlayerRuntime::IsValid(victim))
        return true;

    const auto* attackerClone=CloneState(attacker);const auto* victimClone=CloneState(victim);
    if(!attackerClone&&!victimClone)return true;
    if(attackerClone)return !victimClone&&ecs::PlayerRuntime::IsPC(victim)&&attackerClone->allowedPid==ecs::PlayerRuntime::GetPlayerID(victim);
    return ecs::PlayerRuntime::IsPC(attacker)&&victimClone->allowedPid==ecs::PlayerRuntime::GetPlayerID(attacker);
}

void CLostCastleDungeon::OnCloneDeath(entt::entity victim)
{
    s_lc.OnCloneKilled(victim);
}
