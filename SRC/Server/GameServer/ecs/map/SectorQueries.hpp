#pragma once
#include "MapRuntime.hpp"
#include <memory>
#include <type_traits>

namespace ecs::map::queries {
// Published query records never retain a native facade/address. Complete actor,
// sector and world generations are sufficient to validate a later callback.
struct Member {
    entt::entity entity{entt::null}, sector{entt::null};
    uint64_t world{};
    SectorHandle Owner() const { return {sector, world}; }
};
namespace detail {
class Cursor {
public:
    Cursor(const Runtime& runtime, const entt::registry& actors);
    bool Current(const Member& member);
private:
    const Runtime& runtime_;
    const entt::registry& actors_;
    const void* placements_{};
    SectorHandle sector_;
    const SectorMembers* members_{};
    uint64_t epoch_{};
};
}
struct Members {
    std::vector<Member> values;
    template<class F> void ForEach(const Runtime& runtime, const entt::registry& actors, F& visit) const {
        detail::Cursor cursor(runtime, actors);
        for (const auto& member : values) if (cursor.Current(member)) visit(member.entity);
    }
};
void Append(Members& out, const Runtime& runtime, const entt::registry& actors, SectorHandle sector);
Members Around(const Runtime& runtime, const entt::registry& actors, SectorHandle origin, int rings = 1);
Members InMap(const Runtime& runtime, const entt::registry& actors, MapHandle map);
bool Contains(const Runtime& runtime, const entt::registry& actors, SectorHandle sector, entt::entity entity);
// Published membership only. Coordinates/facade addresses cannot revive an old
// owner; draining sectors stay queryable until their members are detached.
SectorHandle Owner(const Runtime& runtime, const entt::registry& actors, entt::entity entity);

// Membership and topology must stay fixed during an in-place read walk. The
// same guard is used by published and staging mutation boundaries, in Release too.
class ReadScope {
public:
    ReadScope();
    ~ReadScope();
    ReadScope(const ReadScope&) = delete;
    ReadScope& operator=(const ReadScope&) = delete;
};
void RequireMutable();
void VisitAround(const Runtime& runtime, const entt::registry& actors, SectorHandle origin,
    void (*visit)(void*, entt::entity), void* context);
template<class F> void VisitAround(const Runtime& runtime, const entt::registry& actors, SectorHandle origin, F&& visit) {
    auto* target = std::addressof(visit);
    using Target = std::remove_pointer_t<decltype(target)>;
    VisitAround(runtime, actors, origin, [](void* context, entt::entity entity) {
        (*static_cast<Target*>(context))(entity);
    }, const_cast<void*>(static_cast<const void*>(target)));
}
template<class F> void ForEachAround(const Runtime& runtime, const entt::registry& actors,
    SectorHandle origin, F& visit, int rings = 1) {
    const auto members = Around(runtime, actors, origin, rings);
    members.ForEach(runtime, actors, visit);
}
// Capture the map generation and member set once. Each callback revalidates the
// actor's captured sector generation; relocation/replacement cannot join the walk.
template<class F> void ForEachInMap(const Runtime& runtime, const entt::registry& actors,
    MapHandle map, F& visit) {
    const auto members = InMap(runtime, actors, map);
    members.ForEach(runtime, actors, visit);
}
}
