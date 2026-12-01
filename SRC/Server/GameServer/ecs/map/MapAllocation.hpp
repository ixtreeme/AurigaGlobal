#pragma once
#include <utility>
#include <vector>
class SECTREE;
class SECTREE_MAP;

namespace ecs::map {
// ECS owns the allocation lease. Deleters release passive native facades only:
// no gameplay, registry access or callbacks, including during process shutdown.
struct MapAllocation {
    static constexpr bool in_place_delete = true;
    void* context{};
    SECTREE_MAP* map{};
    void (*freeMap)(void*, SECTREE_MAP*) noexcept{};
    void (*freeSector)(void*, SECTREE*) noexcept{};
    std::vector<SECTREE*> sectors;
    MapAllocation() = default;
    MapAllocation(const MapAllocation&) = delete;
    MapAllocation& operator=(const MapAllocation&) = delete;
    MapAllocation(MapAllocation&& other) noexcept
        : context(other.context), map(std::exchange(other.map, nullptr)), freeMap(other.freeMap),
          freeSector(other.freeSector), sectors(std::move(other.sectors)) { other.sectors.clear(); }
    MapAllocation& operator=(MapAllocation&&) = delete;
    ~MapAllocation() {
        for (auto* sector : sectors) freeSector(context, sector);
        if (map) freeMap(context, map);
    }
};
}
