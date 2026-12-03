#pragma once
#include "MapHandles.hpp"
#include <cstddef>
#include <cstdint>

namespace ecs::map {
class Runtime;

struct TerrainRegionRect {
    int32_t startX{}, startY{}, endX{}, endY{}, rotation{};
};

// Published map generations own every cell in a region. The established
// footprint rounding and raster order are retained; a missing/closed sector or
// unbound terrain rejects the entire operation, rather than a partial write.
class TerrainRegion {
public:
    explicit TerrainRegion(Runtime& runtime) : runtime_(runtime) {}
    static constexpr size_t MaxCells = 4 * 1024 * 1024;
    static constexpr size_t MaxRasterWork = 8 * 1024 * 1024;

    // Fail closed: true means the requested flags are present OR the footprint
    // cannot be validated. A valid empty footprint is clear.
    bool Check(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags) const;
    // Valid no-op writes succeed. Allocation failure propagates before commit;
    // no live page or revision changes until every replacement page is ready.
    bool Set(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags);
    bool Remove(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags);

private:
    bool Apply(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags, bool remove);
    Runtime& runtime_;
};
}
