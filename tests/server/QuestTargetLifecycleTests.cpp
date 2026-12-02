#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/entity/target.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/CharacterAccessors.hpp"
#include "../../SRC/Server/GameServer/ecs/components/session_components.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/network/desc_manager.h"
#include "../../SRC/Server/GameServer/quest/quest_runtime.h"
#include <Core/Logging.hpp>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>

// The production target system and activity dispatch service are linked to the
// real map/activity runtimes. Character lookup, quest execution and the final
// DESC transport leaf are controlled; no generic event or CHARACTER shell is used.
entt::registry g_registry;
int passes_per_sec = 25;
int test_server = 0;
LPHEART thecore_heart = nullptr;
int64_t thecore_pulse() { std::abort(); }

namespace {
using Snapshot = ecs::quest_target::Snapshot;
using State = ecs::quest_target::State;
int checks{}, coordinateReads{};
std::map<uint32_t, entt::entity> byPID, byVID;
std::map<const DESC*, std::vector<std::vector<uint8_t>>> wire;
DESC_MANAGER::DESC_SET descriptors;
std::function<void(const DESC*, uint8_t)> onPacket;
struct QuestCall {
    uint32_t pid{}, quest{};
    std::string name, verb;
    std::shared_ptr<quest::RuntimeGeneration> runtime;
};
std::vector<QuestCall> calls;
std::function<bool(const QuestCall&)> onTarget;
std::shared_ptr<quest::RuntimeGeneration> pendingRuntime;

void Check(bool good, const char* message) {
    ++checks;
    if (!good) throw std::runtime_error(message);
}
[[noreturn]] void Unexpected() { throw std::runtime_error("unexpected target external service"); }
void Live(entt::entity actor) { Check(ecs::IsCharacter(actor), "target accessed a retired actor"); }
size_t TargetCount() {
    const auto view = g_registry.view<State>();
    return size_t(std::distance(view.begin(), view.end()));
}
int64_t Pulse() { return ecs::MapWorld::instance().Activities().Pulse(); }
void Advance(int64_t delta) { ecs::UpdateMapActivities(Pulse() + delta); }
void SetRuntime(std::string revision) {
    pendingRuntime = std::make_shared<quest::RuntimeGeneration>();
    pendingRuntime->revision = std::move(revision);
    std::string error;
    Check(quest::CQuestManager::instance().CommitReload(pendingRuntime->revision, error), "fixture runtime switch rejected");
    pendingRuntime.reset();
}
entt::entity Character(uint32_t pid, uint32_t vid, DESC* desc = nullptr, int map = 1, int x = 500, int y = 500) {
    const auto actor = g_registry.create();
    g_registry.emplace<ecs::TagCharacter>(actor);
    if (pid) g_registry.emplace<ecs::TagPC>(actor);
    else g_registry.emplace<ecs::TagNPC>(actor);
    g_registry.emplace<ecs::PlayerID>(actor, pid);
    g_registry.emplace<ecs::VIDComponent>(actor, vid);
    g_registry.emplace<ecs::MapIndex>(actor, map);
    g_registry.emplace<ecs::Position>(actor, x, y, 0);
    if (pid) byPID[pid] = actor;
    byVID[vid] = actor;
    if (desc) {
        g_registry.emplace<ecs::NetworkSession>(actor, desc);
        desc->SetEntity(actor);
    }
    return actor;
}
void RemoveCharacter(entt::entity actor) {
    if (!g_registry.valid(actor)) return;
    const auto pid = g_registry.get<ecs::PlayerID>(actor).pid;
    const auto vid = g_registry.get<ecs::VIDComponent>(actor).value;
    if (const auto it = byPID.find(pid); it != byPID.end() && it->second == actor) byPID.erase(it);
    if (const auto it = byVID.find(vid); it != byVID.end() && it->second == actor) byVID.erase(it);
    g_registry.destroy(actor);
}
template<class T> T Packet(const DESC& desc, size_t index, uint8_t header) {
    const auto& frames = wire.at(&desc);
    Check(index < frames.size(), "target wire frame missing");
    const auto& bytes = frames[index];
    Check(bytes.size() == sizeof(T) && bytes.front() == header, "target wire layout/header changed");
    T value{};
    std::memcpy(&value, bytes.data(), sizeof(value));
    return value;
}
bool HasUpdate(const DESC& desc, int id) {
    for (const auto& frame : wire[&desc]) {
        if (frame.front() != HEADER_GC_TARGET_UPDATE) continue;
        TPacketGCTargetUpdate value{}; std::memcpy(&value, frame.data(), sizeof(value));
        if (value.lID == id) return true;
    }
    return false;
}
struct Fixture {
    CTargetManager& manager;
    DESC& desc;
    entt::entity owner{entt::null}, subject{entt::null};
    void Reset() {
        onPacket = {}; onTarget = {};
        ecs::MapWorld::instance().Activities().Clear();
        g_registry.clear(); byPID.clear(); byVID.clear();
        Check(TargetCount() == 0 && ecs::MapWorld::instance().Activities().Size() == 0, "target reset leaked state or deadline");
        wire.clear(); calls.clear(); coordinateReads = 0;
        SetRuntime("fixture-current");
        owner = Character(7, 101, &desc);
        subject = Character(0, 201, nullptr, 1, 2000, 2500);
    }
    entt::entity Pos(const char* name = "place", int x = 3000, int y = 3500, int send = 1, uint32_t quest = 10) {
        return manager.CreateTarget(owner, quest, name, TARGET_TYPE_POS, x, y, 1, "A target place", send);
    }
    entt::entity Vid(const char* name = "enemy", int send = 1, uint32_t quest = 10) {
        return manager.CreateTarget(owner, quest, name, TARGET_TYPE_VID, 201, 0, 1, "A target actor", send);
    }
};

void PositionWireAndCopies(Fixture& f) {
    f.Reset();
    const auto marker = f.Pos();
    const auto captured = f.manager.Read(marker);
    Check(marker != entt::null && captured && f.manager.Current(*captured), "position target did not publish ECS state");
    Check(captured->entity == marker && captured->owner == f.owner && captured->pid == 7 && captured->questIndex == 10 &&
        captured->map == ecs::MapWorld::instance().MapRuntime().Find(1) && captured->subject == entt::null,
        "position snapshot lost exact identities");
    Check(TargetCount() == 1 && ecs::MapWorld::instance().Activities().Size() == 1, "position target has duplicate or missing ownership");
    const auto create = Packet<TPacketGCTargetCreate>(f.desc, 0, HEADER_GC_TARGET_CREATE);
    Check(sizeof(create) == 43 && create.bType == TARGET_TYPE_POS && create.lID == captured->id && create.dwVID == 3000 &&
        std::string(create.szName) == "A target place", "position create packet fields changed");
    auto copy = *captured; copy.arg1 = 1; copy.description = "changed";
    Check(f.manager.Read(marker)->arg1 == 3000 && f.manager.Read(marker)->description == "A target place", "snapshot mutated authoritative target state");
    Advance(24); Check(wire[&f.desc].size() == 1, "target tick dispatched before initial second");
    Advance(1);
    const auto update = Packet<TPacketGCTargetUpdate>(f.desc, 1, HEADER_GC_TARGET_UPDATE);
    Check(sizeof(update) == 13 && update.lID == create.lID && update.lX == 3000 && update.lY == 3500 && calls.empty(),
        "position update or arrival distance changed");
    Check(f.manager.Read(marker)->oldX == 3000 && f.manager.Read(marker)->oldY == 3500, "target update position did not persist");
    f.manager.DeleteTarget(f.owner, 10, "place");
    const auto deleted = Packet<TPacketGCTargetDelete>(f.desc, 2, HEADER_GC_TARGET_DELETE);
    Check(sizeof(deleted) == 5 && deleted.lID == create.lID && !f.manager.Read(marker) && !f.manager.Current(*captured),
        "target deletion retained state or changed packet ID");
    Check(TargetCount() == 0 && ecs::MapWorld::instance().Activities().Size() == 0, "deletion leaked target or activity");
    f.manager.DeleteTarget(f.owner, 10, "place");
    Check(wire[&f.desc].size() == 3, "idempotent deletion sent another frame");
}
void HiddenAndNamedReplacement(Fixture& f) {
    f.Reset();
    const auto hidden = f.Pos("hidden", 600, 600, 0);
    Check(hidden != entt::null && wire[&f.desc].empty(), "hidden target sent create frame");
    Advance(25);
    Check(calls.size() == 1 && calls[0].verb == "arrive" && wire[&f.desc].empty(), "hidden target stopped quest arrival or sent update");
    f.manager.DeleteTarget(f.owner, 10, "hidden");
    Check(wire[&f.desc].empty(), "hidden target sent delete frame");
    const auto first = f.Pos("replace"); const auto old = *f.manager.Read(first);
    const auto otherQuest = f.Pos("replace", 4000, 4000, 1, 11);
    const auto fresh = f.manager.CreateTarget(f.owner, 10, "replace", TARGET_TYPE_VID, 201, 0, 1,
        "0123456789012345678901234567890123456789", 1);
    const auto now = f.manager.FindTarget(f.owner, 10, "replace");
    Check(fresh != entt::null && now && now->entity == fresh && now->id != old.id && !f.manager.Current(old), "named replacement revived old entity or public ID");
    Check(f.manager.Read(otherQuest).has_value() && TargetCount() == 2, "replacement erased a different quest's target");
    const auto del = Packet<TPacketGCTargetDelete>(f.desc, 2, HEADER_GC_TARGET_DELETE);
    const auto create = Packet<TPacketGCTargetCreate>(f.desc, 3, HEADER_GC_TARGET_CREATE);
    Check(del.lID == old.id && create.lID == now->id && create.dwVID == 201 && create.bType == TARGET_TYPE_VID &&
        std::string(create.szName).size() == 32 && create.szName[32] == '\0', "replacement wire identity or bounded description changed");
    const auto click = f.manager.GetTargetInfo(f.owner, f.subject);
    Check(click && click->entity == fresh && click->questIndex == 10 && click->name == "replace", "click lookup did not return copied exact target identity");
    f.manager.DeleteTarget(f.owner, 10, nullptr);
    Check(!f.manager.Read(fresh) && f.manager.Read(otherQuest), "quest clear crossed quest boundary");
}
void ClickSlotOrderAndLogout(Fixture& f) {
    f.Reset();
    const auto first = f.Vid("first", 1, 50);
    const auto second = f.Vid("second", 1, 5);
    auto click = f.manager.GetTargetInfo(f.owner, f.subject);
    Check(click && click->entity == first && click->questIndex == 50,
        "click target priority changed from creation order to sorted quest keys");
    const auto replaced = f.Vid("first", 1, 50);
    click = f.manager.GetTargetInfo(f.owner, f.subject);
    Check(replaced != first && click && click->entity == replaced,
        "named replacement moved the original click-priority slot");
    f.manager.DeleteTarget(f.owner, 50, "first");
    click = f.manager.GetTargetInfo(f.owner, f.subject);
    Check(click && click->entity == second, "deleting the first marker lost the next click candidate");
    bool attempted{};
    onPacket = [&](const DESC*, uint8_t header) {
        if (header != HEADER_GC_TARGET_DELETE || attempted) return;
        attempted = true;
        Check(f.Pos("logout-reentry") == entt::null, "logout callback recreated a target for its retiring owner");
    };
    f.manager.Logout(f.owner); onPacket = {};
    Check(attempted && TargetCount() == 0 && ecs::MapWorld::instance().Activities().Size() == 0,
        "logout did not remove the original cohort after a packet callback");
}
void TrackedActorAndDeath(Fixture& f) {
    f.Reset();
    const auto marker = f.Vid(); const auto old = *f.manager.Read(marker);
    Advance(25);
    const auto update = Packet<TPacketGCTargetUpdate>(f.desc, 1, HEADER_GC_TARGET_UPDATE);
    Check(update.lX == 2000 && update.lY == 2500 && old.subject == f.subject, "tracked actor used an integer-only or wrong position source");
    g_registry.get<ecs::Position>(f.subject) = {700, 600, 0};
    Advance(125);
    Check(calls.size() == 1 && calls[0].verb == "arrive", "nearby tracked actor did not notify arrive");
    RemoveCharacter(f.subject);
    const auto replacement = Character(0, 201, nullptr, 1, 550, 550);
    Check(replacement != old.subject && !f.manager.GetTargetInfo(f.owner, replacement), "VID reuse adopted a new click subject");
    Advance(125);
    Check(calls.size() == 2 && calls.back().verb == "die" && !f.manager.Read(marker), "lost captured actor did not emit one die then retire");
    const auto count = calls.size(); Advance(1000);
    Check(calls.size() == count && TargetCount() == 0 && ecs::MapWorld::instance().Activities().Size() == 0,
        "dead tracked actor repeated its completion or leaked ownership");
}
void PollingAndPause(Fixture& f) {
    f.Reset();
    f.Pos("far", 4000, 500); Advance(25);
    const auto firstReads = coordinateReads;
    Advance(55); Check(coordinateReads == firstReads, "adaptive target deadline fired early");
    Advance(1); Check(coordinateReads > firstReads, "adaptive target deadline did not use distance interval");
    f.manager.DeleteTarget(f.owner, 10, nullptr); calls.clear(); wire.clear();
    f.Pos("arrival", 600, 600);
    onTarget = [](const QuestCall&) { return false; };
    Advance(25); Check(calls.size() == 1, "first arrive missing");
    Advance(1000); Check(calls.size() == 2, "late target update performed catch-up bursts");
    Advance(24); Check(calls.size() == 2, "unhandled arrival retried before one second");
    Advance(1); Check(calls.size() == 3, "unhandled arrival lost one-second retry");
    onTarget = {};
    const auto snap = *f.manager.FindTarget(f.owner, 10, "arrival");
    g_registry.get<ecs::MapIndex>(f.owner).value = 2;
    const auto before = wire[&f.desc].size(), events = calls.size();
    Advance(500);
    Check(f.manager.Current(snap) && wire[&f.desc].size() == before && calls.size() == events,
        "off-map target did not pause while captured map remained alive");
    g_registry.get<ecs::MapIndex>(f.owner).value = 1;
    Advance(125); Check(calls.size() == events + 1, "return to original map did not resume target");
}
void OwnerAndMapGenerations(Fixture& f) {
    f.Reset();
    const auto oldMarker = f.Pos(); const auto old = *f.manager.Read(oldMarker);
    RemoveCharacter(f.owner);
    const auto freshOwner = Character(7, 101, &f.desc);
    Check(freshOwner != old.owner, "owner generation fixture did not recycle entity");
    f.owner = freshOwner;
    const auto freshMarker = f.Pos(); const auto fresh = *f.manager.Read(freshMarker);
    wire.clear();
    f.manager.Logout(old.owner);
    Check(f.manager.Current(fresh) && !f.manager.Read(oldMarker), "old-session logout deleted new-login target");
    Advance(25);
    Check(HasUpdate(f.desc, fresh.id) && !HasUpdate(f.desc, old.id), "stale owner callback reached recycled PID/descriptor");
    f.manager.Logout(freshOwner);
    Check(!f.manager.Read(freshMarker) && ecs::MapWorld::instance().Activities().Size() == 0, "logout did not remove exact owner's deadlines");
    const auto mapMarker = f.Pos("old-map"); const auto captured = *f.manager.Read(mapMarker);
    auto& maps = ecs::MapWorld::instance().MapRuntime();
    Check(maps.BeginDrain(captured.map), "target map drain fixture failed");
    wire.clear(); calls.clear(); Advance(25);
    Check(!f.manager.Read(mapMarker) && calls.empty() && !HasUpdate(f.desc, captured.id), "draining map target dispatched or retained state");
    Check(maps.Retire(captured.map), "target map retirement fixture failed");
    ecs::map::SectorBinding binding{0, nullptr};
    const auto reused = maps.Publish(1, 1, {0,0,6400,6400,50}, std::span(&binding,1));
    Check(reused != captured.map && !f.manager.Current(captured), "same-index map revived old target");
    const auto next = f.Pos("old-map");
    Check(f.manager.Read(next)->map == reused, "new target did not bind replacement map generation");
}
void CallbackReplacement(Fixture& f) {
    for (const bool dead : {false, true}) {
        f.Reset();
        const auto oldMarker = dead ? f.Vid("reentrant") : f.Pos("reentrant", 600, 600);
        const auto old = *f.manager.Read(oldMarker);
        entt::entity successor = entt::null;
        if (dead) { RemoveCharacter(f.subject); f.subject = Character(0, 201, nullptr, 1, 4000, 4000); }
        onTarget = [&](const QuestCall& call) {
            Check(call.verb == (dead ? "die" : "arrive"), "callback phase changed");
            successor = dead ? f.Vid("reentrant") : f.Pos("reentrant", 4000, 4000);
            return true;
        };
        Advance(25); onTarget = {};
        const auto now = f.manager.FindTarget(f.owner, 10, "reentrant");
        Check(successor != entt::null && now && now->entity == successor && now->id != old.id && !f.manager.Read(oldMarker),
            "old quest callback erased or overwrote same-name successor");
        Check(now->oldX == 0 && now->oldY == 0 && TargetCount() == 1 && ecs::MapWorld::instance().Activities().Size() == 1,
            "old callback updated fresh target coordinates or left orphan state");
    }
    f.Reset();
    bool replaced{}; entt::entity successor = entt::null;
    onPacket = [&](const DESC*, uint8_t header) {
        if (header != HEADER_GC_TARGET_CREATE || replaced) return;
        replaced = true; successor = f.Pos("packet", 4000, 4000);
    };
    f.Pos("packet"); onPacket = {};
    Check(successor != entt::null && f.manager.FindTarget(f.owner, 10, "packet")->entity == successor &&
        TargetCount() == 1 && ecs::MapWorld::instance().Activities().Size() == 1,
        "create packet callback leaked outer target or overwrote successor");
    const auto survivor = *f.manager.Read(successor);
    f.Pos("second");
    bool added{}; entt::entity third = entt::null;
    onPacket = [&](const DESC*, uint8_t header) {
        if (header != HEADER_GC_TARGET_DELETE || added) return;
        added = true; third = f.Pos("third");
    };
    f.manager.DeleteTarget(f.owner, 10, nullptr); onPacket = {};
    Check(third != entt::null && f.manager.Read(third) && !f.manager.Read(successor) && TargetCount() == 1,
        "delete fan-out included callback-created successor or skipped original target");
    Check(!f.manager.Current(survivor), "deleted snapshot remained current");
}
void ReloadCannotEraseSuccessor(Fixture& f) {
    f.Reset();
    const auto previous = f.Pos("old-clear");
    const auto originalState = *f.manager.Read(previous);
    SetRuntime("active-clear-runtime");
    const auto retained = f.manager.FindTarget(f.owner, 10, "old-clear");
    Check(retained && retained->entity == previous && retained->id == originalState.id && retained->runtime == originalState.runtime,
        "active VM lost query access to its retained pre-reload target");
    const auto active = f.Pos("active-clear");
    const auto otherQuest = f.Pos("other-quest", 4000, 4000, 1, 11);
    f.manager.DeleteTarget(f.owner, 10, nullptr);
    Check(!f.manager.Read(previous) && !f.manager.Read(active) && f.manager.Read(otherQuest),
        "active VM clear failed to retire older and current targets within its quest boundary");
    f.Reset();
    const auto oldRuntime = quest::CQuestManager::instance().ActiveRuntime();
    const auto original = f.Pos("reload-key");
    SetRuntime("new-script");
    const auto successor = f.Pos("reload-key", 4000, 4000);
    const auto fresh = *f.manager.Read(successor);
    Check(successor != original && !f.manager.Read(original), "current quest generation did not supersede old named target");
    {
        quest::RuntimeScope oldScope(quest::CQuestManager::instance(), oldRuntime, true);
        Check(!f.manager.FindTarget(f.owner, 10, "reload-key"), "old VM found a newer generation's named target");
        f.manager.DeleteTarget(f.owner, 10, "reload-key");
        Check(f.manager.Current(fresh), "old VM deleted newer named target");
        Check(f.Pos("reload-key", 600, 600) == entt::null && f.manager.Current(fresh),
            "old VM replaced a newer generation's target");
    }
}
void QuestRuntimeAndRawLifecycle(Fixture& f) {
    f.Reset();
    const auto oldRuntime = quest::CQuestManager::instance().ActiveRuntime();
    const auto marker = f.Pos("old-script", 600, 600);
    SetRuntime("replacement-runtime");
    const auto newRuntime = quest::CQuestManager::instance().ActiveRuntime();
    Advance(25);
    Check(calls.size() == 1 && calls.back().runtime == oldRuntime && quest::CQuestManager::instance().ActiveRuntime() == newRuntime,
        "target callback used reloaded quest generation or did not restore runtime scope");
    oldRuntime->closed = true; const auto count = calls.size(); Advance(125);
    Check(calls.size() == count && !f.manager.Read(marker), "closed quest generation executed target callback");
    const auto raw = f.Pos("raw"); const auto snapshot = *f.manager.Read(raw);
    g_registry.destroy(raw);
    Check(!f.manager.Read(raw) && !f.manager.FindTarget(f.owner, 10, "raw") && ecs::MapWorld::instance().Activities().Size() == 0,
        "raw ECS target destroy left directory or activity ownership");
    const auto next = f.Pos("raw");
    Check(next != raw && !f.manager.Current(snapshot), "recycled target entity revived old snapshot");
}
struct ConstructObserver {
    std::function<void(entt::registry&, entt::entity)> action;
    void Run(entt::registry& actors, entt::entity entity) { action(actors, entity); }
};
void SafePublicationAndAccess(Fixture& f) {
    for (int mode = 0; mode < 3; ++mode) {
        f.Reset(); bool entered{}; entt::entity successor = entt::null;
        ConstructObserver observer;
        observer.action = [&](entt::registry& actors, entt::entity candidate) {
            if (entered) return; entered = true;
            if (mode == 0) actors.destroy(candidate);
            else if (mode == 1) actors.remove<State>(candidate);
            else successor = f.Pos("construct", 4000, 4000);
        };
        entt::scoped_connection connection{g_registry.on_construct<State>().connect<&ConstructObserver::Run>(observer)};
        const auto outer = f.Pos("construct");
        connection.release();
        if (mode < 2) Check(outer == entt::null && TargetCount() == 0 && ecs::MapWorld::instance().Activities().Size() == 0,
            "constructor retirement published an orphan target/deadline");
        else Check(successor != entt::null && f.manager.FindTarget(f.owner, 10, "construct")->entity == successor && TargetCount() == 1,
            "outer target publication overwrote constructor callback winner");
    }
    f.Reset(); const auto marker = f.Pos(); bool rejected{};
    {
        ecs::map::queries::ReadScope scope;
        try { f.manager.DeleteTarget(f.owner, 10, nullptr); }
        catch (const std::logic_error&) { rejected = true; }
    }
    Check(rejected && f.manager.Read(marker).has_value(), "read-only map traversal mutated target state");
    Check(std::async(std::launch::async, [&] {
        try { f.manager.Read(marker); } catch (const std::logic_error&) { return true; }
        return false;
    }).get(), "worker thread read live target registry");
    Check(f.manager.CreateTarget(f.owner, 10, "bad", 99, 1, 1, 1) == entt::null &&
        f.manager.CreateTarget(f.owner, 10, "wrong-map", TARGET_TYPE_POS, 1, 1, 2) == entt::null,
        "invalid target kind or initial owner map admitted");
    f.manager.Logout(f.owner);
    Check(TargetCount() == 0 && ecs::MapWorld::instance().Activities().Size() == 0, "access guard recovery left target state");
}
}

std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("quest-target-test"); return logger;
}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger() { return logging::GetLogger(); }
ecs::MapWorld::MapWorld() = default;
ecs::MapWorld::~MapWorld() = default;
CHARACTER_MANAGER::CHARACTER_MANAGER() = default;
CHARACTER_MANAGER::~CHARACTER_MANAGER() = default;
entt::entity CHARACTER_MANAGER::FindEntityByPID(uint32_t pid) {
    const auto it = byPID.find(pid); return it == byPID.end() ? entt::entity(entt::null) : it->second;
}
entt::entity CHARACTER_MANAGER::FindEntity(uint32_t vid) {
    const auto it = byVID.find(vid); return it == byVID.end() ? entt::entity(entt::null) : it->second;
}
namespace ecs::PlayerRuntime {
uint32_t GetPlayerID(entt::entity actor) { Live(actor); return g_registry.get<ecs::PlayerID>(actor).pid; }
uint32_t GetPacketVID(entt::entity actor) { Live(actor); return g_registry.get<ecs::VIDComponent>(actor).value; }
int32_t GetMapIndex(entt::entity actor) { Live(actor); return g_registry.get<ecs::MapIndex>(actor).value; }
int32_t GetX(entt::entity actor) { Live(actor); ++coordinateReads; return g_registry.get<ecs::Position>(actor).x; }
int32_t GetY(entt::entity actor) { Live(actor); return g_registry.get<ecs::Position>(actor).y; }
LPDESC GetDesc(entt::entity actor) { Live(actor); const auto* session = g_registry.try_get<ecs::NetworkSession>(actor); return session ? session->desc : nullptr; }
std::string_view GetName(entt::entity actor) { Live(actor); return "target-fixture"; }
}
namespace quest {
CQuestManager::CQuestManager() { m_currentRuntime = m_activeRuntime = std::make_shared<RuntimeGeneration>(); }
CQuestManager::~CQuestManager() = default;
NPC::NPC() = default;
NPC::~NPC() = default;
PC::PC() = default;
PC::~PC() = default;
bool CQuestManager::CommitReload(const std::string&, std::string&) { m_currentRuntime = m_activeRuntime = pendingRuntime; return bool(pendingRuntime); }
// Only the VM mount leaf is controlled; RuntimeScope itself is production code.
void CQuestManager::SwitchRuntime(const std::shared_ptr<RuntimeGeneration>& runtime) noexcept { m_currentRuntime = runtime; }
void CloseLuaRuntime(lua_State*) { Unexpected(); }
bool CQuestManager::Target(uint32_t pid, uint32_t quest, const char* name, const char* verb) {
    QuestCall call{pid, quest, name, verb, CurrentRuntime()}; calls.push_back(call);
    if (onTarget) { auto callback = onTarget; return callback(call); }
    return true;
}
}
DESC_MANAGER::DESC_MANAGER() = default;
DESC_MANAGER::~DESC_MANAGER() = default;
const DESC_MANAGER::DESC_SET& DESC_MANAGER::GetClientSet() { return descriptors; }
DESC::DESC() { m_socketHandle = 1; m_accountTable = {}; descriptors.insert(this); }
DESC::~DESC() { descriptors.erase(this); }
void DESC::Packet(const void* data, int size) {
    Check(data && size > 0 && descriptors.contains(this), "invalid target packet transport leaf");
    const auto* bytes = static_cast<const uint8_t*>(data);
    wire[this].emplace_back(bytes, bytes + size);
    if (onPacket) { auto callback = onPacket; callback(this, bytes[0]); }
}
void DESC::BufferedPacket(const void*, int) { Unexpected(); }
void DESC::Destroy() { Unexpected(); }
void DESC::SetPhase(int) { Unexpected(); }
void DESC::OnInput() { Unexpected(); }
void DESC::OnPeerGone() { Unexpected(); }
void DESC::OnBytesWritten(std::size_t) { Unexpected(); }
CInputProcessor::CInputProcessor() = default;
bool CInputProcessor::Process(DESC*, const void*, int, int&) { Unexpected(); }
void CInputProcessor::Handshake(DESC*, const char*) { Unexpected(); }
CInputHandshake::CInputHandshake() = default;
CInputHandshake::~CInputHandshake() = default;
int CInputHandshake::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputLogin::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputMain::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputDead::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputDB::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
bool CInputDB::Process(DESC*, const void*, int, int&) { Unexpected(); }
CInputP2P::CInputP2P() = default;
int CInputP2P::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
CPacketInfo::CPacketInfo() : m_pCurrentPacket(nullptr), m_dwStartTime(0) {}
CPacketInfo::~CPacketInfo() = default;
CPacketInfoCG::CPacketInfoCG() = default;
CPacketInfoGG::CPacketInfoGG() = default;
CPacketInfoCG::~CPacketInfoCG() = default;
CPacketInfoGG::~CPacketInfoGG() = default;
void intrusive_ptr_add_ref(EVENT*) { Unexpected(); }
void intrusive_ptr_release(EVENT*) { Unexpected(); }

int main() {
    try {
        ecs::MapWorld world;
        ecs::map::SectorBinding first{0, nullptr}, second{ecs::map::SectorPackageAt(12800,0), nullptr};
        Check(bool(world.MapRuntime().Publish(1,1,{0,0,6400,6400,50},std::span(&first,1))), "first target map fixture failed");
        Check(bool(world.MapRuntime().Publish(2,2,{12800,0,6400,6400,50},std::span(&second,1))), "second target map fixture failed");
        CHARACTER_MANAGER characters; quest::CQuestManager quests; DESC_MANAGER sessions; DESC desc;
        {
            CTargetManager manager; Fixture f{manager, desc};
            const auto run = [&](const char* name, auto test) {
                std::cerr << "[quest-target] " << name << '\n';
                test(f);
            };
            run("PositionWireAndCopies", PositionWireAndCopies);
            run("HiddenAndNamedReplacement", HiddenAndNamedReplacement);
            run("ClickSlotOrderAndLogout", ClickSlotOrderAndLogout);
            run("TrackedActorAndDeath", TrackedActorAndDeath);
            run("PollingAndPause", PollingAndPause);
            run("OwnerAndMapGenerations", OwnerAndMapGenerations);
            run("CallbackReplacement", CallbackReplacement);
            run("ReloadCannotEraseSuccessor", ReloadCannotEraseSuccessor);
            run("QuestRuntimeAndRawLifecycle", QuestRuntimeAndRawLifecycle);
            run("SafePublicationAndAccess", SafePublicationAndAccess);
            f.Pos("destructor");
        }
        Check(TargetCount() == 0 && world.Activities().Size() == 0, "manager destruction leaked target state or callback");
        g_registry.clear(); byPID.clear(); byVID.clear();
        std::cout << "Quest target lifecycle: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Quest target lifecycle failure: " << e.what() << '\n'; return 1;
    }
}
