# Nexoria Mission Studio

Az első küldetéshez válaszd az **Új küldetés…** gombot. Meglévő tervezetet
a **Fájl → Megnyitás…** menüponttal vagy a **Ctrl+O** billentyűvel tölthetsz be.
Kipróbálható példát a **Fájl → Mintatervek** alatt találsz.

| Hol keresd? | Mit tudsz itt csinálni? |
| --- | --- |
| **Könyvtár** (F4) | Küldetést kereshetsz, és lépést, szereplőt vagy tárgyat húzhatsz a gráfra. |
| **Küldetésgráf** (Alt+1) | Összekötheted a feladatokat. A **Panelek** gombbal nyithatod meg a kijelölt lépés tulajdonságait, tartalmát és próbajátékát. |
| **Kampánygráf** (Alt+2) | A felvonások küldetéseit és kapcsolatait rendezheted. A jobb oldali füleken találod a kártyát, a szereplőket és a helyszíneket. |
| **Részletek** (Alt+3) | Táblázatban ellenőrizheted a kiválasztott küldetés lépéseit, célpontjait és darabszámait. |
| **Eszközök** | Megnyithatod a hibalistát (F7), a nyelvi fájlokat és a térképfájlokat. |

Az exportcélt és a csomagolást a felső sáv jobb szélén találod. Keskeny
ablakban a gomb felirata **Csomagolás…**. A tervezetet a **Ctrl+S** menti.

## Kazamata teljesítése a Map-ECS szerveren

A Küldetésgráf nézetben adj hozzá egy **Feladat** lépést, majd dupla kattintással nyisd meg.
Az **Esemény** mezőben válaszd a **Kazamata teljesítése** lehetőséget. Válassz kazamatát
név szerint, majd jelöld meg a **Szóló** vagy **Csoportos** módot. A darabszám a teljes
kazamata sikeres befejezéseit számolja. Az üresen hagyott célnevet a Studio kitölti.
Önálló célhoz kösd a feladatot a kezdés és a befejezés közé. Részfeladathoz illeszd
a megfelelő előző és következő lépés közé.

Az egyesített szerverhez használd az alapértelmezett **Map-ECS** exportcélt
és az **Ellenőrzés és csomagolás…** gombot. A csomag a tervezet
**map-ecs-csomagok** mappájába kerül. Az egyesített fordító a kazamatacélokat,
a térképbelépést és a részletes küldetésszövegeket együtt kezeli.
Külön mellékelt korábbi Map-ECS fordítóval ugyanez a cél a korábbi szerver
formátumát készíti. A **Studio · MapEntry** cél a fő fordítót használja és a
**csomagok** mappába ír.

## Küldetés néhány lépésben

1. Válaszd az **Új küldetés…** vagy a **+ Sablonból…** gombot.
2. Válassz sablont, írj nevet és megbízásszöveget, majd válaszd ki a szükséges
   NPC-t, ellenfelet vagy tárgyat a névkeresőből.
3. Állítsd be a szintet, darabszámot, XP-t és Yangot, majd kattints a **Küldetés létrehozása** gombra.
4. A létrehozott gráfon dupla kattintással módosíthatók a lépések. Tárgyjutalom
   a bal oldali tárgykönyvtárból húzható a jutalomra.
5. A **Hibalista…** összegyűjti a szerkesztési hibákat; kattints egy sorra a
   hozzá tartozó küldetés és lépés megnyitásához.
6. Az **Ellenőrzés és csomagolás…** a valódi C++ fordítóval is ellenőriz, majd
   helyi csomagot készít. A csomagolás nem telepít a játékszerverre.

## Beépített sablonok

| Sablon | Elkészített folyamat |
| --- | --- |
| Vadászat | Megbízás → vadászat → visszatérés az NPC-hez → jutalom |
| Gyűjtés és leadás | Megbízás → gyűjtés → visszatérés → tárgyleadás és jutalom |
| Tárgykészítés | Megbízás → sikeres tárgykészítések → visszatérés → jutalom |
| Hírvivő | Megbízás → kiválasztott NPC felkeresése → jutalom |
| Vadászat, gyűjtés és választás | Megbízás → vadászat → gyűjtés → visszatérés → XP vagy Yang választása → tárgyleadás és a választott jutalom |

A gyűjtési számláló a küldetés alatt érkező gyűjtési eseményeket számolja.
A leadás a jutalom átvételekor fogyasztja el a tárgyakat. A birtoklás és a
gyűjtési esemény külön feltétel. A választásos sablon két feladatánál kezdetben
azonos a darabszám; a gráfon külön módosíthatók.

## Szerkesztés

| Művelet | Használat |
| --- | --- |
| Több lépés kijelölése | Ctrl+kattintás; Shift+húzás az üres vásznon |
| Összes másolható lépés kijelölése | Ctrl+A a gráfvásznon |
| Másolás / beillesztés | Ctrl+C / Ctrl+V vagy a gráf **Műveletek** menüje |
| Duplikálás | Ctrl+D |
| Beillesztés megadott helyre | Jobb kattintás → Beillesztés ide |
| Csoport mozgatása | A kijelölt csoport egyik tagjának húzása |
| Kijelölt lépések / vezeték törlése | Delete |
| Húzás megszakítása | Escape |
| Automatikus elrendezés | **Műveletek → Lépések elrendezése** |
| Visszavonás / újraalkalmazás | Ctrl+Z / Ctrl+Y vagy a felső gombok |

A belső másolótár másik küldetésbe is beilleszthető. Csak a kijelölt lépések
közötti vezetékek másolódnak; a beillesztett rész be- és kimenetét külön kösd
be. A kezdés és a befejezés nem másolódik. Feltétellel együtt jelöld ki a
hivatkozott feladatokat is. A másolatok új lépés-, választás-, jutalom- és
szövegazonosságot kapnak, a régi jutalomműveletet nem használják újra.

A visszavonás 50 műveletet őriz az aktuális munkamenetben, a teljes csomag
szövegével, küldetésadóival és kampánykapcsolataival együtt. Megnyitáskor és
új csomagnál az előzmény újraindul. Külső fordítási fájlok kézi szerkesztését
nem vonja vissza. Szövegmezőben a billentyűparancsok a szövegmezőhöz tartoznak.
A tervezet továbbra is automatikusan mentődik a helyi tervezetmappába.

## Párhuzamos feladatok

A **Párhuzamos feladatok** elemet a lépéskönyvtárból húzd a megbízás utáni
vezetékre. Automatikusan létrejön a hozzá tartozó **Összevárás** pont is.
Az **Ág 1** és **Ág 2** vezetékre húzott feladatok egyszerre lesznek aktívak.
Mindkét ág végét a saját összevárójukba kösd, az összeváró kimenetét pedig
a visszatérésre vagy jutalomra.

A kártyán látható **+ Feladat** egy új feladatot hoz létre, és automatikusan
beköti a párhuzamosító és a meglévő összeváró közé. Először az üres ágakat
tölti ki, majd szükség szerint új ágat ad hozzá. Hat feladathoz egyetlen
csoporton használd hatszor a gombot; egyetlen összeváró marad. A gomb helye
bővítéskor is változatlan, a gyors ismételt kattintás is működik.

NPC-t, szörnyet, tárgyat vagy új feladatot a könyvtárból közvetlenül a
párhuzamosító kártyájára húzva szintén automatikus a bekötés. Egy már
elhelyezett, különálló feladatot is ráhúzhatsz a kártyára. Bekötött feladat
áthelyezése előtt bontsd a régi bejövő vezetéket; más csoportból nem
szakad ki észrevétlenül egy lépés.

A kijelölt párhuzamosítón a **+ Ág** gombbal legfeljebb 16 ág hozható létre.
Ez a gomb közvetlenül a kártyán is elérhető. A **Paraméterek szerkesztése…**
ablakban az ágak száma egy lépésben például hatra állítható. Az új üres
kimeneteket a **+ Feladat** vagy egy ráhúzott feladat tölti ki.
Az üres utolsó ág külön gombbal visszavehető. Minden ágnak legalább egy
lépést kell tartalmaznia. A párhuzamosító vagy az összeváró kijelölése
kiemeli a teljes csoportot és a belső vezetékeket.

Meglévő feladatokhoz jelölj ki 2–16 feladatot, majd jobb kattintás →
**Párhuzamos csoportba rendezés**. Sorrendben bekötött feladatokat is át
lehet rendezni így, ha egy közös belépésük és folytatásuk van. A művelet
visszavonható. A csoport egyik végpontjának másolása az ágakat és a másik
végpontot is másolja, saját azonosítókkal.

Az első változat minden ág teljesítését megvárja, az aktuális küldetésfutás
haladásából. Egy ágon több egymást követő feladat, várakozás, feltétel vagy
további párhuzamos csoport is szerepelhet. A párbeszédet, szövegdobozt és
jutalmat a csoport elé vagy az összevárás után helyezd. A jelenlegi játékbeli
kérések küldetésenként választanak párbeszédet és jutalmat; több egyidejű,
interaktív lépés külön protokollbővítést igényelne.

A próbajáték az összes aktív lépést külön gombbal mutatja. A feladatok
tetszőleges sorrendben teljesíthetők, a közös folytatás az utolsó ág után
nyílik meg. Az üres, keresztbe kötött vagy idegen összeváróhoz csatlakozó
ágakat a hibalista jelzi.

## Újrafelhasználható modulok és összetett rendszerek

A gráfon a **Műveletek → Modulkönyvtár…** nyitja a könyvtárat. Beépített minta az
**NPC-s tárgycsere** és az **Időkorlátos kazamata**. A **Beillesztés a
küldetésbe** a kijelölt lépés elé illeszti a modult. Dupla kattintással
szerkeszthetők a példány célpontjai, darabszámai, szövegei és jutalmai.
A célpontokhoz ugyanaz a katalógusválasztó használható, mint a varázslóban.

Kijelölt, egy belépéssel és közös folytatással rendelkező lépésekből a
**Kijelölés mentése…** készít modult. A teljes párhuzamos csoport mentéséhez
elég a párhuzamosító kijelölése. Az **Új verzió kijelölésből** új könyvtári
verziót hoz létre. A már beillesztett példány rögzített definíciót tartalmaz;
új verzió készítése nem módosítja. A könyvtár a kampánytervvel együtt mentődik,
a modulok külön `*.aurmodule.json` fájlba is exportálhatók és importálhatók.
A könyvtár legfeljebb 128 verziót, a kibontott küldetés 512 szerkesztői
lépést tartalmazhat. Egymásba ágyazás legfeljebb nyolc szintig lehetséges.

A **Kibontás lépésekre** visszaadja a belső gráfot szerkesztésre, megőrizve
a példány akció- és szövegazonosítóit. Új változat mentése előtt bontsd ki a
módosítandó modult. A mentés, beillesztés, paraméterezés és kibontás
visszavonható. A próbajáték a belső lépéseket is bejárja.

Az **Állapotjelző** teljesült állapotot rögzít. **Aktuális küldetésfutás**
hatókörnél újrafelvételkor újra üres; **Tartós karakterjelző** esetén névvel
ellátott, megmaradó mérföldkő. A feltételben feladat, modulpéldány vagy jelző
is választható. A feladat- és modulteljesítés a jelenlegi futásból olvasódik,
így ismételhető szolgáltatásokban sem számít bele a korábbi teljesítés.
Az **Ismételhető küldetés / szolgáltatás** jelölő engedi az újrafelvételt.
Ez az első változat teljesült jelzőket kezel; számlálóváltozót, jelzőtörlést
és napi naptári visszaállást nem vezet be.

Minden modulpéldányhoz megadható közös időkeret. Lejáratkor megszakadnak a
még aktív belső célok, és a küldetés sikertelenül lezárul. A kibontott
**Időkeret** kártya várakozási adatai külön is szerkeszthetők. A próbajátékban
az **Időkeret lejáratása** ellenőrzi a sikertelen utat; a játékban a szerver
órája és a mentett határidő dönt. A Unity napló visszaszámlálást mutat.

## Kazamata létrehozása

1. **Térképfájlok…**: válaszd ki a szerver `data/map` mappáját. A szerver
   gyökere és a `data` mappa is elfogadott; a Studio megjegyzi a választást.
   Szerver mellé helyezett alkalmazásnál automatikusan keresi a fájlokat.
   A kiadáshoz mellékelt `maps` fájlmásolat önálló használatot is lehetővé tesz.
2. **Sablonból… → Időkorlátos kazamata**: válassz küldetésadót, ellenfeleket,
   jutalmat és név szerint alaptérképet. A belépési pontot a Studio a térkép
   `town.json` fájljának `spawn` mezőjéből veszi át, a natív szerverrel
   egyező helyi csempeegységben. X/Y számot nem kell kézzel megadni.
   A modul paraméterablaka és a modulkönyvtár is ugyanígy működik.
   Az **Újraolvasás** frissíti a fájlból kiolvasott adatokat. A korábban
   mentett modul belépési pontja a paraméterablak elfogadásakor frissül.
   Térképváltáskor az ellenfelek helyzete a belépéssel együtt eltolódik,
   megőrizve az elrendezést. Megjelenési pontjaik külön finomíthatók.
   Olyan semleges alaptérképet használj, amelyet az adott GameServer kiszolgál,
   és amelyhez nem tartozik külön régi kazamataszkript.
3. A modul kibontható, így bővíthető a párhuzamos csoport. A konkrét célokból
   a build készíti az ellenfelek listáját; a normál ellenfél és a boss egyszerre
   aktív. Az első minta legfeljebb 128 ellenfelet, küldetésenként egy
   térképpéldányt és egyéni, csapat nélküli belépést támogat.
4. Válaszd a **Studio · MapEntry** exportcélt. Az **Ellenőrzés és csomagolás…** elkészíti a natív csomagot és a hozzá tartozó
   `typed_mission_runtime.json` kazamatakötését. Ezeket együtt használd az
   új GameServerrel. A csomag nem hoz létre belépőjegyköltséget.

Csomagoláskor a térképfájlok ismét beolvasódnak. Hiányzó vagy hibás
`town.json`, pályán kívüli belépés, illetve bármely pályán kívüli ellenfél
esetén a build leáll. Ha a fájl szerinti belépési pont megváltozott,
nyisd meg és fogadd el újra a modul paramétereit a frissítéshez.
A méret a szerverrel egyezően `map_size × 128 × cell_scale` világméretből
számolódik. Ez határellenőrzés; a terep akadályait és a harci tiltásokat
a térkép attribútumai és a futó szerver határozzák meg.

A térképpéldány csak a küldetésindítás tartós mentése után jön létre.
A célok és az időkeret az igazolt megérkezéskor indulnak. Csak a megfelelő
karakter megfelelő kazamatapéldányában történt ölés számít. Siker után a
szerver visszaviszi a játékost a belépés előtti helyére; a jutalom a
küldetésadónál vehető át. Lejáratkor nincs jutalom. A térkép kiürülés után
törlődik, élő játékos alatt nem.

A határidő kijelentkezés alatt is telik. Ugyanabban a szerverfolyamatban
megmaradt példányhoz vissza lehet térni; elveszett példány vagy szerverújraindítás
esetén a futás megszakad és újraindítható. A példány térképi állapotát ez a
változat nem állítja vissza szerverújraindítás után.

A futáshoz az ebben a körben fordított szerver szükséges: az új feltételek
`condition.node_completed` natív primitívet használnak. A hálózati csomagok
elrendezése változatlan; a régi GameServer az új feltételt nem tölti be.

## Fejlesztői ellenőrzés és csomagolás

```powershell
python -B tests/server/MissionStudioAuthoringTests.py --compiler <MissionCompiler.exe>
python -B tests/server/MissionStudioAuthoringTests.py --compiler <MissionCompiler.exe> --ui
python -B tests/server/MissionStudioAuthoringTests.py --compiler <MissionCompiler.exe> --runtime <MissionStudioRuntimeTests.exe> --parallel-output <tesztmappa>
python -B tests/server/MissionStudioAuthoringTests.py --compiler <MissionCompiler.exe> --systems-runtime <MissionStudioSystemsTests.exe> --dungeon-runtime <MissionStudioDungeonTests.exe> --dungeon-output <kazamata-tesztmappa> --ui
```

A `--ui` valódi Tk ablakokkal, ideiglenes tervezeteken futtatja a varázsló,
hibalista, másolás, csoportmozgatás, visszavonás és újranyitás próbáját.
A parancssori fordítási próbák nem helyettesítik az élő Unity-játékpróbát.
A natív futásteszt által írt `native-snapshots.json` állapotait Unityben a
`Metin2.Editor.Metin2MissionParallelValidator.RunFromCommandLine` ellenőrzi;
a fájl útvonalát az `AURIGA_MISSION_PARALLEL_FIXTURE` környezeti változó adja.

A `requirements.txt` a csomagoló rögzített verzióját tartalmazza. A meglévő
katalógusos buildparancs mellett egy korábban exportált névjegyzék is használható:

```powershell
python SRC/Tools/MissionStudio/build_studio.py --compiler <MissionCompiler.exe> --targets <mission_targets.json> --maps <szerver/data/map> --output <új-kiadási-mappa>
```

A kiadás teljes `MissionStudio` mappáját együtt másold; az EXE a mellette
található `_internal` mappát is használja.
A `--maps` az indexet és a térképek `setting.json` / `town.json` fájljait
csomagolja. Szerverkonfigurációt, hitelesítési adatot és teljes pályaképet
nem másol. A `--maps` nélküli kiadásnál a térképmappát az alkalmazásban
kell kiválasztani. Fejlesztői használatnál az `AURIGA_MISSION_MAPS`
környezeti változóval is kijelölhető a forrás.
