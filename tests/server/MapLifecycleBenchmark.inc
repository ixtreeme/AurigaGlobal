// Same clone/topology/terrain/drain workload, using complete ECS generations.
int BenchmarkMapLifecycle(ecs::MapWorld& maps) {
    std::cout << "MAP_LIFECYCLE,scenario,sample,operations,total_ms,checksum\n";
    auto& runtime = maps.MapRuntime(); auto terrain = maps.TerrainOps();
    for (const int source : {9001, 9002}) {
        const auto base = runtime.Find(source);
        Require(base && !runtime.Resolve(base), "lifecycle benchmark requires an ECS-only world");
        const auto geometry = *runtime.GeometryOf(base);
        const auto initialMaps = maps.MapRuntime().MapCount(), initialSectors = maps.MapRuntime().SectorCount();
        const auto baseSectors = runtime.Capture(base).sectors;
        const auto cells = std::vector<uint32_t>(ecs::map::TerrainPage::Cells, ATTR_WATER);
        for (auto sector : baseSectors) terrain.Bind(sector, cells);
        for (int sample = -1; sample < 5; ++sample) {
            uint64_t checksum = 1469598103934665603ull;
            const auto start = Clock::now();
            constexpr int operations = 128;
            for (int step = 0; step < operations; ++step) {
                const auto clone = ecs::MapInstances().Create(base);
                Require(clone.index >= 10000, "lifecycle benchmark clone failed");
                const auto sectors = runtime.Capture(clone.map).sectors;
                Require(sectors.size() == baseSectors.size() && *runtime.GeometryOf(clone.map) == geometry, "lifecycle benchmark clone differs");
                for (size_t i = 0; i < sectors.size(); ++i) {
                    Require(runtime.ReadTerrain(sectors[i])->attributes == runtime.ReadTerrain(baseSectors[i])->attributes, "lifecycle benchmark terrain not shared");
                    const auto state = runtime.ReadSector(sectors[i]);
                    checksum = (checksum ^ *runtime.PackageOf(sectors[i])) * 1099511628211ull;
                    checksum = (checksum ^ state.neighborhood->values.size()) * 1099511628211ull;
                }
                Require(ecs::MapInstances().Retire(clone.map), "lifecycle retirement failed");
                Require(!runtime.Find(clone.index) && maps.MapRuntime().MapCount() == initialMaps && maps.MapRuntime().SectorCount() == initialSectors,
                    "lifecycle benchmark leaked a map/sector");
            }
            if (sample >= 0) std::cout << "MAP_LIFECYCLE," << (source == 9001 ? "16_sectors" : "256_sectors") << ',' << sample << ',' << operations << ',' << Ms(start) << ',' << checksum << '\n';
        }
    }
    std::cout << "MAP_LIFECYCLE_BENCHMARK_PASSED\n"; return 0;
}
