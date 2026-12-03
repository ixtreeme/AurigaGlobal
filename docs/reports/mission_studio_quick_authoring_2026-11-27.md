# Mission Studio: gyors küldetéskészítés, első kör

A `main` ágon elkészült a küldetésvarázsló öt beépített sablonnal, a többes
kijelölés, a csoportos mozgatás/törlés, a belső másolótár, a gráfrész-duplikálás,
az automatikus rendezés, a teljes dokumentum 50 műveletes visszavonása és
újraalkalmazása, valamint a kattintható hibalista. A fordító által megnevezett
generált lépések hibái is visszaköthetők a szerkesztői csomóponthoz.

A meglévő, folyamatban lévő lokalizációs és szerveroldali módosítások megmaradtak.
Ez a kör a meglévő natív eseményeket és csomagformátumot használja; új
gameplay-adapter, hálózati csomag vagy Unity-kód nem készült.

## Ellenőrzés

- `MissionStudioAuthoringTests.py --compiler … --ui -v`: **14 teszt sikeres**,
  ebből öt valódi Tk felületteszt. Lefedett: varázsló elküldése, csoportos
  másolás és törlés, mozgatás megszakítása, visszavonás/újraalkalmazás,
  importált csomag verziója és kampánykapcsolatai, mentés és újranyitás,
  valamint hibalistából ugrás és a hiba javítása.
- Mind az öt sablon a valódi C++ `MissionCompiler` segítségével csomagolható
  és újranyitható. Másik küldetésbe másolt, elágazó gráf is csomagolható;
  jutalomműveletei és teljesítési jelzői elkülönülnek az eredetitől.
- `MissionPackageToolsTests.py`: **8 korábbi regressziós teszt sikeres**,
  a kiadásba csomagolt compilerrel is.
- A meglévő natív tesztbinárisokkal `MissionCoreTests`: **8723**,
  `MissionCheckpointTests`: **3227**, `MissionPackageTests`: **4860**,
  `MissionRewardsTests`: **2143** ellenőrzés sikeres. Ezek a
  `quest-pets-vouchers-local-release/build` korábban lefordított binárisai;
  ebben a munkában nem történt új C++ szerverfordítás.
- A PyInstaller **6.22.3** Windows-kiadás elkészült. A csomag archívumában
  az új szerkesztőmodulok jelenléte ellenőrzött.
- `git diff --check` sikeres.

A csomagolt ablak indítását/vizuális ellenőrzését a Computer Use eszköz
`Computer Use was not approved to use missionstudio` jogosultsági hibával
megállította. Ez nem tekinthető sikeres EXE-indítási próbának. A forrásból
futó Tk-tesztek sikeresek. Unity-fordítás, Unity-validátor és élő játékpróba
ebben a szerkesztői körben nem futott; a korábban javasolt játékbeli
elfogadási próba még hátravan.

## Helyi kiadás

- `build/mission-studio-quick/release/MissionStudio/MissionStudio.exe`
- A teljes kiadás: `build/mission-studio-quick/MissionStudio-QuickAuthoring.zip`
- [Használati útmutató](../../SRC/Tools/MissionStudio/README.md)

A teljes `MissionStudio` mappa szükséges a futtatáshoz. A névjegyzék és a
C++ compiler a korábbi `MissionStudio-Locale` kiadásból került a csomagba.
A kiadás nem telepít sem szervercsomagot, sem Unity-nyelvi fájlokat.

## A varázsló célpontválasztójának javítása

A felhasználó jelezte, hogy a **Kiválasztás…** nem nyitja meg az NPC- és
szörnylistát. A `TargetPicker.body` egy nem létező `event` változót használt
`self.event` helyett; a Tk callback `NameError` hibával leállt. A korábbi
varázslóteszt közvetlenül töltötte ki a célpontokat, így ezt az útvonalat
nem fedte le.

Az új regresszió a tényleges varázslógombokat hívja meg, a beágyazott
választóablakban szűr és választ, majd ellenőrzi az NPC-, szörny-, tárgy-
és hírvivőcélpont visszaadását. Külön teszt ellenőrzi a megszakítást és a
korábbi kiválasztás megőrzését. A teszt a javítás előtt reprodukálta a hibát;
javítás után **16 szerkesztő/Tk teszt és 8 korábbi csomagteszt sikeres**.

A javított Windows-kiadás:
`build/mission-studio-quick/selection-fix/MissionStudio/MissionStudio.exe`.
A hozzá tartozó hordozható csomag:
`build/mission-studio-quick/MissionStudio-SelectionFix.zip`.
A csomagolt Python-kódban a változónév javítása és az NPC-, szörny-,
tárgynévjegyzék megléte is ellenőrzött. A korábbi kiadás külön megmaradt.
