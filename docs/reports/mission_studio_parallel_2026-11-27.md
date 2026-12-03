# Mission Studio – párhuzamos feladatok

A `main` ágon elkészült a **Párhuzamos feladatok** szerkesztőelem és a
hozzá tartozó **Összevárás** pont. A csoport a meglévő C++ `Parallel/All`
futási szabályára fordul; nincs új hálózati csomag vagy SQL-séma.

## Használat és működés

- A palettáról húzott párhuzamosító automatikusan létrehozza az összeváróját.
- 2–16 ág, ágonként több feladat, várakozás, feltétel vagy további csoport
  szerkeszthető. Minden ág a saját összevárójába érkezik.
- A közös folytatás csak az összes ág teljesítése után indul. A futási állapot
  az aktuális küldetéspéldányhoz tartozik, történeti feladatjelző nem helyettesíti.
- Kijelölt feladatok jobb kattintással párhuzamos csoportba rendezhetők;
  a művelet visszavonható. A csoport másolása a végpontokat és az ágakat is
  másolja, új azonosítókkal.
- Kijelöléskor a csoport és vezetékei kiemelést kapnak. A próbajáték minden
  aktív feladatot külön teljesítési gombbal mutat.
- Üres, keresztezett, idegen belépésű vagy megkerült összevárójú csoportból
  nem készül csomag; a hibalista az érintett csomópontra ugrik.

A párbeszéd, szövegdoboz és jutalom a párhuzamos csoporton kívül helyezhető
el. A jelenlegi játékbeli kérés küldetésazonosítót és választ ad meg; több
egyidejű párbeszéd vagy jutalom külön címzést igényelne. Ez a kör a kért,
egyszerre számolt feladatokat valósítja meg, az összes ág teljesítésére várva.

## Ellenőrzés

- **23 Python/Tk teszt sikeres**, köztük valódi szerkesztőműveletekkel a
  csoportosítás, ágbővítés, visszavonás és a több aktív feladat próbajátéka.
  A próbák kétágú, ágon belül több lépéses és egymásba ágyazott
  szerkezeteket, mentést/újranyitást, másolást és hibás bekötéseket is fednek.
- **8 korábbi Mission-csomagteszt sikeres**.
- A frissen, a jelenlegi szerverforrásból fordított `MissionStudioRuntimeTests`
  a Studióból csomagolt küldetést a produkciós csomagcodec és MissionRuntime
  segítségével futtatja: Fekete ork (`636`) ×5 és Démon király (`1091`) ×1,
  majd Uriel (`20011`) és egy 1000 Yangos jutalomművelet.
- Mindkét teljesítési sorrend, egy korai NPC-esemény figyelmen kívül hagyása,
  a 2/5 részhaladás checkpointkódolása és visszatöltése új sessionbe, az
  eseményismétlés, a közös folytatás és az egyszeri jutalomnyugta ellenőrzött.
  A program **49 ellenőrzést** végez, ebből 48 futási és egy eredményfájl-írási
  ellenőrzés. A futásból 14 kliensellenőrzési állapot készül.
- Az aktív Unity **6000.3.27f1** projektben az új Editor-validátor és a meglévő
  Mission-validátor lefutott. Az új ellenőrző **65 ellenőrzése sikeres**:
  egyszerre látszó célok, részszámlálók visszatöltés után, NPC- és jutalomkapu,
  valamint a kliensállapot ürítése. A legutóbbi forrásból a pinned Editor
  Roslyn fordítójával végzett teljes Editor-assembly fordítás kilépési kódja 0.
- A PyInstaller-kiadás és a benne található párhuzamosító/próbajáték modulok
  ellenőrzöttek. A teljes kiadás ZIP-be csomagolva átadható.

Az új Unity-fájlok kizárólag Editor-validátorok. A már folyamatban lévő
Unity runtime- és szerveroldali módosítások megmaradtak. A natív teszt nem
ad valódi Yangot adatbázisban: egy hiteles jutalomnyugta futási hatását
ellenőrzi. Élő GameServer–Unity harci/SQL-játékpróba ebben a körben nem futott;
az újrabelépéses vizsgálat a valódi checkpointkódolón és a Unity naplón futott.

A Unity workspace tényleges szelektora a `cm status --nochanges` szerint
`/main`, cs:236. Ágat nem váltottam; az útmutatóban szereplő régebbi Unity
ágra nem mozgattam át a függő módosításokat. A szerver végig a `main` ágon maradt.

## Helyi kiadás és bizonyítékok

- `build/mission-studio-parallel/release/MissionStudio/MissionStudio.exe`
- `build/mission-studio-parallel/MissionStudio-Parallel.zip`
- `build/mission-studio-parallel/fixture/native-snapshots.json`
- `build/mission-studio-parallel/unity-compile.log`
- `build/mission-studio-parallel/unity-result.txt`
- `build/mission-studio-parallel/verification.json`

A korábbi kiadások megmaradnak. A teljes `MissionStudio` mappát az
`_internal` alkönyvtárral együtt kell használni.

## Több feladat hozzáadása egyetlen csoporthoz

A felhasználói visszajelzés alapján az ágbővítés közvetlenül a gráfkártyára
került: **+ Feladat** automatikus bekötéssel és **+ Ág**. Az aktuális ágszám
a kártyán látszik, a paraméterablakban 2–16 között közvetlenül beállítható.
A gombok helye bővítés közben állandó, a gyors ismételt kattintás kezelve van.
Az új feladat az első üres ágba kerül, teljes csoportnál új ág jön létre.
Könyvtári célpont és különálló meglévő feladat ráhúzása is beköti az ágat
ugyanabba az összeváróba. Idegen bejövő vezeték vagy eltérő folytatás esetén
a művelet elutasított, a korábbi feladat és kapcsolatai megmaradnak.

Az új körben **30 szerkesztői/Python/Tk teszt sikeres**. Közvetlen vászonbeli
gombnyomás és dupla kattintás, a hat ág beállítása a valódi paraméterablakban,
feladat ráhúzása, visszavonás, üres ág újrafelhasználása és a 16-os határ
ellenőrzött. A frissen fordított natív futásteszt a generált **6 és 16 feladatos**
csomagot is végigjárja mindkét sorrendben, checkpoint-visszatöltéssel és a
jutalomkapu ellenőrzésével. A nyolc korábbi csomagteszt is része az ellenőrzésnek.

Ez szerkesztői kényelmi bővítés; a gameplay-adapter, hálózati formátum és Unity
runtime nem változott. Új Unity-fordítás és élő harci/SQL-próba ebben a körben
nem futott. A friss kiadás:
`build/mission-studio-parallel/expanded-ui/MissionStudio/MissionStudio.exe`,
a teljes csomag pedig `build/mission-studio-parallel/MissionStudio-ExpandedParallel.zip`.
