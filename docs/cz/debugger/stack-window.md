# Okna zásobníku - Stack Monitor, Stack Regions, Stack History

**Stack Monitor** je samostatné plovoucí okno, které ukazuje surový
obsah paměti zásobníku v okolí aktuálního Z80 SP. Doplňují ho
pojmenované stack regiony se sledováním nejnižšího SP (watermark),
historie SP a heuristický odhad návratových adres.

**NENÍ to callstack** (= rekonstrukce CALL/RET historie); jde o pohled
na to, co Z80 SW reálně používá jako stack v paměti.

K Stack Monitoru patří dvě samostatná okna:

- **Stack Regions** - tabulka stack regionů (přidání, úprava, reset
  a smazání regionu, statistiky).
- **Stack History** - graf historie SP přes celé okno (= detailní průběh
  SP v čase).

## Otevření / zavření

| Okno | Menu | Zkratka |
|------|------|---------|
| Stack Monitor | Debugger -> Stack Monitor | Alt+S |
| Stack Regions | Debugger -> Stack Regions | Alt+Shift+S |
| Stack History | Debugger -> Stack History | Alt+Shift+H |

- Zkratka přepíná viditelnost okna.
- Stack Monitor má nabídku **View** s položkami **Stack Regions**
  (Alt+Shift+S) a **Stack History** (Alt+Shift+H). Okno Stack History
  má nabídku **View** s položkou **Stack Monitor** (Alt+S). Položka
  okno otevře a přenese do popředí.
- **Výchozí viditelnost:** Stack Monitor je při startu emulátoru
  zavřený. Uživatel ho otevírá explicitně přes menu nebo zkratku.
  Pozice a velikost oken se ukládá přes `imgui.ini`.
- Všechna tři okna sdílejí stejná data: vybraný region, záznam historie
  SP, vybraný vzorek historie a zobrazení značek změn.

## Stack Monitor

### Rozložení

```
+--- Stack Monitor ---------------------------------------------+
| View                                                          |
| +-----------------------------------------------------------+ |
| | SP      | Depth | Region          |        /!\ stack creep | |
| | 0x10E4  | 12 B  | [main        v] |                        | |
| +-----------------------------------------------------------+ |
| [History] [Center SP] [Breakpoint at SP-256]  [Reset Watermark]|
| | ADDRESS  BYTES  WORD  DECODE                        |        |
| | 10EE     34 12  1234  ret CALL 0x1231               |        |
| | 10EC     08 1E  1E08  ret CALL 0x1E05               |        |
| | 10E8     43 1F  1F43  ret CALL cc 0x1F40            |        |
| |>10E4     21 0E  0E21  ret RST 0x38                  | SP     |
| | 10E2     2E 35  352E  -                             |        |
| | 10D8     E8 EF  EFE8  -                             | min    |
| | ...                                                 |        |
| v SP history                                                  |
| [pruh značek změn]                                            |
| [graf SP přes celou šířku]                                    |
| Samples: 512   First SP 0x10EC at cycle 0   Last SP 0x10E6 ...|
| Slope: <sklon> SP/cycle                                       |
| [x] Show events                                               |
+---------------------------------------------------------------+
```

Okno má shora dolů: nabídku View, kartu souhrnu, lištu, tabulku paměti
kolem SP se svislým posuvníkem vlevo a dole sekci SP history (jen při
zapnuté historii).

Dokud nepřijdou první data (první chvíle po otevření), ukazuje okno
místo tabulky prázdný stav **No stack data yet**.

### Karta souhrnu

| Pole | Význam |
|------|--------|
| SP | Hodnota Z80 SP při poslední obnově, např. 0x10E4. `-`, dokud nepřijdou data. |
| Depth | Base vybraného regionu minus SP v bajtech, např. `12 B`. `-`, když není vybraný region nebo SP v něm neleží. |
| Region | Rozbalovací výběr: `(none)` a jména definovaných regionů. Vybraný region určuje Depth, značku `min` a podklad řádků tabulky. Regiony se definují v okně Stack Regions. |
| stack creep | Jantarové varování s trojúhelníkem vpravo v kartě. Viditelné jen při zapnuté historii, když SP v čase klesá rychleji než práh (viz [Stack creep](#stack-creep)). Bublina uvádí sklon. |

### Lišta

| Prvek | Význam |
|-------|--------|
| History | Přepínač záznamu historie SP (zapnutý = modrá linka dole). Vypnutí smaže nasbírané vzorky; bublina to říká. Táž volba je v okně Stack History. |
| Center SP | Přesune řádek SP doprostřed tabulky (20 řádků nad řádkem SP) a tabulka na něj odroluje. |
| Breakpoint at SP-256 | Založí breakpoint, který zastaví emulaci, když SP klesne pod SP - 256 (viz [Breakpoint at SP-256](#breakpoint-at-sp-256)). Bublina ukazuje práh. |
| Reset Watermark | Vpravo na liště. Vynuluje Min a čítače Push a Pop vybraného regionu. Bez vybraného regionu je zakázané a bublina říká "Select a region first". |

### Tabulka paměti kolem SP

Tabulka má 40 řádků. Hex hodnoty v tabulce jsou bez předpony, jako
v pohledu paměti.

| Sloupec | Význam |
|---------|--------|
| Address | Adresa řádku, 4 hex číslice |
| Bytes | Bajt na adrese a bajt za ní (nižší bajt první). Při lichém SP jen jeden bajt. |
| Word | Slovo na adrese (little endian) jako kandidát na návratovou adresu. Při lichém SP `-`. Dvojklik = úprava. |
| Decode | Heuristický odhad návratové adresy (CALL/RST), jinak `-`. Klikatelné. |
| (bez záhlaví) | Značka `SP` (modře) na řádku ukazatele zásobníku, `min` na řádku nejnižšího SP vybraného regionu. Když SP == Min, má přednost `SP`. |

Záhlaví sloupců mají bubliny s vysvětlením.

**Řádek SP a posuvník.** Vlevo od tabulky je svislý posuvník se
šipkou, která ukazuje na řádek SP. Tah šipkou posune řádek SP
v tabulce (víc řádků nad SP, nebo víc pod ním). Šipka je modrá;
červená je, když řádek SP leží mimo viditelnou část tabulky. Bublina
posuvníku ukazuje pozici řádku SP (např. `SP row: 32 / 39`). Nejvyšší
pozice řádku SP je druhý řádek tabulky. Výchozí pozice je 32 řádků nad
řádkem SP a 7 pod ním (SP v dolní části tabulky, vhodné pro sledování
už použitého zásobníku). Tlačítko **Center SP** dá řádek SP doprostřed.
Po otevření okna tabulka odroluje na řádek SP.

**Lichý SP.** Při lichém SP jsou řádky po bajtu, Word a Decode
ukazují `-`.

**Úprava slova.** Dvojklik na Word zastaví emulaci a otevře pole
úpravy (4 hex číslice). Enter slovo zapíše (nižší bajt na adresu,
vyšší za ni), Esc úpravu zruší; okno se přitom nezavře. Emulace zůstane
pozastavená.

**Zvýraznění změny.** Slovo, které se změnilo, svítí 0,5 s jantarově.
Platí to jen po klidu: slovo, které se mění častěji než jednou za 0,5 s,
po prvním bliknutí nesvítí. Posun tabulky ani pohyb SP zvýraznění
nevyvolá. Zesvětlí i slovo zapsané úpravou, pokud se předtím 0,5 s
neměnilo.

**Podklad řádků podle regionu.** Řádky, které padnou do vybraného
regionu, mají modrý podklad. Řádky jiných regionů mají podklad
slabší. Řádky mimo regiony podklad nemají. S výběrem `(none)` mají
všechny regiony slabší podklad, takže je pořád vidět, kde leží.

### Decode sloupec (heuristika návratových adres)

Pro každý řádek tabulky:

1. Vezme slovo `W = mem[addr] | (mem[addr+1] << 8)` (LE).
2. Otestuje opcode na adrese `W-3`:
   - `0xCD` = `CALL nn` (3 bajty); cíl = `mem[W-2] | (mem[W-1] << 8)`
   - `0xC4 / 0xCC / 0xD4 / 0xDC / 0xE4 / 0xEC / 0xF4 / 0xFC` =
     `CALL cc,nn` (3 bajty, podmíněný)
3. Pokud žádný z výše: otestuje opcode na adrese `W-1`:
   - `0xC7 / 0xCF / 0xD7 / 0xDF / 0xE7 / 0xEF / 0xF7 / 0xFF` =
     `RST n` (1 bajt); cíl = `opcode & 0x38`
4. Jinak nic - sloupec ukáže `-`.

Zobrazení (modře):

- `ret CALL 0x1231` - nepodmíněný CALL
- `ret CALL cc 0x1F40` - podmíněný CALL (konkrétní podmínka neuvedena)
- `ret RST 0x38` - RST n
- `-` - bez odhadu nebo lichý SP

#### Klikatelný Decode

- **Klik** = skok na cílovou adresu v hlavním okně Disassembly, **bez
  pauzy**. Pokud je hlavní okno debuggeru zavřené, otevře se.
- **Pravý klik** = nabídka:
  - Focus in Disassembly (main) / Focus in Disassembly #2 až #5
  - Copy target hex (0x1234) - do schránky jde cíl bez předpony,
    např. `1234`
  - Save as bookmark (0x1234) - přidá záložku na cílovou adresu
    s prázdným komentářem a otevře okno Bookmarks
  - Create BP (0x1234) - založí execution breakpoint na cílové adrese
- **Bublina** ukazuje opcode, cílovou adresu a poznámku "Possible
  return address (heuristic). Click: focus primary Disassembly.
  Right-click: choose slot or copy."

Řádky bez odhadu (`-`) nejsou klikatelné.

#### Limity heuristiky

- **False positives** - jakákoliv data na stacku, která náhodou mají
  CALL/RST opcode 3 / 1 bajty před cílem, vyrobí odhad. Bez callstacku
  nelze 100 % odlišit skutečnou návratovou adresu od náhody. Bublina
  proto odhad označuje jako heuristiku.
- **Nejednoznačnost 3bajtového CALL** - `CALL nn` (0xCD) a `CALL cc,nn`
  (0xC4 až 0xFC) mají oba 3 bajty a stejný offset cíle. Okno ukáže typ
  (CALL vs CALL cc), ale ne konkrétní podmínku (NZ/Z/NC/...).
- **IM 2 vektorové přerušení** - v IM 2 CPU uloží návratovou adresu bez
  explicitní CALL instrukce v paměti. Takové sloty zůstanou bez odhadu.
- **Lichý SP** - slovo není definované, Decode je vždy `-`.

### Sekce SP history

Dole ve Stack Monitoru, jen při zapnuté historii. Sbalitelný nadpis
**SP history**; zapnutí historie sekci rozbalí. Obsah:

- graf historie SP s pruhem značek změn nad čárou SP (viz [Graf](#graf)),
- řádky údajů malým písmem:
  - `Samples: N   First SP 0x.... at cycle ...   Last SP 0x.... at cycle ...`
  - `Slope: <sklon> SP/cycle` (varování stack creep je v kartě souhrnu)
  - při vybraném vzorku jantarově `Selected: sample N   SP 0x....   cycle ...`
    s tlačítkem **Clear**, které výběr zruší
- zaškrtávátko **Show events** (značky změn nad grafem).

Se zapnutým záznamem bez vzorků sekce ukazuje `No samples yet - recording.`,
v pauze emulace `No samples yet - the emulation is paused.`

## Stack regions

Pojmenované záznamy `<base, limit>` s průběžnými statistikami (Min,
čítače Push a Pop). Nejvýš 8 regionů. Slouží k vymezení oblastí paměti,
které program používá jako stack(y) - CP/M BIOS má typicky 3 stacky
(STCK0/STCK1/STCK3 + aplikační), různé podsystémy mohou mít samostatné
stacky atd.

### Min (watermark) a čítače

Pro každý region se sleduje:

- **Min** (watermark) - nejnižší SP, kterého region dosáhl od přidání,
  úpravy nebo resetu (= jak hluboko šel stack v rámci regionu). Po
  přidání, úpravě a resetu je Min rovno Base.
- **Push** - počet událostí, kdy SP v regionu klesl o 2. Zahrnuje PUSH,
  CALL, RST a přijetí přerušení (= implicitní PUSH PC).
- **Pop** - počet událostí, kdy SP v regionu stoupl o 2: POP, RET.
- Změny SP, které nejsou o 2 (`LD SP,nn`, `EX (SP),HL`, `INC SP`,
  `DEC SP`), čítače nemění, ale Min se aktualizuje vždy.

Výchozí stav (žádný region) = nulová režie v hlavní smyčce emulátoru.
Aktivní stav = jedna kontrola změny SP + hledání v nejvýš 8 slotech.

### Okno Stack Regions

```
+--- Stack Regions --------------------------------------------------------+
| [+ Add Region...]                                                        |
| NAME   BASE    LIMIT   SP %  MIN     PUSH   POP   TREND                  |
| main   0x10F0  0x0FF0   4 %  0x10D8  1284   1271  [~~~~~~]   [E] [R] [D] |
| irq    0xCFFF  0xCF80    -   0xCFF2    96     96  -          [E] [R] [D] |
| game   0xE000  0xD800    -   0xDF10     0      0  -          [E] [R] [D] |
+--------------------------------------------------------------------------+
```

(`[E] [R] [D]` v náčrtu značí tři ikonová tlačítka - tužku, šipku
a koš.)

**Lišta:** tlačítko **Add Region...** s ikonou plus otevře modál Add
Region. Když je všech 8 regionů obsazeno, je zakázané.

**Tabulka:**

| Sloupec | Význam |
|---------|--------|
| Name | Jméno regionu |
| Base | Vrchol regionu (nejvyšší adresa); stack z něj roste dolů |
| Limit | Dno regionu (nejnižší adresa) |
| SP % | Zaplnění `(Base - SP) * 100 / (Base - Limit)`, jen když SP leží v regionu, jinak `-` |
| Min | Nejnižší SP od přidání, úpravy nebo resetu (watermark) |
| Push | Kolikrát SP v regionu klesl o 2 |
| Pop | Kolikrát SP v regionu stoupl o 2 |
| Trend | Malý graf posledních 256 vzorků historie SP, které padnou do regionu. Bublina uvádí, kolik vzorků historie do regionu padne. Bez zapnuté historie nebo bez vzorků v regionu `-`. |
| (bez záhlaví) | Ikonová tlačítka: tužka = Edit, šipka = Reset Watermark, koš = Delete |

Záhlaví sloupců mají bubliny s vysvětlením.

**Výběr regionu:** klik na řádek vybere region pro Stack Monitor
(Depth, značka `min`, podklad řádků) a otevře Stack Monitor, je-li
zavřený. Vybraný řádek je zvýrazněný s modrým pruhem vlevo. Výběr je
totéž co výběr Region v kartě souhrnu Stack Monitoru. Výběr se
pamatuje jménem regionu: smazání vybraného regionu výběr zruší,
přejmenování ho zachová.

**Prázdný stav:** bez regionů okno ukazuje **No stack regions yet**
s větou o významu regionu a tlačítkem **Add Region...**.

### Modál Add Region / Edit Region

**Add Region...** (lišta nebo prázdný stav) otevře modál **Add
Region**, tužka v řádku modál **Edit Region**. Modál leží na středu
okna Stack Regions.

- **Name** - textové pole, po otevření má fokus. Nápověda: "Letters,
  digits and _ only." Add předvyplní `region_N` (nejmenší N, které žádný
  region nemá). Povolené znaky A-Z, a-z, 0-9 a `_`, nejvýš 31 znaků.
- **Base** - pole na 4 hex číslice s předponou 0x uvnitř. Add předvyplní
  aktuální SP.
- **Limit** - pole na 4 hex číslice s předponou 0x uvnitř. Add předvyplní
  Base - 256.

Když je SP 0xFFFF (hodnota po resetu Z80) nebo ještě není známý, Add
předvyplní Base = 0x10F0 (zásobník monitoru ROM, NEWSP) a modál to
řekne větou.

Když se takový rozsah překrývá s existujícím regionem, Add předvyplní
volný rozsah: pod nejnižším regionem (Base = nejbližší sudá adresa pod
jeho Limitem, Limit = Base - 256), a když tam místo není, nad nejvyšším
regionem. Modál to řekne větou. Když volný rozsah není ani tam, je chyba
překryvu v patičce hned po otevření modálu.

Edit Region obsahuje větu "Saving resets Min and the Push and Pop
counters of the region." Uložení úpravy Min a čítače regionu vynuluje.

Patička: **Cancel** a **Add** / **Save** (modře). Enter potvrdí, Esc
modál zavře. Při chybě zůstává modál otevřený a chyba je v patičce:

| Chyba | Kdy |
|-------|-----|
| Enter a name. | prázdné jméno |
| The name may contain only letters A-Z, digits and _. | nepovolený znak ve jménu |
| The name is too long (at most 31 characters). | jméno delší než 31 znaků |
| A region with this name already exists. | jméno už má jiný region |
| Base must be higher than Limit. | Base není větší než Limit |
| The range overlaps the region irq. | rozsah se překrývá s jiným regionem (zde `irq`); Add i Edit, upravovaný region se se sebou nesrovnává |
| All 8 regions are in use. Delete one first. | jen Add: všech 8 regionů je obsazeno |

Po úspěšném přidání se nový region vybere (karta souhrnu Stack
Monitoru i řádek v okně Stack Regions).

### Reset a smazání

- **Reset emulátoru** - definice regionů se zachovají, Min a čítače
  všech regionů se vynulují (= "spustit znovu od začátku").
- **Reset Watermark** na liště Stack Monitoru - vynuluje Min a čítače
  jen vybraného regionu.
- **Ikona šipky (Reset Watermark)** v řádku okna Stack Regions - totéž
  pro daný region. Reset se neptá.
- **Ikona koše (Delete)** v řádku okna Stack Regions - region úplně
  odebere. Nejdřív se zeptá dotazem **Delete Region?** ("Delete the
  stack region irq? Its Min and the Push and Pop counters are lost.")
  s tlačítky **Cancel** a **Delete** (červeně). Esc nic nesmaže
  a Enter také ne, na **Delete** je potřeba kliknout.

## Breakpoint at SP-256

Tlačítko na liště Stack Monitoru pro rychlou pojistku "pokud stack
klesne o víc než 256 B pod aktuální hodnotu, zastav":

1. Práh = aktuální SP - 256 (16bitové zalomení při SP < 256 zůstává;
   hodnotu je vidět a dá se upravit v editoru breakpointu).
2. Založí execution breakpoint typu **SP_THRESHOLD** s tímto prahem
   v režimu SINGLE (zastaví, když SP sestupně překročí práh).

V editoru breakpointu jde přepnout na režim WINDOW, změnit hodnoty
atd. Tlačítko je zakázané, dokud nepřijdou první data.

## Historie SP

Kruhový buffer 4096 vzorků `{cycles, sp}`. Vzorek se zaznamenává **při
každé změně SP**. Záznam se zapíná přepínačem **History** na liště
Stack Monitoru nebo okna Stack History, případně tlačítkem **Turn
History On** v prázdném stavu okna Stack History.

- Výchozí stav vypnuto = nulová režie.
- Stav záznamu se ukládá do `.ini`, takže se zachová mezi spuštěními.
- Vypnutí záznamu nasbírané vzorky smaže.
- Vzorky přibývají jen za běhu emulace; v pauze žádný nepřibude.
- Okna převezmou stav záznamu z emulátoru při každé obnově dat, takže
  ukážou i zapnutí nebo vypnutí jinudy (MCP `emu_stack_history_enable`).

### Graf

Graf je v sekci SP history Stack Monitoru a přes celé okno Stack
History. Vykresluje:

- čáru SP v čase (X = pořadí vzorku, Y = hodnota SP),
- volitelně pruh značek změn nad čárou (Show events ve Stack Monitoru,
  Events v okně Stack History): červená = PUSH, zelená = POP, jantarová
  = jiná změna (LD SP, přijetí přerušení). Při hustých datech (víc
  vzorků než dvojnásobek šířky) jen jantarové značky,
- svislou čáru pod ukazatelem myši s bublinou (číslo vzorku, SP, takt
  a změna proti předchozímu vzorku),
- vybraný vzorek jako jantarovou svislou čáru. Klik vybere vzorek pod
  ukazatelem, druhý klik na tentýž vzorek výběr zruší; zruší ho také
  tlačítko **Clear** u řádku `Selected: ...`.

### Stack creep

Sklon je lineární regrese SP podle taktů přes posledních 256 vzorků.
Když je vzorků aspoň 256 a sklon klesne pod -0,0001 SP na takt (SP
v čase klesá), rozsvítí se jantarové varování **stack creep** - ukazuje
pomalu klesající SP (nesouměrné PUSH/POP, únik na stacku). Varování se
ukazuje jen při zapnuté historii:

- ve Stack Monitoru v kartě souhrnu (trojúhelník a text, bublina uvádí
  sklon),
- v okně Stack History ve stavovém řádku.

### Reset emulátoru

Při resetu emulátoru se kruhový buffer vyprázdní a graf se vrátí do
prázdného stavu. Stav záznamu se zachová.

## Okno Stack History

Samostatné plovoucí okno (Alt+Shift+H nebo Debugger -> Stack History)
ukazuje graf historie SP přes celé okno (graf se mění s velikostí okna
v obou směrech). Výchozí velikost 760 x 420 px.

```
+--- Stack History ---------------------------------------------+
| View                                                          |
| [History] [Events]                                            |
| First SP 0x.... at cycle ...   Last SP 0x.... at cycle ...    |
| Selected: sample N   SP 0x....   cycle ...  [Clear]           |
| [pruh značek změn]                                            |
| [graf SP přes zbytek okna]                                    |
| o Recording is on        Samples: 512   Slope: <sklon> SP/cycle|
+---------------------------------------------------------------+
```

- **Nabídka View:** Stack Monitor (Alt+S).
- **Lišta:** přepínač **History** (táž volba jako ve Stack Monitoru)
  a přepínač **Events** (značky změn nad grafem; táž volba jako Show
  events ve Stack Monitoru).
- **Tělo:** řádek `First SP ... Last SP ...` malým písmem, při vybraném
  vzorku řádek `Selected: ...` s tlačítkem **Clear** a graf přes zbytek
  okna.
- **Stavový řádek:** vlevo kontrolka a `Recording is on` /
  `Recording is off` (a jantarově `stack creep`), vpravo
  `Samples: N   Slope: <sklon> SP/cycle`. Bublina nad pravou částí
  vysvětluje výpočet sklonu.
- **Prázdný stav** při vypnutém záznamu: **SP history is off**
  s tlačítkem **Turn History On**, které záznam zapne. Se zapnutým
  záznamem bez vzorků: **No samples yet**, v pauze emulace **The
  emulation is paused** s větou, že vzorky přibývají jen za běhu
  (Alt+P).
- Vybraný vzorek, značky změn a stav záznamu sdílí okno se Stack
  Monitorem.
- Viditelnost okna se ukládá do `.ini`.

## Hlášení o selhání příkazu

Když emulátor příkaz okna nepřijme nebo neodpoví (Breakpoint at SP-256,
Create BP, Save as bookmark, zápis slova, přepnutí historie, reset
a smazání regionu), okno ukáže okénko **Stack Command Failed**
s hlášením a tlačítkem **OK**.

## CDL "S" klasifikace v Memory Heatmap

Memory Heatmap (samostatné okno) má vedle kategorií `R/W/X` i kategorii
`S` (Stack write). Klasifikace je založená na regionech:

- Pokud je definován alespoň jeden stack region a zápis cílí do rozsahu
  `<region.limit..region.base>`, heatmap zaznamená událost jako **S**
  místo W.
- `S` a `W` se pro jednu zápisovou událost vylučují.

V Memory Heatmap okně:

- Lišta - 5. kanál `S` (jednobarevný režim jen pro S)
- View > `Show S` - viditelnost kategorie S v RGB míchání i v testu
  prahu (kanál `S` je při vypnutí zakázaný)
- View > Channel Colors - barva čítače S (výchozí azurová)
- Bublina buňky + vybraná buňka v bočním panelu: `S`, čítač a jeho
  podíl na maximu regionu
- Statistika regionu: řádek `S` se součtem a maximem

Výchozí stav (žádný region) = čítač `S` zůstává 0 v celé paměti,
chování je stejné jako bez kategorie S.

## Konstanty

| Konstanta | Hodnota | Význam |
|-----------|---------|--------|
| Řádky tabulky | 40 | Celkový počet řádků tabulky paměti |
| Výchozí pozice řádku SP | 32 | Řádků nad řádkem SP ve výchozím stavu (7 pod ním) |
| Pozice řádku SP po Center SP | 20 | Řádků nad řádkem SP (SP uprostřed tabulky) |
| Rozsah pozice řádku SP | 1 až 39 | Řádků nad řádkem SP; řádek SP nejde na úplně horní řádek |
| Stack regionů nejvýš | 8 | Maximální počet regionů |
| Délka jména regionu | 31 | Nejvýš znaků jména |
| Kruhový buffer historie SP | 4096 | Počet vzorků |
| Okno sklonu | 256 | Vzorků pro výpočet sklonu a Trend |
| Práh stack creep | -0,0001 SP/takt | Sklon, pod kterým se ukáže varování |
| Zvýraznění změny slova | 0,5 s | Jantarové zvýraznění po změně (jen po klidu) |
| Interval obnovy | 100 ms | Frekvence obnovy dat okna |

## Persistence

Konfigurační soubor `cfgmain.ini`:

### Sekce `[STACK_REGIONS]`

| Klíč | Typ | Popis |
|------|-----|-------|
| `count` | unsigned | Počet definovaných regionů (0..8) |
| `region_<i>_name` | text | Jméno regionu i (i=0..7) |
| `region_<i>_base` | unsigned | Base adresa regionu i |
| `region_<i>_limit` | unsigned | Limit adresa regionu i |

Min, čítače Push a Pop a kruhový buffer historie SP se NEukládají
(průběžný stav, při startu emulátoru se nuluje).

### Sekce `[STACK_HISTORY]`

| Klíč | Typ | Výchozí | Popis |
|------|-----|---------|-------|
| `enabled` | bool | 0 | Stav záznamu historie SP |

### Sekce `[STACK_PANEL]`

| Klíč | Typ | Výchozí | Popis |
|------|-----|---------|-------|
| `sp_lines_above` | unsigned | 32 | Pozice řádku SP v tabulce (počet řádků nad SP). Čte se oříznuté na 1 až 39; hodnota 0 ze starší verze se čte jako 1. |
| `lock_sp_center` | bool | 0 | Klíč starší verze. Hodnota 1 při čtení dá řádek SP doprostřed (20); když INI obsahuje i `sp_lines_above`, platí `sp_lines_above`. Ukládá se vždy 0. |
| `show_regions_window` | bool | 0 | Viditelnost okna Stack Regions |
| `show_history_window` | bool | 0 | Viditelnost okna Stack History |

### Memory heatmap - sekce `[DEBUGGER]` (klasifikace S)

| Klíč | Typ | Výchozí | Popis |
|------|-----|---------|-------|
| `mhwindow_color_s_rgba` | unsigned | azurová | RGBA barva kategorie S |
| `mhwindow_show_s_category` | bool | 1 | Přepínač Show S v okně heatmap |
| `mhwindow_color_mode` | keyword | RGB | Rozšířen o hodnotu `S` |

### Načtení a uložení

- **Načtení** při startu emulátoru: regiony se načtou s plnou kontrolou
  (neplatný záznam se tiše vynechá, ostatní se načtou).
- **Uložení** při ukončení emulátoru. Přidání, odebrání ani reset
  regionu se neukládá hned - riziko ztráty mezi ukončením a skutečným
  zápisem na disk je přijatelné (regiony nejsou uživatelský dokument).

### Zpětná kompatibilita

Starý INI bez sekcí `[STACK_*]`: emulátor startuje s výchozími
hodnotami (count=0, enabled=0, sp_lines_above=32). Sekce se vytvoří
při následujícím ukončení. Žádný pád, žádné chybové hlášení.

## Klávesové zkratky (shrnutí)

| Zkratka | Akce |
|---------|------|
| Alt+S | Přepne viditelnost okna Stack Monitor |
| Alt+Shift+S | Přepne viditelnost okna Stack Regions |
| Alt+Shift+H | Přepne viditelnost okna Stack History |

V modálu Add Region / Edit Region: Enter potvrdí, Esc zavře. V úpravě
slova: Enter zapíše, Esc zruší. V dotazu Delete Region?: Esc nic
nesmaže, červené **Delete** Enter nestiskne.

## Typické postupy

Doporučené typy programů:

- **Krátký MZ-700 textový program** (výchozí SP 0x10F0) - rychlá
  zkouška: přidat region (Base = 0x10F0, Limit = 0x1000), sledovat, jak
  Min během běhu klesá.
- **Ukázka s obsluhou přerušení v IM 2** - viditelný průběh PUSH/POP
  v čítačích Push a Pop, rámec obsluhy přerušení v tabulce kolem SP.
- **Program se změnou palety uprostřed snímku a těžkou obsluhou
  přerušení** - hluboký stack, ověřit hluboké Min a sloupec SP %
  v okně Stack Regions.
- **CP/M aplikace** - více stacků (BIOS se 3 stacky STCK0/STCK1/STCK3
  a aplikační stack).

Ověření funkčnosti:

1. Otevřít debugger (Alt+D), otevřít Stack Monitor (Alt+S).
2. Karta souhrnu ukazuje aktuální SP (např. 0x10E4), Region `(none)`,
   Depth `-`.
3. View -> Stack Regions (Alt+Shift+S), **Add Region...** -> modál ->
   **Add**.
4. Region se objeví v tabulce okna Stack Regions a ve výběru Region
   Stack Monitoru a je vybraný.
5. Karta souhrnu: Depth ukazuje Base - SP.
6. Step Into / Step Over - hodnoty se aktualizují, značka `SP` se
   posouvá.
7. Po několika PUSH: Min v okně Stack Regions klesá pod Base, značka
   `min` se v tabulce objeví na řádku Min.
8. **Reset Watermark**: Min se vrátí na Base, značka `min` se přesune
   na řádek Base (je-li Base v tabulce vidět; když SP == Base, má
   přednost `SP`).
9. **Breakpoint at SP-256** - v okně Breakpoints (Alt+B) je vidět nový
   breakpoint typu SP_THRESHOLD s prahem SP - 0x100.
10. Ikona koše v okně Stack Regions -> **Delete** - region zmizí, výběr
    Region se vrátí na `(none)`.
11. Reset emulátoru - regiony zůstanou definované, Min a čítače se
    vynulují.

## Související dokumentace

- [cpu-window.md](cpu-window.md) - okno CPU Registers
- [breakpoints/README.md](breakpoints/README.md) - breakpointy včetně
  SP_THRESHOLD
- [callstack.md](callstack.md) - okno Callstack
- [memory-heatmap.md](memory-heatmap.md) - okno Memory Heatmap
