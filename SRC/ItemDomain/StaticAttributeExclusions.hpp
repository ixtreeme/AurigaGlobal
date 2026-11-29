#pragma once
#include <item/BonusTypes.hpp>
#include <item/ItemKey.hpp>
#include <set>
namespace auriga::item {
class ItemCatalog;
std::set<BonusId> StaticAttributeExclusions(const ItemCatalog&,ItemKey,std::uint16_t);
}
