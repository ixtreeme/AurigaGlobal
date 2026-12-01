#pragma once
// Native facade diagnostics only. Production map callers use ECS handles.
#include "MapDiagnostics/MapFacade.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
inline SECTREE_MAP* NativeMap(ecs::MapWorld& world, int32_t index) {
    return static_cast<SECTREE_MAP*>(world.MapRuntime().Resolve(world.MapRuntime().Find(index)));
}
inline SECTREE* NativeSector(ecs::MapWorld& world, int32_t index, int32_t x, int32_t y) {
    return static_cast<SECTREE*>(world.MapRuntime().Resolve(world.SectorAt(index, x, y)));
}
