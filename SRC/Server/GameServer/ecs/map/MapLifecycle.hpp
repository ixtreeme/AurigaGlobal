#pragma once
#include "MapRuntime.hpp"

namespace ecs::map { class Membership; }
namespace ecs::map::lifecycle {
// Close every sector before the first gameplay callback. Resolution stays
// available through draining; retirement/native allocation disposal follows.
bool Drain(Runtime& runtime, Membership& membership, MapHandle map);
}
