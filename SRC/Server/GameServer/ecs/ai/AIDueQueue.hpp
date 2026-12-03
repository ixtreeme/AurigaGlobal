#pragma once

#include <entt/entity/entity.hpp>
#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ecs::ai_runtime {

// Indexed deadline heap: one entry per live handle, including generation.
// Rescheduling does not accumulate stale tickets. All access is owner-thread.
class DueQueue {
public:
    void SetNow(uint64_t pulse) { now_ = pulse; }
    uint64_t Now() const { return now_; }
    size_t Size() const { return heap_.size(); }
    bool Contains(entt::entity e) const { return index_.contains(e); }
    void Schedule(entt::entity e, uint32_t pulse) {
        const uint32_t delta = pulse - static_cast<uint32_t>(now_);
        // Legacy absolute pulses 0/1 mean immediately, even after long uptime.
        const uint64_t due = pulse <= 1 || delta > INT32_MAX ? now_ : now_ + delta;
        ScheduleAt(e, due);
    }
    void ScheduleAt(entt::entity e, uint64_t due) {
        auto [it, fresh] = index_.emplace(e, heap_.size());
        if (fresh) { heap_.push_back({e, due}); Up(heap_.size() - 1); }
        else { const auto at = it->second; heap_[at].due = due; Repair(at); }
    }
    void Erase(entt::entity e) {
        const auto it = index_.find(e);
        if (it == index_.end()) return;
        const auto at = it->second;
        Swap(at, heap_.size() - 1);
        index_.erase(e); heap_.pop_back();
        if (at < heap_.size()) Repair(at);
    }
    void Collect(uint64_t pulse, std::vector<entt::entity>& out) {
        SetNow(pulse); out.clear();
        // Capture once: a callback rescheduled for "now" runs next frame,
        // never in a recursive catch-up loop in this frame.
        while (!heap_.empty() && heap_.front().due <= now_) {
            const auto e = heap_.front().entity; out.push_back(e); Erase(e);
        }
    }
private:
    struct Node { entt::entity entity; uint64_t due; };
    static bool Before(const Node& a, const Node& b) {
        return a.due < b.due || (a.due == b.due && entt::to_integral(a.entity) < entt::to_integral(b.entity));
    }
    void Swap(size_t a, size_t b) {
        std::swap(heap_[a], heap_[b]);
        index_.find(heap_[a].entity)->second = a;
        index_.find(heap_[b].entity)->second = b;
    }
    void Up(size_t at) {
        while (at && Before(heap_[at], heap_[(at - 1) / 2])) {
            const auto parent = (at - 1) / 2; Swap(at, parent); at = parent;
        }
    }
    void Down(size_t at) {
        for (;;) {
            auto child = at * 2 + 1;
            if (child >= heap_.size()) break;
            if (child + 1 < heap_.size() && Before(heap_[child + 1], heap_[child])) ++child;
            if (!Before(heap_[child], heap_[at])) break;
            Swap(at, child); at = child;
        }
    }
    void Repair(size_t at) {
        if (at && Before(heap_[at], heap_[(at - 1) / 2])) Up(at); else Down(at);
    }
    uint64_t now_ = 0;
    std::vector<Node> heap_;
    std::unordered_map<entt::entity, size_t> index_;
};
}
