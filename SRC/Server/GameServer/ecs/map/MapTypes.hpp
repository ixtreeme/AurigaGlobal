#pragma once
#include "SectorCoordinates.hpp"
#include <cstdint>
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


enum EAttrRegionMode
{
	ATTR_REGION_MODE_SET,
	ATTR_REGION_MODE_REMOVE,
	ATTR_REGION_MODE_CHECK,
};
