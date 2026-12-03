#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/network/MapRouteAnnouncements.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include <Core/Logging.hpp>
#include <array>
#include <future>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>

// The actual bounded Database decoder and production routing service run with
// real ECS route storage. No transport connection or replacement decoder exists.
entt::registry g_registry;
namespace {
namespace routing = ecs::map_routing;
int checks{};
void Check(bool good, const char* why, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(why) + " at " + std::to_string(at.line()));
}
TMapLocation Location(std::initializer_list<int32_t> maps, const char* host = "127.0.0.1", uint16_t port = 50054, uint8_t channel = 1) {
    TMapLocation value{};
    Check(maps.size() <= MAP_ALLOW_LIMIT, "fixture map count overflow");
    std::copy(maps.begin(), maps.end(), value.alMaps);
    const auto length = std::strlen(host);
    Check(length < sizeof(value.szHost), "fixture host overflow");
    std::memcpy(value.szHost, host, length);
    value.wPort = port;
#ifdef ENABLE_GENERAL_CH
    value.bChannel = channel;
#else
    (void)channel;
#endif
    return value;
}
std::vector<std::byte> Frame(std::span<const TMapLocation> records) {
    Check(records.size() <= UINT8_MAX, "fixture record count overflow");
    std::vector<std::byte> bytes(sizeof(uint8_t) + records.size_bytes());
    bytes[0] = std::byte(static_cast<uint8_t>(records.size()));
    if (!records.empty()) std::memcpy(bytes.data() + 1, records.data(), records.size_bytes());
    return bytes;
}
std::vector<std::byte> Frame(std::initializer_list<TMapLocation> records) {
    return Frame(std::span(records.begin(), records.size()));
}
uint16_t Port(int32_t index, uint8_t channel = 1) {
    uint32_t address = 123; uint16_t port = 456;
    Check(routing::Resolve(channel, index, address, port), "announced route missing");
    std::array<uint8_t, 4> octets{}; std::memcpy(octets.data(), &address, octets.size());
    Check(octets == std::array<uint8_t,4>{127,0,0,1}, "announcement IPv4 byte order changed");
    return port;
}
void Missing(int32_t index, uint8_t channel = 1) {
    uint32_t address = 0x12345678; uint16_t port = 12345;
    Check(!routing::Resolve(channel, index, address, port) && address == 0x12345678 && port == 12345,
        "refused/unannounced route changed destination outputs");
}
void NativeLayoutAndValidFrames() {
    routing::Clear();
    constexpr size_t nativeBytes = MAP_ALLOW_LIMIT * sizeof(int32_t) + MAX_HOST_LENGTH + 1 + sizeof(uint16_t)
#ifdef ENABLE_GENERAL_CH
        + sizeof(uint8_t)
#endif
        ;
    Check(sizeof(TMapLocation) == nativeBytes && offsetof(TMapLocation, szHost) == MAP_ALLOW_LIMIT * sizeof(int32_t),
        "existing Database route wire layout changed");
    const auto frame = Frame({Location({41,63})});
    const auto decoded = routing::DecodeAnnouncements(frame);
    Check(decoded && decoded->size() == 2 && (*decoded)[0].index == 41 && (*decoded)[1].index == 63,
        "native route maps did not decode in order");
    Check(routing::RegisterAnnouncements(frame), "valid native route frame refused");
    Check(Port(41) == 50054 && Port(63) == 50054 && routing::CurrentDirectory().Size() == 2,
        "native frame did not register every map");
    Check(routing::RegisterAnnouncements(frame) && routing::CurrentDirectory().Size() == 2,
        "repeated Database announcement accumulated owning routes");
    Check(routing::RegisterAnnouncements(Frame({Location({41}, "127.0.0.1", 60000)})) && Port(41) == 50054,
        "repeated registration replaced the first endpoint");
    std::vector<std::byte> unaligned(frame.size() + 1, std::byte{0xff});
    std::copy(frame.begin(), frame.end(), unaligned.begin() + 1);
    Check(routing::RegisterAnnouncements(std::span(unaligned).subspan(1)), "unaligned valid native frame refused");
}
void TruncationAndLengthValidation() {
    routing::Clear();
    const auto frame = Frame({Location({7,8}),Location({9}, "127.0.0.1", 50056)});
    for (size_t length = 0; length < frame.size(); ++length) {
        Check(!routing::DecodeAnnouncements(std::span(frame).first(length)), "truncated native frame decoded");
        Check(!routing::RegisterAnnouncements(std::span(frame).first(length)) && routing::CurrentDirectory().Size() == 0,
            "truncated native frame partially registered a prefix");
    }
    auto trailing = frame; trailing.push_back(std::byte{0});
    Check(!routing::RegisterAnnouncements(trailing) && routing::CurrentDirectory().Size() == 0, "trailing payload bytes accepted");
    auto excessive = frame; excessive[0] = std::byte{255};
    Check(!routing::RegisterAnnouncements(excessive) && routing::CurrentDirectory().Size() == 0, "inflated native record count accepted");
    auto shortCount = frame; shortCount[0] = std::byte{1};
    Check(!routing::RegisterAnnouncements(shortCount), "record count ignored trailing native rows");
    Check(routing::RegisterAnnouncements(Frame({})) && routing::CurrentDirectory().Size() == 0, "empty route list refused");
}
void EntireFrameValidatedBeforeRegistration() {
    const auto valid = Location({7,8});
    const auto refused = [&](TMapLocation malformed) {
        routing::Clear();
        const auto frame = Frame({valid,malformed});
        Check(!routing::DecodeAnnouncements(frame), "malformed final record decoded");
        Check(!routing::RegisterAnnouncements(frame) && routing::CurrentDirectory().Size() == 0,
            "malformed final record left an accepted prefix");
        Missing(7); Missing(8); Missing(9);
    };
    auto malformed = Location({9}); std::fill(std::begin(malformed.szHost), std::end(malformed.szHost), '1'); refused(malformed);
    refused(Location({9}, "")); refused(Location({9}, "not.an.ip"));
    refused(Location({9}, "0.0.0.0")); refused(Location({9}, "255.255.255.255"));
    refused(Location({9}, "127.0.0.1", 0));
    refused(Location({9,-1})); refused(Location({std::numeric_limits<int32_t>::min()}));
    routing::Clear();
    Check(routing::Register(77,"127.0.0.1",51000,1), "existing route fixture failed");
    Check(!routing::RegisterAnnouncements(Frame({Location({7}),Location({9},"bad")})) &&
        routing::CurrentDirectory().Size() == 1 && Port(77) == 51000, "bad frame changed an existing route");
}
void ZeroSentinelAndEmptyPeerCompatibility() {
    routing::Clear();
    auto sentinel = Location({41,0,-1});
    Check(routing::RegisterAnnouncements(Frame({sentinel})) && routing::CurrentDirectory().Size() == 1,
        "zero sentinel did not terminate native map list");
    Check(Port(41) == 50054, "route before sentinel missing"); Missing(-1);
    TMapLocation empty{}; std::fill(std::begin(empty.szHost),std::end(empty.szHost),'X');
    empty.alMaps[1] = -1; empty.wPort = 0;
    const auto decoded = routing::DecodeAnnouncements(Frame({empty}));
    Check(decoded && decoded->empty() && routing::RegisterAnnouncements(Frame({empty})),
        "empty/auth peer required an unused endpoint or post-sentinel maps");
    std::vector<TMapLocation> emptyPeers(255, empty);
    Check(routing::RegisterAnnouncements(Frame(emptyPeers)) && routing::CurrentDirectory().Size() == 1,
        "maximum empty-peer count changed existing routes");
    routing::Clear();
    auto full = Location({});
    for (int32_t i = 0; i < MAP_ALLOW_LIMIT; ++i) full.alMaps[i] = 100 + i;
    Check(routing::RegisterAnnouncements(Frame({full})) && routing::CurrentDirectory().Size() == MAP_ALLOW_LIMIT,
        "full nonzero map array required an extra sentinel");
    Check(Port(100) == 50054 && Port(100 + MAP_ALLOW_LIMIT - 1) == 50054, "full map array lost its edges");
}
void ChannelPolicyAndWireFields() {
    routing::Clear();
    Check(routing::RegisterAnnouncements(Frame({Location({41},"127.0.0.1",50999,99),Location({41},"127.0.0.1",50001,1),Location({41},"127.0.0.1",50002,2)})),
        "multi-channel native announcements refused");
#ifdef ENABLE_GENERAL_CH
    Check(Port(41,1) == 50001 && Port(41,2) == 50002 && Port(41,3) == 50999 && Port(41,99) == 50999 &&
        routing::CurrentDirectory().Size() == 3, "native channel or CH99 fallback policy changed");
#else
    Check(Port(41,1) == 50999 && Port(41,2) == 50999 && Port(41,99) == 50999 && routing::CurrentDirectory().Size() == 1,
        "single-channel build stopped using the first native endpoint");
#endif
}
void RegistrationAccessGuards() {
    routing::Clear(); const auto frame = Frame({Location({71})});
    {
        ecs::map::queries::ReadScope scope; bool rejected{};
        try { routing::RegisterAnnouncements(frame); } catch (const std::logic_error&) { rejected = true; }
        Check(rejected && routing::CurrentDirectory().Size() == 0, "read-only traversal registered native routes");
    }
    Check(std::async(std::launch::async,[&] {
        try { routing::RegisterAnnouncements(frame); } catch (const std::logic_error&) { return true; }
        return false;
    }).get(), "worker registered native routes");
    Check(routing::CurrentDirectory().Size() == 0, "access guard failure changed routes");
}
}
namespace ecs { MapWorld::MapWorld() = default; MapWorld::~MapWorld() = default; }
std::shared_ptr<spdlog::logger> logging::GetLogger() { static auto logger = std::make_shared<spdlog::logger>("map-route-announcements"); return logger; }
std::shared_ptr<spdlog::logger> logging::GetErrorLogger() { return logging::GetLogger(); }
int main() {
    try {
        ecs::MapWorld world;
        const auto run=[](const char* name,auto fn) { std::cerr << "[map-route-announcements] " << name << '\n'; fn(); };
        run("NativeLayoutAndValidFrames",NativeLayoutAndValidFrames);
        run("TruncationAndLengthValidation",TruncationAndLengthValidation);
        run("EntireFrameValidatedBeforeRegistration",EntireFrameValidatedBeforeRegistration);
        run("ZeroSentinelAndEmptyPeerCompatibility",ZeroSentinelAndEmptyPeerCompatibility);
        run("ChannelPolicyAndWireFields",ChannelPolicyAndWireFields);
        run("RegistrationAccessGuards",RegistrationAccessGuards);
        routing::Clear();
        std::cout << "Map route announcements: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << "Map route announcements failure: " << error.what() << '\n'; return 1; }
}
