# GM item spawner in Unity

Open **GM tárgyak**, press **Ctrl+Shift+I**, or enter **/gmitems** in game.
The launcher appears only after the server confirms the same privilege required
by `/item`: `GM_HIGH_WIZARD` or higher. Test-server mode does not bypass this check.

The searchable, categorized list comes from the active SQL-backed typed catalog.
Items use their category/local key; no legacy item-number lookup is introduced.
Icons resolve through the existing Unity artwork catalog. A missing artwork entry
has a visible placeholder. The list is paginated, with ten rendered rows at a time.

Choose a quantity and an available refinement level. The bonus and socket tabs
initially preserve normal issuance defaults. Explicit custom settings support:

- Up to five normal, two rare and one extra bonus slot, according to the item's
  attribute profile. Values come from the published catalog choices.
- Three weapon/body-armor stone sockets: closed, normal/gold empty, broken, or
  a compatible stone with its available refinement level.
- Accessory socket capacity and active grade, starting with the profile's full
  charge duration. The equipped-item clock remains authoritative.

Custom instance settings apply to non-stackable equipment. Unsupported settings,
duplicate/conflicting bonuses or stone groups, retired items, unavailable levels
and insufficient inventory space are rejected by the server. Quantity is bounded
to 10,000 and the ordinary inventory transaction limits still apply.

## Runtime and protocol

`/gm_items 1 <operation> <request-id> ...` uses the existing sequenced, reliable
chat transport. The server responds with a bounded `CHAT_TYPE_COMMAND` envelope:
`gm_items <JSON>`, including protocol version, request ID, operation and status.
Catalog pages contain at most 64 items; the JSON response is limited to 60 KB.
Profile and grant requests include the catalog revision. Reload after a catalog
change before issuing another item.

All operations check the actual GM level on the server. The game thread builds
the grant using the existing item store; the SQL writer atomically saves item
identities, attributes, sockets, placement and receipt. Customized grants have a
distinct validated outcome. Uncustomized grants retain their existing behavior.

The UI locks issuance while a write is pending. A repeated request ID returns
the existing session result without another grant. It never automatically retries
a grant after a timeout; a pending outcome remains locked until a final reply or
the next login. Store callbacks are bound to the original character login token.
Catalog and authorization state are cleared on logout.

Both the Unity code and the updated GameServer are required. The server change
does not require a database migration. It is not enabled by updating Unity alone.

## Refinement families

The catalog response carries the same recipe-based family key as the Wiki.
Unity displays one row per family and resolves the chosen level to its actual
native ItemKey before requesting customization metadata or issuing a grant.
This includes the reviewed legacy x10-x13 exact states: Zodiac Necklace appears
once with +0 through +13. Names alone never join definitions. Existing native
keys, stats, database rows and stored item instances remain unchanged.

Changing to a different native state clears the previous customization and
waits for that state's authoritative profile. A stale profile cannot enable
issuance. The extra family fields are optional for older clients/servers;
commands still address an exact native key and native level.

## Validation entry points

Unity menus: **Metin2 → Nexoria → Validate GM item spawner**. The offline validator
checks UI controls, codec bounds, paging, icons, chosen options, pending-result
locking and session reset, and captures desktop/720p layouts.

`Metin2GmItemSpawnerLiveValidator` accepts an explicit localhost-only fixture
request in `Temp/gm-item-spawner-live-request.json`. It uses real Unity TLS
sessions and a dedicated GM/player pair on isolated test ports. It checks SQL
issuance, inventory synchronization, duplicate suppression, relog persistence
and refusal of an ordinary player's forged request. It does not change the
saved client connection profile or the open scene.

Verified on 2026-12-05 with MSVC 14.51 and Unity 6000.3.27f1:
GameServer/Database builds; unchanged ordinary issuance across 10,207 catalog
item/level states; custom attributes, stone/accessory sockets and twelve negative
domain checks; Unity compilation and offline UI checks; live Unity Editor TLS
sessions loading 6,213 grantable entries, issuing three configured weapons,
rejecting a duplicate and an ordinary player's forged request, and preserving
the issued state after relog. That isolated live test used the real UI and
transport in the Editor without rendering the gameplay scene. Its temporary
server and accounts were removed from service after testing.

The refinement-family follow-up also passed the MSVC GameServer build, the
FreeBSD VPS build and Unity compilation/offline checks. A native check against
the actual 7,216-definition SQL catalog resolved and built grants for all fourteen
Zodiac Necklace levels without changing any native state. The offline checks
cover unrelated same-name definitions, native-variant key search, level-specific
profiles and rejection of stale profiles.

After deployment and restart of CH1 and shared CH99, the rendered Unity Play Mode
flow logged Szabika into the VPS, displayed one Zodiac Necklace family with
+0 through +13, and obtained the correct native profiles for +10 through +13
(3:14 through 3:17). Window bounds, control hit testing and the launcher position
passed. A manual UI grant of one +13 necklace succeeded; the actual inventory
and item details showed Zodiac Necklace +13. Relog persistence of this specific
new +13 instance was not repeated. The active local SQL catalog hash remained
unchanged. Validation artifacts are outside the source/package tree under
`E:/AurigaBuilds/gm-refinement-families-20261205`.
