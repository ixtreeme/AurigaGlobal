# Pointer event retirement and 3000-player scheduler comparison - 2026-12-03

Branch: `map-system-to-ecs`. Parent: `d92bbd6c`.
The requested scope is retiring the pointer-owned `LPEVENT` engine and deciding
between an ECS heap and a timing wheel under 3000 active-player timer workloads.
The inherited tick scheduler and adaptive workers remain; dynamic zones,
channel consolidation and parallel world mutation are separate checkpoints.

## Runtime change

The intrusive event object, queue backlink, `LPEVENT`, callback/info macros and
global event API are removed from production. The old `world/event.*`,
`world/event_queue.*` and sorted-vector `core/stable_priority_queue.h` are deleted.
The actual old queue used `vector.insert(lower_bound(...))`, not a binary heap.
Its source is archived only in external benchmark artifacts, with Git revision
and SHA256 provenance; it is not linked into GameServer.

`ecs::timers::Handle` is a non-owning value containing the complete ECS task
identity and independent reservation serial. `TimerService` uses the existing
ECS deadline kernel; its EnTT handler component owns the typed payload lease.
A callback receives a temporary `Context`, borrowing its data while that lease
is retained. Owners cannot dereference a handle or retain an event-object pointer.
Payload construction uses `unique_ptr` and transfers ownership into Schedule.

Normal callbacks, cancellation and failed publication retain data until the
relevant ECS operation has completely unwound. The complete handler is retained
while retiring a node, so a payload destructor may clear or replace the runtime
without seeing a partially destroyed node. Public operations pin the runtime
across reentry. Clear invalidates the old world while an executing callback can
finish safely and publish a new-world successor. An independent owner-thread
guard precedes mutable global runtime access; a shutdown fence makes late global
component cancellation safe after the service's dynamic storage is retired.

The kernel checks task revision and scheduling order after outward callbacks,
including task-version reuse plus explicit rescheduling. Optional heap compaction
cannot turn a committed deadline into a failed operation. Reschedule publishes
deadline metadata after the allocating queue insertion succeeds. The native suite
covers reentrant cancellation/clear, payload lifetime, stable ties, exceptions,
deadline reset, late ticks, worker rejection during world replacement and actual
global teardown. Allocation-failure injection and a thread sanitizer were not run.

## Migrated callers

Effects, poison/fire, delayed skills and warrior impacts/mobility, pet updates,
horse stamina, character save/timed/channel/drop actions, party and guild invites,
party/marriage/PvP maintenance, personal quest/login/confirmation timers and
descriptor ping/disconnect/spam/shutdown scheduling now use value handles.
Existing map/world activities and character recovery/death/stun queues retain
their separate ECS ownership; no old backend is kept behind an adapter.

Gameplay formulas and intervals are retained. Migrated scheduling/publication
cleanup paths fence actor, descriptor or domain identity and the exact
reservation; tested reentry paths preserve successors. Quest timer names use
owned strings, and
PvP countdowns resolve a stable domain key instead of keeping a raw CPVP owner.
These changes do not make arbitrary gameplay side effects transactional or allow
worker mutation of the live character registry.

## Measurement design

Artifacts: `E:/AurigaBuilds/timer-retirement-20261203`.
The final decision uses a conservative, combined scheduler model for **3000
simultaneously active players**, not a trace with only 3000 timers. Source-based
cadences and explicitly assumed concurrent fractions/publication rates are
recorded alongside the profile results. The actual server uses separate generic,
character and map runtimes; combining their timer demand is a conservative
algorithm comparison, not a reconstruction of current core placement.

The model includes effects, recovery, save/ping, pets, poison/fire, personal quest
deadlines, continuous delayed combat reservations, interruptions and quest resets.
Poisoned-player recovery is the preserved **three-pulse** retry, not three seconds;
at 25 Hz, 3000 simultaneously poisoned players alone produce 25000 such callbacks
per second. Normal player recovery repeats every 75 pulses. Save/ping defaults
are 120/60 seconds; pet scheduling uses six pulses, with a separate 400 ms
business-update gate. Actual configuration can override default intervals.

Profiles keep 21300/26850/33000 persistent timers, use a 12000-slot recycled skill
ID pool, and assume 6000/9000/12000 new delayed reservations per second. Pool
capacity is not a claim that every slot is live simultaneously. Ordinary melee
can execute without creating a delayed timer; these rates are conservative
workload assumptions. A synchronized heavy case exposes aligned-expiry spikes.

The archived real sorted-vector engine, actual ECS heap, test-only hierarchical
wheel and both public wrapper variants use identical seeded operations and an
independent oracle. The generated public wheel wrapper changes only the backend
type/includes, retaining the actual lease, serial and API bodies. Seven rotated
fresh-process repetitions and separate allocation trials avoid warm capacity and
allocation-instrumentation bias. Durations use steady-clock elapsed work, not
process CPU accounting. True per-update and per-pulse work distributions are
reported separately from full-trace elapsed work and initialization.

The benchmark excludes combat calculations, AI/visibility, networking, SQL,
quest-script execution and rendering. It does not establish a 3000-client server
capacity or a VPS tick budget. Requested C++ allocation bytes include shared
owner/recorder state and are not GameServer RSS. Earlier 21-case experiments are
preserved with their earlier source snapshots; they are exploratory evidence,
not substituted for the final 3000-player comparison.

## 3000-player results

The final frozen run completed four profiles across five engines: 140 retained
timing trials, 20 separate allocation trials and 20 excluded warmups. Each trial
replayed 1500 pulses over 60 simulated seconds. All callback counts, captured
recycled-ID generations, stable ordering and dispatch-pulse checksums matched the
independent oracle. Release and AddressSanitizer validation passed the 162 seeded
static/mixed traces on both public backend variants. All 25 current and archived
benchmark/runtime input hashes still match; the actual service source is
`AE4B1152C453B8453E83CF55CEBB8AF5D878A49E7BFAB3109D87C187F769A151`.

The following p95 values are genuine within-trial timer-work percentiles, then
the median of seven trials. Work includes new scheduling, cancellation, resets
and dispatch for one pulse; it excludes gameplay callback calculations. Heap and
wheel columns use the **same actual public service API**, including payload
leases, reservation serials and lifecycle guards. Callback rates are rounded.

| Profile | Peak live timers | Callbacks/s | Legacy p95 ms | Public heap p95 ms | Public wheel p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Typical | 23527 | 24873 | 1.4488 | 0.5925 | 0.4999 |
| Active combat | 29949 | 39182 | 2.6311 | 0.9302 | 0.7814 |
| Heavy | 36926 | 56130 | 4.4460 | 1.3883 | 1.1484 |
| Heavy synchronized | 38302 | 56051 | 12.2394 | 2.4440 | 1.9885 |

Full-trace elapsed medians below include initialization and teardown. Footprints
are peak requested C++ allocation bytes plus scheduler/owner inline storage from
the separate allocation trial, converted to MiB; they are **not process RSS** or
an estimate of total memory for 3000 game clients.

| Profile | Legacy total ms | Heap total ms | Wheel total ms | Peak MiB: legacy / heap / wheel |
| --- | ---: | ---: | ---: | ---: |
| Typical | 1476.640 | 751.758 | 638.415 | 3.307 / 11.455 / 10.705 |
| Active combat | 3059.323 | 1196.017 | 1007.806 | 3.895 / 13.426 / 13.688 |
| Heavy | 5548.163 | 1726.055 | 1444.391 | 4.989 / 17.805 / 16.509 |
| Heavy synchronized | 5498.799 | 1472.099 | 1273.863 | 5.057 / 18.107 / 18.269 |

In the synchronized case, the median per-trial maximum timer-work pulse fell
from **98.3985 ms** on the legacy backend to **8.4515 ms** on the public heap
service; the public wheel reached **7.3478 ms**. Synchronized p99 values were respectively
38.1683, 4.9631 and 4.4197 ms. The heap's synchronized p95 uses 6.11% of a 40 ms
tick budget; the wheel uses 4.97%. These are timer-work shares, not complete server
ticks including combat, visibility or packet processing.

**Decision: retain the production heap.** Within this controlled replay, it
reduces steady timer work by 49.01–73.29% relative to the old sorted-vector
backend. The equivalent public wheel saves another 13.65–16.49% of timer work:
114–281 ms over a simulated minute, or only 0.19–0.47 percentage points of the
mean single-thread tick-time budget. That is an elapsed-work budget equivalent,
not a measured reduction in whole-server CPU utilization. The wheel's small
absolute gain does not justify replacing the already verified kernel here.
It remains test-only; allocation-failure dispatch hardening and full production
integration would be required before promotion. Its memory result is not
uniformly smaller either.

These gains apply to identical combined-queue replays. In particular, real
recovery already uses a separate CTS queue, so the numbers must not be presented
as an observed incremental whole-game gain from only the remaining generic timer
migration. No 3000-client network capacity claim follows from this experiment.

Primary artifacts are under
`E:/AurigaBuilds/timer-retirement-20261203/players3000-final/benchmark`:
`summary.json`, `raw.jsonl`, `comparison.json`, `provenance.json`,
`frozen_sources/SHA256.json` and `shim/service_wheel_mapping.json`. The independent
`verify-benchmark.py` checks the 20 summary rows against all 180 raw rows,
recomputes medians/p95, verifies current/frozen source hashes and archived Git
blobs, and validates the generated wheel wrapper. `verify-final.py` includes its
result before writing the final integration proof.

## Verification

The final Release build and all 121 selected native regressions passed after the
integration corrections (37.41 seconds). First-run failures are preserved: a Party fixture lacked the
real `TagCharacter` archetype component, and an Affect fixture destroyed its fake
scheduler before global ECS teardown. Both fixture defects were corrected;
the latter was reproduced and verified with AddressSanitizer. One Unity validator
compile typo (`Inventory.Items` instead of `Inventory.Snapshot.Items`) was fixed
before the successful pinned compilation. No failed run is counted as a pass.

The first owned Unity attempt exposed a real production defect in delayed
DB-affect loading: a diagnostic log dereferenced the local payload after its
`unique_ptr` had moved into Schedule, crashing the test CH99 core. Logging now
precedes transfer. Deferred batches also capture full actor identity, preventing
a saved batch from being applied to a replacement character with the same PID.
A focused production-callback regression covers nonempty LOADING-to-GAME
delivery with an overwritten caller buffer, polling, cancellation/payload
release and recycled actor identity. The corrected Affect suite passes 6959
checks. All 33 active production payload-transfer sites were audited; no other
post-transfer dereference or retained raw payload alias was found.

Final caller review also caught an empty-string semantic regression in personal
quest timer completion and a PvP notification path that could cancel a
reentrantly published successor. Empty names retain their anonymous-timer
meaning, and cleanup now compares the expected reservation. Focused native
checks pass: Quest 697 and PvP disconnect 200. A retained Warrior mobility defect
also held an ECS State pointer across Sync, which can publish dungeon/position
callbacks and destroy its actor. Tick now snapshots values and reacquires the
matching live motion after Sync and rotation; it stops the original motion on
map change. Its actual inline-body fixture passes 221 checks, including
retirement, stopped/replaced motion, warp and true/false Sync returns.

Eight final AddressSanitizer executables pass with no sanitizer report: public
timer service 4153, Affect 6959, Horse 254, Party 101, Marriage 109, Spatial
58642, PvP disconnect 200 and Warrior mobility 221 checks,
**70639 checks total**. They instrument the relevant production
translation units plus the ECS map deadline runtime and, where linked, timer
services; shared supporting libraries remain Release builds. They are not a
fully instrumented GameServer. Source/header and runner-input hashes are verified
before and after each run; the final runs use `asan-*-verified` directories.
Every executable was rebuilt after the final mobility header change, retaining
earlier successful and failed attempts separately. The directly included
production PvP body is explicitly hashed too.

Unity `6000.3.27f1` compilation and the calendar regression validator pass in the
owned snapshot, with 2078 current code/assembly-definition hashes matching the
active project and 25 pinned package versions preserved. The portable Unity
patch was independently apply-checked against the captured task baseline.

The final owned `live3` flow passes **96 checks** with the final GameServer
binary: two independent TLS sessions, two advertised bootstrap redirects/eight
character lists, main/peer heights 77/-120, eight movement broadcasts, four
core/map warps, private-map creation and two private round-trip warps with the
server generation/teardown proof. Two positive player recovery updates gain
1570 HP each, 3018.31 ms apart. A native monster receives positive damage and
publishes DEAD/DELETE, 50.27 ms apart; the fixture sword is unequipped back into
the owned clone's inventory afterward.

The new generic-backend check observes AFFECT_STUN type 210 with its declared
30-second duration and natural removal after **29773.20 ms**, without a GM
remove command. This tests the general AffectSystem timer, not the separate CTS
three-second death-stun deadline. These are actual Unity network/session/codec
flows in the pinned Editor batch process; no rendered scene, client FPS or
3000-client crowd was measured. Individual pet, marriage and every delayed-skill
content path were not all played in Unity.

All five owned stack children stop without forced termination (expected exit
codes 0/1), and the owned SQL clone exits 0. Original HP/Z and three owned content
files are restored; endpoints are stopped. The normal database/installation and
VPS are untouched. `live1` retains the real crash evidence, and `live2` retains
the first corrected 96-check pass before the final caller/mobility review.
`final-verification.json` ties the final binary, native/ASAN counts, source hashes,
Unity pins, preserved workspace states, benchmark provenance and cleanup together.

## Scope and remaining gate

No gameplay packet, codec, handler layout, SQL schema or content format changes.
Unity changes are confined to the editor integration validator and its portable
delivery patch. Validation uses the owned package and SQL clone; normal local
installations and the VPS are not deployed. Primary pending changes and the
active Unity `/main` branch are preserved.

The world runtime remains owner-thread-only. Broader content/multiplayer
acceptance, actual crowd/VPS profiling and the deferred CH/zone architecture
remain separate work. Integer map formats, private-index encoding, terrain-file
decoding and interserver registration/peer policy are not pointer event backends.
