#pragma once
#include "../map/PrivateMaps.hpp"

namespace ecs {
// Binding to the authoritative world, membership and native allocation leaves.
// Private identity, capacity, draining and recycling are implemented by ECS.
map::Instances MapInstances();
}
