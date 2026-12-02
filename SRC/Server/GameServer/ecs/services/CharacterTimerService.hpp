#pragma once
#include "../map/MapActivityHandle.hpp"
#include <entt/entt.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace ecs::character_timers {
enum class Kind : uint8_t { Recovery, Death, Stun };
struct Snapshot {
    entt::entity actor{entt::null};
    Kind kind{};
    activity::Handle task;
    entt::entity context{entt::null};
    uint64_t serial{};
    bool operator==(const Snapshot&) const = default;
};
using Callback = int64_t (*)(const Snapshot&);
struct Slot {
    activity::Handle task;
    Callback callback{};
    bool armed{}, dispatching{};
    entt::entity context{entt::null};
    uint64_t serial{};
};
struct State {
    static constexpr bool in_place_delete = true;
    std::array<Slot,3> slots{};
    bool closing{};
};
// Non-owning publication stamps survive timer-state removal/cancellation. A
// canceled successor must still fence an older callback's partial rollback.
struct Generations {
    std::array<activity::Handle,3> latest{};
    std::array<uint64_t,3> serials{};
};
// Character-scoped work survives ordinary map transfers. Only the complete
// actor and task generations authorize dispatch; live mutation is owner-only.
bool Schedule(entt::entity actor, Kind kind, int64_t delayPulses, Callback callback,
              entt::entity context = entt::null);
std::optional<Snapshot> Read(entt::entity actor, Kind kind);
bool Current(const Snapshot& snapshot);
bool Latest(const Snapshot& snapshot);
// A terminal callback hides its armed slot before publishing gameplay events.
// Current remains usable while dispatching; a successor invalidates the old task.
bool Consume(const Snapshot& snapshot);
// Ordinary cancel sees only armed work, matching an already-cleared timer slot.
bool Cancel(entt::entity actor, Kind kind);
// Teardown also invalidates a consumed callback that is currently executing.
void CancelAll(entt::entity actor);
void Update(int64_t pulse);
void Clear();
int64_t Deadline(int64_t delayPulses);
int64_t Pulse();
size_t Size();
std::optional<int64_t> Remaining(const Snapshot& snapshot);
}
