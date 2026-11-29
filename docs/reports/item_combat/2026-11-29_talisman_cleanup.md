# Hat talizmán-alapcsempe és a használhatatlan változatok kivezetése

A Wiki korábbi 165 kártyája helyett hat alapcsempét jelenít meg. A szintválasztóban csak a jelenlegi SQL fejlesztési láncából ténylegesen elérhető állapotok maradnak. A módosítás telepítve van a `Server2-Local` helyi szerverre; a CH1 és CH99 szolgáltatások újra futnak.

| Típus | Natív alapkulcs | Megmaradó szintek |
|---|---|---|
| PvM Talizmán | C2:491 | +0–+80 |
| Jég talizmán | C2:612 | +0–+30 |
| Föld talizmán | C2:783 | +0–+30 |
| Sötét talizmán | C2:954 | +0–+30 |
| Szél talizmán | C2:1125 | +0–+30 |
| PvP Talizmán | C2:1296 | +0–+79 |

A PvP +79 utáni 7099-es recept hiányzik a forrásból. Új receptet nem találtunk ki. A hat típus összesen 285 elérhető szintállapotot tart meg, az eredeti értékekkel.

## Adatváltozás

- 920, a +0-ból el nem érhető natív definíció `retired` állapotba került, ezért az aktív játékból és Wikiből kikerült.
- 921 szintállapotnál a rendelkezésre állás és megszerezhetőség tiltott. Az egy további állapot a megmaradó PvP-alapkulcs +80-as szintje.
- 761 használhatatlan fejlesztési receptet és ezek 3044 alapanyag-sorát eltávolítottuk.
- Mind a 7216 tartós natív tárgyazonosító, a kiosztási számlálók, a profilok, a szintenkénti tulajdonságok és bónuszok megmaradtak. A kivezetett azonosítók nem oszthatók ki más tárgynak.
- A meglévő példányokhoz, jutalmakhoz és zsákmányhoz nem kellett átalakítás: a kivezetendő állapotokra nem volt élő példány- vagy jutalomhivatkozás.

A teljes, ellenőrzött azonosítólista a `config/item_combat/talisman_retirement.json`. A `retire_unreachable_talismans.py` csak offline katalógusjelöltet készít; nem kapcsolódik adatbázishoz. A SQL-importáló ezt a szabályt is alkalmazza, így egy újrafordítás nem aktiválja vissza a kivezetett állapotokat. Ha a forrás tényleges fejlesztési plafonja változik, az import külön felülvizsgálatot kér.

## Ellenőrzés

- Nyolc célzott kivezetési teszt és kilenc SQL-definícióimport-teszt sikeres.
- Natív `CatalogEditorTool`: a jelölt érvényes; a telepített katalógus minden táblája megegyezik a jelölttel.
- Natív `WikiItemDetailsTests`: sikeres, beleértve a szinteket, alapértékeket, bónuszokat, árakat és a csomagkódolást.
- Teljes helyi adatbázismentésből elkülönített MariaDB-próba: valamennyi tulajdonos tárgykészlete betölthető. A tiltott magas kulcs és a PvP +80 kiosztását a natív művelet elutasította; a hat megmaradó plafon kiosztása sikeres volt. Ezek a próbakiosztások csak az elkülönített adatbázisban történtek.
- Telepítés előtt és után a 247 mentett példány állapotlenyomata azonos. A 9031 élő szörnyzsákmány-bejegyzés és a 119 ládajutalom-sor változatlan.
- Unity 6000.3.27f1 fordítás és `wiki-offline` validátor sikeres.
- Unity `wiki-loading-live`, valódi helyi szerverkapcsolattal: hat katalógusbejegyzés és hat csempe; a kivezetett kulcsok hiányoznak; a hat részletablak szintlistái pontosan a fenti tartományok; minden plafon kiválasztható; bezárás után visszaáll a hatcsempés rács.
- Unity renderelt képek: 1296×900 asztali és 2340×1080 mobilos képarány, biztonságos képernyőterülettel. A képeket megtekintettük. Fizikai telefonon és tényleges játékmeneti fejlesztési művelettel most nem teszteltünk.

Katalógus a módosítás előtt: `9717f1de86af9f06b0deda84f23f1ea923070e3278e3cbbefa735367d4ad4a91`.

Telepített katalógus: `64ceb5703089a6ef6e004fe9fab97fd7ba9c00f10aecbf7bc5045829725ee02d`.

A leállított helyi szerver teljes `protos` és `player` mentése, valamint a korábbi szerverkonfiguráció: `C:/Users/ixtre/AppData/Local/Temp/AurigaTalismanCleanup-20261129`. A mentés és a hitelesítő adatokat tartalmazó fájlok nem kerülnek verziókezelésbe.

Gépi bizonyíték: [talisman_cleanup.evidence.json](2026-11-29_talisman_cleanup.evidence.json). Részletes helyi futási kimenetek: `build/talisman-cleanup-20261129`.

![Hat talizmán-alapcsempe](images/2026-11-29_talismans_desktop.png)

![Mobilos képarány](images/2026-11-29_talismans_phone.png)

![A Sötét talizmán megtartott legmagasabb szintje](images/2026-11-29_talisman_dark_cap.png)
