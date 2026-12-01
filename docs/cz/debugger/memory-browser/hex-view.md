# Memory Browser - Hex view

Core hex viewer + editor s 10 encodings, navigací, edit modes a per-byte
metadaty (recently edited badge, řádek PC/SP, symbol overlay, annotation
indikátor, bookmark marker).

## Lišta menu

Okno má menu **File** (Load BIN..., Save BIN...), **Edit** (Edit Mode,
Clear Edited Marks, Fill at Cursor..., Undo, Redo, Freeze Byte, anotace,
Insert Character...) a **View** (Encoding, Bytes per Row, ASCII Column,
PC Row, SP Row, Origin Labels, Regions Panel, Layers Panel, Search).
Úplný seznam je v [přehledu](README.md#lišta-menu).

Na pravém konci lišty menu jsou plochá tlačítka:

```
File  Edit  View                 [^][v] Page N of M  [R Regions][L Layers]
```

- **předchozí / další stránka** (šipky nahoru / dolů; stránka je 16
  řádků, stejně jako PgUp / PgDn) a text **Page N of M**
- přepínače panelů **Regions** a **Layers** - zapnutý přepínač má
  podbarvení a modrou linku u spodního okraje

V úzkém okně se nejdřív schová text **Page N of M** (je pak druhým
řádkem bubliny šipek stránek), potom popisky **Regions** a **Layers**
(zůstanou ikony a jméno je prvním řádkem jejich bubliny).

Volby zobrazení:

- **View > Encoding >** - 10 encodings pro ASCII sloupec (viz níže)
- **View > Bytes per Row >** - 8 / 16 / 32 (default 16)
- **View > ASCII Column** - zapne / vypne ASCII sloupec vpravo od hex
- **View > PC Row** / **SP Row** - zvýrazní řádky obsahující Z80 PC / SP
- **View > Origin Labels** - zapne / vypne per-row physical origin label
  (viz [layers-regions](layers-regions.md))

PC Row, SP Row a Origin Labels mají smysl jen v regionu Logical Z80;
v ostatních regionech jsou položky zakázané.

## Toolbar

Jeden řádek pod lištou menu:

```
[Region v] Go to [0x____][_____][->] [tužka] [lupa]
```

- **Výběr regionu** - regiony ve skupinách se jmény (např. `Logical Z80`,
  `User RAM`, `Prohibited shadow`, `Ramdisk PEZIK 0x68`). Vedle něj podle
  regionu: u Memext rozbalovací seznam **RAM / FLASH** a seznam **Bank**,
  u Ramdisk STD a PEZIK seznam **Bank**, u rozšiřujícího zařízení seznam
  regionů zařízení. Detail viz [layers-regions](layers-regions.md).
- **Go to** - dvě propojená pole pro jednu adresu: vlevo hex (předpona
  `0x` je uvnitř pole), vpravo desítkově. Psaní kurzor neposouvá;
  **Enter** v kterémkoli poli nebo tlačítko **Go** (ikona šipky) posune
  kurzor na adresu. Hodnota zůstává vždy uvnitř regionu - adresu za jeho
  koncem nejde zadat.
- Přepínač **Edit** (ikona tužky) - zapnutý je zvýrazněný s čarou u
  spodního okraje. V regionu jen pro čtení je zakázaný. F2 dělá totéž.
- Přepínač **Search** (ikona lupy) - otevře panel hledání a dá fokus
  klávesnice do pole vzoru (viz [search](search.md)). Ctrl+F dělá totéž.
  Je to poslední prvek toolbaru; stránkování a přepínače panelů jsou
  v liště menu (viz výše).

Adresa kurzoru je ve stavovém řádku.

## Hex tabulka

Layout per řádek (default 16 B/row):

```
| AAAA: | XX XX XX XX | XX XX XX XX | XX XX XX XX | XX XX XX XX  | ASCII... |
```

- **Address column** - adaptivní hex width (4 digity pro < 64 KB, 6
  pro < 16 MB, 8 pro větší). Adresa = offset v rámci regionu.
- **Mark column** (1 char) - znak indikátor: '\*' = bookmark, 'P' =
  Z80 PC, 'S' = Z80 SP, '!' = freeze (= viz Layers panel pro detail)
- **HEX column** - byty rozdělené po 4 přes `|` separátor pro čitelnost.
  Per-byte custom BG color z Layers panelu (CDL X/R/W, Heatmap, atd.).
- **ASCII column** - per byte UTF-8 glyph dle aktivního encoding.
  Netisknutelné = `.`.

Barvy: adresa a kurzor jsou jantarové, kurzor při editaci červený, ASCII
sloupec šedý, řádek PC má modrý nádech, řádek SP zelený, nedávno
editované bajty jantarové podtržení a štítky symbolů jsou jantarové.

Render: virtualizace - i pro 16 MB Ramdisk plynulý scroll.

## Encodings (10)

| ID | Encoding | Popis |
|----|----------|-------|
| 0 | **Raw** | Printable ASCII 0x20-0x7E, jinak `.` |
| 1 | Sharp MZ ASCII (EU) | Sharp MZ EU charset → ASCII (1B per glyph) |
| 2 | Sharp MZ ASCII (JP) | Sharp MZ JP charset → ASCII |
| 3 | Sharp MZ UTF-8 (EU) | Sharp MZ EU → UTF-8 (vícebajtové glyphs s diakritikou) |
| 4 | Sharp MZ UTF-8 (JP) | Sharp MZ JP → UTF-8 (vč. katakana) |
| 5 | Sharp MZ EU CG1 | MZ ASCII → video kód → mzglyphs EU bank 1 (= live emu display look) |
| 6 | Sharp MZ EU CG2 | MZ ASCII → video kód → mzglyphs EU bank 2 (= graphics chars) |
| 7 | Sharp MZ JP CG1 | dtto JP bank 1 |
| 8 | Sharp MZ JP CG2 | dtto JP bank 2 (= katakana / hiragana glyphs) |
| 9 | **KOI8-CS (Czech/Slovak)** | 8-bit kódování v Sharp MZ CP/M ekosystému, plné Czech diakritika |

Encoding se volí v **View > Encoding >**.

CG variants (5-8) renderují **skutečné MZ CG-ROM bitmapy** přes
`mzglyphs.ttf` font v PUA range U+E100-E4FF - tj. vidíš co by se
zobrazilo na MZ obrazovce v textovém režimu.

KOI8-CS (9) - používá plnou Cousine font (= obsahuje Latin Extended-A
pro č, ď, ě, ž, š, ř, ů, ň, ...). SAPO-P scroll text je v KOI8-CS.

Změna encodingu **nepřepočítává input mezi encodings** (= silent abort
aktivní edit).

## Editace HEX

V Edit mode + HEX sub-mode (default po F2):

- Cursor pozice v hex sloupci, půl-byte nibble pozice
- Klávesy **0-9** / **A-F** zapíší nibble (high → low → další byte)
- Klávesy keypad **0-9** taky
- Jantarové podtržení (= "recently edited" badge) se objeví per editovaný byte
- Žádné modifikátory (Ctrl/Alt/Super = skip, kolize s shortcuts)

Zápis jde rovnou do paměti - pro VRAM regiony se okamžitě projeví ve
video output. Per-byte undo push (max 10 levels per region).

## Editace ASCII

Tab přepne na ASCII sub-mode (= label "Mode: ASCII (Tab to switch)" ve
stavovém řádku, červený caret pod glyfem).

- Akceptuje **raw printable 7-bit ASCII 0x20..0x7E** přímo z klávesnice
  (= písmena, číslice, interpunkce, mezera)
- Non-ASCII chars (Czech diakritika, Kanji, MZ CG glyfy) **silent skip**
- Pro speciální znaky použij okno **Char Inserter** (**Edit > Insert
  Character...**, viz [search](search.md))

## Klik v hex / ASCII column

- **LMB v HEX column** → cursor jump na kliknutý byte + edit_mode = HEX
- **LMB v ASCII column** → cursor jump + edit_mode = ASCII
- **RMB v obou** → kontextové menu bajtu:

| Položka | Poznámka |
|---------|----------|
| **Add Bookmark** | Jen v regionu Logical Z80, viz [layers-regions](layers-regions.md) |
| **Show in Memory Map** | Jen v regionu Logical Z80, viz [layers-regions](layers-regions.md) |
| **Freeze Byte (= 0xNN)** / **Unfreeze Byte** | Viz [edit-tools](edit-tools.md) |
| **Insert Character...** | Zobrazí se jen se zapnutým Edit |
| **Show in PCG Editor** | Jen v regionu PCG na MZ-1500: otevře okno PCG Editor na znaku pod kurzorem, viz [PCG Editor](../pcg-editor.md) |
| **Edit glyph (single plane)...** | Jen v regionu PCG na MZ-1500, viz [diff-pcg](diff-pcg.md) |
| **Who wrote this byte?** | Jen v regionech, které RAM Write Log sleduje, viz [RAM Write Log](../ram-write-log.md) |
| **Find Last Write in History** | Jen v regionu Logical, v pauze s historií kroku zpět: oznámí, která instrukce na adresu naposledy zapsala a co (stav stroje se nemění), viz [replay](../../replay.md) |
| **Go to Last Write** | Totéž a stroj se vrátí před zapisující instrukci (krok vpřed zápis provede) |
| **Add Annotation...** / **Edit Annotation...** | Viz [edit-tools](edit-tools.md) |
| **Delete Annotation** | Jen když bajt anotaci má |
| **Fill at Cursor...** | Zakázaná, když do regionu nejde zapisovat; na rozdíl od menu Edit nepotřebuje zapnutý Edit |
| **Undo (N levels)** / **Redo (N levels)** | Vpravo ukazují Ctrl+Z / Ctrl+Y; zakázané, když do regionu nejde zapisovat nebo není co vrátit / zopakovat |

## Klávesová navigace

| Klávesa | Akce |
|---------|------|
| **Šipky L/R** | cursor o byte vlevo / vpravo |
| **Šipky U/D** | cursor o řádek (= bytes_per_row) |
| **PgUp / PgDn** | scroll o 16 řádek + cursor přesun |
| **Home / End** | start / konec regionu |
| **Ctrl+Home/End** | dtto |
| **F2** | Edit toggle |
| **Tab** | HEX ↔ ASCII sub-mode (v Edit) |
| **Esc** | Jeden krok na stisk: zruší běžící hledání, jinak zavře panel hledání, jinak vypne Edit, jinak zavře okno |

## Řádky PC / SP

Jen pro **Logical Z80 region** (= 16-bit Z80 addr má smysl jen tam).
Pokud zapnuto (**View > PC Row**, **View > SP Row**):
- **'P' marker** v mark column na řádku Z80 PC, řádek má modrý nádech
- **'S' marker** na řádku Z80 SP, řádek má zelený nádech
- Nádech nepřepisuje BG layers

Pro non-Logical regiony (RAM, ROM, VRAM, ...) se řádky nezvýrazňují
a položky menu jsou zakázané (= cursor.addr je offset v regionu, ne Z80
addr).

## Stavový řádek

Spodek okna. První řádek:

- vlevo velikost regionu (`65536 B`), `R/W` nebo `R/O`, `mapped` /
  `not mapped`, `Z80 base 0x....`; u PEZIK navíc
  `PEZIK port 0x68, bank N, byte order native`
- kurzor: `Cursor 0x1234 = 0xC3 'C'` - adresa má tolik číslic jako
  sloupec adres v hex view (4, 6 nebo 8), pak hodnota bajtu a jeho glyf
  v aktivním encodingu; jméno encodingu je v bublině
- se zapnutým Edit: `Mode: HEX (Tab to switch)` (nebo `Mode: ASCII ...`)
- vpravo stav bankování: MZ-800 `[PROHIBITED]`, `[SCRW640]`, `[HICOLOR]`,
  `[VBANK]`, když jsou aktivní, `MZ-700` / `MZ-800` (režim) a `DMD 0x..`;
  MZ-700 `[PROHIBITED]` (viz [layers-regions](layers-regions.md))

Druhý řádek se objeví jen v případě potřeby:

- poslední zpráva - fill, Undo/Redo, chyba zápisu, výsledek načtení nebo
  uložení souboru (např. `Saved N bytes to file.bin`, `Loaded N bytes from
  file.bin`). Zelená = úspěch, jantarová = varování, červená = chyba;
  zpráva po 5 sekundách zmizí. Zprávy patří oknu, ve kterém akce proběhla.
- anotace bajtu pod kurzorem s její barvou (viz [edit-tools](edit-tools.md))
- varování KOI8-CS

## Recently edited badge

Jantarové podtržení pod HEX byte i ASCII glyph pro byty editované
v aktuální session. Storage per instance, max 1024 entries FIFO.
Auto-clear při region switch (= nová session). Ruční smazání přes
**Edit > Clear Edited Marks** (zakázané, když žádné značky nejsou).

**Auto-unmark po undo na original**: každý záznam drží `original_byte`
(= hodnota PŘED prvním edit v session). Po undo (nebo manuálním editu
na původní hodnotu) se entry odebere a podtržení zmizí.

## Symbol overlay

V ASCII column, jen Logical Z80 region + Layer Symbols ON. Pokud řádek
obsahuje sym_db symbol, jeho name se prepende jako jantarový label s
truncation. Hover tooltip s full name + kind + komentář.

## Annotation indikátor

Pokud byte pod kurzorem má anotaci, druhý řádek stavového řádku ukáže
její text s její barvou (viz [edit-tools](edit-tools.md) pro detail
anotací).

Navíc **hover tooltip** nad anotovaným bajtem (HEX i ASCII sloupec)
ukáže color swatch + addr + text.

## Bookmark marker

`'*'` v mark column pokud byte má sym_db entry s `kind=BOOKMARK`. Klik
LMB stejně jako jiný hex cell. Položka kontextového menu **Add Bookmark**
přidá záložku na kurzor.

## Související

- [layers-regions](layers-regions.md) - Layers panel (CDL/Heatmap/Snapshot/Symbols/zmrazené bajty), Regions panel, Multi-instance
- [search](search.md) - Search engine + Pattern Builder + Char Inserter
- [edit-tools](edit-tools.md) - Edit features (undo/redo, fill, anotace, freeze, Load / Save BIN)
- [diff-pcg](diff-pcg.md) - Memory Diff window + PCG glyph editor
