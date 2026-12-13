#include <item/StorageRuntime.hpp>
#include <item/TypedItemDetails.hpp>
#include <algorithm>
#include <set>
namespace auriga::item {
bool CanMintAccountVoucher(const ItemCatalogEntry& entry) noexcept
{
    const auto* token = std::get_if<ItemCurrencyTokenRow>(&entry.category);
    // This legacy reward keeps its original shop and loot sources and its own NPC sell value.
    return token && token->currency == WalletCurrency::DragonCoin && !entry.base.retired &&
        entry.base.contentCode != "catalog.16.voucher_100_dc_03622683353d";
}
namespace {
using E=ItemPersistenceError;
struct Decision {StorageActor actor;StorageChoice choice;std::uint64_t split=0,amount=0;std::uint32_t units=0;};
void Put(std::vector<std::uint8_t>& b,std::uint64_t v,unsigned n){for(unsigned j=0;j<n;j++)b.push_back(static_cast<std::uint8_t>(v>>(8*j)));}
std::uint64_t Get(std::span<const std::uint8_t> b,unsigned at,unsigned n){std::uint64_t v=0;for(unsigned j=0;j<n;j++)v|=std::uint64_t(b[at+j])<<(8*j);return v;}
std::vector<std::uint8_t> Encode(const Decision& d){std::vector<std::uint8_t> b{'S','T','R',1};const auto& a=d.actor;Put(b,a.pid,4);Put(b,a.account,4);Put(b,a.guild,4);Put(b,a.use.level,2);Put(b,a.use.characterClass,1);Put(b,a.use.sex,1);Put(b,a.use.inCombat,1);Put(b,a.admitted,1);Put(b,a.bankInRange,1);Put(b,a.guildMember,1);Put(b,a.guildLeader,1);Put(b,unsigned(d.choice.route),1);Put(b,unsigned(d.choice.command),1);Put(b,d.choice.subject,8);Put(b,d.choice.units,4);Put(b,d.choice.cell,4);Put(b,d.choice.recipient,4);Put(b,d.split,8);Put(b,d.units,4);Put(b,d.amount,8);return b;}
std::optional<Decision> Read(std::span<const std::uint8_t> b){if(b.size()!=67 || b[0]!='S' || b[1]!='T' || b[2]!='R' || b[3]!=1)return {};for(unsigned i=20;i<=24;i++)if(b[i]>1)return {};Decision d;d.actor.pid=Get(b,4,4);d.actor.account=Get(b,8,4);d.actor.guild=Get(b,12,4);d.actor.use={static_cast<std::uint16_t>(Get(b,16,2)),b[18],b[19]};d.actor.use.inCombat=b[20];d.actor.admitted=b[21];d.actor.bankInRange=b[22];d.actor.guildMember=b[23];d.actor.guildLeader=b[24];d.choice={static_cast<StorageRoute>(b[25]),static_cast<StorageCommand>(b[26]),Get(b,27,8),static_cast<std::uint32_t>(Get(b,35,4)),static_cast<std::uint32_t>(Get(b,39,4)),static_cast<std::uint32_t>(Get(b,43,4))};d.split=Get(b,47,8);d.units=Get(b,55,4);d.amount=Get(b,59,8);return d;}
bool Use(const ItemCatalog& c,const ItemCatalogEntry& e,const StorageActor& a){const auto* u=c.FindUsePolicy(e.base.usePolicy);return !e.base.retired && u && e.base.minimumLevel<=a.use.level && (u->allowedClasses>>a.use.characterClass&1) && (u->allowedSexes>>a.use.sex&1) && (!a.use.inCombat || u->useDuringCombat);}
bool Portable(const PersistentItem& i){return !i.destroyed && i.placement && i.placement->kind!=ItemStorageKind::Equipment && i.placement->kind!=ItemStorageKind::PetCarrier && !i.growthPet && !RecallRequested(i) && (!i.soul || !i.soul->active) && (!i.automatic || !i.automatic->active) && (!i.toggle || !i.toggle->active) && (!i.regalia || !i.regalia->active) && (!i.petSupply || (!i.petSupply->containedSeal && !i.petSupply->equippedSeal));}
const PersistentItem* Find(std::span<const PersistentItem> all,std::uint64_t id){const auto i=std::ranges::find(all,id,[](const auto& p){return p.id.Value();});return i==all.end()?nullptr:&*i;}
bool AccessoryClock(const ItemChange& ch){if(!ch.before || !ch.before->accessory || !ch.after.accessory || !ch.before->placement || ch.before->placement->kind!=ItemStorageKind::Equipment)return false;const auto& b=*ch.before->accessory;const auto& a=*ch.after.accessory;if(b.permanent || a.permanent || !b.activeGrade || a.activeGrade>b.activeGrade || a.unlockedCapacity!=b.unlockedCapacity || (a.activeGrade==b.activeGrade && a.remainingMs>=b.remainingMs))return false;auto copy=*ch.before;copy.revision=ch.after.revision;copy.accessory=a;return copy==ch.after;}
std::expected<StoragePlan,E> Build(const ItemCatalog& c,std::array<std::uint8_t,16> op,std::span<const ItemOwnerFence> fences,std::span<const ItemStorageLayout> layouts,std::span<const PersistentItem> all,std::span<const ItemWallet> wallets,Decision d,std::span<const ItemInstanceId> ids){
    const auto& a=d.actor;const auto& q=d.choice;const ItemOwner actor{ItemOwnerKind::Character,a.pid},account{ItemOwnerKind::Account,a.account};
    if(!a.pid || !a.account || !a.admitted || a.use.characterClass>3 || a.use.sex>1 || unsigned(q.route)<1 || q.route>StorageRoute::PetCollection || unsigned(q.command)<1 || unsigned(q.command)>6 || !q.subject || q.units>10000)return std::unexpected(E::RequirementNotMet);
    ItemCommit out;out.operationId=op;out.catalogRevision=c.Revision();out.catalogHash=c.ContentHash();out.kind=ItemOperationKind::Service;out.outcomeCode=q.route==StorageRoute::Wallet?AccountWalletOutcome:StorageOutcome;
    const auto owner=[&](ItemOwner value)->bool{if(std::ranges::find(out.owners,value,&ItemOwnerFence::owner)!=out.owners.end())return true;const auto f=std::ranges::find(fences,value,&ItemOwnerFence::owner);if(f==fences.end())return false;out.owners.push_back(*f);return true;};if(!owner(actor))return std::unexpected(E::InvalidFence);
    if(q.route==StorageRoute::Wallet){
        if((q.command!=StorageCommand::Redeem && q.command!=StorageCommand::Mint) || !q.units || !owner(account))return std::unexpected(E::InvalidChange);
        const auto w=std::ranges::find_if(wallets,[&](const auto& w){return w.owner==account && w.currency==WalletCurrency::DragonCoin;});if(w==wallets.end() || !w->revision || w->revision==UINT64_MAX || w->balance>INT64_MAX)return std::unexpected(E::InvalidWallet);
        const PersistentItem* source=q.command==StorageCommand::Redeem?Find(all,q.subject):nullptr;const auto key=source?ItemKey::Create(source->key.Category(),source->key.LocalId()):q.subject<=UINT32_MAX?ItemKey::Create(16,static_cast<std::uint32_t>(q.subject)):std::expected<ItemKey,ItemKeyError>(std::unexpected(ItemKeyError::ZeroLocalId));
        if(!key)return std::unexpected(E::InvalidItem);const auto* e=c.Find(*key);const auto* token=e?std::get_if<ItemCurrencyTokenRow>(&e->category):nullptr;if(!token || token->currency!=WalletCurrency::DragonCoin || !Use(c,*e,a) || token->amountPerUnit>std::uint64_t(INT64_MAX)/q.units)return std::unexpected(E::RequirementNotMet);d.units=q.units;d.amount=token->amountPerUnit*q.units;
        if(q.command==StorageCommand::Mint && !CanMintAccountVoucher(*e))return std::unexpected(E::RequirementNotMet);
        auto after=*w;++after.revision;if(q.command==StorageCommand::Redeem){if(!source || !PlainInventoryItem(*source,actor) || source->count<q.units || d.amount>std::uint64_t(INT64_MAX)-w->balance)return std::unexpected(E::InvalidItem);auto p=*source;++p.revision;p.count-=q.units;if(!p.count){p.destroyed=true;p.placement.reset();}out.items.push_back({*source,p});after.balance+=d.amount;}
        else{if(w->balance<d.amount)return std::unexpected(E::InvalidWallet);const auto f=std::ranges::find(fences,actor,&ItemOwnerFence::owner);std::vector<PersistentItem> inventory;for(const auto& i:all)if(i.owner==actor)inventory.push_back(i);const auto grant=MakeGrantCommit(c,op,*f,layouts,inventory,ItemGrant{*key,0,q.units},ids);if(!grant)return std::unexpected(grant.error());out.items=grant->items;after.balance-=d.amount;}
        out.wallets.push_back({*w,after});
    }else{
        ItemOwner from=actor,to=actor;ItemStorageKind sourceKind=ItemStorageKind::Inventory,destination=ItemStorageKind::Inventory;
        const bool collection=IsCollectionRoute(q.route);
        if(q.route==StorageRoute::Bank || collection){
            if(!collection && !a.bankInRange)return std::unexpected(E::RequirementNotMet);if(q.command==StorageCommand::Deposit){to=account;destination=ItemStorageKind::Safebox;}else if(q.command==StorageCommand::Withdraw){from=account;sourceKind=ItemStorageKind::Safebox;}else if(q.command==StorageCommand::Rearrange){from=to=account;sourceKind=destination=ItemStorageKind::Safebox;}else return std::unexpected(E::InvalidChange);}
        else if(q.route==StorageRoute::Mall){if(q.command!=StorageCommand::Withdraw)return std::unexpected(E::InvalidChange);from=account;sourceKind=ItemStorageKind::Mall;}
        else if(q.route==StorageRoute::Guild){if(!a.guild || !a.guildMember)return std::unexpected(E::RequirementNotMet);const ItemOwner guild{ItemOwnerKind::Guild,a.guild};if(q.command==StorageCommand::Deposit){to=guild;destination=ItemStorageKind::GuildStorage;}else if(a.guildLeader && q.command==StorageCommand::Withdraw){from=guild;sourceKind=ItemStorageKind::GuildStorage;}else if(a.guildLeader && q.command==StorageCommand::Rearrange){from=to=guild;sourceKind=destination=ItemStorageKind::GuildStorage;}else return std::unexpected(E::RequirementNotMet);}
        else if(q.route==StorageRoute::Mail){if(q.command==StorageCommand::Send && q.recipient && q.recipient!=a.pid){to={ItemOwnerKind::Character,q.recipient};destination=ItemStorageKind::Mail;}else if(q.command==StorageCommand::Withdraw){sourceKind=ItemStorageKind::Mail;}else return std::unexpected(E::InvalidChange);}
        else if(q.route==StorageRoute::Awards){if(q.command!=StorageCommand::Withdraw)return std::unexpected(E::InvalidChange);sourceKind=ItemStorageKind::PendingAward;}
        const auto sourceId=sourceKind==ItemStorageKind::Safebox ? AccountStorageId(q.route) : 1;
        const auto destinationId=destination==ItemStorageKind::Safebox ? AccountStorageId(q.route) : 1;
        if (!owner(from) || !owner(to))
            return std::unexpected(E::InvalidFence);
        const auto* item=Find(all,q.subject);
        if (!item || item->owner!=from || !ValidatePersistentItem(c,*item) || !Portable(*item) ||
            item->placement->kind!=sourceKind || item->placement->storageId!=sourceId ||
            (collection && !CanStoreInCollection(c,*item,q.route)))
            return std::unexpected(E::InvalidItem);
        const auto* entry=c.Find(item->key);const auto* trade=c.FindTradePolicy(entry->base.tradePolicy);const bool unrelated=q.route==StorageRoute::Guild || (q.route==StorageRoute::Mail && q.command==StorageCommand::Send);if(unrelated && (item->boundTo || !trade || !trade->allowTrade))return std::unexpected(E::TransferDenied);
        if(item->boundTo && item->boundTo!=actor && item->boundTo!=account)return std::unexpected(E::TransferDenied);
        const auto count=q.units?q.units:item->count;if(!count || count>item->count || q.command==StorageCommand::Rearrange && count!=item->count)return std::unexpected(E::InvalidChange);d.units=count;
        auto moved=*item;moved.owner=to;moved.count=count;if(item->boundTo==account && to==actor)moved.boundTo=actor;
        if(count<item->count){auto plain=*item;plain.owner=actor;plain.boundTo=item->boundTo?std::optional{actor}:std::nullopt;plain.placement->kind=ItemStorageKind::Inventory;if(!PlainInventoryItem(plain,actor) || ids.empty() || Find(all,ids[0].Value()))return std::unexpected(E::InvalidItem);d.split=ids[0].Value();moved.id=ids[0];moved.revision=1;auto remain=*item;remain.count-=count;++remain.revision;out.items.push_back({*item,remain});}
        else ++moved.revision;
        const auto target=std::ranges::find_if(layouts,[&](const auto& l){return l.storage.owner==to && l.storage.kind==destination && l.storage.id==destinationId;});if(target==layouts.end())return std::unexpected(E::InvalidStorage);
        std::set<std::uint32_t> occupied;for(const auto& i:all)if(!i.destroyed && i.placement && i.owner==to && i.placement->kind==destination && i.placement->storageId==destinationId && !(count==item->count && i.id==item->id)){auto cells=OccupiedItemCells(c,i,*target);if(!cells)return std::unexpected(cells.error());occupied.insert(cells->begin(),cells->end());}
        const auto place=[&](std::uint32_t at){moved.placement=ItemPlacement{destination,destinationId,at};auto cells=OccupiedItemCells(c,moved,*target);return cells && std::ranges::none_of(*cells,[&](auto at){return occupied.contains(at);});};
        bool placed=false;if(q.cell!=UINT32_MAX)placed=place(q.cell);else for(std::uint32_t at=0;at<std::uint32_t(target->columns)*target->rows*target->pages && !placed;at++)placed=place(at);if(!placed)return std::unexpected(E::InvalidPlacement);d.choice.cell=moved.placement->anchor;
        if(count==item->count){auto unchanged=moved;unchanged.revision=item->revision;if(unchanged==*item)return std::unexpected(E::InvalidChange);out.items.push_back({*item,moved});}else out.items.push_back({{},moved});
    }
    for(const auto& ch:out.items)for(const auto* i:{ch.before?&*ch.before:nullptr,&ch.after})if(i && i->placement){const auto l=std::ranges::find(layouts,ItemStorage{i->owner,i->placement->kind,i->placement->storageId},&ItemStorageLayout::storage);if(l==layouts.end())return std::unexpected(E::InvalidStorage);if(std::ranges::find(out.storages,*l)==out.storages.end())out.storages.push_back(*l);}
    out.result=Encode(d);return StoragePlan{std::move(out),d.amount,d.units};
}
}
bool CollectionAcceptsDefinition(const ItemCatalogEntry& entry, StorageRoute route)
{
    const auto* companion=std::get_if<ItemCompanionRow>(&entry.category);
    if (!IsCollectionRoute(route) || !companion || companion->clock!=CompanionClock::Permanent || entry.base.retired)
        return false;
    return route==StorageRoute::MountCollection
        ? companion->kind==CompanionKind::Mount
        : companion->kind==CompanionKind::Pet;
}

bool CanStoreInCollection(const ItemCatalog& catalog, const PersistentItem& item, StorageRoute route)
{
    const auto* entry=catalog.Find(item.key);
    return entry && Portable(item) && CollectionAcceptsDefinition(*entry, route);
}

std::optional<StorageAuthorization> StorageWriteAuthorization(const ItemCommit& r){const auto d=Read(r.result);if(!d || (r.outcomeCode!=StorageOutcome && r.outcomeCode!=AccountWalletOutcome))return {};return StorageAuthorization{d->actor,d->choice};}
std::expected<StoragePlan,ItemPersistenceError> MakeStorageCommit(const ItemCatalog& c,std::array<std::uint8_t,16> op,std::span<const ItemOwnerFence> fences,std::span<const ItemStorageLayout> layouts,std::span<const PersistentItem> all,std::span<const ItemWallet> wallets,StorageActor actor,StorageChoice choice,std::span<const ItemInstanceId> ids){auto plan=Build(c,op,fences,layouts,all,wallets,{actor,choice},ids);if(!plan)return plan;if(const auto valid=ValidateItemCommit(c,plan->commit);!valid)return std::unexpected(valid.error());return plan;}
bool ValidStorageWrite(const ItemCatalog& c,const ItemCommit& r){const auto d=Read(r.result);if(!d || r.kind!=ItemOperationKind::Service || r.ground || r.learning || r.petStudyCooldown || (d->choice.route==StorageRoute::Wallet)!=(r.outcomeCode==AccountWalletOutcome))return false;
    const ItemOwner actor{ItemOwnerKind::Character,d->actor.pid},account{ItemOwnerKind::Account,d->actor.account};
    if(d->choice.command==StorageCommand::Mint){
        const auto key=ItemKey::Create(16,static_cast<std::uint32_t>(d->choice.subject));const auto* e=key?c.Find(*key):nullptr;const auto* token=e?std::get_if<ItemCurrencyTokenRow>(&e->category):nullptr;if(d->choice.subject>UINT32_MAX || !d->actor.admitted || !d->actor.pid || !d->actor.account || d->actor.use.characterClass>3 || d->actor.use.sex>1 || !token || !CanMintAccountVoucher(*e) || !Use(c,*e,d->actor) || !d->units || d->units!=d->choice.units || d->units>10000 || token->amountPerUnit>std::uint64_t(INT64_MAX)/d->units || d->amount!=token->amountPerUnit*d->units || r.wallets.size()!=1 || r.wallets[0].before.owner!=account || r.wallets[0].before.currency!=WalletCurrency::DragonCoin || r.wallets[0].before.balance<d->amount || r.wallets[0].after.balance!=r.wallets[0].before.balance-d->amount || r.owners.size()!=2 || std::ranges::none_of(r.owners,[&](auto f){return f.owner==actor;}))return false;
        std::uint64_t total=0;for(const auto& ch:r.items){if(AccessoryClock(ch))continue;const auto& a=ch.after;if(a.owner!=actor || a.key!=*key || a.refinementLevel || a.destroyed || !a.placement || a.placement->kind!=ItemStorageKind::Inventory)return false;if(ch.before){auto p=*ch.before;if(!PlainInventoryItem(p,actor) || p.count>=a.count)return false;total+=a.count-p.count;p.count=a.count;p.revision=a.revision;if(p!=a)return false;}else{PersistentItem p{a.id,*key,actor};p.count=a.count;p.placement=a.placement;if(e->base.binding==BindingPolicy::OnAcquire)p.boundTo=actor;if(p!=a)return false;total+=a.count;}}return total==d->units;
    }
    std::vector<PersistentItem> before;for(const auto& ch:r.items){if(ch.before)before.push_back(*ch.before);else if(ch.after.id.Value()!=d->split)return false;}std::vector<ItemWallet> wallets;for(const auto& w:r.wallets)wallets.push_back(w.before);std::vector<ItemInstanceId> ids;if(d->split){auto id=ItemInstanceId::Create(d->split);if(!id)return false;ids.push_back(*id);}const auto expected=Build(c,r.operationId,r.owners,r.storages,before,wallets,*d,ids);if(!expected || expected->commit.result!=r.result || expected->commit.wallets.size()!=r.wallets.size() || expected->commit.owners!=r.owners)return false;
    for(unsigned j=0;j<r.wallets.size();j++)if(r.wallets[j].before!=expected->commit.wallets[j].before || r.wallets[j].after!=expected->commit.wallets[j].after)return false;
    unsigned matched=0;for(const auto& ch:r.items){const auto i=std::ranges::find(expected->commit.items,ch.after.id,[](const auto& x){return x.after.id;});if(i==expected->commit.items.end()){if(!AccessoryClock(ch))return false;}else{if(ch.before!=i->before || ch.after!=i->after)return false;matched++;}}return matched==expected->commit.items.size();
}
}
