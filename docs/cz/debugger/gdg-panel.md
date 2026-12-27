# GDG State - panel video subsystému

Samostatné ladicí okno, které zobrazuje aktuální vnitřní stav obvodu
GDG (Sharp custom video LSI). GDG je generátor video signálů, řídí
raster timing, paletu, border, hardwarový scroll a v případě MZ-1500
i PCG (Programmable Character Generator).

Panel je výhradně **pozorovací** - jen čte a zobrazuje, nikdy nemění
běh emulace. Můžete ho nechat otevřený trvale.

| Panel | Klávesa | Dostupný na |
|-------|---------|-------------|
| GDG State | Alt+Shift+V | MZ-700, MZ-800, MZ-1500 |

Obsah okna se liší podle architektury - každá platforma má vlastní
sadu specifik. Společná je sekce **Raster**, ta vypadá stejně na
všech třech.


## Aktivace a perzistence

Okno otevřete jednou z těchto cest:

- Menu **Debugger -> GDG State**.
- Klávesovou zkratkou **Alt+Shift+V** (V = Video).
- Z DBG Workplace - v submenu **Workplace -> GDG** zapnete, aby se
  panel otevíral současně s hlavním debugger oknem. Default vypnuto.

Pozice okna se pamatuje mezi spuštěními emulátoru. Okno má pevnou
šířku a výšku podle obsahu, takže se nic neroztahuje ani neroluje.
Klávesa **Esc** okno zavře. Snímání stavu probíhá pouze pokud je okno
otevřené - zavřené okno emulátor nezatěžuje.


## Společné UI prvky

- **Pás DMD** nahoře (MZ-800 a MZ-1500) je karta s hodnotou registru,
  jednou buňkou na každý bit se jménem bitu nad ní a s dekódovaným
  významem vpravo. Bit s hodnotou 1 je vyplněná buňka, bit s hodnotou
  0 jen obrys.
- Ostatní údaje jsou v sekcích s nadpisem. Na MZ-800 a MZ-1500 jsou
  sekce uspořádané do dvou sloupců.
- Hodnoty se zobrazují v decimální i hex formě podle vhodnosti
  (registry hex, počítadla decimálně).
- Hodnota, která se změnila po aspoň 0,5 s klidu, je 0,5 s jantarová
  (v pásu DMD i buňky bitů, které se změnily); hodnota, která se mění
  častěji, po prvním bliknutí zůstává bez zvýraznění. Po otevření okna
  se klid počítá od té chvíle (co bylo předtím, není známo), takže
  hodnota, která se mění pořád, nezabliká ani tehdy. Hodnoty sekce
  Raster se mění neustále a nezvýrazňují se.
- Najetím myší na jméno řádku zobrazíte tooltip; ukazuje interní
  název pole v emulátoru a u některých řádků i popis nebo zkratku
  registru.
- Klik na barevný čtvereček v paletě otevře popup s indexem a RGB
  hodnotou.
- Klepnutím nemodifikujete žádnou hodnotu - okno je read-only.


## Sekce na MZ-800

Pás DMD je přes celou šířku okna. Pod ním jsou dva sloupce: vlevo
**RF / WF** a **HW scroll**, vpravo **Palette** a **Raster**.

### Pás DMD

Registr DMD jako čtyři buňky bitů se jmény MZ700, SCRW640, HICOLOR
a VBANK. Řádek **Mode** vpravo je aktuální grafický mód odvozený
z registru DMD (bity D2-D0) a flagu MZ-700 compat (bit D3).

| Hodnota | Význam |
|---------|--------|
| 320x200 4-color VBANK A | Grafický mód 320x200, 4 barvy, VRAM bank A |
| 320x200 4-color VBANK B | Grafický mód 320x200, 4 barvy, VRAM bank B |
| 320x200 16-color | 16-color graphics mode (4 plane VRAM) |
| 320x200 16-color undoc | Nedokumentovaná kombinace HICOLOR + VBANK |
| 640x200 2-color VBANK A | 640x200, monochrome, VRAM bank A |
| 640x200 2-color VBANK B | 640x200, monochrome, VRAM bank B |
| 640x200 4-color | 640x200, 4 barvy |
| 640x200 4-color undoc | Nedokumentovaná kombinace SCRW640 + HICOLOR + VBANK |
| MZ-700 compat (text 40x25) | MZ-700 kompatibilní textový mód |

Pod řádkem Mode nese pás věty **CG-RAM**. CG-RAM (uživatelsky
definované znaky pro MZ-700 textový mód) sídlí v prvních 4 KB VRAM
plane I. Samotná data se nezobrazují - patří do okna **Memory Map**.
Věty jen informují, zda je MZ-700 kompatibilní mód aktivní.

### RF / WF

Stav VRAM controlleru pro Read Format (RF) a Write Format (WF).
Ovlivňuje, jakým způsobem CPU přistupuje k 4-plane organizaci VRAM
v 16-color módu.

| Řádek | Význam |
|-------|--------|
| WF plane | Maska, do kterých plane se má zapisovat, jako čtyři buňky I / II / III / IV (vyplněná = vybraná) |
| WF mode | Operace zápisu (SINGLE / EXOR / OR / RESET / REPLACE / PSET) s jejím číslem |
| RF plane | Maska, ze kterých plane se má číst, jako čtyři buňky |
| RF search | Maska pro vyhledávání bitového vzoru, jako čtyři buňky |
| VBANK (WF/RF) | Aktivní VRAM banka pro přístup CPU (A / B) |
| Write pending (WAIT) | `set`, dokud GDG nezapsal poslední zápis CPU z bufferu do VRAM; další přístup CPU do VRAM do té doby čeká (režim MZ-800 i MZ-700). Jinak `clear`. |

### HW scroll

Hardwarový vertikální posun zobrazení. Čtyři hodnoty se zobrazují
hex; tooltip každého řádku uvádí zkratku registru (SSA, SEA, SW,
SOF).

| Řádek | Význam |
|-------|--------|
| Enabled | Zda je hardwarový scroll aktivní (yes / no) |
| Scroll start | Scroll Start Address (SSA) |
| Scroll end | Scroll End Address (SEA) |
| Scroll width | Scroll Width (SW) |
| Scroll offset | Scroll Offset (SOF) |

### Palette

16 IGRB barevných čtverečků v jedné řadě. Reprezentují všech 16
fyzických barev MZ-800, jak je vidíte na obrazovce s aktuálním
barevným schématem (Normal / Grayscale / Green).

Barvy, které jsou právě v registrech PAL0 až PAL3, mají rámeček
a pod čtverečkem číslo registru (víc čísel, je-li stejná barva ve
více registrech). Najetí myší na čtvereček ukáže jeho IGRB index;
klik na čtvereček otevře popup s indexem (0-15) a RGB hodnotou.

| Řádek | Význam |
|-------|--------|
| PAL0-3 | Hodnoty palette registrů PAL0 až PAL3 - IGRB barvy použité pro kódy palety 0 až 3 |
| PALGRP | Skupina palety - které čtyři kódy 16-color módu jdou přes PAL0 až PAL3 |
| Border | Barva borderu (rámu okolo aktivní oblasti) podle registru BOR: index 0-15 decimálně a hex a malý náhled barvy |

Řádek Border ukazuje aktuální hodnotu registru.


## Sekce na MZ-700

MZ-700 GDG nemá žádné platform-specifické registry, které by panel
ukazoval - žádnou paletu (jen 8 fixních IGRB barev na buňku přes
attribute RAM), žádný HW scroll, žádný border port. Atribut RAM
a znakový generátor nejsou součástí GDG.

Pro MZ-700 je okno užší a obsahuje pouze krátkou poznámku, která to
říká, a společnou sekci **Raster**.


## Sekce na MZ-1500

Pás DMD je přes celou šířku okna. Pod ním jsou dva sloupce: vlevo
**PCG bank mapping** a **PCG usage**, vpravo **Palette**
a **Raster**.

### Pás DMD

Registr DMD (Display Mode Descriptor) jako dvě buňky bitů se jmény
PRIORITY a MODE. Řádky vpravo je dekódují:

| Řádek | Význam |
|-------|--------|
| Mode | MZ-700 compat (bez PCG overlay) nebo MZ-1500 PCG overlay aktivní |
| Layer priority | BPF (background -> PCG -> foreground) nebo BFP (background -> foreground -> PCG) |

V obou případech je index barvy PCG 0 průhledný: pod ním je vidět
text (popředí nebo pozadí atributu).

### PCG bank mapping

Mapování PCG bank do CPU adresního prostoru (D000-EFFF). PCG má tři
banky po 8 KB; v daném okamžiku je jen jedna z nich viditelná pro
CPU (přes SPEC mapping). GDG sám pro renderování čte všechny tři
banky vždy - mapování ovlivňuje výhradně přístup CPU.

| Řádek | Význam |
|-------|--------|
| CPU view of D000-EFFF | Co je aktuálně mapováno (PCG bank 1/2/3, CGROM, nebo VRAM/RAM) |
| SPEC id | Surová hodnota SPEC pole |
| PCG bank size | Velikost jedné PCG banky (bajty, hex) |
| PCG bank count | Počet PCG bank |

### PCG usage

Řádek **Cells with PCG overlay** je počet znakových buněk, které
mají v atributové RAM nastavený PCG overlay bit. Užitečný indikátor
toho, zda aplikace PCG vůbec využívá. Poznámka pod řádkem komentuje
první a poslední případ.

- `0 / 1024` = aplikace používá jen znaky z CGROM.
- `> 0 / 1024` a PCG mód aktivní = PCG overlay se reálně používá.
- `> 0 / 1024` a MZ-700 compat mód = PCG bity v atributech jsou
  nastavené, ale GDG je ignoruje (overlay vypnutý DMD bitem).

### Palette

Osm barevných čtverečků v jedné řadě: paleta na portu 0xF1, položky
0 až 7. Paleta určuje barvu každého bodu obrazu - popředí i pozadí
textu a body PCG, a to i v režimu MZ-700 compat. Na okraj nepůsobí,
okraj zůstává černý. Položka 0 palety dál barví text s barvou 0;
průhledný je jen index barvy PCG 0. Po resetu je paleta v emulátoru
identita (položka i = barva i); jakou paletu má po resetu skutečný
MZ-1500, změřené není.

Čtvereček má barvu, jakou má na obrazovce bod s touto položkou palety.
Najetí myší ukáže položku, barvu (0 až 7) a její kód IGRB (barva 0 je
černá, barvy 1 až 7 jsou jasné barvy IGRB 9 až 15). Klik na čtvereček
otevře popup s položkou, barvou, kódem IGRB a RGB hodnotou. Řádek
**Palette entries** pod čtverečky vypisuje osm položek jako čísla
(barvy 0 až 7).


## Společná sekce - Raster

Tato sekce je stejná pro všechny tři architektury (až na řádek
CKSW, který má jen MZ-800). Ukazuje aktuální
stav rastru a tempo generátoru GDG v jedné tabulce. Hodnoty se při
změně nezvýrazňují.

### Pozice paprsku a frame counter

| Řádek | Význam |
|-------|--------|
| Scanline | Aktuální řádek paprsku (0 až plný počet řádků snímku) |
| Tick in frame | Počet ticků pixel clock od začátku aktuálního snímku |
| Frames | Počet snímků od startu emulátoru / loadnutí snapshotu (frame counter; reset stroje ho nenuluje) |
| Line length | Délka aktuálního řádku v taktech pixelových hodin (pxCLK) |
| CKSW | Jen MZ-800: stav bitu CKSW (Superimpose) |

Řádek **Line length** je na všech třech architekturách. Na MZ-800
ukazuje o 16 taktů méně, když řádek zkrátil bit CKSW; platí to od
okamžiku, kdy si čip bit načte (sloupec 790), do konce řádku. Bit
**CKSW** se zapisuje bitem 7 portu 0xCF07 (MZ notace) a je čitelný
v bitu 2 stavového registru; čip si ho načítá jednou za řádek. Na
MZ-700 a MZ-1500 řádek CKSW není.

### Blanking a sync flagy

| Řádek | Význam |
|-------|--------|
| HBLN | Horizontal blanking - 1 = mimo viditelnou část řádku |
| VBLN | Vertical blanking - 1 = mimo viditelnou část snímku |
| HSYNC | Aktuální stav horizontálního sync signálu |
| VSYNC | Aktuální stav vertikálního sync signálu |

### Tempo signál

GDG generuje pomalý "tempo" signál odvozený z hlavních hodin přes
děličku 229. Slouží jako zdroj pro periodické přerušení (typicky
50 / 60 Hz v závislosti na PAL / NTSC).

| Řádek | Význam |
|-------|--------|
| Tempo | Aktuální stav tempo bitu (0 / 1) |
| Tempo divider | Živé počítadlo děličky 0..228 |
| CTC0 divider | Kolik master GDG hodinových ticků = 1 CTC0 tick (závisí na platformě a PAL/NTSC) |


## Tipy

### Sledování raster efektů

Pokud ladíte program, který přepíná paletu nebo border barvu uprostřed
snímku, sledujte hodnotu **Scanline** v sekci Raster. Společně s panelem
**CTC State** (sloupec CTC2) snadno určíte, na kterém řádku se přerušení
spouští.

### Tichá obrazovka

Pokud emulátor vůbec nic nekreslí, podívejte se do GDG State okna na
hodnoty **Frames** a **Scanline**. Pokud Frames neroste, GDG neběží
(typicky problém v emulačním vlákně). Pokud Scanline zamrzlo na
stejné hodnotě, raster timing někde selhal.

### MZ-1500 a PCG

Pokud máte na MZ-1500 černou obrazovku tam, kde čekáte PCG grafiku,
zkontrolujte v sekci **PCG usage**, kolik buněk má PCG bit nastavený.
Pokud `0 / 1024`, aplikace PCG buňky vůbec nevyrobila. Pokud > 0 a
přesto nic nevidíte, podívejte se v **pásu DMD**, zda je bit MODE pro
PCG mód zapnutý - bez něj GDG PCG overlay ignoruje.


## Vztah k ostatním oknům

| Co potřebujete | Kde to najdete |
|----------------|----------------|
| Vnitřní state GDG, paleta, border, PCG | **GDG State** (toto okno) |
| Mapování VRAM / ROM / RAM do CPU adresního prostoru | **Memory Map** |
| Surová data VRAM, CGROM, PCG bank | **Memory Map** (regiony) |
| Všechny znaky PCG v barvách obrazovky (MZ-1500) | **PCG Editor**, viz [pcg-editor.md](pcg-editor.md) |
| Znaky CG-RAM, CG-ROM a PCG-700, srovnání s CG-ROM | **Character Generator**, viz [character-generator.md](character-generator.md) |
| Obraz VRAM MZ-800, režimy, rámce a roviny, bajty bodu | **VRAM Viewer**, viz [vram-viewer.md](vram-viewer.md) |
| Per-řádek timing měření (frame analysis) | **Measuring GDG** (jiné okno, jiný účel) |
| Periodické přerušení odvozené z GDG tempo signálu | **CTC State** (kanál CTC2) |
