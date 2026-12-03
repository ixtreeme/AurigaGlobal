# Dungeon tickets on interrupted entry

The original Catacomb entrance reproduced the loss. A Unity client in lobby
219 accepted the entrance quest from NPC 20367 and disconnected immediately
after receiving the warp, before connecting to private map 2160000. After
relogin the player was back in the lobby. SQL and the client's inventory
both showed that the alternate ticket and three Catacomb quest items were
gone. The primary ticket remained in the bag.

## Entry and recovery

The source server reserves each participant's existing ticket and binds
that reservation to the private run before sending the warp. A successful
server-side placement in that run authorizes settlement for that player.
The inventory debit and the terminal reservation result share a transaction.
Retrying the result cannot debit the same reservation twice. Entry effects,
including the player's cooldown and quest-item cleanup, wait for settlement.
This applies to the shared native and Lua ticket entry paths.

A reconnect can finish entry if the original run still exists and admits the
player. If the run disappears, the server releases the original reservation
and sends the player to the saved public exit. The recovery decision remains
available across another disconnect during that return. Each member of a
party settles independently. A same-connection warp acknowledgement also
checks the original reservation because the client packet does not contain
the instance generation. During a public redirect, the old character's
login quest waits for public placement so it cannot overwrite the saved exit.

## Deployment

Drain the old GameServer processes, apply the
[item schema migration](../../db/migrations/item_instance/060_dungeon_entry_destination.sql)
and start all cores on the new binary. Old and new processes should not
handle admissions against the same database at the same time. Existing
pending reservations without a destination are released during login.
Historical debits lack evidence of arrival, so the migration leaves them
untouched.

## Verification

The isolated regression uses the original Catacomb content, dedicated test
accounts and a MariaDB clone. The Unity probe uses the production admission
packets. The [Editor patch](../patches/unity_dungeon_ticket_recovery_2026-12-03.patch)
contains the repeatable client checks. The native and SQL evidence is under
`E:/AurigaBuilds/dungeon-ticket-arrival-20261203`. The client run, SQL
snapshots and process shutdown records are under
`E:/AurigaBuilds/dungeon-ticket-reconnect-20261203`.

The final GameServer binary had SHA-256
`a6c1827fac19154a51071a82d3d090833106fe4867a182ca3a9f8609d8dd7dae`.
Unity Editor 6000.3.27f1 ran the following live cases.

| Case | Observed result |
|---|---|
| Two players, one disconnects on the warp packet | The member who reached the instance spent one ticket. The disconnected leader kept the original alternate ticket and all three quest items. |
| Restart destroys the private instance | The leader followed the public redirect after a 1.5-second delay and arrived at the saved exit on map 219 (550300, 1428100). The original item IDs, counts, revisions and inventory cells matched the snapshot before recovery. |
| The leader retries and reconnects again | Successful entry spent precisely one alternate ticket and removed the three Catacomb quest items. Another login caused no further debit. The primary ticket and unrelated control item remained. |
| Warp acknowledged on the original connection | A separate player sent the normal warp acknowledgement over the original TLS stream. The client confirmed private placement and exactly one ticket debit. |

To run the client probe, invoke
`Metin2.Editor.Metin2SocialLiveValidator.RunTicketRecoveryFromCommandLine`
with `AURIGA_TICKET_FIXTURE` pointing to the local test accounts and
`AURIGA_TICKET_PHASE` selecting `mixed`, `recover`, `retry`,
`relogin` or `ack`. Restart the isolated cores between `mixed` and
`recover`. The `drop` phase reproduces the single-client interruption.

All 16 selected CTest regressions passed, including quest runtime and reload,
warp routing, ECS placement, dungeon lifecycle and dungeon UI. The dungeon
lifecycle executable passed 784 checks, including acknowledgement against a
reused private map index. The ticket-domain executable passed 51 checks and
the full item persistence suite passed 4,078 against MariaDB. A separate
forced-error SQL run verified rollback, stale sessions and replay after
commit.

The item worker passed 135 general checks and 337 checks with the dungeon
catalog, including eight participants. The Rune ticket stack stayed at
three while reserved, dropped to two on admission and stayed at two after
replay and relogin. All 23 configured ticket references resolved in the
catalog. These logs are under `E:/AurigaBuilds/dungeon-ticket-flow-20261203`.
