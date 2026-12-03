#pragma once
#include "MapRuntime.hpp"

namespace ecs::map::locations {

// Requires a bound terrain page, preserving Terrain's owner-side lookup cache.
bool IsMovable(Runtime& runtime, int32_t index, int32_t x, int32_t y);

// The handle fixes map identity for the whole search. Success and failure write
// x/y only; z is never read or changed. Unbound terrain is traversable here.
bool FindMovable(const Runtime& runtime, MapHandle map, int32_t x, int32_t y, Point& out);

// Login admission checks metadata and a hosted sector, not terrain flags.
// Missing private instances fall back to their template's index. On failure
// neither output is touched; on success only validIndex and out.x/y are written.
bool ValidateLogin(const Runtime& runtime, int32_t index, int32_t x, int32_t y,
    int32_t& validIndex, Point& out);

}
