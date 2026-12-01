#pragma once
#include <utility>
#include <vector>

namespace ecs::map {
// Optional diagnostic attachment lease. Normal map publication has no external
// allocations. Diagnostic deleters are passive, including during shutdown.
struct MapAllocation {
    static constexpr bool in_place_delete = true;
    void* context{};
    void* map{};
    void (*freeMap)(void*, void*) noexcept{};
    void (*freeSector)(void*, void*) noexcept{};
    std::vector<void*> sectors;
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
