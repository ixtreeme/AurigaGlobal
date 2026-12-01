#pragma once
#include <entt/entity/entity.hpp>
#include <cstdint>

namespace ecs::map {
// World registry handles are distinct from character registry entities.
struct MapHandle {
    entt::entity entity{entt::null};
    uint64_t world{};
    explicit operator bool() const { return entity != entt::null; }
    bool operator==(const MapHandle&) const = default;
};
struct SectorHandle {
    entt::entity entity{entt::null};
    uint64_t world{};
    explicit operator bool() const { return entity != entt::null; }
    bool operator==(const SectorHandle&) const = default;
};
}
