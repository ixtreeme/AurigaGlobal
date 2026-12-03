#pragma once
#include "../map/MapActivityRuntime.hpp"
#include <cstdint>

namespace ecs {
int64_t MapActivityDeadline(int64_t delay);
void UpdateMapActivities(int64_t pulse);
void ClearMapActivities();
}
