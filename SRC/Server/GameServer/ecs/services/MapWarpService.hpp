#pragma once
#include "../map/MapHandles.hpp"
#include "../map/MapActivityHandle.hpp"
#include <cstdint>
namespace ecs {
activity::Handle QueueVillageWarp(map::MapHandle source, int64_t delay);
}
