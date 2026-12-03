#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/MapWarpService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapActivityService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MovementSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "PrivateMapFixture.hpp"
#include <Core/Logging.hpp>
#include <functional>
#include <future>
#include <iostream>
#include <stdexcept>
#include <vector>

entt::registry g_registry;
int passes_per_sec = 25;
LPHEART thecore_heart = nullptr;
int64_t thecore_pulse() { return 0; }
uint32_t g_start_position[4][2]{{0,0},{1000,2000},{3000,4000},{5000,6000}};

namespace {
int checks{};
void Check(bool good, const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
struct Warp { entt::entity actor; int32_t x, y, map; };
std::vector<Warp> warps;
std::function<void(entt::entity)> onWarp;
struct Fixture {
    ecs::MapWorld world;
    PrivateMapFixture maps{world.MapRuntime(), world.MembershipOps()};
    Fixture() { Check(g_registry.storage<entt::entity>().free_list() == 0, "warp fixture retained actors"); maps.AddTemplate(41); warps.clear(); onWarp = {}; }
    ~Fixture() { onWarp = {}; world.Activities().Clear(); g_registry.clear(); maps.Clear(); }
    ecs::map::PublishedMap Create() {
        const auto result = ecs::map::Bootstrap(world.MapRuntime()).Clone(world.MapRuntime().Find(41));
        Check(bool(result), "warp fixture private clone failed"); maps.Track(result); return result;
    }
    void Retire(ecs::map::MapHandle source) {
        Check(ecs::map::lifecycle::Drain(world.MapRuntime(), world.MembershipOps(), source), "warp fixture map drain failed");
        Check(ecs::map::Bootstrap(world.MapRuntime()).Retire(source, true), "warp fixture map retirement failed");
    }
    entt::entity Actor(int32_t index, uint8_t empire = 1, bool pc = true, bool character = true) {
        const auto actor = g_registry.create();
        g_registry.emplace<ecs::Position>(actor, 100,100,0); g_registry.emplace<ecs::MapIndex>(actor,index);
        g_registry.emplace<ecs::EmpireComponent>(actor,empire);
        g_registry.emplace<ecs::SpatialKindTag>(actor,ecs::SpatialKind::Character);
        g_registry.emplace<ecs::CharacterType>(actor,uint8_t(pc ? CHAR_TYPE_PC : CHAR_TYPE_NPC));
        if (character) g_registry.emplace<ecs::TagCharacter>(actor);
        if (pc) g_registry.emplace<ecs::TagPC>(actor);
        Check(world.MembershipOps().Insert(world.MapRuntime().Locate(index,100,100),actor), "warp fixture actor insertion failed");
        return actor;
    }
};
void NormalSelectionAndDelay() {
    Fixture fixture; const auto source = fixture.Create(), other = fixture.Create();
    fixture.Actor(source.index,1); fixture.Actor(source.index,2); fixture.Actor(source.index,3);
    fixture.Actor(source.index,0); fixture.Actor(source.index,4); fixture.Actor(source.index,1,false);
    fixture.Actor(source.index,1,true,false); fixture.Actor(other.index,1);
    const auto due = ecs::MapActivityDeadline(25);
    const auto task = ecs::QueueVillageWarp(source.map,25);
    Check(task && fixture.world.Activities().Valid(task), "village warp was not scheduled");
    ecs::UpdateMapActivities(due-1); Check(warps.empty(), "village warp fired before delay");
    ecs::UpdateMapActivities(due);
    Check(warps.size() == 3 && !fixture.world.Activities().Valid(task), "village warp selected wrong recipients or repeated");
    for (const auto& warp : warps) {
        const auto empire = g_registry.get<ecs::EmpireComponent>(warp.actor).value;
        Check(warp.x == int32_t(g_start_position[empire][0]) && warp.y == int32_t(g_start_position[empire][1]) && warp.map == 0,
            "village warp destination differs by empire");
    }
    ecs::UpdateMapActivities(due+100); Check(warps.size() == 3, "village warp did not stop after one dispatch");
}
void StaleMapAndDrainingRejection() {
    Fixture fixture; const auto source = fixture.Create(); fixture.Actor(source.index);
    const auto task = ecs::QueueVillageWarp(source.map,25); const auto due = ecs::MapActivityDeadline(25);
    fixture.Retire(source.map);
    const auto replacement = fixture.Create(); const auto actor = fixture.Actor(replacement.index);
    Check(replacement.index == source.index && replacement.map != source.map, "warp fixture did not recycle map index by generation");
    ecs::UpdateMapActivities(due);
    Check(warps.empty() && g_registry.valid(actor) && !fixture.world.Activities().Valid(task), "stale map activity warped replacement instance");
    Check(!ecs::QueueVillageWarp(source.map,1), "retired map admitted village warp");
    fixture.world.MapRuntime().BeginDrain(replacement.map);
    Check(!ecs::QueueVillageWarp(replacement.map,1), "draining map admitted village warp");
}
void CancelDuringRecipientCallback() {
    Fixture fixture; const auto source = fixture.Create();
    for (int i=0;i<3;++i) fixture.Actor(source.index);
    const auto task = ecs::QueueVillageWarp(source.map,1);
    onWarp = [&](entt::entity) { fixture.world.Activities().Cancel(task); };
    ecs::UpdateMapActivities(ecs::MapActivityDeadline(1));
    Check(warps.size() == 1 && !fixture.world.Activities().Valid(task), "canceled activity continued warping recipients");
}
void BeginDrainDuringRecipientCallback() {
    Fixture fixture; const auto source = fixture.Create();
    for (int i=0;i<3;++i) fixture.Actor(source.index);
    const auto task = ecs::QueueVillageWarp(source.map,1);
    onWarp = [&](entt::entity) { fixture.world.MapRuntime().BeginDrain(source.map); };
    ecs::UpdateMapActivities(ecs::MapActivityDeadline(1));
    Check(warps.size() == 1 && fixture.world.MapRuntime().IsDraining(source.map) && !fixture.world.Activities().Valid(task),
        "callback closing source map did not stop remaining warps");
}
void RetireAndReplaceDuringWarp() {
    Fixture fixture; const auto source = fixture.Create();
    for (int i=0;i<3;++i) fixture.Actor(source.index);
    entt::entity newActor = entt::null; ecs::map::PublishedMap replacement;
    ecs::activity::Handle successor;
    const auto oldTask = ecs::QueueVillageWarp(source.map,1);
    const auto due = ecs::MapActivityDeadline(1);
    onWarp = [&](entt::entity) {
        if (replacement) return;
        fixture.Retire(source.map); replacement = fixture.Create(); newActor = fixture.Actor(replacement.index,2);
        successor = ecs::QueueVillageWarp(replacement.map,1);
    };
    ecs::UpdateMapActivities(due);
    Check(warps.size() == 1 && replacement.index == source.index && replacement.map != source.map &&
        !fixture.world.Activities().Valid(oldTask) && fixture.world.Activities().Valid(successor),
        "recipient callback retirement/replacement reused old snapshot or lost successor");
    ecs::UpdateMapActivities(due+1);
    Check(warps.size() == 2 && warps.back().actor == newActor && !fixture.world.Activities().Valid(successor),
        "successor instance did not receive its own later village warp");
}
void ReadAndWorkerGuards() {
    Fixture fixture; const auto source = fixture.Create();
    {
        ecs::map::queries::ReadScope scope; bool rejected{};
        try { ecs::QueueVillageWarp(source.map,1); } catch (const std::logic_error&) { rejected = true; }
        Check(rejected && fixture.world.Activities().Size() == 0, "read-only map traversal queued warp activity");
    }
    auto worker = std::async(std::launch::async,[&] {
        try { ecs::QueueVillageWarp(source.map,1); } catch (const std::logic_error&) { return true; }
        return false;
    });
    Check(worker.get(), "worker queued live village warp activity");
}
}

namespace ecs {
MapWorld::MapWorld() = default;
MapWorld::~MapWorld() = default;
}
namespace ecs::PlayerRuntime {
bool IsPC(entt::entity actor) { return g_registry.valid(actor) && g_registry.all_of<ecs::TagPC>(actor); }
uint8_t GetEmpire(entt::entity actor) { return g_registry.get<ecs::EmpireComponent>(actor).value; }
}
namespace ecs::MovementSystem {
bool WarpSet(entt::entity actor, int32_t x, int32_t y, int32_t map) {
    warps.push_back({actor,x,y,map});
    if (onWarp) { auto callback = onWarp; callback(actor); }
    return true;
}
}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger() {
    static auto logger = std::make_shared<spdlog::logger>("map-warp-error-test"); return logger;
}
std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("map-warp-test"); return logger;
}
int main() {
    try {
        NormalSelectionAndDelay(); StaleMapAndDrainingRejection(); CancelDuringRecipientCallback();
        BeginDrainDuringRecipientCallback(); RetireAndReplaceDuringWarp(); ReadAndWorkerGuards();
        std::cout << "MAP_WARP_LIFECYCLE_PASSED checks=" << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << "MAP_WARP_LIFECYCLE_FAILED " << error.what() << '\n'; return 1; }
}
