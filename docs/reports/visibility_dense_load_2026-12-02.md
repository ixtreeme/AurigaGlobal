# Dense visibility profiling and optimization

Branch: `map-system-to-ecs`, based on `5624a38a` (the ECS-only gameplay map
world, retaining the tick scheduler and adaptive AI worker pool).

## Finding and change

The small recipient-query regression reported at checkpoint 14 was only part
of the cost. With 400 active PCs in one cell, the initial instrumented run
spent about 7.3 ms gathering recipients for all players, versus 375.5 ms
refreshing their already published visibility edges once each. These are
single-owner-thread phase totals, not measured tick or network latency.

Profiling used instrumented workload ablations, not sampled stacks or ETW.
For 400 PCs, 16 full query sweeps (2,560,000 candidate visits) took median
24.7 ms for enumeration, 102.0 ms including component/distance filtering,
117.2 ms including collection, and 108.2 ms with vector capacity reserved.
Inlining the query callback changed the collecting case to 114.0 ms; combined
with reservation it was 108.2 ms. These are differential experiments, not
additive CPU percentages. They do not justify rewriting the sector query API.

The larger refresh cost came from revalidating and reinserting complete edges:
Refresh checked each direction, Edge checked it again after Prepare, then
inserted into both sets even when neither half changed. A first ablation that
retained complete edges without repeating Prepare/predicates/set insertion
reduced the dense 400-PC refresh medians from roughly 375–392 to 235–255 ms.

The final change:

- Shares the existing visibility predicate through `CanSeeActive`, after
  callers have proved that both entities are active. It retains story-owner,
  observer, map, building, item-publication and range rules.
- In Refresh, retains a complete mutual pair after one source snapshot check,
  one other-entity activation check and both directed predicates. This path
  invokes no callbacks. Missing halves, removals and new edges use the existing
  mutation path, including the recheck after component construction and the
  source snapshot checks around packet callbacks.
- Reserves the recipient vector from the source-sector population, capped at
  512 speculative entries. Larger neighborhoods still grow normally; ordering,
  detached-source handling and self inclusion are unchanged.

There is no recipient-result cache, relaxed lifecycle/thread guard, wire/SQL
change or change to the inherited tick/worker scheduling.

## Paired load measurement

Release MSVC build on Intel Core i7-10700K (8 cores, 16 logical processors).
The augmented baseline was built before production edits. Both binaries run
the same `VisibilityLoadBenchmark.inc` loops and independent position-based
reference checks. The benchmark has 300 or 400 active PC entities with PlayerID,
status and attached-session seams, in an ECS-only map. It builds real directed
ViewMap/ViewerMap edges and calls production GetViewersOf and SpatialService /
VisibilitySystem on small steady movements of every player.

The load layouts cover one 50-unit cell, eight distributed sectors, and a dense
cluster straddling four sectors. The first and last layouts have N*(N-1)
directed edges (89,700 or 159,600); the distributed layout has 10,952 or 19,600.
The transport leaves record packets; they do not open sockets or run Unity.

Serial order is baseline, candidate, candidate, baseline. Each run has one
warm-up and seven measured samples of eight sweeps for every layout/count:
14 measured samples per binary per case. Table values are median milliseconds
per complete sweep of all players. Raw samples, checksums, extrema and binary
hashes are retained in the artifact directory.

| Layout | PCs | Refresh before | Refresh after | Change | Gather before | Gather after | Change |
|---|---:|---:|---:|---:|---:|---:|---:|
| One cell | 300 | 206.245 | 83.745 | -59.40% | 4.219 | 3.849 | -8.78% |
| One cell | 400 | 370.756 | 152.883 | -58.76% | 7.371 | 6.783 | -7.97% |
| Eight sectors | 300 | 31.981 | 16.776 | -47.54% | 2.604 | 2.365 | -9.16% |
| Eight sectors | 400 | 58.826 | 30.688 | -47.83% | 4.553 | 4.203 | -7.68% |
| Four-sector seam | 300 | 211.136 | 89.149 | -57.78% | 4.341 | 4.064 | -6.37% |
| Four-sector seam | 400 | 382.963 | 165.556 | -56.77% | 7.539 | 7.149 | -5.16% |

The one-cell 400-PC refresh samples span 369.608–384.710 ms before and
149.169–157.368 ms after. See `abba.json` for the unrounded medians and extrema
of every case. The earlier order-dependent 1–3.5% query regression is smaller
than this query improvement, but its original cause has not been established.

Each timed gather checks its recipient count/checksum against the independently
computed reference. All initially built edges are verified. Steady movement
must emit zero redundant insert/remove packets. This is a deliberately dense
server algorithm workload, not a 300–400 socket or crowd-combat capacity claim.

## Verification

- Release GameServer and the selected native targets built successfully.
  All **47 selected CTests passed** in 9.81 seconds, covering map/sector
  lifetime, membership/terrain/query, private maps, AI, spatial/visibility,
  movement, character/item/combat, social/dungeon and transport regressions.
- The ordinary spatial suite passed **58,559 checks**, including a new test
  for repairing a missing reverse half, a missing forward half and a missing
  edge component, followed by an observer transition. Existing tests exercise
  range transitions, callback deletion/respawn/relocation, generation reuse,
  loot publication and independent snapshot/reference queries.
- Pinned Unity **6000.3.27f1** import/compilation guard passed with no C# compiler
  errors. This reuses the compiled source snapshot; it is not a clean rebuild.
  All **2,077** production code files match the active Unity workspace snapshot,
  and the **25** package pins and active package manifests are preserved.
- The existing Unity TLS validator passed **56 checks** against the rebuilt
  server: two real sessions, eight peer-observed movements, four cross-core
  warps, and private-map creation/entry/return. This is separate from the
  300/400-entity native load test; it does not create 400 socket clients.
- Fresh logs prove ECS-only startup in all three game processes and creation,
  entry and return for private instance **410000**. All five owned processes
  stopped without forced termination; the verified isolated SQL clone on
  port **33317** shut down with exit code zero. Binary hashes tie the Unity
  run to the rebuilt GameServer and the ABBA run to the final spatial test
  executable.

No Unity source or packet layout change is needed for this server-internal
optimization. AddressSanitizer was not rerun in this checkpoint. Rendered play,
client FPS and full crowd combat/socket capacity remain untested. The normal
local server installation and its SQL database were not deployed or restarted.

## Practical limit and next bottleneck

When all N players see one another, even the improved refresh still examines
O(N²) pairs over a full sweep. The table measures the cost if every player
refreshes once; it is not the measured duration of a configured server tick.
It also excludes damage/skills, packet serialization, TLS, socket fan-out and
client rendering. This result alone cannot establish 25 Hz at 400 fighting
players. Dirty-pair batching / incremental visibility and real crowd combat
over sockets remain the next capacity measurements, along with VPS profiling.

Reproduce the deterministic workload with `SpatialLifecycleTests
--verify-visibility-load`, time it with `--benchmark-visibility-load`, and run
the query ablations with `--profile-visibility`. CTest registers correctness as
`visibility_load_native`. Evidence root: `E:/AurigaBuilds/visibility-20261202`.
