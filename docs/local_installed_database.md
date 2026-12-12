# Telepített MariaDB használata helyben

A szerver és a grafikus kezelő külön könyvtárban is működik;
lásd a [telepítési elrendezést](deployment_layout.md).

A Windows alatt szolgáltatásként futó MariaDB is használható a csomag saját
adatbázisa helyett. A játék SQL-kapcsolatai továbbra is a `server.json` fájlban
vannak. A folyamat kezelésének módját a külön `config/database.json` választja ki:

```json
{
  "mode": "external",
  "client": "C:/Program Files/MariaDB 12.2/bin/mariadb.exe"
}
```

Ebben a módban az indító a beállított adatbázisokat ellenőrzi, és nem indítja,
állítja le vagy inicializálja a MariaDB szolgáltatást. A szerverkezelő az SQL
kapcsolatok tényleges állapotát mutatja. A `run/mariadb` és `tools/mariadb` nem
része az adatbázis működésének; a programokat és az adatfájlokat a telepített
MariaDB kezeli. Az átállítás előtt mindkét adatbázis állapotát menteni kell.

A tárgykatalógus és a tárgypróbapad a `server.json` játékos-adatbázisának
felhasználójával kapcsolódik. A jelenlegi natív eszközök helyi, előtag nélküli
`player` és `protos` adatbázisokat igényelnek. A felhasználónak a szerkesztési
és telepítési műveletekhez megfelelő jogosultságokkal kell rendelkeznie.

A mentési központ és az adminisztratív SQL-műveletek számára opcionálisan
`admin_options_file` adható meg a `config/database.json` fájlban. Értéke egy
MariaDB `[client]` opciófájl elérési útja; a relatív út a szervercsomaghoz képest
értendő. A fájl jelszót tartalmazhat, ezért a `secrets` alá vagy más, csak a
felhasználó által elérhető helyre kerüljön, és ne legyen verziókövetve.

`config/database.json` nélkül Windows alatt a korábbi saját adatbázis-kezelés,
FreeBSD alatt a külső SQL-szolgáltatás marad az alapértelmezés. A `managed` mód
szintén megadható a Windowsos saját példányhoz.
