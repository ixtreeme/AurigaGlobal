# Spatial duplicate state retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `5c86842f`.
This checkpoint removes `SectorPlacement` coordinate caches and the duplicate
`PositionZ` component. It retains the inherited tick scheduler and adaptive
workers. Dynamic zones and parallel world mutation remain deferred.

## Authoritative state

`SectorPlacement` now contains only its complete `SectorHandle owner` (entity
generation plus world identity). Its `mapIndex`, `sectorX` and `sectorY` fields
were write-only caches; queries already required a valid handle and matching
sector membership. `SectorMembership` publishes only the owner handle and no
longer reads Position/MapIndex to fill discarded copies. Queries continue to
reject foreign-world, recycled-generation and unmatched-member handles.
Changing desired Position/MapIndex alone does not move committed membership.

`Position.z` remains the single height value. `PositionZ` and its factory/sync/
spatial-service writes, preparation, presence checks and invariant warning are
removed. The existing Position/MapIndex write order, old/new position events,
no-op suppression, dirty state and reentrant event behavior remain. Spatial
admission retains its revision, eligibility and captured-map-generation fences.
Its existing rollback is not a full Position/MapIndex transaction; this work
does not add such a claim or change insertion failure policy.

Test aggregate construction now supplies only a complete owner, or an explicitly
empty owner until a controlled fixture links membership. A size assertion and
the boundary guard enforce owner-only placement and prevent the duplicate Z
component from returning. No component bridge or alternate coordinate cache
was introduced.

## Targeted verification

The actual movement/Show/spatial services are exercised with positive and
negative heights. Native checks cover sector crossing at +77/-120, exact old/new
Z events, Z-only sync, state and dirty publication before events, idempotent
writes, nested updates, detach/reinsert, cross-map owner changes, spawn/despawn
reentry and Show's height sentinel/explicit zero. Ownership tests use colliding
entity values from another world and recycled generations with populated member
indexes. Real PC and NPC ADD builders encode +31415 and -2718 from Position.z.
External leaves are controlled in these fixtures; the spatial fixture's Show
actors are factory-shaped rather than a direct EntityFactory unit fixture.

The active Unity editor validator adds an opt-in `SpatialStateRequired` flow.
The isolated harness seeds only its two dedicated accounts with +77 and -120,
then the production Unity TLS/codecs verify both main-character heights and both
peer CHARACTER_ADD heights. Loading-phase packets are retained by the existing
session's deferred queue. The standard advertised-endpoint, movement, cross-core
warp and private-map flow follows against the same binary. A portable delta is
[the Unity patch](../patches/unity_spatial_state_2026-12-02.patch).

Artifacts: `E:/AurigaBuilds/spatial-state-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Release build | GameServer, Database, LoginServer and selected test targets passed | `build1.log` |
| Selected native regression | 117/117 passed, 24.07 s | `final-native.log`, `native-details.log` |
| Actual spatial/movement/Show fixture | 58645 checks | `native-details.log` |
| Membership / query / real wire fixtures | 956 / 2083 / 1475 checks | `native-details.log` |
| SpatialLifecycleTests AddressSanitizer | 58645 checks, exit 0, no report; 244.71 s, 22 instrumented translation units / 28 watched headers | `asan-spatial/exit.json`, `asan.log` |
| SectorMembershipTests AddressSanitizer | 956 checks, exit 0, no report; 84.98 s, 13 instrumented translation units / 28 watched headers | `asan-membership/exit.json`, `asan.log` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit 0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Two-client Unity TLS | 76 checks; main heights [77,-120], peer heights [-120,77] | `live1/unity-proof/result.json`, `flow.log` |
| Map regression | 2 advertised endpoint redirects, 8 character-list checks, 8 movement broadcasts, 4 core warps, 1 private-map creation and 2 private warps | `live1/unity-proof/result.json` |
| Owned cleanup | ECS-only worlds on 3 cores, private-map 410000 round trip, 5 children stopped without force; SQL 33317 stopped with exit 0 | `live1/unity-proof/stack.json`, `live-owner.json` |
| Fixture restoration | Both original account Z values restored after server shutdown/cache flush; 3 content files restored byte-for-byte | `live1/live-owner.json`, `owned-content-result.json` |
| Final aggregate | Matching source/binary/package hashes, unchanged sanitizer inputs, preserved primary pending changes and Unity branch; all owned endpoints stopped | `final-verification.json` |

The sanitizer runs instrument the production runtime plus the actual compiled
spatial/movement/membership service paths selected by each fixture. Supporting
libraries remain the existing Release libraries; this is not full GameServer
instrumentation. All captured source/header and runner inputs remained frozen
during the runs and still match the final sources.

## Scope and remaining gate

No gameplay packet, codec, handler, SQL schema or content format changed. The
Unity code change is confined to the editor integration validator. Its pending
workspace stays on `/main`; other code still matches the compiled disposable
snapshot. The primary server workspace stays on `main` with its pending changes
preserved. The test updates only the owned package and SQL clone; normal local
installation, normal SQL and VPS were not deployed or restarted.

The live Z assertions cover initial login/main-character and peer ADD packets.
GC_MOVE has XY only, so the subsequent live movement/warp flow does not establish
height preservation after every move/warp. Native tests directly cover movement,
sync, Show and membership height behavior. Rendered 3D terrain, full dungeon
progression, crowd combat/VPS capacity and crash-time SQL rollback were not tested.
The owned wrapper restores heights only after the controlled stack has stopped;
the generic harness seed is intentionally fixture setup, not an automatic
transaction spanning arbitrary callers.

Both specified spatial duplicates are retired. Position, MapIndex and committed
sector owner remain distinct required concepts (including unplaced actors), not
another copy of the retired native map backend. Integer content/save/warp IDs,
private-index encoding, terrain flags/disk loaders, platform file I/O, fixed
interserver limits and peer-lifetime policy remain compatibility or deferred
architecture work. Broader content/multiplayer acceptance remains a gate before
dynamic zones, CH consolidation or parallel world mutation.
