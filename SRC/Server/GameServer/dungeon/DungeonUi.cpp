#include "stdafx.h"
#include "native/Runtime.hpp"
#include <nlohmann/json.hpp>
#include "DungeonUi.hpp"
#include "DungeonUiEvents.hpp"
#include "DungeonUiRules.hpp"
#include "DungeonUiState.hpp"
#include "../ecs/map/SectorQueries.hpp"
#include "LostCastleLayout.hpp"
#include "dungeon.h"
#include "../core/config.h"
#include "../core/utils.h"
#include "../ecs/Registry.hpp"
#include "../ecs/components/dungeon_admission.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/PointSystem.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/QuestSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../entity/char_manager.h"
#include "../network/db.h"
#include "../network/desc.h"
#include "../quest/questmanager.h"
#include "../quest/questlua.h"
#include "../social/party.h"
#include "../item/TypedItemOps.hpp"
#include "../item/ItemStore.hpp"
#include "../item/ItemCatalogRuntime.hpp"
#include "../item/TypedDungeonEntry.hpp"
#include "../mission/TypedMissionRuntime.hpp"
#include <item/DungeonEntryBindings.hpp>
#include <item/DungeonItems.hpp>
#include "../world/LocalWarp.hpp"
#include "../ecs/services/MapRoutingService.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/systems/AffectSystem.hpp"
#include <openssl/rand.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <memory>
#include <sstream>

namespace DungeonUi {
namespace {
namespace P=ecs::PlayerRuntime;
ecs::MapWorld* World(){auto* world=ecs::MapWorld::instance_ptr();if(world)world->MapRuntime().RequireOwner();return world;}
using Message=std::unique_ptr<SQLMsg>;
Message Query(const std::string& q,const SqlParams& p={}){return Message(DBManager::instance().DirectQueryPrepared(q.c_str(),p));}
bool Good(const Message& m){return m&&!m->uiSQLErrno&&m->Get();}
std::uint64_t N(const char* s){return s?std::strtoull(s,nullptr,10):0;}
std::string Table(const char* s){return std::string(s)+get_table_postfix();}
std::uint64_t Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
std::string Hex(std::string_view s){static const char* digits="0123456789abcdef";std::string r;for(unsigned char c:s){r+=digits[c>>4];r+=digits[c&15];}return r.empty()?"-":r;}
void Send(entt::entity e,const std::string& line){if(g_registry.valid(e)&&P::GetDesc(e))ecs::ChatSystem::Send(e,CHAT_TYPE_COMMAND,"%s",line.c_str());}
void Error(entt::entity e,const char* reason){Send(e,std::string("nx_dungeon_error 1 ")+reason);}
std::int64_t DisplayGold(entt::entity e){if(const auto* t=g_registry.valid(e)?g_registry.try_get<ecs::TypedItems>(e):nullptr){for(const auto& w:t->state.wallets)if(w.currency==auriga::item::WalletCurrency::Gold)return static_cast<std::int64_t>(w.balance);return 0;}return ecs::PointSystem::GetGold(e);}
void SendEntryTicket(entt::entity e, unsigned map)
{
    namespace item = auriga::item;
    const auto* binding = item::DungeonEntryForMap(map);
    const auto catalog = item::runtime::CurrentCatalog();
    if (!binding || !catalog)
        return;

    const auto sendTicket = [&](unsigned slot, std::string_view code)
    {
        const auto key = item::DungeonItemKey(*catalog, code);
        if (!key)
            return;

        const auto& base = catalog->Find(*key)->base;
        const auto line = "nx_dungeon_ticket 1 " + std::to_string(map) + " " + std::to_string(slot)
            + " " + std::to_string(item::PackItemKey(*key)) + " " + Hex(base.nameKey)
            + " " + Hex(base.iconAsset) + " " + Hex(base.descriptionKey);
        if (line.size() <= CHAT_MAX_LEN)
            Send(e, line);
    };
    sendTicket(0, binding->ticketCode);
    sendTicket(1, binding->alternateTicketCode);
    const auto count = TypedDungeonTicketCount(e, binding->ticketCode)
        + TypedDungeonTicketCount(e, binding->alternateTicketCode);
    Send(e, item::DungeonEntryCountCommand(map, count));
}
struct Entry {unsigned map=0,status=0,type=1,organization=0,min=1,max=120,partyMin=1,partyMax=8,x=0,y=0,cooldown=0,duration=0,entrance=0,strength=0,resistance=0,count=0;};

#ifdef ENABLE_CPP_DUNGEON_RAZOR93
bool HostsLostCastleEntrance()
{
    auto& maps = ecs::MapWorld::instance();
    return maps.MapRuntime().GeometryOf(LostCastleLayout::MapIndex) && maps.MapRuntime().GeometryOf(LostCastleLayout::LobbyMap);
}

bool HasLostCastleEntranceRoute()
{
    if (HostsLostCastleEntrance())
        return true;

    auto route = [](int map, std::uint32_t& address, std::uint16_t& port) {
        return ecs::map_routing::Resolve(
#ifdef ENABLE_GENERAL_CH
            g_bChannel,
#else
            0,
#endif
            map, address, port);
    };
    std::uint32_t lobbyAddress, castleAddress;
    std::uint16_t lobbyPort, castlePort;
    return route(LostCastleLayout::LobbyMap, lobbyAddress, lobbyPort)
        && route(LostCastleLayout::MapIndex, castleAddress, castlePort)
        && lobbyAddress == castleAddress && lobbyPort == castlePort;
}

Entry LostCastleEntry()
{
    Entry entry;
    entry.map = LostCastleLayout::MapIndex;
    entry.status = HasLostCastleEntranceRoute() ? 0 : 2;
    entry.min = LostCastleLayout::MinimumLevel;
    entry.max = LostCastleLayout::MaximumLevel;
    entry.x = LostCastleLayout::LobbyArrival.x / 100;
    entry.y = LostCastleLayout::LobbyArrival.y / 100;
    entry.entrance = LostCastleLayout::LobbyMap;
    entry.count = LostCastleLayout::TicketCount;
    return entry;
}
#endif

bool WarpToDungeonEntrance(entt::entity character, const Entry& entry)
{
    const int x = static_cast<int>(entry.x * 100);
    const int y = static_cast<int>(entry.y * 100);
#ifdef ENABLE_CPP_DUNGEON_RAZOR93
    if (entry.map == LostCastleLayout::MapIndex && !HostsLostCastleEntrance())
        return ecs::MovementSystem::WarpSet(character, x, y);
#endif
    return ecs::MovementSystem::WarpSetOnCurrentCore(character, x, y);
}

std::vector<Entry> Catalog(){
    if(NativeDungeon::Enabled()){
        std::vector<Entry> entries;
        for(const auto& row:NativeDungeon::Catalog()){
            Entry e;auto value=[&](const char* key,unsigned fallback=0){return row.value(key,fallback);};
            auto pair=[&](const char* key,unsigned& a,unsigned& b){const auto i=row.find(key);if(i!=row.end()&&i->is_array()&&i->size()==2){a=(*i)[0].get<unsigned>();b=(*i)[1].get<unsigned>();}};
            e.map=value("map_index");e.status=value("status");e.type=value("type",1);e.organization=value("organization");pair("level_limit",e.min,e.max);pair("party_member_limit",e.partyMin,e.partyMax);pair("map_coords",e.x,e.y);e.count=auriga::item::DungeonEntryForMap(e.map)?1:0;e.cooldown=value("cooldown");e.duration=value("duration");e.entrance=value("entrance_map_index");e.strength=value("strength_bonus");e.resistance=value("resistance_bonus");
            if(!e.min)e.min=1;if(!e.max)e.max=120;if(!e.partyMin)e.partyMin=1;if(!e.partyMax)e.partyMax=8;
            if(e.map&&e.x&&e.y&&e.x<20000000&&e.y<20000000)entries.push_back(e);
        }
#ifdef ENABLE_CPP_DUNGEON_RAZOR93
        std::erase_if(entries,[](const Entry& e){return e.map==LostCastleLayout::MapIndex;});entries.push_back(LostCastleEntry());
#endif
        return entries;
    }
    std::vector<Entry> entries;auto* q=quest::CQuestManager::instance_ptr();auto* l=q?q->GetLuaState():nullptr;if(!l)return entries;
    const int top=lua_gettop(l);lua_getglobal(l,"dungeonInfo");
    if(lua_istable(l,-1)){lua_pushstring(l,"table");lua_gettable(l,-2);
        if(lua_istable(l,-1))for(int i=1;i<=std::min(128,luaL_getn(l,-1));++i){lua_rawgeti(l,-1,i);if(lua_istable(l,-1)){
            auto value=[&](const char* key,unsigned fallback=0){lua_pushstring(l,key);lua_gettable(l,-2);unsigned v=lua_isnumber(l,-1)?static_cast<unsigned>(std::max(0.0,lua_tonumber(l,-1))):fallback;lua_pop(l,1);return v;};
            auto pair=[&](const char* key,unsigned& a,unsigned& b){lua_pushstring(l,key);lua_gettable(l,-2);if(lua_istable(l,-1)){lua_rawgeti(l,-1,1);a=static_cast<unsigned>(std::max(0.0,lua_tonumber(l,-1)));lua_pop(l,1);lua_rawgeti(l,-1,2);b=static_cast<unsigned>(std::max(0.0,lua_tonumber(l,-1)));lua_pop(l,1);}lua_pop(l,1);};
            Entry e;e.map=value("map_index");e.status=value("status");e.type=value("type",1);e.organization=value("organization");pair("level_limit",e.min,e.max);pair("party_member_limit",e.partyMin,e.partyMax);pair("map_coords",e.x,e.y);e.count=auriga::item::DungeonEntryForMap(e.map)?1:0;e.cooldown=value("cooldown");e.duration=value("duration");e.entrance=value("entrance_map_index");e.strength=value("strength_bonus");e.resistance=value("resistance_bonus");
            if(!e.min)e.min=1;if(!e.max)e.max=120;if(!e.partyMin)e.partyMin=1;if(!e.partyMax)e.partyMax=8;
            if(e.map&&e.x&&e.y&&e.x<20000000&&e.y<20000000)entries.push_back(e);
        }lua_pop(l,1);}}
    lua_settop(l,top);
#ifdef ENABLE_CPP_DUNGEON_RAZOR93
    std::erase_if(entries, [](const Entry& entry) { return entry.map == LostCastleLayout::MapIndex; });
    entries.push_back(LostCastleEntry());
#endif
    return entries;
}
const std::map<unsigned,std::string> cooldownFlags={{367,"monkey_tower_razor93"},{18,"owl_zone_razor93"},{355,"dungeonorchi"},{27,"slime_dungeon"},{217,"dungeon_spider"},{66,"deviltower_zone"},{218,"rune_zone"},{216,"catacombe"},{208,"dragonlair_zone"},{212,"meleylair_zone"},{351,"razador_zone"},{352,"nemere_zone"},{209,"temple_ochao"},{210,"enchanted_forest"},{373,"nightmare_zone_razor93_prepare"},{357,"dungeonpyramid_razor93"},{369,"tritontemple_razor93"},{161,"halloween2022"},{179,"vikingdungeon_zone"}};
unsigned Wait(entt::entity e,unsigned map){const auto f=cooldownFlags.find(map);return f==cooldownFlags.end()?0:static_cast<unsigned>(std::max<std::int64_t>(0,ecs::QuestSystem::GetFlag(e,f->second+".cooldown")));}
bool Open(entt::entity e,const Entry& d){return EntryOpen(d.status,ecs::PointSystem::GetLevel(e),d.min,d.max,Wait(e,d.map),Now()/1000);}
bool CanTravel(entt::entity e){return P::CanWarp(e)&&!P::IsObserverMode(e)&&!CombatSystem::IsDead(e)&&!CombatSystem::IsStun(e)&&!g_registry.all_of<ecs::TypedItemBusy>(e);}
using Member = MemberState;
using Run = RunState;
RunDirectory runs;
struct Throttle {std::uint64_t next=0,mutation=0;};
bool ActorInRun(entt::entity actor,const Run& run){
    auto* world=World();
    if(!world||!g_registry.valid(actor)||P::GetMapIndex(actor)!=int(run.map))return false;
    auto& maps=world->MapRuntime();
    if(maps.Find(run.map)!=run.source||maps.IsDraining(run.source))return false;
    const auto sector=ecs::map::queries::Owner(maps,g_registry,actor);
    const auto state=maps.ReadSector(sector);return state&&state.map==run.source;
}
Run* Current(entt::entity e){
    auto* world=World();if(!world||!g_registry.valid(e))return nullptr;
    const auto index=P::GetMapIndex(e);const auto source=world->MapRuntime().Find(index);
    const auto owner=runs.Find(g_registry,source,index);
    auto* run=owner==entt::null?nullptr:g_registry.try_get<Run>(owner);
    return run&&ActorInRun(e,*run)?run:nullptr;
}
Member* Participant(Run* run,entt::entity e){if(!run||!g_registry.valid(e)||!P::IsPC(e))return nullptr;auto m=run->members.find(P::GetPlayerID(e));return m==run->members.end()?nullptr:&m->second;}
void ResetRun(ecs::map::MapHandle source,int32_t index){if(World())runs.Reset(g_registry,source,index);}
bool MissionParticipant(entt::entity actor) {
    const auto* desc = P::GetDesc(actor);
    return desc && desc->IsPhase(PHASE_GAME) && !P::IsObserverMode(actor) &&
        !g_registry.all_of<ecs::PendingDungeonAdmission>(actor);
}
void ConfirmMissionArrival(entt::entity actor, ecs::map::MapHandle source) {
    auto* run = Current(actor);
    if (!run || run->source != source || run->finished || !Participant(run, actor) || !MissionParticipant(actor))
        return;
    const auto pid = P::GetPlayerID(actor);
    const auto party = ecs::SocialSystem::GetParty(actor);
    if (run->missionRoster.Arrive(pid, party, [&](std::set<unsigned>& invited) {
        auto collect = [&](uint32_t member) { invited.insert(member); };
        PartySystem::ForEachMember(party, collect);
    })) ++run->revision;
}
void EnterMap(entt::entity e,ecs::map::MapHandle source,int32_t map){
    auto* world=World();
    if(!world||map<10000||!g_registry.valid(e)||!P::IsPC(e))return;
    if(!source||world->MapRuntime().Find(map)!=source||world->MapRuntime().IsDraining(source))return;
    auto owner=runs.Find(g_registry,source,map);
    if(owner==entt::null){
        std::array<unsigned char,16> bytes{};if(RAND_bytes(bytes.data(),bytes.size())!=1)return;
        Run run;run.id.assign(reinterpret_cast<const char*>(bytes.data()),bytes.size());run.base=map/10000;run.started=Now();
        owner=runs.Create(g_registry,source,map,std::move(run));
    }
    auto* run=g_registry.valid(owner)?g_registry.try_get<Run>(owner):nullptr;
    if(!run||run->finished)return;
    const auto pid=P::GetPlayerID(e);if(run->members.contains(pid)||run->members.size()>=64)return;
    const auto id=run->id;const auto base=run->base;
    Member member;member.pid=pid;member.level=ecs::PointSystem::GetLevel(e);member.race=P::GetRaceNum(e);member.name=P::GetName(e);member.gold=DisplayGold(e);
    auto best=Query("SELECT time FROM "+Table("dungeon_ranking")+" WHERE pid=? AND dungeon_index=?",{SqlParam::UInt(pid),SqlParam::UInt(base)});if(Good(best)&&best->Get()->uiNumRows)member.oldBest=static_cast<unsigned>(N(best->Get()->FetchRow()[0]));
    auto ownBest=Query("SELECT MIN(r.elapsed) FROM dungeon_ui_run r JOIN dungeon_ui_member m ON m.run_id=r.id WHERE r.dungeon=? AND m.pid=?",{SqlParam::UInt(base),SqlParam::UInt(pid)});if(Good(ownBest)&&ownBest->Get()->uiNumRows){auto previous=static_cast<unsigned>(N(ownBest->Get()->FetchRow()[0]));if(previous&&(!member.oldBest||previous<member.oldBest))member.oldBest=previous;}
    // Show announces entry before committing spatial membership. Preserve that
    // timing, while rejecting callbacks that replaced the destination or actor.
    if(!g_registry.valid(e)||P::GetPlayerID(e)!=pid||world->MapRuntime().Find(map)!=source||world->MapRuntime().IsDraining(source)||runs.Find(g_registry,source,map)!=owner)return;
    run=g_registry.try_get<Run>(owner);if(!run||run->id!=id||run->finished)return;
    if(run->members.emplace(pid,std::move(member)).second)++run->revision;
}
void CompleteMap(ecs::map::MapHandle source,int32_t map){
    auto* world=World();if(!world||!source||world->MapRuntime().Find(map)!=source)return;
    const auto owner=runs.Find(g_registry,source,map);
    if(owner==entt::null)return;
    const auto catalog=Catalog();
    if(runs.Find(g_registry,source,map)!=owner||world->MapRuntime().Find(map)!=source||world->MapRuntime().IsDraining(source))return;
    const auto* live=g_registry.try_get<Run>(owner);if(!live||live->finished)return;
    auto run=*live;const auto revision=run.revision;
    run.finished=Now();run.elapsed=std::max<std::uint64_t>(1,(run.finished-run.started)/1000);run.due=run.finished+2000;
    unsigned limit=0;for(const auto& entry:catalog)if(entry.map==run.base)limit=entry.duration;
    const auto modes = run.missionRoster.Finish([&](unsigned pid) -> std::optional<entt::entity> {
        const auto actor = P::FindByPlayerID(pid);
        if (!ActorInRun(actor, run) || !MissionParticipant(actor)) return std::nullopt;
        return ecs::SocialSystem::GetParty(actor);
    });
    for (const auto& [pid, mode] : modes) run.members.at(pid).missionMode = mode;
    for(auto at=run.members.begin();at!=run.members.end();){auto actor=P::FindByPlayerID(at->first);if(!ActorInRun(actor,run)){at=run.members.erase(at);continue;}at->second.delta=DisplayGold(actor)-at->second.gold;run.deaths+=at->second.deaths;++at;}
    run.grade=Grade(run.elapsed,limit,run.deaths);for(auto& [pid,member]:run.members)member.record=!member.oldBest||run.elapsed<member.oldBest;
    auto* current=g_registry.valid(owner)?g_registry.try_get<Run>(owner):nullptr;
    if(current&&current->source==source&&current->revision==revision){++run.revision;*current=std::move(run);}
}
void Damage(entt::entity a,entt::entity v,std::uint64_t amount){auto* run=Current(v);if(!run||run->finished||!ActorInRun(a,*run))return;
    if(!P::IsPC(v)){if(auto* member=Participant(run,a)){member->damage=Add(member->damage,amount);member->highest=std::max(member->highest,amount);++run->revision;}}
    else if(auto* member=Participant(run,v)){member->taken=Add(member->taken,amount);++run->revision;}
}
void Death(entt::entity actor){auto* run=Current(actor);if(!run||run->finished)return;if(auto* member=Participant(run,actor))++member->deaths;else if(!P::IsPC(actor))++run->monsters;++run->revision;}
void Healing(entt::entity actor,entt::entity target,std::uint64_t amount){auto* run=Current(actor);if(!run||run->finished||!ActorInRun(target,*run)||!Participant(run,target)||!AffectSystem::IsLoaded(target))return;if(auto* member=Participant(run,actor)){member->healing=Add(member->healing,amount);++run->revision;}}
void Loot(std::string_view id,unsigned pid,std::uint64_t key,unsigned level,unsigned count){
    if(!World()||id.size()!=16)return;
    if(CreditRunLoot(g_registry,id,pid,key,level,count,Now()))return;
    // A confirmed grant can outlive the character login and retired instance.
    // Attribute it to its captured server run, never to a later dungeon/map.
    Query("INSERT INTO dungeon_ui_loot(run_id,pid,item_key,refinement,count) SELECT run_id,pid,?,?,? FROM dungeon_ui_member WHERE run_id=? AND pid=? ON DUPLICATE KEY UPDATE count=count+VALUES(count)",{SqlParam::UInt(key),SqlParam::UInt(level),SqlParam::UInt(count),SqlParam::Blob(std::string(id)),SqlParam::UInt(pid)});
}
bool Persist(Run& r){
    SqlTransaction tx;tx.push_back({"INSERT INTO dungeon_ui_run(id,dungeon,started_at,completed_at,elapsed,monsters,deaths,grade) VALUES(?,?,TIMESTAMPADD(MICROSECOND,?*1000,CAST('1970-01-01' AS DATETIME)),TIMESTAMPADD(MICROSECOND,?*1000,CAST('1970-01-01' AS DATETIME)),?,?,?,?) ON DUPLICATE KEY UPDATE id=VALUES(id)",{SqlParam::Blob(r.id),SqlParam::UInt(r.base),SqlParam::UInt(r.started),SqlParam::UInt(r.finished),SqlParam::UInt(r.elapsed),SqlParam::UInt(r.monsters),SqlParam::UInt(r.deaths),SqlParam::UInt(r.grade)},{},{}});
    for(auto& [pid,m]:r.members){auto e=P::FindByPlayerID(pid);auto active=runs.Find(g_registry,r.source,r.map);if(r.active&&active!=entt::null&&g_registry.get<Run>(active).id==r.id&&ActorInRun(e,r))m.delta=DisplayGold(e)-m.gold;
        tx.push_back({"INSERT INTO dungeon_ui_member(run_id,pid,name,level,race,damage,healing,taken,highest,deaths,experience,yang_delta,is_record,mission_mode) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON DUPLICATE KEY UPDATE experience=VALUES(experience),yang_delta=VALUES(yang_delta)",{SqlParam::Blob(r.id),SqlParam::UInt(pid),SqlParam::Blob(m.name),SqlParam::UInt(m.level),SqlParam::UInt(m.race),SqlParam::UInt(m.damage),SqlParam::UInt(m.healing),SqlParam::UInt(m.taken),SqlParam::UInt(m.highest),SqlParam::UInt(m.deaths),SqlParam::UInt(m.xp),SqlParam::Int(m.delta),SqlParam::UInt(m.record?1:0),SqlParam::UInt(static_cast<unsigned>(m.missionMode))},{},{}});
        for(auto [key,count]:m.loot)tx.push_back({"INSERT INTO dungeon_ui_loot(run_id,pid,item_key,refinement,count) VALUES(?,?,?,?,?) ON DUPLICATE KEY UPDATE count=VALUES(count)",{SqlParam::Blob(r.id),SqlParam::UInt(pid),SqlParam::UInt(key.first),SqlParam::UInt(key.second),SqlParam::UInt(count)},{},{}});
    }
    Message result(DBManager::instance().DirectTransactionPrepared(std::move(tx)));return result&&result->transactionOutcome==SqlTransactionOutcome::Committed;
}
void Info(entt::entity e){auto catalog=Catalog();if(catalog.empty()){Error(e,"unavailable");return;}Send(e,"CleanDungeonInfo");for(const auto& d:catalog){
    std::uint64_t completed=0,fastest=0,highest=0;auto m=Query("SELECT completed,time,damage FROM "+Table("dungeon_ranking")+" WHERE pid=? AND dungeon_index=?",{SqlParam::UInt(P::GetPlayerID(e)),SqlParam::UInt(d.map)});if(Good(m)&&m->Get()->uiNumRows){auto row=m->Get()->FetchRow();completed=N(row[0]);fastest=N(row[1]);highest=N(row[2]);}
    auto recent=Query("SELECT COUNT(*),MIN(r.elapsed),MAX(m.highest) FROM dungeon_ui_member m JOIN dungeon_ui_run r ON r.id=m.run_id WHERE m.pid=? AND r.dungeon=?",{SqlParam::UInt(P::GetPlayerID(e)),SqlParam::UInt(d.map)});if(Good(recent)&&recent->Get()->uiNumRows){auto row=recent->Get()->FetchRow();completed=std::max(completed,N(row[0]));const auto best=N(row[1]);if(best&&(!fastest||best<fastest))fastest=best;highest=std::max(highest,N(row[2]));}
    // Keep the reserved slot in the existing row. Ticket identities arrive
    // separately as typed catalog keys.
    std::ostringstream line;line<<"UpdateDungeonInfo "<<d.status<<' '<<Wait(e,d.map)<<' '<<d.type<<' '<<d.organization<<' '<<d.min<<' '<<d.max<<' '<<d.partyMin<<' '<<d.partyMax<<' '<<d.map<<' '<<d.x<<' '<<d.y<<' '<<d.cooldown<<' '<<d.duration<<' '<<d.entrance<<' '<<d.strength<<' '<<d.resistance<<" 0 "<<d.count<<' '<<completed<<' '<<fastest<<' '<<highest;Send(e,line.str());
    if (d.count)
        SendEntryTicket(e, d.map);
    }Send(e,"nx_dungeon_ready 1 "+std::to_string(P::GetPlayerID(e))+" "+std::to_string(Now()/1000));
}
std::string Eligible(){return " FROM dungeon_ui_member m JOIN dungeon_ui_run r ON r.id=m.run_id JOIN "+Table("player")+" p ON p.id=m.pid JOIN account.account a ON a.id=p.account_id WHERE r.dungeon=? AND r.completed_at>=DATE_SUB(UTC_DATE(),INTERVAL WEEKDAY(UTC_DATE()) DAY) AND a.status='OK' AND p.name NOT IN(SELECT mName FROM common.gmlist) ";}
void Ranking(entt::entity e,unsigned map,unsigned metric){
    const char* order=metric==1?"completed DESC,elapsed ASC,pid ASC":metric==3?"highest DESC,elapsed ASC,pid ASC":"elapsed ASC,highest DESC,pid ASC";
    const std::string grouped="SELECT m.pid,HEX(p.name) name,p.level,p.job race,COUNT(*) completed,MIN(r.elapsed) elapsed,MAX(m.highest) highest"+Eligible()+" GROUP BY m.pid,p.name,p.level,p.job";
    auto rows=Query("SELECT pid,name,level,race,completed,elapsed,highest,ROW_NUMBER() OVER(ORDER BY "+std::string(order)+") position FROM ("+grouped+") ranked ORDER BY "+order+" LIMIT 100",{SqlParam::UInt(map)});
    auto mine=Query("SELECT * FROM (SELECT pid,name,level,race,completed,elapsed,highest,ROW_NUMBER() OVER(ORDER BY "+std::string(order)+") position FROM ("+grouped+") grouped) ranked WHERE pid=?",{SqlParam::UInt(map),SqlParam::UInt(P::GetPlayerID(e))});
    if(!Good(rows)||!Good(mine)){Error(e,"unavailable");return;}
    Send(e,"nx_dungeon_rank_begin 1 "+std::to_string(map)+" "+std::to_string(metric));
    auto emit=[&](const Message& result,bool own){for(unsigned i=0;i<result->Get()->uiNumRows;++i){auto row=result->Get()->FetchRow();std::ostringstream line;line<<"nx_dungeon_rank_row 1 "<<(own?1:0)<<' '<<N(row[7])<<' '<<N(row[0])<<' '<<row[1]<<' '<<N(row[2])<<' '<<N(row[3])<<' '<<N(row[4])<<' '<<N(row[5])<<' '<<N(row[6]);Send(e,line.str());}};
    emit(rows,false);emit(mine,true);Send(e,"nx_dungeon_rank_end 1");
}
void Result(entt::entity e){
    Send(e,"nx_dungeon_ready 1 "+std::to_string(P::GetPlayerID(e))+" "+std::to_string(Now()/1000));
    auto head=Query("SELECT HEX(r.id),r.dungeon,r.elapsed,r.monsters,r.deaths,r.grade,m.experience,m.yang_delta,(SELECT COUNT(*) FROM dungeon_ui_member t WHERE t.run_id=r.id),m.is_record FROM dungeon_ui_run r JOIN dungeon_ui_member m ON m.run_id=r.id WHERE m.pid=? ORDER BY r.completed_at DESC,r.id DESC LIMIT 1",{SqlParam::UInt(P::GetPlayerID(e))});
    if(!Good(head)){Error(e,"unavailable");return;}if(!head->Get()->uiNumRows){Error(e,"no_result");return;}auto h=head->Get()->FetchRow();std::string id=h[0];
    auto members=Query("SELECT pid,HEX(name),level,race,damage,healing,taken,highest,deaths FROM dungeon_ui_member WHERE run_id=UNHEX(?) ORDER BY damage DESC,pid ASC LIMIT 64",{SqlParam::Text(id)});
    auto loot=Query("SELECT item_key,refinement,count FROM dungeon_ui_loot WHERE run_id=UNHEX(?) AND pid=? ORDER BY item_key,refinement LIMIT 128",{SqlParam::Text(id),SqlParam::UInt(P::GetPlayerID(e))});
    if(!Good(members)||!Good(loot)){Error(e,"unavailable");return;}
    std::ostringstream line;line<<"nx_dungeon_result_begin 1 "<<id;for(unsigned n=1;n<10;++n)line<<' '<<h[n];Send(e,line.str());
    for(unsigned i=0;i<members->Get()->uiNumRows;++i){auto row=members->Get()->FetchRow();std::ostringstream body;body<<"nx_dungeon_result_member 1";for(int n=0;n<9;++n)body<<' '<<row[n];Send(e,body.str());}
    for(unsigned i=0;i<loot->Get()->uiNumRows;++i){auto row=loot->Get()->FetchRow();Send(e,"nx_dungeon_result_loot 1 "+std::string(row[0])+" "+row[1]+" "+row[2]);}
    Send(e,"nx_dungeon_result_end 1");
}
void Team(entt::entity e,const Entry& entry,bool toggle){
    if(!g_registry.valid(e))return;
    const auto* previous=g_registry.try_get<RecruitState>(e);
    if(toggle){
        if(previous&&previous->map==entry.map)g_registry.remove<RecruitState>(e);
        else{if(!Open(e,entry)||P::GetMapIndex(e)>=10000){Error(e,"blocked");return;}g_registry.emplace_or_replace<RecruitState>(e,entry.map,Now()+300000);}
    }
    const auto* selected=g_registry.valid(e)?g_registry.try_get<RecruitState>(e):nullptr;
    Send(e,"nx_dungeon_team_begin 1 "+std::to_string(entry.map)+" "+std::to_string(selected&&selected->map==entry.map?1:0));
    std::vector<entt::entity> peers;for(const auto peer:g_registry.view<RecruitState>())peers.push_back(peer);
    unsigned count=0;
    for(const auto peer:peers){
        if(!g_registry.valid(e))break;
        const auto* row=g_registry.valid(peer)?g_registry.try_get<RecruitState>(peer):nullptr;
        if(!row||row->map!=entry.map||row->expires<=Now()||!P::IsPC(peer)||!P::GetDesc(peer)||P::GetMapIndex(peer)>=10000||!Open(peer,entry)||P::GetEmpire(peer)!=P::GetEmpire(e))continue;
        const auto leader=ecs::SocialSystem::GetPartyLeader(peer);if(leader!=entt::null&&leader!=peer)continue;
        const auto line="nx_dungeon_team_row 1 "+std::to_string(P::GetPlayerID(peer))+" "+Hex(P::GetName(peer))+" "+std::to_string(ecs::PointSystem::GetLevel(peer))+" "+std::to_string(P::GetRaceNum(peer));
        Send(e,line);if(++count>=32)break;
    }
    Send(e,"nx_dungeon_team_end 1");
}
}
void Tick(){
    if(!World())return;
    Events::enterMap=&EnterMap;Events::arrive=&ConfirmMissionArrival;Events::completeMap=&CompleteMap;Events::resetMap=&ResetRun;
    Events::damage=&Damage;Events::death=&Death;Events::healing=&Healing;Events::loot=&Loot;
    Events::context=+[](entt::entity actor){auto* run=Current(actor);return Participant(run,actor)?run->id:std::string{};};
    Events::experience=+[](entt::entity actor,std::uint64_t amount){auto* run=Current(actor);if(auto* member=Participant(run,actor)){member->xp=Add(member->xp,amount);++run->revision;if(run->finished){run->saved=false;run->due=std::max(run->due,Now()+500);}}};
    const auto now=Now();
    std::vector<entt::entity> pending;for(auto owner:g_registry.view<Run>())pending.push_back(owner);
    for(const auto owner:pending){
        auto* live=g_registry.valid(owner)?g_registry.try_get<Run>(owner):nullptr;
        if(!live)continue;
        auto* world=World();
        if(live->active&&(!world||world->MapRuntime().Find(live->map)!=live->source||world->MapRuntime().IsDraining(live->source))){
            runs.Reset(g_registry,live->source,live->map);live=g_registry.valid(owner)?g_registry.try_get<Run>(owner):nullptr;
        }
        if(!live||!live->finished||live->saved||now<live->due)continue;
        auto snapshot=*live;const auto revision=snapshot.revision;
        const bool saved=Persist(snapshot);
        live=g_registry.valid(owner)?g_registry.try_get<Run>(owner):nullptr;
        if(!live||live->id!=snapshot.id||live->revision!=revision)continue;
        snapshot.saved=saved;snapshot.due=now+5000;++snapshot.revision;*live=std::move(snapshot);
        if(!saved)continue;
        const bool announce=!live->announced||!live->active;const auto id=live->id;
        std::vector<unsigned> recipients;
        for(const auto& [pid,member]:live->members) {
            recipients.push_back(pid);
            if (!live->announced && member.missionMode != MissionMode::None)
                TypedMissionDungeonResultSaved(P::FindByPlayerID(pid));
        }
        live->announced=true;++live->revision;
        if(!live->active)g_registry.destroy(owner);
        if(announce)for(const auto pid:recipients){const auto actor=P::FindByPlayerID(pid);if(g_registry.valid(actor))Send(actor,"nx_dungeon_completed 1 "+Hex(id));}
    }
    std::vector<entt::entity> recruits;for(const auto actor:g_registry.view<RecruitState>())recruits.push_back(actor);
    for(const auto actor:recruits){const auto* row=g_registry.valid(actor)?g_registry.try_get<RecruitState>(actor):nullptr;if(row&&(row->expires<=now||!P::GetDesc(actor)||P::GetMapIndex(actor)>=10000))g_registry.remove<RecruitState>(actor);}
}
void Handle(entt::entity e,const char* argument){
    if(!World()||!g_registry.valid(e)||!P::GetDesc(e))return;std::istringstream input(argument?argument:"");std::string action,a,b,extra;input>>action>>a>>b>>extra;
    if(action=="answer"&&!a.empty()&&!b.empty()&&extra.empty()){if(!NativeDungeon::Answer(e,a,b))Error(e,"stale");return;}
    const auto throttle=g_registry.get_or_emplace<Throttle>(e);if(!g_registry.valid(e)||!g_registry.all_of<Throttle>(e))return;auto now=Now();if(now<throttle.next){Error(e,"throttle");return;}g_registry.get<Throttle>(e).next=now+150;
    if(action=="info"&&a.empty()){Info(e);return;}if(action=="result"&&a.empty()){Result(e);return;}
    unsigned map=0,metric=0;if(!Parse(a,map)||!extra.empty()){Error(e,"invalid");return;}auto catalog=Catalog();auto d=std::ranges::find(catalog,map,&Entry::map);if(d==catalog.end()){Error(e,"invalid");return;}
    if(action=="rank"&&Parse(b,metric)&&metric>=1&&metric<=3){Ranking(e,map,metric);return;}
    if(action=="teams"&&b.empty()){Team(e,*d,false);return;}
    if(action=="team"&&b.empty()){if(now<throttle.mutation){Error(e,"throttle");return;}g_registry.get<Throttle>(e).mutation=now+1000;Team(e,*d,true);return;}
    if(action=="join"&&Parse(b,metric)){
        auto peer=P::FindByPlayerID(metric);const auto* r=g_registry.valid(peer)?g_registry.try_get<RecruitState>(peer):nullptr;if(!r||r->map!=map||r->expires<=now||peer==e||!g_registry.valid(peer)||!CanTravel(e)||!Open(e,*d)||!Open(peer,*d)){Error(e,"blocked");return;}
        auto own=ecs::SocialSystem::GetPartyLeader(e),other=ecs::SocialSystem::GetPartyLeader(peer);if(own!=entt::null&&own!=e){Error(e,"blocked");return;}
        if(own==e){if(other!=entt::null){Error(e,"blocked");return;}ecs::SocialSystem::PartyInvite(e,peer);}else if(other==peer){if(!ecs::SocialSystem::RequestToParty(e,peer)){Error(e,"blocked");return;}}else ecs::SocialSystem::PartyInvite(e,peer);
        Send(e,"nx_dungeon_action 1 invited");return;
    }
    if(action=="warp"&&b.empty()){
        if(now<throttle.mutation||!CanTravel(e)||!Open(e,*d)){Error(e,"blocked");return;}
        if(P::GetMapIndex(e)>=10000){auto* r=Current(e);if(!r||!r->finished){Error(e,"blocked");return;}}
        g_registry.get<Throttle>(e).mutation=now+5000;if(!WarpToDungeonEntrance(e,*d)){Error(e,"warp");return;}if(g_registry.valid(e))g_registry.remove<RecruitState>(e);Send(e,"nx_dungeon_action 1 warped");return;
    }
    if(action=="retry"&&b.empty()){
        auto* r=Current(e);if(now<throttle.mutation||!r||!r->finished||r->base!=map||!r->members.contains(P::GetPlayerID(e))){Error(e,"blocked");return;}
        auto party=ecs::SocialSystem::GetParty(e);if(party!=entt::null&&PartySystem::GetLeaderPID(party)!=P::GetPlayerID(e)){Error(e,"leader");return;}
        std::vector<entt::entity> members;bool ready=true;
        for(auto [pid,m]:r->members){auto member=P::FindByPlayerID(pid);if(!g_registry.valid(member)||!P::GetDesc(member)||P::GetMapIndex(member)!=P::GetMapIndex(e)||ecs::SocialSystem::GetParty(member)!=party||!CanTravel(member)||!Open(member,*d)){ready=false;break;}members.push_back(member);}
        if(!ready||members.empty()){Error(e,"team_not_ready");return;}
        if(party!=entt::null){unsigned online=0;auto count=[&](entt::entity){++online;};PartySystem::ForEachOnlineMember(party,count);if(online!=members.size()){Error(e,"team_not_ready");return;}}
        g_registry.get<Throttle>(e).mutation=now+5000;for(auto member:members)if(!WarpToDungeonEntrance(member,*d))Error(member,"warp");
        Send(e,"nx_dungeon_action 1 warped");return;
    }
    if(action=="exit"&&b.empty()){auto* r=Current(e);if(!r||!r->finished||r->base!=map||!CanTravel(e)){Error(e,"blocked");return;}ecs::MovementSystem::ExitToSavedLocation(e);Send(e,"nx_dungeon_action 1 exited");return;}
    Error(e,"invalid");
}
}
