# Wiki tárgyrács, szintenkénti adatlap és tooltip

Szerver Git `main`, Unity UVCS `/main` **cs243**, Unity 6.3 `6000.3.27f1`.

A felszerelések nagy, beágyazott fejlesztési táblázatai helyett ugyanazt a
kompakt ikonos rácsot használjuk, mint a kosztümöknél. Egy tárgycsalád egy
cellát kap. A böngészés nem indít tárgyanként receptlekérést; a csempék
képkockánként korlátozott csoportokban épülnek fel.

Kattintásra vagy koppintásra külön adatlap nyílik. A +0…+9 gombok elférnek
egy sorban; hosszabb szintsor vízszintesen húzható. Tulajdonságok, fejlesztés
és beszerzés külön fülön található, függőlegesen görgethető tartalommal.
Szintváltáskor a hozzá tartozó natív kulcs statisztikái, szintkövetelménye,
receptjei, előnézete és forrásai jelennek meg. Bezáráskor a korábbi lista,
kasztszűrő és görgetési hely megmarad. Érintéshez nem szükséges tooltip.

## Natív tárgycsaládok és protokoll

A katalógusban a hagyományos, egy natív kulcson belüli szintek mellett
külön natív kulcsokon tárolt `ExactState` definíciók is vannak. Ezeket a
szerver a tényleges +N → +(N+1) receptek egyértelmű kapcsolatai alapján
csoportosítja. A +0-ra visszalépő tárgyátalakítások és az elágazó vagy
többértelmű kapcsolatok nem vonódnak össze. Nincs név-, régi tárgyszám-
vagy ikonalapú csoportosítás; a meglévő definíciók nem változnak meg.

A katalógus CG/GC199 v2 minden sorhoz natív családkulcsot ad. A CG/GC205
v2 receptje a natív forráskulcsot is tartalmazza; a válasz végén az elérhető
szintek `{key, level, displayLevel}` listája és a kanonikus GC227
tárgymetadata-csomag található. A Wiki ugyanazzal a szerveroldali statisztika-
és bónuszfeloldással dolgozik, mint az inventory. A nem elérhető szintek
nem választhatók. A szerver továbbra is kiszolgálja a v1 kéréseket; az új
kliens teljes funkciójához az új szerver szükséges. SQL-migráció nem kell.

## Tooltip

A Wiki tooltip a kurzor közelében, képernyőből vászonra átszámított
koordinátákkal jelenik meg. A képernyő szélén átfordul és a safe area
határain belül marad. A Wiki teljes ablaka nem rögzíti a bal oldalához.
A hover tulajdonosa az adott cella; egy korábbi cella kilépési eseménye
nem tünteti el az új cella tooltipjét. Nincs időzített eltűnés. Kilépés,
a cella letiltása vagy az oldal bezárása felszabadítja a tooltipet.

## Lefuttatott ellenőrzések

- Friss GameServer-fordítás; `wiki_item_details`, `typed_inventory_wire`,
  `native_wiki_catalog_policy`, `item_foundation_boundary`: sikeres.
- A két Python protokollfejléc-teszt sikeres.
- A C++ és Unity közös GC205 v2 golden-csomaggal ellenőrzi a +9 feletti
  szinteket, kihagyott szinteket, szintenkénti követelményt és árat.
- Unity fordítás, Wiki-protokoll, megosztott tárgy-tooltip, Wiki-paritás,
  Nexoria UI- és mobilméretű olvashatósági ellenőrzés: sikeres.
- Hitelesített, elkülönített helyi C++ szerver: 6644 katalógusdefiníció;
  1443 külön tárolt szintváltozat a családja alatt jelenik meg.
- Tíz külön natív kulcsból álló valódi fegyvercsalád tíz szintje megnyitható;
  a normál fegyver +0…+9 adatai és a fejlesztési fül is működnek.
- A tooltip 7,2 másodpercnyi folyamatos hover közben látható marad, az
  egér kilépésekor eltűnik. A cellára kattintás ugyanazt a natív tárgyat nyitja.
- A láda 49, Beran-Setaou 95 zsákmánysora és a boss 3D előnézete megmaradt.
- A vizsgált 1296×900, 1280×720, 1920×1080 és 2340×1080 safe-area nézetek
  feliratellenőrzése nulla kis feliratot és nulla átfedést jelzett.

A lekérdezések az Editorból a külön helyi tesztvilághoz kapcsolódtak.
Standalone build és fizikai telefonos teszt nem futott. A felhasználó futó
`Server2-Local` folyamatait nem indítottuk újra; az új v2 kiszolgáló kódot
az elkülönített világban próbáltuk ki.

[Gépi bizonyíték](nexoria_wiki_item_sheet.evidence.json)
