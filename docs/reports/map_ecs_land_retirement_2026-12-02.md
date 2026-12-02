# Guild-land ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `3638a996`.
This checkpoint continues retirement of map-related owning legacy state while
retaining the inherited tick scheduler and adaptive worker pool. It is not a
normal-installation or VPS deployment; dynamic zones remain deferred.

## Implementation

`CLand` and the manager-owned heap land objects are removed. `ecs::LandState`
owns the land row, map binding, metadata/object revisions and object indexes.
The manager indexes persistent SQL land IDs to complete ECS entities; it does
not keep another mutable land copy. Public queries return copied metadata or
full entity/snapshot values. Existing commands, quest functions, guild checks
and packet layouts remain compatible.

Buildings capture the land entity and hosted map generation. Land teardown,
owner changes, NPC relations, collision attributes, boot publication and async
construction preparation revalidate those identities around callback leaves.
A retired map index or recycled land ID cannot acquire the former generation's
world mutations. Unhosted land metadata and the existing per-core guild bonus
behavior remain available; hosted NPC/terrain mutations require the exact map.

Durable guild-construction receipts and SQL outcomes remain authoritative.
Stale transient context does not undo a successful persisted exchange. Guild
disband can clear persisted buildings and owner metadata from a non-hosting
core; only the local land-master spawn requires the exact hosted map. A final
review caught the overly broad hosted-map guard, and the remote disband has a
regression with two buildings and synchronous DB-response reentry. SQL schema,
interserver packets and persistent IDs are unchanged.

Unity's land-list binding now applies rows as upserts. The same packet carries
initial lists and one-row owner updates; clearing the whole registry on the
latter previously discarded every other parcel. Map-transition clearing stays
explicit. The runtime fix and the validators are applied in the active Unity
6.3 `/main` workspace; the corresponding portable patch is
[committed here](../patches/unity_guild_land_delta_2026-12-02.patch).

## Verification

Artifact root: `E:/AurigaBuilds/map-land-ecs-20261202`.

| Check | Final observed result | Evidence |
| --- | --- | --- |
| Release native build | Passed after the remote-disband fix | `build6-remote-final.log` |
| Selected native regression suite | 98/98 passed, 14.56 s | `final-native.log` |
| Land/building AddressSanitizer | 384 checks, exit 0, no sanitizer report | `asan-building/retry-remote-clear/exit.json`, `asan.log` |
| Retired-code boundary | No legacy native maps/controllers/land objects | `MapEcsBoundary.py`, included in the final suite |
| Unity compilation | 6000.3.27f1, exit 0; 2078 matching code files, 25 pinned packages | `unity-compile.json`, `unity-compile.log` |
| Unity land validator | Success; codec, upsert preservation and clearing | `guild-land-validator.json`, `guild-land-validator.log` |
| Portable Unity patch | Applies to all four captured source baselines | `unity-patch-check.json` |

Initial compiler attempts exposed obsolete guild fixture dependencies/stubs;
these were corrected with their fail-fast behavior retained. The first sanitizer
link attempt exposed an STL annotation mismatch with the existing Core library.
The successful isolated ASAN build instruments 13 translation units and verifies
their hashes plus the two changed headers throughout the build/run. Existing
Core/Lua/item/vcpkg libraries remain linked; STL container annotations are disabled
to match those libraries. Earlier attempts are diagnostic evidence only.

The final headless Unity TLS flow passed **65 checks** on the newly built
GameServer binary (`2faa1b5b…`). Two independent clients received both land rows,
observed one building create and delete each, and received the owner-zero update
without losing the other parcel. The owned SQL observer recorded the committed
prototype-14308 building row, its later deletion and the released land owner.
Eight movement broadcasts, four cross-core warps and a private-map creation/
entry/return also passed. All three GameServer cores proved ECS-only map boot.
Evidence: `live1/unity-proof/result.json`, `flow.log`, `stack.json` and
`live1/live-owner.json`.

Five owned server children stopped normally without forced termination; the
isolated SQL clone on 33317 exited cleanly. The two fixture lands, dedicated
guild/grades/members and remaining fixture objects were removed, and map regen
content was restored byte-for-byte. The existing normal SQL/server installation
and VPS were not replaced or restarted. Source/ASAN hashes, the deployed test
binary hash and all 2078 Unity code hashes are checked in
`final-verification.json`. The active Unity workspace stays on `/main` with its
pending changes preserved; its four task files remain pending there.

## Scope and remaining work

Native fixtures exercise production building/land code with controlled external
transport/guild/character leaves and real map generation/query services. A live
headless Unity run checks production TLS transport/codecs and real server/DB
operations. It does not establish rendered building models/UI, paid material
debits, altar upgrade gameplay or crowd-combat performance.

Boss encounter algorithms attached to ECS-owned runs and generic actor/account
session timers remain domain systems. They do not restore the retired map/land
backend. CH consolidation, routing/protocol changes, TemplateID/InstanceID
redesign, zone split/merge and parallel world mutation remain later work.
