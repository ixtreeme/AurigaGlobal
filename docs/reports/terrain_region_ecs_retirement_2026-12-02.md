# Terrain region ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `1e34d855`.
This checkpoint removes the old integer-index terrain-region API used by guild
buildings and Lost Castle walls. Existing tick/adaptive worker improvements
remain; dynamic zones and CH consolidation are still deferred.

## Direct ECS terrain operations

`MapWorld::ForAttrRegion`, its Cell/RightAngle/FreeAngle helpers and
`EAttrRegionMode` are removed. `ecs::map::TerrainRegion` receives a complete
`MapHandle`, rectangle/rotation and explicit mask. It resolves every touched
sector once per footprint, checks source/page/revision identities and stages
replacement COW pages. Publication changes every validated page without an
allocation or callback between them. Missing terrain/sector or stale identity
rejects the whole write; allocation failure propagates before publication.
Valid no-op writes succeed. Check fails closed and honors its supplied mask;
the retired helper always checked `ATTR_OBJECT` regardless of that argument.

Normal footprint rounding, integer division, free-angle truncation and the
original `3.14f` trigonometry remain. Twenty static footprint goldens were
recorded from the actual parent-commit raster, independently of the new code.
They include right/free angles, odd dimensions, unsnapped edges, sector borders
and the old negative-angle behavior. In particular, negative right angles
retain the original empty-footprint policy; angle normalization is separate.

Checked arithmetic rejects negative/reversed coordinates, overflow and sector
packing aliases beyond the old writable signed16 range. Raster work is bounded
at 4,194,304 cells / 8,388,608 iterations; a real 1024-by-2048-cell dungeon-sized
operation is covered. Worker snapshots and private-map templates retain their
immutable pages while region writes detach only the edited data.

## Collision ownership and failure recovery

Buildings use captured land/building map generations, rather than resolving an
integer map again for each cell. A failed new footprint emits no building ADD
or NPC and leaves no partial terrain write. Checked prototype-coordinate and
rotation conversion prevents overflow before spatial insertion.

Making Remove atomic exposed a teardown problem: after an active map lost one
terrain page, destroying a building could forget an unremoved valid prefix.
`ecs::building_collision::State` now owns that footprint on an independent ECS
entity allocated before Set. The building's Link is non-owning. Raw destruction
and ordinary teardown detach the actor while failed/throwing cleanup remains
owned in an allocation-free intrusive pending queue. One preallocated activity
watchdog retries pending work once per second; it does not scan all buildings.

New placement on the affected map, including forced altar construction, waits
for pending cleanup. Apply/Release constructor and removal callbacks also fence
same-map admission, preventing an old cleanup from clearing a successor's bits.
Retired map generations discard their old leases; a membership teardown hook
does so during map drain without affecting reversible active-map detach.
Public access retains owner-thread/read-only traversal guards. Direct raw
destruction of the service controller is terminal infrastructure teardown;
supported source-building destruction keeps its independent lease alive.

Lost Castle barrier conversions use the dungeon's captured MapHandle. The
shared production `LostCastleTerrain` helper is tested directly. Its preflight
wrapper covers Create, layout/wall installation, flags and plan allocation;
failure/exception cancels the private instance and returns an empty plan so the
existing typed-entry job releases its reservation. SQL and packet layouts are
unchanged.

## Unity verification flow

The active Unity 6000.3.27f1 validator adds an opt-in terrain flow to the existing
two-client guild-land fixture. For rotations 0, 90 and 45 degrees it probes the
same interior terrain point before placement, while the building exists and
after deletion. Probes use ordinary movement and the existing GM `/state`
response, decoded from the real TLS chat stream. This observes the production
terrain store without adding a server test command. The expected OBJECT bit
sequence is clear/set/clear for each rotation.

Both clients require matching building ADD/DELETE identities and encoded
rotation. A repeated overlapping build must not publish another building;
the owned SQL observer also checks one concurrent row and three distinct
successful builds. Normal movement, cross-core warp and private-map entry/return
then run against the same binary. A portable delta against the captured active
Unity workspace is in
[the Unity patch](../patches/unity_terrain_region_2026-12-02.patch).

## Verification

Artifacts: `E:/AurigaBuilds/terrain-region-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Final Release build | GameServer, Database, LoginServer and selected test targets passed | `build4-final.log` |
| Native regression | 111/111 passed, 17.59 s | `final-native.log` |
| Footprint compatibility | 20 static old-raster goldens; independent recorder from parent commit | `legacy-footprints.csv`, `legacy-footprints-manifest.json` |
| Region AddressSanitizer | 876 checks, exit 0, no report, 34.14 s; 12 instrumented TUs / 7 watched headers | `asan-region/exit.json`, `asan.log` |
| Collision lease AddressSanitizer | 723 checks, exit 0, no report, 49.20 s; 14 instrumented TUs / 15 watched headers | `asan-collision/exit.json`, `asan.log` |
| Actual building/barrier/preflight AddressSanitizer | 571 checks, exit 0, no report, 70.24 s; 16 instrumented TUs / 15 watched headers | `asan-building/exit.json`, `asan.log` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit 0; 2078 matching code files, 25 package pins | `unity-compile.json`, `unity-compile.log` |
| Two-client terrain/building flow | 88 checks; 0/90/45-degree builds, 6 ADDs / 6 DELETEs, 9 server probes with OBJECT clear/set/clear, 3 overlap refusals | `live2/unity-proof/result.json`, `flow.log` |
| Map regression | 8 movement broadcasts, 4 core warps, 1 private-map creation and 2 private-map warps | `live2/unity-proof/result.json` |
| SQL placement/deletion | 3 distinct rows at 0/90/45 degrees; at most 1 concurrent row; final object count 0 and land released | `live2/live-owner.json` |
| Exact overlap rejection | 3 terrain-Check rejections in the retained error log, within the Unity flow's precise time window | `live2/overlap-log-audit.json`, `overlap-lines.log` |
| Native generation/cleanup | ECS-only worlds on 3 cores, private-map 410000 round trip; all 5 children stopped without force | `live2/unity-proof/stack.json` |
| Owned fixture cleanup | Guild/grade/member/land/object fixture rows removed, 3 content files restored, owned SQL stopped with exit 0 | `live2/live-owner.json`, `owned-content-result.json` |

All three sanitizer runs have immutable source/header and runner inputs. The
building run includes actual `building.cpp`, the collision service and the
shared production Lost Castle helper. Existing Core/Lua/item/vcpkg libraries
remain linked; this is not a fully instrumented whole-server binary.

Development checks exposed a fixture-only missing BeginDrain before recycling
a private clone, and a real constructor rollback leaking an empty collision
controller. Both were corrected before the final native/sanitizer runs. The
first owned live seed used a guild name beyond the schema limit; its transaction
rolled back, its SQL process stopped and all fixture content was restored.
That preparation-only failure is retained in `live1`; the corrected flow uses
`live2`.

The second live flow itself passed all 88 Unity checks and returned exit 0.
Its runner's final log assertion read `syslog.txt`, but the expected LOG_ERROR
records are in `syserr.txt`; this harness-only failure is retained unchanged.
The independent post-run audit converts the exact UTC flow window using
Europe/Bratislava time and finds all three records at the production terrain
Check rejection line. Its captured log slice is hashed. SQL independently
observed exactly the three intended builds with no concurrent duplicate, and
the final verifier checks that audit together with all native/ASAN/Unity and
cleanup evidence. No production source changed after the verified builds.

The final GameServer binary SHA-256 is
`c7aa72612c9990e7edd358adb5d3b2466b2f98c5d8f08b2d3dbe5c0e611cb819`.

## Remaining scope

The separate legacy `CMapLocation` endpoint directory remains a next storage/API
retirement candidate. That can preserve the current CH/CH99 routing policy and
wire format; later routing redesign, TemplateId/InstanceId changes, CH process
consolidation and dynamic zones remain separate work. Ordinary actor/account/
session timers remain outside this terrain checkpoint.

The headless Unity flow verifies server terrain flags and network behavior,
not rendered meshes, physical client collision, FPS or crowd throughput. Native
tests execute the actual Lost Castle barrier/preflight helper, but this checkpoint
does not claim a complete playable Lost Castle combat/door progression run.
The normal server installation and VPS are not deployed by this checkpoint.
