# QuickDisk (QD) - uživatelská dokumentace

QuickDisk je sériový diskový subsystém Sharp MZ-1F11 připojený přes SIO
porty 0xF4-0xF7. Emulátor mz800new podporuje tři režimy:

| Režim    | Popis                                                                         |
|----------|-------------------------------------------------------------------------------|
| IMAGE    | obraz QD diskety .MZQ, .QDF nebo .QD (typicky 64 kB užitečně)                |
| VIRTUAL  | adresář s .MZF soubory, dynamicky se prezentuje jako QD obsah                 |
| UNICARD  | image, který spravuje UNICARD FW (read-only z pohledu emulátoru)              |

IMAGE a UNICARD běží přes abstrakci nad memory driverem a file driverem -
stejný mechanismus jako FDC. VIRTUAL režim má samostatnou I/O cestu.

Médium se vkládá v menu HW & Devices > Quick Disk > QD Drive: **Mount
Image...** (režim IMAGE) nebo **Mount Directory...** (režim VIRTUAL) a
podnabídka **Recent** s naposledy vloženými obrazy nebo adresáři (nejvýš
12, celá cesta v tooltipu). Obojí je dostupné jen s prázdnou mechanikou.
Recent nabízí jen položky, které mechanika v současném režimu bere (soubor
obrazu, nebo adresář); soubor, který už neexistuje, se nevloží, z historie
se odstraní a emulátor to ohlásí. Hned po otevření podnabídky může klik
skončit zprávou "Still checking whether the file exists. Try again in a
moment", než emulátor na pozadí zjistí, zda soubory existují.

Virtuální Quick Disk nese soubory `.mzf` z adresáře (bez podadresářů)
v pořadí podle jména bez ohledu na velikost písmen (`hra10.mzf` je před
`hra2.mzf`), nejvýš prvních 127. Na pořadí adresáře v systému nezáleží,
disk je proto ve Windows i v Linuxu stejný. Při kontrolním čtení, které
monitor ROM dělá po uložení souboru, je uložený soubor poslední; další
čtení disku ho vrátí na místo podle jména.

Ukládaný soubor vzniká v adresáři jako `qd_temp-<náhodné znaky>.tmp` a jméno
`.mzf` dostane, až když je celý. Několik spuštěných emulátorů se stejným
adresářem si tak soubory nepoškodí. Když ale během ukládání v adresáři
přibude jiný soubor `.mzf`, monitor ROM ohlásí `QD:Hard err`, i když se
soubor uložil celý. Přerušené uložení (vysunutí disku, reset) po sobě
dočasný soubor smaže. Jméno z počítače se znakem, který systém ve
jménu souboru nedovolí (ve Windows například `?`), se uložit nedá:
emulátor to ohlásí a soubor v adresáři nevznikne.

## Obrazy MZQ a QDF

Režim IMAGE bere dva formáty obrazu. Dialog Mount Image... nabízí obě
přípony; formát se pozná podle obsahu, ne podle přípony: soubor, který
začíná textem `-QD format-`, je QDF, každý jiný MZQ.

| Formát | Co obsahuje | Jak ho emulátor čte a zapisuje |
|--------|-------------|--------------------------------|
| MZQ | jen bloky disku za sebou, bez hlavičky souboru: před každým blokem jeden bajt 00h a synchronizace, na konci bloku místo kontrolního součtu text `CRC` | jako dřív: program čte bloky v pořadí; kontrolní součet v souboru není, chybu součtu čtení nikdy nedá |
| QDF | hlavička 16 bajtů (`-QD format-`) a za ní celá stopa disku tak, jak ji přečetla mechanika: mezery, synchronizace, bloky i jejich kontrolní součty (CRC-16), obvykle 81 920 bajtů | jako stopu: hlava se po ní posouvá v čase emulace, program čte a zapisuje přesně ty bajty, které leží pod hlavou |

Obraz QDF se do mechaniky vkládá tak, jak je, a jde do něj zapisovat
stejně jako do obrazu MZQ (Write Protected, režim ukládání, obnovovací
kopie, viz níže). Tím se dají používat i disky, které se do MZQ převést
nedají: disky s ochranou proti kopírování (např. blok se značkou 01h)
nebo s bloky za koncem toho, co ukazuje počet bloků. Emulátor nic
nepřevádí a nic nedoplňuje:

- **Kontrolní součty** bloků čte program ze stopy. Blok s chybným
  součtem dá stejnou chybu jako na skutečné mechanice (monitor ROM hlásí
  Hard error).
- **Mezery** mezi bloky vznikají při zápisu podle času emulovaného
  programu, tak jako na skutečné mechanice. Disk naformátovaný a zapsaný
  v emulátoru proto nemusí mít mezery stejně dlouhé jako disk přečtený ze
  skutečné mechaniky.
- **Konec stopy** je konec souboru: za ním čte program 0FFh a chybu
  kontrolního součtu, zápis za konec se zahodí.

Program zapíše na disk jen se zapnutým signálem RTS kanálu A (registr WR5
obvodu SIO, bit 1), který v mechanice povoluje zápis. Samotné zapnutí
vysílače (bit 3), například hodnotou 08h nebo 18h, nezapíše nic. Platí to
pro obrazy MZQ i QDF a pro Quick Disk z adresáře. Quick Disk karty Unicard
RTS nekontroluje, stejně jako firmware karty.

Rychlost stopy je 6,5 MHz / 512 (asi 12 695 bajtů za sekundu), na všech
emulovaných strojích stejná. Na skutečné mechanice změřená není; sedí
s délkou mezer, které zapisuje ROM, a s obrazy QDF skutečných disků.

Soubor QDF větší než 331 848 bajtů (čtyřnásobek délky emulovaného disku
a hlavička) se nevloží (takový soubor není jedna strana Quick Disku),
stejně jako soubor se samotnou hlavičkou bez stopy. Prázdná stopa (samé
nuly) se vloží: je to disk, který program ještě musí naformátovat (QF
v monitoru).

Obraz MZQ zapsaný ve verzi 2.0.8 a starší může mít u některého souboru
vadný konec (za daty chybí text `CRC`). Záleželo na datech souboru a ROM
přitom ohlásila `OK!`. Takový soubor se v emulátoru načte správně, v jiném
programu ale nemusí; opravíte ho tím, že ho načtete a uložíte na nový disk.
Vadný konec ukáže MCP nástroj `emu_qd_dir` (problém `body_tail`).

Nové jméno v dialogu **Mount Image...** vytvoří prázdnou stopu QDF pro
`.qdf`, naformátovaný obraz FlashFloppy pro `.qd` nebo prázdný MZQ
pro ostatní jména.
Vložený obraz vyměníte volbou **Re-Mount...**. Při zrušení dialogu, chybě
otevření nového obrazu nebo chybě uložení zůstane v mechanice původní obraz.

## Obrazy Sharp legacy, HxC a FlashFloppy

Emulátor pozná všechny tři varianty `.qd` podle obsahu a používá pro ně
logické bloky Quick Disku. Při uložení zachová formát, velikost a bajty
mimo zapisovanou část obrazu. V režimu **Cached** mění QF a QS obraz v
paměti. Na disk změny uloží **Save now**, vysunutí, výměna nebo ukončení
emulátoru. V režimu **Discard** zůstávají změny v paměti. Ochrana
nepodporované stopy se vyhodnocuje samostatně od oprávnění souboru.
HxC podporuje jednu stopu, jednu stranu a kódování MFM.

**Save Copy As → Original QD Format...** uloží kopii ve stejné variantě.
U obrazu bez změn je kopie shodná bajt po bajtu. V režimu Cached se
původní soubor nahradí až po úplném zápisu a ověření nového obrazu.
Při chybě zůstanou změny v paměti.

## Nový obraz a kopie obrazu

**Create New Image** v menu Quick Disk vytvoří soubor s novým diskem;
do mechaniky ho nevloží (vložte ho přes Mount Image...).

| Položka | Výsledek |
|---------|----------|
| Formatted MZQ... | disk po formátování QF v monitoru ROM MZ-800 (blok s počtem 0 souborů), 82 958 bajtů |
| Blank MZQ... | nenaformátovaný disk, 82 958 bajtů nul |
| Formatted QDF... | naformátovaný disk jako stopa QDF, 16 + 81 920 bajtů |
| Blank QDF... | prázdná stopa QDF (nuly), 16 + 81 920 bajtů |
| Sharp legacy QD..., HxC QD..., FlashFloppy QD... | naformátovaný obraz `.qd` ve vybrané variantě |

Na nenaformátovaném disku monitor nenajde ani prázdný adresář; nejdřív ho
naformátujte (QF). Emulátor nepřepíše soubor vloženého obrazu ani soubor,
do kterého zapisuje jiné médium (disketa, RAM disk, druhá mechanika
karty Unicard); takový soubor odmítne s chybovou zprávou.

**Save Copy As** (MZQ Image... nebo QDF Image...) uloží kopii vloženého
disku do nového souboru, včetně neuložených změn. Mechanika dál pracuje
se svým souborem, vložený obraz se nemění. Kopie ve stejném formátu, jako
má vložený obraz, je bajt po bajtu shodná s diskem v mechanice. Kopie
v druhém formátu je převod:

- **QDF -> MZQ:** MZQ nenese délky mezer ani kontrolní součty. Blok
  s chybným součtem dostane platný konec; blok, který přetéká konec stopy,
  a nenulové bajty mimo bloky se vynechají.
- **MZQ -> QDF:** bloky se zapíšou se stejnými mezerami jako
  u naformátovaného disku z Create New Image a se skutečnými kontrolními
  součty. Když se bloky do stopy nevejdou, kopie se neuloží.

Když se kopie od disku v mechanice liší, emulátor ukáže zprávu
s výčtem rozdílů; rozdíl, kvůli kterému by program na kopii přečetl něco
jiného, je chyba.

## Quick Disk z příkazové řádky

Quick Disk jde vložit už při startu emulátoru:

```
mz1500emu --qd hra.mzq
mz1500emu --qd hra.qdf
mz800emu --qd adresar-mzf --qd-readonly
```

`--qd <soubor>` vloží obraz `.mzq`, `.qdf` nebo `.qd` (formát se pozná podle
hlavičky jako v dialogu Mount Image...) a přepne mechaniku na **MZ 1F11**;
`--qd <adresář>` vloží adresář jako virtuální Quick Disk (jako Mount
Directory...). Médium nahradí médium z INI, i když je mechanika na
zavaděči Unicard (výchozí stav s připojeným Unicardem, viz další oddíl):
pro tento běh se mechanika přepne na MZ 1F11 nebo na virtuální Quick Disk
a Unicard zůstane připojený. Cesta a typ mechaniky se při ukončení uloží
do INI stejně jako po vložení z menu (`--no-save-ini` ukládání vypne);
příští start s připojeným Unicardem přepne mechaniku na zavaděč Unicard
jako obvykle.

`--qd-readonly` chrání Quick Disk proti zápisu jen pro tento běh (jako
Write Protected v menu, ale bez zápisu do INI); platí i pro médium z INI
a pro média vložená později.

Chybějící soubor nebo adresář nebo `--qd` zadaná dvakrát ukončí emulátor
chybou ještě před startem. Obraz, který nejde otevřít (např. obraz QDF
bez stopy nebo příliš velký), je chyba: v `--headless` emulátor skončí s kódem 3, v okně
emulace zůstane v pauze a chyba jde na chybový výstup (stderr). Volby
fungují ve všech binárkách (MZ-800, MZ-700, MZ-1500) i s `--mcp-pipe`.
Spolu s `--run-mzf <soubor> --run-mzf-device qd` najde program spuštěný
z příkazové řádky disk už v mechanice.

## Quick Disk s připojeným Unicardem

S připojeným Unicardem (výchozí nastavení) přepne emulátor Quick Disk na
zavaděč Unicard (HW & Devices > Quick Disk > **Unicard Boot Loader**) při
každém startu a pokaždé, když se Unicard připojí. Je to záměr: z Quick
Disku se zavádí Unicard Manager (RESET + Q). Obraz .MZQ uložený v INI
(`mz1f11_std_filepath`) se pak při startu nevloží, ani když byl vložený
před ukončením emulátoru; INI si jeho cestu ponechá (a při ukončení
uloží typ mechaniky UNICARD). Přepnutí Quick Disku v menu na **MZ 1F11**
nebo odpojení Unicardu obraz z INI vloží, stejně jako start s odpojeným
Unicardem; bez obrazu v INI zůstane mechanika prázdná. Přepnutí zpět na
zavaděč Unicard uloženou cestu nemění.

Platí pro všechny firmwary karty. Jen s firmwarem 0.37 a ROM diskem ve stavu
**Unicard** (HW & Devices > ROM Disk, INI `[ROMDISK] state`, viz
[romdisk.md](romdisk.md)) zavádí karta manažer bez Quick Disku (z RAM disku karty) a Quick Disk na zavaděč
nepřepíná; **Unicard Boot Loader** jde zvolit ručně. Když má karta v souboru
`unicard/qd.cfg` vlastní obraz Quick Disku (0.37 a 0.26 na MZ-700), vloží
se do mechaniky místo zavaděče; viz [unicard.md](unicard.md). Na MZ-1500
jde obraz z `qd.cfg` u firmwaru 0.26 do druhé mechaniky karty na portech
74h až 77h a tato mechanika (0F4h až 0F7h) se nemění. Obraz karty karta
po vypnutí motoru vymění za další stranu (`HRA_A.MZQ` -> `HRA_B.MZQ`), viz
[unicard.md](unicard.md) a volba **Auto-change Quick Disk side** v menu
Unicard.

## Storage mode (IMAGE / UNICARD)

Volba se persistuje v INI klíči `mz1f11_storage_mode`.

| Mode    | Co se děje                                                                |
|---------|---------------------------------------------------------------------------|
| CACHED  | Celý .MZQ image se načte do RAM (memory driver). Změny se drží v RAM      |
|         | bufferu, do souboru se zapíšou až při motor-off, umount, exitu emu nebo   |
|         | manuálním "Save now". Default. Nízká I/O režie, riziko ztráty při crashi. |
| DIRECT  | Žádný RAM buffer, každý byte jde přímo na soubor (file driver). Vyšší    |
|         | I/O režie, ale write je perzistentní okamžitě.                            |
| DISCARD | Image se načte do RAM (memory driver), všechny writes končí JEN v RAM    |
|         | bufferu. Při motor-off / close / exit se NIC nezapíše zpět. Pro test runs |
|         | bez modifikace zdrojového souboru. "Save now" tlačítko umí jednorázový    |
|         | force-save i v tomto módu.                                                |

### Přepnutí storage mode za běhu

Z UI menu "Storage mode" lze přepnout mode kdykoliv. Pokud existují
neuložené změny (RAM dirty buffer v CACHED/DISCARD) a přepínáte do
jiného modu, otevře se popup se třemi volbami:

1. **Save and switch** - flush RAM bufferu do souboru a teprve pak přepni
2. **Switch and discard** - zahodit RAM změny a přepnout
3. **Cancel** - zrušit přepnutí

Přepnutí z CACHED bez popupu kopii se změnami nejdřív uloží. Když soubor
nejde zapsat, režim se nezmění a změny zůstanou v paměti (zpráva).
Uložení platí jen tehdy, když se zapsal celý obraz a soubor se bez chyby
zavřel; zkrácený zápis (plný disk) se počítá jako chyba a další uložení
zapíše obraz zase celý.

## Vysunutí, výměna a odpojení se změnami, které nejde uložit

Vysunutí (Unmount, overlay menu F10, MCP `emu_media_eject`), vložení jiného
obrazu přes vložený (Mount Image..., Recent, overlay menu, MCP `emu_media_insert`)
a odpojení nebo přepnutí mechaniky (Not Connected, MZ 1F11, Virtual - Mapped
Directory, Unicard Boot Loader v menu, MCP `emu_periph_attach`
a `emu_periph_detach`) nejdřív uloží
změny vloženého obrazu. Když uložení selže (soubor jen pro čtení, plný disk,
mechanika ukazuje na jiný soubor), zásah se odmítne a obraz i změny zůstanou.
GUI ukáže okno **Unsaved changes** s volbou **Eject without saving**,
**Replace without saving** nebo **Disconnect without saving**; MCP vrátí
chybu `Unsaved changes: ...` a argument `discard_unsaved: true` změny
zahodí. Volba v okně platí jen pro obraz, který okno ukázalo: když se
mezitím vymění (i za týž soubor vložený znovu), nic se neprovede (zpráva).
Výměna navíc nejdřív ověří, že existující nový soubor jde otevřít;
když ne, mechanika drží dosavadní obraz. Viz README.md, oddíl Jeden soubor,
jeden zapisovatel.

Obraz v režimu CACHED (i Save now) se ukládá přes obnovovací kopii:
nejdřív se celý zapíše do nového souboru
`<jméno>.rescue-YYYYMMDD-HHMMSS.<přípona>` vedle originálu (přípona
originálu, `.mzq` nebo `.qdf`; když to nejde, do
podadresáře `rescue` konfiguračního adresáře) a teprve pak se přepíše
originál; po úspěchu se kopie smaže. Když zápis originálu selže, kopie
zůstane a chyba (i v okně **Unsaved changes**) uvede její cestu. Při
zavření okna emulátoru se obraz, který uložit nejde, ukáže v okně **Disk
images not saved** (Retry, Save as..., Cancel quit, Quit anyway).
Podrobnosti a postup obnovy dat z kopie viz README.md, oddíly Uložení
obrazu diskety a Quick Disku, Ukončení s neuloženými obrazy a Obnova dat
z obnovovací kopie.

## Read-Only model

Effective R/O = `user_readonly || fs_readonly || shared_readonly`.

| Pole          | Význam                                                                 |
|---------------|------------------------------------------------------------------------|
| user_readonly | Persistentní user volba. INI klíč `mz1f11_write_protected`. Mirror v UI |
|               | jako "Write Protected" checkbox.                                       |
| fs_readonly   | Runtime auto-detekce: pokud k souboru nelze získat write access, je 1. |
|               | V UI signalizováno labelem "[FS R/O]" pod checkboxem.                  |
| shared_readonly | Runtime: do souboru už zapisuje jiné médium (disketa, RAM disk,      |
|               | druhá mechanika karty Unicard); obraz se vloží chráněný proti zápisu  |
|               | a emulátor to vypíše na chybový výstup. Jeden soubor má nejvýš        |
|               | jednoho zapisovatele (README.md, oddíl Jeden soubor, jeden zapisovatel). |
| readonly      | Effective hodnota. Když je 1, zápis přes SIO selže (host vidí write    |
|               | protect error).                                                        |

`fs_readonly` se přepočte při každém otevření image. `user_readonly`
se mění výhradně user akcí přes UI checkbox nebo INI při startu.
Při zavření image se všechny vynulují (mount cycle z čistého stavu).

Zapnutí Write Protected u mechaniky, která zapisuje, nejdřív uloží
neuložené změny (CACHED), v režimu Direct dopíše zápisy programu do
souboru, aby je hned viděl jiný zapisovatel. Když to nejde, ochrana se
nezapne a změny zůstanou v paměti. Zrušení ochrany v režimu Direct nejdřív otevře soubor
pro zápis; soubor zamčený nebo jen pro čtení až po vložení ochranu nechá
zapnutou. Soubor jen pro čtení už při vložení disk chrání dál, zrušení
jen uloží volbu.

Vložení jiného obrazu přes vložený obraz dosavadní obraz nejdřív zavře
a uloží, stejně jako Unmount.

## UNICARD lock

V režimu UNICARD určuje ochranu a režim ukládání karta podle média:

| Médium | Write Protected | Storage mode |
|--------|-----------------|--------------|
| Zavaděč (`mzfloader.mzq` nebo náhradní zavaděč firmwaru) | ano | Cached |
| Obraz karty z `unicard/qd.cfg` | ne (jen soubor jen pro čtení) | Direct, karta do obrazu zapisuje |
| Obraz karty z `unicard/qd.cfg` s **Read-only SD** | ne | Discard, změny jen v paměti |

Obraz z `qd.cfg` může být MZQ i QDF; QDF karta zapisuje stejně jako MZQ.
Skutečný firmware karty formát QDF nezná, obraz QDF v `qd.cfg` je
rozšíření emulátoru (viz [unicard.md](unicard.md)).

- INI hodnoty `mz1f11_write_protected` a `mz1f11_storage_mode` se
  **nepřepisují** (user pref pro IMAGE režim zůstává intaktní)
- UI controly Write Protected + Storage mode jsou v UNICARD režimu
  zašedlé a ukazují skutečný stav média; bublina nad nimi řekne, které
  médium karta vložila a jak s ním zachází

## QDisk State debugger window

Z menu DBG / "QDisk State" lze otevřít okno se stavem QD subsystému.
Okno se obnovuje každý snímek; hodnota, která se změnila po aspoň půl
sekundě klidu, je půl sekundy jantarová. Název pole v kódu emulátoru je
v bublině nad jménem řádku. Okno zavře i klávesa Esc.

- **Drive status**: stavové slovo mechaniky jako hex a čtyři buňky
  READONLY, SYNC, HEAD HOME, READY (bity IMG_READONLY, IMG_SYNC,
  HEAD_HOME, IMG_READY); pod jménem režim (Image / Virtual / Unicard)
  a stav připojení.
- **SIO registers**: tabulka se sloupci Channel A a Channel B a řádky
  WR0 až WR7 a RR0 až RR2, každý hex a osm buněk s bity. Pod tabulkou
  Register pointer A / B (registr vybraný pro příští zápis na řídicí
  port).
- **Drive / Storage**: File, Head position (bytes) s ukazatelem polohy,
  Storage mode, Read-only (výsledná ochrana a v závorce důvody user /
  file system), Output CRC16, Image open, Handler type, Handler status,
  Buffer size, Size requested at open, Buffer written, Unsaved changes,
  Changes in RAM. Řádky ovladače obrazu mají pomlčku, když obraz není
  otevřený nebo ovladač nedrží obraz v paměti.
- **Virtual mode** (jen režim VIRTUAL): Virtual state, Files, Current
  file, Saved file name, MZF body size, MZF file (open / closed).

Open/close přes menu DBG / "QDisk State" (toggle).

## Snapshot kompatibilita

Snapshot QD subsystému ukládá:

- chip kontinuita: SIO channel registry, image_position, status
- u obrazu QDF stav stopy: kde v čase emulace je hlava, co vysílač právě
  zapisuje (mezera, synchronizace, data, kontrolní součet) a stav příjmu.
  Snapshot uložený uprostřed čtení nebo zápisu QDF po načtení pokračuje
  bajt po bajtu stejně.
- informativní info: `filename`, effective `readonly`

**Co se NEUKLÁDÁ:**
- Memory buffer obsah .MZQ image (snapshot obsah disku nenese; neuložené
  změny zůstávají po načtení snapshotu v mechanice, viz níže)
- User INI nastavení (`storage_mode`, `user_readonly`) - INI je SSOT
  pro user pref; snapshot je SSOT pro chip kontinuitu
- Stav virtuálního Quick Disku (který soubor MZF je rozečtený); snapshot
  uložený uprostřed čtení nebo zápisu ve virtuálním režimu proto po načtení
  nemusí pokračovat správně

**Po snapshot load:** vložený Quick Disk patří k emulátoru, ne ke stavu
emulovaného počítače. Načtení snapshotu disk nevkládá, nevyměňuje ani
nevysouvá: mechanika si nechá obraz, který v ní byl před načtením, i s jeho
jménem souboru, ochranou proti zápisu, režimem ukládání a neuloženými
změnami; prázdná mechanika zůstane prázdná. Ze snapshotu se obnoví stav
čipu SIO a mechaniky (poloha hlavy, synchronizace). Zda emulovaný počítač
vidí v mechanice disk a zda je chráněný proti zápisu, se řídí tím, co je
skutečně vložené, ne snapshotem. Neuložené změny se dál ukládají do
souboru, ze kterého byl obraz vložen.

Pokud byl při uložení snapshotu vložený jiný Quick Disk než teď (jiný
soubor, prázdná mechanika místo plné nebo naopak), emulátor to po načtení
ohlásí řádkem ve zprávě společné s disketami (viz fdc.md):

```
The snapshot was saved with different disks:
Quick Disk: game.mzq (now: work.mzq)
The inserted disks were kept.
```

Emulovaný program pak pokračuje nad jiným obsahem, než s jakým počítal;
poloha hlavy zůstává ze snapshotu, takže program, který byl při uložení
uprostřed čtení, čte od stejného místa jiný disk. Chcete-li pokračovat
přesně tam, kde snapshot vznikl, vložte disk uvedený ve zprávě a snapshot
načtěte znovu. Opakované načtení se stejným rozdílem zprávu znovu
neukazuje. Adresář virtuálního Quick Disku snapshot nenese, proto se
neporovnává.

Typ mechaniky (obraz, virtuální adresář, Unicard) a její připojení jsou
součást stavu počítače a berou se ze snapshotu jen pro běh; INI si drží
volbu uživatele. Když snapshot přepne mechaniku mezi obrazem (nebo
Unicardem) a virtuálním adresářem, vložené médium k novému druhu mechaniky
nepatří: emulátor ho zavře jako při vysunutí (neuložené změny uloží do
jeho souboru) a vloží médium, které má pro nový druh mechaniky v INI,
stejně jako při startu. Mezi typy obraz a Unicard zůstává vložený obraz
na místě.

**Obraz se neuloží do jiného souboru, než ze kterého byl načten.** Tuto
pojistku má mechanika navíc: kdyby jméno souboru u mechaniky označovalo
jiný soubor, než ze kterého mechanika svůj obraz načetla, emulátor kopii
z paměti do souboru nezapíše (Save now, vypnutí motoru, vysunutí,
ukončení, "Save and switch") a ohlásí "The Quick Disk was not saved: the
drive now refers to a different image file than the one it was loaded
from. Re-insert the image to continue." Neuložené změny pak zůstávají jen
v paměti: vysunutí a výměnu obrazu emulátor odmítne s oknem **Unsaved
changes** (viz výše) a při zavření okna emulátoru je okno **Disk images
not saved** nabídne uložit do jiného souboru (**Save as...**).
Po běžném načtení snapshotu k tomu nedochází. Nastat to může po návratu zpět
v čase během nahrávání záznamu vstupů: tam emulátor mechanice vrací jméno
souboru ze snapshotu, aby přehrání odpovídalo nahrávce.

## Známé limity

- **VIRTUAL nemá storage_mode** - jeho I/O cesta je vždy přímo na soubor
  per .MZF (žádná RAM cache). Storage mode UI control je v VIRTUAL módu
  irrelevantní.
- **Per-drive struktura není** - QD je fyzicky jedna mechanika, druhý
  disk se nedá mountnout (na rozdíl od FDC, kde jsou dva drive sloty A/B).
- **Memory buffer .MZQ se ne-persistuje v snapshotu** - viz výše.
- **Stav virtuálního Quick Disku se v snapshotu neukládá** - viz výše.

## Referenční INI klíče

| Klíč                          | Typ     | Default  | Význam                              |
|-------------------------------|---------|----------|-------------------------------------|
| `mz1f11_connected`            | BOOL    | 0        | QD subsystém zapnutý                |
| `mz1f11_type`                 | INT     | 0        | 0=IMAGE, 1=VIRTUAL, 2=UNICARD       |
| `mz1f11_std_filepath`         | TEXT    | ""       | Cesta k obrazu .MZQ nebo .QDF       |
| `mz1f11_virtual_filepath`     | TEXT    | ""       | Cesta k adresáři s .MZF soubory     |
| `mz1f11_write_protected`      | BOOL    | 0        | user_readonly                       |
| `mz1f11_storage_mode`         | TEXT    | "cached" | "cached" / "direct" / "discard"     |
