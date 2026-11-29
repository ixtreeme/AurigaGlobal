# Razi SQL: natív tárgyértékek és pontos bónuszok

A 2026. november 29-én átadott `item_attr.sql` módosításai bekerültek a helyi natív katalógusba. Az SQL-t offline adatként olvastuk; a régi protótáblákat és külső adatbázist nem módosítottuk.

## Eredmény

- 11 022 forrásdefiníció vizsgálata; 1148 meglévő natív definíció frissítése.
- 37 új tárgy: 12 kapcsolható gyógynövénylé és 25 képességkönyv. Két korábban ikonhiány miatt kimaradt királyi kosztüm pótlása, meglévő királyi ikonokkal és a saját 40019-es modelljeikkel.
- 7216 natív definíció; mind a 7177 korábban kiadott natív azonosító megmaradt.
- 20 új, külön tárgycsaládok közötti fejlesztési kapcsolat, az SQL költségével és esélyével.
- 11 bónuszprofil frissítése, beleértve a kosztümöket és az új „Összes alapérték” bónuszt. A korábban tárolt bónuszok engedélyezése nulla új sorsolási súllyal megmaradt.
- 1616 forrásállapot bónuszai, árai és szintkövetelményei, valamint 360 fegyverállapot támadóértékei egyeztek az SQL-lel. 409 állapot tartalmaz pontos tizedes bónuszt.

A felhasználó döntése szerint az értékeket nem kerekítettük a korábbi felbontásra. A régi bónuszazonosítók változatlanok; 32 pontos változat és az új összértékbónusz került melléjük. A szerver a tulajdonságokat a számítás során összeadja, a Unity pedig az új GC231 v7 csomagból megkapja a pontos statisztikákat. A korábbi v1–v6 dekódolása megmaradt. A végső HP/SP erőforrások továbbra is egész értékűek.

A duplán szereplő Ájulás és Sivatagi erő sorokból a felhasználó által kiválasztott első, módosított sorok maradtak aktívak. A választás hashhez kötve szerepel a `config/item_combat/razi_source_revision.json` fájlban. A négykasztos szerverben használhatatlan farkasember-bónuszok külön inaktív bejegyzések; a passzív küldetéstárgyak nem kaptak felszerelésbónuszt.

A 25 új könyv natív tárgyként látható, használata kifejezetten lezárt a külön képességrendszer bekötéséig. A könyvfogyasztás és a külön képességállapot közös tranzakciójának előkészítése elkészült, és izolált SQL-teszten átment; az új képességeket nem aktiváltuk a helyi játékban.

A mezőszintű ellenőrzés a Sahira szőnyeg korábban kihagyott repülési jelölését is javította. A fordító az ismeretlenül megváltozott működési mezőknél most hibával leáll, további értékeket nem hagyhat ki csendben. A végleges katalógus tiszta újrafordítása ugyanazt a hasht adta.

## Ellenőrzések

- Natív GameServer és segédeszközök fordítása MSVC Release módban.
- 4046 izolált MariaDB ellenőrzés: fogyasztás, mentés, visszagörgetés, újratöltés és ismételt kérés; az új képességkönyv tranzakciójával is.
- Teljes jelölt katalógus betöltése új, saját ideiglenes MariaDB-be, majd natív visszaolvasása: 7216 tárgy, egyező hash.
- A valós helyi SQL-mentésen végigpróbált regiszterfrissítés, drop-verzióváltás és az összes tulajdonos natív ellenőrzése.
- Natív felszerelés-, Wiki-metaadat-, pontos bónusz- és csomagtesztek; 200 000 felszerelési/levételi művelet a meglévő pontossági integrációs tesztben.
- Unity 6000.3.27f1 fordítás és felszerelésvalidátor, a közös natív tesztcsomagokkal, 7,334 alapértékkel és 127,2 sebességgel.
- 19 élő Unity/TLS ellenőrzés: tényleges +10-es fegyver felvétele pontosan +27,2 sebességgel, levétele, új lé be- és kikapcsolása, időmegőrzése; lezárt könyv elutasítása fogyás nélkül; kilépés és új belépés.
- További 6 élő ellenőrzés: a Sahira repülési jelölése megérkezik Unitybe; a szőnyeg felidézhető, meglovagolható, leszállás után eltehető. A GC231 v7 társállapotot is dekódoltuk. A repülés fizikai mozgását külön nem mértük.
- Élő Wiki: 27,2 sebesség és 1,667% kritikus bónusz valódi natív metaadatból; asztali és mobilméretű nézet. Hat korábban javított tárgycsalád fejlesztési szintjeinek ellenőrzése is sikeres.

A Python SQL-olvasó, precíz értékkonverzió és mezőlefedettség 9 tesztje, a korábbi felszerelés-konverter 7 tesztje és a fejlesztési családok 11 tesztje sikeres. A régi `FullCatalogConversionTests` nem fut végig: a már korábban eltávolított `ItemSystem_LegacyBridge.cpp` és más régi források fájlhivatkozása megmaradt benne. A most használt új fordító és a teljes, natívan visszaolvasott jelölt katalógus nem függ ezektől a fájloktól.

A mobilnézet ellenőrzése Unityben renderelt 2340×1080-as nézet és biztonsági terület használatával történt, nem fizikai telefonon. A kritikus találatok hosszú statisztikai mintavételét és mind a 12 lé külön élő használatát nem futtattuk; a pontos kritikus esélyküszöb natív tesztben, az összes forrásbónusz adatellenőrzésben szerepelt.

## Helyi átállítás és megőrzés

Az eredeti 242 tárolt tárgy bájtjai az átállítás és a teljes élő próba után is változatlanok. A teszt külön, korábban üres QA-karaktert használt; csak ott került be öt próbapéldány. A karakter ideiglenes 120-as szintjét a próba után 60-ra visszaállítottuk, a szervercache újraindításával.

Mind a 183 élő drop-csoport, 9031 drop-sor és 119 ládajutalom megmaradt. Az első átállítást a régi drop-verziózár megállította; a teljes automatikus visszaállítás sikerült. A javított, leállított szerveren végzett átvezetést előbb a valódi mentés külön adatbázisba állított példányán ellenőriztük. A korábbi jutalomkiadásokat nem írtuk át: az új katalógus új kiadási hivatkozást kapott.

- Katalógus: `9717f1de86af9f06b0deda84f23f1ea923070e3278e3cbbefa735367d4ad4a91`.
- Futó GameServer: `2f06f99a93dbd018f7735ade87b1c7beb77718394f0fb874eed808f1f88c4643`.
- A repülési jelölés külön adatmentése: `C:/Users/ixtre/AppData/Local/Temp/AurigaRaziFlightFix-20261129`.
- Mentés: `C:/Users/ixtre/AppData/Local/Temp/AurigaRaziInstallFinal-20261129`.
- Bizonyítékok: `build/razi-item-import-20261129` és a jelentés melletti `.evidence.json`.
- A helyi CH1 és CH99 szolgáltatásai ismét figyelnek. Az új fordítás a korábban telepített, Lua kazamatákkal kompatibilis forráspéldányra épült; a külön folyamatban lévő kazamataátállítás nem került ebbe a helyi kiadásba.

A forrásértékek verziózott áttekintése a `config/item_combat/razi_definition_patch.json`. Az offline fordító a `SRC/Tools/ItemCatalogBuilder/update_legacy_definitions.py`; bemenete a dump, a korábbi forráspont, a kiadott kulcsok listája és a mentett natív katalógus. Natív ellenőrzés nélkül nem ad ki jelölt katalógust. A korábbi +10–+13 szintjavítás hashhez kötött forrásváltozatai is megmaradtak.

![Pontos kritikus bónusz](2026-11-29_razi_images/wiki-razi-critical.png)

![Sebesség mobilméretű nézetben](2026-11-29_razi_images/wiki-razi-speed-phone.png)
