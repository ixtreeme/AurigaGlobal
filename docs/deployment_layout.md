# Külön szerver, kezelő és dokumentáció

Az alapértelmezett telepítési elrendezés:

```text
AurigaGlobal/
  Server2-Local/                 szerver és kezelőszkriptek
    bin/CatalogEditorTool.exe   a dropfrissítés natív segédprogramja
    package-manifest.json       csak a szerver állandó fájljai
  manager/                      Windowsos grafikus kezelő és függőségei
    manager-manifest.json      kezelőfájlok, szerver- és dokumentációs útvonal
  MD files/                     felhasználói dokumentáció
    documentation-manifest.json
  Szerverkezelo.cmd             a kezelő indítója, a megfelelő --package céllal
  LiveWork/AurigaGlobal/         Git-forrás
```

A könyvtárakat a közös gyökérrel együtt másik meghajtóra is át lehet helyezni.
Az indító és a kezelő fájljegyzékében lévő kapcsolatok relatívak. A közvetlenül
indított kezelő először a mentett szerverválasztást használja, majd a saját
fájljegyzékét és az egyértelműen azonosítható szomszédos szervercsomagot keresi.

A szerver indításához nem kell a `manager` könyvtár. A Pythonos indító a `bin`
natív programjait használja; a `reload-drops` is innen indítja a segédprogramját.
A 3306-os, telepített MariaDB beállítását a [helyi adatbázis leírása](local_installed_database.md) tartalmazza.

A kezelő telepítése és frissítése a forrásból:

```powershell
python -B SRC/Tools/ServerManager/install_manager.py --package D:/AurigaGlobal/Server2-Local --bundle E:/AurigaBuilds/manager-dist/AurigaServerManager
python -B SRC/Tools/ServerManager/install_manager.py --package D:/AurigaGlobal/Server2-Local --bundle E:/AurigaBuilds/manager-dist/AurigaServerManager --update
```

Az alapértelmezett cél a szerver melletti `manager` és `MD files` könyvtár.
Más elhelyezéshez `--manager-dir` és `--docs-dir` használható, a szerver közös
szülőkönyvtárán belül. A frissítő a kezelő saját fájljegyzékét ellenőrzi;
idegenül módosított kezelő-, indító- vagy dokumentációs fájlt nem ír felül.
A szerver konfigurációját, játékadatait és kulcsait megőrzi.

Az első frissítés a korábbi szerverfájljegyzék alapján azonosítani tudja a kézzel
kiszervezett, változatlan kezelőt. Ekkor kivezeti a régi bejegyzéseket a szerver
fájljegyzékéből, és létrehozza a két külön fájljegyzéket. A régi dropfrissítő
egyszeri átvezetése és a natív segédprogram telepítése szintén része ennek a lépésnek.
A frissítés előtt zárd be a kezelőt; a frissítő nem állítja le az alkalmazást.

A visszaállítási példányok alapértelmezetten a rendszer ideiglenes könyvtárának
`auriga-manager-updates` mappájába kerülnek, a szervercsomagon kívül.
Más helyhez `--backup-dir` adható meg. Sikertelen fájlcsere esetén a frissítő
visszaállítja a módosított fájlokat és a fájljegyzékeket.

A dokumentáció a kiadás tényleges szerverútvonalaihoz igazított linkeket kap.
A már nem szállított történeti jelentések neve szövegként marad meg.
