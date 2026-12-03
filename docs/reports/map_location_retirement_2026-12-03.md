# Map location API retirement - 2026-12-03

Branch: `map-system-to-ecs`. Parent: `b2edb58d`.

## Runtime change

`MapWorld::IsMovablePosition`, `GetMovablePosition` and `GetValidLocation` are
removed, together with the two SpatialHelpers forwarding functions. Login,
party, atlas, dungeon, AI, combat and warrior callers use `ecs::map_location`
directly. The production binding supplies the current world to the pure
`ecs::map::locations` module; it adds no registry, map directory or position cache.

The immutable 161-point nearest-position table now belongs to MapLocations.
Its integer values and ordering were compared independently against the parent
commit. The unused global array, count macro and Coord typedef are removed.
IsMovable calls the existing Terrain::Movable implementation, retaining its
owner-side sector/epoch cache and its requirement for a bound terrain page.

FindMovable captures one full map identity for the search. It preserves the old
candidate order, missing-map failure coordinates and the caller's Z without
reading it. Its unbound-terrain and negative-candidate rules deliberately remain
distinct from IsMovable. Candidate addition uses int64 and skips values outside
int32; this defines the previously undefined signed-overflow edge without
changing representable candidates.

Login validation checks the map definition and hosted sector, not terrain
walkability. A hosted private map retains its identity; a missing private index
falls back through the existing repeated `/10000` rule. Negative coordinates
and missing definitions/sectors fail without changing outputs. The unused
empire argument and dead historical branch are removed. Caller-side fallback
and failure logging remain. The binding never reads initial output values:
PlayerLoad can supply an uninitialized position/index, and only successful
validation writes index/X/Y. No path reads or overwrites the caller's Z.

## Verification

Artifacts: `E:/AurigaBuilds/map-location-service-20261203`.
The focused pure-core native run passes **14685 checks**, including golden
search order across cell phases, page binding/flags, cache invalidation and world
reuse, missing/stale/cross-world handles, overflow, negative positions, private
fallback, metadata-only admission, output preservation and worker rejection.
The production native map integration also checks the binding's Z, aliasing and
failed-output contracts.

The final Release build and all **123 selected native regressions pass**
(29.40 seconds), including the production map-loader/binding integration,
spatial/visibility, AI, combat, party, warrior, timer, private-map and routing
checks. The source boundary rejects the retired API names and global search
table/type. Independent review confirmed all 161 numeric offset pairs against
the parent and the prior position/fallback/output policy.

All three AddressSanitizer executables pass without sanitizer reports:
MapLocation 14685, Spatial 58642 and Warrior mobility 221 checks,
**73548 total**. Relevant translation units and the ECS map runtime are
instrumented; shared supporting libraries remain Release builds. Source/header
and runner-input hashes are immutable and match the current tree. This is not a
fully instrumented GameServer or a thread-sanitizer run.

Pinned Unity `6000.3.27f1` compilation and calendar validation pass with 2078
current code/assembly-definition hashes matching the owned snapshot and 25
package versions preserved. The portable editor patch was apply-checked against
the task's captured baseline.

## Owned Unity probe

The editor validator gains an opt-in location check; runtime packets/codecs are
unchanged. After ordinary dedicated-account seeding in the verified SQL clone,
the harness assigns only actor0 the missing private index 410777, with public
template 41 and otherwise unchanged seeded coordinates. SQL readback is recorded
before any Database/GameServer child starts. Unity compares its initial main
packet with the authoritative `/state` map/index/coordinates and checks an
ordinary public-map observer as the control.

The wrapper saves original map_index/X/Y/Z/HP before fixture seeding and restores
them only after the controlled stack has stopped and its caches have flushed.
The optional flag leaves the ordinary harness flow unchanged. The portable
editor change is `docs/patches/unity_map_location_2026-12-03.patch`.

The final owned `live1` run passes **102 Unity TLS checks**. SQL seed/readback
records actor0 at map 410777, X=986600, Y=271100 before server startup. After
login, Unity's main packet and authoritative state query agree on X/Y, and the
server reports map 41. The ordinary observer also reports map 41. Both original
main/peer Z checks pass (77/-120). The remaining flow verifies recovery,
damage/death/delete, general-affect stun natural expiry, eight movement
broadcasts, four core/map warps and private-map creation/round trips with the
server generation/retirement proof.

All five owned stack children stop without forced termination (expected exit
codes 0/1), and the owned SQL clone exits 0. Original map_index/X/Y/Z/HP values
and three content files are restored. Final verification ties the current
source/runner hashes, binary, native/ASAN counts, SQL seed and restoration,
Unity source/package/workspace preservation and stopped endpoints together.
These are real network/session/codec checks in Editor batch mode; no rendered
scene, FPS or 3000-client crowd was measured. Terrain-edge/overflow cases are
native tests, not played Unity scenarios.

## Remaining boundaries

MapWorld remains ECS composition/lifetime and map-file loading/export. Integer
save/content/warp identities, private index encoding and CH/peer wire policy are
retained compatibility boundaries. Dynamic zones, CH consolidation and parallel
world mutation remain deferred. This extraction makes no new throughput, FPS,
VPS or 3000-client capacity claim and is not a normal-server/VPS deployment.
