#include "stdafx.h"
#include "../ecs/ai/AIRuntimeHooks.hpp"
#include "../mission_pass/MissionPassEvents.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include <sstream>
#include <Base/targa.h>
#include <Base/attribute.h>
#include "config.h"
#include "utils.h"
#include "sectree_manager.h"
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

SECTREE_MAP::SECTREE_MAP()
{
	memset( &m_setting, 0, sizeof(m_setting) );
}

SECTREE_MAP::~SECTREE_MAP()
{
    DrainEntities();
    const auto sectors = Sectors();
    for (auto* tree : sectors) delete tree;
    if (runtime_) runtime_->Retire(runtimeHandle_);
    map_.clear();
}

std::vector<LPSECTREE> SECTREE_MAP::Sectors() const
{
    if (runtime_) return runtime_->Sectors(runtimeHandle_);
    std::vector<LPSECTREE> result;
    result.reserve(map_.size());
    for (const auto& [id, tree] : map_) result.push_back(tree);
    return result;
}

void SECTREE_MAP::DrainEntities()
{
    if (m_draining) return;
    // Allocate before changing phase, so allocation failure cannot leave a
    // half-closed map. Lookups remain valid throughout teardown callbacks.
    const auto sectors = Sectors();
    m_draining = true;
    if (runtime_) runtime_->BeginDrain(runtimeHandle_);
    for (auto* tree : sectors) tree->lifecycle_->closed = true;
    for (auto* tree : sectors) tree->Destroy();
}

SECTREE_MAP::SECTREE_MAP(SECTREE_MAP & r)
{
    m_setting = r.m_setting;
    try {
        for (auto* original : r.Sectors()) {
            auto tree = std::make_unique<SECTREE>();
            tree->m_id.coord = original->m_id.coord;
            tree->CloneAttribute(original);
            map_.emplace(tree->m_id.package, tree.get());
            tree.release();
        }
        Build();
    } catch (...) {
        for (auto [id, tree] : map_) delete tree;
        throw;
    }
}

LPSECTREE SECTREE_MAP::Find(uint32_t dwPackage)
{
    if (runtime_) return runtime_->Resolve(runtime_->Sector(runtimeHandle_, dwPackage));
	MapType::iterator it = map_.find(dwPackage);

	if (it == map_.end())
		return nullptr;

	return it->second;
}

LPSECTREE SECTREE_MAP::Find(uint32_t x, uint32_t y)
{
	SECTREEID id;
	id.coord.x = x / SECTREE_SIZE;
	id.coord.y = y / SECTREE_SIZE;
	return Find(id.package);
}

void SECTREE_MAP::Build()
{
    ecs::ai_runtime::SpatialChanged();
	struct neighbor_coord_s
	{
		int x;
		int y;
	} neighbor_coord[8] = {
		{ -SECTREE_SIZE,	0		},
		{  SECTREE_SIZE,	0		},
		{ 0	       ,	-SECTREE_SIZE	},
		{ 0	       ,	 SECTREE_SIZE	},
		{ -SECTREE_SIZE,	 SECTREE_SIZE	},
		{  SECTREE_SIZE,	-SECTREE_SIZE	},
		{ -SECTREE_SIZE,	-SECTREE_SIZE	},
		{  SECTREE_SIZE,	 SECTREE_SIZE	},
	};

	//
	//
    for (auto* tree : Sectors())
	{
		tree->neighborhood_->values.clear();
        ++tree->neighborhood_->revision;

		tree->neighborhood_->values.push_back({tree, tree->RuntimeHandle()});

		LOG_TRACE("{}x{}", static_cast<int32_t>(tree->m_id.coord.x), static_cast<int32_t>(tree->m_id.coord.y));

		int x = tree->m_id.coord.x * SECTREE_SIZE;
		int y = tree->m_id.coord.y * SECTREE_SIZE;

		for (uint32_t i = 0; i < 8; ++i)
		{
			LPSECTREE tree2 = Find(x + neighbor_coord[i].x, y + neighbor_coord[i].y);

			if (tree2)
			{
				LOG_TRACE("   {} {}x{}", i, static_cast<int32_t>(tree2->m_id.coord.x), static_cast<int32_t>(tree2->m_id.coord.y));
				tree->neighborhood_->values.push_back({tree2, tree2->RuntimeHandle()});
			}
		}

	}
}

SECTREE_MANAGER::SECTREE_MANAGER()
{
}

SECTREE_MANAGER::~SECTREE_MANAGER()
{
    // Base map facades retain the existing process-lifetime shutdown policy.
    // Private maps are retired explicitly while gameplay services are alive.
}

bool SECTREE_MANAGER::PublishMap(int32_t index, int32_t sourceIndex, LPSECTREE_MAP map)
{
    if (!map || map->runtime_ || map->IsDraining()) return false;
    const auto& s = map->m_setting;
    ecs::map::Geometry geometry{s.iBaseX, s.iBaseY, s.iWidth, s.iHeight, s.iCellScale,
        s.posSpawn.x, s.posSpawn.y, s.posSpawn.z};
    std::vector<ecs::map::SectorBinding> sectors;
    sectors.reserve(map->map_.size());
    for (const auto& [package, tree] : map->map_) sectors.push_back({package, tree});
    auto handle = mapRuntime_.Publish(index, sourceIndex, geometry, map, sectors);
    if (!handle) return false;
    // Every fallible allocation completed in Publish. State handoff is a
    // no-throw swap; observers cannot see a half-bound map on this owner.
    for (const auto& binding : sectors) {
        auto sector = mapRuntime_.Sector(handle, binding.package);
        binding.facade->PublishState(sector, mapRuntime_.Access(sector));
    }
    for (const auto& binding : sectors)
        for (auto& neighbor : binding.facade->neighborhood_->values)
            neighbor.sector = neighbor.facade->RuntimeHandle();
    map->m_setting.iIndex = index;
    map->runtimeHandle_ = handle;
    map->runtime_ = &mapRuntime_;
    map->map_.clear();
    return true;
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
int SECTREE_MANAGER::LoadSettingFile(int32_t lMapIndex, const char * c_pszSettingFileName, TMapSetting & r_setting)
{
	memset(&r_setting, 0, sizeof(TMapSetting));

	nlohmann::json doc;

	if (!JsonFile::Load(c_pszSettingFileName, doc))
	{
		LOG_ERROR("cannot open file: {}", c_pszSettingFileName);
		return 0;
	}

	int iWidth = 0, iHeight = 0;

	if (doc.contains("map_size") && doc.at("map_size").is_array() && doc.at("map_size").size() >= 2)
	{
		iWidth = doc.at("map_size").at(0).get<int>();
		iHeight = doc.at("map_size").at(1).get<int>();
	}

	if (doc.contains("base_position") && doc.at("base_position").is_array() && doc.at("base_position").size() >= 2)
	{
		r_setting.iBaseX = doc.at("base_position").at(0).get<int>();
		r_setting.iBaseY = doc.at("base_position").at(1).get<int>();
	}

	r_setting.iCellScale = doc.value("cell_scale", 0);

	if ((iWidth == 0 && iHeight == 0) || r_setting.iCellScale == 0)
	{
		LOG_ERROR("Invalid Settings file: {}", c_pszSettingFileName);
		return 0;
	}

	r_setting.iIndex = lMapIndex;
	r_setting.iWidth = (r_setting.iCellScale * 128 * iWidth);
	r_setting.iHeight = (r_setting.iCellScale * 128 * iHeight);
	return 1;
}

LPSECTREE_MAP SECTREE_MANAGER::BuildSectreeFromSetting(TMapSetting & r_setting)
{
	LPSECTREE_MAP pkMapSectree = new SECTREE_MAP;

	pkMapSectree->m_setting = r_setting;

	int32_t x, y;
	LPSECTREE tree;

	for (x = r_setting.iBaseX; x < r_setting.iBaseX + r_setting.iWidth; x += SECTREE_SIZE)
	{
		for (y = r_setting.iBaseY; y < r_setting.iBaseY + r_setting.iHeight; y += SECTREE_SIZE)
		{
			tree = new SECTREE;
			tree->m_id.coord.x = x / SECTREE_SIZE;
			tree->m_id.coord.y = y / SECTREE_SIZE;
			pkMapSectree->Add(tree->m_id.package, tree);
			LOG_TRACE("new sectree {} x {}", static_cast<int32_t>(tree->m_id.coord.x), static_cast<int32_t>(tree->m_id.coord.y));
		}
	}

	if ((r_setting.iBaseX + r_setting.iWidth) % SECTREE_SIZE)
	{
		tree = new SECTREE;
		tree->m_id.coord.x = ((r_setting.iBaseX + r_setting.iWidth) / SECTREE_SIZE) + 1;
		tree->m_id.coord.y = ((r_setting.iBaseY + r_setting.iHeight) / SECTREE_SIZE);
		pkMapSectree->Add(tree->m_id.package, tree);
	}

	if ((r_setting.iBaseY + r_setting.iHeight) % SECTREE_SIZE)
	{
		tree = new SECTREE;
		tree->m_id.coord.x = ((r_setting.iBaseX + r_setting.iWidth) / SECTREE_SIZE);
		tree->m_id.coord.y = ((r_setting.iBaseX + r_setting.iHeight) / SECTREE_SIZE) + 1;
		pkMapSectree->Add(tree->m_id.package, tree);
	}

	return pkMapSectree;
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

		m_map_pkArea[iIndex].insert(std::make_pair(position_name, TAreaInfo(x, y, sx, sy, dir)));

		count++;
	}

	LOG_TRACE("Dungeon Position Load [{:3}]{} count {}", iIndex, c_pszFileName, count);
}

bool SECTREE_MANAGER::LoadMapRegion(const char * c_pszFileName, TMapSetting & r_setting, const char * c_pszMapName)
{
	if ( test_server )
		LOG_TRACE("[LoadMapRegion] file({})", c_pszFileName);

	nlohmann::json doc;

	if (!JsonFile::Load(c_pszFileName, doc))
		return false;

	int32_t iX=0, iY=0;
	PIXEL_POSITION pos[3] = { {0,0,0}, {0,0,0}, {0,0,0} };
	int iEmpirePositionCount = 0;

	if (doc.contains("spawn") && doc.at("spawn").is_array() && doc.at("spawn").size() >= 2)
	{
		iX = doc.at("spawn").at(0).get<int32_t>();
		iY = doc.at("spawn").at(1).get<int32_t>();
	}

	if (doc.contains("empire_spawn") && doc.at("empire_spawn").is_array() && doc.at("empire_spawn").size() >= 3)
	{
		for (int n = 0; n < 3; ++n)
		{
			const auto& spawn = doc.at("empire_spawn").at(n);

			if (!spawn.is_array() || spawn.size() < 2)
			{
				iEmpirePositionCount = 0;
				break;
			}

			pos[n].x = spawn.at(0).get<int32_t>();
			pos[n].y = spawn.at(1).get<int32_t>();
			iEmpirePositionCount += 2;
		}
	}

	if( iEmpirePositionCount == 6 )
	{
		for ( int n = 0; n < 3; ++n )
			LOG_TRACE("LoadMapRegion {} {} ", pos[n].x, pos[n].y);
	}
	else
	{
		LOG_TRACE("LoadMapRegion no empire specific start point");
	}

	TMapRegion region{};

	region.index = r_setting.iIndex;
	region.sx = r_setting.iBaseX;
	region.sy = r_setting.iBaseY;
	region.ex = r_setting.iBaseX + r_setting.iWidth;
	region.ey = r_setting.iBaseY + r_setting.iHeight;

	region.strMapName = c_pszMapName;

	region.posSpawn.x = r_setting.iBaseX + (iX * 100);
	region.posSpawn.y = r_setting.iBaseY + (iY * 100);

	r_setting.posSpawn = region.posSpawn;

	LOG_TRACE("LoadMapRegion {} x {} ~ {} y {} ~ {}, town {} {}", region.index, region.sx, region.ex, region.sy, region.ey, region.posSpawn.x, region.posSpawn.y);

	if (iEmpirePositionCount == 6)
	{
		region.bEmpireSpawnDifferent = true;

		for (int i = 0; i < 3; i++)
		{
			region.posEmpire[i].x = r_setting.iBaseX + (pos[i].x * 100);
			region.posEmpire[i].y = r_setting.iBaseY + (pos[i].y * 100);
		}
	}
	else
	{
		region.bEmpireSpawnDifferent = false;
	}

	m_vec_mapRegion.emplace_back(region);

	LOG_TRACE("LoadMapRegion {} End", region.index);
	return true;
}

bool SECTREE_MANAGER::LoadAttribute(LPSECTREE_MAP pkMapSectree, const char * c_pszFileName, TMapSetting & r_setting)
{
    // The raid exports the same blocked cells to Unity and the server. This
    // explicit little-endian byte grid avoids an editor dependency on LZO.
    if (r_setting.iIndex == 430) {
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
            SECTREEID id;id.coord.x=r_setting.iBaseX/SECTREE_SIZE+sx;id.coord.y=r_setting.iBaseY/SECTREE_SIZE+sy;
            auto* tree=pkMapSectree->Find(id.package);if(!tree)return false;
            for(int y=0;y<side;y++)for(int x=0;x<side;x++)page[y*side+x]=grid[(sy*side+y)*width+sx*side+x]?ATTR_BLOCK:0;
            tree->BindAttribute(new CAttribute(page.data(),side,side));
        }
        LOG_INFO("ECLIPSE_ATTRIBUTE_OK {}x{}",width,height);return true;
    }
	auriga::FilePtr fp = auriga::OpenFile(c_pszFileName, "rb");

	if (!fp)
	{
		LOG_ERROR("SECTREE_MANAGER::LoadAttribute : cannot open {}", c_pszFileName);
		return false;
	}

	int iWidth, iHeight;

	fread(&iWidth, sizeof(int), 1, fp.get());
	fread(&iHeight, sizeof(int), 1, fp.get());

	const size_t maxMemSize = LZOManager::instance().GetMaxCompressedSize(sizeof(uint32_t) * (SECTREE_SIZE / CELL_SIZE) * (SECTREE_SIZE / CELL_SIZE));

	unsigned int uiSize;
	lzo_uint uiDestSize;

	std::vector<uint8_t> abComp(maxMemSize);
	std::vector<uint32_t> attr((SECTREE_SIZE / CELL_SIZE) * (SECTREE_SIZE / CELL_SIZE));

	for (int y = 0; y < iHeight; ++y)
		for (int x = 0; x < iWidth; ++x)
		{
			SECTREEID id;
			id.coord.x = (r_setting.iBaseX / SECTREE_SIZE) + x;
			id.coord.y = (r_setting.iBaseY / SECTREE_SIZE) + y;

			LPSECTREE tree = pkMapSectree->Find(id.package);

			// SERVER_ATTR_LOAD_ERROR
			if (tree == nullptr)
			{
				LOG_ERROR("FATAL ERROR! LoadAttribute({}) - cannot find sectree(package={:x}, coord=({}, {}), map_index={}, map_base=({}, {}))", c_pszFileName, static_cast<uint32_t>(id.package), static_cast<int32_t>(id.coord.x), static_cast<int32_t>(id.coord.y), r_setting.iIndex, r_setting.iBaseX, r_setting.iBaseY);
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

			fread(&uiSize, sizeof(int), 1, fp.get());
			fread(abComp.data(), sizeof(char), uiSize, fp.get());

			//LZOManager::instance().Decompress(abComp, uiSize, (uint8_t *) tree->GetAttributePointer(), &uiDestSize);
			uiDestSize = sizeof(uint32_t) * attr.size();
			LZOManager::instance().Decompress(abComp.data(), uiSize, reinterpret_cast<uint8_t*>(attr.data()), &uiDestSize);

			if (uiDestSize != sizeof(uint32_t) * (SECTREE_SIZE / CELL_SIZE) * (SECTREE_SIZE / CELL_SIZE))
			{
				LOG_ERROR("SECTREE_MANAGER::LoadAttribte : {} : {} {} size mismatch! {}", c_pszFileName, static_cast<int32_t>(tree->m_id.coord.x), static_cast<int32_t>(tree->m_id.coord.y), uiDestSize);
				return false;
			}

			tree->BindAttribute(new CAttribute(attr.data(), SECTREE_SIZE / CELL_SIZE, SECTREE_SIZE / CELL_SIZE));
		}

	return true;
}

bool SECTREE_MANAGER::GetRecallPositionByEmpire(int32_t iMapIndex, uint8_t bEmpire, PIXEL_POSITION & r_pos)
{
	auto it = m_vec_mapRegion.begin();

	if (iMapIndex >= 10000)
	{
		iMapIndex /= 10000;
	}
#ifdef __VERSION_162__
	{
		int32_t iTargetX = 0, iTargetY = 0, iTargetZ = 0;
		GetRestartCityPos(iMapIndex, bEmpire, iTargetX, iTargetY, iTargetZ);
		if ((iTargetX != 0) || (iTargetY != 0) || (iTargetZ != 0))
		{
			r_pos.x = iTargetX * 100;
			r_pos.y = iTargetY * 100;
			r_pos.z = iTargetZ * 100;
			return true;
		}
	}
#endif

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (rRegion.index == iMapIndex)
		{
			if (rRegion.bEmpireSpawnDifferent && bEmpire >= 1 && bEmpire <= 3)
				r_pos = rRegion.posEmpire[bEmpire - 1];
			else
				r_pos = rRegion.posSpawn;

			return true;
		}
	}

	return false;
}

bool SECTREE_MANAGER::GetCenterPositionOfMap(int32_t lMapIndex, PIXEL_POSITION & r_pos)
{
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (rRegion.index == lMapIndex)
		{
			r_pos.x = rRegion.sx + (rRegion.ex - rRegion.sx) / 2;
			r_pos.y = rRegion.sy + (rRegion.ey - rRegion.sy) / 2;
			r_pos.z = 0;
			return true;
		}
	}

	return false;
}

bool SECTREE_MANAGER::GetSpawnPositionByMapIndex(int32_t lMapIndex, PIXEL_POSITION& r_pos)
{
	if (lMapIndex> 10000) lMapIndex /= 10000;
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (lMapIndex == rRegion.index)
		{
			r_pos = rRegion.posSpawn;
			return true;
		}
	}

	return false;
}

bool SECTREE_MANAGER::GetSpawnPosition(int32_t x, int32_t y, PIXEL_POSITION & r_pos)
{
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (x >= rRegion.sx && y >= rRegion.sy && x < rRegion.ex && y < rRegion.ey)
		{
			r_pos = rRegion.posSpawn;
			return true;
		}
	}

	return false;
}

bool SECTREE_MANAGER::GetMapBasePositionByMapIndex(int32_t lMapIndex, PIXEL_POSITION & r_pos)
{
	if (lMapIndex> 10000) lMapIndex /= 10000;
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		//if (x >= rRegion.sx && y >= rRegion.sy && x < rRegion.ex && y < rRegion.ey)
		if (lMapIndex == rRegion.index)
		{
			r_pos.x = rRegion.sx;
			r_pos.y = rRegion.sy;
			r_pos.z = 0;
			return true;
		}
	}

	return false;
}

bool SECTREE_MANAGER::GetMapBasePosition(int32_t x, int32_t y, PIXEL_POSITION & r_pos)
{
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (x >= rRegion.sx && y >= rRegion.sy && x < rRegion.ex && y < rRegion.ey)
		{
			r_pos.x = rRegion.sx;
			r_pos.y = rRegion.sy;
			r_pos.z = 0;
			return true;
		}
	}

	return false;
}

const TMapRegion* SECTREE_MANAGER::FindRegionByExactName(const std::string& name) const
{
    for (const auto& region : m_vec_mapRegion)
        if (region.strMapName == name) return &region;
    return nullptr;
}

const TMapRegion * SECTREE_MANAGER::FindRegionByPartialName(const char* szMapName)
{
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (rRegion.strMapName.find(szMapName))
			return &rRegion;
	}

	return nullptr;
}

const TMapRegion * SECTREE_MANAGER::GetMapRegion(int32_t lMapIndex)
{
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (rRegion.index == lMapIndex)
			return &rRegion;
	}

	return nullptr;
}

int32_t SECTREE_MANAGER::GetMapIndex(int32_t x, int32_t y)
{
	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (x >= rRegion.sx && y >= rRegion.sy && x < rRegion.ex && y < rRegion.ey)
			return rRegion.index;
	}

	LOG_INFO("SECTREE_MANAGER::GetMapIndex({}, {})", x, y);

	std::vector<TMapRegion>::iterator i;
	for (i = m_vec_mapRegion.begin(); i !=m_vec_mapRegion.end(); ++i)
	{
		TMapRegion & rRegion = *i;
		LOG_INFO("{}: ({}, {}) ~ ({}, {})", rRegion.index, rRegion.sx, rRegion.sy, rRegion.ex, rRegion.ey);
	}

	return 0;
}

int SECTREE_MANAGER::Build(const char * c_pszListFileName, const char* c_pszMapBasePath)
{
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

		TMapSetting setting;
		setting.iIndex = iIndex;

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
			LPSECTREE_MAP pkMapSectree = BuildSectreeFromSetting(setting);
			LOG_INFO("[BUILD] Build {} {} [w/h {} {}, base {} {}]", c_pszListFileName, c_pszMapBasePath, setting.iWidth, setting.iHeight, setting.iBaseX, setting.iBaseY);
            if (!PublishMap(iIndex, iIndex, pkMapSectree)) {
                delete pkMapSectree;
                LOG_ERROR("Duplicate or invalid map index {}", iIndex);
                return 0;
            }

			snprintf(szFilename, sizeof(szFilename), "%s/%s/server_attr", c_pszMapBasePath, szMapName);
			LoadAttribute(pkMapSectree, szFilename, setting);

			snprintf(szFilename, sizeof(szFilename), "%s/%s/regen.json", c_pszMapBasePath, szMapName);
			regen_load(szFilename, setting.iIndex, setting.iBaseX, setting.iBaseY);

			snprintf(szFilename, sizeof(szFilename), "%s/%s/npc.json", c_pszMapBasePath, szMapName);
			regen_load(szFilename, setting.iIndex, setting.iBaseX, setting.iBaseY);

			snprintf(szFilename, sizeof(szFilename), "%s/%s/boss.json", c_pszMapBasePath, szMapName);
#ifdef ENABLE_ATLAS_BOSS
			regen_load(szFilename, setting.iIndex, setting.iBaseX, setting.iBaseY, true);
#else
			regen_load(szFilename, setting.iIndex, setting.iBaseX, setting.iBaseY);
#endif

			snprintf(szFilename, sizeof(szFilename), "%s/%s/stone.json", c_pszMapBasePath, szMapName);
			regen_load(szFilename, setting.iIndex, setting.iBaseX, setting.iBaseY);

			snprintf(szFilename, sizeof(szFilename), "%s/%s/dungeon.json", c_pszMapBasePath, szMapName);
			LoadDungeon(iIndex, szFilename);

			pkMapSectree->Build();
		}
	}

	return 1;
}

bool SECTREE_MANAGER::IsMovablePosition(int32_t lMapIndex, int32_t x, int32_t y)
{
	LPSECTREE tree = SECTREE_MANAGER::instance().Get(lMapIndex, x, y);

	if (!tree)
		return false;

	return (!tree->IsAttr(x, y, ATTR_BLOCK | ATTR_OBJECT));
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
				if (GetRecallPositionByEmpire (m, empire, r_pos))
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

	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (rRegion.index == lRealMapIndex)
		{
			LPSECTREE tree = pkSectreeMap->Find(x, y);

			if (!tree)
			{
				LOG_ERROR("cannot find tree by {} {} (map index {})", x, y, lMapIndex);
				return false;
			}

			r_lValidMapIndex = lMapIndex;
			r_pos.x = x;
			r_pos.y = y;
			return true;
		}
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

	std::vector<TMapRegion>::iterator it = m_vec_mapRegion.begin();

	while (it != m_vec_mapRegion.end())
	{
		TMapRegion & rRegion = *(it++);

		if (rRegion.index != lMapIndex)
			continue;

		int i = 0;

		while (i++ < 100)
		{
			x = number(rRegion.sx + 50, rRegion.ex - 50);
			y = number(rRegion.sy + 50, rRegion.ey - 50);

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

int32_t SECTREE_MANAGER::CreatePrivateMap(int32_t lMapIndex)
{
	if (lMapIndex >= 10000)
		return 0;

	LPSECTREE_MAP pkMapSectree = GetMap(lMapIndex);

	if (!pkMapSectree)
	{
		LOG_ERROR("Cannot find map index {}", lMapIndex);
		return 0;
	}

	// <Factor> Circular private map indexing
	int32_t base = lMapIndex * 10000;
	int index_cap = 10000;
	if ( lMapIndex == 107 || lMapIndex == 108 || lMapIndex == 109 ) {
		index_cap = (test_server ? 1 : 51);
	}
	PrivateIndexMapType::iterator it = next_private_index_map_.find(lMapIndex);
	if (it == next_private_index_map_.end()) {
		it = next_private_index_map_.insert(PrivateIndexMapType::value_type(lMapIndex, 0)).first;
	}
	int i, next_index = it->second;
	for (i = 0; i < index_cap; ++i) {
		if (GetMap(base + next_index) == nullptr) {
			break; // available
		}
		if (++next_index >= index_cap) {
			next_index = 0;
		}
	}
	if (i == index_cap) {
		// No available index
		return 0;
	}
	int32_t lNewMapIndex = base + next_index;
	if (++next_index >= index_cap) {
		next_index = 0;
	}
	it->second = next_index;

	/*
	int i;

	for (i = 0; i < 10000; ++i)
	{
		if (!GetMap((lMapIndex * 10000) + i))
			break;
	}

	if ( test_server )
		LOG_INFO("Create Dungeon : OrginalMapindex {} NewMapindex {}", lMapIndex, i);

	if ( lMapIndex == 107 || lMapIndex == 108 || lMapIndex == 109 )
	{
		if ( test_server )
		{
			if ( i > 0 )
				return NULL;
		}
		else
		{
			if ( i > 50 )
				return NULL;

		}
	}

	if (i == 10000)
	{
		LOG_ERROR("not enough private map index (map_index {})", lMapIndex);
		return 0;
	}

	int32_t lNewMapIndex = lMapIndex * 10000 + i;
	*/

    if (pkMapSectree->IsDraining()) return 0;
    auto clone = std::make_unique<SECTREE_MAP>(*pkMapSectree);
    if (!PublishMap(lNewMapIndex, lMapIndex, clone.get())) return 0;
    pkMapSectree = clone.release();

	LOG_INFO("PRIVATE_MAP: {} created (original {})", lNewMapIndex, lMapIndex);
	AurigaMissionPass::Events::Reset(lNewMapIndex);
	return lNewMapIndex;
}

void SECTREE_MANAGER::DestroyPrivateMap(int32_t lMapIndex)
{
	if (lMapIndex < 10000)
		return;

	LPSECTREE_MAP pkMapSectree = GetMap(lMapIndex);

	if (!pkMapSectree || pkMapSectree->IsDraining())
		return;

	// WARNING:
	pkMapSectree->DrainEntities();
	AurigaMissionPass::Events::Reset(lMapIndex);



#ifdef ENABLE_DUNGEON_BUGFIXES
	int originIndex = (int)floor(lMapIndex / 10000);
	PrivateIndexMapType::iterator it = next_private_index_map_.find(originIndex);
	if (it != next_private_index_map_.end())
	{
		if (lMapIndex - originIndex * 10000 < it->second)
			it->second = lMapIndex - originIndex * 10000;
	}
#endif

	delete pkMapSectree;

	LOG_INFO("PRIVATE_MAP: {} destroyed", lMapIndex);
}

TAreaMap& SECTREE_MANAGER::GetDungeonArea(int32_t lMapIndex)
{
	auto it = m_map_pkArea.find(lMapIndex);

	if (it == m_map_pkArea.end())
	{
		return m_map_pkArea[-1];
	}
	return it->second;
}

void SECTREE_MANAGER::SendNPCPosition(entt::entity ch)
{
	LPDESC d = ecs::PlayerRuntime::GetDesc(ch);
	if (!d)
		return;

	int32_t lMapIndex = ecs::PlayerRuntime::GetMapIndex(ch);

	if (m_mapNPCPosition[lMapIndex].empty())
		return;

	TEMP_BUFFER buf;
	TPacketGCNPCPosition p;
	p.header = HEADER_GC_NPC_POSITION;
	p.count = m_mapNPCPosition[lMapIndex].size();

	TNPCPosition np = {};



	for (auto it = m_mapNPCPosition[lMapIndex].begin(); it != m_mapNPCPosition[lMapIndex].end(); ++it)
	{
		np.bType = it->bType;
#ifdef ENABLE_MULTI_NAMES
		np.name = it->name;
#else
		strlcpy(np.name, it->name, sizeof(np.name));
#endif

		LOG_INFO("Name ID: {}", np.name);
		LOG_INFO("X: {}", np.x);
		LOG_INFO("Y: {}", np.y);

		np.x = it->x;
		np.y = it->y;
		buf.write(&np, sizeof(np));
	}
	// checkoutban van egy commit

	p.size = sizeof(p) + buf.size();

	if (buf.size())
	{
		d->BufferedPacket(&p, sizeof(TPacketGCNPCPosition));
		d->Packet(buf.read_peek(), buf.size());
	}
	else
		d->Packet(&p, sizeof(TPacketGCNPCPosition));
}

void SECTREE_MANAGER::InsertNPCPosition(int32_t lMapIndex, uint8_t bType,
#ifdef ENABLE_MULTI_NAMES
uint32_t szName
#else
const char* szName
#endif
, int32_t x, int32_t y)
{
	m_mapNPCPosition[lMapIndex].emplace_back(bType, szName, x, y);
}

#ifdef ENABLE_ATLAS_BOSS
void SECTREE_MANAGER::SendBossPosition(entt::entity ch)
{
	LPDESC d = ecs::PlayerRuntime::GetDesc(ch);
	if (!d)
		return;

	int32_t lMapIndex = ecs::PlayerRuntime::GetMapIndex(ch);

	TEMP_BUFFER buf;
	TPacketGCBossPosition p;
	p.bHeader = HEADER_GC_BOSS_POSITION;
	p.wCount = m_mapBossPosition[lMapIndex].size();

	TBossPosition bp;

	for (auto it = m_mapBossPosition[lMapIndex].begin(); it != m_mapBossPosition[lMapIndex].end(); ++it)
	{
		bp.bType = it->bType;
#ifdef ENABLE_MULTI_NAMES
		bp.szName = it->szName;
#else
		strlcpy(bp.szName, it->szName, sizeof(bp.szName));
#endif
		bp.lX = it->lX;
		bp.lY = it->lY;
		bp.lTime = it->lTime;
		buf.write(&bp, sizeof(bp));
	}

	p.wSize = sizeof(p) + buf.size();

	if (buf.size())
	{
		d->BufferedPacket(&p, sizeof(TPacketGCBossPosition));
		d->Packet(buf.read_peek(), buf.size());
	}
	else
		d->Packet(&p, sizeof(TPacketGCBossPosition));
}

void SECTREE_MANAGER::InsertBossPosition(int32_t lMapIndex, uint8_t bType,
#ifdef ENABLE_MULTI_NAMES
uint32_t szName
#else
const char* szName
#endif
, int32_t lX, int32_t lY, int32_t lTime)
{
	m_mapBossPosition[lMapIndex].push_back(boss_info(bType, szName, lX, lY, lTime));
}
#endif

uint8_t SECTREE_MANAGER::GetEmpireFromMapIndex(int32_t lMapIndex)
{
	if (lMapIndex >= 1 && lMapIndex <= 20)
		return 1;

	if (lMapIndex >= 21 && lMapIndex <= 40)
		return 2;

	if (lMapIndex >= 41 && lMapIndex <= 60)
		return 3;

	if ( lMapIndex == 184 || lMapIndex == 185 )
		return 1;

	if ( lMapIndex == 186 || lMapIndex == 187 )
		return 2;

	if ( lMapIndex == 188 || lMapIndex == 189 )
		return 3;

	switch ( lMapIndex )
	{
		case 190 :
			return 1;
		case 191 :
			return 2;
		case 192 :
			return 3;
	}

	return 0;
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

					if (SECTREE_MANAGER::instance().GetRecallPositionByEmpire(ecs::PlayerRuntime::GetMapIndex(chEntity), ecs::PlayerRuntime::GetEmpire(chEntity), pos))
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

	int iMapHeight = pMap->m_setting.iHeight / 128 / 200;
	int iMapWidth = pMap->m_setting.iWidth / 128 / 200;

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

				id.coord.x = x + pMap->m_setting.iBaseX / SECTREE_SIZE;
				id.coord.y = y + pMap->m_setting.iBaseY / SECTREE_SIZE;

				LPSECTREE pSec = pMap->Find(id.package);

				if (!pSec)
				{
					LOG_ERROR("cannot get sectree for {} {} {} {}", static_cast<int32_t>(id.coord.x), static_cast<int32_t>(id.coord.y), pMap->m_setting.iBaseX, pMap->m_setting.iBaseY);
					continue;
				}

				pSec->terrain_->attributes->CopyRow(y2, pdwLine);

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

#ifdef __VERSION_162__
struct SRestartCityPos
{
	SRestartCityPos(int i2Empire = 0, int i2X = 0, int i2Y = 0, int i2Z = 0) : iEmpire(i2Empire), iX(i2X), iY(i2Y), iZ(i2Z) {}
	int iEmpire, iX, iY, iZ;
};

static std::map<int, SRestartCityPos> m_restart_city_pos;

void SECTREE_MANAGER::GetRestartCityPos(int iMapIndex, int iEmpire, int &iTargetX, int &iTargetY, int &iTargetZ)
{
	auto iter = m_restart_city_pos.begin();
	for (; iter != m_restart_city_pos.end(); ++iter)
	{
		if (iter->first == iMapIndex)
		{
			if (iter->second.iEmpire == iEmpire)
			{
				iTargetX = iter->second.iX;
				iTargetY = iter->second.iY;
				iTargetZ = iter->second.iZ;
				break;
			}
		}
	}

	return;
}

void SECTREE_MANAGER::AddRestartCityPos(int iMapIndex, int iEmpire, int iX, int iY, int iZ)
{
	int iTargetX = 0, iTargetY = 0, iTargetZ = 0;
	SECTREE_MANAGER::instance().GetRestartCityPos(iMapIndex, iEmpire, iTargetX, iTargetY, iTargetZ);
	if ((iTargetX != 0) && (iTargetY != 0))
		return;

	m_restart_city_pos.insert(std::make_pair(iMapIndex, SRestartCityPos(iEmpire, iX, iY, iZ)));
}
#endif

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


