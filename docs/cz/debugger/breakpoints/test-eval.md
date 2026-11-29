# Live test

Live test je UI pomůcka v editoru breakpointu, která dovoluje
vyhodnotit libovolný condition expression proti **aktuálnímu emu state**
**bez nutnosti vytvářet a uložit BP**. Slouží k ladění výrazů před
finálním zápisem do `condition` nebo `action`.

## UI

Oddíl `Live test` je posledním blokem záložky `Trigger` v editoru
breakpointu (`New Breakpoint` / `Edit Breakpoint #N`), pod řádky
zvoleného typu.

Komponenty:

- **Pole výrazu** - se zástupným textem `expression`, přes šířku
  formuláře. Enter v poli výraz vyhodnotí.
- **Tlačítko `Test`** - vpravo vedle pole, na stejném řádku.
- **Výsledek** - řádek pod polem. Format `= <dec>  (0x<hex>)` zeleně
  pro úspěch, text chyby červeně pro syntax/eval error.

Pole není svázané s polem condition ani action - je to nezávislý
scratch buffer per session editoru. Hodnota se neukládá nikam (ne
do BP, ne do persistence).

## Naplnění kontextu

Po stisku `Test` se naplní expression context z live emu state:

- **CPU registry** - aktuální obsah Z80 CPU.
- **Cycle** = kumulativní GDG pixel ticks (ne Z80 T-state counter).
- **Frame** = počet kompletních snímků.
- **Scanline** = aktuální raster row paprsku.
- **BankPC**, **BankAddr** = aktuální banking zone pro PC adresu.

Pole závislá na BP hit kontextu (Address / Value / IsRead / IsWrite /
IsExec / IsPort) zůstávají na 0 / false (= caller je obvykle plní
per-typ enforcement vrstvou, ale Live test žádný hook context nemá).

### Co Live test plní = funguje

- **CPU registry** - `A`, `B`, `C`, `D`, `E`, `H`, `L`, `BC`, `DE`,
  `HL`, `SP`, `PC`, `IX`, `IY`.
- **Z80 flagy** `Cf`, `Zf`, `Sf`, `Pf`, `Hf`, `Nf` - bit dekompozice z F.
- **Shadow registry** `AF'`, `BC'`, `DE'`, `HL'`.
- **`I`, `R`, `IM`, `IFF1`, `IFF2`**.
- **`PC`, `SP`** - hlavní speciální registry.
- **`BankPC`, `BankAddr`** - banking zone pro aktuální PC.
- **Memory deref** `[addr]`, `{addr}` - čte přes live emu memory
  (přes aktuální banking).
- **`$vars`** - globální storage (perzistentní, sdílené napříč všemi BP).
- **Built-in funkce** `min`, `max`, `abs`, `if`, `bit`, `s8`, `s16`,
  `s32`.
- **`Cycle`, `Frame`, `Scanline`** - z GDG state.

### Co Live test NEplní = vždy 0 / false

- **`Address`, `Value`** - bez BP hit kontextu obě 0. Výrazy `Address`
  / `Value` v Live testu vždy vrátí 0.
- **`IsRead`, `IsWrite`, `IsExec`, `IsPort`** - všechny false. Výrazy
  jako `IsWrite && Value == 0x42` v Live testu vždy false.
- **`self_id`** - explicitně -1, ne ID žádného BP (ani editovaného).
Čtení portu `port[N]` funguje jako všude jinde: sonda bez vedlejšího
efektu (viz `expression-syntax.md`: u většiny obvodů vrací místo
hodnoty, kterou by přečetla instrukce `IN`, uložený stav obvodu nebo
poslední stav sběrnice).

## Kdy se výraz vyhodnotí

Výraz vyhodnotí sám emulátor, ne okno. Všechny identifikátory jednoho
výrazu pocházejí ze stejného okamžiku:

- **Emulace v pauze** - vyhodnotí se hned (do asi 20 ms), výsledek
  odpovídá stavu, který ukazuje debugger.
- **Běžící emulace** - vyhodnotí se na konci aktuálního snímku. Výsledek
  je stav v tom okamžiku, který se dál mění; stačí na "teď je A 0x42",
  na přesné ladění ne.

Když emulátor neodpoví do jedné sekundy, výsledek je
`The emulator did not respond in time.`

Doporučení: Live test používat **při paused debugger** (= klasický
workflow před stiskem Run).

## Příklady ladění

### Test CPU registru

```
A == 0x42
```

Vrátí 1 pokud aktuální A registru emu je 0x42, jinak 0.

```
HL & 0xFF00 == 0x4000
```

Test horního byte HL.

### Memory probe

```
[0xE000]
```

Přečte byte z paměti na adrese 0xE000 (přes aktuální banking) a vrátí
hodnotu.

```
{0xC000}
```

16-bit read z 0xC000 (low byte na 0xC000, high byte na 0xC001 - little
endian).

### Banking-aware

```
BankPC == 1
```

Test pokud aktuální PC je v zone ROM_LOWER (= zone hodnota 1).
Užitečné pro detekci "code v ROM monitoru".

### Built-in funkce

```
if(A < 10, 1, 0)
```

Vrátí 1 pokud A < 10, jinak 0.

```
bit(F, 6)
```

Extract Z flag bit (= flag bit pozice 6 v F registru, ekvivalent `Zf`).

### $vars

```
$myCounter
```

Read user var (= musí být dříve nastaveno akcí `set $myCounter = ...`
v nějakém BP, ručně přes UI panel `Variables` (Debugger → Variables),
nebo přes programové API).

```
$myCounter > 100
```

Test threshold. Neexistující jméno → 0 (= no error). Detail viz
`vars.md`.

## Co NEjde testovat

Tyto výrazy jsou v Live testu **syntakticky validní**, ale nedávají
smysluplný výsledek:

- **`Address`, `Value`** - vždy 0 (= žádný BP hit ctx).
- **`IsRead`, `IsWrite`, `IsExec`, `IsPort`** - vždy false.
- **`Cycle`** - vrací GDG pixel ticks (= ne čistý Z80 T-state).
  Pro per-frame relativní timing je OK.
- **Side-effect memory read** `[addr]!` - parsováno, ale flag `!` se
  v Live testu ignoruje (= vždy běžný memory read bez side-effectu:
  MEM_R breakpointy na adrese se nespustí, viz `expression-syntax.md`).
- **Side-effect port read** `port[N]!` - dtto: čte se jako sonda
  `port[N]`, stav obvodu se nezmění.
- **Hit count / skip count semantika** - per-BP runtime stav, výraz
  k němu nemá přístup.

Pro test podmínek závislých na hit ctx (= "co se stane při MEM_W
0xE000 hodnotou 0x42") je nutné BP skutečně vytvořit a sledovat jeho
fire (= action `log "%X", Value`).

## Související dokumenty

- `expression-syntax.md` - kompletní gramatika condition výrazů
  (= co lze v Live testu testovat)
- `action-dsl.md` - action DSL syntax (= Live test vyhodnocuje **jen**
  expression, ne action; pro action neexistuje analog)
- `types.md` - per-typ kontext (= co plní BP enforce, kontrast oproti
  Live testu)
- `README.md` - přehled subsystému
