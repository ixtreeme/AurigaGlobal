# Elkülönített Nexoria listák — 2026-11-30

A szerverkezelő lista- és táblázatsorai különálló kártyafelületet kaptak. A váltakozó sávszínezés helyett minimum 56 képpontos sorok, 8 képpontos függőleges térköz, lekerekített szegély, oszlopelválasztók, teljes soros hover és erős cián kijelölés segíti az olvasást. A hosszabb, többsoros bejegyzések nagyobb magassága megmarad. A folyamatlistában az állapot külön jelvényen látható, a lista legalább négy sor számára kap helyet.

A közös megjelenítés a táblázatokra, fa- és egyszerű listákra is érvényes: folyamatok, katalógus, dropok és ládatartalmak, fájlböngésző, beállítási kategóriák, csatornaablak, mentések, függő módosítások, jutalomcsoportok és névkereső találatok. Az oldalsáv saját rajzolója szintén külön keretet és térközt kapott.

A megjelenítés az eredeti Qt delegate-eket használja tovább a szerkesztéshez, ikonokhoz és adatátadáshoz. A modellek, kiválasztott tárgyazonosítók, mentési és közzétételi műveletek változatlanok. Külön ellenőrzés védi az Enter/Escape működését, az egyszeri commitot, a delegate eredeti tulajdonosát, a logikai adattípusokat, az oszlopspecifikus szerkesztőket, a többes kijelölést, a jelölőnégyzeteket, valamint a kereső kiválasztott tárgykulcsát.

## Ellenőrzések

**209 sikeres eset, 3 kihagyott eset** a kiválasztott 12 tesztcsomagban. Ide tartozik 8 új Qt viselkedési teszt, a névkereső, a navigáció, az áttekintés, a csatornák, a mentések, a hibajelentések, a távoli eszközök, a függő módosítások és a jutalomszerkesztők ellenőrzése. A jutalmak drag-and-drop tesztjei is sikeresek. A kihagyások a meglévő, külső környezetet igénylő tesztekből származnak. A forráseditor korábban jelzett API-index tesztje nem része ennek a körnek.

19 Qt nézet renderelése készült 1440×1000 és 1024×768 méretben, továbbá csatorna-, mobdrop- és ládaszerkesztő ablakok. A végső render naplójában nincs Qt callback-kivétel. A csomagolt natív tárgykezelő segédprogramok indulási próbája sikeres.

Windows alatt ellenőrizve: folyamatkártyák és állapotjelvények, görgetés, sor kijelölése és a hozzá tartozó vezérlőgombok állapota, teljes katalógusbetöltés ikonokkal, hierarchikus fájlböngésző. A 7216 tárgytípusból 6271 aktív. A telepített natív eszköz read-only olvasása változatlan katalógus-hash értéket igazolt: `64ceb5703089a6ef6e004fe9fab97fd7ba9c00f10aecbf7bc5045829725ee02d`.

Nem történt szerverindítás/-leállítás, konfigurációmentés vagy játékadatbázis-írás. Unity- és játékmenet-változtatás nem készült.

## Telepítés és képek

Program: `D:/AurigaGlobal/Server2-Local/manager/AurigaServerManager.exe`. SHA-256: `4aa42c4405da4b027e01141fa4ba41227ffd0dda8e5462fdb35c17b6bdbf5aad`.

Az előző program megőrizve: `C:/Users/ixtre/AppData/Local/Temp/AurigaNexoriaRows-20261130/manager-before-separated-rows`. A csomag archivált main forrásból és a négy érintett felületi modulból épült; más feladat függő módosításai nem kerültek bele. Az offline Lua API-index csak a csomagolási másolatban generálódott újra.

[Folyamatok közelről](2026-11-30_separated_rows/process-cards.png) · [Tárgykártyák](2026-11-30_separated_rows/items.png) · [Fájlok](2026-11-30_separated_rows/files.png) · [Csatornák](2026-11-30_separated_rows/channels-dialog.png) · [Dropok](2026-11-30_separated_rows/drop-cards.png) · [Kisebb ablak](2026-11-30_separated_rows/pending-small.png) · [Gépi bizonyíték](2026-11-30_separated_rows/evidence.json)
