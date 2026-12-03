#pragma once
#include "LostCastleLayout.hpp"
#include "../ecs/map/MapRuntime.hpp"
#include "../ecs/map/MapTypes.hpp"
#include "../ecs/map/TerrainRegion.hpp"
#include <type_traits>
#include <utility>

namespace LostCastleTerrain {
// Every fallible preparation step after private-map creation must finish as a
// refused entry, allowing the item-entry job to release its reservation. Even
// an exception cannot bypass retirement of the unpublished dungeon.
template<class Build, class Cancel>
auto Preflight(Build&& build, Cancel&& cancel) -> std::invoke_result_t<Build>
{
    try {
        auto result = std::forward<Build>(build)();
        if (result) return result;
    } catch (...) {}
    try { std::forward<Cancel>(cancel)(); } catch (...) {}
    return {};
}

// Barrier continuations use their captured run-map generation. Resolving an
// integer index here could open a same-index successor dungeon instead.
inline bool ApplyBlockRect(ecs::map::Runtime& runtime, ecs::map::MapHandle source,
    const LostCastleLayout::Tile& tile, bool block)
{
    const auto* map = runtime.GeometryOf(source);
    if (!map) return false;
    const int64_t sx = int64_t(map->baseX) + int64_t(tile.start.x) * 100;
    const int64_t sy = int64_t(map->baseY) + int64_t(tile.start.y) * 100;
    const int64_t ex = int64_t(map->baseX) + int64_t(tile.end.x) * 100;
    const int64_t ey = int64_t(map->baseY) + int64_t(tile.end.y) * 100;
    if (!std::in_range<int32_t>(sx) || !std::in_range<int32_t>(sy) ||
        !std::in_range<int32_t>(ex) || !std::in_range<int32_t>(ey)) return false;
    const ecs::map::TerrainRegionRect region{int32_t(sx), int32_t(sy), int32_t(ex), int32_t(ey), 0};
    ecs::map::TerrainRegion terrain{runtime};
    return block ? terrain.Set(source, region, ATTR_BLOCK) : terrain.Remove(source, region, ATTR_BLOCK);
}
}
