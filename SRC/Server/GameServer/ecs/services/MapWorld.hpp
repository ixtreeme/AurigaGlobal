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

		int		LoadSettingFile(int32_t lIndex, const char * c_pszSettingFileName, ecs::map::MapSettings & r_setting);
		bool		LoadMapRegion(const char * c_pszFileName, ecs::map::MapSettings & r_Setting, const char * c_pszMapName);
		int		Build(const char * c_pszListFileName, const char* c_pszBasePath);
		bool		LoadAttribute(map::MapHandle map, const char * c_pszFileName, ecs::map::MapSettings & r_setting);
		void		LoadDungeon(int iIndex, const char * c_pszFileName);
		bool		GetValidLocation(int32_t lMapIndex, int32_t x, int32_t y, int32_t& r_lValidMapIndex, PIXEL_POSITION & r_pos, uint8_t empire = 0);
		bool		GetMovablePosition(int32_t lMapIndex, int32_t x, int32_t y, PIXEL_POSITION & pos);
		bool		IsMovablePosition(int32_t lMapIndex, int32_t x, int32_t y);

		bool        GetRandomLocation(int32_t lMapIndex, PIXEL_POSITION & r_pos, uint32_t dwCurrentX = 0, uint32_t dwCurrentY = 0, int iMaxDistance = 0);


		void		PurgeMonstersInMap(int32_t lMapIndex);
		void		PurgeStonesInMap(int32_t lMapIndex);
		void		PurgeNPCsInMap(int32_t lMapIndex);
		size_t		GetMonsterCountInMap(int32_t lMapIndex);
		size_t	GetMonsterCountInMap(int32_t lMapIndex, uint32_t dwVnum);

		bool		ForAttrRegion(int32_t lMapIndex, int32_t lStartX, int32_t lStartY, int32_t lEndX, int32_t lEndY, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode);

		bool		SaveAttributeToImage(int32_t lMapIndex, const char * c_pszFileName);

	private:

		bool		ForAttrRegionRightAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode );

		bool		ForAttrRegionFreeAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode );

		bool		ForAttrRegionCell(int32_t lMapIndex, int32_t lCX, int32_t lCY, uint32_t dwAttr, EAttrRegionMode mode );

		static uint16_t			current_sectree_version;
		ecs::map::Runtime mapRuntime_;
        spawn::Runtime spawnRuntime_;
        activity::Runtime activities_;
        std::unique_ptr<ecs::map::Membership> membership_;
        entt::scoped_connection spawnOriginConnection_;
        void SpawnOriginDestroyed(entt::registry& actors, entt::entity actor);

};


}
