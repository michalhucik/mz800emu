# Audit hardwaru forku mz800emu

Výchozí stav `20cda07c`. Do místních souborů je zapracováno šest upstream commitů z rozsahu `52f14af5..ea305d08`. Zahrnují řízení externího magnetofonu, převíjení, polaritu WAV, částečné krajní řádky obrazu a model časovače 556. Verze forku je `2.1.0`, odvozená ze společných konstant pro GUI a CLI.

## WD1773 a WD279x

Western Digital uvádí softwarovou kompatibilitu WD1773 s WD1793-02. WD2791, WD2793, WD2795 a WD2797 sdílejí tradiční formát příkazů, ale liší se i uvnitř této rodiny. Pro připojení SFD800 jsou rozhodující konkrétní piny a časování WD1773. [WD1773, Western Digital Storage Products Handbook](https://www.bitsavers.org/components/westernDigital/_dataBooks/wd1984storageProducts_01.pdf#page=77), [WD279x, datasheet Western Digital](https://www.onasticksoftware.co.uk/dragon/wd2797.pdf).

| Oblast | WD1773 a deska SFD800 | WD279x a odpovídající část emulace |
| --- | --- | --- |
| Registry a stav | Čtyři registry. Význam stavových bitů se mění podle typu příkazu. Deska invertuje data a připojuje registry na D8–DB. | Společný formát registrů a skupin příkazů. Výsledek stavu, přechody BUSY a časování testovat pro každý profil. Invertování na SFD800 patří adaptéru desky. |
| STEP, SEEK a RESTORE | Vlastní plán kroků a doby 6/12/20/30 ms v emulovaném profilu. Force Interrupt ruší budoucí kroky. Již vydaný impuls zůstává provedený. | WD279x má vlastní sazby a volbu hodin pro mechaniku. Aktuální implementace Sharp zachovává svoji dřívější cestu obsluhy. |
| Hodiny, hustota a hlavy | SFD800 dělí 16 MHz na 8 MHz u WD1773. Latch DE volí DDEN, DD přepíná stranu mechaniky. Oddělovač dat je součástí WD1773. | Datasheet WD279x dokumentuje vlastní zapojení oddělovače včetně externích analogových součástí. Varianty 2791/2793 mají volbu 5/8; 2795/2797 mají výstup pro výběr strany. Vstupy k mechanice patří konkrétní desce. |
| Motor, READY, INDEX a head load | Motor ovládá latch DC, READY je vedený z konektoru mechaniky na READY/ENP čipu. Chybí samostatný výstup HLD typu WD279x. Profil emuluje periodický INDEX a odvozuje READY z mechaniky a média. | WD279x má signály pro obsluhu hlavy; konkrétní zapojení závisí na desce. Model READY SFD800 aproximuje rozběh, skutečné hrany a případné zpoždění mechaniky vyžadují měření. |
| DRQ, INTRQ a Force Interrupt | Během přenosu je DRQ časované, zmeškaný bajt může způsobit Lost Data. INTRQ a DRQ nejsou na desce připojeny k Z80. Force Interrupt má samostatnou obsluhu včetně indexu a hran READY. | Samotné signály mají obdobné názvy. Stávající Sharp/HD profily mají vlastní způsob obsluhy a doručení signálu. |
| Sektory, CRC a formát | WD1773 po posledním bajtu Read Sector ponechává BUSY přes kontrolu CRC. Read Track syntetizuje stopu a Write Track validuje zápis před změnou DSK. | Lze sdílet prolínání dat z DSK, CRC a dekódování deskriptorů. Reálné mezery, slabé bity, chybějící hodinové impulsy a libovolné fyzické CRC nelze plně reprezentovat sektorovým DSK. |

Schéma, GAL a průchod signálů shrnuje [SFD800](../en/devices/sfd800.md). Jsou doložené FM/MFM a obrazy DD, včetně 320 a 720 kB. Příznak HD u WD279x a velikost souboru samy o sobě neurčují podporu HD na desce.

Při srovnání stejným programem Z80 oba emulované řadiče vrátily shodných 256 bajtů sektoru. Bezprostředně po posledním bajtu byl STATUS u WD1773 `01h` (BUSY), u stávajícího profilu WD279x `00h`. Jde o výsledek měření emulovaných profilů. Věrnost časování původního WD279x na desce Sharp by vyžadovala samostatné měření.

**Rozhodnutí.** Příkazový automat WD1773 je v `wd1773.c` a formátování a syntéza stopy v `wd1773_track.c`. WD1773 obsluhuje registr DATA, CRC a přechody mezi sektory přímo. Pro hledání polí a zápis používá fyzickou polohu hlavy bez dočasného přepisu registru TRACK. `fdc_media.c` sdílí práci s mechanikou a obrazy DSK. Zapojení desky zůstává v `sfd800.c`.

Společná reprezentace registrů, bufferů a časovaného stavu zachovává stávající formát snapshotu i rozhraní debuggeru. Při víceblokovém čtení se do snapshotu během CRC ukládá i připravený následující sektor. Regrese SFD800 ukládá právě tento stav a po načtení kontroluje obsah obou sektorů a Force Interrupt. WD279x zachovává svůj příkazový automat a přechody při čtení STATUS.

## RRD 1.1

| Oblast | Doložené chování | Ověření a omezení |
| --- | --- | --- |
| JP1–JP12 a dekódování | Sběrnice, porty, latch, inkrementace a výběr čipu podle schématu RRD rev. 1.1 a archivních `netlist.txt` / `pinlist.txt`. | `rrd-core` ověřuje aliasy, neplatná nastavení, přenos přes hrany čítače a mapování. Výchozí profil jumperů zůstává předběžným nastavením desky. |
| Kapacita a otevřená sběrnice | Latch a 20bitový čítač vybírají fyzický IC. Nepřipojený IC nedodá data, průběh dekódovaného cyklu a čítače zůstává. RAW má pořadí IC10–13 a 2 MiB. | Testy pokrývají 512/1024/1536 KiB SRAM, chybějící Flash, různá mapování a čtení bez vedlejšího účinku. |
| IC13 | AMD 01/A4, Macronix C2/A4 a SST BF/B7. Poslední profil má 128 sektorů po 4 KiB, bez suspend a časového okna pro výběr dalších sektorů. | Testy pokrývají odemykání, ID, programování, polling, sektorové a celkové mazání a hranice mapy sektorů. U suspend a výpadku napájení jde o funkční model. Analogový průběh napájení ADM691 a částečné poškození při výpadku nejsou simulované. |
| Ochrana, přepnutí a snapshot | Ochrana zápisu platí na úrovni obrazu. Změna profilu zachovává data, čeká na klid Flash a respektuje bezpečné uložení. | Test MCP načte starý snapshot v1 jako AMD, obnoví rozpracované mazání SST sektoru 127 a ověří RAW a ochranu zápisu. |

Revize datasheetů, ID, masky a formáty snapshotů jsou v [RRD 1.1](../cz/devices/rrd.md).

## MCP a regrese

Názvy v tabulce odpovídají příkazům JSONL emulátoru. Python wrapper stejné operace zpřístupňuje jako nástroje `emu_*` a stavové zdroje.

| Funkce | GUI / INI / CLI | Headless a MCP | Stav, snapshot a test |
| --- | --- | --- | --- |
| RRD 1.1 | Memory Disk → RRD 1.1 → Flash device; `[RRD11] flash_type`. | `settings_get/set` s klíčem `RRD11/flash_type`; `media_insert` s `slot="rrd11"`, `path`, volitelně `ro` a `discard_unsaved`; `media_eject` s týmž slotem a volbou discard. | `media_state.rrd11.flash`, `sram_bytes`, `regions_list` / `region_read` pro `rrd_chip`, porty přes `watch_eval`. Snapshot v2, v1 kompatibilní, zápis nastavení a výměna média chráněny během replay. `rrd-core`, `mcp_rrd11`. |
| SFD800, DD a oprava DSK | Volba řadiče v GUI, `[FDC] controller=SFD800`, `--fdc-controller=sfd800`, tolerance podle INI. | Stávající `media_insert/eject` na `fdc0_fd0` až `fdc0_fd3`; `get_periph_wd1793` a `emulator://periph/wd1793`. Profil se volí při startu. | Společná politika uchování obrazů; profil, transfer a rozpracovaný příkaz ve snapshotu. `sfd800_board`, `mcp_sfd800` ověřují Seek/Force, CRC, Lost Data, formát a další příkazy z pohledu Z80, včetně geometrie 720 kB. |
| LEP a L16 | Přehrávání a nahrávání v existujícím Virtual CMT, CLI `--cmt`. | `cmt_open` s `path`, `cmt_transport`, `cmt_record`, `cmt_load_directly`; `media_insert` se slotem `cmt`. | Stejná pásková a monitorová cesta jako jiné formáty. `mcp_cmt_record` pokrývá import, export, snapshot a replay. `mcp_cli_cmt` ověřuje boot ROM. |
| QD a QDF, Mount / Re-Mount | Quick Disk; formát podle obsahu a přípony; běžná ochrana zápisu a režim uložení. | `media_insert/eject` se slotem `qd` a volbou discard; `get_periph_qd`; `media_state`. | Bezpečná výměna ponechá staré médium při odmítnutí nového. Testy `mcp_qd_external_write`, `mcp_mz1500_qdf` a `mcp_replay_qdf` pokrývají zápis, nové načtení, ochranu a replay. |

CMT reprodukce: syntetická hlavička MZF s programem `18 FE` na adrese `1200h`, přehraná z MZT, exportovaného WAV a pulzů zaokrouhlených na pravidla LEP/L16. Ve všech osmi kombinacích formátu a režimu (MZ-800 se SW1 v poloze MZ-700 nebo MZ-800) ROM načetla `18 FE` a zastavila se na exec breakpointu `1200h`. U vzorků `MZ-1Z016.lep`, `MZ-1Z016.l16`, `antiriad.l16` a `Barbarian2.l16` proběhl zkušební start v obou režimech bez pádu procesu. Pokusy se vzorky sledovaly pouze stav pásky a PC po 70 s. K ověření hry po načtení by byl potřeba očekávaný výsledek pro konkrétní nahrávku, ROM a postup. Není z toho odvozena funkční oprava CMT.

DSK vzorky: Z80 přes SFD800 přečetl první běžný sektor z `CPMv41 Hry COM A.dsk`, `FLAPPY 1.0A.dsk`, `generatedCOM.dsk` a `RTK2.DSK`. Obsah souhlasil s obrazem. `AFTER-2_bootable.dsk` potřebuje již dostupný tolerantní režim, protože mimo jiné všech 18 deskriptorů první stopy uvádí délku 0 pro celkem 9 216 bajtů dat. Po zapnutí tolerance sektor 1 souhlasil s obrazem a zdrojové soubory zůstaly bajtově stejné. Jde o regresi mountu a čtení sektoru, boot každého obrazu a chování na fyzické desce tento běh neověřuje.

Výchozí výběr `ctest --test-dir build -R "rrd|sfd800|cmt|qd" -LE full --output-on-failure -j8` prošel v 60 z 61 případů. Test QDF chybně čekal prázdnou mechaniku při startu MZ-1500 s vloženým zavaděčem. Finální rozšířená sada `-R "rrd|sfd800|fdc|dsk|cmt|qd|cursor_blink|version_cli|mcp_server_stdio|mcp_dispatch"` prošla v 72 z 72 případů. Test ochrany DSK ověřuje zápis sektoru z reálného kódu Z80 na WD279x místo očekávání automatické opravy vadného obrazu. Sada zahrnuje MCP přes PIPE i TCP. Všechny čtyři varianty se sestavily také bez debuggeru a MCP. Ruční kontrola českého GUI a fyzické měření signálů zůstávají otevřené.

Pro případné upstream návrhy dávají smysl oddělené změny Flash jádra a testů, formátu snapshotu a konfigurace, UI a lokalizace, rozšíření MCP a samostatná změna verze forku.

## MCP rozšíření nad 7d6bb3a6

Zachováno je stávající rozhraní `settings_get/set`, `media_state`,
`media_insert/eject`, `regions_list/region_read` a zdroj
`emulator://periph/wd1793`. Nové jsou klíče a stavová pole v těchto
rozhraních. Python wrapper předává požadavky stejnou cestou jako ostatní
nastavení. Formát snapshotů a oddělení příkazových automatů se nemění.

| Oblast | Výsledek | Ověření a omezení |
| --- | --- | --- |
| MCP přes stdio | PASS | Test čte atomický stav jumperů, odmítá JP3 mimo rozsah a čte seznam řadičů ze stávajícího zdroje FDC. Doplněné i dosavadní kontroly wrapperu prošly 15/15. |
| RRD nastavení | PASS | Atomický zápis i výchozí profil, jednotlivé klíče JP1–JP11, platné odpojení všech pozic, ochrana zápisu přes Z80 a závislost dekódování na JP1/JP3. JP12 má pouze analogový účinek a vrací `unmodeled`. Tabulka poloh a zapojení je v [RRD 1.1](../cz/devices/rrd.md). |
| SRAM a Flash | PASS | Testy jádra a MCP pokrývají kapacity, mapování, Z80 I/O, identifikaci a operace všech tří profilů Flash. Místní diagnostika `rrd11-test.mzf` prošla plným RAM a Flash testem na profilu AMD s výsledkem `A5h`. |
| Rozšířená matice RRD | PARTIAL | Aktuální automatizace nezkouší všechny kombinace jumperů s každým datovým vzorem ani úplný průchod MZF na všech profilech Flash. |
| SFD800 a WD279x | PASS | Nastavení řadiče se uplatní po novém spuštění se stejným INI. Ověřena ochrana FDD, stavové čtení bez vedlejšího účinku, přenosy Z80, časování, snapshoty a replay. K příkazovému automatu WD1773 se přistupuje přes desku SFD800. |
| CP/M 4.2 a souběh | PASS | Boot z kopie `generatedCOM.dsk` se současně aktivním RRD zobrazil CP/M 4.2, geometrii jednotky A 720 KiB a adresář s `FLAPPY.COM`. Zápis a formát přes WD1773 jsou ověřeny syntetickými Z80 programy. |
| Windows a CLI | PASS | Čtyři varianty v MSYS2 UCRT64, verze `2.1.0`, 72 cílených regresí. |
| Linux a macOS | NOT TESTED | Lokální relace běží na Windows, přístup k WSL je odmítnut a macOS prostředí není k dispozici. |
| RRDTools, ruční GUI a fyzická deska | NOT TESTED | V tomto běhu k dispozici byla místní diagnostika MZF a headless MCP. Zobrazení menu a elektrické signály fyzických desek vyžadují samostatnou kontrolu. |
