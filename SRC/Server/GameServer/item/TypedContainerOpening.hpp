#pragma once
#include <entt/entity/fwd.hpp>
bool HandleTypedContainerOpeningPacket(entt::entity,const char*);
bool TypedContainerOpeningActive(entt::entity);
void CloseIdleTypedContainerOpening(entt::entity);
void TickTypedContainerOpening();
