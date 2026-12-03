# Helyi adatbázis teljes táblavizsgálata és takarítása — 2026-11-30

A saját `D:/AurigaGlobal/Server2-Local`, `127.0.0.1:3307` MariaDB-példány **265 alkalmazástáblája** átvizsgálva. **32 használaton kívüli tábla eltávolítva; 233 megmaradt.** Az első kör 31 tábláját az `sms_pool` utólagos, külön ellenőrzött törlése egészítette ki. A törlés előtt teljes, külön példányban visszatöltéssel ellenőrzött mentés készült. A 14 568 forrássor az adatbázison kívüli mentésben megmarad.

| Adatbázis | Előtte | Eltávolítva | Utána |
|---|---:|---:|---:|
| account | 3 | 0 | 3 |
| common | 7 | 0 | 7 |
| log | 23 | 12 | 11 |
| mission | 12 | 0 | 12 |
| player | 106 | 20 | 86 |
| protos | 114 | 0 | 114 |

## A döntés alapja

A jelenlegi `main` szerver- és eszközforrás, a telepített GameServer/Database/LoginServer/ServerPackageCheck SQL-szövegei, a natív kezelősegédek, a helyi questadatok, migrációk és adatbázisfüggőségek együtt vizsgálva. Az üresség önmagában nem törlési feltétel. A törölt régi naplófüggvényeknek csak deklarációja és definíciója maradt; aktuális hívójuk és telepített SQL-írójuk nincs.

Mind a 114 `protos` tábla, a 12 Mission-tábla, az aktív karakter-/item-/pénztárca-/céh-/közösségi tárolás, a natív Mission Pass rutinjai és táblái, az importnyugták és a kettős jóváírást kizáró markerek megmaradtak. A MySQL/MariaDB rendszersémákhoz és az üres `test` adatbázishoz nem nyúltunk. A most feltöltött `skill_proto` továbbra is 157 soros.

## Eltávolított táblák

- `player.ishop_native_package_member` — 0 archivált sor.
- `log.acce` — 0 archivált sor.
- `log.attr_transfer` — 0 archivált sor.
- `log.cheat_log` — 0 archivált sor.
- `log.cube` — 0 archivált sor.
- `log.dragon_slay_log` — 0 archivált sor.
- `log.fish_log` — 0 archivált sor.
- `log.goldlog` — 0 archivált sor.
- `log.hack_crc_log` — 0 archivált sor.
- `log.invalid_server_log` — 0 archivált sor.
- `log.loginlog` — 0 archivált sor.
- `log.refinelog` — 0 archivált sor.
- `log.speed_hack` — 0 archivált sor.
- `player.daily_reward_items` — 0 archivált sor.
- `player.guild_renewal_tax` — 0 archivált sor.
- `player.ishop_data` — 516 archivált sor.
- `player.ishop_log` — 0 archivált sor.
- `player.ishop_native_item` — 485 archivált sor.
- `player.item_attr` — 66 archivált sor.
- `player.item_attr_rare` — 15 archivált sor.
- `player.item_attr_rare_8` — 7 archivált sor.
- `player.item_extra_proto` — 312 archivált sor.
- `player.item_proto` — 10985 archivált sor.
- `player.lotto_list` — 0 archivált sor.
- `player.money_log` — 0 archivált sor.
- `player.quest_item_proto` — 0 archivált sor.
- `player.refine_proto` — 1175 archivált sor.
- `player.shop` — 85 archivált sor.
- `player.shop_item` — 922 archivált sor.
- `player.social_chat_message_epoch_backup` — 0 archivált sor.
- `player.ishop_native_package` — 0 archivált sor.

A régi chatmentéshez tartozó két trigger a saját táblájával együtt megszűnt. Az aktív `social_chat_message` két append-only triggere megmaradt. A régi bolti csomag gyermektáblája a szülő előtt került törlésre, bekapcsolt idegenkulcs-ellenőrzéssel; megtartott táblából egyik törölt táblára sem mutat FK. A három tárolt eljárás megmaradt.

- `player.sms_pool` — 0 archivált sor; külön utóellenőrzés után eltávolítva.

## Mentés és tényleges ellenőrzések

- Teljes mentés: `C:/Users/ixtre/AppData/Local/Temp/AurigaDbCleanup-20261130-171505/full-before.sql`, 40,011,938 bájt. SHA-256: `3971a12ca064294a887687c0a228e173fef3f34845f5d444ee8acd75d680a32e`. Fiók- és karakteradatot tartalmaz; nem került Gitbe.
- Teljes visszaállítás saját, véletlen loopback portú MariaDB-be a C: meghajtón. Mind a 265 tábla sémája, pontos sorszáma és `CHECKSUM TABLE ... EXTENDED` eredménye egyezett.
- Először az elkülönített példányon történt meg a 31 tábla törlése. A megmaradó 234 tábla sémája, sorszáma és tartalmi ellenőrzőösszege egyezett. A natív ItemBenchTool katalógusolvasása, a hat READY-előfeltétel és a korábbi bolti import ismételt, változtatás nélküli felismerése sikeres.
- A helyi játékszerver szabályos leállítása után végrehajtott törlésnél ugyanezek az ellenőrzések sikeresek. A 234 megtartott tábla változatlanságát a runtime újraindítása előtt igazoltuk; a futó szerver ezután természetesen ismét írhat állapotot és naplót.
- Az eredeti öt szolgáltatás újra fut: Database, CH1 core1/core2, CH99 core99, LoginServer. A supervisor `listening`, a hat adatbázis-indulási ellenőrzés READY. Az indulás új naplószakaszaiban nincs hiányzó táblára/oszlopra utaló SQL-hiba.
- A korábban is jelen lévő teleporter-konfigurációs figyelmeztetés továbbra is megjelenik; a takarítás nem módosította a mapkonfigurációt.

A szerverforrás, az eredeti offline visszaállítási/konverziós sémák és a Unity nem módosult. Natív teljes tesztcsomag, Unity-fordítás/validátor és játékon belüli belépés/vásárlás/képességhasználat/napi jutalompróba nem futott.

## Az audit által feltárt, korábban is hiányzó táblák

- `player.daily_reward_native_offer` — a telepített GameServer SQL-ben hivatkozik rá, de már a takarítás előtti leltárból is hiányzott.
- `player.item_guild_master_publication` — a telepített GameServer SQL-ben hivatkozik rá, de már a takarítás előtti leltárból is hiányzott.
- `player.item_marriage_publication` — a telepített GameServer SQL-ben hivatkozik rá, de már a takarítás előtti leltárból is hiányzott.
- `player.warrior_skill_choices` — a telepített GameServer SQL-ben hivatkozik rá, de már a takarítás előtti leltárból is hiányzott.

Ezek létező telepítési/sémahiányok; a törlési művelet nem hozta létre őket, és az adatbázis-indulási jelenlétellenőrzés nem fedi le ezeket a funkciókat. A napi jutalomhoz üres sémán túl valódi jutalomadat is szükséges.

A minden táblához tartozó döntés és forráshivatkozás: [local_database_cleanup_2026-11-30.tables.csv](local_database_cleanup_2026-11-30.tables.csv). Gépi ellenőrzési bizonyíték: [local_database_cleanup_2026-11-30.evidence.json](local_database_cleanup_2026-11-30.evidence.json). A végrehajtott DROP SQL és a törlés előtti/utáni lenyomatok a fenti privát mentési mappában találhatók.

## sms_pool besorolásának javítása

A korábbi KEEP döntés túl óvatos volt: a táblához maradt Database fogadóág és INSERT, de a jelenlegi szerverben, eszközökben és questekben nincs SMS-küldő. A felhasználó jelezte, hogy a funkció nincs használatban. A tábla üres volt, bejövő FK, trigger vagy tárolt eljárás-függőség nélkül. Az ellenőrzött teljes mentésben szerepel; az új sémamentésből ideiglenes táblán visszaellenőriztük az oszlopokat és az üres tartalmat. Ezután kizárólag a `player.sms_pool` táblát töröltük. A futó öt szerverfolyamat megmaradt, a hat indulási SQL-próba READY, a natív katalógusállapot és a 157 skill-sor megmaradt. A többi 233 tábla takarítás közbeni lenyomata változatlan.

Külön mentés és bizonyíték: `C:/Users/ixtre/AppData/Local/Temp/AurigaDbCleanup-20261130-171505/sms-pool-followup`. A régi SMS-fogadó forráskód és a protokoll azonosítója ebben az adatbázis-takarításban nem módosult. A korábbi 31 táblás ellenőrzés fent történeti mérésként megmarad.
