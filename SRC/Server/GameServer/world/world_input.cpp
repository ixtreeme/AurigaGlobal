#include "TypedCostumeTransfer.hpp"
#include "TypedShop.hpp"
#include "TypedPrivateShops.hpp"
#include "stdafx.h"
#include "../network/DungeonArrival.hpp"
#include <Core/Logging.hpp>
#include "input.h"
#include "../ecs/Registry.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/MountSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/QuestSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "char.h"
#include "char_manager.h"
#include "config.h"
#include "constants.h"
#include "db.h"
#include "desc.h"
#include "desc_manager.h"
#include "log.h"
#include "packet.h"
#include "protocol.h"
#include "utils.h"
#include "fishing.h"
#include "../ecs/services/MapWorld.hpp"
#include "start_position.h"
#include "regen.h"
#include "arena.h"
#include "BattleArena.h"
#include "building.h"
#include "../ecs/components/dirty_components.hpp"
#include "../ecs/systems/PlayerItemActions.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/NetworkSyncSystem.hpp"
#include "../ecs/systems/SessionSystem.hpp"
#include "../ecs/systems/SkillSystem.hpp"
#include "../ecs/systems/StatSystem.hpp"
#include "desc_client.h"
#include "gm.h"

void CInputMain::Warp(entt::entity character, const char * pcData)
{
	const auto warp = ecs::MovementSystem::GetWarpLocation(character);
	if (!warp.x || !warp.y) return;
	dungeon_arrival::Place(character, warp.mapIndex, [character] {
		return ecs::MovementSystem::WarpEnd(character);
	}, [] {});
}

#ifdef ENABLE_MAP_TELEPORTER

#endif
