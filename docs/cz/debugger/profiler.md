# CPU Profiler - per-funkce agregace T-states

## 1. Co je to a k čemu

**CPU Profiler** je samostatné dokovatelné ImGui okno, které agreguje
T-states (= takty Z80) per funkce. Pro každý unikátní cíl volání
(CALL / RST / IRQ accept / NMI) drží:

- **Calls** - počet vstupů
- **Inclusive cycles** - součet T-states včetně času stráveného ve vnořených
  voláních
- **Exclusive cycles** - součet T-states bez času vnořených volání
  (= "vlastní" práce funkce)
- **Min/Max inclusive** - nejkratší a nejdelší jeden call

Profiler odpovídá na otázky typu "ve které rutině trávím nejvíc času",
"kolikrát se ta rutina volá za frame", "jak dlouho běží IRQ handler".

Na záložce Functions není granularita per instrukce, ale per CALL (= per entry
adresa funkce). Čas po jednotlivých instrukcích ukáže záložka **Per PC**
(sekce 10). Pro analýzu jednotlivých scanline rutin použij sibling
okno **Callstack** + **Stack Monitor**.

Profiler je postavený jako listener nad callstack subsystémem, tedy
automaticky zdědí všechny záběry callstacku (CALL/RST/IRQ accept/RETI),
ale i jeho limity (= multi-stack OS, banking, viz sekce 6).


## 2. Aktivace subsystému

Profiler je **vypnutý** při startu emulátoru. Zapnout lze:

| Cesta | Co se stane |
|---|---|
| **INI klíč** `[PROFILER] active=1` | Subsystém aktivován při startu, persistuje přes save/load INI |
| **CLI flag** `--profiler` | Force ON nad INI hodnotu při startu |
| **Menu** Debugger -> CPU Profiler | Otevře okno a aktivuje subsystém |
| **Klávesa** Alt+Shift+P | Toggle CPU Profiler okno |
| **Tlačítko Start** v liště nástrojů | Start měření za běhu emulátoru |

Profiler je listener nad callstack subsystémem. Zapnutí profileru
automaticky vynutí zapnutí callstacku (= callstack se zapne i když ho
uživatel explicitně nezapnul). Při deaktivaci profileru callstack:

- vrátí zpět do **OFF**, pokud ho zapnul profiler (= ownership)
- ponechá **ON**, pokud ho měl uživatel zapnutý už před zapnutím profileru

Tím se profiler chová předvídatelně - žádné nečekané "callstack stále
běží" po Stop Profileru.


## 3. Workflow

Typický průchod:

1. **Načti symboly** (volitelné, ale doporučené) - File -> Load symbols,
   formáty `.sym` / `.lbl` / `.map` / NoICE. Profiler ukáže jména
   funkcí místo `func_C123`.
2. **Otevři okno** přes menu Debugger -> CPU Profiler, nebo přes
   Alt+Shift+P.
3. **Klikni Start** v liště nástrojů. Stavový řádek ukáže **Running**.
4. **V emulátoru spusť program** nebo herní úroveň, kterou chceš
   profilovat. Cycles se průběžně sčítají.
5. **Klikni Stop**. Stavový řádek ukáže **Stopped**. Data v tabulce
   zůstávají k dispozici (= Stop nezahodí agregátor).
6. **Prohlédni tabulku**. Řazení podle Excl % / Calls / Max - klikem na
   hlavičku sloupce.
7. **Export...** (volitelně) - CSV pro post-process v Excelu / Python.

**Reset** explicitně vymaže agregátor (když jsou data, nejdřív se
zeptá). Bez Reset Profiler kumuluje data od posledního Start (= další
Start bez Reset pokračuje v agregaci).


## 4. Metriky a sloupce tabulky

| Sloupec | Význam |
|---|---|
| **Function** | Symbol z databáze (NoICE / .map / .sym / .lbl), jinak `func_XXXX` |
| **Address** | Vstupní adresa funkce (CALL target) v hex, např. `0x1F30` |
| **Kind** | CALL / RST / IRQ-IM0 / IRQ-IM1 / IRQ-IM2 / NMI (přerušení a NMI modře) |
| **Calls** | Počet párovaných on_enter eventů |
| **Excl %** | Exclusive cycles jako % ze součtu Excl všech viditelných řádků (po filtru a štítcích) |
| (bez záhlaví) | Modrý proužek, jehož délka odpovídá hodnotě Excl % (jen zobrazení, nejde podle něj řadit) |
| **Excl** | Exclusive cycles (= bez vnořených volání) |
| **Incl** | Inclusive cycles (= včetně vnořených) |
| **Avg** | Inclusive / Calls (= průměrný inclusive čas jedné instance) |
| **Min** | Nejkratší jeden call (inclusive) |
| **Max** | Nejdelší jeden call (inclusive) |

### Inclusive vs Exclusive - klíčové rozlišení

Mnemonika přes slovní význam:

- **Incl = INCLUDING children** = "celkový čas od entry funkce po její
  return, **včetně** vnořených volání"
- **Excl = EXCLUDING children** = "**jen vlastní práce** této funkce,
  **bez** času potomků"

Vztah: `Excl = Incl - sum Incl(potomků volaných uvnitř funkce)`.
Tj. `Excl <= Incl` vždy. Pro listovou funkci (= nic nevolá) platí
`Excl == Incl`.

Příklad:

```
parent:                  ; entry CALL parent
    LD A, 5              ;   2 T  vlastní
    LD B, 3              ;   2 T  vlastní
    CALL child           ;  17 T  vlastní (call setup) + 50 T uvnitř child
    LD C, A              ;   1 T  vlastní
    RET                  ;  10 T  vlastní
                         ; -----
                         ;  32 T vlastní + 50 T v child = 82 T celkem
child:
    ; (= 50 T strávených uvnitř)
    RET
```

| Funkce | Calls | Excl | Incl | Avg |
|--------|------:|-----:|-----:|----:|
| parent | 1     | 32   | **82** | 82  |
| child  | 1     | 50   | **50** | 50  |

`parent.Incl = 82` (= celkem od CALL po RET)
`parent.Excl = 32` (= 82 - 50 children = vlastní instrukce parenta)

### Kdy se na co dívat

| Otázka | Sort by | Hledej |
|--------|---------|--------|
| Co reálně spaluje CPU? | `Excl %` desc | Hot-spoty - funkce s velkým Excl jsou úzkým hrdlem |
| Kde se tráví čas v call stromu? | `Incl` desc | Funkce s vysokým Incl ale nízkým Excl jsou "dispatchers" - hodně volají, vlastní práce málo |
| Krátké volání tisíckrát vs jedno dlouhé? | `Calls` desc + `Avg` | Vysoký Calls + nízký Avg = micro-overhead |
| Variabilita rasterových rutin? | filter na rutinu | `Min ~ Max` = stabilní; `Max >> Min` = občasný slow path |

### Suma sloupců

- `sum Excl` všech entry = **Total cycles** (= 100 % CPU času v
  rozpoznaných voláních, zbytek = kód mezi calls a IRQ)
- `sum Incl` > Total cycles - vnořená volání se počítají v každém
  rodiči + zvlášť jako jejich vlastní entry. Proto je podíl Incl
  (sloupec `Inclusive_pct` v CSV exportu) jiné měřítko než `Excl %`.


## 5. UI ovládání

### Okno

Okno **CPU Profiler** má výchozí velikost 1000 x 560 (nejmenší 720 x
320). Nahoře je lišta záložek **Functions**, **Per PC** a **Coverage**
(zvolená záložka má pod jménem modrou linku). Každá záložka má jednu
lištu nástrojů, pod ní tabulku a dole stavový řádek s kontrolkou
(zelený plný kruh = běží, dutý kroužek = stojí) a textem **Running**
nebo **Stopped**. Kreslí se a s emulátorem komunikuje jen zvolená
záložka. Esc okno nezavírá.

Čísla adres jsou v tabulkách a stavových řádcích všech tří záložek
zapsaná s předponou `0x` (např. `0x1F30`). Chyby exportu ukazuje
okénko s tlačítkem **OK** (zavřou ho i Enter a Esc).

Tento oddíl popisuje záložku Functions; Per PC viz oddíl 10, Coverage
oddíl 11.

### Lišta nástrojů

Zleva:

- **Start / Stop** - hlavní (modré) tlačítko, vypínač měření
  (= equivalent INI active toggle). Zapne i callstack, pokud je
  potřeba.
- **Filtr** - pole se zástupným textem "Filter by name or address".
  Hledá podřetězec ve jménu funkce a v adrese, a to v zápisu `1F30`
  i `0x1F30`; velikost písmen nerozhoduje. Uvnitř pole je počet
  zobrazených a všech řádků (např. `6 / 48`) a křížek, který filtr
  smaže.
- **CALL**, **RST**, **IRQ**, **NMI** - přepínací štítky podle druhu
  vstupu; zapnutý štítek = řádky toho druhu jsou vidět. **IRQ** platí
  pro přijetí přerušení v IM 0, 1 i 2. Data vypnutých druhů zůstávají
  v agregátoru, jen se nezobrazují.
- **Ikona nápovědy** - stručný přehled ovládání.

Vpravo:

- **Export...** - uloží do CSV řádky, které jsou vidět (po filtru
  a štítcích), v aktuálním pořadí (oddíl 7). Bez viditelných řádků je
  tlačítko zakázané.
- **Reset** - vyčistí agregátor; čítače ve stavovém řádku jdou na 0.
  Když jsou data, nejdřív se zeptá ("Reset Profiler?", tlačítka
  **Cancel** a **Reset**).

### Řazení

Klikni na hlavičku sloupce. Druhý klik obrátí směr. Výchozí řazení je
Excl % sestupně. Použije se jen první klíč řazení (Shift+klik na další
záhlaví nic nezmění). Řazení a šířky sloupců si pamatuje soubor
rozvržení oken podle ID tabulky; tabulky
všech tří záložek mají nové ID, takže dřív uložené šířky a řazení se do
nich nepřenesou.

Funkce bez symbolu se jmenuje `func_XXXX` a je šedá.

### Hover, levý klik, pravý klik na řádku

- **Hover** zobrazí tooltip s názvem funkce, adresou, kindem, počty
  calls/cycles a min/max/avg
- **Levý klik** řádek vybere (zvýraznění s modrým pruhem vlevo)
  a otevře / zaměří **Disassembly #1** na entry adrese funkce
- **Pravý klik** otevře context menu:
  - **Set Breakpoint** - vloží BP na entry adresu
  - **Add Bookmark** - přidá bookmark s názvem sym nebo `#XXXX`
    fallback a otevře Bookmarks okno
  - **Show in Disassembly #2 / #3 / #4 / #5** - otevře / zaměří
    sekundární disasm slot na entry adrese

### Prázdná tabulka

Když tabulka nemá co ukázat, ukáže místo ní text:

| Text | Kdy | Tlačítko |
|---|---|---|
| "No data from the emulator yet." | Před první odpovědí emulátoru | - |
| "The function profiler is stopped" | Profiler stojí a nemá data | **Start** |
| "No calls recorded yet" | Profiler běží, ale ještě nic nezachytil | - |
| "No rows match the filter." | Filtr nebo štítky skryly všechny řádky | **Clear Filter** (smaže filtr a zapne všechny štítky) |

### Status bar

Spodní řádek okna, vlevo:

- **Kontrolka** a **Running** / **Stopped** - běh subsystému
- **Overflow N** (jantarově, jen při přetečení)

Vpravo text "Total cycles N   Calls N   IRQ N   Unmatched N   Buckets
N"; vysvětlení všech položek je v jedné bublině nad tímto textem:

- **Total cycles** - celkový profilovaný čas (T-states) od posledního
  resetu, = `sum Excl` všech bucketů
- **Calls** - celkem on_enter eventů (= součet sloupce Calls)
- **IRQ** - kolik z `Calls` bylo IRQ/NMI accept (= ne CALL/RST)
- **Unmatched** - viz níže
- **Buckets** - viz níže

### Unmatched

Counter exit eventů, kde callstack subsystém nemohl spárovat
`RET`/`RETI`/`RETN` s odpovídajícím `CALL`/`RST`/`IRQ accept`.
Tedy "návrat bez známého volání".

Vzniká v patternech:

1. **PUSH+RET trampolína** - kód si na stack pushne adresu a udělá
   `RET` místo `JP/JR`:
   ```asm
   LD HL, target
   PUSH HL
   RET            ; skok na target, ale callstack to neviděl jako CALL
   ```
   Pak target zavolá `RET` -> callstack má prázdný shadow stack ->
   "unmatched". Typicky **BDOS dispatch tabulky v CP/M**.

2. **longjmp pattern** - skok přes několik framů zpět (např. error
   handler co restoruje SP do hloubky N framů zpět a vrátí se).

3. **Self-modifying RET adresa** - kód si přepíše návratovou adresu
   na stacku -> callstack vidí jiný RET cíl než očekává.

4. **ISR-via-RET** - starší programy občas končí ISR `RET` místo
   `RETI`/`RETN` (pro Z80 PIO bez kaskádování IRQ ekvivalentní).

Profiler tyto eventy zahodí (`++unmatched_returns`) a **ignoruje je
v agregátoru** (= žádný update Calls/Cycles). Pro tento exit nemáme
párový enter, takže nelze spočítat inclusive cycles.

Interpretace hodnoty:

| Unmatched | Význam |
|-----------|--------|
| 0 nebo pár jednotek | OK, data spolehlivá |
| Roste pravidelně | Multi-stack OS pattern (CP/M BDOS, NIPOS) - profiler data **nejsou přesná** |
| Pravidelné desítky/s | Zvaž zda profilovaný kód není heavy PUSH+RET dispatch (DSL interprety, FORTH) |

### Buckets

Počet unikátních `(target_addr, kind)` záznamů v agregátoru.
Profiler drží hash mapu kde:

- **klíč** = vstupní adresa funkce (= CALL target / RST vector /
  IRQ ISR start) + kind (CALL/RST/IRQ-IM0/.../NMI)
- **hodnota** = řádek tabulky s metrikami (calls, excl, incl, ...)

Bucket vzniká **při prvním vstupu** do dané (adresa, kind)
kombinace. Mazají se jen explicit Reset.

Sanity check:

| Buckets | Význam |
|---------|--------|
| 0 | Profiler ještě nic nezachytil (po reset / před start) |
| desítky až stovky | Typický rozsah pro Z80 hru nebo demo |
| tisíce a roste | Možný SMC kód / banked code se mísí - data agregátoru zaplaveny adresami které nejsou stabilní symboly |

Paměťová stopa: každý bucket ~64 B. 10 000 bucketů ~ 640 KB,
prakticky neomezené.


## 6. Omezení

### Multi-stack OS (CP/M BDOS, NIPOS, multitasking)

Callstack vede jeden shadow stack. Když OS přepne SP do jiné rutiny
(typicky BDOS volání do TPA programu), callstack vidí divergenci a
emituje synthetic DIVERGENT exit. Profiler tyto exity skipne (= do
`unmatched_returns`). Důsledek: u CP/M aplikací je profiler měření
**nepřesné** - jména/cycles se začnou míchat mezi TPA a BDOS scope.

Workaround: profiluj jen ne-CP/M kód (= IPL bootloader, single-stack
hry, ROM monitor).

### Banking

Profiler dělá bucket podle `(target_addr, kind)` - banking state se do
klíče nezahrnuje. Pokud stejná adresa znamená různý kód v různých bank
state (= typicky 0x0000-0x0FFF v MZ-800: ROM monitor vs RAM po SW1),
agregátor je smíchá do jednoho bucketu.

### SMC (self-modifying code)

Agregace per entry adresa - SMC kód = jeden bucket. Pokud rutina
přepisuje sama sebe a vrací z různých míst, profiler měří entrypoint,
ne aktuální cesty.

### Cycles wraparound

Interní counter cyklů je uint32 (~1224 sekund při 3.5 MHz, ~5.7 min při
14 MHz). Profiler si vede vlastní 64-bit baseline s wraparound detekcí
- bez ztráty přesnosti při dlouhých session. Po hard CPU reset by se
však baseline mohl zmást; v takovém případě udělej Profiler Reset.

### Pouze párovaná volání

Pokud rutina dělá `RET` přes jiný mechanismus (PUSH addr + RET
trampolína), inclusive cycles se vrátí do parent přes longjmp
divergence handling - ale samotný divergent exit profiler skipne
(unmatched_returns++). Pro neobvyklé control-flow patterny mohou
chybět data.


## 7. CSV export

Tlačítko **Export...** v liště nástrojů záložky Functions otevře save
dialog. Výstup je:

- **Encoding:** čisté UTF-8 bez BOM (moderní Excel UTF-8 detekuje sám,
  BOM by se v nástrojích bez BOM-awareness zobrazoval jako patvar)
- **Separator:** `,` (čárka)
- **Decimal:** `.` (= 12.34, ne 12,34) - locale-safe formátování, takže
  česká locale `cs_CZ` nerozbije strukturu
- **Line endings:** LF na všech platformách (Excel i LibreOffice ho
  přečtou)

Sloupce v CSV:

```
Function,Address,Kind,Calls,Exclusive_cycles,Inclusive_cycles,Exclusive_pct,Inclusive_pct,Avg,Min,Max
```

První řádek je hlavička. Adresa se v CSV zapisuje jako `1F30h` (jinak
než v okně, kde je `0x1F30`). Export zapíše jen řádky, které jsou
v tabulce vidět po filtru a štítcích **CALL** / **RST** / **IRQ** /
**NMI**, v aktuálním pořadí tabulky; procenta se počítají ze součtu
těchto řádků. Pro export celého agregátoru smaž filtr a zapni všechny
štítky.

Vzor použití pro Python post-process:

```python
import pandas as pd
df = pd.read_csv('profile.csv')
hot = df.sort_values('Exclusive_cycles', ascending=False).head(10)
print(hot[['Function', 'Calls', 'Exclusive_cycles', 'Avg']])
```


## 8. Persistence

Profiler data jsou **volatile** - mezi sessions emulátoru se nepřenáší.
Explicitní **Export...** je jediná cesta pro long-term storage.

V INI sekci `[PROFILER]` se ukládají jen:

- `active` - bool, auto-start subsystému při dalším spuštění emu
- `show_window` - bool, auto-open okna

Řazení a šířky sloupců tabulek ukládá ImGui sám do souboru rozvržení
oken (viz oddíl 5, Řazení).


## 9. Tipy

- **Načti symboly PŘED Start** - jinak vidíš `func_XXXX` jména. Pokud
  symboly načteš až po Start, jména se doplní, protože se tabulka při
  změně symbolů přestaví (= jména se hledají v okně, ne při záznamu).
- **Pro hot-spot hledání** - řazení podle Excl % sestupně. Nejhořejší entry
  = největší kandidát na optimalizaci.
- **Pro raster timing** - profiler není ten správný nástroj (granularita
  je per-CALL, ne per-scanline). Použij Stack Monitor + breakpointy na
  scanline pozici.
- **IRQ jako parent** - default je inclusive parent obsahuje IRQ čas.
  Tj. když IRQ přeruší main loop, čas IRQ se započítá do main inclusive
  i jako vlastní IRQ entry.
- **Reset před benchmark sekvencí** - jistota že měříš jen relevantní
  okno, ne historii.
- **Watch okno + Profiler současně** - hot-spot v Profileru -> Watch
  na promenné té rutiny -> uvidíš co rutina dělá s daty.


## 10. Záložka Per PC (profiler podle PC)

Okno CPU Profiler má tři záložky: **Functions** (vše popsané výše),
**Per PC** a **Coverage** (oddíl 11). Záložka Per PC počítá každou vykonanou instrukci podle
její adresy, bez ohledu na CALL a RET. Vidí proto i kód, na který se
skáče, obsluhy přerušení a smyčky v hlavním programu - to, co záložka
Functions přičte celé jedné funkci, tu je rozložené po jednotlivých
instrukcích.

Lišta nástrojů (zleva):

- **Start** (hlavní modré tlačítko) začne sbírat a smaže předchozí
  data, **Stop** sběr zastaví (data zůstanou).
- **From** a **To** - zobrazit jen adresy v rozsahu (hex, pole
  s předponou `0x`, např. `0x8000` až `0x8FFF`). Když je From větší
  než To, rozsah se prohodí.
- **Ikona nápovědy** - stručný přehled.
- Vpravo **Export...** - emulátor zapíše do CSV všechny vykonané
  adresy seřazené podle adresy, bez ohledu na rozsah a na zobrazené
  řádky; sloupce `pc,count,tstates,wait,tstates_pct`.
- Vpravo **Reset** data smaže; když jsou data, nejdřív se zeptá
  ("Reset Per-PC Profile?").

Levý klik na řádek ho vybere a otevře adresu v Disassembly #1, pravý
klik nabídne breakpoint a Disassembly #2-#5.

Sloupce:

| Sloupec | Význam |
|---|---|
| Address | adresa instrukce (logické PC) |
| Symbol | nejbližší načtený symbol na adrese nebo pod ní, `+N` = posun |
| Count | kolikrát se instrukce vykonala |
| T % | podíl na T-stavech všech instrukcí |
| T-states | T-stavy strávené v instrukci včetně čekacích stavů |
| Avg T | průměr na jedno vykonání |
| Wait | čekací stavy vložené hardwarem (přístup do VRAM, zápis do PSG); nula je šedá |

Tabulka ukazuje nejvýš 1000 řádků, které emulátor vybere podle
zvoleného sloupce řazení (výchozí T-states sestupně, tedy nejdražší
instrukce nahoře). Řazení sestupně podle T-states, Count, T % nebo
Wait ukáže 1000 nejvyšších hodnot, řazení podle Address vzestupně 1000
nejnižších adres rozsahu. Vzestupné řazení podle počtů jen obrátí
pořadí těchto 1000 řádků - neukáže nejnižší hodnoty ze všech adres.
Říkají to i bubliny záhlaví sloupců.

Když tabulka nemá co ukázat, ukáže místo ní text: bez dat "No data.
Press Start and let the emulation run." s tlačítkem **Start**, za běhu
sběru bez řádků "Collecting - the table fills while the emulation
runs.", a když v rozsahu From až To není žádná vykonaná adresa, "No
rows match the filter." s tlačítkem **Full Range** (rozsah 0x0000 až
0xFFFF).

Stavový řádek má vlevo kontrolku a **Running** / **Stopped**, vpravo
Instructions, Time, WAIT a Addresses N of M (zobrazené a všechny
vykonané adresy). Rozdělí uplynulý emulovaný čas od Startu na **instrukce**,
**HALT** (CPU stojí v instrukci HALT a čeká na přerušení) a **ostatní**
(hlavně přijetí přerušení). Čas v HALT je rezerva výkonu; program, který
na snímek čeká smyčkou místo HALT, ukáže tutéž rezervu jako instrukce
čekací smyčky.

Omezení:

- Blokové instrukce (LDIR, LDDR, ...) se počítají při každém opakování
  jako jedno vykonání.
- Paměťové banky se nerozlišují - kód na stejné adrese v různých
  bankách se sčítá.
- Za běhu sběru stojí každá instrukce jedno volání funkce navíc; po
  Stop se emulace nezpomaluje.

Stejná data jsou dostupná přes MCP (`emu_profiler_pc_*`, viz
mcp-server/tools-overview.md), vykonané adresy i jako bitmapa pro
pokrytí kódu (`emu_profiler_pc_bitmap`).

## 11. Záložka Coverage (pokrytí kódu)

Záložka **Coverage** sbírá pokrytí kódu: které instrukce se vykonaly
a kterým směrem šly podmíněné instrukce (obě větve, jen skok, jen
propad), na úrovni `branch` podle adresy, nebo na úrovni `detail` podle
verze kódu s čítači. Lišta nástrojů v jednom řádku ovládá sběr (Level,
Capacity, Start, Stop, Mark, From a To, Export..., Reset s dotazem),
seznam **State** vlevo vybírá řádky (neúplné větve, obě větve, všechny
podmíněné, nové od značky, vše) a ukazuje jejich počty, a klik na řádek
ho otevře v oknech Disassembly, která stejná data ukazují barevnými
značkami. Úplný popis: [code-coverage.md](code-coverage.md).
