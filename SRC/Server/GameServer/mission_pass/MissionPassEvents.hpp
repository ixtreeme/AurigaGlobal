#pragma once
#include "MissionPassRules.hpp"
#include <entt/entt.hpp>
#include "../dungeon/DungeonUiEvents.hpp"
// Optional event boundary: isolated gameplay regression executables do not need
// the network/database runtime. GameServer installs the sink at startup tick.
namespace AurigaMissionPass::Events {
inline void(*record)(entt::entity,Kind,uint32_t,uint32_t,uint32_t,uint32_t,bool,bool)=nullptr;
inline void(*kill)(entt::entity,entt::entity)=nullptr;
inline void(*resetMap)(ecs::map::MapHandle,int32_t)=nullptr;
inline void(*enterMap)(entt::entity,ecs::map::MapHandle,int32_t)=nullptr;
inline void(*completeMap)(ecs::map::MapHandle,int32_t,uint32_t)=nullptr;
inline void Emit(entt::entity p,Kind k,uint32_t subject=0,uint32_t amount=1){if(record)record(p,k,subject,amount,0,1,false,true);}
inline void Kill(entt::entity p,entt::entity v){if(kill)kill(p,v);}
inline void Enter(entt::entity p,ecs::map::MapHandle source,int32_t map){DungeonUi::Events::Enter(p,source,map);if(enterMap)enterMap(p,source,map);}
inline void Complete(ecs::map::MapHandle source,int32_t map){DungeonUi::Events::Complete(source,map);if(completeMap)completeMap(source,map,static_cast<uint32_t>(map/10000));}
inline void Reset(ecs::map::MapHandle map,int32_t index){DungeonUi::Events::Reset(map,index);if(resetMap)resetMap(map,index);}
}
