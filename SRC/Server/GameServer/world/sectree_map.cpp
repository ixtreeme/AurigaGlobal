#include "stdafx.h"
#include "sectree_manager.h"

SECTREE_MAP::SECTREE_MAP() = default;
// Published allocations belong to the ECS lease, not to this borrowed facade.
// Destruction is passive and safe after gameplay services have shut down.
SECTREE_MAP::~SECTREE_MAP() = default;
std::vector<LPSECTREE> SECTREE_MAP::Sectors() const {
    return runtime_ ? runtime_->Sectors(runtimeHandle_) : std::vector<LPSECTREE>{};
}
void SECTREE_MAP::DrainEntities() {
    if (runtime_) ecs::map::lifecycle::Drain(*runtime_, SECTREE_MANAGER::instance().MembershipOps(), runtimeHandle_);
}
LPSECTREE SECTREE_MAP::Find(uint32_t package) {
    return runtime_ ? runtime_->Resolve(runtime_->Sector(runtimeHandle_, package)) : nullptr;
}
LPSECTREE SECTREE_MAP::Find(uint32_t x, uint32_t y) {
    const uint32_t package = uint16_t(x / SECTREE_SIZE) | (uint32_t(uint16_t(y / SECTREE_SIZE)) << 16);
    return Find(package);
}
