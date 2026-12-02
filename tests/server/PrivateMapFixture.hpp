#pragma once
#include "../../SRC/Server/GameServer/ecs/services/MapInstanceService.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include <vector>
#include <stdexcept>

// Real ECS clone policy and lifecycle. Character disposal is controlled by
// the enclosing fixture.
struct PrivateMapFixture {
    ecs::map::Runtime& runtime;
    ecs::map::Membership& membership;
    std::vector<ecs::map::MapHandle> maps;
    explicit PrivateMapFixture(ecs::map::Runtime& world, ecs::map::Membership& actors) : runtime(world), membership(actors) {
        ecs::map::MembershipHooks hooks{};
        hooks.disposeCharacter = [](void*, entt::registry&, entt::entity) {};
        membership.Configure(hooks);
    }
    ~PrivateMapFixture() { Clear(); }
    void AddTemplate(int32_t index) {
        auto source = ecs::map::Bootstrap(runtime).Create(index, index, {0, 0, 6400, 6400, 50});
        if (!source) throw std::runtime_error("private fixture source publication failed");
        maps.push_back(source.map);
    }
    void Next(int32_t index) {
        const auto source = runtime.Find(index / 10000);
        if (!source) throw std::runtime_error("private fixture cursor has no source");
        if (index % 10000) runtime.CommitPrivate(source, index - 1, 10000);
        else runtime.RecyclePrivate(source, index);
    }
    void Track(ecs::map::PublishedMap instance) { maps.push_back(instance.map); }
    void Clear() {
        for (auto it = maps.rbegin(); it != maps.rend(); ++it) if (runtime.Valid(*it)) {
            ecs::map::lifecycle::Drain(runtime, membership, *it);
            ecs::map::Bootstrap(runtime).Retire(*it);
        }
        maps.clear();
    }
};
