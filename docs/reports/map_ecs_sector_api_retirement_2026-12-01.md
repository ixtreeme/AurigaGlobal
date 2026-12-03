# First legacy map API retirement – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `7d3d08ba87d12ef35a6000ba065e6e3be82c8219`.
This checkpoint removes the player/service sector-pointer API. Native map classes
and remaining manager adapters are still present. No running local package or VPS
is upgraded by this change.

## Code and contracts

`PlayerRuntime::GetSectree` and `SpatialService::GetSectree` are deleted. There are
zero remaining declarations/calls named `GetSectree` in production and native
test C++ sources. Their callers now use a full ECS sector handle, terrain/geometry
services or direct ECS enumeration. No replacement pointer-returning bridge was
added.

`SectorQueries::Owner` verifies the actor's `SectorPlacement` against the runtime
world identity, complete EnTT sector generation and actual member list. It checks
the runtime owner thread before touching the actor registry, including for a null
actor. A missing/stale/mismatched owner cannot be revived from coordinates.
Draining maps keep their member ownership until detach callbacks have run.
`Runtime::ReadLifecycle` exposes the ECS lifecycle guard used by packet dispatch
and spatial insertion.

Movement and spatial insertion capture destination handles before observers or
quest callbacks; membership commits use `MembershipOps`. Terrain attribute checks
in combat, skills, saves and safe-zone actions use `TerrainOps`. Warp NPC geometry
comes from the ECS catalog. Visibility range discovery walks the ECS sector
directly. The whole-map service preserves actor-registry callback order and
rechecks current membership. Existing signed coordinate packaging is retained.

Adaptive AI sharing now groups by the validated EnTT sector entity, including
its generation. Thresholds, deadline scheduling, worker count decisions, immutable
worker snapshots and owner-thread world mutation are retained. This checkpoint
does not enable parallel combat/Lua/FSM mutation or channel process consolidation.
Packet layouts, codecs and SQL schemas are unchanged.

Quest search and packet fixtures publish real ECS maps instead of supplying the
retired API. Opaque native facade addresses remain inert. The quest and packet
fixtures' standalone native fallbacks throw if reached. Packet callback tests require that
a source revision change stops later recipients, independently of the member
store's unordered traversal order.

## Validation

The full Release GameServer build passed. **34/34** selected native CTest cases
passed, including pure/native map lifecycle, bootstrap, terrain sharing/COW,
queries and membership; dense spatial, AI search/deadline/workers; spatial,
quest, packet, combat, building, dungeon, wedding, marriage and party lifecycle;
character, config, transport, affect and point regressions. Packet tests also
passed after their native lookup/enumeration doubles were changed to throw,
proving these published fixtures do not take a native fallback.

Two real headless Unity TLS sessions passed **44 checks**, including **8 moves
observed by the peer client** and **4 cross-core warps**, alternating destination
ports 50056/50078. The existing clone fixture was reused with the newly built
GameServer; actual SQL datadir and dedicated account ownership were verified
before seeding. Original local services were not restarted or replaced. All five
owned native processes stopped normally without a forced termination. The owned
MariaDB clone at 33317 was then stopped with exit code 0.

The two login observations were 1632/1220 ms; peer movement observations ranged
30.1–52.1 ms; four warp readiness observations ranged 769–875 ms. These are smoke
flow observations without a paired client-latency baseline or a capacity claim.
The stack's readiness gate checks pinned TLS plus application data, not merely
an open listening socket.

Candidate GameServer SHA-256:
`b223c4f05c68762b30dfefe41f133ec772f9f027b7565400304b816f239c394b`.
The integration runner recorded this exact hash. Database and LoginServer were
retained from the preceding same-worktree integration build; their code and
protocols do not change in this checkpoint.

AddressSanitizer: a fresh MSVC `/fsanitize=address` build of the pure map runtime,
catalog, query, membership, terrain, lifecycle and bootstrap units passed
`SectorQueryTests`: **2079 checks**, no sanitizer report. New ownership checks
cover missing membership, foreign worlds, draining, retirement, map/address reuse,
and rejection on a worker thread before actor-registry access. This is memory
instrumentation, not a data-race sanitizer.

Unity uses the existing isolated source snapshot under
`E:/AurigaBuilds/map-live-20261201/unity`, Editor **6000.3.27f1**. All **2077**
production C#/asmdef/asmref files in its source manifest still match the active
Unity workspace and snapshot byte-for-byte; the active manifest and lock are
unchanged and the 25 pinned package versions match. The current import/compilation
guard exited 0 with no C# errors and both game/editor assemblies present. It
reuses the previously compiled Library; this is not a second clean compilation.
The snapshot-only Editor exit shim is excluded from production source comparison.
No active Unity source or Plastic check-in is changed in this checkpoint.

## Performance control

The parent binaries were copied before editing. Their GameServer SHA-256 is
`640b3f38eb3c9067056b142e05e87ded9f9eb68624cdd58f0d175cffbeea55ae`.
Measurements ran serially after builds, Unity and the owned native/SQL stack
stopped. Existing unrelated local services remained running. Baseline ran before
candidate; these five-sample controls do not establish statistical significance.
Raw samples, min/max and binary hashes are retained in the evidence directory.

The identical dense workload ran 5 samples × 16 rounds per case per binary.
All **30 paired samples** matched candidates, hits, recipients and checksums.
One round performs one action/query per actor, with recording gameplay leaves.
It includes no damage, sockets, full ticks or rendered client.

Medians in ms/round; positive change means slower:

| Layout | Actors | Candidate scan before → after | Change | Visibility discovery before → after | Change |
|---|---:|---:|---:|---:|---:|
| One cell | 100 | 0.4784 → 0.4991 | +4.34% | 0.5193 → 0.5273 | +1.52% |
| One cell | 200 | 1.9274 → 1.9834 | +2.90% | 1.8571 → 1.9086 | +2.77% |
| One cell | 400 | 8.1702 → 8.4770 | +3.76% | 7.2127 → 7.2758 | +0.87% |
| Eight sectors | 100 | 0.3319 → 0.3342 | +0.68% | 0.3102 → 0.3160 | +1.88% |
| Eight sectors | 200 | 1.2900 → 1.2971 | +0.55% | 1.1420 → 1.1457 | +0.32% |
| Eight sectors | 400 | 5.4360 → 5.4784 | +0.78% | 4.4200 → 4.4156 | −0.10% |

The small observed candidate-scan slowdown is reported rather than rounded into
zero cost. This retirement checkpoint is a dependency/lifetime change, not a
measured spatial speedup.

The existing AI runtime workload also completed: 4 scenarios × 6 modes × 5
samples per binary. All **120 paired rows** matched checksums, calls, visits,
hits, fallbacks and actual worker decisions. Representative median total phase
times (ms for the harness run, not a server tick) are below. The full 24 groups
are in `benchmark.json`; pool worker counts here are requested counts, and the
adaptive sparse fallback remains in effect.

| Scenario | Mode | Before | After | Change |
|---|---|---:|---:|---:|
| burst_dense | queue_native | 515.082 | 511.260 | −0.74% |
| burst_dense | queue_pool, 2 | 15.155 | 15.240 | +0.57% |
| mixed_dense | queue_native | 1064.150 | 1042.000 | −2.08% |
| mixed_dense | queue_pool, 2 | 152.053 | 148.217 | −2.52% |
| mixed_sparse | queue_native | 149.707 | 148.195 | −1.01% |
| mixed_sparse | queue_pool, 2 | 150.394 | 151.006 | +0.41% |
| sleeping | queue_native | 0.0013 | 0.0013 | 0% |
| sleeping | queue_pool, 2 | 0.0013 | 0.0013 | 0% |

No AI scheduling or parallel-search gain is attributed to this patch. These
controls check that the inherited tick/multithreading behavior is retained; they
do not measure whole-server load or a 400-player battle.

## Remaining removal work

Retire remaining `SectorOf`/`SectorAt` native-pointer callers and manager helper
boundaries, then move dungeon/special-map lifecycle and bootstrap/platform I/O
contracts behind the ECS services. Only after those dependencies and their live
flow checks are removed can `SECTREE`, `SECTREE_MAP` and `SECTREE_MANAGER` be deleted.
The exact next cut must retain private-map drain/reentrancy and terrain-sharing
contracts.

Rendered Unity/controller play, a live dungeon creation/destruction cycle,
300–400 real fighting clients with socket fan-out, complete server tick/FPS/VPS
profiling, zone ownership and parallel world mutation remain untested or deferred.
Headless movement and a spatial microbenchmark do not establish PvP capacity.

Evidence, binaries, private fixture configuration and logs for this checkpoint:
`E:/AurigaBuilds/map-api-retirement-20261201`. Private database/account configuration
stays outside Git.
