# Memory Browser

Memory Browser je hex viewer + editor + search engine paměti pro Sharp
MZ-800 / MZ-700 / MZ-1500 emulátor. Zobrazuje **plnou paletu paměťových
regionů** (Logical Z80, RAM, ROM, CG-ROM, VRAM plane, MZ-700 char/attr,
CG-RAM, PCG, Memext, Ramdisk, rozšiřující zařízení), umí editovat HEX
i ASCII, sledovat CDL / heatmapu / anotace, vyhledávat bajtové i textové
vzory, vyplňovat, zmrazovat bajty, porovnávat snapshoty, skočit na znak
PCG do okna PCG Editor a vkládat speciální znaky přes paletu (Char
Inserter).

5 nezávislých instancí (Memory Browser main + #2..#5) - každá s vlastním
stavem (region, encoding, kurzor, vrstvy, ...) přetrvávajícím přes restart.
Všech pět oken vypadá a chová se stejně.

## Otevření

- **Alt+E** - globální zkratka pro main okno (toggle).
- **Menu Debugger -> Memory Browser** - main okno.
- **Menu Debugger -> Other memory browsers -> Memory Browser #N** -
  sekundární instance.
- **Přepínač s mřížkou ve stavovém řádku** hlavního okna debuggeru (vpravo; když je okno otevřené, má podklad a modrou linku).

Výchozí velikost okna je 640 x 620 (logické pixely, řídí se měřítkem UI).
Nejmenší šířka je ta, při které se ještě vejde celý řádek hex výpisu
(16 bajtů, sloupec ASCII a posuvník), toolbar a lišta menu - při měřítku
UI 100 % anglicky 625 px; nejmenší výška je 360. Otevření panelu Regions
nebo Layers nebo panelu hledání okno, které je pro ně úzké, rozšíří, aby
řádek hex výpisu ani tlačítka hledání nebyly oříznuté. Okno roste doleva:
pravý okraj zůstane na místě, takže přepínače Regions a Layers zůstanou
pod myší; okno u levého okraje monitoru se posune jen tolik, aby celé
zůstalo na monitoru. Zavření panelu nebo hledání vrátí okno na šířku před
růstem, pokud ji uživatel mezitím ručně nezměnil. Nově otevřené okno, jehož kurzor je daleko od
začátku regionu, se hned posune na kurzor.

## Rozložení

```
+-- Memory Browser ----------------------------------------------------+
| File  Edit  View            [^][v] Page N of M  [R Regions][L Layers] | <- lišta menu
| [Region v] Go to [0x____][_____][->] [tužka] [lupa]                  | <- toolbar
| (panel hledání, když je otevřený: 2 řádky + tabulka výsledků)         |
+-----------+------------------------------------------+---------------+
| REGIONS   | C000: C3 11 00 C9 ...   ...              | LAYERS        |
| Logical   | C010: 21 50 12 11 ...   !P...            | o Recording   |
| User RAM  | ...                                      | [ ] Code (X)  |
| Monitor   |                                          | [ ] Data read |
| ...       |                                          | SNAPSHOT      |
|           |                                          | FROZEN BYTES  |
+-----------+------------------------------------------+---------------+
| 65536 B  R/W  mapped  Z80 base 0x0000  Cursor 0xC000 = 0xC3 'C'  [VBANK] MZ-800 DMD 0x02 |
| (druhý řádek jen v případě potřeby: zpráva, anotace, varování KOI8-CS) |
+----------------------------------------------------------------------+
```

- **Lišta menu** - **File**, **Edit** a **View** (viz níže); na jejím
  pravém konci stránkování a přepínače panelů **Regions** a **Layers**
  (viz [hex-view](hex-view.md)).
- **Toolbar** - jeden řádek: výběr regionu, adresa **Go to** a přepínače
  **Edit** a **Search** (viz [hex-view](hex-view.md)).
- **Panel hledání** - pod toolbarem, když je otevřený (viz
  [search](search.md)).
- **Tělo okna** - vlevo **panel Regions**, uprostřed **hex view** (vždy),
  vpravo **panel Layers**. Boční panely jde skrýt; jejich šířka se mění
  tažením úchytu mezi panely. Šířky se ukládají v logických jednotkách,
  takže po změně měřítka UI zůstanou správné.
- **Stavový řádek** - dole v okně (viz [hex-view](hex-view.md)).

## Lišta menu

Všechny položky menu **Edit** pracují s bajtem pod kurzorem.

| Menu | Položka | Poznámka |
|------|---------|----------|
| **File** | **Load BIN...** | V regionu jen pro čtení zakázaná (bublina `Region is read-only`) |
| | **Save BIN...** | |
| **Edit** | **Edit Mode** (F2) | Zaškrtávací položka; v regionu jen pro čtení zakázaná |
| | **Clear Edited Marks** | Smaže jantarové podtržení nedávno editovaných bajtů; zakázaná, když žádné nejsou |
| | **Fill at Cursor...** | Jen se zapnutým Edit Mode |
| | **Undo (N levels)** Ctrl+Z | Jen se zapnutým Edit Mode |
| | **Redo (N levels)** Ctrl+Y | Jen se zapnutým Edit Mode |
| | **Freeze Byte (= 0xNN)** / **Unfreeze Byte** | |
| | **Add Annotation...** / **Edit Annotation...** | |
| | **Delete Annotation** | Jen když bajt anotaci má |
| | **Insert Character...** | Otevře Char Inserter pro toto okno; jen se zapnutým Edit Mode |
| **View** | **Encoding** > | 10 kódování ASCII sloupce |
| | **Bytes per Row** > 8 / 16 / 32 | |
| | **ASCII Column** | |
| | **PC Row**, **SP Row**, **Origin Labels** | Jen v regionu Logical Z80, jinde zakázané |
| | **Regions Panel**, **Layers Panel** | Zobrazí / skryje boční panely |
| | **Search** (Ctrl+F) | Otevře panel hledání |

Položky, které potřebují Edit Mode, ukazují při vypnutém Edit Mode
bublinu `Turn on Edit Mode (F2) to write into the region.`

## Funkce

| Funkce | Detail | Sub-stránka |
|--------|--------|-------------|
| Hex view core | 8/16/32 B/row, 10 encodingů, edit HEX+ASCII, Go to, řádek PC/SP | [hex-view](hex-view.md) |
| Region paleta | Druhy regionů podle architektury, banking-aware | [layers-regions](layers-regions.md) |
| Layers panel | CDL X/R/W, Heatmap, Snapshot changes, Symbols, zmrazené bajty | [layers-regions](layers-regions.md) |
| Bookmarks | Značka v hex view, sdílené úložiště záložek | [layers-regions](layers-regions.md) |
| Freeze bytes | "Lock byte" | [edit-tools](edit-tools.md) |
| Regions panel | Hierarchický strom podle architektury + cross-window "Show in Memory Map" | [layers-regions](layers-regions.md) |
| Multi-instance | 5 oken (main + #2..#5) s per-instance persist | [layers-regions](layers-regions.md) |
| Search engine | 8 typů: bytes/ASCII/word LE/BE/masked/regex/expression | [search](search.md) |
| Pattern Builder | Typ Bytes s propojeným HEX a textovým polem + Char Inserter | [search](search.md) |
| Encoding-aware fold | KOI8-CS/SharpMZ hledání bez ohledu na velikost písmen včetně češtiny | [search](search.md) |
| Memory Diff | Samostatné okno side-by-side hex porovnání | [diff-pcg](diff-pcg.md) |
| Pattern fill | 6 módů + undo/redo stack 10 úrovní | [edit-tools](edit-tools.md) |
| Annotations | Text + color tag, hover tooltip, persist | [edit-tools](edit-tools.md) |
| Show in PCG Editor | Skok ze znaku v PCG bance MZ-1500 do okna PCG Editor (editace znaků) | [diff-pcg](diff-pcg.md) |
| ASCII edit | Raw 7-bit + Char Inserter pro speciální znaky | [hex-view](hex-view.md) |
| Char Inserter | 3-tab paleta (SharpMZ EU/JP, KOI8-CS), mřížka 16x16 | [search](search.md) |
| Load / Save BIN | Dialogy rozsahu, výsledek ve stavovém řádku | [edit-tools](edit-tools.md) |

## Klávesy

| Klávesa | Akce |
|---------|------|
| **Alt+E** | Toggle main Memory Browser okno |
| **F2** | Přepnutí Edit Mode (per instance) |
| **Tab** | HEX <-> ASCII edit mode (uvnitř Edit) |
| **Esc** | Jeden krok na stisk: zruší běžící hledání, jinak zavře panel hledání, jinak vypne Edit, jinak zavře okno |
| **Ctrl+F** | Otevře panel hledání (fokus v poli vzoru) |
| **F3** / **Shift+F3** | Find Next / Previous |
| **Enter** (v poli Go to) | Posune kurzor na zadanou adresu |
| **Ctrl+Z** / **Ctrl+Y** | Undo / Redo (per region) |
| **Šipky** | Posun kurzoru po bajtech / řádku |
| **PgUp** / **PgDn** | Posun o 16 řádků (jedna stránka) |
| **Home** / **End** | Start / konec regionu |
| **Ctrl+Home** / **Ctrl+End** | Stejně jako Home/End |

Esc, který zavře nabídku, rozbalovací seznam nebo dialog, nic dalšího
neudělá.

## Sub-stránky

Detailní popis funkčností v dedikovaných sub-stránkách:

- **[hex-view.md](hex-view.md)** - lišta menu a toolbar, core hex viewer,
  encoding, editace HEX i ASCII, navigace, Go to, stavový řádek
- **[layers-regions.md](layers-regions.md)** - panel Layers
  (CDL/Heatmap/Snapshot/Symbols/zmrazené bajty), panel Regions podle
  architektury, banking status, Bookmarks, Multi-instance
- **[search.md](search.md)** - panel hledání s 8 typy,
  Pattern Builder (Bytes HEX + text), encoding-aware case fold, tabulka
  výsledků, paleta Char Inserter
- **[edit-tools.md](edit-tools.md)** - Edit tools: undo/redo
  stack, Pattern fill (6 módů), Annotations s color tag + hover tooltip,
  Freeze bytes, Load / Save BIN
- **[diff-pcg.md](diff-pcg.md)** - Memory Diff window
  (side-by-side snapshot porovnání), znaky PCG (MZ-1500) v okně PCG Editor

## Persistence

Stav se ukládá v cfgmain sekcích per instance:
- `[MEMBROWSER_WINDOW_MAIN]` - main okno (instance 0)
- `[MEMBROWSER_WINDOW_2]` až `[MEMBROWSER_WINDOW_5]` - sekundární okna

Klíče per instance:
- `encoding` - aktivní encoding (default Sharp MZ ASCII EU)
- `region_kind` + `region_sub_id` - poslední vybraný region (stable
  key, ne raw region_id)
- `cursor_addr` - poslední pozice kurzoru
- `bytes_per_row` - 8 / 16 / 32 (default 16)
- `ascii_column_visible`, `show_pc_marker`, `show_sp_marker` - bool flagy
- `layer_*` - 6 přepínačů vrstev
- `regions_panel_open`, `regions_panel_width` - stav bočního panelu
  (šířka v logických jednotkách)
- `layers_panel_open`, `layers_panel_width`
- `search_type`, `search_pattern`, `search_scope`, `search_case_sensitive`
- `search_history` (8 posledních vzorů)
- `show_origin_labels` - per-row physical origin v Logical view

Annotations + Freeze bytes mají vlastní persist souborové:
- `membrowser_annotations.txt` v pracovním adresáři
- Freeze bytes v cfgmain `[MB_FREEZE]`

## CLI flag

- `--memory-browser` - vynucené otevření main okna při startu
  (= bypass persisted show flag z imgui.ini)

## Související panely

- [Memory Map](../memory-map.md) - banking + memext per 4 KB stránku
- [Memory Heatmap](../memory-heatmap.md) - heatmap přístupů (= obecnější
  než MB Layers heatmap)
- [Watch](../watch.md) - user-defined paměťové hlídky
- [Bookmarks](../bookmarks.md) - bookmark editor (= shared store)
- [Symbols](../symbols.md) - symbol browser (= shared sym_db)
- [RAM Write Log](../ram-write-log.md) - kdo zapsal bajt (i "Who wrote this byte?" v kontextovém menu)
- [Memory Search](../memory-search.md) - hledání proměnné (životy, skóre, časovač) zužováním kandidátů
