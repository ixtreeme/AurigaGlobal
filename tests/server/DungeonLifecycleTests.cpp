#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/dungeon/dungeon.h"
#include "../../SRC/Server/GameServer/dungeon/LostCastleLayout.hpp"
#include "../../SRC/Server/GameServer/dungeon/PyramidDungeonRazor93.h"
#include "../../SRC/Server/GameServer/dungeon/OrcsDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/TritonTempleDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/ValentineDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/EasterDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/NightmareDungeonRazor93.h"
#include "../../SRC/Server/GameServer/dungeon/RuneDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/Halloween2022Dungeon.h"
#include "../../SRC/Server/GameServer/dungeon/VikingDungeon.h"
#include "../../SRC/Server/GameServer/network/db.h"
#include "../../SRC/Server/GameServer/item/ItemCatalogRuntime.hpp"
#include "../../SRC/Server/GameServer/item/ItemStore.hpp"
#include "../../SRC/Server/GameServer/item/TypedDungeonActions.hpp"
#include "../../SRC/Server/GameServer/item/TypedDungeonEntry.hpp"
#include "../../SRC/Server/GameServer/item/TypedDrops.hpp"
#include "../../SRC/Server/GameServer/item/TypedFishProcessing.hpp"
#include "../../SRC/Server/GameServer/item/TypedInventorySync.hpp"
#include "../../SRC/Server/GameServer/item/TypedLoot.hpp"
#include "../../SRC/Server/GameServer/item/TypedRecovery.hpp"
#include "../../SRC/Server/GameServer/item/TypedTools.hpp"
#include "../../SRC/Server/GameServer/social/party.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/DungeonActivityService.hpp"
#include "../../SRC/Server/GameServer/quest/questmanager.h"
#include "../../SRC/Server/GameServer/combat/affect.h"
#include "../../SRC/Server/GameServer/ecs/services/TimerService.hpp"
#include "../../SRC/Server/GameServer/core/config.h"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/EventDispatcher.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/social_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/character_runtime_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/dirty_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/dungeon_admission.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/AffectSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/ChatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/QuestSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include <Core/Logging.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include "PrivateMapFixture.hpp"
#include "../../SRC/Server/GameServer/ecs/SpatialHelpers.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"

// Real dungeon/controller code with published ECS maps and membership. Character
// services, file I/O, party and packets remain doubles. Map lifecycle deadlines
// use the production ECS activity runtime/service.
entt::registry g_registry;
int passes_per_sec = 25;
LPHEART thecore_heart = nullptr;
int64_t thecore_pulse() { return 0; }
uint8_t g_bChannel = 1;
entt::dispatcher g_dispatcher;

// Production singletons the manager resolves.
CDungeonManager dungeon_manager;
CHARACTER_MANAGER character_manager;
ecs::MapWorld mapWorld;
quest::CQuestManager quest_manager;

namespace {
int checks = 0;
int legacyEventCreates = 0;
int privateMapsCreated = 0;
int privateMapsDestroyed = 0;
int canceledTimers = 0;
PrivateMapFixture privateFixture{mapWorld.MapRuntime(), mapWorld.MembershipOps()};
uint32_t nextSpawnVid = 100000;
std::vector<int32_t> destroyedPrivateMaps;
std::vector<entt::entity> deadChecks;
std::vector<entt::entity> warped;
std::vector<entt::entity> destroyedCharacters;
std::vector<std::pair<entt::entity, entt::entity>> partyDungeonSets;
std::vector<entt::entity> affected;
std::function<void(entt::entity)> onChat;
std::vector<entt::entity> chatRecipients;
std::vector<entt::entity> spawned;
std::vector<std::string> notices;
std::vector<std::tuple<int32_t, int32_t, int32_t>> warpTargets;
bool warpResult = true;
entt::entity rejectedWarpActor = entt::null;
bool releaseOnWarp = false;
int regensLoaded = 0;
bool itemDeliverySucceeds = false;
int rewardDeliveries = 0;
std::map<std::string, int64_t> eventFlags;

struct Actor {
    uint32_t pid = 0;
    uint32_t vid = 0;
    uint32_t race = 0;
    int32_t mapIndex = 1;
    uint8_t charType = 0;
    bool pc = true;
    bool monster = false;
    bool stone = false;
    bool dead = false;
    bool invincible = false;
    int level = 75;
    std::string name;
    entt::entity party = entt::null;
    std::map<std::string, int64_t> flags;
};

void Check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}

Actor* ActorOf(entt::entity e) {
    return e != entt::null && g_registry.valid(e) ? g_registry.try_get<Actor>(e) : nullptr;
}

entt::entity ActorEntity(uint32_t pid, uint32_t vid, bool pc) {
    const auto entity = g_registry.create();
    auto& actor = g_registry.emplace<Actor>(entity);
    actor.pid = pid;
    actor.vid = vid;
    actor.race = vid;
    actor.pc = pc;
    actor.monster = !pc;
    actor.name = pc ? "player" : "mob";
    g_registry.emplace<ecs::TagCharacter>(entity);
    return entity;
}

entt::entity Player(uint32_t pid) { return ActorEntity(pid, pid, true); }
entt::entity Monster(uint32_t vid) {
    const auto entity = ActorEntity(vid, vid, false);
    g_registry.get<Actor>(entity).charType = CHAR_TYPE_MONSTER;
    return entity;
}

ecs::DungeonState& State(entt::entity dungeon) { return g_registry.get<ecs::DungeonState>(dungeon); }

ecs::activity::Handle Activity(entt::entity dungeon, uint32_t slot) {
    const auto* slots = g_registry.valid(dungeon) ? g_registry.try_get<ecs::DungeonActivitySlots>(dungeon) : nullptr;
    if (!slots) return {};
    const auto found = slots->values.find(slot);
    return found != slots->values.end() && mapWorld.Activities().Valid(found->second) ? found->second : ecs::activity::Handle{};
}
void AdvanceSeconds(int seconds) { ecs::UpdateMapActivities(ecs::MapActivityDeadline(PASSES_PER_SEC(seconds))); }
uint32_t PreparationSlot(int base) {
    switch (base) {
        case 355: return 0x1200; case 369: return 0x1400;
        case 377: return 0x1100; case 366: return 0x1000;
        case 373: return 0x1600; case 218: return 0x1300;
        case 179: return 0x1700; case 357: return 0x1800;
        default: return 0x1500;
    }
}

void PlaceOnMap(entt::entity entity, int32_t index) {
    auto& manager = ecs::MapWorld::instance();
    const auto target = manager.MapRuntime().Locate(index, 0);
    Check(bool(target) && g_registry.valid(entity), "dungeon fixture placement has no live map/actor");
    if (ecs::map::queries::Owner(manager.MapRuntime(), g_registry, entity) == target) return;
    g_registry.get<Actor>(entity).mapIndex = index;
    g_registry.emplace_or_replace<ecs::Position>(entity, 100, 100, 0);
    g_registry.emplace_or_replace<ecs::MapIndex>(entity, index);
    if (g_registry.get<Actor>(entity).pc) g_registry.get_or_emplace<ecs::TagPC>(entity);
    Check(manager.MembershipOps().Insert(target, entity), "dungeon fixture membership insertion failed");
}
void RetireMap(ecs::map::MapHandle map) {
    auto& manager = ecs::MapWorld::instance();
    auto& runtime = manager.MapRuntime();
    if (!runtime.Valid(map)) return;
    runtime.BeginDrain(map);
    auto detach = [&](entt::entity entity) { ecs::RemoveFromSector(g_registry, entity); };
    ecs::map::queries::ForEachInMap(runtime, g_registry, map, detach);
    Check(runtime.Retire(map), "dungeon fixture map retirement failed");
}

void Reset() {
    std::vector<uint32_t> ids;
    for (auto e:g_registry.view<ecs::DungeonState>()) ids.push_back(State(e).id);
    for (auto id:ids) CDungeonManager::instance().Destroy(id);
    mapWorld.Activities().Clear();
    privateFixture.Clear();
    g_registry.clear();
    Check(legacyEventCreates == 0, "dungeon content returned to the legacy scheduler");
    deadChecks.clear();
    warped.clear();
    destroyedCharacters.clear();
    partyDungeonSets.clear();
    affected.clear();
    onChat={};chatRecipients.clear();
    spawned.clear(); notices.clear(); eventFlags.clear(); regensLoaded = 0;
    itemDeliverySucceeds=false;rewardDeliveries=0;
    warpTargets.clear(); warpResult = true; rejectedWarpActor = entt::null; releaseOnWarp = false;
    destroyedPrivateMaps.clear();
    privateMapsCreated = privateMapsDestroyed = canceledTimers = 0;
    for (int source : {101,102,161,179,218,355,357,366,367,369,373,377}) privateFixture.AddTemplate(source);
    nextSpawnVid = 100000;
}


}

std::shared_ptr<spdlog::logger> logging::GetErrorLogger() {
    static auto logger = std::make_shared<spdlog::logger>("dungeon-error-test");
    return logger;
}
std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("dungeon-test");
    return logger;
}

// A content timer reaching the generic event engine is a regression. The
// actual ECS runtime/service is linked and driven at explicit pulse deadlines.
ecs::timers::Handle ecs::timers::Schedule(ecs::timers::Callback, std::unique_ptr<ecs::timers::Data>, int64_t) {
    ++legacyEventCreates;
    throw std::runtime_error("dungeon content attempted a generic timer");
}
bool ecs::timers::Cancel(ecs::timers::Handle* value) { if (value) value->reset(); return false; }
bool ecs::timers::Cancel(ecs::timers::Handle& value) { return Cancel(&value); }
bool ecs::timers::Valid(ecs::timers::Handle) { return false; }

CHARACTER_MANAGER::CHARACTER_MANAGER() = default;
CHARACTER_MANAGER::~CHARACTER_MANAGER() = default;
entt::entity CHARACTER_MANAGER::FindEntity(uint32_t vid) { return ecs::PlayerRuntime::FindByVID(vid); }
entt::entity CHARACTER_MANAGER::FindEntityByPID(uint32_t pid)
{
    for (const auto [entity, actor] : g_registry.view<Actor>().each())
        if (actor.pid == pid)
            return entity;
    return entt::null;
}
ecs::MapWorld::MapWorld() = default;
ecs::MapWorld::~MapWorld() = default;
quest::CQuestManager::CQuestManager() = default;
quest::CQuestManager::~CQuestManager() = default;
quest::PC::~PC() = default;
quest::NPC::~NPC() = default;


entt::entity CHARACTER_MANAGER::SpawnMobEntity(uint32_t vnum, int32_t mapIndex, int32_t, int32_t, int32_t, bool, int, bool) {
    const auto mob = Monster(vnum);
    g_registry.get<Actor>(mob).mapIndex = mapIndex;
    g_registry.get<Actor>(mob).vid = nextSpawnVid++;
    PlaceOnMap(mob, mapIndex);
    spawned.push_back(mob);
    return mob;
}
void CHARACTER_MANAGER::DestroyCharacter(entt::entity e) {
    destroyedCharacters.push_back(e);
    if (g_registry.valid(e))
        g_registry.destroy(e);
}

void quest::CQuestManager::CancelServerTimers(uint32_t) { ++canceledTimers; }

bool regen_do(const char* filename, int32_t, int, int, entt::entity dungeon, bool) {
    if (std::string(filename) == "data/dungeon/pyramide/regen3.json") {
        ++regensLoaded;
        for (auto race : {4621, 4620, 4618, 4619}) DungeonSystem::SpawnMob(dungeon, race, 1, 1);
    }
    return true;
}

namespace ecs {
map::Instances MapInstances() {
    return {mapWorld.MapRuntime(), mapWorld.MembershipOps(), {false, true},
        {nullptr, [](void*, map::InstanceEvent event, map::PublishedMap instance) noexcept {
            if (event == map::InstanceEvent::Created) { ++privateMapsCreated; privateFixture.Track(instance); }
            if (event == map::InstanceEvent::Drained) mapWorld.Activities().CancelMap(instance.map);
            if (event == map::InstanceEvent::Retired) { ++privateMapsDestroyed; destroyedPrivateMaps.push_back(instance.index); }
        }}};
}
}
namespace ecs::PlayerRuntime {
bool IsValid(entt::entity e) { return e != entt::null && g_registry.valid(e); }
bool IsPC(entt::entity e) { const auto* a = ActorOf(e); return a && a->pc; }
bool CanWarp(entt::entity e) { return IsPC(e); }
uint32_t GetPlayerID(entt::entity e) { const auto* a = ActorOf(e); return a ? a->pid : 0; }
bool IsWarping(entt::entity) { return false; }
bool IsMonster(entt::entity e) { const auto* a = ActorOf(e); return a && a->monster; }
bool IsStone(entt::entity e) { const auto* a = ActorOf(e); return a && a->stone; }
bool IsPet(entt::entity) { return false; }
bool IsNewPet(entt::entity) { return false; }
bool IsMount(entt::entity) { return false; }
uint8_t GetCharType(entt::entity e) { const auto* a = ActorOf(e); return a ? a->charType : 0; }
uint32_t GetRaceNum(entt::entity e) { const auto* a = ActorOf(e); return a ? a->race : 0; }
std::string_view GetName(entt::entity e) { const auto* a = ActorOf(e); return a ? a->name : "unknown"; }
int32_t GetMapIndex(entt::entity e) { const auto* a = ActorOf(e); return a ? a->mapIndex : 0; }
uint32_t GetPacketVID(entt::entity e) { const auto* a = ActorOf(e); return a ? a->vid : 0; }
uint64_t GetHP(entt::entity) { return 100; }
void SetHP(entt::entity, uint64_t) {}
void SetMaxHP(entt::entity, uint64_t) {}
int GetHPPct(entt::entity) { return 100; }
int GetX(entt::entity) { return 0; }
int GetY(entt::entity) { return 0; }
int GetZ(entt::entity) { return 0; }
uint8_t GetEmpire(entt::entity) { return 1; }
uint8_t GetGMLevel(entt::entity) { return 0; }
DESC* GetDesc(entt::entity) { return nullptr; }
int64_t GetRankPoints(entt::entity, int) { return 0; }
bool SetRankPoints(entt::entity, int, int64_t) { return true; }
uint64_t GetQuestDamage(entt::entity, int) { return 0; }
entt::entity FindByVID(uint32_t vid) {
    for (const auto e : g_registry.view<Actor>())
        if (g_registry.get<Actor>(e).vid == vid) return e;
    return entt::null;
}
}

namespace ecs {
void ChatSystem::Send(entt::entity e, uint8_t, const char* text, ...) { notices.push_back(text);chatRecipients.push_back(e);if(onChat){auto callback=onChat;callback(e);} }
void ChatSystem::SendNew(entt::entity, uint8_t, uint32_t, const char*, ...) {}
}

namespace AffectSystem {
bool AddAffect(entt::entity e, uint32_t, uint8_t, double, uint32_t, int32_t, int32_t, bool, bool) {
    affected.push_back(e);
    return true;
}
CAffect* FindAffect(entt::entity, uint32_t, uint8_t) { return nullptr; }
}

namespace CombatSystem {
void Dead(entt::entity victim, entt::entity, bool) {
    auto* a=ActorOf(victim); if (!a || a->dead || a->invincible) return;
    deadChecks.push_back(victim); a->dead=true; DungeonSystem::RemoveMonster(victim);
}
bool IsDead(entt::entity e) { const auto* a=ActorOf(e); return a && a->dead; }
bool SetInvincible(entt::entity e, bool value) { auto* a=ActorOf(e); if (!a) return false; a->invincible=value;return true; }
void SetAttackMultiplier(entt::entity, float) {}
void SetDamageMultiplier(entt::entity, float) {}
}

namespace ecs::MovementSystem {
void SaveExitLocation(entt::entity e) { warped.push_back(e); }
bool WarpSet(entt::entity e, int32_t x, int32_t y, int32_t map) {
    warped.push_back(e); warpTargets.emplace_back(x,y,map);
    if (!warpResult || e == rejectedWarpActor) return false;
    if (releaseOnWarp) DungeonSystem::ClearMemberDungeonIfOtherMap(e, map);
    return true;
}
bool WarpSetWithSavedExit(entt::entity e, int32_t x, int32_t y, int32_t map) {
    if (!WarpSet(e, x, y, map)) return false;
    SaveExitLocation(e);
    return true;
}
bool Show(entt::entity e, int32_t, int32_t, int32_t, int32_t, bool) { warped.push_back(e); return true; }
void Stop(entt::entity) {}
ecs::WarpPosition GetWarpLocation(entt::entity e) {
    const auto* warp = g_registry.try_get<ecs::WarpPosition>(e);
    return warp ? *warp : ecs::WarpPosition{};
}
void SetWarpLocationRaw(entt::entity e, int32_t map, int32_t x, int32_t y) {
    auto& warp = g_registry.get_or_emplace<ecs::WarpPosition>(e);
    warp.mapIndex = map;
    warp.x = x;
    warp.y = y;
}
void SetWarpLocation(entt::entity e, int32_t map, int32_t x, int32_t y) {
    SetWarpLocationRaw(e, map, x * 100, y * 100);
}
void ExitToSavedLocation(entt::entity e) { warped.push_back(e); }
}

namespace ecs::QuestSystem {
int64_t GetFlag(entt::entity e, std::string_view flag) { return g_registry.get<Actor>(e).flags[std::string(flag)]; }
void SetFlag(entt::entity e, std::string_view flag, int64_t value) { g_registry.get<Actor>(e).flags[std::string(flag)] = value; }
}
int ecs::PointSystem::GetLevel(entt::entity e) { const auto* a=ActorOf(e); return a ? a->level : 0; }
void ecs::PointSystem::Change(entt::entity, uint8_t, int64_t, bool, bool, bool) {}
time_t get_global_time() { return 1000; }
int number_ex(int, int to, const char*, int) { return to; }
void SendNotice(const char*
#ifdef ENABLE_FULL_NOTICE
    , bool
#endif
) {}
void BroadcastNotice(const char*, bool) {}
void BroadcastNoticeNew(uint8_t, uint8_t, int, uint32_t, const char*, ...) {}

// SQL completion is observed at the controller boundary, never sent anywhere.
CAsyncSQL::CAsyncSQL() : m_queueLane(0) {}
CAsyncSQL::~CAsyncSQL() = default;
CSemaphore::CSemaphore() = default;
CSemaphore::~CSemaphore() = default;
DBManager::DBManager() = default;
DBManager::~DBManager() = default;
DBManager testDbManager;
void DBManager::Query(const char*, ...) {}
void CAsyncSQL::ReturnQuery(const char*, void* data) { delete static_cast<CFuncQueryInfo*>(data); }
MYSQL_ROW SQLResult::FetchRow() { return nullptr; }


int64_t quest::CQuestManager::GetEventFlag(const std::string& name) { return eventFlags[name]; }
void quest::CQuestManager::SetEventFlag(const std::string& name, int64_t value) { eventFlags[name] = value; }



// Item-domain and SQL rules have their own tests. The controller fixture
// publishes the same preflight plan with an immediately successful commit.
bool HasTypedDungeonInventory(entt::entity character)
{
    return ecs::PlayerRuntime::IsPC(character);
}

bool TypedDungeonEntryPending(entt::entity)
{
    return false;
}

std::uint64_t TypedDungeonTicketCount(entt::entity character, std::string_view code)
{
    return !code.empty() && HasTypedDungeonInventory(character) ? 1 : 0;
}

bool BeginTypedDungeonEntry(entt::entity leader, std::string_view gate, std::string_view code,
    std::uint32_t units, std::function<bool(entt::entity)> eligible,
    std::function<std::optional<TypedDungeonEntryPlan>()> preflight, TypedDungeonQuestEntry)
{
    if (gate.empty() || TypedDungeonTicketCount(leader, code) < units || !eligible(leader))
        return false;
    auto plan = preflight();
    if (!plan)
        return false;
    return plan->PublishFree(leader);
}

void CancelTypedDungeonPreflight(entt::entity dungeon)
{
    CDungeonManager::instance().Destroy(DungeonSystem::GetId(dungeon));
}

void RequestTypedDungeonReward(entt::entity, entt::entity dungeon, std::string flag, std::string_view code)
{
    if (itemDeliverySucceeds && !code.empty() && !DungeonSystem::GetFlag(dungeon, flag))
    {
        ++rewardDeliveries;
        DungeonSystem::SetFlag(dungeon, flag, 1);
    }
}

void QueueTypedDungeonCleanup(entt::entity, std::string_view, std::uint32_t) {}
void QueueTypedItemGrant(entt::entity, const auriga::item::ItemGrant&) {}
void PumpTypedItemGrants(entt::entity) {}
void SendTypedInventory(entt::entity) {}
bool TypedGatheringAdmitted(entt::entity) { return false; }
bool TypedGatheringActive(entt::entity) { return false; }
std::uint64_t TypedItemEffectNow() { return 0; }
auriga::item::InstantRecoveryAdmission TypedRecoveryAdmission(entt::entity,
    std::optional<std::uint32_t>, std::uint32_t) { return {}; }

std::optional<auriga::item::ItemKey> FindTypedDungeonUseKey(auriga::item::DungeonUseRole) { return {}; }

bool DropTypedLoot(const auriga::item::ItemGrant&, std::int32_t, std::int32_t, std::int32_t,
    std::int32_t, entt::entity, std::uint64_t) { return false; }

bool UseTypedDungeonAction(entt::entity, const auriga::item::PersistentItem&,
    const auriga::item::ItemCatalog&, TypedDungeonPlanner, bool) { return false; }

namespace auriga::item::runtime {
std::shared_ptr<const ItemCatalog> CurrentCatalog() noexcept { return {}; }
std::vector<ItemInstanceId> PeekInstanceIds(std::size_t) { return {}; }
void SpendInstanceIds(std::size_t) {}
bool RequestCommit(ItemOwner, std::uint64_t, ItemCommit, std::function<void(CommitOutcome)>) { return false; }
}

namespace PartySystem {
uint32_t GetLeaderPID(entt::entity) { return 999; }
entt::entity GetLeader(entt::entity) { return entt::null; }
uint32_t GetMemberCount(entt::entity) { return 2; }
uint32_t GetNearMemberCount(entt::entity) { return 2; }
void SetDungeon(entt::entity party, entt::entity dungeon) {
    partyDungeonSets.emplace_back(party, dungeon);
}
}

namespace ecs::SocialSystem {
entt::entity GetParty(entt::entity e) { const auto* actor = ActorOf(e); return actor ? actor->party : entt::null; }
entt::entity GetDungeon(entt::entity e) { return DungeonSystem::GetMemberDungeon(e); }
void SetDungeon(entt::entity e, entt::entity dungeon) { DungeonSystem::SetMemberDungeon(e, dungeon); }
void ClearDungeonIfOtherMap(entt::entity e, int32_t mapIndex) {
    DungeonSystem::ClearMemberDungeonIfOtherMap(e, mapIndex);
}
}

namespace {
bool PartyHandleClearedTo(entt::entity party) {
    for (const auto& [target, dungeon] : partyDungeonSets)
        if (target == party && dungeon == entt::null)
            return true;
    return false;
}

// ---------------------------------------------------------------------------
// Manager create / find / destroy
// ---------------------------------------------------------------------------
void WholeMapIsolationAndCallbackLifetime() {
    Reset();
    const auto dungeon = CDungeonManager::instance().Create(101);
    const auto otherDungeon = CDungeonManager::instance().Create(102);
    const int32_t sourceIndex = State(dungeon).mapIndex, otherIndex = State(otherDungeon).mapIndex;
    const auto a = Player(901), b = Player(902), foreign = Player(903), detached = Player(904);
    PlaceOnMap(a, sourceIndex); PlaceOnMap(b, sourceIndex); PlaceOnMap(foreign, otherIndex);
    PlaceOnMap(detached, sourceIndex); ecs::RemoveFromSector(g_registry, detached);
    Check(DungeonSystem::HasLivePlayers(dungeon), "published dungeon lost its PCs");
    DungeonSystem::CmdChat(dungeon, "map-isolation");
    Check(chatRecipients.size() == 2 && std::find(chatRecipients.begin(), chatRecipients.end(), foreign) == chatRecipients.end() &&
        std::find(chatRecipients.begin(), chatRecipients.end(), detached) == chatRecipients.end(), "map query included foreign/detached PC");
    chatRecipients.clear();
    onChat = [&](entt::entity current) { PlaceOnMap(current == a ? b : a, otherIndex); };
    DungeonSystem::CmdChat(dungeon, "move-during-query");
    onChat = {};
    Check(chatRecipients.size() == 1, "map query visited a later PC after transfer");

    PlaceOnMap(a, sourceIndex); PlaceOnMap(b, sourceIndex);
    chatRecipients.clear();
    const auto sourceHandle = ecs::MapHandleForIndex(sourceIndex);
    const auto sourceId = State(dungeon).id;
    entt::entity replacement = entt::null;
    onChat = [&](entt::entity) {
        CDungeonManager::instance().Destroy(sourceId);
        privateFixture.Next(sourceIndex);
        const auto recreated = CDungeonManager::instance().Create(101);
        replacement = Player(905); PlaceOnMap(replacement, State(recreated).mapIndex);
    };
    DungeonSystem::CmdChat(dungeon, "retire-during-query");
    onChat = {};
    Check(chatRecipients.size() == 1 && chatRecipients.front() != replacement,
        "retired map query visited old members or its replacement");
    Check(!ecs::MapWorld::instance().MapRuntime().Valid(sourceHandle) && ecs::MapHandleForIndex(sourceIndex) != sourceHandle,
        "reused map index revived the original generation");
    size_t staleVisits{};
    ecs::ForEachInMap(g_registry, sourceHandle, [&](entt::entity) { ++staleVisits; });
    Check(staleVisits == 0, "stale map handle recovered through its index");
    Check(DungeonSystem::IsValid(otherDungeon) && ecs::map::queries::Owner(ecs::MapWorld::instance().MapRuntime(), g_registry, foreign),
        "callback teardown affected a different private map");
}

void StaleDungeonOwnerCannotRetireReplacement() {
    Reset();
    const auto old = CDungeonManager::instance().Create(101);
    const auto handle = State(old).mapHandle;
    const auto index = State(old).mapIndex;
    const auto id = State(old).id;
    const auto member = Player(999);
    DungeonSystem::IncMember(old, member); DungeonSystem::DecMember(old, member);
    const auto activity = State(old).deadEvent;
    const auto deadline = ecs::MapActivityDeadline(PASSES_PER_SEC(300));
    Check(mapWorld.Activities().Valid(activity), "stale dungeon activity fixture missing");
    Check(ecs::MapInstances().Retire(handle), "external dungeon instance retirement failed");
    Check(!DungeonSystem::IsValid(old), "retired instance retained gameplay validity");
    Check(CDungeonManager::instance().FindByMapIndex(index) == entt::null, "retired instance exposed old dungeon");
    const auto fresh = CDungeonManager::instance().Create(101);
    Check(State(fresh).mapIndex == index && State(fresh).mapHandle != handle, "dungeon slot was not recycled by generation");
    ecs::UpdateMapActivities(deadline);
    Check(!mapWorld.Activities().Valid(activity) && DungeonSystem::IsValid(fresh),
        "retired map activity acted on replacement dungeon");
    const auto destroyed = privateMapsDestroyed, canceled = canceledTimers;
    CDungeonManager::instance().Destroy(id);
    Check(CDungeonManager::instance().FindByMapIndex(index) == fresh && ecs::MapInstances().Current(State(fresh).mapHandle),
        "late dungeon teardown removed replacement ownership");
    Check(privateMapsDestroyed == destroyed && canceledTimers == canceled, "late dungeon teardown retired/canceled replacement");
}

void CreateFindDestroy() {
    Reset();
    const entt::entity first = CDungeonManager::instance().Create(101);
    Check(first != entt::null && DungeonSystem::IsValid(first), "dungeon was not created");
    Check(privateMapsCreated == 1, "private map was not created");
    Check(State(first).mapIndex == 1010000 && State(first).originalMapIndex == 101, "dungeon indices wrong");
    Check(CDungeonManager::instance().Find(State(first).id) == first, "id lookup failed");
    Check(CDungeonManager::instance().FindByMapIndex(1010000) == first, "map lookup failed");
    Check(CDungeonManager::instance().Find(State(first).id + 99) == entt::null, "unknown id resolved");

    const entt::entity second = CDungeonManager::instance().Create(102);
    Check(second != entt::null && second != first, "second dungeon missing");
    Check(State(second).id != State(first).id, "ids were reused");

    const int32_t firstMap = State(first).mapIndex;
    const uint32_t firstId = State(first).id;
    CDungeonManager::instance().Destroy(firstId);
    Check(CDungeonManager::instance().FindByMapIndex(firstMap) == entt::null, "destroyed map still resolves");
    Check(!g_registry.valid(first), "destroyed dungeon entity survived");
    Check(privateMapsDestroyed == 1 && destroyedPrivateMaps.front() == firstMap, "private map not destroyed");
    Check(canceledTimers == 1, "server timers were not cancelled");
    Check(DungeonSystem::IsValid(second), "destroy removed the wrong dungeon");

    // A directly retired index entry must not resolve and a repeated destroy
    // must be a no-op.
    CDungeonManager::instance().Destroy(firstId);
    const uint32_t secondId = State(second).id;
    g_registry.destroy(second);
    Check(CDungeonManager::instance().Find(secondId) == entt::null, "stale index entry resolved");
    CDungeonManager::instance().Destroy(secondId);
    Check(privateMapsDestroyed == 1, "repeated destroy freed another map");
}

// ---------------------------------------------------------------------------
// Character membership and the dead event
// ---------------------------------------------------------------------------
void QuestEntryAdmission() {
    Reset();
    const auto leader = Player(999), member = Player(11), rejected = Player(12);
    const auto party = g_registry.create();
    auto& roster = g_registry.emplace<ecs::PartyState>(party).members;
    for (auto player : {leader, member, rejected}) {
        auto& actor = g_registry.get<Actor>(player);
        actor.party = party;
        roster[actor.pid].member = player;
        g_registry.emplace<ecs::DungeonMembership>(player);
    }
    Check(!DungeonSystem::CreateAndJoinAt(member, 101, 100, 100) &&
          !DungeonSystem::CreateAndJoinAt(leader, 101, INT32_MAX, 100) &&
          privateMapsCreated == 0 && warped.empty(), "ineligible quest entry allocated an instance");
    rejectedWarpActor = rejected;
    Check(DungeonSystem::CreateAndJoinAt(leader, 101, 100, 100), "party leader could not enter");
    const auto dungeon = DungeonSystem::GetMemberDungeon(leader);
    Check(DungeonSystem::GetMemberDungeon(member) == dungeon && DungeonSystem::GetMemberDungeon(rejected) == entt::null &&
          State(dungeon).members.size() == 2 && State(dungeon).partyCounts.at(party) == 2,
          "accepted party entries and recorded relations disagree");
    Reset();
    const auto solo = Player(22);
    g_registry.emplace<ecs::DungeonMembership>(solo);
    warpResult = false;
    Check(!DungeonSystem::CreateAndJoinAt(solo, 101, 100, 100) && privateMapsCreated == privateMapsDestroyed &&
          DungeonSystem::GetMemberDungeon(solo) == entt::null, "rejected transfer leaked an instance or membership");
    warpResult = true;
    Check(DungeonSystem::CreateAndJoinAt(solo, 101, 100, 100), "solo quest entry failed");
    const auto owner = DungeonSystem::GetMemberDungeon(solo);
    Check(State(owner).members.contains(solo), "solo quest entry skipped instance-side bookkeeping");
    const auto instanceIndex = State(owner).mapIndex;
    PlaceOnMap(solo, instanceIndex);
    releaseOnWarp = true;
    DungeonSystem::ExitAllLobby(owner, 1);
    Check(State(owner).members.empty() && State(owner).deadEvent, "last quest entrant left without scheduling retirement");
    ecs::RemoveFromSector(g_registry, solo);
    ecs::UpdateMapActivities(ecs::MapActivityDeadline(PASSES_PER_SEC(3)));
    Check(CDungeonManager::instance().FindByMapIndex(instanceIndex) == entt::null,
          "completed dungeon waited for the abandoned dungeon deadline");
}

void EntryPlanPreservesRefusedSourceAndDelaysEffects() {
    Reset();
    const auto actor = Player(33);
    const auto origin = ecs::PlayerRuntime::GetMapIndex(actor);
    TypedDungeonEntryPlan plan;
    plan.dungeon = CDungeonManager::instance().Create(101);
    plan.x = 100;
    plan.y = 100;
    plan.beforeWarp = [](entt::entity member) { ecs::MovementSystem::SetWarpLocationRaw(member, 219, 600, 800); };
    int memberEffects = 0, handoffs = 0, starts = 0;
    plan.entered = [&](entt::entity member) { Check(member == actor, "activated wrong entry participant"); ++memberEffects; };
    plan.handedOff = [&] { ++handoffs; };
    plan.start = [&] { ++starts; };
    ecs::MovementSystem::SetWarpLocationRaw(actor, 41, 12, 34);
    rejectedWarpActor = actor;
    Check(!plan.Dispatch(actor, origin), "rejected transfer returned success");
    const auto saved = ecs::MovementSystem::GetWarpLocation(actor);
    Check(saved.mapIndex == 41 && saved.x == 12 && saved.y == 34, "failed plan rewrote the source warp");
    Check(memberEffects == 0 && handoffs == 0 && starts == 0, "dispatch alone applied content effects");
    rejectedWarpActor = entt::null;
    Check(plan.Dispatch(actor, origin), "accepted handoff was refused");
    Check(memberEffects == 0 && handoffs == 0 && starts == 0, "paid handoff ran arrival effects without settlement");
    Check(plan.PublishFree(actor), "free run stopped using its immediate activation path");
    Check(memberEffects == 1 && handoffs == 1 && starts == 1, "free run did not activate its content once");
}

void PaidHandoffStaysBoundToIssuedRun() {
    using ecs::DungeonHandoffAction;
    auriga::item::DungeonEntryDestination issued{{}, 1010000};
    issued.reservation[0] = 1;
    const ecs::OutgoingDungeonHandoff handoff{issued};
    auto otherRun = issued;
    otherRun.reservation[0] = 2;
    Check(handoff.Check(issued.mapIndex, issued) == DungeonHandoffAction::Continue,
          "the original paid run did not accept its handoff");
    Check(handoff.Check(issued.mapIndex, std::nullopt) == DungeonHandoffAction::ReturnToPublic,
          "recycling the index for a free run admitted a stale paid handoff");
    Check(handoff.Check(issued.mapIndex, otherRun) == DungeonHandoffAction::ReturnToPublic,
          "a different reservation reused the issued run's handoff");
    Check(handoff.Check(issued.mapIndex + 1, std::nullopt) == DungeonHandoffAction::ReturnToPublic,
          "a warp to another private index reused the issued handoff");
    Check(handoff.Check(41, std::nullopt) == DungeonHandoffAction::Release,
          "a superseding public warp did not release the reservation");
}

void MembershipAndDeadEvent() {
    Reset();
    const entt::entity dungeon = CDungeonManager::instance().Create(101);
    const int32_t mapIndex = State(dungeon).mapIndex;

    const entt::entity player = Player(11);
    warpResult = false;
    DungeonSystem::Join_Coords(dungeon, player, 100, 100, mapIndex);
    const auto abandoned = State(dungeon).deadEvent;
    Check(abandoned && State(dungeon).members.empty(), "standalone refused entry left an empty instance unscheduled");
    DungeonSystem::Join_Coords(dungeon, player, 100, 100, mapIndex);
    Check(State(dungeon).deadEvent == abandoned, "second refusal postponed the empty instance deadline");
    warpResult = true;
    DungeonSystem::Join_Coords(dungeon, player, 100, 100, mapIndex);
    Check(!State(dungeon).deadEvent && !mapWorld.Activities().Valid(abandoned),
        "successful entry failed to cancel the abandoned instance deadline");
    Check(State(dungeon).members.count(player) == 1, "entry did not register the member");
    Check(!warped.empty() && warped.back() == player, "entry did not warp the member");
    Check(DungeonSystem::GetMemberDungeon(player) == dungeon, "member relation missing");

    // A warp on the dungeon's own map keeps the membership.
    DungeonSystem::ClearMemberDungeonIfOtherMap(player, mapIndex);
    Check(DungeonSystem::GetMemberDungeon(player) == dungeon, "same-map warp dropped the membership");

    // Leaving the map releases it and arms the dead event.
    DungeonSystem::ClearMemberDungeonIfOtherMap(player, 1);
    Check(DungeonSystem::GetMemberDungeon(player) == entt::null, "leave kept the membership");
    Check(State(dungeon).members.empty(), "leave kept the member counted");
    const auto activity = State(dungeon).deadEvent;
    const auto deadline = ecs::MapActivityDeadline(PASSES_PER_SEC(300));
    Check(activity && mapWorld.Activities().Valid(activity) && legacyEventCreates == 0, "dead activity was not armed independently of generic events");

    // A live player on the map blocks the teardown and the callback re-arms.
    const auto blocker = Player(12); PlaceOnMap(blocker, mapIndex);
    Check(DungeonSystem::HasLivePlayers(dungeon), "live player was not found on the map");
    ecs::UpdateMapActivities(deadline);
    Check(DungeonSystem::IsValid(dungeon), "dungeon was destroyed under a live player");
    Check(State(dungeon).deadEvent == activity && mapWorld.Activities().Valid(activity), "re-armed activity was replaced");

    // When the map is empty the callback retires the instance.
    ecs::RemoveFromSector(g_registry, blocker);
    Check(!DungeonSystem::HasLivePlayers(dungeon), "empty map reported a player");
    const uint32_t id = State(dungeon).id;
    ecs::UpdateMapActivities(deadline + PASSES_PER_SEC(3) - 1);
    Check(DungeonSystem::IsValid(dungeon), "dead activity skipped the three-second retry delay");
    ecs::UpdateMapActivities(deadline + PASSES_PER_SEC(3));
    Check(CDungeonManager::instance().Find(id) == entt::null, "dead event left the dungeon registered");
    Check(privateMapsDestroyed == 1, "dead event left the private map");
    Check(!mapWorld.Activities().Valid(activity), "completed dungeon retained its activity");
}

// ---------------------------------------------------------------------------
// Monster counting
// ---------------------------------------------------------------------------
void MonsterCounting() {
    Reset();
    const entt::entity dungeon = CDungeonManager::instance().Create(101);
    const entt::entity other = CDungeonManager::instance().Create(102);

    const entt::entity first = Monster(501);
    DungeonSystem::SetMemberDungeon(first, dungeon);
    Check(DungeonSystem::CountMonster(dungeon) == 1, "monster entry was not counted");
    Check(DungeonSystem::CountMonster(other) == 0, "monster was counted into the wrong dungeon");

    const entt::entity second = Monster(502);
    DungeonSystem::SetMemberDungeon(second, dungeon);
    Check(DungeonSystem::CountMonster(dungeon) == 2, "second monster was not counted");

    // Reassignment must not leak into the old dungeon (legacy IncMonster did).
    DungeonSystem::SetMemberDungeon(second, other);
    Check(DungeonSystem::CountMonster(dungeon) == 1, "reassignment left the old count");
    Check(DungeonSystem::CountMonster(other) == 1, "reassignment did not count the new dungeon");

    // A monster destroyed outside the kill path is pruned on read.
    DungeonSystem::RemoveMonster(first);
    Check(DungeonSystem::CountMonster(dungeon) == 0, "explicit removal did not decrement");
    g_registry.destroy(second);
    Check(DungeonSystem::CountMonster(other) == 0, "destroyed monster stayed in the count");
}

// ---------------------------------------------------------------------------
// Unique mobs and flags
// ---------------------------------------------------------------------------
void UniqueMobsAndFlags() {
    Reset();
    const entt::entity dungeon = CDungeonManager::instance().Create(101);
    Check(State(dungeon).mapIndex != 0, "map index missing");

    Check(DungeonSystem::GetFlag(dungeon, "floor") == 0, "missing flag default changed");
    DungeonSystem::SetFlag(dungeon, "floor", 3);
    Check(DungeonSystem::GetFlag(dungeon, "floor") == 3, "flag was not stored");

    const entt::entity boss = DungeonSystem::SpawnMob(dungeon, 700, 10, 20);
    Check(boss != entt::null && DungeonSystem::CountMonster(dungeon) == 1, "spawn did not register the mob");
    Check(affected.size() == 0, "spawn added an affect early");

    DungeonSystem::SetUnique(dungeon, "boss", ecs::PlayerRuntime::GetPacketVID(boss));
    Check(!affected.empty() && affected.back() == boss, "unique affect missing");
    Check(DungeonSystem::GetUniqueVid(dungeon, "boss") == static_cast<int32_t>(ecs::PlayerRuntime::GetPacketVID(boss)),
        "unique vid lookup failed");
    Check(DungeonSystem::GetUniqueVid(dungeon, "missing") == -1, "missing unique did not answer -1");
    Check(!DungeonSystem::IsUniqueDead(dungeon, "boss"), "fresh unique counts as dead");

    DungeonSystem::KillUnique(dungeon, "boss");
    Check(!deadChecks.empty() && deadChecks.back() == boss, "unique was not killed");

    // A retired unique handle answers -1 instead of a recycled mob.
    g_registry.destroy(boss);
    Check(DungeonSystem::GetUniqueVid(dungeon, "boss") == -1, "retired unique handle still resolved");
}

// ---------------------------------------------------------------------------
// Teardown clears every relation
// ---------------------------------------------------------------------------
void DestroyClearsRelations() {
    Reset();
    const entt::entity dungeon = CDungeonManager::instance().Create(101);
    const entt::entity party = g_registry.create();
    const entt::entity player = Player(21);
    const entt::entity mob = Monster(601);

    DungeonSystem::IncPartyMember(dungeon, party, player);
    DungeonSystem::SetMemberDungeon(mob, dungeon);
    partyDungeonSets.clear();

    CDungeonManager::instance().Destroy(State(dungeon).id);

    Check(!g_registry.valid(dungeon), "destroy left the dungeon entity");
    Check(DungeonSystem::GetMemberDungeon(player) == entt::null, "member relation survived destroy");
    Check(ecs::SocialSystem::GetDungeon(mob) == entt::null, "monster relation survived destroy");
    Check(PartyHandleClearedTo(party), "party dungeon handle survived destroy");

    // A stale handle never resolves to a recycled entity.
    Check(DungeonSystem::GetId(dungeon) == 0 && DungeonSystem::GetMapIndex(dungeon) == 0,
        "stale handle answered state");
    Check(CDungeonManager::instance().FindByMapIndex(1010000) == entt::null, "stale map index resolved");
}

void TeardownCallbacksPreserveReplacementRelations() {
    Reset();
    const auto old=CDungeonManager::instance().Create(101), fresh=CDungeonManager::instance().Create(102);
    const auto first=Player(85), second=Player(86);
    PlaceOnMap(first,State(old).mapIndex); PlaceOnMap(second,State(old).mapIndex);
    DungeonSystem::SetMemberDungeon(first,old); DungeonSystem::SetMemberDungeon(second,old);
    g_registry.remove<ecs::DirtyTag>(first);g_registry.remove<ecs::DirtyTag>(second);
    int oldCalls{},freshCalls{};
    const auto oldActivity=ecs::ScheduleDungeonActivity(old,0xf001,PASSES_PER_SEC(1),
        [&](ecs::activity::Handle,const ecs::activity::Payload&)->int64_t{++oldCalls;return 0;});
    struct Observer {
        entt::entity old,fresh,first,second,survivor{entt::null};
        uint32_t oldId{}; bool fired{}; int* freshCalls{}; ecs::activity::Handle successor;
        void Changed(entt::registry&,entt::entity current) {
            if(fired)return;fired=true;survivor=current==first?second:first;
            DungeonSystem::SetMemberDungeon(survivor,fresh);PlaceOnMap(survivor,State(fresh).mapIndex);
            CDungeonManager::instance().Destroy(oldId);
            const auto counter=freshCalls;
            successor=ecs::ScheduleDungeonActivity(fresh,0xf002,PASSES_PER_SEC(1),
                [counter](ecs::activity::Handle,const ecs::activity::Payload&)->int64_t{++*counter;return 0;});
        }
    } observer{old,fresh,first,second,entt::null,State(old).id,false,&freshCalls,{}};
    entt::scoped_connection connection{g_registry.on_construct<ecs::DirtyTag>().connect<&Observer::Changed>(observer)};
    CDungeonManager::instance().Destroy(State(old).id);
    Check(observer.fired&&!g_registry.valid(old)&&DungeonSystem::IsValid(fresh),"teardown callback did not safely retire original owner");
    Check(DungeonSystem::GetMemberDungeon(observer.survivor)==fresh&&State(fresh).members.contains(observer.survivor),
        "old teardown cleared replacement dungeon relation");
    Check(!mapWorld.Activities().Valid(oldActivity)&&mapWorld.Activities().Valid(observer.successor),
        "old teardown retained its activity or canceled replacement activity");
    AdvanceSeconds(1);Check(!oldCalls&&freshCalls==1,"teardown callback dispatched old work or lost replacement work");
}

void PyramidEntryAndProgression() {
    Reset(); privateFixture.Next(3570000);
    auto& pyramid = CPyramidDungeonRazor93::instance();
    const auto player = Player(41); g_registry.get<Actor>(player).mapIndex = 219;
    Check(pyramid.OnClickNpc(player), "pyramid entrance was not handled");
    const auto dungeon = CDungeonManager::instance().FindByMapIndex(3570000);
    Check(dungeon != entt::null, "pyramid entrance did not create an instance");
    // The network transfer can take several seconds. Starting on the NPC click
    // sends the one-shot notice to an empty map and marks it already started.
    Check(mapWorld.Activities().Size()==0 && spawned.empty(), "pyramid prepared before the player arrived");
    g_registry.get<Actor>(player).mapIndex = 3570000; PlaceOnMap(player, g_registry.get<Actor>(player).mapIndex);
    pyramid.OnPlayerLogin(player);
    Check(DungeonSystem::GetMemberDungeon(player) == dungeon, "pyramid arrival did not attach the player");
    const auto prepare = Activity(dungeon, 0x1800);
    Check(bool(prepare) && mapWorld.Activities().Size()==1, "pyramid arrival did not schedule preparation");
    pyramid.OnPlayerLogin(player);
    Check(Activity(dungeon,0x1800) == prepare && mapWorld.Activities().Size()==1, "repeated login duplicated preparation");
    AdvanceSeconds(1);
    Check(!mapWorld.Activities().Valid(prepare), "pyramid preparation did not finish");
    Check(spawned.size() == 7 && DungeonSystem::GetFlag(dungeon, "step") == 7,
        "pyramid did not spawn its seven initial metins");
    Check(!notices.empty() && notices.back() == "[Pyramid] Destroy all metins!",
        "arrived player missed the pyramid start notice");
    const auto unrelated = Monster(8474); g_registry.get<Actor>(unrelated).mapIndex = 3579999;
    pyramid.OnMobKilled(player, unrelated);
    Check(DungeonSystem::GetFlag(dungeon, "step") == 7, "a kill from another private instance advanced the pyramid");
    const auto kill = [&](entt::entity victim) {
        DungeonSystem::RemoveMonster(victim); // Real CombatSystem::Dead does this before Reward.
        pyramid.OnMobKilled(player, victim);
    };
    auto metins = spawned;
    for (auto metin : metins) kill(metin);
    Check(DungeonSystem::GetFlag(dungeon, "step") == 0 && spawned.size() == 8 &&
        ecs::PlayerRuntime::GetRaceNum(spawned.back()) == 4157, "last metin did not spawn the stone");
    kill(spawned.back());
    Check(regensLoaded == 1 && spawned.size() == 12, "stone death did not load the monster wave");
    std::vector<entt::entity> wave(spawned.begin() + 8, spawned.end());
    for (size_t i = 0; i < wave.size(); ++i) {
        kill(wave[i]);
        Check(spawned.size() == (i + 1 == wave.size() ? 13 : 12), "boss spawned before the last monster or not at all");
    }
    Check(ecs::PlayerRuntime::GetRaceNum(spawned.back()) == 4158, "wave spawned the wrong boss");
    kill(spawned.back());
    Check(DungeonSystem::GetFlag(dungeon, "was_completed") == 1 &&
        ecs::PlayerRuntime::GetRaceNum(spawned.back()) == 9331, "boss death did not complete the run/spawn exit NPC");
    const auto count = spawned.size();
    pyramid.OnPlayerLogin(player);
    Check(spawned.size() == count && DungeonSystem::GetFlag(dungeon, "was_completed") == 1,
        "login restarted a completed pyramid");
}

void PyramidFirstPartyArrivalAndMissingInstance() {
    Reset(); privateFixture.Next(3570001);
    auto& pyramid = CPyramidDungeonRazor93::instance();
    const auto dungeon = CDungeonManager::instance().Create(357), player = Player(42);
    g_registry.get<Actor>(player).mapIndex = 3570001;
    // The leader may load later than another member. The first valid arrival
    // must start exactly once, even when that arrival is not the leader.
    g_registry.get<Actor>(player).party = g_registry.create();
    PlaceOnMap(player, g_registry.get<Actor>(player).mapIndex);
    pyramid.OnPlayerLogin(player);
    Check(bool(Activity(dungeon,0x1800)) && DungeonSystem::GetFlag(dungeon, "floor") == 2,
        "non-leader first arrival left pyramid uninitialized");
    AdvanceSeconds(1);
    Check(!Activity(dungeon,0x1800) && spawned.size() == 7,
        "party arrival failed to spawn the initial metins");
    g_registry.get<Actor>(player).party = entt::null;
    g_registry.get<Actor>(player).mapIndex = 3579999;
    warped.clear(); pyramid.OnPlayerLogin(player);
    Check(!warped.empty() && warped.back() == player, "missing private instance stranded a reconnecting player");
}

void PyramidRejoinCoordinatesAndFailedWarp() {
    Reset(); privateFixture.Next(3570002);
    const auto dungeon = CDungeonManager::instance().Create(357), player = Player(43);
    DungeonSystem::SetFlag(dungeon, "floor", 2);
    auto& actor = g_registry.get<Actor>(player); actor.mapIndex = 219;
    actor.flags = {{"dungeonpyramid_razor93.disconnect", 1300}, {"dungeonpyramid_razor93.idx", 3570002},
        {"dungeonpyramid_razor93.ch", 1}};
    auto& pyramid = CPyramidDungeonRazor93::instance();
    warpResult = false;
    pyramid.OnClickNpc(player);
    Check(actor.flags["dungeonpyramid_razor93.idx"] == 3570002, "failed pyramid rejoin erased the recovery flags");
    Check(warpTargets.back() == std::tuple<int32_t,int32_t,int32_t>{979600,2366000,3570002},
        "pyramid rejoin used coordinates from a different base map");
    warpResult = true;
    pyramid.OnClickNpc(player);
    Check(actor.flags["dungeonpyramid_razor93.idx"] == 0 && actor.flags["dungeonpyramid_razor93.disconnect"] == 0,
        "successful pyramid rejoin retained consumed recovery flags");
}

struct Controller {
    int base; const char* floor; uint32_t objective;
    std::function<void(entt::entity)> login;
    std::function<void(entt::entity,entt::entity)> kill;
};
std::vector<Controller> Controllers() {
    return {
        {355,"floor",8009,[](auto e){COrcsDungeon::instance().OnPlayerLogin(e);},[](auto a,auto b){COrcsDungeon::instance().OnMobKilled(a,b);}},
        {369,"floor",8054,[](auto e){CTritonTempleDungeon::instance().OnPlayerLogin(e);},[](auto a,auto b){CTritonTempleDungeon::instance().OnMobKilled(a,b);}},
        {377,"val_floor",171,[](auto e){CValentineDungeon::instance().OnPlayerLogin(e);},[](auto a,auto b){CValentineDungeon::instance().OnMobKilled(a,b);}},
        {366,"easter_floor",8461,[](auto e){CEasterDungeon::instance().OnPlayerLogin(e);},[](auto a,auto b){CEasterDungeon::instance().OnMobKilled(a,b);}},
        {373,"floor",8042,[](auto e){CNightmareDungeonRazor93::instance().OnPlayerLogin(e);},[](auto a,auto b){CNightmareDungeonRazor93::instance().OnMobKilled(a,b);}},
        {218,"floor",8202,[](auto e){CRuneDungeon::instance().OnPlayerLogin(e);},[](auto a,auto b){CRuneDungeon::instance().OnMobKilled(a,b);}},
        {161,"hw22_floor",8738,[](auto e){CHalloween2022Dungeon::instance().OnPlayerLogin(e);},[](auto a,auto b){CHalloween2022Dungeon::instance().OnMobKilled(a,b);}},
        {179,"vk_floor",8821,[](auto e){CVikingDungeon::instance().OnPlayerLogin(e);},[](auto a,auto b){CVikingDungeon::instance().OnMobKilled(a,b);}},
        {357,"floor",8474,[](auto e){CPyramidDungeonRazor93::instance().OnPlayerLogin(e);},[](auto a,auto b){CPyramidDungeonRazor93::instance().OnMobKilled(a,b);}}
    };
}

void ControllerInstanceIsolation() {
    for (const auto& c:Controllers()) {
        Reset();privateFixture.Next(c.base*10000);
        const auto dungeon=CDungeonManager::instance().Create(c.base), player=Player(60), victim=Monster(c.objective);
        g_registry.get<Actor>(player).mapIndex=c.base*10000;
        g_registry.get<Actor>(victim).mapIndex=c.base*10000+1;
        DungeonSystem::SetFlag(dungeon,c.floor,c.base==179?3:c.base==377||c.base==366||c.base==218||c.base==161?1:2);
        for (const auto& key:{"step","step2","val_step","easter_step","vk_floor2_remain"}) DungeonSystem::SetFlag(dungeon,key,4);
        DungeonSystem::SetFlag(dungeon,"hw22_can_destroy_first_stone",1);
        const auto before=State(dungeon).flags;
        c.kill(player,victim);
        Check(State(dungeon).flags==before && spawned.empty() && mapWorld.Activities().Size()==0,"cross-instance kill changed a dungeon");
        c.kill(entt::null,victim);
        Check(State(dungeon).flags==before,"missing killer changed a dungeon");
    }
}

void PrototypeCountAndProtectedCleanup() {
    Reset();const auto dungeon=CDungeonManager::instance().Create(367);
    auto first=DungeonSystem::SpawnMob(dungeon,5121,1,1),second=DungeonSystem::SpawnMob(dungeon,5122,1,1),boss=DungeonSystem::SpawnMob(dungeon,2832,1,1);
    Check(DungeonSystem::CountMonster(dungeon,5121)==1 && DungeonSystem::CountMonster(dungeon,5122)==1,"prototype filter includes other objectives");
    g_registry.get<Actor>(first).dead=true;
    Check(DungeonSystem::CountMonster(dungeon,5121)==0 && DungeonSystem::CountMonster(dungeon)==2,"dead corpse held wave counter");
    CombatSystem::SetInvincible(boss,true);
    DungeonSystem::KillAll(dungeon);
    Check(CombatSystem::IsDead(boss) && DungeonSystem::CountMonster(dungeon)==0,"cleanup left protected boss in counter");
    Check(IS_SET(g_registry.get<ecs::CharacterRuntimeFlagsComponent>(boss).instantFlag,INSTANT_FLAG_NO_REWARD),"cleanup retained quest reward credit");
}

void DelayedControllerStartupAndCorpseCounters() {
    auto controllers=Controllers();
    for (size_t index=0;index<4;++index) {
        auto& c=controllers[index];Reset();privateFixture.Next(c.base*10000);
        auto player=Player(61);g_registry.get<Actor>(player).mapIndex=219;
        g_registry.get<Actor>(player).level=index==0?50:index==1?65:75;
        const bool entered=index==0?COrcsDungeon::instance().OnClickNpc(player):index==1?CTritonTempleDungeon::instance().OnClickNpc(player):index==2?CValentineDungeon::instance().OnClickNpc(player):CEasterDungeon::instance().OnClickNpc(player);
        const auto dungeon=CDungeonManager::instance().FindByMapIndex(c.base*10000);
        Check(entered && dungeon!=entt::null,"controller entrance failed");
        Check(mapWorld.Activities().Size()==0 && spawned.empty(),"controller prepared before client arrival");
        g_registry.get<Actor>(player).mapIndex=c.base*10000;PlaceOnMap(player, g_registry.get<Actor>(player).mapIndex);
        c.login(player);auto prepare=Activity(dungeon,PreparationSlot(c.base));Check(bool(prepare),"arrival did not schedule controller startup");
        AdvanceSeconds(1);
        Check(!mapWorld.Activities().Valid(prepare),"controller startup retained its slot");
        Check(spawned.size()==(index==0?5:index==1?36:11),"controller did not create initial objectives");
        if (index<2) {
            auto end=Activity(dungeon,index==0?0x1201:0x1401);auto seals=spawned;auto boss=spawned.back();
            Check(bool(end),"controller end timer missing");
            for (size_t n=0;n+1<seals.size();++n) {DungeonSystem::RemoveMonster(seals[n]);c.kill(player,seals[n]);}
            Check(!g_registry.get<Actor>(boss).invincible,"last seal did not unlock boss");
            AdvanceSeconds(1799); // actual end deadline cancels the remaining controller slots.
            Check(!mapWorld.Activities().Valid(end),"controller end timer survived completion");
        } else {
            auto stones=spawned;
            for(auto stone:stones){DungeonSystem::RemoveMonster(stone);g_registry.get<Actor>(stone).dead=true;c.kill(player,stone);}
            auto transition=Activity(dungeon,index==2?0x1103:0x1003);Check(bool(transition)&&transition!=prepare,"last stone did not schedule next floor");
            AdvanceSeconds(10);
            auto wave=std::vector<entt::entity>(spawned.begin()+11,spawned.end());
            Check(wave.size()==17,"floor two objectives missing");
            PlaceOnMap(player, g_registry.get<Actor>(player).mapIndex);
            for(auto mob:wave){DungeonSystem::RemoveMonster(mob);g_registry.get<Actor>(mob).dead=true;c.kill(player,mob);}
            const auto settle=Activity(dungeon,index==2?0x1102:0x1002);Check(bool(settle),"settle activity missing");AdvanceSeconds(1);
            Check(DungeonSystem::GetFlag(dungeon,c.floor)==3,"dead corpses prevented floor two boss spawn");
            c.kill(player,spawned.back());auto exit=Activity(dungeon,index==2?0x1101:0x1001);Check(bool(exit),"exit activity missing");AdvanceSeconds(30);
        }
    }
}

void RejoinFloorsAndRejectedTransfers() {
    for (int base:{377,366,373,218,161,179}) {
        Reset();privateFixture.Next(base*10000+9);
        const auto dungeon=CDungeonManager::instance().Create(base), player=Player(70);
        auto& actor=g_registry.get<Actor>(player);actor.mapIndex=219;
        const std::string prefix=base==377?"valentine_dungeon":base==366?"easter_dungeon":base==373?"nightmare_razor93":base==218?"rune_zone":base==161?"halloween2022":"vikingdungeon_zone";
        // Nightmare uses the original Lua quest prefix.
        const std::string actualPrefix=base==373?"nightmare_zone_razor93_prepare":prefix;
        actor.flags={{actualPrefix+".disconnect",1300},{actualPrefix+".idx",base*10000+9},{actualPrefix+".ch",1}};
        DungeonSystem::SetFlag(dungeon,base==377?"val_floor":base==366?"easter_floor":base==161?"hw22_floor":base==179?"vk_floor":"floor",2);
        auto npc=Monster(base==161?9475:9615);g_registry.get<Actor>(npc).mapIndex=219;
        auto click=[&]{
            if(base==377)CValentineDungeon::instance().OnClickNpc(player);
            else if(base==366)CEasterDungeon::instance().OnClickNpc(player);
            else if(base==373)CNightmareDungeonRazor93::instance().OnClickNpc(player);
            else if(base==218)CRuneDungeon::instance().OnClickNpc(player);
            else if(base==161)CHalloween2022Dungeon::instance().OnClickNpc(player,npc);
            else CVikingDungeon::instance().OnClickNpc(player,npc);
        };
        warpResult=false;click();
        Check(!warpTargets.empty(),"rejoin did not attempt transfer");
        Check(actor.flags[actualPrefix+".disconnect"]==1300,"rejected rejoin consumed recovery window");
        if(base==377)Check(warpTargets.back()==std::tuple<int32_t,int32_t,int32_t>{1156400,233700,3770009},"Valentine rejoin returned to floor one");
        if(base==366)Check(warpTargets.back()==std::tuple<int32_t,int32_t,int32_t>{747100,61400,3660009},"Easter rejoin returned to floor one");
        warpResult=true;click();
        if(base!=377 && base!=366)Check(actor.flags[actualPrefix+".disconnect"]==0,"successful rejoin retained recovery window");
    }
}

void RuneAndNightmareProgression() {
    for (int base:{218,373}) {
        Reset();privateFixture.Next(base*10000+12);
        const auto dungeon=CDungeonManager::instance().Create(base),player=Player(72);
        g_registry.get<Actor>(player).mapIndex=base*10000+12;
        g_registry.get<Actor>(player).party=g_registry.create();
        PlaceOnMap(player, g_registry.get<Actor>(player).mapIndex);
        auto login=[&]{if(base==218)CRuneDungeon::instance().OnPlayerLogin(player);else CNightmareDungeonRazor93::instance().OnPlayerLogin(player);};
        auto kill=[&](auto victim){DungeonSystem::RemoveMonster(victim);g_registry.get<Actor>(victim).dead=true;if(base==218)CRuneDungeon::instance().OnMobKilled(player,victim);else CNightmareDungeonRazor93::instance().OnMobKilled(player,victim);};
        login();auto prepare=Activity(dungeon,PreparationSlot(base));Check(bool(prepare),"Rune/Nightmare prepare activity missing");
        Check(DungeonSystem::GetMemberDungeon(player)==dungeon,"controller login did not attach party member");
        Check(DungeonSystem::GetFlag(dungeon,"floor")>0,"first non-leader arrival did not start controller");
        const auto n=mapWorld.Activities().Size();login();Check(mapWorld.Activities().Size()==n&&Activity(dungeon,PreparationSlot(base))==prepare,"repeated login duplicated preparation");
        AdvanceSeconds(1);auto end=Activity(dungeon,base==218?0x1301:0x1601);Check(bool(end),"Rune/Nightmare end activity missing");
        if(base==218) {
            auto check=Activity(dungeon,0x1303);Check(bool(check),"Rune unlock check missing");AdvanceSeconds(2);
            for(size_t i=0;i<6;++i) {
                entt::entity target=entt::null;
                for(auto e:spawned) if(!g_registry.get<Actor>(e).dead && !g_registry.get<Actor>(e).invincible) {target=e;break;}
                Check(target!=entt::null,"Rune did not unlock next stone");kill(target);
            }
            Check(DungeonSystem::GetFlag(dungeon,"floor")==2,"six stones did not advance Rune");
            const auto before=State(dungeon).flags;
            const auto wrongBoss=Monster(3998);g_registry.get<Actor>(wrongBoss).mapIndex=base*10000+12;
            CRuneDungeon::instance().OnMobKilled(player,wrongBoss);
            Check(State(dungeon).flags==before,"Rune accepted another floor's boss");
        } else {
            for(int wave=0;wave<3;++wave) {
                const auto mobs=spawned;
                for(auto e:mobs) if(!g_registry.get<Actor>(e).dead) kill(e);
            }
            Check(spawned.size()==19 && ecs::PlayerRuntime::GetRaceNum(spawned.back())==4203,"Nightmare waves did not reach boss");
        }
        AdvanceSeconds(base==218?3899:1799);
        Check(!mapWorld.Activities().Valid(end),"Rune/Nightmare terminal activity retained");
    }
}

void DungeonChestDelivery() {
    for(int base:{161,179}) {
        Reset();privateFixture.Next(base*10000+15);
        const auto dungeon=CDungeonManager::instance().Create(base),player=Player(73);
        g_registry.get<Actor>(player).mapIndex=base*10000+15;
        DungeonSystem::SetFlag(dungeon,base==161?"hw22_completed":"vk_completed",1);
        auto chest=Monster(base==161?9484:9626);g_registry.get<Actor>(chest).mapIndex=base*10000+15;
        auto click=[&]{return base==161?CHalloween2022Dungeon::instance().OnClickNpc(player,chest):CVikingDungeon::instance().OnClickNpc(player,chest);};
        const char* key=base==161?"hw22_reward_73":"vk_reward_73";
        Check(click() && DungeonSystem::GetFlag(dungeon,key)==0,"failed item delivery consumed chest reward");
        itemDeliverySucceeds=true;Check(click() && rewardDeliveries==1 && DungeonSystem::GetFlag(dungeon,key)==1,"chest did not deliver reward");
        Check(click() && rewardDeliveries==1,"chest gave duplicate reward");
        g_registry.get<Actor>(chest).mapIndex++;
        Check(!click() && rewardDeliveries==1,"chest accepted another private instance");
    }
    Reset();privateFixture.Next(1610016);
    const auto dungeon=CDungeonManager::instance().Create(161),player=Player(74),boss=Monster(4584);
    g_registry.get<Actor>(player).mapIndex=1610016;g_registry.get<Actor>(boss).mapIndex=1610016;
    PlaceOnMap(player, g_registry.get<Actor>(player).mapIndex);
    DungeonSystem::SetFlag(dungeon,"hw22_floor",2);DungeonSystem::SetFlag(dungeon,"hw22_f2_final_boss",1);
    CHalloween2022Dungeon::instance().OnMobKilled(player,boss);
    bool chest=false;for(auto e:spawned)chest|=ecs::PlayerRuntime::GetRaceNum(e)==9484;
    Check(chest,"Halloween final boss did not create reward chest");
    auto out=Activity(dungeon,0x1502);Check(bool(out),"Halloween out activity missing");AdvanceSeconds(120);
}

void ContentActivitiesRejectRetiredOwners() {
    for (int base : {355,369,377,366,373,218,179,357}) {
        Reset(); privateFixture.Next(base*10000+33);
        const auto dungeon=CDungeonManager::instance().Create(base);
        const auto player=Player(80); PlaceOnMap(player,State(dungeon).mapIndex);
        const auto controllers=Controllers();
        const auto controller=std::find_if(controllers.begin(),controllers.end(),[&](const auto& c){return c.base==base;});
        Check(controller!=controllers.end(),"retired-owner fixture has no controller");
        controller->login(player);
        const auto activity=Activity(dungeon,PreparationSlot(base));
        Check(bool(activity),"retired-owner content timer missing");
        const auto task=mapWorld.Activities().Read(activity);
        const auto originalMap=State(dungeon).mapHandle; const auto index=State(dungeon).mapIndex;
        Check(task && task->owner==dungeon && task->map==originalMap && task->kind==PreparationSlot(base),
            "content timer did not capture original owner/map/slot");
        Check(ecs::MapInstances().Retire(originalMap),"external content map retirement failed");
        Check(!mapWorld.Activities().Valid(activity),"map retirement left content timer armed");
        const auto* oldSlots=g_registry.try_get<ecs::DungeonActivitySlots>(dungeon);
        Check(oldSlots&&oldSlots->values.empty(),"activity finalizer retained source slot");
        const auto fresh=CDungeonManager::instance().Create(base);
        Check(State(fresh).mapIndex==index&&State(fresh).mapHandle!=originalMap,"content map index did not recycle by generation");
        const auto observer=Player(81); PlaceOnMap(observer,index);
        const auto before=State(fresh).flags;
        chatRecipients.clear();spawned.clear();AdvanceSeconds(4000);
        Check(State(fresh).flags==before&&spawned.empty()&&chatRecipients.empty(),
            "retired content timer modified/notified replacement instance");
    }
}

void PyramidPrepareNoticeMayRetireItsOwner() {
    Reset();privateFixture.Next(3570044);
    const auto dungeon=CDungeonManager::instance().Create(357);
    const auto sourceMap=State(dungeon).mapHandle; const auto sourceIndex=State(dungeon).mapIndex; const auto id=State(dungeon).id;
    const auto first=Player(82),later=Player(83);PlaceOnMap(first,sourceIndex);PlaceOnMap(later,sourceIndex);
    CPyramidDungeonRazor93::instance().OnPlayerLogin(first);
    const auto activity=Activity(dungeon,0x1800);
    entt::entity fresh=entt::null, replacementPlayer=entt::null;
    chatRecipients.clear();
    onChat=[&](entt::entity){
        onChat={};CDungeonManager::instance().Destroy(id);privateFixture.Next(sourceIndex);
        fresh=CDungeonManager::instance().Create(357);replacementPlayer=Player(84);PlaceOnMap(replacementPlayer,State(fresh).mapIndex);
    };
    AdvanceSeconds(1);onChat={};
    Check(fresh!=entt::null&&chatRecipients.size()==1&&chatRecipients.front()!=replacementPlayer,
        "prepare callback visited later old/replacement players after owner retirement");
    Check(!mapWorld.Activities().Valid(activity)&&!mapWorld.MapRuntime().Valid(sourceMap)&&
        State(fresh).mapHandle!=sourceMap&&State(fresh).flags.empty(),"prepare callback continued into replacement owner");
}
}

void CastleLayoutGeometry()
{
    using namespace LostCastleLayout;
    Check(Fits(512, 1024), "Lost Castle layout fits map 380");
    Check(!Fits(412, 1024) && !Fits(512, 598), "Lost Castle refuses a map cut through the last tile");
    auto previousEnd = Tiles.front().start.y;
    for (const auto& tile : Tiles)
    {
        Check(tile.start.y == previousEnd, "Lost Castle tiles form a contiguous route");
        Check(tile.start.y > Totem.y, "Lost Castle tiles stay beyond the totem");
        previousEnd = tile.end.y;
    }
    const auto keyRoom = WorldCell(KeyRoomEntrance, 307200, 332800);
    const auto tileRoom = WorldCell(TileRoomEntrance, 307200, 332800);
    Check(keyRoom.x == 3368 && keyRoom.y == 3708, "key room uses world coordinates for a floor jump");
    Check(tileRoom.x == 3468 && tileRoom.y == 3703, "tile room uses world coordinates for a floor jump");
}

struct ActivityConstructionObserver {
    bool replace{},entered{};int callbacks{};ecs::activity::Handle winner;
    void Created(entt::registry& actors,entt::entity owner) {
        if(entered)return;entered=true;
        if(!replace){actors.remove<ecs::DungeonActivitySlots>(owner);return;}
        winner=ecs::ScheduleDungeonActivity(owner,0xF000,1,[&](auto,const auto&){++callbacks;return int64_t{};});
    }
};
void ActivitySlotPublicationReentry() {
    for(bool replace:{false,true}) {
        Reset();const auto dungeon=CDungeonManager::instance().Create(101);
        ActivityConstructionObserver action{replace};
        entt::scoped_connection observer{g_registry.on_construct<ecs::DungeonActivitySlots>().connect<&ActivityConstructionObserver::Created>(action)};
        int outerCallbacks{};
        const auto task=ecs::ScheduleDungeonActivity(dungeon,0xF000,1,[&](auto,const auto&){++outerCallbacks;return int64_t{};});
        if(replace)Check(task==action.winner&&task&&mapWorld.Activities().Size()==1,"slot construction overwrote callback-created task");
        else Check(!task&&mapWorld.Activities().Size()==0,"removed slot component published an orphan activity");
        ecs::UpdateMapActivities(ecs::MapActivityDeadline(1));
        Check(outerCallbacks==0&&action.callbacks==int(replace),"slot construction dispatched the rejected outer callback");
    }
}
int main() {
    try {
        WholeMapIsolationAndCallbackLifetime();
        StaleDungeonOwnerCannotRetireReplacement();
        CreateFindDestroy();
        ActivitySlotPublicationReentry();
        CastleLayoutGeometry();
        QuestEntryAdmission();
        EntryPlanPreservesRefusedSourceAndDelaysEffects();
        PaidHandoffStaysBoundToIssuedRun();
        MembershipAndDeadEvent();
        MonsterCounting();
        UniqueMobsAndFlags();
        DestroyClearsRelations();
        TeardownCallbacksPreserveReplacementRelations();
        PyramidEntryAndProgression();
        PyramidFirstPartyArrivalAndMissingInstance();
        PyramidRejoinCoordinatesAndFailedWarp();
        ControllerInstanceIsolation();
        PrototypeCountAndProtectedCleanup();
        DelayedControllerStartupAndCorpseCounters();
        RejoinFloorsAndRejectedTransfers();
        RuneAndNightmareProgression();
        DungeonChestDelivery();
        ContentActivitiesRejectRetiredOwners();
        PyramidPrepareNoticeMayRetireItsOwner();
        Reset();
        std::cout << "Dungeon lifecycle checks passed: " << checks << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
