# Obrázek VRAM - formát souboru (.mzvram)

Soubor ukládá okno **VRAM Viewer** (MZ-800) volbou **Save -> Picture with
mode and palette** a otevírá volbou **Load -> Picture** (viz
[vram-viewer.md](../vram-viewer.md), oddíl Obrázek a kreslení). Nese roviny
VRAM, režim zobrazení, paletu a border. Otevřením se do stroje nic
nezapisuje; to udělá až tlačítko **Write to machine...**.

Soubor je text **JSON v kódování UTF-8**, emulátor ho zapisuje s odsazením
2 mezery. Přípona je `.mzvram`. Okno nečte soubor větší než 1 MB (1 048 576
bajtů).


## Příklad

```json
{
  "format" : "mz800emu-vram-picture",
  "version" : 1,
  "machine" : "MZ-800",
  "dmd" : 0,
  "palette" : [0, 1, 2, 15],
  "palgrp" : 0,
  "border" : 0,
  "planes" : {
    "I" : "<base64, 8192 bajtů>",
    "II" : "<base64, 8192 bajtů>"
  }
}
```


## Členy

Všechny členy jsou povinné.

| Člen | Obsah |
|---|---|
| `format` | Přesně text `mz800emu-vram-picture` |
| `version` | Celé číslo, verze formátu; tato verze emulátoru zapisuje 1 |
| `machine` | Přesně text `MZ-800` |
| `dmd` | Celé číslo 0 až 15, režim zobrazení (registr DMD, port 0CEh) |
| `palette` | Pole 4 celých čísel 0 až 15: barvy IGRB položek PLT0 až PLT3 |
| `palgrp` | Celé číslo 0 až 3, skupina palety (PALGRP) režimu 320x200 se 16 barvami |
| `border` | Celé číslo 0 až 15, barva borderu IGRB (port 06CFh) |
| `planes` | Objekt s rovinami `I`, `II`, `III`, `IV` v base64, každá po dekódování přesně 8192 bajtů; bit 0 je levý bod |

Soubor nese roviny I a II, nebo III a IV, nebo všechny čtyři. Vždy musí
mít všechny roviny, které režim `dmd` potřebuje:

| `dmd` | Roviny |
|---|---|
| 0, 4 | I, II |
| 1, 5 | III, IV |
| 2, 3, 6, 7 | I až IV |
| 8 až 15 | I, II (text MZ-700) |

HW scroll v souboru není. Když ho pohled při uložení ukazuje, bajty se
přerovnají tak, aby obraz vypadal stejně bez scrollu.


## Čtení

- Neznámé členy se ignorují (rozšíření v téže verzi formátu).
- `version` vyšší než 1 = soubor z novější verze emulátoru, okno ho
  odmítne.
- Chybějící nebo vadný člen, jiná délka roviny nebo chybějící rovina
  režimu = okno soubor odmítne a nic nezmění.
- Base64 se čte přísně (RFC 4648): bez mezer a konců řádků, s doplněním
  `=` na konci.
