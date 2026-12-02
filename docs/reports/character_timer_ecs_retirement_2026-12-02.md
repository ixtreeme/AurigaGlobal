# Character timer ECS retirement - 2026-12-02

Branch: `map-system-to-ecs`. Parent: `dfe6e7bd`.
This checkpoint moves regeneration, death disposal and stun expiration out of
the generic event engine. It builds on the inherited scheduler and adaptive
workers. Dynamic zones and parallel world mutation remain deferred.

## Runtime and ownership

`CharacterTimerService` uses the existing ECS deadline kernel in a separate,
character-scoped runtime. Ordinary map transfers do not cancel character work.
Three typed slots replace the Recovery/Dead/Stun `LegacyCharEvents` fields and
the corresponding `CharEvent` cases; there is no `LPEVENT` bridge for them.
`StartRecoveryEvent` retains its public caller name, with an ECS implementation.
Character teardown cancels all three kinds, including consumed in-flight work.

Dispatch validates the complete actor/task generations, context and an independent
reservation serial. The serial fences stale snapshots even after finite task
entity versions wrap. Publication, cancellation and exception cleanup must match
the full reservation. Construction/destruction observers may cancel, replace,
destroy or dispatch work reentrantly; older cleanup cannot consume a successor.
The queue and live registry access remain owner-thread-only. Read-only worker
queries cannot mutate the timers; this is not parallel world mutation.

The priority queue is retained. It processes due work rather than scanning every
character on every tick. Stable equal-deadline order, cancellation and late
dispatch without catch-up bursts reuse `MapActivityRuntime`. Its stale-heap test
now also checks the scheduling order stamp, preventing a recycled task handle's
old entry from taking the position of a newer equal-deadline reservation.
No timing-wheel or throughput claim is made by this correctness migration.

The heartbeat runs remaining generic events, then character timers, map
activities and spawns. Equal-pulse ordering between the generic and migrated
domains therefore changes; ordering inside the new queue is stable. Existing
per-timer delays and gameplay calculations are retained. The overall event
profiler includes all phases, while legacy event counters no longer include the
migrated tasks; a lower legacy count does not establish a performance gain.

## Gameplay paths

Recovery retains player/NPC formulas, descriptor-dependent initial delay,
three-second player cadence, the existing three-pulse poisoned-player retry and
NPC/dungeon conditions. Eligibility is rechecked after component publication.
Death uses a typed production callback, preserving one-pulse immediate and
one-second normal NPC disposal, PC handling and NPC revival behavior. Stun
reserves its three-second task before outward effects, then fences callbacks and
partial status rollback against successor reservations. This does not turn
party/shop/packet effects into a transactional gameplay operation.

The dead summoned horse used the same retired Dead slot, so its sixty-second
corpse timeout also moves to the service. It captures the full rider generation
and requires both rider-to-horse and horse-to-rider links before unsummoning.
Other pet/horse timers are outside this change.

## Verification

Artifacts: `E:/AurigaBuilds/character-timers-ecs-20261202`.

| Check | Result | Evidence |
| --- | --- | --- |
| Release build | GameServer, Database, LoginServer and selected test targets passed | `build5.log` |
| Selected native regression | 118/118 passed, 22.61 s | `final-native.log`, `native-details.log` |
| Character timer service | 37112 checks; generation wrap, constructor cancellation/replacement/throw/dispatch, stale cleanup and owner guards | `native-details.log` |
| Shared deadline kernel | 9773 checks, including stable ties after task-version reuse with stale heap entries retained | `native-details.log` |
| Actual recovery/movement/spatial paths | 58642 checks | `native-details.log` |
| Actual combat timer / character teardown / real spawn lifecycle | 2165 / 141 / 107 checks | `native-details.log` |
| Mount lifecycle and shared corpse timeout | 770 checks | `native-details.log` |
| Service AddressSanitizer | 37112 checks, 51.82 s, 14 instrumented translation units | `asan-service-final/exit.json` |
| Deadline kernel AddressSanitizer | 9773 checks, 43.02 s, 13 instrumented translation units | `asan-queue/exit.json` |
| Recovery/spatial AddressSanitizer | 58642 checks, 131.45 s, 23 instrumented translation units | `asan-recovery-final/exit.json` |
| Combat AddressSanitizer | 2165 checks, 102.82 s, 20 instrumented translation units | `asan-combat-final/exit.json` |
| Unity compilation and calendar regression validator | 6000.3.27f1, exit 0; 2078 matching code files and 25 pinned packages | `unity-compile.json`, `unity-compile.log` |
| Two-client Unity TLS | 87 checks; two positive own-VID HP recovery updates, gains 1570/1570, interval 3000.0073 ms | `live6/unity-proof/result.json`, `flow.log` |
| Native melee and death disposal through Unity | Fresh monster VID 19041, one positive target damage packet; DEAD and DELETE confirmed by both clients | `live6/unity-proof/result.json`, `flow.log` |
| Equipment setup and inverse client action | Concrete normal starter sword grant, ready equipped projection, then authoritative return to inventory | `live6/unity-proof/result.json`, `flow.log` |
| Map regression | Main/peer heights [77,-120]/[-120,77], 2 endpoint redirects, 8 character-list checks, 8 movements, 4 core warps, 1 private-map creation and 2 private warps | `live6/unity-proof/result.json` |
| Owned cleanup | 3 ECS-only game worlds, private-map generation proof, 5 children stopped without force; SQL 33317 exited 0 | `live6/unity-proof/stack.json`, `live6/live-owner.json` |
| Fixture restoration | Original HP/Z of both dedicated accounts and 3 content files restored | `live6/live-owner.json`, `owned-content-result.json` |
| Final aggregate | Matching final source/binary/package hashes and frozen sanitizer inputs; primary pending changes and Unity branch preserved; all owned endpoints stopped | `final-verification.json` |

All four final sanitizer runs exited zero without a sanitizer report, with 32
watched headers per run and frozen source/runner inputs. Supporting libraries
remain Release libraries; this is not full GameServer instrumentation. The
service, recovery and combat runs were repeated after the final cleanup fix;
the unaffected queue run still matches the final kernel sources and headers.

The initial native run failed its spawn fixture because it still pumped only the
old generic events before asserting immediate death disposal. It now pumps the
character queue in heartbeat order and asserts no character tasks remain at
teardown. Manager declaration order also keeps teardown dependencies alive when
an assertion unwinds. The final 118-test run passed. The first Unity run exposed
an omitted capture-state argument in the new validator; that run is preserved
as failed evidence, and the corrected validator is compiled and rerun separately.
The next harness attempt stopped at its output-directory identity guard before
starting game children; its copied fixture path was corrected for a fresh run.
The third attempt proved two positive player recovery updates (3023.398 ms
apart), then timed out because the fixture incorrectly assumed prototype 101
was a monster. In this cloned catalog it is a stone (type 2), already documented
in the spawn checkpoint. The final configuration uses the previously verified
2062 monster (type 0, level 1, HP 100). All unsuccessful attempts restored the
owned SQL HP/Z and content and stopped their owned processes; no failed run is
counted as a passed complete gameplay flow.

The fourth attempt selected a fresh 2062 in both clients and repeated positive
player regeneration, but did not prove the subsequent combat death. A read-only
query of the verified SQL clone found both dedicated players at race 0, level
60, group 1 and no equipped items; the attacking player had no items at all.
That alone does not establish a barehand combat regression. The final fixture
uses the native starter sword grant/equip path after measuring regeneration,
verifies authoritative inventory/equipment packets, and uses the previously
successful nearby spawn location. Per-attempt target-VID diagnostics distinguish
NPC damage from damage received by the player. No canonical item rows are
inserted, deleted or altered directly through SQL for this setup.
Independent review also found the concrete attack-loop defect: `/weaken` sets
HP to exactly 10, and calling it before every hit restores damage smaller than
10. The final flow calls it once before the ordinary melee loop. Earlier default
zero damage/death proof fields were not evidence of zero observed packets:
their assignment followed the combined wait that timed out. The final loop
records target-VID damage on every attempt and fails explicitly after twelve.
The fifth attempt proved regeneration but exposed consumed setup packets:
the preceding height probe had discarded the initial inventory/equipment
frames. A shared client cache now preserves those 225/231 frames for the timer
reader, which also waits for a ready equipment projection. No item was granted
in that failed attempt. The corrected combined flow is verified separately.

The final `live6` flow passed. The two positive player HP changes are measured
after a `/state` TCP ordering barrier; equipment setup follows them so stat
recalculation cannot count as recovery. The selected NPC is created at a known
nearby point with `/mob_ld`, weakened once, and killed through normal movement
and attack packets. Both clients confirm that same VID's death and removal.
The observer's decoded DEAD-to-DELETE gap is 0.0084 ms: these notifications are
effectively coalesced at the client, not evidence of a sub-tick server timer.
Native tests directly verify the one-pulse and one-second death deadlines and
three-second stun expiration. No separate live Unity stun scenario was played;
the GM `/stun` affect would exercise a different timer path.

The normally granted fixture sword (category 1, local 58, refinement 9) is
unequipped through the production client item-move RPC and remains in the
dedicated actor's inventory in the owned SQL clone. This intentional fixture
item is not an assertion that the entire clone was restored to a byte-identical
database. HP/Z restoration occurs after controlled server shutdown/cache flush;
it is not a transaction spanning an arbitrary crashed run.

## Scope and remaining work

No gameplay packet, codec, handler, SQL schema or content format changes. The
Unity change is confined to its editor integration validator, delivered as
[a portable patch](../patches/unity_character_timers_2026-12-02.patch).
The active Unity workspace remains on `/main`; the primary server workspace
remains on `main` with its pending changes preserved. Validation uses an owned
package and SQL clone; normal local servers and the VPS are not deployed.

The native fixtures use controlled external service leaves. The horse fixture
tests the shared production timeout helper and lifecycle integration rather than
the complete `MountSystem.cpp` summon path. Full content progression, rendered
client behavior, crowd combat and VPS capacity remain outside this checkpoint.
The generic engine still schedules affect/damage, fishing, save/session, quest,
pet/horse and other timers. It is not retired by removing these three slots.
Broader content/multiplayer acceptance remains a gate before dynamic zones,
CH consolidation or parallel world mutation.
