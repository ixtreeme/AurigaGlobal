#include "SpawnRuntime.hpp"
#include "SectorQueries.hpp"
#include <algorithm>
#include <atomic>
#include <limits>
#include <stdexcept>
#include <utility>

namespace ecs::spawn {
namespace {
std::atomic<uint64_t> nextWorld{1};
struct Flag {
    bool& value;
    explicit Flag(bool& target) : value(target) { value = true; }
    ~Flag() { value = false; }
};
struct Dispatch {
    Handle& value;
    Dispatch(Handle& target, Handle handle) : value(target) { value = handle; }
    ~Dispatch() { value = {}; }
};
template<class T> struct Filling {
    std::vector<T>& values;
    Filling(std::vector<T>& target, T attempt) : values(target) { values.push_back(std::move(attempt)); }
    ~Filling() { values.pop_back(); }
};
int64_t NextPulse(int64_t pulse, int64_t interval) {
    return pulse > std::numeric_limits<int64_t>::max() - interval
        ? std::numeric_limits<int64_t>::max() : pulse + interval;
}
}
Runtime::Runtime() : owner_(std::this_thread::get_id()), world_(nextWorld.fetch_add(1)) {}
void Runtime::Owner() const {
    if (std::this_thread::get_id() != owner_)
        throw std::logic_error("spawn runtime accessed outside its owner thread");
}
void Runtime::Mutable() const { Owner(); map::queries::RequireMutable(); }
bool Runtime::Has(Handle handle) const {
    return handle.world == world_ && registry_.valid(handle.entity) &&
        registry_.all_of<Definition, Population, Timing>(handle.entity);
}
Handle Runtime::Create(Definition definition) {
    Mutable();
    if (!definition.map || definition.mapIndex <= 0 || definition.maxCount < 0 ||
        definition.kind == Kind::Exception || definition.kind > Kind::Anywhere) return {};
    if (definition.sx > definition.ex) std::swap(definition.sx, definition.ex);
    if (definition.sy > definition.ey) std::swap(definition.sy, definition.ey);
    const Handle handle{registry_.create(), world_};
    try {
        registry_.emplace<Definition>(handle.entity, std::move(definition));
        registry_.emplace<Population>(handle.entity);
        registry_.emplace<Timing>(handle.entity);
    } catch (...) {
        registry_.destroy(handle.entity); throw;
    }
    return handle;
}
std::optional<Record> Runtime::Read(Handle handle) const {
    Owner();
    if (!Has(handle)) return {};
    const auto& timing = registry_.get<Timing>(handle.entity);
    return Record{registry_.get<Definition>(handle.entity), registry_.get<Population>(handle.entity).count,
        timing.scheduled, timing.duePulse};
}
bool Runtime::Valid(Handle handle) const { Owner(); return Has(handle); }
size_t Runtime::Size() const { Owner(); return registry_.view<const Definition>().size(); }
size_t Runtime::PendingDeadlines() const { Owner(); return deadlines_.size(); }
bool Runtime::Schedule(Handle handle, int64_t duePulse) {
    Mutable();
    if (!Has(handle)) return false;
    auto& timing = registry_.get<Timing>(handle.entity);
    const auto revision = timing.revision + 1, order = nextOrder_++;
    // Allocate the queue entry before changing the authoritative schedule.
    deadlines_.push({duePulse, order, revision, handle});
    if (!timing.scheduled) ++scheduled_;
    timing = {duePulse, revision, order, true};
    Compact();
    return true;
}
bool Runtime::Unchanged(Handle handle, uint64_t revision) const {
    return Has(handle) && registry_.get<Timing>(handle.entity).revision == revision;
}
void Runtime::Rollback(Handle handle) {
    if (Has(handle)) {
        auto& count = registry_.get<Population>(handle.entity).count;
        if (count > 0) --count;
    }
}
size_t Runtime::Fill(Handle handle, const Spawn& spawn) { return Fill(handle, {}, spawn); }
size_t Runtime::Fill(Handle handle, const Validate& validate, const Spawn& spawn) {
    Mutable();
    return FillNow(handle, validate, spawn);
}
size_t Runtime::FillNow(Handle handle, const Validate& validate, const Spawn& spawn) {
    if (std::any_of(filling_.begin(), filling_.end(), [&](const auto& attempt) { return attempt.handle == handle; })) return 0;
    const auto initial = Read(handle);
    if (!initial || !spawn) return 0;
    const auto context = filling_.size();
    Filling active(filling_, Attempt{handle});
    const int attempts = std::max(0, initial->definition.maxCount - initial->count);
    size_t successes{};
    for (int i = 0; i < attempts; ++i) {
        const auto record = Read(handle);
        if (!record || record->count >= record->definition.maxCount) break;
        if (validate && !validate(record->definition)) { Erase(handle); break; }
        if (!Has(handle)) break;
        {
            auto& count = registry_.get<Population>(handle.entity).count;
            if (count >= record->definition.maxCount) break;
            ++count;
        }
        filling_[context].candidate = entt::null;
        filling_[context].confirmed = false;
        filling_[context].active = true;
        // The callback receives copies. No component references survive it.
        bool linked;
        try { linked = spawn(handle, record->definition); }
        catch (...) {
            const bool confirmed = filling_[context].confirmed;
            filling_[context].active = false;
            if (!confirmed) Rollback(handle);
            throw;
        }
        const bool confirmed = filling_[context].confirmed;
        filling_[context].active = false;
        if (linked || confirmed) ++successes;
        else Rollback(handle);
    }
    return successes;
}
void Runtime::BeginLink(Handle handle, entt::entity actor) {
    Mutable();
    if (actor == entt::null || !Has(handle)) return;
    for (auto at = filling_.rbegin(); at != filling_.rend(); ++at)
        if (at->handle == handle && at->active) {
            if (!at->confirmed) at->candidate = actor;
            return;
        }
}
void Runtime::ConfirmLink(Handle handle, entt::entity actor) {
    Mutable();
    if (actor == entt::null || !Has(handle)) return;
    for (auto at = filling_.rbegin(); at != filling_.rend(); ++at)
        if (at->handle == handle && at->active) {
            if (at->candidate == actor) at->confirmed = true;
            return;
        }
}
void Runtime::Update(int64_t pulse, int passesPerSecond, const Validate& validate, const Spawn& spawn) {
    Mutable();
    if (!filling_.empty() || updating_) return;
    if (passesPerSecond <= 0) throw std::invalid_argument("spawn tick rate must be positive");
    Flag active(updating_);
    // Freeze the schedule sequence before callbacks. Newly scheduled due work
    // waits for the next Update, preventing recursive/catch-up spawn bursts.
    const auto cutoff = nextOrder_;
    std::vector<Deadline> deferred;
    const auto restore = [&] { for (const auto& entry : deferred) deadlines_.push(entry); };
    try {
        while (!deadlines_.empty() && deadlines_.top().pulse <= pulse) {
            const auto deadline = deadlines_.top();
            if (deadline.order >= cutoff) {
                deferred.push_back(deadline); deadlines_.pop(); continue;
            }
            deadlines_.pop();
            if (!Unchanged(deadline.handle, deadline.revision)) continue;
            uint64_t revision;
            {
                auto& timing = registry_.get<Timing>(deadline.handle.entity);
                if (!timing.scheduled || timing.duePulse != deadline.pulse) continue;
                timing.scheduled = false; --scheduled_;
                revision = ++timing.revision;
            }
            Dispatch dispatch(dispatching_, deadline.handle);
            const auto record = Read(deadline.handle);
            const int64_t period = std::max<int64_t>(1, int64_t(record->definition.intervalSeconds) * passesPerSecond);
            const auto reschedule = [&] {
                if (Unchanged(deadline.handle, revision) && record->definition.intervalSeconds)
                    Schedule(deadline.handle, NextPulse(pulse, period));
            };
            try {
                if (validate && !validate(record->definition)) {
                    if (Unchanged(deadline.handle, revision)) Erase(deadline.handle);
                    continue;
                }
                if (!Unchanged(deadline.handle, revision)) continue;
                FillNow(deadline.handle, validate, spawn);
                if (!Unchanged(deadline.handle, revision)) continue;
                if (validate && !validate(record->definition)) {
                    if (Unchanged(deadline.handle, revision)) Erase(deadline.handle);
                    continue;
                }
                reschedule();
            } catch (...) {
                // A throwing attempt must not lose the recurring deadline. An
                // explicit callback reschedule/erase/replacement takes priority.
                try { reschedule(); } catch (...) {}
                throw;
            }
        }
    } catch (...) {
        restore(); throw;
    }
    restore();
    Compact();
}
bool Runtime::Release(Handle handle) {
    Mutable();
    if (!Has(handle)) return false;
    auto& count = registry_.get<Population>(handle.entity).count;
    if (count <= 0) return false;
    --count; return true;
}
bool Runtime::Erase(Handle handle) {
    Mutable();
    if (!Has(handle)) return false;
    if (registry_.get<Timing>(handle.entity).scheduled) --scheduled_;
    registry_.destroy(handle.entity); Compact(); return true;
}
size_t Runtime::EraseMap(map::MapHandle map) {
    Mutable();
    std::vector<Handle> remove;
    for (auto [entity, definition] : registry_.view<const Definition>().each())
        if (definition.map == map) remove.push_back({entity, world_});
    for (const auto handle : remove) Erase(handle);
    std::vector<entt::entity> exceptions;
    for (auto [entity, exception] : registry_.view<const Exception>().each())
        if (exception.map == map) exceptions.push_back(entity);
    for (const auto entity : exceptions) registry_.destroy(entity);
    return remove.size();
}
size_t Runtime::EraseDungeon(entt::entity dungeon) {
    Mutable();
    if (dungeon == entt::null) return 0;
    std::vector<Handle> remove;
    for (auto [entity, definition] : registry_.view<const Definition>().each())
        if (definition.dungeon == dungeon) remove.push_back({entity, world_});
    for (const auto handle : remove) Erase(handle);
    return remove.size();
}
void Runtime::Clear() {
    Mutable(); registry_.clear(); deadlines_ = {}; scheduled_ = 0;
}
size_t Runtime::ResetGlobal(int x, int y, int64_t pulse) {
    Mutable();
    std::vector<Handle> reset;
    for (auto [entity, definition, timing] : registry_.view<const Definition, const Timing>().each())
        if (definition.global && timing.scheduled && dispatching_ != Handle{entity, world_} &&
            (!(x || y) || (x >= definition.sx && x <= definition.ex && y >= definition.sy && y <= definition.ey)))
            reset.push_back({entity, world_});
    for (const auto handle : reset) Schedule(handle, NextPulse(pulse, 1));
    return reset.size();
}
bool Runtime::AddException(map::MapHandle map, int sx, int sy, int ex, int ey, uint8_t z) {
    Mutable();
    if (!map) return false;
    if (sx > ex) std::swap(sx, ex);
    if (sy > ey) std::swap(sy, ey);
    const auto entity = registry_.create();
    try { registry_.emplace<Exception>(entity, map, sx, sy, ex, ey, z); }
    catch (...) { registry_.destroy(entity); throw; }
    return true;
}
bool Runtime::IsException(int x, int y) const {
    Owner();
    for (auto [entity, exception] : registry_.view<const Exception>().each())
        if (x >= exception.sx && x <= exception.ex && y >= exception.sy && y <= exception.ey) return true;
    return false;
}
void Runtime::Compact() {
    if (deadlines_.size() <= 64 + 4 * scheduled_) return;
    std::vector<Deadline> current; current.reserve(scheduled_);
    for (auto [entity, timing] : registry_.view<const Timing>().each())
        if (timing.scheduled) current.push_back({timing.duePulse, timing.order, timing.revision, {entity, world_}});
    deadlines_ = Queue(Later{}, std::move(current));
}
}
