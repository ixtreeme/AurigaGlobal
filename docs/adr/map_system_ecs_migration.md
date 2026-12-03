# Map system to ECS

Date: 2026-12-01. Updated: 2026-12-03. Branch: `map-system-to-ecs`.
Status: map/sector storage, catalog, queries, membership/activation, terrain,
bootstrap, private-map lifetime, spawn/respawn and map-owned gameplay controllers,
runs and deadlines are implemented in ECS services/components.
Native map/sector facades, diagnostic attachments, pointer-linked `REGEN`
records, the owning guild-land `CLand` backend and event-owned quest targets are
retired. The old terrain-region API is removed too. Map gameplay no longer owns
its old generic-event controller backends or map-index-only run state.
The map-to-endpoint directory, sector-coordinate aliases, verified unused
MapWorld APIs, placement coordinate caches and duplicate Z state are retired as
well. Character regeneration, death disposal and stun expiration now use ECS
deadlines too, including the shared dead-horse corpse timeout. Effect,
actor/account/session scheduling now uses value handles into the ECS deadline
kernel; the pointer-owned generic event engine and sorted-vector queue are
retired in the thirty-first checkpoint. A 3000-active-player timer model favors
keeping the production heap; the wheel remains a measured test-only prototype.
The thirty-second checkpoint retires the remaining index-based MapWorld
population helpers and the UpdateSectree visibility forwarder. Map population
operations use captured ECS map handles without a parallel count collection.
The thirty-third checkpoint moves location validation/search out of MapWorld
into a pure ECS map module, retiring its forwarding APIs and global offset table.
The thirty-fourth checkpoint retires its six file-loading/export methods into
stateless ECS services. MapWorld retains composition/lifetime and direct ECS
accessors. Platform file I/O, integer content APIs and interserver wire/peer-lifetime policy
remain by scope. The preceding
checkpoints record broader map gameplay, guild-land and terrain compatibility
suites. Broader content/multiplayer acceptance remains; dynamic zones must wait
for that gate too. Earlier checkpoints describe their historical stage.
This is not a deployed release.

## Baseline and workspace

The user explicitly requested a new branch and required the existing tick and
multithreading work to remain part of it. Commit `77cc6ec7` preserves the tested
asynchronous transport writes, AI deadline queue, adaptive shared target search,
and persistent worker pool on top of `main` (`ce681adf`). The unrelated pending
mission/dungeon changes in the primary working copy were not imported.

The primary `D:/AurigaGlobal/LiveWork/AurigaGlobal` workspace stays on `main`.
This branch uses its own attached worktree. Unity remains on `/main` in
`D:/Auriga-Unity6/SRC/AurigaUnity-20261103`, pinned to Editor `6000.3.27f1`.
This explicit feature-branch request is the exception to the primary workspace's
normal main-only workflow.

## First checkpoint

`ecs/map/MapRuntime` owns an EnTT world registry, distinct from the existing
character registry. This keeps map lifetime independent of character-registry
resets and leaves the existing character systems and callbacks intact.

Published maps and sectors have generation-aware handles scoped to their world.
Components hold map identity, origin, immutable geometry, phase/revision,
the sector index, parent-map membership and the existing native facade pointer.
The map-index directory resolves an ECS handle; it no longer owns native maps.

`SECTREE_MAP::map_` is construction staging only. Publication creates the ECS
sector entities and empties that staging index. Runtime lookup, whole-map
enumeration, cloning and private-map teardown resolve the ECS index. `Add`
rejects changes after publication, so no mutable parallel sector index remains.
Terrain attributes retain their existing shared copy-on-write storage.

The character-membership lookup resolves map index and sector package in one
owner-thread operation. It reads cached pointers to the registry's sector-index
and sector-facade pools, whose addresses remain stable for the non-movable
runtime's lifetime. These pointers refer to ECS storage, not a second index.
Only the runtime can mutate its registry and directory; publication/retirement
have no external callbacks. Public handle resolution still validates full EnTT
generations, including when a map index and its old memory addresses are reused.
A one-entry lookup cache serves consecutive members of the same sector. It is
scoped by world identity and invalidated by the existing spatial epoch on every
map publication, drain, retirement or actor-membership change. The owner check
runs before a cache hit as well. A cache entry never owns a map or sector.

Private-map teardown marks the map draining before callbacks, closes every
sector, then detaches members. Map and sector handles remain resolvable until
all callbacks finish. Reentrant destruction returns immediately. The facade
destructor deletes drained native sectors and finally retires their ECS handles.
An old map index may be reused only after retirement; old handles stay invalid.

All live-registry access checks the owner thread. Worker inputs are value-only
snapshots; a result is accepted only while the original map generation and
revision remain active. Map publication, drain and retirement invalidate the
existing AI spatial snapshot epoch as well.

The main heartbeat, movement-before-AI ordering, original gameplay waits,
deadline scheduler, sparse-search fallback and adaptive worker thresholds
remain in effect. This checkpoint does not move FSM/Lua/combat side effects
onto workers or introduce a second scheduler competing with the deadline queue.

## Second checkpoint: sector components and queries

Published sectors now store their members, neighborhood, activation counters,
terrain reference and close/destroy state in separate EnTT components:
`SectorMembers`, `SectorNeighborhood`, `SectorActivation`, `SectorTerrain` and
`SectorLifecycle`. The existing `SECTREE` facade borrows pointers to these
components. Standalone and constructing sectors use temporary staging components;
publication swaps them into ECS without allocation and discards the staging copy.

These five component types use EnTT in-place deletion. Retiring one map therefore
does not move another map's live component into a freed slot and invalidate its
facade pointers. The registry remains private; sorting/compacting these component
pools or exposing borrowed pointers to workers would break the ownership contract.

Neighbor entries carry full sector handles and an owner-thread facade cache.
The whole map still closes and drains before deleting any sector, so the cached
neighbor facades remain alive throughout callbacks. Actor `SectorPlacement` now
records its owning sector generation too. Coordinate resolution remains a fallback
for standalone construction/test fixtures. This is internal state, not a packet
layout change.

Callback-bearing entity snapshots stamp the captured sector generation. Validation
checks that generation and resolves its live facade before dereferencing a captured
native address. This rejects a retired-map snapshot even if an actor is reinserted
and the allocator reuses a sector address. Membership, neighborhood and activation
revisions also support value-only sector projections, checked against their parent
map's live generation/phase before use.

Shared AI capture now uses the read-only sector walk directly. It preserves member
and neighbor order while avoiding a temporary membership snapshot and repeated
membership resolution for every candidate. Gameplay callbacks retain the versioned
snapshot walk. Worker input/output and adaptive thresholds, original waits and the
deadline scheduler are unchanged; ECS mutation still belongs to the owner thread.

The native map regression covers actual player reinsertion and transfer across
sectors, activation/deactivation, direct component removal, generation-stamped
callbacks, terrain sharing/COW and repeated private-map retirement. The pure world
test pins all five component addresses while other maps churn, and checks projection
revisions and worker-thread access rejection.
It also retires a private map from a counted player's placement-destroy callback.
Removal validates the captured sector handle before updating activation again, so
the returning callback cannot access a freed facade/component.

## Third checkpoint: map catalog and atlas data

`Runtime::Metadata()` now owns a separate EnTT catalog of map definitions,
dungeon areas, NPC/boss atlas markers and restart overrides. Definitions include
unhosted maps: routing, spawn and recall queries cannot depend on whether this
process simulates the destination. Ordered definition entities preserve the old
first-match behavior for overlapping world-coordinate regions. Exact-index
lookups use the catalog directory; coordinate/name queries traverse definition
entities in bootstrap order.

The legacy manager's region vector, area/atlas maps, restart global and metadata
query APIs have been removed. Gameplay, quests, login, routing, gathering and
story callers use the catalog directly. `TMapSetting` and `TMapRegion` are gone.
Loaded map facades borrow their immutable `Geometry` from the runtime component;
their construction-only optional geometry is discarded at publication. Geometry
and definitions use in-place deletion so unrelated instance retirement cannot
invalidate borrowed rows. The catalog and live runtime retain owner-thread access.

Private-map metadata uses its exact instance index and is removed by runtime
retirement. Retiring a simulation of a public template preserves its definition
and metadata, since they remain useful for cross-process routing. Read-only atlas
and area queries no longer insert empty entries. Restart overrides retain the
existing map-scoped, first-insert behavior and cell-to-world conversion, including
valid zero-z positions and the all-zero fallback. Partial-name search now accepts
a prefix and rejects missing/empty strings; spawn/base lookup also normalizes the
first private index (`10000`). Bootstrap rejects overflowing map dimensions.

Atlas publication reads catalog components and uses a standalone packet encoder.
The existing NPC/boss packet layouts and marker coordinate units are unchanged.
Packet size/count limits are checked before encoding; excessive data is logged
instead of sending a wrapped length. NPC empty lists still emit no frame; boss
empty lists still emit a five-byte frame. A native exporter supplies real encoder
output to a Unity Editor validator, in addition to the native wire-layout tests.

This checkpoint removes metadata bridges; native `SECTREE`/`SECTREE_MAP` behavior,
terrain loading and callback-bearing spatial operations still exist. It does not
introduce parallel world mutation, zone split/merge or consolidated CH processes.

## Fourth checkpoint: ECS sector queries

`ecs/map/SectorQueries` now implements neighborhood snapshots, read-only walks,
whole-map enumeration and membership validation directly against the private map
registry and the actor registry. Its records contain complete actor/sector/world
generations, without native addresses. The pure query test uses deliberately
invalid native facade caches; successful traversal cannot depend on those caches.
AI acquisition groups and owner-side group identities also use sector generations.
The worker-facing values, selection algorithm, pool, deadlines and thresholds are
unchanged.

Callback snapshots use 16-byte member records. The common one-ring capture avoids
the old visited-set/frontier allocations and reserves its member vector once.
The cursor caches the current sector's stable member component, resolving it again
after a spatial/lifetime epoch change before dereferencing it. Actor validity,
placement ownership and current membership are still checked per callback. Map
retirement and same-index/native-address reuse cannot revive an earlier record.
Callbacks may move or destroy actors/maps; the next entry is revalidated.

Read-only walks use the same component/neighbor order without copying members.
Duplicate, stale, cross-world and cross-map neighbor handles are excluded. Mutable
runtime access, map publication/draining/retirement and native membership boundaries
reject mutation during these walks in Release as well. Native insertion and private
map creation check before component preparation or clone allocation. This avoids
partial insertion/exceptional clone teardown when a forbidden callback is attempted.
The read scope is released even when a visitor throws.

Combat and spatial callbacks, visibility, range broadcasts and AI acquisition use
the ECS queries. Whole-map facade enumeration delegates to the same service. The
production `SECTREE` no longer contains a separate neighborhood-walk algorithm;
before publication its query result is empty and it cannot accept actors. Legacy
method signatures/`FCollectEntity` remain compatibility envelopes for older callers
and isolated test doubles. Published envelopes contain only the ECS records.

The spatial lifecycle fixture now publishes its grids into the actual map runtime,
using the production component-publication and generation APIs. Its movement,
visibility, packet callback and despawn tests therefore exercise the published ECS
query path. The native map CLI also checks read-only rejection before actor/component
or clone changes, and dispatch from a retired query. Pure sanitizer tests cover 512
same-index/address replacements from within the first callback of a saved query.

Native membership insertion/removal, player activation, terrain behavior and facade
lifetime still remain to migrate. Parallel world mutation and CH/zone scheduling are
not introduced by this query checkpoint.

## Fifth checkpoint: ECS membership and activation

`ecs/map/SectorMembership` now owns insertion, cross-sector transfer, removal,
direct placement-destruction handling, player activation counts and member draining.
The service operates on runtime/actor registries and generation-scoped handles;
its pure test uses invalid native facade addresses. The manager owns the service
and its scoped registry connection, disconnecting it before the runtime is destroyed.
Gameplay hooks supply the existing AI wake/stop, visibility and character/descriptor
disposal effects on the owner thread. The former native placement observer,
relocation guard and `IncreasePC`/`DecreasePC` implementations are removed.

The membership/placement commit precedes effect callbacks. All neighbor counters
are updated before emitting wake/stop callbacks, so reentrant removal or retirement
cannot leave the later neighbors half-activated. Pending sector member lists are
captured before emission: newly spawned NPCs wake through their own insertion.
Each callback rechecks actor/sector lifetime and current activation state. A draining
map can detach an actor whose insertion is still emitting callbacks; ordinary
same-actor recursive insertion/removal remains blocked. Tests retire/recreate a map
from activation and preparation observers, including an in-flight player insertion.

Bootstrap freezes the historical pointer-hash activation order as neighbor-vector
indices. Gameplay consumes those indices and handles rather than native pointers;
the native CLI compares the stored order with the former traversal rule. Counted-PC
membership remains the insertion-time flag, including the existing AI fixture's
post-insertion type-tag behavior.

Spawn/interpolation/sync capture destination generations before preparation callbacks.
The spatial service no longer calls a destination facade after preparation; movement
and runtime removal enter the ECS service directly for published actors. Compatibility
sector methods are thin delegates. A failed preparation removes its newly prepared
unowned placement without overwriting a callback's committed membership.

Measured mutation overhead led to caching the registry-owned sector storage objects,
as already done for the directory/facade pools. The registry remains private and
publication/retirement callback-free, so validating a visible member component's full
generation admits the complete published sector. Component values are still owned by
ECS. A prepared-actor fast path avoids construction checks/signals when all required
components already exist; callback-bearing preparation retains full revalidation.

Native terrain/COW behavior and facade/bootstrap lifetime remain. No new world-writer
threads, zone split/merge or consolidated CH processes are introduced. The retained
tick, transport, deadline and adaptive worker algorithms/configuration are unchanged.

## Sixth checkpoint: ECS terrain and map draining

`ecs/map/SectorTerrain` replaces `CAttribute` in map components, loading and private
clones. Fixed 128x128 `TerrainPage` values use uniform, byte, word or dword storage.
Only the terrain service writes their cells. Copy-on-write copies the encoded page
instead of expanding it through 16,384 individual native `Set` calls; unchanged
writes/removals do not detach it. Promotion preserves every 32-bit flag, including
event attributes added after loading a byte/word page. Uniform pages can now have
individual flags removed. Cell coordinates equal to 128 and negative world positions
are rejected, correcting the old upper-bound and signed-index behavior.

Terrain components own their page and revision. Native attribute methods delegate
to the same implementation for construction staging and published state. Handle
access validates the world/entity generation; native facades retain their existing
owner-only borrow of in-place ECS rows for exactly the facade's lifetime. Terrain
operations emit no callbacks. Writes reject closed sectors. A coordinate-query
cache retains a sector handle keyed by spatial/lifetime epoch, and revalidates the
complete generation even on a hit; it never caches a native sector address.
`GetAttributePtr` exposes a const page for older diagnostics, not a mutable native
attribute store. Map loading binds decoded cell values directly, and terrain-image
export reads const ECS page rows. `IsMovablePosition` and `IsAttrAt` read the ECS
service without resolving a native sector first. No terrain packet layout changes.

`TerrainSnapshot` owns a const page, so workers may read it after the owner edits
or retires the sector. Subsequent owner writes detach while any clone or snapshot
shares the page. Resolving/validating a live snapshot still requires the owner
thread. Its `Current` check covers page content/lifetime; future command application
must also validate the active map/zone phase. This supplies immutable terrain inputs
for later zone work; it does not
introduce parallel world mutation or change the current AI worker algorithm.

`ecs/map/MapLifecycle` drains a saved list of sector generations. `BeginDrain`
closes every sector before the first gameplay callback; ECS map phase replaces the
facade's duplicate published draining flag. Lookups remain available during effects,
recursive draining is a no-op, and later sector work uses handles rather than native
pointers. Native map draining delegates to this service. Construction staging,
native allocation/deletion, topology construction and platform file/decompression
adapters remain a separate bootstrap/ownership checkpoint. The process-lifetime
base-map shutdown policy is retained.

Pure tests use invalid native addresses and cover compact page formats, promotion,
bounds, no-op writes, clone/snapshot isolation, stale/cross-world handles, read-scope
and worker rejection, randomized edits and callback-time all-sector closure. The
native fixture and map CLI exercise the published service and real facades. Paired
terrain measurements use a common benchmark source compiled against the unchanged
parent production code before migration and against this checkpoint.

## Seventh checkpoint: ECS bootstrap and allocation ownership

`ecs/map/MapBootstrap` prepares the grid footprint, sector topology and private-map
clones directly from geometry and ECS sector identities/terrain. Native map lookup,
copy construction and `Build` algorithms no longer participate. Geometry and clone
page inputs are captured before allocation adapters run; reentrant source retirement,
same-index replacement or competing publication rejects an in-flight clone without
changing the winner's index cursor. Clone pages preserve the prepared point-in-time
input even if an allocation adapter edits the source. Historical grid edge coverage,
neighbor order and activation callback order are retained.

The private index cursor is a component of the template map entity. Capacity policy
(including the special 107–109 limits) stays at the gameplay adapter. A cursor advances
only after successful publication. Optional lowest-index recycling remains behind
the existing build flag. The former native manager cursor table is removed.

Each published map entity owns a `MapAllocation` lease with the map facade, sector
facades and callback-free deleters. This is an ownership list, not a second spatial
index: publication validates it against the ECS binding list and moves it into the
private registry in the same transaction. Failed allocation/publication releases
partial resources. Owned maps cannot retire while sector members remain.

`world/MapNativeAdapter` supplies only allocation, binding and passive deletion.
Published `SECTREE_MAP` objects are non-owning views and cannot add/build/copy their
own topology. Published sector facades bind to in-place ECS rows without allocating
a second set of staging components. Standalone sector staging remains for attribute
construction/tests. Native destructors no longer run gameplay or access the registry;
normal destruction drains through the ECS service first, then retires the lease.
Runtime shutdown also releases public-map allocations safely after character services
are gone, replacing the former process-lifetime native leak policy.

Native boot publishes complete topology before terrain/regen loading. A failed terrain
load now drains and retires its instance rather than leaving a partially initialized
map; the public catalog definition remains available. JSON/file/decompression and
regen/mission effects remain platform/gameplay adapters. No compression, packet,
database, tick or worker configuration changed.

The spatial fixture now uses the production bootstrap, native allocation/binding
adapter and map-view implementation. Dungeon/wedding service doubles retain their
isolated entity-collection envelope, without a native topology store. Pure bootstrap
tests use objects that are deliberately not native map/sector classes. They cover
rollback, ownership release, frozen inputs, source replacement, competing publication,
capacity/recycling, generation churn and owner/read-scope rejection. A native CLI
case alternates failed and valid boots and releases public maps after character
services have shut down.

See [the bootstrap measurement report](../reports/map_ecs_bootstrap_2026-12-01.md)
for the paired lifecycle results and the unresolved standalone terrain-copy
allocation/page-residency regression. Live integration and target-VPS profiling
remain release gates.

## Eighth checkpoint: bounded terrain copy-on-write

The bootstrap checkpoint's allocation regression was investigated on the real
published-private-map path, not only the standalone sector harness. A shared
dword page used to copy 64 KiB before changing one cell; repeated map-wide first
writes produced substantial Windows page-fault counts in the measured workload.

`TerrainPage` now shares eight encoded blocks of 2,048 cells. Editing a shared page
copies its descriptor and only the affected block: 2 KiB for byte, 4 KiB for word,
or 8 KiB for dword storage. Later writes to already private blocks run in place;
no-op writes do not detach. Full representation promotion builds all new blocks
before replacing the old encoding. Width conversion dispatches once per block.
Uniform pages retain a small fast-read header and allocate no payload blocks until
they become nonuniform. The spatial sector size and packet formats do not change.

Snapshots and sibling maps keep immutable references to their original blocks.
Exclusive-owner checks include acquire ordering before in-place mutation after
a worker releases its last view. Tests cover descriptor/block sharing, every block
boundary, promotion, sibling isolation, copied/released worker views and retirement.
This changes terrain storage, not world-writer scheduling or the actor registry.

The payload encodings remain 4 bytes / 16 KiB / 32 KiB / 64 KiB per page. Metadata
does grow: measured MSVC `sizeof(TerrainPage)` is 32 → 144 bytes; nonuniform pages
also have eight shared block allocations instead of one flat vector. Frequent
reads and dense writes therefore have separately reported tradeoffs. There is no
custom allocator, page pool, compression change or platform-specific runtime path.
Windows memory counters are used only by the opt-in benchmark.

See [the terrain COW report](../reports/map_ecs_terrain_cow_2026-12-01.md) for paired
published-map, standalone, read/write and lifecycle results, including unfavorable
cases. Target-VPS allocator behavior and live Unity flows still require validation.

## Ninth checkpoint: isolated integration and dense spatial workloads

`tests/server/MapRuntimeUnityLiveSmoke.py` starts the production Database, game
cores and LoginServer in a separate local package, against a cloned SQL database.
It requires dedicated fixture accounts, isolated ports, a verified clone data
directory and a marked Unity source snapshot. Account state is reset only in that
clone; the starting map index comes from its catalog name. This avoids silently
relying on a historical numeric map index or disabled accounts from an old test.

Readiness requires a pinned TLS connection and application data, beyond an open
port. The runner requests PID/token-scoped shutdown of its own children and records
forced/crash cleanup as a failure. The Unity Editor validator uses two independent
production TLS/codec sessions to check login, peer-observed movement and cross-core
warp/re-entry. This is a headless network flow, not rendered character movement.

The dense-map native test exercises 100/200/400 characters in one terrain cell and
across eight sectors. It checks callback-safe neighborhood scans and distance
prefilters against an independent position-only reference, and records production
visibility-recipient discovery separately. Its timed workload includes no damage,
socket traffic, client rendering or complete server tick. It establishes a current
spatial baseline; it does not demonstrate a full PvP capacity or a speedup over the
previous revision.

See [the integration report](../reports/map_ecs_live_validation_2026-12-01.md) for
actual results, package-resolution conditions and failed setup attempts. Rendered
Unity flows, a live dungeon cycle, full crowd combat and VPS profiling remain
separate gates. The owner-thread world-mutation and deferred zone/CH direction
are unchanged.

## Tenth checkpoint: retire the player sector-pointer API

`PlayerRuntime::GetSectree` and `SpatialService::GetSectree` are removed, together
with all production/test calls. `SectorQueries::Owner` reads `SectorPlacement`
and verifies the full world/sector generation against actual ECS membership.
It checks the runtime's owner thread before reading the actor registry, rejects
stale/mismatched owners and never recovers ownership from coordinates or a facade.
Draining membership remains observable until the actual detach operation.

Movement and spatial insertion capture destination ECS handles before callbacks;
terrain, geometry and lifecycle reads use ECS services. Combat, skills, quests,
packet routing, session safe-zone checks and adaptive AI grouping use these
handles. AI grouping keys include the EnTT generation; its thresholds, deadline
scheduler, immutable worker input and owner-thread world mutation remain intact.
Range queries retain their existing traversal/filter rules. Whole-map service
callbacks retain actor-registry order and revalidate current membership.

Quest target-search and packet fixtures now publish real ECS maps with inert
native facade addresses. Packet reentrancy assertions verify that a source
revision change stops later recipients without imposing a fake vector's recipient
order on the unordered production member store.

This is the first caller/API removal, not complete native map retirement.
`SECTREE`, `SECTREE_MAP`, `SECTREE_MANAGER`, native bootstrap/I/O and remaining
`SectorOf`/`SectorAt` compatibility paths still need separate removal. Dungeon and
special-map lifecycles must retain their teardown contracts throughout that work.
See [the retirement report](../reports/map_ecs_sector_api_retirement_2026-12-01.md)
for the checks and measured limits of this checkpoint.

## Eleventh checkpoint: remove sector-pointer helpers and neighborhood adapters

`ecs::SectorOf`, `ecs::SectorAt` and the pointer-taking `ecs::VisitAround`
adapter are deleted. Actor neighborhood enumeration now validates published ECS
membership; removal accepts only the captured ECS owner and never resolves a
missing owner through coordinates. Both helper entry points check owner-thread
access before reading the actor registry, even for an empty actor.

Movement tick validation, destination commit/rollback and visibility state use
sector generations and ECS lifecycle reads. Loot, fishing/campfire terrain checks,
warrior hop/projectile enumeration and woodcutting/herbalism spawn inspection
use handles, terrain services and direct ECS queries. Their filters, radii,
ordering rules and callback guards are retained.

The native `SECTREE::ForEachAround`, `ForEachAroundPlus`, `SnapshotAround` and
`VisitAround` API is removed with its callers/doubles. Snapshot and read-only
enumeration are explicit ECS operations; no pointer-returning replacement was
introduced. `SpatialService` reuses its already captured sector for its guarded
range walk instead of resolving ownership through a second helper.

`SpatialHelperTests` exercises the real header helpers over real ECS membership
with poisoned native addresses, invalid/missing owners, worker rejection,
callback removal, draining and map/address reuse. Existing map and movement
fixtures use generation handles; native integration tests retain their stale
generation checks without the removed neighborhood snapshot envelope.

Whole-map `SECTREE_MAP::for_each`, its unpublished-fixture `FCollectEntity`
fallback and `SECTREE::Collect` remain. These, direct manager callers, native
bootstrap/I/O and private-map APIs are later removal units. The channel/zone
direction and owner-thread world mutation are unchanged. See
[the helper retirement report](../reports/map_ecs_helper_retirement_2026-12-01.md).

## Twelfth checkpoint: remove the whole-map collection adapter

`FCollectEntity`, `SectreeMember`, `SECTREE::Collect`,
`SECTREE_MAP::for_each` and `SECTREE_MANAGER::for_each` are removed. All 39
production map-enumeration call sites now capture a full ECS map handle through
`MapHandleForIndex` and invoke `ForEachInMap`. The pure query captures sector and
actor generations once, then revalidates each callback. It never retries an old
handle through its index or a native facade.

This retains the published map walk's sector/member order and frozen membership
semantics: actors entering after capture are excluded, and a captured actor
relocated to another sector is skipped even within the same map. The separate
`SpatialService::ForEachInMap` keeps its existing actor-registry-order contract.
Pyramid PC enumeration no longer copies raw actor identities to an unvalidated
second loop; it filters PCs inside the guarded ECS walk.

Dungeon/controller, quest/Lua, script/GM, purge/count, building, battle-arena and
item scans use the value API. Dungeon/core and Easter/Valentine geometry reads
used by the fixture also use ECS geometry. Party entry copies spawn coordinates
before callback-bearing relation changes. Packet layouts, SQL and Unity actions,
tick scheduling and adaptive worker algorithms are unchanged.

The dungeon fixture now publishes independent ECS maps and inserts spawned mobs
and explicitly arriving players through real `Membership`. Its global fake
collection list and native map/tree doubles are gone; native map lookup throws
if reached. Map retirement detaches actual membership. Character/party/network/
scheduler and native allocation/I/O remain controlled test boundaries.
New cases cover map isolation, transfer during callbacks, map retirement and
index/address reuse. The focused header-helper test adds whole-map, empty/foreign
handle and worker-rejection coverage.

Native facades, private-map creation/destruction and remaining manager/geometry/
terrain/bootstrap/platform-I/O callers are still later removal units. CH/zone
ownership and parallel world mutation remain deferred. See
[the whole-map retirement report](../reports/map_ecs_map_enumeration_retirement_2026-12-01.md).

## Thirteenth checkpoint: move private-map lifecycle into ECS

`ecs::map::Instances` owns private-map creation, drain, retirement and recycling
policy. The production binding provides the authoritative runtime/membership and
the retained native allocation leaves. `SECTREE_MANAGER::CreatePrivateMap`,
`DestroyPrivateMap` and `BootstrapOps` are removed with their callers/doubles.
The public map loader invokes ECS bootstrap directly.

Private publication records an ECS template-generation origin. A stale instance
cannot retire a same-index replacement or recycle a newly published template's
cursor after a drain callback replaced the source. Capacity for 107–109, terrain
COW, allocation rollback, mission-pass reset and recycling options are retained.

Dungeon, wedding, guild-war, caravan, raid and GM producers retain full instance
handles. Domain destruction and delayed war/retirement work validate generations;
indices remain routing values. Quest/Lua timer payloads and all content routing
are not a complete generation migration. Dungeon/wedding fixtures exercise real
ECS clone/drain lifecycle rather than native lifecycle doubles; native integration
tests retain real allocation coverage. The Unity Editor validator adds optional
private creation, entry and return through the production network path.

Native map facades and remaining manager/geometry/terrain/bootstrap/I/O APIs still
remain. Tick/worker behavior, owner-thread world mutation and the deferred CH/zone
direction are unchanged. See [the private-instance report](../reports/map_ecs_private_instances_2026-12-01.md)
for validation evidence and limits.

## Fourteenth checkpoint: ECS-only gameplay map world

The normal process constructs `ecs::MapWorld`, which owns the authoritative ECS
runtime and gameplay membership hooks. `SECTREE_MANAGER`, its implementation and
the core native map/sector aliases are removed. All remaining gameplay pointer
lookups are replaced with ECS geometry, sector handles and terrain operations.
Spawn, login/location search, party/building/dungeon/Lua/GM, story/raid and atlas/
item callers use the ECS world directly. Loader, region mutation and image export
also operate on ECS data. `MapWorld::GetMap`/`Get` and `ecs::GetMap` do not exist.

Normal bootstrap/private clones allocate ECS entities only. The optional
diagnostic attachment boundary is type-erased and empty in production. Every
bootstrapped map retains the occupied-map retirement guard, including the empty
lease case. Neighborhoods store generation handles without a native address
cache; the unused runtime pointer lookup cache/sector-vector API is removed.
Normal activation order is deterministic topology order, rather than allocator
pointer-hash order. Gameplay hook setup belongs to the world constructor.

At this checkpoint legacy facades were isolated in `tests/server/MapDiagnostics`
for offline native comparison and allocation/order regressions. They remained
linked for the test CLI; normal gameplay did not allocate or call them. The
seventeenth checkpoint removes these facades and their attachment APIs entirely.
A boundary test rejects their return. Pure-world loader/terrain/location/export, owned drain,
AI and dense spatial tests cover the ordinary ECS-only path. Unity integration
requires fresh ECS-only startup proof from each test game process.

Network routing and quest/content integer payloads remain; packet formats and
client runtime code are unchanged. CH consolidation, dynamic zones and parallel
world mutation remain deferred. See [the ECS-only world report](../reports/map_ecs_world_facade_retirement_2026-12-01.md)
for measured validation and remaining playthrough/profiling gates.

## Fifteenth checkpoint: dense visibility refresh

Visibility keeps complete, still-visible mutual edges through a callback-free
read path. It shares the existing directed predicate after proving both actors
active, while incomplete edges, publication/removal and component/packet
callbacks retain the guarded mutation path. Recipient collection reserves a
bounded capacity hint from ECS sector membership; it does not cache recipients.

A production-code load harness covers 300/400 active PCs in one cell, across
eight sectors and at a four-sector seam. Counterbalanced before/after runs show
47.5–59.4% less steady refresh time and 5.2–9.2% less recipient-gathering time.
These are complete player-sweep CPU phase timings with recording transport
leaves. They do not measure a server tick, 400 TLS clients, combat or rendering;
dense visibility remains quadratic. Owner-thread guards and the inherited tick
and worker scheduling are retained. See [the visibility report](../reports/visibility_dense_load_2026-12-02.md)
for the profile, paired samples, correctness and Unity integration evidence.

## Sixteenth checkpoint: real TLS crowd profile

The isolated Unity workload now validates 300 and 400 real TLS sessions, dense
mutual visibility, movement and native-equipped basic melee. All expected peer
deliveries are checked, together with real damage and fresh private-instance
entry logs. Opt-in owner-frame telemetry separates heartbeat, world update and
completion/input dispatch, with independent process CPU/memory samples.

The profile exposed client framer buffer-prefix copying under coalesced packet
bursts. Unity now consumes a logical prefix and compacts once per feed; mixed
fragmented streams and diagnostic history are checked against the archived
original implementation. The component probe is about 60% shorter. The whole
local run improves, but 400-PC combat still has second-scale tails and heavy
same-host generator CPU. Combat publication/completion fan-out needs a separate
profile before a stable crowd/VPS capacity claim or further parallel mutation.
See [the real TLS crowd report](../reports/tls_crowd_load_2026-12-02.md) for raw
metrics, failed setup/ramp attempts, workload limits and final verification.

## Seventeenth checkpoint: remove diagnostic map attachments

The six files under `tests/server/MapDiagnostics` and `NativeMapViews.hpp` are
deleted, together with their GameServer and spatial-test build entries. No new
facade, mirror world or replacement diagnostic executable is introduced. Existing
standalone regression binaries and the offline GameServer CLI now use ECS map
handles, membership, terrain and lifecycle services directly. Historical native
comparisons remain available in Git and the previous measurement artifacts.

The map kernel no longer exposes `MapAdapters`, `MapAllocation`, `MapFacade`,
`SectorFacade`, pointer-valued bindings or `Resolve`. `MapWorld` has no diagnostic
constructor or bootstrap adapter accessor. Bootstrap and private instances only
publish ECS state, and the unused standalone `SectorStaging` aggregate is removed.
An empty private `BootstrapOwned` component replaces the old allocation-lease
ownership marker: occupied bootstrapped maps still cannot retire before membership
drains. It is inserted inside the publication transaction and rollback boundary.

Regression fixtures retain real callback reentry, all-sector closure, rejected
entry during drain, generation/cross-world rejection, private-index churn, terrain
COW and owner/read-scope guards. Fake native allocator callbacks and their injected
`bad_alloc` cases are removed with the API; validation rejection tests do not claim
allocation-exception injection coverage. The architecture boundary scans production
and C++/include-fragment test code, with no offline benchmark exception.

The affected Release build and all 47 selected native CTests passed, including
300/400-PC visibility correctness. AddressSanitizer bootstrap/private-map runs
passed 963/149 checks. The pinned Unity 6000.3.27f1 Editor reopen exited 0 with
matching assemblies, all 2078 production code files and 25 pinned packages; this
reused Library state and was not a clean C# compilation. A fresh isolated live
Unity run passed 56 checks: two TLS sessions, eight movement broadcasts, four
cross-core warps, private-map creation and entry/return. All three game worlds
proved ECS-only; all five child processes and the owned SQL clone stopped cleanly.
Normal installations were preserved. Fresh TLS crowd combat, rendering and VPS
tests were not repeated. See [the adapter retirement report](../reports/map_ecs_adapter_retirement_2026-12-02.md)
for evidence and remaining gates.

Tick scheduling, adaptive workers, packet codecs/layouts, SQL and LZO file I/O are
unchanged. Legacy `REGEN` records/events, integer content/routing indices, the
64-map interserver registration capacity, CH consolidation and dynamic zone
ownership/split/merge/parallel mutation remain separate work.

## Eighteenth checkpoint: ECS spawn/respawn records and deadlines

`ecs::MapWorld` now owns `ecs::spawn::Runtime`, a private EnTT registry for immutable
spawn definitions, population counts, exceptions and schedule state. Spawn origins
retain world-scoped generation handles instead of `REGEN*`. Global pointer lists,
per-rule `LPEVENT` timers and dungeon-specific regen pointer lists/IDs are removed.
The JSON loading entry points feed the same ECS runtime; their file format remains.

A stable deadline heap indexes ECS schedules by generation and schedule revision.
Idle updates do not scan every spawn rule. Resets invalidate old heap entries;
bounded compaction discards stale entries. Callbacks that erase, recreate or
explicitly reschedule a rule cannot revive its old deadline. Late updates dispatch
one fill per rule and schedule from the current pulse, without a catch-up burst.
Fill validates map/dungeon identity before each attempt and before rescheduling.
Map drain clears owned records/exceptions, and dungeon cleanup erases its rules.

Population is reserved before gameplay construction. The actor-origin installation
handshake (`BeginLink`/`ConfirmLink`) distinguishes an unlinked failure from a
linked actor whose observer throws or immediately destroys it. Origin removal
confirms the matching candidate before releasing the slot; destruction of an older
actor cannot confirm a new attempt. Nested initial fills of different rules remain
allowed, while recursive same-handle cycles and nested scheduler updates are blocked.

Global time-zero rules remain disabled. Dungeon time-zero rules retain initial
fill and one delayed attempt, while one-shot calls install no persistent origin.
The existing no-regen/map-suppression policy and interval/jitter rules remain.
Reset ignores an actively processing global rule, matching the old event API.
The heartbeat runs ECS spawn dispatch after `event_process` on the owner thread.
Same-pulse ordering between generic events and respawns therefore changes: generic
events complete first, instead of sharing the former interleaved event heap.
An actor disposed on that exact pulse may free a slot for immediate refill rather
than waiting another interval. Stable ties within spawn schedules are preserved;
cross-subsystem same-pulse order is not claimed unchanged.

The native Release build and all 49 selected CTests passed. The real loader/mob
lifecycle fixture passed 106 checks, including groups and dungeon cleanup; the
pure spawn runtime passed 92 checks under AddressSanitizer without diagnostics.
The changed Unity Editor validator compiled under pinned 6000.3.27f1, with all
2078 production code files and 25 pinned packages matching the active workspace.
The final fresh live flow passed 64 checks: normal damage/death/removal/new VID,
purge/removal/another new VID, two TLS sessions, eight movement broadcasts, four
core warps and private-map entry/return. All three game worlds proved ECS-only;
five child processes and the owned SQL clone stopped normally, and the original
spawn content hash was restored. First live fixture/validator failures and their
corrections are documented with raw evidence; no fresh TLS crowd, rendering or
target-VPS performance result is asserted here.
See [the spawn retirement report](../reports/map_ecs_spawn_retirement_2026-12-02.md)
for the final evidence and remaining gates. No protocol, SQL schema, runtime client
source, adaptive worker algorithm or general tick policy changes are introduced.

## Nineteenth checkpoint: retire map gameplay controller backends

`ecs::MapWorld` owns a generation-scoped ECS activity/deadline runtime. It replaces
map-owned generic-event fields and payloads in war maps, arenas, battle arena,
OX, dungeon/wedding lifecycle, dungeon content phases, quest server timers and
delayed whole-map warps. Its heap is an index over ECS schedules. Callback values
are copied, explicit cancellation/rescheduling wins, finish erases before cleanup,
and late updates do not replay missed periods. Owner/map invalidation cancels the
original task; cleanup cannot remove a callback-created successor.

Dungeon UI and mission dungeon runs, recruitment, Caravan, Spy and Eclipse/ICC
controller state now belong to ECS components. Non-owning directories can map
public IDs/PIDs or map indices to complete controller entities. Archived dungeon
results retain unsaved statistics and confirmed late loot independently of a
retired map. Full map/controller generations govern actor relations, callback
traversal, source runtimes and same-index reuse. Leased controllers detach before
teardown callbacks and survive until outer operations unwind.

Enter/complete/reset notifications propagate the captured map generation through
fan-out. A callback that retires a map cannot credit its replacement through a
later integer-only sink. Delayed warps and dungeon PC walks check the original
source again around callback leaves. Constructor observers can remove, replace
or recursively publish a winner; guarded ECS publication revalidates the result
without an unconditional post-signal component-reference lookup.

The heartbeat now orders generic `event_process`, ECS map activities, then ECS
spawns. Stable ties within a deadline queue do not preserve the old interleaved
same-pulse ordering across generic events, map gameplay and respawns. A generic
death-disposal event may free a slot before refill on that pulse. Gameplay delay,
interval/jitter and no-catch-up policies are distinct from this ordering change.
World mutation remains serial on the owner; inherited tick/worker algorithms,
wire layouts/codecs, SQL schemas and LZO/terrain file formats are retained.

The final Release build and all 96 selected native CTests passed (14.62 s),
including the twelve source encounter adapters and real map lifecycle fixtures.
AddressSanitizer passed activity kernel 77, Dungeon UI 17, Caravan 544, Lost Castle
22, mission dungeon 19, Spy 108 and Eclipse 35 checks. Unity 6000.3.27f1 compiled
the matching 2078-source-file snapshot with its 25 pinned packages. The final
fresh TLS flow passed 126 checks: respawn, eight movement broadcasts, four
cross-core warps, private entry and delayed village return, arena 2+2+2,
Spy offer/cancel replacement, raid entry/first boss/reset/leave/rejoin/leave.
Five owned server children and the isolated SQL clone stopped normally; all
18 temporary fixture files were restored or removed. See
[the map gameplay retirement report](../reports/map_ecs_gameplay_retirement_2026-12-02.md)
for evidence under `E:/AurigaBuilds/map-gameplay-ecs-20261202` and the unplayed
full content/multiplayer flows. No normal-installation or VPS deployment occurred.

The retained actor/account/session event engine, routing registration and integer
map-index encoding do not restore a legacy map backend. Dynamic zone work stays
deferred until the remaining content/multiplayer acceptance checks are complete.
Ownership flags alone cannot make concurrent writes to the shared
actor EnTT registry safe; storage isolation or owner-side commit and transfer
barriers remain future architecture work.

## Twentieth checkpoint: guild-land ECS ownership

The remaining map-adjacent `CLand` instances are removed. `ecs::LandState`
owns the land row and object indexes; the manager only resolves persistent
land IDs to full ECS entities. `LandSystem` returns copied metadata and checks
land revisions, owner identity and exact hosted map generations at world and
callback boundaries. Buildings retain full land/map relations, including
NPC origin and collision cleanup. A recycled DB ID or map index does not adopt
stale work. Unhosted DB metadata and per-core guild capacity bonuses remain
available without admitting NPC/terrain mutations on another map generation.

Boot publication, owner transfer, direct ECS destruction, reentrant clear and
object batches, constructor observers and async altar preparation/completion
have dedicated regressions. Confirmed SQL construction receipts/outcomes remain
durable even after the transient land context retires. Wire layouts, SQL schema,
integer IDs, tick scheduling and adaptive workers remain unchanged.

Unity now upserts guild-land rows for both initial lists and single-land owner
updates. Previously the latter cleared unrelated parcels. Active Unity changes
and a portable patch accompany the native work. Final evidence and the limits
of the headless local flow are recorded in
[the guild-land retirement report](../reports/map_ecs_land_retirement_2026-12-02.md).
The final Release build and all 98 selected native tests passed (14.56 s).
The 13-translation-unit AddressSanitizer fixture passed 384 checks, including
two remote-core persisted buildings cleared during guild disband. Unity
6000.3.27f1 compiled the matching 2078-code-file snapshot with 25 pinned packages.
Its fresh TLS flow passed 65 checks: two-client land lists, building create/
delete, owner release preserving the second parcel, eight movements, four
cross-core warps and private entry/return. SQL observed creation/deletion and
owner0. Five owned children and the isolated SQL clone stopped normally, fixture
SQL rows were removed and regen restored. No normal-installation/VPS deployment
or rendered building UI/material-payment/altar gameplay verification is claimed.
Dynamic zones still wait for the remaining broader content/multiplayer gate.

## Twenty-first checkpoint: quest target ECS ownership

Quest POS/VID marker state is now an ECS component with complete player, tracked
actor, map and quest-runtime identities. The old `TargetInfo`, `GetTargetEvent`,
`target_event` and PID-owned generic event lists are removed. A non-owning target
directory feeds the existing map activity scheduler. API lookups return copies;
arrive/die/click handlers run under the captured quest runtime and continuations
revalidate identity after callbacks.

Hidden targets, adaptive polling, off-map waiting, public replacement IDs and
first-created click-slot priority remain. Replacement creates a fresh one-second
schedule rather than retaining the former event's remaining deadline. Logout,
raw character/target destruction, constructor observers, quest reload and reused
PID/VID/map generations have regressions. Current active scripts can maintain
older markers; old nonactive scripts cannot affect newer same-name records.
Owner/quest index ranges prevent a global scan on every NPC retirement.

Unity clears marker state when leaving a game connection; its production packet
dispatch and state validator cover deletion, reset and replacement. The final
Release build and 99 selected native tests passed (15.10 s), and an isolated
14-translation-unit AddressSanitizer run passed 769 checks. Unity 6000.3.27f1
compiled the matching 2078-code-file snapshot with 25 pinned packages.
See [the quest target retirement report](../reports/map_ecs_quest_target_retirement_2026-12-02.md)
for artifact evidence and remaining rendering limits. The final TLS run passed
72 checks: POS/VID create/update, arrival, click/replacement, hidden lookup,
NPC removal/die/clear, eight movements, four cross-core warps and private entry/
return. Five owned native children and the isolated SQL clone stopped normally;
four temporary content files were restored or removed. No normal-installation
or VPS deployment occurred. Rendered marker/map/atlas appearance is unverified.
Dynamic zones and CH changes remain deferred.

## Twenty-second checkpoint: map event wave ownership

The static Tanaka/Golden Frog map-1 wave controllers and numeric VID member sets
are removed. `ecs::wave::State` and full entity/controller/map Member relations
own population, copied calendar metadata, retries and polling state. The service
index is non-owning. Existing calendar persistence, event IDs, grid/GM exclusion,
size policy and death/prune notice behavior remain; only the wave runtime moves.

Calendar reload preserves living waves. Spawn/lookup/notice/destruction callbacks
revalidate generations; Clear wins over outer activation replacement and an
actor transferred from a Member-removal callback survives the old cleanup.
Constructor rollback, raw destruction, same-VID/map reuse, exception cleanup and
owner/read-only guards have dedicated native regressions.

The inherited main loop batches heartbeats before one character update. Exact
`pulse % passes_per_sec == 0` polling could therefore starve events. An aligned
ECS deadline now handles crossed/late updates once, with no catch-up burst, and
extends the 32-bit pulse counter through wrap. Initial timing and the existing
five-second failed-fill retry are preserved.

Unity now applies the existing individual calendar status packet, previously
ignored by its LOAD-only handler. A production-dispatch validator and the fresh
TLS flow cover that change together with monster/stone wave packets. The final
Release build and 100 selected native tests passed (17.97 s). The final isolated
12-translation-unit ASAN fixture passed 18,760 checks; feature-off MSVC syntax
verification and Unity 6000.3.27f1 compilation also passed. See
[the wave retirement report](../reports/map_ecs_wave_retirement_2026-12-02.md)
for live results, artifacts and rendering/combat limits. The fresh two-client
flow passed 71 checks: simultaneous waves, active calendar reload, purge/refill,
independent stops with four status updates, eight movement broadcasts, four
cross-core warps and a private-map round trip. Dynamic zone work is
still deferred; warp/goto polling and ordinary actor/world utility lifetimes
remain later generic-event retirement candidates.
The owned SQL clone's original event rows/AUTO_INCREMENT were restored; all
five test children and SQL stopped normally. No normal installation or VPS
deployment was performed.

## Twenty-third checkpoint: warp/goto NPC proximity triggers

Warp/goto NPC polling now uses an ECS State relation and the existing map-world
activity registry/deadline heap. `warp_npc_event`, `FuncCheckWarp`, the
`StartWarpNPCEvent` API and the character event enum/storage slot are removed.
The original half-second cadence, approximate radius, empire, anti-hack and
item/action admission remain. Absolute WARP and map-base-relative GOTO use the
existing movement protocols. Delayed polling repeats from the current pulse
without catch-up bursts; full actor/task/map generations fence all callbacks.

Raw state/entity destruction and map teardown retire the matching activity.
Reentrant stop/restart preserves the new generation. A gate configuration
change aborts the current fan-out and is captured afresh on the next poll.
After GOTO's Show, an expected movement revision and cleared timing/destination
prevent outer Stop from overwriting a callback's newer command.

The final Release build and 101 selected native tests passed (20.49 s). The
isolated 13-TU ASAN fixture passed 905 checks with seven watched headers and no
sanitizer report. Unity 6000.3.27f1 compilation and the production-dispatch
calendar regression validator passed, with 2078 matching code files and 25
package pins. A fresh two-client TLS flow passed 87 checks: proximity-only
GOTO and automatic WARP, eight movement broadcasts, four ordinary core warps
and a private-map410000 round trip. All owned children and SQL stopped; original
prototype rows and fixture content were restored. The ordinary installation
and VPS were not deployed. Rendered scene/FPS and crowd combat are untested by
this checkpoint. See [the trigger retirement report](../reports/warp_trigger_ecs_retirement_2026-12-02.md).

General actor/account/session events and separate loot/item domain state are
outside this trigger checkpoint. Dynamic zones still wait for broader content
and multiplayer acceptance; this does not enable parallel world mutation.

## Twenty-fourth checkpoint: temporary actor lifetimes

Idle NPC, ore and campfire lifetime tasks now use independent ECS kind slots
and the existing map activity queue. The old generic events, PlayerRuntime
start wrappers and Mining/DestroyWhenIdle event fields are removed. Original
300-second idle/retry, 420..900-second ore and 40-second campfire policies remain.
Task/entity/map identities fence retirement, constructor/removal callbacks and
successors. Combat started during final slot removal preserves the actor and
arms another idle deadline. The production PreparedCampfire helper validates
the captured map generation around asynchronous SQL completion and Show; its
actual cleanup/publication code is directly covered by the native fixture.

The natural Unity test exposed inherited heartbeat drift: a configured 25-Hz
clock delivered approximately 21 pulses/s and the 40-second fire lasted
47.723 seconds. The core now advances fixed consumed boundaries, preserves
fractional phase and retains the 30-second catch-up cap. Isolated real-source
probes restored 24.976/24.987 pulses/s with zero/requested8-ms extra sleep work;
this measures pacing, not GameServer throughput. The HEART public layout and
the existing worker architecture remain.

GameServer, Database and LoginServer were rebuilt. The native regression suite
passed 103/103 tests (18.51 s), including deterministic heartbeat phase/cap and
quantized long-run regressions. The actor/actual-campfire-helper ASAN fixture
passed 422 checks; its 29 source/header/integration inputs are unchanged by the
separate clock fix. Unity 6000.3.27f1 compilation and the calendar regression
validator passed. The full natural-lifetime/two-client flow passed 79 checks:
fire at 40.031 s, idle NPC at 300.017 s and ore at 692.645 s, followed by eight
movement broadcasts, four cross-core warps and a private-map round trip. All
five owned children and SQL stopped; five fixture files and dedicated quest
rows were restored. Campfire item count returned to its original zero.
See [the actor lifetime report](../reports/actor_lifetime_ecs_retirement_2026-12-02.md)
for the final evidence and scope. No normal installation or VPS is deployed.
Dynamic zones remain deferred.

## Twenty-fifth checkpoint: ground loot ownership and deadlines

Ground grants, claims, hidden reservations, persistent escrow identities and
pending operations now belong to separate non-spatial ECS controller entities.
The owning static `Loot()` table and one-second full loot traversal are removed.
VID and currency-operation indexes contain only complete controller handles;
currency replay no longer performs a full ground-item scan.

Map/visual teardown preserves pending SQL work. Late confirmed off-map drops
use the existing escrow expiry commit rather than publishing on a reused map
index. Task/operation generations and separate one-shot SQL callback guards
prevent stale or duplicate completions from consuming newer work. A shared
wall-deadline bridge retains the original steady-clock claim/expiry behavior
after heartbeat catch-up drops; only due handles are dispatched. Ordinary
deadlines remain exact, pending SQL is paused and refused cleanup retries once
per second. Public mutations retain owner-thread/read-only guards.

The native fixtures execute the production service and the actual TypedLoot,
spatial membership and domain planning paths with controlled external leaves.
They cover constructor/cleanup reentry, map/entity reuse, output/worker
exceptions, callback replay, reservations and currency values. The opt-in Unity
flow exercises natural claims and five-minute memory/owned expiry, full concrete
item transfer, movement, cross-core warps and private-map entry/return. Final
evidence and verification limits are in
[the ground loot retirement report](../reports/ground_loot_ecs_retirement_2026-12-02.md).
The selected regression suite passed 109/109 tests, and frozen-input sanitizer
runs passed 612 service and 630 actual TypedLoot integration checks. Unity
6000.3.27f1 compiled 2078 matching code files with 25 pinned packages. The two-client
flow passed 97 checks, including natural claim clear at 10.045 s and memory/owned
expiry at 300.050/300.184 s, followed by 8 movement broadcasts, 4 core warps and a
private-map round trip. SQL confirmed the same concrete instance transferred,
entered escrow on its second drop, then became destroyed with its ground link
removed. Four fixture files and dedicated quest state were restored; five owned
children and SQL stopped normally. No normal-installation or VPS deployment
is performed.
SQL and wire formats, item-domain ownership and adaptive workers remain.
Dynamic zones and CH changes are still deferred.

## Twenty-sixth checkpoint: terrain regions and collision ownership

The integer-index `MapWorld::ForAttrRegion*` API and `EAttrRegionMode` are removed.
`ecs::map::TerrainRegion` validates complete map/sector/page generations, stages
COW replacement pages and publishes an entire valid footprint without callbacks
or allocations between commits. Missing terrain rejects the whole operation;
Check fails closed and uses the requested mask. Twenty independent goldens from
the actual old raster preserve rounding, rotation and negative-angle behavior.
Arithmetic/work bounds also prevent large coordinates from aliasing low sectors.

Guild buildings use a preallocated independent ECS collision lease. A failed or
throwing removal retains cleanup after the source actor dies, while a single
watchdog visits only the pending queue. New same-map placement waits for cleanup;
constructor/removal reentry cannot publish a successor under old cleanup. Map
drain drops the old lease through membership teardown, while reversible detach
on an active map retains ownership. Lost Castle barrier writes use the captured
dungeon MapHandle. Its shared preflight helper cancels failed/throwing creation
and wall installation so the existing entry job can release its reservation.

The Release build and 111 selected native tests passed (17.59 s). Frozen-input
ASAN runs passed 876 region, 723 collision-service and 571 actual building/
barrier/preflight checks. Unity 6000.3.27f1 compiled 2078 matching code files with
25 pinned packages. The two-client TLS flow passed 88 checks: 0/90/45-degree
building creation/deletion, nine terrain probes with OBJECT clear/set/clear,
three refused overlaps, eight movements, four core warps and a private-map round
trip. SQL observed three distinct builds with no concurrent duplicate; the
retained error log confirms all three overlap rejections. Five owned children
and SQL stopped, fixture SQL rows were removed and three content files restored.
See [the terrain region report](../reports/terrain_region_ecs_retirement_2026-12-02.md)
for SQL/cleanup evidence and the unplayed Lost Castle progression/rendering
limits. Normal installation and VPS deployment remain separate.

## Twenty-seventh checkpoint: map endpoint directory

`CMapLocation` and `world/map_location.h/.cpp` are removed. A separate EnTT route
runtime owns endpoint records; its non-owning hash index resolves full entity
handles. Coordinate lookup uses the existing ECS catalog independently of hosted
simulation maps. Login/character creation, movement/warp, recall validation and
Lost Castle routing use the new owner-checked service directly. First registration,
feature-OFF policy, feature-ON exact-CH/CH99 lookup, endpoint byte order and the
private-map local-core override remain.

Database announcements keep their native count/TMapLocation layouts (274 bytes
OFF, 275 ON). Bounded dispatch requires the Database descriptor and validates a
complete frame before registration. Empty/auth rows and the first-zero map
sentinel retain their existing policy. A malformed frame publishes nothing;
later allocation failure on a valid batch may still leave a valid prefix.
Peer withdrawal/generations and reconnect replacement policy remain deferred.

The Release build and 116 selected native tests passed (23.34 s).
Frozen-input ASAN runs passed 2615 route, 1245 feature-OFF announcement and 1251
feature-ON announcement checks. Unity 6000.3.27f1 compiled 2078 matching code files
with 25 pinned packages. The two-client feature-OFF TLS flow passed 71 checks:
two advertised endpoint redirects from bootstrap core 50054 to owner core 50078,
eight character-list checks, eight movements, four cross-core warps and a private
map round trip. Five owned children and SQL stopped normally; three content files
were restored. Full malformed dispatcher/socket behavior is source-reviewed;
executable native tests cover the actual decoder/service. See
[the routing report](../reports/map_routing_ecs_retirement_2026-12-02.md)
for evidence and unplayed content limits. Normal installation and VPS deployment
remain separate. No additional native map owner was found; coordinate aliases
and unused MapWorld APIs are the next small compatibility cleanup. Dynamic zones
remain gated by broader multiplayer/content acceptance.

## Twenty-eighth checkpoint: coordinate compatibility and unused MapWorld API

The native coordinate union/bitfields, their type aliases, `ESectree` and old
size constants are removed. LZO/raw loading, terrain export, AI validation and
bootstrap use explicit ECS package packing and signed decoding; callers use
`SectorSize`/`CellSize`. Base coordinates are divided before adding page offsets,
with int64 intermediates and the same low16 wrapping. Bootstrap's historical
coverage and unsigned neighbor-division rules remain unchanged. The attribute
flags remain active data/gameplay values.

Call searches verified no users of `GetRandomLocation`, `PurgeNPCsInMap`, the
two-argument vnum count or the sector version field, so those APIs and their
unused functors were deleted. The BattleArena count, active purges, movement
queries, loaders and GM image export retain their actual ECS service paths.
The boundary guard prevents the retired aliases/APIs from returning.

The Release build and 117 selected native tests passed (23.50 s).
The new coordinate fixture passed 68 assertions, with 53 fixed cases independently
matched to actual parent MSVC headers. Two controlled valid ECS grids exercise
real LZO page loading and TGA export at negative nonaligned and signed16 seam
origins, including 64 pixel checks. Bootstrap ASAN passed 963 checks with frozen
inputs. Unity 6000.3.27f1 compiled 2078 matching code files with 25 pinned packages;
the unchanged two-client TLS validator passed 71 checks, including advertised
endpoint selection, movement, cross-core warps and a private-map round trip.
Five owned children and SQL stopped normally; three content files were restored.
No Unity source or packet format changed. See
[the compatibility report](../reports/map_compatibility_retirement_2026-12-02.md)
for evidence and raw-grid/rendering/content verification limits. Normal-server
and VPS deployment remain separate. The next small compatibility cleanup is
unused spatial coordinate caches and the duplicate Z component; this audit found
no additional native map owner or unused MapWorld method. Dynamic zones remain
gated by broader content/multiplayer acceptance.

## Twenty-ninth checkpoint: spatial coordinate duplicates

`SectorPlacement` holds only the full sector owner generation; its coordinate
copies are removed. `PositionZ` is gone from factory, sync, admission and invariant
paths; `Position.z` owns height. Desired position/map and committed membership
remain distinct. Existing owner/member validation, event order, dirty/no-op
behavior and revision/map-generation admission fences remain. A boundary shape
guard prevents the caches and duplicate component from returning.

The Release build and 117 selected native tests passed (24.07 s).
Frozen-input ASAN passed 58645 actual spatial/movement/Show and
956 membership checks. Native query and real PC/NPC ADD fixtures
also cover full world/entity generations and positive/negative Position.z.
Unity 6000.3.27f1 compiled 2078 matching code files with 25 pinned packages and
passed 76 two-client TLS checks: seeded main/peer ADD heights +77/-120,
advertised endpoint selection, eight movements, four core warps and a private-map
round trip. Five owned children and SQL stopped normally. Both original SQL Z
values and three fixture content files were restored. Only the Unity editor
validator changed; packet layouts and production codecs remain.

See [the spatial state report](../reports/spatial_state_retirement_2026-12-02.md)
for evidence and scope. Live height assertions cover initial packets; native
tests cover later height updates and membership/Show behavior. Rendering,
full content progression and VPS crowd capacity remain unverified here. The
unchanged admission rollback is not a full position/map transaction. Normal
deployment remains separate; broader content/multiplayer acceptance still gates
dynamic zones and CH changes.

## Thirtieth checkpoint: character regeneration, death and stun timers

Character regeneration, death disposal and stun expiration now use a
character-scoped instance of the ECS deadline kernel. The generic event engine's
three slots, callbacks and cancellation paths are retired. Dead summoned horses
shared the old death slot; their sixty-second timeout now captures and validates
both horse and rider generations and reciprocal links. Ordinary map transfers
retain character work. Other effect, quest, pet, save and session timers remain
separate work on the generic engine.

Actor/task generations, context and an independent reservation serial fence
dispatch and cleanup, including task-version wraparound and reentrant component
observers. Consumed callbacks can publish successors without old finish or
exception cleanup erasing them. Owner-thread and read-only query guards remain;
this service does not permit parallel mutation of the character registry.
The existing priority queue remains appropriate; stale heap entries now also
validate their scheduling-order stamp before taking an equal-deadline position.
The heartbeat runs generic events before character timers, followed by map
activities and spawns. Equal-pulse ordering across these domains changes; legacy
event counts no longer include migrated work and are not performance evidence.

See [the character timer report](../reports/character_timer_ecs_retirement_2026-12-02.md)
for the final build, native, sanitizer and Unity evidence and remaining limits.
Release and 118 selected native tests passed; frozen-input sanitizers passed
107692 checks. Unity 6000.3.27f1 compiled 2078 matching code files with 25 pinned
packages and passed 87 two-client checks: two real positive PC recovery ticks
3000.0073 ms apart, native melee NPC death/delete on both clients, existing
height assertions, eight movement broadcasts, four core warps and a private-map
round trip. A normally granted starter sword was equipped and then returned to
the owned clone's inventory. Five owned children and SQL stopped normally;
original HP/Z and three content files were restored. Stun expiry is covered by
the native production-path tests, not a played Unity stun scenario.
Partial stun status rollback is fenced against successor work; this is not a
transaction covering all outward gameplay effects. Dynamic zones and CH changes
still require broader content/multiplayer acceptance.

## Thirty-first checkpoint: retire pointer events and measure 3000-player timers

Parent `d92bbd6c`. `ecs::timers::TimerService` replaces the intrusive generic
event object, backlink and info/callback macros. Owners retain non-owning values
with the complete ECS task identity and independent reservation serial. Typed
payload ownership transfers into the ECS handler; dispatch keeps a temporary
lease across cancellation and registry replacement. The old `world/event.*`,
`world/event_queue.*` and `core/stable_priority_queue.h` are removed. A source
boundary check rejects their return. Existing map and character deadline
runtimes retain their own ownership; generic timers do not replace them.

The service guards its owner thread before mutable global access and fences
late global teardown. The kernel checks both task revision and scheduling order
after callbacks, retains the complete handler during node retirement and treats
optional compaction as best effort. Rescheduling publishes deadline metadata
after successful queue insertion. Migrated scheduling/publication cleanup fences
actor, descriptor or domain ownership around outward actions; quest names use owned strings and PvP
countdowns resolve a stable domain key. World mutation remains owner-thread-only.

The comparison replays 3000 active-player timer demand, including effects,
recovery, personal quests, pets, poison/fire, save/ping and continuous delayed
combat reservations. The four profiles peak at 23527 to 38302 live timers;
three-pulse poisoned recovery is modeled at its real cadence. The old backend
was a sorted vector, not a heap. The production heap reduces total modeled timer
work by roughly 49–73%; replacing that heap with the experimental hierarchical
wheel saves another 14–16.5% in timer work. In the aligned heavy profile, p95
whole-pulse timer work is 12.239 ms old, 2.444 ms heap and 1.989 ms wheel. The
production heap is retained: the wheel's absolute gain is small and its
allocation-failure path still needs hardening. The model excludes gameplay
calculation, AI/visibility, networking, SQL and quest-script CPU; it is not proof
of capacity for 3000 connected clients. Requested allocation grows compared
with the compact old queue; it is not an RSS measurement.
All timer families share one synthetic replay queue for this comparison. The
actual generic, character and map runtimes remain separate, and recovery had
already migrated to CTS. These percentages are not an observed incremental
whole-game gain from retiring only the remaining generic pointer events.

See [the retirement report](../reports/pointer_timer_retirement_2026-12-03.md)
for the final frozen benchmark, native, sanitizer and owned Unity evidence,
including failed attempts and the integration defect they exposed. The active
Unity validator is delivered as
`docs/patches/unity_timer_retirement_2026-12-03.patch`. Normal installations and
the VPS are not deployed by this checkpoint. Broader multiplayer/content
acceptance and off-host capacity remain gates before dynamic zones.

The final Release build and 121 selected native tests pass, together with eight
ASAN executables totaling 70639 checks, pinned Unity compilation/calendar
validation and 96 owned TLS checks. The final live flow covers recovery,
positive native damage/death/delete, general AffectSystem stun natural expiry,
movement and map/private-map warps. The owned stack and SQL clone stop normally
and restore HP/Z and content fixtures. Retained quest empty-name semantics,
PvP successor cleanup and Warrior motion reentry have focused regressions too.
Broader Unity content coverage and 3000 actual clients remain untested.

## Thirty-second checkpoint: population and visibility compatibility APIs

Parent `c993bf8b`. A follow-up audit of map runtime, spatial/warp/routing and
map-owned dungeon/story/raid controllers found no remaining native map-state
owner beside ECS. This checkpoint removes two concrete API remnants, rather
than introducing another storage migration: the `UpdateSectree` forwarding
adapter and MapWorld's integer-index monster count/purge methods.

Building, movement and ground-loot callers now invoke VisibilitySystem::Refresh
directly. BattleArena passes its captured map handle to a stateless population
service; the redundant per-monster tree collection and old functors are gone.
The service uses the existing ECS membership snapshot/cursor, preserving pet,
missing-type and stone-tag selection policy and rejecting stale/cross-world
ownership. A small production binding supplies character disposal. No new map
registry, population cache or map-index directory is added.

See [the checkpoint report](../reports/map_api_retirement_2026-12-03.md) for
verification, audit evidence and the remaining acceptance boundaries. Live file
loaders, coordinate/entry services, integer content identities and gameplay
disposal hooks are separate required operations. CH/wire/zone changes remain
deferred. This checkpoint is not a normal-server or VPS deployment.

The final Release build and 122 selected native tests pass. Population, Arena
and Spatial ASAN runs pass 59315 checks in total, alongside pinned Unity
compilation/calendar validation and 96 owned TLS checks for login, movement,
combat/affect lifetime and map/private-map warps. The owned stack and SQL clone
stop normally and restore HP/Z and content fixtures. Full BattleArena waves and
ground-loot expiry were not replayed in Unity in this checkpoint; broader
content/multiplayer acceptance remains before zone work.

## Thirty-third checkpoint: location validation and nearby position search

Parent `b2edb58d`. MapWorld's three position methods and the SpatialHelpers
forwarders are removed. Network entry, party, atlas/dungeon, AI, combat and
warrior callers use a small ECS location service whose core accepts the actual
map runtime. The 161 search offsets move into that module; the global array,
macro and unused Coord type are retired. No new map/position cache is introduced;
the existing Terrain::Movable cache remains the hot-path implementation.

The extraction preserves candidate order, Z/output writes, missing-private login
fallback and the distinction between bound-page movability, nearby search and
metadata/sector-only login admission. Checked int64 addition defines overflowing
search candidates instead of retaining signed undefined behavior. Native tests
cover actual terrain/metadata/generations, and the owned Unity harness adds an
opt-in missing-private login seed and authoritative map/coordinate probe.

See [the checkpoint report](../reports/map_location_retirement_2026-12-03.md)
for verification and the editor delivery patch. File loading/export, numeric
identity formats and CH/peer policy remain separate operations; dynamic zones
and parallel world mutation are not introduced by this checkpoint.

The final Release build and 123 selected native tests pass. Location, Spatial and
Warrior mobility ASAN runs pass 73548 checks in total, alongside pinned Unity
compilation/calendar validation and 102 owned TLS checks. The new SQL-backed
entry probe confirms missing private index 410777 resolves to public map 41
without changing coordinates, with an ordinary observer login as the control.
Movement and core/private-map warps also pass. The controlled stack and SQL clone
stop normally and restore map_index/X/Y/Z/HP and content fixtures. Native tests
cover the edge/overflow cases; broader content/crowd acceptance remains.

## Thirty-fourth checkpoint: map files and terrain image export

Parent `a7a4d7a9`. MapWorld's settings, region, world-build, terrain, dungeon-area
and TGA file methods are removed. Metadata, terrain import/export and startup
coordination now receive the existing ECS runtime, membership and full map
handles. The production binding supplies the current hosting/spawn policy.
MapWorld contains composition/lifetime and direct ECS accessors; no parallel
world or file-owned terrain/metadata store is introduced.

Valid JSON, LZO page and AER1 formats remain, including successful zero-axis LZO
imports. Checked numeric parsing prevents narrowing and coordinate overflow.
Malformed area batches are rejected before publication. Startup preserves its
committed prefix and retires only the current map on terrain failure, with full
generation checks around spawn callbacks. TGA export preserves scale and colors,
checks allocation/header bounds, and fixes raster positions after missing or
unbound pages rather than shifting subsequent pixels into the holes.

See [the checkpoint report](../reports/map_files_retirement_2026-12-03.md) for
the format contracts, portable Unity editor patch and verification scope. The
final Release build and 124 selected native tests pass. File-service and Spatial
ASAN runs pass 58870 checks, alongside pinned Unity compilation/calendar
validation and 106 owned TLS checks for entry, movement, timers and map/private
warps. The real GM export produces a verified, archived 2560x2560 TGA of
26214418 bytes. The controlled stack and SQL clone stop normally and restore
map_index/X/Y/Z/HP and content fixtures. Broader content/crowd acceptance remains;
formats, CH/peer policy and dynamic zone/concurrency changes are separate work.

## Private instance index boundary

The first private instance of template 1 has index 10000 (slot zero). The
allocator, warp routing and arrival checks use the same template-index rule.
Arrival checks the public template against the core's allow list and places
the character in the original instance. Summoning and saved-point commands
also classify 10000 as private. Older saved destinations in private instances
are rejected on use and the player can still clear the slot.

The spatial lifecycle regression exercises actual warp arrival at 9999, 10000
and 10001. The [Unity test patch](../patches/unity_private_map_index_boundary_2026-12-03.patch)
adds a loopback check to the existing map smoke test. Set `PrivateTemplateIndex`
to 1 and `FirstPrivateMapAckRequired` to true. A fresh core must host both the
public starting map (41) and template 1. The client acknowledges the warp,
reads its map index and coordinates from the server, reconnects and returns to
41. `LegacySavepointRequired` with an unused `LegacySavepointSlot` also tests
a saved destination of 10000 in the isolated SQL clone.

On the December 3 local run, the previous server disconnected the Unity
client on warp acknowledgement. The corrected Release build passed 28 selected
CTest cases and all 75 Unity checks using Editor 6000.3.27f1. The server
reported map 10000 at (1191000, 427200) after acknowledgement. After the
return warp, attempting to use the old saved destination kept the player at
the same position on map 41.

## Alternatives and next checkpoints

Keeping an ECS mirror beside the native map index would allow the two to drift.
The migration transferred the published directory and state to ECS incrementally,
then retired gameplay facades and finally their diagnostic attachments. The live
map world now has one ECS authority. The following checkpoints separate completed
map storage work from the remaining services and concurrency changes:

1. **Map/sector identity, state and lifetime:** implemented in ECS, with no native
   map/sector facade or attachment lease. Regression tests cover clone, terrain
   sharing, teardown callbacks, generation reuse and the retained AI runtime.
2. **Queries and profiling:** callback-safe enumeration and read-only worker
   snapshots remain separate. Dense visibility and real TLS movement/combat have
   been profiled; combat fan-out tails and off-host/VPS capacity remain unresolved.
   These measurements do not establish parallel world mutation safety.
3. **Respawn state and scheduling:** implemented in a map-world-owned ECS runtime,
   replacing pointer-linked `REGEN` records and timers. Confirmed actor-origin
   links govern population release; dedicated correctness and playable-flow
   verification accompany the eighteenth checkpoint.
4. **Map gameplay retirement and verification:** controller/run ownership,
   map-bound activity timers, guild lands, quest targets and calendar-controlled
   map waves, NPC proximity triggers, temporary actor lifetimes and ground loot
   runtime ownership/deadlines, terrain-region writes and building collision
   cleanup and the endpoint directory are now ECS. The nineteenth through
   twenty-seventh checkpoints record their targeted checks;
   complete broader multiplayer/content acceptance before starting dynamic zones.
   Character regeneration, death and stun deadlines are ECS in the thirtieth
   checkpoint. Other actor/account/session scheduling uses value handles into
   the ECS kernel in the thirty-first checkpoint, retiring the pointer event
   backend. Interserver wire/peer policy and integer identity formats remain
   separate architecture work.
5. **Compatibility formats and acceptance:** placement coordinate caches and
   duplicate Z state are retired along with sector aliases and unused MapWorld
   APIs. Position, logical map and committed sector owner retain their separate
   ECS roles. Integer content/save/warp identities, disk formats and peer-lifetime
   policy remain compatibility or distinct later architecture work. Complete
   broader content/multiplayer acceptance before zone work.
6. **Zone ownership, after the retirement gate:** introduce one authoritative
   writer per zone, boundary read snapshots, validated commands and transfer
   barriers. Choose storage isolation or owner-side commit before allowing worker
   mutation of live state. Reuse the worker pool and deadline rules; an owner flag
   does not make parallel writes to the shared actor registry safe.
7. **CH/core management:** adapt startup, routing, map registration and manager
   configuration to the channel-scoped process model. The fixed 64-map setup
   packet and DB registration require a coordinated protocol change. Separate
   `TemplateId`/`InstanceId` semantics remain deferred; current content/save/warp
   indices and the `template * 10000 + slot` encoding are retained.

The earlier direction in `channel_zone_runtime_direction.md` remains the target:
one GameServer process per CH, dynamically partitioned simulation zones and a
common worker pool. Zone split/merge policy and process consolidation are still
future work; this checkpoint does not implement them.

## Verification requirements

- Pure ECS tests: duplicate/invalid publication, rollback without leaked entities,
  map and sector generations, map-index reuse, cross-world handles, draining
  lookup, stale snapshots, owner-thread enforcement and randomized lifecycle.
- Native GameServer test: real map load/lookup, private cloning, terrain sharing
  and copy-on-write, callback-time lookup and rejected entry, reentrant teardown,
  repeated clone/destroy without leaked ECS entities.
- Run the existing AI search/deadline/worker tests and native AI integration
  alongside spatial, character, config, transport and lifecycle regressions.
- Spawn tests cover capacity and origin release, confirmed-link exceptions,
  deadline/reset ordering, no catch-up bursts, zero-time/one-shot policy, nested
  creation, stale map/dungeon generations, owner guards and real actor respawn.
- Map activity/controller tests cover full owner/map generations, stable ties,
  late dispatch, reentrant cancel/reschedule/finish, constructor publication,
  teardown replacement, archived persistence and domain/source-runtime cleanup.
- A Unity compilation, validators and real login/movement/warp/dungeon flow,
  together with the affected arena/story/raid paths, are required before deploying
  or calling this migration a completed playable change. Native checks alone do
  not satisfy that integration gate. The nineteenth checkpoint records the
  targeted passed flows and the remaining unplayed content before zone work.

First-checkpoint logs are under `E:/AurigaBuilds/map-ecs-20261201`; second-checkpoint
logs are under `E:/AurigaBuilds/sector-ecs-20261201`; catalog-checkpoint logs are under
`E:/AurigaBuilds/map-catalog-20261201`; query-checkpoint logs are under
`E:/AurigaBuilds/sector-queries-20261201`; membership-checkpoint logs are under
`E:/AurigaBuilds/sector-membership-20261201`; terrain/draining-checkpoint logs are under
`E:/AurigaBuilds/sector-terrain-20261201`; bootstrap/ownership-checkpoint logs are under
`E:/AurigaBuilds/map-bootstrap-20261201`; terrain COW follow-up logs are under
`E:/AurigaBuilds/terrain-cow-20261201`; isolated integration and dense-spatial logs
are under `E:/AurigaBuilds/map-live-20261201`. Server deployment is separate from these
architecture checkpoints.

Spawn/respawn retirement evidence is under `E:/AurigaBuilds/map-spawn-ecs-20261202`.

Map gameplay retirement evidence is under `E:/AurigaBuilds/map-gameplay-ecs-20261202`.
