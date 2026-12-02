# Sector compatibility and MapWorld API retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `4118d0f3`.
This checkpoint removes the remaining native sector-coordinate aliases and
the verified unused MapWorld APIs. The inherited tick scheduler and adaptive
worker architecture remain in place; dynamic zones are still deferred.

## Explicit ECS coordinates

`SECTREEID`, `SECTREE_COORD`, `sectreeid`, `sectree_coord`, `ESectree`,
`SECTREE_SIZE`, `SECTREE_HALF_SIZE` and `CELL_SIZE` are removed. Production and
test callers use `ecs::map::SectorSize` and `CellSize`. `MapTypes.hpp` retains
the existing terrain attribute flags, which remain used by gameplay and data.

`SectorPackage(int64_t,int64_t)` explicitly packs the low 16 bits of each
sector-grid coordinate. `SectorPackageX/Y` decode signed16 values using defined
integer arithmetic. `SectorPackageAt` divides world coordinates towards zero
before packing. The implementation no longer reads inactive union members or
relies on signed bitfield layout. Package order stays x-low/y-high.

The LZO and map430 raw-grid loaders and terrain image export divide the base
coordinate before adding a sector-page offset. Reconstructing world coordinates
first would alias pages at negative, nonaligned origins; the explicit int64
intermediate also avoids overflowing before packing a large page offset. AI
snapshot validation uses `SectorPackageAt` directly. Bootstrap uses the same
packing/decoding helpers while preserving its historical asymmetric footprint,
unsigned neighbor-coordinate division, ordering and publication rules. Lost Castle
and benchmark callers use the ECS constants without changing their algorithms.

Fifty-three fixed golden cases were checked against the actual parent-commit
headers compiled separately with the pinned MSVC toolchain. The recorder includes
only the copied old headers, not the current helper. Its CSV, source/header hashes,
binary hash and test-table hash establish provenance. The native coordinate fixture
adds 68 assertions covering world truncation, negative boundaries, int32 limits,
signed16 seams/wrap, int64 sector values and divide-before-offset cases.

## Unused API removal

Repository-wide call searches confirmed that `GetRandomLocation`,
`PurgeNPCsInMap`, the vnum-filtered two-argument `GetMonsterCountInMap`, and
`current_sectree_version` had no callers. Their declarations, implementations,
`FPurgeNPCs` and `FCountSpecifiedMonster` are removed. The active one-argument
monster count remains used by BattleArena, and the active monster/stone purges
remain. Image export remains used by the GM command. No replacement bridge or
new alternate backend was added.

The map boundary guard now rejects the retired coordinate types, constants and
unused APIs, including the removed count signature across multiple lines. It
permits the live one-argument count and retains the previous retirement guards.

## Verification

Artifacts: `E:/AurigaBuilds/map-compat-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Release build | GameServer, Database, LoginServer and selected test targets passed | `build1.log` |
| Selected native regression | 117/117 passed, 23.50 s | `final-native.log`, `native-details.log` |
| Coordinate fixture | 68 assertions passed | `native-details.log` |
| Parent compatibility | 53 golden cases match old MSVC bitfields/union | `legacy/proof.json`, `coordinates.csv`, `recorder.cpp` |
| Actual loader/export | 2 LZO files, negative nonaligned origin and positive signed16 boundary; exact sector placement and 64 TGA corner probes | `native-details.log`, shared `build/pure-map-world-fixture/coordinate-*` |
| Map bootstrap AddressSanitizer | 963 checks, exit 0, no report; 36.36 s, 13 instrumented translation units / 19 watched headers | `asan-bootstrap/exit.json`, `asan.log` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit 0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Two-client Unity TLS | 71 checks: 2 advertised endpoint redirects, 8 character-list checks, 8 movement broadcasts, 4 core warps, private-map creation and round trip | `live1/unity-proof/result.json`, `flow.log` |
| Native generation/cleanup | ECS-only worlds on 3 cores, private-map 410000 entry/return; 5 children stopped without force | `live1/unity-proof/stack.json` |
| Owned fixture cleanup | 3 content files restored byte-for-byte; SQL clone 33317 stopped with exit 0 | `live1/live-owner.json`, `owned-content-result.json` |
| Aggregate verification | Immutable sanitizer inputs, matching final binary/source/package hashes, unchanged Unity pending changes and primary main workspace; owned endpoints stopped | `final-verification.json` |

The two loader/export cases publish controlled ECS grids with valid geometry;
they isolate the file page-offset contract from bootstrap's unchanged historical
coverage policy. They load real 2x2 LZO pages into fixed 4x4 package grids and
inspect all sector results, TGA dimensions/header and both diagonal corner pixels
of every output sector. They retire their temporary maps and retain the existing
private COW, generation, location and export checks. No geometry admission policy
was widened for the tests.

The sanitizer run instruments the coordinate-using bootstrap and all 12 map-runtime
sources plus its fixture. It does not instrument the complete GameServer or the
LZO/TGA production loader path; those run in the native GameServer regression.
Sources, watched headers and runner inputs remained unchanged during and after
the sanitizer run. The new negative/wrap file fixtures cover LZO, not the map430
raw-grid branch. That branch compiles and uses the same tested packing helpers;
a new negative/wrap raw-grid integration fixture was not run.

No Unity production source, packet, codec, handler, SQL schema or content format
changed. The existing opt-in routing validator runs the real production TLS and
codecs against the new server binary. This is headless network gameplay, not a
rendered scene, full dungeon progression, crowd-combat/VPS capacity or FPS test.
The isolated package was updated only for the test. The normal local installation,
normal SQL and VPS were not deployed or restarted. All owned children and SQL
stopped normally; fixture content was restored. Unity remains on `/main` with
the same pending-change rows (Plastic may reorder their display), and its code
hashes still match the compiled snapshot. This checkpoint made no Unity edits.

## Remaining work

No remaining native owning map backend or additional unused MapWorld method was
found in this scoped audit. `MapWorld` now provides actual ECS bootstrap, terrain
and query integration; its remaining methods have live callers. Small spatial
compatibility data still merits cleanup: `SectorPlacement` carries unused cached
map/sector coordinates beside its authoritative owner handle, and `PositionZ`
duplicates `Position.z` while presence checks still depend on it. Their retirement
needs coordinated fixture/invariant updates and is not included here.

Terrain attribute flags, LZO/raw/ATTR disk loading, platform file I/O, integer
content/save/warp identities, the private-index encoding, fixed setup/Database
packet limits and peer-lifetime policy remain compatibility or deferred
architecture work. Generic actor/account/session events are separate from
retired map controller scheduling. Broader content/multiplayer acceptance remains
a gate before dynamic zones, CH consolidation or parallel world mutation.
