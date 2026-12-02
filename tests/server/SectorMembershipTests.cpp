#include "../../SRC/Server/GameServer/ecs/map/SectorMembership.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorCoordinates.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/visibility_components.hpp"
#include <functional>
#include <future>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace ecs::map;
int checks{};
void Check(bool value, const char* message) { ++checks; if (!value) throw std::runtime_error(message); }
struct World {
    Runtime runtime;
    entt::registry actors;
    std::vector<std::pair<entt::entity, bool>> effects;
    std::set<entt::entity> awake;
    std::function<void(entt::entity)> onWake, onStop;
    Membership service;
    MapHandle map;
    SectorHandle a, b, c;
    static World& Self(void* p) { return *static_cast<World*>(p); }
    static MembershipHooks Hooks(World* w) {
        return {w, nullptr,
            [](void* p, entt::registry&, entt::entity e) {
                auto& w = Self(p); w.effects.emplace_back(e, true); w.awake.insert(e);
                const auto callback = w.onWake; if (callback) callback(e);
            },
            [](void* p, entt::registry&, entt::entity e) {
                auto& w = Self(p); w.effects.emplace_back(e, false); w.awake.erase(e);
                const auto callback = w.onStop; if (callback) callback(e);
            },
            [](void* p, entt::registry& reg, entt::entity e) {
                if (!Self(p).service.OwnerOf(e)) reg.remove<ecs::SpatialEntity, ecs::ViewActiveTag, ecs::VisibilityDirty>(e);
            },
            [](void* p, entt::registry& reg, entt::entity e) { Self(p).awake.erase(e); reg.destroy(e); }};
    }
    World() : service(runtime, actors, Hooks(this)) { Publish(); }
    void Publish() {
        SectorBinding bindings[]{{0}, {1}, {2}};
        map = runtime.Publish(1, 1, {}, bindings);
        a = runtime.Sector(map, 0); b = runtime.Sector(map, 1); c = runtime.Sector(map, 2);
        for (auto handle : {a, b, c}) {
            auto n = runtime.Access(handle).neighborhood;
            n->values = {{a}, {b}, {c}};
            n->activationOrder = {2, 0, 1};
        }
    }
    entt::entity Make(int x, bool pc = false) {
        const auto e = actors.create(); actors.emplace<ecs::Position>(e, x, 100, 0);
        actors.emplace<ecs::MapIndex>(e, 1); actors.emplace<ecs::CharacterType>(e, uint8_t(1));
        actors.emplace<ecs::SpatialKindTag>(e, ecs::SpatialKind::Character);
        if (pc) actors.emplace<ecs::TagPC>(e);
        return e;
    }
    entt::entity Spawn(int x, bool pc = false) {
        const auto e = Make(x, pc); Check(service.Insert(service.At(1, x, 100), e), "fixture insert failed"); return e;
    }
    int Count(SectorHandle h) { return runtime.CaptureSector(h).nearbyPlayers; }
    void Retire() {
        const auto old = map; const auto handles = std::array{a,b,c};
        Check(runtime.BeginDrain(old), "fixture drain phase failed");
        for (auto h : handles) runtime.Access(h).lifecycle->closed = true;
        for (auto h : handles) service.Drain(h);
        Check(runtime.Retire(old), "fixture retirement failed");
    }
};
void MembershipAndActivation() {
    World w;
    const auto na = w.Spawn(100), nb = w.Spawn(6500), nc = w.Spawn(12900);
    Check(w.effects.empty(), "NPC woke without a player");
    const auto pc = w.Make(100, true);
    w.onWake = [&](entt::entity) { Check(w.Count(w.a)==1 && w.Count(w.b)==1 && w.Count(w.c)==1, "activation callback saw partial counters"); };
    Check(w.service.Insert(w.a, pc), "player insertion failed");
    Check(w.effects == std::vector<std::pair<entt::entity,bool>>{{nc,true},{na,true},{nb,true}}, "bootstrap activation order changed");
    Check(!w.service.Insert(w.a, pc) && w.Count(w.a)==1, "duplicate insertion changed counters");
    const auto revision = w.actors.get<ecs::SpatialRevision>(pc).value;
    w.actors.get<ecs::Position>(pc).x = 12900; w.effects.clear();
    Check(w.service.Insert(w.c, pc) && w.effects.empty() && w.Count(w.b)==1 &&
        w.actors.get<ecs::SpatialRevision>(pc).value==revision+1, "overlap transfer woke/stopped NPCs or lost revision");
    Check(!queries::Contains(w.runtime,w.actors,w.a,pc) && queries::Contains(w.runtime,w.actors,w.c,pc), "transfer retained old membership");
    w.service.Remove(w.c, pc);
    Check(!w.service.OwnerOf(pc) && !w.actors.all_of<ecs::SectorPlacement>(pc) && w.Count(w.a)==0 && w.awake.empty(), "detach retained placement/activation");
    Check(w.effects == std::vector<std::pair<entt::entity,bool>>{{nc,false},{na,false},{nb,false}}, "stop order changed");
    Check(w.service.Insert(w.c, pc), "player reinsertion failed");
    w.actors.destroy(pc);
    Check(w.Count(w.a)==0 && w.Count(w.b)==0 && w.Count(w.c)==0 && w.awake.empty(), "direct registry destruction left counted player");
    const auto frozen = w.Spawn(100); w.actors.emplace<ecs::TagPC>(frozen); w.service.Remove(w.a, frozen);
    Check(w.Count(w.a)==0, "post-insertion type tag changed counted membership");
}
void BoundaryTransfer() {
    World w; const auto na=w.Spawn(100), nc=w.Spawn(12900);
    for (auto h : {w.a,w.c}) { auto n=w.runtime.Access(h).neighborhood; n->values.erase(n->values.begin()+(h==w.a?2:0)); n->activationOrder.clear(); }
    const auto pc=w.Spawn(100,true); w.effects.clear();
    w.onWake=[&](entt::entity){Check(w.Count(w.a)==0 && w.Count(w.b)==1 && w.Count(w.c)==1,"transfer callback saw unfinished counts");};
    w.actors.get<ecs::Position>(pc).x=12900;
    Check(w.service.Insert(w.c,pc) && w.effects==std::vector<std::pair<entt::entity,bool>>{{nc,true},{na,false}},"boundary transfer emission changed");
}
void PositionAndCommittedOwner() {
    World w;
    const auto actor = w.Make(100);
    auto& position = w.actors.get<ecs::Position>(actor);
    position.z = -77;
    Check(w.service.Insert(w.a, actor) && w.service.OwnerOf(actor) == w.a && position.z == -77,
        "insertion lost authoritative negative Z or complete owner handle");
    const auto revision = w.actors.get<ecs::SpatialRevision>(actor).value;
    position.z = 923;
    Check(!w.service.Insert(w.a, actor) && w.service.OwnerOf(actor) == w.a && position.z == 923 &&
        w.actors.get<ecs::SpatialRevision>(actor).value == revision,
        "Z-only update changed two-dimensional membership or its revision");
    position.x = 6500; position.z = -2048;
    Check(w.service.Insert(w.b, actor) && w.service.OwnerOf(actor) == w.b && position.z == -2048 &&
        !queries::Contains(w.runtime, w.actors, w.a, actor) && queries::Contains(w.runtime, w.actors, w.b, actor),
        "sector transfer lost authoritative Z or retained its old owner");
    SectorBinding binding{1};
    const auto remoteMap = w.runtime.Publish(2, 2, {}, std::span(&binding, 1));
    const auto remote = w.runtime.Sector(remoteMap, 1);
    w.actors.get<ecs::MapIndex>(actor).value = 2;
    position.z = 2049;
    Check(w.service.Insert(remote, actor) && w.service.OwnerOf(actor) == remote && position.z == 2049 &&
        !queries::Contains(w.runtime, w.actors, w.b, actor) && queries::Contains(w.runtime, w.actors, remote, actor),
        "same-coordinate map transfer lost the full owner identity or Z");
    w.service.Remove(remote, actor);
    Check(!w.service.OwnerOf(actor) && !w.actors.all_of<ecs::SectorPlacement>(actor) && position.z == 2049,
        "reversible detach discarded authoritative Z");
    position.z = -1;
    Check(w.service.Insert(remote, actor) && w.service.OwnerOf(actor) == remote && position.z == -1,
        "reinsertion required retired coordinate state or lost Z");
}
struct Observer {
    std::function<void(entt::registry&,entt::entity)> callback;
    void Run(entt::registry& reg,entt::entity e){callback(reg,e);}
};
template<class T> void DestroyDuringPreparation() {
    World w; const auto e=w.Make(100);
    Observer observer{[&](entt::registry& reg,entt::entity actor){if(actor==e)reg.destroy(actor);}};
    entt::scoped_connection connection=w.actors.on_construct<T>().connect<&Observer::Run>(observer);
    Check(!w.service.Insert(w.a,e) && !w.actors.valid(e) && w.runtime.ReadMembers(w.a)->values.empty(),"prepare callback destruction committed membership");
}
void PrepareRetirementAndReentry() {
    World w; const auto e=w.Make(100); const auto old=w.a; bool recursive=true;
    Observer observer{[&](entt::registry&,entt::entity actor){if(actor==e){recursive=w.service.Insert(old,e);w.Retire();w.Publish();}}};
    entt::scoped_connection connection=w.actors.on_construct<ecs::VisibilityDirty>().connect<&Observer::Run>(observer);
    Check(!w.service.Insert(old,e) && !recursive && w.a!=old && !w.actors.all_of<ecs::SectorPlacement>(e),"retired target or recursive preparation committed");
    Check(w.runtime.ReadMembers(w.a)->values.empty() && w.Count(w.a)==0,"target replacement inherited failed insert");
    connection.release();
    Check(w.service.Insert(w.a,e),"replacement insertion failed");
    w.service.Remove(w.a,e); w.actors.get<ecs::Position>(e).x=6500;
    Check(!w.service.Insert(w.a,e) && !w.service.OwnerOf(e),"coordinate mismatch accepted");
    w.actors.emplace<ecs::SpatialRetiring>(e);
    Check(!w.service.Insert(w.b,e),"retiring actor inserted");
}
void ReentrantActivation() {
    World w; w.Spawn(100); w.Spawn(6500); w.Spawn(12900);
    const auto pc=w.Make(100,true); bool once=false;
    w.onWake=[&](entt::entity){if(!once){once=true;w.actors.destroy(pc);}};
    Check(w.service.Insert(w.a,pc) && !w.actors.valid(pc),"activation callback did not remove entering PC");
    Check(w.Count(w.a)==0 && w.Count(w.b)==0 && w.Count(w.c)==0 && w.awake.empty(),"activation callback left phantom awake sectors");
    for(int n=0;n<128;++n) {
        World replacement; replacement.Spawn(100); replacement.Spawn(6500); replacement.Spawn(12900);
        const auto player=replacement.Make(100,true); const auto old=replacement.a;
        bool retired=false;
        replacement.onWake=[&](entt::entity){if(!retired){retired=true;replacement.Retire();replacement.Publish();}};
        Check(replacement.service.Insert(old,player) && retired && !replacement.actors.valid(player),"activation-time drain did not detach an in-flight insertion");
        Check(replacement.a!=old && replacement.Count(replacement.a)==0 && replacement.runtime.ReadMembers(replacement.a)->values.empty(),"activation callback crossed replacement generation");
    }
}
void SpawnDuringActivation() {
    World w; w.Spawn(100); w.Spawn(6500); w.Spawn(12900);
    entt::entity introduced=entt::null; bool once=false;
    w.onWake=[&](entt::entity){if(!once){once=true;introduced=w.Spawn(100);}};
    const auto player=w.Make(100,true);
    Check(w.service.Insert(w.a,player) && introduced!=entt::null,"activation callback spawn failed");
    Check(std::count(w.effects.begin(),w.effects.end(),std::pair{introduced,true})==1,"later activation walk woke a newly inserted NPC twice");
}
void ReadAndOwnerGuards() {
    World w; const auto e=w.Spawn(100);
    Check(std::async(std::launch::async,[&]{try{w.service.Insert({},entt::null);}catch(const std::logic_error&){return true;}return false;}).get(),"worker mutation bypassed owner guard");
    bool blocked=false;
    queries::VisitAround(w.runtime,w.actors,w.a,[&](entt::entity){try{w.service.Remove(w.a,e);}catch(const std::logic_error&){blocked=true;}});
    Check(blocked && w.service.OwnerOf(e)==w.a,"read-only walk allowed removal");
    w.service.Drain(w.a); w.service.Drain(w.a);
    Check(!w.actors.valid(e) && w.runtime.ReadMembers(w.a)->values.empty(),"drain failed or was not idempotent");
    Check(!w.service.Insert(w.a,w.Make(100)),"destroying sector accepted actor");
}
}
int main(){
    try {MembershipAndActivation();BoundaryTransfer();PositionAndCommittedOwner();DestroyDuringPreparation<ecs::SpatialRevision>();DestroyDuringPreparation<ecs::SpatialEntity>();
        DestroyDuringPreparation<ecs::ViewActiveTag>();DestroyDuringPreparation<ecs::VisibilityDirty>();DestroyDuringPreparation<ecs::SectorPlacement>();
        PrepareRetirementAndReentry();ReentrantActivation();SpawnDuringActivation();ReadAndOwnerGuards();
        std::cout<<"SECTOR_MEMBERSHIP_PASSED checks="<<checks<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<"SECTOR_MEMBERSHIP_FAILED "<<e.what()<<'\n';return 1;}
}
