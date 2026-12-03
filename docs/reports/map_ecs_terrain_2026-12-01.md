# ECS terrain and map draining checkpoint – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `693e7843029a6d38b119e766c5bb26c642de2af5`.
Status: implemented and verified as an architecture checkpoint; not deployed.

## Resulting behavior

`ecs/map/SectorTerrain` replaces `CAttribute` in the map ECS state, native terrain
loading and private-map clones. A fixed 128x128 `TerrainPage` stores uniform,
byte, word or dword cells. Payload sizes are 4 bytes, 16 KiB, 32 KiB and 64 KiB,
excluding object/allocation overhead. Page edits preserve all 32 attribute bits,
promote storage when needed, and clear individual flags from uniform pages.
The old implementation could truncate later writes to a compressed byte/word
page and skip removal from a uniform page. Upper-bound cell indices (128) and
negative world coordinates are rejected rather than accessing outside the grid.

Clones and `TerrainSnapshot` share pages. A real write detaches while another
instance or snapshot retains the page; no-op writes/removals do not detach or
advance the revision. Detachment copies the encoded vector rather than rebuilding
all cells with individual native `Set` calls. Const snapshots survive retirement
and are readable on workers. Live registry resolution/mutation stays on the owner.
`Current` covers terrain content/lifetime; future command application must also
check map/zone phase.

Native attribute methods call the ECS implementation. Their existing owner-only
facade borrow remains valid for exactly the facade's lifetime: components use
in-place deletion and terrain operations emit no callbacks. Native hot reads and
writes reuse that borrowed ECS row. Handle-based service access always validates
world/entity generations. Coordinate queries retain an epoch-keyed sector handle,
revalidate it even on a hit, and never cache a native sector address. Collision
and flag helpers enter the ECS service directly.

The native LZO loader binds decoded cells to pages and now checks header reads,
compressed lengths, payload reads and decompressor status before binding. Terrain
image export reads const ECS page rows. Compression formats, packet layouts and
SQL schemas are unchanged.

`ecs/map/MapLifecycle` drains a saved list of sector generations. `BeginDrain`
closes every sector before the first gameplay callback. Published map phase comes
from ECS instead of a duplicate facade flag. Lookups survive through callbacks;
recursive drain calls do not emit effects again. Native map draining delegates to
the service. Native allocation/deletion, construction staging, topology bootstrap
and platform file/decompression adapters remain for the next ownership checkpoint.
The existing process-lifetime base-map shutdown policy is retained.

Fifteen transport/scheduler/worker/configuration production files match the parent.
No tick cadence, worker threshold, deadline, movement-before-AI rule or world-writer
thread was changed. CH process consolidation and dynamic zone management remain
separate checkpoints.

## Checks actually run

- Full MSVC Release GameServer build and affected native test executables passed.
- **30/30 CTest suites passed:** previous 28 plus `sector_terrain` and
  `sector_terrain_native`; map, membership/query, spatial, movement, visibility,
  AI/deadline/worker, transport/configuration, character, combat, quest, building,
  dungeon, wedding/marriage and party regressions are included.
- **86,653 terrain/drain AddressSanitizer checks** passed. Coverage includes all
  encodings, width promotion, bounds, uniform removal, no-op writes, clone and
  immutable-snapshot isolation, stale/cross-world handles, coordinate-cache reuse,
  read-scope/worker rejection, randomized edits and concurrent snapshot reads while
  the owner writes and retires a map. The final dispatch-only edit was recompiled
  and linked against the already sanitized test/runtime objects, then rerun.
- Native map CLI passed **131 clone/destroy cycles**, reentrant/generation checks,
  all-sector closure before callbacks, rejected draining terrain edits and page
  snapshot/high-bit checks. It also wrote and loaded real LZO pages for all four
  encodings and rejected an excessive compressed length without changing terrain.
- Published spatial lifecycle suite passed **58,545 checks** through the ECS path.
- Paired terrain benchmark: **30/30 blocks** matched operations and checksums.
- AI regression benchmark: **120/120 blocks** matched target/deadline checksums,
  calls, visits, hits/fallbacks and actual worker counts.
- Unity **6000.3.27f1**, active `AurigaUnity-20261103` workspace: atlas controls
  passed; initial streaming passed **19 checks** over 25 areas; native atlas encoder
  fixtures passed **11 checks** through the production Unity codec/state validator.
  The existing Editor import/compilation-error guard completed. No client source
  changed; source and runtime/Editor assembly fingerprints remained identical.
  Assemblies were **reused, not freshly compiled**. No Unity check-in was made.

## Paired terrain measurement

Intel Core i7-10700K, Windows 11, Release builds. Baseline production code is the
unchanged parent commit. Before any production edits, only the common benchmark
include and CLI switch were added to its existing spatial test fixture, built,
and its executable/DLLs preserved. `baseline.json` records production fingerprints;
`baseline-source.patch` records fixture instrumentation. The common include is
byte-identical in both builds: SHA-256 `33da38a63f31d0ffe0957adbe41a1f46c5092c67b54e4c0261ce1d64e850e18f`.

The harness uses published native sector reads/writes and standalone private
clones with recording AI/visibility leaves. Each scenario has a warmup and five
samples. Reads and local edits perform **1,000,000 iterations per sample**; a local
edit iteration sets, removes and reads one cell. Clone detachment performs **256
clone/first-write/read iterations** against a shared dword page. There is no
networking, SQL, whole tick or Unity timing in this measurement. Final baseline
and candidate ran sequentially after compilation/sanitizers, with local services
still running. Both executable hashes and raw samples are retained.

| Workload | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|
| Uniform page read | 7.1368 [7.0856–7.1623] | 5.5530 [5.5426–5.5769] | -22.19% |
| Byte page read | 11.4723 [11.4152–11.5096] | 11.1754 [11.0935–11.1982] | -2.59% |
| Word page read | 12.3552 [12.0403–12.4790] | 10.9904 [10.9197–11.1681] | -11.05% |
| Dword page read | 12.2232 [12.1475–13.1701] | 11.2133 [11.1333–11.3658] | -8.26% |
| Set, remove and read a private cell | 36.8123 [36.2055–46.3232] | 24.0619 [23.5652–24.3128] | -34.64% |
| Clone, first write and read | 41.3436 [38.6261–43.2225] | 2.8746 [2.4409–6.9365] | -93.05% |

All final ranges were disjoint in this run. Clone detachment saved about **93%**,
uniform reads **22%**, other encoded reads **3–11%**, and the local edit workload
**35%**. The clone samples varied from 2.44 to 6.94 ms, so the median alone should
not be treated as a latency bound. These are bounded-operation measurements,
not full-server throughput or player-latency gains.

The first functionally correct implementation had substantial read/write overhead
from repeated registry projection. Measurements are preserved under
`before-borrow-optimization-*`. Reusing the existing facade component borrow,
reading uniform pages before coordinate conversion, editing a private typed cell
once and removing a redundant representation/bounds dispatch resolved the measured
regressions. Intermediate measurements remain under `before-cell-optimization-*`
and `before-dispatch-optimization-*`; failed performance approaches are not hidden.

## AI regression measurement

Baseline GameServer SHA-256: `697232a287001df4b36533ca1811e5ad6f0c7aabd33421c3f34b102c7340af5b`.
Final GameServer SHA-256: `dfc6973f1c857f70d2f25d45063057519d18b18f2e09b072d0cafdf27f789439`.

Existing `--benchmark-ai-runtime`: 4 scenarios × 6 execution modes × 5 samples,
with warmup and serial reference. The unchanged fixture deliberately has empty
terrain because target acquisition does not read it; the new compressed-terrain
loader checks run only in the separate map-runtime CLI. Default queue/pool path,
configured workers 2:

| Workload | Before median ms | After median ms | Change |
|---|---:|---:|---:|
| sleeping | 0.0015 | 0.0013 | -13.33% |
| mixed_sparse | 154.3230 | 149.7860 | -2.94% |
| mixed_dense | 153.4540 | 155.6990 | +1.46% |
| burst_dense | 15.1305 | 15.4714 | +2.25% |

All default-path ranges overlapped. There is no demonstrated AI regression or gain
from this run; notably the microsecond-scale sleeping figures should not be judged
by their percentage change. Mixed dense still selected serial execution; burst
actually used two workers. All control modes and raw samples are retained.

## Compression question

In this code, LZO decompression happens in `SECTREE_MANAGER::LoadAttribute` during
map loading. Movement/collision reads decoded pages; private clones share those
pages without decompressing them again. Switching LZO to LZ4 would therefore need
its own map-load/I/O measurement and would not remove work from the current tick
or cell-query path. The [official LZ4 project](https://github.com/lz4/lz4) documents
fast decompression, but its benchmarks do not establish a gain on Auriga maps.
LZO, LZ4 and JSON were **not** compared here. JSON as an authoring source compiled
to a versioned binary runtime format is a recommendation, not an implemented or
user-approved format migration. No compression change was made.

## Delivery boundary and evidence

No running local server was replaced/restarted. Live Unity login, movement, warp
and dungeon flow against this candidate, VPS checks, raw raid-grid loading and
full-server profiling remain untested. This is not a completed playable release.
Native facade/bootstrap ownership remains before the later zone/CH checkpoints.

Evidence root: `E:/AurigaBuilds/sector-terrain-20261201`. Includes baseline binaries,
production fingerprints and fixture patch, exact common harness hash, build logs,
`tests.log`, `ctest-details.log`, `asan-delivery.log`, `asan-dispatch.log`, paired
`terrain-benchmark.json` and raw logs, `benchmark.json` and AI logs,
`inherited-code-check.json`, Unity proofs/fingerprints, `wire-fixtures/` and the
build, sanitizer, verification and benchmark scripts. `delivery.json` records the
final local commit and binary/source fingerprints.

See [the migration ADR](../adr/map_system_ecs_migration.md).
