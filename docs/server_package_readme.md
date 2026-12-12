# Auriga szervercsomag

A helyi kiadásban a szerver, a grafikus kezelő és a dokumentáció külön könyvtárban van.
Részletek: [könyvtárszerkezet és frissítés](deployment_layout.md).

A grafikus kezelőt a közös gyökérben lévő `Szerverkezelo.cmd` indítja.
A parancssoros műveleteket a szerver könyvtárából végezd:

```powershell
cd "{{SERVER_DIRECTORY}}"
python -B manage.py check
python -B manage.py database-check
python -B manage.py start --channel 1
```

A leállítás másik konzolban: `python -B manage.py stop`.
Ez a játékszervert állítja le; külső SQL-módban az adatbázis-szolgáltatás tovább fut.
Az [adatbázis beállítása](local_installed_database.md) a `config/database.json`,
a hálózati és SQL-kapcsolatok a `server.json` fájlban találhatók.

A szerver `bin` könyvtára tartalmazza a futtatható programokat és a dropfrissítéshez
szükséges `CatalogEditorTool` segédprogramot. A `data` a játékadatoké, a `run/control`
a vezérlőfájloké. A CH-k és core-ok közös gyökérből futnak; naplóik a
`logs/<példány>.syslog.log`, `.syserr.log` és `.console.log` fájlokba kerülnek.
Céhjelek: `data/guild`. A `secrets/chat-history.key` a beszélgetési előzmények
meglévő titkosítási kulcsa, ezért meg kell őrizni.

A Windowsos binárisok helyett FreeBSD-n a forrásból kell natív programokat fordítani.
A forrás helye ebben az elrendezésben: `{{SOURCE_DIRECTORY}}`.

```sh
cmake -S . -B /tmp/auriga-build -DAURIGA_USE_VCPKG=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/auriga-build --parallel --target GameServer LoginServer Database ServerPackageCheck CatalogEditorTool
```

A szerver saját `package-manifest.json` fájljegyzéke a szerver állandó fájljait
ellenőrzi. Az adatbázis adatait SQL-mentésben kell megőrizni; a fájljegyzék nem adatbázismentés.
