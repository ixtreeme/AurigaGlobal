#include "MapActivityRuntime.hpp"
#include "SectorQueries.hpp"
#include <atomic>
#include <limits>
#include <stdexcept>
#include <utility>

namespace ecs::activity {
namespace {
std::atomic<uint64_t> nextWorld{1};
struct Updating {
    bool& value;
    explicit Updating(bool& target) : value(target) { value = true; }
    ~Updating() { value = false; }
};
int64_t NextPulse(int64_t pulse, int64_t delay) {
    return pulse > std::numeric_limits<int64_t>::max() - delay
        ? std::numeric_limits<int64_t>::max() : pulse + delay;
}
}
Runtime::Runtime() : owner_(std::this_thread::get_id()), world_(nextWorld.fetch_add(1)) {}
void Runtime::Owner() const {
    if (std::this_thread::get_id() != owner_)
        throw std::logic_error("map activity runtime accessed outside its owner thread");
}
void Runtime::Mutable() const { Owner(); map::queries::RequireMutable(); }
bool Runtime::Has(Handle handle) const {
    return handle.world == world_ && registry_.valid(handle.entity) &&
        registry_.all_of<Payload, Handler, Timing>(handle.entity);
}
Handle Runtime::Schedule(Payload payload, int64_t duePulse, Callback callback, Finish finish) {
    Mutable();
    if (!callback) return {};
    const Handle handle{registry_.create(), world_};
    try {
        registry_.emplace<Payload>(handle.entity, std::move(payload));
        registry_.emplace<Handler>(handle.entity, std::move(callback), std::move(finish));
        registry_.emplace<Timing>(handle.entity);
        Reschedule(handle, duePulse);
    } catch (...) {
        if (const auto* timing = registry_.try_get<Timing>(handle.entity); timing && timing->scheduled) --scheduled_;
        registry_.destroy(handle.entity); throw;
    }
    return handle;
}
std::optional<Payload> Runtime::Read(Handle handle) const {
    Owner();
    return Has(handle) ? std::optional<Payload>{registry_.get<Payload>(handle.entity)} : std::nullopt;
}
bool Runtime::Valid(Handle handle) const { Owner(); return Has(handle); }
bool Runtime::Cancel(Handle handle) {
    Mutable();
    if (!Has(handle)) return false;
    const auto payload = registry_.get<Payload>(handle.entity);
    // Both closures may own data with a reentrant destructor. Retain the whole
    // handler until the node is fully retired and maintenance has completed.
    const auto handler = registry_.get<Handler>(handle.entity);
    if (registry_.get<Timing>(handle.entity).scheduled) --scheduled_;
    registry_.destroy(handle.entity);
    // Drop the task before notifying its owner: completion can cancel peers,
    // clear the runtime or publish a successor without reviving this handle.
    if (handler.finish) handler.finish(handle, payload);
    Compact(); return true;
}
bool Runtime::Reschedule(Handle handle, int64_t duePulse) {
    Mutable();
    if (!Has(handle)) return false;
    auto& timing = registry_.get<Timing>(handle.entity);
    const auto revision = timing.revision + 1, order = nextOrder_++;
    deadlines_.push({duePulse, order, revision, handle});
    if (!timing.scheduled) ++scheduled_;
    timing = {duePulse, revision, order, true};
    Compact(); return true;
}
bool Runtime::SetValues(Handle handle, std::array<int64_t, 6> values) {
    Mutable();
    if (!Has(handle)) return false;
    registry_.get<Payload>(handle.entity).values = values; return true;
}
size_t Runtime::Size() const { Owner(); return registry_.view<const Payload>().size(); }
size_t Runtime::PendingDeadlines() const { Owner(); return deadlines_.size(); }
int64_t Runtime::Pulse() const { Owner(); return pulse_; }
size_t Runtime::CancelMap(map::MapHandle map) {
    Mutable();
    if (!map) return 0;
    std::vector<Handle> remove;
    for (auto [entity, payload] : registry_.view<const Payload>().each())
        if (payload.map == map) remove.push_back({entity, world_});
    for (const auto handle : remove) Cancel(handle);
    return remove.size();
}
size_t Runtime::CancelOwner(entt::entity owner) {
    Mutable();
    if (owner == entt::null) return 0;
    std::vector<Handle> remove;
    for (auto [entity, payload] : registry_.view<const Payload>().each())
        if (payload.owner == owner) remove.push_back({entity, world_});
    for (const auto handle : remove) Cancel(handle);
    return remove.size();
}
void Runtime::Clear() {
    Mutable();
    std::vector<Handle> remove;
    remove.reserve(Size());
    for (auto entity : registry_.view<const Payload>()) remove.push_back({entity, world_});
    for (const auto handle : remove) Cancel(handle);
    // Successors explicitly scheduled by finish callbacks are outside this
    // cancellation snapshot and retain their new generations/deadlines.
    if (!Size()) { deadlines_ = {}; scheduled_ = 0; }
}
bool Runtime::Unchanged(Handle handle, uint64_t revision, uint64_t order) const {
    return Has(handle) && registry_.get<Timing>(handle.entity).revision == revision &&
        registry_.get<Timing>(handle.entity).order == order;
}
void Runtime::Update(int64_t pulse, const Validate& validate) {
    Mutable();
    if (updating_ || pulse < pulse_) return;
    pulse_ = pulse;
    Updating active(updating_);
    const auto cutoff = nextOrder_;
    std::vector<Deadline> deferred;
    const auto restore = [&] { for (const auto& entry : deferred) deadlines_.push(entry); };
    try {
        while (!deadlines_.empty() && deadlines_.top().pulse <= pulse) {
            const auto deadline = deadlines_.top();
            if (deadline.order >= cutoff) {
                deferred.push_back(deadline); deadlines_.pop(); continue;
            }
            if (!Unchanged(deadline.handle, deadline.revision, deadline.order)) { deadlines_.pop(); continue; }
            // Copies can allocate, so obtain them while the original deadline
            // remains queued. No component references survive user callbacks.
            const auto payload = Read(deadline.handle);
            const auto callback = registry_.get<Handler>(deadline.handle.entity).callback;
            uint64_t revision;
            {
                auto& timing = registry_.get<Timing>(deadline.handle.entity);
                if (!timing.scheduled || timing.duePulse != deadline.pulse || timing.order != deadline.order) { deadlines_.pop(); continue; }
                deadlines_.pop(); timing.scheduled = false; --scheduled_;
                revision = ++timing.revision;
            }
            try {
                if (validate && !validate(*payload)) {
                    if (Unchanged(deadline.handle, revision, deadline.order)) Cancel(deadline.handle);
                    continue;
                }
                if (!Unchanged(deadline.handle, revision, deadline.order)) continue;
                const auto delay = callback(deadline.handle, *payload);
                if (!Unchanged(deadline.handle, revision, deadline.order)) continue;
                const auto current = Read(deadline.handle);
                if (validate && !validate(*current)) {
                    if (Unchanged(deadline.handle, revision, deadline.order)) Cancel(deadline.handle);
                    continue;
                }
                if (!Unchanged(deadline.handle, revision, deadline.order)) continue;
                if (delay > 0) Reschedule(deadline.handle, NextPulse(pulse, delay));
                else Cancel(deadline.handle);
            } catch (...) {
                // Explicit callback rescheduling/cancellation remains valid.
                // Otherwise stop a throwing activity instead of orphaning it.
                if (Unchanged(deadline.handle, revision, deadline.order)) Cancel(deadline.handle);
                throw;
            }
        }
    } catch (...) {
        restore(); throw;
    }
    restore(); Compact();
}
void Runtime::Compact() {
    if (deadlines_.size() <= 64 + 4 * scheduled_) return;
    try {
        std::vector<Deadline> current; current.reserve(scheduled_);
        for (auto [entity, timing] : registry_.view<const Timing>().each())
            if (timing.scheduled) current.push_back({timing.duePulse, timing.order, timing.revision, {entity, world_}});
        deadlines_ = Queue(Later{}, std::move(current));
    }catch(...) {
        // Compaction is optional maintenance. Keep the existing, valid heap on
        // allocation failure, including deadlines just committed by Reschedule.
    }
}
}
