# Memory Browser - Search engine + Pattern Builder + Char Inserter

Search engine v Memory Browseru umožňuje hledat sekvence bajtů, texty,
slovní hodnoty, regulární výrazy nebo výsledky výrazů napříč jedním
regionem nebo všemi regiony aktuální architektury. Pro pohodlné
sestavení hledaného vzoru slouží **Pattern Builder** (propojené HEX
a textové pole) a **Char Inserter** (paleta speciálních znaků).

Hledání je jednorázové. Proměnnou s neznámou hodnotou (životy, skóre,
časovač) podle toho, jak se mění, najde [Memory Search](../memory-search.md).

## 1. Otevření panelu hledání

| Cesta | Co se stane |
|---|---|
| **Klávesa** `Ctrl+F` | Otevře panel hledání a dá fokus klávesnice do pole vzoru |
| **Přepínač Search** (ikona lupy) v toolbaru | Totéž |
| **View > Search** | Totéž |
| **Klávesa** `Esc` | Zruší běžící hledání; když žádné neběží, zavře panel |
| **Tlačítko zavřít** (x) vpravo v panelu | Zavře panel |

Panel hledání je součástí okna Memory Browseru, nezabírá samostatné
okno: dva řádky pod toolbarem a pod nimi po **Find All** tabulka
výsledků. Po zavření se nastavení zachová v cfgmain (= per instance).

```
[Bytes (HEX + ASCII) v] [56 C1 DA 65 6E C9 ] [Vážení   ] [+] [hodiny]  [Find Next] [Previous] [Find All]   [x]
[Current region v] [ ] Match Case   Match at 0xC105                                  Hits: 3 [Clear Results]
```

## 2. Typy hledání

V rozbalovacím seznamu typu vzoru na začátku prvního řádku je 8 variant.
Doporučeným typem pro většinu použití je první (`Bytes (HEX + ASCII)`),
který je zároveň výchozí v čisté konfiguraci; ostatní jsou buď
specializované, nebo zachované pro zpětnou kompatibilitu.

| # | Typ | Popis |
|---|-----|-------|
| 1 | **Bytes (HEX + ASCII)** | Pattern Builder, dvě propojená editovatelná pole (HEX + text). Doporučený výchozí typ. |
| 2 | **Byte sequence (hex)** | Jedno hex pole `AA BB CC`. Zachováno pro kompatibilitu. |
| 3 | **ASCII (current encoding)** | Jedno textové pole, kompilace přes aktuální encoding. |
| 4 | **Word LE (16-bit)** | Literál typu `0x1234` se zakóduje jako little-endian bajty `34 12`. |
| 5 | **Word BE (16-bit)** | Literál `0x1234` se zakóduje jako big-endian bajty `12 34`. |
| 6 | **Masked (AA ?? BB)** | Hex sekvence s `??` jako wildcard pro libovolný bajt. |
| 7 | **Regex (POSIX ERE)** | Rozšířený regulární výraz POSIX nad raw bajty regionu. |
| 8 | **Expression (per byte)** | Pro každý bajt se vyhodnotí výraz (`Value = bajt`, `Address = offset`). Match nastane když je výsledek nenulový. |

U ostatních typů než Bytes má první řádek jedno pole vzoru.

V poli vzoru zůstávají šipky **nahoru** / **dolů** v poli (nepřesouvají
fokus jinam); **Enter** spustí Find Next.

## 3. Pattern Builder (typ Bytes)

Dvě propojená editovatelná pole:

- **HEX pole** (vlevo): free-form hex `56 C1 DA 65 6E C9`. Mezery
  i čárky jsou volitelné. Tooltip: `HEX bytes: AA BB CC (spaces optional)`.
- **Textové pole** (vpravo): vykreslené z byte bufferu v kódování ASCII
  sloupce (např. KOI8-CS -> `Vážení`, Raw -> tečky pro non-ASCII). Pole
  je editovatelné - každý napsaný znak se převede na bajt v aktuálním
  kódování a přepíše byte buffer, HEX pole se přizpůsobí.
- Tlačítko **+** otevře okno Char Inserter pro vzor (= klik na buňku
  v paletě přidá bajt do vzoru, ne do paměti).
- Tlačítko **historie** (ikona hodin, bublina `Recent patterns`) otevře
  seznam posledních 8 vzorů; dokud je historie prázdná, je zakázané.

### Synchronizace HEX <-> text

- Edit v HEX poli -> textové pole se přegeneruje (jen když se textové
  pole zrovna **needituje**).
- Edit v textovém poli -> re-parse přes encoding, update byte bufferu
  i HEX pole.

Kanonické úložiště vzoru = hex string v `search_pattern`. Jen ten se
persistuje v cfgmain.

## 4. Encoding-aware case fold

Checkbox **Match Case** (druhý řádek) aktivuje porovnávání s ohledem na
velikost písmen. Když je vypnutý, search používá encoding-aware tolower
tabulku - funguje pro **všechny encodingy**, kde existuje case pair:

| Encoding | Pokrytí case foldu |
|----------|---------------------|
| **Raw** | Latin `A-Z` (0x41-0x5A -> 0x61-0x7A) |
| **SharpMZ EU** | Latin + EU national chars (podle SharpMZ EU charset tabulky) |
| **SharpMZ JP** | Latin + JP national chars |
| **KOI8-CS** | Latin + plná česká/slovenská diakritika (Á->á 0xE1->0xC1, Ž->ž 0xFA->0xDA, Č->č, Ř->ř, Š->š, Ů->ů, Ť->ť atd.) |
| **CG variants** (CG1/CG2/UTF8) | Aliasované na canonical `_ASCII` counterpart (identický byte layout, jen jiný render) |

Fold per bajt jde `bajt -> znak v kódování -> malé písmeno -> bajt`.

**Příklad case foldu**: SAPO-P scroll text obsahuje `Vážení`
v KOI8-CS jako bajty `56 C1 DA 65 6E C9`. Vzor `VÁŽENÍ` (vše
velké) v encoding KOI8-CS s vypnutým **Match Case** najde i lowercase
`Vážení` (KOI8-CS uppercase bajty `0xE1/0xFA/0xE9` se foldují na
lowercase `0xC1/0xDA/0xC9`).

## 5. Char Inserter okno

Singleton okno s paletou speciálních znaků. Odshora dolů:

1. **Karta cíle** - kam klik zapíše: **Target** (okno Memory Browser,
   Memory Browser #2 až #5, nebo jméno cíle, např. vzor hledání),
   **Cursor** a **Region** cílového okna a vpravo štítek stavu:
   **Read only** se zámkem (region jen pro čtení nebo vypnutý Edit,
   klik nic nezapíše) nebo **Edit is on**. Bez cíle je v kartě jen věta,
   proč cíl chybí.
2. **Záložky** kódových tabulek (zvolená záložka platí do konce běhu
   programu):

| Tab | Encoding | Glyfy |
|-----|----------|-------|
| **ASCII EU** | SharpMZ EU CG1 | MZ CG-ROM bitmapy z `mzglyphs.ttf`, PUA `U+E100-E1FF` |
| **ASCII JP** | SharpMZ JP CG1 | MZ CG-ROM bitmapy z `mzglyphs.ttf`, PUA `U+E300-E3FF` |
| **KOI8-CS** | KOI8-CS | Standardní UTF-8 přes výchozí font (česká diakritika) |

3. **Mřížka** 16x16 (= 256 kódů `0x00..0xFF`) se záhlavím sloupců `0`
   až `F` a řádků `0_` až `F_`. Buňky se zvětšují s oknem.
4. **Stavový řádek** - vlevo kód znaku pod myší (`0x41  'A'  65`:
   hex, glyf, desítkově; dřív bublina buňky), vpravo co klik udělá
   (`Click to write at the cursor`, `Click to add the character to the
   target`, `Nothing is written`).

Kódy znaků jde prohlížet i bez zapisovatelného cíle (dřív byla mřížka
celá zakázaná). **Esc** okno zavře (ne pod otevřenou nabídkou). Výchozí
velikost okna je 520 x 640.

### Otevírání a targety

| Cesta | Target | Co dělá klik na buňku |
|---|---|---|
| **Edit > Insert Character...** nebo **kontextové menu hex view** -> `Insert Character...` (jen se zapnutým Edit) | `MB_CURSOR` mode - cursor pos zdrojové MB instance | Zapíše bajt do paměti, posune cursor, push undo |
| **Panel hledání** -> `+` vedle textového pole | `CALLBACK` mode - buffer vzoru hledání | Přidá bajt do hex stringu `search_pattern` |
| **Menu Debugger -> Char Inserter** | Default MB instance (#0 main) | Stejné jako context menu (`MB_CURSOR` mode) |

Karta cíle podle režimu:

- `MB_CURSOR` mode: Target `Memory Browser`, Cursor `0xC100`, Region
  a štítek `Read only` / `Edit is on`
- `CALLBACK` mode: jen Target (např. `Search pattern`)
- cílové okno zavřené: `Target window closed: Memory Browser #2`
  (červeně). Zavřením okna Memory Browser, ze kterého se Char Inserter
  otevřel, se Char Inserter od něj odpojí a klik do tabulky nic
  nezapíše; nový cíl dá znovu `Insert Character...` nebo `+`.

## 6. Rozsah hledání (Scope)

Rozbalovací seznam **Scope** na začátku druhého řádku:

| Hodnota | Význam |
|---------|--------|
| **Current region** | Hledá jen v aktivním regionu MB instance |
| **All regions (current arch)** | Iteruje všechny regiony aktuální architektury |

## 7. Find módy

| Tlačítko / klávesa | Akce |
|---|---|
| **Find Next** / `Enter` v poli vzoru / `F3` | Skok na další match od `cursor + 1`, bez wraparoundu |
| **Previous** / `Shift+F3` | Skok na předchozí match |
| **Find All** | Sebere výsledky do tabulky výsledků pod panelem (max 256 hitů) |
| **Cancel** | Zobrazí se, když hledání běží; přeruší ho |

Druhý řádek ukazuje stav hledání: `Searching: N %`, `Error: ...`,
`Canceled` nebo `Match at 0x....`. Vpravo ve druhém řádku jsou
`Hits: N` a **Clear Results**, když jsou výsledky.

### Tabulka výsledků

Po **Find All** tabulka pod panelem vypíše shody ve sloupcích
**Address**, **Region** a **Preview** (hex). Ukáže nejvýš čtyři řádky,
zbytek se posouvá. Klik na řádek ho vybere, v případě potřeby přepne
region a posune kurzor na shodu.

## 8. Progress + Cancel

Pro velké regiony (= 16 MB Ramdisk) běží search **chunked** -
256 KB / frame = cca 15 MB/s při 60 FPS = 16 MB Ramdisk projde
za zhruba 1 s. UI zůstává responsivní (= žádný stutter).

V průběhu ukazuje druhý řádek `Searching: N %`. Tlačítko **Cancel** (nebo
`Esc`) hledání přeruší, stav přejde na `Canceled`.

## 9. Historie hledání

Tlačítko **historie** (ikona hodin, bublina `Recent patterns`) vedle pole
vzoru otevře seznam 8 posledních vzorů (nejnovější první). Klik na
položku historie ji nastaví do pole vzoru a zároveň obnoví odpovídající
typ hledání. Dokud je historie prázdná, je tlačítko zakázané.

## 10. Persistence

Search nastavení per MB instance v `cfgmain`:

| Klíč | Význam |
|------|--------|
| `search_type` | Aktivní typ (default Bytes (HEX + ASCII)) |
| `search_pattern` | Poslední pattern string |
| `search_scope` | `Current region` / `All regions (current arch)` |
| `search_case_sensitive` | bool (Match Case) |
| `search_history` | 8 posledních vzorů |

## 11. Příklady

### Najít sekvenci bajtů

1. Typ vzoru: **Bytes (HEX + ASCII)**
2. HEX pole: `C3 00 01` (= `JP 0x0100`, Z80 jump instruction)
3. **Find Next** -> skok na první výskyt

### Najít text `napsat` ve SAPO-P scroll

1. Encoding: **View > Encoding > KOI8-CS**
2. Typ vzoru: **Bytes (HEX + ASCII)**
3. Textové pole: `napsat` -> HEX se automaticky aktualizuje na
   `6E 61 70 73 61 74`
4. **Find Next** -> kurzor skočí na výskyt v SAPO-P scroll RAM

### Hledání v češtině bez ohledu na velikost písmen

1. Encoding: **KOI8-CS**
2. Typ: **Bytes (HEX + ASCII)**, **Match Case** vypnutý
3. Vzor: `VÁŽENÍ` -> najde i `Vážení`, `vážení`, `VÁŽENÍ` atd.

### Vložit Kanji z palety do vzoru hledání

1. Encoding: **SharpMZ JP CG1**
2. Typ vzoru: **Bytes (HEX + ASCII)**, kurzor v HEX nebo textovém poli
3. Klik **+** -> otevře Char Inserter, automaticky přepne na tab
   `ASCII JP`
4. Klik na Kanji glyph -> bajt se přidá do vzoru
5. **Find Next** -> najde výskyt v paměti

## Související

- [hex-view](hex-view.md) - core hex viewer + cursor + edit
- [edit-tools](edit-tools.md) - edit features (undo, fill, anotace)
- [Memory Map](../memory-map.md), [Watch](../watch.md)
