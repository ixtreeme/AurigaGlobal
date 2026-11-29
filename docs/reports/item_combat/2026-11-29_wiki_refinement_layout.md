# Wiki: tagolt fejlesztési adatok és anyagtáblázat

A nagyobb 3D előnézetet függőleges, kék elválasztó választja el a jobb oldali adatoktól. A kompakt ablak mérete megmaradt.

A fejlesztési cél, Yang-költség, sikeresély és sikertelenségi következmény külön, rögzített összefoglalóba került. Egy receptnél csak az anyaglista görgethető; az összefoglaló és az oszlopfejléc helyben marad. Több alternatív recept esetén az összes változat külön csoportként érhető el.

Az anyaglista visszafogott, váltakozó sorháttérrel, ikon és név oszloppal, valamint jobbra igazított darabszámokkal jelenik meg. A sorokból továbbra is megnyitható az anyag adatlapja, hoverre natív tooltip jelenik meg. Asztalon a jelzett +11-es Méregkard négy anyaga egyszerre elfér; a mobilos sorok nagyobb érintési felületet tartanak.

## Ellenőrzések

- Natív `WikiItemDetailsTests`: sikeres. Csomagformátum, szerveroldali érték és játékszabály nem változott.
- Unity 6000.3.27f1 fordítás; Wiki protokoll-, tooltip-, paritás- és Nexoria UI-validátorok sikeresek.
- Élő Unity/TLS kapcsolat: +11-es és +13-as Méregkard, a valódi natív költség/esély és az összes anyag darabszámának ellenőrzése, működő 3D előnézet, szintcsúszka és bezárás utáni visszaállás.
- Mobilos túlcsordulásnál a listát ténylegesen az aljáig görgettük, és ellenőriztük, hogy a fejléc nem mozdul el.
- 1296×900, 1280×720, 2340×1080 és 1080×2340 renderelt nézetek: nincs olvashatósági vagy szövegátfedési hiba. Fizikai telefonos próba nem történt.

Bizonyítékok: `build/wiki-refinement-table-20261129` és a jelentés melletti `.evidence.json`. A próba csak a natív katalógust olvasta.

![A jelzett +11-es fejlesztési lista](2026-11-29_wiki_refinement_desktop.png)

![Görgetett mobilos anyaglista, rögzített fejléccel](2026-11-29_wiki_refinement_phone.png)
