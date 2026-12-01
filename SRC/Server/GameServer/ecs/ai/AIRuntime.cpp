#include "../../core/stdafx.h"
#include "AIRuntime.hpp"
#include "AIRuntimeHooks.hpp"
#include "../AIHelpers.hpp"
#include "../SpatialHelpers.hpp"
#include "../systems/CombatSystem.hpp"
#include "../systems/AISystem.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../systems/MovementSystem.hpp"
#include "../../core/config.h"
#include <chrono>
#include <stdexcept>

namespace ecs::ai_runtime {
namespace {
using Clock=std::chrono::steady_clock;
double Ms(Clock::time_point from) { return std::chrono::duration<double,std::milli>(Clock::now()-from).count(); }
std::unique_ptr<ai_search::WorkerPool> workers;
std::unique_ptr<SearchFrame> active;
bool enabled=true;
SearchStats lastStats;

bool Lookup(entt::entity self,int radius,entt::entity& result) {
    return active && active->TryGet(self,radius,result);
}
void Prepare(std::span<const entt::entity> due) {
    if(active)throw std::logic_error("nested AI frame preparation");
    if(!enabled || no_wander || due.size()<8)return;
    std::vector<ai_search::live::Request> requests;
    requests.reserve(due.size());
    for(auto e:due) {
        if(!g_registry.valid(e) || !ecs::PlayerRuntime::IsMonster(e) ||
            CombatSystem::IsDead(e) || !AIHelpers::IsAggressive(e) || AIHelpers::IsCoward(e) ||
            static_cast<uint32_t>(thecore_pulse())<AIHelpers::GetNextStatePulse(e) ||
            CombatSystem::GetStone(e)!=entt::null || CombatSystem::IsStun(e) || !ecs::MovementSystem::CanMove(e))continue;
        const auto* fsm=g_registry.try_get<ecs::AIStateMachine>(e);
        if(!fsm)continue;
        const auto state=fsm->hasPending?fsm->pending:fsm->current;
        const auto victim=CombatSystem::GetVictim(e);
        const bool idle=state==ecs::AIFSMState::Idle &&
            (victim==entt::null || CombatSystem::IsDead(victim) || ecs::PlayerRuntime::IsBuilding(victim));
        const bool replacement=state==ecs::AIFSMState::Battle && victim!=entt::null && CombatSystem::IsDead(victim);
        if(!idle && !replacement)continue;
        if(const auto* table=ecs::PlayerRuntime::GetMobTable(e))requests.push_back({e,table->wAggressiveSight});
    }
    // At low AI frequencies, a global batch can contain a few searches from
    // many unrelated sectors. Capturing their union costs more than the native
    // early-exit scans. Only coalesce sectors with enough simultaneous users.
    // Owner validates the world; the full EnTT entity includes its generation.
    std::unordered_map<entt::entity,size_t> sharing;
    for(const auto& request:requests)++sharing[ecs::SpatialService::Owner(g_registry, request.self).entity];
    std::erase_if(requests,[&](const auto& request) {
        const auto sector=ecs::SpatialService::Owner(g_registry, request.self);
        return !sector || sharing[sector.entity]<8;
    });
    if(requests.size()>=8)active=std::make_unique<SearchFrame>(requests,workers.get());
}
void Finish() { lastStats=active?active->Stats():SearchStats{};active.reset(); }
}

SearchFrame::SearchFrame(std::span<const ai_search::live::Request> requests,ai_search::WorkerPool* pool,
    size_t minimumBatch,bool forceWorkers)
{
    stats_.requests=requests.size();
    if(requests.size()<minimumBatch)return;
    const auto start=Clock::now();
    snapshot_=ai_search::live::Capture(requests);
    for(size_t i=0;i<requests.size();++i) {
        query_[requests[i].self]=i;
        const auto& q=snapshot_.values.queries[i];
        if(q.neighborhood<snapshot_.values.neighborhoods.size())stats_.pairs+=snapshot_.values.neighborhoods[q.neighborhood].members.size();
    }
    output_.resize(requests.size());stats_.captureMs=Ms(start);
    const auto compute=Clock::now();
    if(pool && pool->WorkerCount() && (forceWorkers || (requests.size()>=128 && stats_.pairs>=1000000))) {
        pool->Run(snapshot_.values,output_);stats_.workers=pool->WorkerCount();
    }else ai_search::SelectSerial(snapshot_.values,output_);
    stats_.computeMs=Ms(compute);
}
bool SearchFrame::TryGet(entt::entity self,int radius,entt::entity& result)
{
    const auto it=query_.find(self);
    if(it==query_.end() || snapshot_.values.queries[it->second].maxDistance!=radius) { ++stats_.fallbacks;return false; }
    const auto start=Clock::now();
    const bool current=!invalidated_ && ai_search::live::CurrentQuery(snapshot_,it->second);
    stats_.validateMs+=Ms(start);
    if(!current) { invalidated_=true;++stats_.fallbacks;return false; }
    result=output_[it->second];++stats_.hits;return true;
}
void Configure(unsigned count,bool batch,bool scheduler)
{
    if(count>32)throw std::invalid_argument("ai_workers must be between 0 and 32");
    Shutdown();enabled=batch;useDueQueue=scheduler;
    if(batch)workers=std::make_unique<ai_search::WorkerPool>(count);
    prepareDue=&Prepare;finishDue=&Finish;tryVictim=&Lookup;
}
void Shutdown()
{
    active.reset();workers.reset();prepareDue=nullptr;finishDue=nullptr;tryVictim=nullptr;
}
SearchStats LastSearchStats() { return lastStats; }
}
