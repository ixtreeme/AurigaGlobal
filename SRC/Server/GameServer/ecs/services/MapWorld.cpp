#include "stdafx.h"
#include "../SpatialHelpers.hpp"
#include "../ai/AIRuntimeHooks.hpp"
#include "../../mission_pass/MissionPassEvents.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../systems/MovementSystem.hpp"
#include "../AIHelpers.hpp"
#include <sstream>
#include <Base/targa.h>
#include "config.h"
#include "utils.h"
#include "MapWorld.hpp"
#include "MapWorldHooks.hpp"
#include "regen.h"
#include "lzo_manager.h"
#include "desc.h"
#include "desc_manager.h"
#include "char_interface.hpp"
#include "char_manager.h"
#include "../CharacterAccessors.hpp"
#include "../EntityFactory.hpp"
#include "../Registry.hpp"
#include "../components/spatial_components.hpp"
#include "buffer_manager.h"
#include "packet.h"
#include "start_position.h"
#include "dev_log.h"
#include <Core/Logging.hpp>
#include "Core/Logging.hpp"
#include "FileHandle.h"
#include "JsonFile.h"
#include "../systems/CombatSystem.hpp"
#include "../systems/VisibilitySystem.hpp"
#include "SpatialService.hpp"
#include "../components/identity_components.hpp"
#include "../components/ai_components.hpp"

#include <nlohmann/json.hpp>
#include <vector>

uint16_t ecs::MapWorld::current_sectree_version = MAKEWORD(0, 3);

ecs::MapWorld::MapWorld()
{
    MembershipOps().Configure(MapGameplayHooks());
    spawnOriginConnection_ = g_registry.on_destroy<ecs::RegenOrigin>().connect<&MapWorld::SpawnOriginDestroyed>(*this);
}

ecs::MapWorld::~MapWorld() = default;

void ecs::MapWorld::SpawnOriginDestroyed(entt::registry& actors, entt::entity actor) {
    const auto origin = actors.get<ecs::RegenOrigin>(actor).regen;
    spawnRuntime_.ConfirmLink(origin, actor);
    spawnRuntime_.Release(origin);
}

// -----------------------------------------------------------------------------
// -----------------------------------------------------------------------------
int ecs::MapWorld::LoadSettingFile(int32_t index, const char* filename, ecs::map::MapSettings& settings)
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

void ecs::MapWorld::LoadDungeon(int iIndex, const char * c_pszFileName)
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

bool ecs::MapWorld::LoadMapRegion(const char* filename, ecs::map::MapSettings& settings, const char* name)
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

bool ecs::MapWorld::LoadAttribute(ecs::map::MapHandle map, const char * c_pszFileName, ecs::map::MapSettings & r_setting)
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
            const auto tree=mapRuntime_.Sector(map,id.package);if(!tree)return false;
            for(int y=0;y<side;y++)for(int x=0;x<side;x++)page[y*side+x]=grid[(sy*side+y)*width+sx*side+x]?ATTR_BLOCK:0;
            if(!TerrainOps().Bind(tree,page))return false;
        }
        LOG_INFO("ECLIPSE_ATTRIBUTE_OK {}x{}",width,height);return true;
    }
	auriga::FilePtr fp = auriga::OpenFile(c_pszFileName, "rb");

	if (!fp)
	{
		LOG_ERROR("ecs::MapWorld::LoadAttribute : cannot open {}", c_pszFileName);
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

			const auto tree = mapRuntime_.Sector(map, id.package);

			// SERVER_ATTR_LOAD_ERROR
			if (!tree)
			{
				LOG_ERROR("FATAL ERROR! LoadAttribute({}) - cannot find sectree(package={:x}, coord=({}, {}), map_index={}, map_base=({}, {}))", c_pszFileName, static_cast<uint32_t>(id.package), static_cast<int32_t>(id.coord.x), static_cast<int32_t>(id.coord.y), r_setting.index, r_setting.geometry.baseX, r_setting.geometry.baseY);
				LOG_ERROR("ERROR_ATTR_POS({}, {}) attr_size({}, {})", x, y, iWidth, iHeight);
				LOG_ERROR("CHECK! 'Setting.txt' and 'server_attr' MAP_SIZE!!");

				// Invalid terrain is rejected by the caller and the published map is retired.


				return false;
			}
			// END_OF_SERVER_ATTR_LOAD_ERROR

            if (fread(&uiSize, sizeof(uiSize), 1, fp.get()) != 1 || !uiSize || uiSize > abComp.size() ||
                fread(abComp.data(), 1, uiSize, fp.get()) != uiSize) return false;

			//LZOManager::instance().Decompress(abComp, uiSize, (uint8_t *) tree->GetAttributePointer(), &uiDestSize);
			uiDestSize = sizeof(uint32_t) * attr.size();
            if (!LZOManager::instance().Decompress(abComp.data(), uiSize, reinterpret_cast<uint8_t*>(attr.data()), &uiDestSize)) return false;

			if (uiDestSize != sizeof(uint32_t) * (SECTREE_SIZE / CELL_SIZE) * (SECTREE_SIZE / CELL_SIZE))
			{
				LOG_ERROR("ecs::MapWorld::LoadAttribte : {} : {} {} size mismatch! {}", c_pszFileName, static_cast<int32_t>(id.coord.x), static_cast<int32_t>(id.coord.y), uiDestSize);
				return false;
			}

            if (!TerrainOps().Bind(tree, attr)) return false;
		}

	return true;
}

int ecs::MapWorld::Build(const char * c_pszListFileName, const char* c_pszMapBasePath)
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
			const auto created = ecs::map::Bootstrap(mapRuntime_).Create(iIndex, iIndex, setting.geometry);
            const auto pkMapSectree = created.map;
			LOG_INFO("[BUILD] Build {} {} [w/h {} {}, base {} {}]", c_pszListFileName, c_pszMapBasePath, setting.geometry.width, setting.geometry.height, setting.geometry.baseX, setting.geometry.baseY);
            if (!pkMapSectree) {
                LOG_ERROR("Duplicate or invalid map index {}", iIndex);
                return 0;
            }

			snprintf(szFilename, sizeof(szFilename), "%s/%s/server_attr", c_pszMapBasePath, szMapName);
			if (!LoadAttribute(created.map, szFilename, setting)) {
                ecs::map::lifecycle::Drain(mapRuntime_, MembershipOps(), created.map);
                ecs::map::Bootstrap(mapRuntime_).Retire(created.map);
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

    LOG_INFO("MAP_WORLD_ECS_ONLY=true maps={} sectors={}", mapRuntime_.MapCount(), mapRuntime_.SectorCount());
	return 1;
}

bool ecs::MapWorld::IsMovablePosition(int32_t lMapIndex, int32_t x, int32_t y)
{
    return TerrainOps().Movable(lMapIndex, x, y, ATTR_BLOCK | ATTR_OBJECT);
}

bool ecs::MapWorld::GetMovablePosition(int32_t lMapIndex, int32_t x, int32_t y, PIXEL_POSITION & pos)
{
	int i = 0;

	do
	{
		int32_t dx = x + aArroundCoords[i].x;
		int32_t dy = y + aArroundCoords[i].y;

		const auto tree = SectorAt(lMapIndex, dx, dy);

		if (!tree)
			continue;

		if (!(TerrainOps().Get(tree, dx, dy) & (ATTR_BLOCK | ATTR_OBJECT)))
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

bool ecs::MapWorld::GetValidLocation(int32_t lMapIndex, int32_t x, int32_t y, int32_t& r_lValidMapIndex, PIXEL_POSITION & r_pos, uint8_t empire)
{
	const auto pkSectreeMap = mapRuntime_.Find(lMapIndex);
    // Login coordinates are world positions. Signed division would otherwise
    // turn -1..-6399 into sector zero after retiring the unsigned facade lookup.
    if (x < 0 || y < 0) return false;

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
        if (!mapRuntime_.Sector(pkSectreeMap, ecs::map::SectorPackageAt(x, y))) return false;
        r_lValidMapIndex = lMapIndex; r_pos.x = x; r_pos.y = y; return true;
    }

	LOG_ERROR("invalid location (map index {} {} x {})", lRealMapIndex, x, y);
	return false;
}

bool ecs::MapWorld::GetRandomLocation(int32_t lMapIndex, PIXEL_POSITION & r_pos, uint32_t dwCurrentX, uint32_t dwCurrentY, int iMaxDistance)
{
	const auto pkSectreeMap = mapRuntime_.Find(lMapIndex);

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

			const auto tree = mapRuntime_.Sector(pkSectreeMap, ecs::map::SectorPackageAt(x, y));

			if (!tree)
				continue;

			if ((TerrainOps().Get(tree, x, y) & (ATTR_BLOCK | ATTR_OBJECT)))
				continue;

			r_pos.x = x;
			r_pos.y = y;
			return true;
		}
	}

	return false;
}

bool ecs::MapWorld::ForAttrRegionCell(int32_t lMapIndex, int32_t lCX, int32_t lCY, uint32_t dwAttr, EAttrRegionMode mode )
{
	SECTREEID id;

	id.coord.x = lCX / (SECTREE_SIZE / CELL_SIZE);
	id.coord.y = lCY / (SECTREE_SIZE / CELL_SIZE);

	int32_t lTreeCX = id.coord.x * (SECTREE_SIZE / CELL_SIZE);
	int32_t lTreeCY = id.coord.y * (SECTREE_SIZE / CELL_SIZE);

	const auto pSec = mapRuntime_.Sector(mapRuntime_.Find(lMapIndex), id.package);
	if ( !pSec )
		return false;

	switch (mode)
	{
		case ATTR_REGION_MODE_SET:
			TerrainOps().Set(pSec, lCX - lTreeCX, lCY - lTreeCY, dwAttr );
			break;

		case ATTR_REGION_MODE_REMOVE:
			TerrainOps().Remove(pSec, lCX - lTreeCX, lCY - lTreeCY, dwAttr );
			break;

		case ATTR_REGION_MODE_CHECK:
			if ( (TerrainOps().Get(pSec, lCX * CELL_SIZE, lCY * CELL_SIZE) & ATTR_OBJECT) )
				return true;
			break;

		default:
			LOG_ERROR("Unknown region mode {}", mode);
			break;
	}

	return false;
}

bool ecs::MapWorld::ForAttrRegionRightAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode )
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

bool ecs::MapWorld::ForAttrRegionFreeAngle(int32_t lMapIndex, int32_t lCX, int32_t lCY, int32_t lCW, int32_t lCH, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode )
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
		LOG_ERROR("ecs::MapWorld::ForAttrRegion - Unhandled exception. MapIndex: {}", lMapIndex);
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

bool ecs::MapWorld::ForAttrRegion(int32_t lMapIndex, int32_t lStartX, int32_t lStartY, int32_t lEndX, int32_t lEndY, int32_t lRotate, uint32_t dwAttr, EAttrRegionMode mode)
{
	const auto pkMapSectree = mapRuntime_.Find(lMapIndex);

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

bool ecs::MapWorld::SaveAttributeToImage(int32_t lMapIndex, const char * c_pszFileName)
{
    const auto map = mapRuntime_.Find(lMapIndex);
    const auto* pMap = mapRuntime_.GeometryOf(map);
    if (!pMap) return false;
	int iMapHeight = pMap->height / 128 / 200;
	int iMapWidth = pMap->width / 128 / 200;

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

				id.coord.x = x + pMap->baseX / SECTREE_SIZE;
				id.coord.y = y + pMap->baseY / SECTREE_SIZE;

				const auto pSec = mapRuntime_.Sector(map, id.package);

				if (!pSec)
				{
					LOG_ERROR("cannot get sectree for {} {} {} {}", static_cast<int32_t>(id.coord.x), static_cast<int32_t>(id.coord.y), pMap->baseX, pMap->baseY);
					continue;
				}

                const auto* state = mapRuntime_.ReadTerrain(pSec);
                const auto* page = state ? state->attributes.get() : nullptr;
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

void ecs::MapWorld::PurgeMonstersInMap(int32_t lMapIndex)
{
	const auto sectree = ecs::MapHandleForIndex(lMapIndex);

	if (sectree)
	{
		struct FPurgeMonsters f;

		ecs::ForEachInMap(g_registry, sectree, f);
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

void ecs::MapWorld::PurgeStonesInMap(int32_t lMapIndex)
{
	const auto sectree = ecs::MapHandleForIndex(lMapIndex);

	if (sectree)
	{
		struct FPurgeStones f;

		ecs::ForEachInMap(g_registry, sectree, f);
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

void ecs::MapWorld::PurgeNPCsInMap(int32_t lMapIndex)
{
	const auto sectree = ecs::MapHandleForIndex(lMapIndex);

	if (sectree)
	{
		struct FPurgeNPCs f;

		ecs::ForEachInMap(g_registry, sectree, f);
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



size_t ecs::MapWorld::GetMonsterCountInMap(int32_t lMapIndex)
{
	const auto sectree = ecs::MapHandleForIndex(lMapIndex);

	if (sectree)
	{
		struct FCountMonsters f;

		ecs::ForEachInMap(g_registry, sectree, f);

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

size_t ecs::MapWorld::GetMonsterCountInMap(int32_t lMapIndex, uint32_t dwVnum)
{
	const auto sectree = ecs::MapHandleForIndex(lMapIndex);

	if (sectree)
	{
		struct FCountSpecifiedMonster f(dwVnum);
		ecs::ForEachInMap(g_registry, sectree, f);
		return f.cnt;
	}

	return 0;
}
