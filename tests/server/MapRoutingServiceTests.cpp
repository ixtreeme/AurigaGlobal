#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/MapRoutingService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include <Core/Logging.hpp>
#include <array>
#include <cstring>
#include <future>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>

// Actual production route service, pure directory and map metadata. No socket,
// DB or character/world implementation is modeled. IPv4 bytes are asserted
// independently of the parser and the process feature policy is compiled twice.
entt::registry g_registry;
namespace {
namespace routing = ecs::map_routing;
namespace routes = ecs::map::routes;
int checks{};
void Check(bool good, const char* message, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(message) + " at " + std::to_string(at.line()));
}
uint32_t Address(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    const std::array<uint8_t,4> bytes{a,b,c,d}; uint32_t value{};
    std::memcpy(&value, bytes.data(), bytes.size()); return value;
}
constexpr routes::Mode ExpectedPolicy() {
#ifdef ENABLE_GENERAL_CH
    return routes::Mode::GeneralChannels;
#else
    return routes::Mode::SingleChannel;
#endif
}
void WithoutMapWorldAndFirstWorkerCall() {
    Check(!ecs::MapWorld::instance_ptr(), "map routing fixture already has a world");
    routing::Clear();
    uint32_t address=0xaabbccddu; uint16_t port=12345; int32_t index=9876;
    Check(!routing::Register(41,"127.0.0.1",50054,1), "registration initialized a directory without its owner world");
    Check(!routing::Resolve(1,41,address,port) && address==0xaabbccddu && port==12345, "ownerless resolution changed endpoint outputs");
    Check(!routing::ResolveAt(1,1000,2000,index,address,port) && index==0 && address==0xaabbccddu && port==12345, "ownerless coordinate resolution differs");
    bool rejected{}; try { routing::CurrentDirectory(); } catch (const std::logic_error&) { rejected=true; }
    Check(rejected, "CurrentDirectory exposed an ownerless live registry");
    ecs::MapWorld world;
    Check(std::async(std::launch::async, [] {
        try { routing::Register(41,"127.0.0.1",50054,1); } catch (const std::logic_error&) { return true; }
        return false;
    }).get(), "first worker call initialized owner-thread directory state");
    Check(routing::Register(41,"127.0.0.1",50054,1), "first main-thread registration failed after rejected worker initialization");
    Check(routing::CurrentDirectory().Policy()==ExpectedPolicy() && routing::CurrentDirectory().Size()==1, "production feature policy differs from compiled layout");
    routing::Clear();
}
struct Fixture {
    ecs::MapWorld world;
    Fixture() {
        routing::Clear();
        auto& catalog=world.MapRuntime().Metadata();
        Check(catalog.Define({41,"routing_west",{1000,2000,6400,6400,50}}), "west metadata fixture rejected");
        Check(catalog.Define({63,"routing_east",{7400,2000,6400,6400,50}}), "adjacent metadata fixture rejected");
        Check(catalog.Define({66,"routing_remote",{20000,20000,6400,6400,50}}), "remote metadata fixture rejected");
        Check(world.MapRuntime().MapCount()==0, "route metadata created a simulation map");
    }
    ~Fixture() { routing::Clear(); }
};
void EndpointParsing() {
    const auto normal=routing::ParseEndpoint("127.0.0.1",50054);
    Check(normal && normal->address==Address(127,0,0,1) && normal->port==50054, "production parser changed address bytes/port ordering");
    const auto shortForm=routing::ParseEndpoint("127.1",65535);
    Check(shortForm && shortForm->address==Address(127,0,0,1) && shortForm->port==65535, "legacy inet_addr short form no longer works");
    const auto longest=routing::ParseEndpoint("255.255.255.254",1);
    Check(longest && longest->address==Address(255,255,255,254) && longest->port==1, "15-character valid IPv4 address rejected");
    for (const char* host : {static_cast<const char*>(nullptr), "", "0.0.0.0", "255.255.255.255", "999.1.1.1", "127.0.0.1suffix", "1.2.3.4.5", "localhost"})
        Check(!routing::ParseEndpoint(host,50054), "invalid host accepted");
    std::array<char,16> unterminated; unterminated.fill('1');
    Check(!routing::ParseEndpoint(unterminated.data(),50054), "unterminated fixed host field was accepted/read beyond its bound");
    Check(!routing::ParseEndpoint("127.0.0.1",0), "zero port accepted");
    Check(std::async(std::launch::async, [] { return bool(routing::ParseEndpoint("127.0.0.1",50054)); }).get(), "pure parser incorrectly requires map owner thread");
}
void CompiledPolicyAndRegistration() {
    Fixture fixture;
    Check(routing::Register(41,"127.0.0.99",50078,99), "fallback registration failed");
    Check(routing::Register(41,"127.0.0.1",50054,1), "exact registration failed");
    Check(routing::Register(41,"127.0.0.2",50056,2), "second exact registration failed");
    uint32_t address{}; uint16_t port{};
    const bool general=ExpectedPolicy()==routes::Mode::GeneralChannels;
    Check(routing::Resolve(1,41,address,port) && address==Address(127,0,0,general?1:99) && port==(general?50054:50078), "compiled exact/single policy changed");
    Check(routing::Resolve(2,41,address,port) && address==Address(127,0,0,general?2:99) && port==(general?50056:50078), "compiled second-channel policy changed");
    Check(routing::Resolve(3,41,address,port) && address==Address(127,0,0,99) && port==50078, "production fallback channel differs");
    const auto count=routing::CurrentDirectory().Size();
    for (int n=0;n<100;++n) Check(routing::Register(41,"127.0.0.250",59000,1), "replayed valid announce was treated as a fatal registration error");
    Check(count==(general?3u:1u) && routing::CurrentDirectory().Size()==count, "replayed announce grew ECS directory");
    Check(routing::Resolve(1,41,address,port) && port==(general?50054:50078), "replayed announce replaced first endpoint");
    Check(!routing::Resolve(1,410000,address,port), "direct service lookup silently normalized a private map index");
    Check(routing::Register(410000,"127.0.0.3",50100,1) && routing::Resolve(1,410000,address,port) && address==Address(127,0,0,3) && port==50100, "explicit private route identity was lost");
    Check(routing::Register(9999,"127.0.0.4",50101,1) && routing::Resolve(1,9999,address,port) && port==50101, "remote/unloaded map route was tied to simulation publication");
    Check(fixture.world.MapRuntime().MapCount()==0, "endpoint registration created a simulation map");
}
void CoordinateResolutionAndFailureOutputs() {
    Fixture fixture;
    Check(routing::Register(41,"127.0.0.1",50054,1), "west route rejected");
    Check(routing::Register(63,"127.0.0.2",50056,1), "east route rejected");
    uint32_t address=0xaabbccddu; uint16_t port=12345; int32_t index=-1;
    for (const auto point : {std::pair{1000,2000},std::pair{7399,8399}})
        Check(routing::ResolveAt(1,point.first,point.second,index,address,port) && index==41 && address==Address(127,0,0,1) && port==50054, "inclusive west/exclusive east coordinate policy changed");
    Check(routing::ResolveAt(1,7400,2000,index,address,port) && index==63 && address==Address(127,0,0,2) && port==50056, "shared edge did not choose adjacent map metadata");
    for (const auto point : {std::pair{999,2000},std::pair{1000,8400},std::pair{-1,2000},std::pair{std::numeric_limits<int32_t>::max(),std::numeric_limits<int32_t>::max()}}) {
        address=0xaabbccddu;port=12345;index=9876;
        Check(!routing::ResolveAt(1,point.first,point.second,index,address,port) && index==0 && address==0xaabbccddu && port==12345,
            "unknown coordinates changed endpoint outputs or retained the previous map index");
    }
    address=0xaabbccddu;port=12345;index=9876;
    Check(!routing::ResolveAt(1,20000,20000,index,address,port) && index==66 && address==0xaabbccddu && port==12345, "known metadata without a route lost resolved index or changed endpoint outputs");
    Check(routing::Register(66,"127.0.0.3",50078,1) && routing::ResolveAt(1,20000,20000,index,address,port) && index==66 && port==50078, "remote definition could not route without loaded terrain");
    address=0xaabbccddu;port=12345;
    Check(!routing::Resolve(1,0,address,port) && !routing::Resolve(1,-1,address,port) && !routing::Resolve(1,1234567,address,port) && address==0xaabbccddu && port==12345,
        "failed direct lookup changed endpoint outputs");
    auto& maps=fixture.world.MapRuntime();
    const auto published=maps.Publish(41,41,maps.Metadata().Region(41)->geometry,{});
    Check(published && maps.BeginDrain(published) && maps.Retire(published), "simulation retirement fixture failed");
    Check(routing::ResolveAt(1,1000,2000,index,address,port) && index==41 && port==50054, "simulation retirement removed process-scoped remote route metadata");
}
void InvalidRegistrationAndAccessGuards() {
    Fixture fixture;
    for (const int32_t index : {0,-1,std::numeric_limits<int32_t>::min()})
        Check(!routing::Register(index,"127.0.0.1",50054,1), "invalid service map index was accepted");
    Check(!routing::Register(41,nullptr,50054,1) && !routing::Register(41,"",50054,1) && !routing::Register(41,"0.0.0.0",50054,1) &&
        !routing::Register(41,"255.255.255.255",50054,1) && !routing::Register(41,"127.0.0.1",0,1) && routing::CurrentDirectory().Size()==0,
        "invalid registration mutated the endpoint directory");
    Check(routing::Register(41,"127.0.0.1",50054,1), "invalid announce poisoned subsequent valid first registration");
    {
        ecs::map::queries::ReadScope scope;int rejected{};
        try { routing::Register(63,"127.0.0.2",50056,1); } catch (const std::logic_error&) { ++rejected; }
        try { routing::Register(0,nullptr,0,1); } catch (const std::logic_error&) { ++rejected; }
        try { routing::Clear(); } catch (const std::logic_error&) { ++rejected; }
        uint32_t address{};uint16_t port{};
        Check(rejected==3 && routing::CurrentDirectory().Size()==1 && routing::Resolve(1,41,address,port) && port==50054, "read-only traversal mutated production route state");
    }
    const int rejected=std::async(std::launch::async, [] {
        int count{};uint32_t address{};uint16_t port{};int32_t index{};
        try { routing::Register(63,"127.0.0.2",50056,1); } catch (const std::logic_error&) { ++count; }
        try { routing::Resolve(1,41,address,port); } catch (const std::logic_error&) { ++count; }
        try { routing::ResolveAt(1,1000,2000,index,address,port); } catch (const std::logic_error&) { ++count; }
        try { routing::CurrentDirectory(); } catch (const std::logic_error&) { ++count; }
        try { routing::Clear(); } catch (const std::logic_error&) { ++count; }
        return count;
    }).get();
    Check(rejected==5 && routing::CurrentDirectory().Size()==1, "worker accessed live production route state");
}
}
namespace ecs { MapWorld::MapWorld()=default; MapWorld::~MapWorld()=default; }
std::shared_ptr<spdlog::logger> logging::GetLogger() { static auto value=std::make_shared<spdlog::logger>("map-routing-test"); return value; }
std::shared_ptr<spdlog::logger> logging::GetErrorLogger() { return logging::GetLogger(); }
int main() {
    try {
        WithoutMapWorldAndFirstWorkerCall();EndpointParsing();CompiledPolicyAndRegistration();CoordinateResolutionAndFailureOutputs();InvalidRegistrationAndAccessGuards();
        Check(!ecs::MapWorld::instance_ptr(), "service fixture leaked a map world");
        std::cout << "Map routing service: " << checks << " checks passed mode=" << (ExpectedPolicy()==routes::Mode::GeneralChannels?"general":"single") << '\n';return 0;
    } catch (const std::exception& error) { std::cerr << "Map routing service failure: " << error.what() << '\n'; return 1; }
}
