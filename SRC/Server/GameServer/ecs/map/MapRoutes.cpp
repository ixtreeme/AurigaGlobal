#include "MapRoutes.hpp"
#include "SectorQueries.hpp"
#include <stdexcept>

namespace ecs::map::routes {
Runtime::Runtime(Mode mode) : owner_(std::this_thread::get_id()), mode_(mode) {
    if (mode != Mode::GeneralChannels && mode != Mode::SingleChannel)
        throw std::invalid_argument("invalid map routing policy");
}
void Runtime::Owner() const {
    if (owner_ != std::this_thread::get_id())
        throw std::logic_error("map routes accessed outside owner thread");
}
void Runtime::Mutable() const { Owner(); queries::RequireMutable(); }
uint8_t Runtime::Channel(uint8_t channel) const { return mode_ == Mode::SingleChannel ? 0 : channel; }
uint64_t Runtime::Key(uint8_t channel, int32_t index) {
    return (uint64_t(channel) << 32) | uint32_t(index);
}
std::optional<Endpoint> Runtime::Exact(uint8_t channel, int32_t index) const {
    const auto found = index_.find(Key(channel, index));
    if (found == index_.end() || !registry_.valid(found->second) ||
        !registry_.all_of<RouteKey, Endpoint>(found->second)) return std::nullopt;
    const auto& key = registry_.get<RouteKey>(found->second);
    if (key.channel != channel || key.index != index) return std::nullopt;
    return registry_.get<Endpoint>(found->second);
}
Registration Runtime::Insert(int32_t index, Endpoint endpoint, uint8_t channel) {
    Mutable();
    if (!ValidIndex(index) || !ValidEndpoint(endpoint)) return Registration::Invalid;
    channel = Channel(channel);
    if (Exact(channel, index)) return Registration::Existing;
    const auto key = Key(channel, index);
    const auto entity = registry_.create();
    try {
        registry_.emplace<RouteKey>(entity, channel, index);
        registry_.emplace<Endpoint>(entity, endpoint);
        const auto [found, inserted] = index_.emplace(key, entity);
        if (!inserted) {
            registry_.destroy(entity);
            return Registration::Existing;
        }
        return Registration::Inserted;
    } catch (...) {
        const auto found = index_.find(key);
        if (found != index_.end() && found->second == entity) index_.erase(found);
        if (registry_.valid(entity)) registry_.destroy(entity);
        throw;
    }
}
std::optional<Endpoint> Runtime::Resolve(uint8_t channel, int32_t index) const {
    Owner();
    if (!ValidIndex(index)) return std::nullopt;
    channel = Channel(channel);
    if (const auto endpoint = Exact(channel, index)) return endpoint;
    return mode_ == Mode::GeneralChannels && channel != 99 ? Exact(99, index) : std::nullopt;
}
size_t Runtime::Size() const { Owner(); return index_.size(); }
Mode Runtime::Policy() const { Owner(); return mode_; }
void Runtime::Clear() {
    Mutable();
    index_.clear();
    registry_.clear();
}
}
