#ifndef __INC_SECTREE_H__
#define __INC_SECTREE_H__

#include <entt/entity/entity.hpp>
#include <Core/Logging.hpp>
#include "../ecs/Registry.hpp"
#include "../ecs/map/SectorComponents.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include <memory>
#include <unordered_map>
#include <type_traits>
#include <functional>

enum ESectree
{
	SECTREE_SIZE	= 6400,
	SECTREE_HALF_SIZE	= 3200,
	CELL_SIZE		= 50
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

// The sector and every snapshot store versioned handles, never CEntity pointers.
bool SectreeMember(entt::entity entity, const SECTREE* tree, ecs::map::SectorHandle expected = {});

struct FCollectEntity {
    struct Entry {
        entt::entity entity, sector;
        uint64_t world;
        const SECTREE* tree;
        ecs::map::SectorHandle Owner() const { return {sector, world}; }
    };
    std::vector<Entry> result;
    // Compatibility envelope for unmigrated callers. Published records contain
    // only ECS handles; the native-address list is staging/test compatibility.
    const ecs::map::Runtime* world{};
    ecs::map::queries::Members members;
    void Add(entt::entity entity, const SECTREE* tree, ecs::map::SectorHandle owner = {}) {
        result.push_back({entity, owner.entity, owner.world, tree});
    }
    template<typename F> void ForEach(F& f) {
        if (world) members.ForEach(*world, g_registry, f);
        for (const auto& entry : result) {
            if (!SectreeMember(entry.entity, entry.tree, entry.Owner())) continue;
            if constexpr (std::is_invocable_v<F&, entt::entity>)
                f(entry.entity);
        }
    }
};

class CAttribute;

class SECTREE
{
	public:
		friend class SECTREE_MANAGER;
		friend class SECTREE_MAP;


        // Native snapshot enumeration. Captured members are revalidated before
        // each callback, including when a prior callback moved/destroyed them.
        FCollectEntity SnapshotAround(int rings = 1) const;
        void Collect(FCollectEntity& out) const;
        template <class F> void ForEachAround(F& func) { auto list = SnapshotAround(); list.ForEach(func); }
        // Read-only walk: the same members, in the same order, as ForEachAround,
        // without the snapshot copy and the per-member SectreeMember() lookups.
        // No revalidation is needed: a member always resolves to the sector that
        // lists it, because InsertEntityImpl moves the listing and the placement
        // together and only an item commit callback runs in between. The callback
        // must not insert, move, remove or destroy any sector member, since that
        // would invalidate the walk (asserted). Use ForEachAround for callbacks
        // that can.
        template <class F> void VisitAround(F&& func) const {
            auto* target = std::addressof(func);
            using Target = std::remove_pointer_t<decltype(target)>;
            VisitAround([](void* context, entt::entity e) { (*static_cast<Target*>(context))(e); },
                const_cast<void*>(static_cast<const void*>(target)));
        }
        // The walk itself, one plain function call per member; kept out of line
        // so it has a single implementation that test doubles can replace.
        void VisitAround(void (*visit)(void* context, entt::entity entity), void* context) const;
#ifdef ENABLE_AGGREGATE_MONSTER_PLUS_RAZOR93
        template <class F> void ForEachAroundPlus(F& func, int rings = 1) {
            auto list = SnapshotAround(rings); list.ForEach(func);
        }
#endif

	public:
		SECTREE();
		~SECTREE();

		void				Initialize();
		void				Destroy();

		SECTREEID			GetID();

        bool InsertEntity(entt::entity entity);
        // Item-only companion: no services/allocation/callbacks; false leaves
        // state unchanged, true installs detached GROUND item metadata.
        void RemoveEntity(entt::entity entity);
        bool Contains(entt::entity entity) const;
        bool IsDestroying() const { return lifecycle_->destroying || lifecycle_->closed; }
        ecs::map::SectorHandle RuntimeHandle() const { return owner_; }
        // Remaining character/building callers enter once at this boundary.

		void				SetRegenEvent(LPEVENT event);
		bool				Regen();

		void				IncreasePC();
		void				DecreasePC();

		void				BindAttribute(CAttribute * pkAttribute);

		CAttribute *			GetAttributePtr() { return terrain_->attributes.get(); }

		uint32_t				GetAttribute(int32_t x, int32_t y);
		bool				IsAttr(int32_t x, int32_t y, uint32_t dwFlag);

		void				CloneAttribute(LPSECTREE tree);

		int				GetEventAttribute(int32_t x, int32_t y);

		void				SetAttribute(uint32_t x, uint32_t y, uint32_t dwAttr);
		void				RemoveAttribute(uint32_t x, uint32_t y, uint32_t dwAttr);

	private:
		bool InsertEntityImpl(entt::entity entity);
		static void OnPlacementDestroyed(entt::registry& registry, entt::entity entity);
        void PublishState(ecs::map::SectorHandle owner, ecs::map::SectorAccess state) noexcept;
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
