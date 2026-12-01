#pragma once

#include <entt/entt.hpp>

#include "../world/sectree_manager.h"
#include "../core/typedef.h"
#include "Registry.hpp"
#include "services/SpatialService.hpp"
#include "components/spatial_components.hpp"

namespace ecs {

// Coordinate lookup returns a full ECS generation, without resolving a facade.
inline map::SectorHandle SectorHandleAt(int32_t mapIndex, int32_t x, int32_t y)
{
    return SECTREE_MANAGER::instance().MapRuntime().Locate(mapIndex, map::SectorPackageAt(x, y));
}

// Resolve the owning sector from authoritative ECS membership.
// Returns nullptr if the entity has no SectorPlacement component.
inline LPSECTREE SectorOf(entt::registry& reg, entt::entity e)
{
    if (!reg.valid(e)) return nullptr;
    auto* sp = reg.try_get<ecs::SectorPlacement>(e);
    if (!sp)
        return nullptr;

    if (sp->owner)
        return SECTREE_MANAGER::instance().MapRuntime().Resolve(sp->owner);

    return SECTREE_MANAGER::instance().Get(
        sp->mapIndex, static_cast<int32_t>(sp->sectorX), static_cast<int32_t>(sp->sectorY));
}

// Iterate all entities visible from the sector of entity `e`.
// Native callbacks take entt::entity; unmigrated callbacks use the sector adapter.
// Returns immediately if SectorPlacement is missing.
template <typename Func>
inline void ForEachAround(entt::registry& reg, entt::entity e, Func&& func)
{
    const auto* placement = reg.valid(e) ? reg.try_get<ecs::SectorPlacement>(e) : nullptr;
    if (placement && placement->owner) {
        map::queries::ForEachAround(SECTREE_MANAGER::instance().MapRuntime(), reg, placement->owner, func);
        return;
    }
    LPSECTREE tree = SectorOf(reg, e);
    if (!tree)
        return;
    tree->ForEachAround(func);
}

// Published gameplay/AI queries resolve ECS components directly. The native
// fallback is only for standalone construction and isolated service doubles.
template<class F> inline void VisitAround(entt::registry& reg, const SECTREE* tree, F&& visit)
{
    if (!tree) return;
    if (const auto owner = tree->RuntimeHandle()) {
        map::queries::VisitAround(SECTREE_MANAGER::instance().MapRuntime(), reg, owner, std::forward<F>(visit));
        return;
    }
    tree->VisitAround(std::forward<F>(visit));
}

// Resolve LPSECTREE directly from map coordinates.
inline LPSECTREE SectorAt(int32_t mapIndex, int32_t x, int32_t y)
{
    return SECTREE_MANAGER::instance().Get(mapIndex, x, y);
}

inline void RemoveFromSector(entt::registry& reg, entt::entity entity)
{
    const auto* placement = reg.valid(entity) ? reg.try_get<ecs::SectorPlacement>(entity) : nullptr;
    if (placement && placement->owner) {
        SECTREE_MANAGER::instance().MembershipOps().Remove(placement->owner, entity);
        return;
    }
    if (auto* tree = SectorOf(reg, entity)) tree->RemoveEntity(entity);
}

// ECS-side wrapper for movable-position check.
// Delegates to legacy SECTREE_MANAGER::IsMovablePosition.
inline bool IsMovablePosition(int32_t mapIndex, int32_t x, int32_t y)
{
    return SECTREE_MANAGER::instance().IsMovablePosition(mapIndex, x, y);
}

// Published terrain queries use the ECS page service without a native facade.
inline bool IsAttrAt(int32_t mapIndex, int32_t x, int32_t y, uint32_t dwFlag)
{
    return (SECTREE_MANAGER::instance().TerrainOps().At(mapIndex, x, y) & dwFlag) != 0;
}

// Empire lookup by map index.
inline uint8_t GetEmpireFromMap(int32_t mapIndex)
{
    return SECTREE_MANAGER::instance().MapRuntime().Metadata().Empire(mapIndex);
}

// Recall position lookup.
inline bool GetRecallPosition(int32_t mapIndex, uint8_t empire, PIXEL_POSITION& outPos)
{
    return SECTREE_MANAGER::instance().MapRuntime().Metadata().Recall(mapIndex, empire, outPos);
}

// Map metadata lookup by map index.
inline LPSECTREE_MAP GetMap(int32_t mapIndex)
{
    return SECTREE_MANAGER::instance().GetMap(mapIndex);
}

// Map index from world coordinates.
inline int32_t MapIndexAt(int32_t x, int32_t y)
{
    return SECTREE_MANAGER::instance().MapRuntime().Metadata().IndexAt(x, y);
}

// Movable position search (complex path - wraps as-is).
inline bool GetMovablePosition(int32_t mapIndex, int32_t x, int32_t y, PIXEL_POSITION& outPos)
{
    return SECTREE_MANAGER::instance().GetMovablePosition(mapIndex, x, y, outPos);
}

} // namespace ecs
