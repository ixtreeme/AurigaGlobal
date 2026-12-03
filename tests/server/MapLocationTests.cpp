#include "../../SRC/Server/GameServer/ecs/map/MapLocations.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapTypes.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include <algorithm>
#include <array>
#include <future>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

// Every query uses the real ECS map runtime, metadata and terrain pages. There
// is no MapWorld facade, global actor registry or substitute terrain lookup.
namespace {
namespace map = ecs::map;
namespace locations = map::locations;
int checks{};
void Check(bool good, const char* why, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(why) + " at " + std::to_string(at.line()));
}
struct World {
    map::Runtime runtime;
    map::Terrain terrain{runtime};
    map::MapHandle Publish(int32_t index, std::initializer_list<uint32_t> packages = {0}, map::MapHandle source = {}) {
        std::vector<map::SectorBinding> sectors;
        for (auto package : packages) sectors.push_back({package});
        const auto sourceIndex = source ? runtime.Capture(source).identity.index : index;
        auto handle = runtime.Publish(index, sourceIndex, {0, 0, 12800, 12800, 50}, sectors, source);
        Check(bool(handle), "fixture map publication failed");
        return handle;
    }
    void Define(int32_t index) {
        // Intentionally smaller than the hosted sector: login checks metadata
        // presence and sector coverage, rather than the definition rectangle.
        Check(runtime.Metadata().Define({index, "map_" + std::to_string(index), {0, 0, 50, 50, 50}}),
            "fixture metadata definition failed");
    }
    map::SectorHandle Sector(map::MapHandle handle, int32_t x = 0, int32_t y = 0) {
        return runtime.Sector(handle, map::SectorPackageAt(x, y));
    }
    void Bind(map::MapHandle handle, uint32_t flags, int32_t x = 0, int32_t y = 0) {
        const std::vector<uint32_t> cells(map::TerrainPage::Cells, flags);
        Check(terrain.Bind(Sector(handle, x, y), cells), "fixture terrain binding failed");
    }
    void Retire(map::MapHandle handle) {
        Check(runtime.BeginDrain(handle), "fixture map drain failed");
        Check(runtime.Retire(handle), "fixture map retirement failed");
    }
};
void MovableFlagsAndCache() {
    World w, other;
    const auto home = w.Publish(1), foreign = other.Publish(1);
    Check(!locations::IsMovable(w.runtime, 1, 1500, 1500), "unbound terrain became directly movable");
    map::Point out{1, 2, 73};
    Check(locations::FindMovable(w.runtime, home, 1500, 1500, out) && out == map::Point{1500, 1500, 73},
        "nearby search rejected unbound terrain or changed z");
    for (const auto flags : std::array<uint32_t, 7>{0, ATTR_WATER, ATTR_BANPK, ATTR_WATER | ATTR_BANPK,
        ATTR_BLOCK, ATTR_OBJECT, ATTR_BLOCK | ATTR_OBJECT}) {
        w.Bind(home, flags);
        Check(locations::IsMovable(w.runtime, 1, 1500, 1500) == !(flags & (ATTR_BLOCK | ATTR_OBJECT)),
            "movement flag policy changed or cached terrain was stale");
    }
    w.Bind(home, 0);
    Check(locations::IsMovable(w.runtime, 1, 1500, 1500), "clear terrain was not movable");
    const auto sector = w.Sector(home);
    Check(w.terrain.Set(sector, 30, 30, ATTR_BLOCK), "fixture terrain edit failed");
    Check(!locations::IsMovable(w.runtime, 1, 1500, 1500), "warm movement cache missed terrain mutation");
    Check(w.terrain.Remove(sector, 30, 30, ATTR_BLOCK), "fixture terrain unblock failed");
    Check(locations::IsMovable(w.runtime, 1, 1500, 1500), "movement cache retained removed block");
    other.Bind(foreign, ATTR_BLOCK);
    Check(!locations::IsMovable(other.runtime, 1, 1500, 1500) && locations::IsMovable(w.runtime, 1, 1500, 1500),
        "same-index terrain cache crossed runtime worlds");
    w.Retire(home);
    const auto successor = w.Publish(1);
    w.Bind(successor, ATTR_OBJECT);
    Check(successor != home && !locations::IsMovable(w.runtime, 1, 1500, 1500),
        "retired terrain cache entered a same-index successor");
    Check(!locations::IsMovable(w.runtime, 999, 1500, 1500) && !locations::IsMovable(w.runtime, 1, 6400, 100),
        "missing map/sector was directly movable");
    Check(!locations::IsMovable(w.runtime, 1, -1, 100) && !locations::IsMovable(w.runtime, 1, 100, -1),
        "direct movement accepted negative coordinates");
}
void SearchIdentityAndOutputs() {
    World w, other;
    auto home = w.Publish(1);
    const auto foreign = other.Publish(1);
    w.Bind(home, ATTR_BLOCK);
    map::Point out{7, 8, 12345};
    Check(!locations::FindMovable(w.runtime, home, 3000, 3000, out) && out == map::Point{3000, 3000, 12345},
        "failed blocked search did not restore input x/y or preserve z");
    for (auto invalid : {map::MapHandle{}, foreign}) {
        out = {7, 8, -99};
        Check(!locations::FindMovable(w.runtime, invalid, 2000, 2000, out) && out == map::Point{2000, 2000, -99},
            "missing/cross-world search resolved a local map or altered z");
    }
    const auto retired = home;
    w.Retire(retired);
    home = w.Publish(1);
    out = {7, 8, 77};
    Check(!locations::FindMovable(w.runtime, retired, 2000, 2000, out) && out == map::Point{2000, 2000, 77},
        "old generation rebound to the unbound replacement map");
    Check(locations::FindMovable(w.runtime, home, 2000, 2000, out) && out == map::Point{2000, 2000, 77},
        "replacement map was not independently searchable");
    out = {7, 8, 89};
    Check(!locations::FindMovable(w.runtime, home, 20000, 20000, out) && out == map::Point{20000, 20000, 89},
        "search accepted candidates outside hosted sectors");
    World edge;
    const auto seam = edge.Publish(1, {map::SectorPackage(0, 0), map::SectorPackage(0, 1)});
    edge.Bind(seam, ATTR_BLOCK);
    out = {1, 2, 3};
    Check(locations::FindMovable(edge.runtime, seam, 6375, 6375, out) && out == map::Point{6375, 6425, 3},
        "nearby search failed to cross into an unbound neighboring sector in candidate order");
}
void NegativeAndOverflowCandidates() {
    World w;
    const auto home = w.Publish(1);
    w.Bind(home, ATTR_BLOCK);
    map::Point out{10, 20, 30};
    Check(locations::FindMovable(w.runtime, home, -1, -1, out) && out == map::Point{-1, -1, 30},
        "negative candidate no longer used truncated sector lookup and zero terrain attributes");
    Check(locations::FindMovable(w.runtime, home, 0, 0, out) && out == map::Point{35, -35, 30},
        "negative diagonal compatibility order changed");
    World edge;
    constexpr auto high = std::numeric_limits<int32_t>::max();
    constexpr auto low = std::numeric_limits<int32_t>::min();
    const auto positive = edge.Publish(1, {map::SectorPackageAt(high - 5, high - 5)});
    edge.Bind(positive, ATTR_BLOCK, high - 5, high - 5);
    const auto sector = edge.Sector(positive, high - 5, high - 5);
    const auto localX = uint32_t((high - 5) % map::SectorSize) / map::CellSize;
    const auto localY = uint32_t((high - 55) % map::SectorSize) / map::CellSize;
    Check(edge.terrain.Remove(sector, localX, localY, ATTR_BLOCK), "fixture overflow-edge opening failed");
    out = {10, 20, 91};
    Check(locations::FindMovable(edge.runtime, positive, high - 5, high - 5, out) && out == map::Point{high - 5, high - 55, 91},
        "overflowing positive candidates were not skipped before the valid south candidate");
    // Only the sector reached by wrapping INT_MIN-35 is hosted. Correct checked
    // arithmetic never enters it; signed wrapping would incorrectly admit it.
    const auto wrapping = edge.Publish(2, {map::SectorPackageAt(high - 33, 2000)});
    out = {10, 20, 92};
    Check(!locations::FindMovable(edge.runtime, wrapping, low + 1, 2000, out) && out == map::Point{low + 1, 2000, 92},
        "overflowing negative candidate wrapped into a hosted positive sector");
}

// Independent golden values from the original twenty rings. The implementation
// contains literal points; this fixture constructs their radial order and varies
// the cell phase so every one of the 161 points is separately observable.
std::array<map::Point, 161> GoldenOffsets() {
    constexpr int32_t diagonal[]{35, 71, 106, 141, 177, 212, 247, 283, 318, 354,
        389, 424, 460, 495, 530, 566, 601, 636, 672, 707};
    std::array<map::Point, 161> result{};
    size_t index = 1;
    for (size_t ring = 0; ring < std::size(diagonal); ++ring) {
        const auto r = int32_t((ring + 1) * 50), d = diagonal[ring];
        for (const auto point : {map::Point{0, r}, map::Point{d, d}, map::Point{r, 0}, map::Point{d, -d},
            map::Point{0, -r}, map::Point{-d, -d}, map::Point{-r, 0}, map::Point{-d, d}})
            result[index++] = point;
    }
    return result;
}
void GoldenNearestOrder() {
    World w;
    const auto home = w.Publish(1);
    const auto sector = w.Sector(home);
    const auto golden = GoldenOffsets();
    std::array<bool, 161> observed{};
    for (int32_t phase = 0; phase < map::CellSize; ++phase) {
        const int32_t x = 3000 + phase, y = 3000 + phase;
        std::vector<uint32_t> cells(map::TerrainPage::Cells, ATTR_BLOCK | ATTR_OBJECT);
        const auto cell = [&](map::Point point) {
            return uint32_t((y + point.y) / map::CellSize) * map::TerrainPage::Side + uint32_t((x + point.x) / map::CellSize);
        };
        for (const auto point : golden) cells[cell(point)] = 0;
        Check(w.terrain.Bind(sector, cells), "golden fixture terrain binding failed");
        for (size_t i = 0; i < golden.size(); ++i) {
            const auto offset = cell(golden[i]);
            if (cells[offset]) continue; // An earlier point shares this 50px cell.
            map::Point out{0, 0, -777};
            Check(locations::FindMovable(w.runtime, home, x, y, out) && out == map::Point{x + golden[i].x, y + golden[i].y, -777},
                "literal nearest-candidate values/order changed");
            observed[i] = true;
            cells[offset] = ATTR_BLOCK | ATTR_OBJECT;
            Check(w.terrain.Set(sector, offset % map::TerrainPage::Side, offset / map::TerrainPage::Side, cells[offset]),
                "golden fixture cell closure failed");
        }
        map::Point out{1, 2, -778};
        Check(!locations::FindMovable(w.runtime, home, x, y, out) && out == map::Point{x, y, -778},
            "search visited a point outside the 161 original offsets");
    }
    Check(std::all_of(observed.begin(), observed.end(), [](bool value) { return value; }),
        "golden fixture did not separately exercise all 161 candidates");
}
void LoginAdmissionAndFallback() {
    World w;
    w.Define(1);
    const auto home = w.Publish(1);
    const auto instance = w.Publish(10001, {0}, home);
    w.Publish(10003, {map::SectorPackage(1, 0)}, home);
    const auto noDefinition = w.Publish(3);
    w.Publish(30000, {0}, noDefinition);
    w.Define(4); // Known but not hosted.
    w.Publish(5); // Hosted but unknown to metadata.
    int32_t index = -123;
    map::Point out{10, 20, 999};
    const auto success = [&](int32_t requested, int32_t expected, int32_t x = 100, int32_t y = 100) {
        index = -123; out = {10, 20, 999};
        Check(locations::ValidateLogin(w.runtime, requested, x, y, index, out) && index == expected && out == map::Point{x, y, 999},
            "login success changed resolved private/template identity or output position");
    };
    const auto failure = [&](int32_t requested, int32_t x, int32_t y) {
        index = -123; out = {10, 20, 999};
        Check(!locations::ValidateLogin(w.runtime, requested, x, y, index, out) && index == -123 && out == map::Point{10, 20, 999},
            "login rejection changed outputs or incorrectly fell back/admitted");
    };
    success(1, 1);
    success(10001, 10001);
    success(10002, 1);
    success(100010000, 10001);
    success(100020000, 1);
    w.Bind(home, ATTR_BLOCK | ATTR_OBJECT);
    w.Bind(instance, ATTR_BLOCK | ATTR_OBJECT);
    success(1, 1, 6000, 6000);
    success(10001, 10001, 6000, 6000);
    for (auto requested : {0, -1, 2, 3, 4, 5, 30000, 10003}) failure(requested, 100, 100);
    failure(1, -1, 100); failure(1, 100, -1); failure(10002, -1, -1);
    failure(1, 6400, 100);
    w.Retire(instance);
    success(10001, 1);
    w.Retire(home);
    failure(1, 100, 100); failure(10001, 100, 100);
    w.Publish(1, {map::SectorPackage(1, 0)});
    failure(10001, 100, 100);
    success(10001, 1, 6500, 100);
}
void OwnerAndReadScope() {
    World w;
    w.Define(1);
    const auto home = w.Publish(1);
    w.Bind(home, 0);
    Check(locations::IsMovable(w.runtime, 1, 100, 100), "fixture failed to warm terrain cache");
    {
        map::queries::ReadScope scope;
        int32_t index{}; map::Point out{};
        Check(locations::IsMovable(w.runtime, 1, 100, 100) && locations::FindMovable(w.runtime, home, 100, 100, out) &&
            locations::ValidateLogin(w.runtime, 1, 100, 100, index, out), "read-only location queries required mutation");
    }
    const auto refused = std::async(std::launch::async, [&] {
        int count{};
        for (bool valid : {false, true}) {
            int32_t index = 123; map::Point out{1, 2, 3};
            try { locations::IsMovable(w.runtime, valid ? 1 : 0, 100, 100); } catch (const std::logic_error&) { ++count; }
            try { locations::FindMovable(w.runtime, valid ? home : map::MapHandle{}, 100, 100, out); } catch (const std::logic_error&) { ++count; }
            try { locations::ValidateLogin(w.runtime, valid ? 1 : 0, valid ? 100 : -1, 100, index, out); } catch (const std::logic_error&) { ++count; }
            if (index != 123 || out != map::Point{1, 2, 3}) return -1;
        }
        return count;
    }).get();
    Check(refused == 6, "worker query reached terrain/metadata or wrote outputs before owner validation");
}
}
int main() {
    try {
        MovableFlagsAndCache(); SearchIdentityAndOutputs(); NegativeAndOverflowCandidates();
        GoldenNearestOrder(); LoginAdmissionAndFallback(); OwnerAndReadScope();
        std::cout << "Map location checks passed: " << checks << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
