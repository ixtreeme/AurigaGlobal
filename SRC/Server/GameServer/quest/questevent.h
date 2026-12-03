#ifndef __QUEST_EVENT_H
#define __QUEST_EVENT_H
#include "../ecs/map/MapActivityHandle.hpp"
#include "../ecs/services/TimerService.hpp"
#include "../ecs/map/MapHandles.hpp"
#include <memory>
#include <string>

namespace quest
{
	struct ServerTimerState
	{
        std::shared_ptr<RuntimeGeneration> runtime;
		int64_t time_cycle{};
		uint32_t npc_id{}, arg{};
		std::string name;
        ecs::map::MapHandle map;
        ecs::activity::Handle activity;
	};

	struct quest_event_info : ecs::timers::Data
	{
        std::shared_ptr<RuntimeGeneration> runtime;
		int		time_cycle;
		uint32_t	player_id;
		uint32_t 	npc_id;
		std::string name;

		quest_event_info()
		: time_cycle( 0 )
		, player_id( 0 )
		, npc_id( 0 )
		{
		}
	};

	extern entt::entity quest_create_server_timer_event(const char* name, double when, uint32_t timernpc = QUEST_NO_NPC, bool loop = false, uint32_t arg = 0);
    void CancelServerTimerEvent(entt::entity timer);
	extern ecs::timers::Handle quest_create_timer_event(const char* name, uint32_t player_id, double when, uint32_t npc_id=QUEST_NO_NPC, bool loop = false);
	extern void CancelTimerEvent(ecs::timers::Handle* ppEvent);
}

#endif
