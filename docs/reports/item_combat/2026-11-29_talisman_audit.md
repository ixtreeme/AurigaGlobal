# Talizmánok: ismétlődő nevek és szétesett Wiki-családok

A vizsgálat csak olvasott: az átadott SQL-dumpot a futó helyi natív katalógussal és a Unity Wiki családkezelésével vetette össze. Játékadat, név, bónusz, recept és klienskód nem változott.

## Megállapítás

A képen szereplő 165 kártya reprodukálható: 155 Sötét talizmán-csoport és öt másik típus két-két csoportja. Hat valódi talizmántípus szerepel az SQL-ben, típusonként 201 forrássorral (+0–+200). A konverter helyesen eltávolítja a fejlesztési utótagot az alapnévből, ezért a Sötét talizmán magasabb változatainak is azonos az alapneve.

A +0-ra visszaeső szintkonverziót itt nem találtuk: mind az 1206 forrásszint szerepel a neki megfelelő natív kulcs fejlesztési profiljában. A gond a családok darabolódása és az azonos alapnevű kártyák megjelenítése.

| SQL-megnevezés | Tárolt forrásszintek | +0-ból jelenleg elérhető szint | Wiki-kártyák | Láncvég oka |
|---|---|---:|---:|---|
| PvM Talizmán | +0–+200 | +80 | 2 | Az SQL következő tárgyhivatkozása nulla |
| Jég talizmán | +0–+200 | +30 | 2 | Az SQL következő tárgyhivatkozása nulla |
| Föld talizmán | +0–+200 | +30 | 2 | Az SQL következő tárgyhivatkozása nulla |
| Sötét talizmán | +0–+200 | +30 | 155 | Az SQL következő tárgyhivatkozása nulla |
| Szél talizmán | +0–+200 | +30 | 2 | Az SQL következő tárgyhivatkozása nulla |
| PvP Talizmán | +0–+200 | +79 | 2 | Hiányzó 7099-es recept |

A Sötét talizmán +31–+200 szakaszán a 491–499-es receptazonosítók hiányoznak a dump `refine_proto` táblájából. Ez 153 továbblépést érint. A meglevő 16 magasabb szintű kapcsolat csak néhány párt köt össze, ezért a 171 natív Sötét-talizmán-definícióból 155 Wiki-család marad. A másik öt típus magasabb szintjei láncba rendeződnek, de a +30, illetve +80 utáni megszakítás miatt külön csoportban.

A PvP talizmán +79-es állapota a nem létező 7099-es receptre hivatkozik, ezért a tényleges natív és forráslánc is +79-nél áll meg. A +80-as és további állapotok ettől még szerepelnek a katalógusban.

## Javasolt következő lépés

A Wiki megjelenítési családjait típusonként egy alapcsempére érdemes összevonni, a meglevő szintváltozatokat a részletes adatlapon megtartva. Ehhez nem kell új fejlesztési lépést engedélyezni vagy a már kiadott natív kulcsokat törölni. A +30/+80 feletti fejlesztés engedélyezése és a hiányzó receptek kitöltése külön játékszabály-döntés: a megkapott dumpból a tervezett aktív plafon nem állapítható meg.

## Ellenőrzés

- Natív SQL-visszaolvasás a futó helyi katalógusból: 926 talizmándefiníció, egyező aktív katalógushash.
- 1206 forrásszint és natív profil összerendelése: nincs szinteltérés.
- A forrás és a natív receptek szerinti, +0-ból elérhető láncvégek mind a hat típusnál egyeznek.
- A Wiki-családalgoritmus követésével pontosan 165 alapkártya adódik, egyezően a felhasználó képével.
- Ez adatellenőrzés volt; új Unity-fordítást, képernyőautomatizálást vagy játékmeneti tesztet nem futtattunk.

Aktív katalógus: `9717f1de86af9f06b0deda84f23f1ea923070e3278e3cbbefa735367d4ad4a91`.

Nyers bizonyítékok: `build/talisman-audit-20261129`.
