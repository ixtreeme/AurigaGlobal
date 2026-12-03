# Kazamata élő teszt a normál Unity kliensben – 2026-11-27

A teljes belépés–harc–visszatérés–jutalomátvétel folyamat sikeres volt a normál `Metin2Client` jelenetben, valódi 3D megjelenítéssel. Visszalépés után is megmaradt a teljesítés és a jutalom. Ez Unity Editor Play Mode teszt volt a rögzített **6000.3.27f1** Editorral, nem önálló Windows Player build tesztje.

## Környezet és előkészítés

- Szerver: `D:/AurigaGlobal/LiveWork/AurigaGlobal`, végig `main`.
- Unity: `D:/Auriga-Unity6/SRC/AurigaUnity-20261103`; a meglévő UVCS ágon maradt. A tényleges `cm` állapot `/main`, cs236; ágváltás nem történt.
- A futó `Server2-Local` helyett elkülönített helyi másolat futott, saját SQL/DB/auth/game/p2p portokkal: 57820–57824.
- Tesztkarakter: `MD7f30ee7c`, PID 28, 100-as harcos. Szokásos karakterfejlődési adatok, katalógusból kiadott és a natív felszerelési szabályokkal felvett tárgyak, normál Nap elixír (E). Nem használtunk együtésesre gyengített ellenfeleket vagy sérthetetlenséget.
- A tesztfiók bejelentkezését egy csak Editorban működő, kizárólag a saját localhost tesztfiókot elfogadó előkészítő végezte. A karakterválasztás, küldetésindítás, mozgás, célzás, harc és jutalomátvétel a játék felületén történt. A megfigyelő csak állapotokat, csomagok darabszámát és képeket rögzített.
- Az előkészítés közben elmozdult karaktert a küldetés első indítása előtt visszaállítottuk az eredeti kezdőhelyére. A küldetés, a harc és a jutalom állapotát ez nem módosította.
- A teljes próba saját mintacsomagjának időkorlátja **15 perc** volt. Az alapmodul 5 perces beállítása nem változott. A sikeres menet eredményablaka **4:33**, **6 legyőzött ellenfél**, **0 játékoshalál** értéket mutatott. Az 5 perces lejárási ág külön, korábbi megjelenített próbákban ténylegesen lefutott.

## Normál ellenfelek és automatikus belépés

| Ellenfél | Darab | Szint | Normál HP | Normál regeneráció |
| --- | ---: | ---: | ---: | --- |
| Alfa farkas, race 103 | 5 | 4 | 182 | 6 másodperc / 7% |
| Démonkirály, race 1091 | 1 | 75 | 24 481 | 14 másodperc / 22% |

A harci prototípusok valamennyi mezőjét összevetettük az eredeti helyi adatok másolatával; a régi lokalizált névoszlopokat a karakterkódolás miatt külön kezeltük. A harci statisztikák, zászlók és egyéb játékszabályok változatlanok maradtak.

A Studio tényleges térképkatalógusa a 41-es térkép `town.json` / `setting.json` fájljából választotta a **700/700** helyi belépést. A kliens érkezési állapota ténylegesen `x=700, z=-700` volt. A koordinátamezőket nem gépeltük be. A megjelenítés 1920×1080 volt, a kazamatában több mint 300 aktív renderelővel.

## Végrehajtott játékmenet

1. Belépés a karakterrel, a küldetésadó kijelölése, a küldetés elfogadása és a belépési párbeszéd megadása.
2. Tényleges warp a térképfájlokból meghatározott pontra, a küldetésnapló automatikus bezárásával.
3. A normál Démonkirály legyőzése a kliens normál harcrendszerével. A folyamatos támadás közben két farkas is teljesült; a fennmaradó farkasokat a térképen megkerestük és megtámadtuk.
4. Szerveroldali célállapot: farkas **5/5**, főellenfél **1/1**. A megfigyelő **38 pozitív sebzéscsomagot** és **6 célpont-halálcsomagot** rögzített.
5. A szerver automatikusan visszavitte a karaktert a küldetésadóhoz; megjelent a sikeres kazamata eredményablaka. Az NPC újbóli megszólítása aktiválta a jutalmat.
6. A küldetésjutalom átvétele a Mission naplóban. A teljesített állapotban a további átvétel gombja inaktív lett.
7. Play Mode leállítása, új munkamenet, ugyanazon karakter visszatöltése és a napló újbóli megnyitása. A teljesített küldetés és a jutalom megmaradt.

| Ellenőrzés | Jutalom előtt, kliens | Jutalom után | Visszalépés után, kliens és SQL |
| --- | ---: | ---: | ---: |
| Yang | 1000 | 2000 | 2000 |
| XP | 180 | 680 | 680 |
| Küldetés | Jutalomra vár | Teljesítve | Teljesítve |
| Jutalomkönyvelés sorai | 0 | 1 | 1 |

A küldetésjutalom tehát pontosan **+1000 Yang és +500 XP**. A további 180 XP a hat normál ellenfélből származott. A jutalom előtti SQL karakter-XP még 150 volt egy késleltetett karaktermentés miatt; a jutalom utáni és a visszalépés utáni tartós adat is 680. A jutalomkülönbséghez a friss kliens küldetésállapotát használtuk, a tartósságot a visszalépés utáni SQL-lel ellenőriztük.

A többi karakter és fiók ellenőrzött tárgy-, pénztárca- és küldetésadata változatlan maradt. A jutalomkönyvelésben egy befejezett művelet szerepel, egyetlen ledger sorral.

## Javítások és ellenőrzésük

1. **Warp után nyitva maradó Mission napló:** a `Metin2ClientBootstrap.ClearGamePhaseState()` most a Mission ablak munkamenetét is törli. Így a régi kapcsolat nonce-a és az előkészített művelete nem marad a következő game-core kapcsolaton.
2. **Automatikus gyógyítás által kiéheztetett kazamatabelépés:** a `TypedLoot.cpp` tick sorrendjében a Mission runtime az új recovery commit indítása előtt kap lehetőséget a várakozó warp befogadására. Az aktív Nap elixírrel végzett tényleges belépés sikerült.
3. **Asztali folyamatos támadás elérése:** a Nexoria HUD kapott kijelölt ellenfélre kapcsolható automatikus támadás gombot és aktív állapotjelzést. Ez a meglévő kliens harcvezérlőt használja. A normál főellenfél elleni megjelenített harc ezzel sikerült.

Lefuttatott ellenőrzések:

- Natív Release GameServer újrafordítása: sikeres.
- `MissionStudioDungeonTests.exe` a saját elvárt mintacsomagjával: **84 ellenőrzés**, sikeres.
- A Unity runtime és Editor kód fordítása a rögzített 6000.3.27f1 Editorral, elkülönített forráspéldányon: sikeres.
- `Metin2MissionSessionResetValidator`: a tényleges bootstrap cleanup meghívásával ellenőrzi az ablak elrejtését, a függő művelet és a nonce törlését. Ugyanez a futás a valódi HUD létrehozásával, gombkattintással és `LateUpdate` meghívással a támadásgomb kapcsolását és állapotjelzőjét is ellenőrizte. Sikeres.
- A fenti teljes, megjelenített játékmenet, jutalomkönyvelés és visszalépés: sikeres.

## További megfigyelések és határok

- Egyes ablakok bezárása után a kattintás a világba is továbbjutott, és a karakter elindult. Ezt a bolt és a Mission napló bezárásánál is megfigyeltük. Ez a felületi hiba még nincs javítva ebben a körben.
- Az első jutalomigény általános „most nem végezhető el” választ kapott. Az NPC ismételt kijelölése és az igény megismétlése után a jutalom egyszer, helyesen jóváíródott. Az első elutasítás konkrét szerveroldali okát ez a futás nem különítette el; nem tekintjük bizonyított újabb recovery hibának.
- Play Mode leállításakor egyszer `METIN2_RECEIVE_LOOP_STOPPED` / `ObjectDisposedException` jelent meg. A tényleges harc és jutalomátvétel közben nem ez akadályozta a folyamatot; a leállítási naplózást ez a kör nem javította.
- Az új csomag hozzáadásának egyik korábbi próbája változatlan csomagverzióval történt. A szerver helyesen utasította vissza az eltérő tartalmat; ez nem bizonyított mentéskompatibilitási hiba. A sikeres teljes menet külön csomaggal és friss karakterrel futott.
- Önálló Windows Player build, további platformok és többjátékos csapatmenet ebben a körben nem volt tesztelve.

## Bizonyítékok és lezárás

- [Összesített, ellenőrzött eredmény](../../build/mission-studio-rendered-playable/verified-result.json)
- [Belépési pont forrásigazolása](../../build/mission-studio-rendered-playable/wizard-proof.json)
- [Megjelenített főellenfélharc](../../build/mission-studio-rendered-playable/boss-combat.png)
- [Teljesített küldetés és átvett jutalom](../../build/mission-studio-rendered-playable/mission-state-3-33056.png)
- [Jutalom előtti kliensállapot](../../build/mission-studio-rendered-playable/reward-ready-result.json)
- [Jutalom utáni kliensállapot](../../build/mission-studio-rendered-playable/completed-result.json)
- [Visszalépés utáni kliensállapot](../../build/mission-studio-rendered-playable/relog-result.json)
- [Visszalépés utáni SQL ellenőrzés](../../build/mission-studio-rendered-playable/sql-relog.json)
- [Unity regressziós eredmény](../../build/mission-studio-rendered-retry/session-reset-result.json)
- [Natív regressziós eredmény](../../build/mission-studio-rendered-final/native-regression.json)
- [Az 5 perces időkorlát tényleges lejárása](../../build/mission-studio-rendered-ui/timeout-result.json)

Az elkülönített szolgáltatásokat a saját folyamatkezelőjük állította le; az 57820–57824 portokon nem maradt figyelő szolgáltatás. Az eredeti Server2-Local öt korábbi szerverfolyamata tovább futott. Csak a saját tesztcsomagok 60, tartalomhash alapján ellenőrzött Unity nyelvi fájlját és generált meta fájlját távolítottuk el. A többi függő módosítást, a felhasználó mentetlen jelenetét és a korábbi Unity munkaterületeket megőriztük. A szerkesztő elrendezését visszaállítottuk, jelenetmentés, commit és push nem történt.
