# JOY BUS: bity 6 a 7 portů joysticku 0F0h a 0F1h na MZ-800

`joy_bus.mzf` (zdroj `joy_bus.asm`, pasmo; zavádí se a startuje na 2000h) čte porty
joysticku 0F0h a 0F1h osmi instrukcemi `IN` se strobe (PA4 = PA5 = 0) i bez něj, každou
buňku 256krát, a na volném portu 0A0h třemi instrukcemi. Budič 74LS365 joysticku budí jen
DT0 až DT5, bity 6 a 7 nebudí nikdo. Popis buněk a obrazovky je v hlavičce zdroje,
`vram_common.inc` jsou pomocné rutiny výpisu na obrazovku.

Překlad: `pasmo --bin joy_bus.asm joy_bus.bin`, MZF s hlavičkou "MZ800 JOY BUS",
zavedení i start 2000h.

## Naměřeno 2026-12-01 (bez joysticku)

Všechna čtení každé buňky byla shodná; se strobe i bez něj, na 0F0h i 0F1h stejně.

| N | Instrukce | Skutečné MZ-800 | mz800new před opravou (`a10f317d`) |
|---|-----------|-----------------|------------------------------------|
| 1 | `IN A,(n)`, A = 00h | FFh | FFh |
| 2 | `IN A,(n)`, A = 3Fh | FFh | FFh |
| 3 | `IN A,(C)`, B = 00h | 7Fh | FFh |
| 4 | `IN A,(C)`, B = 0FFh | 7Fh | FFh |
| 5 | `IN L,(C)`, B = 00h | 7Fh | FFh |
| 6 | `INI`, B = 01h | BFh | FFh |
| 7 | `IND`, B = 01h | BFh | FFh |
| 8 | `INIR`, B = 08h | BFh | FFh |

Volný port 0A0h: `IN A,(n)` A0h, `IN L,(C)` 68h, `INI` A2h (stroj i emulátor).

Závěr: bity 6 a 7 portů joysticku jsou bity posledního bajtu instrukce, který šel po
sběrnici před vstupním cyklem (operand F0h / F1h, druhý bajt ED 78h / 68h, ED A2h / AAh /
B2h); horní polovina adresy vliv nemá. Test `mcp_joy_bus` (`tests/mcp/test_joy_bus.py`)
porovná obrazovku programu v emulátoru s hodnotami stroje.
