# Wiki: tárgyak alaptulajdonságai a tooltipben

A Wiki tárgyrácsának, keresésének és zsákmányhivatkozásainak tooltipje a natív +0 állapotot mutatja: szintkövetelmény, kaszt- és nemi megkötés, fizikai és mágikus támadás/védelem, alapbónuszok és eladási ár. A tizedes bónuszok a közös natív formázót használják.

A részletes értékek a meglévő GC205 v2 / GC227 adatból érkeznek. Csomagváltoztatás és új szerveroldali lekérdezés nem kellett. A kliens csak legalább 120 ms hover után kér adatot; legfeljebb 128 tárgy alapállapotát tárolja. A már megnyitott tárgyablak adatait is felhasználja. Katalógusváltás törli a korábbi gyorsítótárat. A késve érkező válasz nem nyitja újra az elhagyott tooltipet. Mobilon továbbra is koppintás nyitja az önálló, szintenkénti tárgyablakot.

## Ellenőrzés

- Unity 6000.3.27f1 fordítás és a Wiki protokoll-, tooltip-, paritás- és Nexoria UI-validátorai sikeresek.
- A natív `WikiItemDetailsTests` sikeres. A régi közös Wiki-tesztminta még 144 bónuszdefiníciót tartalmazott; az előző Razi bővítés 177 elemére frissült. A tárgyállapotok és receptek bájtjai változatlanok; csak az új regiszterelemek, a hozzájuk tartozó hash és csomaghosszak változtak.
- Élő Unity/TLS kapcsolat a futó helyi szerverrel: hideg hover utáni adatbetöltés, minden nem nulla natív támadó- és védőérték, az alapbónuszok pontos formázása, két másodperces folyamatos hover, kilépés utáni eltűnés, azonnali gyorsítótáras újranyitás és késői válasz utáni zárva maradás. A külön tárgyablak szintenkénti adatbetöltése is sikeres.
- A vizuális teszt az éles tooltip-komponenst külön, rögzített helyű kamerás képen ellenőrzi; az Editor Game nézetének egérkoordinátái eltérnek a tesztkép felbontásától.
- Az élő ellenőrzés eredménye és a képek a `build/wiki-basic-tooltip-20261129` könyvtárban találhatók. Fizikai telefonos próbát nem futtattunk.

Az eredeti szerveroldali Mission Studio- és kazamatamódosítások megmaradtak.

![Natív +0-s tárgyadatok a Wiki tooltipjében](2026-11-29_wiki_tooltip_basics.png)
