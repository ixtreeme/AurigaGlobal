// Byte-identical harness used before/after the terrain migration. Production
// published sectors; the surrounding fixture records AI/visibility effects.
#include <chrono>
#include <span>
namespace {
template<class Tree> void TerrainBenchmarkBind(Tree& tree, std::span<const uint32_t> cells) {
    if constexpr (requires { tree.BindTerrain(cells); }) tree.BindTerrain(cells);
    else {
        auto copy = std::vector<uint32_t>(cells.begin(), cells.end());
        tree.BindAttribute(new CAttribute(copy.data(), SECTREE_SIZE / CELL_SIZE, SECTREE_SIZE / CELL_SIZE));
    }
}
void BenchmarkSectorTerrain(bool measure) {
    std::cout << "TERRAIN,scenario,sample,operations,total_ms,checksum\n";
    constexpr uint32_t side = SECTREE_SIZE / CELL_SIZE;
    for (const std::string scenario : {"read_uniform", "read_byte", "read_word", "read_dword", "write_local", "clone_detach"}) {
        for (int sample = measure ? -1 : 0; sample < (measure ? 5 : 1); ++sample) {
            Reset(); MapFixture map;
            auto* tree = map.At();
            std::vector<uint32_t> cells(side * side, 2);
            if (scenario != "read_uniform") for (uint32_t i = 0; i < cells.size(); ++i) {
                const uint32_t value = (i * 13 + i / side) & 127;
                cells[i] = scenario == "read_byte" ? value : scenario == "read_word" ? value | 0x100 : value | 0x10000;
            }
            TerrainBenchmarkBind(*tree, cells);
            const int operations = !measure ? 64 : scenario == "clone_detach" ? 256 : 1000000;
            uint64_t checksum = 1469598103934665603ull;
            uint32_t random = 7321;
            const auto start = std::chrono::steady_clock::now();
            for (int step = 0; step < operations; ++step) {
                random = random * 1664525u + 1013904223u;
                const uint32_t x = (random >> 8) % side, y = (random >> 20) % side;
                uint32_t value;
                if (scenario == "clone_detach") {
                    SECTREE clone;
                    clone.CloneAttribute(tree);
                    clone.SetAttribute(x, y, 128);
                    value = clone.GetAttribute(x * CELL_SIZE, y * CELL_SIZE);
                    Check(tree->GetAttribute(x * CELL_SIZE, y * CELL_SIZE) == cells[y * side + x], "terrain clone changed its source");
                } else {
                    if (scenario == "write_local") {
                        tree->SetAttribute(x, y, 128);
                        tree->RemoveAttribute(x, y, 128);
                    }
                    value = tree->GetAttribute(x * CELL_SIZE, y * CELL_SIZE);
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
