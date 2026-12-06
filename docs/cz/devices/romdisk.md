# ROM Disk - uživatelská dokumentace

ROM Disk je kazeta s pamětí SRAM nebo ROM se sekvenčním přístupem (v literatuře
také "SRAM disk", kód zařízení `RD:` v monitoru). Emulátor ji má jen pro
**MZ-800** (podklady emulátoru tyto porty pro kazetu uvádějí jen u MZ-800;
na MZ-700 a MZ-1500 zůstává RAM disk MZ-1R18 i s typem ROM). Menu
**HW & Devices > ROM Disk**.

## Porty

| Port (báze 0F8h) | Port (báze 0A8h) | Směr | Funkce |
|------------------|------------------|------|--------|
| 0F8h | 0A8h | IN | REWIND - ukazatel na začátek |
| 0F9h | 0A9h | IN | bajt na ukazateli, ukazatel + 1 |
| 0FAh | 0AAh | OUT | zápis; u ROM bez účinku, ukazatel + 1 |

Bázi volí na skutečné kazetě propojka (**Port Base** v menu). IPL ROM po
resetu zkouší kazetu **jen na bázi 0F8h**; na bázi 0A8h program spustí až
příkaz monitoru `EB` (monitor zkouší obě báze, nejdřív 0F8h).

## Stavy

| Stav | Co je na portech |
|------|------------------|
| **Disconnected** (výchozí) | nic: porty 0F8h až 0FAh patří RAM disku MZ-1R18 (je-li připojený), jinak se čte stav sběrnice |
| **Connected** | obraz uživatele jen pro čtení (**ROM Disk File...**), na zvolené bázi |
| **Unicard** | zavaděč karty Unicard s firmwarem 0.37 (viz [unicard.md](unicard.md), Zavedení manažeru) |

Na bázi 0F8h má ROM Disk přednost před RAM diskem MZ-1R18: dokud je ROM Disk
připojený, MZ-1R18 na 0F8h až 0FAh není a zůstává jen na 0E9h až 0EBh.
Ve stavu **Unicard** dostane porty karta a za ní, jako dřív, MZ-1R18.

Stav **Unicard** jde zvolit jen s připojenou kartou Unicard, jejíž firmware
zavaděč má (0.37), jinak je zašedlý. Bez tohoto stavu karta na porty 0A8h,
0A9h ani 0F8h až 0FAh nesahá a manažer se zavádí z Quick Disku (RESET a Q).

## Obraz

Obraz je libovolný soubor; emulátor ho jen čte a nikdy do něj nezapisuje.
Použije se nejvýš prvních 64 KB (ukazatel je v emulátoru 16bitový; šířku
ukazatele ani velikost skutečných kazet podklady emulátoru neuvádějí, jde
o volbu emulátoru). Za koncem souboru se čte FFh. Soubor, který nejde
přečíst, emulátor ohlásí a obraz zůstane prázdný (FFh). Obraz se znovu
načte při volbě souboru, při startu a při přepnutí do stavu Connected.

## Automatické zavedení po resetu

IPL ROM MZ-800 po resetu zkouší postupně disketu, ROM Disk (jen na 0F8h)
a Quick Disk. ROM Disk zavede sám, když:

- IPL nenajde řadič disket (řadič FDC odpojený, nebo s kartou Unicard
  zapnutá volba **Hide empty floppy drive A from IPL** a prázdná mechanika
  A); jinak IPL nejdřív zkusí disketu a skončí v menu;
- **bajt 0 obrazu je 0A5h**: IPL přítomnost kazety ověřuje zápisem 0A5h na
  pozici 0 a zpětným čtením, a do ROM zápis neprojde.

Obraz má tvar, který čte a zapisuje monitor (`ES`, `EB`): 9bajtová hlavička
a hned za ní data.

| Offset | Délka | Obsah |
|--------|-------|-------|
| 0 | 2 | délka dat (FSIZE); dolní bajt musí být 0A5h |
| 2 | 2 | adresa zavedení |
| 4 | 2 | adresa spuštění |
| 6 | 2 | součet dat = počet jedničkových bitů v datech (16 bitů) |
| 8 | 1 | součet hlavičky = počet jedničkových bitů v bajtech 0 až 7 |
| 9 | FSIZE | data |

Program jiné délky je potřeba doplnit, aby dolní bajt délky byl 0A5h.

## Snapshot a záznam vstupů

Snapshot nese stav, bázi, ukazatel a cestu souboru. Obraz je médium
počítače, na kterém emulátor běží (jako u Quick Disku): načtení snapshotu
obraz nemění, a když se cesta ve snapshotu liší od zvoleného souboru,
ukáže to zpráva po načtení. Nastavení v INI načtení snapshotu nemění.

Za záznamu a přehrávání vstupů ROM Disk měnit nejde.

Starší snapshot (bez ROM disku) se načte jako dřív: s kartou Unicard
0.37 a zapnutým zaváděním kartou (dřívější volba `boot_srom`) dostane ROM
Disk stav Unicard, jinak Disconnected. Starší snapshot s RAM diskem MZ-1R18
typu ROM běží s tímto typem beze změny.

## Převod staršího nastavení

- MZ-1R18 s typem **ROM Disk** (INI `[RAMDISK] mr1r18_type = ROM`): typ ROM
  u MZ-1R18 na MZ-800 už není (MZ-700 a MZ-1500 ho mají dál, ROM Disk tam
  není). Připojený MZ-1R18 s tímto typem se při startu převede na
  **Unbacked RAM Disk** (`STANDARD`) a jeho soubor dostane ROM Disk ve stavu
  Connected na bázi 0F8h. Obsah souboru je pak vidět jen přes porty 0F8h až
  0FAh (dřív i přes 0E9h až 0EBh).
- Karta Unicard s volbou **Load manager after reset (SROM)** (INI
  `[UNICARD] boot_srom = 1`): převede se na ROM Disk ve stavu Unicard
  a zapne se **Hide empty floppy drive A from IPL**, takže karta zavádí jako
  dřív. Klíč `boot_srom` emulátor dál ukládá se stejnou hodnotou jako stav
  Unicard, aby starší verze s novým INI zaváděly stejně.

Převod platí jen pro INI bez klíče `[ROMDISK] state`; s ním rozhoduje on.

## MCP

- `emu_settings_set` / `emu_settings_get`: `ROMDISK/state`
  (`DISCONNECTED`, `CONNECTED`, `UNICARD`), `ROMDISK/base` (`F8`, `A8`),
  `ROMDISK/filepath`. `UNICARD/boot_srom` zůstává jako starší alias stavu
  Unicard (true = Unicard, false = Disconnected, je-li stav Unicard).
- `emu_media_state`: objekt `romdisk` se stavem, bází, cestou, počtem
  načtených bajtů a ukazatelem.

## Referenční INI klíče

| Klíč | Hodnoty | Výchozí |
|------|---------|---------|
| `[ROMDISK] state` | `DISCONNECTED`, `CONNECTED`, `UNICARD` | `DISCONNECTED` |
| `[ROMDISK] base` | `F8`, `A8` | `F8` |
| `[ROMDISK] filepath` | cesta k obrazu (relativní vůči adresáři konfigurace) | prázdná |
