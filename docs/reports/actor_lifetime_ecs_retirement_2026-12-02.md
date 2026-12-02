# Temporary world actor ECS lifetimes - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `845751da`.
This checkpoint retires idle NPC, ore and campfire lifetime events. It retains
the inherited tick/worker improvements and defers dynamic zones, CH process
consolidation and parallel world mutation.

## Implementation

`destroy_when_idle_event`, `kill_ore_load_event`, `kill_campfire_event`, the old
PlayerRuntime start APIs, and the Mining/DestroyWhenIdle character event slots
are removed. `ecs::actor_lifetime::State` holds independent kind slots with full
activity and source-map identities. The existing map-world activity registry
owns their payloads/deadlines; no new whole-world polling loop is introduced.

The original policy remains:

- Idle actors wait 300 seconds, then retry after another 300 seconds if fighting.
- Ore chooses one random duration in 420..900 seconds at activation. Repeated
  starts keep the same activity/deadline and do not draw another random value.
- A committed, published campfire lives for 40 seconds.

NPC party teardown arms idle lifetime; prototype setup arms ore before Show;
character teardown stops matching lifetime work. Idle supports the previous
mapless type-tagged actor case. Positive map indices bind a published full map
generation. Hidden/pre-Show actors retain their expiration policy. A transfer,
drain or recycled map/entity cannot be retired by the old task.

All external leaves revalidate source/task/race before continuing. Completion
detaches its own slot before destruction, then rechecks ownership, remaining
slots and source. An on-destroy callback that starts combat preserves the NPC
and schedules a fresh 300-second idle deadline. Explicitly published successor
work wins. A callback-created ore task is detected before drawing the old
activation's random value.

The production `typed_world::PreparedCampfire` helper is shared with the native
fixture. It captures the source map before the asynchronous item commit and
validates the actor, coordinates, race and source generation around Show and
timer publication. Failed/throwing Show cleans up the owned pending actor;
transfer or callback adoption preserves the new owner's actor. Item SQL,
transaction receipts and gameplay packet layouts remain unchanged.

## Unity integration and owned fixture

The active Unity 6000.3.27f1 validator adds an opt-in natural-lifetime flow using
production TLS, inventory dispatch and codecs. Its task-only source change is
recorded against the pending `/main` baseline in
[the Unity patch](../patches/unity_actor_lifetime_2026-12-02.patch).
The ordinary four-minute validator limit remains for other flows; this one
allows 20 minutes and its isolated Python runner allows 1500 seconds.

The owned package uses actual map41, `metin2_map_main_razor93`, with the original
terrain. A dedicated-account quest spawns ore20047 and a two-NPC group65000
(leader9001/member9002). Unity clicks the leader; the quest purges it through
normal character/party teardown, arming the surviving NPC's idle deadline.
Campfire item10/1592 is granted through the production GM command and used
through the ordinary typed item request. Its SQL-committed consumption and
the resulting campfire12000 are observed on the network.

Both clients capture full actor VIDs, current visibility and DELETE counters
after the live baseline. They wait for natural expiry, without shortened server
delays. The live bounds allow two seconds for initial observation/command delay
and up to 30 seconds for late delivery; native tests pin exact pulse deadlines.
Observed durations are functional evidence, not a throughput or latency
comparison. Normal movement, cross-core warp and private-map regressions follow.

## Heartbeat drift found by the live check

The first natural-lifetime run observed the campfire after 47.723 seconds,
although its deadline was the correct 1000 pulses (40 seconds at 25 Hz). The
idle actor then missed the 330-second live bound. Both client sessions and all
owned processes were cleaned up; quest rows/content were restored and campfire
item count returned to its baseline. This failed run is retained in `live1`.

An isolated probe compiled the actual inherited `Core/heart.cpp`. With a 25-Hz
configuration, a ten-second run delivered 20.999 pulses/s without added work;
requesting an additional 8-ms sleep per iteration reduced it to 15.678 pulses/s.
Windows sleep quantization is visible in those measurements. The original loop
started each sleep from the current time, discarding oversleep and processing
time instead of preserving the previous deadline. Its late branch also added
one extra pulse to the elapsed whole intervals.

The heartbeat now advances fixed consumed boundaries, waits until the next
boundary and reads the clock again after waking. Elapsed whole intervals are
counted once, fractional phase is retained, and the existing 30-second catch-up
cap still drops older backlog. A small production timing helper supports
deterministic regression checks; the public HEART layout remains unchanged.
The actor-lifetime implementation and its 422-check ASAN inputs are unchanged
by this clock fix. The final stack rebuild includes GameServer, Database and
LoginServer because they share the core clock library.

| Isolated 10-second heartbeat probe | Before | After |
| --- | ---: | ---: |
| No added work | 20.999 pulses/s | 24.976 pulses/s |
| Requested 8-ms sleep per iteration | 15.678 pulses/s | 24.987 pulses/s |

The after runs each consumed 250 pulses in approximately ten seconds. These
measure the real core pacing implementation, not game throughput or client FPS.
Raw data, original/fixed source copies and their hashes are in
`heart-probe/comparison.json` and its referenced artifacts.

## Verification

Artifacts: `E:/AurigaBuilds/actor-lifetime-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Final native Release build | GameServer, Database and LoginServer passed after heartbeat fix | `build4-heart.log` |
| Selected native regression suite | 103/103 passed, 18.51 s | `final-native.log` |
| Heartbeat regressions | Exact/early/late ticks, oversleep/processing phase, capped backlog and quantized 10..900-second runs | `HeartTimingTests.cpp`, CTest `heart_timing` |
| Actor lifetime AddressSanitizer | 422 checks, exit0, no report, 95.38 s | `asan-actor/retry-final/exit.json`, `asan.log` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Natural two-client lifetimes | 79 checks; fire40.031 s, idle300.017 s, ore692.645 s; fresh DELETE/current absence on both clients | `live2/unity-proof/result.json`, `flow.log` |
| Map regression | 8 movement broadcasts, 4 core warps, 1 private-map creation and 2 private-map warps | `live2/unity-proof/result.json` |
| Native generation/cleanup | ECS-only worlds on 3 game cores; private-map410000 round trip; all 5 children stopped without force | `live2/unity-proof/stack.json` |
| Owned fixture cleanup | 5 content files and dedicated quest rows restored; campfire count0→grant/use→0; SQL stopped with exit0 | `live2/live-owner.json`, `owned-content-result.json` |

ASAN instruments 13 translation units, watches 12 headers including the actual
PreparedCampfire helper, and hashes four integration sources. All 29 source/
header inputs and runner/manifest/response files remained unchanged. Existing
Core/Lua/item/vcpkg libraries remain linked; STL annotation options match them.
The first fixture compile's explicit enum cast and the manager fixture's
controlled pulse-clock linkage were corrected. Earlier failed build artifacts
are retained separately from final passing evidence.

The final `live2` GameServer binary SHA-256 is
`742da285d104b7aa7ec3220b67e83c4cc487ce2abb242a8b2ffc30b4912b3fd2`.
All three natural expirations retained their original one-shot actor VIDs and
removed them from both clients. No server lifetime was shortened for the test.
Compared with `live1`, the same campfire flow changed from 47.723 s to 40.031 s
after the heartbeat fix. Item consumption used the real grant/use/SQL path;
the test account retains its normal operation receipts and cooldown history.
The main server workspace remains on `main` with its pending changes preserved;
the active Unity workspace remains on `/main` with this validator edit pending.

## Scope

This does not retire ordinary death/stun/recovery, actor actions, personal
quest/session timers or the separate ground-loot ownership table. Dynamic zones
remain behind the broader content/multiplayer acceptance gate. The fixture
uses headless Unity and does not verify rendered scene appearance, FPS, crowd
combat or off-host/VPS capacity. The normal server installation and VPS are not
deployed by this checkpoint.

Clock verification uses the current 25-Hz GameServer startup. The existing
independent configuration/startup alignment for other GameServer rates is a
separate issue. Stalls beyond the retained 30-second catch-up cap still discard
pulse time. The shared clock change affects Database and LoginServer pacing as
well; all three are rebuilt and used in the isolated integration flow.
