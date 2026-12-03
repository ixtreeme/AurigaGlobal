#pragma once
#include "../services/TimerService.hpp"
#include <ctime>

#include <cstdint>
#include <list>
#include <utility>
#include <unordered_map>
#include <vector>

#include "../../entity/char.h"

namespace ecs {

// ENABLE_ANTICHEAT: stone kills counted over time; seven within seven seconds
// blocks the hardware id.
struct CheatCheckState {
    int32_t firstReward { 0 };
    int32_t rewardCount { 0 };
    int32_t checkRepeated { 0 };
};

struct DungeonDamage {
    std::unordered_map<int, int> highestByRace;
};

struct AffectList {
    // The registry owns live affects by value. A slot id is never reused, so an
    // id held across a callback names nothing once a nested operation removes
    // the affect or destroys its owner. A list keeps the CAffect* FindAffect
    // lends stable while other slots come and go.
    std::list<AffectSlot> affects;
    std::vector<TAffectSkills> skillAffects;
    TAffectFlag flags;
    bool isLoaded { false };
    uint64_t refreshToken { 0 };
    uint64_t expiryToken { 0 };
    uint64_t horseNameToken { 0 };
    // Reentrant operations of the same type invalidate an unfinished add.
    std::unordered_map<uint32_t, uint64_t> mutationTokens;

    AffectList() = default;
    AffectList(const AffectList&) = default;
    AffectList& operator=(const AffectList&) = default;
    AffectList(AffectList&&) = default;

    // Self-move-assignment must not reach std::list's move assignment: libc++
    // implements it with splice(end(), other) and its hardening asserts when
    // the object splices into itself (SIGILL on FreeBSD). MSVC silently
    // tolerates the self-move, so guard it explicitly.
    AffectList& operator=(AffectList&& other) noexcept {
        if (this != &other) {
            affects = std::move(other.affects);
            skillAffects = std::move(other.skillAffects);
            flags = other.flags;
            isLoaded = other.isLoaded;
            refreshToken = other.refreshToken;
            expiryToken = other.expiryToken;
            horseNameToken = other.horseNameToken;
            mutationTokens = std::move(other.mutationTokens);
        }
        return *this;
    }
};

// Persistent deadline, independent of clearing or replacing the live affects.

// Own only the affect/recovery scheduler here. Its callback still delegates the
// unmigrated recovery/expiry rules, but never owns a CHARACTER pointer.
struct AffectTickState {
    ecs::timers::Handle timer;
    uint64_t startingToken { 0 };
    AffectTickState() = default;
    AffectTickState(const AffectTickState&) = delete;
    AffectTickState& operator=(const AffectTickState&) = delete;
    AffectTickState(AffectTickState&& other) noexcept
        : timer(std::exchange(other.timer, {})), startingToken(std::exchange(other.startingToken, 0)) {}
    AffectTickState& operator=(AffectTickState&& other) noexcept {
        if (this != &other) {
            ecs::timers::Cancel(&timer);
            timer = std::exchange(other.timer, {});
            startingToken = std::exchange(other.startingToken, 0);
        }
        return *this;
    }
    ~AffectTickState() { ecs::timers::Cancel(&timer); }
};

struct StatusFlags {
    bool isGM : 1;
    bool isInvisible : 1;
    bool isStunned : 1;
    bool isPolymorph : 1;
    bool isDead : 1;
    bool isInvincible : 1;
    // isMountActive is about the RIDER: this player is currently riding.
    // isPet / isMount / isNewPet are about the CREATURE: this character IS
    // a pet or a mount. Opposite subjects - they were being conflated, see
    // CHARACTER::SetMount and pc_is_mount.
    bool isMountActive : 1;
    bool isPet : 1;
    bool isMount : 1;
    bool isNewPet : 1;
    bool isObserverMode : 1;
    bool hasPoisoned : 1;
    bool hasBled : 1;
    bool blockExp : 1;
    bool cannotDead : 1;
    bool detailLog : 1;
    bool monsterLog : 1;
    bool isKillerMode : 1;
    bool isSpawnState : 1;
    bool isPartyState : 1;
    bool isArenaObserver : 1;
};

struct TypedPolymorphProjection {
    uint32_t race=0;
    uint16_t powerBp=0;
    uint8_t bonus=1;
    uint32_t magnitude=0;
    bool operator==(const TypedPolymorphProjection&) const = default;
};
struct PolymorphState {
    uint32_t raceVnum;
    bool maintainStat;
};

struct ImmunityFlags {
    uint32_t flags { 0 };
};

struct AffectEventState {
    ecs::timers::Handle poisonEvent;
    ecs::timers::Handle fireEvent;
};

struct DeadTag {};
struct StunTag {};
struct ObserverModeTag {};
struct SafeZoneTag {};
struct PoisonTag {};
struct BleedTag {};
struct FireTag {};

} // namespace ecs
