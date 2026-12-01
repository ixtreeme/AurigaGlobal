#pragma once
#include "MapBootstrap.hpp"
#include "SectorMembership.hpp"

namespace ecs::map {
enum class InstanceEvent { Created, Drained, Retired };
struct InstanceOptions { bool testServer{}, recycleIndices{}; };
struct InstanceEvents {
    void* context{};
    void (*notify)(void*, InstanceEvent, PublishedMap) noexcept{};
};
class Instances {
public:
    Instances(Runtime& runtime, Membership& membership, MapAdapters adapters,
        InstanceOptions options = {}, InstanceEvents events = {})
        : runtime_(runtime), membership_(membership), bootstrap_(runtime, adapters), options_(options), events_(events) {}
    static int Capacity(int32_t sourceIndex, bool testServer);
    PublishedMap Create(MapHandle source);
    bool Current(MapHandle instance) const;
    bool Retire(MapHandle instance);
private:
    void Notify(InstanceEvent event, PublishedMap map) const noexcept;
    Runtime& runtime_;
    Membership& membership_;
    Bootstrap bootstrap_;
    InstanceOptions options_;
    InstanceEvents events_;
};
}
