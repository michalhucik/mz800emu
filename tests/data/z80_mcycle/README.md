# Z80 MCYCLE: ve kterém T-stavu instrukce Z80 čte (MZ-800)

`zt_mcycle.mzf` (zdroj `zt_mcycle.asm` a smyčky `zt_loops.inc` z generátoru `gen_zt.py`, pasmo;
zavádí se a startuje na 2000h) měří vzdálenost d (px) mezi referenčním čtením HBLN
(`LD A,(0E008h)` v režimu MZ-700, bit 7) a čtením měřenou instrukcí. Smyčka 1136 průchodů
s délkou nesoudělnou s řádkem projde každou fázi řádku právě jednou; počet průchodů s různými
bity je přesně 2 * d. Popis testů a obrazovky je v hlavičce zdroje a v `gen_zt.py`,
`vram_common.inc` jsou pomocné rutiny výpisu na obrazovku.

Překlad: `python gen_zt.py zt_loops.inc`, `pasmo --bin zt_mcycle.asm zt_mcycle.bin`, MZF s hlavičkou
"MZ800 Z80 MCYCLE", zavedení i start 2000h.

## Naměřeno 2026-12-01

| N | Instrukce | Skutečné MZ-800 | Zilog UM0080 | mz800new před opravou (`3a8cc59c`) |
|---|-----------|-----------------|--------------|------------------------------------|
| 0 | `LD A,(0E008h)` | 85 | 85 | 85 |
| 1 | `CP (HL)` | 90 | 90 | 90 |
| 2 | `IN A,(0CEh)` | 75 | 75 | 75 |
| 3 | `IN A,(C)` | 80 | 80 | 80 |
| 4 | `CPI` | 110 | 110 | 110 |
| 5 | `INI` | 85 | 85 | 80 |
| 6 | `IND` | 85 | 85 | 80 |
| 7 | `INIR` s B = 1 | 85 | 85 | 80 |
| 8 | `LD A,(IX+0)` | 115 | 115 | 90 |
| 9 | `BIT 7,(IX+0)` | 115 | 115 | 105 |

Závěr: procesor čte podle délek M-cyklů Zilog UM0080 (vnitřní takty M-cyklu až za přístupem,
M-cyklus bez přístupu jen posune další). U INI je pořadí (4, 5, 4, 3): vstup hned po druhém
M1. Test `mcp_z80_mcycle` (`tests/mcp/test_z80_mcycle.py`) porovná obrazovku programu
v emulátoru s hodnotami stroje.
