#pragma once

#include <common/singleton.h>
#include <entt/entt.hpp>
#include "../ecs/map/MapActivityHandle.hpp"
#include "../ecs/map/MapHandles.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>

namespace quest { struct RuntimeGeneration; }
namespace ecs::activity { struct Payload; }

enum ETargetTypes
{
    TARGET_TYPE_POS = (1 << 0),
    TARGET_TYPE_VID = (1 << 1),
};

namespace ecs::quest_target {
// Values may cross quest/packet callbacks; component addresses may not.
struct Snapshot {
    entt::entity entity{entt::null}, owner{entt::null}, subject{entt::null};
    map::MapHandle map;
    std::shared_ptr<quest::RuntimeGeneration> runtime;
    uint32_t pid{}, questIndex{};
    int id{}, type{}, arg1{}, arg2{}, mapIndex{}, oldX{}, oldY{};
    std::string name, description;
    bool sendToClient{};
};
struct State {
    static constexpr bool in_place_delete = true;
    Snapshot data;
    activity::Handle activity;
    bool closing{}, announced{};
    uint64_t order{};
};
}

class CTargetManager : public singleton<CTargetManager>
{
public:
    CTargetManager();
    ~CTargetManager();
    entt::entity CreateTarget(entt::entity owner, uint32_t questIndex, const char* name,
        int type, int arg1, int arg2, int mapIndex, const char* description = nullptr, int sendFlag = 1);
    void DeleteTarget(entt::entity owner, uint32_t questIndex, const char* name);
    void Logout(entt::entity owner);
    void DestroyTarget(entt::entity target);
    void Destroy();
    std::optional<ecs::quest_target::Snapshot> FindTarget(entt::entity owner, uint32_t questIndex, const char* name) const;
    std::optional<ecs::quest_target::Snapshot> GetTargetInfo(entt::entity owner, entt::entity subject) const;
    std::optional<ecs::quest_target::Snapshot> Read(entt::entity target) const;
    bool Current(const ecs::quest_target::Snapshot& snapshot) const;

private:
    using Key = std::tuple<entt::entity, uint32_t, std::string>;
    std::map<Key, entt::entity> targets_; // non-owning directory; values live in ECS
    uint64_t nextID_{}, nextOrder_{};
    std::set<entt::entity> retiringOwners_;
    bool shuttingDown_{};
    entt::scoped_connection targetDestroyConnection_, ownerDestroyConnection_;
    void OnTargetDestroy(entt::registry& actors, entt::entity target);
    void OnOwnerDestroy(entt::registry& actors, entt::entity owner);
    void Close(entt::entity target);
    static int64_t Tick(ecs::activity::Handle activity, const ecs::activity::Payload& task);
    static void Finish(ecs::activity::Handle activity, const ecs::activity::Payload& task);
};
