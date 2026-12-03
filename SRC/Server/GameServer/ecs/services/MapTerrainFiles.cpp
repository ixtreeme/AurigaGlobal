#include "../../core/stdafx.h"
#include "MapFileService.hpp"
#include "../map/MapTypes.hpp"
#include "../map/SectorQueries.hpp"
#include "../map/SectorTerrain.hpp"
#include "../../core/FileHandle.h"
#include "../../core/lzo_manager.h"
#include <Base/targa.h>
#include <Core/Logging.hpp>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace ecs::map_files {
namespace {
constexpr uint32_t PageSide = map::TerrainPage::Side;
constexpr size_t PageCells = map::TerrainPage::Cells;
constexpr size_t PageBytes = PageCells * sizeof(uint32_t);

bool ReadWord(std::FILE* file, uint32_t& value) {
    std::array<uint8_t, 4> bytes{};
    if (std::fread(bytes.data(), 1, bytes.size(), file) != bytes.size()) return false;
    value = uint32_t(bytes[0]) | (uint32_t(bytes[1]) << 8) |
        (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
    return true;
}

uint32_t Package(const map::MapSettings& settings, uint32_t x, uint32_t y) {
    // Divide the base first, then add page offsets. Combining world-coordinate
    // addition and division changes the legacy footprint for unaligned bases.
    return map::SectorPackage(int64_t(settings.geometry.baseX / map::SectorSize) + x,
        int64_t(settings.geometry.baseY / map::SectorSize) + y);
}

bool ReadRaidTerrain(map::Runtime& runtime, map::MapHandle handle, const char* filename,
    const map::MapSettings& settings) {
    auto file = auriga::OpenFile(std::string(filename) + ".raw", "rb");
    std::array<char, 4> magic{};
    uint32_t width{}, height{};
    if (!file || std::fread(magic.data(), 1, magic.size(), file.get()) != magic.size() ||
        std::memcmp(magic.data(), "AER1", magic.size()) != 0 || !ReadWord(file.get(), width) ||
        !ReadWord(file.get(), height) || width != 2048 || height != 2560) {
        LOG_ERROR("ECLIPSE_ATTRIBUTE_INVALID {}", filename);
        return false;
    }
    std::vector<uint8_t> grid(size_t(width) * height);
    if (std::fread(grid.data(), 1, grid.size(), file.get()) != grid.size()) return false;
    std::vector<uint32_t> page(PageCells);
    map::Terrain terrain(runtime);
    for (uint32_t sy = 0; sy < height / PageSide; ++sy) {
        for (uint32_t sx = 0; sx < width / PageSide; ++sx) {
            const auto sector = runtime.Sector(handle, Package(settings, sx, sy));
            if (!sector) return false;
            for (uint32_t y = 0; y < PageSide; ++y)
                for (uint32_t x = 0; x < PageSide; ++x)
                    page[y * PageSide + x] = grid[size_t(sy * PageSide + y) * width + sx * PageSide + x]
                        ? ATTR_BLOCK : 0;
            if (!terrain.Bind(sector, page)) return false;
        }
    }
    LOG_INFO("ECLIPSE_ATTRIBUTE_OK {}x{}", width, height);
    return true;
}
}

bool ReadTerrain(map::Runtime& runtime, map::MapHandle handle, const char* filename,
    const map::MapSettings& settings) {
    runtime.RequireOwner();
    map::queries::RequireMutable();
    if (!filename || !*filename || !runtime.Valid(handle)) return false;
    if (settings.index == 430) return ReadRaidTerrain(runtime, handle, filename, settings);

    auto file = auriga::OpenFile(filename, "rb");
    if (!file) {
        LOG_ERROR("ReadTerrain: cannot open {}", filename);
        return false;
    }
    uint32_t width{}, height{};
    // The disk header is two signed 32-bit little-endian page counts. Preserve
    // a zero axis as a successful empty import: bootstrap fixtures and hosted
    // map lifecycle setup intentionally use this format without terrain pages.
    if (!ReadWord(file.get(), width) || !ReadWord(file.get(), height) ||
        width > uint32_t(std::numeric_limits<int32_t>::max()) ||
        height > uint32_t(std::numeric_limits<int32_t>::max())) return false;
    if (!width || !height) return true;

    std::vector<uint8_t> compressed(LZOManager::instance().GetMaxCompressedSize(PageBytes));
    std::vector<uint32_t> page(PageCells);
    map::Terrain terrain(runtime);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const auto package = Package(settings, x, y);
            const auto sector = runtime.Sector(handle, package);
            if (!sector) {
                LOG_ERROR("ReadTerrain {}: missing sector package={:x} map={} page=({}, {}) grid=({}, {})",
                    filename, package, settings.index, x, y, width, height);
                return false;
            }
            uint32_t compressedSize{};
            if (!ReadWord(file.get(), compressedSize) || !compressedSize || compressedSize > compressed.size() ||
                std::fread(compressed.data(), 1, compressedSize, file.get()) != compressedSize) return false;
            lzo_uint decodedSize = PageBytes;
            if (!LZOManager::instance().Decompress(compressed.data(), compressedSize,
                    reinterpret_cast<uint8_t*>(page.data()), &decodedSize) || decodedSize != PageBytes) {
                LOG_ERROR("ReadTerrain {}: invalid terrain page ({}, {}) decoded bytes {}",
                    filename, x, y, decodedSize);
                return false;
            }
            if (!terrain.Bind(sector, page)) return false;
        }
    }
    // Earlier pages remain bound if a later page fails. The map-loading
    // coordinator owns publication rollback, as it did before this extraction.
    return true;
}

bool WriteTerrainImage(const map::Runtime& runtime, map::MapHandle handle, const char* filename) {
    runtime.RequireOwner();
    if (!filename || !*filename || !runtime.Valid(handle)) return false;
    const auto* geometry = runtime.GeometryOf(handle);
    if (!geometry) return false;
    // Retain the historical floor-to-25600 world units and 512-pixel scale.
    const int64_t blocksX = geometry->width / 128 / 200;
    const int64_t blocksY = geometry->height / 128 / 200;
    const int64_t width = blocksX * 512, height = blocksY * 512;
    if (width <= 0 || height <= 0 || width > std::numeric_limits<uint16_t>::max() ||
        height > std::numeric_limits<uint16_t>::max() ||
        width * height > std::numeric_limits<int>::max() ||
        uint64_t(width * height) > std::numeric_limits<size_t>::max() / sizeof(uint32_t)) {
        LOG_ERROR("WriteTerrainImage: unsupported image dimensions {}x{} for {}", width, height, filename);
        return false;
    }

    CTargaImage image;
    image.Create(int(width), int(height));
    auto* pixels = reinterpret_cast<uint32_t*>(image.GetBasePointer());
    std::array<uint32_t, PageSide> row{};
    // CTargaImage initializes its buffer to transparent zero. Missing sectors
    // and unbound pages retain those pixels at their actual coordinates; the
    // old advancing pointer instead shifted subsequent page data into holes.
    for (int64_t sy = 0; sy < blocksY * 4; ++sy) {
        for (int64_t sx = 0; sx < blocksX * 4; ++sx) {
            const auto package = map::SectorPackage(int64_t(geometry->baseX / map::SectorSize) + sx,
                int64_t(geometry->baseY / map::SectorSize) + sy);
            const auto sector = runtime.Sector(handle, package);
            const auto* terrain = sector ? runtime.ReadTerrain(sector) : nullptr;
            const auto* page = terrain ? terrain->attributes.get() : nullptr;
            if (!page) continue;
            for (uint32_t y = 0; y < PageSide; ++y) {
                if (!page->CopyRow(y, row)) continue;
                const auto offset = size_t(sy * PageSide + y) * size_t(width) + size_t(sx * PageSide);
                for (uint32_t x = 0; x < PageSide; ++x) {
                    const auto flags = row[x];
                    pixels[offset + x] = flags & ATTR_WATER ? 0xff0000ff :
                        flags & ATTR_BANPK ? 0xff00ff00 : flags & ATTR_BLOCK ? 0xffff0000 : 0xffffffff;
                }
            }
        }
    }
    if (!image.Save(filename)) {
        LOG_ERROR("WriteTerrainImage: cannot save {}", filename);
        return false;
    }
    LOG_INFO("WriteTerrainImage: saved {}x{} to {}", width, height, filename);
    return true;
}
}
