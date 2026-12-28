# Logika přerušení Z80 PIO

`pio_int.mzf` (zdroj `pio_int.asm`, sjasmplus, vložený soubor z `../im2_vector/`; zavádí se a startuje na 2000h) projde 40 krátkých
scénářů zápisů do Z80 PIO, každý 256x, a v kontrolních bodech zapíše, které přerušení přišlo: A nebo B = vektor brány, X = přerušení,
na které PIO neodpovědělo, - = nic. Scénáře popisuje zdroj.

Na skutečném MZ-800 (2026-12-28, dvě spuštění, bez tiskárny) vyšel každý scénář 256x stejně. Naměřené výsledky má
`tests/mcp/test_pio_int.py`, který s nimi srovnává emulátor. Nejdůležitější:

- Žádost vzniklá při zákazu (03h) se projeví po 83h, i když podmínka mezitím zanikla. Smaže ji řídicí slovo s bitem 4.
- S funkcí OR nepřijde další přerušení, dokud nejsou v klidu všechny sledované bity.
- Žádost, která během obsluhy vznikne i zanikne, se ztratí.
- Opuštění režimu 3 s funkcí OR vyvolá falešné přerušení na bráně A, na bráně B ne.
- Brána A přeruší rozběhnutou obsluhu brány B, opačně ne.

`pio_int2.mzf` (zdroj `pio_int2.asm`) je doplněk s 23 scénáři, změřený týž den stejným způsobem:

- Čekající žádost přežije i změnu funkce AND/OR, úrovně a opakované nastavení režimu 3.
- RETI ukončí obsluhu brány B, i když žádost brány A teprve čeká na přijetí.
- Falešné přerušení brány A přijde při přechodu z režimu 3 s funkcí OR do režimu 0, 1 i 2.
