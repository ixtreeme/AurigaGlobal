#pragma once
#include "CharacterTimerService.hpp"
#include "../Registry.hpp"
#include "../systems/MountSystem.hpp"
#include "../../core/config.h"
#include <algorithm>

namespace ecs::horse_corpse {
inline bool Matches(entt::entity horse,entt::entity rider) {
    return g_registry.valid(horse)&&g_registry.valid(rider)&&
        MountSystem::GetRider(horse)==rider&&MountSystem::GetSummonedHorse(rider)==horse;
}
inline int64_t Expire(const character_timers::Snapshot& value) {
    if(!character_timers::Current(value)||!character_timers::Consume(value))return 0;
    if(Matches(value.actor,value.context)&&character_timers::Current(value))
        MountSystem::SummonHorse(value.context,false);
    return 0;
}
inline bool Start(entt::entity horse,entt::entity rider) {
    const auto prior=character_timers::Read(horse,character_timers::Kind::Death);
    if(!Matches(horse,rider))return false;
    if(prior)
        return prior->context==rider;
    return character_timers::Schedule(horse,character_timers::Kind::Death,
        int64_t(std::max(1,passes_per_sec))*60,Expire,rider);
}
}
