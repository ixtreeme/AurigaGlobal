#include "../../SRC/Server/GameServer/ecs/ai/AISearchBatch.hpp"
#include <future>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
using namespace ecs::ai_search;
namespace {
int checks=0;
void Check(bool v,const char* s){++checks;if(!v)throw std::runtime_error(s);}
entt::entity Id(uint32_t n){return static_cast<entt::entity>(n);}
Snapshot Fixture()
{
    Snapshot s;s.actors={{Id(1),0,0,10,0,Character,1},{Id(2),50,0,10,0,Character,2},{Id(3),100,0,10,0,Character,3}};
    s.neighborhoods.push_back({{0,1,2},false});Query q;q.self=Id(1);q.maxDistance=100;q.neighborhood=0;q.level=10;s.queries.push_back(q);return s;
}
void Rules()
{
    auto s=Fixture();auto& q=s.queries[0];Check(Select(s,q)==Id(2),"nearest");
    q.maxDistance=47;Check(Select(s,q)==entt::null,"radius floor boundary");q.maxDistance=48;Check(Select(s,q)==Id(2),"inclusive radius boundary");q.maxDistance=100;
    s.actors[2].x=50;s.neighborhoods[0].members={2,1,0};Check(Select(s,q)==Id(3),"tie preserves native traversal order");s=Fixture();
    for(auto flag:{Dead,Hidden}){s.actors[1].flags|=flag;Check(Select(s,s.queries[0])==Id(3),"hidden/dead target");s.actors[1].flags&=~flag;}
    s.actors[1].flags|=Terror;Check(Select(s,s.queries[0])==Id(3),"terror level comparison");s.actors[1].level=11;Check(Select(s,s.queries[0])==Id(2),"higher terror level");
    s.actors[1].level=10;s.actors[1].flags|=TerrorImmune;Check(Select(s,s.queries[0])==Id(2),"terror immunity");
    s=Fixture();s.queries[0].excludedEmpires=1u<<2;Check(Select(s,s.queries[0])==Id(3),"empire exclusion");
    s=Fixture();s.actors[1].flags|=Npc|Monster;Check(Select(s,s.queries[0])==Id(3),"monster gate");s.queries[0].attackMonsters=true;Check(Select(s,s.queries[0])==Id(2),"attack-mob gate");
    s=Fixture();s.actors[2].flags|=Construction|Dead|Hidden|Npc;s.actors[2].x=10000;s.queries[0].preferConstruction=true;
    Check(Select(s,s.queries[0])==Id(3),"construction retains native pre-filter priority");s.queries[0].preferConstruction=false;Check(Select(s,s.queries[0])==Id(2),"half-health boundary");
    s.actors[1].flags|=Hidden;Check(Select(s,s.queries[0])==Id(3),"construction fallback when no ordinary victim");
    s=Fixture();s.queries[0].x=INT32_MIN;s.actors[1].x=INT32_MAX;Check(Select(s,s.queries[0])==entt::null,"wide coordinates do not overflow");
    s=Fixture();s.queries[0].serialOnly=true;Check(Select(s,s.queries[0])==entt::null,"side-effectful query is not evaluated on worker");
    s.queries[0].serialOnly=false;s.queries[0].maxDistance=-1;Check(Select(s,s.queries[0])==entt::null,"negative radius");
}
void Pool()
{
    std::mt19937 random(819);auto s=Fixture();s.actors.clear();s.neighborhoods[0].members.clear();
    for(uint32_t i=0;i<513;i++){s.actors.push_back({Id(i+1),int32_t(random()),int32_t(random()),int32_t(random()%160),0,uint16_t(Character|(i%7==0?Hidden:0)),uint8_t(i%4)});s.neighborhoods[0].members.push_back(i);}
    s.queries.clear();for(int i=0;i<137;i++){Query q;q.self=Id(i+1);q.x=s.actors[i].x;q.y=s.actors[i].y;q.neighborhood=0;q.maxDistance=INT32_MAX;s.queries.push_back(q);}
    std::vector<entt::entity> expected(s.queries.size()),actual(expected.size());SelectSerial(s,expected);
    for(unsigned count:{0,1,2,4,8}) {
        WorkerPool pool(count);
        for(int round=0;round<60;round++){pool.Run(s,actual);Check(actual==expected,"persistent pool lost/reordered a query");}
        auto wrong=std::async(std::launch::async,[&]{try{pool.Run(s,actual);return false;}catch(const std::logic_error&){return true;}});Check(wrong.get(),"foreign dispatcher accepted");
        Snapshot empty;pool.Run(empty,{});pool.Run(s,actual);Check(actual==expected,"empty dispatch leaked into next batch");
    }
    for(int repeat=0;repeat<12;repeat++){WorkerPool pool(4);std::vector<entt::entity> out(s.queries.size());pool.Run(s,out);Check(out==expected,"pool shutdown lost pending work");}
    try{WorkerPool bad(33);Check(false,"worker limit");}catch(const std::invalid_argument&){}
}
}
int main(){try{Rules();Pool();std::cout<<"AI_SEARCH_BATCH_TESTS_PASSED checks="<<checks<<"\n";return 0;}catch(const std::exception& e){std::cerr<<"AI_SEARCH_BATCH_TESTS_FAILED "<<e.what()<<"\n";return 1;}}
