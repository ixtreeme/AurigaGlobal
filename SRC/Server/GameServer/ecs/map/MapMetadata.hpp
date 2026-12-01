#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ecs::map {
struct Point { int32_t x{}, y{}, z{}; bool operator==(const Point&) const = default; };
struct Geometry {
    static constexpr bool in_place_delete = true;
    int32_t baseX{}, baseY{}, width{}, height{}, cellScale{};
    int32_t spawnX{}, spawnY{}, spawnZ{};
    bool operator==(const Geometry&) const = default;
};
// Transient bootstrap input, not a second live map-settings store.
struct MapSettings { int32_t index{}; Geometry geometry; };
struct Definition {
    static constexpr bool in_place_delete = true;
    int32_t index{};
    std::string name;
    Geometry geometry;
    std::array<Point, 3> empireSpawns{};
    bool separateEmpireSpawns{};
    int32_t MinX() const { return geometry.baseX; }
    int32_t MinY() const { return geometry.baseY; }
    int32_t MaxX() const { return int32_t(int64_t(geometry.baseX) + geometry.width); }
    int32_t MaxY() const { return int32_t(int64_t(geometry.baseY) + geometry.height); }
};
struct Area { int32_t sx{}, sy{}, ex{}, ey{}, dir{}; };
struct DungeonAreas {
    static constexpr bool in_place_delete = true;
    std::map<std::string, Area> values;
};
struct AtlasMarker {
    uint8_t type{};
    uint32_t nameId{};
    std::string name;
    int32_t x{}, y{}, time{};
};
struct NpcAtlas { static constexpr bool in_place_delete = true; std::vector<AtlasMarker> values; };
struct BossAtlas { static constexpr bool in_place_delete = true; std::vector<AtlasMarker> values; };
struct Restart { uint8_t empire{}; Point cells; };
}
