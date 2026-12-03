#include "DungeonEntrySql.hpp"
#include <SQL/AsyncSQL.h>
#include <item/DungeonEntryBindings.hpp>
#include <openssl/rand.h>
#include <algorithm>
#include <charconv>
#include <map>
#include <memory>
namespace auriga::item::persistence {
namespace {
using U=SqlParam;using E=ItemPersistenceError;
template<class R>std::string Bytes(const R& r){return {reinterpret_cast<const char*>(r.data()),r.size()};}
template<class T>bool Number(const char* s,T& n){if(!s)return false;const std::string_view text(s);const auto p=std::from_chars(text.data(),text.data()+text.size(),n);return p.ec==std::errc{} && p.ptr==text.data()+text.size();}
SqlParams Identity(const DungeonEntryMutation& m,const DungeonEntryTicket& t){return {U::Blob(Bytes(m.reservation)),U::UInt(t.owner),U::UInt(t.session),U::UInt(t.instance),U::UInt(static_cast<unsigned>(t.key.Category())),U::UInt(t.key.LocalId()),U::UInt(t.level),U::UInt(t.revision),U::UInt(t.count),U::UInt(t.units),U::Blob(Bytes(t.stateHash)),U::Text(m.gate),U::UInt(t.createdAtMs)};}
}
void DungeonEntryWriteBefore(SqlTransaction& tx,const ItemCommit& r){
 if(r.dungeonEntry || !r.items.empty())tx.push_back({"SELECT 1 FROM information_schema.TABLES WHERE TABLE_SCHEMA='player' AND TABLE_NAME='item_dungeon_entry' AND ENGINE='InnoDB' AND TABLE_TYPE='BASE TABLE'",{},{},1});
 if(r.dungeonEntry){const auto& m=*r.dungeonEntry;for(const auto& t:m.tickets){
  if(m.kind==DungeonEntryMutationKind::Reserve){
   tx.push_back({"SELECT 1 FROM player.item_instance WHERE instance_id=? AND owner_kind=1 AND owner_id=? AND category_id=? AND local_id=? AND refinement_level=? AND state_revision=? AND state_sha256=? AND stack_count=? AND stack_count>=? AND destroyed=0 AND storage_kind=1 AND private_shop_operation IS NULL FOR UPDATE",{U::UInt(t.instance),U::UInt(t.owner),U::UInt(static_cast<unsigned>(t.key.Category())),U::UInt(t.key.LocalId()),U::UInt(t.level),U::UInt(t.revision),U::Blob(Bytes(t.stateHash)),U::UInt(t.count),U::UInt(t.units)},{},1});
   tx.push_back({"INSERT INTO player.item_dungeon_entry(reservation_operation,owner_id,owner_session_generation,instance_id,category_id,local_id,refinement_level,item_revision,item_count,units,item_state_hash,gate_code,reserved_at_ms) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",Identity(m,t),1,{}});
  }else {
   auto args=Identity(m,t);args.push_back(U::Int(m.destinationMap));
   tx.push_back({"SELECT 1 FROM player.item_dungeon_entry WHERE reservation_operation=? AND owner_id=? AND owner_session_generation=? AND instance_id=? AND category_id=? AND local_id=? AND refinement_level=? AND item_revision=? AND item_count=? AND units=? AND item_state_hash=? AND BINARY gate_code=? AND reserved_at_ms=? AND IFNULL(destination_map,0)=? AND resolved_operation IS NULL FOR UPDATE",std::move(args),{},1});
   tx.push_back({"UPDATE player.item_dungeon_entry SET resolved_operation=?,resolution=?,return_pending=?,resolved_at=NOW(6) WHERE reservation_operation=? AND owner_id=? AND resolved_operation IS NULL",{U::Blob(Bytes(r.operationId)),U::UInt(m.kind==DungeonEntryMutationKind::Consume?1:2),U::UInt(m.kind==DungeonEntryMutationKind::Release && m.destinationMap!=0),U::Blob(Bytes(m.reservation)),U::UInt(t.owner)},1,{}});
  }
 }}
 for(const auto& ch:r.items)if(ch.before)tx.push_back({"SELECT 1 WHERE NOT EXISTS(SELECT 1 FROM player.item_dungeon_entry WHERE active_instance=? FOR UPDATE)",{U::UInt(ch.before->id.Value())},{},1});
}
std::expected<std::vector<DungeonEntryMutation>,E> LoadPendingDungeonEntries(CAsyncSQL& sql,const ItemCatalog& c,std::uint64_t owner){
 if(!owner || owner>UINT32_MAX)return std::unexpected(E::InvalidOwner);
 std::unique_ptr<SQLMsg> rows(sql.DirectQueryPrepared("SELECT reservation_operation,gate_code,category_id,local_id,refinement_level,owner_id,owner_session_generation,instance_id,item_revision,reserved_at_ms,item_count,units,item_state_hash,IFNULL(destination_map,0) FROM player.item_dungeon_entry WHERE active_owner=? ORDER BY reservation_operation",{U::UInt(owner)}));
 if(!rows || rows->uiSQLErrno || !rows->Get())return std::unexpected(E::SqlFailure);if(rows->Get()->uiNumRows>1)return std::unexpected(E::InvalidStoredData);std::vector<DungeonEntryMutation> out;
 for(auto row=rows->Get()->FetchRow();row;row=rows->Get()->FetchRow()){const auto lengths=rows->Get()->FetchLengths();std::uint16_t category=0,level=0;std::uint32_t local=0;if(!lengths || !row[0] || !row[1] || !row[12] || lengths[0]!=16 || lengths[12]!=32 || !Number(row[2],category)||!Number(row[3],local)||!Number(row[4],level))return std::unexpected(E::InvalidStoredData);const auto key=ItemKey::Create(category,local);if(!key)return std::unexpected(E::InvalidStoredData);DungeonEntryTicket t{*key};t.level=level;if(!Number(row[5],t.owner)||!Number(row[6],t.session)||!Number(row[7],t.instance)||!Number(row[8],t.revision)||!Number(row[9],t.createdAtMs)||!Number(row[10],t.count)||!Number(row[11],t.units))return std::unexpected(E::InvalidStoredData);std::copy_n(reinterpret_cast<const std::uint8_t*>(row[12]),32,t.stateHash.begin());DungeonEntryMutation m;m.kind=DungeonEntryMutationKind::Reserve;std::copy_n(reinterpret_cast<const std::uint8_t*>(row[0]),16,m.reservation.begin());m.gate.assign(row[1],lengths[1]);m.tickets.push_back(t);
  ItemCommit check;check.operationId=m.reservation;check.catalogRevision=c.Revision();check.catalogHash=c.ContentHash();check.kind=ItemOperationKind::Service;check.owners={{{ItemOwnerKind::Character,owner},t.session,1}};check.outcomeCode=DungeonEntryReserveOutcome;check.result={'D','E','N',1,1};check.dungeonEntry=m;if(!ValidateItemCommit(c,check))return std::unexpected(E::InvalidStoredData);if(!Number(row[13],m.destinationMap) || (m.destinationMap && (m.destinationMap<10000 || m.destinationMap>99999999)))return std::unexpected(E::InvalidStoredData);
  out.push_back(std::move(m));
 }return out;
}

std::expected<void,E> BindDungeonEntry(CAsyncSQL& sql,const ItemCatalog& catalog,
    const DungeonEntryMutation& reservation,std::int32_t privateMap)
{
    const auto* binding = DungeonEntryForMap(privateMap / 10000);
    if (privateMap < 10000 || !binding || binding->gate != reservation.gate ||
        reservation.kind != DungeonEntryMutationKind::Reserve || reservation.destinationMap ||
        reservation.tickets.empty() || reservation.tickets.size() > 8)
        return std::unexpected(E::InvalidOperation);

    auto tickets = reservation.tickets;
    std::ranges::sort(tickets, {}, &DungeonEntryTicket::owner);
    SqlTransaction tx;
    for (const auto& t : tickets) {
        tx.push_back({"SELECT 1 FROM player.item_owner_fence WHERE owner_kind=1 AND owner_id=? "
                      "AND session_generation=? FOR UPDATE", {U::UInt(t.owner), U::UInt(t.session)}, {}, 1});
    }
    const auto id = U::Blob(Bytes(reservation.reservation));
    tx.push_back({"SELECT 1 FROM player.item_dungeon_entry WHERE reservation_operation=? "
                  "AND resolved_operation IS NULL FOR UPDATE", {id}, {}, tickets.size()});
    std::uint64_t previousOwner = 0;
    for (const auto& t : tickets) {
        if (t.owner <= previousOwner || !catalog.Find(t.key))
            return std::unexpected(E::InvalidOperation);
        previousOwner = t.owner;
        auto params = Identity(reservation, t);
        params.push_back(U::Int(privateMap));
        tx.push_back({"SELECT 1 FROM player.item_dungeon_entry WHERE reservation_operation=? AND owner_id=? "
                      "AND owner_session_generation=? AND instance_id=? AND category_id=? AND local_id=? "
                      "AND refinement_level=? AND item_revision=? AND item_count=? AND units=? AND item_state_hash=? "
                      "AND BINARY gate_code=? AND reserved_at_ms=? AND resolved_operation IS NULL "
                      "AND (destination_map IS NULL OR destination_map=?) FOR UPDATE", std::move(params), {}, 1});
    }
    for (const auto& t : tickets) {
        // This fresh run can legitimately reuse the previous run's integer index.
        tx.push_back({"UPDATE player.item_dungeon_entry SET return_pending=0 WHERE owner_id=? "
                      "AND destination_map=? AND return_pending=1", {U::UInt(t.owner),U::Int(privateMap)}, {}, {}});
    }
    // A replay of this binding may update zero rows. The locking reads above
    // prove the complete, still-open party and forbid replacement of its target.
    tx.push_back({"UPDATE player.item_dungeon_entry SET destination_map=? "
                  "WHERE reservation_operation=? AND destination_map IS NULL",
                  {U::Int(privateMap), id}, {}, {}});
    std::unique_ptr<SQLMsg> result(sql.DirectTransactionPrepared(std::move(tx)));
    if (!result) return std::unexpected(E::SqlFailure);
    if (result->transactionOutcome == SqlTransactionOutcome::Conflict) return std::unexpected(E::Conflict);
    if (result->transactionOutcome == SqlTransactionOutcome::CommitUnknown) return std::unexpected(E::CommitUnknown);
    if (result->uiSQLErrno || result->transactionOutcome != SqlTransactionOutcome::Committed)
        return std::unexpected(E::SqlFailure);
    return {};
}

namespace {
std::expected<unsigned,E> Resolution(CAsyncSQL& sql,ItemOwner owner,const DungeonEntryDestination& destination)
{
    std::unique_ptr<SQLMsg> rows(sql.DirectQueryPrepared(
        "SELECT resolution FROM player.item_dungeon_entry WHERE reservation_operation=? AND owner_id=? "
        "AND IFNULL(destination_map,0)=?",
        {U::Blob(Bytes(destination.reservation)), U::UInt(owner.id), U::Int(destination.mapIndex)}));
    if (!rows || rows->uiSQLErrno || !rows->Get()) return std::unexpected(E::SqlFailure);
    const auto row = rows->Get()->FetchRow();
    if (!row || !row[0]) return 0;
    unsigned resolution{};
    if (!Number(row[0],resolution) || (resolution != 1 && resolution != 2)) return std::unexpected(E::InvalidStoredData);
    return resolution;
}

// A crash can separate SQL release from the safe-position save. Keep the
// refusal through private reconnects until an authenticated public save is read.
std::expected<bool,E> CheckPendingReturn(CAsyncSQL& sql,ItemOwner owner,std::uint64_t session,std::int32_t savedMap)
{
    const bool publicMap = savedMap > 0 && savedMap < 10000;
    if (savedMap <= 0) return false;
    SqlTransaction tx;
    tx.push_back({"SELECT 1 FROM player.item_owner_fence WHERE owner_kind=1 AND owner_id=? "
                  "AND session_generation=? FOR UPDATE", {U::UInt(owner.id),U::UInt(session)}, {}, 1});
    if (publicMap)
        tx.push_back({"UPDATE player.item_dungeon_entry SET return_pending=0 WHERE owner_id=? AND return_pending=1",
                      {U::UInt(owner.id)}, {}, {}});
    else
        tx.push_back({"SELECT 1 FROM player.item_dungeon_entry WHERE owner_id=? AND return_pending=1 "
                      "AND destination_map=? LIMIT 1 FOR UPDATE", {U::UInt(owner.id),U::Int(savedMap)}, {}, {}});
    std::unique_ptr<SQLMsg> result(sql.DirectTransactionPrepared(std::move(tx)));
    if (!result) return std::unexpected(E::SqlFailure);
    if (result->transactionOutcome == SqlTransactionOutcome::Conflict) return std::unexpected(E::Conflict);
    if (result->uiSQLErrno || result->transactionOutcome != SqlTransactionOutcome::Committed)
        return std::unexpected(E::SqlFailure);
    if (publicMap) return false;
    if (result->vec_pkResult.size()!=2 || !result->vec_pkResult[1]) return std::unexpected(E::InvalidStoredData);
    return result->vec_pkResult[1]->uiNumRows != 0;
}

std::expected<void,E> Resolve(CAsyncSQL& sql,const ItemCatalog& catalog,const LoadedItemOwner& state,
    const DungeonEntryMutation& reservation,bool consume)
{
    std::array<std::uint8_t,16> operation{};
    if (RAND_bytes(operation.data(),operation.size()) != 1) return std::unexpected(E::InvalidOperation);
    const std::array owners{state.fence};
    const auto commit = MakeDungeonEntryResolution(catalog,operation,reservation,consume,owners,state.storages,state.items);
    if (!commit) return std::unexpected(commit.error());
    auto written = CommitItems(sql,catalog,*commit);
    if (!written && written.error() == E::CommitUnknown) {
        auto receipt = FindItemReceipt(sql,catalog,*commit);
        if (!receipt) return std::unexpected(receipt.error());
        if (*receipt) return {};
        written = CommitItems(sql,catalog,*commit);
    }
    if (!written) return std::unexpected(written.error());
    return {};
}
}

std::expected<LoadedItemOwner,E> SettleDungeonEntry(CAsyncSQL& sql,const ItemCatalog& catalog,ItemOwner owner,
    std::uint64_t session,const DungeonEntryDestination& destination,bool consume)
{
    if (owner.kind != ItemOwnerKind::Character || destination.mapIndex < 10000)
        return std::unexpected(E::InvalidOperation);
    const auto pending = LoadPendingDungeonEntries(sql,catalog,owner.id);
    if (!pending) return std::unexpected(pending.error());
    const auto row = std::ranges::find(*pending,destination.reservation,&DungeonEntryMutation::reservation);
    if (row != pending->end()) {
        if (row->destinationMap != destination.mapIndex) return std::unexpected(E::Conflict);
        const auto state = LoadItemOwner(sql,catalog,owner,session);
        if (!state) return std::unexpected(state.error());
        const auto written = Resolve(sql,catalog,*state,*row,consume);
        if (written) return LoadItemOwner(sql,catalog,owner,session);
        // A concurrent settlement can have won since our pending read. Only
        // the exact terminal decision for this owner and run constitutes replay.
        if (written.error() != E::Conflict && written.error() != E::CommitUnknown)
            return std::unexpected(written.error());
    }
    const auto resolution = Resolution(sql,owner,destination);
    if (!resolution) return std::unexpected(resolution.error());
    if (*resolution != (consume ? 1u : 2u)) return std::unexpected(E::Conflict);
    return LoadItemOwner(sql,catalog,owner,session);
}

std::expected<DungeonEntryRecovery,E> RecoverDungeonEntryForLogin(CAsyncSQL& sql,const ItemCatalog& catalog,
    ItemOwner owner,std::uint64_t session,std::optional<DungeonEntryDestination> keep,std::int32_t savedMap)
{
    if (owner.kind != ItemOwnerKind::Character) return std::unexpected(E::InvalidOwner);
    const auto pending = LoadPendingDungeonEntries(sql,catalog,owner.id);
    if (!pending) return std::unexpected(pending.error());
    DungeonEntryRecovery result;
    for (const auto& reservation : *pending) {
        const auto state = LoadItemOwner(sql,catalog,owner,session);
        if (!state) return std::unexpected(state.error());
        if (keep && (!savedMap || savedMap==keep->mapIndex) && reservation.destinationMap >= 10000 && keep->mapIndex == reservation.destinationMap &&
            keep->reservation == reservation.reservation) {
            result.preserved = reservation;
            return result;
        }
        const auto released = Resolve(sql,catalog,*state,reservation,false);
        if (!released) {
            if (released.error() != E::Conflict && released.error() != E::CommitUnknown)
                return std::unexpected(released.error());
            const auto prior = Resolution(sql,owner,{reservation.reservation,reservation.destinationMap});
            if (!prior) return std::unexpected(prior.error());
            if (*prior == 0) return std::unexpected(released.error());
            const auto current = LoadItemOwner(sql,catalog,owner,session);
            if (!current) return std::unexpected(current.error());
            if (*prior == 1) continue;
        }
        result.releasedMap = reservation.destinationMap;
        ++result.released;
    }
    if (keep && !result.released && (!savedMap || savedMap==keep->mapIndex) && keep->mapIndex >= 10000) {
        const auto resolution = Resolution(sql,owner,*keep);
        if (!resolution) return std::unexpected(resolution.error());
        if (*resolution == 1) {
            const auto state = LoadItemOwner(sql,catalog,owner,session);
            if (!state) return std::unexpected(state.error());
            result.alreadyConsumed = true;
        }
    }
    if (!result.alreadyConsumed && savedMap) {
        const auto rejected=CheckPendingReturn(sql,owner,session,savedMap);
        if (!rejected) return std::unexpected(rejected.error());
        result.releasedMap = *rejected ? savedMap : 0;
    }
    return result;
}
std::expected<unsigned,E> RecoverDungeonEntries(CAsyncSQL& sql,const ItemCatalog& c,ItemOwner owner,std::uint64_t session)
{
    const auto recovery = RecoverDungeonEntryForLogin(sql,c,owner,session,std::nullopt);
    if (!recovery) return std::unexpected(recovery.error());
    return recovery->released;
}
}
