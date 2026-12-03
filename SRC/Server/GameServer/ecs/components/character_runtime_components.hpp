#pragma once

#include <map>
#include <string>
#include <unordered_set>

#include <cstdint>

#include "../../ecs/services/TimerService.hpp"


namespace ecs {

struct InteractionCounters {
    uint8_t chat { 0 };
    uint8_t mount { 0 };
};

struct ProtectionTimes {
    std::map<std::string, int, std::less<>> values;
};

// Remaining general character events. Recovery, death and stun have independent
// generation-checked ECS deadlines in CharacterTimerService.
struct LegacyCharEvents {
    ecs::timers::Handle fishing { nullptr };
    ecs::timers::Handle timed { nullptr };
    ecs::timers::Handle warp { nullptr };
    ecs::timers::Handle drop { nullptr };
    ecs::timers::Handle save { nullptr };
};

// The pulse of the last /gotoxy and the last savepoint write; each command
// waits ten seconds after its own. The inventory sorters store the wall-clock
// time (get_global_time) until which their own 30 second cooldown runs.
struct CommandCooldowns {
    int goToXYPulse { 0 };
    int savePointPulse { 0 };
    int32_t sortInvUntil { 0 };
    int32_t sortExtraInvUntil { 0 };
};

struct CharacterRuntimeFlagsComponent {
    uint32_t aiFlag = 0;
    int32_t instantFlag = 0;
    int32_t position = 0;
    uint32_t immuneFlag = 0;
    uint32_t lastShoutPulse = 0;
    uint8_t gmLevel = 0;
    uint8_t blockMode = 0;
    float rotation = 0.0f;
};

// Who currently owns this character's movement sync, and the reverse edge.
// Legacy kept these as m_pkChrSyncOwner plus a CHARACTER_LIST of the characters
// this one owns; the list was only ever iterated, appended to and removed from
// by identity, so a set says the same thing and makes the removal O(1).
struct LastSyncTime {
    timeval tv { 0, 0 };
};

struct DungeonTicketExtraMetin {
    bool value { false };
};

struct SyncOwner {
    entt::entity owner { entt::null };
    float syncTime { 0.0f };
};

struct SyncOwned {
    std::unordered_set<entt::entity> owned;
};

} // namespace ecs
