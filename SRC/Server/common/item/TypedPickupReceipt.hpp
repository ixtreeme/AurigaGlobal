#pragma once
#include "PersistentItems.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace auriga::item
{
// Read only the committed changes. Storage rearrangement and in-place updates
// do not grant an item. Ground escrow is excluded until the item is picked up.
inline std::vector<ItemGrant> ReceivedItems(const ItemCommit& commit, ItemOwner receiver)
{
    if (receiver.kind!=ItemOwnerKind::Character || commit.kind==ItemOperationKind::Move)
        return {};
    const auto carriedByReceiver=[receiver](const PersistentItem& item) {
        return item.owner==receiver && !item.destroyed && item.placement &&
            !(item.placement->kind==ItemStorageKind::TradeEscrow && item.placement->storageId==OwnedGroundStorageId);
    };
    std::map<std::pair<ItemKey,std::uint16_t>,std::uint64_t> received;
    for (const auto& change:commit.items)
    {
        if (!carriedByReceiver(change.after)) continue;
        const auto countBefore=change.before && carriedByReceiver(*change.before) ? change.before->count : 0;
        if(change.after.count>countBefore)
            received[{change.after.key,change.after.refinementLevel}]+=change.after.count-countBefore;
    }
    std::vector<ItemGrant> grants;
    for (const auto& [item,count]:received)
    {
        auto remaining=count;
        while (remaining)
        {
            const auto quantity=static_cast<std::uint32_t>(std::min<std::uint64_t>(remaining,std::numeric_limits<std::uint32_t>::max()));
            grants.push_back({item.first,item.second,quantity});
            remaining-=quantity;
        }
    }
    return grants;
}

// GC_CHAT_NEW index 102: count#canonical typed link, never a prototype or name lookup.
inline std::optional<std::string> TypedPickupReceipt(const ItemGrant& grant, std::string_view name)
{
    if (!grant.count || name.empty() || name.size()>160 ||
        name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")!=std::string_view::npos)
        return std::nullopt;
    return std::to_string(grant.count)+"#|Hti:"+std::to_string(static_cast<unsigned>(grant.key.Category()))+
        ":"+std::to_string(grant.key.LocalId())+":"+std::to_string(grant.refinementLevel)+
        ":"+std::to_string(grant.count)+":0::|h["+std::string(name)+"]|h";
}
}
