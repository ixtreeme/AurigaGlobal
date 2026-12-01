// Common harness compiled against both parent and candidate production code.
int BenchmarkMapLifecycle(SECTREE_MANAGER& maps) {
    std::cout << "MAP_LIFECYCLE,scenario,sample,operations,total_ms,checksum\n";
    for (const int source : {9001, 9002}) {
        auto* base = maps.GetMap(source);
        const auto initialMaps = maps.MapRuntime().MapCount(), initialSectors = maps.MapRuntime().SectorCount();
        const auto baseSectors = base->Sectors();
        const auto cells = std::vector<uint32_t>(ecs::map::TerrainPage::Cells, ATTR_WATER);
        for (auto* sector : baseSectors) sector->BindTerrain(cells);
        for (int sample = -1; sample < 5; ++sample) {
            uint64_t checksum = 1469598103934665603ull;
            const auto start = Clock::now();
            constexpr int operations = 128;
            for (int step = 0; step < operations; ++step) {
                const int index = ecs::MapInstances().Create(maps.MapRuntime().Find(source)).index;
                Require(index >= 10000, "lifecycle benchmark clone failed");
                auto* clone = maps.GetMap(index);
                const auto sectors = clone->Sectors();
                Require(sectors.size() == baseSectors.size() && clone->Geometry() == base->Geometry(), "lifecycle benchmark clone differs");
                for (size_t i = 0; i < sectors.size(); ++i) {
                    Require(sectors[i]->GetAttributePtr() == baseSectors[i]->GetAttributePtr(), "lifecycle benchmark terrain not shared");
                    const auto state = maps.MapRuntime().ReadSector(sectors[i]->RuntimeHandle());
                    checksum = (checksum ^ sectors[i]->GetID().package) * 1099511628211ull;
                    checksum = (checksum ^ state.neighborhood->values.size()) * 1099511628211ull;
                }
                ecs::MapInstances().Retire(maps.MapRuntime().Find(index));
                Require(!maps.GetMap(index) && maps.MapRuntime().MapCount() == initialMaps && maps.MapRuntime().SectorCount() == initialSectors,
                    "lifecycle benchmark leaked a map/sector");
            }
            if (sample >= 0) std::cout << "MAP_LIFECYCLE," << (source == 9001 ? "16_sectors" : "256_sectors") << ',' << sample << ',' << operations << ',' << Ms(start) << ',' << checksum << '\n';
        }
    }
    std::cout << "MAP_LIFECYCLE_BENCHMARK_PASSED\n"; return 0;
}
