#pragma once
#include "EclipseRaidRules.hpp"
#include "EclipseRaidSource.hpp"
#include "EclipseRaidSystem.hpp"
#include "../ecs/components/transform_components.hpp"
#include <functional>
#include "icc/Difficulty.hpp"
#include "../ecs/map/MapRuntime.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include <entt/entt.hpp>
#include <exception>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <utility>

namespace EclipseRaid::RuntimeState {
using SourceRuntime=EncounterSource<entt::entity>;
void ResetSource(std::shared_ptr<SourceRuntime>& source,const void* owner) noexcept;
struct Member {
    uint32_t pid{}; bool ready{},rewarded{}; uint32_t lastAction{},missing{};
    Mechanic aura{Mechanic::Strike};uint32_t auraEnd{},object{};int stacks{};
    mutable entt::entity actor{entt::null};bool entering{true};int32_t entryIndex{};ecs::map::MapHandle entryMap;
};
struct Run {
    static constexpr bool in_place_delete=true;
    entt::entity owner{entt::null};bool closing{},sending{};unsigned leases{},calls{};uint64_t revision{},incarnation{};
    std::shared_ptr<SourceRuntime> source;
    std::set<uint32_t> rooted;ICC::Difficulty mode{ICC::Difficulty::Normal10};
    uint32_t id{},leader{},started{},changed{},lastSend{},emptyAt{},combatAt{},immuneUntil{},countdownAt{};
    int countdownEncounter{};ecs::map::MapHandle mapHandle;int map{},encounter{},empowered{},resource{},phase{};
    uint16_t cleared{};State state{State::Waiting};std::vector<Member> members;
    std::vector<entt::entity> actors,bosses,pendingDeaths;std::set<uint32_t> dead;
    std::vector<Hazard> hazards;Scheduler scheduler;uint32_t nextHazard{1};uint64_t barrier{};
    bool completionPending{},gmTesting{};
    ~Run(){closing=true;ResetSource(source,this);}
};
inline bool MapCurrent(const ecs::map::Runtime& maps,const Run& run) {
    return maps.Valid(run.mapHandle)&&!maps.IsDraining(run.mapHandle)&&maps.Find(run.map)==run.mapHandle;
}
class RunIndex {
public:
    class Lease {
    public:
        Lease() = default;
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        Lease(Lease&& other) noexcept : registry_(std::exchange(other.registry_, nullptr)), owner_(other.owner_),incarnation_(other.incarnation_) {}
        Lease& operator=(Lease&& other) noexcept {
            if(this!=&other){Lease incoming(std::move(other));std::swap(registry_,incoming.registry_);std::swap(owner_,incoming.owner_);std::swap(incarnation_,incoming.incarnation_);}return *this;
        }
        ~Lease() {
            if (!registry_ || !registry_->valid(owner_)) return;
            auto* run = registry_->try_get<Run>(owner_);
            if (run && run->incarnation==incarnation_ && run->leases && --run->leases == 0 && run->closing) registry_->destroy(owner_);
        }
        Run* Get() const {auto* run=registry_&&registry_->valid(owner_)?registry_->try_get<Run>(owner_):nullptr;return run&&run->incarnation==incarnation_?run:nullptr;}
        Run& operator*() const { return *Get(); }
        Run* operator->() const { return Get(); }
        explicit operator bool() const { return Get() != nullptr; }
    private:
        friend class RunIndex;
        Lease(entt::registry& registry, entt::entity owner) : registry_(&registry), owner_(owner),incarnation_(registry.get<Run>(owner).incarnation) { ++registry.get<Run>(owner).leases; }
        entt::registry* registry_{}; entt::entity owner_{entt::null};uint64_t incarnation_{};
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
        ecs::map::queries::RequireMutable();
        if (!value.id || value.source || Find(value.id)) return entt::null;
        const auto owner = registry_.create(); const auto id = value.id;
        value.owner = owner; value.closing = false; value.leases = 0;value.calls=0;value.incarnation=nextIncarnation_++;
        const auto incarnation=value.incarnation;
        const auto discardOwned=[&] {
            if(!registry_.valid(owner))return;
            const auto* current=registry_.try_get<Run>(owner);
            if(!current||current->incarnation==incarnation)registry_.destroy(owner);
        };
        // EnTT's signal-mixin emplace returns get(owner) after publishing. An
        // observer may have removed/destroyed the component by then; push emits
        // the same signal without that invalid unconditional component read.
        try { registry_.storage<Run>().push(owner, &value); }
        catch (...) {discardOwned();throw;}
        if (!registry_.valid(owner)) return entt::null;
        if (!registry_.all_of<Run>(owner)) {discardOwned();return entt::null;}
        const auto& installed = registry_.get<Run>(owner);
        if (installed.id != id || installed.owner != owner || installed.closing || installed.incarnation!=incarnation) {discardOwned();return entt::null;}
        // A construct observer may create another run with the same public ID.
        if (Find(id)) {discardOwned();return entt::null;}
        try { ids_[id] = owner; }
        catch (...) {discardOwned();throw;}
        return owner;
    }
    template<class Cleanup> bool Close(entt::entity owner, Cleanup&& cleanup) {
        ecs::map::queries::RequireMutable();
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
    std::map<uint32_t, entt::entity> ids_;uint64_t nextIncarnation_{1};
};

// Captured subject ownership is checked after each callback-capable leaf as
// well as controller/map identity. A valid entity transferred elsewhere is not
// permission to continue an old encounter operation on that entity.
class Ownership {
public:
    Ownership(const entt::registry& actors,const ecs::map::Runtime& maps,const RunIndex& index,const Run& run)
        :actors_(actors),maps_(maps),index_(index),owner_(run.owner),incarnation_(run.incarnation),map_(run.mapHandle),mapIndex_(run.map),members_(run.members){}
    bool Candidate(entt::entity actor)const {
        if(!actors_.valid(actor))return false;
        if(actors_.all_of<::EclipseRaid::Actor>(actor))return (*this)(actor,true);
        const auto* index=actors_.try_get<ecs::MapIndex>(actor);
        const auto source=Placement(actor);
        return index&&(index->value==mapIndex_||index->value==0)&&(!source||source==map_);
    }
    bool operator()(entt::entity actor,bool cleanup)const {
        if(!actors_.valid(actor))return false;
        if(const auto* relation=actors_.try_get<::EclipseRaid::Actor>(actor)) {
            if(relation->retiring||relation->controller!=owner_||relation->incarnation!=incarnation_)return false;
            const auto* index=actors_.try_get<ecs::MapIndex>(actor);
            if(!index||(index->value!=mapIndex_&&!(relation->publishing&&index->value==0)))return false;
            const auto source=Placement(actor);
            if(cleanup)return !source||source==map_;
            return source==map_||(!source&&relation->publishing);
        }
        const auto member=std::find_if(members_.begin(),members_.end(),[&](const Member& value){return value.actor==actor;});
        if(member==members_.end())return false;
        if(cleanup) {
            for(const auto candidate:index_.Snapshot())if(candidate!=owner_)if(const auto* run=index_.Find(candidate))
                for(const auto& current:run->members)if(current.actor==actor)return false;
            return true;
        }
        const auto* index=actors_.try_get<ecs::MapIndex>(actor);if(!index)return false;
        const auto source=Placement(actor);
        if(index->value==mapIndex_&&source==map_)return true;
        return member->entering&&index->value==member->entryIndex&&source==member->entryMap&&
            maps_.Valid(member->entryMap)&&!maps_.IsDraining(member->entryMap);
    }
private:
    ecs::map::MapHandle Placement(entt::entity actor)const {
        const auto owner=ecs::map::queries::Owner(maps_,actors_,actor);
        const auto sector=maps_.ReadSector(owner);return sector?sector.map:ecs::map::MapHandle{};
    }
    const entt::registry& actors_;const ecs::map::Runtime& maps_;const RunIndex& index_;
    entt::entity owner_;uint64_t incarnation_;ecs::map::MapHandle map_;int32_t mapIndex_;std::vector<Member> members_;
};

// A boss algorithm may retain Run& only while the matching lease is held.
// A leaf that retires its owner/map aborts at this private API boundary, before
// the algorithm can use an invalid actor or publish into a replacement map.
using Interrupted=Callbacks::Interrupted;
class Call final:public Callbacks::Scope {
public:
    using NoThrow=Callbacks::NoThrow;
    using ValidateActor=std::function<bool(entt::entity,bool)>;
    Call(entt::registry& actors,const ecs::map::Runtime& maps,Run& run,ValidateActor actorCheck={})
        :actors_(actors),maps_(maps),owner_(run.owner),map_(run.mapHandle),revision_(run.revision),incarnation_(run.incarnation),
        previous_(current_),actorCheck_(std::move(actorCheck)),ownerAddress_(&run) {ecs::map::queries::RequireMutable();++run.calls;current_=this;}
    ~Call(){current_=previous_;if(actors_.valid(owner_))if(auto* run=actors_.try_get<Run>(owner_);run&&run->incarnation==incarnation_&&run->calls)--run->calls;}
    bool Current()const override {
        const auto* run=actors_.valid(owner_)?actors_.try_get<Run>(owner_):nullptr;
        return run&&run->incarnation==incarnation_&&!run->closing&&run->owner==owner_&&run->mapHandle==map_&&run->revision==revision_&&MapCurrent(maps_,*run);
    }
    const void* OwnerKey()const override{return ownerAddress_;}
    bool OwnerAlive()const override {
        const auto* run=actors_.valid(owner_)?actors_.try_get<Run>(owner_):nullptr;
        return run&&run->owner==owner_&&run->incarnation==incarnation_;
    }
    bool ActorCurrent(uint64_t raw)const override {
        const auto actor=static_cast<entt::entity>(raw);return actors_.valid(actor)&&(!actorCheck_||actorCheck_(actor,false));
    }
    bool CleanupCurrent(uint64_t raw)const override {
        const auto actor=static_cast<entt::entity>(raw);return actors_.valid(actor)&&(!actorCheck_||actorCheck_(actor,true));
    }
    static void Advance(Run& run){++run.revision;for(auto* call=current_;call;call=call->previous_)if(call->owner_==run.owner&&call->incarnation_==run.incarnation)call->revision_=run.revision;}
    template<class F>static auto Invoke(F&& fn)->std::invoke_result_t<F>{return Callbacks::Invoke(std::forward<F>(fn));}
    template<class F>static auto InvokeActor(entt::entity actor,F&& fn,bool after=true)->std::invoke_result_t<F>{return Callbacks::InvokeActor(actor,std::forward<F>(fn),after);}
    template<class F>static auto CleanupActor(entt::entity actor,F&& fn)->std::invoke_result_t<F>{return Callbacks::CleanupActor(actor,std::forward<F>(fn));}
    static bool Cleaning(){return Callbacks::Cleaning();}
    static void Check(){Callbacks::Check();}
private:
    entt::registry& actors_;const ecs::map::Runtime& maps_;entt::entity owner_;ecs::map::MapHandle map_;
    uint64_t revision_,incarnation_;Call* previous_{};ValidateActor actorCheck_;const void* ownerAddress_{};
    inline static thread_local Call* current_{};
};
inline void ResetSource(std::shared_ptr<SourceRuntime>& source,const void* owner) noexcept {
    Call::NoThrow safe;auto previous=std::exchange(source,{});if(previous)previous->Retire(owner);previous.reset();
}
class SourceHold {
public:
    explicit SourceHold(std::shared_ptr<SourceRuntime> source):source_(std::move(source)){}
    ~SourceHold(){Call::NoThrow safe;source_.reset();}
    SourceRuntime* operator->()const{return source_.get();}
    explicit operator bool()const{return bool(source_);}
private:std::shared_ptr<SourceRuntime> source_;
};
}
