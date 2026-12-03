# Mission Studio – élő kazamatapróba, 2026-11-27

A teljes út sikeres: TLS-belépés, küldetésfelvétel, fizikai beléptetés a
kazamatapéldányba, párhuzamos célok valódi harccal, visszatérés az NPC-hez,
jutalomátvétel, ismételt kérés és valódi ki-/belépés utáni ellenőrzés.

## Talált és javított hiba

Az itteni 1-es térkép a `tarsia_daily_boss`, 512×512 helyi csempével.
A sablon korábbi 469/964 belépése és 477/972, illetve 482/972 megjelenési
pontjai kívül estek rajta. A futó szerver ezt ténylegesen elutasította:
23 kliensellenőrzésig jutott a próba, a küldetés megszakadt, teleport és
harc nem történt. A félkész térképpéldány törlődött.

A javított beépített kazamatamodul **v2**. Belépés: **134/176**;
normál ellenfelek: **142/184** körül; főellenség: **147/184**.
A térkép tényleges LZO attribútumadataiban a belépés és mind a hat
megjelenési cella járható, harcra engedélyezett, attribútumértéke 0.
A korábbi mentett modulok beállításai megmaradnak: azoknál a pontokat
a paraméterablakban kell a választott térképhez igazítani.

A javított próbában ugyanaz a tesztkarakter a tartósan megszakított
küldetést szabályosan újrafelvette. Csak a térképkötés változott; a natív
küldetéscsomag bájtról bájtra azonos maradt. A küldetés előrehaladását
nem írtuk át SQL-lel.

## Élő eredmény

- Pinned Unity **6000.3.27f1**, aktuális kliensforrásból fordított, külön
  batch Editor. A tényleges Mission napló áttekintő és megerősítő
  gombeseményei küldték a kéréseket a helyi natív szervernek.
- **81 sikeres ellenőrzés**, **8 támadási kérés**, **6 sebzéses visszajelzés**,
  **2 fizikai térképváltás**. Öt `103`-as ellenfél és egy `1091`-es boss
  a normál szerveroldali harci útvonalon halt meg.
- A két cél és a közös határidő az igazolt belépés után lett aktív.
  Az első cél 5/5-nél lezárult, miközben a boss célja még aktív maradt.
  A boss teljesítése után az időzítő megszakadt és a szerver kiléptetett.
- A naplóban a visszatérési cél, majd a jutalomra jogosult állapot és
  végül a teljesített állapot is igazolt.
- Yang: **1000 → 2000**. Tapasztalat: **0 → 500**. Ugyanezek az értékek
  maradtak egy új TLS-hitelesítéssel végzett valódi újrabelépés után.
- Az eredeti jutalomkérés visszajátszása nem adott újabb jutalmat.
- Közvetlen SQL-ellenőrzés: a tárca **2000 Yang**, a karakter **500 XP**;
  pontosan **egy** jogosult jutalomművelet és **egy** reward ledger sor.
  A tartós küldetés storage/runtime revíziója **14/22**, a checkpoint
  digest 32 bájtos. Az újrabelépett kliens teljesített küldetést olvasott.
- A `10000`-es privát térkép 16:19:02-kor létrejött, majd a visszatérés
  után, 16:19:28-kor törlődött a szervernapló szerint.
- A másolt világ többi karakterének tárgy-, tárca- és küldetéssorai a
  próba előtti pillanatképpel azonosak maradtak.

Bizonyítékok a `build/mission-studio-live` mappában:
`entry2-result.json` (eredeti belépési hiba), `fixed-result.json`,
`verified-result.json`, `fixed-unity.log`, `after-fix-server.log`.
Az SQL-ellenőrzést a `verify.py fixed` futtatása végezte.
A privát hitelesítési fájlok nem részei a kiadásnak.

## További lefuttatott ellenőrzések

- 42 szerkesztői teszt, tényleges Tk dialógusokkal; a végleges v2 modullal
  és a kiadásba csomagolt natív fordítóval is sikeres.
- A tesztekben a Studio által generált natív kazamatacsomag
  **84** vezérlő/runtime ellenőrzése sikeres, sikeres és időtúllépő úttal.
- 8 csomagkezelő regressziós teszt sikeres a kiadásba csomagolt fordítóval
  és a tesztcsomaghoz tartozó `mission_engine_package.example.json` bemenettel.
- A kiadott kazamataminta a javított v2 modulból újrafordult.
- A Database és LoginServer aktuális forrásból fordult; a tesztben használt
  teljes Release GameServer a második fejlesztési kör friss buildje.
- Unity runtime és Editor assembly fordítása sikeres; a tényleges élő
  próba is a pinned Editor által lefordított kódot használta.

A natív kazamata- és csomagtesztek meghatározott tesztadatokat várnak.
A felhasználói, öt ellenfelet tartalmazó mintával végzett közvetlen
meghívás ezért tesztadat-ellenőrzésen megállt; a megfelelő regressziós
bemenetekkel minden teszt sikeres. Az öt ellenfelet tartalmazó küldetés
helyes működését az élő harci próba igazolja.

## Környezet és határok

A próba külön másolt világban, új, kizárólag erre létrehozott karakterrel,
localhost 57820–57824 portokon futott. A másolatban az ellenfelek 1 HP-t,
0 ölési XP-t és 0 Yangot kaptak, hogy a küldetésjutalom és a harci
események egyértelműen mérhetők legyenek. Ez működési próba, a harci
nehézséget és a jutalomegyensúlyt nem minősíti.

A próba automatizált Unity UI- és hálózati futás volt `-batchmode
-nographics` módban. A 3D pálya megjelenését, kamerát, animációt és
kézi egérvezérlést ez a futás nem vizsgálta. A valós idejű időtúllépést,
partys belépést és szerver-újraindítás alatti futást nem próbáltuk ki élőben.

A teszt saját szerverfolyamatai leálltak; a meglévő `Server2-Local`
világot nem módosítottuk és nem állítottuk le. A szerver Git ága végig
`main`; a Unity munkatér meglévő `/main`, cs:236 állapota megmaradt.

Javított kiadás: `build/mission-studio-systems/release-live-final/MissionStudio`.
Archívum: `build/mission-studio-systems/MissionStudio-Systems-LiveVerified.zip`.
