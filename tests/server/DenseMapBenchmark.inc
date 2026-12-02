// Production ECS sector/query/visibility paths with recording gameplay leaves.
// Measures candidate scans and recipient discovery, not damage, sockets or a tick.
#include <chrono>
namespace {
struct DenseWorldMapFixture {
    ecs::map::MapHandle handle;
    DenseWorldMapFixture() {
        auto& world=ecs::MapWorld::instance().MapRuntime();
        const auto created=ecs::map::Bootstrap(world).Create(1,1,{0,0,4*ecs::map::SectorSize,2*ecs::map::SectorSize,ecs::map::CellSize});
        Check(bool(created), "pure dense map bootstrap failed");handle=created.map;
        Check(world.Valid(handle), "pure dense map publication is invalid");
    }
    ~DenseWorldMapFixture() {
        auto& maps=ecs::MapWorld::instance();auto& world=maps.MapRuntime();
        auto remove=[&](entt::entity e){ecs::SpatialService::RemoveEntity(g_registry,e);};
        ecs::map::queries::ForEachInMap(world,g_registry,handle,remove);
        ecs::map::lifecycle::Drain(world,maps.MembershipOps(),handle);
        ecs::map::Bootstrap(world).Retire(handle);
    }
};
void BenchmarkDenseMap(bool measure) {
    std::cout << "DENSE_MAP,layout,actors,sample,rounds,candidate_ms,viewers_ms,candidates,hits,recipients,checksum\n";
    for (const std::string layout : {"one_cell", "eight_sectors"}) {
        for (const int count : {100, 200, 400}) {
            Reset();
            {
                DenseWorldMapFixture map;
                std::vector<entt::entity> actors;
                for (int i = 0; i < count; ++i) {
                    auto e = Entity(ecs::SpatialKind::Character);
                    const int x = 100 + i % 10 + (layout == "one_cell" ? 0 : (i % 4) * ecs::map::SectorSize);
                    const int y = 100 + i / 10 + (layout == "one_cell" ? 0 : ((i / 4) % 2) * ecs::map::SectorSize);
                    Check(ecs::SpatialService::InsertEntity(g_registry, e, 1, x, y, 0), "dense map actor insertion failed");
                    actors.push_back(e);
                }
                // Independent position-only reference, including self. The
                // production walk still owns neighborhood/generation validation.
                uint64_t expectedHits = 0, expectedRecipients = 0;
                for (const auto a : actors) for (const auto b : actors) {
                    const auto from = g_registry.get<ecs::Position>(a), to = g_registry.get<ecs::Position>(b);
                    const auto dx = std::abs(int64_t(from.x) - to.x), dy = std::abs(int64_t(from.y) - to.y);
                    const auto distance = std::max(dx, dy) + std::min(dx, dy) / 2;
                    expectedHits += distance <= 500;
                    expectedRecipients += distance <= VIEW_RANGE + VIEW_BONUS_RANGE;
                }
                const int rounds = measure ? 16 : 1;
                for (int sample = measure ? -1 : 0; sample < (measure ? 5 : 1); ++sample) {
                    uint64_t candidates = 0, hits = 0, recipients = 0, checksum = 0;
                    auto start = std::chrono::steady_clock::now();
                    for (int round = 0; round < rounds; ++round) for (const auto actor : actors) {
                        const auto from = g_registry.get<ecs::Position>(actor);
                        auto visit = [&](entt::entity target) {
                            ++candidates;
                            const auto to = g_registry.get<ecs::Position>(target);
                            const auto dx = std::abs(int64_t(from.x) - to.x), dy = std::abs(int64_t(from.y) - to.y);
                            if (std::max(dx, dy) + std::min(dx, dy) / 2 <= 500) ++hits;
                        };
                        ecs::ForEachAround(g_registry, actor, visit);
                    }
                    const auto scanMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                    start = std::chrono::steady_clock::now();
                    for (int round = 0; round < rounds; ++round) for (const auto actor : actors) {
                        const auto viewers = ecs::VisibilityService::GetViewersOf(g_registry, actor);
                        recipients += viewers.size();
                        // Keep the result observable without timing an extra
                        // component read/hash for every recipient. Contents and
                        // callback rules have dedicated spatial regression tests.
                        checksum += viewers.size() * 65537ull + uint32_t(g_registry.get<ecs::Position>(actor).x);
                    }
                    const auto viewersMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                    Check(hits == expectedHits * rounds && recipients == expectedRecipients * rounds,
                        "dense map queries differ from the position-only reference");
                    if (layout == "one_cell") Check(candidates == uint64_t(count) * count * rounds, "dense map missed a candidate");
                    if (sample >= 0) std::cout << "DENSE_MAP," << layout << ',' << count << ',' << sample << ',' << rounds << ','
                        << scanMs << ',' << viewersMs << ',' << candidates << ',' << hits << ',' << recipients << ',' << checksum << '\n';
                }
                // Both the production drain and all captured query lifetimes
                // must finish cleanly after a densely populated map retires.
            }
            Check(ecs::MapWorld::instance().MapRuntime().MapCount() == 0, "dense map leaked a published map");
        }
    }
    Reset(); std::cout << "DENSE_MAP_PASSED\n";
}
}
