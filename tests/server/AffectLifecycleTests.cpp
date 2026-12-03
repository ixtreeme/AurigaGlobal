#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/entity/char.h"
#include "../../SRC/Server/GameServer/item/TypedEquipment.hpp"
#include "../../SRC/Server/GameServer/item/ItemStore.hpp"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/components/status_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/AffectSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/NetworkSyncSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include "TimerTestHarness.hpp"
#include <functional>
#include <iostream>
#include <stdexcept>
#include "../../SRC/Server/GameServer/ecs/components/movement_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/character_runtime_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/AffectSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/QuestSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/NetworkSyncSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MountSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/VisibilitySystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SkillSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/EntityInvariants.hpp"
#include "../../SRC/Server/GameServer/combat/affect.h"
#include "../../SRC/Server/GameServer/world/arena.h"
#include "../../SRC/Server/GameServer/core/buffer_manager.h"
#include "../../SRC/Server/GameServer/entity/char.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/core/config.h"
#include "../../SRC/Server/GameServer/core/constants.h"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/network/desc_client.h"
#include "../../SRC/Server/GameServer/combat/battle.h"
#include "../../SRC/Server/GameServer/guild/guild.h"
#include "../../SRC/Server/GameServer/pet/horsename_manager.h"
#include "../../SRC/Server/GameServer/core/locale_service.h"
#include "../../SRC/Server/GameServer/core/lua_incl.h"
#include "../../SRC/Server/GameServer/core/packet.h"
#include "../../SRC/Server/GameServer/quest/questmanager.h"
#include "../../SRC/Server/GameServer/social/party.h"
#include "../../SRC/Server/GameServer/core/utils.h"
#include "../../SRC/Server/GameServer/ecs/EntityFactory.hpp"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/components/dirty_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/status_components.hpp"
#include "../../SRC/Server/GameServer/ecs/events.hpp"
#include "../../SRC/Server/GameServer/ecs/EventDispatcher.hpp"
#include <Core/Logging.hpp>

entt::registry g_registry;
entt::dispatcher g_dispatcher;
// This fixture tests affect state; the paired live pet test checks the actual
// final equipment snapshot after delayed login affects have been restored.
void SendTypedEquipment(entt::entity) {}
void ResumeTypedCompanionSummon(entt::entity) {}
namespace A = AffectSystem;
namespace {
int checks = 0, computes = 0, packets = 0;
std::function<void(entt::entity, uint8_t, int64_t)> onChange;
std::function<void(entt::entity)> onCompute;
std::function<void(entt::entity)> onUpdate, onSync;
std::function<void()> onSchedule;
std::function<void(uint8_t)> onClientPacket, onDBPacket;
timer_test::Harness timerHarness;
std::vector<ecs::timers::Handle> scheduled;
int schedules = 0, cancels = 0, syncs = 0, chats = 0;
bool failSchedule = false, equipmentTick = false;
bool periodicTick = false;
bool deferredLoginFixture = false;
int damageCalls = 0;
std::function<bool(entt::entity)> onDamage;
int64_t nowSeconds = 1000;
std::array<int, PREMIUM_MAX_NUM> premiumRemaining{};
int hairDeadline = 0, horseDeadline = 0, hairResets = 0;
std::function<void(entt::entity)> onPart, onQuest;
std::function<void(entt::entity, bool)> onHorse;
std::vector<bool> horseCalls;
std::vector<TPacketUpdateHorseName> horsePackets;
entt::entity connected = entt::null;
DESC* client = nullptr;
std::vector<TPacketGCAffectAdd> clientAdds;
std::vector<TPacketGCAffectRemove> clientRemoves;
std::vector<uint8_t> dbHeaders;
std::map<std::pair<uint32_t, uint8_t>, TPacketGDAddAffect> storedAffects;
struct TestPoints { std::array<int64_t, POINT_MAX_NUM> values{}; };
void Check(bool value, const char* why) { ++checks; if (!value) throw std::runtime_error(why); }
[[noreturn]] void UnexpectedService(const char* name) { throw std::runtime_error(name); }
entt::entity Actor() {
    const auto e = g_registry.create();
    g_registry.emplace<ecs::TagPC>(e);
    g_registry.emplace<ecs::AffectList>(e);
    g_registry.emplace<TestPoints>(e);
    return e;
}
CAffect Value(uint32_t type = AFFECT_STR, int32_t value = 10, uint8_t point = POINT_ST) {
    return {type, point, static_cast<double>(value), AFF_SLOW, 60, 0};
}
// The stored value behind an id the caller expects to be live.
CAffect& Live(entt::entity e, A::AffectId affect) {
    CAffect* live = A::Resolve(e, affect);
    Check(live != nullptr, "affect still stored");
    return *live;
}
void StorageChecks() {
    const auto e = Actor(), other = Actor();
    const auto affect = A::Attach(e, Value());
    Check(affect && A::FindAffect(e, AFFECT_STR) == A::Resolve(e, affect), "authoritative lookup");
    Check(A::FindAffect(e, AFFECT_STR, POINT_ST, 10) == A::Resolve(e, affect), "value lookup");
    Check(A::IdOf(e, A::FindAffect(e, AFFECT_STR)) == affect && !A::IdOf(other, A::Resolve(e, affect)) &&
        !A::IdOf(e, nullptr), "a stored address names its slot in its owner only");
    Check(!A::FindAffect(e, AFFECT_STR, POINT_DX), "apply filter");
    Check(!A::FindAffect(e, AFFECT_STR, POINT_ST, 11), "value filter");
    Check(!A::Detach(other, affect) && !A::Resolve(other, affect), "foreign affect rejected");
    Check(!A::RemoveAffect(other, A::Resolve(e, affect)), "foreign removal rejected");
    Check(A::Snapshot(e).size() == 1, "foreign removal preserved owner");
    const auto batch = A::Snapshot(e);
    Live(e, affect).lDuration = 7;
    const auto detached = A::Detach(e, affect);
    Check(detached && detached->lDuration == 7, "detach hands back the stored value");
    Check(!A::Detach(e, affect) && !A::Resolve(e, affect) && A::Snapshot(e).empty(), "double detach rejected");
    Check(batch.size() == 1 && batch.front().id == affect && batch.front().value.lDuration == 60,
        "a snapshot is a copy of the slots");
    const auto again = A::Attach(e, Value());
    Check(again && again != affect && !A::Resolve(e, affect), "an identical new record gets a new id");
    g_registry.destroy(e);
    Check(!A::Resolve(e, again) && !A::Detach(e, again), "a destroyed owner resolves nothing");
    const auto recycled = Actor();
    Check(entt::to_entity(e) == entt::to_entity(recycled) && e != recycled, "versioned reuse fixture");
    Check(!A::Attach(e, Value()) && A::Snapshot(e).empty(), "stale owner rejected");
    Check(A::Snapshot(recycled).empty() && !A::Resolve(recycled, again), "replacement owner untouched");
    const auto bare = g_registry.create();
    g_registry.emplace<ecs::AffectList>(bare);
    Check(!A::Attach(bare, Value()), "non-character rejected");
    Check(!A::Attach(entt::null, Value()), "null owner rejected");
}
void FlagAndPointChecks() {
    const auto e = Actor();
    for (uint32_t flag = 1; flag < AFF_BITS_MAX; ++flag) {
        A::SetFlag(e, flag);
        Check(A::IsAffectFlag(e, flag), "set flag in both words");
        A::SetFlag(e, flag, false);
        Check(!A::IsAffectFlag(e, flag), "reset flag in both words");
    }
    A::SetFlag(e, AFF_YMIR);
    const auto flags = A::GetFlags(e);
    for (const uint32_t flag : {0u, static_cast<uint32_t>(AFF_BITS_MAX), 100000u, UINT32_MAX}) {
        A::SetFlag(e, flag);
        Check(!A::IsAffectFlag(e, flag), "invalid bit rejected");
        Check(A::GetFlags(e) == flags, "invalid bit does not change other bits");
    }
    Check(!A::IsLoaded(e), "initially unloaded");
    A::SetLoaded(e, true); Check(A::IsLoaded(e), "loaded flag authoritative");
    A::SetLoaded(e, false); Check(!A::IsLoaded(e), "logout clears loaded flag");
    auto value = Value(AFFECT_STR, INT32_MIN);
    A::ComputeAffect(e, value, true);
    Check(ecs::PointSystem::Get(e, POINT_ST) == INT32_MIN, "minimum signed bonus applied");
    A::ComputeAffect(e, value, false);
    Check(ecs::PointSystem::Get(e, POINT_ST) == 0, "minimum signed bonus widened before negation");
    value.dwFlag = UINT32_MAX;
    A::ComputeAffect(e, value, true);
    Check(A::GetFlags(e) == flags, "item ID flag not interpreted as a bit");
    A::ComputeAffect(e, value, false);
    value = Value(GUILD_SKILL_START);
    A::ComputeAffect(e, value, true);
    Check(ecs::PointSystem::Get(e, POINT_ST) == 0, "guild effect requires a guild at war");
    if (POINT_MAX_NUM <= UINT8_MAX) {
        value.bApplyOn = static_cast<uint8_t>(POINT_MAX_NUM);
        Check(!A::Attach(e, value), "invalid apply rejected by storage");
        A::ComputeAffect(e, value, true);
        Check(ecs::PointSystem::Get(e, POINT_ST) == 0, "invalid apply has no side effect");
    }
    g_registry.destroy(e);
    A::ComputeAffect(e, Value(), true); A::SetFlag(e, AFF_YMIR); A::SetLoaded(e, true);
    Check(!A::IsLoaded(e) && !A::IsAffectFlag(e, AFF_YMIR), "stale metadata writes ignored");
}
void RefreshChecks() {
    auto e = Actor();
    const auto first = A::Attach(e, Value());
    const auto second = A::Attach(e, Value(AFFECT_DEX, -3, POINT_DX));
    g_registry.get<ecs::AffectList>(e).affects.push_back({first, Value()});
    g_registry.get<ecs::AffectList>(e).affects.push_back({});
    onChange = [](entt::entity actor, uint8_t, int64_t) { A::RefreshAffect(actor); };
    A::RefreshAffect(e); onChange = {};
    Check(ecs::PointSystem::Get(e, POINT_ST) == 10 && ecs::PointSystem::Get(e, POINT_DX) == -3,
        "deduplicated refresh and nested refresh guard");
    Check(g_registry.get<ecs::AffectList>(e).refreshToken == 0, "guard released");

    e = Actor();
    A::Attach(e, Value());
    auto next = A::Attach(e, Value(AFFECT_DEX, 30));
    onChange = [&](entt::entity actor, uint8_t, int64_t) {
        onChange = {};
        Check(A::Detach(actor, next).has_value(), "nested removal of the next entry");
        Check(A::Attach(actor, Value(AFFECT_DEX, 30)) != next, "identical replacement gets a new id");
    };
    A::RefreshAffect(e); onChange = {};
    Check(ecs::PointSystem::Get(e, POINT_ST) == 10, "removed next entry skipped, its replacement not replayed");
    Check(!A::Resolve(e, next) && A::Snapshot(e).size() == 2, "removed id stays dead");

    e = Actor(); A::Attach(e, Value());
    next = A::Attach(e, Value(AFFECT_DEX, 30));
    onChange = [&](entt::entity actor, uint8_t, int64_t) { Live(actor, next).lApplyValue = 50; };
    A::RefreshAffect(e); onChange = {};
    Check(ecs::PointSystem::Get(e, POINT_ST) == 10, "overwritten snapshot skipped");

    e = Actor(); A::Attach(e, Value());
    onChange = [&](entt::entity actor, uint8_t, int64_t) {
        onChange = {};
        const auto added = A::Attach(actor, Value(AFFECT_DEX, 20));
        A::ComputeAffect(actor, Live(actor, added), true);
    };
    A::RefreshAffect(e);
    Check(ecs::PointSystem::Get(e, POINT_ST) == 30, "newly applied entry not replayed by refresh");

    e = Actor(); A::Attach(e, Value()); A::Attach(e, Value(AFFECT_DEX, 30));
    entt::entity replacement = entt::null;
    onChange = [&](entt::entity actor, uint8_t, int64_t) {
        onChange = {}; g_registry.destroy(actor); replacement = Actor();
        A::Attach(replacement, Value(AFFECT_CON, 999));
    };
    A::RefreshAffect(e);
    Check(e != replacement && entt::to_entity(e) == entt::to_entity(replacement), "refresh destroys/recycles owner");
    Check(ecs::PointSystem::Get(replacement, POINT_ST) == 0, "old pass cannot affect recycled entity");

    e = Actor(); A::Attach(e, Value()); A::Attach(e, Value(AFFECT_DEX, 30));
    onChange = [&](entt::entity actor, uint8_t, int64_t) {
        onChange = {};
        g_registry.remove<ecs::AffectList>(actor);
        g_registry.emplace<ecs::AffectList>(actor);
        A::Attach(actor, Value(AFFECT_CON, 7)); A::RefreshAffect(actor);
    };
    A::RefreshAffect(e);
    Check(ecs::PointSystem::Get(e, POINT_ST) == 17, "new component pass independent of old pass");
    Check(g_registry.get<ecs::AffectList>(e).refreshToken == 0, "replacement component guard released");

    e = Actor(); A::Attach(e, Value());
    onChange = [](entt::entity, uint8_t, int64_t) { throw std::runtime_error("point service failure"); };
    bool threw = false;
    try { A::RefreshAffect(e); } catch (const std::runtime_error&) { threw = true; }
    onChange = {};
    Check(threw && g_registry.get<ecs::AffectList>(e).refreshToken == 0, "exception releases refresh guard");
    g_registry.get<TestPoints>(e).values.fill(0); A::RefreshAffect(e);
    Check(ecs::PointSystem::Get(e, POINT_ST) == 10, "refresh can run after exception");
    const auto duration = A::Snapshot(e).front().value.lDuration;
    A::UpdateAffect(g_registry, 25); AffectSystem_Update(g_registry, 25);
    Check(A::Snapshot(e).front().value.lDuration == duration, "no duplicate ECS expiry scheduler");
}
void RemovalChecks() {
    auto e = Actor(); auto affect = A::Attach(e, Value());
    A::ComputeAffect(e, Live(e, affect), true);
    CAffect* const stored = A::Resolve(e, affect);
    const int beforeCompute = computes;
    onChange = [&](entt::entity actor, uint8_t, int64_t) {
        Check(!A::Resolve(actor, affect), "detached before point callbacks");
        Check(!A::RemoveAffect(actor, stored), "nested double removal rejected");
    };
    Check(A::RemoveAffect(e, stored), "native removal"); onChange = {};
    Check(ecs::PointSystem::Get(e, POINT_ST) == 0 && computes == beforeCompute + 1, "removal applies inverse then recomputes");
    Check(!A::IsAffectFlag(e, AFF_SLOW), "removal clears flag");
    Check(!A::RemoveAffect(e, stored), "repeat removal has no side effects");
    Check(computes == beforeCompute + 1, "repeat removal does not recompute");

    for (const auto type : {AFFECT_REVIVE_INVISIBLE, AFFECT_MOUNT}) {
        affect = A::Attach(e, Value(type));
        const auto before = computes, beforePackets = packets;
        A::RemoveAffect(e, A::Resolve(e, affect));
        Check(computes == before && packets == beforePackets + 1, "revive/mount skip full recomputation");
    }
    auto& points = g_registry.get<TestPoints>(e).values;
    points[POINT_HP] = 150; points[POINT_SP] = 120;
    affect = A::Attach(e, Value()); A::RemoveAffect(e, A::Resolve(e, affect));
    Check(points[POINT_HP] == 100 && points[POINT_SP] == 80, "maximum HP/SP clamped after removal");

    e = Actor(); A::Attach(e, Value()); A::Attach(e, Value());
    onCompute = [&](entt::entity actor) { onCompute = {}; A::Attach(actor, Value(AFFECT_STR, 99)); };
    Check(A::RemoveAffect(e, static_cast<uint32_t>(AFFECT_STR)), "type removal batch");
    Check(A::Snapshot(e).size() == 1 && A::FindAffect(e, AFFECT_STR)->lApplyValue == 99,
        "type removal leaves callback additions for next operation");

    for (int callbackStage = 0; callbackStage < 3; ++callbackStage) {
        e = Actor(); affect = A::Attach(e, Value());
        g_registry.get<TestPoints>(e).values[POINT_HP] = 150;
        entt::entity replacement = entt::null;
        const auto destroy = [&](entt::entity actor) { g_registry.destroy(actor); replacement = Actor(); };
        if (callbackStage == 0)
            onChange = [&](entt::entity actor, uint8_t, int64_t) { onChange = {}; destroy(actor); };
        else if (callbackStage == 1)
            onCompute = [&](entt::entity actor) { onCompute = {}; destroy(actor); };
        else
            onChange = [&](entt::entity actor, uint8_t point, int64_t) {
                if (point == POINT_HP) { onChange = {}; destroy(actor); }
            };
        Check(A::RemoveAffect(e, A::Resolve(e, affect)), "removal tolerates owner destruction");
        Check(replacement != entt::null && replacement != e, "removal callback executed");
        Check(A::Snapshot(replacement).empty(), "removal cannot alter replacement actor");
        onChange = {}; onCompute = {};
    }
    e = Actor(); A::Attach(e, Value(AFFECT_STUN)); A::Attach(e, Value(AFFECT_SLOW));
    A::Attach(e, Value(AFFECT_STR)); A::Attach(e, Value(AFFECT_BLOCK_CHAT));
    A::RemoveBadAffects(e);
    Check(!A::FindAffect(e, AFFECT_STUN) && !A::FindAffect(e, AFFECT_SLOW), "bad affects removed natively");
    Check(A::FindAffect(e, AFFECT_STR) != nullptr, "good affect survives bad removal");
    A::RemoveGoodAffects(e);
    Check(!A::FindAffect(e, AFFECT_STR) && A::FindAffect(e, AFFECT_BLOCK_CHAT), "good removal preserves unrelated types");
}
bool Add(entt::entity e, int value = 10, uint32_t type = AFFECT_STR,
    uint8_t apply = POINT_ST, uint32_t flag = 0, bool overwrite = true, bool cube = false, int duration = 60) {
    return A::AddAffect(e, type, apply, value, flag, duration, 0, overwrite, cube);
}
void ResetPublication() {
    clientAdds.clear(); clientRemoves.clear(); dbHeaders.clear(); storedAffects.clear();
    onClientPacket = {}; onDBPacket = {}; onUpdate = {}; onChange = {}; onCompute = {}; onSync = {}; onSchedule = {};
    onPart = {}; onQuest = {}; onHorse = {}; horseCalls.clear(); horsePackets.clear();
}
void RetiredItemChecks() {
    auto e=Actor();
    for (uint32_t type : {304u,305u,534u,535u,536u,537u,539u,567u,586u,587u,589u,590u,600u}) {
        Check(!A::Attach(e,Value(type)) && !Add(e,10,type),"retired item affect was admitted");
        Check(A::Snapshot(e).empty(),"retired item affect altered state");
    }
    for (uint32_t type : {4u,63u,500u,588u,601u}) {
        const auto id=A::Attach(e,Value(type));
        Check(id!=0,"ordinary or neighboring affect was retired"); A::Detach(e,id);
    }
    g_registry.destroy(e);
}
void AddChecks() {
    auto e = Actor();
    const int retiredSchedules = schedules, retiredComputes = computes;
    for (uint32_t type : {540u, 541u, 542u, 563u, 564u, 565u, 566u}) {
        Check(!A::Attach(e, Value(type)) && !Add(e, 1000, type), "retired affect reactivated");
        Check(A::Snapshot(e).empty() && ecs::PointSystem::Get(e, POINT_ST) == 0 &&
            schedules == retiredSchedules && computes == retiredComputes,
            "retired affect changed points or started a timer");
    }
    const int before = schedules;
    Check(Add(e), "entity-only add without descriptor");
    Check(ecs::PointSystem::Get(e, POINT_ST) == 10, "native add points");
    Check(Add(e, 25), "overwrite existing affect");
    Check(A::Snapshot(e).size() == 1 && ecs::PointSystem::Get(e, POINT_ST) == 25, "overwrite reverses old bonus once");
    Check(schedules == before + 1, "adds reuse a single timer");
    Check(Add(e, 5, AFFECT_STR, POINT_DX, 0, true, true), "cube second apply slot");
    Check(A::Snapshot(e).size() == 2 && ecs::PointSystem::Get(e, POINT_DX) == 5, "cube preserves different apply slot");
    Check(Add(e, 9, AFFECT_STR, POINT_DX, 0, true, true), "cube overwrite matching apply");
    Check(ecs::PointSystem::Get(e, POINT_DX) == 9, "cube inverse and new points");
    Check(Add(e, 2, AFFECT_STR, POINT_ST, 0, false), "non-overwrite stack");
    Check(A::Snapshot(e).size() == 3 && ecs::PointSystem::Get(e, POINT_ST) == 27, "non-overwrite preserves existing records");
    Check(Add(e, 1, AFFECT_DEX, POINT_DX, 0, true, false, 0), "zero duration normalized");
    Check(A::FindAffect(e, AFFECT_DEX)->lDuration == 1, "one-second minimum for zero duration");
    if (POINT_MAX_NUM <= UINT8_MAX)
        Check(!Add(e, 1, AFFECT_STR, static_cast<uint8_t>(POINT_MAX_NUM)), "invalid apply rejected before overwrite");
    g_registry.destroy(e);
    Check(!Add(e) && !Add(entt::null), "stale/null add rejected");
    e = Actor(); failSchedule = true;
    Check(!Add(e) && A::Snapshot(e).empty() && ecs::PointSystem::Get(e, POINT_ST) == 0,
        "failed scheduling grants no affect or points");
    failSchedule = false; Check(Add(e), "scheduling failure can be retried");

    e = Actor(); Add(e, 5);
    onChange = [&](entt::entity actor, uint8_t, int64_t amount) {
        if (amount < 0) { onChange = {}; Check(Add(actor, 77), "nested overwrite during old bonus removal"); }
    };
    Check(!Add(e, 20), "obsolete outer overwrite stopped before attachment");
    Check(A::Snapshot(e).size() == 1 && A::FindAffect(e, AFFECT_STR)->lApplyValue == 77 &&
        ecs::PointSystem::Get(e, POINT_ST) == 77, "nested replacement wins");
    e = Actor(); Add(e, 5);
    onChange = [&](entt::entity actor, uint8_t, int64_t amount) {
        if (amount < 0) { onChange = {}; A::RemoveAffect(actor, static_cast<uint32_t>(AFFECT_STR)); }
    };
    Check(!Add(e, 20) && A::Snapshot(e).empty(), "remove request in replacement gap cancels outer add");
    e = Actor();
    onUpdate = [&](entt::entity actor) { onUpdate = {}; A::RemoveAffect(actor, static_cast<uint32_t>(AFFECT_STR)); };
    Check(!Add(e) && A::Snapshot(e).empty(), "callback removal cancels add publication");

    for (int stage = 0; stage < 3; ++stage) {
        e = Actor(); entt::entity replacement = entt::null;
        const auto destroy = [&] { g_registry.destroy(e); replacement = Actor(); };
        if (stage == 0) onSchedule = [&] { onSchedule = {}; destroy(); };
        if (stage == 1) onChange = [&](entt::entity, uint8_t, int64_t) { onChange = {}; destroy(); };
        if (stage == 2) onUpdate = [&](entt::entity) { onUpdate = {}; destroy(); };
        Check(!Add(e), "destroyed owner aborts add");
        Check(replacement != e && A::Snapshot(replacement).empty(), "recycled owner is untouched");
    }
    e = Actor();
    g_registry.emplace<ecs::Position>(e, 100, 200, 0);
    g_registry.emplace<ecs::MovementDestination>(e, 300, 400);
    auto& movement = g_registry.emplace<ecs::MovementState>(e);
    movement.moveDuration = 500; movement.moveStartTime = 99;
    g_registry.emplace<ecs::CharacterRuntimeFlagsComponent>(e).position = POS_FIGHTING;
    const int beforeSync = syncs;
    Check(Add(e, 0, AFFECT_STUN, POINT_NONE, AFF_STUN), "native stun add");
    Check(!g_registry.all_of<ecs::MovementDestination>(e) && movement.moveDuration == 0 && movement.moveStartTime == 0,
        "stun aborts destination and timing");
    Check(g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position == POS_STANDING && syncs == beforeSync + 1,
        "stun leaves fighting posture and publishes sync");
    Check(Add(e, 0, AFFECT_STUN, POINT_NONE, AFF_STUN) && syncs == beforeSync + 1, "stationary stun sends no movement sync");
    e = Actor();
    Add(e, 5, SKILL_GEOMKYUNG, POINT_ST, AFF_GEOMGYEONG);
    Add(e, 7, SKILL_GWIGEOM, POINT_ST, AFF_GWIGUM);
    Check(Add(e, 0, AFFECT_POLYMORPH, POINT_NONE), "polymorph add");
    Check(!A::FindAffect(e, SKILL_GEOMKYUNG) && !A::FindAffect(e, SKILL_GWIGEOM), "polymorph removes conflicting buffs");
}
void TimerChecks() {
    auto e = Actor();
    Check(A::StartAffectEvent(e), "native timer start");
    auto timer = g_registry.get<ecs::AffectTickState>(e).timer;
    const auto count = schedules;
    Check(A::StartAffectEvent(e) && schedules == count, "idempotent timer start");
    Check(static_cast<char_event_info*>(timerHarness.Info(timer))->ch == e, "timer carries versioned entity only");
    A::StopAffectEvent(e);
    Check(!timerHarness.Valid(timer) && !g_registry.get<ecs::AffectTickState>(e).timer, "timer stopped and slot cleared");
    A::StartAffectEvent(e);
    auto replacement = g_registry.get<ecs::AffectTickState>(e).timer;
    Check(timerHarness.Invoke(timer) == 0 && g_registry.get<ecs::AffectTickState>(e).timer == replacement,
        "old callback cannot stop replacement timer");
    g_registry.destroy(e);
    Check(!timerHarness.Valid(replacement) && timerHarness.Invoke(replacement) == 0, "entity destruction cancels timer and rejects stale callback");
    e = Actor();
    onSchedule = [&] { Check(!A::StartAffectEvent(e), "recursive start cannot report an uninstalled timer"); };
    const auto before = schedules;
    Check(A::StartAffectEvent(e) && schedules == before + 1, "recursive start does not allocate duplicate timer");
    onSchedule = {};
    timer = g_registry.get<ecs::AffectTickState>(e).timer;
    g_registry.remove<ecs::AffectTickState>(e);
    Check(!timerHarness.Valid(timer), "component removal cancels timer");
    onSchedule = [&] {
        onSchedule = {};
        Check(!Add(e), "nested add cannot use a pending timer");
        A::StopAffectEvent(e);
    };
    Check(!A::StartAffectEvent(e) && A::Snapshot(e).empty(), "cancelled pending creation grants no nested affect");
    onSchedule = [&] { onSchedule = {}; A::StopAffectEvent(e); A::StartAffectEvent(e); };
    Check(!A::StartAffectEvent(e), "superseded pending start rejected");
    Check(g_registry.get<ecs::AffectTickState>(e).timer && timerHarness.Valid(g_registry.get<ecs::AffectTickState>(e).timer),
        "new timer survives outer start completion");
    timer = g_registry.get<ecs::AffectTickState>(e).timer;
    Check(timerHarness.Invoke(timer) == 0 && !timerHarness.Valid(timer), "unmigrated tick leaf absent: stop safely");
    A::StartAffectEvent(e);
    timer = g_registry.get<ecs::AffectTickState>(e).timer;
    g_registry.remove<ecs::AffectList>(e);
    Check(timerHarness.Invoke(timer) == 0 && !g_registry.get<ecs::AffectTickState>(e).timer,
        "missing affect storage clears the stopped timer slot");
    g_registry.emplace<ecs::AffectList>(e);
    Check(A::StartAffectEvent(e) && g_registry.get<ecs::AffectTickState>(e).timer != timer,
        "recreated affect storage can start a fresh timer");
    // EnTT moves the last component into an erased slot. Moving is not cancellation.
    const auto a = Actor(), b = Actor(); A::StartAffectEvent(a); A::StartAffectEvent(b);
    timer = g_registry.get<ecs::AffectTickState>(b).timer;
    g_registry.remove<ecs::AffectTickState>(a);
    Check(timerHarness.Valid(timer) && g_registry.get<ecs::AffectTickState>(b).timer == timer, "component relocation transfers timer ownership");
    g_registry.clear<ecs::AffectTickState>();
    Check(!timerHarness.Valid(timer), "shutdown cancels ECS timers before queue teardown");
}
void PeriodicTimerChecks() {
    periodicTick = true;
    auto e = Actor();
    A::ApplyFire(e, entt::null, 5, 1);
    const auto fire = g_registry.get<ecs::AffectEventState>(e).fireEvent;
    Check(fire && timerHarness.Find(fire)->delay == 1, "fire initial delay changed");
    onDamage = [&](entt::entity actor) {
        onDamage = {};
        A::RemoveFire(actor);
        A::ApplyFire(actor, entt::null, 7, 2);
        return true;
    };
    Check(timerHarness.Invoke(fire) == 0, "superseded fire callback repeated");
    const auto nextFire = g_registry.get<ecs::AffectEventState>(e).fireEvent;
    Check(nextFire && nextFire != fire && timerHarness.Valid(nextFire), "old fire callback erased its successor");
    const auto calls = damageCalls;
    Check(timerHarness.Invoke(fire) == 0 && damageCalls == calls, "cancelled fire callback applied damage");
    Check(timerHarness.Invoke(nextFire) == 3 * passes_per_sec, "fire repeat cadence changed");
    Check(timerHarness.Invoke(nextFire) == 0 && !g_registry.get<ecs::AffectEventState>(e).fireEvent,
        "fire completion left its owner slot armed");
    g_registry.destroy(e);

    e = Actor();
    A::ApplyPoison(e, entt::null);
    const auto poison = g_registry.get<ecs::AffectEventState>(e).poisonEvent;
    Check(poison && timerHarness.Find(poison)->delay == 1, "poison initial delay changed");
    onDamage = [&](entt::entity actor) {
        onDamage = {};
        A::RemovePoison(actor);
        A::ApplyPoison(actor, entt::null);
        return true;
    };
    Check(timerHarness.Invoke(poison) == 0, "superseded poison callback repeated");
    const auto nextPoison = g_registry.get<ecs::AffectEventState>(e).poisonEvent;
    Check(nextPoison && nextPoison != poison && timerHarness.Valid(nextPoison), "old poison callback erased its successor");
    const auto poisonCalls = damageCalls;
    Check(timerHarness.Invoke(poison) == 0 && damageCalls == poisonCalls, "cancelled poison callback applied damage");
    Check(timerHarness.Invoke(nextPoison) == 3 * passes_per_sec, "poison repeat cadence changed");
    for (int tick = 0; tick < 8; ++tick)
        Check(timerHarness.Invoke(nextPoison) == 3 * passes_per_sec, "poison lost one of its ten damage ticks");
    Check(timerHarness.Invoke(nextPoison) == 0 && !g_registry.get<ecs::AffectEventState>(e).poisonEvent,
        "poison completion left its owner slot armed");
    g_registry.destroy(e);
    Check(timerHarness.Invoke(nextPoison) == 0, "destroyed poison owner accepted stale work");
    onDamage = {};
    periodicTick = false;
}
void ShutdownChecks() {
    const auto actor = Actor();
    Check(A::StartAffectEvent(actor), "shutdown fixture could not arm its timer");
    const auto timer = g_registry.get<ecs::AffectTickState>(actor).timer;
    // Component destructors cancel through the fixture scheduler. Destroy the
    // registry contents while the scheduler and its retained payloads exist.
    g_registry.clear();
    Check(!timerHarness.Valid(timer), "registry shutdown left its affect timer live");
    timerHarness.Clear();
    Check(timerHarness.Count() == 0, "scheduler shutdown retained timer payloads");
}
void DeferredLoginChecks() {
    ResetPublication();
    deferredLoginFixture = true;
    struct ResetFixture {
        ~ResetFixture() { connected = entt::null; client = nullptr; deferredLoginFixture = false; ResetPublication(); }
    } reset;
    CHARACTER_MANAGER characters;
    CArenaManager arenas;
    struct LoginDescriptor : DESC { void Phase(int phase) { m_iPhase = phase; } } descriptor;
    client = &descriptor;
    auto actor = [&] {
        const auto e = Actor();
        g_registry.emplace<ecs::TagCharacter>(e);
        g_registry.emplace<ecs::TypedItems>(e);
        connected = e;
        return e;
    };
    auto saved = [] {
        TPacketAffectElement value{};
        value.dwType = AFFECT_STR;
        value.bApplyOn = POINT_ST;
        value.lApplyValue = 17;
        value.lDuration = 47;
        return value;
    };

    auto e = actor();
    descriptor.Phase(PHASE_LOADING);
    auto input = saved();
    A::LoadAffect(e, 1, &input);
    const auto pending = scheduled.back();
    std::weak_ptr<ecs::timers::Data> lease = timerHarness.Find(pending)->data;
    Check(timerHarness.Valid(pending) && timerHarness.Find(pending)->delay == passes_per_sec &&
        !A::IsLoaded(e) && A::Snapshot(e).empty(), "loading phase did not retain the nonempty DB affect batch");
    input = {};
    Check(timerHarness.Invoke(pending) == passes_per_sec && A::Snapshot(e).empty(),
        "loading phase must poll without applying the saved batch");
    descriptor.Phase(PHASE_GAME);
    Check(timerHarness.Invoke(pending) == 0 && A::IsLoaded(e), "deferred affect batch did not finish in game phase");
    const auto loaded = A::Snapshot(e);
    Check(loaded.size() == 1 && loaded[0].value.dwType == AFFECT_STR && loaded[0].value.bApplyOn == POINT_ST &&
        loaded[0].value.lApplyValue == 17 && loaded[0].value.lDuration == 47 && ecs::PointSystem::Get(e, POINT_ST) == 17,
        "deferred affect batch borrowed the caller buffer or lost its saved values");
    Check(clientAdds.size() == 1 && clientAdds[0].elem.lApplyValue == 17 &&
        g_registry.get<ecs::AffectTickState>(e).timer != pending,
        "deferred batch did not publish the saved affect and start its own tick");
    g_registry.clear();
    timerHarness.Clear();
    Check(lease.expired(), "completed deferred batch retained its payload after teardown");

    ResetPublication();
    e = actor();
    descriptor.Phase(PHASE_SELECT);
    input = saved();
    A::LoadAffect(e, 1, &input);
    const auto cancelled = scheduled.back();
    lease = timerHarness.Find(cancelled)->data;
    auto handle = cancelled;
    Check(ecs::timers::Cancel(handle) && !handle && timerHarness.Invoke(cancelled) == 0 && A::Snapshot(e).empty(),
        "cancelled deferred batch entered a character before gameplay");
    g_registry.clear();
    timerHarness.Clear();
    Check(lease.expired(), "cancelled deferred batch retained its owned DB buffer");

    ResetPublication();
    e = actor();
    descriptor.Phase(PHASE_LOADING);
    input = saved();
    A::LoadAffect(e, 1, &input);
    const auto stale = scheduled.back();
    lease = timerHarness.Find(stale)->data;
    g_registry.destroy(e);
    const auto replacement = actor();
    descriptor.Phase(PHASE_GAME);
    Check(replacement != e && entt::to_entity(replacement) == entt::to_entity(e), "deferred login fixture did not recycle its entity");
    Check(timerHarness.Invoke(stale) == 0 && !A::IsLoaded(replacement) && A::Snapshot(replacement).empty() && clientAdds.empty(),
        "old deferred batch applied to a replacement character with the same PID");
    g_registry.clear();
    timerHarness.Clear();
    Check(lease.expired(), "recycled-owner deferred batch retained its payload");
}
void PublicationChecks() {
    DESC descriptor;
    CLIENT_DESC database;
    client = &descriptor; db_clientdesc = &database;
    auto reset = [&] { ResetPublication(); connected = Actor(); return connected; };
    auto e = reset();
    Check(Add(e, 41), "connected add");
    Check(clientAdds.size() == 1 && dbHeaders.size() == 1 && clientRemoves.empty(), "single client/DB add");
    const auto& packet = clientAdds.back().elem;
    Check(packet.dwType == AFFECT_STR && packet.bApplyOn == POINT_ST && packet.lApplyValue == 41 &&
        packet.lDuration == 60 && packet.lSPCost == 0 && packet.dwFlag == 0, "client fields preserved");
    Check(storedAffects.at({AFFECT_STR, POINT_ST}).dwPID == 1, "entity player ID persisted");
    Check(Add(e, 51) && storedAffects.at({AFFECT_STR, POINT_ST}).elem.lApplyValue == 51,
        "overwrite persists replacement");
    Check(clientRemoves.size() == 1 && clientAdds.size() == 2, "overwrite publishes remove/add");
    for (const uint32_t type : {AFFECT_WAR_FLAG, AFFECT_REVIVE_INVISIBLE, AFFECT_PREMIUM_START, AFFECT_PREMIUM_END}) {
        e = reset(); Check(Add(e, 0, type, POINT_NONE), "no-save affect accepted");
        Check(clientAdds.size() == 1 && dbHeaders.empty(), "no-save affect not persisted");
    }
    for (int stage = 0; stage < 3; ++stage) {
        e = reset();
        const auto replace = [&] { Check(Add(e, 99), "nested packet replacement"); };
        if (stage == 0) onUpdate = [&](entt::entity) { onUpdate = {}; replace(); };
        if (stage == 1) onDBPacket = [&](uint8_t header) {
            if (header == HEADER_GD_ADD_AFFECT) { onDBPacket = {}; replace(); }
        };
        if (stage == 2) onClientPacket = [&](uint8_t header) {
            if (header == HEADER_GC_AFFECT_ADD) { onClientPacket = {}; replace(); }
        };
        Check(!Add(e, 10), "superseded outer add not reported current");
        Check(A::FindAffect(e, AFFECT_STR)->lApplyValue == 99 && clientAdds.back().elem.lApplyValue == 99 &&
            storedAffects.at({AFFECT_STR, POINT_ST}).elem.lApplyValue == 99, "latest value wins ECS, client and DB");
    }
    e = reset(); Add(e, 5);
    onDBPacket = [&](uint8_t header) {
        if (header == HEADER_GD_REMOVE_AFFECT) { onDBPacket = {}; Check(Add(e, 77), "replacement during remove packet"); }
    };
    Check(!Add(e, 20), "outer overwrite aborted after nested remove publication");
    Check(clientAdds.back().elem.lApplyValue == 77 && storedAffects.at({AFFECT_STR, POINT_ST}).elem.lApplyValue == 77,
        "obsolete remove cannot erase replacement");
    e = reset();
    onDBPacket = [&](uint8_t header) {
        if (header == HEADER_GD_ADD_AFFECT) { onDBPacket = {}; Check(Add(e, 33, AFFECT_STR, POINT_DX, 0, true, true), "other cube slot during publication"); }
    };
    Check(Add(e, 11), "different apply slot does not cancel publication");
    Check(storedAffects.size() == 2 && clientAdds.size() == 2, "both wire keys published");
    e = reset();
    onDBPacket = [&](uint8_t) { onDBPacket = {}; g_registry.destroy(e); connected = Actor(); };
    Check(!Add(e) && clientAdds.empty(), "owner destroyed by DB callback: no stale client packet");
    ResetPublication(); connected = entt::null; client = nullptr; db_clientdesc = nullptr;
}
A::AffectId InstallTimed(entt::entity e, uint32_t type, int32_t duration,
    uint8_t point = POINT_NONE, int32_t value = 0, int32_t cost = 0, uint32_t flag = 0) {
    const auto affect = A::Attach(e, {type, point, static_cast<double>(value), flag, duration, cost});
    Check(affect != 0, "timed affect fixture attached");
    A::ComputeAffect(e, Live(e, affect), true);
    return affect;
}
void ExpiryChecks() {
    ResetPublication();
    auto e = Actor();
    auto affect = InstallTimed(e, AFFECT_STR, 2, POINT_ST, 10, 4, AFF_SLOW);
    g_registry.get<TestPoints>(e).values[POINT_SP] = 10;
    const int beforeCompute = computes;
    Check(!A::ProcessAffect(e) && Live(e, affect).lDuration == 1 && ecs::PointSystem::Get(e, POINT_SP) == 6,
        "live effect pays SP and loses one second");
    Check(A::ProcessAffect(e) && ecs::PointSystem::Get(e, POINT_SP) == 2 &&
        ecs::PointSystem::Get(e, POINT_ST) == 0 && !A::IsAffectFlag(e, AFF_SLOW),
        "final tick removes points and flag once");
    Check(computes == beforeCompute && A::ProcessAffect(e), "ordinary expiry does not reapply all points");
    for (int duration : {0, -1, INT32_MIN}) {
        e = Actor(); InstallTimed(e, AFFECT_STR, duration, POINT_ST, 7);
        Check(A::ProcessAffect(e) && ecs::PointSystem::Get(e, POINT_ST) == 0,
            "invalid loaded duration expires without signed underflow");
    }
    e = Actor(); InstallTimed(e, AFFECT_STR, 60, POINT_ST, 5, 7);
    g_registry.get<TestPoints>(e).values[POINT_SP] = 6;
    Check(A::ProcessAffect(e) && ecs::PointSystem::Get(e, POINT_SP) == 6,
        "insufficient SP expires effect without an overdraft");
    e = Actor(); affect = InstallTimed(e, AFFECT_STR, INT32_MAX, POINT_NONE, 0, INT32_MAX);
    g_registry.get<TestPoints>(e).values[POINT_SP] = static_cast<int64_t>(INT32_MAX) + 3;
    Check(!A::ProcessAffect(e) && Live(e, affect).lDuration == INT32_MAX - 1 && ecs::PointSystem::Get(e, POINT_SP) == 3,
        "large duration and SP cost remain representable");

    e = Actor(); InstallTimed(e, GUILD_SKILL_START, 20);
    Check(A::ProcessAffect(e), "guild skill expires without a guild war");
    e = Actor(); affect = InstallTimed(e, AFFECT_STR, 3, POINT_NONE, 0, 2);
    g_registry.get<ecs::AffectList>(e).affects.push_back({affect, Live(e, affect)});
    g_registry.get<TestPoints>(e).values[POINT_SP] = 10;
    Check(!A::ProcessAffect(e) && Live(e, affect).lDuration == 2 && ecs::PointSystem::Get(e, POINT_SP) == 8,
        "duplicate slot is processed once");
    g_registry.destroy(e);
    Check(A::ProcessAffect(e) && A::ProcessAffect(entt::null), "stale/null expiry is harmless");

    e = Actor(); affect = InstallTimed(e, AFFECT_STR, 3, POINT_NONE, 0, 2);
    g_registry.get<TestPoints>(e).values[POINT_SP] = 10;
    onChange = [&](entt::entity owner, uint8_t type, int64_t) {
        if (type == POINT_SP) { onChange = {}; Check(!A::ProcessAffect(owner), "nested expiry sees live records but does no work"); }
    };
    Check(!A::ProcessAffect(e) && Live(e, affect).lDuration == 2 && ecs::PointSystem::Get(e, POINT_SP) == 8,
        "recursive pass cannot double-charge SP or duration");
    e = Actor(); InstallTimed(e, AFFECT_STR, 1, POINT_NONE, 0, 2);
    g_registry.get<TestPoints>(e).values[POINT_SP] = 10;
    onChange = [&](entt::entity owner, uint8_t type, int64_t) {
        if (type == POINT_SP) { onChange = {}; Check(Add(owner, 42, AFFECT_STR, POINT_ST, 0, true, false, 30), "replacement during SP debit"); }
    };
    Check(!A::ProcessAffect(e) && A::FindAffect(e, AFFECT_STR)->lDuration == 30 &&
        ecs::PointSystem::Get(e, POINT_ST) == 42, "SP callback replacement is not expired by old pass");

    e = Actor(); InstallTimed(e, AFFECT_STR, 1, POINT_ST, 5);
    auto second = InstallTimed(e, AFFECT_DEX, 2, POINT_DX, 8);
    onChange = [&](entt::entity owner, uint8_t type, int64_t amount) {
        if (type == POINT_ST && amount < 0) {
            onChange = {};
            A::RemoveAffect(owner, A::Resolve(owner, second));
            InstallTimed(owner, AFFECT_DEX, 50, POINT_DX, 19);
        }
    };
    Check(!A::ProcessAffect(e) && A::FindAffect(e, AFFECT_DEX)->lDuration == 50,
        "replaced future batch entry waits until the next pass");
    for (int stage = 0; stage < 3; ++stage) {
        e = Actor(); InstallTimed(e, AFFECT_STR, stage == 1 ? 1 : 2, POINT_MOV_SPEED, 5, stage == 1 ? 0 : 2);
        g_registry.get<TestPoints>(e).values[POINT_SP] = 10;
        entt::entity replacement = entt::null;
        const auto destroy = [&] { g_registry.destroy(e); replacement = Actor(); };
        if (stage == 1) onUpdate = [&](entt::entity) { onUpdate = {}; destroy(); };
        else onChange = [&](entt::entity owner, uint8_t type, int64_t) {
            if (type != POINT_SP) return;
            onChange = {};
            if (stage == 0) destroy();
            else { g_registry.remove<ecs::AffectList>(owner); g_registry.emplace<ecs::AffectList>(owner); InstallTimed(owner, AFFECT_DEX, 88); }
        };
        Check(A::ProcessAffect(e) == (stage != 2), "invalidated pass stops but reports whether the current storage is empty");
        if (stage == 2) Check(A::FindAffect(e, AFFECT_DEX)->lDuration == 88, "replacement storage not ticked");
        else Check(replacement != e && A::Snapshot(replacement).empty(), "recycled entity untouched by expiry");
    }
    e = Actor(); affect = InstallTimed(e, AFFECT_STR, 3, POINT_NONE, 0, 1);
    g_registry.get<TestPoints>(e).values[POINT_SP] = 10;
    onChange = [&](entt::entity, uint8_t, int64_t) { throw std::runtime_error("expiry callback"); };
    bool threw = false;
    try { A::ProcessAffect(e); } catch (const std::runtime_error&) { threw = true; }
    onChange = {};
    Check(threw && g_registry.get<ecs::AffectList>(e).expiryToken == 0 && !A::ProcessAffect(e),
        "exception releases pass guard so a later tick can run");

    e = Actor(); InstallTimed(e, AFFECT_STR, 1);
    auto& points = g_registry.get<TestPoints>(e).values;
    points[POINT_HP] = 150; points[POINT_SP] = 110;
    Check(A::ProcessAffect(e) && points[POINT_HP] == 100 && points[POINT_SP] == 80, "expiry clamps HP/SP to maxima");
    e = Actor(); InstallTimed(e, AFFECT_STR, 1);
    g_registry.get<TestPoints>(e).values[POINT_HP] = 150;
    g_registry.get<TestPoints>(e).values[POINT_SP] = 110;
    onChange = [&](entt::entity owner, uint8_t point, int64_t) {
        if (point == POINT_HP) { onChange = {}; g_registry.destroy(owner); }
    };
    Check(A::ProcessAffect(e) && !g_registry.valid(e), "HP clamp destruction prevents a stale SP clamp");
    ResetPublication();
}
void HairAndHorseChecks() {
    ResetPublication(); nowSeconds = 1000; hairDeadline = horseDeadline = 2000;
    auto e = Actor();
    auto hair = InstallTimed(e, AFFECT_HAIR, 5);
    auto horse = InstallTimed(e, AFFECT_HORSE_NAME, 5);
    Check(!A::ProcessAffect(e) && Live(e, hair).lDuration == 5 && Live(e, horse).lDuration == 5,
        "valid hair/horse quest deadlines offset ordinary duration ticking");
    hairDeadline = horseDeadline = 999;
    Check(A::ProcessAffect(e) && horseCalls == std::vector<bool>({false, true}) && hairResets > 0,
        "expired hair resets and horse name refreshes via entities");
    e = Actor(); InstallTimed(e, AFFECT_HAIR, 50); InstallTimed(e, AFFECT_HAIR, 60);
    Check(A::ProcessAffect(e), "expired hair removes every existing record of its type");
    for (uint32_t type : {AFFECT_HAIR, AFFECT_HORSE_NAME}) {
        e = Actor(); hairDeadline = horseDeadline = 2000;
        InstallTimed(e, type, INT32_MAX);
        Check(!A::ProcessAffect(e) && A::FindAffect(e, type)->lDuration == INT32_MAX - 1,
            "quest-based duration extension cannot overflow");
    }
    e = Actor(); hairDeadline = 999; InstallTimed(e, AFFECT_HAIR, 1);
    onPart = [&](entt::entity owner) {
        onPart = {}; Check(Add(owner, 0, AFFECT_HAIR, POINT_NONE, 0, true, false, 50), "replacement during hair appearance reset");
    };
    Check(!A::ProcessAffect(e) && A::FindAffect(e, AFFECT_HAIR)->lDuration == 49,
        "old hair expiry does not remove callback replacement");

    e = Actor(); horseDeadline = 999; InstallTimed(e, AFFECT_HORSE_NAME, 1);
    CHorseNameManager::instance().UpdateHorseName(1, "Original"); horseCalls.clear();
    onHorse = [&](entt::entity owner, bool summon) {
        if (summon) return;
        onHorse = {};
        A::RemoveAffect(owner, AFFECT_HORSE_NAME);
        InstallTimed(owner, AFFECT_HORSE_NAME, 50);
        CHorseNameManager::instance().UpdateHorseName(1, "Replacement");
    };
    CHorseNameManager::instance().Validate(e);
    Check(horseCalls == std::vector<bool>({false}) && std::string(CHorseNameManager::instance().GetHorseName(1)) == "Replacement",
        "old horse validation preserves callback replacement name");
    e = Actor(); InstallTimed(e, AFFECT_HORSE_NAME, 1); horseCalls.clear();
    onHorse = [&](entt::entity owner, bool) { CHorseNameManager::instance().Validate(owner); };
    CHorseNameManager::instance().Validate(e); onHorse = {};
    Check(horseCalls == std::vector<bool>({false, true}), "recursive horse validation runs once");
    for (int stage = 0; stage < 3; ++stage) {
        e = Actor(); InstallTimed(e, AFFECT_HORSE_NAME, 1); horseCalls.clear();
        if (stage == 0) onQuest = [&](entt::entity owner) { onQuest = {}; g_registry.destroy(owner); };
        if (stage == 1) onHorse = [&](entt::entity owner, bool) { onHorse = {}; g_registry.destroy(owner); };
        if (stage == 2) onCompute = [&](entt::entity owner) { onCompute = {}; g_registry.destroy(owner); };
        CHorseNameManager::instance().Validate(e);
        Check(!g_registry.valid(e) && horseCalls.size() <= 1, "horse validation stops after owner destruction");
    }
    ResetPublication();
}
void ExpiryPublicationChecks() {
    DESC descriptor; CLIENT_DESC database;
    client = &descriptor; db_clientdesc = &database;
    ResetPublication(); connected = Actor();
    Add(connected, 8, AFFECT_STR, POINT_ST, 0, true, false, 1);
    Check(A::ProcessAffect(connected) && storedAffects.empty() && clientRemoves.size() == 1,
        "natural expiry removes the client and DB record");
    for (int stage = 0; stage < 2; ++stage) {
        ResetPublication(); connected = Actor();
        Add(connected, 8, AFFECT_STR, POINT_ST, 0, true, false, 1);
        const auto replace = [&] { Check(Add(connected, 99, AFFECT_STR, POINT_ST, 0, true, false, 50), "replacement during expiry publication"); };
        if (stage == 0) onDBPacket = [&](uint8_t header) { if (header == HEADER_GD_REMOVE_AFFECT) { onDBPacket = {}; replace(); } };
        else onClientPacket = [&](uint8_t header) { if (header == HEADER_GC_AFFECT_REMOVE) { onClientPacket = {}; replace(); } };
        Check(!A::ProcessAffect(connected) && A::FindAffect(connected, AFFECT_STR)->lDuration == 50 &&
            storedAffects.at({AFFECT_STR, POINT_ST}).elem.lApplyValue == 99 && clientAdds.back().elem.lApplyValue == 99,
            "nested expiry replacement wins ECS, DB and client publication");
    }
    ResetPublication(); connected = Actor(); horseDeadline = 999;
    Add(connected, 0, AFFECT_HORSE_NAME, POINT_NONE);
    CHorseNameManager::instance().Validate(connected);
    Check(horsePackets.size() == 1 && horsePackets[0].dwPlayerID == 1 &&
        std::all_of(std::begin(horsePackets[0].szHorseName), std::end(horsePackets[0].szHorseName), [](char c) { return c == '\0'; }),
        "horse-name expiry persists empty name for the entity's player ID");
    ResetPublication(); connected = entt::null; client = nullptr; db_clientdesc = nullptr;
}
void EquipmentAuraChecks() {
    ResetPublication(); equipmentTick=true;
    namespace I=auriga::item;
    for (auto [skill,flag] : {std::pair{SKILL_GEOMKYUNG,AFF_GEOMGYEONG},std::pair{SKILL_GWIGEOM,AFF_GWIGUM}}) {
        auto e=Actor(); g_registry.emplace<ecs::TagCharacter>(e);
        auto& projection=g_registry.emplace<ecs::TypedEquipmentProjection>(e);
        auto affect=InstallTimed(e,skill,60,POINT_ATT_GRADE_BONUS,20,0,flag);
        A::UpdateAffect(e);
        Check(A::Resolve(e,affect),"aura removed before equipment hydration");
        projection.stats=I::EquipmentStats{};
        projection.stats->weapon=I::WeaponSubtype::Sword;
        projection.stats->equipped.push_back({static_cast<uint8_t>(I::EquipmentSlot::Weapon),
            I::ItemInstanceId::Create((1ULL<<40)+7).value(),I::ItemKey::Create(I::ItemCategory::Weapon,1).value()});
        A::UpdateAffect(e);
        Check(A::Resolve(e,affect)&&A::IsAffectFlag(e,flag),"typed weapon aura was stripped");
        projection.stats->equipped.clear(); projection.stats->weapon.reset();
        A::UpdateAffect(e);
        Check(!A::Resolve(e,affect)&&!A::IsAffectFlag(e,flag),"unequipping typed weapon retained aura");
        Check(ecs::PointSystem::Get(e,POINT_ATT_GRADE_BONUS)==0,"aura removal retained attack bonus");
        g_registry.destroy(e);
    }
    auto e=Actor(); g_registry.emplace<ecs::TagCharacter>(e);
    auto& points=g_registry.get<TestPoints>(e).values;
    points[POINT_HP_RECOVERY]=1000;points[POINT_SP_RECOVERY]=1000;
    Check(!A::UpdateAffect(e),"retired potion reserves kept the affect timer alive");
    Check(points[POINT_HP]==0&&points[POINT_SP]==0,"retired potion reserves healed outside typed persistence");
    g_registry.destroy(e);
    equipmentTick=false;
}
void LifetimeStressChecks() {
    for (int i = 0; i < 1000; ++i) {
        const auto e = Actor();
        const auto affect = A::Attach(e, Value(AFFECT_STR, i));
        auto* raw = A::Resolve(e, affect);
        A::RefreshAffect(e); A::RemoveAffect(e, raw);
        Check(!A::Resolve(e, affect) && A::Snapshot(e).empty(), "repeated native removal frees the stored record");
        Check(!A::RemoveAffect(e, raw), "released pointer rejected without dereference");
        g_registry.destroy(e);
    }
}
}
int64_t ecs::PointSystem::Get(entt::entity e, uint8_t type) {
    const auto* points = g_registry.valid(e) ? g_registry.try_get<TestPoints>(e) : nullptr;
    return points && type < POINT_MAX_NUM ? points->values[type] : 0;
}
uint64_t ecs::PointSystem::GetMaxHP(entt::entity) { return 100; }
uint64_t ecs::PointSystem::GetMaxSP(entt::entity) { return 80; }
void ecs::PointSystem::Change(entt::entity e, uint8_t type, int64_t amount, bool, bool
#ifdef __ENABLE_BLOCK_EXP__
    , bool
#endif
) {
    Check(g_registry.valid(e) && g_registry.all_of<TestPoints>(e), "point change on live actor");
    Check(type < POINT_MAX_NUM, "point change type");
    g_registry.get<TestPoints>(e).values[type] += amount;
    if (onChange) { const auto callback = onChange; callback(e, type, amount); }
}
void ecs::PointSystem::Compute(entt::entity e) {
    ++computes;
    if (onCompute) { const auto callback = onCompute; callback(e); }
}
void NetworkSyncSystem::UpdatePacket(entt::entity e) {
    ++packets;
    if (onUpdate) { const auto callback = onUpdate; callback(e); }
}
CGuild* ecs::SocialSystem::GetGuild(entt::entity) { return nullptr; }
bool ecs::PlayerRuntime::IsPC(entt::entity e) { return g_registry.valid(e) && g_registry.all_of<ecs::TagPC>(e); }
LPDESC ecs::PlayerRuntime::GetDesc(entt::entity e) { return e == connected ? client : nullptr; }
// The affect tick reads these now that UpdateAffect lives in this system.
uint64_t ecs::PlayerRuntime::GetHP(entt::entity) { UnexpectedService(__func__); }
int ecs::PlayerRuntime::GetMapIndex(entt::entity) { if (deferredLoginFixture) return 1; UnexpectedService(__func__); }
int ecs::PlayerRuntime::GetStamina(entt::entity) { Check(equipmentTick,"unexpected stamina read"); return 0; }
bool CombatSystem::IsDead(entt::entity) { if (deferredLoginFixture) return false; UnexpectedService(__func__); }
uint32_t ecs::PlayerRuntime::GetPlayerID(entt::entity) { return 1; }
std::string_view ecs::PlayerRuntime::GetName(entt::entity) { return "affect-test"; }

// Unrelated service doubles are fail-fast; the production TU is compiled whole.
const TApplyInfo aApplyInfo[MAX_APPLY_NUM] {};
const int aiMobEnchantApplyIdx[MOB_ENCHANTS_MAX_NUM] {};
const int aiMobResistsApplyIdx[MOB_RESISTS_MAX_NUM] {};
const int aiPolymorphPowerByLevel[SKILL_MAX_LEVEL + 1] {};
int passes_per_sec = 25, test_server = 0;
CLIENT_DESC* db_clientdesc = nullptr;
std::shared_ptr<spdlog::logger> logging::GetLogger(void) {
    static auto logger = std::make_shared<spdlog::logger>("affect-lifecycle"); return logger;
}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(void) { return logging::GetLogger(); }
int MAX(int a,int b) { if (periodicTick) return std::max(a,b); UnexpectedService(__func__); }
int MIN(int,int) { UnexpectedService(__func__); }
int MINMAX(int,int,int) { UnexpectedService(__func__); }
int number_ex(int,int,char const *,int) { UnexpectedService(__func__); }
unsigned int get_dword_time(void) { UnexpectedService(__func__); }
ecs::timers::Handle ecs::timers::Schedule(Callback func, std::unique_ptr<Data> info, int64_t delay) {
    Check(delay == passes_per_sec || (periodicTick && delay == 1), "affect timer delay changed");
    ++schedules;
    if (failSchedule) return {};
    auto value = timerHarness.Schedule(func, std::move(info), delay);
    scheduled.push_back(value);
    if (onSchedule) { const auto callback = onSchedule; callback(); }
    return value;
}
bool ecs::timers::Valid(Handle timer) { return timerHarness.Valid(timer); }
bool ecs::timers::Cancel(Handle& timer) {
    const bool cancelled = timerHarness.Cancel(timer);
    if (cancelled) ++cancels;
    return cancelled;
}
bool ecs::timers::Cancel(Handle* timer) { return timer && Cancel(*timer); }
void ecs::ChatSystem::Send(entt::entity,unsigned char,char const *,...) { UnexpectedService(__func__); }
void ecs::ChatSystem::SendNew(entt::entity,unsigned char,unsigned int,char const *,...) { ++chats; }
int ecs::PointSystem::GetLevel(entt::entity) { UnexpectedService(__func__); }
void ecs::PointSystem::CheckMaximumPoints(entt::entity) { if (!deferredLoginFixture) UnexpectedService(__func__); }
void ecs::PointSystem::ApplyPoint(entt::entity,unsigned char,double) { UnexpectedService(__func__); }
void ecs::PlayerRuntime::SetPart(entt::entity e, unsigned char part, unsigned short value) {
    Check(part == PART_HAIR && value == 0, "expiry only resets hair appearance");
    ++hairResets;
    if (onPart) { const auto callback = onPart; callback(e); }
}
unsigned char ecs::PlayerRuntime::GetMobRank(entt::entity) { UnexpectedService(__func__); }
int64_t ecs::QuestSystem::GetFlag(entt::entity e, std::string_view flag) {
    if (onQuest) { const auto callback = onQuest; callback(e); }
    if (flag == "hair.limit_time") return hairDeadline;
    if (flag == "horse_name.valid_till") return horseDeadline;
    UnexpectedService("unexpected quest flag");
}
int64_t ecs::PlayerRuntime::GetPremiumRemainSeconds(entt::entity, uint8_t type) {
    Check(type < PREMIUM_MAX_NUM, "premium index must be within the account array");
    return premiumRemaining[type];
}
int64_t ecs::PlayerRuntime::GetMaxStamina(entt::entity) { Check(equipmentTick,"unexpected max stamina read"); return 0; }
uint64_t ecs::PlayerRuntime::GetSP(entt::entity) { return 0; }
void NetworkSyncSystem::BroadcastSyncPacket(entt::registry&, entt::entity e) {
    ++syncs;
    if (onSync) { const auto callback = onSync; callback(e); }
}
void ecs::MovementSystem::SyncDestinationClear(entt::entity e) {
    g_registry.remove<ecs::MovementDestination>(e);
    if (auto* movement = g_registry.try_get<ecs::MovementState>(e)) {
        movement->moveStartTime = 0; movement->moveDuration = 0;
    }
}
void ecs::PlayerRuntime::SetPosition(entt::entity e, int position) {
    g_registry.get<ecs::CharacterRuntimeFlagsComponent>(e).position = position;
}
bool CombatSystem::Damage(entt::entity victim,entt::entity,int64_t damage,unsigned char type) {
    Check(periodicTick && g_registry.valid(victim) && damage > 0 &&
        (type == DAMAGE_TYPE_FIRE || type == DAMAGE_TYPE_POISON), "unexpected periodic damage");
    ++damageCalls;
    if (onDamage) { const auto callback = onDamage; return callback(victim); }
    return false;
}
void CombatSystem::SetComboSequence(entt::entity,unsigned char) { UnexpectedService(__func__); }
void CombatSystem::SetValidComboInterval(entt::entity,int) { UnexpectedService(__func__); }
unsigned int CGuild::UnderAnyWar(unsigned char) { UnexpectedService(__func__); }
void CGuild::GiveGuildBuff(entt::entity) { UnexpectedService(__func__); }
int64_t get_global_time(void) { return nowSeconds; }
void ecs::PlayerRuntime::SetHP(entt::entity, uint64_t) { UnexpectedService(__func__); }
void ecs::PlayerRuntime::SetMaxHP(entt::entity, uint64_t) { UnexpectedService(__func__); }
unsigned int ecs::MovementSystem::GetStopTime(entt::entity) { UnexpectedService(__func__); }
void SkillSystem::StartMuyeongEvent(entt::entity) { UnexpectedService(__func__); }
void SkillSystem::StopMuyeongEvent(entt::entity) { UnexpectedService(__func__); }
void SkillSystem::StartGyeongGongEvent(entt::entity) { UnexpectedService(__func__); }
void SkillSystem::StopGyeongGongEvent(entt::entity) { UnexpectedService(__func__); }
int ecs::PlayerRuntime::GetQuestFlag(entt::entity,std::string const &flag) {
    if (deferredLoginFixture && flag == "biologist.stat") return 0;
    UnexpectedService(__func__);
}
void ecs::PlayerRuntime::SetDropStatus(entt::entity) { if (!deferredLoginFixture) UnexpectedService(__func__); }
bool MountSystem::StopRiding(entt::entity) { UnexpectedService(__func__); }
void ecs::VisibilitySystem::Reencode(entt::registry &,entt::entity) { UnexpectedService(__func__); }
int SkillSystem::GetSkillLevel(entt::entity,unsigned int) { UnexpectedService(__func__); }
entt::entity CHARACTER_MANAGER::FindEntityByPID(uint32_t pid) {
    if (deferredLoginFixture && pid == 1) return g_registry.valid(connected) ? connected : entt::null;
    UnexpectedService(__func__);
}
bool CArenaManager::IsArenaMap(unsigned int) { if (deferredLoginFixture) return false; UnexpectedService(__func__); }
void DESC::Packet(const void* data, int size) {
    const auto header = *static_cast<const uint8_t*>(data);
    if (header == HEADER_GC_AFFECT_ADD) {
        Check(size == sizeof(TPacketGCAffectAdd), "client add packet size");
        clientAdds.push_back(*static_cast<const TPacketGCAffectAdd*>(data));
    } else if (header == HEADER_GC_AFFECT_REMOVE) {
        Check(size == sizeof(TPacketGCAffectRemove), "client remove packet size");
        clientRemoves.push_back(*static_cast<const TPacketGCAffectRemove*>(data));
    } else UnexpectedService("unexpected client packet");
    if (onClientPacket) { const auto callback = onClientPacket; callback(header); }
}
void CLIENT_DESC::DBPacket(uint8_t header, uint32_t, const void* data, uint32_t size) {
    dbHeaders.push_back(header);
    if (header == HEADER_GD_ADD_AFFECT) {
        Check(size == sizeof(TPacketGDAddAffect), "DB add packet size");
        const auto value = *static_cast<const TPacketGDAddAffect*>(data);
        storedAffects[{value.elem.dwType, value.elem.bApplyOn}] = value;
    } else if (header == HEADER_GD_REMOVE_AFFECT) {
        Check(size == sizeof(TPacketGDRemoveAffect), "DB remove packet size");
        const auto value = *static_cast<const TPacketGDRemoveAffect*>(data);
        storedAffects.erase({value.dwType, value.bApplyOn});
    } else if (header == HEADER_GD_UPDATE_HORSE_NAME) {
        Check(size == sizeof(TPacketUpdateHorseName), "horse-name DB packet size");
        horsePackets.push_back(*static_cast<const TPacketUpdateHorseName*>(data));
    } else UnexpectedService("unexpected DB packet");
    if (onDBPacket) { const auto callback = onDBPacket; callback(header); }
}
// Real descriptor objects with inert transport/processor construction, not
// fabricated pointers. Only the packet sinks above are exercised.
DESC::DESC() {}
DESC::~DESC() {}
void DESC::Destroy() { UnexpectedService(__func__); }
void DESC::SetPhase(int) { UnexpectedService(__func__); }
void DESC::OnInput() { UnexpectedService(__func__); }
void DESC::OnPeerGone() { UnexpectedService(__func__); }
void DESC::OnBytesWritten(std::size_t) { UnexpectedService(__func__); }
CLIENT_DESC::CLIENT_DESC() {}
CLIENT_DESC::~CLIENT_DESC() {}
void CLIENT_DESC::Destroy() { UnexpectedService(__func__); }
void CLIENT_DESC::SetPhase(int) { UnexpectedService(__func__); }
void CLIENT_DESC::OnInput() { UnexpectedService(__func__); }
void CLIENT_DESC::OnHeartbeatSend() { UnexpectedService(__func__); }
CInputProcessor::CInputProcessor() {}
bool CInputProcessor::Process(DESC*, const void*, int, int&) { UnexpectedService(__func__); }
void CInputProcessor::Handshake(DESC*, const char*) { UnexpectedService(__func__); }
CInputHandshake::CInputHandshake() {}
CInputHandshake::~CInputHandshake() {}
int CInputHandshake::Analyze(DESC*, uint8_t, const char*) { UnexpectedService(__func__); }
int CInputLogin::Analyze(DESC*, uint8_t, const char*) { UnexpectedService(__func__); }
int CInputMain::Analyze(DESC*, uint8_t, const char*) { UnexpectedService(__func__); }
int CInputDead::Analyze(DESC*, uint8_t, const char*) { UnexpectedService(__func__); }
int CInputDB::Analyze(DESC*, uint8_t, const char*) { UnexpectedService(__func__); }
bool CInputDB::Process(DESC*, const void*, int, int&) { UnexpectedService(__func__); }
CInputP2P::CInputP2P() {}
int CInputP2P::Analyze(DESC*, uint8_t, const char*) { UnexpectedService(__func__); }
CPacketInfo::CPacketInfo() : m_pCurrentPacket(nullptr), m_dwStartTime(0) {}
CPacketInfo::~CPacketInfo() {}
CPacketInfoCG::CPacketInfoCG() {}
CPacketInfoGG::CPacketInfoGG() {}
CPacketInfoCG::~CPacketInfoCG() {}
CPacketInfoGG::~CPacketInfoGG() {}
void battle_end(entt::entity) { UnexpectedService(__func__); }
void MountSystem::SummonHorse(entt::entity e, bool summon, bool fromFar, uint32_t vnum, const char* name) {
    Check(g_registry.valid(e) && fromFar && vnum == 0 && name == nullptr, "horse-name refresh uses the live owner entity");
    horseCalls.push_back(summon);
    if (onHorse) { const auto callback = onHorse; callback(e, summon); }
}
int64_t quest::CQuestManager::GetEventFlag(std::string const &) { UnexpectedService(__func__); }




uint32_t ecs::PlayerRuntime::GetPacketVID(entt::entity) { UnexpectedService(__func__); }
bool ecs::PlayerRuntime::IsObserverMode(entt::entity) { UnexpectedService(__func__); }
bool RequestTypedPolymorphClear(entt::entity) { UnexpectedService(__func__); }

uint32_t MountSystem::GetMountVnum(entt::entity) { UnexpectedService(__func__); }

int main() {
    try {
        // The global registry was constructed before the controlled scheduler;
        // normal static destruction would otherwise destroy the scheduler first.
        // Also drain on assertion exceptions so their diagnostic survives exit.
        struct FixtureCleanup {
            ~FixtureCleanup() { g_registry.clear(); timerHarness.Clear(); }
        } cleanup;
        CHorseNameManager horseNames;
        StorageChecks(); FlagAndPointChecks(); RefreshChecks(); RemovalChecks();
        RetiredItemChecks(); AddChecks(); TimerChecks(); PeriodicTimerChecks(); PublicationChecks(); LifetimeStressChecks();
        ExpiryChecks();  HairAndHorseChecks(); ExpiryPublicationChecks(); EquipmentAuraChecks();
        DeferredLoginChecks();
        ShutdownChecks();
        std::cout << "Affect checks passed: " << checks << '\n'; return 0;
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

// This fixture has no active typed mount backend.
std::optional<bool> TypedMountFlightPermission(entt::entity){return std::nullopt;}
// Precision-aware entry points retain the integral data used by this lifecycle fixture.
double ecs::PointSystem::GetPrecise(entt::entity e,uint8_t type){return static_cast<double>(Get(e,type));}
void ecs::PointSystem::ChangePrecise(entt::entity e,uint8_t type,double amount,bool delta,bool broadcast){Change(e,type,static_cast<int64_t>(amount),delta,broadcast);}
namespace WarriorExpansion { bool AllowBuff(entt::entity,uint32_t){return false;} }
// Key functions emit RTTI for singleton service doubles used by the production TU.
CHARACTER_MANAGER::CHARACTER_MANAGER() = default;
CHARACTER_MANAGER::~CHARACTER_MANAGER() = default;
quest::CQuestManager::~CQuestManager() = default;

quest::NPC::~NPC() = default;
