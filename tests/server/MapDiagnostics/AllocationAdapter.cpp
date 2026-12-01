#include "MapFacade.hpp"
#include "stdafx.h"
#include "AllocationAdapter.hpp"
#include "../../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"

ecs::map::MapAdapters MapNativeAdapter::Hooks() noexcept {
    return {nullptr,
        [](void*) -> void* { return new SECTREE_MAP; },
        [](void*) -> void* { return new SECTREE(SECTREE::Unbound{}); },
        [](void*, void* map) noexcept { delete static_cast<SECTREE_MAP*>(map); },
        [](void*, void* sector) noexcept { delete static_cast<SECTREE*>(sector); },
        [](void* address, ecs::map::Runtime& runtime, ecs::map::MapHandle handle, const ecs::map::Geometry* geometry) noexcept {
            auto* map = static_cast<SECTREE_MAP*>(address);
            map->runtime_ = &runtime; map->runtimeHandle_ = handle; map->geometry_ = geometry;
        },
        [](void* address, uint32_t package, ecs::map::SectorHandle handle, ecs::map::SectorAccess state) noexcept {
            auto* sector = static_cast<SECTREE*>(address);
            sector->BindRuntime(package, handle, state);
        }};
}
