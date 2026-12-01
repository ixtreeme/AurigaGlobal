// Included by SpatialLifecycleTests in both revisions. Uses production sector
// membership/activation and recording AI/visibility leaves; no network or DB.
#include <chrono>
namespace {
void BenchmarkSectorMembership(bool measure) {
    std::cout << "MEMBERSHIP,scenario,sample,operations,total_ms,checksum,awake\n";
    for (const std::string scenario : {"npc_transfer", "npc_active", "pc_boundary", "pc_overlap", "npc_detach"}) {
        const int steps = measure ? 12000 : 128;
        for (int sample = measure ? -1 : 0; sample < (measure ? 5 : 1); ++sample) {
            Reset(); MapFixture map;
            std::vector<entt::entity> npcs;
            for (int i = 0; i < 128; ++i) {
                const auto e = Entity(ecs::SpatialKind::Character);
                g_registry.remove<ecs::TagPC>(e);
                g_registry.get<ecs::CharacterType>(e).value = CHAR_TYPE_MONSTER;
                const int x = (i % 4) * SECTREE_SIZE + 100, y = ((i / 4) % 2) * SECTREE_SIZE + 100;
                Check(ecs::SpatialService::InsertEntity(g_registry,e,1,x,y,0), "membership benchmark NPC setup");
                npcs.push_back(e);
            }
            entt::entity player = entt::null;
            const bool movingPC = scenario == "pc_boundary" || scenario == "pc_overlap";
            if (movingPC || scenario == "npc_active") {
                player = Entity(ecs::SpatialKind::Character);
                Check(ecs::SpatialService::InsertEntity(g_registry,player,1,100,100,0), "membership benchmark PC setup");
            }
            const auto start = std::chrono::steady_clock::now();
            for (int step = 0; step < steps; ++step) {
                const auto e = movingPC ? player : npcs[size_t(step) % npcs.size()];
                if (scenario == "npc_detach") ecs::SectorOf(g_registry,e)->RemoveEntity(e);
                auto& position = g_registry.get<ecs::Position>(e);
                const int targetX = scenario == "pc_overlap" ? SECTREE_SIZE + 100 : 3 * SECTREE_SIZE + 100;
                position.x = position.x == 100 ? targetX : 100;
                Check(map.At(position.x,position.y)->InsertEntity(e), "membership benchmark transfer failed");
            }
            const double elapsed = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            uint64_t checksum = 1469598103934665603ull;
            const auto mix = [&](uint64_t value) { checksum = (checksum ^ value) * 1099511628211ull; };
            auto all = npcs; if (player != entt::null) all.push_back(player);
            for (const auto e : all) {
                Check(SectreeMember(e,ecs::SectorOf(g_registry,e)), "membership benchmark lost owner");
                const auto p = g_registry.get<ecs::Position>(e);
                mix(uint32_t(p.x)); mix(uint32_t(p.y)); mix(g_registry.get<ecs::SpatialRevision>(e).value);
                mix(awake.contains(e));
            }
            for (int y=0;y<2;++y) for (int x=0;x<4;++x) {
                const auto state = SECTREE_MANAGER::instance().MapRuntime().CaptureSector(map.At(x*SECTREE_SIZE+100,y*SECTREE_SIZE+100)->RuntimeHandle());
                mix(state.members.size()); mix(state.nearbyPlayers);
            }
            if (sample >= 0) std::cout << "MEMBERSHIP," << scenario << ',' << sample << ',' << steps << ',' << elapsed << ',' << checksum << ',' << awake.size() << '\n';
        }
    }
    Reset(); std::cout << "MEMBERSHIP_BENCHMARK_PASSED\n";
}
}
