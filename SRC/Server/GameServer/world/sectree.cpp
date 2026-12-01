#include "stdafx.h"
#include "../ecs/ai/AIRuntimeHooks.hpp"
#include <Core/Logging.hpp>
#include <algorithm>
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "sectree_manager.h"
#include "char_manager.h"
#include "../ecs/SpatialHelpers.hpp"
#include "../ecs/services/SpatialService.hpp"
#include "../ecs/components/identity_components.hpp"
#include "../ecs/components/transform_components.hpp"
#include "../ecs/components/visibility_components.hpp"
#include "../ecs/systems/VisibilitySystem.hpp"
#include "desc_manager.h"

namespace {
void Wake(void*, entt::registry& reg, entt::entity entity) {
    // Membership validates actor lifetime, NPC status and CharacterType before
    // invoking the hook. This adapter supplies only the gameplay type policy.
    const auto type = reg.get<ecs::CharacterType>(entity).value;
    if (type != CHAR_TYPE_WARP && type != CHAR_TYPE_GOTO)
        CHARACTER_MANAGER::instance().AddToStateList(entity);
}
ecs::map::MembershipHooks GameplayHooks() {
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
}

bool SectreeMember(entt::entity e, const SECTREE* tree, ecs::map::SectorHandle expected) {
    if (!tree || !g_registry.valid(e)) return false;
    const auto* placement = g_registry.try_get<ecs::SectorPlacement>(e);
    if (!placement || (expected && placement->owner != expected)) return false;
    // Resolve the full generation before touching the captured facade. A prior
    // callback may have deleted the map and reused the same native address.
    auto* current = placement->owner ? SECTREE_MANAGER::instance().MapRuntime().Resolve(placement->owner) :
        SECTREE_MANAGER::instance().Get(placement->mapIndex, int32_t(placement->sectorX), int32_t(placement->sectorY));
    return current == tree && tree->Contains(e);
}

SECTREE::SECTREE() {
    if (auto* manager = SECTREE_MANAGER::instance_ptr()) manager->MembershipOps().Configure(GameplayHooks());
    Initialize();
}
SECTREE::SECTREE(Unbound) : staged_(nullptr), members_(nullptr), neighborhood_(nullptr),
    activation_(nullptr), terrain_(nullptr), lifecycle_(nullptr) {
    if (auto* manager = SECTREE_MANAGER::instance_ptr()) manager->MembershipOps().Configure(GameplayHooks());
}
SECTREE::~SECTREE() { if (staged_) Destroy(); }
void SECTREE::BindRuntime(uint32_t package, ecs::map::SectorHandle owner, ecs::map::SectorAccess state) noexcept {
    assert(state && !owner_);
    m_id.package = package;
    owner_ = owner;
    members_ = state.members; neighborhood_ = state.neighborhood;
    activation_ = state.activation; terrain_ = state.terrain; lifecycle_ = state.lifecycle;
    staged_.reset();
}
void SECTREE::Initialize() {
    assert(!owner_ && "published sector identity cannot be reset");
    m_id.package = 0; terrain_->attributes.reset(); activation_->nearbyPlayers = 0; terrain_->clone = false;
    lifecycle_->destroying = false;
}
bool SECTREE::Contains(entt::entity e) const { return members_->values.contains(e); }
void SECTREE::Collect(FCollectEntity& out) const {
    if (!owner_) return; // Construction sectors have no published actors.
    out.world = &SECTREE_MANAGER::instance().MapRuntime();
    ecs::map::queries::Append(out.members, *out.world, g_registry, owner_);
}
FCollectEntity SECTREE::SnapshotAround(int rings) const {
    FCollectEntity result;
    if (owner_) {
        result.world = &SECTREE_MANAGER::instance().MapRuntime();
        result.members = ecs::map::queries::Around(*result.world, g_registry, owner_, rings);
    }
    return result;
}
void SECTREE::VisitAround(void (*visit)(void*, entt::entity), void* context) const {
    if (owner_)
        ecs::map::queries::VisitAround(SECTREE_MANAGER::instance().MapRuntime(), g_registry, owner_, visit, context);
}
void SECTREE::Destroy() {
    if (owner_) {
        // Drain callbacks may delete the facade. The domain service uses only
        // the captured generation; do not touch this object after the call.
        SECTREE_MANAGER::instance().MembershipOps().Drain(owner_);
        return;
    }
    lifecycle_->destroying = true; terrain_->attributes.reset();
}
SECTREEID SECTREE::GetID() { return m_id; }
bool SECTREE::InsertEntity(entt::entity entity) {
    return owner_ && SECTREE_MANAGER::instance().MembershipOps().Insert(owner_, entity);
}
void SECTREE::RemoveEntity(entt::entity entity) {
    if (owner_) SECTREE_MANAGER::instance().MembershipOps().Remove(owner_, entity);
}

void SECTREE::BindTerrain(std::span<const uint32_t> cells) {
    if (owner_) SECTREE_MANAGER::instance().TerrainOps().Bind(owner_, cells);
    else ecs::map::Terrain::Bind(*terrain_, cells);
}
const ecs::map::TerrainPage* SECTREE::GetAttributePtr() const {
    return terrain_->attributes.get();
}
void SECTREE::CloneAttribute(LPSECTREE tree) {
    const auto* source = tree->owner_ ? SECTREE_MANAGER::instance().MapRuntime().ReadTerrain(tree->owner_) : tree->terrain_;
    if (!source) return;
    if (owner_) {
        const auto state = SECTREE_MANAGER::instance().MapRuntime().Access(owner_);
        if (state && !state.lifecycle->closed && !state.lifecycle->destroying) ecs::map::Terrain::Share(*state.terrain, *source);
    } else ecs::map::Terrain::Share(*terrain_, *source);
}
void SECTREE::SetAttribute(uint32_t x, uint32_t y, uint32_t flags) {
    if (!lifecycle_->closed && !lifecycle_->destroying) ecs::map::Terrain::Write(*terrain_, x, y, flags, false);
}
void SECTREE::RemoveAttribute(uint32_t x, uint32_t y, uint32_t flags) {
    if (!lifecycle_->closed && !lifecycle_->destroying) ecs::map::Terrain::Write(*terrain_, x, y, flags, true);
}
uint32_t SECTREE::GetAttribute(int32_t x, int32_t y) {
    // Like Contains/IsDestroying, the owner-only native facade already borrows
    // its in-place ECS row for exactly its own lifetime. No callbacks run in a
    // terrain read, so a second handle lookup cannot add lifetime safety here.
    return ecs::map::Terrain::Get(*terrain_, x, y);
}

bool SECTREE::IsAttr(int32_t x, int32_t y, uint32_t dwFlag)
{
	if (IS_SET(GetAttribute(x, y), dwFlag))
		return true;

	return false;
}

int SECTREE::GetEventAttribute(int32_t x, int32_t y)
{
	return GetAttribute(x, y) >> 8;
}


