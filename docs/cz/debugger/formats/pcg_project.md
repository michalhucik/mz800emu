# Projekt PCG Editoru - formát souboru (.mzpcg)

Soubor projektu ukládá okno **PCG Editor** (MZ-1500) tlačítkem **Save
project...** a čte tlačítkem **Open project...** (viz
[pcg-editor.md](../pcg-editor.md), oddíl Projekt). Nese data, se kterými
okno pracuje: znaky PCG, paletu, port 0F0h, obrazovku, rozvržení archu
a sprity. Otevřením se projekt do stroje nezapisuje; znaky projektu
(volitelně i paletu) zapíše do stroje až tlačítko **Write to machine...**
v režimu Project (viz [pcg-editor.md](../pcg-editor.md), oddíl Zápis do
stroje). Obrazovku, port 0F0h ani sprity projektu do stroje nezapisuje nic.

Soubor je text **JSON v kódování UTF-8**, emulátor ho zapisuje s odsazením
2 mezery. Přípona je `.mzpcg`. Okno nečte soubor větší než 4 MB (4 194 304
bajtů).


## Příklad

```json
{
  "format" : "mz800emu-pcg-project",
  "version" : 1,
  "machine" : "MZ-1500",
  "pcg" : {
    "blue" : "<base64, 8192 bajtů>",
    "red" : "<base64, 8192 bajtů>",
    "green" : "<base64, 8192 bajtů>"
  },
  "palette" : [0, 1, 2, 3, 4, 5, 6, 7],
  "port_f0" : 3,
  "screen" : {
    "vram" : "<base64, 4096 bajtů>"
  },
  "sheet" : {
    "width" : 32,
    "sections" : "000:1x1;100:2x2c"
  },
  "sprites" : [
    { "name" : "hero", "width" : 2, "height" : 2, "cells" : [76, 77, 108, -1] }
  ]
}
```


## Členy

| Člen | Povinný | Obsah |
|---|---|---|
| `format` | ano | Přesně text `mz800emu-pcg-project` |
| `version` | ano | Celé číslo, verze formátu; tato verze emulátoru zapisuje 1 |
| `machine` | ano | Přesně text `MZ-1500` |
| `pcg` | ano | Objekt se členy `blue`, `red`, `green`: roviny 1, 2, 3 v base64, každá po dekódování přesně 8192 bajtů (znak * 8 + řádek, bit 7 = levý bod) |
| `palette` | ano | Pole 8 celých čísel 0 až 7: položka i palety (port 0F1h) -> barva |
| `port_f0` | ano | Celé číslo 0 až 255, hodnota portu 0F0h (bit 0 vrstva PCG zapnutá, bit 1 priorita; ostatní bity se jen přenášejí) |
| `screen` | ne | Objekt s členem `vram`: VRAM 0D000h až 0DFFFh v base64, po dekódování přesně 4096 bajtů v pořadí VRAM: od 000h kódy znaků textu, od 400h dolních 8 bitů kódu PCG, od 800h atributy, od 0C00h bajty s bity 9 a 8 kódu PCG (bity 7 a 6) a povolením PCG (bit 3) |
| `sheet` | ne | Objekt `width` (šířka archu 2 až 128 znaků) a `sections` (úseky rozvržení ve stejném zápisu jako `layout_sections` v konfiguraci okna, např. `000:1x1;100:2x2c;200:c2,2,16,1`) |
| `sprites` | ne | Pole nejvýš 256 spritů, každý objekt `name` (1 až 31 bajtů UTF-8 bez řídicích znaků), `width` (1 až 40), `height` (1 až 25) a `cells` (přesně width * height celých čísel po řádcích: kód znaku 0 až 1023, nebo -1 = prázdná buňka) |

Emulátor při uložení zapisuje `screen` a `sheet` vždy; `sprites` vždy (i
prázdné pole).


## Čtení

- Neznámé členy se ignorují (rozšíření v téže verzi formátu).
- `version` vyšší než 1 = soubor z novější verze emulátoru, okno ho
  odmítne. Chybějící `version`, hodnota menší než 1 nebo jiný typ než
  celé číslo = soubor není projekt.
- Chybějící nebo vadný povinný člen, `screen` s jinou délkou než 4096
  bajtů nebo neplatný sprite (rozměr, počet buněk, hodnota buňky, jméno,
  víc než 256 spritů) = okno soubor odmítne s důvodem a nic nezmění.
- Neplatný `sheet` (šířka mimo 2 až 128, chybný zápis úseků, blok širší
  než arch) projekt neodmítne: vynechá se a stavový řádek to řekne.
- Projekt bez `screen` má prázdnou obrazovku (VRAM samé nuly).
- Jména spritů, která se v projektu opakují, okno při načtení doplní
  o `_2`, `_3`, ...
- Base64 se čte přísně (RFC 4648): jen znaky `A` až `Z`, `a` až `z`, `0` až
  `9`, `+` a `/`, délka textu je násobek 4 a doplnění `=` (nejvýš dva znaky)
  je jen na konci. Mezery, konce řádků, znaky `-` a `_` (base64url) nebo
  chybějící doplnění = okno soubor odmítne. Pak se kontroluje délka
  dekódovaných dat.
