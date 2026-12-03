# ECS spawn/respawn retirement – 2026-12-02

Branch: `map-system-to-ecs`. Parent: `3f5415f7` (native map diagnostic retirement).

The map world already stored sectors, terrain and private-map lifetime in ECS,
but spawn population and respawn timing still used pointer-linked `REGEN` records
and generic `LPEVENT` callbacks. This change moves those records and deadlines
into a map-world-owned ECS service and links actual spawned actors by generation
handle.

## State and ownership

`ecs::MapWorld` owns `ecs::spawn::Runtime`. Its private EnTT registry stores
immutable definitions, population counts, schedules and exception rectangles.
`Definition` retains map generation, routing index, dungeon entity generation,
spawn kind/bounds, interval, capacity and existing gameplay flags. Public reads
return copied `Record` values, so callbacks cannot retain component references.
Access is owner-thread-only; mutation also observes the map read-scope guard.

`RegenOrigin` holds a typed spawn handle with registry identity and complete entity
generation. The global spawn/exception linked lists, heap-allocated `REGEN`
objects, per-rule `LPEVENT` timers and dungeon regen pointer lists/IDs are removed.
`regen_load`, `regen_do`, `regen_load_in_file`, `regen_reset` and `regen_free` remain
content-facing entry points backed by ECS. Dungeon cleanup erases its rules;
`MapDrained` clears records and exceptions for that exact map generation. A delayed
callback cannot operate on a same-index replacement or a reused dungeon entity.

## Population and callback safety

One logical slot represents a mob or a group's counted leader. Fill computes a
bounded deficit and reserves each slot before calling gameplay construction.
Immediate actor destruction can therefore return the slot without underflowing
or repeatedly refilling within the same call.

Actor-origin installation uses a transient `BeginLink(handle, actor)` and
`ConfirmLink(handle, actor)` handshake. Matching confirmation proves that the
reserved actor was linked even if an observer then throws or immediately destroys
it. The origin-destruction hook confirms that exact candidate before releasing
its slot. An older actor's destruction under the same spawn rule cannot confirm
the new candidate. An unconfirmed failure rolls back only its unused reservation;
a confirmed link retains correct accounting across exceptions or false returns.

Attempt contexts contain values and use stable indices across nested callbacks.
Initial fill of a different rule remains allowed when gameplay creates another
spawn rule during construction. A same-handle recursion cycle is blocked, and
the scheduler cannot recursively update itself. Erasure/recreation, callbacks
that install a new deadline and stale-origin releases validate full handles.

## Deadline behavior and compatibility

The deadline heap is an index over authoritative ECS timing state. Each entry
contains the spawn generation, schedule revision and tie-breaking sequence.
Replacing/resetting a deadline makes the previous entry inert. Idle updates do
not scan all definitions; bounded stale-entry compaction occasionally rebuilds
the heap from current schedules. Callback-created immediate deadlines are deferred
to the next scheduler update. A late pulse performs one fill and schedules from
that pulse, rather than replaying missed intervals in a burst.

Map/dungeon validation runs before deadline dispatch, before each fill attempt
and before automatic rescheduling. Explicit callback rescheduling takes priority
over the automatic interval. Deadline arithmetic saturates rather than overflowing.

The existing content format and entry-point policies remain:

- Global `time = 0` rules are disabled, including initial fill.
- Dungeon `time = 0` retains initial fill and one delayed attempt, followed by no
  automatic repeat. Persistent non-dungeon `regen_do` retains its unscheduled fill.
- One-shot spawning installs no persistent origin or recurring rule.
- Initial jitter, normal interval calculation, no-regen configuration and the
  existing `regen_do` suppression for maps 114–117 are retained.
- Global reset applies only to scheduled matching rules and ignores the rule
  currently processing, as the former event reset API did.
- Exception rectangles retain the previous absolute-coordinate behavior.

Out-of-range coordinates and negative/oversized intervals are rejected and logged
per row, allowing valid rows to continue. Unknown spawn kinds now log and skip the
invalid row instead of terminating the process. JSON field names, units and file
formats do not change.

The heartbeat calls `ecs::UpdateSpawns(pulse)` immediately after `event_process`.
This changes same-pulse ordering across subsystems: generic events now complete
before spawn dispatch, whereas respawns previously shared the generic event heap
and could interleave with other events. A death-disposal event at the exact same
pulse can free a slot for refill on that pulse instead of the next interval.
Stable tie order among spawn deadlines is retained; universal cross-system event
ordering is not claimed unchanged. The inherited tick policy and adaptive worker
implementation otherwise remain unchanged, and world mutation stays on the owner.

## Verification status

Artifact directory: `E:/AurigaBuilds/map-spawn-ecs-20261202`.

| Check | Observed result at this documentation checkpoint | Evidence |
| --- | --- | --- |
| Native Release build | Passed with MSVC/Ninja Release; final group-fixture rebuild passed | `build.log`, `build-final2.log` |
| Pure spawn runtime and selected native suite | 49/49 CTests passed in 10.10 s; spawn runtime has 92 checks | `tests.log`, `native-details.log` |
| Real native spawn lifecycle | 106 checks passed using real JSON loaders, mobs, death/disposal, deadlines, groups/group groups, dungeon clearing, exceptions and generation reuse | `native-details.log` |
| AddressSanitizer spawn/lifetime checks | 92 checks passed, exit 0, without sanitizer diagnostics | `asan-spawn/asan.log`, `asan-spawn/exit.json` |
| Changed Unity Editor validator compilation | Exit 0; no compiler error markers; both assemblies exist | `unity-compile.json`, `unity-compile.log` |
| Active Unity/snapshot code and packages | 2078 production code files and 25 pinned package versions match | `unity-compile.json` |
| Fresh Unity death/respawn and purge/respawn flow | Passed: 2 positive damage packets, death/removal, new monster VID, purge/removal and another new VID; IDs 1 → 19071 → 19072 | `normal3/unity-proof/result.json`, `flow.log` |
| Normal login/movement/warp/private-map regression | 64 checks passed overall: 2 TLS sessions, 8 movement broadcasts, 4 cross-core warps, one private-map creation and 2 private-map warps | `normal3/unity-proof/result.json` |
| Owned content restoration and process shutdown | Original regen hash restored; 3 ECS-only game worlds and instance 410000 entry/return proved in fresh logs; 5 child processes stopped without forced termination; SQL exited 0 | `owned-content-result.json`, `normal3/unity-proof/stack.json`, `normal3/live-owner.json` |

Only `Assets/Metin2/Editor/Metin2MapRuntimeLiveValidator.cs` changes in the active
Unity workspace. Its changed validator compiled using pinned Editor
`6000.3.27f1` and the existing Library. This is compilation of the modified
validator, not a clean rebuild of the entire project. Client runtime codecs,
packet layouts and gameplay input remain unchanged; SQL schemas do not change.
The modified Editor file remains pending in the active Unity Version Control
`/main` workspace alongside its pre-existing pending changes.

The optional Unity flow finds catalog monster 2062, uses existing `/weaken` and normal
melee input, observes death/removal and a new VID, then uses `/purge` and requires
another removal/new VID. It subsequently runs the existing normal network flow.
No dedicated production test packet or gameplay bypass is introduced.

The first live attempt used prototype 101, assuming the usual monster mapping.
Its actual cloned catalog row is a stone (type 2), and the packet trace proves
the server delivered it correctly. The validator correctly required monster type
0 and timed out. A read-only query of the verified SQL clone selected prototype
2062 (type 0, level 1, HP 100). First-attempt evidence is retained under `normal`.
The second attempt (`normal2`) recorded positive damage, death, deletion and a new
2062 VID in both packet traces, but the validator incorrectly rejected that new
VID because a pre-add reencode tombstone was in its historical delete set. The
validator now maintains current visibility separately and requires the old VID
absent together with a fresh visible VID after death/purge. The final retry uses
fresh `normal3` output. The prototype query made no SQL writes and stopped its
owned SQL process normally.

An initial fixture-launch guard also caught a Windows newline/hash mismatch
before starting servers. The helper now records the actual payload byte hash;
the owned original content was restored before retrying. Failed setup/build/live
logs are retained rather than treated as successful verification.

The runner temporarily replaces only the owned isolated package's map-41
`regen.json`, records original and fixture hashes and restores the archived
content during cleanup. It uses the owned cloned SQL instance on port 33317.
Ordinary local installations, their database and the primary server workspace
are preserved. Final byte hashes prove restoration of the original content, and
the final ownership records prove normal shutdown of all owned processes.

Pure tests include population capacity, immediate release, unlinked/confirmed
exceptions, candidate-actor matching, nested creation, owner/read-only guards,
zero intervals, stale generations, map/dungeon cleanup, deadlines/reset, late
updates, overflow and bounded stale queues. Final native and Unity results above
were obtained using the changed server and the corrected current-visibility
validator; earlier failed runs are retained as diagnostic evidence.
No fresh TLS crowd, rendering or target-VPS performance result is asserted here.

## Remaining architecture

Map-to-host routing still uses `CMapLocation`/`map_allow` and the fixed 64-map
interserver registration protocol. Integer content/network map indices remain.
CH consolidation, dynamic zones, split/merge, ownership transfer and parallel
world mutation are later checkpoints. Other generic gameplay events continue to
use the existing event engine; this change retires spawn/respawn timers only.
