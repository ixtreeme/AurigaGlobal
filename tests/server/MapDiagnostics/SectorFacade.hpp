#ifndef __INC_SECTREE_H__
#define __INC_SECTREE_H__
#include "../../../SRC/Server/GameServer/core/typedef.h"

#include <entt/entity/entity.hpp>
#include <Core/Logging.hpp>
#include "../../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../../SRC/Server/GameServer/ecs/map/SectorComponents.hpp"
#include "../../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../../SRC/Server/GameServer/ecs/map/SectorCoordinates.hpp"
#include "../../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include <memory>
#include <unordered_map>
#include <type_traits>
#include <functional>

#include "../../../SRC/Server/GameServer/ecs/map/MapTypes.hpp"
namespace ecs { class MapWorld; }
class SECTREE;
class SECTREE_MAP;
using LPSECTREE = SECTREE*;
using LPSECTREE_MAP = SECTREE_MAP*;
class SECTREE
{
	public:
		friend class ecs::MapWorld;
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
