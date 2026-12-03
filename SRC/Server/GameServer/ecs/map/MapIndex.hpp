#pragma once
#include <cstdint>

namespace ecs::map {
// Private instance indices encode the public template and a zero-based slot.
inline constexpr int32_t PrivateIndexStride = 10000;

constexpr bool IsPrivateIndex(int32_t index) {
    return index >= PrivateIndexStride;
}

constexpr int32_t TemplateIndex(int32_t index) {
    return IsPrivateIndex(index) ? index / PrivateIndexStride : index;
}
}
