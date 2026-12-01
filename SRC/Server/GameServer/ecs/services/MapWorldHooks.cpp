#include "../../core/stdafx.h"
#include "MapWorldHooks.hpp"
#include "SpatialService.hpp"
#include "../systems/VisibilitySystem.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../components/identity_components.hpp"
#include "char_manager.h"
#include "desc_manager.h"
namespace {
void Wake(void*, entt::registry& reg, entt::entity entity) {
    // Membership validates actor lifetime, NPC status and CharacterType before
    // invoking the hook. This adapter supplies only the gameplay type policy.
    const auto type = reg.get<ecs::CharacterType>(entity).value;
    if (type != CHAR_TYPE_WARP && type != CHAR_TYPE_GOTO)
        CHARACTER_MANAGER::instance().AddToStateList(entity);
}
}
ecs::map::MembershipHooks ecs::MapGameplayHooks() {
    return {nullptr,
        [](void*, const entt::registry& reg, entt::entity entity) { return ecs::VisibilitySystem::IsRemoving(reg, entity); },
        Wake,
        [](void*, entt::registry&, entt::entity entity) { CHARACTER_MANAGER::instance().RemoveFromStateList(entity); },
        [](void*, entt::registry& reg, entt::entity entity) { ecs::SpatialService::RemoveEntity(reg, entity); },
        [](void*, entt::registry&, entt::entity entity) {
            if (auto* desc = ecs::PlayerRuntime::GetDesc(entity)) DESC_MANAGER::instance().DestroyDesc(desc);
            else CHARACTER_MANAGER::instance().DestroyCharacter(entity);
        }};
}
