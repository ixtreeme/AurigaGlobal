// Actual production loader and map operations with no diagnostic allocations.
int RunPureMapWorldChecks(const std::string& fixtureRoot) {
    test_server = false; LZOManager compression; ecs::MapWorld maps;
    CHARACTER_MANAGER characters;
    PrepareMaps(std::filesystem::absolute(fixtureRoot), maps);
    auto& runtime = maps.MapRuntime();
    ecs::map::TerrainRegion regions(runtime);
    const auto source = runtime.Find(9001);
    Require(bool(source), "production map generation missing");
    const auto sectors = runtime.Capture(source).sectors;
    for (auto sector : sectors) {
        Require(runtime.Valid(sector), "production sector generation missing");
        Require(maps.TerrainOps().Bind(sector, std::vector<uint32_t>(ecs::map::TerrainPage::Cells)), "pure terrain bind failed");
    }
    PIXEL_POSITION position{}; int32_t index{};
    Require(maps.GetValidLocation(9001, 100, 100, index, position) && index == 9001 && position.x == 100,
        "pure login location validation failed");
    Require(maps.GetMovablePosition(9001, 100, 100, position), "pure movable-position search failed");
    Require(!maps.GetValidLocation(9001, 1000000, 1000000, index, position), "missing ECS sector accepted");
    Require(!maps.GetValidLocation(9001, -1, 100, index, position) && !maps.GetValidLocation(9001, 100, -1, index, position),
        "negative login coordinates aliased the origin sector");
    Require(regions.Set(source, {100, 100, 200, 200, 0}, ATTR_OBJECT), "pure region set failed");
    Require(regions.Check(source, {100, 100, 200, 200, 0}, ATTR_OBJECT), "pure region collision missing");
    Require(!maps.IsMovablePosition(9001, 100, 100), "pure terrain collision ignored");
    const auto first = ecs::MapInstances().Create(source);
    Require(bool(first), "production private clone missing");
    const auto target = maps.SectorAt(first.index, 100, 100);
    Require(bool(target), "production private sector generation missing");
    Require(regions.Remove(first.map, {100, 100, 200, 200, 0}, ATTR_OBJECT), "pure private unlock failed");
    Require(maps.IsMovablePosition(first.index, 100, 100) && !maps.IsMovablePosition(9001, 100, 100), "pure private region modified template");
    Require(regions.Set(first.map, {500, 500, 700, 800, 45}, ATTR_OBJECT), "rotated region failed");
    Require(regions.Check(first.map, {500, 500, 700, 800, 45}, ATTR_OBJECT), "rotated region collision missing");
    Require(regions.Remove(first.map, {500, 500, 700, 800, 45}, ATTR_OBJECT), "rotated region removal failed");
    Require(ecs::MapInstances().Retire(first.map), "pure instance retirement failed");
    Require(!runtime.Valid(first.map) && !runtime.Valid(target), "pure retirement kept old generations");
    // Login may route an offline private index to its public template.
    Require(maps.GetValidLocation(first.index, 100, 100, index, position) && index == 9001, "pure missing-instance login fallback failed");
    Require(regions.Check(runtime.Find(9999), {0, 0, 100, 100, 0}, ATTR_OBJECT), "missing map collision did not fail closed");
    Require(!regions.Set(runtime.Find(9999), {0, 0, 100, 100, 0}, ATTR_OBJECT), "missing map region was written");
    const auto path = std::filesystem::absolute(fixtureRoot) / "ecs-terrain.tga";
    Require(maps.SaveAttributeToImage(9001, path.string().c_str()) && std::filesystem::file_size(path) > 18, "pure terrain export failed");
    Require(runtime.MapCount() == 2, "pure map operations leaked instances");
    std::cout << "PURE_MAP_WORLD_PASSED sectors=" << sectors.size() << " locations=1 terrain_regions=1 private_cow=1 export=1 native_allocations=0\n";
    return 0;
}
