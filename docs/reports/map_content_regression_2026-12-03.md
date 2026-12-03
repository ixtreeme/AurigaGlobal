# Map cleanup and content regression, 2026-12-03

Branch `map-system-to-ecs`, based on `126af4a9`.

Coordinate-based sector lookups now share `map::Runtime::Locate(index, x, y)`.
The gameplay helper supplies the current world, while membership and fixtures
use their own runtime. The old `MapWorld::SectorAt` entry point is gone.
Dungeon, movement, spawn, building, quest and purge diagnostics identify the
missing map, geometry or sector used by the operation.

The quest entry regression exposed two dungeon lifecycle errors. A nonleader
could allocate a private instance, and the script wrote the player's dungeon
field before the membership service could register the entrant. The server
now checks admission before creating the instance, records only members whose
warp succeeds and retires a newly created instance if nobody enters. A completed
dungeon also marks its state before evacuating the last player. This selects the
three-second completed-instance deadline during synchronous departure instead of
the five-minute abandonment deadline. A refused entry preserves the player's
saved exit and current placement. An independently allocated, empty instance
gets a retirement deadline on refusal. Further refusals preserve that deadline
and a later successful entry cancels it.

During a cross-core warp, the destination occasionally received LOGIN2 before
the source had released the same login. The database returned `ALREADY` and
the transfer failed. The Unity client now opens one fresh connection after
250 ms when that response occurs during a server-directed warp. Cancellation,
other login failures and a second refusal propagate to the caller. A standalone
Unity validator exercises five response/cancellation cases. The editor live
probe uses the same reconnect code as the client.

## Verification

The rebuilt server passed the selected 124 native regressions plus the two
dungeon entry/item tests. The dungeon lifecycle executable passed 770 checks
under AddressSanitizer, including denied entry, a refused warp, partial party
admission and the last member's exit. The spatial executable passed 58,652
checks, including preservation of the saved exit on rejection and its
persistence before sending an accepted warp. The Unity dungeon dialog/ground-picking
validator passed 89 checks, the guild land validator passed, and the client
compiled with Editor 6000.3.27f1.

The local runs used dedicated accounts, loopback TLS connections, real server
binaries and SQL clones. Evidence is under
`E:/AurigaBuilds/map-cleanup-content-20261203` and
`E:/AurigaBuilds/map-content-suite-20261203-100203/dungeon`.
The Unity changes are also stored in
[the portable patch](../patches/unity_map_content_regression_2026-12-03.patch).

| Played scenario | Observed result |
|---|---|
| Three-player dungeon and restart | Two party members entered the same instance, killed a real mob and received the same persisted completion. The outsider was excluded. The rankings and completion survived a server/Database restart. |
| Occupied private dungeon | A quest sent the player to instance 660000. Its owner evacuated the player to lobby 219 on another core and destroyed the original instance 3.024 s after dispatch. The final targeted rerun passed all 98 checks, including the guild-building flow. |
| Guild buildings | Two clients observed the building. At 0, 90 and 45 degrees the tested collision appeared and cleared, three overlaps were rejected, and SQL reflected release and removal. |
| Ground loot | Two clients observed claim protection, pickup and four delete notifications. The claim expired after 10.032 s. Two independent drops expired after 300.003 s and 300.191 s. |
| Respawn, duel and story | The NPC died and respawned, then respawned again after a purge. Both duel participants received the countdown/start and returned. Spy quest offers, replacement and cancellation passed. |
| Eclipse raid | The 203-check run entered twice, reset the first encounter, observed boss removal and returned to the public map. It also checked the living boss, combat state and reset for each of the 12 encounters using GM selection. End-to-end boss kills and raid reward progression remain outside this run. |
| BattleArena waves | The production controller and Unity client ran through the opening, monster spawn, four timed stone spawns, purge and return to map 41 in 520.694 s. The local package lacks the authored arena maps and boss 8616. This run used an isolated map 190, a test entry quest and a real monster prototype. Native tests cover the boss/success branch. |
| Local map smoke | A separate 106-check run covered login, warps, recovery, affects and an attribute export of map 41. The isolated stack shut down cleanly. |

This run identified a ticket loss between warp dispatch and arrival. The
[dungeon ticket regression](dungeon_ticket_arrival_2026-12-03.md) records
the reproduction, repair and follow-up checks. Crowd capacity and VPS
stability require separate runs.
