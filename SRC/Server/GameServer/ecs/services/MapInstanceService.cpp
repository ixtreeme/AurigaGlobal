#include "../../core/stdafx.h"
#include "MapInstanceService.hpp"
#include "MapWorld.hpp"
#include "../../core/config.h"
#include "../../mission_pass/MissionPassEvents.hpp"
#include "../../world/war_map.h"

namespace ecs {
map::Instances MapInstances() {
    auto& manager = ecs::MapWorld::instance();
#ifdef ENABLE_DUNGEON_BUGFIXES
    constexpr bool recycle = true;
#else
    constexpr bool recycle = false;
#endif
    return {manager.MapRuntime(), manager.MembershipOps(), {bool(test_server), recycle},
        {nullptr, [](void*, map::InstanceEvent event, map::PublishedMap instance) noexcept {
            if (event == map::InstanceEvent::Drained) MapWorld::instance().SpawnRuntime().EraseMap(instance.map);
            if (event == map::InstanceEvent::Drained) MapWorld::instance().Activities().CancelMap(instance.map);
            if (event == map::InstanceEvent::Drained)
                if (auto* manager = CWarMapManager::instance_ptr()) manager->OnMapDrained(instance.map);
            if (event != map::InstanceEvent::Retired) AurigaMissionPass::Events::Reset(instance.map, instance.index);
            if (event == map::InstanceEvent::Created) LOG_INFO("PRIVATE_MAP: {} created", instance.index);
            if (event == map::InstanceEvent::Retired) LOG_INFO("PRIVATE_MAP: {} destroyed", instance.index);
        }}};
}
}
