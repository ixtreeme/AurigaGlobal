#include "../../core/stdafx.h"
#include "MapLocationService.hpp"
#include "MapWorld.hpp"
#include "../map/MapLocations.hpp"

namespace ecs::map_location {
bool IsMovable(int32_t index, int32_t x, int32_t y) {
    return map::locations::IsMovable(MapWorld::instance().MapRuntime(), index, x, y);
}
bool FindMovable(int32_t index, int32_t x, int32_t y, PIXEL_POSITION& out) {
    auto& runtime = MapWorld::instance().MapRuntime();
    map::Point point{x, y, 0};
    const bool found = map::locations::FindMovable(runtime, runtime.Find(index), x, y, point);
    out.x = point.x;
    out.y = point.y;
    return found;
}
bool ValidateLogin(int32_t index, int32_t x, int32_t y, int32_t& validIndex, PIXEL_POSITION& out) {
    // Login callers may supply uninitialized outputs. Never read or overwrite z
    // while adapting the core's value result to the retained wire/content type.
    map::Point point{};
    int32_t resolved{};
    if (!map::locations::ValidateLogin(MapWorld::instance().MapRuntime(), index, x, y, resolved, point))
        return false;
    validIndex = resolved;
    out.x = point.x;
    out.y = point.y;
    return true;
}
}
