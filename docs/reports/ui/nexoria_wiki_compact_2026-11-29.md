# Kisebb Wiki és a natív tárgybekötés ellenőrzése

Unity `/main`, **cs242**, Unity 6.3 `6000.3.27f1`; szerver Git `main`.

A Wiki arányosan képernyőt kitöltő méretezése helyett korlátozott asztali
ablakot használ. A felhasználó képéhez illő 1296×900-as ellenőrzésben a
teljes ablak **864,5×617,5 pixel**. A kategóriagombok és a belső tartalom is
kisebb lett. A nagy, névvel terhelt tárgykártyákat **64×64 forrásegységes
Nexoria tárgycellák** váltják, középre igazított ikonokkal. A név rámutatáskor,
az adatlap kattintáskor jelenik meg; a lista magyar név szerint rendezett.

## A hibásnak látszó tárgyak oka

A `costume.c28_*` és `regalia.c29_*` definíciókat a korábbi helyi kosztüm- és
pánttesztek hozták létre. A hozzájuk tartozó általános ikon és technikai név
került a nyilvános Wiki-listába. Ezzel párhuzamosan a kliens névtáblájából
több mint ötezer, a szerverkezelőben már ellenőrzött magyar név hiányzott.

A natív C++ katalóguskezelő most kizárja a dokumentált diagnosztikai és
alapértelmezett szerkesztői próbakódokat a Wiki közzétételéből. A lapazonosító
a közzétételi szabály változatát is tartalmazza, így a korábbi gyorsítótár
újratöltődik. A kliens ugyanezt a szabályt alkalmazza régebbi natív szerver
válaszára is. A definíciók és a már meglévő tárgypéldányok nem törlődnek.

**6438 ellenőrzött magyar névkulcs** került a kliensbe. A futó Wiki a natív
`(category, local)` azonosítót, `name_key` és `icon_asset` mezőket használja.
Nem fordítja vissza az azonosítót régi tárgyszámra. A használaton kívüli
Wiki-aliasbetöltő eltávolításra került; az általános, tárgycsaládot utánzó
ikon nem helyettesíti a Wiki valódi ikonját.

## Tényleges ellenőrzések

- A GameServer és a `WikiCatalogPolicyTests` újrafordult. A C++ közzétételi
  teszt, az `item_foundation_boundary` és a két protokollfejléc-teszt sikeres.
- Unity fordítás, eredeti Wiki-paritás és Nexoria UI-validátor: sikeres.
  A kisebb kereső-, tárgy-, útmutató- és szörnyoldalakon, valamint a vizsgált
  asztali és telefonos safe-area méreteken nulla kis felirat és nulla átfedés.
- Régi natív szerverválaszt utánzó csomaggal a kliensoldali szűrés is sikeres.
- Hitelesített helyi C++ szerverkapcsolat: **6644 közzétett tétel**, a korábbi
  7148-ból 504 diagnosztikai/próbabejegyzés nem jelenik meg.
- Mind a **960 közzétett kosztümhöz** feloldódik a valódi ikon és a magyar
  név. A tényleges cella rámutatási és kattintási eseménye ellenőrizve;
  a kattintás ugyanazt a natív kulcsot nyitja meg.
- Beran-Setaou ládája 49, a boss 95 zsákmánysort ad; a natív előnézet,
  források és fejlesztési receptek válasza továbbra is sikeres.
- A kazamataablak és az ESC menü meglévő validátora is sikeres.
- A külön tesztvilág leállt, az 57820–57824 portok felszabadultak.

Az élő adatlekérések és a 3D előnézet renderelése az Editorban, külön helyi
világgal történt. A felhasználó futó `Server2-Local` folyamatait nem indítottuk
újra; a kompatibilis kliensszűrés ezekkel is működik. Külön standalone build
és fizikai mobileszközös teszt nem futott.

[Gépi bizonyíték](nexoria_wiki_compact.evidence.json) ·
[Kisebb Wiki előnézete](../../../build/nexoria-wiki-compact-20261129/wiki-live-costumes-1296.png)
