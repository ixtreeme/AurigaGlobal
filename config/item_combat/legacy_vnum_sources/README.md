# Régi vnum-alapú konverziós referenciaadatok

Ez a tíz JSON a helyi `Server2-Local/data` korábbi, vnum-alapú állományainak
változatlan tartalmát őrzi. Kizárólag offline összehasonlításhoz és konverzióhoz
használhatók; nem részei a futtatható szervercsomagnak.

- `blend.json`
- `cube.json`
- `dragon_soul_table.json`
- `fishing.json`
- `common_drop_item.json`
- `drop_item_group.json`
- `etc_drop_item.json`
- `mob_drop_item.json`
- `ori_to_new_table.json`
- `special_item_group.json`

A tárgy- és dropadatok aktuális forrása a típusos SQL-katalógus, amelyet a
szerverkezelő szerkeszt. Ezeknek a referenciafájloknak a módosítása nincs
hatással a futó játékra; nem szabad őket visszamásolni a szerver `data` mappájába.

A `manifest.json` fájlonként rögzíti az eredeti relatív útvonalat, méretet és
SHA-256 értéket. A csomagelőállító már nem generálja újra ezeket a JSON-okat,
és a hozzájuk tartozó régi TXT-bemeneteket sem igényli. Az önálló offline
konverterek megmaradnak a forrásban.

Például az offline konverter `--data` argumentumához e könyvtár adható meg:

```text
config/item_combat/legacy_vnum_sources
```

A `group.json`, `group_group.json`, `gaya.json` és `guild_renewal_levelup.json`
aktív világadatok; ezek továbbra is a szerver `data` mappájában maradnak.
