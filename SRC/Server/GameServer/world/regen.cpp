#include "stdafx.h"
#include "regen.h"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/services/SpawnService.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "char_manager.h"
#include "mob_manager.h"
#include "config.h"
#include "utils.h"
#include "JsonFile.h"
#include "dungeon.h"
#include <Core/Logging.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <limits>

namespace {
using ecs::spawn::Definition;
using ecs::spawn::Handle;
using ecs::spawn::Kind;

int64_t NowPulse() { return thecore_heart ? std::max<int64_t>(0, thecore_pulse()) : 0; }

bool Current(const Definition& definition) {
    auto* world = ecs::MapWorld::instance_ptr();
    if (!world) return false;
    auto& maps = world->MapRuntime();
    if (!maps.Valid(definition.map) || maps.IsDraining(definition.map) ||
        maps.Find(definition.mapIndex) != definition.map) return false;
    if (definition.dungeon != entt::null) {
        const auto* dungeon = DungeonSystem::Find(definition.dungeon);
        if (!dungeon || dungeon->mapHandle != definition.map || !DungeonSystem::IsValid(definition.dungeon)) return false;
    }
    return true;
}

// One logical slot is one mob or one group leader. Fill reserves it before
// entering these gameplay callbacks; once linked, destruction returns the slot
// through RegenOrigin's on_destroy hook even if construction destroys the actor.
bool Spawn(Handle owner, const Definition& definition) {
    if (!Current(definition)) return false;
    auto& characters = CHARACTER_MANAGER::instance();
    entt::entity mob = entt::null;
    if (definition.kind == Kind::Anywhere) {
        mob = characters.SpawnMobRandomPosition(definition.vnum, definition.mapIndex);
    } else if (definition.sx == definition.ex && definition.sy == definition.ey) {
        mob = characters.SpawnMobEntity(definition.vnum, definition.mapIndex,
            definition.sx, definition.sy, definition.zSection, false,
            definition.direction == 0 ? number(0, 7) * 45 : (definition.direction - 1) * 45);
    } else if (definition.kind == Kind::Mob) {
        // Preserve the established global/dungeon range-spawn flags.
        mob = definition.global
            ? characters.SpawnMobRange(definition.vnum, definition.mapIndex, definition.sx, definition.sy,
                definition.ex, definition.ey, true, definition.aggressive, definition.aggressive)
            : characters.SpawnMobRange(definition.vnum, definition.mapIndex, definition.sx, definition.sy,
                definition.ex, definition.ey, true);
    } else if (definition.kind == Kind::Group) {
        return characters.SpawnGroup(definition.vnum, definition.mapIndex, definition.sx, definition.sy,
            definition.ex, definition.ey, owner, definition.aggressive, definition.dungeon) != entt::null;
    } else if (definition.kind == Kind::GroupGroup) {
        return characters.SpawnGroupGroup(definition.vnum, definition.mapIndex, definition.sx, definition.sy,
            definition.ex, definition.ey, owner, definition.aggressive, definition.dungeon);
    }
    if (mob == entt::null || !g_registry.valid(mob)) return false;
    if (!definition.global) ecs::SocialSystem::SetDungeon(mob, definition.dungeon);
    if (!g_registry.valid(mob) || !Current(definition)) return false;
    const bool linked = ecs::PlayerRuntime::SetRegen(mob, owner);
#ifdef __DEFENSE_WAVE__
    if (linked && g_registry.valid(mob) && definition.dungeon != entt::null) {
        const auto mast = DungeonSystem::GetMast(definition.dungeon);
        if (ecs::PlayerRuntime::IsValid(mast)) CombatSystem::SetVictim(mob, mast);
    }
#endif
    return linked;
}

void SpawnOnce(const Definition& definition) {
    for (int i = 0; i < definition.maxCount && Current(definition); ++i) Spawn({}, definition);
}

int64_t FirstDeadline(uint32_t seconds) {
    const auto now = NowPulse();
    const auto maximum = std::numeric_limits<int64_t>::max();
    const uint64_t delaySeconds = uint64_t(seconds) + uint64_t(number(0, 16));
    const auto passes = std::max(1, passes_per_sec);
    const auto ticks = delaySeconds > uint64_t(maximum / passes) ? maximum : int64_t(delaySeconds * passes);
    const auto delay = std::max<int64_t>(1, ticks);
    return now > maximum - delay ? maximum : now + delay;
}

bool Parse(const nlohmann::json& entry, int32_t mapIndex, int baseX, int baseY, Definition& definition) {
    const auto token = entry.value("type", std::string());
    if (token == "mob") definition.kind = Kind::Mob;
    else if (token == "group" || token == "group_aggressive") {
        definition.kind = Kind::Group; definition.aggressive = token == "group_aggressive";
    } else if (token == "exception") definition.kind = Kind::Exception;
    else if (token == "group_group") definition.kind = Kind::GroupGroup;
    else if (token == "anywhere") definition.kind = Kind::Anywhere;
    else {
        LOG_ERROR("RegenFromJson: unknown regen type '{}'", token);
        return false;
    }
    const auto x = entry.value("x", int64_t{}), y = entry.value("y", int64_t{});
    const auto rangeX = entry.value("range_x", int64_t{}), rangeY = entry.value("range_y", int64_t{});
    // Content coordinates use signed 32-bit world pixels. Bound each source
    // operand before arithmetic so malformed content cannot overflow a sum.
    constexpr int64_t limit = std::numeric_limits<int32_t>::max() / 100;
    if (x < -limit || x > limit || y < -limit || y > limit ||
        rangeX < -limit || rangeX > limit || rangeY < -limit || rangeY > limit) return false;
    auto lowX = (x - rangeX) * 100 + baseX, highX = (x + rangeX) * 100 + baseX;
    auto lowY = (y - rangeY) * 100 + baseY, highY = (y + rangeY) * 100 + baseY;
    if (lowX > highX) std::swap(lowX, highX);
    if (lowY > highY) std::swap(lowY, highY);
    const auto fits = [](int64_t value) { return value >= std::numeric_limits<int32_t>::min() && value <= std::numeric_limits<int32_t>::max(); };
    if (!fits(lowX) || !fits(highX) || !fits(lowY) || !fits(highY)) return false;
    definition.mapIndex = mapIndex;
    definition.map = ecs::MapWorld::instance().MapRuntime().Find(mapIndex);
    definition.sx = int32_t(lowX); definition.ex = int32_t(highX);
    definition.sy = int32_t(lowY); definition.ey = int32_t(highY);
    definition.zSection = static_cast<uint8_t>(entry.value("z", 0));
    definition.direction = static_cast<uint8_t>(entry.value("dir", 0));
    const auto interval = entry.value("time", int64_t{});
    if (interval < 0 || uint64_t(interval) > std::numeric_limits<uint32_t>::max()) return false;
    definition.intervalSeconds = uint32_t(interval);
    definition.maxCount = entry.value("count", 0);
    definition.vnum = entry.value("vnum", 0);
    return definition.map && (definition.kind == Kind::Exception ||
        (definition.maxCount >= 0 && definition.vnum > 0));
}

bool ReadDocument(const char* filename, nlohmann::json& document) {
    if (!filename || !JsonFile::Load(filename, document) ||
        !document.contains("regens") || !document.at("regens").is_array()) {
        LOG_ERROR("SYSTEM: regen: {}: file missing or invalid", filename ? filename : "<null>");
        return false;
    }
    return true;
}

bool MobExists(const char* filename, const Definition& definition) {
    if (definition.kind != Kind::Mob || CMobManager::instance().Get(definition.vnum)) return true;
    LOG_ERROR("In {}, No mob data by vnum {}", filename, definition.vnum);
    return false;
}
}

namespace ecs {
std::size_t SpawnNow(spawn::Handle handle) {
    auto* world = MapWorld::instance_ptr();
    return world ? world->SpawnRuntime().Fill(handle, Current, Spawn) : 0;
}
void UpdateSpawns(int64_t pulse) {
    if (auto* world = MapWorld::instance_ptr())
        world->SpawnRuntime().Update(pulse, std::max(1, passes_per_sec), Current, Spawn);
}
}

bool is_regen_exception(int32_t x, int32_t y) {
    const auto* world = ecs::MapWorld::instance_ptr();
    return world && world->SpawnRuntime().IsException(x, y);
}

bool regen_do(const char* filename, int32_t mapIndex, int baseX, int baseY, entt::entity dungeon, bool once) {
    if (g_bNoRegen || (mapIndex >= 114 && mapIndex <= 117)) return true;
    nlohmann::json document;
    if (!ReadDocument(filename, document)) return false;
    auto& runtime = ecs::MapWorld::instance().SpawnRuntime();
    for (const auto& entry : document.at("regens")) {
        Definition definition;
        if (!Parse(entry, mapIndex, baseX, baseY, definition)) {
            LOG_ERROR("In {}, invalid spawn row rejected", filename); continue;
        }
        if (definition.kind == Kind::Exception) continue;
        definition.dungeon = dungeon;
        if (dungeon != entt::null) definition.aggressive = true;
        if (!MobExists(filename, definition)) continue;
        if (once) { SpawnOnce(definition); continue; }
        const auto handle = runtime.Create(definition);
        if (!handle) return false;
        // Dungeon time=0 retains its initial fill and one delayed attempt.
        // A persistent non-dungeon regen_do retains its unscheduled fill.
        if (dungeon != entt::null) runtime.Schedule(handle, FirstDeadline(definition.intervalSeconds));
        ecs::SpawnNow(handle);
    }
    return true;
}

bool regen_load_in_file(const char* filename, int32_t mapIndex, int baseX, int baseY) {
    if (g_bNoRegen) return true;
    nlohmann::json document;
    if (!ReadDocument(filename, document)) return false;
    for (const auto& entry : document.at("regens")) {
        Definition definition;
        if (!Parse(entry, mapIndex, baseX, baseY, definition)) {
            LOG_ERROR("In {}, invalid spawn row rejected", filename); continue;
        }
        if (definition.kind == Kind::Exception || !MobExists(filename, definition)) continue;
        definition.aggressive = true;
        definition.global = true; // This entry point used the global spawn flags.
        SpawnOnce(definition);
    }
    return true;
}

#ifdef ENABLE_ATLAS_BOSS
bool regen_load(const char* filename, int32_t mapIndex, int baseX, int baseY, bool bossFile)
#else
bool regen_load(const char* filename, int32_t mapIndex, int baseX, int baseY)
#endif
{
    if (g_bNoRegen) return true;
    nlohmann::json document;
    if (!ReadDocument(filename, document)) return false;
    auto& world = ecs::MapWorld::instance();
    auto& runtime = world.SpawnRuntime();
    for (const auto& entry : document.at("regens")) {
        Definition definition;
        if (!Parse(entry, mapIndex, baseX, baseY, definition)) {
            LOG_ERROR("In {}, invalid spawn row rejected", filename); continue;
        }
        if (definition.kind == Kind::Exception) {
            // Existing exception coordinates are absolute content pixels, without
            // the map base offset used by ordinary spawn definitions.
            Definition exception;
            if (!Parse(entry, mapIndex, 0, 0, exception)) return false;
            runtime.AddException(exception.map, exception.sx, exception.sy, exception.ex, exception.ey, exception.zSection);
            continue;
        }
        definition.global = true;
        if (test_server && definition.intervalSeconds != 0)
            CMobManager::instance().IncRegenCount(static_cast<uint8_t>(definition.kind),
                definition.vnum, definition.maxCount, definition.intervalSeconds);
        if (definition.kind == Kind::Mob) {
            if (const auto* mob = CMobManager::instance().Get(definition.vnum)) {
                const auto x = int32_t((int64_t(definition.sx) + definition.ex) / 2 - baseX);
                const auto y = int32_t((int64_t(definition.sy) + definition.ey) / 2 - baseY);
                if (mob->m_table.bType == CHAR_TYPE_NPC || mob->m_table.bType == CHAR_TYPE_WARP || mob->m_table.bType == CHAR_TYPE_GOTO)
                    world.MapRuntime().Metadata().AddNpc(mapIndex, mob->m_table.bType,
#ifdef ENABLE_MULTI_NAMES
                        definition.vnum,
#else
                        mob->m_table.szLocaleName,
#endif
                        x, y);
#ifdef ENABLE_ATLAS_BOSS
                if (bossFile) world.MapRuntime().Metadata().AddBoss(mapIndex, mob->m_table.bType,
#ifdef ENABLE_MULTI_NAMES
                    definition.vnum,
#else
                    mob->m_table.szLocaleName,
#endif
                    x, y, definition.intervalSeconds);
#endif
            } else LOG_ERROR("In {}, No mob data by vnum {}", filename, definition.vnum);
        }
        const auto handle = runtime.Create(definition);
        if (!handle) return false;
        // A global interval of zero means disabled, including its initial fill.
        if (definition.intervalSeconds != 0) {
            ecs::SpawnNow(handle);
            if (runtime.Valid(handle)) runtime.Schedule(handle, FirstDeadline(definition.intervalSeconds));
        }
    }
    return true;
}

void regen_free() {
    if (auto* world = ecs::MapWorld::instance_ptr()) world->SpawnRuntime().Clear();
}
void regen_reset(int x, int y) {
    if (auto* world = ecs::MapWorld::instance_ptr()) world->SpawnRuntime().ResetGlobal(x, y, NowPulse());
}

