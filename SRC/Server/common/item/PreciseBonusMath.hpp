#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace auriga::item {
// One billion outcomes retain SQL thousandths and derived fractional chances.
inline std::uint32_t PreciseChanceThreshold(double percent) noexcept
{
    if(!std::isfinite(percent))return 0;
    return static_cast<std::uint32_t>(std::round(std::clamp(percent,0.0,100.0)*10000000.0));
}
}
