#pragma once
#include "../../SRC/Server/GameServer/ecs/services/TimerService.hpp"
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <vector>

// Controlled external scheduler for domain fixtures. The real ECS backend has
// its own production-path suite; this retains callback data after cancellation
// only so fixtures can deliberately invoke stale work and verify domain fences.
namespace timer_test {
struct Entry {
    ecs::timers::Handle handle;
    ecs::timers::Callback callback{};
    std::shared_ptr<ecs::timers::Data> data;
    int64_t delay{};
    bool cancelled{};
};
class Harness {
public:
    uint64_t next{1};
    int64_t pulse{};
    std::map<uint64_t,std::shared_ptr<Entry>> entries;
    std::function<bool(ecs::timers::Callback,const ecs::timers::Data*,int64_t)> beforeSchedule;
    std::function<void(ecs::timers::Handle)> afterSchedule;
    std::function<void(ecs::timers::Handle)> onCancel;
    std::shared_ptr<Entry> Find(ecs::timers::Handle value) const {
        const auto found=entries.find(value.serial);
        return found!=entries.end()&&found->second->handle==value?found->second:nullptr;
    }
    ecs::timers::Handle Schedule(ecs::timers::Callback callback,std::unique_ptr<ecs::timers::Data> data,int64_t delay) {
        if(beforeSchedule&&!beforeSchedule(callback,data.get(),delay))return {};
        const auto serial=next++;
        ecs::timers::Handle handle{{static_cast<entt::entity>(serial),0x54455354},serial};
        auto entry=std::make_shared<Entry>();entry->handle=handle;entry->callback=callback;
        entry->data=std::move(data);entry->delay=std::max<int64_t>(1,delay);
        entries.emplace(serial,std::move(entry));
        if(afterSchedule)afterSchedule(handle);
        return handle;
    }
    bool Valid(ecs::timers::Handle handle) const { const auto entry=Find(handle);return entry&&!entry->cancelled; }
    bool Cancel(ecs::timers::Handle& handle) {
        const auto value=handle;handle={};const auto entry=Find(value);
        if(!entry||entry->cancelled)return false;
        entry->cancelled=true;if(onCancel)onCancel(value);return true;
    }
    int32_t Invoke(ecs::timers::Handle handle,int32_t elapsed=0) {
        const auto entry=Find(handle);
        return entry&&entry->callback?entry->callback({handle,entry->data.get()},elapsed):0;
    }
    ecs::timers::Data* Info(ecs::timers::Handle handle) const {const auto entry=Find(handle);return entry?entry->data.get():nullptr;}
    bool Reschedule(ecs::timers::Handle handle,int64_t delay) {auto entry=Find(handle);if(!entry||entry->cancelled)return false;entry->delay=std::max<int64_t>(1,delay);return true;}
    int Count() const {int n{};for(const auto& [id,entry]:entries)if(!entry->cancelled)++n;return n;}
    void Clear() {entries.clear();pulse=0;}
};
}
