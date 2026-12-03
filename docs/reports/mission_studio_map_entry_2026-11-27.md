# Mission Studio – automatikus belépés térképfájlokból

A kazamata belépéséhez a Studio felületén nem kell térképazonosítót vagy
X/Y koordinátát gépelni. A varázslóban, a modul paraméterablakában és a
modulkönyvtárban név szerint választható az alaptérkép. A belépési pont
automatikusan a szerver által is használt `town.json → spawn` mezőből jön.

## Működés

- A **Térképfájlok…** gombbal a szerver gyökere, `data` vagy `data/map`
  mappája is kiválasztható. A választás a helyi Studio-beállításokban
  megmarad; a tervezetbe nem kerül géphez kötött abszolút elérési út.
- Szerver mellé másolt alkalmazásnál a program keresi a térképmappát.
  Az önálló kiadásban az index és a térképek `setting.json` / `town.json`
  másolata is szerepel; így külön beállítás nélkül van választási lista.
  A kiválasztott szerver saját fájljai elsőbbséget kapnak.
- A lista az `index.json` térképneveit és azonosítóit használja. A belépési
  pont olvasható összefoglalóként jelenik meg, szerkeszthető koordinátamező
  helyett. Az **Újraolvasás** frissíti a fájlokból kiolvasott adatokat.
- Térképváltáskor az ellenfelek helyzete együtt tolódik el a belépési
  ponttal. A paraméterablakban a megjelenített pontok is frissülnek.
  A korábbi mentett modul a paraméterablak elfogadásakor tér át a fájl
  szerinti belépésre; a visszavonás és a Mégse megőrzi az eredeti munkát.
- A méretet a Studio a natív szerverrel azonosan számolja:
  `map_size × 128 × cell_scale` világméret, helyi csempénként 100 egység.
  A build a belépést és az ellenfelek teljes megjelenési alakzatának
  minden pontját ellenőrzi, nemcsak az első ellenfelet.
- Csomagoláskor újra beolvasódnak a kiválasztott térképfájlok. Hibás,
  hiányzó vagy pályán kívüli belépés nem kap kitalált alapértéket.
  Ha a fájlban megváltozott a pont, a build a modul frissítését kéri;
  a korábbi jó bináris csomag megmarad.

## Ellenőrzések

- **58 sikeres teszt**, valódi Tk dialógusokkal. Új próbák: név szerinti
  térképválasztás a varázslóban, a belépési koordinátamezők hiánya,
  modulkönyvtárbeli hibakezelés és Mégse, mappaválasztás megjegyzése,
  forrásfrissítés, méretszámítás, határpontok, hibás fájlok, hiányzó
  `spawn`, ismétlődő azonosító és térképmappán kívülre mutató név tiltása.
- A tényleges `Server2-Local/data/map` indexében **49** térkép van.
  **40** térkép alapbelépése használható. Nyolc `town.json` üres;
  a 351-es térkép `383/1394` pontja a 768×768 csempés pályán kívül van.
  A Studio ezeknél hibát jelez; a szerver fájljait nem módosítja.
- Az 1-es térkép belépése **134/176**, a 41-esé **700/700**, közvetlenül
  a tényleges térképfájlokból. Mindkettővel új Studio-tervezet és natív
  csomag készült a kiadásba csomagolt fordítóval.
- E két csomagon külön-külön **84 natív kazamata/runtime ellenőrzés**
  sikeres, sikeres és időtúllépő úttal. A teljes szerkesztői regresszió
  natív modul- és kazamata-futástesztjei is sikeresek.
- **8 csomagkezelő regressziós teszt** sikeres a kiadott natív fordítóval.
- Az EXE archívumában megtalálhatók az új térképolvasó és választó
  modulok. Az önálló kiadás térképmappa-felderítése ellenőrzött; a
  csomagolt térképfájlok bájtról bájtra egyeznek a forrásfájlokkal.

Bizonyíték: `build/mission-studio-map-entry/verification.json`,
`authoring-tests.log`, `native-map-1.json`, `native-map-41.json`.

Ez szerkesztői fejlesztés: a szerver és Unity közötti csomagelrendezés,
valamint a natív kazamatakötés hat mezője változatlan. Unity futáskódot
nem kellett módosítani. A szerkesztői ellenőrzést azóta új, teljes
[élő Unity-harci próba](mission_studio_map_entry_live_2026-11-27.md)
egészítette ki: a varázsló által kiolvasott 41-es térkép 700/700 pontja,
mindkét cél, a jutalom és az újrabelépés 84 élő ellenőrzéssel sikeres.
A mostani ellenőrzés a térképhatárokra terjed ki; a terep járhatóságát
és a harci tiltásokat továbbra is a pálya attribútumai és a futó szerver adják.
A fagyasztott EXE külön kézi UI-próbája helyett a tényleges forrásoldali
Tk dialógusok és a fagyasztott archívum ellenőrzése történt.

A munka a szerver `main` ágán maradt. A futó helyi szerver adatai és
folyamatai, valamint a Unity munkaterei változatlanok.

Kiadás: `build/mission-studio-map-entry/release/MissionStudio`.
Archívum: `build/mission-studio-map-entry/MissionStudio-MapEntry.zip`.
