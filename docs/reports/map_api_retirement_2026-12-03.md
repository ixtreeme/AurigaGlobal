# Map population and visibility adapter retirement - 2026-12-03

Branch: `map-system-to-ecs`. Parent: `c993bf8b`.

## Audit and scope

The audit of map/sector runtime, spatial/warp/routing paths and map-owned
dungeon, arena, story and raid controllers found no second native map owner or
parallel sector storage. These paths already use ECS state and generation-aware
directories. C-prefixed controller names, numeric content/save/warp identities
and gameplay disposal hooks are not evidence of a separate map backend.

Two concrete compatibility remnants were still removable:

- `SpatialService::UpdateSectree` only forwarded to `VisibilitySystem::Refresh`.
  Its production building, movement and ground-loot callers, native fixtures and
  benchmark callers now call Refresh explicitly. The forwarding API is deleted.
- `MapWorld::GetMonsterCountInMap`, `PurgeMonstersInMap` and `PurgeStonesInMap`
  traversed ECS membership but accepted integer map indices. The BattleArena
  callback already held a validated full map handle, yet called these methods
  five times through a second lookup. Their old functors and the redundant
  `std::map<entity, entity>` count collection are removed.

The new stateless `ecs::map_population` core receives the map runtime, actor
registry and complete map handle. Purge keeps a copy of the disposal callback
while it traverses actors. The small production binding supplies the existing world
and character-manager disposal operation. It creates no registry, population
table, map-index directory or replacement runtime. BattleArena uses its captured
`payload.map` directly and keeps its existing callback lifetime checks.

Population policy is preserved: count includes characters whose type is MONSTER,
including monster pets; a missing type retains the historical MONSTER fallback.
Monster purge excludes ordinary pets and, under the existing feature flag, new
pets. Stone purge follows `TagStone`, independently of the character type.
Traversal revalidates captured actor and sector generations; new actors and a
replacement map at the same integer index cannot join an old purge.

The count no longer builds a per-monster tree collection. Query snapshots still
allocate, and no new latency, CPU, RSS or player-capacity claim is made here.
Obsolete Warp/visibility migration comments are corrected. The protocol Warp
handler remains the transport entry point into `MovementSystem::WarpEnd`.

## Verification

Artifacts: `E:/AurigaBuilds/map-api-retirement-20261203`.

Focused native tests pass: population 88 checks and Arena lifecycle 585 checks.
The new population fixture exercises actual runtime, membership, cursor and
selection predicates. It covers missing/stale/cross-world handles, actor reuse
and transfer, map retirement/republication during both purge kinds, changed pet
status, self-replaced disposal callbacks, exceptions, worker rejection and
read-only mutation refusal. Arena progression tests record the complete map
handle and stop after purge-time retirement before a later stone purge.

All three AddressSanitizer executables pass without sanitizer reports:
population 88, Arena 585 and Spatial 58642 checks, **59315 total**. They instrument
the corresponding core/gameplay/spatial translation units and the ECS map
runtime; shared supporting libraries remain Release builds. The small production
world/disposal binding is compiled in GameServer, not instrumented by these
isolated executables. All 32 watched header/included input hashes and runner
inputs are checked for immutability. Failed initial dependency/compile attempts
are retained separately; they are not counted as passed tests.

Pinned Unity `6000.3.27f1` compilation and calendar validation pass with 2078
current code/assembly-definition hashes matching the owned snapshot and 25
package versions preserved. No Unity runtime, packet, codec, SQL schema or content
format change is required by this internal server refactor.

The final Release build and all **122 selected native regressions pass**
(27.99 seconds). This includes the new population test, expanded Arena
lifecycle, spatial/visibility, building/ground-loot, AI/worker/deadline,
private-map, terrain and routing regressions. The source boundary rejects both
removed API families and their old collector functors.

The final owned `live1` Unity TLS flow passes **96 checks** with the final
GameServer binary. Two independent sessions cover advertised login routing,
main/peer position heights, recovery, positive NPC damage/death/delete, natural
general-affect stun expiry, eight movement broadcasts, four core/map warps and
private-map creation/round trips with generation/retirement proof. This uses the
real pinned Unity network/session/codec implementation in Editor batch mode;
no rendered scene, client FPS or crowd-capacity measurement was performed.
Full BattleArena waves and ground-loot expiry were not replayed in Unity for
this checkpoint; their affected policies/progression and visibility are covered
by the native regressions above.

All five owned stack children stop without forced termination (expected exit
codes 0/1), and the owned SQL clone exits 0. Original HP/Z and three owned content
files are restored. Final verification ties current source/runner hashes, the
tested binary, native/ASAN counts, Unity source/package/workspace preservation
and closed owned endpoints together in `final-verification.json`.

## Remaining boundaries

MapWorld remains the composition/lifetime and file-loading boundary for ECS
services. Terrain decoding, attribute export, coordinate/entry helpers and
integer content/save/warp APIs remain live operations; deleting them as if they
were duplicate storage would remove required behavior. Membership hooks connect
the ECS core to gameplay/descriptor disposal policy. Actor-registry enumeration
with its tested order is distinct from map-membership traversal.

Private-index encoding, endpoint wire/peer policy, the fixed map registration
packet, CH consolidation and dynamic zones remain the previously deferred
architecture work. Broader content/multiplayer acceptance remains a prerequisite
for zones. This checkpoint does not deploy normal installations or the VPS.
