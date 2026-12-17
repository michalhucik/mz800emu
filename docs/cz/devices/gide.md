# GIDE (experimentální) - uživatelská dokumentace

GIDE (Generic IDE) je karta s řadičem pevných disků IDE a hodinami reálného
času pro počítače s procesorem Z80. Navrhl ji Tilmann Reh (1995), později ji
vydal i KC-Club (2001, 2002). Sedí v patici procesoru, připojí dva disky
(master a slave) a má obvod hodin RTC-72421. Emulátor ji nabízí na
**MZ-700, MZ-800 i MZ-1500** v menu **HW & Devices > GIDE (experimental)**.
Ve výchozím stavu je odpojená.

> **Pozor, experimentální zařízení.** Karta v emulátoru vznikla podle
> dokumentace a rovnic jejích programovatelných obvodů, bez ověření na
> skutečné desce. Že by GIDE někdo provozoval v počítači Sharp, žádný
> dohledaný zdroj nedokládá.

V emulátoru jsou vyzkoušené tyto programy:

- rutiny GIDEIDE a GIDERTC (T. Reh, 1995) na všech třech počítačích,
- GIDETEST 0.4 (T. Reh, 1995) v CP/M 4.1 na MZ-800, fungují všechny volby
  menu,
- GIDE09 0.9 (S. Sijnstra, 2000, rozšíření Rehova programu) tamtéž, fungují
  volby 0 až 9 a přepnutí na druhý disk. Volby pro mechaniky ATAPI skončí
  chybou nebo po časovém limitu programu, protože karta má jen disky a
  příkazy ATAPI odmítá. Program se musel znovu přeložit ze zdrojového textu:
  původní binárka chce víc paměti, než toto CP/M nabízí, a nespustila se.

**Z karty nejde zavést systém.** Nemá vlastní ROM a ROM počítačů MZ o ní
neví. Disky používá až program, který s kartou umí pracovat.

## Porty

Karta zabírá 16 portů od zvolené základny a odpovídá na posledních jedenácti.
Port se určuje jen podle dolního bajtu adresy, u hodin vybírají registr bity
A8 až A11.

| Port (základna 80h) | Čtení | Zápis |
|---------------------|-------|-------|
| 80h až 83h | karta nereaguje | karta nereaguje |
| 84h | nic nebudí sběrnici | bez účinku |
| 85h | hodiny, registr = A8 až A11, platné bity 0 až 3 | hodiny, bity 0 až 3 |
| 86h | Alternate Status | Device Control (bit 2 = reset disků) |
| 87h | 0FFh | bez účinku |
| 88h | data, nejdřív nízký bajt slova | data, nejdřív nízký bajt slova |
| 89h | Error | Features |
| 8Ah | Sector Count | Sector Count |
| 8Bh | Sector Number (LBA 0 až 7) | totéž |
| 8Ch | Cylinder Low (LBA 8 až 15) | totéž |
| 8Dh | Cylinder High (LBA 16 až 23) | totéž |
| 8Eh | Device/Head (LBA 24 až 27) | totéž |
| 8Fh | Status | Command |

Základnu volí podmenu **Base Address** (na skutečné kartě propojky):

| Základna | MZ-700 | MZ-800, MZ-1500 |
|----------|--------|-----------------|
| 10h, 20h, 30h, 40h, 80h (výchozí), 90h, 0B0h | ano | ano |
| 0A0h | ano | ne |

Ostatní základny emulátor nenabízí. Většinou leží na portech počítače nebo
jiných karet, 0C0h jen na MZ-800 (GDG na 0CCh až 0CFh). Na 00h používá porty
01h až 04h sám emulátor pro CMT hack. Základnu 80h používají příklady autora
karty. Neplatnou hodnotu v INI emulátor nahradí za 80h a vypíše to na
konzoli.

Disk přenáší 16bitová slova, Z80 čte a zapisuje bajty. Karta proto u portu
88h střídá nízký a vysoký bajt. Přístup na porty 89h až 8Fh začne znovu
nízkým bajtem, porty 84h až 87h pořadí nemění. Program tedy mezi dvěma bajty
slova nesmí číst stav na 8Fh, na 86h může.

## Disky a obrazy

Obraz je soubor se sektory po 512 bajtech za sebou, bez hlavičky (přípona
`.img` nebo `.dat`). Nejmenší má 504 KiB (516 096 B, jeden válec o 16 hlavách
a 63 sektorech), největší 128 GiB. Délka musí být násobek 512 bajtů. Emulátor
délku souboru nikdy nemění a zápisy programu jdou rovnou do něj, neuložené
změny tu nevznikají.

Disk se programu hlásí jako `MZ800EMU GIDE DISK` a umí adresy CHS i LBA
(28 bitů). Výchozí geometrie je 16 hlav a 63 sektorů, program si ji může
změnit příkazem 91h. Sektory za posledním celým válcem jsou dostupné jen
přes LBA.

Každý disk (**Master**, **Slave**) má v menu vlastní položky:

| Položka | Co dělá |
|---------|---------|
| **Select Image...** | vloží existující obraz |
| **New Image** > **8 MB**, **32 MB**, **128 MB** | vytvoří prázdný obraz a vloží ho |
| **Read-only** | ochrana proti zápisu |
| **Reconnect Image** | znovu otevře obraz, který emulátor odpojil nebo nešel otevřít |
| **Eject** | vysune obraz a zapomene cestu |

Vytváření obrazu na chvíli zastaví emulaci i menu. Existující soubor emulátor
přepíše jen po potvrzení v okně **Replace File?**, a to až hotovým obrazem.
Když se nový obraz vytvořit nepodaří (třeba dojde místo), starý soubor zůstane
beze změny. Na disku počítače proto musí být při přepisu místo pro oba. Soubor,
který emulátor právě používá, jako nový obraz zvolit nejde.

Řádek disku ukazuje stav:

| Text v menu | Význam |
|-------------|--------|
| Not inserted | není zvolený obraz |
| (cannot be opened) | soubor chybí nebo má nepřípustnou velikost, důvod je v bublině |
| (detached) | emulátor disk odpojil, aby ochránil obraz (viz níže) |
| (temporary) | dočasný obraz vložený přes MCP, po vysunutí zmizí |
| (read-only: file in use) | do souboru zapisuje jiné médium |
| (read-only: file not writable) | do souboru nejde zapisovat |

Volba **Read-only** je vaše přání. Skutečná ochrana může být přísnější:
platí i tehdy, když soubor už používá k zápisu jiné médium, nebo do něj
počítač zapisovat nedovolí. Poslední dva řádky tabulky ukazují právě to.
Že je soubor používaný, emulátor zjišťuje při otevření obrazu. Když jiné
médium soubor uvolní, obraz vložte znovu, ochrana sama nezmizí. Zápis na
chráněný disk skončí programu chybou (ABRT).

Připojení karty, změna základny, výměna obrazu a přepnutí **Read-only**
působí jako vypnutí a zapnutí disků: rozpracovaný přenos se zahodí.
Karta se připojí, i když některý obraz nejde použít. Připojení z menu ho
ohlásí zprávou, při startu emulátoru a přes MCP se důvod vypíše jen na
konzoli.

**Stejný obraz pro IDE8.** Karta GIDE pozná, že obraz už používá IDE8,
a otevře ho jen pro čtení. Opačně to neplatí: když otevřete v IDE8 obraz,
který je vložený v kartě GIDE, zapisují do něj obě a obsah se může poškodit.
Nevkládejte ho do obou.

## Hodiny

Hodiny dostanou při připojení karty místní čas počítače. Když je program
přestaví, drží nový čas do dalšího připojení karty nebo do ukončení
emulátoru, čas počítače ani INI se nemění. Krok je jedna sekunda.

Během záznamu a přehrávání vstupů a při zapnuté historii kroku zpět běží
hodiny podle emulovaného času. Na začátku a na konci takového úseku proto
mohou skočit, a když emulace mezitím stála nebo běžela jinou rychlostí, může
být skok i dlouhý.

Přerušení a periodický výstup obvodu hodin emulátor nemá.

## Snapshot

Snapshot nese stav karty: základnu, registry, rozpracovaný přenos, hodiny,
cesty k obrazům a jejich velikost. **Obsah disků v něm není.**

- Emulátor při načtení žádný obraz neotevírá. Disk zůstane vložený, jen když
  je právě vložený tentýž soubor stejné velikosti. Jinak se disk odpojí
  a zpráva po načtení ho vyjmenuje. Vrátíte ho volbou **Reconnect Image**.
- Na snapshot bez karty (i starší) se karta odpojí. Připojíte ji znovu v menu
  volbou **Connected**.
- **Pozor na starý adresář.** Snapshot vrátí paměť programu, ne disk. Když se
  disk od uložení změnil, program může mít v paměti starý adresář a přepsat
  novější data. Po načtení takového snapshotu dejte programu disk načíst
  znovu, v CP/M stačí Ctrl+C. Platí to i pro IDE8.
- Rozpracovaný zápis sektoru se po načtení nedokončí, program dostane chybu.
- Když je stav karty ve snapshotu poškozený, odpojí se oba disky.
- Základna a cesty ve snapshotu nemění INI. Když má snapshot jinou základnu,
  karta na ní běží, ale po novém startu platí vaše nastavení.
- Starší verze emulátoru načte snapshot s kartou bez ní a neupozorní na to.

## Záznam vstupů

Záznam s připojenou kartou (viz [Záznam a přehrání vstupů](../replay.md))
obsahuje i obrazy disků, pokud se vejdou do společného limitu 64 MB. Větší
obraz:

- **se zápisem**: záznam nezačne. Přepněte disk na **Read-only**, nebo
  použijte menší obraz.
- **jen pro čtení**: uloží se jen otisk SHA-256 a přehrání potřebuje vložený
  stejný obraz.

Stejný soubor v obou discích emulátor nahraje, jen když jsou oba jen pro
čtení. Jinak záznam nezačne: přehrání má pro každý disk vlastní kopii a zápis
jednoho by druhý neviděl. Přepněte oba disky na **Read-only**, jeden vysuňte,
nebo použijte kopii souboru.

Přehrávání pracuje s kopiemi, vaše obrazy se nezmění. **Po jeho konci
zůstanou disky odpojené**, i když jste ho zastavili nebo se rozjelo. Stroj je
totiž ve stavu přehraného programu a zápis by mohl poškodit váš obraz.
Emulátor to ohlásí a disky vrátí **Reconnect Image**. Platí to i tehdy, když
přehrávání selže při načítání startovního stavu.

- Záznam s obrazem uloženým jen jako otisk proto podruhé přehrajete, až když
  disk znovu připojíte.
- Záznam pořízený bez karty ji při přehrání odpojí a po konci zůstane
  odpojená. Emulátor to ohlásí, kartu znovu připojíte v menu volbou
  **Connected** a s ní i její disky. Záznam s kartou ji naopak připojí na
  základnu ze záznamu a po konci zůstane připojená, i když má INI něco jiného.
  Nastavení v INI se nezmění.

Při krokování zpět se nejde vrátit před zápis na disk ani před výměnu disku,
historie tam začíná znovu.

Během záznamu a přehrávání kartu ani disky měnit nejde.

## Okno GIDE State

Okno ukazuje živý stav karty, jejích disků a hodin. Hodí se při psaní
ovladače: je v něm vidět, kolikátý bajt slova je na řadě, co disk hlásí a kde
je přenos. Otevře ho **Debugger > Storage > GIDE State**, nebo položka
**GIDE State (debugger)...** v menu karty. Je jen pro čtení a nic na kartě
nemění. Nejlépe se čte při pozastavené emulaci a krokování, za běhu se hodnoty
mění rychleji, než okno překreslí.

Horní řádek patří kartě:

| Údaj | Význam |
|------|--------|
| Connected, Base address | připojení karty a její první port |
| Selected drive | disk vybraný posledním zápisem na port Device/Head; příkaz 90h, konec softwarového resetu (SRST), reset stroje a vypnutí karty vyberou master |
| Next byte | která polovina slova se přenese příštím přístupem na datový port, low = dolní, high = horní |
| Write latch | dolní bajt slova: zapsaný tu čeká na horní bajt, po čtení tu je ten přečtený |
| Read latch | horní bajt přečteného slova, který datový port vrátí jako druhý; zápis dolního bajtu slova ho nastaví na 0FFh |
| Device Control, SRST, nIEN | poslední zápis na port základna + 6 (výchozí 86h), reset stroje a vypnutí karty ho vynulují; SRST 1 = disky jsou drženy v resetu |

Kartu emulátor vypne a zapne při výměně nebo vysunutí disku, při změně volby
Read-only a základny a při novém připojení.

Pod ním jsou pro oba disky registry **Status** a **Error** po bitech. Status
je hodnota, kterou by program přečetl, kdyby měl disk vybraný: 80h při resetu
disků, 00h u chybějícího disku, 0FFh bez disků. Bity Error jsou šedé, dokud
Status nemá ERR, registr pak drží jen kód diagnostiky po resetu (01h = v
pořádku). U chybějícího disku je v Error registr druhého disku, protože ten
za něj na sběrnici odpovídá.

| Bit | Status | Error |
|-----|--------|-------|
| 7 | BSY - disk je zaneprázdněný | nepoužitý |
| 6 | DRDY - přijme příkaz | UNC - obraz nejde číst nebo zapsat |
| 5 | DF, vždy 0 | MC, vždy 0 |
| 4 | DSC - hlavy jsou na místě | IDNF - sektor neexistuje |
| 3 | DRQ - čeká na přenos dat | MCR, vždy 0 |
| 2 | CORR, vždy 0 | ABRT - příkaz byl odmítnut |
| 1 | IDX, vždy 0 | TK0NF, vždy 0 |
| 0 | ERR - poslední příkaz skončil chybou | AMNF, vždy 0 |

Tabulka srovnává oba disky:

- **State** je stav obrazu: not inserted = žádný obraz, open = otevřený,
  temporary = dočasný, image detached = odpojený na ochranu obrazu (v menu
  karty "detached"), cannot be opened = obraz nejde použít.
- **Read-only** je skutečná ochrana a v závorce její důvod: user = vaše volba,
  file in use = do souboru zapisuje jiné médium, file system = do souboru
  nejde zapisovat, set on insertion = dočasný obraz se vložil jen pro čtení.
- Pod cestou a velikostí je současná geometrie a registry tak, jak je program
  zapsal nebo příkaz změnil. **Addressing** je bit LBA z registru Drive / head.
- **Last command** je poslední příkaz, který disk dostal, i když ho odmítl
  (otazník = neznámý příkaz). Emulátor si ho neukládá: po načtení snapshotu
  a po vypnutí karty je tu pomlčka, po kroku zpět může být také.
- **Transfer**, **Current LBA**, **Position in sector** a **Sectors
  remaining** popisují rozpracovaný přenos: směr, sektor, kolik slov z 256 už
  prošlo a kolik sektorů zbývá včetně současného.

Oddíl **Clock** ukazuje číslice hodin, jak by je program teď přečetl, a jejich
řídicí bity. Neplatná číslice je vidět šestnáctkově. U odpojené karty okno
ukazuje jen základnu a zvolené obrazy, ostatní jsou pomlčky.

Jednoduchá zkouška: zastavte program breakpointem za příkazem čtení (zápis 20h
na port 8Fh) a krokujte přes čtení z portu 88h. Při každém kroku se přepne
**Next byte**, po dvou se posune **Position in sector**.

## MCP

- `emu_periph_attach` a `emu_periph_detach` s `kind` `gide` kartu připojí
  a odpojí. Do INI se uloží jen připojení.
- `emu_media_insert` a `emu_media_eject` mají sloty `gide0` (master)
  a `gide1` (slave). Obraz jde vložit cestou, nebo obsahem v `bytes_b64`.
  Takový obraz je dočasný a přes TCP musí být menší než asi 6 MiB, větší
  vkládejte cestou. Dočasný obraz se i se vším, co do něj program zapsal,
  smaže při vysunutí nebo výměně, při odpojení karty, když ho odpojí
  snapshot, na začátku přehrávání vstupů a při ukončení emulátoru.
- `emu_media_state` ukáže u obou slotů cestu, `ro` (skutečná ochrana)
  a `ro_requested` (volba **Read-only**). Odpojený disk má `inserted` false
  a cestu z INI; znovu ho připojí `emu_media_insert` se stejnou cestou. Po
  dočasném obrazu je to cesta dřívějšího obrazu, nebo je prázdná.
- `emu_settings_set` přijímá klíče `GIDE/connected`, `GIDE/base`,
  `GIDE/hdd0_filepath`, `GIDE/hdd0_readonly`, `GIDE/hdd1_filepath`
  a `GIDE/hdd1_readonly`, všechny platí hned.

## Referenční INI klíče

| Klíč | Hodnoty | Výchozí |
|------|---------|---------|
| `[GIDE] connected` | `0`, `1` | `0` |
| `[GIDE] base` | `0x10`, `0x20`, `0x30`, `0x40`, `0x80`, `0x90`, `0xB0`, na MZ-700 i `0xA0` | `0x80` |
| `[GIDE] hdd0_filepath`, `hdd1_filepath` | cesta k obrazu (relativní vůči adresáři konfigurace) | prázdná |
| `[GIDE] hdd0_readonly`, `hdd1_readonly` | `0`, `1` | `0` |

## Co je model emulátoru

Dokumentace karty neříká všechno. Tyto věci jsou volba emulátoru a na
skutečné desce mohou být jinak `[neověřeno]`:

- obsah pomocných registrů karty po zapnutí,
- co se přečte, když chybí oba disky (0FFh) nebo jen master,
- čtení dat v době, kdy je disk nenabízí (0FFh),
- rok v hodinách: 80 až 99 znamená 19xx, 00 až 79 znamená 20xx,
- chování hodin po zápisu neplatného data.

Příkazy disku se provedou okamžitě, zpoždění skutečného disku emulátor
nenapodobuje. Nepodporuje DMA, ATAPI, LBA48, 8bitový režim disku ani
přerušení od disku.

## Zdroje

- Tilmann Reh: popis karty `GIDE.txt` (1995) a rovnice obvodů GAL
- KC-Club: klubové listy ke kartě (2001) a časopis KC-News 1/2002
- Epson: příručka obvodu RTC-72421
- ATA-2, návrh normy X3T10/0948D, revize 4c
