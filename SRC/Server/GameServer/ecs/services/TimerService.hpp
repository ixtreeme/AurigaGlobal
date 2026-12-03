#pragma once
#include "../map/MapActivityHandle.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace ecs::timers {
struct Data { virtual ~Data() = default; };
struct Handle {
    activity::Handle task;
    uint64_t serial{};
    Handle() = default;
    Handle(std::nullptr_t) {}
    Handle(activity::Handle value, uint64_t stamp) : task(value), serial(stamp) {}
    explicit operator bool() const { return bool(task) && serial != 0; }
    void reset() { *this = {}; }
    bool operator==(const Handle&) const = default;
};
// The callback borrows its payload from a copied ECS handler lease. Cancel or
// Clear may retire the task during dispatch without invalidating this payload.
// A context is not retained by any timer owner; owners store only Handle values.
struct Context {
    Handle handle;
    Data* data{};
    Data* Info() const { return data; }
    operator Handle() const { return handle; }
    explicit operator bool() const { return bool(handle); }
    bool operator==(Handle other) const { return handle==other; }
};
using Callback = int32_t (*)(Context, int32_t);
template<class T, class... Args> std::unique_ptr<T> MakeData(Args&&... args) {
    static_assert(std::is_base_of_v<Data, T>);
    return std::make_unique<T>(std::forward<Args>(args)...);
}
Handle Schedule(Callback callback, std::unique_ptr<Data> data, int64_t delay);
bool Valid(Handle handle);
bool Cancel(Handle& handle);
bool Cancel(Handle* handle);
bool Cancel(Context* context);
bool Reschedule(Handle handle, int64_t delay);
int64_t Remaining(Handle handle);
int64_t Elapsed(Handle handle);
int Update(int64_t pulse);
void Clear();
int Count();
int64_t Pulse();
}
