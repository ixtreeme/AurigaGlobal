"""Build/run isolated timer experiments without adding a production target.

The legacy source archive is read from Git into a fresh, explicit E: output
directory. It is never copied back into this repository. Timing trials run in
fresh processes; an extra binary instruments allocations. No server is started.
"""
from __future__ import annotations
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import statistics
import subprocess
import time

ENGINES = ("legacy_sorted_vector", "ecs_heap", "ecs_wheel", "service")
ALL_ENGINES = ENGINES + ("service_wheel",)
BASELINE_FILES = (
    "SRC/Server/GameServer/world/event.h",
    "SRC/Server/GameServer/world/event.cpp",
    "SRC/Server/GameServer/world/event_queue.h",
    "SRC/Server/GameServer/world/event_queue.cpp",
    "SRC/Server/GameServer/core/stable_priority_queue.h",
)
API = r'''#pragma once
#include <cstddef>
#include <cstdint>
namespace timer_benchmark_legacy {
using Callback = int64_t (*)(uint32_t, uint32_t, void*);
void Init(size_t count);
void Schedule(uint32_t id, uint32_t generation, int32_t delay, Callback callback, void* context);
void Cancel(uint32_t id);
void Reset(uint32_t id, int32_t delay, int32_t pulse);
void Update(int32_t pulse);
void SetPulse(int32_t pulse);
void Clear();
size_t Pending();
size_t InlineBytes();
}
'''
HEART = r'''#pragma once
#include <cstdint>
struct TimerBenchmarkHeart { int pulse{}; };
extern TimerBenchmarkHeart* thecore_heart;
'''
STDAFX = r'''#pragma once
#include "TimerBenchmarkHeart.hpp"
#include <algorithm>
#include <cassert>
#include <climits>
#include <cstdint>
#include <list>
#include <vector>
#include "event.h"
'''
BRIDGE = r'''#include "stdafx.h"
#include "TimerBenchmarkLegacyApi.hpp"
#include "event_queue.h"
#include <stdexcept>
TimerBenchmarkHeart timerBenchmarkHeart;
TimerBenchmarkHeart* thecore_heart = &timerBenchmarkHeart;
void ContinueOnFatalError() { throw std::runtime_error("baseline fatal event"); }
void ShutdownOnFatalError() { throw std::runtime_error("baseline fatal shutdown"); }
namespace timer_benchmark_legacy {
namespace {
std::vector<LPEVENT> slots;
struct Info : event_info_data { uint32_t id, generation; Callback callback; void* context; };
int32_t Fire(LPEVENT task, int32_t) {
    auto* info = static_cast<Info*>(task->info);
    const auto delay = info->callback(info->id, info->generation, info->context);
    if (delay <= 0 && slots[info->id] == task) slots[info->id] = nullptr;
    return static_cast<int32_t>(delay);
}
}
void Init(size_t count) { Clear(); slots.resize(count); timerBenchmarkHeart.pulse = 0; }
void Schedule(uint32_t id, uint32_t generation, int32_t delay, Callback callback, void* context) {
    auto* info = new Info; info->id = id; info->generation = generation; info->callback = callback; info->context = context;
    slots[id] = event_create_ex(Fire, info, delay);
}
void Cancel(uint32_t id) { event_cancel(&slots[id]); }
void Reset(uint32_t id, int32_t delay, int32_t pulse) {
    timerBenchmarkHeart.pulse = pulse;
    if (slots[id]) event_reset_time(slots[id], delay);
}
void Update(int32_t pulse) { timerBenchmarkHeart.pulse = pulse; event_process(pulse); }
void SetPulse(int32_t pulse) { timerBenchmarkHeart.pulse = pulse; }
void Clear() { event_destroy(); std::vector<LPEVENT>{}.swap(slots); }
size_t Pending() { return static_cast<size_t>(event_count()); }
size_t InlineBytes() { return sizeof(CEventQueue) + sizeof(slots) + sizeof(timerBenchmarkHeart); }
}
'''


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def cases():
    result = [("tiny_dense", 16, "dense")]
    for count, label in ((1200, "players1200"), (4000, "players4000"),
                         (20000, "stress20000"), (100000, "stress100000")):
        for distribution in ("sparse", "dense", "sync", "churn", "jump"):
            result.append((f"{label}_{distribution}", count, distribution))
    result.extend((
        ("players3000_typical", 3000, "mixed_typical"),
        ("players3000_combat", 3000, "mixed_combat"),
        ("players3000_heavy", 3000, "mixed_heavy"),
        ("players3000_heavy_sync", 3000, "mixed_heavy_sync"),
    ))
    return result


def percentile(values, fraction):
    values = sorted(values)
    return values[max(0, math.ceil(len(values) * fraction) - 1)]


def archive_baseline(root: Path, baseline: Path, commit: str):
    """Read exact Git blob bytes; never check out or modify a source file."""
    baseline.mkdir()
    entries = []
    for relative in BASELINE_FILES:
        blob = subprocess.run(["git", "show", f"{commit}:{relative}"], cwd=root,
                              capture_output=True, check=True).stdout
        archived = baseline / Path(relative).name
        with archived.open("xb") as output:
            output.write(blob)
        entries.append({"source": relative, "sha256": sha(archived), "bytes": len(blob)})
    (baseline / "SHA256SUMS.txt").write_text(
        "".join(f"{entry['sha256']}  {entry['source']}\n" for entry in entries), encoding="utf-8")
    (baseline / "manifest.json").write_text(json.dumps({
        "git_commit": commit, "method": "read-only git show; exact blob bytes without checkout EOL conversion",
        "files": entries}, indent=2), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="Fresh absolute E: directory; existing paths are rejected")
    parser.add_argument("--baseline-ref", default="d92bbd6c", help="Git revision containing the retired legacy engine")
    parser.add_argument("--setup", type=Path, default=Path("D:/AurigaGlobal/LiveWork/AurigaMergeBuild/msvc/setup_x64.bat"))
    parser.add_argument("--dependency-include", type=Path, default=Path("C:/vcpkg/installed/x64-windows/include"),
                        help="Include directory containing entt/entt.hpp and boost/intrusive_ptr.hpp")
    parser.add_argument("--repetitions", type=int, default=7)
    parser.add_argument("--build-only", action="store_true", help="Build both binaries and validate without measuring")
    parser.add_argument("--case", action="append", choices=[case[0] for case in cases()], default=[])
    parser.add_argument("--family", choices=("players3000", "exploratory", "all"), default="players3000")
    parser.add_argument("--engine", action="append", choices=ALL_ENGINES, default=[])
    parser.add_argument("--with-service-wheel", action="store_true", help="Also measure the generated same-service wheel backend")
    parser.add_argument("--tag", default="", help="Output filename prefix for a follow-up measurement")
    parser.add_argument("--core", type=int, help="Logical core inherited by each trial; leave unset if the host is busy")
    args = parser.parse_args()
    if args.repetitions < 3:
        parser.error("at least three timing repetitions are required")
    root = Path(__file__).resolve().parents[2]
    args.setup = args.setup.resolve()
    args.dependency_include = args.dependency_include.resolve()
    if not args.output.is_absolute() or args.output.drive.upper() != "E:":
        parser.error("--output must be an explicit absolute E: directory")
    if args.output.exists():
        parser.error("--output already exists; choose a fresh directory (nothing is overwritten or deleted)")
    if not args.setup.is_file():
        parser.error("MSVC setup batch file does not exist; set --setup")
    if not all((args.dependency_include / header).is_file() for header in ("entt/entt.hpp", "boost/intrusive_ptr.hpp")):
        parser.error("dependency headers missing; set --dependency-include")
    if args.core is not None and not 0 <= args.core < min(os.cpu_count() or 1, 64):
        parser.error("--core must be an available logical processor below 64")
    commit = subprocess.run(["git", "rev-parse", "--verify", "--end-of-options", f"{args.baseline_ref}^{{commit}}"],
                            cwd=root, text=True, capture_output=True, check=True).stdout.strip()
    engines = tuple(args.engine) if args.engine else ENGINES + (("service_wheel",) if args.with_service_wheel else ())
    if any(not (letter.isalnum() or letter in "_-") for letter in args.tag):
        parser.error("tag must contain only letters, digits, underscores or hyphens")
    prefix = f"{args.tag}_" if args.tag else ""
    artifacts = args.output.resolve()
    artifacts.mkdir(parents=True, exist_ok=False)
    baseline = artifacts / "baseline"
    archive_baseline(root, baseline, commit)
    for line in (baseline / "SHA256SUMS.txt").read_text(encoding="utf-8-sig").splitlines():
        digest, relative = line.split("  ", 1)
        archived = baseline / Path(relative).name
        if sha(archived).lower() != digest.lower():
            raise RuntimeError(f"baseline archive changed: {archived}")
    bench = artifacts / "benchmark"
    shim = bench / "shim"
    (shim / "Core").mkdir(parents=True, exist_ok=True)
    (shim / "TimerBenchmarkLegacyApi.hpp").write_text(API, encoding="utf-8")
    (shim / "TimerBenchmarkHeart.hpp").write_text(HEART, encoding="utf-8")
    (shim / "stdafx.h").write_text(STDAFX, encoding="utf-8")
    (shim / "Core/Logging.hpp").write_text('#pragma once\n#define LOG_ERROR(...) ((void)0)\n', encoding="utf-8")
    (shim / "LegacyBridge.cpp").write_text(BRIDGE, encoding="utf-8")
    benchmark_source = root / "tests/server/TimerSchedulerBenchmark.cpp"
    runtime_source = root / "SRC/Server/GameServer/ecs/map/MapActivityRuntime.cpp"
    service_source = root / "SRC/Server/GameServer/ecs/services/TimerService.cpp"
    substitutions = {
        '#include "../../core/stdafx.h"': '#include "TimerBenchmarkHeart.hpp"',
        '#include "TimerService.hpp"': f'#include "{service_source.with_suffix(".hpp").as_posix()}"',
        '#include "../map/MapActivityRuntime.hpp"': f'#include "{(root / "tests/server/TimerWheelPrototype.hpp").as_posix()}"',
        '#include "../map/SectorQueries.hpp"': f'#include "{(root / "SRC/Server/GameServer/ecs/map/SectorQueries.hpp").as_posix()}"',
        'activity::Runtime': 'timer_benchmark::WheelRuntime',
    }
    wheel_source = shim / "TimerServiceWheel.cpp"
    if "service_wheel" in engines:
        generated = service_source.read_text(encoding="utf-8")
        for before, after in substitutions.items():
            if before not in generated:
                raise RuntimeError(f"service backend substitution anchor missing: {before}")
            generated = generated.replace(before, after)
        wheel_source.write_text(generated, encoding="utf-8")
        (shim / "service_wheel_mapping.json").write_text(json.dumps({
            "source": str(service_source), "source_sha256": sha(service_source),
            "generated": str(wheel_source), "generated_sha256": sha(wheel_source),
            "substitutions": substitutions,
            "scope": "Same public API body, payload leases and serial validation; backend type and isolated include paths only."}, indent=2), encoding="utf-8")
    watched = [benchmark_source, root / "tests/server/TimerWheelPrototype.hpp", runtime_source,
               runtime_source.with_suffix(".hpp"), runtime_source.with_name("MapActivityHandle.hpp"),
               service_source, service_source.with_suffix(".hpp"), Path(__file__).resolve()]
    watched = sorted(set(watched + list(runtime_source.parent.glob("*.hpp"))))
    initial_hashes = {str(path): sha(path) for path in watched}
    snapshots = bench / "frozen_sources"
    for path in watched:
        archived = snapshots / path.relative_to(root)
        archived.parent.mkdir(parents=True, exist_ok=True)
        with archived.open("xb") as output:
            output.write(path.read_bytes())
        if sha(archived) != initial_hashes[str(path)]:
            raise RuntimeError(f"source changed while archiving: {path}")
    (snapshots / "SHA256.json").write_text(json.dumps(initial_hashes, indent=2), encoding="utf-8")
    if args.core is not None:
        import ctypes
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.GetCurrentProcess.restype = ctypes.c_void_p
        kernel.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        if not kernel.SetProcessAffinityMask(kernel.GetCurrentProcess(), 1 << args.core):
            raise OSError(ctypes.get_last_error(), "could not pin benchmark parent")
    environment = {
        "platform": platform.platform(), "processor": platform.processor(), "logical_cpus": os.cpu_count(),
        "compiler_setup": str(args.setup), "flags": "/std:c++20 /O2 /DNDEBUG /MD /EHsc /utf-8 /bigobj",
        "dependency_include": str(args.dependency_include), "baseline_git_commit": commit,
        "repetitions": args.repetitions, "core": args.core, "seed": 4072026,
        "engines": engines,
        "pulse_frequency_hz": 25, "time": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "hashes": initial_hashes,
        "notes": ["Fresh process for every timing trial; reference trace generation excluded.",
                  "Baseline archive uses exact Git blob bytes; SHA256 can differ from a CRLF working-tree archive.",
                  "Construction includes recorder/owner slots and scheduling; dispatch includes callbacks and validation.",
                  "Clock sampling/loop overhead is retained equally in total; teardown_and_loop_ms is the residual.",
                  "Memory comes from a separately instrumented binary: requested C++ heap bytes plus scheduler/owner inline storage, not RSS.",
                  "Legacy sorted-vector queue source is archived unchanged; only heart/logging/fatal leaf dependencies are stubbed.",
                  "Actual activity Runtime is linked unchanged; isolated read-scope guard is a no-op in both ECS candidates.",
                  "Public service links its unchanged implementation with only stdafx/heart leaf dependencies substituted.",
                  "service peak_pending counts live tasks; other engines expose queued records including lazy-canceled entries.",
                  "Wheel batches due entries and sorts only when due/order sequence is not already sorted.",
                  "3000-player profiles have continuous recycled-ID publications, periodic callbacks, interruptions and quest resets over60 seconds.",
                  "update_p50/p95/p99_ms are actual within-trial per-Update quantiles; pulse_work also includes schedule/cancel/reset work.",
                  "service_wheel uses a generated copy of the exact public service body with only its kernel type and include paths substituted.",
                  "These are scheduler experiments, not network/whole-game throughput measurements."]}
    (bench / f"{prefix}environment.json").write_text(json.dumps(environment, indent=2), encoding="utf-8")
    executables = {}
    variants = [("timing", "", service_source), ("memory", "/DTIMER_BENCH_MEMORY", service_source)]
    if "service_wheel" in engines:
        variants.extend((("wheel_timing", "/DTIMER_BENCH_SERVICE_WHEEL", wheel_source),
                         ("wheel_memory", "/DTIMER_BENCH_SERVICE_WHEEL /DTIMER_BENCH_MEMORY", wheel_source)))
    for variant, define, linked_service in variants:
        output = bench / variant
        output.mkdir(parents=True, exist_ok=True)
        exe = output / "TimerSchedulerBenchmark.exe"
        executables[variant] = exe
        command = f'''@echo off
call "{args.setup}"
if errorlevel 1 exit /b %errorlevel%
cl /nologo /std:c++20 /O2 /DNDEBUG /MD /EHsc /utf-8 /bigobj {define} /D__GAME_SRC_STDAFX_H__ /FI"TimerBenchmarkHeart.hpp" /external:I"{args.dependency_include}" /external:W0 /I"{shim}" /I"{baseline}" "{benchmark_source}" "{runtime_source}" "{linked_service}" "{baseline / 'event.cpp'}" "{baseline / 'event_queue.cpp'}" "{shim / 'LegacyBridge.cpp'}" /Fo"{output}/" /Fe"{exe}" /link /INCREMENTAL:NO
exit /b %errorlevel%
'''
        batch = output / "build.cmd"
        batch.write_text(command, encoding="utf-8")
        result = subprocess.run(["cmd.exe", "/d", "/c", str(batch)], cwd=output, text=True, capture_output=True)
        (output / "build.log").write_text(result.stdout + result.stderr, encoding="utf-8")
        if result.returncode:
            raise RuntimeError(f"{variant} build failed; see {output / 'build.log'}")
    validation = subprocess.run([str(executables["timing"]), "--selftest"], text=True, capture_output=True)
    (bench / f"{prefix}validation.log").write_text(validation.stdout + validation.stderr, encoding="utf-8")
    if validation.returncode:
        raise RuntimeError(f"differential validation failed: {validation.stdout}{validation.stderr}")
    print(validation.stdout.strip(), flush=True)
    if "service_wheel" in engines:
        validation = subprocess.run([str(executables["wheel_timing"]), "--selftest"], text=True, capture_output=True)
        (bench / f"{prefix}wheel_validation.log").write_text(validation.stdout + validation.stderr, encoding="utf-8")
        if validation.returncode:
            raise RuntimeError(f"service-wheel differential validation failed: {validation.stdout}{validation.stderr}")
        print("SERVICE_WHEEL_" + validation.stdout.strip(), flush=True)
    if initial_hashes != {str(path): sha(path) for path in watched}:
        raise RuntimeError("benchmark input sources changed during build/validation")
    if args.build_only:
        return
    selected = [case for case in cases() if (case[0] in args.case if args.case else
                args.family == "all" or case[0].startswith("players3000") == (args.family == "players3000"))]
    def executable(engine, memory=False):
        return executables[("wheel_" if engine == "service_wheel" else "") + ("memory" if memory else "timing")]
    rows = []
    raw_path = bench / f"{prefix}raw.jsonl"
    with raw_path.open("w", encoding="utf-8") as raw:
        for case_index, (name, count, distribution) in enumerate(selected):
            for repetition in range(-1, args.repetitions):
                # Rotate first target each repetition and each case. The first
                # round warms executable/OS code pages; all retained trials still
                # create a fresh scheduler with no retained queue capacity.
                rotate = (repetition + 1 + case_index) % len(engines)
                for engine in engines[rotate:] + engines[:rotate]:
                    result = subprocess.run([str(executable(engine)), engine, name, str(count), distribution, "4072026"], text=True, capture_output=True)
                    if result.returncode:
                        raise RuntimeError(f"trial failed: {result.stdout}{result.stderr}")
                    row = json.loads(result.stdout)
                    row.update(repetition=repetition, warmup=repetition < 0)
                    raw.write(json.dumps(row) + "\n"); raw.flush()
                    if repetition >= 0:
                        rows.append(row)
            for engine in engines:
                result = subprocess.run([str(executable(engine, True)), engine, name, str(count), distribution, "4072026"], text=True, capture_output=True)
                if result.returncode:
                    raise RuntimeError(f"memory trial failed: {result.stdout}{result.stderr}")
                row = json.loads(result.stdout)
                raw.write(json.dumps(row) + "\n"); raw.flush(); rows.append(row)
            print(f"MEASURED {name} players={row['players']} timer_slots={row['timers']} peak_live={row['peak_live_timers']}", flush=True)
    summary = []
    for name, count, distribution in selected:
        checksums = set()
        for engine in engines:
            group = [row for row in rows if row["case"] == name and row["engine"] == engine and not row["memory_probe"]]
            memory = next(row for row in rows if row["case"] == name and row["engine"] == engine and row["memory_probe"])
            checksums.update((row["callbacks"], row["checksum"]) for row in group + [memory])
            row = {"case": name, "timers": group[0]["timers"], "players": group[0]["players"], "distribution": distribution, "engine": engine,
                   "trials": len(group), "callbacks": group[0]["callbacks"], "checksum": group[0]["checksum"],
                   "peak_requested_bytes": memory["peak_requested_bytes"], "allocated_bytes": memory["allocated_bytes"],
                   "inline_storage_bytes": memory["inline_storage_bytes"], "peak_requested_plus_inline_bytes": memory["peak_requested_plus_inline_bytes"],
                   "allocation_count": memory["allocation_count"], "peak_pending": max(item["peak_pending"] for item in group)}
            for key in ("persistent_timers", "recycled_skill_pool", "quest_slots", "skill_timers_per_player_second", "pet_percent", "each_dot_percent",
                        "horizon_pulses", "update_calls", "peak_live_timers", "live_at_end", "api_schedule_calls", "api_cancel_calls", "api_reset_calls"):
                row[key] = group[0][key]
            seconds = row["horizon_pulses"] /25
            row["callbacks_per_second"] = row["callbacks"] /seconds
            row["new_skill_timers_per_second"] = (row["api_schedule_calls"] - row["persistent_timers"]) /seconds if row["players"] else None
            for metric in ("construct_ms", "mutation_ms", "dispatch_ms", "teardown_and_loop_ms", "total_ms", "maximum_tick_ms", "steady_work_ms",
                           "update_p50_ms", "update_p95_ms", "update_p99_ms", "pulse_work_p50_ms", "pulse_work_p95_ms", "pulse_work_p99_ms", "maximum_pulse_work_ms"):
                values = [item[metric] for item in group]
                row[f"{metric}_median"] = statistics.median(values)
                row[f"{metric}_p95"] = percentile(values, .95)
            row["pulse_work_p95_tick_budget_percent"] = row["pulse_work_p95_ms_median"] /40 *100
            row["maximum_pulse_work_tick_budget_percent"] = row["maximum_pulse_work_ms_median"] /40 *100
            summary.append(row)
        if len(checksums) != 1:
            raise RuntimeError(f"target/repetition callback divergence: {name}")
    final_hashes = {str(path): sha(path) for path in watched}
    if initial_hashes != final_hashes:
        raise RuntimeError("benchmark input sources changed during measurement")
    (bench / f"{prefix}summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    import csv
    with (bench / f"{prefix}summary.csv").open("w", newline="", encoding="utf-8") as output:
        writer = csv.DictWriter(output, fieldnames=list(summary[0])); writer.writeheader(); writer.writerows(summary)
    print(f"TIMER_BENCHMARK_PASSED cases={len(selected)} measured_trials={len(rows)} summary={bench / f'{prefix}summary.json'}", flush=True)


if __name__ == "__main__":
    main()
