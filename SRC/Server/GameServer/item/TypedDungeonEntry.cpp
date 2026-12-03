#include "stdafx.h"
#include "TypedDungeonEntry.hpp"
#include "ItemStore.hpp"
#include "ItemCatalogRuntime.hpp"
#include "TypedInventorySync.hpp"
#include "TypedDrops.hpp"
#include "TypedRecovery.hpp"
#include "../ecs/Registry.hpp"
#include "../ecs/components/dungeon_admission.hpp"
#include "../ecs/ResourceAdmission.hpp"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/services/MapActivityService.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/services/SpatialService.hpp"
#include "../ecs/components/quest_components.hpp"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/PlayerItemActions.hpp"
#include "../ecs/systems/CombatSystem.hpp"
#include "../ecs/systems/SocialSystem.hpp"
#include "../ecs/systems/SessionSystem.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../quest/questpc.h"
#include "../social/party.h"
#include "../entity/char_manager.h"
#include "../network/desc.h"
#include "../core/config.h"
#include "../dungeon/dungeon.h"
#include <DungeonEntrySql.hpp>
#include <item/DungeonItems.hpp>
#include <item/DungeonEntryBindings.hpp>
#include <openssl/rand.h>
#include <set>
#include <Core/Logging.hpp>
namespace {
namespace it=auriga::item;namespace rt=it::runtime;namespace P=ecs::PlayerRuntime;
struct Actor {std::uint32_t pid=0;std::uint64_t token=0;int map=0;};
struct Job {std::vector<Actor> actors;entt::entity party=entt::null;std::uint32_t leader=0;it::DungeonEntryMutation reservation;std::optional<TypedDungeonEntryPlan> plan;std::function<bool(entt::entity)> eligible;std::function<std::optional<TypedDungeonEntryPlan>()> preflight;std::shared_ptr<auriga::resource_admission::Permit> held;std::vector<std::function<void()>> waiters;std::set<uint32_t> offered;TypedDungeonQuestEntry quest;};
std::map<std::uint32_t,std::shared_ptr<Job>> jobs;
std::map<std::uint32_t, std::vector<std::function<void()>>> settlements;

enum class Admission { Offered, Charged, Active };
struct PaidDungeonRun {
    it::DungeonEntryDestination destination;
    std::string gate;
    std::map<uint32_t, Admission> members;
    std::function<void(entt::entity)> entered;
    std::function<void()> start;
};

PaidDungeonRun* PaidRunAt(int32_t index)
{
    if (!CDungeonManager::instance_ptr()) return nullptr;
    const auto dungeon = CDungeonManager::instance().FindByMapIndex(index);
    return dungeon != entt::null ? g_registry.try_get<PaidDungeonRun>(dungeon) : nullptr;
}
std::array<std::uint8_t,16> Op(){std::array<std::uint8_t,16> op{};if(RAND_bytes(op.data(),op.size())!=1)op={};return op;}
entt::entity Current(const Actor& a){const auto e=CHARACTER_MANAGER::instance().FindEntityByPID(a.pid);const auto* l=g_registry.valid(e)?g_registry.try_get<ecs::TypedItemLogin>(e):nullptr;return l && l->token==a.token?e:entt::null;}
void Status(entt::entity e,const char* suffix){if(g_registry.valid(e)){const auto command=it::DungeonEntryBusyCommand(suffix[0]=='1');ecs::ChatSystem::Send(e,CHAT_TYPE_COMMAND,"%s",command.c_str());}}
bool Live(entt::entity e){auto* d=g_registry.valid(e)?P::GetDesc(e):nullptr;return d && d->IsPhase(PHASE_GAME) && P::IsPC(e) && !CombatSystem::IsDead(e) && !CombatSystem::IsStun(e) && !P::IsObserverMode(e) && !P::IsWarping(e) && g_registry.all_of<ecs::TypedItems,ecs::TypedItemLogin>(e);}
bool Admitted(entt::entity e, lua_State* coroutine = nullptr)
{
 if(!Live(e) || !P::CanWarp(e) || !PlayerItemActions::CanHandleItems(e) || ecs::SocialSystem::HasExchange(e) ||
    ecs::SessionSystem::IsSafeboxOpen(e) || ecs::SessionSystem::IsCubeOpen(e))return false;
 const auto* q=g_registry.try_get<ecs::QuestPCState>(e);
 if(!q || !q->pc)return false;
 if(!coroutine)return !q->pc->IsRunning();
 const auto* state=q->pc->GetRunningQuestState();
 return state && state->co==coroutine;
}
std::vector<entt::entity> Participants(entt::entity leader){std::vector<entt::entity> out;const auto party=ecs::SocialSystem::GetParty(leader);if(party==entt::null){out.push_back(leader);return out;}auto collect=[&](entt::entity e){if(P::IsPC(e))out.push_back(e);};PartySystem::ForEachOnMapMember(party,collect,P::GetMapIndex(leader));std::ranges::sort(out,{},[](auto e){return P::GetPlayerID(e);});return out;}
bool StillEligible(const std::shared_ptr<Job>& job)
{
 const auto lead=std::ranges::find(job->actors,job->leader,&Actor::pid);
 if(lead==job->actors.end())return false;
 const auto leader=Current(*lead);
 if(!Admitted(leader,job->quest.coroutine) || ecs::SocialSystem::GetParty(leader)!=job->party ||
    (job->party!=entt::null && PartySystem::GetLeaderPID(job->party)!=job->leader))return false;
 const auto group=Participants(leader);
 if(group.size()!=job->actors.size())return false;
 for(const auto& actor:job->actors)
 {
  const auto e=Current(actor);
  if(e==entt::null || P::GetMapIndex(e)!=actor.map || !Admitted(e,e==leader?job->quest.coroutine:nullptr) ||
     !job->eligible(e) || std::ranges::find(group,e)==group.end())return false;
 }
 return true;
}
void ApplyStates(const std::shared_ptr<Job>& job,const rt::MultiCommitOutcome& out){for(const auto& row:out.states)if(row)for(const auto& a:job->actors)if(a.pid==row->fence.owner.id){const auto e=Current(a);const auto* old=e!=entt::null?g_registry.try_get<ecs::TypedItems>(e):nullptr;if(old && old->state.fence.sessionGeneration==row->fence.sessionGeneration && old->state.fence.revision<=row->fence.revision)g_registry.emplace_or_replace<ecs::TypedItems>(e,*row);break;}}
void ReleaseBusy(const std::shared_ptr<Job>& job){for(const auto& a:job->actors)if(const auto e=Current(a);e!=entt::null)g_registry.remove<ecs::TypedItemBusy>(e);job->held.reset();}
void CompleteQuest(const std::shared_ptr<Job>& job,bool entered)
{
 auto done=std::move(job->quest.completed);
 const auto lead=std::ranges::find(job->actors,job->leader,&Actor::pid);
 if(done && lead!=job->actors.end() && Current(*lead)!=entt::null)done(entered);
}
void SendCount(entt::entity character, std::string_view gate)
{
    for (const auto& binding : it::DungeonEntryBindings) {
        if (binding.gate != gate) continue;
        const auto count = TypedDungeonTicketCount(character, binding.ticketCode) +
                           TypedDungeonTicketCount(character, binding.alternateTicketCode);
        const auto command = it::DungeonEntryCountCommand(binding.map, count);
        ecs::ChatSystem::Send(character, CHAT_TYPE_COMMAND, "%s", command.c_str());
        return;
    }
}

void Finish(const std::shared_ptr<Job>& job)
{
 for(const auto& actor:job->actors)
 {
  const auto found=jobs.find(actor.pid);
  if(found!=jobs.end() && found->second==job)jobs.erase(found);
  if(const auto e=Current(actor);e!=entt::null)
  {
   SendCount(e, job->reservation.gate);
   Status(e,"0");SendTypedInventory(e);PumpTypedItemGrants(e);
  }
 }
 CompleteQuest(job,false);
 auto waiters=std::move(job->waiters);for(auto& done:waiters)done();
}
std::expected<it::persistence::LoadedItemOwner, it::ItemPersistenceError> ReleaseOwner(
    CAsyncSQL& sql, const it::ItemCatalog& catalog, const Actor& actor, const it::DungeonEntryMutation& original)
{
    const it::ItemOwner owner{it::ItemOwnerKind::Character, actor.pid};
    auto pending = it::persistence::LoadPendingDungeonEntries(sql, catalog, actor.pid);
    if (!pending) return std::unexpected(pending.error());
    auto state = it::persistence::LoadCurrentItemOwner(sql, catalog, owner);
    if (!state) return state;
    for (const auto& reservation : *pending) {
        if (reservation.reservation != original.reservation) continue;
        if (reservation.destinationMap) {
            const it::DungeonEntryDestination target{original.reservation, reservation.destinationMap};
            return it::persistence::SettleDungeonEntry(sql, catalog, owner, state->fence.sessionGeneration, target, false);
        }
        const std::array owners{state->fence};
        auto commit = it::MakeDungeonEntryResolution(catalog, Op(), reservation, false, owners, {}, {});
        if (!commit) return std::unexpected(commit.error());
        auto written = it::persistence::CommitItems(sql, catalog, *commit);
        if (!written && written.error() == it::ItemPersistenceError::CommitUnknown) {
            const auto receipt = it::persistence::FindItemReceipt(sql, catalog, *commit);
            if (receipt && *receipt) written = it::persistence::ItemWriteResult{**receipt, true};
        }
        if (!written) return std::unexpected(written.error());
        return it::persistence::LoadCurrentItemOwner(sql, catalog, owner);
    }
    return state;
}

void Release(const std::shared_ptr<Job>& job, std::chrono::milliseconds delay = {})
{
    if (job->plan && job->plan->cancel) {
        job->plan->cancel();
        job->plan.reset();
    }
    if (job->offered.size() != job->actors.size() &&
        rt::ItemStore::Instance().Submit([job](CAsyncSQL& sql, const it::ItemCatalog& catalog) -> rt::ItemStore::Completion {
            rt::MultiCommitOutcome result{std::unexpected(it::ItemPersistenceError::Conflict), {}};
            for (const auto& actor : job->actors)
                if (!job->offered.contains(actor.pid))
                    result.states.push_back(ReleaseOwner(sql, catalog, actor, job->reservation));
            return [job, result=std::move(result)] {
                ApplyStates(job, result);
                if (std::ranges::any_of(result.states, [](const auto& state) { return !state; })) {
                    LOG_ERROR("Dungeon entry release retry for leader {}", job->leader);
                    Release(job, std::chrono::seconds(1));
                    return;
                }
                ReleaseBusy(job);
                Finish(job);
            };
        }, delay)) return;
    // Process shutdown leaves unanswered SQL reservations to fenced login recovery.
    ReleaseBusy(job);
    Finish(job);
}

void ExpireUnacknowledged(const std::vector<Actor>& participants, const it::DungeonEntryDestination& destination)
{
    for (const auto& source : participants) {
        const auto member = Current(source);
        if (member == entt::null || settlements.contains(source.pid) ||
            PendingDungeonArrival(source.pid, destination.mapIndex) != destination ||
            P::GetMapIndex(member) == destination.mapIndex)
            continue;
        const bool stillAtSource = P::GetMapIndex(member) == source.map &&
            ecs::MovementSystem::GetWarpLocation(member).mapIndex == destination.mapIndex;
        ResolveTypedDungeonArrival(member, destination, false, [](bool) {});
        if (!stillAtSource) continue;
        // Only the original connection that never acknowledged its handoff is
        // still detached at the source. Normal reconnects get a fresh login token.
        ecs::MovementSystem::SetWarpLocationRaw(member, 0, 0, 0);
        ecs::SocialSystem::SetDungeon(member, entt::null);
        if (auto* desc = P::GetDesc(member)) desc->SetPhase(PHASE_CLOSE);
    }
}

void Publish(const std::shared_ptr<Job>& job, it::DungeonEntryDestination destination)
{
    if (!job->held || !job->held->Current() || !StillEligible(job) ||
        !DungeonSystem::IsValid(job->plan->dungeon)) {
        Release(job);
        return;
    }
    const auto dungeon = job->plan->dungeon;
    for (const auto& actor : job->actors) {
        const auto member = Current(actor);
        if (!DungeonSystem::IsValid(dungeon) || member == entt::null ||
            ecs::SocialSystem::GetParty(member) != job->party ||
            !Admitted(member, actor.pid == job->leader ? job->quest.coroutine : nullptr) ||
            !job->eligible(member))
            continue;
        auto* run = PaidRunAt(destination.mapIndex);
        if (!run || run->destination != destination) break;
        run->members.emplace(actor.pid, Admission::Offered);
        g_registry.emplace_or_replace<ecs::OutgoingDungeonHandoff>(member, destination);
        if (!job->plan->Dispatch(member, actor.map)) {
            AbandonTypedDungeonArrival(actor.pid, destination);
            if (Current(actor) == member) g_registry.remove<ecs::OutgoingDungeonHandoff>(member);
            continue;
        }
        run = PaidRunAt(destination.mapIndex);
        // Keep the sent warp's identity on the actor even if a callback retired
        // its instance during dispatch. Release will unlock its ticket.
        if (!run || run->destination != destination) break;
        job->offered.insert(actor.pid);
    }
    if (!job->offered.empty()) {
        if (job->plan->handedOff) job->plan->handedOff();
        if (job->party != entt::null && DungeonSystem::IsValid(dungeon))
            PartySystem::SetDungeon(job->party, dungeon);
        if (const auto* dungeonState = DungeonSystem::Find(dungeon)) {
            ecs::activity::Payload timeout;
            timeout.map = dungeonState->mapHandle;
            timeout.owner = dungeon;
            ecs::MapWorld::instance().Activities().Schedule(timeout, ecs::MapActivityDeadline(PASSES_PER_SEC(300)),
                [participants=job->actors, destination](auto, const auto&) -> int64_t {
                    ExpireUnacknowledged(participants, destination);
                    return 0;
                });
        }
        // Keep the run even if a different member's immediate warp was rejected.
        job->plan.reset();
    }
    CompleteQuest(job, job->offered.contains(job->leader));
    Release(job); // Only participants without an accepted handoff are released.
}

bool Bind(const std::shared_ptr<Job>& job)
{
    if (!job->held || !job->held->Current() || !StillEligible(job)) return false;
    const auto dungeon = job->plan->dungeon;
    const it::DungeonEntryDestination destination{job->reservation.reservation, DungeonSystem::GetMapIndex(dungeon)};
    g_registry.emplace<PaidDungeonRun>(dungeon, destination, job->reservation.gate, std::map<uint32_t, Admission>{},
                                       job->plan->entered, job->plan->start);
    return rt::ItemStore::Instance().Submit([job, destination](CAsyncSQL& sql, const it::ItemCatalog& catalog) -> rt::ItemStore::Completion {
        const auto bound = it::persistence::BindDungeonEntry(sql, catalog, job->reservation, destination.mapIndex);
        return [job, destination, bound] {
            if (bound) Publish(job, destination);
            else Release(job);
        };
    });
}
}
bool HasTypedDungeonInventory(entt::entity e){return g_registry.valid(e) && g_registry.all_of<ecs::TypedItems>(e);}
void CancelTypedDungeonPreflight(entt::entity e){if(DungeonSystem::IsValid(e) && !DungeonSystem::HasLivePlayers(e))CDungeonManager::instance().Destroy(DungeonSystem::GetId(e));}
bool TypedDungeonEntryPending(entt::entity e)
{
    if (!g_registry.valid(e)) return false;
    const auto pid = P::GetPlayerID(e);
    if (jobs.contains(pid) || settlements.contains(pid)) return true;
    return g_registry.all_of<ecs::OutgoingDungeonHandoff>(e);
}
std::uint64_t TypedDungeonTicketCount(entt::entity e,std::string_view code){if(code.empty())return 0;const auto c=rt::CurrentCatalog();const auto* t=g_registry.valid(e)?g_registry.try_get<ecs::TypedItems>(e):nullptr;const auto key=c?it::DungeonItemKey(*c,code):std::nullopt;return t && key?it::CountMissionItems(t->state.items,t->state.fence.owner,*key,0):0;}
bool BeginTypedDungeonEntry(entt::entity leader,std::string_view gate,std::string_view code,std::uint32_t units,std::function<bool(entt::entity)> eligible,std::function<std::optional<TypedDungeonEntryPlan>()> preflight,TypedDungeonQuestEntry quest){
 if(!Admitted(leader,quest.coroutine) || TypedDungeonEntryPending(leader))return false;auto group=Participants(leader);const auto party=ecs::SocialSystem::GetParty(leader);if(group.empty() || group.size()>8 || party!=entt::null && PartySystem::GetLeaderPID(party)!=P::GetPlayerID(leader))return false;const auto c=rt::CurrentCatalog();const auto key=c?it::DungeonItemKey(*c,code):std::nullopt;if(!c || !key)return false;
 // The original quest gates briefly serialize entry on each channel.
 if(quest.coroutine && std::ranges::any_of(jobs,[&](const auto& entry){return entry.second->reservation.gate==gate;}))return false;
 std::vector keys{*key};
 if(!quest.alternateTicket.empty())
 {
  const auto alternate=it::DungeonItemKey(*c,quest.alternateTicket);
  if(!alternate)return false;
  keys.insert(keys.begin(),*alternate);
 }
 auto job=std::make_shared<Job>();job->leader=P::GetPlayerID(leader);job->party=party;job->eligible=std::move(eligible);job->preflight=std::move(preflight);std::vector<it::ItemOwnerFence> owners;std::vector<it::PersistentItem> items;std::vector<rt::OwnerRead> reads;
 job->quest=std::move(quest);
 for(const auto e:group){if(!Admitted(e,e==leader?job->quest.coroutine:nullptr) || !job->eligible(e) || !HasTypedDungeonInventory(e) || g_registry.all_of<ecs::TypedItemBusy>(e) || TypedDungeonEntryPending(e))return false;const auto& state=g_registry.get<ecs::TypedItems>(e).state;job->actors.push_back({P::GetPlayerID(e),g_registry.get<ecs::TypedItemLogin>(e).token,static_cast<int>(P::GetMapIndex(e))});owners.push_back(state.fence);reads.push_back({state.fence.owner,state.fence.sessionGeneration});items.insert(items.end(),state.items.begin(),state.items.end());}
 const auto commit=it::MakeDungeonEntryReservation(*c,Op(),gate,keys,0,units,TypedItemEffectNow(),owners,items);if(!commit)return false;job->reservation=*commit->dungeonEntry;
 // Enter accepts at most8 actors. Build the dynamic array through the common
 // native admission API, retaining no ECS component address across SQL.
 std::array<auriga::resource_admission::Actor*,8> actors{};for(unsigned n=0;n<group.size();++n){if(!ecs::resource_admission::EnsureActor(group[n]))return false;}
 if(!StillEligible(job))return false;for(unsigned n=0;n<group.size();++n){auto* a=g_registry.try_get<ecs::NativeResourceAdmission>(group[n]);if(!a || !a->actor.RecoverLegacy(entt::to_integral(group[n])))return false;actors[n]=&a->actor;}
 auto permission=auriga::resource_admission::Enter(std::span(actors).first(group.size()),auriga::resource_admission::Operation::ItemUse);if(!permission || !permission->Current())return false;job->held=std::make_shared<auriga::resource_admission::Permit>(std::move(*permission));
 for(const auto& a:job->actors)jobs[a.pid]=job;
 for(const auto& a:job->actors){const auto e=Current(a);if(e==entt::null){ReleaseBusy(job);Finish(job);return false;}g_registry.emplace_or_replace<ecs::TypedItemBusy>(e);if(Current(a)!=e){ReleaseBusy(job);Finish(job);return false;}Status(e,"1");}
 if(!job->held->Current() || !rt::RequestCommitMany(std::move(reads),*commit,[job](rt::MultiCommitOutcome out){ApplyStates(job,out);if(!out.write || !job->held || !job->held->Current() || !StillEligible(job)){Release(job);return;}job->plan=job->preflight();if(!job->plan || !DungeonSystem::IsValid(job->plan->dungeon) || !Bind(job))Release(job);})){Release(job);return false;}return true;
}
namespace auriga::item::runtime {
bool DeferDungeonEntryLogin(uint32_t pid, std::function<void()> done)
{
    if (const auto found = jobs.find(pid); found != jobs.end()) {
        found->second->waiters.push_back(std::move(done));
        return true;
    }
    if (const auto found = settlements.find(pid); found != settlements.end()) {
        found->second.push_back(std::move(done));
        return true;
    }
    return false;
}
}

std::optional<it::DungeonEntryDestination> PendingDungeonArrival(uint32_t pid, int32_t mapIndex)
{
    const auto* run = PaidRunAt(mapIndex);
    if (!run) return {};
    const auto member = run->members.find(pid);
    if (member == run->members.end() || member->second == Admission::Active) return {};
    return run->destination;
}

bool TypedDungeonMapAdmits(uint32_t pid, int32_t mapIndex)
{
    const auto* run = PaidRunAt(mapIndex);
    return !run || run->members.contains(pid);
}

bool ValidateTypedDungeonHandoff(entt::entity character, int32_t targetMap,
                                const std::optional<it::DungeonEntryDestination>& liveOffer)
{
    const auto* outgoing = g_registry.try_get<ecs::OutgoingDungeonHandoff>(character);
    if (!outgoing) return true;
    const auto action = outgoing->Check(targetMap, liveOffer);
    if (action == ecs::DungeonHandoffAction::Continue) return true;
    const auto original = outgoing->destination;
    ResolveTypedDungeonArrival(character, original, false, [](bool) {});
    return action == ecs::DungeonHandoffAction::Release;
}

void AbandonTypedDungeonArrival(uint32_t pid, const it::DungeonEntryDestination& destination)
{
    auto* run = PaidRunAt(destination.mapIndex);
    if (!run || run->destination != destination) return;
    const auto member = run->members.find(pid);
    if (member != run->members.end() && member->second == Admission::Offered)
        run->members.erase(member);
}

namespace {
void EndSettlement(uint32_t pid)
{
    auto pending = settlements.extract(pid);
    if (!pending.empty())
        for (auto& callback : pending.mapped()) callback();
}

bool PlacedOn(entt::entity character, const it::DungeonEntryDestination& destination)
{
    const auto dungeon = CDungeonManager::instance().FindByMapIndex(destination.mapIndex);
    const auto* state = DungeonSystem::Find(dungeon);
    if (!state || P::GetMapIndex(character) != destination.mapIndex) return false;
    const auto sector = ecs::SpatialService::Owner(g_registry, character);
    return sector && ecs::MapWorld::instance().MapRuntime().ReadSector(sector).map == state->mapHandle;
}

bool Activate(entt::entity character, const Actor& actor, const it::DungeonEntryDestination& destination)
{
    auto* run = PaidRunAt(destination.mapIndex);
    if (!run || run->destination != destination) return false;
    const auto member = run->members.find(actor.pid);
    if (member == run->members.end()) return false;
    // The SQL receipt survives a disconnect while its completion is queued.
    // A later matching login can apply the gameplay effects without a second debit.
    member->second = Admission::Charged;
    if (Current(actor) != character || !P::GetDesc(character) || P::GetDesc(character)->IsPhase(PHASE_CLOSE) ||
        !PlacedOn(character, destination))
        return false;
    member->second = Admission::Active;
    const auto gate = run->gate;
    auto entered = run->entered;
    auto start = std::move(run->start);
    SendCount(character, gate);
    if (entered && g_registry.valid(character)) entered(character);
    run = PaidRunAt(destination.mapIndex);
    if (!run || run->destination != destination) return false;
    if (start) start();
    return true;
}
}

namespace {
void SubmitSettlement(entt::entity character, Actor actor, it::ItemOwnerFence fence,
                      it::DungeonEntryDestination destination, bool arrived,
                      std::function<void(bool)> done, std::chrono::milliseconds delay)
{
    if (!rt::ItemStore::Instance().Submit([character, actor, fence, destination, arrived, done](CAsyncSQL& sql, const it::ItemCatalog& catalog) -> rt::ItemStore::Completion {
        auto state = it::persistence::SettleDungeonEntry(sql, catalog, fence.owner, fence.sessionGeneration, destination, arrived);
        return [character, actor, fence, destination, arrived, done, state=std::move(state)] {
            if (!state && (state.error() == it::ItemPersistenceError::SqlFailure ||
                           state.error() == it::ItemPersistenceError::CommitUnknown)) {
                // SQL can have committed before a transport/readback failure.
                // Keep the original decision and nonce, including across logout.
                SubmitSettlement(character, actor, fence, destination, arrived, done, std::chrono::seconds(1));
                return;
            }
            bool active = false;
            if (state) {
                if (Current(actor) == character) {
                    const auto* old = g_registry.try_get<ecs::TypedItems>(character);
                    if (old && old->state.fence.sessionGeneration == state->fence.sessionGeneration &&
                        old->state.fence.revision <= state->fence.revision) {
                        g_registry.emplace_or_replace<ecs::TypedItems>(character, *state);
                        SendTypedInventory(character);
                    }
                }
                if (arrived) active = Activate(character, actor, destination);
                else AbandonTypedDungeonArrival(actor.pid, destination);
            } else {
                LOG_ERROR("Dungeon entry settlement failed for player {} on map {} ({})", actor.pid,
                          destination.mapIndex, static_cast<int>(state.error()));
            }
            done(active);
            EndSettlement(actor.pid);
        };
    }, delay)) {
        done(false);
        EndSettlement(actor.pid);
    }
}
}

void ResolveTypedDungeonArrival(entt::entity character, const it::DungeonEntryDestination& destination,
                               bool arrived, std::function<void(bool)> done)
{
    const auto* inventory = g_registry.valid(character) ? g_registry.try_get<ecs::TypedItems>(character) : nullptr;
    const auto* login = inventory ? g_registry.try_get<ecs::TypedItemLogin>(character) : nullptr;
    const auto pid = login ? P::GetPlayerID(character) : 0;
    const auto* outgoing = login ? g_registry.try_get<ecs::OutgoingDungeonHandoff>(character) : nullptr;
    const bool originalHandoff = outgoing && outgoing->destination == destination;
    if (!pid || (PendingDungeonArrival(pid, destination.mapIndex) != destination && (arrived || !originalHandoff)) ||
        (arrived && !PlacedOn(character, destination)) || settlements.contains(pid)) {
        done(false);
        return;
    }

    const Actor actor{pid, login->token, destination.mapIndex};
    const auto fence = inventory->state.fence;
    settlements.try_emplace(pid);
    if (originalHandoff) g_registry.remove<ecs::OutgoingDungeonHandoff>(character);
    SubmitSettlement(character, actor, fence, destination, arrived, std::move(done), {});
}
