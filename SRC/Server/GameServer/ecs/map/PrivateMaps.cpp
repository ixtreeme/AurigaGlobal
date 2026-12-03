#include "PrivateMaps.hpp"
#include "MapLifecycle.hpp"
#include "SectorQueries.hpp"

namespace ecs::map {
int Instances::Capacity(int32_t sourceIndex, bool testServer) {
    return sourceIndex >= 107 && sourceIndex <= 109 ? (testServer ? 1 : 51) : 10000;
}
void Instances::Notify(InstanceEvent event, PublishedMap map) const noexcept {
    if (events_.notify) events_.notify(events_.context, event, map);
}
PublishedMap Instances::Create(MapHandle source) {
    runtime_.RequireOwner(); queries::RequireMutable();
    const auto snapshot = runtime_.Capture(source);
    if (!snapshot.map || snapshot.identity.index >= 10000) return {};
    const auto instance = bootstrap_.Clone(source, Capacity(snapshot.identity.index, options_.testServer));
    if (!instance) return {};
    Notify(InstanceEvent::Created, instance);
    return Current(instance.map) ? instance : PublishedMap{};
}
bool Instances::Current(MapHandle instance) const {
    const auto snapshot = runtime_.Capture(instance);
    return snapshot.map && snapshot.templateMap && snapshot.identity.index >= 10000 && snapshot.lifecycle.phase == Phase::Active;
}
bool Instances::Retire(MapHandle instance) {
    runtime_.RequireOwner(); queries::RequireMutable();
    const auto snapshot = runtime_.Capture(instance);
    if (!snapshot.map || !snapshot.templateMap || snapshot.identity.index < 10000 ||
        !lifecycle::Drain(runtime_, membership_, instance)) return false;
    const PublishedMap retiring{instance, snapshot.identity.index};
    Notify(InstanceEvent::Drained, retiring);
    if (!bootstrap_.Retire(instance, options_.recycleIndices)) return false;
    Notify(InstanceEvent::Retired, retiring);
    return true;
}
}
