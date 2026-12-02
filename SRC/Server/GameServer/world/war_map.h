#pragma once
#include "constants.h"
#include "../ecs/map/MapBootstrap.hpp"
#include "../ecs/map/MapActivityHandle.hpp"
#include "../ecs/Registry.hpp"
#include "guild.h"
#include <array>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

enum EWarMapTypes { WAR_MAP_TYPE_NORMAL, WAR_MAP_TYPE_FLAG };
struct TWarMapInfo {
    uint8_t bType{};
    int32_t lMapIndex{};
    PIXEL_POSITION posStart[3]{};
};
namespace warmap {
enum {
    WAR_FLAG_VNUM_START = 20035, WAR_FLAG_VNUM_END = 20037,
    WAR_FLAG_VNUM0 = 20035, WAR_FLAG_VNUM1 = 20036, WAR_FLAG_VNUM2 = 20037,
    WAR_FLAG_BASE_VNUM = 20038
};
inline bool IsWarFlag(uint32_t vnum) { return vnum >= WAR_FLAG_VNUM_START && vnum <= WAR_FLAG_VNUM_END; }
inline bool IsWarFlagBase(uint32_t vnum) { return vnum == WAR_FLAG_BASE_VNUM; }
}
namespace ecs {
struct WarMapTeam {
    uint32_t guildId{};
    int memberCount{}, potionPrice{}, score{};
    entt::entity flag{entt::null}, flagBase{entt::null};
    std::set<uint32_t> joiners;
};
struct WarMapState {
    map::MapHandle instance{};
    TWarMapInfo info{};
    TGuildWarInfo warInfo{};
    std::array<WarMapTeam, 2> teams;
    std::unordered_set<entt::entity> members;
    // Capture the admission side once; guild/observer changes cannot decrement
    // a different team's count when the actor subsequently leaves.
    std::unordered_map<entt::entity, uint8_t> memberSides;
    activity::Handle beginEvent{}, timeoutEvent{}, endEvent{}, resetFlagEvent{};
    int observerCount{};
    uint32_t startTime{};
    bool ended{}, timedOut{}, destroying{}, scoreRequested{};
};
}
namespace WarMapSystem {
ecs::WarMapState* Find(entt::entity war);
bool IsValid(entt::entity war);
ecs::map::MapHandle InstanceHandle(entt::entity war);
entt::entity Create(ecs::map::PublishedMap instance, const TGuildWarInfo& info,
    const TWarMapInfo& mapInfo, uint32_t firstGuild, uint32_t secondGuild);
void Initialize(entt::entity war);
void Destroy(entt::entity war);
void SetMemberMap(entt::entity actor, entt::entity war);
entt::entity GetMemberMap(entt::entity actor);
bool GetTeamIndex(entt::entity war, uint32_t guild, uint8_t& side);
void IncMember(entt::entity war, entt::entity actor);
void DecMember(entt::entity war, entt::entity actor);
CGuild* GetGuild(entt::entity war, uint8_t side);
uint32_t GetGuildID(entt::entity war, uint8_t side);
uint8_t GetType(entt::entity war);
int32_t GetMapIndex(entt::entity war);
uint32_t GetGuildOpponent(entt::entity war, entt::entity actor);
uint32_t GetWinnerGuild(entt::entity war);
void Draw(entt::entity war);
void Timeout(entt::entity war);
void CheckWarEnd(entt::entity war);
bool SetEnded(entt::entity war);
void ExitAll(entt::entity war);
void UpdateScore(entt::entity war, uint32_t firstGuild, int firstScore, uint32_t secondGuild, int secondScore);
bool CheckScore(entt::entity war);
int GetRewardGold(entt::entity war, uint8_t winner);
void Packet(entt::entity war, const void* data, int size);
#ifdef TEXTS_IMPROVEMENT
void Notice(entt::entity war, uint8_t type, uint32_t index, const char* format, ...);
#endif
void SendWarPacket(entt::entity war, LPDESC desc);
void SendScorePacket(entt::entity war, uint8_t side, LPDESC desc = nullptr);
void OnKill(entt::entity war, entt::entity killer, entt::entity victim);
void AddFlag(entt::entity war, uint8_t side, uint32_t x = 0, uint32_t y = 0);
void AddFlagBase(entt::entity war, uint8_t side, uint32_t x = 0, uint32_t y = 0);
void RemoveFlag(entt::entity war, uint8_t side);
bool IsFlagOnBase(entt::entity war, uint8_t side);
void ResetFlag(entt::entity war);
}
class CWarMapManager : public singleton<CWarMapManager> {
public:
    CWarMapManager();
    virtual ~CWarMapManager();
    bool LoadWarMapInfo(const char* filename);
    bool IsWarMap(int32_t index);
    const TWarMapInfo* GetWarMapInfo(int32_t index);
    bool GetStartPosition(int32_t index, uint8_t side, PIXEL_POSITION& position);
    int32_t CreateWarMap(const TGuildWarInfo& info, uint32_t firstGuild, uint32_t secondGuild);
    void DestroyWarMap(entt::entity war);
    void OnMapDrained(ecs::map::MapHandle instance);
    entt::entity Find(int32_t index);
    int CountWarMap();
    void OnShutdown();
    template<class Func> Func for_each(Func function) {
        std::vector<entt::entity> snapshot;
        for (const auto& [index, war] : maps_) if (WarMapSystem::IsValid(war)) snapshot.push_back(war);
        for (auto war : snapshot) if (WarMapSystem::IsValid(war)) function(war);
        return function;
    }
private:
    std::map<int32_t, TWarMapInfo> definitions_;
    std::map<int32_t, entt::entity> maps_;
    entt::scoped_connection memberDestroyed_;
    void MemberDestroyed(entt::registry& actors, entt::entity actor);
};
