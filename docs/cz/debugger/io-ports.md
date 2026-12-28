# I/O Ports panel

I/O Ports panel je strukturovaný pohled na všechny dokumentované I/O
porty Sharp MZ-800 / MZ-700 / MZ-1500 inspirovaný no$gba IO Map.
Zobrazí bit-by-bit popis registrů, live hodnoty, activity tracking
("heat map") a IORQ history.

## Obsah

- [Účel panelu](#účel-panelu)
- [Architektura](#architektura)
- [Naming konvence](#naming-konvence)
- [Zdroje dat](#zdroje-dat)
- [0xCF 16-bit CRTC family](#0xcf-16-bit-crtc-family)
- [Banking decoded view](#banking-decoded-view)
- [Cross-window navigation](#cross-window-navigation)
- [Activity tracking](#activity-tracking)
- [History ring buffer](#history-ring-buffer)
- [History tab UI](#history-tab-ui)
- [Filter syntax](#filter-syntax)
- [Memory-mapped I/O 0xE000-0xE008](#memory-mapped-io-0xe000-0xe008)
- [Persistence (cfg sekce)](#persistence-cfg-sekce)
- [Use cases](#use-cases)
- [Troubleshooting](#troubleshooting)
- [Související panely](#související-panely)

## Účel panelu

Panel slouží debuggeru k:

1. **Real-time pohled** na stav HW periferií (GDG, 8255 PPI, 8253 CTC,
   Z80 PIO, FDC, banking, PSG, joystick) bez nutnosti procházet emulátor
   internal state v hex vieweru.
2. **Bit-by-bit dekódování** každého registru - žádné raw byte hodnoty
   bez kontextu.
3. **Heat map** aktivity (= které porty CPU akce právě "dráždí") přes
   sliding window 1 s.
4. **History** - chronologický seznam IN/OUT/MR/MW eventů s filtrem
   podle PC, portu, frame, cyklu, hodnoty, adresy.
5. **Quick Add BP** - pravým klikem na port se vygeneruje smart
   breakpoint:
   - IORQ entry -> `IORQ_R` / `IORQ_W` (pre-fill `port` field)
   - MMIO entry (0xE000-0xE008) -> `MEM_R` / `MEM_W` (pre-fill `addr`
     field)

## Architektura

Okno se otevírá a zavírá zkratkou Alt+I. Výchozí velikost okna je
980 x 580, nejmenší 760 x 360.

Rozvržení shora dolů:

1. Nabídková lišta **View**.
2. Záložky **Overview** (default) a **History** (chronologie).
3. Jedna řada nástrojů (lišta) zvolené záložky.
4. Tělo záložky.
5. Stavový řádek.

```
+-- I/O Ports ----------------------------------------------------------------+
| View                                                                        |
| [Overview] [History]                                                        |
| [Filter by name, address or direction  99 / 99] [Track]    [Reset Activity] |
+----------------+------------------------------------------------------------+
| DEVICE         | ADDRESS  | NAME             | VALUE | BITS     | R/W | ACTIVITY | REC |
| All         99 | GDG video  12                                              |
| GDG video   12 | > 0xCC   | GDG - WF (W)     | 0x01  | 00000001 | W   |    0/s | [x] |
| 8255 PPI     4 | > 0xCD   | GDG - RF (W)     | 0x01  | 00000001 | W   |    0/s | [x] |
| 8253 CTC     4 | > 0xCE   | GDG - DMD (W)    | 0x08  | 00001000 | W   |    0/s | [x] |
| FDC (stand.) 8 | > 0xCE   | GDG - Status (R) | 0x21  | 00100001 | R   |   50/s | [x] |
| ...            | ...                                                        |
+----------------+------------------------------------------------------------+
| Tracking                                History: 282 events, capacity 10000 |
+-----------------------------------------------------------------------------+
```

### Nabídka View

| Položka | Co dělá |
|---------|---------|
| **History Capacity** | Podnabídka **1000**, **5000**, **10000**, **25000**, **50000**; současná kapacita je zatržená - viz [History ring buffer](#history-ring-buffer) |
| **Heat Thresholds...** | Otevře dialog **Heat Thresholds** s prahy barvení aktivity - viz [Activity tracking](#activity-tracking) |
| **Reset Activity** | Vynuluje čítače aktivity všech portů (totéž tlačítko je v liště záložky Overview) |

### Lišta záložky Overview

Zleva:

- **Pole filtru** s ikonou lupy a zástupným textem "Filter by name,
  address or direction". Uvnitř pole vpravo je počet "zobrazeno /
  celkem" a křížek pro smazání textu. Filtr je podřetězec bez ohledu na
  velikost písmen; hledá se ve jméně portu, v adrese (hex, čtyři i dvě
  číslice) a ve směru (R, W, R/W).
- Přepínací tlačítko **Track** - zapíná a vypíná sledování (čítače
  aktivity a zápis do historie). Zapnuté má akcentní linku dole. Totéž
  tlačítko je v liště záložky History.
- Vpravo **Reset Activity** - vynuluje čítače aktivity všech portů.

### Seznam Device

Vlevo v těle záložky je seznam **Device**: řádek **All** a pod ním
zařízení v tomto pořadí: GDG video, 8255 PPI, 8253 CTC, FDC (standard),
FDC1 (secondary), Memory banking, Memory expansion (MemExt), PSG sound,
PSG (stereo SN76489 x2), Joystick, Z80 PIO, MZ-700 mem-mapped IO (na
MZ-700 "Mem-mapped IO"), CMT loader hack, Unicard (SD/FAT storage),
Ramdisk (Pezik / Std), IDE8 (8-bit ATA), QDISK (Z80 SIO), Expansion
devices.

- V seznamu jsou jen zařízení, která mají na dané sestavě aspoň jeden
  port.
- Karta GIDE v seznamu není, protože má volitelnou základnu. Její porty
  ukazuje okno [Bus Map](bus-map.md).
- U každého řádku je vpravo počet portů, které prošly filtrem.
- Když je ve filtru text, seznam ukazuje jen zařízení, která mají aspoň
  jeden port vyhovující filtru. Vybrané zařízení v seznamu zůstává, i
  když filtru nevyhovuje žádný jeho port (s počtem 0).
- Klik zařízení vybere a tabulka vpravo ukáže jen jeho porty. **All**
  ukáže porty všech zařízení; porty pak dělí řádky s názvem zařízení
  a počtem jeho portů.
- Výběr platí do konce běhu programu (do konfigurace se neukládá). Když
  vybrané zařízení ze sestavy zmizí (například odpojením řadiče),
  vybere se **All**.

### Tabulka portů

Sloupce: **Address**, **Name**, **Value**, **Bits**, **R/W**,
**Activity**, **Rec**. Záhlaví zůstává při posuvu nahoře.

| Sloupec | Význam |
|---------|--------|
| Address | `0xCE`; u rodiny 0xCF<RR> a u MMIO čtyři číslice (`0xCF06`, `0xE008`). Port s rozpisem bitů má před adresou šipku; klik na buňku rozpis rozbalí a sbalí. Pravý klik otevře kontextovou nabídku |
| Name | Jméno portu z katalogu |
| Value | Aktuální hodnota portu (`0x08`) |
| Bits | Hodnota po bitech: osm buněk, bit 7 vlevo, buňka s jedničkou je vyplněná |
| R/W | Směr: `R`, `W` nebo `R/W` |
| Activity | Počet přístupů za sekundu (`N/s`); při vypnutém sledování `--` |
| Rec | Zaškrtávátko zápisu přístupů na port do historie |

**Value sloupec:** Pokud port nemá readable mirror a ještě nezachytil
žádný IORQ event, zobrazí `??` s tooltipem "No data captured" a sloupec
Bits ukáže `--------`. Pokud hodnota pochází z cache, má tooltip "Last
cached value N frames ago"; je-li starší než 500 frames (~10 s při
50 Hz), je zobrazena zašedle.

**Zvýraznění změny:** Když se hodnota portu změní, jsou Value a buňky
změněných bitů půl sekundy jantarové. Zvýrazní se jen změna hodnoty,
která se předtím aspoň půl sekundy neměnila; po otevření okna se půl
sekundy počítá od té chvíle.

**Barvení řádku podle aktivity:** Port s aktivitou od prahu "Green text
from" má zelený text řádku, od prahu "Red background from" navíc
červený podklad - viz [Activity tracking](#activity-tracking).

**Kontextová nabídka buňky Address** (pravý klik):

- **Add IORQ R BP**, **Add IORQ W BP** - u MMIO entries **Add MEM R
  BP**, **Add MEM W BP**.
- **Reset activity counter** - vynuluje čítač aktivity tohoto portu.
- **Show in History tab** - přepne na záložku History a nastaví její
  filtr na port (přepíše dosavadní filtr): `port:XX`, u rodiny
  0xCF<RR> `port16:XXXX` se sběrnicovou adresou, u MMIO `addr:XXXX`.
- **Show in Memory Map** - jen u portů mapování paměti, viz
  [Cross-window navigation](#cross-window-navigation).

**Rozpis bitů:** Rozbalený port má pod sebou řádky ve dvou sloupcích:
vlevo značka bitu neproporcionálním písmem (`bit 3 [1]`, u vícebitového
pole `bits 1..0 [10] = 2 (0x2)`), vpravo význam (jméno a popis
z katalogu; bit bez jména se vypisuje jen popisem). Port s dekodérem
hodnoty má navíc řádek `decoded` se slovním popisem hodnoty; port,
který má jen dekodér hodnoty, ukáže jen tento řádek. Značka pole, jehož
bity se právě změnily, je jantarová.

**Rec sloupec:** Per-port checkbox v Overview slouží jako selective
recording mask - odškrtnutí potlačí zápis IORQ na ten port do History
ring bufferu. Mask má rozsah 256 (low byte IORQ). Default je vše
recordováno. Použití: zaznamenat jen události, které sledujeme (jeden
konkrétní port, zbytek vypnutý) bez záplavy high-frequency portů
(klávesnice, status polling). U MMIO entries je checkbox zakázaný -
MMIO eventy se zaznamenávají vždy.

**Filtr bez shody:** Když filtr skryje všechny porty, tabulka ukáže
"No ports match the filter." (u vybraného zařízení "No ports of this
device match the filter.") a tlačítko **Clear Filter**, které filtr
smaže.

### Stavový řádek

Vlevo stav sledování: "Tracking" (zeleně) nebo "Not tracking"
(jantarově); na záložce History při chybě filtru místo toho
"Filter error: ..." (červeně). Vpravo "History: N events, capacity M".

## Naming konvence

Pro každý port v katalogu platí formát:

```
<chip> - <function> (<dir>)
```

kde `<dir>` patří do {`R`, `W`, `R/W`}.

**Příklady:**

| Kategorie | Příklad name |
|-----------|--------------|
| GDG | `GDG - WF (W)`, `GDG - DMD (W)`, `GDG - Status (R)` |
| 8255 PPI | `8255 PPI - Port A (R/W)`, `8255 PPI - Control (W)` |
| 8253 CTC | `8253 CTC - Counter 0 (R/W)`, `8253 CTC - Control (W)` |
| Z80 PIO | `Z80 PIO - Port A data (R/W)` |
| FDC | `FDC - Status / Command (R/W)` |
| PSG (MZ-800) | `PSG - SN76489 (W)`, `PSG - Stereo left (W)` |
| PSG stereo (MZ-1500) | `PSG stereo - L Latch (W)`, `PSG stereo - R Latch (W)` (samostatná sekce "PSG (stereo SN76489 x2)" v Overview) |
| Voice card (MZ-1500) | `Voice card - MZ-1M08 (R/W)` (port 0xE8, konektor hlasové karty; karta se neemuluje) |
| Memory banking | `Memory bank - E0 (R/W)` .. `Memory bank - E6 (R/W)` (Sharp banking přes GDG dispatch) |
| Memory expansion | `Memory ext - MEMEXT bank (R/W)` (port 0xE7, separátní MemExt karta pod Sharp bankingem) |
| Joystick | `JOY0 (R)`, `JOY1 (R)` |
| MZ-700 mmio | `MZ-700 mmio - PPI Port A (R/W)`, `MZ-700 mmio - GDG DMD/Status (R/W)` |
| CMT hack | `CMT hack - Load file (W)`, `CMT hack - Read MZF body (W)` |
| Unicard | `Unicard - CMD (R/W)`, `Unicard - DATA (R/W)` |
| Ramdisk | `Ramdisk - Pezik 68 bank 0 (R/W)`, `Ramdisk - Std read (R)` |
| IDE8 | `IDE8 - Data (R/W)`, `IDE8 - Status / Command (R/W)` |
| QDISK | `QDISK - SIO Data A (R/W)`, `QDISK - SIO Ctrl B (R/W)` |

**Multi-entry per adresa:** Pokud IORQ IN a IORQ OUT na téže adrese mají
různý význam, jsou v katalogu dva oddělené entries:

| Addr | OUT entry | IN entry |
|------|-----------|----------|
| 0xCE | `GDG - DMD (W)` | `GDG - Status (R)` |
| 0xF0 | `GDG - Palette (W)` | `JOY0 (R)` |
| 0xF1 | `GDG - Palette (W)` | `JOY1 (R)` |

UI je zobrazí jako dva řádky se samostatnými bit popisy a direction tagy.

## Zdroje dat

Panel kombinuje tři informační zdroje:

1. **Statický katalog** (compile-time):
   - Adresa, name, direction, bit-by-bit popisy, decode helpers,
     architektura (MZ-700 / MZ-800 / MZ-1500 / ALL).

2. **Live emulator state** (runtime):
   - Pro každý port se hodnota čte přímo z interních struktur emulátoru
     **side-effect free**, nikdy přes IORQ dispatch (= side-effect na
     chip latch).
   - Pro write-only porty (WF/RF) emulátor drží mirror v interní
     struktuře - z té čteme.
   - Pokud port nemá readable mirror (skutečné write-only HW bez
     interního storage), UI zkusí poslední cached IORQ value (per směr
     R/W) zachycenou v aktivitě. Pokud ani cache nemá data, zobrazí `??`
     s tooltipem.
   - **Last-write cache pattern** (write-only sequencer registry): pro
     Control Word PPI/CTC/PIO není možný non-destructive read z chipu,
     ale debugger drží cache zachycující poslední CPU write. Sloupec Value
     v Overview tak ukazuje aktuální obsah Control Word i pro tyto
     registry.

3. **Dynamic activity / history** (runtime, gated):
   - Sliding window hits/s per port.
   - Ring buffer N IORQ + MMIO eventů.
   - Hot-path hook gated přes interní flag - panel zavřený = zero
     overhead.

## 0xCF 16-bit CRTC family

GDG má skupinu **16-bit IORQ portů** s sběrnicovou adresou `0xRRCF`:

```asm
; nastavení BCOL na černou
XOR  A
LD   BC, 06CFh    ; B=06h (register index), C=0xCF
OUT  (C), A
```

Z80 OUT (C),A pattern: B = register index, C = port = 0xCF.
**MZ konvence notace:** `0xCF<RR>` (= human-readable).

Sub-registry (všechny W-only):

| MZ notace | B reg | Význam |
|-----------|-------|--------|
| 0xCF01 | 01 | SOF0 (scroll offset low 8 bits) |
| 0xCF02 | 02 | SOF1 (scroll offset upper 2 bits, bity 0-1) |
| 0xCF03 | 03 | SW (scroll width) |
| 0xCF04 | 04 | SSA (scroll start address) |
| 0xCF05 | 05 | SEA (scroll end address) |
| 0xCF06 | 06 | BCOL (border color, 4 bity) |
| 0xCF07 | 07 | CKSW (Superimpose enable, bit 7) |

**UI zobrazení:**
- Sloupec "Address" zobrazí MZ notaci `0xCF01`..`0xCF07`.
- Tooltip popisuje sběrnicovou adresu `0xRRCF`.
- Read mirror je k dispozici pro SOF0/SOF1, SW, SSA, SEA a BCOL. Pro
  CKSW mirror neexistuje; aktuální stav signálu CKSW lze číst v 0xCE
  Status registru, bit 2.
- CKSW = 1 zkracuje každý obrazový řádek z 1136 na 1120 taktů pixelových
  hodin (pravý border přijde o 16 bodů). Čip si bit načítá jednou za
  řádek na sestupné hraně HBLN, takže zápis před ní zkrátí už tento řádek
  a pozdější zápis až následující. Chování podle simulace netlistu GDG,
  na skutečném MZ-800 neměřeno.

**IORQ_W BP integrace:** Při akci "Add IORQ W BP" z 0xCF<RR> entry UI
automaticky nastaví `port_mode = BP_PORT_16BIT`. Default 8-bit mód by
matchnul všech 7 0xCF<RR> portů (= jen low byte 0xCF).

**MZ-1500 nepodporuje** 0xCF family ani HW scroll (= dostupné jen pro
MZ-800).

## Banking decoded view

Banking porty 0xE0-0xE6 v Overview tabu zobrazují dekódovaný Sharp
banking state. Skutečný banking state není v IORQ portu (= write-only
dispatch do GDG), ale v bajtu mapy paměti (per-arch bitfield). MZ-800
navíc závisí na GDG DMD bit 3 (700 compat vs 800 native mode).

Všech 7 entries 0xE0-0xE6 sdílí stejnou hex hodnotu (= global state,
ne per-port; podobně jako WD279x, kde 4 různé porty ukazují různé
registry téhož chipu), plus per-arch popisky flagů.

**Per-arch bit popisky:**

| Arch | Flag dekódy |
|------|-------------|
| MZ-800 | 5 flagů: `ROM_0000`, `ROM_1000`, `CGRAM_VRAM`, `ROM_E000`, `PROHIBITED`. Bity 2-3 mají význam závislý na DMD bit 3 - popisek pokrývá oba módy (700/800). |
| MZ-700 | 3 flagy: `ROM_0000`, `ROM_E000`, `PROHIBITED` |
| MZ-1500 | 2 flagy + 3-bit `SPEC` pole: `ROM_0000`, `ROM_UPPER`, `SPEC` (0=None, 1=CGROM, 2=PCG1, 3=PCG2, 4=PCG3 v D000-EFFF). UI hint přeloží `SPEC` na symbolický název. |

**Naming split:** Sekce v Overview je rozdělená na **"Memory banking"**
(porty 0xE0-0xE6 = Sharp banking via GDG dispatch) a **"Memory expansion
(MemExt)"** (port 0xE7 = paměťová extenze 64 kB -> 512 kB SRAM, oddělená
HW karta pod Sharp bankingem).

## Cross-window navigation

Banking entries 0xE0-0xE6 + MemExt 0xE7 mají v kontextové nabídce buňky
Address (pravý klik v tabulce Overview) položku **"Show in Memory
Map"**, která otevře a zafokusuje Memory Map debug okno.

Důvod: MemExt 0xE7 per-port mirror v Overview nedává smysl (16-byte
multi-page state); Memory Map okno už plně zobrazuje MemExt sloupec
per 4 kB stránku, takže cross-window klik je správné UX řešení i pro
Sharp banking porty.

Viz [memory-map.md](memory-map.md) pro detaily Memory Map okna.

V opačném směru otevírají okno I/O Ports na konkrétním portu okna Bus
Map (**Show in I/O Ports**) a Events (**Show port in Overview**): okno
se vynese do popředí, přepne na záložku Overview, vybere v seznamu
Device zařízení portu a posune tabulku na jeho řádek.

## Activity tracking

Per port (full 16-bit IORQ adresa) sliding window:

- **Bucket array:** 60 bucketů, 1 bucket = 1 emulační frame (~20 ms při 50 Hz).
- **Window size:** posledních 50 bucketů ~ 1 s.
- **Advance:** posun bucketů probíhá na konci každého frame.
- **Reset:** **Reset Activity** v liště záložky Overview nebo v nabídce
  **View** (všechny porty), nebo per-port položkou **Reset activity
  counter** v kontextové nabídce buňky Address.

Sledování se zapíná a vypíná přepínacím tlačítkem **Track** v liště
obou záložek; stavový řádek ukazuje "Tracking" nebo "Not tracking".

UI sloupec **Activity** zobrazí `N/s` (při vypnutém sledování `--`)
plus barvení řádku per heat map prahy: od prvního prahu má řádek portu
zelený text, od druhého navíc červený podklad. Při vypnutém sledování
se řádky nebarví. Dva prahy jsou
configurable přes cfg klíče v sekci `[IO_PORTS_PANEL]`:

| Cfg klíč | Default | Smysl |
|----------|---------|-------|
| `heat_text_active` | 1 | hits/s práh pro zelený text aktivního řádku (= "port není mrtvý") |
| `heat_bg_hot` | 10000 | hits/s práh pro červený bg tint bottleneck řádku (= "hot port, podívat se") |

UI: dialog **Heat Thresholds** (nabídka **View > Heat Thresholds...**)
s řádkem "Heat coloring thresholds (hits/s):", poli **Green text from**
(1 až 1000000) a **Red background from** (1 až 10000000) a tlačítky
**Reset to defaults** a **Close**. Hodnoty platí hned; Enter i Esc
dialog zavřou.

**Counters per směr:** Activity je rozdělená na IN counter a OUT counter.
Pro port jako 0xF0 (W = GDG Palette, R = JOY0) ukazuje Overview aktivitu
zvlášť na W řádku a R řádku - tak že zápis na Palette nezvyšuje activity
JOY0 R řádku a naopak.

**Performance:** hot-path hook gated přes interní tracking flag. Default
je zapnuto, ale gated na otevřené okno - panel zavřený = jeden flag
check + branch predictor = zero overhead. Při otevřeném panelu = pole
indexace + uint16 saturated inkrement.

## History ring buffer

Per IORQ + MMIO event záznam obsahuje: frame, scanline, pixel column,
CPU cycle, PC, port (resp. MMIO adresu), value, flagy (READ / MEMORY).
Velikost záznamu je 20 bajtů.

**Capacity:** default 10000 events (~200 KB). Nabídka **View > History
Capacity** nabízí hodnoty 1000 / 5000 / 10000 / 25000 / 50000 (současná
je zatržená). Změna realokuje buffer a resetuje historii; nad
neprázdnou historií se okno nejdřív zeptá ("Change History Capacity?" /
"Change the history capacity to N events? The M recorded events will be
discarded.", tlačítka **Cancel** a **Change**). Počet zaznamenaných
událostí a kapacitu ukazuje stavový řádek vpravo ("History: N events,
capacity M").

**Ring layout:**
- `head` - next write index (modulo capacity).
- `count` - capped at capacity.
- `overflow` - příznak po prvním wrap-around.
- Logické indexování od 0 = nejstarší, count-1 = nejnovější.

**Hook:** gated přes stejný tracking flag jako activity.

## History tab UI

**Layout:**

```
+-- I/O Ports (History tab) ---------------------------------------------------+
| [Y port:CE pc:4042 (! for negate)  282 / 282  x] (?) [Track]  [Follow] [Clear] |
+------------------------------------------------------------------------------+
| FRAME | LINE | PX | CPU CYCLE | PC     | TYPE   | PORT   | ADDRESS | VALUE | DESCRIPTION |
| 1234  | 128  | 42 | 4567890   | 0x4042 | -> OUT | 0xCE   | -       | 0x02  | GDG DMD: 320x200x16 |
| 1234  | 130  | 50 | 4567920   | 0x4055 | -> OUT | 0xCF06 | -       | 0x05  | GDG BCOL = 5 |
| 1235  |  50  | 30 | 4571200   | 0x40A0 | <- MR  | -      | 0xE001  | 0xC2  | MMIO PPI Port B read |
+================================ tažná lišta =================================+
| Frame      1235                     PC       [0x40A0]                        |
| Line       50                       Type     MR                              |
| Px         30                       Address  0xE001                          |
| CPU Cycle  4571200                  Value    0xC2                            |
| Description  MMIO PPI Port B read                                            |
+------------------------------------------------------------------------------+
| Tracking                                 History: 282 events, capacity 10000 |
+------------------------------------------------------------------------------+
```

**Lišta** (zleva):

- **Pole filtru** s ikonou trychtýře a zástupným textem
  `port:CE pc:4042 (! for negate)`. Uvnitř pole vpravo je počet
  "zobrazeno / celkem" a křížek pro smazání textu. Syntax viz
  [Filter syntax](#filter-syntax); při chybě syntaxe má pole červený
  rámeček - viz [Parse error](#parse-error).
- **Ikona otazníku** - klik otevře nápovědu syntaxe filtru.
- Přepínací tlačítko **Track** - stejné jako v liště záložky Overview.
- Vpravo přepínač **Follow** a tlačítko **Clear** - viz níže.

**Sloupce tabulky:**

| Sloupec | Význam |
|---------|--------|
| Frame | Číslo emulačního frame v okamžiku záznamu |
| Line | Beam row 0..311 v okamžiku záznamu |
| Px | Pixel column ve scanline |
| CPU Cycle | Kumulativní T-state cycle CPU |
| PC | Adresa instrukce |
| Type | Šipka směru (čtení doleva, zápis doprava) a text `IN` / `OUT` (IORQ) nebo `MR` / `MW` (MMIO) |
| Port | IORQ MZ notace (`0xCE`, `0xCF06`); MMIO event = `-` |
| Address | MMIO addr (`0xE001`); IORQ event = `-` |
| Value | `0x%02X` |
| Description | Smart decode per port + fallback na catalog name |

Záhlaví zůstává při posuvu nahoře. Šířky sloupců se ukládají.

**Řádkové barvy:**

- IN  = zelený text   - IORQ read
- OUT = jantarový text - IORQ write
- MR  = modrý text    - MMIO read
- MW  = červený text  - MMIO write

Aplikuje se na celý řádek (všech 10 sloupců). Barva je určená podle
kombinace flagů (READ, MEMORY). Typ nese i text a šipka ve sloupci
Type, barva je jen pomůcka.

**Description column:**

Smart per-port dekoder vrací krátký lidsky čitelný popis události. Pro
nejdůležitější porty (banking E0-E7, GDG DMD/BCOL/palette, PPI keyboard,
CTC, FDC, PSG, Z80 PIO, joystick) nabízí value-decoded popis. Pro porty
bez explicit decoderu se použije fallback z catalog name.

Příklady IORQ:
- 0xCE OUT 0x02 -> "GDG DMD: 320x200x16"
- 0xCF06 OUT 0x05 -> "GDG BCOL = 5"
- 0xE0 OUT -> "MEM: unmap ROM 0000 + ROM 1000"
- 0xE7 OUT 0x03 -> "MEM: MEMEXT bank 3"
- 0xD0 IN -> "PPI Port A (keyboard col read)"
- 0xF7 OUT -> "Z80 SIO (Quick Disk)"

Příklady MMIO:
- MR 0xE001 -> "MMIO PPI Port B read"
- MW 0xE008 0x0E -> "MMIO CTC0 GATE0 = 0 (audio gate)"
- MR 0xE004 -> "MMIO CTC counter 0 (audio)"

**Výběr řádku a panel detailu:**

Click řádku v tabulce:

1. Označí řádek visually.
2. Zobrazí detail události v panelu pod tabulkou.
3. Vypne **Follow** (= chce inspect, vybraný řádek neodjede).

Výběr se drží události, ne pořadí v historii: po zaplnění historie
zůstává zvýraznění i detail na téže události a výběr zanikne, až když
událost z historie vypadne.

Panel detailu ukazuje vlevo **Frame**, **Line**, **Px** a **CPU
Cycle**, vpravo **PC** (tlačítko), **Type**, **Port** (u MMIO eventu
**Address**) a **Value**, pod tím **Description**.

Panel detailu pro IORQ event:

```
Frame      130135                     PC     [0x2BCF]
Line       106                        Type   IN
Px         42                         Port   0xCE
CPU Cycle  4567890                    Value  0x70
Description  GDG Status (VBLN/HBLN/VSY/HSY)
```

Panel detailu pro MMIO event:

```
Frame      130135                     PC       [0x2BCF]
Line       106                        Type     MR
Px         42                         Address  0xE001
CPU Cycle  4567890                    Value    0xC2
Description  MMIO PPI Port B read
```

Port name lookup používá multi-entry handling (= správně rozliší 0xCE
IN "Status" od 0xCE OUT "DMD").

Bez výběru panel ukazuje "No event selected" / "Click a row to see
details".

**Klikatelné PC v panelu detailu:**

Hodnota **PC** v panelu detailu je vykreslená jako tlačítko. Akce:

- **LMB klik** -> focus do Disassembly #1 (primary), viz
  [disassembly.md](disassembly.md). Otevře debug okno pokud zavřené +
  auto-disable Follow PC pokud běží.
- **RMB klik** -> popup s položkami:

  1. **Focus to... ▶** submenu s 5 položkami "Disassembly #1..#5"
  2. **Add to bookmarks** - přidá záložku na PC adresu (symbol jméno
     pokud existuje, jinak `#XXXX` hex; comment prázdný; otevře
     Bookmarks okno)
  3. **Add breakpoint** - vytvoří PC_EXEC BP na PC

Tooltip na hover: "Focus to primary disassembly. Right-click for
additional actions."

**Panel detailu - tažná lišta:**

Mezi tabulkou a panelem detailu je vodorovná tažná lišta. Tahem svisle
lze výšku panelu měnit v rozsahu 60..400 (default 160). Výška je
persistovaná v cfg klíči `detail_panel_height`.

**Follow:**

- Default ON.
- Přepínač **Follow** je v liště záložky History vpravo.
- Zapnutý drží tabulku na nejnovějším řádku.
- Odrolování nahoru (kolečkem, posuvníkem) ho vypne (= respektuje user
  akci). Vypne ho také výběr řádku (klik levým i pravým tlačítkem).
- Klik na **Follow** ho zapne a tabulka skočí na konec.

**Clear:** tlačítko v liště vpravo zahodí všechny eventy. Okno se
nejdřív zeptá ("Clear I/O History?" / "Discard all N recorded I/O
events?", tlačítka **Cancel** a **Clear**). S prázdnou historií je
tlačítko zakázané.

**Kontextová nabídka řádku:** pravý klik kdekoli na řádku řádek vybere
a otevře nabídku - viz
[UI quick-actions](#ui-quick-actions-right-click-row).

**Prázdné stavy tabulky:**

| Situace | Co tabulka ukáže |
|---------|------------------|
| Sledování vypnuté a žádné události | "Tracking is off" / "Port accesses are recorded only while Track is on." a tlačítko **Start Tracking**, které sledování zapne |
| Sledování zapnuté a žádné události | "No I/O events yet" / "Port accesses appear here as the emulated machine runs. A paused emulation records nothing." |
| Filtr bez shody | "No rows match the filter." a tlačítko **Clear Filter** |
| Neplatný výraz filtru | "The filter expression is not valid.", text chyby a tlačítko **Clear Filter** |

## Filter syntax

Filter input v History tab podporuje **boolean expression** nad
atomickými tokeny (= leaf): AND / OR / NOT + závorky.

### Gramatika a operátory

```
expr     = or_expr
or_expr  = and_expr  ( ( "|" | "OR" ) and_expr )*
and_expr = unary     ( ( "&" | "AND" | WS )  unary )*
unary    = "!" unary | atom
atom     = "(" expr ")" | leaf_token
```

Operátory v sestupné precedenci:

| Operátor | Význam | Poznámka |
|----------|--------|----------|
| `(` `)` | grouping | nejvyšší precedence |
| `!` | unární NOT | nad leaf tokenem nebo nad závorkou |
| WS, `&`, `AND` | implicit / explicit AND | `AND` je case-sensitive uppercase keyword |
| `\|`, `OR` | OR | nejnižší precedence; `OR` je case-sensitive uppercase keyword |

**Case-sensitivita keywordů:** `AND` a `OR` jsou rezervovaná slova jen
pokud jsou psaná **velkými písmeny**. Lowercase `and` / `or` (případně
`And`, `oR`, ...) se interpretuje jako plain-text name match -
zachovává backward compat pro porty s "OR" v jméně. Symbolové varianty
`&` a `|` jsou samostatné znaky a žádnou case-sensitivitu nemají.

Filter `port:CE pc:4042` se interně parsuje shodně jako
`port:CE & pc:4042` nebo `port:CE AND pc:4042`. Per-token `!` prefix
(= `!port:CE`) je platný a interně se collapse-uje do leaf uzlu
s negate flagem.

### Atomické tokeny (= leaf v boolean výrazu)

| Filter | Význam |
|--------|--------|
| `port:CE` | **low byte match** - `(event.port & 0xFF) == 0xCE`, ignoruje random high byte (8-bit IORQ) |
| `port:C0-CF` | low byte range 0xC0..0xCF (inclusive) |
| `port16:00CE` | **full 16-bit match** - `event.port == 0x00CE` přesně |
| `port16:CF06` | full 16-bit 0xCF06 (= 0xCF family sub-registry) |
| `port16:CF00-CF0F` | full 16-bit range |
| `pc:4042` | PC == 0x4042 |
| `pc:4000-40FF` | PC range 0x4000..0x40FF |
| `frame:>100` | frame > 100 |
| `frame:<100` | frame < 100 |
| `frame:50-150` | frame range 50..150 |
| `frame:42` | frame == 42 |
| `value:42` | value == 0x42 |
| `value:00-7F` | value range 0x00..0x7F |
| `cycle:>1000000` | cumulative T-state cycle > 1M |
| `cycle:<500000` | cycle < 500000 |
| `cycle:1000-2000` | cycle range |
| `addr:E008` | jen MMIO eventy s addr 0xE008 |
| `addr:E000-E008` | MMIO addr range |
| `in` | IN (CPU read) eventy + MR (memory read) |
| `out` | OUT (CPU write) eventy + MW (memory write) |
| `mr` | jen MR (memory read 0xE000-0xE008) |
| `mw` | jen MW (memory write 0xE000-0xE008) |
| `text` | bez prefixu = case-insensitive substring na port name |
| `!port:CE` | exclude low byte 0xCE (token-level negace) |
| `!port16:00CE` | exclude full 16-bit 0x00CE |
| `!pc:4042` | exclude PC 0x4042 |
| `!frame:>100` | invertuje range -> match frame <= 100 |
| `!value:42` | exclude value 0x42 |
| `!in` / `!out` | exclude IN / exclude OUT |
| `!mr` / `!mw` | exclude MR / exclude MW |
| `!addr:E008` | exclude MMIO 0xE008 |
| `!text` | exclude porty jejichž name obsahuje text |

**`port:` vs `port16:`:** Z80 8-bit IORQ instrukce (`OUT (n),A` /
`IN A,(n)`) dávají na adresní bus `(B << 8) | n`, kde B je high byte
z A registru (resp. libovolný stav). Tj. stejná instrukce
`OUT (0xCE),A` se zapíše do historie s různým `event.port`
(0x20CE, 0x40CE, ...) podle aktuálního obsahu A. `port:` prefix
matchuje **jen low byte** a tyto random varianty zachycuje všechny.
`port16:` prefix porovnává **plnou 16-bit hodnotu** - vhodné pro
explicitní `LD BC,nn; OUT (C),A` kde B je deterministický (např.
0xCFXX sub-registry GDG).

Hex literály jsou case-insensitive (`port:CE` = `port:ce`).

### Negace `!`

Negace `!` se chová ve dvou variantách, sémanticky ekvivalentních:

1. **Token-level `!port:CE`** - per-token prefix. Parser interně
   collapse-uje do single LEAF uzlu s `negate=true` flagem.
2. **Sub-expression `!(...)`** - unární NOT nad celým podstromem.
   Invertuje boolean výsledek vyhodnocení podstromu. Příklad:
   `!(port:CE pc:42)` = NOT (port==CE AND pc==42).

**Sémantika pro ne-aplikabilní leaf:** Pokud leaf typu `addr:` /
`mr` / `mw` se vyhodnocuje proti **non-MMIO** eventu (= IORQ), raw
match je vždy false. NOT to flipne na true. Tj. `!addr:E008` projde
i pro čistý IORQ event (= "není v MMIO range 0xE008"). Pokud chceš
filter "jen MMIO eventy mimo 0xE008", kombinuj explicitně:
`!addr:E008 & (mr | mw)`.

### Sjednocená `in` / `out` semantika

- `in`  = matchuje IN i MR (= flags bit READ set)
- `out` = matchuje OUT i MW (= flags bit READ unset)

Pravidla:

- `addr:` filter rejectuje IORQ events.
- `mr` / `mw` rejectuje IORQ + opačný směr.

### Příklady použití

| Use case | Filter |
|----------|--------|
| Sledovat scroll registry | `port16:CF03` (= SW = scroll width) |
| Find paint loop po startu | `frame:>100 port:CE` |
| Border color změny | `port16:CF06` (= BCOL, deterministic B=0xCF) |
| Status reads během VBlank polling | `in port:CE` |
| Vše z PSG init kódu | `pc:4000-40FF out psg` |
| OUT na port CE nebo CF | `port:CE \| port:CF` |
| Dvě nezávislé situace | `(port:CE pc:4000-40FF) \| (port16:CF06 frame:>100)` |
| Hodnota v skupině | `value:42 \| value:43 \| value:44` |
| Vyloučit skupinu | `port:CE !(pc:4000-40FF)` |
| Jen MMIO bez IORQ | `!(in \| out)` (= ekvivalent `mr \| mw` přes negaci) |
| OR uvnitř, AND vně | `pc:4000-40FF & (port:CE \| port:CF)` |
| Dvojitá negace | `!!port:CE` (= `port:CE`) |

### UI quick-actions (right-click row)

Right-click kdekoli na řádku v History tabulce řádek vybere a otevře
kontext menu se čtyřmi podnabídkami, které manipulují s aktuálním
filter stringem. Položky podnabídek jsou tokeny odvozené z události
řádku, každý i s negací (`port:CE` a `!port:CE`):

- **Set Filter** - přepíše filter (= nahradí celý obsah inputu)
  zvoleným tokenem. IORQ event: `port:XX`, `port16:XXXX`, `pc:XXXX`,
  `in` nebo `out`, `value:XX`, `cycle:N` a jejich negace (12 položek).
  MMIO event: `addr:XXXX` místo `port:` a `port16:`, `mr` nebo `mw`
  (10 položek).
- **Add AND** - appendne token s mezerou před (= implicit AND). IORQ
  event: `port:`, `port16:`, `pc:`, `cycle:` a negace (8 položek);
  MMIO event: `addr:`, `pc:`, `cycle:` a negace (6 položek).
- **Add OR** - appendne s ` | ` před (= OR s celým existing filtrem);
  stejné tokeny jako **Add AND**. Pozor na operator precedence: `&` má
  vyšší prioritu než `|`, takže `port:CE | port:CF` + **Add AND** >
  `pc:42` -> `port:CE | port:CF pc:42` = `port:CE OR (port:CF AND
  pc:42)` (= CE bez pc:42 projde). Pro správné "zúžit celý OR řetězec
  AND-em" je podnabídka **Add Group** níže.
- **Add Group** - obalí celý dosavadní filter do závorky a připojí
  token: položky "AND ..." přes `&` (`(current) & token`), položky
  "OR ..." přes `|` (`(current) | token`). Pro prázdný filter
  degraduje na bare token. Nabízí `port:` (u MMIO eventu `addr:`)
  a `pc:`, každý i s negací (8 položek); každá položka má tooltip
  s popisem.

Podnabídka **Add Group** je menší, protože její typický use case je
hrubé zúžení nad existujícím chainem, ne fine-grained tweak.

U MMIO eventu se tokeny `port:` a `port16:` nenabízejí v žádné
podnabídce.

Pod podnabídkami je oddělená položka:

- **Show Port in Overview** - přepne aktivní tab z History na Overview,
  vybere v seznamu Device zařízení portu aktuálního eventu a posune
  tabulku na jeho řádek; řádek se krátce zvýrazní. Filter záložky
  Overview zůstává, jak byl; smaže se jen tehdy, když by port skrýval.

Akce je counterpart k položce **Show in History tab** v kontextové
nabídce buňky Address v Overview (= opačný směr cross-tab navigace).
"Show in History tab" naopak aktuální History filter **přepíše**
(= případný předchozí filter je ztracen).

Nabídka patří události, ne řádku: zůstane otevřená, i když řádek
mezitím odroluje. Když událost z historie vypadne, nabídka místo
položek ukáže "The event is no longer in the history.".

### Limity

- **Filter string buffer:** 128 bajtů.
- **Max AST uzly:** 64. Při přesažení parser ohlásí
  `Expression too complex (max 64 nodes)`. Příliš hluboké vnoření je
  defenzivně chyceno tímtéž limitem.
- **Plain-text name token:** max 63 znaků. Delší ohlásí
  `Name token too long`.

### Parse error

Pokud parser selže, pole filtru dostane **červený rámeček** a stavový
řádek ukáže červeně error message, např.:

```
Filter error: Invalid port hex value (8-bit)
```

Dokud je výraz neplatný, tabulka neukazuje žádné události: místo řádků
je text "The filter expression is not valid.", pod ním text chyby
a tlačítko **Clear Filter**, které filtr smaže.

Možné parse errors:

| Error | Typická příčina |
|-------|-----------------|
| `Invalid port hex value (8-bit)` / `(16-bit)` | špatný hex (např. `port:XYZ`) |
| `Invalid port range (8-bit)` / `(16-bit)` | špatný range (např. `port:XX-YY`) |
| `Invalid pc hex value` / `Invalid pc range` | špatný hex / range za `pc:` |
| `Invalid addr hex value` / `Invalid addr range` | špatný hex / range za `addr:` |
| `Invalid <name> value` / `Invalid <name> range` | špatný hex pro frame/value/cycle |
| `Invalid <name>:>N value` / `Invalid <name>:<N value` | špatný compare literal |
| `Empty <name> value` | prefix bez hodnoty (např. `pc:`) |
| `Empty value after prefix` | obecná varianta téhož |
| `Empty token after '!'` | `!` bez následujícího atomu |
| `Empty expression` | prázdný filter v subexpression |
| `Empty expression before '\|'` / `before '&'` | `\| port:CE`, `& port:CE` |
| `Empty expression after '\|'` | `port:CE \|` (trailing OR) |
| `Empty expression before 'OR'` / `before 'AND'` | totéž s keyword variantou |
| `Empty expression before ')'` | `(port:CE \|)` apod. |
| `Empty expression between two 'OR'` | `port:CE \| \| port:CF` |
| `Empty expression between AND and 'OR'/'\|'` | `port:CE & \| port:CF` |
| `Trailing AND operator` | `port:CE &` |
| `Unexpected operator after AND` | `port:CE & &` |
| `Expected ')'` | nezavřená závorka |
| `Unexpected ')'` | nepárová zavírací závorka |
| `Unexpected token` | např. samostatný `&` na startu |
| `Unexpected trailing token` | text za syntakticky kompletním výrazem |
| `Empty expression in parens` | `()` nebo `!()` |
| `Expression too complex (max 64 nodes)` | příliš velký výraz |
| `Unknown filter prefix` | neznámý prefix před `:` (např. `foo:bar`) |
| `Name token too long` | plain-text token > 63 znaků |

## Memory-mapped I/O 0xE000-0xE008

V MZ-700 mode (banking E2/E0) je dolní polovina ROM space namapována na
mirror PIO/CTC/GDG na adresy 0xE000-0xE008. CPU instrukce
`LD A,(0E000h)` / `LD (0E008h),A` přistupují přes memory bus (MREQ),
ne přes IO bus (IORQ), ale fyzický cíl je stejný HW chip jako u IORQ
0xD0-0xD7 / 0xCE.

I/O Ports panel sleduje tyto MMIO eventy v jednom sjednoceném ringu
s IORQ events. Eventy mají flag `MEMORY` set a směr je rozlišován
flagem `READ`. Type sloupec v History tabulce zobrazí `MR` (memory
read) nebo `MW` (memory write).

**MMIO entries v katalogu:**

| Addr   | Name                              | Direction |
|--------|-----------------------------------|-----------|
| 0xE000 | MZ-700 mmio - PPI Port A (R/W)    | R/W       |
| 0xE001 | MZ-700 mmio - PPI Port B (R/W)    | R/W       |
| 0xE002 | MZ-700 mmio - PPI Port C (R/W)    | R/W       |
| 0xE003 | MZ-700 mmio - PPI Control (W)     | W         |
| 0xE004 | MZ-700 mmio - CTC Counter 0 (R/W) | R/W       |
| 0xE005 | MZ-700 mmio - CTC Counter 1 (R/W) | R/W       |
| 0xE006 | MZ-700 mmio - CTC Counter 2 (R/W) | R/W       |
| 0xE007 | MZ-700 mmio - CTC Control (W)     | W         |
| 0xE008 | MZ-700 mmio - GDG DMD/Status (R/W)| R/W       |

V Overview tabu tvoří 9 entries 0xE000-0xE008 zařízení "MZ-700
mem-mapped IO" v seznamu Device (na MZ-700 "Mem-mapped IO").

**Filter syntax** pro MMIO viz [Filter syntax](#filter-syntax) -
relevantní tokeny: `addr:`, `mr`, `mw`, `!addr:`, `!mr`, `!mw` a
sjednocené `in` / `out`.

**Quick Add MEM BP:** Kontextová nabídka buňky Address u MMIO entry
v Overview nabízí
**Add MEM R BP** a **Add MEM W BP**, které otevřou editor
breakpointu (`New Breakpoint`) s pre-fill `addr` field (= analogie k Add IORQ R/W BP pro
IORQ entries). Viz [breakpoints/types.md](breakpoints/types.md).

## Persistence (cfg sekce)

Sekce `[IO_PORTS_PANEL]` v INI souboru emulátoru (default `mz800emu.ini`
v home dir). Klíče:

| Klíč | Typ | Default | Význam |
|------|-----|---------|--------|
| `history_capacity` | UNSIGNED | 10000 | Velikost ringu (1000-50000) |
| `history_auto_follow` | BOOL | 1 | Přepínač Follow v History tab (default ON) |
| `tracking_active` | BOOL | 1 | IORQ + MMIO tracking (default ON; gated na otevřené okno) |
| `detail_panel_height` | UNSIGNED | 160 | Výška panelu detailu události v logických px (60-400); násobí se měřítkem UI |
| `heat_text_active` | UNSIGNED | 1 | hits/s práh pro zelený text aktivního řádku (rozsah 1..1000000) |
| `heat_bg_hot` | UNSIGNED | 10000 | hits/s práh pro červený bg tint hot řádku (rozsah 1..10000000) |
| `record_mask` | TEXT | (vše 1) | Per-port selective recording mask, 64-hex string = 256 bool flagů; změna z UI přes "Rec" sloupec v Overview |

Klíče `collapse_<sekce>` (sbalení sekcí tabulky Overview) zanikly;
sbalování sekcí nahradil výběr zařízení v seznamu Device. Výběr
zařízení se do konfigurace neukládá.

**Tracking default ON:** klíč `tracking_active` má default `1`.
Tracking je **gated na otevřené okno** - hot-path hook se aktivuje jen
když je IO Ports panel otevřený. Při zavření okna se flag runtime
nastaví na 0 a callback path se vrátí na default (= zero overhead).
Cfg preference zůstává zachovaná pro další otevření.

Pokud uživatel chce **trvale tracking vypnout** (= žádný hot-path hook
ani při otevřeném okně), vypne přepínač **Track** v liště a
nastavení se uloží do INI (`tracking_active = 0`) při exit emulátoru.

**Pozn. cfgmodule UNSIGNED:** Parser parsuje hodnoty vždy jako hex
(kompatibilita se save formátem `0x%02x`). Tj. `history_capacity = 0x2710`
(= 10000 dec). User-editovaný INI s desítkovým literálem se interpretuje
jako hex.

## Use cases

Praktické scénáře použití History tabu při debugu MZ-800 software:

| Use case | Filter | Co očekávat |
|----------|--------|-------------|
| Sledovat scroll registry | `port16:CF03` | OUT events na SW (scroll width) - typicky pri startu obrazu nebo HW scroll efektu |
| Find paint loop po startu | `frame:>100 port:CE` | OUT na DMD po počátečním ROM bootu - obvykle main game loop |
| Border color změny | `port16:CF06` | OUT na BCOL (4-bit barva) - mid-frame raster efekty, animace flagů |
| Status reads během VBlank polling | `in port:CE` | IN z 0xCE Status (bit 7 = VBLN) - typický busy-wait před repaint |
| PSG init kódu | `pc:4000-40FF out psg` | OUT na 0xF2/F3 v rané ROM bootcestě |
| Watch keyboard scan loop | `port:E0` | OUT (8255 PPI Port C, KSTROBE) v keyboard scan |
| FDC operace | `port:DC-DF` | IN/OUT range pro WD279x čtení/zápis - během disk I/O |
| Banking změny | `port:E0-E4` | Memory banking switching - typicky PEHU/RAM/ROM přepínání |

**Workflow doporučení:**

1. Zapnout **Track** v liště (= zapnout zaznamenávání).
2. Spustit emulátor v debugger active mode (= debugger loop musí být
   aktivní, jinak callbacky nejsou bound).
3. Reprodukovat sledovaný scénář v emulátoru (= load MZF, spustit hru).
4. Přepnout na History tab, aplikovat filter (viz tabulka výše).
5. Click řádek pro detail (Frame, Line, Px, CPU Cycle, PC, Type, Port
   nebo Address, Value, Description).
6. Pro bližší analýzu PC adres skočit do disasm panelu kliknutím na
   PC v detail panelu (viz [disassembly.md](disassembly.md)).

## Troubleshooting

**Activity zůstává 0/s i při běhu emulátoru:**

- Zkontrolovat přepínač **Track** v liště (stavový řádek musí ukazovat
  "Tracking", ne "Not tracking"). Default je ON, ale pokud byl dříve
  vypnut a uložen do cfg, zůstává OFF.
- Verify že debugger je v active mode. Pokud ne, hot-path hook se
  nikdy nezavolá. Přepnutí Track triggeruje swap callbacků
  automaticky.
- Verify že emulátor není pause (= žádné nové IORQ).

**History tab je prázdný:**

- Prázdná záložka sama říká proč: "Tracking is off" (s tlačítkem
  **Start Tracking**), "No I/O events yet", nebo "No rows match the
  filter." (s tlačítkem **Clear Filter**).
- Stejné jako "Activity 0/s" - verify Track ON + emulátor běží.
- Pokud Track byl zapnutý právě teď, history začne plnit od tohoto bodu.
  Buffer je in-memory ring, ne persistovaný (= restart emulátoru =
  clear).

**Některé porty zobrazují `??` ve sloupci Value:**

- Není to bug. `??` = port nemá readable mirror v emulátoru:
  - Write-only HW bez interního storage (= no side-effect-free read).
  - Side-effect read (= PPI Port B keyboard scan = strobe pulse).
- Tooltip nad `??` vysvětlí důvod.
- Aktuální stav lze často přečíst nepřímo: GDG status registr 0xCE
  bit 2 čte CKSW signál (= mirror pro 0xCF07).

**Pole filtru má červený rámeček a stavový řádek píše "Filter error: ...":**

- Parser detekoval syntax chybu (= špatný hex literál, missing value,
  invalid range). Dokud je výraz neplatný, tabulka neukazuje žádné
  události a nabízí tlačítko **Clear Filter**.
- Viz [Filter syntax](#filter-syntax) tabulka pro podporované tokeny.

**16-bit IORQ port nezachycen filtrem `port:CE`:**

- 16-bit IORQ (= 0xRRCF group) má v history plnou 16-bit adresu (např.
  `0x06CF` pro BCOL). Filter `port:CE` matchuje **low byte 0xCE**,
  neshoduje se s 0x06CF (low byte = 0xCF).
- Pro 16-bit port použij `port16:` prefix s plnou 16-bit hodnotou,
  např. `port16:06CF` nebo `port16:CF00-CFFF` pro celou rodinu.

**8-bit IORQ port nezachycen filtrem `port16:00CE`:**

- 8-bit IORQ (`OUT (n),A` / `IN A,(n)`) dává na bus `(B << 8) | n`,
  kde B je high byte z A registru, resp. random. Filter `port16:00CE`
  matchuje jen události s `event.port == 0x00CE` přesně - tj. jen
  případy kdy A=0 nebo B=0 deterministicky.
- Pro low-byte-only match (= zachytit všechny 8-bit IORQ s daným n
  bez ohledu na random B) použij `port:CE` prefix.

## Související panely

- **Events** ([`event-viewer.md`](event-viewer.md)) - real-time pohled
  na **všechny** eventy emulátoru (= nejen IORQ + MMIO, ale i CPU_INT,
  GDG, banking, PSG, BP fire, HALT/RST, USER_MARK). Vlastní in-memory
  ring 50000 eventů (default), 24 B per event. Use case: pokud
  potřebuješ vidět IORQ v širším kontextu CPU/HW dění (= co se v okolí
  IN/OUT dělo na CTC, INT pinech, BP), použij Events okno. Pokud
  potřebuješ úzce port-focused historii s rychlým "Add IORQ R/W BP"
  na řádku, použij History tab v I/O Ports panelu. Oba panely mají
  oddělené ringy a oddělenou hot-path gate (= zapnutí jednoho nezapne
  druhý).

- **Trace Suite** ([`Trace_Suite.md`](Trace_Suite.md)) - post-mortem
  souborový log per-subsystem (iorqlog / intlog / hwlog / cputrack /
  marklog). Vhodný pro dlouhé runy a offline RE pipeline. IORQ data
  jsou v `iorqlog` chunks shodná s tím, co je v I/O Ports History tab,
  jen v binárním formátu pro externí parser.

- **Memory Map** ([`memory-map.md`](memory-map.md)) - aktuální stav
  mapování paměti per 4 kB stránka včetně MemExt expansion. Cílem
  cross-window navigace z banking portů 0xE0-0xE7.

- **Breakpoints** ([`breakpoints/README.md`](breakpoints/README.md)) -
  IORQ_R / IORQ_W / MEM_R / MEM_W breakpoint typy mají v I/O Ports
  panelu Overview + History rychlou akci "Add BP" s pre-fill port /
  address fieldy.
