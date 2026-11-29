# Wiki tárgybetöltés és verzióegyeztetés

Unity `/main`, **cs244**, Unity 6.3 `6000.3.27f1`; szerverforrás Git `main`.

A cs243 kliens rögtön a v2 katalógust kérte. A helyi csomagban továbbra is
a korábbi GameServer futott, amely az ismeretlen kérésverziót válasz nélkül
eldobta. A kliens emiatt időtúllépés után „A tárgykatalógus nem érhető el”
üzenetet mutatott. A korábbi teszt az új binárist külön világban ellenőrizte,
a ténylegesen futó helyi csomaggal való együttműködést nem fedte le.

## Javítás

- Az első v2 kérés válaszhiányakor a kliens két másodperc után v1-gyel
  újrakezdi a letöltést. Új kérésazonosítót használ; a korábbi kérés késve
  érkező válasza nem írhatja felül a betöltött katalógust.
- A további katalóguslapok és fejlesztési kérések a visszaigazolt verziót
  használják. Új játékkapcsolat ismét v2-vel egyeztet.
- Régebbi natív szerverrel a tárgyrács és a teljes receptlista használható.
  Hiányzó szintstatisztika helyett nem jelenítünk meg kitalált értékeket.

## A helyi kiadás

A teljes main GameServer a még függő natív kazamataátállást is aktiválja.
A helyi telepítés ennek konfigurációja és a korábban közzétett, változatlan
quest-pillanatkép miatt ezzel a binárissal nem indult. A próbát visszavontuk,
a működő core-okat visszaállítottuk. Az ideiglenesen előkészített konfigurációt
archiváltuk; az egyetlen, csak kommentekben eltérő Meley-forrást az eredeti
bájttartalommal helyreállítottuk. A közzétett quest-csomagot nem módosítottuk.

A Wiki helyi javítókiadása a ténylegesen telepített futtatókörnyezet forrás-
pillanatképéből és a main két Wiki-kezelőjéből, valamint három Wiki-segéd-
fejlécéből készült. A forráslista és az SHA-256 értékek az ellenőrzési mappában
lévő `runtime-build-manifest.json` fájlban szerepelnek. Ez a kiadás a Wiki v2
adatokat adja, a meglévő kazamaták futtatását megőrzi.

## Ellenőrzések

A verzió-visszaváltás, késői válasz, új kapcsolat, v1/v2 kódolás, Wiki-paritás,
megosztott tooltip és Nexoria-felület Unity-ellenőrzése sikeres.

A frissítés előtti, tényleges `Server2-Local` szerverrel végzett hitelesített
próbában **6644 tárgy**, a jelzett vért kategóriában **68 cella**, valamint
működő fejlesztési receptek jelentek meg v1-en. Külön tesztfiókot használtunk.

A telepített javítókiadás SHA-256 értéke:
`4f4424a119bc21e1955baff6a572c5e604f83bf04a1729cabab798df396e29be`.
Mindhárom korábbi core ezzel fut; a Database és LoginServer megmaradt.

Az új kiadással, ugyanazon a helyi kapcsolaton ismét sikeres a **6644 tárgy**
letöltése. A vért kategória **53 összevont cellát** tartalmaz, a megnyitott
fegyver adatlapján **10 natív fejlesztési szint** és statisztikái elérhetők.
Mindkét v2 felületkép olvashatósági ellenőrzése nulla kis feliratot és nulla
átfedést jelzett. A kiadás `WikiItemDetailsTests` golden-tesztje, a main négy
kapcsolódó natív ellenőrzése és a két Python protokollteszt is sikeres.

A fordítás köztes fájljai miatt megjelent Unity szabadhelyfigyelmeztetést az
általunk létrehozott köztes könyvtár eltávolításával rendeztük. A kész bináris,
natív tesztprogram, forrásmásolat, manifest és tesztjelentések megmaradtak.

A [gépi ellenőrzési adatok](nexoria_wiki_loading.evidence.json) rögzítik a pontos
kiadást és a sikeres teszteket. A szerveres próbák az Editorból a valóban futó
helyi csomagra kapcsolódtak; standalone és fizikai telefonos teszt nem futott.
