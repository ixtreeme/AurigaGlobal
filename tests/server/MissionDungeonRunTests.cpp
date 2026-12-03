#include "../../SRC/Server/GameServer/mission_pass/DungeonRunState.hpp"
#include <future>
#include <iostream>
#include <stdexcept>
namespace {
int checks{};
void Check(bool good,const char* why) { ++checks; if(!good)throw std::runtime_error(why); }
struct ConstructionObserver {
    ecs::map::Runtime& maps;bool destroy{},entered{};entt::entity replacement{entt::null};
    void Created(entt::registry& actors,entt::entity owner) {
        if(entered)return;entered=true;
        if(destroy){actors.destroy(owner);replacement=AurigaMissionPass::DungeonRuns::Ensure(actors,maps,410000);}
        else actors.remove<AurigaMissionPass::DungeonRuns::State>(owner);
    }
};
}
int main() {
    try {
        using namespace AurigaMissionPass::DungeonRuns;
        entt::registry actors;ecs::map::Runtime maps;
        Check(Ensure(actors,maps,41)==entt::null,"public map got dungeon participation state");
        Check(Ensure(actors,maps,410000)==entt::null,"unknown map got participation state");
        auto map=maps.Publish(410000,41,{0,0,6400,6400,50},{});
        auto owner=Ensure(actors,maps,410000);
        Check(owner!=entt::null&&Ensure(actors,maps,410000)==owner,"duplicate owner published");
        actors.get<State>(owner).participants.insert(77);
        auto first=Complete(actors,maps,410000);
        Check(first&&first->participants.contains(77),"completion lost participants");
        Check(!Complete(actors,maps,410000),"completion credited twice");
        Check(maps.BeginDrain(map),"drain failed");
        Check(Find(actors,maps,410000)==entt::null&&!Complete(actors,maps,410000),"closing map credited");
        Reset(actors,maps,410000);
        Check(!actors.valid(owner),"draining reset leaked owner");
        Check(maps.Retire(map),"retire failed");
        map=maps.Publish(410000,41,{0,0,6400,6400,50},{});
        owner=Ensure(actors,maps,410000);
        Check(actors.get<State>(owner).participants.empty(),"same-index successor inherited participation");
        Reset(actors,maps,first->map);
        Check(actors.valid(owner),"old generation reset removed replacement participation");
        auto isolated=actors.create();
        actors.emplace<State>(isolated,ecs::map::MapHandle{});
        Prune(actors,maps);
        Check(!actors.valid(isolated)&&actors.valid(owner),"stale pruning removed current run");
        first->participants.insert(99);
        Check(actors.get<State>(owner).participants.empty(),"completion snapshot mutated new owner");
        {
            ecs::map::queries::ReadScope scope;bool rejected=false;
            try { Ensure(actors,maps,410000); }catch(const std::logic_error&){rejected=true;}
            Check(rejected,"read traversal mutated run state");
        }
        Check(std::async(std::launch::async,[&]{try{Find(actors,maps,410000);}catch(const std::logic_error&){return true;}return false;}).get(),"worker accessed live participation");
        for(bool destroy:{false,true}) {
            entt::registry candidates;ConstructionObserver action{maps,destroy};
            entt::scoped_connection observer{candidates.on_construct<State>().connect<&ConstructionObserver::Created>(action)};
            Check(Ensure(candidates,maps,410000)==entt::null,"removed construction candidate was published");
            if(destroy)Check(action.replacement!=entt::null&&Find(candidates,maps,410000)==action.replacement,
                "construction cleanup destroyed a callback-created successor");
            else Check(candidates.storage<entt::entity>().free_list()==0,"removed construction component leaked its empty owner");
        }
        std::cout<<"MISSION_DUNGEON_RUNS_PASSED checks="<<checks<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<"MISSION_DUNGEON_RUNS_FAILED "<<e.what()<<'\n';return 1;}
}
