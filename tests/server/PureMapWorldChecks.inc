// Controlled ECS grids isolate the attribute file's page-offset contract from
// bootstrap footprint policy. Both geometries pass the production validator;
// this does not change the historical coverage of a nonaligned bootstrap.
void CheckCoordinateTerrainFiles(ecs::MapWorld& maps, LZOManager& compression,
    const std::filesystem::path& root) {
    struct Fixture {
        int32_t baseX, baseY;
        uint32_t packages[16];
    };
    const Fixture fixtures[]{
        {-1, -6399, {
            0x00000000u, 0x00000001u, 0x00000002u, 0x00000003u,
            0x00010000u, 0x00010001u, 0x00010002u, 0x00010003u,
            0x00020000u, 0x00020001u, 0x00020002u, 0x00020003u,
            0x00030000u, 0x00030001u, 0x00030002u, 0x00030003u}},
        {209708801, 209708801, {
            0x7fff7fffu, 0x7fff8000u, 0x7fff8001u, 0x7fff8002u,
            0x80007fffu, 0x80008000u, 0x80008001u, 0x80008002u,
            0x80017fffu, 0x80018000u, 0x80018001u, 0x80018002u,
            0x80027fffu, 0x80028000u, 0x80028001u, 0x80028002u}},
    };
    constexpr uint32_t fileFlags[]{2, 4, 1, 0};
    constexpr uint32_t gridFlags[]{2, 4, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    constexpr uint32_t colors[]{
        0xff0000ffu, 0xff00ff00u, 0xffffffffu, 0xffffffffu,
        0xffff0000u, 0xffffffffu, 0xffffffffu, 0xffffffffu,
        0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
        0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    auto& runtime = maps.MapRuntime();
    int number = 0;
    for (const auto& fixture : fixtures) {
        const int32_t index = 9010 + number;
        const ecs::map::Geometry geometry{fixture.baseX, fixture.baseY, 25600, 25600, 200};
        Require(ecs::map::Catalog::ValidGeometry(geometry), "coordinate terrain fixture geometry is invalid");
        ecs::map::SectorBinding bindings[16];
        for (size_t i = 0; i < 16; ++i) bindings[i] = {fixture.packages[i]};
        const auto map = runtime.Publish(index, index, geometry, bindings);
        Require(bool(map), "coordinate terrain fixture publication failed");
        std::vector<uint32_t> cells(ecs::map::TerrainPage::Cells);
        for (const auto package : fixture.packages)
            Require(maps.TerrainOps().Bind(runtime.Sector(map, package), cells), "coordinate terrain fixture bind failed");
        const auto path = root / ("coordinate-server_attr-" + std::to_string(number));
        {
            std::ofstream file(path, std::ios::binary);
            const int32_t side = 2;
            file.write(reinterpret_cast<const char*>(&side), sizeof(side));
            file.write(reinterpret_cast<const char*>(&side), sizeof(side));
            std::vector<uint8_t> compressed(compression.GetMaxCompressedSize(cells.size() * sizeof(uint32_t)));
            for (const auto flags : fileFlags) {
                std::fill(cells.begin(), cells.end(), flags);
                lzo_uint bytes = compressed.size();
                Require(compression.Compress(reinterpret_cast<const uint8_t*>(cells.data()), cells.size() * sizeof(uint32_t), compressed.data(), &bytes),
                    "coordinate terrain fixture compression failed");
                const uint32_t size = uint32_t(bytes);
                file.write(reinterpret_cast<const char*>(&size), sizeof(size));
                file.write(reinterpret_cast<const char*>(compressed.data()), size);
            }
            Require(bool(file), "coordinate terrain fixture write failed");
        }
        ecs::map::MapSettings settings{index, geometry};
        Require(ecs::map_files::ReadTerrain(maps.MapRuntime(), map, path.string().c_str(), settings), "coordinate terrain file failed to load");
        for (size_t i = 0; i < 16; ++i)
            Require(maps.TerrainOps().Get(runtime.Sector(map, fixture.packages[i]), 0, 0) == gridFlags[i],
                "attribute page offset aliased another sector");
        const auto imagePath = root / ("coordinate-terrain-" + std::to_string(number) + ".tga");
        Require(ecs::map_files::WriteTerrainImage(maps.MapRuntime(), map, imagePath.string().c_str()), "coordinate terrain export failed");
        Require(std::filesystem::file_size(imagePath) == 18 + 512 * 512 * 4, "coordinate terrain export dimensions differ");
        std::ifstream image(imagePath, std::ios::binary);
        uint8_t header[18]{};
        image.read(reinterpret_cast<char*>(header), sizeof(header));
        Require(image && header[2] == 2 && header[12] == 0 && header[13] == 2 && header[14] == 0 && header[15] == 2 && header[16] == 32,
            "coordinate terrain TGA header differs");
        for (int page = 0; page < 16; ++page) {
            for (int corner : {0, 127}) {
                const int x = (page % 4) * 128 + corner, y = (page / 4) * 128 + corner;
                image.seekg(18 + (y * 512 + x) * 4);
                uint8_t pixel[4]{}; image.read(reinterpret_cast<char*>(pixel), sizeof(pixel));
                const uint32_t color = uint32_t(pixel[0]) | (uint32_t(pixel[1]) << 8) | (uint32_t(pixel[2]) << 16) | (uint32_t(pixel[3]) << 24);
                Require(image && color == colors[page], "coordinate terrain export changed sector order or color");
            }
        }
        Require(runtime.BeginDrain(map) && runtime.Retire(map), "coordinate terrain fixture retirement failed");
        ++number;
    }
}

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
    PIXEL_POSITION position{17, 18, 77}; int32_t index{99};
    Require(ecs::map_location::ValidateLogin(9001, 100, 100, index, position) && index == 9001 &&
        position.x == 100 && position.y == 100 && position.z == 77,
        "pure login location validation failed");
    Require(ecs::map_location::FindMovable(9001, position.x, position.y, position) &&
        position.x == 100 && position.y == 100 && position.z == 77, "pure movable-position search failed");
    Require(!ecs::map_location::ValidateLogin(9001, 1000000, 1000000, index, position), "missing ECS sector accepted");
    Require(!ecs::map_location::ValidateLogin(9001, -1, 100, index, position) && !ecs::map_location::ValidateLogin(9001, 100, -1, index, position),
        "negative login coordinates aliased the origin sector");
    Require(index == 9001 && position.x == 100 && position.y == 100 && position.z == 77,
        "failed login validation changed caller output");
    Require(!ecs::map_location::FindMovable(9999, 123, 456, position) &&
        position.x == 123 && position.y == 456 && position.z == 77,
        "failed movable-position binding changed its output contract");
    Require(regions.Set(source, {100, 100, 200, 200, 0}, ATTR_OBJECT), "pure region set failed");
    Require(regions.Check(source, {100, 100, 200, 200, 0}, ATTR_OBJECT), "pure region collision missing");
    Require(!ecs::map_location::IsMovable(9001, 100, 100), "pure terrain collision ignored");
    const auto first = ecs::MapInstances().Create(source);
    Require(bool(first), "production private clone missing");
    const auto target = maps.MapRuntime().Locate(first.index, 100, 100);
    Require(bool(target), "production private sector generation missing");
    Require(regions.Remove(first.map, {100, 100, 200, 200, 0}, ATTR_OBJECT), "pure private unlock failed");
    Require(ecs::map_location::IsMovable(first.index, 100, 100) && !ecs::map_location::IsMovable(9001, 100, 100), "pure private region modified template");
    Require(regions.Set(first.map, {500, 500, 700, 800, 45}, ATTR_OBJECT), "rotated region failed");
    Require(regions.Check(first.map, {500, 500, 700, 800, 45}, ATTR_OBJECT), "rotated region collision missing");
    Require(regions.Remove(first.map, {500, 500, 700, 800, 45}, ATTR_OBJECT), "rotated region removal failed");
    Require(ecs::MapInstances().Retire(first.map), "pure instance retirement failed");
    Require(!runtime.Valid(first.map) && !runtime.Valid(target), "pure retirement kept old generations");
    // Login may route an offline private index to its public template.
    Require(ecs::map_location::ValidateLogin(first.index, 100, 100, index, position) && index == 9001, "pure missing-instance login fallback failed");
    Require(regions.Check(runtime.Find(9999), {0, 0, 100, 100, 0}, ATTR_OBJECT), "missing map collision did not fail closed");
    Require(!regions.Set(runtime.Find(9999), {0, 0, 100, 100, 0}, ATTR_OBJECT), "missing map region was written");
    const auto path = std::filesystem::absolute(fixtureRoot) / "ecs-terrain.tga";
    Require(ecs::map_files::WriteTerrainImage(maps.MapRuntime(), source, path.string().c_str()) && std::filesystem::file_size(path) > 18, "pure terrain export failed");
    CheckCoordinateTerrainFiles(maps, compression, std::filesystem::absolute(fixtureRoot));
    Require(runtime.MapCount() == 2, "pure map operations leaked instances");
    std::cout << "PURE_MAP_WORLD_PASSED sectors=" << sectors.size() << " locations=1 terrain_regions=1 private_cow=1 export=1 coordinate_load_export_cases=2 coordinate_export_pixels=64 native_allocations=0\n";
    return 0;
}
