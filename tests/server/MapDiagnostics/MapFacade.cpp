#include "MapFacade.hpp"
#include "stdafx.h"
#include "../../../SRC/Server/GameServer/ecs/services/MapWorld.hpp"

SECTREE_MAP::SECTREE_MAP() = default;
// Published allocations belong to the ECS lease, not to this borrowed facade.
// Destruction is passive and safe after gameplay services have shut down.
SECTREE_MAP::~SECTREE_MAP() = default;
std::vector<LPSECTREE> SECTREE_MAP::Sectors() const {
    std::vector<LPSECTREE> result;
    if (runtime_) for (auto sector : runtime_->Capture(runtimeHandle_).sectors) result.push_back(static_cast<SECTREE*>(runtime_->Resolve(sector)));
    return result;
}
void SECTREE_MAP::DrainEntities() {
    if (runtime_) ecs::map::lifecycle::Drain(*runtime_, ecs::MapWorld::instance().MembershipOps(), runtimeHandle_);
}
LPSECTREE SECTREE_MAP::Find(uint32_t package) {
    return runtime_ ? static_cast<SECTREE*>(runtime_->Resolve(runtime_->Sector(runtimeHandle_, package))) : nullptr;
}
LPSECTREE SECTREE_MAP::Find(uint32_t x, uint32_t y) {
    const uint32_t package = uint16_t(x / SECTREE_SIZE) | (uint32_t(uint16_t(y / SECTREE_SIZE)) << 16);
    return Find(package);
}
