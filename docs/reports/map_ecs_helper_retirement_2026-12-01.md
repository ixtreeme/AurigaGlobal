# Sector helper and neighborhood API retirement – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `56df7c7e37f5a348190dd99822303b738100e291`.
This continues the first public sector API retirement. It does not delete the
native map classes or deploy a server package.

## Removed APIs and callers

Removed `ecs::SectorOf`, `ecs::SectorAt`, and the `SECTREE*`-taking
`ecs::VisitAround` adapter. Actor neighborhood enumeration and removal no longer
have a native/coordinate-recovery fallback. The query requires actual published
ECS membership. Removal retains the captured placement generation and delegates
to the membership service; invalid ownership cannot affect another sector.
The runtime owner-thread check precedes actor-registry access in both helpers,
including null-actor calls.

Removed `SECTREE::ForEachAround`, `ForEachAroundPlus`, `SnapshotAround` and
`VisitAround`, along with their callers and isolated test method doubles.
Neighborhood queries now use ECS callback-safe snapshots or the explicit
read-only walk. No replacement native-pointer bridge was added.

Movement tick validation uses ECS ownership and sector lifecycle. Destination
handles are captured before construct observers; insertion revalidates the full
generation and preserves rollback/publication behavior. Visibility activation,
neighbor discovery and removal reentrancy use ECS identity instead of facade
addresses. Its building-sector exception retains the same sector size and
signed coordinate division.

Typed loot placement/completion/expiry checks use ECS ownership. Fishing preserves
origin/cast existence, dry unblocked origin, water cast and blocked-land ray
checks; campfire placement retains its missing-sector and water rejection.
Warrior hop/bolt queries retain target filtering, sorting/deduplication and packet
recipient rules. Woodcutting/herbalism spawn inspection retains terrain flags
and 600/400 unit exclusion radii. These are server-internal substitutions;
packet layouts, client codecs/actions, SQL schemas and gameplay tuning do not
change. No Unity source changes are necessary for the new internal handles.

The inherited movement-before-AI ordering, deadline scheduler, adaptive pool
thresholds and immutable worker snapshots remain. World mutation stays on the
owner thread. This is not parallel combat/Lua mutation or CH consolidation.

## Verification

The complete Release GameServer build passed. **43/43 native CTest cases passed**,
including the existing map/sector/bootstrap/terrain, AI deadline/worker, spatial,
packet, quest, combat, character and private-map lifecycle regressions, plus the
new helper test, typed item grants and gathering/woodcutting/herbalism/warrior
rules and the warrior macro-off check.

The first wider run exposed one pre-existing `gathering_rules` expectation:
schema version 3 was listed as invalid although the existing parser supports it
since `2b5c3b56`. The unchanged parent parser and test sources were verified and
the old failing executable reproduced `strict document shape`. The test now
rejects unsupported version 4 and explicitly accepts version 3; production parser
behavior is unchanged. The final 43-case run passed. Baseline proof is retained
in `gathering-baseline.json`.

Two real headless Unity TLS sessions passed **44 checks**, including
**8 peer-observed moves** and **4 cross-core warps**, alternating
ports 50056/50078. The owned SQL clone's datadir and dedicated account ownership
were verified before clone-only seeding. All five owned native processes stopped
normally with no forced termination; the owned MariaDB at 33317 then exited 0.
Original local services were not restarted or replaced.

Candidate GameServer SHA-256:
`5ef2bcdb9fc061a61f375f6d03c43758bf528a6ee711a59fefb41ca5f6c056ab`.
The live runner recorded this exact candidate hash. Database/LoginServer code is
unchanged and their prior same-worktree integration binaries were retained.

Unity import/compilation exited 0 with no C# errors and both game/editor assemblies
present. **2077** production C#/asmdef/asmref files match the active workspace
and snapshot; active manifest/lock are unchanged and 25 pinned package versions
match. No active Unity source or Plastic check-in is changed in this checkpoint.

Smoke observations: login 1192–1606 ms (two sessions), peer movement
41.5–54.4 ms, warp readiness 769–1066 ms (four warps).
These observations have no paired client-latency baseline or capacity claim.
Readiness requires pinned TLS and an actual application byte, not only a socket.

The focused helper fixture passed **30 checks** in Release and in a fresh MSVC
`/fsanitize=address /utf-8` build of the actual helpers and pure map units, with
no sanitizer report. This is memory instrumentation, not a race sanitizer.
It publishes real ECS maps with inert native addresses,
inserts actors through real `Membership`, and executes the actual header helpers.
It covers missing/mismatched/foreign owners, coordinate recovery rejection,
read-only mutation guards, worker calls with empty actors, draining cleanup,
callback-time detach, stale actor generations and map/address reuse. A native
address dereference in these tested paths would fail the fixture.

Unity validation reuses the isolated source snapshot under
`E:/AurigaBuilds/map-live-20261201/unity` and pinned Editor 6000.3.27f1.
The import/compilation guard reuses its Library; it is not a new clean compile.
Production source equality and package versions are verified before the live
flow. The active Unity workspace and its pending changes are preserved.

## Performance control

The parent GameServer and SpatialLifecycleTests binaries were copied before
editing. The GameServer baseline hash is
`b223c4f05c68762b30dfefe41f133ec772f9f027b7565400304b816f239c394b`.
Timed runs were serial after builds, Unity and the owned native/SQL stack stopped;
existing unrelated local services remained running. Baseline ran before candidate.
Five samples per group do not establish statistical significance. Raw samples,
min/max, checksums and binary/source hashes remain in the evidence directory.

The identical dense workload ran 5 samples × 16 rounds per case per binary.
All **30 paired rows** matched candidates, hits, recipients and checksums. A round
performs one query/action per actor with recording gameplay leaves. It contains
no damage, sockets, rendered client or complete server tick.

Medians in ms/round; positive change means slower:

| Layout | Actors | Candidate scan before → after | Change | Visibility before → after | Change |
|---|---:|---:|---:|---:|---:|
| one_cell | 100 | 0.5008 → 0.5042 | +0.69% | 0.5725 → 0.5246 | -8.38% |
| one_cell | 200 | 2.0220 → 2.0060 | -0.79% | 1.9267 → 1.9070 | -1.02% |
| one_cell | 400 | 8.5905 → 8.4815 | -1.27% | 7.5142 → 7.2876 | -3.02% |
| eight_sectors | 100 | 0.3374 → 0.3390 | +0.47% | 0.3562 → 0.3174 | -10.90% |
| eight_sectors | 200 | 1.3225 → 1.3701 | +3.61% | 1.1968 → 1.2020 | +0.43% |
| eight_sectors | 400 | 5.6837 → 5.6701 | -0.24% | 4.6080 → 4.4923 | -2.51% |

The existing AI runtime workload ran 4 scenarios × 6 modes × 5 samples per binary.
All **120 paired rows** matched checksums, calls, visits, hits, fallbacks and actual
worker decisions. Representative median total phase times follow (ms for the
harness run, not a server tick). All 24 groups are in `benchmark.json`; pool
counts here are requested counts, with the adaptive fallback still enabled.

| Scenario | Mode | Before | After | Change |
|---|---|---:|---:|---:|
| burst_dense | queue_native | 516.8330 | 521.6920 | +0.94% |
| burst_dense | queue_pool, 2 | 15.4666 | 15.7983 | +2.14% |
| mixed_dense | queue_native | 1065.3100 | 1078.1900 | +1.21% |
| mixed_dense | queue_pool, 2 | 155.0360 | 156.9280 | +1.22% |
| mixed_sparse | queue_native | 148.3470 | 150.3690 | +1.36% |
| mixed_sparse | queue_pool, 2 | 151.8320 | 151.4330 | -0.26% |
| sleeping | queue_native | 0.0015 | 0.0015 | +0.00% |
| sleeping | queue_pool, 2 | 0.0013 | 0.0013 | +0.00% |

These controls report observed deltas rather than attributing a whole-server
speedup to the API retirement. Tick scheduling and adaptive worker algorithms
are unchanged. Full PvP/tick performance requires a separate workload.

## Remaining removal and coverage limits

`SECTREE`, `SECTREE_MAP`, `SECTREE_MANAGER`, direct manager lookups, terrain
adapters, private-map creation/destruction and native bootstrap/platform I/O
remain. Whole-map `SECTREE_MAP::for_each` still has its unpublished-fixture
`FCollectEntity`/`SECTREE::Collect` fallback. Removing that envelope requires
migrating the dungeon fixture's fake map to published ECS membership; it is not
hidden behind a renamed neighborhood bridge in this checkpoint.

Headless login/movement/warp does not cover rendered controller play, a live
dungeon cycle, real loot pickup/reservation completion, fishing/campfire use,
resource-node spawn/interaction or warrior combat. Rule tests and compilation
cover parts of those systems, not their complete client flows. Full crowd combat,
socket fan-out, complete server tick/FPS/VPS profiling and zone ownership/parallel
world mutation remain separate checks or deferred work. No production capacity
claim follows from the spatial/AI controls.

Evidence, baseline/candidate binaries, private fixture configuration and logs:
`E:/AurigaBuilds/sector-helper-retirement-20261201`. Private SQL/account material
stays outside Git. Existing local services are not upgraded by this work unit.
