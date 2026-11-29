# Nexoria Wiki – natív kliensbekötés

Az eredeti `D:/Nexoria UI/Wiki/Nexoria_Wiki.psd` felülete a játékban az
**ESC → Wiki** útvonalon nyitható meg. Unity Version Control: `/main`, **cs241**;
Unity 6.3 `6000.3.27f1`. A szerver munkapéldánya Git `main` maradt.

A kereső, pontos keresés, tíz kategória, alkategóriák, kezdőlap, visszalépés és
bezárás/újranyitás a meglévő natív Wiki vezérlőjét használja. A tárgyoldalak,
fejlesztési receptek, beszerzési források, ládák és szörnyek zsákmánylistái,
kattintható tárgyhivatkozásai és 3D előnézetei megmaradtak.

A Photoshop-export az eredeti keretet, keresőmezőt és kategóriaállapotokat
emeli át. A terv példakategóriái, tárgyai, cikkszövege és frissítési dátuma
nem kerültek a kliensbe. A forrás PSD hash-e változatlan; az összes korábbi
ablak manifestbejegyzése változatlan maradt.

Az új megjelenítés a már meglévő C++ `TypedWikiCatalog` és `TypedWikiSources`
kezelőket, valamint a hozzájuk tartozó Unity kódolókat és bootstrap-kezelőket
használja. Nem vezettünk be új csomagformátumot vagy párhuzamos Wiki-adattárat.
Az útmutatók a meglévő lokalizált szövegekből, a szörnyek kiegészítő metaadatai
a meglévő kliensoldali Wiki-erőforrásokból származnak. Ezek tartalmi
újraírása és a hiányzó tárgyfordítások pótlása nem része ennek a bekötésnek.

A hosszú útmutatószövegek magassága most követi a valódi sortörést és az
olvasható betűméretet. A felsorolásjelek nem fedik a sor első betűjét.
A részletoldalak címe a kiválasztott tárgyat vagy szörnyet követi, és új
oldal megnyitásakor a görgetés a tetejéről indul.

## Ténylegesen lefuttatott ellenőrzések

- Unity fordítás; eredeti `Metin2WikiParityValidator`; új Nexoria Wiki UI-validátor:
  sikeres. Keresés, kategóriák, részletoldalak, zsákmány, 3D modell csatolása,
  előzmények és ablak-életciklus ellenőrizve.
- 1920×1080, 1280×720 és 2340×1080 telefonos safe-area elrendezés:
  a vizsgált oldalakon nulla túl kicsi felirat és nulla szövegátfedés.
- `dungeon-offline`: sikeres; a nyolcsoros ESC menü és a kazamatafelületek
  meglévő ellenőrzései is lefutottak.
- `TypedProtocolHeaderTests.py`: 2 teszt sikeres; CTest
  `item_foundation_boundary`: sikeres.
- Valódi, hitelesített helyi C++ GameServer-lekérések: **7148 katalógustétel**,
  Beran-Setaou-láda **49 zsákmánysorral**, Beran-Setaou **95 zsákmánysorral**;
  előnézet, források és fejlesztési receptek válasza ellenőrizve. Minden
  zsákmánysorhoz létrejött a kattintható tárgyvezérlő. A boss tényleges 3D
  modellje szerepel az Editorból renderelt előnézetben.
- A saját helyi tesztfolyamatok leálltak, az 57820–57824 portok felszabadultak.

Az élő ellenőrzés valódi szerverkapcsolattal, az Editor normál UI-komponenseivel
történt. Külön standalone kliensbuild és fizikai mobileszközös teszt nem futott.

[Gépi bizonyíték](nexoria_wiki.evidence.json) ·
[Valódi bossoldal előnézete](../../../build/nexoria-wiki-20261129/wiki-live-boss-1920.png)
