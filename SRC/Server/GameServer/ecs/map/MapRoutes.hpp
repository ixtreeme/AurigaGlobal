#pragma once
#include <entt/entt.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <thread>
#include <unordered_map>

namespace ecs::map::routes {
enum class Mode : uint8_t { GeneralChannels, SingleChannel };
enum class Registration : uint8_t { Inserted, Existing, Invalid };

struct RouteKey {
    uint8_t channel{};
    int32_t index{};
};
struct Endpoint {
    uint32_t address{}; // IPv4 bytes in network order, as carried by the wire.
    uint16_t port{};    // Native host-order port, as in the existing protocol.
    bool operator==(const Endpoint&) const = default;
};

// Route metadata outlives individual hosted simulation maps. ECS components own
// each record; the key index contains only complete, non-owning entity handles.
// The existing protocol has no peer generation/withdrawal, so first registration
// remains authoritative until explicit directory teardown.
class Runtime {
public:
    explicit Runtime(Mode mode);
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    Registration Insert(int32_t index, Endpoint endpoint, uint8_t channel);
    std::optional<Endpoint> Resolve(uint8_t channel, int32_t index) const;
    size_t Size() const;
    Mode Policy() const;
    void Clear();

    static bool ValidIndex(int32_t index) noexcept { return index > 0; }
    static bool ValidEndpoint(Endpoint endpoint) noexcept {
        return endpoint.address != 0 && endpoint.address != UINT32_MAX && endpoint.port != 0;
    }

private:
    void Owner() const;
    void Mutable() const;
    uint8_t Channel(uint8_t channel) const;
    static uint64_t Key(uint8_t channel, int32_t index);
    std::optional<Endpoint> Exact(uint8_t channel, int32_t index) const;

    entt::registry registry_;
    std::unordered_map<uint64_t, entt::entity> index_;
    std::thread::id owner_;
    Mode mode_;
};
}
