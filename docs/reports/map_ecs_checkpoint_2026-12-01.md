# Map ECS checkpoint – 2026-12-01

Branch: `map-system-to-ecs`. Status: first migration checkpoint; not deployed.

## Retained baseline

Commit `77cc6ec7` retains the tested outgoing transport writes, AI deadline scheduler,
adaptive shared target search and persistent worker pool on top of `main` (`ce681adf`).
17 production files covering transport, configuration, character AI scheduling and
the complete `ecs/ai` module match the primary workspace after line-ending normalization.
The primary workspace remains on `main`; unrelated pending changes were preserved.

## Implemented

- ECS map/sector identities, world-scoped generation-aware handles, immutable geometry,
  lifecycle/revision, parent membership and the authoritative published sector index.
- Real map lookup/enumeration, private-map cloning and teardown use that ECS index.
  Native staging indexes are emptied on publication.
- All sectors close before detach callbacks; lookups survive until callbacks finish.
  Reentrant destruction and entry into a draining map are rejected.
- Terrain sharing and copy-on-write remain intact. Private-map metadata gets its
  actual instance index. Map-region spawn coordinates are fully initialized.
- Owner-thread checks, value-only metadata snapshots and AI spatial-epoch invalidation.
  Cached ECS storage-pool pointers and an epoch-guarded one-entry sector lookup cache
  remove repeated hot-path lookups without creating a second authoritative index.

The remaining native sector member/neighbor/activation storage, metadata adapters,
dynamic zone ownership and CH process consolidation are later checkpoints described
in [the migration ADR](../adr/map_system_ecs_migration.md).

## Executed validation

- Full MSVC Release GameServer build from the isolated worktree.
- 19/19 selected CTest suites passed after the final code change: `server_config`,
  `map_runtime`, `map_runtime_native`, `ai_search_batch`, `ai_due_queue`,
  `ai_search_native`, `ai_runtime_native`, `quest_runtime`, `wedding_lifecycle`,
  `peer_session_writes`, `marriage_lifecycle`, `party_lifecycle`, `dungeon_lifecycle`,
  `spatial_lifecycle`, `sectree_attribute_sharing`, `building_lifecycle`,
  `entity_network_dispatch`, `ai_state`, `character_manager`.
- Map runtime AddressSanitizer suite: **65,011 checks passed**, including randomized
  lifetime/index reuse, stale generation resolution, repeated cached lookup, cross-world
  lookup, callback-time lookup and rejected access from a worker thread.
- Real GameServer map CLI: **129 private-map clone/destroy cycles**, terrain sharing/COW,
  real detach callback, callback-time lookup, rejected entry, reentrant destruction,
  AI snapshot invalidation and no leaked map/sector ECS entities. Direct removal of
  `SectorPlacement` now advances the spatial epoch too; the native test covers it.

The first build exposed missing facade methods in isolated test doubles; those doubles
were updated. Initial build logs are retained alongside the successful final builds.

## AI regression measurement

Intel Core i7-10700K, 8 cores / 16 logical processors, Windows 11, Release builds.
The previous current-main native benchmark build and this worktree binary ran serially
on the same machine after compilation completed; local services remained running.
The benchmark excludes SQL, sockets, normal startup and a live Unity client.

Workload: existing `--benchmark-ai-runtime`, 4 scenarios × 6 execution modes ×
5 measured samples, with warmup and a serial reference. In **120/120 paired blocks**,
target/deadline checksum, calls, visits, cache hits/fallbacks and actual worker counts
matched. These are AI acquisition/deadline phase timings, **not complete server ticks**.

Default configuration (`ai_scheduler=true`, `ai_batch=true`, `ai_workers=2`):

| Workload | Frames per block | Previous median ms [min–max] | ECS median ms [min–max] | Median change |
|---|---:|---:|---:|---:|
| sleeping | 64 | 0.0013 [0.0012–0.0015] | 0.0014 [0.0013–0.0016] | +7.69% |
| mixed_sparse | 64 | 179.0700 [177.2900–182.7940] | 179.8100 [176.1880–187.4750] | +0.41% |
| mixed_dense | 64 | 168.9500 [167.3080–171.4320] | 172.4350 [171.8940–175.1820] | +2.06% |
| burst_dense | 4 | 15.3506 [15.1193–16.8158] | 15.7162 [15.4438–15.9076] | +2.38% |

The tiny sleeping-case numbers are at timer-scale resolution; no speedup is inferred.
The adaptive policy still uses native lookup for sparse groups, shared serial selection
for the mixed dense case, and two workers for the simultaneous burst. The final default medians show 0.41% (sparse), 2.06% (dense) and 2.38% (burst)
more AI-phase time in this run. An earlier paired run with the same lookup cache
measured small decreases; both runs are retained. This checkpoint demonstrates no
material new speedup. The small remaining cost/variance must be tracked during the
sector-storage stage; it is not evidence about whole-server throughput.

The initial ECS implementation regressed sparse native acquisition by about 80%.
Removing repeated metadata checks, resolving sectors directly, borrowing the stable ECS
storage pools and adding the epoch-guarded lookup cache eliminated that measured regression.
The initial and intermediate raw logs/JSON were retained; only the final paired run is
shown above. A first attempt to use the local compatible release as the baseline exited
with an unsupported CLI argument; that release contains no offline benchmark command.
The actual baseline is the previous current-main benchmark executable:

- Baseline SHA-256: `03d8664686430ee13c920a00f388c3a7104332abc7acaff71ba738601fcacfd1`.
- Final map-ECS SHA-256: `fb562ebd2fb0d9aed4b4c32811dc02138fed7ae0eb96e4b1bc3bf83ac32b4744`.

## Deployment and unexecuted checks

This checkpoint has **not** been installed on the local servers. Their GameServer SHA-256
remains `6e6365667ef53752044648afba6bef03ca95c6895397e2ff21f3152a62f98a19`, the previously
tested AI/tick/worker release. No Unity source, packet layout or database schema changed
as part of this checkpoint.

Unity compilation, validators, live login/movement/warp/dungeon flow, VPS tests and full
server profiling were **not rerun** for this map-ECS binary. The full map migration and
a playable integration/release are not complete.

## Evidence

All local raw evidence is under `E:/AurigaBuilds/map-ecs-20261201`:

- `build-final-epoch.log`: successful build of the final production code.
- `build-cache.log`, `build-hot-path.log`: earlier successful builds.
- `tests.log`, `asan-map.log`: final native and sanitizer results.
- `benchmark.json`, `benchmark-baseline.log`, `benchmark-map_ecs.log`: final paired run.
- `initial-*`, `intermediate-*`, `direct-*`, `cache-*`: earlier measured implementations.
- `inherited-code-check.json`, `inherited-source-hashes.json`: inherited baseline proof.
- `build.cmd`, `asan-map.cmd`, `verify.py`, `benchmark.py`: exact local commands.
