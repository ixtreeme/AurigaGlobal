#pragma once
#include "../map/PrivateMaps.hpp"

namespace ecs {
// Bind ECS map publication and membership to the world's gameplay hooks.
// Private identity, capacity, draining and recycling are implemented by ECS.
map::Instances MapInstances();
}
