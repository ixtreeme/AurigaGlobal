#include "stdafx.h"
#include "../ecs/SpatialHelpers.hpp"
#include "../ecs/systems/ViewSystem.hpp"
#include "../ecs/systems/VisibilitySystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/AIHelpers.hpp"
#include <Core/Logging.hpp>
#include "constants.h"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/map/TerrainRegion.hpp"
#include "../ecs/services/BuildingCollisionService.hpp"
#include "buffer_manager.h"
#include "config.h"
#include "packet.h"
#include "char_interface.hpp"
#include "char_manager.h"
#include "../ecs/CharacterAccessors.hpp"
#include "guild.h"
#include "guild_manager.h"
#include "desc.h"
#include "desc_manager.h"
#include "desc_client.h"
#include "questmanager.h"
#include "building.h"
#include "../ecs/CBuildingRegistry.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/services/EntityNetworkDispatch.hpp"
#include "../ecs/services/SpatialService.hpp"
#include "../ecs/components/identity_components.hpp"
#include "../ecs/components/spatial_components.hpp"
#include "../ecs/components/transform_components.hpp"
#include "../ecs/components/visibility_components.hpp"
#include "../item/TypedQuestItems.hpp"
#include <item/GuildConstruction.hpp>
#include <exception>

enum
{
	// ADD_SUPPLY_BUILDING
	BUILDING_INCREASE_GUILD_MEMBER_COUNT_SMALL = 14061,
	BUILDING_INCREASE_GUILD_MEMBER_COUNT_MEDIUM = 14062,
	BUILDING_INCREASE_GUILD_MEMBER_COUNT_LARGE = 14063,
	// END_OF_ADD_SUPPLY_BUILDING

	FLAG_VNUM = 14200,
	WALL_DOOR_VNUM	= 14201,
	WALL_BACK_VNUM	= 14202,
	WALL_LEFT_VNUM	= 14203,
	WALL_RIGHT_VNUM	= 14204,
};

using namespace building;


namespace {
void LandOwner() { if (auto* world=ecs::MapWorld::instance_ptr()) world->MapRuntime().RequireOwner(); }
void LandMutable() { LandOwner(); ecs::map::queries::RequireMutable(); }
ecs::LandState* RawLand(entt::entity land) {
    LandOwner(); return g_registry.valid(land)?g_registry.try_get<ecs::LandState>(land):nullptr;
}
bool SameData(const TLand& a,const TLand& b) {
    return a.dwID==b.dwID&&a.dwGuildID==b.dwGuildID&&a.lMapIndex==b.lMapIndex&&a.x==b.x&&a.y==b.y&&
        a.width==b.width&&a.height==b.height&&a.bGuildLevelLimit==b.bGuildLevelLimit&&a.dwPrice==b.dwPrice;
}
bool ActiveMap(ecs::map::MapHandle map,int32_t index) {
    auto* world=ecs::MapWorld::instance_ptr();
    return world&&map&&world->MapRuntime().Valid(map)&&!world->MapRuntime().IsDraining(map)&&world->MapRuntime().Find(index)==map;
}
bool MetadataCurrent(const LandSnapshot& snapshot, bool checkRevision = true) {
    if (!LandSystem::IsValid(snapshot.entity)) return false;
    const auto* state = RawLand(snapshot.entity);
    return state->data.dwID == snapshot.id && state->data.dwGuildID == snapshot.owner &&
        state->map == snapshot.map && (!checkRevision || state->revision == snapshot.revision);
}
std::vector<entt::entity> LandObjects(entt::entity land) {
    std::vector<entt::entity> objects;const auto* state=RawLand(land);if(!state)return objects;
    objects.reserve(state->objectsByID.size());for(const auto& [id,object]:state->objectsByID)objects.push_back(object);return objects;
}
bool RelatedObject(entt::entity object,entt::entity land) {
    const auto* state=g_registry.valid(object)?g_registry.try_get<ecs::BuildingState>(object):nullptr;
    return state&&state->land==land;
}
bool OwnNPC(entt::entity npc,entt::entity object) {
    const auto* origin=g_registry.valid(npc)?g_registry.try_get<ecs::BuildingNPCOrigin>(npc):nullptr;
    return ecs::IsCharacter(npc)&&origin&&origin->object==object;
}
bool DiscardNPC(entt::entity npc,entt::entity object) {
    if(!ecs::IsCharacter(npc))return false;
    const auto* origin=g_registry.try_get<ecs::BuildingNPCOrigin>(npc);
    return !origin||origin->object==object;
}
void SetGuildMemberBonus(uint32_t guildID, int32_t mapIndex, int bonus, entt::entity retiring = entt::null) {
    if (!guildID) return;
    if (!bonus && retiring != entt::null) {
        // A callback may already have published a successor altar. An older
        // actor may release its own contribution without erasing that one.
        for (const auto other : g_registry.view<ecs::BuildingState>()) {
            const auto& state = g_registry.get<ecs::BuildingState>(other);
            if (other != retiring && !state.destroying && state.effectGuildId == guildID &&
                state.guildId == guildID && LandSystem::GetOwner(state.land) == guildID)
                return;
        }
    }
    auto* guild = CGuildManager::instance().FindGuild(guildID);
    if (!guild) return;
    guild->SetMemberCountBonus(bonus);
    guild = CGuildManager::instance().FindGuild(guildID);
    if (guild && map_allow_find(mapIndex)) guild->BroadcastMemberCountBonus();
}
void RetireLandContents(entt::entity land) {
    auto* state=RawLand(land);if(!state||state->destroying)return;
    state->destroying=true;++state->revision;
    const auto objects=LandObjects(land);state->objectsByID.clear();state->objectsByVID.clear();
    if(auto* manager=CManager::instance_ptr())manager->UnregisterLand(land);
    // Detach the complete retiring cohort before any first actor callback can
    // publish a successor using one of its DB IDs or VIDs.
    for (const auto object : objects) if (RelatedObject(object,land)) {
        if (auto* manager=CManager::instance_ptr()) manager->UnregisterObject(object);
        ecs::CBuildingRegistry::Unregister(ObjectSystem::GetID(object),object);
    }
    std::exception_ptr failure;
    for(const auto object:objects)if(RelatedObject(object,land)){
        try{ObjectSystem::Destroy(object);}catch(...){if(!failure)failure=std::current_exception();}
    }
    if(failure)std::rethrow_exception(failure);
}
bool LiveDesc(LPDESC desc,entt::entity actor) {
    auto* manager=DESC_MANAGER::instance_ptr();
    return manager&&manager->GetClientSet().contains(desc)&&ecs::IsCharacter(actor)&&desc->GetEntity()==actor;
}
}

namespace building::ObjectSystem
{
namespace
{
const ecs::BuildingState* State(entt::entity object)
{
    return g_registry.valid(object) ? g_registry.try_get<ecs::BuildingState>(object) : nullptr;
}

std::optional<ecs::map::TerrainRegionRect> CollisionRegion(int32_t x, int32_t y,
    const TObjectProto& prototype, float rotation)
{
    if (!std::isfinite(rotation) || double(rotation) < double(INT32_MIN) || double(rotation) > double(INT32_MAX))
        return {};
    const int64_t sx = int64_t{x} + prototype.lRegion[0], sy = int64_t{y} + prototype.lRegion[1];
    const int64_t ex = int64_t{x} + prototype.lRegion[2], ey = int64_t{y} + prototype.lRegion[3];
    if (!std::in_range<int32_t>(sx) || !std::in_range<int32_t>(sy) ||
        !std::in_range<int32_t>(ex) || !std::in_range<int32_t>(ey))
        return {};
    return ecs::map::TerrainRegionRect{int32_t(sx), int32_t(sy), int32_t(ex), int32_t(ey), int32_t(rotation)};
}

void SetGuildBonus(uint32_t guildID, int32_t mapIndex, int bonus, entt::entity retiring = entt::null)
{
    SetGuildMemberBonus(guildID, mapIndex, bonus, retiring);
}

int MemberBonus(uint32_t vnum)
{
    switch (vnum) {
    case BUILDING_INCREASE_GUILD_MEMBER_COUNT_SMALL: return 6;
    case BUILDING_INCREASE_GUILD_MEMBER_COUNT_MEDIUM: return 12;
    case BUILDING_INCREASE_GUILD_MEMBER_COUNT_LARGE: return 18;
    default: return 0;
    }
}

bool RemoveAttributes(entt::entity object)
{
    // The preallocated ECS lease owns the original footprint even if this
    // building/prototype disappears. Failed removal queues that lease for retry.
    const bool released = ecs::building_collision::Release(object);
    if (State(object))
        g_registry.get<ecs::BuildingState>(object).attributesApplied = false;
    return released;
}
}

bool IsValid(entt::entity object)
{
    const auto* state = State(object);
    return state && !state->destroying && !g_registry.all_of<ecs::SpatialRetiring>(object);
}

uint32_t GetID(entt::entity object)
{
    const auto* state = State(object);
    return state ? state->objectId : 0;
}

uint32_t GetVID(entt::entity object)
{
    const auto* vid = g_registry.valid(object) ? g_registry.try_get<ecs::VIDComponent>(object) : nullptr;
    return vid ? vid->value : 0;
}

uint32_t GetVnum(entt::entity object)
{
    const auto* state = State(object);
    return state ? state->vnum : 0;
}

uint32_t GetGroup(entt::entity object)
{
    const auto* proto = CManager::instance().GetObjectProto(GetVnum(object));
    return proto ? proto->dwGroupVnum : 0;
}

entt::entity GetLand(entt::entity object)
{
    const auto* state=State(object);return state&&LandSystem::IsValid(state->land)?state->land:entt::null;
}

entt::entity GetNPCEntity(entt::entity object)
{
    const auto* state = State(object);
    return state && OwnNPC(state->npc, object) ? state->npc : entt::null;
}

entt::entity Create(const TObject& input, uint32_t vid)
{
    LandMutable();
    const auto data = input;
    const auto land = CManager::instance().FindLand(data.dwLandID);
    const auto landData = LandSystem::GetData(land);
    if (!landData || landData->lMapIndex != data.lMapIndex)
        return entt::null;
    if (data.dwID == 0 || vid == 0 || ecs::CBuildingRegistry::FindByID(data.dwID) != entt::null ||
        ecs::CBuildingRegistry::FindByVID(vid) != entt::null)
        return entt::null;
    const entt::entity object = g_registry.create();
    const auto rollback = [&] {
        ecs::CBuildingRegistry::Unregister(data.dwID, object);
        if (g_registry.valid(object))
            g_registry.destroy(object);
    };
    try {
        const auto prepare = [&]<class T>() {
            if (!g_registry.valid(object)) return false;
            g_registry.insert<T>(&object, &object + 1);
            return g_registry.valid(object) && g_registry.all_of<T>(object);
        };
        if (!prepare.template operator()<ecs::BuildingState>() ||
            !prepare.template operator()<ecs::Position>() ||
            !prepare.template operator()<ecs::MapIndex>() ||
            !prepare.template operator()<ecs::VIDComponent>() ||
            !IsValid(object) || !g_registry.all_of<ecs::BuildingState, ecs::Position,
                ecs::MapIndex, ecs::VIDComponent>(object)) {
            rollback();
            return entt::null;
        }
        if (!LandSystem::IsValid(land) || CManager::instance().FindLand(data.dwLandID) != land) {
            rollback();
            return entt::null;
        }
        // All state belongs to this generation from construction through teardown.
        auto& state = g_registry.get<ecs::BuildingState>(object);
        state.vnum = data.dwVnum;
        state.landId = data.dwLandID;
        state.objectId = data.dwID;
        state.life = data.lLife;
        state.rotationX = data.xRot;
        state.rotationY = data.yRot;
        state.rotationZ = data.zRot;
        state.land = land;
        state.map = RawLand(land)->map;
        state.guildId = LandSystem::GetOwner(land);
        g_registry.get<ecs::Position>(object) = {data.x, data.y, 0};
        g_registry.get<ecs::MapIndex>(object).value = data.lMapIndex;
        g_registry.get<ecs::VIDComponent>(object).value = vid;
        if (!ecs::CBuildingRegistry::Register(data.dwID, vid, object)) {
            rollback();
            return entt::null;
        }
        return object;
    } catch (...) {
        rollback();
        throw;
    }
}

void Destroy(entt::entity object)
{
    LandMutable();
    if (!IsValid(object))
        return;
    const auto state = *State(object);
    const auto* placement = g_registry.try_get<ecs::MapIndex>(object);
    const int32_t mapIndex = placement ? placement->value : 0;
    g_registry.get<ecs::BuildingState>(object).destroying = true;
    g_registry.get<ecs::BuildingState>(object).effectGuildId = 0;
    // Remove every lookup before DEL/NPC callbacks; a replacement with the same
    // DB ID or VID is not owned by this generation's cleanup.
    CManager::instance().UnregisterObject(object);
    ecs::CBuildingRegistry::Unregister(state.objectId, object);
    std::exception_ptr failure;
    const auto finish = [&](auto&& cleanup) {
        try { cleanup(); }
        catch (...) { if (!failure) failure = std::current_exception(); }
    };
    // Clear external effects before DEL/on_construct callbacks can replace this
    // building. Complete the remaining teardown even if a callback throws.
    finish([&] { RemoveAttributes(object); });
    if (state.effectGuildId)
        finish([&] { SetGuildBonus(state.effectGuildId, mapIndex, 0, object); });
    finish([&] {
        if (g_registry.valid(object) && !g_registry.all_of<ecs::SpatialRetiring>(object))
            g_registry.insert<ecs::SpatialRetiring>(&object, &object + 1);
    });
    finish([&] { ecs::SpatialService::RemoveEntity(g_registry, object); });
    finish([&] {
        if (OwnNPC(state.npc, object))
            CHARACTER_MANAGER::instance().DestroyCharacter(state.npc);
    });
    finish([&] { if (g_registry.valid(object)) g_registry.destroy(object); });
    if (failure)
        std::rethrow_exception(failure);
}

bool Show(entt::entity object, int32_t mapIndex, int32_t x, int32_t y)
{
    LandMutable();
    if (!IsValid(object))
        return false;
    const auto original = *State(object);
    const auto token = LandSystem::Capture(original.land);
    if (!token || !LandSystem::Current(*token) ||
        LandSystem::GetMapIndex(original.land) != mapIndex ||
        (original.map && original.map != token->map))
        return false;
    const auto current = [&] {
        const auto* state = State(object);
        return IsValid(object) && state->land == original.land && state->objectId == original.objectId &&
            state->map == token->map && state->vnum == original.vnum &&
            state->rotationX == original.rotationX && state->rotationY == original.rotationY &&
            state->rotationZ == original.rotationZ && LandSystem::Current(*token);
    };
    const auto* proto = CManager::instance().GetObjectProto(GetVnum(object));
    const std::optional<TObjectProto> copiedProto = proto ? std::optional<TObjectProto>{*proto} : std::nullopt;
    if (!copiedProto || !ecs::MapWorld::instance().SectorAt(mapIndex, x, y)) {
        LOG_ERROR("cannot find building prototype/sectree by {}x{} mapindex {}", x, y, mapIndex);
        return false;
    }
    const TObjectProto prototype = *copiedProto;
    const auto region = CollisionRegion(x, y, prototype, original.rotationZ);
    if (!region) return false;
    if (!ecs::building_collision::CanPlace(token->map)) return false;
    if (!LandSystem::Current(*token) || !IsValid(object)) return false;
    g_registry.get<ecs::BuildingState>(object).map = token->map;
    if (!RemoveAttributes(object)) return false;
    if (!current()) return false;
    ecs::SpatialService::RemoveEntity(g_registry, object);
    if (!current() || ecs::SpatialService::Owner(g_registry, object))
        return false;
    g_registry.get<ecs::BuildingState>(object).guildId = token->owner;
    if (!ecs::SpatialService::InsertEntity(g_registry, object, static_cast<uint32_t>(mapIndex), x, y, 0))
        return false;
    if (!current())
        return false;
    const auto* position = g_registry.try_get<ecs::Position>(object);
    const auto* map = g_registry.try_get<ecs::MapIndex>(object);
    if (!position || !map || position->x != x || position->y != y || map->value != mapIndex)
        return false;
    // The full-map operation validates/stages the complete footprint before
    // changing terrain. Failed collision publication never emits a building ADD.
    bool applied{};
    try { applied = ecs::building_collision::Apply(object, token->map, *region, ATTR_OBJECT); }
    catch (...) {
        const auto failure = std::current_exception();
        if (current()) try { ecs::SpatialService::RemoveEntity(g_registry, object); } catch (...) {}
        std::rethrow_exception(failure);
    }
    if (!applied) {
        if (current()) ecs::SpatialService::RemoveEntity(g_registry, object);
        return false;
    }
    if (!current()) return false;
    g_registry.get<ecs::BuildingState>(object).attributesApplied = true;
    ecs::VisibilitySystem::Refresh(g_registry, object);
    return current() && bool(ecs::SpatialService::Owner(g_registry, object));
}

void Reconstruct(entt::entity object, uint32_t vnum)
{
    LandMutable();
    if (!IsValid(object))
        return;
    const auto state = *State(object);
    const auto* position = g_registry.try_get<ecs::Position>(object);
    const auto* map = g_registry.try_get<ecs::MapIndex>(object);
    if (!position || !map)
        return;
    const auto location = *position;
    const int32_t mapIndex = map->value;
    const auto* region = ecs::MapWorld::instance().MapRuntime().Metadata().Region(mapIndex);
    const auto land = state.land;
    const auto token = LandSystem::Capture(land);
    if (!region || !token || !LandSystem::Current(*token) || state.map != token->map)
        return;
    const int32_t relativeX = location.x - region->MinX();
    const int32_t relativeY = location.y - region->MinY();
    LandSystem::RequestDeleteObject(land,state.objectId);
    if (!LandSystem::Current(*token)) return;
    LandSystem::RequestCreateObject(land,vnum, mapIndex, relativeX, relativeY,
        state.rotationX, state.rotationY, state.rotationZ, false);
}

void ApplySpecialEffect(entt::entity object)
{
    LandMutable();
    if (!IsValid(object))
        return;
    const auto state = *State(object);
    const auto token = LandSystem::Capture(state.land);
    // Every core loads DB building rows and needs the guild-capacity value,
    // including cores that do not host the parcel. World effects still require
    // the exact hosted map; an already bound retired map is never adopted.
    const auto landCurrent = [&] { return token && (token->map ? LandSystem::Current(*token) : MetadataCurrent(*token)); };
    if (!landCurrent() || (state.map && state.map != token->map)) return;
    const int32_t mapIndex = LandSystem::GetMapIndex(state.land);
    const auto current = [&] { return IsValid(object) && RelatedObject(object, state.land) && landCurrent(); };
    if (const int bonus = MemberBonus(state.vnum)) {
        const uint32_t guildID = token->owner;
        if (state.effectGuildId && state.effectGuildId != guildID) {
            g_registry.get<ecs::BuildingState>(object).effectGuildId = 0;
            SetGuildBonus(state.effectGuildId, mapIndex, 0, object);
            if (!current()) return;
        }
        g_registry.get<ecs::BuildingState>(object).guildId = guildID;
        g_registry.get<ecs::BuildingState>(object).effectGuildId = guildID;
        SetGuildBonus(guildID, mapIndex, bonus);
    }
}

void RegenNPC(entt::entity object)
{
    LandMutable();
    if (!IsValid(object) || GetNPCEntity(object) != entt::null)
        return;
    const auto land = GetLand(object);
    const auto token = LandSystem::Capture(land);
    if (!token || !LandSystem::Current(*token))
        return;
    g_registry.get<ecs::BuildingState>(object).guildId = token->owner;
    const auto state = *State(object);
    const auto* proto = CManager::instance().GetObjectProto(state.vnum);
    const auto* position = g_registry.try_get<ecs::Position>(object);
    const auto* map = g_registry.try_get<ecs::MapIndex>(object);
    if (!proto || !proto->dwNPCVnum || !position || !map || state.map != token->map ||
        map->value != LandSystem::GetMapIndex(land))
        return;
    const TObjectProto prototype = *proto;
    const auto location = *position;
    const int32_t mapIndex = map->value;
    const auto current = [&] {
        const auto* now = State(object);
        return IsValid(object) && now->land == land && now->map == token->map &&
            now->objectId == state.objectId && LandSystem::Current(*token);
    };
    if (!CGuildManager::instance().FindGuild(state.guildId))
        return;
    const float rotation = state.rotationZ * 2.0f * M_PI / 360.0f;
    const int npcX = int(prototype.lNPCX * cosf(rotation) + prototype.lNPCY * sinf(rotation));
    const int npcY = int(prototype.lNPCY * cosf(rotation) - prototype.lNPCX * sinf(rotation));
    const entt::entity npc = CHARACTER_MANAGER::instance().SpawnMobEntity(prototype.dwNPCVnum,
        mapIndex, location.x + npcX, location.y + npcY, location.z, false, int(state.rotationZ));
    if (!ecs::IsCharacter(npc)) {
        LOG_ERROR("Cannot create guild npc");
        return;
    }
    const auto discard = [&] { if (DiscardNPC(npc, object)) CHARACTER_MANAGER::instance().DestroyCharacter(npc); };
    if (!current() || GetNPCEntity(object) != entt::null) {
        discard();
        return;
    }
    if (const auto* origin = g_registry.try_get<ecs::BuildingNPCOrigin>(npc); origin && origin->object != object)
        return;
    const ecs::BuildingNPCOrigin origin{object};
    try {
        if (!g_registry.all_of<ecs::BuildingNPCOrigin>(npc))
            g_registry.storage<ecs::BuildingNPCOrigin>().push(npc, &origin);
    } catch (...) {
        discard();
        throw;
    }
    if (!current() || !OwnNPC(npc, object) || GetNPCEntity(object) != entt::null) {
        discard();
        return;
    }
    g_registry.get<ecs::BuildingState>(object).npc = npc;
    auto* guild = CGuildManager::instance().FindGuild(state.guildId);
    if (!guild) {
        g_registry.get<ecs::BuildingState>(object).npc = entt::null;
        discard();
        return;
    }
    ecs::SocialSystem::SetGuild(npc, guild);
    if (!current() || !OwnNPC(npc, object) || GetNPCEntity(object) != npc) return;
    guild = CGuildManager::instance().FindGuild(state.guildId);
    if (guild && MemberBonus(state.vnum)) {
        if (auto* pc = quest::CQuestManager::instance().GetPC(guild->GetMasterPID()))
            pc->SetFlag("alter_of_power.build_level", guild->GetLevel());
    }
}
}

////////////////////////////////////////////////////////////////////////////////////

bool building::RequestAltarUpgrade(entt::entity character, entt::entity npc, uint32_t prototype, std::function<void(bool)> done)
{
	namespace items = auriga::item;
	LandMutable();
	if (!ecs::IsCharacter(character) || !ecs::IsCharacter(npc))
		return false;
	const auto* guild = ecs::SocialSystem::GetGuild(character);
	if (!guild || guild != ecs::SocialSystem::GetGuild(npc) || guild->GetMasterPID() != ecs::PlayerRuntime::GetPlayerID(character))
		return false;
	const auto land = CManager::instance().FindLandByGuild(guild->GetID());
	const auto token = LandSystem::Capture(land);
	if (!token || !LandSystem::Current(*token))
		return false;
	const uint32_t guildID = guild->GetID();
	const uint32_t masterPID = guild->GetMasterPID();
	const auto object = LandSystem::FindObjectByNPC(land,npc);
	const auto* state = g_registry.valid(object) ? g_registry.try_get<ecs::BuildingState>(object) : nullptr;
	const auto* position = g_registry.valid(object) ? g_registry.try_get<ecs::Position>(object) : nullptr;
	const auto* map = g_registry.valid(object) ? g_registry.try_get<ecs::MapIndex>(object) : nullptr;
	if (!ObjectSystem::IsValid(object) || !state || !position || !map || ecs::PlayerRuntime::GetMapIndex(character) != map->value)
		return false;
	const auto building = *state;
	const auto location = *position;
	const int32_t mapIndex = map->value;
	if (building.map != token->map) return false;
	const auto* upgrade = items::FindGuildAltarUpgrade(building.vnum, prototype);
	const auto* region = ecs::MapWorld::instance().MapRuntime().Metadata().Region(mapIndex);
	if (!upgrade || !region || !LandSystem::PrepareCreateObject(land,prototype, mapIndex, location.x - region->MinX(),
		location.y - region->MinY(), building.rotationX, building.rotationY, building.rotationZ, false))
		return false;
	// Preparation may publish callbacks. Submit only the originally authorized
	// character, NPC, building, land and hosted-map generations.
	guild = ecs::IsCharacter(character) ? ecs::SocialSystem::GetGuild(character) : nullptr;
	if (!guild || guild->GetID() != guildID || guild->GetMasterPID() != masterPID ||
		ecs::PlayerRuntime::GetPlayerID(character) != masterPID || !LandSystem::Current(*token) ||
		!ObjectSystem::IsValid(object) || ObjectSystem::GetLand(object) != land ||
		ObjectSystem::GetNPCEntity(object) != npc || !OwnNPC(npc, object) ||
		ecs::SocialSystem::GetGuild(npc) != guild || ecs::PlayerRuntime::GetMapIndex(character) != mapIndex)
		return false;
	const auto [count, last] = LandSystem::ObjectRevision(land);
	const items::GuildConstruction change{token->id, guildID, prototype, mapIndex, location.x, location.y,
		building.rotationX, building.rotationY, building.rotationZ, count, last, upgrade->gold, true, building.objectId, building.vnum};
	std::vector<items::MissionItemAmount> costs;
	for (std::size_t index = 0; index < upgrade->amounts.size(); ++index)
		costs.push_back({items::GuildConstructionMaterials[index], 0, upgrade->amounts[index]});
	// This completion resumes a waiting quest. The SQL receipt is durable and
	// replicated independently: retirement cannot change its committed outcome.
	return RequestTypedGuildExchange(character, std::move(costs), upgrade->gold, items::GuildConstructionOutcome,
		items::EncodeGuildConstruction(change), std::move(done), {}, true).has_value();
}


namespace building::LandSystem {
bool IsValid(entt::entity land) {
    const auto* state=RawLand(land);auto* manager=CManager::instance_ptr();
    return state&&!state->destroying&&manager&&manager->FindLand(state->data.dwID)==land;
}
bool IsDestroying(entt::entity land) { const auto* state=RawLand(land);return !state||state->destroying; }
std::optional<TLand> GetData(entt::entity land) { return IsValid(land)?std::optional<TLand>{RawLand(land)->data}:std::nullopt; }
uint32_t GetID(entt::entity land){const auto data=GetData(land);return data?data->dwID:0;}
uint32_t GetOwner(entt::entity land){const auto data=GetData(land);return data?data->dwGuildID:0;}
int32_t GetMapIndex(entt::entity land){const auto data=GetData(land);return data?data->lMapIndex:0;}
std::optional<LandSnapshot> Capture(entt::entity land) {
    LandOwner();if(!IsValid(land))return {};
    auto* state=RawLand(land);auto* world=ecs::MapWorld::instance_ptr();
    // DB land metadata may arrive before hosted maps finish bootstrapping.
    // Once bound, a retired generation never silently adopts its replacement.
    if(!state->map&&world){
        const auto map=world->MapRuntime().Find(state->data.lMapIndex);
        if(map&&!world->MapRuntime().IsDraining(map)){LandMutable();state->map=map;++state->revision;}
    }
    return LandSnapshot{land,state->map,state->revision,state->data.dwID,state->data.dwGuildID};
}
bool Current(const LandSnapshot& snapshot,bool checkRevision) {
    return MetadataCurrent(snapshot,checkRevision)&&ActiveMap(snapshot.map,RawLand(snapshot.entity)->data.lMapIndex);
}
void Destroy(entt::entity land) {
    LandMutable();if(!RawLand(land)||RawLand(land)->destroying)return;
    std::exception_ptr failure;try{RetireLandContents(land);}catch(...){failure=std::current_exception();}
    if(g_registry.valid(land)&&g_registry.all_of<ecs::LandState>(land))g_registry.destroy(land);
    if(failure)std::rethrow_exception(failure);
}
void PutData(entt::entity land,const TLand* input) {
    LandMutable();if(!input||!IsValid(land))return;
    const auto data=*input;auto* state=RawLand(land);if(data.dwID!=state->data.dwID)return;
    const auto previous=state->data;const auto objects=LandObjects(land);
    state->data=data;++state->revision;
    if(previous.lMapIndex!=data.lMapIndex)state->map={};
    const auto token=Capture(land);
    const auto still=[&]{const auto* current=RawLand(land);return current&&!current->destroying&&current->revision==(token?token->revision:0)&&SameData(current->data,data);};
    if(previous.lMapIndex!=data.lMapIndex){
        for(const auto object:objects){if(!still())return;if(RelatedObject(object,land))ObjectSystem::Destroy(object);}
    }else if(previous.dwGuildID!=data.dwGuildID){
        for(const auto object:objects){
            if(!still())return;if(!RelatedObject(object,land)||!ObjectSystem::IsValid(object))continue;
            const auto before=g_registry.get<ecs::BuildingState>(object);
            g_registry.get<ecs::BuildingState>(object).npc=entt::null;
            g_registry.get<ecs::BuildingState>(object).guildId=data.dwGuildID;
            g_registry.get<ecs::BuildingState>(object).effectGuildId=0;
            if(before.effectGuildId)SetGuildMemberBonus(before.effectGuildId,previous.lMapIndex,0,object);
            if(OwnNPC(before.npc,object))CHARACTER_MANAGER::instance().DestroyCharacter(before.npc);
            if(!still())return;
            if(RelatedObject(object,land)&&ObjectSystem::IsValid(object))ObjectSystem::ApplySpecialEffect(object);
            if(!still())return;
            if(RelatedObject(object,land)&&ObjectSystem::IsValid(object))ObjectSystem::RegenNPC(object);
        }
    }
    if(!still()||!token||!Current(*token))return;
    if(data.dwGuildID){
        const auto* region=ecs::MapWorld::instance().MapRuntime().Metadata().Region(data.lMapIndex);if(!region)return;
        const auto minX=region->MinX(),minY=region->MinY();std::vector<entt::entity> masters;
        if(CHARACTER_MANAGER::instance().GetCharactersByRaceNum(20040,masters))for(const auto actor:masters){
            if(!still()||!Current(*token))return;
            if(!ecs::IsCharacter(actor)||ecs::PlayerRuntime::GetMapIndex(actor)!=data.lMapIndex)continue;
            const int64_t x=int64_t(ecs::PlayerRuntime::GetX(actor))-minX,y=int64_t(ecs::PlayerRuntime::GetY(actor))-minY;
            if(x>=data.x&&x<=int64_t(data.x)+data.width&&y>=data.y&&y<=int64_t(data.y)+data.height)CHARACTER_MANAGER::instance().DestroyCharacter(actor);
        }
    }
}
void InsertObject(entt::entity land,entt::entity object) {
    LandMutable();if(!IsValid(land)||!ObjectSystem::IsValid(object)||!RelatedObject(object,land))return;
    auto* state=RawLand(land);state->objectsByID.emplace(ObjectSystem::GetID(object),object);state->objectsByVID.emplace(ObjectSystem::GetVID(object),object);++state->objectRevision;
}
entt::entity FindObject(entt::entity land,uint32_t id){
    if(!IsValid(land))return entt::null;const auto* state=RawLand(land);const auto it=state->objectsByID.find(id);
    return it!=state->objectsByID.end()&&RelatedObject(it->second,land)&&ObjectSystem::IsValid(it->second)?it->second:entt::null;
}
entt::entity FindObjectByVID(entt::entity land,uint32_t vid){
    if(!IsValid(land))return entt::null;const auto* state=RawLand(land);const auto it=state->objectsByVID.find(vid);
    return it!=state->objectsByVID.end()&&RelatedObject(it->second,land)&&ObjectSystem::IsValid(it->second)?it->second:entt::null;
}
entt::entity FindObjectByGroup(entt::entity land,uint32_t group){for(const auto object:LandObjects(land))if(IsValid(land)&&RelatedObject(object,land)&&ObjectSystem::IsValid(object)&&ObjectSystem::GetGroup(object)==group)return object;return entt::null;}
entt::entity FindObjectByVnum(entt::entity land,uint32_t vnum){for(const auto object:LandObjects(land))if(IsValid(land)&&RelatedObject(object,land)&&ObjectSystem::IsValid(object)&&ObjectSystem::GetVnum(object)==vnum)return object;return entt::null;}
entt::entity FindObjectByNPC(entt::entity land,entt::entity npc){if(npc!=entt::null)for(const auto object:LandObjects(land))if(IsValid(land)&&RelatedObject(object,land)&&ObjectSystem::IsValid(object)&&ObjectSystem::GetNPCEntity(object)==npc)return object;return entt::null;}
void UnregisterObject(entt::entity land,entt::entity object){
    LandMutable();auto* state=RawLand(land);if(!state)return;
    const auto id=ObjectSystem::GetID(object),vid=ObjectSystem::GetVID(object);
    if(const auto it=state->objectsByID.find(id);it!=state->objectsByID.end()&&it->second==object){state->objectsByID.erase(it);++state->objectRevision;}
    if(const auto it=state->objectsByVID.find(vid);it!=state->objectsByVID.end()&&it->second==object)state->objectsByVID.erase(it);
}
void DeleteObject(entt::entity land,uint32_t id){LandMutable();const auto object=FindObject(land,id);if(object!=entt::null)ObjectSystem::Destroy(object);}
}

struct FIsIn
{
	int32_t sx, sy;
	int32_t ex, ey;

	bool bIn;
	FIsIn (int32_t sx_, int32_t sy_, int32_t ex_, int32_t ey_)
		: sx(sx_), sy(sy_), ex(ex_), ey(ey_), bIn(false)
	{}

	void operator () (entt::entity character)
	{
		if (!ecs::IsCharacter(character))
			return;

		if (ecs::PlayerRuntime::GetCharType(character) == CHAR_TYPE_MONSTER)
		{
			return;
		}
		if (sx <= ecs::PlayerRuntime::GetX(character) && ecs::PlayerRuntime::GetX(character) <= ex
			&& sy <= ecs::PlayerRuntime::GetY(character) && ecs::PlayerRuntime::GetY(character) <= ey)
		{
			bIn = true;
		}
	}
};


namespace building {
bool LandSystem::RequestCreateObject(entt::entity land,uint32_t vnum,int32_t map,int32_t x,int32_t y,float xr,float yr,float zr,bool checkAnother){
    LandMutable();const auto token=Capture(land);if(!token)return false;
    auto packet=PrepareCreateObject(land,vnum,map,x,y,xr,yr,zr,checkAnother);
    if(!packet||!Current(*token)||!db_clientdesc)return false;
    db_clientdesc->DBPacket(HEADER_GD_CREATE_OBJECT,0,&*packet,sizeof(*packet));return true;
}
std::pair<uint32_t,uint32_t> LandSystem::ObjectRevision(entt::entity land){
    if(!IsValid(land))return {};const auto* state=RawLand(land);
    return {static_cast<uint32_t>(state->objectsByID.size()),state->objectsByID.empty()?0:state->objectsByID.rbegin()->first};
}
std::optional<TPacketGDCreateObject> LandSystem::PrepareCreateObject(entt::entity land,uint32_t dwVnum, int32_t lMapIndex, int32_t x, int32_t y,
	float xRot, float yRot, float zRot, bool checkAnother)
{
    LandMutable(); const auto token=Capture(land);const auto value=GetData(land);if(!token||!value||!Current(*token))return {};const auto m_data=*value;
	ecs::MapWorld& rkSecTreeMgr = ecs::MapWorld::instance();
	const auto* sourceProto = CManager::instance().GetObjectProto(dwVnum);
    const std::optional<TObjectProto> copiedProto=sourceProto?std::optional<TObjectProto>{*sourceProto}:std::nullopt;
    const auto* pkProto=copiedProto?&*copiedProto:nullptr;

	if (!pkProto)
	{
		LOG_ERROR("Invalid Object vnum {}", dwVnum);
		return {};
	}
	const ecs::map::Definition * r = rkSecTreeMgr.MapRuntime().Metadata().Region(lMapIndex);
	if (!r || lMapIndex != m_data.lMapIndex || !std::isfinite(xRot) || !std::isfinite(yRot) || !std::isfinite(zRot) ||
		std::abs(xRot) > 360 || std::abs(yRot) > 360 || std::abs(zRot) > 360 ||
		!std::in_range<int32_t>(int64_t{r->MinX()} + x) || !std::in_range<int32_t>(int64_t{r->MinY()} + y))
		return {};

	LOG_INFO("RequestCreateObject(vnum={}, map={}, pos=({},{}), rot=({:.1f},{:.1f},{:.1f}) region({},{} ~ {},{})", dwVnum, lMapIndex, x, y, xRot, yRot, zRot, r->MinX(), r->MinY(), r->MaxX(), r->MaxY());

	x += r->MinX();
	y += r->MinY();

	int sx = r->MinX() + m_data.x;
	int ex = sx + m_data.width;
	int sy = r->MinY() + m_data.y;
	int ey = sy + m_data.height;
	if (x < sx || x > ex || y < sy || y > ey)
		return {};

    const auto collisionRegion = ObjectSystem::CollisionRegion(x, y, *pkProto, zRot);
    if (!collisionRegion) return {};
    const int osx = collisionRegion->startX, osy = collisionRegion->startY;
    const int oex = collisionRegion->endX, oey = collisionRegion->endY;
    // An altar replacement may skip occupancy checks, but cannot overwrite
    // collision still awaiting cleanup after the preceding owner retired.
    if (!ecs::building_collision::CanPlace(token->map)) return {};

	float rad = zRot * 2.0f * M_PI / 360.0f;

	int tsx = (int)(pkProto->lRegion[0] * cosf(rad) + pkProto->lRegion[1] * sinf(rad) + x);
	int tsy = (int)(pkProto->lRegion[0] * -sinf(rad) + pkProto->lRegion[1] * cosf(rad) + y);

	int tex = (int)(pkProto->lRegion[2] * cosf(rad) + pkProto->lRegion[3] * sinf(rad) + x);
	int tey = (int)(pkProto->lRegion[2] * -sinf(rad) + pkProto->lRegion[3] * cosf(rad) + y);

	if (tsx < sx || tex > ex || tsy < sy || tey > ey)
	{
		LOG_ERROR("invalid position: object is outside of land region\nLAND: {} {} ~ {} {}\nOBJ: {} {} ~ {} {}", sx, sy, ex, ey, osx, osy, oex, oey);
		return {};
	}

	// ADD_BUILDING_ROTATION
	if ( checkAnother )
	{
        if (ecs::map::TerrainRegion{rkSecTreeMgr.MapRuntime()}.Check(token->map, *collisionRegion, ATTR_OBJECT))
		{
			LOG_ERROR("another object already exist");
			return {};
		}
		FIsIn f (osx, osy, oex, oey);
        const auto map = token->map;
        if (!Current(*token))
			return {};
		ecs::ForEachInMap(g_registry, map, f);

		if (f.bIn)
		{
			LOG_ERROR("another object already exist");
			return {};
		}
	}
	// END_OF_BUILDING_NPC

    if(!Current(*token))return {};
	TPacketGDCreateObject p{};

	p.dwVnum = dwVnum;
	p.dwLandID = m_data.dwID;
	p.lMapIndex = lMapIndex;
	p.x = x;
	p.y = y;
	p.xRot = xRot;
	p.yRot = yRot;
	p.zRot = zRot;

	return p;
}


void LandSystem::RequestDeleteObject(entt::entity land,uint32_t id){
    // Persistent building rows are replicated to every core. Guild disband can
    // originate on a core that does not host this parcel's simulation map.
    LandMutable();const auto token=Capture(land);if(!token||!MetadataCurrent(*token)||FindObject(land,id)==entt::null||!db_clientdesc)return;
    db_clientdesc->DBPacket(HEADER_GD_DELETE_OBJECT,0,&id,sizeof(id));
}
void LandSystem::RequestDeleteObjectByVID(entt::entity land,uint32_t vid){const auto object=FindObjectByVID(land,vid);if(object!=entt::null)RequestDeleteObject(land,ObjectSystem::GetID(object));}
void LandSystem::SetOwner(entt::entity land,uint32_t guild){
    LandMutable();const auto value=GetData(land);if(!value||value->dwGuildID==guild)return;
    auto data=*value;data.dwGuildID=guild;PutData(land,&data);
    const auto after=GetData(land);
    if(after&&SameData(*after,data))RequestUpdate(land,guild);
}
void LandSystem::RequestUpdate(entt::entity land,uint32_t guild){
    LandMutable();if(!IsValid(land)||!db_clientdesc)return;uint32_t values[]{GetID(land),guild};
    db_clientdesc->DBPacket(HEADER_GD_UPDATE_LAND,0,values,sizeof(values));
}
}


CManager::CManager():m_landDestroyConnection(g_registry.on_destroy<ecs::LandState>().connect<&CManager::OnLandDestroy>(*this)){}
CManager::~CManager(){try{Destroy();}catch(const std::exception& e){LOG_ERROR("Building manager cleanup: {}",e.what());}catch(...){LOG_ERROR("Building manager cleanup failed");}}
void CManager::OnLandDestroy(entt::registry&,entt::entity land){
    try{RetireLandContents(land);}catch(const std::exception& e){LOG_ERROR("Land cleanup: {}",e.what());}catch(...){LOG_ERROR("Land cleanup failed");}
}
void CManager::UnregisterLand(entt::entity land){
    const auto* state=RawLand(land);if(!state)return;
    const auto found=m_map_pkLand.find(state->data.dwID);if(found!=m_map_pkLand.end()&&found->second==land)m_map_pkLand.erase(found);
}
void CManager::Destroy(){
    LandMutable();const auto lands=std::exchange(m_map_pkLand,{});m_objectsByID.clear();m_objectsByVID.clear();std::exception_ptr failure;
    for(const auto& [id,land]:lands){try{LandSystem::Destroy(land);}catch(...){if(!failure)failure=std::current_exception();}}
    if(failure)std::rethrow_exception(failure);
}

bool CManager::LoadObjectProto(const TObjectProto * pProto, int size) // from DB
{
	m_vec_kObjectProto.resize(size);
	memcpy(m_vec_kObjectProto.data(), pProto, sizeof(TObjectProto) * size);

	for (int i = 0; i < size; ++i)
	{
		TObjectProto & r = m_vec_kObjectProto[i];

		// BUILDING_NPC
		LOG_TRACE("ObjectProto {} price {} upgrade {} upg_limit {} life {} NPC {}", r.dwVnum, r.dwPrice, r.dwUpgradeVnum, r.dwUpgradeLimitTime, r.lLife, r.dwNPCVnum);
		// END_OF_BUILDING_NPC

		// World prototypes load before player item operations. Their material
		// references are resolved against the typed catalog when construction is requested.
		m_map_pkObjectProto.insert(std::make_pair(r.dwVnum, &m_vec_kObjectProto[i]));
	}

	return true;
}

TObjectProto * CManager::GetObjectProto(uint32_t dwVnum)
{
	auto it = m_map_pkObjectProto.find(dwVnum);

	if (it == m_map_pkObjectProto.end())
		return nullptr;

	return it->second;
}


bool CManager::LoadLand(TLand* input){
    LandMutable();if(!input||!input->dwID||input->lMapIndex<=0||input->width<0||input->height<0||FindLand(input->dwID)!=entt::null)return false;
    const auto data=*input;const auto land=g_registry.create();ecs::LandState value;value.data=data;
    if(auto* world=ecs::MapWorld::instance_ptr())value.map=world->MapRuntime().Find(data.lMapIndex);
    const auto discard=[&]{if(g_registry.valid(land))g_registry.destroy(land);};
    try{
        g_registry.storage<ecs::LandState>().push(land,&value);
        const auto* state=RawLand(land);
        if(!state||state->destroying||state->data.dwID!=data.dwID){discard();return false;}
        if(FindLand(data.dwID)!=entt::null){discard();return false;}
        m_map_pkLand[data.dwID]=land;return LandSystem::IsValid(land);
    }catch(...){discard();throw;}
}
entt::entity CManager::FindLand(uint32_t id){
    LandOwner();const auto found=m_map_pkLand.find(id);if(found==m_map_pkLand.end())return entt::null;
    const auto* state=RawLand(found->second);return state&&!state->destroying&&state->data.dwID==id?found->second:entt::null;
}
entt::entity CManager::FindLand(int32_t map,int32_t x,int32_t y){
    LandOwner();auto* world=ecs::MapWorld::instance_ptr();if(!world)return entt::null;
    const auto* region=world->MapRuntime().Metadata().Region(map);if(!region)return entt::null;
    const int64_t localX=int64_t(x)-region->MinX(),localY=int64_t(y)-region->MinY();
    for(const auto& [id,land]:m_map_pkLand){const auto data=LandSystem::GetData(land);if(data&&data->lMapIndex==map&&localX>=data->x&&localY>=data->y&&localX<=int64_t(data->x)+data->width&&localY<=int64_t(data->y)+data->height)return land;}
    return entt::null;
}
entt::entity CManager::FindLandByGuild(uint32_t guild){LandOwner();for(const auto& [id,land]:m_map_pkLand){const auto data=LandSystem::GetData(land);if(data&&data->dwGuildID==guild)return land;}return entt::null;}
void CManager::UpdateLand(TLand* input){
    LandMutable();if(!input)return;const auto data=*input;const auto land=FindLand(data.dwID);if(land==entt::null)return;
    LandSystem::PutData(land,&data);const auto current=LandSystem::GetData(land);const auto token=LandSystem::Capture(land);
    if(!current||!SameData(*current,data)||!token||!LandSystem::Current(*token))return;
    const TPacketGCLandList header{HEADER_GC_LAND_LIST,sizeof(TPacketGCLandList)+sizeof(TLandPacketElement)};
    TLandPacketElement row{};row.dwID=data.dwID;row.x=data.x;row.y=data.y;row.width=data.width;row.height=data.height;row.dwGuildID=data.dwGuildID;
    TEMP_BUFFER frame;frame.write(&header,sizeof(header));frame.write(&row,sizeof(row));
    std::vector<std::pair<LPDESC,entt::entity>> recipients;
    for(auto* desc:DESC_MANAGER::instance().GetClientSet())if(ecs::IsCharacter(desc->GetEntity())&&ecs::PlayerRuntime::GetMapIndex(desc->GetEntity())==data.lMapIndex)recipients.emplace_back(desc,desc->GetEntity());
    for(const auto& [desc,actor]:recipients){
        if(!LandSystem::Current(*token))break;if(!LiveDesc(desc,actor)||ecs::PlayerRuntime::GetMapIndex(actor)!=data.lMapIndex)continue;
        ecs::SocialSystem::SendGuildName(actor,CGuildManager::instance().FindGuild(data.dwGuildID));
        if(LandSystem::Current(*token)&&LiveDesc(desc,actor)&&ecs::PlayerRuntime::GetMapIndex(actor)==data.lMapIndex)
            desc->Packet(frame.read_peek(),frame.size());
    }
}

bool CManager::LoadObject(TObject * pTable, bool isBoot) // from DB
{
	LandMutable();
	if (!pTable) return false;
	auto data = *pTable;
	pTable = &data;
	if (!pTable || !pTable->dwID || ecs::CBuildingRegistry::FindByID(pTable->dwID) != entt::null)
		return false;
	const auto pkLand = FindLand(pTable->dwLandID);

	if (pkLand == entt::null || LandSystem::IsDestroying(pkLand))
	{
		LOG_INFO("Cannot find land by id {}", pTable->dwLandID);
		return false;
	}

	TObjectProto * pkProto = GetObjectProto(pTable->dwVnum);

	if (!pkProto)
	{
		LOG_ERROR("Cannot find object {} in prototype (id {})", pTable->dwVnum, pTable->dwID);
		return false;
	}

	LOG_TRACE("OBJ: id {} vnum {} map {} pos {}x{}", pTable->dwID, pTable->dwVnum, pTable->lMapIndex, pTable->x, pTable->y);

	const uint32_t vid = CHARACTER_MANAGER::instance().AllocVID();
	const entt::entity object = ObjectSystem::Create(*pTable, vid);
	if (object == entt::null)
		return false;
	// Construction observers may have started land teardown.
	const auto afterLand = FindLand(pTable->dwLandID);
	if (afterLand != pkLand || pkLand == entt::null || LandSystem::IsDestroying(pkLand)) {
		ObjectSystem::Destroy(object);
		return false;
	}
	m_objectsByVID.emplace(vid, object);
	m_objectsByID.emplace(pTable->dwID, object);
	LandSystem::InsertObject(pkLand,object);

	// BUILDING_NPC
	if (!isBoot)
	{
		if (ObjectSystem::Show(object, pTable->lMapIndex, pTable->x, pTable->y))
			ObjectSystem::RegenNPC(object);
		ObjectSystem::ApplySpecialEffect(object);
	}
	// END_OF_BUILDING_NPC

	return ObjectSystem::IsValid(object);
}

void CManager::FinalizeBoot()
{
	// Visibility publication may run callbacks; do not keep map iterators or
	// component references while showing an entity.
	const auto objects = m_objectsByID;
	for (const auto& [id, object] : objects)
	{
		if (!ObjectSystem::IsValid(object))
			continue;
		const auto* position = g_registry.try_get<ecs::Position>(object);
		const auto* map = g_registry.try_get<ecs::MapIndex>(object);
		if (!position || !map)
			continue;
		const auto location = *position;
		const int32_t mapIndex = map->value;
		if (ObjectSystem::Show(object, mapIndex, location.x, location.y))
			ObjectSystem::RegenNPC(object);
		ObjectSystem::ApplySpecialEffect(object);
	}

	// BUILDING_NPC
	LOG_INFO("FinalizeBoot");
	// END_OF_BUILDING_NPC

	const auto lands = m_map_pkLand;
	for (const auto& [id, pkLand] : lands)
	{
        const auto value=LandSystem::GetData(pkLand);if(!value)continue;const auto r=*value;
        const auto token=LandSystem::Capture(pkLand);if(!token||!LandSystem::Current(*token))continue;

		// LAND_MASTER_LOG
		LOG_TRACE("LandMaster map_index={} pos=({}, {})", r.lMapIndex, r.x, r.y);
		// END_OF_LAND_MASTER_LOG

		if (r.dwGuildID != 0)
			continue;

		if (!map_allow_find(r.lMapIndex))
			continue;

		const ecs::map::Definition * region = ecs::MapWorld::instance().MapRuntime().Metadata().Region(r.lMapIndex);
		if (!region)
			continue;

		const auto master = CHARACTER_MANAGER::instance().SpawnMobEntity(20040, r.lMapIndex, region->MinX() + r.x + (r.width / 2), region->MinY() + r.y + (r.height / 2), 0);
		if (!LandSystem::Current(*token) && ecs::IsCharacter(master))
			CHARACTER_MANAGER::instance().DestroyCharacter(master);
	}
}

void CManager::DeleteObject(uint32_t dwID) // from DB
{
	LOG_INFO("OBJ_DEL: {}", dwID);

	auto it = m_objectsByID.find(dwID);

	if (it == m_objectsByID.end())
		return;

	ObjectSystem::Destroy(it->second);
}

entt::entity CManager::FindObjectByVID(uint32_t dwVID)
{
	const auto it = m_objectsByVID.find(dwVID);
	return it != m_objectsByVID.end() && ObjectSystem::IsValid(it->second) ? it->second : entt::null;
}

void CManager::UnregisterObject(entt::entity object)
{
	if (const auto* state=g_registry.valid(object)?g_registry.try_get<ecs::BuildingState>(object):nullptr)
        LandSystem::UnregisterObject(state->land,object);
	const auto byID = m_objectsByID.find(ObjectSystem::GetID(object));
	if (byID != m_objectsByID.end() && byID->second == object)
		m_objectsByID.erase(byID);
	const auto byVID = m_objectsByVID.find(ObjectSystem::GetVID(object));
	if (byVID != m_objectsByVID.end() && byVID->second == object)
		m_objectsByVID.erase(byVID);
}


void CManager::SendLandList(LPDESC desc,int32_t map){
    LandOwner();if(!desc)return;const auto actor=desc->GetEntity();if(!LiveDesc(desc,actor)||ecs::PlayerRuntime::GetMapIndex(actor)!=map)return;
    const auto lands=m_map_pkLand;std::vector<std::pair<TLand,LandSnapshot>> rows;
    for(const auto& [id,land]:lands){
        const auto data=LandSystem::GetData(land);const auto token=LandSystem::Capture(land);
        if(!data||data->lMapIndex!=map||!token||!LandSystem::Current(*token))continue;
        ecs::SocialSystem::SendGuildName(actor,CGuildManager::instance().FindGuild(data->dwGuildID));
        if(!LiveDesc(desc,actor)||ecs::PlayerRuntime::GetMapIndex(actor)!=map)return;
        rows.emplace_back(*data,*token);
    }
    // Name publication can retire or change an earlier parcel. Revalidate the
    // entire collected set after callbacks, then publish one complete frame.
    TEMP_BUFFER bytes;
    for(const auto& [data,token]:rows)if(LandSystem::Current(token)){
        TLandPacketElement row{};row.dwID=data.dwID;row.x=data.x;row.y=data.y;row.width=data.width;row.height=data.height;row.dwGuildID=data.dwGuildID;bytes.write(&row,sizeof(row));
    }
    if(bytes.size()&&LiveDesc(desc,actor)&&ecs::PlayerRuntime::GetMapIndex(actor)==map){
        TPacketGCLandList header{};header.header=HEADER_GC_LAND_LIST;header.size=sizeof(header)+bytes.size();
        TEMP_BUFFER frame;frame.write(&header,sizeof(header));frame.write(bytes.read_peek(),bytes.size());
        desc->Packet(frame.read_peek(),frame.size());
    }
}
void CManager::ClearLand(uint32_t id){LandSystem::ClearLand(FindLand(id));}
void CManager::ClearLandByGuildID(uint32_t guild){LandSystem::ClearLand(FindLandByGuild(guild));}
void building::LandSystem::ClearLand(entt::entity land){
    LandMutable();const auto token=Capture(land);if(!token||!MetadataCurrent(*token))return;
    const auto objects=LandObjects(land);
    for(const auto object:objects){if(!MetadataCurrent(*token))return;if(RelatedObject(object,land))RequestDeleteObject(land,ObjectSystem::GetID(object));}
    if(!MetadataCurrent(*token))return;SetOwner(land,0);
    // Only the owning live map generation may create the replacement actor.
    const auto after=Capture(land);const auto data=GetData(land);if(!after||!data||!Current(*after)||data->dwGuildID)return;
    const auto* region=ecs::MapWorld::instance().MapRuntime().Metadata().Region(data->lMapIndex);if(!region)return;
    const auto master=CHARACTER_MANAGER::instance().SpawnMobEntity(20040,data->lMapIndex,region->MinX()+data->x+data->width/2,region->MinY()+data->y+data->height/2,0);
    if(!Current(*after)&&DiscardNPC(master,entt::null))CHARACTER_MANAGER::instance().DestroyCharacter(master);
}

// BUILD_WALL
void DrawWall(const LandSnapshot& snapshot,uint32_t dwVnum, int32_t nMapIndex, int32_t& x, int32_t& y, char length, float zRot)
{
	int rot = (int)zRot;
	rot = ((rot%360) / 90) * 90;

	int dx=0, dy=0;

	switch ( rot )
	{
		case 0 :
			dx = -500;
			dy = 0;
			break;

		case 90 :
			dx = 0;
			dy = 500;
			break;

		case 180 :
			dx = 500;
			dy = 0;
			break;

		case 270 :
			dx = 0;
			dy = -500;
			break;
	}

	for ( int i=0; i < length; i++ )
	{
		if (!LandSystem::Current(snapshot)) return;
		LandSystem::RequestCreateObject(snapshot.entity,dwVnum, nMapIndex, x, y, 0, 0, rot, false);
		x += dx;
		y += dy;
	}
}


bool building::LandSystem::RequestCreateWall(entt::entity entity,int32_t nMapIndex, float rot)
{
	LandMutable();
	const bool 	WALL_ANOTHER_CHECKING_ENABLE = false;

	const auto value=GetData(entity);const auto token=Capture(entity);if(!value||!token||!Current(*token))return false;const auto land=*value;
	const auto create = [&](uint32_t vnum,int32_t map,int32_t x,int32_t y,float xr,float yr,float zr,bool check) {
		return Current(*token) && RequestCreateObject(entity,vnum,map,x,y,xr,yr,zr,check);
	};

	int center_x = land.x + land.width  / 2;
	int center_y = land.y + land.height / 2;

	int wall_x = center_x;
	int wall_y = center_y;
	int wall_half_w = 1000;
	int wall_half_h = 1362;

	if (rot == 0.0f)
	{
		int door_x = wall_x;
		int door_y = wall_y + wall_half_h;
		create(WALL_DOOR_VNUM,	nMapIndex, wall_x, wall_y + wall_half_h, door_x, door_y,   0.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_BACK_VNUM,	nMapIndex, wall_x, wall_y - wall_half_h, door_x, door_y,   0.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_LEFT_VNUM,	nMapIndex, wall_x - wall_half_w, wall_y, door_x, door_y,   0.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_RIGHT_VNUM,	nMapIndex, wall_x + wall_half_w, wall_y, door_x, door_y,   0.0f, WALL_ANOTHER_CHECKING_ENABLE);
	}
	else if (rot == 180.0f)
	{
		int door_x = wall_x;
		int door_y = wall_y - wall_half_h;
		create(WALL_DOOR_VNUM,	nMapIndex, wall_x, wall_y - wall_half_h, door_x, door_y, 180.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_BACK_VNUM,	nMapIndex, wall_x, wall_y + wall_half_h, door_x, door_y,   0.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_LEFT_VNUM,	nMapIndex, wall_x - wall_half_w, wall_y, door_x, door_y,   0.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_RIGHT_VNUM,	nMapIndex, wall_x + wall_half_w, wall_y, door_x, door_y,   0.0f, WALL_ANOTHER_CHECKING_ENABLE);
	}
	else if (rot == 90.0f)
	{
		int door_x = wall_x + wall_half_h;
		int door_y = wall_y;
		create(WALL_DOOR_VNUM,	nMapIndex, wall_x + wall_half_h, wall_y, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_BACK_VNUM,	nMapIndex, wall_x - wall_half_h, wall_y, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_LEFT_VNUM,	nMapIndex, wall_x, wall_y - wall_half_w, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_RIGHT_VNUM,	nMapIndex, wall_x, wall_y + wall_half_w, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
	}
	else if (rot == 270.0f)
	{
		int door_x = wall_x - wall_half_h;
		int door_y = wall_y;
		create(WALL_DOOR_VNUM,	nMapIndex, wall_x - wall_half_h, wall_y, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_BACK_VNUM,	nMapIndex, wall_x + wall_half_h, wall_y, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_LEFT_VNUM,	nMapIndex, wall_x, wall_y - wall_half_w, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
		create(WALL_RIGHT_VNUM,	nMapIndex, wall_x, wall_y + wall_half_w, door_x, door_y,  90.0f, WALL_ANOTHER_CHECKING_ENABLE);
	}

	if (test_server)
	{
		create(FLAG_VNUM, nMapIndex, land.x + 50, 			land.y + 50, 0, 0, 0.0, WALL_ANOTHER_CHECKING_ENABLE);
		create(FLAG_VNUM, nMapIndex, land.x + land.width - 50,	land.y + 50, 0, 0, 90.0, WALL_ANOTHER_CHECKING_ENABLE);
		create(FLAG_VNUM, nMapIndex, land.x + land.width - 50,	land.y + land.height - 50, 0, 0, 180.0, WALL_ANOTHER_CHECKING_ENABLE);
		create(FLAG_VNUM, nMapIndex, land.x + 50, 			land.y + land.height - 50, 0, 0, 270.0, WALL_ANOTHER_CHECKING_ENABLE);
	}
	return Current(*token);
}

void building::LandSystem::RequestDeleteWall(entt::entity land)
{
	LandMutable();const auto token=Capture(land);if(!token||!Current(*token))return;
	const auto objects=LandObjects(land);auto iter=objects.begin();

	while (iter != objects.end())
	{
		if(!Current(*token))return;
		if(!RelatedObject(*iter,land)){++iter;continue;}
		unsigned id   = ObjectSystem::GetID(*iter);
		unsigned vnum = ObjectSystem::GetVnum(*iter);

		switch (vnum)
		{
			case WALL_DOOR_VNUM:
			case WALL_BACK_VNUM:
			case WALL_LEFT_VNUM:
			case WALL_RIGHT_VNUM:
				RequestDeleteObject(land,id);
				break;
		}


		if (test_server)
		{
			if (FLAG_VNUM == vnum)
				RequestDeleteObject(land,id);

		}

		iter++;
	}
}

bool building::LandSystem::RequestCreateWallBlocks(entt::entity entity,uint32_t dwVnum, int32_t nMapIndex, char wallSize, bool doorEast, bool doorWest, bool doorSouth, bool doorNorth)
{
	LandMutable();
	const auto value=GetData(entity);const auto token=Capture(entity);if(!value||!token||!Current(*token))return false;const auto r=*value;
	const auto create = [&](uint32_t vnum,int32_t map,int32_t x,int32_t y,float xr,float yr,float zr,bool check) {
		return Current(*token) && RequestCreateObject(entity,vnum,map,x,y,xr,yr,zr,check);
	};

	int32_t startX = r.x + (r.width  / 2) - (1300 + wallSize*500);
	int32_t startY = r.y + (r.height / 2) + (1300 + wallSize*500);

	uint32_t corner = dwVnum - 4;
	uint32_t wall   = dwVnum - 3;
	uint32_t door   = dwVnum - 1;

	bool checkAnother = false;
	int32_t* ptr = nullptr;
	int delta = 1;
	int rot = 270;

	bool doorOpen[4];
	doorOpen[0] = doorWest;
	doorOpen[1] = doorNorth;
	doorOpen[2] = doorEast;
	doorOpen[3] = doorSouth;

	if ( wallSize > 3 ) wallSize = 3;
	else if ( wallSize < 0 ) wallSize = 0;

	for ( int i=0; i < 4; i++, rot -= 90 )
	{
		switch ( i )
		{
			case 0 :
				delta = -1;
				ptr = &startY;
				break;
			case 1 :
				delta = 1;
				ptr = &startX;
				break;
			case 2 :
				ptr = &startY;
				delta = 1;
				break;
			case 3 :
				ptr = &startX;
				delta = -1;
				break;
		}

		create(corner, nMapIndex, startX, startY, 0, 0, rot, checkAnother);

		*ptr = *ptr + ( 700 * delta );

		if ( doorOpen[i] )
		{
			DrawWall(*token,wall, nMapIndex, startX, startY, wallSize, rot);

			*ptr = *ptr + ( 700 * delta );

			create(door, nMapIndex, startX, startY, 0, 0, rot, checkAnother);

			*ptr = *ptr + ( 1300 * delta );

			DrawWall(*token,wall, nMapIndex, startX, startY, wallSize, rot);
		}
		else
		{
			DrawWall(*token,wall, nMapIndex, startX, startY, wallSize*2 + 4, rot);
		}

		*ptr = *ptr + ( 100 * delta );
	}

	return Current(*token);
}

void building::LandSystem::RequestDeleteWallBlocks(entt::entity land,uint32_t dwID)
{
	LandMutable();const auto token=Capture(land);if(!token||!Current(*token))return;
	const auto objects=LandObjects(land);auto iter=objects.begin();

	uint32_t corner = dwID - 4;
	uint32_t wall = dwID - 3;
	uint32_t door = dwID - 1;
	uint32_t dwVnum = 0;

	while ( iter != objects.end() )
	{
		if(!Current(*token))return;
		if(!RelatedObject(*iter,land)){++iter;continue;}
		dwVnum = ObjectSystem::GetVnum(*iter);

		if ( dwVnum == corner || dwVnum == wall || dwVnum == door )
		{
			RequestDeleteObject(land,ObjectSystem::GetID(*iter));
		}
		iter++;
	}
}
// END_BUILD_WALL


