# Nexoria tárgy- és dropműhely — 2026-11-29

A Qt6 szerverkezelő tárgykatalógusa, tárgyszerkesztője, dropoldala és jutalomszerkesztő ablakai közös Nexoria megjelenést kaptak: sötétkék panelek, cián kijelölések, elkülönített műveleti és mentési területek, jól látható veszélyes és inaktív műveletek.

- A katalógusban teljes szélességű kereső, külön kategóriaszűrő és átméretezhető jobb oldali tárgyelőnézet található. A szerkesztés és másolás az előnézet mellett érhető el.
- A dropoknál külön fülön maradnak a mobdropok, ládatartalmak és tárgycsoportok. A szerkesztőkben elválik a forráslista, a beállítások, a tartalomtáblázat és a mentés. A táblázatos beviteli mezők között térköz van.
- A kapcsolódó párbeszédablakok öröklik a témát; a nagy szerkesztők Nexoria fejlécet kapnak. A tárgypróbapad is ugyanezt a palettát használja.
- A látható katalógus élő próbáján talált lassulás javítva: a táblázat az összes cella feltöltése után méretezi az oszlopokat. A 6271 aktív tárgy látható oldalon történő betöltése a Qt mérésben **0,939 másodperc** volt.

## Ellenőrzések

56 meglévő ellenőrzés sikeres: ServerManagerClarityTests 7, RewardEditorTests 25, RewardSplitTests 12, RewardGroupTests 12. A jutalomtesztek a natív CatalogEditorTool eszközt használják, valódi SQL-írás nélkül. Az utolsó katalógusmódosítás után a 7 felületi ellenőrzés ismét lefutott.

Valódi natív katalógusból renderelt elrendezések: 1500×980, 1280×800 és 1024×768. A Windows-csomag ellenőrzi a natív segédprogramok indulását és azok DLL-függőségeit.

A telepített Windows-alkalmazásban végigpróbálva: automatikus katalógusbetöltés, „méregkard” keresés (5 találat), kijelölés és ikon/név előnézet, tárgyszerkesztő megnyitása és visszalépés, a 183 mobdroptábla és 72 láda listája, „A fáraó köve” mobdropablak és „Beran-Setaou Ládája” tartalomablak megnyitása, majd Mégse, végül a tárgycsoportok elkülönített panelje. A próbák mentés és közzététel nélkül zajlottak. A végleges verzió a teljes katalógus betöltése után válaszképes maradt. A telepített natív eszközzel megismételt olvasás is változatlan katalógust igazolt.

A natív katalógus 7216 tárgytípust tartalmaz, ebből 6271 aktív. Az ellenőrzőösszeg az átalakítás során változatlan: `64ceb5703089a6ef6e004fe9fab97fd7ba9c00f10aecbf7bc5045829725ee02d`.

Ez a munka a szerverkezelő megjelenítését és a katalógus feltöltésének sebességét érinti; játékbeli csomagformátum, Unity-forrás vagy tárgyérték nem változott. Az élő adatbázisba mentés és a dropok közzététele nem része ennek a vizuális próbának.

## Helyi csomag

A frissített program: `D:/AurigaGlobal/Server2-Local/manager/AurigaServerManager.exe`. SHA-256: `a90e37fd503365da8c854834a9ec3beaa5a2277883a38c96b172781a7d3ba695`.

Az előző változat teljes másolata: `D:/AurigaGlobal/Server2-Local/manager-before-nexoria-20261129-233445`. A szerverkezelő újraindult; a játékszervert és az adatbázist nem indítottuk újra. A más feladathoz tartozó függő forrásmódosításokat megőriztük. A csomag archivált main forrásból és a kilenc felületi fájlból épült; az offline quest API index a csomagolási másolatban újragenerálódott, a munkapéldány indexe nem módosult.

## Képek és bizonyítékok

- [Tárgykatalógus](2026-11-29_manager_nexoria/catalog.png)
- [1024×768 elrendezés](2026-11-29_manager_nexoria/catalog-1024.png)
- [Mobdrop szerkesztő](2026-11-29_manager_nexoria/drop-editor.png)
- [Ládatartalom szerkesztő](2026-11-29_manager_nexoria/chest-editor.png)
- [Tárgycsoportok](2026-11-29_manager_nexoria/groups.png)
- [Gépi bizonyítékok](2026-11-29_manager_nexoria/evidence.json)
