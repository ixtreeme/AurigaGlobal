#pragma once
#include <common/tables.h>
#ifdef ENABLE_EVENT_MANAGER
#include <entt/entt.hpp>
#include "../map/MapHandles.hpp"
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace ecs::wave {
struct Snapshot {
    entt::entity entity{entt::null};
    map::MapHandle map;
    TEventManagerData event{};
    bool hadWave{};
    int64_t nextRetryTime{};
    uint64_t nextPollPulse{}, revision{};
    std::vector<entt::entity> members;
    uint32_t mobVnum{};
    int32_t mapIndex{1};
    std::string name;
};
struct State {
    static constexpr bool in_place_delete = true;
    Snapshot data;
    std::set<entt::entity> members;
    uint64_t runtime{};
    bool closing{};
};
struct Member {
    entt::entity controller{entt::null};
    map::MapHandle map;
};
class Runtime {
public:
    Runtime();
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    void Update(int pulse);
    entt::entity Find(uint8_t eventIndex) const;
    std::optional<Snapshot> Read(entt::entity controller) const;
    bool Current(const Snapshot& snapshot) const;
    void Destroy(entt::entity controller);
    void Clear();
    void NotifyDeath(entt::entity actor);
private:
    std::map<uint8_t, entt::entity> controllers_; // non-owning ECS index
    entt::scoped_connection stateDestroy_;
    std::thread::id owner_;
    uint64_t identity_{}, epoch_{}, pulse_{};
    bool updating_{}, clearing_{}, shuttingDown_{};
    void Owner() const;
    void Mutable() const;
    void Close(entt::entity controller);
    void OnStateDestroy(entt::registry&, entt::entity controller);
    entt::entity Create(uint8_t eventIndex, const TEventManagerData& event, map::MapHandle map, uint64_t pulse);
    void UpdateOne(uint8_t eventIndex, uint64_t pulse);
    void Spawn(const Snapshot& snapshot);
};
void Update(int pulse);
void NotifyDeath(entt::entity actor);
void Clear();
}
#endif // ENABLE_EVENT_MANAGER
