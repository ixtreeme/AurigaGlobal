# Mission Studio: összetett rendszerek, első változat

A kiválasztott minta egyéni, időkorlátos kazamata: belépés, párhuzamos célok,
kilépés és visszatérés utáni jutalom. A szerver munkafája végig a `main`
ágon maradt. A korábbi helyi módosításokat és kiadásokat megőriztem.

## Elkészült működés

- Verziózott modulkönyvtár a kampánytervben, kijelölt részfolyamat mentése,
  import/export, példányonkénti paraméterezés, visszavonás és kibontás.
  A példány a definícióját rögzíti, így a könyvtári új verzió nem írja át.
- A kibontás determinisztikus, példányonként eltérő belső lépés-, akció- és
  szövegazonosítókat készít. A későbbi szerkesztésre bontás ezeket megőrzi.
  Fordításkor ugyanaz a kibontás szolgálja ki a natív gráfot, a lokalizációt
  és a kazamata konfigurációját.
- `condition.node_completed` (`0x200d`) az aktuális futás haladását vizsgálja.
  A feltételfigyelő felébred a megfelelő példány csomópontjának teljesülésekor.
  A karakteren megmaradó mérföldkő külön, névvel ellátott állapotlépés.
  A checkpoint és a hálózati csomagok elrendezése nem változott.
- Modulszintű időkeret a meglévő natív `first_terminal`, timer, failure,
  recovery és branch elemekből. A sikeres munka leállítja az órát; lejáratkor
  megszakadnak a belső célok, és nem nyílik meg a jutalom.
- A gyors varázsló hatodik sablonja az időkorlátos kazamata. Beépített modul
  az NPC-s tárgycsere és a kazamata. A célpontok, darabszámok, térkép,
  belépési és ellenfélpozíciók, időkeret és jutalom módosíthatók.
- A kibontott kazamata csoportjához hozzáadott új feladat hatókörét a gráf
  tényleges bekötése adja. Automatikusan bekerül a megjelenési táblába, és
  csak a megfelelő kazamatapéldány ölési eseményeit fogadja el.
- A szerver a már tartósan mentett indítás alapján hoz létre térképpéldányt,
  ellenfeleket és beléptetést. A célok és az óra az igazolt megérkezéskor
  indulnak. Az öléshez a karakter és a legyőzött ellenfél tényleges térképe
  is ellenőrzött. Az ismételt tick nem hoz létre újabb példányt.
- A sikeres lezárás jelzője és a sikertelen állapot tartós mentés után indítja
  a kilépést. Az eredeti visszatérési hely a példány vezérlőjében is megmarad,
  így ugyanazon szerverfolyamatban új karakterentitással is használható.
  Élő játékos alól nem törlődik a térkép; kiürülés után egyszer takarítódik.
- A Unity napló visszaszámlálást, megszakított célokat és a szerver szabályával
  egyező újrapróbálkozást mutat. A jutalom átvételéhez a meglévő, szerver által
  ellenőrzött megerősítési kérés használatos.

## Ellenőrzési bizonyíték

- Friss, teljes Release `GameServer.exe` fordítás a jelenlegi munkafából:
  `build/mission-studio-systems/server/SRC/Server/GameServer/GameServer.exe`.
  A helyi Ninja buildhez az OpenSSL importált cél hatókörét is javítottam.
- 42 szerkesztői teszt, benne valódi Tk dialógusok és gombesemények,
  modulkönyvtár, verziózás, paraméterezés, határidő, kibontás, új párhuzamos
  kazamatafeladat, mentés, visszavonás és natív csomag újranyitása.
- 8 csomagkezelő teszt az új kiadásba csomagolt C++ fordítóval.
- Frissen fordított natív regressziók: motor 8723, csomag 4864,
  checkpoint 3227 ellenőrzés.
- Az NPC-s mintafolyamat 72 futásellenőrzése két külön paraméterezett
  példányt, eltérő időzítőket, reconnectet, költséget, jutalomazonosítót,
  nyugtavisszajátszást, karakterjelzőt és újrafelvételt ellenőriz.
- A kazamata 84 futásellenőrzése a Studio által fordított csomagot és annak
  tényleges konfigurációját használja. A natív motor és a termelési
  `DungeonController` együtt fut, determinisztikus világadapterrel.
  Ellenőrzött: indítás előtti mellékhatás hiánya, megérkezés, célok,
  idegen karakter/térkép kizárása, reconnect, időtúllépés, siker,
  jutalom, idempotens kilépés, élő játékos melletti takarítás tiltása,
  elveszett szerverpéldány és friss újrafelvétel.
- Pinned Unity `6000.3.27f1`: futásidejű és Editor assembly fordítása sikeres.
  Az Editorban a natív pillanatképekből a valódi Mission napló és a tényleges
  megerősítési esemény is ellenőrzött. A végső eredményfájl és forráshashek a
  kiadás `verification.json` fájljában és a buildmappában találhatók.
- A fagyasztott EXE archívuma tartalmazza az új modulokat és a kazamata
  hatókörét számoló kódot. A beágyazott fordító hashazonos a tesztelttel.

## Használat és határok

Kiadás: `build/mission-studio-systems/release-final/MissionStudio`.
Megnyitható minta: `Peldak/Idokorlatos_kazamata.json`.
A `Peldak/Kazamata_csomag` a mintához tartozó ellenőrzött natív csomagot,
lokalizációt és szerverkonfigurációt tartalmazza.

Az első kazamataminta egyéni, csapat nélküli belépést és 1–128 ellenfelet
támogat. Egy küldetés egy térképpéldányt vezérelhet. A térképet az adott
GameServernek kell kiszolgálnia; a mintában semleges térképmásolat használatos.
A saját térkép belépési és megjelenési pontjait be kell állítani.
A modulok könyvtári verziói, a párhuzamos ágak és a meglévő natív motor
korlátai a README-ben szerepelnek.

A határidő offline is telik. A szerverfolyamaton túl a térkép állapota
nem áll helyre: az elveszett futás megszakad és újraindítható.
A karakterjelző jelenleg teljesült mérföldkő; számlálóváltozó és napi
naptári visszaállás külön következő feladat. A kazamataminta nem kér belépőjegyet.

Az új csomaghoz az új GameServer szükséges a `node_completed` primitív miatt.
Az első ellenőrzési kört azóta teljes, élő GameServerhez csatlakozó Unity
harci és SQL-jutalompróba egészítette ki. Az alapértelmezett térképpontok
javítását, a 81 sikeres kliensellenőrzést és a pontos teszthatárokat a
[külön jegyzőkönyv](mission_studio_dungeon_live_2026-11-27.md) tartalmazza.
A javított kiadás a `release-live-final/MissionStudio` mappában található.
A fagyasztott EXE
felületének külön automatizált indítása helyett valódi forrásoldali Tk
tesztek és archívumellenőrzés történt.

Unity munkatér: `D:/Auriga-Unity6/SRC/AurigaUnity-20261103`.
A tényleges UVCS státusz `/main`, cs:236; ágat nem váltottam, a meglévő
függő változásokat megtartottam. Az itt módosított kliensfájl a
`metin2typedmissionwindow.cs`; új ellenőrző a
`Metin2MissionSystemsValidator.cs` és a hozzá tartozó meta.
