#pragma once
#include <entt/entt.hpp>
#include <cstdint>
#include <memory>
#include "../ecs/components/identity_components.hpp"
#include "../ecs/Registry.hpp"
#include "SpyQuestState.hpp"
class CMob;
namespace SpyQuest {
namespace Hooks {
// Production resolves the live MapWorld here on every query. Isolated rules
// fixtures supply their real Runtime; absent world ownership fails closed.
inline const ecs::map::Runtime* (*mapRuntime)()=nullptr;
}
inline bool ControllerCurrent(entt::registry& reg,entt::entity controller){
 const auto* run=reg.valid(controller)?reg.try_get<State::Run>(controller):nullptr;
 const auto* maps=Hooks::mapRuntime?Hooks::mapRuntime():nullptr;
 return maps&&run&&!run->closing&&run->owner==controller&&State::MapCurrent(*maps,*run);
}
struct Actor {uint32_t owner=0;uint8_t role=0;bool fighting=false;std::shared_ptr<CMob> prototype;entt::entity controller{entt::null};};
struct CinematicLock {entt::entity controller{entt::null};};
inline bool ActorCurrent(entt::registry& reg,const Actor& actor){
 const auto* run=reg.valid(actor.controller)?reg.try_get<State::Run>(actor.controller):nullptr;
 return run&&run->pid==actor.owner&&ControllerCurrent(reg,actor.controller);
}
inline bool CanView(entt::registry& reg,entt::entity source,entt::entity viewer){
 const auto* a=reg.valid(source)?reg.try_get<Actor>(source):nullptr;if(!a)return true;
 const auto* id=reg.valid(viewer)?reg.try_get<ecs::PlayerID>(viewer):nullptr;return ActorCurrent(reg,*a)&&id&&id->pid==a->owner;
}
inline bool Locked(entt::registry& reg,entt::entity p){
 const auto* lock=reg.valid(p)?reg.try_get<CinematicLock>(p):nullptr;
 return lock&&ControllerCurrent(reg,lock->controller);
}
inline bool ClaimCinematicLock(entt::registry& reg,entt::entity player,entt::entity controller){
 if(!reg.valid(player)||!ControllerCurrent(reg,controller))return false;
 if(auto* existing=reg.try_get<CinematicLock>(player)){
  if(existing->controller!=controller&&ControllerCurrent(reg,existing->controller))return false;
  existing->controller=controller;
 }else{const CinematicLock lock{controller};reg.storage<CinematicLock>().push(player,&lock);}
 const auto* installed=reg.valid(player)?reg.try_get<CinematicLock>(player):nullptr;
 return installed&&installed->controller==controller&&ControllerCurrent(reg,controller);
}
template<class Destroy> void DiscardActorCandidate(entt::registry& reg,entt::entity actor,entt::entity controller,uint32_t pid,Destroy&& destroy){
 if(!reg.valid(actor))return;const auto* relation=reg.try_get<Actor>(actor);
 if(!relation||(relation->controller==controller&&relation->owner==pid))std::forward<Destroy>(destroy)(actor);
}
inline bool Locked(entt::entity p){return Locked(g_registry,p);}
inline const CMob* Prototype(entt::entity e){const auto* a=g_registry.valid(e)?g_registry.try_get<Actor>(e):nullptr;return a&&ActorCurrent(g_registry,*a)&&a->prototype?a->prototype.get():nullptr;}
inline bool AllowCombat(entt::entity attacker,entt::entity victim){
 if(Locked(attacker)||Locked(victim))return false;
 for(auto pair:{std::pair{attacker,victim},std::pair{victim,attacker}})if(g_registry.valid(pair.first))if(auto* a=g_registry.try_get<Actor>(pair.first)){
  const auto* id=g_registry.valid(pair.second)?g_registry.try_get<ecs::PlayerID>(pair.second):nullptr;
  if(!ActorCurrent(g_registry,*a)||!a->fighting||!id||!g_registry.all_of<ecs::TagPC>(pair.second)||id->pid!=a->owner)return false;
 }return true;
}
bool Click(entt::entity player,entt::entity npc);
void Command(entt::entity player,const char* arguments);
void Tick();
void OnDeath(entt::entity victim,entt::entity killer);
namespace Hooks {inline void(*death)(entt::entity,entt::entity)=nullptr;}
}
