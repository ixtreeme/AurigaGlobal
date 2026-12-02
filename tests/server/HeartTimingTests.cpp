#include "../../SRC/Server/Core/HeartTiming.hpp"
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
namespace timing=auriga::heart_timing;
using Clock=timing::Clock;
using Microseconds=std::chrono::microseconds;
int checks{};
void Check(bool good,const char* why){++checks;if(!good)throw std::runtime_error(why);}
Clock::time_point At(int64_t microseconds){return Clock::time_point{std::chrono::duration_cast<Clock::duration>(Microseconds{microseconds})};}
int64_t Micros(Clock::time_point value){return std::chrono::duration_cast<Microseconds>(value.time_since_epoch()).count();}
void EarlyAndExactBoundaries(){
    const auto period=Microseconds{40000};const auto origin=At(1000000);
    for(int64_t elapsed:{int64_t(-1),int64_t(0),int64_t(1),int64_t(39999)}){
        const auto plan=timing::Advance(origin,origin+Microseconds{elapsed},period,750);
        Check(plan.pulses==0&&plan.dropped==0&&plan.boundary==origin,"early heartbeat emitted a pulse or changed its boundary");
    }
    for(const auto invalid: {Microseconds{0},Microseconds{-1}}){
        const auto plan=timing::Advance(origin,origin+period,invalid,750);
        Check(plan.pulses==0&&plan.dropped==0&&plan.boundary==origin,"invalid period changed heartbeat state");
    }
    const auto disabled=timing::Advance(origin,origin+period,period,0);
    Check(disabled.pulses==0&&disabled.dropped==0&&disabled.boundary==origin,"zero dispatch cap changed heartbeat state");
    const auto exact=timing::Advance(origin,origin+period,period,750);
    Check(exact.pulses==1&&exact.dropped==0&&exact.boundary==origin+period,"exact first deadline did not emit exactly one pulse");
    const auto repeated=timing::Advance(exact.boundary,origin+period,period,750);
    Check(repeated.pulses==0&&repeated.boundary==exact.boundary,"same wall-clock instant dispatched the same heartbeat twice");
    const auto exactTen=timing::Advance(origin,origin+10*period,period,750);
    Check(exactTen.pulses==10&&exactTen.dropped==0&&exactTen.boundary==origin+10*period,"late exact deadline added an extra heartbeat");
    const auto nearEleven=timing::Advance(origin,origin+11*period-Microseconds{1},period,750);
    Check(nearEleven.pulses==10&&nearEleven.boundary==exactTen.boundary,"fractional late elapsed time rounded up to an early pulse");
}
void OversleepAndWorkPreservePhase(){
    const auto period=Microseconds{40000};const auto origin=At(1230000);
    const auto overslept=timing::Advance(origin,origin+Microseconds{47000},period,750);
    Check(overslept.pulses==1&&overslept.boundary==origin+period,"seven-millisecond oversleep shifted the heartbeat phase");
    const auto processed=timing::Advance(overslept.boundary,origin+Microseconds{55000},period,750);
    Check(processed.pulses==0&&processed.boundary==origin+period,"eight milliseconds of processing invented a heartbeat");
    const auto before=timing::Advance(processed.boundary,origin+Microseconds{79999},period,750);
    Check(before.pulses==0&&before.boundary==processed.boundary,"oversleep plus processing advanced the next boundary early");
    const auto next=timing::Advance(before.boundary,origin+Microseconds{80000},period,750);
    Check(next.pulses==1&&next.boundary==origin+2*period,"processing time accumulated into the next heartbeat deadline");
    const auto fractional=timing::Advance(origin,origin+Microseconds{87625},period,750);
    Check(fractional.pulses==2&&fractional.boundary==origin+Microseconds{80000},"fractional phase was discarded after a late wake");
    const auto third=timing::Advance(fractional.boundary,origin+Microseconds{120000},period,750);
    Check(third.pulses==1&&third.boundary==origin+Microseconds{120000},"fractional late wake permanently shifted later deadlines");
    const auto nondivisor=timing::Advance(origin,origin+Microseconds{1000000},Microseconds{33333},750);
    Check(nondivisor.pulses==30&&nondivisor.boundary==origin+Microseconds{999990},"non-divisor period lost its sub-second remainder");
    const auto retained=timing::Advance(nondivisor.boundary,origin+Microseconds{1033322},Microseconds{33333},750);
    Check(retained.pulses==0&&retained.boundary==nondivisor.boundary,"non-divisor fractional phase emitted an early heartbeat");
    const auto due=timing::Advance(retained.boundary,origin+Microseconds{1033323},Microseconds{33333},750);
    Check(due.pulses==1&&due.boundary==origin+Microseconds{1033323},"non-divisor next boundary was not anchored");
}
void CappedLagDropsBacklogOnce(){
    const auto period=Microseconds{40000};const auto origin=At(0);
    const auto lagged=timing::Advance(origin,At(45234567),period,750);
    Check(lagged.pulses==750&&lagged.dropped==380&&lagged.boundary==At(45200000),"lag cap did not dispatch thirty seconds and drop older whole pulses");
    const auto repeated=timing::Advance(lagged.boundary,At(45234567),period,750);
    Check(repeated.pulses==0&&repeated.dropped==0&&repeated.boundary==lagged.boundary,"dropped backlog was dispatched again on the next call");
    const auto early=timing::Advance(repeated.boundary,At(45239999),period,750);
    Check(early.pulses==0&&early.dropped==0,"lag-cap remainder produced an early heartbeat");
    const auto next=timing::Advance(early.boundary,At(45240000),period,750);
    Check(next.pulses==1&&next.dropped==0&&next.boundary==At(45240000),"lag recovery did not return to its original phase");
    const auto exactCap=timing::Advance(origin,At(30000000),period,750);
    Check(exactCap.pulses==750&&exactCap.dropped==0,"exact thirty-second backlog was capped one heartbeat early");
    const auto large=timing::Advance(origin,At(2592000000000LL),Microseconds{1},750);
    Check(large.pulses==750&&large.dropped==2591999999250LL&&large.boundary==At(2592000000000LL),"large backlog overflowed dispatch narrowing or boundary arithmetic");
    const auto wideCap=timing::Advance(origin,At(3000000000LL),Microseconds{1},std::numeric_limits<int>::max());
    Check(wideCap.pulses==std::numeric_limits<int>::max()&&wideCap.dropped==3000000000LL-std::numeric_limits<int>::max(),"wide heartbeat count narrowed before applying dispatch cap");
}
void QuantizedWindowsSleepsHaveNoAccumulatedDrift(){
    constexpr int64_t period=40000,quantum=15625;
    for(int seconds:{10,60,300,900})for(int64_t work:{int64_t(0),int64_t(8000)}){
        const int64_t expected=int64_t(seconds)*25,target=int64_t(seconds)*1000000;
        int64_t wall{},pulses{},lastDispatch{};auto boundary=At(0);
        while(pulses<expected){
            const auto plan=timing::Advance(boundary,At(wall),Microseconds{period},750);
            Check(plan.dropped==0&&plan.pulses>=0,"normal quantized clock dropped pulses");
            Check(plan.pulses==wall/period-pulses,"quantized clock emitted early pulses or lost a due tick");
            if(plan.pulses){
                pulses+=plan.pulses;boundary=plan.boundary;lastDispatch=wall;
                Check(Micros(boundary)==pulses*period&&Micros(boundary)<=wall,"quantized wake changed the fixed boundary or dispatched ahead of wall time");
                Check(wall-Micros(boundary)<quantum,"quantized sleep lateness accumulated across heartbeats");
                if(pulses==expected)break;
                wall+=work;
            }else{
                Check(plan.boundary==boundary,"early quantized wake moved the prior boundary");
                const int64_t wait=Micros(boundary)+period-wall;
                Check(wait>0,"heartbeat requested a nonpositive wait before its next pulse");
                wall+=((wait+quantum-1)/quantum)*quantum;
            }
        }
        Check(pulses==expected&&Micros(boundary)==target,"long-run heartbeat count drifted from configured twenty-five hertz");
        Check(lastDispatch>=target&&lastDispatch-target<quantum,"long-run deadline drifted by more than one Windows sleep quantum");
    }
}
}
int main(){try{
    EarlyAndExactBoundaries();OversleepAndWorkPreservePhase();CappedLagDropsBacklogOnce();QuantizedWindowsSleepsHaveNoAccumulatedDrift();
    std::cout<<"Heart timing: "<<checks<<" checks passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"Heart timing failure: "<<error.what()<<'\n';return 1;}}
