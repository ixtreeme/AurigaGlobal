#pragma once
#include "MapRuntime.hpp"
#include <array>

namespace ecs::map {
// Optional diagnostic allocation hooks; normal worlds leave these empty.
struct MapAdapters {
    void* context{};
    void* (*newMap)(void*){};
    void* (*newSector)(void*){};
    void (*freeMap)(void*, void*) noexcept{};
    void (*freeSector)(void*, void*) noexcept{};
    void (*bindMap)(void*, Runtime&, MapHandle, const Geometry*) noexcept{};
    void (*bindSector)(void*, uint32_t, SectorHandle, SectorAccess) noexcept{};
};
struct PublishedMap {
    MapHandle map;
    int32_t index{};
    explicit operator bool() const { return bool(map); }
};
class Bootstrap {
public:
    explicit Bootstrap(Runtime& runtime) : runtime_(runtime) {}
    Bootstrap(Runtime& runtime, MapAdapters adapters) : runtime_(runtime), adapters_(adapters) {}
    // The existing grid footprint and one-ring/callback order are retained.
    static std::vector<uint32_t> Grid(const Geometry& geometry);
    PublishedMap Create(int32_t index, int32_t sourceIndex, const Geometry& geometry);
    PublishedMap Clone(MapHandle source, int capacity = 10000);
    bool Retire(MapHandle map, bool recyclePrivateIndex = false);
private:
    struct Seed { uint32_t package; SectorSeed state; std::array<uint32_t, 9> neighborPackages{}; };
    PublishedMap Publish(int32_t index, int32_t sourceIndex, const Geometry& geometry,
        std::vector<Seed>& seeds, const Snapshot* source = nullptr);
    Runtime& runtime_;
    MapAdapters adapters_{};
};
}
