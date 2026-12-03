#include "stdafx.h"
#include "DungeonArrival.hpp"
#include "desc.h"
#include "../ecs/Registry.hpp"
#include "../ecs/components/dungeon_admission.hpp"
#include "../ecs/components/quest_components.hpp"
#include "../ecs/map/MapIndex.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/services/SpatialService.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/SessionSystem.hpp"
#include "../item/ItemStore.hpp"
#include "../item/TypedDungeonEntry.hpp"
#include "../mission_pass/MissionPassEvents.hpp"
#include "../world/start_position.h"

namespace dungeon_arrival {
namespace {
namespace P = ecs::PlayerRuntime;
namespace M = ecs::MovementSystem;
struct PrivateLogin {
    int savedMap;
    ecs::ExitPosition exit;
    ecs::map::MapHandle instance;
    std::optional<auriga::item::DungeonEntryDestination> verified;
    bool loaded = false;
    bool refused = false;
    std::function<void()> resume;
};
struct PublicReturn {
    int map;
    std::function<void()> entered;
};

bool Ready(entt::entity player, const PrivateLogin& login) {
    if (!login.loaded) return false;
    if (login.refused || !login.verified) return true;
    const auto* quest = g_registry.try_get<ecs::QuestPCState>(player);
    return quest && quest->pc && quest->pc->IsLoaded();
}

void ResumeIfReady(entt::entity player) {
    auto* login = g_registry.try_get<PrivateLogin>(player);
    if (login && login->resume && Ready(player, *login)) {
        auto resume = std::move(login->resume);
        resume();
    }
}

void ReturnToPublicMap(entt::entity player, ecs::ExitPosition exit, std::function<void()> entered) {
    auto* desc = P::GetDesc(player);
    if (!desc || desc->IsPhase(PHASE_CLOSE)) return;
    const auto empire = P::GetEmpire(player);
    if (exit.mapIndex <= 0 || ecs::map::IsPrivateIndex(exit.mapIndex) ||
        ecs::MapWorld::instance().MapRuntime().Metadata().IndexAt(exit.x, exit.y) != exit.mapIndex)
        exit = {static_cast<int>(EMPIRE_START_X(empire)), static_cast<int>(EMPIRE_START_Y(empire)), static_cast<int>(EMPIRE_START_MAP(empire))};
    // The rejected actor can remain connected after receiving the redirect.
    // Its private-map login quests must wait until the public warp is acknowledged.
    g_registry.emplace_or_replace<PublicReturn>(player, exit.mapIndex, std::move(entered));
    // Persist the safe destination even if the transfer socket closes immediately.
    M::SetWarpLocationRaw(player, exit.mapIndex, exit.x, exit.y);
    ecs::SessionSystem::Save(player);
    if (desc->IsPhase(PHASE_LOADING)) desc->SetPhase(PHASE_GAME);
    if (!M::WarpSet(player, exit.x, exit.y, exit.mapIndex))
        desc->SetPhase(PHASE_CLOSE);
}
}

bool ReturningToPublicMap(entt::entity player) {
    return g_registry.valid(player) && g_registry.all_of<PublicReturn>(player);
}

void PrepareLogin(entt::entity player, int savedMap, ecs::ExitPosition exit) {
    if (ecs::map::IsPrivateIndex(savedMap))
        g_registry.emplace<PrivateLogin>(player, savedMap, exit,
            ecs::MapWorld::instance().MapRuntime().Find(savedMap));
}

void InventoryLoaded(entt::entity player, const auriga::item::runtime::LoginLoad& result) {
    auto* login = g_registry.try_get<PrivateLogin>(player);
    if (!login) return;
    login->loaded = true;
    login->refused = result.releasedDungeonMap == login->savedMap;
    if (result.dungeonTicketValid) login->verified = result.dungeonDestination;
    if (result.dungeonDestination && !result.dungeonTicketValid) {
        login->refused = true;
        AbandonTypedDungeonArrival(P::GetPlayerID(player), *result.dungeonDestination);
    }
    ResumeIfReady(player);
}

void QuestLoaded(entt::entity player) {
    ResumeIfReady(player);
}

bool WaitForLoginState(entt::entity player, std::function<void()> resume) {
    auto* login = g_registry.try_get<PrivateLogin>(player);
    if (!login || Ready(player, *login)) return false;
    login->resume = std::move(resume);
    return true;
}

void Place(entt::entity player, int targetMap, std::function<bool()> place, std::function<void()> entered) {
    auto* desc = P::GetDesc(player);
    if (!desc || desc->IsPhase(PHASE_CLOSE)) return;
    if (auto* returning = g_registry.try_get<PublicReturn>(player)) {
        if (targetMap != returning->map || !place() || P::GetDesc(player) != desc ||
            desc->IsPhase(PHASE_CLOSE) || P::GetMapIndex(player) != targetMap) {
            if (P::GetDesc(player) == desc) desc->SetPhase(PHASE_CLOSE);
            return;
        }
        // A same-socket acknowledgement must also finish the deferred login.
        auto finish = std::move(g_registry.get<PublicReturn>(player).entered);
        g_registry.remove<PublicReturn>(player);
        finish();
        return;
    }
    auto exit = M::GetExitLocation(player);
    const auto pid = P::GetPlayerID(player);
    auto& runtime = ecs::MapWorld::instance().MapRuntime();
    const auto destination = PendingDungeonArrival(pid, targetMap);
    bool refused = false;
    if (const auto* login = g_registry.try_get<PrivateLogin>(player)) {
        exit = login->exit;
        refused = login->refused || (login->instance && targetMap == login->savedMap && !runtime.Valid(login->instance)) ||
            (login->verified && login->verified != destination);
        g_registry.remove<PrivateLogin>(player);
    }
    const bool validHandoff = ValidateTypedDungeonHandoff(player, targetMap, destination);
    if (!validHandoff || refused || !TypedDungeonMapAdmits(pid, targetMap)) {
        ReturnToPublicMap(player, exit, std::move(entered));
        return;
    }
    if (!destination) {
        if (place()) entered();
        else if (P::GetDesc(player) == desc && desc->IsPhase(PHASE_LOADING)) desc->SetPhase(PHASE_CLOSE);
        return;
    }
    const auto target = runtime.Find(targetMap);
    desc->PauseDungeonInput();
    g_registry.emplace_or_replace<ecs::PendingDungeonAdmission>(player);
    const bool placed = place() && P::GetDesc(player) == desc && !desc->IsPhase(PHASE_CLOSE) &&
        P::GetMapIndex(player) == targetMap && target && runtime.Valid(target) &&
        runtime.ReadSector(ecs::SpatialService::Owner(g_registry, player)).map == target;
    ResolveTypedDungeonArrival(player, *destination, placed,
        [player, desc, target, targetMap, exit, placed, entered = std::move(entered)](bool paid) mutable {
            if (P::GetDesc(player) != desc || desc->IsPhase(PHASE_CLOSE)) return;
            g_registry.remove<ecs::PendingDungeonAdmission>(player);
            if (paid && placed && ecs::MapWorld::instance().MapRuntime().Valid(target) && P::GetMapIndex(player) == targetMap) {
                AurigaMissionPass::Events::Enter(player, target, targetMap);
                DungeonUi::Events::Arrive(player, target);
                if (P::GetDesc(player) == desc && !desc->IsPhase(PHASE_CLOSE) &&
                    ecs::MapWorld::instance().MapRuntime().Valid(target) && P::GetMapIndex(player) == targetMap)
                    entered();
            } else {
                ReturnToPublicMap(player, exit, std::move(entered));
            }
            if (P::GetDesc(player) == desc) desc->ResumeDungeonInput();
        });
}
}
