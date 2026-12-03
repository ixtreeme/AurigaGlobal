#include "../../SRC/Server/GameServer/ecs/map/TerrainRegion.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include <array>
#include <chrono>
#include <future>
#include <iostream>
#include <limits>
#include <set>
#include <source_location>
#include <stdexcept>

namespace {
using namespace ecs::map;
constexpr uint32_t Object = 1u << 7, Other = 1u << 5, High = 1u << 31;
int checks{};
void Check(bool good, const char* why, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(why) + " at " + std::to_string(at.line()));
}
struct World {
    Runtime runtime;
    Terrain terrain{runtime};
    TerrainRegion regions{runtime};
    MapHandle map;
    explicit World(bool bind = true, bool completeGrid = true) {
        Publish(completeGrid);
        if (bind) BindAll();
    }
    void Publish(bool completeGrid = true) {
        const SectorBinding grid[]{{0}, {1}, {1u << 16}, {1u | (1u << 16)}};
        map = runtime.Publish(1, 1, {0, 0, 12800, 12800, 50}, std::span(grid).first(completeGrid ? 4 : 1));
        Check(bool(map), "terrain region fixture publication failed");
    }
    void BindAll(uint32_t value = 0) {
        const std::vector<uint32_t> cells(TerrainPage::Cells, value);
        for (const auto sector : runtime.Capture(map).sectors)
            Check(terrain.Bind(sector, cells), "terrain region fixture bind failed");
    }
    std::vector<TerrainSnapshot> Capture(MapHandle value = {}) {
        std::vector<TerrainSnapshot> snapshots;
        for (const auto sector : runtime.Capture(value ? value : map).sectors) snapshots.push_back(terrain.Capture(sector));
        return snapshots;
    }
    bool Current(const std::vector<TerrainSnapshot>& saved) {
        for (const auto& snapshot : saved) if (!terrain.Current(snapshot)) return false;
        return true;
    }
    std::set<std::pair<int32_t,int32_t>> Flagged(MapHandle value, uint32_t mask) {
        std::set<std::pair<int32_t,int32_t>> cells;
        for (const auto sector : runtime.Capture(value).sectors) {
            const auto package = runtime.PackageOf(sector);
            const auto snapshot = terrain.Capture(sector);
            Check(package && snapshot.page, "footprint collection lost terrain");
            const int32_t baseX = int16_t(*package & 0xffff) * int32_t(TerrainPage::Side);
            const int32_t baseY = int16_t(*package >> 16) * int32_t(TerrainPage::Side);
            for (uint32_t x = 0; x < TerrainPage::Side; ++x)
                for (uint32_t y = 0; y < TerrainPage::Side; ++y)
                    if (snapshot.page->Get(x,y) & mask) cells.emplace(baseX+x, baseY+y);
        }
        return cells;
    }
};
uint64_t Hash(const std::set<std::pair<int32_t,int32_t>>& cells) {
    uint64_t hash = 14695981039346656037ull;
    for (const auto [x,y] : cells)
        for (const auto value : {uint32_t(x), uint32_t(y)})
            for (int shift = 0; shift < 32; shift += 8) { hash ^= uint8_t(value >> shift); hash *= 1099511628211ull; }
    return hash;
}

// Static results from the actual pre-retirement right/free-angle bodies at
// commit 1e34d855, with only the final cell access replaced by a coordinate
// recorder. The independent recorder, CSV and source SHA manifest are retained
// in E:/AurigaBuilds/terrain-region-ecs-20261202. No new raster code is copied here.
void FootprintsMatchBaseline() {
    struct Golden { TerrainRegionRect rect; size_t count; uint64_t hash; };
    constexpr Golden goldens[]{
        {{1000,1000,1200,1300,0},24,16058323255394510245ull},
        {{1000,1000,1200,1300,90},24,10115787003211174245ull},
        {{1000,1000,1200,1300,180},24,16058323255394510245ull},
        {{1000,1000,1200,1300,270},24,10115787003211174245ull},
        {{1000,1000,1200,1300,45},17,11321732603484656913ull},
        {{1000,1000,1200,1300,135},17,10336030772736582656ull},
        {{1000,1000,1200,1300,225},17,11321732603484656913ull},
        {{1000,1000,1200,1300,315},17,10336030772736582656ull},
        {{1000,1000,1200,1300,17},17,5487279273721595394ull},
        {{1000,1000,1200,1300,359},17,7593709559147036723ull},
        {{1001,1024,1211,1319,0},24,16058323255394510245ull},
        {{1001,1024,1211,1319,45},17,11321732603484656913ull},
        {{6200,6200,6600,6800,0},96,12854497974132267045ull},
        {{6200,6200,6600,6800,45},82,1468219797226169714ull},
        {{1000,1000,1200,1300,-90},0,14695981039346656037ull},
        {{1000,1000,1200,1300,-45},17,10336030772736582656ull},
        {{1000,1000,1250,1350,45},17,11321732603484656913ull},
        {{1000,1000,1250,1350,17},17,5487279273721595394ull},
        {{1000,1000,1250,1350,359},17,7593709559147036723ull},
        {{1000,1000,1250,1350,90},35,5583528637323871398ull},
    };
    for (const auto& golden : goldens) {
        World w;
        Check(!w.regions.Check(w.map,golden.rect,Object), "empty golden footprint was blocked");
        Check(w.regions.Set(w.map,golden.rect,Object), "golden footprint write refused");
        const auto cells = w.Flagged(w.map,Object);
        Check(cells.size()==golden.count && Hash(cells)==golden.hash, "production footprint differs from captured baseline");
        Check(w.regions.Check(w.map,golden.rect,Object)==(golden.count!=0), "golden footprint collision result differs");
        Check(w.regions.Remove(w.map,golden.rect,Object), "golden footprint removal refused");
        Check(w.Flagged(w.map,Object).empty(), "golden footprint removal left collision cells");
    }
}

void RequestedMaskAndNoOpPolicy() {
    World w;
    const TerrainRegionRect rect{100,100,350,400,0};
    Check(w.regions.Set(w.map,rect,Other|High), "multi-width terrain flags refused");
    Check(w.regions.Check(w.map,rect,Other) && w.regions.Check(w.map,rect,High), "Check ignored its requested mask");
    Check(!w.regions.Check(w.map,rect,Object) && !w.regions.Check(w.map,rect,0), "Check used an unrelated hard-coded collision flag");
    Check(w.regions.Check(w.map,rect,Object|Other), "combined mask required all bits instead of any bit");
    const auto unchanged = w.Capture();
    Check(w.regions.Set(w.map,rect,Other|High) && w.regions.Set(w.map,rect,0), "valid no-op set failed");
    Check(w.regions.Remove(w.map,rect,Object) && w.regions.Remove(w.map,rect,0), "valid no-op removal failed");
    Check(w.Current(unchanged), "no-op region detached pages or changed revisions");
    Check(w.regions.Remove(w.map,rect,Other), "selective flag removal refused");
    Check(!w.regions.Check(w.map,rect,Other) && w.regions.Check(w.map,rect,High), "removal changed unrelated flag bits");
    Check(w.terrain.At(1,99,100)==0 && w.terrain.At(1,350,100)==0, "half-open rectangle changed a neighboring cell");
}

void CrossSectorAtomicValidation() {
    const TerrainRegionRect border{6350,100,6500,250,0};
    for (bool missingSector : {false,true}) {
        World w(false,!missingSector);
        Check(w.terrain.Bind(w.runtime.Sector(w.map,0),std::vector<uint32_t>(TerrainPage::Cells,Other)), "atomic fixture bind failed");
        const auto saved = w.Capture();
        Check(w.regions.Check(w.map,border,Object), "missing terrain/sector did not fail closed");
        Check(!w.regions.Set(w.map,border,Object) && !w.regions.Remove(w.map,border,Other), "partial terrain region was admitted");
        Check(!w.regions.Set(w.map,border,0) && !w.regions.Remove(w.map,border,0), "zero flags bypassed terrain completeness");
        Check(w.Current(saved) && w.terrain.At(1,6350,100)==Other, "failed cross-sector operation partially changed its first page");
    }
    World w;
    const auto saved = w.Capture();
    Check(w.regions.Set(w.map,border,Object), "complete cross-sector write refused");
    Check(w.terrain.At(1,6350,100)==Object && w.terrain.At(1,6400,100)==Object && w.terrain.At(1,6450,200)==Object, "cross-sector write omitted a target cell");
    Check(!w.terrain.Current(saved[0]) && !w.terrain.Current(saved[1]), "cross-sector edits did not version both touched pages");
    Check(w.terrain.Current(saved[2]) && w.terrain.Current(saved[3]), "cross-sector edit detached untouched pages");
    Check(saved[0].Get(6350,100)==0 && saved[1].Get(6400,100)==0, "atomic write changed retained immutable pages");
}

void PrivateCloneCopyOnWrite() {
    World w;
    const TerrainRegionRect corner{6200,6200,6600,6800,45};
    Check(w.regions.Set(w.map,corner,Other), "clone template collision preparation failed");
    const auto source = w.Capture();
    const auto clone = Bootstrap(w.runtime).Clone(w.map);
    Check(bool(clone), "actual private bootstrap clone failed");
    const auto before = w.Capture(clone.map);
    Check(before.size()==source.size(), "clone changed terrain sector coverage");
    for (size_t i=0;i<source.size();++i) Check(before[i].page==source[i].page, "clone did not initially share source pages");
    Check(w.regions.Set(clone.map,corner,High), "private region write refused");
    Check(w.regions.Remove(clone.map,corner,Other), "private region removal refused");
    Check(w.regions.Check(clone.map,corner,High) && !w.regions.Check(clone.map,corner,Other), "private flags differ after edit");
    Check(!w.regions.Check(w.map,corner,High) && w.regions.Check(w.map,corner,Other), "private region mutated its template");
    Check(w.Current(source), "clone edit versioned template terrain");
    Check(w.Flagged(clone.map,High)==w.Flagged(w.map,Other), "private edit changed the preserved rotated footprint");
    for (const auto& snapshot : before) Check(!w.terrain.Current(snapshot), "four-sector corner write failed to detach a touched clone page");
}

void GenerationsAndDraining() {
    World w, foreign;
    const TerrainRegionRect rect{100,100,300,350,0};
    const auto saved = w.Capture();
    Check(w.regions.Check({},rect,Object) && !w.regions.Set({},rect,Object) && !w.regions.Remove({},rect,Object), "null map identity admitted terrain work");
    Check(w.regions.Check(foreign.map,rect,Object) && !w.regions.Set(foreign.map,rect,Object), "foreign map generation was accepted");
    Check(w.Current(saved), "invalid map operation mutated local terrain");
    const auto old = w.map;
    Check(w.runtime.BeginDrain(old), "fixture map drain failed");
    Check(w.regions.Check(old,rect,Object) && !w.regions.Set(old,rect,Object) && !w.regions.Remove(old,rect,Object), "draining map accepted region work");
    Check(w.Current(saved), "drain rejection edited terrain");
    Check(w.runtime.Retire(old), "fixture map retirement failed");
    w.Publish();w.BindAll();const auto replacement = w.Capture();
    Check(w.map!=old && w.runtime.Valid(w.map), "recycled map index did not get a fresh generation");
    Check(w.regions.Check(old,rect,Object) && !w.regions.Set(old,rect,Object) && !w.regions.Remove(old,rect,Object), "old map identity wrote into replacement generation");
    Check(w.Current(replacement) && !w.regions.Check(w.map,rect,Object), "stale map operation changed replacement terrain");
}

void EmptyInvalidAndBoundedInputs() {
    World w;
    const auto saved = w.Capture();
    for (const auto rect : {TerrainRegionRect{100,100,100,100,0}, {100,100,149,100,90}, {100,100,100,140,45}}) {
        Check(!w.regions.Check(w.map,rect,Object), "empty quantized footprint reported collision");
        Check(w.regions.Set(w.map,rect,Object) && w.regions.Remove(w.map,rect,Object), "empty valid footprint was not an accepted no-op");
    }
    constexpr auto big = std::numeric_limits<int32_t>::max();
    constexpr auto small = std::numeric_limits<int32_t>::min();
    const TerrainRegionRect invalid[]{
        {-1,100,200,300,0},{100,-1,200,300,0},{-50,-50,0,0,0},
        {300,100,100,300,0},{100,300,300,100,0},
        {0,0,big,big,45},{small,small,big,big,big},
        {big-100,big-100,big,big,0},
        {65536*SectorSize+100,100,65536*SectorSize+300,350,0},
        {100,65536*SectorSize+100,300,65536*SectorSize+350,0},
        {32768*SectorSize+100,100,32768*SectorSize+300,350,0},
        {100,32768*SectorSize+100,300,32768*SectorSize+350,0},
        {0,0,static_cast<int32_t>((TerrainRegion::MaxCells+1)*CellSize),50,0},
        {0,0,200,300,45},
    };
    const auto started = std::chrono::steady_clock::now();
    for (const auto& rect : invalid) {
        Check(w.regions.Check(w.map,rect,Object), "invalid/extreme footprint did not fail closed");
        Check(!w.regions.Set(w.map,rect,Object) && !w.regions.Remove(w.map,rect,Object), "invalid/extreme footprint accepted a write");
        Check(w.Current(saved), "invalid/extreme footprint partially changed terrain");
    }
    Check(std::chrono::steady_clock::now()-started<std::chrono::seconds(10), "extreme footprint validation performed unbounded raster work");
    Check(w.Current(saved), "empty footprint changed page identities");
    // Rotation magnitude cannot overflow normalization or increase raster work.
    for (int angle : {big,small,720,-360}) {
        World a,b;
        const TerrainRegionRect raw{1000,1000,1200,1300,angle}, normalized{1000,1000,1200,1300,angle%360};
        Check(a.regions.Set(a.map,raw,Object) && b.regions.Set(b.map,normalized,Object), "bounded normalized angle refused");
        Check(a.Flagged(a.map,Object)==b.Flagged(b.map,Object), "rotation normalization changed its footprint");
    }
}

void AccessGuards() {
    World w;
    const TerrainRegionRect rect{100,100,300,350,0};
    const auto saved = w.Capture();
    {
        queries::ReadScope scope;
        Check(!w.regions.Check(w.map,rect,Object), "read-only region check failed");
        int rejected{};
        for (bool remove : {false,true}) try {
            if (remove)w.regions.Remove(w.map,rect,0);else w.regions.Set(w.map,rect,0);
        } catch (const std::logic_error&) { ++rejected; }
        Check(rejected==2, "zero-mask mutation bypassed read-only traversal guard");
    }
    Check(w.Current(saved), "read-only rejection edited terrain");
    const auto rejected = std::async(std::launch::async,[&] {
        int count{};
        try {w.regions.Check(w.map,rect,Object);}catch(const std::logic_error&){++count;}
        try {w.regions.Set(w.map,rect,0);}catch(const std::logic_error&){++count;}
        try {w.regions.Remove({},rect,0);}catch(const std::logic_error&){++count;}
        return count;
    }).get();
    Check(rejected==3 && w.Current(saved), "worker entered live terrain-region API");
}

void WholeDungeonFootprintRemainsSupported() {
    static_assert(TerrainRegion::MaxCells>=1024u*2048u);
    Runtime runtime;Terrain terrain(runtime);TerrainRegion regions(runtime);
    const auto published = Bootstrap(runtime).Create(2,2,{0,0,51200,102400,50});
    Check(bool(published), "whole-dungeon terrain fixture failed");
    const auto sectors = runtime.Capture(published.map).sectors;
    Check(sectors.size()==128, "whole-dungeon grid changed");
    const std::vector<uint32_t> cells(TerrainPage::Cells,Other);
    for (const auto sector : sectors) Check(terrain.Bind(sector,cells), "whole-dungeon terrain bind failed");
    Check(regions.Set(published.map,{0,0,51200,102400,0},Object), "valid two-million-cell dungeon footprint exceeded region safety budget");
    Check(terrain.At(2,0,0)==(Object|Other) && terrain.At(2,51150,102350)==(Object|Other), "whole-dungeon region omitted its first or last cell");
    for (const auto sector : sectors) {
        const auto page = terrain.Capture(sector).page;
        Check(page && page->Get(0,0)==(Object|Other) && page->Get(127,127)==(Object|Other), "whole-dungeon region skipped a terrain page");
    }
}
}

int main() {
    try {
        const auto run=[](const char* name,auto fn){std::cerr<<"[terrain-region] "<<name<<'\n';fn();};
        run("FootprintsMatchBaseline",FootprintsMatchBaseline);
        run("RequestedMaskAndNoOpPolicy",RequestedMaskAndNoOpPolicy);
        run("CrossSectorAtomicValidation",CrossSectorAtomicValidation);
        run("PrivateCloneCopyOnWrite",PrivateCloneCopyOnWrite);
        run("GenerationsAndDraining",GenerationsAndDraining);
        run("EmptyInvalidAndBoundedInputs",EmptyInvalidAndBoundedInputs);
        run("AccessGuards",AccessGuards);
        run("WholeDungeonFootprintRemainsSupported",WholeDungeonFootprintRemainsSupported);
        std::cout<<"Terrain region: "<<checks<<" checks passed\n";
        return 0;
    } catch (const std::exception& error) {std::cerr<<"Terrain region failure: "<<error.what()<<'\n';return 1;}
}
