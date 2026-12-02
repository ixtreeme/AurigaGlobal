#include "stdafx.h"
#include <Core/Logging.hpp>
#include "config.h"
#include "char_interface.hpp"
#include "char_manager.h"
#include "../ecs/CharacterAccessors.hpp"
#include "questmanager.h"
#include "questevent.h"
#include "quest_runtime.h"
#include "../ecs/services/MapActivityService.hpp"
#include "../ecs/services/MapWorld.hpp"
#include <cmath>
#include <limits>

namespace quest
{
    namespace {
    template<class T> void AdoptLoopGeneration(CQuestManager& manager, T& timer, const char* event) {
        const auto active = manager.ActiveRuntime();
        if (!timer.time_cycle || !timer.name || !active || active == timer.runtime || manager.CurrentRuntime() != active) return;
        for (const auto& definition : manager.GetQuestSources())
            for (const auto& handler : definition.handlers)
                if (handler.target == timer.name && handler.event == event) {
                    timer.runtime = active;
                    timer.npc_id = manager.LoadTimerScript(timer.name);
                    return;
                }
    }
    }
	void CancelTimerEvent(LPEVENT * ppEvent)
	{
        if (!ppEvent || !*ppEvent) return;
		quest_event_info* info = dynamic_cast<quest_event_info*>((*ppEvent)->info);

		if (info)
		{
			delete[] info->name;
			info->name = nullptr;
			info->runtime.reset();
		}

		event_cancel(ppEvent);
	}

    namespace {
    void FinishServerTimer(ecs::activity::Handle activity, const ecs::activity::Payload& task) {
        const auto* state = g_registry.valid(task.owner) ? g_registry.try_get<ServerTimerState>(task.owner) : nullptr;
        if (state && state->activity != activity) return;
        if (auto* manager = CQuestManager::instance_ptr())
            manager->ClearServerTimerNotCancel(task.text, static_cast<uint32_t>(task.values[0]), task.owner);
        if (state && g_registry.valid(task.owner)) g_registry.destroy(task.owner);
    }
    int64_t RunServerTimer(ecs::activity::Handle activity, const ecs::activity::Payload& task) {
        const auto* live = g_registry.valid(task.owner) ? g_registry.try_get<ServerTimerState>(task.owner) : nullptr;
        auto* manager = CQuestManager::instance_ptr();
        if (!manager || !live || live->activity != activity) return 0;
        auto state = *live;
        if (state.runtime && state.runtime->closed) return 0;
        const auto active = manager->ActiveRuntime();
        if (state.time_cycle && active && active != state.runtime && manager->CurrentRuntime() == active) {
            bool adopt = false;
            for (const auto& source : manager->GetQuestSources())
                for (const auto& handler : source.handlers)
                    if (handler.target == state.name && handler.event == "server_timer") adopt = true;
            if (adopt) {
                state.runtime = active; state.npc_id = manager->LoadTimerScript(state.name.c_str());
                auto* current = g_registry.valid(task.owner) ? g_registry.try_get<ServerTimerState>(task.owner) : nullptr;
                if (!current || current->activity != activity) return 0;
                current->runtime = state.runtime; current->npc_id = state.npc_id;
            }
        }
        RuntimeScope runtime(*manager, state.runtime, true);
        if (!manager->ServerTimer(state.npc_id, state.arg)) return passes_per_sec / 2 + 1;
        if (!g_registry.valid(task.owner)) return 0;
        live = g_registry.try_get<ServerTimerState>(task.owner);
        if (!live || live->activity != activity) return 0;
        if (!state.time_cycle) manager->ClearServerTimerNotCancel(state.name, state.arg, task.owner);
        return state.time_cycle;
    }
    }

    void CancelServerTimerEvent(entt::entity timer) {
        const auto* state = g_registry.valid(timer) ? g_registry.try_get<ServerTimerState>(timer) : nullptr;
        if (!state) return;
        const auto activity = state->activity; const auto name = state->name; const auto arg = state->arg;
        if (auto* manager = CQuestManager::instance_ptr()) manager->ClearServerTimerNotCancel(name, arg, timer);
        if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().Cancel(activity);
        if (g_registry.valid(timer) && g_registry.all_of<ServerTimerState>(timer)) g_registry.destroy(timer);
    }

	EVENTFUNC(quest_timer_event)
	{
		quest_event_info * info = dynamic_cast<quest_event_info *>( event->info );

		if ( info == nullptr)
		{
			LOG_ERROR("quest_timer_event> <Factor> Null pointer");
			return 0;
		}

		CQuestManager & q = CQuestManager::instance();
        if (info->runtime && info->runtime->closed) return 0;
        AdoptLoopGeneration(q, *info, "timer");
        RuntimeScope runtime(q, info->runtime, true);

		if (ecs::IsCharacter(CHARACTER_MANAGER::instance().FindEntityByPID(info->player_id)))
		{
			if (!CQuestManager::instance().Timer(info->player_id, info->npc_id))
				return (passes_per_sec / 2 + 1);

			if (0 == info->time_cycle)
				goto END_OF_TIMER_EVENT;
		}
		else
		{
END_OF_TIMER_EVENT:
			PC * pPC = q.GetPC(info->player_id);

			if (pPC && info->name) // @fixme168
				pPC->RemoveTimerNotCancel(info->name);
			else
				LOG_ERROR("quest::PC pointer null. player_id: {}", info->player_id);

			delete[] info->name;
			info->name = nullptr;
			return 0;
		}

		return info->time_cycle;
	}

    entt::entity quest_create_server_timer_event(const char* name, double when, uint32_t timernpc, bool loop, uint32_t arg) {
        auto* world = ecs::MapWorld::instance_ptr();
        if (!world || !name || !*name || !std::isfinite(when)) return entt::null;
        const auto delayValue = std::rint(static_cast<long double>(when) * std::max(1, passes_per_sec));
        const int64_t cycle = delayValue >= std::numeric_limits<int64_t>::max() ? std::numeric_limits<int64_t>::max()
            : delayValue <= std::numeric_limits<int64_t>::min() ? std::numeric_limits<int64_t>::min() : static_cast<int64_t>(delayValue);
        const int64_t delay = std::max<int64_t>(1, cycle);
        const auto timer = g_registry.create();
        ecs::activity::Handle activity;
        try {
            // Existing map-index arguments capture their current instance here;
            // other server-timer arguments remain ordinary opaque script values.
            const auto map = world->MapRuntime().Find(static_cast<int32_t>(arg));
            const ServerTimerState initial{CQuestManager::instance().CurrentRuntime(),
                loop ? cycle : 0, timernpc, arg, std::string(name), map, ecs::activity::Handle{}};
            g_registry.storage<ServerTimerState>().push(timer,&initial);
            if (!g_registry.valid(timer) || !g_registry.all_of<ServerTimerState>(timer)) {
                if (g_registry.valid(timer)) g_registry.destroy(timer);
                return entt::null;
            }
            ecs::activity::Payload task; task.map = map; task.owner = timer; task.text = name; task.values[0] = arg;
            activity = world->Activities().Schedule(task, ecs::MapActivityDeadline(delay), RunServerTimer, FinishServerTimer);
            if (!g_registry.valid(timer)) { world->Activities().Cancel(activity); return entt::null; }
            g_registry.get<ServerTimerState>(timer).activity = activity;
            return timer;
        } catch (...) {
            world->Activities().Cancel(activity);
            if (g_registry.valid(timer)) g_registry.destroy(timer);
            throw;
        }
    }

	LPEVENT quest_create_timer_event(const char * name, uint32_t player_id, double when, uint32_t npc_id, bool loop)
	{
		const int nameCapacity = strlen(name) + 1;

		int32_t ltime_cycle = (int) (rint(PASSES_PER_SEC(when)));

		quest_event_info* info = AllocEventInfo<quest_event_info>();
        info->runtime = CQuestManager::instance().CurrentRuntime();

		info->player_id		= player_id;
		info->npc_id		= npc_id;
		info->name		= new char[nameCapacity];

		if (info->name)
			strlcpy(info->name, name, nameCapacity);

		LOG_INFO("QUEST timer name {} cycle {} pc {} npc {} loop? {}", name ? name : "<noname>", ltime_cycle, player_id, npc_id, loop ? 1 : 0);

		info->time_cycle	= loop ? ltime_cycle : 0;
		return event_create(quest_timer_event, info, ltime_cycle);
	}
}

