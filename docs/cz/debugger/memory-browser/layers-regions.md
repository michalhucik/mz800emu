# Memory Browser - Layers, panel Regions, Multi-view

## 1. Co je to a k čemu

Memory Browser má kromě hlavního hex view tři rozšiřující subsystémy,
které umožňují inspekci paměti nad rámec prostého bajtového dumpu:

- **Panel Layers** (vpravo) - vrstvové vizualizace přes hex buňky
  (CDL, heatmap, změny proti snapshotu, zmrazené bajty) + symboly
  a bookmarky v ASCII sloupci
- **Panel Regions** (vlevo) - hierarchický strom paměťových oblastí
  per architektura, s ohledem na connected/disconnected HW
- **Multi-instance** - 5 nezávislých Memory Browser oken pro
  paralelní pohled na různé oblasti

Oba boční panely jde zobrazit a skrýt přepínači panelů vpravo
v toolbaru nebo přes **View > Regions Panel** / **View > Layers Panel**.
Jejich šířka se mění tažením úchytu mezi panely, takže si každý uživatel
rozmístí prostor podle potřeby. Šířky se ukládají v logických jednotkách,
takže po změně měřítka UI zůstanou správné.


## 2. Panel Layers

Panel vpravo od hex view s nadpisem **LAYERS**. Obsahuje vzájemně
nezávislé přepínatelné vrstvy (toggle ON/OFF). Default je všechny
**OFF**, stav persistuje per instance v INI.

### Stav záznamu

Nahoře v panelu ukazuje kontrolka s textem **Recording** nebo **Not
recording** stav záznamu Memory Heatmap / CDL. Bublina kontrolky
napíše, kde se záznam zapíná.

### Přehled vrstev

Každý řádek vrstvy má barevný vzorek, který ukazuje barvu, jakou vrstva
dává bajtům (= legenda barev hex view).

| Vrstva | Vizualizace | Zdroj dat |
|--------|-------------|-----------|
| **Code (X)** | modré pozadí buňky | Code/Data Logger - byte vykonán jako instrukce |
| **Data read (R)** | zelené pozadí buňky | CDL - byte přečten daty (LD A,(HL) apod.) |
| **Data write (W)** | červené pozadí buňky | CDL - byte zapsán daty |
| **Heatmap** | gradient cool -> hot | access count s log normalizací (= chladné pro málo, horké pro hodně) |
| **Snapshot changes** | magenta highlight | změněné byty od posledního snapshotu (viz níže) |
| **Symbols** | (bez vzorku) jména symbolů v ASCII sloupci | sym_db |

Pod nadpisem **FROZEN BYTES** je **Show frozen bytes** (fialový vzorek) -
byty zmrazené přes edit-tools ("lock byte" cheat) dostanou fialové
pozadí - a počet `Frozen: N`.

CDL vrstvy se mohou kombinovat - byte který byl jak instrukce tak data
(typický u SMC kódu) bude mít smíchané pozadí podle Z-order vykreslení.

### Heatmap normalizace

Heatmap používá log škálu, protože raw access count má v praxi řády
rozdílu (frekvenčně volaná rutina vs. inicializační kód). Bez log škály
by hot region drtil veškerý jiný signál na nulu.

### Snapshot

Pod nadpisem **SNAPSHOT** panel ukazuje `Snapshot: N B` (velikost
pořízeného snapshotu) nebo `No snapshot` a tlačítka **Take Snapshot**
a **Clear** (zahodí snapshot).

Postup:

1. Klikni **Take Snapshot** - emulátor uloží baseline kopii aktuálního
   obsahu regionu
2. Pokračuj v emulaci / udělej akci, kterou chceš sledovat
3. Zapni vrstvu **Snapshot changes** - magenta highlight označí byty,
   které se od baseline změnily

### Symbol overlay v ASCII column

Pokud sym_db obsahuje symbol odpovídající adrese řádku, ASCII sloupec
před vlastním textem ASCII zobrazí jméno symbolu jantarově. Hover nad
symbolem ukáže tooltip s:

- **name** - identifikátor symbolu
- **kind** - label / map / NoICE / sjasmplus / bookmark
- **comment** - poznámka ze symbolu, pokud existuje

### Bookmarky

Pravý klik na bajt v hex view -> kontextové menu **Add Bookmark**.
Bookmark se uloží do sym_db jako záznam s kindem **BOOKMARK**. V
1-znakovém mark sloupci se zobrazí marker `*`. Bookmarky se upravují
v okně [Bookmarks](../bookmarks.md).

Bookmarky jsou sdílené napříč všemi Memory Browser instancemi (= sym_db
je globální).


## 3. Panel Regions

Panel vlevo od hex view s nadpisem **REGIONS**. Obsahuje hierarchický
strom paměťových oblastí dostupných v aktuální architektuře. Vybraný
region má zvýrazněný řádek s modrým pruhem u levého okraje. Nepřipojené
regiony jsou šedé s bublinou `Not connected` (= viditelné jako
placeholder, ale nelze do nich přepnout).

Tytéž regiony nabízí výběr regionu v toolbaru (ve skupinách, se stejnými
jmény, např. `Logical Z80`, `User RAM`, `Prohibited shadow`,
`Ramdisk PEZIK 0x68`). Vedle něj jsou podle regionu další rozbalovací
seznamy: u Memext **RAM / FLASH** a **Bank**, u Ramdisk STD a PEZIK
**Bank**, u rozšiřujícího zařízení region zařízení.

### Stromová struktura (per arch)

Strom respektuje rozdíly mezi mz800, mz700 a mz1500:

- **Logical Z80 (current)** (64 KB) - to, co CPU vidí přes aktuální
  banking
- **User RAM** (64 KB) - bare RAM bez ROM overlay
- **Monitor ROM** - lower 4 KB + upper 8 KB
- **CG-ROM** (4 KB) - znakový generátor; jde upravovat (oddíl **CG-ROM**
  okna [Character Generator](../character-generator.md))
- **VRAM**
  - Physical Planes I / II / III / IV (8 KB každý, MZ-800;
    III a IV jen pokud je exVRAM connected)
  - VRAM 700 char + attr (2 KB každý, jen v 700 / 700-compat módu)
- **CG-RAM** (4 KB, jen v 700 módu)
- **PCG bank 1 / 2 / 3** (8 KB každá, jen MZ-1500)
- **Memext** (Luftner / PEHU, jen pokud connected)
  - RAM bank 0x00 .. 0x7F (po 4 KB; 8 KB banka PEHU N je zobrazená jako dvě
    4 KB části 2*N a 2*N + 1)
  - FLASH bank 0x00 .. 0xN (Luftner, read-only)
- **Ramdisk STD** (pokud connected, počet bank podle typu)
- **Ramdisk PEZIK 0x68** + **0xE8** (pokud connected)
- **Prohibited shadow**
- **Expansion devices**

### Per-row physical origin label

V **Logical Z80** view (= co CPU vidí přes banking) se za ASCII
sloupcem volitelně zobrazí tlumený štítek původu řádku:

```
... ASCII ...  | RAM
... ASCII ...  | ROM lower
... ASCII ...  | Memext bank 0x4A
```

Přepínač je **View > Origin Labels** (mimo region Logical Z80 zakázaný).
Při ladění banking situací (= "proč CPU čte z této adresy zrovna tohle")
je tento štítek klíčový.

### Stav bankování (per arch)

Pravá strana stavového řádku dole v okně ukazuje stav bankování; obsah
závisí na architektuře:

| Arch | Indikátory |
|------|------------|
| **MZ-800** | `[PROHIBITED]`, `[SCRW640]`, `[HICOLOR]`, `[VBANK]`, když jsou aktivní, `MZ-700` / `MZ-800` (režim) a `DMD 0x..` |
| **MZ-700** | `[PROHIBITED]` (pokud aktivní) |
| **MZ-1500** | (nic, MZ-1500 nemá ekvivalentní banking flags) |

PROHIBITED značí stav, kdy ROM monitor write-protectoval RAM oblast
přes hardwarový mechanismus.

Levá strana stavového řádku ukazuje u regionu jeho velikost, `R/W` nebo
`R/O`, `mapped` / `not mapped` a `Z80 base 0x....`.

### Cross-window "Show in Memory Map"

Pravý klik v hex view -> **Show in Memory Map**. Otevře okno
**Memory Map** a focusne ho na 4 KB stránku odpovídající aktuální
adrese kurzoru. Užitečné při kombinaci Memory Browser + Memory Map
pro pochopení banking state.

### PEZIK byte order

U PEZIK ramdisku ukazuje stavový řádek port, banku a pořadí bajtů,
např. `PEZIK port 0x68, bank N, byte order native`.


## 4. Multi-instance

Memory Browser je k dispozici v **5 nezávislých instancích**
(`MB_INSTANCE_COUNT = 5`):

- **main** - hlavní okno, otevírá se default z menu Debugger
- **#2 .. #5** - sekundární okna, otevírají se z menu
  **Debugger -> Other memory browsers -> Memory Browser #N**

Všech pět oken vypadá stejně (lišta menu, toolbar, panely, stavový řádek).

### Per-instance state izolace

Každá instance má vlastní nezávislý stav pro:

- aktuální region (= co se zobrazuje)
- encoding (= jak interpretovat ASCII sloupec)
- pozice kurzoru, scroll, selection
- layers (= které vrstvy ON/OFF)
- šířky panelů (šířka panelu Regions, šířka panelu Layers)
- přepínač Origin Labels
- zprávy ve stavovém řádku - zpráva patří oknu, ve kterém akce proběhla

Dialogy se otevírají vystředěné nad oknem, které je otevřelo. Fill Memory
otevřený z Memory Browser #2 vyplní region okna #2.

### Sdílené napříč instancemi

Některé položky jsou logicky globální (= ne per-instance):

- **freeze bytes** - jeden globální seznam zmrazených bytů
- **bookmarks** - sym_db je jeden pro celý emulátor
- **annotations** - poznámky k bytům

Když přidáš bookmark v main instanci, objeví se okamžitě i v #2..#5.

### Stable IDs

ImGui okna používají three-hash stable ID konvenci, aby title bar mohl
měnit dynamicky bez ztráty docking/position state:

```
"Memory Browser###mb_main"
"Memory Browser #2###mb_2"
"Memory Browser #3###mb_3"
"Memory Browser #4###mb_4"
"Memory Browser #5###mb_5"
```

### Persistence

Per-instance state se ukládá do cfgmain INI v separátních sekcích:

- `[MEMBROWSER_WINDOW_MAIN]`
- `[MEMBROWSER_WINDOW_2]` .. `[MEMBROWSER_WINDOW_5]`

### DBG Workplace integration

Každá instance má vlastní toggle ve **DBG Workplace** systému, takže
ji lze zapínat / vypínat s celou workplace konfigurací (= např.
"profiling workplace" má jen main + #2, "memory debug workplace" má
všech 5).


## 5. Typické use cases

### Najít všechen kód v Logical Z80

1. Region: **Logical Z80**
2. Zapni vrstvu **Code (X)** (kontrolka nahoře v panelu ukazuje, zda
   záznam běží)
3. Scrolluj hex view - modré pozadí ukazuje, co Z80 vykonal
   jako instrukce
4. **Tip**: spárovat s **Heatmap** pro vizuální "hot paths" (= často
   vykonávané instrukce budou současně modré + horké)

### Sledování paměťových změn během gameplay

1. Region: **User RAM** (= banking-aware "co CPU vidí jako RAM")
2. **Pause** emulátoru
3. Klikni **Take Snapshot** v panelu Layers (baseline)
4. **Resume** + udělej krátkou herní akci (= jedna akce na sledování)
5. **Pause** + zapni vrstvu **Snapshot changes**
6. Magenta highlight ukáže byty, které se změnily

### Cheat lock (freeze HP)

1. Najdi byte s HP (search v Memory Browser nebo manual scroll)
2. Pravý klik -> **Freeze Byte (= 0xNN)**
3. Emulátor každý frame přepíše hodnotu zpět na zmrazený obsah
4. Zapni **Show frozen bytes** pro vizuální badge na zmrazených
   adresách

### Multi-window porovnání 2 oblastí

1. Otevři **main** Memory Browser
2. Otevři **#2** přes Menu Debugger -> Other memory browsers ->
   Memory Browser #2
3. Main přepni na region X, #2 na region Y
4. Roztáhni okna v ImGui side-by-side pro paralelní pohled


## 6. Související

- [hex-view](hex-view.md) - core hex viewer + edit, stavový řádek
- [search](search.md) - search engine
- [edit-tools](edit-tools.md) - undo/redo, fill, annotations, freeze
- [Memory Map](../memory-map.md) - banking + memext per stránku
- [Symbols](../symbols.md) - symbol browser (sym_db)
- [Bookmarks](../bookmarks.md) - bookmark editor
