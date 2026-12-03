#pragma once
#include "../map/MapRuntime.hpp"
#include "../map/SectorMembership.hpp"
#include <functional>

namespace ecs::map_files {
bool ReadSettings(int32_t index, const char* filename, map::MapSettings& settings);
bool ReadRegion(map::Runtime& runtime, const char* filename, map::MapSettings& settings, const char* name);
// Optional named dungeon areas. Missing/invalid files return false; boot keeps
// the established policy of continuing without an optional area file.
bool ReadAreas(map::Runtime& runtime, int32_t index, const char* filename);
bool ReadTerrain(map::Runtime& runtime, map::MapHandle map, const char* filename, const map::MapSettings& settings);
bool WriteTerrainImage(const map::Runtime& runtime, map::MapHandle map, const char* filename);

struct BootstrapHooks {
    std::function<bool(int32_t)> hosts;
    std::function<void(const char*, int32_t, int32_t, int32_t, bool)> loadSpawns;
};
// Loads definitions for remote maps too. A terrain failure retires only the
// newly published generation; previously loaded maps remain a committed prefix.
bool LoadWorld(map::Runtime& runtime, map::Membership& membership,
    const char* indexFile, const char* basePath, const BootstrapHooks& hooks, bool diagnostics = false);
// Process binding supplies the existing world, hosting and spawn policies.
bool LoadWorld(const char* indexFile, const char* basePath);
}
