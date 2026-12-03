#include "SectorTerrain.hpp"
#include "SectorQueries.hpp"
#include "../ai/AIRuntimeHooks.hpp"
#include <algorithm>
#include <stdexcept>
#include <atomic>

namespace ecs::map {
namespace {
template<class T> bool Exclusive(const std::shared_ptr<T>& value) {
    const bool exclusive = value.use_count() == 1;
    // A worker may have just released its last immutable view. Order subsequent
    // in-place writes after that release (including block refs in copied views).
    if (exclusive) std::atomic_thread_fence(std::memory_order_acquire);
    return exclusive;
}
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
template<class T> TerrainPage::Blocks<T> TerrainPage::Load(std::span<const uint32_t> cells) {
    Blocks<T> blocks;
    for (uint32_t i = 0; i < BlockCount; ++i) {
        blocks[i] = std::make_shared_for_overwrite<Block<T>>();
        const auto first = cells.begin() + i * BlockCells;
        std::transform(first, first + BlockCells, blocks[i]->begin(), [](uint32_t value) { return T(value); });
    }
    return blocks;
}
template<class T> TerrainPage::Blocks<T> TerrainPage::Expand() const {
    Blocks<T> blocks;
    for (uint32_t i = 0; i < BlockCount; ++i) {
        blocks[i] = std::make_shared_for_overwrite<Block<T>>();
        if (uniform_) blocks[i]->fill(T(*uniform_));
        else {
            const auto convert = [&](const auto& source) {
                std::transform(source[i]->begin(), source[i]->end(), blocks[i]->begin(), [](auto value) { return T(value); });
            };
            switch (cells_.index()) {
                case 0: convert(std::get<0>(cells_)); break;
                case 1: convert(std::get<1>(cells_)); break;
                default: convert(std::get<2>(cells_)); break;
            }
        }
    }
    return blocks;
}
template<class T> void TerrainPage::Store(Blocks<T>& blocks, uint32_t offset, uint32_t value) {
    auto& block = blocks[offset / BlockCells];
    if (!Exclusive(block)) {
        auto copy = std::make_shared<Block<T>>(*block);
        (*copy)[offset % BlockCells] = T(value); block = std::move(copy);
    } else (*block)[offset % BlockCells] = T(value);
}
TerrainPage::TerrainPage(std::span<const uint32_t> cells) {
    if (cells.size() != Cells) throw std::invalid_argument("terrain page must contain 128x128 cells");
    if (std::all_of(cells.begin(), cells.end(), [&](uint32_t value) { return value == cells.front(); })) {
        uniform_ = cells.front(); return;
    }
    uint32_t bits = 0; for (auto value : cells) bits |= value;
    if (bits <= UINT8_MAX) cells_ = Load<uint8_t>(cells);
    else if (bits <= UINT16_MAX) cells_ = Load<uint16_t>(cells);
    else cells_ = Load<uint32_t>(cells);
    uniform_.reset();
}
uint32_t TerrainPage::Read(uint32_t offset) const {
    if (uniform_) return *uniform_;
    const auto block = offset / BlockCells, cell = offset % BlockCells;
    switch (cells_.index()) {
        case 0: return (*std::get<0>(cells_)[block])[cell];
        case 1: return (*std::get<1>(cells_)[block])[cell];
        default: return (*std::get<2>(cells_)[block])[cell];
    }
}
uint32_t TerrainPage::Get(uint32_t x, uint32_t y) const {
    return x < Side && y < Side ? Read(y * Side + x) : 0;
}
bool TerrainPage::CopyRow(uint32_t y, std::span<uint32_t> row) const {
    if (y >= Side || row.size() < Side) return false;
    if (uniform_) { std::fill_n(row.begin(), Side, *uniform_); return true; }
    const auto offset = y * Side;
    const auto copy = [&](const auto& blocks) { std::copy_n(blocks[offset / BlockCells]->begin() + offset % BlockCells, Side, row.begin()); };
    switch (cells_.index()) {
        case 0: copy(std::get<0>(cells_)); break;
        case 1: copy(std::get<1>(cells_)); break;
        default: copy(std::get<2>(cells_)); break;
    }
    return true;
}
size_t TerrainPage::DataBytes() const {
    if (uniform_) return sizeof(uint32_t);
    switch (cells_.index()) {
        case 0: return Cells * sizeof(uint8_t);
        case 1: return Cells * sizeof(uint16_t);
        default: return Cells * sizeof(uint32_t);
    }
}
size_t TerrainPage::SharedDataBytes(const TerrainPage& other) const {
    if (this == &other) return DataBytes();
    if (uniform_ || other.uniform_ || cells_.index() != other.cells_.index()) return 0;
    const auto count = [](const auto& a, const auto& b, size_t bytes) {
        size_t result = 0; for (size_t i = 0; i < BlockCount; ++i) if (a[i] == b[i]) result += bytes; return result;
    };
    switch (cells_.index()) {
        case 0: return count(std::get<0>(cells_), std::get<0>(other.cells_), BlockCells * sizeof(uint8_t));
        case 1: return count(std::get<1>(cells_), std::get<1>(other.cells_), BlockCells * sizeof(uint16_t));
        default: return count(std::get<2>(cells_), std::get<2>(other.cells_), BlockCells * sizeof(uint32_t));
    }
}
void TerrainPage::Write(uint32_t offset, uint32_t value) {
    const uint32_t bits = value | uniform_.value_or(0);
    const size_t required = bits <= UINT8_MAX ? 0 : bits <= UINT16_MAX ? 1 : 2;
    if (uniform_ || cells_.index() < required) {
        // Construct every new block before replacing the old representation.
        // Failed allocation leaves the old page/snapshots intact.
        if (required == 0) cells_ = Expand<uint8_t>();
        else if (required == 1) cells_ = Expand<uint16_t>();
        else cells_ = Expand<uint32_t>();
        uniform_.reset();
    }
    switch (cells_.index()) {
        case 0: Store(std::get<0>(cells_), offset, value); break;
        case 1: Store(std::get<1>(cells_), offset, value); break;
        default: Store(std::get<2>(cells_), offset, value); break;
    }
}
uint32_t TerrainSnapshot::Get(int32_t x, int32_t y) const {
    return page && x >= 0 && y >= 0 ? page->Get((x % SectorSize) / CellSize, (y % SectorSize) / CellSize) : 0;
}
uint32_t Terrain::Get(const SectorTerrain& state, int32_t x, int32_t y) {
    if (!state.attributes || x < 0 || y < 0) return 0;
    if (state.attributes->uniform_) return *state.attributes->uniform_;
    const uint32_t offset = ((y % SectorSize) / CellSize) * TerrainPage::Side + (x % SectorSize) / CellSize;
    const auto block = offset / TerrainPage::BlockCells, cell = offset % TerrainPage::BlockCells;
    const auto& cells = state.attributes->cells_;
    switch (cells.index()) {
        case 0: return (*std::get<0>(cells)[block])[cell];
        case 1: return (*std::get<1>(cells)[block])[cell];
        default: return (*std::get<2>(cells)[block])[cell];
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
    if (Exclusive(state.attributes) && !state.attributes->uniform_) {
        const auto edit = [&](auto& blocks) {
            auto& block = blocks[offset / TerrainPage::BlockCells];
            const uint32_t previous = (*block)[offset % TerrainPage::BlockCells];
            const uint32_t value = remove ? previous & ~flags : previous | flags;
            if (value == previous) return false;
            if (!Exclusive(block)) TerrainPage::Store(blocks, offset, value);
            else (*block)[offset % TerrainPage::BlockCells] = std::remove_reference_t<decltype((*block)[0])>(value);
            ++state.revision; return true;
        };
        auto& cells = state.attributes->cells_;
        if (auto* bytes = std::get_if<0>(&cells); bytes && (remove || flags <= UINT8_MAX)) return edit(*bytes);
        if (auto* words = std::get_if<1>(&cells); words && (remove || flags <= UINT16_MAX)) return edit(*words);
        if (auto* dwords = std::get_if<2>(&cells)) return edit(*dwords);
    }
    const auto previous = state.attributes->Get(x, y);
    const auto value = remove ? previous & ~flags : previous | flags;
    if (value == previous) return false;
    if (!Exclusive(state.attributes)) {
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
