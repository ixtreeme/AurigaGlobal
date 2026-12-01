#include "stdafx.h"
#include "MapNativeAdapter.hpp"
#include "sectree_manager.h"

ecs::map::MapAdapters MapNativeAdapter::Hooks() noexcept {
    return {nullptr,
        [](void*) { return new SECTREE_MAP; },
        [](void*) { return new SECTREE(SECTREE::Unbound{}); },
        [](void*, SECTREE_MAP* map) noexcept { delete map; },
        [](void*, SECTREE* sector) noexcept { delete sector; },
        [](SECTREE_MAP* map, ecs::map::Runtime& runtime, ecs::map::MapHandle handle, const ecs::map::Geometry* geometry) noexcept {
            map->runtime_ = &runtime; map->runtimeHandle_ = handle; map->geometry_ = geometry;
        },
        [](SECTREE* sector, uint32_t package, ecs::map::SectorHandle handle, ecs::map::SectorAccess state) noexcept {
            sector->BindRuntime(package, handle, state);
        }};
}
