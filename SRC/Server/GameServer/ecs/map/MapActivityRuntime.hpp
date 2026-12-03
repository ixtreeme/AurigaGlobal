#pragma once
#include "MapActivityHandle.hpp"
#include "MapHandles.hpp"
#include <entt/entt.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace ecs::activity {
struct Payload {
    map::MapHandle map;
    entt::entity owner{entt::null};
    uint32_t kind{};
    std::array<int64_t, 6> values{};
    std::string text;
};

class Runtime {
public:
    // Positive delay repeats from the current pulse. Zero/negative delay stops.
    // Explicit cancellation or rescheduling in the callback takes precedence.
    using Callback = std::function<int64_t(Handle, const Payload&)>;
    using Validate = std::function<bool(const Payload&)>;
    using Finish = std::function<void(Handle, const Payload&)>;

    Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    Handle Schedule(Payload payload, int64_t duePulse, Callback callback, Finish finish = {});
    std::optional<Payload> Read(Handle handle) const;
    bool Valid(Handle handle) const;
    bool Cancel(Handle handle);
    bool Reschedule(Handle handle, int64_t duePulse);
    bool SetValues(Handle handle, std::array<int64_t, 6> values);
    size_t Size() const;
    size_t PendingDeadlines() const;
    int64_t Pulse() const;
    size_t CancelMap(map::MapHandle map);
    size_t CancelOwner(entt::entity owner);
    void Clear();
    void Update(int64_t pulse, const Validate& validate);

private:
    struct Handler { Callback callback; Finish finish; };
    struct Timing {
        int64_t duePulse{};
        uint64_t revision{}, order{};
        bool scheduled{};
    };
    struct Deadline {
        int64_t pulse{};
        uint64_t order{}, revision{};
        Handle handle;
    };
    struct Later {
        bool operator()(const Deadline& a, const Deadline& b) const {
            return a.pulse > b.pulse || (a.pulse == b.pulse && a.order > b.order);
        }
    };
    using Queue = std::priority_queue<Deadline, std::vector<Deadline>, Later>;
    void Owner() const;
    void Mutable() const;
    bool Has(Handle handle) const;
    bool Unchanged(Handle handle, uint64_t revision, uint64_t order) const;
    void Compact();
    entt::registry registry_;
    Queue deadlines_;
    std::thread::id owner_;
    uint64_t world_{}, nextOrder_{};
    size_t scheduled_{};
    int64_t pulse_{};
    bool updating_{};
};
}
