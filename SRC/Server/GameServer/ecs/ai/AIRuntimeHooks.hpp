#pragma once
#include <entt/entity/entity.hpp>
#include <cstdint>
#include <span>

namespace ecs::ai_runtime {
// Optional owner-thread seams keep isolated AI/lifecycle tests independent of
// the full world runtime. Normal GameServer startup installs the implementation.
inline void (*prepareDue)(std::span<const entt::entity>) = nullptr;
inline void (*finishDue)() = nullptr;
inline bool (*tryVictim)(entt::entity, int, entt::entity&) = nullptr;
inline bool useDueQueue = true;

// Increment before sector membership changes. A previously unseen actor can
// enter a captured neighbourhood without touching any captured actor's fields.
inline uint64_t spatialEpoch = 0;
inline void SpatialChanged() { ++spatialEpoch; }
struct FrameScope {
    explicit FrameScope(std::span<const entt::entity> due) { if (prepareDue) prepareDue(due); }
    ~FrameScope() { if (finishDue) finishDue(); }
};
}
