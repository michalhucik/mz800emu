# VRAM Viewer - prohlížeč grafické paměti MZ-800

Okno **VRAM Viewer** ukazuje obsah grafické paměti (VRAM) počítače
**MZ-800** jako obraz: tak, jak ji ukazuje stroj, v jiném režimu
zobrazení, oba rámce najednou, jednotlivé roviny, nebo surové bajty
roviny. U každého bodu řekne, ze kterých bajtů a bitů vznikl a na jaké
adrese je CPU najde.

Prohlížení stroj **nemění**. Změna režimu, palety, scrollu nebo rovin
v okně platí jen pro pohled. Do stroje zapisují jen tři věci: tlačítko
**Write** v pruhu palety (paleta a border), **Load** na liště (roviny
ze souboru) a **Write to machine...** u otevřeného obrázku.

Okno umí i **kreslit**, ale jen do obrázku: do kopie toho, co stroj
ukazuje, nebo do obrázku ze souboru `.mzvram` či PNG, viz
[Obrázek a kreslení](#obrázek-a-kreslení).

Okno je v emulátoru MZ-800. Znaky a PCG ukazují okna
[Character Generator](character-generator.md) a
[PCG Editor](pcg-editor.md).

## Otevření

- Menu **Debugger -> Chips -> VRAM Viewer**.
- Klávesová zkratka **Alt+Shift+K**.

## Pohledy

| Pohled | Co ukazuje |
|--------|------------|
| **Screen** | Celou plochu 320x200 nebo 640x200 v barvách palety, s HW scrollem |
| **Frames A, B** | Rámec A nahoře a rámec B dole (režimy DMD 00h, 01h, 04h a 05h) |
| **Planes** | Roviny I a II nahoře, III a IV dole, černobíle; bit 1 je bílý |
| **Raw** | Celou jednu rovinu (8 KB) se zvolenou šířkou řádku, i bajty za koncem obrazu |

Screen a Frames kreslí celou VRAM najednou podle **současných**
registrů. Efekty, které program dělá změnou registrů uprostřed obrazu
(víc barev, dělená obrazovka, border), v okně nejsou; ukáže je obraz
emulátoru.

V režimu MZ-700 (DMD 08h) kreslí Screen text ze znaků a atributů ve
VRAM. V nedokumentovaných režimech 0Ch až 0Fh kreslí stroj buňky jinak,
okno ukáže jen znaky a upozorní na to.

## Lišta

| Prvek | Význam |
|-------|--------|
| **Follow machine** | Jen Screen a Frames. Zapnuto = režim, paleta, scroll a roviny podle stroje. Vypnutí podrží současný režim, i když ho program změní; zapnutí zruší všechna vlastní nastavení |
| **Load**, **Save** (ikony) | Otevření obrázku nebo načtení rovin do stroje; uložení obrazu nebo rovin, viz [Soubory](#soubory) |
| **Edit** (ikona tužky) | Otevře kopii zobrazeného obrazu jako obrázek a začne kreslit, viz [Obrázek a kreslení](#obrázek-a-kreslení). Jen grafické režimy |
| **Events** (ikona seznamu) | Otevře okno [Events](event-viewer.md): na kterém řádku rastru program zapsal paletu, režim, border a scroll |
| **Freeze** (`F`) | Zmrazí pohled, emulace běží dál. Obraz má jantarový rámeček |
| **Mode** | Režim stroje, nebo jeden z režimů DMD 0x00 až 0x08 |
| **Palette** | Paleta pohledu, viz [Paleta](#paleta) |
| **Scroll** | HW scroll podle stroje, nebo vypnutý (VRAM od offsetu 0) |
| **Planes** | Roviny, ze kterých se obraz skládá; vypnutá rovina se čte jako 0. Roviny, které režim nepoužívá, jsou ztlumené |
| **Plane**, **Bytes per row** | Jen Raw: rovina a šířka řádku 8 až 128 bajtů |
| **Zoom** | Fit = největší celé zvětšení, se kterým se obraz vejde (u obrazu šířky 320 bodů i 1,5x, 2,5x...), nebo 1x až 8x. Nevejde-li se obraz ani při 1x, ukáže ho Fit v poloviční velikosti (0,5x) nebo ještě menší |
| **Grid** | Mřížka 8 x 8 bodů, nebo i jednotlivé body (od velikosti bodu 4 body obrazovky) |

Režim, volba palety, scroll a roviny se neukládají, okno se vždy otevře
podle stroje. Pohled, zvětšení, mřížka, volby Raw a barvy vlastní palety
se pamatují.

Jantarové čáry přes obraz jsou hranice okna HW scrollu (SSA a SEA).

Při pauze emulace ukazuje **zelená čára** s kolečkem v pohledu Screen, kde
stroj právě kreslí. Řádek **Beam** v kartě Machine state uvádí totéž místo
čísly: řádek 0 až 199 a bod 0 až 639 obrazu 640x200. Je-li paprsek
v borderu nebo zatemnění, čára chybí a řádek říká **outside the picture**.

## Paleta

Pole **Palette** na liště volí, jakými barvami se kreslí pohledy Screen
a Frames:

| Volba | Barvy |
|-------|-------|
| **as the machine** | Registry PLT0 až PLT3 a PALGRP stroje |
| **Custom** | Vlastní paleta okna |
| **Identity** | Barva IGRB = kód bodu; ukáže obsah VRAM nezávisle na paletě |
| **BASIC** | Výchozí paleta BASICu 1Z-016: 0, 1, 2, 15 u čtyř barev, 0 a 15 u dvou barev, u 16 barev barva = kód |
| **Gray by code** | Stupně šedi od černé (kód 0) po bílou (nejvyšší kód) |

Pruh pod obrazem ukazuje položky palety. Vedle políčka je nahoře kód
bodu, kterému položka dává barvu, a dole barva IGRB. Položky, které
režim nepoužívá, jsou ztlumené: v režimech se dvěma barvami platí PLT0
a PLT1 (v režimu 07h PLT0 a PLT3).

- **Klik na políčko** otevře výběr z 16 barev. Teprve volba barvy přepne
  na paletu Custom; ta začne z barev, které byly vidět, a nahradí dřívější
  vlastní paletu. `Esc` výběr zavře beze změny.
- **PALGRP** - čtyři kódy režimu 320x200 se 16 barvami, které jdou přes
  PLT0 až PLT3. Barvou ostatních kódů je jejich číslo.
- **Border** - barva okraje obrazu. Pohled ho nekreslí, zvolená barva se
  uplatní až tlačítkem Write.
- **Read** - převezme paletu stroje do palety Custom.
- **Write** - zapíše do stroje hodnoty označené **jantarovou tečkou**, tedy
  ty, které se od stroje liší. Jdou na porty 0F0h a 06CFh stejně, jako
  by je zapsal program: zachytí je záznam událostí i breakpointy na změnu
  palety a borderu a běžící program je může hned přepsat. Zápis nejde
  vrátit. Zapsat jde i paletu Identity nebo BASIC, stupně šedi ne.

Rozdíly, Read i Write pracují se současným stavem stroje, i když je
pohled zmrazený.

Je-li stroj v režimu MZ-700, paletu zapsat nejde: návrat z tohoto režimu
registry palety přepíše. Border zapsat jde. Stroj
v minulosti historie kroku zpět zápis odmítne, stejně jako záznam vstupů
v pauze uprostřed snímku; důvod řekne stavový řádek.

## Bod

Karta **Pixel** popisuje bod pod myší, jinak vybraný bod. Bez bodu jsou
v ní pomlčky.

- **Position** - souřadnice v pohledu (v Planes a Raw v rámci roviny).
- **Code** - číslo barvy z bitů rovin a položka palety PLT0 až PLT3,
  pokud barvu určuje paleta.
- **Color** - výsledná barva IGRB (0x0 až 0xF).
- Tabulka bajtů: rovina, offset v rovině, adresa CPU, hodnota a bit.
  Bit 0 je levý bod bajtu.

Sloupec **CPU** je adresa, na které je bajt přístupný v režimu, který
okno ukazuje, se zapojenou VRAM a se zvoleným scrollem. Kterou z rovin
na té adrese CPU opravdu čte nebo zapisuje, určují formáty RF a WF, viz
řádky **CPU write** a **CPU read** v kartě Machine state (písmeno
v závorce je rámec, pomlčka znamená žádnou rovinu). V pohledech Planes a Raw adresa závisí na režimu, proto je tam
pomlčka.

V textu MZ-700 má bod místo kódu buňku (sloupec, řádek) a tabulka
ukazuje znak a atribut.

Pravý klik do obrazu bod vybere a otevře nabídku:

- **Show plane ... in Memory Browser** - ukáže bajt bodu v okně
  [Memory Browser](memory-browser/README.md), v regionu jeho roviny. Položka je
  pro každou rovinu, ze které bod vznikl; v textu MZ-700 je jedna pro
  znak a jedna pro atribut.
- **Copy CPU address** a **Copy plane offset** - zkopírují adresu bajtu
  pro CPU nebo offset v rovině do schránky.

## Obrázek a kreslení

Otevřený **obrázek** je v okně místo stroje. Obraz má jantarový rámeček,
stavový řádek říká **Picture** a místo karty Machine state je karta
**Picture** se jménem, režimem a stavem uložení. Stroj běží dál a obrázek
se ho nedotkne, dokud ho nezapíšeš.

Obrázek se otevře třemi způsoby:

- **Edit** na liště - kopie toho, co pohled ukazuje (režim, paleta, border;
  viditelný HW scroll se do kopie přenese).
- **Load -> Picture** se souborem `.mzvram` - roviny, režim, paleta a border.
- **Load -> Picture** se souborem PNG - obrázek se převede, viz níže.

Na liště jsou pak místo Edit, Events, Follow machine a Freeze tlačítka:

- **Write to machine...** - po dotazu zapíše obrázek do stroje. **Planes
  only** zapíše jen roviny, **Write all** i režim (port 0CEh), paletu
  (0F0h) a border (06CFh). Zápis nejde vrátit a odmítne se za stejných
  okolností jako zápis palety.
- **Back to Live** - vrátí okno ke stroji. Neuložené změny se zahodí až
  po dotazu. Zavření okna obrázek nezahodí.

**Mode** mění režim obrázku; bajty rovin zůstanou. Pruh palety upravuje
paletu a border obrázku a **Read** do něj převezme paletu stroje. Tlačítko
**Write** tu není, obrázek zapisuje jen **Write to machine...**. Paleta zvolená na liště (Identity,
BASIC...) je jen pro prohlížení; do obrázku se dostane, až když v ní
změníš barvu.

### Převod PNG

Obrázek 320 nebo 640 na 200 nebo 400 bodů vyplní celou plochu. Jiný se
zmenší nebo zvětší se zachovaným poměrem stran a okolí bude černé.
Největší rozměr je 4096 x 4096 bodů. Každý bod dostane nejbližší barvu,
bez ditheringu.

- **Mode** - režim, do kterého se převádí. Jiná volba převede PNG znovu.
- **Colors: best for the picture** - 2 nebo 4 barvy se vyberou podle
  obrázku. **palette below** - použijí se barvy pruhu palety; po jejich
  změně se PNG převede znovu.

Karta Picture řekne, jestli barvy sedí přesně (**exact**), nebo jsou
nejbližší (**nearest**). Po prvním tahu kreslení se PNG znovu nepřevádí,
aby kresba nezmizela.

### Nástroje

Kreslí se v pohledu Screen v grafických režimech.

| Nástroj | Klávesa | Funkce |
|---------|---------|--------|
| Point | `P` | Výběr bodu pro kartu Pixel a nabídku bodu |
| Select | `M` | Výběr obdélníku; klik výběr zruší |
| Pencil | `B` | Tužka |
| Eraser | `E` | Guma, píše kód 0 |
| Fill | `G` | Vyplní souvislou plochu stejného kódu |
| Rectangle | `U` | Obdélník, se `Shift` vyplněný |
| Line | `L` | Čára |
| Pick | `I` | Kapátko; stejně funguje `Ctrl` + klik s jiným nástrojem |

- **Barvy** - políčka jsou kódy bodů režimu v barvách palety. Levý klik
  vybere barvu **A** pro levé tlačítko myši, pravý klik barvu **B** pro
  pravé.
- **Draw** - jak se barva zapíše, stejně jako režimy zápisu stroje: PSET
  nastaví kód, EXOR a OR ho zkombinují s bodem, RESET vynuluje jeho bity.
- **Planes** - kreslí se jen do zapnutých rovin.
- **Copy**, **Paste** - schránka okna. Vkládá se do levého horního rohu
  výběru, bez výběru do rohu obrázku.
- **Fill**, **Clear** (ikony) - vyplní barvou A nebo vymaže výběr, bez
  výběru celý obrázek.
- **Undo**, **Redo** - 256 kroků; vrací i změnu režimu, palety a borderu.

## Soubory

Ikona **Save** nabízí:

- **Picture as PNG** - celý obraz pohledu bez ohledu na zvětšení okna,
  v poměru stran stroje (Screen má 640x400 bodů). Barvy jsou barvy
  pohledu, vždy ve schématu Normal, i když displej emulátoru používá
  šedou nebo zelenou. Mřížka, výběr a čáry scrollu v souboru nejsou.
- **Picture with mode and palette (.mzvram)** - roviny s režimem, paletou
  a borderem. Soubor jde znovu otevřít v okně. Formát popisuje
  [vram_picture.md](formats/vram_picture.md).
- **ASM source (DB)** - zdroj pro assembler: hodnoty pro porty 0CEh, 0F0h
  a 06CFh a bajty obrazu od adresy 8000h v řádcích `DB`. Jen grafické
  režimy.
- **Hex text** - tytéž bajty jako hexadecimální výpis s offsety.
- **All planes** - surové bajty rovin za sebou: I až IV (32768 bajtů),
  bez rozšíření VRAM jen I a II (16384 bajtů).
- **Plane I** až **Plane IV** - jedna rovina (8192 bajtů).

Uloží se to, co okno ukazovalo v okamžiku volby, u zmrazeného pohledu
tedy zmrazený obsah.

Ikona **Load** otevře obrázek v okně (**Picture**, viz
[Obrázek a kreslení](#obrázek-a-kreslení)), nebo načte ze souboru do stroje
všechny roviny či jednu. Soubor s rovinami musí mít přesně velikost uvedenou výše. Před zápisem se okno zeptá, protože
načtení nejde vrátit. Zápis jde přímo do rovin bez ohledu na registr WF
a uplatní se i při zmrazeném pohledu; ten změnu ukáže až po uvolnění.
Zápis se odmítne za stejných okolností jako zápis palety (minulost
historie kroku zpět, pauza záznamu vstupů uprostřed snímku).

Jiný rozsah VRAM uloží a načte Memory Browser.

## Myš a klávesy

| Ovládání | Akce |
|----------|------|
| Klik do obrazu | Vybere bod |
| Pravý klik, `Menu` nebo `Shift+F10` | Nabídka bodu (klávesy pro vybraný bod) |
| Šipky | Posunou výběr o 1 bod, se `Shift` o 8; obraz jde za výběrem (napřed do obrazu klikni) |
| `Ctrl` + kolečko | Zvětšení; bod pod myší zůstane na místě |
| `Tab`, šipky, `Enter` | Přechod na políčka a tlačítka pruhu palety, ve výběru volba barvy |
| `F` | Zmrazit / pustit (v celém okně, ne při psaní do pole) |
| `Esc` | Zrušit rozdělaný tah kreslení, jinak zavřít okno |

S otevřeným obrázkem platí navíc `Ctrl+Z` a `Ctrl+Y` nebo `Ctrl+Shift+Z`
(undo, redo) a při kreslení:

| Ovládání | Akce |
|----------|------|
| Levé / pravé tlačítko | Kreslí barvou A / B |
| `P` `M` `B` `E` `G` `U` `L` `I` | Volba nástroje |
| `0` až `9` | Barva A s tímto kódem, se `Shift` barva B |
| `X` | Prohodí barvy A a B |
| `Ctrl+C`, `Ctrl+V` | Kopie výběru a vložení |
| `Delete` | Vymaže výběr v zapnutých rovinách |

## Upozornění

- **Okno ukazuje obrázek, ne stroj** - v pohledech Frames, Planes a Raw
  otevřeného obrázku.
- **Rozšíření VRAM není osazené** - pohled používá roviny III a IV,
  které stroj bez rozšíření nemá; čtou se jako 0FFh.
- **Režim nemá rámce A a B** - pohled Frames ukazuje jediný obraz.
- **Stroj je v režimu MZ-700** - pohled v grafickém režimu používá paletu
  stroje naposledy nastavenou programem; návrat z režimu MZ-700 ji
  přepíše. **Use Identity** přepne na barvy podle kódu.
- **Režim stroje 07h** - zápis PLT0 změní i PLT1 a zápis PLT3 i PLT2,
  které pohled nepoužívá.
- **Položky palety mají stejnou barvu** - obraz je jednobarevný;
  upozornění přijde po vteřině, aby neblikalo při zatmívání obrazu.

Za běhu emulace se roviny a registry čtou postupně, takže snímek může
zachytit rozpracované kreslení. Přesný je v pauze.

## MCP

Stejné pohledy dává klientovi MCP nástroj `emu_vram_view_png` jako PNG.
Okno emulátoru nepotřebuje a nastavení okna VRAM Viewer nečte ani nemění.
Popis je v [přehledu nástrojů](../mcp-server/tools-overview.md#emu_vram_view_png).
