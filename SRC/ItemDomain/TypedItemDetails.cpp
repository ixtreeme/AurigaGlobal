#include <item/TypedItemDetails.hpp>
#include <item/ItemWireCodec.hpp>
#include <item/BonusRegistry.hpp>
#include <item/AccessoryRuntime.hpp>
#include <item/DungeonItems.hpp>
#include <item/IdentityScrolls.hpp>
#include <limits>
#include <set>
#include <algorithm>
#include <stdexcept>

namespace auriga::item
{
namespace
{
struct TooLarge {};
struct Writer
{
    std::vector<std::byte> bytes;
    void Put(std::uint64_t value, unsigned count)
    {
        if(bytes.size()+count > (1u<<20)) throw TooLarge{};
        for(unsigned i=0;i<count;++i) bytes.push_back(std::byte((value>>(8*i))&255));
    }
    void Text(std::string_view text)
    {
        if(text.size()>65535) throw TooLarge{};
        Put(text.size(),2); for(unsigned char c:text) Put(c,1);
    }
    void Key(ItemKey key) { for(auto b:EncodeItemKey(key)) Put(std::to_integer<unsigned char>(b),1); }
};

bool PetHatchAction(const ItemCatalog& catalog, const ItemCatalogEntry& entry)
{
    if (!SupportsPersistentItem(catalog, entry)) return false;
    if (catalog.FindPetHatchFor(entry.base.key)) return true;
    const auto* seal = std::get_if<ItemCompanionRow>(&entry.category);
    return seal && seal->kind == CompanionKind::GrowthPet;
}

bool PetServiceAction(const ItemCatalog& catalog, const ItemCatalogEntry& entry)
{
    const auto* row = std::get_if<ItemPetSupplyRow>(&entry.category);
    const auto* profile = row ? catalog.FindPetSupplyProfile(row->profile) : nullptr;
    return !entry.base.retired && profile && (profile->kind == PetSupplyKind::ExtendLife ||
        profile->kind == PetSupplyKind::PermanentLife || profile->kind == PetSupplyKind::Enchant);
}
}
std::expected<std::vector<std::byte>, TypedInventoryWireError> EncodeTypedItemDetails(
    const ItemCatalog& c, std::span<const PersistentItem> items, bool ownedDropEnabled,
    std::span<const ItemGrant> extraStates, std::span<const ItemKey> scriptedUse, bool includeRefinements)
{
    try
    {
        std::set<ItemKey> keys;
        std::set<std::pair<ItemKey,std::uint16_t>> states;
        std::map<std::uint32_t,const RefinementRecipe*> recipes;
        std::set<std::pair<ItemKey,std::uint16_t>> sources;
        std::set<ItemKey> refinable;
        for(const auto& item:items)
        {
            keys.insert(item.key); states.emplace(item.key,item.refinementLevel);
            for(const auto& stone:item.stones) if(stone.stone)
            { keys.insert(*stone.stone); states.emplace(*stone.stone,stone.refinementLevel); }
            sources.emplace(item.key,item.refinementLevel);
        }
        for(const auto& extra:extraStates)
        { keys.insert(extra.key); states.emplace(extra.key,extra.refinementLevel); sources.emplace(extra.key,extra.refinementLevel); }
        if(includeRefinements)for(const auto& [key,level]:sources)
            for(const auto* r:c.RefinementRecipesFrom(key,level))
            {
                refinable.insert(key); recipes.emplace(r->id,r); keys.insert(r->target); states.emplace(r->target,r->targetLevel);
                for(const auto& ingredient:r->ingredients)
                { keys.insert(ingredient.key); states.emplace(ingredient.key,ingredient.refinementLevel); }
            }
        if(keys.size()>65535 || states.size()>65535 || recipes.size()>65535) throw TooLarge{};
        const bool wide=std::ranges::any_of(keys,[&](auto key){const auto* e=c.Find(key);const auto* r=e ? std::get_if<ItemConsumableRow>(&e->category) : nullptr;const auto* p=r ? c.FindRecovery(r->recoveryProfile) : nullptr;return (e && (PetHatchAction(c,*e) || std::holds_alternative<ItemToolRow>(e->category) || std::holds_alternative<ItemFishingRow>(e->category) || std::holds_alternative<ItemPolymorphRow>(e->category) || std::holds_alternative<ItemSkillBookRow>(e->category))) || (r && (c.FindCharacterService(key) || r->bookAidProfile || r->attributeServiceProfile || r->timedEffectProfile || r->toggleEffectProfile || (p && (p->Data().Delivery()==RecoveryDelivery::Reserve || p->Data().Delivery()==RecoveryDelivery::Periodic || p->Data().Delivery()==RecoveryDelivery::Automatic))));});
        const bool forge=std::ranges::any_of(keys,[](auto key){return key.Category()==ItemCategory::ForgeAid;});
        const bool special = forge || std::ranges::any_of(keys, [&](ItemKey key) {
            if (key.Category() == ItemCategory::Soul || key.Category() == ItemCategory::Regalia ||
                key.Category() == ItemCategory::BonusTool) return true;
            if (key.Category() != ItemCategory::Special) return false;
            const auto* entry = c.Find(key);
            return entry && PetServiceAction(c, *entry);
        });
        const bool levelPolicies=std::ranges::any_of(states,[&](const auto& state){const auto* e=c.Find(state.first);const auto* p=e?c.FindRefinement(e->base.refinementProfile):nullptr;const auto* s=p?p->FindLevel(state.second):nullptr;return s && (s->minimumLevel || s->buyAmount || s->sellAmount);});
        Writer w; w.Put(TypedItemDetailsHeader,1); w.Put(0,4); w.Put(levelPolicies ? 5 : forge ? 4 : special ? 3 : wide ? 2 : 1,1); w.Put(c.Revision(),8);
        for(auto b:c.ContentHash()) w.Put(b,1);
        w.Put(keys.size(),2);
        for(auto key:keys)
        {
            const auto* entry=c.Find(key);
            if(!entry) return std::unexpected(TypedInventoryWireError::MissingCatalogItem);
            const auto& b=entry->base;
            const auto* use=c.FindUsePolicy(b.usePolicy);
            const auto* trade=c.FindTradePolicy(b.tradePolicy);
            const auto* appearance=b.appearanceProfile ? c.FindAppearance(*b.appearanceProfile) : nullptr;
            unsigned slot=0,actions=TypedActionMove;
            std::visit([&](const auto& row) {
                if constexpr(requires { row.slot; }) slot=static_cast<unsigned>(row.slot);
                if constexpr(std::is_same_v<std::decay_t<decltype(row)>,ItemConsumableRow>)
                {
                    if(row.socketServiceProfile) actions|=TypedActionSocket;
                    if(row.bookAidProfile || c.FindCharacterService(key)) actions|=TypedActionBook;
                    if(row.attributeServiceProfile) actions|=TypedActionAttributes;
                    if(row.timedEffectProfile || row.toggleEffectProfile)actions|=TypedActionEffects;
                    const auto* recovery=c.FindRecovery(row.recoveryProfile);
                    if(recovery && recovery->Data().Delivery()==RecoveryDelivery::Instant) actions|=TypedActionUse;
                    if(recovery && (recovery->Data().Delivery()==RecoveryDelivery::Reserve || recovery->Data().Delivery()==RecoveryDelivery::Periodic || recovery->Data().Delivery()==RecoveryDelivery::Automatic)) actions|=TypedActionRecovery;
                }
            },entry->category);
            if(const auto* box=std::get_if<ItemContainerRow>(&entry->category);box && (box->kind==ContainerKind::Use || box->kind==ContainerKind::Locked))actions|=TypedActionOpen;
            if(const auto* stone=std::get_if<ItemSocketStoneRow>(&entry->category);stone && stone->kind==SocketStoneKind::Insertable)actions|=TypedActionSocket;
            if(key.Category()==ItemCategory::Material && AccessoryMaterial(c,key))actions|=TypedActionSocket;
            if(std::holds_alternative<ItemCurrencyTokenRow>(entry->category) && c.CurrencyMode(key)!=CurrencyTokenMode::GroundGold)actions|=TypedActionRedeem;
            if (const auto* quest = std::get_if<ItemQuestRow>(&entry->category);
                quest && quest->dispatch == QuestItemDispatch::FirstHandler &&
                (BuiltinQuestHandler(quest->groupCode) != BuiltinQuestItem::None ||
                 ((quest->groupCode.empty() || FindTimedQuestPetSealClock(c, key)) &&
                  std::ranges::find(scriptedUse, key) != scriptedUse.end())))
                actions |= TypedActionUse;
            if (key.Category() == ItemCategory::Accessory && std::ranges::find(scriptedUse, key) != scriptedUse.end())
                actions |= TypedActionUse;
            if (entry->base.contentCode == RuneCooldownStoneCode)
                actions |= TypedActionUse;
            if(const auto* fish=std::get_if<ItemFishingRow>(&entry->category);fish && (fish->kind==FishingKind::LiveFish || (fish->kind==FishingKind::DeadFish && fish->grillResult)))actions|=TypedActionFish;
            if(const auto* tool=std::get_if<ItemToolRow>(&entry->category)){if(tool->kind==ToolKind::Detector)actions|=TypedActionUse;else{slot=1;actions|=TypedActionTool;}}
            if(const auto* bait=std::get_if<ItemFishingRow>(&entry->category);bait && bait->kind==FishingKind::Bait)actions|=TypedActionTool;
            if(std::holds_alternative<ItemPolymorphRow>(entry->category))actions|=TypedActionPolymorph;
            if(std::holds_alternative<ItemSkillBookRow>(entry->category))actions|=TypedActionBook;
            const auto* companion = std::get_if<ItemCompanionRow>(&entry->category);
            const bool growth = companion && companion->kind == CompanionKind::GrowthPet;
            const bool hatch = PetHatchAction(c, *entry);
            if (companion && SupportsPersistentItem(c,*entry)) actions|=TypedActionUse;
            if (hatch) actions|=TypedActionPetHatch;
            if (PetServiceAction(c, *entry)) actions|=TypedActionPetService;
            if(DungeonItemUseRole(c,key)!=DungeonUseRole::None)actions|=TypedActionUse;
            if(const auto* costume=std::get_if<ItemCostumeRow>(&entry->category))slot=CostumeSlot(costume->kind);
            if(const auto* r=std::get_if<ItemRegaliaRow>(&entry->category))slot=RegaliaSlot(*r);
            if(key.Category()==ItemCategory::Regalia || key.Category()==ItemCategory::BonusTool)actions|=TypedActionSpecialBonus;
            if(key.Category()==ItemCategory::ForgeAid)actions|=TypedActionForge;
            if(key.Category()==ItemCategory::Soul)actions|=TypedActionSoul;
            if(std::holds_alternative<ItemAmmoRow>(entry->category))slot=20;
            if(slot && slot<=EquipmentSlotCount) actions|=TypedActionEquip;
            if(!growth && refinable.contains(key)) actions|=TypedActionRefine;
            if(!growth && ownedDropEnabled && trade && trade->allowDrop && trade->allowTrade) actions|=TypedActionDrop;
            if(b.retired) actions=hatch && companion ? TypedActionPetHatch : 0;
            w.Key(key); w.Text(b.contentCode); w.Text(b.nameKey); w.Text(b.descriptionKey);
            w.Text(b.iconAsset); w.Text(appearance ? appearance->modelAsset : "");
            w.Put(b.width,1); w.Put(b.height,1); w.Put(b.minimumLevel,2);
            w.Put(use ? use->allowedClasses : 0,1); w.Put(use ? use->allowedSexes : 0,1);
            w.Put(slot,1); w.Put(actions,levelPolicies || special ? 4 : wide ? 2 : 1);
        }
        w.Put(states.size(),2);
        for(const auto& [key,level]:states)
        {
            const auto stats=c.RefinedBaseStats(key,level);
            const auto profiles=c.BonusProfilesAt(key,level);
            if(!stats || !profiles) return std::unexpected(TypedInventoryWireError::BadValue);
            w.Key(key); w.Put(level,2);
            for(auto stat:stats->Values()) w.Put(static_cast<std::uint64_t>(stat),8);
            std::map<BonusId,std::int64_t> bonuses;
            for(const auto* profile:{profiles->base,profiles->refinement}) if(profile)
                for(const auto& bonus:profile->Data().entries) bonuses[bonus.bonus]+=bonus.valueScaled;
            if(bonuses.size()>255) throw TooLarge{};
            w.Put(bonuses.size(),1);
            for(const auto& [id,value]:bonuses) { w.Put(static_cast<std::uint32_t>(id),4); w.Put(static_cast<std::uint64_t>(value),8); }
            if(levelPolicies){const auto policy=c.LevelPolicy(key,level);w.Put(policy.minimumLevel,2);w.Put(policy.buyAmount,8);w.Put(policy.sellAmount,8);}
        }
        w.Put(recipes.size(),2);
        for(const auto& [id,r]:recipes)
        {
            w.Put(id,4); w.Key(r->source); w.Put(r->sourceLevel,2); w.Key(r->target); w.Put(r->targetLevel,2);
            w.Put(r->goldCost,8); w.Put(r->successChanceBp,2); w.Put(static_cast<unsigned>(r->failure),1);
            w.Put(r->failureLevel.value_or(65535),2);
            if(r->ingredients.size()>255) throw TooLarge{};
            w.Put(r->ingredients.size(),1);
            for(const auto& ingredient:r->ingredients) { w.Key(ingredient.key); w.Put(ingredient.refinementLevel,2); w.Put(ingredient.count,4); }
        }
        w.Put(BonusDefinitions.size(),1);
        for(const auto& bonus:BonusDefinitions) { w.Put(bonus.id,4); w.Put(static_cast<unsigned>(bonus.unit),1); w.Text(bonus.displayKey); }
        for(unsigned i=0;i<4;++i) w.bytes[1+i]=std::byte((w.bytes.size()>>(i*8))&255);
        return std::move(w.bytes);
    }
    catch(const TooLarge&) { return std::unexpected(TypedInventoryWireError::TooLarge); }
}
}
