# Sada znaků okna Character Generator - formáty souborů (BIN, MZF, PNG, ASM, hex)

Sadu znaků ukládá okno **Character Generator** tlačítkem **Save
characters**, načítá tlačítkem **Load characters** a jako text ji
exportuje dialog **Export...** (viz
[character-generator.md](../character-generator.md), oddíly Uložení
znaků, Načtení znaků a Export). Soubor nese jen bajty znaků; nemá hlavičku
ani údaj o sadě, stroji nebo pořadí bitů.

Znak má 8 x 8 bodů a **8 bajtů**, bajt na řádek bodů shora dolů. Pořadí
znaků je **display kód** (kód, který program zapisuje do textové VRAM);
sada 2 následuje za sadou 1. Celá dvojice sad je 512 znaků = 4096 bajtů,
jedna sada 256 znaků = 2048 bajtů. RAM karty PCG-700 má 2 x 128 znaků
(kódy 80h až 0FFh obou sad) = 2048 bajtů.

Okno nečte soubor větší než 4 MB.


## Pořadí bitů

Bajt řádku nese 8 bodů; formát souboru neříká, ve kterém bitu je levý
bod. Okno proto u binárního souboru a u textového exportu nabízí volbu
**Bit order**:

- **Bit 0 left** - levý bod v bitu 0. Tak leží znaky v paměti emulátoru
  (CG-RAM a CG-ROM MZ-800, obrazy CG-ROM emulátoru pro všechny stroje)
  a tak je MZ-800 čte a kreslí: na MZ-800 je změřeno, že řádek znaku 01h
  svítí vlevo a 80h vpravo.
- **Bit 7 left** - levý bod v bitu 7. Tak čte procesor MZ-1500 CG-ROM
  v okně po přepnutí mapování a tak leží roviny PCG MZ-1500 (obojí
  změřeno na stroji); stejně podle manuálu karty leží data karty PCG-700
  (na stroji neměřeno).

Stejné písmo je proto pro CG-RAM MZ-800 a pro PCG-700 nebo MZ-1500
zrcadlově obrácené. Náhled při načtení ukazuje znaky ve zvoleném pořadí
bitů; když vypadají zrcadlově, je zvolené pořadí špatně. Poslední použité
pořadí bitů si okno pamatuje.


## Binary

Holé bajty znaků bez hlavičky: znak za znakem, 8 bajtů na znak, od
prvního uloženého znaku.

Při uložení se volí **From** (první znak; u dvou sad sada a kód v sadě)
a **Count** (počet znaků); rychlé volby **Everything**, **Set 1**,
**Set 2** a **Selection** (jen když znaky výběru jdou po sobě). Velikost
souboru je `Count * 8` bajtů; celá CG-RAM MZ-800 má 4096 bajtů.

Při načtení se volí:

- **Position** - offset prvního znaku v souboru (hex). Písmo může ležet
  uvnitř většího souboru, např. v obrazu ROM MZ-800 od offsetu 1000h;
  tlačítka **-8**, **-1**, **+1**, **+8** posunou offset o znak nebo
  o bajt.
- **Count** - kolik znaků načíst (nejvýš kolik jich soubor od offsetu
  nese a kolik se jich do cíle od **To** vejde);
- **To** - první cílový znak.

Bajty za posledním celým znakem se nečtou; okno na ně upozorní.

**Soubory ROM z nabídky CG-ROM.** **Save as ROM...** uloží celou CG-ROM
jako binární soubor 4096 bajtů (obě sady, levý bod v bitu 0); stejný
tvar má soubor CG-ROM uživatelské ROM emulátoru. **Use as user-defined
ROM...** uloží obraz ROM 16 KB (4000h bajtů): 0000h až 0FFFh dolní ROM
(monitor), 1000h až 1FFFh CG-ROM, 2000h až 3FFFh horní ROM (u MZ-700,
které ji nemá, bajty 0FFh); tak ho čte volba uživatelské ROM
"All-in-one file". Oba soubory jdou načíst zpět jako binární data
(u obrazu 16 KB s offsetem 1000h).


## MZF

Je-li soubor obraz pásky MZF, jde číst jen **tělo** prvního souboru
(**Read as: MZF body**): data za hlavičkou 128 bajtů v délce, kterou
uvádí hlavička. Okno ukáže z hlavičky adresu načtení, délku a adresu
startu. Pozice prvního znaku se zadává jako **Offset in body**, nebo jako
**Address** v paměti, kam se tělo načítá (např. adresa, odkud program
znaky kopíruje do CG-RAM); adresa mimo tělo se odmítne.

Volba MZF jde zvolit jen u souboru s platnou hlavičkou (délka těla
odpovídá souboru). Výchozí je u přípony `.mzf`, `.m12` a `.mzt` s platnou
hlavičkou; podle přípony okno jinak druh souboru neurčuje.


## In file order a By display code

**In file order** zapíše znaky souboru za sebou od cílového znaku **To**.

**By display code** bere znak souboru podle display kódu cílového znaku:
soubor se čte jako generátor 2 x 256 znaků a do cíle se vezmou znaky se
stejnou sadou a kódem. Volba se nabízí, když cílem je RAM karty PCG-700
(kódy 80h až 0FFh), nebo když soubor od offsetu nese aspoň celý
generátor. Písmo 4096 bajtů se tak do RAM karty PCG-700 načte bez
výpočtu offsetu: z každé sady se vezmou kódy 80h až 0FFh.


## PNG sheet (32 characters per row)

Obrázek PNG široký **256 bodů**: 32 znaků v řádku, znak s pořadím n leží
na pozici sloupec `n mod 32`, řádek `n div 32`, jeden bod obrázku na bod
znaku, bez mřížky. Uložený obrázek má výšku podle počtu znaků zdroje
(512 znaků = 256 x 128 bodů). Načíst jde obrázek o výšce **8 až 128 bodů
v násobcích 8**; načte se `výška / 8 * 32` znaků od cílového znaku
**To**, ostatní znaky se nemění.

Body jsou **černé a bílé**:

| Bod | Význam |
|---|---|
| alfa 255, bílá (FFFFFFh) | bod svítí |
| alfa 255, černá (000000h) | pozadí |
| alfa 0 (libovolná barva) | pozadí |
| jiná alfa | chyba: bod je poloprůhledný |
| jiná barva | chyba: povolená je jen černá a bílá |

Obrázek se kontroluje po řádcích od levého horního bodu; chyba ohlásí
první vadný bod (souřadnice a barvu `#RRGGBB`) a znaky se nezmění. PNG
nemá volbu pořadí bitů: levý bod znaku je levý bod obrázku.

Do obrázku lze kreslit v grafickém editoru, pokud se body nevyhlazují
(vyhlazení vytvoří šedé nebo poloprůhledné body). Zvětšený obrázek
s mřížkou a barvami archu dělá dialog **Export...** ve formátu
**PNG image**; ten načíst zpět nejde.


## ASM source

Text pro assembler Z80: hlavička v komentáři, návěští a řádek `DB`
s osmi bajty na znak, za ním v komentáři sada a kód znaku. Ukázka (dva
znaky, levý bod v bitu 0):

```
; Sharp MZ character data, exported by Character Generator
; 2 characters, 8 bytes each from the top row, bit 0 = left dot
cg_chars:
        DB 18h,24h,42h,7Eh,42h,42h,42h,00h  ; 1:41
        DB 0FFh,81h,81h,81h,81h,81h,81h,0FFh  ; 2:C0
```

- Bajt je hex s příponou `h`; začíná-li písmenem, má před sebou `0`
  (`0FFh`).
- Popis znaku je `sada:kód` (dvě hex číslice) u zdroje se dvěma sadami,
  u zdroje s jednou sadou třímístné pořadí (`041`).
- Návěští je z pole **Label** (výchozí `cg_chars`): znaky mimo písmena
  bez diakritiky, číslice a `_` se nahradí `_`, jméno, které nezačíná
  písmenem, dostane předponu `cg_`, nejvýš 31 znaků.
- Řádky končí LF, i poslední.

Tvar je určený pro běžné assemblery Z80; překlad konkrétním assemblerem
ověřený není.


## Hex text

Řádek na znak: popis znaku, dvojtečka a 8 bajtů po dvou hex číslicích:

```
1:41: 18 24 42 7E 42 42 42 00
2:C0: FF 81 81 81 81 81 81 FF
```

Bajty jsou ve zvoleném pořadí bitů (**Bit order**), stejně jako u ASM.


## Které znaky textový export vezme

- **Selection** - znaky výběru po řádcích archu, bez prázdných míst;
- **This set** - celá sada prvního znaku výběru (jen u zdroje se dvěma
  sadami);
- **Everything** - všechny znaky zdroje.

Text jde zkopírovat do schránky (**Copy**) nebo uložit do souboru
(**Save...**, přípona `.asm` nebo `.txt`).
