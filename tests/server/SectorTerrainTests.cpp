#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorMembership.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <array>
#include <atomic>
#include <functional>
#include <future>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
using namespace ecs::map;
int checks{};
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
template<class T> T* Opaque(uintptr_t n) { return reinterpret_cast<T*>(n); }
struct World {
    Runtime runtime;
    Terrain terrain{runtime};
    MapHandle map;
    SectorHandle a, b;
    World() { Publish(); }
    void Publish() {
        SectorBinding sectors[]{{0, Opaque<SECTREE>(0xdead)}, {1, Opaque<SECTREE>(0xbeef)}};
        map = runtime.Publish(1, 1, {}, Opaque<SECTREE_MAP>(0xbad), sectors);
        a = runtime.Sector(map, 0); b = runtime.Sector(map, 1);
    }
};
void PagesAndBounds() {
    for (uint32_t bits : {0u, 2u, 0x100u, 0x10000u, 0x80000000u}) {
        std::vector<uint32_t> cells(TerrainPage::Cells, bits);
        TerrainPage uniform(cells);
        Check(uniform.DataBytes() == 4 && uniform.Get(127, 127) == bits, "uniform encoding differs");
        Check(uniform.Get(128, 0) == 0 && uniform.Get(0, 128) == 0 && uniform.Get(UINT32_MAX, 0) == 0, "page read accepted upper boundary");
        std::array<uint32_t, TerrainPage::Side> row{};
        Check(uniform.CopyRow(127, row) && row.front() == bits && row.back() == bits, "uniform row differs");
        row.fill(0xdead);
        Check(!uniform.CopyRow(128, row) && row.front() == 0xdead, "invalid row wrote output");
        Check(!uniform.CopyRow(0, std::span(row).first(127)), "short output accepted");
        cells[1] = bits | 1;
        TerrainPage mixed(cells);
        const auto bytes = bits <= UINT8_MAX ? 1 : bits <= UINT16_MAX ? 2 : 4;
        Check(mixed.DataBytes() == TerrainPage::Cells * bytes, "compact page width differs");
        Check(mixed.CopyRow(0, row) && row[1] == (bits | 1) && row[2] == bits, "compact row differs");
    }
    for (size_t size : {size_t(0), size_t(1), size_t(TerrainPage::Cells - 1), size_t(TerrainPage::Cells + 1)}) {
        bool rejected = false;
        try { TerrainPage invalid{std::vector<uint32_t>(size)}; } catch (const std::invalid_argument&) { rejected = true; }
        Check(rejected, "invalid page size accepted");
    }
}
void PromotionAndCopyOnWrite() {
    World w;
    std::vector<uint32_t> cells(TerrainPage::Cells, 2);
    Check(w.terrain.Bind(w.a, cells), "page bind failed");
    auto uniform = w.terrain.Capture(w.a);
    Check(w.terrain.Remove(w.a, 2, 3, 2), "uniform flags could not be removed");
    Check(w.terrain.Get(w.a, 100, 150) == 0 && w.terrain.Get(w.a, 150, 150) == 2, "uniform removal changed neighbors");
    Check(uniform.Get(100, 150) == 2 && !w.terrain.Current(uniform), "snapshot changed through write");
    auto byte = w.terrain.Capture(w.a);
    Check(byte.page->DataBytes() == TerrainPage::Cells, "uniform edit did not choose byte storage");
    Check(w.terrain.Set(w.a, 2, 3, 0x100), "byte page promotion failed");
    Check(w.terrain.Get(w.a, 100, 150) == 0x100 && w.terrain.Get(w.a, 150, 150) == 2, "byte page truncated high flags");
    auto word = w.terrain.Capture(w.a);
    Check(word.page->DataBytes() == TerrainPage::Cells * 2 && byte.Get(100, 150) == 0, "word promotion corrupted snapshot");
    Check(w.terrain.Set(w.a, 2, 3, 0x80000000), "word page promotion failed");
    Check(w.terrain.Get(w.a, 100, 150) == 0x80000100 && w.terrain.Capture(w.a).page->DataBytes() == TerrainPage::Cells * 4, "word page truncated flags");
    const auto full = w.terrain.Capture(w.a);
    Check(!w.terrain.Set(w.a, 2, 3, 0x100) && w.terrain.Current(full), "unchanged write detached/versioned page");
    Check(!w.terrain.Remove(w.a, 2, 3, 4) && w.terrain.Current(full), "unchanged removal detached page");
    for (const auto point : {std::pair{128u, 0u}, {0u, 128u}, {UINT32_MAX, 0u}})
        Check(!w.terrain.Set(w.a, point.first, point.second, 1) && !w.terrain.Remove(w.a, point.first, point.second, 1), "write accepted page boundary");
    Check(w.terrain.Current(full), "invalid write changed page revision");
    bool rejected = false;
    try { w.terrain.Bind(w.a, {}); } catch (const std::invalid_argument&) { rejected = true; }
    Check(rejected && w.terrain.Current(full), "failed bind changed page");
    Terrain::Share(*w.runtime.Access(w.b).terrain, *w.runtime.ReadTerrain(w.a));
    Check(w.terrain.Capture(w.b).page == full.page, "clone did not share page");
    Check(w.terrain.Remove(w.b, 2, 3, 0x80000000) && w.terrain.Get(w.b, 6500, 150) == 0x100, "clone removal differs");
    Check(full.Get(100, 150) == 0x80000100 && w.terrain.Get(w.a, 100, 150) == 0x80000100, "clone write changed source");
    Check(w.terrain.At(1, 6500, 150) == 0x100 && w.terrain.At(1, 12900, 150) == 0 && w.terrain.At(9, 100, 150) == 0, "world lookup differs");
    Check(!w.terrain.Movable(1, -1, 150, 1) && !w.terrain.Movable(1, 100, -1, 1), "negative position accepted");
    Check(!w.terrain.Movable(9, 100, 150, 1) && !w.terrain.Movable(1, 12900, 150, 1), "unknown position movable");
    Check(w.terrain.Movable(1, 6500, 150, 1) && !w.terrain.Movable(1, 6500, 150, 0x100), "collision flags differ");
}
void GenerationsAndWorkers() {
    World w, other;
    std::vector<uint32_t> cells(TerrainPage::Cells, 7);
    Check(w.terrain.Bind(w.a, cells), "worker page bind failed");
    const auto saved = w.terrain.Capture(w.a);
    const auto old = w.a;
    Check(!other.terrain.Bind(old, cells) && other.terrain.Get(old, 0, 0) == 0 && !other.terrain.Current(saved), "cross-world terrain accepted");
    entt::registry actors;
    Membership membership(w.runtime, actors);
    {
        queries::ReadScope scope;
        bool blocked = false;
        try { w.terrain.Set(w.a, 0, 0, 128); } catch (const std::logic_error&) { blocked = true; }
        Check(blocked && w.terrain.Current(saved), "read walk allowed terrain mutation");
        blocked = false;
        try { lifecycle::Drain(w.runtime, membership, w.map); } catch (const std::logic_error&) { blocked = true; }
        Check(blocked && !w.runtime.IsDraining(w.map), "read walk partially closed map");
    }
    auto rejectedWorker = std::async(std::launch::async, [&] {
        int blocked = 0;
        try { w.terrain.Get(old, 0, 0); } catch (const std::logic_error&) { ++blocked; }
        try { w.terrain.Set(old, 0, 0, 128); } catch (const std::logic_error&) { ++blocked; }
        try { w.terrain.Capture(old); } catch (const std::logic_error&) { ++blocked; }
        return blocked;
    });
    Check(rejectedWorker.get() == 3, "worker accessed live terrain registry");
    std::atomic<bool> start{};
    auto reader = std::async(std::launch::async, [saved, &start] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (int i = 0; i < 200000; ++i) if (saved.Get((i % 128) * CellSize, ((i / 128) % 128) * CellSize) != 7) return false;
        return true;
    });
    start.store(true, std::memory_order_release);
    for (int i = 0; i < 1000; ++i) w.terrain.Set(w.a, i % 128, (i / 128) % 128, 128);
    Check(w.runtime.BeginDrain(w.map) && w.runtime.IsDraining(w.map), "drain phase missing");
    Check(!w.terrain.Set(old, 0, 0, 256) && !w.terrain.Bind(old, cells), "closed map accepted terrain write");
    Check(w.runtime.Retire(w.map) && !w.terrain.Current(saved) && saved.Get(0, 0) == 7, "retirement invalidated immutable page");
    Check(w.terrain.At(1, 0, 0) == 0 && !w.terrain.Movable(1, 0, 0, 1), "retired coordinate cache resolved terrain");
    Check(reader.get(), "concurrent owner write changed worker snapshot");
    for (int i = 0; i < 128; ++i) {
        w.Publish();
        Check(w.a != old && !w.terrain.Bind(old, cells) && !w.terrain.Current(saved), "reused index revived terrain generation");
        Check(w.terrain.Bind(w.a, cells), "replacement bind failed");
        Check(w.terrain.At(1, 0, 0) == 7 && other.terrain.At(1, 0, 0) == 0 && w.terrain.At(1, 0, 0) == 7, "coordinate cache crossed world/replacement boundary");
        Check(w.runtime.BeginDrain(w.map) && w.runtime.Retire(w.map), "replacement cleanup failed");
    }
}
void RandomEdits() {
    World w;
    std::mt19937 rng(82311);
    std::vector<uint32_t> reference(TerrainPage::Cells);
    for (uint32_t mask : {0u, 0x7fu, 0x7fffu, 0xffffffffu}) {
        for (auto& value : reference) value = rng() & mask;
        Check(w.terrain.Bind(w.a, reference), "random bind failed");
        for (int i = 0; i < 5000; ++i) {
            const auto x = rng() % 128, y = rng() % 128, flags = uint32_t(1) << (rng() % 32);
            auto& expected = reference[y * 128 + x];
            if (i % 2) { expected |= flags; w.terrain.Set(w.a, x, y, flags); }
            else { expected &= ~flags; w.terrain.Remove(w.a, x, y, flags); }
            Check(w.terrain.Get(w.a, x * CellSize, y * CellSize) == expected, "random mutation diverged");
        }
        const auto page = w.terrain.Capture(w.a).page;
        std::array<uint32_t, 128> row;
        for (uint32_t y = 0; y < 128; ++y) {
            Check(page->CopyRow(y, row), "random row copy failed");
            for (uint32_t x = 0; x < 128; ++x) Check(row[x] == reference[y * 128 + x], "random row differs");
        }
    }
}
void BlockCopyOnWrite() {
    for (uint32_t high : {0u, 0x100u, 0x10000u}) {
        World w;
        std::vector<uint32_t> reference(TerrainPage::Cells);
        for (uint32_t i = 0; i < reference.size(); ++i) reference[i] = (i % 127) | high;
        Check(w.terrain.Bind(w.a, reference), "block source bind failed");
        Terrain::Share(*w.runtime.Access(w.b).terrain, *w.runtime.ReadTerrain(w.a));
        const auto source = w.terrain.Capture(w.a);
        const auto bytesPerBlock = source.page->DataBytes() / TerrainPage::BlockCount;
        const auto set = [&](uint32_t offset, uint32_t flags) {
            reference[offset] |= flags;
            Check(w.terrain.Set(w.b, offset % 128, offset / 128, flags), "block edit failed");
        };
        set(0, 128);
        const auto* descriptor = w.runtime.ReadTerrain(w.b)->attributes.get();
        Check(descriptor != source.page.get() && descriptor->SharedDataBytes(*source.page) == bytesPerBlock * (TerrainPage::BlockCount - 1),
            "single edit copied more than one block or reused the shared descriptor");
        set(1, 128);
        Check(w.runtime.ReadTerrain(w.b)->attributes.get() == descriptor && descriptor->SharedDataBytes(*source.page) == bytesPerBlock * (TerrainPage::BlockCount - 1),
            "private block edit replaced a descriptor or copied another block");
        set(TerrainPage::BlockCells, 128);
        Check(w.runtime.ReadTerrain(w.b)->attributes.get() == descriptor && descriptor->SharedDataBytes(*source.page) == bytesPerBlock * (TerrainPage::BlockCount - 2),
            "unique descriptor wrote through a shared second block");
        {
            const auto before = w.terrain.Capture(w.b);
            Check(!w.terrain.Set(w.b, 0, 32, 0) && w.terrain.Current(before), "no-op detached a still-shared block");
        }
        for (uint32_t block = 2; block < TerrainPage::BlockCount; ++block) set(block * TerrainPage::BlockCells, 128);
        Check(descriptor->SharedDataBytes(*source.page) == 0, "all-block edit left writable sharing");
        const auto saved = w.terrain.Capture(w.b);
        auto worker = std::async(std::launch::async, [saved, reference] {
            for (int pass = 0; pass < 8; ++pass) for (uint32_t i = 0; i < reference.size(); ++i)
                if (saved.page->Get(i % 128, i / 128) != reference[i]) return false;
            return true;
        });
        for (uint32_t block = 0; block < TerrainPage::BlockCount; ++block) {
            const auto offset = block * TerrainPage::BlockCells + TerrainPage::BlockCells - 1;
            w.terrain.Set(w.b, offset % 128, offset / 128, 0x80000000u);
        }
        for (uint32_t i = 0; i < reference.size(); ++i) {
            Check(saved.page->Get(i % 128, i / 128) == reference[i], "snapshot changed at a block boundary");
            Check(source.page->Get(i % 128, i / 128) == ((i % 127) | high), "block writes changed source contents");
        }
        Check(w.runtime.BeginDrain(w.map) && w.runtime.Retire(w.map) && worker.get(), "concurrent block snapshot changed or failed retirement");
        Check(saved.page->Get(127, 127) == reference.back(), "block snapshot did not survive retirement");
    }
}
void MapDrain() {
    World w;
    entt::registry actors;
    int effects = 0;
    std::function<void(entt::entity)> onRemove;
    MembershipHooks hooks{&onRemove, nullptr, nullptr, nullptr,
        [](void* p, entt::registry&, entt::entity e) { (*static_cast<std::function<void(entt::entity)>*>(p))(e); },
        [](void* p, entt::registry& reg, entt::entity e) { reg.destroy(e); }};
    Membership membership(w.runtime, actors, hooks);
    for (auto sector : {w.a, w.b}) {
        auto* neighbors = w.runtime.Access(sector).neighborhood;
        neighbors->values = {{Opaque<SECTREE>(0xbad), w.a}, {Opaque<SECTREE>(0xbad), w.b}};
    }
    for (int i = 0; i < 2; ++i) {
        const auto e = actors.create();
        actors.emplace<ecs::Position>(e, i * SectorSize + 100, 100, 0);
        actors.emplace<ecs::MapIndex>(e, 1);
        Check(membership.Insert(i ? w.b : w.a, e), "drain fixture insert failed");
    }
    onRemove = [&](entt::entity) {
        ++effects;
        Check(w.runtime.IsDraining(w.map) && w.runtime.Resolve(w.map) == Opaque<SECTREE_MAP>(0xbad), "callback lost draining map lookup");
        for (auto sector : {w.a, w.b}) Check(w.runtime.Access(sector).lifecycle->closed, "callback saw a partially closed map");
        const auto visitor = actors.create();
        actors.emplace<ecs::Position>(visitor, SectorSize + 100, 100, 0);
        actors.emplace<ecs::MapIndex>(visitor, 1);
        Check(!membership.Insert(w.b, visitor), "callback entered a later draining sector");
        actors.destroy(visitor);
        Check(!lifecycle::Drain(w.runtime, membership, w.map), "recursive drain emitted effects");
    };
    Check(lifecycle::Drain(w.runtime, membership, w.map) && effects == 2, "map drain missed members");
    Check(actors.storage<entt::entity>().free_list() == 0 && w.runtime.ReadMembers(w.a)->values.empty() && w.runtime.ReadMembers(w.b)->values.empty(), "drain left actors/members");
    Check(!lifecycle::Drain(w.runtime, membership, w.map) && effects == 2, "drain is not idempotent");
    Check(w.runtime.Retire(w.map) && !lifecycle::Drain(w.runtime, membership, w.map), "stale map drained");
}
void ReleasedWorkerViews() {
    for (int round = 0; round < 8; ++round) {
        World w;
        std::vector<uint32_t> cells(TerrainPage::Cells);
        for (uint32_t i = 0; i < cells.size(); ++i) cells[i] = 0x10000 | (i % 127);
        Check(w.terrain.Bind(w.a, cells), "released-view bind failed");
        auto captured = w.terrain.Capture(w.a);
        auto worker = std::async(std::launch::async, [page = std::move(captured.page), cells]() mutable {
            TerrainPage retained(*page);
            page.reset(); // Release the owner's descriptor, retain block refs.
            for (int pass = 0; pass < 8; ++pass) for (uint32_t i = 0; i < cells.size(); ++i)
                if (retained.Get(i % 128, i / 128) != cells[i]) return false;
            return true;
        });
        for (uint32_t i = 0; i < 2 * TerrainPage::Cells; ++i)
            w.terrain.Set(w.a, i % 128, (i / 128) % 128, 128);
        Check(worker.get(), "released/copied worker view changed through owner writes");
        for (uint32_t i = 0; i < cells.size(); ++i)
            Check(w.terrain.Get(w.a, (i % 128) * CellSize, (i / 128) * CellSize) == (cells[i] | 128), "owner lost a block edit after worker release");
    }
}
}
int main() {
    try {
        PagesAndBounds(); PromotionAndCopyOnWrite(); GenerationsAndWorkers(); RandomEdits(); BlockCopyOnWrite(); MapDrain(); ReleasedWorkerViews();
        std::cout << "SECTOR_TERRAIN_PASSED checks=" << checks << '\n'; return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
