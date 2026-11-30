# PCG Editor - prohlížeč znaků PCG (MZ-1500)

Okno **PCG Editor** ukazuje všech **1024 uživatelských znaků PCG**
(Programmable Character Generator) MZ-1500 najednou, v barvách, jaké mají
na obrazovce. Hry na MZ-1500 skládají ze znaků PCG většinu grafiky; v okně
je vidět, které znaky program definoval, které právě používá a které se
mění.

Každý znak má 8 x 8 bodů ve třech rovinách: rovina 1 je modrá složka,
rovina 2 červená a rovina 3 zelená. Tři bity bodu dávají **index barvy 0
až 7**, který se paletou (port 0F1h) převede na jednu z 8 barev. **Index 0
je průhledný**: na obrazovce je pod ním vidět text.

Okno je zatím jen **pro čtení** (záložka **Characters**). Záložky
**Screen** a **Sprites** jsou připravené pro další verze a teď jsou
zakázané.

Okno je dostupné **jen na MZ-1500**.


## Otevření

- Menu **Debugger -> Chips -> PCG Editor**.
- Klávesová zkratka **Alt+Shift+X**.
- Z Memory Browseru: v regionu **PCG bank 1**, **2** nebo **3** pravé
  tlačítko myši nad bajtem -> **Show in PCG Editor**. Okno se otevře
  a vybere znak, do kterého bajt patří.

Poloha a velikost okna a volby lišty (rozvržení archu včetně úseků, zoom,
pohled, paleta, zvýraznění) se pamatují mezi spuštěními emulátoru (sekce
`[PCG_EDITOR_UI]` konfigurace). Zmrazení se nepamatuje.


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
snímcích), uprostřed znak pod myší a jeho pozici v archu a vpravo stav
**Live** nebo **Frozen**.


## Lišta

### Řada 1

| Prvek | Funkce |
|---|---|
| **Characters** | Záložka prohlížeče znaků |
| **Screen**, **Sprites** | Připravené záložky, zatím zakázané |
| **Freeze** | Zmrazí pohled: obsah okna se přestane obnovovat a drží poslední stav. Zmrazený pohled má jantarový rámeček kolem archu a tlačítko nese text **Frozen**. Zkratka **F** |
| **Export PNG...** | Uloží arch nebo výběr jako obrázek PNG, viz níže |

### Řada 2

Skupiny prvků se při úzkém okně zalamují na další řádek jako celek.

| Prvek | Funkce |
|---|---|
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
okna PCG Editor emulovanému počítači neposílají.

| Klávesa | Funkce |
|---|---|
| šipky | Posun výběru o pozici |
| Shift + šipky | Rozšíření výběru na obdélník |
| Home / End | Začátek / konec řádku archu |
| PgUp / PgDn | Posun o výšku viditelné části archu |
| Ctrl+G | Fokus do pole **Character** |
| Ctrl+C | **Copy bytes** |
| F | **Freeze** (zapnout / vypnout zmrazení) |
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


## Vztah k ostatním oknům

| Co potřebujete | Kde to najdete |
|---|---|
| Přehled všech znaků PCG v barvách | **PCG Editor** (toto okno) |
| Surové bajty rovin, úprava bajtů | **Memory Browser**, regiony PCG bank 1 až 3 |
| Úprava jednoho znaku v jedné rovině | Memory Browser -> pravé tlačítko -> **Edit glyph (single plane)...** |
| Mapování PCG do adres CPU, paleta, režim PCG | **GDG State** |
