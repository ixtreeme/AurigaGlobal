# Natív dungeon migráció

A futó játékban a 15 átvitt kazamatát a `GameServer/dungeon/native` C++ vezérlői kezelik. A Lua-fájlok ellenőrzött történeti bemenetek; a natív betöltő kivonja őket a Lua-eseményregisztrációból. Az offline eszköz nem része a futó szervernek.

Forrásellenőrzés és a közvetlen C++ vezérlők újragenerálása:

```powershell
python SRC/Tools/DungeonMigration/compile_dungeons.py --audit build/native-dungeons/source-audit.json --cpp SRC/Server/GameServer/dungeon/native/Programs.generated.cpp
```

A kiszolgálócsomag saját katalógusának és fordításainak statikus exportja:

```powershell
python SRC/Tools/DungeonMigration/export_runtime.py --data <csomag-adatmappa> --output <csomag-adatmappa>/native_dungeons.json
```

Az új csomagokat a `server_package` automatikusan előkészíti. Ellenőrzött verziótól eltérő dungeon esetén hibát jelez, és megtartja a saját forrást. A bináris, a referenciaforrások és a JSON azonosságának egyeznie kell. Aktív dungeonforrás mellett a JSON kötelező; átálláshoz és vezérlőmódosításhoz a szerver újraindítása szükséges.

A natív CMake tesztcélok: `NativeDungeonProgramTests`, `NativeDungeonParityTests`, `NativeDungeonCutoverTests`. Az offline eszköz ellenőrzése: `python -B tests/server/NativeDungeonMigrationTests.py`. A Unity ellenőrző belépési pontja: `Metin2.Editor.Metin2NativeDungeonValidator.Run`, kizárólag elkülönített forráspillanatképen.

Részletes megvalósítás és a ténylegesen lefuttatott ellenőrzések: `docs/reports/native_dungeons_cpp_2026-11-27.md`.
