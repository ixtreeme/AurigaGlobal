#pragma once
#include "../ecs/map/MapRuntime.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace AurigaMissionPass::DungeonRuns {
struct State {
    ecs::map::MapHandle map;
    std::set<uint32_t> participants;
    std::map<uint32_t,uint32_t> guilds;
    bool completed{};
};
inline entt::entity Find(const entt::registry& actors, const ecs::map::Runtime& maps, int32_t index) {
    maps.RequireOwner();
    const auto map = maps.Find(index);
    if (!map || maps.IsDraining(map)) return entt::null;
    for (auto [owner,state] : actors.view<const State>().each()) if (state.map == map) return owner;
    return entt::null;
}
inline entt::entity Ensure(entt::registry& actors, const ecs::map::Runtime& maps, int32_t index) {
    maps.RequireOwner(); ecs::map::queries::RequireMutable();
    if (index < 10000) return entt::null;
    if (const auto found = Find(actors,maps,index); found != entt::null) return found;
    const auto map = maps.Find(index);
    if (!map || maps.IsDraining(map)) return entt::null;
    const auto owner = actors.create();
    const State value{map};
    // Signal listeners can remove the component. push publishes construction
    // without emplace's unconditional post-signal component lookup.
    try { actors.storage<State>().push(owner,&value); }
    catch (...) { if (actors.valid(owner)) actors.destroy(owner); throw; }
    if (actors.valid(owner) && !actors.all_of<State>(owner)) { actors.destroy(owner); return entt::null; }
    return actors.valid(owner) && actors.get<State>(owner).map == map && maps.Valid(map) && !maps.IsDraining(map) ? owner : entt::null;
}
inline std::optional<State> Complete(entt::registry& actors, const ecs::map::Runtime& maps, int32_t index) {
    maps.RequireOwner(); ecs::map::queries::RequireMutable();
    const auto owner = Find(actors,maps,index);
    if (owner == entt::null || actors.get<State>(owner).completed) return {};
    auto snapshot = actors.get<State>(owner);
    actors.get<State>(owner).completed = true;
    return snapshot;
}
inline void Reset(entt::registry& actors, const ecs::map::Runtime& maps, ecs::map::MapHandle map) {
    maps.RequireOwner(); ecs::map::queries::RequireMutable();
    std::vector<entt::entity> remove;
    for (auto [owner,state] : actors.view<const State>().each()) if (state.map == map) remove.push_back(owner);
    for (auto owner : remove) if (actors.valid(owner) && actors.all_of<State>(owner) && actors.get<State>(owner).map == map) actors.destroy(owner);
}
inline void Reset(entt::registry& actors, const ecs::map::Runtime& maps, int32_t index) {
    Reset(actors,maps,maps.Find(index));
}
inline void Prune(entt::registry& actors, const ecs::map::Runtime& maps) {
    maps.RequireOwner(); ecs::map::queries::RequireMutable();
    std::vector<entt::entity> remove;
    for (auto [owner,state] : actors.view<const State>().each()) if (!maps.Valid(state.map)) remove.push_back(owner);
    for (auto owner : remove) if (actors.valid(owner) && actors.all_of<State>(owner) && !maps.Valid(actors.get<State>(owner).map)) actors.destroy(owner);
}
}
