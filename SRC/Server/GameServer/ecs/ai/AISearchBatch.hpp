#pragma once

#include <entt/entity/entity.hpp>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <span>
#include <thread>
#include <vector>
#include <atomic>

namespace ecs::ai_search {

// Owned value data only. No registry, sectree, prototype or session pointer
// crosses the worker boundary. Member order preserves the native tie-break.
enum Flag : uint16_t {
    Character=1, Npc=2, Monster=4, Construction=8, Dead=16,
    Hidden=32, Terror=64, TerrorImmune=128, SerialOnly=256
};
struct Actor {
    entt::entity entity=entt::null;
    int32_t x=0,y=0,level=0;
    uint64_t spatialRevision=0;
    uint16_t flags=0;
    uint8_t empire=0;
    bool operator==(const Actor&) const = default;
};
struct Neighborhood {
    std::vector<uint32_t> members;
    bool serialOnly=false;
};
struct Query {
    entt::entity self=entt::null;
    int32_t x=0,y=0,level=0,maxDistance=-1;
    uint32_t neighborhood=UINT32_MAX;
    uint64_t spatialRevision=0;
    uint8_t excludedEmpires=0;
    bool attackMonsters=false,preferConstruction=false,serialOnly=false;
    bool operator==(const Query&) const = default;
};
struct Snapshot {
    std::vector<Actor> actors;
    std::vector<Neighborhood> neighborhoods;
    std::vector<Query> queries;
};
entt::entity Select(const Snapshot&,const Query&) noexcept;
void SelectSerial(const Snapshot&,std::span<entt::entity> output);

// A persistent, synchronous experimental CPU pool. Dispatch/wait are part of
// Run's cost. The owner must retain the immutable snapshot until Run returns.
class WorkerPool {
public:
    explicit WorkerPool(unsigned workers);
    ~WorkerPool();
    WorkerPool(const WorkerPool&)=delete;
    WorkerPool& operator=(const WorkerPool&)=delete;
    void Run(const Snapshot&,std::span<entt::entity> output);
    unsigned WorkerCount() const { return static_cast<unsigned>(threads_.size()); }
private:
    void Work();
    const std::thread::id owner_=std::this_thread::get_id();
    std::vector<std::thread> threads_;
    std::mutex mutex_;
    std::condition_variable wake_,finished_;
    const Snapshot* snapshot_=nullptr;
    std::span<entt::entity> output_;
    std::atomic<size_t> next_{0};
    uint64_t generation_=0;
    unsigned remaining_=0;
    bool stopping_=false;
};
}
