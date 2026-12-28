# Krátký pulz INT z CTC2

`ctc2_pulse.mzf` (zdroj `ctc2_pulse.asm`, sjasmplus, vložené soubory z `../im2_vector/`; zavádí se a startuje na 2000h) vyvolá
v šesti variantách krátkou žádost o přerušení z CTC2 zápisem na port, každou 1024x v různých polohách proti snímku. Vypíše vektory
přečtené v IM 2 (V), dolní bajty návratové adresy (R) a počet nepřijatých pulzů (M), počty hex.

Skutečný MZ-800 (2026-12-28) dal ve všech variantách 1024x stejný výsledek:

| Test | Pulz | Vektor | Návratová adresa |
|---|---|---|---|
| 0, 1 | `CALL` OUT2 = 1, `CALL` OUT2 = 0; PIO zakázané, povolené | 70h | 7088h |
| 2 | `OUT (0D7h),A`, NOP | 00h | 7087h |
| 3 | `OUT (C),D`, `OUT (C),E` (12 T) | 0B0h | 7088h |
| 4 | `OUT`, `LD A,n`, `OUT` (18 T) | 0B0h | 7088h |
| 5 | INT pustí PC2: `OUT (0D3h),A`, NOP | 00h | 7087h |

Procesor tedy žádost z `OUT` přijme až po následující instrukci, a to i když ji tato instrukce sama zruší. Kontroluje
`tests/mcp/test_ctc2_int_pulse.py`.
