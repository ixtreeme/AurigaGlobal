#pragma once
#include "../ecs/map/MapRuntime.hpp"
#include "../ecs/map/MapActivityHandle.hpp"
#include "../ecs/components/transform_components.hpp"
#include <entt/entt.hpp>
#include <cstdint>
#include <optional>
#include <vector>
#include <utility>
namespace ecs {
struct LostCastlePendingHit {
    entt::entity target{entt::null};
    uint8_t attackType{}, motionArg{};
    uint32_t executeTime{};
    bool isSkill{};
};
struct LostCastleCloneState {
    static constexpr bool in_place_delete = true;
    map::MapHandle map;
    int32_t mapIndex{};
    entt::entity dungeon{entt::null};
    uint32_t allowedPid{};
    entt::entity target{entt::null};
    std::vector<uint8_t> skills;
    std::optional<LostCastlePendingHit> pending;
    int16_t offsetX{},offsetY{};
    uint32_t nextAction{};
    void Retarget(entt::entity replacement) {
        if (target != replacement) pending.reset();
        target = replacement;
    }
    std::optional<LostCastlePendingHit> TakePending(entt::entity currentTarget, int32_t distance, uint32_t now) {
        if (!pending) return {};
        if (pending->target != currentTarget || distance > (pending->isSkill ? 900 : 650)) {
            pending.reset(); return {};
        }
        if (static_cast<int32_t>(now - pending->executeTime) < 0) return {};
        return std::exchange(pending, {});
    }
};
struct LostCastleCloneGroup {
    map::MapHandle map;
    activity::Handle activity;
};
}
namespace LostCastleClones {
template<class DungeonCurrent>
const ecs::LostCastleCloneState* Current(const entt::registry& actors, entt::entity clone,
    const ecs::map::Runtime& maps, DungeonCurrent&& dungeonCurrent) {
    const auto* state = actors.valid(clone) ? actors.try_get<ecs::LostCastleCloneState>(clone) : nullptr;
    const auto* index = state ? actors.try_get<ecs::MapIndex>(clone) : nullptr;
    if (!state || !index || index->value != state->mapIndex || !maps.Valid(state->map) ||
        maps.IsDraining(state->map) || maps.Find(state->mapIndex) != state->map) return nullptr;
    if (state->dungeon != entt::null && (!actors.valid(state->dungeon) || !dungeonCurrent(state->dungeon,state->map))) return nullptr;
    return state;
}
}
