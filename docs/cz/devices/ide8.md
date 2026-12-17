# IDE8 - uživatelská dokumentace

IDE8 je řadič dvou pevných disků IDE na portech 78h až 7Fh. Menu
**HW & Devices > IDE8**, sekce INI `[IDE8]`, v MCP slot `ide8` (Master).
Bez připojeného disku řadič na sběrnici není.

## Obrazy disků

| Položka menu | Co udělá |
|--------------|----------|
| **IDE8 Master**, **IDE8 Slave** | připojí disk s naposledy zvoleným obrazem, nebo ho odpojí |
| **Set HDD0 Image...**, **Set HDD1 Image...** | zvolí obraz a připojí ho (jen u odpojeného disku) |

Obraz je prostý sled sektorů po 512 bajtech. Výchozí soubory jsou
`hdd0-mz800.img` a `hdd1-mz800.img` (podle počítače) ve složce konfigurace.
Zápis programu jde rovnou do souboru, pracujte tedy s kopií obrazu, na kterém
vám záleží.

- **Nový obraz** vznikne, když disk sami připojíte nebo zvolíte soubor, který
  neexistuje. Je prázdný a roste podle zápisů programu. Čtení za koncem obrazu
  vrátí nuly a soubor nezvětší.
- **Chybějící obraz** emulátor při startu ani po přehrání záznamu vstupů
  nezaloží: disk zůstane odpojený, emulátor to ohlásí a vaše volba v INI
  zůstane.
- Disk nad malým obrazem má 1 024 000 sektorů (500 MB), dál program nedosáhne.
  Z většího obrazu je přístupný celý.

## Ochrana proti zápisu

Obraz se otevře jen pro čtení, když do souboru už zapisuje jiné médium (viz
README.md, oddíl Jeden soubor, jeden zapisovatel) nebo když do něj počítač
zapisovat nedovolí. Menu pak u jména ukazuje **(read-only: file in use)** nebo
**(read-only: file not writable)**, totéž je v okně IDE8 State. Zápis programu
skončí chybou (stav 61h). Ochrana trvá do odpojení disku.

Po přehrání záznamu vstupů je disk chráněný, dokud stroj neresetujete, menu
ukazuje **(read-only: after input replay)**. Dřív ochranu zrušíte volbou
**Allow Writing to HDD0** nebo **Allow Writing to HDD1**, která se v menu
objeví (viz [replay.md](../replay.md), oddíl Média).

## Adresování

Registr 7Eh vybírá disk a způsob adresování: CHS (sektory od 1) nebo LBA
(sektory od 0). Počet sektorů 0 znamená 256. Adresa mimo disk a odpojený disk
skončí chybou a žádný sektor se nezmění.

**Obraz naplněný v režimu LBA verzí 2.0.8 nebo starší:** tyto verze četly
a zapisovaly v LBA o sektor vedle, sektor *n* je v takovém obraze na místě
*n* - 1. Program, který disk adresuje v LBA, po změně svá data nenajde.
Obraz opravíte tak, že před něj vložíte 512 nulových bajtů:

```bash
head -c 512 /dev/zero | cat - stary.img > novy.img
```

Zápis do sektoru 0 v LBA tyto verze uložily jinam a přepsaly tím cizí sektor.
Jeho původní obsah vložení 512 bajtů nevrátí.

Obrazů naplněných v CHS se to netýká. Pracujte s kopií.

## Snapshot a záznam vstupů

Snapshot nese stav řadiče a cesty k obrazům, **ne obsah disků**. Disk zůstane
připojený, jen když v něm byl i při uložení a je v něm právě tentýž soubor.
Jinak se odpojí a zpráva po načtení ho vyjmenuje; rozdělaný zápis programu by jinak skončil
v jiném obraze. Vaše volba v INI se nemění, disk připojíte znovu v menu.

Záznam vstupů obsahuje i obrazy disků, pokud se všechna média vejdou do 64 MB.
Větší obraz se uloží jen jako otisk a emulátor to při startu záznamu ohlásí:
k přehrání potřebujete obraz přesně v tom stavu, v jakém byl na začátku. Když do
něj program během záznamu zapíše, je pozdě, proto soubor zkopírujte hned. Viz
[replay.md](../replay.md), oddíl Média.
