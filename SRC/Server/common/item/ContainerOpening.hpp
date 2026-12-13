#pragma once
#include "PersistentItems.hpp"
#include "TypedItemDetails.hpp"

namespace auriga::item
{
enum class ContainerOpeningError { Invalid, Denied, KeyRequired, WrongKey, NoRoom, WalletLimit, Unsupported, Level, Unavailable };
enum class ContainerOpeningStatus : std::uint8_t { Closed, Ready, Opened, Pending, Busy, Invalid, Denied, KeyRequired, WrongKey, NoRoom, WalletLimit, Unsupported, Stale, Failed, Level, Cooldown };
struct ContainerActor { std::uint16_t level=0; std::uint8_t characterClass=0,sex=0; bool inCombat=false; bool worldSpawnsAdmitted=false; };
struct ContainerOpeningRequest { ItemInstanceId box; std::optional<ItemInstanceId> key; ContainerActor actor; std::uint64_t nowUtcMs=0; };
struct ContainerWorldReward {LootRewardKind kind{};std::uint32_t definition=0;bool operator==(const ContainerWorldReward&)const=default;};
constexpr bool ContainerWorldSpawn(LootRewardKind kind) noexcept {return kind==LootRewardKind::SpawnMonster || kind==LootRewardKind::SpawnMonsterGroup;}
struct ContainerOpeningPlan { ItemCommit commit; std::vector<std::uint16_t> won; std::uint64_t gold=0; std::vector<ContainerWorldReward> worldRewards; std::vector<ItemGrant> received; };
std::size_t DispatchContainerWorldRewards(std::span<const ContainerWorldReward>,bool written,bool replay,const std::function<void(const ContainerWorldReward&)>&);
inline constexpr std::uint16_t ContainerOpeningOutcome=0x1301;
inline constexpr std::uint32_t ContainerBatchLimit=64;
struct ContainerBatchPlan {
    ContainerOpeningPlan plan;
    std::uint32_t opened=0;
    std::optional<ContainerOpeningError> stop;
};
struct ContainerBatchResult {
    std::uint32_t opened=0;
    ContainerOpeningStatus stop=ContainerOpeningStatus::Ready;
};
// Exhaustive admission of all independent item outcomes is bounded. Gold is
// checked at its maximum; guaranteed item rows do not multiply this budget.
inline constexpr std::size_t MaxUncertainContainerItems=8;
bool ContainerItemUsable(const PersistentItem&,ItemOwner);
std::expected<void,ContainerOpeningError> ValidateContainerContents(const ItemCatalog&,ItemKey);
std::expected<ContainerOpenRequest,ContainerOpeningError> CheckContainerOpening(const ItemCatalog&,
    ContainerOpeningRequest,ItemOwner,std::span<const PersistentItem>);
std::expected<ContainerOpeningPlan,ContainerOpeningError> MakeContainerOpeningCommit(const ItemCatalog&,
    std::array<std::uint8_t,16>,ItemOwnerFence,std::span<const ItemStorageLayout>,std::span<const PersistentItem>,
    std::span<const ItemWallet>,ContainerOpeningRequest,std::span<const ItemInstanceId>,const LootDraw&,
    const ItemCatalog* rewardCatalog=nullptr);
std::expected<ContainerBatchPlan,ContainerOpeningError> MakeContainerBatchCommit(const ItemCatalog&,
    std::array<std::uint8_t,16>,ItemOwnerFence,std::span<const ItemStorageLayout>,std::span<const PersistentItem>,
    std::span<const ItemWallet>,ContainerOpeningRequest,std::uint32_t,std::span<const ItemInstanceId>,
    const LootDraw&,const ItemCatalog* rewardCatalog=nullptr);
// GC233 v2 adds each reward's refinement level; empty envelope remains 69 bytes.
std::expected<std::vector<std::byte>,TypedInventoryWireError> EncodeContainerOpening(const ItemCatalog&,
    std::uint64_t session,const PersistentItem* box,const PersistentItem* key,std::uint64_t ownerRevision,
    ContainerOpeningStatus,std::span<const std::uint64_t> keys,std::span<const std::uint16_t> won,std::optional<ContainerBatchResult> batch={});
}
