#pragma once
#include "../../SRC/Server/GameServer/ecs/services/MapInstanceService.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include <vector>
#include <stdexcept>

// Real ECS allocation leases, clone policy and lifecycle; native objects are
// inert test tokens. Character disposal is controlled by the enclosing fixture.
struct PrivateMapFixture {
    struct Token {};
    ecs::map::Runtime& runtime;
    ecs::map::Membership& membership;
    std::vector<ecs::map::MapHandle> maps;
    explicit PrivateMapFixture(ecs::map::Runtime& world, ecs::map::Membership& actors) : runtime(world), membership(actors) {
        ecs::map::MembershipHooks hooks{};
        hooks.disposeCharacter = [](void*, entt::registry&, entt::entity) {};
        membership.Configure(hooks);
    }
    ~PrivateMapFixture() { Clear(); }
    ecs::map::MapAdapters Adapters() {
        return {nullptr, [](void*) { return reinterpret_cast<SECTREE_MAP*>(new Token); },
            [](void*) { return reinterpret_cast<SECTREE*>(new Token); },
            [](void*, SECTREE_MAP* p) noexcept { delete reinterpret_cast<Token*>(p); },
            [](void*, SECTREE* p) noexcept { delete reinterpret_cast<Token*>(p); },
            [](SECTREE_MAP*, ecs::map::Runtime&, ecs::map::MapHandle, const ecs::map::Geometry*) noexcept {},
            [](SECTREE*, uint32_t, ecs::map::SectorHandle, ecs::map::SectorAccess) noexcept {}};
    }
    void AddTemplate(int32_t index) {
        auto source = ecs::map::Bootstrap(runtime, Adapters()).Create(index, index, {0, 0, 6400, 6400, 50});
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
            ecs::map::Bootstrap(runtime, Adapters()).Retire(*it);
        }
        maps.clear();
    }
};
