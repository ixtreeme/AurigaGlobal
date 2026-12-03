#include "../../core/stdafx.h"
#include "MapRoutingService.hpp"
#include "MapWorld.hpp"
#include "../map/SectorQueries.hpp"
#include <Core/Logging.hpp>
#include <array>
#include <cstring>
#include <stdexcept>

namespace ecs::map_routing {
namespace {
MapWorld* World() {
    auto* world = MapWorld::instance_ptr();
    if (world) world->MapRuntime().RequireOwner();
    return world;
}
}

map::routes::Mode CompiledPolicy() noexcept {
#ifdef ENABLE_GENERAL_CH
    return map::routes::Mode::GeneralChannels;
#else
    return map::routes::Mode::SingleChannel;
#endif
}
std::optional<map::routes::Endpoint> ParseEndpoint(const char* host, uint16_t port) {
    if (!host || !port) return std::nullopt;
    size_t length{};
    while (length < 16 && host[length]) ++length;
    if (!length || length == 16) return std::nullopt;
    std::array<char, 16> bounded{};
    std::memcpy(bounded.data(), host, length);
    const map::routes::Endpoint endpoint{static_cast<uint32_t>(inet_addr(bounded.data())), port};
    return map::routes::Runtime::ValidEndpoint(endpoint) ? std::optional{endpoint} : std::nullopt;
}
map::routes::Runtime& CurrentDirectory() {
    if (!World()) throw std::logic_error("map world is required for map routing");
    static map::routes::Runtime directory{CompiledPolicy()};
    return directory;
}
bool Register(int32_t index, const char* host, uint16_t port, uint8_t channel) {
    if (!World()) return false;
    map::queries::RequireMutable();
    const auto endpoint = ParseEndpoint(host, port);
    if (!endpoint || !map::routes::Runtime::ValidIndex(index)) {
        LOG_ERROR("MapRouting: refused registration map={} channel={} port={}", index, channel, port);
        return false;
    }
    const auto result = CurrentDirectory().Insert(index, *endpoint, channel);
    LOG_TRACE("MapRouting::Register map={} host={} port={} channel={}", index, host, port, channel);
    if (index == 430)
        LOG_INFO("ECLIPSE_ROUTE_REGISTERED map={} host={} port={}", index, host, port);
    return result != map::routes::Registration::Invalid;
}
bool Resolve(uint8_t channel, int32_t index, uint32_t& address, uint16_t& port) {
    if (!World()) return false;
    const auto endpoint = CurrentDirectory().Resolve(channel, index);
    if (!endpoint) return false;
    address = endpoint->address;
    port = endpoint->port;
    return true;
}
bool ResolveAt(uint8_t channel, int32_t x, int32_t y, int32_t& index, uint32_t& address, uint16_t& port) {
    auto* world = World();
    if (!world) { index = 0; return false; }
    index = world->MapRuntime().Metadata().IndexAt(x, y);
    return Resolve(channel, index, address, port);
}
void Clear() {
    if (!World()) return;
    map::queries::RequireMutable();
    CurrentDirectory().Clear();
}
}
