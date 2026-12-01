#pragma once
#include "MapRuntime.hpp"
#include "SectorCoordinates.hpp"
#include <variant>

namespace ecs::map {
// Fixed sector page. Only Terrain may write; worker snapshots retain a const
// page and force subsequent owner writes to detach. Uniform/byte/word pages
// keep the memory savings of the map format without truncating later writes.
class TerrainPage {
public:
    static constexpr uint32_t Side = SectorSize / CellSize;
    static constexpr uint32_t Cells = Side * Side;
    explicit TerrainPage(uint32_t uniform = 0) : cells_(uniform) {}
    explicit TerrainPage(std::span<const uint32_t> cells);
    uint32_t Get(uint32_t x, uint32_t y) const;
    bool CopyRow(uint32_t y, std::span<uint32_t> row) const;
    size_t DataBytes() const;
private:
    friend class Terrain;
    uint32_t Read(uint32_t offset) const;
    void Write(uint32_t offset, uint32_t value);
    std::variant<uint32_t, std::vector<uint8_t>, std::vector<uint16_t>, std::vector<uint32_t>> cells_;
};
struct TerrainSnapshot {
    SectorHandle sector;
    uint64_t revision{};
    std::shared_ptr<const TerrainPage> page;
    uint32_t Get(int32_t x, int32_t y) const;
};
class Terrain {
public:
    explicit Terrain(Runtime& runtime) : runtime_(runtime) {}
    uint32_t Get(SectorHandle sector, int32_t x, int32_t y) const;
    uint32_t At(int32_t mapIndex, int32_t x, int32_t y) const;
    bool Movable(int32_t mapIndex, int32_t x, int32_t y, uint32_t blockedFlags) const;
    TerrainSnapshot Capture(SectorHandle sector) const;
    bool Current(const TerrainSnapshot& snapshot) const;
    bool Bind(SectorHandle sector, std::span<const uint32_t> cells);
    bool Set(SectorHandle sector, uint32_t x, uint32_t y, uint32_t flags);
    bool Remove(SectorHandle sector, uint32_t x, uint32_t y, uint32_t flags);

    // Construction staging uses the same page implementation; published callers
    // enter through a generation above. No second native terrain store exists.
    static void Bind(SectorTerrain& state, std::span<const uint32_t> cells);
    static void Share(SectorTerrain& target, const SectorTerrain& source);
    static uint32_t Get(const SectorTerrain& state, int32_t x, int32_t y);
    static bool Write(SectorTerrain& state, uint32_t x, uint32_t y, uint32_t flags, bool remove);
private:
    Runtime& runtime_;
};
}
