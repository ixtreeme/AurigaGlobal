#pragma once
// Experimental benchmark only. No production service includes this header.
#include "../../SRC/Server/GameServer/ecs/map/MapActivityRuntime.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <limits>
#include <stdexcept>
#include <thread>

namespace ecs::map::queries { void RequireMutable(); }

namespace timer_benchmark {
// Eight radix-256 levels cover the entire nonnegative int64 pulse domain.
// Buckets carry immutable generation/revision/order records. Occupancy bitmaps
// skip empty periods; there is no priority queue, ordered tree or per-pulse walk.
class WheelRuntime {
public:
    using Handle = ecs::activity::Handle;
    using Payload = ecs::activity::Payload;
    using Callback = ecs::activity::Runtime::Callback;
    using Validate = ecs::activity::Runtime::Validate;
    using Finish = ecs::activity::Runtime::Finish;

    WheelRuntime() : owner_(std::this_thread::get_id()), world_(++nextWorld_) {}
    WheelRuntime(const WheelRuntime&) = delete;
    Handle Schedule(Payload payload, int64_t due, Callback callback, Finish finish = {}) {
        Mutable();
        if (!callback) return {};
        const Handle handle{registry_.create(), world_};
        try {
            registry_.emplace<Payload>(handle.entity, std::move(payload));
            registry_.emplace<Handler>(handle.entity, std::move(callback), std::move(finish));
            registry_.emplace<Timing>(handle.entity);
            Reschedule(handle, due);
        } catch (...) {
            if (const auto* timing = registry_.try_get<Timing>(handle.entity); timing && timing->scheduled) --scheduled_;
            registry_.destroy(handle.entity);
            throw;
        }
        return handle;
    }
    bool Valid(Handle handle) const { Owner(); return Has(handle); }
    std::optional<Payload> Read(Handle handle) const {
        Owner(); return Has(handle) ? std::optional<Payload>{registry_.get<Payload>(handle.entity)} : std::nullopt;
    }
    bool Reschedule(Handle handle, int64_t due) {
        Mutable();
        if (!Has(handle)) return false;
        auto& timing = registry_.get<Timing>(handle.entity);
        const auto revision = timing.revision + 1, order = nextOrder_++;
        Insert({due, order, revision, handle});
        if (!timing.scheduled) ++scheduled_;
        timing = {due, revision, order, true};
        Compact(); return true;
    }
    bool Cancel(Handle handle) {
        Mutable();
        if (!Has(handle)) return false;
        const auto payload = registry_.get<Payload>(handle.entity);
        const auto handler = registry_.get<Handler>(handle.entity);
        if (registry_.get<Timing>(handle.entity).scheduled) --scheduled_;
        registry_.destroy(handle.entity);
        if (handler.finish) handler.finish(handle, payload);
        Compact(); return true;
    }
    bool SetValues(Handle handle, std::array<int64_t, 6> values) {
        Mutable(); if (!Has(handle)) return false;
        registry_.get<Payload>(handle.entity).values = values; return true;
    }
    size_t Size() const { Owner(); return registry_.view<const Payload>().size(); }
    size_t PendingDeadlines() const { Owner(); return entries_; }
    int64_t Pulse() const { Owner(); return pulse_; }
    void Clear() {
        Mutable();
        std::vector<Handle> remove; remove.reserve(Size());
        for (auto entity : registry_.view<const Payload>()) remove.push_back({entity, world_});
        for (auto handle : remove) Cancel(handle);
        if (!Size()) EmptyBuckets();
    }
    void Update(int64_t pulse, const Validate& validate) {
        Mutable();
        if (updating_ || pulse < pulse_) return;
        pulse_ = pulse;
        struct Guard { bool& active; Guard(bool& v) : active(v) { active = true; } ~Guard() { active = false; } } guard(updating_);
        // Gather only the entries present at update entry. Callback publications
        // stay in the wheel until the next Update, as in the actual heap kernel.
        std::vector<Entry> ready;
        Gather(static_cast<uint64_t>(pulse), ready);
        if (!std::is_sorted(ready.begin(), ready.end(), Earlier{}))
            std::sort(ready.begin(), ready.end(), Earlier{});
        size_t next{};
        try {
            for (; next < ready.size(); ++next) {
                const auto entry = ready[next];
                if (!Unchanged(entry.handle, entry.revision, entry.order)) continue;
                const auto payload = Read(entry.handle);
                const auto callback = registry_.get<Handler>(entry.handle.entity).callback;
                uint64_t revision;
                {
                    auto& timing = registry_.get<Timing>(entry.handle.entity);
                    if (!timing.scheduled || timing.due != entry.due || timing.order != entry.order) continue;
                    timing.scheduled = false; --scheduled_;
                    revision = ++timing.revision;
                }
                try {
                    if (validate && !validate(*payload)) {
                        if (Unchanged(entry.handle, revision, entry.order)) Cancel(entry.handle);
                        continue;
                    }
                    if (!Unchanged(entry.handle, revision, entry.order)) continue;
                    const auto delay = callback(entry.handle, *payload);
                    if (!Unchanged(entry.handle, revision, entry.order)) continue;
                    const auto current = Read(entry.handle);
                    if (validate && !validate(*current)) {
                        if (Unchanged(entry.handle, revision, entry.order)) Cancel(entry.handle);
                        continue;
                    }
                    if (!Unchanged(entry.handle, revision, entry.order)) continue;
                    if (delay > 0) Reschedule(entry.handle, pulse > INT64_MAX - delay ? INT64_MAX : pulse + delay);
                    else Cancel(entry.handle);
                } catch (...) {
                    if (Unchanged(entry.handle, revision, entry.order)) Cancel(entry.handle);
                    throw;
                }
            }
        } catch (...) {
            // Return unvisited records, preserving their original tie orders.
            for (; next < ready.size(); ++next)
                if (Unchanged(ready[next].handle, ready[next].revision, ready[next].order) &&
                    registry_.get<Timing>(ready[next].handle.entity).scheduled) Insert(ready[next]);
            throw;
        }
        Compact();
    }

private:
    struct Handler { Callback callback; Finish finish; };
    struct Timing { int64_t due{}; uint64_t revision{}, order{}; bool scheduled{}; };
    struct Entry { int64_t due{}; uint64_t order{}, revision{}; Handle handle; };
    struct Earlier {
        bool operator()(const Entry& a, const Entry& b) const {
            return a.due < b.due || (a.due == b.due && a.order < b.order);
        }
    };
    struct Level {
        std::array<std::vector<Entry>, 256> buckets;
        std::array<uint64_t, 4> occupied{};
    };
    inline static std::atomic<uint64_t> nextWorld_{uint64_t{1} << 63};
    static constexpr uint64_t Never = UINT64_MAX;
    void Owner() const {
        if (std::this_thread::get_id() != owner_) throw std::logic_error("wheel accessed outside owner thread");
    }
    void Mutable() const { Owner(); ecs::map::queries::RequireMutable(); }
    bool Has(Handle handle) const {
        return handle.world == world_ && registry_.valid(handle.entity) && registry_.all_of<Payload, Handler, Timing>(handle.entity);
    }
    bool Unchanged(Handle handle, uint64_t revision, uint64_t order) const {
        return Has(handle) && registry_.get<Timing>(handle.entity).revision == revision && registry_.get<Timing>(handle.entity).order == order;
    }
    void Insert(Entry entry) {
        const uint64_t due = entry.due <= static_cast<int64_t>(cursor_) ? cursor_ : static_cast<uint64_t>(entry.due);
        uint64_t delta = due - cursor_;
        unsigned level{};
        while (level < 7 && (delta >> 8)) { delta >>= 8; ++level; }
        const unsigned slot = unsigned((due >> (level * 8)) & 255);
        auto& row = levels_[level];
        row.buckets[slot].push_back(entry);
        row.occupied[slot >> 6] |= uint64_t{1} << (slot & 63);
        ++entries_;
    }
    static unsigned First(const Level& row, unsigned start) {
        if (start >= 256) return 256;
        unsigned word = start >> 6;
        auto bits = row.occupied[word] & (UINT64_MAX << (start & 63));
        if (bits) return word * 64 + std::countr_zero(bits);
        for (++word; word < 4; ++word)
            if (row.occupied[word]) return word * 64 + std::countr_zero(row.occupied[word]);
        return 256;
    }
    uint64_t Wake(unsigned level) const {
        const auto& row = levels_[level];
        const unsigned shift = level * 8;
        const uint64_t unit = uint64_t{1} << shift;
        const unsigned current = unsigned((cursor_ >> shift) & 255);
        const unsigned start = current + ((cursor_ & (unit - 1)) ? 1 : 0);
        const unsigned slot = First(row, start);
        const uint64_t base = level == 7 ? 0 : cursor_ & ~((uint64_t{1} << (shift + 8)) - 1);
        if (slot < 256) return base + (uint64_t(slot) << shift);
        const auto wrapped = First(row, 0);
        if (wrapped == 256 || level == 7) return Never;
        const auto span = uint64_t{1} << (shift + 8);
        if (base > uint64_t(INT64_MAX) - span) return Never;
        return base + span + (uint64_t(wrapped) << shift);
    }
    void Gather(uint64_t through, std::vector<Entry>& ready) {
        for (;;) {
            uint64_t wake = Never;
            unsigned which{};
            // Higher levels cascade first at a shared boundary.
            for (unsigned level = 8; level-- > 0;) {
                const auto candidate = Wake(level);
                if (candidate < wake) { wake = candidate; which = level; }
            }
            if (wake == Never || wake > through) break;
            cursor_ = wake;
            const unsigned slot = unsigned((wake >> (which * 8)) & 255);
            auto& row = levels_[which];
            auto bucket = std::move(row.buckets[slot]);
            row.occupied[slot >> 6] &= ~(uint64_t{1} << (slot & 63));
            entries_ -= bucket.size();
            for (const auto& entry : bucket) {
                if (!Unchanged(entry.handle, entry.revision, entry.order)) continue;
                const auto& timing = registry_.get<Timing>(entry.handle.entity);
                if (!timing.scheduled || timing.order != entry.order || timing.due != entry.due) continue;
                if (entry.due <= static_cast<int64_t>(wake)) ready.push_back(entry);
                else Insert(entry);
            }
        }
        cursor_ = through;
    }
    void EmptyBuckets() {
        for (auto& level : levels_) {
            for (auto& bucket : level.buckets) bucket = {};
            level.occupied = {};
        }
        entries_ = 0;
    }
    void Compact() {
        if (entries_ <= 64 + 4 * scheduled_) return;
        // Maintenance cannot turn a committed cancellation/reschedule into a
        // failure. Build separately so allocation failure retains the old wheel.
        try {
            std::array<Level, 8> replacement;
            size_t count{};
            for (auto [entity, timing] : registry_.view<const Timing>().each()) if (timing.scheduled) {
                const uint64_t due = timing.due <= static_cast<int64_t>(cursor_) ? cursor_ : static_cast<uint64_t>(timing.due);
                uint64_t delta = due - cursor_;
                unsigned level{};
                while (level < 7 && (delta >> 8)) { delta >>= 8; ++level; }
                const unsigned slot = unsigned((due >> (level * 8)) & 255);
                replacement[level].buckets[slot].push_back({timing.due, timing.order, timing.revision, {entity, world_}});
                replacement[level].occupied[slot >> 6] |= uint64_t{1} << (slot & 63);
                ++count;
            }
            levels_.swap(replacement); entries_ = count;
        } catch (...) {
            // Stale immutable records remain safe to discard at dispatch.
        }
    }
    entt::registry registry_;
    std::array<Level, 8> levels_;
    std::thread::id owner_;
    uint64_t world_{}, nextOrder_{}, cursor_{};
    size_t scheduled_{}, entries_{};
    int64_t pulse_{};
    bool updating_{};
};
}
