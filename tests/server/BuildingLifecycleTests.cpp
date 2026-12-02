#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/world/building.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/BuildingCollisionService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/guild/guild.h"
#include "../../SRC/Server/GameServer/guild/guild_manager.h"
#include "../../SRC/Server/GameServer/quest/questmanager.h"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/network/desc_manager.h"
#include "../../SRC/Server/GameServer/network/desc_client.h"
#include "../../SRC/Server/GameServer/ecs/CBuildingRegistry.hpp"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/CharacterAccessors.hpp"
#include "../../SRC/Server/GameServer/ecs/services/SpatialService.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/item/TypedQuestItems.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include "../../SRC/Server/GameServer/ecs/map/TerrainRegion.hpp"
#include "../../SRC/Server/GameServer/dungeon/LostCastleTerrain.hpp"
#include <item/GuildConstruction.hpp>
#include <Core/Logging.hpp>
#include <functional>
#include <iostream>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>

// Production building.cpp, CBuildingRegistry and TerrainRegion use the actual
// ECS map/terrain runtime. Only spatial publication and guild/character services
// are controlled seams; visibility is covered by SpatialLifecycleTests.
// Packet buffers use the real Core buffer library; external gameplay calls fail
// unless explicitly modeled below.
entt::registry g_registry;
int test_server = 0;
int passes_per_sec = 25;
LPHEART thecore_heart = nullptr;
int64_t thecore_pulse() { std::abort(); }
namespace { int dbMarker{}; }
LPCLIENT_DESC db_clientdesc = reinterpret_cast<LPCLIENT_DESC>(&dbMarker);
namespace {
[[noreturn]] void Unexpected() { throw std::runtime_error("unexpected building external service"); }
int checks = 0, spawned = 0, destroyedNPCs = 0, published = 0, bonus = 0, landMasters = 0;
uint32_t nextVID = 1000;
std::set<entt::entity> placed;
std::vector<int> bonuses;
std::function<void(entt::entity)> onRemove, onPublish, onSpawn, onDestroyNPC;
std::function<void()> onBonus, onDbPacket;
struct DBPacket { uint8_t header{}; std::vector<uint8_t> bytes; };
std::vector<DBPacket> dbPackets;
struct Participant { uint32_t pid{}; CGuild* guild{}; };
std::function<void(bool)> pendingExchange;
std::vector<uint8_t> exchangeReceipt;
std::map<entt::entity,uint32_t> characterRaces;
CGuild* activeGuild = nullptr;
int collisionRemoveFailure{};

void Check(bool value, const char* reason) {
    ++checks;
    if (!value) throw std::runtime_error(reason);
}
bool ControlledCollisionRemove(ecs::map::MapHandle source, const ecs::map::TerrainRegionRect& region, uint32_t flags) {
    if (collisionRemoveFailure==1) return false;
    if (collisionRemoveFailure==2) throw std::runtime_error("collision cleanup allocation");
    return ecs::map::TerrainRegion{ecs::MapWorld::instance().MapRuntime()}.Remove(source,region,flags);
}
void BindTerrain(ecs::map::MapHandle map, uint32_t flags = 0) {
    auto& world = ecs::MapWorld::instance();
    const auto* geometry = world.MapRuntime().GeometryOf(map);
    Check(geometry != nullptr, "terrain fixture has no map geometry");
    const auto sector = world.MapRuntime().Sector(map, ecs::map::SectorPackageAt(geometry->baseX, geometry->baseY));
    Check(world.TerrainOps().Bind(sector, std::vector<uint32_t>(ecs::map::TerrainPage::Cells, flags)), "terrain fixture bind failed");
}
ecs::map::TerrainSnapshot TerrainImage() {
    auto& world = ecs::MapWorld::instance();
    return world.TerrainOps().Capture(world.MapRuntime().Sector(world.MapRuntime().Find(1), 0));
}
uint32_t Attribute(int32_t x = 1000, int32_t y = 2000) {
    return ecs::MapWorld::instance().TerrainOps().At(1, x, y);
}
bool EmptyTerrain() {
    const auto terrain = TerrainImage();
    if (!terrain.page) return true;
    for (uint32_t y = 0; y < ecs::map::TerrainPage::Side; ++y)
        for (uint32_t x = 0; x < ecs::map::TerrainPage::Side; ++x)
            if (terrain.page->Get(x, y)) return false;
    return true;
}
struct TestManager : building::CManager {
    void Prototypes() {
        m_vec_kObjectProto.assign(3, {});
        m_vec_kObjectProto[0].dwVnum = 14000;
        m_vec_kObjectProto[0].dwGroupVnum = 7;
        m_vec_kObjectProto[0].dwNPCVnum = 20045;
        m_vec_kObjectProto[0].lNPCX = 50;
        m_vec_kObjectProto[0].lNPCY = 100;
        m_vec_kObjectProto[1].dwVnum = 14061;
        m_vec_kObjectProto[2].dwVnum = 14062;
        for (auto& proto : m_vec_kObjectProto) {
            proto.lRegion[0] = proto.lRegion[1] = -100;
            proto.lRegion[2] = proto.lRegion[3] = 100;
            m_map_pkObjectProto[proto.dwVnum] = &proto;
        }
    }
};
building::TObject Data(uint32_t id = 100, uint32_t vnum = 14000) {
    building::TObject result {};
    result.dwID = id; result.dwLandID = 10; result.dwVnum = vnum;
    result.lMapIndex = 1; result.x = 1000; result.y = 2000;
    result.xRot = 10; result.yRot = 20; result.zRot = 90; result.lLife = 5000;
    return result;
}
void Reset(TestManager& manager, uint32_t guild = 0) {
    onRemove = {}; onPublish = {}; onSpawn = {}; onDestroyNPC = {}; onBonus = {}; onDbPacket = {};
    manager.Destroy();
    Check(g_registry.storage<entt::entity>().each().begin() ==
        g_registry.storage<entt::entity>().each().end(), "building fixture leaked an entity");
    placed.clear(); bonuses.clear(); dbPackets.clear(); pendingExchange = {}; exchangeReceipt.clear(); characterRaces.clear();
    BindTerrain(ecs::MapWorld::instance().MapRuntime().Find(1));
    spawned = destroyedNPCs = published = bonus = landMasters = 0;
    building::TLand land {};
    land.dwID = 10; land.dwGuildID = guild; land.lMapIndex = 1;
    land.width = land.height = 6000;
    Check(manager.LoadLand(&land), "land setup failed");
}
struct ConstructCallback {
    std::function<void(entt::registry&, entt::entity)> action;
    void Run(entt::registry& registry, entt::entity entity) { action(registry, entity); }
};
}

std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("building-test"); return logger;
}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger() { return logging::GetLogger(); }
ecs::MapWorld::MapWorld() = default;
ecs::MapWorld::~MapWorld() = default;
bool map_allow_find(int32_t map) { return map == 1; }
CGuildManager::CGuildManager() = default;
CGuildManager::~CGuildManager() = default;
CGuild* CGuildManager::FindGuild(uint32_t id) { return id == 42 ? activeGuild : nullptr; }
void CGuild::Load(uint32_t id) { m_data = {}; m_data.guild_id = id; m_data.master_pid = 77; }
CGuild::~CGuild() = default;
void CGuild::SetMemberCountBonus(int value) { bonus = value; bonuses.push_back(value); if(onBonus){auto callback=onBonus;callback();} }
void CGuild::BroadcastMemberCountBonus() {}
CHARACTER_MANAGER::CHARACTER_MANAGER() = default;
CHARACTER_MANAGER::~CHARACTER_MANAGER() = default;
uint32_t CHARACTER_MANAGER::AllocVID() { return nextVID++; }
entt::entity CHARACTER_MANAGER::SpawnMobEntity(uint32_t vnum, int32_t map, int32_t x,
    int32_t y, int32_t z, bool, int rotation, bool) {
    if(vnum==20045) {
        Check(map == 1 && x == 1100 && y == 1950 && z == 0 && rotation == 90,
            "NPC spawn did not use authoritative building position/rotation/prototype");
        ++spawned;
    }else if(vnum==20040){Check(map==1&&x==3000&&y==3000&&z==0,"land master did not use copied land bounds");++landMasters;}
    else Unexpected();
    const auto npc = g_registry.create();
    g_registry.emplace<ecs::TagCharacter>(npc);
    g_registry.emplace<ecs::MapIndex>(npc,map);
    g_registry.emplace<ecs::Position>(npc,x,y,z);
    characterRaces[npc]=vnum;
    if (onSpawn) { auto callback = onSpawn; callback(npc); }
    return npc;
}
void CHARACTER_MANAGER::DestroyCharacter(entt::entity entity) {
    Check(ecs::IsCharacter(entity), "destroyed stale or non-character building NPC");
    ++destroyedNPCs;
    if(onDestroyNPC){auto callback=onDestroyNPC;callback(entity);}
    if(g_registry.valid(entity))g_registry.destroy(entity);
    characterRaces.erase(entity);
}
void ecs::SocialSystem::SetGuild(entt::entity npc, CGuild* guild) {
    Check(ecs::IsCharacter(npc) && guild == activeGuild, "invalid building NPC guild assignment");
    g_registry.emplace_or_replace<Participant>(npc,0u,guild);
}
quest::PC* quest::CQuestManager::GetPC(unsigned int) { throw std::runtime_error("unexpected quest service"); }
void quest::PC::SetFlag(const std::string&, int64_t, bool) { throw std::runtime_error("unexpected quest flag"); }
void intrusive_ptr_add_ref(EVENT*) { throw std::runtime_error("unexpected building event"); }
void intrusive_ptr_release(EVENT*) { throw std::runtime_error("unexpected building event"); }
uint32_t ecs::PlayerRuntime::GetPlayerID(entt::entity actor) { const auto* state=g_registry.valid(actor)?g_registry.try_get<Participant>(actor):nullptr;return state?state->pid:0; }
CGuild* ecs::SocialSystem::GetGuild(entt::entity actor) { const auto* state=g_registry.valid(actor)?g_registry.try_get<Participant>(actor):nullptr;return state?state->guild:nullptr; }
std::expected<void, auriga::item::ItemMissionError> RequestTypedGuildExchange(entt::entity,
    std::vector<auriga::item::MissionItemAmount> costs, uint64_t price, uint16_t outcome, std::vector<uint8_t> receipt,
    std::function<void(bool)> done, std::optional<auriga::item::ItemInstanceId>, bool) {
    Check(price==25'000'000&&outcome==auriga::item::GuildConstructionOutcome&&costs.size()==3,"altar exchange lost atomic typed costs/outcome");
    const uint64_t amounts[]{10,10,15};
    for(size_t index=0;index<costs.size();++index)
        Check(costs[index].key==auriga::item::GuildConstructionMaterials[index]&&costs[index].count==amounts[index]&&costs[index].level==0,
            "altar exchange used the wrong typed material or amount");
    pendingExchange=std::move(done);exchangeReceipt=std::move(receipt);return {};
}
int32_t ecs::PlayerRuntime::GetMapIndex(entt::entity actor) { const auto* state=g_registry.valid(actor)?g_registry.try_get<ecs::MapIndex>(actor):nullptr;return state?state->value:0; }
uint8_t ecs::PlayerRuntime::GetCharType(entt::entity actor) { return g_registry.valid(actor)&&g_registry.all_of<ecs::TagPC>(actor)?CHAR_TYPE_PC:CHAR_TYPE_NPC; }
int32_t ecs::PlayerRuntime::GetX(entt::entity actor) { const auto* state=g_registry.valid(actor)?g_registry.try_get<ecs::Position>(actor):nullptr;return state?state->x:0; }
int32_t ecs::PlayerRuntime::GetY(entt::entity actor) { const auto* state=g_registry.valid(actor)?g_registry.try_get<ecs::Position>(actor):nullptr;return state?state->y:0; }
void ecs::SocialSystem::SendGuildName(entt::entity, CGuild*) { Unexpected(); }

bool CHARACTER_MANAGER::GetCharactersByRaceNum(uint32_t race, std::vector<entt::entity>& out) {
    for(auto [entity,value]:characterRaces)if(value==race&&g_registry.valid(entity))out.push_back(entity);
    return !out.empty();
}
void DESC::BufferedPacket(const void*, int) { Unexpected(); }
void DESC::Packet(const void*, int) { Unexpected(); }
const DESC_MANAGER::DESC_SET& DESC_MANAGER::GetClientSet() { Unexpected(); }
void CLIENT_DESC::DBPacket(uint8_t header, uint32_t, const void* data, uint32_t size) {
    const auto* bytes=static_cast<const uint8_t*>(data);dbPackets.push_back({header,{bytes,bytes+size}});
    if(onDbPacket){auto callback=onDbPacket;callback();}
}

namespace ecs::SpatialService {
bool InsertEntity(entt::registry& reg, entt::entity e, uint32_t map, int32_t x, int32_t y, int32_t z) {
    if (!reg.valid(e) || reg.all_of<ecs::SpatialRetiring>(e) || placed.contains(e) || map != 1)
        return false;
    reg.get<ecs::Position>(e) = {x, y, z};
    reg.get<ecs::MapIndex>(e).value = int32_t(map);
    placed.insert(e); return true;
}
void RemoveEntity(entt::registry&, entt::entity e) {
    if (!placed.erase(e)) return;
    if (onRemove) { auto callback = onRemove; callback(e); }
}
void UpdateSectree(entt::registry&, entt::entity e) {
    ++published;
    Check(g_registry.get<ecs::BuildingState>(e).attributesApplied, "published before collision attributes installed");
    if (onPublish) { auto callback = onPublish; callback(e); }
}
ecs::map::SectorHandle Owner(const entt::registry&, entt::entity e) { return placed.contains(e) ? ecs::map::SectorHandle{entt::entity{1}, 1} : ecs::map::SectorHandle{}; }
}

namespace {
void NativeLifecycle(TestManager& manager) {
    Reset(manager);
    auto data = Data();
    Check(manager.LoadObject(&data, true), "boot load failed");
    const auto object = ecs::CBuildingRegistry::FindByID(data.dwID);
    const auto vid = building::ObjectSystem::GetVID(object);
    const auto land = manager.FindLand(10);
    Check(object != entt::null && building::ObjectSystem::IsValid(object), "boot entity missing");
    Check(!placed.contains(object) && EmptyTerrain(), "boot object prematurely published");
    Check(g_registry.get<ecs::BuildingState>(object).life == 5000, "persisted life missing");
    Check(building::LandSystem::FindObjectByVID(land,vid) == object && building::LandSystem::FindObjectByGroup(land,7) == object &&
        building::LandSystem::FindObjectByVnum(land,14000) == object, "native land lookups disagree");
    Check(manager.FindObjectByVID(vid) == object, "manager VID index missing");
    Check(!manager.LoadObject(&data, true), "duplicate DB load accepted");
    Check(building::ObjectSystem::Create(data, vid + 20) == entt::null, "duplicate ID accepted");
    auto another = Data(101);
    Check(building::ObjectSystem::Create(another, vid) == entt::null, "duplicate VID accepted");
    Check(building::ObjectSystem::Show(object, 1, 1000, 2000), "native show failed");
    Check(Attribute() == ATTR_OBJECT, "collision setup missing");
    Check(!building::ObjectSystem::Show(object, 99, 100, 100), "invalid map accepted");
    Check(placed.contains(object) && Attribute() == ATTR_OBJECT, "invalid map destroyed old placement");
    Check(building::ObjectSystem::Show(object, 1, 1100, 2200), "repeat show failed");
    Check(Attribute() == 0 && Attribute(1100,2200) == ATTR_OBJECT, "old collision not cleared on move");
    manager.DeleteObject(data.dwID);
    Check(!g_registry.valid(object) && !placed.contains(object), "entity survived delete");
    Check(manager.FindObjectByVID(vid) == entt::null && building::LandSystem::FindObject(land,data.dwID) == entt::null &&
        building::LandSystem::FindObjectByVID(land,vid) == entt::null, "delete left land/manager VID lookup dangling");
    Check(ecs::CBuildingRegistry::FindByID(data.dwID) == entt::null &&
        ecs::CBuildingRegistry::FindByVID(vid) == entt::null, "delete left registry lookup dangling");
    Check(EmptyTerrain(), "collision teardown missing");
    building::ObjectSystem::Destroy(object);
    Check(EmptyTerrain(), "repeated destroy changed world attributes");
}

void ConstructionRollback(TestManager& manager) {
    Reset(manager);
    auto data = Data();
    entt::entity attempted = entt::null, replacement = entt::null;
    ConstructCallback callback;
    callback.action = [&](entt::registry& reg, entt::entity e) {
        attempted = e; reg.remove<ecs::BuildingState>(e);
    };
    auto connection = g_registry.on_construct<ecs::VIDComponent>().connect<&ConstructCallback::Run>(callback);
    Check(building::ObjectSystem::Create(data, 3000) == entt::null, "missing earlier component accepted");
    Check(!g_registry.valid(attempted), "missing-component rollback leaked entity");
    callback.action = [&](entt::registry& reg, entt::entity e) {
        attempted = e; reg.destroy(e); replacement = reg.create();
    };
    Check(building::ObjectSystem::Create(data, 3000) == entt::null, "destroyed construction accepted");
    Check(g_registry.valid(replacement) && replacement != attempted, "rollback destroyed recycled generation");
    g_registry.destroy(replacement);
    callback.action = [&](entt::registry&, entt::entity e) {
        attempted = e; throw std::runtime_error("construction callback");
    };
    bool threw = false;
    try { building::ObjectSystem::Create(data, 3000); }
    catch (const std::runtime_error&) { threw = true; }
    Check(threw && !g_registry.valid(attempted), "throwing construction did not roll back");
    connection.release();
    const auto retiring = building::ObjectSystem::Create(data, 3000);
    callback.action = [&](entt::registry& reg, entt::entity e) {
        Check(e == retiring, "unexpected retiring signal");
        reg.destroy(e); replacement = reg.create();
    };
    connection = g_registry.on_construct<ecs::SpatialRetiring>().connect<&ConstructCallback::Run>(callback);
    building::ObjectSystem::Destroy(retiring);
    Check(!g_registry.valid(retiring) && g_registry.valid(replacement), "retiring callback touched recycled generation");
    Check(ecs::CBuildingRegistry::FindByID(100) == entt::null, "retiring callback kept old building registered");
    connection.release();
    g_registry.destroy(replacement);
    auto unknown = Data(101, 99999);
    const auto object = building::ObjectSystem::Create(unknown, 3001);
    Check(object != entt::null && !building::ObjectSystem::Show(object, 1, 1000, 2000), "unknown prototype shown");
    building::ObjectSystem::Destroy(object);
    Check(EmptyTerrain(), "unshown building removed someone else's collision attributes");
}

void GenerationSafeTeardown(TestManager& manager) {
    Reset(manager, 42);
    auto data = Data(100, 14061);
    Check(manager.LoadObject(&data), "bonus building load failed");
    const auto old = ecs::CBuildingRegistry::FindByID(100);
    const auto oldVID = building::ObjectSystem::GetVID(old);
    Check(bonus == 6, "building bonus missing");
    entt::entity replacement = entt::null;
    onRemove = [&](entt::entity e) {
        if (e != old) return;
        Check(!building::ObjectSystem::IsValid(e) && bonus == 0, "teardown published before retiring/effect removal");
        Check(manager.FindObjectByVID(oldVID) == entt::null &&
            building::LandSystem::FindObjectByVID(manager.FindLand(10),oldVID) == entt::null, "callback observed old VID index");
        Check(manager.LoadObject(&data), "callback replacement could not reuse database ID");
        replacement = ecs::CBuildingRegistry::FindByID(100);
    };
    building::ObjectSystem::Destroy(old);
    Check(replacement != entt::null && g_registry.valid(replacement) && replacement != old,
        "old teardown destroyed replacement");
    Check(bonus == 6 && placed.contains(replacement), "old teardown reset replacement bonus/placement");
    Check(ecs::CBuildingRegistry::FindByID(100) == replacement, "old teardown unregistered replacement");
    onRemove = [](entt::entity) { throw std::runtime_error("DEL callback"); };
    bool threw = false;
    try { building::ObjectSystem::Destroy(replacement); }
    catch (const std::runtime_error&) { threw = true; }
    Check(threw && !g_registry.valid(replacement), "throwing DEL callback leaked retiring building");
    Check(bonus == 0 && building::LandSystem::FindObject(manager.FindLand(10),100) == entt::null,
        "throwing DEL callback left bonus/index");
    onRemove = {};
    Check(manager.LoadObject(&data), "land teardown setup failed");
    onRemove = [&](entt::entity) {
        Check(!manager.LoadObject(&data), "tearing-down land accepted a new building");
    };
    building::LandSystem::Destroy(manager.FindLand(10));
    Check(ecs::CBuildingRegistry::FindByID(100) == entt::null && bonus == 0,
        "land teardown retained building or bonus");
    onRemove = {};
}

void LandBatchTeardown(TestManager& manager) {
    Reset(manager);
    auto firstData = Data(100), secondData = Data(101);
    Check(manager.LoadObject(&firstData) && manager.LoadObject(&secondData), "land batch setup failed");
    const auto first = ecs::CBuildingRegistry::FindByID(100);
    const auto second = ecs::CBuildingRegistry::FindByID(101);
    int removals = 0;
    onRemove = [&](entt::entity) {
        if (++removals == 1) throw std::runtime_error("first land DEL callback");
    };
    bool threw = false;
    try { building::LandSystem::Destroy(manager.FindLand(10)); }
    catch (const std::runtime_error&) { threw = true; }
    Check(threw && removals == 2, "first failed building aborted land batch retirement");
    Check(!g_registry.valid(first) && !g_registry.valid(second) && placed.empty(), "land batch leaked a live generation");
    Check(ecs::CBuildingRegistry::FindByID(100) == entt::null &&
        ecs::CBuildingRegistry::FindByID(101) == entt::null, "land batch left registry lookups");
    onRemove = {};
}

void NPCOwnership(TestManager& manager) {
    Reset(manager, 42);
    auto data = Data();
    Check(manager.LoadObject(&data), "NPC building load failed");
    const auto object = ecs::CBuildingRegistry::FindByID(100);
    const auto npc = building::ObjectSystem::GetNPCEntity(object);
    Check(ecs::IsCharacter(npc) && spawned == 1, "native building NPC absent");
    Check(building::LandSystem::FindObjectByNPC(manager.FindLand(10),npc) == object, "NPC lookup not entity based");
    building::ObjectSystem::RegenNPC(object);
    Check(spawned == 1, "repeated regeneration duplicated live NPC");
    building::ObjectSystem::Destroy(object);
    Check(!g_registry.valid(npc) && destroyedNPCs == 1, "NPC outlived its building");
    Check(manager.LoadObject(&data, true), "second NPC building load failed");
    const auto duringSpawn = ecs::CBuildingRegistry::FindByID(100);
    onSpawn = [&](entt::entity) { building::ObjectSystem::Destroy(duringSpawn); };
    building::ObjectSystem::RegenNPC(duringSpawn);
    Check(!g_registry.valid(duringSpawn) && destroyedNPCs == 2, "spawn callback leaked NPC after owner destruction");
    onSpawn = {};
}

building::TLand LandRow(uint32_t id=10,uint32_t guild=0,int32_t map=1) {
    building::TLand row{};row.dwID=id;row.dwGuildID=guild;row.lMapIndex=map;row.width=row.height=6000;return row;
}
entt::entity Character(uint32_t race,int32_t x=1000,int32_t y=2000,uint32_t pid=0,CGuild* guild=nullptr) {
    const auto actor=g_registry.create();g_registry.emplace<ecs::TagCharacter>(actor);
    g_registry.emplace<ecs::Position>(actor,x,y,0);g_registry.emplace<ecs::MapIndex>(actor,1);
    g_registry.emplace<Participant>(actor,pid,guild);if(pid)g_registry.emplace<ecs::TagPC>(actor);
    characterRaces[actor]=race;return actor;
}
void DeleteFixtureCharacter(entt::entity actor) {
    if(g_registry.valid(actor))g_registry.destroy(actor);characterRaces.erase(actor);
}
void LandCopiesAndOwnerRequests(TestManager& manager) {
    using namespace building;
    Reset(manager);const auto land=manager.FindLand(10);
    auto copy=LandSystem::GetData(land);
    Check(land!=entt::null&&copy&&copy->dwID==10&&copy->dwGuildID==0,"land metadata did not publish to ECS");
    copy->x=500;copy->dwGuildID=999;
    Check(LandSystem::GetData(land)->x==0&&LandSystem::GetOwner(land)==0,"land read mutated authoritative ECS state");
    LandSystem::SetOwner(land,42);
    Check(LandSystem::GetOwner(land)==42&&dbPackets.size()==1&&dbPackets.back().header==HEADER_GD_UPDATE_LAND,"owner transition did not publish one DB request");
    uint32_t values[2]{};Check(dbPackets.back().bytes.size()==sizeof(values),"owner request wire size changed");
    std::memcpy(values,dbPackets.back().bytes.data(),sizeof(values));
    Check(values[0]==10&&values[1]==42,"owner request lost persistent IDs");
    LandSystem::SetOwner(land,42);Check(dbPackets.size()==1,"idempotent owner update emitted another request");
    auto updated=*LandSystem::GetData(land);updated.dwPrice=123456;updated.width=5500;
    LandSystem::PutData(land,&updated);
    Check(LandSystem::GetData(land)->dwPrice==123456&&LandSystem::GetData(land)->width==5500&&copy->x==500,
        "DB metadata update lost state or modified an earlier copy");
    Check(dbPackets.size()==1,"applying authoritative DB metadata issued another write");
}
void ObjectInputSurvivesConstructionCallbacks(TestManager& manager) {
    using namespace building;
    for(bool throughManager:{false,true}) {
        Reset(manager,42);auto input=std::make_unique<TObject>(Data());entt::entity object=entt::null;int callbacks{};
        ConstructCallback action;action.action=[&](entt::registry&,entt::entity){++callbacks;input.reset();};
        entt::scoped_connection observer{g_registry.on_construct<ecs::VIDComponent>().connect<&ConstructCallback::Run>(action)};
        if(throughManager) {
            Check(manager.LoadObject(input.get(),true),"manager lost the copied DB object across a construction callback");
            object=ecs::CBuildingRegistry::FindByID(100);
        }else object=ObjectSystem::Create(*input,3000);
        Check(callbacks==1&&!input&&ObjectSystem::IsValid(object)&&ObjectSystem::GetID(object)==100&&
            ObjectSystem::GetVnum(object)==14000&&ObjectSystem::GetLand(object)==manager.FindLand(10)&&
            g_registry.get<ecs::Position>(object).x==1000&&g_registry.get<ecs::Position>(object).y==2000,
            "construction retained an external DB row address instead of its original object values");
        observer.release();ObjectSystem::Destroy(object);
    }
}
void LandSnapshotRevisions(TestManager& manager) {
    using namespace building;
    Reset(manager,42);const auto land=manager.FindLand(10);const auto before=LandSystem::Capture(land);
    Check(before&&before->entity==land&&before->id==10&&before->owner==42&&before->map==ecs::MapWorld::instance().MapRuntime().Find(1),
        "land snapshot did not capture full authoritative identity");
    Check(LandSystem::Current(*before),"new land snapshot was stale");
    auto data=Data();Check(manager.LoadObject(&data,true),"snapshot revision object setup failed");
    Check(LandSystem::Current(*before)&&LandSystem::ObjectRevision(land)==std::pair<uint32_t,uint32_t>{1,100},
        "object membership changed metadata identity or lost its own revision");
    auto updated=*LandSystem::GetData(land);updated.dwPrice=123456;LandSystem::PutData(land,&updated);
    Check(!LandSystem::Current(*before)&&LandSystem::Current(*before,false),"metadata update did not invalidate revision while preserving owner identity");
    const auto populated=LandSystem::Capture(land);Check(populated&&populated->revision!=before->revision,"land metadata update did not advance revision");
    LandSystem::SetOwner(land,7);
    Check(!LandSystem::Current(*populated)&&!LandSystem::Current(*populated,false),"old owner snapshot survived ownership transfer");
    const auto transferred=LandSystem::Capture(land);LandSystem::Destroy(land);
    auto row=LandRow(10,7);Check(manager.LoadLand(&row),"snapshot replacement setup failed");
    Check(transferred&&!LandSystem::Current(*transferred,false)&&manager.FindLand(10)!=land,"same-ID replacement accepted old snapshot");
}
void LandConstructionPublication(TestManager& manager) {
    using namespace building;
    for(int mode=0;mode<4;++mode) {
        Reset(manager);LandSystem::Destroy(manager.FindLand(10));
        ConstructCallback action;bool entered{};entt::entity candidate=entt::null,winner=entt::null;
        action.action=[&](entt::registry& actors,entt::entity entity){
            if(entered)return;entered=true;candidate=entity;
            if(mode==0)actors.remove<ecs::LandState>(entity);
            else if(mode==1)throw std::runtime_error("land construction observer");
            else if(mode==3)actors.get<ecs::LandState>(entity).data.dwID=11;
            else{actors.destroy(entity);auto replacement=LandRow(10,42);Check(manager.LoadLand(&replacement),"land constructor callback failed to publish successor");winner=manager.FindLand(10);}
        };
        entt::scoped_connection observer{g_registry.on_construct<ecs::LandState>().connect<&ConstructCallback::Run>(action)};
        auto row=LandRow();bool threw{};bool loaded{};
        try{loaded=manager.LoadLand(&row);}catch(const std::runtime_error&){threw=true;}
        Check(candidate!=entt::null&&!g_registry.valid(candidate),"rejected land constructor candidate leaked its generation");
        if(mode==0)Check(!loaded&&!threw&&manager.FindLand(10)==entt::null&&g_registry.storage<entt::entity>().free_list()==0,
            "removed land component left an empty owner or published index");
        else if(mode==1)Check(threw&&manager.FindLand(10)==entt::null&&g_registry.storage<entt::entity>().free_list()==0,
            "throwing land constructor retained ECS state/index");
        else if(mode==3)Check(!loaded&&!threw&&manager.FindLand(10)==entt::null&&manager.FindLand(11)==entt::null&&g_registry.storage<entt::entity>().free_list()==0,
            "land constructor ID mutation left an unpublished ECS owner generation");
        else {
            size_t count{};for(auto entity:g_registry.view<ecs::LandState>()){(void)entity;++count;}
            Check(winner!=entt::null&&winner!=candidate&&manager.FindLand(10)==winner&&LandSystem::GetOwner(winner)==42&&count==1,
                "outer land publication overwrote callback-created successor");
        }
    }
}
void LandGenerationReplacement(TestManager& manager) {
    using namespace building;
    Reset(manager,42);auto data=Data(100,14061),secondData=Data(101,14062);
    Check(manager.LoadObject(&data)&&manager.LoadObject(&secondData),"land-generation bonus setup failed");
    const auto old=manager.FindLand(10),oldObject=ecs::CBuildingRegistry::FindByID(100),oldSecond=ecs::CBuildingRegistry::FindByID(101);
    entt::entity replacement=entt::null,replacementObject=entt::null;
    onBonus=[&]{
        if(bonus!=0||replacement!=entt::null)return;
        Check(manager.FindLand(10)==entt::null,"closing land remained publicly reachable");
        auto row=LandRow(10,42);Check(manager.LoadLand(&row),"teardown callback could not reuse land DB ID");
        replacement=manager.FindLand(10);Check(manager.LoadObject(&data),"replacement land could not reuse detached building ID");
        replacementObject=ecs::CBuildingRegistry::FindByID(100);
    };
    LandSystem::Destroy(old);onBonus={};
    Check(!g_registry.valid(old)&&!g_registry.valid(oldObject)&&!g_registry.valid(oldSecond)&&replacement!=entt::null&&replacement!=old,
        "land destruction retained old owner or destroyed its replacement");
    Check(manager.FindLand(10)==replacement&&ObjectSystem::GetLand(replacementObject)==replacement&&bonus==6,
        "second old altar cleanup removed the callback-created replacement relation/bonus");
    LandSystem::Destroy(old);
    Check(manager.FindLand(10)==replacement&&ObjectSystem::IsValid(replacementObject)&&bonus==6,"stale land handle acted on reused DB ID");
}
void RawLandDestruction(TestManager& manager) {
    using namespace building;
    Reset(manager,42);auto data=Data(100,14061);Check(manager.LoadObject(&data),"raw land cleanup setup failed");
    const auto land=manager.FindLand(10),object=ecs::CBuildingRegistry::FindByID(100);
    g_registry.destroy(land);
    Check(!g_registry.valid(object)&&manager.FindLand(10)==entt::null&&ecs::CBuildingRegistry::FindByID(100)==entt::null&&bonus==0,
        "direct ECS land destruction left an indexed building/effect");
    auto row=LandRow(10,42);Check(manager.LoadLand(&row),"raw destruction prevented land ID reuse");
    const auto fresh=manager.FindLand(10);Check(fresh!=land&&manager.LoadObject(&data),"raw destruction revived old land generation");
    LandSystem::Destroy(land);Check(manager.FindLand(10)==fresh&&ObjectSystem::GetLand(ecs::CBuildingRegistry::FindByID(100))==fresh,
        "old raw-destroyed handle detached the successor's building");
}
void LandMapGenerations(TestManager& manager) {
    using namespace building;
    Reset(manager);auto& maps=ecs::MapWorld::instance().MapRuntime();
    Check(maps.Metadata().Define({99,"unhosted_guild_land_fixture",{12800,0,6400,6400,50}}),"remote map metadata rejected");
    auto row=LandRow(11,42,99);Check(manager.LoadLand(&row),"unhosted land DB metadata rejected");
    const auto remote=manager.FindLand(11);Check(remote!=entt::null&&LandSystem::GetData(remote)->lMapIndex==99,
        "unhosted land lost its persistent metadata");
    auto remoteData=Data(200,14062);remoteData.dwLandID=11;remoteData.lMapIndex=99;remoteData.x=13800;
    Check(manager.LoadObject(&remoteData),"unhosted core rejected a persisted guild-capacity building");
    const auto remoteObject=ecs::CBuildingRegistry::FindByID(200);
    Check(bonus==12&&ObjectSystem::GetLand(remoteObject)==remote&&placed.empty()&&EmptyTerrain()&&spawned==0,
        "unhosted building lost its cross-core guild capacity or published world effects");
    Check(!LandSystem::PrepareCreateObject(remote,14000,99,1000,2000,0,0,0,false),"unhosted land admitted a world mutation");
    ecs::map::SectorBinding binding{ecs::map::SectorPackageAt(12800,0),nullptr};
    const auto first=maps.Publish(99,99,{12800,0,6400,6400,50},std::span(&binding,1));
    Check(bool(first)&&LandSystem::PrepareCreateObject(remote,14000,99,1000,2000,0,0,0,false).has_value(),"late-hosted land did not bind its first live map generation");
    Check(maps.BeginDrain(first),"land fixture drain failed");
    const auto priorBonuses=bonuses.size();ObjectSystem::ApplySpecialEffect(remoteObject);
    Check(bonuses.size()==priorBonuses,"draining hosted map reverted to the metadata-only cross-core effect path");
    Check(!LandSystem::PrepareCreateObject(remote,14000,99,1000,2000,0,0,0,false),"draining land admitted construction");
    Check(maps.Retire(first),"land fixture retirement failed");
    const auto fresh=maps.Publish(99,99,{12800,0,6400,6400,50},std::span(&binding,1));
    Check(fresh!=first&&!LandSystem::PrepareCreateObject(remote,14000,99,1000,2000,0,0,0,false),
        "old land binding silently adopted a same-index successor map");
    LandSystem::Destroy(remote);Check(!g_registry.valid(remoteObject)&&bonus==0,"retired remote land retained its building/capacity effect");
    Check(manager.LoadLand(&row),"replacement map could not accept newly loaded land metadata");
    const auto replacement=manager.FindLand(11);
    Check(replacement!=remote&&LandSystem::PrepareCreateObject(replacement,14000,99,1000,2000,0,0,0,false).has_value(),
        "fresh land owner failed to bind the replacement map");
    LandSystem::Destroy(replacement);Check(maps.BeginDrain(fresh)&&maps.Retire(fresh),"replacement land fixture cleanup failed");
}
void StaleBuildingMapCannotClearSuccessorTerrain(TestManager& manager) {
    using namespace building;
    Reset(manager);auto data=Data();Check(manager.LoadObject(&data),"stale building map setup failed");
    const auto object=ecs::CBuildingRegistry::FindByID(100);auto& maps=ecs::MapWorld::instance().MapRuntime();
    const auto old=maps.Find(1);
    Check(maps.BeginDrain(old)&&maps.Retire(old),"stale building map retirement failed");
    ecs::map::SectorBinding binding{0,nullptr};const auto fresh=maps.Publish(1,1,{0,0,6400,6400,50},std::span(&binding,1));
    Check(fresh!=old,"stale terrain test did not recycle map identity");
    BindTerrain(fresh, ATTR_OBJECT);
    const auto image=TerrainImage();
    ObjectSystem::Destroy(object);
    Check(!g_registry.valid(object)&&!placed.contains(object)&&TerrainImage().revision==image.revision&&Attribute()==ATTR_OBJECT,
        "old building removed replacement map collision state");
}
void CollisionFailureNeverPublishes(TestManager& manager) {
    using namespace building;
    for (const float rotation : {0.0f, 90.0f, 45.0f}) {
        Reset(manager);
        auto data=Data();data.zRot=rotation;
        Check(manager.LoadObject(&data,true),"collision-failure building construction failed");
        const auto object=ecs::CBuildingRegistry::FindByID(data.dwID);
        const auto before=TerrainImage();
        Check(!ObjectSystem::Show(object,1,6350,1000),"partly out-of-map footprint was published");
        const auto after=TerrainImage();
        Check(!placed.contains(object)&&!g_registry.get<ecs::BuildingState>(object).attributesApplied&&published==0&&spawned==0,
            "failed collision publication left a placed/visible/NPC building");
        Check(EmptyTerrain()&&after.page==before.page&&after.revision==before.revision,
            "failed collision publication changed a prefix of its terrain footprint");
    }
    Reset(manager);
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    const auto old=maps.Find(1);
    Check(maps.BeginDrain(old)&&maps.Retire(old),"missing-page map replacement failed");
    const ecs::map::SectorBinding sectors[]{{0,nullptr},{1,nullptr}};
    const auto source=maps.Publish(1,1,{0,0,12800,6400,50},sectors);
    Reset(manager); // Binds only the first sector. The second sector has no terrain.
    auto data=Data();data.zRot=0;
    Check(manager.LoadObject(&data,true),"missing-page building construction failed");
    const auto object=ecs::CBuildingRegistry::FindByID(data.dwID);
    const auto before=TerrainImage();
    Check(!ObjectSystem::Show(object,1,6350,1000)&&!placed.contains(object)&&published==0,
        "building published despite an unbound second terrain page");
    Check(TerrainImage().page==before.page&&TerrainImage().revision==before.revision&&EmptyTerrain(),
        "unbound terrain rejection mutated the preceding page");
    manager.Destroy();
    Check(maps.BeginDrain(source)&&maps.Retire(source),"missing-page map cleanup failed");
    const ecs::map::SectorBinding binding{0,nullptr};
    Check(bool(maps.Publish(1,1,{0,0,6400,6400,50},std::span(&binding,1))),"normal building map restoration failed");
}
void CollisionWritesPreserveSnapshotsAndBaseFlags(TestManager& manager) {
    using namespace building;
    Reset(manager);
    auto& world=ecs::MapWorld::instance();auto& maps=world.MapRuntime();
    const auto source=maps.Find(1);BindTerrain(source,ATTR_BLOCK);
    ecs::map::Bootstrap bootstrap{maps};const auto clone=bootstrap.Clone(source,1);
    Check(bool(clone),"collision COW clone failed");
    const auto cloneSector=maps.Sector(clone.map,0),sourceSector=maps.Sector(source,0);
    const auto before=world.TerrainOps().Capture(sourceSector);
    Check(before.page==world.TerrainOps().Capture(cloneSector).page,"fixture did not initially share terrain");
    auto data=Data();Check(manager.LoadObject(&data,true),"collision COW building construction failed");
    const auto object=ecs::CBuildingRegistry::FindByID(data.dwID);
    Check(ObjectSystem::Show(object,1,1000,2000),"collision COW publication failed");
    Check(Attribute()==(ATTR_BLOCK|ATTR_OBJECT)&&before.Get(1000,2000)==ATTR_BLOCK&&
        world.TerrainOps().Get(cloneSector,1000,2000)==ATTR_BLOCK,
        "building collision changed an immutable snapshot/clone or lost base flags");
    manager.DeleteObject(data.dwID);
    Check(Attribute()==ATTR_BLOCK&&before.Get(1000,2000)==ATTR_BLOCK&&world.TerrainOps().Get(cloneSector,1000,2000)==ATTR_BLOCK,
        "building teardown cleared base flags or wrote through shared terrain");
    Check(maps.BeginDrain(clone.map)&&bootstrap.Retire(clone.map,true),"collision COW clone cleanup failed");
}
void CastleBarrierUsesCapturedMapAndAtomicTerrain() {
    using namespace ecs::map;
    Runtime maps;Terrain terrain{maps};Bootstrap bootstrap{maps};
    const auto tile=LostCastleLayout::Tiles.front();
    const Geometry geometry{12800,6400,51200,102400,50};
    const int32_t x=geometry.baseX+tile.start.x*100,y=geometry.baseY+tile.start.y*100;
    const uint32_t firstPackage=SectorPackageAt(x,y),secondPackage=SectorPackageAt(geometry.baseX+tile.end.x*100-50,y);
    Check(firstPackage!=secondPackage,"castle barrier fixture did not cross a page");
    const SectorBinding bindings[]{{firstPackage,nullptr},{secondPackage,nullptr}};
    const auto source=maps.Publish(380,380,geometry,bindings);
    const auto first=maps.Sector(source,firstPackage),second=maps.Sector(source,secondPackage);
    Check(terrain.Bind(first,std::vector<uint32_t>(TerrainPage::Cells,ATTR_WATER)),"castle first page setup failed");
    const auto before=terrain.Capture(first);
    Check(!LostCastleTerrain::ApplyBlockRect(maps,source,tile,true)&&terrain.Capture(first).page==before.page&&
        terrain.Capture(first).revision==before.revision,"castle missing-page barrier changed a valid terrain prefix");
    Check(terrain.Bind(second,std::vector<uint32_t>(TerrainPage::Cells,ATTR_WATER)),"castle second page setup failed");
    const auto clone=bootstrap.Clone(source,1);Check(bool(clone),"castle barrier COW clone failed");
    const auto cloneFirst=maps.Sector(clone.map,firstPackage);
    Check(terrain.Capture(cloneFirst).page==before.page,"castle barrier clone lost original sharing");
    Check(LostCastleTerrain::ApplyBlockRect(maps,clone.map,tile,true)&&terrain.Get(cloneFirst,x,y)==(ATTR_WATER|ATTR_BLOCK),
        "actual castle tile conversion did not block the captured private map");
    Check(terrain.Get(first,x,y)==ATTR_WATER&&before.Get(x,y)==ATTR_WATER,
        "castle barrier changed source terrain or an immutable worker snapshot");
    Check(LostCastleTerrain::ApplyBlockRect(maps,clone.map,tile,false)&&terrain.Get(cloneFirst,x,y)==ATTR_WATER,
        "castle barrier removal cleared unrelated base flags");
    const auto old=clone.map;
    Check(maps.BeginDrain(old)&&bootstrap.Retire(old,true),"castle barrier clone retirement failed");
    const auto successor=bootstrap.Clone(source,1);
    Check(successor.index==clone.index&&successor.map!=old&&LostCastleTerrain::ApplyBlockRect(maps,successor.map,tile,true),
        "castle barrier replacement fixture failed");
    Check(!LostCastleTerrain::ApplyBlockRect(maps,old,tile,false)&&
        terrain.Get(maps.Sector(successor.map,firstPackage),x,y)==(ATTR_WATER|ATTR_BLOCK),
        "old castle continuation opened a same-index successor barrier");
    const LostCastleLayout::Tile overflow{{INT32_MAX,0},{INT32_MAX,1}};
    Check(!LostCastleTerrain::ApplyBlockRect(maps,successor.map,overflow,true),"castle tile conversion overflow was accepted");
    Check(maps.BeginDrain(successor.map)&&!LostCastleTerrain::ApplyBlockRect(maps,successor.map,tile,false),
        "draining castle accepted an old barrier continuation");
    Check(bootstrap.Retire(successor.map,true)&&maps.BeginDrain(source)&&maps.Retire(source),"castle barrier fixture cleanup failed");
}
void CastlePreflightFailureRetiresPrivateMap() {
    using namespace ecs::map;
    Runtime maps;Terrain terrain{maps};Bootstrap bootstrap{maps};
    const SectorBinding binding{0,nullptr};
    const auto source=maps.Publish(380,380,{0,0,6400,6400,50},std::span(&binding,1));
    const auto sector=maps.Sector(source,0);
    Check(terrain.Bind(sector,std::vector<uint32_t>(TerrainPage::Cells,0)),"castle preflight source setup failed");
    const auto snapshot=terrain.Capture(sector);
    for (int mode=0;mode<4;++mode) {
        const auto clone=bootstrap.Clone(source,1);Check(bool(clone),"castle preflight clone failed");
        int cancelled{};
        const auto plan=LostCastleTerrain::Preflight([&]() -> std::optional<MapHandle> {
            Check(LostCastleTerrain::ApplyBlockRect(maps,clone.map,{{10,10},{12,12}},true),"castle preflight first wall failed");
            if(mode==0)return std::nullopt;
            if(mode<3)throw std::runtime_error("later wall allocation");
            return clone.map;
        },[&] {
            ++cancelled;
            Check(maps.BeginDrain(clone.map)&&bootstrap.Retire(clone.map,true),"castle failed preflight did not retire its full private instance");
            if(mode==2)throw std::runtime_error("retirement output");
        });
        Check(terrain.Get(sector,1000,1000)==0&&snapshot.Get(1000,1000)==0,"castle preflight mutated shared source terrain");
        if(mode<3)Check(!plan&&cancelled==1&&!maps.Valid(clone.map),"refused/throwing castle preflight escaped with an unpublished private map");
        else {
            Check(plan&&*plan==clone.map&&cancelled==0&&maps.Valid(clone.map),"successful castle preflight retired its prepared run");
            Check(maps.BeginDrain(clone.map)&&bootstrap.Retire(clone.map,true),"prepared castle fixture cleanup failed");
        }
    }
    Check(maps.BeginDrain(source)&&maps.Retire(source),"castle preflight source cleanup failed");
}
void FailedCollisionRemovalKeepsIndependentOwnership(TestManager& manager) {
    using namespace building;
    namespace collision=ecs::building_collision;
    for (const int failure : {1,2}) for (const bool rawDestroy : {false,true}) {
        Reset(manager);
        auto data=Data();Check(manager.LoadObject(&data,true),"pending collision building setup failed");
        const auto object=ecs::CBuildingRegistry::FindByID(data.dwID);
        Check(ObjectSystem::Show(object,1,1000,2000),"pending collision building publication failed");
        const auto lease=collision::Find(object);const auto source=ecs::MapWorld::instance().MapRuntime().Find(1);
        const auto applied=collision::Read(lease);
        Check(bool(lease)&&applied&&applied->applied,"published building has no independent collision ownership");
        collisionRemoveFailure=failure;collision::Configure({nullptr,ControlledCollisionRemove});
        if (rawDestroy) {
            manager.UnregisterObject(object);ecs::CBuildingRegistry::Unregister(data.dwID,object);
            g_registry.destroy(object);placed.erase(object);
        } else manager.DeleteObject(data.dwID);
        const auto pending=collision::Read(lease);
        Check(!g_registry.valid(object)&&pending&&pending->pending&&pending->applied&&Attribute()==ATTR_OBJECT,
            "failed collision cleanup orphaned its world flags after actor retirement");
        Check(!collision::CanPlace(source)&&!LandSystem::PrepareCreateObject(manager.FindLand(10),14000,1,1000,2000,0,0,0,false),
            "pending collision cleanup admitted an altar/forced replacement");
        auto replacement=Data(101);Check(manager.LoadObject(&replacement,true),"replacement collision actor setup failed");
        const auto fresh=ecs::CBuildingRegistry::FindByID(replacement.dwID);const auto publishedBefore=published;
        Check(!ObjectSystem::Show(fresh,1,1000,2000)&&published==publishedBefore&&!placed.contains(fresh),
            "pending cleanup published a second building over the old footprint");
        collisionRemoveFailure=0;
        auto& world=ecs::MapWorld::instance();
        ecs::UpdateMapActivities(world.Activities().Pulse()+passes_per_sec);
        Check(!collision::Read(lease)&&Attribute()==0,"collision watchdog failed to retry the retained cleanup lease");
        Check(ObjectSystem::Show(fresh,1,1000,2000)&&Attribute()==ATTR_OBJECT,
            "completed cleanup did not release admission for a new generation");
        ecs::UpdateMapActivities(world.Activities().Pulse()+passes_per_sec);
        Check(Attribute()==ATTR_OBJECT&&ObjectSystem::IsValid(fresh),"an old cleanup tick removed successor collision");
        collision::Configure();
    }
}
void MissingTerrainCleanupKeepsOriginalFootprint(TestManager& manager) {
    using namespace building;
    namespace collision=ecs::building_collision;
    Reset(manager);manager.Destroy();auto& world=ecs::MapWorld::instance();auto& maps=world.MapRuntime();
    const auto old=maps.Find(1);
    Check(maps.BeginDrain(old)&&maps.Retire(old),"cleanup missing-page map replacement failed");
    const ecs::map::SectorBinding bindings[]{{0,nullptr},{1,nullptr}};
    const auto source=maps.Publish(1,1,{0,0,12800,6400,50},bindings);
    Reset(manager);
    const auto second=maps.Sector(source,1);
    Check(world.TerrainOps().Bind(second,std::vector<uint32_t>(ecs::map::TerrainPage::Cells,0)),"cleanup second-page setup failed");
    auto data=Data();data.zRot=0;
    Check(manager.LoadObject(&data,true),"cleanup missing-page building setup failed");
    const auto object=ecs::CBuildingRegistry::FindByID(data.dwID);
    Check(ObjectSystem::Show(object,1,6350,1000),"cleanup cross-page building publication failed");
    const auto lease=collision::Find(object);
    const auto first=TerrainImage();
    const auto unavailable=*maps.ReadTerrain(second);
    maps.Access(second).terrain->attributes.reset(); // Simulate a temporarily unavailable loaded page.
    manager.DeleteObject(data.dwID);
    const auto retained=collision::Read(lease);
    Check(!g_registry.valid(object)&&retained&&retained->pending&&retained->map==source&&retained->region.startX==6250,
        "actual missing-page removal forgot the original building/map/footprint");
    Check(TerrainImage().page==first.page&&TerrainImage().revision==first.revision&&Attribute(6350,1000)==ATTR_OBJECT,
        "actual missing-page cleanup changed the first terrain prefix");
    Check(!collision::CanPlace(source),"actual missing-page cleanup admitted new collision");
    *maps.Access(second).terrain=unavailable;
    ecs::UpdateMapActivities(world.Activities().Pulse()+passes_per_sec);
    Check(!collision::Read(lease)&&Attribute(6350,1000)==0&&world.TerrainOps().Get(second,6400,1000)==0,
        "restored terrain did not retry and remove the complete original footprint");
    manager.Destroy();
    Check(maps.BeginDrain(source)&&maps.Retire(source),"cleanup missing-page fixture retirement failed");
    const ecs::map::SectorBinding binding{0,nullptr};
    Check(bool(maps.Publish(1,1,{0,0,6400,6400,50},std::span(&binding,1))),"cleanup normal map restoration failed");
}
void UnhostedGuildDisbandClearsPersistentLand(TestManager& manager) {
    using namespace building;
    Reset(manager);Check(!ecs::MapWorld::instance().MapRuntime().Find(99),"disband fixture unexpectedly hosts the remote map");
    auto row=LandRow(11,42,99);Check(manager.LoadLand(&row),"unhosted disband land setup failed");
    auto first=Data(200,14061),second=Data(201,14062);
    for(auto* data:{&first,&second}){data->dwLandID=11;data->lMapIndex=99;data->x=13800;}
    Check(manager.LoadObject(&first)&&manager.LoadObject(&second),"unhosted disband building setup failed");
    const auto land=manager.FindLand(11);int deletes{};
    onDbPacket=[&]{
        if(dbPackets.back().header!=HEADER_GD_DELETE_OBJECT)return;
        uint32_t id{};Check(dbPackets.back().bytes.size()==sizeof(id),"unhosted delete request wire size changed");
        std::memcpy(&id,dbPackets.back().bytes.data(),sizeof(id));Check(id==200||id==201,"unhosted disband deleted another land's actor");
        ++deletes;manager.DeleteObject(id);
    };
    manager.ClearLandByGuildID(42);onDbPacket={};
    Check(deletes==2&&dbPackets.size()==3&&dbPackets.back().header==HEADER_GD_UPDATE_LAND,
        "guild disband on a nonhosting core omitted persistent building deletes or owner release");
    uint32_t ownerUpdate[2]{};Check(dbPackets.back().bytes.size()==sizeof(ownerUpdate),"unhosted owner request wire size changed");
    std::memcpy(ownerUpdate,dbPackets.back().bytes.data(),sizeof(ownerUpdate));
    Check(ownerUpdate[0]==11&&ownerUpdate[1]==0&&LandSystem::GetOwner(land)==0&&manager.FindLandByGuild(42)==entt::null&&
        LandSystem::ObjectRevision(land)==std::pair<uint32_t,uint32_t>{0,0}&&bonus==0,
        "unhosted disband retained land ownership, capacity or original building indexes");
    Check(placed.empty()&&EmptyTerrain()&&spawned==0&&landMasters==0,
        "unhosted persistent disband cleanup performed hosted NPC/terrain effects");
}
void ClearLandDBReentry(TestManager& manager) {
    using namespace building;
    Reset(manager,42);auto first=Data(100),second=Data(101);
    Check(manager.LoadObject(&first)&&manager.LoadObject(&second),"clear-land reentry setup failed");
    const auto land=manager.FindLand(10);int deletes{};
    onDbPacket=[&]{
        if(dbPackets.back().header!=HEADER_GD_DELETE_OBJECT)return;
        uint32_t id{};std::memcpy(&id,dbPackets.back().bytes.data(),sizeof(id));++deletes;manager.DeleteObject(id);
    };
    LandSystem::ClearLand(land);onDbPacket={};
    Check(deletes==2&&ecs::CBuildingRegistry::FindByID(100)==entt::null&&ecs::CBuildingRegistry::FindByID(101)==entt::null,
        "DB deletion callback invalidated clear-land traversal");
    Check(LandSystem::GetOwner(land)==0&&landMasters==1,"clear-land did not reset owner and publish one land master");
    std::vector<entt::entity> masters;for(auto [actor,race]:characterRaces)if(race==20040)masters.push_back(actor);
    for(auto actor:masters)DeleteFixtureCharacter(actor);
}
void PutDataRetirementStopsNPCFanout(TestManager& manager) {
    using namespace building;
    Reset(manager);const auto land=manager.FindLand(10);
    const auto first=Character(20040),second=Character(20040,1500,2500);
    entt::entity replacement=entt::null,successorNPC=entt::null;int callbacks{};
    onDestroyNPC=[&](entt::entity){
        if(++callbacks!=1)return;
        LandSystem::Destroy(land);auto row=LandRow(10,7);Check(manager.LoadLand(&row),"NPC callback failed to replace land");
        replacement=manager.FindLand(10);successorNPC=Character(20040,1700,2700);
    };
    auto owned=LandRow(10,42);LandSystem::PutData(land,&owned);onDestroyNPC={};
    Check(callbacks==1&&replacement!=entt::null&&manager.FindLand(10)==replacement&&LandSystem::GetOwner(replacement)==7,
        "land data callback continued through retired owner generation");
    Check(g_registry.valid(successorNPC)&&(g_registry.valid(first)||g_registry.valid(second)),"old NPC cleanup reached replacement or remaining old fanout");
    for(auto actor:{first,second,successorNPC})DeleteFixtureCharacter(actor);
}
void ConstructionValidationAndOccupancy(TestManager& manager) {
    using namespace building;
    Reset(manager,42);const auto land=manager.FindLand(10);
    const auto prepare=[&](uint32_t vnum,int32_t map,int32_t x,int32_t y,float rotation=0,bool occupied=true){
        return LandSystem::PrepareCreateObject(land,vnum,map,x,y,0,0,rotation,occupied);
    };
    Check(prepare(14000,1,1000,2000).has_value(),"empty land rejected a valid construction");
    Check(!prepare(99999,1,1000,2000)&&!prepare(14000,99,1000,2000),"construction accepted an unknown prototype or mismatched map");
    Check(!prepare(14000,1,-1,2000)&&!prepare(14000,1,50,2000)&&!prepare(14000,1,6001,2000),
        "construction origin/footprint escaped the copied land bounds");
    Check(!prepare(14000,1,1000,2000,std::numeric_limits<float>::quiet_NaN())&&
        !prepare(14000,1,1000,2000,std::numeric_limits<float>::infinity())&&!prepare(14000,1,1000,2000,361),
        "construction accepted a non-finite/out-of-range rotation");
    auto& world=ecs::MapWorld::instance();
    const auto map=world.MapRuntime().Find(1);
    const ecs::map::TerrainRegionRect region{900,1900,1100,2100,0};
    Check(ecs::map::TerrainRegion{world.MapRuntime()}.Set(map,region,ATTR_OBJECT),"occupancy terrain setup failed");
    Check(!prepare(14000,1,1000,2000)&&prepare(14000,1,1000,2000,0,false).has_value(),
        "collision validation ignored the occupied region or the explicit altar replacement path");
    Check(ecs::map::TerrainRegion{world.MapRuntime()}.Remove(map,region,ATTR_OBJECT),"occupancy terrain cleanup failed");
    const auto actor=Character(0,1000,2000,77,activeGuild);
    auto& membership=ecs::MapWorld::instance().MembershipOps();const auto sector=membership.At(1,1000,2000);
    Check(bool(sector)&&membership.Insert(sector,actor),"construction occupancy actor did not join the actual ECS sector");
    Check(!prepare(14000,1,1000,2000),"construction ignored a player published in the actual ECS map membership");
    membership.Remove(sector,actor);DeleteFixtureCharacter(actor);
    const auto packet=prepare(14000,1,1000,2000);
    Check(packet&&packet->dwLandID==10&&packet->dwVnum==14000&&packet->lMapIndex==1&&packet->x==1000&&packet->y==2000,
        "vacated land lost construction metadata/coordinates");
    Check(dbPackets.empty(),"construction preflight submitted an economic/world change");
}
void RequestCallbacksCannotActOnReplacement(TestManager& manager) {
    using namespace building;
    for(bool create:{false,true}) {
        Reset(manager,42);const auto land=manager.FindLand(10);auto data=Data(100,14061);
        if(!create)Check(manager.LoadObject(&data),"delete request callback setup failed");
        entt::entity replacement=entt::null;
        onDbPacket=[&]{
            if(dbPackets.back().header!=(create?HEADER_GD_CREATE_OBJECT:HEADER_GD_DELETE_OBJECT))return;
            LandSystem::Destroy(land);auto row=LandRow(10,7);Check(manager.LoadLand(&row),"request callback could not replace the land DB ID");
            replacement=manager.FindLand(10);Check(manager.LoadObject(&data,true),"request callback could not reuse the building DB ID");
        };
        if(create)Check(LandSystem::RequestCreateObject(land,14000,1,1000,2000,0,0,0,false),"valid construction request was not submitted");
        else LandSystem::RequestDeleteObject(land,100);
        onDbPacket={};
        const auto object=ecs::CBuildingRegistry::FindByID(100);
        Check(replacement!=entt::null&&replacement!=land&&manager.FindLand(10)==replacement&&LandSystem::GetOwner(replacement)==7&&
            ObjectSystem::GetLand(object)==replacement&&ObjectSystem::IsValid(object),
            "old create/delete request continuation modified its callback-created successor");
        Check(dbPackets.size()==1,"old create/delete request emitted another mutation after land replacement");
    }
}
void OwnerDBCallbackCannotActOnReplacement(TestManager& manager) {
    using namespace building;
    Reset(manager);const auto land=manager.FindLand(10);entt::entity replacement=entt::null;
    onDbPacket=[&]{
        if(dbPackets.back().header!=HEADER_GD_UPDATE_LAND)return;
        LandSystem::Destroy(land);auto row=LandRow(10,7);Check(manager.LoadLand(&row),"owner callback could not reuse the land DB ID");
        replacement=manager.FindLand(10);
    };
    LandSystem::SetOwner(land,42);onDbPacket={};
    Check(replacement!=entt::null&&replacement!=land&&manager.FindLand(10)==replacement&&LandSystem::GetOwner(replacement)==7&&dbPackets.size()==1,
        "old owner update changed the callback-created land or issued another DB request");
}
void MapChangeRetiresEveryOriginalBuilding(TestManager& manager) {
    using namespace building;
    Reset(manager,42);auto first=Data(100),second=Data(101);
    Check(manager.LoadObject(&first)&&manager.LoadObject(&second),"map-change cleanup setup failed");
    const auto land=manager.FindLand(10),oldFirst=ecs::CBuildingRegistry::FindByID(100),oldSecond=ecs::CBuildingRegistry::FindByID(101);
    auto row=*LandSystem::GetData(land);row.lMapIndex=99;LandSystem::PutData(land,&row);
    Check(LandSystem::GetMapIndex(land)==99&&!g_registry.valid(oldFirst)&&!g_registry.valid(oldSecond)&&placed.empty()&&destroyedNPCs==2,
        "first building retirement aborted the remaining original actors during land map change");
    Check(LandSystem::ObjectRevision(land)==std::pair<uint32_t,uint32_t>{0,0}&&ecs::CBuildingRegistry::FindByID(100)==entt::null&&
        ecs::CBuildingRegistry::FindByID(101)==entt::null,"land map change retained an old actor index");
}
void AltarCompletionPreservesDurableResult(TestManager& manager) {
    using namespace building;
    for(bool committed:{false,true})for(bool replaceMap:{false,true}) {
        Reset(manager,42);auto data=Data(100,14061);Check(manager.LoadObject(&data),"altar completion setup failed");
        const auto land=manager.FindLand(10),object=ecs::CBuildingRegistry::FindByID(100);
        const auto npc=Character(20045,1000,2000,0,activeGuild),actor=Character(0,1000,2000,77,activeGuild);
        g_registry.emplace<ecs::BuildingNPCOrigin>(npc,object);g_registry.get<ecs::BuildingState>(object).npc=npc;
        int completed{};bool result=!committed;
        Check(RequestAltarUpgrade(actor,npc,14062,[&](bool success){++completed;result=success;}),"valid master altar exchange was rejected");
        const auriga::item::GuildConstruction receipt{10,42,14062,1,1000,2000,10,20,90,1,100,25'000'000,true,100,14061};
        Check(pendingExchange&&exchangeReceipt==auriga::item::EncodeGuildConstruction(receipt)&&completed==0,
            "altar submission lost its immutable owner/object/material receipt or completed before durable response");
        auto done=std::move(pendingExchange);
        LandSystem::Destroy(land);Check(!g_registry.valid(npc),"retired altar retained its owned NPC");
        if(replaceMap) {
            auto& maps=ecs::MapWorld::instance().MapRuntime();const auto old=maps.Find(1);
            Check(maps.BeginDrain(old)&&maps.Retire(old),"altar completion map retirement failed");
            ecs::map::SectorBinding binding{0,nullptr};
            Check(maps.Publish(1,1,{0,0,6400,6400,50},std::span(&binding,1))!=old,"altar test did not replace the map generation");
            BindTerrain(maps.Find(1));
        }
        auto row=LandRow(10,42);Check(manager.LoadLand(&row)&&manager.LoadObject(&data),"altar completion successor setup failed");
        const auto replacement=manager.FindLand(10),replacementObject=ecs::CBuildingRegistry::FindByID(100);
        const auto packetCount=dbPackets.size(),terrainRevision=TerrainImage().revision,bonusCount=bonuses.size();
        done(committed);
        Check(completed==1&&result==committed,"stale altar completion suppressed the quest or changed the durable SQL result");
        Check(replacement!=land&&replacementObject!=object&&manager.FindLand(10)==replacement&&ObjectSystem::GetLand(replacementObject)==replacement&&
            ObjectSystem::GetVnum(replacementObject)==14061&&bonus==6&&dbPackets.size()==packetCount&&TerrainImage().revision==terrainRevision&&bonuses.size()==bonusCount,
            "stale altar completion mutated the same-ID replacement land/building");
        DeleteFixtureCharacter(actor);
    }
}
void FinalizeBootSnapshotsLandOwners(TestManager& manager) {
    using namespace building;
    Reset(manager);auto row=LandRow(11);Check(manager.LoadLand(&row),"boot land fanout setup failed");
    entt::entity spawnedMaster=entt::null,replacement=entt::null;int callbacks{};
    onSpawn=[&](entt::entity actor){
        if(characterRaces[actor]!=20040)return;
        ++callbacks;spawnedMaster=actor;manager.Destroy();auto fresh=LandRow(12);
        Check(manager.LoadLand(&fresh),"boot spawn callback could not create a new land owner");replacement=manager.FindLand(12);
    };
    manager.FinalizeBoot();onSpawn={};
    Check(callbacks==1&&landMasters==1&&replacement!=entt::null&&manager.FindLand(10)==entt::null&&manager.FindLand(11)==entt::null&&manager.FindLand(12)==replacement,
        "boot spawn callback invalidated the land walk or admitted a newly created owner to the old fanout");
    Check(!g_registry.valid(spawnedMaster),"boot land-master spawn survived its land owner retiring inside the spawn callback");
}
void LandAccessGuards(TestManager& manager) {
    using namespace building;
    Reset(manager);const auto land=manager.FindLand(10);bool rejected{};
    {ecs::map::queries::ReadScope scope;try{LandSystem::SetOwner(land,42);}catch(const std::logic_error&){rejected=true;}}
    Check(rejected&&LandSystem::GetOwner(land)==0&&dbPackets.empty(),"read-only traversal changed land state or sent DB request");
    Check(std::async(std::launch::async,[land]{try{LandSystem::GetData(land);}catch(const std::logic_error&){return true;}return false;}).get(),
        "worker thread read live land actor registry");
}
}

int main() {
    try {
        ecs::MapWorld sectors;
        ecs::map::SectorBinding binding{0, nullptr};
        sectors.MapRuntime().Publish(1, 1, {0,0,6400,6400,50}, std::span(&binding,1));
        Check(sectors.MapRuntime().Metadata().Define({1,"guild_land_fixture",{0,0,6400,6400,50}}),"map metadata fixture rejected");
        CHARACTER_MANAGER characters;
        CGuildManager guilds;
        CGuild guild(42); activeGuild = &guild;
        TestManager manager;
        manager.Prototypes();
        NativeLifecycle(manager);
        ConstructionRollback(manager);
        GenerationSafeTeardown(manager);
        LandBatchTeardown(manager);
        NPCOwnership(manager);
        LandCopiesAndOwnerRequests(manager);
        ObjectInputSurvivesConstructionCallbacks(manager);
        LandSnapshotRevisions(manager);
        LandConstructionPublication(manager);
        LandGenerationReplacement(manager);
        RawLandDestruction(manager);
        LandMapGenerations(manager);
        UnhostedGuildDisbandClearsPersistentLand(manager);
        StaleBuildingMapCannotClearSuccessorTerrain(manager);
        CollisionFailureNeverPublishes(manager);
        CollisionWritesPreserveSnapshotsAndBaseFlags(manager);
        CastleBarrierUsesCapturedMapAndAtomicTerrain();
        CastlePreflightFailureRetiresPrivateMap();
        FailedCollisionRemovalKeepsIndependentOwnership(manager);
        MissingTerrainCleanupKeepsOriginalFootprint(manager);
        ClearLandDBReentry(manager);
        PutDataRetirementStopsNPCFanout(manager);
        ConstructionValidationAndOccupancy(manager);
        RequestCallbacksCannotActOnReplacement(manager);
        OwnerDBCallbackCannotActOnReplacement(manager);
        MapChangeRetiresEveryOriginalBuilding(manager);
        AltarCompletionPreservesDurableResult(manager);
        FinalizeBootSnapshotsLandOwners(manager);
        LandAccessGuards(manager);
        Reset(manager);
        manager.Destroy();
        std::cout << "Building lifecycle: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Building lifecycle failure: " << e.what() << '\n'; return 1;
    }
}
