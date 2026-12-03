#include "../../core/stdafx.h"
#include "MapPopulationService.hpp"
#include "MapWorld.hpp"
#include "../../entity/char_manager.h"

namespace ecs::map_population {
namespace {
void DisposeCharacter(entt::entity actor) { CHARACTER_MANAGER::instance().DestroyCharacter(actor); }
}
size_t CountMonsters(map::MapHandle map) {
    return CountMonsters(MapWorld::instance().MapRuntime(), g_registry, map);
}
void PurgeMonsters(map::MapHandle map) {
    PurgeMonsters(MapWorld::instance().MapRuntime(), g_registry, map, DisposeCharacter);
}
void PurgeStones(map::MapHandle map) {
    PurgeStones(MapWorld::instance().MapRuntime(), g_registry, map, DisposeCharacter);
}
}
