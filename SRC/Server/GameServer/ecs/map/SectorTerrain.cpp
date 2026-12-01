#include "SectorTerrain.hpp"
#include "SectorQueries.hpp"
#include "../ai/AIRuntimeHooks.hpp"
#include <algorithm>
#include <stdexcept>

namespace ecs::map {
namespace {
const SectorTerrain* TerrainAt(Runtime& runtime, int32_t index, int32_t x, int32_t y) {
    struct Last {
        const Runtime* runtime{};
        uint64_t epoch{};
        int32_t index{};
        uint32_t package{};
        SectorHandle sector;
    };
    static thread_local Last last;
    const auto package = SectorPackageAt(x, y);
    // As with the native directory cache, spatial/lifetime changes invalidate
    // the key. Even a cache hit resolves a complete generation on the owner;
    // reusing the Runtime's address cannot cross its world boundary.
    if (last.runtime == &runtime && last.epoch == ai_runtime::spatialEpoch && last.index == index && last.package == package)
        if (const auto* state = runtime.ReadTerrain(last.sector)) return state;
    const auto sector = runtime.Locate(index, package);
    last = {&runtime, ai_runtime::spatialEpoch, index, package, sector};
    return runtime.ReadTerrain(sector);
}
}
TerrainPage::TerrainPage(std::span<const uint32_t> cells) {
    if (cells.size() != Cells) throw std::invalid_argument("terrain page must contain 128x128 cells");
    if (std::all_of(cells.begin(), cells.end(), [&](uint32_t value) { return value == cells.front(); })) {
        cells_ = cells.front(); return;
    }
    uint32_t bits = 0; for (auto value : cells) bits |= value;
    if (bits <= UINT8_MAX) cells_ = std::vector<uint8_t>(cells.begin(), cells.end());
    else if (bits <= UINT16_MAX) cells_ = std::vector<uint16_t>(cells.begin(), cells.end());
    else cells_ = std::vector<uint32_t>(cells.begin(), cells.end());
}
uint32_t TerrainPage::Read(uint32_t offset) const {
    switch (cells_.index()) {
        case 0: return std::get<0>(cells_);
        case 1: return std::get<1>(cells_)[offset];
        case 2: return std::get<2>(cells_)[offset];
        default: return std::get<3>(cells_)[offset];
    }
}
uint32_t TerrainPage::Get(uint32_t x, uint32_t y) const {
    return x < Side && y < Side ? Read(y * Side + x) : 0;
}
bool TerrainPage::CopyRow(uint32_t y, std::span<uint32_t> row) const {
    if (y >= Side || row.size() < Side) return false;
    for (uint32_t x = 0; x < Side; ++x) row[x] = Read(y * Side + x);
    return true;
}
size_t TerrainPage::DataBytes() const {
    switch (cells_.index()) {
        case 0: return sizeof(uint32_t);
        case 1: return Cells * sizeof(uint8_t);
        case 2: return Cells * sizeof(uint16_t);
        default: return Cells * sizeof(uint32_t);
    }
}
void TerrainPage::Write(uint32_t offset, uint32_t value) {
    const uint32_t bits = value | (cells_.index() == 0 ? std::get<0>(cells_) : 0);
    const size_t required = bits <= UINT8_MAX ? 1 : bits <= UINT16_MAX ? 2 : 3;
    if (cells_.index() < required || cells_.index() == 0) {
        // Build before replacing the old representation. Promotion cannot lose
        // flags in neighboring cells and allocation failure leaves it intact.
        if (required == 1) {
            std::vector<uint8_t> copy(Cells);
            for (uint32_t i = 0; i < Cells; ++i) copy[i] = uint8_t(Read(i));
            cells_ = std::move(copy);
        } else if (required == 2) {
            std::vector<uint16_t> copy(Cells);
            for (uint32_t i = 0; i < Cells; ++i) copy[i] = uint16_t(Read(i));
            cells_ = std::move(copy);
        } else {
            std::vector<uint32_t> copy(Cells);
            for (uint32_t i = 0; i < Cells; ++i) copy[i] = Read(i);
            cells_ = std::move(copy);
        }
    }
    switch (cells_.index()) {
        case 1: std::get<1>(cells_)[offset] = uint8_t(value); break;
        case 2: std::get<2>(cells_)[offset] = uint16_t(value); break;
        default: std::get<3>(cells_)[offset] = value; break;
    }
}
uint32_t TerrainSnapshot::Get(int32_t x, int32_t y) const {
    return page && x >= 0 && y >= 0 ? page->Get((x % SectorSize) / CellSize, (y % SectorSize) / CellSize) : 0;
}
uint32_t Terrain::Get(const SectorTerrain& state, int32_t x, int32_t y) {
    if (!state.attributes || x < 0 || y < 0) return 0;
    // Uniform pages need no cell-coordinate calculation or representation walk.
    const auto& cells = state.attributes->cells_;
    const auto encoding = cells.index();
    if (encoding == 0) return std::get<0>(cells);
    // Nonnegative world coordinates wrap strictly inside the fixed page. Read
    // its encoded cell directly, avoiding a second bounds/representation walk.
    const uint32_t offset = ((y % SectorSize) / CellSize) * TerrainPage::Side + (x % SectorSize) / CellSize;
    switch (encoding) {
        case 1: return std::get<1>(cells)[offset];
        case 2: return std::get<2>(cells)[offset];
        default: return std::get<3>(cells)[offset];
    }
}
uint32_t Terrain::Get(SectorHandle sector, int32_t x, int32_t y) const {
    const auto* state = runtime_.ReadTerrain(sector);
    return state ? Get(*state, x, y) : 0;
}
uint32_t Terrain::At(int32_t mapIndex, int32_t x, int32_t y) const {
    const auto* state = TerrainAt(runtime_, mapIndex, x, y);
    return state ? Get(*state, x, y) : 0;
}
bool Terrain::Movable(int32_t mapIndex, int32_t x, int32_t y, uint32_t blockedFlags) const {
    const auto* state = TerrainAt(runtime_, mapIndex, x, y);
    return state && state->attributes && x >= 0 && y >= 0 && !(Get(*state, x, y) & blockedFlags);
}
TerrainSnapshot Terrain::Capture(SectorHandle sector) const {
    const auto* state = runtime_.ReadTerrain(sector);
    return state ? TerrainSnapshot{sector, state->revision, state->attributes} : TerrainSnapshot{};
}
bool Terrain::Current(const TerrainSnapshot& snapshot) const {
    const auto* state = runtime_.ReadTerrain(snapshot.sector);
    return state && state->revision == snapshot.revision && state->attributes == snapshot.page;
}
void Terrain::Bind(SectorTerrain& state, std::span<const uint32_t> cells) {
    queries::RequireMutable();
    auto page = std::make_shared<TerrainPage>(cells);
    state.attributes = std::move(page); state.clone = false; ++state.revision;
}
void Terrain::Share(SectorTerrain& target, const SectorTerrain& source) {
    queries::RequireMutable();
    target.attributes = source.attributes; target.clone = true; ++target.revision;
}
bool Terrain::Bind(SectorHandle sector, std::span<const uint32_t> cells) {
    const auto state = runtime_.Access(sector);
    if (!state || state.lifecycle->closed || state.lifecycle->destroying) return false;
    Bind(*state.terrain, cells); return true;
}
bool Terrain::Write(SectorTerrain& state, uint32_t x, uint32_t y, uint32_t flags, bool remove) {
    queries::RequireMutable();
    if (!state.attributes || x >= TerrainPage::Side || y >= TerrainPage::Side) return false;
    const uint32_t offset = y * TerrainPage::Side + x;
    if (state.attributes.use_count() == 1) {
        // The common case needs neither a copy nor representation promotion.
        // Edit the typed cell once instead of reading and dispatching it twice.
        const auto edit = [&](auto& cell) {
            const uint32_t previous = cell, value = remove ? previous & ~flags : previous | flags;
            if (value == previous) return false;
            cell = std::remove_reference_t<decltype(cell)>(value); ++state.revision; return true;
        };
        auto& cells = state.attributes->cells_;
        if (auto* bytes = std::get_if<1>(&cells); bytes && (remove || flags <= UINT8_MAX)) return edit((*bytes)[offset]);
        if (auto* words = std::get_if<2>(&cells); words && (remove || flags <= UINT16_MAX)) return edit((*words)[offset]);
        if (auto* dwords = std::get_if<3>(&cells)) return edit((*dwords)[offset]);
    }
    const auto previous = state.attributes->Get(x, y);
    const auto value = remove ? previous & ~flags : previous | flags;
    if (value == previous) return false;
    if (state.attributes.use_count() > 1) {
        auto copy = std::make_shared<TerrainPage>(*state.attributes);
        copy->Write(offset, value);
        state.attributes = std::move(copy);
    } else state.attributes->Write(offset, value);
    ++state.revision; return true;
}
bool Terrain::Set(SectorHandle sector, uint32_t x, uint32_t y, uint32_t flags) {
    const auto state = runtime_.Access(sector);
    return state && !state.lifecycle->closed && !state.lifecycle->destroying && Write(*state.terrain, x, y, flags, false);
}
bool Terrain::Remove(SectorHandle sector, uint32_t x, uint32_t y, uint32_t flags) {
    const auto state = runtime_.Access(sector);
    return state && !state.lifecycle->closed && !state.lifecycle->destroying && Write(*state.terrain, x, y, flags, true);
}
}
