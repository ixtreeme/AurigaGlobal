#ifndef __INC_SECTREE_H__
#define __INC_SECTREE_H__
#include "../core/typedef.h"

#include <entt/entity/entity.hpp>
#include <Core/Logging.hpp>
#include "../ecs/Registry.hpp"
#include "../ecs/map/SectorComponents.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include "../ecs/map/SectorCoordinates.hpp"
#include "../ecs/map/SectorTerrain.hpp"
#include <memory>
#include <unordered_map>
#include <type_traits>
#include <functional>

enum ESectree
{
	SECTREE_SIZE	= ecs::map::SectorSize,
	SECTREE_HALF_SIZE	= ecs::map::SectorSize / 2,
	CELL_SIZE		= ecs::map::CellSize
};

typedef struct sectree_coord
{
	int32_t            x : 16;
	int32_t            y : 16;
} SECTREE_COORD;

typedef union sectreeid
{
	uint32_t		package;
	SECTREE_COORD	coord;
} SECTREEID;

enum
{
	ATTR_BLOCK = (1 << 0),
	ATTR_WATER = (1 << 1),
	ATTR_BANPK = (1 << 2),
	ATTR_OBJECT = (1 << 7),
};

class SECTREE
{
	public:
		friend class SECTREE_MANAGER;
		friend class SECTREE_MAP;
        friend struct MapNativeAdapter;



	public:
		SECTREE();
        struct Unbound {};
        explicit SECTREE(Unbound);
		~SECTREE();

		void				Initialize();
		void				Destroy();

		SECTREEID			GetID();

        bool InsertEntity(entt::entity entity);
        void RemoveEntity(entt::entity entity);
        bool Contains(entt::entity entity) const;
        bool IsDestroying() const { return lifecycle_->destroying || lifecycle_->closed; }
        ecs::map::SectorHandle RuntimeHandle() const { return owner_; }
        // Remaining character/building callers enter once at this boundary.

		void				SetRegenEvent(LPEVENT event);
		bool				Regen();

        void BindTerrain(std::span<const uint32_t> cells);
        const ecs::map::TerrainPage* GetAttributePtr() const;

		uint32_t				GetAttribute(int32_t x, int32_t y);
		bool				IsAttr(int32_t x, int32_t y, uint32_t dwFlag);

		void				CloneAttribute(LPSECTREE tree);

		int				GetEventAttribute(int32_t x, int32_t y);

		void				SetAttribute(uint32_t x, uint32_t y, uint32_t dwAttr);
		void				RemoveAttribute(uint32_t x, uint32_t y, uint32_t dwAttr);

	private:
        void BindRuntime(uint32_t package, ecs::map::SectorHandle owner, ecs::map::SectorAccess state) noexcept;
        SECTREEID m_id{}; // immutable coordinate cache after publication
        ecs::map::SectorHandle owner_{};
        std::unique_ptr<ecs::map::SectorStaging> staged_ = std::make_unique<ecs::map::SectorStaging>();
        ecs::map::SectorMembers* members_ = &staged_->members;
        ecs::map::SectorNeighborhood* neighborhood_ = &staged_->neighborhood;
        ecs::map::SectorActivation* activation_ = &staged_->activation;
        ecs::map::SectorTerrain* terrain_ = &staged_->terrain;
        ecs::map::SectorLifecycle* lifecycle_ = &staged_->lifecycle;
};

#endif
