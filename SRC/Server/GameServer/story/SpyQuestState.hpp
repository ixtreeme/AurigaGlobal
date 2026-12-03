#pragma once
#include "SpyQuestRules.hpp"
#include "../ecs/map/MapHandles.hpp"
#include "../ecs/map/MapRuntime.hpp"
#include <entt/entt.hpp>
#include <optional>
#include <utility>

namespace SpyQuest::State {
enum class Phase { Offer, Planning, Following, Meeting, Cinematic, Combat, Return };
struct Run {
    static constexpr bool in_place_delete = true;
    entt::entity owner{entt::null};
    ecs::map::MapHandle mapHandle{};
    uint32_t pid{}, nonce{};
    int map{};
    bool closing{}; unsigned leases{};
    entt::entity giver{entt::null}, guard{entt::null}, balso{entt::null};
    Phase phase{Phase::Offer};
    int64_t started{}, changed{}, farSince{}, lastSent{}, followGraceUntil{};
    int suspicion{}; size_t waypoint{}, escapeWaypoint{};
    std::optional<RouteSearch> search; std::vector<Cell> route, goals;
    Cell meeting, start; size_t goalIndex{};
    std::optional<RouteSearch> approach; std::vector<Cell> approachRoute;
    size_t approachPoint{}; int sceneStage{}, ability{}, pendingAbility{-1};
    bool aura{}, knocked{}; int64_t abilityAt{}; uint32_t hitAt{}, busyUntil{};
};
inline bool MapCurrent(const ecs::map::Runtime& runtime, const Run& run) {
    return runtime.Valid(run.mapHandle) && !runtime.IsDraining(run.mapHandle) && runtime.Find(run.map) == run.mapHandle;
}
// The PID directory does not own quest state. Retired controllers stay alive
// until nested operations unwind, so cleanup can admit a reconnect/replacement
// without invalidating the old operation or transferring its NPC relations.
class RunIndex {
public:
    class Lease {
    public:
        Lease() = default;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        Lease(Lease&& other) noexcept : registry_(std::exchange(other.registry_, nullptr)), owner_(other.owner_) {}
        ~Lease() {
            if (!registry_ || !registry_->valid(owner_)) return;
            auto* run = registry_->try_get<Run>(owner_);
            if (run && --run->leases == 0 && run->closing) registry_->destroy(owner_);
        }
        Run* Get() const { return registry_ && registry_->valid(owner_) ? registry_->try_get<Run>(owner_) : nullptr; }
        Run& operator*() const { return *Get(); }
        Run* operator->() const { return Get(); }
        explicit operator bool() const { return Get() != nullptr; }
    private:
        friend class RunIndex;
        Lease(entt::registry& registry, entt::entity owner) : registry_(&registry), owner_(owner) { ++registry.get<Run>(owner).leases; }
        entt::registry* registry_{}; entt::entity owner_{entt::null};
    };

    explicit RunIndex(entt::registry& registry) : registry_(registry) {}
    Run* Find(uint32_t pid) const {
        const auto it = ids_.find(pid);
        auto* run = it == ids_.end() ? nullptr : Find(it->second);
        return run && run->pid == pid ? run : nullptr;
    }
    Run* Find(entt::entity owner) const {
        auto* run = registry_.valid(owner) ? registry_.try_get<Run>(owner) : nullptr;
        return run && !run->closing && run->owner == owner ? run : nullptr;
    }
    Lease Acquire(uint32_t pid) { auto* run = Find(pid); return run ? Lease(registry_, run->owner) : Lease{}; }
    Lease Acquire(entt::entity owner) { return Find(owner) ? Lease(registry_, owner) : Lease{}; }
    entt::entity Create(Run value) {
        if (!value.pid || Find(value.pid)) return entt::null;
        const auto owner = registry_.create(); const auto pid = value.pid;
        value.owner = owner; value.closing = false; value.leases = 0;
        // EnTT's signal-mixin emplace returns get(owner) after publishing. An
        // observer may have removed/destroyed the component by then; push emits
        // the same signal without that invalid unconditional component read.
        try { registry_.storage<Run>().push(owner, &value); }
        catch (...) { if (registry_.valid(owner)) registry_.destroy(owner); throw; }
        if (!registry_.valid(owner)) return entt::null;
        if (!registry_.all_of<Run>(owner)) { registry_.destroy(owner); return entt::null; }
        const auto& installed = registry_.get<Run>(owner);
        if (installed.pid != pid || installed.owner != owner || installed.closing) { registry_.destroy(owner); return entt::null; }
        // A construct observer may create another run with the same public ID.
        if (Find(pid)) { registry_.destroy(owner); return entt::null; }
        try { ids_[pid] = owner; }
        catch (...) { registry_.destroy(owner); throw; }
        return owner;
    }
    template<class Cleanup> bool Close(entt::entity owner, Cleanup&& cleanup) {
        auto lease = Acquire(owner); if (!lease) return false;
        const auto it = ids_.find(lease->pid);
        if (it == ids_.end() || it->second != owner) return false;
        ids_.erase(it); lease->closing = true;
        std::forward<Cleanup>(cleanup)(*lease); return true;
    }
    template<class Cleanup> bool Close(uint32_t pid, Cleanup&& cleanup) {
        auto* run = Find(pid); return run && Close(run->owner, std::forward<Cleanup>(cleanup));
    }
    std::vector<entt::entity> Snapshot() const {
        std::vector<entt::entity> result; result.reserve(ids_.size());
        for (const auto& [pid, owner] : ids_) if (auto* run = Find(owner); run && run->pid == pid) result.push_back(owner);
        return result;
    }
    size_t Size() const { return Snapshot().size(); }
private:
    entt::registry& registry_;
    std::map<uint32_t, entt::entity> ids_;
};
}
