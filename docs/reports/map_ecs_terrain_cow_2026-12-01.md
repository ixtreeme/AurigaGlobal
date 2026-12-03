# Terrain COW regression follow-up – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `04f4696dca880c4d49dd7871059bf31abb4e6175`.
Status: coarse-copy regression addressed in the measured workloads; not deployed.
Dense-write, read and metadata tradeoffs remain explicit below.

## Finding and change

The old first edit of a shared dword page copied its entire 64 KiB vector. The
previous standalone regression was therefore extended to the actual published
private-map path. A first change across all 16 sectors reproduced substantial
Windows page faults during the write phase, not only in the staging fixture.

A page now owns eight shared blocks of 2,048 cells. An edit copies a descriptor
and one affected block: **2/4/8 KiB** for byte/word/dword storage. Unchanged blocks
stay shared; later private-block edits run in place. No-op edits do not detach.
Uniform pages keep a fast scalar header and no block payload until expansion.
Width promotion constructs every replacement block before changing the encoding;
conversion dispatches once per block rather than once per cell. Row export copies
from one encoded block per row. All terrain flags and coordinate units are retained.

The logical payload sizes remain 4 bytes, 16 KiB, 32 KiB and 64 KiB. Measured MSVC
`sizeof(TerrainPage)` grew **32 → 144 bytes**, while `SectorTerrain` stayed **32
bytes** and shared_ptr stayed 16 bytes. Nonuniform binding now allocates eight
blocks instead of a flat vector; shared control blocks/allocator metadata are
additional to these payload figures. For a one-cell dword edit, **56 KiB of the
original payload remains shared**. No custom allocator, cache/pool or OS-specific
runtime allocation path was added. C++20 smart-pointer allocation is used.

Owner-only mutation and read-scope guards remain. Exclusive checks include acquire
ordering after a worker releases its last immutable view. A unique descriptor may
still share blocks with another page; it detaches those blocks before writing.
Tests cover copied worker descriptors after their original snapshot is released.
The map bootstrap, registry ownership, terrain snapshot lifetime and existing tick,
transport, deadline and adaptive worker policy are retained. Fifteen inherited
production files match the parent unchanged. No wire, SQL or compression changes.

## Verification actually run

- Full MSVC Release GameServer build and affected test executables passed.
- **33/33 CTest suites passed:** previous 32 plus `published_terrain_native`.
- **316,096 terrain AddressSanitizer checks** passed. Includes all prior encoding,
  promotion, bound, generation, read-scope and worker guards, plus source/sibling
  isolation at block boundaries, no-op behavior, exact shared-payload checks,
  concurrent snapshot reads, copied/released worker views and map retirement.
  The full sanitizer objects were built first; final terrain/test edits were
  recompiled and linked with the unchanged sanitized runtime objects, then rerun.
- Published spatial suite passed **58,545 checks**. Native map checks retained
  **131 clone/destroy cycles**, actual LZO page loading, high-bit/snapshot checks,
  and **8 bootstrap/failure/passive-shutdown cycles**.
- New native published-terrain CTest covers all six write patterns and validates
  complete source/clone cell contents and cleanup through production APIs.
- Full paired published, standalone terrain and map lifecycle workloads matched
  **30/30**, **30/30** and **10/10** operation/checksum blocks, respectively.
- Existing AI acquisition/deadline matrix matched **120/120** checksums, calls,
  visits, hits/fallbacks and actual worker counts.
- Unity **6000.3.27f1**, active `AurigaUnity-20261103` workspace: atlas controls
  passed; initial streaming passed **19 checks / 25 areas**; native encoder output
  passed **11 production Unity codec/state checks**. Import/compilation-error guard
  completed. Relevant client sources and runtime/Editor assemblies stayed identical.
  Assemblies were **reused, not freshly compiled**. No Unity source/check-in changes.

## Published private-map write measurement

Intel Core i7-10700K, Windows 11, Release builds. Before runtime changes, the parent
was rebuilt with only the new common opt-in harness/call and Windows process-counter
link instrumentation; binaries/DLLs and the instrumentation patch were preserved.
The common include is byte-identical in both builds: SHA-256 `7aa66bd0a8f1a2711475b50f03c97a65320174e2fe34915b91b69e0dc2b73e08`.

A 16-sector source map is cloned, edited, checked and retired. Six patterns each
have a warmup and five samples of **128 clone/edit/retire operations**. Every source
and clone cell is checked outside the write timer. The write phase records elapsed
time and Windows process page faults; these counts do not distinguish hard/soft
faults. The total timer includes verification and is **not** a server-latency metric.
`work_ms` sums clone/write/retire windows, excluding the full cell scan/counter calls.
There are no actors, sockets, SQL or full ticks in the workload. Runs were sequential
after builds/sanitizers; three unchanged local servers remained running.

| Write pattern | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|
| One cell, shared dword page | 0.4797 [0.4094–0.5149] | 0.1387 [0.1276–0.1730] | -71.09% |
| One cell in all 16 sectors | 40.5650 [29.2666–42.7758] | 1.7831 [1.3320–1.9714] | -95.60% |
| First change in uniform page | 1.0338 [1.0076–1.0484] | 0.1355 [0.1273–0.2159] | -86.89% |
| Word to dword promotion | 2.1425 [2.0661–2.2253] | 0.5619 [0.4808–0.6343] | -73.77% |
| Eight spaced cells in one page | 0.4659 [0.4201–0.5702] | 0.5336 [0.5152–0.6320] | +14.53% |
| Every cell in one page | 10.9890 [10.8257–11.1518] | 13.5488 [13.0650–13.7943] | +23.29% |

The targeted first-write cases improved: one shared dword page **71%**, map-wide
first changes **96%**, uniform expansion **87%**, and word-to-dword promotion **74%**
less write time. The map-wide write median was **40.5650 → 1.7831 ms** per 128 maps;
its write-phase page-fault median was **30,477 → 0**. Clone/write/retire window sums
were **65.5472 → 12.5422 ms**, about **81% less time** in that specific pattern.
This supports removing the coarse-copy allocation bottleneck in these Windows
workloads; it is not a full-server or Unity latency gain.

Two costs remain: touching all eight blocks **+14.53%** in the write window, and
writing every cell **+23.29%**. The all-block ranges overlapped; the all-cell ranges
did not. A full rewrite pays the extra block/reference work without saving copied
payload. The all-cell window increased by about **20 microseconds per map**.
These are reported tradeoffs, not hidden improvements. Dense bulk-edit batching
is a potential future optimization; it was not mixed into this change.

An earlier working version had all-cell writes +50.73% and promotion +23.15%.
Inlining the private-cell store and dispatching width conversion per block reduced
those costs. `before-private-write-inline-*` retains that intermediate comparison.
Final raw samples, executable hashes and all window/counter statistics are retained.

## Standalone terrain control

The unchanged prior harness is also byte-identical: SHA-256 `33da38a63f31d0ffe0957adbe41a1f46c5092c67b54e4c0261ce1d64e850e18f`.
Five samples perform 1,000,000 reads or set/remove/read iterations, or 256 standalone
clone/first-write/read iterations. Results compare against this checkpoint's parent,
not the older CAttribute implementation.

| Workload | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|
| clone_detach | 6.5247 [2.5770–6.6710] | 0.1547 [0.1543–0.1557] | -97.63% |
| read_byte | 11.1601 [11.1251–11.2881] | 11.3702 [11.2648–11.6458] | +1.88% |
| read_dword | 11.4658 [11.4574–11.9162] | 11.7457 [11.6771–12.5622] | +2.44% |
| read_uniform | 5.3706 [5.3285–5.4397] | 5.3756 [5.3269–5.4225] | +0.09% |
| read_word | 11.0237 [10.9343–11.0750] | 11.7212 [11.6550–11.9766] | +6.33% |
| write_local | 23.2825 [22.9412–23.3964] | 26.7337 [26.3093–28.6485] | +14.82% |

The old unstable standalone detach case is now **6.5247 → 0.1547 ms** for 256
iterations (about **98% less time**) in the final run. Earlier paired runs in this
same session also improved, with an earlier parent median of 0.3882 ms; it is important
not to present the largest percentage as a universal guarantee. All retained runs
and their ranges are available. The final candidate range was 0.1543–0.1557 ms.

Uniform reads stayed effectively level. Encoded reads cost **about 2–6% more** in
the final run and local edit iterations **about 15% more**. The word-read and
local-edit ranges did not overlap; byte/dword read ranges overlapped. These costs follow the changed access/write
path but are not individually attributed to one instruction or allocation. The
larger descriptor and extra reference checks are part of the tradeoff. An earlier
control run had more read-time variance; `control-run1-*` preserves it.

## Map lifecycle and AI controls

| Source size | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|
| 16_sectors | 6.5467 [6.4837–6.6627] | 7.0176 [6.9499–7.4741] | +7.19% |
| 256_sectors | 104.1680 [99.2031–105.8090] | 105.1410 [99.9011–106.2650] | +0.93% |

Small-map clone/retire time increased **7.19%** in this run with disjoint ranges;
256-sector results overlapped and stayed close. The source pages' metadata/allocation
shape changed; this control does not isolate its exact contribution to the delta.
No claim is made that every lifecycle workload improved.

Baseline instrumented GameServer SHA-256: `d775136aa077b6208656611a62393ce805486cafe1a5c09547a368636cc26f4a`.
Final GameServer SHA-256: `640b3f38eb3c9067056b142e05e87ded9f9eb68624cdd58f0d175cffbeea55ae`.
Default AI queue/pool path, configured workers 2:

| Workload | Before median ms | After median ms | Change |
|---|---:|---:|---:|
| sleeping | 0.0013 | 0.0013 | +0.00% |
| mixed_sparse | 149.4570 | 150.6360 | +0.79% |
| mixed_dense | 151.6700 | 152.1180 | +0.30% |
| burst_dense | 15.3321 | 15.5564 | +1.46% |

All default AI ranges overlapped. Mixed dense retained serial selection; burst used
two workers. No AI algorithm, deadline, threshold, tick or transport change was made.

## Delivery boundary and evidence

No running local server was replaced/restarted. Fresh Unity compilation, live
candidate login/movement/warp/dungeon flow, nonempty file-regen startup, raw raid
terrain loading, dense-page boot-time profiling, VPS allocator behavior and full
server profiling remain untested. This is a measured internal optimization, not a
completed playable release or a claim that parallel world mutation is enabled.
The deferred zone ownership/CH direction is unchanged.

Evidence root: `E:/AurigaBuilds/terrain-cow-20261201`: baseline binaries and patch,
build logs, `tests.log`, `ctest-details.log`, `asan-terrain.log`, `asan-delivery.log`,
size probes, `published-benchmark.json` and raw logs, `terrain-benchmark.json`,
`lifecycle-benchmark.json`, intermediate/control logs, `benchmark.json`, unchanged
inherited-code checks, Unity proofs/fingerprints, `wire-fixtures/` and exact build,
verification, sanitizer and benchmark scripts. `delivery.json` records final local
commit and source/binary fingerprints.

See [the migration ADR](../adr/map_system_ecs_migration.md).
