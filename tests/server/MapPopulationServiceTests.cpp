#include "../../SRC/Server/GameServer/ecs/services/MapPopulationService.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorMembership.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorCoordinates.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/status_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <common/service.h>
#include <common/length.h>
#include <algorithm>
#include <future>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <vector>

// The actual population service, runtime, membership and query cursor are used.
// The disposal callback is the only controlled operation; no CHAR_MANAGER,
// native map, global actor registry or duplicate population table is required.
namespace {
namespace population=ecs::map_population;
namespace map=ecs::map;
int checks{};
void Check(bool good,const char* why,std::source_location at=std::source_location::current()) {
    ++checks;if(!good)throw std::runtime_error(std::string(why)+" at "+std::to_string(at.line()));
}
struct World {
    map::Runtime maps;
    entt::registry actors;
    map::Membership membership;
    map::MapHandle home,away;
    World():membership(maps,actors) { home=Publish(1);away=Publish(2); }
    ~World(){actors.clear();}
    map::MapHandle Publish(int index) {
        const int base=index==1?0:12800;
        const map::SectorBinding sectors[]{{map::SectorPackageAt(base,0)},{map::SectorPackageAt(base+6400,0)}};
        auto handle=maps.Publish(index,index,{base,0,12800,6400,50},sectors);
        Check(bool(handle),"fixture map publication failed");return handle;
    }
    entt::entity Add(map::MapHandle where,uint8_t type=CHAR_TYPE_MONSTER,bool character=true,bool secondSector=false) {
        const auto snapshot=maps.Capture(where);
        const auto actor=actors.create();
        const int x=snapshot.geometry.baseX+(secondSector?6500:100);
        actors.emplace<ecs::Position>(actor,x,100,0);
        actors.emplace<ecs::MapIndex>(actor,snapshot.identity.index);
        actors.emplace<ecs::CharacterType>(actor,type);
        actors.emplace<ecs::SpatialKindTag>(actor,ecs::SpatialKind::Character);
        if(character)actors.emplace<ecs::TagCharacter>(actor);
        Check(membership.Insert(membership.At(snapshot.identity.index,x,100),actor),"fixture actor insertion failed");
        return actor;
    }
    void Move(entt::entity actor,map::MapHandle target) {
        const auto snapshot=maps.Capture(target);
        actors.get<ecs::Position>(actor).x=snapshot.geometry.baseX+100;
        actors.get<ecs::MapIndex>(actor).value=snapshot.identity.index;
        Check(membership.Insert(membership.At(snapshot.identity.index,snapshot.geometry.baseX+100,100),actor),"fixture actor transfer failed");
    }
    void Retire(map::MapHandle handle) {
        const auto sectors=maps.Capture(handle).sectors;
        Check(maps.BeginDrain(handle),"fixture map drain failed");
        for(auto sector:sectors)maps.Access(sector).lifecycle->closed=true;
        for(auto sector:sectors)membership.Drain(sector);
        Check(maps.Retire(handle),"fixture map retirement failed");
    }
    size_t Count(map::MapHandle handle)const{return population::CountMonsters(maps,actors,handle);}
};
void CountsAndPolicies() {
    World w;
    const auto monster=w.Add(w.home),second=w.Add(w.home,CHAR_TYPE_MONSTER,true,true);
    const auto pet=w.Add(w.home),newPet=w.Add(w.home);
    ecs::StatusFlags petFlags{};petFlags.isPet=true;w.actors.emplace<ecs::StatusFlags>(pet,petFlags);
    ecs::StatusFlags newPetFlags{};newPetFlags.isNewPet=true;w.actors.emplace<ecs::StatusFlags>(newPet,newPetFlags);
    const auto missingType=w.Add(w.home);w.actors.remove<ecs::CharacterType>(missingType);
    const auto npc=w.Add(w.home,CHAR_TYPE_NPC),player=w.Add(w.home,CHAR_TYPE_PC);
    const auto stone=w.Add(w.home,CHAR_TYPE_STONE);w.actors.emplace<ecs::TagStone>(stone);
    const auto tagOnlyStone=w.Add(w.home,CHAR_TYPE_NPC);w.actors.emplace<ecs::TagStone>(tagOnlyStone);
    const auto typeOnlyStone=w.Add(w.home,CHAR_TYPE_STONE);
    const auto nonCharacter=w.Add(w.home,CHAR_TYPE_MONSTER,false);
    const auto nonCharacterStone=w.Add(w.home,CHAR_TYPE_STONE,false);w.actors.emplace<ecs::TagStone>(nonCharacterStone);
    const auto foreign=w.Add(w.away);
    Check(w.Count(w.home)==5&&w.Count(w.away)==1,"monster count changed type fallback, pet inclusion or map isolation");
    std::vector<entt::entity> disposed;
    const population::Dispose remove=[&](entt::entity actor){disposed.push_back(actor);w.actors.destroy(actor);};
    population::PurgeMonsters(w.maps,w.actors,w.home,remove);
    Check(!w.actors.valid(monster)&&!w.actors.valid(second)&&!w.actors.valid(missingType),"ordinary/missing-type monsters survived purge");
    Check(w.actors.valid(pet),"monster purge disposed a pet");
#ifdef __NEWPET_SYSTEM__
    Check(w.actors.valid(newPet)&&w.Count(w.home)==2,"new-pet exclusion changed in enabled build");
#else
    Check(!w.actors.valid(newPet)&&w.Count(w.home)==1,"new-pet exclusion changed in disabled build");
#endif
    Check(w.actors.valid(npc)&&w.actors.valid(player)&&w.actors.valid(stone)&&w.actors.valid(nonCharacter)&&w.actors.valid(foreign),"monster purge escaped its predicate/map");
    population::PurgeStones(w.maps,w.actors,w.home,remove);
    Check(!w.actors.valid(stone)&&!w.actors.valid(tagOnlyStone),"stone purge stopped using TagStone policy");
    Check(w.actors.valid(typeOnlyStone)&&w.actors.valid(nonCharacterStone)&&w.actors.valid(pet)&&w.actors.valid(foreign),"stone purge used CharacterType or escaped character/map boundary");
    Check(std::count(disposed.begin(),disposed.end(),monster)==1,"monster was disposed more than once");
}
void MissingStaleAndForeignMaps() {
    World w,foreign;
    const auto original=w.Add(w.home);
    int calls{};const population::Dispose remove=[&](entt::entity){++calls;};
    for(auto invalid:{map::MapHandle{},foreign.home}) {
        Check(w.Count(invalid)==0,"missing/cross-world map counted local actors");
        population::PurgeMonsters(w.maps,w.actors,invalid,remove);population::PurgeStones(w.maps,w.actors,invalid,remove);
    }
    Check(calls==0&&w.actors.valid(original),"invalid generation invoked disposal");
    const auto old=w.home;w.Retire(old);w.home=w.Publish(1);const auto successor=w.Add(w.home);
    Check(w.home!=old&&w.Count(old)==0&&w.Count(w.home)==1,"same-index map replacement revived old population handle");
    population::PurgeMonsters(w.maps,w.actors,old,remove);
    Check(calls==0&&w.actors.valid(successor),"stale purge entered replacement map");
    population::PurgeMonsters(w.maps,w.actors,w.home,{});
    Check(w.Count(w.home)==1,"empty disposal callback changed population");
}
void ActorRetirementAndReuse() {
    World w;std::vector<entt::entity> originals;
    for(int i=0;i<3;++i)originals.push_back(w.Add(w.home));
    entt::entity retired{entt::null},successor{entt::null};int calls{};
    population::PurgeMonsters(w.maps,w.actors,w.home,[&](entt::entity actor){
        ++calls;
        if(calls==1){
            retired=*std::find_if(originals.begin(),originals.end(),[&](auto value){return value!=actor;});
            w.actors.destroy(retired);successor=w.Add(w.home);
            Check(successor!=retired,"actor generation did not change on reuse");
        }
        w.actors.destroy(actor);
    });
    Check(calls==2&&w.actors.valid(successor)&&w.Count(w.home)==1,"purge touched a newly created actor or a retired snapshot member");
}
void TransferDuringPurge() {
    World w;std::vector<entt::entity> originals;
    for(int i=0;i<3;++i)originals.push_back(w.Add(w.home));
    const auto outsider=w.Add(w.away);entt::entity moved{entt::null};int calls{};
    population::PurgeMonsters(w.maps,w.actors,w.home,[&](entt::entity actor){
        if(++calls==1){moved=*std::find_if(originals.begin(),originals.end(),[&](auto value){return value!=actor;});w.Move(moved,w.away);}
        w.actors.destroy(actor);
    });
    Check(calls==2&&w.actors.valid(moved)&&w.actors.valid(outsider)&&w.Count(w.home)==0&&w.Count(w.away)==2,
        "purge disposed a transferred member or entered another map");
}
void MapRetirementDuringPurge(bool stones) {
    World w;for(int i=0;i<3;++i){const auto actor=w.Add(w.home,stones?CHAR_TYPE_STONE:CHAR_TYPE_MONSTER);if(stones)w.actors.emplace<ecs::TagStone>(actor);}
    const auto old=w.home;entt::entity replacement{entt::null};int calls{};
    const population::Dispose remove=[&](entt::entity actor){
        ++calls;w.actors.destroy(actor);w.Retire(old);w.home=w.Publish(1);replacement=w.Add(w.home,stones?CHAR_TYPE_STONE:CHAR_TYPE_MONSTER);
        if(stones)w.actors.emplace<ecs::TagStone>(replacement);
    };
    if(stones)population::PurgeStones(w.maps,w.actors,old,remove);else population::PurgeMonsters(w.maps,w.actors,old,remove);
    Check(calls==1&&w.actors.valid(replacement)&&w.home!=old,"retired-map purge entered a same-index successor");
}
void PredicateReentryAndExceptions() {
    World w;std::vector<entt::entity> originals;for(int i=0;i<3;++i)originals.push_back(w.Add(w.home));
    entt::entity protectedActor{entt::null};int calls{};
    population::PurgeMonsters(w.maps,w.actors,w.home,[&](entt::entity actor){
        if(++calls==1){protectedActor=*std::find_if(originals.begin(),originals.end(),[&](auto value){return value!=actor;});ecs::StatusFlags flags{};flags.isPet=true;w.actors.emplace<ecs::StatusFlags>(protectedActor,flags);}
        w.actors.destroy(actor);
    });
    Check(calls==2&&w.actors.valid(protectedActor)&&w.Count(w.home)==1,"purge did not re-read a callback's updated pet policy");
    w.actors.get<ecs::StatusFlags>(protectedActor).isPet=false;
    bool caught{};try{population::PurgeMonsters(w.maps,w.actors,w.home,[&](entt::entity actor){w.actors.destroy(actor);throw std::runtime_error("expected disposal exception");});}
    catch(const std::runtime_error&){caught=true;}
    Check(caught&&w.Count(w.home)==0,"disposal exception was hidden or corrupted membership");
}
void OwnerAndReadScope() {
    World w;const auto actor=w.Add(w.home);int calls{};
    const population::Dispose remove=[&](entt::entity){++calls;};
    {
        map::queries::ReadScope reading;
        Check(w.Count(w.home)==1,"count mutated read-only map traversal");
        for(bool stones:{false,true}){bool refused{};try{if(stones)population::PurgeStones(w.maps,w.actors,w.home,remove);else population::PurgeMonsters(w.maps,w.actors,w.home,remove);}catch(const std::logic_error&){refused=true;}Check(refused,"purge entered a read-only query scope");}
    }
    const auto refused=std::async(std::launch::async,[&]{
        int failures{};try{w.Count(w.home);}catch(const std::logic_error&){++failures;}
        try{population::PurgeMonsters(w.maps,w.actors,w.home,remove);}catch(const std::logic_error&){++failures;}
        try{population::PurgeStones(w.maps,w.actors,{},{});}catch(const std::logic_error&){++failures;}
        return failures;
    }).get();
    Check(refused==3&&calls==0&&w.actors.valid(actor),"worker read/mutation reached actor storage or disposal");
}
}
int main(){
    try{
        CountsAndPolicies();MissingStaleAndForeignMaps();ActorRetirementAndReuse();TransferDuringPurge();
        MapRetirementDuringPurge(false);MapRetirementDuringPurge(true);PredicateReentryAndExceptions();OwnerAndReadScope();
        std::cout<<"Map population checks passed: "<<checks<<'\n';return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
