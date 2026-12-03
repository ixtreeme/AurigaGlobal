#include "stdafx.h"
#include "MapAtlas.hpp"
#include "../core/packet.h"
#include <cstring>
#include <limits>
#include <stdexcept>

namespace ecs::map {
namespace {
template<class Header, class Row> std::vector<std::byte> Allocate(size_t count) {
    if (count > UINT16_MAX || count > (UINT16_MAX - sizeof(Header)) / sizeof(Row))
        throw std::length_error("atlas packet exceeds its wire-size limit");
    return std::vector<std::byte>(sizeof(Header) + count * sizeof(Row));
}
}
std::vector<std::byte> EncodeNpcAtlas(std::span<const AtlasMarker> markers) {
    if (markers.empty()) return {}; // NPC atlas historically sends no empty frame.
    auto packet = Allocate<TPacketGCNPCPosition, TNPCPosition>(markers.size());
    TPacketGCNPCPosition header{};
    header.header = HEADER_GC_NPC_POSITION;
    header.count = uint16_t(markers.size()); header.size = uint16_t(packet.size());
    std::memcpy(packet.data(), &header, sizeof(header));
    size_t offset = sizeof(header);
    for (const auto& marker : markers) {
        TNPCPosition row{}; row.bType = marker.type; row.x = marker.x; row.y = marker.y;
#ifdef ENABLE_MULTI_NAMES
        row.name = marker.nameId;
#else
        strlcpy(row.name, marker.name.c_str(), sizeof(row.name));
#endif
        std::memcpy(packet.data() + offset, &row, sizeof(row)); offset += sizeof(row);
    }
    return packet;
}
std::vector<std::byte> EncodeBossAtlas(std::span<const AtlasMarker> markers) {
#ifdef ENABLE_ATLAS_BOSS
    auto packet = Allocate<TPacketGCBossPosition, TBossPosition>(markers.size());
    TPacketGCBossPosition header{}; header.bHeader = HEADER_GC_BOSS_POSITION;
    header.wCount = uint16_t(markers.size()); header.wSize = uint16_t(packet.size());
    std::memcpy(packet.data(), &header, sizeof(header)); size_t offset = sizeof(header);
    for (const auto& marker : markers) {
        TBossPosition row{}; row.bType = marker.type; row.lX = marker.x; row.lY = marker.y; row.lTime = marker.time;
#ifdef ENABLE_MULTI_NAMES
        row.szName = marker.nameId;
#else
        strlcpy(row.szName, marker.name.c_str(), sizeof(row.szName));
#endif
        std::memcpy(packet.data() + offset, &row, sizeof(row)); offset += sizeof(row);
    }
    return packet;
#else
    return {};
#endif
}
}
