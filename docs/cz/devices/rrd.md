# RRD 1.1

V MZ-800 vyberte **Devices → Memory Disk → RRD 1.1** ve stejném seznamu
jako MZ-1R18 a Pezik. Pod ním se zobrazí nastavení RRD. **New Image…**
vytvoří obraz všech čtyř čipů a připojí jej. **Mount Image…** a **Re-Mount…**
otevírají existující obraz. **Save now** uloží změny z režimu Cached, stejně
jako bezpečná výměna obrazu nebo ukončení. Při chybě zápisu zůstávají změny
v paměti. **Discard changes** umožňuje změny pouze v paměti a **Write-protected**
blokuje zápisy z hostovaného stroje. **Save Copy As…** uloží RAW kopii.
Úplný export z disku bez souboru zároveň připojí nový soubor jako zálohu.
Přímý hostitelský zápis se pro RRD nepoužívá.

| RAW obraz | Velikost v bajtech | Fyzické pořadí |
|---|---:|---|
| Jeden čip | 524 288 | Vybraný IC10, IC11, IC12 nebo IC13 |
| Celá SRAM | 1 572 864 | IC10, IC11, IC12 |
| Celá deska | 2 097 152 | IC10, IC11, IC12, IC13 |

Pořadí RAW je konvence emulátoru nezávislá na jumperech. Do mechaniky se
připojuje úplný obraz. **Import RAW…** vymění vybranou část podle přesné
délky. Nové SRAM i Flash začínají na `FFh`. Import IC13 je vložení
fyzického obsahu Flash. Zápis z programu Z80 prochází příkazovým automatem.

## Dekódování podle schématu

V archivu RRD rev. 1.1 používá IC8 (74LS138) A5–A7 na pinech 1–3.
Výstup Yx vybere JP3, pokud A2=0, A3=1 a vstup A4U=0. IC6 má na pinech
1–3 signály A0, A1 a WR/. N$3 (IC8/JP3), IORQ/ a M1/ na jeho
pinech 4–6 povolují dekódování jen při běžném I/O cyklu. Základní
port má dolní bajt `20h × x + 08h`. Při JP1 nastaveném na zem se přidá
alias s bitem A4=1.

| Offset | OUT, IC6 Y0–Y3 | IN, IC6 Y4–Y7 |
|---:|---|---|
| 0 | D0 do latch IC9.2, je-li volný | Vynuluje všech pět čítačů, latch zůstane |
| 1 | D0–D3 načtou bity čítače 16–19 | Čte data a inkrementuje |
| 2 | Zapíše data a inkrementuje | Čte data a inkrementuje |
| 3 | D0–D7 a A8–A15 načtou bity čítače 0–15 | Bez účinku, sběrnice není řízena |

IC7 spojuje IC6 Y2, Y5 a Y6 do N$6 a přes N$38 povoluje IC14. IC9.1
vzorkuje N$6 hodinami BUS0. Návrat Q/ do jedničky po datovém cyklu
inkrementuje IC2–IC5 a s kaskádou JP10 i IC1. Data se přenášejí na
předchozí adrese. A19 (N$9) a zvolená polarita latch (EEE) vybírají
`IC14.Y[(EEE << 1) | A19]`. Na všech čipech jsou AA0–AA18. Datový cyklus
inkrementuje i při ochraně proti zápisu nebo při neosazeném výběru.

| Jumper | Funkce a polohy |
|---|---|
| JP1 | 1–2 testuje A4=0. 2–3 připojí A4U k zemi a povolí oba rozsahy. |
| JP2 | Otevřený dovolí zápis latch D0. Nasazený drží PRE/ nízko a Q=1 po uvolnění resetu. |
| JP3 | Výběr IC8 Y0–Y7. Páry 15–16 až 1–2 postupně odpovídají Y0 až Y7. |
| JP4–JP7 | Výběr IC14 pro IC10–IC13. Páry 7–8, 5–6, 3–4, 1–2 znamenají Y0, Y1, Y2, Y3. Otevřený nechá čip nevybraný. |
| JP8 | 1–2 připojí Q latch, 2–3 Q/. |
| JP9 | Připojuje VBATT k zemi pro režim bez zálohy. V emulátoru volba zálohy určuje zachování SRAM při vypnutí RRD. |
| JP10 | 1–2 přivede carry z IC5 do IC1. 2–3 přivede HIGH, čítač se pak přetáčí jen v dolních 16 bitech. |
| JP11 | Při nasazení drží CLR/ latch v nule. Otevřený používá RESET/ z ADM691. Současný trvalý preset a clear se odmítá. |
| JP12 | Zapojení bateriové větve přes R3 a diody, bez samostatného digitálního účinku. |

Otevřený výběr dekodéru nebo plovoucí signál bez definované logické úrovně
se nesimuluje. Duplicitní IC14 výstup pro dva čipy se odmítá. **Předběžný
profil** vychází z propojek zakreslených ve schématu. Používá JP3=Y7,
aliasy E8–EB a F8–FB, normální polaritu latch, JP10 na HIGH a mapu Y0–Y3
v pořadí IC10–IC13. Osazení konkrétní desky nebylo ověřeno.
RRD má přednost před překrývajícími se porty MZ-1R18 a
Pezik. Další aktivní periferie mají přednost před RRD a překryv se zobrazí
v menu. Přepnutí typu z menu nejprve uloží změny dosavadního uživatelského
disku. Cesty k obrazům, velikosti a nastavení předešlého typu se zachovají.

## Flash, reset a diagnostika

ADM691 chrání zápis přes CEIN/CEOUT (WR/ → WEC/) a výběr přes LOW LINE.
Reset CPU není připojen k čítačům ani automatu Flash. **Power cycle RRD**
obnoví logiku desky, ukončí případnou nedokončenou operaci a ponechá Flash.
SRAM zůstane jen při zapnuté záloze. Model nepočítá nabíjení baterie,
napěťové přechody ani dílčí fyzické poškození při výpadku napájení.

V nabídce RRD lze zvolit **Flash device**. Úspěšná změna obnoví
příkazový automat a ponechá obsah obrazu. Probíhající operace nebo chyba
uložení změně zabrání.

| `[RRD11] flash_type` | Čip IC13 | ID | Mazací sektory | Odemykací adresy |
|---|---|---|---|---|
| `am29f040` (výchozí) | AMD Am29F040 | 01/A4 | 8 × 64 KiB | 5555/2AAA, A0–A14 |
| `mx29f040` | Macronix MX29F040 | C2/A4 | 8 × 64 KiB | 555/2AA, A0–A10 |
| `sst39sf040` | SST39SF040 | BF/B7 | 128 × 4 KiB | 5555/2AAA, A0–A14 |

AMD a Macronix umožňují vybrat více sektorů a pozastavit mazání.
SST přijímá jeden sektor na příkaz a při čekání používá DQ7/DQ6.
Časování i omezení modelu jsou v [anglické dokumentaci](../../en/devices/rrd.md).

Konfigurace je v sekci `[RRD11]`. Pro spuštění z příkazové řádky lze
předat vlastní INI přes `--config` s položkami `enabled=1` a
`filepath=C:/cesta/disk.rrd`. Hodnota `jp3` je 0–7, `chip_map` ukládá
čtyři tříbitové volby výstupu v pořadí IC10 až IC13 (4 = rozpojeno).
`options` v bitech 0–5 odpovídají aliasu A4, presetu, inverzi latch,
kaskádě, clear a záloze. Starší konfigurace nechávají RRD vypnuté.

Debugger a MCP zpřístupňují čtyři fyzické oblasti `rrd_chip` pro čtení.
V okně **Memory Disk State** je stav RRD pod přehledem ostatních disků.
V **Memory Browser → RRD 1.1** lze vybrat IC10–IC13 a číst jejich obsah.
`media_state.rrd11` vrací mapu, čítač, latch, kapacitu SRAM a podrobnosti
o Flash v objektu `flash`. Profil lze přes MCP nastavit klíčem
`RRD11/flash_type`. Obraz RAW lze vložit a vysunout přes
`media_insert` a `media_eject` se slotem `rrd11` a cestou k souboru.
Čtení portu debuggerem čítač neposouvá. Snapshot nese profil, obsah všech
čipů a rozpracovanou operaci. Stav RRD ze snapshotu v1 se načte jako AMD.
Obnovený obsah je oddělený od dříve připojeného souboru.

UNIUTIL dokumentuje stránku a banky o 64 KiB. Jeho logický dump závisí na
mapě konkrétní desky a jeho automatický převod se nenabízí. Kompatibilitu
s ovladačem CP/M 4.2 a skutečnou deskou je třeba ověřit na pracovních kopiích.

Podklady zahrnují `zal_ramdisk_v33.pdf`, `netlist.txt` a `pinlist.txt`
z uživatelského archivu, [AMD Am29F040, tab. 5](https://robotics.ee.uwa.edu.au/eyebot5/doc/DataSheets/29F040.pdf#page=8),
[Analog Devices ADM691](https://www.analog.com/static/imported-files/Data_Sheets/ADM690_691_692_693_694_695.pdf)
a [UNIUTIL](https://www.sharpwiki.cz/doku.php?id=unicard%3Auniutil).

## Konfigurace přes MCP

Pozastavte MZ-800 příkazem `emu_pause`. Nastavte `RRD11/enabled=1` nebo
vložte RAW přes `emu_media_insert(slot="rrd11", path=..., ro=True)`.
Například `emu_settings_set(key="RRD11/jumpers", value="default")` obnoví
jumpery bez změny typu IC13. Pro atomický zápis všech poloh použijte
desítkové `jp3,options,chip_map`. V mapě jsou čtyři 3bitová pole IC10 až
IC13 od nejnižších bitů. Hodnoty 0–3 vybírají Y0–Y3, 4 znamená neosazený
nebo nezapojený čip. Stejné hodnoty přijímají jednotlivé klíče
`RRD11/jp4` až `RRD11/jp7`. JP3 má rozsah 0–7. U JP1 a JP8 znamená 1
alias A4, respektive obrácení latch, u JP2 a JP11 vynucení preset/clear,
u JP9 zálohování SRAM a u JP10 zapojení kaskády čítače. JP12 vrací
`unmodeled`, protože nemá samostatný digitální účinek.

Změna jumperů resetuje příkazový automat a adresové registry RRD,
obsah pamětí zachovává. Duplicitní výběr čipu, současný preset a clear
nebo rozpracovaná operace Flash změnu odmítnou. Kolize s jinými
periferiemi jsou povolené. `emu_media_state` je uvede v `rrd11.conflict`
a u každého portu ukáže dekódované a efektivní směry. Stav dále obsahuje
logickou banku, offset v čipu a číselný stav Flash automatu.
