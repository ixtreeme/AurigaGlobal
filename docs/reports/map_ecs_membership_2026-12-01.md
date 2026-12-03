# ECS sector membership checkpoint – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `b1345c72526ce82834feef3d8c8355c39d44f7e4`.
Status: membership/activation migration validated; not deployed. Terrain and native
facade/bootstrap ownership still remain, followed by the deferred CH/zone work.

## Behavior moved

`ecs/map/SectorMembership` owns insertion, cross-sector transfer, removal, direct
placement-destruction handling, activation counters and member draining. It uses
runtime/actor registries and generation-scoped handles. Gameplay hooks retain the
existing owner-thread AI wake/stop, visibility and descriptor/character disposal.
The manager owns the service and its scoped placement connection. Native placement
observers, the old relocation guard and IncreasePC/DecreasePC implementations are
gone. The remaining sector insertion/removal/destruction methods are delegates.

Preparation observers can destroy an actor, retire the target or replace a map.
The service revalidates the captured generation after preparation and removes its
new unowned placement on failure. Spatial insertion and movement capture destination
generations before callbacks, avoiding a later call through a retired destination
facade. Removal from movement/runtime enters the published ECS service directly.

Membership and placement commit before callbacks. Neighbor counter writes complete
before wake/stop emission, keeping reentrant player removal from leaving later
neighbors half-activated. Pending member lists are captured before emission so a
callback-spawned NPC wakes once through its own insertion. Each effect revalidates
actor/sector lifetime and current activation state. A draining map detaches an actor
even while its insertion is emitting activation effects. Normal same-actor recursive
mutation remains blocked.

Bootstrap records the historical pointer-hash activation order as neighbor indices;
gameplay uses handles/indices. The native CLI compares the stored order with the old
rule. The counted-PC flag remains the insertion-time membership flag, preserving the
existing AI fixture's post-insertion type-tag semantics.

## Measured overhead and optimization

The initial implementation was functionally correct but slower in the new mutation
benchmark: NPC transfer +58.92%, active NPC transfer +37.04%, detach/reinsert +42.53%,
PC boundary +8.77%, overlapping PC transfer +23.11%. This result was not accepted as
a performance improvement and is retained in `before-pool-cache-membership-benchmark.json`
and the initial candidate log.

The runtime now caches registry-owned storage objects for the six sector component
pools, extending its existing directory/facade-pool approach. Complete world/entity
generations are still validated; publication/retirement remain private and callback-free,
so a visible member row denotes a complete published sector. Component values are
owned by ECS, not copied into a second store. The prepared-actor path skips redundant
construction checks when all required components already exist. Callback-bearing
preparation still performs complete revalidation. Effect iteration caches activation
rows only until the next spatial/lifetime epoch change. Redundant native wake checks
were removed after the domain service had already validated their preconditions.

Fifteen transport/scheduler/worker/configuration production files match the parent
unchanged. This does not add world-writer threads or alter heartbeat, deadlines,
gameplay waits, adaptive worker thresholds or movement-before-AI ordering.

## Verification actually run

- Full MSVC Release GameServer build and affected native test executables.
- **28/28 CTest suites passed:** the previous 26 suites plus `sector_membership`
  and `sector_membership_native`. Includes map/AI, published spatial lifecycle,
  visibility, movement, network dispatch, combat, quests, dungeon, wedding/marriage,
  building, scheduler, configuration and transport regressions.
- **950 membership and 67,069 runtime AddressSanitizer checks** passed. Membership
  tests cover callback order, overlaps, direct registry destruction, preparation-time
  actor destruction, recursive entry, stale destination generations, read-only/worker
  rejection, idempotent drain, callback-spawned NPCs, and 128 activation-time map
  retire/recreate cycles with an in-flight counted-player insertion.
- Published spatial lifecycle suite passed **58,545 checks** through the ECS service.
- Native map CLI passed **131 clone/destroy cycles**, the earlier reentrant/generation,
  activation and terrain-COW checks, historical activation-order verification, and a
  target-map deletion from a real spatial-preparation observer. Failed insertion
  leaves no phantom placement/spatial/view state.
- A fast native mutation-workload verification runs as its own CTest. The full paired
  mutation benchmark matched **25/25 blocks** in operation count, final actor/sector
  state checksum and awake-NPC count.
- Unity **6000.3.27f1**, active `/main` workspace (changeset 252): atlas-controls
  validation passed, initial streaming passed **19 checks** over 25 areas, native
  atlas encoder fixtures passed **11 checks** through the production Unity codec/state
  validator. The Editor import/compilation-error guard completed. No client source
  changed; the runtime/Editor assemblies were reused unchanged, not freshly compiled.
  Source and assembly fingerprints match before/after.

Initial benchmark/test compile diagnostics (the Windows `far` macro and a missing
validator component include) were corrected. The final regression selection passed;
earlier logs and intermediate measurements remain available.

## Paired mutation measurement

Intel Core i7-10700K, Windows 11, Release builds. A detached parent checkout at
`E:/AurigaBuilds/sector-membership-20261201/baseline-source` was built independently.
Only the common benchmark include and CLI switch were added to its test fixture;
its production sources remain at the parent commit. The benchmark include is byte
identical in both revisions, SHA-256 `b09e778e5ff36fb853e565c38596a8894f9a3989020b5a68a63a4f89fe5392d5`.

The workload calls production native membership APIs, backed by the parent native
implementation or the new ECS implementation. AI/visibility leaves are recording
doubles. It covers 128 NPCs on eight published sectors, a warmup and five samples
of **12,000 operations per scenario/sample**. There is no network, SQL or full tick
in this measurement. Runs were sequential, after compilation, with local services
still running. Both test executables and their hashes are recorded in the JSON.

| Workload | Before median ms [min–max] | After median ms [min–max] | Change |
|---|---:|---:|---:|
| NPC transfer, no nearby PC | 7.5774 [7.5120–7.6393] | 5.0893 [5.0248–5.1827] | -32.84% |
| NPC transfer, active neighborhood | 8.0775 [7.9959–8.4347] | 5.4476 [5.4349–5.5668] | -32.56% |
| NPC detach/reinsert | 10.4807 [10.4268–10.5215] | 11.0020 [10.9424–11.1231] | +4.97% |
| PC transfer across disjoint neighborhoods | 241.8700 [239.1700–243.3530] | 248.5660 [246.7130–249.0390] | +2.77% |
| PC transfer across overlapping neighborhoods | 73.4790 [72.7738–73.9949] | 71.4979 [70.5384–72.2741] | -2.70% |

NPC transfers use about **33% less time**; overlapping PC transfer improved 2.70%.
Two costs remain visible in this run: detach/reinsert **+4.97%**, and disjoint PC
neighborhood transfer **+2.77%**. Their ranges did not overlap. The added median
cost is approximately **0.043 microseconds per detach/reinsert** and **0.558 microseconds
per disjoint PC transfer**, respectively. These are costs to track, not hidden gains.
They accompany the safer callback/counter commit model; this benchmark does not
isolate each implementation cost or establish full-server throughput changes.

## AI regression measurement

Preserved GameServer baseline SHA-256: `b487a893b2187968f76d35527a96b556ffa083781b670e6331d0b2660903b658`.
Final GameServer SHA-256: `697232a287001df4b36533ca1811e5ad6f0c7aabd33421c3f34b102c7340af5b`.

Existing `--benchmark-ai-runtime`: 4 scenarios × 6 execution modes × 5 timed samples,
with warmup and a serial reference. In **120/120 paired blocks**, target/deadline
checksums, calls, visits, hits/fallbacks and actual worker counts matched. These are
AI acquisition/deadline-phase times. Default scheduler/batching enabled, worker setting 2:

| Workload | Before median ms | After median ms | Change |
|---|---:|---:|---:|
| sleeping | 0.0013 | 0.0013 | +0.00% |
| mixed_sparse | 154.5630 | 149.1270 | -3.52% |
| mixed_dense | 153.5810 | 152.4920 | -0.71% |
| burst_dense | 15.3619 | 15.2400 | -0.79% |

All default-path ranges overlapped; the table is a regression guard, not a demonstrated
whole-server speedup. Mixed dense selection remained below the parallel threshold;
the burst actually used two workers. All control modes and raw samples are retained.

## Integration limits and evidence

No running local server was replaced or restarted. Live Unity login, movement, warp
and dungeon flow against this candidate, VPS load tests and full-server profiling
have **not** run. The native published-world and offline Unity checks are not a
live-flow substitute. This is a migration checkpoint, not a completed playable
release. No packet layout or database schema changed.

Evidence: `E:/AurigaBuilds/sector-membership-20261201`: `baseline.json`, `baseline-bin/`,
`baseline-source/`, `baseline-source.patch`, `baseline-build/`, `build-baseline.log`,
`build-hook-checks.log`, `tests.log`, `ctest-details.log`, `asan-membership-delivery.log`,
`asan-runtime.log`, `membership-benchmark.json`, `membership-baseline.log`,
`membership-candidate.log`, `benchmark.json`, `benchmark-baseline.log`,
`benchmark-map_ecs.log`, `inherited-code-check.json`, Unity proofs/fingerprints,
`wire-fixtures/` and exact local build/verification/sanitizer/benchmark scripts.

See [the migration ADR](../adr/map_system_ecs_migration.md) for the architecture
boundary and remaining work.
