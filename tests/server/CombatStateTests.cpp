#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/entity/char.h"
#include "../../SRC/Server/GameServer/core/config.h"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/components/combat_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/status_components.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/services/CharacterTimerService.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SkillSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/NetworkSyncSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include <Core/Logging.hpp>
#include <functional>
#include <iostream>
#include <limits>
#include "../../SRC/Server/GameServer/ecs/components/character_runtime_components.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include <stdexcept>
#include "../../SRC/Server/GameServer/ecs/systems/ViewSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/AffectSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/QuestSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MountSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SessionSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWaveService.hpp"
#include "../../SRC/Server/GameServer/ecs/components/dirty_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/movement_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/vital_components.hpp"
#include "../../SRC/Server/GameServer/ecs/CharacterAccessors.hpp"
#include "../../SRC/Server/GameServer/ecs/AIHelpers.hpp"
#include "../../SRC/Server/GameServer/ecs/SpatialHelpers.hpp"
#include "../../SRC/Server/GameServer/ecs/events.hpp"
#include "../../SRC/Server/GameServer/ecs/EventDispatcher.hpp"
#include "../../SRC/Server/GameServer/story/CaravanQuestSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/EntityFactory.hpp"
#include "../../SRC/Server/GameServer/ecs/EntityInvariants.hpp"
#include "../../SRC/Server/GameServer/ecs/NetworkService.hpp"
#include "../../SRC/Server/GameServer/ecs/VIDRegistry.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerItemActions.hpp"
#include "../../SRC/Server/GameServer/core/utils.h"
#include "../../SRC/Server/GameServer/core/constants.h"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/network/desc_manager.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/item/ItemCatalogRuntime.hpp"
#include "../../SRC/Server/GameServer/item/TypedDrops.hpp"
#include "../../SRC/Server/GameServer/item/TypedBooks.hpp"
#include "../../SRC/Server/GameServer/item/TypedRecovery.hpp"
#include "../../SRC/Server/GameServer/item/TypedFieldGathering.hpp"
#include "../../SRC/Server/GameServer/dungeon/LostCastleDungeon.h"
#include "../../SRC/Server/GameServer/warrior/WarriorSkillSystem.hpp"
#include "../../SRC/Server/GameServer/item/TypedEquipment.hpp"
#include "../../SRC/Server/GameServer/entity/mob_manager.h"
#include "../../SRC/Server/GameServer/combat/battle.h"
#include "../../SRC/Server/GameServer/combat/pvp.h"
#include "../../SRC/Server/GameServer/combat/skill.h"
#include "../../SRC/Server/GameServer/world/start_position.h"
#include "../../SRC/Server/GameServer/core/profiler.h"
#include "../../SRC/Server/GameServer/command/cmd.h"
#include "../../SRC/Server/GameServer/dungeon/dungeon.h"
#include "../../SRC/Server/GameServer/core/log.h"
#include "../../SRC/Server/GameServer/social/priv_manager.h"
#include "../../SRC/Server/GameServer/network/db.h"
#include "../../SRC/Server/GameServer/core/vector.h"
#include "../../SRC/Server/GameServer/social/marriage.h"
#include "../../SRC/Server/GameServer/world/arena.h"
#include "../../SRC/Server/GameServer/world/regen.h"
#include "../../SRC/Server/GameServer/core/dev_log.h"
#include "../../SRC/Server/GameServer/entity/ani.h"
#include "../../SRC/Server/GameServer/world/BattleArena.h"
#include "../../SRC/Server/GameServer/core/packet.h"
#include "../../SRC/Server/GameServer/social/party.h"
#include "../../SRC/Server/GameServer/combat/affect.h"
#include "../../SRC/Server/GameServer/guild/guild.h"
#include "../../SRC/Server/GameServer/guild/guild_manager.h"
#include "../../SRC/Server/GameServer/quest/questmanager.h"
#include "../../SRC/Server/GameServer/quest/questlua.h"
#include "../../SRC/Server/GameServer/dungeon/OrcsDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/TritonTempleDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/ValentineDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/RuneDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/PyramidDungeonRazor93.h"
#include "../../SRC/Server/GameServer/dungeon/NightmareDungeonRazor93.h"
#include "../../SRC/Server/GameServer/dungeon/Halloween2022Dungeon.h"
#include "../../SRC/Server/GameServer/dungeon/VikingDungeon.h"
#include "../../SRC/Server/GameServer/dungeon/EasterDungeon.h"

entt::registry g_registry;
entt::dispatcher g_dispatcher;
// These isolated combat actors do not own a persisted recovery schedule.
void NotifyTypedRecoveryDeath(entt::entity) {}
void RefreshTypedEquipment(entt::entity) {} // this harness supplies the derived stat snapshot directly
void AwardTypedGrowthPetMobExperience(entt::entity, entt::entity, int) {} // growth progression has its own lifecycle suite
// This isolated combat world has no active story encounters. The story rule
// suites cover their admission; keep the external encounter boundary explicit.
bool CaravanQuest::AllowCombat(entt::entity, entt::entity) { return true; }
void CaravanQuest::OnDeath(entt::entity, entt::entity) {}
// Out-of-line keys emit RTTI for the service doubles on Clang/ELF too.
// None of these services is constructed or connected by this fixture.
CMobManager::CMobManager() = default;
CMobManager::~CMobManager() = default;
ecs::MapWorld::~MapWorld() = default;
marriage::CManager::~CManager() = default;
DBManager::~DBManager() = default;
CPVPManager::~CPVPManager() = default;
quest::CQuestManager::~CQuestManager() = default;
CGuildManager::~CGuildManager() = default;
LogManager::~LogManager() = default;
CSkillManager::~CSkillManager() = default;
CAsyncSQL::~CAsyncSQL() = default;
CSemaphore::~CSemaphore() = default;
quest::NPC::~NPC() = default;
const TMobRankStat MobRankStats[MOB_RANK_MAX_NUM] {};
const uint32_t party_exp_distribute_table[PLAYER_EXP_TABLE_MAX + 1] {};
const int* aiPercentByDeltaLev = nullptr;
const int* aiPercentByDeltaLevForBoss = nullptr;
const int aiExpLossPercents[PLAYER_EXP_TABLE_MAX + 1] {};
int test_server = 0, g_bItemCountLimit = 0;
uint8_t g_bChannel = 1;
bool g_bSkillDisable = false;
int passes_per_sec = 25;
namespace C = CombatSystem;
namespace ct = ecs::character_timers;
namespace {
HEART timerHeart {};
int64_t timerPulseBase{};
struct TimerProbe {};
bool timerContext = false, timerReviver = false;
int timerDestroys = 0, timerReencodes = 0, timerDeathNotices = 0, timerStunNotices = 0, timerStunPackets = 0;
std::function<void(entt::entity)> onTimerDeath, onTimerStun;
std::function<void(entt::entity, int)> onTimerStage;
struct BattleFixture {
    std::array<int64_t, 256> points {};
    int level {90}, x {0}, y {0}, map {2};
    uint8_t job {JOB_WARRIOR}, skillGroup {0};
    uint32_t lastMove {0};
    int hp {500}, maxHP {1000}, sp {0}, maxSP {1000};
    uint32_t race {0};
    uint32_t exp {0};
    entt::entity weapon {entt::null};
    bool riding {false};
};
struct WeaponFixture {
    uint8_t type {ITEM_WEAPON}, subtype {WEAPON_SWORD};
    std::array<int, 6> values {0, 0, 0, 10, 10, 2};
};
struct FollowFixture { int acceptedMoves {0}, movePackets {0}; };
bool followGeometry = false;
int poisonCalls = 0, bleedingCalls = 0, affectCalls = 0;
std::function<void(entt::entity)> onPoison, onAffect;
int checks = 0, computes = 0, packets = 0;
// Registered targets and recorded view packets, for the fly-targeting checks.
// A VID nobody registered resolves to entt::null, which is what the manager
// answers for a target that has gone.
std::map<uint32_t, entt::entity> vids;
int viewPackets = 0, spChanges = 0;
uint8_t lastFlyType = 0;
std::function<void()> onFly;
bool canMove = false;
uint32_t tick = 1000;
bool guild = false;
std::function<void(entt::entity)> onCompute, onPacket;
// The mob prototypes the fixture's CMobManager lookup answers. A vnum outside
// this table is an unexpected service call.
std::map<uint32_t, const CMob*> mobProtoTable;
void Check(bool condition, const char* why) { ++checks; if (!condition) throw std::runtime_error(why); }
entt::entity Actor() {
    auto e = g_registry.create();
    g_registry.emplace<ecs::TagPC>(e);
    g_registry.emplace<ecs::CombatStats>(e);
    g_registry.emplace<BattleFixture>(e);
    g_registry.emplace<ecs::CharacterRuntimeFlagsComponent>(e).position = POS_STANDING;
    // EntityFactory gives every character one of these; the fly-targeting
    // checks read it, and get<> on a missing component is undefined.
    g_registry.emplace<ecs::FlyTargets>(e);
    return e;
}
void Reset() {
    onTimerDeath = onTimerStun = {}; onTimerStage = {};
    ct::Clear(); timerPulseBase = ct::Pulse(); timerHeart.pulse = static_cast<int>(timerPulseBase);
    timerHeart.passes_per_sec = 25; timerContext = timerReviver = false;
    timerDestroys = timerReencodes = timerDeathNotices = timerStunNotices = timerStunPackets = 0;
    g_registry.clear(); computes = packets = 0; tick = 1000; guild = false;
    onCompute = onPacket = {}; passes_per_sec = 25;
    onPoison = onAffect = {}; poisonCalls = bleedingCalls = affectCalls = 0;
    vids.clear(); viewPackets = spChanges = 0; lastFlyType = 0; onFly = {}; canMove = false;
    mobProtoTable.clear(); followGeometry = false;
}
void AssertActor(entt::entity e) {
    Check(g_registry.valid(e) && g_registry.any_of<ecs::TagPC, ecs::TagNPC, ecs::TagMonster, ecs::TagStone>(e), "stale/non-character service call");
}
void TimerStage(entt::entity e, int stage) {
    AssertActor(e); Check(timerContext && g_registry.all_of<TimerProbe>(e), "timer callback reached an unrelated combat actor");
    if (onTimerStage) { const auto callback = onTimerStage; callback(e, stage); }
}
}
LPHEART thecore_heart = &timerHeart;
int64_t thecore_pulse() { return timerContext ? timerHeart.pulse : static_cast<int>(tick); }
std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("combat-state"); return logger;
}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger() { return logging::GetLogger(); }
namespace ecs::PlayerRuntime {
std::string_view GetName(entt::entity e) { AssertActor(e); return "entity-only"; }
uint32_t GetPlayerID(entt::entity e) { AssertActor(e); return 7; }
}
namespace ecs::SocialSystem {
CGuild* GetGuild(entt::entity e) {
    AssertActor(e);
    // Opaque presence token only; the tested path must never dereference it.
    return guild ? reinterpret_cast<CGuild*>(&guild) : nullptr;
}
}
void ecs::PointSystem::Compute(entt::entity e) {
    AssertActor(e); ++computes;
    const auto callback = onCompute; if (callback) callback(e);
}
void NetworkSyncSystem::UpdatePacket(entt::entity e) {
    AssertActor(e); ++packets;
    const auto callback = onPacket; if (callback) callback(e);
}

namespace {
void AlignmentChecks() {
    Reset(); const auto e = Actor();
    static constexpr uint32_t ceilings[] {4999,14999,19999,29999,49999,74999,99999,124999,174999,249999,
        499999,749999,999999,1499999,2499999,2999999,3499999,3999999,4499999,4999999};
    for (uint8_t grade = 0; grade < std::size(ceilings); ++grade) {
        const uint32_t last = ceilings[grade] * 10 + 9;
        C::UpdateAlignment(e, static_cast<int64_t>(last) - C::GetRealAlignment(e));
        Check(C::GetAlignmentGrade(e) == grade, "tier inclusive upper boundary");
        C::UpdateAlignment(e, 1);
        Check(C::GetAlignmentGrade(e) == grade + 1, "tier next boundary");
    }
    Check(C::GetRealAlignment(e) == C::MAX_ALIGNMENT, "top tier maximum");
    C::UpdateAlignment(e, std::numeric_limits<int64_t>::max());
    Check(C::GetRealAlignment(e) == C::MAX_ALIGNMENT, "positive delta overflow");
    C::UpdateAlignment(e, std::numeric_limits<int64_t>::min());
    Check(C::GetRealAlignment(e) == 0 && C::GetAlignment(e) == 0, "negative delta wrapped to maximum");
    for (const int64_t start : {0, 1, 49999, 50000, 49999999, 50000000}) {
        for (const int64_t delta : {-50000001, -50000, -1, 0, 1, 50000, 50000001}) {
            C::UpdateAlignment(e, start - C::GetRealAlignment(e));
            C::UpdateAlignment(e, delta);
            Check(C::GetRealAlignment(e) == std::clamp<int64_t>(start + delta, 0, C::MAX_ALIGNMENT), "signed delta/clamp mismatch");
            Check(C::GetRealAlignment(e) == C::GetAlignment(e), "alignment mirror drift");
        }
    }
    Reset(); const auto fine = Actor();
    C::UpdateAlignment(fine, 1);
    Check(computes == 0 && packets == 0, "sub-display change published");
    C::UpdateAlignment(fine, 9);
    Check(computes == 0 && packets == 1, "same-grade change recomputed");
    C::UpdateAlignment(fine, 0);
    Check(packets == 1, "no-op update published");
    C::UpdateAlignment(fine, 49990);
    Check(computes == 1 && packets == 2, "grade change did not compute/publish");
    g_registry.get<ecs::CombatStats>(fine).realAlignment = UINT32_MAX;
    C::UpdateAlignment(fine, 0);
    Check(C::GetRealAlignment(fine) == C::MAX_ALIGNMENT, "corrupt stored alignment not normalized");
}
void CallbackChecks() {
    Reset(); const auto e = Actor();
    onCompute = [&](entt::entity current) {
        Check(C::GetRealAlignment(current) == 50000, "callback saw uncommitted alignment");
        onCompute = {}; C::UpdateAlignment(current, -50000);
    };
    C::UpdateAlignment(e, 50000);
    Check(C::GetRealAlignment(e) == 0 && computes == 2 && packets == 1, "obsolete outer publication");
    Reset(); const auto aba = Actor();
    onCompute = [&](entt::entity current) {
        onCompute = {}; C::UpdateAlignment(current, -50000); C::UpdateAlignment(current, 50000);
    };
    C::UpdateAlignment(aba, 50000);
    Check(C::GetRealAlignment(aba) == 50000 && computes == 3 && packets == 2, "ABA update republished");
    Reset(); const auto old = Actor(); entt::entity replacement = entt::null;
    onCompute = [&](entt::entity current) { g_registry.destroy(current); replacement = Actor(); };
    C::UpdateAlignment(old, 50000);
    Check(replacement != old && C::GetRealAlignment(replacement) == 0 && packets == 0, "recycled alignment owner touched");
    for (bool killer : {false, true}) {
        Reset(); const auto actor = Actor(); replacement = entt::null;
        onPacket = [&](entt::entity current) { g_registry.destroy(current); replacement = Actor(); };
        if (killer) C::SetKillerMode(actor, true); else C::SetPKMode(actor, PK_MODE_FREE);
        Check(replacement != entt::null && replacement != actor && !C::IsKillerMode(replacement) &&
            C::GetPKMode(replacement) == PK_MODE_PEACE, "packet callback mutated replacement");
    }
}
void ModeChecks() {
    for (const uint32_t start : {1000u, static_cast<uint32_t>(INT_MAX) - 100u, UINT32_MAX - 100u}) {
        Reset(); const auto e = Actor(); tick = start;
        C::SetKillerMode(e, true);
        Check(C::IsKillerMode(e) && packets == 1, "killer mode not enabled");
        tick += 100; C::SetKillerMode(e, true);
        Check(packets == 1 && g_registry.get<ecs::CombatStats>(e).killerModePulse == start, "same state extended timer");
        tick = start + 749; C::UpdateKillerMode(e); Check(C::IsKillerMode(e), "early killer expiry");
        tick = start + 750; C::UpdateKillerMode(e);
        Check(!C::IsKillerMode(e) && packets == 2, "killer timeout/wrap failed");
        C::UpdateKillerMode(e); Check(packets == 2, "inactive killer republished");
    }
    Reset(); const auto e = Actor();
    C::SetPKMode(e, PK_MODE_MAX_NUM); Check(packets == 0, "invalid PK mode published");
    C::SetPKMode(e, PK_MODE_GUILD);
    Check(C::GetPKMode(e) == PK_MODE_FREE && packets == 1, "guild-less mode not normalized");
    C::SetPKMode(e, PK_MODE_GUILD); Check(packets == 1, "normalized no-op published");
    guild = true; C::SetPKMode(e, PK_MODE_GUILD);
    Check(C::GetPKMode(e) == PK_MODE_GUILD && packets == 2, "guild mode rejected");
    guild = false; C::SetPKMode(e, PK_MODE_GUILD);
    Check(C::GetPKMode(e) == PK_MODE_FREE && packets == 3, "guild departure skipped normalization");
}
void MultiplierAndValidityChecks() {
    for (int kind = 0; kind < 3; ++kind) {
        Reset(); const auto creature = Actor(); g_registry.remove<ecs::TagPC>(creature);
        if (kind == 0) g_registry.emplace<ecs::TagNPC>(creature);
        if (kind == 1) g_registry.emplace<ecs::TagMonster>(creature);
        if (kind == 2) g_registry.emplace<ecs::TagStone>(creature);
        g_registry.remove<ecs::CombatStats>(creature);
        Check(C::GetAttackMultiplier(creature) == 1 && C::GetDamageMultiplier(creature) == 1, "missing component defaults");
        C::SetAttackMultiplier(creature, 3); C::SetDamageMultiplier(creature, 0.25f);
        C::UpdateAlignment(creature, 50000); C::SetKillerMode(creature, true);
        Check(C::GetAttackMultiplier(creature) == 3 && C::GetDamageMultiplier(creature) == 0.25f &&
            C::GetRealAlignment(creature) == 50000 && C::IsKillerMode(creature), "non-PC state migration failed");
    }
    Reset(); const auto e = Actor();
    Check(C::GetAttackMultiplier(e) == 1 && C::GetDamageMultiplier(e) == 1, "default multipliers");
    C::SetAttackMultiplier(e, 2.5f); C::SetDamageMultiplier(e, 0.5f);
    Check(C::GetAttackMultiplier(e) == 2.5f && C::GetDamageMultiplier(e) == 0.5f, "entity-only multiplier write");
    for (const float invalid : {-1.f, std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        C::SetAttackMultiplier(e, invalid); C::SetDamageMultiplier(e, invalid);
        Check(C::GetAttackMultiplier(e) == 2.5f && C::GetDamageMultiplier(e) == 0.5f, "invalid multiplier accepted");
    }
    C::SetAttackMultiplier(e, 0); C::SetDamageMultiplier(e, 0);
    Check(C::GetAttackMultiplier(e) == 0 && C::GetDamageMultiplier(e) == 0, "zero multiplier rejected");
    g_registry.destroy(e); const auto replacement = Actor(); const auto nonCharacter = g_registry.create();
    for (const auto invalid : {e, entt::entity(entt::null), nonCharacter}) {
        C::UpdateAlignment(invalid, 123); C::SetPKMode(invalid, PK_MODE_FREE);
        C::SetKillerMode(invalid, true); C::UpdateKillerMode(invalid);
        C::SetAttackMultiplier(invalid, 9); C::SetDamageMultiplier(invalid, 9);
        Check(C::GetRealAlignment(invalid) == 0 && C::GetAlignment(invalid) == 0 &&
            C::GetPKMode(invalid) == PK_MODE_PROTECT && !C::IsKillerMode(invalid) &&
            C::GetAttackMultiplier(invalid) == 1 && C::GetDamageMultiplier(invalid) == 1, "invalid owner state");
    }
    Check(!g_registry.any_of<ecs::CombatStats, ecs::StatusFlags>(nonCharacter) &&
        C::GetAttackMultiplier(replacement) == 1 && C::GetRealAlignment(replacement) == 0 && packets == 0, "invalid write attached state");
}
}
// Unrelated leaves from the complete combat translation unit are fail-fast
// doubles. No combat, loot, DB, quest, CHARACTER or item allocation is allowed.
[[noreturn]] void UnexpectedService(const char* service) { throw std::runtime_error(service); }
// Spatial traversal is outside this combat fixture; SpatialLifecycleTests
// exercises the real native index and callback dispatch.

uint8_t SkillSystem::GetSkillGroup(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).skillGroup; }
int MAX(int a,int b) { return std::max(a,b); }
int MIN(int a,int b) { return std::min(a,b); }
int MINMAX(int a,int b,int c) { return std::clamp(b,a,c); }
int number_ex(int a,int b,char const *,int) { Check(a <= b, "reversed random range"); return a; }
unsigned int get_dword_time(void) { return tick; }
void intrusive_ptr_add_ref(event *) { UnexpectedService(__func__); }
void intrusive_ptr_release(event *) { UnexpectedService(__func__); }
boost::intrusive_ptr<event> event_create_ex(int (*)(boost::intrusive_ptr<event>,int),event_info_data *,int) { UnexpectedService(__func__); }
void ecs::ChatSystem::Send(entt::entity,unsigned char,char const *,...) { UnexpectedService(__func__); }
void ecs::ChatSystem::SendNew(entt::entity,unsigned char,unsigned int,char const *,...) { UnexpectedService(__func__); }
void ecs::ViewSystem::ViewReencode(entt::entity e) {
    if (!timerContext) UnexpectedService(__func__);
    ++timerReencodes; TimerStage(e, 6);
}
void ecs::ViewSystem::PacketView(entt::entity e,void const* data,int size,entt::entity) {
    ++viewPackets;
    if (timerContext && size == sizeof(TPacketGCStun) && *static_cast<const uint8_t*>(data) == HEADER_GC_STUN) {
        ++timerStunPackets; TimerStage(e, 2);
    }
    if (size == sizeof(TPacketGCCreateFly) && *static_cast<const uint8_t*>(data) == HEADER_GC_CREATE_FLY) {
        AssertActor(e); lastFlyType = static_cast<const TPacketGCCreateFly*>(data)->bType;
        if (onFly) { auto fn = onFly; fn(); }
    }
}
DESC * ecs::PlayerRuntime::GetDesc(entt::entity e) {
    if (!timerContext) UnexpectedService(__func__);
    AssertActor(e); return nullptr;
}
unsigned char ecs::PlayerRuntime::GetEmpire(entt::entity) { UnexpectedService(__func__); }
unsigned int ecs::PlayerRuntime::GetPacketVID(entt::entity e) {
    for (const auto& [vid, entity] : vids) if (entity == e) return vid;
    UnexpectedService(__func__);
}
unsigned int ecs::PlayerRuntime::GetRaceNum(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).race; }
bool ecs::PlayerRuntime::IsRaceFlag(entt::entity e,unsigned int) { AssertActor(e); return false; }
uint64_t ecs::PlayerRuntime::GetHP(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).hp; }
int ecs::PlayerRuntime::GetHPPct(entt::entity) { UnexpectedService(__func__); }
unsigned int ecs::PlayerRuntime::GetAIFlag(entt::entity e) {
    if (!g_registry.all_of<FollowFixture>(e)) UnexpectedService(__func__);
    return 0;
}
unsigned char ecs::PlayerRuntime::GetJob(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).job; }
int ecs::PlayerRuntime::GetMapIndex(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).map; }
int ecs::PlayerRuntime::GetX(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).x; }
int ecs::PlayerRuntime::GetY(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).y; }
bool ecs::PlayerRuntime::IsValid(entt::entity e) { return ecs::Invariants::HasAnyTypeTag(g_registry,e); }
bool ecs::PlayerRuntime::IsPC(entt::entity e) { return IsValid(e) && g_registry.all_of<ecs::TagPC>(e); }
// Anything but a player, as the production answer is now.
bool ecs::PlayerRuntime::IsNPC(entt::entity e) { return IsValid(e) && g_registry.any_of<ecs::TagNPC, ecs::TagMonster, ecs::TagStone>(e); }
bool ecs::PlayerRuntime::IsGuardNPC(entt::entity) { UnexpectedService(__func__); }
boost::intrusive_ptr<event> ecs::PlayerRuntime::GetCharEvent(entt::entity,ecs::PlayerRuntime::CharEvent) { UnexpectedService(__func__); }
void ecs::PlayerRuntime::SetCharEvent(entt::entity,ecs::PlayerRuntime::CharEvent,boost::intrusive_ptr<event>) { UnexpectedService(__func__); }
void ecs::PlayerRuntime::CancelCharEvent(entt::entity,ecs::PlayerRuntime::CharEvent) { UnexpectedService(__func__); }
void ecs::PlayerRuntime::SetPosition(entt::entity e,int p) {
    AssertActor(e);
    if (timerContext && p == POS_STANDING) {
        // Model the standing cleanup leaf, including its ordinary timer
        // cancellation. A consumed death callback must remain current here.
        g_registry.remove<ecs::DeadTag, ecs::StunTag>(e);
        if (auto* status = g_registry.try_get<ecs::StatusFlags>(e)) status->isDead = status->isStunned = false;
        g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).instantFlag &= ~INSTANT_FLAG_STUN;
        ct::Cancel(e, ct::Kind::Death); ct::Cancel(e, ct::Kind::Stun);
    }
    g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position = p;
    if (timerContext) TimerStage(e, 4);
}
void ecs::PlayerRuntime::StartRecoveryEvent(entt::entity) { UnexpectedService(__func__); }
bool ecs::PlayerRuntime::IsStone(entt::entity) { UnexpectedService(__func__); }
bool ecs::PlayerRuntime::IsMonster(entt::entity e) { return IsValid(e) && g_registry.all_of<ecs::TagMonster>(e); }
unsigned char ecs::PlayerRuntime::GetCharType(entt::entity e) {
    if (!timerContext) UnexpectedService(__func__);
    AssertActor(e); return g_registry.get<ecs::CharacterType>(e).value;
}
unsigned char ecs::PlayerRuntime::GetMobRank(entt::entity) { UnexpectedService(__func__); }
bool ecs::PlayerRuntime::SetQuestNPC(entt::entity,entt::entity) { UnexpectedService(__func__); }
int64_t ecs::PlayerRuntime::GetRankPoints(entt::entity,int) { UnexpectedService(__func__); }
bool ecs::PlayerRuntime::SetRankPoints(entt::entity,int,int64_t) { UnexpectedService(__func__); }
void SendAffectAddPacket(DESC *,CAffect *) { UnexpectedService(__func__); }
bool AffectSystem::IsImmune(entt::entity e,unsigned int) { AssertActor(e); return false; }
CAffect * AffectSystem::FindAffect(entt::entity,unsigned int,unsigned char) { UnexpectedService(__func__); }
std::vector<AffectSlot> AffectSystem::Snapshot(entt::entity) {
    UnexpectedService(__func__);
}
bool AffectSystem::IsAffectFlag(entt::entity e,unsigned int) { AssertActor(e); return false; }
bool AffectSystem::AddAffect(entt::entity e,unsigned int,unsigned char,double,unsigned int,int,int,bool,bool) { AssertActor(e); ++affectCalls; const auto callback=onAffect; if(callback) callback(e); return true; }
bool AffectSystem::RemoveAffect(entt::entity,unsigned int) { UnexpectedService(__func__); }
bool AffectSystem::IsPolymorphed(entt::entity e) { AssertActor(e);const auto* p=g_registry.try_get<ecs::TypedPolymorphProjection>(e);return p && p->race; }
int64_t ecs::PointSystem::Get(entt::entity e,unsigned char p) { AssertActor(e); return g_registry.get<BattleFixture>(e).points[p]; }
uint64_t ecs::PointSystem::GetMaxHP(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).maxHP; }
uint64_t ecs::PointSystem::GetMaxSP(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).maxSP; }
int ecs::PointSystem::GetLevel(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).level; }
void ecs::PointSystem::Change(entt::entity e,unsigned char point,int64_t amount,bool,bool,bool) {
    AssertActor(e); Check(point == POINT_SP, "unexpected point change");
    auto& data = g_registry.get<BattleFixture>(e); ++spChanges;
    data.sp = static_cast<int32_t>(std::clamp<int64_t>(int64_t(data.sp) + amount, 0, data.maxSP));
}
entt::entity ecs::SocialSystem::GetParty(entt::entity) { return entt::null; }
entt::entity ecs::SocialSystem::GetPartyLeader(entt::entity e) {
    if (!g_registry.all_of<FollowFixture>(e)) UnexpectedService(__func__);
    return entt::null;
}
int64_t ecs::QuestSystem::GetFlag(entt::entity,std::string_view) { UnexpectedService(__func__); }
void ecs::QuestSystem::SetFlag(entt::entity,std::string_view,int64_t) { UnexpectedService(__func__); }
bool NetworkSyncSystem::SetSyncOwner(entt::entity,entt::entity,bool) { UnexpectedService(__func__); }
void NetworkSyncSystem::ClearSync(entt::entity) { UnexpectedService(__func__); }
void NetworkSyncSystem::BroadcastSyncPacket(entt::registry &,entt::entity) { UnexpectedService(__func__); }
void NetworkSyncSystem::BroadcastEffect(entt::registry &,entt::entity,unsigned char) { UnexpectedService(__func__); }
double CPoly::Eval(void) { UnexpectedService(__func__); }
void CSkillProto::SetPointVar(std::string_view,double) { UnexpectedService(__func__); }
void SkillSystem::SetSkillMainTarget(entt::entity,uint32_t,entt::entity) { UnexpectedService(__func__); }
CSkillProto * CSkillManager::Get(unsigned int) { UnexpectedService(__func__); }
bool CGuild::UnderWar(unsigned int) { UnexpectedService(__func__); }
unsigned int CGuild::UnderAnyWar(unsigned char) { UnexpectedService(__func__); }
void BroadcastNotice(char const *,bool) { UnexpectedService(__func__); }
void CloseTypedCraft(entt::entity) { UnexpectedService(__func__); }
bool AttrTransfer_is_open(entt::entity) { UnexpectedService(__func__); }
void AttrTransfer_close(entt::entity) { UnexpectedService(__func__); }
unsigned char ecs::PlayerRuntime::GetGMLevel(entt::entity) { UnexpectedService(__func__); }
unsigned int ecs::PlayerRuntime::GetNextExp(entt::entity) { UnexpectedService(__func__); }
bool ecs::PointSystem::Set(entt::entity,unsigned char,int64_t) { UnexpectedService(__func__); }
double ecs::PointSystem::GetLimitPoint(entt::entity, unsigned char) { UnexpectedService(__func__); }
bool ecs::SocialSystem::HasReviverInParty(entt::entity e) {
    if (!timerContext) UnexpectedService(__func__);
    TimerStage(e, 3); return timerReviver;
}
bool MountSystem::IsHorseRiding(entt::entity) { UnexpectedService(__func__); }
bool MountSystem::StopRiding(entt::entity) { UnexpectedService(__func__); }
uint32_t MountSystem::GetMountVnum(entt::entity) { UnexpectedService(__func__); }
void MountSystem::SetMountVnum(entt::entity,uint32_t) { UnexpectedService(__func__); }
bool ecs::SessionSystem::IsCubeOpen(entt::entity) { UnexpectedService(__func__); }
uint32_t ecs::PlayerRuntime::GetExp(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).exp; }
void ecs::PlayerRuntime::SetExp(entt::entity e,uint32_t value) { AssertActor(e);g_registry.get<BattleFixture>(e).exp=value; }
void AffectSystem::ClearAffect(entt::entity,bool) { UnexpectedService(__func__); }
uint32_t ecs::PlayerRuntime::GetMonsterDrainSPPoint(entt::entity) { UnexpectedService(__func__); }
void ecs::MovementSystem::SetRotationToXY(entt::entity e, int, int) {
    if (!g_registry.all_of<FollowFixture>(e)) UnexpectedService(__func__);
}
bool ecs::MovementSystem::Goto(entt::entity e,int x,int y) {
    if (!g_registry.all_of<FollowFixture>(e)) UnexpectedService(__func__);
    const auto* destination = g_registry.try_get<ecs::MovementDestination>(e);
    if (destination && destination->x == x && destination->y == y) return false;
    ++g_registry.get<FollowFixture>(e).acceptedMoves;
    g_registry.emplace_or_replace<ecs::MovementDestination>(e, x, y);
    auto& movement = g_registry.get_or_emplace<ecs::MovementState>(e);
    movement.moveStartTime = tick; movement.moveDuration = 1000;
    return true;
}
bool ecs::MovementSystem::CanMove(entt::entity) { return canMove; }
// CombatSystem asks the movement frame how recently this one moved.
unsigned int ecs::MovementSystem::GetLastMoveTime(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).lastMove; }
bool ecs::MovementSystem::Sync(entt::entity,int32_t,int32_t) { UnexpectedService(__func__); }
float ecs::MovementSystem::GetMoveSpeed(entt::entity) { UnexpectedService(__func__); }
float ecs::PlayerRuntime::GetRotation(entt::entity e) {
    if (!g_registry.all_of<FollowFixture>(e)) UnexpectedService(__func__);
    return 0;
}
const TMobTable* ecs::PlayerRuntime::GetMobTable(entt::entity) { return nullptr; }
int ecs::PlayerRuntime::GetZ(entt::entity) { return 0; }
// The fixture sets postures on the component, so this reads it rather than
// answering POS_STANDING for everyone - which is also what production does.
int ecs::PlayerRuntime::GetPosition(entt::entity e) {
    const auto* runtime = g_registry.valid(e) ? g_registry.try_get<ecs::CharacterRuntimeFlagsComponent>(e) : nullptr;
    return runtime ? runtime->position : POS_STANDING;
}
uint64_t ecs::PlayerRuntime::GetSP(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).sp; }
void ecs::PlayerRuntime::SetHP(entt::entity e, uint64_t value) {
    if (timerContext) { AssertActor(e); g_registry.get<BattleFixture>(e).hp = static_cast<int>(value); TimerStage(e, 5); }
}
entt::entity ecs::SocialSystem::GetDungeon(entt::entity) { return entt::null; }
int SkillSystem::GetSkillPower(entt::entity, uint32_t, uint8_t) { return 0; }
uint32_t SkillSystem::GetLastSkillTime(entt::entity) { return 0; }
void ecs::MovementSystem::OnMove(entt::entity, bool) {}
bool ecs::PlayerRuntime::IsPet(entt::entity) { return false; }
bool ecs::PlayerRuntime::IsNewPet(entt::entity) { return false; }
void ecs::MovementSystem::CalculateMoveDuration(entt::entity) { UnexpectedService(__func__); }
void ecs::MovementSystem::SendMovePacket(entt::entity e,unsigned char,unsigned char,unsigned int,unsigned int,unsigned int,unsigned int,float) {
    if (!g_registry.all_of<FollowFixture>(e)) UnexpectedService(__func__);
    ++g_registry.get<FollowFixture>(e).movePackets;
}

void AffectSystem::ClearAffectSkills(entt::entity) { UnexpectedService(__func__); }
void ecs::SocialSystem::SetDungeon(entt::entity, entt::entity) { UnexpectedService(__func__); }



void ecs::SocialSystem::CloseMyShop(entt::entity e) {
    if (!timerContext) UnexpectedService(__func__);
    TimerStage(e, 1);
}
entt::entity ecs::SocialSystem::GetMarryPartner(entt::entity) { UnexpectedService(__func__); }
void ecs::PlayerRuntime::SetQuestDamage(entt::entity,int,int) { UnexpectedService(__func__); }
int SkillSystem::ComputeSkill(entt::entity,uint32_t,entt::entity,uint8_t) { UnexpectedService(__func__); }
int ecs::PlayerRuntime::GetQuestFlag(entt::entity,std::string const &) { UnexpectedService(__func__); }
void ecs::PlayerRuntime::SetQuestFlag(entt::entity,std::string const &,int) { UnexpectedService(__func__); }
int64_t ecs::PlayerRuntime::GetPremiumRemainSeconds(entt::entity, unsigned char) { UnexpectedService(__func__); }

unsigned int PartySystem::GetLeaderPID(entt::entity) { UnexpectedService(__func__); }
bool PartySystem::IsPositionNearLeader(entt::entity, entt::entity) { UnexpectedService(__func__); }
void PartySystem::SendMessage(entt::entity, entt::entity, unsigned char, unsigned int, unsigned int) { UnexpectedService(__func__); }
int PartySystem::GetExpBonusPercent(entt::entity) { UnexpectedService(__func__); }
entt::entity PartySystem::GetNextOwnership(entt::entity, entt::entity, int, int) { UnexpectedService(__func__); }
int PartySystem::GetExpDistributionMode(entt::entity) { UnexpectedService(__func__); }
bool ecs::MapWorld::GetMovablePosition(int,int,int,pixel_position_s &) { UnexpectedService(__func__); }
bool ecs::MapWorld::IsMovablePosition(int,int,int) { UnexpectedService(__func__); }

void DungeonSystem::Notice(entt::entity, unsigned int,char const *,bool) { UnexpectedService(__func__); }
void DungeonSystem::KillAll(entt::entity) { UnexpectedService(__func__); }
void DungeonSystem::KillAllMonsters(entt::entity) { UnexpectedService(__func__); }
void DungeonSystem::SpawnRegen(entt::entity, char const *,bool) { UnexpectedService(__func__); }
void DungeonSystem::ClearRegen(entt::entity) { UnexpectedService(__func__); }
void DungeonSystem::DeadCharacter(entt::entity, entt::entity) { UnexpectedService(__func__); }
void DungeonSystem::ExitAllLobby(entt::entity, unsigned char) { UnexpectedService(__func__); }
int DungeonSystem::GetFlag(entt::entity, std::string) { UnexpectedService(__func__); }
void DungeonSystem::SetFlag(entt::entity, std::string,int) { UnexpectedService(__func__); }
entt::entity DungeonSystem::GetMast(entt::entity) { UnexpectedService(__func__); }
void DungeonSystem::SetMast(entt::entity, entt::entity) { UnexpectedService(__func__); }
void DungeonSystem::RemoveMonster(entt::entity) { UnexpectedService(__func__); }
void DungeonSystem::RestoreMastPartialHP(entt::entity) { UnexpectedService(__func__); }
int32_t DungeonSystem::CountMonster(entt::entity, uint32_t) { UnexpectedService(__func__); }
void DungeonSystem::UpdateMastHP(entt::entity) { UnexpectedService(__func__); }
int MountSystem::GetHorseHealth(entt::entity) { UnexpectedService(__func__); }
int MountSystem::GetHorseMaxHealth(entt::entity) { UnexpectedService(__func__); }
void DESC::Packet(void const *,int) { UnexpectedService(__func__); }
bool DESC::DelayedDisconnect(int) { UnexpectedService(__func__); }
char const * get_table_postfix(void) { UnexpectedService(__func__); }






























CPIDRegistry & CPIDRegistry::Instance(void) { UnexpectedService(__func__); }
std::vector<entt::entity,std::allocator<entt::entity> > CPIDRegistry::Snapshot(void)const { UnexpectedService(__func__); }
void CHARACTER_MANAGER::DestroyCharacter(entt::entity e) {
    if (!timerContext) UnexpectedService(__func__);
    AssertActor(e); Check(g_registry.all_of<TimerProbe>(e), "timer retired an unrelated actor");
    ++timerDestroys; g_registry.destroy(e);
}
entt::entity CHARACTER_MANAGER::SpawnMobEntity(unsigned int,int,int,int,int,bool,int,bool) { UnexpectedService(__func__); }
entt::entity CHARACTER_MANAGER::SpawnGroup(unsigned int,int,int,int,int,int,ecs::spawn::Handle,bool,entt::entity) { UnexpectedService(__func__); }
void CHARACTER_MANAGER::SelectStone(entt::entity) { UnexpectedService(__func__); }
entt::entity CHARACTER_MANAGER::FindEntityByPID(uint32_t) { UnexpectedService(__func__); }
entt::entity CHARACTER_MANAGER::FindEntity(unsigned int vid) {
    const auto it = vids.find(vid);
    return it == vids.end() ? entt::null : it->second;
}
void CHARACTER_MANAGER::KillLog(unsigned int) { UnexpectedService(__func__); }
int CHARACTER_MANAGER::GetMobGoldAmountRate(entt::entity) { UnexpectedService(__func__); }
int CHARACTER_MANAGER::GetMobGoldDropRate(entt::entity) { UnexpectedService(__func__); }
int CHARACTER_MANAGER::GetMobExpRate(entt::entity) { UnexpectedService(__func__); }
int CHARACTER_MANAGER::GetUserDamageRate(entt::entity) { UnexpectedService(__func__); }
event_struct_ const * CHARACTER_MANAGER::CheckEventIsActive(unsigned char,unsigned char) { UnexpectedService(__func__); }


auriga::item::MobDropContext MakeTypedMobDropContext(entt::entity, entt::entity) { UnexpectedService(__func__); }
std::vector<auriga::item::MobDrop> RollTypedMobDrops(const auriga::item::MobDropContext&) { UnexpectedService(__func__); }
void QueueTypedItemGrant(entt::entity,const auriga::item::ItemGrant&) { UnexpectedService(__func__); }
bool auriga::item::runtime::TypedDropsEnabled() noexcept { return false; }
bool CPVPManager::Dead(entt::entity,unsigned int) { UnexpectedService(__func__); }

void LogManager::CharLog(entt::entity,unsigned int,char const *,char const *) { UnexpectedService(__func__); }
void LogManager::HackLog(char const *,entt::entity) { UnexpectedService(__func__); }
int CPrivManager::GetPriv(entt::entity,unsigned char) { UnexpectedService(__func__); }
_SQLMsg * DBManager::DirectQuery(char const *,...) { UnexpectedService(__func__); }
void DBManager::SendMoneyLog(unsigned char,unsigned int,int64_t) { UnexpectedService(__func__); }
unsigned int DBManager::EscapeString(char *,uint64_t,char const *,unsigned int) { UnexpectedService(__func__); }
void CAsyncSQL::ReturnQuery(char const *,void *) { UnexpectedService(__func__); }
bool ecs::PlayerRuntime::IsArenaObserverMode(entt::entity) { UnexpectedService(__func__); }
entt::entity ecs::PlayerRuntime::GetArena(entt::entity) { UnexpectedService(__func__); }
void ArenaSystem::SendPacketToObserver(entt::entity,const void*,int) { UnexpectedService(__func__); }
float GetDegreeFromPositionXY(int,int,int,int) { UnexpectedService(__func__); }
void GetDeltaByDegree(float,float distance,float* x,float* y) {
    if (!followGeometry) UnexpectedService(__func__);
    *x = distance; *y = 0;
}
float GetDegreeDelta(float,float) { UnexpectedService(__func__); }
bool marriage::MarriageSystem::IsNear(entt::entity) { UnexpectedService(__func__); }
void marriage::MarriageSystem::Update(entt::entity, uint32_t) { UnexpectedService(__func__); }
entt::entity marriage::CManager::Get(uint32_t) { UnexpectedService(__func__); }
bool CArenaManager::OnDead(entt::entity,entt::entity) { UnexpectedService(__func__); }


bool CBattleArena::IsBattleArenaMap(int) { UnexpectedService(__func__); }
void CGuildManager::Kill(entt::entity,entt::entity) { UnexpectedService(__func__); }
void quest::CQuestManager::Kill(unsigned int,unsigned int) { UnexpectedService(__func__); }
void quest::CQuestManager::Die(unsigned int,unsigned int) { UnexpectedService(__func__); }
void quest::CQuestManager::QuestDamage(unsigned int,unsigned int) { UnexpectedService(__func__); }
// CombatSystem asks the growth-pet runtime for its progression bonus. These
// tests never summon one; the getters below only run behind the active check.
COrcsDungeon & COrcsDungeon::instance(void) { UnexpectedService(__func__); }
void COrcsDungeon::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CTritonTempleDungeon & CTritonTempleDungeon::instance(void) { UnexpectedService(__func__); }
void CTritonTempleDungeon::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CValentineDungeon & CValentineDungeon::instance(void) { UnexpectedService(__func__); }
void CValentineDungeon::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CRuneDungeon & CRuneDungeon::instance(void) { UnexpectedService(__func__); }
void CRuneDungeon::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CPyramidDungeonRazor93 & CPyramidDungeonRazor93::instance(void) { UnexpectedService(__func__); }
void CPyramidDungeonRazor93::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CNightmareDungeonRazor93 & CNightmareDungeonRazor93::instance(void) { UnexpectedService(__func__); }
void CNightmareDungeonRazor93::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CHalloween2022Dungeon & CHalloween2022Dungeon::instance(void) { UnexpectedService(__func__); }
void CHalloween2022Dungeon::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CVikingDungeon & CVikingDungeon::instance(void) { UnexpectedService(__func__); }
void CVikingDungeon::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
CEasterDungeon & CEasterDungeon::instance(void) { UnexpectedService(__func__); }
void CEasterDungeon::OnMobKilled(entt::entity,entt::entity) { UnexpectedService(__func__); }
// Wave population has its own lifecycle fixture; combat state tests must not
// silently manufacture a successful encounter transition.
void ecs::wave::NotifyDeath(entt::entity) { UnexpectedService(__func__); }


double ecs::PointSystem::GetPolymorphPoint(entt::entity e, uint8_t p) { return static_cast<int>(Get(e,p)); }

bool AffectSystem::IsPolyMaintainStat(entt::entity e) { AssertActor(e); return false; }
uint32_t AffectSystem::GetPolymorphVnum(entt::entity e) {const auto* p=g_registry.try_get<ecs::TypedPolymorphProjection>(e);if(p && p->race)return p->race;UnexpectedService(__func__); }
int AffectSystem::GetPolymorphPower(entt::entity) { UnexpectedService(__func__); }
void AffectSystem::ApplyPoison(entt::entity e,entt::entity a) {
    AssertActor(e); AssertActor(a); ++poisonCalls; const auto callback=onPoison; if(callback) callback(e);
}
void AffectSystem::ApplyBleeding(entt::entity e,entt::entity a) { AssertActor(e); AssertActor(a); ++bleedingCalls; }
bool MountSystem::IsRiding(entt::entity e) { AssertActor(e); return g_registry.get<BattleFixture>(e).riding; }

entt::entity ecs::SocialSystem::GetMyShop(entt::entity e) { AssertActor(e); return entt::null; }
ecs::map::SectorHandle ecs::SpatialService::Owner(const entt::registry&, entt::entity e) { AssertActor(e); return {}; }
void ecs::PlayerRuntime::SetMaxSP(entt::entity, uint64_t) {}
void ecs::MovementSystem::SetRotation(entt::entity e,float
#ifdef ENABLE_ANCIENT_PYRAMID
    , bool
#endif
) { AssertActor(e); }
CMob::CMob() : m_table{}, m_mobSkillInfo{} {}
CMob::~CMob() = default;
CHARACTER_MANAGER::CHARACTER_MANAGER() = default;
CHARACTER_MANAGER::~CHARACTER_MANAGER() = default;
time_t get_global_time() { UnexpectedService(__func__); }
void ecs::PlayerRuntime::ProcessCheatCheck(entt::entity,int) { UnexpectedService(__func__); }
const CMob* FindTestMobProto(uint32_t vnum) {
    const auto it = mobProtoTable.find(vnum);
    if (it == mobProtoTable.end())
        UnexpectedService("CMobManager::Get");
    return it->second;
}
const CMob* CMobManager::Get(uint32_t vnum) { return FindTestMobProto(vnum); }
// The production prototype validation without the manager singleton: the
// stored pointer is only trusted while the table still answers it for the
// vnum stored beside it.
const CMob* ecs::PlayerRuntime::GetProto(entt::entity e) {
    if (e == entt::null || !g_registry.valid(e))
        return nullptr;
    const auto* ref = g_registry.try_get<ecs::MobDataRef>(e);
    if (!ref || !ref->data || ref->vnum == 0)
        return nullptr;
    const CMob* live = FindTestMobProto(ref->vnum);
    return live == ref->data ? live : nullptr;
}
int CHARACTER_MANAGER::GetMobDamageRate(entt::entity e) { AssertActor(e); return 100; }
bool CPVPManager::CanAttack(entt::entity,entt::entity,bool) { UnexpectedService(__func__); }
bool CArenaManager::CanAttack(entt::entity,entt::entity) { UnexpectedService(__func__); }
uint32_t ani_attack_speed(entt::entity e) { AssertActor(e); return 1000; }

namespace {
entt::entity Weapon() {
    const auto e=g_registry.create(); g_registry.emplace<WeaponFixture>(e); return e;
}
void BattleTargetChecks() {
    Reset(); const auto e=Actor(), victim=Actor();
    Check(C::GetVictim(e)==entt::null, "default target");
    Check(C::GetVictimSetTime(e)==tick-3000, "default target deadline");
    C::SetVictim(e,victim);
    Check(C::GetVictim(e)==victim && C::GetVictimSetTime(e)==tick, "entity-only target write");
    g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position=POS_FIGHTING;
    C::SetVictim(e,entt::null);
    Check(C::GetVictim(e)==entt::null && g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position==POS_STANDING, "clear target ends combat");
    C::SetVictim(e,victim); g_registry.destroy(victim); const auto replacement=Actor();
    Check(C::GetVictim(e)==entt::null, "recycled victim inherited target");
    C::SetLastAttackTime(e,UINT32_MAX-20);
    Check(C::GetLastAttackTime(e)==UINT32_MAX-20, "attack milliseconds lost");
    C::SetVictim(e,replacement);
    Check(C::GetVictim(e)==replacement && C::GetLastAttackTime(e)==UINT32_MAX-20,
        "retargeting changed the attack clock");
    C::SetLastAttackTime(e,20);
    Check(C::GetLastAttackTime(e)==20, "wrapped attack milliseconds lost");
    C::SetSkillHit(e,true); Check(C::IsSkillHit(e), "skill-hit state not native");
    C::SetSkillHit(e,false); Check(!C::IsSkillHit(e), "skill-hit reset");
    const auto item=Weapon();
    for(const auto invalid : {entt::entity{entt::null},victim,item}) {
        C::SetVictim(invalid,replacement); C::SetLastAttackTime(invalid,42); C::SetSkillHit(invalid,true);
        Check(C::GetVictim(invalid)==entt::null && !C::IsSkillHit(invalid), "invalid actor state");
        Check(CalcMeleeDamage(e,invalid)==0 && CalcMagicDamage(invalid,e)==0 &&
              CalcAttBonus(e,invalid,100)==0 && CalcAttackRating(invalid,e)==0, "invalid combat math");
        Check(!battle_is_attackable(e,invalid) && !battle_distance_valid(e,invalid) &&
              battle_melee_attack(invalid,e)==BATTLE_NONE, "invalid battle entry");
        NormalAttackAffect(e,invalid);
    }
    Check(!g_registry.any_of<ecs::CombatTarget,ecs::AttackCooldown,ecs::SkillHitState>(item), "item gained character state");
    g_registry.emplace<ecs::DeadTag>(replacement);
    Check(!battle_is_attackable(e,replacement), "dead victim attackable");
    g_registry.remove<ecs::DeadTag>(replacement);
    g_registry.emplace<ecs::StunTag>(e);
    Check(!battle_is_attackable(e,replacement), "stunned attacker attackable");
}
void BattleMathChecks() {
    Reset(); const auto a=Actor(), v=Actor(), weapon=Weapon();
    g_registry.get<BattleFixture>(a).points[POINT_DX]=90;
    g_registry.get<BattleFixture>(v).points[POINT_DX]=90;
    g_registry.get<BattleFixture>(a).points[POINT_ATT_GRADE]=100;
    g_registry.get<BattleFixture>(v).points[POINT_DEF_GRADE]=20;
    Check(std::abs(CalcAttackRating(a,v)-0.7f)<0.0001f && CalcAttackRating(a,v,true)==1, "attack rating changed");
    // Authoritative points already include the native weapon projection.
    auriga::item::EquipmentStats native;
    native.weapon = auriga::item::WeaponSubtype::Sword;
    g_registry.emplace<ecs::TypedEquipmentProjection>(a).stats = native;
    Check(CalcMeleeDamage(a,v,true,true)==100, "native weapon damage applied twice");
    Check(CalcMeleeDamage(a,v,false,true)==80, "native defense damage changed");
    native.weapon = auriga::item::WeaponSubtype::Bow;
    g_registry.get<ecs::TypedEquipmentProjection>(a).stats = native;
    Check(CalcMeleeDamage(a,v)==0, "typed bow entered melee damage");
    Check(CalcArrowDamage(a,v)>0, "native arrow damage");
    g_registry.get<ecs::TypedEquipmentProjection>(a).stats.reset();
    Check(CalcArrowDamage(a,v)==0, "unavailable equipment allowed arrow damage");
    g_registry.remove<ecs::TypedEquipmentProjection>(a);
    g_registry.remove<ecs::TagPC>(a); g_registry.emplace<ecs::TagMonster>(a);
    CMob proto {};
    proto.m_table.dwVnum=4711;
    proto.m_table.dwDamageRange[0]=10; proto.m_table.dwDamageRange[1]=20;
    proto.m_table.fDamMultiply=1.5f; proto.m_table.wAttackRange=200;
    mobProtoTable[proto.m_table.dwVnum]=&proto;
    g_registry.emplace<ecs::MobDataRef>(a,&proto,proto.m_table.dwVnum);
    Check(C::GetMobDamageMin(a)==10 && C::GetMobDamageMax(a)==20 && C::GetMobAttackRange(a)==200, "mob prototype not read");
    CMob replacement {};
    replacement.m_table.dwDamageRange[0]=30; replacement.m_table.dwDamageRange[1]=40;
    mobProtoTable[proto.m_table.dwVnum]=&replacement;
    Check(C::GetMobDamageMin(a)==0 && C::GetMobDamageMax(a)==0, "stale prototype pointer was trusted");
    mobProtoTable[proto.m_table.dwVnum]=&proto;
    proto.m_table.bBattleType=BATTLE_TYPE_RANGE;
    g_registry.get<BattleFixture>(a).points[POINT_BOW_DISTANCE]=100;
#ifdef __DEFENSE_WAVE__
    Check(C::GetMobAttackRange(a)==200, "ordinary defense-wave ranged mob changed");
    g_registry.get<BattleFixture>(a).race=3960;
    Check(C::GetMobAttackRange(a)==4300, "defense-wave ranged mob bonus");
    g_registry.get<BattleFixture>(a).points[POINT_BOW_DISTANCE]=100000;
    Check(C::GetMobAttackRange(a)==UINT16_MAX, "mob range wrapped");
    proto.m_table.bBattleType=BATTLE_TYPE_MELEE;
    g_registry.get<BattleFixture>(a).race=3950;
    Check(C::GetMobAttackRange(a)==500, "defense-wave melee bonus");
    g_registry.get<BattleFixture>(a).race=3953;
    Check(C::GetMobAttackRange(a)==200, "defense-wave excluded race");
#else
    Check(C::GetMobAttackRange(a)==300, "ranged mob distance bonus");
#endif
    g_registry.get<BattleFixture>(a).race=0;
    g_registry.get<BattleFixture>(a).points[POINT_BOW_DISTANCE]=0;
    Check(CalcMeleeDamage(a,v,true,true)==180, "NPC damage multiplier");
    g_registry.emplace_or_replace<ecs::MobInstanceState>(a).isBerserk=true;
    Check(CalcMeleeDamage(a,v,true,true)==360, "live berserk state ignored");
    proto.m_table.fDamMultiply=std::numeric_limits<float>::quiet_NaN();
    Check(C::GetMobDamageMultiplier(a)==1, "invalid mob multiplier");
    g_registry.remove<ecs::MobDataRef>(a);
    Check(C::GetMobDamageMin(a)==0 && C::GetMobDamageMax(a)==0 && C::GetMobAttackRange(a)==0, "missing mob prototype");
}
void TypedPolymorphDamageChecks() {
    Reset();const auto a=Actor(),v=Actor();auto& actor=g_registry.get<BattleFixture>(a);actor.points[POINT_ATT_GRADE]=100;actor.level=20;
    actor.points[POINT_DX]=125; // Isolate damage scaling from the attacker's hit rating.
    Check(CalcAttackRating(a,v,true)==1,"polymorph damage fixture has full attacker hit rating");
    auriga::item::EquipmentStats gear;gear.weapon=auriga::item::WeaponSubtype::Bow;g_registry.emplace<ecs::TypedEquipmentProjection>(a).stats=gear;
    Check(CalcMeleeDamage(a,v,true,true)==0,"ordinary typed bow cannot enter melee");
    CMob prototype;prototype.m_table.dwVnum=103;prototype.m_table.dwDamageRange[0]=30;prototype.m_table.dwDamageRange[1]=60;mobProtoTable[103]=&prototype;
    auto& p=g_registry.emplace<ecs::TypedPolymorphProjection>(a,ecs::TypedPolymorphProjection{103,3333,2,2250});
    const auto fractionalDamage=CalcMeleeDamage(a,v,true,true);
    Check(fractionalDamage==122,("typed polymorph keeps fractional monster damage and attack bonus even with equipped bow: "+std::to_string(fractionalDamage)).c_str());
    p.powerBp=10000;p.bonus=1;p.magnitude=0;Check(CalcMeleeDamage(a,v,true,true)==160,"full monster power contributes to actual typed melee damage");
    p.powerBp=0;Check(CalcMeleeDamage(a,v,true,true)==100,"zero polymorph power cannot invent monster damage");
    g_registry.remove<ecs::TypedPolymorphProjection>(a);Check(CalcMeleeDamage(a,v,true,true)==0,"returning from polymorph restores the bow melee restriction");
}
void BattleAffectChecks() {
    Reset(); const auto a=Actor(),v=Actor();
    g_registry.get<BattleFixture>(a).points[POINT_POISON_PCT]=100;
    g_registry.get<BattleFixture>(a).points[POINT_STUN_PCT]=100;
    g_registry.get<BattleFixture>(a).points[POINT_SLOW_PCT]=100;
    NormalAttackAffect(a,v); Check(poisonCalls==1 && affectCalls==2, "native normal-hit affects");
    onPoison=[](auto e){g_registry.destroy(e); Actor();};
    NormalAttackAffect(a,v); Check(poisonCalls==2 && affectCalls==2, "continued after poison removed victim");
    Reset(); const auto b=Actor(),target=Actor();
    g_registry.get<BattleFixture>(b).points[POINT_STUN_PCT]=100;
    g_registry.get<BattleFixture>(b).points[POINT_SLOW_PCT]=100;
    onAffect=[](auto e){g_registry.destroy(e); Actor();};
    NormalAttackAffect(b,target); Check(affectCalls==1, "continued after stun removed victim");
}
void InteractionCounterChecks() {
    Reset(); const auto actor = Actor();
    Check(C::GetChatCounter(actor) == 0 && C::GetMountCounter(actor) == 0, "default native counters");
    Check(!g_registry.all_of<ecs::InteractionCounters>(actor), "counter read allocated state");
    Check(C::IncreaseChatCounter(actor) == 1 && C::IncreaseMountCounter(actor) == 1, "native counter increment");
    C::ResetMountCounter(actor);
    Check(C::GetMountCounter(actor) == 0 && C::GetChatCounter(actor) == 1, "mount reset changed chat");
    C::IncreaseMountCounter(actor); C::ResetChatCounter(actor);
    Check(C::GetChatCounter(actor) == 0 && C::GetMountCounter(actor) == 0, "periodic reset must clear both counters");
    for (int i = 1; i <= 256; ++i)
        Check(C::IncreaseChatCounter(actor) == static_cast<uint8_t>(i), "byte-counter behavior changed");
    g_registry.destroy(actor); const auto replacement = Actor();
    C::ResetChatCounter(actor); C::ResetMountCounter(actor);
    Check(C::IncreaseChatCounter(actor) == 0 && C::IncreaseMountCounter(actor) == 0, "stale counter update");
    Check(C::GetChatCounter(replacement) == 0 && C::GetMountCounter(replacement) == 0, "replacement inherited counters");
    Check(!g_registry.all_of<ecs::InteractionCounters>(replacement), "stale handle wrote to new generation");
    C::ResetChatCounter(entt::null); C::ResetMountCounter(entt::null);
    Check(C::IncreaseChatCounter(entt::null) == 0 && C::GetMountCounter(entt::null) == 0, "null counter update");
}
void AttackAuditChecks() {
    Reset(); const auto a=Actor(),v=Actor();
    Check(GET_ATTACK_SPEED(a)==1000, "attack speed");
    g_registry.get<BattleFixture>(a).riding=true;
    Check(GET_ATTACK_SPEED(a)==666, "riding attack speed");
    auriga::item::EquipmentStats dagger;
    dagger.weapon = auriga::item::WeaponSubtype::Dagger;
    g_registry.emplace<ecs::TypedEquipmentProjection>(a).stats = dagger;
    Check(GET_ATTACK_SPEED(a)==333, "dagger attack speed");
    g_registry.remove<ecs::TypedEquipmentProjection>(a);
    g_registry.get<BattleFixture>(a).points[POINT_ATT_SPEED]=-150;
    Check(GET_ATTACK_SPEED(a)==1000, "zero speed denominator");
    g_registry.get<BattleFixture>(a).points[POINT_ATT_SPEED]=0;
    Check(!IS_SPEED_HACK(a,v,10000) && IS_SPEED_HACK(a,v,10001), "attack history");
    Check(g_registry.get<ecs::AttackAudit>(a).speedHackCount==1, "hack count");
    g_registry.destroy(v); const auto next=Actor();
    Check(!IS_SPEED_HACK(a,next,10002), "recycled target inherited anti-cheat history");
    SET_ATTACK_TIME(a,next,static_cast<int32_t>(UINT32_MAX-10));
    SET_ATTACKED_TIME(a,next,static_cast<int32_t>(UINT32_MAX-10));
    Check(IS_SPEED_HACK(a,next,10), "clock rollover bypass");
    Check(!IS_SPEED_HACK(a,entt::null,20), "invalid anti-cheat victim");
    const auto third=Actor();
    SET_ATTACKED_TIME(a,third,20000);
    Check(IS_SPEED_HACK(a,third,20001), "victim-side attack audit");
}
}
namespace {
// Aggro-driven victim switching. The handle a damage report carries can have
// been retired between the hit and the decision, and none of those may be
// adopted as a target.
void AggroSwitchChecks() {
    Reset();
    tick = 10000;  // past the three-second guard, so it can be tested both ways
    const auto mob = Actor();

    // Nothing is chosen while the current pick is younger than three seconds.
    C::SetVictim(mob, entt::null);
    g_registry.get_or_emplace<ecs::CombatTarget>(mob).setTime = tick;
    const auto fresh = Actor();
    C::ChangeVictimByAggro(mob, 500, fresh);
    Check(C::GetVictim(mob) == entt::null, "a victim younger than three seconds is left alone");

    // Past the guard, a higher figure takes the slot.
    g_registry.get_or_emplace<ecs::CombatTarget>(mob).setTime = 0;
    C::ChangeVictimByAggro(mob, 500, fresh);
    Check(C::GetVictim(mob) == fresh, "a higher aggro takes the slot");
    Check(C::GetMaxAggro(mob) == 500, "the ceiling follows the adopted target");

    // A lower figure from somebody else does not.
    const auto weaker = Actor();
    g_registry.get_or_emplace<ecs::CombatTarget>(mob).setTime = 0;
    C::ChangeVictimByAggro(mob, 100, weaker);
    Check(C::GetVictim(mob) == fresh, "a lower aggro does not steal the slot");

    // A destroyed candidate is refused however angry it claims to be.
    const auto gone = Actor();
    g_registry.destroy(gone);
    g_registry.get_or_emplace<ecs::CombatTarget>(mob).setTime = 0;
    C::ChangeVictimByAggro(mob, 9000, gone);
    Check(C::GetVictim(mob) == fresh, "a destroyed candidate is not adopted");
    Check(C::GetMaxAggro(mob) == 500, "a destroyed candidate does not raise the ceiling");

    // And its slot, once handed to somebody else, is still not the same entity.
    const auto reused = Actor();
    Check(entt::to_entity(reused) == entt::to_entity(gone), "the slot was reused");
    g_registry.get_or_emplace<ecs::CombatTarget>(mob).setTime = 0;
    C::ChangeVictimByAggro(mob, 9000, gone);
    Check(C::GetVictim(mob) != reused, "a stale handle never resolves to its successor");

    // An entity with no aggro state answers the floor rather than inventing one.
    Check(C::GetMaxAggro(entt::null) == -100, "no aggro state means the floor");
}
}
namespace {
// A swing must refuse a handle that has gone. The old Attack resolved the
// victim once at the top and then dereferenced it twice without checking, so a
// target retired between the command and the swing was a null dereference.
void AttackHandleChecks() {
    Reset();
    const auto attacker = Actor();

    Check(!C::Attack(entt::null, attacker, 0), "a null attacker is refused");
    Check(!C::Attack(attacker, entt::null, 0), "a null victim is refused");

    const auto gone = Actor();
    g_registry.destroy(gone);
    Check(!C::Attack(attacker, gone, 0), "a destroyed victim is refused");
    Check(!C::Attack(gone, attacker, 0), "a destroyed attacker is refused");

    const auto reused = Actor();
    Check(entt::to_entity(reused) == entt::to_entity(gone), "the slot was reused");
    Check(!C::Attack(attacker, gone, 0), "a stale handle is refused after the slot is reused");

    g_registry.destroy(attacker);
    Check(!C::Attack(attacker, reused, 0), "an attacker retired mid-sequence is refused");
}

// The death path. Dead() is where the whole cleanup chain starts - combat
// links, timed events, rewards, entity destruction - so a handle that stopped
// resolving between the killing blow and this call must be refused here rather
// than read by everything downstream.
void DeathHandleChecks() {
    Reset();

    C::Dead(entt::null, entt::null, true);
    Check(true, "a null victim is refused");

    const auto gone = Actor();
    g_registry.destroy(gone);
    C::Dead(gone, entt::null, true);
    Check(!g_registry.valid(gone), "a destroyed victim is refused");

    const auto reused = Actor();
    Check(entt::to_entity(reused) == entt::to_entity(gone), "the slot was reused");
    C::Dead(gone, entt::null, true);
    Check(g_registry.valid(reused) && !g_registry.valid(gone),
          "a stale handle is refused after the slot is reused");

    // Dying twice must stop at the second call: everything past the guard
    // rewards, drops and schedules the destruction event again.
    const auto victim = Actor();
    g_registry.get<ecs::CharacterRuntimeFlagsComponent>(victim).position = POS_DEAD;
    C::Dead(victim, entt::null, true);
    Check(g_registry.valid(victim), "a victim already dead is refused");

    // The GM armada flag stops death before any of it runs.
    const auto undying = Actor();
    C::SetInvincible(undying, true);
    C::Dead(undying, entt::null, true);
    Check(g_registry.get<ecs::CharacterRuntimeFlagsComponent>(undying).position != POS_DEAD,
          "an invincible victim never reaches the death path");
}

// Stone ownership. The spawn list was a raw pointer set that only ever grew:
// a mob that moved between stones stayed in the first one's list, and clearing
// a stone walked that set while the deaths it caused erased from it.
void StoneOwnershipChecks() {
    Reset();
    const auto mob = Actor();
    const auto first = Actor();
    const auto second = Actor();

    C::SetStone(mob, first);
    Check(C::GetStone(mob) == first, "the mob reports the stone it spawned from");
    Check(g_registry.get<ecs::StoneSpawns>(first).members.size() == 1, "the stone lists its spawn");

    C::SetStone(mob, first);
    Check(g_registry.get<ecs::StoneSpawns>(first).members.size() == 1,
          "linking the same stone twice does not duplicate the entry");

    C::SetStone(mob, second);
    Check(C::GetStone(mob) == second, "the mob moved to the second stone");
    Check(g_registry.get<ecs::StoneSpawns>(first).members.empty(),
          "leaving a stone leaves its spawn list");
    Check(g_registry.get<ecs::StoneSpawns>(second).members.size() == 1,
          "the new stone lists it");

    C::SetStone(mob, entt::null);
    Check(C::GetStone(mob) == entt::null, "detaching clears the owner");
    Check(g_registry.get<ecs::StoneSpawns>(second).members.empty(),
          "detaching leaves the list behind it");

    C::SetStone(mob, second);
    g_registry.destroy(second);
    Check(C::GetStone(mob) == entt::null, "a destroyed stone reads as no stone");

    Reset();
    const auto stone = Actor();
    const auto spawn = Actor();
    C::SetStone(spawn, stone);
    g_registry.destroy(spawn);
    C::ClearStone(stone);
    Check(g_registry.get<ecs::StoneSpawns>(stone).members.empty(),
          "a spawn destroyed before the stone died is skipped, not read");

    C::ClearStone(entt::null);
    C::ClearStone(stone);
    Check(!g_registry.all_of<ecs::StoneOwner>(stone), "clearing a cleared stone is safe");
}

// The two flags the death path leaves behind, read back through handles that
// may no longer resolve.
// Dead and stunned are each recorded three ways: a tag, a StatusFlags bit and
// a position/instant-flag word. CHARACTER::IsDead read only the position, so
// while the ECS combat tick had set DeadTag and isDead on a kill and the
// position had not yet followed through the legacy Dead() flow, anything
// asking the CHARACTER answered "alive". The entity form is the only one left,
// and it honours all three - so every marker alone has to be enough.
void LivenessChecks() {
    Reset();

    for (int marker = 0; marker < 3; ++marker) {
        const auto e = Actor();
        Check(!C::IsDead(e), "a standing actor reads dead");
        switch (marker) {
        case 0: g_registry.emplace<ecs::DeadTag>(e); break;
        case 1: g_registry.emplace<ecs::StatusFlags>(e).isDead = true; break;
        case 2: g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position = POS_DEAD; break;
        }
        Check(C::IsDead(e), "a death marker on its own was not honoured");
    }

    for (int marker = 0; marker < 3; ++marker) {
        const auto e = Actor();
        Check(!C::IsStun(e), "a standing actor reads stunned");
        switch (marker) {
        case 0: g_registry.emplace<ecs::StunTag>(e); break;
        case 1: g_registry.emplace<ecs::StatusFlags>(e).isStunned = true; break;
        case 2: SET_BIT(g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).instantFlag,
                        INSTANT_FLAG_STUN); break;
        }
        Check(C::IsStun(e), "a stun marker on its own was not honoured");
    }

    // A handle that no longer names anything is dead, not alive: the callers
    // are guards, and the safe answer to "may this act" is no.
    const auto retired = Actor();
    g_registry.destroy(retired);
    Check(C::IsDead(retired), "a destroyed actor read as alive");
    Check(!C::IsStun(retired), "a destroyed actor read as stunned");
    Check(C::IsDead(entt::null) && !C::IsStun(entt::null), "the null handle disagreed");

    // Fighting is a position test and nothing else: everything from POS_FIGHTING
    // upward may act, everything below it - dead, sleeping, resting, sitting,
    // fishing - may not.
    const auto fighter = Actor();
    Check(C::CanFight(fighter), "a standing actor could not fight");
    for (const int posture : {POS_FIGHTING, POS_MOUNTING, POS_STANDING}) {
        g_registry.get<ecs::CharacterRuntimeFlagsComponent>(fighter).position = posture;
        Check(C::CanFight(fighter), "an upright posture could not fight");
    }
    for (const int posture : {POS_DEAD, POS_SLEEPING, POS_RESTING, POS_SITTING, POS_FISHING}) {
        g_registry.get<ecs::CharacterRuntimeFlagsComponent>(fighter).position = posture;
        Check(!C::CanFight(fighter), "an incapacitated posture could fight");
    }
}

// A bow shot is aimed in one packet and released in another, so what it is
// aimed at has to survive between them. That was two CHARACTER fields sitting
// beside an ecs::FlyTargets component that was emplaced for every character
// and read by nobody. The component is the only copy now.
void FlyTargetChecks() {
    Reset();
    const auto shooter = Actor();
    const auto victim = Actor();
    vids[100] = shooter;
    vids[200] = victim;

    Check(!g_registry.get<ecs::FlyTargets>(shooter).primary &&
        g_registry.get<ecs::FlyTargets>(shooter).list.empty(), "a fresh shooter is already aiming");

    C::FlyTarget(shooter, 200, 0, 0, HEADER_CG_FLY_TARGETING);
    Check(g_registry.get<ecs::FlyTargets>(shooter).primary == 200, "the single target was not held");
    Check(g_registry.get<ecs::FlyTargets>(shooter).list.empty(), "a single target joined the queue");
    Check(viewPackets == 1, "aiming sent no packet");

    C::FlyTarget(shooter, 200, 0, 0, HEADER_CG_ADD_FLY_TARGETING);
    C::FlyTarget(shooter, 200, 0, 0, HEADER_CG_ADD_FLY_TARGETING);
    Check(g_registry.get<ecs::FlyTargets>(shooter).list.size() == 2, "the queue did not grow");
    Check(g_registry.get<ecs::FlyTargets>(shooter).primary == 200, "queuing cleared the single target");

    // A VID the manager cannot resolve still tells the watchers where the shot
    // went, but nothing is aimed at.
    const auto before = g_registry.get<ecs::FlyTargets>(shooter).list.size();
    C::FlyTarget(shooter, 999, 4200, 4300, HEADER_CG_ADD_FLY_TARGETING);
    Check(g_registry.get<ecs::FlyTargets>(shooter).list.size() == before, "a missing target was queued");
    Check(viewPackets == 4, "a missing target sent no packet");

    // Shooting while unable to move keeps everything aimed.
    canMove = false;
    Check(!C::Shoot(shooter, 0), "an immobile shooter fired");
    Check(g_registry.get<ecs::FlyTargets>(shooter).primary == 200 &&
        g_registry.get<ecs::FlyTargets>(shooter).list.size() == 2, "a refused shot dropped its aim");

    // With nothing aimed, a shot is a no-op that reports failure.
    Reset();
    const auto idle = Actor();
    canMove = true;
    Check(!C::Shoot(idle, 0), "an unaimed shot reported success");
    Check(!g_registry.get<ecs::FlyTargets>(idle).primary &&
        g_registry.get<ecs::FlyTargets>(idle).list.empty(), "an unaimed shot left something behind");

    // A handle that no longer names anything is neither aimed nor fired.
    const auto retired = Actor();
    g_registry.destroy(retired);
    C::FlyTarget(retired, 200, 0, 0, HEADER_CG_FLY_TARGETING);
    Check(!C::Shoot(retired, 0), "a destroyed shooter fired");
    Check(!C::Shoot(entt::null, 0), "the null handle fired");
}

void DeathStateChecks() {
    Reset();
    const auto member = Actor();

    Check(C::CanSummon(member, 20), "high leadership always summons");
    Check(!C::CanSummon(member, 11), "leadership below the threshold never summons");
    Check(!C::CanSummon(member, 12), "a member that never died is not summoned");
    g_registry.emplace<ecs::LastDeadTime>(member).value = get_dword_time();
    Check(C::CanSummon(member, 12), "a member that just died is summoned");

    Check(!C::GetDeadByMonster(member), "the monster-death flag defaults to false");
    C::SetDeadByMonster(member, true);
    Check(C::GetDeadByMonster(member), "the monster-death flag is set");
    C::SetDeadByMonster(member, false);
    Check(!C::GetDeadByMonster(member), "the monster-death flag is cleared");

    const auto retired = Actor();
    C::SetDeadByMonster(retired, true);
    g_registry.destroy(retired);
    Check(!C::GetDeadByMonster(retired), "a destroyed handle reads false");
    Check(!C::CanSummon(retired, 12), "a destroyed member is never summoned");
    C::SetDeadByMonster(retired, true);
    Check(!g_registry.valid(retired), "writing through a stale handle stays a no-op");
}
void NativeSPRecoveryChecks() {
    for (int job : {JOB_WARRIOR, JOB_ASSASSIN, JOB_SURA, JOB_SHAMAN}) {
        for (int group : {1, 2}) for (int activity = 0; activity < 3; ++activity) {
            Reset(); tick = 10000; const auto e = Actor(); auto& data = g_registry.get<BattleFixture>(e);
            data.job = static_cast<uint8_t>(job); data.skillGroup = static_cast<uint8_t>(group);
            if (activity == 0) C::SetLastAttackTime(e, tick);
            if (activity == 1) data.lastMove = tick;
            const bool caster = job == JOB_SHAMAN || (job == JOB_SURA && group == 2);
            const int expected = caster ? (activity == 0 ? 12 : activity == 1 ? 23 : 40) :
                (activity == 0 ? 7 : 12);
            C::DistributeSP(e, e);
            Check(data.sp == expected && spChanges == 1, "native class/activity SP formula mismatch");
            data.sp = 0; data.hp = data.maxHP; C::DistributeSP(e, e);
            Check(data.sp == (!caster && activity == 2 ? 19 : expected), "full-HP SP formula changed");
            data.sp = data.maxSP; C::DistributeSP(e, e);
            Check(spChanges == 2, "full mana did not skip regeneration");
        }
    }
    for (int delta : {-4, -3, 0, 5}) {
        Reset(); const auto source = Actor(), recipient = Actor();
        vids[10] = source; vids[20] = recipient;
        g_registry.get<BattleFixture>(source).level += delta;
        C::DistributeSP(source, recipient, 1);
        Check(g_registry.get<BattleFixture>(recipient).sp == (delta == -4 ? 0 : delta == -3 ? 2 : delta == 0 ? 6 : 10),
            "kill SP level boundary mismatch");
    }
    for (int bonus : {0, 20, 100}) {
        Reset(); const auto source = Actor(), recipient = Actor();
        vids[10] = source; vids[20] = recipient;
        g_registry.get<BattleFixture>(recipient).points[POINT_SP_REGEN] = bonus;
        C::DistributeSP(source, recipient, 1);
        Check(lastFlyType == (bonus == 0 ? FLY_SP_SMALL : bonus == 20 ? FLY_SP_MEDIUM : FLY_SP_BIG),
            "SP fly size threshold changed");
    }
    for (bool retireRecipient : {false, true}) {
        Reset(); const auto source = Actor(), recipient = Actor(); vids[10] = source; vids[20] = recipient;
        onFly = [&] { g_registry.destroy(retireRecipient ? recipient : source); };
        C::DistributeSP(source, recipient, 1);
        Check(spChanges == 0, "SP delivery continued after fly callback retirement");
    }
    Reset(); tick = 10000; const auto source = Actor(), recipient = Actor();
    auto& data = g_registry.get<BattleFixture>(recipient); data.job = JOB_SHAMAN;
    g_registry.get<BattleFixture>(source).maxSP = 2000;
    C::DistributeSP(source, recipient);
    Check(data.sp == 70, "caster source-based maximum changed");
    data.sp = 0; data.points[POINT_SP_REGEN] = INT64_MAX; C::DistributeSP(source, recipient);
    Check(data.sp == data.maxSP, "extreme SP bonus overflowed");
    data.points[POINT_SP_REGEN] = INT64_MIN; data.sp = 1; C::DistributeSP(source, recipient);
    Check(data.sp == 0, "negative SP bonus overflowed");
    const int previous = spChanges; g_registry.destroy(source);
    C::DistributeSP(source, recipient); C::DistributeSP(recipient, source);
    C::DistributeSP(recipient, entt::null); C::DistributeSP(g_registry.create(), recipient);
    Check(spChanges == previous, "invalid SP participants were accepted");
}
}
void ZeroExpKillCreditChecks() {
    Reset();
    const auto objective=Actor(), first=Actor(), second=Actor(), wrongMap=Actor(), away=Actor(), stale=Actor();
    for (auto e:{objective,first,second,wrongMap,away,stale}) g_registry.emplace<ecs::TagCharacter>(e);
    auto& ledger=C::DamageLedgerOf(objective).entries;
    ledger[first].totalDamage=30;ledger[second].totalDamage=70;
    ledger[wrongMap].totalDamage=1000;g_registry.get<BattleFixture>(wrongMap).map=3;
    ledger[away].totalDamage=2000;g_registry.get<BattleFixture>(away).x=6000;
    ledger[stale].totalDamage=3000;g_registry.destroy(stale);
    Check(C::DistributeExp(objective)==second,"zero EXP objective lost kill credit or credited another map");
    Check(g_registry.get<BattleFixture>(objective).exp==0 && spChanges==0,"zero EXP objective ran reward-point delivery");
    C::ClearDamageLedger(objective);
    Check(C::DistributeExp(objective)==entt::null,"cleanup without contributions invented kill credit");
    Check(C::DistributeExp(entt::null)==entt::null,"invalid objective received credit");
}
void FollowingAnExistingDestinationDoesNotAlternateStandOffPoints() {
    Reset(); followGeometry = true;
    const auto mob = Actor(), victim = Actor();
    g_registry.remove<ecs::TagPC>(mob);
    g_registry.emplace<ecs::TagMonster>(mob);
    g_registry.emplace<FollowFixture>(mob);
    g_registry.emplace<ecs::AttackPositionTimer>(mob, tick);
    g_registry.get<BattleFixture>(victim).x = 2000;
    CMob prototype {};
    prototype.m_table.dwVnum = 5122;
    prototype.m_table.wAttackRange = 850;
    prototype.m_table.bBattleType = BATTLE_TYPE_RANGE;
    mobProtoTable[5122] = &prototype;
    g_registry.emplace<ecs::MobDataRef>(mob, &prototype, 5122u);
    Check(C::Follow(mob, victim, 680), "ranged pursuit did not start");
    const auto start = g_registry.get<ecs::MovementState>(mob).moveStartTime;
    for (int pulse = 0; pulse < 20; ++pulse) {
        tick += 40;
        const bool primary = C::Follow(mob, victim, 680);
        if (!primary) C::Follow(mob, victim, 765); // GotoNearTarget's fallback.
        Check(primary, "active primary chase was reported as a failure and invoked the fallback");
    }
    const auto& probe = g_registry.get<FollowFixture>(mob);
    Check(probe.acceptedMoves == 1 && probe.movePackets == 1 &&
        g_registry.get<ecs::MovementDestination>(mob).x == 1320 &&
        g_registry.get<ecs::MovementState>(mob).moveStartTime == start,
        "unchanged chase restarted its timer or spammed alternating movement packets");
    g_registry.get<BattleFixture>(victim).x += 100;
    Check(C::Follow(mob, victim, 680) && probe.acceptedMoves == 2 && probe.movePackets == 2 &&
        g_registry.get<ecs::MovementDestination>(mob).x == 1420,
        "a changed victim position could not retarget the chase");
}

namespace {
entt::entity TimerActor(bool player = false, bool dead = true) {
    timerContext = true;
    const auto actor = Actor();
    if (!player) { g_registry.remove<ecs::TagPC>(actor); g_registry.emplace<ecs::TagMonster>(actor); }
    g_registry.emplace<ecs::TagCharacter>(actor);
    g_registry.emplace<ecs::CharacterType>(actor, uint8_t(player ? CHAR_TYPE_PC : CHAR_TYPE_MONSTER));
    g_registry.emplace<TimerProbe>(actor);
    g_registry.emplace<ecs::MobInstanceState>(actor);
    g_registry.emplace<ecs::AIFlags>(actor);
    auto& status = g_registry.emplace<ecs::StatusFlags>(actor);
    status.isDead = dead;
    if (dead) g_registry.emplace<ecs::DeadTag>(actor);
    g_registry.get<ecs::CharacterRuntimeFlagsComponent>(actor).position = dead ? POS_DEAD : POS_STANDING;
    g_registry.get<BattleFixture>(actor).hp = dead ? 0 : 500;
    vids[2500u + entt::to_entity(actor)] = actor;
    return actor;
}
void TimerRun(int relativePulse) {
    timerHeart.pulse = static_cast<int>(timerPulseBase + relativePulse);
    ct::Update(timerPulseBase + relativePulse);
}
struct TimerEvents {
    entt::scoped_connection deathConnection{g_dispatcher.sink<ecs::EvCharDead>().connect<&TimerEvents::Death>(*this)};
    entt::scoped_connection stunConnection{g_dispatcher.sink<ecs::EvStunBegin>().connect<&TimerEvents::Stun>(*this)};
    void Death(const ecs::EvCharDead& event) {
        AssertActor(event.victim);
        Check(event.killer == entt::null && !ct::Read(event.victim, ct::Kind::Death),
            "death notice preceded consumption of its armed task");
        ++timerDeathNotices;
        if (onTimerDeath) { const auto callback = onTimerDeath; callback(event.victim); }
    }
    void Stun(const ecs::EvStunBegin& event) {
        AssertActor(event.entity);
        Check(event.durationMs == 3000 && !ct::Read(event.entity, ct::Kind::Stun) &&
            !g_registry.all_of<ecs::StunTag>(event.entity) && !g_registry.get<ecs::StatusFlags>(event.entity).isStunned,
            "stun notice preceded task consumption or stun-state clear");
        ++timerStunNotices;
        if (onTimerStun) { const auto callback = onTimerStun; callback(event.entity); }
    }
};
void NativeDeathTimers() {
    TimerEvents events;
    for (const bool immediate : {false, true}) {
        Reset(); const auto actor = TimerActor();
        Check(C::StartDeathTimer(actor, immediate), "actual death timer helper refused a committed corpse");
        const auto timer = *ct::Read(actor, ct::Kind::Death);
        const int delay = immediate ? 1 : 25;
        Check(ct::Remaining(timer) == delay && ct::Size() == 1, "death cleanup deadline changed");
        TimerRun(delay - 1);
        Check(g_registry.valid(actor) && timerDeathNotices == 0 && timerDestroys == 0,
            "death cleanup ran before its exact deadline");
        TimerRun(delay);
        Check(!g_registry.valid(actor) && timerDeathNotices == 1 && timerDestroys == 1 && !ct::Current(timer) && ct::Size() == 0,
            "death cleanup did not publish once and retire the NPC");
    }
    Reset(); auto actor = TimerActor(true);
    Check(C::StartDeathTimer(actor, false), "player death timer helper refused a corpse");
    TimerRun(25);
    Check(g_registry.valid(actor) && C::IsDead(actor) && timerDeathNotices == 1 && timerDestroys == 0 &&
        !ct::Read(actor, ct::Kind::Death), "death cleanup destroyed a PC or stranded its slot");

    Reset(); actor = TimerActor(); timerReviver = true;
    Check(C::StartDeathTimer(actor, false), "reviver timer refused");
    TimerRun(25);
    Check(g_registry.valid(actor) && !C::IsDead(actor) && C::IsRevive(actor) &&
        g_registry.get<BattleFixture>(actor).hp == 1000 && timerReencodes == 1 && timerDestroys == 0 &&
        AIHelpers::IsAggressive(actor) && !ct::Read(actor, ct::Kind::Death), "party reviver path lost health/posture/appearance/aggression");
    g_registry.emplace<ecs::DeadTag>(actor); g_registry.get<ecs::StatusFlags>(actor).isDead = true;
    g_registry.get<ecs::CharacterRuntimeFlagsComponent>(actor).position = POS_DEAD;
    Check(C::StartDeathTimer(actor, false), "already-revived corpse timer refused");
    TimerRun(50);
    Check(!g_registry.valid(actor) && timerDestroys == 1 && timerReencodes == 1,
        "party reviver revived the same monster twice");

    Reset(); actor = TimerActor();
    Check(C::StartDeathTimer(actor, false), "cancel fixture timer refused");
    const auto cancelled = *ct::Read(actor, ct::Kind::Death);
    ct::Cancel(actor, ct::Kind::Death); TimerRun(25);
    Check(g_registry.valid(actor) && timerDeathNotices == 0 && !ct::Current(cancelled), "cancelled death callback still executed");
    Check(C::StartDeathTimer(actor, false), "revive-before-deadline timer refused");
    const auto revived = *ct::Read(actor, ct::Kind::Death);
    ecs::PlayerRuntime::SetPosition(actor, POS_STANDING); TimerRun(50);
    Check(g_registry.valid(actor) && !C::IsDead(actor) && timerDeathNotices == 0 && !ct::Current(revived),
        "revived actor retained an armed corpse cleanup");

    Reset(); actor = TimerActor(); Check(C::StartDeathTimer(actor, false), "recycled fixture timer refused");
    const auto retired = *ct::Read(actor, ct::Kind::Death);
    g_registry.destroy(actor); const auto replacement = TimerActor();
    Check(actor != replacement && entt::to_entity(actor) == entt::to_entity(replacement), "death fixture did not recycle entity generation");
    TimerRun(25);
    Check(g_registry.valid(replacement) && timerDeathNotices == 0 && !ct::Current(retired), "old cleanup reached a recycled actor");

    for (int action : {0, 1, 2}) {
        Reset(); actor = TimerActor(); Check(C::StartDeathTimer(actor, false), "notice reentry timer refused");
        const auto old = *ct::Read(actor, ct::Kind::Death);
        std::optional<ct::Snapshot> successor;
        onTimerDeath = [&](entt::entity current) {
            onTimerDeath = {};
            if (action == 0) g_registry.destroy(current);
            if (action == 1) ecs::PlayerRuntime::SetPosition(current, POS_STANDING);
            if (action == 2) { Check(C::StartDeathTimer(current, false), "notice could not install a successor"); successor = ct::Read(current, ct::Kind::Death); }
        };
        TimerRun(25);
        Check(timerDeathNotices == 1 && timerDestroys == 0 && !ct::Current(old), "old corpse callback continued after notice reentry");
        if (action == 0) Check(!g_registry.valid(actor), "notice failed to retire owner");
        if (action == 1) Check(g_registry.valid(actor) && !C::IsDead(actor), "notice revival was overwritten");
        if (action == 2) {
            Check(successor && successor->task != old.task && ct::Current(*successor) && ct::Remaining(*successor) == 25,
                "old cleanup cleared its notice-created successor");
            TimerRun(50); Check(!g_registry.valid(actor) && timerDestroys == 1 && timerDeathNotices == 2, "successor cleanup did not execute");
        }
    }
    for (int stage : {3, 4, 5, 6}) {
        Reset(); actor = TimerActor(); timerReviver = true;
        Check(C::StartDeathTimer(actor, false), "reviver reentry timer refused");
        const auto old = *ct::Read(actor, ct::Kind::Death);
        onTimerStage = [=](entt::entity current, int at) { if (at == stage) g_registry.destroy(current); };
        TimerRun(25);
        Check(!g_registry.valid(actor) && !ct::Current(old) && timerDestroys == 0,
            "reviver callback continued through a retired actor");
    }
    Reset(); actor = TimerActor(); Check(C::StartDeathTimer(actor, false), "throwing death timer refused");
    const auto failing = *ct::Read(actor, ct::Kind::Death);
    onTimerDeath = [](entt::entity) { throw std::runtime_error("injected death notice failure"); };
    bool caught = false; try { TimerRun(25); } catch (const std::runtime_error&) { caught = true; }
    Check(caught && g_registry.valid(actor) && !ct::Current(failing) && !ct::Read(actor, ct::Kind::Death),
        "throwing death notice stranded a consumed task");
    onTimerDeath = {}; Check(C::StartDeathTimer(actor, false), "death timer did not restart after a callback exception");
    TimerRun(50); Check(!g_registry.valid(actor) && timerDestroys == 1, "restarted cleanup failed");
    Reset();
}
void NativeStunTimers() {
    TimerEvents events;
    Reset(); auto actor = TimerActor(true, false); C::SetInvincible(actor, true);
    C::Stun(actor); const auto timer = *ct::Read(actor, ct::Kind::Stun);
    Check(ct::Remaining(timer) == 75 && timerStunPackets == 1 && C::IsStun(actor), "stun did not arm its exact three-second countdown");
    C::Stun(actor);
    Check(ct::Read(actor, ct::Kind::Stun) == timer && timerStunPackets == 1, "repeated stun duplicated its packet or task");
    TimerRun(74); Check(timerStunNotices == 0 && g_registry.all_of<ecs::StunTag>(actor), "stun countdown expired early");
    TimerRun(75);
    Check(timerStunNotices == 1 && g_registry.valid(actor) && !ct::Current(timer) && !ct::Read(actor, ct::Kind::Stun),
        "stun did not consume once before its terminal callback");
    // Invincibility deliberately stops the unrelated full Dead/reward pipeline;
    // the tested code is the real stun scheduling, expiry and notification path.
    Reset(); actor = TimerActor(true, false); C::SetInvincible(actor, true);
    C::Stun(actor); const auto cancelled = *ct::Read(actor, ct::Kind::Stun);
    ecs::PlayerRuntime::SetPosition(actor, POS_STANDING); TimerRun(75);
    Check(timerStunNotices == 0 && !C::IsStun(actor) && !ct::Current(cancelled), "standing failed to cancel a pending stun countdown");

    Reset(); actor = TimerActor(true, false); C::SetInvincible(actor, true);
    C::Stun(actor); const auto old = *ct::Read(actor, ct::Kind::Stun);
    std::optional<ct::Snapshot> successor;
    onTimerStun = [&](entt::entity current) {
        onTimerStun = {}; ecs::PlayerRuntime::SetPosition(current, POS_STANDING);
        C::Stun(current); successor = ct::Read(current, ct::Kind::Stun);
    };
    TimerRun(75);
    Check(successor && successor->task != old.task && ct::Current(*successor) && ct::Remaining(*successor) == 75 &&
        timerStunNotices == 1 && timerStunPackets == 2, "stun expiry cleared or continued over its notice-created successor");
    for (int stage : {1, 2}) {
        Reset(); actor = TimerActor(true, false);
        onTimerStage = [=](entt::entity current, int at) { if (at == stage) g_registry.destroy(current); };
        C::Stun(actor);
        Check(!g_registry.valid(actor) && ct::Size() == 0, "stun preparation retired actor but still published a timer");
    }
    Reset(); actor = TimerActor(true, false); C::SetInvincible(actor, true);
    C::Stun(actor); const auto stale = *ct::Read(actor, ct::Kind::Stun);
    g_registry.destroy(actor); const auto replacement = TimerActor(true, false);
    TimerRun(75);
    Check(g_registry.valid(replacement) && timerStunNotices == 0 && !ct::Current(stale) && !C::IsStun(replacement),
        "stale stun countdown touched a recycled actor");
    Reset();
}
}

int main() {
    try {
        CHARACTER_MANAGER characters;CMobManager mobs;
        FollowingAnExistingDestinationDoesNotAlternateStandOffPoints();
        ZeroExpKillCreditChecks();
        NativeSPRecoveryChecks(); AlignmentChecks(); CallbackChecks(); ModeChecks(); MultiplierAndValidityChecks();
        BattleTargetChecks(); AggroSwitchChecks(); AttackHandleChecks();
        DeathHandleChecks(); StoneOwnershipChecks(); DeathStateChecks(); LivenessChecks(); FlyTargetChecks(); BattleMathChecks(); TypedPolymorphDamageChecks(); BattleAffectChecks(); AttackAuditChecks(); InteractionCounterChecks();
        NativeDeathTimers(); NativeStunTimers();
        std::cout << "Combat state checks passed: " << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

namespace nexoria::benchmark {
void RecordMiss(entt::entity,entt::entity,uint8_t,std::string_view) noexcept {}
void RecordDamage(entt::entity,entt::entity,int64_t,int64_t,uint8_t,bool,bool) noexcept {}
}
double ecs::PointSystem::GetPrecise(entt::entity e,uint8_t type){return static_cast<double>(Get(e,type));}
void ecs::PointSystem::ChangePrecise(entt::entity e,uint8_t type,double amount,bool delta,bool broadcast){Change(e,type,static_cast<int64_t>(amount),delta,broadcast);}

// These ordinary combatants have no pending book, revival item, gathering tool or dungeon encounter.
bool DeferTypedBookMutation(entt::entity, std::function<void()>) { return false; }
bool RequestTypedDeathProtection(entt::entity, std::function<void(bool)>) { return false; }
uint64_t EquippedFieldTool(entt::entity, auriga::item::ToolKind) { return 0; }
int64_t WarriorExpansion::ReduceIncoming(entt::entity, entt::entity, int64_t damage, uint8_t) { return damage; }
bool CHARACTER_MANAGER::RollAurigaCoinEvent(entt::entity) { return false; }
std::shared_ptr<const auriga::item::ItemCatalog> auriga::item::runtime::CurrentDropCatalog() noexcept { return {}; }
CLostCastleDungeon& CLostCastleDungeon::instance() { static CLostCastleDungeon dungeon; return dungeon; }
bool CLostCastleDungeon::IsCloneVID(uint32_t) const { return false; }
bool CLostCastleDungeon::CheckCloneDamage(entt::entity, entt::entity) const { return true; }
void CLostCastleDungeon::OnMobKilled(entt::entity, entt::entity) {}
void CLostCastleDungeon::OnCloneDeath(entt::entity) { UnexpectedService(__func__); }

// Dedicated inactive transaction boundaries; native domain tests cover settlement.
void CancelTypedTrade(entt::entity) {}
bool HasTypedCostumeTransfer(entt::entity) { return false; }
bool CloseTypedCostumeTransfer(entt::entity) { UnexpectedService(__func__); }
void CloseTypedShop(entt::entity) {}
bool ComputeTypedDropRate(entt::entity,entt::entity,double&,int&) { UnexpectedService(__func__); }
void QueueTypedGold(entt::entity,std::uint64_t) { UnexpectedService(__func__); }
void ecs::SessionSystem::SetSafeboxOpen(entt::entity,bool) { UnexpectedService(__func__); }
