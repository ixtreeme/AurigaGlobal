#pragma once
#include "../ecs/services/MapRoutingService.hpp"
#include <common/tables.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

namespace ecs::map_routing {
struct Announcement {
    int32_t index{};
    std::array<char, MAX_HOST_LENGTH + 1> host{};
    uint16_t port{};
    uint8_t channel{};
};

// This is the existing native Database payload, including its feature-selected
// TMapLocation layout. Copy each record rather than borrowing unaligned fields.
// Validate the complete frame before registering even its first route.
inline std::optional<std::vector<Announcement>> DecodeAnnouncements(std::span<const std::byte> payload)
{
    if (payload.empty()) return std::nullopt;
    const auto count = std::to_integer<uint8_t>(payload.front());
    if (payload.size() != sizeof(uint8_t) + size_t(count) * sizeof(TMapLocation)) return std::nullopt;
    std::vector<Announcement> result;
    for (size_t row = 0; row < count; ++row) {
        TMapLocation location{};
        std::memcpy(&location, payload.data() + sizeof(uint8_t) + row * sizeof(TMapLocation), sizeof(location));
        size_t maps{};
        for (; maps < MAP_ALLOW_LIMIT && location.alMaps[maps]; ++maps)
            if (!map::routes::Runtime::ValidIndex(location.alMaps[maps])) return std::nullopt;
        // Empty/auth peers legitimately announce no maps and need no endpoint.
        // Fields after the first zero map sentinel have never been consumed.
        if (!maps) continue;
        if (!ParseEndpoint(location.szHost, location.wPort)) return std::nullopt;
        for (size_t i = 0; i < maps; ++i) {
            Announcement value;
            value.index = location.alMaps[i]; value.port = location.wPort;
            std::memcpy(value.host.data(), location.szHost, value.host.size());
#ifdef ENABLE_GENERAL_CH
            value.channel = location.bChannel;
#endif
            result.push_back(value);
        }
    }
    return result;
}

inline bool RegisterAnnouncements(std::span<const std::byte> payload)
{
    const auto decoded = DecodeAnnouncements(payload);
    if (!decoded) return false;
    for (const auto& value : *decoded)
        if (!Register(value.index, value.host.data(), value.port, value.channel)) return false;
    return true;
}
}
