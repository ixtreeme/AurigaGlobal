#pragma once
#include "MapRuntime.hpp"

namespace ecs::map {
// Gameplay effects stay on the owner thread. The domain service owns the
// membership/activation commit; adapters provide AI, visibility and disposal.
struct MembershipHooks {
    void* context{};
    bool (*isRemoving)(void*, const entt::registry&, entt::entity){};
    void (*wake)(void*, entt::registry&, entt::entity){};
    void (*stop)(void*, entt::registry&, entt::entity){};
    void (*removeSpatial)(void*, entt::registry&, entt::entity){};
    void (*disposeCharacter)(void*, entt::registry&, entt::entity){};
};
class Membership {
public:
    Membership(Runtime& runtime, entt::registry& actors, MembershipHooks hooks = {});
    Membership(const Membership&) = delete;
    Membership& operator=(const Membership&) = delete;
    void Configure(MembershipHooks hooks);
    SectorHandle At(int32_t mapIndex, int32_t x, int32_t y) const;
    SectorHandle OwnerOf(entt::entity entity) const;
    bool Insert(SectorHandle target, entt::entity entity);
    void Remove(SectorHandle owner, entt::entity entity);
    void Drain(SectorHandle sector);

private:
    class Relocation;
    struct Activation { SectorHandle sector; bool wake; };
    void GuardMutable() const;
    bool Eligible(SectorHandle target, entt::entity entity) const;
    bool Removing(entt::entity entity) const;
    std::vector<SectorHandle> Targets(SectorHandle origin) const;
    void Apply(std::span<const SectorHandle> targets, int delta, std::vector<Activation>& effects);
    void Emit(std::span<const Activation> effects);
    void Unlink(SectorHandle sector, entt::entity entity, bool removePlacement);
    void PlacementDestroyed(entt::registry& registry, entt::entity entity);
    Runtime& runtime_;
    entt::registry& actors_;
    MembershipHooks hooks_;
    std::vector<entt::entity> relocating_;
    entt::scoped_connection placementConnection_;
};
}
