#pragma once
#include "../../core/typedef.h"
#include <cstdint>

namespace ecs::map_location {
// Entry points for content/network map indices. The ECS core owns all lookup
// and terrain policy; these functions bind it to the process's current world.
bool IsMovable(int32_t index, int32_t x, int32_t y);
// Writes x/y on success or failure, retaining the caller's z in both cases.
bool FindMovable(int32_t index, int32_t x, int32_t y, PIXEL_POSITION& out);
// On failure all outputs stay unchanged. A missing private instance may resolve
// to its public template according to the existing saved-index format.
bool ValidateLogin(int32_t index, int32_t x, int32_t y, int32_t& validIndex, PIXEL_POSITION& out);
}
