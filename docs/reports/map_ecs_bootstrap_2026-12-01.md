# ECS bootstrap and ownership checkpoint – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `609ab20fdf840b0bc293cf775085b184c2db2dd8`.
Status: architecture checkpoint implemented and verified; not deployed. A separate
terrain-copy allocation/performance concern remains documented below.

## Resulting ownership

`ecs/map/MapBootstrap` creates grid coverage, one-ring topology, private clones and
publication inputs from geometry and ECS sector identities/pages. Geometry and all
clone pages are captured before allocation adapters run. Source replacement or a
competing target publication rejects the in-flight clone without overwriting the
winner or advancing the failed clone's private cursor. Source edits detach from
the captured point-in-time terrain input. The existing irregular/asymmetric edge
footprint, unsigned negative-edge lookup, neighbor order and pointer-hash activation
order are preserved. Fixing those historical coverage rules is outside this change.

The template map's private index cursor is now an ECS component. Existing capacity
policy and optional recycling remain at the gameplay adapter. Cursor advancement
follows successful publication; the native cursor table is gone.

Each published map entity owns a `MapAllocation` lease containing its map facade,
sector facades and passive deleters. This is the allocation ownership list, not a
second spatial index; publication validates it against the ECS binding list and
moves it into the registry transaction. Partial allocations unwind on failure.
Owned production maps cannot retire while members remain. Low-level unowned
publication remains available to pure identity/query fixtures.

`world/MapNativeAdapter` supplies only new/delete and binding leaves. Deleters must
not access gameplay or the registry; their context must outlive the leases. The
production adapter uses no context. Published sectors bind in-place ECS rows without
allocating native staging components. `SECTREE_MAP` has no native sector index,
geometry staging, copy constructor, Add or Build API. Its remaining methods are
borrowed views and ECS delegates. Standalone sector staging remains for attribute
construction/tests. The unbound map collection envelope remains for isolated
service doubles; production unpublished map views enumerate no sectors.

Normal removal drains gameplay through ECS, then retires the lease. Native map and
published-sector destructors are passive. Public map allocations are also released
when the runtime shuts down, after character services are gone; this replaces the
previous process-lifetime native leak policy. The spatial fixture now uses the
production bootstrap, native allocator/binder and map-view implementation.

File boot creates complete topology before terrain/regen loading. A failed terrain
load now retires its instance rather than leaving a partly initialized map. Public
catalog definitions remain available. File/JSON/decompression, regen and mission
calls remain platform/gameplay adapters. No packet, SQL, compression, tick or worker
configuration changed. Fifteen inherited transport/scheduler/worker/configuration
production files match the parent unchanged.

## Verification actually run

- Full MSVC Release GameServer and affected test executables built successfully.
- **32/32 CTest suites passed:** previous 30 plus `map_bootstrap` and
  `map_bootstrap_native`; includes map/catalog/query/membership/terrain, AI/worker,
  transport/configuration, movement/visibility, character/combat, quests, dungeon,
  wedding/marriage, building and party regressions.
- **885 bootstrap AddressSanitizer checks** passed. Fake adapters allocate objects
  that are deliberately not SECTREE/SECTREE_MAP instances. Tests cover each partial
  allocation failure, throwing/null/duplicate adapters, exact ownership release,
  captured geometry/pages, same-index source replacement, competing publication,
  capacity/recycling, 256 reuse cycles, owner/read-scope rejection and refusal to
  free owned maps before draining members. Final two-file changes were recompiled
  and linked with the already sanitized runtime objects, then rerun.
- Native bootstrap CLI passed **8 alternating failed/valid boot cycles**: malformed
  terrain rollback, private cursor isolation and passive public-map shutdown after
  character services were destroyed. Existing map CLI passed **131 clone/destroy
  cycles** with generation/reentrancy, real LZO terrain loading and page isolation.
- Published spatial lifecycle passed **58,545 checks** through the production
  bootstrap. A native fixture is no longer a second map-construction algorithm.
- Lifecycle **10/10** and terrain **30/30** paired blocks matched checksums and
  operation counts. AI **120/120** paired blocks matched target/deadline checksums,
  calls, visits, hits/fallbacks and actual worker counts.
- Unity **6000.3.27f1**, active `AurigaUnity-20261103` workspace: atlas controls
  passed; initial streaming passed **19 checks / 25 areas**; native encoder output
  passed **11 production Unity codec/state checks**. Import/compilation-error guard
  completed. Relevant client sources and runtime/Editor assembly fingerprints stayed
  identical. Assemblies were **reused, not freshly compiled**. No Unity check-in.

The first compile identified isolated fixture dependencies on the removed native
index/copy API. Two dungeon/wedding service doubles also initially dereferenced
missing zero geometry after staging was removed. Their fake constructors now supply
that geometry explicitly; production bootstrap/map logic was not replaced by a
fallback. Failed logs remain under `before-fixture-geometry-*`; final 32/32 passed.

## Paired map lifecycle measurement

Intel Core i7-10700K, Windows 11, Release builds. Before production edits, the common
`MapLifecycleBenchmark.inc` and its opt-in call were compiled against the unchanged
parent production code and the executable/DLLs preserved. The fixture patch and
parent commit identify the baseline. The common include is byte-identical in both
builds, SHA-256 `2629be02d02dab75d47c8e7b960e60c7424ecd3bc2972a5dd03d1512d65120f4`.

Two source maps contain 16 and 256 sectors, with shared uniform water pages. Each
has a warmup and five samples of **128 clone/validate/retire operations**. The
harness checks geometry, topology, page sharing and restored map/sector counts.
Actors are empty; there is no SQL, network or whole tick. Both targets ran
sequentially after compilation/sanitizers while three unchanged local servers
remained running. All executable hashes and raw samples are retained.

| Source size | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|
| 16_sectors | 7.7071 [7.6431–7.8744] | 6.8856 [6.6686–9.8685] | -10.66% |
| 256_sectors | 123.5370 [115.5590–126.7420] | 105.2450 [100.6190–105.8570] | -14.81% |

The 256-sector ranges did not overlap: about **15% less time**, or roughly
0.965 → 0.822 ms per clone/retire operation. The 16-sector median improved about
11%, but its candidate range overlapped/exceeded the baseline; it is not a stable
latency guarantee. These figures do not establish whole-server throughput gains.

## Terrain regression audit — unresolved allocation cost

The prior byte-identical terrain harness was also run, SHA-256 `33da38a63f31d0ffe0957adbe41a1f46c5092c67b54e4c0261ce1d64e850e18f`.
The baseline spatial executable was preserved before any production edits. It
compares the prior map fixture with the new production-bootstrap fixture. Five
samples use 1,000,000 read/edit iterations, or 256 standalone clone/first-write/read
iterations. The first paired run is the primary result; repetitions are retained.

| Workload | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|
| read_uniform | 5.6230 [5.4231–9.5971] | 5.3075 [5.2723–5.8717] | -5.61% |
| read_byte | 11.2387 [11.2001–11.4254] | 11.2970 [11.1122–11.9659] | +0.52% |
| read_word | 10.9937 [10.9234–11.3879] | 11.0153 [10.9550–11.0945] | +0.20% |
| read_dword | 11.3025 [11.2322–11.4434] | 11.4627 [11.3359–11.5473] | +1.42% |
| write_local | 23.1317 [23.1017–23.4733] | 23.4243 [23.2737–24.3995] | +1.26% |
| clone_detach | 2.3230 [0.4350–2.7469] | 6.3568 [3.5064–6.6318] | +173.65% |

Frequent reads and the local edit workload remain close to the parent in this run;
the ranges overlap. **The standalone clone/detach stress case regressed**:
2.3230 → 6.3568 ms for 256 iterations, **+173.65%** (about 9.1 → 24.8 microseconds
per iteration). Two repetitions again showed roughly **+160% and +169%**. This is
not hidden or treated as a speedup. Production private-map creation no longer uses
the standalone native CloneAttribute/staging path, but the result is still a
performance concern before claiming preservation of every prior terrain gain.

The terrain service implementation itself is unchanged in this checkpoint. A
separate current-kernel diagnostic compared page copy/edit/release with raw vector
copies and recorded Windows process page faults. The same kernel executable varied
from **0.3292 to 6.9917 ms** per 256 copies, with **0 to 4,132 page faults**. Raw
vector copies also changed with page-fault counts. This supports an allocation/page
residency sensitivity; it does **not** isolate the full cause of the difference
between the two spatial executables. `ProfileTerrain.cpp`, commands and logs are
preserved. Allocator behavior and published-map first-write latency need separate
profiling on the target VPS before deployment; no speculative page pool was added.

## AI regression measurement

Baseline instrumented GameServer SHA-256: `34ea9bada936056a5f61a5d96176d3e3830500c8337bae812ebe0cee1e0b3e87`.
Final GameServer SHA-256: `43aad20f8059f7cfd856a7a15948072ee8b8badb007fc31ca060c4b1eef615d8`.

Existing acquisition/deadline matrix: 4 scenarios × 6 execution modes × 5 samples,
with warmup and serial reference. Default queue/pool path, configured workers 2:

| Workload | Before median ms | After median ms | Change |
|---|---:|---:|---:|
| sleeping | 0.0013 | 0.0013 | +0.00% |
| mixed_sparse | 148.6070 | 149.0850 | +0.32% |
| mixed_dense | 152.8690 | 155.6970 | +1.85% |
| burst_dense | 15.4773 | 15.5217 | +0.29% |

All default-path ranges overlapped; no AI speedup/regression is established by this run. Mixed dense retained serial selection; burst used two workers.
All control modes and raw samples are retained. The AI algorithm, deadlines,
thresholds and tick cadence were not modified.

## Delivery boundary and evidence

No local running server was replaced/restarted. Fresh Unity compilation, live
candidate login/movement/warp/dungeon flows, nonempty file-regen startup, raw raid
terrain loading, VPS load tests and full-server profiling remain untested. This is
an architecture checkpoint, not a completed playable release. The next architecture
checkpoint is zone ownership/transfer barriers; dynamic split/merge and CH process
consolidation remain deferred.

Evidence root: `E:/AurigaBuilds/map-bootstrap-20261201`: baseline binaries/fixture
patch, build logs, `tests.log`, `ctest-details.log`, `asan-final.log`,
`asan-delivery.log`, `lifecycle-benchmark.json`, `terrain-benchmark.json`,
`first-*` / `repeat0-*` / `repeat1-*`, profiling source/logs, `benchmark.json`,
`inherited-code-check.json`, Unity proofs/fingerprints, `wire-fixtures/` and exact
build/verification/benchmark scripts. `delivery.json` records the final local
commit and source/binary fingerprints.

See [the migration ADR](../adr/map_system_ecs_migration.md).
