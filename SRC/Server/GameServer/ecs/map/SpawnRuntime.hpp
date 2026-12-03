#pragma once
#include "SpawnHandle.hpp"
#include "MapHandles.hpp"
#include <entt/entt.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <queue>
#include <thread>
#include <vector>

namespace ecs::spawn {
enum class Kind : uint8_t { Mob, Group, Exception, GroupGroup, Anywhere };
struct Definition {
    Kind kind{Kind::Mob};
    map::MapHandle map;
    int32_t mapIndex{};
    entt::entity dungeon{entt::null};
    int sx{}, sy{}, ex{}, ey{};
    uint8_t zSection{}, direction{};
    uint32_t intervalSeconds{};
    int maxCount{}, vnum{};
    bool aggressive{}, global{};
};
using Source = Definition;
// Copies only: callers cannot retain references into the private spawn registry.
struct Record {
    Definition definition;
    int count{};
    bool scheduled{};
    int64_t duePulse{};
};

class Runtime {
public:
    using Validate = std::function<bool(const Definition&)>;
    // True means the reserved logical spawn was linked, even if an immediate
    // actor destruction already called Release. A confirmed origin also proves
    // linkage across observer exceptions/false returns; other failures roll back.
    using Spawn = std::function<bool(Handle, const Definition&)>;

    Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    Handle Create(Definition definition);
    std::optional<Record> Read(Handle handle) const;
    bool Valid(Handle handle) const;
    size_t Size() const;
    bool Schedule(Handle handle, int64_t duePulse);
    size_t Fill(Handle handle, const Spawn& spawn);
    size_t Fill(Handle handle, const Validate& validate, const Spawn& spawn);
    // Transient handshake around installing an actor's origin component. It
    // distinguishes a linked reservation from a construction failure.
    void BeginLink(Handle handle, entt::entity actor);
    void ConfirmLink(Handle handle, entt::entity actor);
    void Update(int64_t pulse, int passesPerSecond, const Validate& validate, const Spawn& spawn);
    bool Release(Handle handle);
    bool Erase(Handle handle);
    size_t EraseMap(map::MapHandle map);
    size_t EraseDungeon(entt::entity dungeon);
    void Clear();
    // Mirrors an event reset to one pulse from now; only scheduled globals match.
    size_t ResetGlobal(int x, int y, int64_t pulse);
    bool AddException(map::MapHandle map, int sx, int sy, int ex, int ey, uint8_t z);
    bool IsException(int x, int y) const;
    // Heap size, including bounded stale entries, for scheduler diagnostics.
    size_t PendingDeadlines() const;

private:
    struct Population { int count{}; };
    struct Attempt {
        Handle handle;
        entt::entity candidate{entt::null};
        bool confirmed{}, active{};
    };
    struct Timing {
        int64_t duePulse{};
        uint64_t revision{}, order{};
        bool scheduled{};
    };
    struct Exception {
        map::MapHandle map;
        int sx{}, sy{}, ex{}, ey{};
        uint8_t z{};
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
    bool Unchanged(Handle handle, uint64_t revision) const;
    size_t FillNow(Handle handle, const Validate& validate, const Spawn& spawn);
    void Rollback(Handle handle);
    void Compact();
    entt::registry registry_;
    Queue deadlines_;
    std::thread::id owner_;
    uint64_t world_{}, nextOrder_{};
    size_t scheduled_{};
    Handle dispatching_;
    std::vector<Attempt> filling_;
    bool updating_{};
};
}
