#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/MapLocationService.hpp"
#include "../../SRC/Server/GameServer/entity/char.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/core/config.h"
#include "../../SRC/Server/GameServer/core/shutdown_manager.h"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/services/ActorLifetimeService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/CharacterTimerService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/AIHelpers.hpp"
#include "../../SRC/Server/GameServer/ecs/EntityFactory.hpp"
#include "../../SRC/Server/GameServer/ecs/VIDRegistry.hpp"
#include "../../SRC/Server/GameServer/ecs/PIDRegistry.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/character_runtime_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/combat_components.hpp"
#include "../../SRC/Server/GameServer/ecs/services/TimerService.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SkillSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MountSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SessionSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/AISystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/ViewSystem.hpp"
#include <Core/Logging.hpp>
#include <functional>
#include <iostream>
#include <stdexcept>

entt::registry g_registry;
int test_server = 0, passes_per_sec = 25;
uint8_t g_bChannel = 1;

namespace {
namespace ct = ecs::character_timers;
HEART despawnHeart {};
std::function<void(entt::entity)> onVictim;
int checks = 0, destroys = 0, views = 0, resets = 0, updates = 0, creates = 0, saves = 0, retires = 0;
std::function<void()> onRetire;
bool rejectItem = false;
std::function<void(entt::entity)> onView, onDestroy, onUpdate, onSave;
std::vector<int> randomBounds;
struct ActorData { int level = 50; uint8_t job = 0, group = 0; uint32_t race = 0; };
struct ItemData { uint32_t vnum, count; };
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
[[noreturn]] void Unexpected() { throw std::runtime_error("unexpected legacy/live service"); }

entt::entity Actor(CHARACTER_MANAGER& manager, uint32_t id, bool pc = true) {
    const auto e = g_registry.create();
    g_registry.emplace<ActorData>(e);
    g_registry.emplace<ecs::TagCharacter>(e);g_registry.emplace<ecs::Position>(e,100,100,0);
    g_registry.emplace<ecs::CharacterType>(e,uint8_t(pc?CHAR_TYPE_PC:CHAR_TYPE_MONSTER));
    g_registry.emplace<ecs::RaceState>(e,0u,0u);
    g_registry.emplace<ecs::VIDComponent>(e, id);
    g_registry.emplace<ecs::PlayerName>(e, "player" + std::to_string(id));
    g_registry.emplace<ecs::MapIndex>(e, 1);
    CVIDRegistry::Instance().Register(id, e);
    if (pc) {
        g_registry.emplace<ecs::TagPC>(e);
        g_registry.emplace<ecs::PlayerID>(e, id);
        CPIDRegistry::Instance().Register(id, e);
        manager.GetPCMap()[g_registry.get<ecs::PlayerName>(e).value] = e;
    } else g_registry.emplace<ecs::TagMonster>(e);
    if(auto* world=ecs::MapWorld::instance_ptr())Check(world->MembershipOps().Insert(world->MapRuntime().Locate(1,100,100),e),"manager actor map placement failed");
    return e;
}
entt::entity Item(uint32_t vnum, uint32_t count = 1) {
    const auto e = g_registry.create();
    g_registry.emplace<ItemData>(e, vnum, count);
    return e;
}
void Reset(CHARACTER_MANAGER& manager) {
    onView = onDestroy = onUpdate = onSave = onVictim = {}; onRetire = {};
    ct::Clear();
    if(auto* world=ecs::MapWorld::instance_ptr())world->Activities().Clear();
    ecs::timers::Clear(); despawnHeart.pulse = 0; despawnHeart.passes_per_sec = 25;
    manager.ClearEventData();
    manager.Destroy();
    g_registry.clear();
    destroys = views = resets = updates = creates = saves = retires = 0;
    rejectItem = false; randomBounds.clear();
}
void Event(CHARACTER_MANAGER& manager, std::initializer_list<uint8_t> types) {
    std::vector<TEventManagerData> events;
    for (const uint8_t type : types) {
        TEventManagerData ev {};
        ev.eventIndex = type; ev.eventStatus = true; ev.value[3] = 10000;
        events.push_back(ev);
    }
    manager.SetEventData(0, events);
}
void LookupChecks(CHARACTER_MANAGER& manager) {
    Reset(manager);
    const auto first = Actor(manager, 1), second = Actor(manager, 2);
    Check(manager.FindEntity(1) == first && manager.FindEntityByPID(2) == second, "native numeric indices");
    Check(manager.FindPCEntity("PLAYER1") == first && manager.FindPCEntity(nullptr) == entt::null, "native name index");
    const auto chosen = manager.FindSpecifyPC(0, 1);
    Check(chosen != entt::null && randomBounds == std::vector<int>{2}, "reservoir counts first candidate");
    Check(manager.FindSpecifyPC(0, 1, first) == second, "excluded PC");
    Check(manager.FindSpecifyPC(0, 2) == entt::null, "map filtering");
    Check(manager.FindSpecifyPC(0, 1, entt::null, 60, 100) == entt::null, "level filtering");
    g_registry.get<ActorData>(first).job = 255;
    Check(manager.FindSpecifyPC(1u << 3, 1) == second, "job shift bounds");
    g_registry.destroy(first);
    const auto recycled = Actor(manager, 3);
    Check(first != recycled && manager.FindEntity(1) == entt::null &&
        manager.FindEntityByPID(1) == entt::null && manager.FindPCEntity("player1") == entt::null, "stale generation lookup");
    manager.DestroyCharacter(first);
    Check(g_registry.valid(recycled) && CVIDRegistry::Instance().Find(1) == entt::null, "stale cleanup touched replacement");
}
void DestroyChecks(CHARACTER_MANAGER& manager) {
    Reset(manager);
    const auto a = Actor(manager, 1), b = Actor(manager, 2);
    Check(manager.BeginPendingDestroy() && !manager.BeginPendingDestroy(), "pending scope nesting");
    manager.DestroyCharacter(a); manager.DestroyCharacter(a); manager.DestroyCharacter(b);
    Check(g_registry.valid(a) && g_registry.valid(b) && destroys == 0, "deferred deletion ran early");
    onView = [&](auto e) { manager.DestroyCharacter(e); };
    onDestroy = [&](auto e) { manager.DestroyCharacter(e == a ? b : a); };
    manager.FlushPendingDestroy();
    Check(!g_registry.valid(a) && !g_registry.valid(b) && destroys == 2 && views == 2, "nested/double destruction");
    onView = onDestroy = {};
    const auto stale = Actor(manager, 10);
    manager.RegisterRaceNum(100);
    g_registry.get<ActorData>(stale).race = 100;
    manager.RegisterRaceNumMap(stale);
    manager.BeginPendingDestroy(); manager.DestroyCharacter(stale);
    g_registry.destroy(stale);
    const auto replacement = Actor(manager, 10);
    manager.FlushPendingDestroy();
    Check(g_registry.valid(replacement) && manager.FindEntity(10) == replacement, "queued recycled handle");
    std::vector<entt::entity> race;
    manager.GetCharactersByRaceNum(100, race);
    Check(race.empty(), "stale race membership");
    g_registry.destroy(replacement);
    CVIDRegistry::Instance().Register(999, entt::null);
    manager.Destroy();
    Check(CVIDRegistry::Instance().Snapshot().empty() && CPIDRegistry::Instance().Snapshot().empty(), "shutdown stale-index progress");
    const auto old = Actor(manager, 22), current = Actor(manager, 22);
    manager.DestroyCharacter(old);
    Check(manager.FindPCEntity("player22") == current && manager.FindEntity(22) == current &&
        manager.FindEntityByPID(22) == current, "old actor erased replacement index");
    g_registry.remove<ecs::PlayerName>(current);
    Check(manager.FindPCEntity("player22") == entt::null, "incomplete name component");
    manager.DestroyCharacter(current);
    Check(!g_registry.valid(current) && manager.GetPCMap().empty(), "incomplete actor teardown");
}
// Shutdown retires every view once, before any character's own teardown,
// and an empty manager (the destructor after shutdown) does not retire again.
void ShutdownChecks(CHARACTER_MANAGER& manager) {
    Reset(manager);
    const auto pc = Actor(manager, 31), npc = Actor(manager, 32, false);
    int viewsAtRetire = -1;
    onRetire = [&] { viewsAtRetire = views; };
    manager.Destroy();
    Check(retires == 1 && viewsAtRetire == 0 && views == 2 && destroys == 2 &&
        !g_registry.valid(pc) && !g_registry.valid(npc), "shutdown did not retire views once before teardown");
    manager.Destroy();
    Check(retires == 1, "empty shutdown retired views again");
}
void SaveChecks(CHARACTER_MANAGER& manager) {
    Reset(manager);
    const auto a = Actor(manager, 1), b = Actor(manager, 2);
    for (auto e : {a, b}) {
        manager.DelayedSave(e);
    }
    // Saving the first entry destroys the other entry in the same batch.
    // Destruction must still flush that entry once before freeing its shell.
    bool removedOther = false;
    onSave = [&](auto e) {
        if (!removedOther) {
            removedOther = true;
            manager.DestroyCharacter(e == a ? b : a);
        }
    };
    manager.ProcessDelayedSave();
    Check(saves == 2 && destroys == 1, "nested save/destruction lost or duplicated a save");
    const auto survivor = g_registry.valid(a) ? a : b;
    onSave = [&](auto e) { manager.DelayedSave(e); };
    manager.DelayedSave(survivor); manager.ProcessDelayedSave();
    Check(saves == 3, "requeued save ran in same batch");
    onSave = {};
    Check(manager.FlushDelayedSave(survivor) && saves == 4, "save callback requeue was lost");
    Check(!manager.FlushDelayedSave(survivor), "same save flushed twice");
    manager.DelayedSave(survivor); manager.DestroyCharacter(survivor);
    Check(saves == 5 && destroys == 2, "final save must precede shell teardown");
    manager.DelayedSave(survivor); manager.DelayedSave(entt::null);
    manager.ProcessDelayedSave();
    Check(saves == 5, "stale delayed save");
}
void UpdateChecks(CHARACTER_MANAGER& manager) {
    Reset(manager);
    const auto a = Actor(manager, 1), b = Actor(manager, 2);
    onUpdate = [&](auto e) {
        const auto other = e == a ? b : a;
        manager.DestroyCharacter(other);
    };
    manager.Update(PASSES_PER_SEC(5));
    Check(updates == 1 && resets == 1 && destroys == 1, "queued PC updated from stale snapshot");
    onUpdate = {};
    Reset(manager);
    const auto pc = Actor(manager, 3);
    Check(manager.BeginPendingDestroy(), "outer update scope");
    manager.DestroyCharacter(pc); manager.Update(1);
    Check(g_registry.valid(pc) && updates == 0, "update flushed outer pending scope");
    manager.FlushPendingDestroy();
    Check(!g_registry.valid(pc), "outer scope drain");
    Reset(manager);
    const auto x = Actor(manager, 4, false), y = Actor(manager, 5, false);
    manager.AddToStateList(x); manager.AddToStateList(y);
    onUpdate = [&](auto e) { manager.RemoveFromStateList(e == x ? y : x); };
    manager.Update(1);
    Check(updates == 1, "state snapshot ignored removed membership");
    onUpdate = {};
    Reset(manager);
    const auto waiting = Actor(manager, 6, false);
    manager.AddToStateList(waiting);
    AIHelpers::SetNextStatePulse(waiting, 100);
    manager.Update(99);
    Check(updates==0,"deadline queue ran waiting NPC early");
    onUpdate = [&](auto e) { AIHelpers::SetNextStatePulse(e,200); };
    manager.Update(100);manager.Update(199);
    Check(updates==1,"component deadline change did not reschedule NPC");
    AIHelpers::SetNextStatePulse(waiting,1);
    manager.Update(200);
    Check(updates==2,"combat wake did not override future deadline");
    manager.RemoveFromStateList(waiting);AIHelpers::SetNextStatePulse(waiting,1);
    manager.Update(201);
    Check(updates==2,"inactive NPC woke through component callback");
    manager.AddToStateList(waiting);manager.Update(202);
    Check(updates==3,"reactivated NPC lost its wake");
    onUpdate = {};
}

}

LPHEART thecore_heart = &despawnHeart;
int64_t thecore_pulse(){return despawnHeart.pulse;}
void ContinueOnFatalError() { Unexpected(); }

std::shared_ptr<spdlog::logger> logging::GetErrorLogger() {
    static auto logger = std::make_shared<spdlog::logger>("character-manager-error-test"); return logger;
}
std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("character-manager-test"); return logger;
}
int number_ex(int from, int to, const char*, int) { randomBounds.push_back(to); return to; }
namespace ecs::PlayerRuntime {
bool IsValid(entt::entity e) { return g_registry.valid(e); }
bool IsPC(entt::entity e) { return IsValid(e) && g_registry.all_of<ecs::TagPC>(e); }
bool IsStone(entt::entity e) { return IsValid(e) && g_registry.all_of<ecs::TagStone>(e); }
bool IsNPC(entt::entity e) { return IsValid(e) && g_registry.any_of<ecs::TagNPC, ecs::TagMonster, ecs::TagStone>(e); }
bool IsPet(entt::entity) { return false; }
bool IsNewPet(entt::entity) { return false; }
uint32_t GetRaceNum(entt::entity e) { return IsValid(e) ? g_registry.get<ActorData>(e).race : 0; }
uint32_t GetPacketVID(entt::entity e) { return IsValid(e) ? g_registry.get<ecs::VIDComponent>(e).value : 0; }
uint32_t GetPlayerID(entt::entity e) { const auto* p = IsValid(e) ? g_registry.try_get<ecs::PlayerID>(e) : nullptr; return p ? p->pid : 0; }
std::string_view GetName(entt::entity e) {
    const auto* name = IsValid(e) ? g_registry.try_get<ecs::PlayerName>(e) : nullptr;
    return name ? name->value : std::string_view{};
}
int32_t GetMapIndex(entt::entity e) { return IsValid(e) ? g_registry.get<ecs::MapIndex>(e).value : 0; }
uint8_t GetEmpire(entt::entity) { return 1; }
uint8_t GetJob(entt::entity e) { return g_registry.get<ActorData>(e).job; }
int32_t GetX(entt::entity) { return 0; }
int32_t GetY(entt::entity) { return 0; }
int32_t GetZ(entt::entity) { return 0; }
bool IsDungeonTicketExtraMetin(entt::entity) { return false; }
}
namespace ecs::PointSystem {
int32_t GetLevel(entt::entity e) { return g_registry.get<ActorData>(e).level; }
}
namespace SkillSystem {
uint8_t GetSkillGroup(entt::entity e) { return g_registry.get<ActorData>(e).group; }
}
namespace ecs::ViewSystem {
void ViewCleanup(entt::entity e) { ++views; if (onView) onView(e); }
void RetireAllCharacters() { ++retires; if (onRetire) onRetire(); }
}
void EntityFactory::Destroy(entt::registry& reg, entt::entity e) {
    ++destroys;
    if (onDestroy) onDestroy(e);
    CVIDRegistry::Instance().UnregisterEntity(e);
    CPIDRegistry::Instance().UnregisterEntity(e);
    reg.destroy(e);
}
namespace AISystem {
void UpdateStateMachine(entt::entity e) { ++updates; if (onUpdate) onUpdate(e); }
}
namespace CombatSystem {
void ResetChatCounter(entt::entity) { ++resets; }
entt::entity GetVictim(entt::entity e) {
    Check(g_registry.valid(e), "despawn queried stale character");
    const auto* target = g_registry.try_get<ecs::CombatTarget>(e);
    const auto victim = target && g_registry.valid(target->target) ? target->target : entt::entity(entt::null);
    if (onVictim) { auto fn = onVictim; fn(e); }
    return victim;
}
}



CShutdownManager::CShutdownManager() {}
CShutdownManager::~CShutdownManager() {}
void CShutdownManager::Update() {}


// Full production char_manager.cpp is linked. Unused engine/DB boundaries
// deliberately fail if a supposedly native test path starts using them.
#include "../../SRC/Server/GameServer/entity/mob_manager.h"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/network/desc_client.h"
#include "../../SRC/Server/GameServer/network/desc_manager.h"
#include "../../SRC/Server/GameServer/network/db.h"
#include "../../SRC/Server/GameServer/dungeon/dungeon.h"
#include "../../SRC/Server/GameServer/social/party.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/quest/questmanager.h"
#include "../../SRC/Server/GameServer/quest/questlua.h"
#include "../../SRC/Server/GameServer/ecs/AIHelpers.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"

LPCLIENT_DESC db_clientdesc = nullptr;
CMobGroup* CMobManager::GetGroup(uint32_t) { Unexpected(); }
uint32_t CMobManager::GetGroupFromGroupGroup(uint32_t) { Unexpected(); }
const CMob* CMobManager::Get(uint32_t) { Unexpected(); }
void ecs::ChatSystem::Send(entt::entity, uint8_t, const char*, ...) { Unexpected(); }
void ecs::ChatSystem::SendNew(entt::entity, uint8_t, uint32_t, const char*, ...) { Unexpected(); }
void ecs::PointSystem::ApplyPoint(entt::entity, uint8_t, double) { Unexpected(); }
void ecs::PointSystem::Compute(entt::entity) { Unexpected(); }
namespace ecs::PlayerRuntime {
LPDESC GetDesc(entt::entity) { return nullptr; }
void SetName(entt::entity e, std::string_view name) {
    if (IsValid(e)) g_registry.emplace_or_replace<ecs::PlayerName>(e, std::string(name));
}
int64_t GetDragonCoin(entt::entity) { Unexpected(); }
int GetProtectTime(entt::entity, std::string_view) { Unexpected(); }
void SetEmpire(entt::entity, uint8_t) { Unexpected(); }
void SetDungeonTicketExtraMetin(entt::entity, bool) { Unexpected(); }
void SetProto(entt::entity, const CMob*) { Unexpected(); }
void SetDungeon(entt::entity, entt::entity) { Unexpected(); }
int64_t GetPremiumRemainSeconds(entt::entity, uint8_t) { Unexpected(); }
void DestroyCharacter(entt::entity e) { CHARACTER_MANAGER::instance().DestroyCharacter(e); }
}
namespace ecs::MovementSystem {
void SendMovePacket(entt::entity, uint8_t, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, float) { Unexpected(); }
void SetRotation(entt::entity, float, bool) { Unexpected(); }
bool Show(entt::entity, int32_t, int32_t, int32_t, int32_t, bool) { Unexpected(); }
bool Goto(entt::entity, int32_t, int32_t) { Unexpected(); }
}
namespace CombatSystem {
void SetAggressive(entt::entity) { Unexpected(); }
void SetStone(entt::entity, entt::entity) { Unexpected(); }
void SetVictim(entt::entity, entt::entity) { Unexpected(); }
bool IsDead(entt::entity) { return false; }
}
time_t get_global_time() { return 100; }
size_t str_lower(const char* from, char* to, size_t size) {
    size_t i = 0;
    for (; i + 1 < size && from[i]; ++i) to[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(from[i])));
    if (size) to[i] = '\0';
    return i;
}
void DESC::Packet(const void*, int) { Unexpected(); }
void BroadcastNotice(const char*, bool) { Unexpected(); }
void SendNoticeMap(const char*, int32_t, bool) { Unexpected(); }
namespace mining { bool IsVeinOfOre(uint32_t race) { return race == 20047; } }
void DestroyCharacterStatePre(entt::entity) {}
void DestroyCharacterStatePost(entt::entity e) { EntityFactory::Destroy(g_registry, e); }
void AISystem::StateBattle(entt::entity) { Unexpected(); }
void AISystem::StateIdle(entt::entity) { Unexpected(); }
namespace ecs::SessionSystem {
void SaveReal(entt::entity e) { ++saves; if (onSave) onSave(e); }
void Save(entt::entity) {}
}
const DESC_MANAGER::DESC_SET& DESC_MANAGER::GetClientSet() { Unexpected(); }
void ecs::SessionSystem::Disconnect(entt::entity, const char*) { Unexpected(); }
entt::entity MountSystem::GetRider(entt::entity) { return entt::null; }
bool ecs::PlayerRuntime::SetRegen(entt::entity, ecs::spawn::Handle) { Unexpected(); }
TEMP_BUFFER::TEMP_BUFFER(int, bool) { Unexpected(); }
TEMP_BUFFER::~TEMP_BUFFER() = default;
const void* TEMP_BUFFER::read_peek() { Unexpected(); }
void TEMP_BUFFER::write(const void*, int) { Unexpected(); }
int TEMP_BUFFER::size() { Unexpected(); }
entt::entity CPartyManager::CreateParty(entt::entity) { Unexpected(); }
void PartySystem::Join(entt::entity, uint32_t) { Unexpected(); }
void PartySystem::Link(entt::entity, entt::entity) { Unexpected(); }

namespace ecs {MapWorld::MapWorld()=default;MapWorld::~MapWorld()=default;}

bool ecs::map_location::FindMovable(int32_t, int32_t, int32_t, PIXEL_POSITION&) { Unexpected(); }

void DungeonSystem::DeadCharacter(entt::entity, entt::entity) { Unexpected(); }
entt::entity CDungeonManager::FindByMapIndex(int32_t) { Unexpected(); }
void DBManager::SendMoneyLog(uint8_t, uint32_t, int64_t) { Unexpected(); }
bool map_allow_find(int32_t) { Unexpected(); }
int64_t quest::CQuestManager::GetEventFlag(const std::string&) { Unexpected(); }
void quest::FSendPacket::operator()(entt::entity) { Unexpected(); }
entt::entity EntityFactory::EnsureCharacterEntity(entt::registry&, uint32_t) { Unexpected(); }
entt::entity EntityFactory::CreateMonster(entt::registry&, const TMobTable&, int32_t, int32_t, int32_t, uint32_t) { Unexpected(); }
entt::entity EntityFactory::CreateNPC(entt::registry&, const TMobTable&, int32_t, int32_t, int32_t, uint32_t) { Unexpected(); }
entt::entity EntityFactory::CreateStone(entt::registry&, const TMobTable&, int32_t, int32_t, int32_t, uint32_t) { Unexpected(); }
entt::entity ecs::SocialSystem::GetDungeon(entt::entity) { return entt::null; }
void ecs::SocialSystem::SetDungeon(entt::entity, entt::entity) { Unexpected(); }




void CLIENT_DESC::DBPacketHeader(uint8_t, uint32_t, uint32_t) { Unexpected(); }
void CLIENT_DESC::Packet(const void*, int) { Unexpected(); }



namespace {
namespace lifetime=ecs::actor_lifetime;
lifetime::Kind DespawnKind(bool ore){return ore?lifetime::Kind::Ore:lifetime::Kind::Idle;}
ecs::activity::Handle DespawnTimer(entt::entity e,bool ore){const auto state=lifetime::Read(e,DespawnKind(ore));return state?state->task:ecs::activity::Handle{};}
void StartDespawn(entt::entity e,bool ore){if(ore)lifetime::StartOre(e);else lifetime::StartIdle(e);}
void DespawnRun(int delay){const auto pulse=ecs::MapWorld::instance().Activities().Pulse()+delay;despawnHeart.pulse=pulse;ecs::UpdateMapActivities(pulse);}
void DespawnChecks(CHARACTER_MANAGER& manager){
    auto& activities=ecs::MapWorld::instance().Activities();
    for(bool ore:{false,true}){
        const int delay=25*(ore?900:300);
        const auto actor=[&]{const auto e=Actor(manager,100,false);g_registry.get<ActorData>(e).race=20047;g_registry.get<ecs::RaceState>(e).baseRace=20047;return e;};
        Reset(manager);auto e=actor();StartDespawn(e,ore);const auto timer=DespawnTimer(e,ore);
        Check(bool(timer)&&activities.Valid(timer),"native ECS despawn did not arm");StartDespawn(e,ore);
        Check(DespawnTimer(e,ore)==timer&&activities.Size()==1,"ECS despawn start duplicated/reset timer");
        onDestroy=[&](entt::entity current){Check(!DespawnTimer(current,ore),"ECS lifetime not detached before manager destruction");manager.DestroyCharacter(current);};
        DespawnRun(delay-1);Check(g_registry.valid(e)&&destroys==0,"native despawn cadence shortened");DespawnRun(1);
        Check(!g_registry.valid(e)&&!activities.Valid(timer)&&destroys==1&&manager.FindEntity(100)==entt::null,"native ECS despawn did not retire through real manager");

        Reset(manager);e=actor();StartDespawn(e,ore);const auto recycledTask=DespawnTimer(e,ore);manager.DestroyCharacter(e);const auto replacement=actor();
        Check(replacement!=e&&entt::to_entity(replacement)==entt::to_entity(e),"fixture did not recycle generation");DespawnRun(delay);
        Check(g_registry.valid(replacement)&&destroys==1&&!activities.Valid(recycledTask),"old ECS timer retired recycled character");

        Reset(manager);e=actor();StartDespawn(e,ore);const auto old=DespawnTimer(e,ore);DespawnRun(1);
        g_registry.get<lifetime::State>(e).slots[size_t(DespawnKind(ore))].task={};StartDespawn(e,ore);const auto newer=DespawnTimer(e,ore);
        Check(newer&&newer!=old,"replacement lifetime did not get a fresh task");DespawnRun(delay-1);
        Check(!activities.Valid(old)&&DespawnTimer(e,ore)==newer&&g_registry.valid(e),"stale ECS callback cleared replacement slot");
        activities.Cancel(newer);DespawnRun(1);Check(g_registry.valid(e)&&destroys==0,"cancelled/superseded lifetime destroyed character");

        for(bool removeSlot:{false,true}){
            Reset(manager);e=actor();StartDespawn(e,ore);const auto removed=DespawnTimer(e,ore);
            if(removeSlot)g_registry.remove<lifetime::State>(e);else g_registry.remove<ecs::TagMonster>(e);
            DespawnRun(delay);Check(g_registry.valid(e)&&!DespawnTimer(e,ore)&&!activities.Valid(removed),"removed/untyped ECS lifetime owner was recreated/retired");
        }
        for(int action=0;action<3;++action){
            Reset(manager);e=actor();
            struct Observer{std::function<void(entt::registry&,entt::entity)> fn;void Run(entt::registry& reg,entt::entity current){fn(reg,current);}} observer{[&](entt::registry& reg,entt::entity current){
                if(action==0)manager.DestroyCharacter(current);if(action==1)reg.remove<lifetime::State>(current);if(action==2)StartDespawn(current,ore);
            }};
            {entt::scoped_connection connection=g_registry.on_construct<lifetime::State>().connect<&Observer::Run>(observer);StartDespawn(e,ore);}
            Check(activities.Size()==(action==2?1u:0u),"ECS construction callback produced invalid/duplicate lifetime");
        }
    }
    Reset(manager);auto e=Actor(manager,110,false),enemy=Actor(manager,111);g_registry.emplace<ecs::CombatTarget>(e).target=enemy;
    StartDespawn(e,false);const auto retry=DespawnTimer(e,false);DespawnRun(7500);
    Check(g_registry.valid(e)&&DespawnTimer(e,false)==retry,"fighting character did not postpone ECS despawn");
    g_registry.remove<ecs::CombatTarget>(e);DespawnRun(7499);Check(g_registry.valid(e),"idle retry expired early");DespawnRun(1);
    Check(!g_registry.valid(e),"idle character was not retired on ECS retry");

    for(int action=0;action<4;++action){
        Reset(manager);e=Actor(manager,120,false);StartDespawn(e,false);const auto timer=DespawnTimer(e,false);ecs::activity::Handle newer;
        onVictim=[&](entt::entity current){onVictim={};if(action==0)manager.DestroyCharacter(current);if(action==1)g_registry.remove<lifetime::State>(current);
            if(action==2){lifetime::Stop(current,lifetime::Kind::Idle);StartDespawn(current,false);newer=DespawnTimer(current,false);}
            if(action==3)throw std::runtime_error("injected victim lookup failure");};
        bool caught{};try{DespawnRun(7500);}catch(const std::runtime_error&){caught=true;}
        Check(!activities.Valid(timer)&&destroys==(action==0?1:0),"victim callback caused stale/double ECS destruction");
        if(action==2)Check(DespawnTimer(e,false)==newer,"victim callback replacement was cleared");
        if(action==3)Check(caught&&!DespawnTimer(e,false),"throwing lookup stranded ECS lifetime");
    }
    Reset(manager);e=Actor(manager,130,false);StartDespawn(e,true);Check(!DespawnTimer(e,true),"non-ore started ore lifetime");
    g_registry.get<ActorData>(e).race=20047;g_registry.get<ecs::RaceState>(e).baseRace=20047;StartDespawn(e,true);
    g_registry.get<ActorData>(e).race=0;g_registry.get<ecs::RaceState>(e).baseRace=0;DespawnRun(22500);
    Check(g_registry.valid(e)&&!DespawnTimer(e,true),"changed prototype retired by old ore lifetime");
    Reset(manager);e=g_registry.create();StartDespawn(e,false);StartDespawn(e,true);StartDespawn(entt::null,false);
    Check(activities.Size()==0&&ecs::timers::Count()==0,"invalid entity gained a timer");
}
int managerTimerTicks = 0;
int64_t UnexpectedRetiredTimer(const ct::Snapshot& task) {
    ++managerTimerTicks;
    Check(g_registry.valid(task.actor), "manager timer dispatch used a stale actor");
    return 0;
}
void CharacterTimerRetirement(CHARACTER_MANAGER& manager) {
    Reset(manager); managerTimerTicks = 0;
    const auto actor = Actor(manager, 170);
    std::array<ct::Snapshot, 3> tasks;
    size_t i = 0;
    for (const auto kind : {ct::Kind::Recovery, ct::Kind::Death, ct::Kind::Stun}) {
        Check(ct::Schedule(actor, kind, 25, UnexpectedRetiredTimer), "manager fixture could not arm a character deadline");
        tasks[i++] = *ct::Read(actor, kind);
    }
    const auto deadline = ct::Deadline(25);
    manager.DestroyCharacter(actor);
    Check(!g_registry.valid(actor) && ct::Size() == 0, "manager teardown retained character timer ownership");
    const auto replacement = Actor(manager, 171);
    Check(replacement != actor && entt::to_entity(replacement) == entt::to_entity(actor), "manager fixture did not recycle actor generation");
    for (const auto& task : tasks) Check(!ct::Current(task), "manager teardown left a readable old task");
    despawnHeart.pulse = static_cast<int>(deadline); ct::Update(deadline);
    Check(managerTimerTicks == 0 && g_registry.valid(replacement), "old deadline reached the manager's replacement actor");
    Reset(manager);
}
}
int main() {
    try {
        ecs::MapWorld world;
        ecs::map::SectorBinding binding{ecs::map::SectorPackageAt(0,0),nullptr};
        Check(bool(world.MapRuntime().Publish(1,1,{0,0,6400,6400,50},std::span(&binding,1))),"manager fixture map publication failed");
        CHARACTER_MANAGER manager;

        CShutdownManager shutdown;
        DespawnChecks(manager); LookupChecks(manager); DestroyChecks(manager); ShutdownChecks(manager); SaveChecks(manager); UpdateChecks(manager);
        CharacterTimerRetirement(manager);
        Reset(manager);
        std::cout << "Character manager checks passed: " << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

// This fixture has no active soul strike or store-catalog session.
bool DeferTypedSoulDestroy(entt::entity) { return false; }
void SendTypedItemShopCatalog(entt::entity) {}
