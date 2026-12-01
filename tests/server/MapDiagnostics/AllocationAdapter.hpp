#pragma once
#include "../../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"

// Allocation/binding leaves only. ECS owns every published facade lease.
struct MapNativeAdapter {
    static ecs::map::MapAdapters Hooks() noexcept;
};
