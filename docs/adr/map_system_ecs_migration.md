# Map system to ECS

Date: 2026-12-01. Branch: `map-system-to-ecs`.
Status: migration started; first implementation checkpoint is the map/sector
directory and lifetime. This is not the completed map migration or a released
CH/zone scheduler.

## Baseline and workspace

The user explicitly requested a new branch and required the existing tick and
multithreading work to remain part of it. Commit `77cc6ec7` preserves the tested
asynchronous transport writes, AI deadline queue, adaptive shared target search,
and persistent worker pool on top of `main` (`ce681adf`). The unrelated pending
mission/dungeon changes in the primary working copy were not imported.

The primary `D:/AurigaGlobal/LiveWork/AurigaGlobal` workspace stays on `main`.
This branch uses its own attached worktree. Unity remains on `/main` in
`D:/Auriga-Unity6/SRC/AurigaUnity-20261103`, pinned to Editor `6000.3.27f1`.
This explicit feature-branch request is the exception to the primary workspace's
normal main-only workflow.

## First checkpoint

`ecs/map/MapRuntime` owns an EnTT world registry, distinct from the existing
character registry. This keeps map lifetime independent of character-registry
resets and leaves the existing character systems and callbacks intact.

Published maps and sectors have generation-aware handles scoped to their world.
Components hold map identity, origin, immutable geometry, phase/revision,
the sector index, parent-map membership and the existing native facade pointer.
The map-index directory resolves an ECS handle; it no longer owns native maps.

`SECTREE_MAP::map_` is construction staging only. Publication creates the ECS
sector entities and empties that staging index. Runtime lookup, whole-map
enumeration, cloning and private-map teardown resolve the ECS index. `Add`
rejects changes after publication, so no mutable parallel sector index remains.
Terrain attributes retain their existing shared copy-on-write storage.

The character-membership lookup resolves map index and sector package in one
owner-thread operation. It reads cached pointers to the registry's sector-index
and sector-facade pools, whose addresses remain stable for the non-movable
runtime's lifetime. These pointers refer to ECS storage, not a second index.
Only the runtime can mutate its registry and directory; publication/retirement
have no external callbacks. Public handle resolution still validates full EnTT
generations, including when a map index and its old memory addresses are reused.
A one-entry lookup cache serves consecutive members of the same sector. It is
scoped by world identity and invalidated by the existing spatial epoch on every
map publication, drain, retirement or actor-membership change. The owner check
runs before a cache hit as well. A cache entry never owns a map or sector.

Private-map teardown marks the map draining before callbacks, closes every
sector, then detaches members. Map and sector handles remain resolvable until
all callbacks finish. Reentrant destruction returns immediately. The facade
destructor deletes drained native sectors and finally retires their ECS handles.
An old map index may be reused only after retirement; old handles stay invalid.

All live-registry access checks the owner thread. Worker inputs are value-only
snapshots; a result is accepted only while the original map generation and
revision remain active. Map publication, drain and retirement invalidate the
existing AI spatial snapshot epoch as well.

The main heartbeat, movement-before-AI ordering, original gameplay waits,
deadline scheduler, sparse-search fallback and adaptive worker thresholds
remain in effect. This checkpoint does not move FSM/Lua/combat side effects
onto workers or introduce a second scheduler competing with the deadline queue.

## Alternatives and next checkpoints

Keeping an ECS mirror beside the native map index would allow the two to drift.
The selected approach transfers the published directory to ECS and leaves the
native facade for existing callers. Rewriting all gameplay and sector storage
at once would combine lifetime, ordering and concurrency changes in one patch.
The following checkpoints separate those risks:

1. **Map/sector identity and lifetime:** this checkpoint; native regression tests
   cover actual clone, terrain sharing, teardown callbacks and the retained AI
   runtime. It is an architectural change, not a promised speedup.
2. **Sector storage and queries:** move native member/neighbor/activation storage
   and the remaining map metadata adapters to ECS. Profile capture, membership,
   visibility and movement before replacing hot paths. Keep callback-safe
   enumeration separate from immutable worker snapshots.
3. **Zone ownership:** introduce one authoritative writer for each simulation
   zone, boundary read snapshots and validated command application. Define
   transfer barriers before allowing parallel mutation. Reuse the existing
   worker pool and deadline rules rather than giving each map its own threads.
4. **CH/core management:** adapt startup, routing, map registration and manager
   configuration to the channel-scoped process model. The fixed 64-map setup
   packet and DB registration require a coordinated protocol change first.

The earlier direction in `channel_zone_runtime_direction.md` remains the target:
one GameServer process per CH, dynamically partitioned simulation zones and a
common worker pool. Zone split/merge policy and process consolidation are still
future work; this checkpoint does not implement them.

## Verification requirements

- Pure ECS tests: duplicate/invalid publication, rollback without leaked entities,
  map and sector generations, map-index reuse, cross-world handles, draining
  lookup, stale snapshots, owner-thread enforcement and randomized lifecycle.
- Native GameServer test: real map load/lookup, private cloning, terrain sharing
  and copy-on-write, callback-time lookup and rejected entry, reentrant teardown,
  repeated clone/destroy without leaked ECS entities.
- Run the existing AI search/deadline/worker tests and native AI integration
  alongside spatial, character, config, transport and lifecycle regressions.
- A Unity compilation, validators and real login/movement/warp/dungeon flow are
  required before deploying or calling this migration a completed playable
  change. Native checks alone do not satisfy that integration gate.

Build logs and the exact executed checks are recorded separately under
`E:/AurigaBuilds/map-ecs-20261201`. No server deployment is part of this checkpoint.
