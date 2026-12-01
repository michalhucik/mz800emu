# Memory Browser - Memory Diff a znaky PCG

**Memory Diff** je samostatné okno nad Memory Browser jádrem: porovnává
side-by-side dva zdroje (živou paměť nebo snapshot) a zvýrazňuje rozdíly.
Je nezávislé na hlavním Memory Browser oknu (singleton), ale sdílí s ním
definici regionů a layerů (viz [layers-regions](layers-regions.md)).
Znaky PCG MZ-1500 se upravují v okně **PCG Editor** (oddíl 2).


## 1. Memory Diff (V5)

Okno pro porovnání dvou zdrojů dat (A a B) side-by-side. Zvýrazní byty,
které se mezi A a B liší, a ukáže souhrnnou statistiku.

### 1.1 Otevření

| Cesta | Akce |
|---|---|
| **Menu** Debugger -> Memory Diff | Otevře / zavře okno (singleton) |

V5 nemá vyhrazenou klávesovou zkratku - okno se otevírá výhradně přes menu.

### 1.2 Layout

Odshora dolů:

1. Řádek **A** a řádek **B** - každý zdroj má barevný štítek (A modře,
   B jantarově), výběr regionu, výběr režimu, tlačítko **Take Snapshot**
   (dřív Snapshot Now) a stav: `live`, velikost pořízeného snapshotu
   (`65536 B`) nebo jantarové `no snapshot`. Vpravo je zaškrtávátko
   **Snapshot A at pause** / **Snapshot B at pause** (viz 1.5), v řádku
   B navíc tlačítka **Refresh** (dřív Refresh A+B) a **Export...**.
2. Pruh souhrnu: **Changed** s počtem odlišných bytů (viz 1.7) a vpravo
   přepínač **Only changed rows** (viz 1.8).
3. Výpis po 16 bytech: offset v regionu (4, 6 nebo 8 hex číslic podle
   velikosti delšího zdroje; dřív vždy 8), 16 bytů A, oddělovač `|`,
   16 bytů B. Byty, které se mezi A a B liší, mají v obou polovinách
   jantarový podklad (dřív magenta); byte za koncem kratšího zdroje je
   `--`.
4. Stavový řádek: vlevo region a stav obou zdrojů
   (`A: Logical Z80, live    B: Logical Z80, snapshot`), po exportu na 5 s
   zeleně výsledek; vpravo počet řádků výpisu.

Po otevření je A = **Live** a B = **Snapshot**, oba nad logickým adresním
prostorem Z80; B zatím nemá snapshot, proto okno místo výpisu ukáže
**No snapshot of B yet** s tlačítkem **Take Snapshot** (dřív celá paměť
vyznačená jako změněná). Stejně tak zdroj, jehož region nejde číst
(**Source A has no data**). Výchozí velikost okna je 1040 x 560.
**Esc** okno zavře (ne pod otevřenou nabídkou nebo dialogem).

### 1.3 Region a režim zdroje

- **Region** - dropdown přes všechny registrované regiony (logický adresní
  prostor Z80, fyzická RAM, VRAM, PCG bank, ...). A i B mají region
  každý svůj, porovnávají se byty se stejným offsetem.
- **Režim** - jak zdroj získává data:

| Režim | Význam |
|---|---|
| **Live** | Aktuální obsah regionu, čte se v každém snímku UI |
| **Snapshot** | Obsah pořízený tlačítkem **Take Snapshot** (nebo **Refresh**); drží se, dokud ho nepořídíš znovu. Se zapnutým **Snapshot A/B at pause** se navíc obnoví při každé pauze emulátoru (viz 1.5) |

Dřívější třetí režim **Auto @ pause** nahradilo zaškrtávátko
**Snapshot A at pause** / **Snapshot B at pause** u zdroje v režimu
Snapshot (dřív platil jen spolu se zaškrtávátkem Auto-snapshot at pause).

Změna regionu nebo režimu zahodí snapshot daného zdroje. Region větší
než 4 MB se ořízne na prvních 4 MB.

Typické kombinace:

- A = **Live**, B = **Snapshot** - "co se změnilo od posledního Take Snapshot"
- A = **Snapshot**, B = **Snapshot** - porovnání dvou různých momentů
  (každý zdroj pořízený jindy)
- A = **Snapshot** se **Snapshot A at pause**, B = **Live** - "co se
  změnilo od poslední pauzy" (po pokračování emulace)

### 1.4 Take Snapshot a Refresh

- **Take Snapshot** (u každého zdroje, aktivní jen v režimu Snapshot)
  pořídí aktuální obsah regionu daného zdroje. Předchozí snapshot se
  přepíše bez potvrzení.
- **Refresh** pořídí nový snapshot u obou zdrojů, které nejsou
  v režimu Live.

### 1.5 Snapshot A at pause, Snapshot B at pause

Zaškrtávátko vpravo v řádku zdroje (aktivní jen v režimu Snapshot). Je-li
zapnuté, při **každém** přechodu emulátoru do pauzy (manuální stop, hit
breakpointu, krok) pořídí zdroj nový snapshot. Snapshot tedy zachycuje
stav **v okamžiku pauzy**. Počet pauz, při kterých se snapshot pořídil,
ukazuje vpravo stavový řádek (`Snapshots at pause: N`), dokud je
zaškrtávátko u některého zdroje zapnuté. Workflow:

1. Nastav A = **Snapshot**, zapni **Snapshot A at pause** a B = **Live**.
2. Stopni emulátor (A teď drží stav v okamžiku pauzy).
3. Pokračuj v emulaci a vykonej akci ve hře (např. seber předmět).
4. B ukazuje aktuální stav - jantarový podklad zvýrazní, co se od pauzy
   změnilo.

### 1.6 Export

Tlačítko **Export...** (v řádku B) otevře dialog pro uložení textového
reportu (přípony `.txt`, `.diff`). Úspěch ohlásí stavový řádek
(`Exported N lines to soubor.txt`), chybu okénko **Export Error**.
**Export...** je zakázaný, dokud některý zdroj nemá data (typicky B před
prvním snímkem); důvod řekne bublina. Řádek `Changed` v hlavičce počítá
stejně jako pruh souhrnu (z velikosti delšího zdroje, s procentem);
řádky rozdílů mají formát beze změny:

```
# Memory Diff export
# Source A size: 65536, Source B size: 65536
# Changed: 3 of 65536 bytes (0.00 %)
#
0000C010: 50 -> AA
0000C012: 13 -> 99
0000C014: 00 -> 01
```

Řádek `offset: A -> B` pro každý odlišný byte (nejvýš 1 000 000 řádků).
Mají-li zdroje různou velikost, na konci je poznámka `tail mismatch`.

Vhodné jako příloha k bug reportu nebo pro audit log.

### 1.7 Statistika

Pruh souhrnu nad výpisem (dřív spodní řádek okna):

- **Changed** `X of Y bytes (Z %)` - počet odlišných bytů X z Y pozic
  výpisu (Y je velikost delšího zdroje). Byty, které má jen delší zdroj,
  se počítají jako odlišné, procento tedy nepřesáhne 100. Když některý
  zdroj nemá data, je místo počtů `-`.
- Mají-li A a B různou velikost, přibude jantarové
  **sizes differ: A ..., B ... bytes** (dřív [size mismatch A=... B=...]).

### 1.8 Only changed rows

Přepínač vpravo v pruhu souhrnu (nová volba, ve výchozím stavu vypnutý,
pamatuje se v konfiguraci, sekce `[MEMORY_DIFF_WINDOW]`, klíč
`only_changed_rows`). Zapnutý skryje řádky výpisu, ve kterých se A a B
neliší; každý souvislý blok skrytých řádků (i na začátku a na konci)
nahradí řádek **N unchanged rows hidden** přes šířku výpisu. Stavový řádek
pak ukazuje `X of Y rows` (řádky se změnou z všech řádků). Když se A a B
neliší vůbec, okno místo výpisu ukáže **No changed bytes** s tlačítkem
**Show All Rows**, které přepínač vypne. Seznam zobrazených řádků se
sestavuje jen při změně dat, ne v každém snímku.

### 1.9 Use cases

| Scénář | Postup |
|---|---|
| Najít, kde hra drží stav (HP, skóre, pozici) | A = Snapshot, Take Snapshot, vykonat akci ve hře, B = Live -> zvýrazněné byty jsou kandidáti (Only changed rows ukáže jen je) |
| Ověřit, že cheat / freeze drží | Totéž nad bytem HP, nechat hráče utrpět damage -> hodnota stejná = freeze funguje |
| Porovnat dva save stavy | Load `.mzs` A, A = Snapshot + Take Snapshot, load `.mzs` B, B = Live -> rozdíly mezi save body |


## 2. Znaky PCG (jen MZ-1500)

Znaky PCG (Programmable Character Generator) MZ-1500 se prohlížejí
a upravují v okně **PCG Editor**: všech 1024 znaků v barvách obrazovky,
plátno s nástroji kreslení, transformace, undo, zápis do stroje a sada
znaků v souboru. Z Memory Browseru do něj vede položka **Show in PCG
Editor** v kontextové nabídce regionu **PCG bank 1**, **2** nebo **3**
(pravé tlačítko myši nad bajtem): okno se otevře a vybere znak, do kterého
bajt patří (adresa / 8). Viz [PCG Editor](../pcg-editor.md).

Dřívější malý editor jednoho znaku jedné roviny (položka **Edit glyph
(single plane)...**) byl odstraněn; okno PCG Editor umí totéž a víc.
Surové bajty rovin jdou dál upravovat přímo v Memory Browseru.



## 3. Související

- [memory-browser](README.md) - hlavní okno Memory Browser
- [layers-regions](layers-regions.md) - definice regionů a layerů
  (nutné pro výběr regionu v Diff i navigaci v PCG)
- [search](search.md) - hledání bytových vzorů (užitečné společně
  s Diff pro lokalizaci state proměnných)
