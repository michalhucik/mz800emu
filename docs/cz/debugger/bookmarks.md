# Bookmarks - pojmenované adresové záložky

Okno **Bookmarks** umožňuje ukládat libovolné množství pojmenovaných
záložek na adresy (zadané hex literálem nebo jménem symbolu). Záložky
persistují přes restart emulátoru (per-arch JSON soubor) a klikatelně
přesměrují focus do libovolné disasm instance (#1 hlavní, #2-5
sekundární).

## Datový model

Záložka má tři vlastnosti:

- **id** - monotónní counter, perzistentní napříč session
- **user_input** - hex string (`0xE6CA`, `#1234`, `1234h`) nebo jméno
  symbolu (`MAIN_LOOP`); resolve probíhá dynamicky
- **comment** - nepovinný komentář

**Adresa je dynamická.** Storage drží jen `user_input` jako raw string;
při render UI se každý frame provádí resolve:

1. Pokus o parsing jako hex: `0x1234`, `0X1234`, `#1234`, `$1234`,
   `1234h`/`1234H`, holé hex `1234` (max 4 znaky, jen hex digits)
2. Fallback: lookup v symbol DB (case-sensitive)
3. Pokud i symbol selže, resolve `false` a řádek v UI je greyed disabled

**Důsledek:** symbol bookmark sleduje aktuální symbol DB - import nového
`.map` souboru se okamžitě promítne do Address sloupce i labelu.

## File format - JSON

```json
{
  "version": 1,
  "bookmarks": [
    {"id": 1, "input": "MAIN_LOOP", "comment": "hlavní výpočetní smyčka"},
    {"id": 2, "input": "0xE6CA", "comment": ""},
    {"id": 3, "input": "$1234", "comment": "screen RAM"}
  ]
}
```

Auto-load probíhá při startu emulátoru, auto-save při ukončení, oboje
podle níže uvedených cfg klíčů.

Cfg sekce `[BOOKMARKS]`:

| Klíč | Typ | Default |
|------|-----|---------|
| `bookmarks_file` | string | per-arch (`mz800.bookmarks`, `mz1500.bookmarks`, `mz700.bookmarks`) |
| `bookmarks_auto_save` | bool | true |
| `bookmarks_auto_load` | bool | true |

## UI okno

Aktivace: top menu **Debugger -> Bookmarks** nebo zkratka Alt+Shift+B.
Default closed. Výchozí velikost 700x420, nejmenší 480x240.

### Layout

```
+----------------------------------------------------------------------+
| Bookmarks                                                        [X] |
+----------------------------------------------------------------------+
| File                                                                 |
+----------------------------------------------------------------------+
| [+ Add] [Filter by label, comment...  3 / 3]   0 selected  [Delete]  |
+----------------------------------------------------------------------+
| Bookmark [________] [Insert PC] Comment [________] [Cancel] [Add]    |
+----------------------------------------------------------------------+
| [ ] | OWN | LABEL          | ADDRESS | COMMENT          |            |
| [ ] | [U] | [>] MAIN_LOOP  | 0xE6CA  | hlavní smyčka    | [x]        |
| [ ] | [U] | [>] 0x1234     | 0x1234  | (no comment)     | [x]        |
| [ ] | [U] | [>] NO_SUCH    | ----    | invalid sym      | [x]        |
+----------------------------------------------------------------------+
| Saved to <soubor>                                                    |
+----------------------------------------------------------------------+
```

Shora dolů: nabídková lišta s nabídkou `File`, lišta nástrojů (vlevo
`Add` a pole filtru, vpravo text `N selected` a tlačítko `Delete`),
formulář přidání (jen po stisku `Add`), tabulka a stavový řádek s
výsledkem poslední souborové akce (chyba je červeně).

Bez záložek je místo tabulky text `No bookmarks yet` s tlačítkem `Add
Bookmark`, které otevře formulář přidání.

### Add form

Formulář přidání je jeden řádek pod lištou nástrojů; otevírá a zavírá
ho tlačítko `Add` v liště:

- **Bookmark** - textové pole (zástupný text "address or symbol") +
  **`Insert PC`** (vloží aktuální `PC` jako `#XXXX` do pole)
- **Comment** - textové pole
- **`Cancel`** a **`Add`**

Enter v kterémkoli poli nebo tlačítko `Add` záložku založí a formulář
zavře. Tlačítko `Add` je při prázdném poli Bookmark zakázané; Enter s
prázdným polem vypíše pod řádek červeně "Address or symbol required".
Esc, `Cancel` nebo opětovný stisk `Add` v liště formulář zavře a
rozepsané hodnoty zahodí.

### Tabulka

6 sloupců:

| # | Sloupec | Obsah | Šířka |
|---|---------|-------|-------|
| 0 | (výběr) | checkbox řádku + třístavový checkbox v záhlaví | fixed |
| 1 | Own | značka, kdo záznam vytvořil | fixed |
| 2 | Label | tlačítko se šipkou + text popisku | flex |
| 3 | Address | dynamický hex `0xXXXX` nebo `----` | fixed |
| 4 | Comment | komentář (dvojklik = úprava) | flex |
| 5 | (křížek) | smazání řádku bez dotazu | fixed |

Vybraný řádek je zvýrazněný podkladem a pruhem u levého okraje.

**Sloupec Label** obsahuje:

- **Tlačítko se šipkou:**
  - LMB klik -> focus v primární disasm instanci (Disassembly #1)
  - RMB klik -> nabídka "Show in Disassembly (main)", "Show in
    Disassembly #2" až "#5"
  - Disabled pokud adresa není resolvable
  - Tooltip: "Focus in primary disassembly. Right-click for additional actions."
- **Text popisku** (= `user_input`, případně symbol jméno):
  - Dvojklik -> úprava v buňce (tooltip "Double-click to edit the
    address or symbol.")
  - Zašedlý, pokud adresa není resolvable

**Sloupec Comment:**

- Dvojklik -> úprava v buňce
- Zobrazí `(no comment)` pokud je komentář prázdný

### Inline edit

Dvojklik na Label nebo Comment otevře úpravu přímo v buňce:

- Sloupec Label -> textové pole s aktuálním `user_input`
- Sloupec Comment -> textové pole s aktuálním komentářem

**Klávesy:**

- **Enter** nebo klik mimo pole -> uloží změnu
- **Escape** -> zruší úpravu

Prázdný Label se neuloží: pod polem se objeví červeně "Address or symbol
required" a úprava pokračuje.

### Filter

Pole filtru v liště nástrojů má vlevo lupu a zástupný text `Filter by
label, comment or address`, vpravo počet `zobrazeno / celkem`. U
neprázdného filtru je v poli křížek, který text smaže. Case-insensitive
substring match nad:

- `user_input` (raw vstup)
- resolved label (symbol jméno pokud `user_input` je hex)
- `comment`
- adresou zapsanou čtyřmi hex číslicemi (např. `E6CA`)

Prázdný filter zobrazí všechny záložky. Když filtrem neprojde žádný
řádek, je místo tabulky text `No rows match the filter.` s tlačítkem
`Clear Filter`.

### 3-state checkbox v header sloupce výběru

Vizualizuje stav selekce napříč viditelnými řádky (= po aplikaci filtru):

| State | Symbol | Akce na klik |
|-------|--------|--------------|
| **none** | prázdný čtvereček | select all visible |
| **some** | čtvereček s pomlčkou | select all visible |
| **all** | zaškrtnutý čtvereček | deselect all visible |

### Mazání

- Křížek na konci řádku smaže záložku hned.
- Tlačítko `Delete` v liště nástrojů a klávesa Delete smažou vybrané
  záložky. Jedna vybraná se smaže hned; při více vybraných se okno
  zeptá ("Delete Selected Bookmarks?", tlačítko `Delete`). Klávesa
  Delete působí, jen když se právě nepíše do textového pole.

### File ops

Souborové akce jsou v nabídce `File`:

- **Save** - rychlý save do default file
- **Save As...** - file dialog, save na zvolenou cestu
- **Load...** - file dialog, replace mode (nahradí současný seznam);
  před nahrazením se okno zeptá ("Replace All Bookmarks?", tlačítko
  `Replace`)
- **Merge...** - file dialog, append mode (přidá záložky, deduplikace
  podle ID a stejného obsahu); neptá se

V potvrzovacích dialozích Esc a `Cancel` ruší. Červené tlačítko (smazání,
nahrazení) Enter nestiskne, je potřeba na něj kliknout.
Výsledek akce (např. "Saved to ..." nebo "Load failed (parse/I/O
error)") se vypíše do stavového řádku.

## Klikatelné chování tlačítka se šipkou

**LMB klik**: focus v primární disasm instanci (Disassembly #1):

1. Pokud je hlavní debug okno zavřené, otevře se
2. Pokud `follow_pc=true` a emu běží, follow_pc se trvale vypne
3. Disasm se nasměruje na adresu záložky

**RMB klik** otevře nabídku s 5 položkami: "Show in Disassembly (main)"
a "Show in Disassembly #2" až "#5".
Pro sekundární okno se okno otevře, nastaví focus a (pokud emu běží)
trvale vypne Follow PC.

## Přidání záložky z Disassembly

V right-click context menu sekce Disassembled je položka **"Add to
bookmarks"**:

1. Pokud na adrese existuje symbol, použije se jméno symbolu jako
   `user_input`. Jinak se použije hex literál `#XXXX`.
2. Záložka se vloží s prázdným komentářem.
3. Okno Bookmarks se otevře, aby uživatel viděl přidanou záložku a
   případně doplnil komentář.

Stejná položka je dostupná v RMB popupu tlačítka PC v panelu detailu
události na záložce History okna I/O Ports.

## Vazba na další panely

- **Disassembly** ([disassembly.md](disassembly.md)) - cíl LMB/RMB
  z tlačítka se šipkou i položky "Add to bookmarks" v context menu.
- **Symbols** - resolve symbol jména na adresu probíhá přes symbol DB;
  import `.lbl`/`.map` se okamžitě promítne do tabulky bookmarks.
- **I/O Ports History** - RMB popup nad klikatelným PC nabízí "Add to
  bookmarks".

## Známá omezení

1. **Multi-select**: per-row checkbox + hromadné `Delete` v liště
   nástrojů. Není Ctrl/Shift range select ani Click-and-Drag pro range.
2. **Comment max length** je soft 256 znaků (UI buffer); storage
   akceptuje delší texty.
