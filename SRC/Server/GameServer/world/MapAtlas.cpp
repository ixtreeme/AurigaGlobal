#include "stdafx.h"
#include "MapAtlas.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../network/desc.h"
#include <stdexcept>

namespace ecs::map {
namespace {
void Publish(const Catalog& catalog, entt::entity actor, bool boss) {
    auto* desc = ecs::PlayerRuntime::GetDesc(actor);
    if (!desc) return;
    const auto index = ecs::PlayerRuntime::GetMapIndex(actor);
    try {
        const auto packet = boss ? EncodeBossAtlas(catalog.Bosses(index)) : EncodeNpcAtlas(catalog.Npcs(index));
        if (!packet.empty()) desc->Packet(packet.data(), int(packet.size()));
    } catch (const std::length_error& error) {
        LOG_ERROR("Atlas map {} boss {}: {}", index, boss, error.what());
    }
}
}
void PublishNpcAtlas(const Catalog& catalog, entt::entity actor) { Publish(catalog, actor, false); }
void PublishBossAtlas(const Catalog& catalog, entt::entity actor) { Publish(catalog, actor, true); }
}
