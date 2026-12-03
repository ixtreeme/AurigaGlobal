#include "MapFileService.hpp"
#include "../map/SectorQueries.hpp"
#include "../../core/JsonFile.h"
#include <Core/Logging.hpp>
#include <filesystem>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace ecs::map_files {
namespace {
using Json = nlohmann::json;

bool Document(const char* filename, Json& doc) {
    if (!filename || !*filename) return false;
    try {
        return JsonFile::Load(filename, doc) && doc.is_object();
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    } catch (const Json::exception&) {
        return false;
    }
}

bool Coordinate(int64_t value, int32_t& result) {
    if (value < std::numeric_limits<int32_t>::min() || value > std::numeric_limits<int32_t>::max()) return false;
    result = static_cast<int32_t>(value);
    return true;
}

bool Integer(const Json& value, int32_t& result) {
    if (value.is_number_unsigned()) {
        const auto number = value.get<uint64_t>();
        if (number > static_cast<uint64_t>(std::numeric_limits<int32_t>::max())) return false;
        result = static_cast<int32_t>(number);
        return true;
    }
    return value.is_number_integer() && Coordinate(value.get<int64_t>(), result);
}

bool OptionalInteger(const Json& object, const char* key, int32_t& result) {
    const auto value = object.find(key);
    if (value == object.end()) { result = 0; return true; }
    return Integer(*value, result);
}

bool PairShape(const Json& value) { return value.is_array() && value.size() >= 2; }
bool Pair(const Json& value, int32_t& x, int32_t& y) {
    return PairShape(value) && Integer(value[0], x) && Integer(value[1], y);
}
bool World(int32_t base, int32_t cells, int32_t& result) {
    return Coordinate(int64_t(base) + int64_t(cells) * 100, result);
}
}

bool ReadSettings(int32_t index, const char* filename, map::MapSettings& settings) {
    settings = {};
    settings.index = index;
    Json doc;
    if (!Document(filename, doc)) return false;
    const auto size = doc.find("map_size");
    int32_t cellsX{}, cellsY{};
    if (size == doc.end() || !Pair(*size, cellsX, cellsY)) return false;
    map::Geometry geometry{};
    if (!OptionalInteger(doc, "cell_scale", geometry.cellScale)) return false;
    const auto base = doc.find("base_position");
    // Absent/short optional coordinate arrays retain the original zero default.
    if (base != doc.end() && PairShape(*base) && !Pair(*base, geometry.baseX, geometry.baseY)) return false;
    const int64_t unit = int64_t(geometry.cellScale) * 128;
    if (unit <= 0 || cellsX <= 0 || cellsY <= 0 ||
        int64_t(cellsX) > std::numeric_limits<int32_t>::max() / unit ||
        int64_t(cellsY) > std::numeric_limits<int32_t>::max() / unit) return false;
    geometry.width = static_cast<int32_t>(unit * cellsX);
    geometry.height = static_cast<int32_t>(unit * cellsY);
    if (!map::Catalog::ValidGeometry(geometry)) return false;
    settings.geometry = geometry;
    return true;
}

bool ReadRegion(map::Runtime& maps, const char* filename, map::MapSettings& settings, const char* name) {
    maps.RequireOwner();
    map::queries::RequireMutable();
    if (!name || !*name) return false;
    Json doc;
    if (!Document(filename, doc)) return false;
    map::Definition definition;
    definition.index = settings.index;
    definition.name = name;
    definition.geometry = settings.geometry;
    auto& geometry = definition.geometry;
    int32_t x{}, y{};
    const auto spawn = doc.find("spawn");
    if (spawn != doc.end() && PairShape(*spawn) && !Pair(*spawn, x, y)) return false;
    if (!World(geometry.baseX, x, geometry.spawnX) || !World(geometry.baseY, y, geometry.spawnY)) return false;
    geometry.spawnZ = 0;
    const auto empire = doc.find("empire_spawn");
    if (empire != doc.end() && empire->is_array() && empire->size() >= 3) {
        definition.separateEmpireSpawns = true;
        for (size_t i = 0; i < definition.empireSpawns.size(); ++i) {
            const auto& position = (*empire)[i];
            // Incomplete empire rows select the common spawn, as before.
            if (!PairShape(position)) { definition.separateEmpireSpawns = false; break; }
            int32_t cellX{}, cellY{};
            auto& target = definition.empireSpawns[i];
            if (!Pair(position, cellX, cellY) ||
                !World(geometry.baseX, cellX, target.x) || !World(geometry.baseY, cellY, target.y)) return false;
            target.z = 0;
        }
    }
    const auto publishedGeometry = geometry;
    if (!maps.Metadata().Define(std::move(definition))) return false;
    settings.geometry = publishedGeometry;
    return true;
}

bool ReadAreas(map::Runtime& maps, int32_t index, const char* filename) {
    maps.RequireOwner();
    map::queries::RequireMutable();
    if (index <= 0) return false;
    Json doc;
    if (!Document(filename, doc)) return false;
    const auto positions = doc.find("positions");
    if (positions == doc.end() || !positions->is_array()) return false;
    std::vector<std::pair<std::string, map::Area>> areas;
    areas.reserve(positions->size());
    for (const auto& entry : *positions) {
        if (!entry.is_object()) return false;
        std::string name;
        if (const auto value = entry.find("name"); value != entry.end()) {
            if (!value->is_string()) return false;
            name = value->get<std::string>();
        }
        int32_t x{}, y{}, sx{}, sy{}, direction{};
        if (!OptionalInteger(entry, "x", x) || !OptionalInteger(entry, "y", y) ||
            !OptionalInteger(entry, "sx", sx) || !OptionalInteger(entry, "sy", sy) ||
            !OptionalInteger(entry, "dir", direction)) return false;
        map::Area area{};
        if (!Coordinate(int64_t(x) - sx, area.sx) || !Coordinate(int64_t(y) - sy, area.sy) ||
            !Coordinate(int64_t(x) + sx, area.ex) || !Coordinate(int64_t(y) + sy, area.ey)) return false;
        area.dir = direction;
        areas.emplace_back(std::move(name), area);
    }
    // Validate the whole optional file before publishing. Catalog's ordered
    // map preserves lexical iteration and first-name-wins duplicate behavior.
    for (auto& [name, area] : areas) maps.Metadata().AddArea(index, std::move(name), area);
    LOG_TRACE("Dungeon Position Load [{:3}]{} count {}", index, filename, areas.size());
    return true;
}
}
