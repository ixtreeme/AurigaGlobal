#pragma once
#include "../ecs/map/MapHandles.hpp"
#include "DungeonUiRules.hpp"
#include <entt/entt.hpp>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace DungeonUi {
enum class MissionMode : uint8_t { None, Solo, Group };

// Keep the founding party and its generation even when players leave, relog or
// regroup. Only actual, ticket-confirmed arrivals participate in this roster.
struct MissionRoster {
    entt::entity party{entt::null};
    std::set<unsigned> invited, arrived, admitted;

    template<class PartyMembers>
    bool Arrive(unsigned pid, entt::entity entryParty, PartyMembers&& members) {
        if (!arrived.insert(pid).second) return false;
        if (arrived.size() == 1) {
            party = entryParty;
            if (party != entt::null) members(invited);
        }
        if (entryParty == party && (party == entt::null || invited.contains(pid)))
            admitted.insert(pid);
        return true;
    }

    // Missing means absent or ineligible. A present solo player has a null party.
    template<class PresentParty>
    std::map<unsigned, MissionMode> Finish(PresentParty&& present) const {
        std::map<unsigned, MissionMode> result;
        if (party == entt::null && arrived.size() != 1) return result;
        for (const auto pid : admitted) {
            const auto current = present(pid);
            if (current && *current == party)
                result.emplace(pid, party == entt::null ? MissionMode::Solo : MissionMode::Group);
        }
        if (party != entt::null && result.size() < 2) result.clear();
        return result;
    }
};

struct MemberState {
    unsigned pid{}, level{}, race{}, deaths{}, oldBest{};
    bool record{};
    MissionMode missionMode{MissionMode::None};
    std::string name;
    uint64_t damage{}, healing{}, taken{}, highest{}, xp{};
    int64_t gold{}, delta{};
    std::map<std::pair<uint64_t, unsigned>, uint64_t> loot;
};
struct RunState {
    static constexpr bool in_place_delete = true;
    std::string id;
    ecs::map::MapHandle source;
    unsigned map{}, base{}, elapsed{}, monsters{}, deaths{}, grade{};
    uint64_t started{}, finished{}, due{}, revision{1};
    bool saved{}, announced{}, active{true};
    std::map<unsigned, MemberState> members;
    MissionRoster missionRoster;
};
struct RecruitState { unsigned map{}; uint64_t expires{}; };

// Non-owning directory only. Authoritative active and pending archived results
// remain ECS components, including after a map's generation is retired.
class RunDirectory {
public:
    entt::entity Find(const entt::registry& actors, ecs::map::MapHandle source, int index) const {
        const auto found = values_.find(index);
        if (!source || found == values_.end() || !actors.valid(found->second)) return entt::null;
        const auto* run = actors.try_get<RunState>(found->second);
        return run && run->active && run->source == source && run->map == unsigned(index) ? found->second : entt::null;
    }
    bool Reset(entt::registry& actors, ecs::map::MapHandle source, int index) {
        const auto entity = Find(actors, source, index);
        if (entity == entt::null) return false;
        values_.erase(index);
        auto& run = actors.get<RunState>(entity);
        if (run.finished && !run.saved) { run.active = false; ++run.revision; }
        else actors.destroy(entity);
        return true;
    }
    entt::entity Create(entt::registry& actors, ecs::map::MapHandle source, int index, RunState run) {
        if (!source || index < 10000) return entt::null;
        if (const auto current = Find(actors, source, index); current != entt::null) return current;
        if (const auto old = values_.find(index); old != values_.end()) {
            const auto entity = old->second;
            const auto* previous = actors.valid(entity) ? actors.try_get<RunState>(entity) : nullptr;
            if (previous) {
                const auto oldSource = previous->source;
                if (!Reset(actors, oldSource, index)) values_.erase(index);
            } else values_.erase(index);
            // Reset/destruction observers may already have published a winner.
            if (values_.contains(index)) return Find(actors, source, index);
        }
        run.source = source; run.map = unsigned(index); run.active = true;
        const auto expectedId = run.id;
        const auto entity = actors.create();
        const auto discardOwned = [&] {
            if (!actors.valid(entity)) return;
            const auto* current = actors.try_get<RunState>(entity);
            if (!current || (current->id == expectedId && current->source == source && current->map == unsigned(index)))
                actors.destroy(entity);
        };
        try {
            // push publishes construction without fetching a component reference after
            // observers run: the observer may have removed it or destroyed its owner.
            actors.storage<RunState>().push(entity, &run);
            const auto* current = actors.valid(entity) ? actors.try_get<RunState>(entity) : nullptr;
            if (!current || !current->active || current->source != source || current->map != unsigned(index)) {
                discardOwned(); return Find(actors, source, index);
            }
            if (!values_.emplace(index, entity).second) {
                discardOwned(); return Find(actors, source, index);
            }
        } catch (...) { discardOwned(); throw; }
        return entity;
    }
private:
    std::map<int, entt::entity> values_;
};

inline bool CreditRunLoot(entt::registry& actors, std::string_view id, unsigned pid,
    uint64_t key, unsigned level, unsigned count, uint64_t now) {
    if (id.size() != 16 || !count) return false;
    for (auto [entity, run] : actors.view<RunState>().each()) {
        if (run.id != id) continue;
        const auto member = run.members.find(pid);
        if (member == run.members.end()) return true;
        auto& total = member->second.loot[{key, level}]; total = Add(total, count);
        if (run.finished) { run.saved = false; run.due = std::max(run.due, now + 500); }
        ++run.revision;
        return true;
    }
    return false;
}
}
