#include "../../SRC/Server/GameServer/ecs/services/MapFileService.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapBootstrap.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapLifecycle.hpp"
#include "../../SRC/Server/GameServer/ecs/map/MapTypes.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorMembership.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorQueries.hpp"
#include "../../SRC/Server/GameServer/ecs/map/SectorTerrain.hpp"
#include <common/singleton.h>
#include "../../SRC/Server/GameServer/core/lzo_manager.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Real metadata parsers, LZO/AER1 decoder, TGA exporter and world coordinator;
// only gameplay's hosting decision and spawn-loader side effects are controlled.
// Each fixture owns one Runtime and its real Membership, with no second map store.

// JsonFile's data-root resolver is a leaf dependency. All fixtures use absolute
// paths, so the real parser never needs this fallback to resolve fixture files.
const std::string& LocaleService_GetBasePath() { static const std::string path; return path; }

namespace {
namespace map = ecs::map;
namespace files = ecs::map_files;
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
int checks{};
fs::path fixtureBase;
void Check(bool good, const char* why, std::source_location at = std::source_location::current()) {
    ++checks;
    if (!good) throw std::runtime_error(std::string(why) + " at " + std::to_string(at.line()));
}
struct FixtureFiles {
    fs::path parent = fs::weakly_canonical(fixtureBase);
    fs::path root = parent / ("auriga-map-files-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    FixtureFiles() { Check(fs::create_directory(root), "fixture directory was not fresh"); }
    ~FixtureFiles() {
        // Only this freshly created, named child of the resolved fixture root
        // can be recursively removed. Existing directories are never adopted.
        std::error_code error;
        if (root.parent_path() == parent && root.filename().string().starts_with("auriga-map-files-")) fs::remove_all(root, error);
    }
    fs::path Path(std::string_view relative) const { return root / relative; }
    fs::path Text(std::string_view relative, std::string_view text) {
        const auto path = Path(relative); fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary); out.write(text.data(), std::streamsize(text.size()));
        Check(bool(out), "fixture JSON write failed"); return path;
    }
    fs::path Binary(std::string_view relative, const Bytes& bytes) {
        const auto path = Path(relative); fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        Check(bool(out), "fixture binary write failed"); return path;
    }
};
struct World {
    map::Runtime runtime;
    entt::registry actors;
    map::Membership membership{runtime, actors};
    map::Terrain terrain{runtime};
    ~World() { actors.clear(); }
    map::MapHandle Publish(int32_t index, map::Geometry geometry, std::initializer_list<uint32_t> packages = {0}) {
        std::vector<map::SectorBinding> sectors;
        for (auto package : packages) sectors.push_back({package});
        const auto handle = runtime.Publish(index, index, geometry, sectors);
        Check(bool(handle), "fixture publication failed"); return handle;
    }
    void Bind(map::MapHandle handle, uint32_t package, uint32_t flags) {
        const std::vector<uint32_t> page(map::TerrainPage::Cells, flags);
        Check(terrain.Bind(runtime.Sector(handle, package), page), "fixture terrain bind failed");
    }
    void Retire(map::MapHandle handle) {
        Check(map::lifecycle::Drain(runtime, membership, handle), "fixture map drain failed");
        Check(map::Bootstrap(runtime).Retire(handle), "fixture map retirement failed");
    }
};
void U32(Bytes& out, uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) out.push_back(uint8_t(value >> shift));
}
Bytes Compressed(std::span<const uint32_t> cells, LZOManager& compression) {
    Bytes result(compression.GetMaxCompressedSize(cells.size_bytes()));
    lzo_uint size = lzo_uint(result.size());
    Check(compression.Compress(reinterpret_cast<const uint8_t*>(cells.data()), cells.size_bytes(), result.data(), &size),
        "actual LZO fixture compression failed");
    result.resize(size); return result;
}
Bytes TerrainFile(int32_t width, int32_t height, std::span<const uint32_t> pageFlags, LZOManager& compression) {
    Bytes result; U32(result, uint32_t(width)); U32(result, uint32_t(height));
    for (auto flags : pageFlags) {
        const std::vector<uint32_t> page(map::TerrainPage::Cells, flags);
        const auto block = Compressed(page, compression);
        U32(result, uint32_t(block.size())); result.insert(result.end(), block.begin(), block.end());
    }
    return result;
}
uint32_t Pixel(std::ifstream& image, uint32_t width, uint32_t x, uint32_t y) {
    image.seekg(std::streamoff(18) + (std::streamoff(y) * width + x) * 4);
    std::array<uint8_t, 4> value{}; image.read(reinterpret_cast<char*>(value.data()), value.size());
    Check(bool(image), "TGA pixel read failed");
    return uint32_t(value[0]) | (uint32_t(value[1]) << 8) | (uint32_t(value[2]) << 16) | (uint32_t(value[3]) << 24);
}

void MetadataFiles() {
    FixtureFiles f; World w;
    auto path = f.Text("setting.json", R"({"cell_scale":50,"base_position":[6400,12800],"map_size":[2,1]})");
    map::MapSettings settings{99, {1, 2, 3, 4, 5}};
    Check(files::ReadSettings(7, path.string().c_str(), settings) && settings.index == 7 &&
        settings.geometry == map::Geometry{6400, 12800, 12800, 6400, 50}, "settings dimensions/base contract changed");
    path = f.Text("default-base.json", R"({"cell_scale":200,"map_size":[1,2]})");
    Check(files::ReadSettings(8, path.string().c_str(), settings) && settings.geometry == map::Geometry{0, 0, 25600, 51200, 200},
        "absent base position no longer defaults to zero");
    const std::array<std::string_view, 6> badSettings{
        "{", R"({"cell_scale":50})", R"({"cell_scale":200,"map_size":[2147483647,1]})",
        R"({"cell_scale":50,"base_position":[2147483647,0],"map_size":[1,1]})",
        R"({"cell_scale":50,"map_size":[1.5,1]})", R"({"cell_scale":50,"map_size":[4294967297,1]})"};
    for (const auto invalid : badSettings) {
        path = f.Text("bad-setting.json", invalid);
        settings = {99, {1, 2, 3, 4, 5}};
        Check(!files::ReadSettings(7, path.string().c_str(), settings) && settings.index == 7 && settings.geometry == map::Geometry{},
            "malformed/overflow settings escaped or left partially committed geometry");
    }
    Check(!files::ReadSettings(7, f.Path("missing.json").string().c_str(), settings), "missing setting file succeeded");

    settings = {7, {1000, 2000, 12800, 6400, 50}};
    path = f.Text("town.json", R"({"spawn":[3,4],"empire_spawn":[[1,2],[5,6],[7,8]]})");
    Check(files::ReadRegion(w.runtime, path.string().c_str(), settings, "town"), "valid region failed");
    const auto* region = w.runtime.Metadata().Region(7);
    Check(region && region->name == "town" && region->separateEmpireSpawns &&
        region->geometry.spawnX == 1300 && region->geometry.spawnY == 2400 && settings.geometry == region->geometry,
        "region/common spawn or output geometry changed");
    map::Point spawn{};
    Check(w.runtime.Metadata().Recall(7, 1, spawn) && spawn == map::Point{1100, 2200, 0} &&
        w.runtime.Metadata().Recall(7, 3, spawn) && spawn == map::Point{1700, 2800, 0}, "empire spawn conversion changed");
    auto duplicate = map::MapSettings{7, {3000, 4000, 12800, 6400, 50}};
    const auto beforeDuplicate = duplicate.geometry;
    Check(!files::ReadRegion(w.runtime, path.string().c_str(), duplicate, "duplicate") && duplicate.geometry == beforeDuplicate &&
        w.runtime.Metadata().Region(7)->name == "town", "duplicate region changed metadata or caller geometry");
    settings = {8, {500, 600, 6400, 6400, 50}};
    path = f.Text("town-default.json", R"({"empire_spawn":[[1,2],[3]]})");
    Check(files::ReadRegion(w.runtime, path.string().c_str(), settings, "defaults") &&
        w.runtime.Metadata().Recall(8, 2, spawn) && spawn == map::Point{500, 600, 0} &&
        !w.runtime.Metadata().Region(8)->separateEmpireSpawns, "short empire-spawn compatibility fallback changed");
    settings = {9, {0, 0, 6400, 6400, 50}};
    const auto beforeBadRegion = settings.geometry;
    for (auto text : {R"({"spawn":[2147483647,1]})", R"({"spawn":[true,1]})", "{"}) {
        path = f.Text("bad-town.json", text);
        Check(!files::ReadRegion(w.runtime, path.string().c_str(), settings, "invalid") &&
            settings.geometry == beforeBadRegion && !w.runtime.Metadata().Region(9),
            "invalid region spawn committed metadata/geometry or threw");
    }

    path = f.Text("areas.json", R"({"positions":[
        {"name":"zeta","x":100,"y":200,"sx":25,"sy":50,"dir":90},
        {"name":"alpha","x":20,"y":30,"sx":2,"sy":3},
        {"name":"zeta","x":999,"y":999}]})");
    Check(files::ReadAreas(w.runtime, 7, path.string().c_str()), "valid area file failed");
    const auto& areas = w.runtime.Metadata().Areas(7);
    Check(areas.size() == 2 && areas.begin()->first == "alpha" && areas.at("zeta").sx == 75 && areas.at("zeta").sy == 150 &&
        areas.at("zeta").ex == 125 && areas.at("zeta").ey == 250 && areas.at("zeta").dir == 90,
        "area bounds, lexical iteration or first-duplicate policy changed");
    path = f.Text("bad-areas.json", R"({"positions":[{"name":"new","x":1},{"name":"overflow","x":2147483647,"sx":1}]})");
    Check(!files::ReadAreas(w.runtime, 7, path.string().c_str()) && areas.size() == 2 && !areas.contains("new"),
        "invalid later area partially committed metadata or overflowed bounds");
    Check(!files::ReadAreas(w.runtime, 7, f.Path("missing-areas.json").string().c_str()) && areas.size() == 2,
        "optional absent areas changed metadata");
}

void LzoTerrainFiles(LZOManager& compression) {
    FixtureFiles f; World w, foreign;
    const map::Geometry geometry{0, 0, 12800, 12800, 50};
    auto home = w.Publish(1, geometry, {0, map::SectorPackage(1, 0), map::SectorPackage(0, 1), map::SectorPackage(1, 1)});
    const auto other = foreign.Publish(1, geometry);
    const map::MapSettings settings{1, geometry};
    constexpr std::array<uint32_t, 4> flags{ATTR_WATER, ATTR_BANPK, ATTR_BLOCK, 0x10000};
    auto path = f.Binary("server_attr", TerrainFile(2, 2, flags, compression));
    Check(files::ReadTerrain(w.runtime, home, path.string().c_str(), settings), "valid actual LZO terrain failed");
    for (size_t i = 0; i < flags.size(); ++i) {
        const auto package = map::SectorPackage(i % 2, i / 2);
        const auto page = w.terrain.Capture(w.runtime.Sector(home, package)).page;
        Check(page && page->Get(0, 0) == flags[i] && page->Get(127, 127) == flags[i],
            "LZO terrain page order, width or decoded size changed");
    }
    for (auto dimensions : {std::pair{0, 0}, std::pair{0, 3}, std::pair{3, 0}}) {
        const auto empty = f.Binary("empty-attr", TerrainFile(dimensions.first, dimensions.second, {}, compression));
        Check(files::ReadTerrain(w.runtime, home, empty.string().c_str(), settings) &&
            w.terrain.Capture(w.runtime.Sector(home, 0)).page->Get(0, 0) == ATTR_WATER,
            "legacy zero-axis terrain import failed or changed existing terrain");
    }
    std::vector<Bytes> malformed;
    malformed.push_back({0, 1, 2});
    malformed.push_back(TerrainFile(-1, 1, {}, compression));
    malformed.push_back(TerrainFile(1, -1, {}, compression));
    auto bad = TerrainFile(1, 1, {}, compression); U32(bad, 0); malformed.push_back(bad);
    bad = TerrainFile(1, 1, {}, compression); U32(bad, uint32_t(compression.GetMaxCompressedSize(map::TerrainPage::Cells * 4)) + 1); malformed.push_back(bad);
    bad = TerrainFile(1, 1, std::array<uint32_t, 1>{ATTR_BLOCK}, compression); bad.pop_back(); malformed.push_back(bad);
    bad = TerrainFile(1, 1, {}, compression); U32(bad, 4); bad.insert(bad.end(), {1, 2, 3, 4}); malformed.push_back(bad);
    const auto shortBlock = Compressed(std::array<uint32_t, 1>{ATTR_BLOCK}, compression);
    bad = TerrainFile(1, 1, {}, compression); U32(bad, uint32_t(shortBlock.size())); bad.insert(bad.end(), shortBlock.begin(), shortBlock.end()); malformed.push_back(bad);
    for (const auto& bytes : malformed) {
        const auto invalid = f.Binary("invalid-attr", bytes);
        Check(!files::ReadTerrain(w.runtime, home, invalid.string().c_str(), settings), "malformed/truncated LZO terrain was accepted");
    }
    Check(!files::ReadTerrain(w.runtime, home, f.Path("missing-attr").string().c_str(), settings), "missing LZO terrain succeeded");
    const auto old = home; w.Retire(old); home = w.Publish(1, geometry);
    for (const auto invalid : {map::MapHandle{}, old, other}) {
        Check(!files::ReadTerrain(w.runtime, invalid, path.string().c_str(), settings) &&
            !w.terrain.Capture(w.runtime.Sector(home, 0)).page, "invalid map generation imported terrain into a successor");
        const auto image = f.Path("invalid-image.tga");
        Check(!files::WriteTerrainImage(w.runtime, invalid, image.string().c_str()) && !fs::exists(image),
            "invalid map generation exported a same-index successor");
    }
    const auto empty = f.Binary("empty-generation-check", TerrainFile(0, 0, {}, compression));
    Check(!files::ReadTerrain(w.runtime, old, empty.string().c_str(), settings), "empty terrain bypassed stale-handle validation");
}

void EclipseRawTerrain() {
    FixtureFiles f; World w;
    constexpr uint32_t width = 2048, height = 2560;
    const map::Geometry geometry{0, 0, int32_t(width * map::CellSize), int32_t(height * map::CellSize), 50};
    const auto published = map::Bootstrap(w.runtime).Create(430, 430, geometry);
    Check(bool(published), "AER1 fixture bootstrap failed");
    const map::MapSettings settings{430, geometry};
    Bytes raw{'A', 'E', 'R', '1'}; U32(raw, width); U32(raw, height); raw.resize(12 + size_t(width) * height);
    raw[12] = 1; raw[12 + 127 * width + 127] = 2; raw[12 + 128] = 0; raw.back() = 255;
    const auto path = f.Path("raid_attr"); f.Binary("raid_attr.raw", raw);
    Check(files::ReadTerrain(w.runtime, published.map, path.string().c_str(), settings), "valid AER1 terrain failed");
    Check(w.terrain.At(430, 0, 0) == ATTR_BLOCK && w.terrain.At(430, 127 * 50, 127 * 50) == ATTR_BLOCK &&
        w.terrain.At(430, 128 * 50, 0) == 0 && w.terrain.At(430, (width - 1) * 50, (height - 1) * 50) == ATTR_BLOCK,
        "AER1 page offsets, byte-to-block conversion or last page changed");
    std::vector<Bytes> invalid;
    invalid.push_back({'A', 'E', 'R'});
    Bytes header{'B', 'A', 'D', '1'}; U32(header, width); U32(header, height); invalid.push_back(header);
    header = {'A', 'E', 'R', '1'}; U32(header, width + 1); U32(header, height); invalid.push_back(header);
    header = {'A', 'E', 'R', '1'}; U32(header, width); U32(header, height); header.push_back(1); invalid.push_back(header);
    for (const auto& bytes : invalid) {
        f.Binary("bad-raid.raw", bytes);
        Check(!files::ReadTerrain(w.runtime, published.map, f.Path("bad-raid").string().c_str(), settings),
            "malformed/truncated AER1 terrain was accepted");
    }
}

void TerrainImageExport() {
    FixtureFiles f; World w;
    const map::Geometry geometry{0, 0, 25600, 25600, 200};
    const auto home = w.Publish(1, geometry, {0, map::SectorPackage(1, 0), map::SectorPackage(3, 0), map::SectorPackage(0, 1), map::SectorPackage(3, 3)});
    w.Bind(home, 0, 0);
    const auto origin = w.runtime.Sector(home, 0);
    Check(w.terrain.Set(origin, 0, 0, ATTR_WATER | ATTR_BANPK | ATTR_BLOCK) &&
        w.terrain.Set(origin, 1, 0, ATTR_BANPK | ATTR_BLOCK) && w.terrain.Set(origin, 2, 0, ATTR_BLOCK) &&
        w.terrain.Set(origin, 3, 0, ATTR_OBJECT), "fixture export priority cells failed");
    w.Bind(home, map::SectorPackage(3, 0), ATTR_BANPK);
    w.Bind(home, map::SectorPackage(0, 1), ATTR_BLOCK);
    w.Bind(home, map::SectorPackage(3, 3), ATTR_WATER);
    const auto path = f.Path("terrain.tga");
    {
        map::queries::ReadScope scope;
        Check(files::WriteTerrainImage(w.runtime, home, path.string().c_str()), "const image export rejected read scope");
    }
    Check(fs::file_size(path) == 18 + 512 * 512 * 4, "terrain image byte count changed");
    std::ifstream image(path, std::ios::binary); std::array<uint8_t, 18> header{};
    image.read(reinterpret_cast<char*>(header.data()), header.size());
    Check(bool(image) && header[2] == 2 && header[12] == 0 && header[13] == 2 && header[14] == 0 && header[15] == 2 &&
        header[16] == 32 && header[17] == 0x20, "terrain TGA dimensions/depth/top-left orientation changed");
    for (const auto [x, expected] : std::array<std::pair<uint32_t, uint32_t>, 5>{{{0, 0xff0000ff}, {1, 0xff00ff00}, {2, 0xffff0000}, {3, 0xffffffff}, {4, 0xffffffff}}})
        Check(Pixel(image, 512, x, 0) == expected, "terrain image attribute color/precedence changed");
    Check(Pixel(image, 512, 128, 0) == 0 && Pixel(image, 512, 256, 0) == 0 && Pixel(image, 512, 384, 0) == 0xff00ff00 &&
        Pixel(image, 512, 0, 128) == 0xffff0000 && Pixel(image, 512, 384, 384) == 0xff0000ff && Pixel(image, 512, 511, 511) == 0xff0000ff,
        "missing/unbound image pages shifted later pages or lost transparent holes");
    Check(!files::WriteTerrainImage(w.runtime, home, f.Path("missing-dir/terrain.tga").string().c_str()), "unwritable image path succeeded");
    const auto small = w.Publish(2, {0, 0, 6400, 6400, 50});
    const auto wide = w.Publish(3, {0, 0, std::numeric_limits<int32_t>::max(), 25600, 50});
    const auto product = w.Publish(4, {0, 0, 127 * 25600, 127 * 25600, 50});
    for (auto invalid : {small, wide, product})
        Check(!files::WriteTerrainImage(w.runtime, invalid, f.Path("invalid-size.tga").string().c_str()),
            "zero/header-overflow/allocation-overflow image dimensions were accepted");
}

void PrepareMap(FixtureFiles& f, std::string_view name, uint32_t flags, LZOManager& compression, bool terrain = true) {
    const auto prefix = std::string(name) + '/';
    f.Text(prefix + "setting.json", R"({"cell_scale":50,"map_size":[1,1]})");
    f.Text(prefix + "town.json", R"({"spawn":[2,3]})");
    f.Text(prefix + "dungeon.json", R"({"positions":[{"name":"entry","x":100,"y":200,"sx":10,"sy":20}]})");
    if (terrain) f.Binary(prefix + "server_attr", TerrainFile(1, 1, std::array<uint32_t, 1>{flags}, compression));
}
struct SpawnCall { std::string file; int32_t index, x, y; bool boss; };
void HostedAndRemoteWorld(LZOManager& compression) {
    FixtureFiles f; World w; PrepareMap(f, "hosted map", ATTR_BLOCK, compression); PrepareMap(f, "remote", 0, compression, false);
    const auto index = f.Text("index.json", R"({"maps":[{"index":1,"name":"hosted map"},{"index":2,"name":"remote"}]})");
    std::vector<int32_t> hosting; std::vector<SpawnCall> calls;
    files::BootstrapHooks hooks;
    hooks.hosts = [&](int32_t value) { hosting.push_back(value); return value == 1; };
    hooks.loadSpawns = [&](const char* path, int32_t value, int32_t x, int32_t y, bool boss) { calls.push_back({fs::path(path).filename().string(), value, x, y, boss}); };
    Check(files::LoadWorld(w.runtime, w.membership, index.string().c_str(), f.root.string().c_str(), hooks), "valid hosted/remote world failed");
    Check(hosting == std::vector<int32_t>{1, 2} && w.runtime.MapCount() == 1 && w.runtime.Find(1) && !w.runtime.Find(2) &&
        w.runtime.Metadata().Region(1) && w.runtime.Metadata().Region(2), "hosting decision lost remote definitions or created remote runtime");
    Check(calls.size() == 4 && calls[0].file == "regen.json" && calls[1].file == "npc.json" &&
        calls[2].file == "boss.json" && calls[3].file == "stone.json" &&
        std::all_of(calls.begin(), calls.end(), [](const auto& call) { return call.index == 1 && call.x == 0 && call.y == 0; }),
        "world spawn callback order/path/map/base changed");
    Check(!calls[0].boss && !calls[1].boss && !calls[3].boss, "ordinary spawn files acquired boss-atlas policy");
    Check(w.terrain.At(1, 100, 100) == ATTR_BLOCK && w.runtime.Metadata().Areas(1).contains("entry") && w.runtime.Metadata().Areas(2).empty(),
        "hosted terrain/areas or remote area policy changed");
}
void CurrentMapRollback(LZOManager& compression) {
    FixtureFiles f; World w;
    const auto untouched = w.Publish(99, {0, 0, 6400, 6400, 50});
    PrepareMap(f, "good", ATTR_WATER, compression); PrepareMap(f, "bad", 0, compression, false); PrepareMap(f, "later", 0, compression);
    f.Text("bad/setting.json", R"({"cell_scale":50,"map_size":[2,1]})");
    // The first page commits before the second compressed block is truncated;
    // coordinator rollback must retire both sectors of this generation.
    auto corrupt = TerrainFile(2, 1, std::array<uint32_t, 2>{ATTR_BLOCK, ATTR_OBJECT}, compression); corrupt.pop_back();
    f.Binary("bad/server_attr", corrupt);
    const auto index = f.Text("index.json", R"({"maps":[{"index":1,"name":"good"},{"index":2,"name":"bad"},{"index":3,"name":"later"}]})");
    int calls{}; files::BootstrapHooks hooks;
    hooks.hosts = [](int32_t) { return true; };
    hooks.loadSpawns = [&](const char*, int32_t, int32_t, int32_t, bool) { ++calls; };
    Check(!files::LoadWorld(w.runtime, w.membership, index.string().c_str(), f.root.string().c_str(), hooks), "invalid terrain did not fail world load");
    Check(w.runtime.MapCount() == 2 && w.runtime.Find(1) && !w.runtime.Find(2) && !w.runtime.Find(3) && w.runtime.Valid(untouched) &&
        w.terrain.At(1, 100, 100) == ATTR_WATER && calls == 4, "current terrain failure retired completed/unrelated map or continued callbacks");
    Check(w.runtime.Metadata().Region(1) && w.runtime.Metadata().Region(2) && !w.runtime.Metadata().Region(3),
        "failure changed completed metadata or processed later index entry");
}
void SpawnCallbackLifetime(LZOManager& compression, bool replace) {
    FixtureFiles f; World w; PrepareMap(f, "callback", ATTR_WATER, compression);
    const auto index = f.Text("index.json", R"({"maps":[{"index":1,"name":"callback"}]})");
    int calls{}; map::MapHandle original, successor; files::BootstrapHooks hooks;
    hooks.hosts = [](int32_t) { return true; };
    hooks.loadSpawns = [&](const char*, int32_t value, int32_t, int32_t, bool) {
        ++calls; original = w.runtime.Find(value); w.Retire(original);
        if (replace) {
            successor = map::Bootstrap(w.runtime).Create(value, value, {0, 0, 6400, 6400, 50}).map;
            Check(bool(successor), "callback successor publication failed"); w.Bind(successor, 0, ATTR_OBJECT);
        }
    };
    Check(!files::LoadWorld(w.runtime, w.membership, index.string().c_str(), f.root.string().c_str(), hooks), "retired callback map was treated as current");
    Check(calls == 1 && !w.runtime.Valid(original) && w.runtime.MapCount() == size_t(replace),
        "coordinator continued spawn callbacks or retained retired map");
    if (replace) Check(successor != original && w.runtime.Find(1) == successor && w.terrain.At(1, 100, 100) == ATTR_OBJECT,
        "old map cleanup retired or mutated same-index callback successor");
}
void WorldIndexErrors(LZOManager& compression) {
    FixtureFiles f; PrepareMap(f, "home", 0, compression);
    const std::array<std::string_view, 6> invalid{
        "{", R"({"maps":null})", R"({"maps":[{"index":4294967297,"name":"home"}]})",
        R"({"maps":[{"index":1.5,"name":"home"}]})", R"({"maps":[{"index":true,"name":"home"}]})",
        R"({"maps":[{"index":1,"name":false}]})"};
    for (const auto text : invalid) {
        World w; int calls{};
        const auto index = f.Text("invalid-index.json", text);
        const files::BootstrapHooks hooks{[](int32_t) { return true; },
            [&](const char*, int32_t, int32_t, int32_t, bool) { ++calls; }};
        Check(!files::LoadWorld(w.runtime, w.membership, index.string().c_str(), f.root.string().c_str(), hooks) &&
            w.runtime.MapCount() == 0 && w.runtime.Metadata().DefinitionCount() == 0 && calls == 0,
            "malformed/out-of-range world index escaped, narrowed to a live index or performed callbacks");
    }
    World w;
    const files::BootstrapHooks hooks{[](int32_t) { return true; }, [](const char*, int32_t, int32_t, int32_t, bool) {}};
    Check(!files::LoadWorld(w.runtime, w.membership, f.Path("missing-index.json").string().c_str(), f.root.string().c_str(), hooks),
        "missing world index file succeeded");
    const auto empty = f.Text("empty-index.json", R"({"maps":[]})");
    Check(files::LoadWorld(w.runtime, w.membership, empty.string().c_str(), f.root.string().c_str(), hooks) && w.runtime.MapCount() == 0,
        "valid empty world index was rejected");
}
void OwnerAndReadScope(LZOManager& compression) {
    FixtureFiles f; World w; PrepareMap(f, "home", 0, compression);
    const map::MapSettings settings{1, {0, 0, 25600, 25600, 200}};
    const auto home = w.Publish(1, settings.geometry);
    const auto indexPath = f.Text("index.json", R"({"maps":[]})");
    const auto settingPath = f.Path("home/setting.json"), townPath = f.Path("home/town.json"), areaPath = f.Path("home/dungeon.json"), terrainPath = f.Path("home/server_attr");
    const files::BootstrapHooks hooks{[](int32_t) { return true; }, {}};
    {
        map::queries::ReadScope scope;
        int refused{}; auto changed = settings;
        try { files::ReadRegion(w.runtime, townPath.string().c_str(), changed, "home"); } catch (const std::logic_error&) { ++refused; }
        try { files::ReadAreas(w.runtime, 1, areaPath.string().c_str()); } catch (const std::logic_error&) { ++refused; }
        try { files::ReadTerrain(w.runtime, home, terrainPath.string().c_str(), settings); } catch (const std::logic_error&) { ++refused; }
        try { files::LoadWorld(w.runtime, w.membership, indexPath.string().c_str(), f.root.string().c_str(), hooks); } catch (const std::logic_error&) { ++refused; }
        Check(refused == 4 && changed.geometry == settings.geometry && !w.runtime.Metadata().Region(1), "mutating file loader bypassed read scope");
    }
    const auto imagePath = f.Path("worker.tga");
    const auto refused = std::async(std::launch::async, [&] {
        int failures{}; auto changed = settings;
        try { files::ReadRegion(w.runtime, townPath.string().c_str(), changed, "home"); } catch (const std::logic_error&) { ++failures; }
        try { files::ReadAreas(w.runtime, 1, areaPath.string().c_str()); } catch (const std::logic_error&) { ++failures; }
        try { files::ReadTerrain(w.runtime, home, terrainPath.string().c_str(), settings); } catch (const std::logic_error&) { ++failures; }
        try { files::WriteTerrainImage(w.runtime, home, imagePath.string().c_str()); } catch (const std::logic_error&) { ++failures; }
        try { files::LoadWorld(w.runtime, w.membership, indexPath.string().c_str(), f.root.string().c_str(), hooks); } catch (const std::logic_error&) { ++failures; }
        return failures;
    }).get();
    Check(refused == 5 && !fs::exists(imagePath) && !w.runtime.Metadata().Region(1), "worker file loader accessed metadata/terrain or wrote image");
    // Settings have no Runtime or live state and can be parsed independently.
    const auto parsed = std::async(std::launch::async, [&] { map::MapSettings result; return files::ReadSettings(2, settingPath.string().c_str(), result) && result.index == 2; }).get();
    Check(parsed, "independent settings parser acquired live-world ownership");
}
}
int main(int argc, char** argv) {
    try {
        // CTest runs in the E: build tree. Focused/manual runs can explicitly
        // supply an artifact directory without touching the user temp folder.
        fixtureBase = fs::absolute(argc > 1 ? fs::path(argv[1]) : fs::current_path());
        fs::create_directories(fixtureBase);
        LZOManager compression;
        MetadataFiles(); LzoTerrainFiles(compression); EclipseRawTerrain(); TerrainImageExport();
        HostedAndRemoteWorld(compression); CurrentMapRollback(compression);
        SpawnCallbackLifetime(compression, false); SpawnCallbackLifetime(compression, true);
        WorldIndexErrors(compression); OwnerAndReadScope(compression);
        std::cout << "Map file checks passed: " << checks << '\n'; return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
