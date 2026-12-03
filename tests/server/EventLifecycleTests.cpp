#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/ecs/services/TimerService.hpp"
#include "../../SRC/Server/GameServer/ecs/components/status_components.hpp"
#include <future>
#include <cstdlib>
#include <barrier>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <vector>
namespace {
namespace timers=ecs::timers;
// This fixture TU is linked before the core library. Its global registry is
// constructed first and therefore destroys its owner components after the
// timer service has retired its dynamic runtime. No stack capture survives main.
bool lateTimerArmed{},lateDataDestroyed{},lateDefaultsVerified{};
timers::Handle lateHandle;
struct LateGlobalRegistry {
    entt::registry registry;
    ~LateGlobalRegistry() {
        // Prove the intended host teardown order was actually exercised; the
        // registry's ordinary member destructor then runs AffectTickState::~.
        if(lateTimerArmed&&(!lateDataDestroyed||!lateDefaultsVerified||timers::Count()!=0))std::abort();
    }
} lateRegistry;
struct RejectedLateData:timers::Data {};
int32_t LateTick(timers::Context,int32_t){return 0;}
struct LateData:timers::Data {
    ~LateData()override{
        lateDataDestroyed=true;
        if(!lateTimerArmed)return;
        auto copy=lateHandle;
        timers::Context context{lateHandle,nullptr};
        const bool quiet=!timers::Valid(lateHandle)&&!timers::Reschedule(lateHandle,1)&&
            timers::Remaining(lateHandle)==0&&timers::Elapsed(lateHandle)==0&&
            timers::Update(1)==0&&timers::Count()==0&&timers::Pulse()==0;
        const bool cancelled=!timers::Cancel(copy)&&!copy&&!timers::Cancel(&context)&&!context.handle;
        timers::Clear();
        const auto rejected=timers::Schedule(LateTick,timers::MakeData<RejectedLateData>(),1);
        lateDefaultsVerified=quiet&&cancelled&&!rejected;
        if(!lateDefaultsVerified)std::abort();
    }
};
HEART timerHeart{};int checks{};
void Check(bool v,const char* why){++checks;if(!v)throw std::runtime_error(why);}
struct Work:timers::Data {std::function<int32_t(timers::Context,int32_t)> run;std::function<void()> destroyed;~Work()override{if(destroyed)destroyed();}};
int32_t Tick(timers::Context c,int32_t elapsed){return static_cast<Work*>(c.Info())->run(c,elapsed);}
timers::Handle Schedule(std::function<int32_t(timers::Context,int32_t)> f,int64_t delay=1,std::function<void()> destroyed={}){
    auto data=timers::MakeData<Work>();data->run=std::move(f);data->destroyed=std::move(destroyed);return timers::Schedule(Tick,std::move(data),delay);
}
int Run(int pulse){timerHeart.pulse=pulse;return timers::Update(pulse);}
void Reset(){timers::Clear();timerHeart.pulse=0;}
void LeaseAndCancellation(){
    Check(std::async(std::launch::async,[]{try{(void)timers::Count();}catch(const std::logic_error&){return true;}return false;}).get(),"worker stole owner");
    Reset();int freed{};timers::Handle owner;
    owner=Schedule([&](timers::Context c,int elapsed){
        Check(elapsed==1&&timers::Valid(c.handle),"dispatch elapsed/identity");timers::Cancel(owner);
        Check(!owner&&!timers::Valid(c.handle)&&freed==0&&c.Info(),"cancel freed executing payload");return 100;
    },1,[&]{++freed;});
    auto retained=owner;Check(Run(1)==1&&timers::Count()==0&&freed==1,"self cancellation repeat/lease");
    Check(!timers::Cancel(retained)&&!retained,"finished cancellation unsafe");
    owner=Schedule([](auto,int){return 0;},100,[&]{++freed;});retained=owner;
    Check(timers::Cancel(owner)&&freed==2&&!timers::Valid(retained)&&Run(200)==0,"queued cancellation");
}
void ComponentOwnership(){
    Reset();entt::registry registry;auto actor=registry.create();
    auto timer=Schedule([&](timers::Context c,int){registry.destroy(actor);Check(!timers::Valid(c.handle),"component destructor did not cancel");return 5;});
    registry.emplace<ecs::AffectTickState>(actor).timer=timer;
    Check(Run(1)==1&&!registry.valid(actor)&&timers::Count()==0,"RAII dispatch teardown");
    actor=registry.create();auto other=registry.create();
    registry.emplace<ecs::AffectTickState>(actor).timer=Schedule([](auto,int){return 0;},5);
    const auto survivor=Schedule([](auto,int){return 0;},5);registry.emplace<ecs::AffectTickState>(other).timer=survivor;
    registry.remove<ecs::AffectTickState>(actor);Check(timers::Valid(survivor),"component move cancelled survivor");
    registry.clear<ecs::AffectTickState>();Check(!timers::Valid(survivor)&&timers::Count()==0,"component clear leaked work");
}
void Deadlines(){
    Reset();int calls{};
    auto timer=Schedule([&](auto,int elapsed){Check(elapsed==(calls?3:2),"repeat elapsed");return ++calls<2?3:0;},2);
    Check(Run(1)==0&&Run(2)==1&&timers::Remaining(timer)==3,"repeat deadline");
    Check(Run(5)==1&&calls==2&&!timers::Valid(timer),"repeat completion");
    Reset();calls=0;timer=Schedule([&](auto,int elapsed){++calls;Check(elapsed==5,"reset elapsed");return 0;});
    Check(timers::Reschedule(timer,5)&&Run(1)==0&&timers::Remaining(timer)==4,"reset stale entry");
    Check(Run(5)==1&&calls==1&&!timers::Valid(timer),"reset duplicate dispatch");
    Reset();std::vector<int> order;
    for(int i=0;i<20;++i)Schedule([&,i](auto,int){order.push_back(i);return 0;},2);
    Check(Run(2)==20,"tie dispatch count");for(int i=0;i<20;++i)Check(order[i]==i,"unstable equal deadlines");
    Reset();calls=0;timer=Schedule([&](auto,int){++calls;return 3;});
    Check(Run(100)==1&&calls==1&&timers::Remaining(timer)==3,"late tick caused catch-up burst");
    Check(Run(99)==0&&timers::Pulse()==100,"backward clock");
}
void ReentryAndExceptions(){
    Reset();timers::Handle successor;int freed{},calls{};
    const auto old=Schedule([&](timers::Context c,int){
        timers::Clear();Check(!timers::Valid(c.handle)&&freed==0,"Clear freed in-flight data");
        successor=Schedule([&](auto,int){++calls;return 0;});return 10;
    },1,[&]{++freed;});
    Check(Run(1)==1&&freed==1&&!timers::Valid(old)&&timers::Valid(successor),"Clear lost successor");
    Check(Run(2)==1&&calls==1,"new world dispatch");
    Reset();auto timer=Schedule([](auto,int)->int32_t{throw std::runtime_error("expected");});
    bool caught{};try{Run(1);}catch(const std::runtime_error&){caught=true;}
    Check(caught&&!timers::Valid(timer)&&timers::Count()==0,"throw orphaned timer");
    Reset();calls=0;timer=Schedule([&](timers::Context c,int){if(!calls++){Check(timers::Reschedule(c.handle,7),"explicit reset rejected");return 3;}return 0;});
    Check(Run(1)==1&&timers::Remaining(timer)==7,"callback return overwrote explicit deadline metadata");
    Check(Run(7)==0&&Run(8)==1&&calls==2,"explicit reset precedence");
}
void QueuedDestructorReentry(){
    Reset();int destroyed{},calls{},obsoleteCalls{};bool retiredBeforeDestruction{};
    timers::Handle retained,successor;
    auto owner=Schedule([](auto,int){return 0;},100,[&]{
        ++destroyed;
        retiredBeforeDestruction=!timers::Valid(retained);
        // Unlike an executing callback, queued cancellation has no callback
        // stack lease unless the kernel retains the complete Handler first.
        timers::Clear();
        successor=Schedule([&](auto,int){++calls;return 0;},3);
    });
    retained=owner;
    const auto sibling=Schedule([&](auto,int){++obsoleteCalls;return 0;},100);
    Check(timers::Cancel(owner),"queued destructor reentry did not cancel its owner");
    Check(!owner&&destroyed==1&&retiredBeforeDestruction&&!timers::Valid(retained)&&!timers::Valid(sibling),
        "queued destructor observed a partially retired node or retained the cleared world");
    Check(timers::Valid(successor)&&timers::Count()==1&&timers::Remaining(successor)==3,
        "queued destructor Clear lost its replacement-world successor");
    Check(Run(2)==0&&Run(3)==1&&calls==1&&obsoleteCalls==0&&timers::Count()==0,
        "queued destructor successor dispatched incorrectly");
}
void OwnerGuardDuringWorldReplacement(){
    Reset();const auto stale=Schedule([](auto,int){return 0;},100);
    constexpr int rounds=512;
    std::barrier<> boundary(2);
    auto worker=std::async(std::launch::async,[&]{
        int rejected{},accepted{};
        for(int i=0;i<rounds;++i){
            // Launch read attempts alongside each owner Clear, rather than
            // testing rejection only while the owner leaves tasks unchanged.
            boundary.arrive_and_wait();
            try{(void)timers::Count();++accepted;}catch(const std::logic_error&){++rejected;}
            try{(void)timers::Pulse();++accepted;}catch(const std::logic_error&){++rejected;}
            try{(void)timers::Valid(stale);++accepted;}catch(const std::logic_error&){++rejected;}
            boundary.arrive_and_wait();
        }
        return std::pair{rejected,accepted};
    });
    for(int i=0;i<rounds;++i){
        boundary.arrive_and_wait();
        timers::Clear();
        boundary.arrive_and_wait();
    }
    const auto [rejected,accepted]=worker.get();
    Check(rejected==rounds*3&&accepted==0&&timers::Count()==0&&!timers::Valid(stale),
        "worker touched a mutable timer runtime during Clear");
}
void ArmLateGlobalOwner(){
    const auto actor=lateRegistry.registry.create();
    auto& owner=lateRegistry.registry.emplace<ecs::AffectTickState>(actor);
    lateHandle=timers::Schedule(LateTick,timers::MakeData<LateData>(),1000);
    owner.timer=lateHandle;
    Check(timers::Valid(lateHandle)&&timers::Count()==1,"late global owner timer was not armed");
    lateTimerArmed=true;
}
void Generations(){
    Reset();const auto stale=Schedule([](auto,int){return 0;});auto cancelled=stale;timers::Cancel(cancelled);bool wrapped{};
    for(int i=0;i<10000;++i){
        auto current=Schedule([](auto,int){return 0;});Check(!timers::Valid(stale),"finite version revived stale handle");
        if(current.task==stale.task){wrapped=true;auto attempted=stale;
            Check(!timers::Cancel(attempted)&&timers::Valid(current),"stale cancel consumed fresh work");
            Check(!timers::Reschedule(stale,50)&&timers::Remaining(current)==1,"stale reset modified fresh work");timers::Cancel(current);break;
        }timers::Cancel(current);
    }
    Check(wrapped&&timers::Count()==0,"fixture did not wrap task version");
    const auto old=Schedule([](auto,int){return 0;});timers::Clear();auto fresh=Schedule([](auto,int){return 0;});cancelled=old;
    Check(!timers::Cancel(cancelled)&&timers::Valid(fresh),"old runtime modified replacement");
    int freed{};auto data=timers::MakeData<Work>();data->destroyed=[&]{++freed;};
    Check(!timers::Schedule(nullptr,std::move(data),1)&&freed==1,"rejected data leaked");timers::Clear();
}
}
LPHEART thecore_heart=&timerHeart;
int main(){try{LeaseAndCancellation();ComponentOwnership();Deadlines();ReentryAndExceptions();QueuedDestructorReentry();OwnerGuardDuringWorldReplacement();Generations();timers::Clear();ArmLateGlobalOwner();std::cout<<"ECS timer lifecycle checks passed: "<<checks<<'\n';return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';timers::Clear();return 1;}}
