#include "../../SRC/Server/GameServer/ecs/ai/AIDueQueue.hpp"
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>

using ecs::ai_runtime::DueQueue;
namespace {
int checks=0;
void Check(bool value,const char* why) { ++checks;if(!value)throw std::runtime_error(why); }
entt::entity Id(uint32_t n) { return static_cast<entt::entity>(n); }
void Deadlines() {
    DueQueue q;std::vector<entt::entity> due;q.SetNow(100);
    q.Schedule(Id(1),200);q.Schedule(Id(2),150);q.Schedule(Id(3),150);
    q.Collect(149,due);Check(due.empty(),"ran early");
    q.Collect(150,due);Check(due==std::vector{Id(2),Id(3)},"deadline/tie order");
    q.Schedule(Id(1),151);q.Collect(151,due);Check(due==std::vector{Id(1)},"earlier wake lost");
    q.Schedule(Id(1),400);q.Schedule(Id(1),500);Check(q.Size()==1,"duplicate tickets");
    q.Collect(400,due);Check(due.empty(),"postponed actor ran early");
    q.Erase(Id(1));q.Collect(500,due);Check(due.empty(),"inactive actor woke");
    q.Schedule(Id(1),1);q.Collect(500,due);Check(due.size()==1,"immediate wake sentinel");
    q.Schedule(Id(1),0);Check(q.Size()==1,"callback reschedule lost");
    q.Collect(501,due);Check(due.size()==1,"next-frame callback reschedule");
    q.SetNow(uint64_t(UINT32_MAX)-3);q.Schedule(Id(2),4);
    q.Collect(uint64_t(UINT32_MAX)+3,due);Check(due.empty(),"wrapped deadline ran early");
    q.Collect(uint64_t(UINT32_MAX)+5,due);Check(due==std::vector{Id(2)},"wrapped deadline lost");
    q.ScheduleAt(Id(7),q.Now());q.Erase(Id(7));q.ScheduleAt(Id(7+(1u<<20)),q.Now());
    q.Collect(q.Now(),due);Check(due==std::vector{Id(7+(1u<<20))},"entity generation mixed");
}
void Differential() {
    DueQueue q;std::map<uint32_t,uint64_t> reference;std::mt19937 random(731);
    std::vector<entt::entity> actual;
    for(uint64_t now=0;now<2000;++now) {
        q.SetNow(now);
        for(int op=0;op<16;++op) {
            uint32_t id=1+random()%1024;
            if(random()%5==0) { q.Erase(Id(id));reference.erase(id); }
            else { auto deadline=now+random()%500; q.ScheduleAt(Id(id),deadline);reference[id]=deadline; }
        }
        std::vector<std::pair<uint64_t,uint32_t>> expected;
        for(auto [id,deadline]:reference)if(deadline<=now)expected.push_back({deadline,id});
        std::sort(expected.begin(),expected.end());q.Collect(now,actual);
        Check(actual.size()==expected.size(),"randomized due count");
        for(size_t i=0;i<actual.size();++i) { Check(actual[i]==Id(expected[i].second),"randomized deadline order");reference.erase(expected[i].second); }
        Check(q.Size()==reference.size(),"heap/index divergence");
    }
}
}
int main() { try { Deadlines();Differential();std::cout<<"AI_DUE_QUEUE_TESTS_PASSED checks="<<checks<<'\n';return 0; }
catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;} }
