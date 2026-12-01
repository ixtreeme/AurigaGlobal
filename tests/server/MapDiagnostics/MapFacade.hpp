#pragma once
#include "SectorFacade.hpp"
namespace ecs { class MapWorld; }
class SECTREE_MAP
{
	public:

		SECTREE_MAP();
		SECTREE_MAP(const SECTREE_MAP&) = delete;
		virtual ~SECTREE_MAP();
		void DrainEntities();
        bool IsDraining() const { return runtime_ && runtime_->IsDraining(runtimeHandle_); }

		std::vector<LPSECTREE> Sectors() const;
		ecs::map::MapHandle RuntimeHandle() const { return runtimeHandle_; }

		LPSECTREE	Find(uint32_t dwPackage);
		LPSECTREE	Find(uint32_t x, uint32_t y);

        const ecs::map::Geometry& Geometry() const { return *geometry_; }

		void DumpAllToSysErr() {
			for (auto* tree : Sectors())
			{
				const auto id = tree->GetID().package;
				LOG_ERROR("SECTREE {:x}({}, {})", id, id & 0xffff, id >> 16);
			}
		}

	private:
		friend class ecs::MapWorld;
        friend struct MapNativeAdapter;
        const ecs::map::Geometry* geometry_{};
		ecs::map::Runtime* runtime_ = nullptr;
		ecs::map::MapHandle runtimeHandle_{};
		SECTREE_MAP& operator=(const SECTREE_MAP&) = delete;
};
