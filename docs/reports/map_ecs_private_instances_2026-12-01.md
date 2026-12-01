# ECS private-map lifecycle and native API retirement – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `510c869c8883507af33ab600cfc2cdafd42a3d5d`.
This checkpoint moves private-map lifecycle policy into ECS and removes its
native manager entry points. Native allocation/I/O remains behind ECS leases;
this is not complete removal of the native map classes or a deployment.

## Ownership and removed APIs

Removed `SECTREE_MANAGER::CreatePrivateMap`, `DestroyPrivateMap` and
`BootstrapOps`, with production/test calls and native lifecycle test doubles.
The pure `ecs::map::Instances` service creates from a complete public template
handle and retires only a complete private-map handle. `ecs::MapInstances()`
binds the production runtime, membership drain and native allocation leaves.
It does not recover an old handle by looking up its integer index.

An ECS `InstanceOrigin` component records the template generation. Publication
validates its family and lifecycle. Retirement closes/drains all membership,
resets mission-pass state, retires the allocation lease and optionally recycles
the private index. Source replacement during drain cannot rewind the new
template's cursor: recycling validates the captured template generation.
An existing clone can outlive its original template. Public maps and private
templates cannot enter the private-map lifecycle by accident.

The 107–109 template policy remains one instance on test servers and 51 on normal
servers; other public templates retain 10,000 slots. Existing allocation rollback,
terrain sharing/copy-on-write and recycling macro behavior are preserved.
Creation/retirement reject non-owner access and mutation in read-only queries.
Reentrant retirement is rejected once draining starts.

Dungeon, wedding, guild-war, caravan, Eclipse raid and GM private-map creation
use the service. Their durable owner state keeps the full map handle alongside
the routing index. Dungeon and wedding lookups reject retired generations;
late domain cleanup cannot erase a replacement directory entry or retire its map.
Old dungeon destruction also avoids canceling index-based timers belonging to a
currently published replacement. Guild-war scheduled events carry and check
the captured generation. Caravan delayed retirement and raid cleanup validate
their instance handle before acting on the current index.

Integer indices remain in network routing, quest/Lua timer payloads and content
logic. This change does not convert the complete quest timer system to generation
handles. Native facades, remaining geometry/terrain/manager/bootstrap/I/O APIs,
CH consolidation, zone split/merge and parallel world mutation remain later work.
The inherited transport, tick scheduler and adaptive worker algorithms are retained.
Packet layouts, codecs and SQL schemas are unchanged.

## Test fixtures and client coverage

`PrivateMapTests` exercises the pure service with real ECS publication,
membership, clone/drain/recycle logic and inert allocation tokens. It covers
capacity/exhaustion, invalid/public/nested handles, stale retirement, events,
source replacement inside a detach callback, COW isolation, allocation rollback,
owner-thread/read-scope guards and allocation balance. Native integration tests
separately exercise real map/tree allocation and destruction.

Dungeon and wedding fixtures now use the same service and real bootstrap clones,
instead of native Create/Destroy doubles or preselected arbitrary private indices.
Membership really detaches, while actor fixtures remain available for domain
relation assertions. Character/network/event/regen leaves remain controlled.
New cases retire a map independently, recreate the same index and destroy the
old domain owner after the replacement exists.

The active Unity 6.3 Editor validator adds an optional private-map flow using the
production chat/network action: `/private` creates and enters a clone, then
`/warp` returns to the public source. The Python runner requires a newly emitted
server creation log for the expected template as well as both client warp proofs.
The client main-character packet does not expose a map index, so the creation log
is part of the proof. Only the Editor validator changes; runtime client code and
the protocol stay synchronized without a codec change. The validator remains a
pending Plastic change and has not been checked in.

## Validation

The complete Release GameServer build passed. **44/44 selected native CTest
cases passed**, covering private maps, runtime/sector/bootstrap/terrain, spatial,
AI deadline/worker/native integration, quest, packet, dungeon, wedding, character,
combat and related gameplay regressions. The pure private-map fixture passed
**149 checks**, also under MSVC AddressSanitizer with no sanitizer report.
Dungeon/controller lifecycle passed 583 checks; wedding lifecycle passed 52.
The spatial fixture passed 58,545 checks. Domain fixture counts changed because
fake private publication checks were replaced with the real lifecycle service.

Two headless Unity TLS sessions passed **56 checks** with
**8 peer-observed moves**, **4 cross-core warps** (ports
50056/50078), **1 private creation** and **2 private-flow warps**.
The fresh server log proves private instance `410000` was
created from public template 41. The client entered it and
returned to the public source through the production network handlers.

The first extended flow also passed all 56 client checks, but the runner rejected
its server proof because it read only console.log. The creation was in the
separate log/syslog.txt sink. The runner now captures pre-start offsets in both
sinks and checks only new bytes; its complete rerun passed. Shutdown health and
the private-instance proof are separate result fields. Failed-attempt evidence
is retained under `attempt-1-*`.

All five owned native processes stopped normally with no forced termination.
The isolated MariaDB datadir and fixture account ownership were verified before
clone-only seeding; MariaDB at port 33317 then exited 0. Normal local server
processes, their database and the primary server workspace were not replaced.

Candidate GameServer SHA-256:
`d123ffa786a532418bbaa7374444175bdf32ee469b5a0f1efc6d5fb63dcd9945`.
This exact candidate was used for the live flow and paired AI control.
Database/LoginServer code is unchanged; their retained same-worktree integration
binaries were used in the isolated package.

The pinned Unity **6000.3.27f1** import/compilation guard exited 0, with no C#
compiler errors and both game/editor assemblies present. Library state was reused;
this was not a clean compilation. All **2077** C#/asmdef/asmref source
files match the active workspace and validation snapshot, including the updated
Editor validator. Active manifest/lock are unchanged and 25 pinned package
versions match. No Plastic check-in was made. The source-only snapshot still
logs missing SpeedTree/Crest rendering assets and licensing entitlement messages;
the result here validates the network flow, not those graphics validators.

Smoke observations: login 1041–1493 ms (two sessions), peer movement
50.6–102.8 ms and cross-core warp readiness
748–844 ms. No paired client-latency baseline or capacity
claim is made. Readiness required pinned TLS and an actual application byte.

## Performance controls

Parent binaries were copied before editing. The baseline GameServer SHA-256 is
`9055c72c669455a6cc57551e171a04753e6b97b22e723a22c60781655754b48d`.
Runs were serial, after builds, Unity and the owned native/SQL stack stopped.
Unrelated local services remained running; baseline ran before candidate.
Five samples per group do not establish statistical significance. Raw samples,
min/max, checksums and binary/source hashes remain in the evidence directory.

The native lifecycle workload performs 128 clone/validate/drain/retire cycles per
sample, 5 timed samples for both 16-sector and 256-sector templates. All **10
paired rows** match operation counts/checksums. It validates shared terrain and
map/sector allocation balance; there are no players, sockets or content scripts.
Only calls to the retired API changed to the ECS service in the harness.

Medians in ms/cycle; positive change means slower:

| Template | Before | After | Change |
|---|---:|---:|---:|
| 16_sectors | 0.0527 | 0.0530 | +0.54% |
| 256_sectors | 0.8142 | 0.8269 | +1.57% |


The identical dense spatial workload ran 5 samples × 16 rounds per case per
binary. All **30 paired rows** matched candidates, hits, recipients and checksums.
A round performs one query/action per actor with recording gameplay leaves.
It includes no damage, sockets, rendered scene or complete server tick.

Medians in ms/round; positive change means slower:

| Layout | Actors | Candidate scan before → after | Change | Visibility before → after | Change |
|---|---:|---:|---:|---:|---:|
| one_cell | 100 | 0.4949 → 0.5242 | +5.91% | 0.5585 → 0.5390 | -3.50% |
| one_cell | 200 | 1.9961 → 2.1148 | +5.95% | 1.9021 → 1.9696 | +3.55% |
| one_cell | 400 | 8.3961 → 9.1700 | +9.22% | 7.2734 → 7.5952 | +4.42% |
| eight_sectors | 100 | 0.3416 → 0.3580 | +4.81% | 0.3524 → 0.3298 | -6.42% |
| eight_sectors | 200 | 1.3194 → 1.4026 | +6.30% | 1.1637 → 1.2020 | +3.29% |
| eight_sectors | 400 | 5.4905 → 5.8187 | +5.98% | 4.4733 → 4.5962 | +2.75% |

Because candidate scans were slower in the initial control, the full dense
comparison was repeated with candidate before baseline, after the AI runs.
Another **30 paired rows** matched all results. Both runs are retained rather
than selecting the more favorable timing. Reverse-order changes follow:

| Layout | Actors | Candidate scan change | Visibility change |
|---|---:|---:|---:|
| one_cell | 100 | +8.51% | -0.63% |
| one_cell | 200 | +6.60% | +1.66% |
| one_cell | 400 | +0.78% | -0.59% |
| eight_sectors | 100 | +3.18% | -2.27% |
| eight_sectors | 200 | +5.45% | -0.40% |
| eight_sectors | 400 | +3.68% | -0.52% |

The 400-actor one-cell scan delta changed from +9.22% to +0.78%, while some
smaller cases remained several percent slower. This is an observed microbenchmark
regression/variance, not proof of unchanged throughput. The scan uses unchanged
neighborhood/member cursor code and does not call private lifecycle validation
or the expanded whole-map Capture method. No new per-candidate private-map check
was identified; binary layout, CPU state and uncontrolled background load were
not isolated. Full visibility/scan profiling remains needed before making a
server-capacity claim.

The existing AI workload ran 4 scenarios × 6 modes × 5 samples per binary.
All **120 paired rows** matched checksums, calls, visits, hits, fallbacks and
actual worker decisions. Representative median total phase times follow
(ms for the harness run, not a server tick). All 24 groups are recorded in
`benchmark.json`; pool counts below are requested counts, with adaptive fallback.

| Scenario | Mode | Before | After | Change |
|---|---|---:|---:|---:|
| burst_dense | queue_native | 519.3220 | 508.9590 | -2.00% |
| burst_dense | queue_pool, 2 | 15.2025 | 15.2030 | +0.00% |
| mixed_dense | queue_native | 1073.9100 | 1057.7700 | -1.50% |
| mixed_dense | queue_pool, 2 | 152.1150 | 152.2260 | +0.07% |
| mixed_sparse | queue_native | 148.7810 | 148.4570 | -0.22% |
| mixed_sparse | queue_pool, 2 | 151.6710 | 148.7850 | -1.90% |
| sleeping | queue_native | 0.0015 | 0.0013 | -13.33% |
| sleeping | queue_pool, 2 | 0.0014 | 0.0013 | -7.14% |

The lifecycle result covers native allocation and API overhead; the other runs
are regression controls for retained spatial and worker behavior. These do not
establish a whole-server speedup. This migration is an ownership/API removal checkpoint.
Tick scheduling and adaptive worker algorithms remain unchanged.

## Remaining validation limits

The Unity flow covers creation, private-map entry and public return, rather than
an automatic private-map retirement action. Retirement, map-index reuse and
reentrant drains are covered by native tests. Actual wedding, guild-war, caravan,
raid and quest-driven dungeon playthroughs remain untested. No rendered scene,
full PvP crowd/combat load, socket-capacity test or VPS profiling is claimed.
The isolated package is stopped after validation; normal local servers are not
upgraded by this checkpoint.

Evidence: `E:/AurigaBuilds/private-map-ecs-20261201` (native/build/ASAN logs,
Unity/source proofs, isolated stack ownership, raw paired samples and hashes).
