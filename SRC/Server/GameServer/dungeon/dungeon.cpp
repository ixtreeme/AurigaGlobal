#include "stdafx.h"
#include "../ecs/services/MapInstanceService.hpp"
#include "../ecs/services/MapActivityService.hpp"
#include "../ecs/SpatialHelpers.hpp"
#include "../ecs/components/character_runtime_components.hpp"
#include <Core/Logging.hpp>
#include "../ecs/systems/AffectSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../world/LocalWarp.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "dungeon.h"
#include "../item/TypedDungeonEntry.hpp"
#include "char_interface.hpp"
#include "char_manager.h"
#include "../ecs/CharacterAccessors.hpp"
#include "party.h"
#include "affect.h"
#include "packet.h"
#include "desc.h"
#include "config.h"
#include "regen.h"
#include "start_position.h"
#include "utils.h"
#include "questmanager.h"
#include "../ecs/EventDispatcher.hpp"
#include "../ecs/EntityFactory.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/components/social_components.hpp"
#include "../ecs/components/dirty_components.hpp"
#include "../ecs/components/spatial_components.hpp"
#include "../ecs/events.hpp"
#include <utility>

namespace
{
	int64_t DungeonDead(ecs::activity::Handle task, const ecs::activity::Payload& payload)
	{
		auto* state = DungeonSystem::Find(payload.owner);
		if (!state || state->deadEvent != task || state->mapHandle != payload.map)
			return 0;
		// The actual ECS map membership remains authoritative over the tracked
		// member set, including players that never registered their relation.
		if (DungeonSystem::HasLivePlayers(payload.owner))
			return PASSES_PER_SEC(3);
		state = DungeonSystem::Find(payload.owner);
		if (!state || state->deadEvent != task || state->mapHandle != payload.map)
			return 0;
		state->deadEvent = {};
		const uint32_t id = state->id;
		CDungeonManager::instance().Destroy(id);
		g_dispatcher.trigger(ecs::EvDungeonDead{payload.owner});
		return 0;
	}
	void CancelDeadEvent(ecs::DungeonState& state)
	{
		const auto task = std::exchange(state.deadEvent, {});
		if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().Cancel(task);
	}
	// The retired instance's relations are cleared by the system, so the only
	// thing the death callback needs is a re-arm while players still stand on
	// the private map.
	void ArmDeadEvent(entt::entity dungeon, ecs::DungeonState& state)
	{
		CancelDeadEvent(state);
		const int iSec = state.completed ? 3 : 300;
		ecs::activity::Payload payload;
		payload.map = state.mapHandle; payload.owner = dungeon; payload.kind = 1;
		state.deadEvent = ecs::MapWorld::instance().Activities().Schedule(std::move(payload),
			ecs::MapActivityDeadline(PASSES_PER_SEC(iSec)), DungeonDead);
	}
}

namespace DungeonSystem
{
	bool IsValid(entt::entity dungeon)
	{
		const auto* state = Find(dungeon);
		return state && !state->destroying && ecs::MapInstances().Current(state->mapHandle);
	}

	IdType GetId(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		return state ? state->id : 0;
	}

	int32_t GetMapIndex(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		return state ? state->mapIndex : 0;
	}

	void Initialize(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		state->completed = false;
		CancelDeadEvent(*state);
	}

	void Destroy(entt::entity dungeon)
	{
		auto* state = Find(dungeon);
		if (!state || state->destroying) return;
		const auto id = state->id;
		const auto map = state->mapHandle;
		// Capture every relation before callbacks, then close entry to this
		// instance. Party/DirtyTag observers may retire or replace the owner.
		std::vector<entt::entity> parties;
		parties.reserve(state->partyCounts.size());
		for (const auto& row : state->partyCounts) parties.push_back(row.first);
		std::vector<entt::entity> members;
		members.reserve(state->members.size() + state->monsters.size());
		members.insert(members.end(), state->members.begin(), state->members.end());
		members.insert(members.end(), state->monsters.begin(), state->monsters.end());
		state->destroying = true;
		state->partyCounts.clear(); state->members.clear(); state->monsters.clear();
		CancelDeadEvent(*state);
		ClearRegen(dungeon);
		ecs::MapWorld::instance().Activities().CancelOwner(dungeon);

		for (const auto party : parties)
		{
			if (!g_registry.valid(party)) continue;
			const auto* relation = g_registry.try_get<ecs::PartyState>(party);
			if (!relation || relation->dungeon == dungeon) PartySystem::SetDungeon(party, entt::null);
		}
		for (const auto member : members)
		{
			if (!g_registry.valid(member)) continue;
			auto* relation = g_registry.try_get<ecs::DungeonMembership>(member);
			if (!relation || relation->dungeon != dungeon) continue;
			relation->dungeon = entt::null;
			g_registry.emplace_or_replace<ecs::DirtyTag>(member);
		}
		// A replacement component or entity belongs to its creating callback.
		const auto* current = Find(dungeon);
		if (current && current->destroying && current->id == id && current->mapHandle == map)
			g_registry.destroy(dungeon);
	}

	bool HasLivePlayers(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return false;

		const auto map = state->mapHandle;
		if (!map)
			return false;

		struct FFindPlayer
		{
			bool found { false };

			void operator()(entt::entity e)
			{
				if (!found && ecs::IsCharacter(e) && ecs::PlayerRuntime::IsPC(e))
					found = true;
			}
		} f;

		ecs::ForEachInMap(g_registry, map, f);
		return f.found;
	}

	void IncMember(entt::entity dungeon, entt::entity character)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state || state->destroying || character == entt::null)
			return;

		state->members.insert(character);

		CancelDeadEvent(*state);
	}

	void DecMember(entt::entity dungeon, entt::entity character)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state || state->destroying)
			return;

		auto it = state->members.find(character);

		if (it == state->members.end())
			return;

		state->members.erase(it);

		if (state->members.empty())
			ArmDeadEvent(dungeon, *state);
	}

	void IncPartyMember(entt::entity dungeon, entt::entity pParty, entt::entity character)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state || state->destroying)
			return;

		auto it = state->partyCounts.find(pParty);

		if (it != state->partyCounts.end())
			it->second++;
		else
			state->partyCounts.emplace(pParty, 1);

		IncMember(dungeon, character);
	}

	void DecPartyMember(entt::entity dungeon, entt::entity pParty, entt::entity character)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state || state->destroying)
			return;

		auto it = state->partyCounts.find(pParty);

		if (it == state->partyCounts.end())
			LOG_ERROR("cannot find party");
		else
		{
			it->second--;

			// Defensive: a counter that was never armed must still release.
			if (it->second <= 0)
				QuitParty(dungeon, pParty);
		}

		DecMember(dungeon, character);
	}

	void AddMonster(entt::entity dungeon, entt::entity monster)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state || monster == entt::null)
			return;

		state->monsters.insert(monster);
	}

	void RemoveMonster(entt::entity monster)
	{
		if (monster == entt::null || !g_registry.valid(monster))
			return;

		const auto* membership = g_registry.try_get<ecs::DungeonMembership>(monster);
		if (!membership || membership->dungeon == entt::null)
			return;

		ecs::DungeonState* state = Find(membership->dungeon);
		if (state)
			state->monsters.erase(monster);
	}

	int32_t CountMonster(entt::entity dungeon, uint32_t vnum)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return 0;

		// Handles whose entity is gone are dropped here, so a monster destroyed
		// outside the kill path cannot leave the count behind.
		int32_t count = 0;

		for (auto it = state->monsters.begin(); it != state->monsters.end(); )
		{
			const entt::entity monster = *it;

			if (monster == entt::null || !g_registry.valid(monster) ||
				CombatSystem::IsDead(monster) || GetMemberDungeon(monster) != dungeon)
				it = state->monsters.erase(it);
			else
			{
				if (vnum == 0 || ecs::PlayerRuntime::GetRaceNum(monster) == vnum)
					++count;
				++it;
			}
		}

		return count;
	}

	entt::entity GetMemberDungeon(entt::entity e)
	{
		if (e == entt::null || !g_registry.valid(e))
			return entt::null;

		const auto* membership = g_registry.try_get<ecs::DungeonMembership>(e);
		if (!membership || membership->dungeon == entt::null)
			return entt::null;

		return IsValid(membership->dungeon) ? membership->dungeon : entt::null;
	}

	void SetMemberDungeon(entt::entity e, entt::entity pkDungeon)
	{
		if (e == entt::null || !g_registry.valid(e))
			return;

		if (pkDungeon != entt::null && !IsValid(pkDungeon))
			pkDungeon = entt::null;

		auto& membership = g_registry.get_or_emplace<ecs::DungeonMembership>(e);
		const entt::entity previous = membership.dungeon;

		if (previous == pkDungeon)
		{
			if (pkDungeon != entt::null)
				g_registry.emplace_or_replace<ecs::DirtyTag>(e);
			return;
		}

		if (pkDungeon != entt::null && previous != entt::null)
		{
			LOG_ERROR("{} is trying to reassigning dungeon (current {}, new dungeon {})", ecs::PlayerRuntime::GetName(e).data(), static_cast<uint32_t>(previous), static_cast<uint32_t>(pkDungeon));
		}

		if (previous != entt::null)
		{
			if (ecs::PlayerRuntime::IsPC(e))
			{
				const entt::entity party = ecs::SocialSystem::GetParty(e);
				if (party != entt::null)
					DecPartyMember(previous, party, e);
				else
					DecMember(previous, e);
			}
			else if (ecs::PlayerRuntime::IsMonster(e) || ecs::PlayerRuntime::IsStone(e))
			{
				RemoveMonster(e);
			}
		}

		membership.dungeon = pkDungeon;

		if (pkDungeon != entt::null)
		{
			if (ecs::PlayerRuntime::IsPC(e))
			{
				const entt::entity party = ecs::SocialSystem::GetParty(e);
				if (party != entt::null)
					IncPartyMember(pkDungeon, party, e);
				else
					IncMember(pkDungeon, e);
			}
			else if (ecs::PlayerRuntime::IsMonster(e) || ecs::PlayerRuntime::IsStone(e))
			{
				AddMonster(pkDungeon, e);
			}
		}
		g_registry.emplace_or_replace<ecs::DirtyTag>(e);
	}

	// The membership is only valid while the character is on the dungeon's map.
	// Legacy cleared it at entity destruction alone, so an ex-member stayed
	// counted and a one-member set could destroy an instance under the rest of
	// the party.
	void ClearMemberDungeonIfOtherMap(entt::entity e, int32_t mapIndex)
	{
		if (e == entt::null || !g_registry.valid(e))
			return;

		const auto* membership = g_registry.try_get<ecs::DungeonMembership>(e);
		if (!membership || membership->dungeon == entt::null)
			return;

		if (GetMapIndex(membership->dungeon) != mapIndex)
			SetMemberDungeon(e, entt::null);
	}

	namespace
	{
		struct FWarpToDungeon
		{
			entt::entity dungeon { entt::null };
			entt::entity party { entt::null };
			int32_t mapIndex { 0 };
			int32_t x { 0 };
			int32_t y { 0 };

			void operator () (entt::entity member)
			{
				ecs::SocialSystem::SetDungeon(member, dungeon);
				ecs::MovementSystem::SaveExitLocation(member);
				ecs::MovementSystem::WarpSet(member, x, y, mapIndex);
			}
		};

		struct FWarpToPosition
		{
			int32_t lMapIndex;
			int32_t x;
			int32_t y;
			FWarpToPosition(int32_t lMapIndex, int32_t x, int32_t y)
				: lMapIndex(lMapIndex), x(x), y(y)
				{}

			void operator()(entt::entity chEntity)
			{
				if (!ecs::IsCharacter(chEntity)) {
					return;
				}

				if (!ecs::PlayerRuntime::IsPC(chEntity)) {
					return;
				}
				if (ecs::PlayerRuntime::GetMapIndex(chEntity) == lMapIndex)
				{
					ecs::MovementSystem::Show(chEntity, lMapIndex, x, y, 0);
					ecs::MovementSystem::Stop(chEntity);
				}
				else
				{
					ecs::MovementSystem::WarpSet(chEntity, x,y,lMapIndex);
				}
			}
		};

		struct FExitDungeonLobby
		{
			uint8_t lobby;
			FExitDungeonLobby() : lobby(0) {};

			void operator()(entt::entity chEntity)
			{
				if (ecs::IsCharacter(chEntity))
				{

					if (ecs::PlayerRuntime::IsPC(chEntity))
					{
						if (lobby == 1)
						{
							ecs::MovementSystem::WarpSet(chEntity, 535400, 1428400);
						}
						else if (lobby == 2)
						{
							ecs::MovementSystem::WarpSet(chEntity, 536900, 1331400);
						}
						else if (lobby == 3)
						{
							ecs::MovementSystem::WarpSet(chEntity, 645800, 351400);
						}
					}
				}
			}
		};

		struct FCmdChat
		{
			FCmdChat(const char * psz) : m_psz(psz)
			{
			}

			void operator() (entt::entity chEntity)
			{
				if (ecs::IsCharacter(chEntity))
				{

					if (ecs::PlayerRuntime::IsPC(chEntity))
					{
						ecs::ChatSystem::Send(chEntity, CHAT_TYPE_COMMAND, "%s", m_psz);
					}
				}
			}

			const char * m_psz;
		};

		struct FNotice
		{
			FNotice(
#ifdef TEXTS_IMPROVEMENT
			uint32_t idx, bool big,
#endif
			const char * psz):
#ifdef TEXTS_IMPROVEMENT
			m_idx(idx), m_big(big),
#endif
			m_psz(psz)
			{
			}

			void operator() (entt::entity chEntity) {
				if (ecs::IsCharacter(chEntity)) {

					if (ecs::PlayerRuntime::IsPC(chEntity)) {
#ifdef TEXTS_IMPROVEMENT
						if (m_big == true)
						{
							ecs::ChatSystem::SendNew(chEntity, CHAT_TYPE_BIG_NOTICE, m_idx, "%s", m_psz);
						}
						else
						{
							ecs::ChatSystem::SendNew(chEntity, CHAT_TYPE_NOTICE, m_idx, "%s", m_psz);
						}
#else
						ecs::ChatSystem::Send(chEntity, CHAT_TYPE_NOTICE, "%s", m_psz);
#endif
					}
				}
			}

#ifdef TEXTS_IMPROVEMENT
			uint32_t m_idx;
			bool m_big;
#endif
			const char * m_psz;
		};

		void KillForCleanup(entt::entity character)
		{
			// Administrative cleanup must remove protected bosses too, without
			// replaying a player's old damage ledger as another quest kill.
			auto& flags = g_registry.get_or_emplace<ecs::CharacterRuntimeFlagsComponent>(character);
			SET_BIT(flags.instantFlag, INSTANT_FLAG_NO_REWARD);
			CombatSystem::SetInvincible(character, false);
			CombatSystem::Dead(character);
		}

		struct KillDungeonCharacter
		{
			void operator () (entt::entity character)
			{
				if (!ecs::IsCharacter(character))
					return;

				if (!ecs::PlayerRuntime::IsPC(character) && !ecs::PlayerRuntime::IsPet(character) && !ecs::PlayerRuntime::IsMount(character)
#ifdef __NEWPET_SYSTEM__
					 && !ecs::PlayerRuntime::IsNewPet(character)
#endif
				)
				{
					KillForCleanup(character);
				}
			}
		};

		struct KillMonsterOrStone
		{
			void operator () (entt::entity character)
			{
				if (!ecs::IsCharacter(character))
					return;

				if (!ecs::PlayerRuntime::IsPC(character) && (ecs::PlayerRuntime::GetCharType(character) == CHAR_TYPE_MONSTER || ecs::PlayerRuntime::IsStone(character)))
				{
					KillForCleanup(character);
				}
			}
		};

#ifdef __DEFENSE_WAVE__
		struct KillHydraMonsterOrStone
		{
			void operator () (entt::entity character)
			{
				if (!ecs::IsCharacter(character))
					return;

				if (!ecs::PlayerRuntime::IsPC(character) && (ecs::PlayerRuntime::GetCharType(character) == CHAR_TYPE_MONSTER || ecs::PlayerRuntime::IsStone(character)))
				{
					int32_t racevnum = ecs::PlayerRuntime::GetRaceNum(character);
					if (racevnum != 3963 && racevnum != 3964)
					{
						KillForCleanup(character);
					}
				}
			}
		};
#endif

	}

	bool CreateAndJoinAt(entt::entity character, int32_t templateIndex, int32_t x, int32_t y)
	{
		if (!ecs::PlayerRuntime::IsPC(character) ||
			x < 0 || y < 0 || x > INT32_MAX / 100 || y > INT32_MAX / 100)
			return false;
		const auto origin = ecs::PlayerRuntime::GetMapIndex(character);
		const auto party = ecs::SocialSystem::GetParty(character);
		if (origin <= 0 || (party != entt::null &&
			PartySystem::GetLeaderPID(party) != ecs::PlayerRuntime::GetPlayerID(character)))
			return false;
		auto& manager = CDungeonManager::instance();
		const auto dungeon = manager.Create(templateIndex);
		if (dungeon == entt::null)
			return false;
		const auto map = Find(dungeon)->mapHandle;
		if (party == entt::null)
			Join_Coords(dungeon, character, x, y, origin);
		else
			JoinParty_Coords(dungeon, party, x, y, origin);
		const auto* state = Find(dungeon);
		if (!state || state->mapHandle != map || !IsValid(dungeon)) return false;
		if (!state->members.empty()) return true;
		if (!HasLivePlayers(dungeon))
			manager.Destroy(state->id);
		return false;
	}

	static void ExpireEmptyEntry(entt::entity dungeon, ecs::map::MapHandle map)
	{
		auto* state = Find(dungeon);
		if (state && state->mapHandle == map && IsValid(dungeon) && state->members.empty() &&
			!state->deadEvent && !HasLivePlayers(dungeon))
			ArmDeadEvent(dungeon, *state);
	}

	bool Join_Coords(entt::entity dungeon, entt::entity character, int32_t X, int32_t Y, int32_t index)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return false;

		const auto map = state->mapHandle;
		if (character == entt::null || !g_registry.valid(character) || !map)
		{
			LOG_ERROR("CDungeon: invalid character or missing map handle for map {}", state->mapIndex);
			ExpireEmptyEntry(dungeon, map);
			return false;
		}

		if (ecs::MovementSystem::WarpSetWithSavedExit(character, X * 100, Y * 100, state->mapIndex) && IsValid(dungeon))
		{
			ecs::SocialSystem::SetDungeon(character, dungeon);
			return IsValid(dungeon) && g_registry.valid(character);
		}
		ExpireEmptyEntry(dungeon, map);
		return false;
	}

	void JoinParty_Coords(entt::entity dungeon, entt::entity pParty, int32_t X, int32_t Y, int32_t index)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		if (!state->mapHandle)
		{
			LOG_ERROR("CDungeon: missing handle for map {}", state->mapIndex);
			return;
		}

		const auto map = state->mapHandle;
		std::vector<entt::entity> members;
		auto collect = [&](entt::entity member) { members.push_back(member); };
		PartySystem::ForEachOnMapMember(pParty, collect, index);
		for (const auto member : members)
			if (ecs::PlayerRuntime::IsPC(member) && ecs::SocialSystem::GetParty(member) == pParty &&
				ecs::PlayerRuntime::GetMapIndex(member) == index && IsValid(dungeon))
				Join_Coords(dungeon, member, X, Y, index);
		if (const auto* current = Find(dungeon); current && current->partyCounts.contains(pParty))
			PartySystem::SetDungeon(pParty, dungeon);
		else
			ExpireEmptyEntry(dungeon, map);
	}

	void JoinParty(entt::entity dungeon, entt::entity pParty)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto mapIndex = state->mapIndex;
		const auto* geometry = ecs::MapWorld::instance().MapRuntime().GeometryOf(state->mapHandle);
		if (!geometry) {
			LOG_ERROR("CDungeon: geometry unavailable for map {}", state->mapIndex);
			return;
		}

		const auto spawnX = geometry->spawnX, spawnY = geometry->spawnY;
		PartySystem::SetDungeon(pParty, dungeon); // @warme011 the begin of the nightmare

		FWarpToDungeon f;
		f.dungeon = dungeon;
		f.party = pParty;
		f.mapIndex = mapIndex;
		f.x = spawnX;
		f.y = spawnY;

		PartySystem::ForEachOnlineMember(pParty, f);
	}

	void QuitParty(entt::entity dungeon, entt::entity pParty)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		PartySystem::SetDungeon(pParty, entt::null);

		auto it = state->partyCounts.find(pParty); // @warme011 boom! crash!
		if (it != state->partyCounts.end())
			state->partyCounts.erase(it);
	}

	void SetFlag(entt::entity dungeon, std::string name, int32_t value)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		auto it = state->flags.find(name);
		if (it != state->flags.end())
		{
			it->second = value;
		}
		else
		{
			state->flags.insert(make_pair(name, value));
		}
	}

	int GetFlag(entt::entity dungeon, std::string name)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return 0;

		auto it = state->flags.find(name);
		if (it != state->flags.end())
			return it->second;
		else
			return 0;
	}

	// Unique mobs are held by entity. A pointer outlived its mob whenever the mob
	// was destroyed without DeadCharacter hearing about it, and the next read went
	// through freed memory; a stale handle just stops being valid.
	void SetUnique(entt::entity dungeon, const char* key, uint32_t vid)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const entt::entity mob = ecs::PlayerRuntime::FindByVID(vid);
		if (mob == entt::null) {
			LOG_ERROR("Unknown monster: {} for dungeon {}.", vid, state->mapIndex);
			return;
		}

		state->uniqueMobs.insert(std::make_pair(std::string(key), mob));
		AffectSystem::AddAffect(mob, AFFECT_DUNGEON_UNIQUE, POINT_NONE, 0, AFF_DUNGEON_UNIQUE, 65535, 0, true);
	}

	void KillUnique(entt::entity dungeon, std::string_view key)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const std::string keyString(key);
		auto it = state->uniqueMobs.find(keyString);
		if (it == state->uniqueMobs.end())
		{
			LOG_ERROR("Unknown get unique: {} for dungeon {}.", keyString.c_str(), state->mapIndex);
			return;
		}

		const entt::entity mob = it->second;
		state->uniqueMobs.erase(it);
		CombatSystem::Dead(mob);
	}

	int32_t GetUniqueVid(entt::entity dungeon, std::string_view key)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return -1;

		const std::string keyString(key);
		auto it = state->uniqueMobs.find(keyString);
		if (it == state->uniqueMobs.end())
		{
			LOG_TRACE("Unknown get unique: {} for dungeon {}.", keyString.c_str(), state->mapIndex);
			return -1;
		}

		if (it->second == entt::null || !g_registry.valid(it->second))
			return -1;

		return static_cast<int32_t>(ecs::PlayerRuntime::GetPacketVID(it->second));
	}

	void DeadCharacter(entt::entity dungeon, entt::entity character)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		if (!ecs::PlayerRuntime::IsPC(character))
		{
			if (AffectSystem::FindAffect(character, AFFECT_DUNGEON_UNIQUE)) {
				auto it = state->uniqueMobs.begin();
				for ( ; it != state->uniqueMobs.end(); ) {
					if (it->second == character)
					{
						it = state->uniqueMobs.erase(it);
						break;
					}
					else
					{
						++it;
					}
				}
			}
		}
	}

	bool IsUniqueDead(entt::entity dungeon, std::string_view key)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return false;

		const std::string keyString(key);
		auto it = state->uniqueMobs.find(keyString);
		if (it == state->uniqueMobs.end())
		{
			LOG_ERROR("Unknown unique: {} for dungeon {}.", keyString.c_str(), state->mapIndex);
			return false;
		}

		return CombatSystem::IsDead(it->second);
	}

	entt::entity SpawnMob(entt::entity dungeon, int32_t vnum, int32_t x, int32_t y, int32_t dir)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return entt::null;

		const auto* geometry = ecs::MapWorld::instance().MapRuntime().GeometryOf(state->mapHandle);
		if (!geometry) {
			LOG_ERROR("cannot find map by index {}", state->mapIndex);
			return entt::null;
		}

		const entt::entity mob = CHARACTER_MANAGER::instance().SpawnMobEntity(vnum, state->mapIndex, geometry->baseX+x*100, geometry->baseY+y*100, 0, false, dir == 0 ? -1 : dir);

		if (mob != entt::null)
		{
			ecs::SocialSystem::SetDungeon(mob, dungeon);
		}
		else
		{
			LOG_ERROR("cannot spawn: vnum({}), x({}), y({}), dir({}) inside the map {}", vnum, x, y, dir, state->mapIndex);
		}

		return mob;
	}

	void SpawnRegen(entt::entity dungeon, const char* filename, bool once)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		if (!filename)
		{
			LOG_ERROR("CDungeon::SpawnRegen(filename=NULL, once={}) - m_lMapIndex[{}]", once, state->mapIndex);
			return;
		}

		const auto* geometry = ecs::MapWorld::instance().MapRuntime().GeometryOf(state->mapHandle);
		if (!geometry)
		{
			LOG_ERROR("CDungeon::SpawnRegen(filename={}, once={}) - m_lMapIndex[{}]", filename, once, state->mapIndex);
			return;
		}

		regen_do(filename, state->mapIndex, geometry->baseX, geometry->baseY, dungeon, once);
	}

	void ClearRegen(entt::entity dungeon)
	{
		if (!Find(dungeon))
			return;
		ecs::MapWorld::instance().SpawnRuntime().EraseDungeon(dungeon);
	}

	void KillAll(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto map = state->mapHandle;
		if (!map)
		{
			LOG_ERROR("CDungeon: missing handle for map {}", state->mapIndex);
			return;
		}

		KillDungeonCharacter f;
		ecs::ForEachInMap(g_registry, map, f);
	}

	void KillAllMonsters(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto map = state->mapHandle;
		if (!map)
		{
			LOG_ERROR("CDungeon: missing handle for map {}", state->mapIndex);
			return;
		}

		KillMonsterOrStone f;
		ecs::ForEachInMap(g_registry, map, f);
	}

#ifdef __DEFENSE_WAVE__
	void KillAllMonstersHydra(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto map = state->mapHandle;
		if (!map)
		{
			LOG_ERROR("CDungeon: missing handle for map {}", state->mapIndex);
			return;
		}

		KillHydraMonsterOrStone f;
		ecs::ForEachInMap(g_registry, map, f);
	}
#endif

	void ExitAllLobby(entt::entity dungeon, uint8_t lobby)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto map = state->mapHandle;
		if (!map)
		{
			LOG_ERROR("cannot find map by index {}", state->mapIndex);
			return;
		}

		FExitDungeonLobby f;
		f.lobby = lobby;
		// WarpSet releases dungeon membership synchronously. The last departure
		// must schedule the completed instance's retirement deadline.
		state->completed = true;
		ecs::ForEachInMap(g_registry, map, f);
	}

	void CmdChat(entt::entity dungeon, const char* msg)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto map = state->mapHandle;
		if (!map)
		{
			LOG_ERROR("cannot find map by index {}", state->mapIndex);
			return;
		}

		FCmdChat f(msg);
		ecs::ForEachInMap(g_registry, map, f);
	}

	void Notice(
		entt::entity dungeon,
#ifdef TEXTS_IMPROVEMENT
		uint32_t idx,
#endif
		const char* msg
#ifdef TEXTS_IMPROVEMENT
		, bool big
#endif
	)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		LOG_INFO("XXX Dungeon Notice {} {}", static_cast<uint32_t>(dungeon), msg);
		const auto pMap = state->mapHandle;
		if (!pMap)
		{
			LOG_ERROR("cannot find map by index {}", state->mapIndex);
			return;
		}

		FNotice f(
#ifdef TEXTS_IMPROVEMENT
		idx, big,
#endif
		msg);
		ecs::ForEachInMap(g_registry, pMap, f);
	}

	void JumpAll(entt::entity dungeon, int32_t idx, int32_t x, int32_t y)
	{
		x *= 100;
		y *= 100;

		const auto pMap = ecs::MapHandleForIndex(idx);
		if (!pMap)
		{
			LOG_ERROR("cannot find map by index {}", idx);
			return;
		}

		FWarpToPosition f(idx, x, y);

		ecs::ForEachInMap(g_registry, pMap, f);
	}

#ifdef __DEFENSE_WAVE__
	struct SUpdateMastHp
	{
		SUpdateMastHp(int64_t value) : m_value(value) {}

		void operator () (entt::entity chEntity)
		{
			if (ecs::IsCharacter(chEntity))
			{

				if (ecs::PlayerRuntime::IsPC(chEntity))
				{
					ecs::ChatSystem::Send(chEntity, CHAT_TYPE_COMMAND, "BINARY_Update_Mast_HP %lld", static_cast<long long>(m_value));
				}
			}
		}

		int64_t m_value;
	};

	entt::entity GetMast(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		return state ? state->mast : entt::null;
	}

	void SetMast(entt::entity dungeon, entt::entity mast)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (state)
			state->mast = mast;
	}

	void UpdateMastHP(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto map = state->mapHandle;
		if (!map)
		{
			LOG_ERROR("cannot find map by index {}", state->mapIndex);
			return;
		}

		const entt::entity mast = GetMast(dungeon);
		if (ecs::PlayerRuntime::IsValid(mast))
		{
			SUpdateMastHp f(ecs::PlayerRuntime::GetHP(mast));
			ecs::ForEachInMap(g_registry, map, f);
		}
	}

	void RestoreMastPartialHP(entt::entity dungeon)
	{
		ecs::DungeonState* state = Find(dungeon);
		if (!state)
			return;

		const auto map = state->mapHandle;
		if (!map)
		{
			LOG_ERROR("cannot find map by index {}", state->mapIndex);
			return;
		}

		const entt::entity mast = GetMast(dungeon);
		if (ecs::PlayerRuntime::IsValid(mast))
		{
			int64_t hp = ecs::PlayerRuntime::GetHP(mast);
			int32_t add = 600000;
			if (hp + add >= 12000000)
			{
				ecs::PlayerRuntime::SetHP(mast, 12000000);
			}
			else
			{
				ecs::PlayerRuntime::SetHP(mast, hp + add);
			}

			SUpdateMastHp f(ecs::PlayerRuntime::GetHP(mast));
			ecs::ForEachInMap(g_registry, map, f);
		}
	}
#endif
}

entt::entity CDungeonManager::Create(int32_t lOriginalMapIndex)
{
	const auto instance = ecs::MapInstances().Create(ecs::MapHandleForIndex(lOriginalMapIndex));
	const auto lMapIndex = instance.index;

	if (!lMapIndex)
	{
		LOG_INFO("Fail to Create Dungeon : OrginalMapindex {} NewMapindex {}", lOriginalMapIndex, lMapIndex);
		return entt::null;
	}

	// <Factor> TODO: Change id assignment, or drop it
	DungeonSystem::IdType id = next_id_++;
	while (Find(id) != entt::null) {
		id = next_id_++;
	}

	const entt::entity dungeon = g_registry.create();
	auto& state = g_registry.emplace<ecs::DungeonState>(dungeon);

	state.id = id;
	state.originalMapIndex = lOriginalMapIndex;
	state.mapIndex = lMapIndex;
	state.mapHandle = instance.map;

	DungeonSystem::Initialize(dungeon);

	m_map_pkDungeon.insert(std::make_pair(id, dungeon));
	m_map_pkMapDungeon[lMapIndex] = dungeon;

	return dungeon;
}

void CDungeonManager::Destroy(DungeonSystem::IdType dungeon_id)
{
	LOG_INFO("DUNGEON destroy : map index {}", dungeon_id);

	const entt::entity dungeon = Find(dungeon_id);
	if (dungeon == entt::null) {
		return;
	}

	ecs::DungeonState* state = DungeonSystem::Find(dungeon);
	const int32_t lMapIndex = state ? state->mapIndex : 0;
	const auto mapHandle = state ? state->mapHandle : ecs::map::MapHandle{};

	m_map_pkDungeon.erase(dungeon_id);

	if (const auto it = m_map_pkMapDungeon.find(lMapIndex); it != m_map_pkMapDungeon.end() && it->second == dungeon)
		m_map_pkMapDungeon.erase(it);

	// The state and its relations go first: the map drain below would
	// otherwise re-enter a half-dead instance through the memberships.
	DungeonSystem::Destroy(dungeon);

	uint32_t server_timer_arg = lMapIndex;
	const auto currentMap = ecs::MapHandleForIndex(lMapIndex);
	if (!currentMap || currentMap == mapHandle) quest::CQuestManager::instance().CancelServerTimers(server_timer_arg);

	ecs::MapInstances().Retire(mapHandle);
}

entt::entity CDungeonManager::Find(DungeonSystem::IdType dungeon_id)
{
	auto it = m_map_pkDungeon.find(dungeon_id);
	if (it == m_map_pkDungeon.end())
		return entt::null;

	ecs::DungeonState* state = DungeonSystem::Find(it->second);
	if (!state || state->id != dungeon_id)
		return entt::null;

	return it->second;
}

entt::entity CDungeonManager::FindByMapIndex(int32_t lMapIndex)
{
	auto it = m_map_pkMapDungeon.find(lMapIndex);
	if (it == m_map_pkMapDungeon.end()) {
		return entt::null;
	}

	ecs::DungeonState* state = DungeonSystem::Find(it->second);
	if (!state || state->mapIndex != lMapIndex || !ecs::MapInstances().Current(state->mapHandle))
		return entt::null;

	return it->second;
}

CDungeonManager::CDungeonManager()
	: next_id_(0)
{
}

CDungeonManager::~CDungeonManager()
{
}

bool TypedDungeonEntryPlan::Dispatch(entt::entity member, int32_t origin) const
{
    if (!ecs::PlayerRuntime::IsPC(member) || ecs::PlayerRuntime::GetMapIndex(member) != origin ||
        !DungeonSystem::IsValid(dungeon))
        return false;
    const auto oldWarp = ecs::MovementSystem::GetWarpLocation(member);
    if (beforeWarp) beforeWarp(member);
    if (DungeonSystem::Join_Coords(dungeon, member, x, y, origin))
        return true;
    if (beforeWarp && g_registry.valid(member))
        ecs::MovementSystem::SetWarpLocationRaw(member, oldWarp.mapIndex, oldWarp.x, oldWarp.y);
    return false;
}

bool TypedDungeonEntryPlan::PublishFree(entt::entity leader) const
{
    const auto party = ecs::SocialSystem::GetParty(leader);
    const auto origin = ecs::PlayerRuntime::GetMapIndex(leader);
    std::vector<entt::entity> group;
    auto collect = [&](entt::entity member) { group.push_back(member); };
    if (party != entt::null) PartySystem::ForEachOnMapMember(party, collect, origin);
    else collect(leader);
    bool any = false;
    bool leaderJoined = false;
    for (const auto member : group) {
        if (ecs::SocialSystem::GetParty(member) != party || !Dispatch(member, origin)) continue;
        if (entered) entered(member);
        any = true;
        if (member == leader) leaderJoined = true;
    }
    if (any && DungeonSystem::IsValid(dungeon)) {
        if (party != entt::null) PartySystem::SetDungeon(party, dungeon);
        if (handedOff) handedOff();
        if (start && DungeonSystem::IsValid(dungeon)) start();
    } else if (cancel) cancel();
    return leaderJoined;
}
