# Standalone timer scheduler experiment

Run from the repository root on the Windows development host:

```powershell
py -3 tests/server/RunTimerSchedulerBenchmark.py --output E:/AurigaBuilds/timer-benchmark-fresh --with-service-wheel --repetitions 7 --core 14
```

Choose a fresh output directory and an available logical processor. The runner
rejects an existing output path; it does not delete or overwrite a previous run.
Run measurements while other CPU-heavy work is idle. No server, SQL service or
network connection is started, and no CMake target is required.

The repository root is inferred from the runner's location. It reads the five
retired baseline files with `git show` from `--baseline-ref d92bbd6c`, recording
the resolved commit and SHA256 hashes under `baseline/`. It does not check out
files or depend on retired headers still being present in the working tree.
These are exact Git blob bytes; line-ending normalization can make their hashes
differ from an earlier CRLF working-tree archive without changing the C++ code.

The defaults are:

- `--setup D:/AurigaGlobal/LiveWork/AurigaMergeBuild/msvc/setup_x64.bat`.
- `--dependency-include C:/vcpkg/installed/x64-windows/include` (EnTT and Boost).
- Seven retained repetitions and one excluded warmup per engine/workload.

Both paths can be overridden. `--build-only` builds the timing and allocation
instrumentation binaries and runs differential validation without measuring.
The default family is the four continuous 3000-player profiles below. Select
`--family exploratory` for the older static cases, or `--family all` for both.
Repeat `--case` or `--engine` to restrict the experiment. `--help` lists choices.

The generated leaf shims provide only the heartbeat, logging/fatal dependencies,
and the baseline adapter. The actual archived legacy engine, current
`MapActivityRuntime.cpp`, and current `TimerService.cpp` are compiled unchanged.
The current service's broad `stdafx.h` dependency is replaced by the heartbeat
leaf in this isolated executable. Live spatial read scopes are absent; all ECS
candidates retain owner checks and invoke the same no-op mutation-scope guard.

The four base engines and optional same-wrapper candidate are:

| Engine | Scope |
| --- | --- |
| `legacy_sorted_vector` | Actual archived intrusive-owner event engine and stable sorted-vector queue. |
| `ecs_heap` | Actual ECS activity kernel, including payloads, handlers, validation and generation/order guards. |
| `ecs_wheel` | Test-only ECS prototype with eight radix-256 bucket levels, occupancy bitmaps and stable due/order dispatch; no hidden heap. |
| `service` | Actual public replacement API, including unique payload ownership, shared callback leases, handles and serial validation. |
| `service_wheel` | The same current public service body with only its backend type and isolated include paths substituted in a generated E: copy. |

The wheel is a topology experiment, not a production replacement. Comparing its
bare runtime against the public service would omit the service's extra work.
`--with-service-wheel` builds separate timing/memory binaries for the fair public
wrapper comparison. `shim/service_wheel_mapping.json` records the original and
generated hashes and every text substitution; production files are untouched.

An independent ordered-map oracle verifies callback count, order, dispatch pulse
and checksum. Validation also exercises late repeats, cascade boundaries through
`INT64_MAX`, cancellation/reset, callback reentry/successors, exceptions and task
generation wrap. Each retained timing trial starts a fresh process, and engine
order rotates. The separate memory binary keeps allocation instrumentation out
of performance timings. Input source hashes must remain unchanged during a run.

The pulse frequency is simulated at 25 Hz; the experiment does not sleep. Each
3000-player profile runs1500 updates over60 simulated seconds, with every player
active throughout. This is a conservative queue workload model, not an observed
3000-client server measurement.

| Profile | Pets | Poison and fire, each | Personal quest timers/player | New delayed timer reservations/player/s | Persistent timers | Recycled skill-ID capacity |
| --- | --- | --- | --- | --- | --- | --- |
| Typical |50% |30% |2 |2 |21300 |12000 |
| Active combat |75% |60% |3 |3 |26850 |12000 |
| Heavy |100% |100% |4 |4 |33000 |12000 |
| Heavy synchronized | Same as heavy, with deliberately aligned recurring phases. | | | |33000 |12000 |

The12000 recycled IDs are capacity, not12000 simultaneously live timers. Every
published payload captures its ID generation; a stale recycled callback fails
validation. Measured peak live timers and callback/API operation rates are emitted.
Two to four new delayed reservations/s/player represent a deliberately busy mix
of delayed skill hits and repeated commands, not the normal melee attack rate.
Immediate melee attacks often need no timer. Delays span1–12 pulses; one quarter
of reservations repeat once after two pulses, and10% are interrupted before their
first deadline. Each player also resets one quest timer per ten seconds. Quest
periods are modeled at30–90 seconds; these counts and rates are assumptions.

Source-based cadences retained by the model are:

- Active-affect processing every second (`AffectSystem.cpp:1780`). It can stop
  when the affect list is empty and stamina is full; keeping it on for every PC
  is conservative.
- Ordinary PC recovery every three seconds, including full HP. The preserved
  poisoned-PC branch instead returns **three pulses**,120ms at25Hz
  (`MovementSystem.cpp:1849`). Poisoned fractions above use that faster cadence.
- Save120s and ping60s defaults (`config.cpp:50–51`); configuration can override them.
- Pet timer callbacks every six pulses (`PetSystem.cpp:146,168`), with a separate
  default400ms business gate (`pet_mount_components.hpp:48`). Regular dispatch
  commonly performs pet business every480ms; this experiment counts callbacks.
- Poison/fire repeats every three seconds (`AffectSystem.cpp:139,195`). Their
  actual first callback is after one pulse and duration is bounded; the model
  assumes continuous affected fractions/reapplication in steady state.

The first three profiles seed ordinary timer phases independently, so some save
and ping work is observed inside the60s window. The synchronized profile aligns
periodic phases deliberately; a120s save need not expire during that window.
The real recovery CTS queue is separate. Combining these timer families in one
queue is an explicit conservative comparison assumption. Mob AI, visibility,
networking, SQL, combat calculations and quest-script CPU are absent.

The older exploratory family retains these horizons:

| Workload | Horizon and behavior |
| --- | --- |
| Dense / synchronized | 250 updates, 10 simulated seconds; synchronized timers all expire at pulse 75. |
| Sparse | 15000 updates, 600 simulated seconds. |
| Churn | 750 updates, 30 simulated seconds; two seeded cancel/reset actions per initial timer and bounded repeats. |
| Long jump | Eight updates at 1, 25, 250, 65535, 65536, 1000000, 1000000000, 1000000025. |

Exploratory timer counts are16,1200,4000,20000 and100000. Counts around1200–4000 are workload
sizes, not a verified 400-player gameplay benchmark. There are no combat/network
callbacks here.

Primary outputs are `benchmark/environment.json`, `raw.jsonl`, `summary.json`
and `summary.csv`. JSON uses locale-independent numbers. Construction, mutation,
dispatch and total times are steady-clock elapsed milliseconds for the whole
simulated trace, including actual callback/validation work and OS scheduling.
`teardown_and_loop_ms` is the residual, including loop/clock-sampling overhead.

`*_ms_median` and `*_ms_p95` summarize independent trial metrics. With seven
samples, nearest-rank p95 equals the largest sample. In particular,
`maximum_tick_ms_p95` is p95 of each trial's maximum Update duration. New runs
also retain genuine within-trial `update_p50_ms`, `update_p95_ms` and
`update_p99_ms`, aggregated across trials with the usual `_median`/`_p95` suffixes.
`pulse_work_*` includes schedule/cancel/reset work and Update for each pulse;
its p95 and maximum shares of the40ms budget are emitted separately. Sample
buffers are allocated outside timing/allocation accounting and appended after
the measured interval. The archived original exploratory dataset did not retain
individual-update percentiles. Check burst maxima as well as total time.

`peak_requested_bytes` counts peak live requested C++ heap allocation bytes in
one separate instrumentation trial. `inline_storage_bytes` adds scheduler/owner
inline storage, and `peak_requested_plus_inline_bytes` combines these. They are
not RSS and exclude allocator metadata and unrelated process allocations.
`allocated_bytes` and `allocation_count` describe allocation churn. The service's
`peak_pending` counts live tasks; other engines expose queued records including
lazy canceled entries. These counts are not interchangeable performance metrics.
