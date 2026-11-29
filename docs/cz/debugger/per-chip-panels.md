# Per-chip detail panely (CTC / PPI / Z80 PIO / PSG)

Čtyři samostatná ladicí okna, která zobrazují aktuální vnitřní stav
periferních obvodů emulovaného počítače. Doplňují obecný přehled portů
v okně **I/O Ports Overview** - tam vidíte ploché mapování portů a
jejich hodnotu, zde vidíte strukturovaný pohled na konkrétní čip
(stavy čítačů, klávesnicovou matici, latch fáze PSG, vektory přerušení
atd.).

Panely jsou výhradně **pozorovací** - jen čtou a zobrazují, nikdy
nemění běh emulace. Můžete je nechat otevřené trvale.

| Panel | Klávesa | Dostupný na |
|-------|---------|-------------|
| CTC 8253 State | Alt+Shift+C | MZ-700, MZ-800, MZ-1500 |
| PPI 8255 State | Alt+Shift+I | MZ-700, MZ-800, MZ-1500 |
| Z80 PIO State | Alt+Shift+Z | MZ-800, MZ-1500 (MZ-700 čip nemá) |
| PSG SN76489 State | Alt+Shift+G | MZ-800 (mono), MZ-1500 (stereo) (MZ-700 čip nemá) |

MZ-700 nemá obvody Z80 PIO ani PSG SN76489 - v buildu pro MZ-700 se
odpovídající položky menu, klávesové zkratky i okna vůbec nezobrazí.


## Aktivace a perzistence

Okno otevřete jednou z těchto cest:

- Menu **Debugger -> CTC State** (resp. PPI State / Z80 PIO State / PSG State).
- Klávesovou zkratkou **Alt+Shift+C / I / Z / G**.
- Z DBG Workplace - v submenu **Workplace -> CTC / PPI / Z80 PIO / PSG**
  zapnete, aby se panel otevíral současně s hlavním debugger oknem.
  Default vypnuto.

Pozice okna se pamatuje mezi spuštěními emulátoru. Okna mají pevnou
šířku a výšku podle obsahu, takže se nic neroztahuje ani neroluje.
Klávesa **Esc** okno zavře. Polling stavu probíhá pouze pokud je okno
otevřené - zavřená okna emulátor nezatěžují.


## Společné UI prvky

- **Pás registru** - karta se jménem registru, jeho hex hodnotou,
  jednou buňkou na každý bit (nejvyšší bit vlevo), svorkami se jmény
  polí pod buňkami a s dekódovaným významem v řádcích textu vpravo.
- **Seznam registrů** - jeden řádek na registr: jméno, hex hodnota,
  buňky bitů a krátká poznámka.
- **Buňky bitů** - bit s hodnotou 1 je vyplněná buňka, bit s hodnotou
  0 jen obrys. Zašedlá buňka znamená, že se hodnota nesleduje.
- **Porovnávací tabulka** - jména řádků vlevo a jeden sloupec na
  každý čítač nebo kanál, takže stejný údaj vidíte vedle sebe.
- **Tabulka "jméno hodnota"** a **pruh** (řada dvojic jméno a hodnota
  nahoře v okně) pro ostatní stavové údaje.
- Příznaky 0/1 se kreslí jako kontrolka vedle číslice - dutý kroužek
  pro 0, plný zelený kruh pro 1.
- **Zvýraznění změny** - hodnota, která se změnila po aspoň 0,5 s
  klidu, je 0,5 s jantarová; hodnota, která se mění častěji, po prvním
  bliknutí zůstává bez zvýraznění. Po otevření okna nebo výběru
  záložky se klid počítá od té chvíle (co bylo předtím, není známo),
  takže hodnota, která se mění pořád, nezabliká ani tehdy. V pásu
  registru a v seznamu registrů jsou jantarové i buňky bitů, které se
  změnily.
- Řádky nesou srozumitelné popisky. Najetím myší na jméno řádku
  zobrazíte tooltip s popisem údaje; tooltip ukazuje i interní název
  pole v emulátoru.
- 16-bit hodnoty čítačů se zobrazují hex spolu s decimálním zápisem.
- Enum hodnoty (módy, stavy) jsou dekódované textem (např. `Mode 3
  Square wave`).
- Text, který se nevejde, se zkrátí výpustkou; celý je v tooltipu.


## CTC 8253 State

Čip Intel 8253 je trojitý čítač / časovač. Tři nezávislé kanály
(CTC0, CTC1, CTC2), každý 16-bit, šest pracovních módů a volitelně
BCD čítání. CTC řídí audio (CTC0), generuje vlastní hodinový signál
a slouží jako zdroj přerušení.

### Control word

Pás registru s posledním Control Word zapsaným CPU na řídicí port:
hex hodnota, osm buněk bitů s vyznačenými poli SC / RL / MODE / BCD
a jeden dekódovaný řádek na každé pole.

| Pole | Bity | Význam |
|------|------|--------|
| SC | D7-D6 | Select Counter - 0 = Counter 0, 1 = Counter 1, 2 = Counter 2, 3 = Illegal (Read-Back not supported) |
| RL | D5-D4 | Read/Load Format - Latch / LSB only / MSB only / LSB + MSB |
| MODE | D3-D1 | Pracovní mód 0 až 5. Hodnoty 6 a 7 jsou aliasy módů 2 a 3; řádek pak ukazuje například `(6 -> 2)` |
| BCD | D0 | 0 = binární čítání, 1 = BCD (4-dekádové) |

### Tabulka čítačů

Jedna porovnávací tabulka se sloupci **CTC0**, **CTC1** a **CTC2**.
Všechny tři čítače jsou vidět najednou.

| Řádek | Význam |
|-------|--------|
| OUT | Aktuální úroveň výstupu čítače |
| GATE | Poslední úroveň GATE vstupu |
| Mode | Aktuální mód (Mode 0 Interrupt on Terminal Count, Mode 3 Square wave atd.) |
| BCD | Binární / BCD čítání |
| Read/Load format | Kolik bytů a v jakém pořadí CPU čte/píše |
| State | Vnitřní stavový automat (LOAD / COUNTDOWN / WAIT_GATE1 ...) |
| Load done | Preset byl plně zapsán a aktivován |
| R/L sequence byte | Index aktuálního bytu v probíhající Read/Load sekvenci |
| Latch pending | 1 = zachycená hodnota čeká na přečtení |
| Counter | Aktuální hodnota čítače (živé odpočítávání) |
| Preset (active) | Preset, na který se čítač nahrává |
| Preset (queued) | Nově zapsaný preset, který čeká na použití |
| Read latch | Zachycená hodnota pro probíhající čtení |
| Mode 3 target | Jen Mode 3: cílová hodnota aktuální půlperiody |
| Mode 3 half period | Jen Mode 3: polovina periody (50 % duty obdélník) |
| Last event (ticks) | Čas emulátoru poslední zpracované události čítače |
| Scheduled event (ticks) | Čas emulátoru další naplánované události, nebo `(inactive)` |
| Output callback | `registered`, pokud něco v emulátoru sleduje změny OUT (zvuk, linka přerušení), jinak `(none)` |

Oba řádky Mode 3 jsou vidět vždy. Čítač, který není v Mode 3, v nich
má `-`.

### Tip - sledování mid-frame palette efektů

Pokud ladíte program, který přepíná paletu nebo border barvu uprostřed
snímku (klasický raster trik), sledujte v CTC State okně řádek
**Counter** ve sloupci CTC2. Jakmile dosáhne nuly, vygeneruje
přerušení, ve kterém hra zapisuje nové barvy. Když Counter zamrzne
nebo se nepohybuje, přerušení se negeneruje - obvykle špatně zapsaný
preset nebo zakázaný INT mask v PPI Port C.

### Tip - audio ticho

Pokud kanál CTC0 běží správně (Counter klesá od Preset (active)
k nule v Mode 3), ale ve sluchátkách je ticho, podívejte se do PPI
State na PC0 (audio mask) - hodnota 0 znamená utlumeno, 1 propustnuto.


## PPI 8255 State

Čip Intel 8255 má tři 8-bit porty (A, B, C). V MZ-800 / MZ-700 /
MZ-1500 obstarává centrální I/O - vzorkování klávesnice, čtení CMT
dat, ovládání motoru pásky, beeper mask, signál VBLN.

Okno má tři záložky: **Ports**, **Keyboard matrix** a **Autotype**.
Při přepnutí záložky okno nemění velikost.

### Záložka Ports - Control word

Pás registru s posledním bytem zapsaným na řídicí port PPI. PPI
rozlišuje dvě interpretace podle bitu D7:

- **Mode Set (D7 = 1)** - konfigurace módu a směru každého portu.
  Bity nastavují směry portů A, B, vyšší a nižší poloviny C a
  módové skupiny.
- **Bit Set/Reset (D7 = 0)** - jednorázové nastavení nebo vynulování
  konkrétního bitu Port C.

Pás ukazuje jen tu interpretaci, která platí pro aktuální hodnotu
D7 - mění se s ní jména polí pod buňkami bitů i dekódované řádky.

### Záložka Ports - Port A (klávesnicový sloupec)

Port A je výstupní. CPU sem zapisuje, který sloupec klávesnicové matice
chce vzorkovat. Dekód bitů:

| Bity | Význam |
|------|--------|
| D3-D0 | Sloupec klávesnice (0-9) |
| D4 | JOY1 enable (active LOW, jen na MZ-800 / MZ-1500) |
| D5 | JOY2 enable (active LOW, jen na MZ-800 / MZ-1500) |

Na MZ-700 řádky JOY1/JOY2 zobrazí poznámku "not present on this arch".

### Záložka Ports - Port C

Port C má část bitů výstupních (D0-D3) a část vstupních (D4-D7).
Výstupní bity panel ukazuje přímo z PPI (klidový stav), PC4 ukazuje
hodnotu, jakou by přečetl program. Vstupní bity D5-D7 se v reálném HW
počítají až v okamžiku čtení - jejich buňky bitů jsou zašedlé, jejich
řádky jsou bez hodnoty a pás nese poznámku "PC5-PC7 are computed when
the port is read". Panel je nesleduje proto, že samotné jejich
přečtení by mělo vedlejší účinek (vzorek CMT, vyhodnocení GDG rasteru).

| Bit | Směr | Význam |
|-----|------|--------|
| D0 | OUT | CTC0 audio mask (0 = ticho, 1 = propustnuto). Není na MZ-700. |
| D1 | OUT | CMT data out (bit do pásky) |
| D2 | OUT | CTC2 INT mask (0 = blokováno, 1 = povoleno) |
| D3 | OUT | CMT motor control (rising edge přepíná motor) |
| D4 | IN  | CMT motor state (aktuální stav motoru) |
| D5 | IN  | CMT data in (počítáno při čtení) |
| D6 | IN  | Cursor blink generátor (počítáno při čtení) |
| D7 | IN  | VBLN - vertical blanking flag (počítáno při čtení) |

Pokud potřebujete sledovat D5-D7 v reálném čase i s vedlejšími účinky,
otevřete okno **I/O Ports Overview**, které čte port stejně jako CPU.

### Záložka Keyboard matrix

Při IN na Port B vrátí PPI bity aktuálně vzorkovaného řádku klávesnice
podle sloupce nastaveného na Port A. Záložka zobrazí celou matici
10 sloupců x 8 bitů najednou ve formě gridu. Přepínač **View** nad
gridem volí jeden ze tří pohledů:

| View | Co ukazuje |
|------|------------|
| **Combined** | Co reálně dostane CPU při IN (fyzická klávesnice AND virtuální) |
| **Physical** | Jen fyzická SDL klávesnice |
| **Virtual** | Jen virtuální klávesnice (VKBD / autotyping) |

Polarita je **active LOW** - vyplněná buňka = klávesa stisknutá
(bit 0), prázdná buňka = klávesa uvolněná (bit 1). Záhlaví sloupců
0 až 9 je hodnota PA, řádky b0 až b7 odpovídají bitům v Port B.

### Záložka Autotype

Tabulka se stavem automatického psaní virtuální klávesnice. Užitečné
pro ladění VKBD makro skriptů nebo pokud program nereaguje na vstup z
virtuální klávesnice.

| Řádek | Význam |
|-------|--------|
| Remaining text | Text, který se má ještě napsat, nebo `(none)` |
| Text position | Index aktuálního znaku v textu |
| Matrix code | Poslední dekódovaný kód klávesy (sloupec a bit), hex a binárně |
| Shift required | Aktuální znak potřebuje Shift |
| Key-down phase | Klávesa je právě stisknutá (na rozdíl od mezery mezi klávesami) |
| Key-down time (ms) / (ticks) | Jak dlouho je klávesa stisknutá |
| Key-up gap (ms) / (ticks) | Mezera mezi dvěma klávesami |
| Phase start (ticks) | Časová značka začátku aktuální fáze |

Hodnoty v ticích se zobrazují jako celá 64-bit čísla.


## Z80 PIO State

Z80 PIO je dvouportový programovatelný I/O obvod od Zilogu, plně
integrovaný do daisy-chain přerušovacího systému Z80. Slouží zejména
pro joystick a paralelní rozhraní.

K dispozici **pouze na MZ-800 a MZ-1500**. MZ-700 tento obvod nemá,
v buildu pro MZ-700 není panel dostupný (menu položka, klávesová
zkratka i okno jsou compile-time vyřazené).

### Pruh nahoře - INT / IEO a odložené povolení

| Položka | Význam |
|---------|--------|
| INT | Bit INT daisy-chain interrupt registru |
| IEO | Bit IEO daisy-chain interrupt registru |
| Interrupting port | Port, který drží aktuální INT (Port A / Port B / `(none)`) |
| Deferred enable | Odložené povolení přerušení (ICENA event) - `idle`, nebo `scheduled` s časem, kdy se enable aplikuje |
| Deferred enable port | Pro který port je event naplánován |

INT bit nasvícený = PIO drží signál `/INT` aktivní na sběrnici.
IEO bit (Interrupt Enable Out) je výstup pro navazující zařízení v
daisy chain - když je 0, blokuje přerušení od zařízení s nižší
prioritou.

### Záložky Port A / Port B

Každý port má svou záložku. Záložka obsahuje seznam šesti registrů
s buňkami bitů a tabulku sedmi stavových údajů.

#### Seznam registrů

| Řádek | Význam |
|-------|--------|
| Control byte (last written) | Poslední byte zapsaný na řídicí port; poznámka je jeho dekódovaný význam |
| I/O select (Mode 3) | Mode 3 maska směru (bit 0 = output, 1 = input) - mimo Mode 3 zobrazeno zašedle |
| Data output | Poslední byte zapsaný CPU na Data port |
| Data input (masked) | Maskovaný snapshot, který IN vrátí |
| Interrupt vector | IM2 vektor (bit 0 vždy 0) |
| Interrupt mask | Maska bitů sledovaných pro interrupt podmínku (0 = sledován) |

Z80 PIO řídicí port je sekvenční stavový automat - význam zapsaného
bytu závisí na předchozí operaci. Poznámka u řádku **Control byte
(last written)** se proto dekóduje podle toho, co řídicí port
očekával PŘED zápisem tohoto bytu: Interrupt Vector Word, Mode
Control Word, Interrupt Control Word, Interrupt Disable Word, IO
Select follow-up nebo Interrupt Mask follow-up. Mode Control Word pro
Mode 3 a Interrupt Control Word, který ohlašuje masku, tak zůstávají
dekódované správně a neukazují se jako navazující byte.

#### Tabulka stavu

| Řádek | Význam |
|-------|--------|
| Mode | Output (0) / Input (1) / Bidirectional (2) / Control (3) |
| Next control byte | Jaký byte PIO očekává příště (Command / IO Mask Control Word / Interrupt Mask Control Word) |
| Interrupt enable | Enabled / Disabled |
| Interrupt function | OR (jakýkoliv bit) / AND (všechny bity) |
| Interrupt level | LOW (active 0) / HIGH (active 1) |
| Interrupt pipeline | Stav INT pipeline portu (None / Pending / Received / Re-Pending) |
| Last condition result | Výsledek posledního vyhodnocení interrupt podmínky (TRUE / FALSE) |

### Tip - joystick nereaguje

Pokud joystick nereaguje, sledujte v Z80 PIO State okně řádek
**Data output** nebo **Data input (masked)** odpovídajícího portu -
hodnota se musí měnit, když hýbete pákou. Pokud se nemění, problém je
výš ve vrstvě (mapování SDL joysticku v iface), ne v emulaci PIO.


## PSG SN76489 State

Programovatelný zvukový generátor - tři tónové kanály + jeden šumový
kanál. Na MZ-800 jeden chip (mono), na MZ-1500 dva chipy (stereo
Left + Right). MZ-800 podporuje stereo volitelně podle ROM presetu.

K dispozici **pouze na MZ-800 a MZ-1500**. MZ-700 tento obvod nemá,
v buildu pro MZ-700 není panel dostupný (menu položka, klávesová
zkratka i okno jsou compile-time vyřazené).

### Pruh Latch

PSG má dvoubytový protokol. Nejdřív LATCH byte (bit 7 = 1) vybere
cílový kanál a typ následujícího data bytu (tone / attenuation),
pak DATA byte (bit 7 = 0) zapíše hodnotu.

| Položka | Význam |
|---------|--------|
| Latched channel (CS) | Index kanálu (0-3), do kterého půjde příští DATA byte |
| Next DATA byte targets | `tone / noise cfg` nebo `attenuation` |

### Tabulka kanálů

Jedna porovnávací tabulka se čtyřmi kanály ve sloupcích - **CH 0
TONE**, **CH 1 TONE**, **CH 2 TONE** a **CH 3 NOISE**. Řádek, který
se kanálu netýká, má `-`.

| Řádek | Význam |
|-------|--------|
| Attenuation | 0-15. 0 = max hlasitost (0 dB), krok -2 dB, 15 = utlumeno (kanál vypnut) |
| Level | Stejná hodnota v dB, například `0 dB (max)`, `-10 dB`, `silent (off)` |
| Divider | Tónové kanály: 10-bit hodnota 0-1023, hex a decimálně |
| Frequency | Tónové kanály: vypočítaná výstupní frekvence v Hz / kHz |
| Note | Tónové kanály: nejbližší nota + odchylka v centech a MIDI číslo (např. `A4 +5c (69.05)`) |
| Noise divider | CH 3: 0, 1, 2 = pevné PSG děličky 16 / 32 / 64; 3 = řízeno tone dividerem kanálu 2 |
| Noise feedback | CH 3: PERIODIC (jednoduchý LFSR) / WHITE (XOR feedback, širší spektrum) |
| Waveform | Schéma průběhu výstupu, viz níže |

Divider 0 se chová jako 1024. Divider 1 dává stálou úroveň (žádná
oscilace) - řádek Frequency pak zobrazí "DC (no oscillation)".

### Řádek Waveform

Poslední řádek tabulky kreslí schéma výstupu každého kanálu podle
aktuálního nastavení čipu. Není to záznam zvuku.

Omezení, která je dobré znát:

- Tónový kanál kreslí vždy **4 periody** obdélníku, bez ohledu na
  frekvenci. Slouží k tomu, abyste poznali, že kanál opravdu osciluje
  a jak hlasitě, ne k přesnému měření doby trvání.
- Noise kanál zobrazuje **pevný vzor** - při každém vykreslení je
  stejný a neliší se mezi PERIODIC a WHITE (to ukazuje řádek Noise
  feedback).
- Výška průběhu odpovídá útlumu.
- Při divideru 1 je schéma rovná čára s popiskem "DC".
- Při utlumení (Attenuation = 15) je výstup rovná čára uprostřed
  s popiskem "silent".

### Stereo (MZ-1500, volitelně MZ-800)

V stereo režimu panel zobrazí dvě sady pod sebou pod nadpisy
**Left (chip 0)** a **Right (chip 1)**. Každý chip má vlastní pruh
Latch a vlastní tabulku 4 kanálů. V mono režimu se zobrazí jen jeden
chip, bez nadpisu.

### Tip - tichý kanál

Pokud kanál hraje špatně:

1. Zkontrolujte Attenuation - 15 = úplně utlumeno.
2. Zkontrolujte Divider - hodnota 1 znamená stálou úroveň, žádný
   slyšitelný tón. Hodnota 0 se chová jako 1024.
3. Sloupec CH 3 je šumový kanál - hraje šum, ne tón.
4. Pokud PSG vypadá v pořádku, podívejte se do PPI State na PC0
   (audio mask CTC0) - musí být 1, jinak je celá audio cesta
   utlumena.


## Vztah k I/O Ports Overview

I/O Ports Overview a per-chip panely se doplňují:

| Okno | Co zobrazuje |
|------|--------------|
| **I/O Ports Overview** | Seznam všech portů po zařízeních a jejich poslední hodnota |
| **Per-chip State panel** | Vnitřní strukturu konkrétního čipu - sequencery, automaty, dílčí registry |

Typický postup: I/O Ports Overview nechte otevřené trvale jako přehled,
per-chip panely otevírejte tematicky podle toho, co ladíte (CTC State
při raster glitch, PSG State při zvukovém problému, PPI State při
problému s klávesnicí nebo CMT).
