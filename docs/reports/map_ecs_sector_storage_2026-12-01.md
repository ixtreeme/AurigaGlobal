# ECS sector storage checkpoint – 2026-12-01

Branch: `map-system-to-ecs`. Parent checkpoint: `bf660da4`.
Status: sector storage/query checkpoint validated natively; not deployed.

## Implemented

- Published sector members, neighborhoods, player-activation counters, terrain references
  and close/destroy state now live in separate EnTT components. The `SECTREE` facade
  borrows component pointers; its temporary construction storage is discarded after
  publication. Terrain retains shared copy-on-write semantics.
- Stable in-place component deletion prevents retirement of another map from moving
  live component values out from underneath those facade pointers. Tests pin all five
  component addresses through 512 unrelated map create/destroy cycles.
- Membership, neighborhood and activation revisions support value-only sector projections.
  Their parent map generation and phase are validated before use; live-registry access
  from a worker is rejected.
- Actor `SectorPlacement` and callback-bearing membership snapshots include the full
  owning sector generation. Retired-map callbacks cannot visit an actor reinserted into
  a replacement sector, including the simulated native-address-reuse case.
- Shared AI capture walks the ECS-backed members read-only. It preserves native ordering
  while eliminating the temporary callback snapshot and per-candidate membership lookup
  from capture. The actual worker algorithms and deadline scheduler are unchanged.

## Retained behavior

16 production files covering asynchronous transport, AI deadlines, adaptive workers,
configuration and character scheduling match checkpoint 1 after line-ending normalization.
Only the AI read-model producer changed in `ecs/ai`; worker input/output, worker gates,
gameplay waits and heartbeat/movement ordering are retained. The independent sector
world remains separate from the character registry.

## Verification actually run

- Full MSVC Release GameServer build plus the affected native test executables.
- **23/23 CTest suites passed:** server_config, map_runtime, map_runtime_native,
  ai_search_batch, ai_due_queue, ai_search_native, ai_runtime_native, quest_runtime,
  wedding_lifecycle, peer_session_writes, marriage_lifecycle, party_lifecycle,
  dungeon_lifecycle, spatial_lifecycle, sectree_attribute_sharing, building_lifecycle,
  entity_network_dispatch, combat_state, ai_state, character_manager, gm_commands,
  affect_lifecycle, point_calculation.
- **66,556 AddressSanitizer checks** in the standalone map/sector runtime suite,
  including pinned component lifetime, index/generation reuse, projection revisions,
  callback-time lookup and rejected worker-thread registry access.
- Real GameServer map CLI: 130 private-map clone/destroy cycles, published neighbor
  handles, actual ECS actor membership, cross-sector player transfer, activation and
  deactivation, direct component removal, callback-time lookup, reentrant destruction,
  stale-generation dispatch rejection, terrain sharing/COW and base-map survival.
  A counted player detach observer also destroys its entire private map; removal
  validates the captured handle before touching activation state after the callback.
- Unity **6000.3.27f1**, active `/main` workspace (changeset 252): the existing compiled
  client initial-stream validator passed **21 checks** over 25 desired areas. Validator
  source and the loaded runtime/editor assemblies were fingerprinted. No Unity source
  changed and a fresh script compilation was not requested.

The initial compile guard caught that MSVC unordered_map aggregate moves may allocate.
Publication now swaps the containers directly, with noexcept checks, before discarding
staging. Isolated test seams were updated for the generation-bearing API and runtime
link dependency. All server fixtures now receive the runtime dependency needed by
the header-side sector resolver. A strengthened terrain fixture initially used cell coordinates as world
coordinates; the fixture was corrected and the full selection then passed. The added point-calculation check also exposed an
old expectation that a precision-aware attack-speed limit was integral. Its fixture
now checks integer display 113 separately from precise/limited 112.5; the production
PointSystem source/header match checkpoint 1 unchanged.
Earlier logs are preserved.

## Paired performance measurement

Intel Core i7-10700K (8 cores / 16 threads), Windows 11, Release builds. The previous
checkpoint binary was copied with its DLLs before rebuilding; its hash was verified:

- Baseline commit: `bf660da487cc9a14dd589b4183c3f2297fe7fb76`.
- Baseline SHA-256: `fb562ebd2fb0d9aed4b4c32811dc02138fed7ae0eb96e4b1bc3bf83ac32b4744`.
- New SHA-256: `fe3af322822e312600ab2aee5b1f5a2737007c2dbd25fed2e1795bce992054d4`.

Workload: existing `--benchmark-ai-runtime`, 4 scenarios × 6 execution modes × 5
measured samples, with warmup and a serial reference. Runs were serial, after builds
finished, with the local services still running. In **120/120 paired blocks**, target
and deadline checksums, calls, visits, hits/fallbacks and actual worker counts matched.

These numbers cover the **AI acquisition/deadline phase**, not complete server ticks,
network latency or Unity gameplay. Default scheduler/batching enabled, worker setting 2:

| Workload | Frames per block | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|---:|
| Waiting NPCs | 64 | 0.0013 [0.0012–0.0018] | 0.0012 [0.0012–0.0013] | -7.69% |
| Sparse acquisition | 64 | 173.4870 [171.8630–181.1190] | 178.4600 [175.1500–187.4220] | +2.87% |
| Dense acquisition | 64 | 167.4790 [163.8230–168.4160] | 150.5850 [149.4990–156.0540] | -10.09% |
| Simultaneous acquisition | 4 | 15.9664 [15.5533–16.5351] | 15.8283 [15.3178–16.3316] | -0.86% |

The tiny waiting-case differences are at timer-scale resolution. Sparse acquisition
remains native; its final median changed +2.87%. Dense shared
acquisition changed -10.09%; it still runs serial selection under the
adaptive worker threshold. The simultaneous burst actually used two workers and
changed -0.86%. These results do not establish an equivalent
whole-server speedup.

The dense **queue_native** control, with shared batching disabled, changed
+3.24% / +3.37% in the two dense scenarios. This remains a cost to track when changing the
callback-safe query representation or fallback policies; it is not hidden in the
default-path table. All modes and raw samples are retained in benchmark.json/logs.

## Remaining integration and migration

This binary has not replaced the running local services. Fresh Unity compilation,
live login/movement/warp/dungeon flow against this candidate, VPS load tests and full
server profiling have not run. Passing the existing loaded-client validator is not
a substitute for that integration. No packet layout or database schema changed here.

The next map checkpoint is the settings, region/spawn and atlas metadata still behind
native adapters. CH process consolidation, dynamic zone ownership and parallel world
mutation remain later work, as described in [the migration ADR](../adr/map_system_ecs_migration.md).
The full map migration and a completed playable release are not claimed.

## Evidence

Local evidence: `E:/AurigaBuilds/sector-ecs-20261201`.

- `baseline-bin/`, `baseline.json`: preserved first-checkpoint executable and DLLs.
- `build.log`, `build-complete.log`, `build-final.log`: initial diagnostic builds.
- `build-detach-guard.log`, `build-final-tests.log`: final successful build logs.
- `tests-first.log`: corrected fixture failure; `tests.log`: final 23/23 pass.
- `tests-point-precision-expectation.log`: corrected old precision expectation.
- `unchanged-point-runtime.json`: byte-equivalent point runtime source/header proof.
- `asan-map.log`: final standalone sanitizer pass.
- `benchmark.json`, `benchmark-baseline.log`, `benchmark-map_ecs.log`: final paired run.
- `before-detach-guard-*`: earlier successful comparison before the callback guard.
- `unity-initial-stream.json`, `unity-validation.json`: loaded-client validation proof.
- `inherited-code-check.json`: preserved scheduler/worker/transport/config proof.
- `build.cmd`, `asan-map.cmd`, `verify.py`, `benchmark.py`: exact local commands.
