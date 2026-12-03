#pragma once
#include "../map/MapIndex.hpp"
#include <item/DungeonEntryState.hpp>
#include <optional>

namespace ecs {
// The actor is placed in the destination sector while its ticket settles.
struct PendingDungeonAdmission {};

enum class DungeonHandoffAction { Continue, Release, ReturnToPublic };

// A same-connection warp acknowledgement carries no run identity of its own.
struct OutgoingDungeonHandoff {
    auriga::item::DungeonEntryDestination destination;

    DungeonHandoffAction Check(int targetMap, const std::optional<auriga::item::DungeonEntryDestination>& liveOffer) const {
        if (targetMap == destination.mapIndex && liveOffer == destination)
            return DungeonHandoffAction::Continue;
        return map::IsPrivateIndex(targetMap) ? DungeonHandoffAction::ReturnToPublic : DungeonHandoffAction::Release;
    }
};
}
