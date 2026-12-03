# Warp/goto NPC ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `c4ca5a61`.
This checkpoint moves proximity-driven warp/goto NPCs off the generic event
engine. Existing tick scheduling and adaptive worker improvements are retained.
Dynamic zones, CH consolidation and parallel world mutation remain deferred.

## Implementation

`warp_npc_event`, `FuncCheckWarp`, `StartWarpNPCEvent`, the `WarpNPC` character
event slot and `LegacyCharEvents::warpNPC` are removed. A gate carries
`ecs::warp_trigger::State` with its exact ECS activity and source-map handles.
The existing map-world activity registry owns payloads and deadlines; its heap
dispatches only due work, without a new full-registry gate scan or legacy bridge.
Prototype setup arms the gate and character teardown stops it. Raw component
removal, entity destruction, map draining and stale generations also cancel the
matching activity. Finish/rollback callbacks preserve a separately published
successor instead of deleting a reused numeric identity.

Polling retains `max(1, passes_per_sec / 2)` pulses (12 pulses at 25 Hz), with its
first deadline relative to activation. Late dispatch schedules the next poll
from the current pulse, without a burst of missed scans. An unplaced gate stops
at its first poll. The existing `EvWarpBegin` notification is retained.

The original admission checks remain: a character/player in the same live map,
approximate distance at most 300, compatible nonzero empire, anti-hack admission
and item/action admission. WARP coordinates are absolute global tiles; GOTO
coordinates add the source map's base and use local Show/Stop. Parsing bounds
the name token and widens coordinate arithmetic before narrowing to int32.

Each dispatch copies the gate's position, type, name and empire, and captures
full recipient membership. Callbacks revalidate these identities before any
further mutation. A same-map configuration change aborts the current fan-out
and is picked up by the next poll; retirement or supersession stops the old task.
After GOTO's Show, Stop runs only if the expected movement revision, cleared
timing/destination and exact destination/map still match. A newer callback
command, including one without a MovementDestination, retains ownership.

## Unity integration and owned fixture

No packet layout or gameplay client handler changes are required: this uses
the existing movement, character delete/add, warp and login codecs. The active
Unity 6.3 validator now has a guarded opt-in flow that approaches both gate kinds
with ordinary movement packets. Its task-only source change is captured in
[the Unity patch](../patches/unity_warp_trigger_2026-12-02.patch), against the
exact pending `/main` baseline.

The isolated package uses the actual map41 (`metin2_map_main_razor93`, base
921600/204800) on channel99/core99, port50078. Existing SQL prototypes are WARP
10001 (native type3) and GOTO10501 (native type9). The owned SQL clone temporarily
renames `name`, `locale_name` and the selected `locale_name_en`; only its map41
NPC/regen files are replaced for the fixture. The original source terrain
remains in use; the checked tiles are
walkable with attribute0.

Players begin at 986600/271100, outside both 300-unit radii. GOTO is at
987200/271100 and leads to 986400/271100. WARP is at 986000/271100 and leads to
286800/542400 on map63, port50056. The observer remains outside both radii.
The flow checks exact gate race/type/positions, an idle interval, a distinct
GOTO self DELETE/ADD position reset without a connection transfer, then an
automatic WARP packet and successful login on the destination core. Only after
that trigger does an explicit GM warp return the actor for ordinary regressions.

## Verification

Artifacts: `E:/AurigaBuilds/warp-trigger-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Final native Release build | Passed with final service and fixture source | `build2-final.log` |
| Native regression suite | 101/101 passed, 20.49 s | `final-native.log` |
| Trigger AddressSanitizer | 905 checks, exit0, no sanitizer report, 109.74 s | `asan-trigger/retry-final/exit.json`, `asan.log` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Fresh Unity TLS trigger flow | 87 checks; local GOTO reset, automatic cross-core WARP and explicit return verified | `live2/unity-proof/result.json`, `flow.log` |
| Movement/warp/private-map regression | 8 movement broadcasts, 4 ordinary cross-core warps, 1 private-map creation and 2 private-map warps | `live2/unity-proof/result.json` |
| Server generation/cleanup | ECS-only worlds on 3 game cores; private instance410000 round trip; all 5 children stopped without force | `live2/unity-proof/stack.json` |
| Owned fixture cleanup | Exact original prototype rows and 2 content files restored; SQL clone stopped with exit0 | `live2/live-owner.json`, `owned-content-result.json` |

ASAN instruments 13 translation units: the trigger fixture/service, the real
activity service and all ten map runtime units. Seven relevant headers and the
runner/manifest/response files are hash-checked throughout. Existing Core/Lua/
item/vcpkg libraries remain linked; STL container annotation options match
those libraries. The initial test compile's missing direct movement-component
include was fixed; that failed build is retained separately and does not stand
in for the final successful native/ASAN runs.

The first TLS attempt validated gate type/positions but timed out waiting for
the intended GOTO destination. Its fixture had changed only the base name
fields; `ENABLE_MULTI_NAMES` selects English for the server's gate name. The
native log confirmed that the original English coordinate strings were still
loaded. The retry changes and restores that selected field too, while keeping
the tested C++ binary unchanged. `live1/live-owner.json` records complete
prototype-row/content restoration and SQL shutdown for the failed attempt.

The final `live2` flow passed with binary SHA-256
`00ad82ae725e473baabeeb2c4e4f458d183bcf4e4d422d897d68e444cea6e589`.
It observed the gates outside their radius, sent ordinary movement, received
the distinct GOTO destination after a new self DELETE, and reconnected using
the automatic WARP packet. The observer remained on the original map. The
normal four-warp/private-map regression then completed. These are isolated
functional checks, not a latency or throughput comparison against a baseline.

## Scope

Native fixtures execute the production trigger service, activity queue and
map/membership generations with controlled admission, movement and subscriber
leaves. The Unity flow uses real native processes, an owned SQL clone and the
production TLS transport/codecs. It does not measure rendered scene appearance,
FPS, crowd combat, off-host/VPS capacity or parallel world mutation.

The normal server installation and VPS are not deployed by this checkpoint.
Ordinary actor/account/session events and separate loot/item domain state are
outside this trigger retirement; neither is a second native sectree backend.
