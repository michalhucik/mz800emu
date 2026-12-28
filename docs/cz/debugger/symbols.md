# Symbols - mapování adresa <-> jméno

Symbolová databáze přiřazuje uživatelská jména konkrétním adresám v paměti
emulátoru a nabízí je v debugger UI (disasembler, breakpoint targety,
memory browser). Tento dokument popisuje storage, priority zdrojů,
podporované soubory a UI panel `Symbols`.

## Účel

Typické use case:

- **Disassembler labels** - `CALL 0xD8A2` se zobrazí jako `CALL wboot`,
  pokud je pro danou adresu zaregistrovaný symbol.
- **Breakpoint targety** - smart BP ukáže jméno místo adresy v BP listu
  (= "BP at print_char (0x4042)").
- **Memory browser tooltipy** - hover nad address ve výpisu paměti zobrazí
  symbolové jméno + komentář.
- **User labels (LBL)** - uživatel přidá vlastní jména a komentáře pro
  funkce / konstanty které se znova používají napříč session.
- **Import z assembleru** - načtení symbol exportu po `.noi`/`.map`/`.sym`
  formátu pro sledování běhu zdrojového projektu (sdldz80, sjasmplus, ...).

## Source priority

Symbol může mít více zdrojů. Při lookup po adrese se použije ten s nejvyšší
prioritou:

| Priorita | Source | Popis | Soubor |
|----------|--------|-------|--------|
| 3 (max)  | LBL    | User write-back (= ručně přidané labely + komentáře) | `.lbl` |
| 2        | MAP    | sdldz80 linker map (incl. module name jako hint) | `.map` |
| 1        | NOI    | SDCC NoICE export | `.noi` |
| 0 (min)  | SYM    | sjasmplus symbol export | `.sym` |

Vyšší priorita "vyhraje" při lookup po adrese. Lookup po jménu je
case-sensitive a vrací jediný záznam s daným jménem (= jméno je unikátní
v rámci storage).

**Auto-promote na LBL:**
- Nastavení komentáře pro symbol přepíše source na LBL (= write-back
  zachová user comment do `.lbl` souboru).
- Ruční přidání user labelu pro existující jméno overwrite záznamu na
  LBL prioritu.

## Filtrace per bank

Symbol má `bank_id` field. Při lookup po adrese:

- `bank_id == 0` = "CPU view" pohled, vrátí jen záznamy s `bank_id == 0`
  (= globální symbols viditelné nezávisle na MMEXT bank).
- `bank_id != 0` = vrátí záznam s odpovídajícím bank_id, fallback na
  `bank_id == 0` pokud žádný explicitní bank-specific symbol neexistuje.

Většina symbolů z importu (`.noi`/`.map`/`.sym`) má `bank_id = 0`, MMEXT
bank scope se používá hlavně pro user-defined LBL (= ručně rozlišené per
banking config).

## File formáty

### `.noi` (SDCC NoICE export)

Per řádek:
```
DEF <name> 0x<hex>
```

Příklad:
```
DEF wboot 0xD8A2
DEF print_char 0x4042
```

Komentáře nepodporovány.

### `.map` (sdldz80 linker map)

Parser čte sekce `Global Defined In Module`. Module name se extrahuje
jako optional comment hint (= "z modulu utils.rel"). Format je standardní
sdldz80 výstup.

### `.sym` (sjasmplus symbol export)

Per řádek:
```
<NAME> EQU <value>
```

Hodnota může být:
- `EQU $ABCD` (= sjasmplus hex prefix `$`)
- `EQU 0xABCD` (C-style hex)
- `EQU 12345` (decimal)

### `.lbl` (user write-back)

Format line-based:

```
# komentář (skip)
<addr_hex>  <name>  <bank>  ; per-symbol comment
```

Příklad:
```
4042  print_char  0  ; print one character to display
D8A2  wboot       0  ; warm boot entry from BIOS
```

Per-symbol comment je za znakem `;`.

Save `.lbl` serializuje **JEN** LBL záznamy (ne import-driven NOI/MAP/
SYM). User write-back persistuje user labels + comments mezi sezeními bez
duplicit s import zdroji.

### Auto-detect

Při načtení podle suffixu vybere parser:
- `.noi` -> NOI parser
- `.map` -> MAP parser
- `.sym` -> SYM parser
- `.lbl` -> LBL parser

Neznámý suffix se nenačte.

## UI panel `Symbols`

Otevírá se z menu Debugger -> Symbols nebo zkratkou Alt+Y. Výchozí
velikost 860x500, nejmenší 520x260.

### Layout

Okno má shora dolů:

1. **Nabídkovou lištu** s nabídkou `File` (viz "File ops" a
   "Persistence").
2. **Lištu nástrojů.** Vlevo tlačítko `Add` a pole filtru, vpravo text
   `N selected` a tlačítko `Delete`.
3. **Formulář přidání** - jen po stisku `Add`.
4. **Tělo:** vlevo seznam `Source`, vpravo tabulku symbolů.
5. **Stavový řádek** s výsledkem poslední souborové akce nebo s chybou
   úpravy buňky (červeně).

**Formulář přidání** je jeden řádek pod lištou nástrojů:

```
Address [______]  Name [____________]  Comment [__________________]  [Cancel] [Add]
```

- `Address` je hex adresa zapsaná jako `4042`, `0x4042` nebo `#4042`.
- Enter v kterémkoli poli nebo tlačítko `Add` symbol založí (se zdrojem
  LBL) a formulář zavře.
- Esc, `Cancel` nebo opětovný stisk `Add` v liště formulář zavře a
  rozepsané hodnoty zahodí.
- Neplatná adresa, neplatné jméno nebo už existující jméno se ohlásí
  červeným textem pod řádkem a formulář zůstane otevřený.

**Seznam `Source`** vlevo má řádky `All`, `LBL`, `MAP`, `NOI` a `SYM`,
každý s počtem symbolů daného zdroje. Klik na řádek omezí tabulku na
symboly tohoto zdroje; `All` ukazuje všechny. Počty se textovým
filtrem nemění.

**Filtr** má vlevo lupu a zástupný text `Filter by name, comment or
address`, vpravo počet `zobrazeno / celkem`. Hledá podřetězec bez
ohledu na velikost písmen ve **jménu**, **komentáři** a v **adrese
zapsané hex** (např. `40` najde `0x40FF`). U neprázdného filtru je v
poli křížek, který text smaže. Filtr a seznam `Source` platí současně.

**Prázdný stav.** Bez symbolů je místo těla text `No symbols yet` s
tlačítkem `Add Symbol`, které otevře formulář přidání. Zdroj v seznamu
`Source`, který nemá žádný symbol (např. `MAP` před načtením souboru
`.map`), ukáže text `No symbols from this source.` s tlačítkem
`Show All`, které vrátí seznam na `All`. Když filtrem a
zvoleným zdrojem neprojde žádný řádek, je místo tabulky text `No rows
match the filter.` s tlačítkem `Clear Filter`, které smaže filtr a
vrátí seznam `Source` na `All`.

### Tabulka (8 sloupců)

| Sloupec  | Edit | Význam |
|----------|------|--------|
| (výběr)  | klik na checkbox | Výběr řádku pro hromadné smazání |
| Own      | (read-only) | Značka, kdo záznam vytvořil |
| Name     | dvojklik = přejmenování v buňce | Identifier |
| Address  | dvojklik = změna adresy v buňce | `0x4042` |
| Bank     | (read-only) | `bank_id` decimal |
| Source   | (read-only) | `LBL` / `MAP` / `NOI` / `SYM` |
| Comment  | dvojklik = úprava v buňce | User comment, auto-promote LBL |
| (křížek) | klik = smazání (bez dotazu) | Smazání řádku |

Vybraný řádek je zvýrazněný podkladem a pruhem u levého okraje.
Tlačítka a upravitelné buňky mají tooltipy.

### Tristate select-all checkbox

V záhlaví sloupce výběru je **třístavový** checkbox pro výběr všech
řádků:

| Stav | Vzhled | Akce po kliknutí |
|------|--------|------------------|
| **nic** (0 vybráno) | prázdný čtvereček | Vybere všechny zobrazené |
| **vše** (všechny zobrazené) | zaškrtnutý čtvereček | Zruší výběr všech zobrazených |
| **část** | čtvereček s pomlčkou | Vybere všechny zobrazené |

Pracuje jen se zobrazenými řádky; výběr řádků skrytých filtrem nebo
seznamem `Source` se nemění.

### Inline edit Name (rename)

Dvojklik na buňku Name otevře úpravu jména. Pravidla:

- Validace: písmena/číslice/`_`/`.`/`'`, žádný leading digit, max 63.
- Duplicate check: nový name nesmí kolidovat s existujícím.
- Pro **non-LBL source** (NOI/MAP/SYM): old symbol zůstane (= rename
  neumí smazat import-driven symbol). Nový LBL alias odkazuje na stejnou
  addr; user může chtít smazat starý ručně nebo restartovat emu (= NOI
  data se nepersistují bez explicit reimport).
- Apply: Enter / klik mimo. Esc = cancel.

### Inline edit Addr (relocate)

Dvojklik na buňku Address otevře úpravu adresy; pole je předvyplněné
současnou adresou (`0x4042`) a přijímá jen hex číslice a znaky předpon.
Pravidla:

- Parse hex (`4042` / `0x4042` / `#4042`).
- Overwrite symbolu na novou addr (same name -> LBL promote).
- Apply: Enter / klik mimo. Esc = cancel.

### Inline edit Comment

Dvojklik na buňku Comment otevře úpravu komentáře. Při Enter / klik
mimo se nastaví komentář a symbol se **auto-promote** na LBL source (=
další uložení `.lbl` ho serializuje).

### Bulk Delete

Tlačítko `Delete` v liště nástrojů a klávesa Delete smažou vybrané
symboly, a to bez ohledu na jejich zdroj. Jeden vybraný řádek se smaže
hned; při více vybraných se okno zeptá ("Delete Selected?", text
"Delete N selected symbols?", tlačítko `Delete`). Klávesa Delete
působí, jen když se právě nepíše do textového pole.

### File ops

Souborové akce jsou v nabídce `File`:

| Položka | Akce |
|---------|------|
| `Load...` | File dialog pro `.noi/.map/.sym/.lbl` (auto-detect podle suffixu); symboly se přidají k dosavadním, okno se neptá |
| `Save .lbl As...` | File dialog s `.lbl` filtrem + confirm overwrite |
| `Clear All...` | Confirm dialog "Clear All Symbols?" s textem "Wipe all N symbols (LBL + imported)?" a tlačítkem `Clear All` |

Další položky nabídky `File` (`Auto Load on Start`, `Auto Save on
Exit`, `Default File...`, `Load Default Now`, `Save Default Now`)
popisuje oddíl "Persistence".

V potvrzovacích dialozích Esc a `Cancel` ruší. Červené tlačítko (smazání,
nahrazení) Enter nestiskne, je potřeba na něj kliknout.

Stavový řádek dole zobrazí výsledek poslední operace
(`Loaded N symbols from path` / `Saved N LBL symbols to path` / chyba).

### Klávesové zkratky inline edit

| Klávesa | Akce |
|---------|------|
| Enter | Apply (= parse + uložit) |
| Esc | Cancel (= žádné změny) |
| Klik mimo | Apply |
| Delete | Smaže vybrané řádky (jako tlačítko `Delete`) |

Pokud Name / Addr parse selže, edit zůstává aktivní a chyba se vypíše
červeně do stavového řádku.

## Persistence

Symbolová databáze má auto-load a auto-save default `.lbl` souboru
symetricky k breakpoints lifecycle.

### Cfg sekce `[SYMBOLS]`

| Klíč | Typ | Default | Význam |
|------|-----|---------|--------|
| `lbl_file` | TEXT | per-arch `mz800.lbl` / `mz1500.lbl` / `mz700.lbl` (relativně k home cfg dir) | Cesta k default `.lbl` souboru pro auto-load a auto-save |
| `auto_load` | BOOL | 1 | Při startu zkusit načíst default `.lbl` (mlčky tolerantní k missing souboru = první start) |
| `auto_save` | BOOL | 1 | Při ukončení uložit LBL záznamy do default `.lbl` |

### Persistence v nabídce File

Nabídka `File` obsahuje:

- **Auto Load on Start** - zaškrtávací položka (mění `auto_load` cfg)
- **Auto Save on Exit** - zaškrtávací položka (mění `auto_save` cfg)
- **Default File...** - výběr jiného default souboru; pod položkou je
  vypsaná současná cesta, nebo `(unset)`. Výběr jen nastaví cestu;
  soubor se zapíše při ukončení emulátoru nebo položkou `Save Default
  Now`.
- **Load Default Now** / **Save Default Now** pro manual trigger
  nezávislý na auto-* flagách

Default behavior = plně automatický persist obousměrně. User může vypnout
v nabídce `File` nebo přímo INI editem.

### Co se persistuje

`.lbl` soubor uchovává **jen LBL záznamy** (= user-driven labels +
comments). Import-driven (NOI/MAP/SYM) symboly nutno znovu načíst
z původních zdrojových souborů.

## Use case příklady

### Import SDCC build artefaktů + user labels

```
1. Stáhnout sdcc kompilací: my_program.noi + my_program.map
2. V Symbols panelu File -> Load... -> my_program.noi (= NOI source)
3. File -> Load... -> my_program.map (= MAP overwrite NOI per priority)
4. Disassembler nyní zobrazuje MAP-priority symboly.
5. User dvojklik na Comment "main_loop" -> zadá "tick handler, called
   every 50Hz" -> auto-promote na LBL.
6. File -> Save .lbl As... -> my_program.lbl (= jen user comments, ne MAP/NOI).
```

### Vlastní labely pro ROM rutiny

```
1. Tlačítko Add v liště nástrojů.
2. Address: 0xD8A2, Name: wboot, Comment: BIOS warm boot
3. Add (nebo Enter) -> LBL záznam.
4. Disassembler ukazuje "CALL wboot" místo "CALL 0xD8A2".
5. Při restartu emu - default `.lbl` se auto-loaduje a restoruje labels.
```

### Reorganizace LBL po refaktoringu

```
1. Memory map se změnila - move funkce z 0x4042 na 0x4500.
2. Dvojklik na Addr u "print_char" -> změna na 0x4500.
3. Symbol nyní mapuje 0x4500 -> print_char (= overwrite se stejným name
   na novou addr).
```

## Limity

- **Žádné multi-bank labely v import** - `.noi`/`.map`/`.sym` parsery
  ignorují bank info; user-driven `.lbl` může mít explicit `bank_id`.
- **Žádné sub-symbol struktury** - jen flat name -> addr mapping.
- **Rename non-LBL source nemůže smazat původní** (= import-driven
  symbol zůstává).
- **Žádný diff/merge mezi loadnutými soubory** - second `File` ->
  `Load...` prostě overwrite per priority. Pro merge workflow nutný
  explicit `Clear All...` před.
