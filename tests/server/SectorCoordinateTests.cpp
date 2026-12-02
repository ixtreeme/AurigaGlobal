#include "../../SRC/Server/GameServer/ecs/map/SectorCoordinates.hpp"
#include <array>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {
int checks{};
void Check(bool good, const char* message, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(message) + " at " + std::to_string(at.line()));
}
struct WorldCase { int32_t x, y; uint32_t package; };
struct SectorCase { int64_t x, y; uint32_t package; };
// Literal goldens pin truncation towards zero, low-16 coordinate wrapping and
// the established x-low/y-high package order. No packing expression is used as
// an oracle, and this test does not reintroduce a native coordinate union.
constexpr std::array worldCases{
    WorldCase{0, 0, 0x00000000u},
    WorldCase{1, 6399, 0x00000000u},
    WorldCase{-1, -6399, 0x00000000u},
    WorldCase{6399, -6399, 0x00000000u},
    WorldCase{6400, 6400, 0x00010001u},
    WorldCase{-6400, 6400, 0x0001ffffu},
    WorldCase{6400, -6400, 0xffff0001u},
    WorldCase{-6401, 12799, 0x0001ffffu},
    WorldCase{-12799, -6401, 0xffffffffu},
    WorldCase{-12800, 12800, 0x0002fffeu},
    WorldCase{12799, -12800, 0xfffe0001u},
    WorldCase{209708799, 0, 0x00007ffeu},
    WorldCase{209708800, 209715199, 0x7fff7fffu},
    WorldCase{209715200, 209715200, 0x80008000u},
    WorldCase{209721600, -209721600, 0x7fff8001u},
    WorldCase{-209715200, -209715200, 0x80008000u},
    WorldCase{-209715199, -209708800, 0x80018001u},
    WorldCase{-209715201, 209715201, 0x80008000u},
    WorldCase{419424000, 419430399, 0xffffffffu},
    WorldCase{419430400, 419430400, 0x00000000u},
    WorldCase{-419430400, 419430400, 0x00000000u},
    WorldCase{-419430401, -419430401, 0x00000000u},
    WorldCase{419436800, -419436800, 0xffff0001u},
    WorldCase{std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::min(), 0xe1481eb8u},
    WorldCase{std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max(), 0x1eb8e148u},
    WorldCase{std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::max(), 0x1eb81eb8u},
    WorldCase{std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::min(), 0xe148e148u},
};
constexpr std::array sectorCases{
    SectorCase{0, 0, 0x00000000u},
    SectorCase{1, 2, 0x00020001u},
    SectorCase{-1, -2, 0xfffeffffu},
    SectorCase{32767, -32768, 0x80007fffu},
    SectorCase{32768, 32769, 0x80018000u},
    SectorCase{-32769, 32768, 0x80007fffu},
    SectorCase{65535, 65536, 0x0000ffffu},
    SectorCase{65536, -65536, 0x00000000u},
    SectorCase{65537, -65537, 0xffff0001u},
    SectorCase{2147483647LL, -2147483648LL, 0x0000ffffu},
    SectorCase{2147483648LL, 2147483649LL, 0x00010000u},
    SectorCase{4294967295LL, 4294967296LL, 0x0000ffffu},
    SectorCase{4294967296LL, -4294967296LL, 0x00000000u},
    SectorCase{1099511632436LL, -1099511605640LL, 0x56781234u},
    SectorCase{std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max(), 0xffff0000u},
    SectorCase{std::numeric_limits<int64_t>::max(), std::numeric_limits<int64_t>::min(), 0x0000ffffu},
};
struct SignedCase { uint32_t package; int32_t x, y; };
constexpr std::array signedCases{
    SignedCase{0x00000000u, 0, 0},
    SignedCase{0x0000ffffu, -1, 0},
    SignedCase{0xffff0000u, 0, -1},
    SignedCase{0xffffffffu, -1, -1},
    SignedCase{0x80007fffu, 32767, -32768},
    SignedCase{0x7fff8000u, -32768, 32767},
    SignedCase{0x80018000u, -32768, -32767},
    SignedCase{0x12345678u, 22136, 4660},
    SignedCase{0xe1481eb8u, 7864, -7864},
    SignedCase{0x1eb8e148u, -7864, 7864},
};
void GoldenCoordinates() {
    for (const auto& value : worldCases)
        Check(ecs::map::SectorPackageAt(value.x, value.y) == value.package, "world coordinate golden differs");
    for (const auto& value : sectorCases)
        Check(ecs::map::SectorPackage(value.x, value.y) == value.package, "sector coordinate golden differs");
    for (const auto& value : signedCases) {
        Check(ecs::map::SectorPackageX(value.package) == value.x, "signed x coordinate golden differs");
        Check(ecs::map::SectorPackageY(value.package) == value.y, "signed y coordinate golden differs");
    }
}
void DivideBeforeOffset() {
    // Attribute page offsets count sectors. Reconstructing a world coordinate
    // first aliases distinct pages at negative, nonaligned map origins.
    Check(ecs::map::SectorPackage(int64_t(-1 / ecs::map::SectorSize) + 1,
        int64_t(-6399 / ecs::map::SectorSize) + 1) == 0x00010001u,
        "negative nonaligned attribute origin lost its page offset");
    Check(ecs::map::SectorPackageAt(6399, 1) == 0x00000000u,
        "world lookup no longer differs from an attribute page offset");
    Check(ecs::map::SectorPackage(int64_t(-6401 / ecs::map::SectorSize) + 2,
        int64_t(-12799 / ecs::map::SectorSize) + 2) == 0x00010001u,
        "negative attribute origin used floor division");
    Check(ecs::map::SectorPackage(int64_t(std::numeric_limits<int32_t>::max() / ecs::map::SectorSize) + 2147483647LL,
        int64_t(std::numeric_limits<int32_t>::min() / ecs::map::SectorSize) + 2147483647LL) == 0xe1471eb7u,
        "large attribute page offset overflowed before packing");
    Check(ecs::map::SectorPackage(int64_t(-6401 / ecs::map::SectorSize) + 4294967295LL,
        int64_t(6400 / ecs::map::SectorSize) + 4294967295LL) == 0x0000fffeu,
        "unsigned-sized raw page offset changed coordinate wrapping");
}
}
int main() {
    try {
        GoldenCoordinates(); DivideBeforeOffset();
        std::cout << "Sector coordinates: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Sector coordinate failure: " << error.what() << '\n';
        return 1;
    }
}
