#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/core/packet.h"
#include "../../SRC/Server/GameServer/world/MapAtlas.hpp"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ecs::map;
int checks{};
std::filesystem::path exportRoot;
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
void Export(const char* name, const std::vector<std::byte>& bytes) {
    if (exportRoot.empty()) return;
    std::filesystem::create_directories(exportRoot);
    std::ofstream file(exportRoot / name, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    Check(bool(file), "atlas fixture export failed");
}
template<class T> T Read(const std::vector<std::byte>& bytes, size_t offset = 0) {
    Check(offset + sizeof(T) <= bytes.size(), "truncated atlas frame"); T value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(T)); return value;
}
void Wire() {
    // Pinned Unity wire contract, independent of the catalog's in-memory layout.
    static_assert(sizeof(TPacketGCNPCPosition) == 5);
    static_assert(offsetof(TPacketGCNPCPosition, size) == 1 && offsetof(TPacketGCNPCPosition, count) == 3);
    static_assert(sizeof(TNPCPosition) == 13 && offsetof(TNPCPosition, x) == 5 && offsetof(TNPCPosition, y) == 9);
    std::vector<AtlasMarker> markers{{2, 0x12345678, "ignored in multi-name build", -101, 202, 60}, {3, 402, "boss", 303, -404, 120}};
    Check(EncodeNpcAtlas({}).empty(), "empty NPC atlas changed wire behavior");
    const auto bytes = EncodeNpcAtlas(markers);
    Export("npc.bin", bytes);
    const auto header = Read<TPacketGCNPCPosition>(bytes);
    Check(bytes.size() == 31 && header.header == HEADER_GC_NPC_POSITION && header.size == bytes.size() && header.count == 2, "NPC header differs");
    const auto a = Read<TNPCPosition>(bytes, 5), b = Read<TNPCPosition>(bytes, 18);
    Check(a.bType == 2 && a.name == 0x12345678 && a.x == -101 && a.y == 202 && b.bType == 3 && b.name == 402 && b.x == 303 && b.y == -404, "NPC row/order differs");
    Check(std::to_integer<unsigned>(bytes[6]) == 0x78 && std::to_integer<unsigned>(bytes[9]) == 0x12, "NPC name byte order differs");
    constexpr size_t limit = (UINT16_MAX - 5) / sizeof(TNPCPosition);
    markers.resize(limit); Check(EncodeNpcAtlas(markers).size() == 5 + limit * sizeof(TNPCPosition), "largest NPC frame rejected");
    markers.emplace_back(); bool rejected = false;
    try { EncodeNpcAtlas(markers); } catch (const std::length_error&) { rejected = true; }
    Check(rejected, "overflowing NPC frame accepted");
#ifdef ENABLE_ATLAS_BOSS
    static_assert(sizeof(TPacketGCBossPosition) == 5 && sizeof(TBossPosition) == 17);
    static_assert(offsetof(TBossPosition, lX) == 5 && offsetof(TBossPosition, lTime) == 13);
    auto empty = EncodeBossAtlas({}); const auto emptyHeader = Read<TPacketGCBossPosition>(empty);
    Export("boss-empty.bin", empty);
    Check(empty.size() == 5 && emptyHeader.bHeader == HEADER_GC_BOSS_POSITION && emptyHeader.wSize == 5 && emptyHeader.wCount == 0, "empty boss frame differs");
    markers.resize(2); const auto bosses = EncodeBossAtlas(markers);
    Export("boss.bin", bosses);
    const auto bossHeader = Read<TPacketGCBossPosition>(bosses);
    const auto boss = Read<TBossPosition>(bosses, 5);
    Check(bosses.size() == 39 && bossHeader.bHeader == HEADER_GC_BOSS_POSITION && bossHeader.wSize == 39 && bossHeader.wCount == 2, "boss header differs");
    Check(boss.bType == 2 && boss.szName == 0x12345678 && boss.lX == -101 && boss.lY == 202 && boss.lTime == 60, "boss row differs");
    markers.resize((UINT16_MAX - 5) / sizeof(TBossPosition) + 1); rejected = false;
    try { EncodeBossAtlas(markers); } catch (const std::length_error&) { rejected = true; }
    Check(rejected, "overflowing boss frame accepted");
#endif
}
}
int main(int argc, char** argv) {
    try { if (argc == 2) exportRoot = argv[1]; Wire(); std::cout << "MAP_ATLAS_PASSED checks=" << checks << '\n'; return 0; }
    catch (const std::exception& e) { std::cerr << "MAP_ATLAS_FAILED " << e.what() << '\n'; return 1; }
}
