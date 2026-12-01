#include "../../core/stdafx.h"
#include "MapInstanceService.hpp"
#include "../../world/sectree_manager.h"
#include "../../world/MapNativeAdapter.hpp"
#include "../../core/config.h"
#include "../../mission_pass/MissionPassEvents.hpp"

namespace ecs {
map::Instances MapInstances() {
    auto& manager = SECTREE_MANAGER::instance();
#ifdef ENABLE_DUNGEON_BUGFIXES
    constexpr bool recycle = true;
#else
    constexpr bool recycle = false;
#endif
    return {manager.MapRuntime(), manager.MembershipOps(), MapNativeAdapter::Hooks(), {bool(test_server), recycle},
        {nullptr, [](void*, map::InstanceEvent event, map::PublishedMap instance) noexcept {
            if (event != map::InstanceEvent::Retired) AurigaMissionPass::Events::Reset(instance.index);
            if (event == map::InstanceEvent::Created) LOG_INFO("PRIVATE_MAP: {} created", instance.index);
            if (event == map::InstanceEvent::Retired) LOG_INFO("PRIVATE_MAP: {} destroyed", instance.index);
        }}};
}
}
