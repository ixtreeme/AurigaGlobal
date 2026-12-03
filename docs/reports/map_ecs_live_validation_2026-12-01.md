# Map ECS integration and dense spatial workload – 2026-12-01

Branch: `map-system-to-ecs`. Parent: `62ccc2846144f38eb620c7309d647a65abd077ca`.
Status: isolated native/Unity network flow and dense spatial checks passed.
The migration is not deployed; rendered play and full crowd combat remain pending.

## Work unit and boundary

This checkpoint adds repeatable integration and spatial-load checks. It does not
change map/sector runtime algorithms, packet layouts, SQL schemas, compression,
tick scheduling or the adaptive AI workers. GameServer SHA-256 stayed
`640b3f38eb3c9067056b142e05e87ded9f9eb68624cdd58f0d175cffbeea55ae`.
Database and LoginServer were freshly built from the same server worktree.

`tests/server/MapRuntimeUnityLiveSmoke.py` starts three game cores, Database and
LoginServer in a separate package under the evidence root. MariaDB is a separate
instance at **127.0.0.1:33317**, with data under that package. Source account/common/
player/log/mission/protos data was logically cloned; the original server package,
SQL data and running processes were not replaced/restarted. The fixture uses
50051/50052, game ports 50054/50056/50078 and their paired P2P ports. Game map lists
retain the source package's three-core configuration.

The runner verifies the actual SQL data directory before seeding only the two
dedicated fixture accounts. It resolves their start map by name (index **41**),
restores their clone-only status/password/position and validates character ownership.
Temporary GM warp permission exists only in the cloned package/database. TLS
readiness requires the expected certificate and application data. Shutdown requests
match the exact PID and per-child token; forced/crash cleanup makes the run fail.

The active Unity workspace gained
`Assets/Metin2/Editor/Metin2MapRuntimeLiveValidator.cs` and its meta file, added with
`cm` on the existing workspace. No Plastic check-in was made. The validator uses
production `Metin2AuthSession`, TLS, packet encoders/decoders and two independent
sessions. It runs only in an explicitly marked batch source snapshot and exits
that snapshot, without entering play in the user's Editor.

## Verification actually run

- MSVC Release Database/LoginServer and updated spatial test executable built.
  The existing Release GameServer binary is unchanged from the terrain checkpoint.
- **34/34 selected native CTests passed**, including the new `dense_map_native`.
  Existing map bootstrap/catalog/query/membership/terrain, movement/visibility,
  AI/deadline/worker, transport, combat and lifecycle regressions remain in the set.
- Native isolated-stack startup, pinned TLS/application responses for all three
  cores and LoginServer, and normal shutdown passed. An initial early-stop case
  needed a forced stop at a 45-second limit; this remains in the evidence. The
  later readiness check and 120-second shutdown allowance completed without force.
- **Fresh Unity 6000.3.27f1 C# compilation passed** in the isolated source snapshot.
  **2,077** C#/assembly-definition/reference files match the active source, with
  no source drift. Original active package manifest/lock files stayed unchanged.
- **44 Unity network checks passed**: two player logins/entries, **8 movement
  broadcasts received by the second session**, and **4 cross-core warp/re-entry
  cycles** (50078 → 50056 → 50078, twice). Main character identity and destination
  coordinates were checked. All five owned server children stopped without force.
- The dense workload passed **30 timed sample blocks**, plus warmups, with stable
  per-case operation counts/checksums. Position-only reference counts matched.
- The Python runner passed syntax compilation. No new sanitizer run was made:
  the prior 316,096-check terrain ASAN result applies to unchanged terrain code.
  After the successful live run, only final success-message/cleanup-result reporting
  was tightened and syntax checked; the network and account-seeding paths are unchanged.

The Unity proof is **headless TLS/codec integration**. It does not instantiate the
normal rendered world/controller, measure FPS, or prove visible movement/colliders.
Recorded movement and warp timings include batch Editor scheduling and exclude
rendered streaming. They are not compared to the earlier rendered-client timings.

## Unity package environment and failed attempts

The new snapshot initially waited in Package Manager resolution. The same-manifest
resolver cache was copied from the active workspace. A `-noUpm` diagnostic attempt
failed because it omitted package assemblies; its compiler errors/logs are retained.
The final successful compilation uses Package Manager and snapshot-only local file
references to **25 installed package versions**. Their package.json versions match
the original source lock, while embedded Addressables/build-pipeline forks stay
copied from source. Package resolution/import time is excluded from gameplay data.
Production C# files were unchanged by this environment adaptation. The active
project's manifests were not edited.

The first live attempt correctly rejected disabled historical test accounts with
`BLOCK`. A later attempt rejected an incorrectly seeded numeric map index. The
runner now activates only its verified clone accounts and resolves the index from
`StartMap` in `data/map/index.json`, eliminating both fixture assumptions. Failed
proofs and logs remain beside the final `unity-proof-3/` result. Existing optional
package-resource warnings were not repaired or counted as a dungeon validation.

## Dense spatial measurement

Intel Core i7-10700K, Windows 11, Release. Measurements ran sequentially after
compilation and after the isolated Unity/server stack stopped; existing local
services remained running. There is **no previous-revision performance baseline**
for this new workload, so these numbers establish current cost, not a speedup.

Each case inserts 100/200/400 PC-like character entities through production ECS
membership. `one_cell` puts all positions inside one 50-unit terrain cell;
`eight_sectors` spreads them across a 4×2 sector grid, beyond the viewer radius
between clusters. Setup/teardown are outside timing. A warmup precedes five
samples of **16 rounds**, each round querying once from every actor.

The first phase runs the callback-safe ECS neighborhood snapshot/walk and a
500-unit distance prefilter. The second runs production visibility-recipient
discovery. It includes a small result-count/source-position checksum per query,
not a per-recipient hash. An independent position-only all-pairs reference checks
counts outside timing. Candidate hits and recipients **include self**; actual
combat legality, hit caps and damage are not modeled. Recording gameplay leaves
replace external effects, just as in the spatial lifecycle harness.

| Layout | Actors | Candidates / round | Recipients / round, incl. self | Candidate median ms [min–max] / round | Recipient median ms [min–max] / round |
|---|---:|---:|---:|---:|---:|
| one_cell | 100 | 10,000 | 10,000 | 0.4910 [0.4902–0.4941] | 0.5217 [0.5193–0.5240] |
| one_cell | 200 | 40,000 | 40,000 | 2.0044 [1.9792–2.0320] | 1.9088 [1.8919–1.9115] |
| one_cell | 400 | 160,000 | 160,000 | 8.3782 [8.3749–8.3996] | 7.2399 [7.2341–7.2519] |
| eight_sectors | 100 | 6,250 | 1,252 | 0.3389 [0.3332–0.3459] | 0.3187 [0.3182–0.3207] |
| eight_sectors | 200 | 25,000 | 5,000 | 1.3079 [1.2994–1.3099] | 1.1666 [1.1633–1.1760] |
| eight_sectors | 400 | 100,000 | 20,000 | 5.5568 [5.5404–5.5815] | 4.5108 [4.4394–4.5255] |

For 400 characters in one cell, a round examines **160,000 candidates** and finds
**160,000 recipients including self** (159,600 peer recipients). The respective
phase medians are **8.3782 ms** and **7.2399 ms**. Their roughly 16 ms combined
order of magnitude excludes damage/effects, network writes, remaining systems and
client rendering; it is not the measured duration of a complete server tick.

Spreading 400 characters across eight sectors produces 100,000 neighborhood
candidates and 20,000 recipients including self. Spatial filtering reduces relevant
interactions when characters are actually separated. Merely putting nearby players
on different workers would not remove their combat/visibility interactions. This
supports measuring target scans, damage and fan-out separately before zone work.

## Remaining gates and evidence

Not tested here: normal rendered Unity login/movement/warp, live dungeon entry/
private-map lifecycle, 300–400 real player sessions fighting with damage/effects
and actual socket fan-out, full tick percentiles, client FPS, VPS behavior and
production deployment. Parallel world mutation, zone split/merge and CH process
consolidation remain unimplemented.

Evidence root: `E:/AurigaBuilds/map-live-20261201`. It contains exact preparation,
clone, package-pin, build, compile, runner and measurement scripts; source/binary
fingerprints; raw `dense-map.log` and `dense-map.json`; `tests.log`; fresh compile
logs; native startup/shutdown proofs; failed attempts; `unity-proof-3/result.json`
and `stack.json`; and the final delivery manifest. Private fixtures, SQL dumps,
account passwords and server keys stay outside version control.

See [the migration ADR](../adr/map_system_ecs_migration.md).
