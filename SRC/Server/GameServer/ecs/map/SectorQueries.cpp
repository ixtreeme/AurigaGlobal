#include "SectorQueries.hpp"
#include "../ai/AIRuntimeHooks.hpp"
#include "../components/spatial_components.hpp"
#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace ecs::map::queries {
SectorHandle Owner(const Runtime& runtime, const entt::registry& actors, entt::entity entity) {
    runtime.RequireOwner();
    const auto* placement = actors.valid(entity) ? actors.try_get<ecs::SectorPlacement>(entity) : nullptr;
    const auto sector = placement ? placement->owner : SectorHandle{};
    // ReadMembers enforces the owner thread even for missing/stale actors.
    const auto* members = runtime.ReadMembers(sector);
    return members && members->values.contains(entity) ? sector : SectorHandle{};
}
namespace {
thread_local unsigned readers{};
template<class F> void SectorsAround(const Runtime& runtime, SectorHandle origin, int rings, F&& visit) {
    const auto first = runtime.ReadSector(origin);
    if (!first || rings < 0) return;
    visit(origin, first);
    if (rings == 0) return;
    if (rings == 1) {
        // The nine-sector hot path needs no frontier or hash-set allocation.
        const auto& neighbors = first.neighborhood->values;
        for (auto it = neighbors.begin(); it != neighbors.end(); ++it) {
            const auto handle = it->sector;
            if (!handle || handle == origin || std::find_if(neighbors.begin(), it,
                    [handle](const auto& n) { return n.sector == handle; }) != it) continue;
            const auto next = runtime.ReadSector(handle);
            if (next && next.map == first.map) visit(handle, next);
        }
        return;
    }
    std::unordered_set<entt::entity> seen{origin.entity};
    std::vector<SectorHandle> frontier{origin}, next;
    for (int ring = 1; ring <= rings && !frontier.empty(); ++ring) {
        next.clear();
        for (const auto handle : frontier) {
            const auto state = runtime.ReadSector(handle);
            if (!state) continue;
            for (const auto& neighbor : state.neighborhood->values) {
                const auto adjacent = runtime.ReadSector(neighbor.sector);
                if (!adjacent || adjacent.map != first.map || !seen.insert(neighbor.sector.entity).second) continue;
                next.push_back(neighbor.sector); visit(neighbor.sector, adjacent);
            }
        }
        frontier.swap(next);
    }
}
void AppendRead(Members& out, const entt::registry& actors, SectorHandle sector, const SectorMembers& members) {
    for (const auto& [entity, pc] : members.values)
        if (actors.valid(entity)) out.values.push_back({entity, sector.entity, sector.world});
}
}
ReadScope::ReadScope() { ++readers; }
ReadScope::~ReadScope() { --readers; }
void RequireMutable() {
    if (readers) throw std::logic_error("sector mutation during read-only ECS query");
}
detail::Cursor::Cursor(const Runtime& runtime, const entt::registry& actors) : runtime_(runtime), actors_(actors) {
    runtime_.ReadMembers({}); // Owner check even for an empty/cached snapshot.
    placements_ = actors_.storage<ecs::SectorPlacement>();
}
bool detail::Cursor::Current(const Member& member) {
    const auto* placements = static_cast<const entt::storage<ecs::SectorPlacement>*>(placements_);
    if (!actors_.valid(member.entity) || !placements || !placements->contains(member.entity) ||
        placements->get(member.entity).owner != member.Owner()) return false;
    // Every sector membership/lifetime mutation advances this owner-thread epoch.
    // Re-resolve before touching a borrowed component after any callback mutation.
    if (sector_ != member.Owner() || epoch_ != ai_runtime::spatialEpoch) {
        sector_ = member.Owner(); epoch_ = ai_runtime::spatialEpoch;
        members_ = runtime_.ReadMembers(sector_);
    }
    return members_ && members_->values.contains(member.entity);
}
void Append(Members& out, const Runtime& runtime, const entt::registry& actors, SectorHandle sector) {
    const auto* members = runtime.ReadMembers(sector);
    if (members) AppendRead(out, actors, sector, *members);
}
Members Around(const Runtime& runtime, const entt::registry& actors, SectorHandle origin, int rings) {
    Members result;
    size_t count = 0;
    SectorsAround(runtime, origin, rings, [&](SectorHandle, SectorRead state) { count += state.members->values.size(); });
    result.values.reserve(count);
    SectorsAround(runtime, origin, rings, [&](SectorHandle handle, SectorRead state) { AppendRead(result, actors, handle, *state.members); });
    return result;
}
Members InMap(const Runtime& runtime, const entt::registry& actors, MapHandle map) {
    Members result;
    for (const auto handle : runtime.Capture(map).sectors) Append(result, runtime, actors, handle);
    return result;
}
bool Contains(const Runtime& runtime, const entt::registry& actors, SectorHandle sector, entt::entity entity) {
    detail::Cursor cursor(runtime, actors); return cursor.Current({entity, sector.entity, sector.world});
}
void VisitAround(const Runtime& runtime, const entt::registry& actors, SectorHandle origin,
    void (*visit)(void*, entt::entity), void* context) {
    if (!visit) { runtime.ReadMembers({}); return; }
    ReadScope reading;
    SectorsAround(runtime, origin, 1, [&](SectorHandle, SectorRead state) {
        for (const auto& [entity, pc] : state.members->values)
            if (actors.valid(entity)) visit(context, entity);
    });
}
}
