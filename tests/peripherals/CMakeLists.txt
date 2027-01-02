# Testy tohoto adresáře v režimu offline sítě karty Unicard (i přímé
# add_test(), cmake/AddMzTest.cmake mz_tests_unicard_net_offline()).
mz_tests_unicard_net_offline()

mz_add_test(ctc8253
    TYPE     EMU
    SOURCES  test_ctc8253.c
    LABELS   "emu;peripherals"
)

mz_add_test(pio8255
    TYPE     EMU
    SOURCES  test_pio8255.c
    LABELS   "emu;peripherals"
)

mz_add_test(cursor556
    TYPE     EMU
    SOURCES  test_cursor556.c
    LABELS   "emu;peripherals"
)

mz_add_test(keyboard_numpad_joy
    TYPE     EMU
    SOURCES  test_keyboard_numpad_joy.c
    LABELS   "emu;peripherals"
)

mz_add_test(psg
    TYPE     EMU
    SOURCES  test_psg.c
    LABELS   "emu;peripherals"
)

mz_add_test(unicard
    TYPE     EMU
    SOURCES  test_unicard.c
    LABELS   "emu;peripherals"
)

# Model FatFs R0.13a nad adresářem hostitele (unicard_ff.h): jména 8.3 a LFN,
# CP852, pořadí výpisu, f_lseek / f_truncate, adresářová položka do f_sync.
mz_add_test(unicard_ff
    TYPE     EMU
    SOURCES  test_unicard_ff.c
    LABELS   "emu;peripherals;unicard"
)

# Modul firmwaru uc3-0.37 přes porty karty: identifikace, stav, zrcadla 52h/53h,
# RKEY, soubor, READDIR, MOUNT, GETCONFIG STATUS, COPY podle emulovaného času.
mz_add_test(unicard_uc3_037
    TYPE     EMU
    SOURCES  test_unicard_uc3_037.c
    LABELS   "emu;peripherals;unicard"
)

# ROM Disk (romdisk.h, plán R1) přes obsluhu portů MZ-800: čtení, REWIND,
# zápis bez účinku, báze 0F8h a 0A8h, kolize s MZ-1R18, stav Unicard.
mz_add_test(romdisk
    TYPE     EMU
    SOURCES  test_romdisk.c
    LABELS   "emu;peripherals"
)

# Síť modulu uc3-0.37 nad vrstvou hostitele (E7b-3): linka, DHCP s virtuálním
# serverem i bez něj, NTP, TCP přes echo server na 127.0.0.1 (přeplnění fronty,
# vytažený kabel, opakování, nová adresa z DHCP), DNS přes tabulku jmen.
mz_add_test(unicard_uc3_037_net
    TYPE     EMU
    SOURCES  test_unicard_uc3_037_net.c
    LABELS   "emu;peripherals;unicard"
)

# Načtení stavu modelu pcb lwIP (uc3-0.26 i uc3-0.37, každý modul zvlášť):
# poškozená fronta odesílání stav odmítne.
mz_add_test(unicard_pcb_state
    TYPE     EMU
    SOURCES  test_unicard_pcb_state.c
    LABELS   "emu;peripherals;unicard"
)

# Síť karty přes sokety hostitele (unicard_net_host.h) s falešným modulem:
# fakty jen v bodě B_f, režim offline (MZ800EMU_UNICARD_NET z mz_add_test()),
# politika adres a portu MCP, echo a zavření protistranou na 127.0.0.1,
# výpadek, překlad jména localhost ve vlákně, volba kabelu zásahem.
mz_add_test(unicard_net_host
    TYPE     EMU
    SOURCES  test_unicard_net_host.c
    LABELS   "emu;peripherals;unicard"
)

# Pravidla sítě karty (unicard_net_policy.h): profily, rozbor net_allow
# a net_deny, třídy adres, pořadí vyhodnocení, jména pro resolver, token
# bucket s injektovaným časem.
mz_add_test(unicard_net_policy
    TYPE     EMU
    SOURCES  test_unicard_net_policy.c
    LABELS   "emu;peripherals;unicard"
)

mz_add_test(wd279x
    TYPE     EMU
    SOURCES  test_wd279x.c
    LABELS   "emu;peripherals"
)

mz_add_test(sfd800_board
    TYPE     EMU
    SOURCES  test_sfd800_board.c
    LABELS   "emu;peripherals;fdc"
)

mz_add_test(gdg_mirror
    TYPE     EMU
    SOURCES  test_gdg_mirror.c
    LABELS   "emu;peripherals"
)

# HW scroll MZ-800: zápis registru uprostřed řádku nesmí přemapovat pixely,
# které paprsek už vykreslil; ladicí settery v jednotkách portu.
mz_add_test(hwscroll
    TYPE     EMU
    SOURCES  test_hwscroll.c
    LABELS   "emu;peripherals"
)

# Kreslení řádku grafiky MZ-800: celé buňky naráz dají stejný obraz jako
# kreslení bod po bodu (všech osm režimů DMD, paleta, scroll).
mz_add_test(fb_rowfill
    TYPE     EMU
    SOURCES  test_fb_rowfill.c
    LABELS   "emu;peripherals"
)

# Bootstrap --run-mzf (MZ-800 mód) nastavuje DMD cestou OUT CEh
# (GATE0 CTC0), ne přímým zápisem g_gdg.regDMD.
mz_add_test(mz800_bootstrap_dmd
    TYPE     EMU
    SOURCES  test_mz800_bootstrap_dmd.c
    LABELS   "emu;peripherals"
)

# Kód zařízení v BC při přímém spuštění MZF ([CMT] run_mzf_device): zápis
# volby (jména, čísla, neplatné), tabulka pro 700 / 800 / 1500, nastavení,
# klíč INI a BC po bootstrapu.
mz_add_test(bootstrap_device
    TYPE     EMU
    SOURCES  test_bootstrap_device.c
    LABELS   "emu;peripherals;cmt"
)

# Stav registrů GDG MZ-800 po resetu jako na HW (paleta černá, DMD 0,
# okraj 0; simulace netlistu GDG).
mz_add_test(mz800_gdg_reset
    TYPE     EMU
    SOURCES  test_mz800_gdg_reset.c
    LABELS   "emu;peripherals"
)

# Model WAIT u přístupu CPU do VRAM přes GDG (mz800_vramwait.h): případy
# ze simulace netlistu GDG (čtení vždy čeká, zápis přes buffer).
mz_add_test(mz800_vramwait
    TYPE     EMU
    SOURCES  test_mz800_vramwait.c
    LABELS   "emu;peripherals"
)

mz_add_test(printer
    TYPE     EMU
    SOURCES  test_printer.c
    LABELS   "emu;peripherals"
)

mz_add_test(mz1p16_emu
    TYPE     EMU
    SOURCES  test_mz1p16_emu.c
    LABELS   "emu;peripherals;mz1p16"
)

# Stav transportu CMT: invariant "bez pásky STOP", snapshot bez pásky,
# eject/stop bez pásky a přehrání nové pásky od začátku.
mz_add_test(cmt_state
    TYPE     EMU
    SOURCES  test_cmt_state.c
    LABELS   "emu;peripherals;cmt"
)

# Výpis adresáře pro --cmt <adresář> (krok S28): přípony, pořadí podle jména
# (čísla jako čísla) a podle času, podadresáře do hloubky, diakritika,
# podadresář-odkaz se neprochází.
mz_add_test(cmt_cli_dir
    TYPE     EMU
    SOURCES  test_cmt_cli_dir.c
    LABELS   "emu;peripherals;cmt"
)

# Časová základna kazety podle krystalu: takty pulzů z WAV, z profilu
# v T-stavech a z MZF, převod pozice ze snapshotu starší verze.
mz_add_test(cmt_clock
    TYPE     EMU
    SOURCES  test_cmt_clock.c
    LABELS   "emu;peripherals;cmt"
)

# Vlastní délky pulzů Virtual CMT a hlavičky CMTSPEED zařízení UniCMT v MZT.
mz_add_test(cmt_unicmt
    TYPE     EMU
    SOURCES  test_cmt_unicmt.c
    LABELS   "emu;peripherals;cmt"
)

# Rozšíření cmt_tmz: index pásky z TMZ (řídicí bloky CONTROL), otevření bloku
# přes tmz_player, páska bez signálu, vysunutí během pauzy a nové otevření.
mz_add_test(cmt_tmz
    TYPE     EMU
    SOURCES  test_cmt_tmz.c
    LABELS   "emu;peripherals;cmt"
)

# Úpravy vložené pásky: mazání, přesun a vložení bloků, invarianty
# indexu, kurzor, příznak neuloženo, pauza na švu, řídicí bloky, značka
# checkpointu a snapshot po úpravách.
mz_add_test(cmt_tmz_edit
    TYPE     EMU
    SOURCES  test_cmt_tmz_edit.c
    LABELS   "emu;peripherals;cmt"
)

# Analýza surového bloku 0x18: kopie pulzů a její chyby, řádky
# (krátké neznámé úseky vynechané, ZX a překryv souborů), soubory ADDABLE /
# STAYS_RAW / opravené, uplatnění Add a Replace (pulzy surových řádků
# v původním pořadí, pauzy jako záznam, mez playeru), odmítnutí zastaralého
# výsledku, prázdný blok, histogram.
mz_add_test(cmt_tmz_analyze
    TYPE     EMU
    SOURCES  test_cmt_tmz_analyze.c
    LABELS   "emu;peripherals;cmt"
)

# Nástroje nad páskou: informace o pásce (bloky 0x32 a 0x43,
# cizí položky, zápis beze změny), kontrola pásky (nálezy s číslem bloku),
# převod bloku 0x46 na jiný profil zapisovače (MZF bajtově shodné).
mz_add_test(cmt_tmz_meta
    TYPE     EMU
    SOURCES  test_cmt_tmz_meta.c
    LABELS   "emu;peripherals;cmt"
)

# CMT hack nad vloženou páskou: MZF z aktuálního bloku, posun po těle,
# jen hlavička, posun pásky mezi pastmi, bloky bez MZF a s jiným fsize.
mz_add_test(cmthack_tape
    TYPE     EMU
    SOURCES  test_cmthack_tape.c
    LABELS   "emu;peripherals;cmt"
)

# Direct Save: patch zápisových rutin ROM nad všemi vestavěnými obrazy dolní
# ROM (signatura, XOR beze změny, odinstalace vrátí obraz), patch podle
# hacku a nastavení, výměna ROM, zásah menu jen ve STOP, pasti OUT 03h
# (WHEAD / WDATA) a OUT 04h (VERFY). Obrazy ROM MZ-700 a MZ-1500 jsou
# přilinkované jako data (jádro testů je MZ-800).
mz_add_test(cmthack_save
    TYPE     EMU
    SOURCES  test_cmthack_save.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz700/memory/ROM/ROM_MZ700_13A_0000.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz700/memory/ROM/ROM_MZ700_9A_0000.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/memory/ROM/ROM_MZ1500_0000.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/memory/ROM/ROM_MZNEWMON_0000.c
    LABELS   "emu;peripherals;cmt"
)

# Testovací pásky pro tests/mcp/test_cmt_tmz.py (tests/data/cmt/): generátor
# z malých syntetických MZF; porovná uložené soubory, s MZTEST_REGEN_CMT_DATA=1
# je zapíše.
mz_add_test(cmt_testdata
    TYPE     EMU
    SOURCES  test_cmt_testdata.c
    LABELS   "emu;peripherals;cmt"
)
target_compile_definitions(test_cmt_testdata PRIVATE
    MZTEST_CMT_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data/cmt"
)

# Import pásky do TMZ v paměti (cmt_tmz_import.h): zdroj podle přípony,
# MZF a MZT jako bloky 0x46 MZ800EMU-CMT, shoda signálu s mztape.
mz_add_test(cmt_tmz_import
    TYPE     EMU
    SOURCES  test_cmt_tmz_import.c
    LABELS   "emu;peripherals;cmt"
)

# Buffer hran záznamu (cmt_tmz_record.h): úseky mezi hranami, ignorovaná
# stejná úroveň, odmítnutý nerostoucí čas, meze položek a délky (zmenšené
# testovacím setterem), dělení úseku nad UINT32_MAX, begin po discard.
mz_add_test(cmt_tmz_record
    TYPE     EMU
    SOURCES  test_cmt_tmz_record.c
    LABELS   "emu;peripherals;cmt"
)

# Fronta zásahů GUI do zařízení: zařazení nic neprovede, vyřídí až
# device_request_poll() (emu vlákno), při replay odmítnuto, zámek stavu
# zařízení držený UI zásahy odloží.
mz_add_test(device-request
    TYPE     EMU
    SOURCES  test_device_request.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do FDC (fdc_request.h): stav FDC se změní až v
# device_request_poll(), při replay se zásah neprovede.
mz_add_test(fdc-request
    TYPE     EMU
    SOURCES  test_fdc_request.c
    LABELS   "emu;peripherals"
)

# Tentýž soubor obrazu diskety ve více mechanikách (fdc.h): druhé vložení
# je chráněné proti zápisu, zápis do souboru smí jen jedna mechanika.
mz_add_test(fdc-shared-image
    TYPE     EMU
    SOURCES  test_fdc_shared_image.c
    LABELS   "emu;peripherals"
)

# Vložení diskety bez zápisu cesty do INI (fdc_mount_dskfile_keep_cfg(),
# MCP media_insert s bytes_b64): klíč cesty se nemění ani při novém otevření
# téhož obrazu (read-only, režim úložiště) ani při neúspěchu.
mz_add_test(fdc-keep-cfg
    TYPE     EMU
    SOURCES  test_fdc_keep_cfg.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do Quick Disku (qdisk_request.h): stav QD se změní až
# v device_request_poll(), při replay se zásah neprovede.
mz_add_test(qdisk-request
    TYPE     EMU
    SOURCES  test_qdisk_request.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do RAM disků (ramdisk_request.h): realokace a odpojení
# až v device_request_poll(), při replay se zásah neprovede.
mz_add_test(ramdisk-request
    TYPE     EMU
    SOURCES  test_ramdisk_request.c
    LABELS   "emu;peripherals"
)

mz_add_test(rrd-core
    TYPE     EMU
    SOURCES  test_rrd_core.c
    LABELS   "emu;peripherals"
)

# Matice přechodů menu MZ-1R18 a overlay karty (E23): po každém kroku
# délka a SHA-256 zálohy uživatele i obrazu karty, geometrie a typ.
mz_add_test(ramdisk-menu-matrix
    TYPE     EMU
    SOURCES  test_ramdisk_menu_matrix.c
    LABELS   "emu;peripherals"
)

# Změna záložního souboru MZ-1R18 za běhu (E23b B3): starý soubor dostane
# paměť starého média, nový se jen načte.
mz_add_test(ramdisk-path-change
    TYPE     EMU
    SOURCES  test_ramdisk_path_change.c
    LABELS   "emu;peripherals"
)

# Jeden zapisovatel na fyzický soubor média (E25 P2: stejná cesta, jiná
# cesta, pevný odkaz; MZ-1R18, overlay karty, Pezik, Quick Disk) a smíření
# RAM disků po snapshotu (E25 N14, P-M): obsah souborů po odpojení a uložení.
mz_add_test(ramdisk-single-writer
    TYPE     EMU
    SOURCES  test_ramdisk_single_writer.c
    LABELS   "emu;peripherals"
)

# Matice přechodů médií (E27): Quick Disk a FDD v režimech CACHED, DIRECT,
# DISCARD, MZ-1R18 a Pezik x ochrana, režim, změna souboru, vysunutí,
# převzetí x neuložené změny, jiný zapisovatel, nečitelný, chybějící
# a kratší soubor. Soubor se ověřuje až po vysunutí nebo odpojení.
mz_add_test(media-transitions
    TYPE     EMU
    SOURCES  test_media_transitions.c
    LABELS   "emu;peripherals"
)

# Uložení obrazu FDD a Quick Disku přes obnovovací kopii (rc-save E2a):
# vložená chyba v každé fázi kopie i originálu při vysunutí, výměně
# a "Save and switch", pevný odkaz, soubor jen pro čtení, zahození.
# Po revizi: náhradní kopie v <profil>/rescue, obnovení smazaného obrazu.
mz_add_test(media-safe-save
    TYPE     EMU
    SOURCES  test_media_safe_save.c
    LABELS   "emu;peripherals"
)

# Neuložené změny FDD a Quick Disku se neuvolní bez uložení ani souhlasu
# (rc-save2): odmítnutý zásah nechá příznak změn (i zásah se zahozením),
# kontrola proveditelnosti před uložením.
mz_add_test(media-release-guard
    TYPE     EMU
    SOURCES  test_media_release_guard.c
    LABELS   "emu;peripherals"
)

# Příprava ukončení (rc-save E2b): poslední pokus o uložení FDD a Quick Disku
# s vloženou chybou (kopie shodná s pamětí, ztráta, starší kopie, Retry,
# konečné rozhodnutí), uvolnění po neúspěšné přípravě neuloží znovu a kopii
# nesmaže, požadavek z UI i během přehrávání, obrazy záznamu se neukládají.
mz_add_test(media-exit
    TYPE     EMU
    SOURCES  test_media_exit.c
    LABELS   "emu;peripherals"
)

# Záložní soubory RAM disků: relativní cesta (výchozí rd-<platforma>.dat)
# se převádí vůči cfg_dir, ne vůči aktuálnímu adresáři procesu.
mz_add_test(ramdisk-backup-path
    TYPE     EMU
    SOURCES  test_ramdisk_backup_path.c
    LABELS   "emu;peripherals"
)

# Soubory s diakritikou v cestě (S30): kořen baseui_tools (ROM, MemExt,
# IDE8, disketa a QD v režimu Direct, Unicard) a přímá otevření souborů
# (symboly, eventlog, Memory Heatmap, MemExt load, tiskárna) v locale
# emulátoru i "C".
mz_add_test(utf8-root-paths
    TYPE     EMU
    SOURCES  test_utf8_root_paths.c
    LABELS   "emu;peripherals"
)

# Kořen SD karty Unicard a FLASH MemExt Luftner s relativní cestou vůči
# cfg_dir, ne vůči aktuálnímu adresáři procesu.
mz_add_test(cfg-dir-media-paths
    TYPE     EMU
    SOURCES  test_cfg_dir_media_paths.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do MemExt (memext_request.h): připojení a načtení souboru
# až v device_request_poll(), při replay se zásah neprovede.
mz_add_test(memext-request
    TYPE     EMU
    SOURCES  test_memext_request.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do IDE8 a Unicardu (ide8_request.h, unicard_request.h):
# změna až v device_request_poll(), při replay se zásah neprovede.
mz_add_test(ide8-unicard-request
    TYPE     EMU
    SOURCES  test_ide8_unicard_request.c
    LABELS   "emu;peripherals"
)

# Dočasný obraz IDE8 (ide8_drive_open_temp_image(), S36): smaže se při
# vysunutí, vložení jiného obrazu a odpojení disku; obraz uživatele nikdy.
mz_add_test(ide8-temp-image
    TYPE     EMU
    SOURCES  test_ide8_temp_image.c
    LABELS   "emu;peripherals"
)

# Řadič IDE8 přes porty: LBA a CHS, meze adres, růst obrazu jen zápisem, počet 0 = 256,
# odpojený disk, zrušení přenosu vysunutím.
mz_add_test(ide8-ata
    TYPE     EMU
    SOURCES  test_ide8_ata.c
    LABELS   "emu;peripherals"
)

# Soubor obrazu IDE8: založení jen na pokyn uživatele, jeden zapisovatel (IDE8 a GIDE),
# ochrana proti zápisu, volba připojení v INI.
mz_add_test(ide8-image
    TYPE     EMU
    SOURCES  test_ide8_image.c
    LABELS   "emu;peripherals"
)

# Vložení média z GUI (fdc_request_mount, qdisk_request_mount,
# ide8_request_set_image, cmt_request_open) a uložené INI: cesta obrazu
# v sekci zařízení a v [RECENT_MEDIA] (páska jen v historii).
mz_add_test(media-request-ini
    TYPE     EMU
    SOURCES  test_media_request_ini.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do tiskárny (printer_request.h): standard, zachytávání
# a zavření souboru až v device_request_poll(), při replay neprovedeno.
mz_add_test(printer-request
    TYPE     EMU
    SOURCES  test_printer_request.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do přepínačů stroje (mzarch_request.h): SW1 a PSG1 až
# v device_request_poll(), při replay neprovedeno.
mz_add_test(mzarch-request
    TYPE     EMU
    SOURCES  test_mzarch_request.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do ROM (rom_request.h): výběr ROM a nastavení uživatelské
# ROM až v device_request_poll(), při replay neprovedeno.
mz_add_test(rom-request
    TYPE     EMU
    SOURCES  test_rom_request.c
    LABELS   "emu;peripherals"
)

# Zásahy GUI do kazety (cmt_request.h): otevření, rychlost, pulzy, rychlost
# bloku, CMT hack, Fix FNAME a polarita až v device_request_poll(), při
# replay neprovedeno.
mz_add_test(cmt-request
    TYPE     EMU
    SOURCES  test_cmt_request.c
    LABELS   "emu;peripherals"
)

# Zásahy úprav pásky (cmt_request.h): smazání, přesun, import a export
# celé pásky až v device_request_poll(), kódování seznamu bloků do rozsahů,
# kontrola čítače výměn pásky, odmítnutí při replay, výsledek úpravy pro okno.
mz_add_test(cmt-request-edit
    TYPE     EMU
    SOURCES  test_cmt_request_edit.c
    LABELS   "emu;peripherals;cmt"
)

# Zásahy nástrojů nad páskou (cmt_request.h): kopie pulzů surového
# bloku a její vyzvednutí, uplatnění analýzy (zásah drží odkazy do provedení),
# zápis informací o pásce (kopie formuláře), převod profilu bloku, kontrola
# čítače výměn pásky, odmítnutí při replay, výsledek úpravy pro okno.
mz_add_test(cmt-request-analyze
    TYPE     EMU
    SOURCES  test_cmt_request_analyze.c
    LABELS   "emu;peripherals;cmt"
)

# Zásahy GUI do joysticků (joy_request.h): typ zařízení až
# v device_request_poll(), při replay neprovedeno.
mz_add_test(joy-request
    TYPE     EMU
    SOURCES  test_joy_request.c
    LABELS   "emu;peripherals"
)

# Jádro devbus (sběrnice volitelných zařízení, plán D1): registr, připojení,
# kolize, dispečerské tabulky portů a MMIO, volby a INI, události životního
# cyklu, sekundární video výstup. Adaptér nahrazuje falešný st_DEVBUS_ARCH_OPS,
# zařízení devbus_dummy.c existuje jen v testech.
mz_add_test(devbus
    TYPE     EMU
    SOURCES  test_devbus.c devbus_dummy.c
    LABELS   "emu;peripherals"
)

# devbus: čistá rezoluce čtení sdílené sběrnice (devbus_resolve.c): pravidla
# 1-5 (nebudící, jediný budič + idle, PARTIAL, otevřený kolektor, kolize
# s politikou AND / FIRST / REFUSE), jména a parsování. Bez závislostí.
mz_add_test(devbus_resolve
    TYPE     STANDALONE
    SOURCES  test_devbus_resolve.c
             ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/devbus/devbus_resolve.c
    LABELS   "standalone;peripherals;devbus"
)

# devbus: komponenta snapshotu "devbus" (round-trip, starší snapshot odpojí,
# neznámé id a vyšší verze stavu = varování, pin INI), hash periph beze změny
# bez připojeného zařízení, zásahy GUI přes device_request (replay odmítne).
mz_add_test(devbus_snapshot
    TYPE     EMU
    SOURCES  test_devbus_snapshot.c devbus_dummy.c
    LABELS   "emu;peripherals;snapshot"
)

# Z80 PIO: výklad posledního řídicího bajtu podle stavu automatu PŘED jeho
# zpracováním (zrcadlo g_pioz80_port_a/b_last_ctrl_expect) a čistý dekodér
# pioz80_ctrl_decode().
mz_add_test(pioz80_ctrl_decode
    TYPE     EMU
    SOURCES  test_pioz80_ctrl_decode.c
    LABELS   "emu;peripherals"
)

# Oddělení modulů firmwaru karty Unicard (devdoc/unicard/firmware-moduly.md):
# kontrola zdrojáků bez sestavení - moduly fw/<id>/ se navzájem neuvádějí,
# mimo fw/ a registr se moduly neuvádějí jménem ani identifikátorem, registr
# má pro každý modul podmínku vypnutí (cmake/UnicardFw.cmake). Bez interpretu
# Python3 se test nezaregistruje.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(
        NAME    unicard_fw_separation
        COMMAND ${Python3_EXECUTABLE} -I
                ${CMAKE_CURRENT_SOURCE_DIR}/test_unicard_fw_separation.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(unicard_fw_separation PROPERTIES
        LABELS      "peripherals;unicard;python"
        TIMEOUT     60
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
    )
endif()

# Reset MZ z karty Unicard uc3-0.37 (BOOT 07h, GDGSYNC FFh) za běhu a shoda při
# přehrání záznamu vstupů (MCP pipe, mz800emu). Registrováno tady, ne
# v tests/mcp/CMakeLists.txt (ten patří přejímací zkoušce uctest).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_reset_replay
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_reset_replay.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_reset_replay PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;replay"
        TIMEOUT 300
    )
endif()

# Síť karty Unicard v záznamu vstupů (E7b-2, E7b-3): program na MZ ovládá
# kartu uc3-0.37 (DNS, TCP) proti echo serveru na 127.0.0.1, přehrání bez
# soketu se shodnými výsledky programu a otiskem, kabel za záznamu, starší
# záznam, strop dat, výpadek po načtení snapshotu, krok zpět (mz800emu).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_net_replay
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_net_replay.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    # strop dat sítě (bod 4) jen v binárce s háčky (MZ_TEST_HOOKS), bez nich SKIP bodu
    if(MZ_TEST_HOOKS)
        set(_unet_hooks_env "MZ800EMU_TEST_HOOKS_BUILT=1")
    else()
        set(_unet_hooks_env "MZ800EMU_TEST_HOOKS_BUILT=0")
    endif()
    set_tests_properties(mcp_unicard_net_replay PROPERTIES
        ENVIRONMENT "${_unet_hooks_env}"
        LABELS  "e2e;mcp;pipe;unicard;replay"
        TIMEOUT 300
    )
endif()

# NET karty Unicard 0.37 (E7b-4): síťová hra přes malou relay na 127.0.0.1
# (tests/mcp/unicard_relay.py), JSON řádky i WebSocket, časový limit, ztráta
# spojení, výchozí relay v režimu offline (mz800emu).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_netgame
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_netgame.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_netgame PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
    )
endif()

# Svazek cloud: karty Unicard 0.37 (E7b-5): výpis, stažení (chunked,
# Content-Length, do konce spojení), průběh, STORNO, chyby, kontrola na pozadí
# po 60 s, snapshot, kabel, výchozí server offline, Read-only SD; malý HTTP
# server na 127.0.0.1 (tests/mcp/unicard_cloud_server.py) (mz800emu).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_cloud
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_cloud.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_cloud PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
    )
endif()

# Fronta vzdálených kláves karty Unicard 0.37 (RKEY) přes MCP unicard_rkey,
# záznam vložení a jeho přehrání, chyby bez fronty (mz800emu).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_rkey
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_rkey.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_rkey PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;replay"
        TIMEOUT 300
    )
endif()

# Zavedení manažeru karty Unicard 0.37 po resetu přes zavaděč SROM (F8h/F9h, A8h/A9h).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_srom_boot
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_srom_boot.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_srom_boot PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
    )
endif()

# ROM Disk (plán R1): zavedení programu IPL z obrazu, převod starších INI
# (MZ-1R18 typ ROM, boot_srom) a snapshotu, klíče MCP ROMDISK/*.
if(Python3_FOUND)
    add_test(
        NAME    mcp_romdisk
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_romdisk.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_romdisk PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;snapshot"
        TIMEOUT 300
    )
endif()

# Stav karty Unicard ve snapshotu, v kroku zpět a v otisku stavu (E8): uc3-0.37
# a uc1-rev60 na mz800emu, uc3-0.26 na mz1500emu.
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_state_snapshot
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_state_snapshot.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    add_test(
        NAME    mcp_unicard_state_snapshot_mz1500emu
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_state_snapshot.py mz1500emu
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_state_snapshot mcp_unicard_state_snapshot_mz1500emu PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;snapshot"
        TIMEOUT 900
    )
endif()

# Jednotky karty Unicard 0.37 v zařízeních emulátoru (E4b): FDC, Quick Disk, RAM disk.
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_units
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_units.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_units PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
    )

    # E24: vlastnictví mechanik FDD 0 až 3 a Quick Disku (karta proti uživateli):
    # přechody karty, MOUNT, vložení a vysunutí přes MCP, reset, snapshot,
    # Managed FDC a Read-only SD mezi procesy; obrazy a INI po krocích a po ukončení.
    add_test(
        NAME    mcp_unicard_media_owner
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_media_owner.py owner37
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_media_owner PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;snapshot"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    # E24b: týž sled s kartou, která zavádí přes Quick Disk (boot_srom = 0).
    add_test(
        NAME    mcp_unicard_media_owner_loader
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_media_owner.py owner37l
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_media_owner_loader PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;snapshot"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # E19 R03: obsah RAM disku karty (obraz SRAM na SD) ve snapshotu.
    add_test(
        NAME    mcp_unicard_ramdisk_snapshot
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_ramdisk_snapshot.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_ramdisk_snapshot PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;snapshot"
        TIMEOUT 300
    )

    # E25 (pátá revize) a E25b: jeden zapisovatel na soubor (N12: MOUNT 4
    # téhož souboru se odmítne - stejná cesta, pevný odkaz, jiná cesta,
    # kontrola; n12-boot: při startu z INI MZ-1R18 ustoupí), smíření po
    # snapshotu (N13 Quick Disk, N14 Pezik 0E8h a RAM disk karty, P-M záloha
    # Peziku); obsah souborů po ukončení. E25c K2: odmítnutí a ustoupení RAM
    # disku karty ve stavu MCP (media_state `ramdisk`) a ve varování
    # periph_attach. Případy s 026 potřebují mz1500emu (jinak 77, SKIP).
    foreach(_swcase n12-same-037 n12-link-037 n12-path-037 n12-control-037 n12-same-026 n12-link-026
            n12-boot-same-037 n12-boot-link-037
            k2-attach-same-037 k2-attach-control-037 k2-attach-same-026 k2-attach-control-026 k2-boot-qd-037
            k3-nofwstate-037 k3-nofwstate-026
            n13-off n13-virtual n13-cardon-off n13-cardon-virtual n14-e8 n14-e8-fail n14-68 pm-e8 pm-68)
        add_test(
            NAME    mcp_unicard_single_writer_${_swcase}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_single_writer.py ${_swcase}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_unicard_single_writer_${_swcase} PROPERTIES
            LABELS  "e2e;mcp;pipe;unicard;snapshot"
            TIMEOUT 300
            SKIP_RETURN_CODE 77
        )
    endforeach()

    # E20 (druhá revize): snapshot jiné karty nezmění připojený obraz (R03a),
    # stránka 0.26 ve snapshotu (R03b), další pokus po chybě zápisu při
    # přechodu stránky (R07). page a retry potřebují mz1500emu (jinak 77, SKIP).
    foreach(_rdcase identity page retry remount37 remount26 detach37 detach26 snapload37 snapload26)
        add_test(
            NAME    mcp_unicard_ramdisk_media_${_rdcase}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_ramdisk_media.py ${_rdcase}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_unicard_ramdisk_media_${_rdcase} PROPERTIES
            LABELS  "e2e;mcp;pipe;unicard;snapshot"
            TIMEOUT 300
            SKIP_RETURN_CODE 77
        )
    endforeach()

    # E23: matice přechodů uživatelského MZ-1R18 a overlay karty (MOUNT 4,
    # odpojení karty, snapshoty, reset, restart procesu); po každém kroku
    # délka a SHA-256 zálohy uživatele i obou obrazů karty. Případy 26 potřebují
    # mz1500emu (jinak 77, SKIP). gaps37 a gaps26 (E23b): obraz kratší než
    # 64 KiB, ukončení během čekajícího odpojení a se změněným blokem,
    # snapshot s čekajícím odpojením načtený po výměně obrazu; user64k37
    # (E23b): uživatelské médium SRAM 64 KiB (userrom37 s typem ROM zanikl, plán R1).
    foreach(_rdcase matrix37 matrix26 matrix37-noinc matrix26-noinc gaps37 gaps26 user64k37)
        add_test(
            NAME    mcp_unicard_ramdisk_${_rdcase}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_ramdisk_matrix.py ${_rdcase}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_unicard_ramdisk_${_rdcase} PROPERTIES
            LABELS  "e2e;mcp;pipe;unicard;snapshot"
            TIMEOUT 600
            SKIP_RETURN_CODE 77
        )
    endforeach()

    # E23c C2: výměna obrazu karty (celý zápis na SD) ukončí osu historie,
    # krok zpět se před ni nedostane. hist26 potřebuje mz1500emu (jinak 77).
    foreach(_rdcase hist37 hist26)
        add_test(
            NAME    mcp_unicard_ramdisk_${_rdcase}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_ramdisk_history.py ${_rdcase}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_unicard_ramdisk_${_rdcase} PROPERTIES
            LABELS  "e2e;mcp;pipe;unicard;replay"
            TIMEOUT 300
            SKIP_RETURN_CODE 77
        )
    endforeach()

    # E23b B1: snapshot s jiným stavem MZ-1R18 než nastavení nezmění zálohu
    # uživatele při ukončení procesu (64 KiB, 2 MiB, ROM, odpojený, obráceně
    # odpojené nastavení), shodný stav dál zapisuje; událost ramdisk.backup_detached.
    add_test(
        NAME    mcp_ramdisk_snapshot_backup
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_ramdisk_snapshot_backup.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_ramdisk_snapshot_backup PROPERTIES
        LABELS  "e2e;mcp;pipe;snapshot"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # E19: událost MCP unicard.network_blocked od přihlášení po přečtení (karta 0.26,
    # MZ-1500). Bez binárky mz1500emu 77 (SKIP).
    add_test(
        NAME    mcp_unicard_net_blocked_event
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_net_blocked_event.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_net_blocked_event PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # E9: manažer V2.11b na MZ-1500 s uc3-0.26 (zavedení z Quick Disku, výpis kořene
    # bez dřívější úpravy pořadí I6). Bez binárky mz1500emu 77 (SKIP).
    add_test(
        NAME    mcp_unicard_026_mgr1500
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_026_mgr1500.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_026_mgr1500 PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # E9b: jednotky uc3-0.26 na MZ-1500 (RAM disk karty, banka 0A9h, zápis
    # na SD jako karta bez cache, zrcadla 52h/53h). Bez mz1500emu 77 (SKIP).
    add_test(
        NAME    mcp_unicard_026_units1500
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_026_units1500.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_026_units1500 PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # DNS karty uc3-0.26 bez kabelu: firmware nevolá dns_tmr (NO_SYS_NO_TIMERS),
    # dotaz na jméno zůstane ve stavu 1 a pátý dostane 4 (plná tabulka lwIP).
    add_test(
        NAME    mcp_unicard_026_dns
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_026_dns.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_026_dns PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # E7b-6: síť karty uc3-0.26 s kabelem (offline, servery na 127.0.0.1):
    # TCP podle emu_TCP.c 0.26 (network.cfg, ztráta nad 1 KB, sirotek,
    # ztracená pcb bez linky), DNS s cache, záznam a přehrání, snapshot.
    # Bez mz1500emu 77 (SKIP).
    add_test(
        NAME    mcp_unicard_026_net
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_026_net.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_026_net PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # E9c: Quick Disk karty uc3-0.26 na MZ-1500 jako druhá mechanika na
    # 74h-77h (čtení, zápis do obrazu, vestavěná mechanika beze změny,
    # snapshot, bez karty duch). Bez mz1500emu 77 (SKIP).
    add_test(
        NAME    mcp_unicard_026_qd1500
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_026_qd1500.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_026_qd1500 PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # Výměna obrazu Quick Disku karty po vypnutí motoru (E9d): MZ-800
    # uc3-0.37, MZ-1500 uc3-0.26 (druhá mechanika), MZ-700 uc3-0.26;
    # QD_CHANGE z unicard.cfg, snapshot uprostřed odpočtu, qd_auto_change = 0.
    # Chybějící binárky přeskočí, bez žádné 77 (SKIP).
    add_test(
        NAME    mcp_unicard_qd_change
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_qd_change.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_qd_change PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # Quick Disk karty s Read-only SD (kopie v paměti, výměna strany) a po
    # neúspěšné výměně strany (karta bez souboru, stránka bufferu, snapshot,
    # další pokus) (E9e): MZ-800 uc3-0.37, MZ-1500 uc3-0.26 (druhá
    # mechanika), MZ-700 uc3-0.26. Chybějící binárky přeskočí, bez žádné 77.
    add_test(
        NAME    mcp_unicard_qd_readonly
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_qd_readonly.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_qd_readonly PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
endif()

# Síťový kabel karty Unicard přes MCP settings_set (UNICARD/net_cable): výchozí
# hodnoty INI, změna a návrat, odmítnutí při záznamu a přehrávání vstupů,
# uložení do INI (mz800emu).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_net_cable
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_net_cable.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_net_cable PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 120
    )
endif()

# Pravidla sítě karty a rezerva místa na SD přes MCP settings_set
# (UNICARD/net_profile, net_allow, net_deny, sd_min_free_mb): výchozí hodnoty,
# platné a neplatné zápisy (odmítnuté celé), migrace net_allow_loopback
# s uložením INI, odmítnutí při přehrávání vstupů (mz800emu).
if(Python3_FOUND)
    add_test(
        NAME    mcp_unicard_net_rules
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/mcp/test_unicard_net_rules.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_net_rules PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 120
    )
endif()

# GIDE: model dvou disků ATA (gide_ata.c): registry, adresace CHS a LBA, příkazy
# čtení, zápis, IDENTIFY, INITIALIZE DEVICE PARAMETERS, SRST, chybějící disky.
# Úložiště je v paměti, modul nezávisí na emulátoru.
mz_add_test(gide-ata
    TYPE     STANDALONE
    SOURCES  test_gide_ata.c
             ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/gide/gide_ata.c
    LABELS   "standalone;peripherals"
)

# GIDE: model hodin RTC 72421 (gide_rtc.c): posun času podle zdroje, HOLD, STOP,
# RESET, korekce 30 s, režim 12/24 h, neplatné číslice a velké skoky času.
mz_add_test(gide-rtc
    TYPE     STANDALONE
    SOURCES  test_gide_rtc.c
             ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/gide/gide_rtc.c
    LABELS   "standalone;peripherals"
)

# GIDE: karta (gide_card.c): dekodér offsetu, fáze LH, záchytné bajty, RTC přes
# adresové bity, peek bez vedlejších účinků.
mz_add_test(gide-card
    TYPE     STANDALONE
    SOURCES  test_gide_card.c
             ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/gide/gide_card.c
             ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/gide/gide_ata.c
             ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/gide/gide_rtc.c
    LABELS   "standalone;peripherals"
)

# GIDE: soubor obrazu disku (gide_image.c): meze velikosti, ochrana proti zápisu,
# cesty s diakritikou, založení prázdného obrazu, chyba zápisu až po registr Error.
mz_add_test(gide-image
    TYPE     EMU
    SOURCES  test_gide_image.c
    LABELS   "emu;peripherals"
)

# GIDE: zařízení na portech MZ-800 (gide.c): odpojená karta bez stopy, základna,
# INI, jeden zapisovatel na soubor, výměna disků, dočasné obrazy, RESET, čas RTC.
mz_add_test(gide-ports
    TYPE     EMU
    SOURCES  test_gide_ports.c
    LABELS   "emu;peripherals"
)

# Label "full" pro testy tohoto adresáře ze seznamu MZ_FULL_TESTS
# (tests/CMakeLists.txt); bez Pythonu se tu nic neregistruje a funkce nic nedělá.
mz_mark_full_tests()
