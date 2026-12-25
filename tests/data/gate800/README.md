# gate800.mzf

Měřicí program pro MZ-800: co udělá zápis na 0E000h až 0E008h v režimu MZ-800 (zdroj `gate800.asm`).
Na skutečném MZ-800 (2026-12-25) vyšlo všech 15 řádků `OK`, tedy hodnoty ve sloupci `HY`: zápis se neprovede
a bit GATE0 přepnutí režimů přežije. Klávesa 2 je poslechová zkouška; na stroji bylo ticho při zeleném okraji.

Používá ho test `mcp_gate800`. Překlad: `pasmo --bin gate800.asm gate800.bin`, hlavička MZF 2000h / 2000h.
