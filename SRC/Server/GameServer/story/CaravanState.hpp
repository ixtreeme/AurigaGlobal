#pragma once

#include "CaravanRules.hpp"
#include "CaravanEncounterRules.hpp"
#include "CaravanQuestSystem.hpp"
#include "../ecs/map/MapHandles.hpp"
#include "../ecs/map/MapRuntime.hpp"
#include <entt/entt.hpp>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace CaravanQuest::State {
struct Member {
    uint32_t pid{}; bool ready{}; int mode{}; float x{}, z{-.5f};
    int64_t missing{}; uint32_t lastInput{}, seatChanged{}; bool released{}, entering{};
};
struct Run {
    static constexpr bool in_place_delete = true;
    entt::entity owner{entt::null};
    uint32_t id{}, leader{}; int map{}, arrivalStage{}; ecs::map::MapHandle mapHandle{};
    bool privateMap{}, closing{}, sending{}, entering{}; unsigned leases{}; uint64_t revision{};
    Phase phase{Phase::Offer}; int64_t started{}, changed{}, lastWave{};
    uint32_t lastSend{}, changedTick{};
    std::vector<Member> members; std::vector<entt::entity> enemies;
    entt::entity cart{entt::null}, giver{entt::null}, receiver{entt::null};
    Vehicle vehicle; float x{}, y{}, throttle{.55f}, steer{}; size_t waypoint{1};
    std::string failure; std::set<uint32_t> viewers;
    unsigned encounter{}; uint32_t nextHazard{1}, nextBoardAt{};
    std::vector<Encounter::Hazard> hazards;
};
struct Fixture { ecs::map::MapHandle map; entt::entity giver{entt::null}; bool spawning{}; };
struct Drain { ecs::map::MapHandle map; int index{}; };
struct ReturnRetry { int64_t after{}; };
inline bool MapCurrent(const ecs::map::Runtime& runtime, const Run& run) {
    return runtime.Valid(run.mapHandle) && !runtime.IsDraining(run.mapHandle) && runtime.Find(run.map) == run.mapHandle;
}
inline bool AttachRider(entt::registry& actors, entt::entity actor, uint32_t id, entt::entity owner) {
    const auto validRun = [&] { const auto* run = actors.valid(owner) ? actors.try_get<Run>(owner) : nullptr; return run && !run->closing && run->owner == owner && run->id == id; };
    if (!actors.valid(actor) || !validRun()) return false;
    if (!actors.all_of<Rider>(actor)) {
        const Rider rider{id, owner}; actors.storage<Rider>().push(actor, &rider);
    }
    const auto* rider = actors.valid(actor) ? actors.try_get<Rider>(actor) : nullptr;
    return rider && rider->owner == owner && rider->run == id && validRun();
}

// Only the public run ID is indexed here. Every mutable session value belongs
// to its ECS component. A callback can close its own run; the outer operation
// keeps that component alive until it has observed closing and unwound.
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
    Run* Find(uint32_t id) const {
        const auto it = ids_.find(id);
        auto* run = it == ids_.end() ? nullptr : Find(it->second);
        return run && run->id == id ? run : nullptr;
    }
    Run* Find(entt::entity owner) const {
        auto* run = registry_.valid(owner) ? registry_.try_get<Run>(owner) : nullptr;
        return run && !run->closing && run->owner == owner ? run : nullptr;
    }
    Lease Acquire(uint32_t id) { auto* run = Find(id); return run ? Lease(registry_, run->owner) : Lease{}; }
    Lease Acquire(entt::entity owner) { return Find(owner) ? Lease(registry_, owner) : Lease{}; }
    entt::entity Create(Run value) {
        if (!value.id || Find(value.id)) return entt::null;
        const auto owner = registry_.create(); const auto id = value.id;
        value.owner = owner; value.closing = false; value.leases = 0;
        // EnTT's signal-mixin emplace returns get(owner) after publishing. An
        // observer may have removed/destroyed the component by then; push emits
        // the same signal without that invalid unconditional component read.
        try { registry_.storage<Run>().push(owner, &value); }
        catch (...) { if (registry_.valid(owner)) registry_.destroy(owner); throw; }
        if (!registry_.valid(owner)) return entt::null;
        if (!registry_.all_of<Run>(owner)) { registry_.destroy(owner); return entt::null; }
        const auto& installed = registry_.get<Run>(owner);
        if (installed.id != id || installed.owner != owner || installed.closing) { registry_.destroy(owner); return entt::null; }
        // A construct observer may create another run with the same public ID.
        if (Find(id)) { registry_.destroy(owner); return entt::null; }
        try { ids_[id] = owner; }
        catch (...) { registry_.destroy(owner); throw; }
        return owner;
    }
    template<class Cleanup> bool Close(entt::entity owner, Cleanup&& cleanup) {
        auto lease = Acquire(owner); if (!lease) return false;
        const auto it = ids_.find(lease->id);
        if (it == ids_.end() || it->second != owner) return false;
        ids_.erase(it); lease->closing = true;
        std::forward<Cleanup>(cleanup)(*lease); return true;
    }
    template<class Cleanup> bool Close(uint32_t id, Cleanup&& cleanup) {
        auto* run = Find(id); return run && Close(run->owner, std::forward<Cleanup>(cleanup));
    }
    std::vector<entt::entity> Snapshot() const {
        std::vector<entt::entity> result; result.reserve(ids_.size());
        for (const auto& [id, owner] : ids_) if (auto* run = Find(owner); run && run->id == id) result.push_back(owner);
        return result;
    }
    size_t Size() const { return Snapshot().size(); }
private:
    entt::registry& registry_;
    std::map<uint32_t, entt::entity> ids_;
};
}
