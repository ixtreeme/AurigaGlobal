// ECS terrain workload on published sectors. The surrounding fixture records
// AI/visibility effects; clone-detach also exercises the shared page primitive.
#include <chrono>
#include <span>
namespace {
void BenchmarkSectorTerrain(bool measure) {
    std::cout << "TERRAIN,scenario,sample,operations,total_ms,checksum\n";
    constexpr uint32_t side = ecs::map::SectorSize / ecs::map::CellSize;
    for (const std::string scenario : {"read_uniform", "read_byte", "read_word", "read_dword", "write_local", "clone_detach"}) {
        for (int sample = measure ? -1 : 0; sample < (measure ? 5 : 1); ++sample) {
            Reset(); MapFixture map;
            const auto sector = map.At();
            auto& runtime = ecs::MapWorld::instance().MapRuntime();
            auto terrain = ecs::MapWorld::instance().TerrainOps();
            std::vector<uint32_t> cells(side * side, 2);
            if (scenario != "read_uniform") for (uint32_t i = 0; i < cells.size(); ++i) {
                const uint32_t value = (i * 13 + i / side) & 127;
                cells[i] = scenario == "read_byte" ? value : scenario == "read_word" ? value | 0x100 : value | 0x10000;
            }
            Check(terrain.Bind(sector, cells), "terrain benchmark bind failed");
            const int operations = !measure ? 64 : scenario == "clone_detach" ? 256 : 1000000;
            uint64_t checksum = 1469598103934665603ull;
            uint32_t random = 7321;
            const auto start = std::chrono::steady_clock::now();
            for (int step = 0; step < operations; ++step) {
                random = random * 1664525u + 1013904223u;
                const uint32_t x = (random >> 8) % side, y = (random >> 20) % side;
                uint32_t value;
                if (scenario == "clone_detach") {
                    ecs::map::SectorTerrain clone;
                    ecs::map::Terrain::Share(clone, *runtime.ReadTerrain(sector));
                    ecs::map::Terrain::Write(clone, x, y, 128, false);
                    value = ecs::map::Terrain::Get(clone, x * ecs::map::CellSize, y * ecs::map::CellSize);
                    Check(terrain.Get(sector, x * ecs::map::CellSize, y * ecs::map::CellSize) == cells[y * side + x], "terrain clone changed its source");
                } else {
                    if (scenario == "write_local") {
                        terrain.Set(sector, x, y, 128);
                        terrain.Remove(sector, x, y, 128);
                    }
                    value = terrain.Get(sector, x * ecs::map::CellSize, y * ecs::map::CellSize);
                    Check(value == cells[y * side + x], "terrain benchmark read differs");
                }
                checksum = (checksum ^ value) * 1099511628211ull;
            }
            const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (sample >= 0) std::cout << "TERRAIN," << scenario << ',' << sample << ',' << operations << ',' << elapsed << ',' << checksum << '\n';
        }
    }
    Reset(); std::cout << "TERRAIN_BENCHMARK_PASSED\n";
}
}
