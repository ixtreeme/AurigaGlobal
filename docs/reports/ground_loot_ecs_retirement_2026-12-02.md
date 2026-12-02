# Ground loot ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `05c4d554`.
This checkpoint moves ground item runtime ownership, claims, reservations and
expiry to ECS. It retains the tick scheduler/adaptive worker work and does not
start dynamic zones, CH consolidation or parallel world mutation.

## Runtime ownership and deadlines

The anonymous owning `Loot()`/`Entry` table and the one-second full loot scan in
`TypedLoot.cpp` are removed. A separate non-spatial `ecs::ground_loot::State`
entity owns the grant, original map generation, visual entity generation,
reservation payload, durable item identity and pending operation. VID and
currency-operation dictionaries contain only full controller handles. The
currency replay lookup no longer scans every ground item.

The separate controller is deliberate: map teardown detaches ground visuals,
and raw visual destruction must not forget a pending item-store result. A
confirmed off-map owned drop is expired through the existing SQL escrow path;
a failed write leaves its item at the authoritative owner. No hidden reservation
is shown before its successful commit. A recycled map index cannot accept an
old reservation. Terminal service/controller destruction is infrastructure
teardown, not a supported cancellation of an outstanding SQL operation.

Claims and expiry use the existing activity registry. A non-owning wall-deadline
heap and one shared activity bridge retain the previous steady-clock policy
after a heartbeat stall that drops more than the 30-second catch-up cap. The
bridge checks the next deadline at most one second apart while work exists;
it does not scan all loot or poll every item. Exact already-due activity tasks
keep their dispatch, and pending SQL work pauses its deadline task. Refused
owned cleanup retries after one second without a catch-up burst.

Default claim/lifetime remain 60/300 seconds; explicit quest claims remain
10 seconds and gathering reservations retain their configured claim duration.
Full controller, visual, map, task and operation identities fence callbacks.
The pending ticket is established before a grant leaf can complete inline.
Owned plan/commit callbacks have separate one-shot guards so replay cannot
unlock a newer operation on the same player session.

Constructor removal/exception/field changes, visual transfer/adoption, throwing
claim/expiry leaves, worker planning exceptions and inventory-output exceptions
have dedicated regressions. Callback continuations use copied state rather
than retaining component references. Public access keeps the owner-thread and
read-only traversal guards. SQL schema, run fences, packet layouts, codecs,
inventory admission and item-domain planners remain unchanged.

## Unity integration

The active Unity 6000.3.27f1 live validator adds an opt-in two-client ground-loot
flow. It uses production TLS, ground packet dispatch/codecs, inventory snapshots
and normal pickup/drop requests. Its portable delta against the captured active
workspace baseline is in
[the Unity patch](../patches/unity_ground_loot_2026-12-02.patch).

An owned quest spawns one control NPC on map 41. Clicking it creates a real
10-second claimed material stack and an untouched five-minute stack. The second
client must receive a refusal while the claim is active, then both clients must
receive the natural claim clear before pickup credits that second inventory.
A production GM grant supplies one campfire item; ordinary drop/pickup moves
the same concrete instance between players, and its second drop expires
naturally through SQL. Neither server delay is shortened for the fixture.
Both clients require fresh DELETE packets and current absence. Movement,
cross-core warps and a private-map round trip follow.

The test package/SQL clone and marked source snapshot live on E:. The normal
installation, primary server workspace and older Unity workspaces are preserved.
The active Unity validator change remains pending on Plastic `/main`.

## Verification

Artifacts: `E:/AurigaBuilds/ground-loot-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Final native Release build | GameServer, Database, LoginServer and selected test targets passed | `build5-final.log` |
| Selected native regression suite | 109/109 passed, 18.81 s | `final-native.log` |
| ECS lifetime AddressSanitizer | 612 checks, exit0, no report, 53.54 s | `asan-service/final-frozen/exit.json`, `asan.log` |
| Actual TypedLoot integration AddressSanitizer | 630 checks, exit0, no report, 72.04 s | `asan-integration/final-frozen/exit.json`, `asan.log` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Two-client natural ground-loot flow | 97 checks; stranger refusal, claim clear at 10.045 s, SQL-backed pickup, two owned drops and same-instance cross-player pickup | `live1/unity-proof/result.json`, `flow.log` |
| Natural lifetime | Memory loot 300.050 s; owned loot 300.184 s; fresh DELETE/current absence on both clients | `live1/unity-proof/result.json` |
| Map regression | 8 movement broadcasts, 4 core warps, 1 private-map creation and 2 private-map warps | `live1/unity-proof/result.json` |
| SQL intermediate state | Instance 4300151535 transferred from PID 18 to 19; after its second drop it was active in escrow (storage 7) with a ground link | `live1/sql-escrow-before-expiry.json` |
| SQL final state | The same instance is destroyed and its durable ground link is absent | `live1/live-owner.json` |
| Native generation/cleanup | ECS-only worlds on 3 game cores; private-map 410000 round trip; all 5 children stopped without force | `live1/unity-proof/stack.json` |
| Owned fixture cleanup | 4 content files restored/removed, dedicated quest rows removed, SQL stopped with exit 0 | `live1/live-owner.json`, `owned-content-result.json` |

The service sanitizer instruments 13 translation units; the integration
sanitizer instruments 15, including the actual TypedLoot and SpatialService
implementations. Each watches 12 headers, with additional integration input
hashing in the latter. Only the final frozen-input runs are counted. The first
development sanitizer exposed an EnTT post-constructor assertion when an
observer removed a newly emplaced component. Production State/VisualLink and
ground-view creation now use the storage insertion API before revalidation.
Later intermediate runs with changing input hashes were discarded and repeated
against immutable sources/runner inputs. Existing Core/Lua/item/SQL/vcpkg
libraries remain linked; this is not a fully instrumented whole-server build.

The final GameServer binary SHA-256 is
`cd87ae11343ee0d643eeb76cb8be10781fd71fed7b6c28b580cac79f2012e730`.
The two dedicated accounts started with zero active campfire items and ended
with zero. Their material count changed from 0 to 3 through the intended claimed
loot pickup. Normal item operation receipts, the destroyed test instance and
the successful material grant remain in the owned clone; this does not claim
restoration of every SQL row or sequence. Temporary quest state/content is
restored separately. No normal-installation or VPS deployment occurred.

## Scope

This completes the ground-loot runtime/table checkpoint, including ordinary
grant drops, gathering reservations, persistent owned drops and currency intents.
It does not replace item-domain SQL ownership or ordinary actor/account/session
timers. The existing per-player refusal/drop throttles are account/action state,
not an owning map/loot backend. Broader content and multiplayer acceptance still
gate dynamic zones. The headless TLS fixture does not establish rendered scene
appearance, FPS, crowd-combat throughput or off-host/VPS capacity. Deployment to
the normal installation and VPS is separate.
