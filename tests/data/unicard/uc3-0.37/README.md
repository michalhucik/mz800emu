# UCTEST: samotest firmwaru Unicard mk3b 0.37

`uctest.mzf` je samotest firmwaru karty Unicard mk3b 0.37 (UC API rev 2) pro Sharp MZ-800. Autor
Martin Lukášek, licence GPL-3.0-or-later (`LICENSE`). Převzato z repozitáře Unicard Manageru 3.0
(github.com/mlukasek/UC-UniMgr, commit `137b1b4`, soubor `src/test/uctest.asm` ze `42dcfa0`,
2026-12-02) beze změny.

Test je určený pro firmware 0.37: kontroluje odpovědi UC API rev 2 (INFO, kódy chyb, GETCONFIG
a SETCONFIG, MOUNTS, COPY, RESTART, LISTVOL a další). Pro jiné verze firmwaru (uc3 0.26, uc1 rev.60)
neplatí; ty mají vlastní testy (`tests/peripherals/test_unicard.c`).

Program běží v režimu MZ-700 od 1200h a tiskne přes monitor ROM; výsledek zapíše na SD do
`/UCTEST/RESULT.TXT` (řádky `OK` / `FAIL`, souhrn `TESTS n, FAILED m`). Testy svazku `cloud:` a DNS
provede jen se sítí; karta v emulátoru je bez kabelu, test je proto vynechá.

Použití: test `mcp_unicard_uctest` (`tests/mcp/test_unicard_uctest.py`) spustí emulátor s kartou
`uc3-0.37`, připraví SD jako `tests/emu/run_uctest.py` v UC-UniMgr a vyžaduje `FAILED 0`.

## Překlad

```
pasmo --bin uctest.asm uctest.bin
```

MZF: hlavička typ 01h, jméno `UCTEST`, zavedení i start 1200h (v UC-UniMgr `tools/mkmzf.py
uctest.bin uctest.mzf --name "UCTEST" --load 1200`). Tělo `uctest.mzf` je shodné s překladem
pasmem 0.5.5 (UC-UniMgr uvádí pasmo 0.5.3).

| Soubor | SHA-256 |
|--------|---------|
| `uctest.asm` | `758feb95c9dadd2470fad27ffb48c8d0331ce75bb6caf2bae2972143d5ef7d4c` |
| `uctest.mzf` | `8ea2c5267b435d8f749416990ccfb7326fd5c67561110e5a60a1ad7a1e6d0ff1` |
