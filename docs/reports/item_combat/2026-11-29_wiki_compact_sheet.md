# Wiki: kompakt tárgyablak és vízszintes szintcsúszka

A részletes tárgyablak asztali alapmérete 1220×820-ról 1040×680-ra csökkent: 29,3%-kal kevesebb területet foglal. Balra nagyobb, 252×390-es forgó 3D előnézet került; jobbra tömörebb fülek, adatok és fejlesztési anyaglista. A nagy Wiki-keret a részletek idejére eltűnik, bezáráskor visszaáll az eredeti nézet.

A szintgombok asztalon 72×50 méretűek a korábbi 88×72 helyett. Vízszintes csúszka csak túlcsorduló listánál látszik; húzással is lehet görgetni. Szintváltáskor a kijelölt gomb látható marad, a csúszka helyzete azonnal frissül. Mobilon 80×64-es gombok és nagyobb, 60 egység magas csúszka-érintőfelület marad; álló nézetben a kisebb ablak a látható területhez igazodik.

## Ellenőrzések

- A meglévő natív `WikiItemDetailsTests` sikeres. Nem változott hálózati csomag vagy szerveroldali tárgyérték.
- Unity 6000.3.27f1 fordítás és Wiki protokoll-, tooltip-, paritás-, illetve Nexoria UI-validálás.
- A 30 szintes lista csúszkával végiggörgethető; három szintnél a csúszka eltűnik. A szintváltás és a korábbi keresési/rácsállapot megőrzése is ellenőrizve.
- Élő Unity/TLS kapcsolat a futó helyi szerverrel: +13-as Méregkard, valódi felszerelt modell, fejlesztési lista, a vízszintes csúszka mindkét végpontja és az eredeti Wiki-keret visszaállítása.
- Renderelt 1296×900, 1280×720, 2340×1080 és 1080×2340 nézetek: nincs olvashatósági vagy szövegátfedési hiba. A fekvő mobilnézet szintgombjai legalább 44 képpontos érintési célok. Fizikai telefonos teszt nem történt.

Bizonyítékok: `build/wiki-compact-sheet-20261129`, valamint a jelentés melletti `.evidence.json`. A tesztek a tárgyadatokat csak olvasták.

![Kompakt részletek valódi karaktermodellel](2026-11-29_wiki_compact_desktop.png)

![Álló mobilnézet](2026-11-29_wiki_compact_portrait.png)
