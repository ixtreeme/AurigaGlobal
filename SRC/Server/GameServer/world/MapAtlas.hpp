#pragma once
#include "../ecs/map/MapCatalog.hpp"
#include <cstddef>
#include <span>
#include <vector>

namespace ecs::map {
std::vector<std::byte> EncodeNpcAtlas(std::span<const AtlasMarker> markers);
std::vector<std::byte> EncodeBossAtlas(std::span<const AtlasMarker> markers);
void PublishNpcAtlas(const Catalog& catalog, entt::entity actor);
void PublishBossAtlas(const Catalog& catalog, entt::entity actor);
}
