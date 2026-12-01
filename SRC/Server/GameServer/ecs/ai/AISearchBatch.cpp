#include "AISearchBatch.hpp"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace ecs::ai_search {
entt::entity Select(const Snapshot& snapshot,const Query& q) noexcept
{
    if(q.self==entt::null || q.maxDistance<0 || q.neighborhood>=snapshot.neighborhoods.size() || q.serialOnly)return entt::null;
    entt::entity closest=entt::null,building=entt::null;
    int64_t minimum=std::numeric_limits<int64_t>::max();
    for(uint32_t index:snapshot.neighborhoods[q.neighborhood].members) {
        const auto& c=snapshot.actors[index];
        if(c.entity==q.self || !(c.flags&Character))continue;
        // Native search records the last construction before all later filters,
        // including radius/death/visibility. Preserve that existing behavior.
        if(c.flags&Construction)building=c.entity;
        if((c.flags&Npc) && (!(c.flags&Monster) || !q.attackMonsters))continue;
        if(c.flags&(Dead|Hidden))continue;
        if((c.flags&Terror) && !(c.flags&TerrorImmune) && q.level>=c.level)continue;
        if(c.empire>=1 && c.empire<=3 && (q.excludedEmpires&(1u<<c.empire)))continue;
        const int64_t dx=std::abs(int64_t(q.x)-c.x),dy=std::abs(int64_t(q.y)-c.y);
        const int64_t distance=(246*std::max(dx,dy)+102*std::min(dx,dy))>>8;
        if(distance<minimum && distance<=q.maxDistance){closest=c.entity;minimum=distance;}
    }
    return (building!=entt::null && q.preferConstruction) || closest==entt::null ? building : closest;
}
void SelectSerial(const Snapshot& snapshot,std::span<entt::entity> output)
{
    if(output.size()!=snapshot.queries.size())throw std::invalid_argument("AI result count mismatch");
    for(size_t i=0;i<output.size();++i)output[i]=Select(snapshot,snapshot.queries[i]);
}
WorkerPool::WorkerPool(unsigned workers)
{
    if(workers>32)throw std::invalid_argument("AI worker count exceeds experiment limit");
    try { for(unsigned i=0;i<workers;++i)threads_.emplace_back([this]{Work();}); }
    catch(...) {
        {std::lock_guard lock(mutex_);stopping_=true;}wake_.notify_all();
        for(auto& thread:threads_)thread.join();throw;
    }
}
WorkerPool::~WorkerPool()
{
    {std::lock_guard lock(mutex_);stopping_=true;}wake_.notify_all();
    for(auto& thread:threads_)thread.join();
}
void WorkerPool::Run(const Snapshot& snapshot,std::span<entt::entity> output)
{
    if(std::this_thread::get_id()!=owner_)throw std::logic_error("AI pool dispatch outside its owner thread");
    if(output.size()!=snapshot.queries.size())throw std::invalid_argument("AI result count mismatch");
    if(output.empty())return;
    if(threads_.empty()){SelectSerial(snapshot,output);return;}
    std::unique_lock lock(mutex_);
    snapshot_=&snapshot;output_=output;next_.store(0,std::memory_order_relaxed);
    remaining_=WorkerCount();++generation_;wake_.notify_all();
    finished_.wait(lock,[this]{return remaining_==0;});
    snapshot_=nullptr;output_={};
}
void WorkerPool::Work()
{
    uint64_t observed=0;
    for(;;) {
        std::unique_lock lock(mutex_);wake_.wait(lock,[&]{return stopping_ || generation_!=observed;});
        if(stopping_)return;
        observed=generation_;const auto* snapshot=snapshot_;auto output=output_;lock.unlock();
        constexpr size_t Chunk=16;
        for(size_t begin=next_.fetch_add(Chunk,std::memory_order_relaxed);begin<output.size();begin=next_.fetch_add(Chunk,std::memory_order_relaxed))
            for(size_t i=begin;i<std::min(begin+Chunk,output.size());++i)output[i]=Select(*snapshot,snapshot->queries[i]);
        lock.lock();if(--remaining_==0)finished_.notify_one();
    }
}
}
