# VRAM Viewer - prohlížeč grafické paměti MZ-800

Okno **VRAM Viewer** ukazuje obsah grafické paměti (VRAM) počítače
**MZ-800** jako obraz: tak, jak ji ukazuje stroj, v jiném režimu
zobrazení, oba rámce najednou, jednotlivé roviny, nebo surové bajty
roviny. U každého bodu řekne, ze kterých bajtů a bitů vznikl a na jaké
adrese je CPU najde.

Okno stroj **jen čte**. Změna režimu, palety, scrollu nebo rovin v okně
platí jen pro pohled. Do stroje zapisují jen dvě věci: tlačítko
**Write** v pruhu palety (paleta a border) a **Load** na liště (roviny
ze souboru).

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
| **Load**, **Save** (ikony) | Načtení rovin ze souboru do stroje; uložení obrazu nebo rovin, viz [Soubory](#soubory) |
| **Freeze** (`F`) | Zmrazí pohled, emulace běží dál. Obraz má jantarový rámeček |
| **Mode** | Režim stroje, nebo jeden z režimů DMD 0x00 až 0x08 |
| **Palette** | Paleta pohledu, viz [Paleta](#paleta) |
| **Scroll** | HW scroll podle stroje, nebo vypnutý (VRAM od offsetu 0) |
| **Planes** | Roviny, ze kterých se obraz skládá; vypnutá rovina se čte jako 0 |
| **Plane**, **Bytes per row** | Jen Raw: rovina a šířka řádku 8 až 128 bajtů |
| **Zoom** | Fit = největší celé zvětšení, se kterým se obraz vejde, nebo 1x až 8x. Nevejde-li se obraz ani při 1x, ukáže ho Fit v poloviční velikosti (0,5x) nebo ještě menší |
| **Grid** | Mřížka 8 x 8 bodů, nebo i jednotlivé body (od velikosti bodu 4 body obrazovky) |

Režim, volba palety, scroll a roviny se neukládají, okno se vždy otevře
podle stroje. Pohled, zvětšení, mřížka, volby Raw a barvy vlastní palety
se pamatují.

Jantarové čáry přes obraz jsou hranice okna HW scrollu (SSA a SEA).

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

## Soubory

Ikona **Save** nabízí:

- **Picture as PNG** - celý obraz pohledu bez ohledu na zvětšení okna,
  v poměru stran stroje (Screen má 640x400 bodů). Barvy jsou barvy
  pohledu, vždy ve schématu Normal, i když displej emulátoru používá
  šedou nebo zelenou. Mřížka, výběr a čáry scrollu v souboru nejsou.
- **All planes** - surové bajty rovin za sebou: I až IV (32768 bajtů),
  bez rozšíření VRAM jen I a II (16384 bajtů).
- **Plane I** až **Plane IV** - jedna rovina (8192 bajtů).

Uloží se to, co okno ukazovalo v okamžiku volby, u zmrazeného pohledu
tedy zmrazený obsah.

Ikona **Load** načte ze souboru všechny roviny, nebo jednu. Soubor musí
mít přesně velikost uvedenou výše. Před zápisem se okno zeptá, protože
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
| `Esc` | Zavřít okno |

## Upozornění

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
