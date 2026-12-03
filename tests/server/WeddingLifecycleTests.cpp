#include "TimerTestHarness.hpp"
#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/social/wedding.h"
#include "../../SRC/Server/GameServer/network/desc_manager.h"
#include "../../SRC/Server/GameServer/network/desc_client.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/world/regen.h"
#include "../../SRC/Server/GameServer/core/locale_service.h"
#include "../../SRC/Server/GameServer/core/config.h"
#include "../../SRC/Server/GameServer/ecs/services/TimerService.hpp"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/components/social_components.hpp"
#include "../../SRC/Server/GameServer/item/TypedDrops.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/ChatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include <Core/Logging.hpp>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include "PrivateMapFixture.hpp"

// Real wedding.cpp with entity-only fixtures. Sectree/desc/DB services are
// doubles; no private map file, socket or database is touched.
entt::registry g_registry;
int passes_per_sec = 25;
LPHEART thecore_heart = nullptr;
int64_t thecore_pulse() { return 0; }
namespace {
timer_test::Harness timerHarness; int dbMarker = 0; }
LPCLIENT_DESC db_clientdesc = reinterpret_cast<LPCLIENT_DESC>(&dbMarker);

namespace {
int checks = 0, cancels = 0, dbPackets = 0, descDestroyed = 0;
int privateMapsCreated = 0, privateMapsDestroyed = 0, privateMapIndex = 810001;
PrivateMapFixture* privateFixturePtr=nullptr;
bool allowFind = true;
std::vector<std::pair<entt::entity, std::string>> chat;
std::vector<entt::entity> warped, observerOn, observerOff;
struct Grant { entt::entity character; auriga::item::ItemGrant item; };
std::vector<Grant> granted;
std::vector<int32_t> destroyedMapIndices;
std::unordered_map<LPDESC, entt::entity> descOwners;
std::function<void(entt::entity)> onDestroyDesc;
std::function<void(entt::entity)> onWarp, onChat;
ecs::timers::Handle scheduled;
std::vector<ecs::timers::Handle> retainedEvents;

struct Player { uint32_t pid = 0; uint8_t level = 10; };

void Check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}
entt::entity PlayerEntity(uint32_t pid, uint8_t level = 10) {
    const auto entity = g_registry.create();
    g_registry.emplace<Player>(entity).pid = pid;
    g_registry.get<Player>(entity).level = level;
    return entity;
}
void Reset() {
    if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().Clear();
    if (privateFixturePtr) privateFixturePtr->Clear();
    g_registry.clear();
    scheduled.reset();
    retainedEvents.clear();
    timerHarness.Clear();
    Check(timerHarness.Count() == 0, "event leaked");
    chat.clear(); warped.clear(); observerOn.clear(); observerOff.clear(); granted.clear();
    descOwners.clear(); destroyedMapIndices.clear();
    onDestroyDesc = {}; onWarp = {}; onChat = {};
    dbPackets = descDestroyed = privateMapsCreated = privateMapsDestroyed = 0;
    privateMapIndex = 810001;
    if (privateFixturePtr) { privateFixturePtr->AddTemplate(81); privateFixturePtr->Next(privateMapIndex); }
    allowFind = true;
}
LPDESC DescToken(entt::entity e) { return reinterpret_cast<LPDESC>(static_cast<uintptr_t>(0x1000 + entt::to_entity(e))); }
}

// Production WeddingManager instance (main.cpp constructs one as well).
marriage::WeddingManager wedding_manager;
DESC_MANAGER desc_manager;
ecs::MapWorld sectree_manager;
PrivateMapFixture privateFixture{sectree_manager.MapRuntime(), sectree_manager.MembershipOps()};

std::shared_ptr<spdlog::logger> logging::GetErrorLogger() {
    static auto logger = std::make_shared<spdlog::logger>("wedding-error-test");
    return logger;
}
std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("wedding-test");
    return logger;
}
void DESC::Packet(const void*, int) {}

// Event scheduler doubles: the test drives callbacks explicitly.
ecs::timers::Handle ecs::timers::Schedule(ecs::timers::Callback callback, std::unique_ptr<ecs::timers::Data> data, int64_t delay) {
    const auto result = timerHarness.Schedule(callback, std::move(data), delay);
    scheduled = result; retainedEvents.push_back(result); return result;
}
bool ecs::timers::Cancel(ecs::timers::Handle* value) {
    const bool cancelled = value && timerHarness.Cancel(*value);
    if (cancelled) ++cancels;
    return cancelled;
}
bool ecs::timers::Cancel(ecs::timers::Handle& value) { return Cancel(&value); }
bool ecs::timers::Valid(ecs::timers::Handle value) { return timerHarness.Valid(value); }
void CLIENT_DESC::DBPacket(uint8_t, uint32_t, const void*, uint32_t) { ++dbPackets; }

ecs::MapWorld::MapWorld() = default;
ecs::MapWorld::~MapWorld() = default;
DESC_MANAGER::DESC_MANAGER() = default;
DESC_MANAGER::~DESC_MANAGER() = default;

bool map_allow_find(int32_t) { return allowFind; }
bool regen_do(const char*, int32_t, int, int, entt::entity, bool) { return true; }
const std::string& LocaleService_GetMapPath() { static const std::string path = "/never/read"; return path; }

namespace ecs {
map::Instances MapInstances() {
    return {sectree_manager.MapRuntime(), sectree_manager.MembershipOps(), {false, true},
        {nullptr, [](void*, map::InstanceEvent event, map::PublishedMap instance) noexcept {
            if (event == map::InstanceEvent::Created) { ++privateMapsCreated; privateFixture.Track(instance); }
            if (event == map::InstanceEvent::Drained) sectree_manager.Activities().CancelMap(instance.map);
            if (event == map::InstanceEvent::Retired) { ++privateMapsDestroyed; destroyedMapIndices.push_back(instance.index); }
        }}};
}
}
namespace ecs::PlayerRuntime {
bool IsValid(entt::entity e) { return e != entt::null && g_registry.valid(e); }
bool IsPC(entt::entity e) { return g_registry.valid(e) && g_registry.all_of<Player>(e); }
LPDESC GetDesc(entt::entity e) {
    if (!IsPC(e)) return nullptr;
    const auto token = DescToken(e);
    descOwners[token] = e;
    return token;
}
uint32_t GetPlayerID(entt::entity e) {
    const auto* player = g_registry.try_get<Player>(e);
    return player ? player->pid : 0;
}
std::string_view GetName(entt::entity e) { return IsPC(e) ? "player" : "other"; }
void DestroyCharacter(entt::entity e) {
    marriage::WeddingSystem::SetMemberMap(e, entt::null);
    if (g_registry.valid(e)) g_registry.destroy(e);
}
void SetObserverMode(entt::entity e, bool on) {
    Check(g_registry.valid(e), "observer mode on a stale entity");
    (on ? observerOn : observerOff).push_back(e);
}
}

namespace ecs::PointSystem {
int GetLevel(entt::entity e) {
    const auto* player = g_registry.try_get<Player>(e);
    return player ? player->level : 10;
}
}

namespace ecs {
void ChatSystem::Send(entt::entity e, uint8_t, const char* format, ...) {
    char message[256]{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    chat.emplace_back(e, message);
}
#ifdef TEXTS_IMPROVEMENT
void ChatSystem::SendNew(entt::entity e, uint8_t, uint32_t, const char* format, ...) {
    Check(ecs::PlayerRuntime::IsPC(e),"wedding notice reached a stale/non-player actor");
    chat.emplace_back(e, format ? format : "");
    if(onChat){const auto callback=onChat;callback(e);}
}
#endif
}

namespace ecs::MovementSystem {
void ExitToSavedLocation(entt::entity e) { warped.push_back(e); if (onWarp) { auto callback = onWarp; callback(e); } }
}

void QueueTypedItemGrant(entt::entity character, const auriga::item::ItemGrant& grant) {
    granted.push_back({character, grant});
}

void DESC_MANAGER::DestroyDesc(LPDESC desc, bool) {
    ++descDestroyed;
    const auto it = descOwners.find(desc);
    if (it == descOwners.end())
        return;
    const entt::entity owner = it->second;
    descOwners.erase(it);
    if (onDestroyDesc)
        onDestroyDesc(owner);
}

namespace {
marriage::WeddingManager& Manager() { return marriage::WeddingManager::instance(); }
ecs::WeddingMapState& State(entt::entity map) { return g_registry.get<ecs::WeddingMapState>(map); }

bool HasChat(entt::entity character, const std::string& text) {
    for (const auto& [target, message] : chat)
        if (target == character && message == text)
            return true;
    return false;
}

void RequestFailureAndRecovery() {
    Reset();
    allowFind = false;
    Manager().Request(1, 2);
    Check(privateMapsCreated == 0 && Manager().Find(privateMapIndex) == entt::null, "disallowed wedding map was created");
    allowFind = true;
    Manager().Request(1, 2);
    const auto map = Manager().Find(privateMapIndex);
    Check(map != entt::null && privateMapsCreated == 1 && dbPackets == 1, "wedding request did not publish a map");
    Check(State(map).mapIndex == privateMapIndex && State(map).pid1 == 1 && State(map).pid2 == 2,
        "wedding map lost its durable identifiers");

    // A directly retired map must not be reachable, and a new request on the
    // same private index replaces the stale index entry.
    ecs::MapInstances().Retire(State(map).mapHandle);
    g_registry.destroy(map);
    Check(Manager().Find(privateMapIndex) == entt::null, "stale map handle stayed reachable");
    Manager().Request(3, 4);
    const auto replacement = Manager().Find(privateMapIndex);
    Check(replacement != entt::null && replacement != map && State(replacement).pid1 == 3,
        "stale manager entry was not replaced");
}

void MembershipLifecycle() {
    Reset();
    Manager().Request(101, 102);
    const auto map = Manager().Find(privateMapIndex);
    Check(map != entt::null, "wedding map missing");

    const auto leader = PlayerEntity(101, 20);
    const auto guest = PlayerEntity(102, 5);
    const auto other = PlayerEntity(103, 20);

    marriage::WeddingSystem::SetMemberMap(leader, map);
    marriage::WeddingSystem::SetMemberMap(guest, map);
    Check(marriage::WeddingSystem::IsMember(map, leader) && marriage::WeddingSystem::IsMember(map, guest)
        && !marriage::WeddingSystem::IsMember(map, other), "membership set is wrong");
    Check(State(map).members.size() == 2, "member count mismatch");
    Check(marriage::WeddingSystem::GetMemberMap(leader) == map
        && marriage::WeddingSystem::GetMemberMap(other) == entt::null, "character relation mismatch");
    Check(observerOn.size() == 1 && observerOn.front() == guest, "low level guest did not become an observer");
    Check(HasChat(guest, "DayMode dark") == false, "local event was sent before it was set");

    // Repeating the same map is idempotent.
    marriage::WeddingSystem::SetMemberMap(leader, map);
    Check(State(map).members.size() == 2 && observerOn.size() == 1, "repeated join changed membership");

    // Null map releases the relation and clears the observer flag.
    marriage::WeddingSystem::SetMemberMap(guest, entt::null);
    Check(!marriage::WeddingSystem::IsMember(map, guest) && State(map).members.size() == 1,
        "leaving the map did not remove the member");
    Check(observerOff.size() == 1 && observerOff.front() == guest, "observer flag was not cleared");
    Check(marriage::WeddingSystem::GetMemberMap(guest) == entt::null, "stale relation survived the leave");

    // A retired map handle never joins and never touches the character.
    const auto stale = map;
    Manager().DestroyWeddingMap(map);
    marriage::WeddingSystem::SetMemberMap(other, stale);
    Check(marriage::WeddingSystem::GetMemberMap(other) == entt::null
        && g_registry.get<ecs::MarriageState>(other).weddingMap == entt::null,
        "stale map handle entered the relation");
}

void FlagsAndCommands() {
    Reset();
    Manager().Request(1, 2);
    const auto map = Manager().Find(privateMapIndex);
    const auto first = PlayerEntity(1, 20), second = PlayerEntity(2, 20);
    marriage::WeddingSystem::SetMemberMap(first, map);
    marriage::WeddingSystem::SetMemberMap(second, map);
    chat.clear();

    marriage::WeddingSystem::SetDark(map, true);
    Check(chat.size() == 2 && HasChat(first, "DayMode dark") && HasChat(second, "DayMode dark"),
        "dark mode was not broadcast");
    marriage::WeddingSystem::SetDark(map, true);
    Check(chat.size() == 2, "repeated dark mode rebroadcast");

    marriage::WeddingSystem::SetSnow(map, true);
    Check(chat.size() == 4 && HasChat(first, "xmas_snow 1"), "snow mode was not broadcast");

    marriage::WeddingSystem::SetMusic(map, true, "wedding.mp3");
    Check(marriage::WeddingSystem::IsPlayingMusic(map) && HasChat(second, "PlayMusic 1 wedding.mp3"),
        "music start was not broadcast");
    marriage::WeddingSystem::SetMusic(map, false, "wedding.mp3");
    Check(!marriage::WeddingSystem::IsPlayingMusic(map) && HasChat(first, "PlayMusic 0 default"),
        "music stop did not restore the default track");

    // A late joiner receives the current local state.
    chat.clear();
    const auto late = PlayerEntity(3, 20);
    marriage::WeddingSystem::SetMemberMap(late, map);
    Check(HasChat(late, "DayMode dark") && HasChat(late, "xmas_snow 1"), "late joiner missed the local events");
    Check(!HasChat(late, "PlayMusic 1 wedding.mp3"), "stopped music was replayed to the late joiner");
}

void WarpAndEndEvent() {
    Reset();
    Manager().Request(1, 2);
    const auto map = Manager().Find(privateMapIndex);
    const auto leader = PlayerEntity(1, 20), partner = PlayerEntity(2, 20);
    const auto guest = PlayerEntity(3, 10), lowLevel = PlayerEntity(4, 9);
    const auto npc = g_registry.create(); // Not a player: members can be NPCs.
    marriage::WeddingSystem::SetMemberMap(leader, map);
    marriage::WeddingSystem::SetMemberMap(partner, map);
    marriage::WeddingSystem::SetMemberMap(guest, map);
    marriage::WeddingSystem::SetMemberMap(lowLevel, map);
    marriage::WeddingSystem::SetMemberMap(npc, map);

    marriage::WeddingSystem::WarpAll(map);
    Check(warped.size() == 4 && warped[0] == leader && warped[1] == partner && warped[2] == guest
        && warped[3] == lowLevel, "warp touched the wrong members");
    Check(timerHarness.Count() == 0, "warp scheduled an event");

    marriage::WeddingSystem::SetEnded(map);
    Check(State(map).endEvent && sectree_manager.Activities().Size() == 1 && timerHarness.Count() == 0, "end activity was not scheduled independently of generic events");
    const auto activity = State(map).endEvent;
    const auto deadline = ecs::MapActivityDeadline(PASSES_PER_SEC(5));
    marriage::WeddingSystem::SetEnded(map);
    Check(sectree_manager.Activities().Size() == 1 && State(map).endEvent == activity, "second end activity was scheduled");

    // The couple, NPCs and guests below level 10 are excluded from the ceremony gift.
    Check(granted.size() == 1 && granted.front().character == guest
        && granted.front().item.key.Category() == auriga::item::ItemCategory::Consumable
        && granted.front().item.key.LocalId() == 535 && granted.front().item.refinementLevel == 0
        && granted.front().item.count == 5, "ceremony must grant five typed medium red potions exactly once");

    warped.clear();
    ecs::UpdateMapActivities(deadline - 1);
    Check(warped.empty(), "wedding end activity fired early");
    ecs::UpdateMapActivities(deadline);
    Check(warped.size() == 4, "end event warp step missed members");
    Check(sectree_manager.Activities().Read(activity)->values[0] == 1, "wedding phase was not retained in ECS activity payload");

    ecs::UpdateMapActivities(deadline + PASSES_PER_SEC(15) - 1);
    Check(g_registry.valid(map), "wedding end activity skipped its fifteen-second delay");
    ecs::UpdateMapActivities(deadline + PASSES_PER_SEC(15));
    Check(Manager().Find(privateMapIndex) == entt::null && !g_registry.valid(map)
        && privateMapsDestroyed == 1 && destroyedMapIndices.size() == 1
        && destroyedMapIndices.front() == privateMapIndex, "finished ceremony was not destroyed");
    Check(!sectree_manager.Activities().Reschedule(activity, deadline) && privateMapsDestroyed == 1, "stale end activity acted again");
}

void DestroyAllReentrancy() {
    Reset();
    Manager().Request(1, 2);
    const auto map = Manager().Find(privateMapIndex);
    const auto first = PlayerEntity(1, 20), second = PlayerEntity(2, 20), third = PlayerEntity(3, 20);
    marriage::WeddingSystem::SetMemberMap(first, map);
    marriage::WeddingSystem::SetMemberMap(second, map);
    marriage::WeddingSystem::SetMemberMap(third, map);

    // The production disconnect path removes the member from the map while the
    // map is being torn down; the loop must terminate and visit each once.
    onDestroyDesc = [](entt::entity e) {
        marriage::WeddingSystem::SetMemberMap(e, entt::null);
        if (g_registry.valid(e)) g_registry.destroy(e);
    };
    marriage::WeddingSystem::DestroyAll(map);
    Check(descDestroyed == 3 && State(map).members.empty(), "destroy-all did not finish");
    Check(!g_registry.valid(first) && !g_registry.valid(second) && !g_registry.valid(third),
        "destroy-all left characters behind");
    Check(g_registry.valid(map), "destroy-all retired the map entity early");
    marriage::WeddingSystem::DestroyAll(map);
    Check(descDestroyed == 3, "repeated destroy-all ran callbacks again");

    // The manager-level destroy removes the map and its private map.
    Manager().DestroyWeddingMap(map);
    Check(!g_registry.valid(map) && Manager().Find(privateMapIndex) == entt::null && privateMapsDestroyed == 1,
        "manager destroy left map state");
    onDestroyDesc = {};
}
}

void StaleWeddingOwnerCannotRetireReplacement() {
    Reset();
    Manager().Request(1,2);
    const auto old=Manager().Find(privateMapIndex);
    Check(old!=entt::null,"wedding stale-owner fixture missing");
    const auto handle=State(old).mapHandle;
    marriage::WeddingSystem::SetEnded(old);
    const auto activity = State(old).endEvent;
    const auto deadline = ecs::MapActivityDeadline(PASSES_PER_SEC(5));
    Check(sectree_manager.Activities().Valid(activity), "stale wedding activity fixture missing");
    Check(ecs::MapInstances().Retire(handle),"wedding external retirement failed");
    Manager().Request(3,4);
    const auto fresh=Manager().Find(privateMapIndex);
    Check(fresh!=entt::null && fresh!=old && State(fresh).mapHandle!=handle,"wedding replacement incarnation missing");
    ecs::UpdateMapActivities(deadline);
    Check(!sectree_manager.Activities().Valid(activity) && g_registry.valid(fresh), "retired wedding activity affected replacement owner");
    const auto count=privateMapsDestroyed;
    Manager().DestroyWeddingMap(old);
    Check(Manager().Find(privateMapIndex)==fresh && ecs::MapInstances().Current(State(fresh).mapHandle) && privateMapsDestroyed==count,
        "late wedding teardown retired replacement instance");
}

void EndWarpOwnerDestruction() {
    Reset(); Manager().Request(1,2);
    const auto map = Manager().Find(privateMapIndex);
    const auto first = PlayerEntity(1,20), second = PlayerEntity(2,20);
    marriage::WeddingSystem::SetMemberMap(first,map); marriage::WeddingSystem::SetMemberMap(second,map);
    marriage::WeddingSystem::SetEnded(map);
    const auto activity = State(map).endEvent;
    const auto deadline = ecs::MapActivityDeadline(PASSES_PER_SEC(5));
    onWarp = [map](entt::entity) { Manager().DestroyWeddingMap(map); };
    ecs::UpdateMapActivities(deadline);
    Check(warped.size() == 1 && !g_registry.valid(map) && privateMapsDestroyed == 1,
        "warp callback did not safely retire its ceremony owner");
    Check(!sectree_manager.Activities().Valid(activity), "destroyed ceremony repeated its active end task");
    ecs::UpdateMapActivities(deadline + PASSES_PER_SEC(15));
    Check(warped.size() == 1 && privateMapsDestroyed == 1, "retired ceremony activity resumed after callback destruction");
}

void NoticeRetirement() {
#ifdef TEXTS_IMPROVEMENT
    Reset();Manager().Request(1,2);
    const auto old=Manager().Find(privateMapIndex);
    const auto first=PlayerEntity(1,20),second=PlayerEntity(2,20);
    marriage::WeddingSystem::SetMemberMap(first,old);marriage::WeddingSystem::SetMemberMap(second,old);
    chat.clear();
    onChat=[old](entt::entity) { Manager().DestroyWeddingMap(old);Manager().Request(3,4); };
    marriage::WeddingSystem::SetEnded(old);
    const auto fresh=Manager().Find(privateMapIndex);
    Check(chat.size()==1&&!g_registry.valid(old)&&fresh!=entt::null&&fresh!=old,
        "wedding notice continued after callback retired and replaced its owner");
    Check(granted.empty()&&State(fresh).members.empty()&&sectree_manager.Activities().Size()==0,
        "old wedding notice gifted or scheduled the replacement ceremony");
    onChat={};

    Reset();Manager().Request(5,6);
    const auto map=Manager().Find(privateMapIndex);
    const auto a=PlayerEntity(5,20),b=PlayerEntity(6,20);
    marriage::WeddingSystem::SetMemberMap(a,map);marriage::WeddingSystem::SetMemberMap(b,map);chat.clear();
    onChat=[&](entt::entity current) {
        const auto other=current==a?b:a;
        marriage::WeddingSystem::SetMemberMap(other,entt::null);
        if(g_registry.valid(other))g_registry.destroy(other);
    };
    marriage::WeddingSystem::Notice(map,CHAT_TYPE_NOTICE,704,"");
    Check(chat.size()==1,"wedding notice reached an actor generation removed by the previous callback");
    onChat={};
#endif
}

int main() {
    privateFixturePtr=&privateFixture;
    try {
        RequestFailureAndRecovery();
        StaleWeddingOwnerCannotRetireReplacement();
        MembershipLifecycle();
        FlagsAndCommands();
        WarpAndEndEvent();
        EndWarpOwnerDestruction();
        NoticeRetirement();
        DestroyAllReentrancy();
        Reset();
        std::cout << "Wedding lifecycle checks passed: " << checks << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
