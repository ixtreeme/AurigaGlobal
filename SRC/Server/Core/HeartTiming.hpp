#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>

namespace auriga::heart_timing {
using Clock=std::chrono::steady_clock;
struct Plan {
    Clock::time_point boundary;
    int pulses{};
    int64_t dropped{};
};
inline Plan Advance(Clock::time_point lastBoundary,Clock::time_point now,
    std::chrono::microseconds period,int maxPulses) {
    if(period<=std::chrono::microseconds::zero()||maxPulses<=0||now<lastBoundary)return {lastBoundary,0,0};
    const auto due=(now-lastBoundary)/period;
    if(due<=0)return {lastBoundary,0,0};
    const auto dispatched=std::min<int64_t>(due,maxPulses);
    // Consume every elapsed boundary, including discarded backlog, while
    // retaining the fractional interval for the next fixed deadline.
    return {lastBoundary+period*due,static_cast<int>(dispatched),due-dispatched};
}
}
