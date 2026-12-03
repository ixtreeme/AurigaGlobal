# Lua-kazamaták átállítása C++ vezérlésre

## Megvalósítás

A 15 aktív dungeonforrás 201 eseménycsoportja, az alternatív eseményeket külön számolva 224 kezelő, közvetlenül fordított C++ vezérlőként készült el. A meglévő kilenc natív kazamata működése megmarad; a nem aktivált Lost Castle külön állapotát ez a migráció nem módosítja.

| Kazamata | Alaptérkép |
|---|---:|
| Catacombe | 216 |
| Christmas 1 | 26 |
| Christmas 2 | 25 |
| Devil Tower | 66 |
| Dragon Lair / Beran-Setaou | 208 |
| Spider Dungeon | 217 |
| Enchanted Forest | 210 |
| Meley | 212 |
| Monkey Tower | 367 |
| Nemere | 352 |
| Owl | 18 |
| Razador | 351 |
| Slime | 27 |
| Ochao Temple | 209 |
| Underwater | 67 |

A kiszolgáló nem értelmez dungeon-Lua-t és nem futtat Lua bájtkódot ezekhez a kezelőkhöz. A feltételek, ciklusok és állapotváltozások C++ függvények; a párbeszédek és az aszinkron tartós tárgyműveletek C++ coroutine-okat használnak. A fordított kód `dungeon/native/Programs.generated.cpp`; a világkapcsolat `Runtime.cpp`, a közös natív értékek és a coroutine-élettartam `Program.hpp/.cpp`.

Az egyszeri átvezetés ellenőrizhető, szigorú offline eszköze `SRC/Tools/DungeonMigration/compile_dungeons.py`. Ismeretlen szintaxis vagy natív művelet esetén hibával megáll. A régi fájlok ellenőrzött referenciaforrásként megmaradnak. Nem kapnak Lua-eseménykezelőt a futó szerverben.

A `native_dungeons.json` tartalmazza a katalógust, a meglévő lokalizált szövegeket és az ellenőrzött referenciaforrások azonosságát. Aktív dungeonforrás mellett a hozzá illő konfiguráció kötelező. Az új csomag előkészítése automatikusan elkészíti; a bináris és az adatok együtt telepítendők, leállított szerverre. A dungeonvezérlők vagy a natív konfiguráció módosításához újraindítás kell.

A betöltés kizárja a 15 forrást a Lua `quest_list` eseményregisztrációjából. Ismeretlen vagy megváltoztatott dungeonforrásnál az átállás hibával megáll, a saját forrás felülírása nélkül. A megmaradó Lua-küldetésekkel azonos dungeonazonosító külön ütközésellenőrzést kap.

A belépés a meglévő natív parti-foglalási és belépőlevonási folyamatot használja. A kulcsok konkrét tárgypéldányát és revízióját ellenőrzi; a fázis csak sikeres tartós írás után lép. A függő kulcsművelet alatt az ugyanazon példányt érintő kill-események és időzítők várakoznak. Elfogadott és már mentés alatt álló műveletnél a kapcsolat bontása sem hagyja el az utána következő példánymódosítást; az új bejelentkezésre nem kerül át régi párbeszéd.

A Unity új `Metin2NativeDungeonWindow` ablaka az eredeti választásokat jeleníti meg. A szerver UTF-8 szöveget továbbít darabolt parancsokban; a választ sessionhöz kötött egyszer használatos azonosító hitelesíti. Az ablak tiltja a dupla elküldést és a világba történő kattintást, a térképváltás pedig törli az előző párbeszédet. A kliens megjeleníti a címeket, jutalomszövegeket és választásokat; a régi dekorációs képeket elhagyja.

## Elvégzett automatizált ellenőrzések

- Teljes GameServer Release-fordítás MSVC-vel, a szerver `main` ágán.
- `NativeDungeonProgramTests`: 244 ellenőrzés; mind a 15 indulása, egyszeri előkészítés, ismételt bossölés, coroutine megszakítása, régi session és ismételt callback.
- `NativeDungeonParityTests`: 309 120 teszthelyzet az eredeti forrás független questparserével, Lua tesztorákulummal és azonos elkülönített világadapterrel. Emelet/fázis, elfogadás, elutasítás és sikertelen tárgyművelet szerepel. Ez a vezérlők viselkedésének összehasonlítása, nem 15 teljes játékmenet.
- `NativeDungeonCutoverTests`: az összes forrás kivonása, közönséges questek megőrzése, BOM/CRLF, duplikáció, hiányzó vagy eltérő forrás, rossz konfiguráció és inaktív dungeon.
- `ItemMissionTests`: 25 ellenőrzés.
- `DungeonLifecycleTests`: 225 ellenőrzés a meglévő natív dungeonokhoz.
- `LuaSourceTests`: a többi quest és a frissített, typed tárgyakat használó történeti dungeonorákulum sikeres.
- `NativeDungeonMigrationTests.py`: 6 teszt az offline fordítás teljességére, reprodukálhatóságára és a csomagkészítésre.
- Unity 6000.3.27f1: teljes scriptfordítás elkülönített forráspillanatképen, `Metin2NativeDungeonValidator`, 89 ellenőrzés. UTF-8 karakterhatárt átlépő darabolás, hibás/hiányos/ismételt keretek, méretkorlátok, valódi UI-gombok és a bootstrap valódi térképváltási takarítása.

## A klienspróbán javított térképi hibák

A Beran-Setaou térkép belépőjét a régi Nexoria önellenőrzésből mentve maradt, `nexoria_selftest_prop` azonosítójú objektum óriási ütközési doboza fedte. A csak erre az egy objektumra korlátozott javító az eredeti három fájlt mentette, majd eltávolította a tesztobjektumot a `Content.asset`, az `Authoring.unity` és a futásidejű prefab állományból. A fennmaradó három tartalomrekord JSON-reprezentációja változatlan; a prefab tartalomhash-e, darabszáma és befoglaló mérete frissült. A mentés és eredmény: `D:/Auriga-Unity6/SRC/AurigaUnity-20261103/Library/NativeDungeonMapRepair/20261127214751`. A felhasználó nyitott Metin2Client jelenetét a javító nem mentette. Ez a konkrét, korábbi térképi maradvány javítása; a Nexoria teljes önellenőrzési munkafolyamatának átalakítása nem része ennek a körnek.

A `Metin2InputController.TryPickGroundPoint` most kihagyja a nem magassági felületként jelölt térképi blokkoló dobozokat az egér célpontjának keresésekor. A falak mozgást tiltó ütközése továbbra is működik. A Unity validátor tényleges fizikai felületekkel ellenőrzi a padló kiválasztását, a valódi magassági felület elsőbbségét és az ütköző megmaradását. Az aktív kliensben a karakter egérrel el tudott jutni a belépőtől a metinkövekhez.

## Helyi klienspróba

Az elkülönített, 57820–57824 portokat használó másolaton a szerver naplózta: `NativeDungeon: 224 compiled handlers, 15 retired Lua sources`. A normál `Metin2Client` jelenet a rögzített 6000.3.27f1 Editor Play Mode-jában, 1920×1080-as 3D megjelenítéssel futott. A saját tesztkarakter a korábbi próbából megmaradt MD7f30ee7c / PID 28, 100-as harcos. A bejelentkezést a kizárólag saját localhost fiókot elfogadó Editor-segéd végezte, a mozgás, NPC-párbeszéd és harc a játék felületén történt.

Ténylegesen végrehajtva:

1. Az eredeti natív NPC-párbeszéd választásai, feltételek és belépés. A végső menet előtt 1 darab `10:895` typed kulcs volt, belépés után 0; a korábbi diagnosztikai menetek külön saját fixture-előkészítései nem a végső menet kulcsfogyásai. A normál cooldown-elutasítás külön is megjelent, újabb kulcslevonás nélkül.
2. A 2080000 privát térképre érkezés és egérrel mozgás a metinkövekhez. A négy 8031–8034 metinkő normál harcban megsemmisült, a kliens négy célpont-halálcsomagot rögzített. A boss ezt követően sebződött. A karakter meglevő öt képességpontját a játék felületén osztottuk el: Aura 4, Berserk 1; a képességek normál SP-költséggel működtek.
3. A prototípusok minden SQL-mezője egyezett az indulás előtt mentett öt sorral. A metinek alap HP-ja 250 000; Beran-Setaou 125-ös, alap HP-ja 3 000 000, sebzése 200–280, védelme 350. Az alapadatok ellenőrzése **nem bizonyítja a boss normál megölését**: a szervernaplóban 23:14:38.398-kor a tesztkaraktertől `/weaken` GM-parancs szerepel, majd 23:14:39.051-kor a 2493-as boss halála. A `do_weaken` a közeli NPC-k aktuális HP-ját 10-re állítja. Emiatt ez a bossölés és a 17:53-as eredmény nem fogadható el normál erősségű végigjátszásként. Az automatizált megfigyelő nem tartalmaz ilyen parancsküldést; a parancs eredetét ez az ellenőrzés nem állapítja meg.
4. A boss halála után a C++ befejezés egyszer lefutott, megjelent az eredményablak és a kilépő NPC. A ranglistában 1 teljesítés lett, az eredményablak 5 legyőzött ellenfelet és 0 játékoshalált mutatott. A végső megfigyelő összesen 1516 pozitív célpont-sebzéscsomagot és 5 célpont-halálcsomagot rögzített.
5. A zsákmány automatikusan jóváíródott: Yang 2000 → 3421, XP 680 → 6200, 47 új typed tárgypéldány. A +5520 XP a menet összes ellenfeléből származik, nem külön, fix C++ küldetésjutalom. Az eredményablak és a táska ugyanazt a Yang-egyenleget mutatta; az SQL-ben is megjelentek a tárgyak és az egyetlen ranglistateljesítés.
6. Az eredményablak Kilépés gombja elsőre átmeneti elutasítást adott, ismétlésre a normál lobbyba vitt. Az első elutasítás okát ez a menet nem különítette el; tartós kilépési hibát az ismétlés nem mutatott.

A Play Mode leállítása és új munkamenet indítása után a normál karakterválasztóból újra beléptünk. A kliensben és SQL-ben is megmaradt a 3421 Yang és 6200 XP. Az összes tárgypéldány azonosítója, típusa, fejlesztése és darabszáma pontosan egyezett a kilépés utáni állapottal; a ranglista továbbra is egy teljesítést tartalmazott. A tartóssági összehasonlítás minden állítása sikeres: `build/native-dungeons/relog-verification.json`.

## Határok és átadás

A 15 átvitt dungeon mindegyikére lefutott a fordítás és a vezérlők összehasonlítása; 15 teljes, megjelenített játékmenet nem történt. A Beran-Setaou boss normál erősségű legyőzése a naplózott GM-beavatkozás miatt továbbra is ellenőrizendő. Többjátékos parti, önálló Windows Player és további platformok nem voltak tesztelve.

A felhasználó `D:/AurigaGlobal/Server2-Local` telepítése nem kapott új binárist vagy adatcsomagot. A kiszolgáló és a hozzá tartozó `native_dungeons.json` telepítése külön átállás, leállított szerverrel. A szerver forrása végig a Git `main` ágán maradt; commit és push nem történt.

A saját tesztszolgáltatásokat a folyamatkezelő leállította; az 57820–57824 portok mind szabadok. A próba során használt távoli kameramódot visszaállítottuk a korábbi közeli módra. A térkép megnyitásakor három korábban tiszta anyagfájlban kizárólag az automatikus `_MainTex`-hozzárendelés változott. Az egysoros eltérést újra ellenőriztük, a próbában keletkezett állapotot mentettük, majd kizárólag ezt a három fájlt állítottuk vissza a cs236 bájtjaival egyezően. A többi meglévő és közben keletkezett függő módosítást megőriztük; az inaktív Unity munkaterületekhez nem nyúltunk. A Unity tényleges munkaterületi állapota a végén is `/main`, cs236 volt.

## Bizonyítékok

- `build/native-dungeons/compiled-manifest.json`: mind a 15 C++-ra átvitt vezérlő.
- `build/native-dungeons/final-ctest.log`, `full-phase-parity.log`, `native-unity-result.json`: a végleges ellenőrzések eredménye.
- `build/native-dungeons/four-metins-complete.json`, `boss-unlocked.json`: a négy normál metincél és a bossfázis megfigyelése.
- `build/native-dungeons/boss-run-limitation.json`: a GM-parancs és a boss halálának időpontja.
- `build/native-dungeons/normal-prototypes-check.json`: mind az öt teljes prototípussor változatlan.
- `build/native-dungeons/reward-difference.json`, `native-after-exit.json`: tényleges zsákmány- és tartós adatok.
- `build/native-dungeons/relog-rendered.json`, `native-relog.json`, `relog-verification.json`: a visszabelépés utáni kliens, SQL és összehasonlítás.
- `build/native-dungeons/material-cleanup.json`, `service-cleanup.json`: kizárólag a saját automatikus anyagváltozások visszaállítása és a tesztfolyamatok leállítása.
