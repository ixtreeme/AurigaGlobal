#include "MapLifecycle.hpp"
#include "SectorMembership.hpp"
#include "SectorQueries.hpp"

namespace ecs::map::lifecycle {
bool Drain(Runtime& runtime, Membership& membership, MapHandle map) {
    queries::RequireMutable();
    // Allocate before closing, as with map publication. Callbacks retain only
    // generations; retiring/replacing a later sector cannot revive its cursor.
    const auto snapshot = runtime.Capture(map);
    if (!snapshot.map || !runtime.BeginDrain(map)) return false;
    for (const auto sector : snapshot.sectors) membership.Drain(sector);
    return true;
}
}
