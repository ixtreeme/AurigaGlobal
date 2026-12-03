#include "MapPopulationService.hpp"
#include "../map/SectorQueries.hpp"
#include "../components/identity_components.hpp"
#include "../components/status_components.hpp"
#include <common/service.h>
#include <common/length.h>

namespace ecs::map_population {
namespace {
bool Character(const entt::registry& actors, entt::entity actor) {
    return actors.valid(actor) && actors.all_of<TagCharacter>(actor);
}
bool Monster(const entt::registry& actors, entt::entity actor) {
    if (!Character(actors, actor)) return false;
    const auto* type = actors.try_get<CharacterType>(actor);
    // PlayerRuntime::GetCharType historically defaults to MONSTER when a
    // character has no type component. Do not silently change that policy.
    return !type || type->value == CHAR_TYPE_MONSTER;
}
bool PurgeableMonster(const entt::registry& actors, entt::entity actor) {
    if (!Monster(actors, actor)) return false;
    const auto* flags = actors.try_get<StatusFlags>(actor);
    if (flags && flags->isPet) return false;
#ifdef __NEWPET_SYSTEM__
    if (flags && flags->isNewPet) return false;
#endif
    return true;
}
template<class Predicate>
void Purge(const map::Runtime& maps, const entt::registry& actors, map::MapHandle map,
           const Dispose& dispose, Predicate eligible) {
    maps.RequireOwner();
    map::queries::RequireMutable();
    if (!dispose) return;
    // Preserve the leaf while callbacks mutate their caller's own function slot.
    const Dispose remove = dispose;
    auto visit = [&](entt::entity actor) {
        if (maps.Valid(map) && eligible(actors, actor)) remove(actor);
    };
    map::queries::ForEachInMap(maps, actors, map, visit);
}
}
size_t CountMonsters(const map::Runtime& maps, const entt::registry& actors, map::MapHandle map) {
    maps.RequireOwner();
    size_t count{};
    auto visit = [&](entt::entity actor) {
        if (Monster(actors, actor)) ++count;
    };
    map::queries::ForEachInMap(maps, actors, map, visit);
    return count;
}
void PurgeMonsters(const map::Runtime& maps, const entt::registry& actors, map::MapHandle map, const Dispose& dispose) {
    Purge(maps, actors, map, dispose, PurgeableMonster);
}
void PurgeStones(const map::Runtime& maps, const entt::registry& actors, map::MapHandle map, const Dispose& dispose) {
    Purge(maps, actors, map, dispose, [](const entt::registry& registry, entt::entity actor) {
        return Character(registry, actor) && registry.all_of<TagStone>(actor);
    });
}
}
