#pragma once
#include <entt/entity/entity.hpp>
#include <cstdint>

namespace ecs::activity {
struct Handle {
    entt::entity entity{entt::null};
    uint64_t world{};
    explicit operator bool() const { return entity != entt::null; }
    bool operator==(const Handle&) const = default;
};
}
