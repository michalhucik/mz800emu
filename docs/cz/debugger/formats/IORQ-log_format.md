# IORQ Log - formát exportních souborů

## Co je iorqlog

**iorqlog** je jeden ze subsystémů trace-suite. Loguje **veškerý
I/O bus traffic** - každý IORQ IN / OUT, plus event types pro mapped
MREQ a ghost-bus reads.

Slouží pro analýzu I/O patterns, identifikaci protokolů periferií,
debug raster effects (mid-frame palette/border changes přes port 0xF0
/ 0xCF) a re-simulaci HW state externím tooligem.

iorqlog se ovládá z menu `Debugger Settings -> Trace Suite -> IORQ Log`
analogicky jako cputrack (Off / With Window / Always +
Save on Exit + Max size [MB] + Chunk [MB] + Set directory...). Basename
(name) jen přes CLI / INI. Persistentní v ini sekci `[TRACE_IORQLOG]`.

## Adresářová struktura exportu

```
<dir>/
    <name>.json                    # meta + chunks anchor
    <name>.000.bin                 # chunk 0 - per-IORQ eventy
    <name>.001.bin                 # chunk 1
    ...
```

iorqlog **nemá initial state dump** - na rozdíl od cputrack jeho
události samy nesou veškerý kontext (port, value, source addr).

## Per-event záznam (24 B fixed)

| Offset | Velikost | Pole                                          |
|--------|----------|------------------------------------------------|
| 0      | 8 B      | pxclk_total (uint64 LE)                        |
| 8      | 4 B      | screens_total (uint32 LE)                      |
| 12     | 4 B      | pxclk_in_screen (uint32 LE)                    |
| 16     | 1 B      | event_type (viz níže)                          |
| 17     | 1 B      | direction (IN=0 / OUT=1)                       |
| 18     | 2 B      | source_addr (uint16 LE)                        |
| 20     | 2 B      | port_or_addr (uint16 LE)                       |
| 22     | 1 B      | value (uint8)                                  |
| 23     | 1 B      | pulse_duration_pxclk (uint8)                   |

### Pole pxclk_total / screens_total / pxclk_in_screen

Absolutní pxCLK timestamp + raster pozice v okamžiku, kdy emulátor přístup
provede. Tři redundantní hodnoty pro odolnost (parser nepotřebuje
záhlaví pro převod):

- `pxclk_total` = celkový počet pxCLK od resetu emulátoru
- `screens_total` = počet kompletně vykreslených obrazovek
- `pxclk_in_screen` = pxCLK uvnitř aktuální obrazovky (0..pxclk_per_screen-1)

Vztah: `pxclk_total = screens_total * pxclk_per_screen + pxclk_in_screen`.
Na MZ-800 s bitem CKSW (zkrácené řádky) je `pxclk_in_screen` virtuální
pozice řádek * 1136 + sloupec a vztah s `pxclk_total` platí jen bez zkrácení.

**Který okamžik I/O cyklu.** Jádro Z80 volá obsluhu portu až po přičtení
celého I/O M-cyklu (4 T) a čekacích taktů (WAIT). Čas záznamu je proto
**konec I/O M-cyklu**, ne jeho začátek. Ve stejném okamžiku se zápis
v emulátoru projeví (paleta, border, mapování paměti) a stejný čas má
záznam GDG_BANKING v hwlogu.

| Instrukce | Kde je konec I/O M-cyklu |
|-----------|--------------------------|
| `IN A,(n)`, `OUT (n),A`, `IN r,(C)`, `OUT (C),r` | konec instrukce (I/O cyklus je poslední) |
| `INI`, `IND`, `INIR`, `INDR` | T13 instrukce; po něm ještě zápis do paměti (3 T), u opakující iterace `INIR`, `INDR` navíc 5 T |
| `OUTI`, `OUTD`, `OTIR`, `OTDR` | T16, konec instrukce; u opakující iterace `OTIR`, `OTDR` po něm ještě 5 T |

Pořadí M-cyklů je u `INI` a spol. (4, 5, 4, 3): vstup hned po druhém M1,
pak zápis do paměti (změřeno na MZ-800; Zilog UM0080 uvádí 4, 5, 3, 4).
U `OUTI` a spol. (4, 5, 3, 4): čtení z paměti, pak výstup. Opakující
iterace má na konci ještě M-cyklus 5 T.

Příklad: `OUT (0E0h),A` (11 T) začíná v 660 px, záznam má 715 px (konec
instrukce), I/O M-cyklus začíná v 715 - 4 * 5 = 695 px. Obecně začátek
I/O M-cyklu = `pxclk_total - (4 + WAIT) * cpu_divider`, kde WAIT plyne
z pole `pulse_duration_pxclk` (níže).

U `MREQ_MAPPED` je čas konec paměťového cyklu, ve kterém procesor
registr čte nebo zapisuje.

### Pole event_type

| Hodnota | Symbol | Popis |
|---------|--------|-------|
| `0` | `IORQLOG_EVENT_IORQ` | Standardní IORQ na mapovaný I/O port (= byl obsloužen některým chipem). |
| `1` | `IORQLOG_EVENT_MREQ_MAPPED` | MREQ na memory-mapped port (0xE000-0xE008 v MZ-700 mode s namapovanou horní ROM). |
| `2` | `IORQLOG_EVENT_IORQ_UNCONNECTED` | IORQ, na který žádný čip nebudí data -> "duch sběrnice" hodnota z bus latch. Na MZ-800 sem patří i `IN (0E0h)` a `IN (0E1h)`, které mají vedlejší efekt (viz níže). |

**`IN (0E0h)` a `IN (0E1h)` na MZ-800:** čtení nikdo nebudí (vrací
ducha sběrnice, typ 2), ale přepne mapování paměti: 0E0h připojí VRAM,
0E1h ji odpojí. Záznamy typu 2 proto nejde zahodit jako "čtení volného
portu". hwlog zapisuje GDG_BANKING jen pro `OUT` na 0E0h až 0E6h
a počáteční stav hwlogu mapu paměti neobsahuje, takže mapování
z hwlogu samotného nezrekonstruujete; je potřeba přibrat i tyto záznamy
iorqlog.

### Pole direction

| Hodnota | Symbol | Popis |
|---------|--------|-------|
| `0` | `IORQLOG_DIR_IN` | CPU IN = read z portu (Z80 instrukce `IN A,(n)`, `IN r,(C)`, `INI`, `IND`, `INIR`, `INDR`). |
| `1` | `IORQLOG_DIR_OUT` | CPU OUT = write na port (Z80 instrukce `OUT (n),A`, `OUT (C),r`, `OUTI`, `OUTD`, `OTIR`, `OTDR`). |

### Pole source_addr

Adresa instrukce, ze které I/O operace vznikla. **Sémantika závisí
na event_type:**

| event_type | source_addr | Důvod |
|------------|-------------|-------|
| `IORQ` | regBC (Z80 BC registr) | Z80 IORQ s BC na adresové sběrnici (8255 PA, CTC ch select, ...). Plně 16-bit adresování přes IN/OUT (C),r instrukce; pro IN/OUT (n),A je low byte = `n`, high byte = `A`. |
| `MREQ_MAPPED` | regPC (Z80 PC registr) | MREQ má na sběrnici PC instrukce, která access provedla. |
| `IORQ_UNCONNECTED` | regBC | Stejné jako IORQ. |

Tento dual interpretation je v Sharp MZ specific - umožňuje rozlišit
zda byl access skutečný IORQ nebo memory-mapped registr přístup.

### Pole port_or_addr

Cílový port (pro IORQ) nebo cílová adresa (pro MREQ_MAPPED).

- Pro `IORQ` / `IORQ_UNCONNECTED`: 16-bit port, ale Sharp MZ-800/700/1500
  reálně používá jen 8-bit (low byte). Pro 8-bit IN/OUT je `port_or_addr
  = 0x00<port>`. Pro MZ-800 s GDG 16-bit adresováním je `port_or_addr
  = <high>:<low>` (např. `0x06CF` = GDG BORDER).
- Pro `MREQ_MAPPED`: plná 16-bit memory adresa (typicky 0xE000-0xE008
  v MZ-700 mode).

### Pole value

Bajt přečtený (IN) nebo zapsaný (OUT). Pro **IORQ_UNCONNECTED IN**
je to "ghost" hodnota z bus latch (poslední bajt, který šel po datové
sběrnici; u `IN A,(n)` tedy operand `n`).

### Pole pulse_duration_pxclk

Délka pulzu /IORQ v pxCLK: 2,5 T bez čekání plus čekací takty (WAIT),
které přidal tento I/O cyklus:

`pulse_duration_pxclk = floor(5 * cpu_divider / 2) + WAIT * cpu_divider`,
nasyceno na 255.

| Platforma | `cpu_divider` | Bez WAIT |
|-----------|---------------|----------|
| MZ-800, MZ-700 PAL | 5 | 12 |
| MZ-700 NTSC, MZ-1500 | 4 | 10 |

Na MZ-800 je 12 u každého I/O bez čekání; zápis na PSG (0F2h) čeká 19 až
34 T, tedy 107 až 182. Počet čekacích taktů:
`WAIT = (pulse_duration_pxclk - floor(5 * cpu_divider / 2)) / cpu_divider`
(při 255 může být skutečný WAIT větší). Délka 2,5 T odpovídá pulzu /IORQ
12,5 px změřenému na MZ-800 u `OUT` bez čekání. Záznamy `MREQ_MAPPED`
mají 0 (žádný pulz /IORQ).

## Manifest `<name>.json`

```json
{
  "subsys": "iorqlog",
  "platform": "MZ-800",
  "pxclk_freq": 17734475,
  "cpu_divider": 5,
  "pxclk_per_screen": 354432,
  "truncated": false,
  "truncated_reason": "",
  "chunks": [
    { "index": 0, "file": "iorqlog.000.bin", "bytes": 67108824,
      "start_pxclk": 0, "start_cpuclk": 0, "start_screens": 0 }
  ],
  "subsys_header": {
    "start_pxclk": 0,
    "start_pxclk_in_screen": 0,
    "start_screens": 0,
    "start_cpuclk": 0,
    "event_record_size": 24
  }
}
```

iorqlog má **jednodušší meta než cputrack** - žádný initial state
dump. Eventy jsou self-contained (každý nese pxclk timestamp, source
addr, port, value).

`chunks[i]` anchor je zachován z konvence (= rychlý seek), ale pro
iorqlog ho parser nepotřebuje (timestamp je v každém eventu).

## Coverage

iorqlog emituje **všechny tři event types**:

- **`IORQ`** - aktivní v obou architekturách (mz800 + mz1500).
- **`MREQ_MAPPED`**:
  - **MZ-1500** mapuje E000-E008 nativně bez podmínek (chipy PIO8255 /
    CTC8253 / GDG status jsou tam vždy)
  - **MZ-800** mapuje E000-E008 jen v MZ-700 mode (DMD bit 3 = 1) s
    namapovanou horní ROM (ROM_E000) **a NE Prohibited stav** (= jinak
    je tam buď horní ROM, mapped ports area "off" 0xFF v 800 native,
    nebo v Prohibited poslední bajt na sběrnici - žádný chip access se
    nekoná)
  - Read side: $E009-$E00F v 700 mode nikdo nebudí, čte se poslední bajt
    na datové sběrnici (u datového čtení poslední bajt instrukce; změřeno
    na MZ-800) - MREQ_MAPPED event NEFIRE
  - Filtrace na reálné CPU instr (ne debug browser nebo load operace)
- **`IORQ_UNCONNECTED`** - ghost reads na nemapované porty se detekují
  podle toho, zda žádný chip access nepoznal port (= retval z bus latch).

`pulse_duration_pxclk` nese délku pulzu /IORQ včetně WAIT (viz pole výše).

## Použití

### Z UI

`Debugger Settings -> Trace Suite -> IORQ Log`. Stejný UX pattern jako
ostatní trace-suite subsystémy.

### Načtení dat v Pythonu (příklad)

```python
import json, struct
from pathlib import Path

def load_iorqlog(meta_path):
    meta_path = Path(meta_path)
    meta = json.loads(meta_path.read_text())
    base_dir = meta_path.parent

    events = []
    for chunk in meta["chunks"]:
        data = (base_dir / chunk["file"]).read_bytes()
        n_events = chunk["bytes"] // 24
        for i in range(n_events):
            o = i * 24
            pxclk     = struct.unpack_from("<Q", data, o + 0)[0]
            screens   = struct.unpack_from("<I", data, o + 8)[0]
            px_in_scr = struct.unpack_from("<I", data, o + 12)[0]
            evtype    = data[o + 16]
            direction = data[o + 17]
            src_addr  = struct.unpack_from("<H", data, o + 18)[0]
            port      = struct.unpack_from("<H", data, o + 20)[0]
            value     = data[o + 22]
            pulse     = data[o + 23]
            events.append((pxclk, screens, px_in_scr, evtype, direction,
                           src_addr, port, value, pulse))
    return meta, events

meta, events = load_iorqlog("./trace-suite/iorqlog.json")
# Příklad: všechny zápisy na port 0xF0 (GDG palette/border)
palette_writes = [e for e in events if e[3] == 0 and e[4] == 1 and e[6] == 0xF0]
```

## Hot path

iorqlog hook se aktivuje při OUT/IN přes debugger callback swap. Pokud
není aktivní žádný debugger / trace subsystém, dispatch jde přes vanilní
cestu (zero overhead).

Konzolová zpráva `[trace-suite] iorqlog: chunk N swap to disk (XX B)`
upozorní na flush.

