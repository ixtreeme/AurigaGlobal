# A konvertált felszerelések fejlesztési szintjeinek javítása

2026-11-29. Szerver Git `main`; Unity `/main`, **cs245**, Editor **6000.3.27f1**.
A javított katalógus telepítve van a tényleges `Server2-Local` csomagba.

## Ok és javítás

Két korábbi konverter eltérően kezelte a hibás neveket. A korai családtervező
az egymásnak ellentmondó nevek miatt különválasztott egyes állapotokat, majd az
egyedül maradó, fel nem ismert szintet nullának vette. A teljes konverter a
belső nevet követte: több belső név +9-en maradt, miközben a fordítások és a
forrás fejlesztési kapcsolatai +10–+13-at vagy egy új +0–+9 sort mutattak.
A megőrzött korábbi megfeleltetések továbbvitték a hibás nullás szinteket.

**372 natív állapot szintje javult: 109 fegyver, 167 vért/sisak/pajzs/cipő,
96 ékszer. Közülük 233 hibásan +0-ként szerepelt.** A felhasználó döntése
szerint az x10–x13 jelölések +10–+13 szinteket jelentenek.

A tárgykulcsok megmaradtak. Az érintett, külön tárolt állapot új `ExactState`
profilt kapott a megfelelő szinten. A statisztikát, bónuszprofilt, árat és
szintkövetelményt változatlanul másoltuk át. A korábbi profilokat megtartottuk.
Ez tényleges natív szintkorrekció; a Wiki meglévő receptalapú csoportosítása
ezután magától egyesíti a szinteket a tárgycsalád alatt.

Az átvezetés 372 definíciós szabályt, 704 receptvégpontot, 165 vállpántdonor-
profilsort és 423 donor-bónuszkomponens szinthivatkozását érinti. A hét craft-
alapanyag-hivatkozás a forrásmanifestben és a telepített manifestben is javult.

A két offline konverter 620 hash-sel rögzített forrássorhoz ellenőrzött szintet
használ. Ha ezek egy későbbi dumpban módosulnak, új auditot kérnek a korábbi
kivétel vak alkalmazása helyett. A listában régi protóazonosítók csak offline
forrásazonosításra szerepelnek; új vnum-alapú futásidejű elágazás nem készült.

## Telepítés és megőrzés

A natív validátor által elfogadott katalógushash:
`66ce5e19e744bb776d47af4c4819c64ca5d2ad7e374540088a15ff65e7710083`.
A 7177 natív definíció kulcsa és száma megmaradt; a Wiki 6644 közzétett tárgyat
kap továbbra is. A korábbi, működő Wiki-javítókiadás GameServer binárisa maradt.

A csomag saját felügyelője leállította, majd az eredeti 1-es és 99-es csatornákat
indította újra. Előtte teljes `protos`/`player` SQL-mentés készült. A natív
tároló minden meglévő tulajdonost elfogadott az új katalógussal. **Egyetlen
tárolt tárgypéldány sem érintett** a szintkorrekciókban: mind a **242** sor
azonosítója, állapothash-e, kulcsa és szintje egyezett a telepítés előtt és után.

Az első indulási próbán az explicit indulási katalóguspin még a korábbi hash-t
várta. Ennek frissítése után a Database, LoginServer és mindhárom korábbi
GameServer újra `listening` állapotú lett. A mentés az eredeti beállítást is őrzi.

## Elvégzett ellenőrzések

- 11 audit-/javítóteszt, 53 korábbi megfeleltetési teszt, 7 felszerelésmigrációs
  teszt: sikeres. Mind a 620 ellenőrzött forrássor szintje egyezik mindkét
  konverterben. Módosult forráshash nem fogadhatja el a régi kivételt.
- A teljes javított katalógus natív validációja és mindkét craft-manifest
  validációja sikeres. Mind a 372 állapotnál külön összevetés igazolja a natív
  stat-, bónusz-, ár- és korlátozásadatok megőrzését.
- CTest: `wiki_item_details`, `typed_inventory_wire`, `native_wiki_catalog_policy`,
  `item_foundation_boundary`: mind a négy sikeres.
- Unity-fordítás és offline Wiki/tooltip/protokoll/felület validáció sikeres.
- Hitelesített próba az Editorból a ténylegesen futó helyi szerverrel: **51
  helyett 17** fülbevalócsalád, **53 helyett 39** vértcsalád a vizsgált listában.
  Zodiákus, Aqua, Lélekkristály és Kianit fülbevaló: 14 natív szint;
  Véres Zodiákus és Fagyos Aqua: 10 natív szint. Minden válasz egyező natív és
  megjelenített szinteket, továbbá a megfelelő kulcshoz tartozó statisztikát adta.
  A korábban is rejtett Kianit a meglévő tárgylink-folyamaton nyílt meg;
  a többi öt család a rácsból. A +13 chip kiválasztása is sikeres.
- Asztali és telefonméretű felületkép: nulla kis felirat és nulla átfedés.

A régi teljes `FullCatalogConversionTests` csomag nem teljesíthető a jelenlegi
forrásfán: már eltávolított runtime-forrásokat olvasna, például
`ItemSystem_LegacyBridge.cpp` és `ItemAttributeSystem.cpp`. Ez külön, a natív
átállás után megmaradt offline eszközfüggőség; a fenti célzott és élő tesztek
sikeresek. Standalone player, fizikai telefon és harci végigjátszás nem futott
ebben az adatjavításban.

## Későbbi SQL dump

A társ által módosított régi item-proto SQL dump feldolgozása későbbi feladat.
Most nem importáltunk új értékeket vagy új tárgyakat. A későbbi összevetéshez
**5456** meglévő felszerelés-forrássor natív kulcsát és javított szintjét
archiváltuk a helyi csomagban:
`run/item-migration/20261129-refinement-level-repair/issued-equipment-mapping.json`.
A forrássorhash-ek megkülönböztetik a változott régi sorokat a változatlanoktól.
Az audit 6122 felszerelési forrássorból 5456-ot kapcsolt biztosan a jelenlegi
kiadáshoz; a további 666 sorhoz nem állít találgatott natív megfeleltetést.

A következő import először változáslistát készítsen: meglévő tárgy értékváltozása,
új tárgy, törölt/átnevezett sor, fejlesztési kapcsolat változása. A meglevő
natív kulcsot értékváltozás miatt nem szabad új kulccsal helyettesíteni.

[Soronkénti javítások](2026-11-29_refinement_levels.csv) ·
[Gépi ellenőrzési adatok](2026-11-29_refinement_levels.evidence.json)
