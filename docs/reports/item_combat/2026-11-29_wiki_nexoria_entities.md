# Nexoria megjelenés a Wiki ládáinál és szörnyeinél

A ládalisták, a főszörny-, szörny- és Metinkő-listák, valamint a részletes láda- és szörnyadatlapok a meglévő Nexoria felületi készletet használják. Az új elrendezés az aktív Unity 6000.3.27f1 projektben készült, a `/main` ágon.

## Megjelenés és használat

- A listák egységes kártyákat kapnak: külön név, zsákmányszám, előnézet és Nexoria „Részletek” gomb. A régi „Origin” gomb megszűnt.
- A kártyák legfeljebb két sor jutalmat mutatnak. A teljes lista a részletes adatlapon érhető el; a kártyán nincs külön, apró belső görgetősáv.
- A szörnyadatlap „Áttekintés” és „Zsákmány” fülre oszlik. A harcértékek, a faj és immunitások, illetve a hat ellenállás külön szakaszokban szerepelnek. A 3D előnézet önálló panelt kapott, a kamerakeretezés a széles modellek forgását is figyelembe veszi.
- A ládaadatlap „Tartalom” és „Beszerzés” fület kapott. A megszerzési forrásokból továbbra is megnyitható a kapcsolódó szörny vagy láda.
- A jutalmak egységes, 64×64 tervezési egységes Nexoria tárgyhelyeken jelennek meg, a mennyiségek megőrzésével. A teljes listát az oldal egyetlen függőleges görgetése kezeli. A tárgyhelyek megnyitják a meglévő natív tárgyadatlapot; a ládánál és szörnynél használt fülek 52 egység magasak.
- A betöltés, az üres zsákmánylista, a hiányzó droptábla és a nem elérhető adat külön állapot maradt. A nem tárgy jellegű jutalmak is keretezett, olvasható mezőt kapnak.

A natív tárgyazonosítók, katalógus, zsákmány- és ládajutalom-szabályok változatlanok. A meglévő szerverüzeneteket használjuk; ez a kör kliensoldali megjelenítési módosítás. A szörny statisztikáinak forrása továbbra is a projekt meglévő Wiki-adatkészlete.

Unity-verziókezelés: `cs:251` a `/main` ágon. A katalógus hash-e változatlan: `64ceb5703089a6ef6e004fe9fab97fd7ba9c00f10aecbf7bc5045829725ee02d`; a 247 mentett tárgypéldány állapotlenyomata is megegyezik a munka előtti állapottal.

## Elvégzett ellenőrzések

- Unity fordítás és a teljes `wiki-offline` validálás: protokoll, örökölt működési egyezés, javítások, Nexoria megnyitás, navigáció, 3D és tooltip-ellenőrzések.
- Natív `WikiItemDetailsTests`: sikeres, a szintadatok, alapértékek, bónuszok, árak és a csomagkódolás ellenőrzésével.
- `wiki-loading-live`: valódi TLS-kapcsolat a helyi CH99 szerverhez, elkülönített Wiki-tesztfiókkal. A Beran-Setaou ládájának 49 és a Szellem orkvezér 54 jutalombejegyzése teljes egészében megjelenik.
- A betöltött életerő és mind a hat ellenállás megmaradt; a 3D modell ténylegesen felépül. Az egyszerre látható szörnykártyák előnézetei korlátozott számban futnak.
- Egy zsákmánytárgy megnyitása és a tárgyadatlap bezárása visszaadja a szörnyoldalt; a fülek és a visszanavigálás működnek.
- 1296×900 asztali és 2340×1080 mobilos képarány biztonságos képernyőterülettel: renderelt képek és automatikus olvashatósági ellenőrzés. A végső képeken nem találtunk túl kis vagy egymásra csúszó feliratot. Fizikai mobilkészüléken és telepített mobilbuildben most nem futott próba.

Ez a helyi Unity Editor felületének és valódi hálózati adatfolyamának ellenőrzése volt; új játékmeneti harc- vagy ládanyitási tranzakciót nem indítottunk.

Gépi eredmények: [wiki_nexoria_entities.evidence.json](2026-11-29_wiki_nexoria_entities.evidence.json). Részletes helyi kimenetek: `build/wiki-entities-20261129`.

![Ládák](images/2026-11-29_wiki_nexoria_chests.png)

![Főszörnyek](images/2026-11-29_wiki_nexoria_bosses.png)

![Szörny áttekintése](images/2026-11-29_wiki_nexoria_monster_overview.png)

![Szörny zsákmánya](images/2026-11-29_wiki_nexoria_monster_loot.png)

![Immunitások és ellenállások](images/2026-11-29_wiki_nexoria_monster_traits.png)

![Láda tartalma](images/2026-11-29_wiki_nexoria_chest_contents.png)

![Mobilos nézet](images/2026-11-29_wiki_nexoria_monster_phone.png)
