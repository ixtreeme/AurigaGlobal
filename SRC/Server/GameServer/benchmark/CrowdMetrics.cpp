#include "../core/stdafx.h"
#include "CrowdMetrics.hpp"
#include <Core/server_config.h>
#include "../network/desc.h"
#include "../network/desc_manager.h"
#include <cstdlib>
#include <fstream>
#include <iomanip>

extern int total_bytes_written;
namespace auriga::crowd {
namespace {
struct State {
    std::ofstream file;
    uint64_t hits{}, damage{};
    uint32_t written{};
    std::chrono::steady_clock::time_point previous;
    State() {
        // The instance name separates metrics even with a shared cwd. No
        // per-packet logging or cross-thread transport access is added.
        const char* enabled=std::getenv("AURIGA_CROWD_METRICS");
        if(enabled && std::string_view(enabled)=="1") {
            file.open(auriga::config::LogPath("crowd-frames").replace_extension(".csv"),std::ios::trunc);
            file<<"utc_ms,gap_ms,heartbeat_ms,world_ms,io_ms,active_ms,pulses,clients,buffered_bytes,largest_buffer,pending_ops,written_bytes,damage_hits,damage\n";
            file<<std::fixed<<std::setprecision(4);
        }
    }
};
State& Metrics(){static State state;return state;}
double Ms(std::chrono::steady_clock::duration d){return std::chrono::duration<double,std::milli>(d).count();}
}
Frame::Frame(int pulses):enabled_(Metrics().file.is_open()),pulses_(pulses){if(enabled_)start_=Clock::now();}
void Frame::HeartbeatDone(){if(enabled_)heartbeat_=Clock::now();}
void Frame::WorldDone(){if(enabled_)world_=Clock::now();}
void Frame::IoDone(){if(enabled_)io_=Clock::now();}
Frame::~Frame(){
    if(!enabled_)return;
    auto& state=Metrics();
    // A very early I/O shutdown can leave the phase markers unset.
    if(io_<start_)return;
    uint64_t buffered=0,largest=0,pending=0;size_t clients=0;
    for(auto* desc:DESC_MANAGER::instance().GetClientSet())if(desc){
        ++clients;const auto bytes=desc->GetOutputBuffer()?buffer_size(desc->GetOutputBuffer()):0;
        buffered+=bytes;largest=std::max<uint64_t>(largest,bytes);pending+=desc->PendingAsyncOps();
    }
    const uint32_t written=static_cast<uint32_t>(total_bytes_written);
    const auto utc=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    state.file<<utc<<','<<(state.previous.time_since_epoch().count()?Ms(start_-state.previous):0)<<','
        <<Ms(heartbeat_-start_)<<','<<Ms(world_-heartbeat_)<<','<<Ms(io_-world_)<<','<<Ms(io_-start_)<<','
        <<pulses_<<','<<clients<<','<<buffered<<','<<largest<<','<<pending<<','<<uint32_t(written-state.written)<<','
        <<state.hits<<','<<state.damage<<'\n';
    state.previous=start_;state.written=written;state.hits=0;state.damage=0;
    // Bounded buffering preserves samples on orderly shutdown, without a
    // filesystem flush in every measured frame.
}
void RecordDamage(int64_t before,int64_t after){
    auto& state=Metrics();if(state.file.is_open()&&before>after){++state.hits;state.damage+=uint64_t(before-after);}
}
}
