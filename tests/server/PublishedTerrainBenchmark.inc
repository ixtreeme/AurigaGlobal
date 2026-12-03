// Same published-map workload compiled before and after the COW change.
#ifdef _WIN32
#include <psapi.h>
#endif
uint64_t TerrainPageFaults() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    Require(GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0, "process memory counters unavailable");
    return counters.PageFaultCount;
#else
    return 0;
#endif
}
int BenchmarkPublishedTerrain(ecs::MapWorld& maps, bool measure) {
    std::cout << "PUBLISHED_TERRAIN,scenario,sample,operations,total_ms,clone_ms,write_ms,retire_ms,write_faults,checksum\n";
    const auto source = maps.MapRuntime().Find(9001);
    auto terrain = maps.TerrainOps();
    const auto sourceSectors = maps.MapRuntime().Capture(source).sectors;
    const auto initialMaps = maps.MapRuntime().MapCount(), initialSectors = maps.MapRuntime().SectorCount();
    for (const std::string scenario : {"first_cell", "all_blocks", "all_cells", "map_wide", "uniform_first", "promote"}) {
        std::vector<uint32_t> cells(ecs::map::TerrainPage::Cells, 2);
        if (scenario != "uniform_first") for (uint32_t i = 0; i < cells.size(); ++i)
            cells[i] = ((i * 13 + i / 128) & 127) | (scenario == "promote" ? 0x100u : 0x10000u);
        for (auto sector : sourceSectors) terrain.Bind(sector,cells);
        for (int sample = measure ? -1 : 0; sample < (measure ? 5 : 1); ++sample) {
            const int operations = measure ? 128 : 2;
            uint64_t checksum = 1469598103934665603ull, faults = 0;
            double cloneMs = 0, writeMs = 0, retireMs = 0;
            const auto begin = Clock::now();
            for (int step = 0; step < operations; ++step) {
                auto start = Clock::now();
                const auto instance = ecs::MapInstances().Create(source); const int index = instance.index;
                Require(index >= 10000, "published terrain clone failed");
                const auto sectors = maps.MapRuntime().Capture(instance.map).sectors;
                cloneMs += Ms(start);
                const auto faultsBefore = TerrainPageFaults(); start = Clock::now();
                const auto edit = [&](ecs::map::SectorHandle sector) {
                    if (scenario == "all_cells") for (uint32_t i = 0; i < cells.size(); ++i) terrain.Set(sector,i % 128, i / 128, 128);
                    else if (scenario == "all_blocks") for (uint32_t i = 0; i < 8; ++i) terrain.Set(sector,2, i * 16, 128);
                    else terrain.Set(sector,2, 0, scenario == "promote" ? 0x80000000u : 128u);
                };
                if (scenario == "map_wide") for (auto sector : sectors) edit(sector);
                else edit(sectors.front());
                writeMs += Ms(start); faults += TerrainPageFaults() - faultsBefore;
                // Verify all cells, outside the write timer, including untouched
                // source pages and block boundaries. Never hash native addresses.
                for (size_t s = 0; s < sectors.size(); ++s) {
                    for (uint32_t i = 0; i < cells.size(); ++i) {
                        const bool modified = (s == 0 || scenario == "map_wide") &&
                            (scenario == "all_cells" || (scenario == "all_blocks" ? i % 2048 == 2 : i == 2));
                        const uint32_t expected = modified ? cells[i] | (scenario == "promote" ? 0x80000000u : 128u) : cells[i];
                        const auto value = terrain.Get(sectors[s],(i % 128) * ecs::map::CellSize, (i / 128) * ecs::map::CellSize);
                        Require(value == expected && terrain.Get(sourceSectors[s],(i % 128) * ecs::map::CellSize, (i / 128) * ecs::map::CellSize) == cells[i], "published COW/source contents differ");
                        checksum = (checksum ^ value) * 1099511628211ull;
                    }
                }
                start = Clock::now(); ecs::MapInstances().Retire(instance.map); retireMs += Ms(start);
                Require(maps.MapRuntime().MapCount() == initialMaps && maps.MapRuntime().SectorCount() == initialSectors, "published COW benchmark leaked world state");
            }
            if (sample >= 0) std::cout << "PUBLISHED_TERRAIN," << scenario << ',' << sample << ',' << operations << ',' << Ms(begin) << ','
                << cloneMs << ',' << writeMs << ',' << retireMs << ',' << faults << ',' << checksum << '\n';
        }
    }
    std::cout << "PUBLISHED_TERRAIN_BENCHMARK_PASSED\n"; return 0;
}
