# Breakpointy - dokumentace

Tato složka obsahuje uživatelskou dokumentaci k breakpoint subsystému
emulátoru mz800emu. Cílem subsystému je poskytnout "smart" breakpointy,
které jsou víc než klasický PC stop - mají typový aparát (memory access,
I/O, IRQ, HW event, ...), match módy (single / range / mask), volitelnou
condition expression a action mini-DSL.

## Co breakpointy umí

- 9 BP typů (PC_EXEC, MEM_R, MEM_W, IORQ_R, IORQ_W, IRQ, HW_EVENT,
  SP_THRESHOLD, GLOBAL, IRQ_SIG) - viz `types.md`
- Match módy SINGLE / RANGE / MASK pro adresové, portové a bank fieldy -
  viz `match-modes.md`
- IORQ port mode 8BIT / 16BIT - viz `match-modes.md`
- IRQ post-dispatch filter s IM mode discriminator + IM 2 vector / ISR
  filter + IM 0 RST opcode mask - viz `irq-filter.md`
- IRQ_SIG pre-dispatch peripheral source filter - viz `irq-sig.md`
- HW_EVENT vocabulary 28 events ve 4 kategoriích + trigger conditions -
  viz `hw-events.md`
- Condition expression evaluator se signed 32-bit aritmetikou, CPU
  registry, flagy, shadow regs, memory deref, I/O port read, $vars -
  viz `expression-syntax.md`
- Action mini-DSL s 11 příkazy (log, set, poke, $var, if, enable,
  disable, mark, ...) - viz `action-dsl.md`
- Persistence v JSON `.bpt` formátu s tolerancí starších souborů -
  viz `persistence.md`
- Live test - zkouška výrazu s reálným CPU kontextem - viz
  `test-eval.md`

## Mapa dokumentů

| Soubor | Popis | Otevřete když |
|--------|-------|---------------|
| `README.md` | tento soubor (orientace) | poprvé |
| `types.md` | katalog 9 BP typů, feature matrix, decision tree | vyberete typ pro nový BP |
| `match-modes.md` | SINGLE / RANGE / MASK + IORQ port_mode + SP WINDOW | nastavujete adresový rozsah / mask |
| `expression-syntax.md` | gramatika condition expression | píšete podmínku do `condition` |
| `action-dsl.md` | příkazy action mini-DSL | píšete skript do `action` |
| `hw-events.md` | 28 HW events vocabulary + trigger conditions | typ HW_EVENT |
| `irq-filter.md` | post-dispatch IRQ filter (IM mode + vector + ISR + RST) | typ IRQ |
| `irq-sig.md` | pre-dispatch peripheral source filter | typ IRQ_SIG |
| `persistence.md` | `.bpt` JSON schema + BC tabulka | editujete `.bpt` ručně / migrujete |
| `groups.md` | BP skupiny (hierarchie + cascade enable + drag-drop) | organizujete BPs do skupin |
| `test-eval.md` | Live test (real ctx) | testujete výrazy před uložením |
| `vars.md` | `$vars` user variables (storage, action, expression, file ops, UI panel) | používáte `$name` v podmínkách / akcích |

## Quick-start - vytvoření prvního BP

1. Otevřete Breakpoints okno (klávesa Alt+B nebo menu).
2. Nejrychlejší cesta ke klasickému PC breakpointu: do pole adresy v
   liště napište hex adresu a stiskněte Enter nebo `Add`. Vznikne
   breakpoint `PC_EXEC` s automatickým jménem.
3. Pro jakýkoli jiný breakpoint stiskněte v liště `New...` (nebo pravým
   tlačítkem myši "Add Breakpoint Event..."). Otevře se editor
   `New Breakpoint`. Na záložce `Trigger` nastavte:
   - **Type** - vyberte typ ze seznamu (default `PC_EXEC` = klasický
     PC breakpoint). Viz `types.md` pro popis ostatních typů.
   - **Address** (nebo Port / Event / SP threshold) - závisí na typu.
     Nový breakpoint má adresu `0x0000`.
   - **Match mode** - Single (default) / Range / Mask. Pro Range
     vyplňte řádek `End address`, pro Mask řádek `Mask`.
4. Volitelně na dalších záložkách:
   - `Condition`: **Condition (expression)** - volitelný výraz, BP fire
     jen pokud vrátí non-zero - viz `expression-syntax.md`.
     **Hit count** - trigger až po N. hitu (0 = každý hit).
     **Skip count** - skip prvních N hitů.
   - `Action`: **Mode** - přepínač Stop / Log only / Custom.
     - Stop = klasický breakpoint, zastaví emulátor.
     - Log only = jen vypíše do TTY a pokračuje (ekvivalent action
       string `log "BP <jmeno>"`).
     - Custom = zpřístupní pole pro skript - viz `action-dsl.md`.
   - `Name and group`: **Name** - volitelné; při zapnuté volbě
     `Auto-generated name` se jméno vytvoří automaticky podle adresy
     (např. `Addr: 0x1234`).
5. Stiskněte OK (nebo Enter). BP je okamžitě aktivní.
6. BP persist do `.bpt` souboru při exitu (pokud `auto_save = 1` v
   konfiguraci) nebo manuálně položkou `File` -> `Save`.

## Okno Breakpoints

Otevírá se z menu nebo zkratkou Alt+B. Výchozí velikost
1080x520. Klávesa Esc okno zavře.

### Layout

Okno má shora dolů:

1. **Nabídkovou lištu** s nabídkami `File` a `Settings`.
2. **Lištu nástrojů**: pole adresy s tlačítkem `Add`, tlačítko `New...`,
   filtr a volbu `Enabled only`.
3. **Levý panel** se seznamy `Type` a `Groups` a vpravo od něj **pohled**
   (strom nebo tabulku podle zvoleného řádku levého panelu).
4. **Stavový řádek**: vlevo výsledek posledního uložení nebo načtení
   (např. `Saved to <soubor>`, `Loaded N breakpoints from <soubor>`;
   chyba je červeně), vpravo `N breakpoints, M groups`.

### Nabídky

| Položka                        | Akce |
|--------------------------------|------|
| `File` -> `Load Default`       | Nahradí všechny breakpointy obsahem výchozího souboru |
| `File` -> `Save`               | Uloží do výchozího souboru (prázdný stav soubor také přepíše) |
| `File` -> `Load...`            | File dialog, nahradí všechny breakpointy obsahem zvoleného souboru |
| `File` -> `Save As...`         | File dialog (extension `.bpt`) |
| `File` -> `Hide` (Alt+B)       | Skryje okno |
| `Settings` -> `Auto Load`      | Načtení výchozího souboru při startu |
| `Settings` -> `Auto Save`      | Uložení do výchozího souboru při ukončení |
| `Settings` -> `Default BPT file...` | Volba výchozího souboru |
| `Settings` -> `Groups First`   | Ve stromu `All` jsou skupiny před breakpointy |

`Load Default` a `Load...` se ptají ("Replace All Breakpoints?",
potvrzení `Replace`), když existuje aspoň jeden breakpoint nebo
skupina. Načtení nahradí breakpointy, skupiny i proměnné.

### Lišta nástrojů

- **Pole adresy** má uvnitř předponu `0x` a zástupný text `address`;
  přijímá jen hex číslice. Tlačítko `Add` nebo Enter v poli přidá
  breakpoint `PC_EXEC` na zadané adrese s automatickým jménem. Bez
  platné adresy je `Add` zakázané.
- **`New...`** otevře editor nového breakpointu (libovolný typ,
  podmínka, akce).
- **Filtr** se zástupným textem `Filter by label, condition or target`
  hledá podřetězec ve jméně, v podmínce a v cíli bez ohledu na velikost
  písmen. Vpravo v poli je počet `zobrazeno / celkem`, u neprázdného
  filtru křížek, který text smaže.
- **`Enabled only`** ukáže jen povolené breakpointy.

Filtr a `Enabled only` fungují v typových pohledech a v pohledu skupiny.
Ve stromu `All` a v tabulce `Groups` jsou zakázané (ukazuje se vše).

### Levý panel

Seznam **`Type`** má řádky `All`, `EXEC`, `Memory`, `I/O`, `IRQ`,
`Events`, `Misc` a `Groups`, každý s počtem položek. Klik na řádek
přepne pohled vpravo.

Pod ním je seznam **`Groups`**: řádek `(root)` a uživatelské skupiny,
každá s počtem přímých členů a se zaškrtávátkem povolení. Vnořené
skupiny jsou odsazené. Klik na skupinu ukáže tabulku breakpointů, které
jsou přímo v ní (`(root)` = breakpointy mimo skupiny).

### Pohledy

| Řádek levého panelu | Pohled |
|---------------------|--------|
| `All` | Strom skupin a breakpointů (viz `groups.md`): tah myší do skupiny, na prázdnou plochu = do kořene; breakpoint pod vypnutou nadřazenou skupinou je přeškrtnutý |
| `EXEC`, `Memory`, `I/O`, `IRQ`, `Events`, `Misc` | Tabulka breakpointů daného typu |
| `Groups` (v seznamu `Type`) | Tabulka skupin |
| skupina nebo `(root)` | Tabulka breakpointů, které jsou přímo ve skupině |

Tabulka breakpointů má sloupce: (povoleno), `ID`, `Own`, `Type`,
`Group`, `Label`, `Target`, `Condition`, `Hits`. Tabulka skupin má
sloupce: (povoleno), `ID`, `Name`, `Parent`, `Breakpoints`.

Dvojklik na řádek otevře editor položky. Naposledy zasažený breakpoint
má zvýrazněný podklad, dokud emulace nepokračuje.

**Prázdné stavy.** Bez breakpointů je místo pohledu text `No
breakpoints yet` s tlačítkem `New Breakpoint`. Když filtrem neprojde
žádný řádek, je tam text `No breakpoints match the filter.` s tlačítkem
`Clear Filter`. Prázdná tabulka skupin nabízí tlačítko `New Group`.

### Kontextové nabídky a mazání

Pravé tlačítko myši v pohledu otevře kontextovou nabídku (`Add
Breakpoint Event...`, `Add Group...`, `Edit row...`, `Unparent`,
`Delete ...`, `Delete All`; ve stromu navíc `Expand All` a `Collapse
All`). `Unparent` je i v nabídce tabulky skupin. Přehled položek je v
`groups.md`.

| Akce | Dotaz |
|------|-------|
| Smazání jednoho breakpointu | bez dotazu |
| Smazání prázdné skupiny | bez dotazu |
| Smazání skupiny s obsahem | "Delete Group?" |
| `Delete All` | "Delete All Breakpoints?" (maže i proměnné) |

Klávesa Delete maže vybraný řádek stejně jako položka nabídky.

### Vazba na Disassembly

Položka kontextové nabídky disassembleru `Show N Breakpoints at 0x....
in BP List` (na adrese s víc breakpointy) otevře okno Breakpoints v
pohledu `EXEC` s adresou ve filtru.

## Editor breakpointu a skupiny

Editor je samostatné okno. Otevírá se z okna Breakpoints (`New...`,
dvojklik, kontextová nabídka) i odjinud (Disassembly, I/O Ports, Bus
Map, ...) a na okně Breakpoints nezávisí: ukáže se i tehdy, když je okno
Breakpoints zavřené, a jeho zavření editor neskryje.

Titulek je `New Breakpoint`, `Edit Breakpoint #N`, `New Group` nebo
`Edit Group <jméno>`; při neuložených změnách je za ním hvězdička.

### Hlavička a záložky (breakpoint)

V hlavičce je zaškrtávátko `Enabled`. U existujícího breakpointu je
vpravo `Hits` s počtem zásahů a tlačítko `Reset`, které počítadlo
vynuluje.

| Záložka | Obsah |
|---------|-------|
| `Trigger` | `Type`, řádky podle typu (viz `types.md`), oddíl `Live test` (viz `test-eval.md`) |
| `Condition` | `Condition (expression)`, `Edge-triggered`, `Hit count`, `Skip count` |
| `Action` | `Mode` (Stop / Log only / Custom) a text akce |
| `Name and group` | `Group`, `Auto-generated name`, `Name`, `Text color`, `Background color` |

Záložka, na které je neplatné pole, má u jména červenou tečku.

Řádky záložky `Trigger` podle typu:

| Typ | Řádky |
|-----|-------|
| PC_EXEC, MEM_R, MEM_W | `Zone`, `Address`, `Match mode`, `End address` / `Mask`; v zóně MMEXT_BANK navíc `Bank ID`, `Bank match mode`, `End bank` / `Bank mask`, `Address as` (řádek `Address` se při volbě `Bank offset` jmenuje `Offset`) |
| IORQ_R, IORQ_W | `Port mode`, `Port`, `Match mode`, `End port` / `Mask` |
| HW_EVENT | `Event`, `Trigger`, `Parameter` |
| SP_THRESHOLD | `SP threshold` (v režimu Window `Lower bound`), `Mode`, `Upper bound` |
| IRQ | `IM modes`, `IM 0 RST filter`, `IM2 vector`, `Vector match mode`, `Vector end` / `Vector mask`, `IM2 ISR`, `ISR match mode`, `ISR end` / `ISR mask` |
| IRQ_SIG | `Sources` |

- Hex pole mají předponu `0x` uvnitř pole (i `Bank ID` a `End bank`).
- `Match mode` je přepínač `Single` / `Range` / `Mask`. Řádek pod ním je
  vidět vždy: v režimu Mask je to maska, jinak konec rozsahu, který je
  v režimu Single zakázaný. Okno tak s režimem nemění výšku.
- Řádek, který se zvoleného nastavení netýká (`Trigger` a `Parameter`
  u událostí, `Upper bound` v režimu Single), je zakázaný.
- `IM 0 RST filter` je řada přepínacích tlačítek `0x00` až `0x38`.

**Automatické jméno.** Při zapnuté volbě `Auto-generated name` je pole
`Name` zašedlé a ukazuje jméno ve tvaru, jaký breakpoint dostane
(`Addr: 0x1234`). Jméno, které jste napsali dřív, se nezahodí - po
vypnutí volby je v poli zpět.

### Editor skupiny

Zaškrtávátko `Enabled (cascade)`, `Name`, `Text color` a `Background
color`. U existující skupiny je dole počet přímých členů.

### Patička, klávesy a chyby

- Tlačítka `Cancel` a `OK`. Enter potvrzuje jako `OK` (ve víceřádkovém
  poli podmínky a akce vkládá řádek), Esc zavírá jako `Cancel`.
- Esc, `Cancel` i křížek okna se při neuložených změnách ptají
  ("Discard and close?").
- Když je `OK` zakázané, je vlevo v patičce důvod, např. `End address
  must not be lower than Address.`, `Select at least one source.`,
  `Select an event.` nebo `Name must not be empty.`
- Chyba v zápisu podmínky nebo akce uložení neblokuje (breakpoint se
  chová jako bez podmínky, resp. bez akce), editor ale zůstane otevřený
  na záložce s chybou; hláška je pod polem.
- Když emulátor na uložení neodpoví včas, editor zůstane otevřený, změny
  se neztratí a v patičce je hláška `Not saved: ...`.

## Architektura - vysoká úroveň

### Datový model

Centrální struktura breakpointu obsahuje všechny fieldy pro všech
9 typů. Pole nepoužívaná pro daný typ se ignorují (typicky zůstávají
na default). Hlavní kontejner obsahuje pole breakpointů a pole skupin
(hierarchie).

### Per-typ enforcement

Každý BP typ má vlastní enforcement hook v emu vrstvě:

| Typ | Volá se z |
|-----|-----------|
| PC_EXEC | hot loop pre-instruction |
| MEM_R | CPU read v debugger active mode (jen data reads - viz filtrace M1 fetch níže) + `[addr]!` deref ve výrazu; čtení samotným debuggerem nefiruje |
| MEM_W | CPU write v debugger active mode + STMT_POKE; zápis samotným debuggerem nefiruje |
| IORQ_R | CPU port read |
| IORQ_W | CPU port write |
| IRQ | po Z80 INT dispatch (POST-dispatch) |
| IRQ_SIG | PRE-dispatch (edge detection na INT bus) |
| HW_EVENT | hook sites v emu (vsync, ctc, palette, ...) |
| SP_THRESHOLD | hot loop po SP změně |
| GLOBAL | per-instruction (default OFF) |

Hot path optimalizace: před voláním enforce funkcí caller testuje
per-typ aktivní flag (default false = zero overhead v default OFF
stavu). HW_EVENT navíc per-event flag.

### MEM_R / MEM_W hook semantics (důležité)

Hooky MEM_R a MEM_W jsou volány **PŘED** samotným memory access (čtením
/ zápisem). Condition může číst "starou" hodnotu přes `[addr]`
no-side-effect deref.

To znamená:

- **Akce nemůže substituovat zapisovanou hodnotu.** Pro MEM_W: `value`
  je input (= co BUDE zapsáno), nelze přepsat zpětnou vazbou.
- **Original write proběhne vždy** po návratu z enforce hooku, bez
  ohledu na akci.
- Pokud akce `poke <addr> <value>` zapíše na **stejnou adresu**, je to
  **separátní memory write volání** - proběhne v rámci akce, pak se
  vrátí kontrola a CPU dokončí původní write (= efektivně přepíše
  hodnotu z `poke` zpět na CPU value).
- Pro skutečné "intercept and modify" semantics by byl potřeba
  write-back přes pointer; aktuální verze breakpoints to neumí.

### MEM_R fire jen na data reads (filtrace M1 fetch)

CPU read rozlišuje 2 typy přístupu (reuse z CDL recording klasifikace):

- **X (eXecute)** - bajt patřící právě dekódované instrukci: M1 opcode
  fetch, M1 prefix opcode (DD/FD/ED/CB) uvnitř téže instrukce, sekvenční
  immediate operand bajt.
- **R (data Read)** - jakýkoliv jiný read (např. `LD A,(HL)`,
  `LD A,(nn)`, `POP`, `IN A,(C)` data fetch, ...).

**MEM_R BP fire jen pro `access_kind == R`.** Bez filtrace by každá
instrukce vyvolala MEM_R fire pro každý opcode/operand byte (= spam,
typicky 2-4x per instrukce), což znehodnocuje BP type pro use-case
"chci vědět kdy program čte data z X".

Filtrace platí **jen v CPU read path**. Deref `[addr]!` ve výrazu nemá
M1 koncept a fire vždy (= manuální čtení by nemělo být filtrováno);
`[addr]` bez `!` nefiruje.

Pozor: instruction fetch z mid-instruction adresy (= např.
self-modifying code, ROM banking během dekódování) je teoreticky stále
X, dokud byte_position nepřekročí limit a addr navazuje. Pro běžný
kód není problém.

### `poke` self-write rekurze (pozor)

`poke` v action handleru vyvolá memory write, což může reentrovat
enforce vrstvu. Pokud BP MEM_W na adrese X má action `poke X, Y`:

1. CPU začne zápis na X -> hook fire -> action eval
2. Action `poke X, Y` -> memory write -> hook ZNOVU
3. Druhé volání hook s `value = Y` -> condition stále match -> action ZNOVU

**Re-entry guard** používá globální depth counter s limitem 4 úrovní.
Po překročení vypíše warning na stderr a action skipuje. Emulátor
pokračuje bez stack overflow, ale uživatel se dozví, že má run-away
rekurzi.

**Mitigation patterns** (= preferované, mimo guard):

- `poke` na **jinou adresu** (= write side-effect mimo trigger addr):
  bezpečné, žádná rekurze.
- `disable_self` v action **PŘED** `poke X, Y`: po prvním fire BP se
  vypne, recursive trigger nezafire.
- Condition expression chytá self-write: např. `Value != 42` v condition
  + action `poke Address, 42` -> po prvním poke je hodnota 42, condition
  nepasuje, recurse exit.

Pro MEM_R je analogie symetrická (= action `poke` write na MEM_R
sledovanou adresu fire MEM_W hook, ne MEM_R, ale pozor na MEM_R
recursive read přes condition `[addr]`).

### Match modes

Pro 16-bit fieldy (PC, MEM addr, IO port) i 8-bit (bank ID) se
používají match módy SINGLE / RANGE / MASK. Semantika v
`match-modes.md`.

### Condition expression + Action DSL

Sdílený expression evaluator podporuje signed 32-bit aritmetiku, CPU
registry (Z80 hlavní + shadow), flagy postfix `f`, memory deref
`[addr]` / `{addr:w}`, I/O port read `port[N]`, $vars, 8 built-in
funkcí. Plná gramatika v `expression-syntax.md`.

Action mini-DSL má 11 příkazů: `log`, `continue`, `disable_self`,
`enable <name>`, `disable <name>`, `poke`, `set <reg>`, `mark`,
`$var = expr` (+ compound `+=` `-=` ... `>>=`), `clear_vars`,
`if <expr> then <stmt>`. Detail v `action-dsl.md`.

### HW events vs IRQ vs IRQ_SIG

Tři různé pohledy na interrupt subsystém:

- **HW_EVENT** s eventem typu `irq:fdc` / `irq:pioz80_a` / `irq:ctc2` -
  observer u zdroje IRQ signálu, **před** jakoukoliv dispatch logikou.
  Trigger condition (rising / falling / level) za `event_trigger`.
- **IRQ_SIG** (pre-dispatch) - per-source filter na edge raise INT
  line. Volá se těsně **před** Z80 INT acknowledge. Bitmask sources
  (PIOZ80_A, PIOZ80_B, CTC2, FDC, OTHER) - viz `irq-sig.md`.
- **IRQ** (post-dispatch) - po dokončení Z80 INT dispatch (= jump na
  ISR adresu). Filter na IM mode, IM 0 RST opcode, IM 2 vector address
  (`(I << 8) | vec`) a ISR target adresa - viz `irq-filter.md`.

### Groups + vars

Hierarchie skupin (parent / child) s cascade enable - pokud parent
disabled, children se nevyhodnocují. Color inheritance. Persistence v
`.bpt` JSON sekci `groups`. Detail v `groups.md`.

`$vars` (per-session storage) sdílené napříč všemi BP. Životnost =
emulator session, persist do `.bpt` JSON sekce `vars` plus per-arch
standalone `.vars` file (`mz800.vars` / `mz1500.vars` / `mz700.vars`).
Read v expression `$name`, write v action `$name op= expr` (= 10
compound operátorů). Plus comment field per-var + `persist_value` flag
(= true uloží value, false ukládá jen name + comment a value reset
na 0 při load - pattern pro counter).

UI panel `Variables` (= menu Debugger) umožňuje Add / Edit / Delete /
Rename interaktivně + bulk ops + file ops (Save / Save As / Load /
Merge / Clear Values / Clear All). Detail v `vars.md`.

### Persistence

`.bpt` soubor je human-readable JSON (pretty print indent 2). Cesta z
INI sekce `[BREAKPOINTS]` `default_file`. Auto-save / auto-load
volitelné. Per-klíč BC fallback při načítání starších souborů
(chybějící klíče = defaulty). Detail schématu v `persistence.md`.
