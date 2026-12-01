#include "stdafx.h"
#include "../ecs/ai/AIRuntimeHooks.hpp"
#include <Core/Logging.hpp>
#include <algorithm>
#include <array>
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include <Base/attribute.h>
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
std::unordered_set<entt::entity> relocating;
struct Relocation {
    entt::entity entity;
    bool entered;
    explicit Relocation(entt::entity e) : entity(e), entered(relocating.insert(e).second) {}
    ~Relocation() { if (entered) relocating.erase(entity); }
};
template<class T> bool Prepare(entt::entity e) {
    if (!g_registry.valid(e)) return false;
    if (!g_registry.all_of<T>(e)) g_registry.insert<T>(&e, &e + 1);
    return g_registry.valid(e) && g_registry.all_of<T>(e);
}
void Wake(entt::entity e) {
    if (!g_registry.valid(e) || g_registry.all_of<ecs::TagPC>(e)) return;
    const auto* type = g_registry.try_get<ecs::CharacterType>(e);
    if (type && type->value != CHAR_TYPE_WARP && type->value != CHAR_TYPE_GOTO)
        CHARACTER_MANAGER::instance().AddToStateList(e);
}
// Open SECTREE::VisitAround walks. They iterate member maps in place, so
// no membership may change until they return.
int readOnlyWalks = 0;
void AssertNotWalking() {
    assert(readOnlyWalks == 0 && "sector membership changed inside SECTREE::VisitAround");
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
    static bool connected = false;
    if (!connected) {
        g_registry.on_destroy<ecs::SectorPlacement>().connect<&SECTREE::OnPlacementDestroyed>();
        connected = true;
    }
    Initialize();
}
void SECTREE::OnPlacementDestroyed(entt::registry& reg, entt::entity e) {
    // Registry destruction must also retire the native sector index. The
    // component still exists during this signal; do not recursively remove it.
    auto* tree = ecs::SectorOf(reg, e);
    if (!tree) return;
    auto it = tree->members_->values.find(e);
    if (it == tree->members_->values.end()) return;
    AssertNotWalking();
    // Direct component removal must invalidate cached AI neighbourhoods too.
    // RemoveEntity already erased its index entry before publishing this signal.
    ecs::ai_runtime::SpatialChanged();
    const bool pc = it->second;
    tree->members_->values.erase(it);
    ++tree->members_->revision;
    if (pc) tree->DecreasePC();
}
SECTREE::~SECTREE() { Destroy(); }
void SECTREE::PublishState(ecs::map::SectorHandle owner, ecs::map::SectorAccess state) noexcept {
    assert(staged_ && state && !owner_);
    // MSVC's unordered_map move constructor may allocate a sentinel. Swap the
    // containers themselves so publication really remains allocation-free.
    static_assert(noexcept(members_->values.swap(state.members->values)));
    static_assert(noexcept(neighborhood_->values.swap(state.neighborhood->values)));
    members_->values.swap(state.members->values);
    std::swap(members_->revision, state.members->revision);
    neighborhood_->values.swap(state.neighborhood->values);
    std::swap(neighborhood_->revision, state.neighborhood->revision);
    std::swap(activation_->nearbyPlayers, state.activation->nearbyPlayers);
    std::swap(activation_->revision, state.activation->revision);
    terrain_->attributes.swap(state.terrain->attributes);
    std::swap(terrain_->clone, state.terrain->clone);
    std::swap(lifecycle_->destroying, state.lifecycle->destroying);
    std::swap(lifecycle_->closed, state.lifecycle->closed);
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
    for (const auto& [e, pc] : members_->values)
        if (g_registry.valid(e)) out.Add(e, this, owner_);
}
FCollectEntity SECTREE::SnapshotAround(int rings) const {
    FCollectEntity result;
    std::unordered_set<const SECTREE*> visited {this};
    std::vector<const SECTREE*> current {this}, next;
    for (int ring = 0; ring <= rings && !current.empty(); ++ring) {
        next.clear();
        for (const auto* tree : current) {
            tree->Collect(result);
            for (const auto& neighbor : tree->neighborhood_->values)
                if (neighbor.facade && visited.insert(neighbor.facade).second) next.push_back(neighbor.facade);
        }
        current.swap(next);
    }
    return result;
}
void SECTREE::VisitAround(void (*visit)(void*, entt::entity), void* context) const {
    ++readOnlyWalks;
    struct Close { ~Close() { --readOnlyWalks; } } close;
    const auto members = [&](const SECTREE* tree) {
        for (const auto& [e, pc] : tree->members_->values)
            if (g_registry.valid(e)) visit(context, e);
    };
    // SnapshotAround(1) order: this sector, then each distinct neighbour.
    members(this);
    for (auto it = neighborhood_->values.begin(); it != neighborhood_->values.end(); ++it) {
        const SECTREE* neighbor = it->facade;
        if (neighbor && neighbor != this && std::find_if(neighborhood_->values.begin(), it,
                [neighbor](const auto& value) { return value.facade == neighbor; }) == it)
            members(neighbor);
    }
}
void SECTREE::Destroy() {
    if (lifecycle_->destroying) return;
    AssertNotWalking();
    lifecycle_->destroying = true;
    const auto members = members_->values;
    for (const auto& [e, pc] : members) {
        if (!SectreeMember(e, this)) { if (members_->values.erase(e)) ++members_->revision; continue; }
        const auto* kind = g_registry.try_get<ecs::SpatialKindTag>(e);
        const auto type = kind ? kind->kind : ecs::SpatialKind::Character;
        // Detach before callbacks. This region cannot accept new members.
        ecs::SpatialService::RemoveEntity(g_registry, e);
        if (!g_registry.valid(e) || ecs::SectorOf(g_registry, e)) continue;
        if (type == ecs::SpatialKind::Character) {
            if (auto* desc = ecs::PlayerRuntime::GetDesc(e))
                DESC_MANAGER::instance().DestroyDesc(desc);
            else CHARACTER_MANAGER::instance().DestroyCharacter(e);
        }
    }
    if (!members_->values.empty()) { members_->values.clear(); ++members_->revision; }
    // The attribute may still be referenced by a private-map clone; the
    // shared pointer frees it when the last holder releases it.
    terrain_->attributes.reset();
}
SECTREEID SECTREE::GetID() { return m_id; }
void SECTREE::IncreasePC() {
    // Build() normally includes self; standalone sectors must work as well.
    std::unordered_set<SECTREE*> neighbors;
    for (const auto& neighbor : neighborhood_->values) neighbors.insert(neighbor.facade);
    neighbors.insert(this);
    for (auto* tree : neighbors) {
        const bool wake = tree->activation_->nearbyPlayers++ == 0;
        ++tree->activation_->revision;
        if (wake) {
            FCollectEntity list; tree->Collect(list);
            auto activate = [](entt::entity e) { Wake(e); };
            list.ForEach(activate);
        }
    }
}
void SECTREE::DecreasePC() {
    std::unordered_set<SECTREE*> neighbors;
    for (const auto& neighbor : neighborhood_->values) neighbors.insert(neighbor.facade);
    neighbors.insert(this);
    for (auto* tree : neighbors) {
        if (tree->activation_->nearbyPlayers > 0) { --tree->activation_->nearbyPlayers; ++tree->activation_->revision; }
        if (tree->activation_->nearbyPlayers == 0) {
            FCollectEntity list; tree->Collect(list);
            auto stop = [](entt::entity e) {
                if (g_registry.all_of<ecs::CharacterType>(e) && !g_registry.all_of<ecs::TagPC>(e))
                    CHARACTER_MANAGER::instance().RemoveFromStateList(e);
            };
            list.ForEach(stop);
        }
    }
}
bool SECTREE::InsertEntity(entt::entity e) {
    return InsertEntityImpl(e);
}

bool SECTREE::InsertEntityImpl(entt::entity e) {
    if (IsDestroying() || !g_registry.valid(e) || g_registry.all_of<ecs::SpatialRetiring>(e) ||
        ecs::VisibilitySystem::IsRemoving(g_registry, e)) return false;
    Relocation action(e);
    if (!action.entered) return false;
    auto* previous = ecs::SectorOf(g_registry, e);
    if (previous == this && Contains(e)) return false;
    const auto eligible = [&] {
        if (IsDestroying() || !g_registry.valid(e) || g_registry.all_of<ecs::SpatialRetiring>(e)) return false;

        const auto* pos = g_registry.try_get<ecs::Position>(e);
        const auto* map = g_registry.try_get<ecs::MapIndex>(e);
        return pos && map && ecs::SectorAt(map->value, pos->x, pos->y) == this;
    };
    const bool hadPlacement = g_registry.all_of<ecs::SectorPlacement>(e);
    if (!eligible() || !Prepare<ecs::SpatialRevision>(e) || !Prepare<ecs::SpatialEntity>(e) ||
        !Prepare<ecs::ViewActiveTag>(e) || !Prepare<ecs::VisibilityDirty>(e) || !Prepare<ecs::SectorPlacement>(e) ||
        !eligible() || !g_registry.all_of<ecs::SectorPlacement, ecs::SpatialRevision, ecs::SpatialEntity>(e)) {
        // A failed on_construct must not leave a phantom inventory-blocking
        // placement. Never remove an existing or callback-committed placement.
        if (!hadPlacement && g_registry.valid(e) && !ecs::SectorOf(g_registry, e))
            g_registry.remove<ecs::SectorPlacement>(e);
        return false;
    }
    // on_construct can remove a previous placement; it cannot recursively enter
    // another membership operation for the same handle.
    if (previous && !previous->Contains(e)) previous = nullptr;
    const bool pc = g_registry.all_of<ecs::TagPC>(e);
    const auto position = g_registry.get<ecs::Position>(e);
    const auto map = g_registry.get<ecs::MapIndex>(e).value;
    AssertNotWalking();
    ecs::ai_runtime::SpatialChanged();
    const bool inserted = members_->values.emplace(e, pc).second;
    if (!inserted) return false;
    ++members_->revision;
    // Reserve membership storage before the companion's first resource write.
    // No callback or fallible operation follows a successful item companion.
    bool accepted = false;
    struct Reservation {
        SECTREE& tree; entt::entity entity; bool& accepted;
        ~Reservation() { if (!accepted && tree.members_->values.erase(entity)) ++tree.members_->revision; }
    } reservation{*this, e, accepted};

    accepted = true;
    bool previousPC = false;
    if (previous) {
        if (auto it = previous->members_->values.find(e); it != previous->members_->values.end()) {
            previousPC = it->second;
            previous->members_->values.erase(it);
            ++previous->members_->revision;
        }
    }
    g_registry.get<ecs::SectorPlacement>(e) = {map, uint32_t(position.x), uint32_t(position.y), owner_};
    ++g_registry.get<ecs::SpatialRevision>(e).value;
    if (pc) IncreasePC();
    if (previousPC) previous->DecreasePC();
    if (g_registry.valid(e) && Contains(e) && !pc && activation_->nearbyPlayers > 0) Wake(e);
    return true;
}
void SECTREE::RemoveEntity(entt::entity e) {
    const auto owner = owner_;
    Relocation action(e);
    if (!action.entered) return;
    const auto it = members_->values.find(e);
    if (it == members_->values.end()) return;
    AssertNotWalking();
    const bool pc = it->second;
    ecs::ai_runtime::SpatialChanged();
    members_->values.erase(it);
    ++members_->revision;
    if (g_registry.valid(e) && ecs::SectorOf(g_registry, e) == this) {
        if (auto* revision = g_registry.try_get<ecs::SpatialRevision>(e)) ++revision->value;
        g_registry.remove<ecs::SectorPlacement>(e);
    }
    if (pc) {
        // A placement-destroy observer may retire the entire private map. Its
        // sector components and facade are then gone; use the captured value
        // handle before making another call through this facade.
        if (owner && !SECTREE_MANAGER::instance().MapRuntime().Valid(owner)) return;
        DecreasePC();
    }
}

void SECTREE::BindAttribute(CAttribute * pkAttribute)
{
    terrain_->attributes = std::shared_ptr<CAttribute>(pkAttribute, [](CAttribute* attr) { delete attr; });
    terrain_->clone = false;
}

void SECTREE::CloneAttribute(LPSECTREE tree)
{
    // A private-map sector shares the origin sector's attribute. The shared
    // pointer keeps it alive independently of map teardown order.
    terrain_->attributes = tree->terrain_->attributes;
    terrain_->clone = true;
}

namespace
{
void DetachAttributesForWrite(std::shared_ptr<CAttribute>& attributes)
{
    if (attributes.use_count() == 1)
        return;
    constexpr std::uint32_t side = SECTREE_SIZE / CELL_SIZE;
    auto copy = std::make_shared<CAttribute>(side, side);
    std::array<std::uint32_t, side> row;
    for (std::uint32_t y = 0; y < side; ++y)
    {
        attributes->CopyRow(y, row.data());
        for (std::uint32_t x = 0; x < side; ++x)
            if (row[x])
                copy->Set(x, y, row[x]);
    }
    attributes = std::move(copy);
}
}

void SECTREE::SetAttribute(uint32_t x, uint32_t y, uint32_t dwAttr)
{
	assert(terrain_->attributes);
	DetachAttributesForWrite(terrain_->attributes);
	terrain_->attributes->Set(x, y, dwAttr);
}

void SECTREE::RemoveAttribute(uint32_t x, uint32_t y, uint32_t dwAttr)
{
	assert(terrain_->attributes);
	DetachAttributesForWrite(terrain_->attributes);
	terrain_->attributes->Remove(x, y, dwAttr);
}

uint32_t SECTREE::GetAttribute(int32_t x, int32_t y)
{
	assert(terrain_->attributes);
	return terrain_->attributes->Get((x % SECTREE_SIZE) / CELL_SIZE, (y % SECTREE_SIZE) / CELL_SIZE);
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


