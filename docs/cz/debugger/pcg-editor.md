# PCG Editor - prohlížeč a editor znaků PCG (MZ-1500)

Okno **PCG Editor** ukazuje všech **1024 uživatelských znaků PCG**
(Programmable Character Generator) MZ-1500 najednou, v barvách, jaké mají
na obrazovce, a umí je upravovat. Hry na MZ-1500 skládají ze znaků PCG
většinu grafiky; v okně je vidět, které znaky program definoval, které
právě používá a které se mění.

Každý znak má 8 x 8 bodů ve třech rovinách: rovina 1 je modrá složka,
rovina 2 červená a rovina 3 zelená. Tři bity bodu dávají **index barvy 0
až 7**, který se paletou (port 0F1h) převede na jednu z 8 barev. **Index 0
je průhledný**: na obrazovce je pod ním vidět text.

Okno má tři záložky:

- **Characters** - arch všech znaků a plátno pro jejich úpravu (oddíly
  níže až po **Sada znaků**);
- **Screen** - mapa obrazovky 40 x 25 buněk složená ze snímku stavu, viz
  oddíl **Záložka Screen**;
- **Sprites** - pojmenované obdélníky z kódů znaků (sprity), viz oddíl
  **Záložka Sprites**.

Znaky jde kreslit na **plátně**, zrcadlit, otáčet, posouvat, invertovat,
mazat, kopírovat a prohazovat (oddíl **Editace**). Ve výchozím režimu
**Live** jde každá změna hned do stroje a obraz emulátoru ji ukáže (oddíl
**Zápis do stroje**); každý krok jde vrátit (oddíl **Undo**). Sadu znaků
lze uložit do souboru a načíst ze souboru (oddíl **Sada znaků**). Obrazovku
(VRAM) ani paletu okno neupravuje; paletu zapíše jen **Write to machine...**
z projektu.

Sprity, rozvržení archu a data PCG lze uložit do **souboru projektu**
a ten později otevřít a upravovat (oddíl **Projekt**); z kontextové nabídky
lze založit **breakpoint na zápis** do znaku nebo do buňky obrazovky
(oddíl **Breakpointy**).

Okno je dostupné **jen na MZ-1500**.


## Otevření

- Menu **Debugger -> Chips -> PCG Editor**.
- Klávesová zkratka **Alt+Shift+X**.
- Z Memory Browseru: v regionu **PCG bank 1**, **2** nebo **3** pravé
  tlačítko myši nad bajtem -> **Show in PCG Editor**. Okno se otevře
  a vybere znak, do kterého bajt patří.

Poloha a velikost okna, aktivní záložka a volby lišty (rozvržení archu
včetně úseků, zoom, pohled, paleta, zvýraznění, pohled Sheet / Canvas
a volby plátna, volby záložek Screen a Sprites) se pamatují mezi
spuštěními emulátoru (sekce `[PCG_EDITOR_UI]` konfigurace). Zmrazení,
historie undo a schránka okna se nepamatují a sprity se do konfigurace
neukládají (jen do souboru projektu).


## Arch znaků

Levou část okna zabírá **arch**: všech 1024 znaků na černé kartě.
Průhledné body (index 0) jsou proto černé, stejně jako na obrazovce
s černým pozadím textu. Prázdná místa na konci archu (např. při šířce 40)
mají barvu pozadí okna, aby se od znaků lišila.

Nad archem jsou přírůstky sloupců (`+00`, `+04`, ...) a vlevo kód prvního
znaku řádku archu, vše šestnáctkově (roh nese popisek **Hex**). Přírůstky
sloupců se kreslí jen při jednom úseku s blokem 1 x 1; u bloků a úseků
neplatí stejně pro všechny řádky. Prázdný řádek číslo nemá.

Od zvětšení 2x odděluje znaky tenká mřížka a bloky (viz **Layout**)
silnější čára. Hranici mezi úseky ukazuje vodorovná čára v akcentní barvě
přes celou šířku archu; bublina při najetí na ni v levém sloupci s kódy
řádků ukáže začátek a pravidlo úseku.

Bublina nad znakem ukazuje jeho kód (šestnáctkově a desítkově), adresu
v okně 0D000h a počet buněk obrazovky, které znak právě používají.
Adresa je stejná pro všechny tři roviny; rovinu vybírá mapování PCG.

Stavový řádek dole ukazuje vlevo počty **Defined** (znaky s aspoň jedním
nenulovým bajtem), **Used** (znaky, které používá aspoň jedna buňka
obrazovky s povoleným PCG) a **Changed** (znaky změněné v posledních
snímcích), uprostřed znak pod myší a jeho pozici v archu (v záložce Screen
buňku obrazovky, v záložce Sprites buňku spritu) a vpravo stav **Live**,
**Frozen** nebo **Project**. Zprávy (uložení, kopie do schránky, vytvoření
breakpointu) se na chvíli ukážou místo počtů.

Pravé tlačítko myši nad znakem archu otevře nabídku s položkou **Break on
write to this character** (oddíl **Breakpointy**).


## Lišta

### Řada 1

| Prvek | Funkce |
|---|---|
| **Characters**, **Screen**, **Sprites** | Záložky okna |
| **Write to machine...** | Jen v režimu Project: zapíše znaky projektu, které se liší od stroje, do stroje (volitelně i paletu), viz oddíl **Zápis do stroje** |
| **Freeze** | Zmrazí pohled (všechny záložky): obsah okna se přestane obnovovat a drží poslední stav. Zmrazený pohled má jantarový rámeček kolem archu a mapy a tlačítko nese text **Frozen**. Zkratka **F**. Při zmrazení v režimu Live nejde editovat. V režimu Project je místo něj tlačítko **Back to Live** |
| ikona **Load characters...** | Načte sadu znaků ze souboru (BIN nebo PNG), viz oddíl **Sada znaků** |
| ikona **Save characters...** | Uloží sadu znaků do souboru (BIN nebo PNG) |
| **Open project...** | Otevře soubor projektu a přepne okno do režimu Project, viz oddíl **Projekt** |
| **Save project...** | Uloží data, která okno ukazuje, a sprity do souboru projektu |
| **Export PNG...** | Uloží arch nebo výběr jako obrázek PNG, viz níže |

### Řada 2

Řada 2 se liší podle záložky; tady je záložka Characters v pohledu
**Sheet** (pohled Canvas popisuje oddíl **Editace**, Screen a Sprites mají
vlastní oddíly).

Skupiny prvků se při úzkém okně zalamují na další řádek jako celek.

| Prvek | Funkce |
|---|---|
| **Sheet**, **Canvas** | Přepínač pohledu záložky: arch všech znaků, nebo plátno s výběrem k úpravě (oddíl **Editace**). Pohled se pamatuje |
| **Layout** | Šířka archu ve znacích (**16**, **32**, **40** nebo **Custom** 2 až 128) a úseky s pravidlem bloku, viz oddíl **Rozvržení archu** níže. Na tlačítku je shrnutí, např. `Layout: 32 wide, 2 x 2 rows` nebo `Layout: 32 wide, 3 sections` |
| **Zoom** | **Fit** (největší celé zvětšení, při kterém se arch vejde), **Fit width** (největší celé zvětšení, při kterém se arch vejde na šířku; na výšku se roluje; výchozí volba) nebo 1x až 8x. Zoom je v bodech obrazovky na bod znaku, nezávisle na měřítku UI; větší arch se v okně roluje. **Ctrl + kolečko myši** nad archem zvětší nebo zmenší o 1 (1x až 8x; z voleb Fit a Fit width od skutečného zvětšení, a když je větší než 8x, kolečko nahoru nic nezmění a dolů přejde na 8x) a bod archu pod kurzorem zůstane na místě; kolečko bez Ctrl arch roluje |
| **View** | **Color** (složená barva), nebo jedna rovina: **Blue**, **Red**, **Green** (bod roviny svítí barvou té roviny, paleta se neuplatní) |
| **Palette** | **Machine** = barvy, jaké má znak na obrazovce (paleta stroje, port 0F1h). **Identity** = index i barvou i; hodí se, když program paletu přeprogramoval a znaky v barvách stroje splývají |
| **Highlight: Used** | Ztlumí znaky, které žádná buňka obrazovky nepoužívá. Když obrazovka nepoužívá žádný znak, netlumí se nic |
| **Highlight: Changed** | Jantarový trojúhelník v pravém horním rohu znaku, který se změnil v posledních snímcích |

Když má paleta stroje ve všech osmi položkách stejnou barvu a je zvolená
paleta **Machine**, znaky by splynuly; nad archem se objeví upozornění
s tlačítkem **Use Identity**. Když je vrstva PCG vypnutá (bit 0 portu
0F0h = 0, režim MZ-700), upozornění nad archem to říká; arch se kreslí dál.
Když se data PCG nepodaří přečíst, okno místo archu ukáže upozornění.


## Rozvržení archu

Hry řadí znaky do větších objektů různě a v různých částech sady jinak:
třeba písmo po jednom znaku v kódech 000h až 0FFh a postavy z bloků 2 x 2
od kódu 100h. Arch proto umí znaky skládat do **bloků** a sadu rozdělit na
**úseky** s vlastním pravidlem.

### Pravidlo bloku

Blok má rozměr **W x H** znaků (W 1 až 64, H 1 až 32; W nejvýš šířka
archu) a dva přírůstky kódu: o buňku
doprava (**Step right**) a o buňku dolů (**Step down**), každý 1 až 1023.
Buňka bloku ve sloupci dx a řádku dy nese kód
`základ + dx * Step right + dy * Step down`. Příklady:

| Blok | W x H | Step right | Step down | Kódy v bloku |
|---|---|---|---|---|
| **1 x 1** | 1 x 1 | 1 | 1 | n (znaky po řádcích archu) |
| **2 x 2 rows** | 2 x 2 | 1 | 2 | n, n+1 / n+2, n+3 |
| **2 x 2 columns** | 2 x 2 | 2 | 1 | n, n+2 / n+1, n+3 |
| Custom | 2 x 2 | 16 | 1 | n, n+16 / n+1, n+17 |
| Custom | 3 x 1 | 1 | 1 | n, n+1, n+2 |

Bloky se kladou zleva doprava, kolik se jich vejde na šířku archu (zbylé
sloupce vpravo zůstanou prázdné); řada bloků je vysoká H řádků. Kódy se
procházejí vzestupně: první kód, který ještě není v archu, je základ
dalšího bloku. Do buňky bloku přijde kód jen tehdy, když patří do téhož
úseku a ještě v archu není; jinak zůstane buňka **prázdná** (má barvu
pozadí okna jako prázdná místa na konci archu). Každý znak je tak v archu
právě jednou.

### Úseky

Sada 1024 znaků se dá rozdělit až na **16 úseků**. Úsek začíná kódem
**From** a končí před začátkem dalšího úseku (poslední úsek kódem 3FFh);
první úsek začíná vždy kódem 000h. Každý úsek má vlastní pravidlo bloku
a začíná v archu na novém řádku.

Panel **Layout** (klik na tlačítko Layout):

- **Width** - šířka archu.
- Tabulka **Sections** - řádek na úsek: **From** (začátek úseku
  šestnáctkově), **Block** (**1 x 1**, **2 x 2 rows**, **2 x 2 columns**,
  **Custom**), u **Custom** pole **W**, **H**, **Step right**, **Step down**,
  koš, který úsek odebere (jeho znaky připadnou předchozímu úseku), a na
  konci řádku tlačítko s hůlkou, které navrhne pravidlo z obrazovky (viz
  níže). Začátek, který by nebyl větší než začátek předchozího úseku a menší
  než začátek dalšího, panel nepřijme a pod tabulkou řekne proč.
- **Add section** - přidá úsek u **prvního vybraného znaku** v archu,
  když leží v úseku dál než jeho začátek (vyberte v archu první znak
  budoucího úseku a stiskněte Add section); jinak přidá úsek v polovině
  posledního úseku. Nový úsek převezme pravidlo úseku, který rozdělil.
- **Reset** - jeden úsek s blokem 1 x 1.

Když je blok některého úseku širší než arch, nebo by arch měl víc než
512 řádků, panel to ohlásí červeným textem a arch zůstane v posledním
platném rozvržení.

### Návrh pravidla z obrazovky

Správné pravidlo bloku se z archu hádá špatně, prozradí ho ale obrazovka.
U objektu složeného ze znaků se kód buňky vpravo obvykle liší o stejný
přírůstek a kód buňky dole o jiný. Tlačítko s hůlkou na konci řádku úseku
(bublina **Suggest the block rule from the screen**) projde buňky
obrazovky, které ukazují znaky PCG z kódů toho úseku, a u sousedních buněk
porovná kódy:

- Buňky, jejichž kód je na obrazovce víc než jednou (opakující se dlaždice
  pozadí), se nepočítají.
- **Step right** je nejčastější kladný rozdíl kódu buňky a jejího souseda
  vpravo, **Step down** totéž se sousedem dole. Záporné rozdíly (hranice
  mezi objekty) se nepočítají.
- **W x H** je rozměr nejčastějšího objektu: nejčastější délka řady buněk,
  ve které kód roste právě o nalezený přírůstek, vodorovně a svisle. Řada
  smí přeskakovat jednotlivé buňky (třeba nápis přes bitmapu), vždy ale
  jen jednu buňku za sebou.

Návrh platí jen pro **strukturu**: kódy od nejmenšího po největší kód
buněk, ze kterých přírůstek vyšel. Když úsek začíná dřív, oddělí se část
před strukturou jako samostatný úsek s dosavadním pravidlem; když končí
později, oddělí se stejně část za ní. Struktura tak dostane vlastní úsek
(například písmo 1 x 1 nahoře a pod ním herní plocha jako obrázek). Když
by úseků bylo víc než 16, úsek se nerozdělí, návrh platí pro celý úsek
a zpráva to řekne.

Když se návrh shoduje s předvolbou (**1 x 1**, **2 x 2 rows**, **2 x 2
columns**), úsek se strukturou ji dostane, jinak **Custom** s navrženými
hodnotami. Pod tabulkou se zeleně objeví, co se nastavilo, pro jaký rozsah
kódů a z kolika dvojic buněk návrh vyšel. Když je navržený blok širší než arch, změní se i šířka archu na
nejmenší z 16, 32, 40, která blok pojme, a zpráva to uvede. Návrh vychází z aktuálního snímku obrazovky (při zmrazeném
pohledu ze zmrazeného).

Aby návrh něco našel, musí být na obrazovce vidět objekty toho úseku:
spusťte program do místa, kde je kreslí (případně pohled zmrazte), a pak
stiskněte tlačítko. Když na obrazovce takové buňky nejsou (nebo jsou jen
dlaždice se stejným kódem), panel napíše **Nothing on the screen to learn
from in this section.** a pravidlo nemění. Výsledek je jen návrh: hodnoty
lze dál upravit ručně a jeden objekt na obrazovce nemusí odpovídat všem
znakům úseku.

Protože se počítají jen kódy, které jsou na obrazovce právě jednou, dva
stejné objekty (se stejnými kódy) se nepočítají vůbec. Návrh tak může
napsat **Nothing on the screen to learn from in this section.**, i když
jsou objekty vidět; pak pomůže obrazovka, kde je takový objekt jen jednou.

Příklad: hra, která kreslí herní plochu jako bitmapu z navzájem různých
znaků uložených po sloupcích (kód buňky dole o 1 větší, kód buňky vpravo
o počet znaků na sloupec větší), dostane jeden velký blok o šířce a výšce
herní plochy, s přírůstkem dolů 1 a doprava rovným počtu znaků na sloupec.
Plocha dostane vlastní úsek od svého prvního znaku, takže ji arch ukáže
tak, jak je na obrazovce.

Karta **CHARACTER** ukazuje u znaku jeho úsek, např. `2 of 3, 2 x 2 columns`.

V konfiguraci je rozvržení v sekci `[PCG_EDITOR_UI]`: šířka v
`layout_width` a úseky v `layout_sections` jako text, např.
`000:1x1;100:2x2c;200:c2,2,16,1` (začátek úseku šestnáctkově, `1x1`,
`2x2r`, `2x2c` nebo `c<W>,<H>,<Step right>,<Step down>`). Konfigurace ze
starší verze bez `layout_sections` použije dosavadní volbu seskupení
(`layout_group`) jako jeden úsek.


## Výběr

- Klik na znak vybere jeden znak.
- Tažení myší vybere obdélník **pozic** archu (ne souvislý rozsah kódů).
- Dvojklik na znak přepne na pohled **Canvas** (výběr na plátno).
- Výběr má obrys v akcentní barvě s černou linkou z obou stran.

### Karta SELECTION

Zvětšený náhled výběru (nejvýš 8 x 8 znaků; větší výběr se nekreslí).
U dostatečně velkých znaků je v rohu jejich kód. Pod náhledem:

- **Copy bytes** - zkopíruje do schránky bajty všech znaků výběru, pro
  každý znak jeden řádek ve tvaru `04C: B 00 00 18 ... | R ... | G ...`
  (B, R, G = roviny 1, 2, 3).
- **Show in Memory Browser** - otevře Memory Browser na řádku vybraného
  znaku: při pohledu **Color** a **Blue** v rovině 1 (PCG bank 1), při
  pohledu **Red** v rovině 2 a při **Green** v rovině 3.
- **New sprite from selection** - založí sprite z obdélníku pozic výběru
  (prázdná místa archu = prázdné buňky) a přepne na záložku Sprites. Výběr
  větší než 40 x 25 má tlačítko zakázané.
- **Export...** - export znaků výběru (po řádcích pozic, bez prázdných míst)
  jako zdroj ASM nebo hex, viz oddíl **Export spritu a znaků**. Výběr jen
  z prázdných míst má tlačítko zakázané.

### Karta PALETTE

Osm políček palety (při volbě **Identity** barva i pro index i). Bublina
políčka ukazuje hodnotu položky a RGB. Políčko 0 ukazuje barvu položky 0
palety, kterou stroj barví text s barvou 0; body znaků PCG s indexem 0
jsou přesto průhledné. Karta je jen pro čtení.

### Karta CHARACTER

Údaje o prvním znaku výběru: pole **Character** (šestnáctkově a vedle
desítkově; zápis čísla a Enter vybere zadaný znak a arch se k němu
odroluje), **Address** (adresa v okně 0D000h), **On screen** (počet buněk
obrazovky), **Section** (pořadí úseku a jeho pravidlo bloku) a tabulka
bajtů tří rovin (sloupec **Hex**).


## Klávesy

Platí, když má fokus arch (po kliknutí do archu). Klávesy se při fokusu
okna PCG Editor emulovanému počítači neposílají. Klávesy editace jsou
v oddílu **Editace**, klávesy mapy a náhledu spritu v oddílech jejich
záložek.

| Klávesa | Funkce |
|---|---|
| šipky | Posun výběru o pozici |
| Shift + šipky | Rozšíření výběru na obdélník |
| Home / End | Začátek / konec řádku archu |
| PgUp / PgDn | Posun o výšku viditelné části archu |
| Ctrl+G | Fokus do pole **Character** |
| Ctrl+C | **Copy bytes** a zároveň kopie znaků výběru do schránky okna (vložení Ctrl+V, oddíl **Editace**) |
| Enter | Přepne na pohled **Canvas** (výběr na plátno) |
| F | **Freeze** (zapnout / vypnout zmrazení; v režimu Project nic) |
| Esc | Zavře okno (otevřenou nabídku nebo dialog zavře nejdřív) |
| Ctrl + kolečko myši | Zvětšení archu o 1 nahoru nebo dolů (platí s kurzorem nad archem, i bez fokusu) |


## Export PNG

Tlačítko **Export PNG...** otevře dialog:

| Volba | Význam |
|---|---|
| **What** | **Whole sheet** (celý arch) nebo **Selection** (obdélník výběru) |
| **Scale** | Zvětšení 1x až 8x (bodů obrázku na bod znaku) |
| **Grid** | Čára 1 bod mezi znaky |
| **Transparent background** | Vypnuto (výchozí): průhledné body a prázdná místa jsou v obrázku černé. Zapnuto: zůstanou průhledné |

Obrázek má stejné rozvržení, pohled a paletu jako arch v okně; zvýraznění
a výběr se do něj nekreslí. Tlačítko **Save...** otevře výběr souboru.
Chybu zápisu ohlásí dialog **Export Failed**, úspěch stavový řádek.

Export PNG je obrázek k prohlížení; k uložení sady, kterou jde načíst
zpět, slouží **Save characters...** (oddíl **Sada znaků**).


## Editace

Znaky se upravují ve výběru archu. Úpravy jsou dvojí:

- **geometrické** (kreslení, zrcadla, otočení, posun) pracují s výběrem
  jako s jednou plochou bodů a platí pro výběr **nejvýš 8 x 8 znaků**;
  při větším výběru stavový řádek řekne
  `Select at most 8 x 8 characters to edit them.`;
- **po znacích** (vymazání, inverze, kopie, vložení, prohození) platí pro
  libovolný výběr.

Každá úprava je jeden krok undo (oddíl **Undo**). Prázdná místa archu se
neupravují.

### Pohled Canvas

Přepínač **Sheet | Canvas** na začátku řady 2, dvojklik na znak archu
nebo **Enter** v archu přepne levou část okna na **plátno**: výběr archu
nakreslený velkými body na černém podkladu, znaky ve stejném rozmístění
jako v archu. Body s indexem 0 jsou průhledné (černé), prázdná místa archu
mají barvu karty. Tenká mřížka dělí body (od 6 bodů obrazovky na bod,
volba **Grid**), silnější čára znaky; u dost velkých znaků je v levém
horním rohu jejich kód. Obrys ukazuje bod pod myší a stavový řádek uprostřed
jeho souřadnice, kód znaku a index (`x 12  y 5  0x04D  index 6`). Plátno
kreslí indexy v barvách podle volby **Palette**, jako arch v pohledu
**Color**; edituje vždy index (všechny tři roviny najednou).

Pravý sloupec ukazuje v pohledu Canvas karty **COLORS** (barvy A a B),
**CHARACTERS** (zmenšený arch; klik vybere znak, Shift + klik rozšíří
výběr) a **CHARACTER**.

Řada 2 v pohledu Canvas:

| Prvek | Funkce |
|---|---|
| **Sheet**, **Canvas** | Přepínač pohledu |
| nástroje | **Tužka** (B), **guma** (E), **výplň** (G), **obdélník** (U), **čára** (L), **kapátko** (I) |
| zrcadla, otočení | **Flip horizontally** (H), **Flip vertically** (V), **Rotate clockwise** (R; jen čtvercový výběr) |
| posun | Posun obsahu plátna o bod vlevo, vpravo, nahoru, dolů (Ctrl + šipky); bod, který vypadne, vstoupí z druhé strany |
| inverze | Nabídka se třemi rovinami (**Blue**, **Red**, **Green**) a tlačítkem **Invert**: obrátí bity zvolených rovin všech znaků výběru. Volba rovin se pamatuje pro Ctrl+I |
| vymazání | Vynuluje všechny tři roviny znaků výběru (Delete) |
| prohození | Prohodí bajty dvou znaků výběru (jen výběr se dvěma znaky); odkazy na znaky ve VRAM se nemění |
| kopie, vložení | Kopie znaků výběru do schránky okna (Ctrl+C) a vložení (Ctrl+V), viz níže |
| **Undo**, **Redo** | Krok zpět a znovu; bublina řekne, co se vrátí |
| **Zoom** | **Fit** (největší celý počet bodů obrazovky na bod, při kterém se plátno vejde, nejvýš 64) nebo pevně 4 až 48 px na bod (při měřítku UI 100 %; s měřítkem se násobí); **Ctrl + kolečko** nad plátnem mění volbu o 1 |
| **Grid** | Mřížka mezi body |
| **Palette** | Stejná volba jako v pohledu Sheet |

Když výběr nemá žádný znak nebo je větší než 8 x 8, ukáže levá část místo
plátna vysvětlení a nástroje plátna jsou zakázané.

### Myš na plátně

- **Levé tlačítko** kreslí **barvou A**, **pravé** **barvou B**; guma
  vždy indexem 0.
- **Tužka** a **guma** kreslí tahem: body mezi dvěma polohami myši se
  doplní čarou, takže rychlý tah nemá mezery. Celý tah je jeden krok undo.
- **Výplň** vyplní souvislou oblast bodů se stejným indexem (sousedé
  vlevo, vpravo, nahoře, dole); přes prázdná místa archu nepřechází.
- **Obdélník** a **čára** se táhnou od bodu stisku; během tažení ukazuje
  plátno poloprůhledný náhled a do znaků se zapíší až po puštění tlačítka.
  Obdélník s **Shift** při puštění je plný. **Esc** během tažení náhled
  zruší (okno se nezavře).
- **Kapátko** vezme index bodu do barvy A (levé tlačítko) nebo B (pravé).
  **Ctrl + klik** s jiným nástrojem funguje jako kapátko.

### Barvy A a B

Karta **COLORS** ukazuje osm políček indexů 0 až 7 v barvách podle volby
palety; index 0 (průhledný) je šachovnice. Levý klik na políčko nastaví
barvu A (obrys v akcentní barvě), pravý barvu B; popisky pod políčky
a nadpis karty (`A 7  B 0`) ukazují, který index je A a který B. Bublina
políčka řekne, kterou barvu stroje index dostane.

### Schránka okna

**Ctrl+C** (nebo ikona kopie) uloží do schránky okna obdélník výběru
archu se znaky a zároveň dá do systémové schránky text **Copy bytes**.
**Ctrl+V** (nebo ikona vložení) vloží znaky ze schránky okna od levého
horního rohu výběru ve stejném tvaru a vybere vložený obdélník. Pozice
schránky, které byly prázdným místem archu, a cílová prázdná místa se
přeskočí. Když by tvar přesáhl okraj archu, nevloží se nic a stavový řádek
to řekne. Schránka okna je jedna pro režim Live i Project (lze tak
přenést znaky z projektu do stroje a naopak), nejvýš 1024 pozic,
a neukládá se.

### Klávesy editace

Platí, když má fokus okno PCG Editor, žádné pole se neupravuje, není
otevřená nabídka a neprobíhá tah na plátně. Při zakázané editaci (oddíl
**Zápis do stroje**) platí jen šipky a Ctrl+C.

| Klávesa | Funkce | Pohled |
|---|---|---|
| Ctrl+Z | Undo | oba |
| Ctrl+Y, Ctrl+Shift+Z | Redo | oba |
| Ctrl+C | Copy bytes a kopie znaků do schránky okna (v pohledu Sheet při fokusu archu) | oba |
| Ctrl+V | Vložení znaků od levého horního rohu výběru | oba |
| Delete | Vymazání znaků výběru | oba |
| Ctrl+I | Inverze rovin zvolených naposledy v nabídce inverze (výchozí všechny tři) | oba |
| H, V, R | Zrcadlo vodorovně, svisle, otočení (výběr do 8 x 8) | oba |
| Enter | Přepnout na Canvas | Sheet |
| B, E, G, U, L, I | Nástroj | Canvas |
| X | Prohodit barvy A a B | Canvas |
| 0 až 7 (i na numerické klávesnici) | Barva A; se Shift barva B | Canvas |
| šipky, Shift + šipky | Posun a rozšíření výběru jako v archu | Canvas |
| Ctrl + šipky | Posun obsahu plátna o bod | Canvas |
| Esc | Při tažení obdélníku nebo čáry zruší náhled, jinak zavře okno | oba |

Číslice v horní řadě klávesnice nemusí na každém rozložení klávesnice dávat
číslice bez Shift (např. na české); pak lze použít numerickou klávesnici.


## Zápis do stroje

V režimu **Live** jde každá úprava hned do stroje: všechny změněné znaky
(všechny tři roviny) jedním zásahem debuggeru mezi dvěma instrukcemi, takže
program nikdy neuvidí znak napůl zapsaný. V pauze se zapíše ihned, za běhu
emulace na konci snímku; tah tužkou se zapisuje průběžně, jednou za snímek
okna. Po zápisu se obraz emulátoru překreslí, změna je tedy vidět hned, i když
program sám nic nekreslí. Zápis jde jako zápis debuggeru (stejně jako
v Memory Browseru): breakpointy zápisu nespouští a zapisuje se do RAM Write
Logu.

Program ve stroji může upravený znak kdykoli přepsat; to okno nehlídá
(značka **Changed** ho ukáže).

Editace je **zakázaná**, když okno nemá platná data PCG a v režimu Live při
**Freeze**: zmrazený pohled neukazuje stroj, do kterého by se psalo.
Nástroje jsou pak zakázané s bublinou `Unfreeze the view to edit.`
a klávesy editace nic nedělají. Když zápis do stroje selže, stavový řádek
ukáže `Writing to the machine failed.` a krok undo nevznikne. Selže-li zápis
uprostřed tahu tužkou, tah skončí a krok undo nese jen to, co se do stroje
stihlo zapsat.

V režimu **Project** (oddíl **Projekt**) se edituje projekt, ne stroj.
Do stroje ho zapíše tlačítko **Write to machine...** v řadě 1 (vlevo od
**Back to Live**): dialog řekne, kolik znaků projektu se od stroje liší,
a nabídne volbu **Also write the palette (port 0xF1)** (výchozí vypnuto).
**Write** zapíše odlišné znaky a podle volby osm položek palety projektu.
Zápis je jeden krok undo v historii režimu Live (s paletou, když se
zapsala), takže ho po **Back to Live** vrátí Ctrl+Z. Obrazovku (VRAM)
ani port 0F0h Write to machine nezapisuje.


## Undo

Režim Live a režim Project mají každý vlastní historii kroků. Krok je jedna
úprava (celý tah tužkou, jedna výplň, jedno vložení, jedno načtení sady,
jeden Write to machine). Historie drží jen změněné znaky, nejvýš asi 8 MB
na režim; nejstarší kroky pak vypadnou.

- **Ctrl+Z** / ikona **Undo** vrátí krok, **Ctrl+Y**, **Ctrl+Shift+Z**
  / ikona **Redo** ho zopakuje. Nová úprava zahodí kroky, které šlo
  zopakovat.
- V režimu Live se krok vrací zápisem do stroje. Když program některý znak
  kroku mezitím změnil, krok se provede i tak a stavový řádek varuje, kolik
  znaků to bylo. Když se při vracení kroku Write to machine s paletou
  zapíšou znaky a paleta ne, krok se počítá za provedený (znaky ve stroji
  jsou vrácené) a stavový řádek hlásí chybu.
- Historie Live přežije zavření okna; historie projektu se vymaže při Open
  project... a Back to Live. Do souborů se historie neukládá.


## Sada znaků

Tlačítka **Load characters...** a **Save characters...** (ikony v řadě 1
vlevo od **Open project...**) načtou nebo uloží znaky v jednom ze tří
formátů, které popisuje [pcg_charset.md](formats/pcg_charset.md):

| Formát | Obsah |
|---|---|
| **Binary by planes** | Tři bloky: modrá, červená, zelená rovina zvolených znaků (celá sada 3 x 2000h bajtů) |
| **Binary by characters (24 bytes each)** | Pro každý znak 8 bajtů modré, 8 červené a 8 zelené roviny |
| **PNG sheet (32 x 32 characters)** | Obrázek 256 bodů široký, znak c na pozici (c mod 32, c div 32), index 0 průhledný |

**Save characters...** otevře dialog **Save Characters**: **Format**, u BIN
**From** (první znak, šestnáctkově) a **Count** (počet znaků), u PNG
**Palette** (Machine nebo Identity; výchozí volba okna). Uloží se data, která
okno ukazuje (v režimu Project projekt). Když by se z obrázku nedalo poznat,
který index bod má (dva indexy mají stejnou barvu nebo index má černou
barvu), dialog varuje a doporučí paletu Identity. **Save...** otevře výběr
souboru.

**Load characters...** otevře výběr souboru (nejvýš 4 MB) a pak dialog
**Load Characters** se jménem a velikostí souboru. PNG se pozná podle
obsahu souboru; u BIN se volí **Format** (výchozí Binary by planes; okno ho
podle přípony neodhaduje) a **From** (kam se první znak souboru načte),
počet znaků je délka / 24. U PNG se volí **Palette**, podle které se barvy
bodů převedou zpět na indexy. **Load** načte znaky do aktivního režimu
(Live = stroj, Project = projekt) jako jeden krok undo; zapíší se jen
znaky, které se změnily. Při zakázané editaci (Freeze) načtení nejde.

Soubor, který se načíst nedá, odmítne dialog **Load Failed** s důvodem:
délka BIN není násobek 24 nebo je větší než celá sada, znaky by přesáhly
kód 3FFh, obrázek nemá šířku 256 a výšku 8 až 256 bodů po 8, bod je
poloprůhledný, barva bodu nepatří žádnému indexu, nebo patří dvěma (dialog
řekne souřadnice bodu, barvu a indexy). Znaky se pak nezmění.


## Záložka Screen

Mapa ukazuje obrazovku 40 x 25 buněk tak, jak ji skládá stroj: text ze
znakového generátoru (CG-ROM) s barvami z atributu, přes něj nebo pod ním
znaky PCG podle priority (bit 1 portu 0F0h) a výslednou barvu bodu podle
palety (port 0F1h). Počítá se jen prvních 1000 buněk VRAM.

Mapa se skládá ze **snímku stavu v jednom okamžiku**, ne z obrazu na
monitoru. Rastrové efekty (změna palety nebo portu 0F0h uprostřed snímku)
mapa neukáže; obraz emulátoru je může mít jiný.

### Řada 2

| Prvek | Funkce |
|---|---|
| **Zoom** | **Fit** (výchozí), **Fit width** nebo 1x až 8x; body jsou čtvercové (celé násobky). **Ctrl + kolečko myši** nad mapou zvětší nebo zmenší o 1 jako u archu; zvětšení archu se nemění |
| **Layers** | **All** = obraz stroje; **PCG** = jen znaky PCG v buňkách s povoleným PCG (index 0 a buňky bez PCG jsou černé), bez ohledu na bit 0 portu 0F0h; **Text** = jen text (popředí a pozadí z atributu) |
| **Palette** | Stejná volba jako v záložce Characters (**Machine** / **Identity**) |
| **Show: Grid** | Tenké čáry mezi buňkami (od zvětšení 2x) |
| **Show: PCG cells** | Ztlumí buňky bez povoleného PCG |
| **Grab from screen** | Založí sprite z obdélníku vybraných buněk (oddíl **Záložka Sprites**) |

Nad mapou jsou čísla sloupců buněk po 5 (0, 5, ..., 35), vlevo čísla řádků
po 5 (0 až 20). Buňky s povoleným PCG, jejichž znak je vybraný v archu, mají
jantarový obrys (výskyty znaku na obrazovce).

Pruhy upozornění jsou jako u archu: vypnutá vrstva PCG a paleta jedné barvy
(ve všech vrstvách, protože paleta barví i text). V režimu Project bez
obrazovky ukáže pruh **The project has no screen.** a mapa je prázdná.

### Výběr buněk a klávesy

Klik vybere buňku, tažení obdélník buněk. Klik na buňku s povoleným PCG
vybere její znak i v archu (a karta CHARACTER ho ukáže); klik na buňku bez
PCG výběr archu nemění. Bublina nad buňkou ukazuje souřadnice a index,
kód textu a atribut a kód PCG (nebo **PCG off**). Pravé tlačítko myši nad
buňkou otevře nabídku s breakpointy (oddíl **Breakpointy**).

Při fokusu mapy: šipky posouvají aktivní buňku, Shift + šipky rozšiřují
obdélník, **F** zmrazí pohled, Esc zavře okno.

### Pravý sloupec

- Karta **CELL** (v nadpisu `x 17  y 12`) pro aktivní buňku: **Index**,
  **Address** (0D000h + index), **Text** (kód a sada CG-ROM), **Colors**
  (popředí a pozadí), **PCG** (kód nebo **Off**) a **Priority** (**Text over
  PCG**, **PCG over text** nebo **PCG layer off** podle portu 0F0h).
- Karta **CHARACTERS**: zmenšený arch (zvětšení 1x). Klik vybere znak, tažení
  znaku ho pustí na buňku náhledu spritu, pravé tlačítko otevře nabídku
  s breakpointem.
- Karta **CHARACTER** jako v záložce Characters.


## Záložka Sprites

**Sprite** je pojmenovaný obdélník W x H buněk (1 až 40 x 1 až 25), každá
buňka nese kód znaku PCG nebo je prázdná. Sprite drží jen **kódy**: kresba
se bere z dat, která okno právě ukazuje (živý stroj, zmrazený pohled nebo
projekt). Sprity žijí jen v okně: bez uložení projektu se při ukončení
emulátoru ztratí. Spritů může být nejvýš 256, jméno má 1 až 31 bajtů
a v seznamu je jedinečné (při shodě se doplní `_2`, `_3`, ...).

Sprite vznikne třemi způsoby (vždy přibude na konec seznamu, stane se
aktivním a okno přepne na Sprites):

1. **Grab from screen** v záložce Screen: z vybraných buněk mapy; buňka
   s povoleným PCG dá svůj kód, buňka bez PCG je prázdná.
2. **New sprite from selection** v kartě SELECTION záložky Characters:
   z obdélníku pozic výběru archu; prázdná místa archu jsou prázdné buňky.
3. Tlačítko **+** pod seznamem: dialog **New Sprite** se jménem a rozměrem
   (**Width**, **Height**); sprite je prázdný.

### Seznam

Vlevo je seznam spritů s náhledem, jménem a rozměrem. Klik vybere aktivní
sprite, dvojklik ho přejmenuje v řádku. Pravé tlačítko nad řádkem nabízí
**Rename**, **Duplicate** (kopie se jménem `<jméno>_copy` hned za
původním), **Delete** (s potvrzením), **Move up** a **Move down**. Tytéž
akce mají tlačítka s ikonou pod seznamem.

### Náhled a ruční skládání

Uprostřed jsou pole **Name** a **Size** (W x H; zmenšení odebere buňky
vpravo a dole) a náhled aktivního spritu. Zvětšení **Zoom** (Fit, Fit
width, 1x až 8x, Ctrl + kolečko), mřížka mezi buňkami od 2x, prázdné buňky
mají barvu pozadí okna a u buněk aspoň 48 bodů širokých je v rohu kód
znaku. Řada 2 lišty má **Zoom**, **View** a **Palette** (pohled a paleta
jsou společné s archem).

- Klik na buňku ji udělá aktivní (kurzor buňky); buňka s kódem zároveň
  vybere svůj znak v archu.
- **Put character** (při fokusu náhledu Enter) vloží do aktivní buňky
  aktivní znak archu.
- **Clear cell** (klávesa Delete) buňku vyprázdní.
- Znak lze do buňky **přetáhnout** myší z karty CHARACTERS vpravo.
- Šipky posouvají aktivní buňku.

Vpravo jsou karty **SPRITE** (jméno, rozměr, počet různých znaků, tlačítko
**Export...**), **CHARACTERS** a **CHARACTER**.


## Export spritu a znaků

Tlačítko **Export...** v kartě SPRITE (aktivní sprite) nebo v kartě
SELECTION (znaky výběru archu) otevře dialog **Export**:

| Volba | Význam |
|---|---|
| **Source** | Co se exportuje (sprite a jeho rozměr, nebo počet znaků výběru) |
| **Format** | **ASM by character**, **ASM by plane**, **Hex (24 bytes per character)**, u spritu i **PNG image** |
| **Label** | Návěští ASM (výchozí jméno spritu, u výběru `pcg_selection`). Znaky mimo `A-Z a-z 0-9 _` se nahradí `_`, jméno nezačínající písmenem dostane předponu `pcg_`, nejvýš 31 znaků; výsledné návěští ukazuje nápověda pod polem |
| **Include cell map** | Jen ASM spritu: před daty i mapa buněk (výchozí zapnuto) |
| **Scale**, **Grid**, **Transparent background** | Jen PNG: jako u exportu archu |

Tlačítka: **Cancel**, **Copy** (text do schránky; u PNG zakázané) a
**Save...** (výběr souboru; přípona `.asm`, `.txt` nebo `.png` podle
formátu). Data se berou z toho, co okno právě ukazuje. U spritu se
exportují jeho různé znaky v pořadí prvního výskytu po řádcích, u výběru
znaky po řádcích pozic bez prázdných míst.

Zápis čísel je šestnáctkový s příponou `h` a s nulou na začátku, když by
číslo začínalo písmenem (`9Fh`, `0A0h`, `0FFFFh`). Bajty každé roviny jdou
od horního řádku znaku, bit 7 je levý bod; roviny v pořadí 1 (modrá),
2 (červená), 3 (zelená). Výstup ASM (direktivy `DB` a `DW`) je určený pro
pasmo a podobné assemblery; překlad konkrétním assemblerem ověřený není.

**ASM by character** (sprite `hero` s jedním znakem, bez mapy):

```
; PCG characters for Sharp MZ-1500, exported by PCG Editor
; 1 character, 24 bytes each: plane 1 (blue), plane 2 (red), plane 3 (green),
; 8 bytes per plane from the top row, bit 7 = left dot

hero_chars:
; 04Ch
        DB      00h,00h,18h,18h,00h,00h,00h,00h ; blue
        DB      3Ch,7Eh,0FFh,0FFh,0FFh,0FFh,0DBh,91h ; red
        DB      00h,00h,24h,24h,00h,00h,00h,00h ; green
```

**ASM by plane** se stejným znakem má místo bloku `hero_chars` tři bloky
`hero_blue`, `hero_red`, `hero_green` s jedním řádkem `DB` na znak. Mapa
buněk spritu 2 x 2 (prázdná buňka `0FFFFh`):

```
hero_map:                       ; 2 x 2 cells, row by row, 0FFFFh = empty cell
        DW      004Ch,004Dh
        DW      006Ch,0FFFFh
```

**Hex (24 bytes per character)**: řádek na znak, kód a 48 hex číslic
v pořadí modrá, červená, zelená:

```
04C: 00001818000000003C7EFFFFFFFFDB910000242400000000
```

Řádky pro příkaz `FONT$` BASICu MZ-1500 export nenabízí: pořadí rovin
v řetězci `FONT$` zatím není ověřené.


## Projekt

**Save project...** uloží do souboru projektu (přípona `.mzpcg`, obsah
JSON) data, která okno právě ukazuje: tři roviny PCG, paletu (port 0F1h),
port 0F0h a VRAM 0D000h až 0DFFFh (obrazovku), dále rozvržení archu (šířku
a úseky) a všechny sprity. Formát popisuje [pcg_project.md](formats/pcg_project.md).

**Open project...** soubor projektu otevře. Když jsou v okně sprity
s neuloženou změnou nebo upravené znaky projektu, okno se nejdřív zeptá,
zda je nahradit. Po otevření:

- sprity jsou z projektu (aktivní první) a rozvržení archu z projektu;
- okno je v **režimu Project**: arch, mapa, sprity i export kreslí data
  projektu místo stroje (tabulku barev displeje a CG-ROM bere ze stroje);
  nad obsahem je pruh **Showing the project ..., not the machine.**
  s tlačítkem **Back to Live** a stavový řádek vpravo ukazuje **Project**;
- zmrazení v režimu Project nejde;
- editace (oddíl **Editace**) i načtení sady znaků mění znaky projektu, ne
  stroj; do stroje je zapíše **Write to machine...** (oddíl **Zápis do
  stroje**); Save project... uloží i upravené znaky;
- do konfigurace (.ini) se v režimu Project ukládá rozvržení archu, které
  okno mělo před otevřením projektu, ne rozvržení projektu.

**Back to Live** (v pruhu nebo v liště místo Freeze) vrátí okno ke stroji;
sprity zůstanou a arch dostane zpět rozvržení, které měl před otevřením
projektu (změny rozvržení v režimu Project se zahodí; chcete-li je
zachovat, uložte projekt). Když má projekt neuložené upravené znaky, okno
se nejdřív zeptá, zda je zahodit (**Discard**). Přepnutí režimu nevyvolá
značky změněných znaků (počet Changed začne od nuly).

Soubor, který není projekt, je poškozený nebo je z novější verze
emulátoru, okno odmítne s vysvětlením v dialogu a nic nezmění; větší
soubor než 4 MB nečte. Neplatné rozvržení archu v jinak dobrém projektu se
vynechá a stavový řádek to řekne.


## Breakpointy

Pravé tlačítko myši nabídne breakpoint na zápis procesoru:

| Kde | Položka | Co breakpoint chytí |
|---|---|---|
| arch, karta CHARACTERS | **Break on write to this character** | zápis do kteréhokoli z 24 bajtů znaku (8 adres 0D000h + 8 * kód až + 7), když je v okně 0D000h až 0EFFFh namapovaná kterákoli rovina PCG |
| mapa | **Break on write to this cell** | zápis do kódu PCG buňky (0D400h + index) i do bajtu s bity 9 a 8 kódu a povolením PCG (0DC00h + index), když je na 0D000h VRAM |
| mapa, buňka s PCG | **Break on write to its character** | jako u znaku, pro znak buňky |

Tři roviny PCG mají stejné adresy a rovinu vybírá port 0E5h; breakpoint
proto chytí zápis do kterékoli roviny a jednu rovinu zvlášť vybrat nejde.
Breakpoint vznikne v debuggeru jako běžný breakpoint zápisu do paměti (je
vidět v okně Breakpoints, okno se samo neotevře); stavový řádek ohlásí jeho
číslo. Když už stejný breakpoint zápisu (stejná adresa, konec rozsahu nebo
maska a zóna) existuje, druhý nevznikne a stavový řádek řekne číslo
existujícího, i když je vypnutý. Jako každý breakpoint zápisu zpomalí emulaci, dokud existuje.
Zápisy z debuggeru (Memory Browser, MCP, editace v tomto okně) ho nespouštějí. Breakpoint se
týká stroje i tehdy, když okno ukazuje projekt.


## Nástroje MCP

Arch znaků jako PNG, bajty a body znaků, mapu obrazovky a návrh pravidla
bloku dávají i nástroje MCP `emu_pcg_*` pro AI klienty; skládají obraz
stejným pravidlem jako toto okno a okno k tomu otevřené být nemusí. Znaky
umí do stroje zapsat `emu_pcg_chars_write`. Samotné okno jde ovládat
nástroji `emu_pcg_window_get`, `emu_pcg_window_set` a `emu_pcg_window_action`
(záložky, výběr, rozvržení, sprity, projekt, export do souboru, undo); akce
jdou stejnou cestou jako tlačítka okna a fungují jen v emulátoru s oknem.
Popis je v [přehledu nástrojů MCP](../mcp-server/tools-overview.md), oddíl
**Nástroje PCG MZ-1500**.

## Vztah k ostatním oknům

| Co potřebujete | Kde to najdete |
|---|---|
| Přehled všech znaků PCG v barvách | **PCG Editor** (toto okno) |
| Kreslení a úpravy znaků | **PCG Editor**, pohled **Canvas** |
| Surové bajty rovin, úprava bajtů | **Memory Browser**, regiony PCG bank 1 až 3 (pravé tlačítko -> **Show in PCG Editor** skočí na znak) |
| Mapování PCG do adres CPU, paleta, režim PCG | **GDG State** |
| Znaky CG-ROM, ze kterých se kreslí text | **Character Generator**, viz [character-generator.md](character-generator.md) |
