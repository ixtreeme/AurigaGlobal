#include "MapLocations.hpp"
#include "MapTypes.hpp"
#include "SectorTerrain.hpp"
#include <limits>

namespace ecs::map::locations {
namespace {
struct Offset { int32_t x, y; };
// Literal compatibility order: origin, then N/NE/E/SE/S/SW/W/NW per ring.
// Keep the original diagonal rounding and ordering used by character movement.
constexpr Offset Nearby[] = {
    {0, 0},
    {0, 50},
    {35, 35},
    {50, 0},
    {35, -35},
    {0, -50},
    {-35, -35},
    {-50, 0},
    {-35, 35},
    {0, 100},
    {71, 71},
    {100, 0},
    {71, -71},
    {0, -100},
    {-71, -71},
    {-100, 0},
    {-71, 71},
    {0, 150},
    {106, 106},
    {150, 0},
    {106, -106},
    {0, -150},
    {-106, -106},
    {-150, 0},
    {-106, 106},
    {0, 200},
    {141, 141},
    {200, 0},
    {141, -141},
    {0, -200},
    {-141, -141},
    {-200, 0},
    {-141, 141},
    {0, 250},
    {177, 177},
    {250, 0},
    {177, -177},
    {0, -250},
    {-177, -177},
    {-250, 0},
    {-177, 177},
    {0, 300},
    {212, 212},
    {300, 0},
    {212, -212},
    {0, -300},
    {-212, -212},
    {-300, 0},
    {-212, 212},
    {0, 350},
    {247, 247},
    {350, 0},
    {247, -247},
    {0, -350},
    {-247, -247},
    {-350, 0},
    {-247, 247},
    {0, 400},
    {283, 283},
    {400, 0},
    {283, -283},
    {0, -400},
    {-283, -283},
    {-400, 0},
    {-283, 283},
    {0, 450},
    {318, 318},
    {450, 0},
    {318, -318},
    {0, -450},
    {-318, -318},
    {-450, 0},
    {-318, 318},
    {0, 500},
    {354, 354},
    {500, 0},
    {354, -354},
    {0, -500},
    {-354, -354},
    {-500, 0},
    {-354, 354},
    {0, 550},
    {389, 389},
    {550, 0},
    {389, -389},
    {0, -550},
    {-389, -389},
    {-550, 0},
    {-389, 389},
    {0, 600},
    {424, 424},
    {600, 0},
    {424, -424},
    {0, -600},
    {-424, -424},
    {-600, 0},
    {-424, 424},
    {0, 650},
    {460, 460},
    {650, 0},
    {460, -460},
    {0, -650},
    {-460, -460},
    {-650, 0},
    {-460, 460},
    {0, 700},
    {495, 495},
    {700, 0},
    {495, -495},
    {0, -700},
    {-495, -495},
    {-700, 0},
    {-495, 495},
    {0, 750},
    {530, 530},
    {750, 0},
    {530, -530},
    {0, -750},
    {-530, -530},
    {-750, 0},
    {-530, 530},
    {0, 800},
    {566, 566},
    {800, 0},
    {566, -566},
    {0, -800},
    {-566, -566},
    {-800, 0},
    {-566, 566},
    {0, 850},
    {601, 601},
    {850, 0},
    {601, -601},
    {0, -850},
    {-601, -601},
    {-850, 0},
    {-601, 601},
    {0, 900},
    {636, 636},
    {900, 0},
    {636, -636},
    {0, -900},
    {-636, -636},
    {-900, 0},
    {-636, 636},
    {0, 950},
    {672, 672},
    {950, 0},
    {672, -672},
    {0, -950},
    {-672, -672},
    {-950, 0},
    {-672, 672},
    {0, 1000},
    {707, 707},
    {1000, 0},
    {707, -707},
    {0, -1000},
    {-707, -707},
    {-1000, 0},
    {-707, 707},
};
static_assert(sizeof(Nearby) / sizeof(Nearby[0]) == 161);
}

bool IsMovable(Runtime& runtime, int32_t index, int32_t x, int32_t y) {
    return Terrain(runtime).Movable(index, x, y, ATTR_BLOCK | ATTR_OBJECT);
}

bool FindMovable(const Runtime& runtime, MapHandle map, int32_t x, int32_t y, Point& out) {
    runtime.RequireOwner();
    for (const auto offset : Nearby) {
        const auto candidateX = int64_t(x) + offset.x;
        const auto candidateY = int64_t(y) + offset.y;
        if (candidateX < std::numeric_limits<int32_t>::min() || candidateX > std::numeric_limits<int32_t>::max() ||
            candidateY < std::numeric_limits<int32_t>::min() || candidateY > std::numeric_limits<int32_t>::max())
            continue;
        const auto dx = int32_t(candidateX), dy = int32_t(candidateY);
        const auto sector = runtime.Sector(map, SectorPackageAt(dx, dy));
        if (!sector)
            continue;
        const auto* terrain = runtime.ReadTerrain(sector);
        if (!terrain || !(Terrain::Get(*terrain, dx, dy) & (ATTR_BLOCK | ATTR_OBJECT))) {
            out.x = dx;
            out.y = dy;
            return true;
        }
    }
    out.x = x;
    out.y = y;
    return false;
}

bool ValidateLogin(const Runtime& runtime, int32_t index, int32_t x, int32_t y,
    int32_t& validIndex, Point& out) {
    runtime.RequireOwner();
    if (x < 0 || y < 0)
        return false;
    auto map = runtime.Find(index);
    while (!map && index >= 10000) {
        index /= 10000;
        map = runtime.Find(index);
    }
    if (!map)
        return false;
    const auto templateIndex = index >= 10000 ? index / 10000 : index;
    if (!runtime.Metadata().Region(templateIndex) || !runtime.Sector(map, SectorPackageAt(x, y)))
        return false;
    validIndex = index;
    out.x = x;
    out.y = y;
    return true;
}
}
