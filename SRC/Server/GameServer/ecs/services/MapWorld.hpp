#pragma once
#include <common/singleton.h>
#include "../../core/typedef.h"
#include "../Registry.hpp"
#include "../map/MapRuntime.hpp"
#include "../map/SectorMembership.hpp"
#include "../map/MapLifecycle.hpp"
#include "../map/MapBootstrap.hpp"
#include "../map/SectorTerrain.hpp"
#include "../map/MapTypes.hpp"
#include "../map/SpawnRuntime.hpp"
#include "../map/MapActivityRuntime.hpp"
#include <memory>
#include <optional>
namespace ecs {
class MapWorld : public singleton<MapWorld>
{
	public:
		MapWorld();
		virtual ~MapWorld();

        map::SectorHandle SectorAt(int32_t index, int32_t x, int32_t y) const {
            return mapRuntime_.Locate(index, map::SectorPackageAt(x, y));
        }
		ecs::map::Runtime& MapRuntime() { return mapRuntime_; }
        ecs::map::Terrain TerrainOps() { return ecs::map::Terrain{mapRuntime_}; }
        ecs::map::Membership& MembershipOps() {
            if (!membership_) membership_ = std::make_unique<ecs::map::Membership>(mapRuntime_, g_registry);
            return *membership_;
        }
        const ecs::map::Runtime& MapRuntime() const { return mapRuntime_; }
        spawn::Runtime& SpawnRuntime() { return spawnRuntime_; }
        const spawn::Runtime& SpawnRuntime() const { return spawnRuntime_; }
        activity::Runtime& Activities() { return activities_; }
        const activity::Runtime& Activities() const { return activities_; }




	private:

		ecs::map::Runtime mapRuntime_;
        spawn::Runtime spawnRuntime_;
        activity::Runtime activities_;
        std::unique_ptr<ecs::map::Membership> membership_;
        entt::scoped_connection spawnOriginConnection_;
        void SpawnOriginDestroyed(entt::registry& actors, entt::entity actor);

};


}
