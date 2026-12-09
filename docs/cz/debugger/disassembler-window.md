# Disassembler - samostatné range-based okno s exportem

Samostatné dokovatelné okno pro disassembly libovolného adresového
rozsahu s automaticky generovanými labely (S/L/D/W konvence),
volitelnou integrací symbol databáze a CDL/mhmap dat, a exportem
do `.asm` / `.s` se třemi assembler dialekty (pasmo, sjasmplus,
sdcc-asz80).

**Rozdíl proti sekci Disassembled** ([disassembly.md](disassembly.md)):
sekce Disassembled v hlavním debug okně + sekundární okna #2-#5 jsou
**live debug pohledy** s Follow PC a historií posledních instrukcí.
Disassembler je naproti tomu **statický range pohled** s důrazem na
generování čitelného listingu / assembler-ready zdrojového souboru
pro reverse engineering.

## Otevření okna

Tři ekvivalentní cesty:

- **Klávesová zkratka**: `Alt+Shift+D` (pattern shoda s `Alt+D` pro
  hlavní debug okno)
- **Top menu**: Debugger → Disassembler
- **Stavový řádek debug okna**: přepínač s dokumentem s kódem (vpravo,
  poslední)

Tooltip nad přepínačem zobrazí "Disassembler window (Alt+Shift+D)";
přepínač má podklad a modrou linku, když je okno otevřené.

Default velikost při prvním otevření je 900x540 px (nejmenší
640x300 px); další otevření zachovávají poslední velikost/pozici
uloženou v ImGui ini. `Esc` okno nezavírá.

## Layout okna

Okno má shora dolů nabídky **File** a **View**, lištu nástrojů, pruh
upozornění (jen když pole neodpovídají výpisu), tabulku výpisu a
stavový řádek. Ilustrace (`/!\` značí ikonu varování):

```
+--------------------------------------------------------------------------------------------------+
| Disassembler                                                                                 [X] |
| File  View                                                                                       |
+--------------------------------------------------------------------------------------------------+
| From [0x0000] To [0x01FF] [Disassemble] [Symbols] [Heatmap data]                [Copy] [Save...] |
| /!\ The range changed. The listing below still shows 0x0000-0x00FF.                    [Refresh] |
+--------------------------------------------------------------------------------------------------+
| Address | Bytes      | Label   | Instruction                                                     |
| 0000    | C3 00 E8   | L0000:  | JP #E800                                                        |
| 0003    | C3 E6 07   | S0003:  | JP #07E6                                                        |
| 0006    | C3 0E 09   |         | JP #090E                                                        |
| ...                                                                                              |
+--------------------------------------------------------------------------------------------------+
| Instructions: 107  Automatic labels: 13  Warnings: 0 Bank: CPU  0x0000-0x00FF  Export: sjasmplus |
+--------------------------------------------------------------------------------------------------+
```

## Nabídky

| Nabídka | Položka | Akce |
|---------|---------|------|
| File | `Save...` (`Ctrl+S`) | Otevře modál Save Disassembly (viz Save dialog) |
| File | `Copy to Clipboard` | Zkopíruje výpis do schránky (viz Copy to clipboard) |
| View | `Heatmap...` | Otevře okno Memory Heatmap - rychlý přístup ke konfiguraci mhmap nahrávání (OFF / WITH_WINDOW / ALWAYS) a vizualizaci counterů |
| View | `Browse Symbols...` | Otevře okno Symbols ([symbols.md](symbols.md)) pro správu symbolů (load / save / edit) |

`Save...` a `Copy to Clipboard` jsou zakázané, dokud není nic vypsáno.

## Lišta nástrojů

### From / To (hex inputy)

Rozsah adres k disassembly (To je zahrnutá adresa). Popisky `From` a
`To` stojí před poli; každé pole má 4 hex číslice (0000-FFFF)
s předponou `0x` uvnitř pole.

Změna pole výpis **nepřegeneruje** (= žádný auto-update). Listing se
přegeneruje až po stisku `Disassemble`, `F5` nebo `Refresh` v pruhu
upozornění; do té doby okno ukazuje pruh upozornění (viz níže).

Když je From větší než To, `Disassemble` výpis nezmění a stavový řádek
ohlásí "The range is invalid: From 0x0100 is greater than To 0x0010."
(s hodnotami z polí).

### Disassemble button

Hlavní (modré) tlačítko s ikonou; stejnou akci dělá `F5`. Spustí
dvouprůchodový auto-label scanner přes zadaný rozsah:
- **Pass 1**: zmapuj všechny start adresy instrukcí
- **Pass 2**: detekuj cíle skoků / volání / data referencí
- **Pass 3** (jen pokud je zapnutý štítek `Heatmap data`): detekuj data zóny

Výsledek se zobrazí v tabulce dole. Obsah paměti rozsahu se uloží
v okamžiku výpisu; tabulka, `Save...` i `Copy` pak pracují s těmito
bajty. Paměť se čte přímo z UI vlákna (bez zastavení emulace).

### Štítky Symbols a Heatmap data

**Klíčové UX pravidlo**: oba zdroje (sym_db i CDL/mhmap) jsou
**defaultně OFF** a uživatel je explicitně zapne podle situace.
Důvod: implicitní použití by způsobovalo false hits při:

- disassembly snapshotu z jiného běhu (CDL counters z jiné session)
- ROM monitor + herní symboly v sym_db (kolize jmen)
- raw memory dump bez kontextu k aktuální session

Oba štítky platí pro příští `Disassemble`.

#### Štítek `Symbols`

Pokud je zapnutý, existující symboly v Symbol Browser
([symbols.md](symbols.md)) **přepíší** auto-generated labely. Symbol
z `.lbl` / `.noi` / `.map` / `.sym` souboru s priority pořadím
(LBL > MAP > NOI > SJASMPLUS).

Počet symbolů v rámci aktuálního rozsahu From-To ukáže bublina nad
štítky.

#### Štítek `Heatmap data`

Pokud je zapnutý, data z Memory Heatmap
([memory-heatmap.md](memory-heatmap.md)) slouží k detekci data zón
v rozsahu. Bajt považujeme za "data" pokud
`exec counter == 0 && read counter > 0` (byl čten, ale nikdy
neexekutován).

Souvislé data zóny se v listingu i v exportu renderují jako `DB ...`
(per-dialect: `DB`/`DB`/`.byte`) místo disassembly jako kód.

Stav mhmap nahrávání ukazuje stavový řádek (viz Status bar):
- jantarové `Heatmap data: off (no data)` vlevo - mhmap je vypnutý,
  žádná data
- `Heatmap: with window` / `Heatmap: always` vpravo - aktivní mód

### Copy a Save... (vpravo)

`Copy` zkopíruje výpis do schránky (stejně jako File > Copy to
Clipboard), `Save...` otevře modál Save Disassembly (stejně jako
File > Save... a `Ctrl+S`). Obě tlačítka jsou zakázaná, dokud není nic
vypsáno.

### Bank: CPU

Jen indikátor ve stavovém řádku - export pracuje **vždy s CPU view**
0000-FFFF (= aktuální banking konfigurace). Per-bank export přijde
v budoucí verzi.

## Pruh upozornění

Jantarový pruh pod lištou se objeví, když se po výpisu změní pole
From, To nebo některý štítek:

- změna rozsahu: "The range changed. The listing below still shows
  0x0000-0x00FF." (s rozsahem vypsaného výpisu)
- změna jen štítků: "The Symbols or Heatmap data choice changed. The
  listing below was made with the previous choice."

Tlačítko `Refresh` v pruhu vypíše rozsah z polí (stejně jako
`Disassemble`). Výpis se sám neobnovuje.

## Listing tabulka

| Sloupec | Obsah |
|---------|-------|
| Address | Hex adresa instrukce / data zóny (bez předpony) |
| Bytes | Až 4 bajty opcode (max šířka Z80 instrukce), bez předpony |
| Label | Auto-label nebo sym_db jméno (viz Auto-labely) |
| Instruction | Z80 mnemonika s substituovanými labely (ve formátu knihovny disassembleru, nezávisle na zvoleném dialektu exportu) |

Pro velké rozsahy (až celých 64 KB) tabulka používá ImGuiListClipper
pro vysoký výkon (jen viditelné řádky se renderují).

Klik na řádek ho vybere.

Dokud není nic vypsáno, ukazuje okno místo tabulky text "Nothing
disassembled yet" s tlačítkem `Disassemble`.

### Auto-labely

Konvence prefix + lowercase hex adresa (např. `Sc020`):

| Prefix | Typ | Zdroj |
|--------|-----|-------|
| `S` | Subroutine | `CALL nn`, `CALL cc,nn`, `RST n` |
| `L` | Label | `JP nn`, `JP cc,nn`, `JR d`, `JR cc,d`, `DJNZ d` |
| `D` | Data ref | Paměťové reference (in/out cíl) |
| `W` | Warn | Cíl skoku padá doprostřed jiné instrukce |

**Priorita konfliktů** (vyšší vyhraje při kolizi na adrese):
`WARN (4) > JUMP (3) > SUBROUTINE (2) > DATA (1)`.

**WARN** label označuje pravděpodobně self-modifying code nebo
špatně určený rozsah (= cíl skoku neodpovídá hranicím instrukcí).

**sym_db override**: pokud je zapnutý štítek `Symbols` a sym_db
obsahuje jméno pro cílovou adresu, auto-label se přepíše.

**Barvy návěští** v listingu podle typu: podprogram (`S`) modře, skok
(`L`) zeleně, data (`D`) jantarově, varování (`W`) červeně, jméno
z databáze symbolů bílou.

Výpis použije nejvýš 2048 návěští; při dosažení meze stavový řádek
ohlásí "Only the first 2048 labels are used; narrow the range.".

### Pravý klik na řádek - kontext menu

| Položka | Akce |
|---------|------|
| Set as PC | Nastav PC registr na adresu řádku |
| Set Breakpoint | Přidej execution breakpoint na adresu |
| Copy address | Zkopíruj `%04X` hex string adresy do clipboardu |
| Copy mnemonic | Zkopíruj plný text instrukce do clipboardu |
| Focus to target 0x1234 | Pokud má řádek staticky známý cíl (JP/JR/CALL), přesuň range na target (range_from = target, range_to = target+0xFF, nejvýš 0xFFFF) a re-disassembluj; položka nese adresu cíle |

## Save dialog

Modál **Save Disassembly**. Vyvolán tlačítkem `Save...` v liště,
položkou File > Save... nebo zkratkou `Ctrl+S` (když je okno
fokusováno). Dokud není nic vypsáno, nejde otevřít.

Nahoře věta "Saves the listing shown: 0x0000-0x00FF
(instructions: N)." - modál ukládá **vypsaný výpis**: jeho rozsah, jeho
návěští a tytéž bajty, které ukazuje tabulka (obsah paměti
z okamžiku výpisu), ne rozsah aktuálně zapsaný v polích From a To.

### Assembler (volba dialektu)

Přepínač **Assembler** s volbami pasmo / sjasmplus / sdcc-asz80.
Dialekt platí pro uložený soubor i pro `Copy`.

| Volba | Hex | ORG | DB/DW | Label | IX/IY | Suffix |
|-------|-----|-----|-------|-------|-------|--------|
| pasmo | `0CEh` | `ORG` | `DB`/`DW` | `Sc020:` | `(IX+d)` | `.asm` |
| sjasmplus (default) | `$CE` | `ORG` | `DB`/`DW` | `Sc020:` | `(IX+d)` | `.asm` |
| sdcc-asz80 | `0xCE` | `.org` | `.byte`/`.word` | `Sc020::` | `(d,IX)` (Motorola) | `.s` |

Suffix je přípona, kterou dostane jméno souboru bez přípony (viz
File). Změna dialektu cestu v poli File nemění.

### Options

- **Include ORG directive** - emituj `ORG 0XXXXh` / `ORG $XXXX` /
  `.org 0xXXXX` na začátku souboru (default ON)
- **Include bytes as comments** - za každou instrukcí v komentáři
  výpis hex bajtů (default ON, pomáhá verifikaci round-trip)
- **Uppercase mnemonics** - `LD A,$00` místo `ld a,$00` (default OFF)

### File (cesta + Browse...)

Cesta k cílovému souboru. Pole je editovatelné ručně, nebo přes
tlačítko `Browse...` které otevře souborový dialog (filter dle
dialektu: `.asm,.txt,.*` pro pasmo/sjasmplus, `.s,.txt,.*` pro sdcc).

Pod polem je nápověda "A name without an extension gets .asm." (nebo
`.s` pro sdcc-asz80):

- **přípona zvolená uživatelem zůstane** - např. `listing.txt` se
  uloží jako `listing.txt`
- `.asm` nebo `.s` (podle dialektu) se doplní jen jménu bez přípony

**Existující soubor**: když ručně zapsaná cesta vede k existujícímu
souboru, `Save` se nejdřív zeptá - dialog **Replace File?** s textem
"The file ... already exists. Replace it?" a tlačítky **Cancel** a
**Replace**. Cestu zvolenou souborovým dialogem (ten se na přepsání
ptá sám) se okno znovu neptá.

### Save / Cancel

`Save` (nebo `Enter`) zapíše soubor; výsledek ("Disassembly saved to
...") ukáže stavový řádek okna. `Save` je zakázané, když je pole File
prázdné. `Cancel` (nebo `Esc`, pokud není otevřený souborový dialog)
zavře dialog bez zápisu.

Při chybě zápisu zůstane modál otevřený a chybová hláška je červeně
v jeho patičce (a ve stavovém řádku okna).

Chybové hlášky:
- "Cannot open file - check path and permissions: <cesta>" (open fail)
- "Write failed - disk full or I/O error: <cesta>"
- "Invalid range (From > To)"
- "Selected dialect not supported"
- "Out of memory during export"
- "Unknown error during export (rc=N)"

## Copy to clipboard

Tlačítko `Copy` v liště nebo položka File > Copy to Clipboard. Stejný
výstup jako Save (vypsaný výpis, jeho rozsah, návěští a bajty
z okamžiku výpisu), ale do systémového clipboardu. Dialekt a volby
jsou ty, které jsou nastavené v modálu Save Disassembly. Použij pokud
chceš rychle paste do editoru bez ukládání souboru. Výsledek
("Disassembly copied to clipboard" nebo chyba) ukáže stavový řádek.

## Status bar (dole)

**Vlevo** výsledek poslední akce (uložení, kopie, chyba rozsahu,
mez návěští; úspěch zeleně, chyba červeně), jinak počty vypsaného
výpisu:

```
Instructions: N   Automatic labels: N   Symbols: N   Warnings: N   Heatmap data: off (no data)
```

- **Instructions: N** - počet disassemblovaných instrukcí v rozsahu
- **Automatic labels: N** - počet auto-generated labelů (S/L/D bez
  sym_db override)
- **Symbols: N** - počet labelů z sym_db (jen pokud byl výpis udělán se
  zapnutým štítkem `Symbols`)
- **Warnings: N** - počet WARN labelů
- **Heatmap data: off (no data)** - jen když je zapnutý štítek
  `Heatmap data` a Memory Heatmap nesbírá data

Počty jsou **jantarově**, když jsou varování nebo když je zapnutý
štítek `Heatmap data` a Memory Heatmap nesbírá data.

**Vpravo**:

```
Bank: CPU   0x0000-0x00FF   Heatmap: with window   Export: sjasmplus
```

- **Bank: CPU** - viz Bank: CPU výše
- **rozsah** - rozsah **vypsaného** výpisu (ne rozsah z polí); bez
  výpisu chybí
- **Heatmap: with window** / **Heatmap: always** - aktivní mód mhmap;
  jen když je zapnutý štítek `Heatmap data` a mhmap je zapnutý
- **Export: name** - dialekt exportu; platí jen pro uložení a
  schránku, tabulka je vždy ve formátu knihovny disassembleru

## Klávesové zkratky

| Zkratka | Akce |
|---------|------|
| `Alt+Shift+D` | Toggle okna (otevřít / zavřít) |
| `Ctrl+S` | Otevři Save dialog (okno musí být focused, něco musí být vypsáno) |
| `F5` | Disassemble - vypiš rozsah z polí (okno musí být focused) |
| `Enter` | V Save dialog: ulož |
| `Esc` | V Save dialog: zavři dialog bez uložení (ne když je otevřený souborový dialog) |

## Persistence

Okno si pamatuje konfiguraci napříč restarty emulátoru. Persistence
přes sekci `[DASM_WINDOW]` v `mz<N>.cfg`:

| Klíč | Typ | Default |
|------|-----|---------|
| `range_from` | uint16 | 0x0000 |
| `range_to` | uint16 | 0x00FF |
| `use_symdb` | bool | false |
| `use_cdl` | bool | false |
| `save_dialect` | int (0/1/2) | 1 (sjasmplus) |
| `save_include_org` | bool | true |
| `save_include_bytes` | bool | true |
| `save_uppercase` | bool | false |
| `save_path` | string | `disasm.asm` |

Klíč `use_symdb` odpovídá štítku `Symbols`, `use_cdl` štítku
`Heatmap data`. ImGui ini ukládá zvlášť pozici a velikost okna.

## Reference

- [disassembly.md](disassembly.md) - sekce Disassembled v hlavním
  debug okně (Follow PC, history, sekundární okna #2-#5)
- [symbols.md](symbols.md) - Symbol Browser, formáty .noi / .map /
  .sym (sjasmplus i pasmo) / .lbl
- [memory-heatmap.md](memory-heatmap.md) - Memory Heatmap (mhmap)
  počítadla R/W/X pro CDL detekci
- [breakpoints/](breakpoints/) - smart breakpoints (context menu
  "Set Breakpoint" cílem)

## Externí reference assemblerů

- [pasmo](https://pasmo.speccy.org/) - Julián Albo, classic Z80
  assembler
- [sjasmplus](https://github.com/z00m128/sjasmplus) - aktivní fork
  sjasm, Spectrum/MSX/Next community standard
- [sdcc / sdasz80](https://sdcc.sourceforge.net/) - SDCC toolchain
  pro Z80, syntaxe ASxxxx (Motorola-style IX/IY)
