// Production visibility over active PC entities. Transport leaves record edges;
// this harness does not model damage, TLS cost or Unity rendering.
namespace {
using VisibilityClock = std::chrono::steady_clock;
double VisibilityMs(VisibilityClock::time_point start) {
    return std::chrono::duration<double,std::milli>(VisibilityClock::now()-start).count();
}
template<class F> void ProfileInlineWalk(const ecs::map::Runtime& runtime, const entt::registry& reg,
    ecs::map::SectorHandle origin, F&& visit) {
    ecs::map::queries::ReadScope scope;
    const auto first=runtime.ReadSector(origin);if(!first)return;
    const auto scan=[&](const auto& state){for(auto [e,pc]:state.members->values)if(reg.valid(e))visit(e);};
    scan(first);const auto& neighbors=first.neighborhood->values;
    for(auto it=neighbors.begin();it!=neighbors.end();++it){const auto handle=it->sector;
        if(!handle||handle==origin||std::find_if(neighbors.begin(),it,[&](const auto& n){return n.sector==handle;})!=it)continue;
        const auto next=runtime.ReadSector(handle);if(next&&next.map==first.map)scan(next);
    }
}
enum class VisibilityStage { Enumerate, Filter, Collect, Reserve, Inline, InlineReserve };
struct VisibilityProfileResult { uint64_t visits{},hits{},growths{},checksum{}; };
template<VisibilityStage Stage> VisibilityProfileResult ProfileVisibility(const std::vector<entt::entity>& players,int rounds) {
    VisibilityProfileResult out;auto& runtime=ecs::MapWorld::instance().MapRuntime();
    auto& kinds=g_registry.storage<ecs::SpatialKindTag>();auto& positions=g_registry.storage<ecs::Position>();auto& maps=g_registry.storage<ecs::MapIndex>();
    for(int round=0;round<rounds;++round)for(auto source:players){
        const auto from=positions.get(source);const auto map=maps.get(source).value;
        const auto sector=ecs::SectorHandleAt(map,from.x,from.y);
        std::vector<entt::entity> result;
        if constexpr(Stage==VisibilityStage::Reserve||Stage==VisibilityStage::InlineReserve)result.reserve(players.size());
        auto visit=[&](entt::entity e){++out.visits;
            if constexpr(Stage!=VisibilityStage::Enumerate){
                if(!kinds.contains(e)||kinds.get(e).kind!=ecs::SpatialKind::Character||!positions.contains(e)||!maps.contains(e)||maps.get(e).value!=map)return;
                const auto p=positions.get(e);const auto dx=std::abs(int64_t(from.x)-p.x),dy=std::abs(int64_t(from.y)-p.y);
                if(e!=source&&std::max(dx,dy)+std::min(dx,dy)/2>VIEW_RANGE+VIEW_BONUS_RANGE)return;
            }
            ++out.hits;out.checksum+=entt::to_integral(e)+1;
            if constexpr(Stage!=VisibilityStage::Enumerate&&Stage!=VisibilityStage::Filter){
                if(result.size()==result.capacity())++out.growths;result.push_back(e);
            }
        };
        if constexpr(Stage==VisibilityStage::Inline||Stage==VisibilityStage::InlineReserve)ProfileInlineWalk(runtime,g_registry,sector,visit);
        else ecs::map::queries::VisitAround(runtime,g_registry,sector,visit);
    }
    return out;
}
void BenchmarkVisibilityLoad(bool measure,bool profile) {
    std::cout<<"VISIBILITY_LOAD,layout,players,sample,rounds,gather_ms,refresh_ms,recipients,edges,checksum\n";
    if(profile)std::cout<<"VISIBILITY_PROFILE,layout,players,variant,sample,rounds,total_ms,visits,hits,growths,checksum\n";
    for(const std::string layout:{"one_cell","eight_sectors","four_sector_seam"})for(int count:{300,400}){
        Reset();{
            DenseWorldMapFixture fixture;std::vector<entt::entity> players;
            for(int i=0;i<count;++i){auto e=Entity(ecs::SpatialKind::Character);
                g_registry.emplace<ecs::PlayerID>(e,uint32_t(i+1));g_registry.emplace<ecs::StatusFlags>(e);motionSettings[e].attached=true;
                int x=100+i%10,y=100+i/10;
                if(layout=="eight_sectors"){x+=(i%4)*ecs::map::SectorSize;y+=((i/4)%2)*ecs::map::SectorSize;}
                if(layout=="four_sector_seam"){x=ecs::map::SectorSize+(i%2?100:-100)+i%10;y=ecs::map::SectorSize+((i/2)%2?100:-100)+i/10;}
                Check(ecs::SpatialService::InsertEntity(g_registry,e,1,x,y,0),"load PC insertion failed");players.push_back(e);
            }
            std::vector<std::vector<entt::entity>> reference;
            uint64_t recipients=0,checksum=0;
            for(auto a:players){std::vector<entt::entity> row;const auto from=g_registry.get<ecs::Position>(a);
                for(auto b:players){const auto to=g_registry.get<ecs::Position>(b);auto dx=std::abs(int64_t(from.x)-to.x),dy=std::abs(int64_t(from.y)-to.y);
                    if(std::max(dx,dy)+std::min(dx,dy)/2<=VIEW_RANGE+VIEW_BONUS_RANGE)row.push_back(b);}
                auto actual=ecs::VisibilityService::GetViewersOf(g_registry,a);auto sorted=actual;std::sort(sorted.begin(),sorted.end());auto expected=row;std::sort(expected.begin(),expected.end());
                Check(sorted==expected,"load recipient set differs from position reference");reference.push_back(actual);recipients+=actual.size();
                for(auto b:actual)checksum+=uint64_t(entt::to_integral(a)+1)*65537+entt::to_integral(b)+1;
            }
            // Build actual directed visibility edges before timing steady movement.
            for(auto e:players)ecs::SpatialService::UpdateSectree(g_registry,e);
            const auto edges=recipients-count;
            for(size_t i=0;i<players.size();++i){auto& view=g_registry.get<ecs::ViewMap>(players[i]).visible;
                Check(view.size()==reference[i].size()-1,"load view-edge count differs");
                for(auto other:reference[i])if(other!=players[i])Check(view.contains(other),"load visibility edge missing");}
            packets.clear();
            const int rounds=measure?8:1;const int samples=measure?7:1;
            for(int sample=measure?-1:0;sample<samples;++sample){
                uint64_t seen=0,sum=0;auto start=VisibilityClock::now();
                for(int round=0;round<rounds;++round)for(auto a:players){const auto list=ecs::VisibilityService::GetViewersOf(g_registry,a);seen+=list.size();
                    for(auto b:list)sum+=uint64_t(entt::to_integral(a)+1)*65537+entt::to_integral(b)+1;}
                const auto gather=VisibilityMs(start);start=VisibilityClock::now();
                for(int round=0;round<rounds;++round)for(auto e:players){g_registry.get<ecs::Position>(e).x+=(round%2? -1:1);ecs::SpatialService::UpdateSectree(g_registry,e);}
                const auto refresh=VisibilityMs(start);
                Check(seen==recipients*rounds&&sum==checksum*rounds,"load result changed while timing");
                Check(packets.empty(),"steady in-range movement recreated visibility edges");
                if(sample>=0)std::cout<<"VISIBILITY_LOAD,"<<layout<<','<<count<<','<<sample<<','<<rounds<<','<<gather<<','<<refresh<<','<<seen<<','<<edges<<','<<sum<<'\n';
            }
            if(profile){
                auto run=[&]<VisibilityStage Stage>(const char* name){for(int sample=-1;sample<5;++sample){auto start=VisibilityClock::now();const auto result=ProfileVisibility<Stage>(players,16);const auto elapsed=VisibilityMs(start);
                    if(sample>=0)std::cout<<"VISIBILITY_PROFILE,"<<layout<<','<<count<<','<<name<<','<<sample<<",16,"<<elapsed<<','<<result.visits<<','<<result.hits<<','<<result.growths<<','<<result.checksum<<'\n';}};
                run.template operator()<VisibilityStage::Enumerate>("enumerate");run.template operator()<VisibilityStage::Filter>("filter");run.template operator()<VisibilityStage::Collect>("collect");
                run.template operator()<VisibilityStage::Reserve>("reserve");run.template operator()<VisibilityStage::Inline>("inline");run.template operator()<VisibilityStage::InlineReserve>("inline_reserve");
            }
        }Check(ecs::MapWorld::instance().MapRuntime().MapCount()==0,"load map leaked");
    }
    Reset();std::cout<<"VISIBILITY_LOAD_PASSED\n";
}
}
