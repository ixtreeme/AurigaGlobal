# Real TLS crowd load

Branch `map-system-to-ecs`, based on `7c9176e4`. This checkpoint adds a real
headless client workload and opt-in owner-frame telemetry to measure the dense
visibility change in a running local stack. The visibility, tick scheduler and
adaptive worker algorithms are retained.

## Workload and environment

- Intel Core i7-10700K, 8 cores / 16 logical processors, Windows; Release MSVC
  GameServer and pinned Unity **6000.3.27f1**. The Unity load generator and the
  isolated stack share this machine; ordinary local services remain running.
- Separate package and verified MariaDB clone on **33317**, database link
  **50051**, auth **50052**, game owner **50078**. The other two game processes
  are also started normally. The primary server workspace, normal local
  installation/database and unrelated Unity changes are preserved.
- A dedicated coordinator creates private map **410000** from template **41**,
  returns to the public map and disconnects. Dedicated normal accounts enter
  the private map at level 90, race 0 / group 1. Starting items are provisioned
  by the normal native starter profile; no equipment, damage or permission
  bypass is introduced. Character positions start in a dense 10×40-world-unit
  grid. All participants remain inside one another's view and melee ranges.
- Before each population's measured windows, the normal GM `advance <name> 90`
  command resets level-90 base stats, recomputes equipment-derived maxima and
  restores ordinary HP/SP. Client point packets must confirm at least 99% HP.
  The coordinator then disconnects. There is no healing during a measured
  phase, altered damage rule or invulnerability.
- First 300 clients connect, then another 100 join the same private instance.
  Every connection uses the production Unity TLS transport, certificate pin,
  login/selection handlers and packet codecs. Initial mutual entity visibility
  and native inventory publication must converge before a phase starts.
- At each population: 12 seconds idle; 10 synchronized one-metre movement
  bursts, at least 1.5 seconds apart; then six synchronized basic-melee bursts,
  at least one second apart. All clients use normal free-PK mode and attack
  their paired partner. No rendered scene, skills/AoE or consumable-use load.
- Each movement/attack-animation burst expects **N×(N−1)** decoded peer
  deliveries. The validator rejects missing, duplicate or altered coordinates,
  reader disconnects and participant deaths. It requires positive damage
  events naming every client's partner. These packets can include secondary
  damage; their count is not a one-to-one accepted-attack counter.

Bursts use closed-loop delivery confirmation: the next burst waits for all
expected receipts and the minimum cadence. An overloaded run can therefore
achieve fewer attacks per second than the nominal one per participant. The
measured phase durations/rates must accompany any latency/capacity statement.
This is a bounded dense melee workload, not a long-running death/respawn test.

LoginLimiter normally permits 30 new connections per host per 10 seconds.
The single-IP generator spaces authentication starts by at least **450 ms**;
the production limiter is unchanged. Login timing includes this deliberate
queueing and must not be interpreted as unthrottled authentication throughput.

## Measurements

| PCs | Phase | Seconds / frames | Active P95 / P99 ms | Peer P95 / P99 ms | Server / generator CPU cores |
|---:|---|---:|---:|---:|---:|
| 300 | idle | 14.11 / 283 | 21.2 / 46.5 | — | 0.05 / 0.23 |
| 300 | moving | 16.35 / 282 | 118.4 / 191.6 | 362.8 / 651.4 | 0.26 / 1.74 |
| 300 | combat | 8.14 / 17 | 1489.6 / 1489.6 | 1182.8 / 1228.1 | 1.04 / 9.08 |
| 400 | idle | 14.21 / 281 | 27.6 / 71.5 | — | 0.07 / 0.38 |
| 400 | moving | 16.33 / 224 | 242.5 / 394.0 | 623.6 / 793.4 | 0.43 / 3.33 |
| 400 | combat | 17.07 / 119 | 184.3 / 2793.4 | 2724.1 / 3117.1 | 0.93 / 8.75 |

Before/after peer-delivery P95, milliseconds:

| PCs | Phase | Before | After | Change |
|---:|---|---:|---:|---:|
| 300 | moving | 520.7 | 362.8 | -30.3% |
| 300 | combat | 2264.4 | 1182.8 | -47.8% |
| 400 | moving | 830.8 | 623.6 | -24.9% |
| 400 | combat | 4627.2 | 2724.1 | -41.1% |

## Client framing cost

The first successful 300/400 run (`full4`) saturated much of the same-host Unity
generator during combat: 400-client average process CPU was 11.55 logical
cores, versus 0.68 for the owning GameServer. These observations cannot be used
as a clean server-only capacity limit. Both the server frame stalls and this
generator bottleneck are retained in the comparison.

Inspection found that `Metin2PacketFramer.Feed` removed every packet from the
front of a List, shifting the whole remainder for every small packet. It also
allocated an intermediate list before copying the packet into an array. The
client now consumes a logical prefix, compacts once before the next feed, and
copies each output packet directly into one array. Wire definitions, size
limits, packet order, padding and diagnostic history are retained.

The archived pre-change framer core is compiled as a renamed, snapshot-only
benchmark fixture. The same deterministic mixed stream (fixed, 16/32-bit
dynamic, computed, padding, actor-update and unknown-header diagnostics) is
checked against both implementations with chunk widths 1, 2, 7, 31, 4096 and
65536. A counterbalanced 64 KiB fixed-packet probe uses identical checksums,
four samples per implementation and 128 feeds per sample. The benchmark-only
class is not part of the production Unity source manifest.

_FRAMER| PCs | Phase | Seconds / frames | Active P95 / P99 ms | Peer P95 / P99 ms | Server / generator CPU cores |
|---:|---|---:|---:|---:|---:|
| 300 | idle | 14.11 / 283 | 21.2 / 46.5 | — | 0.05 / 0.23 |
| 300 | moving | 16.35 / 282 | 118.4 / 191.6 | 362.8 / 651.4 | 0.26 / 1.74 |
| 300 | combat | 8.14 / 17 | 1489.6 / 1489.6 | 1182.8 / 1228.1 | 1.04 / 9.08 |
| 400 | idle | 14.21 / 281 | 27.6 / 71.5 | — | 0.07 / 0.38 |
| 400 | moving | 16.33 / 224 | 242.5 / 394.0 | 623.6 / 793.4 | 0.43 / 3.33 |
| 400 | combat | 17.07 / 119 | 184.3 / 2793.4 | 2724.1 / 3117.1 | 0.93 / 8.75 |

Before/after peer-delivery P95, milliseconds:

| PCs | Phase | Before | After | Change |
|---:|---|---:|---:|---:|
| 300 | moving | 520.7 | 362.8 | -30.3% |
| 300 | combat | 2264.4 | 1182.8 | -47.8% |
| 400 | moving | 830.8 | 623.6 | -24.9% |
| 400 | combat | 4627.2 | 2724.1 | -41.1% |

`full5` repeats the same six real-client phases after the client framer change,
with the same GameServer binary and dedicated cohort. Whole-stack runs are one
before/after sequence; they are not counterbalanced and combat side-effect
packet counts can vary. The component probe is counterbalanced. Same-host
client latency includes generator CPU/GC effects and remains distinct from
off-host/VPS capacity.

Owner frame samples separate heartbeat/events/SQL callbacks, movement/AI/affects,
and completion/input dispatch. Input dispatch includes gameplay command and
combat handlers; its elapsed time is not dedicated TLS-thread CPU. Active
frame time excludes the scheduler idle sleep, trailing logging/rotation and
metric collection. Frame-start gaps and due-pulse counts expose overruns and
catch-up independently. The nominal heartbeat is 25 Hz / 40 ms.

The output-buffer measurement is the game-owned buffer retained until write
completions are accounted. It includes in-flight and already-sent bytes, so it
is a backlog proxy rather than a pure socket queue. The CSV's `clients` field
counts accepted descriptors, including server peers. Real player counts are
proved independently by client sessions and fresh server ENTERGAME records.

Delivery latency runs from synchronized burst release to decoded peer receipt.
It includes generator submission/scheduling/decoding and does not measure a
rendered movement frame. Client inbox depth is sampled about every 100 ms and
can miss short peaks. CPU is cumulative process CPU delta divided by elapsed
time; 1.0 means one logical core. Very low usage has coarse process-time
quantization. Memory and CPU of the Unity generator are recorded separately.

## Verification and findings

- All **47 selected native CTests passed**. The instrumented GameServer binary
  is identical in `full4`, `full5` and the final two-client integration run.
- The final crowd run passed **2,240 checks**, with **400 real TLS clients**,
  both population steps, **3,988,800** expected peer movement/attack-animation
  deliveries, no duplicates/coordinate changes/disconnects and no participant
  deaths. Both combat phases have positive partner-damage signals for every
  participant and positive authoritative server HP-reduction counters.
- The byte/fragment/history framer validator and all eight counterbalanced
  component samples passed. The pinned Editor compiled the changed scripts;
  production source equality covers **2,078 code files**, with the **25 package
  pins** and active package manifests preserved. The extra archived baseline
  class is recorded separately as a snapshot-only benchmark fixture.
- With the final framer and ordinary full diagnostics, the existing two-client
  Unity validator passed **56 checks**: login, eight observed moves, four
  cross-core warps and private-map creation/entry/return. Fresh logs prove three
  ECS-only game worlds and private instance 410000.
- All owned processes and the verified SQL clone stopped normally, without
  forced termination. Normal local server binaries/database were not deployed
  or restarted. Unity changes remain pending in the active `/main` workspace;
  no unrelated changes were checked in. AddressSanitizer was not rerun.

At 400 PCs after the framer change, movement consumed 4.05 s in the world phase
over its 16.33 s window. Combat consumed 10.21 s in completion/input dispatch
and 3.24 s in heartbeat/events over 17.07 s, versus only 0.04 s in the world
phase. Its longest wholly-contained active frame was **3,326.8 ms**, with up to
84 due pulses. The frame-end output-buffer peak was **50,977,901 bytes**; the
generator still averaged **8.75 logical CPU cores**. The next server profile
should split combat handlers, state publication/fan-out and completion work;
adding map workers alone does not address these owner-loop costs.

The after-change 400-PC combat window decoded **6,654,726 packets / 144,599,882
payload bytes**, substantially more than the 957,600 expected animation
deliveries. Exact per-header attribution remains a follow-up measurement.
Frame percentiles use wholly contained samples; there are only 17 such frames
in the 300-PC combat window, so its frame P95/P99 both select the maximum. Peer
samples are correlated within bursts. These runs establish a reproducible local
stress result and a client framing improvement, not stable 25 Hz combat at 400
players or a VPS/off-host capacity number. Continuous movement, skills/AoE,
death/respawn cycles, long soak tests and rendered FPS remain untested.

Setup failures are retained: the first four-player pilot generated a password
longer than the wire's 16-byte limit; the second used an invalid group-0 starter
profile. Both fixture inputs were corrected. The third pilot passed with four
native-equipped clients and real damage. The first large ramp stopped at 29
entered players because it exceeded LoginLimiter's same-IP connection rate;
that run supplies no 300/400-player capacity result. Authentication pacing was
then added without changing server protections.
The next ramp completed 300-player movement and melee delivery checks, but
participants died before the final combat check. That run remains incomplete;
its combat window is not a sustained 300-player capacity claim. Explicit
normal-maximum health preparation and cohort-only death tracking were added
before the final run.
The following full-health attempt also reached participant deaths near the end
of its longer melee window. The final bounded test uses six full attack rounds
per population with the normal health/damage rules; the longer failed attempt
remains preserved, rather than being reported as a steady all-alive result.

Reproduce with `MapRuntimeUnityLiveSmoke.py --crowd-load` against an explicitly
prepared owned package, source snapshot and private fixture configuration.
`CrowdLoadFixture.py` verifies SQL clone ownership and dedicated identities;
`AnalyzeCrowdLoad.py` validates raw latency samples and summarizes frame/process
data. Credentials stay in private fixture files, outside the repository.
Raw evidence: `E:/AurigaBuilds/tls-crowd-20261202`.
