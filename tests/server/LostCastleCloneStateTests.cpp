#include "../../SRC/Server/GameServer/dungeon/LostCastleCloneState.hpp"
#include <iostream>
#include <stdexcept>

namespace {
int checks{};
void Check(bool value, const char* message) {
    ++checks; if (!value) throw std::runtime_error(message);
}
void OwnershipAndGenerations() {
    entt::registry actors;
    ecs::map::Runtime maps, foreign;
    const auto map = maps.Publish(401, 401, {}, {});
    const auto otherMap = foreign.Publish(401, 401, {}, {});
    const auto dungeon = actors.create(), clone = actors.create();
    actors.emplace<ecs::MapIndex>(clone, 401);
    auto& state = actors.emplace<ecs::LostCastleCloneState>(clone);
    state.map = map; state.mapIndex = 401; state.dungeon = dungeon; state.allowedPid = 7;
    state.skills = {1, 2, 3}; state.offsetX = -40; state.offsetY = 40;
    bool dungeonCurrent = true;
    auto Current = [&] { return LostCastleClones::Current(actors, clone, maps,
        [&](entt::entity owner, ecs::map::MapHandle captured) {
            return dungeonCurrent && owner == dungeon && captured == map;
        }); };
    Check(Current() == &state && Current()->skills.size() == 3 && Current()->allowedPid == 7,
        "clone did not retain actor-owned AI state");
    state.map = otherMap; Check(!Current(), "clone accepted a foreign map runtime"); state.map = map;
    actors.get<ecs::MapIndex>(clone).value = 402;
    Check(!Current(), "clone continued after actor changed map"); actors.get<ecs::MapIndex>(clone).value = 401;
    dungeonCurrent = false; Check(!Current(), "clone continued after dungeon-map relation changed"); dungeonCurrent = true;
    actors.destroy(dungeon); const auto replacementDungeon = actors.create();
    Check(replacementDungeon != dungeon && !Current(), "recycled dungeon entity revived a clone");
    state.dungeon = entt::null; Check(Current(), "ordinary-map GM clone incorrectly required a dungeon");
    Check(maps.BeginDrain(map) && !Current(), "clone remained active while its map drained");
    Check(maps.Retire(map), "clone map retirement failed");
    const auto replacement = maps.Publish(401, 401, {}, {});
    Check(replacement && replacement != map && !Current(), "same-index map replacement revived old clone AI");
    state.map = replacement; Check(Current(), "replacement map could not own a newly bound GM clone");
    actors.destroy(clone); const auto replacementActor = actors.create();
    Check(replacementActor != clone && !Current() && !actors.all_of<ecs::LostCastleCloneState>(replacementActor),
        "actor generation reuse recovered clone state");
}
void PendingCombat() {
    entt::registry actors;
    const auto target = actors.create();
    ecs::LostCastleCloneState state;
    state.Retarget(target);
    state.pending = ecs::LostCastlePendingHit{target, 0, 13, 100, false};
    state.Retarget(target);
    Check(state.pending && !state.TakePending(target, 650, 99) && state.pending,
        "same target reset pending hit or executed before its deadline");
    Check(state.TakePending(target, 650, 100).has_value() && !state.pending && !state.TakePending(target, 650, 101),
        "normal pending hit did not commit exactly once at its deadline");
    state.pending = ecs::LostCastlePendingHit{target, 0, 13, 100, false};
    Check(!state.TakePending(target, 651, 100) && !state.pending, "out-of-range melee hit remained armed");
    state.pending = ecs::LostCastlePendingHit{target, 5, 5, 100, true};
    Check(state.TakePending(target, 900, 100).has_value(), "skill hit lost its existing range");
    state.pending = ecs::LostCastlePendingHit{target, 5, 5, 100, true};
    Check(!state.TakePending(target, 901, 100) && !state.pending, "out-of-range skill hit remained armed");
    state.pending = ecs::LostCastlePendingHit{target, 0, 13, 100, false};
    actors.destroy(target); const auto newTarget = actors.create();
    Check(newTarget != target, "fixture did not advance target generation");
    state.Retarget(newTarget);
    Check(!state.pending && state.target == newTarget, "owner rejoin kept a hit for an old entity generation");
    state.pending = ecs::LostCastlePendingHit{target, 0, 13, 100, false};
    Check(!state.TakePending(newTarget, 1, 100) && !state.pending, "old target generation received a delayed hit");
    state.pending = ecs::LostCastlePendingHit{newTarget, 0, 13, 5, false};
    Check(!state.TakePending(newTarget, 1, UINT32_MAX-2) && state.pending,
        "DWORD timer wrap executed a hit early");
    Check(state.TakePending(newTarget, 1, 5).has_value(), "DWORD timer wrap lost a due hit");
    state.pending = ecs::LostCastlePendingHit{newTarget, 0, 13, 20, false}; state.Retarget(entt::null);
    Check(!state.pending && state.target == entt::null, "leaving owner kept delayed damage armed");
}
}
int main() {
    try { OwnershipAndGenerations(); PendingCombat(); std::cout << "LOST_CASTLE_CLONE_STATE_PASSED checks=" << checks << '\n'; }
    catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
