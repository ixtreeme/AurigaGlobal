#pragma once
#include "../map/MapRoutes.hpp"
#include <optional>

namespace ecs::map_routing {
map::routes::Mode CompiledPolicy() noexcept;
// Pure bounded legacy IPv4 conversion: at most 15 characters plus terminator.
// It neither creates nor reads the process directory and may validate a whole
// announcement frame before its first registration.
std::optional<map::routes::Endpoint> ParseEndpoint(const char* host, uint16_t port);

bool Register(int32_t index, const char* host, uint16_t port, uint8_t channel);
bool Resolve(uint8_t channel, int32_t index, uint32_t& address, uint16_t& port);
// A miss updates index to the catalog result (or zero without a world), while
// leaving address/port unchanged, matching the existing login/warp contract.
bool ResolveAt(uint8_t channel, int32_t x, int32_t y, int32_t& index, uint32_t& address, uint16_t& port);

// A world owner check precedes lazy construction, so a worker cannot become the
// directory's owner by winning the first call. Missing-world reads/registers
// fail; explicitly requesting the directory without a world throws.
map::routes::Runtime& CurrentDirectory();
void Clear();
}
