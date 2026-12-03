#include "../../core/stdafx.h"
#include "TimerService.hpp"
#include "../map/MapActivityRuntime.hpp"
#include "../map/SectorQueries.hpp"
#include <algorithm>
#include <atomic>
#include <limits>
#include <stdexcept>

namespace ecs::timers {
namespace {
// Constant-initialized, trivially destructible storage remains readable from
// owner components destroyed after this translation unit's dynamic objects.
constinit std::atomic<bool> processStopped{false};
// Initialized on the process owner thread, before workers can call the API.
const auto ownerThread=std::this_thread::get_id();
auto tasks = std::make_shared<activity::Runtime>();
uint64_t nextSerial{1};
bool clearing{};
int* dispatchCount{};
// Declared after tasks: publish retirement before its last runtime/data lease
// is released, including when main exits without its ordinary explicit Clear.
struct ShutdownFence {
    ~ShutdownFence() { processStopped.store(true,std::memory_order_release); }
} shutdownFence;
bool Stopped() { return processStopped.load(std::memory_order_acquire); }
void Owner() {
    // Reject workers before reading a shared_ptr that Clear replaces on owner.
    if(std::this_thread::get_id()!=ownerThread)
        throw std::logic_error("timer service accessed outside its owner thread");
}
void Mutable() { Owner(); map::queries::RequireMutable(); }
int64_t Now() { return std::max<int64_t>(tasks->Pulse(), thecore_heart ? thecore_heart->pulse : 0); }
int64_t AddDelay(int64_t now, int64_t delay) {
    delay=std::max<int64_t>(1,delay);
    return now>std::numeric_limits<int64_t>::max()-delay ? std::numeric_limits<int64_t>::max() : now+delay;
}
bool Matches(Handle handle, const std::optional<activity::Payload>& payload) {
    return handle.serial && handle.serial<=uint64_t(std::numeric_limits<int64_t>::max()) && payload &&
        payload->values[5]==static_cast<int64_t>(handle.serial);
}
}
Handle Schedule(Callback callback, std::unique_ptr<Data> data, int64_t delay) {
    if(Stopped())return {};
    Mutable();
    const auto active=tasks;
    if(clearing || !callback || !data)return {};
    if(nextSerial>uint64_t(std::numeric_limits<int64_t>::max()))
        throw std::overflow_error("timer reservation serial exhausted");
    const auto serial=nextSerial++;
    activity::Payload payload;
    payload.values[0]=Now();
    payload.values[1]=AddDelay(payload.values[0],delay);
    payload.values[5]=static_cast<int64_t>(serial);
    std::shared_ptr<Data> lease{std::move(data)};
    // Keep the local data lease until Schedule has completely unwound too: a
    // failed node publication may otherwise invoke user destruction mid-node.
    const auto raw=active->Schedule(payload,payload.values[1],
        [callback,lease](activity::Handle task,const activity::Payload& value)->int64_t {
            const Handle handle{task,static_cast<uint64_t>(value.values[5])};
            if(!Valid(handle))return 0;
            if(dispatchCount)++*dispatchCount;
            const auto elapsed=std::clamp<int64_t>(tasks->Pulse()-value.values[0],0,INT32_MAX);
            const auto delay=callback({handle,lease.get()},static_cast<int32_t>(elapsed));
            const auto latest=tasks->Read(task);
            if(delay>0 && Matches(handle,latest) && latest->values==value.values) {
                auto values=value.values;
                values[0]=tasks->Pulse();values[1]=AddDelay(values[0],delay);
                tasks->SetValues(task,values);
            }
            return delay;
        });
    return {raw,serial};
}
bool Valid(Handle handle) { if(Stopped())return false;Owner(); return Matches(handle,tasks->Read(handle.task)); }
bool Cancel(Handle& handle) {
    if(Stopped()){handle={};return false;}
    Mutable();const auto active=tasks;const auto captured=handle;handle={};
    return Matches(captured,active->Read(captured.task)) && active->Cancel(captured.task);
}
bool Cancel(Handle* handle) { if(Stopped()){if(handle)handle->reset();return false;}Mutable();return handle?Cancel(*handle):false; }
bool Cancel(Context* context) { if(Stopped()){if(context)context->handle={};return false;}Mutable();return context?Cancel(context->handle):false; }
bool Reschedule(Handle handle,int64_t delay) {
    if(Stopped())return false;
    Mutable();const auto active=tasks;const auto payload=active->Read(handle.task);
    if(!Matches(handle,payload))return false;
    auto values=payload->values;values[0]=Now();values[1]=AddDelay(values[0],delay);
    // The heap push can allocate. Publish metadata only after a successful
    // deadline publication; best-effort kernel compaction cannot fail afterward.
    if(!active->Reschedule(handle.task,values[1]))return false;
    return active->SetValues(handle.task,values);
}
int64_t Remaining(Handle handle) {
    if(Stopped())return 0;
    Owner();const auto payload=tasks->Read(handle.task);
    return Matches(handle,payload)?std::max<int64_t>(0,payload->values[1]-Now()):0;
}
int64_t Elapsed(Handle handle) {
    if(Stopped())return 0;
    Owner();const auto payload=tasks->Read(handle.task);
    return Matches(handle,payload)?std::max<int64_t>(0,Now()-payload->values[0]):0;
}
int Update(int64_t pulse) {
    if(Stopped())return 0;
    Mutable();int count{};auto* prior=dispatchCount;dispatchCount=&count;
    struct Restore { int*& slot;int* prior;~Restore(){slot=prior;} } restore{dispatchCount,prior};
    // Clear may replace the active runtime from a callback. Keep its registry
    // alive until this dispatch unwinds; all new reservations use the new world.
    const auto active=tasks;
    active->Update(pulse,{});
    return count;
}
void Clear() {
    if(Stopped())return;
    Mutable();if(clearing)return;
    clearing=true;
    struct Restore { ~Restore(){clearing=false;} } restore;
    const auto active=tasks;
    active->Clear();
    tasks=std::make_shared<activity::Runtime>();
}
int Count() { if(Stopped())return 0;Owner();return static_cast<int>(std::min<size_t>(tasks->Size(),INT_MAX)); }
int64_t Pulse() { if(Stopped())return 0;Owner();return tasks->Pulse(); }
}
