# Retire diagnostic map facades and runtime attachments – 2026-12-02

Branch: `map-system-to-ecs`. Parent: `9a8934eee0d5a86bb52379d108f018f49be48d90`.

Normal gameplay already used an ECS-only map world, but the GameServer still
linked native map/sector facades for offline diagnostics. Their optional
allocation, binding and pointer-resolution API also remained in the production
kernel. This change removes that diagnostic path and runs the existing regression
fixtures directly against ECS services.

## Removed boundary

All six `tests/server/MapDiagnostics` source/header files and
`tests/server/NativeMapViews.hpp` are deleted. Their source entries are removed
from GameServer and SpatialLifecycleTests. No replacement facade, mirror runtime
or separate diagnostic executable is added. Existing standalone regression
binaries and the GameServer offline CLI are retained and exercise ECS directly.
The former native comparison implementation remains in Git; previous paired
results and raw logs remain in their original artifact directories.

The production map API removes:

- `MapAdapters`, `MapAllocation` and its header;
- `MapFacade`, `SectorFacade`, opaque facade bindings and `Runtime::Resolve`;
- the diagnostic `MapWorld` constructor, `BootstrapAdapters` accessor and stored
  verification adapters;
- adapter arguments to bootstrap/private-instance construction and all optional
  native allocation, binding, deletion and pointer-order paths;
- the now-unused `SectorStaging` aggregate.

`SectorBinding` contains only a package and an optional ECS seed. Public
`Runtime::Publish` accepts geometry, seeds and an optional template-map handle.
Bootstrap uses a private owned-publication entry point; no external allocator or
map object is installed into the runtime.

## Lifetime and retained behavior

The former allocation lease also served as an ownership marker, even when it held
no native allocations. Deleting it without a replacement would allow an occupied
bootstrapped map to retire early. An empty private `BootstrapOwned` ECS component
now records that obligation. Publication inserts it inside the existing rollback
transaction. Retirement still rejects any remaining sector membership before
destroying map/sector rows. Low-level identity fixtures retain their explicit
unowned publication/retirement behavior.

Map/sector handles still validate complete generations and world identity.
Bootstrap preserves the existing grid footprint, neighbor order and deterministic
activation order. Private-index capacity/recycling, template origin, terrain
sharing/COW and owner-thread/read-scope checks are retained. Drain closes all
sectors before callbacks; callback-bearing paths retain handles and validate live
state rather than keeping a native object alive.

Fixtures use actual ECS membership, terrain, queries, private instances and drain
services. They retain reentrant callback tests, failed entry during draining,
retirement from preparation/detach callbacks, stale generation rejection and COW
isolation. The old fake native allocator and its injected `bad_alloc` cases are
removed with the attachment API. Rejected-publication tests cover invalid and
duplicate inputs, capacity and source-lifetime rules; they do not prove newly
injected allocation-exception paths.

`MapEcsBoundary.py` now scans production and C++/`.inc` test code for retired native
types/includes and attachment APIs. There is no benchmark exception. It also
rejects the old implementation files, lease header and build entries returning.

## Validation status

Artifact directory: `E:/AurigaBuilds/map-adapter-retirement-20261202`.

| Check | Observed result at this checkpoint | Evidence |
| --- | --- | --- |
| Map core Release library | Passed; affected map translation units compiled and linked | `core-build.log` |
| Selected integration regressions | 8/8 CTests passed: quest, spatial, terrain sharing, membership, terrain, dense map, visibility load and entity network dispatch | `integration-tests.log` |
| Full affected GameServer/regression build | Passed with MSVC/Ninja Release | `build2.log` |
| Complete selected native suite | 47/47 CTests passed in 9.43 s, including 300/400-PC visibility-load correctness | `tests.log` |
| AddressSanitizer lifetime checks | Bootstrap 963 checks and private maps 149 checks passed; both exit 0 without sanitizer diagnostics | `asan-results.json`, `asan-bootstrap/asan.log`, `asan-private/asan.log` |
| Pinned Unity Editor reopen | Exit 0; no C# error markers; both assemblies exist | `unity-compile.json`, `unity-compile.log` |
| Active Unity/snapshot code and packages | 2078 production code files and 25 pinned package versions match | `unity-compile.json` |
| Fresh live Unity network/private-map flow | 56 checks passed: two TLS sessions, 8 movement broadcasts, 4 cross-core warps, one private-map creation and 2 private-map warps | `normal/unity-proof/result.json` |
| Fresh ECS bootstrap and shutdown | All 3 game worlds proved ECS-only; instance 410000 entry/return proved in fresh logs; 5 child processes stopped without forced termination; owned SQL exited 0 | `normal/unity-proof/stack.json`, `normal/live-owner.json` |

The Unity check uses pinned Editor `6000.3.27f1` and reuses the existing Library;
it is not a clean compilation. No client source, codecs or packets change in this
checkpoint. The source-only snapshot omits rendering assets, so rendered gameplay
and graphics validators are not claimed as passed.

The first broad build exposed one remaining SpatialHelperTests publication fixture
using the removed API; it was migrated and the complete affected build then passed.
The focused integration build also exposed two transitive query includes; both
fixtures now include their query dependency explicitly. Initial failure logs are
preserved alongside the successful rebuilds.

This checkpoint does not rerun 300/400-client TLS combat or VPS tests. The native
dense visibility checks validate correctness, not live socket capacity. Existing
crowd results are documented in the previous TLS crowd report. Normal local server
installations and the primary server worktree were preserved; only the owned test
package received the new executable.

## Remaining work and scope

The inherited tick scheduler and adaptive worker implementation are unchanged.
This is a removal of obsolete map boundaries; no performance gain is asserted.
Packet layouts/codecs, SQL, file formats and LZO decoding remain unchanged.

Map-adjacent legacy work remains: pointer-linked `REGEN` spawn/respawn records and
events, integer quest/timer/content routing values, `CMapLocation`/`map_allow`
host routing and its fixed 64-map registration protocol. CH process consolidation,
dynamic zones, split/merge, ownership transfer and parallel world mutation remain
future architecture checkpoints.

The primary server workspace and normal local deployment are outside this source
removal. Validation uses the task worktree and an owned isolated package/database;
no deployment to the ordinary local services is claimed here.
