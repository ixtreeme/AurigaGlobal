# Whole-map ECS enumeration and collection adapter retirement – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `70ece64e59632d0206c76cfe547b8e7dcf633ebc`.
This checkpoint removes the remaining whole-map collection adapter and native
enumeration API. It does not delete the native map classes or deploy a package.

## API and behavior

Removed `FCollectEntity`, `SectreeMember`, `SECTREE::Collect`,
`SECTREE_MAP::for_each` and `SECTREE_MANAGER::for_each`, with every production
and test reference. No compatibility fallback or native-pointer collection
envelope replaces them.

All **39 production call sites in 21 files** now use `MapHandleForIndex` and
`ForEachInMap`. The former is a direct owner-thread ECS directory lookup; the
latter accepts a complete map generation and delegates to pure ECS snapshot
enumeration. Neither stores another map index or resolves a native facade.
Dungeon/controller PC actions, Lua/quest scans, script/GM broadcasts, map
purge/count, building/arena cleanup, dungeon-item targeting and stone-finder
scans use this path.

The snapshot retains the existing published sector/member traversal order.
Each actor/sector/world generation is checked before its callback. A newly
inserted/replacement actor cannot join the captured walk, and an actor moved
out of its captured sector is skipped, including a move within the same map.
Retiring/recreating the map at the same index/native address cannot resume the
old walk. A caller retaining an old map handle receives no replacement members.
Draining maps keep their remaining members queryable until detach/retirement.
The separate actor-registry-order `SpatialService::ForEachInMap` is unchanged.

Pyramid PC enumeration previously copied actor identities to a second raw loop.
Its PC filter and callback now run inside ECS revalidation, so earlier callbacks
cannot make later relocated actors receive stale actions. Other PC filters,
distances, quest predicates, purge exclusions and protocol payloads are retained.

Dungeon/core and Easter/Valentine geometry reads used by the lifecycle fixture
now read ECS geometry. Party entry copies its map index/spawn coordinates before
the callback-bearing party relation change. Remaining unrelated native geometry
and bootstrap callers are outside this cut.

The inherited movement/AI ordering, deadline scheduler, adaptive pool thresholds
and immutable worker snapshots remain. World mutation stays on the owner thread.
No packet layout, codec, SQL schema or Unity action changes are required.

## Dungeon fixture and regression coverage

The dungeon fixture publishes independent ECS map/sector generations. Arriving
players are explicitly inserted into actual membership; spawned mobs are inserted
by the character-spawn double. Dead corpses remain members and are filtered by
the existing gameplay predicates. A list of map handles serves cleanup only and
never supplies query results. The fake global actor collection and native map/
tree collector are removed. Native `GetMap` throws if a tested dungeon path
returns to a facade lookup.

Private-map allocation/I/O, character data, party/network services and scheduling
remain doubles. The fixture uses one sector and controlled positions/geometry;
it is not a native terrain allocation or rendered dungeon simulation. Retirement
detaches real membership while leaving actor fixtures available for relation
assertions. Production allocation/drain behavior is covered by the native map
integration tests separately.

New dungeon cases check foreign/detached PC exclusion, transfer during command
broadcast, retirement/recreation during the first callback, rejection of the old
map handle and preservation of another private map. New helper cases cover empty/
foreign map handles, owner-thread checks, callback relocation/spawn and reuse.

## Validation

The complete Release GameServer build passed. **43/43 native CTest cases passed**,
including the existing map/sector/bootstrap/terrain, AI deadline/worker, spatial,
packet, quest, combat, character and private-map lifecycle regressions, plus the
expanded helper test, typed item grants and gathering/woodcutting/herbalism/warrior
rules and the warrior macro-off check.

The expanded Release helper fixture passed 49 checks. The real dungeon/controller
fixture passed 652 checks and the spatial fixture passed 58,545 checks, including
callback-time movement, retirement and generation reuse. The native map runtime
tests separately exercised actual map allocation, private cloning and draining.

Two real headless Unity TLS sessions passed **44 checks**, including
**8 peer-observed moves** and **4 cross-core warps**, alternating
ports 50056/50078. The owned SQL clone's datadir and dedicated account ownership
were verified before clone-only seeding. All five owned native processes stopped
normally with no forced termination; the owned MariaDB at 33317 then exited 0.
Original local services were not restarted or replaced.

Candidate GameServer SHA-256:
`9055c72c669455a6cc57551e171a04753e6b97b22e723a22c60781655754b48d`.
The live runner recorded this exact candidate hash. Database/LoginServer code is
unchanged and their prior same-worktree integration binaries were retained.

Unity import/compilation exited 0 with no C# errors and both game/editor assemblies
present. **2077** production C#/asmdef/asmref files match the active workspace
and snapshot; active manifest/lock are unchanged and 25 pinned package versions
match. No active Unity source or Plastic check-in is changed in this checkpoint.

Smoke observations: login 1184–1741 ms (two sessions), peer movement
50.8–53.8 ms, warp readiness 712–857 ms (four warps).
These observations have no paired client-latency baseline or capacity claim.
Readiness requires pinned TLS and an actual application byte, not only a socket.

Unity validation uses the existing isolated source snapshot under
`E:/AurigaBuilds/map-live-20261201/unity`, pinned to Editor **6000.3.27f1**.
The import/compilation guard reuses its Library; this is not a new clean compile.

The focused helper fixture passed **49 checks** in a fresh MSVC
`/fsanitize=address /utf-8` build of the actual header helpers and pure map units,
with no sanitizer report. This is memory instrumentation, not a race sanitizer.
Its inert/poisoned native addresses ensure the tested query paths cannot rely on
native facade dereferences.

## Performance control

The parent GameServer and SpatialLifecycleTests binaries were copied before
editing. The GameServer baseline hash is
`5ef2bcdb9fc061a61f375f6d03c43758bf528a6ee711a59fefb41ca5f6c056ab`.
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
| one_cell | 100 | 0.4920 → 0.4908 | -0.23% | 0.5609 → 0.5209 | -7.15% |
| one_cell | 200 | 1.9753 → 1.9805 | +0.27% | 1.8933 → 1.8649 | -1.50% |
| one_cell | 400 | 8.3598 → 8.4091 | +0.59% | 7.1908 → 7.1861 | -0.07% |
| eight_sectors | 100 | 0.3320 → 0.3431 | +3.34% | 0.3368 → 0.3217 | -4.46% |
| eight_sectors | 200 | 1.3159 → 1.3037 | -0.93% | 1.1563 → 1.1537 | -0.22% |
| eight_sectors | 400 | 5.4580 → 5.4931 | +0.64% | 4.4248 → 4.4517 | +0.61% |

The existing AI runtime workload ran 4 scenarios × 6 modes × 5 samples per binary.
All **120 paired rows** matched checksums, calls, visits, hits, fallbacks and actual
worker decisions. Representative median total phase times follow (ms for the
harness run, not a server tick). All 24 groups are in `benchmark.json`; pool
counts here are requested counts, with the adaptive fallback still enabled.

| Scenario | Mode | Before | After | Change |
|---|---|---:|---:|---:|
| burst_dense | queue_native | 505.7570 | 509.2480 | +0.69% |
| burst_dense | queue_pool, 2 | 15.1236 | 15.2160 | +0.61% |
| mixed_dense | queue_native | 1044.6500 | 1055.8000 | +1.07% |
| mixed_dense | queue_pool, 2 | 149.0090 | 150.7850 | +1.19% |
| mixed_sparse | queue_native | 145.0770 | 146.3540 | +0.88% |
| mixed_sparse | queue_pool, 2 | 147.2230 | 146.8620 | -0.25% |
| sleeping | queue_native | 0.0013 | 0.0014 | +7.69% |
| sleeping | queue_pool, 2 | 0.0013 | 0.0013 | +0.00% |

These controls do not time the 39 map-command actions or a complete map walk.
They report observed deltas rather than attributing a whole-server
speedup to the API retirement. Tick scheduling and adaptive worker algorithms
are unchanged. Full PvP/tick performance requires a separate workload.

## Remaining work and limits

`SECTREE`, `SECTREE_MAP`, `SECTREE_MANAGER`, native allocation, private-map APIs,
manager/geometry/terrain callers and platform I/O still remain. Persistent dungeon
ownership still uses its existing map-index fields; this checkpoint protects a
captured walk's lifetime, not a new long-lived private-map ownership protocol.
CH consolidation, zone split/merge and parallel world mutation remain deferred.

The headless login/movement/warp flow does not cover rendered world/controller
play, an actual networked dungeon progression cycle, quest/script/GM broadcasts,
arena/building cleanup or full item interactions. Native controller/lifecycle
tests cover controlled versions of several of these flows. Full crowd combat,
socket fan-out and complete server tick/FPS/VPS measurements remain separate
checks. No player-capacity claim follows from the controls here.

Evidence, baseline/candidate binaries, private fixture configuration and logs:
`E:/AurigaBuilds/map-enumeration-retirement-20261201`. Private SQL/account material
stays outside Git. Existing local services are not upgraded by this work unit.
