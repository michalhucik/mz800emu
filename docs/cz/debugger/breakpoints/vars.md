# Breakpoint - $vars (user variables)

User-defined skalární proměnné `$name` umožňují smart breakpointům držet
stav mezi hity (counter, state machine, manuální flag pro override
condition). Tento dokument popisuje storage, persistenci, action a
expression API a UI panel `Variables`.

Cross-references:
- Action `set $name op= expr` a `clear_vars`: `action-dsl.md`.
- Expression resolve `$name`: `expression-syntax.md`.
- Persist v `.bpt`: `persistence.md`.

## Účel

`$vars` jsou globální (per emulator session) signed 32-bit integer
proměnné. Typické use case:

- **State machine** - BP1 nastaví `$stateA = 1`, BP2 testuje
  `if $stateA == 1 then ...`.
- **Counter** - BP s action `set $count += 1` (= sledování počtu hitů).
- **Manual override** - user v UI nastaví `$dbg_pause = 1`, condition
  BP testuje `$dbg_pause` (= dynamicky přepínatelný BP).
- **Cross-BP koordinace** - BP1 zaznamená kontext do `$last_addr`,
  BP2 ho použije ve své podmínce.

Hodnota neexistující proměnné v expression je `0` (= no-op default).

## Identifier syntax

Platný identifier (po `$` prefixu):

```
^[a-zA-Z_][a-zA-Z0-9_]*$
```

- První znak: písmeno (a-z, A-Z) nebo underscore.
- Pokračování: písmena, číslice, underscore.
- Case-sensitive (`$count` != `$Count`).
- Maximální délka: 31 znaků.
- **Žádné reserved keywords** - `$` prefix je v action / expression
  jazyce sám o sobě distinktivní, takže `$if`, `$set`, `$log` jsou
  platná uživatelská jména.

Validace probíhá:
- V storage layer - defenzivní check.
- V action parseru - early error s popisem regex pravidla.
- V UI Add Var formuláři - feedback v inline error textu.

Příklady:

| Jméno          | Platné? |
|----------------|---------|
| `count`        | ano     |
| `count1`       | ano     |
| `_internal`    | ano     |
| `myStateA`     | ano     |
| `1count`       | NE (číslice na začátku) |
| `count-down`   | NE (pomlčka) |
| `count.x`      | NE (tečka) |
| `if`           | ano (žádné keywords) |
| (prázdný)      | NE      |

## Value type

- Signed 32-bit integer.
- Default 0 pro neexistující jméno (= žádný "undefined" stav).
- Přetečení při `+=` / `-=` / `*=` se chová per expression evaluator
  (= přetečení uvnitř signed 32-bit, viz `expression-syntax.md`).

## Comment field

Volitelný komentář (max 256 znaků) - poznámka pro uživatele. Zobrazuje
se v UI panelu Variables, persistuje se do `.bpt` / `.vars` souboru.
Nepoužívá se v parseru ani v expression evaluator.

## Persist value flag

Per-var boolean `persist_value`. Default `true`.

| Hodnota   | Persist save                              | Load chování           |
|-----------|--------------------------------------------|-------------------------|
| `true`    | name + value + comment + flag              | obnoví poslední value  |
| `false`   | name + comment + flag (bez value)          | value reset na 0        |

Use case rozdíl:

- `$frameCount` (= counter, mění se s každým hitem) - `persist_value=false`,
  na startu emu nedává smysl mít loadnutou starou hodnotu.
- `$gameStateConfig` (= user-set config volba) - `persist_value=true`,
  uchovat user volbu mezi sezeními.

Toggle z UI: checkbox v Persist sloupci tabulky. Ve formuláři přidání
je `Persist` ve výchozím stavu zaškrtnuté (= safe default, value se ukládá).

## Lifecycle

1. **Per-session storage** - žije od inicializace breakpoint subsystému
   do jeho ukončení.
2. **Persist v `.bpt`** - sekce `"vars"` v JSON, sdílené s BPs.
3. **Per-arch `.vars` separate file** - `mz800.vars` / `mz1500.vars` /
   `mz700.vars` v cfg dir. Auto-load při start (cfg `auto_load=1`),
   auto-save při exit (cfg `auto_save=1`).

Pořadí inicializace:

1. Inicializace storage (prázdné).
2. Load vars sekce z `.bpt` (pokud existuje).
3. Load `.vars` souboru per architekturu (přepíše vars z `.bpt`).

Standalone `.vars` přepíše vars načtené z `.bpt` (= explicit per-arch
separace má přednost). Pokud user chce jen `.bpt` sekci, nastaví
`auto_load=0` v sekci `[BP_VARS]`.

## API

### Action mini-DSL

```
set $name = expr
set $name += expr   (kompaktní, totéž jako `set $name = $name + expr`)
set $name -= expr
set $name *= expr
set $name /= expr
set $name <<= expr
set $name >>= expr
set $name &= expr
set $name |= expr
set $name ^= expr

clear_vars
```

Pravidla:
- `set` na neexistující jméno vytvoří nový záznam s `comment = NULL`,
  `persist_value = true`.
- `set` na existující jméno mění **jen value** (= comment a flag
  zůstanou beze změny).
- `clear_vars` vynuluje hodnoty všech existujících záznamů, záznamy
  zůstanou v storage (= state-machine reset).

Detaily compound operátorů: `action-dsl.md`.

### Expression resolve

```
$name
```

Vrátí hodnotu nebo 0 pokud `name` neexistuje. Žádný typed system - `$x`
je vždy signed 32-bit integer. Detaily: `expression-syntax.md`.

### Load mode

Při načítání `.vars` souboru lze zvolit mode:

- **REPLACE** - smaže storage a načte ze souboru.
- **MERGE OVERWRITE** - sloučí, při konfliktu jména vyhrává soubor.
- **MERGE SKIP** - sloučí, při konfliktu jména vyhrává existující záznam.

## File format `.vars`

JSON top-level objekt s klíčem `"vars"` (= subset `.bpt` schématu).

```json
{
  "vars": [
    {
      "name": "frame_count",
      "value": 1234,
      "comment": "frames since reset",
      "persist_value": true
    },
    {
      "name": "runtime_counter",
      "comment": "reset on each load",
      "persist_value": false
    }
  ]
}
```

Pravidla per-záznam:

- `name` - povinné, validní per regex výše.
- `value` - emit jen pokud `persist_value=true`. Při load + `persist_value=false`
  se klíč "value" v souboru ignoruje (warning na stderr).
- `comment` - emit jen pokud non-NULL & non-empty.
- `persist_value` - vždy emit (explicit flag).

Zpětná kompatibilita s minimalistickým schématem:

- Chybějící `comment` → `NULL`.
- Chybějící `persist_value` → `true`.

## File ops (UI panel)

Souborové akce jsou v nabídce `File`, vynulování hodnot v nabídce `Edit`:

| Položka                  | Akce                                                    |
|--------------------------|---------------------------------------------------------|
| `File` -> `Save`         | Save do default per-arch file (`mz800.vars` etc.)       |
| `File` -> `Save As...`   | File dialog (extension `.vars`, confirm overwrite)      |
| `File` -> `Load...`      | File dialog → potvrzení → REPLACE                       |
| `File` -> `Merge...`     | File dialog → volba `Skip all` / `Overwrite all` / `Cancel` |
| `File` -> `Clear All...` | Smazat všechny záznamy - s potvrzením                   |
| `Edit` -> `Clear Values...` | Vynulovat hodnoty (záznamy zachovat) - s potvrzením  |

`Clear All...` a `Clear Values...` jsou dostupné, jen když existuje
aspoň jedna proměnná. Výsledek uložení, načtení a sloučení se vypíše do
stavového řádku.

Potvrzovací dialogy (Esc a `Cancel` ruší, červené tlačítko Enter
nestiskne):

| Akce                    | Titulek dialogu              | Potvrzení            |
|-------------------------|------------------------------|----------------------|
| `Clear All...`          | "Clear All Variables?"       | `Delete All`         |
| `Clear Values...`       | "Clear All Values?"          | `Reset Values`       |
| `Delete` (víc než jeden vybraný řádek) | "Delete Selected Variables?" | `Delete` |
| `Load...`               | "Replace All Variables?"     | `Replace`            |
| `Merge...`              | "Merge Variables?"           | `Skip all` nebo `Overwrite all` (Enter = `Overwrite all`) |

`Delete` s jediným vybraným řádkem a křížek na konci řádku mažou bez
dotazu.

Per-arch default path:

| Build      | Filename       |
|------------|----------------|
| MZ-800     | `mz800.vars`   |
| MZ-1500    | `mz1500.vars`  |
| MZ-700     | `mz700.vars`   |

Cfg sekce `[BP_VARS]`:

| Klíč         | Default            | Význam                       |
|--------------|--------------------|------------------------------|
| `vars_file`  | `mz<N>.vars`       | Default cesta (rel. cfg dir) |
| `auto_save`  | `1`                | Save při exit emu            |
| `auto_load`  | `1`                | Load při start emu           |

## UI panel `Variables`

Otevírá se z menu Debugger -> Variables nebo zkratkou Alt+V.
Výchozí velikost 760x440, nejmenší 480x240.

### Layout

Okno má shora dolů:

1. **Nabídkovou lištu** s nabídkami `File` (soubory, viz "File ops") a
   `Edit` (hromadné akce nad vybranými řádky a `Clear Values...`).
2. **Lištu nástrojů.** Vlevo tlačítko `Add` a pole filtru, vpravo text
   `N selected` a hromadné akce `Set 0`, `+1`, `-1`, `Set...` a `Delete`.
   Hromadné akce jsou dostupné jen tehdy, když je vybraný aspoň jeden
   řádek. V úzkém okně se tlačítko `Delete` zúží na ikonu.
3. **Formulář přidání** - jen po stisku `Add`.
4. **Tabulku** proměnných.
5. **Stavový řádek** s výsledkem poslední souborové akce (např.
   `Saved to <soubor>`); chyba je červeně.

**Formulář přidání** je jeden řádek pod lištou nástrojů:

```
Name [__________]  Value [0____]  [x] Persist  Comment [______________]  [Cancel] [Add]
```

- Prázdné pole `Value` znamená 0.
- Enter v kterémkoli poli nebo tlačítko `Add` proměnnou založí a
  formulář zavře.
- Esc, `Cancel` nebo opětovný stisk `Add` v liště formulář zavře a
  rozepsané hodnoty zahodí.
- Neplatné jméno, už existující jméno nebo neplatná hodnota se ohlásí
  červeným textem pod řádkem a formulář zůstane otevřený.

**Filtr** má vlevo lupu a zástupný text `Filter by name or comment`,
vpravo počet `zobrazeno / celkem`. Hledá podřetězec ve **jménu nebo
komentáři** bez ohledu na velikost písmen. U neprázdného filtru je v
poli křížek, který text smaže.

**Prázdný stav.** Bez proměnných je místo tabulky text `No variables
yet` s tlačítkem `Add Variable`, které otevře formulář přidání. Když
filtrem neprojde žádný řádek, je tam text `No rows match the filter.`
s tlačítkem `Clear Filter`.

### Tabulka (7 sloupců)

| Sloupec   | Edit                                | Význam                       |
|-----------|-------------------------------------|------------------------------|
| (výběr)   | klik na checkbox                    | Výběr řádku pro hromadné akce |
| Name      | dvojklik = **přejmenování** v buňce | `$<name>`                    |
| Value     | dvojklik = úprava v buňce           | Hodnota desítkově            |
| Hex       | dvojklik = úprava v buňce           | Hodnota hex bez předpony     |
| Persist   | klik na checkbox                    | Přepíná persist_value flag   |
| Comment   | dvojklik = úprava v buňce           | Komentář (max 256), prázdný se ukazuje jako `(none)` |
| (křížek)  | klik = smazání (bez dotazu)         | Smazání řádku                |

Vybraný řádek je zvýrazněný podkladem a pruhem u levého okraje.
Hodnota, která se právě změnila, je ve sloupcích Value a Hex krátce
jantarová.

Tlačítka a upravitelné buňky mají tooltipy. Tooltip pro Name:
"Double-click to rename. Existing BPs with $oldname references stay
unchanged (no refactor)."

### Tristate select-all checkbox

V záhlaví sloupce výběru je **třístavový** checkbox pro výběr všech
řádků:

| Stav             | Vzhled                              | Akce po kliknutí                                 |
|------------------|-------------------------------------|--------------------------------------------------|
| **nic** (= 0 vybráno) | prázdný čtvereček              | Vybere všechny zobrazené                         |
| **vše** (= všechny zobrazené vybrány) | zaškrtnutý čtvereček | Zruší výběr všech zobrazených               |
| **část**         | čtvereček s pomlčkou                | Vybere všechny zobrazené (= dotáhne na "vše")    |

Pracuje jen s řádky, které prošly filtrem; výběr řádků skrytých filtrem
se nemění.

### Rename behavior (Name sloupec)

Dvojklik na `$<name>` otevře úpravu jména v buňce. Pravidla:

- Validace: jméno musí odpovídat pravidlu z "Identifier syntax"; chyba
  se píše červeně pod pole.
- Kontrola duplicity: pokud nový název už existuje, chyba "Name already
  exists".
- **Bez refactor BPs**: existující BPs s `$oldname` v condition / action
  zůstanou se starým jménem (= broken reference, lookup vrátí 0). User
  musí ručně opravit BPs, nebo `set $oldname = ...` v action vytvoří
  nový záznam.
- Hodnota, komentář a příznak Persist se přenesou na nové jméno.
- Výběr: pokud byl řádek vybraný, zůstane vybraný i pod novým jménem.

### Inline edit Hex sloupec

Sloupec Hex ukazuje hodnotu hex číslicemi **bez předpony** (`2A`),
zápornou jako znaménko a absolutní hodnotu (`-1`). Dvojklik otevře
úpravu se stejným textem, jaký buňka ukazuje. Text bez předpony se čte
jako hex číslice, volitelně se znaménkem (`2A`, `-2A`). Zápisy s
předponou (`0x2A`, `#2A`, `%101010`) se čtou stejně jako ve sloupci
Value.

### Bulk Set... popup

Tlačítko `Set...` v liště nástrojů (nebo `Edit` -> `Set...`) otevře
okénko "Set value for all selected:" s textovým polem:

- Zápis hodnoty jako ve sloupci Value (42 / 0x2A / #2A / %101010).
- Enter nebo `OK` = nastaví hodnotu všem vybraným.
- `Cancel` = zavře beze změn.
- Při neplatném zápisu se pod polem objeví "Invalid format".

### Inline edit - klávesy

| Klávesa    | Akce                                  |
|------------|---------------------------------------|
| Enter      | Zapíše (rozbor + uložení)             |
| Esc        | Zruší úpravu (žádné změny)            |
| Klik mimo  | Zapíše (stejně jako Enter)            |
| Delete     | Smaže vybrané řádky (jako tlačítko `Delete`) |

Pokud rozbor nebo validace Value / Hex / Name selže, úprava zůstává
aktivní s červeným textem chyby pod polem.

Klávesa Delete působí, jen když se právě nepíše do textového pole.
Tlačítko i klávesa smažou jeden vybraný řádek hned; při více vybraných
se nejdřív zeptají (viz "File ops").

### IASM value parser

Vstup pro sloupec Value, formulář přidání a okénko `Set...`:

| Vstup        | Hodnota | Pozn. |
|--------------|---------|-------|
| `42`         | 42      | decimal |
| `-1`         | -1      | negative decimal |
| `0x2A`       | 42      | hex C-style |
| `#2A`        | 42      | hex Sharp/IASM |
| `%101010`    | 42      | binary |
| `-0x2A`      | -42     | znaménko před předponou |
| `abc`        | error   | non-numeric |
| (prázdné)    | 0       | (jen formulář přidání; jinde error) |

Mezery a tabulátory na začátku a na konci se ignorují. Hodnota mimo
rozsah signed 32-bit je chyba.

## Validation rules summary

| Pravidlo                         | Místo kontroly                       |
|----------------------------------|--------------------------------------|
| Name regex                        | parser + storage + UI Add formulář   |
| Name unique                       | UI Add formulář (storage akceptuje upsert) |
| Value IASM format                 | UI inline edit + Add formulář        |
| Value range int32                 | IASM parser (overflow = error)        |
| Comment max 256 znaků             | UI InputText limit (storage tolerantní) |

## Příklady use case

### State machine - dvojice eventů

BP1 (PC=0x1000): `set $stateA = 1`
BP2 (PC=0x2000): `if $stateA == 1 then ; set $stateA = 0`

Tj. BP2 se trigger jen pokud BP1 právě prošel a vyresetuje stav.

### Counter pattern

BP (PC=0x1234): `set $hitCount += 1; if $hitCount > 100 then mark "hot"`

Counter `$hitCount` (= persist_value=false pro reset každý start),
mark akce po překročení prahu.

### Manual override z UI

Stálý BP s podmínkou `if $dbg_pause == 1`. User v UI panelu Variables
nastaví `$dbg_pause = 1` pro aktivaci, `0` pro deaktivaci. Žádné
restartování emu, žádné editování BP definice.

### Cross-BP kontext

BP1 (PC=0x1000): `set $last_a = a` (= snapshot registru A v okamžiku hitu)
BP2 (PC=0x2000): `if a != $last_a then log "A changed: %d -> %d", $last_a, a`

## Limity

- **Žádné nested struktury** - jen skalární signed 32-bit integer. Pro
  pole / struct se použije Memory Browser nebo `mem[addr]` v expression.
- **Žádný typed system** - int32 pro vše. Bool se reprezentuje jako 0/1.
- **Žádný expression v default value** - nově vytvořený var (přes Add
  formulář bez Value) má hodnotu 0. Custom default se nastaví v action
  BP s expression.
- **Žádné scope** - vše je globální per session.
- **Žádná race protection vs emulační vlákno** - UI vidí storage as-is,
  BP action executor mutuje storage z emulačního vlákna. Worst case:
  jeden frame zobrazuje stale hodnotu (= akceptovatelné pro debug UI).

## Související dokumenty

- `expression-syntax.md` - gramatika condition výrazů včetně `$vars`
- `action-dsl.md` - action DSL s `set` a `clear_vars`
- `persistence.md` - JSON schema pro `vars` sekci
