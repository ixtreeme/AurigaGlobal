# A teljes MOB rendszer típusos átalakításának felmérése

Dátum: 2026-11-27.

**A jelenlegi kód alapján a teljes, helyben játszható átállás becsült ráfordítása 40–60 fejlesztői munkanap, azaz 320–480 munkaóra. Egy fejlesztővel, heti öt teljes munkanappal ez körülbelül 8–12 hét. Tervezési tartalékkal 45–70 munkanapot, körülbelül 9–14 hetet érdemes biztosítani.**

A becslés a szervert ismerő, C++ és Unity feladatokat egyaránt végző fejlesztőre, a meglévő eszközökre és AI-segítség használatára vonatkozik. Nyolcórás munkanapokkal számol; nem a chatben eltelt időt vagy autonóm háttérfutást jelenti. A becslés bizonyossága közepes: a függőségek mérhetők, de nincs ehhez az átálláshoz mért fejlesztési sebesség és teljes, élő adatbázisból készített tartalomleltár. Az alsó és felső érték munkabontásból származó szakmai becslés, nem statisztikai garancia.

## A teljes átállás tartalma

Az „item rendszerhez hasonlóan típusos” cél itt az alábbiakat jelenti:

- Saját, ellenőrzött `MobKey` azonosító és MOB-katalógus, típusos definíciókkal és profilokkal. A prototípus, a világban élő példány VID-je és a megjelenítés azonosítója külön fogalom.
- Típusos stat-, viselkedés-, interakció-, mozgás-, skill- és jutalomadatok, ellenőrzött kapcsolatokkal. A mostani harci szabályok és játékmenet megőrzése.
- SQL-séma, betöltő, változat- és tartalomellenőrzés, egyszeri offline adatkonverzió, valamint az aktív régi MOB-protoút kivezetése.
- Spawn, respawn, csoportok, AI, harc, halál, jutalom, quest, Mission, dungeon, NPC-szolgáltatás, társ, hátas és polymorph integráció.
- Szinkronban módosított szerver- és Unity-protokoll, szerverből előállított publikus katalógus, név-, wiki- és modellfeloldás.
- Szerkesztői és csomagkészítő eszközök, automatikus ellenőrzések, helyi átállás és valódi Unity-játékpróbák.

A becslés a jelenlegi működés átvitelét tartalmazza. Új AI, új harcmag, új bossmechanikák, új grafikai tartalom és az összes történeti forrás fizikai kitakarítása külön feladat. A későbbre elmentett CH/zone/worker-pool architektúrát ez az átállás nem vezeti be. Távoli éles telepítés és további platformokra készített Unity-build nincs ebben az időkeretben.

## A jelenlegi állapot

Az item rendszer mintája már használható. Az `ItemKey` külön, validált kategória- és helyi azonosítót tartalmaz; az itemkatalógus forrásmodelljének jelenlegi sémaverziója 56. Létezik típusos SQL-betöltés, explicit wire-kódolás, runtime-integráció és Unity-validáció. Ezek mintái és közös infrastruktúrája csökkentik a MOB-átállás munkáját. A korábbi item-jelentésekben szereplő teszteredmények történeti bizonyítékok; ebben a felmérésben nem futottak újra.

A MOB runtime ugyanakkor továbbra is `TMobTable`, `CMobManager` és numerikus vnum köré épül. Az ECS-ben már külön AI-, spawn- és példányállapotok vannak, tehát az ECS-átállást nem kell elölről kezdeni. A `MobDataRef` viszont még `CMob*` és `uint32_t vnum` kapcsolatot tárol. A `CHARACTER_MANAGER` spawnfüggvényei, a regenek és a MOB-csoportok ezt használják.

| Felmért felület | Mért állapot | Következmény |
|---|---:|---|
| `TMobTable`, `CMobManager`, `MobDataRef`, `GetMobTable(` | 152 találati sor, 45 szerverforrás-fájl | Közvetlen prototípusfüggőségek |
| `SpawnMob...(` és `SpawnGroup...(` | 179 találati sor, 35 szerverforrás-fájl | A spawnfelület több játékrendszer közös belépési pontja |
| `GetRaceNum(`, `GetMobVnum(`, summon/resurrection mezők | 187 találati sor, 57 szerverforrás-fájl | Az azonosítóhasználatot szemantikailag is szét kell választani |
| A fenti három keresés uniója | 94 külön szerverforrás-fájl | Vizsgálati kör; nem 94 bizonyítottan átírandó fájl |
| Helyi csomag JSON-állományai | 517 fájl, közülük 259-ben `vnum` mező | Gépi tartalomkonverzió és hivatkozásellenőrzés szükséges |
| A `vnum` mezőt tartalmazó csomagfájlok eloszlása | 142 a `map`, 112 a `dungeon` alatt | A világspawn és a dungeonadatok külön konverziós felületet adnak |
| Helyi `group.json` | 926 csoport | A csoportazonosító és a tagok MOB-kulcsa külön típus legyen |
| Unity `Metin2MobNames` / `Metin2WikiMobData` hivatkozások | 41 sor, 11 runtime C#-fájl | A név- és wikiadatok forrását is át kell állítani |
| Unity `Metin2RaceCatalog` / `Metin2RaceDataCatalog` hivatkozások | 109 sor, 13 runtime C#-fájl | A megjelenítés feloldása több helyen kapcsolódik race ID-hoz |

A fájlhalmazok átfedik egymást. A szerverkeresések a `GameServer`, `Database` és `common` C++ fájljaira, a Unity-keresések az `Assets/Metin2/Runtime` C# fájljaira korlátozódtak. A keresések kommentet vagy történeti kódrészletet is találhatnak, és a dinamikus vagy más néven tárolt hivatkozásokat nem fedik le teljesen. A csomagban megtalált JSON-ok jelenléte önmagában nem igazolja, hogy mindet betölti a futó szerver.

A Unity workspace gyökerében levő `mob_proto.csv` pillanatkép 2044 sort és 81 oszlopot tartalmaz. Ebből 916 sor monster, 711 NPC, 155 stone, 110 warp, 14 door, 2 building és 136 goto típusú; a monster sorok közül 192 bossrangú. Ez a helyi CSV állapota, nem az élő `player.mob_proto` teljes vagy hiteles leltára. A fájlban 128 nem nulla summonhivatkozás és 647 külön folderérték van, ami a kapcsolatok és a mozgásadatok konverziójának nagyságrendjét jelzi.

## A legfontosabb integrációs munkák

**Database és katalógus.** A Database jelenleg a régi MOB-táblát tölti, a bootüzenet pedig `sizeof(TMobTable)` méretű rekordokat továbbít. A típusos katalógushoz külön séma, validálás, explicit kódolás és összehangolt indulási szerződés szükséges. A mozgási időzítések és a skill splash adatai külön `mob_motion` és `mob_skill_splash` táblában, folder alapján élnek; ezeket is hozzá kell rendelni az új profilokhoz.

**ECS, spawn és AI.** A meglévő ECS-állapotok megtarthatók, de a factory, a runtime accessorok, a regen, a csoportok és a csoportcsoportok bemeneteit át kell vezetni. Meg kell őrizni az agressziót, célkeresést, visszatérést, respawnt, summon/revive viselkedést, skillidőzítést és az aktív példányok prototípuskapcsolatát. Az újratöltésnél meg kell határozni, mely érték marad a spawnkori snapshotból, és melyik követi az új katalógust.

**A már típusos item rendszer kapcsolatai.** A dropok itemoldala típusos, de a céljuk még régi MOB-vnum vagy rang. A companion- és polymorph-formák MOB-hivatkozása szintén nyers 32 bites azonosító. Az NPC-boltok, craftingműhelyek és itemküldetések `npcRace` mezőt használnak. Ezek átvezetése az itemkatalógus, a hozzá tartozó SQL, hash, betöltők, csomagok és érintett wire-szerződések összehangolt változtatását is igényli. Az item rendszer egészét nem kell újraírni.

**Quest, Mission és dungeon.** A típusos Mission runtime-ban még `mob.<race>` és `npc.<race>` subjectek készülnek. A natív dungeon runtime kill/click céljai és a régi Lua-kötések is numerikus race alapján működnek. Az aktív feltételek, események, mentett állapotok és beégetett bossazonosítók konverziója szükséges. A típusos C++ domain mellett nyers vnumot értelmező aktív scriptút nem teljesítené az item rendszerhez hasonló végállapotot.

**Unity és azonosítóméretek.** A spawncsomag race mezője és az ECS `RaceComponent` jelenleg 16 bites, míg több más MOB-hivatkozás 32 bites. A vizsgált CSV-ben kilenc ID nagyobb 65535-nél, a legnagyobb 71185. Ez konverziós és protokolltervezési ellenőrzési pont; nem bizonyítja, hogy a kilenc rekord jelenleg hibásan megjelenik az élő játékban. A prototípuskulcsot és a megjelenítési azonosítót külön kell kezelni, a packetlayoutokat és C# codecokat együtt kell módosítani. A prefabok és animációk jellemzően megtarthatók egy explicit megjelenítési katalógussal.

**Szerkesztés és csomagolás.** A ServerManager jelenlegi drop-, companion-, polymorph- és névkezelő felületeit át kell kötni. Az időkeret egy használható MOB-katalógusszerkesztőt, a kapcsolódó profilok szerkesztését, importot, validálást és publikálási csomagot tartalmaz. Egy külön vizuális viselkedésfa- vagy bossfázis-szerkesztő ezen felüli fejlesztés lenne.

## Javasolt célmodell

A `MobKey` saját kategóriaregisztert kapjon; az `ItemCategory` ne szolgáljon MOB-típusként. A kategória a lény szerepét és adatszerződését fejezze ki. A bossrang, faj, elemi tulajdonság és AI-viselkedés profil vagy tulajdonság legyen; egy rangváltozás ne kényszerítse a tartalmi kulcs cseréjét. A végleges kategóriákat a teljes tartalomleltár után célszerű rögzíteni.

A domainben külön típus kell a MOB-prototípushoz, a spawncsoporthoz és a megjelenítési hivatkozáshoz. A működés közbeni azonosítás továbbra is VID-alapú lehet. Az assetazonosító numerikus értéke önmagában nem gond, ha saját megjelenítési szerződést képvisel, és nem rejtett régi prototípusfeloldó.

A régi vnum → új kulcs leképezés az offline konverter tulajdona legyen. A runtime az új kulcsokat és típusos profilokat használja, hiányzó vagy érvénytelen kapcsolatnál egyértelmű hibával. A publikus kliensprojekciót a szerver katalógusából kell előállítani; a Unity assetek továbbra is a kliensben maradnak. A skillrendszer teljes újraírása helyett a MOB skillprofiljai a meglévő skillrendszerhez kapcsolódjanak.

## Munkabontás és időbecslés

| Munkafázis | Tartalom | Fejlesztői munkanap |
|---|---|---:|
| 1. Teljes leltár és szerződések | Aktív adatok és hivatkozások, kategóriák, azonosítók, konverziós szabályok | 3–4 |
| 2. Domain és adatbázis | `MobKey`, definíciók, profilok, SQL, loader, validátor, katalógusverzió | 5–7 |
| 3. ECS és világspawn | Factory, runtime access, regen, csoportok, respawn, prototípus-élettartam | 4–6 |
| 4. AI és harci integráció | Aggro, mozgás, skillek, summon/revive, halál, EXP és jutalombemenetek | 5–8 |
| 5. Kapcsolódó játékrendszerek | Drop, NPC-szolgáltatások, quest/Mission, dungeon, pet/mount, polymorph | 6–10 |
| 6. Protokoll és Unity | Packet/codec, publikus katalógus, nevek, target, wiki, modellfeloldás, validatorok | 5–8 |
| 7. Tartalom és eszközök | Offline konverter, MOB-szerkesztő, meglévő editorok, csomagkészítés | 4–6 |
| 8. Átállás és teljes ellenőrzés | Migrációs próba, native/SQL tesztek, Unity-fordítás, helyi játék, régi runtime kivezetése | 6–9 |
| **Részösszeg** | **A kapcsolódó integrációs tesztek és javítások benne vannak** | **38–58** |

A fázisok becslési munkacsomagok. A megvalósításban a szerver, protokoll és Unity az adott játékmeneti szelethez együtt készüljön, az AGENTS.md szerint. Az egyes fázisok az adott rész célzott ellenőrzéseit tartalmazzák; a 8. fázis az összerakott rendszer ellenőrzése és helyi átállása.

A 38–58 napos részösszeg tervezési kerekítéssel **40–60 nap**. Külön, megközelítőleg 20 százalékos tartalékkal a teljes vállalási keret **45–70 nap**. Ez a tartalék elsősorban a nem szabványos tartalomra, a mentett questállapotokra, a dungeonmechanikákra és az esetleges kliensmegjelenítési eltérésekre szolgál.

Egy első, szűk játékmeneti szeletre hozzávetőleg **12–18 munkanap** becsülhető: új kulcs és katalógus, egy közönséges MOB és egy NPC konverziója, szerver–Unity spawn, mozgás, támadás, halál és típusos drop. Ez a teljes idő része, és korai visszamérést adhat a becsléshez. A kizárólagos domain/SQL alap a 2. fázis 5–7 napos munkája a leltár után; önmagában nem kész MOB rendszer.

## A becslést leginkább befolyásoló tényezők

- **Aktív és történeti tartalom elkülönítése.** A fájlban megtalálható rekordok száma eltérhet a futó világ tényleges használatától. Minden aktív hivatkozást konvertálni kell; a nem támogatott vagy hibás rekordokról indokolt lista szükséges.
- **Dungeonök és scriptállapotok.** A beégetett számok, dinamikus scriptargumentumok és korábban mentett eseménycélok több kézi ellenőrzést igényelhetnek, mint az egyszerű táblakonverzió. A teljes tartalomleltár után ez szűkíti leginkább az intervallumot.
- **Itemkatalógus és MOB-katalógus együttműködése.** A cross-reference ellenőrzésnek determinisztikus betöltési és publikálási sorrend kell; félkonvertált csomagot nem szabad elfogadni.
- **Protokoll és grafikai azonosítók.** A 16/32 bites határok és az egymástól független modell-, név- és wikiadatok összehangolása a kliensoldali kockázat fő forrása.
- **Közben változó forrás.** A szerver workspace-ben jelentős függő Mission/dungeon és item munka található. A becslés ezt az aktuális munkafát is tartalmazza; az érintett felületek további átépítése újratervezést indokolhat.

## Elfogadási feltételek

Az átállás akkor kész, ha az aktív MOB-tartalom és összes hivatkozása konvertált vagy tételesen, indoklással kizárt; nincs csendes adatvesztés. Az ismételt konverzió azonos eredményt ad, a csomagellenőrző felismeri az ismeretlen kulcsot, a hibás profilt és az össze nem illő katalógusváltozatokat.

A GameServer és Database fordításán felül szükségesek a kulcs-, katalógus-, SQL-, codec- és konverziós tesztek, valamint az AI, harc, mozgás, drop, Mission és dungeon regressziók. A meglévő tesztfelületek közül például az `AIStateTests`, `CombatStateTests`, `MotionTimingTests`, `MobDropTests`, `LiveMobDropTests` és a natív dungeon tesztek használhatók kiindulásnak; a típusos szerződéshez új esetek is kellenek.

Unity 6000.3.27f1 alatt a projektnek fordulnia kell. Ellenőrizendő a normál MOB, távolsági/skillhasználó ellenfél, boss, metin stone, szolgáltató NPC, warp/goto és társ/polymorph megjelenítése. A helyi játékpróba fedje le a spawn–aggro–üldözés–visszatérés–harc–halál–jutalom–respawn folyamatot, a csoportos spawnolást, egy többlépcsős dungeonfolyamot, quest/Mission előrehaladást, NPC-boltot és pet/mount/polymorph használatot. Tömeges spawn és újratöltés mellett a jelenlegihez mért regresszióellenőrzés szükséges.

A régi `mob_proto`/`TMobTable` aktív betöltés és a futás közbeni vnumfeloldó kompatibilitási út kivezetendő. A régi formátumot az offline konverter és a történeti források őrizhetik meg.

## A vizsgált környezet és a tényleges ellenőrzések

A szerver a `main` ágon áll, HEAD: `5524a057926ef564399752e22e17d1f90293372e`, függő helyi módosításokkal. A felmérés az aktuális munkafára épül. A Unity projekt `ProjectVersion.txt` fájlja 6000.3.27f1 verziót rögzít.

**Eltérés a workspace-előírástól:** a `D:/Auriga-Unity6/SRC/AurigaUnity-20261103` könyvtárban a tényleges `cm status --header` eredménye `/main`, `cs:236 - head`; az AGENTS.md a `/main/unity63-integration-20261103` ágat írja elő. A `.plastic/plastic.selector` szintén `/main` értéket tartalmaz. A felméréshez a megadott könyvtárat olvastam, ágváltás nem történt. Megvalósítás előtt az előírt integrációs ág forrásállapotát ellenőrizni kell; az eltérő ág tartalma módosíthatja a becslést.

Ténylegesen elvégzett ellenőrzések: forrás- és dokumentációolvasás, Git-státusz és ág, Unity VCS-ág, pinned Unity-verzió, célzott szövegkeresések, CSV-feldolgozás és csomagfájl-számlálás. A mért adatokat és keresési mintákat a [gépi melléklet](typed_mob_assessment_2026-11-27.evidence.json) rögzíti. Ez tervezési felmérés: szerverfordítás, native teszt, Unity-fordítás, validator és élő játékpróba most nem futott; játékkód és adatbázis nem módosult.

## Fő források

- [ItemKey.hpp](../../SRC/Server/common/item/ItemKey.hpp).
- [Az itemazonosító és katalógus döntése](../adr/item_combat_002_identity_and_catalog.md), [az item runtime átállás feltételei](../adr/item_combat_012_item_runtime_first.md), [a natív item runtime kivezetési jelentése](item_combat/2026-11-16_native_item_retirement.md).
- [Régi MOB-rekord](../../SRC/Server/common/tables.h), [MOB manager](../../SRC/Server/GameServer/entity/mob_manager.cpp), [ECS MOB-kapcsolat](../../SRC/Server/GameServer/ecs/components/ai_components.hpp), [factory](../../SRC/Server/GameServer/ecs/EntityFactory.cpp).
- [Database betöltés](../../SRC/Server/Database/ClientManagerBoot.cpp), [bootkódolás](../../SRC/Server/Database/ClientManager.cpp), [mozgási adatok](../../SRC/Server/GameServer/entity/motion.cpp), [regen](../../SRC/Server/GameServer/world/regen.cpp).
- [Típusos drop és megmaradt MOB-vnum](../../SRC/Server/common/item/MobDrops.hpp), [companion-formák](../../SRC/Server/common/item/CompanionItems.hpp), [polymorph-formák](../../SRC/Server/common/item/PolymorphItems.hpp), [itemkatalógus](../../SRC/Server/common/item/ItemCatalog.hpp).
- [Mission MOB-események](../../SRC/Server/GameServer/mission/TypedMissionRuntime.cpp), [natív dungeon runtime](../../SRC/Server/GameServer/dungeon/native/Runtime.cpp), [aktív questtriggerek](../../SRC/Server/GameServer/quest/trigger.cpp).
- Unity a megadott workspace alatt: `Assets/Metin2/Runtime/Network/Metin2GamePacketCodec.cs`, `Metin2MobNames.cs`, `Metin2WikiMobData.cs`, `Metin2RaceCatalog.cs`, `Metin2RaceDataCatalog.cs`, továbbá `Assets/Metin2/Editor/Metin2RaceCatalogBuilder.cs` és `mob_proto.csv`.
