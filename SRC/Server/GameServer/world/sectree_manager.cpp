#include "stdafx.h"
#include "../ecs/ai/AIRuntimeHooks.hpp"
#include "../mission_pass/MissionPassEvents.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include <sstream>
#include <Base/targa.h>
#include "config.h"
#include "utils.h"
#include "sectree_manager.h"
#include "MapNativeAdapter.hpp"
#include "regen.h"
#include "lzo_manager.h"
#include "desc.h"
#include "desc_manager.h"
#include "char_interface.hpp"
#include "char_manager.h"
#include "../ecs/CharacterAccessors.hpp"
#include "../ecs/EntityFactory.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/components/spatial_components.hpp"
#include "buffer_manager.h"
#include "packet.h"
#include "start_position.h"
#include "dev_log.h"
#include <Core/Logging.hpp>
#include "Core/Logging.hpp"
#include "FileHandle.h"
#include "JsonFile.h"
#include "../ecs/systems/CombatSystem.hpp"

#include <nlohmann/json.hpp>
#include <vector>

uint16_t SECTREE_MANAGER::current_sectree_version = MAKEWORD(0, 3);

SECTREE_MANAGER::SECTREE_MANAGER()
{
}

SECTREE_MANAGER::~SECTREE_MANAGER() = default;

ecs::map::Bootstrap SECTREE_MANAGER::BootstrapOps() {
    return {mapRuntime_, MapNativeAdapter::Hooks()};
}

LPSECTREE_MAP SECTREE_MANAGER::GetMap(int32_t lMapIndex)
{
    return mapRuntime_.Resolve(mapRuntime_.Find(lMapIndex));
}

LPSECTREE SECTREE_MANAGER::Get(int32_t dwIndex, uint32_t package)
{
    // Resolve the sector directly. The compatibility map facade is not needed
    // for the hot character-membership path.
    return mapRuntime_.Lookup(dwIndex, package);
}

LPSECTREE SECTREE_MANAGER::Get(int32_t dwIndex, int32_t x, int32_t y)
{
	SECTREEID id;
	id.coord.x = x / SECTREE_SIZE;
	id.coord.y = y / SECTREE_SIZE;
	return Get(dwIndex, id.package);
}

// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
int SECTREE_MANAGER::LoadSettingFile(int32_t index, const char* filename, ecs::map::MapSettings& settings)
{
    settings = {}; settings.index = index;
    nlohmann::json doc;
    if (!JsonFile::Load(filename, doc)) return 0;
    if (!doc.contains("map_size") || !doc["map_size"].is_array() || doc["map_size"].size() < 2) return 0;
    auto& g = settings.geometry;
    g.cellScale = doc.value("cell_scale", 0);
    if (doc.contains("base_position") && doc["base_position"].is_array() && doc["base_position"].size() >= 2) {
        g.baseX = doc["base_position"][0].get<int32_t>(); g.baseY = doc["base_position"][1].get<int32_t>();
    }
    const int32_t cellsX = doc["map_size"][0].get<int32_t>();
    const int32_t cellsY = doc["map_size"][1].get<int32_t>();
    const int64_t unit = int64_t(g.cellScale) * 128;
    if (unit <= 0 || cellsX <= 0 || cellsY <= 0 ||
        cellsX > INT32_MAX / unit || cellsY > INT32_MAX / unit) return 0;
    const int64_t width = unit * cellsX, height = unit * cellsY;
    g.width = int32_t(width); g.height = int32_t(height);
    return ecs::map::Catalog::ValidGeometry(g) ? 1 : 0;
}

void SECTREE_MANAGER::LoadDungeon(int iIndex, const char * c_pszFileName)
{
	nlohmann::json doc;

	if (!JsonFile::Load(c_pszFileName, doc))
		return;

	if (!doc.contains("positions") || !doc.at("positions").is_array())
		return;

	int count = 0; // for debug

	for (const auto& entry : doc.at("positions"))
	{
		std::string position_name = entry.value("name", std::string());
		int32_t x = entry.value("x", 0);
		int32_t y = entry.value("y", 0);
		int32_t sx = entry.value("sx", 0);
		int32_t sy = entry.value("sy", 0);
		int32_t dir = entry.value("dir", 0);

		x -= sx;
		y -= sy;
		sx *= 2;
		sy *= 2;
		sx += x;
		sy += y;

		mapRuntime_.Metadata().AddArea(iIndex, position_name, {x, y, sx, sy, dir});

		count++;
	}

	LOG_TRACE("Dungeon Position Load [{:3}]{} count {}", iIndex, c_pszFileName, count);
}

bool SECTREE_MANAGER::LoadMapRegion(const char* filename, ecs::map::MapSettings& settings, const char* name)
{
    nlohmann::json doc;
    if (!JsonFile::Load(filename, doc)) return false;
    ecs::map::Definition definition;
    definition.index = settings.index; definition.name = name; definition.geometry = settings.geometry;
    const auto world = [](int32_t base, int32_t cells) -> int32_t {
        const int64_t value = int64_t(base) + int64_t(cells) * 100;
        if (value < INT32_MIN || value > INT32_MAX) throw std::invalid_argument("map spawn outside coordinate range");
        return int32_t(value);
    };
    int32_t x = 0, y = 0;
    if (doc.contains("spawn") && doc["spawn"].is_array() && doc["spawn"].size() >= 2) {
        x = doc["spawn"][0].get<int32_t>(); y = doc["spawn"][1].get<int32_t>();
    }
    auto& g = definition.geometry;
    g.spawnX = world(g.baseX, x); g.spawnY = world(g.baseY, y); g.spawnZ = 0;
    if (doc.contains("empire_spawn") && doc["empire_spawn"].is_array() && doc["empire_spawn"].size() >= 3) {
        definition.separateEmpireSpawns = true;
        for (size_t i = 0; i < 3; ++i) {
            const auto& spawn = doc["empire_spawn"][i];
            if (!spawn.is_array() || spawn.size() < 2) { definition.separateEmpireSpawns = false; break; }
            definition.empireSpawns[i] = {world(g.baseX, spawn[0].get<int32_t>()), world(g.baseY, spawn[1].get<int32_t>()), 0};
        }
    }
    settings.geometry = definition.geometry;
    return mapRuntime_.Metadata().Define(std::move(definition));
}

bool SECTREE_MANAGER::LoadAttribute(LPSECTREE_MAP pkMapSectree, const char * c_pszFileName, ecs::map::MapSettings & r_setting)
{
    // The raid exports the same blocked cells to Unity and the server. This
    // explicit little-endian byte grid avoids an editor dependency on LZO.
    if (r_setting.index == 430) {
        auto raw = auriga::OpenFile((std::string(c_pszFileName)+".raw").c_str(), "rb");
        char magic[4]{}; uint32_t width=0,height=0;
        if(!raw || fread(magic,1,4,raw.get())!=4 || memcmp(magic,"AER1",4)!=0 ||
           fread(&width,4,1,raw.get())!=1 || fread(&height,4,1,raw.get())!=1 || width!=2048 || height!=2560) {
            LOG_ERROR("ECLIPSE_ATTRIBUTE_INVALID {}", c_pszFileName); return false;
        }
        std::vector<uint8_t> grid(size_t(width)*height);
        if(fread(grid.data(),1,grid.size(),raw.get())!=grid.size())return false;
        constexpr int side=SECTREE_SIZE/CELL_SIZE;
        std::vector<uint32_t> page(side*side);
        for(uint32_t sy=0;sy<height/side;sy++)for(uint32_t sx=0;sx<width/side;sx++){
            SECTREEID id;id.coord.x=r_setting.geometry.baseX/SECTREE_SIZE+sx;id.coord.y=r_setting.geometry.baseY/SECTREE_SIZE+sy;
            auto* tree=pkMapSectree->Find(id.package);if(!tree)return false;
            for(int y=0;y<side;y++)for(int x=0;x<side;x++)page[y*side+x]=grid[(sy*side+y)*width+sx*side+x]?ATTR_BLOCK:0;
            tree->BindTerrain(page);
        }
        LOG_INFO("ECLIPSE_ATTRIBUTE_OK {}x{}",width,height);return true;
    }
	auriga::FilePtr fp = auriga::OpenFile(c_pszFileName, "rb");

	if (!fp)
	{
		LOG_ERROR("SECTREE_MANAGER::LoadAttribute : cannot open {}", c_pszFileName);
		return false;
	}

    int iWidth{}, iHeight{};
    if (fread(&iWidth, sizeof(int), 1, fp.get()) != 1 ||
        fread(&iHeight, sizeof(int), 1, fp.get()) != 1 || iWidth < 0 || iHeight < 0) return false;

	const size_t maxMemSize = LZOManager::instance().GetMaxCompressedSize(sizeof(uint32_t) * (SECTREE_SIZE / CELL_SIZE) * (SECTREE_SIZE / CELL_SIZE));

	unsigned int uiSize;
	lzo_uint uiDestSize;

	std::vector<uint8_t> abComp(maxMemSize);
	std::vector<uint32_t> attr((SECTREE_SIZE / CELL_SIZE) * (SECTREE_SIZE / CELL_SIZE));

	for (int y = 0; y < iHeight; ++y)
		for (int x = 0; x < iWidth; ++x)
		{
			SECTREEID id;
			id.coord.x = (r_setting.geometry.baseX / SECTREE_SIZE) + x;
			id.coord.y = (r_setting.geometry.baseY / SECTREE_SIZE) + y;

			LPSECTREE tree = pkMapSectree->Find(id.package);

			// SERVER_ATTR_LOAD_ERROR
			if (tree == nullptr)
			{
				LOG_ERROR("FATAL ERROR! LoadAttribute({}) - cannot find sectree(package={:x}, coord=({}, {}), map_index={}, map_base=({}, {}))", c_pszFileName, static_cast<uint32_t>(id.package), static_cast<int32_t>(id.coord.x), static_cast<int32_t>(id.coord.y), r_setting.index, r_setting.geometry.baseX, r_setting.geometry.baseY);
				LOG_ERROR("ERROR_ATTR_POS({}, {}) attr_size({}, {})", x, y, iWidth, iHeight);
				LOG_ERROR("CHECK! 'Setting.txt' and 'server_attr' MAP_SIZE!!");

				pkMapSectree->DumpAllToSysErr();
				abort();

				return false;
			}
			// END_OF_SERVER_ATTR_LOAD_ERROR

			if (tree->m_id.package != id.package)
			{
				LOG_ERROR("returned tree id mismatch! return {}, request {}", tree->m_id.package, id.package);
				return false;
			}

            if (fread(&uiSize, sizeof(uiSize), 1, fp.get()) != 1 || !uiSize || uiSize > abComp.size() ||
                fread(abComp.data(), 1, uiSize, fp.get()) != uiSize) return false;

			//LZOManager::instance().Decompress(abComp, uiSize, (uint8_t *) tree->GetAttributePointer(), &uiDestSize);
			uiDestSize = sizeof(uint32_t) * attr.size();
            if (!LZOManager::instance().Decompress(abComp.data(), uiSize, reinterpret_cast<uint8_t*>(attr.data()), &uiDestSize)) return false;

			if (uiDestSize != sizeof(uint32_t) * (SECTREE_SIZE / CELL_SIZE) * (SECTREE_SIZE / CELL_SIZE))
			{
				LOG_ERROR("SECTREE_MANAGER::LoadAttribte : {} : {} {} size mismatch! {}", c_pszFileName, static_cast<int32_t>(tree->m_id.coord.x), static_cast<int32_t>(tree->m_id.coord.y), uiDestSize);
				return false;
			}

            tree->BindTerrain(attr);
		}

	return true;
}

int SECTREE_MANAGER::Build(const char * c_pszListFileName, const char* c_pszMapBasePath)
{
    ecs::map::queries::RequireMutable();
	if (true == test_server)
	{
		LOG_INFO("[BUILD] Build {} {} ", c_pszListFileName, c_pszMapBasePath);
	}

	nlohmann::json doc;

	if (!JsonFile::Load(c_pszListFileName, doc))
		return 0;

	if (!doc.contains("maps") || !doc.at("maps").is_array())
	{
		LOG_ERROR("cannot parse map index: {}", c_pszListFileName);
		return 0;
	}

	char szFilename[256];

	for (const auto& entry : doc.at("maps"))
	{
		int iIndex = entry.value("index", 0);
		std::string mapName = entry.value("name", std::string());

		if (mapName.empty())
			continue;

		const char* szMapName = mapName.c_str();

		snprintf(szFilename, sizeof(szFilename), "%s/%s/setting.json", c_pszMapBasePath, szMapName);

		ecs::map::MapSettings setting;
		setting.index = iIndex;

		if (!LoadSettingFile(iIndex, szFilename, setting))
		{
			LOG_ERROR("can't load file {} in LoadSettingFile", szFilename);
			return 0;
		}

		snprintf(szFilename, sizeof(szFilename), "%s/%s/town.json", c_pszMapBasePath, szMapName);

		if (!LoadMapRegion(szFilename, setting, szMapName))
		{
			LOG_ERROR("can't load file {} in LoadMapRegion", szFilename);
			return 0;
		}

		if (true == test_server)
			LOG_INFO("[BUILD] Build {} {} {} ", c_pszMapBasePath, szMapName, iIndex);

		if (map_allow_find(iIndex))
		{
			const auto created = BootstrapOps().Create(iIndex, iIndex, setting.geometry);
            LPSECTREE_MAP pkMapSectree = created ? mapRuntime_.Resolve(created.map) : nullptr;
			LOG_INFO("[BUILD] Build {} {} [w/h {} {}, base {} {}]", c_pszListFileName, c_pszMapBasePath, setting.geometry.width, setting.geometry.height, setting.geometry.baseX, setting.geometry.baseY);
            if (!pkMapSectree) {
                LOG_ERROR("Duplicate or invalid map index {}", iIndex);
                return 0;
            }

			snprintf(szFilename, sizeof(szFilename), "%s/%s/server_attr", c_pszMapBasePath, szMapName);
			if (!LoadAttribute(pkMapSectree, szFilename, setting)) {
                ecs::map::lifecycle::Drain(mapRuntime_, MembershipOps(), created.map);
                BootstrapOps().Retire(created.map);
                LOG_ERROR("Map terrain load failed {}", iIndex);
                return 0;
            }

			snprintf(szFilename, sizeof(szFilename), "%s/%s/regen.json", c_pszMapBasePath, szMapName);
			regen_load(szFilename, setting.index, setting.geometry.baseX, setting.geometry.baseY);

			snprintf(szFilename, sizeof(szFilename), "%s/%s/npc.json", c_pszMapBasePath, szMapName);
			regen_load(szFilename, setting.index, setting.geometry.baseX, setting.geometry.baseY);

			snprintf(szFilename, sizeof(szFilename), "%s/%s/boss.json", c_pszMapBasePath, szMapName);
#ifdef ENABLE_ATLAS_BOSS
			regen_load(szFilename, setting.index, setting.geometry.baseX, setting.geometry.baseY, true);
#else
			regen_load(szFilename, setting.index, setting.geometry.baseX, setting.geometry.baseY);
#endif

			snprintf(szFilename, sizeof(szFilename), "%s/%s/stone.json", c_pszMapBasePath, szMapName);
			regen_load(szFilename, setting.index, setting.geometry.baseX, setting.geometry.baseY);

			snprintf(szFilename, sizeof(szFilename), "%s/%s/dungeon.json", c_pszMapBasePath, szMapName);
			LoadDungeon(iIndex, szFilename);

		}
	}

	return 1;
}

bool SECTREE_MANAGER::IsMovablePosition(int32_t lMapIndex, int32_t x, int32_t y)
{
    return TerrainOps().Movable(lMapIndex, x, y, ATTR_BLOCK | ATTR_OBJECT);
}

bool SECTREE_MANAGER::GetMovablePosition(int32_t lMapIndex, int32_t x, int32_t y, PIXEL_POSITION & pos)
{
	int i = 0;

	do
	{
		int32_t dx = x + aArroundCoords[i].x;
		int32_t dy = y + aArroundCoords[i].y;

		LPSECTREE tree = SECTREE_MANAGER::instance().Get(lMapIndex, dx, dy);

		if (!tree)
			continue;

		if (!tree->IsAttr(dx, dy, ATTR_BLOCK | ATTR_OBJECT))
		{
			pos.x = dx;
			pos.y = dy;
			return true;
		}
	} while (++i < ARROUND_COORD_MAX_NUM);

	pos.x = x;
	pos.y = y;
	return false;
}

bool SECTREE_MANAGER::GetValidLocation(int32_t lMapIndex, int32_t x, int32_t y, int32_t& r_lValidMapIndex, PIXEL_POSITION & r_pos, uint8_t empire)
{
	LPSECTREE_MAP pkSectreeMap = GetMap(lMapIndex);

	if (!pkSectreeMap)
	{
		if (lMapIndex >= 10000)
		{
/*			int32_t m = lMapIndex / 10000;
			if (m == 216)
			{
				if (mapRuntime_.Metadata().Recall(m, empire, r_pos))
				{
					r_lValidMapIndex = m;
					return true;
				}
				else
					return false;
			}*/
			return GetValidLocation(lMapIndex / 10000, x, y, r_lValidMapIndex, r_pos);
		}
		else
		{
			LOG_ERROR("cannot find sectree_map by map index {}", lMapIndex);
			return false;
		}
	}

	int32_t lRealMapIndex = lMapIndex;

	if (lRealMapIndex >= 10000)
		lRealMapIndex = lRealMapIndex / 10000;

    if (mapRuntime_.Metadata().Region(lRealMapIndex)) {
        if (!pkSectreeMap->Find(x, y)) return false;
        r_lValidMapIndex = lMapIndex; r_pos.x = x; r_pos.y = y; return true;
    }

	LOG_ERROR("invalid location (map index {} {} x {})", lRealMapIndex, x, y);
	return false;
}

bool SECTREE_MANAGER::GetRandomLocation(int32_t lMapIndex, PIXEL_POSITION & r_pos, uint32_t dwCurrentX, uint32_t dwCurrentY, int iMaxDistance)
{
	LPSECTREE_MAP pkSectreeMap = GetMap(lMapIndex);

	if (!pkSectreeMap)
		return false;

	uint32_t x, y;

    const auto* region = mapRuntime_.Metadata().Region(lMapIndex);
    if (region) {
		int i = 0;

		while (i++ < 100)
		{
			x = number(region->MinX() + 50, region->MaxX() - 50);
			y = number(region->MinY() + 50, region->MaxY() - 50);

			if (iMaxDistance != 0)
			{
				int d;

				d = abs((float)dwCurrentX - x);

				if (d > iMaxDistance)
				{
					if (x < dwCurrentX)
						x = dwCurrentX - iMaxDistance;
					else
						x = dwCurrentX + iMaxDistance;
				}

				d = abs((float)dwCurrentY - y);

				if (d > iMaxDistance)
				{
					if (y < dwCurrentY)
						y = dwCurrentY - iMaxDistance;
					else
						y = dwCurrentY + iMaxDistance;
				}
			}

			LPSECTREE tree = pkSectreeMap->Find(x, y);

			if (!tree)
				continue;

			if (tree->IsAttr(x, y, ATTR_BLOCK | ATTR_OBJECT))
				continue;

			r_pos.x = x;
			r_pos.y = y;
			return true;
		}
	}

	return false;
}

int32_t SECTREE_MANAGER::CreatePrivateMap(int32_t index)
{
    const int capacity = (index == 107 || index == 108 || index == 109) ? (test_server ? 1 : 51) : 10000;
    const auto created = BootstrapOps().Clone(mapRuntime_.Find(index), capacity);
    if (!created) return 0;
    LOG_INFO("PRIVATE_MAP: {} created (original {})", created.index, index);
    AurigaMissionPass::Events::Reset(created.index);
    return created.index;
}

void SECTREE_MANAGER::DestroyPrivateMap(int32_t index)
{
    if (index < 10000) return;
    const auto map = mapRuntime_.Find(index);
    if (!ecs::map::lifecycle::Drain(mapRuntime_, MembershipOps(), map)) return;
    AurigaMissionPass::Events::Reset(index);
#ifdef ENABLE_DUNGEON_BUGFIXES
    constexpr bool recycle = true;
#else
    constexpr bool recycle = false;
#endif
    BootstrapOps().Retire(map, recycle);
    LOG_INFO("PRIVATE_MAP: {} destroyed", index);
}

class FRemoveIfAttr
{
	public:
		FRemoveIfAttr(LPSECTREE pkTree, uint32_t dwAttr) : m_pkTree(pkTree), m_dwCheckAttr(dwAttr)
		{
		}

		void operator () (entt::entity entity)
		{
			if (!m_pkTree->IsAttr(ecs::PlayerRuntime::GetX(entity), ecs::PlayerRuntime::GetY(entity), m_dwCheckAttr))
				return;


			if (const auto* kind = g_registry.try_get<ecs::SpatialKindTag>(entity);
                kind && kind->kind == ecs::SpatialKind::Character)
			{
				const entt::entity chEntity = entity;


				if ((ecs::PlayerRuntime::IsPC(chEntity)))
				{
					PIXEL_POSITION pos;

					if (SECTREE_MANAGER::instance().MapRuntime().Metadata().Recall(ecs::PlayerRuntime::GetMapIndex(chEntity), ecs::PlayerRuntime::GetEmpire(chEntity), pos))
						ecs::MovementSystem::WarpSet(chEntity, pos.x, pos.y);
					else
						ecs::MovementSystem::WarpSet(chEntity, EMPIRE_START_X(ecs::PlayerRuntime::GetEmpire(chEntity)), EMPIRE_START_Y(ecs::PlayerRuntime::GetEmpire(chEntity)));
				}
				else
					CombatSystem::Dead(chEntity);
			}
		}

		LPSECTREE m_pkTree;
		uint32_t m_dwCheckAttr;
};

bool SECTREE_MANAGER::ForAttrRegionCell(int32_t lMapIndex, int32_t lCX, int32_t lCY, uint32_t dwAttr, EAttrRegionMode mode )
{
	SECTREEID id;

	id.coord.x = lCX / (SECTREE_SIZE / CELL_SIZE);
	id.coord.y = lCY / (SECTREE_SIZE / CELL_SIZE);

	int32_t lTreeCX = id.coord.x * (SECTREE_SIZE / CELL_SIZE);
	int32_t lTreeCY = id.coord.y * (SECTREE_SIZE / CELL_SIZE);

	LPSECTREE pSec = Get( lMapIndex, id.package );
	if ( !pSec )
		return false;

	switch (mode)
	{
		case ATTR_REGION_MODE_SET:
			pSec->SetAttribute( lCX - lTreeCX, lCY - lTreeCY, dwAttr );
			break;

		case ATTR_REGION_MODE_REMOVE:
			pSec->RemoveAttribute( lCX - lTreeCX, lCY - lTreeCY, dwAttr );
			break;

		case ATTR_REGION_MODE_CHECK:
			if ( pSec->IsAttr( lCX * CELL_SIZE, lCY * CELL_SIZE, ATTR_OBJECT ) )
				return true;
			break;

		default:
			LOG_ERROR("Unknown region mode {}", mode);
			break;
	}

	return false;
}

bool SECTREE_MANAGER::ForAttrRegionRightAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode )
{
	if (1 == lRotate/90 || 3 == lRotate/90)
	{
		for (int x = 0; x < lCH; ++x)
			for (int y = 0; y < lCW; ++y)
			{
				if ( ForAttrRegionCell( lMapIndex, lCX + x, lCY + y, dwAttr, mode ) )
					return true;
			}
	}
	if (0 == lRotate/90 || 2 == lRotate/90)
	{
		for (int x = 0; x < lCW; ++x)
			for (int y = 0; y < lCH; ++y)
			{
				if ( ForAttrRegionCell( lMapIndex, lCX + x, lCY + y, dwAttr, mode) )
					return true;
			}
	}

	return mode == ATTR_REGION_MODE_CHECK ? false : true;
}

#define min( l, r )	((l) < (r) ? (l) : (r))
#define max( l, r )	((l) < (r) ? (r) : (l))

bool SECTREE_MANAGER::ForAttrRegionFreeAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode )
{
	float fx1 = (-lCW/2) * sinf(float(lRotate)/180.0f*3.14f) + (-lCH/2) * cosf(float(lRotate)/180.0f*3.14f);
	float fy1 = (-lCW/2) * cosf(float(lRotate)/180.0f*3.14f) - (-lCH/2) * sinf(float(lRotate)/180.0f*3.14f);

	float fx2 = (+lCW/2) * sinf(float(lRotate)/180.0f*3.14f) + (-lCH/2) * cosf(float(lRotate)/180.0f*3.14f);
	float fy2 = (+lCW/2) * cosf(float(lRotate)/180.0f*3.14f) - (-lCH/2) * sinf(float(lRotate)/180.0f*3.14f);

	float fx3 = (-lCW/2) * sinf(float(lRotate)/180.0f*3.14f) + (+lCH/2) * cosf(float(lRotate)/180.0f*3.14f);
	float fy3 = (-lCW/2) * cosf(float(lRotate)/180.0f*3.14f) - (+lCH/2) * sinf(float(lRotate)/180.0f*3.14f);

	float fx4 = (+lCW/2) * sinf(float(lRotate)/180.0f*3.14f) + (+lCH/2) * cosf(float(lRotate)/180.0f*3.14f);
	float fy4 = (+lCW/2) * cosf(float(lRotate)/180.0f*3.14f) - (+lCH/2) * sinf(float(lRotate)/180.0f*3.14f);

	float fdx1 = fx2 - fx1;
	float fdy1 = fy2 - fy1;
	float fdx2 = fx1 - fx3;
	float fdy2 = fy1 - fy3;

	if (0 == fdx1 || 0 == fdx2)
	{
		LOG_ERROR("SECTREE_MANAGER::ForAttrRegion - Unhandled exception. MapIndex: {}", lMapIndex);
		return false;
	}

	float fTilt1 = float(fdy1) / float(fdx1);
	float fTilt2 = float(fdy2) / float(fdx2);
	float fb1 = fy1 - fTilt1*fx1;
	float fb2 = fy1 - fTilt2*fx1;
	float fb3 = fy4 - fTilt1*fx4;
	float fb4 = fy4 - fTilt2*fx4;

	float fxMin = min(fx1, min(fx2, min(fx3, fx4)));
	float fxMax = max(fx1, max(fx2, max(fx3, fx4)));
	for (int i = int(fxMin); i < int(fxMax); ++i)
	{
		float fyValue1 = fTilt1*i + min(fb1, fb3);
		float fyValue2 = fTilt2*i + min(fb2, fb4);

		float fyValue3 = fTilt1*i + max(fb1, fb3);
		float fyValue4 = fTilt2*i + max(fb2, fb4);

		float fMinValue;
		float fMaxValue;
		if (abs(int(fyValue1)) < abs(int(fyValue2)))
			fMaxValue = fyValue1;
		else
			fMaxValue = fyValue2;
		if (abs(int(fyValue3)) < abs(int(fyValue4)))
			fMinValue = fyValue3;
		else
			fMinValue = fyValue4;

		for (int j = int(min(fMinValue, fMaxValue)); j < int(max(fMinValue, fMaxValue)); ++j) {
			if ( ForAttrRegionCell( lMapIndex, lCX + (lCW / 2) + i, lCY + (lCH / 2) + j, dwAttr, mode ) )
				return true;
		}
	}

	return mode == ATTR_REGION_MODE_CHECK ? false : true;
}

bool SECTREE_MANAGER::ForAttrRegion(int32_t lMapIndex, int32_t lStartX, int32_t lStartY, int32_t lEndX, int32_t lEndY, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode)
{
	LPSECTREE_MAP pkMapSectree = GetMap(lMapIndex);

	if (!pkMapSectree)
	{
		LOG_ERROR("Cannot find SECTREE_MAP by map index {}", lMapIndex);
		return mode == ATTR_REGION_MODE_CHECK ? true : false;
	}

	//
	//

	lStartX	-= lStartX % CELL_SIZE;
	lStartY	-= lStartY % CELL_SIZE;
	lEndX	+= lEndX % CELL_SIZE;
	lEndY	+= lEndY % CELL_SIZE;

	//
	//

	int32_t lCX = lStartX / CELL_SIZE;
	int32_t lCY = lStartY / CELL_SIZE;
	int32_t lCW = (lEndX - lStartX) / CELL_SIZE;
	int32_t lCH = (lEndY - lStartY) / CELL_SIZE;

	LOG_INFO("ForAttrRegion {} {} ~ {} {}", lStartX, lStartY, lEndX, lEndY);

	lRotate = lRotate % 360;

	if (0 == lRotate % 90)
		return ForAttrRegionRightAngle( lMapIndex, lCX, lCY, lCW, lCH, lRotate, dwAttr, mode );

	return ForAttrRegionFreeAngle( lMapIndex, lCX, lCY, lCW, lCH, lRotate, dwAttr, mode );
}

bool SECTREE_MANAGER::SaveAttributeToImage(int32_t lMapIndex, const char * c_pszFileName, LPSECTREE_MAP pMapSrc)
{
	LPSECTREE_MAP pMap = SECTREE_MANAGER::GetMap(lMapIndex);

	if (!pMap)
	{
		if (pMapSrc)
			pMap = pMapSrc;
		else
		{
			LOG_ERROR("cannot find sectree_map {}", lMapIndex);
			return false;
		}
	}

	int iMapHeight = pMap->Geometry().height / 128 / 200;
	int iMapWidth = pMap->Geometry().width / 128 / 200;

	if (iMapHeight < 0 || iMapWidth < 0)
	{
		LOG_ERROR("map size error w {} h {}", iMapWidth, iMapHeight);
		return false;
	}

	LOG_INFO("SaveAttributeToImage w {} h {} file {}", iMapWidth, iMapHeight, c_pszFileName);

	CTargaImage image;

	image.Create(512 * iMapWidth, 512 * iMapHeight);

	LOG_INFO("1");

	uint32_t * pdwDest = (uint32_t *) image.GetBasePointer();

	int pixels = 0;
	int x, x2;
	int y, y2;

	LOG_INFO("2 {}", static_cast<const void*>(pdwDest));

	uint32_t * pdwLine = new uint32_t[SECTREE_SIZE / CELL_SIZE];

	for (y = 0; y < 4 * iMapHeight; ++y)
	{
		for (y2 = 0; y2 < SECTREE_SIZE / CELL_SIZE; ++y2)
		{
			for (x = 0; x < 4 * iMapWidth; ++x)
			{
				SECTREEID id;

				id.coord.x = x + pMap->Geometry().baseX / SECTREE_SIZE;
				id.coord.y = y + pMap->Geometry().baseY / SECTREE_SIZE;

				LPSECTREE pSec = pMap->Find(id.package);

				if (!pSec)
				{
					LOG_ERROR("cannot get sectree for {} {} {} {}", static_cast<int32_t>(id.coord.x), static_cast<int32_t>(id.coord.y), pMap->Geometry().baseX, pMap->Geometry().baseY);
					continue;
				}

                const auto* page = pSec->GetAttributePtr();
                if (!page || !page->CopyRow(y2, {pdwLine, SECTREE_SIZE / CELL_SIZE})) continue;

				if (!pdwLine)
				{
					LOG_ERROR("cannot get attribute line pointer");
					delete[] pdwLine;
					continue;
				}

				for (x2 = 0; x2 < SECTREE_SIZE / CELL_SIZE; ++x2)
				{
					uint32_t dwColor;

					if (IS_SET(pdwLine[x2], ATTR_WATER))
						dwColor = 0xff0000ff;
					else if (IS_SET(pdwLine[x2], ATTR_BANPK))
						dwColor = 0xff00ff00;
					else if (IS_SET(pdwLine[x2], ATTR_BLOCK))
						dwColor = 0xffff0000;
					else
						dwColor = 0xffffffff;

					*(pdwDest++) = dwColor;
					pixels++;
				}
			}
		}
	}

	delete[] pdwLine;
	LOG_INFO("3");

	if (image.Save(c_pszFileName))
	{
		LOG_INFO("SECTREE: map {} attribute saved to {} ({} bytes)", lMapIndex, c_pszFileName, pixels);
		return true;
	}
	else
	{
		LOG_ERROR("cannot save file, map_index {} filename {}", lMapIndex, c_pszFileName);
		return false;
	}
}

struct FPurgeMonsters
{
	void operator() (entt::entity character)
	{
		if (!ecs::IsCharacter(character))
			return;

#ifdef __NEWPET_SYSTEM__
		if (ecs::PlayerRuntime::GetCharType(character) == CHAR_TYPE_MONSTER && !ecs::PlayerRuntime::IsPet(character) && !ecs::PlayerRuntime::IsNewPet(character))
#else
		if (ecs::PlayerRuntime::GetCharType(character) == CHAR_TYPE_MONSTER && !ecs::PlayerRuntime::IsPet(character))
#endif
		{
			CHARACTER_MANAGER::instance().DestroyCharacter(character);
		}
	}
};

void SECTREE_MANAGER::PurgeMonstersInMap(int32_t lMapIndex)
{
	LPSECTREE_MAP sectree = SECTREE_MANAGER::instance().GetMap(lMapIndex);

	if ( sectree != nullptr)
	{
		struct FPurgeMonsters f;

		sectree->for_each( f );
	}
}

struct FPurgeStones
{
	void operator() (entt::entity character)
	{
		if (!ecs::IsCharacter(character))
			return;

		if ( ecs::PlayerRuntime::IsStone(character) == true )
		{
			CHARACTER_MANAGER::instance().DestroyCharacter(character);
		}
	}
};

void SECTREE_MANAGER::PurgeStonesInMap(int32_t lMapIndex)
{
	LPSECTREE_MAP sectree = SECTREE_MANAGER::instance().GetMap(lMapIndex);

	if ( sectree != nullptr)
	{
		struct FPurgeStones f;

		sectree->for_each( f );
	}
}

struct FPurgeNPCs
{
	void operator() (entt::entity character)
	{
		if (!ecs::IsCharacter(character))
			return;


#ifdef __NEWPET_SYSTEM__
		if (ecs::PlayerRuntime::IsNPC(character) == true && !ecs::PlayerRuntime::IsPet(character) && !ecs::PlayerRuntime::IsNewPet(character))
#else
		if ( ecs::PlayerRuntime::IsNPC(character) == true && !ecs::PlayerRuntime::IsPet(character))
#endif
		{
			CHARACTER_MANAGER::instance().DestroyCharacter(character);
		}
	}
};

void SECTREE_MANAGER::PurgeNPCsInMap(int32_t lMapIndex)
{
	LPSECTREE_MAP sectree = SECTREE_MANAGER::instance().GetMap(lMapIndex);

	if ( sectree != nullptr)
	{
		struct FPurgeNPCs f;

		sectree->for_each( f );
	}
}

struct FCountMonsters
{
	std::map<entt::entity, entt::entity> m_map_Monsters;

	void operator() (entt::entity character)
	{
		if (!ecs::IsCharacter(character))
			return;

		if (ecs::PlayerRuntime::GetCharType(character) == CHAR_TYPE_MONSTER)
		{
			if (character != entt::null) m_map_Monsters[character] = character;
		}
	}
};



size_t SECTREE_MANAGER::GetMonsterCountInMap(int32_t lMapIndex)
{
	LPSECTREE_MAP sectree = SECTREE_MANAGER::instance().GetMap(lMapIndex);

	if ( sectree != nullptr)
	{
		struct FCountMonsters f;

		sectree->for_each( f );

		return f.m_map_Monsters.size();
	}

	return 0;
}

struct FCountSpecifiedMonster
{
	uint32_t SpecifiedVnum;
	size_t cnt;

	FCountSpecifiedMonster(uint32_t id)
		: SpecifiedVnum(id), cnt(0)
	{}

	void operator() (entt::entity character)
	{
		if (!ecs::IsCharacter(character))
			return;

		if (true == ecs::PlayerRuntime::IsStone(character))
		{
			const TMobTable* mobTable =
				ecs::PlayerRuntime::GetMobTable(character);
			if (mobTable && mobTable->dwVnum == SpecifiedVnum)
				cnt++;
		}
	}
};

size_t SECTREE_MANAGER::GetMonsterCountInMap(int32_t lMapIndex, uint32_t dwVnum)
{
	LPSECTREE_MAP sectree = SECTREE_MANAGER::instance().GetMap(lMapIndex);

	if (nullptr != sectree)
	{
		struct FCountSpecifiedMonster f(dwVnum);
		sectree->for_each( f );
		return f.cnt;
	}

	return 0;
}


