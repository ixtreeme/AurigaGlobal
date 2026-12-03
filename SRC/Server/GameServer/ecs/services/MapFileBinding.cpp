#include "../../core/stdafx.h"
#include "MapFileService.hpp"
#include "MapWorld.hpp"
#include "../../core/config.h"
#include "../../world/regen.h"

namespace ecs::map_files {
bool LoadWorld(const char* indexFile, const char* basePath) {
    auto& world = MapWorld::instance();
    return LoadWorld(world.MapRuntime(), world.MembershipOps(), indexFile, basePath, {
        [](int32_t index) { return map_allow_find(index); },
        [](const char* file, int32_t index, int32_t baseX, int32_t baseY, bool boss) {
#ifdef ENABLE_ATLAS_BOSS
            regen_load(file, index, baseX, baseY, boss);
#else
            regen_load(file, index, baseX, baseY);
#endif
        }}, bool(test_server));
}
}
