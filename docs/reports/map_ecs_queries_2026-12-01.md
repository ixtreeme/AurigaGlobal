# ECS sector query checkpoint – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `3296d3640862d82474654199868f8d52cc47e840`.
Status: query migration validated; not deployed. The full map ECS migration remains in progress.

## Behavior moved

`ecs/map/SectorQueries` implements neighborhood snapshots, read-only neighborhood
walks, map-wide enumeration and callback-time membership validation. It reads map
components and actor placement directly. Saved member records are 16-byte values
containing actor, sector and world generations; they do not contain native addresses.
The pure test deliberately poisons native facade caches to verify that independence.

The common one-ring capture removes the old visited-set/frontier allocations and
reserves one flat member vector. Callback iteration borrows the current sector's
stable member component and resolves it again after a spatial/lifetime epoch change,
before dereferencing that cache. Actor generation, owning sector and actual membership
are checked for every callback. A callback can move/destroy actors, retire the map or
replace its index/address; subsequent old records are rejected.

The read-only path preserves the same member order without copying. It excludes
duplicate, stale, cross-world and cross-map neighbor handles. Runtime mutation and
native membership/clone entry points enforce a read scope in Release too. Native
insertion and clone creation reject forbidden operations before preparing actor
components or allocating a clone. Visitor exceptions release the scope.

AI acquisition now groups by ECS sector generation and stores generation-based
owner-side group identities. Combat/spatial callbacks, visibility, range broadcasts
and whole-map facade enumeration use the ECS queries. The production `SECTREE` has
no separate neighborhood-walk algorithm left. Construction sectors return empty
queries and cannot accept actors. Older signatures and `FCollectEntity` remain
compatibility envelopes; published envelopes contain ECS records. The raw-address
entry form remains for isolated doubles and the stale-generation compatibility probe.

## What remains native

Membership insertion/removal, player activation, terrain behavior, bootstrap and
native facade lifetime still need migration. This checkpoint does not parallelize
world mutation or implement zone split/merge, dynamic zone ownership or consolidated
CH processes. The inherited tick, transport, deadline queue, waits, worker algorithm,
worker inputs, thresholds and movement-before-AI ordering are preserved. Fifteen
production files match the parent directly; only the AI capture/identity producer
changed in `ecs/ai`, while `AISearchBatch` and `AIRuntime` remain unchanged.

## Verification actually run

- Full MSVC Release GameServer build and affected native test executables.
- **26/26 CTest suites passed**: the prior 25 suites plus `sector_queries`. Includes
  native map/AI, published spatial lifecycle, visibility, network dispatch, combat,
  quest, dungeon, wedding/marriage, building, scheduler, config and transport tests.
- **2,068 query and 67,069 runtime AddressSanitizer checks** passed. Query tests cover
  deterministic ring order, duplicate/cyclic/stale/foreign neighbors, map isolation,
  actor reuse, callback-time movement and retirement, owner-thread checks and read-scope
  cleanup. They replace the same map index/native address from the first callback
  **512 times**, reinserting the same actors under new sector generations.
- Spatial lifecycle tests passed **58,545 checks**. Their fixture now publishes its
  grids into the actual ECS runtime before spawning actors. Movement, range/broadcast
  ordering, visibility, packet callbacks and despawn use the published query path.
  Standalone terrain-sharing fixtures remain supported for attribute bootstrap tests.
- Native map CLI passed its 130 clone/destroy cycles and earlier activation, terrain
  COW and reentrant/generation checks. Added assertions verify that published snapshots
  contain no native-address rows, retired queries dispatch no callbacks, and read-only
  visitors cannot prepare membership or leak a private-map construction.
- Unity **6000.3.27f1**, active `/main` workspace (changeset 252): atlas-controls
  validation passed, initial streaming passed **19 checks** over 25 areas, and the
  native encoder's actual atlas fixtures passed **11 checks** through the production
  Unity codec/state validator. The Editor import/compilation-error guard completed.
  No client source changed; the runtime and Editor assemblies were reused unchanged,
  rather than freshly compiled. Source/assembly hashes were checked before/after.

The initial fixture compile diagnostics (integer/unsigned initialization and a
shadowed fixture index) were corrected. The final complete regression selection
passed after the old native staging walk was removed. Earlier build and measurement
logs are retained; they are not substituted for the final results below.

## Paired performance measurement

Intel Core i7-10700K, Windows 11, Release builds. The parent executable and its DLLs
were copied before rebuilding. Baseline SHA-256:
`696f502930346ecd58c0de5910d77492f21f50cc2a302801dcb4522a1cc9258c`. Final candidate SHA-256:
`b487a893b2187968f76d35527a96b556ffa083781b670e6331d0b2660903b658`.

Existing `--benchmark-ai-runtime`: 4 scenarios × 6 execution modes × 5 timed samples,
with warmup and a serial reference. Runs were sequential after builds and validators
finished; local services remained running. In **120/120 paired blocks**, checksums,
calls, visits, hits/fallbacks and actual worker counts matched.

These are **AI acquisition/deadline phase** times, not complete server ticks or Unity
latency. Default scheduler/batching enabled, worker setting 2:

| Workload | Frames | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|---:|
| Waiting NPCs | 64 | 0.0012 [0.0012–0.0013] | 0.0016 [0.0013–0.0020] | +33.33% |
| Sparse acquisition | 64 | 177.1860 [175.3570–179.8750] | 153.2180 [147.8280–154.9490] | -13.53% |
| Dense acquisition | 64 | 155.1690 [153.5950–164.0880] | 153.5860 [152.0180–154.0840] | -1.02% |
| Simultaneous acquisition | 4 | 15.4226 [15.3152–15.7760] | 15.3639 [15.2268–15.8670] | -0.38% |

Sparse acquisition uses the native fallback under the adaptive policy; its measured
phase time fell **13.53%**, with non-overlapping ranges. Dense shared acquisition
changed -1.02%, and the two-worker burst -0.38%; their ranges overlap, so those do
not establish a material improvement. Dense shared selection still used zero workers
under its existing threshold; the burst actually used two. Waiting changed by only
**0.0004 ms per 64-frame block**; its +33.33% relative figure is timer-scale and should
not be interpreted as a meaningful whole-server regression.

The batching-disabled `queue_native` controls also improved:

| Workload | Before median ms | After median ms | Change |
|---|---:|---:|---:|
| Sparse acquisition | 173.5130 | 148.5900 | -14.36% |
| Dense acquisition | 1233.1700 | 1061.2000 | -13.95% |
| Simultaneous acquisition | 595.9490 | 514.6250 | -13.65% |

These ranges did not overlap. The earlier approximately 4% dense-control slowdown is
therefore not reproduced by this final query implementation; the new paired dense
controls use roughly 14% less phase time than the parent. This does not imply the
same improvement to total server throughput, network latency or player load time.

An earlier successful comparison before removing the unused native staging walk is
retained as `before-staging-removal-*`; it also matched all 120 blocks. The final
binary/table above are the delivery result. All modes and raw samples are retained.

## Integration limits and evidence

No running local server was replaced or restarted. Live Unity login, movement, warp
and dungeon flow against this candidate, VPS load tests and full-server profiling
have **not** run. Offline Unity validation and native published-world tests are not
a live-flow substitute. This is a query migration checkpoint, not a completed
playable release. No wire or SQL schema changed.

Evidence: `E:/AurigaBuilds/sector-queries-20261201`: `baseline.json`, `baseline-bin/`,
`build-final-queries.log`, `tests.log`, `ctest-details.log`, `asan-queries-final.log`,
`asan-runtime.log`, `benchmark.json`, `benchmark-baseline.log`, `benchmark-map_ecs.log`,
`inherited-code-check.json`, `unity-before.json`, `unity-after.json`, `unity-atlas.json`,
`unity-initial-stream.json`, `wire-fixtures/` and exact local build/verification/
sanitizer/benchmark scripts.

See [the migration ADR](../adr/map_system_ecs_migration.md) for the architecture
boundary and remaining work.
