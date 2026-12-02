#pragma once
#include <cstdint>

namespace ecs::map {
inline constexpr int32_t SectorSize = 6400, CellSize = 50;
// Packages retain the low 16 bits of each sector-grid coordinate. Explicit
// integer operations preserve the disk/index layout without union aliasing or
// implementation-defined signed bitfields.
constexpr uint32_t SectorPackage(int64_t x, int64_t y) noexcept {
    return uint32_t(uint16_t(x)) | (uint32_t(uint16_t(y)) << 16);
}
constexpr int32_t SectorPackageX(uint32_t package) noexcept {
    const auto value = int32_t(package & 0xffff);
    return value < 0x8000 ? value : value - 0x10000;
}
constexpr int32_t SectorPackageY(uint32_t package) noexcept {
    const auto value = int32_t(package >> 16);
    return value < 0x8000 ? value : value - 0x10000;
}
// World-coordinate division truncates toward zero before the grid is packed.
constexpr uint32_t SectorPackageAt(int32_t x, int32_t y) noexcept {
    return SectorPackage(x / SectorSize, y / SectorSize);
}
}
