#pragma once
#include "../map/MapActivityHandle.hpp"
#include "../map/MapHandles.hpp"
#include <item/TypedGround.hpp>
#include <item/NativeMoney.hpp>
#include <entt/entt.hpp>
#include <functional>
#include <optional>

namespace ecs::ground_loot {
struct Handle {
    entt::entity entity{entt::null};
    explicit operator bool() const { return entity!=entt::null; }
    bool operator==(const Handle&) const = default;
};
// Item/SQL state belongs to this non-spatial ECS controller. The visual can
// disappear during an asynchronous commit without destroying its cleanup work.
struct State {
    static constexpr bool in_place_delete=true;
    entt::entity visual{entt::null};
    auriga::item::GroundLoot loot;
    uint32_t vid{};
    map::MapHandle source;
    int32_t mapIndex{};
    bool pending{};
    uint32_t sourcePid{};
    uint64_t ownedId{};
    std::optional<auriga::item::CurrencyDropIntent> currency;
    std::vector<std::byte> reservedView;
    std::string reservedClaimName;
    uint64_t reservedClaimMs{};
    activity::Handle task;
    uint64_t revision{},operation{};
    int64_t retryMs{},deadlineMs{},deadlinePulse{};
    bool retiring{},lost{};
};
struct VisualLink { Handle controller; };
struct Hooks {
    std::function<int64_t()> nowMs;
    // Claim state is cleared by the service before this notification.
    std::function<void(Handle)> clearClaim;
    // An owned expiry leaf must Begin() a pending operation, or it is retried.
    std::function<void(Handle)> expireOwned;
};
void Configure(Hooks hooks);
Handle Create(State state);
Handle Find(uint32_t vid);
Handle FindCurrency(const std::array<uint8_t,16>& operation);
std::optional<State> Read(Handle handle);
// Identity, timer, operation and retirement fields cannot be changed by Write.
// Payload edits use a copied snapshot; no borrowed State crosses a callback.
bool Write(Handle handle,uint64_t expectedRevision,State replacement);
std::optional<uint64_t> Begin(Handle handle);
bool Complete(Handle handle,uint64_t operation);
bool OperationCurrent(Handle handle,uint64_t operation);
bool SourceCurrent(Handle handle);
bool Placed(Handle handle);
void Schedule(Handle handle);
bool Retire(Handle handle);
void Clear();
}
