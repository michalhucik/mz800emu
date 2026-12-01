# Sada znaků PCG Editoru - formáty souborů (BIN, PNG)

Sadu znaků PCG MZ-1500 ukládá okno **PCG Editor** tlačítkem **Save
characters...** a načítá tlačítkem **Load characters...** (viz
[pcg-editor.md](../pcg-editor.md), oddíl Sada znaků). Soubor nese jen
znaky (roviny PCG), ne paletu, obrazovku ani sprity; ty ukládá soubor
projektu ([pcg_project.md](pcg_project.md)).

Znak má 8 x 8 bodů ve třech rovinách: **modrá** (rovina 1), **červená**
(rovina 2), **zelená** (rovina 3). Každá rovina znaku je 8 bajtů, bajt na
řádek bodů shora dolů, levý bod v bitu 7. Index barvy bodu je
`modrá + 2 * červená + 4 * zelená` (0 až 7); index 0 je průhledný.

Okno nečte soubor větší než 4 MB.


## Binary by planes

Tři bloky za sebou, každý `počet * 8` bajtů: nejdřív modrá rovina všech
uložených znaků, pak červená, pak zelená. V bloku jde znak za znakem, od
prvního uloženého znaku (**From**).

| Offset | Obsah |
|---|---|
| 0 | modrá rovina znaků From až From + počet - 1 |
| počet * 8 | červená rovina týchž znaků |
| počet * 16 | zelená rovina týchž znaků |

Celá sada (From 000h, 1024 znaků) má 3 x 2000h = 24576 bajtů a odpovídá
paměti PCG po rovinách.


## Binary by characters (24 bytes each)

Pro každý znak 24 bajtů: 8 bajtů modré, 8 bajtů červené a 8 bajtů zelené
roviny. Znak From + n začíná na offsetu `n * 24`. Stejné pořadí bajtů má
export **Hex (24 bytes per character)**.


## Rozsah From a počet znaků

Soubor BIN nemá hlavičku; počet znaků je **délka souboru / 24** a délka
musí být násobek 24, nejvýš 24576 bajtů. Ani formát (po rovinách, nebo po
znacích) soubor neříká: volí se v dialogu **Load Characters**, okno ho
podle přípony neodhaduje.

Při uložení se volí **From** (000h až 3FFh) a **Count** (1 až 1024 - From).
Při načtení se volí **From**, kam se první znak souboru zapíše; znaky
From až From + počet - 1 musí ležet v rozsahu 000h až 3FFh, jinak se
soubor odmítne. Ostatní znaky se nemění.


## PNG sheet (32 x 32 characters)

Obrázek PNG široký **256 bodů**: 32 znaků v řádku, znak s kódem c leží
na pozici sloupec `c mod 32`, řádek `c div 32`, jeden bod obrázku na bod
znaku, bez mřížky. Uložený obrázek má výšku 256 bodů (všech 1024 znaků).
Načíst jde obrázek o výšce **8 až 256 bodů v násobcích 8**; načte se
`výška / 8 * 32` znaků od kódu 000h, ostatní znaky se nemění.

Barvy bodů jsou barvy indexů podle zvolené palety (**Palette**):

- **Machine** - index i barvou položky i palety stroje (port 0F1h), jak je
  znak vidět na obrazovce;
- **Identity** - index i barvou i, nezávisle na paletě stroje.

RGB barev bere okno z tabulky barev displeje emulátoru.

### Průhlednost a pravidlo barev při načtení

Okno ukládá index 0 jako **průhledný bod** (alfa 0). Při načtení se každý
bod převede zpět na index:

| Bod | Index |
|---|---|
| alfa 0 | 0 |
| alfa 255, barva indexu i (1 až 7) podle zvolené palety | i |
| alfa 255, černá (0, 0, 0), když žádný index 1 až 7 nemá černou | 0 |
| jiná alfa | chyba: bod je poloprůhledný |
| barva, která nepatří žádnému indexu | chyba: cizí barva |
| barva, která patří dvěma indexům (dva indexy mají stejnou barvu, nebo index má černou a bod je černý) | chyba: nejednoznačná barva |

Obrázek se kontroluje po řádcích od levého horního bodu; chyba ohlásí
první vadný bod (souřadnice, barvu `#RRGGBB` a u nejednoznačné barvy oba
indexy) a znaky se nezmění.

Průhledný index 0 je proto, aby obrázek šel vždy načíst zpět: kdyby byl
index 0 černý, nešlo by ho odlišit od indexu, který má v paletě černou
barvu. Se stejnou paletou, s jakou se obrázek uložil, se načte beze změny,
pokud paleta nedává dvěma indexům stejnou barvu ani žádnému indexu 1 až 7
černou; jinak dialog **Save Characters** varuje a doporučí paletu
**Identity** (ta dává indexům 1 až 7 barvy 1 až 7 stroje, tedy žádnou
černou).

Do obrázku lze kreslit v grafickém editoru, pokud se použijí jen barvy
indexů a body se nevyhlazují (vyhlazení vytvoří poloprůhledné body nebo
cizí barvy).
