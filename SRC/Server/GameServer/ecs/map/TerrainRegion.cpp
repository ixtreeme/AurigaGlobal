#include "TerrainRegion.hpp"
#include "MapRuntime.hpp"
#include "SectorCoordinates.hpp"
#include "SectorQueries.hpp"
#include "SectorTerrain.hpp"
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecs::map {
namespace {
struct Patch {
    SectorHandle sector;
    SectorTerrain before;
    std::vector<uint16_t> cells;
};
using Patches = std::vector<Patch>;

bool Active(const Runtime& runtime, MapHandle map) {
    return runtime.Valid(map) && !runtime.IsDraining(map);
}
bool Active(const Runtime& runtime, MapHandle map, SectorHandle sector) {
    const auto* life = runtime.ReadLifecycle(sector);
    return life && !life->closed && !life->destroying && runtime.ReadSector(sector).map == map;
}
bool Current(const Runtime& runtime, MapHandle map, const Patch& patch) {
    const auto* current = runtime.ReadTerrain(patch.sector);
    return Active(runtime, map, patch.sector) && current && current->attributes == patch.before.attributes &&
        current->revision == patch.before.revision && current->clone == patch.before.clone;
}
bool Int32(int64_t value) {
    return value >= std::numeric_limits<int32_t>::min() && value <= std::numeric_limits<int32_t>::max();
}
bool Truncate(float value, int32_t& result) {
    if (!std::isfinite(value) || double(value) < std::numeric_limits<int32_t>::min() ||
        double(value) > std::numeric_limits<int32_t>::max()) return false;
    result = static_cast<int32_t>(value);
    return true;
}
float Min(float a, float b) { return a < b ? a : b; }
float Max(float a, float b) { return a < b ? b : a; }

// Deliberately retain the old snapped footprint, 3.14f trigonometry and
// truncating free-angle raster. Changing those moves existing buildings/walls.
template<class Visit>
bool Raster(const TerrainRegionRect& rectangle, Visit&& visit) {
    if (rectangle.startX < 0 || rectangle.startY < 0 || rectangle.endX < rectangle.startX ||
        rectangle.endY < rectangle.startY) return false;
    const int64_t sx = int64_t(rectangle.startX) - rectangle.startX % CellSize;
    const int64_t sy = int64_t(rectangle.startY) - rectangle.startY % CellSize;
    const int64_t ex = int64_t(rectangle.endX) + rectangle.endX % CellSize;
    const int64_t ey = int64_t(rectangle.endY) + rectangle.endY % CellSize;
    if (!Int32(ex) || !Int32(ey)) return false;
    const int32_t cx = static_cast<int32_t>(sx / CellSize), cy = static_cast<int32_t>(sy / CellSize);
    const int32_t cw = static_cast<int32_t>((ex - sx) / CellSize), ch = static_cast<int32_t>((ey - sy) / CellSize);
    if (!cw || !ch) return true;
    if (int64_t(cw) * ch > TerrainRegion::MaxCells) return false;
    size_t cells{}, work{};
    const auto cell = [&](int64_t x, int64_t y) {
        if (++cells > TerrainRegion::MaxCells || ++work > TerrainRegion::MaxRasterWork || x < 0 || y < 0 ||
            !Int32(x * CellSize) || !Int32(y * CellSize)) return false;
        return visit(static_cast<int32_t>(x), static_cast<int32_t>(y));
    };
    const int32_t rotation = rectangle.rotation % 360;
    if (rotation % 90 == 0) {
        const auto quarter = rotation / 90;
        if (quarter == 1 || quarter == 3) {
            for (int32_t x = 0; x < ch; ++x) {
                if (++work > TerrainRegion::MaxRasterWork) return false;
                for (int32_t y = 0; y < cw; ++y) if (!cell(int64_t(cx) + x, int64_t(cy) + y)) return false;
            }
        } else if (quarter == 0 || quarter == 2) {
            for (int32_t x = 0; x < cw; ++x) {
                if (++work > TerrainRegion::MaxRasterWork) return false;
                for (int32_t y = 0; y < ch; ++y) if (!cell(int64_t(cx) + x, int64_t(cy) + y)) return false;
            }
        }
        return true;
    }

    const float sine = sinf(float(rotation) / 180.0f * 3.14f);
    const float cosine = cosf(float(rotation) / 180.0f * 3.14f);
    const float fx1 = (-cw / 2) * sine + (-ch / 2) * cosine;
    const float fy1 = (-cw / 2) * cosine - (-ch / 2) * sine;
    const float fx2 = (+cw / 2) * sine + (-ch / 2) * cosine;
    const float fy2 = (+cw / 2) * cosine - (-ch / 2) * sine;
    const float fx3 = (-cw / 2) * sine + (+ch / 2) * cosine;
    const float fy3 = (-cw / 2) * cosine - (+ch / 2) * sine;
    const float fx4 = (+cw / 2) * sine + (+ch / 2) * cosine;
    const float fy4 = (+cw / 2) * cosine - (+ch / 2) * sine;
    const float fdx1 = fx2 - fx1, fdy1 = fy2 - fy1, fdx2 = fx1 - fx3, fdy2 = fy1 - fy3;
    if (fdx1 == 0 || fdx2 == 0) return false;
    const float tilt1 = fdy1 / fdx1, tilt2 = fdy2 / fdx2;
    const float b1 = fy1 - tilt1 * fx1, b2 = fy1 - tilt2 * fx1;
    const float b3 = fy4 - tilt1 * fx4, b4 = fy4 - tilt2 * fx4;
    int32_t first{}, last{};
    if (!Truncate(Min(fx1, Min(fx2, Min(fx3, fx4))), first) ||
        !Truncate(Max(fx1, Max(fx2, Max(fx3, fx4))), last) ||
        int64_t(last) - first > TerrainRegion::MaxRasterWork) return false;
    for (int64_t i = first; i < last; ++i) {
        if (++work > TerrainRegion::MaxRasterWork) return false;
        const float y1 = tilt1 * static_cast<float>(i) + Min(b1, b3);
        const float y2 = tilt2 * static_cast<float>(i) + Min(b2, b4);
        const float y3 = tilt1 * static_cast<float>(i) + Max(b1, b3);
        const float y4 = tilt2 * static_cast<float>(i) + Max(b2, b4);
        int32_t iy1{}, iy2{}, iy3{}, iy4{};
        if (!Truncate(y1, iy1) || !Truncate(y2, iy2) || !Truncate(y3, iy3) || !Truncate(y4, iy4)) return false;
        const float maximum = std::abs(int64_t(iy1)) < std::abs(int64_t(iy2)) ? y1 : y2;
        const float minimum = std::abs(int64_t(iy3)) < std::abs(int64_t(iy4)) ? y3 : y4;
        int32_t low{}, high{};
        if (!Truncate(Min(minimum, maximum), low) || !Truncate(Max(minimum, maximum), high) ||
            int64_t(high) - low > TerrainRegion::MaxRasterWork - work) return false;
        for (int64_t j = low; j < high; ++j)
            if (!cell(int64_t(cx) + cw / 2 + i, int64_t(cy) + ch / 2 + j)) return false;
    }
    return true;
}

std::optional<Patches> Collect(const Runtime& runtime, MapHandle map, const TerrainRegionRect& rectangle) {
    if (!Active(runtime, map)) return std::nullopt;
    Patches patches;
    std::unordered_map<uint32_t, size_t> byPackage;
    uint32_t previousPackage{};
    size_t previous = std::numeric_limits<size_t>::max();
    const bool valid = Raster(rectangle, [&](int32_t x, int32_t y) {
        constexpr int32_t side = SectorSize / CellSize;
        // The retired sector ID had signed 16-bit coordinates. A positive
        // coordinate above that range must not wrap and edit a low sector.
        if (x / side > std::numeric_limits<int16_t>::max() ||
            y / side > std::numeric_limits<int16_t>::max()) return false;
        const uint32_t package = uint32_t(uint16_t(x / side)) | (uint32_t(uint16_t(y / side)) << 16);
        size_t index;
        if (previous != std::numeric_limits<size_t>::max() && previousPackage == package) index = previous;
        else if (const auto found = byPackage.find(package); found != byPackage.end()) index = found->second;
        else {
            const auto sector = runtime.Sector(map, package);
            const auto* terrain = runtime.ReadTerrain(sector);
            if (!Active(runtime, map, sector) || !terrain || !terrain->attributes) return false;
            index = patches.size();
            patches.push_back({sector, *terrain, {}});
            byPackage.emplace(package, index);
        }
        previous = index; previousPackage = package;
        patches[index].cells.push_back(static_cast<uint16_t>((y % side) * side + x % side));
        return true;
    });
    if (!valid || !Active(runtime, map)) return std::nullopt;
    for (const auto& patch : patches) if (!Current(runtime, map, patch)) return std::nullopt;
    return std::optional<Patches>{std::move(patches)};
}
}

bool TerrainRegion::Check(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags) const {
    runtime_.RequireOwner();
    const auto patches = Collect(runtime_, map, rectangle);
    if (!patches) return true;
    for (const auto& patch : *patches)
        for (const auto cell : patch.cells)
            if (patch.before.attributes->Get(cell % TerrainPage::Side, cell / TerrainPage::Side) & flags) return true;
    return false;
}
bool TerrainRegion::Set(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags) {
    return Apply(map, rectangle, flags, false);
}
bool TerrainRegion::Remove(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags) {
    return Apply(map, rectangle, flags, true);
}
bool TerrainRegion::Apply(MapHandle map, const TerrainRegionRect& rectangle, uint32_t flags, bool remove) {
    runtime_.RequireOwner();
    queries::RequireMutable();
    auto patches = Collect(runtime_, map, rectangle);
    if (!patches) return false;
    std::vector<SectorTerrain> replacements;
    replacements.reserve(patches->size());
    for (const auto& patch : *patches) {
        replacements.push_back(patch.before);
        auto& next = replacements.back();
        for (const auto cell : patch.cells)
            Terrain::Write(next, cell % TerrainPage::Side, cell / TerrainPage::Side, flags, remove);
    }
    if (!Active(runtime_, map)) return false;
    std::vector<SectorTerrain*> targets;
    targets.reserve(patches->size());
    for (const auto& patch : *patches) {
        if (!Current(runtime_, map, patch)) return false;
        const auto target = runtime_.Access(patch.sector);
        if (!target || !target.terrain) return false;
        targets.push_back(target.terrain);
    }
    // No callbacks or allocations below this point. Shared page replacement
    // and revision publication are noexcept across every validated sector.
    for (size_t i = 0; i < targets.size(); ++i) {
        targets[i]->attributes = std::move(replacements[i].attributes);
        targets[i]->revision = replacements[i].revision;
    }
    return true;
}
}
