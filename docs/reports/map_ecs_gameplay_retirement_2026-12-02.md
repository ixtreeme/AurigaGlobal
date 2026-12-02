# ECS map gameplay retirement – 2026-12-02

Branch: `map-system-to-ecs`. Parent: `7e88f5c9` (ECS spawn/respawn retirement).
This checkpoint passed the widened native suite, pinned Unity compilation,
fresh local TLS gameplay checks and seven sanitizer test groups. It has not been
deployed to the primary local installation or VPS.

The preceding checkpoints removed native map/sector storage, diagnostic facades
and pointer-linked spawn rules. Map-owned gameplay still retained generic-event
payloads, raw controller pointers or mutable runs indexed only by an integer map
or public run ID. This change moves that state and its lifecycle into ECS, with
full map and controller generations checked at callback boundaries.

## State and retirement scope

`ecs::MapWorld` now owns `ecs::activity::Runtime`, a private EnTT registry for
activity payloads, handlers and timing state. Its deadline heap indexes ECS
schedules rather than owning a second copy of gameplay state. Handles include
runtime identity and the complete entity generation. Payloads carry a captured
`MapHandle`, an optional owner entity, a typed activity slot/kind and value state.

The migrated map gameplay includes:

- War maps, arenas, battle-arena and OX controllers and their map lifecycle waits.
- Dungeon and wedding cleanup, and the dungeon content controllers' phase waits,
  replacing their `LPEVENT` fields, event payloads and event-owning side maps.
- Quest server timers and delayed whole-map warps. Timer entities retain their
  typed quest runtime generation; completion/invalidation releases the matching
  manager entry and VM state. Quest-facing entry-point names remain usable.
- Dungeon UI runs, pending archived results and PC recruitment state, together
  with mission dungeon runs. Active map directories are non-owning. Archived
  unsaved results remain ECS records so confirmed late loot reaches the original
  run and durable persistence can finish after map retirement.
- Caravan, Spy and Eclipse/ICC runs, their participant/actor relations, phase
  state and encounter runtime ownership. Public run IDs or PIDs can still index
  controller entities for lookup/reconnection; they do not own mutable runs.

Domain encounter/path algorithms remain in their corresponding ECS-owned run
state; this does not replace every story/raid update with an activity callback.
The boss algorithms retain polymorphic objects attached to the ECS run; they
do not bridge back to a native map or an independently owning run directory.
The migration removes the parallel owning controller/run backends, rather than
renaming them or introducing another facade beside ECS.

## Generations and callback boundaries

Map-owned work captures the original map generation and owner entity. A retired
map index or recycled controller entity cannot acquire an old activity, pending
warp, completion notification, actor relation or run. Dungeon activity slots
store typed activity handles on the dungeon entity. Schedule/cancel/finish paths
check exact owner, map and slot identity before publishing or removing a slot.

Lifecycle entry/completion/reset notifications carry the captured `MapHandle`
through their sink fan-out. A first sink that retires a map cannot cause later
sinks to credit its same-index successor. PC enumeration and delayed warps
revalidate source membership and map generation around callback-bearing leaves.

Controller teardown detaches the public lookup before callbacks, marks the
original record closing and keeps leased state alive until nested callers
unwind. Callback-created successors retain their own actor relations and state.
Spy NPCs and cinematic locks retain a full controller entity, while runtime
queries also validate the current map generation. A reconnect keeps the PID's
active encounter, but an outer call cannot adopt a newly connected PC entity.
Eclipse source runtimes are detached as their owning run retires; encounter
callbacks retain controller identity instead of resolving a bare public run ID.

ECS construction publication is revalidated after observers run. Where a
constructor observer may remove or destroy the new component, public storage
publication avoids EnTT's unconditional post-signal component-reference lookup.
Removal, replacement and recursively published successors have dedicated state
regressions; an outer constructor does not overwrite the callback's winner.

## Deadline behavior and ordering

The activity runtime dispatches deadline copies and does not retain component
references across callbacks. Explicit cancel/reschedule wins over an automatic
repeat. Value-state changes persist without canceling the callback's repeat.
Finishing erases the original task before invoking its cleanup callback, so
reentrant cleanup can cancel another task or create a successor safely.

Deadline ties are stable within the activity heap. Invalid owner/map generations
are canceled; stale queue revisions are inert and bounded compaction limits the
index. Late updates dispatch once and repeat from the current pulse, without a
catch-up burst. Newly scheduled callback-time work is deferred to a subsequent
update; recursive updates are blocked and deadline arithmetic saturates.

The owner heartbeat now runs:

1. Existing generic `event_process` callbacks.
2. ECS map activities.
3. ECS spawn/respawn dispatch.

The old map gameplay/respawn events shared the generic heap and could interleave
with other events at the same pulse. Stable ordering inside each ECS queue does
not preserve that former cross-subsystem ordering. For example, an actor's
generic death-disposal callback can free a population slot before the same
pulse's respawn pass, allowing refill that pulse instead of another interval.
Existing gameplay delays, spawn interval/jitter and late-update policies are
separate from this ordering change and are retained where applicable.

World mutation still runs serially on the owner thread. The inherited tick and
adaptive worker algorithms remain in place; ECS ownership records do not make
parallel writes to the shared actor registry safe. No zone worker mutation,
adaptive split/merge or CH process consolidation is introduced here.

## Verification status

Artifact directory: `E:/AurigaBuilds/map-gameplay-ecs-20261202`.
Final evidence below covers the current source, with the gameplay limits stated
after the table. No claim of every content path being played is made.

| Check | Observed result at this documentation checkpoint | Evidence/status |
| --- | --- | --- |
| Earlier selected native regression suite | 64/64 passed before the final Spy/Eclipse changes | `first-live-tests.log`; final suite below supersedes it |
| First fresh Unity local flow | 90 checks passed, including respawn, delayed village warp and arena 2+2+2 | `normal/unity-proof/result.json`; final flow below supersedes it |
| AddressSanitizer activity kernel | 77 checks passed | `asan-activity` |
| AddressSanitizer Dungeon UI state | 17 checks passed after safe constructor publication fix | `asan-state-tests/DungeonUiRuntimeTests-retry2` |
| AddressSanitizer Caravan state | 544 checks passed | `asan-state-tests` Caravan run evidence |
| AddressSanitizer Lost Castle state | 22 checks passed | `asan-state-tests` Lost Castle run evidence |
| AddressSanitizer mission dungeon state | 19 checks passed | `asan-state-tests` mission run evidence |
| AddressSanitizer Spy state | 108 checks passed, exit 0, without sanitizer diagnostics | `asan-state-tests/SpyQuestStateTests-final-verified/asan.log`, `exit.json` and immutable `run.cmd` |
| Final widened native build and regression suite | Release build succeeded; 96/96 CTests passed in 14.62 s | `build17.log`, `build18-spatial.log`, `tests.log`, `final-tests-run2.log` |
| Final Unity compilation | Editor 6000.3.27f1, exit 0, no compiler-error markers; 2078 source files and 25 pinned packages match the active workspace | `unity-compile.json`, `unity-compile.log`; only the Editor validator changed |
| Final Unity TLS gameplay flow | 126 checks passed; respawn, movement, cross-core/private warps, delayed village warp, arena, Spy offer/cancel and raid entry/start/reset/rejoin/return | `normal2/unity-proof/result.json`, `flow.log`, `stack.json` |
| AddressSanitizer Eclipse controller/source runtime | 35 checks passed, exit 0, no sanitizer report | `asan-state-tests/EclipseRaidStateTests-retry2` |

An earlier Dungeon UI sanitizer attempt stopped on EnTT's debug assertion after
an `on_construct` observer removed the just-published component. The publication
path was corrected; the unchanged regression suite passed on a fresh sanitizer
retry. Earlier failed build/fixture attempts remain diagnostic evidence, not
successful verification. The first widened suite exposed an obsolete Spy
visibility fixture that supplied only a PID. Its owner-only assertions were
retained with a real controller/runtime, and drain/index/controller reuse cases
were added; the final 96-test rerun passed.

The final live flow observed three different respawn VIDs, positive native
damage, eight movement broadcasts and four cross-core warps. It created a map-41
private instance and returned through a quest server timer plus delayed village
warp. Two arena participants entered, received opponent-specific duel packets
after the countdown and returned. Spy offer/cancel was repeated with a fresh
nonce; an old cancellation did not close the replacement offer. The real authored
map-430 fixture hosted a private raid: encounter one spawned boss VID 19092,
reset removed it, and leave/rejoin/leave retained run ID 1.

All three game worlds reported ECS-only maps. The five owned server children
stopped without forced termination; the verified SQL clone on port 33317 exited
0. All 18 temporary fixture/configuration files were restored or removed and
the created raid directory was removed. Source/built/tested binary agreement
is recorded by `delivery-verification.json`. The normal server installation,
primary branch and active Unity runtime source were preserved.

Native fixtures exercise production services and real ECS lifecycle state,
including stale owner/map generations, reentrant cancellation/teardown, callback
replacement and constructor observer behavior. Domain algorithm tests and real
Unity entry/combat/return flows cover different risks; neither substitutes for
the other. No fresh 300/400-player TLS crowd benchmark, rendering result or
on-VPS performance/capacity claim is made by this retirement checkpoint.

The live work uses an owned isolated server/content package and SQL clone;
normal installations and the primary server workspace are preserved. Temporary
content/configuration changes, source parity, the pinned Unity Editor and normal
shutdown/restoration must be recorded with the final Unity result. Packet
layouts/codecs, SQL schemas and existing LZO/terrain file formats are unchanged.
This checkpoint does not require a new gameplay wire protocol.

## Remaining gates and architecture

**Dynamic zones have not started.** The code-retirement checkpoint and its
targeted native/Unity/sanitizer checks are verified. The user's gate still applies
to broader acceptance: full Caravan travel, the complete Spy story, complete
raid boss kills, guild-war/OX/wedding multiplayer sessions and the full dungeon
content matrix were not played through in Unity here. Their production services
and encounter algorithms have native coverage; that is distinct from full local
multiplayer acceptance. Keep zone implementation deferred while closing those
remaining gameplay checks. VPS capacity and a fresh 300/400-player TLS load run
also remain unmeasured by this checkpoint.

The retained general event engine still serves actor-, session- and account-owned
work, including PC quest timers. Those timers are not a second map storage or
controller authority. Their migration, if needed, is separate from this map
retirement scope. Platform/content file I/O and integer gameplay/content APIs
also remain intentionally usable.

`CMapLocation`/`map_allow`, map-to-host routing and the fixed 64-map interserver
registration packet are retained. The capacity limit requires a coordinated
GameServer/Database registration change, rather than a new meaning for map IDs.
The current template/instance integer encoding (`template * 10000 + slot`) stays;
a separate `TemplateId`/`InstanceId` representation is deferred. Full internal
handles validate the current runtime lifetime and are not persisted identities
across process restarts.

After the retirement gates close, zone ownership must first define command
validation, transfer barriers, boundary snapshots and an actual storage/commit
strategy. An owner flag alone cannot authorize concurrent shared-EnTT writes.
Only then should worker mutation, adaptive zone split/merge, the worker pool's
zone scheduling and CH/core consolidation proceed. The agreed target remains
one GameServer process per CH with dynamic zones and a shared worker pool.
