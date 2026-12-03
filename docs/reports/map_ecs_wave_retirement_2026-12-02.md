# Map event wave ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `4b29bb38`.
This checkpoint retires the remaining static map-1 Tanaka/Golden Frog population
controllers. Tick scheduling and adaptive worker improvements remain in place.
Dynamic zones, CH consolidation and parallel world mutation remain deferred.

## Implementation

`TMap1WaveEventState`, the two static controller instances, numeric `aliveVIDs`
sets and `Map1MassSpawnEvent_OnMobDead` are removed. `ecs::wave::State` owns each
controller's copied event metadata, map generation, retry state and complete
member entities. Spawned actors carry a `Member` relation with full controller
and map identities. The service directory is non-owning. Existing calendar/SQL
records remain the source of event activation and configuration.

The original tile grid and inclusive GM exclusion remain: 19 by 20 positions,
with four excluded points (maximum 376 candidates). Default wave size is 300;
a positive value0 overrides it and the requested count clamps to 1..1000, while
grid exhaustion can produce fewer actors. One-second population checks, a
five-second failed-fill retry and waiting for the whole previous wave remain.
Polling now stores an aligned ECS deadline instead of requiring an exact pulse
modulo. The inherited main loop can coalesce multiple heartbeats into one
character update; skipping that exact pulse previously could starve the waves.
A crossed deadline runs once and advances beyond the current pulse, without a
catch-up burst. The runtime extends the 32-bit pulse counter across wrap.
Event stop still cleans up promptly on the owner tick. Metadata reload and a
count/end-time adjustment do not replace an already living wave.

Controller/member/map generations and copied calendar data are revalidated
around spawn, lookup, notices and teardown leaves. A callback's Clear wins over
an outer activation replacement. Removing a Member can transfer/adopt an actor;
old cleanup rechecks its ownership afterward. Constructor observers can remove
or replace state without leaking the unpublished candidate. Cleanup continues
across throwing destruction callbacks and never adopts a same-VID successor.

The existing death/prune notification difference is retained. The monster death
hook releases its exact entity immediately; dead stones and raw purges release
through normal pruning, preserving the old map-clear notice behavior. In the
actual cloned catalog, Tanaka 5000 is MONSTER while Golden Frog 124 is STONE.
The original map-1 catalog is `tarsia_daily_boss`, hosted by channel 99/core 99;
no classic-map-name or monster-only assumption is used in the live test.

## Unity integration

The existing client calendar accepted LOAD messages but ignored individual
EVENT_STATUS updates. The production codec now reads that existing 37-byte
payload, and the calendar applies start/stop changes to the matching rows while
preserving other events and keeping the window closed until explicit opening.
Wire layouts, event enum values, SQL schema and source map/terrain files remain.

An asset-free production-dispatch validator covers calendar load/status,
unknown event IDs and malformed status payloads. The TLS validator observes the
same calendar state along with native actor create/delete packets for both
monster and stone waves. The four active Unity source changes remain pending
on `/main`; [a portable patch](../patches/unity_map_wave_calendar_2026-12-02.patch)
records this task's changes against the captured baseline.

## Verification

Artifacts: `E:/AurigaBuilds/map-wave-ecs-20261202`.

| Check | Final result | Evidence |
| --- | --- | --- |
| Native Release build | Passed after the callback and heartbeat deadline fixes | `build4-cadence-final.log` |
| Selected native regression suite | 100/100 passed, 17.97 s | `final-native.log` |
| Wave AddressSanitizer | 18,760 checks, exit 0, no sanitizer report, 43.56 s | `asan-wave/retry-cadence/exit.json`, `asan.log` |
| Feature-off syntax | Actual service TU after undefining ENABLE_EVENT_MANAGER, MSVC /Zs, exit 0 | `feature-off/retry-cadence/result.json`, `syntax.log` |
| Unity compilation and calendar validator | 6000.3.27f1, exit 0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Fresh two-client Unity TLS flow | 71 checks, success; 2 initial actors, 2 refill actors, 1 active reload, 2 independent stops, 4 status deltas | `live5/unity-proof/result.json`, `flow.log` |
| Login/movement/warp/private-map regression | 2 independent logins, 8 movement broadcasts, 4 cross-core warps, 1 private-map creation and 2 private-map warps | `live5/unity-proof/result.json` |
| Server proof and cleanup | ECS-only worlds on all 3 game cores, private instance 10000 verified; all 5 children stopped without force | `live5/unity-proof/stack.json` |
| Owned SQL cleanup | Both stop end-times persisted; exact original event rows and AUTO_INCREMENT restored; clone stopped with exit 0 | `live5/live-owner.json` |

The final ASAN build instruments 12 translation units and verifies their hashes,
four headers and its runner throughout the build/run. Existing Core/Lua/item/
vcpkg libraries remain linked; STL container annotations match those libraries.
Earlier passing 18,226/18,356-check results precede the final reentry/cadence
fixes and are retained as historical evidence. No earlier attempt substitutes for the final
native, sanitizer or local game flow.

The first TLS attempt entered the actual map but did not observe a wave. Source
inspection exposed the exact-modulo scheduling problem above; regressions now
cover permanently non-aligned heartbeat sequences, duplicate/late updates and
pulse wrap. The retries also record incoming calendar rows and actor identities.
The second attempt hit the existing map-1 same-HWID restriction: two sessions on
one host represented the same device. The guarded test now supplies distinct
logical test-device HWIDs around authentication; the production restriction is
unchanged. Subsequent diagnostics exposed a validator mistake: a DELETE before
the first ADD had been treated as proof of later shutdown. The final validator
captures delete counters after both actors are visible, requires a new DELETE
and actual absence for a stopped wave, and requires unchanged delete counts and
current visibility for the unaffected wave. Failed attempts and their complete
SQL/child cleanup evidence remain in `live1` through `live4`.

The final `live5` result passed. The refilled actors each had one DELETE before
their first ADD, confirming the historical-delete diagnosis. Each actual stop
then produced a new DELETE and matching inactive calendar state on both clients;
stopping Tanaka left the same frog visible. The final native binary SHA-256 is
`b0e9a898aeeab5b6d7eb0a1b29fee45083667b4faf0d96801fe9a492d1a4f90e`.
No source terrain, map regeneration files or ordinary SQL installation was
changed by this fixture.

## Scope

Native tests use the actual wave service and map/membership runtimes, with
controlled calendar, character spawn/destruction and notice leaves. The local
flow uses real native processes, an owned SQL clone and production Unity TLS
transport/codecs. It does not measure rendered scene/marker/UI appearance,
player combat kills, crowd performance or off-host/VPS capacity.

The normal server installation and VPS are not deployed by this checkpoint.
Warp/goto NPC proximity polling still uses `warp_npc_event` and
`LegacyCharEvents::warpNPC`; that is the next bounded retirement candidate.
Ordinary actor/account/session lifetimes still have legacy generic events.
Calendar persistence and ECS-owned encounter algorithms remain domain systems,
not parallel native map authorities.
