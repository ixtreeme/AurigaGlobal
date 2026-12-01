# ECS-only gameplay map world – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `afabe6e5deaf8628857e96f6db300bbfa90b9d30`.
This checkpoint moves the normal server map runtime entirely onto ECS entities
and removes the remaining native map/sector dependencies from gameplay code.
It retains the existing tick scheduler and adaptive workers, and does not deploy
the change to normal local servers.

## Runtime and callers

`ecs::MapWorld` now owns the authoritative map runtime and membership service.
`SECTREE_MANAGER`, its header/implementation and the native aliases in the core
typedef header are removed. `MapWorld` exposes ECS handles, catalog, geometry,
terrain, membership, loading, location/region operations and map actions. Its
public API has no native `GetMap`/`Get` methods. The pointer-returning
`ecs::GetMap` convenience API is also removed.

Spawn preflight and random placement, movement/login/warp routing checks, party
placement, dungeon geometry, building placement/collision, Lua coordinates and
spawns, GM commands, arena cleanup, story/raid navigation, atlas, resources,
combat/skills and item admission use ECS services. Existing ECS consumers now
obtain the same world directly, without the retired manager. Integer indices
remain protocol/content routing values; this is not a new network protocol.

The map loader publishes ECS entities directly. Compressed LZO pages and the
raid's raw terrain grid bind to generation-validated ECS terrain. Position
search/login fallback (including rejection of negative world coordinates),
rectangular/rotated terrain operations and TGA export use
ECS sectors/pages. The unused native terrain-removal functor is deleted.
Map geometry/catalog state remains authoritative in ECS; native I/O libraries
perform file reading/decoding/export only.

Normal bootstrap and private-map creation allocate **no C++ map or sector
facades**. Optional diagnostic attachments are opaque to the pure kernel and
their component rows are absent from ordinary maps/sectors. An empty ECS lease
still marks a bootstrapped map as owned: retirement must finish membership drain
even when there are no external allocations. Publication rollback, map/sector
generations, private-template origin, terrain COW and draining rules remain.

Gameplay membership hooks are configured once by the ECS world. Constructing a
sector no longer changes world hook configuration. The native pointer lookup
cache and native sector-list API are removed from `Runtime`. Neighborhood
components contain **only sector generations**; optional diagnostic pointer
ordering is computed from transient bootstrap input, rather than stored in ECS
topology. Normal activation effects use deterministic neighborhood order (origin
then the existing neighbor offsets), replacing the old allocator-dependent
pointer-hash order. Sector coverage and query-neighbor traversal order are retained.

## Diagnostic boundary

The old facade implementation is isolated under `tests/server/MapDiagnostics`.
The offline native comparison commands and selected fixture tests can explicitly
inject diagnostic attachments. These sources remain linked into GameServer for
its offline test CLI; they are not allocated or called by a normal map world.
This preserves real allocation, passive destruction and historical-order
regression coverage while production maps run without those objects.

The pure map kernel contains no native map/sector class types. The new
`map_ecs_boundary` test rejects native map types, includes and the retired manager
in gameplay files. The explicit offline benchmark translation unit is the only
diagnostic exception. The check also rejects the old native files returning to
the production world directory.

The normal source-only Unity validator is unchanged: packets, codecs, SQL and
client actions are compatible. The existing two-session login/movement/warp and
private-map round trip exercise the new server backend. The live runner now also
requires fresh ECS-only bootstrap proof from every owned game process. Startup
logs distinguish an ordinary ECS-only world from an explicitly injected native
diagnostic world.

## Validation

The complete Windows x64 Release GameServer build passed. **46/46 selected
native CTest cases passed**, including the new pure-world and architecture
boundary checks, map/sector/bootstrap/terrain, AI search/deadline/worker, movement,
spatial, packet, quest, dungeon, wedding, building, character, combat and related
gameplay regressions. Native diagnostic coverage still passed 131 clone cycles,
reentrant drain, generation reuse and real terrain allocation/loading checks.

**149 private-map checks and 916 bootstrap checks also passed under MSVC
AddressSanitizer**, with no sanitizer report. Bootstrap coverage includes the
entity-only path, stable topology, COW, generation recycling and the occupied-map
retirement guard with and without diagnostic allocations. The pure-world CLI
case exercised actual loader/terrain/location/region/export behavior with zero
native map/sector allocations. Dungeon/controller passed 583 checks, wedding 52,
and the spatial fixture 58,545.

The pinned Unity **6000.3.27f1** import/compilation guard exited 0 with no C#
compiler errors and both game/editor assemblies present. Library state was reused;
this was not a clean compilation. All **2077** C#/asmdef/asmref source
files match the active workspace and validation snapshot. Manifest/lock are
unchanged and 25 pinned package versions match. No Unity source change or Plastic
check-in was made in this checkpoint. The source-only snapshot still logs missing
SpeedTree/Crest rendering assets and entitlement messages; its graphics validators
are not claimed as passed.

Two headless Unity TLS sessions passed **56 checks**, including
**8 peer-observed moves**, **4 cross-core warps**, **1 private creation** and
**2 private-flow warps**. Fresh server logs prove that the moving account
entered private instance **410000** and subsequently re-entered public map 41.
All **3 owned game processes** emitted ECS-only bootstrap proof.
The checks read only newly appended log bytes; they do not reuse old proofs.

All five owned native processes stopped normally without forced termination.
The isolated MariaDB datadir and dedicated fixture account ownership were verified
before clone-only seeding; MariaDB at port 33317 then exited 0. Normal local
services and their database were preserved.

Candidate GameServer SHA-256:
`bccb1c6d21fa152a08995fa4feb92387d5b8f2cf1a4df7d2e05794a49fc0e43f`.
This exact candidate was used for the live flow and paired AI/lifecycle controls.
Database/LoginServer code is unchanged; their retained same-worktree integration
binaries were used in the test package.

Observed login readiness: 1156–1517 ms; peer movement:
14.6–103.2 ms; cross-core warp readiness:
773–1015 ms. These are smoke observations, with no paired
client-latency baseline. Endpoint readiness required pinned TLS and an actual
application byte rather than only a listening socket.

## Performance controls

Parent binaries were copied before editing. The baseline GameServer SHA-256 is
`d123ffa786a532418bbaa7374444175bdf32ee469b5a0f1efc6d5fb63dcd9945`.
Runs were serial, after builds, Unity and the owned native/SQL stack stopped.
Unrelated local services remained running; baseline ran before candidate.
Five samples per group do not establish statistical significance. Raw samples,
min/max, checksums and binary/source hashes remain in the evidence directory.

The lifecycle workload performs 128 clone/validate/drain/retire cycles per sample,
5 timed samples for 16-sector and 256-sector templates. All **10 paired rows**
match operation counts/checksums. Parent uses native facades; candidate exercises
the production ECS-only factory. Both validate geometry, shared terrain, topology
and map/sector balance. Validation now reads ECS handles/components directly;
the instruction stream is not identical. No players/network/content scripts run.

Medians in ms/cycle; positive change means slower:

| Template | Before | After | Change |
|---|---:|---:|---:|
| 16_sectors | 0.0540 | 0.0380 | -29.57% |
| 256_sectors | 0.8101 | 0.4856 | -40.05% |

The dense workload ran 5 samples × 16 rounds per case per binary. All **30
paired rows** match candidates, hits, recipients and checksums. Candidate uses
an ECS-only map fixture; map preparation/retirement is outside the timing loops.
The query/visibility workload and position-only reference are retained. The source
normalization proof records this factory/accessor change explicitly. A round runs
one query/action per actor with recording gameplay leaves. There is no damage,
socket traffic, rendered scene or complete server tick.

Medians in ms/round; positive change means slower:

| Layout | Actors | Candidate scan before → after | Change | Visibility before → after | Change |
|---|---:|---:|---:|---:|---:|
| one_cell | 100 | 0.4942 → 0.5109 | +3.38% | 0.5622 → 0.5462 | -2.86% |
| one_cell | 200 | 1.9974 → 2.0763 | +3.95% | 1.8885 → 1.9688 | +4.25% |
| one_cell | 400 | 8.4427 → 8.6216 | +2.12% | 7.2751 → 7.3861 | +1.52% |
| eight_sectors | 100 | 0.3368 → 0.3521 | +4.53% | 0.3532 → 0.3354 | -5.03% |
| eight_sectors | 200 | 1.3469 → 1.3827 | +2.65% | 1.1689 → 1.2268 | +4.96% |
| eight_sectors | 400 | 5.6902 → 5.7564 | +1.16% | 4.5241 → 4.5450 | +0.46% |

Order-dependent spatial deltas warranted another 30 matching rows with candidate
before baseline, then an adjacent baseline/candidate/candidate/baseline control
with 60 matching rows (10 samples per group/binary). All results are retained.
The following table reports both controls rather than selecting one timing:

| Layout | Actors | Reverse scan | Reverse visibility | ABBA scan | ABBA visibility |
|---|---:|---:|---:|---:|---:|
| one_cell | 100 | -1.43% | +13.12% | -2.51% | +3.47% |
| one_cell | 200 | -1.18% | +11.56% | -3.24% | +3.47% |
| one_cell | 400 | -3.71% | +7.12% | -1.06% | +3.45% |
| eight_sectors | 100 | -1.37% | +12.09% | +0.23% | +2.87% |
| eight_sectors | 200 | -1.58% | +9.14% | -0.02% | +1.41% |
| eight_sectors | 400 | -1.08% | +5.69% | -2.37% | +3.10% |

Some visibility controls are slower; these runs do not establish unchanged or
improved spatial throughput. Binary/allocator layout and uncontrolled background
load were not isolated. A dedicated visibility/scan profile remains necessary
before attributing these deltas to a particular cause or making a capacity claim.

The AI workload ran 4 scenarios × 6 modes × 5 samples per binary. All **120
paired rows** match checksums, calls, visits, hits, fallbacks and actual worker
decisions. Candidate uses an ECS-only world and inserts fixture actors through
ECS membership. The acquisition/deadline/worker algorithms are retained.
Representative median total phase times follow (ms for the harness run, not a
server tick). All 24 groups are recorded in `benchmark.json`; pool counts below
are requested counts, with adaptive fallback enabled.

| Scenario | Mode | Before | After | Change |
|---|---|---:|---:|---:|
| burst_dense | queue_native | 510.2480 | 516.0980 | +1.15% |
| burst_dense | queue_pool, 2 | 15.4698 | 15.5943 | +0.80% |
| mixed_dense | queue_native | 1062.7500 | 1075.4700 | +1.20% |
| mixed_dense | queue_pool, 2 | 152.6730 | 152.7550 | +0.05% |
| mixed_sparse | queue_native | 148.7260 | 153.0630 | +2.92% |
| mixed_sparse | queue_pool, 2 | 149.5570 | 152.6720 | +2.08% |
| sleeping | queue_native | 0.0014 | 0.0014 | +0.00% |
| sleeping | queue_pool, 2 | 0.0013 | 0.0013 | +0.00% |

These are lifecycle/spatial/AI observations, not a whole-server speedup or a PvP
capacity claim. Full tick, network fan-out and crowd combat need a separate load
profile. The inherited adaptive worker thresholds and owner-thread world mutation
remain unchanged.

## Scope and remaining gates

All normal gameplay map operations use ECS state/services. Remaining native
facades belong to offline diagnostic fixtures and optional attachment tests.
LZO/TGA/JSON platform I/O is retained; file formats and SQL schemas are unchanged.
Quest/Lua timer payloads and content routing indices are not converted wholesale
to generation-bearing protocol fields in this change.

CH process consolidation, map-to-host network routing replacement, dynamic zone
split/merge and parallel world mutation remain the later architecture work agreed
in `channel_zone_runtime_direction.md`. World mutation stays on the owner thread;
workers consume immutable AI snapshots through the existing scheduler/pool.

Actual rendered play, complete wedding/guild-war/caravan/raid/dungeon content
playthroughs, crowd combat/socket capacity and VPS profiling remain untested.
The source-only Unity snapshot omits rendering assets; its graphics validators
are not a pass criterion for this network/backend check. The test package and
cloned SQL instance are stopped after the run. Normal local server processes,
their database and the primary server workspace are preserved.

Evidence: `E:/AurigaBuilds/map-world-ecs-20261201` (build/native/ASAN logs, Unity
source/compile/network proof, owned stack records, paired samples and hashes).
