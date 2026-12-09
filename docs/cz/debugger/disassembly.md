# Disassembly - sekce hlavního debugger okna a sekundární okna

Sekce **Disassembled** v hlavním debug okně + 4 nezávislá sekundární okna
(**Disassembly #2 - #5**) zobrazují disassemblovanou paměť emulátoru.
Hlavní instance má historii a Follow PC zapnutý ve výchozím stavu;
sekundární okna historii nemají a Follow PC mají ve výchozím stavu vypnutý
(v každém z nich jde zapnout).

Hlavní instance je oficiálně **Disassembly #1** - title hlavního debug
okna obsahuje suffix " - Disassembly #1" (např. `MZ-800 Debugger -
Disassembly #1`). V "Show in" submenu i v popupu klikatelného PC v I/O
Ports History se na ni odkazuje jako `Disassembly #1`.

## Hlavička sekce

Místo jednoduchého `SeparatorText("Disassembled")` má sekce jako
hlavičku **nástrojovou lištu**:

```
[(lupa) Address or symbol              ] [(terč)] [(stopky)]
```

- pole s ikonou lupy a zástupným textem "Address or symbol"; zabere
  zbytek šířky hlavičky,
- přepínací tlačítko **Follow PC** (ikona terče, bez textu),
- přepínací tlačítko **T-states** (ikona stopek, bez textu).

Přepínací tlačítka ukazují jen ikonu, stejně jako tlačítka oken v liště
ikon okna Debugger. Zapnuté přepínací tlačítko má plochu výběru a modrou
linku u spodního okraje. Jeho bublina říká jméno, stav (`Follow PC: on`
nebo `Follow PC: off`) a co tlačítko dělá; klávesovou zkratku tato dvě
tlačítka nemají. Bublinu má i pole.

### Šířka a písmo

Hlavička i plocha výpisu se roztahují se šířkou okna (širší okno
nenechá vpravo prázdný pruh). Výchozí šířka okna je 361 px při měřítku
rozhraní 100 % v každém jazyce (hlavička už neobsahuje přeložené texty,
které by okno rozšiřovaly).

Výpis i historie používají neproporcionální písmo ve velikosti 87,5 %
písma rozhraní (14 px při měřítku rozhraní 100 %); poměr je stejný
v každém měřítku rozhraní. Bubliny a nabídky výpisu jsou písmem rozhraní
v plné velikosti.

### Text entry (adresa nebo symbol)

Pole pojme celý přeložený zástupný text a nejméně 16 číslic. Enter
spouští parse:

1. **Hex parser** akceptuje formáty:
   - `0x1234`, `0X1234`
   - `#1234`
   - `1234h`, `01234h`
   - holé hex `1234` (case-insensitive)

2. Pokud hex parse selže, **symbol lookup** v symbol DB
   (case-sensitive). Pokud existuje symbol s daným jménem, použije se
   jeho adresa.

3. Při neúspěchu (= ani hex, ani symbol): pole dostane **červený
   okraj**, text v poli zůstane (uživatel může opravit a zkusit znovu).

Bublina pole uvádí přijímané formáty: hex `1234`, `0x1234`, `1234h`,
`#1234` nebo jméno symbolu.

Po úspěšném parse: focus_addr se nastaví na parsed adresu, buffer se
vyčistí, focus zůstává na entry pro další zadání.

### Přepínací tlačítko "Follow PC"

Per-instance dynamic flag. Pokud true a emu **běží**, instance auto-jumps
focus_addr na aktuální `PC` při každém update.

Zapnutí Follow PC přesune výpis hned na aktuální `PC`, i v pauze. Za
běhu emulace ho znovu vypne klik na řádek a akce skoku (viz oddíl
Auto-disable Follow PC při interakci).

Když se `PC` změní v pauze (F7, F8, Run to Cursor došel na svůj řádek),
výpis zůstane na místě, dokud je `PC` mezi zobrazenými řádky,
a jinak přejde na `PC`. Hlavní okno to dělá vždy; Disassembly #2 až #5
jen se zapnutým Follow PC (bez něj jejich výpis stojí).

| Instance | Default | Persist |
|----------|---------|---------|
| main     | ON      | ano (`disasm_main_follow_pc`) |
| #2-#5    | OFF     | ano (`disasm_extra<N>_follow_pc`) |

Tlačítko lze přepnout v hlavní i sekundárních instancích.

### Přepínací tlačítko "T-states"

Per-instance dynamic flag. Pokud true, render přidá 5. sloupec za MNEM
s počtem T-states instrukce.

| Instance | Default | Persist |
|----------|---------|---------|
| main     | OFF     | ano (`disasm_main_show_tstates`) |
| #2-#5    | OFF     | ano (`disasm_extra<N>_show_tstates`) |

## Horní tabulka - HISTORIE

Renderuje se **jen v hlavní instanci** (sekundární okna ji nemají).

Zdroj dat: ring buffer s 32 záznamy posledních vykonaných instrukcí.
Každý záznam má adresu + až 4 bajty z exec time (= snapshot v okamžiku
CPU fetch, ne live read přes banking switch).

Sloupce identické s dolní tabulkou: ICONS / ADDR / BYTES / MNEM (+
TSTATES pokud je per-instance toggle ON). Řádky jsou obarvené stejně
jako výpis.

Záznam nese i registry CPU **před** instrukcí (AF, BC, DE, HL, IX, IY,
SP, WZ, I, R, IM, IFF1, IFF2). Ukáže je tooltip po najetí myší na
mnemoniku řádku. U zastaveného breakpointu tak jde zjistit, s jakými
hodnotami běželo posledních 32 instrukcí, bez zapnutého cputrack.
Tooltip píše hodnoty v hex s `0x`:

```
Registers before this instruction:
AF=0x1234 BC=0x1234 DE=0x1234 HL=0x1234
IX=0x1234 IY=0x1234 SP=0x1234 WZ=0x1234
I=0x12 R=0x12 IM 1 IFF1=1 IFF2=1
```

Nad prázdnou částí historie (vpravo od sloupců, pod řádky) se místo něj
ukáže tooltip `History of already executed instructions`; nad řádky
tooltip registrů nepřekryje.

Pravé tlačítko na řádku otevře nabídku **Go to This Instruction**: stroj
se vrátí (nebo v minulosti posune) na hranici před tou instrukcí, s jejími
registry a časem. Jde jen v pauze s historií kroku zpět (viz
[replay](../replay.md)).

Historie ukazuje vždy celé řádky (první řádek není uříznutý, ani hned
po otevření). Táhlo mezi historií a dolní tabulkou (proužek se třemi
tečkami) mění počet viditelných řádků historie po celých řádcích, od 1
do 32. Počet se ukládá do konfigurace (klíč `disasm_main_history_rows`,
výchozí 3).

### Režim zaznamenávání (CPU Instruction History)

Kdy se ring buffer historie plní, řídí volba `CPU Instruction History`
(submenu s radiobuttony v menu debug okna). Má čtyři režimy:

| Režim | Kdy se historie nahrává |
|-------|-------------------------|
| `Off` | Nikdy - historie se nezaznamenává (žádná režie). |
| `With Window` | Jen když je debug okno otevřené. |
| `With Debug Window or Breakpoints` (default) | Když je debug okno otevřené **nebo** je aspoň jeden breakpoint enabled. |
| `Always` | Trvale, nezávisle na stavu okna i breakpointů. |

Režim `With Debug Window or Breakpoints` je **nově výchozí** (dříve byl
default `With Window`, tehdy pod popiskem Only With Debug Window). Důvod: historie je pak k dispozici
i bez otevřeného okna v okamžiku, kdy breakpoint zastaví běh - lze se
podívat na posledních 32 instrukcí, které zásahu předcházely. `Off` se
respektuje i při enabled breakpointech (= explicitní vypnutí historie).

**Persistence:** ini modul `DEBUGGER`, klíč `cpuhist_mode` (KEYWORD),
hodnoty `OFF` / `WITH_WINDOW` / `WITH_WINDOW_OR_BP` / `ALWAYS`, default
`WITH_WINDOW_OR_BP`.

Pozn.: Toto je informativní instrukční historie (32 posledních
instrukcí). Pro plnohodnotné tracking logy s časovými razítky a dumpem
paměti viz subsystém cputrack (Settings -> Trace Suite v okně Debugger),
popsaný v [formats/CPU-track_format.md](formats/CPU-track_format.md).

## Dolní tabulka - DISASSEMBLY

Hlavní pracovní oblast. Render disassemblovaných instrukcí od
`focus_addr`, počet řádků závisí na výšce sekce.

Vybraný řádek má plochu výběru a modrý pruh u levého okraje. Řádky
nemají střídavé pozadí.

### Sloupec ICONS (gutter)

Obsahuje branch arrows (vlevo) a BPT + PC ikonu (vpravo).

#### Branch arrows (jen pokud `disasm_show_branch_arrows` ON)

Pro každou JR / JP / CALL / DJNZ / RST instrukci s **fixed targetem** se
vykreslí svislá šipka ze zdroje na cíl (pokud je cíl viditelný). Limit
max 4 paralelní šipky najednou.

Stav cíle:

- **Cíl viditelný v okně** -> plná šipka spojující řádky
- **Cíl mimo okno (vyšší adresa)** -> stub šipka dolů
- **Cíl mimo okno (nižší adresa)** -> stub šipka nahoru
- **Cíl == zdroj** (`JR -2` / `JR $`) -> mini-loop glyph (tight loop)

Barvy:

- **CALL** -> modrá
- **JP / JR / DJNZ / RST** -> šedá
- **Hover** (myš nad zdrojovým nebo cílovým řádkem) -> jantarová

Branch arrows nejsou implementovány pro `JP (HL)`, `JP (IX)`, `JP (IY)`,
`RET`, `RETI`, `RETN` (= bez fixed targetu).

#### BPT a PC ikony

**BPT (levý slot):**

| Stav | Symbol |
|------|--------|
| Aktivní BPT na počáteční adrese | červený plný kruh |
| Deaktivovaný BPT na počáteční adrese | světlý prázdný kruh |
| Aktivní BPT uvnitř instrukce (= addr+1..addr+len-1) | jantarový plný kruh |
| Deaktivovaný BPT uvnitř instrukce | jantarový prázdný kruh |

**PC indikátor (pravý slot):**

| Stav | Symbol |
|------|--------|
| `PC == addr` | zelený trojúhelník |
| `PC` uvnitř instrukce (mid-instruction) | jantarová šipka |

#### Značka pokrytí kódu

Dokud existují data pokrytí kódu, barevná značka vpravo od PC slotu
ukazuje pokrytí adresy: zelená = vykonáno (nebo podmíněná instrukce
s oběma výsledky), žlutá = podmínka vždy splněna, oranžová = podmínka
nikdy splněna, bez značky = nevykonáno. Se značkami je gutter o 3 px
širší (při měřítku rozhraní 100 %). Tooltip řádku dostane sekci Coverage. Vypíná se v `Settings` ->
`Disassembled` -> `Show code coverage` (cfg klíč `disasm_show_coverage`).
Viz [code-coverage.md](code-coverage.md).

### Sloupec ADDR (5 znaků)

Adresa instrukce. Dvě varianty:

- Pokud existuje symbol pro tuto adresu: zobrazí se **jméno symbolu**.
- Jinak: hex `XXXX:`.

Adresa nebo jméno symbolu se kreslí vedlejší barvou textu (šedě).

**PC zvýraznění** se aplikuje **jen na tento sloupec**:

- `PC == addr` -> **zelený text**
- `PC` uvnitř instrukce -> **jantarový text**

Ostatní sloupce řádku (BYTES, MNEM, TSTATES) si drží své vlastní barvy.

### Sloupec BYTES (12 znaků = `XX XX XX XX`)

**2-tone barvení:**

- **Opcode bajty** (= prefix CB/DD/ED/FD + hlavní opcode) -> šedá
  (vedlejší barva textu)
- **Operand bajty** (= immediate hodnoty, displacement) -> **cyan**

Počet operand bajtů se počítá podle typu operandů:

| Typ operandu | Operand bytes |
|--------------|---------------|
| 8-bit immediate, 8-bit relativní offset, IX/IY displacement | 1 |
| 16-bit immediate, 16-bit MEM | 2 |
| 8/16-bit registr, condition, bit index, RST vektor | 0 |

Edge case: instrukce `DD CB d op` / `FD CB d op` (4 bajty) má
displacement uprostřed sekvence, ne na konci. Pro jednoduchost se v
tomto případě všechny 4 bajty kreslí barvou opcode bajtů.

### Sloupec MNEM (15 znaků)

**Kategorické barvení mnemoniky** (= prvního slova) podle typu
instrukce:

| Kategorie | Mnemoniky | Barva |
|-----------|-----------|-------|
| **Flow** | jp, jr, call, ret, reti, retn, rst, djnz, halt | **oranžová** |
| **Stack** | push, pop | světle modrá |
| **Block** | ldi, ldd, ldir, lddr, cpi, cpd, cpir, cpdr | růžová |
| **I/O** | in, out, ini, ind, inir, indr, outi, outd, otir, otdr | fialová |
| **Arith** | add, adc, sub, sbc, inc, dec, neg, cp, daa, and, or, xor, cpl, scf, ccf | žlutá |
| **Bit** | bit, set, res, rlc, rl, rrc, rr, sla, sra, sll, srl, rld, rrd, rlca, rla, rrca, rra | mátově zelená |
| **CPU control** | nop, di, ei, im | šedá (vedlejší barva textu) |
| **Default** | ld, ex, exx, ostatní | barva textu |

**Operandy** (= zbytek mnemoniky za první mezerou) se tokenizují podle
separátorů (`,`, `(`, `)`, ` `, `+`, `-`) a každý token se klasifikuje:

| Token | Klasifikace | Barva |
|-------|-------------|-------|
| `#1234`, `$FF`, `0x12`, `1234h` | hex literál | **cyan** |
| Pure decimal (`123`) | číslo | **cyan** |
| Registr (a, b, ..., bc, hl, sp, ix, iy, ixh/l, iyh/l, af', bc', de', hl') | registr | default |
| Podmínka (nz, z, nc, c, po, pe, p, m) | condition | default |
| Cokoli jiného (= identifikátor) | symbol | **cyan** |

Separátory zůstávají default barvou.

Příklady:

- `ld bc,#0000` -> `ld` default, `bc,` default, `#0000` cyan
- `call MAIN_LOOP` -> `call` oranž, `MAIN_LOOP` cyan (= symbol)
- `jp z,#1234` -> `jp` oranž, `z,` default, `#1234` cyan
- `ld (ix+5),#7` -> `ld` default, `(ix+5),` default, `#7` cyan

### Sloupec TSTATES (volitelný, ~5 znaků)

Aktivuje se per-instance přepínacím tlačítkem "T-states" v hlavičce,
kreslí se šedě (vedlejší barva textu). Format:

- Bezvětvové instrukce -> jediné číslo, např. `4`
- Podmíněné větvení -> `taken/not`, např. `17/10` (CALL cc), `12/7`
  (JR cc), `13/8` (DJNZ), `21/16` (LDIR)

## Right-click context menu

Vyvolá se pravým tlačítkem na řádek dolní tabulky. Pořadí položek:

1. **Položky breakpointů** - podle toho, kolik breakpointů typu PC
   execution, Memory read a Memory write je na adrese řádku:
   - žádný: **Set Breakpoint**
   - jeden: **Remove Breakpoint**, **Disable Breakpoint** / **Enable
     Breakpoint** (ta, která neplatí, je zašedlá), **Edit Breakpoint...**
   - víc: **Show N Breakpoints at 0xXXXX in BP List**, **Quick action
     on...** (viz níž), **Disable all at this address**, **Enable all at
     this address**, **Add another Execution Breakpoint**
2. **Set as PC** - skok emulátoru na tento řádek (= zápis `PC = addr`)
   a přesun výpisu na tento řádek
3. **Focus to <target>** - jen pokud branch s fixed targetem; label
   obsahuje target adresu + symbol pokud existuje, např.
   `Focus to 0xE6DA (CALC_LOOP)`
4. **Focus To...** - otevře dialog pro zadání hex adresy
5. **Focus to PC** - skok dolní tabulky na aktuální `PC`
6. **Focus to register** - submenu s 11 položkami:
   - Primární páry: AF, BC, DE, HL
   - Shadow páry: AF', BC', DE', HL' (oddělené separátorem)
   - Index + SP: IX, IY, SP
   - Label: `BC = 0x1234 (SYMBOL)` (pokud existuje symbol pro hodnotu)
7. **Show in** - submenu s 5 položkami "Disassembly #1..#5":
   - #1 = main, #2-5 = secondary
   - Klik zajistí otevření okna + nastaví focus na adresu řádku
   - Aktuální instance je v menu disabled
8. **Add to bookmarks** - přidá záložku na adresu řádku:
   - User input = symbol jméno pokud existuje, jinak `0xXXXX` hex
   - Comment prázdný (uživatel doplní v okně Bookmarks)
   - Otevře okno Bookmarks pokud bylo zavřené
9. **Edit row** - otevře Inline Assembler (modal dialog) pro úpravu
   instrukce na řádku

Při víc breakpointech na adrese řádku má podnabídka **Quick action
on...** pro každý breakpoint vlastní podnabídku s popiskem `#id Typ -
jméno` (typ stejnými čitelnými jmény jako tooltip řádku: PC execution,
Memory read, ...) a s akcemi Disable, Enable, Edit... a Remove.

Right-click je k dispozici **i za běhu emu**.

## Auto-disable Follow PC při interakci

Aby uživatel mohl manuálně řídit focus za běhu emu, jsou definované
situace, kdy se per-instance `follow_pc` flag automaticky vypne
(= permanentně, persistuje):

| Akce | Chování |
|------|---------|
| **LMB klik na řádek** | Pokud `follow_pc && !is_paused` -> vypnout follow_pc |
| **RMB klik na řádek** (před popup) | Stejně |
| **Focus To...** v context menu | Stejně (auto-disable) |
| **Focus to PC** | Stejně |
| **Focus to register** (11 položek) | Stejně |
| **Focus to <target>** | Stejně |
| **Add form Enter** (text entry) | Stejně |
| **Focus To dialog Apply** | Stejně |
| **Bookmarks LMB / Show in** | Stejně |

**Show in > Disassembly #N** za běhu emulace vypne Follow PC cílového okna,
i když bylo zavřené a mělo Follow PC uložený, takže okno ukáže požadovanou
adresu.

Jen v paused stavu se `follow_pc` zachová (= klik je benigní, focus se
neovlivní).

### Slider drag bypass (dočasný, nemění flag)

Speciální chování pro vertikální slider 0x0000..0xFFFF:

- Pokud uživatel **drží LMB** na slideru a `follow_pc=ON` a emu běží:
  - **Bypass** Follow PC update **po dobu držení** (= focus_addr se
    nepřepisuje na PC)
  - Uživatel může "nakouknout" jinam aniž by se okno hned vrátilo na PC
- Po **uvolnění tlačítka**:
  - Bypass přestane, follow_pc opět aktivně řídí focus_addr
  - Po dalším frame se focus_addr vrátí na aktuální PC

Na rozdíl od ostatních akcí (klik, menu) slider drag flag **nemění** -
po release se Follow PC vrací k normálu.

## Tooltip per řádek

Hover na řádku po ~500 ms zobrazí sjednocený tooltip s těmito sekcemi
(sekce bez dat se vynechají):

### 1. Instrukční info

```
0xE6CA: CD DA E6  call #e6da   <- header (barva textu akcentu, modře)
CALL nn: push PC, PC = nn      <- description z metadat instrukce
T-states: 17                    <- t_states / t_states2
Flags: S Z F5 H F3 P/V N C     <- labels, ovlivněné zelené
```

Header ukazuje adresu s `0x`, bajty a mnemoniku jako ve výpisu.

Pokud pro instrukci není dostupný popis, popis se vynechá.

T-states: pokud není podmíněné větvení, jen jediné číslo. Jinak oba
počty, např. `T-states: 17/10 (taken/not taken)`.

Flagy: 8 labelů `S Z F5 H F3 P/V N C`. Každý label **zelený** pokud je
flag instrukcí ovlivněn, šedý pokud ne.

### 2. Symbol info pro adresu řádku

Jen pokud existuje symbol pro adresu řádku:

```
Symbol: CALC_LOOP
Address: 0xE6CA
Comment: hlavní výpočetní smyčka  <- pokud je
Module: main.asm                   <- pokud je (z .map importu)
```

### 3. Symbol info pro operandy

Jen pokud existuje fixed target (CALL/JP/JR/...) nebo přímý MEM access:

```
Target: 0xE6DA -> CALC_HELPER
Mem: (0x1234) -> SCREEN_BUFFER
```

### Breakpointy na adrese

Jen pokud jsou na adrese řádku breakpointy. Každý breakpoint začíná
číslem, typem s čitelným jménem a stavem, například
`[#3] PC execution  enabled`. Jména typů: PC execution, Memory read,
Memory write, I/O read, I/O write, IRQ, IRQ signal, HW event, SP
threshold, Global condition.

### Pokrytí kódu

Jen když se zobrazují značky pokrytí: stav adresy a u úrovně detail
verze kódu na adrese (buňka, bajty klíče, vykonání, podmínka splněna /
nesplněna). Viz [code-coverage.md](code-coverage.md).

### 4. Edit hints

Šedý dim text:

```
Double-click a row or start typing to open the inline assembler.
Right-click for context menu.
```

### Snapshot strategie

Při prvním hover na řádku se data řádku zkopírují do per-instance
snapshot bufferu. Tooltip drží stable po celou dobu hover, dokud
uživatel nezmění hovered index.

Důvod: při běžícím emu se cache disasm řádků přepisuje každých
~100 ms. Bez snapshot by tooltip blikal s aktualizovanými daty
(mnemonika / T-states / flagy by se měnily v tepu refresh ticku).
Snapshot zachytí řádek deterministicky.

## Hlavní okno debuggeru

Okno má shora dolů nabídkovou lištu (File, Windows, Emulation,
Settings), lištu ikon, výpis (hlavička, historie, výpis, adresní
šoupátko) a stavový řádek. Titulek okna je přeložený (anglicky
`MZ-800 Debugger - Disassembly #1`); dříve uložená poloha a velikost
platí dál. Výchozí velikost při měřítku rozhraní 100 % je 361 krát
538 px; menší než hlavička výpisu okno být nemůže.

### Lišta ikon

Jedna řada ikonových tlačítek hned pod nabídkovou lištou; tooltip
každého tlačítka uvádí akci a její klávesu:

| Tlačítko | Akce | Klávesa |
|----------|------|---------|
| Trojúhelník (play) | Continue (jen v pauze) | `F5` |
| Dvě svislé čárky | Pause (jen za běhu) | `Ctrl + F5` |
| Šipka přes tečku | Step Over (jen v pauze) | `F8` |
| Šipka dolů k tečce | Step Into (jen v pauze) | `F7` |
| Šipka nahoru doleva | Step Out = běh do návratu z rutiny (jen v pauze; potřebuje zapnutý Record v okně Callstack) | `F6` |
| Šipka k čárce | Run to Cursor = na vybraný řádek (jen v pauze, ne když vybraný řádek leží na `PC`) | `F4` |
| Šipka nahoru od tečky | Step Back = vrátit poslední krok (jen v pauze, s historií kroku zpět nebo při přehrávání záznamu; viz [replay](../replay.md)) | `Shift + F7` |
| Šipka dolů (nabídka) | ostatní zpětné příkazy: Reverse Continue, Step Back Over, Step Back Out, Run Back to Cursor | `Shift + F5`, `F8`, `F6`, `F4` |

Zakázané tlačítko tooltip ukazuje dál. Přepínače oken Breakpoints,
Memory Browser a Disassembler jsou ve stavovém řádku.

### Stavový řádek

Vlevo kontrolka a stav emulace: `Paused` (jantarová), `Running` nebo
`Running at max speed` (zelená). Po File > Load MZF into RAM... ukazuje
i výsledek, například
`Paused  |  Loaded GAME.mzf: 0x1200-0x2FFF, 7680 B, exec 0x1200`, nebo
`Not loaded: GAME.mzf` (příčinu uvádí dialog chyby). Po načtení ukáže
tooltip levé části celý výsledek (například `GAME.mzf was loaded into
RAM: 0x1200 to 0x2FFF (7680 bytes), start address 0x1200. The program
was not started.`); jinak se text, který se nevejde, zkrátí a celý ho
ukáže tooltip.

Vpravo za svislou čarou jsou tři malé přepínače oken; tooltip každého
uvádí okno a jeho klávesu:

| Přepínač | Okno (otevře / zavře) | Klávesa |
|----------|-----------------------|---------|
| Kroužek s tečkou | Breakpoints | `Alt + B` |
| Mřížka | Memory Browser | `Alt + E` |
| Dokument s kódem | Disassembler | `Alt + Shift + D` |

Přepínač otevřeného okna má podklad a modrou linku u spodní hrany.

### Nabídka File

- **Load MZF into RAM...** - otevře souborový dialog pro soubor MZF
  (`.mzf`, `.m12` nebo všechny soubory) a načte program do paměti na adresu načtení z jeho
  hlavičky, bez spuštění: registry CPU (i PC), mapování paměti, zařízení
  a pauza zůstanou, jak byly. Funguje za běhu emulace i v pauze. Úspěšné
  načtení ohlásí jen stavový řádek: soubor, rozsah adres, velikost
  a adresu spuštění (`Loaded GAME.mzf: 0x1200-0x2FFF, 7680 B, exec
  0x1200`, celá věta v jeho tooltipu); dialog se neotevře. Dialog se
  otevře jen tehdy, když se soubor nenačetl, a řekne proč (nebyl vybrán žádný soubor, soubor nejde
  otevřít nebo jeho hlavička není platná, tělo se nenačetlo, emulátor
  požadavek odmítl při záznamu vstupů, emulátor požadavek nepřevzal). Totéž načtení mají klienti MCP jako `media_load_mzf`.
- **Hide** (`Alt + D`) - zavře okno debuggeru.

### Nabídka Windows

Stejné položky jako nabídka Debugger hlavního okna bez první položky
(okno Debugger je už otevřené): DBG Workplace (která okna se otevírají
a zavírají spolu s oknem Debugger) a položky, které otevírají okna
ladění (CPU Registers, okna zásobníku, Callstack (experimental), CPU
Profiler, Breakpoints, Variables, Watch,
okna paměti, Disassembler, Disassembly #2 až #5, Symbols, Bookmarks, I/O
Ports, Bus Map, Events, okna stavu čipů a úložišť). Dřív se nabídka
jmenovala DbgTool.

### Nabídka Emulation

Reset (`F12`), Max Speed (`Alt + M`), Pause Emulation (`Alt + P`)
a Forced Full Screen Refresh (`Ctrl + R`).

### Nabídka Settings

CPU Instruction History, CDL, Trace Suite, Disassembled (šipky skoků,
pokrytí kódu) a Screen (automatické překreslení obrazovky emulátoru).
Číselná pole v Trace Suite (`Max size [MB]`, `Chunk [MB]` a rozsah PC
`lo (hex)` / `hi (hex)` u CPU Track) berou hodnotu už při psaní; Enter
není potřeba a zavření nabídky hodnotu nechá (dřív se hodnota bez
Enteru ztratila). `Esc` v poli vrátí hodnotu z doby před úpravou. V All
channels je pole prázdné se zástupným textem `mixed`, když má pět kanálů
různé hodnoty; číslo napsané do něj platí pro všechny. Dialogy Set
directory... se otevírají uprostřed okna Debugger a zavřou se se
zavřením okna.

### Dialog Inline Assembler

Otevře ho dvojklik na řádek, Enter nebo psaní ve výpisu, nebo Edit row
v kontextové nabídce. Řádky `Address (hex)` a `Instruction`; Enter
v adrese přejde do instrukce, Enter v instrukci ji zapíše do paměti
a adresu posune za ni (dialog zůstane otevřený pro další instrukci).
Jména symbolů v instrukci se nahradí jejich adresou. Zápis se ověří
zpětným čtením paměti: když paměť bajty nepřijme (ROM, nepřipojená
adresa), dialog to napíše vedle tlačítek (například
`0x0000 is read-only memory, nothing written`) a adresa i instrukce
zůstanou. Tlačítka Help, Cancel, Apply. `Esc` zavře dialog, ne okno
Debugger pod ním.

**Help** otevře nad dialogem nápovědu Z80 Inline Assembler Help: zápisy
čísel (`0x...`, `#...`, `%...`, desítkově), značky operandů (`#`, `@`,
`$`, `%`) a seznam podporovaných instrukcí. Texty jsou přeložené (zápisy
čísel a instrukce ne). `Esc`, tlačítko Close i křížek zavřou jen
nápovědu; dialog zůstane otevřený.

### Dialog Focus To

Otevře ho Focus To... v kontextové nabídce řádku. Pole `Address (hex)`
(4 hex číslice, předvyplněná poslední hodnota) s roletkou naposledy
použitých adres (jen když už nějaká adresa byla použita); Enter nebo Apply posune výpis na adresu, Cancel nebo
`Esc` dialog zavře beze změny.

## Sekundární okna Disassembly #2 - #5

Aktivace přes top menu **Debugger -> Other disassembly -> Disassembly
#N**. Default closed. Pozice a velikost se pamatuje přes `imgui.ini`,
visibility se neserializuje. Titulek okna je přeložený; dříve uložená
pozice a velikost platí dál.

Každé okno hostuje samostatnou instanci pohledu vytvořenou bez horní
tabulky historie. Lazy create při prvním otevření, lazy destroy při
zavření.

Výchozí velikost: 361 krát 343 px při měřítku rozhraní 100 %, stejně
v každém jazyce. Nejmenší šířka okna pojme hlavičku.

### Klávesy v okně

Sekundární okna jsou okna nástrojů jako ostatní:

- `Esc` okno zavře (ne při psaní do pole adresy a ne, když `Esc` zavírá
  nabídku).
- Globální klávesové zkratky emulátoru fungují, když má okno fokus.
- `F5` Continue, `Ctrl + F5` Pause; v pauze `F8` Step Over, `F7` Step
  Into a `F4` Run to Cursor na vybraný řádek **tohoto** okna (ne, když
  vybraný řádek leží na `PC`). Platí stejná pravidla jako v okně
  Debugger: ne s drženým `Alt` a ne pod otevřenou nabídkou.

### Per-instance state

| State | Persistence | Klíč v cfg |
|-------|-------------|------------|
| focus_addr | ano | `disasm_extra<N>_focus` |
| follow_pc | ano | `disasm_extra<N>_follow_pc` |
| show_tstates | ano | `disasm_extra<N>_show_tstates` |
| selected_row | ne | - |
| visible_rows | ne (= podle aktuální výšky okna) | - |
| Pozice/velikost okna | ano | imgui.ini |

### Sdílené globální stavy

- Memory snapshot (cache rebuild čte aktuální banking)
- Symbol DB
- Breakpoints (BPT v jakémkoli okně se projeví ve všech)
- Globální toggle pro branch arrows
- Refresh tick

## Klávesová navigace

Klávesy výpisu platí, když má okno výpisu fokus kdekoli (výpis,
historie, hlavička, šoupátko; tedy i po kliknutí do hlavičky). Neplatí
při psaní do pole adresy, pod otevřenou nabídkou nebo dialogem a s
drženým `Alt`. Enter, kterým se vybere položka nabídky (například
Show in > Disassembly #3 nebo Windows > Bus Map), do výpisu nedojde.

| Klávesa | Akce |
|---------|------|
| Šipka dolů / nahoru | posun výběru o řádek; na okraji se posune obsah (dolů o délku první instrukce, nahoru o 1 bajt) |
| PgDown | adresa posledního viditelného řádku přijde nahoru |
| PgUp | zpět přesně tam, kde byl výpis před PgDown (pamatuje si až 32 kroků); jinak výš o tolik bajtů, kolik zabírá viditelná stránka |
| Home, Ctrl + PgUp | focus_addr = 0x0000 |
| End, Ctrl + PgDown | focus_addr = 0xFFF0 |
| Enter | otevře Inline Assembler s řádkem (stejné jako double-click) |
| A B C D E H I J L N O P R S X (bez Ctrl a Win) | otevře Inline Assembler s tímto prvním znakem |

Kolečko myši nad výpisem i nad šoupátkem funguje jako šipky.

### Adresní šoupátko

Šoupátko vpravo je svislé šoupátko přes výšku historie i výpisu: nahoře
0x0000, dole 0xFFFF. Tah přímo nastaví adresu prvního řádku
(`focus_addr`). Při držení za běhu se Follow PC neuplatní; po puštění
výpis zase sleduje `PC` (viz oddíl Slider drag bypass).

Šoupátko má barvy rozhraní (tmavá drážka, šedý jezdec, při tahu modrý);
jeho šířka roste s měřítkem rozhraní.

## Persistence (souhrn cfg klíčů)

Modul `DEBUGGER`:

| Klíč | Typ | Default | Popis |
|------|-----|---------|-------|
| `disasm_show_branch_arrows` | bool | true | Globální toggle pro branch arrows |
| `disasm_show_coverage` | bool | true | Globální toggle pro značky pokrytí kódu |
| `disasm_main_follow_pc` | bool | true | Hlavní okno Follow PC |
| `disasm_main_show_tstates` | bool | false | Hlavní okno T-states sloupec |
| `disasm_main_history_rows` | unsigned | 3 | Hlavní okno počet viditelných řádků historie (1..32) |
| `disasm_extra<N>_focus` | uint16 | 0 | Sekundární okno N (2..5) focus |
| `disasm_extra<N>_follow_pc` | bool | false | Sekundární okno N Follow PC |
| `disasm_extra<N>_show_tstates` | bool | false | Sekundární okno N T-states |
| `cpuhist_mode` | KEYWORD | `WITH_WINDOW_OR_BP` | Kdy plnit ring buffer historie (viz Horní tabulka - HISTORIE) |

Layout (pozice / velikost) řeší ImGui samostatně přes `imgui.ini`.
Počet viditelných řádků historie se ukládá do cfg klíče
`disasm_main_history_rows`.

Klíče se zapisují do souboru nastavení (sekce `[DEBUGGER]`) při ukončení
emulátoru a čtou se při dalším startu. Hlavní okno si hodnoty převezme
při prvním vykreslení; okna Disassembly #2 až #5 při otevření okna (okno
otevřené přes **Show in** ukáže požadovanou adresu místo uložené). Soubor
nastavení bez těchto klíčů dá výchozí hodnoty z tabulky. Verze do 2.0.7
včetně klíče `disasm_main_*` a `disasm_extra<N>_*` nezapisovaly ani
nečetly, každý start tedy začínal s výchozími hodnotami.

## Známá omezení

1. **DDCB/FDCB byte coloring** - 4-bajtové instrukce s displacement
   uprostřed mají všechny bajty barvou opcode bajtů (= raritní instrukce,
   nepokryté).

2. **Race UI <-> emu vlákno na banking switch** - cache rebuild čte
   100 bajtů smyčkou. Mezi bajty může emu vlákno přepnout mapping (např.
   ROM_E000 <-> PROHIBITED) -> buffer obsahuje smíchané bajty z různých
   bank stavů. Disassemblace z bufferu pak vrátí konzistentní výsledek
   v rámci jednoho rebuild ticku, ale **mezi rebuilds** (= ~100 ms apart)
   se může výsledek různit.

3. **Mapped ports na 0xE000-0xE008 v MZ-700 mode** - PIO 8255 a GDG
   memop pro DMD status nerespektují debug flag, takže debug read na
   tyto adresy modifikuje stav chipů. CTC8253 flag respektuje. Pro
   disasm scan na 0xE6D0+ (= rom_e000_efff, addr_low > 0x0F) side effect
   není vyvoláván.

4. **Inline Assembler je modální** - dokud je otevřený, výpis ani jiná
   okna vstup neberou; jeho Help se otevírá nad ním.

5. **Disassembly #1 = main** - v "Show in" submenu položka #1 cílí na
   hlavní debug okno. Pokud je hlavní okno zavřené, klik ho otevře.

## Vazba na další panely

- **Breakpoints** - BPT ikony v ICONS gutteru, context menu pro
  set/remove/enable/disable. Detaily v
  [breakpoints/README.md](breakpoints/README.md).
- **Symbols** - resolve symbol jména v hlavičce text entry, ADDR
  sloupec, MNEM operand tokenizace, context menu "Add to bookmarks".
  Detaily v [symbols.md](symbols.md).
- **Bookmarks** - context menu "Add to bookmarks" + Bookmarks LMB
  vrací focus zpět do hlavní instance. Detaily v
  [bookmarks.md](bookmarks.md).
- **I/O Ports History** - tlačítko PC v panelu detailu události otevírá
  disasm v zadaném slotu. Detaily v [io-ports.md](io-ports.md).
- **Callstack** - klik v Callstack řádku otevírá disasm na `Call` nebo
  `Target` adrese.
