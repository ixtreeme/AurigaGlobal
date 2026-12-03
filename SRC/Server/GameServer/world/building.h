#pragma once

#include <entt/entt.hpp>

#include <common/building.h>
#include <functional>
#include <optional>
#include <common/tables.h>
#include "../ecs/map/MapHandles.hpp"
#include <map>

namespace ecs {
struct LandState {
    static constexpr bool in_place_delete = true;
    building::TLand data{};
    map::MapHandle map{};
    uint64_t revision{1};
    uint64_t objectRevision{};
    bool destroying{};
    std::map<uint32_t, entt::entity> objectsByID;
    std::map<uint32_t, entt::entity> objectsByVID;
};
}

namespace building
{
	struct LandSnapshot {
        entt::entity entity{entt::null};
        ecs::map::MapHandle map{};
        uint64_t revision{};
        uint32_t id{},owner{};
    };
	bool RequestAltarUpgrade(entt::entity character, entt::entity npc, uint32_t prototype, std::function<void(bool)> done);

	namespace ObjectSystem
	{
		entt::entity Create(const TObject& data, uint32_t vid);
		bool IsValid(entt::entity object);
		uint32_t GetID(entt::entity object);
		uint32_t GetVID(entt::entity object);
		uint32_t GetVnum(entt::entity object);
		uint32_t GetGroup(entt::entity object);
		entt::entity GetLand(entt::entity object);
		entt::entity GetNPCEntity(entt::entity object);
		void Destroy(entt::entity object);
		bool Show(entt::entity object, int32_t mapIndex, int32_t x, int32_t y);
		void RegenNPC(entt::entity object);
		void ApplySpecialEffect(entt::entity object);
		void Reconstruct(entt::entity object, uint32_t vnum);
	}

	namespace LandSystem {
        bool IsValid(entt::entity land);
        bool IsDestroying(entt::entity land);
        std::optional<TLand> GetData(entt::entity land);
        std::optional<LandSnapshot> Capture(entt::entity land);
        bool Current(const LandSnapshot& snapshot,bool checkRevision=true);
        uint32_t GetID(entt::entity land);
        uint32_t GetOwner(entt::entity land);
        int32_t GetMapIndex(entt::entity land);
        void Destroy(entt::entity land);
        void PutData(entt::entity land,const TLand* data);
        void SetOwner(entt::entity land,uint32_t guild);
        void InsertObject(entt::entity land,entt::entity object);
        entt::entity FindObject(entt::entity land,uint32_t id);
        entt::entity FindObjectByVID(entt::entity land,uint32_t vid);
        entt::entity FindObjectByVnum(entt::entity land,uint32_t vnum);
        entt::entity FindObjectByGroup(entt::entity land,uint32_t group);
        entt::entity FindObjectByNPC(entt::entity land,entt::entity npc);
        void UnregisterObject(entt::entity land,entt::entity object);
        void DeleteObject(entt::entity land,uint32_t id);
        bool RequestCreateObject(entt::entity land,uint32_t vnum,int32_t map,int32_t x,int32_t y,float xr,float yr,float zr,bool checkAnother);
        std::optional<TPacketGDCreateObject> PrepareCreateObject(entt::entity land,uint32_t vnum,int32_t map,int32_t x,int32_t y,float xr,float yr,float zr,bool checkAnother);
        std::pair<uint32_t,uint32_t> ObjectRevision(entt::entity land);
        void RequestDeleteObject(entt::entity land,uint32_t id);
        void RequestDeleteObjectByVID(entt::entity land,uint32_t vid);
        void RequestUpdate(entt::entity land,uint32_t guild);
        void ClearLand(entt::entity land);
        bool RequestCreateWall(entt::entity land,int32_t map,float rotation);
        void RequestDeleteWall(entt::entity land);
        bool RequestCreateWallBlocks(entt::entity land,uint32_t vnum,int32_t map,char size,bool east,bool west,bool south,bool north);
        void RequestDeleteWallBlocks(entt::entity land,uint32_t vnum);
    }

	class CManager : public singleton<CManager>
	{
		public:
			CManager();
			virtual ~CManager();

			void	Destroy();

			void	FinalizeBoot();

			bool	LoadObjectProto(const TObjectProto * pProto, int size);
			TObjectProto * GetObjectProto(uint32_t dwVnum);

			bool	LoadLand(TLand * pTable);
			entt::entity FindLand(uint32_t dwID);
			entt::entity FindLand(int32_t lMapIndex, int32_t x, int32_t y);
			entt::entity FindLandByGuild(uint32_t GID);
			void	UpdateLand(TLand * pTable);

			bool	LoadObject(TObject * pTable, bool isBoot=false);
			void	DeleteObject(uint32_t dwID);
			void	UnregisterObject(entt::entity object);
			void UnregisterLand(entt::entity land);

			entt::entity FindObjectByVID(uint32_t dwVID);

			void	SendLandList(LPDESC d, int32_t lMapIndex);

			// LAND_CLEAR
			void	ClearLand(uint32_t dwLandID);
			void	ClearLandByGuildID(uint32_t dwGuildID);
			// END_LAND_CLEAR

		protected:
			std::vector<TObjectProto>		m_vec_kObjectProto;
			std::map<uint32_t, TObjectProto *>	m_map_pkObjectProto;

			std::map<uint32_t, entt::entity> m_map_pkLand;
			std::map<uint32_t, entt::entity> m_objectsByID;
			std::map<uint32_t, entt::entity> m_objectsByVID;
		private:
            void OnLandDestroy(entt::registry& actors,entt::entity land);
            entt::scoped_connection m_landDestroyConnection;
	};
}
