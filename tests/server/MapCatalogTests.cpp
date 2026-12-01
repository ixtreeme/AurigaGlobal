#include "../../SRC/Server/GameServer/ecs/map/MapRuntime.hpp"
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace ecs::map;
int checks{};
void Check(bool value, const char* message) {
    ++checks; if (!value) throw std::runtime_error(message);
}
Definition Map(int index, std::string name = "town_blue") {
    Definition d; d.index = index; d.name = std::move(name);
    d.geometry = {100, 200, 6400, 12800, 50, 150, 250, 0}; return d;
}
void Queries() {
    Runtime runtime; auto& c = runtime.Metadata();
    auto d = Map(1); d.separateEmpireSpawns = true;
    d.empireSpawns = {{{101, 201, 0}, {102, 202, 0}, {103, 203, 0}}};
    Check(c.Define(d) && c.Define(Map(21, "overlap")), "map definitions rejected");
    Check(runtime.MapCount() == 0 && c.DefinitionCount() == 2, "remote definition created simulation");
    Check(!c.Define(d) && !c.Define(Map(0)) && !c.Define(Map(10000)) && !c.Define(Map(2, "")), "invalid definition accepted");
    Check(c.Region(1)->name == "town_blue" && !c.Region(10000), "exact region identity changed");
    Check(c.FindExact("town_blue") == c.Region(1) && !c.FindExact("blue"), "exact name lookup differs");
    Check(c.FindPartial("town") == c.Region(1) && c.FindPartial("blue") == c.Region(1), "partial prefix/suffix lookup failed");
    Check(!c.FindPartial("absent") && !c.FindPartial(""), "unmatched partial lookup returned a map");
    Check(c.IndexAt(100, 200) == 1 && c.IndexAt(6499, 12999) == 1, "ordered overlap/bounds changed");
    Check(c.IndexAt(6500, 200) == 0 && c.IndexAt(100, 13000) == 0 && !c.At(99, 200), "exclusive map bounds changed");
    Point out{7, 8, 9};
    Check(c.Spawn(10000, out) && out == Point{150, 250, 0}, "first private index did not normalize");
    Check(c.SpawnAt(100, 200, out) && out == Point{150, 250, 0}, "coordinate spawn differs");
    Check(c.Base(10001, out) && out == Point{100, 200, 0}, "private base differs");
    Check(c.BaseAt(100, 200, out) && out == Point{100, 200, 0}, "coordinate base differs");
    Check(c.Center(1, out) && out == Point{3300, 6600, 0} && !c.Center(10000, out), "exact center semantics changed");
    Check(c.Recall(10000, 2, out) && out == Point{102, 202, 0}, "empire recall differs");
    Check(c.Recall(1, 0, out) && out == Point{150, 250, 0}, "invalid empire did not use default spawn");
    out = {7, 8, 9};
    Check(!c.Spawn(99, out) && !c.Base(99, out) && !c.Recall(99, 1, out) && out == Point{7, 8, 9}, "failed query changed output");
    Check(c.Empire(1) == 1 && c.Empire(21) == 2 && c.Empire(41) == 3 && c.Empire(192) == 3 && c.Empire(10000) == 0, "legacy empire mapping changed");
    Check(!c.SetRestart(1, 4, {1, 2, 3}), "invalid restart empire accepted");
    Check(c.SetRestart(1, 2, {4, 5, 6}) && !c.SetRestart(1, 1, {7, 8, 9}), "restart first-insert semantics changed");
    Check(c.Recall(10001, 2, out) && out == Point{400, 500, 600}, "restart cell coordinates not scaled");
    Check(c.Recall(1, 1, out) && out == Point{101, 201, 0}, "restart crossed empires");
    Check(c.SetRestart(21, 1, {4, 5, 0}) && c.Recall(21, 1, out) && out == Point{400, 500, 0}, "zero-z restart legacy behavior changed");
    Check(c.Define(Map(41)) && c.SetRestart(41, 1, {}) && c.Recall(41, 1, out) && out == Point{150, 250, 0}, "zero restart did not fall back");
    Check(c.SetRestart(99, 1, {INT32_MAX, 5, 6}) && !c.Recall(99, 1, out), "restart overflow accepted");
    auto invalid = Map(3); invalid.geometry.baseX = INT32_MAX;
    Check(!c.Define(invalid), "map bound overflow accepted");
    invalid = Map(3); invalid.geometry.width = 0;
    Check(!c.Define(invalid), "zero width accepted");
    invalid = Map(3); invalid.geometry.cellScale = -1;
    Check(!c.Define(invalid), "negative scale accepted");
    auto worker = std::async(std::launch::async, [&c] {
        try { c.Region(1); } catch (const std::logic_error&) { return true; } return false;
    });
    Check(worker.get(), "worker accessed live map catalog");
}
void Lifetime() {
    Runtime runtime; auto& c = runtime.Metadata(); Check(c.Define(Map(1)), "definition failed");
    const auto* pinned = c.Region(1);
    Check(c.AddArea(1, "entry", {1, 2, 3, 4, 5}) && !c.AddArea(1, "entry", {}), "dungeon duplicate handling changed");
    Check(c.Areas(1).at("entry").dir == 5, "dungeon area data changed");
    std::string owned = "merchant";
    c.AddNpc(1, 2, owned.c_str(), 101, 202); owned = "mutated";
    c.AddBoss(1, 3, uint32_t(402), 303, 404, 60);
    Check(c.Npcs(1).at(0).name == "merchant" && c.Bosses(1).at(0).nameId == 402 && c.Bosses(1).at(0).time == 60, "atlas data not owned/preserved");
    const auto records = c.RecordCount();
    Check(c.Npcs(77).empty() && c.Bosses(77).empty() && c.Areas(77).empty() && !c.Region(77) && c.RecordCount() == records, "read created empty metadata");
    auto base = runtime.Publish(1, 1, pinned->geometry, reinterpret_cast<SECTREE_MAP*>(16), {});
    const auto* geometry = runtime.GeometryOf(base);
    for (int n = 0; n < 512; ++n) {
        const int index = 10000 + n;
        auto handle = runtime.Publish(index, 1, pinned->geometry, reinterpret_cast<SECTREE_MAP*>(32), {});
        c.AddNpc(index, 1, uint32_t(n), n, n);
        c.AddBoss(index, 2, "instance boss", 1, 2, 3);
        c.AddArea(index, "instance", {}); c.SetRestart(index, 1, {1, 2, 3});
        Check(c.Npcs(index).size() == 1 && c.Npcs(1).size() == 1, "instance atlas crossed identity");
        Check(runtime.BeginDrain(handle) && runtime.Retire(handle), "instance retirement failed");
        Check(c.Npcs(index).empty() && c.Bosses(index).empty() && c.Areas(index).empty() && c.RecordCount() == records, "instance metadata survived retirement");
        Check(c.Region(1) == pinned && pinned->name == "town_blue" && runtime.GeometryOf(base) == geometry && *geometry == pinned->geometry, "unrelated retirement moved borrowed data");
    }
    Check(!c.RetireInstance(1) && c.Region(1) == pinned, "base definition retired as instance");
    Check(runtime.BeginDrain(base) && runtime.Retire(base) && !runtime.GeometryOf(base), "geometry outlived simulation");
    Check(c.Region(1) == pinned && c.Npcs(1).size() == 1, "simulation retirement removed catalog definition");
}
}
int main() {
    try { Queries(); Lifetime(); std::cout << "MAP_CATALOG_PASSED checks=" << checks << '\n'; return 0; }
    catch (const std::exception& e) { std::cerr << "MAP_CATALOG_FAILED " << e.what() << '\n'; return 1; }
}
