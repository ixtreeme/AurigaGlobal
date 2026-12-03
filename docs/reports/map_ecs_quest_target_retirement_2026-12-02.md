# Quest target ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `2dac61c4`.
This checkpoint continues map-related legacy retirement after guild lands.
Dynamic zones, CH consolidation and parallel world mutation remain deferred.
The inherited tick scheduler and adaptive workers remain in use.

## Ownership and behavior

The event-owned `TargetInfo`, `GetTargetEvent`, generic `target_event` and
PID-to-list-of-`LPEVENT` target backend are removed. Quest target state now lives
in ECS `ecs::quest_target::State`; `CTargetManager` indexes full owner entities,
quest IDs and names to target entities without owning a second state copy.
The periodic work uses the existing ECS map activity scheduler.

Targets capture complete owner and subject entities, the original `MapHandle`
and the creating quest runtime generation. Read/lookup APIs return copied
snapshots. Runtime scopes pin arrive/die/click execution to that quest generation.
A retired PID/VID/map index cannot redirect the marker to its replacement.
Logout uses the complete owner entity, and direct ECS destruction retires the
matching marker/activity. Descriptor checks require the live manager/session.

The existing POS/VID packets, public target IDs, hidden targets, arrive/die/click
handlers and bounded descriptions remain compatible. Adaptive distance polling,
one-second unhandled retries and off-map suspension remain; late ticks dispatch
once without catch-up bursts. Same-name replacement gets a fresh target entity,
public ID and a new one-second initial deadline; it retains the original slot's
priority when multiple quest targets reference one clickable actor. The former
generic event retained its remaining deadline on replacement; that timing detail
is intentionally different from the fresh ECS schedule.

The current active quest VM can query/clear its older pinned markers, matching
its ability to replace them. An older nonactive VM cannot query, delete or
replace a newer VM's same-name marker. Callback continuations revalidate the
original snapshot before any further packet, state change or deletion.
Owner/quest operations traverse only their index range; ordinary NPC retirement
does not scan every player's quest targets.

## Unity integration

The active Unity 6.3 `/main` workspace clears quest-target state when leaving a
game connection, including warps and character changes. Late updates for an
unknown/deleted ID do not recreate markers. A production-dispatch validator
checks codec/state updates, deletion, idempotent reset and replacement IDs.
The Editor TLS validator also exercises the actual native quest target flow.

Four Unity files were changed without checking in unrelated pending changes.
A portable patch against the captured source baseline is included in
[the delivery patch](../patches/unity_quest_target_lifecycle_2026-12-02.patch).
No wire-layout or database-schema change is required.

## Verification

Artifact root: `E:/AurigaBuilds/map-target-ecs-20261202`.

- Release build: `build4-final.log`.
- Selected native regression suite: **99/99 passed**, 15.10 s (`final-native.log`).
- Pinned Unity Editor 6000.3.27f1 compilation and target validator passed;
  **2078 source files** matched the marked snapshot and **25 package pins**
  matched the active workspace (`unity-compile.json`, `unity-compile.log`).
- The portable Unity patch applies to all four captured source baselines
  (`unity-patch-check.json`).

The first targeted native run stopped during raw character teardown. The strict
fixture exposed a missing identity-component guard before the PID read. The
first sanitizer run stopped on the corresponding EnTT assertion. After the
production guard and owner-range/slot-order fixes, the targeted native and ASAN
runs passed 719 checks. The final runtime-access regression version passed
**769 ASAN checks**, exit 0, without a sanitizer report, in 58.01 s
(`asan-target/retry-runtime-access/exit.json`, `asan.log`). The 14 instrumented
translation units, four watched headers and runner stayed unchanged during the
build/run. Existing Core/Lua/item/vcpkg libraries remain linked; STL container
annotations are disabled to match those libraries. Earlier attempts remain
diagnostic evidence.

The first live attempt did not spawn its fixture NPC because global interval
zero disables initial fill. Its stack shut down cleanly and content was restored.
The retry uses a positive long interval and temporarily excludes the existing
land-purchase quest from the owned fixture, so the probe's NPC click is isolated.
The second live attempt passed the target flow but began baseline movement
at the already reached destination. `GotoWithDuration` correctly suppresses
that zero-distance move. The validator now restores the baseline position
before its existing movement assertions; server movement code was unchanged.

The final fresh Unity TLS run passed **72 checks** (`live3/unity-proof/result.json`).
It observed four visible target creations, three coordinate updates and four
deletions. Production Lua handled one POS arrival, NPC target click, same-name
SELF replacement, hidden VID lookup, NPC removal and die/clear callback reentry.
The other independent client's target state remained empty. Eight movement
broadcasts, four cross-core warps and private-map creation/entry/return passed.
`flow.log` records these stages; `stack.json` proves the private-map round trip
and ECS-only boot on all three GameServer cores.

Five owned server children stopped normally without forced termination. The
isolated SQL clone on 33317 exited cleanly. All four temporary content files
were restored byte-for-byte or removed, including the original NPC population,
quest list and land-purchase quest registration. Evidence is in
`live3/live-owner.json` and `owned-content-result3.json`. The final test binary
hash is `bc59fc41feeb5c5f1192fc29db1c544bad4da58754f61b41b0260af1815f09fe`.
`final-verification.json` checks that binary, frozen ASAN sources, matching Unity
sources, stopped owned endpoints and preserved primary pending changes.

## Scope

Native lifecycle tests link production target/activity/runtime code with real
map/activity runtimes and runtime scopes. Character lookup, quest execution and
the transport leaf are controlled fail-fast seams. Gameplay smoke uses real
headless Unity TLS transport/codecs and an owned native/SQL stack. It does not
establish rendered marker effects, map/atlas UI appearance or crowd performance.

The normal installation and VPS are not deployed by this checkpoint. Generic
actor/account/session timers and ECS-owned encounter algorithms remain separate
domain systems; their presence does not restore a native map or target backend.
