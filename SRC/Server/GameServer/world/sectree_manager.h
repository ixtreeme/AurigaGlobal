#ifndef __INC_METIN_II_GAME_SECTREE_MANAGER_H__
#define __INC_METIN_II_GAME_SECTREE_MANAGER_H__

#include <common/service.h>
#include "sectree.h"
#include <Core/Logging.hpp>
#include "../ecs/map/MapRuntime.hpp"
#include "../ecs/map/SectorMembership.hpp"
#include "../ecs/map/MapLifecycle.hpp"
#include <optional>

class SECTREE_MAP
{
	public:
		typedef std::map<uint32_t, LPSECTREE> MapType;

		SECTREE_MAP();
		SECTREE_MAP(SECTREE_MAP & r);
		virtual ~SECTREE_MAP();
		void DrainEntities();
        bool IsDraining() const { return runtime_ ? runtime_->IsDraining(runtimeHandle_) : stagingClosed_; }

		bool Add(uint32_t key, LPSECTREE sectree) {
			if (stagingClosed_ || runtime_) return false;
			return map_.insert(MapType::value_type(key, sectree)).second;
		}
		std::vector<LPSECTREE> Sectors() const;
		ecs::map::MapHandle RuntimeHandle() const { return runtimeHandle_; }

		LPSECTREE	Find(uint32_t dwPackage);
		LPSECTREE	Find(uint32_t x, uint32_t y);
		void		Build();

        const ecs::map::Geometry& Geometry() const { return *geometry_; }

		template< typename Func >
		void for_each( Func & rfunc )
		{
			if (runtime_) {
				const auto members = ecs::map::queries::InMap(*runtime_, g_registry, runtimeHandle_);
				members.ForEach(*runtime_, g_registry, rfunc);
				return;
			}
			// <Factor> Using snapshot copy to avoid side-effects
			FCollectEntity collector;
			for (auto* sectree : Sectors())
			{
				sectree->Collect(collector);
			}
			collector.ForEach(rfunc);
		}

		void DumpAllToSysErr() {
			for (auto* tree : Sectors())
			{
				const auto id = tree->GetID().package;
				LOG_ERROR("SECTREE {:x}({}, {})", id, id & 0xffff, id >> 16);
			}
		}

	private:
		friend class SECTREE_MANAGER;
        std::optional<ecs::map::Geometry> stagedGeometry_{std::in_place};
        const ecs::map::Geometry* geometry_ = &*stagedGeometry_;
		// Construction staging only. Publication moves ownership of the index
		// into ECS; a published map never retains a parallel native index.
		MapType map_;
        bool stagingClosed_ = false;
		ecs::map::Runtime* runtime_ = nullptr;
		ecs::map::MapHandle runtimeHandle_{};
		SECTREE_MAP& operator=(const SECTREE_MAP&) = delete;
};

enum EAttrRegionMode
{
	ATTR_REGION_MODE_SET,
	ATTR_REGION_MODE_REMOVE,
	ATTR_REGION_MODE_CHECK,
};

class SECTREE_MANAGER : public singleton<SECTREE_MANAGER>
{
	public:
		SECTREE_MANAGER();
		virtual ~SECTREE_MANAGER();

		LPSECTREE_MAP GetMap(int32_t lMapIndex);
		ecs::map::Runtime& MapRuntime() { return mapRuntime_; }
        ecs::map::Terrain TerrainOps() { return ecs::map::Terrain{mapRuntime_}; }
        ecs::map::Membership& MembershipOps() {
            if (!membership_) membership_ = std::make_unique<ecs::map::Membership>(mapRuntime_, g_registry);
            return *membership_;
        }
        const ecs::map::Runtime& MapRuntime() const { return mapRuntime_; }
		LPSECTREE 	Get(int32_t dwIndex, uint32_t package);
		LPSECTREE 	Get(int32_t dwIndex, int32_t x, int32_t y);

		template< typename Func >
		void for_each(int32_t iMapIndex, Func & rfunc )
		{
			LPSECTREE_MAP pSecMap = SECTREE_MANAGER::instance().GetMap( iMapIndex );
			if ( pSecMap )
			{
				pSecMap->for_each( rfunc );
			}
		}

		int		LoadSettingFile(int32_t lIndex, const char * c_pszSettingFileName, ecs::map::MapSettings & r_setting);
		bool		LoadMapRegion(const char * c_pszFileName, ecs::map::MapSettings & r_Setting, const char * c_pszMapName);
		int		Build(const char * c_pszListFileName, const char* c_pszBasePath);
		LPSECTREE_MAP BuildSectreeFromSetting(ecs::map::MapSettings & r_setting);
		bool		LoadAttribute(LPSECTREE_MAP pkMapSectree, const char * c_pszFileName, ecs::map::MapSettings & r_setting);
		void		LoadDungeon(int iIndex, const char * c_pszFileName);
		bool		GetValidLocation(int32_t lMapIndex, int32_t x, int32_t y, int32_t& r_lValidMapIndex, PIXEL_POSITION & r_pos, uint8_t empire = 0);
		bool		GetMovablePosition(int32_t lMapIndex, int32_t x, int32_t y, PIXEL_POSITION & pos);
		bool		IsMovablePosition(int32_t lMapIndex, int32_t x, int32_t y);

		bool        GetRandomLocation(int32_t lMapIndex, PIXEL_POSITION & r_pos, uint32_t dwCurrentX = 0, uint32_t dwCurrentY = 0, int iMaxDistance = 0);

		int32_t		CreatePrivateMap(int32_t lMapIndex);	// returns new private map index, returns 0 when fail
		void		DestroyPrivateMap(int32_t lMapIndex);

		void		PurgeMonstersInMap(int32_t lMapIndex);
		void		PurgeStonesInMap(int32_t lMapIndex);
		void		PurgeNPCsInMap(int32_t lMapIndex);
		size_t		GetMonsterCountInMap(int32_t lMapIndex);
		size_t	GetMonsterCountInMap(int32_t lMapIndex, uint32_t dwVnum);

		bool		ForAttrRegion(int32_t lMapIndex, int32_t lStartX, int32_t lStartY, int32_t lEndX, int32_t lEndY, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode);

		bool		SaveAttributeToImage(int32_t lMapIndex, const char * c_pszFileName, LPSECTREE_MAP pMapSrc = nullptr);

	private:

		bool		ForAttrRegionRightAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode );

		bool		ForAttrRegionFreeAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode );

		bool		ForAttrRegionCell(int32_t lMapIndex, int32_t lCX, int32_t lCY, uint32_t dwAttr, EAttrRegionMode mode );

		static uint16_t			current_sectree_version;
		bool PublishMap(int32_t index, int32_t sourceIndex, LPSECTREE_MAP map);
		ecs::map::Runtime mapRuntime_;
        std::unique_ptr<ecs::map::Membership> membership_;
		// <Factor> Circular private map indexing
		typedef std::unordered_map<int32_t, int> PrivateIndexMapType;
		PrivateIndexMapType next_private_index_map_;
};

#endif

