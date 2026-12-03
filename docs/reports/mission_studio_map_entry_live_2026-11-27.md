# Élő kazamatapróba automatikus belépési ponttal – 2026-11-27

**Sikeres teljes út, 84 élő kliensellenőrzéssel:** térképfájlból készített
küldetés, TLS-belépés, kazamatába érkezés, párhuzamos célok harccal,
visszatérés, jutalomátvétel, ismételt jutalomkérés és valódi újrabelépés.

## Az automatikus pont bizonyítása

A tényleges Mission Studio varázsló a kiadott alkalmazás térképfájljaiból
olvasta ki a **41-es `metin2_map_main_razor93`** térkép belépését.
A térkép kiválasztása a valódi Tk választó eseményével történt. Belépési
X/Y mezőt nem töltöttünk ki. A létrejött szerkesztői dokumentumból a
kiadásba csomagolt natív fordító készítette a szerveren futó csomagot.

- `town.json → spawn`: **700/700** helyi csempe.
- `setting.json → base_position`: **921600/204800** világkoordináta.
- Számított érkezés: **991600/274800** világkoordináta.
- A szerver főkarakter-csomagjában kapott tényleges érkezés:
  **991600/274800**, pontos egyezés, még a harci mozgás előtt.
- A szerver a **410000** privát térképet hozta létre a 41-es alaptérképből.

Ez a pont eltér a kazamatasablon korábbi 1-es térképének alapértékétől;
így a próba a kiválasztott térkép fájl szerinti pontját is megkülönbözteti.
A csomagolt és a tesztvilágban használt térképfájlok bájtról bájtra
azonosak. A belépés és mind a hat ellenfél megjelenési cellájának
tényleges szerverattribútuma 0: járható, harcra engedélyezett helyek.

## Lefutott játékfolyamat

1. Új, kizárólag erre létrehozott tesztkarakter hitelesítése és belépése;
   a küldetés felvétele a tényleges Unity Mission napló gombeseményeivel.
2. A megbízás elfogadása után valódi térképváltás a privát példányba.
   Az érkezési pont külön ellenőrzése után egyszerre aktív lett az öt
   normál ellenfél célja, a boss célja és a közös határidő.
3. **Öt `103`-as ellenfél és egy `1091`-es boss** legyőzése a szerver normál
   harci útvonalán: **9 támadási kérés**, **6 sebzéses visszajelzés**,
   mind a hat célpont halála igazolt. Az első cél 5/5-nél lezárult,
   miközben a boss még hátravolt.
4. A boss után mindkét cél teljesült, az időzítő megszakadt, majd a
   szerver visszavitte a karaktert az NPC-hez. Összesen **2 fizikai
   térképváltás** történt. Az eredeti 41-es térképen a visszatérési pont
   SQL-ben is **986600/269100** maradt.
5. A visszatérési cél teljesítése után a napló jutalomra jogosult állapotot
   kapott. A tényleges áttekintő és megerősítő művelet átvette a jutalmat.
6. Yang: **1000 → 2000**, XP: **0 → 500**. A küldetés teljesített állapotba
   került. Az eredeti jutalomkérés visszajátszása nem adott újabb jutalmat.
7. Új TLS-hitelesítéssel végzett valódi újrabelépés után is teljesített
   küldetés, **2000 Yang** és **500 XP** érkezett a szervertől.

Közvetlen SQL-ellenőrzés is megerősítette az összegeket és a pontosan
**egy** jogosult jutalomművelethez tartozó **egy** reward ledger sort.
A küldetés storage/runtime revíziója **11/19**; a checkpoint digest
32 bájtos. A többi karakter tárgy-, tárca- és küldetéssorai a próba előtti
pillanatképpel azonosak maradtak.

A szervernapló szerint a privát példány 16:51:33-kor létrejött, majd a
visszatérés után, 16:52:00-kor törlődött. A saját tesztszolgáltatások a
bizonyítékok mentése után leálltak.

## Bizonyíték és környezet

Mappa: `build/mission-studio-map-entry-live`.

- `wizard-proof.json`: a térképválasztó szövege, a kiolvasott pont és a
  két térképfájl SHA-256 értéke.
- `dungeon-studio.json`, `bundles/`: a ténylegesen futtatott szerkesztői
  dokumentum és natív csomag; küldetésazonosító:
  `quest.79e614a9ea0a4c2bb609cd8143aeb8a4`.
- `automatic-entry-result.json`: 84 sikeres élő kliensellenőrzés,
  várt és tényleges érkezési pont, jutalom, újrabelépés és futási szakaszok.
- `verified-result.json`: SQL-ellenőrzés, visszatérési hely és
  priváttérkép-életciklus. `private-map-lifecycle.log`: a két naplósor.
- `automatic-entry-unity.log`, `unity-source-sha256.json`: a pinned Unity
  **6000.3.27f1** futás és az aktuális források azonosítói. A frissített
  élő ellenőrző külön vizsgálja az automatikus érkezés pontos helyét.

Az aktuális Unity-források a külön validációs projektbe kerültek;
csak az élő ellenőrző változott az előző snapshot óta. A pinned Editor
fordítása és a teljes futás 0 kóddal zárult. A GameServer binárisa
hashazonos a friss teljes Release builddel; a buildhez rögzített 45
szerverforrás is változatlan.

Az automatizált Unity-futás `-batchmode -nographics` módban, tényleges
TLS hálózati kapcsolatokkal és Mission UI gombeseményekkel történt.
A külön tesztvilág ellenfelei 1 HP-val, 0 ölési XP-vel és 0 Yanggal
futottak, hogy a küldetésjutalom elkülönítve legyen mérhető. A küldetés
előrehaladását és jutalmát a próba nem írta SQL-lel.

A 3D megjelenítés, kamera, animáció és kézi egérvezérlés ebben a futásban
nem vizsgált. Az időtúllépő út és szerver-újraindítás most nem futott élőben.
A teszt localhost portjai 57820–57824; az eredeti `Server2-Local` világot
és a felhasználó nyitott Unity-jelenetét nem módosítottuk.
A szerver Git ága végig `main` maradt.
