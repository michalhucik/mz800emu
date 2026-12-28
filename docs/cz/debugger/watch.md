# Watch - uživatelsky definované paměťové hlídky

Okno **Watch** umožňuje sledovat libovolné množství adres v paměti CPU
(nebo dynamicky vyhodnocovaných výrazů) v reálném čase. Hodnoty se
přepočítávají každý ImGui frame; při pause emulátoru zůstávají stálé.
Záznamy persistují přes restart emulátoru (per-arch JSON soubor).

## Otevření okna

- **Menu Debugger -> Watch**
- **Klávesová zkratka** Alt+Shift+W (toggle)

Alt+W bez Shift je obsazená pro "Fix window aspect ratio by Width";
Watch toggle proto vyžaduje Shift modifier (stejné jako Alt+Shift+R pro
CPU Registers a Alt+Shift+S pro Stack Regions).

## Layout okna

Výchozí velikost 760x440, nejmenší 480x240. Okno má shora dolů:

| Část | Obsah |
|------|-------|
| Nabídková lišta | `File` (`Save`, `Save As...`, `Load...`, `Clear All...`) a `View` (`Highlight changes`, `Clear Snapshot`) |
| Lišta nástrojů | Vlevo `Add`, pole filtru a `Snapshot`; vpravo text `N selected` a `Delete` |
| Tabulka | Řádky hlídek; bez hlídek text `No watches yet` s tlačítkem `Add Watch` |
| Stavový řádek | Vlevo stav snímku a výsledek poslední akce, vpravo počet řádků |

Tabulka řádků:

| Sloupec | Význam |
|---------|--------|
| (výběr) | Checkbox pro výběr řádku; v záhlaví třístavový checkbox pro výběr všech zobrazených řádků |
| (úchop) | Tažením za úchop se řádek přesune na jiné místo |
| Name | Volitelné jméno (dvojklik = přejmenování v buňce); řádek beze jména ukazuje `(anon)` |
| Address | Adresa jako `0x1234` (mode=Address) nebo text výrazu (mode=Expr*) s tooltipem: režim, celý výraz a u deref cílová adresa |
| Type | Typ + meta (`bit.N`, `ascii[N]`, ...) |
| Value | Živá hodnota; tooltip ukazuje `Min:`, `Max:` a `Changes:` (pravý klik = nabídka buňky) |
| Delta | Jen po `Snapshot`: změna hodnoty od snímku |
| (křížek) | Okamžité smazání řádku bez dotazu |

Vybraný řádek je zvýrazněný podkladem a pruhem u levého okraje.

### Filtr

Pole filtru má vlevo lupu a zástupný text `Filter by name, expression,
address...`, vpravo počet `zobrazeno / celkem`. Hledá podřetězec bez
ohledu na velikost písmen ve jméně, v textu výrazu, v popisku typu a u
řádků s adresou v zápisech `0x1234` a `1234h`. U neprázdného filtru je
v poli křížek, který text smaže. Když filtrem neprojde žádný řádek, je
místo tabulky text `No rows match the filter.` s tlačítkem `Clear
Filter`.

### Výběr a mazání

- Checkbox v řádku řádek vybere; checkbox v záhlaví vybere všechny
  zobrazené řádky, nebo (když jsou vybrané všechny) jejich výběr zruší.
  Výběr řádků skrytých filtrem se nemění.
- Tlačítko `Delete` v liště a klávesa Delete smažou vybrané řádky.
  Jeden vybraný řádek se smaže hned; při více vybraných se okno zeptá
  ("Delete Selected Watches?"). Klávesa Delete působí, jen když se
  právě nepíše do textového pole.
- Křížek na konci řádku a položka `Delete` v nabídce řádku mažou hned.

### Nabídka řádku a přejmenování

Pravý klik na úchop, Name, Address, Type nebo Delta otevře nabídku
řádku:

- `Rename` - začne přejmenování v buňce Name (stejně jako dvojklik).
- `Delete` - smaže řádek.
- `Copy expression` - zkopíruje do schránky adresu (`0x1234`) nebo text
  výrazu.

Při přejmenování Enter nebo klik mimo pole jméno uloží, Esc úpravu
zruší.

### Snapshot a sloupec Delta

Tlačítko `Snapshot` uloží současné hodnoty všech řádků (i skrytých
filtrem) jako výchozí stav. Tabulka pak ukazuje sloupec Delta:

| Text | Význam |
|------|--------|
| `=` | Hodnota je stejná jako ve snímku |
| `+N` / `-N` | Rozdíl proti snímku ve formátu řádku (přírůstek zeleně, úbytek červeně) |
| `changed` | Řetězec nebo bajty se od snímku změnily |
| `(new)` | Řádek byl přidán až po snímku |
| `(type changed)` | Řádek má jiný typ než v době snímku |

Stavový řádek ukazuje `Snapshot @ frame N` a počet vykreslených snímků
okna, které od té doby uběhly; bez snímku `No snapshot`. `View` ->
`Clear Snapshot` snímek zahodí a sloupec Delta zmizí.

### Zvýraznění změn

Při zapnuté volbě `View` -> `Highlight changes` se hodnota po změně
krátce obarví a barva plynule přejde zpět: zeleně při růstu, červeně
při poklesu, jantarově při změně řetězce. Volba se pamatuje v
konfiguraci.

## Add dialog (Mode + Type + parametry)

Tlačítko `Add` v liště nástrojů (nebo `Add Watch` v prázdném okně)
otevře okénko "Add watch entry" s poli `Mode`, `Address` nebo
`Expression` (podle režimu), `Name`, `Type` a podle typu `Length` nebo
`Bit`. Enter v poli adresy, výrazu nebo jména a tlačítko `Add` řádek
přidají a okénko zavřou; `Cancel` nebo Esc ho zavře bez přidání. Okénko
je modální a otevře se uprostřed okna Watch. Adresa, kterou
nejde přečíst, a prázdný výraz se ohlásí chybou v okénku a řádek se
nepřidá.

### Mode dropdown

| Mode | Popis | Chování value cell |
|------|-------|--------------------|
| **Address** | Literal adresa + typ | Čte se byte z paměti bez side-efektu podle typu |
| **Expression (scalar)** | Výraz se vyhodnotí jako int32 | Hodnota = výsledek výrazu, type určuje display šířku/format |
| **Expression (pointer deref)** | Výraz se vyhodnotí jako uint16 adresa | Adresa = výsledek výrazu, pak se z ní čte podle typu (analogicky Address) |

### Address input (mode=Address)

Číslo bez předpony pole čte šestnáctkově, stejně jako rychlé přidání
v okně Breakpoints: `1300` je 0x1300. Akceptuje:

- C-style hex: `0x1300` / `0xC080` / `0xc080`
- IASM hex: `1300h` / `0C080h` / `C080h` (suffix `h`/`H`)
- Hex s předponou: `$1300`, `#1300`
- Hex bez předpony: `1300`, `c080`
- Symbol jméno (resolve přes symbol DB, case-sensitive)

Jméno, které je zároveň hex číslem (např. `beef`, `ADD`), znamená symbol,
když takový symbol existuje; jinak se čte jako číslo. Desítkový zápis
pole nebere. Nápověda v poli: "Hex, e.g. C080, 0xC080, $C080, 0C080h, or
a symbol name".

### Expression input (mode=Expr*)

Vstup pro výraz - syntax je shodná s engine používaným pro podmínky
smart breakpointů. Cheat sheet níže.

### Type dropdown

| Typ | Popis | Velikost | Display |
|-----|-------|----------|---------|
| `u8` | Unsigned 8-bit | 1 B | dec / hex / bin / char |
| `i8` | Signed 8-bit | 1 B | dec / hex / bin |
| `u16le` / `u16be` | Unsigned 16-bit LE / BE | 2 B | dec / hex / bin |
| `i16le` / `i16be` | Signed 16-bit LE / BE | 2 B | dec / hex / bin |
| `u32le` / `u32be` | Unsigned 32-bit LE / BE | 4 B | dec / hex |
| `i32le` / `i32be` | Signed 32-bit LE / BE | 4 B | dec / hex |
| `bit` | Jeden bit na adresa.bit | 1 B | `0` / `1` |
| `ascii N` | ASCII řetězec, N bajtů | N B | string s `\xNN` escapy |
| `mzascii N` | Sharp MZ ASCII (EU), N bajtů | N B | string přes Sharp -> UTF-8 konverzi |
| `bytes N` | Hex dump, N bajtů (max 16 inline + tooltip) | N B | `12 34 56 ...` |

### Length spinner

Pole `Length` se zobrazuje jen pro variabilní typy (`ascii`, `mzascii`,
`bytes`). Rozsah: 1 .. 64 pro string typy, 1 .. 256 pro `bytes`;
výchozí hodnota je 8.

### Bit index spinner

Pole `Bit` se zobrazuje jen pro typ `bit`. Rozsah 0-7.

### Name (optional)

Volitelný textový label, truncate na 63 znaků. Prázdný = anonymní řádek
(zobrazuje se jako `(anon)`).

## Display format menu (kontextové)

Pravý klik na buňku Value otevře nabídku buňky. Pro int typy
(u8/i8/u16/i16/u32/i32) obsahuje oddíl "Display format" se 4 volbami:

- `dec` - decimal (signed pro `i*`, unsigned pro `u*`)
- `hex` - `0xNN` / `0xNNNN` / `0xNNNNNNNN`
- `bin` - `0b10101010` (přesná šířka podle typu)
- `char` - `'A'` (jen pro u8/i8; non-printable nebo multibyte = hex fallback)

Default formát:

- Unsigned int -> `hex`
- Signed int -> `dec`

U všech typů je v nabídce buňky navíc `Reset min/max`, které řádku
vynuluje sledované minimum, maximum a počet změn.

## Expression syntax (cheat sheet)

Subset nejčastěji použitelný ve Watch:

| Konstrukce | Význam |
|------------|--------|
| `0xNN` / `#NN` | Hex literál |
| `%1010` | Binární literál |
| `NN` | Decimal literál |
| `[addr]` | Byte z paměti (no side-effect) |
| `{addr}` | Word LE z paměti (no side-effect) |
| `[addr]!` | Ve Watch stejné jako `[addr]` (`!` se ignoruje) |
| `port[N]` | I/O port byte (no side-effect) |
| `port[N]!` | Ve Watch stejné jako `port[N]` (`!` se ignoruje) |
| `A` `B` `C` `D` `E` `H` `L` `F` | Z80 8-bit registry |
| `BC` `DE` `HL` `AF` `IX` `IY` `SP` `PC` | 16-bit registry |
| `I` `R` `IM` `IFF1` `IFF2` | Special registry |
| `AF'` `BC'` `DE'` `HL'` | Shadow registry |
| `Cf` `Zf` `Sf` `Pf` `Hf` `Nf` | Z80 flagy (0/1) |
| `Cycle` `Frame` `Scanline` | Globální emu counters |
| `$name` | User var z `$vars` panelu (chybějící = 0) |
| `+ - * / %` | Aritmetika |
| `<< >>` | Shift |
| `< <= > >= == !=` | Relační |
| `& \| ^` | Bitové |
| `&& \|\|` | Logické (short-circuit) |
| `~ !` | Unární |
| `min max abs if bit s8 s16 s32` | Built-in funkce |

**Bez vedlejších efektů:** Watch stav stroje nikdy nemění. `[addr]`,
`{addr}` i `port[N]` čte bez vedlejších efektů, takže Watch **nespouští
MEM R ani IORQ breakpointy** a port nečte skutečným IN. Suffix `!`
(čtení s vedlejším efektem v podmínkách a akcích breakpointů) se ve Watch
ignoruje, stejně jako v Live testu editoru breakpointu a v hledání výrazem
v Memory Browseru. Čtení portu s vedlejším efektem jde přes akci
breakpointu nebo MCP `emu_io_read`.

## Parse error display

Pokud výraz neprojde parserem, řádek se přesto vloží, ale buňka Value
zobrazí červený text `!parse: <error>` místo hodnoty.

## Persistence

Per-arch JSON soubor (`mz800.watch` / `mz1500.watch` / `mz700.watch`),
auto-save při exit a auto-load při startu.

Cfg sekce `[WATCH_PANEL]`:

- `watch_file` (TEXT) - název per-arch souboru (default `mz<N>.watch`)
- `auto_save` (BOOL, default 1)
- `auto_load` (BOOL, default 1)

Schema JSON:

```json
{
  "watch": [
    {
      "name": "score",
      "addr": 49280,
      "bank": -1,
      "type": "u8",
      "fmt": "hex"
    },
    {
      "name": "deref_HL",
      "addr": 0,
      "bank": -1,
      "type": "u8",
      "fmt": "hex",
      "mode": "expr_deref",
      "expr": "[HL]"
    }
  ]
}
```

Chybějící pole (`fmt` / `length` / `bit_index` / `mode` / `expr`) se při
loadu nahradí defaulty.

## Save / Load (nabídka File)

| Položka | Akce |
|---------|------|
| **Save** | Uloží do default per-arch souboru bez dialogu |
| **Save As...** | Otevře file dialog pro výběr cílové cesty |
| **Load...** | Otevře file dialog, pak se zeptá ("Replace Watches?", tlačítko `Replace`) a současné řádky nahradí obsahem souboru |
| **Clear All...** | Zeptá se ("Clear All Watches?", tlačítko `Clear`) a smaže všechny řádky; dostupné, jen když nějaké řádky jsou |

V potvrzovacích dialozích Esc a `Cancel` ruší. Červené tlačítko (smazání,
nahrazení) Enter nestiskne, je potřeba na něj kliknout.

Výsledek akce (např. "Saved to ..." nebo "Load failed (parse/I/O
error)") se zobrazuje ve stavovém řádku a zůstává až do další akce;
chyba je červeně.

## Příklady použití

### 1. Sledovat scratch byte hry

Mode `Address`, addr `0xC080`, type `u8`, fmt `hex`. Hodnota se mění za
běhu jak hra zapisuje. Pravý klik na Value -> přepnout na `dec` pro
lidsky čitelnější zobrazení skóre.

### 2. Sledovat 16-bit score s little-endian uložením

Mode `Address`, addr `0x4080`, type `u16le`, fmt `dec`. Watch přečte 2
bajty na adrese a interpretuje je jako LE word.

### 3. Sledovat byte na adrese, kterou ukazuje HL

Mode `Expression (pointer deref)`, expr `HL`, type `u8`. Pozor: `[HL]`
v deref módu znamená double-indirect (= z paměti na adrese `*HL` se
vezme dalši adresa). Pro single-indirect ("byte na pozici HL") použijte
prostý `HL` v deref módu.

### 4. Sledovat user var `$framecnt`

Mode `Expression (scalar)`, expr `$framecnt`, type `i32le` (nebo `u8` /
`u16le` podle rozsahu). Hodnota = aktuální obsah user var z `$vars`
panelu, vhodné pro počítadla nastavená smart BP akcemi.

### 5. Sledovat I/O port `0xCE` (Border/BCOL)

Mode `Expression (scalar)`, expr `port[0xCE]`, type `u8`, fmt `bin`.
Vidíme bitové pole portu bez side-efektu (nesimuluje IORQ read).

## Vazba na další panely

- **Symbols** - resolve symbol jména v Address inputu probíhá přes
  symbol DB.
- **Breakpoints / smart BP podmínky** - sdílejí expression engine,
  identické konstrukce v podmínkách smart BP.
- **`$vars` panel** - identifikátor `$name` ve výrazu čte user var
  nastavený smart BP akcemi.
- **Memory Search** - pravé tlačítko na kandidátovi -> **Add to Watch**
  přidá nalezenou proměnnou sem (viz [Memory Search](memory-search.md)).
