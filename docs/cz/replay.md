# Záznam a přehrání vstupů (Replay)

Vstupy jednoho běhu se jednou nahrají a pak přesně přehrají - ve stejném
nebo v novém procesu emulátoru, při libovolné rychlosti. Typické použití:

- hraji hru nebo program, dokud se neobjeví chyba, a pak přesně stejný
  běh opakuji, kolikrát potřebuji, s jinými breakpointy, trace nebo
  záznamem zápisů do paměti;
- nahraný běh slouží jako regresní test: `--replay-verify` v CI ověří,
  že ho nový build pořád odehraje stejně;
- při záznamu se vrátím o pár sekund a zkusím jinou cestu, při
  přehrávání skočím na libovolný snímek (viz [Checkpointy, návrat
  a skok](#checkpointy-návrat-a-skok)).

Všechny platformy (MZ-800, MZ-700 PAL i NTSC, MZ-1500). Záznam jde
přehrát jen v binárce téže platformy a TV normy.

## Jak to funguje

Záznam začíná kompletním snapshotem stroje (vždy s RAMdiskem, bez ohledu
na nastavení snapshotů), který se při startu uloží a hned znovu načte.
Spolu s ním záznam uloží obsah vložených médií (viz [Média](#média)). Od
té chvíle ukládá po emulovaných snímcích:

- každou změnu klávesnice (celou klávesnicovou matici: klávesnice
  počítače, okno virtuální klávesnice i klávesy z MCP dohromady)
  a joysticků (joystick hostitele, numerická klávesnice, MCP),
- resety a autotype,
- ovládání kazety (play, stop, pauza, vysunutí, výběr bloku, nahrávání
  na kazetu) a soubory vybrané v dialogu CMT hacku,
- zápisy debuggeru a nástrojů MCP (paměť, regiony paměti, registry,
  příznaky CPU, porty I/O, vyvolané IRQ a NMI),
- každých N snímků (výchozí 50, na PAL jedna sekunda) SHA-256 CPU
  (registry včetně skrytého stavu Z80), RAM, RAM MemExt, VRAM, PCG
  a periferií (CTC 8253, PIO 8255, Z80 PIO, PSG, GDG, řadič VRAM, řadiče
  disket a Quick Disku, s obrazem QDF i rozpracovaný zápis a čtení stopy,
  připojená karta GIDE)
  spolu s emulovaným časem. Obsah disků se nehashuje.

Všechny vstupy se přebírají na hranici snímku: klávesa stisknutá uprostřed
snímku se do emulovaného počítače dostane na jeho konci, při záznamu
i při přehrávání. Joystick hostitele se také čte jednou za snímek.
Přehrávání načte startovní snapshot, na stejných místech použije vstupy
a porovnává hashe. První snímek, jehož stav se liší, přehrávání zastaví.

Hodiny Unicardu ukazují při záznamu i přehrávání čas startu záznamu
a k němu emulovaný čas, takže program vidí při přehrání stejné hodiny.

## Záznam

| Způsob | Jak |
|--------|-----|
| Menu | **Replay -> Record Inputs...** se zeptá na soubor (`.mzr`) a začne. **Replay -> Stop Replay** ho uloží. Stejná tlačítka má i okno **Replay Control** (viz níže). |
| Příkazová řádka | `--replay-record <soubor>` nahrává od prvního snímku; soubor se zapíše při ukončení emulátoru. `--replay-hash-interval <N>` nastaví počet snímků mezi hashi (1-100000). |
| MCP | `emu_replay_record_start`, `emu_replay_record_stop`, `emu_replay_rewind`, `emu_replay_status` (viz [`mcp-server/tools-overview.md`](mcp-server/tools-overview.md)). |

Když emulace běží, pozastaví se na nejbližší hranici snímku, záznam začne
a emulace běží dál. Během záznamu je v levém dolním rohu obrazu
**REPLAY REC** a číslo snímku.

Během záznamu:

- **Nastavení stroje** (menu HW & Devices, platforma, periferie, rozšíření
  paměti, ROM) a **načtení snapshotu** nejsou k dispozici: záznam by je
  nezopakoval. Přes MCP se nástroje, které stroj takto mění (načtení
  snapshotu, média, nastavení), odmítnou s vysvětlením. Změna zařízení,
  která nepřijde z menu (zkratka Alt+1..4, dialog výběru souboru, okno
  zařízení otevřené před začátkem záznamu nebo změna typu joysticku
  v okně Joystick Setup), se odmítne s hlášením také.
- **Kazetu** jde ovládat jako obvykle (okno Virtual CMT, MCP `emu_cmt_*`
  pro transport, přesun na blok a nahrávání na kazetu). Vložení jiné
  pásky, úpravy pásky (mazání, přesun a import bloků, analýza záznamu,
  informace o pásce, převod bloku na jiný profil), rychlost pásky,
  vlastní pulzy, polarita a režim načítání
  (přepínač Loading v okně Virtual CMT, v menu Use CMT Hack a Enable CPU
  Boost) během záznamu k dispozici nejsou; v okně Virtual CMT ani uložení
  pásky a export bloku nebo celé pásky.
- **Zápisy debuggeru** se zaznamenají, když emulace běží, a v pauze na
  hranici snímku - po pauze (tlačítko pauzy i MCP `emu_pause` pozastaví
  na konci snímku), po `emu_run(frames=N)` nebo po deadlinu. V pauze mezi
  hranicemi snímků (po kroku nebo breakpointu) se zápis odmítne: nejdřív
  doběhnout na další hranici snímku. Ovládání kazety a reset z takové
  pauzy počkají na další hranici snímku.
- **Akce breakpointů**, které zapisují (`poke`, `set`), se nezaznamenají;
  záznam dostane varování a správně se přehraje jen se stejnými
  breakpointy.
- Záznam nezačne, dokud běží autotype, jsou aktivní Freeze Bytes nebo
  kazeta nahrává.

## Přehrání

| Způsob | Jak |
|--------|-----|
| Menu | **Replay -> Play Replay...** se zeptá na soubor, načte startovní snapshot a rozběhne emulaci. **Replay -> Stop Replay** přehrávání ukončí. |
| Příkazová řádka | `--replay <soubor>` přehraje záznam po startu. `--exit-at-replay-end` ukončí běh na konci přehrávání, `--replay-verify` totéž v MAX SPEED (viz níže). |
| MCP | `emu_replay_play` (`pause_after_load` pro nastavení breakpointů před rozběhem), `emu_replay_seek`, `emu_replay_play_stop`, `emu_replay_status`; konec je pauza s důvodem `replay_end` nebo `replay_desync` (`emu_wait_stop`). |

Při přehrávání je v obraze **REPLAY PLAY** se snímkem a délkou záznamu.
Živý vstup (klávesnice, virtuální klávesnice, joystick hostitele, klávesy
z MCP) se ignoruje a okno Virtual CMT je zamčené (včetně režimu načítání,
v menu Use CMT Hack a Enable CPU Boost) - kazetu ovládá záznam.
Breakpointy, trace, záznam zápisů do paměti, screenshoty i nahrávání videa
fungují jako obvykle; pauza a krokování výsledek nemění.

Na konci se emulace pozastaví a oznámení ukáže výsledek:

| Výsledek | Význam |
|----------|--------|
| ended | záznam se přehrál do konce, všechny hashe souhlasily |
| differs at frame N | stav se od záznamu liší; oznámení vyjmenuje části (`cpu`, `ram`, `memext`, `vram`, `pcg`, `periph`, `time`) |
| deviated | během přehrávání něco zapsalo do stroje (zápis debuggeru, akce breakpointu `poke` / `set`, Freeze Bytes, reset); přehrávání doběhlo do konce, ale hashe se od té chvíle neověřovaly |

Rozdíl znamená, že se emulovaný počítač nechová jako při záznamu: jiná
verze nebo nastavení emulátoru, nebo vstup, který se nezaznamenává (viz
níže).

Přehrání nezačne, když je port joysticku v záznamu připojený a tady ne
(nebo naopak), nebo když je CMT hack v jednom z nich zapnutý a ve druhém
vypnutý: nastavení změnit a přehrát znovu.

## Checkpointy, návrat a skok

Při záznamu i přehrávání si emulátor drží checkpointy: každých 50
snímků (na PAL 1 sekunda) stav stroje v paměti. Části paměti, které se od
předchozího checkpointu nezměnily, checkpoint nekopíruje, jen sdílí:
první checkpoint s MemExt zabere kolem 2 MB, další podle toho, kolik se
v paměti a v obraze změnilo (v našich zkouškách 70 až 550 kB). Drží se
nejvýš 60 checkpointů a 64 MB. Když by jich bylo víc, starší se ředí:
16 nejnovějších zůstává po jednom intervalu, dál do minulosti jsou stále
řidší a první checkpoint záznamu zůstává, takže návrat i skok sahají
daleko do minulosti. Nabídka **Replay** ukazuje, kolik checkpointů je,
pro které snímky a kolik zabírají.

| Akce | Menu / klávesa | MCP |
|------|----------------|-----|
| Návrat při záznamu | **Replay -> Rewind**, `Alt + Shift + J` | `emu_replay_rewind` |
| Návrat při přehrávání | **Replay -> Rewind**, `Alt + Shift + J` | `emu_replay_rewind` |
| Skok na snímek při přehrávání | **Replay -> Seek...** | `emu_replay_seek` |
| Krok zpět po jednotlivých instrukcích při přehrávání | **Step Back** v okně Debugger, `Shift + F7` | `emu_step_back` |
| Skok na čas nebo instrukci při přehrávání | - | `emu_replay_goto` |

**Návrat při záznamu** vrátí stroj na předchozí checkpoint a zahodí vše,
co se po něm nahrálo; další volba Rewind jde o checkpoint dál. Emulace
tam zůstane stát a záznam pokračuje od toho místa, jakmile se znovu
rozběhne - stačí zkusit jinou cestu, uložený záznam obsahuje jen tu
poslední. Soubor záznamu počítá návraty (`rerecord_count`).

**Skok při přehrávání** přejde na snímek: dopředu přehrávání běží
maximální rychlostí a na tom snímku se pozastaví; zpět začne od
nejbližšího checkpointu (nebo od začátku záznamu) a doběhne na snímek.
Rychlost se pak vrátí na předchozí nastavení. Hashe se ověřují celou
dobu, breakpointy zůstávají aktivní. Během skoku je v obraze **REPLAY
SEEK** a cílový snímek. Návrat při přehrávání skočí na předchozí
checkpoint.

**Skok na čas** (jen přes MCP, `emu_replay_goto`) dojede přesně na
začátek instrukce v zadaném čase, nebo na řádek záznamu trace CPU Track
pořízeného při přehrávání, a vrátí stav stroje v tom okamžiku. Breakpointy
při něm ve výchozím stavu nezastavují. Recept je v MCP dokumentu
`emulator://docs/replay`.

Checkpoint nenese obsah disků. Když emulovaný program zapíše na disketu,
Quick Disk nebo disk IDE8 či GIDE, když se vložená páska vysune (i tím, že ji
nahradí nová nebo jiná páska) nebo když začne nahrávání do souboru (MCP
`emu_cmt_record` s cestou), checkpointy před tím už použít nejde: návrat
přes takový zápis se při záznamu odmítne (soubory disků uživatele se
nikdy nepřepisují), skok přes něj při přehrávání začne přehrávání od
začátku s čistými kopiemi médií.

Zápis na SD kartu Unicardu návrat neblokuje a návrat ho nevrací: soubory
na kartě zůstanou tak, jak je program zapsal, i když se stroj vrátí do
stavu před zápisem.

Nahrávání na pásku v kazetofonu návrat neblokuje: checkpoint si pásku
pamatuje a návrat na něj odstraní bloky nahrané po něm a vrátí poslední
blok, jméno souboru a příznak neuložených změn; checkpoint pořízený bez
pásky pásku vzniklou později vysune. Checkpoint pořízený během nahrávání
v něm po návratu pokračuje. Při běžícím autotype ani při dlouhém
nahrávání na kazetu (nahraný signál zabírá víc než 1 MB) checkpoint
nevznikne.

Checkpointy jsou jen v paměti, ne v souboru záznamu. Záznam přehrávaný
v novém procesu si během přehrávání sbírá vlastní; skok před první z nich
začne od začátku.

Interval, počet a paměť jsou v sekci `[REPLAY]` konfigurace (čísla
jsou tam šestnáctková jako všude v konfiguračním souboru; paměť v MB):

```
[REPLAY]
checkpoint_interval = 0x32
checkpoint_count = 0x3C
checkpoint_budget_mb = 0x40
```

`checkpoint_interval = 0` checkpointy vypne, `checkpoint_budget_mb = 0`
paměť nehlídá (platí jen strop počtu). Přes MCP jdou všechny tři hodnoty
nastavit pro jeden záznam nebo přehrávání (`checkpoint_interval`,
`checkpoint_count`, `checkpoint_budget_mb` u `emu_replay_record_start`
a `emu_replay_play`).

## Krok zpět

Debugger umí kroky vracet: **Step Back** v liště okna Debugger (vedle Step
Into) nebo `Shift + F7`, v pauze. Funguje při běžném ladění s otevřeným
debuggerem (viz Historie kroku zpět níže) i při přehrávání záznamu
vstupů. Jeden krok zpět
vrátí přesně to, co udělal jeden Step Into (jednu instrukci, jedno
opakování LDIR a podobných instrukcí, 4 T v HALT, i s přerušením přijatým
hned za ní); po N krocích zpět a N krocích vpřed je stroj ve stejném stavu
jako předtím. Emulátor se vrátí na nejbližší checkpoint před cílem
a dohraje na něj nejvyšší rychlostí; breakpointy ho nezastaví a jejich akce
se neprovedou.

- Tlačítko je zakázané, když historie neběží (je vypnutá, jsou nastavené
  Freeze Bytes, pracuje plotter, nahrává se záznam vstupů) a nepřehrává se
  žádný záznam, nebo když se přehrávání odchýlilo (změnou stroje během
  přehrávání); bublina řekne proč. Na začátku historie se není kam vrátit.
- Krok zpět z první instrukce obsluhy přerušení se vrátí před instrukci,
  za kterou přerušení přišlo.
- Po kroku zpět začne historie instrukcí i historie zásobníku prázdná
  a plní se dalším krokováním. Zásobník volání (Callstack) ukáže po kroku
  zpět totéž co při kroku vpřed na stejné místo, pokud byl zapnutý už
  při přehrávání toho místa; jinak ukáže jen volání od skoku.
- První krok zpět po běhu dohrává od nejbližšího checkpointu (s výchozím
  intervalem nejvýš 1 sekundu emulace, v našich zkouškách do 30 ms)
  a cestou si těsně před cílem uloží krátký checkpoint. Další kroky zpět
  dohrávají jen od něj a trvají kolem 1 ms.

### Zpětný Step Over, Step Out a Run to Cursor

Kromě kroku zpět o instrukci umí Debugger i zrcadla ostatních krokovacích
příkazů (klávesy v okně Debugger a nabídka pod šipkou vedle tlačítka Step
Back, v pauze, s historií nebo při přehrávání):

- **Shift + F8, zpětný Step Over:** stojí-li stroj hned za návratem
  z podprogramu, vrátí se na instrukci CALL nebo RST, která ho zavolala (za
  návratem z obsluhy přerušení na instrukci, po které se přerušení přijalo);
  stojí-li hned za smyčkou DJNZ nebo blokovou instrukcí (LDIR a podobné),
  vrátí se na její první provedení v této řadě. Jinak je to obyčejný krok
  zpět.
- **Shift + F6, zpětný Step Out:** vrátí se na volání rutiny, ve které stroj
  stojí (v obsluze přerušení na přerušenou instrukci).
- **Shift + F4, zpětný Run to Cursor:** vrátí se na poslední průchod
  vybraným řádkem výpisu.

Emulátor kvůli tomu prochází historii po úsecích od nejbližšího
checkpointu směrem do minulosti, nejvýš 500 snímků (10 sekund emulace);
pak dojede na nalezené místo. Pravidla se řídí ukazatelem zásobníku SP,
takže program, který přepíná zásobníky nebo si upravuje návratové adresy,
je může obelstít: zpětný Step Over pak udělá obyčejný krok zpět, ostatní
nechají stroj, kde byl. Dlouhé hledání zruší Ctrl + F5 (stroj se vrátí, kde
byl). F6 je dopředný Step Out (běh do návratu z rutiny); potřebuje zapnutý
záznam zásobníku volání (Record v okně Callstack).

### Reverse Continue: zpět k breakpointu

**Shift + F5** v okně Debugger (nebo Reverse Continue v nabídce vedle
tlačítka Step Back; v pauze, s historií nebo při přehrávání)
vrátí stroj k poslednímu zásahu povoleného breakpointu před aktuálním
bodem: breakpoint na adrese přistane na hranici před instrukcí na té
adrese, hlídání čtení nebo zápisu paměti a portu před instrukcí, která
k adrese přistoupila (krok vpřed přístup provede), breakpoint na přerušení
před instrukcí, po které se přerušení přijalo. Zásah přesně v bodě, kde
stroj stojí, se nepočítá, takže opakované Shift + F5 jde po zásazích
dozadu.

Breakpointy se při hledání vyhodnocují tiše: jejich akce se neprovedou,
počet zásahů, `skip_count`, `hit_count`, hrany a proměnné se nemění;
`skip_count` a `hit_count` se v běhu zpět neuplatňují (zásah je každé
splnění podmínky). Breakpointy na HW událost a na signál přerušení se
v běhu zpět nevyhodnocují. Hledá se nejvýš 3000 snímků (60 sekund
emulace); bez zásahu zůstane stroj, kde byl, a když hledání dojde na
začátek historie, stroj zůstane tam. Ctrl + F5 hledání zruší.

### Historie kroku zpět při běžném ladění

Když je otevřený debugger, emulátor si na pozadí pamatuje vstupy
(klávesnici, joystick, reset, autotype, ovládání kazety a zápisy debuggeru
na hranici snímku) a ukládá checkpointy, stejně jako při záznamu vstupů,
ale jen v paměti a bez souboru. Díky tomu jde vracet kroky i bez
záznamu. Historii zapnete a vypnete v nabídce **Replay -> Step-Back
History** (Off, While debugging, Always) nebo v okně Replay Control.
Volba se uloží do sekce `[REPLAY]` konfigurace, kde jsou i další
nastavení:

```
[REPLAY]
history = DEBUGGER
history_budget_mb = 0x40
history_interval = 0x32
```

`history = DEBUGGER` (výchozí) znamená, že historie běží, když je debugger
aktivní; `ALWAYS` vždy, `OFF` nikdy. `history_budget_mb` je paměť
checkpointů v MB (výchozí 64), `history_interval` snímky mezi checkpointy
(výchozí 50).

Historie nic nezakazuje. Zápis do paměti nebo registrů z debuggeru
v pauze mezi hranicemi snímků (například po kroku nebo na breakpointu)
historii nepřeruší: krok zpět přes něj vrátí stroj do stavu před zápisem
a krok vpřed nebo rozběh přes to místo zápis zopakuje. Několik zápisů
v jedné pauze se počítá jako jeden. Co se zopakovat nedá, historii ukončí
a od toho místa začne nová; krok zpět přes takové místo nejde. Historii
ukončí: zásah do zařízení a médií, změna nastavení,
načtení snapshotu, akce breakpointu `poke` a `set`, zápis programu na
disketu, Quick Disk nebo disk IDE8 či GIDE, začátek nahrávání na kazetu do
souboru, reset v pauze, zápis na SD kartu Unicardu, do adresáře
virtuálního Quick Disku a výstup tiskárny do souboru. Síť karty Unicard
ani zapojení a vytažení jejího síťového kabelu historii neukončí (viz
[devices/unicard.md](devices/unicard.md)). Zápis za běhu
emulace a v pauze na hranici snímku (po běhu na počet snímků) se
zapamatuje a krok zpět ho zopakuje, stejně jako reset za běhu. Dokud jsou
nastavené Freeze Bytes nebo pracuje plotter, historie neběží. Při záznamu
nebo přehrávání záznamu vstupů má přednost záznam; historie začne znovu
po jeho konci.

Po kroku zpět je stroj v minulosti: přehrává se z historie a živá
klávesnice a joystick se ignorují. Okno Debugger to ukazuje pruhem pod
lištou ikon: "In the past", kolik snímků a taktů zbývá do konce historie,
a dvě tlačítka. **Go to end** vrátí stroj na konec historie (zůstane
v pauze), **Resume live here** zahodí historii za tímto místem a odtud se
pokračuje živě. Rozběh emulace (Continue) dohraje do místa, odkud jste se
vraceli, a pokračuje živě. Zásah v minulosti (zápis do paměti, reset
a podobně) zahodí historii za tímto místem a od něj se pokračuje živě;
historie před ním zůstává (i před zápisem do paměti nebo registrů v pauze
se pak dá vrátit). Oznámení v hlavním okně řekne, že se historie
zahodila (u zásahu, který historii přeruší celou, i proč).

Hodiny Unicardu běží při historii od času hostitele při jejím začátku
plus emulovaný čas (jako při záznamu) a joystick se čte jednou za snímek.

## Okno Replay Control

**Replay -> Replay Control...** (`Alt + J`) otevře plovoucí okno, které
může zůstat otevřené i při hraní: stav (vypnuto, záznam, přehrávání,
skok), soubor, snímek a čas (při přehrávání i s délkou záznamu), počet
událostí a checkpointů, návraty, odchýlení a poslední výsledek. Jeho
tlačítka spustí záznam nebo přehrávání, ukončí ho a vrátí na checkpoint;
pole Seek přesune přehrávání na snímek. Klávesy jsou vypsané vedle
tlačítek. Okno, které bylo otevřené, se po novém spuštění emulátoru
otevře znovu.

Oddíl **Step-Back History** ukazuje historii kroku zpět: volbu History
(Off, While debugging, Always), stav (běží, v minulosti, vypnuto a proč,
čeká na konec autotype nebo nahrávání), od čeho historie začala (zapnutí
nebo důvod posledního přerušení), její délku, paměť checkpointů proti
rozpočtu a počet přerušení. Tlačítka Go to end a Resume live here dělají
totéž co v okně Debugger.

Pod nimi je **časová osa** historie: pruh od jejího začátku po konec,
modře úsek, ve kterém stroj právě je, jantarovou čárkou místa zápisů
v pauze, trojúhelníkem záložky a svislou čarou poloha stroje. Klik nebo
tažení čáry (v pauze) přesune stroj na vybraný krok. **Záložky**: pole
pro jméno a Add Bookmark pojmenují aktuální polohu; Go na ni vrátí,
Delete ji smaže (záložka v historii, kterou něco přerušilo, je šedá
a skočit na ni nejde). **Back to Previous Position** vrátí stroj tam, kde
byl před posledním krokem zpět, zpětným hledáním, skokem nebo záložkou
(číslo v závorce je, kolikrát to jde). Výsledek zpětného hledání, které
nic nenašlo, a výsledek dotazu na poslední zápis ohlásí oznámení
v hlavním okně.

## Média

Při startu záznamu se do souboru záznamu uloží obsah všech vložených
médií:

| Médium | Uloží se |
|--------|----------|
| diskety (všechny mechaniky FDC i druhého řadiče FDC1) | obraz tak, jak ho drží emulátor, včetně změn dosud nezapsaných do souboru |
| Quick Disk | obraz (i obraz loaderu Unicardu) |
| disky IDE8 | soubor obrazu a ochrana proti zápisu (i prázdný obraz) |
| disky karty GIDE | soubor obrazu; obraz se zápisem vždy celý |
| kazeta | soubor pásky, aktuální blok, rychlost pásky, vlastní pulzy, polarita a rychlosti bloků |
| soubory vybrané v dialogu CMT hacku | každý vybraný soubor |
| ROM Disk ve stavu Connected (MZ-800) | obraz tak, jak ho drží emulátor (nejvýš 64 KB, i prázdný); ukládá se vždy celý |

Přehrání nasadí kopie těchto médií - i v novém procesu bez původních
souborů - a pracuje nad nimi: emulovaný program může zapisovat na disk
nebo nahrávat na kazetu, původní soubory se nikdy nezmění a nastavení
emulátoru (INI) zůstane, jak bylo. Mechaniky, které byly při záznamu
prázdné, jsou při přehrávání prázdné. Po přehrání se vrátí média podle
nastavení; vložená páska se vloží znovu od začátku s rychlostmi bloků
jako před přehráním. Když se soubor pásky během přehrání na disku změnil
(má jiné bloky), rychlosti se nevrátí a okno Virtual CMT ukáže varování.

**Po konci přehrání jsou vrácené diskety, Quick Disk a disky IDE8 a GIDE
chráněné proti zápisu**, i když jste ho zastavili, rozjelo se nebo selhalo
načtení startovního snapshotu. Stroj je ve stavu přehraného programu a jeho
další zápis by mohl poškodit vaše obrazy. Emulátor to ohlásí a menu i okna
zařízení ukážou důvod.

- Ochranu zruší **reset**, který vyvoláte vy (menu, klávesa, MCP, spuštění
  programu s resetem). Reset, který udělá sám program nebo karta Unicard, ne.
- U jednoho média ji zrušíte jeho novým vložením nebo v jeho menu:
  **Read-only** u disket a GIDE, **Write Protected** u Quick Disku, **Allow
  Writing to HDD0 / HDD1** u IDE8.
- Načtení snapshotu ochranu nezruší a další přehrání ji po svém konci vrátí.
  Nastavení v INI se nemění.
- Návrat na začátek záznamu ochranu nezapíná, přehrávání pokračuje nad
  kopiemi. Reset během nahrávání ji nezruší.

**Pozor na snapshot načtený až po resetu.** Když načtete snapshot uložený
během přehrávání nebo po jeho konci až po resetu, ochrana už neplatí a program
může podle starého obsahu paměti přepsat váš disk.

Před přehráním emulátor uloží neuložené změny vložených disket a Quick
Disku do jejich souborů. Když to nejde (soubor jen pro čtení, plný disk),
přehrávání se nespustí a emulátor ohlásí chybu `Unsaved changes: ...`
s médiem, souborem a důvodem; obraz i změny zůstanou (viz README.md, oddíl
Neuložitelné změny).

Uložená média jednoho záznamu mohou mít dohromady nejvýš 64 MB. Větší
obraz (typicky disk IDE8) se uloží jen jako hash SHA-256 a záznam dostane
varování; přehrání pak potřebuje vložený stejný obraz (ověří hash, jinak
odmítne začít) a pracuje nad jeho kopií.

Na disk IDE8 nad limitem, do kterého může program zapisovat, upozorní
emulátor hned při startu záznamu. K přehrání je potřeba obraz ve stavu
z tohoto okamžiku, proto soubor zkopírujte dřív, než do něj program zapíše.
Program po startu záznamu běží dál: emulaci si proto předem
pozastavte, po startu soubor zkopírujte a teprve pak pokračujte.
Záznam nezačne, když obraz disku IDE8 nejde přečíst nebo když stejný soubor
drží dva disky (IDE8 nebo GIDE) a některý do něj může zapisovat.

ROM Disk se do limitu počítá jako první a nikdy se neukládá jen jako
hash: když se jeho obraz do limitu nevejde, záznam nezačne. Přehrání
nasadí obraz ze záznamu místo souboru (soubor ROM disku se během přehrání
nečte, ani při návratu na checkpoint) a po konci vrátí ROM Disk, jak byl:
obraz, soubor, stav, bázi, pozici čtení, volbu **Boot MZF as from tape**
i volbu karty Unicard. Záznam s ROM diskem má verzi formátu 2; emulátor,
který zná jen verzi 1 (i vydání 2.0.7), ho odmítne načíst, místo aby ho
přehrál s jiným obrazem. Záznamy bez ROM disku mají dál verzi 1.

Záznam bez seznamu vložených médií emulátor nepřehraje: program by zapisoval
přímo do vašich obrazů. Takové záznamy vznikly jen ve vývojových verzích před
říjnem 2026, vydání 2.0.7 a novější seznam ukládají vždy.

Disky karty GIDE ([devices/gide.md](devices/gide.md)) mají tři zvláštnosti:

- Obraz se zápisem se nikdy neuloží jen jako hash. Když se do limitu
  nevejde, záznam nezačne a hlášení poradí přepnout disk na **Read-only**
  nebo použít menší obraz. Obraz jen pro čtení nad limit se uloží jako hash
  a záznam dostane varování.
- Je-li v obou discích stejný soubor a některý do něj může zapisovat, záznam
  nezačne. Dva soubory se stejným obsahem nevadí.
- Záznam pořízený bez karty ji při přehrání odpojí a po konci zůstane
  odpojená; byla-li předtím připojená, emulátor to ohlásí. Záznam s kartou ji
  připojí na základnu ze záznamu a po konci zůstane připojená. INI se nemění.

Záznam s připojenou kartou má verzi formátu 3 a starší emulátory ho odmítnou.

## Ověření záznamu v CI

```
mz800emu --headless --replay run.mzr --replay-verify --result-json result.json
```

`--replay-verify` přehraje záznam v MAX SPEED a na jeho konci ukončí
proces: návratový kód 0, když všechny hashe souhlasily (`reason:
"replay_end"`), 4 při rozdílném stavu (`replay_desync`,
`replay.outcome_frame` a `replay.desync_parts` v `result.json`), 3 když
záznam nejde spustit (nečitelný soubor, jiná platforma nebo TV norma, jiné
nastavení joysticku nebo CMT hacku, neuložený obraz, který se liší).
Viz [`mcp-server/headless-mode.md`](mcp-server/headless-mode.md).

Pozor: oprava emulátoru, která změní časování, výsledek legitimně změní -
rozdíl na novém buildu znamená "chování se změnilo", ne nutně chybu.

## Co se nezaznamenává

| Vstup | Co dělat |
|-------|----------|
| vložení nebo vysunutí média během záznamu | během záznamu není k dispozici (menu HW & Devices je zakázané, MCP ho odmítne); média vložit před záznamem |
| SD karta Unicardu (adresář hostitele) | přehrávat se stejným obsahem SD karty; záznam dostane varování, když je Unicard připojený |
| volné místo na SD kartě Unicardu (GETFREE, rezerva `sd_min_free_mb`) | karta čte živé volné místo disku počítače: přehrání může dostat jiné číslo a s ním jiný průběh programu; přehrávat na disku s podobným volným místem, případně s `sd_min_free_mb = 0` |
| Quick Disk ve virtuálním (adresářovém) režimu | přehrávat se stejným adresářem; záznam dostane varování |
| nastavení emulátoru mimo snapshot (INI) | přehrávat se stejným nastavením |

## Soubor záznamu

Soubor `.mzr` je ZIP archiv:

| Soubor | Obsah |
|--------|-------|
| `manifest.json` | formát, verze, platforma, délka snímku TV normy (`screen_ticks`), délka záznamu, interval hashů, počet návratů při záznamu (`rerecord_count`), varování, seznam médií (`media`: slot, soubor, velikost, SHA-256, zda je uložené), stav kazety (`cmt`), čas startu hodin Unicardu (`rtc_base`) a posun časového pásma počítače proti UTC v sekundách (`rtc_utc_offset`, podle něj karta s nastaveným `TIMEZONE` počítá čas z NTP; chybí = 0), typy joysticků (`joystick_types`), síťový kabel Unicardu na začátku (`unicard_net_cable`, chybí = vytažený), stav jeho spojení (`unicard_net_state`) a nastavení virtuálního serveru DHCP (`unicard_net_dhcp`: `ip`, `netmask`, `gateway`, `dns`, `dns2`; přehrání ho použije místo INI, chybí = výchozí hodnoty) |
| `start.mzs` | startovní snapshot |
| `inputs.jsonl` | jedna událost na řádek: snímek `f`, poloha `at` (`b` hranice snímku, `d` zápis debuggeru za běhu, `p` pauza na hranici snímku), druh `k` (`kbd`, `joy`, `autotype`, `reset`, `cmt`, `cmthack`, `dbg`, `unicard_net`) a jeho data; poslední řádek je `end`; soubor s daty sítě Unicardu (`unicard_net`) dohromady nad 256 MiB se nenačte |
| `hashes.csv` | `frame,ticks,cpu,ram,memext,vram,pcg,periph` |
| `media/<slot>.bin` | obsah uloženého média (`fdc0.0`, `qd`, `ide8.0`, `gide.0`, `cmt`, `romdisk`, ...) |

Verze formátu v `manifest.json`: 1 = záznam bez ROM disku, 2 = záznam
s připojeným ROM diskem (položka `romdisk` musí být uložená, nejvýš 64 KB;
prázdný obraz má položku délky 0 bez souboru v archivu), 3 = záznam
s připojenou kartou GIDE, i když nemá žádný disk (ROM disk v něm být může).
Verze 1 s položkou `romdisk` a verze, která nesedí se stavem karty ve
startovním snapshotu, se odmítnou.

`inputs.jsonl` je text: událost jde odebrat nebo posunout a zjistit, co
klávesa změnila. Hashe pak ukážou, kde se běh liší.
