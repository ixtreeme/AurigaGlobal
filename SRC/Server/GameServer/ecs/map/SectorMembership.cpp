#include "SectorMembership.hpp"
#include "SectorCoordinates.hpp"
#include "SectorQueries.hpp"
#include "../ai/AIRuntimeHooks.hpp"
#include "../components/identity_components.hpp"
#include "../components/transform_components.hpp"
#include "../components/visibility_components.hpp"
#include <algorithm>
#include <cassert>

namespace ecs::map {
namespace {
template<class T> bool Prepare(entt::registry& actors, entt::entity entity) {
    if (!actors.valid(entity)) return false;
    if (!actors.all_of<T>(entity)) actors.insert<T>(&entity, &entity + 1);
    return actors.valid(entity) && actors.all_of<T>(entity);
}
}
class Membership::Relocation {
public:
    Relocation(Membership& service, entt::entity entity) : service_(service), entity_(entity) {
        entered = std::find(service_.relocating_.begin(), service_.relocating_.end(), entity) == service_.relocating_.end();
        if (entered) service_.relocating_.push_back(entity);
    }
    ~Relocation() {
        if (entered) { assert(service_.relocating_.back() == entity_); service_.relocating_.pop_back(); }
    }
    bool entered{};
private:
    Membership& service_;
    entt::entity entity_;
};
Membership::Membership(Runtime& runtime, entt::registry& actors, MembershipHooks hooks)
    : runtime_(runtime), actors_(actors), hooks_(hooks) {
    GuardMutable(); relocating_.reserve(8);
    placementConnection_ = actors_.on_destroy<ecs::SectorPlacement>().connect<&Membership::PlacementDestroyed>(*this);
}
void Membership::GuardMutable() const { queries::RequireMutable(); runtime_.ReadMembers({}); }
void Membership::Configure(MembershipHooks hooks) { GuardMutable(); hooks_ = hooks; }
SectorHandle Membership::At(int32_t mapIndex, int32_t x, int32_t y) const {
    return runtime_.Locate(mapIndex, SectorPackageAt(x, y));
}
SectorHandle Membership::OwnerOf(entt::entity entity) const {
    runtime_.ReadMembers({});
    const auto* placement = actors_.valid(entity) ? actors_.try_get<ecs::SectorPlacement>(entity) : nullptr;
    return placement && runtime_.ReadMembers(placement->owner) ? placement->owner : SectorHandle{};
}
bool Membership::Removing(entt::entity entity) const {
    return hooks_.isRemoving && hooks_.isRemoving(hooks_.context, actors_, entity);
}
bool Membership::Eligible(SectorHandle target, entt::entity entity) const {
    const auto state = runtime_.Access(target);
    if (!state || state.lifecycle->closed || state.lifecycle->destroying || !actors_.valid(entity) ||
        actors_.all_of<ecs::SpatialRetiring>(entity) || Removing(entity)) return false;
    const auto* position = actors_.try_get<ecs::Position>(entity);
    const auto* map = actors_.try_get<ecs::MapIndex>(entity);
    return position && map && At(map->value, position->x, position->y) == target;
}
std::vector<SectorHandle> Membership::Targets(SectorHandle origin) const {
    std::vector<SectorHandle> result;
    const auto state = runtime_.ReadSector(origin);
    if (!state) return result;
    result.reserve(state.neighborhood->values.size() + 1);
    const auto add = [&](SectorHandle handle) {
        const auto adjacent = runtime_.ReadSector(handle);
        if (adjacent && adjacent.map == state.map && std::find(result.begin(), result.end(), handle) == result.end())
            result.push_back(handle);
    };
    if (!state.neighborhood->activationOrder.empty()) {
        for (auto index : state.neighborhood->activationOrder)
            if (index < state.neighborhood->values.size()) add(state.neighborhood->values[index].sector);
    } else for (const auto& neighbor : state.neighborhood->values) add(neighbor.sector);
    add(origin);
    return result;
}
void Membership::Apply(std::span<const SectorHandle> targets, int delta, std::vector<Activation>& effects) {
    for (const auto target : targets) {
        const auto state = runtime_.Access(target);
        if (!state) continue;
        auto& activation = *state.activation;
        if (delta > 0) {
            const bool wake = activation.nearbyPlayers++ == 0; ++activation.revision;
            if (wake) effects.push_back({target, true});
        } else {
            if (activation.nearbyPlayers > 0) { --activation.nearbyPlayers; ++activation.revision; }
            if (activation.nearbyPlayers == 0) effects.push_back({target, false});
        }
    }
}
void Membership::Emit(std::span<const Activation> effects) {
    // Actors spawned by an earlier activation callback wake through their own
    // insertion, rather than being added again to a later pending sector walk.
    std::vector<queries::Members> snapshots; snapshots.reserve(effects.size());
    for (const auto& effect : effects)
        queries::Append(snapshots.emplace_back(), runtime_, actors_, effect.sector);
    for (size_t i = 0; i < effects.size(); ++i) {
        const auto& effect = effects[i];
        const SectorActivation* activation = nullptr;
        uint64_t epoch = ~uint64_t{};
        auto visit = [&](entt::entity entity) {
            if (epoch != ai_runtime::spatialEpoch) {
                const auto state = runtime_.Access(effect.sector);
                activation = state ? state.activation : nullptr; epoch = ai_runtime::spatialEpoch;
            }
            if (!activation || (activation->nearbyPlayers > 0) != effect.wake ||
                actors_.all_of<ecs::TagPC>(entity) || !actors_.all_of<ecs::CharacterType>(entity)) return;
            auto hook = effect.wake ? hooks_.wake : hooks_.stop;
            if (hook) hook(hooks_.context, actors_, entity);
        };
        snapshots[i].ForEach(runtime_, actors_, visit);
    }
}
bool Membership::Insert(SectorHandle target, entt::entity entity) {
    GuardMutable();
    if (!Eligible(target, entity)) return false;
    Relocation action(*this, entity); if (!action.entered) return false;
    auto previous = OwnerOf(entity);
    if (previous == target && queries::Contains(runtime_, actors_, target, entity)) return false;
    bool preparedPlacement = false;
    const auto preparePlacement = [&] {
        if (!actors_.valid(entity)) return false;
        preparedPlacement = !actors_.all_of<ecs::SectorPlacement>(entity);
        return Prepare<ecs::SectorPlacement>(actors_, entity);
    };
    const bool ready = actors_.all_of<ecs::SectorPlacement, ecs::SpatialRevision, ecs::SpatialEntity, ecs::ViewActiveTag, ecs::VisibilityDirty>(entity);
    if (!ready && (!Prepare<ecs::SpatialRevision>(actors_, entity) || !Prepare<ecs::SpatialEntity>(actors_, entity) ||
        !Prepare<ecs::ViewActiveTag>(actors_, entity) || !Prepare<ecs::VisibilityDirty>(actors_, entity) ||
        !preparePlacement() || !Eligible(target, entity) ||
        !actors_.all_of<ecs::SectorPlacement, ecs::SpatialRevision, ecs::SpatialEntity>(entity))) {
        if (preparedPlacement && actors_.valid(entity) && !OwnerOf(entity)) actors_.remove<ecs::SectorPlacement>(entity);
        return false;
    }
    const bool pc = actors_.all_of<ecs::TagPC>(entity);
    bool previousPC = false;
    if (previous) {
        if (const auto* members = runtime_.ReadMembers(previous)) {
            const auto found = members->values.find(entity);
            if (found == members->values.end()) previous = {};
            else previousPC = found->second;
        } else previous = {};
    }
    const auto entering = pc ? Targets(target) : std::vector<SectorHandle>{};
    const auto leaving = previousPC ? Targets(previous) : std::vector<SectorHandle>{};
    std::vector<Activation> effects; effects.reserve(entering.size() + leaving.size());
    const auto position = actors_.get<ecs::Position>(entity);
    const auto map = actors_.get<ecs::MapIndex>(entity).value;
    auto state = runtime_.Access(target);
    ai_runtime::SpatialChanged();
    if (!state.members->values.emplace(entity, pc).second) return false;
    ++state.members->revision;
    if (previous) {
        auto old = runtime_.Access(previous);
        if (old && old.members->values.erase(entity)) ++old.members->revision;
    }
    actors_.get<ecs::SectorPlacement>(entity) = {map, uint32_t(position.x), uint32_t(position.y), target};
    ++actors_.get<ecs::SpatialRevision>(entity).value;
    // Complete all counter writes before any user/AI callback can retire a map
    // or remove the entering player. Emission retains bootstrap order.
    Apply(entering, 1, effects); Apply(leaving, -1, effects); Emit(effects);
    if (!pc && (effects.empty() || queries::Contains(runtime_, actors_, target, entity))) {
        // With no activation effects, no callback ran after the commit and the
        // target borrow is still valid. Re-resolve after callback-bearing paths.
        if (!effects.empty()) state = runtime_.Access(target);
        if (state && state.activation->nearbyPlayers > 0 && hooks_.wake &&
            (effects.empty() || !actors_.all_of<ecs::TagPC>(entity)) && actors_.all_of<ecs::CharacterType>(entity))
            hooks_.wake(hooks_.context, actors_, entity);
    }
    return true; // Membership was committed, even if a callback subsequently retired it.
}
void Membership::Unlink(SectorHandle sector, entt::entity entity, bool removePlacement) {
    auto state = runtime_.Access(sector); if (!state) return;
    const auto found = state.members->values.find(entity); if (found == state.members->values.end()) return;
    const bool pc = found->second;
    const auto leaving = pc ? Targets(sector) : std::vector<SectorHandle>{};
    std::vector<Activation> effects; effects.reserve(leaving.size());
    ai_runtime::SpatialChanged(); state.members->values.erase(found); ++state.members->revision;
    if (removePlacement && actors_.valid(entity) && OwnerOf(entity) == sector) {
        if (auto* version = actors_.try_get<ecs::SpatialRevision>(entity)) ++version->value;
        actors_.remove<ecs::SectorPlacement>(entity);
    }
    Apply(leaving, -1, effects); Emit(effects);
}
void Membership::Remove(SectorHandle owner, entt::entity entity) {
    GuardMutable(); Relocation action(*this, entity);
    if (action.entered) Unlink(owner, entity, true);
}
void Membership::PlacementDestroyed(entt::registry&, entt::entity entity) {
    const auto* placement = actors_.try_get<ecs::SectorPlacement>(entity);
    const auto* members = placement ? runtime_.ReadMembers(placement->owner) : nullptr;
    if (!members || !members->values.contains(entity)) return;
    GuardMutable();
    Relocation action(*this, entity);
    // The component still exists during this signal. The normal Remove path
    // erased its index already; direct registry destruction must erase it here.
    if (placement) Unlink(placement->owner, entity, false);
}
void Membership::Drain(SectorHandle sector) {
    GuardMutable();
    auto state = runtime_.Access(sector); if (!state || state.lifecycle->destroying) return;
    const auto members = state.members->values;
    state.lifecycle->destroying = true;
    for (const auto& [entity, pc] : members) {
        if (!runtime_.ReadMembers(sector)) return;
        if (!queries::Contains(runtime_, actors_, sector, entity)) {
            state = runtime_.Access(sector);
            if (state.members->values.erase(entity)) ++state.members->revision;
            continue;
        }
        const auto* kind = actors_.try_get<ecs::SpatialKindTag>(entity);
        const auto type = kind ? kind->kind : ecs::SpatialKind::Character;
        // A draining map must detach even an actor whose insertion is still
        // emitting activation callbacks; normal same-actor reentry stays blocked.
        { Relocation action(*this, entity); Unlink(sector, entity, true); }
        if (actors_.valid(entity) && hooks_.removeSpatial) hooks_.removeSpatial(hooks_.context, actors_, entity);
        if (actors_.valid(entity) && !OwnerOf(entity) && type == ecs::SpatialKind::Character) {
            if (hooks_.disposeCharacter) hooks_.disposeCharacter(hooks_.context, actors_, entity);
            else actors_.destroy(entity);
        }
    }
    state = runtime_.Access(sector);
    if (!state) return;
    if (!state.members->values.empty()) { state.members->values.clear(); ++state.members->revision; }
    state.terrain->attributes.reset();
}
}
