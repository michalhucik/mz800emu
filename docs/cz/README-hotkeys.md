# Klávesové zkratky emulátoru MZ-800

Globální klávesové zkratky dostupné napříč celým oknem emulátoru.

Zkratky platí, když má fokus obraz emulátoru, okno debuggeru nebo okno
nástroje (Memory Browser, Watch, Stack History, CPU Profiler a další okna
debuggeru, okna nastavení, Virtual Keyboard, Virtual CMT, Tape check, DSK
Tools). V okně nástroje a v okně debuggeru neplatí,
dokud se píše do textového pole nebo je otevřená nabídka, rozbalovací seznam
či dialog. Okno, které má vlastní zkratku se stejnou kombinací, ji vyřídí
samo a globální zkratka se neprovede: v okně Events přepne `Alt + P` pauzu
jednou, v okně Breakpoints `Alt + B` okno zavře, v okně Virtual CMT `Alt + C`
okno zavře (a znovu ho neotevře) a `Alt + Up` / `Alt + Down` v jeho tabulce
bloků přesunou vybraný blok (rychlost emulace se nezmění). Zatím neplatí
v okně Memory Map a v oknech nastavení zařízení MZ-700.

Na macOS mačkejte `Cmd` všude, kde tyto tabulky uvádějí `Ctrl`; nabídky,
bubliny a štítky kláves v programu ho tam ukazují jako `⌘`. `Alt` je klávesa
Option. `Ctrl + Tab` a `Ctrl + Shift + Tab` zůstávají na klávese Control,
protože `Cmd + Tab` patří systému. Ctrl+C v terminálu zůstává Ctrl+C.

## Reset a obecné

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `F12`                      | Reset emulovaného počítače                                                  |
| `F11`                      | Kalibrace joysticku (nebo Reset, pokud emulátor běží pod Windows Debugger)  |
| `F10`                      | Otevřít / zavřít overlay menu                                               |

## Overlay menu

Celoobrazovkové menu nad obrazem emulátoru; otevře ho také `Alt` + levé
tlačítko myši nad obrazem. Dokud je otevřené, emulovaný počítač nedostává
žádné klávesy a z globálních zkratek fungují jen ty, které menu samo nabízí
(`F12`, `Alt + P`, `Alt + N`, `Alt + M`, `Alt + [1..4]`, `Alt + Shift + [1..4]`,
`Alt + C`, `Alt + K`, `Alt + F6` až `Alt + F9`, `Alt + F`, `Alt + Shift + F`,
`Alt + O`, `Alt + Shift + O`, `Alt + U`, `Alt + J`, `Alt + Ctrl + Enter`,
`Alt + W`, `Alt + H`). Podrobnosti viz [`overlay-menu.md`](overlay-menu.md).

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `F10`, `Esc`               | Zavřít overlay menu                                                         |
| `1` až `6`                 | Přepnout tab: Media, Machine, Display, Sound, Input, Capture                |
| `Ctrl + Tab`               | Další tab                                                                   |
| `Ctrl + Shift + Tab`       | Předchozí tab                                                               |
| šipky                      | Pohyb mezi prvky                                                            |
| `Enter`, mezerník          | Zvolit prvek                                                                |

V listu výměny média (tlačítka Change, Insert disk, Change tape na tabu Media):

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `1` až `6`                 | Vložit naposledy použitý soubor s tímto číslem (dokud je filtr prázdný)     |
| psaní, `Backspace`         | Filtrovat seznam podle textu                                                |
| `Enter`                    | Vložit vybraný soubor                                                       |
| `Esc`                      | Zavřít list (menu zůstane otevřené)                                         |
| `F10`                      | Zavřít celé menu                                                            |

## Okno a zobrazení

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + Ctrl + Enter`       | Přepnutí mezi fullscreen a okenním režimem                                  |
| `Alt + W`                  | Opravit poměr stran okna podle šířky                                        |
| `Alt + H`                  | Opravit poměr stran okna podle výšky                                        |

## Rychlost emulace

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + P`                  | Přepnutí Pauza / Spuštěno                                                   |
| `Alt + N`                  | Nastavit normální rychlost emulace (100 %)                                  |
| `Alt + M`                  | Přepínat mezi Max a (Normal nebo Custom) rychlostí emulace                  |
| `Alt + Shift + M`          | Přepínat mezi Custom a (Normal nebo Max) rychlostí emulace                  |
| `Alt + Up`                 | Zvýšit Custom rychlost (krok 1 % normální rychlosti)                        |
| `Alt + Shift + Up`         | Zvýšit Custom rychlost (krok 10 % normální rychlosti)                       |
| `Alt + Pg_Up`              | Zvýšit Custom rychlost (krok 100 % normální rychlosti)                      |
| `Alt + Down`               | Snížit Custom rychlost (krok 1 % normální rychlosti)                        |
| `Alt + Shift + Down`       | Snížit Custom rychlost (krok 10 % normální rychlosti)                       |
| `Alt + Pg_Down`            | Snížit Custom rychlost (krok 100 % normální rychlosti)                      |
| `Alt + T`                  | MAX SPEED benchmark: vypsat report efektivity emulace na konzoli            |
| `Alt + Shift + T`          | MAX SPEED benchmark: resetovat měření                                       |

## Disketové mechaniky (FDC)

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + [1..4]`             | Připojit FD obraz do mechaniky 1..4 řadiče FDC0 (a aktivovat WD279x)        |
| `Alt + Shift + [1..4]`     | Odpojit FD obraz z mechaniky 1..4 řadiče FDC0                               |

> Pozn.: tyto klávesové zkratky pracují vždy s primárním řadičem **FDC0 (standard)**, porty 0xD8 - 0xDF. Sekundární řadič **FDC1** (porty 0x58 - 0x5F) se obsluhuje přes menu HW & Devices -> FD Controller.

## Magnetofon (CMT) a virtuální klávesnice

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + C`                  | Zobrazit / Skrýt okno virtuálního kazetofonu                                |
| `Alt + K`                  | Zobrazit / Skrýt okno virtuální klávesnice                                  |

## Snapshoty

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + F6`                 | Uložit Snapshot (otevře dialog uložení)                                     |
| `Alt + F7`                 | Načíst Snapshot (otevře dialog načtení)                                     |
| `Alt + F8`                 | Rychlé uložení                                                              |
| `Alt + F9`                 | Rychlé načtení                                                              |

## Nahrávání videa

Všechny platformy. Podrobnosti viz [`video-recording.md`](video-recording.md).

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + O`                  | Zahájit / ukončit nahrávání videa                                           |
| `Alt + Shift + O`          | Pozastavit / obnovit nahrávání (emulace běží dál)                           |
| `Alt + L`                  | Vložit marker do nahrávky                                                   |
| `Alt + Shift + L`          | Zobrazit / skrýt okno dálkového ovládání nahrávání                          |
| `Alt + U`                  | Přepnout časovou základnu nahrávání: emulační čas / podle reality (i během nahrávání) |

## Screenshot

Všechny platformy. Oblast, měřítko a výstupní složka se nastavují v Tools ->
Screenshot -> Settings...; Tools -> Screenshot -> Save Screenshot As... se zeptá
na jméno souboru. Podrobnosti viz [`screenshots.md`](screenshots.md).

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + F`                  | Uložit PNG screenshot obrazu zobrazeného v okně do výstupní složky          |
| `Alt + Shift + F`          | Spustit / ukončit sérii snímků: PNG každého změněného emulovaného snímku   |
| `Alt + G`                  | Zobrazit / skrýt okno Screenshot Control                                    |

## Zachycení zvuku

Všechny platformy. Soubory k zápisu se vybírají v Tools -> Audio Capture ->
Settings... Podrobnosti viz [`audio-capture.md`](audio-capture.md).

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + Q`                  | Spustit / ukončit zachycení zvuku do nové složky                            |
| `Alt + Shift + Q`          | Zobrazit / skrýt okno Audio Capture Control                                 |

## Záznam vstupů (Replay)

Všechny platformy. Podrobnosti viz [`replay.md`](replay.md).

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + J`                  | Zobrazit / skrýt okno Replay Control                                        |
| `Alt + Shift + J`          | Rewind: zpět na předchozí checkpoint (při záznamu i přehrávání)             |

## Debugger

Dostupné pouze v buildech s `MZ800EMU_CFG_DEBUGGER_ENABLED`.

Některé klávesy jsou dvouúčelové: bez `Shift` vykonají svou nedebuggerovou
akci (viz výše), se `Shift` přepnou okno debuggeru (např. `Alt + W` opraví
poměr stran, `Alt + Shift + W` přepne okno Watch).

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + D`                  | Zobrazit / Skrýt okno MZ-800 Debuggeru                                      |
| `Alt + Shift + D`          | Zobrazit / Skrýt okno Disassembler (range-based + export)                   |
| `Alt + Shift + K`          | Zobrazit / Skrýt okno VRAM Viewer (jen MZ-800)                              |
| `Alt + B`                  | Zobrazit / Skrýt okno Breakpoints                                           |
| `Alt + Shift + B`          | Zobrazit / Skrýt okno Bookmarks (pojmenované adresové záložky)              |
| `Alt + V`                  | Zobrazit / Skrýt okno Variables                                             |
| `Alt + I`                  | Zobrazit / Skrýt okno I/O Ports                                             |
| `Alt + E`                  | Zobrazit / Skrýt okno Memory Browser                                        |
| `Alt + Shift + E`          | Zobrazit / Skrýt okno Memory Search                                         |
| `Alt + Y`                  | Zobrazit / Skrýt okno Symbols (NoICE / sdldz80 `.map` / sjasmplus `.sym`)   |
| `Alt + Shift + R`          | Zobrazit / Skrýt okno CPU Registers                                         |
| `Alt + S`                  | Zobrazit / Skrýt okno Stack Monitor                                         |
| `Alt + Shift + S`          | Zobrazit / Skrýt okno Stack Regions                                         |
| `Alt + Shift + H`          | Zobrazit / Skrýt okno Stack History                                         |
| `Alt + Shift + W`          | Zobrazit / Skrýt okno Watch (uživatelské paměťové hlídky)                   |
| `Alt + Shift + P`          | Zobrazit / Skrýt okno CPU Profiler                                          |

Klávesy samotného okna MZ-800 Debugger platí, jen když má okno fokus, není
otevřená nabídka ani dialog a není držený `Alt` (`Alt + F7` a `Alt + F8`
zůstávají Load Snapshot a Quick Save):

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `F5` / `Ctrl + F5`         | Pokračovat / Pozastavit emulaci                                             |
| `F8`                       | Step Over (v pauze)                                                         |
| `F7`                       | Step Into (v pauze)                                                         |
| `Shift + F7`               | Step Back: vrátit poslední krok (v pauze, s historií ladění nebo záznamem)  |
| `F6`                       | Step Out: běžet do návratu z rutiny (v pauze, se zapnutým Callstack Record) |
| `Shift + F8`               | Zpětný Step Over: před volání, za kterým stroj stojí (v pauze, s historií)  |
| `Shift + F6`               | Zpětný Step Out: na volání aktuální rutiny (v pauze, s historií)            |
| `F4`                       | Běžet na vybraný řádek (v pauze)                                            |
| `Shift + F4`               | Zpětně na poslední průchod vybraným řádkem (v pauze, s historií)            |
| `Shift + F5`               | Reverse Continue: zpět k poslednímu zásahu breakpointu (v pauze, s historií)|
| `Ctrl + R`                 | Překreslit obraz emulátoru                                                  |
| `Esc`                      | Zavřít okno Debugger (ne při psaní do pole a ne Esc, který zavírá nabídku)  |

Se `Shift` krokovací klávesy nikdy neprovedou dopřednou akci. Zpětné
hledání (`Shift + F8`, `Shift + F6`, `Shift + F4`, `Shift + F5`) zruší
`Ctrl + F5`; stroj se pak vrátí, kde byl.

Tytéž klávesy `F5` / `Ctrl + F5`, `F8`, `F7`, `F6`, `F4` i se `Shift` a `Esc` platí za stejných
podmínek i v oknech Disassembly #2 až #5; tam `F4` běží na vybraný řádek
daného okna a `Esc` zavře dané okno. `Ctrl + R` platí jen v okně Debugger.

Klávesy výpisu disassembly (okno Debugger a okna Disassembly #2 až #5) platí,
když má okno fokus kdekoli (výpis, historie, hlavička, šoupátko), ne při psaní
do pole adresy, ne pod otevřenou nabídkou nebo dialogem a ne s drženým `Alt`.
Podrobnosti viz [`debugger/disassembly.md`](debugger/disassembly.md).

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Down` / `Up`              | Posun výběru o řádek (na okraji se posune obsah)                            |
| `Pg_Down`                  | Poslední viditelný řádek přijde nahoru                                      |
| `Pg_Up`                    | Zpět tam, kde byl výpis před `Pg_Down`, jinak výš o stránku                 |
| `Home`, `Ctrl + Pg_Up`     | Přejít na adresu 0x0000                                                     |
| `End`, `Ctrl + Pg_Down`    | Přejít na adresu 0xFFF0                                                     |
| `Enter`                    | Otevřít Inline Assembler s vybraným řádkem                                  |
| `A B C D E H I J L N O P R S X` | Otevřít Inline Assembler s tímto prvním znakem (bez `Ctrl` a `Win`)    |

## Okna stavu čipů (hardware)

Okna stavu jednotlivých čipů ("F1" panely). Dostupné pouze v buildech
s `MZ800EMU_CFG_DEBUGGER_ENABLED`.

| Klávesa                    | Akce                                                                        |
|----------------------------|-----------------------------------------------------------------------------|
| `Alt + Shift + I`          | Zobrazit / Skrýt okno PPI 8255 State                                        |
| `Alt + Shift + C`          | Zobrazit / Skrýt okno CTC 8253 State                                        |
| `Alt + Shift + V`          | Zobrazit / Skrýt okno GDG State                                             |
| `Alt + X`                  | Zobrazit / Skrýt okno Character Generator                                   |
| `Alt + Shift + X`          | Zobrazit / Skrýt okno PCG Editor (jen MZ-1500)                              |
| `Alt + Shift + Z`          | Zobrazit / Skrýt okno Z80 PIO State (jen MZ-800 / MZ-1500)                  |
| `Alt + Shift + G`          | Zobrazit / Skrýt okno PSG State (jen MZ-800 / MZ-1500)                      |
| `Alt + Shift + A`          | Zobrazit / Skrýt okno PSG Audio Scope (jen MZ-800 / MZ-1500)               |
