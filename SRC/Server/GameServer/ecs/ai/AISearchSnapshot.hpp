#pragma once
#include "AISearchBatch.hpp"
#include "../map/MapHandles.hpp"
#include <span>
#include <thread>
#include <memory>
namespace ecs::ai_search::live {
struct Request { entt::entity self; int radius; };
struct GroupIdentity {
    int32_t map,x,y;
    ecs::map::SectorHandle sector;
};
struct FastInputs;
struct Captured {
    Snapshot values;
    std::vector<GroupIdentity> identities;
    std::thread::id owner=std::this_thread::get_id();
    uint64_t spatialEpoch=0;
    std::shared_ptr<FastInputs> fast;
};
Actor ReadActor(entt::entity);
Query ReadQuery(entt::entity,int,uint32_t);
Captured Capture(std::span<const Request>);
bool Current(const Captured&);
// Exact, owner-thread validation of one query's complete candidate set.
// Filtered NPCs need only their early-exit inputs; eligible actors retain full
// field validation. Membership changes invalidate all proposals immediately.
bool CurrentQuery(const Captured&,size_t query);
}
