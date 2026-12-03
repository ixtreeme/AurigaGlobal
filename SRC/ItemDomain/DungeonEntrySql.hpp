#pragma once
#include "ItemPersistenceSql.hpp"
#include <item/DungeonEntry.hpp>
namespace auriga::item::persistence {
// Before concrete writes: bind/resolve the requested reservation and refuse
// every ordinary mutation of an instance still reserved for a dungeon entry.
void DungeonEntryWriteBefore(SqlTransaction&,const ItemCommit&);
std::expected<std::vector<DungeonEntryMutation>,ItemPersistenceError> LoadPendingDungeonEntries(CAsyncSQL&,const ItemCatalog&,std::uint64_t owner);
std::expected<void,ItemPersistenceError> BindDungeonEntry(CAsyncSQL&,const ItemCatalog&,const DungeonEntryMutation&,std::int32_t privateMap);
struct DungeonEntryRecovery {
    std::optional<DungeonEntryMutation> preserved;
    std::int32_t releasedMap{};
    unsigned released{};
    bool alreadyConsumed{};
};
std::expected<DungeonEntryRecovery,ItemPersistenceError> RecoverDungeonEntryForLogin(CAsyncSQL&,const ItemCatalog&,ItemOwner,std::uint64_t session,std::optional<DungeonEntryDestination> keep,std::int32_t savedMap=0);
std::expected<LoadedItemOwner,ItemPersistenceError> SettleDungeonEntry(CAsyncSQL&,const ItemCatalog&,ItemOwner,std::uint64_t session,const DungeonEntryDestination&,bool consume);
std::expected<unsigned,ItemPersistenceError> RecoverDungeonEntries(CAsyncSQL&,const ItemCatalog&,ItemOwner,std::uint64_t session);
}
