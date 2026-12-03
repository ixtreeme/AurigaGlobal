#pragma once
#include <common/service.h>
#include <entt/entity/entity.hpp>
#include <cstdint>

// Stable content/statistics type identifiers. Spawn state and deadlines live
// in ecs::spawn::Runtime; no regen pointers or generic event timers remain.
enum {
    REGEN_TYPE_MOB,
    REGEN_TYPE_GROUP,
    REGEN_TYPE_EXCEPTION,
    REGEN_TYPE_GROUP_GROUP,
    REGEN_TYPE_ANYWHERE,
    REGEN_TYPE_MAX_NUM
};

#ifdef ENABLE_ATLAS_BOSS
bool regen_load(const char* filename, int32_t mapIndex, int baseX, int baseY, bool bossFile = false);
#else
bool regen_load(const char* filename, int32_t mapIndex, int baseX, int baseY);
#endif
bool regen_do(const char* filename, int32_t mapIndex, int baseX, int baseY,
    entt::entity dungeon = entt::null, bool once = true);
bool regen_load_in_file(const char* filename, int32_t mapIndex, int baseX, int baseY);
void regen_free();
bool is_regen_exception(int32_t x, int32_t y);
void regen_reset(int x, int y);
