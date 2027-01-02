# MZ-800 Emulator

Projekt byl přesunut ze SourceForge na GitHub. Nejnovější zdrojový kód
a release verze jsou nyní dostupné na <https://github.com/michalhucik/mz800emu>.

Starší verze 1.0.x zůstávají archivované na původní SourceForge
stránce: <https://sourceforge.net/projects/mz800emu/>


## Windows

Pokud chcete na platformě Windows mít vždy zobrazenou konzoli, máte tři možnosti:

- Spustit program z MSYS2 konzole
- Vytvořit zástupce pro `mz800emu.exe` a přidat parametr `--console`
- Zkompilovat program s parametrem `FORCE_CONSOLE=1`

Volby `--help` a `--version` vypíšou text i do konzole, ze které byl program
spuštěn (cmd.exe, PowerShell) - bez `--console`. cmd.exe na program s oknem
nečeká, takže výpis se může objevit až za promptem; čistší je přesměrování do
souboru, např. `mz800emu --version > version.txt`.


## Linux: okna nástrojů a Wayland

Okna nástrojů (debugger, Memory Browser, Virtual CMT, ...) jde vytáhnout
z hlavního okna jako samostatná okna jen s ovladačem videa SDL `x11`.
Pod Waylandem knihovna ImGui samostatná okna nepodporuje, protože Wayland
programu nedovolí okna umisťovat ani zjistit polohu myši mimo vlastní okna;
okna nástrojů pak zůstanou uvnitř hlavního okna.

Emulátor si proto v Linuxu (a BSD) sám řekne o `x11`; v relaci Wayland
běží přes XWayland. Když X11 nejde (není XWayland), použije `wayland`.
Zvolený ovladač vypíše při startu na konzoli (`SDL video driver: x11`).
Volba `--video-driver` (viz níže) nebo proměnná prostředí `SDL_VIDEO_DRIVER`
tohle pravidlo přebijí; s `--video-driver wayland` zůstanou okna nástrojů
v hlavním okně. Běh `--headless` a `--mcp-pipe` se nemění; na stroji bez
zobrazovacího serveru (CI, server) použije ovladač `dummy`, ve 2.0.8 a starších
je potřeba ho zadat ručně (`SDL_VIDEO_DRIVER=dummy`).

Pod XWaylandem (GNOME) se okna X11 umisťují po celých logických bodech
(při měřítku 200 % po 2 px) a správce oken je nepustí pod horní lištu ani
zčásti mimo spodní okraj monitoru.


## macOS: aplikace (.app)

V macOS jde emulátory sestavit jako skutečné aplikace (`make portable-mac`,
viz [build_osx.md](../build_osx.md)): `mz800emu.app`, `mz1500emu.app`,
`mz700emu-pal.app` a `mz700emu-ntsc.app`. Emulátor spuštěný z aplikace se
od emulátoru spuštěného jako obyčejný program liší ve dvou věcech:

- Nastavení, body přerušení, návěští, zálohy RAM disku a výchozí složky
  snímků a nahrávek jsou v `~/Library/Application Support/<jméno aplikace>/`
  (například `~/Library/Application Support/mz800emu/`), ne vedle programu.
  Do aplikace se nic nezapisuje. Volby `--home-dir`, `--cfg-dir` a `--config`
  tohle přebijí.
- Soubor jde otevřít dvojklikem, puštěním na ikonu ve Finderu nebo v Docku
  a přes Otevřít v aplikaci, i když emulátor už běží. Zachází se s ním stejně
  jako se souborem na příkazové řádce (viz [Otevření souborů](#otevření-souborů)):
  jediný soubor `.mzf` se tedy spustí. Soubor puštěný na okno se chová jako
  v ostatních systémech (`.mzf` se otevře jako páska).


## Mapování klávesnice

Většina kláves je na stejných pozicích jako na MZ-800 - podobně jako v emulátoru od Zdeňka Adlera.

### Zvláštnosti a rozdíly

| Klávesa Sharp | Klávesa PC              |
|---------------|-------------------------|
| `GRAPH`       | CapsLock                |
| `ALPHA`       | `\` (obě klávesy, viz níže) |
| `BLANK_KEY`   | `~`                     |
| `ESC`         | Esc, nebo End           |
| `INST`        | Insert                  |
| `DEL`         | Backspace, nebo Delete  |
| `@`           | F6                      |
| `\`           | F7                      |
| `?`           | F8                      |
| `LIBRA`       | F9                      |

**Pozn. k `ALPHA`:** Na klávesnicích s českým (a obecně ISO) rozložením
existují dvě fyzické klávesy, které generují `\`: standardní Backslash a ISO
klávesa u levého Shiftu (PC ji hlásí jako "Oem102" / Non-US Backslash). Jako
`ALPHA` fungují obě - není potřeba řešit, kterou z nich zrovna máte.


### Rozdíly mezi modely (MZ-800 vs MZ-700 / MZ-1500)

Klávesnice MZ-700 a MZ-1500 se od MZ-800 liší: nemají klávesu TAB. Na jejím
místě je delší klávesa ALPHA (stejné šířky jako TAB na MZ-800), díky čemuž
má řada se SHIFTy o jednu klávesu méně a levý SHIFT je stejně velký jako
pravý. Hostitelská klávesa Tab se proto na MZ-700 a MZ-1500 chová stejně
jako ALPHA.

| Klávesa Sharp | MZ-800        | MZ-700 / MZ-1500          |
|---------------|---------------|---------------------------|
| `ALPHA`       | PC `\`        | PC `\` nebo PC Tab        |


## Volby z příkazové řádky

Emulátor podporuje malou sadu long options. Volby, které nejsou uvedené níže,
jsou odmítnuty s chybou - pro vygenerovaný výpis použijte `--help`.

| Volba | Argument | Popis |
|-------|----------|-------|
| `--help` | - | Vypsat seznam options a skončit. |
| `--version` | - | Vypsat verzi, revizi, datum buildu, původ zdrojů (větev, commit, neuložené změny, pokud jsou k dispozici), překladač, zakompilované části, verze SDL a GLib a hostitelský OS, pak skončit. Funguje ve všech binárkách (`mz800emu`, `mz700emu-pal`, `mz700emu-ntsc`, `mz1500emu`) i s `--mcp-pipe`; emulátor ani okno se nespouští. |
| `--console` | - | Pouze Windows: alokovat okno konzole pro stdout/stderr. |
| `--new-process` | - | Soubory z příkazové řádky otevřít v tomto novém emulátoru a nepředávat je běžícímu. Viz [Otevření souborů](#otevření-souborů). |
| `--run-mzf` | `<filepath>` | Po startu emulátoru automaticky načíst a spustit zadaný MZF soubor. Program startuje, jako by ho z pásky nahrála ROM, bez průchodu zavaděčem ROM; registr BC nese kód zařízení nastavený v menu HW & Devices > CMT > CMT Options > Device for Direct MZF Start (výchozí CMT). |
| `--run-mzf-device` | `<cmt\|fd\|qd\|rd\|value>` | S `--run-mzf`: kód zařízení v registru BC, jako by byl program nahrán z daného zařízení: `cmt` (0100h, na MZ-700 0000h - hodnota, kterou nechá ROM po nahrání z pásky), `fd` (0200h), `qd` (0300h), `rd` nebo `sram` (0000h), nebo číslo 0-65535 (`512`, `0x0200` nebo `0200h`; desítkové číslo se píše bez úvodních nul (`0200` je chyba, pište `0x0200` nebo `0200h`)). Některé programy, například BASIC 1Z-016, podle něj volí výchozí zařízení. Platí jen pro tento start; nastavení v menu a v INI souboru zůstane. Neplatná hodnota nebo chybějící `--run-mzf` je chyba. |
| `--cmt` | `<filepath\|dir>` | Po startu vložit pásku do virtuálního kazetofonu: `.tmz`, `.tzx`, `.mzf`, `.m12`, `.mzt`, `.tap`, `.wav` nebo `.wave` (viz [devices/cmt.md](devices/cmt.md)). Je-li zapnutý CMT hack, vypne se jen pro toto spuštění (v `.ini` zůstane původní nastavení). V okně se otevře okno Virtual CMT. Jde zadat víckrát: více souborů složí novou pásku ze všech v pořadí zadání (soubor zadaný dvakrát je na pásce dvakrát; páska nemá soubor, dokud ji neuložíte). Adresář přidá své soubory `.mzf`, `.m12` a `.mzt` v pořadí podle `--cmt-order`. Soubor, který nejde importovat, se ohlásí (`The remaining files were not imported.`) a emulátor běží se soubory před ním. Chybějící soubor nebo adresář, neznámá přípona nebo adresář bez takového souboru = chyba a konec. |
| `--cmt-recursive` | - | S `--cmt <adresář>`: vzít soubory i z podadresářů (podle jména: nejdřív soubory adresáře, pak jeho podadresáře; odkaz na adresář se přeskočí). Bez `--cmt` = chyba a konec. |
| `--cmt-order` | `<name\|time>` | S `--cmt <adresář>`: pořadí souborů z adresáře - `name` (čísla jako čísla, `hra2` před `hra10`) nebo `time` (čas změny, nejstarší první, všechny soubory dohromady). Platí jen pro toto spuštění; nastavení **CMT Options > Directory Order** (`[CMT] dir_order`) zůstane. Bez `--cmt` = chyba a konec. |
| `--cmt-play` | - | S `--cmt`: po vložení stisknout PLAY. Když emulátor startuje přes ROM, ROM při své inicializaci motor kazetofonu zastaví, takže páska v PLAY stojí se zastaveným motorem (Paused); hned hraje jen spolu s `--run-mzf`. |
| `--cmt-play-pause` | - | S `--cmt`: páska v PLAY stojí se zastaveným motorem (Paused) a rozjede se, až ROM nebo program zapne motor kazetofonu (např. `LOAD` v BASICu, nahrávání z monitoru). Nelze kombinovat s `--cmt-play`. |
| `--cmt-boot` | - | Jen MZ-800, s `--cmt`: jako `--cmt-play-pause` a emulátor navíc od startu drží klávesu C, dokud ROM nezapne motor, takže bootovací nabídka nahraje program z pásky. Funguje v obou polohách přepínače režimu. Nelze kombinovat s `--run-mzf` ani s `--cmt-play`. S externím magnetofonem (`--cmt-external` nebo volba v .ini) pustí pásku sám emulátor, jakmile ROM zapne signál motoru, a páska pak běží bez ohledu na to, co program dělá s motorem. |
| `--cmt-external` | - | Zapne externí magnetofon jen pro toto spuštění (volba **External recorder** okna Virtual CMT): počítač motor magnetofonu neovládá, takže program, který motor vypne, pásku nezastaví. Nastavení v .ini se nemění, a to ani přepnutím volby během takového běhu. Jde i bez `--cmt`. S ní `--cmt-play` hraje od startu a `--cmt-play-pause` nechá pásku stát, dokud nestisknete Play. Příklad pro pásku se zavaděčem, který čte dál, i když ROM motor vypnula: `--cmt paska.wav --cmt-boot --cmt-external`. |
| `--fdd` | `<N>=<filepath>` | Po startu vložit DSK obraz do disketové mechaniky N; volbu lze opakovat. N 0-3 = mechaniky FDD0-FDD3 řadiče FDC (porty 0xD8 - 0xDF), 4-7 = mechaniky FDD0-FDD3 sekundárního řadiče FDC1 (porty 0x58 - 0x5F, musí být připojený). Disk z `.ini` ve stejné mechanice nahradí a cesta se do `.ini` uloží stejně jako při vložení z menu (pokud nepoužijete `--no-save-ini`). Chybějící soubor, číslo mimo 0-7 nebo mechanika zadaná dvakrát = chyba a konec; odpojený FDC1 nebo obraz, který nejde otevřít, = chyba (v `--headless` konec s kódem 3, v okně pauza). Viz [devices/fdc.md](devices/fdc.md). |
| `--fdd0` .. `--fdd7` | `<filepath>` | Totéž co `--fdd <N>=<filepath>` pro mechaniku 0-7. |
| `--fdd-readonly` | `<N>` | Mechanika N (0-7) je jen pro toto spuštění chráněná proti zápisu; volbu lze opakovat. Platí pro disk vložený z příkazové řádky i z `.ini`; nastavení v `.ini` se nemění. |
| `--qd` | `<filepath\|dir>` | Po startu vložit Quick Disk: obraz `.mzq` nebo `.qdf` (mechanika se přepne na MZ-1F11), nebo adresář se soubory MZF (virtuální Quick Disk). Médium z `.ini` nahradí, i když je mechanika na zavaděči Unicard (Unicard zůstane připojený), a cesta se do `.ini` uloží stejně jako při vložení z menu (pokud nepoužijete `--no-save-ini`). Funguje ve všech binárkách i s `--mcp-pipe`. Chybějící soubor nebo adresář nebo `--qd` zadaná dvakrát = chyba a konec; obraz, který nejde otevřít, = chyba (v `--headless` konec s kódem 3, v okně pauza). Viz [devices/qdisk.md](devices/qdisk.md). |
| `--qd-readonly` | - | Quick Disk je jen pro toto spuštění chráněný proti zápisu. Platí pro médium vložené z příkazové řádky i z `.ini` a pro média vložená později; nastavení v `.ini` se nemění. |
| `--cdl-mode` | `<off\|window\|always>` | Nastavit režim CDL (Memory Heatmap) recordingu. |
| `--cdl-dir` | `<dirpath>` | Nastavit cílový adresář pro CDL export. Adresář se při exportu vytvoří, pokud neexistuje. |
| `--cdl-name` | `<basename>` | Nastavit basename pro CDL export (bez `.json`). Plná cesta meta souboru je `<dir>/<name>.json`; per-region binární soubory se ukládají jako `<dir>/<name>_<region>.cdl`. |
| `--cdl-save-on-exit` | `<on\|off>` | Zapnout/vypnout automatický export CDL při ukončení emulátoru. |
| `--cputrack-mode` | `<off\|window\|always>` | Nastavit režim CPU Tracking Log recordingu (jeden ze čtyř trace-suite subsystémů). |
| `--cputrack-dir` | `<dirpath>` | Cílový adresář pro cputrack export. |
| `--cputrack-name` | `<basename>` | Basename pro cputrack export soubory. |
| `--cputrack-chunk-mb` | `<N>` | Velikost RAM chunku před disk swap (default 64). |
| `--cputrack-max-total-mb` | `<N>` | Max celková velikost recordingu v MB, 0 = unlimited (default 2048 = 2 GB). |
| `--cputrack-save-on-exit` | `<on\|off>` | Auto-finalize cputrack exportu při ukončení emulátoru. |
| `--cputrack-regs` | `<on\|off>` | Registry CPU u každé instrukce (formát 3, 32 B na záznam místo 12; default off). |
| `--iorqlog-mode` | `<off\|window\|always>` | Nastavit režim IORQ Log recordingu. |
| `--iorqlog-dir` | `<dirpath>` | Cílový adresář pro iorqlog export. |
| `--iorqlog-name` | `<basename>` | Basename pro iorqlog export soubory. |
| `--iorqlog-chunk-mb` | `<N>` | Velikost RAM chunku před disk swap (default 64). |
| `--iorqlog-max-total-mb` | `<N>` | Max celková velikost recordingu v MB, 0 = unlimited (default 2048 = 2 GB). |
| `--iorqlog-save-on-exit` | `<on\|off>` | Auto-finalize iorqlog exportu při ukončení emulátoru. |
| `--intlog-mode` | `<off\|window\|always>` | Nastavit režim Interrupt Log recordingu. |
| `--intlog-dir` | `<dirpath>` | Cílový adresář pro intlog export. |
| `--intlog-name` | `<basename>` | Basename pro intlog export soubory. |
| `--intlog-chunk-mb` | `<N>` | Velikost RAM chunku před disk swap (default 64). |
| `--intlog-max-total-mb` | `<N>` | Max celková velikost recordingu v MB, 0 = unlimited (default 2048 = 2 GB). |
| `--intlog-save-on-exit` | `<on\|off>` | Auto-finalize intlog exportu při ukončení emulátoru. |
| `--hwlog-mode` | `<off\|window\|always>` | Nastavit režim HW Log recordingu. |
| `--hwlog-dir` | `<dirpath>` | Cílový adresář pro hwlog export. |
| `--hwlog-name` | `<basename>` | Basename pro hwlog export soubory. |
| `--hwlog-chunk-mb` | `<N>` | Velikost RAM chunku před disk swap (default 64). |
| `--hwlog-max-total-mb` | `<N>` | Max celková velikost recordingu v MB, 0 = unlimited (default 2048 = 2 GB). |
| `--hwlog-save-on-exit` | `<on\|off>` | Auto-finalize hwlog exportu při ukončení emulátoru. |
| `--hwlog-hs-decimation` | `<N>` | Decimace hwlog `GDG_VIDEO` HS/HBLN edges: emit každý N-tý edge. `0` = OFF (default; full rate je ~31000 events/sec). |
| `--all-traces-mode` | `<off\|window\|always>` | Shorthand: nastavit režim recordingu pro VŠECHNY čtyři trace-suite subsystémy (cputrack, iorqlog, intlog, hwlog) najednou. Per-subsystém `--<sys>-mode` má precedenci. |
| `--all-traces-dir` | `<dirpath>` | Shorthand: nastavit cílový adresář pro VŠECHNY čtyři trace-suite subsystémy. Per-subsystém `--<sys>-dir` má precedenci. |
| `--no-save-ini` | - | Nezapisovat `.ini` soubor při ukončení. CLI override pak platí jen pro aktuální session. |
| `--no-version-check` | - | Skriptované spuštění: při tomto startu se nové verze přes internet nekontrolují, i když by podle periody uložené v `.ini` souboru kontrola byla na řadě; když `.ini` soubor periodu kontroly verzí nemá (první start nebo starší `.ini` soubor), zůstane nevyplněná. Bez volby start s oknem použije výchozí týdně (viz [Kontrola nových verzí](#kontrola-nových-verzí)). Tools -> Version Check funguje jako obvykle. |
| `--no-first-run-windows` | - | Zastaralá, použijte `--no-version-check` (stejný účinek; zůstává kvůli stávajícím skriptům). |
| `--headless` | - | Spustit emulátor bez GUI okna a bez audio výstupu. SDL3 video a audio subsystémy běží v no-op módu (žádné SDL okno, žádný audio device se neotevírá). Framebuffer se stále renderuje do paměti (= připraveno pro pozdější MCP frame Resources). Určeno pro CI / batch / subprocess scénáře bez displeje nebo audio zařízení (v Linuxu a BSD bez zobrazovacího serveru se použije ovladač videa SDL `dummy`). Proces běží do SIGINT (Ctrl+C), SDL quit eventu nebo podmínky konce automatického běhu (viz níže). Doporučeno kombinovat s `--no-version-check`. |
| `--video-driver` | `<auto\|x11\|wayland\|...>` | Ovladač videa SDL. `auto` (výchozí): v Linuxu a BSD `x11` (přes XWayland) a záložně `wayland`, protože okna nástrojů jdou vytáhnout z hlavního okna jen s `x11`; jinde výchozí ovladač SDL. Jiná hodnota jde do SDL beze změny (jeden ovladač nebo seznam oddělený čárkami) a přebije proměnnou prostředí `SDL_VIDEO_DRIVER`; když ovladač nejde použít, emulátor skončí s chybou. Viz [Linux: okna nástrojů a Wayland](#linux-okna-nástrojů-a-wayland). |
| `--maxspeed-bench` | - | Spustit rovnou v MAX SPEED a periodicky (každých 5 s) vypisovat report MAX SPEED benchmarku na konzoli (efektivita %, throughput, FB-FPS, distribuce). Určeno pro headless měření efektivity emulace. Kombinujte s `--headless` a `--run-mzf`. Viz [`maxspeed-benchmark.md`](maxspeed-benchmark.md). |
| `--speed` | `<procenta\|max>` | Nastavit rychlost emulace při startu: `max` = MAX SPEED (bez synchronizace na reálný čas), celé číslo 1-4000 = vlastní rychlost v procentech (100 = normální). Funguje v okně i v `--headless` (kde jinak emulace běží v reálném čase). Neplatná hodnota = chyba a konec. Při souběhu s `--maxspeed-bench` vyhrává MAX SPEED. |
| `--mode-switch` | `<700\|800>` | Jen MZ-800: poloha zadního přepínače režimu (SW1) - `700` = MZ-700 mód, `800` = MZ-800 mód. Přepínač čte ROM při spouštění programu. Přepíše hodnotu `[MZ800] mode_switch` z `.ini` (stejně jako menu Rear DIP Switch). Neplatná hodnota = chyba a konec. |
| `--record` | `<soubor.avi>` | Zahájit nahrávání videa hned po startu. Viz [`video-recording.md`](video-recording.md). |
| `--record-frames` | `<počet>` | Ukončit nahrávání videa po zadaném počtu snímků; v režimu `--headless` pak emulátor skončí. |
| `--audio-capture` | `<složka>` | Spustit zachycení zvuku do složky hned po startu (úrovně kanálů, zápisy do PSG, reference.wav, sdl.wav; soubory se vybírají v Tools -> Audio Capture -> Settings...). Viz [`audio-capture.md`](audio-capture.md). |
| `--audio-capture-frames` | `<počet>` | Ukončit zachycení zvuku po zadaném počtu snímků; v režimu `--headless` pak emulátor skončí. |
| `--exit-after-frames` | `<N>` | Automatický běh: konec po N emulovaných snímcích, návratový kód 0. Viz [Automatické běhy](mcp-server/headless-mode.md#automatické-běhy). |
| `--timeout-frames`, `--timeout-seconds` | `<N>`, `<S>` | Automatický běh: návratový kód 2 (timeout) po N snímcích / S emulovaných sekundách, pokud dřív nenastala jiná podmínka. |
| `--exit-on-pc`, `--fail-on-pc` | `<adresa>[,skip=N][,code=C]` | Automatický běh: konec, když CPU vykoná adresu; návratový kód C (výchozí 0), u `--fail-on-pc` 1. Jde zadat víckrát. |
| `--exit-on-write`, `--exit-on-out` | `<adresa>[=VAL]...`, `<port>...` | Automatický běh: konec, když program zapíše na adresu paměti / port; návratový kód = zapsaná hodnota, nebo `code=C`. Jde zadat víckrát. |
| `--bpt` | `<soubor.bpt>` | Automatický běh: načíst breakpointy ze souboru (automaticky načítaná sada a proměnné se v automatickém běhu nepoužijí, při konci se nic neukládá). Breakpoint s akcí `exit` běh ukončí. |
| `--result-json`, `--automation-dir` | `<soubor>`, `<složka>` | Automatický běh: zapsat výsledek (důvod, návratový kód, čas, registry, hashe, artefakty) jako JSON; `--automation-dir` uloží i `screen.png`. |
| `--exit-screenshot`, `--exit-snapshot` | `<soubor>` | Automatický běh: uložit konečnou obrazovku jako PNG / konečný stav jako snapshot. |
| `--replay-record` | `<soubor>` | Nahrát vstupy běhu do souboru záznamu (`.mzr`) od prvního snímku; soubor se zapíše při ukončení emulátoru. Viz [Záznam a přehrání vstupů](replay.md). |
| `--replay-hash-interval` | `<N>` | S `--replay-record`: počet snímků mezi hashi stavu (1-100000, výchozí 50). |
| `--replay` | `<soubor>` | Přehrát soubor záznamu od startovního snapshotu; živý vstup se ignoruje, přehrávání se pozastaví na konci nebo na prvním rozdílném snímku. |
| `--exit-at-replay-end`, `--replay-verify` | - | S `--replay`: ukončit běh na konci přehrávání - kód 0, 4 při rozdílném stavu, 3 když záznam nejde spustit. `--replay-verify` navíc běží v MAX SPEED. |

### Otevření souborů

Soubor jde emulátoru předat i bez volby - na příkazové řádce (také
přetažením na ikonu programu nebo přes přiřazení přípony v systému)
a přetažením ze správce souborů na hlavní okno emulátoru:

```
mz800emu hra.mzf
mz800emu disk1.dsk disk2.dsk
```

| Soubor | Co se stane |
|--------|-------------|
| `.dsk` | Vloží se do disketové mechaniky. Více obrazů najednou dostane postupně mechaniky FDD0 až FDD3 řadiče FDC. |
| `.mzq`, `.qdf` | Vloží se do Quick Disku. Odpojený nebo virtuální Quick Disk se nejdřív přepne na mechaniku MZ-1F11. |
| `.mzf` | Z příkazové řádky se jediný soubor spustí jako s `--run-mzf`; přetažený na okno, nebo spolu s jinými soubory pásky, se otevře jako páska. |
| `.tmz`, `.tzx`, `.mzt`, `.m12`, `.tap`, `.wav`, `.wave` | Otevře se jako páska ve virtuálním kazetofonu. Více souborů složí jednu pásku, jako **Open...** v okně Virtual CMT. |
| `.mzs` | Načte se snapshot. |
| `.mzr` | Přehraje se záznam vstupů. |

Soubory se otevírají po jednom a se stejnými dotazy a odmítnutími jako
z menu: na neuložené změny se emulátor zeptá a při záznamu vstupů se
médium nevymění. Soubor, který otevřít nejde, emulátor ohlásí zprávou.
Nad oknem Virtual CMT platí jeho vlastní pravidla (viz
[devices/cmt.md](devices/cmt.md)).

**Běžící emulátor**: když na příkazové řádce jsou jen soubory a stejný
emulátor (například `mz800emu`) se stejným konfiguračním adresářem už
běží, nový proces mu soubory předá a skončí; okno běžícího emulátoru se
vyzvedne dopředu. Emulátor spuštěný bez souborů, s `--new-process` nebo
s jakoukoli jinou volbou běží vždy samostatně. Soubory přebírá emulátor
spuštěný jako první.

Samotné `--` ukončí volby: vše za ním jsou soubory, i když jméno začíná
pomlčkou. V režimu `--headless`, s `--mcp-pipe` a v automatickém běhu se
soubory bez volby nepoužijí (na konzoli je varování); použijte
`--run-mzf`, `--cmt`, `--fdd`, `--qd` nebo `--replay`.

### Layout CDL exportu

CDL export tvoří jeden `meta.json` soubor + jeden binární soubor per
paměťový region. S `--cdl-dir ./my-runs/` a `--cdl-name session1`
vznikne tento layout:

```
./my-runs/
    session1.json                # meta + tabulka regionů (text)
    session1_bus.cdl             # 64K cell × 16 bajtů (R, W, X, S uint32 LE)
    session1_ram.cdl
    session1_rom-lower.cdl
    ...
    session1_iorq-8bit.cdl
```

`meta.json` obsahuje konkrétní názvy souborů jednotlivých regionů, takže
GUI Import potřebuje jen meta - sám si z tabulky regionů přečte cesty
a z téhož adresáře otevře referencované soubory.

### Persistence

CLI volby pro CDL (`--cdl-mode`, `--cdl-dir`, `--cdl-name`,
`--cdl-save-on-exit`) přepíší hodnoty načtené z `.ini` souboru.
Při ukončení se `.ini` přepíše aktuálními (přepsanými) hodnotami, takže
přepsání se stane novým defaultem pro příští spuštění.

Chcete-li otestovat nastavení bez jeho perzistence, kombinujte přepsání
s `--no-save-ini`:

```
mz800emu --cdl-mode always --no-save-ini
```

### Příklady

```
mz800emu --help

# Spustit s konkrétním MZF, zaznamenávat CDL při otevřeném debug okně,
# exportovat CDL při ukončení (nastavení persistovaná do .ini):
mz800emu --run-mzf program.mzf --cdl-mode window --cdl-save-on-exit on

# Jednorázová session: zaznamenávat CDL trvale, exportovat při ukončení,
# bez změny .ini:
mz800emu --cdl-mode always --cdl-save-on-exit on --no-save-ini

# Vlastní exportní adresář + basename:
mz800emu --cdl-mode always \
         --cdl-dir ./my-cdl-runs/session-1/ \
         --cdl-name run-2026-05-01 \
         --cdl-save-on-exit on
```

Detaily o CDL formátu a sémantice jednotlivých souborů viz
[`debugger/formats/cdl_format.md`](debugger/formats/cdl_format.md).


## trace-suite (CPU Tracking, IORQ, Interrupt, HW logy)

Sada čtyř nezávislých sekvenčních logovacích subsystémů pro hloubkovou
analýzu vykonaného kódu, I/O traffic, interrupts a HW state changes.
Každý subsystém lze aktivovat nezávisle přes `--<sys>-mode=<off|window|always>`,
kde `<sys>` = `cputrack` / `iorqlog` / `intlog` / `hwlog`. Per-subsystém
options sledují stejný vzor jako CDL (`-dir`, `-name`, `-save-on-exit`)
plus chunk/total limity pro streamovaný recording.

Výstupní struktura (per-recording adresář):

```
./trace-suite/
    cputrack.json                    # meta + chunks anchor + initial regs/RAM dump
    cputrack_initial_ram.bin         # 64 KB CPU RAM snapshot
    cputrack_initial_vram.bin        # 32 KB VRAM (MZ-800)
    cputrack_initial_memext.bin      # 512 KB Memext (pokud připojeno)
    cputrack.000.bin                 # chunk 0 - 12 B per CPU instrukce
    cputrack.001.bin                 # chunk 1
    ...
    iorqlog.json                     # meta + chunks anchor
    iorqlog.000.bin                  # 24 B per I/O událost
    intlog.json
    intlog.000.bin                   # 24 B per interrupt událost
    hwlog.json
    hwlog.000.bin                    # 24 B per HW state change událost
```

Per-subsystém formáty:

- [`debugger/formats/CPU-track_format.md`](debugger/formats/CPU-track_format.md) - CPU Tracking Log
- [`debugger/formats/IORQ-log_format.md`](debugger/formats/IORQ-log_format.md) - IORQ Log
- [`debugger/formats/INT-log_format.md`](debugger/formats/INT-log_format.md) - Interrupt Log
- [`debugger/formats/HW-log_format.md`](debugger/formats/HW-log_format.md) - HW Log
- [`debugger/Trace_Suite.md`](debugger/Trace_Suite.md) - uživatelský přehled, GUI menu, INI persistence

Další debugger dokumenty:

- [`debugger/breakpoints/`](debugger/breakpoints/) - smart breakpoints
  V1.5 (typy, match modes, expression syntax, action DSL, $vars, ...)
- [`debugger/symbols.md`](debugger/symbols.md) - symbol systém (sym_db,
  formáty .noi/.map/.sym/.lbl, UI panel Symbols)
- [`debugger/io-ports.md`](debugger/io-ports.md) - I/O Ports panel V1.5
  (Overview tab, History tab, activity tracking, naming konvence)
- [`debugger/code-coverage.md`](debugger/code-coverage.md) - pokrytí kódu:
  vykonaný kód a výsledky větví (záložka Coverage v CPU Profileru, značky
  v Disassembly, `--coverage*`, `[COVERAGE]`, lcov přes `docs/tools/`)
- [`debugger/bus-map.md`](debugger/bus-map.md) - Bus Map (menu HW &
  Devices): kdo vlastní který port a MMIO adresu (čipy desky, na MZ-700
  i rozšiřující zařízení),
  výstupní stupeň, kolize, model nebuzené sběrnice, aktivita
- [`debugger/ram-write-log.md`](debugger/ram-write-log.md) - RAM Write Log:
  kdo zapsal bajt, historie zápisů buňky, nejnovější zápisy
  (`--ramlog-*`, `[RAMLOG]`)
- [`debugger/memory-search.md`](debugger/memory-search.md) - Memory Search:
  hledání proměnné (životy, skóre, časovač) zužováním kandidátů, pak
  Watch, breakpoint na zápis nebo Freeze (`[MEMSEARCH_WINDOW]`)
- [`debugger/disassembler-window.md`](debugger/disassembler-window.md) -
  samostatné Disassembler okno V1 (range disasm, auto-labely S/L/D/W,
  sym_db/CDL gating, export .asm/.s pro pasmo/sjasmplus/sdcc-asz80)

### Příklady

```
# Záznam CPU instrukcí během session, do vlastního adresáře:
mz800emu --run-mzf program.mzf --cputrack-mode always \
         --cputrack-dir ./traces/session/ --cputrack-name run-001 \
         --cputrack-save-on-exit on

# Všechny čtyři subsystémy najednou:
mz800emu --cputrack-mode always --iorqlog-mode always \
         --intlog-mode always --hwlog-mode always

# Stejný efekt přes shorthand (vše aktivní + sdílený adresář):
mz800emu --all-traces-mode always --all-traces-dir ./logs/run-1/

# Kombinace shorthand + per-subsystém override (vše always
# kromě hwlog, který zůstane vypnutý):
mz800emu --all-traces-mode always --hwlog-mode off

# Omezení diskové spotřeby přes chunk size + total cap:
mz800emu --cputrack-mode always \
         --cputrack-chunk-mb 32 --cputrack-max-total-mb 512
```

Shorthand options `--all-traces-mode` a `--all-traces-dir` aplikují
hodnotu na všechny 4 subsystémy najednou. Per-subsystém option
(`--cputrack-mode`, `--iorqlog-dir`, ...) má vždy precedenci - shorthand
vyplní pouze ty subsystémy, kde uživatel per-subsys option nepředal.


## Overlay menu

Klávesa `F10` (nebo `Alt` + levé tlačítko myši nad obrazem, nebo položka
**Overlay Menu...** klasického menu) otevře
celoobrazovkové menu nad obrazem emulátoru; `F10` nebo `Esc` ho zavře. Při
otevření se emulace zastaví a při zavření se vrátí do stavu před otevřením.
Šest tabů (číslice `1` až `6`): Media (diskety, kazeta, Quick Disk, naposledy
vložená média), Machine, Display, Sound, Input a Capture. Klasické menu na
pravé tlačítko myši funguje dál; nad otevřeným overlay menu pravé tlačítko
menu zavře a klasické menu otevře. Podrobnosti viz
[`overlay-menu.md`](overlay-menu.md).

## Měřítko UI

Interface -> UI Scale nastavuje velikost písma a ovládacích prvků v menu
a ve všech oknech nástrojů: 75, 90, 100 (výchozí), 110, 125 nebo 150 %.
Hodnota násobí měřítko monitoru, na kterém je hlavní okno; na monitoru
nastaveném na 175 % tedy výchozích 100 % dává stejnou velikost jako dosud.
Změna se projeví hned, bez restartu; obraz emulátoru a overlay menu se
nemění. Okna, která už mají uloženou velikost, si ji ponechají, po větší
změně je proto u některých potřeba velikost upravit ručně.

Nastavení se ukládá do INI souboru jako `[UI] ui_scale_percent`. Jako ostatní
čísla v INI souboru se zapisuje hexadecimálně (`0x4b` = 75 %, `0x64` = 100 %,
`0x96` = 150 %); hodnota mimo 75 až 150 % se ořízne na nejbližší mez.

## Kazetofon (Virtual CMT)

HW & Devices -> CMT -> Show Virtual CMT (`Alt + C`) otevře virtuální
kazetofon: pásky TMZ, TZX, MZF, MZT, TAP a WAV, přehrávání skutečného signálu
nebo okamžité nahrání přes CMT hack, nahrávání toho, co počítač ukládá,
uložení pásky a programu do souboru, úpravy pásky a hledání programů
v nahrávkách WAV. Podrobnosti viz [`devices/cmt.md`](devices/cmt.md).

## Screenshoty

Tools -> Screenshot -> Save Screenshot (`Alt + F`) uloží PNG obrazu
zobrazeného v okně; oblast (s borderem nebo bez) a měřítko (nativní body nebo
1x až 4x okna) se nastavují v Settings... Record Changed Frames
(`Alt + Shift + F`) ukládá každý změněný emulovaný snímek pro hledání chyb
v animacích. Podrobnosti viz [`screenshots.md`](screenshots.md).

## Zvuk

Interface -> Audio... otevře okno Audio Mixer s hlasitostí reproduktoru (CTC0)
a kanálů PSG. Volba **Hardware output filter** (výchozí zapnuto, v INI
`[AUDIO] output_filter`) zapíná dolní propust, kterou má skutečný MZ-800 mezi
zvukovým čipem a zesilovačem (první řád, zlom 346 Hz při hlasitosti na
maximum): zvuk je tlumenější, jako z reproduktoru počítače. Vypnutá volba
dává dřívější, jasnější zvuk emulátoru. Přepnout jde kdykoli za běhu a platí
i pro záznam zvuku a videa.

Úbytek hlasitosti za propustí emulátor dorovnává, jako to na skutečném
počítači dělá zesilovač: se zapnutou propustí o 8 dB, s vypnutou
(a v emulátorech MZ-700) o 4 dB. Tón 440 Hz je tak v obou stavech stejně
hlasitý; hluboké tóny jsou se zapnutou propustí o 4 dB silnější, vysoké
slabší. Poměry mezi zdroji (reproduktor proti PSG) dorovnání nemění. Špičky
nad 0,7 plného rozsahu se měkce stlačují, takže ani všechny zdroje naplno
výstup tvrdě neoříznou; pod touto mezí je výstup přesně lineární. Dorovnání
je volba emulátoru, ne změřená hodnota: hlasitost skutečného počítače určuje
knoflík hlasitosti.

Indikátory v okně Audio Mixer ukazují špičku: kanál hrající naplno
s hlasitostí 0 dB rozsvítí celý svůj indikátor, stálá úroveň (není slyšet)
nic. Indikátor v řádku **All channels** ukazuje špičku celého výstupu před
hlavní hlasitostí a ztlumením; rozsvícené jantarové segmenty na jeho konci
znamenají, že se špičky stlačují. Posuvník v témže řádku nastaví všem
kanálům stejnou hlasitost.

Reproduktor (CTC0, pípání, hudba přes 8253 a signál kazety) je jako na
skutečném počítači vázaný střídavě: stálá úroveň do necelé sekundy dozní.
Stejně doznívá stálá úroveň celého výstupu (MZ-800 a MZ-1500): za zvukovým
čipem je v sérii kondenzátor, časová konstanta 0,57 s je spočtená ze schématu
a měření osciloskopem jí odpovídá (0,55 s, rozsah 0,44 až 0,69 s). Když počítač
mlčí, je výstup do několika sekund na nule.

Hlavní hlasitost poslechu (**Master volume**) a ztlumení (**Mute**) jsou
v overlay menu na tabu Sound (`F10`, viz [`overlay-menu.md`](overlay-menu.md))
a v okně Audio Mixer (ztlumení tam je tlačítko s ikonou reproduktoru vpravo
od Master volume; ztlumený výstup má ikonu přeškrtnutou). Hlavní hlasitost má rozsah 0 až 200 % (výchozí 100 %,
na posuvníku vyznačených; dvojklik je vrátí): do 100 % ubírá, nad 100 %
přidává až 6 dB a zvuk přitom prochází měkkým omezovačem, takže se špičky
nezaříznou. Emulace při otevřeném overlay menu stojí; aby byly
změny slyšet hned, zapněte na tabu Sound přepínač **Listen**. Uplatní se až na zvukovém výstupu emulátoru, takže
hlasitosti kanálů nemění a do zvuku videa ani do zachycení zvuku se
nepromítají. Hlavní hlasitost se ukládá (INI `[AUDIO] volume_master`
pro 0 až 100 % a `volume_master_boost` pro procenta nad 100 %, v souboru
šestnáctkově `0x00` až `0x64`);
ztlumení se neukládá, emulátor se vždy spustí neztlumený. Zapnuté ztlumení
ukazuje značka **MUTED** v titulku hlavního okna, za běhu i při pauze.

Jak moc je zvukový výstup podložený:

- **MZ-800** - změřený na skutečném počítači (úrovně, propust, vazba reproduktoru).
- **MZ-1500** - odvozený z MZ-800, neměřený.
- **MZ-700** - odhadnutý podle schématu, bez měření. Podle schématu MZ-700 žádnou
  propust před zesilovačem nemá, proto v emulátorech MZ-700 volba Hardware output
  filter není (ani v okně, ani v INI) a zvuk používá dřívější filtry emulátoru.
  Reproduktor je tam na skutečném počítači připojený stejnosměrně; emulátor
  stálou úroveň reproduktoru přesto nechává doznít, protože zvuková karta ji
  nepřenese a při skocích by lupalo (kondenzátor v sérii jako MZ-800 tam není). Hlasitost reproduktoru je stejná jako u MZ-800
  v režimu MZ-700. MZ-800 v režimu MZ-700 používá zvukovou cestu MZ-800.

## Zachycení zvuku

Tools -> Audio Capture -> Record Audio Capture (`Alt + Q`) zaznamená do nové
složky, co dělá zvukový hardware: změny úrovní kanálů, zápisy do PSG, přesný
zvuk a zvuk, který slyšíte (dva WAV k porovnání) - pro hledání chyb zvuku.
Také z příkazové řádky (`--audio-capture`) a přes MCP. Podrobnosti viz
[`audio-capture.md`](audio-capture.md).

## Záznam a přehrání vstupů

Replay -> Record Inputs... nahraje vstupy běhu (klávesnice, joystick, resety,
zápisy debuggeru) od startovního snapshotu; Replay -> Play Replay... přesně
stejný běh zopakuje, i v novém procesu a při libovolné rychlosti, takže chybu
jde zkoumat znovu a znovu s jinými breakpointy nebo trace, a zastaví se na
prvním snímku, kde se stav liší. `--replay-verify` ověří nahraný běh v CI.
Podrobnosti viz [`replay.md`](replay.md).

## Plotter MZ-1P16 (MZ-800, MZ-1500)

HW & Devices -> Printer -> Plotter MZ-1P16 connected (nebo `--mz1p16` při
startu) otevře okno plotteru a připojí emulovaný čtyřbarevný perový plotter
na rozhraní tiskárny; plotter je připojený, dokud je okno otevřené. Okno
ukazuje kresbu a uloží ji jako obrázek PNG. Podrobnosti viz
[`devices/plotter.md`](devices/plotter.md).

## Memory Disk MZ-1R18 a snapshoty

Snapshot uchová stav stroje, i připojení, typ a velikost RAM disku MZ-1R18,
ne ale obsah jeho SRAM (ten je v záložním souboru). Když načtený snapshot
nastaví jiné připojení, typ nebo velikost než nastavení (menu HW & Devices >
Memory Disk, INI [RAMDISK] mr1r18_*), emulátor do konce relace přestane
záložní soubor zapisovat: změny, které program v SRAM udělá, se neuloží při
ukončení, odpojení ani změně nastavení a záložní soubor si zachová délku
i obsah. Menu Memory Disk pak ukazuje "Backup file not written (state from
snapshot)", na konzoli je o tom řádek a MCP pošle událost
ramdisk.backup_detached. Zápis se vrátí, až nastavení MZ-1R18 sami změníte
v menu Memory Disk (nový start vezme nastavení znovu z INI): RAM disk znovu načte záložní soubor a zapisuje do něj jako
obvykle. Protože obsah SRAM snapshot nenese, načtení snapshotu s jinou
velikostí přizpůsobí živou paměť (zkrátí ji nebo doplní FFh) a změny od
posledního zápisu do záložního souboru (ukončení, odpojení, změna
nastavení) se ztratí. Snapshot se stejným připojením, typem a velikostí jako nastavení
nemění nic. Stav se ukládá do snapshotu, takže ho zachová i pozdější
snapshot nebo krok zpět.

Totéž platí pro Pezik se zálohou (0E8h i 68h): když snapshot Pezik připojí
nebo odpojí jinak, než je v nastavení, záložní soubor se do výslovné změny
nastavení Peziku nezapisuje (konzole, událost ramdisk.backup_detached s polem
device). Snapshot s Pezikem 0E8h vyřeší sdílené porty s MZ-1R18 stejně jako
připojení Peziku z menu: připojené MZ-1R18 má přednost (Pezik 0E8h zůstane
odpojený), RAM disk karty Unicard se nejdřív zapíše na kartu SD a uvolní
porty, a když zapsat nejde, zůstane a Pezik 0E8h se nepřipojí.

## Jeden soubor, jeden zapisovatel

Do jednoho souboru na disku počítače zapisuje nejvýš jedno médium: záloha
MZ-1R18, RAM disk karty Unicard, záloha Peziku 0E8h a 68h, obraz Quick Disku,
diskety, disku IDE8 a disku karty GIDE. Tentýž soubor se pozná i přes jinou cestu nebo pevný odkaz.
Médium, které do souboru nezapisuje (disketa v režimu discard, RAM disk karty
s Read-only SD, záloha, která se nezapisuje), soubor nedrží.

Quick Disk, disketa a disk IDE8 nebo GIDE, které soubor dostanou později než
jiné médium, které do něj už zapisuje, ho dostanou chráněný proti zápisu
(program ochranu vidí). Viz i [devices/ide8.md](devices/ide8.md)
a [devices/gide.md](devices/gide.md).
Ochrana platí do vysunutí; odchod prvního média ji nezruší. Quick Disk nebo
disketa, které jste sami chránili proti zápisu, soubor nedrží; když ochranu
zrušíte a do souboru mezitím zapisuje jiné médium, emulátor to odmítne
se zprávou a ochrana i volba v nastavení zůstanou.

Médium, které drží obraz v paměti, tuto kopii nikdy nezapíše přes novější
data jiného média. Když Quick Disku nebo disketě zrušíte ochranu proti
zápisu, nejdřív znovu načtou soubor obrazu (jiné médium do něj mezitím mohlo
zapsat); když soubor nejde znovu načíst nebo má jinou délku, ochrana zůstane.
Quick Disk nebo disketa v režimu discard neuloží své změny volbou **Save and
switch**, dokud do souboru zapisuje jiné médium: emulátor ukáže zprávu
a režim i změny zůstanou, jak byly. Když připojenému Peziku nebo MZ-1R18
zvolíte jiný záložní soubor, emulátor nejdřív zapíše paměť do dosavadní
zálohy a pak načte novou (FFh tam, kde nový soubor chybí nebo je kratší);
nový soubor nikdy nedostane obsah dosavadního. Když nový záložní soubor
existuje, ale nejde přečíst (zamčený jiným programem, bez práva čtení),
emulátor změnu odmítne se zprávou a RAM disk zůstane, jak byl; stejně
připojení odpojeného RAM disku. Zálohu, kterou nejde přečíst při startu,
emulátor do výslovné změny nastavení nezapisuje (jako po snapshotu), takže
ji prázdná paměť nepřepíše.
Když paměť MZ-1R18 nebo Peziku nejde zapsat do záložního souboru (soubor
jen pro čtení, plný disk), změnu v menu Memory Disk nebo v okně Pezik
Settings, která by paměť zahodila nebo zálohu přestala používat (jiný
záložní soubor, typ nebo velikost, Pezik bez zálohy, odpojení), emulátor
odmítne: paměť, připojení i nastavení zůstanou (viz Neuložitelné změny
níže). Pezik se zálohou přepnutý na Pezik bez zálohy si paměť nechá, ale
nejdřív ji uloží do dosavadní zálohy. Při ukončení emulátoru chybu jen
ohlásí. Zrušení ochrany
diskety nebo Quick Disku se odmítne, když mechanika teď ukazuje na jiný
soubor, než ze kterého byl obraz načten (po snapshotu přehrání záznamu
vstupů). Změna ochrany diskety obraz znovu otevírá: když jeho změny nejde
uložit nebo soubor nejde znovu otevřít (smazaný soubor), emulátor ji
odmítne se zprávou a mechanika obraz drží dál. Když obraz nejde přečíst
až při novém otevření, mechanika zůstane prázdná, ale nastavení si cestu
i dosavadní ochranu ponechá.

Zapnutí ochrany Quick Disku nebo diskety, které zapisují, nejdřív uloží
jejich neuložené změny; když to nejde, ochrana se nezapne a změny zůstanou
v paměti. Zrušení ochrany pak znovu načte jen kopii bez vlastních změn.
V režimu direct zrušení ochrany nejdřív otevře soubor pro zápis; když to
nejde (soubor zamčený nebo jen pro čtení až po vložení), ochrana zůstane.
Soubor jen pro čtení už při vložení mechaniku chrání dál a zrušení jen
uloží volbu. Stejně přepnutí režimu ukládání
z cached: když změny nejde uložit, režim se nezmění. Vložení jiného obrazu
Quick Disku přes vložený obraz dosavadní obraz nejdřív zavře a uloží jako
vysunutí.

### Neuložitelné změny

Vlastní neuložené změny média se neztratí bez výslovného zahození. Vysunutí
nebo výměna obrazu diskety a Quick Disku (menu, klávesová zkratka, Recent,
overlay menu F10, MCP), odpojení nebo přepnutí Quick Disku a změny RAM disků
(menu Memory Disk, okno Pezik Settings) nejdřív uloží změny média; když to
nejde (soubor jen pro čtení, plný disk, mechanika ukazuje na jiný soubor),
zásah se odmítne a médium i změny zůstanou. Výměna obrazu navíc nejdřív
ověří, že nový soubor jde otevřít; když ne, mechanika drží dosavadní obraz.

Stejně se chovají i zásahy, které médium zavírají jen mimochodem:

- **karta Unicard** - připojení karty, která převezme Quick Disk (zavádění
  manažeru z Quick Disku, ne z ROM Disku), odpojení karty, změna jejího
  firmwaru a SD root, když karta drží obraz diskety ze SD karty se změnami.
  Okno Unsaved changes pak nabídne **Change without saving** (u odpojení
  **Disconnect without saving**); při Cancel karta zůstane, jak byla.
- **start přehrávání záznamu vstupů** (`.mzr`) - přehrávání se nespustí
  a emulátor ohlásí chybu `Unsaved changes: ...` s médiem, souborem
  a důvodem.
- **načtení snapshotu**, který mění typ Quick Disku - nenačte se nic
  a emulátor ohlásí chybu `Unsaved changes: ...`.

U přehrávání a snapshotu okno Unsaved changes není: odstraňte příčinu
(povolte zápis do souboru, uvolněte místo), nebo obraz nejdřív vysuňte
bez uložení.

Emulátor pak ukáže okno **Unsaved changes**: které médium, soubor a chybu
uložení. Můžete odstranit příčinu (například povolit zápis do souboru)
a zásah zopakovat, nebo zvolit **Eject without saving**, **Replace without
saving**, **Disconnect without saving** nebo **Change without saving**
(podle zásahu). Pak se uloží všechno, co uložit jde, a zahodí se jen
změny média, které okno ukázalo; konzole má o zahození řádek. Když uložit
nejde ještě jiné médium (například při odpojení všech RAM disků), zásah se
znovu odmítne a okno se ukáže pro ně; zahodit se tak nikdy nemůže médium,
které jste v okně neviděli. Výchozí
tlačítko je **Cancel** (Enter i Esc), zásah se pak neprovede.

Volba v okně platí jen pro médium, které okno ukázalo, tak jak bylo vložené.
Když se mezitím médium vymění (jiný obraz, týž obraz vysunutý a vložený
znovu, jiná záloha nebo nové připojení RAM disku; například přes MCP nebo
načtením snapshotu), zásah se neprovede, nic se nezahodí a emulátor to
ohlásí zprávou. Zásah pak zopakujte.

MCP: `emu_media_eject`, `emu_media_insert`, `emu_periph_attach`
a `emu_periph_detach` (Quick Disk a karta Unicard) bez argumentu `discard_unsaved` takový
zásah odmítnou chybou `Unsaved changes: ...` se jménem média, souborem
a důvodem; s `discard_unsaved: true` zahodí změny média, které příkaz
zavírá, a výsledek nese `discarded_unsaved`: seznam zahozených médií
(`["FDD 0"]`, `["Quick Disk"]`, prázdný = nic se nezahodilo). Zahodí se změny
média vloženého v okamžiku provedení příkazu. RAM disky MCP nastavení nemají.

Příkaz MOUNT karty Unicard (firmwary 0.26 a 0.37) mechaniku uživatele, jejíž
změny nejde uložit, nepřevezme a skončí chybou, kterou program vidí (i MOUNT
s prázdnou cestou); mechanika zůstane uživateli. Konfiguraci jednotky, kterou
MOUNT zapsal na kartu SD, emulátor nechá (jako firmware): karta ji zkusí
znovu při dalším zapnutí. Firmware uc1 mechaniku také nechá,
chyba je jen na konzoli. Při ukončení emulátoru se chyba uložení RAM
disku jen ohlásí (konzole); obrazy disket a Quick Disku, které uložit
nejde, ukáže při zavření okna okno **Disk images not saved** (viz
Ukončení s neuloženými obrazy níže).

RAM disk ochranu proti zápisu nemá, a tak soubor, do kterého už zapisuje
jiné médium, nedostane. Volbu MZ-1R18 nebo Peziku v menu a v okně Pezik
Settings emulátor odmítne se zprávou a nezmění nic. Příkaz karty MOUNT 4
takového obrazu skončí chybou, kterou program vidí, a dosavadní RAM disk
zůstane. Při startu emulátoru a při načtení snapshotu emulátor stav nastavit
musí: MZ-1R18 nebo Pezik ustoupí (pracuje dál, ale záložní soubor se
nezapisuje, dokud jeho nastavení nezměníte) a RAM disk karty ustoupí jen
Quick Disku nebo disketě (změny zůstanou v paměti, dokud karta obraz znovu
nepřipojí, i když Quick Disk nebo disketa mezitím odejdou: soubor může mít
novější data). Na konzoli je o každém odmítnutí a ustoupení řádek. Stav je
vidět i v emulátoru: ustoupení MZ-1R18 a Peziku ukazuje menu Memory Disk
(Pezik i okno Pezik Settings), odmítnutý obraz a ustoupení RAM disku karty
menu Unicard.

### Uložení obrazu diskety a Quick Disku

Obraz diskety nebo Quick Disku v režimu cached (i **Save and switch**
z režimu discard) emulátor ukládá tak, aby chyba zápisu nikdy nenechala
jen poškozený soubor:

1. Nejdřív zapíše celý obraz z paměti do nového souboru vedle originálu,
   obnovovací kopie `<jméno>.rescue-YYYYMMDD-HHMMSS.<přípona>` (datum
   a čas uložení; když soubor toho jména už existuje, přibude `-1`, `-2`
   ...), například `hra.rescue-20261207-165908.dsk`. Kopie má příponu
   originálu, takže ji výběr souboru ukáže mezi obrazy stejného druhu.
   Kopie se počítá, jen když se celá zapsala na disk a bez chyby zavřela.
2. Když kopii vedle originálu vytvořit ani zapsat nejde (adresář jen pro
   čtení, plný disk), zapíše ji stejným jménem do podadresáře `rescue`
   konfiguračního adresáře (výchozí je adresář programu, v aplikaci pro
   macOS `~/Library/Application Support/<jméno aplikace>/`, jinak
   `--home-dir` nebo `--cfg-dir`); podadresář se založí, až je potřeba.
   Když nejde ani to, uložení skončí chybou a originál zůstane, jak byl.
3. Teprve pak přepíše originál: bez předchozího zkrácení a na místě
   (soubor se nemaže ani nepřejmenovává, pevné odkazy i oprávnění
   souboru zůstanou), na konci ho zkrátí na délku obrazu, je-li delší.
   Smazaný originál vytvoří znovu.
4. Když se originál zapsal celý a bez chyby zavřel, kopii smaže.

Než emulátor originál přepíše, ověří, že má stejný obsah jako při vložení
nebo posledním uložení. Když ho mezitím změnil jiný program (nebo jiná
mechanika emulátoru), originál zůstane, jak je, vznikne jen obnovovací
kopie a emulátor ohlásí chybu ("the file changed on the disk since it was
inserted or last saved ..."). Okno **Unsaved changes** i okno **Disk
images not saved** pak nabídne **Overwrite the file**: uloží změny
z emulátoru přes cizí změnu. Volba platí jen pro médium, u kterého ji
okno ukázalo. MCP soubor takto přepsat neumí: příkaz skončí chybou
`Unsaved changes: ...` a s `discard_unsaved: true` zahodí změny
z emulátoru. Režim direct se neověřuje.

Uložení proto potřebuje volné místo na jednu celou kopii obrazu navíc.
Režim direct zapisuje přímo do souboru a kopii nedělá.

Když se nepovede zápis originálu, kopie zůstane a emulátor ohlásí chybu
s její cestou: "a complete copy of the image is in '<cesta>'". Hlášení
navíc říká, zda tento pokus originál nezměnil ("this attempt did not
change the file"), nebo zda může být neúplný ("the file may be
incomplete"). Změny zůstanou v paměti jako neuložené, vysunutí nebo
výměnu obrazu emulátor odmítne a okno **Unsaved changes** ukáže
v chybě cestu ke kopii (viz Neuložitelné změny výše). Další uložení po
odstranění příčiny (uvolnění místa, povolení zápisu) zapíše do originálu
nejnovější data a kopii smaže; když se obraz mezitím nezměnil, použije
tutéž kopii. Když se nepovede už zápis kopie (ani v konfiguračním
adresáři), hlášení uvede obě chyby a originál zůstane beze změny.

Kopie, která po chybě zůstala, se při vysunutí bez uložení (**Eject
without saving**), výměně, zavření obrazu nebo ukončení emulátoru
nemaže: zůstane na disku a konzole má řádek s její cestou. Smazat ji
musíte sami, až data obnovíte nebo už je nepotřebujete.

### Ukončení s neuloženými obrazy

Když při zavření okna emulátoru mají diskety nebo Quick Disk neuložené
změny, emulátor pozastaví emulaci a zkusí je všechny uložit. Když to
trvá déle, ukáže okno **Quitting** se zprávou "Saving disk images..."
a tlačítkem **Cancel quit**. Když má neuložené změny i páska, zeptá se
nejdřív na pásku (viz devices/cmt.md) a pak teprve ukládá diskety.
Když se uložit povede, emulátor skončí jako dřív.

Když některý obraz uložit nejde, ukáže okno **Disk images not saved**.
U každého takového média (Floppy drive FDD n, Quick Disk) je:

- **File** - soubor obrazu,
- **Error** - chyba uložení (anglicky),
- **Data** - kde jsou aktuální data: úplná v obnovovací kopii ("The
  current image is complete in the recovery copy below. Open the copy
  next time: the original file may be incomplete."), v kopii je jen
  starší stav z dřívějšího neúspěšného uložení ("... holds an older
  state from an earlier failed save."), nebo nikde ("... could not be
  saved anywhere and no copy exists."),
- **Recovery copy** - cesta k obnovovací kopii, pokud existuje,
- **Save as...** - uloží celý aktuální obraz do jiného souboru; po
  úspěchu je u média řádek **Saved as** s cestou.

Tlačítka:

- **Retry** - zkusí znovu uložit všechna média do jejich souborů (třeba
  po uvolnění místa nebo zavření programu, který soubor zamkl). Když se
  všechno uloží, emulátor skončí a kopie smaže; jinak okno ukáže, co
  dál uložit nejde.
- **Save as...** (u média) - otevře výběr souboru v adresáři originálu
  s navrženým jménem `<jméno>-saved.<přípona>`. Obraz se zapíše nejdřív
  do dočasného souboru vedle cíle a teprve celý a ověřený nahradí cíl;
  když se to nepovede, cíl zůstane, jak byl, a u média je chyba "Save
  as failed: ...". Originál, cesta v nastavení ani příznak neuložených
  změn se nemění: emulátor při příštím startu vloží zase původní soubor,
  takže uložený soubor otevřete sami. Odmítne se cíl, který je
  originálem nebo obnovovací kopií některého média, souborem jiného
  vloženého média (disketa, Quick Disk, záloha RAM disku, obraz
  připojeného ROM Disku, kazeta, obraz IDE8 nebo GIDE, výstup tiskárny), souborem, do kterého emulátor zapisuje
  (soubory běžícího zachycení zvuku včetně `capture.json`, záznam zápisů
  PSG), souborem v kartě SD připojené karty Unicard (i když cesta vede
  přes odkaz nebo spojení adresářů), nebo souborem, do kterého v tomtéž
  ukončení uložilo Save as jiné médium.
- **Overwrite the file** (u média) - jen když soubor mezitím změnil jiný
  program: uloží změny z emulátoru přes něj.
- **Cancel quit** (i Esc) - emulátor neskončí, média zůstanou vložená
  i se změnami a emulace pokračuje (pokud ji pozastavilo ukončení).
- **Quit anyway** - skončí bez dalšího pokusu o uložení médií, která okno
  ukázalo. Jejich data zůstanou jen v obnovovací kopii (Data: complete),
  starší kopie má jen starší stav a změny bez úplné kopie se ztratí.
  Hláška nad tlačítky to podle stavu shrnuje.

Když všechna média uložíte přes **Save as...**, tlačítka jsou jen
**Cancel quit** a **Quit**. **Quit** i **Quit anyway** se týkají jen
médií v okně, tak jak byla ukázaná: když se médium mezitím vymění nebo
do něj program znovu zapíše (emulace se rozběhla třeba přes MCP),
emulátor ho při ukončení zkusí uložit znovu a chybu ohlásí na konzoli.
Konzole má o každém kroku řádek začínající `[EXIT]`.

Když se okno zavře během přehrávání záznamu vstupů, emulátor nejdřív
přehrávání zastaví ("Stopping replay playback...") a pak ukládá vaše
média. Když přehrávání zastavit nejde, okno ukáže důvod s tlačítky
**Retry** a **Cancel quit**.

Ukončení bez okna (`--headless`, MCP, automatické běhy, Ctrl+C
v konzoli) se neptá: emulátor média naposledy zkusí uložit stejně, na
konzoli vypíše u každého neuloženého média soubor, chybu a cestu ke kopii
(nebo že se data ztratila) a skončí návratovým kódem 5 místo 0 (viz
[Automatické běhy](mcp-server/headless-mode.md#automatické-běhy)). Po
**Quit anyway** a **Quit** v okně je návratový kód 0. RAM disky
(MZ-1R18, Pezik) a druhá mechanika Quick Disku karty Unicard do tohoto
okna nepatří.

### Obnova dat z obnovovací kopie

Obnovovací kopie je úplný obraz média z okamžiku uložení. Najdete ji:

- v hlášení chyby (okno Unsaved changes, řádek Error) a v okně Disk
  images not saved (řádek Recovery copy),
- na konzoli (řádky `[EXIT]` při ukončení a řádek "stays in" při
  vysunutí bez uložení),
- vedle originálu jako `<jméno>.rescue-YYYYMMDD-HHMMSS[-N].<přípona>`,
  nebo v podadresáři `rescue` konfiguračního adresáře.

Postup:

1. Platí kopie, kterou ukázalo poslední hlášení. Když jich pro tentýž
   obraz zůstalo víc, nejnovější stav má ta s nejpozdějším datem a časem
   ve jméně. Kopie, o které okno Disk images not saved říká, že má jen
   starší stav, aktuální data nemá.
2. Kopii můžete rovnou vložit do mechaniky (Mount, Recent) a pracovat
   s ní jako s obrazem.
3. Chcete-li ji vrátit na místo originálu, vysuňte obraz nebo ukončete
   emulátor (vložený obraz by emulátor do originálu mohl zapsat znovu),
   originál přejmenujte nebo smažte a kopii přejmenujte na jméno
   originálu. Originál po chybě "the file may be incomplete" bývá
   neúplný; nepoužívejte ho, dokud data nepotvrdíte.
4. Kopie po chybě emulátor sám nemaže. Až data obnovíte, zbylé kopie
   smažte.

## Karta Unicard

Karta Unicard s kartou SD (adresář na disku počítače) a volbou firmwaru:
uc1 a uc3 0.37 na MZ-800, uc3 0.26 na MZ-700 a MZ-1500 (menu HW & Devices >
Unicard). Firmware, karta SD, zavedení manažeru, jednotky karty, síť karty
(síťový kabel je ve výchozím stavu zapojený) a rozdíly proti skutečné kartě
viz [devices/unicard.md](devices/unicard.md).

## Karta GIDE (experimentální)

Karta Tilmanna Reha (1995) se dvěma pevnými disky IDE a hodinami reálného
času, na všech třech počítačích, ve výchozím stavu odpojená (menu HW &
Devices > GIDE (experimental)). V emulátoru vznikla podle dokumentace a nebyla
ověřená na skutečné desce. Systém z ní zavést nejde. Porty, obrazy disků,
chování při záznamu vstupů a snapshotu viz [devices/gide.md](devices/gide.md).

## Rozšiřující jednotky (MZ-700)

Emulátor MZ-700 umí připojit volitelné rozšiřující jednotky skutečného MZ-700
z menu **HW & Devices** (každá jednotka má vlastní podmenu s volbami
a položkou **Settings...**, oknem se všemi volbami jednotky);
výchozí stav je žádná nepřipojená.

| Jednotka | Popis |
|----------|-------|
| PCG-700 (HAL) | programovatelný generátor znaků, 2 kB RAM pro znaky 80h-FFh, viz [devices/pcg700.md](devices/pcg700.md) |
| SUC 80-column kit | 80 sloupců x 25 řádků z existující VRAM (kit klubu Sharp Users Club UK), viz [devices/suc80.md](devices/suc80.md) |
| K&P 80 Column Card | 80sloupcová karta Kersten & Partner s vlastní videopamětí a výstupem na druhý monitor (okno K&P 80 Column Monitor), viz [devices/kp80.md](devices/kp80.md) |

Rozšiřující jednotky sdílejí datovou sběrnici Z80 jako na skutečném stroji:
každá deklaruje, jak ji budí (jen zápis, třístavový budič, část bitů), zápis
dostanou všechny jednotky dekódující adresu a čtení se skládá z odpovědí
všech. Bity, které nikdo nebudí, vrací model nebuzené sběrnice (výchozí
poslední bajt přečtený z paměti; volitelně konstanta, sekce INI `[DEVBUS]`
klíče `bus_idle`, `bus_idle_value`) - na skutečném hardwaru neměřeno. Dva
budiče na stejných bitech jsou kolize; výchozí politika druhé zařízení
nepřipojí (`conflict = refuse`), politiky `and` a `first` jsou modely pro
pokusy a každé čtení s kolizí hlásí. Kdo vlastní kterou adresu ukazuje okno
debuggeru Bus Map ([debugger/bus-map.md](debugger/bus-map.md)).

## MAX SPEED benchmark

Měření efektivity emulace v režimu MAX SPEED - kolik "času skutečného MZ-800"
se stihne vykonat za jednu reálnou sekundu (100 % = rychlost reálného hardwaru).
Okno otevřete přes menu **Emulator -> MAX SPEED Benchmark...**, klávesa `Alt + T`
vypíše report na konzoli a `Alt + Shift + T` měření resetuje. Pro headless měření
slouží volba `--maxspeed-bench`.

Podrobnosti viz [`maxspeed-benchmark.md`](maxspeed-benchmark.md).

## Okno About a DSK Tools

**About...** (kořenové menu, pravé tlačítko myši nad obrazem) ukazuje verzi
a build, fotku stroje (roste s měřítkem UI až do šířky textu), webovou
stránku, copyright (2015 až rok sestavení), poděkování a licenci. **Close**
nebo Esc okno zavře; Esc, který zavírá nabídku webového odkazu, zavře jen
nabídku. Okno se otevírá jen z menu, při prvním startu se samo neotevře.

**Tools -> DSK Tools...** otevře okno **DSK Tools - mzdisk**: nástroje pro
obrazy DSK jsou v samostatné aplikaci mzdisk. **Copy URL** zkopíruje adresu
její stránky projektu, **Open URL** ji otevře ve webovém prohlížeči (když
prohlížeč otevřít nejde, okno to řekne a zůstane otevřené) a **Close** (i
Enter nebo Esc) okno zavře. Když má okno fokus, platí globální klávesové
zkratky.

## Kontrola nových verzí

Emulátor ve výchozím stavu kontroluje přes internet nové verze **jednou
týdně**. Při prvním startu (i se starším `.ini` souborem bez volby) použije
tuto výchozí hodnotu bez ptaní a uloží ji do `.ini` souboru; okno nastavení
se samo neotevře. Tento start se zároveň počítá jako poslední kontrola,
takže první kontrola proběhne až za týden a první start neukáže okno
s jejím výsledkem.

**Tools -> Version Check -> Version Check Setup** nastaví periodu a proxy
server; perioda **never** kontrolu vypne. **Tools -> Version Check -> Make
Online Version Check** zkontroluje hned. Perioda uložená v `.ini` souboru,
i never, platí vždy.

Běhy bez okna (`--headless`, `--mcp-pipe`) a běhy s `--no-version-check`
výchozí hodnotu nepoužijí: když `.ini` soubor periodu nemá, zůstane
nevyplněná a kontrola se nespustí. S `--no-version-check` se při tomto
startu nekontroluje ani tehdy, když by podle periody uložené v `.ini`
souboru kontrola byla na řadě. Starší volba `--no-first-run-windows` je
zastaralá a má stejný účinek.


## Známé problémy

### ImGui

Pokud narazíte na problém, kde si aplikace pamatuje špatnou velikost nebo pozici oken,
můžete editovat nebo smazat soubor `mz800emu-imgui.ini`.
