#pragma once
#include <cstdint>

namespace ecs::map {
inline constexpr int32_t SectorSize = 6400, CellSize = 50;
// Matches the existing signed 16-bit SECTREEID coordinate layout, including
// truncating division and coordinate wrapping. No native facade is required.
constexpr uint32_t SectorPackageAt(int32_t x, int32_t y) {
    return uint32_t(uint16_t(x / SectorSize)) | (uint32_t(uint16_t(y / SectorSize)) << 16);
}
}
