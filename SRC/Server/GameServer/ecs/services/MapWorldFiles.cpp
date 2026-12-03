#include "MapFileService.hpp"
#include "../map/MapBootstrap.hpp"
#include "../map/MapLifecycle.hpp"
#include "../map/SectorQueries.hpp"
#include <Core/Logging.hpp>
#include "../../core/JsonFile.h"
#include <nlohmann/json.hpp>
#include <limits>
#include <string>
#include <vector>

namespace ecs::map_files {
bool LoadWorld(map::Runtime& runtime, map::Membership& membership,
    const char* indexFile, const char* basePath, const BootstrapHooks& hooks, bool diagnostics) {
    runtime.RequireOwner();
    map::queries::RequireMutable();
    if (!indexFile || !*indexFile || !basePath || !*basePath || !hooks.hosts || !hooks.loadSpawns)
        return false;
    // Keep callbacks alive even when one replaces its caller's function slot.
    const auto policy = hooks;
    nlohmann::json doc;
    if (!JsonFile::Load(indexFile, doc) || !doc.contains("maps") || !doc["maps"].is_array())
        return false;
    struct Entry { int32_t index; std::string name; };
    std::vector<Entry> entries;
    try {
        for (const auto& entry : doc["maps"]) {
            int32_t index{};
            if (const auto value = entry.find("index"); value != entry.end()) {
                if (value->is_number_unsigned()) {
                    const auto number = value->get<uint64_t>();
                    if (number > uint64_t(std::numeric_limits<int32_t>::max())) return false;
                    index = static_cast<int32_t>(number);
                } else if (value->is_number_integer()) {
                    const auto number = value->get<int64_t>();
                    if (number < std::numeric_limits<int32_t>::min() || number > std::numeric_limits<int32_t>::max())
                        return false;
                    index = static_cast<int32_t>(number);
                } else return false;
            }
            auto name = entry.value("name", std::string{});
            if (!name.empty()) entries.push_back({index, std::move(name)});
        }
    } catch (const nlohmann::json::exception&) {
        return false;
    }
    if (diagnostics) LOG_INFO("[BUILD] Build {} {}", indexFile, basePath);
    for (const auto& entry : entries) {
        const auto directory = std::string(basePath) + "/" + entry.name;
        const auto path = [&](const char* leaf) { return directory + "/" + leaf; };
        map::MapSettings settings;
        if (!ReadSettings(entry.index, path("setting.json").c_str(), settings) ||
            !ReadRegion(runtime, path("town.json").c_str(), settings, entry.name.c_str()))
            return false;
        if (!policy.hosts(entry.index)) continue;
        const auto published = map::Bootstrap(runtime).Create(entry.index, entry.index, settings.geometry);
        if (!published) return false;
        const auto current = [&] {
            return runtime.Valid(published.map) && !runtime.IsDraining(published.map) &&
                runtime.Find(entry.index) == published.map;
        };
        if (!ReadTerrain(runtime, published.map, path("server_attr").c_str(), settings)) {
            if (runtime.Valid(published.map)) {
                map::lifecycle::Drain(runtime, membership, published.map);
                map::Bootstrap(runtime).Retire(published.map);
            }
            LOG_ERROR("Map terrain load failed {}", entry.index);
            return false;
        }
        struct SpawnFile { const char* name; bool boss; };
        constexpr SpawnFile files[]{{"regen.json", false}, {"npc.json", false}, {"boss.json", true}, {"stone.json", false}};
        for (const auto& file : files) {
            if (!current()) return false;
            policy.loadSpawns(path(file.name).c_str(), settings.index,
                settings.geometry.baseX, settings.geometry.baseY, file.boss);
        }
        if (!current()) return false;
        ReadAreas(runtime, entry.index, path("dungeon.json").c_str());
        if (!current()) return false;
    }
    LOG_INFO("MAP_WORLD_ECS_ONLY=true maps={} sectors={}", runtime.MapCount(), runtime.SectorCount());
    return true;
}
}
