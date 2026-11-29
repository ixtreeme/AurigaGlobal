# Wiki: görgetés az üres részeken és egyértelmű visszalépés

A Wiki közös görgetőfelülete és a szöveges oldalak külön görgetője átlátszó, egéreseményt fogadó hátteret kapott. Korábban csak a gyermekeik, például a tárgyikonok adtak találatot a Unity felületi eseménykezelésének; a maszk önmagában nem fogadott találatot. Emiatt a kártyák hátterén, a rács üres részén és a kategóriák közötti réseken nem jutott el a görgetés a megfelelő vezérlőhöz.

A közös javítás érinti a Wiki kategóriáit, keresési találatait, felszerelés- és kosztümrácsait, láda- és szörnylistáit, részletes adatlapjait és szöveges oldalait. A letiltott belső jutalomrács továbbra is a teljes oldal aktív görgetőjére adja tovább a görgő- és húzási eseményeket. A többi Nexoria ablak által használt `Metin2NexoriaKit.Scroll` már rendelkezett ilyen háttérrel; azt nem kellett módosítani.

A részletes láda- és szörnyoldalakon a fülek mellett külön, 52 tervezési egység magas **‹ Vissza** gomb jelenik meg. A bal oldali visszalépés is nyilas feliratot kapott. A navigációs előzmények elmentik az előző oldal görgetési helyzetét és részletfülét; visszatéréskor a helyzet visszaáll. A fokozatosan épülő listánál megvárjuk, hogy elég sor elkészüljön, így az elmentett pozíció nem szorul vissza a lista tetejére. A kezdőlapra történő visszalépésnek is van működő útvonala.

Unity-verziókezelés: `cs:252`, `/main`, az aktív Unity 6.3 munkaterületen.

## Ellenőrzés

- Unity 6000.3.27f1 fordítás és teljes `wiki-offline` ellenőrzés: sikeres.
- Új `Metin2WikiInteractionValidator`: a valódi `GraphicRaycaster` találatából indít görgő-, kattintás- és húzási eseményeket az eseményhierarchián keresztül. Kártyaháttér, üres tárgyrács, kategóriarés, statisztikai oldal, belső jutalomrács és szöveges oldal esetén ellenőrzi az elérhetőséget. A görgethető oldalak tényleges elmozdulását is méri.
- A visszanyílra való kattintás visszaadja az eredeti kategóriát, alkategóriát és a lista pozícióját, egy tervezési egységen belüli pontossággal. A listáról a kezdőlapra való visszalépés is sikeres. A tárgygombok elérhetősége megmaradt.
- Ugyanezek a beviteli próbák 1296×900 asztali és 2340×1080 mobilos képarányon is lefutottak, utóbbin biztonságos képernyőterülettel.
- `wiki-loading-live`: a teljes beviteli ellenőrzés sikeres a valódi helyi szerver katalógusával és Wiki-tesztfiókkal is. Ezután a Szellem orkvezér 3D modellje és natív zsákmánylistája is betöltött.
- Natív `WikiItemDetailsTests`: sikeres. A hálózati csomagokhoz és a szerver játékszabályaihoz ez a javítás nem nyúl.
- A két élő képernyőkép olvashatósági ellenőrzése sikeres; a képeket megtekintettük. Fizikai egérrel vagy telefonnal végzett kézi próba és külön telepített kliensbuild most nem készült; az egér- és érintéses húzást Unity-eseményekkel teszteltük.

Gépi bizonyíték: [wiki_scroll_back.evidence.json](2026-11-29_wiki_scroll_back.evidence.json). Részletes kimenetek: `build/wiki-input-20261129`.

![Visszalépés a részletes oldalon](images/2026-11-29_wiki_back_desktop.png)

![Mobilos elrendezés](images/2026-11-29_wiki_back_phone.png)
