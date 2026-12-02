#include "../../SRC/Server/GameServer/ecs/map/MapRoutes.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include <future>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace {
namespace routes = ecs::map::routes;
int checks{};
void Check(bool good, const char* message, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(message) + " at " + std::to_string(at.line()));
}
constexpr routes::Endpoint First{0x0100007fu, 50054};
constexpr routes::Endpoint Second{0x0200007fu, 50056};
constexpr routes::Endpoint General{0x0300007fu, 50078};
bool Matches(const std::optional<routes::Endpoint>& value, routes::Endpoint expected) {
    return value && value->address == expected.address && value->port == expected.port;
}
void GeneralChannels() {
    routes::Runtime directory{routes::Mode::GeneralChannels};
    Check(directory.Policy() == routes::Mode::GeneralChannels && directory.Size() == 0, "general directory initial state differs");
    Check(directory.Insert(41, General, 99) == routes::Registration::Inserted, "general-channel registration refused");
    Check(Matches(directory.Resolve(1, 41), General) && Matches(directory.Resolve(99, 41), General), "CH99 fallback differs");
    Check(directory.Insert(41, First, 1) == routes::Registration::Inserted, "exact channel registration refused");
    Check(Matches(directory.Resolve(1, 41), First) && Matches(directory.Resolve(2, 41), General), "exact channel did not precede earlier fallback");
    Check(directory.Insert(41, Second, 2) == routes::Registration::Inserted, "second channel registration refused");
    Check(Matches(directory.Resolve(2, 41), Second) && Matches(directory.Resolve(3, 41), General), "channel identity crossed another exact route");
    Check(directory.Insert(41, Second, 1) == routes::Registration::Existing && directory.Size() == 3, "duplicate announce grew or replaced ECS route");
    Check(Matches(directory.Resolve(1, 41), First), "duplicate announcement replaced first endpoint");
    Check(directory.Insert(21, Second, 1) == routes::Registration::Inserted && !directory.Resolve(2, 21), "missing exact route borrowed a non-general channel");
    Check(directory.Insert(27, First, 0) == routes::Registration::Inserted && Matches(directory.Resolve(0, 27), First) && !directory.Resolve(1, 27), "channel zero compatibility changed");
    Check(!directory.Resolve(1, 410000), "private index silently normalized to its public template");
    Check(directory.Insert(410000, Second, 1) == routes::Registration::Inserted && Matches(directory.Resolve(1, 410000), Second), "explicit positive private route could not be resolved exactly");
    auto copy = directory.Resolve(1, 41);
    copy->address = Second.address; copy->port = Second.port;
    Check(Matches(directory.Resolve(1, 41), First), "Resolve exposed mutable ECS-owned endpoint state");
    directory.Clear();
    Check(directory.Size() == 0 && !directory.Resolve(1, 41) && !directory.Resolve(99, 41), "Clear retained indexed route state");
    Check(directory.Insert(41, Second, 1) == routes::Registration::Inserted && Matches(directory.Resolve(1, 41), Second), "fresh registration adopted an earlier cleared entity generation");
}
void SingleChannel() {
    routes::Runtime directory{routes::Mode::SingleChannel};
    Check(directory.Policy() == routes::Mode::SingleChannel, "single-channel policy differs");
    Check(directory.Insert(41, General, 99) == routes::Registration::Inserted, "first single-channel announce refused");
    for (const uint8_t channel : {uint8_t(0), uint8_t(1), uint8_t(2), uint8_t(99), uint8_t(255)})
        Check(Matches(directory.Resolve(channel, 41), General), "single-channel lookup depended on requested channel");
    Check(directory.Insert(41, First, 1) == routes::Registration::Existing && directory.Size() == 1, "single-channel duplicate created a channel-specific route");
    Check(Matches(directory.Resolve(1, 41), General), "single-channel first registration no longer wins");
    Check(directory.Insert(21, Second, 2) == routes::Registration::Inserted && Matches(directory.Resolve(99, 21), Second), "single-channel directory mixed map identities");
    Check(!directory.Resolve(1, 410000), "single-channel private index silently normalized");
    directory.Clear();
    Check(directory.Policy() == routes::Mode::SingleChannel && directory.Size() == 0, "Clear changed configured route policy");
}
void InvalidAndBoundaryValues() {
    for (const auto mode : {routes::Mode::GeneralChannels, routes::Mode::SingleChannel}) {
        routes::Runtime directory{mode};
        for (const int32_t index : {0, -1, std::numeric_limits<int32_t>::min()}) {
            Check(directory.Insert(index, First, 1) == routes::Registration::Invalid, "invalid map index registered");
            Check(!directory.Resolve(1, index) && directory.Size() == 0, "invalid lookup registered an empty route");
        }
        for (const auto endpoint : {routes::Endpoint{0, 50054}, routes::Endpoint{std::numeric_limits<uint32_t>::max(), 50054}, routes::Endpoint{First.address, 0}})
            Check(directory.Insert(41, endpoint, 1) == routes::Registration::Invalid && directory.Size() == 0, "invalid endpoint poisoned first-registration state");
        Check(directory.Insert(std::numeric_limits<int32_t>::max(), {First.address, std::numeric_limits<uint16_t>::max()}, 255) == routes::Registration::Inserted,
            "valid positive map/port/channel boundary was truncated");
        Check(Matches(directory.Resolve(255, std::numeric_limits<int32_t>::max()), {First.address, std::numeric_limits<uint16_t>::max()}), "boundary route lost endpoint bits");
    }
}
void GrowthAndDeduplication() {
    routes::Runtime directory{routes::Mode::GeneralChannels};
    for (int32_t index = 1; index <= 256; ++index) {
        for (const uint8_t channel : {uint8_t(1), uint8_t(2), uint8_t(3), uint8_t(99)}) {
            const routes::Endpoint endpoint{0x0100007fu, uint16_t(40000 + index * 4 + channel)};
            Check(directory.Insert(index, endpoint, channel) == routes::Registration::Inserted, "directory growth failed");
            Check(directory.Insert(index, Second, channel) == routes::Registration::Existing, "replayed registration grew storage");
        }
    }
    Check(directory.Size() == 1024, "deduplicated directory record count differs");
    for (int32_t index = 1; index <= 256; ++index) {
        Check(Matches(directory.Resolve(2, index), {0x0100007fu, uint16_t(40000 + index * 4 + 2)}), "growth moved or replaced an exact endpoint");
        Check(Matches(directory.Resolve(4, index), {0x0100007fu, uint16_t(40000 + index * 4 + 99)}), "growth moved or replaced fallback endpoint");
    }
    directory.Clear();
    Check(directory.Size() == 0 && !directory.Resolve(4, 256), "large directory clear left an indexed record");
}
void AccessGuards() {
    routes::Runtime directory{routes::Mode::GeneralChannels};
    Check(directory.Insert(41, First, 1) == routes::Registration::Inserted, "guard fixture route rejected");
    {
        ecs::map::queries::ReadScope scope;
        int rejected{};
        try { directory.Insert(21, Second, 1); } catch (const std::logic_error&) { ++rejected; }
        try { directory.Insert(41, Second, 1); } catch (const std::logic_error&) { ++rejected; }
        try { directory.Clear(); } catch (const std::logic_error&) { ++rejected; }
        Check(rejected == 3 && directory.Size() == 1 && Matches(directory.Resolve(1, 41), First), "read-only traversal mutated route directory");
    }
    const int rejected = std::async(std::launch::async, [&] {
        int count{};
        try { directory.Resolve(1, 41); } catch (const std::logic_error&) { ++count; }
        try { directory.Size(); } catch (const std::logic_error&) { ++count; }
        try { directory.Insert(21, Second, 1); } catch (const std::logic_error&) { ++count; }
        try { directory.Clear(); } catch (const std::logic_error&) { ++count; }
        return count;
    }).get();
    Check(rejected == 4 && directory.Size() == 1 && Matches(directory.Resolve(1, 41), First), "worker accessed or mutated owner-thread route state");
}
}
int main() {
    try {
        GeneralChannels(); SingleChannel(); InvalidAndBoundaryValues(); GrowthAndDeduplication(); AccessGuards();
        std::cout << "Map routes: " << checks << " checks passed\n"; return 0;
    } catch (const std::exception& error) { std::cerr << "Map route failure: " << error.what() << '\n'; return 1; }
}
