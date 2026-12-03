// Standalone only: RunTimerSchedulerBenchmark.py builds this with archived
// baseline sources outside the repository. This is not a GameServer target.
#include "TimerWheelPrototype.hpp"
#include "../../SRC/Server/GameServer/ecs/services/TimerService.hpp"
#include <TimerBenchmarkLegacyApi.hpp>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <string_view>
#include <tuple>

// The isolated benchmark has no live spatial read scope. Both ECS candidates
// retain their owner checks; production's guard and kernel are otherwise linked
// unchanged. This stub is deliberately not linked into any server/test target.
namespace ecs::map::queries { void RequireMutable() {} }

namespace allocation_probe {
inline bool enabled{};
inline size_t live{}, peak{}, total{}, count{};
#ifdef TIMER_BENCH_MEMORY
struct Header { void* allocation; size_t bytes; bool tracked; };
void* Allocate(size_t size, size_t alignment) {
    alignment = std::max(alignment, alignof(std::max_align_t));
    void* raw = std::malloc(size + sizeof(Header) + alignment);
    if (!raw) throw std::bad_alloc();
    auto address = reinterpret_cast<uintptr_t>(raw) + sizeof(Header);
    address = (address + alignment - 1) & ~(uintptr_t(alignment) - 1);
    auto* header = reinterpret_cast<Header*>(address) - 1;
    *header = {raw, size, enabled};
    if (enabled) { live += size; total += size; ++count; peak = std::max(peak, live); }
    return reinterpret_cast<void*>(address);
}
void Free(void* ptr) noexcept {
    if (!ptr) return;
    auto* header = reinterpret_cast<Header*>(ptr) - 1;
    if (header->tracked) live -= header->bytes;
    std::free(header->allocation);
}
#endif
}
#ifdef TIMER_BENCH_MEMORY
void* operator new(size_t n) { return allocation_probe::Allocate(n, alignof(std::max_align_t)); }
void* operator new[](size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { allocation_probe::Free(p); }
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete(void* p, size_t) noexcept { ::operator delete(p); }
void operator delete[](void* p, size_t) noexcept { ::operator delete(p); }
void* operator new(size_t n, std::align_val_t a) { return allocation_probe::Allocate(n, static_cast<size_t>(a)); }
void* operator new[](size_t n, std::align_val_t a) { return ::operator new(n, a); }
void operator delete(void* p, std::align_val_t) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::align_val_t) noexcept { ::operator delete(p); }
void operator delete(void* p, size_t, std::align_val_t) noexcept { ::operator delete(p); }
void operator delete[](void* p, size_t, std::align_val_t) noexcept { ::operator delete(p); }
#endif

namespace {
using Clock = std::chrono::steady_clock;
using ecs::activity::Handle;
using ecs::activity::Payload;
using timer_benchmark::WheelRuntime;
void Require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
double Ms(Clock::time_point from, Clock::time_point to) { return std::chrono::duration<double, std::milli>(to - from).count(); }
enum class Operation { Schedule, Cancel, Reset };
struct Action { int64_t pulse{}; uint32_t id{}; Operation operation{}; int64_t delay{}; };
struct Trace {
    std::string name, distribution;
    size_t count{};
    uint32_t seed{};
    std::vector<int64_t> initial, repeatDelay;
    std::vector<uint32_t> repeats;
    std::vector<Action> actions;
    std::vector<int64_t> pulses;
    size_t players{}, persistent{}, skillPool{}, questSlots{};
    int skillRate{}, petPercent{}, dotPercent{}, questPerPlayer{};
    bool mixed{}, synchronized{};
};
Trace MakeMixedTrace(std::string name, size_t players, std::string profile, uint32_t seed) {
    Trace trace;
    trace.name = std::move(name); trace.distribution = profile; trace.seed = seed;
    trace.players = players; trace.mixed = true;
    trace.synchronized = profile == "mixed_heavy_sync";
    const bool typical = profile == "mixed_typical", combat = profile == "mixed_combat";
    trace.petPercent = typical ? 50 : combat ? 75 : 100;
    trace.dotPercent = typical ? 30 : combat ? 60 : 100;
    trace.questPerPlayer = typical ? 2 : combat ? 3 : 4;
    trace.skillRate = typical ? 2 : combat ? 3 : 4;
    std::mt19937 rng(seed);
    auto periodic = [&](size_t count, int64_t period) {
        for (size_t i = 0; i < count; ++i) {
            trace.initial.push_back(trace.synchronized ? period : 1 + rng() % period);
            trace.repeatDelay.push_back(period); trace.repeats.push_back(UINT32_MAX);
        }
    };
    periodic(players, 25);   // active affects, one second
    periodic(players * trace.dotPercent /100, 3); // preserved poisoned-PC special case: three PULSES
    periodic(players - players * trace.dotPercent /100, 75); // ordinary PC recovery, three seconds
    periodic(players, 3000); // periodic save,120 seconds
    periodic(players, 1500); // descriptor ping,60 seconds
    periodic(players * trace.petPercent / 100, 6); // actual pet callback period
    periodic(players * trace.dotPercent / 100, 75); // poison
    periodic(players * trace.dotPercent / 100, 75); // fire
    const size_t questBegin = trace.initial.size();
    trace.questSlots = players * trace.questPerPlayer;
    for (size_t i = 0; i < trace.questSlots; ++i)
        periodic(1, trace.synchronized ? 750 + (i % trace.questPerPlayer) * 250 : 750 + rng() % 1501);
    trace.persistent = trace.initial.size();
    trace.skillPool = players * 4;
    for (size_t i = 0; i < trace.skillPool; ++i) {
        trace.initial.push_back(-1); // fixed recycled IDs, not initially live
        trace.repeatDelay.push_back(2);
        trace.repeats.push_back(i % 4 == 0 ? 2 : 1); // bounded command/hit repeat
    }
    trace.count = trace.initial.size();
    std::vector<uint32_t> phase(players), serial(players);
    for (auto& value : phase) value = trace.synchronized ? 0 : rng() % 25;
    constexpr int64_t horizon = 1500; //60 simulated seconds at25 Hz
    for (int64_t pulse = 1; pulse <= horizon; ++pulse) {
        trace.pulses.push_back(pulse);
        for (size_t player = 0; player < players; ++player) {
            if ((pulse * trace.skillRate + phase[player]) / 25 != ((pulse - 1) * trace.skillRate + phase[player]) / 25) {
                const auto id = uint32_t(trace.persistent + player * 4 + (serial[player]++ % 4));
                const auto delay = int64_t(1 + rng() % 12);
                trace.actions.push_back({pulse, id, Operation::Schedule, delay});
                // Target loss/interruption is an explicit modeling assumption.
                if (rng() % 10 == 0 && pulse + delay / 2 <= horizon)
                    trace.actions.push_back({pulse + delay / 2, id, Operation::Cancel, 0});
            }
            // One personal quest reset per player per ten seconds, staggered.
            if ((pulse + phase[player] * 10) % 250 == 0) {
                const auto id = uint32_t(questBegin + player * trace.questPerPlayer + (pulse / 250) % trace.questPerPlayer);
                trace.actions.push_back({pulse, id, Operation::Reset, int64_t(750 + rng() % 1501)});
            }
        }
    }
    std::stable_sort(trace.actions.begin(), trace.actions.end(), [](const Action& a, const Action& b) { return a.pulse < b.pulse; });
    return trace;
}
Trace MakeTrace(std::string name, size_t count, std::string distribution, uint32_t seed) {
    if (distribution.starts_with("mixed_")) return MakeMixedTrace(std::move(name), count, std::move(distribution), seed);
    Trace trace{std::move(name), std::move(distribution), count, seed};
    std::mt19937 rng(seed);
    trace.initial.resize(count); trace.repeatDelay.resize(count); trace.repeats.resize(count, 1);
    for (size_t id = 0; id < count; ++id) {
        if (trace.distribution == "sparse") trace.initial[id] = 250 + rng() % 14750;
        else if (trace.distribution == "sync") trace.initial[id] = 75;
        else if (trace.distribution == "jump") trace.initial[id] = 1 + rng() % 1000000000;
        else trace.initial[id] = 1 + rng() % 250;
        if (trace.distribution == "churn" && id % 4 == 0) {
            trace.repeats[id] = 4; trace.repeatDelay[id] = 1 + rng() % 75;
        }
    }
    if (trace.distribution == "churn") {
        for (size_t action = 0; action < count * 2; ++action)
            trace.actions.push_back({1 + int64_t(rng() % 100), uint32_t(rng() % count),
                action % 3 == 0 ? Operation::Cancel : Operation::Reset, 1 + int64_t(rng() % 250)});
        std::stable_sort(trace.actions.begin(), trace.actions.end(), [](const Action& a, const Action& b) { return a.pulse < b.pulse; });
    }
    if (trace.distribution == "jump") trace.pulses = {1,25,250,65535,65536,1000000,1000000000,1000000025};
    else {
        const int64_t through = trace.distribution == "sparse" ? 15000 : trace.distribution == "churn" ? 750 : 250;
        for (int64_t pulse = 1; pulse <= through; ++pulse) trace.pulses.push_back(pulse);
    }
    return trace;
}
struct Recorder {
    const Trace& trace;
    std::vector<uint32_t> calls;
    std::vector<uint32_t> generations;
    std::vector<uint8_t> active;
    uint64_t count{}, checksum{1469598103934665603ull};
    size_t live{}, peakLive{}, published{}, canceled{}, reset{};
    int64_t pulse{};
    explicit Recorder(const Trace& source) : trace(source), calls(source.count), generations(source.count), active(source.count) {}
    void Arm(uint32_t id) {
        Require(!active[id], "active pool ID reused without cancellation");
        active[id] = true; calls[id] = 0; ++generations[id];
        ++live; ++published; peakLive = std::max(peakLive, live);
    }
    void Cancel(uint32_t id) { Require(active[id] != 0, "inactive cancellation recorded"); active[id] = false; --live; ++canceled; }
    int64_t Fire(uint32_t id, uint32_t generation) {
        Require(id < calls.size() && active[id] && generations[id] == generation, "inactive or stale recycled-ID callback dispatched");
        const auto ordinal = ++calls[id]; ++count;
        for (auto value : {uint64_t(id), uint64_t(pulse), uint64_t(ordinal)}) { checksum ^= value; checksum *= 1099511628211ull; }
        if (trace.mixed) { checksum ^= generations[id]; checksum *= 1099511628211ull; }
        if (ordinal < trace.repeats[id]) return trace.repeatDelay[id];
        active[id] = false; --live; return 0;
    }
};
struct Expected { uint64_t count{}, checksum{}; size_t remaining{}, peak{}, published{}, canceled{}, reset{}; };
Expected Reference(const Trace& trace) {
    // Independent ordered-map oracle, never timed. Each reschedule changes tie
    // order. Cancel/reset erase exact prior entries instead of retaining stales.
    Recorder record(trace);
    using Key = std::pair<int64_t, uint64_t>;
    std::map<Key, uint32_t> queue;
    std::vector<Key> keys(trace.count);
    uint64_t order{};
    for (uint32_t id = 0; id < trace.count; ++id) if (trace.initial[id] >= 0) {
        record.Arm(id); keys[id] = {trace.initial[id], order++}; queue.emplace(keys[id], id);
    }
    size_t action{};
    for (auto pulse : trace.pulses) {
        record.pulse = pulse;
        while (action < trace.actions.size() && trace.actions[action].pulse <= pulse) {
            const auto& change = trace.actions[action++];
            if (change.operation == Operation::Schedule) {
                if (record.active[change.id]) { queue.erase(keys[change.id]); record.Cancel(change.id); }
                record.Arm(change.id);
                keys[change.id] = {pulse + change.delay, order++}; queue.emplace(keys[change.id], change.id);
            } else if (record.active[change.id]) {
                queue.erase(keys[change.id]);
                if (change.operation == Operation::Cancel) record.Cancel(change.id);
                else { ++record.reset; keys[change.id] = {pulse + change.delay, order++}; queue.emplace(keys[change.id], change.id); }
            }
        }
        while (!queue.empty() && queue.begin()->first.first <= pulse) {
            const auto id = queue.begin()->second; queue.erase(queue.begin());
            if (const auto delay = record.Fire(id, record.generations[id]); delay > 0) {
                keys[id] = {pulse + delay, order++}; queue.emplace(keys[id], id);
            }
        }
    }
    Require(trace.mixed || queue.empty(), "reference trace did not drain");
    return {record.count, record.checksum, record.live, record.peakLive, record.published, record.canceled, record.reset};
}
struct LegacyAdapter {
    explicit LegacyAdapter(Recorder& record) : record_(record) { timer_benchmark_legacy::Init(record.trace.count); }
    ~LegacyAdapter() { timer_benchmark_legacy::Clear(); }
    void Schedule(uint32_t id, int64_t due) {
        timer_benchmark_legacy::SetPulse(static_cast<int32_t>(record_.pulse));
        timer_benchmark_legacy::Schedule(id, record_.generations[id], static_cast<int32_t>(due-record_.pulse), &Fire, &record_);
    }
    void Cancel(uint32_t id) { timer_benchmark_legacy::Cancel(id); }
    void Reset(uint32_t id, int64_t delay) { timer_benchmark_legacy::Reset(id, static_cast<int32_t>(delay), static_cast<int32_t>(record_.pulse)); }
    void Update(int64_t pulse) { timer_benchmark_legacy::Update(static_cast<int32_t>(pulse)); }
    size_t Pending() const { return timer_benchmark_legacy::Pending(); }
    static size_t InlineBytes() { return sizeof(LegacyAdapter) + timer_benchmark_legacy::InlineBytes(); }
private:
    static int64_t Fire(uint32_t id, uint32_t generation, void* context) { return static_cast<Recorder*>(context)->Fire(id, generation); }
    Recorder& record_;
};
template<class Runtime> struct EcsAdapter {
    explicit EcsAdapter(Recorder& record) : record_(record), handles_(record.trace.count),
        callback_([&record](Handle, const Payload& payload) { return record.Fire(payload.kind, static_cast<uint32_t>(payload.values[0])); }) {}
    void Schedule(uint32_t id, int64_t due) {
        Payload payload; payload.kind = id; payload.values[0] = record_.generations[id];
        handles_[id] = runtime_.Schedule(std::move(payload), due, callback_);
    }
    void Cancel(uint32_t id) { runtime_.Cancel(handles_[id]); }
    void Reset(uint32_t id, int64_t delay) { runtime_.Reschedule(handles_[id], record_.pulse + delay); }
    void Update(int64_t pulse) { runtime_.Update(pulse, valid_); }
    size_t Pending() const { return runtime_.PendingDeadlines(); }
    static size_t InlineBytes() { return sizeof(EcsAdapter); }
private:
    Recorder& record_;
    Runtime runtime_;
    std::vector<Handle> handles_;
    ecs::activity::Runtime::Callback callback_;
    const ecs::activity::Runtime::Validate valid_ = [](const Payload&) { return true; };
};
struct ServiceAdapter {
    explicit ServiceAdapter(Recorder& record) : record_(record), handles_(record.trace.count) {
        timer_benchmark_legacy::SetPulse(0);
        ecs::timers::Clear();
    }
    ~ServiceAdapter() { ecs::timers::Clear(); }
    void Schedule(uint32_t id, int64_t due) {
        timer_benchmark_legacy::SetPulse(static_cast<int32_t>(record_.pulse));
        auto data = ecs::timers::MakeData<Data>(id, record_);
        handles_[id] = ecs::timers::Schedule(&Fire, std::move(data), due-record_.pulse);
    }
    void Cancel(uint32_t id) { ecs::timers::Cancel(handles_[id]); }
    void Reset(uint32_t id, int64_t delay) {
        timer_benchmark_legacy::SetPulse(static_cast<int32_t>(record_.pulse));
        ecs::timers::Reschedule(handles_[id], delay);
    }
    void Update(int64_t pulse) {
        timer_benchmark_legacy::SetPulse(static_cast<int32_t>(pulse));
        ecs::timers::Update(pulse);
    }
    size_t Pending() const { return static_cast<size_t>(ecs::timers::Count()); }
    static size_t InlineBytes() { return sizeof(ServiceAdapter); }
private:
    struct Data : ecs::timers::Data {
        uint32_t id, generation; Recorder* record;
        Data(uint32_t index, Recorder& state) : id(index), generation(state.generations[index]), record(&state) {}
    };
    static int32_t Fire(ecs::timers::Context context, int32_t) {
        const auto* data = static_cast<Data*>(context.Info());
        return static_cast<int32_t>(data->record->Fire(data->id, data->generation));
    }
    Recorder& record_;
    std::vector<ecs::timers::Handle> handles_;
};
struct Result {
    double construct{}, mutation{}, dispatch{}, teardown{}, total{}, maximumTick{}, maximumWork{};
    std::array<double,3> updateQuantiles{}, workQuantiles{};
    uint64_t callbacks{}, checksum{};
    size_t peakBytes{}, allocatedBytes{}, allocations{}, peakPending{}, inlineBytes{};
    size_t peakLive{}, remaining{}, published{}, canceled{}, reset{};
};
template<class Adapter> Result Run(const Trace& trace, Expected expected) {
    Result result;
    result.inlineBytes = Adapter::InlineBytes();
    // Sample buffers belong to the measuring harness, outside both timing and
    // allocation accounting. Each Update is timed once in every adapter.
    std::vector<double> updateSamples, workSamples;
    updateSamples.reserve(trace.pulses.size()); workSamples.reserve(trace.pulses.size());
    allocation_probe::enabled = true;
    const auto start = Clock::now();
    {
        Recorder record(trace);
        {
            Adapter adapter(record);
            for (uint32_t id = 0; id < trace.count; ++id) if (trace.initial[id] >= 0) {
                record.Arm(id); adapter.Schedule(id, trace.initial[id]);
            }
            const auto constructed = Clock::now(); result.construct = Ms(start, constructed);
            result.peakPending = adapter.Pending();
            size_t action{};
            for (auto pulse : trace.pulses) {
                record.pulse = pulse;
                const auto beforeChanges = Clock::now();
                while (action < trace.actions.size() && trace.actions[action].pulse <= pulse) {
                    const auto& change = trace.actions[action++];
                    if (change.operation == Operation::Schedule) {
                        if (record.active[change.id]) { adapter.Cancel(change.id); record.Cancel(change.id); }
                        record.Arm(change.id); adapter.Schedule(change.id, pulse + change.delay);
                    } else if (record.active[change.id]) {
                        if (change.operation == Operation::Cancel) { adapter.Cancel(change.id); record.Cancel(change.id); }
                        else { adapter.Reset(change.id, change.delay); ++record.reset; }
                    }
                }
                const auto changed = Clock::now(); result.mutation += Ms(beforeChanges, changed);
                adapter.Update(pulse);
                const auto dispatched = Clock::now();
                const double tick = Ms(changed, dispatched);
                const double work = Ms(beforeChanges, dispatched);
                result.dispatch += tick; result.maximumTick = std::max(result.maximumTick, tick);
                result.maximumWork = std::max(result.maximumWork, work);
                updateSamples.push_back(tick); workSamples.push_back(work);
                result.peakPending = std::max(result.peakPending, adapter.Pending());
            }
            Require(record.count == expected.count && record.checksum == expected.checksum, "callback count/order/pulse checksum differs from reference");
            Require(record.live == expected.remaining && record.peakLive == expected.peak &&
                record.published == expected.published && record.canceled == expected.canceled && record.reset == expected.reset,
                "live ownership/publication/cancel/reset counters diverged");
            result.callbacks = record.count; result.checksum = record.checksum;
            result.peakLive = record.peakLive; result.remaining = record.live;
            result.published = record.published; result.canceled = record.canceled; result.reset = record.reset;
        }
        result.teardown = Ms(start, Clock::now()) - result.construct - result.mutation - result.dispatch;
    }
    result.total = Ms(start, Clock::now());
    allocation_probe::enabled = false;
    result.peakBytes = allocation_probe::peak; result.allocatedBytes = allocation_probe::total; result.allocations = allocation_probe::count;
    std::sort(updateSamples.begin(), updateSamples.end()); std::sort(workSamples.begin(), workSamples.end());
    for (size_t i = 0; const auto fraction : {.50, .95, .99}) {
        const auto rank = std::max<size_t>(1, static_cast<size_t>(std::ceil(fraction * updateSamples.size()))) - 1;
        result.updateQuantiles[i] = updateSamples[rank]; result.workQuantiles[i++] = workSamples[rank];
    }
    return result;
}

template<class Runtime> void ValidateSemantics() {
    const ecs::activity::Runtime::Validate yes = [](const Payload&) { return true; };
    Runtime runtime, foreign;
    std::vector<uint32_t> seen;
    auto data = [](uint32_t id) { Payload p; p.kind = id; return p; };
    const auto first = runtime.Schedule(data(1), 256, [&](Handle, const Payload& p) { seen.push_back(p.kind); return int64_t{}; });
    const auto canceled = runtime.Schedule(data(2), 256, [&](Handle, const Payload& p) { seen.push_back(p.kind); return int64_t{}; });
    const auto reset = runtime.Schedule(data(3), 255, [&](Handle, const Payload& p) { seen.push_back(p.kind); return int64_t{}; });
    Require(!foreign.Valid(first) && runtime.Cancel(canceled) && !runtime.Cancel(canceled), "world/generation cancellation");
    Require(runtime.Reschedule(reset, 256), "external reschedule");
    runtime.Update(255, yes); Require(seen.empty(), "early cascade dispatch");
    runtime.Update(256, yes); Require(seen == std::vector<uint32_t>{1,3}, "cascade tie order");
    Require(!runtime.Valid(first), "terminal task retained");
    Handle successor;
    runtime.Schedule(data(4), 65536, [&](Handle h, const Payload& p) {
        seen.push_back(p.kind); runtime.Cancel(h);
        successor = runtime.Schedule(data(5), 65535, [&](Handle, const Payload& q) { seen.push_back(q.kind); return int64_t{}; });
        runtime.Update(70000, yes); return int64_t{1};
    });
    runtime.Update(65536, yes); Require(seen.back() == 4 && runtime.Valid(successor), "callback publication/reentrant phase");
    runtime.Update(65536, yes); Require(seen.back() == 5 && !runtime.Valid(successor), "deferred overdue successor");
    int repeats{};
    runtime.Schedule(data(6), 65537, [&](Handle, const Payload&) { return ++repeats < 2 ? int64_t{25} : int64_t{}; });
    runtime.Update(1000000000, yes); Require(repeats == 1, "long jump catchup burst");
    runtime.Update(1000000024, yes); Require(repeats == 1, "repeat lost current-pulse anchor");
    runtime.Update(1000000025, yes); Require(repeats == 2, "repeat deadline missing");
    Handle explicitReset;
    int calls{};
    explicitReset = runtime.Schedule(data(7), 1000000026, [&](Handle h, const Payload&) {
        if (++calls == 1) { runtime.Reschedule(h, 1000000030); return int64_t{}; }
        return int64_t{};
    });
    runtime.Update(1000000026, yes); Require(runtime.Valid(explicitReset), "explicit reset lost to zero return");
    runtime.Update(1000000030, yes); Require(calls == 2 && !runtime.Valid(explicitReset), "explicit reset phase");
    auto throwing = runtime.Schedule(data(8), 1000000040, [](Handle, const Payload&) -> int64_t { throw std::runtime_error("expected callback exception"); });
    auto after = runtime.Schedule(data(9), 1000000040, [&](Handle, const Payload&) { seen.push_back(9); return int64_t{}; });
    bool caught{};
    try { runtime.Update(1000000040, yes); } catch (const std::runtime_error&) { caught = true; }
    Require(caught && !runtime.Valid(throwing) && runtime.Valid(after), "exception cleanup/unvisited entry loss");
    runtime.Update(1000000040, yes); Require(seen.back() == 9, "exception remainder was lost");
    Handle wrappedSuccessor;
    runtime.Schedule(data(10), 1000000041, [&](Handle old, const Payload&) {
        runtime.Cancel(old);
        for (size_t attempt = 0; attempt < 10000; ++attempt) {
            const auto fresh = runtime.Schedule(data(11), 1000000050, [&](Handle, const Payload& p) { seen.push_back(p.kind); return int64_t{}; });
            if (fresh == old) {
                wrappedSuccessor = fresh;
                runtime.Reschedule(fresh, 1000000051);
                break;
            }
            runtime.Cancel(fresh);
        }
        Require(bool(wrappedSuccessor), "finite task generation did not wrap");
        return int64_t{};
    });
    runtime.Update(1000000041, yes);
    Require(runtime.Valid(wrappedSuccessor), "old callback erased a wrapped/rescheduled successor");
    runtime.Update(1000000050, yes); Require(seen.back() == 9, "wrapped successor inherited stale deadline");
    runtime.Update(1000000051, yes); Require(seen.back() == 11, "wrapped successor deadline lost");
    const std::array<int64_t, 9> boundaries{(int64_t{1}<<32)-1,int64_t{1}<<32,(int64_t{1}<<40)+3,(int64_t{1}<<48)-1,int64_t{1}<<48,(int64_t{1}<<56)-1,int64_t{1}<<56,INT64_MAX-1,INT64_MAX};
    for (size_t id = 0; id < boundaries.size(); ++id)
        runtime.Schedule(data(uint32_t(100+id)), boundaries[id], [&](Handle, const Payload& p) { seen.push_back(p.kind); return int64_t{}; });
    for (size_t id = 0; id < boundaries.size(); ++id) {
        runtime.Update(boundaries[id]-1, yes); Require(seen.back() == (id ? 99+id : 11), "64bit wheel boundary early");
        runtime.Update(boundaries[id], yes); Require(seen.back() == 100+id, "64bit wheel boundary missing");
    }
    runtime.Clear(); Require(runtime.Size() == 0 && runtime.PendingDeadlines() == 0, "clear left tasks or entries");
    runtime.Schedule(data(900), INT64_MAX, [](Handle, const Payload&) { return int64_t{}; });
    runtime.Update(INT64_MAX, [](const Payload&) { return false; }); Require(runtime.Size() == 0, "validation rejection retained task");
}
void SelfTest() {
    ValidateSemantics<ecs::activity::Runtime>(); ValidateSemantics<WheelRuntime>();
    for (uint32_t seed = 1; seed <= 30; ++seed)
        for (const auto distribution : {"sparse", "dense", "sync", "churn", "jump"}) {
            const auto trace = MakeTrace("validation", 16 + seed * 11, distribution, seed);
            const auto expected = Reference(trace);
            Run<EcsAdapter<ecs::activity::Runtime>>(trace, expected);
            Run<EcsAdapter<WheelRuntime>>(trace, expected);
            Run<LegacyAdapter>(trace, expected);
            Run<ServiceAdapter>(trace, expected);
        }
    for (uint32_t seed = 1; seed <= 3; ++seed)
        for (const auto distribution : {"mixed_typical", "mixed_combat", "mixed_heavy", "mixed_heavy_sync"}) {
            const auto trace = MakeTrace("mixed_validation", 30, distribution, seed);
            const auto expected = Reference(trace);
            Run<EcsAdapter<ecs::activity::Runtime>>(trace, expected); Run<EcsAdapter<WheelRuntime>>(trace, expected);
            Run<LegacyAdapter>(trace, expected); Run<ServiceAdapter>(trace, expected);
        }
    std::cout << "TIMER_SCHEDULER_VALIDATION_PASSED seeded_traces=162 engines=4 semantic_runtime_cases=2 mixed_id_recycling=1\n";
}
}
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--selftest") { SelfTest(); return 0; }
        Require(argc == 6, "usage: TimerSchedulerBenchmark engine name count distribution seed");
        const std::string engine = argv[1];
        const auto trace = MakeTrace(argv[2], std::stoull(argv[3]), argv[4], static_cast<uint32_t>(std::stoul(argv[5])));
        const auto expected = Reference(trace);
        Result result;
        if (engine == "legacy_sorted_vector") result = Run<LegacyAdapter>(trace, expected);
        else if (engine == "ecs_heap") result = Run<EcsAdapter<ecs::activity::Runtime>>(trace, expected);
        else if (engine == "ecs_wheel") result = Run<EcsAdapter<WheelRuntime>>(trace, expected);
        else if (engine == "service") {
#ifdef TIMER_BENCH_SERVICE_WHEEL
            throw std::runtime_error("service requires the actual heap service binary");
#else
            result = Run<ServiceAdapter>(trace, expected);
#endif
        }
        else if (engine == "service_wheel") {
#ifdef TIMER_BENCH_SERVICE_WHEEL
            result = Run<ServiceAdapter>(trace, expected);
#else
            throw std::runtime_error("service_wheel requires the generated backend-substitution binary");
#endif
        }
        else throw std::runtime_error("unknown engine");
        std::cout << std::setprecision(12) << "{\"engine\":\"" << engine << "\",\"case\":\"" << trace.name
            << "\",\"timers\":" << trace.count << ",\"distribution\":\"" << trace.distribution << "\",\"seed\":" << trace.seed
            << ",\"players\":" << trace.players << ",\"persistent_timers\":" << trace.persistent << ",\"recycled_skill_pool\":" << trace.skillPool
            << ",\"quest_slots\":" << trace.questSlots << ",\"skill_timers_per_player_second\":" << trace.skillRate
            << ",\"pet_percent\":" << trace.petPercent << ",\"each_dot_percent\":" << trace.dotPercent
            << ",\"horizon_pulses\":" << trace.pulses.back() << ",\"update_calls\":" << trace.pulses.size()
            << ",\"construct_ms\":" << result.construct << ",\"mutation_ms\":" << result.mutation
            << ",\"dispatch_ms\":" << result.dispatch << ",\"teardown_and_loop_ms\":" << result.teardown
            << ",\"total_ms\":" << result.total << ",\"maximum_tick_ms\":" << result.maximumTick
            << ",\"update_p50_ms\":" << result.updateQuantiles[0] << ",\"update_p95_ms\":" << result.updateQuantiles[1] << ",\"update_p99_ms\":" << result.updateQuantiles[2]
            << ",\"pulse_work_p50_ms\":" << result.workQuantiles[0] << ",\"pulse_work_p95_ms\":" << result.workQuantiles[1] << ",\"pulse_work_p99_ms\":" << result.workQuantiles[2]
            << ",\"maximum_pulse_work_ms\":" << result.maximumWork << ",\"steady_work_ms\":" << result.mutation + result.dispatch
            << ",\"peak_live_timers\":" << result.peakLive << ",\"live_at_end\":" << result.remaining
            << ",\"api_schedule_calls\":" << result.published << ",\"api_cancel_calls\":" << result.canceled << ",\"api_reset_calls\":" << result.reset
            << ",\"callbacks\":" << result.callbacks << ",\"checksum\":\"" << result.checksum
            << "\",\"peak_requested_bytes\":" << result.peakBytes << ",\"allocated_bytes\":" << result.allocatedBytes
            << ",\"inline_storage_bytes\":" << result.inlineBytes << ",\"peak_requested_plus_inline_bytes\":" << result.peakBytes + result.inlineBytes
            << ",\"allocation_count\":" << result.allocations << ",\"peak_pending\":" << result.peakPending
            << ",\"memory_probe\":"
#ifdef TIMER_BENCH_MEMORY
            << "true"
#else
            << "false"
#endif
            << "}\n";
        return 0;
    } catch (const std::exception& exception) { std::cerr << "TIMER_BENCHMARK_FAILED: " << exception.what() << '\n'; return 1; }
}
