#pragma once
#include "MapRuntime.hpp"

namespace ecs::map { class Membership; }
namespace ecs::map::lifecycle {
// Close every sector before the first gameplay callback. Handle lookup stays
// available through draining; retirement of the ECS rows follows.
bool Drain(Runtime& runtime, Membership& membership, MapHandle map);
}
