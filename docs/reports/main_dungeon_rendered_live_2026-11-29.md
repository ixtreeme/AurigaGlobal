# Összevont main – normál, renderelt kazamatateszt

2026. november 29., Europe/Bratislava. **A Sárkány barlang belépéstől a jutalom jóváírásán és kilépésen át az újrabelépésig sikeresen teljesült.**

## A sikeres menet

| Ellenőrzés | Megfigyelt eredmény |
|---|---|
| Belépés | Normál NPC-párbeszéd; a 60–100-as szintkorlát érvényesült; 1 Csavart kulcs tartósan levonva |
| Példány | 208-as alaptérkép, 2080001-es privát példány; a beállított belépési ponton jelent meg a karakter |
| Feladatok | Mind a négy, eredeti erősségű metinkő elpusztult |
| Fázisváltás | A negyedik kő után Beran-Setaou sebezhetővé vált |
| Boss | A normál, 3 000 000 HP-s sárkány rendes kliensbeli támadásokkal elesett |
| Eredményablak | 8:43; 0 halál; 5 legyőzött cél; S értékelés; 4 675 000 összes sebzés |
| Jutalom | Összesen 5520 XP és +1476 Yang; a Yang-egyenleg 2000-ről 3476-ra nőtt |
| Zsákmány | 51 új, tartós tárgypéldány / 234 darab a halmokban; köztük 1 Beran-Setaou-láda (`8:434`) |
| Kilépés | Az eredményablak első Kilépés kattintása visszavitt a 219-es előtérbe |
| Újrabelépés | Normál menü → Karakter csere → Játék indítása; a tárgyak és egyenleg megmaradtak |
| Tartós mentés | A 300 másodperces karaktercache kiírása után SQL-ben is 5520 XP, 3476 Yang és pontosan 1 teljesítés szerepelt |
| Duplikáció | A zsákmány tárgyazonosítói, darabszámai és az egyszeri teljesítés az újrabelépés után változatlanok |

A zsákmányt a normál szerver automatikusan jóváírta; a kliens eredményablaka „Jóváírt zsákmány” állapotot mutatott. A ranglista 526 másodpercet tárol, a kliens eredményablaka 523 másodpercet mutatott.

## Környezet és a normál erősség igazolása

- Szerver: Git `main`, `5524a057` és a már meglévő natív kazamata-munkapéldány. Ebben a körben nem módosult szerveres játékmenetkód. A futtatott GameServer.exe SHA256-azonos a main korábban elkészült buildjével.
- Unity: az összevont `/main`, cs238; a teszt alatt talált kliensjavítás cs239. Unity 6.3 `6000.3.27f1`, Windows, normál Editor Play Mode, teljes 1920×1080-as 3D rendereléssel. Ez nem headless vagy közvetlen protokollos harci teszt volt.
- Előkészített helyi tesztkarakter: `MDeb7da9d1`, PID 31, 100-as harcos, P-s képességek, a meglévő katalógus szint- és kasztellenőrzésén átengedett PvE-felszerelés. Rúnakard +9, Aurora vért +9 és a jegyzett felszereléslista szerepel az evidence JSON-ban. Az előkészítés nem szintezés- vagy gazdaságteszt.
- A HP- és SP-elixíreket a valódi leltár és visszatöltési ablak gombjaival kapcsoltam be; a tartós töltetük ténylegesen fogyott.
- `test_server=0`, a tesztkarakterhez nincs GM-bejegyzés. A munkamenet parancsnaplójában nincs gyengítő, ölő vagy tárgyadó GM-parancs.
- A boss és mind a négy metinkő teljes `mob_proto` sora a teszt előtt és után azonos. HP, sebzés, védelem és regeneráció sem változott. A boss 3 millió, a kövek egyenként 250 ezer HP-val futottak.
- Elkülönített `build/mission-studio-live/world` csomag, saját adatbázis és 57820–57824 portok. A valódi `Server2-Local` telepítés adatait nem módosítottam. A tesztcsomag lejárt localhost TLS-tanúsítványát megújítottam, a hostname- és pinellenőrzés megmaradt.

Az első, kevésbé megfelelő felszerelésű 100-as karakter mind a négy követ leverte, de a boss regenerációját alig haladta meg a sebzése; ezt nem számítottam sikeres teljesítésnek. A fenti eredmény a belépéstől újraindított második menethez tartozik. Egy külön 120-as előkészítő karaktert a normál felső szintkorlát helyesen elutasított.

## A teszt közben javított hiba

Aktív automatikus HP-ital mellett az SP-ital előnézetének kérése ütközhet egy háttérben mentődő visszatöltéssel. A szerver ilyenkor a kért palack kiválasztása előtt elutasító választ adhat. A kliens a másik vagy hiányzó tárgyazonosító miatt eldobta ezt a választ, és örökre betöltési állapotban hagyta az ablakot.

A `Metin2TypedRecoveryWindow` most megjeleníti az elutasítást, feloldja a várakozást, és a Frissítés gombbal az eredetileg kijelölt palackot kéri újra. Ettől nem válik használhatóvá ellenőrizetlen tárgy. Az idegen tárgyhoz tartozó sikeres előnézetet továbbra is figyelmen kívül hagyja. A csomagformátum és a szerveres engedélyezési szabályok változatlanok.

A javítás, a regressziós esetek és a külön `recovery-window-offline` ellenőrzési belépési pont a Unity `/main` **cs239** változatkészletében vannak. A korábbi összesített tesztmód megmaradt.

## Ténylegesen lefutott ellenőrzések

- Windows Unity scriptfordítás a nyitott 6000.3.27f1 Editorban: sikeres.
- `Metin2TypedRecoveryValidator`: **3228 ellenőrzés**, sikeres. Tartalmazza az Invalid/Denied/Busy/Stale/Failed válasz utáni újrapróbálást és az idegen sikeres válasz kizárását.
- `Metin2TypedAutomaticValidator`: **3161 ellenőrzés**, sikeres.
- Újrafordított natív `automatic_runtime`, `automatic_recovery`, `recovery_schedule`: **3/3 sikeres**.
- A fent részletezett tényleges, renderelt szerver–kliens játékmenet, a kilépés, karakterváltás és az SQL mentés ellenőrzése: sikeres.
- A saját tesztfolyamatok leálltak; mind az öt saját port felszabadult. A Unity Editor nyitva maradt, Play Mode leállítva.

## Nyitott megjegyzések és hatókör

- A Beran-Setaou-láda tooltipje még technikai katalógusnévre esik vissza. Ez megjelenítési/lokalizációs hiba; a láda átvétele és mentése sikeres.
- Az elsőként indított tág `recovery-offline` ellenőrzés egy korábbi `Metin2TypedBookAidsValidator` gombkeresésénél megállt. A célzott visszatöltési és automatikusital-ellenőrzés utána külön, sikeresen lefutott; a teljes összesített csomagra nem állítok sikeres eredményt.
- Ez egyetlen kazamata egyfős sikeres útja. A többi 14 átvezetett dungeon, parti, időtúllépés, véletlen bónuszboss, mobilos eszköz és külön standalone build teljes élő tesztje nem része ennek az eredménynek.

## Bizonyítékok

- [Összesített, titkok nélküli evidence JSON](main_dungeon_rendered_live_2026-11-29.evidence.json)
- [Normál győzelmi eredményablak](../../build/main-dungeon-live-20261129/normal-completion.png)
- [Újrabelépés után ellenőrzött jutalomláda](../../build/main-dungeon-live-20261129/persisted-reward-inventory.png)
- Részletes helyi pillanatképek: `build/main-dungeon-live-20261129/run2/`, különösen `before-entry.json`, `rewards-received.json`, `after-relogin.json`, `after-cache-flush.json`, `persistence-verification.json`, `reward-items.json`, `combat-audit.json`.

A privát fixture- és kapcsolatfájlok nem részei a jelentésnek.
