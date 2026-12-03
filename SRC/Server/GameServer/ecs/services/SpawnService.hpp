#pragma once
#include "../map/SpawnHandle.hpp"
#include <cstddef>
#include <cstdint>

namespace ecs {
// Owner-thread gameplay leaves for ECS spawn records and their pulse deadlines.
std::size_t SpawnNow(spawn::Handle handle);
void UpdateSpawns(int64_t pulse);
}
