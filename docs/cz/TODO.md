
# Plán dalších vlastností

- debugger: další varianty krokování v okně debuggeru - do dalšího řádku obrazu, do opuštění ROM, do návratu z podprogramu (přes MCP už jsou emu_step_out a emu_run_until_raster)
- LUA scripting
- sběrnice rozšiřujících jednotek (zatím jen MZ-700) i pro MZ-800 a MZ-1500
- možnost připojovat externí moduly/knihovny na IORQ
- Hledání referencí: kde všude se adresa čte (zápisy už ukazuje RAM Write Log)
- overlay menu: i zbývající nastavení hardwaru
- podpora gdb


## Emulace

- Řadič disket (FDC): v plánu je přiblížit emulaci co nejvíc skutečnému řadiči s mechanikou:
  - port 0DEh podle typu řadiče: na původním MZ-1E05 bit 0 přepíná záznam (0 = MFM, 1 = FM), na řadičích upravených na HD rychlost (0 = DD, 1 = HD); dnes emulátor hodnotu jen uloží
  - READY odvozené z indexových impulzů: disketa se musí točit, jinak řadič hlásí NOT READY
  - časování: roztočení motoru, krokování hlavy, otáčky diskety
  - INDEX a CRC tak, aby odpovídaly skutečnosti (dnes jsou bajty CRC v povelu READ ADDRESS vždy 0)
- MZ-700 NTSC (japonská verze): poloha obrazu v řádku, čekání při přístupu do VRAM a vstup čítače CTC0 jsou převzaté z MZ-1500, který má stejný krystal, čekací takt při čtení z monitorové ROM z evropského MZ-700; na japonském MZ-700 změřené nejsou. Monitorová ROM 1Z-009A je sestavená z verze 1Z-009B (MZ-1500) podle zveřejněného výčtu rozdílů, není to výpis ze skutečného počítače.
- Přesný takt: tempo emulace, živý zvuk, zachycení zvuku, výpisy a kazeta odpovídají krystalu skutečného počítače (PAL 50,036 snímku za sekundu, NTSC 59,923). Soubor AVI má záměrně dál hlavičku 50 nebo 60 snímků za sekundu (výška tónů v souboru o 1,3 centu níž u PAL a o 2,2 centu výš u NTSC); tempo a výšku skutečného počítače dává export volbou --clock crystal.
- Export videa bez --clock crystal: prolínačka, jejíž délka není celý počet snímků (například 15 ms nebo 175 ms při 50 snímcích za sekundu), překryje zvuk přesně o zadanou délku, ale obraz o celé snímky; konec obrazu a zvuku se tak může lišit nejvýš asi o půl snímku. Délka v celých snímcích (například výchozích 500 ms) je přesná a s --clock crystal se obraz i zvuk překrývají o stejný celý počet snímků.

### Čítač 8253: známé rozdíly proti skutečnému počítači

Čítač je opraven podle měření logickým analyzátorem na MZ-800. Dva případy se dál chovají jinak než skutečný čip, třetí bod se týká MZ-700 a MZ-1500:

- **Čtení čítače za běhu bez povelu zachycení.** Program může čítač číst dvěma způsoby: nejdřív poslat povel zachycení (hodnota se zmrazí a pak se v klidu přečte), nebo číst rovnou za běhu. Na skutečném počítači čtení za běhu občas vrátí nesmysl: CTC0 se mění 1,1 milionkrát za sekundu, čtecí pulz trvá 550 ns, hodnota se často změní uprostřed čtení a část bitů se přečte ze staré a část z nové hodnoty (naměřeno například F8h místo FBh). Emulátor vrací vždy čistou hodnotu. Pravidlo, kdy a jak se hodnota rozpadne, se z měření určit nepodařilo: rozpadlá hodnota přichází i tehdy, když během čtení žádná hrana hodin není, a jen část z nich je smíchání staré a nové hodnoty. Důsledek: program, který čte bez zachycení, běží v emulátoru spolehlivěji než na skutečném počítači. Programy, které zachycení používají, se neliší. K upřesnění by bylo potřeba měření i s datovou sběrnicí.
- **Dvoubajtový dělič přerušený řídicím slovem pro jiný čítač.** Šestnáctibitový dělič se zapisuje na dvakrát, dolní bajt a pak horní. Když na skutečném počítači mezi ty dva bajty přijde řídicí slovo pro jiný čítač (měřeno: dělič CTC0, řídicí slovo 54h pro CTC1), dolní bajt se ztratí: místo zapsaného děliče 0020h se CTC0 rozběhl s děličem mezi 13 a 255, v každém opakování jiným. Povel zachycení téhož čítače mezi bajty nevadí. Emulátor dělič nahraje správně, jako by řídicí slovo mezi bajty nebylo. Čím čip dolní bajt nahradí, není známo, a hodnota vypadá náhodně. Důsledek: program s touto chybou by na skutečném počítači hrál špatný tón nebo měl špatné časování, v emulátoru běží správně.
- **Fáze vstupních hodin čítače vůči obrazovému řádku.** Na MZ-800 je okamžik, kdy vstupní hodiny čítače CTC0 tiknou vůči řádku obrazu, nastavený podle měření. Na MZ-700 a MZ-1500 změřený není. Projevit se to může jen u programu, který se řídí polohou paprsku a zároveň nahrává dělič CTC0: nový dělič se pak může uplatnit o jednu periodu vstupních hodin (asi 1 mikrosekundu) jinak než na skutečném počítači.

### Neměřeno nebo vědomě ponecháno

Tyto rozdíly proti skutečným počítačům jsou známé. Buď je zatím nikdo nezměřil, nebo v emulátoru zůstávají záměrně.

- **Prodloužené zápisy na porty 0E0h a 0E4h (MZ-700 PAL a MZ-1500).** Na skutečném MZ-700 PAL trvá zápis na port 0E0h o 1 takt procesoru déle a zápis na 0E4h o 2 takty déle. Na MZ-1500 trvá o 1 takt déle zápis na 0E4h, zápis na 0E0h normálně. Měřeno bylo jen s připojenou kartou Unicard; emulátor tyto zápisy neprodlužuje. Pravděpodobně je prodlužuje karta, ne počítač (MZ-800 bez karty je neprodlužuje). Rozhodne měření bez karty.
- **Hlasová karta MZ-1M08 (MZ-1500).** Emulátor kartu neemuluje. Port 0E8h se chová podle schématu jako základní deska bez karty: bit 4 se čte jako 0. Na skutečném MZ-1500 to změřené není, ani hodnota ostatních bitů.
- **Paleta MZ-1500 po resetu.** Jakou paletu (port 0F1h) má skutečný MZ-1500 po zapnutí a po resetu, změřené není. Emulátor ji po resetu nastaví na identitu (položka i = barva i); standardní IPL zapisuje identitu i sám. Rozdíl by byl vidět jen u programu, který se spustí bez IPL a paletu nezapíše.
- **Útlum kanálů PSG.** Hlasitost kanálu PSG se nastavuje čtyřmi bity útlumu. V emulátoru mají přesně 2, 4, 8 a 16 dB podle katalogového listu, na skutečném MZ-800 naměřeno 1,89, 3,96, 7,75 a 16,11 dB. Rozdíl je nejvýš 0,25 dB.
- **Kanál PSG s děličem tónu 001h.** Skutečný čip vydává obdélník 110,8 kHz, který za výstupní propustí působí jako stálá úroveň asi poloviční výchylky (0,49); takto se přehrávají vzorky. Emulátor obdélník negeneruje a vydává rovnou tuto stálou úroveň.
- **Výstupní propust.** Na skutečném MZ-800 závisí propust na poloze knoflíku hlasitosti a zvuk dál mění zesilovač a reproduktor. Emulátor má (volba Hardware output filter) pevnou propust prvního řádu se zlomem 346 Hz, změřenou při hlasitosti na maximu; zesilovač a reproduktor nemodeluje.
- **Zvuk MZ-1500 a MZ-700.** Na MZ-1500 jsou výstupní propust a střídavé vazby převzaté z MZ-800, změřené nejsou. Zvuk samostatného MZ-700 změřený není vůbec: že výstup nemá propust, vychází ze schématu, a střídavá vazba, která brání lupání při stálé úrovni, je pomůcka emulátoru, ne vlastnost počítače.
- **Kazeta: délky pulzů zapisovaných z ROM.** Délky pulzů, které na pásku zapisují rutiny ROM MZ-700 a MZ-1500, na skutečných počítačích změřené nejsou. V emulátoru vycházejí z běhu ROM s čekacím taktem při čtení z monitorové ROM, který změřený je.
