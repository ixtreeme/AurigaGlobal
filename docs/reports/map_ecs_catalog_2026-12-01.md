# ECS map catalog checkpoint – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `0cf4545232fc9553607672a21aa8e4dbb76ec685`.
Status: metadata migration validated; not deployed; full map ECS migration remains in progress.

## Implemented

The runtime now owns an EnTT catalog for public map definitions (including remote,
unhosted maps), dungeon areas, NPC/boss atlas markers and restart overrides. Native
manager storage and its retired metadata query methods were removed. Gameplay,
quests, routing, login, story, gathering and construction callers now query this
catalog directly. `TMapSetting`, `TMapRegion` and the live native `m_setting` shadow
are gone. Published map facades borrow immutable geometry from the runtime component;
construction staging is discarded at publication.

Catalog definitions and simulated map instances have different lifetimes. Removing
an instance clears metadata indexed by that private-map identity, while public
routing/spawn definitions survive. In-place component deletion keeps another map's
borrowed geometry valid when an earlier map retires. Atlas/area reads do not create
empty records. The registry remains owner-thread-only; workers still receive copies.

Map coordinate units and overlapping-region first-match order are preserved. Restart
overrides remain map-scoped and first-insert-wins, accept zero-z coordinates and
fall back only for an all-zero vector. Partial name lookup now matches prefixes
and rejects missing/empty strings; spawn/base normalization includes private index
10000. Map dimensions and atlas wire sizes are checked for overflow.

Atlas publication now uses a separate encoder reading ECS marker components. The
existing packed five-byte headers, 13-byte NPC rows and 17-byte boss rows remain
unchanged, as do local marker coordinate units and empty-frame behavior. A native
fixture exporter feeds real production-encoder bytes into a new Unity validator.

## Retained scheduling and remaining native behavior

The inherited asynchronous transport, heartbeat, AI deadlines, adaptive worker
selection, waits and movement-before-AI ordering are preserved. Fifteen production
files match the previous checkpoint directly; `char_manager.cpp` also matches after
normalizing only its map-query/geometry call renames. No worker algorithm changed.

This removes the metadata bridges. `SECTREE`/`SECTREE_MAP` behavior, physical terrain
bootstrap and callback-bearing spatial operations still use native facades. Moving
that behavior into ECS services is the next slice. Parallel world mutation, zone
split/merge, dynamic zone ownership and CH process consolidation remain later work.

## Verification actually run

- Full MSVC Release GameServer build and affected test executables.
- **25/25 CTest suites passed**: the prior 23-suite regression selection plus
  `map_catalog` and `map_atlas`. Includes native map/AI, spatial movement, visibility,
  quest, dungeon, wedding/marriage, building, combat, character, config and transport.
- **67,069 runtime and 2,085 catalog AddressSanitizer checks** passed. Tests cover
  stable geometry pointers after earlier-map retirement, 512 instance-metadata
  cleanup cycles, remote definitions, ordered/bounded queries, name matching,
  private spawn normalization, empire recall, restart overrides and worker rejection.
- Real GameServer map CLI passed 130 clone/destroy cycles with the existing callback,
  activation, generation and terrain-COW checks. Added actual JSON metadata loading,
  remote-map spawn/empire recall, dungeon-area conversion, geometry borrowing and
  private atlas/area cleanup checks.
- Native atlas wire suite passed 16 checks, including exact layout/offsets, signed
  coordinates, ordering, empty boss frames and maximum/overflow packet limits.
  Export mode passed 19 checks while writing the three cross-language fixtures.
- Active Unity **6000.3.27f1**, `/main` workspace (changeset 252): a fresh **Editor
  assembly compilation** imported the new validator. Native atlas fixture decoding
  passed **11 checks** through the production Unity codec and NPC state component.
  The existing atlas-controls validator passed; initial streaming passed **19 checks**
  over 25 areas. The runtime assembly was reused unchanged. The production client
  codec and pre-existing pending map-catalog source were fingerprinted unchanged.

The first CTest selection exposed incomplete marriage test data: the deleted recall
stub had accepted every destination, while the real catalog requires its definition.
The fixture now defines wedding template 81 explicitly; the complete selection then
passed. No production marriage workaround was added. The earlier failed test log is
retained alongside the final pass.

## Paired performance measurement

Intel Core i7-10700K, Windows 11, Release builds. Previous checkpoint executable and
DLLs were copied before rebuilding. Baseline SHA-256:
`fe3af322822e312600ab2aee5b1f5a2737007c2dbd25fed2e1795bce992054d4`. Candidate SHA-256:
`696f502930346ecd58c0de5910d77492f21f50cc2a302801dcb4522a1cc9258c`.

Existing `--benchmark-ai-runtime`: 4 scenarios × 6 execution modes × 5 measured
samples, warmup and a serial reference. Runs were sequential after compilation
finished; local services remained running. All **120/120 paired blocks** matched
checksums, calls, visits, hits/fallbacks and actual worker counts.

This measures the **AI acquisition/deadline phase**, not complete ticks, networking
or live Unity latency. Default scheduler/batching enabled, worker setting 2:

| Workload | Frames | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|---:|
| Waiting NPCs | 64 | 0.0013 [0.0012–0.0014] | 0.0013 [0.0012–0.0014] | +0.00% |
| Sparse acquisition | 64 | 173.2620 [170.5880–183.5340] | 174.1070 [172.7890–183.7200] | +0.49% |
| Dense acquisition | 64 | 151.9300 [151.5920–155.9390] | 150.3160 [149.1540–159.7090] | -1.06% |
| Simultaneous acquisition | 4 | 15.4221 [15.1662–16.0196] | 15.2887 [15.1355–15.8488] | -0.86% |

Default-path results are approximately unchanged: sparse +0.49%, dense -1.06%, burst
-0.86%. Their ranges overlap; this metadata migration does not establish a speedup.
The burst actually used two workers; the mixed dense case stayed under the adaptive
parallel threshold and used shared serial selection.

The batching-disabled `queue_native` dense controls were slower: mixed dense
1185.23 → 1231.04 ms (**+3.87%**), burst 577.236 → 600.442 ms (**+4.02%**).
Those ranges did not overlap in this run. This remains a regression to profile on
that fallback/control path; the unchanged default behavior does not erase it. No
whole-server performance claim follows from these measurements. All modes and raw
samples are preserved in `benchmark.json` and both logs.

## Integration limits and evidence

The running three local GameServers still use `D:/AurigaGlobal/Server2-Local/bin`;
they were not replaced or restarted. Login, movement, warp and dungeon flow against
this candidate, VPS tests and full-server profiling have **not** run. The offline
Unity wire/state and streaming checks are not a live-flow substitute. This is a
migration checkpoint, not a completed playable release. No SQL or wire schema changed.

Server evidence: `E:/AurigaBuilds/map-catalog-20261201`:
`baseline.json`, `baseline-bin/`, `build-final.log`, `build-verify.log`,
`build-fixture.log`, `tests-first.log`, `tests.log`, `ctest-details.log`,
`asan-runtime-final.log`, `asan-catalog-final.log`, `benchmark.json`,
`benchmark-baseline.log`, `benchmark-map_ecs.log`, `inherited-code-check.json`,
`unity-before.json`, `unity-after.json`, `unity-atlas.json`,
`unity-initial-stream.json`, `wire-fixtures/` and `wire-fixture-hashes.json`.
Exact local build/sanitizer/verification/benchmark scripts are in that directory.

Unity change: `D:/Auriga-Unity6/SRC/AurigaUnity-20261103/Assets/Metin2/Editor/Metin2MapCatalogWireValidator.cs`
and its generated `.meta`, added in version control on `/main`, not checked in.
The original Unity map-catalog pending change was preserved.

See [the migration ADR](../adr/map_system_ecs_migration.md) for the architecture
boundary and remaining checkpoints.
