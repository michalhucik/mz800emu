# Character Generator - prohlížeč a editor znakového generátoru

Okno **Character Generator** ukazuje znaky **znakového generátoru**, ze
kterého počítač kreslí text: všech 512 znaků (dvě sady po 256 znacích)
najednou, ve zvolených barvách, se srovnáním proti CG-ROM (nebo proti
původní CG-ROM nainstalované ROM či vestavěné sadě) a se značkou znaků,
které se právě mění. Navíc umí ukázat **libovolnou paměť jako znaky
8 x 8**: písma programů, která neleží ve znakovém generátoru, ale v RAM.

Okno znaky také **upravuje**: CG-RAM (MZ-800), RAM karty PCG-700 (MZ-700
s kartou) a **CG-ROM** na všech strojích. Nabízí plátno s velkými body
a nástroji kreslení, zrcadlení, otočení a posun, schránku okna, undo
a obnovení znaků z CG-ROM. Každá úprava jde hned do stroje a obraz
emulátoru ji ukáže (u CG-ROM podle stroje, oddíl **CG-ROM**). Sadu znaků
jde uložit do souboru a načíst ze souboru (binární data, tělo MZF, arch
PNG) a exportovat jako zdroj ASM nebo hex text; upravenou CG-ROM jde
uložit jako soubor ROM nebo rovnou použít jako uživatelskou ROM
emulátoru.

Znak má 8 x 8 bodů a 8 bajtů (bajt 0 je horní řádek). Bajt řádku y
znaku c sady s leží na offsetu `s * 800h + c * 8 + y`. Pořadí znaků je
**display kód** (kód, který program zapisuje do textové VRAM), ne ASCII:
písmeno `A` má display kód 01h. Sadu buňky obrazovky volí bit 7 jejího
atributu. V paměti emulátoru je levý bod znaku v **bitu 0** bajtu.


## Otevření

- Menu **Debugger -> Chips -> Character Generator**.
- Klávesová zkratka **Alt+X**.

Okno je na všech strojích (MZ-800, MZ-700, MZ-1500); jaké zdroje znaků
nabídne, záleží na stroji.

Poloha a velikost okna a volby (zdroj, šířka archu, umístění sad, zoom,
mřížka, barvy, zvýraznění, tabulka ASCII, region paměti, posun a pořadí
bitů, pohled Sheet, Canvas nebo Screen, zvětšení, mřížka a nástroj plátna,
zvětšení, mřížka a zvýraznění mapy obrazovky, poslední pořadí bitů souborů)
se pamatují mezi spuštěními emulátoru
(sekce `[CG_EDITOR_UI]` konfigurace).
Zmrazení, schránka okna a historie undo se nepamatují; zavření okna
zmrazení zruší.


## Zdroje znaků

Zdroj se volí nabídkou **Source** vlevo nahoře. Nabídka ukazuje jen
zdroje, které stroj má; zdroj, který právě nemá data (např. karta
PCG-700 není připojená), je zakázaný a bublina řekne proč.

| Zdroj | Stroj | Co ukazuje | Úpravy |
|-------|-------|------------|--------|
| **CG-RAM** | MZ-800 | První 4 KB roviny I VRAM. Z nich MZ-800 kreslí text vždy; při startu do nich ROM zkopíruje CG-ROM. | ano |
| **CG-ROM** | všechny | Pevný znakový generátor. Na MZ-800 je to jen vzor, který se kopíruje do CG-RAM; MZ-700 a MZ-1500 z něj kreslí text. | ano (oddíl **CG-ROM**) |
| **PCG-700 RAM** | MZ-700 s kartou PCG-700 | 2 KB RAM karty: kódy 80h až 0FFh obou sad (2 x 128 znaků). | ano |
| **PCG-700 effective generator** | MZ-700 s kartou PCG-700 | Generátor, ze kterého se s kartou kreslí: CG-ROM, v níž kódy 80h až 0FFh obou sad nahrazuje RAM karty. | jen čtení |
| **Memory region** | všechny | Libovolný region paměti debuggeru od zvoleného posunu (oddíl **Region paměti jako znaky**). | jen čtení |

Na MZ-800 jsou CG-RAM tytéž bajty jako začátek grafické roviny I.
V režimech MZ-800 (bit 3 registru DMD = 0) v nich proto není písmo, ale
obraz; okno to řekne pruhem nad archem (oddíl **Režim MZ-800**).

Na MZ-1500 okno ukazuje CG-ROM, ze které se kreslí text. Znaky PCG
MZ-1500 ukazuje a upravuje okno **PCG Editor**.

V emulátoru se po návratu z režimu MZ-700 barvy mimo vodorovné okno
obrazu berou z bajtů vzoru znaku 0 sady 1 v CG-RAM; že jde právě o znak
0, plyne jen z modelu obvodu GDG a na stroji to změřené není.


## Arch znaků

Levou část okna v pohledu **Sheet** zabírá **arch**: všechny znaky zdroje
v barvách **Ink** (bod) a **Paper** (pozadí). Prázdná místa na konci řady
mají barvu pozadí okna. Mezi sadami je vždy silnější čára.

Hlavičky archu: v rohu `Hex`, nad sloupci pořadí znaku v řádku (`+00`,
`+04`, ...), vlevo kód prvního znaku řádku se sadou (`1:00`, `1:20`,
..., `2:E0`); u zdroje s jednou sadou třímístné pořadí, u regionu paměti
offset v regionu. Bublina nad znakem ukáže sadu a kód, ASCII (když ho
display kód má), offset, adresu na sběrnici procesoru (když ji zdroj
má) a počet buněk obrazovky se znakem (**On screen**, když je znak na
obrazovce; oddíl **Pohled Screen**).

**Výběr:** klik vybere znak, tažení obdélník pozic archu. Shift + klik
rozšíří výběr. Dvojklik na znak nebo Enter přepne na pohled **Canvas**.

**Zoom** je v celých bodech obrazovky na bod znaku, nezávisle na měřítku
UI: **Fit width** (výchozí, arch se vejde na šířku), **Fit** (vejde se
celý) nebo 1x až 8x. Ctrl + kolečko myši nad archem mění zoom o stupeň
a znak pod kurzorem zůstane na místě.


## Lišta

Řada 1: **Source** (zdroj znaků), vpravo ikony **Load characters**
a **Save characters** (oddíly **Načtení znaků** a **Uložení znaků**),
**Restore from CG-ROM** (oddíl **Restore from CG-ROM**), nabídka
**CG-ROM** (oddíl **CG-ROM**), **Freeze** (zmrazení pohledu, také
klávesa F v obou pohledech; zmrazený arch i plátno mají jantarový
rámeček) a **Export...** (oddíl **Export**).

Řada 2 začíná přepínačem **Sheet | Canvas | Screen**; skupiny se při
úzkém okně zalomí celé. V pohledu Sheet:

| Prvek | Význam |
|-------|--------|
| **Width** | znaků na řádek jedné sady: 16, 32 (výchozí) nebo **Custom** 4 až 64 |
| **Sets** | u zdroje se dvěma sadami: **Stacked** (pod sebou, výchozí) nebo **Side by side** (vedle sebe) |
| **Zoom** | Fit width, Fit, 1x až 8x |
| **Grid** | tenké čáry mezi znaky (od zoomu 2x) |
| **Ink**, **Paper** | barva bodu a pozadí, jedna z osmi barev stroje (výchozí bílá na černé) |
| **Highlight: Differs from reference** | ztlumí znaky, které jsou stejné jako v předloze zvolené na kartě COMPARE (výchozí CG-ROM); vyniknou ty, které program změnil. U zdroje bez protějšku v CG-ROM je zakázané. |
| **Highlight: Changed** | jantarový trojúhelník v rohu znaku, který program v posledních snímcích změnil (výchozí zapnuto); znaky zapsané samotným oknem se neoznačí |
| **Highlight: Used on screen** | ztlumí znaky, které na textové obrazovce nejsou (výchozí vypnuto). Počítá se podle kódu a sady buněk obrazovky (oddíl **Pohled Screen**). Bez textu na obrazovce (režim MZ-800, data nejsou k dispozici) a u zdroje **Memory region** je zakázané. Se zapnutým **Differs from reference** zůstane neztlumený jen znak, který splní obě podmínky; podmínka, která nemá co ukázat (žádný odlišný nebo žádný použitý znak), se nepočítá. |
| tlačítka úprav | zrcadla, otočení, posun, inverze, vymazání, prohození (oddíl **Úpravy znaků**) |
| **Copy**, **Paste** | schránka okna |
| **Undo**, **Redo** | bublina řekne, o jaký krok jde |

V pohledu Canvas má řada 2 nástroje plátna, tlačítka úprav, Copy a Paste,
Undo a Redo a **Zoom** plátna (Fit nebo 4 až 48 bodů obrazovky na bod),
**Grid** (čáry mezi body, od 6 bodů obrazovky na bod), **Ink** a **Paper**.

U zdroje **Memory region** je v pohledu Sheet za přepínačem skupina pro
region (oddíl **Region paměti jako znaky**).

Pruh nad archem upozorní, když data nejsou k dispozici, když zdroj nemá
data (karta PCG-700 není připojená, region v sestavě není), když je
MZ-800 v režimu, ve kterém CG-RAM nese obraz, a když se s kartou PCG-700
nekreslí z efektivního generátoru (karta je vypnutá). U zdroje CG-ROM
upozorní na MZ-800, že se z CG-ROM nekreslí, a na MZ-700 se zapnutou
kartou PCG-700, že kódy 80h až 0FFh se kreslí z RAM karty (oddíl
**CG-ROM**).

Stavový řádek ukazuje vlevo počty **Blank** (prázdné znaky), **Differs**
(znaky odlišné od předlohy karty COMPARE), **Changed** a **Used** (znaky
zdroje, které jsou na obrazovce; jen když je text obrazovky k dispozici)
nebo zprávu (např. proč úprava nejde), uprostřed znak pod myší (jinak
vybraný znak) a jeho pozici v archu (v pohledu Canvas bod pod myší a jeho
znak, `x 12  y 5  1:41`, v pohledu Screen buňku a její znak), vpravo **Live** nebo **Frozen**. Když se CG-ROM liší
od nainstalované ROM, je vpravo u každého zdroje jantarová kontrolka
**CG-ROM modified**; bublina řekne jméno ROM a kdy úprava zmizí.


## Pravý sloupec

**SELECTION** (pohled Sheet): zvětšený náhled výběru (nejvýš 8 x 8 znaků)
a tlačítka:

- **Copy bytes** (také Ctrl+C v archu) - do schránky text, pro každý znak
  výběru řádek `1:41: 18 24 42 7E 42 42 42 00` (u zdroje s jednou sadou
  `041: ...`); bajty tak, jak jsou ve zdroji;
- **Show in Memory Browser** - otevře Memory Browser na prvním bajtu
  prvního znaku výběru (u efektivního generátoru PCG-700 zakázané: není
  to region paměti).

**CHARACTERS** (pohled Canvas): zmenšený arch celého zdroje. Klik vybere
znak, tažení obdélník, Shift + klik rozšíří výběr.

**CHARACTER** (první znak výběru):

- **Character** - kód znaku v sadě (hex a dekadicky); zápis a Enter
  skočí na znak a arch k němu odroluje (Ctrl+G v archu dá poli fokus);
  u dvou sad vedle přepínač **Set 1 | Set 2**;
- **Display code** a **ASCII** - ASCII podle tabulky **EU** nebo **JP**
  (převod display kódu na ASCII, jak ho dělá monitor); znak bez ASCII
  ukáže `-`. U regionu paměti se tyto řádky nekreslí;
- **Character set**, **Offset** (offset prvního bajtu znaku v regionu zdroje),
  **Address** (adresa na sběrnici procesoru, když ji zdroj má: u CG-RAM
  při připojení v režimu MZ-700, u CG-ROM MZ-1500 při zapnutém okně, kdy
  procesor čte bajty bitově obrácené);
- **On screen** - v kolika buňkách textové obrazovky znak je (**Not
  used**, když v žádné; `-`, když text obrazovky není k dispozici).
  Počítá se podle kódu a sady buněk, ne podle obrazu znaku: u zdroje,
  ze kterého stroj nekreslí (např. CG-ROM na MZ-800), to bublina řekne;
- tabulka **Row / Hex / Bits 7-0** - bajty tak, jak jsou uložené. Při
  levém bodu v bitu 0 je obraz v bitech zrcadlově.

**COMPARE:** znak zdroje vedle téhož znaku předlohy a počet lišících se
bodů (lišící se body jsou v pravém náhledu orámované, nad ním je jméno
předlohy). Předlohu volí **Compare with**:

- **CG-ROM** - současná CG-ROM stroje (výchozí; u zdroje CG-ROM chybí);
- **Installed ROM** - CG-ROM tak, jak ji přinesla nainstalovaná ROM, bez
  úprav (výchozí u zdroje CG-ROM);
- vestavěné sady ROM této binárky emulátoru (stejné jako v menu ROM;
  vývojové ROM jen ve vývojovém režimu).

Předloha platí i pro zvýraznění **Differs from reference** a počet
**Differs**. Nepamatuje se mezi spuštěními; po změně zdroje, ke kterému
nepasuje, se vrátí na **CG-ROM**. Obrazy CG-ROM jiných strojů v binárce
nejsou; srovnat s nimi jde přes **Load characters** do CG-RAM nebo přes
zdroj **Memory region**. U regionu paměti karta ukáže, že zdroj protějšek
nemá. Protějšek znaku RAM karty PCG-700 s kódem k je znak k téže sady
předlohy.


## Pohled Screen

Pohled **Screen** (třetí hodnota přepínače v řadě 2) ukazuje **textovou
obrazovku 40 x 25** stroje jako mapu: každá buňka je znak s barvami
svého atributu, nakreslený z generátoru, ze kterého kreslí stroj. Slouží
k tomu, aby šlo najít, které znaky program na obrazovce používá, vybrat
znak klikem do obrazu a hned ho upravit.

Odkud se bere text a z čeho se kreslí:

| Stroj | Text | Generátor mapy (**Drawn from**) |
|-------|------|---------------------------------|
| MZ-800 v režimu MZ-700 | VRAM znaků a atributů | CG-RAM |
| MZ-700 | VRAM znaků (0D000h) a atributů (0D800h) | CG-ROM; se zapnutou kartou PCG-700 efektivní generátor (kódy 80h až 0FFh z RAM karty) |
| MZ-1500 | vrstva textu (VRAM znaků a atributů) | CG-ROM |

Buňka se kreslí stejně jako na stroji: sadu volí bit 7 atributu, barva
bodu je bity 6 až 4 atributu, barva pozadí bity 2 až 0. Na MZ-1500 pak obě
barvy převádí paleta portu 0F1h (i při vypnuté vrstvě PCG): mapa ukazuje
převedené barvy a karta **CELL** ukazuje barvy atributu v řádku **Colors**
a barvy na obrazovce v řádku **Palette**.

- **Režimy MZ-800** (bit 3 registru DMD = 0) text nemají: místo mapy je
  text **Screen is in MZ-800 mode: there is no text on the screen.**
  a zvýraznění **Used on screen** je zakázané.
- **Režimy 0Ch až 0Fh** registru DMD: mapa ukáže znaky buněk s pruhem
  upozornění. Kódy a atributy buněk platí, stroj z nich ale kreslí obraz
  jinak.
- Mapa ukazuje stav v jednom okamžiku (jednou za snímek okna), ne změny
  během snímku (jiný generátor nebo jiný text v různých řádcích).
- Na MZ-800 mapa respektuje posun začátku řádků textu, který vzniká
  přepínáním režimu během snímku (například grafika nahoře, text dole),
  s rozlišením jednoho řádku textu; pruh nad mapou to řekne.
- Na MZ-1500 mapa ukazuje jen vrstvu textu; když je zapnutá vrstva PCG,
  pruh na to upozorní. Znaky PCG ukazuje okno **PCG Editor**.
- Když obraz kreslí samo připojené rozšiřující zařízení, pruh upozorní,
  že mapa ukazuje text 40 x 25 stroje, ne obraz zařízení.

**Lišta** pohledu Screen (řada 2): **Zoom** (Fit width, **Fit** výchozí,
1x až 8x bodů obrazovky na bod znaku; Ctrl + kolečko myši nad mapou mění
zoom o stupeň a buňka pod kurzorem zůstane na místě), **Grid** (čáry
mezi buňkami, od zoomu 2x, výchozí zapnuto), **Highlight: Selected
characters** (jantarový obrys buněk, jejichž znak je ve výběru archu,
výchozí zapnuto). Nad mapou jsou čísla
sloupců, vlevo čísla řádků. Zmrazená mapa má jantarový rámeček.

**Myš:** klik na buňku ji udělá kurzorem (orámovaná buňka) a vybere její
znak v archu zobrazeného zdroje (vidět je v kartě CHARACTERS a CHARACTER
a po přepnutí na Sheet). Když zobrazený zdroj znak nemá (např. zdroj
**PCG-700 RAM** a kód pod 80h, nebo **Memory region**), výběr se nezmění
a stavový řádek to řekne. Dvojklik na buňku vybere znak a přepne na
pohled **Canvas**. Bublina nad buňkou ukáže buňku, znak se sadou
a atribut.

**Karta CELL** (nad ostatními kartami pravého sloupce) popisuje buňku
kurzoru: **Cell** (pořadí buňky 0 až 999), **Address** (adresa kódu
buňky na sběrnici; na MZ-800 při připojení VRAM v režimu MZ-700),
**Attribute address**, **Character** (kód), **Character set**,
**Attribute**, **Colors** (popředí a pozadí podle atributu), na MZ-1500
**Palette** (tytéž dvě barvy na obrazovce, po paletě portu 0F1h), **Drawn
from** (generátor, ze kterého stroj kreslí) a tlačítko **Show in Memory
Browser** (otevře Memory Browser na bajtu kódu buňky ve VRAM). Bez mapy
jsou hodnoty `-`. Pod ní jsou karty pohledu Canvas (CHARACTERS,
CHARACTER, COMPARE).

**Klávesy** pohledu Screen (při fokusu mapy): šipky posunou kurzor buňky,
Home a End na začátek a konec řádku (vše i s výběrem znaku buňky), Enter
přepne na pohled Canvas, F zmrazí. Undo a Redo (Ctrl+Z, Ctrl+Y) platí;
klávesy úprav
(Delete, Ctrl+I, H, V, R, Ctrl+V) se v pohledu Screen nevyřizují, protože
výběr archu tam není vidět. Při úpravách textu (níže) klávesy píšou.

### Úpravy textu a barev

Tlačítko **Edit text** (ikona T na liště) zapne úpravy textové obrazovky.
Zapisuje se **přímo do VRAM stroje**, i za běhu; program může buňky hned
přepsat. Zapíšou se jen bajty, které se liší. Znaky generátoru se nemění.

Stavový řádek při tom ukazuje **Editing the machine**. Zvýraznění
**Selected characters** se při úpravách nekreslí, zakrylo by psaný znak.

Přibude řada nástrojů:

- **Pencil** kreslí znak po buňkách, **Rectangle** obdélník (se Shift
  vyplněný), **Fill** vyplní souvislou oblast buněk se stejným znakem
  i barvami.
- **Náhled** ukazuje, co se zapíše. Znak je ten, který je vybraný v archu
  nebo v kartě CHARACTERS. **Pravý klik** na buňku vezme znak i barvy z ní.
- **Character** a **Colors** určují, co se zapisuje: znak se sadou, barvy,
  nebo obojí.
- **Ink** a **Paper** jsou barva bodu a pozadí. Bit 3 atributu, který barvu
  neurčuje, zůstává beze změny.
- **Undo**, **Redo** - vlastních 256 kroků, oddělených od úprav znaků.
  Když program některé buňky mezitím změnil, Undo je přesto vrátí
  a stavový řádek to řekne.

**Psaní z klávesnice** (při fokusu mapy) zapisuje znaky od kurzoru v barvách
z lišty; bez zapnutého **Colors** barvy buněk zůstanou. Backspace vymaže
předchozí buňku, Delete buňku na kurzoru, Enter přejde na začátek dalšího
řádku. Šipky, Home a End kurzor jen posunou. Znak, který sada stroje nemá,
se nenapíše a stavový řádek to řekne.

Zapsat nejde při zmrazení pohledu, v režimech MZ-800, v minulosti
historie kroku zpět a při pauze záznamu vstupů uprostřed snímku.


## Úpravy znaků

Upravovat jde CG-RAM (MZ-800), RAM karty PCG-700 (MZ-700 s kartou)
a CG-ROM (všechny stroje, oddíl **CG-ROM**). Efektivní generátor PCG-700
a region paměti jsou jen ke čtení: nástroje úprav jsou zakázané a bublina
řekne proč. Úpravy jsou zakázané i při zmrazení pohledu (**Unfreeze the
view to edit.**); kopie do schránky okna tehdy funguje.

**Pohled Canvas.** Výběr nejvýš 8 x 8 znaků se kreslí jako jedna plocha
velkých bodů: mřížka bodů, silnější čára mezi znaky, prázdná místa archu
barvou karty, kód znaku v jeho rohu, když je znak dost velký, obrys bodu
pod myší. Větší výběr nebo výběr bez znaků ukáže místo plátna zprávu.
Plátno jde otevřít i nad zdrojem jen ke čtení (jako velký náhled,
nástroje jsou zakázané).

Nástroje (aktivní je vždy jeden):

| Nástroj | Klávesa | Levé tlačítko | Pravé tlačítko |
|---------|---------|---------------|----------------|
| Tužka | B | kreslí body | kreslí pozadí |
| Guma | E | pozadí | pozadí |
| Čára | L | tažení: čára bodů | čára pozadí |
| Obdélník | U | tažení: obrys z bodů (Shift při puštění: plný) | totéž pozadím |
| Výplň | G | vyplní oblast stejných bodů (4 sousedé) body | pozadím |

Tah tužkou nebo gumou se zapisuje do stroje už během tahu (jednou za
snímek okna) a po puštění tlačítka je jedním krokem undo. Čára a obdélník
se při tažení ukazují náhledem a zapíšou se po puštění tlačítka; Esc
během tažení náhled zruší a okno nezavře. Výplň nepřechází přes prázdná
místa archu.

**Tlačítka a klávesy úprav** (pohled Sheet i Canvas):

- **Flip horizontally** (H), **Flip vertically** (V), **Rotate** (R,
  po směru hodin, jen čtvercový výběr), **Shift** doleva, doprava, nahoru,
  dolů o bod (v pohledu Canvas i Ctrl + šipky; bod, který vypadne, se
  vrátí z druhé strany) - výběr nejvýš 8 x 8 znaků je jedna plocha;
- **Invert** (Ctrl+I) a **Clear** (Delete) - každý znak výběru, výběr
  libovolné velikosti;
- **Swap** - prohodí dva vybrané znaky (výběr musí mít právě dva znaky).

**Schránka okna:** **Copy** (Ctrl+C) zkopíruje znaky výběru (a stejně
jako v pohledu Sheet jejich bajty jako text do schránky); **Paste**
(Ctrl+V) je vloží od levého horního rohu výběru a vybere vložený
obdélník. Schránka nese obraz znaků, ne bajty: znaky zkopírované ze
zdroje s levým bodem v bitu 7 (region paměti) vypadají po vložení do
CG-RAM stejně. Kopírovat jde z každého zdroje, i ze zdroje jen ke čtení,
takže jde znaky přenést z CG-ROM nebo z písma programu v RAM do CG-RAM.
Tvar, který se od výběru do archu nevejde, se nevloží.

Každá úprava je jeden krok undo.


## Zápis do stroje

Úprava jde do stroje hned, jedním příkazem debuggeru pro všechny změněné
znaky úpravy; v pauze okamžitě, za běhu na konci emulovaného snímku. Obraz
emulátoru se překreslí i v pauze, změna je tedy hned vidět. Program může
znaky kdykoli znovu přepsat (např. kopií vlastního písma); zvýraznění
**Changed** je pak označí.

CG-RAM se zapisuje přímo, ne přes registr formátu zápisu (WF) obvodu GDG:
okno zapíše přesně bajty z plátna.

Když zápis selže (např. emulátor končí), stavový řádek to ohlásí, nic se
nezmění a nevznikne krok undo. Selže-li zápis uprostřed tahu, tah skončí;
jeho krok undo nese jen body, které se zapsaly.

Během pořizování záznamu vstupů (replay) se úprava zapíše jako událost
záznamu, když emulace běží nebo stojí v pauze na hranici snímku (tlačítko
pauzy pozastaví na konci snímku). V pauze mezi hranicemi snímků (po kroku
nebo na breakpointu) by záznam úpravu nezopakoval: úprava se odmítne, nic
se nezmění, nevznikne krok undo a stavový řádek to ohlásí. Emulaci spusťte,
znovu pozastavte a úpravu zopakujte.

Když je stroj v minulosti historie kroku zpět (po kroku zpět), okno
nezapisuje: změna by zahodila historii za tímto místem. Úprava se odmítne,
nic se nezmění a stavový řádek řekne, co udělat: **Go to end** se vrátí na
konec historie, **Resume live here** zahodí historii za tímto místem
a odtud pokračuje živě (obojí v pruhu okna Debugger i v oddílu
**Step-Back History** okna **Replay Control**, viz
[replay.md](../replay.md)); pak úpravu zopakujte.


## Režim MZ-800

V režimech MZ-800 (bit 3 registru DMD = 0) nesou CG-RAM obraz roviny I.
Úpravy jsou povolené: okno zapíše bajty, které ukazuje, a každý krok jde
vrátit, úprava ale pak mění obraz. Pruh nad archem to řekne. Program může
režim přepnout uprostřed snímku; okno čte režim jednou za snímek okna.


## Undo

**Undo** (Ctrl+Z) a **Redo** (Ctrl+Y nebo Ctrl+Shift+Z) vrátí nebo
zopakují poslední úpravu. Bublina tlačítka řekne, o jaký krok jde.
Historie drží nejvýš asi 1 MB změn (tisíce kroků), přežije zavření okna
a neukládá se. Krok patří zdroji, který změnil: nad jiným zdrojem je undo
zakázané (**The last change belongs to another source.**).

Když program mezitím některé znaky kroku změnil, krok se provede i tak
a stavový řádek varuje, kolik znaků mezitím změnil stroj.


## Restore from CG-ROM

**Restore from CG-ROM** (řada 1) zkopíruje vzory znaků zpět z CG-ROM
v rozsahu:

- **Character** - první znak výběru;
- **Selection** - všechny znaky výběru;
- **This set** - sada prvního znaku výběru (nejdřív se zeptá);
- **Everything** - všechny znaky zdroje (nejdřív se zeptá).

Protějšek znaku RAM karty PCG-700 s kódem k je znak k téže sady v CG-ROM.
Každé obnovení je jeden krok undo; když se znaky s CG-ROM už shodují,
stavový řádek to řekne a nic se nezapíše. U zdroje jen ke čtení je
tlačítko zakázané. U zdroje CG-ROM je zakázané také: CG-ROM vrací do
stavu nainstalované ROM **CG-ROM -> Revert** (oddíl **CG-ROM**).


## CG-ROM

CG-ROM jde upravovat v běžícím stroji, na všech strojích, stejnými
nástroji jako CG-RAM (plátno, úpravy, schránka, **Load characters**,
undo). Co úprava na kterém stroji změní:

| Stroj | Co se změní hned | Co ne |
|-------|------------------|-------|
| MZ-700 | text na obrazovce (kreslí se z CG-ROM); s kartou PCG-700 efektivní generátor | kódy 80h až 0FFh při zapnutém zobrazení PCG-700 (ty se kreslí z RAM karty) |
| MZ-1500 | text na obrazovce; bajty, které program čte v okně CG-ROM | grafika PCG |
| MZ-800 | bajty, které program čte na 1000h až 1FFFh | obraz: MZ-800 kreslí text vždy z CG-RAM |

Na MZ-800 se úprava na obrazu projeví, až se CG-ROM zkopíruje do CG-RAM:
po studeném startu (reset), nebo nabídkou **CG-ROM -> Copy to CG-RAM**.
Pruh nad archem to u zdroje CG-ROM připomene a má akci **Copy to CG-RAM**
(totéž co **Copy to CG-RAM -> Everything**, s potvrzením). Na MZ-700 se
zapnutým zobrazením PCG-700 pruh řekne, že kódy 80h až 0FFh se kreslí
z RAM karty.

Programy CG-ROM čtou i jako data (např. písmo pro grafický režim).
Úprava CG-ROM proto může změnit i chování programu, nejen vzhled textu.

**CG-ROM modified.** Když se CG-ROM liší od nainstalované ROM, ukáže
stavový řádek u každého zdroje jantarovou kontrolku **CG-ROM modified**.

**Kdy úprava zůstane a kdy zmizí:**

- reset stroje: zůstane (reset ROM nepřepisuje);
- snapshot: uloží se s ním; načtení snapshotu s úpravou ji obnoví,
  načtení snapshotu bez úpravy (i snapshotu ze starší verze emulátoru)
  vrátí CG-ROM nainstalované ROM. Undo okna úpravu vrátí, stavový řádek
  varuje, že stroj znaky mezitím změnil;
- nová instalace ROM ji zahodí bez dotazu: výběr ROM v menu **HW &
  Devices -> ROM**, změna nastavení uživatelské ROM, zapnutí nebo vypnutí
  CMT hacku u uživatelské ROM s vlastní ROM pro CMT hack;
- ukončení emulátoru ji zahodí. Natrvalo ji zachová **Save as ROM...**
  nebo **Use as user-defined ROM...**.

Úprava se zapisuje stejně jako u ostatních zdrojů (oddíl **Zápis do
stroje**): záznam vstupů (replay) ji uloží jako ostatní zápisy debuggeru
a krok zpět ji vrátí. Okno **RAM Write Log** zápisy do CG-ROM
nezaznamenává. Zápis procesoru na adresy CG-ROM stroj dál zahazuje.
CG-ROM jde upravit i v okně **Memory Browser** (region CG-ROM) a přes
MCP (`emu_region_write` do regionu `cgrom`); obojí se chová stejně.

**Nabídka CG-ROM** (řada 1 lišty):

| Položka | Co dělá |
|---------|---------|
| **Revert selection** | znaky výběru vrátí na CG-ROM nainstalované ROM; jeden krok undo |
| **Revert everything** | celou CG-ROM vrátí na nainstalovanou ROM (nejdřív se zeptá); jeden krok undo |
| **Copy to CG-RAM -> Selection** | znaky výběru zkopíruje z CG-ROM do stejných znaků CG-RAM (jen MZ-800, jen se zdrojem CG-ROM) |
| **Copy to CG-RAM -> Everything** | celou CG-RAM přepíše vzory z CG-ROM (jen MZ-800, nejdřív se zeptá) |
| **Save as ROM...** | uloží CG-ROM do souboru 4096 B (dvě sady, levý bod v bitu 0, jako soubor CG-ROM uživatelské ROM) |
| **Use as user-defined ROM...** | uloží ROM 16 KB a vybere ji jako uživatelskou ROM (níže) |

**Revert** jde jen se zobrazeným zdrojem CG-ROM a jen když je CG-ROM
upravená; jinak jsou položky zakázané a bublina řekne proč. Když se znaky
s nainstalovanou ROM už shodují, stavový řádek to řekne a nic se
nezapíše. **Copy to CG-RAM** je krok undo zdroje CG-RAM: vrátit ho jde po
přepnutí zdroje na CG-RAM. **Revert**, **Copy to CG-RAM** a **Use as
user-defined ROM...** jsou při zmrazení zakázané (uživatelská ROM by
spojila zmrazenou CG-ROM s monitorem nainstalovaným teď); **Save as
ROM...** uloží CG-ROM tak, jak ji okno ukazuje (při zmrazení zmrazený
stav).

**Use as user-defined ROM...** se nejdřív zeptá, pak v souborovém
dialogu zvolíte soubor (`.rom`). Uloží do něj jeden soubor ROM 16 KB:
dolní ROM (monitor) nainstalované ROM, upravenou CG-ROM a horní ROM
(MZ-700 horní ROM nemá, místo ní jsou bajty 0FFh), v pořadí, v jakém je čte
volba uživatelské ROM "All-in-one file". Pak nastaví uživatelskou ROM
na tento soubor (ostatní nastavení uživatelské ROM zůstanou) a vybere ji.
Emulátor ROM nainstaluje hned, bez resetu; obsah paměti ROM se nemění,
upravená sada je teď CG-ROM nainstalované ROM a kontrolka **CG-ROM
modified** zhasne. Volba CMT hacku nové uživatelské ROM: když už byla
vybraná uživatelská ROM, zůstane její volba; jinak **Default**, nebo
**Disabled**, když vybraná ROM CMT hack nepodporuje. Když se tím změní
uložená volba **Custom**, otázka to řekne. Když je nainstalovaná vlastní
ROM CMT hacku (uživatelská ROM s volbou **Custom** a zapnutým CMT
hackem), je položka zakázaná: monitor by se vzal z ROM CMT hacku
a přepnutí by tu ROM znovu nainstalovalo s její starou CG-ROM. Nejdřív
vypněte CMT hack, nebo použijte **Save as ROM...**. Nastavení se uloží
do konfigurace při ukončení emulátoru, ROM tedy platí i po restartu.
K vestavěné ROM se vrátíte výběrem v menu **HW & Devices -> ROM**. Při
přehrávání a nahrávání záznamu vstupů emulátor změnu ROM odmítne
a ohlásí to; soubor zůstane uložený.


## Region paměti jako znaky

Zdroj **Memory region** ukáže libovolný region debuggeru (např. **Logical
Z80** - bankovaný pohled procesoru, **User RAM**, roviny VRAM) od
zvoleného posunu jako znaky 8 x 8, nejvýš 512 znaků. Hodí se na písma
programů, která leží v RAM (hry v režimu MZ-800, CP/M). Zdroj je jen ke
čtení; jeho znaky jde přes schránku okna zkopírovat do CG-RAM.

- **Region** - nabídka regionů, které sestava má;
- **Offset** - posun v regionu (hex); tlačítka **-8**, **-1**, **+1**,
  **+8** ho posunou o znak nebo o bajt. Písmo programu nemusí začínat na
  násobku 8, proto jde posouvat po bajtech;
- **Bit order** - **Bit 0 left** (jako znakový generátor emulátoru) nebo
  **Bit 7 left** (běžné u písem v RAM); mění obraz, ne bajty.

Klávesy v archu: Ctrl+Left / Ctrl+Right posun o bajt, Ctrl+Up / Ctrl+Down
o řádek archu, Ctrl+PgUp / Ctrl+PgDn o celý arch. Posun se ořízne do
regionu; u konce regionu ukáže arch méně znaků. Region, který v sestavě
není (odpojené zařízení), ohlásí pruh; volba zůstane a po připojení se
zdroj vrátí.


## Uložení znaků

**Save characters** (ikona v řadě 1) uloží znaky zobrazeného zdroje do
souboru; jde to u každého zdroje, který má data, i u zdroje jen ke čtení
(CG-ROM, region paměti) a i při zmrazení (uloží se, co okno ukazuje).
Dialog **Save Characters** nabízí formát:

- **Binary** - holé bajty znaků; volby **From** a **Count** s rychlými
  volbami **Everything**, **Set 1**, **Set 2** a **Selection** (jen když
  znaky výběru jdou po sobě) a **Bit order** (**Bit 0 left** nebo **Bit 7
  left**). Pod volbami je velikost souboru.
- **PNG sheet (32 characters per row)** - černobílý obrázek 256 bodů
  široký, který jde načíst zpět.

**Save...** otevře souborový dialog. Formáty popisuje
[cg_charset.md](formats/cg_charset.md).


## Načtení znaků

**Load characters** (ikona v řadě 1) načte znaky ze souboru do
zobrazeného zdroje: CG-RAM (MZ-800), RAM karty PCG-700 (MZ-700) nebo
CG-ROM (všechny stroje; tak jde do CG-ROM načíst písmo nebo soubor
CG-ROM 4096 B). Tlačítko je zakázané, když zdroj nejde upravovat
(efektivní generátor PCG-700, region paměti, zdroj bez dat) a při
zmrazení; bublina řekne proč.

Po výběru souboru ukáže dialog **Load Characters** jméno a velikost
souboru a volby. Začíná-li soubor signaturou PNG, čte se jako arch PNG
(volba **To**, první cílový znak); jinak jako binární data:

- **Read as** - **Raw file** (celý soubor) nebo **MZF body** (tělo obrazu
  pásky MZF, jen u platné hlavičky; výchozí u přípony `.mzf`, `.m12`
  a `.mzt`);
- **Position** - offset prvního znaku (u MZF v těle, nebo **Address**
  v paměti) s tlačítky **-8**, **-1**, **+1**, **+8**;
- **Bit order** - **Bit 0 left** nebo **Bit 7 left**;
- **Take** - **In file order** (znaky souboru za sebou od **To**,
  s volbou **Count**) nebo **By display code** (znak podle sady a kódu
  cíle; písmo 4096 bajtů do RAM karty PCG-700).

**Náhled** pod volbami ukazuje znaky, které se načtou, ve zvoleném pořadí
bitů: když vypadají zrcadlově, přepněte **Bit order**. Řádek pod náhledem
řekne, kolik znaků se načte a kam, a upozorní na bajty za posledním celým
znakem. Volby, které nevyhovují (offset za koncem dat, příliš mnoho
znaků, cíl mimo zdroj, adresa mimo tělo MZF, obrázek jiného rozměru nebo
s jinou barvou než černou a bílou), řekne červený text a **Load** je
zakázané.

**Load** zapíše změněné znaky do stroje jedním zápisem a jedním krokem
undo; když se znaky se souborem už shodují, stavový řádek to řekne a nic
se nezapíše. Rozpracovaný tah na plátně se před načtením dokončí jako
vlastní krok undo. Načtení do CG-RAM v režimu MZ-800 je povolené jako
ostatní úpravy (mění obraz). Soubor větší než 4 MB, prázdný soubor nebo
soubor, který nejde přečíst, ohlásí dialog **Load Failed**.


## Export

**Export...** (řada 1) nabízí formát:

- **PNG image** - celý arch (**Whole sheet**) nebo obdélník výběru
  (**Selection**) jako obrázek se zvětšením 1x až 8x (výchozí 2x),
  volitelně s mřížkou. Obrázek má rozvržení, pořadí bitů a barvy Ink
  a Paper jako arch; zvýraznění a výběr se nekreslí. Takový obrázek
  načíst zpět nejde (k tomu je arch PNG v **Save characters**).
- **ASM source** - zdroj pro assembler Z80: řádek `DB` s osmi bajty na
  znak, návěští z pole **Label** (výchozí `cg_chars`).
- **Hex text** - řádek na znak se sadou, kódem a osmi bajty.

U textu se volí **What** (**Selection** - znaky výběru bez prázdných míst,
**This set** - sada prvního znaku výběru, jen u dvou sad, **Everything**)
a **Bit order**. **Copy** dá text do schránky systému, **Save...** ho
uloží do souboru (`.asm`, `.txt`). Výběr jen z prázdných míst nemá co
exportovat; **Copy** i **Save...** jsou pak zakázané. Tvar textu popisuje
[cg_charset.md](formats/cg_charset.md).


## Klávesy

Při fokusu okna (žádné textové pole se neupravuje):

| Klávesa | Akce | Pohled |
|---------|------|--------|
| Ctrl+Z | Undo | všechny |
| Ctrl+Y, Ctrl+Shift+Z | Redo | všechny |
| Ctrl+C | Copy bytes a kopie znaků do schránky okna (Sheet: při fokusu archu) | Sheet, Canvas |
| Ctrl+V | vložení od levého horního rohu výběru | Sheet, Canvas |
| Delete | vymazání znaků výběru | Sheet, Canvas |
| Ctrl+I | inverze znaků výběru | Sheet, Canvas |
| H, V, R | zrcadlo vodorovně, svisle, otočení (výběr do 8 x 8) | Sheet, Canvas |
| B, E, L, U, G | nástroj: tužka, guma, čára, obdélník, výplň | Canvas |
| šipky | posun výběru | Sheet, Canvas |
| šipky | posun kurzoru buňky a výběr jejího znaku | Screen |
| Shift + šipky | rozšíření výběru | Sheet, Canvas |
| Shift + šipky | posun kurzoru buňky, stejně jako šipky | Screen |
| Ctrl + šipky | posun bodů plátna o bod | Canvas |
| Enter | přepnutí na pohled Canvas | Sheet, Screen |
| písmena, číslice, Backspace, Delete, Enter | psaní na obrazovku, jen se zapnutým **Edit text**; F pak pohled nezmrazí | Screen |
| Home / End | začátek / konec řádku | Sheet, Screen |
| PgUp / PgDn | o výšku viditelné části | Sheet |
| F | Freeze | všechny |
| Ctrl+G | fokus do pole Character | Sheet |
| Ctrl + šipky, Ctrl+PgUp / PgDn | posun regionu paměti (jen zdroj Memory region) | Sheet |
| Esc | při tažení čáry nebo obdélníku (i při Edit text) zruší náhled, jinak zavře okno | všechny |

Klávesy pohledu Sheet platí při fokusu archu (klik do archu), klávesy
pohledu Screen při fokusu mapy (klik do mapy). Klávesy
s Alt patří globálním zkratkám emulátoru. Při fokusu okna emulovaný stroj
klávesy nedostává.


## MCP

Totéž, co okno ukazuje, dávají klientovi MCP tři nástroje jen pro čtení,
které okno nepotřebují (fungují i s `--headless` a `--mcp-pipe`):
`emu_cg_chars_read` (bajty a body znaků zvoleného zdroje, kde jsou na
obrazovce, zda se liší od CG-ROM), `emu_cg_sheet_png` (arch znaků jako
PNG s kódy pozic) a `emu_cg_screen_map` (textová obrazovka jako display
kódy, atributy a ASCII, volitelně obraz jako pohled Screen). Zdroje jsou
stejné jako v okně (`cgram`, `cgrom`, `pcg700_ram`, `pcg700_effective`,
`region`); nastavení okna nástroje nemění.

Celé znaky zapíše jedním zásahem `emu_cg_chars_write` (také bez okna;
zápis nejde do undo okna). Okno samo ovládají `emu_cg_window_get` (stav
okna), `emu_cg_window_set` (otevření, zdroj, pohled, výběr a volby)
a `emu_cg_window_action` (úpravy výběru, Undo a Redo, Restore from CG-ROM,
Export do PNG, Revert a Copy to CG-RAM z nabídky CG-ROM, Save as ROM,
Save characters a Load characters s volbami modálů bez dialogu);
tyto tři nástroje potřebují okno emulátoru. Akce z MCP jdou stejnou cestou
jako tlačítka: úpravy jsou v undo okna, otevřený dialog okna blokuje akce
i změnu voleb, v minulosti historie kroku zpět se akce, která zapisuje do
stroje, odmítne a během pořizování záznamu vstupů v pauze mimo hranici
snímku MCP vrátí tentýž důvod jako okno. Zavření okna přes MCP je totéž
jako zavření křížkem (zruší Freeze a čekající potvrzení akce CG-ROM);
během kreslení na plátně MCP změny okna včetně zavření odmítne. Volbu
uživatelské ROM MCP nemá.
Popis je v [mcp-server/tools-overview.md](../mcp-server/tools-overview.md),
oddíl Nástroje znakového generátoru.

## Vztah k ostatním oknům

| Co potřebujete | Kde to najdete |
|---|---|
| Znaky CG-RAM, CG-ROM a PCG-700, srovnání s CG-ROM a vestavěnými sadami, úpravy CG-RAM, CG-ROM a RAM karty PCG-700 | **Character Generator** (toto okno) |
| Výběr ROM, nastavení uživatelské ROM | menu **HW & Devices -> ROM**, okno **User Defined ROM Settings** |
| Znaky PCG MZ-1500 v barvách, jejich úpravy | **PCG Editor**, viz [pcg-editor.md](pcg-editor.md) |
| RAM karty PCG-700 po sadách (MZ-700) | okno **PCG-700 Characters** nebo zdroj **PCG-700 RAM** tady |
| Surové bajty, úprava bajtů | **Memory Browser** (tlačítko **Show in Memory Browser**) |
| Režim zobrazení (DMD), mapování CG-ROM a CG-RAM | **GDG State**, **Memory Map** |
