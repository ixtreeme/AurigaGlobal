#pragma once

#include <entt/entt.hpp>

#include "services/MapWorld.hpp"
#include "map/SectorQueries.hpp"
#include "../core/typedef.h"
#include "Registry.hpp"
#include "services/SpatialService.hpp"
#include "components/spatial_components.hpp"

namespace ecs {

inline map::MapHandle MapHandleForIndex(int32_t mapIndex)
{
    return ecs::MapWorld::instance().MapRuntime().Find(mapIndex);
}

template <typename Func>
inline void ForEachInMap(const entt::registry& reg, map::MapHandle owner, Func&& func)
{
    map::queries::ForEachInMap(ecs::MapWorld::instance().MapRuntime(), reg, owner, func);
}

// Coordinate lookup returns a full ECS generation, without resolving a facade.
inline map::SectorHandle SectorHandleAt(int32_t mapIndex, int32_t x, int32_t y)
{
    return ecs::MapWorld::instance().MapRuntime().Locate(mapIndex, map::SectorPackageAt(x, y));
}

// Published membership only: missing/stale ownership never falls back to coordinates.
template <typename Func>
inline void ForEachAround(entt::registry& reg, entt::entity e, Func&& func)
{
    auto& runtime = ecs::MapWorld::instance().MapRuntime();
    const auto owner = map::queries::Owner(runtime, reg, e);
    if (owner) map::queries::ForEachAround(runtime, reg, owner, func);
}

inline void RemoveFromSector(entt::registry& reg, entt::entity entity)
{
    ecs::MapWorld::instance().MapRuntime().RequireOwner();
    const auto* placement = reg.valid(entity) ? reg.try_get<ecs::SectorPlacement>(entity) : nullptr;
    if (placement && placement->owner) {
        ecs::MapWorld::instance().MembershipOps().Remove(placement->owner, entity);
        return;
    }
}

// ECS-side wrapper for movable-position check.
// Delegates to legacy ecs::MapWorld::IsMovablePosition.
inline bool IsMovablePosition(int32_t mapIndex, int32_t x, int32_t y)
{
    return ecs::MapWorld::instance().IsMovablePosition(mapIndex, x, y);
}

// Published terrain queries use the ECS page service without a native facade.
inline bool IsAttrAt(int32_t mapIndex, int32_t x, int32_t y, uint32_t dwFlag)
{
    return (ecs::MapWorld::instance().TerrainOps().At(mapIndex, x, y) & dwFlag) != 0;
}

// Empire lookup by map index.
inline uint8_t GetEmpireFromMap(int32_t mapIndex)
{
    return ecs::MapWorld::instance().MapRuntime().Metadata().Empire(mapIndex);
}

// Recall position lookup.
inline bool GetRecallPosition(int32_t mapIndex, uint8_t empire, PIXEL_POSITION& outPos)
{
    return ecs::MapWorld::instance().MapRuntime().Metadata().Recall(mapIndex, empire, outPos);
}

// Map index from world coordinates.
inline int32_t MapIndexAt(int32_t x, int32_t y)
{
    return ecs::MapWorld::instance().MapRuntime().Metadata().IndexAt(x, y);
}

// Movable position search (complex path - wraps as-is).
inline bool GetMovablePosition(int32_t mapIndex, int32_t x, int32_t y, PIXEL_POSITION& outPos)
{
    return ecs::MapWorld::instance().GetMovablePosition(mapIndex, x, y, outPos);
}

} // namespace ecs
