# Memory Browser - Edit tools

Souhrn editačních nástrojů Memory Browseru: režim editace, undo/redo,
Pattern fill, Annotations, Freeze bytes, Load / Save BIN a vizualizace
nedávno editovaných bajtů. Všechny pracují přes hex view, lištu menu
a toolbar okna Memory Browser. Položky menu **Edit** i kontextového menu
pracují s bajtem pod kurzorem.

Všechny dialogy z této stránky se otevírají vystředěné nad oknem Memory
Browser, ze kterého je otevřel; **Enter** potvrdí, **Esc** zruší.


## 1. Režim editace (Edit mode)

Memory Browser má dva základní stavy - **prohlížecí** (default) a
**editační**. V editačním režimu hex view přijímá klávesnicový vstup
a změny se okamžitě zapisují do paměti.

### Zapnutí / vypnutí

| Cesta | Co se stane |
|---|---|
| **Klávesa F2** | Toggle Edit mode pro aktivní instanci Memory Browseru |
| **Přepínač Edit** (ikona tužky) v toolbaru | Toggle (= ekvivalent F2) |
| **Edit > Edit Mode** | Zaškrtávací položka, tentýž přepínač |
| **Klávesa Esc** | Vypne Edit mode, pokud neběží hledání a není otevřený panel hledání (Esc nejdřív zruší hledání, pak zavře panel) |

Zapnutý Edit mode poznáš podle zvýrazněného přepínače Edit s čarou
u spodního okraje a podle červeného kurzoru v hex view - vizuální
varování, že vstup z klávesnice teď mění obsah paměti.

Pro **read-only regiony** (ROM, FLASH) je editace zakázaná - přepínač
Edit i **Edit > Edit Mode** jsou zašedlé a F2 nereaguje. Stejně tak pro
**disconnected regiony** (= region momentálně nenamapovaný v banking
schématu).

Region **CG-ROM** jen ke čtení není: editace, výplň, Load BIN i undo
v něm mění CG-ROM běžícího stroje (na MZ-700 a MZ-1500 se změní text na
obrazovce, MZ-800 kreslí text z CG-RAM). Kdy taková úprava zůstane a kdy
zmizí, popisuje oddíl **CG-ROM** okna
[Character Generator](../character-generator.md).

Region **Logical Z80** je zapisovatelný jako celek, ale ukazuje paměť
tak, jak ji vidí CPU, i s ROM, která je v tu chvíli namapovaná. Psaní do
bajtu, který paměť nepřijme (ROM), ukáže `Edit error: 0x0000 is
read-only memory, the byte did not change`; kurzor zůstane a úroveň undo
nepřibude. Totéž platí pro znak vložený z Char Inserteru.

V menu **Edit** jsou položky **Fill at Cursor...**, **Undo**, **Redo** a **Insert
Character...** dostupné jen se zapnutým Edit mode; při vypnutém
ukazují položky menu Edit bublinu `Turn on Edit Mode (F2) to write into
the region.`

### Dva sub-mody editace

V Edit mode existují dva pod-režimy podle toho, který sloupec hex view
je aktivní:

- **HEX sub-mode** - editace po nibblech v hex sloupci. Každý byte se
  edituje jako dvojice hex digitů; po druhém digitu se kurzor posune
  na další byte a write se commitne.
- **ASCII sub-mode** - raw 7-bit ASCII vstup v ASCII sloupci (0x20-0x7E),
  každý stisk klávesy = 1 byte zapsaný na aktuální pozici kurzoru. Pro
  speciální znaky (česká diakritika, Kanji, MZ CG-ROM glyfy) viz
  Char Inserter v [search](search.md).

Přepínání mezi sub-mody: klávesa **Tab**. Stavový řádek ukazuje
`Mode: HEX (Tab to switch)` nebo `Mode: ASCII (Tab to switch)`.


## 2. Recently edited badge (jantarové podtržení)

Každý úspěšný edit byte přidá záznam do "recently edited" storage
**per instance** Memory Browseru. Editované byty se v hex view zobrazují
s **jantarovým podtržením** pod hex digity i pod odpovídajícím ASCII
glyfem.

### Storage parametry

- Max **1024 záznamů per instance** (`MB_EDITED_MAX_PER_INSTANCE`),
  FIFO - po překročení se nejstarší vyhazuje
- Každý záznam drží i `original_byte` = hodnota bytu **před prvním
  editem v aktuální session**

### Auto-unmark po návratu na original

Pokud následný edit (typing, fill, undo, redo, Char Inserter) vrátí
byte na uloženou `original_byte` hodnotu, záznam se automaticky odebere
a podtržení zmizí.

Pro multi-level undo to funguje korektně: posloupnost A -> B -> C ->
undo na B -> undo na A vrátí byte na A (= original), badge zmizí.

### Ruční / automatický clear

- **Edit > Clear Edited Marks** - ruční vymazání pro aktivní instanci
  (zakázané, když žádné značky nejsou)
- **Region switch** - při přepnutí na jiný region se badges
  automaticky vymažou (= nová session)
- **mzarch switch / shutdown** - vymazání napříč všemi instancemi

### Vizuální styl

Tenké jantarové podtržení pod hex bajtem i ASCII glyfem. Záměrně tenké,
aby nezakrývalo čitelnost hex digitů.


## 3. Per-byte undo / redo

Každá změna paměti přes Memory Browser pushne pre-write snapshot do
**undo stacku**. Stacky jsou per region (klíč = `region_kind + sub_id`).

### Klávesy a menu

| Klávesa | Akce |
|---|---|
| **Ctrl+Z** | Undo - obnoví předchozí stav (per aktivní region) |
| **Ctrl+Y** | Redo - znovu aplikuje právě vrácenou změnu |

Stejné akce jsou v menu **Edit** (jen se zapnutým Edit mode) a v pravém-klik
kontextovém menu hex view, se zkratkou vpravo:
- **Undo (N levels)** - N = počet dostupných úrovní pro region
- **Redo (N levels)** - N = počet dostupných redo úrovní

Po operaci se ve druhém řádku stavového řádku zobrazí "Undo: applied"
nebo "Undo: nothing to undo".

### Limity stacku

- **Max 10 úrovní per region** (`MB_UNDO_MAX_LEVELS`) - ring buffer,
  po překročení nejstarší záznam vypadne
- **Max 1 MB per snapshot** (`MB_UNDO_MAX_BYTES`) - pro fill operace
  větší než 1 MB se undo záznam nevytvoří a status hlásí
  "(undo unavailable - too large)"

### Které operace pushují do undo

- HEX typing (per byte = 1 push)
- ASCII typing (per byte = 1 push)
- Pattern fill (= 1 push pro celý range jako jeden snapshot)
- Char Inserter direct write

Load BIN do undo nepushuje (viz 7).

Standardní browser/editor behavior: **nový edit po sérii undo zahodí
redo stack**.


## 4. Pattern fill

Modální dialog pro hromadné vyplnění range bajtů jedním z 6 generátorů.

### Otevření

**Edit > Fill at Cursor...** nebo pravý klik v hex view -> **Fill at
Cursor...**. Položka menu Edit potřebuje zapnutý Edit mode, položka kontextového menu jen region, do kterého jde zapisovat. Dialog
vždy vyplňuje region okna, ze kterého byl otevřen (i u Memory Browser #2
až #5).

### Dialog Fill Memory

```
+-- Fill Memory -------------------------------+
| Region:  User RAM                            |
| Start:   0x1000                              |
| Mode:    [Pattern (hex)            v]        |
| Length:  [256      ]                         |
| Pattern (hex): [AA BB CC        ]            |
|   (příklad vzoru)                            |
|                                              |
|                       [Cancel]  [Apply]      |
+----------------------------------------------+
```

- **Region** - jméno vyplňovaného regionu
- **Start** - adresa prvního bajtu (kurzor)
- **Mode** - jeden ze 6 módů níže
- **Length** - od 1 do konce regionu, nejvýš 16 MB. Délku za konec
  regionu nejde zadat.
- podle módu: **Start value** (Increment from value), **Random seed**
  (Random) nebo **Pattern (hex)** s příkladem (Pattern)

### 6 fill módů

| Mód | Význam |
|---|---|
| **Zeros (0x00)** | Vyplní všemi 0x00 |
| **Ones (0xFF)** | Vyplní všemi 0xFF |
| **Ramp (00 01 02 ...)** | i-tý byte = `i mod 256` (0, 1, 2, ..., 255, 0, 1, ...) |
| **Random** | Pseudo-random (seedovaný xorshift32; seed = 0 znamená "odvodit z času") |
| **Pattern (hex)** | Opakovaný hex pattern z user stringu (max 64 bajtů per pattern, `MB_FILL_PATTERN_MAX_BYTES`) |
| **Increment from value** | i-tý byte = `(start value + i) mod 256` |

### Pattern parser

Mód **Pattern (hex)** přijímá hex string ve formátu typu
`"AA BB CC dd"` - 2 hex digity per byte, oddělovače `space` / čárka /
žádný (= páry typu `"AABBCC"`). Whitespace je ignorován. Při syntax chybě (lichý počet hex
digitů, neplatný znak) se chyba ukáže v dialogu a dialog zůstane otevřený.

### Workflow Apply

Při **Apply**:

1. Aktuální obsah range se načte do dočasného bufferu (pre-fill snapshot)
2. Vygenerovaná data se zapíšou a přečtou znovu
3. Snapshot se pushne do undo stacku pro region (jen když se něco zapsalo)
4. Range se označí jako "recently edited", **originals = pre-fill bajty**
   (aby auto-unmark fungoval správně po undo); bajty, které si nechaly
   původní hodnotu, označené nejsou

Výsledek (počet zapsaných bajtů, zda je k dispozici úroveň undo) se
ukáže ve druhém řádku stavového řádku. V regionu **Logical Z80** jde
výplň přes sběrnici jako zápis CPU, takže ROM, která je v tu chvíli
namapovaná (třeba na 0x0000), ji zahodí. Když se nezměnil žádný bajt,
stavový řádek řekne `Fill failed: 0x0000 is read-only memory, nothing
written` a úroveň undo nepřibude; výplň jen zčásti v ROM skončí
varováním, např. `Fill: 8 of 16 bytes written, 8 bytes are read-only
memory`.


## 5. Annotations s color tag

Per-byte textový komentář + RGBA color tag. Storage v in-memory poli
(max **1024 záznamů**, `MB_ANNOT_MAX_ENTRIES`). Perzistence do souboru
`membrowser_annotations.txt` v pracovním adresáři - načte se při startu;
**Save** a **Delete** v dialogu (i **Delete Annotation** v menu) soubor
hned zapíšou.

### Přidání / editace / smazání

Menu **Edit** nebo pravý klik v hex view:
- **Add Annotation...** - pokud na pozici žádná anotace není
- **Edit Annotation...** - pokud již existuje
- **Delete Annotation** - jen když bajt anotaci má

### Dialog

```
+-- Edit Annotation ---------------------------+
| Address:   0xC100                            |
| Text:                                        |
| [__________________________________________] |
| [__________________________________________] |
| Color tag: [#]                               |
|                                              |
|            [Delete]   [Cancel]   [Save]      |
+----------------------------------------------+
```

Dialog se jmenuje **Add Annotation** nebo **Edit Annotation**. Pole
**Address**, **Text** (víceřádkové) a **Color tag**. **Delete** je
povolené jen u existující anotace.

### Limity textu

- Max **256 znaků** UTF-8 (`MB_ANNOT_TEXT_MAX`) per annotace
- Pro delší poznámky použij CDL Notes nebo externí dokumentaci

### Color tag

Hodnota `0` (= plně transparentní) znamená "neutrální default" - žádné
barevné zvýraznění.

### Hover tooltip

Hover myší nad bytem s anotací v HEX nebo ASCII sloupci zobrazí bublinu
s color swatch, adresou a textem anotace.

### Indikátor ve stavovém řádku

Pokud byte pod kurzorem má anotaci, druhý řádek stavového řádku ukáže
text anotace s její barvou.

### Formát perzistence

Soubor `membrowser_annotations.txt`, 1 annotace per řádek, pole oddělená
tabulátorem:

```
kind\tsub_id\taddr\tcolor_rgba8\ttext\n
```

Escape sekvence v textu:
- `\\n` -> newline
- `\\t` -> tab
- `\\\\` -> literal backslash

Při syntax chybě je řádek tiše přeskočen; validní zbytek souboru se
načte.


## 6. Freeze bytes (cheat lock)

Per (region, offset) záznam + uložená **hodnota**. Emulátor v každém
frame přepíše tyto byty zpět na uloženou hodnotu (= "lock byte" proti
přepsání běžícím programem).

### Limity

- **Max 256 současně zmrazených bajtů**
- Pokud žádný byte není zmrazený, freeze nemá runtime overhead

### Freeze byte

**Edit > Freeze Byte (= 0xNN)** nebo pravý klik v hex view ->
**Freeze Byte (= 0xNN)**, kde `NN` je aktuální hodnota bytu, která se
zmrazí.

Region **CG-ROM** Freeze nepodporuje: položka je tam zakázaná. CG-ROM
se mění v okně Character Generator nebo úpravou regionu.

**Show frozen bytes** pod nadpisem **FROZEN BYTES** v panelu Layers
vykreslí na zmrazených bajtech **fialové** pozadí; vedle je počet
(`Frozen: N`).

### Unfreeze

Na zmrazeném bytu se tatáž položka jmenuje **Unfreeze Byte**.

### Banking-aware apply

Region je resolvován dynamicky při každém apply. Pokud je region
**disconnected** uprostřed session (např. Memext/Ramdisk odpojen),
entry se v daném frame skipne (= soft tolerance). Po znovupřipojení
regionu freeze opět funguje.

### Persistence

Freeze záznamy jsou jen runtime - po restartu emulátoru se ztratí.

### Příklad použití: cheat HP lock

1. Najít HP byte v game RAM (search nebo manual scroll)
2. Pravý klik -> **Freeze Byte (= 0x64)** (= 100 HP)
3. Hra dál bere damage interně, ale viditelné HP zůstane 100
4. Visual badge zapnout přes panel Layers -> **Show frozen bytes**


## 7. Save / Load BIN

Položky **File > Save BIN...** a **File > Load BIN...**. Výsledek (`Saved N bytes to
file.bin`, `Loaded N bytes from file.bin`) i chyby se ukážou ve druhém
řádku stavového řádku okna.

### Save BIN

**Save BIN...** nejdřív otevře dialog **Save BIN Range**:

```
+-- Save BIN Range ----------------------------+
| Region: (jméno, rozsah a velikost)           |
| [x] Whole region                             |
| From: [0x____  ]                             |
| Size: [0x____  ]                             |
|       N bytes                                |
|                                              |
| Range 0x.... - 0x....  [Cancel]  [Save...]   |
+----------------------------------------------+
```

- **Region** - jméno, rozsah a velikost regionu
- **Whole region** - uloží celý region
- **From** a **Size** - hex pole s předponou `0x`
- vlevo od tlačítek rozsah, který se uloží (`Range 0x... - 0x...`), nebo
  červeně `Invalid range`

**Save...** pak otevře souborový dialog. Neplatný rozsah tlačítko
**Save...** zakáže. **Save BIN...** je zakázané, když okno nemá region.

### Load BIN

**Load BIN...** je v regionu jen pro čtení (ROM, FLASH) zakázané
(bublina `Region is read-only`). Po výběru souboru se otevře dialog
**Load BIN Range**:

```
+-- Load BIN Range ------------------------------------------------+
| File:      game.bin                                              |
| File size: 4096 B                                                |
| Region:    User RAM                                              |
| [x] Whole file                                                   |
| To:            [0x1200  ]                                        |
| Size:          [0x1000  ]                                        |
| Source offset: [0x0000  ]                                        |
|                                                                  |
| File 0x0000 - 0x0FFF to region 0x1200 - 0x21FF  [Cancel]  [Load] |
+------------------------------------------------------------------+
```

- **File**, **File size**, **Region** - co se načítá a kam
- **Whole file** - načte celý soubor
- **To** - adresa v regionu, **Size** - počet bajtů, **Source offset** -
  offset v souboru
- vlevo od tlačítek plán `File 0x... - 0x... to region 0x... - 0x...`

Tlačítko **Load** je červené: načtení přepíše paměť a nejde vrátit.


## 8. Char Inserter pro speciální znaky

Pro vkládání znaků, které nelze typovat přímo z klávesnice (česká
diakritika v Raw encoding, Kanji, MZ CG-ROM glyfy), použij okno
**Char Inserter** - **Edit > Insert Character...** nebo položka
**Insert Character...** v kontextovém menu hex view (obě jen se zapnutým
Edit mode; otevřou Char Inserter pro toto okno), nebo přes Menu Debugger.

Detailní popis: [search](search.md).


## 9. ASCII edit

V Edit mode + ASCII sub-mode hex view přijímá raw printable 7-bit ASCII
(0x20..0x7E) přímo z klávesnice, i znaky psané přes AltGr (na české
klávesnici například `@`, `#`, `{`, `}`). Klávesy s Ctrl nebo levým Alt
se do paměti nezapisují. Pro českou diakritiku a extended
znaky je input silent skip - pro tyto znaky použij Char Inserter.


## 10. Souhrn kláves Edit tools

| Klávesa | Akce |
|---------|------|
| **F2** | Toggle Edit mode |
| **Tab** | Přepnutí HEX <-> ASCII sub-mode |
| **Esc** | Jeden krok na stisk: zruší běžící hledání, jinak zavře panel hledání, jinak vypne Edit, jinak zavře okno; v dialogu dialog zruší |
| **Enter** | Potvrdí dialog; červené **Load** dialogu Load BIN nestiskne |
| **Ctrl+Z** | Undo (per region) |
| **Ctrl+Y** | Redo (per region) |


## 11. Související

- [hex-view](hex-view.md) - core hex viewer, edit dispatch, kurzor, stavový řádek
- [search](search.md) - search engine a Char Inserter
- [layers-regions](layers-regions.md) - zmrazené bajty a region switching
- [diff-pcg](diff-pcg.md) - Memory Diff a znaky PCG (okno PCG Editor)
