# Map endpoint directory ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `1063afac`.
This checkpoint retires the endpoint directory used by login and cross-core
warp. It retains the inherited tick scheduler and adaptive workers.

## Runtime and integration

The remaining legacy map endpoint directory has been retired. `CMapLocation` and
`world/map_location.h/.cpp` are removed. Route records now live in a dedicated
EnTT registry owned by `ecs::map::routes::Runtime`; its hash index holds
non-owning entity handles. `ecs::map_routing` exposes the owner-checked service
API and resolves coordinates through the existing ECS map metadata catalog. The
directory describes advertised remote endpoints independently of which maps this
process currently simulates.

Every production consumer now uses this service: Database map announcements
register routes; account character lists resolve saved positions and the
empire-start fallback; successful character creation resolves its spawn;
movement/warp resolves the destination; typed world utility items check recall
destinations; and the Lost Castle UI checks that its lobby and dungeon share a
reachable endpoint. Unused legacy includes and the spatial fixture's old class
stub have also been removed. Coordinate lookup still reports the metadata map
index on a route miss while preserving the caller's address and port. The
private-map base-index guard, channel selection, and local private-map
address/port override remain in the warp path.

Database announcements retain the native count-byte plus `TMapLocation` wire
format. Dispatch now uses the actual payload length and accepts announcements
only from the Database descriptor. It requires the complete declared frame,
copies packed rows with `memcpy`, checks every consumed positive map index, and
validates the bounded IPv4 host and nonzero port before publishing any route.
The first zero map index remains the row terminator; fields after it are
ignored. A row whose first index is zero is an accepted no-op, including the
empty host/zero port used by empty or auth peers. Zero-row frames are also
accepted. Truncated or trailing data, invalid consumed indexes, invalid
endpoints, and unterminated endpoint hosts on nonempty rows reject the entire
malformed frame before its first registration. This is validation atomicity, not
a transactional valid batch: an allocation failure during later registrations
may leave an already inserted valid prefix, as the previous batch behavior
could. Individual route insertion rolls back its own incomplete record.

Both existing compile-time layouts remain unchanged: `ENABLE_GENERAL_CH` adds
the original channel byte to `TMapLocation`; without it, that byte is absent.
General-channel lookup tries the requested channel before channel 99.
Feature-OFF lookup normalizes all routes to channel zero. Both policies preserve
the first valid endpoint registered for a key. The current live configuration
remains feature-OFF; this work does not enable general channels or change the
Unity packet layout/codecs.

The native fixtures cover the actual runtime/service and announcement decoder in
both macro configurations, including complete-frame rejection and empty/sentinel
compatibility. The Unity validator's added bootstrap discovery follows the
production `Metin2ClientBootstrap` network sequence: receive the character list
from the bootstrap endpoint, close that connection, reuse the authenticated
login key and client cipher at the advertised owning core, then select the
character and complete loading/main-character/version/enter-game phases. Its
existing warp flow likewise disposes the old connection and reconnects to the
received destination before selection. The fixture explicitly restricts the host
to loopback and checks the advertised address; using its configured host is
therefore equivalent within this fixture. This is transport/protocol parity, not
a rendered bootstrap/UI or client FPS test.

Peer withdrawal, endpoint replacement and generation tracking remain deferred:
the existing wire protocol does not identify route lifetimes, so first
registration remains authoritative until directory teardown. Channel-process
consolidation, dynamic simulation zones and worker-pool/world-mutation
architecture remain separate later checkpoints. The inherited tick scheduler and
adaptive multithreading work remain the foundation.

## Verification

Artifacts: `E:/AurigaBuilds/map-routing-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Final Release build | GameServer, Database, LoginServer and selected test targets passed | `build1.log`, `build2-final.log` |
| Native regression | 116/116 passed, 23.34 s | `final-native.log` |
| MapRouteTests AddressSanitizer | 2615 checks, exit 0, no report, 100.36 s; 13 instrumented translation units / 9 watched headers | `asan-routes/exit.json`, `asan.log` |
| MapRouteAnnouncementTests AddressSanitizer | 1245 checks, exit 0, no report, 93.92 s; 14 instrumented translation units / 9 watched headers | `asan-announcements-off2/exit.json`, `asan.log` |
| MapRouteAnnouncementGeneralTests AddressSanitizer | 1251 checks, exit 0, no report, 92.56 s; 14 instrumented translation units / 9 watched headers | `asan-announcements-on2/exit.json`, `asan.log` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit 0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Two-client Unity TLS flow | 71 checks; 2 character-list endpoint redirects from 50054 to advertised 50078, 8 validated character lists | `live1/unity-proof/result.json`, `flow.log` |
| Map regressions | 8 movement broadcasts, 4 core warps (50056/50078/50056/50078), 1 private-map creation and 2 private-map warps | `live1/unity-proof/result.json` |
| Native generation/cleanup | ECS-only worlds on 3 cores, private-map 410000 round trip; all 5 children stopped without force | `live1/unity-proof/stack.json` |
| Owned fixture cleanup | 3 content files restored byte-for-byte; owned SQL 33317 stopped with exit 0 | `live1/live-owner.json`, `owned-content-result.json` |
| Portable Unity delta | Applies to captured active-workspace baseline | `unity-patch-check.json` |
| Final aggregate | Source/runner/binary hashes, all owned endpoints stopped, branches and primary pending changes preserved | `final-verification.json` |

The five new CTest cases are `map_routes`, `map_routing_service`,
`map_routing_general_service`, `map_route_announcements` and
`map_route_general_announcements`. Native fixtures compile the actual service
and decoder with the current feature-OFF layout (274 bytes) and explicit
`ENABLE_GENERAL_CH=1` layout (275 bytes). They cover exact-channel precedence,
CH99 fallback, first registration, replay/deduplication, 1024-route growth,
copied results, exact private indexes, owner/read-only guards, metadata coordinate
boundaries, missing-world initialization and remote simulation retirement.
Decoder tests cover every truncation of a two-row frame, trailing/count mismatch,
unaligned input, invalid later rows, 255 empty auth peers, all 64 map entries,
zero sentinels, endpoint validation and unchanged outputs on misses.

The final sanitizer runners instrument all 12 map-runtime sources plus each
fixture and, where used, the actual routing service. Supporting libraries are
linked from the existing Release build; this is not a fully instrumented server.
Watched inputs and runner files remained unchanged during and after each run.
Initial announcement sanitizer links exposed the missing Windows `ws2_32`
dependency. CMake now declares it; failed first-run artifacts are retained and
the final standalone reruns succeeded. No production C++ change was needed.

The active Unity editor validator contains the opt-in routing flow; its portable
delta is [the Unity patch](../patches/unity_map_routing_2026-12-02.patch).
The isolated package was updated with the final binary, using an owned SQL clone
and existing dedicated accounts. Three owned fixture content files were restored.
The normal local server installation, normal SQL and VPS were not deployed or
restarted. Primary pending changes remain intact; Unity remains on `/main`.

## Scope and next work

Live Unity ran with the current feature-OFF GameServer. General-channel behavior
is covered by native ON/OFF builds, not by a live feature-ON stack. The valid
Database dispatch path ran in real GameServer startup. Malformed socket stream
reassembly, unauthorized-descriptor closure and `CInputDB::Process` error handling
were source-reviewed; native executable coverage directly exercises its real
decoder/service, not the complete dispatcher. The flow uses headless production
Unity TLS/codecs, not rendered UI, scene performance or crowd combat.
Character creation, recall-item gameplay and full Lost Castle progression were
not newly played in this checkpoint; their migrated callers compile and share
the tested routing service. No throughput/latency speedup is claimed.

No additional native owning map backend was found in the follow-up audit.
Remaining small compatibility cleanup includes `MapTypes.hpp` SECTREE aliases
and four `SECTREEID` uses in `MapWorld.cpp` / `AISearchSnapshot.cpp`; the existing
`SectorCoordinates.hpp` helper can replace them while preserving signed16 and
integer-division file/package semantics. Some unused MapWorld query APIs also
remain. Integer content/save/warp identities and their private-index encoding,
LZO/ATTR disk loading, platform file I/O, generic actor/account/session events,
fixed setup/DB packet limits and peer-lifetime policy are separate compatibility
or architecture work. Broader content/multiplayer acceptance remains a gate
before dynamic zones or CH process consolidation.
