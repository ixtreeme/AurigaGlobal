#include "../../SRC/Server/GameServer/ecs/map/PrivateMaps.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include <future>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <unordered_set>

namespace {
using namespace ecs::map;
int checks{};
void Check(bool b, const char* text) { ++checks; if (!b) throw std::runtime_error(text); }
struct World {
    struct Token {};
    std::unordered_set<void*> allocated;
    bool badFree{}, allocationFails{};
    Runtime runtime;
    entt::registry actors;
    Membership membership{runtime, actors};
    int created{}, drained{}, retired{};
    std::function<void(InstanceEvent, PublishedMap)> onEvent;
    MapAdapters Adapters() {
        return {this, [](void* p) { auto& w=*static_cast<World*>(p);auto* token=new Token;w.allocated.insert(token);return reinterpret_cast<SECTREE_MAP*>(token); },
            [](void* p) { auto& w=*static_cast<World*>(p);if(w.allocationFails)return static_cast<SECTREE*>(nullptr);auto* token=new Token;w.allocated.insert(token);return reinterpret_cast<SECTREE*>(token); },
            [](void* p, SECTREE_MAP* value) noexcept { auto& w=*static_cast<World*>(p);w.badFree|=w.allocated.erase(value)!=1;delete reinterpret_cast<Token*>(value); },
            [](void* p, SECTREE* value) noexcept { auto& w=*static_cast<World*>(p);w.badFree|=w.allocated.erase(value)!=1;delete reinterpret_cast<Token*>(value); },
            [](SECTREE_MAP*, Runtime&, MapHandle, const Geometry*) noexcept {},
            [](SECTREE*, uint32_t, SectorHandle, SectorAccess) noexcept {}};
    }
    Bootstrap Boot() { return {runtime, Adapters()}; }
    Instances Service(bool testServer=false, bool recycle=true) {
        return {runtime,membership,Adapters(),{testServer,recycle},{this,[](void* p,InstanceEvent event,PublishedMap map) noexcept {
            auto& w=*static_cast<World*>(p);if(event==InstanceEvent::Created)++w.created;if(event==InstanceEvent::Drained)++w.drained;if(event==InstanceEvent::Retired)++w.retired;
            if(w.onEvent)w.onEvent(event,map);
        }}};
    }
    PublishedMap Source(int index) { return Boot().Create(index,index,{0,0,6400,6400,50}); }
    entt::entity Add(PublishedMap instance) {
        auto e=actors.create();actors.emplace<ecs::Position>(e,100,100,0);actors.emplace<ecs::MapIndex>(e,instance.index);
        Check(membership.Insert(runtime.Sector(instance.map,0),e),"instance actor insertion failed");return e;
    }
    void PublicRetire(MapHandle map) { runtime.BeginDrain(map);membership.Drain(runtime.Sector(map,0));Check(Boot().Retire(map),"source retirement failed"); }
    ~World() { actors.clear(); } // Runtime releases leases while allocation state still exists below.
};
void CapacityAndOwnership() {
    for(int sourceIndex:{107,108,109}) {
        World w;auto source=w.Source(sourceIndex);auto service=w.Service(true);
        auto a=service.Create(source.map);
        Check(a && a.index==sourceIndex*10000 && w.runtime.Capture(a.map).templateMap==source.map,"clone lost source identity/index");
        Check(!service.Create(source.map) && !service.Create(a.map) && !service.Create({}),"capacity/invalid source accepted");
        Check(!service.Retire(source.map),"private retirement destroyed a public source");
        const auto old=a.map;Check(service.Retire(a.map),"instance did not retire");
        auto replacement=service.Create(source.map);Check(replacement.index==a.index && replacement.map!=old,"instance index/generation recycling differs");
        Check(!service.Retire(old) && service.Current(replacement.map),"stale retirement destroyed replacement");
        Check(service.Retire(replacement.map) && w.created==2 && w.drained==2 && w.retired==2,"lifecycle notification count differs");
        w.PublicRetire(source.map);Check(w.allocated.empty() && !w.badFree,"instance lease leaked/double-freed");
    }
    World w;auto source=w.Source(107);auto service=w.Service(false,false);std::vector<PublishedMap> instances;
    for(int i=0;i<51;++i){auto map=service.Create(source.map);Check(map && map.index==1070000+i,"normal war capacity/index differs");instances.push_back(map);}
    Check(!service.Create(source.map),"normal war capacity exceeded 51");
    for(auto map:instances)Check(service.Retire(map.map),"capacity fixture failed to retire");
    w.PublicRetire(source.map);Check(w.allocated.empty(),"capacity fixture leaked leases");
}
void DrainingAndSourceReplacement() {
    World w;auto source=w.Source(1);auto service=w.Service();auto instance=service.Create(source.map);auto actor=w.Add(instance);
    const auto sector=w.runtime.Sector(instance.map,0);bool closed=false,reentryBlocked=false;MapHandle replacementSource{};
    MembershipHooks hooks{};hooks.context=&w;
    struct Context { World& w; Instances& service; PublishedMap source,instance; bool& closed;bool& blocked;MapHandle& replacement; } context{w,service,source,instance,closed,reentryBlocked,replacementSource};
    hooks.context=&context;
    hooks.disposeCharacter=[](void* p,entt::registry&,entt::entity) {
        auto& c=*static_cast<Context*>(p);c.closed=c.w.runtime.ReadLifecycle(c.w.runtime.Sector(c.instance.map,0))->closed;
        c.blocked=!c.service.Retire(c.instance.map);
        c.w.PublicRetire(c.source.map);auto fresh=c.w.Source(1);c.replacement=fresh.map;
        auto tenant=c.service.Create(fresh.map); // The old instance still occupies 10000.
        if(tenant.index!=10001)std::terminate();
    };
    w.membership.Configure(hooks);
    Check(service.Retire(instance.map) && closed && reentryBlocked,"drain closure/reentry differs");
    Check(!w.actors.all_of<ecs::SectorPlacement>(actor) && !w.runtime.Valid(sector),"drain left actor/sector membership");
    Check(w.runtime.PrivateCandidate(replacementSource,10000)==10002,"old instance rewound a replacement template cursor");
    auto tenant=w.runtime.Find(10001);Check(service.Retire(tenant),"replacement template tenant retirement failed");
    w.PublicRetire(replacementSource);Check(w.allocated.empty() && !w.badFree,"source replacement leaked leases");
}
void GuardsFailureAndCOW() {
    World w;auto source=w.Source(1);auto service=w.Service();
    w.allocationFails=true;auto attempts=w.allocated.size();Check(!service.Create(source.map) && w.allocated.size()==attempts,"failed clone leaked publication");w.allocationFails=false;
    Check(w.runtime.PrivateCandidate(source.map,10000)==10000,"failed clone advanced cursor");
    Terrain terrain(w.runtime);std::vector<uint32_t> cells(TerrainPage::Cells,2);terrain.Bind(w.runtime.Sector(source.map,0),cells);
    auto clone=service.Create(source.map);auto target=w.runtime.Sector(clone.map,0);terrain.Set(target,2,2,128);
    Check(terrain.Get(target,100,100)==130 && terrain.Get(w.runtime.Sector(source.map,0),100,100)==2,"instance COW modified source");
    Check(std::async(std::launch::async,[&]{try{service.Create({});}catch(const std::logic_error&){return true;}return false;}).get(),"worker creation bypassed owner check");
    Check(std::async(std::launch::async,[&]{try{service.Retire({});}catch(const std::logic_error&){return true;}return false;}).get(),"worker retirement bypassed owner check");
    { queries::ReadScope scope;bool blocked=false;try{service.Retire(clone.map);}catch(const std::logic_error&){blocked=true;}Check(blocked && service.Current(clone.map),"read-only walk allowed retirement"); }
    Check(service.Retire(clone.map),"COW clone retirement failed");w.PublicRetire(source.map);Check(w.allocated.empty(),"guard fixture leaked leases");
}
}
int main(){try{CapacityAndOwnership();DrainingAndSourceReplacement();GuardsFailureAndCOW();std::cout<<"PRIVATE_MAPS_PASSED checks="<<checks<<'\n';return 0;}catch(const std::exception& e){std::cerr<<"PRIVATE_MAPS_FAILED "<<e.what()<<'\n';return 1;}}
