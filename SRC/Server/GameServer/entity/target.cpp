#include "stdafx.h"
#include "target.h"
#include "char_manager.h"
#include "desc.h"
#include "desc_manager.h"
#include "packet.h"
#include "config.h"
#include "questmanager.h"
#include "../quest/quest_runtime.h"
#include "../ecs/CharacterAccessors.hpp"
#include "../ecs/components/identity_components.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include "../ecs/services/MapActivityService.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include <Core/Logging.hpp>
#include <algorithm>
#include <exception>
#include <cstring>
#include <limits>
#include <vector>

namespace {
using Snapshot = ecs::quest_target::Snapshot;
using State = ecs::quest_target::State;
void Owner() {
    if (auto* world = ecs::MapWorld::instance_ptr()) world->MapRuntime().RequireOwner();
}
void Mutable() { Owner(); ecs::map::queries::RequireMutable(); }
State* Raw(entt::entity target) {
    return g_registry.valid(target) ? g_registry.try_get<State>(target) : nullptr;
}
std::string Text(const char* value) { return value ? std::string(value, std::min<size_t>(32, std::strlen(value))) : std::string{}; }
bool Same(const Snapshot& a, const Snapshot& b) {
    return a.entity == b.entity && a.owner == b.owner && a.subject == b.subject &&
        a.map == b.map && a.runtime == b.runtime && a.pid == b.pid &&
        a.questIndex == b.questIndex && a.id == b.id && a.type == b.type &&
        a.arg1 == b.arg1 && a.arg2 == b.arg2 && a.mapIndex == b.mapIndex &&
        a.name == b.name && a.description == b.description && a.sendToClient == b.sendToClient;
}
bool LiveOwner(const Snapshot& value) {
    auto* characters = CHARACTER_MANAGER::instance_ptr();
    return characters && ecs::IsCharacter(value.owner) && value.pid &&
        g_registry.all_of<ecs::PlayerID>(value.owner) &&
        characters->FindEntityByPID(value.pid) == value.owner &&
        ecs::PlayerRuntime::GetPlayerID(value.owner) == value.pid;
}
LPDESC Descriptor(const Snapshot& value) {
    if (!LiveOwner(value)) return nullptr;
    auto* descriptors = DESC_MANAGER::instance_ptr();
    if (!descriptors) return nullptr;
    auto* desc = ecs::PlayerRuntime::GetDesc(value.owner);
    return desc && descriptors->GetClientSet().contains(desc) && desc->GetEntity() == value.owner ? desc : nullptr;
}
bool LiveSubject(const Snapshot& value) {
    auto* characters = CHARACTER_MANAGER::instance_ptr();
    return characters && ecs::IsCharacter(value.subject) &&
        characters->FindEntity(static_cast<uint32_t>(value.arg1)) == value.subject;
}
std::shared_ptr<quest::RuntimeGeneration> MountedRuntime() {
    auto* quests = quest::CQuestManager::instance_ptr();
    return quests ? quests->CurrentRuntime() : nullptr;
}
bool RuntimeCanAccess(const std::shared_ptr<quest::RuntimeGeneration>& stored,
    const std::shared_ptr<quest::RuntimeGeneration>& mounted) {
    auto* quests = quest::CQuestManager::instance_ptr();
    // The active quest generation may maintain its older retained markers.
    // A resumed old VM must never reinterpret a newer same-name marker.
    return stored == mounted || (quests && mounted == quests->ActiveRuntime());
}
void SendCreate(const Snapshot& value) {
    if (!value.sendToClient) return;
    if (auto* desc = Descriptor(value)) {
        TPacketGCTargetCreate packet{};
        packet.bHeader = HEADER_GC_TARGET_CREATE; packet.lID = value.id;
        packet.bType = static_cast<uint8_t>(value.type); packet.dwVID = static_cast<uint32_t>(value.arg1);
        strlcpy(packet.szName, value.description.c_str(), sizeof(packet.szName));
        desc->Packet(&packet, sizeof(packet));
    }
}
void SendUpdate(const Snapshot& value, int x, int y) {
    if (!value.sendToClient) return;
    if (auto* desc = Descriptor(value)) {
        TPacketGCTargetUpdate packet{};
        packet.bHeader = HEADER_GC_TARGET_UPDATE; packet.lID = value.id; packet.lX = x; packet.lY = y;
        desc->Packet(&packet, sizeof(packet));
    }
}
void SendDelete(const Snapshot& value) {
    if (!value.sendToClient) return;
    if (auto* desc = Descriptor(value)) {
        TPacketGCTargetDelete packet{};
        packet.bHeader = HEADER_GC_TARGET_DELETE; packet.lID = value.id;
        desc->Packet(&packet, sizeof(packet));
    }
}
int64_t Interval(int64_t distance) {
    const int64_t rate = std::max(1, passes_per_sec);
    // Preserve the original half-second..five-second distance cadence without
    // overflow or division by zero for unusual tick configurations.
    return std::clamp(distance / std::max<int64_t>(1, 1500 / rate), std::max<int64_t>(1, rate / 2), rate * 5);
}
int64_t Distance(int x, int y, int tx, int ty) {
    int64_t dx = std::abs(int64_t(x) - tx), dy = std::abs(int64_t(y) - ty);
    if (dx < dy) std::swap(dx, dy);
    return (246 * dx + 102 * dy) / 256;
}
}

CTargetManager::CTargetManager()
    : targetDestroyConnection_(g_registry.on_destroy<State>().connect<&CTargetManager::OnTargetDestroy>(*this)),
      ownerDestroyConnection_(g_registry.on_destroy<ecs::TagCharacter>().connect<&CTargetManager::OnOwnerDestroy>(*this)) {}
CTargetManager::~CTargetManager() {
    shuttingDown_ = true;
    try { Destroy(); }
    catch (const std::exception& error) { LOG_ERROR("Quest target cleanup: {}", error.what()); }
    catch (...) { LOG_ERROR("Quest target cleanup failed"); }
}

bool CTargetManager::Current(const Snapshot& value) const {
    Owner();
    const auto* state = Raw(value.entity);
    if (!state || state->closing || !Same(state->data, value)) return false;
    const auto found = targets_.find({value.owner, value.questIndex, value.name});
    if (found == targets_.end() || found->second != value.entity || !LiveOwner(value)) return false;
    if (value.runtime && value.runtime->closed) return false;
    auto* world = ecs::MapWorld::instance_ptr();
    return world && value.map && world->MapRuntime().Valid(value.map) &&
        !world->MapRuntime().IsDraining(value.map) && world->MapRuntime().Find(value.mapIndex) == value.map;
}
std::optional<Snapshot> CTargetManager::Read(entt::entity target) const {
    Owner();
    const auto* state = Raw(target);
    if (!state) return {};
    const auto value = state->data;
    if (value.entity != target) return {};
    return Current(value) ? std::optional<Snapshot>{value} : std::nullopt;
}
std::optional<Snapshot> CTargetManager::FindTarget(entt::entity owner, uint32_t questIndex, const char* name) const {
    Owner();
    const auto found = targets_.find({owner, questIndex, Text(name)});
    if (found == targets_.end()) return {};
    const auto value = Read(found->second);
    return value && RuntimeCanAccess(value->runtime, MountedRuntime()) ? value : std::nullopt;
}
std::optional<Snapshot> CTargetManager::GetTargetInfo(entt::entity owner, entt::entity subject) const {
    Owner();
    if (!ecs::IsCharacter(owner) || !ecs::IsCharacter(subject)) return {};
    std::optional<Snapshot> result;
    uint64_t firstOrder = std::numeric_limits<uint64_t>::max();
    // Legacy click dispatch selected the first inserted slot, even after that
    // same-name slot was replaced and received a new public packet ID.
    for (auto it = targets_.lower_bound(Key{owner, 0, {}});
         it != targets_.end() && std::get<0>(it->first) == owner; ++it) {
        const auto* state = Raw(it->second);
        if (!state || state->order >= firstOrder) continue;
        const auto order = state->order;
        const auto value = Read(it->second);
        if (value && value->type == TARGET_TYPE_VID && value->subject == subject && LiveSubject(*value)) {
            result = value; firstOrder = order;
        }
    }
    return result;
}

void CTargetManager::Close(entt::entity target) {
    auto* state = Raw(target);
    if (!state || state->closing) return;
    state->closing = true;
    const auto value = state->data;
    const auto activity = state->activity;
    state->activity = {};
    const auto found = targets_.find({value.owner, value.questIndex, value.name});
    const bool indexed = found != targets_.end() && found->second == target;
    const bool notify = indexed && state->announced && !shuttingDown_;
    if (indexed) targets_.erase(found);
    // Detach before leaves. Their callbacks may publish a same-name successor.
    std::exception_ptr failure;
    try { if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().Cancel(activity); }
    catch (...) { failure = std::current_exception(); }
    try { if (notify) SendDelete(value); }
    catch (...) { if (!failure) failure = std::current_exception(); }
    if (failure) std::rethrow_exception(failure);
}
void CTargetManager::DestroyTarget(entt::entity target) {
    Mutable();
    if (!Raw(target) || Raw(target)->closing) return;
    std::exception_ptr failure;
    try { Close(target); } catch (...) { failure = std::current_exception(); }
    if (g_registry.valid(target) && g_registry.all_of<State>(target)) g_registry.destroy(target);
    if (failure) std::rethrow_exception(failure);
}
void CTargetManager::OnTargetDestroy(entt::registry&, entt::entity target) {
    try { Close(target); }
    catch (const std::exception& error) { LOG_ERROR("Quest target removal: {}", error.what()); }
    catch (...) { LOG_ERROR("Quest target removal failed"); }
}
void CTargetManager::OnOwnerDestroy(entt::registry&, entt::entity owner) {
    try { Logout(owner); }
    catch (const std::exception& error) { LOG_ERROR("Quest target owner removal: {}", error.what()); }
    catch (...) { LOG_ERROR("Quest target owner removal failed"); }
}
void CTargetManager::Destroy() {
    Mutable();
    std::vector<entt::entity> remove;
    for (const auto& [key, target] : targets_) remove.push_back(target);
    std::exception_ptr failure;
    for (const auto target : remove) {
        try { DestroyTarget(target); } catch (...) { if (!failure) failure = std::current_exception(); }
    }
    if (failure) std::rethrow_exception(failure);
}
void CTargetManager::Logout(entt::entity owner) {
    Mutable();
    auto first = targets_.lower_bound(Key{owner, 0, {}});
    if (first == targets_.end() || std::get<0>(first->first) != owner || !retiringOwners_.insert(owner).second) return;
    struct Retiring {
        std::set<entt::entity>& owners;
        entt::entity owner;
        ~Retiring() { owners.erase(owner); }
    } retiring{retiringOwners_, owner};
    std::vector<entt::entity> remove;
    for (auto it = first; it != targets_.end() && std::get<0>(it->first) == owner; ++it) remove.push_back(it->second);
    std::exception_ptr failure;
    for (const auto target : remove) {
        try { DestroyTarget(target); } catch (...) { if (!failure) failure = std::current_exception(); }
    }
    if (failure) std::rethrow_exception(failure);
}
void CTargetManager::DeleteTarget(entt::entity owner, uint32_t questIndex, const char* name) {
    Mutable();
    const auto runtime = MountedRuntime();
    const auto normalized = Text(name);
    std::vector<entt::entity> remove;
    for (auto it = targets_.lower_bound(Key{owner, questIndex, {}});
         it != targets_.end() && std::get<0>(it->first) == owner && std::get<1>(it->first) == questIndex; ++it) {
        const auto* state = Raw(it->second);
        if ((!name || std::get<2>(it->first) == normalized) && state && RuntimeCanAccess(state->data.runtime, runtime)) remove.push_back(it->second);
    }
    for (const auto target : remove) DestroyTarget(target);
}

entt::entity CTargetManager::CreateTarget(entt::entity owner, uint32_t questIndex, const char* name,
    int type, int arg1, int arg2, int mapIndex, const char* description, int sendFlag) {
    Mutable();
    auto* world = ecs::MapWorld::instance_ptr();
    auto* characters = CHARACTER_MANAGER::instance_ptr();
    auto* quests = quest::CQuestManager::instance_ptr();
    if (shuttingDown_ || retiringOwners_.contains(owner) || !world || !characters || !ecs::IsCharacter(owner) || !name || !*name ||
        (type != TARGET_TYPE_POS && type != TARGET_TYPE_VID) || ecs::PlayerRuntime::GetMapIndex(owner) != mapIndex) return entt::null;
    Snapshot initial;
    initial.owner = owner; initial.pid = ecs::PlayerRuntime::GetPlayerID(owner);
    initial.questIndex = questIndex; initial.name = Text(name); initial.description = Text(description);
    initial.type = type; initial.arg1 = arg1; initial.arg2 = arg2; initial.mapIndex = mapIndex;
    initial.sendToClient = sendFlag != 0; initial.runtime = quests ? quests->CurrentRuntime() : nullptr;
    initial.map = world->MapRuntime().Find(mapIndex);
    if (!LiveOwner(initial) || !initial.map || world->MapRuntime().IsDraining(initial.map) ||
        (initial.runtime && initial.runtime->closed) || nextID_ >= std::numeric_limits<int>::max()) return entt::null;
    if (type == TARGET_TYPE_VID) initial.subject = characters->FindEntity(static_cast<uint32_t>(arg1));
    const Key key{owner, questIndex, initial.name};
    uint64_t order{};
    if (const auto found = targets_.find(key); found != targets_.end()) {
        const auto* existing = Raw(found->second);
        if (existing) order = existing->order;
        if (existing && existing->data.runtime != initial.runtime && (!quests || quests->ActiveRuntime() != initial.runtime)) return entt::null;
        DestroyTarget(found->second);
    }
    // A delete packet callback may replace the slot, retire a PC/map or switch
    // the mounted quest runtime. The outer create never overwrites that winner.
    if (targets_.contains(key) || !LiveOwner(initial) || !world->MapRuntime().Valid(initial.map) ||
        world->MapRuntime().IsDraining(initial.map) || world->MapRuntime().Find(mapIndex) != initial.map ||
        ecs::PlayerRuntime::GetMapIndex(owner) != mapIndex || MountedRuntime() != initial.runtime) return entt::null;
    if (!order) order = ++nextOrder_;
    const auto target = g_registry.create(); initial.entity = target; initial.id = static_cast<int>(++nextID_);
    ecs::activity::Handle activity;
    const auto discard = [&] {
        if (g_registry.valid(target)) {
            if (const auto* state = Raw(target); state && !state->closing) DestroyTarget(target);
            else g_registry.destroy(target);
        }
    };
    try {
        const State state{initial, {}, false, false, order};
        g_registry.storage<State>().push(target, &state);
        const auto* current = Raw(target);
        if (!current || current->closing || current->announced || current->activity || current->order != order ||
            current->data.oldX != initial.oldX || current->data.oldY != initial.oldY ||
            !Same(current->data, initial) || targets_.contains(key) ||
            !LiveOwner(initial) || !world->MapRuntime().Valid(initial.map) || world->MapRuntime().IsDraining(initial.map) ||
            world->MapRuntime().Find(mapIndex) != initial.map || MountedRuntime() != initial.runtime) {
            discard(); return entt::null;
        }
        targets_.emplace(key, target);
        ecs::activity::Payload task; task.map = initial.map; task.owner = target;
        activity = world->Activities().Schedule(task, ecs::MapActivityDeadline(std::max(1, passes_per_sec)), Tick, Finish);
        current = Raw(target);
        if (!current || !Current(initial)) { world->Activities().Cancel(activity); discard(); return entt::null; }
        Raw(target)->activity = activity;
        Raw(target)->announced = initial.sendToClient;
        SendCreate(initial);
        if (!Current(initial)) { discard(); return entt::null; }
        return target;
    } catch (...) {
        world->Activities().Cancel(activity);
        discard(); throw;
    }
}

void CTargetManager::Finish(ecs::activity::Handle activity, const ecs::activity::Payload& task) {
    auto* manager = instance_ptr();
    const auto* state = Raw(task.owner);
    if (!manager || !state || state->activity != activity) return;
    manager->DestroyTarget(task.owner);
}
int64_t CTargetManager::Tick(ecs::activity::Handle activity, const ecs::activity::Payload& task) {
    auto* manager = instance_ptr();
    auto* quests = quest::CQuestManager::instance_ptr();
    const auto* live = Raw(task.owner);
    if (!manager || !quests || !live || live->activity != activity) return 0;
    const auto value = live->data;
    if (!manager->Current(value)) return 0;
    if (ecs::PlayerRuntime::GetMapIndex(value.owner) != value.mapIndex) return Interval(5000);
    int x = 0, y = 0;
    int64_t distance = 5000;
    bool subjectAlive = false;
    if (value.type == TARGET_TYPE_POS) {
        x = value.arg1; y = value.arg2;
        distance = Distance(ecs::PlayerRuntime::GetX(value.owner), ecs::PlayerRuntime::GetY(value.owner), x, y);
    } else {
        subjectAlive = LiveSubject(value);
        if (subjectAlive && ecs::PlayerRuntime::GetMapIndex(value.subject) == value.mapIndex) {
            x = ecs::PlayerRuntime::GetX(value.subject); y = ecs::PlayerRuntime::GetY(value.subject);
            distance = Distance(ecs::PlayerRuntime::GetX(value.owner), ecs::PlayerRuntime::GetY(value.owner), x, y);
        }
    }
    bool handled = true;
    if (distance <= 500) {
        quest::RuntimeScope runtime(*quests, value.runtime, true);
        handled = quests->Target(value.pid, value.questIndex, value.name.c_str(), "arrive");
    }
    if (!manager->Current(value)) return 0;
    if (ecs::PlayerRuntime::GetMapIndex(value.owner) != value.mapIndex) return Interval(5000);
    if (value.type == TARGET_TYPE_VID && !LiveSubject(value)) {
        {
            quest::RuntimeScope runtime(*quests, value.runtime, true);
            quests->Target(value.pid, value.questIndex, value.name.c_str(), "die");
        }
        if (manager->Current(value)) manager->DestroyTarget(value.entity);
        return 0;
    }
    if (x != value.oldX || y != value.oldY) {
        SendUpdate(value, x, y);
        if (!manager->Current(value)) return 0;
        auto* current = Raw(value.entity);
        if (!current || current->activity != activity) return 0;
        current->data.oldX = x; current->data.oldY = y;
    }
    return handled ? Interval(distance) : std::max(1, passes_per_sec);
}
