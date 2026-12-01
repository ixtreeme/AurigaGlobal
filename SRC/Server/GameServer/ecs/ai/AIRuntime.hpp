#pragma once
#include "AISearchSnapshot.hpp"
#include <memory>
#include <unordered_map>

namespace ecs::ai_runtime {
struct SearchStats {
    size_t requests=0, pairs=0, hits=0, fallbacks=0;
    unsigned workers=0;
    double captureMs=0, computeMs=0, validateMs=0;
};

// Proposals are computed together. Each use revalidates the complete relevant
// candidate set on the owner, so earlier combat/FSM callbacks cannot silently
// turn a proposal stale. The native finder remains the fallback.
class SearchFrame {
public:
    SearchFrame(std::span<const ai_search::live::Request>, ai_search::WorkerPool*,
        size_t minimumBatch=8, bool forceWorkers=false);
    bool TryGet(entt::entity,int,entt::entity&);
    const SearchStats& Stats() const { return stats_; }
private:
    ai_search::live::Captured snapshot_;
    std::vector<entt::entity> output_;
    std::unordered_map<entt::entity,size_t> query_;
    SearchStats stats_;
    bool invalidated_=false;
};
// aiWorkers=0 retains shared serial selection; batch=false is the native A/B
// reference. Scheduler selection is independent of the search worker count.
void Configure(unsigned aiWorkers=2,bool batch=true,bool scheduler=true);
void Shutdown();
SearchStats LastSearchStats();
}
