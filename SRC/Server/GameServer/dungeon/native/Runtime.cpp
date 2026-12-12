#include "stdafx.h"
#include "Runtime.hpp"
#include "Program.hpp"
#include "Entrances.hpp"
#include "SourceCutover.hpp"
#include "../dungeon.h"
#include "../DungeonUiEvents.hpp"
#include "../../core/locale_service.h"
#include "../../core/locale.hpp"
#include "../../core/config.h"
#include "../../core/utils.h"
#include "../../command/cmd.h"
#include "../../ecs/Registry.hpp"
#include "../../ecs/CharacterAccessors.hpp"
#include "../../ecs/SpatialHelpers.hpp"
#include "../../ecs/map/MapIndex.hpp"
#include "../../ecs/components/quest_components.hpp"
#include "../../ecs/components/status_components.hpp"
#include "../../entity/char_interface.hpp"
#include "../../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../ecs/systems/PointSystem.hpp"
#include "../../ecs/systems/MovementSystem.hpp"
#include "../../ecs/systems/CombatSystem.hpp"
#include "../../ecs/systems/AffectSystem.hpp"
#include "../../ecs/systems/QuestSystem.hpp"
#include "../../ecs/systems/SocialSystem.hpp"
#include "../../entity/char_manager.h"
#include "../../entity/mob_manager.h"
#include "../../network/desc.h"
#include "../../quest/questmanager.h"
#include "../../quest/questlua.h"
#include "../../social/party.h"
#include "../../guild/guild.h"
#include "../../item/TypedDungeonEntry.hpp"
#include "../../item/TypedDungeonActions.hpp"
#include "../../item/TypedQuestItems.hpp"
#include "../../item/TypedDrops.hpp"
#include "../../item/TypedLoot.hpp"
#include "../../item/ItemBackendState.hpp"
#include "../../ecs/systems/ChatSystem.hpp"
#include "../DungeonRanking.hpp"
#include "../../item/ItemCatalogRuntime.hpp"
#include <item/DungeonEntryBindings.hpp>
#include <Core/Logging.hpp>
#include <nlohmann/json.hpp>
#include <openssl/sha.h>
#include <charconv>
#include <chrono>
#include <deque>
#include <fstream>
#include <set>
#include <sstream>

namespace NativeDungeon {
namespace {
namespace n=auriga::dungeon::native;
namespace P=ecs::PlayerRuntime;
namespace it=auriga::item;
using V=n::Value;
using O=n::Operation;
nlohmann::json configuration;
std::string frozenConfiguration;
bool enabled=false;
std::set<std::string,std::less<>> activeScripts;
std::uint64_t nextNonce=0;
std::int64_t Now(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
std::string Hex(std::string_view value){static constexpr char digits[]="0123456789abcdef";std::string out;out.reserve(value.size()*2);for(unsigned char c:value){out+=digits[c>>4];out+=digits[c&15];}return out;}
void Send(entt::entity e,const std::string& text){if(g_registry.valid(e)&&P::GetDesc(e)&&text.size()<=CHAT_MAX_LEN)ecs::ChatSystem::Send(e,CHAT_TYPE_COMMAND,"%s",text.c_str());}
void Tell(entt::entity e,const char* text){if(g_registry.valid(e)&&P::GetDesc(e))ecs::ChatSystem::Send(e,CHAT_TYPE_INFO,"%s",text);}
entt::entity Dungeon(int map){return CDungeonManager::instance().FindByMapIndex(map);}
const n::SourceIdentity* Source(int map){const int base=ecs::map::TemplateIndex(map);for(const auto& source:n::Sources())if(source.map==base&&activeScripts.contains(source.script))return &source;return nullptr;}
const n::Entrance* Entrance(std::string_view script){for(const auto& entry:n::Entrances)if(script==entry.quest)return &entry;return nullptr;}
std::string Limiter(const n::Entrance& entry){const int map=entry.limiterMap?entry.limiterMap:entry.map;return map>0?"ww_"+std::to_string(map)+"_"+std::to_string(g_bChannel):"";}
entt::entity Character(const n::Context& c){const auto e=P::FindByPlayerID(c.character);const auto* login=g_registry.valid(e)?g_registry.try_get<ecs::TypedItemLogin>(e):nullptr;return login&&login->token==c.session?e:entt::null;}
// Unity NPC approach measures from defending spheres. Allow 2.5 m beyond
// the nominal 5 m origin radius for authored bodies and movement replication.
bool Near(entt::entity e,entt::entity target,int limit=750){return g_registry.valid(e)&&g_registry.valid(target)&&P::GetMapIndex(e)==P::GetMapIndex(target)&&std::hypot(double(P::GetX(e))-P::GetX(target),double(P::GetY(e))-P::GetY(target))<=limit;}
bool MayReadMap(const n::Context& c,int map){
    if(map==c.map)return true;
    const auto e=Character(c);const auto* source=Source(map);
    return e!=entt::null&&source&&source->script==c.script&&ecs::map::IsPrivateIndex(map)&&ecs::QuestSystem::GetFlag(e,c.script+".idx")==map&&ecs::QuestSystem::GetFlag(e,c.script+".ch")==g_bChannel&&ecs::QuestSystem::GetFlag(e,c.script+".disconnect")>get_global_time();
}
std::vector<entt::entity> Participants(entt::entity e){std::vector<entt::entity> out;const auto party=ecs::SocialSystem::GetParty(e);if(party==entt::null)out.push_back(e);else{auto collect=[&](entt::entity member){if(P::IsPC(member))out.push_back(member);};PartySystem::ForEachOnMapMember(party,collect,P::GetMapIndex(e));}return out;}
std::string Language(entt::entity e){auto* d=g_registry.valid(e)?P::GetDesc(e):nullptr;return d?LC_CONVERT(d->GetLanguage()):"hu";}

struct Job {
    std::shared_ptr<n::Context> context;
    std::optional<n::Task> task;
    quest::TypedItemUseSource item;
    std::uint32_t targetRace=0,dungeonId=0;
    bool pendingCommit=false,committed=false;
    int x=0,y=0,z=0;
    std::int64_t expires=0;
    std::uint64_t nonce=0;
    std::vector<std::pair<unsigned,std::string>> lines;
    std::vector<std::string> options;
    std::vector<const n::Handler*> topics;
    std::function<void(V)> answer;
    ~Job(){context->cancelled=true;task.reset();}
};
struct Timer {std::string script,name;int map=0;std::uint32_t dungeonId=0;std::int64_t due=0,interval=0;};
struct DeferredEvent {std::uint32_t pid=0;std::uint64_t session=0;int map=0;std::string script,target;std::uint32_t targetVid=0,targetRace=0;std::uint32_t dungeonId=0;n::Event event;};
std::map<n::Context*,std::unique_ptr<Job>> jobs;
std::map<std::tuple<int,std::string>,Timer> timers;
std::deque<std::function<void()>> callbacks;
std::deque<DeferredEvent> deferred;
Job* Find(const n::Context& c){const auto j=jobs.find(const_cast<n::Context*>(&c));return j==jobs.end()?nullptr:j->second.get();}
bool Active(entt::entity e){const auto pid=P::GetPlayerID(e);for(const auto& [context,job]:jobs)if(context->character==pid&&!context->cancelled&&job->task&&(!job->task->Done()||job->answer))return true;return false;}
void FinishUi(Job& job){if(job.nonce)Send(Character(*job.context),"nx_dungeon_dialog_close 1 "+std::to_string(job.nonce));job.nonce=0;job.options.clear();job.answer={};}
void Queue(std::function<void()> action){callbacks.push_back(std::move(action));}
void Text(Job& job,unsigned kind,std::string text){std::size_t total=text.size();for(const auto& line:job.lines)total+=line.second.size();if(total>12288||text.size()>8192||job.lines.size()>=128)throw std::runtime_error("Dungeon dialogue size limit");job.lines.emplace_back(kind,std::move(text));}
void Show(Job& job,n::Arguments choices,std::function<void(V)> completed){
    if(choices.empty()||choices.size()>8)throw std::runtime_error("Invalid native dungeon choice count");
    job.nonce=++nextNonce;if(!job.nonce)job.nonce=++nextNonce;
    job.expires=Now()+120000;job.answer=std::move(completed);job.options.clear();
    const auto e=Character(*job.context);const auto nonce=std::to_string(job.nonce);
    Send(e,"nx_dungeon_dialog_begin 1 "+nonce);
    auto text=[&](unsigned kind,unsigned index,const std::string& value){
        // Hex carries the original UTF-8 bytes. Chunks are joined before decoding.
        const auto hex=Hex(value);for(std::size_t offset=0;offset<std::max<std::size_t>(1,hex.size());offset+=300)
            Send(e,"nx_dungeon_dialog_text 1 "+nonce+" "+std::to_string(kind)+" "+std::to_string(index)+" "+(hex.empty()?"-":hex.substr(offset,300)));
    };
    for(std::size_t i=0;i<job.lines.size();++i)text(job.lines[i].first,static_cast<unsigned>(i),job.lines[i].second);
    for(std::size_t i=0;i<choices.size();++i){job.options.push_back(n::String(choices[i]));text(3,static_cast<unsigned>(i),job.options.back());}
    Send(e,"nx_dungeon_dialog_ready 1 "+nonce+" "+std::to_string(choices.size()));job.lines.clear();
}
void CompleteRun(n::Context& c,int race,int cooldown,int base,const std::string& questName){
    const auto ch=Character(c),d=Dungeon(c.map);
    const auto* state=DungeonSystem::Find(d);
    if(ch==entt::null || !state || state->originalMapIndex!=base || DungeonSystem::GetFlag(d,"native_completion"))return;
    auto& maps=ecs::MapWorld::instance().MapRuntime();
    const auto sector=maps.ReadSector(ecs::map::queries::Owner(maps,g_registry,ch));
    if(!sector || sector.map!=state->mapHandle)return;
    DungeonSystem::SetFlag(d,"native_completion",1);
    DungeonUi::Events::Complete(sector.map,c.map);
    for(auto member:Participants(ch))if(P::GetMapIndex(member)==c.map){
        const auto start=ecs::QuestSystem::GetFlag(member,questName+".enter_time");
        P::SetRankPoints(member,16,P::GetRankPoints(member,16)+1);
        ecs::QuestSystem::SetFlag(member,questName+".enter_time",0);ecs::QuestSystem::SetFlag(member,questName+".ch",0);ecs::QuestSystem::SetFlag(member,questName+".cooldown",get_global_time()+cooldown);
        auto* desc=P::GetDesc(member);
        DungeonRanking::Update(P::GetPlayerID(member),base,std::max<std::int64_t>(0,get_global_time()-start),static_cast<int>(std::clamp<std::int64_t>(P::GetQuestDamage(member,race),0,INT32_MAX)),desc?desc->GetAccountTable().id:0);
    }
}
std::vector<it::MissionItemAmount> Amounts(const V& table){
    std::vector<it::MissionItemAmount> out;
    for(const auto& [index,row]:n::IPairs(table)){
        auto atNumber=[&](int key){return static_cast<std::uint32_t>(n::Number(n::At(row,V(key))));};
        const auto key=it::ItemKey::Create(static_cast<it::ItemCategory>(atNumber(1)),atNumber(2));
        if(!key)throw std::runtime_error("Invalid native dungeon item identity");out.push_back({*key,static_cast<std::uint16_t>(atNumber(3)),atNumber(4)});
    }return out;
}

class World final:public n::Host {
public:
    bool Current(const n::Context& c)const override {
        const auto* job=Find(c);if(c.cancelled||!job)return false;
        // An accepted item write owns its instance transition even if its actor
        // disconnects before the durable result arrives. It never follows a new session.
        if(job->pendingCommit||job->committed)return DungeonSystem::IsValid(Dungeon(c.map))&&DungeonSystem::GetId(Dungeon(c.map))==job->dungeonId;
        if(ecs::map::IsPrivateIndex(c.map) && (!job->dungeonId || DungeonSystem::GetId(Dungeon(c.map))!=job->dungeonId))return false;
        if(!c.character)return DungeonSystem::GetId(Dungeon(c.map))==c.session&&DungeonSystem::IsValid(Dungeon(c.map));
        const auto e=Character(c);return e!=entt::null&&P::GetMapIndex(e)==c.map;
    }
    V Locale(n::Context& c,std::string_view key)override {
        const auto& locales=configuration.at("locales");auto language=Language(Character(c));
        const auto* table=locales.contains(language)?&locales.at(language):nullptr;
        if(table&&table->contains(key))return V(table->at(key).get<std::string>());
        return V(locales.at("hu").at(key).get<std::string>());
    }
    V CheckEntry(n::Context& c){
        const auto ch=Character(c);const auto* entry=Entrance(c.script);if(!entry||ch==entt::null)return n::Tuple({V(0),V(0),V("")});
        const auto party=ecs::SocialSystem::GetParty(ch);if(party!=entt::null&&PartySystem::GetLeaderPID(party)!=c.character)return n::Tuple({V(2),V(0),V(std::string(P::GetName(ch)))});
        for(const auto e:Participants(ch)){
            int code=1;const auto level=ecs::PointSystem::GetLevel(e);const auto cooldown=ecs::QuestSystem::GetFlag(e,c.script+".cooldown")-get_global_time();
            if(!HasTypedDungeonInventory(e))code=0;
            else if(level<entry->minLevel)code=4;else if(level>entry->maxLevel)code=5;
            else if(const auto* ticket=it::DungeonEntryForMap(entry->map);ticket&&TypedDungeonTicketCount(e,ticket->ticketCode)+TypedDungeonTicketCount(e,ticket->alternateTicketCode)<1)code=6;
            else if(cooldown>0)code=8;
            if(code!=1)return n::Tuple({V(code),V(cooldown),V(std::string(P::GetName(e)))});
        }return n::Tuple({V(1),V(0),V(std::string(P::GetName(ch)))});
    }
    void Enter(n::Context& c,std::function<void(V)> completed){
        const auto character=Character(c);const auto* entry=Entrance(c.script);const auto npc=CHARACTER_MANAGER::instance().FindEntity(c.target);
        auto done=[completed=std::move(completed)](bool ok){Queue([completed,ok]{completed(V(ok));});};
        if(!entry||character==entt::null||!Near(character,npc)){done(false);return;}
        const auto sourceMap=c.map;const auto party=ecs::SocialSystem::GetParty(character);const auto limiter=Limiter(*entry);
        auto eligible=[=](entt::entity member){const auto level=ecs::PointSystem::GetLevel(member);return HasTypedDungeonInventory(member)&&Near(character,npc)&&P::GetMapIndex(member)==sourceMap&&level>=entry->minLevel&&level<=entry->maxLevel&&ecs::QuestSystem::GetFlag(member,std::string(entry->quest)+".cooldown")<=get_global_time()&&(limiter.empty()||quest::CQuestManager::instance().GetEventFlag(limiter)<=get_global_time());};
        auto prepare=[=]()->std::optional<TypedDungeonEntryPlan>{
            const auto dungeon=CDungeonManager::instance().Create(entry->map);if(dungeon==entt::null)return std::nullopt;
            TypedDungeonEntryPlan plan;plan.dungeon=dungeon;plan.cancel=[=]{CancelTypedDungeonPreflight(dungeon);};
            plan.x=entry->x;
            plan.y=entry->y;
            plan.entered=[entry](entt::entity member){
                const auto now=get_global_time();
                ecs::QuestSystem::SetFlag(member,std::string(entry->quest)+".enter_time",now);
                ecs::QuestSystem::SetFlag(member,std::string(entry->quest)+".cooldown",now+entry->cooldown);
                for(auto code:entry->cleanup)if(!code.empty())QueueTypedDungeonCleanup(member,code);
            };
            plan.handedOff=[limiter]{
                if(limiter.empty())return;
                const auto until=get_global_time()+5;
                auto& manager=quest::CQuestManager::instance();
                manager.SetEventFlag(limiter,until);
                manager.RequestSetEventFlag(limiter,until);
            };
            return plan;
        };
        const auto* binding=it::DungeonEntryForMap(entry->map);
        if(!binding){bool ready=entry->ticketName==nullptr&&P::CanWarp(character)&&eligible(character)&&(party==entt::null||PartySystem::GetLeaderPID(party)==P::GetPlayerID(character));for(auto member:Participants(character))ready=ready&&eligible(member)&&P::CanWarp(member);auto plan=ready?prepare():std::nullopt;done(plan&&plan->PublishFree(character));return;}
        TypedDungeonQuestEntry completion;completion.alternateTicket=binding->alternateTicketCode;completion.completed=done;
        if(!BeginTypedDungeonEntry(character,binding->gate,binding->ticketCode,1,std::move(eligible),std::move(prepare),std::move(completion)))done(false);
    }
    std::optional<V> Immediate(n::Context&,O,std::span<const V>)override{return std::nullopt;}
    void Begin(n::Context& c,O operation,n::Arguments args,std::function<void(V)> completed)override {
        auto* job=Find(c);if(!job||!Current(c))return;
        if(operation==O::select||operation==O::wait){if(Character(c)==entt::null){c.cancelled=true;return;}if(operation==O::wait)args={Locale(c,"common.next")};Show(*job,std::move(args),std::move(completed));return;}
        if(operation==O::d_typed_enter){Enter(c,std::move(completed));return;}
        if(operation!=O::pc_typed_dungeon_item_exchange&&operation!=O::pc_typed_dungeon_item_redeem)throw std::runtime_error("Unsupported native dungeon asynchronous operation");
        const auto ch=Character(c),dungeon=Dungeon(c.map);auto lease=AcquireTypedDungeonAction(dungeon);
        auto done=[completed=std::move(completed),lease](bool ok,std::string reason="refused"){Queue([completed,lease,ok,reason=std::move(reason)]{completed(n::Tuple({V(ok),V(ok?"committed":reason)}));});};
        if(!lease||ch==entt::null||(c.target&&!Near(ch,CHARACTER_MANAGER::instance().FindEntity(c.target),job->item.id?500:750))){done(false,"unavailable");return;}
        const bool redeem=operation==O::pc_typed_dungeon_item_redeem;
        auto costs=redeem?std::vector<it::MissionItemAmount>{}:Amounts(args.at(0));
        auto rewards=Amounts(args.at(redeem?0:1));
        const auto price=redeem?0:static_cast<std::uint64_t>(n::Number(args.at(2)));
        const auto gold=redeem?static_cast<std::uint64_t>(n::Number(args.at(1))):0;
        const auto source=redeem?job->item:quest::TypedItemUseSource{};
        if(redeem&&!source.id){done(false,"invalid_context");return;}
        auto weak=c.weak_from_this();job->pendingCommit=true;
        const auto result=RequestTypedNativeDungeonExchange(ch,std::move(costs),std::move(rewards),price,
            [done,weak](bool ok){const auto context=weak.lock();auto* active=context?Find(*context):nullptr;if(!active){done(false);return;}active->pendingCommit=false;active->committed=ok;done(ok&&context->host.Current(*context));},source,gold);
        if(!result){
            job->pendingCommit=false;const char* reason="unavailable";
            switch(result.error()){
            case it::ItemMissionError::Requirements:reason="materials";break;
            case it::ItemMissionError::NoMoney:reason="yang";break;
            case it::ItemMissionError::NoRoom:reason="inventory_full";break;
            case it::ItemMissionError::Limit:reason=redeem&&gold?"yang_limit":"unavailable";break;
            default:break;
            }done(false,reason);
        }else if(redeem)job->item={};
    }
    V Call(n::Context& c,O op,std::span<const V> a)override {
        if(!Current(c))throw std::runtime_error("Native dungeon context expired");
        auto* job=Find(c);const auto ch=Character(c);
        auto num=[&](std::size_t i){if(i>=a.size())throw std::runtime_error("Native dungeon missing numeric argument");const auto value=n::Number(a[i]);if(value<INT32_MIN||value>INT32_MAX)throw std::runtime_error("Native dungeon numeric argument out of range");return static_cast<int>(value);};
        auto str=[&](std::size_t i){if(i>=a.size())throw std::runtime_error("Native dungeon missing text argument");return n::String(a[i]);};
        auto dungeon=[&](){const auto map=num(0);if(map!=c.map)throw std::runtime_error("Native dungeon crossed instance boundary");return Dungeon(map);};
        auto target=[&](std::uint32_t vid){const auto npc=CHARACTER_MANAGER::instance().FindEntity(vid);return g_registry.valid(npc)&&P::GetMapIndex(npc)==c.map?npc:entt::null;};
        using enum n::Operation;
        switch(op){
        case get_global_time:return V(::get_global_time());
        case get_server_timer_arg:return V(c.timerMap);
        case number:case math_random:return V(::number(num(0),num(1)));
        case pc_get_map_index:return V(c.map);
        case pc_get_channel_id:return V(g_bChannel);
        case pc_get_name:return V(std::string(P::GetName(ch)));
        case pc_get_player_id:return V(static_cast<std::int64_t>(c.character));
        case pc_get_language:return V(Language(ch));
        case pc_in_dungeon:return V(DungeonSystem::IsValid(Dungeon(c.map))&&ecs::SocialSystem::GetDungeon(ch)==Dungeon(c.map));
        case pc_getf:return V(ecs::QuestSystem::GetFlag(ch,str(0)+"."+str(1)));
        case pc_setf:ecs::QuestSystem::SetFlag(ch,str(0)+"."+str(1),num(2));return {};
        case pc_set_warp_location:ecs::MovementSystem::SetWarpLocation(ch,num(0),num(1),num(2));return {};
        case pc_warp:{const auto map=a.size()>2?num(2):0;if(map&&(!MayReadMap(c,map)||!Source(map)||Source(map)->script!=c.script||!DungeonSystem::IsValid(Dungeon(map))))return V(false);return V(ecs::MovementSystem::WarpSet(ch,num(0),num(1),map));}
        case pc_can_drop:return V(!g_registry.all_of<ecs::SafeZoneTag>(ch)&&!AffectSystem::FindAffect(ch,AFFECT_DROP_BLOCK,APPLY_NONE));
        case pc_typed_item_grant:{auto rows=n::MakeTable({{V(1),n::MakeTable({{V(1),a[0]},{V(2),a[1]},{V(3),a[2]},{V(4),a[3]}})}});auto items=Amounts(rows);QueueTypedItemGrant(ch,{items[0].key,items[0].level,items[0].count});return {};}
        case party_is_party:return V(ecs::SocialSystem::GetParty(ch)!=entt::null);
        case party_is_leader:{const auto party=ecs::SocialSystem::GetParty(ch);return V(party!=entt::null&&PartySystem::GetLeaderPID(party)==c.character);}
        case party_get_leader_name:{const auto lead=ecs::SocialSystem::GetPartyLeader(ch);return V(std::string(P::GetName(lead)));}
        case party_give_blacksmith:for(const auto member:Participants(ch))ecs::QuestSystem::SetFlag(member,"deviltower_zone.can_refine",1);return {};
        case guild_get_id:{const auto* guild=ecs::SocialSystem::GetGuild(ch);return V(guild?static_cast<std::int64_t>(guild->GetID()):std::int64_t{0});}
        case game_get_event_flag:return V(quest::CQuestManager::instance().GetEventFlag(str(0)));
        case mob_name:{const auto* mob=CMobManager::instance().Get(num(0));return V(mob?std::string(mob->m_table.szLocaleName[DEFAULT_LANGUAGE]):str(0));}
        case npc_get_vid:return V(static_cast<std::int64_t>(c.target));
        case npc_get_race:return V(static_cast<std::int64_t>(job->targetRace));
        case npc_purge:{const auto npc=target(c.target);if(npc!=entt::null)CHARACTER_MANAGER::instance().DestroyCharacter(npc);return {};}
        case npc_kill:{const auto npc=target(c.target);if(npc!=entt::null)CombatSystem::Dead(npc);return {};}
        case npc_set_vid_attack_mul:case npc_set_vid_damage_mul:{const auto npc=target(num(0));if(npc!=entt::null){if(op==npc_set_vid_attack_mul)CombatSystem::SetAttackMultiplier(npc,static_cast<float>(n::Number(a[1])));else CombatSystem::SetDamageMultiplier(npc,static_cast<float>(n::Number(a[1])));}return {};}
        case npc_npc_decrease_hp_by_percent_razor93:{const auto npc=target(num(0));const auto percent=num(1);if(npc==entt::null||percent<1||percent>100)return V(false);ecs::PointSystem::Change(npc,POINT_HP,-static_cast<std::int64_t>(ecs::PointSystem::GetMaxHP(npc))*percent/100);return V(true);}
        case d_find:return V(MayReadMap(c,num(0))&&DungeonSystem::IsValid(Dungeon(num(0))));
        case d_getf:if(!MayReadMap(c,num(0)))throw std::runtime_error("Dungeon read crossed ownership boundary");return V(DungeonSystem::GetFlag(Dungeon(num(0)),str(1)));
        case d_setf:DungeonSystem::SetFlag(dungeon(),str(1),num(2));return {};
        case d_spawn_mob:{const auto mob=DungeonSystem::SpawnMob(dungeon(),num(1),num(2),num(3),a.size()>4?num(4):0);if(mob!=entt::null&&num(1)==6118)ecs::MovementSystem::SetRotationToXY(mob,320200,1518100);return V(static_cast<std::int64_t>(mob==entt::null?0:P::GetPacketVID(mob)));}
        case d_count_monster:return V(DungeonSystem::CountMonster(dungeon(),a.size()>1?num(1):0));
        case d_clear_regen:DungeonSystem::ClearRegen(dungeon());return {};
        case d_regen_file:case d_set_regen_file:DungeonSystem::SpawnRegen(dungeon(),str(1).c_str(),op==d_regen_file);return {};
        case d_kill_all:DungeonSystem::KillAll(dungeon());return {};
        case d_kill_all_monsters:DungeonSystem::KillAllMonsters(dungeon());return {};
        case d_exit_all_lobby:DungeonSystem::ExitAllLobby(dungeon(),num(1));return {};
        case d_jump_all:DungeonSystem::JumpAll(dungeon(),c.map,num(1)*100,num(2)*100);return {};
        case d_notice:DungeonSystem::Notice(dungeon(),num(1),str(2).c_str(),a.size()>3&&n::Truth(a[3]));return {};
        case d_complete:CompleteRun(c,num(0),num(1),num(2),str(3));return {};
        case d_set_vid_invincible:{const auto npc=target(num(0));if(npc==entt::null)return V(false);const bool value=n::Truth(a[1]),last=a.size()>2&&a[2].kind==V::Kind::Boolean;if(!value&&!last&&P::GetRaceNum(npc)==6118)AffectSystem::RemoveAffect(npc,AFFECT_STATUE);if(last&&P::GetRaceNum(npc)==6118&&AffectSystem::FindAffect(npc,AFFECT_STATUE))return V(true);return V(CombatSystem::SetInvincible(npc,value));}
        case d_typed_item_target:{const auto race=num(0),vid=a.size()>1?num(1):0;entt::entity selected=entt::null;std::pair<double,std::uint32_t> best{501.,UINT32_MAX};auto find=[&](entt::entity npc){if(!ecs::IsCharacter(npc)||P::IsPC(npc)||CombatSystem::IsDead(npc)||P::GetRaceNum(npc)!=race||(vid&&P::GetPacketVID(npc)!=vid))return;const auto distance=std::hypot(double(P::GetX(npc))-P::GetX(ch),double(P::GetY(npc))-P::GetY(ch));const auto rank=std::pair{distance,P::GetPacketVID(npc)};if(distance<=500&&rank<best){best=rank;selected=npc;}};if(const auto* state=DungeonSystem::Find(Dungeon(c.map)))ecs::ForEachInMap(g_registry,state->mapHandle,find);if(selected==entt::null)return {};c.target=P::GetPacketVID(selected);job->targetRace=P::GetRaceNum(selected);return V(static_cast<std::int64_t>(c.target));}
        case d_typed_item_cleanup:QueueTypedDungeonCleanup(ch,str(0));return {};
        case d_typed_check_entrance:return CheckEntry(c);
        case d_typed_ticket_name:{const auto* e=Entrance(c.script);return V(e&&e->ticketName?e->ticketName:"Belépő");}
        case game_drop_typed_item:{const auto key=it::ItemKey::Create(static_cast<it::ItemCategory>(num(0)),num(1));if(!key)return V(false);const it::ItemGrant grant{*key,static_cast<std::uint16_t>(num(2)),static_cast<std::uint32_t>(num(3))};const bool here=ch!=entt::null&&P::GetMapIndex(ch)==c.map;const auto x=here?P::GetX(ch):job->x;const auto y=here?P::GetY(ch):job->y;const auto z=here?P::GetZ(ch):job->z;return V(DropTypedLoot(grant,c.map,x+::number(-200,200),y+::number(-200,200),z,entt::null,10000)||DropTypedLoot(grant,c.map,x,y,z,entt::null,10000));}
        case server_timer:case server_loop_timer:{const auto map=num(2);if(map!=c.map||num(1)<=0)throw std::runtime_error("Invalid native dungeon timer");const auto d=Dungeon(map);timers[{map,str(0)}]={c.script,str(0),map,DungeonSystem::GetId(d),Now()+std::int64_t(num(1))*1000,op==server_loop_timer?std::int64_t(num(1))*1000:0};return {};}
        case clear_server_timer:{if(num(1)!=c.map)throw std::runtime_error("Timer crossed instance boundary");timers.erase({c.map,str(0)});return {};}
        case notice_all:BroadcastNoticeNew(CHAT_TYPE_NOTICE,0,0,num(0),str(1).c_str());return {};
        case say:case say_reward:case say_title:if(ch==entt::null)return {};Text(*job,op==say_title?1:op==say_reward?2:0,str(0));return {};
        case syschat:Tell(ch,str(0).c_str());return {};
        case setskin:return {};
        case addimage:if(ch==entt::null)return {};Text(*job,4,str(a.size()-1));return {};
        case d_attack_meley:{const auto d=dungeon();std::array<entt::entity,4> statues;for(unsigned i=0;i<4;++i){statues[i]=target(DungeonSystem::GetFlag(d,"statue_vid"+std::to_string(i+1)));if(statues[i]==entt::null)return {};}for(const auto statue:statues){ecs::MovementSystem::SetRotationToXY(statue,320200,1518100);ecs::MovementSystem::SendMovePacket(statue,FUNC_MOB_SKILL,0,P::GetX(statue),P::GetY(statue),0,get_dword_time());}return {};}
        case d_set_meley_last_statue:{const auto d=dungeon(),statue=target(num(1));if(d!=entt::null&&statue!=entt::null&&P::GetRaceNum(statue)==6118){AffectSystem::RemoveAffect(statue,AFFECT_STATUE);AffectSystem::AddAffect(statue,AFFECT_STATUE,POINT_NONE,0,AFF_STATUE4,3600,0,true);}return {};}
        case d_kill_meley:{const auto d=dungeon();std::vector<entt::entity> victims{target(DungeonSystem::GetFlag(d,"boss"))};for(unsigned i=1;i<=4;++i)victims.push_back(target(DungeonSystem::GetFlag(d,"statue_vid"+std::to_string(i))));if(std::ranges::find(victims,entt::null)!=victims.end())return {};for(auto victim:victims){CombatSystem::SetInvincible(victim,false);CombatSystem::Dead(victim);}return {};}
        default:throw std::runtime_error("Asynchronous native dungeon operation called synchronously");
        }
    }
} world;

bool Start(const n::Handler&,entt::entity,std::uint32_t,std::uint32_t,quest::TypedItemUseSource,int,std::vector<const n::Handler*>);
n::Task TopicMenu(n::Context& c){
    auto* job=Find(c);n::Arguments labels;
    for(const auto* topic:job->topics)labels.emplace_back(std::string(topic->argument));
    labels.push_back(world.Locale(c,"common.close"));
    c.Call(O::say_title,{c.Call(O::mob_name,{V(static_cast<std::int64_t>(job->targetRace))})});
    const auto choice=static_cast<std::size_t>(n::Number(co_await n::Context::Awaiter{c.shared_from_this(),O::select,std::move(labels)}));
    if(!choice||choice>job->topics.size())co_return;
    const auto* selected=job->topics[choice-1];const auto pid=c.character;const auto session=c.session;const auto map=c.map;const auto target=c.target;const auto race=job->targetRace;
    Queue([selected,pid,session,map,target,race]{
        const auto e=P::FindByPlayerID(pid);const auto* login=g_registry.valid(e)?g_registry.try_get<ecs::TypedItemLogin>(e):nullptr;
        if(login&&login->token==session&&P::GetMapIndex(e)==map&&Near(e,CHARACTER_MANAGER::instance().FindEntity(target)))Start(*selected,e,target,race,{},0,{});
    });
}
std::unique_ptr<Job> NewJob(const n::Handler& handler,entt::entity character,std::uint32_t target,std::uint32_t race,quest::TypedItemUseSource item,int timerMap){
    auto job=std::make_unique<Job>();job->context=std::make_shared<n::Context>(world);auto& c=*job->context;
    c.script=handler.script;c.target=target;c.character=character==entt::null?0:P::GetPlayerID(character);c.map=timerMap?timerMap:P::GetMapIndex(character);c.timerMap=timerMap;
    c.session=character==entt::null?DungeonSystem::GetId(Dungeon(c.map)):g_registry.get<ecs::TypedItemLogin>(character).token;
    if(character!=entt::null){job->x=P::GetX(character);job->y=P::GetY(character);job->z=P::GetZ(character);}
    job->targetRace=race;job->item=item;job->dungeonId=DungeonSystem::GetId(Dungeon(c.map));job->expires=Now()+120000;
    return job;
}
bool Start(const n::Handler& handler,entt::entity character,std::uint32_t target=0,std::uint32_t race=0,quest::TypedItemUseSource item={},int timerMap=0,std::vector<const n::Handler*> topics={}){
    auto job=NewJob(handler,character,target,race,item,timerMap);auto& c=*job->context;job->topics=std::move(topics);
    auto* raw=job.get();jobs.emplace(&c,std::move(job));
    try{if(!handler.condition(c)){jobs.erase(&c);return false;}raw->task.emplace(handler.execute(c));raw->task->Start();raw->task->Check();}
    catch(const std::exception& error){LOG_ERROR("NativeDungeon {}:{}: {}",handler.script,handler.line,error.what());Tell(character,"A kazamata művelete nem hajtható végre.");jobs.erase(&c);}
    return true;
}
void Dispatch(const n::SourceIdentity& source,n::Event event,entt::entity e,std::string_view target={},std::uint32_t vid=0,std::uint32_t race=0,quest::TypedItemUseSource item={},int timerMap=0){
    for(const auto& handler:n::Programs())if(handler.script==source.script&&handler.event==event&&handler.target==target){if(Start(handler,e,vid,race,item,timerMap))return;}
}
}

std::map<std::string,std::string> PrepareQuestFiles(const std::map<std::string,std::string>& files){
    const auto path=std::filesystem::path(LocaleService_GetBasePath())/"native_dungeons.json";
    if(!std::filesystem::exists(path)){if(enabled||n::HasDungeonSources(files))throw std::runtime_error("native_dungeons.json is required for active dungeons; prepare the matching native dungeon package and restart");return files;}
    std::ifstream input(path,std::ios::binary);std::string bytes{std::istreambuf_iterator<char>(input),{}};
    const auto doc=nlohmann::json::parse(bytes);
    auto cutover=n::RetireLuaSources(doc,files);
    if(enabled&&(frozenConfiguration!=bytes||activeScripts!=cutover.active))throw std::runtime_error("Changing native dungeon configuration/ownership requires a server restart");
    activeScripts=std::move(cutover.active);configuration=doc;frozenConfiguration=bytes;enabled=true;
    LOG_INFO("NativeDungeon: {} compiled handlers, {} retired Lua sources",n::Programs().size(),activeScripts.size());return std::move(cutover.files);
}
bool Enabled(){return enabled;}
void ValidateLuaOwners(const quest::source::Catalog& catalog){for(const auto& definition:catalog)for(const auto& source:n::Sources())if(source.script==definition.name)throw std::runtime_error("Lua/native dungeon ownership collision: "+definition.name);}

const nlohmann::json& Catalog(){return configuration.at("catalog");}
void OnLogin(entt::entity e){if(!enabled||!g_registry.valid(e)||!P::IsPC(e)||!g_registry.all_of<ecs::TypedItemLogin>(e))return;const auto map=P::GetMapIndex(e);const auto* source=Source(map);if(!source)return;if(ecs::map::IsPrivateIndex(map))DungeonSystem::SetMemberDungeon(e,Dungeon(map));Dispatch(*source,n::Event::Login,e);}
void OnLogout(entt::entity e){if(!enabled||!g_registry.valid(e)||!g_registry.all_of<ecs::TypedItemLogin>(e))return;const auto* source=Source(P::GetMapIndex(e));if(source)Dispatch(*source,n::Event::Logout,e);for(auto& [context,job]:jobs)if(context->character==P::GetPlayerID(e)){if(!job->pendingCommit&&!job->committed)context->cancelled=true;FinishUi(*job);}}
void OnKill(entt::entity e,entt::entity victim){
    if(!enabled||!g_registry.valid(e)||!g_registry.valid(victim)||!P::IsPC(e)||P::GetMapIndex(e)!=P::GetMapIndex(victim)||!g_registry.all_of<ecs::TypedItemLogin>(e))return;
    const auto* source=Source(P::GetMapIndex(e));if(!source||!ecs::map::IsPrivateIndex(P::GetMapIndex(e)))return;
    const auto race=P::GetRaceNum(victim);const auto target=std::to_string(race);
    if(TypedDungeonActionPending(Dungeon(P::GetMapIndex(e)))){deferred.push_back({P::GetPlayerID(e),g_registry.get<ecs::TypedItemLogin>(e).token,P::GetMapIndex(e),std::string(source->script),target,P::GetPacketVID(victim),race,DungeonSystem::GetId(Dungeon(P::GetMapIndex(e))),n::Event::Kill});return;}
    Dispatch(*source,n::Event::Kill,e,target,P::GetPacketVID(victim),race);
}
bool OnNpcClick(entt::entity e,entt::entity npc){
    if(!enabled||!g_registry.valid(e)||!g_registry.valid(npc)||!g_registry.all_of<ecs::TypedItemLogin>(e))return false;
    const auto race=std::to_string(P::GetRaceNum(npc));
    for(const auto& group:n::Programs())if((group.event==n::Event::Chat||group.event==n::Event::Click)&&group.target==race&&activeScripts.contains(group.script)){
        if(ecs::map::IsPrivateIndex(P::GetMapIndex(e))&&ecs::map::TemplateIndex(P::GetMapIndex(e))!=group.map)continue;
        if(!Near(e,npc)){Tell(e,"Menj közelebb az NPC-hez.");return true;}
        if(Active(e)){Tell(e,"Előbb zárd le a folyamatban lévő kazamataműveletet.");return true;}
        auto probe=NewJob(group,e,P::GetPacketVID(npc),P::GetRaceNum(npc),{},0);auto* context=probe->context.get();jobs.emplace(context,std::move(probe));
        std::vector<const n::Handler*> candidates;
        try{candidates=n::EligibleHandlers(*context,n::Event::Chat,race);auto clicks=n::EligibleHandlers(*context,n::Event::Click,race);candidates.insert(candidates.end(),clicks.begin(),clicks.end());}
        catch(const std::exception& error){LOG_ERROR("NativeDungeon NPC condition: {}",error.what());}
        jobs.erase(context);
        if(candidates.empty())continue;
        if(candidates.size()==1)return Start(*candidates.front(),e,P::GetPacketVID(npc),P::GetRaceNum(npc));
        if(candidates.size()>7){Tell(e,"A kazamata beszélgetése nem nyitható meg.");return true;}
        const n::Handler menu{group.script,group.map,n::Event::Chat,{},{},0,+[](n::Context&){return true;},&TopicMenu};
        return Start(menu,e,P::GetPacketVID(npc),P::GetRaceNum(npc),{},0,std::move(candidates));
    }return false;
}
bool OnItemUse(entt::entity e,const it::PersistentItem& item,const it::ItemCatalog& catalog){
    if(!enabled||!g_registry.valid(e)||!g_registry.all_of<ecs::TypedItemLogin>(e))return false;const auto* definition=catalog.Find(item.key);if(!definition)return false;
    const auto* source=Source(P::GetMapIndex(e));
    bool owned=false;for(const auto& h:n::Programs())if(h.event==n::Event::ItemUse&&activeScripts.contains(h.script)&&h.target==definition->base.contentCode){owned=true;break;}if(!owned)return false;
    if(!source||!ecs::map::IsPrivateIndex(P::GetMapIndex(e))||Active(e)||TypedDungeonActionPending(Dungeon(P::GetMapIndex(e)))){Tell(e,"Ez a tárgy most nem használható ebben a kazamatában.");return true;}
    Dispatch(*source,n::Event::ItemUse,e,definition->base.contentCode,0,0,{item.id.Value(),item.revision});return true;
}
bool Answer(entt::entity e,std::string_view nonceText,std::string_view choiceText){
    std::uint64_t nonce=0;unsigned choice=0;
    auto [nend,ne]=std::from_chars(nonceText.data(),nonceText.data()+nonceText.size(),nonce);auto [cend,ce]=std::from_chars(choiceText.data(),choiceText.data()+choiceText.size(),choice);
    if(ne!=std::errc{}||ce!=std::errc{}||nend!=nonceText.data()+nonceText.size()||cend!=choiceText.data()+choiceText.size()||!nonce)return false;
    for(auto& [context,job]:jobs)if(job->nonce==nonce&&context->character==P::GetPlayerID(e)&&world.Current(*context)&&job->answer){
        if(choice>job->options.size()||Now()>job->expires)return false;
        auto done=std::move(job->answer);FinishUi(*job);
        if(!choice){context->cancelled=true;return true;}
        Queue([done=std::move(done),choice]{done(V(static_cast<std::int64_t>(choice)));});return true;
    }return false;
}
void Tick(){
    if(!enabled)return;
    auto pending=std::move(callbacks);callbacks.clear();for(auto& callback:pending)try{callback();}catch(const std::exception& error){LOG_ERROR("NativeDungeon callback: {}",error.what());}
    for(auto j=jobs.begin();j!=jobs.end();){auto& job=*j->second;bool retire=job.context->cancelled||!world.Current(*job.context)||(Now()>job.expires&&!job.pendingCommit)||!job.task;try{if(job.task)job.task->Check();if(!retire&&job.task->Done()&&!job.answer&&!job.lines.empty())Show(job,{world.Locale(*job.context,"common.close")},[](V){});if(job.task&&job.task->Done()&&!job.answer)retire=true;}catch(const std::exception& error){LOG_ERROR("NativeDungeon {}: {}",job.context->script,error.what());retire=true;}if(retire){FinishUi(job);j=jobs.erase(j);}else ++j;}
    const auto count=deferred.size();for(std::size_t i=0;i<count;++i){auto event=std::move(deferred.front());deferred.pop_front();const auto e=P::FindByPlayerID(event.pid);const auto* login=g_registry.valid(e)?g_registry.try_get<ecs::TypedItemLogin>(e):nullptr;if(!login||login->token!=event.session||P::GetMapIndex(e)!=event.map||DungeonSystem::GetId(Dungeon(event.map))!=event.dungeonId)continue;if(TypedDungeonActionPending(Dungeon(event.map))){deferred.push_back(std::move(event));continue;}if(const auto* source=Source(event.map))Dispatch(*source,event.event,e,event.target,event.targetVid,event.targetRace);}
    std::vector<Timer> due;for(auto t=timers.begin();t!=timers.end();){if(!DungeonSystem::IsValid(Dungeon(t->second.map))||DungeonSystem::GetId(Dungeon(t->second.map))!=t->second.dungeonId){t=timers.erase(t);continue;}if(Now()>=t->second.due&&!TypedDungeonActionPending(Dungeon(t->second.map))){due.push_back(t->second);if(t->second.interval){t->second.due=Now()+t->second.interval;++t;}else t=timers.erase(t);}else ++t;}
    for(const auto& timer:due)if(const auto* source=Source(timer.map))Dispatch(*source,n::Event::Timer,entt::null,timer.name,0,0,{},timer.map);
}
}
