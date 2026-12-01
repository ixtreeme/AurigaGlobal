#include "../../core/stdafx.h"
#include "AISearchSnapshot.hpp"
#include "AIRuntimeHooks.hpp"

#include "../AIHelpers.hpp"
#include "../SpatialHelpers.hpp"
#include "../Registry.hpp"
#include "../components/ai_components.hpp"
#include "../components/identity_components.hpp"
#include "../components/status_components.hpp"
#include "../components/vital_components.hpp"
#include "../components/combat_components.hpp"
#include "../components/transform_components.hpp"
#include "../components/character_runtime_components.hpp"
#include "../EntityInvariants.hpp"
#include "../systems/AffectSystem.hpp"
#include "../systems/CombatSystem.hpp"
#include "../systems/PointSystem.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../../combat/affect.h"
#include "../../world/sectree_manager.h"
#include "lzo_manager.h"
#include "../../core/config.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <unordered_map>
#include <stdexcept>

namespace ecs::ai_search::live {
namespace ai=ecs::ai_search;

struct FastInputs {
    struct Ref {
        const ecs::SpatialKindTag* kind;
        const ecs::CharacterType* type;
        const ecs::Position* position;
        const ecs::LevelComponent* level;
        const ecs::EmpireComponent* empire;
        const ecs::SpatialRevision* revision;
        const ecs::AffectList* affects;
        const ecs::StatusFlags* status;
        const ecs::CharacterRuntimeFlagsComponent* runtime;
        const ecs::ImmunityFlags* immunity;
        bool monster,dead,hasType;
    };
    bool changed=false;
    std::vector<Ref> refs;
    std::vector<entt::scoped_connection> connections;
    struct Count { size_t (*read)();size_t size; };
    std::vector<Count> counts;
    void Changed(entt::registry&,entt::entity) { changed=true; }
    template<class T> void Watch() {
        connections.emplace_back(g_registry.on_construct<T>().connect<&FastInputs::Changed>(*this));
        connections.emplace_back(g_registry.on_destroy<T>().connect<&FastInputs::Changed>(*this));
        counts.push_back({+[]()->size_t{return g_registry.storage<T>().size();},g_registry.storage<T>().size()});
    }
    explicit FastInputs(const ai::Snapshot& snapshot) {
        // EnTT's paged component addresses stay stable until a structural
        // change. Watch those changes before lending any pointers. Pool-size
        // checks also reject a reentrant use during a construction observer.
        Watch<ecs::SpatialKindTag>();Watch<ecs::CharacterType>();Watch<ecs::Position>();
        Watch<ecs::LevelComponent>();Watch<ecs::EmpireComponent>();Watch<ecs::SpatialRevision>();
        Watch<ecs::AffectList>();Watch<ecs::StatusFlags>();Watch<ecs::CharacterRuntimeFlagsComponent>();
        Watch<ecs::ImmunityFlags>();Watch<ecs::TagPC>();Watch<ecs::TagNPC>();
        Watch<ecs::TagMonster>();Watch<ecs::TagStone>();Watch<ecs::DeadTag>();
        refs.reserve(snapshot.actors.size());
        for(const auto& actor:snapshot.actors) {
            const auto e=actor.entity;
            refs.push_back({g_registry.try_get<ecs::SpatialKindTag>(e),g_registry.try_get<ecs::CharacterType>(e),
                g_registry.try_get<ecs::Position>(e),g_registry.try_get<ecs::LevelComponent>(e),g_registry.try_get<ecs::EmpireComponent>(e),
                g_registry.try_get<ecs::SpatialRevision>(e),g_registry.try_get<ecs::AffectList>(e),g_registry.try_get<ecs::StatusFlags>(e),
                g_registry.try_get<ecs::CharacterRuntimeFlagsComponent>(e),g_registry.try_get<ecs::ImmunityFlags>(e),
                g_registry.all_of<ecs::TagMonster>(e),g_registry.all_of<ecs::DeadTag>(e),ecs::Invariants::HasAnyTypeTag(g_registry,e)});
        }
    }
    bool Stable() const {
        if(changed)return false;
        for(const auto& count:counts)if(count.read()!=count.size)return false;
        return true;
    }
    ai::Actor Read(size_t index,entt::entity e) const {
        const auto& ref=refs[index];ai::Actor out;out.entity=e;
        if(!ref.kind || ref.kind->kind!=ecs::SpatialKind::Character)return out;
        out.flags=ai::Character;
        if(ref.position){out.x=ref.position->x;out.y=ref.position->y;}
        if(ref.level)out.level=ref.level->value;
        if(ref.empire)out.empire=ref.empire->value;
        if(ref.revision)out.spatialRevision=ref.revision->value;
        if(ref.type && ref.type->value!=CHAR_TYPE_PC)out.flags|=ai::Npc;
        if(ref.monster)out.flags|=ai::Monster;
        const auto flags=ref.hasType && ref.affects ? ref.affects->flags : TAffectFlag{};
        if(ref.type && ref.type->value==CHAR_TYPE_BUILDING &&
            (flags.IsSet(AFF_BUILDING_CONSTRUCTION_SMALL) || flags.IsSet(AFF_BUILDING_CONSTRUCTION_LARGE) || flags.IsSet(AFF_BUILDING_UPGRADE)))out.flags|=ai::Construction;
        if(ref.dead || (ref.status && ref.status->isDead) || (ref.runtime && ref.runtime->position==POS_DEAD))out.flags|=ai::Dead;
        if(flags.IsSet(AFF_EUNHYUNG) || flags.IsSet(AFF_INVISIBILITY) || flags.IsSet(AFF_REVIVE_INVISIBLE))out.flags|=ai::Hidden;
        if(flags.IsSet(AFF_TERROR)) {
            out.flags|=ai::Terror;
            if(ref.immunity && (ref.immunity->flags&IMMUNE_TERROR))out.flags|=ai::TerrorImmune;
            if(test_server)out.flags|=ai::SerialOnly;
#ifdef ENABLE_IMMUNE_PERC
            if(out.flags&ai::TerrorImmune)out.flags|=ai::SerialOnly;
#endif
        }
        return out;
    }
};
ai::Actor ReadActor(entt::entity e)
{
    ai::Actor out;out.entity=e;
    if(!g_registry.valid(e))return out;
    const auto* kind=g_registry.try_get<ecs::SpatialKindTag>(e);
    if(!kind || kind->kind!=ecs::SpatialKind::Character)return out;
    out.flags=ai::Character;out.x=ecs::PlayerRuntime::GetX(e);out.y=ecs::PlayerRuntime::GetY(e);
    out.level=ecs::PointSystem::GetLevel(e);out.empire=ecs::PlayerRuntime::GetEmpire(e);
    if(const auto* revision=g_registry.try_get<ecs::SpatialRevision>(e))out.spatialRevision=revision->value;
    if(ecs::PlayerRuntime::IsNPC(e))out.flags|=ai::Npc;
    if(ecs::PlayerRuntime::IsMonster(e))out.flags|=ai::Monster;
    const auto affect=AffectSystem::GetFlags(e);
    if(ecs::PlayerRuntime::IsBuilding(e) && (affect.IsSet(AFF_BUILDING_CONSTRUCTION_SMALL) || affect.IsSet(AFF_BUILDING_CONSTRUCTION_LARGE) || affect.IsSet(AFF_BUILDING_UPGRADE)))out.flags|=ai::Construction;
    if(CombatSystem::IsDead(e))out.flags|=ai::Dead;
    if(affect.IsSet(AFF_EUNHYUNG) || affect.IsSet(AFF_INVISIBILITY) || affect.IsSet(AFF_REVIVE_INVISIBLE))out.flags|=ai::Hidden;
    if(affect.IsSet(AFF_TERROR)) {
        out.flags|=ai::Terror;
        if(const auto* immunity=g_registry.try_get<ecs::ImmunityFlags>(e);immunity && (immunity->flags&IMMUNE_TERROR))out.flags|=ai::TerrorImmune;
        // IsImmune may roll RNG and/or emit debug chat. Those calls must stay
        // in original query order on the owner; never cache the random answer.
        if(test_server)out.flags|=ai::SerialOnly;
#ifdef ENABLE_IMMUNE_PERC
        if(out.flags&ai::TerrorImmune)out.flags|=ai::SerialOnly;
#endif
    }
    return out;
}
ai::Query ReadQuery(entt::entity self,int distance,uint32_t group)
{
    ai::Query q;q.self=self;q.maxDistance=distance;q.neighborhood=group;
    if(!g_registry.valid(self))return q;
    q.x=ecs::PlayerRuntime::GetX(self);q.y=ecs::PlayerRuntime::GetY(self);q.level=ecs::PointSystem::GetLevel(self);
    q.preferConstruction=ecs::PlayerRuntime::GetHP(self)>int64_t(ecs::PointSystem::GetMaxHP(self))/2;
    if(const auto* flags=g_registry.try_get<ecs::AIFlags>(self)) {
        q.attackMonsters=flags->isAttackMob && !flags->isAggressive;
        if(flags->isNoAttackShinsu)q.excludedEmpires|=1u<<1;
        if(flags->isNoAttackChunjo)q.excludedEmpires|=1u<<2;
        if(flags->isNoAttackJinno)q.excludedEmpires|=1u<<3;
    }
    if(const auto* revision=g_registry.try_get<ecs::SpatialRevision>(self))q.spatialRevision=revision->value;
    return q;
}
Captured Capture(std::span<const Request> requests)
{
    Captured out;
    out.values.actors.reserve(g_registry.storage<ecs::Position>().size());out.values.queries.reserve(requests.size());
    std::unordered_map<entt::entity,uint32_t> actors, groups;
    auto& runtime = SECTREE_MANAGER::instance().MapRuntime();
    for(const auto& request:requests) {
        const auto self=request.self;const int radius=request.radius;
        uint32_t group=UINT32_MAX;
        const auto* placement = g_registry.valid(self) && radius >= 0 ? g_registry.try_get<ecs::SectorPlacement>(self) : nullptr;
        const auto sector = placement ? placement->owner : ecs::map::SectorHandle{};
        if (sector && runtime.ReadMembers(sector)) {
            const auto candidate = static_cast<uint32_t>(out.values.neighborhoods.size());
            const auto [entry,fresh] = groups.emplace(sector.entity,candidate); group=entry->second;
            if(fresh) {
                out.identities.push_back({ecs::PlayerRuntime::GetMapIndex(self),ecs::PlayerRuntime::GetX(self),ecs::PlayerRuntime::GetY(self),sector});
                auto& neighborhood=out.values.neighborhoods.emplace_back();
                auto read = [&](entt::entity member) {
                    auto [actor,newActor]=actors.emplace(member,static_cast<uint32_t>(out.values.actors.size()));
                    if(newActor)out.values.actors.push_back(ReadActor(member));
                    neighborhood.members.push_back(actor->second);
                    neighborhood.serialOnly|=(out.values.actors[actor->second].flags&ai::SerialOnly)!=0;
                };
                ecs::map::queries::VisitAround(runtime,g_registry,sector,read);
            }
        }
        auto q=ReadQuery(self,radius,group);q.serialOnly=group<out.values.neighborhoods.size() && out.values.neighborhoods[group].serialOnly;
        out.values.queries.push_back(q);
    }
    out.spatialEpoch=ecs::ai_runtime::spatialEpoch;
    out.fast=std::make_shared<FastInputs>(out.values);
    return out;
}
bool Current(const Captured& snapshot)
{
    if(std::this_thread::get_id()!=snapshot.owner)throw std::logic_error("AI snapshot validation outside owner thread");
    if(snapshot.spatialEpoch!=ecs::ai_runtime::spatialEpoch)return false;
    // Validate the complete candidate set, not just the selected target. A
    // newly spawned/moved/changed candidate could otherwise be silently missed.
    for(const auto& actor:snapshot.values.actors)if(ReadActor(actor.entity)!=actor)return false;
    for(size_t i=0;i<snapshot.identities.size();++i) {
        const auto& id=snapshot.identities[i];size_t index=0;
        bool same = true;
        auto compare = [&](entt::entity entity) {
            const auto& expected = snapshot.values.neighborhoods[i].members;
            if (index >= expected.size() || entity != snapshot.values.actors[expected[index]].entity) same = false;
            ++index;
        };
        auto& runtime = SECTREE_MANAGER::instance().MapRuntime();
        {
            SECTREEID coordinate{};
            coordinate.coord.x = id.x / SECTREE_SIZE; coordinate.coord.y = id.y / SECTREE_SIZE;
            if (runtime.Sector(runtime.Find(id.map), coordinate.package) != id.sector) return false;
            if (!runtime.ReadMembers(id.sector)) return false;
            const auto members = ecs::map::queries::Around(runtime,g_registry,id.sector);
            members.ForEach(runtime,g_registry,compare);
        }
        if (!same) return false;
        if(index!=snapshot.values.neighborhoods[i].members.size())return false;
    }
    for(const auto& q:snapshot.values.queries) {
        auto current=ReadQuery(q.self,q.maxDistance,q.neighborhood);current.serialOnly=q.serialOnly;
        if(current!=q)return false;
    }
    return true;
}

bool CurrentQuery(const Captured& snapshot,size_t index)
{
    if(std::this_thread::get_id()!=snapshot.owner)throw std::logic_error("AI query validation outside owner thread");
    if(snapshot.spatialEpoch!=ecs::ai_runtime::spatialEpoch || index>=snapshot.values.queries.size())return false;
    const auto& q=snapshot.values.queries[index];
    if(q.serialOnly || !g_registry.valid(q.self) || !snapshot.fast || !snapshot.fast->Stable())return false;
    auto current=ReadQuery(q.self,q.maxDistance,q.neighborhood);current.serialOnly=q.serialOnly;
    if(current!=q)return false;
    if(q.neighborhood>=snapshot.values.neighborhoods.size())return true;
    for(auto at:snapshot.values.neighborhoods[q.neighborhood].members) {
        const auto& before=snapshot.values.actors[at];
        if(before.entity==q.self)continue;

        // Both searches exit before distance/affect/death checks for these
        // ordinary NPCs. Construction sites are recorded before that exit.
        if(!q.attackMonsters && (before.flags&ai::Npc) && !(before.flags&ai::Construction)) {
            const auto* kind=snapshot.fast->refs[at].kind;
            const auto* type=snapshot.fast->refs[at].type;
            if(kind && kind->kind==ecs::SpatialKind::Character && type &&
                type->value!=CHAR_TYPE_PC && type->value!=CHAR_TYPE_BUILDING)continue;
        }
        if(snapshot.fast->Read(at,before.entity)!=before)return false;
    }
    return true;
}

}
