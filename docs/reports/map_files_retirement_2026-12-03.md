# Map file API retirement - 2026-12-03

Branch: `map-system-to-ecs`. Parent: `a7a4d7a9`.

## Runtime change

MapWorld's six file methods are removed: `LoadSettingFile`, `LoadMapRegion`,
`Build`, `LoadAttribute`, `LoadDungeon` and `SaveAttributeToImage`. Startup,
the GM `/saveati` command, benchmarks and native integration callers use
`ecs::map_files`. MapWorld retains ECS composition, lifetime hooks and direct
ECS accessors; its implementation no longer contains file parsing or image I/O.

The new stateless services receive the actual ECS Runtime, Membership and full
map handles. Metadata parsing, terrain import and image export are separate
translation units. The world-loading coordinator receives hosting/spawn hooks;
the small production binding supplies the existing world, map_allow_find and
regen_load policies. No second map registry, terrain store or metadata cache is
introduced. The existing tick scheduler and adaptive worker pool are retained.

Valid JSON settings, town/empire spawns and named areas keep their formats and
coordinate rules. Numeric fields reject narrowing, type errors and int32
overflow. Area bounds use checked int64 arithmetic; a malformed later row does
not publish an earlier part of that area's batch. Lexical iteration and the
first duplicate area's precedence remain. Optional missing/invalid dungeon
areas still do not abort world startup. Paths retain their old base/name/leaf
meaning without the former fixed 256-character buffer truncation.

Terrain still uses the real LZOManager decoder and ECS terrain pages. The
signed little-endian page header, page order, base-divide-before-offset rule
and successful empty import for a zero axis remain. Negative dimensions,
truncation, invalid compressed sizes and incorrect decoded page sizes fail.
Map 430 retains its fixed 2048x2560 AER1 raw import and boolean ATTR_BLOCK
mapping. LZO has not been replaced by LZ4 or JSON.

World startup loads definitions for remote maps too and publishes hosted maps
through the existing Bootstrap service. A terrain failure drains and retires
only the just-created full map generation; the successfully loaded prefix
remains. Spawn callbacks keep their existing order and boss flag. Generation
checks around callbacks prevent subsequent work from touching a same-index
replacement. Individual terrain imports can bind earlier pages before a later
failure; rollback belongs to the world-loading coordinator, not the decoder.

TGA export retains the old scale, attribute color priority and 32-bit top-origin
header. Zero dimensions, header overflow and unsafe pixel-count multiplication
are rejected before allocation. Missing/unbound pages retain transparent pixels
at their actual raster position. The old advancing pointer could shift later
page data into those holes; the image buffer was already zero-initialized.

## Verification

Artifacts: `E:/AurigaBuilds/map-files-retirement-20261203`.

The focused native suite passes **228 checks** using the real JSON parser,
LZO encoder/decoder, AER1 reader, TGA exporter, runtime, membership and startup
coordinator. It covers valid/default/malformed metadata, checked coordinates,
batch publication, empty/truncated/multi-page LZO, the complete 320-sector AER1
fixture, image colors/order/holes/bounds, stale/cross-world handles, hosted and
remote startup, prefix rollback, callback retirement/reuse and owner/read guards.

The final Release build and all **124 selected native regressions pass**
(29.86 seconds). These include real GameServer bootstrap/binding, map lifecycle,
spatial/visibility, AI, combat, party, warrior, timer, private-map and routing
coverage. The source boundary rejects the retired file APIs and file/codec
dependencies in MapWorld. Independent review confirmed the format/hosting/spawn
policies, rollback scope, callback identities and image indexing.

Two AddressSanitizer executables pass without sanitizer reports: file services
228 and Spatial 58642, **58870 checks total**. They instrument 19 and 23
translation units respectively, including the ECS map runtime, with 29 watched
headers/included files each. Source and runner hashes remain immutable and
match the delivered tree. Shared supporting libraries remain Release builds;
this is not a fully instrumented GameServer or a thread-sanitizer run.

Pinned Unity `6000.3.27f1` compilation and calendar validation pass. All 2078
current code/assembly-definition hashes match the owned test snapshot, with 25
package versions preserved. The editor validator's portable patch is
`docs/patches/unity_map_files_2026-12-03.patch`, apply-checked against this
checkpoint's captured baseline. No runtime packet or codec change is required.

## Owned Unity probe

The editor validator adds an opt-in `/saveati` check using the owned localhost
stack and dedicated two-account fixture. It waits for the authoritative state
barrier, issues the command for map 41 and requires the actual `Save done.`
response. The harness requires a fresh, uniquely named output in exactly one
owned GameServer working directory. After stopping that child, it archives the
file exclusively, records its SHA-256, verifies its 18-byte TGA header and exact
payload size, and removes only that generated source file.

The final `live1` run passes **106 Unity TLS checks**. Export is **2560x2560,
26214418 bytes**, with the expected type-2, 32-bit top-origin header. The
archived file hash is
`fa02e658ef45981791b042e2358c2e15c2ec4f8cb955f9eebeb97e3123489408`.
The archive lives under `live1/unity-proof`; stack.json and final-verification.json
record the child, filename, header, size, hash and post-stop source cleanup.

The same flow verifies both login sessions, missing private index 410777 falling
back to map 41 with unchanged X/Y, main/peer heights 77/-120, character recovery,
damage/death/delete and 30-second general-affect stun natural expiry. Eight
movement broadcasts, four core/map warps, one private-map creation and two
private-map warps pass. Export runs before movement/warps and after the timer
probes, so it does not change their sequencing.

All five owned stack children stop without forced termination (expected exit
codes 0/1); the owned SQL clone exits 0. Original map_index/X/Y/Z/HP values and
three content files are restored. Final verification ties current source/runner
hashes, binaries, native/ASAN counts, export bytes, SQL restoration, preserved
Unity/primary workspace changes and stopped endpoints together.

## Remaining boundaries

File I/O, LZO/AER1/TGA formats, numeric content/save/warp identities and CH/peer
policy remain required operations or later architecture work. They no longer
depend on the retired MapWorld file facade. Dynamic zones, CH consolidation and
parallel world mutation remain deferred until broader acceptance.

The Unity run uses real sessions/codecs in Editor batch mode; no rendered scene,
FPS or 3000-client crowd was measured. The full AER1 fixture and malformed-file
edges are native coverage, not a played raid flow. Broader content/multiplayer
acceptance, VPS capacity and allocation/disk-full fault injection remain untested
here. This checkpoint makes no new throughput claim and is not a normal-server
or VPS deployment.
