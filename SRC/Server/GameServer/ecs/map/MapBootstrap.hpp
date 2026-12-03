#pragma once
#include "MapRuntime.hpp"
#include <array>

namespace ecs::map {
struct PublishedMap {
    MapHandle map;
    int32_t index{};
    explicit operator bool() const { return bool(map); }
};
class Bootstrap {
public:
    explicit Bootstrap(Runtime& runtime) : runtime_(runtime) {}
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
};
}
