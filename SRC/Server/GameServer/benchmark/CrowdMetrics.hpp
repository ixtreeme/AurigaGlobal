#pragma once
#include <chrono>
#include <cstdint>

namespace auriga::crowd {
// Owner-thread, opt-in phase telemetry. Frame excludes the scheduler's idle
// sleep; start gaps and due pulses expose missed deadlines/catch-up separately.
class Frame {
public:
    explicit Frame(int pulses);
    ~Frame();
    void HeartbeatDone();
    void WorldDone();
    void IoDone();
private:
    using Clock = std::chrono::steady_clock;
    bool enabled_{};
    int pulses_{};
    Clock::time_point start_, heartbeat_, world_, io_;
};
void RecordDamage(int64_t before, int64_t after);
}
