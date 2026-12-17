# Memory Heatmap - uživatelská příručka

Memory Heatmap (interní jméno modulu: **CDL** = Code/Data Logger) je
nástroj debuggeru, který během emulace sbírá statistiku přístupů do každé
paměťové buňky (a každého I/O portu) a zobrazuje ji jako mřížku s barevnou
škálou. Slouží k pochopení, kde program čte data, zapisuje proměnné,
vykonává kód, případně k oddělení kódu od dat (klasické CDL pro práci
s disassemblerem).

Toto okno je samostatné, dokovatelné a může být otevřené souběžně
s běžícím emulátorem i s hlavním debuggerem.

> Architektury: MZ-800, MZ-1500 a MZ-700; každý stroj má vlastní seznam
> regionů (viz Seznam regionů níže).

## Otevření okna

- **Hlavní nabídka emulátoru** -> `Debugger` -> `Memory Heatmap`
- **Nabídka debug okna** -> `Debugger Settings` -> `CDL` -> `Show heatmap window`
- **Okno Disassembler** -> `View` -> `Heatmap...`

Všechny cesty otevírají totéž okno. Viditelnost platí jen pro dané sezení
(výchozí stav je zavřeno); pozici, velikost a stav ukotvení si ImGui
pamatuje automaticky přes `imgui.ini`. **Esc** okno zavře (ne při otevřené
nabídce, rozbalovacím seznamu nebo dialogu; tehdy Esc zavře jen ten).

## Tři režimy nahrávání (Off / With Window / Always)

Nahrávání CDL je drahé (inkrement čítače při každém přístupu) a nechat ho
zapnuté v hot path emulátoru by nedávalo smysl. Tři režimy:

- **Off** (výchozí) - vůbec se nenahrává, žádná režie. Hot path je
  bit-identický s vanilla emulátorem (výměna callbacků).
- **With Window** - nahrává se jen tehdy, když je otevřené hlavní debug
  okno (ne toto okno Memory Heatmap). Užitečné pro krátké analytické běhy.
- **Always** - nahrává se trvale bez ohledu na stav debug okna. Užitečné
  pro automatické testovací běhy s `--cdl-save-on-exit`.

Změna režimu vyvolá výměnu CPU callbacků. Režim se volí na liště;
kontrolka před ním svítí zeleně, dokud se čítače plní. Stavový řádek dole
říká totéž slovy: `Recording always`,
`Recording while the Debugger window is open`,
`Not recording: the Debugger window is closed` nebo `Not recording`.

## Čtyři typy přístupů (R / W / X / S)

Každá buňka drží čtyři 32bitové čítače:

| Symbol | Význam |
|--------|--------|
| **R** | data read - běžné instrukce LOAD mimo M1 fetch |
| **W** | write - libovolný zápis (LD, PUSH, OUT) mimo stack regiony |
| **X** | execute - bajt načtený jako součást instrukce (M1 nebo její operandy) |
| **S** | stack write - zápis do aktivního stack regionu (místo W; bez stack regionů zůstává 0) |

Klasické CDL příznaky ve stylu FCEUX se z toho dají odvodit:
flag = (counter > 0).

## Rozložení okna

```
+------------------------------------------------------------------------+
| File  View                                                             |
| (o) [Off|With Window|Always] [RGB][R][W][X][S] [Linear|Log]            |
|     Threshold [0 - +]                                      Zoom [2x v] |
+-------------+--------------------------------------+-------------------+
| REGION      |                                      | SELECTED CELL     |
| Bus    2140 |                                      | Address  0x1234   |
| RAM    1980 |         H E A T M A P   G R I D      | ...               |
| ROM lower 0 |                                      | REGION STATISTICS |
| ...         |                                      | SOURCE            |
|             |                                      | [Reset Region...] |
+-------------+--------------------------------------+-------------------+
| (o) Not recording                65536 cells   max R 0  W 0  X 0  S 0  |
+------------------------------------------------------------------------+
```

### Nabídka File

| Položka | Účinek |
|---------|--------|
| **Export...** | otevře souborový dialog; zapíše meta soubor a jeden soubor `.cdl` na každý region (viz Export) |
| **Import...** | otevře souborový dialog; načte export CDL k prohlížení (viz Import) |
| **Export on Exit** | zaškrtávací položka: export automaticky při zavření emulátoru |
| **Add Imported to Live** | přičte importované čítače k živým (každý čítač se nasytí na UINT32_MAX); jen s importovanými daty |
| **Subtract Imported from Live...** | odečte importované čítače od živých (každý čítač se zastaví na 0); nejdřív se zeptá; jen s importovanými daty |
| **Drop Imported Data...** | uvolní importovaná data a znovu ukáže živá data; nejdřív se zeptá; jen s importovanými daty |
| **Reset All Counters...** | vynuluje živé čítače všech regionů; nejdřív se zeptá |

### Nabídka View

| Položka | Účinek |
|---------|--------|
| **Side Panel** | zaškrtávací položka: ukáže nebo skryje boční panel vpravo |
| **Regions** | podnabídka: `Show All`, `Hide All`, `Groups` (Only Bus and RAM, Only ROM, Only VRAM (all), Only VRAM 320 modes, Only VRAM 640 modes, Only PCG (MZ-1500), Only I/O, Only Memext; skupina, kterou stroj nemá, je zakázaná) a zaškrtávací položka pro každý region; zaškrtnutí regionu nechá nabídku otevřenou |
| **Channel Colors** | podnabídka: barvy R, W, X a S v kanálu RGB (klik na barvu otevře výběr barvy) a `Reset to Defaults`; názvy položek (`R - data read`, `W - write`, `X - execute`, `S - stack write`) jsou zároveň legendou barev |
| **Show S** | zaškrtávací položka: S se počítá v kanálu RGB a v testu prahu a kanál S lze zvolit; vypnutí při zvoleném kanálu S vrátí RGB |

### Lišta

| Prvek | Účinek |
|-------|--------|
| kontrolka | zelená = čítače se právě plní, nevyplněná = nenahrává se |
| **Off / With Window / Always** | režim nahrávání (viz výše) |
| **RGB / R / W / X / S** | barevný kanál (zapnutý je právě jeden; S je zakázaný, dokud je View > Show S vypnuté) |
| **Linear / Log** | škála jasu buňky |
| **Threshold** | buňky, jejichž největší čítač je pod hodnotou, zůstanou černé; `-` a `+` krokují po 1, s Ctrl po 10 |
| **Zoom** | velikost buňky v pixelech (1x až 32x) |

### Seznam regionů

Seznam vlevo ukazuje regiony zvolené ve View > Regions, s čitelným jménem
a vpravo s počtem buněk, které mají alespoň jeden přístup. Technické jméno
regionu (jméno použité v souborech exportu) je v bublině řádku. Klik na
řádek zobrazí daný region. Počet u zobrazeného regionu je aktuální
v každém snímku, počty ostatních regionů se obnovují čtyřikrát za sekundu.

Když jsou skryté všechny regiony, okno napíše `All regions are hidden`
a nabídne tlačítko `Show All Regions`.

#### MZ-800 (23 regionů)

| Jméno v seznamu | Technické jméno | Obsah |
|-----------------|-----------------|-------|
| Bus | `bus` | logická CPU adresa 0000-FFFF (64 KB) |
| RAM | `ram` | hlavní DRAM 64 KB |
| ROM lower | `rom-lower` | monitor ROM 0000-0FFF (4 KB) |
| CG-ROM | `rom-cg` | CG-ROM 1000-1FFF (4 KB) |
| ROM upper | `rom-upper` | monitor ROM E000-FFFF (8 KB) |
| VRAM | `vram` | fyzická VRAM 32 KB (4 banky x 8 KB) |
| MZ-700 CG-RAM | `vram700-cg` | CG-RAM v režimu MZ-700 C000-CFFF (4 KB) |
| MZ-700 VRAM | `vram700` | text+atributy v režimu MZ-700 D000-DFFF (4 KB) |
| 320x200x16 plane I až IV | `vram800-320x200_16-{I,II,III,IV}` | 320x200x16 hicolor, 4 roviny (každá 8 KB) |
| 320x200x4 A plane I, II, 320x200x4 B plane I, II | `vram800-320x200_4{A,B}-{I,II}` | 320x200x4, banka A/B, 2 roviny (každá 8 KB) |
| 640x200x4 plane I, II | `vram800-640x200_4-{I,II}` | 640x200x4, 2 roviny (každá 16 KB) |
| 640x200x2 A, B | `vram800-640x200_2{A,B}` | 640x200x2, banka A/B (každá 16 KB) |
| I/O ports | `iorq-8bit` | 8bitové I/O porty 00-FF (256 buněk) |
| GDG I/O | `iorq-gdg` | 16bitové subfunkce GDG (256 buněk, zástupný region) |
| Memext | `memext` | Memext RAM 512 KB |

VRAM má dva pohledy: **fyzický** (`VRAM`) odráží stav 4 hardwarových bank
podle bitové masky WE během zápisu; **logický podle režimu**
(`320x200x16 plane I` atd.) sleduje, do které logické roviny v aktivním
grafickém režimu se zapsalo (řízeno registry WF/RF GDG). Stejný zápis tedy
obvykle inkrementuje buňku v obou pohledech.

#### MZ-1500 (10 regionů)

Bus, RAM, ROM (16 KB), CG-ROM, VRAM (4 KB), PCG bank 1, PCG bank 2,
PCG bank 3, I/O ports, Memext (technická jména `bus`, `ram`, `rom`,
`cgrom`, `vram`, `pcg-1`, `pcg-2`, `pcg-3`, `iorq-8bit`, `memext`).

#### MZ-700 (7 regionů)

Bus, RAM, ROM, CG-ROM, VRAM, I/O ports, Memext (technická jména `bus`,
`ram`, `rom`, `cgrom`, `vram`, `iorq-8bit`, `memext`).

### Mřížka heatmapy

Mřížka se velikostí přizpůsobí regionu:

| Velikost regionu | Rozložení |
|------------------|-----------|
| 512 KB (Memext) | 512 x 1024 |
| 64 KB (Bus, RAM) | 256 x 256 |
| 32 KB (VRAM MZ-800) | 256 x 128 |
| 16 KB (rovina 640x200, ROM MZ-1500) | 256 x 64 |
| 8 KB (rovina 320x200, PCG bank, ROM upper) | 128 x 64 |
| 4 KB (MZ-700 VRAM, CG-ROM, ROM lower, VRAM MZ-1500) | 64 x 64 |
| 256 buněk (I/O) | 16 x 16 |

Velikost jedné buňky na obrazovce řídí Zoom (1x = 1 px na buňku,
8x = 8 px). U velkých regionů se mřížka posouvá vodorovně i svisle.
**Ctrl + kolečko myši** nad mřížkou mění zoom (mřížka se pak neposouvá).

Region bez jediného přístupu ukáže místo černé mřížky větu:
`Recording is off` (s radou zvolit With Window nebo Always),
`Not recording` (With Window při zavřeném okně Debugger),
`No accesses recorded yet` (nahrávání běží, region zatím nebyl použit)
nebo `No accesses in the imported data`.

#### Barevný kanál (RGB / R / W / X / S)

- **RGB** (výchozí) - všechny čítače smíchané aditivně ve svých barvách:
  R modrá, W červená, X zelená, S azurová (mění je View > Channel Colors).
  Smíšené barvy ukazují kombinaci typů přístupu (např. žlutá = W + X
  při výchozích barvách).
- **R / W / X / S** - jediný čítač ve stupních šedi (čím vyšší čítač, tím
  světlejší šedá).

Každý čítač se normalizuje proti svému vlastnímu maximu v regionu
(nezávisle), takže slabý čítač W může být vidět stejně jako silný čítač R.

#### Škála

- **Linear** - `intensity = count / max_in_region`
- **Log** - `intensity = log(count+1) / log(max+1)` (výchozí).
  Logaritmická škála pomáhá vidět detail v oblastech s velkým rozptylem
  (zřídka používané buňky vedle často používaných).

#### Threshold

Buňky, kde `max(R, W, X, S) < threshold`, se nezobrazí (zůstanou černé);
S se počítá jen se zapnutým View > Show S. Užitečné pro odfiltrování šumu
(např. threshold = 5 skryje buňky s méně než 5 přístupy každého druhu za
celý běh).

#### Najetí myší a klik

- **Najetí myší nad buňku** - bublina ukáže region, offset (hex + dec)
  a R, W, X, S
- **Levý klik** - vybere buňku (bílý a jantarový rámeček); detail se
  objeví v bočním panelu

### Boční panel (pravá strana)

Šířku panelu lze změnit tažením jeho levého okraje; šířka se pamatuje.

#### Selected cell

Detail vybrané buňky:
- **Address** - CPU adresa (jen u regionu Bus; ostatní regiony ukazují
  `-`, jejich offset je místo v jejich vlastní paměti)
- **Region**, **Offset** (hex + dec)
- **R / W / X / S** - hodnoty čítačů + procento z maxima regionu

#### Region statistics

- **Active cells** - kolik buněk má alespoň jeden přístup, z celkového
  počtu
- **R / W / X / S** - součet čítače přes celý region a jeho největší
  hodnota v jedné buňce

#### Source: Live / Imported

- **Live** (výchozí) - zobrazuje aktuální data z běžícího nahrávání
- **Imported** (zakázané, dokud neproběhl import) - zobrazuje data
  načtená z disku; popis importu (počet regionů, stroj, datum) je pod
  přepínačem

Přepínač nemění nahrávání - jen přepíná, co se vykresluje.

#### Reset Region...

Vynuluje živé čítače jen zobrazeného regionu (nejdřív se zeptá). Zakázané,
dokud jsou zobrazená importovaná data (importovaná data jsou snapshot,
nemění se).

### Stavový řádek

Vlevo stav nahrávání (se stejnou kontrolkou jako na liště); několik sekund
po exportu nebo importu místo něj jeho výsledek. Vpravo počet buněk
regionu a největší čítače R, W, X a S (před nimi `Imported data`, dokud
jsou zobrazená importovaná data).

## Export

File > `Export...` otevře souborový dialog se jménem meta souboru (výchozí
`cdl-export.json` ve složce `cdl-export`). Zvolené jméno bez `.json` se
stane prefixem souborů regionů:

```
<dir>/
    cdl-export.json                 # format_version, mzarch, region list
    cdl-export_bus.cdl              # raw 16-byte cells (R, W, X, S uint32 LE)
    cdl-export_ram.cdl
    cdl-export_rom-lower.cdl
    ...
    cdl-export_iorq-8bit.cdl
    cdl-export_iorq-gdg.cdl
    cdl-export_memext.cdl
```

Každý soubor regionu je surová binárka: `size_cells * 16 bytes`, kde
16 bajtů na buňku = `r:uint32 LE, w:uint32 LE, x:uint32 LE, s:uint32 LE`.

Existující soubory se přepíší (před přepsáním meta souboru se dialog
zeptá). Když složka neexistuje, vytvoří se. Úspěšný export ohlásí stavový
řádek (`Exported to ...`), chybu dialog `Export Failed`.

Meta soubor vypadá takto:

```json
{
  "format_version": 2,
  "format": "memory-heatmap",
  "mzarch": 800,
  "file_prefix": "cdl-export",
  "cell_size_bytes": 16,
  "cell_layout": "r:uint32_le, w:uint32_le, x:uint32_le, s:uint32_le",
  "regions": [
    { "name": "bus", "file": "cdl-export_bus.cdl", "size_cells": 65536, "size_bytes": 1048576 },
    ...
  ]
}
```

Složku a jméno zvolené naposledy použije další export i Export on Exit.
Podrobnosti: [cdl_format.md](formats/cdl_format.md).

### Export on Exit

Je-li položka zaškrtnutá, při ukončení emulátoru (řádném, přes zavření
okna) se automaticky spustí export se složkou a jménem zvolenými naposledy
(výchozí: složka `cdl-export`, jméno `cdl-export`).

## Import

File > `Import...` otevře souborový dialog. Vyberte meta soubor (`.json`)
dříve exportovaného CDL výpisu; soubory regionů se hledají ve stejné
složce.

Načítání:
1. Ověří meta soubor - musí obsahovat `"format_version": 2`,
   `"mzarch": <current machine>` a `"cell_size_bytes": 16`
2. Pro každý region uvedený v meta souboru, který aktuální stroj má,
   načte soubor regionu do paměti
3. Chybějící soubory regionů se tolerují (zůstanou vynulované); výsledek
   pak řekne, kolik souborů chybí (jantarově ve stavovém řádku)
4. Po úspěchu se přepínač Source v bočním panelu přepne na **Imported**

Import, který nenačte nic, skončí dialogem `Import Failed` s důvodem.

Import alokuje paralelní buffer (~13,5 MB pro MZ-800, ~11 MB pro MZ-1500
a MZ-700). Buffer žije do File > `Drop Imported Data...` nebo do ukončení
emulátoru.

Import nemění živé nahrávání, které běží dál. Pro porovnání živých
a importovaných dat přepínejte přepínač Source; File >
`Add Imported to Live` a `Subtract Imported from Live...` je kombinují.

## Volby příkazové řádky

CDL lze ovládat z příkazové řádky pro automatizované běhy:

```
mz800emu --cdl-mode <off|window|always>     # start with the given mode
         --cdl-dir <dirpath>                # target export directory
         --cdl-name <basename>              # export basename (without .json)
         --cdl-save-on-exit <on|off>        # export on shutdown
```

Příklad: spustit program MZF a po dokončení (zavření okna) zapsat CDL:

```
mz800emu --run-mzf game.mzf \
         --cdl-mode always \
         --cdl-dir ./game-cdl/ \
         --cdl-save-on-exit on
```

Export při ukončení se zapíše, jen když je v čítačích aspoň jeden přístup.
Běh, ve kterém se nic nenahrálo, tak nepřepíše nulami export z dřívějšího
běhu a na výstup napíše, že export vynechal. Ruční `Export...` zapíše
čítače vždy.

Volby z příkazové řádky mají přednost před hodnotami v `mz800emu.ini`
(uplatní se po `cfgmodule_propagate`).

## Persistence (mz800emu.ini)

Sekce `[DEBUGGER]` v `mz800emu.ini`:

| Klíč | Typ | Výchozí | Popis |
|------|-----|---------|-------|
| `cdl_mode` | KEYWORD | `OFF` | OFF / WITH_WINDOW / ALWAYS |
| `cdl_export_on_exit` | BOOL | 1 | Automatický export při ukončení (jen když je co) |
| `cdl_export_dir` | TEXT | `cdl-export` | Cílový adresář exportu |
| `cdl_export_name` | TEXT | `cdl-export` | Základní jméno exportu |
| `mhwindow_color_mode` | KEYWORD | `RGB` | RGB / R / W / X / S |
| `mhwindow_log_scale` | BOOL | 1 | Logaritmická normalizace |
| `mhwindow_threshold` | UNSIGNED | 0 | Skrýt buňky pod prahem |
| `mhwindow_zoom` | UNSIGNED | 2 | 1, 2, 4, 8, 16, 32 |
| `mhwindow_side_panel_visible` | BOOL | 1 | Boční panel zobrazen |
| `mhwindow_selected_region_idx` | UNSIGNED | 0 | Zobrazený region (index) |
| `mhwindow_region_visibility_mask` | UNSIGNED | všechny | Regiony v seznamu (bit na region) |
| `mhwindow_color_r_rgba` ... `mhwindow_color_s_rgba` | UNSIGNED | modrá, červená, zelená, azurová | Barvy kanálů |
| `mhwindow_show_s_category` | BOOL | 1 | View > Show S |

Viditelnost samotného okna se **nepersistuje** - po startu je vždy
zavřené a uživatel ho otevře z nabídky. Pozici / velikost / stav ukotvení
a šířku bočního panelu spravuje ImGui automaticky přes `imgui.ini`
(vlastní soubor).

## Tipy a typické postupy

### Disassembly: oddělit kód od dat

1. Režim `Always`, kanál `RGB`, škála `Log`
2. Spusťte program, hrajte ho dost dlouho, navštivte všechny obrazovky /
   nabídky
3. File > `Export...` -> adresář CDL
4. Externí disassembler vykreslí instrukce jen tam, kde X > 0; zbylé
   bajty jsou data

### Najít často čtená data (= konstanty, tabulky)

1. Kanál `R`, škála `Log`, Threshold `100`
2. Filtr skryje buňky s méně než 100 R; zbylé jsou hot data

### Najít samomodifikující kód

1. Kanál `RGB` s výchozími barvami
2. Hledejte buňky, které jsou zároveň červené (W > 0) **a** zelené
   (X > 0): žluté buňky = bajt, který byl zapsán a později vykonán =
   self-mod

### Sledovat vzor zápisů do VRAM

1. Vyberte region `VRAM` (fyzická 32 KB)
2. Kanál `W`
3. Vidíte, kam program zapisuje pixely. Pro detail podle režimu přepněte
   na `320x200x16 plane I` atd.

## Výkon

Mřížka kreslí jen buňky ve viditelné části okna, takže velký region
(Memext, 524 288 buněk) stojí zhruba tolik jako jeho viditelná část.
Statistika zobrazeného regionu (maximum, součty, aktivní buňky) ale dál
v každém snímku prochází všechny jeho buňky. Pokud UI působí trhaně:

- Snižte zoom (1x ukáže nejvíc buněk najednou)
- Použijte práh (skryté buňky = žádná volání vykreslování)
- Zavřete okno, když ho nepoužíváte (při Mode = With Window to nahrávání
  nezastaví; rozhoduje okno Debugger)

## Související dokumenty

- [cdl_format.md](formats/cdl_format.md) - podrobný popis formátu CDL
- [stack-window.md](stack-window.md) - stack regiony a čítač S
