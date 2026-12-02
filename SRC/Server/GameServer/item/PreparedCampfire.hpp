#pragma once
#include "../ecs/Registry.hpp"
#include "../ecs/CharacterAccessors.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/services/ActorLifetimeService.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../entity/char_manager.h"
#include "../world/fishing.h"

namespace typed_world {
struct PreparedCampfire {
    entt::entity entity=entt::null;ecs::map::MapHandle source;std::int32_t map=0,x=0,y=0;bool published=false;
    bool MapCurrent()const {
        const auto* world=ecs::MapWorld::instance_ptr();if(!world)return false;
        const auto& maps=world->MapRuntime();
        return maps.Valid(source)&&!maps.IsDraining(source)&&maps.Find(map)==source;
    }
    bool Owned()const {
        if(!ecs::IsCharacter(entity)||g_registry.all_of<ecs::SpatialRetiring>(entity)||
            !g_registry.all_of<ecs::MapIndex,ecs::Position,ecs::RaceState>(entity)||
            g_registry.all_of<ecs::actor_lifetime::State>(entity))return false;
        const auto position=g_registry.get<ecs::Position>(entity);
        const auto race=g_registry.get<ecs::RaceState>(entity);
        if(g_registry.get<ecs::MapIndex>(entity).value!=map||position.x!=x||position.y!=y||
            (race.polymorphRace?race.polymorphRace:race.baseRace)!=fishing::CAMPFIRE_MOB)return false;
        const auto* world=ecs::MapWorld::instance_ptr();if(!world)return false;
        const auto owner=world->MapRuntime().ReadSector(ecs::map::queries::Owner(world->MapRuntime(),g_registry,entity)).map;
        return !owner||owner==source;
    }
    bool Pending()const {return Owned()&&MapCurrent();}
    void Cleanup() {
        const bool owned=Owned();const auto actor=entity;entity=entt::null;
        if(owned)CHARACTER_MANAGER::instance().DestroyCharacter(actor);
    }
    ~PreparedCampfire(){if(!published)Cleanup();}
    void Publish() {
        if(published)return;published=true;
        if(!Pending()){Cleanup();return;}
        const auto actor=entity;
        try {
            const bool shown=ecs::MovementSystem::Show(actor,map,x,y,0);
            // SQL completion and Show callbacks can outlive or replace the
            // source map, transfer the actor, or arm another lifetime.
            if(shown&&Pending()) {
                const auto& maps=ecs::MapWorld::instance().MapRuntime();
                if(maps.ReadSector(ecs::map::queries::Owner(maps,g_registry,actor)).map==source&&
                    ecs::actor_lifetime::StartCampfire(actor)){entity=entt::null;return;}
            }
        } catch(...) {Cleanup();throw;}
        Cleanup();
    }
};
}
