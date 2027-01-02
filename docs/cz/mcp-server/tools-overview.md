# Přehled MCP tools

MCP server vystavuje sadu tools (= callable RPC) pro řízení emulátoru.
Tato stránka je přehledový rozcestník - každý tool je popsán krátce,
s důrazem na co dělá, jaké má argumenty a jestli je destruktivní.
Resources (= read-only URI endpointy) jsou popsané v samostatném
dokumentu [Resources overview](resources-overview.md).

## Seznam tools

| Tool | Sensitive? | Popis |
|------|-----------|-------|
| `emu_status` | ne | Stav emu (running / paused, connected) |
| `emu_ping` | ne | Liveness check (`pong`) |
| `emu_pause` | ne | Pauzne emulaci (volitelně jen běh `if_run_seq`) |
| `emu_resume` | ne | Volný běh bez blokování, volitelně deadline v emulovaném čase |
| `emu_wait_stop` | ne | Počká, až běh skončí (nejvýš 25 s na volání): důvod, PC, kdo běh spustil |
| `emu_get_stop_history` | ne | Posledních 32 záznamů zastavení (i `emulator://run/history`) |
| `emu_run` | ne | Blokující resume na N framů (1..1000) |
| `emu_reset` | ne | Power-on reset CPU + periferií |
| `emu_get_registers` | ne | 14 Z80 registrů (AF..IR) |
| `emu_set_register` | **ANO** | Zápis 16-bit hodnoty do registru (volitelně jen při staré hodnotě `expected`) - **destruktivní** |
| `emu_dasm` | ne | Disassembluje N instrukcí od adresy (banking-aware) |
| `emu_history_get` | ne | 32 posledních provedených instrukcí (ring buffer) s registry před každou z nich; `recording` = historie se právě nahrává, `valid` = řádek už byl zapsaný |
| `emu_mem_read` | ne | Čte bajty z Z80 paměti (base64 + SHA-256, nebo jen hash) |
| `emu_mem_write` | **ANO** | Zápis bajtů do RAM - region check, volitelně jen při hashi `expected_sha256`, **destruktivní** |
| `emu_bp_add` | ne | Přidá breakpoint (exec, nebo typed memw/memr/ior/iow + condition) |
| `emu_bp_list` | ne | Vypíše breakpointy (id/addr/addr_end/addr_match_mode/addr_mask/enabled + type/zone/bank_id/bank_id_end/bank_match_mode/bank_id_mask/hits/condition) |
| `emu_bp_remove` | ne | Odebere konkrétní BP podle ID |
| `emu_bp_clear` | ne | Smaže všechny breakpointy najednou |
| `emu_bp_enable` | ne | Toggle BP enabled flagu (bez mazání) |
| `emu_step_into` | ne | 1 instrukce krok (step INTO CALL/RST) |
| `emu_step_over` | ne | 1 instrukce, CALL/RST jako atom |
| `emu_step_n` | ne | N kroků jako sekvence step_into (1..1000) |
| `emu_run_until_addr` | ne | Run dokud PC == addr (s temp BP), volitelně deadline |
| `emu_snapshot_save` | **ANO** | Uloží .mzs snapshot na disk (přepíše soubor) |
| `emu_snapshot_save_buffer` | ne | Uloží snapshot jako inline base64 (bez disk I/O) |
| `emu_snapshot_load` | **ANO** | Načte .mzs ze souboru, **přepíše stav emu** |
| `emu_snapshot_load_buffer` | **ANO** | Načte snapshot z inline base64, přepíše stav |
| `emu_cooperation_hint_set` | ne | Self-binding hint AI klienta (read_only / paused_only / free) |
| `emu_symbol_add` | ne | Přidá user-defined symbol (named address) |
| `emu_symbol_remove` | ne | Odebere symbol (by name nebo by addr) |
| `emu_symbol_lookup` | ne | Vyhledá symbol by name nebo by hex address (read-only) |
| `emu_symbol_list` | ne | Vypíše symbols matching name prefix (max 1000) |
| `emu_bookmark_add` | ne | Přidá pojmenovanou adresovou záložku (hex literál nebo symbol), owner mcp |
| `emu_bookmark_remove` | ne | Odebere záložku podle ID |
| `emu_step_out` | ne | Run dokud RET z aktuální subroutine (callstack pop), volitelně deadline |
| `emu_run_until_raster` | ne | Run do GDG raster pozice (line + optional col) |
| `emu_run_until_tstate` | ne | Běh do času: takty GDG (`target_ticks`, zastaví emulátor sám) nebo 32bitový čítač T-stavů (`target_total_cycles`, krokování) |
| `emu_run_until_event` | ne | Run dokud event (`frame_done`, `breakpoint_hit`) |
| `emu_event_subscribe` | ne | Subscribe na seznam topics (`breakpoint_hit`, `paused`, `resumed`, `step_done`, `state_changed`, `io_write`, `unicard.network_blocked`, `ramdisk.backup_detached`) |
| `emu_event_unsubscribe` | ne | Unsubscribe topics (empty list = vše) |
| `emu_event_poll` | ne | Vyzvedne pending eventy (timeout 0..60000 ms, max 1..100) |
| `emu_trap_respond` | ne | Odpověz na TRAP z `breakpoint_hit` eventu (continue/step_into/step_over/abort) |
| `emu_io_read` | **ANO** | Z80 IN port - reálná cesta s side-effecty, **destruktivní** |
| `emu_io_write` | **ANO** | Z80 OUT port - reálná cesta s side-effecty, **destruktivní** |
| `emu_irq_inject` | **ANO** | Force maskable IRQ (volitelný IM2 vector), **destruktivní** |
| `emu_nmi_inject` | **ANO** | Force NMI - skok na 0x0066, **destruktivní** |
| `emu_mem_write_force` | **ANO** | Zápis bez region checku (obchází ROM ochranu), **destruktivní** |
| `emu_watch_add` | ne | Přidá watch řádek (address / expr_scalar / expr_deref) |
| `emu_watch_remove` | ne | Odebere watch řádek (by name nebo index) |
| `emu_watch_list` | ne | Vrátí všechny watche s aktuálními hodnotami |
| `emu_watch_eval` | ne | Vyhodnotí watch nebo ad-hoc výraz |
| `emu_callstack_get` | ne | Snapshot shadow stacku |
| `emu_cdl_start` | ne | Start Code/Data Loggeru |
| `emu_cdl_stop` | ne | Stop CDL recording (data zachována) |
| `emu_cdl_reset` | ne | Vynuluje CDL countery |
| `emu_cdl_export` | ne | Export CDL bitmap + meta do souborů |
| `emu_trace_start` | ne | Spustí trace záznam kanálu (cputrack/iorqlog/intlog/hwlog/marklog) |
| `emu_trace_stop` | ne | Zastaví trace záznam kanálu (segment uzavřen) |
| `emu_trace_reset` | ne | Zapíše aktuální segment trace kanálu na disk (nic nezahodí) |
| `emu_trace_save` | ne | Uloží/přesměruje segment trace kanálu (volitelný path) |
| `emu_trace_status` | ne | Stav trace kanálů a ringu Event Vieweru pro čtení |
| `emu_trace_read` | ne | Stránka záznamů trace / Event Vieweru (kurzor, filtr, rozpočet znaků) |
| `emu_ramlog_start` | ne | Spustí záznam zápisů do paměti (rozsahy, ring / fill, kapacita) |
| `emu_ramlog_stop` | ne | Zastaví záznam zápisů (záznamy zůstanou čitelné) |
| `emu_ramlog_clear` | ne | Vyprázdní záznam zápisů |
| `emu_ramlog_status` | ne | Stav záznamu zápisů |
| `emu_ramlog_who_wrote` | ne | Poslední zapisovatel a historie zápisů buňky paměti |
| `emu_ramlog_writers` | ne | Instrukce, které zapisovaly do rozsahu |
| `emu_bplog_clear` | ne | Vyprázdní kanál `bplog` (výstup akcí BP `log` a `stop`) |
| `emu_videorec_start` | ano (vytvoří / přepíše soubor) | Spustí bezeztrátové nahrávání videa (volitelná cesta, automatický stop po N snímcích) |
| `emu_videorec_stop` | ne | Ukončí nahrávání videa, standardně počká na uložení souborů |
| `emu_videorec_pause` | ne | Pauza nahrávání (emulace běží dál): pauza / pokračování / přepnutí |
| `emu_videorec_marker` | ne | Marker (kapitola) na aktuální pozici nahrávky |
| `emu_videorec_status` | ne | Stav nahrávání videa (stav, snímky, segment, velikost, cesta, poslední událost) |
| `emu_videorec_timebase` | ne | Časová základna nahrávání: emulační čas nebo podle reality |
| `emu_frame_hash` | ne | SHA-256 obrazu a VRAM, pozice paprsku (bez dat) |
| `emu_replay_record_start` | ano (vytvoří / přepíše soubor) | Start záznamu vstupů do souboru (startovní snapshot, vstupy na hranici snímku, hashe stavu) |
| `emu_replay_record_stop` | ne | Konec záznamu a uložení souboru |
| `emu_replay_play` | ano (nahradí stav emulátoru) | Přehrání záznamu od startovního snapshotu, zastavení na prvním rozdílném hashi |
| `emu_replay_play_stop` | ne | Ukončení běžícího přehrávání |
| `emu_replay_rewind` | ano (nahradí stav emulátoru) | Návrat na checkpoint: při záznamu zahodí vstupy po něm a nahrává dál, při přehrávání skočí zpět |
| `emu_replay_seek` | ano (nahradí stav emulátoru) | Skok přehrávání na snímek (zpět přes checkpoint nebo od začátku, dopředu v MAX SPEED) |
| `emu_replay_goto` | ano (nahradí stav emulátoru) | Stav stroje v libovolném čase přehrávaného záznamu (čas, snímek a takt, nebo záznam trace cputrack), výstup jako `emu_state_observe` |
| `emu_replay_status` | ne | Stav záznamu / přehrávání a výsledek posledního |
| `emu_step_back` | ano (nahradí stav emulátoru) | Krok zpět o N kroků při přehrávání záznamu: přesná inverze `emu_step_into` |
| `emu_history_info` | ne | Kde je stroj v historii pro krok zpět (číslo kroku, začátek historie, dostupnost) |
| `emu_screenshot_save_to_file` | ano (vytvoří / přepíše soubor) | PNG obrazovky do souboru: oblast (full / canvas), měřítko (framebuffer / nativní body / okno 1-4), ořez |
| `emu_screenshot_series_start` | ano (vytváří soubory) | Série snímků: PNG každého změněného emulovaného snímku (oblast, měřítko, ořez, only_changed, frames, max_files) |
| `emu_screenshot_series_stop` | ne | Ukončí sérii snímků, standardně počká na zápis všech snímků |
| `emu_screenshot_series_status` | ne | Stav série snímků (sledované snímky, soubory, nezměněné, složka, důvod konce) |
| `emu_profiler_start` | ne | Start CPU profileru (hot-path overhead) |
| `emu_profiler_stop` | ne | Stop profileru (data zachována) |
| `emu_profiler_reset` | ne | Vynuluje agregátor profileru |
| `emu_profiler_export` | ne | Export profile do CSV nebo JSON souboru |
| `emu_profiler_get` | ne | Inline JSON s entries + globální stats |
| `emu_profiler_pc_start` | ne | Start profileru podle PC (vykonání, T-stavy a WAIT na adresu instrukce) |
| `emu_profiler_pc_stop` | ne | Stop profileru podle PC (data zachována) |
| `emu_profiler_pc_reset` | ne | Smaže data profileru podle PC |
| `emu_profiler_pc_get` | ne | Nejvytíženější adresy instrukcí s nejbližším symbolem (řazení, limit, rozsah adres) |
| `emu_profiler_pc_export` | ne | Všechny vykonané adresy do CSV souboru |
| `emu_profiler_pc_bitmap` | ne | Vykonané adresy jako bitmapa 8 KiB v base64 (pokrytí kódu) |
| `emu_coverage_start` | ne | Spustí pokrytí kódu: úroveň `branch` (podle PC) nebo `detail` (podle fyzické buňky a verze kódu) |
| `emu_coverage_stop` | ne | Zastaví pokrytí kódu (data zůstanou čitelná) |
| `emu_coverage_reset` | ne | Smaže data pokrytí kódu |
| `emu_coverage_status` | ne | Stav pokrytí kódu, úplnost a souhrn větví |
| `emu_coverage_mark` | ne | Nová epocha pokrytí (co se poprvé vykoná po značce) |
| `emu_coverage_read` | ne | Stránka řádků pokrytí: stavy větví, čítače, verze kódu (kurzor, filtr, rozpočet znaků) |
| `emu_coverage_export` | ne | Všechny řádky pokrytí do souboru JSON nebo CSV |
| `emu_audio_capture_start` | ano (vytváří soubory) | Zachycení zvuku do složky a/nebo do paměti: změny úrovní kanálů, zápisy do PSG, reference.wav a sdl.wav (frames, výběr souborů, memory, pcm) |
| `emu_audio_capture_stop` | ne | Ukončí zachycení zvuku a dopíše soubory |
| `emu_audio_capture_status` | ne | Stav zachycení zvuku (snímky, události, zápisy PSG, vzorky, bloky SDL, složka, důvod konce, paměť) |
| `emu_audio_capture_summary` | ne | Souhrn paměti zachycení: úseky ticha a zvuku, kanály, noty PSG, tón nebo PCM reproduktoru, reference proti zvukovému výstupu |
| `emu_audio_capture_pcm` | ne | Okno PCM z paměti zachycení (WAV nebo surové v base64, převzorkovaný náhled nebo přesně 44100 Hz) |
| `emu_media_load_mzf` | ne | CMT-hack instant load MZF (header + body) do RAM na LOAD_ADDR (path nebo bytes_b64) |
| `emu_media_run_mzf` | **ANO** | Reset + spuštění MZF ve stavu jako po `--run-mzf` (výchozí); `bootstrap=false` = load + ROM disconnect + JP STRT bez resetu |
| `emu_media_load_binary` | **ANO** | Raw bajty z file do Z80 paměti, **destruktivní** |
| `emu_media_insert` | **ANO** | Vloží image do slotu (auto-eject pokud již vloženo) |
| `emu_media_eject` | ne | Vyjme image ze slotu |
| `emu_media_state` | ne | Snapshot stavu všech 13 slotů (cmt/fdc0_fd0..3/fdc1_fd0..3/qd/ide8/gide0/gide1) |
| `emu_qd_dir` | ne | Soubory na Quick Disku v mechanice (i s neuloženými změnami), problémy bloků, volné místo |
| `emu_qd_save_as` | ano (přepíše soubor) | Kopie disku v mechanice do nového souboru MZQ nebo QDF (se zprávou o převodu); mechanika se nemění |
| `emu_qd_new_image` | ano (přepíše soubor) | Nový soubor obrazu Quick Disku MZQ nebo QDF, naformátovaný nebo prázdný (nevkládá ho) |
| `emu_cmt_open` | **ANO** | Otevře soubor pásky (.tmz, .tzx, .mzf, .m12, .mzt, .tap, .wav) do skutečného kazetofonu, volitelně přehraje; soubor, který nejde otevřít, vloženou pásku nechá; varování importu a zahozených neuložených změn v `warning` |
| `emu_cmt_eject` | **ANO** | Vysune pásku ze skutečného kazetofonu; `warning` při zahození neuložených změn nebo nahrávání |
| `emu_cmt_play` | **ANO** | Spustí přehrávání pásky (transport PLAY) |
| `emu_cmt_play_paused` | **ANO** | Spustí přehrávání pásky v pauze (čeká na pokračování) |
| `emu_cmt_pause` | **ANO** | Pozastaví / obnoví transport pásky |
| `emu_cmt_stop` | **ANO** | Zastaví transport pásky (PLAY nebo RECORD -> STOP); po nahrávání výsledek v `recorded` |
| `emu_cmt_record` | **ANO** | Nahrává výstup pásky do pásky (po zastavení volitelně i soubor WAV nebo pásky) |
| `emu_cmt_save` | **ANO** | Uloží vloženou pásku do souboru (.tmz, .tzx, .mzt, .mzf, .m12) |
| `emu_cmt_export_block` | **ANO** | Exportuje jeden blok pásky jako soubor MZF nebo WAV |
| `emu_cmt_new_tape` | **ANO** | Vloží novou prázdnou pásku |
| `emu_cmt_hack_set` | **ANO** | Zapne / vypne cmthack (patch ROM pro okamžité nahrání; s vloženou páskou čte aktuální blok pásky); mění se jen při zastavené pásce |
| `emu_cmt_load_directly` | **ANO** | Vybere blok pásky a zapne cmthack jedním krokem jako "Load directly" v okně (deck ve STOP) |
| `emu_cmt_set_cpu_boost` | **ANO** | Zapne / vypne zrychlení CPU během běhu pásky |
| `emu_cmt_set_mzfsize_check` | **ANO** | Zapne / vypne kontrolu velikosti MZF při nahrávání |
| `emu_cmt_set_external_recorder` | **ANO** | Vestavěný kazetofon / externí magnetofon (program motor neovládá) |
| `emu_cmt_set_polarity` | **ANO** | Obrácení signálu zvukových záznamů ze souborů WAV (volba Invert WAV signal) |
| `emu_cmt_set_sw4` | **ANO** | Zadní DIP přepínač 4: polarita externího magnetofonu |
| `emu_cmt_set_speed` | **ANO** | Výchozí rychlost přehrávání virtuálního kazetofonu (poměr nebo vlastní pulzy) |
| `emu_cmt_tape_seek` | **ANO** | Posune pásku na zvolený blok (každou pásku, i samotné MZF nebo WAV) |
| `emu_cmt_tape_step` | **ANO** | Přejde na další, předchozí nebo první přehratelný blok jako tlačítka Next / Previous / Rewind decku |
| `emu_cmt_tape_set_block_speed` | **ANO** | Rychlost přehrávání jednoho bloku pásky |
| `emu_cmt_tape_delete_blocks` | **ANO** | Smaže bloky vložené pásky (deck ve STOP) |
| `emu_cmt_tape_move_block` | **ANO** | Přesune blok vložené pásky na jinou pozici (deck ve STOP) |
| `emu_cmt_tape_import` | **ANO** | Vloží všechny bloky souboru pásky do vložené pásky, nebo do nové pásky (deck ve STOP) |
| `emu_cmt_export_tape` | **ANO** | Exportuje celou pásku jako soubor WAV tak, jak hraje |
| `emu_cmt_tape_analyze` | **ANO** | Najde soubory v surovém bloku signálu (WAV, nedekódovaný záznam); volitelně je přidá jako bloky souborů (deck ve STOP) |
| `emu_cmt_tape_info` | **ANO** | Čte nebo zapisuje informace o pásce (texty Archive Info, cílový stroj) |
| `emu_cmt_tape_check` | ne | Zkontroluje strukturu vložené pásky (jen čtení) |
| `emu_cmt_tape_convert_block` | **ANO** | Přestaví blok souboru TMZ jiným profilem zapisovače (deck ve STOP) |
| `emu_set_speed` | ne | Rychlost emulace: 100 %, vlastní procenta nebo MAX SPEED |
| `emu_speed_step` | ne | Změní vlastní rychlost emulace o relativní počet procent |
| `emu_settings_set` | **ANO** | Live INI write (whitelist), **mutuje globální stav** |
| `emu_settings_get` | ne | Read INI klíče + typ + živá hodnota (open read, žádný whitelist) |
| `emu_platform_set` | **ANO** | Pokus o platform switch - vrací error (compile-time MZARCH) |
| `emu_periph_attach` | **ANO** | Připojí periferii za běhu (jako menu HW & Devices) |
| `emu_periph_detach` | **ANO** | Odpojí periferii za běhu (jako menu HW & Devices) |
| `emu_unicard_rkey` | **ANO** | Vloží kódy do fronty vzdálených kláves karty Unicard 0.37 (RKEY), jako shell karty |
| `emu_get_devices` | ne | Rozšiřující zařízení jádra MZ-700: id, volby, porty, MMIO, regiony, výstupy |
| `emu_device_screenshot` | ne | Obraz vlastního monitoru rozšiřujícího zařízení (sekundární výstup) jako PNG nebo indexy palety |
| `emu_get_bus_map` | ne | Kdo vlastní který port a MMIO adresu (čipy desky i rozšiřující zařízení), výstupní stupeň, příznaky, aktivita; model sběrnice (politika kolize, nebuzená sběrnice) |
| `emu_bus_peek` | ne | Čtení portu nebo MMIO adresy bez vedlejších efektů s rezolucí sběrnice (`driven_mask`, `source`) |
| `emu_stop` | **ANO** | Hot-swap stop (pipe-only); ukončí emu, Python wrapper běží dál |
| `emu_start` | **ANO** | Hot-swap start (pipe-only); spawne nový mz800emu.exe child |
| `emu_input_send_key` | **ANO** | Press klávesy + N framů hold + release |
| `emu_input_send_keys` | **ANO** | Sekvence kláves (ascii nebo key_names encoding) |
| `emu_input_press_key` | **ANO** | Trvalý press bez auto-release (= SHIFT hold) |
| `emu_input_release_key` | **ANO** | Release konkrétní klávesy nebo všech kláves |
| `emu_input_send_joystick` | **ANO** | 8-bit joystick mask + hold + release |
| `emu_input_send_keys_with_delays` | **ANO** | Timing-controlled sekvence eventů |
| `emu_get_reg` | ne | Read jednoho Z80 registru (cheaper než `emu_get_registers`) |
| `emu_force_pause` | ne | Vynucená pauza emulace (bypass standardní pause) |
| `emu_set_user_cycle_origin` | **ANO** | Reset User cycle counter origin (mutuje debug stav) |
| `emu_get_im2_vector` | ne | Tool varianta IM2 ISR vector snapshotu (PIO-Z80 platformy) |
| `emu_get_raster_pos` | ne | Aktuální GDG raster pos + Z80 cycle countery |
| `emu_get_cpu_flags` | ne | Doplňkový CPU state (IFF/IM/HALT/INT/NMI/EI delay/Q/cycle countery/I/R) |
| `emu_set_cpu_flags` | **ANO** | Selektivní zápis IFF1/IFF2/IM/I/R (update_mask z přítomnosti polí), volitelně jen při starých hodnotách `expected`; vrací `previous` |
| `emu_get_last_instr` | ne | Poslední dokončená Z80 instrukce z history ringu (addr + bytes + length) |
| `emu_get_cpu_panel_batch` | ne | Atomic batch: regs + flags + raster + IM2 + last_instr v 1 round-tripu |
| `emu_state_observe` | ne | Registry, příznaky, číslo běhu, čas a až 16 oken paměti (CPU nebo region) z jednoho okamžiku, SHA-256 u každého okna |
| `emu_machine_hash` | ne | Obsahový otisk celého stroje (SHA-256 po částech: CPU, paměť, mapování, ROM, čipy, média, vstupy, kazeta, RAM disk) a jeden celkový |
| `emu_debugger_activate` | **ANO** | Programaticky zapne debugger (= side effect: cpuhist + mhmap recording v WITH_WINDOW režimu) |
| `emu_debugger_deactivate` | **ANO** | Programaticky vypne debugger (= recording off) |
| `emu_is_debugger_active` | ne | Read-only probe `TEST_DEBUGGER_ACTIVE` |
| `emu_set_pioz80_interrupt_vector` | **ANO** | Override IM2 vector v PIO-Z80 portu A/B (MZ-800/MZ-1500; MZ-700 vrací `available:false`) |
| `emu_bp_create_with_init` | **ANO** | Atomický create + init BP polí (= `breakpoints_add_auto` + selektivní UPDATE v 1 safepointu) |
| `emu_bp_set_parent` | **ANO** | Quick reparent BP do skupiny (drag-drop sémantika) |
| `emu_bp_update` | **ANO** | Selektivní update polí existujícího BP přes `fields[]` array |
| `emu_bpgrp_add` | **ANO** | Přidat novou BP skupinu (name + parent) |
| `emu_bpgrp_remove` | **ANO** | Odebrat BP skupinu (cascading delete řeší backend) |
| `emu_bpgrp_update` | **ANO** | Selektivní update polí skupiny (enabled/name/colors/parent) |
| `emu_stack_history_enable` | **ANO** | Zapnout/vypnout SP history recording (disable flushne ring buffer) |
| `emu_stack_history_reset` | **ANO** | Flush SP history ring bufferu (recording flag zachován) |
| `emu_stack_regions_add` | **ANO** | Přidat monitorovaný stack region (name + base + limit) |
| `emu_stack_regions_edit` | **ANO** | Edit existujícího regionu (při úspěchu reset watermark + counters) |
| `emu_stack_regions_remove` | **ANO** | Odebrat region na indexu |
| `emu_stack_regions_reset_watermark` | **ANO** | Reset watermark + push/pop counters jednoho regionu |
| `emu_eventlog_start` | ne | Spustí Event Viewer recording |
| `emu_eventlog_stop` | ne | Zastaví recording (data v ringu zachována) |
| `emu_eventlog_clear` | **ANO** | Vyprázdní event ring buffer |
| `emu_eventlog_set_capacity` | **ANO** | Resize ringu (clamp na min/max) - discardne current content |
| `emu_eventlog_set_mask` | **ANO** | 64-bit categories filter bitmask |
| `emu_eventlog_get_event` | ne | Načte event[idx] - pxclk/screen/category/pc/payload |
| `emu_regions_list` | ne | Enumerate fyzických paměťových regionů (ROM, VRAM, CG-ROM, MemExt banks, ...) bypass Z80 banking |
| `emu_region_read` | ne | Raw no-side-effect read z konkrétního regionu (= ekvivalent GUI Memory browseru pro headless debug) |
| `emu_region_write` | **ANO** | Raw zápis do fyzického regionu paměti (mimo banking Z80), max 65536 bajtů |
| `emu_file_load_to_region` | **ANO** | Nahraje soubor (nebo jeho část) do regionu paměti, max 65536 bajtů |
| `emu_file_save_from_region` | ano (vytvoří / přepíše soubor) | Uloží část regionu paměti do souboru, max 65536 bajtů |
| `emu_freeze_add` | **ANO** | Zafrozí bajt / bajty regionu (zpětný zápis jednou za snímek) |
| `emu_freeze_remove` | ne | Uvolní zafrozené bajty (úsek nebo vše) |
| `emu_freeze_list` | ne | Zafrozené bajty (i ty z GUI) |
| `emu_memsearch_start` | ne | Spustí hledání proměnné (cheat search) nad prostorem, první vzorek |
| `emu_memsearch_filter` | ne | Zúží kandidáty (eq, dec_by, changed, ... proti hodnotě / předchozímu / prvnímu) |
| `emu_memsearch_sample` | ne | Nový vzorek bez filtrace |
| `emu_memsearch_undo` | ne | Vrátí poslední krok hledání (kandidáty i referenční vzorky) |
| `emu_memsearch_redo` | ne | Znovu provede vrácený krok |
| `emu_memsearch_list` | ne | Stránka kandidátů s hodnotami, CPU adresou a nápovědou pro write breakpoint |
| `emu_memsearch_eliminate` | ne | Ručně vyřadí vybrané kandidáty |
| `emu_memsearch_close` | ne | Zavře sezení hledání |
| `emu_pcg_sheet_png` | ne | MZ-1500: arch znaků PCG jako PNG (úseky s pravidlem bloku jako okno PCG Editor) a kódy pozic |
| `emu_pcg_chars_read` | ne | MZ-1500: bajty znaků PCG ve třech rovinách, indexy bodů, kde je znak na obrazovce |
| `emu_pcg_screen_map` | ne | MZ-1500: mapa obrazovky 40 x 25 (kód PCG, povolení, znak textu, atribut), volitelně obraz |
| `emu_pcg_suggest_layout` | ne | MZ-1500: návrh pravidla bloku pro rozsah kódů podle obrazovky a hotové úseky archu |
| `emu_pcg_chars_write` | **ANO** | MZ-1500: zápis znaků PCG do všech tří rovin jedním zásahem |
| `emu_pcg_window_get` | ne | MZ-1500, jen s oknem emulátoru: stav okna PCG Editor (záložka, výběr, rozvržení, volby, režim, sprity, undo) |
| `emu_pcg_window_set` | ne | MZ-1500, jen s oknem emulátoru: otevře, zavře nebo nastaví okno PCG Editor (všechno, nebo nic) |
| `emu_pcg_window_action` | **ANO** | MZ-1500, jen s oknem emulátoru: akce okna PCG Editor (sprity, export do souboru, projekt, undo, úpravy výběru, sada znaků) |
| `emu_cg_chars_read` | ne | Znaky znakového generátoru (CG-RAM, CG-ROM, PCG-700, region paměti) jako bajty a body, kde jsou na textové obrazovce |
| `emu_cg_sheet_png` | ne | Zdroj znakového generátoru jako arch znaků PNG a kódy pozic |
| `emu_cg_screen_map` | ne | Textová obrazovka 40 x 25 jako display kódy, atributy a ASCII, volitelně obraz |
| `emu_cg_chars_write` | **ANO** | Zápis celých znaků do CG-RAM, CG-ROM nebo RAM karty PCG-700 jedním zásahem |
| `emu_cg_window_get` | ne | Jen s oknem emulátoru: stav okna Character Generator (zdroj, pohled, výběr, volby, undo, dialog) |
| `emu_cg_window_set` | ne | Jen s oknem emulátoru: otevře, zavře nebo nastaví okno Character Generator (všechno, nebo nic) |
| `emu_cg_window_action` | **ANO** | Jen s oknem emulátoru: akce okna Character Generator (úpravy výběru, undo, Restore z CG-ROM, uložení a načtení znaků, export, akce CG-ROM) |
| `emu_vram_view_png` | ne | MZ-800: obraz grafické paměti jako PNG, i v jiném režimu a s jinou paletou, než má stroj |

## Sensitive operace

Tools označené jako **sensitive** mají v MCP schématu explicitní
WARNING o destruktivní povaze a MCP klient (Claude Code apod.) by se
měl uživatele zeptat na potvrzení (Claude Code defaultně řeší
permission per tool category).

Mezi sensitive tools patří:

- **Zápis do paměti / I/O / interrupts** - `emu_mem_write`,
  `emu_mem_write_force`, `emu_freeze_add`, `emu_io_read`, `emu_io_write`,
  `emu_irq_inject`, `emu_nmi_inject`
- **PCG MZ-1500** - `emu_pcg_chars_write` (zápis znaků do rovin PCG),
  `emu_pcg_window_action` (úpravy znaků ve stroji, zápis souborů)
- **Znakový generátor** - `emu_cg_chars_write` (zápis znaků),
  `emu_cg_window_action` (úpravy znaků ve stroji, zápis souborů)
- **Snapshot operace** - `emu_snapshot_save` (přepíše soubor),
  `emu_snapshot_load` a `emu_snapshot_load_buffer` (přepíší stav emu)
- **Záznam vstupů** - `emu_replay_record_start` (přepíše soubor),
  `emu_replay_play` (nahradí stav emulátoru)
- **Soubory pásky** - `emu_cmt_save`, `emu_cmt_export_block`,
  `emu_cmt_export_tape` a `emu_cmt_record` s `path` (zapíší soubor)
- **Media operace** - `emu_media_load_binary` (raw zápis do paměti),
  `emu_media_insert` (auto-eject přepíše mountnuté médium)
- **Konfigurace** - `emu_settings_set` (mutuje globální stav),
  `emu_platform_set`, `emu_periph_attach`, `emu_periph_detach`
- **Hot-swap** - `emu_stop`, `emu_start`
- **HID input** - všechny `emu_input_*` tools a `emu_unicard_rkey`
  (user simulation může vyvolat nezamýšlené chování)
- **BP advanced** - `emu_bp_create_with_init`,
  `emu_bp_set_parent`, `emu_bp_update`, `emu_bpgrp_add`,
  `emu_bpgrp_remove`, `emu_bpgrp_update` (mutují `g_breakpoints` /
  `g_bp_groups` struktury debuggeru)
- **Stack analytics** - `emu_stack_history_enable`,
  `emu_stack_history_reset`, `emu_stack_regions_add`,
  `emu_stack_regions_edit`, `emu_stack_regions_remove`,
  `emu_stack_regions_reset_watermark` (mutují recording flag,
  ring buffer, regions definice + counters)

Pro `emu_mem_write` platí **region check** - cílová adresa musí ležet
v RAM regionu (ne ROM, CG-ROM, prohibited, unmapped). Pokud ne, tool
vrátí chybu `MEM_WRITE region check failed`. Pro explicit fault
injection (= zápis do regionů mimo RAM) je `emu_mem_write_force`.

## Čísla v argumentech a výsledcích

Celočíselné argumenty všech nástrojů (i celočíselná pole ve `values`
u `emu_bp_create_with_init` a `emu_bp_update`) přijmou číslo v JSON jako
dosud, nebo řetězec: desítkově `"63027"`, šestnáctkově `"0xF633"`,
`"F633h"`, `"0F633h"`, `"$F633"`, `"#F633"`, `"&HF633"`, dvojkově
`"0b1010"`, `"1010b"`, `"%1010"`, osmičkově `"0o17"`, `"17q"`, `"17o"`.
Bez předpony a přípony je zápis desítkový (`"F633"` je chyba). Neplatný
zápis nástroj odmítne chybou validace, která ho jmenuje, a k emulátoru
nic nepošle. Převod dělá `mcp_server.py`; JSONL protokol emulátoru dál
bere jen čísla.

Výsledky nesou vedle přirozeně šestnáctkových čísel (adresy, PC, SP
a registry, porty, hodnoty, masky, registry čipů) pole `<klíč>_hex`
ve tvaru `0xF633`, i ve vnořených objektech; desítkové pole zůstává.
Podrobně: `emulator://docs/numbers`.

## Návratová konvence při chybě

Při selhání backendu vrací každý tool objekt s polem `error`
(`{"error": "<popis>"}`). Dříve některé tooly v takovém případě
vracely holou prázdnou odpověď (`{}`), takže klient selhání nepoznal.
Nyní je chyba vždy explicitní - klient může spolehlivě testovat
přítomnost `error` v odpovědi. Na úspěch nese odpověď datová pole
konkrétního toolu (viz popisy níže), pole `error` v úspěšné odpovědi
není.

Text v `error` zároveň říká, zda emulátor příkaz provedl:

- `Emulator busy: command not executed ...` / `Emulator busy: command
  queue full ...` - příkaz se **neprovedl** (emulační vlákno ho do 10 s
  nevyzvedlo, nebo byla fronta plná); stav emulátoru je beze změny
  a volání je bezpečné zopakovat.
- `Emulator busy: command only partially executed ...` - vícekrokový
  tool skončil po provedení dřívějšího kroku; před opakováním
  zkontrolujte stav.
- `Emulator busy: command still running ...` - emulační vlákno příkaz
  převzalo, ale zhruba do 20 s (u nástrojů se souborovým I/O, např.
  trace_save nebo snapshot_save, do 10 min) ho nedokončilo; výsledek není znám
  (příkaz může doběhnout později). Před opakováním zkontrolujte stav.
- `Emulator is shutting down ...` - neprovedeno, další požadavky už
  neposílejte.
- `Precondition failed: ...` - podmíněný zápis (`expected_sha256`,
  `expected`, `expected_state_rev`) emulační vlákno zkontrolovalo a **nic
  nezapsalo**: paměť, registr nebo stav stroje se liší od toho, co klient
  přečetl. Aktuální hodnota je v textu; před dalším rozhodnutím je
  potřeba číst znovu.

**Revize stavu.** `emu_status` / `get_state`, `emu_state_observe`,
odpovědi nástrojů, které mění stav stroje, a události `paused`,
`resumed` a `step_done` nesou `state_rev`: v pauze stejná hodnota
znamená, že stav stroje nic nezměnilo (MCP, GUI, záznam vstupů,
zařízení). Nástroje, které mění stav stroje, přijímají
`expected_state_rev` (provést jen při stejné revizi, v pauze; jinak
`Precondition failed: state changed (...)` nebo `Precondition failed:
emulator running (...)`), `emu_state_observe` přijímá
`if_state_rev_differs` (odpověď `not_modified` bez čtení). Událost
`state_changed` (`{state_rev, sources}`) ohlásí změny v pauze, které
nepocházejí od MCP klienta (GUI, zařízení, záznam vstupů), sloučené za
průchod smyčkou pauzy. `emu_machine_hash` vrátí obsahový otisk celého
stroje po částech ("je stav stejný jako tehdy?"). Podrobnosti:
`emulator://docs/state_revision`.
- jakýkoliv jiný text (např. `bp_remove failed (unknown id?)`) - příkaz
  se provedl a selhal (nebo byly odmítnuty parametry); opakování beze
  změny nepomůže.

Texty `Emulator busy: ...` / `Emulator is shutting down ...` končí
původní zprávou toolu v hranatých závorkách (kvůli kompatibilitě), např.
`... safe to retry [bp_remove failed (unknown id?)]`; testujte prefix.
Jakmile emulační vlákno příkaz vyzvedne, volání počká na jeho dokončení
a vrátí skutečný výsledek. Podrobnosti pro AI klienty:
`emulator://docs/error_handling`.

## Popis jednotlivých tools

### `emu_status`

Vrátí stav emulátoru: jestli běží nebo je zapauzovaný, kolik framů
už proběhlo, jestli je transport connected, číslo běhu `run_seq`
a revizi stavu `state_rev` (z téhož okamžiku jako `running`). Nedestruktivní, vhodné
jako první volání po připojení. Pokud emulátor nečekaně skončil,
výsledek je `{"running": false, "connected": false, "last_exit":
"..."}` (viz [Python wrapper](python-wrapper.md), sekce *Konec
emulátoru a automatický restart*).

### `emu_ping`

Vrátí `pong`. Slouží jako rychlý liveness check (= "drží bridge
ještě?") bez závislosti na stavu emu.

### `emu_pause`

Zapauzuje CPU emulaci. Tool se vrátí, až je pause potvrzená (= další
volání čte konzistentní stav). Argument:

- `if_run_seq` (int, volitelný) - pauzni jen, když běží běh s tímto
  číslem (viz `emu_wait_stop`); běh, který mezitím spustil někdo jiný
  (uživatel v GUI), se nezastaví

Vrací `{"paused": <bool>, "was_running": <bool>, "paused_now": <bool>,
"run_seq": <int>}`, navíc `skipped` (`"run_seq_mismatch"` nebo
`"not_running"`), když pauzu `if_run_seq` nepustil. Pauza už pozastavené
emulace není nové zastavení: žádná událost `paused`.

### `emu_resume`

Spustí emulaci bez blokování a hned vrátí `{"running": true,
"run_seq": <int>, "already_running": <bool>}`. Volitelně deadline
v emulovaném čase, nejvýš jeden z:

- `deadline_frames` (int, 1..1000000) - zastav přesně na N-té hranici
  snímku
- `deadline_ms` (int, 1..86400000) - zastav po N ms emulovaného času
- `deadline_ticks` (int) - zastav po N taktech GDG

Deadline je deterministický (emulovaný čas, ne čas hostitele).
`frames` zastaví po dosažení N-té hranice snímku: doběhne instrukce, během
níž snímek skončil, a emulátor stojí před další (stejně jako `emu_run`
s `frames`). `ms` a `ticks` se kontrolují jen v bodech událostí emulace
(běžně několik za řádek) a zastaví v první kontrole na nebo za deadlinem.
Procesor, který neustále čeká u VRAM, nemusí do konce snímku žádný takový
bod nechat; zastavení pak přijde až po instrukci, během níž tento snímek
skončil, tedy i víc než snímek pozdě (změřeno na MZ-1500 při čekání u roviny
PCG: asi o 50 us přes celý snímek, podle počáteční fáze například o 719
nebo 723 taktů GDG; není to zaručené maximum). Přesný okamžik dá
`emu_run_until_tstate` s `target_ticks`. Zastavení má důvod `"deadline"`,
odpověď nese `deadline_ticks`. Deadline platí do nejbližší pauzy a přežije
reset stroje během běhu. Na konec běhu se čeká přes `emu_wait_stop`.

### `emu_wait_stop`

Počká, až běh skončí, a vrátí proč a kde. Běh je úsek od opuštění
pauzy do další pauzy; každý běh má číslo `run_seq` (vracejí ho nástroje,
které běh spouštějí, a `emu_pause`, `emu_get_state`). Argumenty:

- `run_seq` (int, volitelný) - běh, na který se čeká; bez něj aktuální
  běh (v pauze poslední)
- `timeout_ms` (int, 0..25000, default 5000)

Vrací `{"done": true, "run_seq", "record": {...}}`, nebo po timeoutu
`{"done": false, "running": true, ...}` - zavolat znovu. Záznam:
`reason` (`run_to`, `breakpoint`, `deadline`, `frames`, `step`,
`manual`, `exit`, `bp_action_saturation`, `event_trigger`, `replay`,
`replay_end`, `replay_desync`), `pc`,
`bp_id`, `started_by` / `start_cmd` (`mcp` = agent, `user` = GUI),
`stopped_by` (u `manual`), `start_ticks` / `stop_ticks` (takty GDG od
resetu), `elapsed_ticks`, `frame`, `step`; u `exit` navíc `exit_code`,
`exit_reason`, `message`. `history_lost: true` = běh skončil, ale jeho
záznam už mezi 32 posledními není. Stejná pole nese událost `paused`.
Recept v `emulator://docs/run_control`.

### `emu_get_stop_history`

Poslední záznamy zastavení, od nejstaršího. Argument `limit` (int,
1..32, default 32). Vrací `{"records": [...], "count",
"current_run_seq", "running"}`; pole záznamu jako u `emu_wait_stop`.
Také jako resource `emulator://run/history`.

### `emu_run`

Resumne emulaci na konkrétní počet video framů (1-1000) a **blokuje**
dokud N framů neproběhne. Po doběhnutí N framů se emu automaticky
zapauzuje. Argument:

- `frames` (int, 1..1000) - kolik framů provést

Pokud `frames` přesáhne limit, tool vrátí chybu.

**Blokující sémantika:** Tool se vrátí až po skončení N framů, ne hned po
unpause. Emulátor se zastaví SÁM deterministicky přesně na N-té frame
hranici (emu-side frame-bounded stop), ne asynchronní pauzou z dispatch
vlákna: doběhne instrukce, během níž N-tý snímek skončil, a emulátor stojí
před další. Běh stejného počtu framů ze stejného stavu je proto bitově
reprodukovatelný - důležité při trasování časově citlivých programů.
Pro PAL frame=50 Hz znamená `emu_run(frames=100)` cca 2 s blokování,
pro NTSC (60 Hz) cca 1.67 s. Když běh dřív zastaví breakpoint nebo pauza,
tool se vrátí hned po zastavení emulátoru a zastavení už je
v `emu_get_stop_history`.

Response obsahuje:

- `running: false` - emu je po doběhnutí pausnutá
- `actual_frames` (int) - skutečný počet proběhlých framů (= N, méně při
  zastavení breakpointem nebo safety timeoutu)
- `requested_frames` (int) - co bylo žádáno
- `stopped_by` (string) - důvod zastavení: `"frames"` (doběhl počet snímků),
  `"breakpoint"` (zastavil breakpoint), `"manual"` (manuální/UI pauza),
  `"run_to"` (dočasný breakpoint: run to cursor, step over),
  `"exit"` (podmínka konce: akce breakpointu `exit`, `--exit-after-frames`,
  `--timeout-*` - emulátor se jen pozastavil, viz
  [Headless režim](headless-mode.md#automatické-běhy)),
  `"bp_action_saturation"` (zastavil limit objemu zápisů akcí
  breakpointů, `[BREAKPOINTS] fwd_byte_limit_mb`),
  `"timeout"` (safety timeout), `"unknown"` (jiný důvod)
- `complete` (bool) - true jen pokud doběhl plný počet snímků (= `stopped_by`
  je `"frames"`)

Pokud `frames == 0` (nebo chybí), tool jen submituje unpause a
vrací `running: true` async (= legacy fire-and-forget, pro
kompatibilitu se starými klienty).

Safety timeout: volání čeká nejméně 2x očekávanou dobu při nastavené
rychlosti emulace + 100 ms (při 100 % N x 40 ms + 100 ms, při 30 %
zhruba 3,3krát déle). Potom čeká dál, dokud přibývají snímky emulace
(pomalý nebo vytížený počítač); vzdá to, když 5 s (nejméně 4 snímky při
nastavené rychlosti) neskončí žádný snímek, a nejpozději po 120 s nebo
po prvním limitu, je-li delší. Po timeoutu emulaci pozastaví a vrátí `complete=false` s
actual_frames < requested.

### `emu_reset`

Provede power-on reset CPU a všech periferií. Stav RAM se vyresetuje
do default obsahu, registry se vynulují, PC se nastaví na ROM
entry point.

### `emu_get_registers`

Vrátí stav 14 Z80 registrů: `AF`, `BC`, `DE`, `HL`, `IX`, `IY`,
`SP`, `PC`, `AF'`, `BC'`, `DE'`, `HL'`, `I`, `R`. Hodnoty jako
unsigned hex stringy.

### `emu_set_register` (sensitive)

Přepíše 16-bitovou hodnotu jednoho Z80 registru. Argumenty:

- `reg` (string) - jméno registru, case-insensitive. Akceptuje
  `AF`, `BC`, `DE`, `HL`, `AF_` / `AF2`, `BC_` / `BC2`, `DE_` /
  `DE2`, `HL_` / `HL2`, `IX`, `IY`, `SP`, `PC`, `WZ`, `IR`.
- `value` (int, 0..65535) - nová hodnota. `IR` zapíše celý pár I:R:
  I je horní bajt, R dolní bajt včetně bitu 7 (jako LD I,A a LD R,A).
- `expected` (int, 0..65535, volitelný) - podmíněný zápis
  (compare-and-swap): zapíše jen tehdy, když má registr pořád tuto
  hodnotu. Porovnání i zápis proběhnou v emulačním vlákně najednou,
  jinak chyba `Precondition failed: register <reg> changed (expected=...,
  current=...)` a nic se nezapíše.
- `expected_state_rev` (int, volitelný) - zapíše jen při stejné revizi
  stavu (v pauze); viz odstavec o revizi stavu výše.

Vrací `{"reg", "value", "previous", "state_rev"}` - `previous` je
hodnota před zápisem, `state_rev` revize po něm.

**Destruktivní operace.** Zápis do `PC` mění tok provádění, zápis
do `SP` invaliduje aktuální call stack. Před experimenty doporučeno
uložit snapshot. Pro typický use case "skoč na adresu" stačí
`reg="PC", value=<addr>` - klient si pak může přečíst nové
registry přes `emu_get_registers`.

### `emu_mem_read`

Přečte N bajtů z Z80 paměti počínaje danou adresou. Argumenty:

- `address` (int, 0..0xFFFF) - start adresa
- `length` (int, 1..65536) - počet bajtů
- `want_data` (bool, volitelný, default true) - false = jen hash

Vrací base64-enkódovaná data (`data_b64`) a `sha256` (SHA-256 bajtů,
64 hex znaků malými písmeny). S `want_data=false` jen hash: porovnáním
s dřívějším čtením se pozná, jestli se paměť změnila, bez stahování
dat. Region check NE - lze číst cokoliv
(ROM, RAM, peripheral mapped, ...). Banking se respektuje (= čte
se to, co by CPU vidělo na dané adrese).

### `emu_mem_write` (sensitive)

Zapíše bajty na Z80 adresu. **Destruktivní**. Argumenty:

- `addr` (int, 0..0xFFFF) - start adresa
- `data_hex` (hex řetězec, např. `"DEADBEEF"` nebo `"DE AD BE EF"`) -
  bajty k zápisu
- `expected_sha256` (string, volitelný) - podmíněný zápis: zapíše jen
  tehdy, když SHA-256 právě přepisovaných bajtů pořád odpovídá této
  hodnotě (`sha256` z `emu_mem_read` nebo z okna `emu_state_observe`
  téhož rozsahu). Kontrola i zápis proběhnou v emulačním vlákně
  najednou, jinak chyba `Precondition failed: memory changed (...)`
  a nic se nezapíše.
- `want_hashes` (bool, volitelný) - vrátí `before_sha256`
  a `after_sha256` i bez podmínky
- `expected_state_rev` (int, volitelný) - zapíše jen při stejné revizi
  stavu (v pauze); kontroluje se před `expected_sha256`

Aplikuje region check (= jen RAM). Pokud adresa není v RAM,
tool selže s `MEM_WRITE region check failed` (region check má přednost
před podmínkou obsahu). Vrací `{"addr", "length", "state_rev"}`,
s podmínkou nebo
`want_hashes` navíc `before_sha256` a `after_sha256`. Adresa jde přes
aktuální mapování paměti; zápis, který musí trefit jednu fyzickou
buňku, patří do `emu_region_write`. Recept:
`emulator://docs/conditional_writes`.

### `emu_state_observe`

Přečte registry, příznaky, číslo běhu (`run_seq`), emulovaný čas a až
16 oken paměti v **jednom průchodu emulačního vlákna**, takže vše
pochází z jednoho okamžiku - i za běhu (pak je okamžikem začátek snímku
a volání čeká nejvýš jeden snímek). Dvě samostatná volání
(`emu_get_cpu_panel_batch` + `emu_mem_read`) vidí za běhu vždy dva různé
snímky. Argumenty:

- `windows` (seznam 0..16 položek, celkem nejvýš 65536 bajtů) - položka
  je rozsah CPU adres `{"addr": <int>, "len": <int>}` (aktuální
  mapování) nebo fyzický region `{"region": {"kind": "<druh>", "sub_id":
  <int>}, "offset": <int>, "length": <int>}` (druhy z `emu_regions_list`,
  bez ID regionu, takže okno platí i po změně sestavy HW); volitelně
  `name` (vrací se zpět) a `want_data`
- `include` (seznam, volitelný) - `raster`, `im2`, `last_instr`,
  `memory_map`
- `hashes` (seznam, volitelný) - SHA-256 částí stavu `cpu`, `ram`,
  `vram`, `memext`, `pcg` (stejná definice jako hashe záznamu vstupů)
- `want_data` (bool, default true) - false = u oken jen `sha256`
- `if_state_rev_differs` (int, volitelný) - `state_rev` předchozího
  čtení; v pauze při stejné revizi se nic nečte a odpověď je jen
  `{"not_modified": true, "state_rev", "run_seq", "running": false,
  "stable": true}`

Vrací `run_seq`, `state_rev`, `running`, `stable` (true jen v pauze), `drain`
(`frame` / `paused`), `time` (`frame`, `frame_ticks`, `ticks` = takty GDG od startu emulátoru, `total_cycles`),
`regs`, `flags`, `windows` (echo, `sha256` - stejná hodnota jako
`emu_mem_read` / `emu_region_read` rozsahu - a `data_b64`), `complete`
a vyžádané sekce. Nepřipojený region dá oknu `error:
"region_unavailable"` a `complete: false`, volání ale uspěje. Neplatná
okna (moc oken, moc bajtů, přes konec adresního prostoru nebo regionu,
neznámý druh) jsou `Invalid parameters`. Čtení je bez vedlejších efektů.
Podrobně: `emulator://docs/state_observe`.

### `emu_machine_hash`

Obsahový otisk celého stroje, spočítaný emu vláknem v jednom průchodu
(v pauze hned, za běhu na hranici snímku). Argumenty:

- `parts` (pole, volitelné) - jména částí `cpu`, `ram`, `memext`, `vram`,
  `pcg`, `periph`, `memmap`, `rom`, `media`, `inputs`, `ramdisk`, `cmt`, `unicard`;
  výchozí všechny
- `include_media` (bool, výchozí false) - hashovat i obsah obrazů disket,
  Quick Disku, IDE8 a GIDE, pásky (tak, jak je v emulátoru, i s neuloženými
  změnami - nikdy soubor na disku; přehrání dá stejnou hodnotu), FLASH
  MemExt a RAM disků


Vrací `sha256` (přes vyžádané části), `parts` (`{jméno: hex}`, `null` =
část v této sestavě nebo konfiguraci není), `covered`, `not_covered`
(oblasti, které otisk nevidí nikdy: obraz, zvuk, plotter, ...),
`include_media`, `state_rev`, `run_seq`, `running`, `stable`
a `elapsed_us`. Porovnávat jde dva otisky z pauzy se stejnými argumenty.
Neznámé jméno části = `Invalid parameters`. Čtení nemá vedlejší efekty.
Podrobně: `emulator://docs/state_revision`.

### `emu_bp_add`

Přidá breakpoint. Ve výchozím stavu execution BP (= pause při dosažení
PC = address), ale umí i typed (memory / I/O) BP a podmínku.
Argumenty:

- `addr` (int, 0..0xFFFF) - adresa BP (PC pro exec; sledovaná
  adresa / port pro typed). Argumenty MCP jsou čísla v JSON, hex adresu
  je tedy nutné převést do desítkové soustavy (0xF633 = 63027); chybný
  převod ukáže hned `addr_hex` v odpovědi (62515 je 0xF433, ne 0xF633).
- `type` (string, volitelný, default `"exec"`) - typ BP: `"exec"`
  (execution), `"memr"` (čtení paměti), `"memw"` (zápis do paměti),
  `"ior"` (I/O IN), `"iow"` (I/O OUT)
- `condition` (string, volitelný) - podmínkový výraz (bp_expr DSL,
  např. `A == 0x42`). Prázdné = bezpodmínečný BP.

Prostý exec BP bez podmínky jde lehkou cestou. Typed BP nebo BP
s podmínkou se transparentně vytvoří přes `emu_bp_create_with_init`
(= jednotná cesta pro typed breakpointy) - není potřeba volat
create ručně.

Odpověď: `{"id", "addr", "addr_hex", "enabled", "conflict_id"}`.
Adresu smí držet jen jeden zapnutý exec breakpoint. Druhý na téže adrese
se přesto vytvoří, ale vypnutý: odpověď pak má `enabled: false`,
`conflict_id` (breakpoint, který adresu drží) a `warning`. Typed
breakpointy (memr/memw/ior/iow) toto omezení nemají. Typed BP a BP
s podmínkou vrací odpověď `emu_bp_create_with_init`.

### `emu_bp_list`

Vrátí seznam aktuálních breakpointů. Návrat:
`{"count": <int>, "breakpoints": [...]}`, kde každý záznam nese:

- `id` (int) - handle breakpointu
- `addr` (int) - adresa
- `addr_hex` (string) - `addr` ve tvaru `0xF633`
- `addr_end` (int) - horní mez rozsahu adres (včetně); platí jen pro
  `addr_match_mode` `RANGE`
- `addr_match_mode` (string) - `SINGLE` (jen `addr`), `RANGE`
  (`addr`..`addr_end`) nebo `MASK` (`(x & addr_mask) == (addr & addr_mask)`);
  týká se `PC_EXEC` / `MEM_R` / `MEM_W`
- `addr_mask` (int) - AND maska; platí jen pro `addr_match_mode` `MASK`
- `enabled` (bool)
- `type` (string) - kanonický UPPER_SNAKE typ (`PC_EXEC` / `MEM_R` /
  `MEM_W` / `IORQ_R` / `IORQ_W` / ...)
- `zone` (string) - paměťová zóna (`CPU_VIEW` / `RAM` / ...)
- `bank_id` (int) - index banky (pro zónu `MMEXT_BANK`)
- `bank_id_end` (int) - horní mez rozsahu bank (včetně); platí jen pro
  `bank_match_mode` `RANGE`
- `bank_match_mode` (string) - `SINGLE` / `RANGE` / `MASK` pro `bank_id`
- `bank_id_mask` (int) - AND maska pro `bank_id`; platí jen v režimu `MASK`
- `hits` (int) - počítadlo střelení BP
- `condition` (string nebo null, pokud bezpodmínečný)

### `emu_bp_remove`

Odstraní konkrétní breakpoint podle jeho ID. Argumenty:

- `id` (int) - ID získané z `emu_bp_add` nebo `emu_bp_list`

Vrací `{"id": <int>, "removed": true}` při úspěchu. Pokud ID
neexistuje, tool vrátí error.

### `emu_bp_clear`

Smaže všechny aktuální breakpointy najednou. Žádné argumenty.
Implementace dvoufázová (BP_LIST + N x BP_REMOVE), takže není
plně atomická - GUI by mohlo přidat BP mezi voláními, ten se
neodstraní (best-effort). Vrací `{"count": <int>, "cleared":
true}` s počtem skutečně odstraněných.

### `emu_bp_enable`

Toggle BP enabled flagu bez mazání ze seznamu. Užitečné pro
dočasné vypnutí BP, který chcete pak zase aktivovat (nemusíte
si pamatovat adresu). Argumenty:

- `id` (int) - ID breakpointu
- `enabled` (bool) - true = aktivní, false = ponechán v seznamu
  ale neaktivní

### `emu_step_into`

Provede přesně jednu Z80 instrukci. Pro CALL/RST je další
instrukce na cílové adrese (= step INTO subroutine, na rozdíl
od `emu_step_over`). Vyžaduje pause stav: tool se vrátí po
provedení kroku (`completed: true`). Na běžícím emulátoru se nic
nestane a emulace běží dál (`completed: false`, `running: true`).
Vrací `{"stepped": true, "completed", "running", "run_seq"}`;
`stepped` zůstává kvůli kompatibilitě a je vždy true.

### `emu_step_over`

Jako `emu_step_into` pro běžné instrukce, ale pro CALL/RST/DJNZ
a blokové instrukce nastaví dočasný BP na addr+length a run-to
(= subroutine se vykoná jako jeden krok). Vyžaduje pause stav. Běžná
instrukce: tool se vrátí po kroku (`completed: true`). Přes
CALL/RST/DJNZ/blokové instrukce se vrátí hned (`completed: false`,
`running: true`); když run-to zastaví na svém dočasném BP, nese událost
`paused` hodnotu `reason: "run_to"` (viz `emu_run_until_addr`), čekat
přes `emu_wait_stop(run_seq)`. Na běžícím emulátoru emulaci jen
pauzne (`paused_only: true`).

### `emu_step_n`

Provede N instrukcí jako sekvenci `emu_step_into`. Argument:

- `count` (int, 1..1000) - počet kroků

Pokud kterýkoliv step selže mid-loop (= BP trefený, jiný důvod
pro pause), tool vrátí partial counter s `partial=true` flagem
v odpovědi. Návrat: `{"count": <int>, "requested": <int>,
"partial": <bool>}`. Tool se vrátí po provedení posledního kroku.

### `emu_run_until_addr`

Nastaví dočasný BP na cílovou adresu a spustí emulaci. Emu se
zapauzuje, jakmile PC dosáhne `addr` (nebo zatím trefí jiný
permanentní BP). Argumenty:

- `addr` (int, 0..65535) - cílová PC adresa
- `max_cycles` (int, volitelný, default 10 mil.) - jen informativní,
  vrací se zpět, nic neomezuje
- `deadline_frames` / `deadline_ms` / `deadline_ticks` (int, volitelný,
  nejvýš jeden) - zastaví běh v emulovaném čase, když `addr` nedosáhne
  (důvod `"deadline"`), viz `emu_resume`

Odpověď `{"addr", "addr_hex", "max_cycles", "running": true, "run_seq"}`
(plus `deadline_ticks`); na zastavení se čeká přes `emu_wait_stop(run_seq)`.

Vyžaduje pause stav. Na běžícím emulátoru vrátí chybu
`Emulator is running: run_until_addr needs a paused emulator ...`
a emulátor běží dál beze změny (čerstvě spuštěný emulátor běží, proto
nejdřív `emu_pause`).

Když PC dosáhne `addr`, emulátor vyšle událost `paused`
s `{"reason": "run_to", "pc": <addr>, "run_seq": ...}` (topic `paused`,
viz `emu_event_subscribe`), takže klient může čekat přes `emu_wait_stop`
nebo `emu_event_poll` místo pollování `emu_status`. Zastaví-li emulaci dřív trvalý breakpoint,
nebo trvalý breakpoint na `addr`, je událost jeho (`reason: "breakpoint"`),
nikdy obě. Trvalý breakpoint na `addr`, který nezastaví (nesplněná
podmínka, `skip_count`, akce s pokračováním), cíl nezakryje: běh na `addr`
přesto zastaví s `reason: "run_to"`.

### `emu_snapshot_save` (sensitive - přepíše soubor)

Uloží kompletní stav emulátoru do .mzs souboru na disk. Argumenty:

- `path` (string) - filesystem cesta k .mzs souboru
- `description` (string, volitelný) - lidsky čitelný popis vložený
  do metadat snapshotu

Vyžaduje pause stav. Odpověď:
`{"path": <str>, "ok": true, "result_code": 0}`.

### `emu_snapshot_save_buffer`

Stejné jako `emu_snapshot_save`, ale výsledný .mzs ZIP se vrátí jako
inline base64 string místo zápisu na disk. Užitečné když AI klient
nemůže/nechce psát na filesystém emu hosta. Argumenty:

- `description` (string, volitelný)

Odpověď: `{"bytes_b64": <str>, "size": <int>, "ok": true}`. Klient
si může `bytes_b64` uložit a později poslat zpět přes
`emu_snapshot_load_buffer`.

### `emu_snapshot_load` (sensitive - přepíše stav)

Načte .mzs ze souboru. Po úspěchu zůstává emulátor v pauze na PC
zachyceném ve snapshotu. Argument:

- `path` (string) - filesystem cesta k .mzs souboru

Vyžaduje pause stav (čerstvě spuštěný emulátor běží, proto nejdřív
`emu_pause`). Chyba uvádí důvod, např.
`snapshot_load failed: Emulator is not paused (pause it first, e.g. emu_pause)`
nebo `snapshot_load failed: I/O error (result_code 1)`.

Odpověď: `{"path": <str>, "ok": true, "result_code": 0}`.

### `emu_snapshot_load_buffer` (sensitive)

Načte snapshot z inline base64 bufferu (typicky vyrobeného předchozím
`emu_snapshot_save_buffer`). Argument:

- `bytes_b64` (string) - base64-encoded .mzs ZIP

Vyžaduje pause stav, stejně jako `emu_snapshot_load` (stejné texty chyb).

Odpověď: `{"size": <int>, "ok": true, "result_code": 0}`.

### `emu_cooperation_hint_set`

Self-binding instrukce, kterou si AI klient dobrovolně uloží do server
stavu, aby si sám sebe omezil mezi requesty (MCP je per-request
stateless). Server hint pouze persistne + broadcast UI notifikaci -
**žádné hard enforcement** (= AI hint může porušit, porušení skončí
v auditu).

Argumenty:

- `mode` (string, povinný) - jeden z:
    - `free` - bez omezení (clear)
    - `read_only` - AI bude volat jen read-only tools/resources
    - `paused_only` - AI bude volat tools jen pokud emu paused
- `until` (string, volitelný) - ISO 8601 timestamp nebo lidský popis
  ("next user message", "30 min"). Prázdné = otevřená délka.

Odpověď: `{"mode": <str>, "until": <str>, "ok": true}`.

### `emu_symbol_add`

Přidá user-defined symbol (named address) do symbol table. Pokud
symbol se stejným jménem existuje, je přepsán. Symboly jsou vidět
v disassembleru, breakpoint výrazech a další AI introspekci.

Argumenty:

- `addr` (int, povinný) - 0..65535
- `name` (string, povinný) - identifier z [A-Za-z0-9_.], no whitespace
- `comment` (string, volitelný) - human-readable komentář
- `kind` (string, volitelný) - "LABEL" / "DATA" / "BOOKMARK" (default
  "LABEL"). Aktuálně echo-only - storage vždy uloží jako user label.

Odpověď: `{"added": true, "addr": <int>, "name": <str>, "kind": <str>}`.

### `emu_symbol_remove`

Odebere symbol podle jména nebo podle adresy. Právě jeden z `name` /
`addr` musí být zadaný.

Argumenty:

- `name` (string, volitelný) - identifier
- `addr` (int, volitelný) - 0..65535 (`-1` = nepoužito)

Odpověď: `{"removed": <bool>, "name": <str>}` nebo `{"removed": <bool>,
"addr": <int>}` podle toho, co bylo zadané.

### `emu_symbol_lookup`

Read-only vyhledání jednoho symbolu. Argument `query` je
auto-detekovaný:

- hex string (`0x4242`, `4242h`, `$4242`) -> lookup by addr
- jinak -> lookup by name (case-sensitive)

Lookup vrací symbol s nejvyšší prioritou (user label > MAP > NOI >
SJASMPLUS).

Odpověď: `{"found": true, "addr": <int>, "name": <str>, "comment":
<str>, "source": <int>}` nebo `{"found": false}`. `source` je
číselný kód zdroje symbolu (0=SJASMPLUS, 1=NOI, 2=MAP, 3=user label).

### `emu_symbol_list`

Vypíše symboly matching name prefix. Užitečné pro AI prohlížení
symbol table (např. všechny `ROM_*` rutiny).

Argumenty:

- `prefix` (string, volitelný) - filter name prefix (default "" = vše)
- `limit` (int, volitelný) - max počet záznamů (1..1000, default 100)

Odpověď: `{"count": <int>, "items": [{"addr", "name", "comment",
"source"}, ...]}`.

### `emu_bookmark_add`

Přidá pojmenovanou adresovou záložku do debugger bookmark storage.
Záložky jsou vidět v debugger UI a v Resource `emulator://bookmarks`.
Vstup `input` se resolve na 16-bit adresu dynamicky: může to být hex
literál (`$1234`, `0x1234`, `#1234`, `1234h`, `1234`) nebo jméno
symbolu ze sym_db. Symbol jméno umožní, aby záložka sledovala symbol
i po změně jeho adresy. Záložka je označená ownerem `mcp`.

Argumenty:

- `input` (string, povinný) - hex literál nebo jméno symbolu
- `comment` (string, volitelný) - human-readable poznámka

Odpověď: `{"id": <int>, "input": <str>, "comment": <str>, "addr":
<int|null>, "addr_resolved": <bool>, "owner": "mcp"}`. `addr` je
`null`, pokud `input` nelze resolvovat (např. neznámý symbol) -
záložka se i tak uloží a resolve se zkusí později.

### `emu_bookmark_remove`

Odebere záložku podle ID. ID jsou monotonní a v rámci session se
nerecyklují; získat je lze z Resource `emulator://bookmarks`. Odebrání
neexistujícího ID není chyba - vrátí `removed=false`.

Argumenty:

- `id` (int, povinný) - ID záložky (>= 1)

Odpověď: `{"id": <int>, "removed": <bool>}`.

### `emu_step_out`

Run dokud Z80 nevrátí (RET) z aktuální subroutine. Implementačně:
získá top frame ze shadow callstacku, vezme jeho `return_addr`,
nastaví temporary breakpoint a spustí run-to.

Předpoklady:

- Callstack tracking musí být aktivní (zapnout v Callstack debugger
  okně nebo přes `--callstack` CLI flag).
- Emulátor musí být pausnutý před voláním.

Argumenty:

- `max_cycles` (int, volitelný, default 10000000) - jen informativní,
  vrací se zpět, nic neomezuje
- `deadline_frames` / `deadline_ms` / `deadline_ticks` (int, volitelný,
  nejvýš jeden) - zastaví běh v emulovaném čase, když se funkce
  nevrátí (důvod `"deadline"`), viz `emu_resume`

Odpověď: `{"return_addr": <int>, "max_cycles": <int>, "running": true,
"run_seq": <int>}` (plus `deadline_ticks`) nebo error pokud callstack
neaktivní / prázdný stack / emu už běží. Dosažení `return_addr` vyšle
událost `paused` s `reason: "run_to"` (viz `emu_run_until_addr`); čekat
přes `emu_wait_stop(run_seq)`.

### `emu_run_until_raster`

Spustí emu a opakovaně step_into + raster snapshot, dokud GDG paprsek
nedorazí na cílovou scanline (a volitelně column). Užitečné pro
ladění mid-frame raster efektů (palette swap, scroll register write,
BCOL change) které jsou časované proti video signálu.

Argumenty:

- `line` (int, 0..511) - cílová scanline. Pro MZ-800 PAL frame má
  312 řádků, NTSC 262.
- `col` (int, volitelný, -1..2047, default -1) - cílový GDG column.
  -1 = libovolný column na cílové line.
- `max_cycles` (int, volitelný, default 10000000) - bezpečnostní cap
  na T-states polling smyčky.

Přesnost je omezena délkou Z80 instrukce (4-23 T-states ~ +/-10 GDG
ticks ~ +/-5 viditelných pixelů). Pro mid-frame efekty dostačující.

Smyčka běží uvnitř jednoho požadavku a nejde zrušit; skončí nejpozději
po 20 s času hostitele (`time_limited: true`), aby odpověď přišla před
30 s limitem transportu. Emulace pak stojí v pauze tam, kam smyčka
došla.

Odpověď: `{"scanline": <int>, "column_pixel": <int>, "frame_number":
<int>, "total_cycles": <int>, "delta_cycles": <int>, "reached":
<bool>, "time_limited": <bool>}`. `reached=false` znamená, že smyčka
skončila na bezpečnostním stropu nebo na časovém limitu.

### `emu_run_until_tstate`

Běh do času. Cíl je právě jeden z:

- `target_ticks` (int >= 0, doporučeno) - čas v taktech GDG od startu
  emulátoru (sloupec `t` v `emu_trace_read`, `time.ticks` ze
  `emu_state_observe`, `stop_ticks`, `Cycle` v podmínce breakpointu);
  nepřetéká a reset ho nenuluje. Emulátor (v pauze) se rozběhne a sám se
  zastaví na začátku první instrukce s časem >= cíl (důvod zastavení
  `run_until_ticks`); přijetí přerušení mezi tím patří k předchozí
  instrukci. Breakpoint může běh zastavit dřív. Cíl v minulosti nebo
  teď vrátí hned `reached: true`. Odpověď: `{"ticks", "target_ticks",
  "delta_ticks", "exact" (instrukce začala přesně v cíli), "reached",
  "stopped_by", "time_limited", "run_seq"}`; po 20 s se emulace
  pozastaví (`time_limited: true`).
- `target_total_cycles` (int) - absolutní cílový cycle counter
  (`total_cycles` v raster snapshotu, 32bitový počet T-stavů od resetu
  CPU). **Musí být větší než aktuální** (server vrací chybu pro past
  targets). Server krokuje instrukci po instrukci.

Argumenty navíc:

- `max_cycles` (int, volitelný, default 10000000) - bezpečnostní cap
  delta T-states od začátku polling smyčky (jen s `target_total_cycles`).

Pozn.: `total_cycles` je uint32, přetéká každých ~20 minut při 3.5 MHz.
Wraparound není ošetřen - typický klient cílí na delta v řádu sekund.

Stejně jako `emu_run_until_raster` skončí smyčka nejpozději po 20 s
času hostitele (`time_limited: true`).

Odpověď: `{"total_cycles": <int>, "target": <int>, "delta_cycles":
<int>, "reached": <bool>, "time_limited": <bool>}`.

### `emu_run_until_event`

Spustí polling smyčku dokud nenastane daný event. Podporované kindy:

- `"frame_done"` - uplynulo N video framů. `params`: `{"count": <int>}`
  (default 1, rozsah 1..10000).
- `"breakpoint_hit"` - spustí emu a čeká dokud BP nezpůsobí pause
  (nebo timeout). `params` může obsahovat `{"id": <int>}` (zatím
  ignorováno - jakákoliv pause splňuje čekání).

Argumenty:

- `kind` (string) - viz výše
- `params` (object, volitelný) - kind-specific
- `max_cycles` (int, volitelný, default 10000000) - bezpečnostní cap

Čekání skončí nejpozději po 20 s času hostitele (`time_limited: true`;
u `breakpoint_hit` je emulace pak v pauze). Na dlouhé čekání použij
`emu_resume` s deadlinem a `emu_wait_stop`.

Odpověď: `{"kind": <str>, "reached": <bool>, "delta_cycles": <int>,
"time_limited": <bool>, ...}` plus kind-specific fields (`frames_done`
pro `frame_done`, `paused` pro `breakpoint_hit`).

### `emu_io_read` (sensitive)

Z80 IN port - **reálné čtení s plnými side-effecty** na chipu
(PSG status flag reset, FDC IDX strobe, GDG DMD strobe). Argumenty:

- `port` (int, 0..65535)

Vrací `{"port": <int>, "value": <0..255>}`.

### `emu_io_write` (sensitive)

Z80 OUT port - **destruktivní zápis** přes plnou cestu Z80 OUT
(PSG latch, FDC command, GDG mode register, PIO output bity, ...).
Argumenty:

- `port` (int, 0..65535)
- `value` (int, 0..255)

Vrací echo `{"port": <int>, "value": <int>}`. Pokud klient
subscribuje topic `io_write`, každé OUT z hot pathu Z80 (= i mimo
tento Tool) emituje event s polem `{port, value, cycles}`.

### `emu_irq_inject` (sensitive)

Force maskable IRQ. Argumenty:

- `source` (string, default `"manual"`) - audit label
- `vector` (int, -1 nebo 0..255) - IM2 vektor, použije se přímo (i 0);
  `-1` použije default vektor z chipu

Injekce s vektorem se chová jako samostatné virtuální zařízení: čekající
přerušení Z80 PIO nepotvrdí, to dál čeká a přijme se při dalším přijetí.
Bez vektoru (`-1`) se vektor čte ze sběrnice jako u žádosti zařízení
(čekající PIO ho dodá a potvrdí se).

Skutečné přijetí IRQ závisí na IFF1 (= pokud `DI`, IRQ se zapamatuje
a vykoná se po nejbližším `EI`). Vrací
`{"injected": true, "source": "...", "vector_used": <int|null>}`.

### `emu_nmi_inject` (sensitive)

Force NMI. Bez argumentů. Po dokončení aktuální instrukce CPU
skočí na 0x0066 a vynuluje IFF1; IFF2 se nemění (RETN z něj IFF1
obnoví). NMI je
**nemaskovatelné** - vždy se přijme. Aktivní linka INT obvodu (CTC2,
Z80 PIO, FDC) se kvůli NMI nezapamatuje: po RETN se INT přijme jen
tehdy, když linka stále trvá. Vrací `{"injected": true}`.

### `emu_mem_write_force` (sensitive)

Zápis bajtů na Z80 adresu **bez region checku**. Identicky validuje
vstup jako `emu_mem_write`, ale neaplikuje filter na ROM/CG-ROM
oblasti - bajty se zapíšou přes banking-aware path, tedy do RAM
která je pod ROM namapovaná, nebo zachová ROM byte beze změny tam
kde ROM aktivní.

Argumenty:

- `addr` (int, 0..65535)
- `data_hex` (string, even-length hex)
- `expected_sha256`, `want_hashes` (volitelné) - podmíněný zápis jako
  u `emu_mem_write`

Vrací `{"addr": <int>, "length": <int>}` (s podmínkou nebo
`want_hashes` navíc `before_sha256` / `after_sha256`). Pro skutečný "patch ROM"
zápis (= bypass ROM mappingu) je nutné dřív přepnout banking přes
`emu_io_write` na porty 0xE0..0xE4.

## Watch tools

Watch tools wrappují existující debugger Watch panel. Watche slouží
k dlouhodobému sledování konkrétní paměťové buňky nebo výrazu - klient
nemusí pokaždé volat `emu_mem_read`, stačí jedno `emu_watch_list` pro
snapshot všech registrovaných hodnot.

Watch řádek má tři módy:

- `address` - literal Z80 adresa + typ (default)
- `expr_scalar` - výraz se vyhodnotí jako int32, `type` určuje display
  formát (žádný extra memory read)
- `expr_deref` - výraz se vyhodnotí jako uint16 adresa, z té se čte
  podle `type` (analogicky jako `address`, jen adresa je dynamická)

Podporované typy (`type` argument): `u8` (default), `i8`, `u16le`,
`u16be`, `i16le`, `i16be`, `u32le`, `u32be`, `i32le`, `i32be`, `bit`,
`ascii`, `mzascii`, `bytes`.

### `emu_watch_add`

Přidá watch řádek do storage. Argumenty:

- `name` (string, optional) - jméno řádku (prázdné = anonymní)
- `addr` (int, optional, 0..65535) - jen pro mode=address
- `mode` (string, optional) - "address" / "expr_scalar" / "expr_deref"
- `expr` (string, optional) - výraz (povinný pro expr_* módy)
- `type` (string, optional, default "u8")

Vrací `{"index": <int>, "name", "mode", "type", "addr"}`.

### `emu_watch_remove`

Odebere watch řádek podle `name` nebo `index`. Vrací
`{"removed": <bool>, "index": <int>}`. `removed=false` = nenalezeno.

### `emu_watch_list`

Vrátí seznam všech watchů s aktuálními hodnotami:
`{"count": <int>, "items": [{"index", "name", "mode", "type", "addr",
"expr", "value"}, ...]}`. `value` je zformátovaný string podle typu
+ display formátu.

Limit 256 řádků (= praktický cap watch UI).

### `emu_watch_eval`

Vyhodnotí buď existující watch (přes `name` nebo `index`) nebo
ad-hoc výraz (`expr`). Při `expr` se výraz parsuje + vyhodnotí
bez perzistentního přidání.

Vrací `{"value_str": "...", "value_int": <int>, "error": ... | null}`.

## Callstack tool

### `emu_callstack_get`

Vrátí snapshot shadow stacku. Shadow stack pushuje na CALL / RST /
IRQ accept / NMI a popuje na RET / RETI / RETN nezávisle na CPU SP -
umožňuje sledovat hloubku volání i když Z80 stack obsahuje "garbage"
pushe (typicky CP/M BDOS dispatch přes PUSH+RET trampolínu).

Argumenty:

- `max_depth` (int, optional, 1..256, default 64) - omezí počet
  vrácených frames (vezme se top N).

Vrací `{"active", "count", "current_depth", "max_depth_reached",
"divergence_count", "overflow_count", "cycles_now", "frames": [...]}`.
Každý frame má `depth` (0 = top), `return_addr`, `call_site_addr`,
`target_addr`, `sp_at_entry`, `cycles_at_entry`, `kind` (string).

`kind` je jeden z: `call` / `rst` / `irq_im0` / `irq_im1` / `irq_im2`
/ `nmi` / `synthetic`.

Pokud `active=false`, Callstack subsystém je vypnutý - aktivace přes
GUI Settings nebo CLI `--callstack`. Bez aktivního subsystému je
`count` vždy 0.

## CDL tools

CDL = Code/Data Logger. Per-bajt klasifikace memory přístupů (Read /
Write / eXecute / Stack-write) postavená nad Memory Heatmap
subsystémem. FCEUX-style CDL bitmap je `counter > 0`.

### `emu_cdl_start`

Spustí CDL recording. Triggeruje swap CPU callbacků na slow path
s logging callbackem. Existující countery se nevynulují - klient by
měl volat `emu_cdl_reset` pokud chce čistý baseline. Vrací
`{"started": true, "mode": "always"}`.

### `emu_cdl_stop`

Zastaví CDL recording. Data zůstávají zachovaná pro pozdější export.
Vrací `{"stopped": true, "mode": "off"}`.

### `emu_cdl_reset`

Vynuluje všechny CDL countery. Mode se nemění - pokud bylo recording
aktivní, pokračuje od nuly. Vrací `{"reset": true}`.

### `emu_cdl_export`

Exportuje CDL data do sady souborů. Argument `path` ukazuje na
cílový meta JSON soubor (např. `/tmp/cdl-export/snap1.json`).
Exporter vytvoří parent adresář pokud neexistuje a zapíše:

- `snap1.json` - meta s region descriptory
- `snap1_bus.cdl` - binární counter array pro CPU bus mapu
- `snap1_ram.cdl` - pro hlavní RAM
- `snap1_rom_*.cdl` - pro ROM regiony
- `snap1_vram*.cdl` - pro VRAM (MZ-800 má víc per-mode regionů)
- `snap1_iorq_*.cdl` - pro I/O porty

Layout cell = 16 B (`r`, `w`, `x`, `s` jako uint32 LE counter).

Vrací `{"path": "...", "region_count": <int>}`. `region_count` je
počet exportovaných region souborů (= dependent na platformě).
Když zápis selže, chyba `cdl_export failed: ...` jmenuje první soubor
nebo složku, kterou nešlo zapsat; soubory zapsané předtím zůstanou.

## Trace tools

Lifecycle ovládání 5 binárních kanálů trace-suite (`cputrack`,
`iorqlog`, `intlog`, `hwlog`, `marklog`) za běhu. Rozhraní zrcadlí CDL tooly -
umožňuje AI klientovi ohraničit záznam přesně kolem sledovaného úseku
místo ukládání až při ukončení emulátoru. Detaily formátu výstupu viz
[Trace Suite](../debugger/Trace_Suite.md).

Všechny 4 tooly mají povinný argument:

- `channel` (string, povinný) - jeden z `cputrack` / `iorqlog` /
  `intlog` / `hwlog` / `marklog` (`marklog` zaznamenává značky z akce
  breakpointu `mark`).

### `emu_trace_start`

Spustí záznam kanálu (= režim ALWAYS). Argument `regs` (bool, volitelný,
jen cputrack): `true` zaznamená po každé instrukci registry CPU (formát 3,
32 B na záznam místo 12), `false` formát 2; bez něj platí volba
z konfigurace (`[TRACE_CPUTRACK] regs`). Když cputrack už nahrává v druhém
formátu, volání selže (nejdřív ho zastavte). Vrací `{"started": true}`.

### `emu_trace_stop`

Zastaví záznam kanálu; segment se uzavře (flush + close). Vrací
`{"stopped": true}`.

### `emu_trace_reset`

Zapíše rozpracovaný chunk a manifest aktuálního segmentu kanálu na disk;
záznam pokračuje ve stejném segmentu a nic zaznamenaného se nezahodí.
U cputrack navíc vynuluje HALT/self-loop collapse: T-stavy sbaleného
běhu, které ještě nejsou zapsané, zahodí a další instrukce začne nový
záznam. Samostatný segment založí `emu_trace_save`
s novou cestou, nebo `emu_trace_stop` a `emu_trace_start`. Vrací
`{"reset": true}`.

### `emu_trace_save`

Uloží / přesměruje segment kanálu. Argument:

- `path` (string, volitelný) - cílová cesta NÁSLEDUJÍCÍHO segmentu. Bez
  `path` se jen uzavře a znovuotevře aktuální segment na stávající
  dir/name (= "ulož teď").

Vrací `{"saved": true, "path": <str|null>}`.

### `emu_trace_status`

Stav kanálů pro čtení. Argument `channel` (volitelný; jeden z 5 trace
kanálů nebo `eventlog` pro ring Event Vieweru; prázdný = všechny). Vrací
`{"channels": [...]}` s položkami: `segment` (0 = zatím nic
nezaznamenáno), `live`, `truncated`, `first_seq`, `next_seq`, `lost`,
`record_size`, `format_version` (cputrack 2, s registry 3), `chunks`,
`bytes_on_disk`, `dir`, `name` a `has_time`; u cputrack navíc `has_regs`
(segment s registry) a `initial_regs` (stav CPU na začátku posledního
segmentu, celá čísla jako v manifestu; před prvním záznamem null).

### `emu_trace_read`

Stránka záznamů kanálu (`cputrack`, `iorqlog`, `intlog`, `hwlog`,
`marklog`, `eventlog`, `ramlog` (záznam zápisů do paměti), `bplog` (výstup akcí BP `log` a `stop`) a z paměti zachycení zvuku `audio_psg_writes`,
`audio_levels`, `audio_frames`), i za běhu záznamu - čitelná jsou i data, která
jsou zatím jen v RAM bufferu. Po `emu_trace_stop` zůstane poslední
segment čitelný až do dalšího startu. Argumenty:

- `channel` (string, povinný).
- `cursor` (string) - `next_cursor` předchozí stránky; má přednost před
  `start`.
- `start` (string, výchozí `oldest`) - `oldest`, `newest` (posledních
  `limit` záznamů) nebo `seq:N`.
- `limit` (int, výchozí 200, 1-5000) - nejvýš řádků; u `raw_b64` počet
  záznamů (0 = kolik se vejde do 1 MiB).
- `format` (string) - `rows` (výchozí, dekódované) nebo `raw_b64`.
- `columns` (seznam) - výběr sloupců kanálu (u cputrack výchozí bez
  `kind` a registrů).
- `regs` (string, cputrack) - `after` (výchozí) nebo `before`: který stav
  ukazují sloupce a filtry registrů (`before` = předchozí záznam; null, kde
  není znám).
- `filter` (objekt) - `pc_from`/`pc_to` (cputrack), jména registrů
  `af` .. `halted` s hodnotou nebo `[lo, hi]` (cputrack s registry),
  `port` (<= 0xFF
  porovná dolní bajt), `dir` (`in`/`out`), `type` (`iorq`,
  `mreq_mapped`, `iorq_unconnected`) (iorqlog), `chip`/`sub` (hwlog),
  `marker` (id značky marklog), `channels` (seznam jmen kanálů `ctc0`,
  `psg0_0` .. `psg1_3`; audio_levels, audio_psg_writes), `reg` (`tone_lo`,
  `tone`, `volume`, `noise`; audio_psg_writes), `t_from`/`t_to` (kanály se
  sloupcem `t`); ramlog: `pc_from`/`pc_to` (zapisující instrukce),
  `addr_from`/`addr_to` (CPU adresa), `space`, `src`, `all` (i zápisy,
  které buňku nezměnily, a zápisy pod ROM - ve výchozím stavu skryté);
  bplog: `pc_from`/`pc_to` (`insn_pc`), `bp` (číslo breakpointu, nebo
  jeho přesné jméno jako řetězec), `kind` (`log` nebo `stop`).
- `max_chars` (int, výchozí 20000, 1000-45000) - rozpočet znaků celé
  odpovědi `rows`.
- `max_scan` (int, výchozí 2000000) - nejvýš prohledaných záznamů na
  dotaz.

Sloupce (vždy v tomto pořadí, `columns` v odpovědi):

| Kanál | Sloupce |
|-------|---------|
| `cputrack` | `seq`, `pc`, `bytes`, `asm`, `t_std`, `wait`, `t`, `sym` (výchozí); na požádání `kind`, `af`, `bc`, `de`, `hl`, `ix`, `iy`, `sp`, `wz`, `i`, `r`, `iff1`, `iff2`, `im`, `halted` |
| `iorqlog` | `seq`, `t`, `frame`, `pos`, `type`, `dir`, `src`, `addr`, `value`, `pulse` |
| `intlog` | `seq`, `t`, `frame`, `pos`, `class`, `chip`, `pin`, `edge`, `state` |
| `hwlog` | `seq`, `t`, `frame`, `pos`, `chip`, `sub`, `payload` |
| `marklog` | `seq`, `t`, `frame`, `pos`, `id`, `name` |
| `eventlog` | `seq`, `t`, `frame`, `pos`, `cat`, `sub`, `pc`, `text` |
| `audio_psg_writes` | `seq`, `t`, `time_us`, `frame`, `psg`, `byte`, `ch`, `reg`, `value`, `hz`, `note` |
| `audio_levels` | `seq`, `t`, `time_us`, `frame`, `channel`, `level` |
| `audio_frames` | `seq`, `t`, `time_us`, `len_ticks`, `edges`, `on_pct`, `rms_level`, `max_level`, `ref_rms`, `ref_peak`, `sdl_rms`, `sdl_peak`, `sdl_blocks` (výchozí); na požádání `ref_first`, `sdl_first` |
| `ramlog` | `seq`, `t`, `frame`, `pc`, `sym`, `addr`, `space`, `offset`, `plane`, `old`, `new`, `src`, `flags`, `count`, `tin` |
| `bplog` | `seq`, `t`, `frame`, `insn_pc`, `sym`, `pc`, `bp`, `name`, `kind`, `text`, `flags` |

`t` je v taktech GDG od startu emulace (cputrack: začátek instrukce,
jen s `has_time`); `asm` u cputrack je disassembly z bajtů záznamu,
záznam přijetí přerušení ukazuje `INT ACK`. `kind` u cputrack je `insn`,
`loop`, `int` nebo `sync`; sloupce registrů (16bitové hex, `i` / `r`
8bitové hex, příznaky jako čísla) potřebují segment nahraný s registry,
jinak volání selže. Řádek `sync` (`asm` `SYNC start`, `SYNC pc_range`,
`SYNC write`) nese stav CPU na začátku záznamu, při návratu do rozsahu
filtru PC a po změně mimo instrukci; čas nezabírá. `audio_*`: `t` absolutně,
`time_us` od začátku zachycení ve skutečném čase podle krystalu; `hz` / `note`
(také podle krystalu) jen u nového děliče tónu;
pole `audio_frames` jsou v pořadí `channels` z `emu_audio_capture_status`,
`ref_rms`, `ref_peak`, `sdl_rms`, `sdl_peak` jsou [L, R] int16 (bez zachycení null);
`ref_first` / `sdl_first` je index prvního vzorku snímku v PCM reference / zvukového
výstupu (= `from_sample` okna `emu_audio_capture_pcm` po snímcích; bez proudu null);
oba sloupce jsou jen na vyžádání v `columns` (výchozí řádek má 13 sloupců jako
vydaná verze).

Odpověď nese `segment`, `first_seq`, `next_seq`, `live`, `truncated`,
`lost`, `gap` (ring Event Vieweru: `{from_seq, to_seq}`, když kurzor
ukazuje před `first_seq`), `scanned`, `matched`, `scan_exhausted`
(došel limit `max_scan` - pokračovat kurzorem), `page_full`,
`end_of_data` (stránka došla k `next_seq`), `columns` + `rows` (nebo
`record_size`, `format_version`, `from_seq`, `count`, `data_b64`)
a `next_cursor`. Kurzor ze staršího segmentu (kanál se znovu spustil,
ring Event Vieweru se vymazal) vrátí chybu začínající
`segment_replaced:`.

### `emu_bplog_clear`

Kanál `bplog` drží text akcí breakpointů `log "..."` a `stop "..."`
(tentýž, který emulátor vypisuje jako `[BP-LOG]` a `[BP-STOP]`), aby ho
MCP klient přečetl přes `emu_trace_read(channel="bplog")`. Běží vždy,
nic se nezapíná; dokud žádná akce nic nevypsala, je prázdný (`next_seq`
0) a kurzor vzatý v tu chvíli platí i pro pozdější řádky.
`t`, `frame`, `insn_pc` a `pc` jsou hodnoty `Cycle`, `Frame`, `InsnPC`
a `PC` ve výrazu breakpointu v okamžiku akce, `sym` je symbol `insn_pc`,
`bp` číslo a `name` jméno breakpointu, `kind` `log` nebo `stop`. Text
delší než 239 bajtů se ořízne (`flags` `text_truncated`). Kanál drží
posledních 4096 řádků (starší `lost`, `gap`); reset ani načtení
snapshotu ho nevyprázdní.

`emu_bplog_clear` (bez argumentů) kanál vyprázdní a založí nový segment
(starý kurzor vrátí `segment_replaced:`). Vrací `segment`, `allocated`
(`false` = ještě nic zapsáno), `capacity`, `first_seq`, `next_seq`.

## Nástroje záznamu zápisů do paměti

Záznam zápisů do paměti ([RAM Write Log](../debugger/ram-write-log.md)):
kdo zapsal bajt, který kód zapisuje do oblasti. Každý záznam nese čas `t`
(takty GDG na začátku zapisující instrukce, stejně jako `t` cputrack),
`tin` (čítač T-stavů instrukce v okamžiku zápisu, jen `insn` - přibližná
poloha), `frame`, adresu zapisující instrukce `pc`, CPU adresu
`addr`, buňku (`space` + `offset`: `ram`, `vram`, `pcg`, `memext`, `rom`
= zápis pod ROM, zahozený), `old` / `new` a zdroj `src` (`insn`,
`int_ack` / `nmi_ack` = návratová adresa uložená při přijetí přerušení,
`pc` = ta návratová adresa, `debugger`, `poke`, `freeze`, `cmt_hack`,
`load` = jeden souhrnný záznam nahraného bloku). Reset a načtení snapshotu
záznam vyprázdní. Postup je v MCP dokumentu `emulator://docs/ramlog`.

### `emu_ramlog_start`

Spustí záznam; běžící záznam se nahradí. Argumenty:

- `ranges` (seznam, volitelný, nejvýš 16) - `{"from": 0x4000, "to": 0x40FF}`
  = CPU adresy v okamžiku zápisu (`to` výchozí = `from`),
  `{"space": "vram", "from": 0, "to": 0x1FFF}` = buňky prostoru (`ram`,
  `vram`, `pcg`, `memext`). Prázdný = celá paměť (pomalejší).
- `mode` (string, výchozí `ring`) - `ring` drží nejnovější záznamy,
  `fill` prvních `capacity` záznamů (zbytek se počítá do `dropped`).
- `capacity` (int, výchozí 1048576, 16-16777216) - položek po 32 B.

Vrací stav (viz `emu_ramlog_status`).

### `emu_ramlog_stop`, `emu_ramlog_clear`

Zastaví záznam (záznamy zůstanou čitelné do dalšího startu) / vyprázdní
ho (nový segment, běžící záznam pokračuje). Vrací stav.

### `emu_ramlog_status`

`{"active", "allocated", "segment", "mode", "capacity", "first_seq",
"next_seq", "total", "dropped", "overwritten", "memory_bytes",
"ranges"}`. `first_seq` > 0 = ring přepsal nejstarší záznamy.

### `emu_ramlog_who_wrote`

Poslední zapisovatel a historie zápisů buňky. Argumenty: `addr` (CPU
adresa podle aktuálního mapování; grafická VRAM MZ-800 dá 4 plány) nebo
`space` + `offset`; `limit` (0-1000, výchozí 20 záznamů na buňku);
`include_unchanged` (v JSONL `all`, výchozí false - i zápisy, které buňku
nezměnily).

Vrací `{"active", "segment", "mmio", "cells": [{"space", "offset",
"plane"?, "last": {"seq", "pc", "src", "in_ring"} | null, "history":
[{"seq", "t", "frame", "pc", "addr", "old", "new", "src", "tin"?, "count"?,
"unchanged"?, "suppressed"?}]}]}`, historie od nejnovějšího. `last`
pochází z mapy posledních zapisovatelů a drží se, i když ring záznam už
přepsal (`in_ring: false`). `mmio: true` = adresa je port mapovaný do
paměti, žádná buňka.

### `emu_ramlog_writers`

Instrukce, které zapisovaly do rozsahu, seskupené podle zapisující
instrukce a seřazené podle počtu zápisů. Argumenty: `from_addr`,
`to_addr` (výchozí `from_addr`) - CPU adresy v okamžiku zápisu, nebo
offsety v `space`; `limit` (1-5000, výchozí 50); `include_unchanged`.
Vrací `{"active", "segment", "total", "truncated", "writers": [{"pc",
"src", "count", "first_seq", "last_seq"}]}`.

Samotné záznamy se čtou přes `emu_trace_read(channel="ramlog")`.

## Video recording tools

Bezeztrátové nahrávání obrazu a zvuku emulovaného počítače (viz
[Nahrávání videa](../video-recording.md)) ovládané AI klientem: start,
hraní hry, markery, retake přes snapshot, stop. Celý postup včetně
exportu do MP4 je v MCP dokumentu `emulator://docs/videorec_workflow`.

Nahrávka standardně používá emulační čas (jeden emulovaný snímek = jeden
snímek videa, 50 snímků/s, na MZ-700 NTSC a MZ-1500 60), takže pauzy mezi voláními tools ani MAX SPEED
se ve videu neprojeví. Režim podle reality (`emu_videorec_timebase`)
nahrává naopak to, co bylo vidět a slyšet v reálném čase. Požadavky (start, pauza, marker, stop) se provedou na
konci nejbližšího emulovaného snímku; stop v pauze emulace se provede
hned. Dostupné ve všech buildech (MZ-800, MZ-700 PAL/NTSC, MZ-1500).

Každá úspěšná odpověď obsahuje stav nahrávání:

| Pole | Význam |
|------|--------|
| `supported` | Nahrávání je k dispozici (vždy `true`). |
| `state` | `idle`, `recording` nebo `paused` (pauza nahrávání). |
| `start_pending` | Start přijat, nahrávání začne na konci nejbližšího snímku. |
| `frames`, `fps`, `duration_s` | Počet nahraných snímků, snímková frekvence, délka v sekundách. |
| `segment`, `segment_open` | Číslo aktuálního segmentu (od 1) a zda je otevřený. |
| `bytes`, `parts` | Velikost a počet AVI souborů běžící nebo poslední nahrávky. |
| `retake_mode` | `discard`, `seam` nebo `off` - co udělá nahrání snapshotu. |
| `path`, `sidecar` | První AVI soubor a soubor `.cuts.json`. |
| `last_error` | Poslední chyba nebo `null`. |
| `last_event` | `null` nebo `{seq, kind, frame, path, text}`; `kind` = `started`, `saved`, `failed`, `retake`, `seam`. |
| `timebase`, `timebase_effective` | Požadovaná a skutečná časová základna (`emulated` / `realtime`); skutečná je `emulated` i při požadované `realtime`, když volba `realtime_speed = emulated_when_fast` a rychlost není 100 %. |
| `rt_activity` | Režim podle reality: `off` (emulační čas), `live` (živý obraz), `frozen` (pauza emulace, zamrzlý obraz), `skipping` (nezapisuje se). |

### `emu_videorec_start` (sensitive - vytvoří / přepíše soubor)

Argumenty:

- `path` (string, volitelný) - cílový `.avi`; existující soubor se
  přepíše. Bez něj se vygeneruje jméno `mz800_YYYYMMDD_HHMMSS.avi`
  ve výstupní složce nahrávek.
- `frames` (int, volitelný, výchozí 0) - automaticky ukončit po tolika
  nahraných snímcích (emulátor běží dál); 0 = bez limitu.

Soubor se vytvoří hned, takže chyba (např. `Cannot create video file:
<cesta>`) se vrátí okamžitě. Snímek, na kterém se start zpracuje, se
nenahraje. Vrací stav a navíc `start_requested` a `stop_after_frames`.
Chyba `Video recording is already running`, pokud nahrávání běží.

### `emu_videorec_stop`

Argumenty: `wait` (bool, výchozí `true`), `timeout_s` (výchozí 30).
S `wait` tool počká, až jsou soubory nahrávky hotové, a vrátí `saved`
(bool) a `recorded_frames`. Stop ještě nezpracovaného startu ho zruší
a soubor smaže (`start_cancelled: true`). Bez nahrávání: `Video recording
is not running`.

### `emu_videorec_pause`

Argument `paused` (bool, volitelný): `true` = pauza nahrávání, `false` =
pokračovat, bez argumentu = přepnout. Emulace běží dál; pokračování
začne nový segment (v exportu střih s přechodem). Vrací stav a navíc
`pause_requested` a `paused_target`.

### `emu_videorec_marker`

Argument `label` (string, volitelný; výchozí `Marker at frame N`). Marker
dostane index příštího nahraného snímku a při exportu z něj vznikne
kapitola. Markery v bodě snapshotu použitého pro retake a za ním se
zahodí spolu se zahozenou částí nahrávky.

### `emu_videorec_status`

Bez argumentů. Vrací stav popsaný výše.

### `emu_videorec_timebase`

Argument `timebase` (string, povinný): `emulated` nebo `realtime`.
Platí pro běžící nahrávku i pro příští start (INI `[VIDEOREC] timebase`).
Mění tedy trvalé uživatelské nastavení - stejně jako přepnutí v GUI
(`Alt + U`, okno ovládání nahrávání, dialog nastavení): při ukončení
emulátoru se uloží do INI (pokud neběží s `--no-save-ini`) a platí
i pro uživatele GUI po restartu. Agent, který přepnul do `realtime` na
sdílené instanci, by měl na konci vrátit `emulated`.
Do režimu podle reality se nahrávka přepne do jedné periody snímku (20 ms, při 60 snímcích/s 16,7 ms), zpět do emulačního
času na konci nejbližšího emulovaného snímku; každé přepnutí začne nový
segment. Podle reality se 50x (na MZ-700 NTSC a MZ-1500 60x) za sekundu reálného času zapíše to, co bylo
na obrazovce, se zvukem, který šel do reproduktoru (turbo je zrychlené,
pauza podle `realtime_pause`). Bez zvukového zařízení (`--headless`,
`--mcp-pipe`, nebo když se v okně nepodaří otevřít zvukové zařízení) se
zvuk vyrobí stejnou cestou, jen se nepřehraje. Vrací
stav a navíc `timebase_requested`; neplatná hodnota je chyba parametrů.

## Nástroje záznamu a přehrání vstupů

Vstupy jednoho běhu se jednou nahrají a pak přesně přehrají - v témže
nebo novém procesu, při libovolné rychlosti - a chybu jde opakovat
s jinými breakpointy, trace nebo záznamem zápisů do paměti, případně
ověřit běh v CI. Celý návod je v [../replay.md](../replay.md)
a v dokumentu MCP `emulator://docs/replay`.

Soubor záznamu (`.mzr`) obsahuje kompletní startovní snapshot (vždy
s RAMdiskem), obsah vložených disků a pásky (dohromady nejvýš 64 MB,
větší obrazy jen jako SHA-256), každou změnu klávesnicové matice a stavu
joysticku na hranici snímku (joystick hostitele se čte jednou za snímek),
resety, autotype, ovládání kazety, zápisy debuggeru a každých N snímků
SHA-256 částí `cpu` (registry a skrytý stav Z80), `ram`, `memext`,
`vram`, `pcg` a `periph` (CTC, PIO 8255, Z80 PIO, PSG, GDG, řadič VRAM,
řadiče disket a Quick Disku, připojená karta GIDE) spolu s emulovaným
časem. Přehrávání
pracuje nad kopiemi médií, hashe porovnává a zastaví se na prvním
snímku, který se liší.

### `emu_replay_record_start` (sensitive - vytvoří / přepíše soubor)

Argumenty: `path` (string, povinný), `hash_interval` (int 1..100000,
výchozí 50 snímků), `description` (string, volitelný),
`checkpoint_interval` (int 0..100000 snímků, 0 = bez checkpointů,
výchozí ze sekce `[REPLAY]` INI: 50), `checkpoint_count` (int 1..1000,
výchozí z INI: 60), `checkpoint_budget_mb` (int 1..4096, výchozí z INI:
64). Když emulace běží, pozastaví se na nejbližší hranici
snímku, záznam začne a emulace běží dál; v pauze zůstane v pauze.

Každých `checkpoint_interval` snímků vznikne checkpoint (stav stroje
v paměti; nezměněné části paměti sdílí s předchozím). Nad
`checkpoint_count` kusů nebo `checkpoint_budget_mb` se starší ředí
(16 nejnovějších zůstává po jednom intervalu, první zůstává); viz
`emu_replay_rewind`.

Během záznamu se klávesnice z GUI převezme na nejbližší hranici snímku.
Zápisy debuggeru (`emu_mem_write`, `emu_mem_write_force`, zápis do
regionu, `emu_set_register`, příznaky CPU, `emu_io_write`,
`emu_irq_inject`, `emu_nmi_inject`), vložení kláves do fronty karty
Unicard (`emu_unicard_rkey`) a vstupní nástroje se zaznamenají za
běhu (převzaté na hranici snímku) a v pauze **na** hranici snímku (po
`emu_run(frames=N)` nebo `deadline`, nebo po pauze poslané za běhu). V
pauze **mezi** hranicemi snímků (po kroku nebo breakpointu) se odmítnou
s vysvětlením. Ovládání kazety (`emu_cmt_play`, `emu_cmt_play_paused`,
`emu_cmt_stop`, `emu_cmt_pause`, `emu_cmt_eject`, `emu_cmt_tape_seek`,
`emu_cmt_tape_step`, `emu_cmt_record`, `emu_cmt_new_tape`) se zaznamená
stejně. Nástroje, které stroj mění tak, že to záznam nezopakuje, se
odmítnou: načtení snapshotu, média, vložení pásky (`emu_cmt_open`),
uložení pásky (`emu_cmt_save`; přehrání nikdy nezapisuje soubory
uživatele - při přehrávání se odmítne i `emu_cmt_save` a
`emu_cmt_record` s cestou, `emu_cmt_record` bez cesty a
`emu_cmt_export_block` jsou povolené), rychlost, pulzy, polarita a boost
pásky, CMT hack (`emu_cmt_hack_set` a `emu_cmt_load_directly`; při
přehrávání také selžou), rychlost bloku, úpravy pásky
(`emu_cmt_tape_delete_blocks`, `emu_cmt_tape_move_block`,
`emu_cmt_tape_import`, `emu_cmt_tape_analyze` s `apply` "add" nebo
"replace", `emu_cmt_tape_info` se `set`, `emu_cmt_tape_convert_block`;
při přehrávání také selžou; `emu_cmt_export_tape`,
`emu_cmt_tape_analyze` bez uplatnění, čtení `emu_cmt_tape_info` a
`emu_cmt_tape_check` jsou povolené), nastavení, platforma, periferie,
mapa paměti, `emu_io_read` (vedlejší efekty), `emu_freeze_add`. Start se
odmítne při běžícím autotype, aktivních Freeze Bytes nebo nahrávající
kazetě. Zapisující akce breakpointů (`poke`, `set`) se nezaznamenají:
manifest dostane varování.

Vrací stav (viz `emu_replay_status`). Člen `warning` navíc znamená, že
záznam nese zapisovatelný disk IDE8 jen jako hash: k přehrání je potřeba
obraz přesně ve stavu ze startu, soubor je proto nutné zkopírovat dřív, než
do něj program zapíše.

### `emu_replay_record_stop`

Ukončí záznam a zapíše soubor. Na hranici snímku končí záznam hashem
konečného stavu; v pauze mezi hranicemi končí na poslední hranici. Vrací
stav s `outcome: "recorded"` a `outcome_message` (snímky, události,
soubor), nebo chybu (`no recording is running`, chyba zápisu).

### `emu_replay_play` (sensitive - nahradí stav emulátoru)

Argumenty: `path` (string, povinný), `pause_after_load` (bool, výchozí
false), `checkpoint_interval`, `checkpoint_count` a `checkpoint_budget_mb`
(jako u `emu_replay_record_start`; checkpointy přehrávání zrychlí seek
zpět a krok zpět).
Načte startovní snapshot a přehraje zaznamenané vstupy;
`pause_after_load: true` po načtení zůstane v pauze (nastavit
breakpointy, pak `emu_resume`). Živý vstup (klávesnice GUI, virtuální
klávesnice, klávesy z MCP) se ignoruje. Konec pozastaví emulaci
s důvodem `replay_end` (`outcome: "ended"`), první rozdílný hash
s důvodem `replay_desync` (`outcome: "desync"`, `outcome_frame`,
`desync_parts`: `cpu`, `ram`, `memext`, `vram`, `pcg`, `periph`,
`time`). Zápis do stroje během přehrávání (zápis debuggeru, akce
breakpointu `poke` / `set`, Freeze Bytes, reset, načtení snapshotu,
ovládání kazety) přehrávání označí jako `deviated`: pokračuje, ale hashe
se dál neověřují. Uložená média se nasadí z kopií (původní soubory
a INI se nemění, po konci se vrátí média podle INI). Chyby: nečitelný
soubor, jiná platforma nebo TV norma, záznam s událostmi debuggeru
v buildu bez debuggeru, port joysticku připojený jen v jednom z nich,
jinak nastavený CMT hack, neuložený obraz, který se liší od vloženého.

### `emu_replay_play_stop`

Ukončí běžící přehrávání (`outcome: "stopped"`). Chyba: `no playback is
running`.

### `emu_replay_rewind` (sensitive - nahradí stav emulátoru)

Argument: `frames` (int >= 0, výchozí 0). 0 = o jeden checkpoint zpět
(nejnovější před aktuálním snímkem; další volání jde dál), N = nejnovější
checkpoint aspoň o N snímků zpět. Při záznamu se stroj vrátí na
checkpoint, vstupy a hashe po něm se zahodí, `rerecord_count` se zvýší
o jedna a záznam pokračuje odtud; emulace zůstane stát na hranici snímku
checkpointu. Při přehrávání jde o seek zpět na ten checkpoint (viz
`emu_replay_seek`; když dohrávání běží, odpověď nese jeho `run_seq`).

Checkpointy nenesou obsah médií. Checkpoint, po kterém se zapsalo na
disk (FDC, Quick Disk, IDE8, GIDE), začalo nahrávání na kazetu s cestou souboru
nebo se páska vysunula, použít nejde: při záznamu se rewind odmítne, při
přehrávání začne přehrávání znovu od začátku. Nahrávání na kazetu bez
cesty návrat vrátí (připojené bloky zmizí; checkpoint bez pásky pásku
vzniklou nahráváním vysune). Při běžícím autotype ani při nahrávání na
kazetu s více než 1 MB hran checkpoint nevznikne. Chyby: `checkpoints are off`, `no checkpoint at or
before frame N (the oldest kept is frame M)`, `a disk or the tape was
written or ejected after frame N; rewinding past a media change is not
possible`, `nothing is recording or playing`. Vrací stav.

### `emu_replay_seek` (sensitive - nahradí stav emulátoru)

Argument: `frame` (int >= 0, povinný; za koncem se omezí na konec).
Dopředu: přehrávání pokračuje v MAX SPEED a zastaví na hranici snímku
`frame` s důvodem pauzy `replay_seek` (událost `paused`,
`emu_wait_stop`); rychlost před seekem se vrátí. Zpět: načte se
nejnovější použitelný checkpoint do `frame` (jinak přehrávání začne
znovu od začátku s čistými kopiemi médií) a zbytek se dohraje v MAX
SPEED. Hashe se ověřují celou dobu; breakpointy zůstávají aktivní a mohou
seek zastavit dřív. Odpověď přijde hned po spuštění: `seeking: true` =
dohrávání na `seek_target` běží, `false` = emulace už stojí na snímku.
Když dohrávání běží, odpověď nese i `run_seq`; čekejte přes
`emu_wait_stop(run_seq=...)`, bez něj může volání vrátit předchozí
zastavení ještě před rozběhem seeku. Chyba: `seek works only during
playback`. Vrací stav.

### `emu_replay_goto` (sensitive - nahradí stav emulátoru)

Stav stroje v libovolném okamžiku přehrávaného záznamu. Přehrávání skočí
na nejbližší použitelný checkpoint (nebo začne od začátku), dohraje
v MAX SPEED a emulátor se sám zastaví na začátku první instrukce s časem
>= cíl (důvod pauzy `replay_goto`); pak nástroj přečte stav jako
`emu_state_observe`. Cíl dopředu v aktuálním snímku se dojede bez seeku.
Jen při přehrávání. Postup s recepty: `emulator://docs/replay`.

Cíl (právě jeden):

- `t` (int) - čas v taktech GDG,
- `frame` + `frame_ticks` (int) - absolutní snímek a takt ve snímku
  (`time.frame`, `time.frame_ticks` ze `emu_state_observe`),
- `trace` (object) - `{"seq": N, "at": "before" | "after", "channel":
  "cputrack"}`: stav před (výchozí) nebo po záznamu aktuálního segmentu
  cputrack bez filtru PC.

Další argumenty: `observe` (parametry `emu_state_observe` pro dosažený
stav, výchozí jen registry a čas), `breakpoints` (`suppress` výchozí =
uživatelské breakpointy goto nezastaví ani nespustí akce; `keep` =
platí), `checkpoint` (bool, uložit checkpoint na hranici snímku, odkud
dojetí začíná; novější zůstanou), `timeout_ms` (0..25000, výchozí
20000; 0 nebo vypršení = `done: false`, pak `emu_wait_stop` a
`emu_state_observe`).

Přijetí přerušení není bod zastavení: cíl těsně před ním vrátí stav po
přijetí (`after_int_ack: true` u `trace`). Nad trace s registry porovná
`trace_check` registry ze záznamu s dosaženým stavem.

Odpověď: `{"done", "reached", "stopped_by", "target_t", "t", "exact",
"after_int_ack", "seek_from": "checkpoint" | "restart" | "none",
"seek_from_frame", "checkpoint_saved", "replay_frame", "run_seq",
"observe": {...}, "trace_check": {"match", "mismatch"}}`. Chyby: mimo
přehrávání a historii kroku zpět (`goto works only during playback or on the step-back history`), čas před startem nebo za
koncem záznamu, záznam mimo aktuální segment trace, segment bez času
(filtr PC). Na historii kroku zpět (bez přehrávání) jen `t` v rozsahu
`begin_t` až `end_t` z `emu_history_info`; postup v
`emulator://docs/time_travel`.

### `emu_step_back` (sensitive - nahradí stav emulátoru)

Krok zpět při ladění (historie na pozadí) nebo při přehrávání záznamu:
vrátí posledních `count` kroků
(1..1000000, výchozí 1). Krok je to, co udělá `emu_step_into` (jedna
instrukce, jedna iterace blokové instrukce, 4 T v HALT, s přerušením
přijatým hned za ní); N kroků vpřed a N zpět skončí ve stejném stavu.
Emulátor načte nejbližší checkpoint před cílem a dojede na cíl v MAX SPEED
s potlačenými uživatelskými breakpointy (důvod pauzy `step_back`). Jen
v pauze. `mode`: `into` (výchozí), `over` (zrcadlo `emu_step_over`: za
návratem na volání, za DJNZ nebo blokovou instrukcí na první provedení
řady, jinak krok zpět) nebo `out` (na volání aktuální rutiny); `over`
a `out` hledají v historii nejvýš `max_frames` snímků (výchozí 500), pak
`fallback_step` (over) nebo `tt_timeout` (out, stroj zůstane). Příznaky
navíc `over_call`, `skipped_interrupt`, `series`, `plain_step`,
`fallback_step`; `cost` navíc `passes` a `frames_scanned`. `timeout_ms` (1..20000, výchozí 5000):
když přistání nepřijde včas, `done: false`, pak `emu_wait_stop`.

Odpověď: `stop_reason` (`step_back`, `history_begin` = začátek historie
nebo žádná historie, `interrupted`, `diverged`), `history_reason`
(`disabled`, `freeze`, `plotter`, `waiting`, `mzr`, `no_history`,
`deviated`, `start`), `moved`, `steps_done`, `flags`
(`int_ack`), `cost` (`replayed_steps`, `elapsed_ms`, `short_checkpoint` =
cestou vznikl krátký checkpoint u cíle, další kroky zpět jsou rychlé),
`position` (`step`, `t`, `frame`, `frame_ticks`),
`pc`, `history`. Postupy: `emulator://docs/time_travel`.

### `emu_run_back_to`

Zpětný Run to Cursor: přistane na poslední hranici s PC == `addr` před
aktuálním bodem (historie na pozadí nebo přehrávaný záznam). `addr`
(povinný), `max_frames` (mez hledání ve snímcích osy, 1..100000, výchozí
500), `timeout_ms`. Když adresu do meze nenajde, stroj zůstane
(`tt_timeout`, na začátku historie `history_begin`). Odpověď jako
`emu_step_back` (`mode` `to_addr`).

### `emu_reverse_continue`

Běh zpět k poslednímu zásahu povoleného breakpointu před aktuálním bodem
(historie na pozadí nebo přehrávaný záznam). Breakpointy se vyhodnocují
tiše (bez akcí, beze změny `hits`, `skip_count`, `hit_count`, hran
a proměnných; `skip_count` a `hit_count` se neuplatňují; HW_EVENT a IRQ_SIG
se ignorují), zásah ve výchozím bodě se nepočítá. `max_frames` (výchozí
3000), `timeout_ms`. Odpověď jako `emu_step_back` (`mode` `reverse`)
a navíc `reverse`, `found`, `hit` (`bp_id`, `type`, `addr`, `pc`,
`value_before`, `value_after`, `step`, `t`, `frame`), `complete`,
`searched`; `stop_reason` `breakpoint`, bez zásahu `tt_timeout` (stroj
zůstane) nebo `history_begin` (stroj na začátku osy).

### `emu_last_write`

Kdo a kdy naposledy zapsal do `addr` .. `addr + len - 1` (zápisy CPU podle
CPU adresy). Bez `seek` stav stroje nemění: odpověď z ramlogu (`source`
`ramlog`, když běží, nic neodmítl a filtr pokrývá rozsah), jinak průchod
historií s návratem (`source` `scan`). `only_changes`, `before_step`,
`seek` (přistát před zapisující instrukcí), `source` (`auto`, `scan`),
`max_frames` (výchozí 3000), `timeout_ms`. Odpověď `found`, `hit`
(`addr`, `pc`, `value_before`, `value_after`, `step` jen průchodem, `t`,
`frame`), `source`, `complete`, `searched` a pole `emu_step_back`.

### `emu_history_bookmark`

Záložky poloh na ose historie: `action` `set` (pojmenuje aktuální
polohu, stejné jméno přepíše starou), `list`, `delete`, `goto` (přistane
na kroku záložky i dopředu v minulosti a přes měkké hranice; odpověď jako
`emu_step_back`, `mode` `goto`); `name` 1 až 31 znaků. Záložka drží jen
krok a osu: řez, který osu zahodí, ji zneplatní (`valid` false). Odpověď
`bookmarks` (`name`, `step`, `t`, `valid`), `back_depth`.

### `emu_history_back`

Návrat na polohu před posledním příkazem, který stroj pohnul v čase
(krok zpět, zpětné hledání, `emu_reverse_continue`, `emu_last_write`
se `seek`, `goto` záložky; zásobník nejvýš 32 poloh, neplatné se
přeskočí). Odpověď jako `emu_step_back` (`mode` `back`); prázdný
zásobník `stop_reason` `no_previous`.

### `emu_history_info`

Kde je stroj v historii, kterou používá `emu_step_back`: `position`
(číslo kroku `step`, čas `t`, `frame`, `frame_ticks`), `pc`, `history`
(`source` `mzr_play`, `history` nebo `none`, `available`, `reason`,
`begin_step`, `begin_t`, `frame`, `end_frame`, `checkpoints`, `busy`; pro
historii na pozadí `setting`, `mcp_enabled`, `active`, `past`, `at_end`,
`begin_reason` = proč začala (`start` nebo důvod řezu), `end_step`,
`end_t`, `end_frame_history`, `off_reason`, `interval`, `bytes`,
`budget_bytes`, `short`, `events`, `cuts`, `crossings`, `axis_index`,
`axes` = řetěz os rozdělený zápisy v pauze, každá s `begin_step`,
`end_step`, `begin_reason`, `boundary_after`, `current`). Řezy, měkké
hranice a poloha v minulosti: `emulator://docs/time_travel`.

### `emu_history_config`

Historie kroku zpět na pozadí: `enabled` (true = běží i bez aktivního
debuggeru pro tohoto klienta MCP, false = jen podle INI `[REPLAY]
history`), `budget_mb` (1..4096), `interval` (1..100000 snímků),
`truncate_here` (true = v minulosti převzít řízení: historie za tímto
bodem se zahodí a pokračuje se živě; jen v pauze). Odpověď jako
`emu_history_info`, chyba nic nezmění.

Příkazy, které mění stav stroje, se v minulosti historie (po kroku zpět)
odmítnou, pokud nenesou `on_history_change: "truncate"` (nástroje
s `expected_state_rev` mají tento parametr také); s ním se provedou
a historie za tímto bodem se zahodí.

### `emu_replay_status`

Bez argumentů. Vrací `{"mode": "off" | "recording" | "playing",
"frame", "frames" (délka při přehrávání), "events", "hashes",
"hash_interval", "warnings", "deviated", "deviation", "path", "outcome":
"none" | "recorded" | "ended" | "desync" | "stopped" | "error",
"outcome_frame", "outcome_message", "desync_parts": [...],
"rerecord_count", "seeking", "seek_target", "goto_active",
"goto_target_t", "checkpoints": {"interval", "capacity", "count",
"short", "first_frame", "last_frame", "bytes", "budget_bytes"}}`.
`bytes` je paměť všech checkpointů (sdílené části jednou),
`budget_bytes` její strop (0 = bez stropu), `short` počet krátkých
checkpointů kroku zpět (uprostřed snímku, seek a rewind je nepoužívají). Členy
`outcome*` popisují poslední skončený záznam nebo přehrávání;
`first_frame` a `last_frame` jsou jen při `count` > 0.

## Nástroje screenshotu

PNG obrázky obrazovky emulátoru zapsané přímo do souboru na počítači se
serverem (v odpovědi není velký base64 obsah). Postup s recepty je
v MCP dokumentu `emulator://docs/screenshot_workflow`; parametry popisuje
i [headless-mode.md](headless-mode.md).

### `emu_frame_hash`

SHA-256 obrazu a video paměti bez jejich přenosu. Bez argumentů.
`image_sha256` je hash obrazu ze stejného zdroje jako screenshot: index
palety každého bodu po řádcích (`width` x `height` bajtů, INDEX8 & 0Fh),
za nimi 16 barev palety po bajtech R, G, B. `vram_sha256` je hash video
paměti (MZ-800: všechny čtyři plány; MZ-700 / MZ-1500: znaková
a atributová VRAM). Obraz závisí i na registrech GDG (paleta, režim,
border), hash VRAM ne. V pauze uprostřed snímku je část obrazu ještě
z minulého snímku - odpověď nese pozici paprsku (`beam`: `frame`,
`scanline`, `column`) a `paused`. Resources screenshotu
(`emulator://frame/screenshot.raw`, `emulator://frame/screenshot`)
vracejí stejný `image_sha256` (u PNG pro celý framebuffer bez ohledu na
oblast a měřítko). Vrací `{"available", "image_sha256", "vram_sha256",
"source_screen_id", "image_source", "width", "height", "beam",
"paused"}`.

### `emu_screenshot_save_to_file` (citlivý - vytvoří / přepíše soubor)

Argumenty:

- `path` (string, povinný) - PNG soubor k zápisu.
- `format` (string, výchozí `png`) - podporované je jen `png`.
- `area` (string, výchozí `full`) - `full` = celý obraz s borderem,
  `canvas` = jen obraz bez borderu.
- `scale` (string, výchozí `framebuffer`) - `framebuffer` = pixely
  framebufferu 1:1 (MZ-800 celý obraz 928x288); `native` = jeden pixel
  obrázku na bod počítače (MZ-800 obraz 320x200, v režimech 640 bodů
  640x200); `"1"` až `"4"` = poměr stran okna emulátoru, `"2"` = okno na
  100 % (MZ-800 celý obraz 928x576).
- `crop` (objekt, volitelný) - `{"x", "y", "width", "height"}` ve
  výstupních pixelech, jen s `framebuffer` nebo `native`.

Vrací `{available, path, format, width, height, byte_size, area, scale}`
(+ `hires` u `native`), před prvním vykresleným snímkem `{available:
false, reason}`. Neplatná `area`, `scale` nebo `crop` (i ořez mimo obraz)
je chyba parametrů a soubor se nezapíše.

### `emu_screenshot_series_start` (citlivý - vytváří soubory)

Ukládá PNG každého emulovaného snímku, který se liší od posledního
uloženého - pro hledání chyb v animacích. Argumenty (všechny volitelné):
`dir` (složka série; prázdný = nová složka
`<platforma>_frames_RRRRMMDD_HHMMSS` ve výstupní složce screenshotů),
`area`, `scale` (výchozí `native`), `crop` - jako výše, počítají se jen
změny uvnitř nich; `only_changed` (výchozí `true`; `false` = každý
snímek), `frames` (stop po N emulovaných snímcích, 0 = do stop),
`max_files` (pojistka, 0 = 10000).

Snímky se berou v emulovaném čase na konci každého snímku - ani při MAX
SPEED se žádný nevynechá; když zápis nestíhá, emulace počká. V pauze
emulace se nic nesnímá. Soubory `frame_NNNNNNN.png` (NNNNNNN = emulovaný
snímek od startu, mezery = nezměněné snímky) a `index.csv`
(`frame,file,gdg_screen`). Vrací stav série a navíc `area`, `scale`,
`only_changed`. Chyby: série už běží, neplatné parametry, složku nelze
vytvořit.

### `emu_screenshot_series_stop`

Argument `wait` (bool, výchozí `true`): počkat (nejvýš 30 s), až se
zapíšou všechny snímky ve frontě. Vrací stav série. Bez série:
`No frame series is running`.

### `emu_screenshot_series_status`

Bez argumentů. Vrací `active` (snímá), `writing` (soubory se ještě
zapisují), `frames_seen`, `files`, `unchanged`, `dir`, `stop_reason`
(`Stopped`, `Frame count reached`, `File limit reached`, `Error`, za běhu
prázdný) a `last_error`.

## Profiler tools

CPU profiler agreguje per-function statistiky (calls, exclusive
a inclusive Z80 cykly, min/max/avg). Stavěn nad Callstack listener
API - každý CALL / RST / IRQ / NMI vstup zaregistruje sample,
RET / RETI / RETN ukončí měření a započítá inclusive + exclusive
cycles.

**Hot-path overhead:** aktivní profiler přidává měřitelnou režii
v CPU smyčce. Pro production benchmarky doporučeno startovat
těsně před měřením a hned zase stopnout. Klient by neměl nechávat
profiler trvale zapnutý.

Profiler stavovou ownership:

- `emu_profiler_start` rozsvítí i Callstack subsystém pokud byl off.
- `emu_profiler_stop` vrátí Callstack do předchozího stavu (= jen
  pokud ho profiler sám aktivoval).
- `emu_profiler_reset` zachovává recording status - jen vynuluje
  agregátor.

### `emu_profiler_start`

Aktivuje profiler. Bez argumentů. Vrací `{"active": true}`.

### `emu_profiler_stop`

Vypne profiler. Data v agregátoru zůstávají - klient může pak volat
`emu_profiler_get` nebo `emu_profiler_export` před resetem. Vrací
`{"active": false}`.

### `emu_profiler_reset`

Vynuluje hash mapu entries, globální countery i baseline cycles
counter. Recording status se nemění. Vrací `{"reset": true}`.

### `emu_profiler_export`

Exportuje agregátor do souboru. Argumenty:

- `path` (string, povinný) - cílová filesystem cesta.
- `format` (string, optional, default "csv") - "csv" nebo "json".

Format detaily:

- CSV: UTF-8, LF line endings, locale-safe. Header `addr,kind,calls,
  excl_cycles,incl_cycles,min_cycles,max_cycles,avg_cycles`.
- JSON: `{"stats": {...}, "entries": [...]}` - globální stats +
  pole per-function records.

`min_cycles=0` značí entry bez matched exitu (= UI semantika).

Vrací `{"path": "...", "format": "csv"|"json", "entry_count": N}`.

### `emu_profiler_get`

Vrátí aktuální agregát jako inline JSON (bez file I/O). Argument:

- `limit` (int, optional, 1..1000, default 50) - max počet entries
  v response. `entry_count` v response je vždy total počet, nezávisle
  na limitu.

Response:

```json
{
  "active": bool, "entry_count": int, "limit": int,
  "total_cycles_64": int, "total_calls": int, "irq_entries": int,
  "unmatched_returns": int, "max_depth_reached": int,
  "overflow_count": int,
  "entries": [
    {"addr": int, "kind": "call"|"rst"|"irq_im0"|"irq_im1"|
                          "irq_im2"|"nmi"|"synthetic",
     "calls": int, "excl_cycles": int, "incl_cycles": int,
     "min_cycles": int, "max_cycles": int, "avg_cycles": int},
    ...
  ]
}
```

Pole `entries` je v pořadí hash-map iterace (= bez sortování).
Klient si sortuje podle vlastní metriky (typicky `excl_cycles`
descending).

## Profiler podle PC

Profiler podle PC počítá každou vykonanou instrukci podle její adresy
(logické PC): počet vykonání, T-stavy včetně čekacích stavů a samotné
čekací stavy (přístup do VRAM, zápis do PSG). Na rozdíl od profileru po
funkcích výše nepotřebuje párování CALL/RET, takže vidí i kód, na který
se skáče, obsluhy přerušení a samostatné smyčky - obvykle první krok
při optimalizaci programu.

- Blokové instrukce (LDIR, LDDR, ...) se počítají při každém opakování
  jako jedno vykonání (CPU je načítá znovu).
- Paměťové banky se nerozlišují: kód na stejné adrese v různých bankách
  se sčítá.
- Čas mimo instrukce se vede zvlášť: `halt_idle` (CPU čeká v HALT,
  samotná instrukce HALT se počítá na své adrese) a `other_tstates`
  (hlavně přijetí přerušení). Vždy platí
  `tstates + halt_idle + other_tstates == elapsed_tstates`.
- Režie: jedno volání funkce na instrukci, dokud sběr běží. Se
  zastaveným profilerem se emulace nezpomalí.

Typické použití:

```
emu_profiler_pc_start()          # smaže předchozí data
emu_run(frames=50)               # jedna sekunda MZ-800 (PAL)
emu_profiler_pc_get(limit=20)    # kam čas odešel
emu_profiler_pc_stop()
```

Všech šest nástrojů vrací souhrn `{"active", "instructions", "tstates",
"wait", "halt_idle", "other_tstates", "elapsed_tstates", "unique_pcs"}`
(plus položky uvedené níže).

### `emu_profiler_pc_start`

Spustí sběr. Argument `reset` (bool, výchozí true): nejdřív smazat
předchozí data; false pokračuje v přičítání.

### `emu_profiler_pc_stop`

Zastaví sběr; data zůstanou pro `emu_profiler_pc_get`
a `emu_profiler_pc_export`.

### `emu_profiler_pc_reset`

Smaže data. Zda profiler běží, se nemění.

### `emu_profiler_pc_get`

Nejvytíženější adresy inline. Argumenty (všechny volitelné):

- `sort` - `tstates` (výchozí), `count`, `wait` nebo `addr`,
- `limit` - počet řádků, 1..1000 (výchozí 50),
- `from_addr`, `to_addr` - rozsah adres včetně (výchozí 0..65535).

Přidá `sort`, `total_rows` (vykonané adresy v rozsahu, může být víc než
`limit`) a `rows`:

```json
{"pc": 33667, "count": 109893, "tstates": 2307503, "wait": 0,
 "tstates_pct": 64.79, "avg_tstates": 21.0,
 "symbol": "fill_loop", "sym_offset": 3}
```

`tstates_pct` je podíl na T-stavech všech instrukcí. `symbol` je
nejbližší načtený symbol na adrese `pc` nebo pod ní (pohled CPU, jako
`emu_symbol_lookup`), `""` když žádný není.

### `emu_profiler_pc_export`

Zapíše všechny vykonané adresy do CSV. Argumenty: `path` (povinný,
přepíše se; složka musí existovat) a `sort` (výchozí `addr`). CSV:
UTF-8, konce řádků LF, desetinná tečka bez ohledu na locale; hlavička
`pc,count,tstates,wait,tstates_pct`, `pc` jako 4 hex číslice. Přidá
`path` a `rows`.

### `emu_profiler_pc_bitmap`

Vykonané adresy jako bitmapa 8 KiB - pokrytí kódu, které se dá číst
často (třeba po každém kroku automatického průchodu) bez přenosu řádků.
Bez argumentů. Přidá `format` (`pc-bitset-lsb0`), `map_bytes` (8192)
a `bitmap_base64`.

Bit `adresa & 7` (bit 0 = nejnižší) bajtu `adresa >> 3` je 1, když na
adrese začala aspoň jedna vykonaná instrukce. Jsou to tytéž adresy jako
řádky `emu_profiler_pc_get` a `emu_profiler_pc_export`, počet
nastavených bitů je `unique_pcs`. Operandy bit nedostanou, nečinný HALT
nic nepřidá, bloková instrukce označí svůj začátek; banky ani verze
samomodifikovaného kódu na stejné adrese se nerozlišují. Funguje za
běhu sběru i po `emu_profiler_pc_stop`, emulaci nepozastaví ani
neposune.

## Pokrytí kódu

Pokrytí kódu odpovídá, které instrukce se vykonaly, kterým směrem šla
každá podmíněná instrukce (`JR` / `JP` / `CALL` / `RET` s podmínkou,
`DJNZ`, `LDIR` / `CPIR` / `INIR` / `OTIR` a sestupné varianty) a na
úrovni `detail` i která verze kódu se kde vykonala. Výsledek podmínky se
odvozuje ze stavu CPU po kroku (příznaky, B, PC zpět na opakující se
blokové instrukci), takže `JR Z,$+2` se započte správně, i když oba
výsledky skončí na stejné adrese.

- `branch` - podle logického PC: vykonané adresy, podmíněné instrukce
  a jejich výsledky, první instrukce obsluhy přerušení. Naměřená cena v MAX SPEED: asi +16 až +29 % času emulace.
- `detail` - navíc jedna jednotka na (fyzickou buňku prvního bajtu, PC,
  verzi kódu) s čítači `exec`, `taken`, `not_taken`, posledním operandem
  a posledním následujícím PC. Stejné PC v RAM a v ROM nebo v jiné bance
  MemExt je jiná jednotka; samomodifikovaný operand zůstává jednou
  jednotkou s příznakem `operand_varied` (klíč `opcode`), s klíčem
  `full_bytes` je každá hodnota operandu samostatná jednotka. Bajty se
  berou tak, jak je CPU načetlo, což potřebuje pomalejší cestu přístupu
  do paměti. Naměřená cena: asi +35 až +95 % času emulace.
- Nečinný HALT se nepočítá; reset, načtení snapshotu a skok
  v přehrávání záznamu data ponechají a zvýší `discontinuities`.
- Stejný sběr jde spustit z příkazové řádky (`--coverage`,
  `--coverage-save-on-exit`, viz [Headless režim](headless-mode.md)),
  ze sekce INI `[COVERAGE]` a z akce breakpointu (`coverage_start`,
  `coverage_stop`, `coverage_mark`).

Postup pro AI klienty: `emulator://docs/coverage`. V GUI: záložka
Coverage v okně CPU Profiler a značky v oknech Disassembly, viz
[Pokrytí kódu](../debugger/code-coverage.md); lcov přes
`docs/tools/coverage_to_lcov.py`.

Typické použití:

```
emu_coverage_start(level="branch", reset=true)
emu_run(frames=500)
emu_coverage_read(filter={"state": "partial"})   # větve, které šly jen jedním směrem
emu_coverage_stop()
```

Všechny nástroje vracejí stav `{"active", "has_data", "level", "key",
"reset_on_discontinuity", "complete", "units", "capacity", "dropped",
"fetch_fallback", "saturated", "discontinuities", "host_state_edits",
"epoch", "generation", "instructions", "halt_idle", "branches":
{"decisions", "both", "taken_only", "not_taken_only"}}` (plus položky
níže). `complete` je false, když se jednotka nevešla (`dropped`), bajt
nebyl v záznamu načtení instrukce (`fetch_fallback`) nebo čítač
saturoval.

### `emu_coverage_start`

Argumenty (všechny volitelné): `level` (`branch` výchozí, `detail`),
`key` (`opcode` výchozí, `full_bytes`; jen detail), `capacity` (jednotky
detail, 1..1048576, výchozí 65536, každá 32 bajtů), `reset` (výchozí
false: pokračovat do dat se stejným nastavením), `reset_on_discontinuity`
(výchozí false).

### `emu_coverage_stop`, `emu_coverage_reset`, `emu_coverage_status`

Zastaví sběr (data zůstanou čitelná) / smaže data (nová `generation`,
sběr pokračuje, pokud běžel) / jen stav.

### `emu_coverage_mark`

Začne novou epochu; stav nese její číslo v `epoch`. Každá adresa
a jednotka si pamatuje epochu, ve které se poprvé vykonala.

### `emu_coverage_read`

Stránka řádků seřazených podle PC. Řádky jsou pole v pořadí `columns`.

- řádky `branch` (vykonané adresy): `pc`, `state`, `int_entry`,
  `first_epoch`.
- řádky `detail` (jednotky): `pc`, `space` (`ram`, `memext`, `rom`,
  `vram`, `pcg`, `bus` = bez fyzické buňky, offset je CPU adresa),
  `offset`, `key` (bajty opkódu hexadecimálně), `len`, `exec`, `taken`,
  `not_taken`, `state`, `operand` (null bez operandu), `next_pc`,
  `first_epoch`, `flags`.
- `state`: `none` (nepodmíněná), `unobserved`, `taken_only`,
  `not_taken_only`, `both`.

Argumenty: `cursor` (`next_cursor` předchozí stránky), `columns`,
`filter` (`pc_from`, `pc_to`, `space`, `state` - jedno jméno nebo
seznam, i `partial` a `decision` -, `new_since_epoch`, `flags`), `limit`
(1..5000, výchozí 500), `max_chars` (1000..45000, výchozí 20000). Přidá
`columns`, `rows`, `returned`, `page_full`, `end_of_data`
a `next_cursor`. Po `emu_coverage_reset` nebo novém startu skončí starší
kurzor chybou `segment_replaced:`.

### `emu_coverage_export`

Všechny řádky do souboru. Argumenty: `path` (povinný, přepíše se; složka
musí existovat) a `format` (`json` výchozí, `csv`). JSON: `{"format":
"mz800emu-coverage/1", "status", "columns", "rows": [{...}]}`; CSV:
hlavička se jmény sloupců, příznaky oddělené `|`. Přidá `path`, `format`
a `rows`.

## Zachycení zvuku

Zachycení zvuku zapisuje do složky, co dělá zvukový hardware, v emulovaném
čase - pro hledání chyb zvuku v programu i v emulátoru. Stejné zachycení je
i v GUI (Tools -> Audio Capture, `Alt + Q`) a v příkazové řádce
(`--audio-capture`), viz [`../audio-capture.md`](../audio-capture.md).

| Soubor | Obsah |
|---|---|
| `events.csv` | `ticks,time_us,frame,channel,level` - každá změna výstupní úrovně zvukového kanálu (0-15; 16-30 = úroveň 0,49 stupně `level - 15` u tónu PSG s děličem 1; 31 = úroveň 0,64 stupně 15 u `ctc0` při CTC0 v režimu 3 s děličem 2, v emulátorech MZ-700 0,50) |
| `psg_writes.csv` | `ticks,time_us,frame,psg,byte,channel,reg,value` - každý zápis do PSG s dekódováním |
| `reference.wav` | zvuk vyrenderovaný přesně v emulovaném čase (renderer video záznamu) |
| `sdl.wav` | zvuk ze zvukové výstupní cesty emulátoru - to, co slyší uživatel |
| `capture.json` | platforma, `gdg_clk_hz`, `frames_per_sec` (jmenovitě), `real_clk_hz`, `frames_per_sec_real` (podle krystalu), názvy kanálů, počty, důvod konce, absolutní časy `origin_ticks`, `end_ticks`, `last_event_ticks` a hodiny platformy `clocks` (zapisuje se na konci, viz audio-capture.md) |

- `ticks` jsou takty GDG od začátku zachycení, `time_us` totéž ve
  skutečných mikrosekundách (děleno `real_clk_hz` v capture.json), `frame`
  zvukový snímek (= snímek obrazu, 19,985 ms PAL / 16,688 ms NTSC, 881,36 /
  735,95 vzorku WAV) od začátku.
- Kanály: `ctc0` (reproduktor řízený CTC0 a PIO, úroveň 0 nebo 15; 31 při
  CTC0 v režimu 3 s děličem 2 a PC0 = 1),
  `psg0_0`..`psg0_3` a na MZ-1500 nebo MZ-800 s druhým PSG
  `psg1_0`..`psg1_3`. Kanál 3 každého PSG je šumový. První řádky
  events.csv (ticks 0) jsou úrovně na začátku.
- psg_writes.csv: `psg` je cíl (1 = PSG0, 2 = PSG1, 3 = oba), `byte`
  zapsaná hodnota hexadecimálně. Dekóduje se ze stavu PSG po zápisu (pro
  oba PSG z PSG0): `reg` = `tone_lo` (latch bajt tónu: spodní 4 bity
  děliče, dělič se mění až datovým bajtem), `tone` (celý 10bitový dělič),
  `volume` (útlum 0-15, 15 = vypnuto) nebo `noise` (`(typ << 2) | rychlost`).
- Oba WAV jsou 44100 Hz, 16 bit, stereo. sdl.wav je proti reference.wav
  opožděný: bez zvukového zařízení (headless) přesně o jeden snímek, se
  zařízením podle jeho bufferu. Se zařízením při MAX SPEED výstupní cesta
  snímky vynechává - `sdl_blocks` je pak menší než `frames`.
- Začátek: zachycení začne na konci nejbližšího zvukového snímku, se
  `sdl_wav` až po dalších 6 snímcích, které rozjedou výstupní cestu (jinak
  by její filtry začínaly ze studeného stavu). Úrovně, které se delší dobu
  nezměnily, začnou v obou souborech ztlumené, jako ve výstupní cestě.
- Konec: `emu_audio_capture_stop`, dosažení `frames`, pojistka jedné
  hodiny, reset nebo načtení snapshotu (emulovaný čas skočí zpět), chyba
  zápisu nebo ukončení emulátoru.
- Zachytává se jen za běhu emulace - kombinovat s `emu_run(frames=N)`.

Typické použití:

```
emu_audio_capture_start(dir="C:/tmp/snd", frames=250)   # 5 s PAL
emu_run(frames=260)
emu_audio_capture_status()      # stop_reason "Frame count reached"
```

### `emu_audio_capture_start`

Argumenty (všechny volitelné): `dir` (složka, vytvoří se; prázdný = nová
složka `<platforma>_audio_<datum>_<čas>` ve výstupní složce zachycení,
výchozí `audio_captures` vedle emulátoru),
`frames` (stop po tolika zvukových snímcích, 0 = do stop), `events`,
`psg_writes`, `reference_wav`, `sdl_wav` (bool, výchozí true - které
soubory zapisovat), `memory` (bool, výchozí true - držet paměť zachycení
pro `emu_trace_read` `audio_*`, `emu_audio_capture_summary`
a `emu_audio_capture_pcm`), `pcm` (seznam `"reference"` / `"sdl"`, výchozí
`["reference"]` - PCM ringy; pro `ref_vs_sdl` v souhrnu jsou potřeba oba),
`memory_minutes` (1-120, výchozí 10 - ring souhrnů snímků), `pcm_seconds`
(1-3600, výchozí 60 - PCM ringy). Zachycení jen do paměti (všechny čtyři
soubory false) nezakládá složku. Vrací stav s `pending: true`, nebo chybu
(už běží, nic nevybráno, složku nejde vytvořit, nedostatek paměti).

### `emu_audio_capture_stop`

Ukončí zachycení a dopíše soubory. Vrací konečný stav; chyba "No audio
capture is running", když žádné neběží.

### `emu_audio_capture_status`

`{"pending", "active", "frames", "events", "psg_writes",
"reference_samples", "sdl_blocks", "sdl_samples", "dir", "stop_reason",
"last_error"}`. `stop_reason`: `Stopped`, `Frame count reached`,
`Safety limit reached`, `Emulation timeline restarted (reset or snapshot
load)`, `Error`, `Emulator exit`, za běhu prázdný.

Dále `segment` (pořadí zachycení od spuštění emulátoru; nový start
nahradí paměť), `origin_ticks` (absolutní takty GDG času 0, před začátkem
`null`), `channels` (jména kanálů v pořadí polí `audio_frames`), `stereo`
a `memory` (`null`, nebo `{"bytes", "streams": {"psg_writes" | "levels" |
"frames" | "pcm_reference" | "pcm_sdl": {"record_size", "capacity",
"first_seq", "next_seq"}}}`; `first_seq` > 0 = ring zahodil nejstarší
záznamy, PCM `seq` = vzorek 44100 Hz od začátku).

### `emu_audio_capture_summary`

Souhrn paměti zachycení, několik kB textu. Argumenty (volitelné):
`frame_from` (výchozí 0), `frame_to` (-1 = nejnovější), `silence_rms`
(práh ticha jako RMS reference int16, výchozí 64), `max_notes` (výchozí
200), `lag_frames` (-1 = najít zpoždění zvukového výstupu)
a `max_lag_frames` (výchozí 8). Vrací:

- `frames` [od, do], `frames_available`, `fps` (jmenovitě), `fps_real`
  a `real_clk_hz` (podle krystalu; Hz, us a sekundy souhrnu se počítají z něj),
  `platform`, `stereo`;
- `sound_spans` / `silent_spans` ([[od, do]], nejvýš po 50, `*_total` =
  všechny) - ticho = RMS reference pod `silence_rms`;
- `channels` - po kanálech `active_frames`, `edges`, `max_level`,
  `on_pct`, `est_hz_median` (změny úrovně / 2 za sekundu);
- `psg_notes` - `ch`, `note` (`"A4"`, nebo `"noise"`), `cents`, `hz`,
  `divider`, `from_frame`, `to_frame`, `max_level`, přehrané ze zápisů do
  PSG a stavu PSG na začátku zachycení; `psg_state_incomplete` = nejstarší
  zápisy se zahodily;
- `ctc0` - reproduktor: `edges`, `edge_interval_hist_us` [[koš_od_us,
  počet]], `likely` (`tone`, `pcm`, `irregular`, `silent`) - odhad
  heuristikou, pravidlo je v `likely_rule`;
- `ref_vs_sdl` (potřebuje `pcm` s `reference` i `sdl`) - `status` (`ok`,
  `no_overlap` nebo `not_comparable`; bez čísel má objekt vždy `error`
  a `reason`, jako vydaná verze, která `status` neměla), `window`
  [od, do) = okno zvolených snímků v indexech vzorků reference z uložených
  hranic snímků, tedy stejné jako `frame_range.samples_requested`
  u `emu_audio_capture_pcm` s `frame_from` (okna sousedních rozsahů
  navazují; při `not_comparable` chybí), při `ok`
  `lag_samples` (hledané zpoždění je ODHAD: `lag_ambiguous` false znamená
  jen, že hledání nenašlo rovnocenného konkurenta, ne důkaz nejlepšího
  zarovnání; o regresi rozhodujte s pevným `lag_frames`; úsek do 2048 dvojic
  při výchozím rozsahu se hledá přesně přes všechna zpoždění, delší přes
  obálku, kde může zarovnání mimo hrubou mřížku uniknout),
  `lag_frames`, `lag_ambiguous` (zpoždění z dat určit nejde,
  `lag_samples` je jen první z rovnocenných: v porovnaném úseku jen
  ustálený tón, ticho nebo stálá úroveň, i v krátkém úseku, nebo jiné
  zpoždění sedí v toleranci stejně dobře, např. tón v úseku pod 256 vzorků
  po každé periodě nebo dvě přesné kopie blízko sebe, nebo krátký úsek
  zarovnání nevysvětlí; zkouší se jen zpoždění s aspoň polovinou největšího
  překryvu; heuristika emulátoru, mění jen příznak, ne zpoždění ani čísla;
  pravidla a meze jsou v `emulator://docs/audio_capture_read`),
  `from_sample` a `compared_samples`
  (první porovnaný index reference a počet dvojic), `sdl_from_sample`
  (první porovnaný index zvukového výstupu), `diff_rms`, `diff_max`
  (-1..1, mono), `reference_rms`, `worst_frames` [[snímek, diff_rms]]
  (nejvýš 5 snímků s největším rozdílem, dvojice jako ve vydané verzi;
  každý snímek se hodnotí z části, která se porovnala, i když začíná před
  `from_sample`), `worst_frames_detail` (tytéž snímky v témž pořadí jako
  objekty `{frame, diff_rms, compared_samples}`, `compared_samples` = počet
  porovnaných dvojic snímku, u částečného méně než délka snímku); vždy
  `sdl_missing_blocks`; porovnají se nejvýš 2 s. Porovnávají se jen dvojice
  (vzorek reference i, vzorek výstupu i + zpoždění), které obě paměti PCM
  v okně ještě drží; s pevným `lag_frames` při tomto zpoždění, při
  hledání zpoždění od prvního indexu drženého v obou proudech (zpoždění 0).
  Když jeden proud vzorky okna už nedrží (paměť PCM je přepsala), je
  výsledek `no_overlap` a `reason` řekne který, nikdy číslo ze vzorků mimo
  okno. Na nejstarším okraji paměti může reference ještě držet konec okna,
  výstup ale už jen indexy za ním (zvuk téhož okamžiku je ve výstupu až po
  zpoždění): hledání pak nemá společný počátek, výsledek je `no_overlap`
  s vlastním `reason` ("no start for the delay search"),
  `fixed_lag_min_samples` (nejmenší zpoždění s aspoň jednou dvojicí)
  a `fixed_lag_min_frames` (nejmenší pevný `lag_frames` 1-60 s dvojicemi,
  jinak null; zaručeně funguje jen tato hodnota, větší už může přesáhnout
  držený výstup). Zpoždění se tu záměrně neodhaduje (zachovaná část je
  kratší než zpoždění výstupu); porovnat ji jde s pevným `lag_frames`.
  `not_comparable`: snímek
  úseku nebo snímek před ním běžel vlastní rychlostí (délka nebo začátek
  snímku jinde než jmenovitě o víc než 1/1000 snímku); reference má na
  snímek vzorky jeho emulovaného času, zvukový výstup jeden blok, jedno
  okno by tedy porovnávalo jiná místa - místo čísel `error`, `reason`,
  `frames_off_nominal`, `nominal_frame_ticks`, `sdl_minus_ref_samples`.
  Totéž pravidlo délky platí i pro snímky za oknem, kam sahá pevný
  `lag_frames` nebo které může prohledat hledání zpoždění (celý rozsah
  `max_lag_frames`, ne jen nalezené zpoždění): snímek s vlastní rychlostí
  tam dá `not_comparable` se stejným `error`, s `reason`,
  `frames_off_nominal` (snímky dosahu mimo jmenovitou délku),
  `first_off_nominal_frame`, `nominal_frame_ticks`, `sdl_minus_ref_samples`
  a `sdl_missing_blocks`, bez čísel a bez `window`. Porovnat jde s menším
  `max_lag_frames` nebo s pevným `lag_frames`, jehož dosah končí před
  `first_off_nominal_frame`; změna rychlosti za dosahem výsledek
  neovlivní. Vzorky výstupu za posledním uloženým snímkem (otevřený snímek
  živého zachycení, zbytek po zastavení) délku snímku ještě nemají, tato
  kontrola je nepokrývá.
  Druhá příčina `not_comparable`: v porovnávaném úseku nebo v části za ním,
  kam sahá pevné nebo hledané zpoždění, chybí bloky zvukového výstupu
  (zvukové zařízení je v MAX SPEED vynechá, headless ne), od toho snímku je
  výstup proti referenci posunutý - místo čísel `error`, `reason`,
  `sdl_shift_frame` (první snímek se změněným posunem), `sdl_empty_frames`,
  `sdl_minus_ref_samples`, bez `window`. Ztráta bloků později nezneplatní
  starší úsek a souvislý úsek po mezeře se porovná se vzorky výstupu od
  skutečného začátku svého prvního snímku. Ve vydané verzi dalo takové okno
  `ok` se vzorky výstupu z jiného snímku.

### `emu_audio_capture_pcm`

Okno PCM z paměti zachycení. Argumenty (volitelné): `source` (`reference`
nebo `sdl`), `frame_from` / `frames` (výchozí 0 / 25) nebo `sample_from`
/ `samples` (vzorky 44100 Hz od začátku), `rate` (1000-44100, výchozí
11025), `stereo` (výchozí false = mono průměr), `encoding` (`wav_b64` nebo
`pcm_b64` = surové int16 little endian), `max_bytes` (strop dat před
base64, výchozí 32768, nejvýš 4 MiB). Převzorkování průměruje (analytický
náhled); `rate` 44100 se `stereo` vrací vzorky reference.wav / sdl.wav
bajt po bajtu. Vrací `source`, `segment`, `live`, `rate`, `channels`,
`from_sample`, `samples`, `frames_out`, `next_sample` (odsud pokračovat),
`end_of_data`, `truncated`, `available` [první, příští], `gap` (jen
u neprázdného požadavku), `frame_range` (u okna podle snímků, jinak null),
`encoding`, `data_b64`.

Okno podle snímků (`frame_from`, `frames`) začíná prvním vzorkem snímku
`frame_from` a končí před prvním vzorkem snímku `frame_from + frames`
ve zvoleném proudu, takže rozsahy vzorků oken po snímcích na sebe
navazují (`from_sample` dalšího = `next_sample` předchozího). Hranice drží
zachycení v indexu po celou dobu, co je zvuk snímku v paměti PCM (nezávisle
na paměti souhrnů snímků, při každé rychlosti i po její změně), takže
snímek přečtený po zahození jeho souhrnu vrátí tytéž vzorky. Okno pokrývá
jen uzavřené snímky; co pokrýt nejde, ohlásí `frame_range`: `requested`
[od, do), `returned` [od, do), `closed_frames` (počet uzavřených snímků
= číslo dosud otevřeného), `held_from` (nejstarší snímek s drženou
hranicí), `status` (`complete`, `partial`, `empty`) a `reasons`
(`start_after_last_closed_frame` - okno začíná na otevřeném snímku nebo
za koncem zachycení, je prázdné a `from_sample` je konec uzavřených snímků,
další PCM, např. blok zvukového výstupu po posledním snímku, se čte přes
`sample_from`; `end_after_last_closed_frame` - konec oříznut na poslední
uzavřený snímek, takže snímky N-1 a N společně = N-1 samostatně;
`start_boundary_not_held` - hranice začátku se už nedrží, zvuk těch snímků
paměť zahodila, okno začíná `held_from`; `no_closed_frames`). `status`
a `reasons` popisují jen hranice snímků. Zvuk snímku může paměť PCM
přepsat, i když hranice ještě drží (index je společný pro oba proudy).
Okno vzorků podle snímků je pevné: vrátí se jen vzorky okna, které paměť
PCM ještě drží, nikdy vzorky dalšího snímku. `frame_range` to hlásí
zvlášť: `samples_requested` [od, do) = okno vzorků vrácených snímků (se
`samples` od začátku prvního z nich; konec je jako u `requested` nasycený
na INT64_MAX, takže ani `samples` = INT64_MAX nedá záporné číslo; všechny
parametry jsou celá čísla do INT64_MAX), `samples_held` [od, do) = jeho část
v paměti v okamžiku kopie, `audio_status` (`complete` celé okno,
`partial` část přepsaná nebo ještě nezachycená, `lost` žádný vzorek -
odpověď má 0 vzorků a `from_sample` = `next_sample` = konec okna u přepsaného
zvuku a začátek okna u ještě nezachyceného, `none`
prázdné okno) a `audio_reasons` (`pcm_overwritten`, `pcm_not_captured`).
`gap` [od, do) jsou přepsané vzorky jen uvnitř požadovaného okna. Strop
`max_bytes` platí pro zachovanou část (`truncated`); pokračovat se dá přes
`sample_from` = `next_sample` a `samples` do konce okna. Za běhu zachycení
se průnik bere spolu s kopií (pod jedním zámkem), `available` v téže
odpovědi je držený úsek v tom okamžiku. Čtení přes `sample_from` (kurzor)
se nemění: přepsaný začátek přeskočí a vrátí `samples` vzorků od
nejstaršího drženého (`gap` = přeskočená část). Odhad ani zvuk z jiného
času se nevrací; `samples` u prázdného okna nic nepřidá.
Index zabere 16 B na snímek: při výchozích 60 s PCM PAL 48 KB a roste
podle potřeby (nejvýš asi 5,3 MB při rychlosti 1 %). Při `rate` 44100 se `stereo` je spojení dat oken
bajt po bajtu totéž co jedno okno přes stejné snímky. Při jiném `rate` se
každé okno převzorkuje zvlášť (počet výstupních vzorků se zaokrouhlí pro
každé okno, průměrování začíná na začátku okna), takže se spojení od
jednoho okna může lišit délkou i hodnotami (12 oken po snímku při 11025 Hz mono
na MZ-800: 2640 místo 2644 hodnot, liší se 2420 z nich, na hranách
obdélníku až o 57 % špičky); pro souvislý převzorkovaný úsek je lepší jedno
okno. Snímek zachycení je
jedna synchronizační událost emulace: při 100 % snímek obrazu, při
vlastní rychlosti úsek o délce rychlost krát snímek. Reference má za něj
vzorky jeho emulovaného času (při 50 % asi 441, při 200 % asi 1763 na
PAL), zvukový výstup jeden blok 881 nebo 882 vzorků (NTSC 735 nebo 736)
bez ohledu na rychlost; bez zvukového zařízení je to blok předchozího
snímku. Okno se `sample_from` a bez `samples` má délku `frames` snímků
podle krystalu (881,36 nebo 735,95 vzorku na snímek).

## Media tools

Sjednocený přístup k media operacím napříč 13 podporovanými sloty:

| Slot | Význam |
|------|--------|
| `cmt` | CMT pásek (.tmz, .tzx, .mzf, .m12, .mzt, .tap, .wav, .wave) |
| `fdc0_fd0` .. `fdc0_fd3` | WD279x FDC0 (standard, porty 0xD8-0xDF) mechaniky 0..3 (.dsk) |
| `fdc1_fd0` .. `fdc1_fd3` | WD279x FDC1 (secondary, porty 0x58-0x5F) mechaniky 0..3 (.dsk) |
| `qd` | Quick Disk MZ-1F11 (.mzq; .qdf jen pro čtení) |
| `ide8` | IDE8 master HDD (.img) |
| `gide0`, `gide1` | disk master a slave karty GIDE, experimentální (.img, .dat) |

Slot není dostupný pokud arch sestava nemá příslušný HW modul. V
takovém případě `emu_media_state` zařadí slot do response s
`inserted=false`, `path=""`.

**Inline base64:** `emu_media_load_mzf` a `emu_media_insert` přijímají
buď `path` NEBO `bytes_b64`. Pro `bytes_b64` server dekóduje obsah do
dočasného souboru a předá jeho cestu media subsystému. Tmp soubor se
po návratu pokouší smazat (best-effort - na Windows kde má drive open
handle zůstane do unmount). Neplatná data hlásí `Invalid base64 payload`;
když dočasný soubor nejde založit nebo zapsat (plný disk, chybějící
složka), chyba zní `Cannot create a temporary file for bytes_b64 in
'<složka>'` (nebo `Cannot write ...`).

### `emu_media_load_mzf`

CMT-hack instant load. Obejde tape emulaci a vykoná plný load (hlavička
+ tělo) přes ROM monitor patch (= program je v paměti okamžitě, bez
audio simulace). Tělo se uloží na LOAD_ADDR z MZF hlavičky.
Použití:

```
emu_media_load_mzf(path="/programs/gardener.mzf")
```

Nebo inline:

```
emu_media_load_mzf(bytes_b64="UVWdC...")
```

Vrací `{"ok": true, "load_addr": int, "exec_addr": int, "size": int,
"result_code": 0}` (`load_addr` = MZF fstrt, `exec_addr` = MZF fexec,
`size` = délka těla). Při chybě (soubor nejde otevřít / vadná hlavička /
selhání těla) vrací `{"error": ...}` - žádný falešný `ok`.

**Side effect:** pro program s LOAD_ADDR < 0x1000 se dolní ROM
(0x0000-0x0FFF) dočasně odmapuje během zápisu těla, aby program skončil
v RAM (jinak by se zapsal pod ROM a ztratil). Původní memory map se po
loadu obnoví, takže load nemá trvalý banking side effect. Je to čistý
load-only primitiv: nenastavuje PC ani SP a obnovuje použité scratch
registry HL/BC/AF.

CPU po `media_load_mzf` zůstává tam, kde byla (= typicky v ROM
Monitor scan loop) - data jsou v RAM, ale na ně se neskočí. Pokud
chcete program i spustit, použijte `emu_media_run_mzf` (níže).

### `emu_media_run_mzf` (sensitive)

Nahraje MZF a spustí ho od EXEC adresy z hlavičky (offset 0x16).
Dvě varianty podle parametru `bootstrap`:

- **`bootstrap=true` (výchozí)** - reset stroje a zavedení programu
  stejně jako CLI volba `--run-mzf` (příkaz emulátoru `media_run_mzf`).
  Stroj je ve stavu, v jakém ho ROM nechá po nahrání programu z pásky:
  IM 1, DI, SP = 0x10F0, 8255, 8253, Z80 PIO, PSG, GDG, VRAM a pracovní
  oblast monitoru v RAM. Z ostatních registrů CPU nastaví jako ROM jen
  skokový registr (HL na MZ-700 a MZ-1500, IX na MZ-800) a BC (kód
  zařízení, viz níže); ostatní (například AF) ne. Reset je stejný jako `emu_reset`, takže výsledek
  nezávisí na tom, co v emulátoru běželo předtím. Stav pauzy se nemění:
  v pauze program čeká na první instrukci (PC = EXEC). Soubor se ověří
  před resetem - neexistující, nečitelný nebo zkrácený soubor vrátí chybu
  a stroj se nezresetuje.
- **`bootstrap=false`** - starší složené volání bez resetu:
  `emu_media_load_mzf` + odpojení dolní/horní ROM (porty 0xE0/0xE1) +
  `emu_set_register` PC. Nic dalšího se nenastavuje: režim přerušení,
  IFF, Z80 PIO, CTC, paleta a ostatní stav zůstanou po předchozím
  programu. Program se pak může chovat jinak než po nahrání z pásky
  (například mu nechodí přerušení).

Registr BC (jen s `bootstrap=true`) nese kód zařízení, ze kterého byl
program nahrán; některé programy podle něj volí výchozí zařízení (BASIC
1Z-016 s 0300h používá Quick Disk). Hodnota je z nastavení
`CMT/run_mzf_device` (viz `emu_settings_set`, výchozí `cmt`), nebo jen pro
toto volání z volitelného parametru `device`: `cmt` (0100h, na MZ-700
0000h - hodnota, kterou nechá ROM po nahrání z pásky), `fd` (0200h), `qd`
(0300h), `rd` nebo `sram` (0000h), na velikosti písmen nezáleží, nebo
číslo 0-65535 jako řetězec (`"512"`, `"0x0200"`, `"0200h"`;
desítkové číslo se píše bez úvodních nul (`0200` je chyba, pište `0x0200` nebo `0200h`); příkaz
emulátoru přijme i celé číslo JSON). Neplatná hodnota je chyba a stroj se
nezresetuje; `device` s `bootstrap=false` je chyba.

```
emu_media_run_mzf(path="/programs/mzdos.mzf")
emu_media_run_mzf(path="/programs/basic.mzf", device="qd")
emu_media_run_mzf(path="/programs/mzdos.mzf", bootstrap=false)
```

Vrací:

```json
{
  "loaded": true,
  "header": {
    "file_type": 1, "filename": "mzdos",
    "file_size": 4096, "load_addr": 256, "exec_addr": 256
  },
  "bootstrap": true,
  "reset": true,
  "pc_set_to": 256,
  "device": "cmt",
  "bc": 256
}
```

`device` je použitá volba (parametr, jméno malými písmeny, číslo, jak bylo
zapsané, nebo nastavení), `bc` hodnota BC, se kterou program startuje.
S `bootstrap=false` je `"bootstrap": false, "reset": false` a navíc
`"rom_disconnected": true`, bez `device` a `bc`. MZF hlavička se parsuje na straně wrapperu
(Python).

**Destruktivní:** obě varianty přepíšou běžící program. Pokud má
program projít skutečnou cestou přes ROM (IPL nebo monitor čte pásku
přes vlastní loader), použijte `emu_media_insert(slot='cmt', path=...)`
nebo `emu_cmt_open` a příkaz pro nahrání z klávesnice (pomalejší, ale
projde celý kód ROM).

### `emu_media_load_binary` (sensitive)

Raw bajty z file do Z80 paměti na zadané adrese. Zapisuje přes
banking-aware path bez region checks - může přepsat ROM-shadow RAM,
video paměť atd. v aktuálním bankingu.

```
emu_media_load_binary(path="/build/sprite.bin", addr=0xC000)
```

Vrací `{"ok": true, "addr": 0xC000, "size": 256, "result_code": 0}`.

### `emu_media_insert` (sensitive)

Vloží image do slotu. Pokud je slot již obsazený, dojde k tichému
auto-eject (= ekvivalent eject + insert v jednom kroku).

```
emu_media_insert(slot="fdc0_fd0", path="/disks/cpm.dsk")
emu_media_insert(slot="fdc1_fd0", path="/disks/data.dsk", ro=True)
emu_media_insert(slot="cmt", path="/pasky/hra.mzf")
emu_media_insert(slot="qd", path="/disks/hra.mzq", ro=True)
```

Vrací `{"ok": true, "slot": "fdc0_fd0", "result_code": 0}`.

Do historie naposledy vložených médií (Recent media v overlay menu, sekce
INI `[RECENT_MEDIA]`) se vložení přes MCP nezapisuje; totéž platí pro
`emu_cmt_open`.

Obraz vložený s `path` si konfigurace pamatuje stejně jako výběr v GUI:
obraz diskety (`[FDC] wd279x_fdd<n>_dskpath`, `[FDC1] fdc1_fdd<n>_dskpath`;
se zadaným `ro` i `wd279x_fdd<n>_readonly`, `fdc1_fdd<n>_readonly`),
obraz Quick Disku (`[QDISK] mz1f11_std_filepath` s `mz1f11_type =
STANDARD` a `mz1f11_write_protected` podle `ro`) a obraz IDE8
(`[IDE8] hdd0_filepath`, `hdd0_connected = 1`). Soubor INI se zapíše při
ukončení emulátoru (ne v okamžiku vložení a s `--no-save-ini` vůbec);
příští start obraz vloží znovu. Páska se do INI neukládá, příští start je
tedy bez pásky. S připojeným Unicardem (výchozí nastavení) přepne každý
start Quick Disk na zavaděč Unicard (záměrně, stejně jako připojení
Unicardu v menu): obraz z INI se nevloží, jeho cesta ale v INI zůstane.
Přepnutí Quick Disku na MZ-1F11 (menu,
`emu_periph_attach(kind="qd", options={"type": "mz1f11"})` nebo
odpojení Unicardu v menu) obraz z INI vloží, stejně jako start
s odpojeným Unicardem (`[UNICARD] connected = 0`); bez cesty obrazu v INI
zůstane mechanika prázdná. Přepnutí zpět na zavaděč Unicard
`mz1f11_std_filepath` nemění.

Obraz vložený s `bytes_b64` se dekóduje do dočasného souboru
(`mcp-media-XXXXXX` v adresáři pro dočasné soubory) a konfiguraci nemění:
INI si nechá cestu obrazu, kterou mělo před vložením (i ochranu proti
zápisu; `ro` platí jen pro vložený obraz), takže
příští start vloží obraz z INI (Quick Disk s připojeným Unicardem viz
výše). Mechanika se přepne na MZ-1F11 stejně
jako s `path` (INI pak má `mz1f11_type = STANDARD`), cesta obrazu v INI
ale zůstane. Neúspěšné vložení diskety
s `bytes_b64` cestu v INI nechá (s `path` ji vyčistí). Dočasný soubor
obrazu diskety a Quick Disku se smaže hned po vložení (obraz drží paměť
ve výchozím režimu úložiště `cached`); disk IDE8 má soubor otevřený
a emulátor dočasný soubor smaže při vysunutí obrazu, při vložení jiného
obrazu a při ukončení. Dočasný soubor, který zůstal po pádu nebo
násilném ukončení emulátoru, se smaže při některém z dalších startů
režimu MCP pipe nebo MCP TCP serveru, jakmile je starší než jeden den.
Obraz vložený s `path` se nemaže nikdy.

Sloty `fdc0_fd*` a `fdc1_fd*`: když je tentýž soubor obrazu už vložený
v jiné disketové mechanice, vloží se obraz **chráněný proti zápisu** (do
jednoho souboru obrazu smí zapisovat jen jedna mechanika) a odpověď má
`warning`: "The image is already inserted in FDD n. It was inserted
write-protected here to keep the image file safe." (n = 0-3 pro FDC0,
4-7 pro FDC1). Když do souboru zapisuje jiné médium, např. disk IDE8,
začíná `warning` slovy "Another medium already writes to this image file."
`emu_media_state` pak u slotu ukazuje `ro: true`. Jinak
odpověď `warning` nemá. Viz devices/fdc.md, oddíl "Stejný obraz ve více
mechanikách".

Sloty `fdc0_fd*` a `fdc1_fd*` a `ro`: `ro=True` vloží disketu chráněnou
proti zápisu stejně jako přepínač ochrany v menu, `ro=False` bez ochrany
(s `path` se volba uloží do konfigurace, s `bytes_b64` platí jen pro
vložený obraz). Bez `ro` platí ochrana, kterou má mechanika nastavenou
v konfiguraci. Soubor obrazu jen pro čtení, obraz vložený i v jiné
mechanice a mechanika s `--fdd-readonly` zůstanou chráněné i s
`ro=False`. Obraz vložený s `bytes_b64` vezme ochranu zase z konfigurace,
když se znovu otevře (změna režimu úložiště nebo ochrany v menu). Do verze
2.0.8 včetně sloty disket `ro` nebraly v úvahu: disketa se vložila podle
konfigurace a změny se ukládaly do souboru obrazu.

`ro` v požadavku pipe nebo TCP musí být JSON `true` nebo `false`. Text,
číslo nebo `null` se odmítne chybou `Invalid ro (must be true or false)`
a vložené médium se nemění; kdo `ro` zadat nechce, pole vynechá. Do verze
2.0.8 včetně taková hodnota platila jako `false`, a ochranu tedy sundala.

Slot `ide8`: když do souboru už zapisuje jiné médium, nebo když do něj
nejde zapisovat, vloží se obraz jen pro čtení, odpověď má `warning`
a `emu_media_state` ukazuje `ro: true`. `ro` u tohoto slotu nemá účinek.
Viz [devices/ide8.md](../devices/ide8.md).

Sloty `gide0` a `gide1` jsou disky karty GIDE (viz
[devices/gide.md](../devices/gide.md)). `path` jde vložit i s odpojenou
kartou: obraz se ověří, cesta uloží a disk se otevře s připojením karty.
`bytes_b64` potřebuje připojenou kartu (`emu_periph_attach` s `kind`
`gide`) a vytvoří dočasný obraz, který se do INI neuloží; přes TCP musí
být menší než asi 6 MiB. Smaže se i se zápisy programu při vysunutí nebo
výměně, při odpojení karty, když ho odpojí načtení snapshotu, na začátku
přehrávání vstupů a při ukončení emulátoru. `ro` je volba ochrany (s
`path` se uloží), bez `ro` platí volba nastavená u disku. Za záznamu a
přehrávání vstupů se vložení odmítne. Disk, který emulátor odpojil
(konec přehrávání, načtení snapshotu s jiným diskem), znovu připojí
vložení téže cesty; dočasný obraz se takhle vrátit nedá.

Slot `cmt` se chová jako `emu_cmt_open`: nový soubor se nejdřív načte
a ověří, takže soubor, který nejde otevřít (chybí, je poškozený nebo
nepodporovaný), vrátí chybu a vloženou pásku, její neuložené změny
i probíhající nahrávání nechá beze změny. Odpověď má `warning` s textem
"Unsaved tape changes were discarded", když dosavadní páska měla
neuložené změny nebo běželo nahrávání, a varování otevření pásky. Slot
`cmt` bere jen `path`: formát pásky se pozná podle přípony jména souboru,
proto `bytes_b64` vrátí chybu "bytes_b64 is not supported for the cmt
slot ..." a vložená páska se nezmění. Program MZF předaný jako
`bytes_b64` jde nahrát přes `emu_media_load_mzf` nebo spustit přes
`emu_media_run_mzf`.

Slot `qd` připojí obraz Quick Disku MZ-1F11 (`.mzq` nebo `.qdf`). Soubor
musí existovat (nový obraz vytvoří `emu_qd_new_image` nebo dialog Quick
Disku v GUI).
Pokud mechanika není připojená jako MZ-1F11 (výchozí je zavaděč
Unicard), přepne ji stejně jako volba MZ-1F11 v menu, tedy odpojí
zavaděč Unicard v QD; odpověď to oznámí položkou
`"switched_to_mz1f11": true`. `ro` nastaví ochranu proti zápisu stejně
jako přepínač v menu (volba se uloží do konfigurace). Obraz QDF (soubor,
který začíná textem `-QD format-`) se vloží jako stopa, kterou mechanika
čte i zapisuje tak, jak je; `ro` ho chrání stejně jako MZQ (viz
dokumentace Quick Disku, oddíl Obrazy MZQ a QDF, a
`emulator://docs/quickdisk`).

### `emu_qd_dir`

Výpis souborů na Quick Disku v mechanice MZ-1F11 (obraz, ne virtuální
režim ani zavaděč Unicard), i s neuloženými změnami. Jen čte, nic se
nezaznamená.

```
emu_qd_dir()
```

Vrací `path`, `from_qdf` (obraz je stopa QDF), `size`, `formatted`,
`count` (počet bloků, který čte ROM), `count_invalid`, `files` (u každého
`name`, `name_raw_hex`, `ftype`, `fsize`, `fstrt`, `fexec`, `problems`),
`protected_blocks`, `check` a `space`. Podrobnosti v docstringu nástroje.

### `emu_qd_save_as`

Kopie disku v mechanice do nového souboru, i s neuloženými změnami;
mechanika dál pracuje se svým souborem. Soubor vloženého obrazu a soubor,
do kterého zapisuje jiné médium, odmítne.

```
emu_qd_save_as(path="/disks/kopie.qdf", format="qdf")
```

Kopie ve formátu vloženého obrazu je bajtová kopie (`report` null), kopie
v druhém formátu je převod: `report` popíše, co se nezachovalo, `lossy`
řekne, zda program na kopii přečte něco jiného.

### `emu_qd_new_image`

Nový soubor obrazu; do mechaniky ho nevloží.

```
emu_qd_new_image(path="/disks/novy.qdf", format="qdf", formatted=True)
```

`formatted=True` = disk po formátování QF v monitoru ROM MZ-800, jinak
prázdná stopa k naformátování. MZQ má 82 958 B, QDF 16 + 81 920 B.
Soubor vloženého obrazu a soubor jiného média odmítne.

### `emu_media_eject`

Vyjme image ze slotu. No-op pokud je slot prázdný.

```
emu_media_eject(slot="fdc0_fd0")
```

Vrací `{"ok": true, "slot": "fdc0_fd0"}`. Slot `cmt` se chová jako
`emu_cmt_eject`: `warning` "Unsaved tape changes were discarded", když
páska měla neuložené změny nebo běželo nahrávání. Slot `qd` s obrazem
MZ-1F11 smaže cestu obrazu v INI (`mz1f11_std_filepath`, jako Unmount v menu);
se zavaděčem Unicard v mechanice vysune jen zavaděč a cesta obrazu
MZ-1F11 zůstane (pozdější přepnutí na MZ-1F11 ten obraz vloží).

Sloty `fdc*` a `qd` nejdřív uloží změny obrazu. Když je uložit nejde
(soubor jen pro čtení, plný disk, mechanika ukazuje na jiný soubor),
vysunutí se odmítne chybou začínající `Unsaved changes:` (médium, soubor,
důvod) a obraz i změny zůstanou. `discard_unsaved=true` zahodí jen změny
obrazu tohoto slotu a obraz vysune; výsledek pak nese
`"discarded_unsaved": [str]`, seznam zahozených médií (`["FDD 0"]`,
`["Quick Disk"]`; `[]` = nic se nezahodilo, změny šly uložit). Zahodí se
změny obrazu vloženého v okamžiku provedení příkazu. Stejný argument a pravidlo platí pro `emu_media_insert` přes
vložený obraz (ten navíc nechá obraz v mechanice, když nový soubor existuje,
ale nejde otevřít) a pro `emu_periph_attach` / `emu_periph_detach`
s `kind="qd"` a `kind="unicard"` (karta, která připojením převezme Quick
Disk, nebo odpojením zavře obrazy disket, které drží; zahodí se jen změny
těchto médií).

Obraz v režimu cached se ukládá přes obnovovací kopii (viz
[README.md](../README.md), oddíl Uložení obrazu diskety a Quick Disku).
Když se kopie zapsala, ale originál ne, důvod v chybě končí "a complete
copy of the image is in '<kopie>'": kopie je aktuální obraz a zůstane na
disku i po `discard_unsaved=true`.

### `emu_media_state`

Snapshot stavu všech 13 slotů.

```
emu_media_state()
```

Vrací:

```json
{
  "count": 13,
  "slots": [
    {"slot": "cmt",      "inserted": true,  "path": "sapo-p.mzf", "ro": false},
    {"slot": "fdc0_fd0", "inserted": false, "path": "", "ro": false},
    {"slot": "fdc0_fd1", "inserted": false, "path": "", "ro": false},
    {"slot": "fdc0_fd2", "inserted": false, "path": "", "ro": false},
    {"slot": "fdc0_fd3", "inserted": false, "path": "", "ro": false},
    {"slot": "fdc1_fd0", "inserted": false, "path": "", "ro": false},
    {"slot": "fdc1_fd1", "inserted": false, "path": "", "ro": false},
    {"slot": "fdc1_fd2", "inserted": false, "path": "", "ro": false},
    {"slot": "fdc1_fd3", "inserted": false, "path": "", "ro": false},
    {"slot": "qd",       "inserted": false, "path": "", "ro": false},
    {"slot": "ide8",     "inserted": true,  "path": "hdd0-mz800.img", "ro": false},
    {"slot": "gide0",    "inserted": true,  "path": "cpm.img", "ro": false, "ro_requested": false},
    {"slot": "gide1",    "inserted": false, "path": "", "ro": false, "ro_requested": false}
  ]
}
```

`path` je to, co emulátor drží o vloženém médiu, podle slotu:

| Slot | `path` |
|------|--------|
| `cmt` | Jen jméno souboru bez složky (`sapo-p.mzf`), jak ho ukazuje okno kazety: jméno souboru, ze kterého se páska otevřela nebo do kterého se naposledy uložila (`emu_cmt_save`). Bez pásky a u pásky bez souboru (`emu_cmt_new_tape`) `""`. Celou cestu si pamatujte z volání `emu_media_insert` / `emu_cmt_open`. |
| `fdc0_fd*`, `fdc1_fd*` | Cesta obrazu tak, jak byla zadána (`emu_media_insert`, menu, hodnota INI při startu). Prázdná mechanika `""`. |
| `qd` | Cesta otevřeného obrazu; se zavaděčem Unicard cesta obrazu zavaděče (`unicard/mzfloader.mzq` ve složce SD karty Unicardu, výchozí `SD-mz800`). Bez média `""`. |
| `ide8` | Cesta otevřeného obrazu tak, jak byla zadána (relativní hodnota INI, např. výchozí `hdd0-mz800.img`, zůstane relativní; emulátor ji otevře ve složce konfigurace). Bez obrazu hodnota INI `hdd0_filepath` a `inserted: false`. |
| `gide0`, `gide1` | Cesta obrazu. S odpojenou kartou, u odpojeného disku a u obrazu, který nejde otevřít, je `inserted: false` a cesta z nastavení. `""` bez zvoleného obrazu. |

`ro` je skutečná ochrana vloženého média proti zápisu (volba uživatele,
soubor bez práva zápisu nebo zapisovaný jiným médiem, zavaděč Unicard
v Quick Disku); bez média
`false`. Sloty `gide0` a `gide1` mají navíc `ro_requested`, volbu
uživatele: `ro` true s `ro_requested` false znamená, že do souboru zapisuje
jiné médium, že do něj nejde zapisovat nebo že platí ochrana po přehrání
záznamu.

Po konci přehrávání záznamu mají vrácené diskety, Quick Disk a disky IDE8
a GIDE `ro_until_reset` true a `ro` true: jsou chráněné proti zápisu do
`emu_reset`, do nového vložení nebo do zrušení ochrany v menu (viz
[replay.md](../replay.md), oddíl Média). Stejné pole mají
`emu_get_periph_fdc` a `emu_get_periph_qd`.

Na MZ-800 má odpověď navíc `romdisk`: ROM Disk se stavem `state`
(`DISCONNECTED`, `CONNECTED`, `UNICARD`), bází portů `base` (`F8`, `A8`),
cestou obrazu `path`, počtem bajtů načtených ze souboru `image_size`
(nejvýš 65536) a ukazatelem čtení `pointer`; viz
[devices/romdisk.md](../devices/romdisk.md).

## Platform + Config tools

Klíčové designové rozhodnutí: **runtime platform switch NEEXISTUJE**
- mz700/mz800/mz1500 jsou separátní binárky podle compile-time
nastavení. `emu_platform_set` proto vrací error s informací, který
binární soubor uživatel musí spustit místo aktuálního.

### `emu_settings_set` (sensitive)

Zapíše live-settable INI klíč. Hodnota se projeví hned (stejně jako
změna v menu) a při ukončení se uloží do INI. Whitelist obsahuje klíče
s okamžitou aplikací (hlasitost, nastavení zobrazení, filtr PC
trasování). Boot-time klíče (paths emulátoru, snapshot defaults) jsou
odmítnuty.

```
emu_settings_set(key="AUDIO/volume_8253", value="60")
emu_settings_set(key="DISPLAY/locked_window_aspect_ratio", value="true")
```

Vrací `{"key": ..., "previous_value": "50", "new_value": "60",
"type": "unsigned"}`. `previous_value` lze použít pro rollback.

Whitelist:

- `AUDIO/volume_8253` (unsigned)
- `AUDIO/volume_psg0` .. `AUDIO/volume_psg3` (unsigned)
- `AUDIO/volume_psg1_0` .. `AUDIO/volume_psg1_3` (MZ-1500, unsigned)
- hlavní hlasitost poslechu (`AUDIO/volume_master`, 0 až 4294967295 =
  0 až 100 %, a `AUDIO/volume_master_boost`, procenta nad 100 %, 0 až 100)
  ve whitelistu není; `emu_settings_get` oba klíče přečte. Ztlumení poslechu klíč nemá (neukládá se,
  emulátor se vždy spustí neztlumený)
- `AUDIO/output_filter` (bool; výstupní dolní propust skutečného MZ-800, 346 Hz, výchozí zapnuto; přepnutí platí hned a bez lupnutí, i v běžícím záznamu zvuku a videa; v emulátorech MZ-700 klíč není, ten počítač propust nemá)
- `DISPLAY/forced_full_screen_redrawing` (bool)
- `DISPLAY/locked_window_aspect_ratio` (bool)
- `DISPLAY/custom_fps` (unsigned, 50..1000; platí v režimu snímkové frekvence Custom)
- `TRACE_CPUTRACK/pc_range_lo` .. `TRACE_CPUTRACK/pc_range_hi` (unsigned, 0..65535; PC filtr trasování za běhu)
- `CMT/rec_autostop_s` (unsigned, 0..600; nahrávání pásky skončí samo po
  tolika sekundách ticha při běžícím motoru, 0 = vypnuto; číslo se čte
  jako u ostatních klíčů unsigned: desítkově, s `0x` šestnáctkově, s
  úvodní `0` osmičkově; platí od dalšího snímku: hodnota kratší než už
  nahrané ticho ukončí běžící nahrávání na konci toho snímku; jako
  ostatní živé klíče se hodnota při ukončení uloží do INI, zůstane tedy
  nastavením uživatele; při přehrávání záznamu vstupů zápis projde, ale
  platí jen do konce přehrávání, pak se vrátí hodnota z doby před ním)
- `CMT/dir_order` (klíčové slovo `name` nebo `time`; pořadí souborů, které
  volba příkazové řádky `--cmt <adresář>` vezme z adresáře: podle jména
  s čísly jako čísly, nebo podle času změny; platí od příštího spuštění,
  `--cmt-order` ho přepíše pro jedno spuštění; jiná hodnota se odmítne
  s `Invalid value (expected name or time)`)
- `CMT/run_mzf_device` (text; kód zařízení v registru BC při přímém
  spuštění MZF přes `emu_media_run_mzf` nebo `--run-mzf`: `cmt`, `fd`,
  `qd`, `rd`, `sram` v libovolné velikosti písmen, uloží se malými
  písmeny, nebo číslo 0..65535 desítkově bez úvodních nul, s `0x`
  šestnáctkově nebo šestnáctkově s příponou `h` (`0200h`), uloží se, jak
  bylo zapsané; jiná hodnota (i `0200`) je chyba, která řekne, jak ji
  zapsat; odpověď má uloženou hodnotu v `new_value` a hodnotu v použití
  před změnou v `previous_value`; platí od příštího přímého spuštění; `live`
  v `emu_settings_get` je hodnota v použití, i po změně v menu)
- `CMTHACK/direct_save` (bool, výchozí true; Direct Save: se zapnutým CMT
  hackem a mimo nahrávání SAVE rutinami ROM uloží soubor hned jako nový
  blok MZF na konec pásky a VERIFY z ROM porovná paměť s aktuálním
  blokem; false = SAVE z ROM potřebuje `emu_cmt_record`; jako položka
  menu jen při zastavené pásce (jinak chyba `Stop the tape to switch
  Direct Save on or off.`) a ne při záznamu nebo přehrávání vstupů
  (`Direct Save cannot be changed while an input replay is recorded or
  played.`; při záznamu vstupů dřív odpoví brána záznamu u
  `emu_settings_set` vlastním textem); platí hned; `direct_save_enabled`
  v `emulator://periph/cmt` je nastavení, `direct_save` to, zda je patch
  teď v ROM)
- `UNICARD/net_cable` (bool, výchozí true; síťový kabel karty Unicard
  zapojený, false = vytažený; jako položka menu ne při přehrávání vstupů
  (`The network cable cannot be plugged in or unplugged while an input
  replay is played.`); při záznamu vstupů ano, karta změnu uvidí jako
  zapojení nebo vytažení kabelu a záznam ji zapíše s ostatními daty sítě;
  historii kroku zpět nepřeruší, v minulosti historie ji jako jiné zásahy
  zkrátí; platí hned)
- `UNICARD/net_profile`, `UNICARD/net_allow`, `UNICARD/net_deny` (text;
  pravidla sítě karty Unicard: profil `internet` (výchozí),
  `internet_lan`, `custom`, `loopback`, `all` nebo `off`; vlastní
  povolení a zákazy jako položky `cíl:port` oddělené čárkou, cíl adresa
  IPv4, síť s prefixem nebo `public`, port číslo, rozsah nebo `*`, nejvýš
  64 položek; zákaz má přednost; neplatnou hodnotu nástroj odmítne a nic
  nezmění; ne při přehrávání vstupů, při záznamu ano; platí hned, spojení,
  která nová pravidla nepustí, se ukončí; podrobnosti v
  [devices/unicard.md](../devices/unicard.md))
- `UNICARD/sd_min_free_mb` (unsigned, MiB, výchozí 1024, 0 = vypnuto;
  rezerva volného místa na disku počítače: zápisy, které zvětšují soubory,
  se zastaví na rezervě a GETFREE hlásí volné místo zmenšené o rezervu;
  platí hned)
- `UNICARD/boot_srom` (bool; starší alias stavu `ROMDISK/state` =
  `UNICARD`: true = UNICARD, false = DISCONNECTED, je-li stav UNICARD;
  za záznamu a přehrání vstupů se odmítne)
- `UNICARD/fdc_hide_empty` (bool, výchozí false; firmware uc3-0.37 skryje
  před IPL prázdnou mechaniku A spravovaného řadiče FDC nebo mechaniku A
  se souborem `unicard/fd0disabled.cfg` na kartě SD jako skutečná karta,
  false = karta na řadič FDC nesahá; platí při příštím resetu MZ, za
  záznamu a přehrání vstupů se odmítne; podrobnosti v
  [devices/unicard.md](../devices/unicard.md))
- `ROMDISK/state` (`DISCONNECTED`, `CONNECTED`, `UNICARD`; jen MZ-800),
  `ROMDISK/base` (`F8`, `A8`), `ROMDISK/filepath` (cesta k obrazu): ROM
  Disk na portech 0F8h až 0FAh nebo 0A8h až 0AAh; `UNICARD` = zavaděč
  karty Unicard 0.37 (jen s připojenou kartou s tímto firmwarem, zavádí
  od příštího resetu MZ); soubor, který nejde přečíst, se ohlásí chybou
  (cesta zůstane, obraz je prázdný); za záznamu a přehrání vstupů se
  odmítne; podrobnosti v [devices/romdisk.md](../devices/romdisk.md)
- `GIDE/connected` (bool), `GIDE/base` (hexadecimálně `10h`, `20h`, `30h`,
  `40h`, `80h`, `90h`, `B0h`, na MZ-700 i `A0h`; předpona `0x` nebo přípona
  `h` není nutná), `GIDE/hdd0_filepath`, `GIDE/hdd1_filepath` (cesta
  k obrazu, prázdná disk vysune), `GIDE/hdd0_readonly`,
  `GIDE/hdd1_readonly` (bool): experimentální karta GIDE; platí hned, za
  záznamu a přehrání vstupů se odmítnou; podrobnosti
  v [devices/gide.md](../devices/gide.md)
- `<ini_section>/<key>` - volba rozšiřujícího zařízení MZ-700
  (`emu_get_devices`); volba typu keyword se zadává klíčovým slovem.
  Odpověď má `applies`: `now` (projeví se hned) nebo `on_connect`
  (projeví se při příštím připojení zařízení). Klíč `connected` mění jen
  `emu_periph_*`. Podrobnosti: `emulator://docs/devices`.

Obraz Quick Disku a jeho ochranu proti zápisu nastavuje
`emu_media_insert(slot="qd", ...)`.

### `emu_settings_get`

Přečte hodnotu kteréhokoliv konfiguračního klíče (= read whitelist je
open). Vrací string reprezentaci + typový kód.

```
emu_settings_get(key="AUDIO/volume_8253")
-> {"key": "AUDIO/volume_8253", "value": "60", "type": "unsigned"}
emu_settings_get(key="QDISK/mz1f11_type")
-> {"key": "QDISK/mz1f11_type", "value": "UNICARD", "type": "keyword",
    "live": "STANDARD"}
```

`value` je hodnota v konfiguraci: načtená při startu nebo zapsaná přes
`emu_settings_set`. Změny z menu nebo z jiných nástrojů (např.
`emu_periph_attach`, `emu_media_insert`) se do ní většinou promítnou až
při ukládání INI; cesty obrazu diskety a Quick Disku po
`emu_media_insert` s `path` v ní jsou hned (s `bytes_b64` se nemění). `live` je hodnota, se kterou emulátor právě pracuje; je
jen u klíčů přímo navázaných na číselnou proměnnou (připojení a typy
zařízení, nastavení zobrazení), jinak chybí.

Pro INI klíče s typem `keyword` se vrací textová varianta keyword.

### `emu_platform_set` (sensitive)

**Runtime platform switch není podporován.** Volání s
`kind != active_kind` vrací `ok=false` s `active_kind` (= aktuální
build) a vysvětlující error message. Uživatel musí spustit jinou
binárku (např. `mz1500emu.exe` místo `mz800emu.exe`).

Volání s `kind == active_kind` je no-op (= `ok=true, no_op=true`),
bez side-effects.

```
emu_platform_set(kind="mz1500")
-> {"ok": false, "active_kind": "mz800", "target_kind": "mz1500",
    "error": "Runtime platform switch not supported - mz700/mz800/
    mz1500 are separate binaries (compile-time MZARCH). To use a
    different platform, restart with the corresponding executable
    (e.g. mz1500emu.exe)."}
```

Parametry `mode` (`native` / `compat`) a `save_snapshot` (path k
.mzs) jsou pro forward compat akceptované, ale aktuálně ignorované.

### `emu_periph_attach` (sensitive)

Připojí periferii za běhu, stejně jako volba v menu HW & Devices; volba se
při ukončení uloží do INI. Během záznamu nebo přehrávání vstupů je
odmítnut.

| `kind` | `options.type` (první = výchozí) |
|--------|----------------------------------|
| `memext` | `pehu`, `luftner` (výchozí = současný typ); připojení vynuluje mapu bank |
| `fdc` | `fdc0` (porty 0D8h-0DFh), `fdc1` (sekundární, porty 58h-5Fh) |
| `qd` | `mz1f11` (obraz .MZQ), `virtual`, `unicard` (zavaděč Unicard, jen s připojeným Unicardem) |
| `ide8` | `master`, `slave`; otevře obraz disku z konfigurace (`IDE8/hdd0_filepath`, `hdd1_filepath`), chybějící vytvoří |
| `unicard` | žádný; karta Unicard jako položka Unicard Connected v menu, odpověď nese v `type` identifikátor firmwaru (`uc1-rev60`, `uc3-0.37`, `uc3-0.26`; volí se v menu nebo INI `[UNICARD] firmware`). Připojení, které čeká na dialog nesouladu runtime na kartě SD, vrátí chybu |
| `gide` | žádný; experimentální karta GIDE na základně podle `GIDE/base`, otevře nastavené obrazy disků. Obraz, který nejde použít, připojení nezabrání (`inserted` v `emu_media_state`) |
| `gal5` | v emulátoru není, vždy chyba (zůstává kvůli zpětné kompatibilitě) |
| *id zařízení* | rozšiřující zařízení MZ-700 z `emu_get_devices`; `options` se ignorují |

```
emu_periph_attach(kind="memext", options={"type": "luftner"})
emu_periph_attach(kind="fdc", options={"type": "fdc1"})
```

Vrátí `{"ok": true, "kind": "memext", "type": "luftner",
"changed": true, "requires_restart": false, "result_code": 0}`. Stav,
který už platí, se znovu neaplikuje (`changed: false`). Neznámá
varianta vrátí chybu se seznamem povolených hodnot.

`kind`, který není žádným z pevných druhů, se bere jako id rozšiřujícího
zařízení a ověří ho emulátor. Chyby: neznámé id, kolize s připojeným
zařízením (porty, MMIO rozsah, video háček), zařízení se nepodařilo
připojit, rozšiřující zařízení na této platformě nejsou (MZ-800,
MZ-1500). Podrobnosti: `emulator://docs/devices`.

### `emu_periph_detach` (sensitive)

Odpojí periferii za běhu. U `fdc` a `ide8` vybírá `options.type`
jednotku (výchozí `fdc0`, `master`), u `memext`, `qd`, `unicard` a `gide`
se ignoruje. Odpojení karty Unicard vrátí mechanikám, Quick Disku a RAM disku
obrazy podle nastavení.

```
emu_periph_detach(kind="fdc")
emu_periph_detach(kind="ide8", options={"type": "slave"})
```

### `emu_unicard_rkey` (sensitive)

Fronta vzdálených kláves karty Unicard s firmwarem uc3-0.37 (příkaz RKEY
9Ch). Na skutečné kartě ji plní příkaz `KEY` shellu karty; program na MZ,
který se karty na klávesy ptá, čte jeden kód na příkaz RKEY (zápis 9Ch na
port 50h, čtení portu 51h; prázdná fronta = 00h). Klávesnici MZ fronta
neovlivní.

Argumenty: `codes` (pole kódů 0..255 v pořadí, nejvýš 256 na volání; čísla
i jako text v hex), `clear` (true = nejdřív frontu vyprázdnit jako
`KEY CLR`), `expected_state_rev`, `on_history_change`. Fronta má 64 kódů;
kódy, které se nevejdou, se nepřijmou (`added` < `requested`). Bez `codes`
a bez `clear` jen vrátí stav fronty: to je čtení (příkaz JSONL
`unicard_rkey_status`), nic se nezaznamená, `state_rev` se nemění a v
odpovědi není, jde v každé pauze, při přehrávání i v minulosti historie;
`expected_state_rev` a `on_history_change` se u něj odmítnou. Reset MZ
frontu vyprázdní.

```
emu_unicard_rkey(codes=["0x41", "0x42", 13])
-> {"cleared": false, "requested": 3, "added": 3, "queued": 3,
    "capacity": 64, "state_rev": 812}
```

Chyby: karta není připojená, firmware frontu nemá (uc1-rev60, uc3-0.26),
neplatné kódy. Vložení je vstup stroje: záznam vstupů ho uloží (událost
`dbg` `unicard_rkey`) a přehraje; v pauze mezi hranicemi snímku ho záznam
odmítne. Fronta je ve snapshotu a v části `unicard` otisku stroje.
Podrobnosti: [devices/unicard.md](../devices/unicard.md).

### `emu_get_devices`

Jen čtení: seznam rozšiřujících zařízení jádra MZ-700 (volitelné karty
skutečného MZ-700) a jejich stav: `id` (`kind` pro `emu_periph_attach`),
`name`, `connected`, `ini_section` a `options` (typ, hodnota, výchozí,
`apply`, klíčová slova nebo rozsah), `ports`, `mmio` (adresy a stavy mapy
`mapped` / `dram`), `regions` (druh `device`), video háčky `video`
a sekundární výstupy `outputs`.

```
emu_get_devices()
-> {"platform_supported": true, "devices": [
     {"id": "pcg700", "name": "PCG-700 (HAL)", "connected": false,
      "ini_section": "PCG700", "options": [...], ...},
     {"id": "suc80", "name": "SUC 80-column kit", "connected": false, ...},
     {"id": "kp80", "name": "K&P 80 Column Card", "connected": false, ...,
      "outputs": [{"id": "kp80", "title": "K&P 80 Column Monitor",
      "width": 640, "height": 250}]}]}
```

Na MZ-800 a MZ-1500 je `platform_supported` false a `devices` prázdné.
Jádro MZ-700 má zařízení `pcg700` (PCG-700 od HAL,
[devices/pcg700.md](../devices/pcg700.md)), `suc80` (80sloupcový kit SUC,
[devices/suc80.md](../devices/suc80.md)) a `kp80` (80sloupcová karta K&P,
[devices/kp80.md](../devices/kp80.md)). Podrobnosti a úplný příklad:
`emulator://docs/devices`.

### `emu_device_screenshot`

Jen čtení: obraz vlastního video výstupu rozšiřujícího zařízení (druhý
monitor, například 80sloupcová karta K&P, výstup `kp80`). Nástroje
screenshotu výše ukazují jen obraz počítače. Obraz je poslední snímek,
který zařízení nakreslilo; v pauze se změna přes debugger nebo MCP
(`emu_io_write`, `emu_region_write`) překreslí hned.

| Parametr | Výchozí | Význam |
|----------|---------|--------|
| `output` | první výstup připojeného zařízení | id výstupu z `emu_get_devices` (`outputs[].id`) |
| `format` | `png` | `png`, nebo `indexed` = bajt na bod (index palety, řádky shora) a pole `palette` |
| `path` | - | zapsat PNG do souboru na disku serveru místo `data_b64` (jen `png`) |
| `want_data` | true | false = jen otisky a počty |

```
emu_device_screenshot(output="kp80", format="indexed", want_data=False)
-> {"available": true, "output": "kp80", "device": "kp80", "width": 640,
    "height": 250, "pixel_aspect": 0.52, "seq": 12,
    "image_sha256": "...", "lit_pixels": 1874, "format": "indexed",
    "byte_size": 160000, "palette": ["#000000", "#F0F0F0", "#33FF66",
    "#FFB000"]}
```

`image_sha256` je otisk obrazu RGBA (počítá se i barva fosforu),
`lit_pixels` počet bodů s nenulovým indexem palety, `seq` roste s každým
snímkem, který zařízení nakreslí. Odpojené zařízení vrátí
`{"available": false, "reason": ...}`; neznámý `output` je chyba.

### `emu_get_bus_map`

Jen čtení: mapa sběrnice Z80 (MZ-700, MZ-800, MZ-1500). Pro každý port
00h-0FFh a každou adresu okna MMIO 0E000h-0E0FFh vlastníci (čipy desky ze
statické tabulky platformy, na MZ-700 i rozšiřující zařízení z deskriptorů), směr, výstupní stupeň (`drive`:
`none` = sběrnici nikdy nebudí, `tristate`, `partial` s `drive_mask`,
`open_collector`, `unknown` = v bázi znalostí nedoloženo), přítomnost
a příznaky: `unmapped`, `dir_split`, `potential_conflict`,
`conflict_seen`, `ghost_seen`. Hlavička nese model sběrnice: politiku
kolize (`refuse` / `and` / `first`) a model nebuzené sběrnice (`bus_idle`
`latch` = poslední bajt přečtený z paměti, `const` = `bus_idle_value`);
obojí jsou klíče INI sekce `[DEVBUS]` nastavitelné přes
`emu_settings_set`. Hodnota nebuzené sběrnice je model emulátoru, na
skutečném HW neměřená.

| Parametr | Výchozí | Význam |
|----------|---------|--------|
| `include` | vše | některé z `ports`, `mmio`, `devices`, `activity` (čítače a poslední hodnoty, živé jen při otevřeném okně I/O Ports nebo Bus Map) |
| `only_mapped` | false | vynechat porty a buňky bez vlastníka |

```
emu_get_bus_map(include=["ports"], only_mapped=True)
-> {"platform": "mz700", "supported": true, "devbus_supported": true,
    "conflict_policy": "refuse", "bus_idle": "latch", "bus_idle_value": 255,
    "idle_byte": 112, "tracking_active": false, "mmio_mapped_now": true,
    "frame": 1234, "devbus": {"registered": 3, "connected": 1},
    "ports": [{"port": 112, "owners": [{"id": "kp80", "name": "K&P 80 Column Card",
      "kind": "devbus", "slot": 2, "dir": "rw", "drive": "tristate",
      "drive_mask": 255, "connected": true, "range": [112, 115]}],
      "flags": [], "conflict_hits": 0}, ...]}
```

`supported` je true na všech platformách (statická tabulka čipů desky),
`devbus_supported` (rozšiřující zařízení, politika kolize, `bus_idle`) jen
na jádře MZ-700. Podrobnosti
a recepty: `emulator://docs/bus_map`; protějškem v GUI je okno Bus Map
debuggeru ([debugger/bus-map.md](../debugger/bus-map.md)).

### `emu_bus_peek`

Jen čtení: přečte jednu adresu **bez vedlejších efektů** přes rezoluci
sběrnice: rozšiřující zařízení odpoví svými `peek` handlery, čipy desky
zrcadly registrů z katalogu I/O (porty) nebo peekem paměti (MMIO),
nebuzené bity doplní model nebuzené sběrnice. Právě jeden z `port`
(0-65535, dekód podle dolního bajtu) nebo `addr` (okno MMIO 0E000h-0E0FFh,
všechny platformy).

```
emu_bus_peek(port=0x72)   -> {"port": 114, "value": 128, "driven_mask": 255, "source": "devbus"}
emu_bus_peek(port=0x74)   -> {"port": 116, "value": 112, "driven_mask": 0, "source": "idle"}
emu_bus_peek(addr=0xE000) -> {"addr": 57344, "value": 255, "driven_mask": 255, "source": "board"}
```

`driven_mask` 0 = nikdo nebudí, `value` je model nebuzené sběrnice. Oproti
`emu_io_read` se ve stroji nic nezmění.

### Příklad workflow - vložení Quick Disk obrazu

```
# Připojit obraz pro zápis (přepne mechaniku na MZ-1F11, pokud je třeba)
emu_media_insert(slot="qd", path="/disks/cpm.mzq", ro=False)

# Ověřit stav slotu
emu_media_state()
```

## Hot-swap tools

Dvojice tools `emu_stop` + `emu_start` pro AI dev workflow: cyklus
stop -> rebuild mz800emu.exe -> start, bez restartu Claude Code
session a tedy bez ztráty AI kontextu. Oba tools jsou **pipe-only**
- v TCP režimu vracejí error, protože TCP attach jde proti živé
GUI session uživatele.

State preservation NENÍ automatický. AI klient si musí ručně uložit
stav před stop a obnovit ho po start:

```
emu_snapshot_save_buffer  ->  emu_stop  ->  (rebuild binary)
->  emu_start  ->  emu_snapshot_load_buffer
```

### `emu_stop` (sensitive, pipe-only)

Graceful shutdown emu child procesu. Wrapper `mcp_server.py` zůstává
naživu a drží MCP session s Claude klientem.

Response success:
```json
{"stopped": true, "transport": "pipe"}
```

Response error v TCP módu:
```json
{"error": "hot-swap requires pipe transport (current: tcp)"}
```

Argumenty: žádné.

### `emu_start` (sensitive, pipe-only)

Spawn nového emu child procesu. Counterpart `emu_stop` pro hot-swap.

Argumenty:
- `binary_path` (string, default ""): cesta k mz800emu.exe. Pokud
  prázdná, použije `MZ800EMU_EXE` env nebo default umístění vedle
  `mcp_server.py`.

Response success:
```json
{"started": true, "exe": "C:/.../mz800emu.exe", "commands": 65}
```

Pole `commands` udává počet tools v hello payload nového child
procesu (= pro AI klienta potvrzení, že nová binárka je živá).

Response error:
- `"hot-swap requires pipe transport"`
- `"emulator already running (call emu_stop first)"`
- `"mz800emu binary not found at ..."`

`emu_start` je **Python-only Tool** - emu binárka se nemůže spawnout
sama, jen wrapper má kontrolu nad subprocess lifecycle.

## HID input tools

Šest tools pro simulaci uživatelského vstupu - klávesnice + joystick.
Klíčové pro AI driven demos, automated testing a replay scenarios.

Press / release injekce probíhá přes **virtual keyboard matrix**,
která je paralelní k fyzické scan matrix. Z80 emulace AND-uje obě
matrix při čtení PORT B, takže virtual press se Z80 jeví jako reálná
klávesa držená uživatelem.

Klávesová jména (JEDNA tabulka sdílená nástroji `emu_input_send_key`,
`emu_input_send_keys` s `encoding=key_names`, `emu_input_press_key`,
`emu_input_release_key` a `emu_input_send_keys_with_delays`; bez ohledu na velikost písmen):

| Jméno / jména | Klávesa |
|---------------|---------|
| `RETURN`, `ENTER`, `CR` | CR (Enter) |
| `SPACE`, `TAB` (jen MZ-800), `BLANK`, `GRAPH`, `ALPHA` | klávesa stejného jména |
| `LIBRA` | `£` (= pozice SHIFT + DOWN_ARROW), `F9` = stejná pozice bez SHIFT |
| `INSERT`, `INS`, `INST` | INST |
| `DELETE`, `DEL`, `BACKSPACE` | DEL |
| `ARROW_UP`, `UP`, `CURSOR_UP` (obdobně `DOWN`, `LEFT`, `RIGHT`) | kurzorové klávesy (pohyb kurzoru) |
| `UP_ARROW`, `DOWN_ARROW` | znakové klávesy se šipkou (NE pohyb kurzoru) |
| `ESC`, `ESCAPE`, `BREAK`, `END` | ESC / BREAK |
| `CTRL`, `CONTROL`, `SHIFT` | modifikátory |
| `F1`..`F9` | funkční klávesy (`F6`-`F8` = `@`, `\`, `?`; `F9` = pozice LIBRA bez SHIFT, tj. DOWN_ARROW) |

Plus ASCII fallback (`"A"`, `"ASCII:A"`, ...). Názvy z
`emulator://docs/mz800_keyboard` (`CURSOR_*`, `INST`, ...) se akceptují jako
aliasy a starší názvy dál fungují. Neznámé jméno vrátí chybu
`Unknown key '<jméno>'. Closest valid names: ...` (u `send_keys` s
`key_names` a `send_keys_with_delays` selže celé volání ještě před odesláním
jakékoli klávesy).

Joystick state byte používá Sharp MZ standard:

- bit 0 = UP, 1 = DOWN, 2 = LEFT, 3 = RIGHT
- bit 4 = FIRE1, 5 = FIRE2
- bity 6-7 unused

MCP interface používá **active-HIGH** masku (0x01 = UP stisknuto).
Native HW state byte je active-LOW (0xFE = UP stisknuto). Bridge
konverze probíhá automaticky.

Výchozí držení klávesy (`frames` u `emu_input_send_key`, `frame_per_key`
u `emu_input_send_keys`) je 6 snímků (120 ms emulovaného času při 50 Hz
PAL); klávesu drženou 3 snímky zaváděcí nabídka MZ-800 a MZ-1500
v některých okamžicích nepřijme. Joystick (`frames`) a `hold_frames` mají
výchozí 3 snímky.
Maximum 600 snímků na jedno držení nebo mezeru jako safety proti AI freezi.

**Sémantika snímků emulace:** `frames`, `frame_per_key`, `hold_frames`
a `gap_frames` jsou **snímky emulace**, přesné při jakékoli rychlosti
emulace (normal, MAX SPEED, pomaleji než reálný čas např. se zapnutým
CDL). Celou sekvenci stisk / držení / uvolnění / mezera dostane vlákno
emulace a klávesy samo mačká a pouští na hranicích snímků. Emulátor
v pauze odehraje přesně délku sekvence a znovu se pauzne (jako
`emu_run(frames=N)`); běžící emulátor běží dál. `emu_input_send_keys`
nechává mezi klávesami 1 snímek bez stisku (opakovaná klávesa se tak
zaregistruje dvakrát). Znak, který potřebuje SHIFT (např. `*`, `+`,
malá písmena), stiskne SHIFT o snímek dřív než klávesu a obě pustí
naráz, v rámci stejného držení (při držení aspoň 2 snímky; délka
sekvence se nemění). Programy, které čtou sloupec SHIFT v jiném
okamžiku skenu než klávesu (např. K&P Disk BASIC), jinak občas dostaly
klávesu bez SHIFT. Odpověď nese
`emu_frames` (skutečně uplynulé snímky emulace), `complete`
a `interrupted` (`true` = sekvenci ukončil breakpoint, pauza nebo
reset; držená klávesa byla uvolněna). Při normální rychlosti trvá
sekvence reálný čas (50 snímků = 0,999 s, snímky běží podle krystalu).

Všechny HID tools nesou **WARNING** token v description - user
simulation může vyvolat nezamýšlené chování (= RUN+RETURN, BASIC
program přepsání, hra ovládaná AI v různých kontextech).

**Signalizace dosednutí kláves (`landing_verified`):** `emu_input_send_keys`
vrací `{"keys_sent": N, "keys_landed": N, "total_frames": N, "encoding": str,
"landing_verified": <bool>, "skipped": N}` (navíc `warning`, když se znaky
přeskočily, viz příklady níže). `keys_sent` počítá host-side injekce do
virtual matrix; `keys_landed` počítá, kolik z nich guest skutečně přečetl.
Dříve tool hlásil úspěch, i když guest klávesy spolkl (běžící program s
odpojenou ROM skenuje jen úzkou podmnožinu matice) - to bylo tiché selhání.
Nově je `landing_verified` skutečný readback: po dobu držení klávesy emulátor
sleduje čtení PPI Port B a flag je `true` jen tehdy, když guest během držení
skenoval sloupec dané klávesy (= opravdu ji přečetl), jinak `false`. Pokud
klávesa nedosedne, podržte ji déle (`frame_per_key`), ujistěte se, že je guest
na promptu, který skenuje klávesnici, nebo emulátor resetujte.

### Praktické příklady

**ASCII encoding** (= default, jednoduchý text + `\r` nebo `\n` pro
RETURN; dvojice `\r\n` napíše RETURN jednou). Znak, který klávesnice
nenapíše (např. řídicí znak jiný než CR nebo každý znak mimo ASCII), se přeskočí;
výsledek pak nese `skipped` (počet přeskočených znaků, přítomné i jako 0)
a `warning` `Skipped N character(s) that cannot be typed: U+010D, ...`
(jmenuje nejvýš 16 kódů). U `key_names` je `skipped` 0 (neznámé jméno je
chyba). Jedno volání napíše nejvýš 256 kláves (přeskočené znaky se
nepočítají, dvojice `\r\n` je jedna klávesa); zbytek textu se nenapíše,
`truncated` (přítomné i jako 0) je počet vynechaných znaků (u `key_names`
jmen) a `warning` nese `Text truncated: N character(s) after the first 256
keys were not typed` (u `key_names` `Text truncated: N key name(s) after
the first 256 keys were not sent`), s jiným varováním spojené přes `; `.
Delší text rozdělte do více volání:

```python
# Napsat "L" + Enter (= povel nahrání monitoru MZ-700 1Z-013A)
emu.call('input_send_keys', text="L\r", encoding='ascii',
         frame_per_key=3)

# BASIC program type-in (= multi-řádek)
emu.call('input_send_keys',
         text="10 PRINT \"HELLO\"\r20 GOTO 10\rRUN\r",
         encoding='ascii', frame_per_key=3)
```

**Key names encoding** (= JSON array string, explicit kontrola):

```python
import json
keys = ["G", "R", "A", "P", "H", "SPACE", "1", "RETURN"]
emu.call('input_send_keys', text=json.dumps(keys),
         encoding='key_names', frame_per_key=3)
```

**Modifier hold pattern** (= SHIFT + key):

```python
emu.call('input_press_key', key='SHIFT')   # hold SHIFT
emu.call('input_send_key', key='A', frames=3)  # press A while SHIFT held
emu.call('input_release_key', key='SHIFT')  # release SHIFT
```

**Joystick** (= bitmask game input):

```python
# Joystick port 0, UP + FIRE1 pro 5 framů
emu.call('input_send_joystick', port=0, state=0x11, frames=5)
```

**Timing-controlled sekvence** (= speedrun-style):

```python
# RIGHT drženo 30 snímků, 5 snímků nic, SPACE drženo 2 snímky
events = [
    {"key": "RIGHT", "hold_frames": 30, "gap_frames": 5},
    {"key": "SPACE", "hold_frames": 2},
]
emu.call('input_send_keys_with_delays', events=events)
# -> {"events_processed": 2, "total_frames": 37, "emu_frames": 37,
#     "complete": true, "interrupted": false}
```

Každý event je `{"key", "hold_frames" (default 3), "gap_frames" (default 0)}`;
event bez `key` se přeskočí.

### Reverse lookup tabulka kláves

Pro zjištění platných `key_names` pro konkrétní platformu načti:

```python
info = emu.call_resource('emulator://input/keyboard/matrix_info')
# vrátí { platform, keys: [{col, bit, name, ascii_char}], key_count }
```

Tabulka obsahuje aliasy (= `RETURN`/`ENTER`/`CR` ukazují na stejnou
pozici). Stejný `(col, bit)` se objevuje vícekrát pod různými jmény.

## Příklad použití z Claude Code

**Prompt:**

> Spusť emu, zapauzuj ho, podívej se na registry a vrať je.

**Co Claude udělá:**

1. `emu_status` -> ověří že je connected
2. `emu_pause` -> pauzne
3. `emu_get_registers` -> přečte registry
4. Vrátí uživateli formátovaný výpis registrů.

**Prompt:**

> Nastav breakpoint na 0x0000 a resetuj emu.

**Co Claude udělá:**

1. `emu_bp_add(addr=0)` -> přidá BP
2. `emu_reset` -> reset
3. `emu_run(frames=10)` -> emu pojede až narazí na BP nebo doběhne
   10 framů
4. `emu_status` -> reportne, jestli jsme na BP nebo doběhli framy

## BP advanced tools

Vrstva nad existujícími `emu_bp_add` / `emu_bp_list` / `emu_bp_remove`
přidává selektivní zápis polí BP a správu BP skupin (= hierarchie pro
seskupování breakpointů v UI).

### `emu_bp_create_with_init`

Atomický `breakpoints_add_auto(addr, name, parent)` + selektivní
`BP_UPDATE` pass v jediném DBGAPI safepointu. Klient nikdy neuvidí
částečně inicializovaný BP.

Args:

- `addr` (int) - počáteční Z80 adresa. UM_ADDR bit se přidá do
  `fields` implicitně, pokud chybí.
- `fields` (list[str]) - jména polí k aplikaci (subset
  `DBGAPI_BP_UM_*`). Validní názvy odpovídají maska bitům:
  `"enabled"`, `"auto_name"`, `"name"`, `"colors"`, `"parent"`,
  `"type"`, `"addr"`, `"addr_end"`, `"zone"`, `"bank_id"`,
  `"port"`, `"event_name"`, `"event_trigger"`, `"sp_threshold"`,
  `"expr"`, `"action"`, `"hit_count"`, `"skip_count"`,
  `"edge_triggered"`, `"addr_match_mode"`, `"addr_mask"`,
  `"port_match_mode"`, `"port_end"`, `"port_mask"`, `"port_mode"`,
  `"bank_match_mode"`, `"bank_id_end"`, `"bank_id_mask"`,
  `"bp_addr_space"`,
  `"sp_mode"`, `"sp_upper"`, `"im2_vector_filter"`,
  `"im2_vector_match_mode"`, `"im2_vector_addr_end"`,
  `"im2_vector_mask"`, `"im2_isr_filter"`,
  `"im2_isr_match_mode"`, `"im2_isr_addr_end"`, `"im2_isr_mask"`,
  `"im0_enabled"`, `"im1_enabled"`, `"im2_enabled"`,
  `"im0_rst_mask"`, `"irq_sig_source_mask"`,
  `"fwd_min_interval_ms"`, `"fwd_max_fires"`.
- `values` (dict) - map field name -> value. Hodnoty se použijí
  pouze pro pole zmíněná ve `fields`. String fieldy (`name`,
  `expr`, `action`, `event_name`) přijímají `None` jako clear.
  `name` bez `auto_name` ve `fields` vypne automatické jméno
  (`Addr: 0x....`, které se přejmenovává při každé změně adresy);
  `auto_name: true` ho vrátí. Platí i pro `emu_bp_update`.

Returns: JSON `{"id": int, "created": bool, "addr_hex": str,
"enabled": bool, "conflict_id": int}`. `id` = -1 při selhání.
`enabled` je stav po aplikaci všech polí; `enabled` z `fields` se
uplatní až nakonec, s výsledným typem a adresou. Breakpoint `PC_EXEC` na
adrese, kterou drží jiný zapnutý `PC_EXEC`, zůstane vypnutý: `conflict_id`
je ten breakpoint, odpověď nese `warning` a volání přesto uspěje. Pokud je `addr_end` nastaveno na jinou hodnotu než `addr`, ale
`addr_match_mode` není nastaven na `RANGE` (nový breakpoint začíná
v `SINGLE`), breakpoint se přesto vytvoří, hlídá jen `addr` a výsledek
nese navíc `warning`. Pro hlídání rozsahu uveď ve `fields` obě pole,
`"addr_end"` i `"addr_match_mode"` (hodnota `"RANGE"`).

Pole `fwd_min_interval_ms` a `fwd_max_fires` jsou per-BP override
rate-limitu forward akcí (snapshot / trace_save) - viz sekce
"Ochrana forward akcí (rate-limit + saturace)" níže.

### `emu_bp_set_parent`

Quick reparent BP do skupiny. Args: `id`, `parent_id` (-1 = root).
Returns: `{"updated": bool}`.

### `emu_bp_update`

Selektivní update polí existujícího BP. Args: `id` (BP ID),
`fields` (= jména polí), `values` (= map hodnot). Prázdný `fields`
seznam = no-op success. Returns: `{"updated": bool}`.

Stejně jako `emu_bp_create_with_init` přijímá i pole
`fwd_min_interval_ms` a `fwd_max_fires` pro per-BP override
rate-limitu forward akcí - viz sekce "Ochrana forward akcí
(rate-limit + saturace)" níže.

### Ochrana forward akcí (rate-limit + saturace)

Forward akce v BP skriptu, které zapisují na disk (snapshot,
trace_save), mají implicitní ochranu proti zahlcení emulátoru
a zaplavení disku, pokud BP "fajruje" velmi často:

- **Per-BP rate-limit.** `fwd_min_interval_ms` udává minimální
  prodlevu v ms mezi dvěma forward akcemi téhož BP; rychlejší
  opakování se tiše přeskočí. `fwd_max_fires` je tvrdý strop počtu
  úspěšných firů za session - po dosažení se BP sám zakáže. Obě pole
  jsou nastavitelná přes `emu_bp_create_with_init` / `emu_bp_update`
  (`fields: ["fwd_min_interval_ms", "fwd_max_fires"]`). Bez
  explicitního override platí globální default daný konfigurací.
- **Byte saturace.** Kumulativní byte-limit objemu zápisů z forward
  akcí (snapshoty a trace uložené akcemi a nahrávání trace kanálů, které
  akce spustila nebo ukládá) - po překročení prahu emulátor sám
  zapauzuje a vydá saturation event / warning s důvodem
  (`stopped_by: "bp_action_saturation"`). Trace spuštěný jen přes
  `emu_trace_start` nebo z GUI se nepočítá; hlídá ho vlastní
  `max_total_mb`, který zastaví nahrávání a emulace běží dál. Práh je
  konfigurovatelný.
- **Robustnost control-plane.** I když pokračující BP spustí těžkou
  forward akci, `pause`, `force_pause` a `get_state` se vyřídí hned po
  akci - emulátor se nezasekne. Akce může běžet uprostřed instrukce
  (MEM_W BP se vyhodnocuje před zápisem), proto ostatní příkazy (čtení
  registrů a paměti, zápisy, změny breakpointů) počkají na konec snímku
  nebo na pauzu a vidí konzistentní stav. Kdo chce při těžkých akcích
  měnit breakpointy, nejdřív zapauzuje.

### `emu_bpgrp_add`

Přidá novou BP skupinu. Args: `name`, `parent` (default -1).
Returns: `{"id": int}` (= -1 při cyklu / chybějícím parentu).

### `emu_bpgrp_remove`

Odebrání skupiny. Cascading delete / reparent dětí (BPs +
sub-skupin) řeší backend (`breakpoints.c`). Args: `id`. Returns:
`{"removed": bool}`.

### `emu_bpgrp_update`

Selektivní update polí skupiny. Args: `id`, `fields` (subset
`"enabled"` / `"name"` / `"colors"` / `"parent"`), `enabled`,
`name`, `bg_rgb`, `fg_rgb`, `parent`. Returns: `{"updated": bool}`.

## Stack analytics tools

Wrappery nad SP history ring bufferem (= sekvence SP hodnot
v čase) a definovanými stack regiony (= pojmenované rozsahy adres
s push/pop counters + watermark).

### `emu_stack_history_enable`

Zapnutí / vypnutí SP history recording. Disable navíc flushne
ring buffer (= další enable startuje s čistým stavem). Aktivační
flag se promítá do hot-path call site v `mzarch.c` (= zero
overhead při default OFF).

Args: `enabled` (bool). Returns: `{"enabled": bool}`.

### `emu_stack_history_reset`

Flush ring bufferu bez vypnutí recording flagu (např. před
sledováním konkrétní code path; okna zásobníku tuto akci nenabízejí).
Returns: `{"reset": true}`.

### `emu_stack_regions_add`

Přidá monitorovaný region. Args: `name` (max 31 znaků), `base`
(vrchol = nejvyšší addr), `limit` (dno; `base > limit`).
`stack_regions_add` odmítne neplatné jméno (jiné znaky než písmena,
číslice a `_`), jméno, které už má jiný region, `base <= limit`
a devátý region (nejvýš 8). Překryv rozsahu s jiným regionem
**nekontroluje**: překrývající se regiony přidat jdou, SP a čítače
push/pop se pak připisují prvnímu z nich v seznamu
a `emu_stack_regions_edit` u nich přijme jen rozsah, který se už
nepřekrývá (samotné přejmenování odmítne). Returns: `{"index": int, "added": bool}` (= -1 při
invalidu).

### `emu_stack_regions_edit`

Edit regionu na indexu. Args: `index`, `name`, `base`, `limit`.
Na rozdíl od `emu_stack_regions_add` odmítne i rozsah, který se
překrývá s jiným regionem (upravovaný region sám se nepočítá).
Při úspěchu resetuje watermark + push/pop counters (= staré stats
nesedí na nový rozsah). Returns: `{"updated": bool}`.

### `emu_stack_regions_remove`

Odebrání regionu. Args: `index`. Returns: `{"removed": bool}`.

### `emu_stack_regions_reset_watermark`

Reset watermark + push/pop counters jednoho regionu.
Konfigurační pole (name/base/limit) zůstávají. Args: `index`.
Returns: `{"reset": bool}`.

## Eventlog tools

Eventlog (= Event Viewer / TLOG) je ring buffer pro capture
chronologického streamu eventů (raster, IRQ ACK, IORQ IN/OUT,
MMIO R/W, GDG mode/banking/scroll/colors/video, PIO 8255 / CTC 8253
/ PIO Z80 events, PSG, FDC, MemExt, BP fire, user marks, atd.).
Klíčové pro AI klient analýzu emu chování bez nutnosti GUI Event
Viewer okna.

Filter: 64-bit bitmask per kategorie (= `en_EVENTLOG_CATEGORY`
v `eventlog.h`). Klient nastaví mask před start, pak emity respektují
filter.

### `emu_eventlog_start`

Bez params. Spustí recording (= následující emity v emu thread se
zapisují do ringu). Returns: `{"started": bool}`.

### `emu_eventlog_stop`

Bez params. Zastaví recording, content ringu zachován. Returns:
`{"stopped": bool}`.

### `emu_eventlog_clear` (sensitive)

Bez params. Vyprázdní ring buffer (= ztráta capture history). Returns:
`{"cleared": bool}`.

### `emu_eventlog_set_capacity` (sensitive)

Args: `capacity` (= požadovaná velikost ringu v eventech). Backend
clampuje na `[EVENTLOG_MIN_CAPACITY..EVENTLOG_MAX_CAPACITY]`
(= 10000..200000). Resize realokuje a discardne current content.

Returns: `{"capacity_after": int}` (= skutečně nastavená velikost po
clampu).

### `emu_eventlog_set_mask` (sensitive)

Args: `mask` (= 64-bit bitmask, bit i enable kategorii i). Akceptuje
**int** (= max 63 bitů kvůli signed gint64) nebo **hex string** (=
plný 64-bit rozsah včetně bitu 63, formát `"0xN..."` nebo `"N..."`,
podporuje `_` jako visual separator).

Returns: `{"mask_hex": "0xN..."}` (= 16-digit zero-padded hex string
pro unambiguous round-trip).

### `emu_eventlog_get_event`

Args: `idx` (= 0 = oldest, capacity-1 = newest). Pokud `idx >= count`:
`{"available": false, "idx": int}`. Jinak vrátí plný 24 B record:

```json
{
  "available": true, "idx": int,
  "pxclk_total": int,        // 64-bit pixel clock total since power-on
  "screens_total": int,      // 32-bit frame counter
  "pxclk_in_screen": int,    // 32-bit pixel clock pos v aktuálním framu
  "category": int,           // 8-bit en_EVENTLOG_CATEGORY
  "subtype": int,            // 8-bit category-specific subtype
  "pc": int,                 // 16-bit Z80 PC při emit
  "payload": int             // 32-bit category/subtype-specific data
}
```

Decoding `payload` per category je v `eventlog.h` (= klient si
mapping replikuje nebo dotáhne z knowledge base).

## Direct memory region tools

### `emu_regions_list`

Bez params. Enumerate všech fyzických paměťových regionů aktuální
architektury (= ekvivalent GUI Memory browser pro headless debug).

Returns:

```json
{
  "regions": [
    {"id": 0, "kind": "logical", "name": "Z80 view",
     "logical_base": 0, "size": 65536, "writable": true,
     "connected": true, "mapped_now": true},
    {"id": 1, "kind": "ram", "name": "User RAM (64 KB)",
     "logical_base": null, "size": 65536, ...},
    {"id": 2, "kind": "rom_lower", "name": "Monitor ROM (lower)",
     "logical_base": 0, "size": 4096, "writable": false, ...},
    {"id": 8, "kind": "memext_ram", "sub_id": 12,
     "name": "Memext RAM bank 12", "size": 4096, ...},
    ...
  ],
  "count": int,
  "layout_gen": int
}
```

`kind` enum: `logical, ram, rom_lower, rom_upper, cgrom, cgram_700,
vram_700_char, vram_700_attr, vram_phys_plane (sub_id 0..3),
pcg_1500 (sub_id 0..2), memext_ram, memext_flash, ramdisk_std,
ramdisk_pezik, prohibited_shadow, device` (`device` = paměť připojeného
rozšiřujícího zařízení MZ-700, `sub_id` = slot * 16 + index regionu, viz
`emu_get_devices`).

`sub_id` disambiguuje regiony stejného kindu (= plane index, bank
index, PEZIK instance).

Region `ram` ("User RAM (64 KB)") je 64 KB RAM tak, jak by ji viděl
CPU, kdyby byla RAM namapovaná v celém adresním prostoru (ROM a VRAM se
neuplatní). Bez Memextu je to vestavěná DRAM. Se zapojeným Memextem jsou
to banky Memextu, které jsou právě namapované, ne vestavěná DRAM (tu CPU
nevidí). Proto se může lišit od `memory/ram.bin` ve snapshotu `.mzs`,
který vždy obsahuje vestavěnou DRAM - podrobnosti v
`emulator://docs/memory_layout` (sekce o Memextu).

**Stabilita ID**: `id` je index do výčtu a platí, dokud se nezmění
sestava HW (RAMdisk, MemExt, PEZIK, načtení snapshotu s jinou
sestavou). `layout_gen` označuje rozložení výčtu a mění se při každé
jeho změně. `emu_region_read` a `emu_region_write` ho kontrolují: s `id`
ze staršího výčtu skončí chybou `stale region id: ...` a nic nečtou ani
nezapisují. Pro nová ID zavolej `regions_list` znovu. Kdo si chce adresu
pamatovat přes takové změny, ukládá `kind` a `sub_id`, ne `id`.

### `emu_region_read`

Raw no-side-effect read z konkrétního regionu (= bypass Z80 banking).
Žádný auto-inc latch, GDG RF dispatch ani IRQ trigger.

Args:
- `region_id` (= z poslední `regions_list` volání)
- `offset` (= byte offset v rámci regionu, 0..size-1)
- `length` (= 1..65536, clamp na region size pokud `offset+length > size`)
- `want_data` (bool, volitelný, default true) - false = jen hash
- `layout_gen` (int, volitelný) - `layout_gen` výčtu, ze kterého
  `region_id` pochází; výchozí je poslední `regions_list` kteréhokoli
  MCP klienta. Jiné rozložení vrátí chybu `stale region id: ...`.

Returns:
```json
{
  "region_id": int,
  "offset": int,
  "length": int,        // skutečně přečtená délka po clampu
  "sha256": "...",      // SHA-256 přečtených bajtů (64 hex, malá písmena)
  "data_b64": "..."     // base64-encoded raw bajty (ne s want_data=false)
}
```

Hlavní use case: AI klient v headless mode (= bez GUI access)
inspectuje fyzické paměti emu - ROM monitor content, VRAM bitmap
planes, MemExt banks. Reply 0007 v mzdos requests-to-emu-team
obsahuje příklady použití.

### `emu_region_write` (citlivý)

Raw zápis do fyzického regionu paměti (= mimo banking Z80), protějšek
`emu_region_read`.

Args:
- `region_id` (= z posledního volání `regions_list`)
- `offset` (= byte offset v rámci regionu, 0..size-1)
- `data_b64` (= base64 bajty, 1..65536 bajtů po dekódování; na konci
  regionu se zkrátí)
- `layout_gen` (int, volitelný) - jako u `emu_region_read`; s `id` ze
  staršího výčtu se nic nezapíše
- `expected_sha256` (string, volitelný) - podmíněný zápis: zapíše jen
  tehdy, když SHA-256 přepisovaných bajtů (po zkrácení na konci regionu)
  pořád odpovídá této hodnotě, např. `sha256` z `emu_region_read` nebo
  z okna regionu v `emu_state_observe`; jinak chyba `Precondition failed:
  memory changed (...)` a nic se nezapíše. Chyby ID, `layout_gen`
  a regionu jen pro čtení mají přednost.
- `want_hashes` (bool, volitelný) - hashe i bez podmínky

Vrací `{"region_id", "offset", "length", "written"}` - `length` je počet
skutečně zapsaných bajtů (po zkrácení), `written` = zapsal se aspoň
jeden bajt; s podmínkou nebo `want_hashes` navíc `before_sha256`
a `after_sha256`.

Regiony jen pro čtení (`memext_flash`, `prohibited_shadow`), odpojený
region nebo neplatný `region_id` / `offset` vrátí chybu parametrů
`region write failed: read-only, disconnected, or invalid
region_id/offset`. ROM regiony jsou zapisovatelné jako ladicí pomůcka:
úprava platí do nového nahrání ROM (např. po resetu), soubor ROM na disku
se nemění. Region `logical` (pohled Z80) zapisuje přes aktuální banking
s běžnými vedlejšími efekty (např. zápis do VRAM jde přes zápisový formát
GDG) - pro úpravu VRAM použijte fyzické regiony rovin. Změna VRAM se
ukáže v dalším snímku; GUI v pauze potřebuje překreslit.

### `emu_file_load_to_region` (citlivý)

Nahraje soubor do regionu paměti bez base64 na straně klienta (Python
složenina: čtení souboru + `emu_region_write`).

Args: `path`, `region_id`, `dest_offset` (výchozí 0), `src_offset`
(přeskočí N bajtů souboru, výchozí 0), `length` (počet bajtů, výchozí
-1 = do konce souboru).

Víc než 65536 bajtů je chyba (`length N > 65536; split into multiple
calls`) - velký soubor kopírujte po částech. Při úspěchu vrací odpověď
`emu_region_write` a navíc `src_file` a `src_offset`.

### `emu_file_save_from_region`

Uloží část regionu paměti do souboru (Python složenina: `emu_region_read`
+ zápis souboru) - výpisy ROM, zálohy ramdisku, raw VRAM.

Args: `path` (přepíše se), `region_id`, `src_offset` (výchozí 0),
`length` (výchozí 4096, max 65536).

Vrací `{"region_id", "src_offset", "length", "dest_file"}`; `length` je
počet skutečně uložených bajtů (na konci regionu se zkrátí).

## Memory search a Freeze Bytes tools

Hledání proměnných (cheat search, RAM search) v paměťových regionech:
životy, skóre, časovače nebo souřadnice se najdou zužováním množiny
kandidátních pozic ([Memory Search](../debugger/memory-search.md)).
Postup je v MCP dokumentu `emulator://docs/memsearch_workflow`.

Sezení drží kandidáty a tři vzorky prostoru: první vzorek hledání,
poslední a ten před ním. Vzorek pořizuje vlákno emulátoru - za běhu na
nejbližší hranici snímku, v pauze hned - pro celý prostor najednou.
Sezení MCP jsou oddělená od okna GUI; otevřených jich je nejvýš 8,
MCP server je při ukončení zavře.

### `emu_memsearch_start`

Argumenty:

- `space` (výchozí `"ram"`) - předvolba `ram` (User RAM 64 KB),
  `logical` (co CPU vidí teď, včetně ROM a VRAM), `vram` (VRAM 700 text
  / atributy a VRAM roviny MZ-800), `memext` (RAM banky MemExt),
  `ramdisk` (banky RAM disku STD a PEZIK), `all_writable` (vše z toho bez
  `logical`); nebo seznam `{"kind", "sub_id", "offset", "length"}` (druhy
  jako v `emu_regions_list`, `length` výchozí do konce regionu). ROM,
  CG-ROM ani FLASH se neprohledávají nikdy.
- `type` (výchozí `u8`) - `u8`, `s8`, `u16`, `s16`, `u24`, `s24`, `u32`,
  `s32`, `bcd` (packed, 2 číslice na bajt), `digits` (číslice na bajt).
- `width` - bajty pro `bcd` (1-4, výchozí 2) a `digits` (1-8, výchozí 4).
- `endian` - `le` (výchozí u čísel a BCD) nebo `be` (výchozí u číslic =
  pořadí tisku).
- `aligned` - jen offsety dělitelné šířkou.
- `digit_encoding` - `raw` (00h-09h), `ascii` (30h-39h), `display`
  (display kód Sharp MZ 20h-29h, výchozí); `leading_space` (výchozí true)
  čte mezery zleva (ASCII 20h, display kód 00h) jako nuly.
- `op`, `value`, ... - volitelný první filtr, jen porovnání s hodnotou.
- `allow_large` - povolí prostor nad 4 MiB (až 32 MiB).

Vrací `{"session_id", "space_size", "spans": [{"kind", "sub_id",
"offset", "length", "connected"}], "candidates", "step", "sample_frame",
"undo_depth", "redo_depth"}`.

### `emu_memsearch_filter`

Argumenty: `session_id`, `op`, `value`, `compare_to`, `value2`, `mask`,
`negate`, `sample` (výchozí true).

| `op` | Kandidát zůstane, když |
|------|------------------------|
| `eq`, `ne`, `lt`, `le`, `gt`, `ge` | hodnota je vůči referenci v daném vztahu |
| `between` | `value` <= hodnota <= `value2` |
| `inc`, `dec` | hodnota vůči referenci vzrostla / klesla |
| `inc_by`, `dec_by`, `changed_by` | změnila se přesně o `value` |
| `changed`, `unchanged` | změnila / nezměnila se |
| `mask_eq` | bity pod `mask` jsou stejné (jen celočíselné typy) |

`compare_to`: `value`, `previous` (výchozí u inc/dec/changed/...) nebo
`first`. Se `sample: true` se nový vzorek porovná s posledním, se
`sample: false` se poslední vzorek porovná s tím před ním. `negate`
podmínku obrátí; neplatná hodnota BCD nebo číslic vypadne vždy.
Aritmetika je bez přetečení (u8 z 00h na FFh není `dec_by 1`). Kandidáti
v regionu, který se odpojil, zůstávají beze změny.

Vrací `{"removed", "candidates", "step", "sample_frame", ...}`.

### `emu_memsearch_sample`, `emu_memsearch_undo`, `emu_memsearch_redo`

Nový vzorek bez filtrace / vrácení / znovuprovedení posledního kroku.
Undo vrací i referenční vzorky (filtr po undo porovná se správnou
předchozí hodnotou); vrácení startu nechá sezení bez vzorku
(`"started": false`).

### `emu_memsearch_list`

Argumenty: `session_id`, `offset` (pořadí prvního kandidáta), `limit`
(1-1000, výchozí 100). Položka:

| Pole | Význam |
|------|--------|
| `index`, `space_offset` | Pořadí kandidáta, pozice v prostoru hledání (pro `emu_memsearch_eliminate`) |
| `kind`, `sub_id`, `region_offset` | Buňka (pro `emu_freeze_add`, `emu_region_read`) |
| `cur`, `prev`, `first` | Dekódované hodnoty (null = neplatné BCD / číslice nebo odpojený region) |
| `cur_hex` | Bajty v pořadí adres |
| `connected` | Region byl při posledním vzorku připojený |
| `z80_addr` | CPU adresa (pro `emu_watch_add`), null u VRAM roviny, CG-RAM, PCG, RAM disku a nenamapované části MemExt |
| `bp_hint` | `{"addr", "fields", "values"}` pro `emu_bp_create_with_init`: MEM_W breakpoint v zóně `RAM` (User RAM), `VRAM_FB` (VRAM 700), `CPU_VIEW` (Logical, namapovaná část Luftner) nebo `MMEXT_BANK` s `bp_addr_space: "bank_offset"` (PEHU, banka = část / 2); u hodnoty širší než 1 bajt rozsah; null tam, kde write breakpoint buňku nezachytí |

### `emu_memsearch_eliminate`, `emu_memsearch_close`

`emu_memsearch_eliminate(session_id, space_offsets)` ručně vyřadí
vybrané kandidáty (jde vrátit). `emu_memsearch_close(session_id)`
uvolní sezení.

### `emu_freeze_add` (citlivý)

Argumenty: `kind`, `sub_id` (výchozí 0), `offset` a buď `value` (0-255),
nebo `bytes` (1-64 hodnot od `offset`). Bajty se zapisují zpět jednou za
emulovaný snímek (Freeze Bytes, nejvýš 256 bajtů): program svůj zápis
vidí až do konce snímku. Vrací `{"added", "frozen"}`.

### `emu_freeze_remove`, `emu_freeze_list`

`emu_freeze_remove(kind, offset, length, sub_id)` nebo
`emu_freeze_remove(all=True)` vrací `{"removed"}`; `emu_freeze_list`
vrací `{"count", "max": 256, "entries": [{"kind", "sub_id", "offset",
"value"}]}`, včetně bajtů zafrozených v GUI.

## Speed control tools

Ovládání tempa emulace (= ekvivalent GUI menu Speed). Hlavní use case:
nechat dlouhou operaci (boot ROM, cassette/disk load, dlouhý výpočet)
rychle proběhnout přes max speed (warp), pak zpět na 100 %. Změna tempa
je viditelná akce (= objeví se v Activity logu jako MCP akce).

Aktuální stav rychlosti se čte přes Resource `emulator://speed`.

### `emu_set_speed`

Nastaví emulační rychlost dle `mode`.

Args:
- `mode` (povinné): jeden z
  - `normal` - běh na 100 % (reálné tempo, vypne warp)
  - `custom` - běh na přesných `percent` % (vypne warp)
  - `max` - warp / unthrottled, co nejrychleji (zapne warp)
  - `step` - relativní úprava custom % o `step` (warp nemění)
- `percent` (default 100): cílové % pro `mode=custom` (1..4000, clamp v jádru)
- `step` (default 0): relativní delta pro `mode=step` (kladné rychleji,
  záporné pomaleji, 0 = no-op)

Returns:
```json
{
  "ok": true,
  "mode": "max",           // výsledný režim (max/custom/normal)
  "current_percent": 100,  // aktuální % po operaci
  "max_speed": true        // warp flag po operaci
}
```

Pozn.: `emu_run(frames=N)` čeká na N snímků; při max speed se frame
counter točí rychleji, takže blokující `emu_run` doběhne v kratším
wallclock čase (chování zůstává korektní, jen rychlejší).

### `emu_speed_step`

Convenience wrapper kolem `emu_set_speed(mode="step", step=delta)`.

Args:
- `delta`: relativní delta v % (kladné rychleji, záporné pomaleji)

Returns: stejný echo objekt jako `emu_set_speed`.

### Příklad workflow - warp přes boot

```python
emu_set_speed(mode="max")        # zapni warp
emu_run(frames=600)              # nech doběhnout boot/load rychle
emu_set_speed(mode="normal")     # zpět na 100 %
```

## CMT kazetové tools

Ovládání kazetové pásky Sharp MZ (CMT). Záměrně rozlišujeme dva
oddělené koncepty:

- **Reálná páska** (`emu_cmt_play`, `emu_cmt_play_paused`,
  `emu_cmt_stop`, `emu_cmt_pause`, `emu_cmt_eject`, `emu_cmt_record`)
  pohání cyklicky přesnou emulaci kazety. Program čte/zapisuje signál
  pásky přes standardní ROM rutinu Sharp, přesně jako fyzický hardware.
  Toto je přesná cesta a funguje s libovolným programem.
- **cmthack** (`emu_cmt_hack_set`, `emu_cmt_load_directly`) je
  ROM-patch zkratka (instant load): patchnutá ROM load rutina zkopíruje
  soubor pásky přímo do RAM a obejde signál pásky. Je rychlejší, ale
  funguje jen pro programy, které načítají přes patchnuté ROM vstupní
  body. V okně Virtual CMT je to režim načítání Direct.

Bloky pásky se ve všech nástrojích i v `emulator://periph/cmt/tape`
číslují od 0. Čísla a pozice bloků předávej jako celá čísla JSON.
Poznámky "řetězec nebo desetinné číslo je neplatný parametr" níže
popisují příkaz emulátoru (protokol JSONL); přes MCP server knihovna MCP
nejdřív shovívavě převede argumenty na typy parametrů nástroje
(pozorováno s balíčkem MCP pro Python 1.27): `true` se převede na 1,
`"2"` na 2 a `2.0` na 2, takže taková hodnota vybere blok místo chyby;
chybou argumentu (`isError` true) je tam jen hodnota, kterou nejde číst
jako celé číslo (např. `1.5` nebo `"abc"`).

Všechny tyto mění stav emulátoru (sensitive) a objeví se v Activity logu
jako MCP akce. Aktuální stav pásky, včetně `cmthack_enabled`
a `direct_save`, se čte přes resource `emulator://periph/cmt`.

Před přehráváním musí být páskový obraz nejdřív vložen přes
`emu_media_insert(slot="cmt", path=...)` nebo `emu_cmt_open`. Nahrávání
pásku nepotřebuje: bez ní nahrává do nové prázdné pásky.

Páska, kterou emulátor změnil (připojený záznam, nová páska, smazané,
přesunuté nebo importované bloky, změněná rychlost bloku, soubory
přidané přes `emu_cmt_tape_analyze`, informace o pásce zapsané přes
`emu_cmt_tape_info`, blok převedený přes `emu_cmt_tape_convert_block`), má
neuložené změny, dokud se neuloží přes `emu_cmt_save`: `modified`
v `emulator://periph/cmt/tape` je true. Nástroje, které pásku vysunou
(`emu_cmt_eject`, `emu_cmt_open`, `emu_cmt_new_tape`, `emu_media_insert`
a `emu_media_eject` se slotem `cmt`), se přesto provedou a vrátí
`warning` "Unsaved tape changes were discarded".

`emulator://periph/cmt/tape` pole `last_recording` = `{"serial": int,
"blocks": int, "mzf": int, "raw": int, "discarded": bool, "message":
str}` posledního nahrávání, které od startu emulátoru skončilo nebo se
zahodilo (null, žádné nebylo; vložení ani vysunutí pásky ho nesmaže). Nese i nahrávání ukončené samo
(`rec_autostop_s`, mez délky), které `emu_cmt_stop` nevrátí; `serial`
roste s každým výsledkem.

### `emu_cmt_play` (sensitive)

Spustí přehrávání reálné kazety (transport PLAY). No-op pokud není
vložena páska nebo přehrávání nelze v aktuálním stavu spustit.

Se zapnutým CMT hackem (`cmthack_enabled` v `emulator://periph/cmt`, režim
načítání Direct; nová konfigurace ho má zapnutý) příkazy motoru
emulovaného programu pásku nerozjedou ani nezastaví; okno Virtual CMT
v tomto režimu Play zakáže. Nástroj pásku přesto spustí a vrátí
`warning` (jen když volání pásku ze STOP opravdu spustilo; volání, které
nic neudělalo - bez pásky, páska už běží - varování nevrací):
`Direct loading (CMT hack) is on: a ROM load reads the tape block directly and the emulated program's motor commands do not start or stop the tape. To let the program drive the motor, stop the tape and call emu_cmt_hack_set(enabled=false); to run the tape regardless of the motor, call emu_cmt_pause(paused=false)`.

Returns: `{"ok": true, "action": "play"}`; se zapnutým CMT hackem navíc
`warning`, pokud volání pásku spustilo.

### `emu_cmt_play_paused` (sensitive)

Jako `emu_cmt_play`, ale se stojícím motorem (PLAY, `paused` true):
pásku rozjede příkaz motoru emulovaného programu (dělá
ho načítání ROM), takže stačí vlastní povel programu k načtení;
`emu_cmt_pause(paused=False)` motor rozběhne bez programu. Se zapnutým CMT
hackem stojící pásku příkaz motoru programu nikdy nerozjede (jen
`emu_cmt_pause(paused=False)`); výsledek nese stejné `warning` jako
`emu_cmt_play`.

Returns: `{"ok": true, "action": "play_paused"}`; se zapnutým CMT hackem
navíc `warning`, pokud volání pásku spustilo.

### `emu_cmt_stop` (sensitive)

Zastaví transport (PLAY nebo RECORD -> STOP). No-op pokud už zastaveno.
Bez vložené pásky transport také uvede do STOP. Zastavení, které ukončí
nahrávání, záznam dekóduje a připojí na konec pásky: bezchybný záznam ve
formátu ROM jako blok MZF, ostatní (jiný formát, chyba, zastavení
uprostřed) jako surový blok signálu. Kazetofon stojí na prvním novém
bloku; páska se nikdy nevysouvá.

Returns: `{"ok": true, "action": "stop"}`; po nahrávání navíc
`"recorded": {"blocks": <int>, "mzf": <int>, "raw": <int>, "message": <str>}`
(`message` např. `Recorded "NAME", 300 B` nebo `Recording could not be
decoded, stored as a raw block`).

### `emu_cmt_pause` (sensitive)

Zastaví (`paused=True`, default) nebo rozběhne (`paused=False`) motor
kazetofonu. V PLAY a RECORD má kazetofon jediný stav motoru (`paused` =
motor stojí, páska stojí); pozice pásky se nemění a páska pokračuje
z místa, kde stála. Stejný motor přepíná emulovaný program (každý jeho
příkaz motoru stav obrátí): pásku, kterou zastavil program, rozjede
`paused=False`, a pásku zastavenou tímto nástrojem rozjede příští příkaz
motoru programu. Zastavená páska (STOP) se s `paused=True` spustí
se stojícím motorem (jako `emu_cmt_play_paused`; se zapnutým CMT hackem ji
příkaz motoru programu nerozjede a výsledek nese stejné `warning` jako
`emu_cmt_play`); `paused=False` ve STOP nedělá nic.
`emulator://periph/cmt` ukazuje `paused` a `motor_on`.

Args:
- `paused` (default true): true = zastavit motor, false = rozběhnout.

Returns: `{"ok": true, "action": "pause"}`; `warning`, když `paused=True`
se zapnutým CMT hackem spustil zastavenou pásku.

### `emu_cmt_eject` (sensitive)

Zastaví transport (pokud běží) a vyjme vložený páskový obraz.
Zúžený ekvivalent `emu_media_eject(slot="cmt")`. Probíhající nahrávání
se zahodí (nic se nepřipojí ani nezapíše).

Returns: `{"ok": true, "action": "eject"}`; `warning` "Unsaved tape
changes were discarded", když páska měla neuložené změny nebo běželo
nahrávání.

### `emu_cmt_record` (sensitive)

Spustí nahrávání toho, co program zapisuje na výstup kazety, do vložené
pásky (bez pásky do nové prázdné). Vyžaduje stav STOP. Nahrávání startuje
v pauze; zapnutí motoru programem (dělá ho SAVE v ROM) nebo
`emu_cmt_pause(paused=False)` záznam rozběhne. Ukončí ho `emu_cmt_stop`
(viz tam). Nahrávání se samo zastaví po 4 hodinách nebo 16 000 000
hranách a volitelně po nastavené době ticha (INI `[CMT] rec_autostop_s`,
sekundy, 0-600, výchozí 0 = vypnuto; za běhu `emu_settings_set` s klíčem
`CMT/rec_autostop_s`).

CMT hack (režim načítání Direct) nahrávání neovlivní: i se zapnutým
hackem příkaz motoru programu nahrávání rozjíždí a zastavuje a SAVE se do
pásky nahraje, rutinami ROM i vlastní ukládací rutinou programu (při
nahrávání patch Direct Save v ROM není); nástroj nevrací `warning`.
S `path` se nahraný SAVE z ROM zapíše i do souboru. Bez tohoto nástroje
se SAVE z ROM v režimu Direct uloží hned jako nový blok MZF na konec
pásky, když je `direct_save` v `emulator://periph/cmt` true.

Args:
- `path` (optional): soubor zapsaný po zastavení: `.wav` = záznam jako
  WAV 44,1 kHz, `.tmz`, `.tzx`, `.mzt`, `.mzf`, `.m12` = uložení celé
  pásky (jako `emu_cmt_save`). Když se nic nenahrálo, nic se nezapíše.
  Cesta musí být zapisovatelná.

Returns: `{"ok": true, "path": <str nebo null>}`. Selže (`error`) mimo
STOP, u nezapisovatelné cesty nebo nepodporované přípony.

### `emu_cmt_save` (sensitive)

Uloží vloženou pásku do souboru. Formát určuje přípona: `.tmz` / `.tzx`
= celá páska (páska s bloky MZ uložená jako `.tzx` zůstane ve formátu
TMZ, s varováním), `.mzt` = soubory MZF všech bloků (každý blok musí nést
MZF), `.mzf` / `.m12` = páska s jediným blokem MZF. Soubor se nahradí
atomicky: při jakékoli chybě zůstane starý soubor celý a páska si
neuložené změny ponechá. Po úspěchu páska patří k souboru a `modified` je
false. Při záznamu i přehrávání vstupů se odmítne.

Co `.mzt` neudrží: pauzy mezi bloky (po otevření 1000 ms), blok s výchozí
rychlostí za blokem s vlastní rychlostí (po otevření má vlastní rychlost
1:1), poměr rychlosti (uloží se jako délky pulzů UniCMT, po otevření vlastní
pulzy), rychlost prvního bloku jiného než 1:1 a bloku 2:1 CP/M (varování
`Speed of block N cannot be stored in MZT`).

Args:
- `path` (optional): výstupní soubor; bez něj dosavadní soubor pásky
  (nová páska bez souboru cestu potřebuje).

Returns: `{"ok": true, "path": <str>, "message": <str>}`, s `warning`,
když něco nešlo uložit, nebo chyba (např. `Tape has no file name`, `Tape
contains blocks that cannot be stored as MZT`).

### `emu_cmt_export_block` (sensitive)

Exportuje jeden blok vložené pásky: `.mzf` / `.m12` = soubor MZF, který
blok nese (chyba u bloku bez MZF, např. surového záznamu), `.wav` = signál
bloku jako WAV 44,1 kHz rychlostí, kterou by teď hrál. Páska, její pozice
ani `modified` se nemění.

Args:
- `block` nebo `block_id` (jedno z nich povinné, ne obě): číslo bloku od 0 jako celé číslo JSON (řetězec nebo desetinné číslo je neplatný parametr); `block_id` je jméno, které používají ostatní nástroje pásky.
- `path` (required): výstupní soubor.

Returns: `{"ok": true, "block": <int>, "block_id": <int>, "path": <str>,
"message": <str>}` (`block` a `block_id` nesou totéž číslo) nebo chyba
(blok mimo rozsah, blok bez MZF, nepodporovaná přípona, `block`
i `block_id` naráz).

### `emu_cmt_new_tape` (sensitive)

Vysune vloženou pásku (probíhající nahrávání se zahodí) a vloží novou
prázdnou pásku bez jména souboru. Nahrává se do ní přes `emu_cmt_record`
a uloží se přes `emu_cmt_save(path)`. Záznam vstupů ji zaznamená jako
vysunutí.

Returns: `{"ok": true}`; `warning` "Unsaved tape changes were discarded",
když dosavadní páska měla neuložené změny nebo běželo nahrávání.

### `emu_cmt_hack_set` (sensitive)

Zapne nebo vypne cmthack ROM patch (instant tape load). NENÍ reálná
páska - viz poznámka výše.

Platí pravidla položky hlavního menu "Use CMT Hack", která sdílí
i přepínač Loading okna Virtual CMT: patch se mění jen při zastavené
pásce; při PLAY, v pauze a při nahrávání nástroj vrátí chybu `tape is
not stopped` a nic se nezmění. Požadavek, který nic nemění (patch už je
v požadovaném stavu), projde v každém stavu. Vypnutí patche zapomene, co
z pásky načetl (hlavičku bez těla, dosažený konec pásky). CPU boost se
nemění. Jen přepínač okna navíc nedovolí Direct, když aktuální blok
pásky nenese soubor MZF; nástroj blok nekontroluje. Zapnutí s ROM, která
patch nepodporuje (MZ-800 Willy, MZ-1500 MZ-NEWMON, uživatelská ROM
nastavená bez hacku), je chyba `The selected ROM does not support the CMT hack` a nic se
nezmění (okno tehdy do Direct také nepřepne). Při záznamu a přehrávání
vstupů se odmítne. Se zapnutým nastavením `CMTHACK/direct_save` (výchozí)
patch mimo nahrávání zahrne i ukládací a ověřovací rutiny ROM: SAVE z ROM
se hned uloží jako nový blok MZF na konec pásky a VERIFY z ROM porovná
paměť s aktuálním blokem (`direct_save` v `emulator://periph/cmt`).

Args:
- `enabled` (required): true = nainstaluj ROM patch, false = odeber.

Returns: `{"ok": true, "installed": <bool>}` echo stavu patche po
operaci.

### `emu_cmt_load_directly` (sensitive)

Totéž co "Load directly" v seznamu bloků okna Virtual CMT: vybere blok
a přepne režim načítání do Direct jedním krokem, vše nebo nic. Deck musí
stát a blok musí nést soubor MZF; pak se blok stane aktuálním blokem
a zapne se cmthack s vypnutým CPU boost. Je-li cmthack už zapnutý, změní
se jen blok (CPU boost zůstane). Příští nahrávání z ROM vezme tento blok
okamžitě. Při záznamu a přehrávání vstupů se odmítne.

Args:
- `block_id` (required): číslo bloku od 0 jako celé číslo JSON (řetězec, desetinné nebo záporné číslo je neplatný parametr).

Returns: `{"ok": true, "block_id": <int>, "mode_changed": <bool>,
"installed": <bool>, "current_block": <int>}` (`mode_changed` false =
cmthack už byl zapnutý), nebo chyba: `No tape inserted`, `tape is not
stopped`, `Block N does not exist`, `Block N does not contain an MZF
file` (řídicí, surové a ZX bloky a blok souboru, ze kterého MZF sestavit
nejde - `size` null v `emulator://periph/cmt/tape`), `Block N cannot be
opened`, `The selected ROM does not support the CMT hack` (s ROM bez podpory
patche; nezmění se nic, ani blok a CPU boost).

### Příklad workflow - nahrávání výstupu reálné pásky

```python
emu_cmt_new_tape()                 # prázdná páska (nepovinné: nahrává se i bez pásky)
emu_cmt_record()                   # zahájí nahrávání (startuje v pauze)
# ... program ukládá (SAVE v ROM si motor zapne sám) ...
emu_cmt_stop()                     # dekóduje a připojí; výsledek v "recorded"
emu_cmt_save(path="out.tmz")       # uloží celou pásku
emu_cmt_export_block(block=0, path="prog.mzf")  # nebo jen program
```

### `emu_cmt_set_speed` (sensitive)

Nastaví výchozí rychlost virtuální kazety: poměr vůči 1200 Bd, nebo
vlastní délky pulzů. Přijímá string klíč nebo en_CMTSPEED int: `1:1` (1),
`2:1` (2), `2:1_cpm` (3), `3:1` (4), `3:2` (5), `7:3` (6), `8:3` (7),
`9:7` (8), `25:14` (9), `custom` (10 = dříve uložené vlastní délky
pulzů). Místo `speed` lze předat `pulses_us` = `[long_high, long_low,
short_high, short_low]` v µs (dlouhý pulz = bit 1, krátký = bit 0), každá
délka v (0, 65535]; pořadí odpovídá hlavičce CMTSPEED zařízení UniCMT
(UniCMT 3x = `[156, 164, 80, 92]`). Délky se uloží (i do konfigurace)
a výchozí rychlost se přepne na `custom`. Mění výchozí rychlost; per-blok
override viz `emu_cmt_tape_set_block_speed`. Odráží se v `cmtspeed`,
`default_pulses_us` a `custom_pulses_us` v `emulator://periph/cmt`.

Args:
- `speed` (optional): poměr string ("2:1") nebo int (2).
- `pulses_us` (optional): 4 délky pulzů v µs (místo `speed`).

Returns: `{"ok": true, "property": "speed", "value": <int>}`, pro
`pulses_us` `{"ok": true, "property": "custom_pulses", "pulses_us": [...]}`.

### `emu_cmt_set_polarity` (sensitive)

Nastaví volbu Invert WAV signal (do verze 2.0.9 vedenou jako zadní DIP
přepínač CMT Polarity; je to vlastnost nahrávky, ne přepínač počítače).
Obrací signál
bloků importovaných ze souboru WAV (`type` 0); ostatní bloky ani
nahrávání neovlivní. Odráží se v `polarity_inverted`.

Args:
- `inverted` (required): true = invertovaná, false = normální.

### `emu_cmt_set_external_recorder` (sensitive)

Přepíná mezi vestavěným kazetofonem (výchozí) a externím magnetofonem
na konektorech READ / WRITE. S externím magnetofonem program motor
neovládá: páska se pohybuje jen podle `emu_cmt_play`, `emu_cmt_pause`,
`emu_cmt_stop` a `emu_cmt_record` (blok zastavení pásky ji zastaví dál)
a nahrávání běží hned. Program dál přepíná klopný obvod motoru a čte ho
na PC4 v každém stavu decku; `motor_on` je pak tento klopný obvod a zda
páska stojí, říká jen `paused`. Pro načítání s CMT hackem se nic nemění.
Odráží se v `external_recorder`; při záznamu a přehrávání vstupů se
odmítne.

Args:
- `enabled` (required): true = externí magnetofon, false = vestavěný kazetofon.

### `emu_cmt_set_sw4` (sensitive)

Nastaví zadní DIP přepínač 4, polaritu externího magnetofonu. Účinek má
jen se zapnutým externím magnetofonem (`emu_cmt_set_external_recorder`):
v poloze OFF je úroveň, kterou program čte na PC5, obrácená u všech druhů
bloků. ON (výchozí) neobrací. Na vestavěný kazetofon, na zapisovaný
signál ani na načítání s CMT hackem nepůsobí. Změřeno na MZ-800: SW4 ON
a kladný vzorek WAV na konektoru READ se čte jako PC5 = 1; s SW4 OFF
se tatáž páska čte obráceně (změřeno). Odráží se
v `sw4_on` a `read_inverted`; při záznamu a přehrávání vstupů se odmítne.

Args:
- `on` (required): true = poloha ON, false = OFF.

### `emu_cmt_set_cpu_boost` (sensitive)

Zapne/vypne CPU boost během transportu pásky (= běh na maximální
rychlosti pro rychlé dlouhé loady). Odráží se v `cpu_boost`.
Uživatelská preference: načtení snapshotu ji neobnovuje (snapshot ji
kvůli starším verzím emulátoru dál obsahuje).

Args:
- `enabled` (required): true = boost, false = reálný čas.

### `emu_cmt_set_mzfsize_check` (sensitive)

Zapne/vypne kontrolu velikosti MZF při otevření souboru pásky: soubor
`.mzf` / `.m12` delší, než říká jeho hlavička (velikost souboru
z hlavičky + 128 bajtů), zapíše řádek do výstupu emulátoru a okno
emulátoru nabídne opravu souboru v dialogu. Soubor se otevře tak jako
tak; nic se neodmítá. Stejná kontrola proběhne, když cmthack nahrává
soubor MZF vybraný v jeho dialogu souboru; jiné soubory pásky se
nekontrolují. Odráží se
v `mzfsize_check`.

Args:
- `enabled` (required): true = kontrolovat při otevření, false = přeskočit.

### `emu_cmt_open` (sensitive)

CMT-specifický open souboru podle přípony (.mzf/.mzt/.wav/...). Na rozdíl
od `emu_media_insert(slot="cmt")` umí přes `play_immediately` rovnou
spustit přehrávání (= jeden round trip místo open + play). Reálná páska,
ne cmthack.

Args:
- `path` (required): cesta k CMT souboru (přípona vybírá backend).
- `play_immediately` (default false): spustit přehrávání po openu.

Returns: `{"ok": true, "path": <str>, "playing": <bool>, "state": <str>,
"paused": <bool>}`. `playing`, `state` (`"stop"` / `"play"` / `"record"`)
a `paused` hlásí skutečný stav transportu po operaci (stejný význam jako
v `emulator://periph/cmt`); `playing` je true jen pro PLAY bez pauzy. Pokud
byl požadován `play_immediately`, ale páska po operaci nehraje, výsledek
obsahuje navíc `warning`; se zapnutým CMT hackem přidá `play_immediately`
varování `emu_cmt_play`, jen když páska opravdu hraje (víc varování
spojuje `; `).

Nový soubor se nejdřív načte a ověří: soubor, který nejde otevřít (chybí,
je poškozený nebo nepodporovaný), vrátí chybu a vloženou pásku, její
neuložené změny i probíhající nahrávání nechá beze změny. Úspěšné
otevření, které zahodilo neuložené změny nebo nahrávání, začne `warning`
textem "Unsaved tape changes were discarded".

### `emu_cmt_tape_seek` (sensitive)


Seek na blok pásky. Funguje u každé vložené pásky, i u samostatného
.mzf nebo .wav (páska s jedním blokem). Řídicí blok (`type` 5) ani blok,
který přehrávač neumí přehrát, otevřít nejde; při nahrávání seek také
selže. Stav transportu (STOP, PLAY, pauza) se nemění; při přehrávání
i v pauze hraje blok od začátku, ve STOP začne odtud příští PLAY.
S CMT hackem vezme příští nahrávání z ROM MZF tohoto bloku. Vyžaduje
naloženou pásku. Seznam bloků viz `emulator://periph/cmt/tape`.

Args:
- `block_id` (required): index bloku (0-based) jako celé číslo JSON (řetězec nebo desetinné číslo je neplatný parametr).
- `position_ms` (optional): pozice uvnitř bloku v milisekundách od jeho začátku (celé číslo 0 až 2147483647), jako převíjení na magnetofonu. Blok pak pokračuje od tohoto času místo od začátku. Jde jen se stojící páskou: ve STOP (platí pro příští PLAY) nebo v PLAY se stojícím motorem (`paused` true). Při běžící pásce se odmítne celé volání a blok se nezmění. Pozice za koncem bloku znamená jeho konec.

Returns: `{"ok": true, "block_id": <int>}`, s `position_ms` navíc
`"position_ms": <int>`. Při chybě (bez pásky, blok mimo rozsah, blok,
který nejde otevřít, `position_ms` při běžící pásce) chyba; páska
i transport zůstanou beze změny.

### `emu_cmt_tape_step` (sensitive)

Tlačítka Next block, Previous block a Rewind decku okna Virtual CMT.
Řídicí a informační bloky a bloky, které přehrávač neumí přehrát, se
přeskočí (`playable` false v `emulator://periph/cmt/tape`). "next"
a "prev" zachovají transport: hrající páska přehraje nový blok od
začátku, páska v pauze zůstane v pauze. "start" otevře první přehratelný
blok pásky beze změny transportu (jako `emu_cmt_tape_seek`). Funguje
i v režimu načítání Direct (vybere blok, který vezme příští nahrávání
z ROM). Záznam vstupů ho zaznamená jako tlačítka decku; při přehrávání
vstupů se krok provede (okno tlačítka tehdy zakáže) a přehrávání se
odchýlí, stejně jako u `emu_cmt_tape_seek`.

Args:
- `direction` (required): `"next"`, `"prev"` nebo `"start"` (jiná hodnota nebo typ je neplatný parametr).

Returns: `{"ok": true, "direction": <str>, "block_id": <int>}`
(`block_id` = aktuální blok po kroku), nebo chyba, deck beze změny:
`No tape inserted`, `The tape is empty`, `Not available while
recording`, `The tape has no playable block`, `There is no playable
block after this one` / `before this one`.

### `emu_cmt_tape_set_block_speed` (sensitive)

Per-blok rychlost (JEN cmt speed, žádné další parametry).
`speed` přijímá stejné klíče poměrů / int 1..9 jako `emu_cmt_set_speed`,
`pulses_us` vlastní délky pulzů bloku (jen MZ bloky, blok pak má
`speed` 10). Vyžaduje naloženou pásku. Rychlost platí od příštího
otevření bloku (přechod na blok při přehrávání, `emu_cmt_tape_seek`);
právě otevřený blok se nemění. Skutečná změna rychlosti označí pásku
jako `modified`; uložení pásky (.tmz, .tzx, .mzt) zapíše blok jeho novou
rychlostí.

Bloky za hlavičkou CMTSPEED (UniCMT) v páskách `.mzt` mají vlastní
rychlost z hlavičky už po otevření pásky; samotná hlavička se nepřehrává
a ve výpisu bloků není. Výpis `emulator://periph/cmt/tape` hlásí u bloku
`block_speed` ("default" / "set" / "none") a efektivní `pulses_us`.

Args:
- `block_id` (required): index bloku (0-based) jako celé číslo JSON (řetězec nebo desetinné číslo je neplatný parametr).
- `speed` (optional): poměr string ("2:1") nebo int (2).
- `pulses_us` (optional): 4 délky pulzů v µs (místo `speed`).

Returns: `{"ok": true, "block_id": <int>, "speed": <int>}` (u
`pulses_us` navíc `"pulses_us": [...]`).

### Příklad workflow - multi-blok páska

```python
# viz emulator://periph/cmt/tape pro container_type a seznam bloků
emu_cmt_open(path="tape.mzt")
emu_cmt_tape_seek(block_id=2)       # vyber třetí program
emu_cmt_play()
emu_cmt_tape_step(direction="next") # další přehratelný blok, řídicí bloky se přeskočí
emu_cmt_stop()                      # Load directly potřebuje zastavený deck
emu_cmt_load_directly(block_id=4)   # vyber blok 4; příští nahrávání z ROM ho vezme okamžitě
```

### Úpravy pásky

`emu_cmt_tape_delete_blocks`, `emu_cmt_tape_move_block`
a `emu_cmt_tape_import` mění pásku v paměti (soubor se změní až přes
`emu_cmt_save`). Fungují jen s deckem ve STOP (jinak chyba `tape is not
stopped`), ne při nahrávání a ne během záznamu vstupů (při záznamu se
odmítnou, při přehrávání selžou). Chyba nechá pásku beze změny. Po každé
úpravě se posunou čísla následujících bloků: `emulator://periph/cmt/tape`
přečtěte znovu. Každá úprava označí pásku jako `modified`; importované
bloky jsou `unsaved` (pole bloku v `emulator://periph/cmt/tape`), přesun
a mazání příznak ostatních bloků nemění, uložení ho smaže. Deck zůstane
na bloku, na kterém stál (od jeho začátku); byl-li ten blok smazán, na
bloku, který zaujal jeho místo, nebo na posledním. Blok vlastního
profilu emulátoru s nulovou pauzou, za který se importem nebo přesunem
dostane jiný blok, dostane pauzu 1000 ms.

### `emu_cmt_tape_delete_blocks` (sensitive)

Smaže bloky. Všechna čísla platí pro pásku před smazáním; libovolné
pořadí, bez opakování.

Args:
- `block_ids` (required): seznam čísel bloků (0-based).

Returns: `{"ok": true, "deleted": <int>, "count": <int>,
"current_block": <int>}` (`count` = zbylé bloky, `current_block` -1 =
žádný) s `warning` "The tape clock setting now applies to different
blocks; check their speed.", když blok MZ File (0x46) teď hraje jiným
taktem CPU (smazaný blok informací o stroji 0x43), nebo chyba (např.
`tape is not stopped`, `Block 7 does not exist`, prázdný nebo opakující se
seznam).

### `emu_cmt_tape_move_block` (sensitive)

Přesune jeden blok tak, aby skončil na pozici `to` (0 = první, počet - 1
= poslední). Přesun bloku na vlastní místo nic nezmění. Obě čísla musí být
celočíselné hodnoty JSON (řetězec jako `"1"`, desetinné číslo nebo bool je
neplatný parametr).

Args:
- `block_id` (required): číslo bloku (0-based).
- `to` (required): pozice po přesunu (0-based).

Returns: `{"ok": true, "block_id": <int>, "to": <int>, "count": <int>,
"current_block": <int>}` se stejným `warning`, když blok MZ File teď hraje
jiným taktem CPU (přesunutý blok informací o stroji 0x43 nebo blok
přesunutý přes něj), nebo chyba (např. `Target position 5 is out of
range (0 to 1)`).

### `emu_cmt_tape_import` (sensitive)

Vloží všechny bloky souboru (.mzf, .m12, .mzt, .tap, .wav, .tmz, .tzx;
převede se jako při `emu_cmt_open`) před blok `at`, nebo na konec. Bez
pásky vznikne nová páska (`new_tape` true), jen když `at` chybí, je null
nebo -1; s pozicí 0 a vyšší je bez pásky chyba `no tape in the deck`.
Velký WAV se převádí synchronně (emulace čeká).

Args:
- `path` (required): soubor.
- `at` (optional): pozice prvního importovaného bloku (0-based,
  0 .. počet) jako celé číslo JSON; vynechané, null nebo -1 = na konec.
  Řetězec, desetinné číslo nebo bool je neplatný parametr.

Returns: `{"ok": true, "path": <str>, "at": <int>, "imported": <int>,
"count": <int>, "current_block": <int>, "new_tape": <bool>}`, s `warning`
u varování importu, nebo chyba (`Can't import <cesta>: <důvod>`
u chybějícího, poškozeného, prázdného nebo nepodporovaného souboru).

### `emu_cmt_export_tape` (sensitive)

Zapíše celou pásku do souboru `.wav` (44,1 kHz, 8 bit mono) tak, jak ji
přehraje přehrávač: bloky a pauzy, smyčky, skoky, volání, bloky s vlastní
rychlostí touto rychlostí. Bloky, které přehrávač neumí přehrát, se
přeskočí s varováním; páska delší než 4 hodiny je chyba. Páska, její
pozice ani `modified` se nemění; funguje v každém stavu transportu
i během záznamu vstupů. Rozpracované nahrávání v exportu není (k pásce
se připojí až při zastavení nahrávání); nejdřív ho zastavte. Soubor se
nahradí atomicky. Celý signál pásky se při exportu drží v paměti
a emulace čeká, dokud export neskončí.

Args:
- `path` (required): výstupní soubor s příponou `.wav`.

Returns: `{"ok": true, "path": <str>, "message": <str>}` s `warning`,
když se bloky přeskočily, nebo chyba (např. `The tape is empty`, jiná
přípona).

### Příklad workflow - sestavení pásky

```python
emu_cmt_stop()
emu_cmt_tape_import(path="loader.mzf")        # prázdný deck: nová páska
emu_cmt_tape_import(path="game.mzt")          # připojí se na konec
emu_cmt_tape_move_block(block_id=2, to=1)     # změna pořadí
emu_cmt_tape_delete_blocks(block_ids=[3])     # vyřazení bloku
emu_cmt_save(path="assembled.tmz")
emu_cmt_export_tape(path="assembled.wav")
```

### Nástroje nad páskou

Čtecí varianty (`emu_cmt_tape_analyze` bez `apply`, `emu_cmt_tape_info`
bez `set`, `emu_cmt_tape_check`) fungují v každém stavu i během záznamu
vstupů; nevracejí `state_rev` a `expected_state_rev` odmítnou. Varianty,
které pásku mění (`apply` "add" / "replace", `set`,
`emu_cmt_tape_convert_block`), se řídí pravidly úprav pásky (deck ve STOP,
ne během záznamu vstupů, vše nebo nic, čísla bloků se posunou, `modified`
a `unsaved`) a vracejí `state_rev`. V příkazech emulátoru musí být čísla
čísly JSON a volby bool JSON; cokoli jiného je neplatný parametr.
`warning` patří jen k volání, které ho vrátilo.

### `emu_cmt_tape_analyze` (sensitive)

Najde soubory pásky v surovém bloku signálu (TZX 0x18: otevřený nebo
importovaný WAV, záznam, který emulátor nedekódoval). Analýza běží
synchronně: emulace čeká, okno emulátoru dál kreslí. Mez doby není; po
zhruba 610 s emulátor odpoví `Emulator busy` a výsledek není znám (před
opakováním `apply` znovu přečtěte `emulator://periph/cmt/tape`). Každý
soubor je řádek (`kind` "file"), signál
bez souboru o 64 a více pulzech je řádek `kind` "unknown". Přidat jde
soubor se správným součtem hlavičky i těla (`result` "addable") nebo
opravený zapnutou volbou opravy ("addable_repaired"), je-li jeho `format`
"NORMAL" (standardní formát Sharp), "CPM-CMT", "TURBO", "FASTIPL",
"CPM-TAPE" nebo "BSD"; pole řádku `profile` jmenuje profil zapisovače,
který blok sestaví (blok jiného formátu než NORMAL vyrobí profil znovu,
časování nahrávky se nezachová). Soubor s chybou součtu nebo neúplný
zůstává surový ("stays_raw"), jiné formáty a soubory, které profil odmítne,
přidat nejde ("cannot_add"). `apply`
"add" vloží každý soubor, který jde přidat, za surový blok; "replace"
surový blok nahradí bloky souborů a zbytek signálu ponechá v surových
blocích v původním pořadí (úseky kratší než 64 pulzů vedle souboru se
vynechají jako při nahrávání). Bloky souborů NORMAL mají profil emulátoru
MZ800EMU-CMT a výchozí rychlost pásky. Leží-li před surovým blokem blok
informací o stroji 0x43 s jiným taktem CPU než výchozím 3546895 Hz, hrají
nové bloky souborů tímto taktem a `warning` to řekne (jako import).

Args:
- `block_id` (required): číslo surového bloku (0-based, celé číslo JSON).
- `tolerance` (optional): tolerance detekce leaderu, 0,02 .. 0,35, výchozí 0,20; hodnota mimo rozsah je neplatný parametr.
- `repair_header`, `repair_body`, `repair_bsd` (optional, bool): volby oprav.
- `apply` (optional): "none" (výchozí), "add" nebo "replace".

Returns: `{"ok": true, "block_id": <int>, "apply": <str>, "sample_rate":
<int>, "pulse_count": <int>, "length_s": <float>, "rows": [{"row",
"kind", "name", "type", "format", "start_s", "length_s", "size",
"header", "body", "result", "reason", "recovery"}], "applied": <int>,
"first_added": <int> | null, "count": <int>, "current_block": <int>}`
(`header` / `body` "ok", "checksum_error" nebo "not_available";
`analysis_error`, když blok nemá signál; `warning` "The tape clock
setting now applies to different blocks; check their speed." po "add"
nebo "replace", když nové bloky souborů hrají jiným taktem CPU) nebo
chyba (např. `Block 0 is not a raw signal block (CSW recording)`, `tape
is not stopped`).

### `emu_cmt_tape_info` (sensitive)

Čte (bez `set`) nebo zapisuje (se `set`) informace o pásce: texty Archive
Info `title`, `publisher`, `author`, `year`, `language`, `type`, `price`,
`protection`, `origin`, `comment` a cílový stroj `machine` ("generic",
"mz700", "mz800", "mz1500", "mz80b" nebo null). Zápis v jednom kroku
přečte, sloučí zadaná pole a zapíše; "" text odstraní, `"machine": null`
odstraní blok stroje. Texty jsou v ISO 8859-1 (nejvýš 255 znaků); jiné
znaky se nahradí "?" s `warning`. Blok Archive Info je prvním blokem
pásky a Machine Info hned za ním; položky, které emulátor nezná, se
zachovají.

Args:
- `set` (optional): objekt s poli k zápisu.

Returns: `{"ok": true, "title": <str>, ..., "comment": <str>, "machine":
<str> | null, "machine_code": <int>, "storable": <bool>,
"other_entries": <int>, "other_archive_blocks": <int>,
"other_archive_block": <int> | null}`; se `set` navíc `changed`
a případně `warning`. `storable` false: páska otevřená ze souboru jiného
formátu než .tmz nebo .tzx (například .mzf, .mzt, .wav) si informace
ponechá jen při uložení jako .tmz nebo .tzx.

### `emu_cmt_tape_check`

Vypíše strukturální problémy vložené pásky (jen čtení): nevyvážené
smyčky a skupiny, skoky a volání mimo pásku, volání bez bloku návratu,
neznámá ID bloků, bloky souborů MZ, které nejde rozebrat, hlavičku bez
zakončení jména, neznámý typ souboru, délku těla jinou než velikost
v hlavičce a profily, které emulátor nezná. Součet těla se nekontroluje;
nejvýš 500 nálezů.

Returns: `{"ok": true, "blocks_checked": <int>, "count": <int>,
"findings": [{"block_id": <int>, "severity": "warning" | "info", "text":
<str>}]}` nebo `No tape inserted`.

### `emu_cmt_tape_convert_block` (sensitive)

Přestaví blok souboru MZ v TMZ (`convertible` v
`emulator://periph/cmt/tape`) jiným profilem zapisovače (`id` z tamního
`profiles`). Bajty souboru zůstanou stejné. Nastavení dosavadního profilu,
která nový profil přijme, se přenesou; ostatní vypíše `warning`. Vlastní
profil bloku bez rychlosti nic nezmění (`changed` false). Po převodu na
jiný profil než MZ800EMU-CMT nejde rychlost bloku měnit nástrojem
`emu_cmt_tape_set_block_speed`.

Args:
- `block_id` (required): číslo bloku (0-based, celé číslo JSON).
- `profile` (required): ID profilu, např. `ROM-800-NOMINAL`.
- `speed` (optional): jen u profilu s `accepts_speed`; nástroj Pythonu bere klíč poměru (`"2:1"`) nebo celé číslo 1 .. 9, příkaz emulátoru jen celé číslo.

Returns: `{"ok": true, "block_id": <int>, "profile": <str>, "changed":
<bool>, "count": <int>, "current_block": <int>}` s případným `warning`,
nebo chyba (např. `Unknown profile: X`, `Profile X does not accept
a speed`).

### Příklad workflow - z WAV soubory

```python
emu_cmt_stop()
emu_cmt_open(path="recording.wav")                     # jeden surový blok
emu_cmt_tape_analyze(block_id=0)                       # prohlédnout řádky
emu_cmt_tape_analyze(block_id=0, apply="replace")      # soubory jako bloky
emu_cmt_tape_info(set={"title": "My recordings", "machine": "mz800"})
emu_cmt_save(path="recording.tmz")
```

Kompletní workflow (reálná páska vs cmthack, transport, bloky, úpravy)
je v resource `emulator://docs/cmt_workflow`.

## Nástroje PCG MZ-1500

Jen MZ-1500; na MZ-800 a MZ-700 nástroje nic neprovedou a vrátí chybu `PCG
tools are not available on this platform (MZ-1500 only)` ještě před kontrolou
svých argumentů. Obecné kontroly každého příkazu mají ale přednost (například
`expected_state_rev` u čtecího nástroje nebo odmítnutí zásahu v minulosti
historie u `emu_pcg_chars_write`), viz `emulator://docs/pcg`. Nástroje dávají totéž co okno PCG
Editor (stejný kód), okno k tomu nepotřebují (fungují i s `--headless`).
Samotné okno ovládají nástroje `emu_pcg_window_get`, `emu_pcg_window_set`
a `emu_pcg_window_action` (jen v emulátoru s oknem, viz konec oddílu).
Datový model, tvar `sections`, recepty a všechna pole jsou v resource
`emulator://docs/pcg`.

Čtecí nástroje si stav zkopírují ve vlákně emulace (za běhu na hranici
snímku, v pauze hned): roviny, VRAM a CG-ROM z jednoho okamžiku, paletu
a port 0F0h před kopií a po ní. Každá odpověď nese `running`, `frame`,
`port_f0`, `palette` (8 položek palety 0F1h) a `palette_stable`; když se
paleta nebo port 0F0h během čtení změnily, `palette_stable` je false
a odpověď má `warning`. Kódy znaků mají vedle čísla i `<klíč>_hex` se třemi
číslicemi (`"code_hex": "0x04C"`).

### `emu_pcg_sheet_png`

Arch 1024 znaků jako PNG. Args: `sheet_width` (2 až 128, 32), `sections`
(`"000:1x1"`; úseky s pravidlem bloku `1x1`, `2x2r`, `2x2c`,
`c<W>,<H>,<sx>,<sy>` ve stejném tvaru jako INI okna a projekt `.mzpcg`),
`view` (`color`, `blue`, `red`, `green`), `palette_mode` (`machine`,
`identity`), `scale` (1 až 8, 2), `grid`, `transparent`, `first`, `last`
(rozsah kódů, 0 a 1023), `want_codes`, `path` (PNG do souboru místo
`data_b64`), `want_data`.

Výstup: `format`, `width`, `height`, `byte_size`, `image_sha256` (SHA-256
obrazu RGBA), `data_b64` nebo `path`, `sheet_width`, `sheet_rows`,
`sections`, `rect` (obdélník pozic s kódy rozsahu), `first`, `last`,
`chars`, volby a `code_rows` (kódy pozic po řádcích obdélníku, `---` =
prázdné místo). Chyby: neplatné `sheet_width`, `sections`, rozsah, arch přes
512 řádků, obrázek nad 8 388 608 bodů.

### `emu_pcg_chars_read`

Bajty a body vybraných znaků. Args: buď `codes` (1 až 1024 kódů bez
opakování), nebo `first` a `last`; `filter` (`all`, `defined`, `used`);
`want_bytes`, `want_pixels`, `want_cells`. Výstup: `count`,
`defined_count`, `used_count`, `chars` (`code`, `defined`, `used`,
`use_count`, `cells`, `blue`, `red`, `green` po 16 hex číslicích,
`pixels` 8 řádků po 8 číslicích indexu bodu 0 až 7).

### `emu_pcg_screen_map`

Mapa obrazovky. Args: obdélník `col`, `row`, `cols`, `rows` (výchozí celá
obrazovka 40 x 25), `format` (`text` = řádky `pcg_rows`, `text_rows`,
`attr_rows`; `cells` = objekt na buňku); obraz: `image`, `layers` (`all`,
`pcg`, `text`), `palette_mode`, `scale`, `transparent`, `path`, `want_data`.
Výstup navíc `pcg_layer`, `priority`, `pcg_cells`, `distinct_codes`
a s obrazem objekt `image`. Obraz se skládá stejným pravidlem jako v okně
(bez rastrových efektů uprostřed snímku).

### `emu_pcg_suggest_layout`

Totéž co tlačítko návrhu pravidla v okně PCG Editor, pro rozsah `first` až
`last`. Okno počítá návrh vždy nad jedním úsekem, proto se rozsah ořízne na
úsek, do kterého padne `first`: `last` ve výstupu je skutečně použitý
poslední kód a `range_clamped` je true, když se ořezávalo (další úsek se
zpracuje voláním s `first` = `last` + 1). Args: `first`, `last`,
`sheet_width`, `sections`. Výstup: `suggested`, `first`, `last`,
`range_clamped`, `sheet_width` a `sections` (rovnou pro `emu_pcg_sheet_png`),
s návrhem `gw`, `gh`, `step_x`, `step_y`, `samples_x`, `samples_y`, `pairs`,
`code_min`, `code_max`, `rule`, `section`, `no_room`; bez návrhu `reason`.
Chyba, když by hranice rozsahu daly víc než 16 úseků.

### `emu_pcg_chars_write` (sensitive)

Zápis znaků do všech tří rovin jedním zásahem (vše nebo nic). Args:
`chars` (1 až 1024 položek s různými kódy, každá `code` a buď `pixels`, nebo
`blue`, `red`, `green`), `refresh` (výchozí true: obraz se překreslí hned,
i v pauze), `expected_state_rev`, `on_history_change`. Výstup: `written`,
`bytes`, `items`, `refresh`, `codes`, `state_rev`. Při chybě kterékoli
položky se nezapíše nic. Záznam vstupů zápis uloží jako jednu událost.

### Okno PCG Editor: `emu_pcg_window_get`, `emu_pcg_window_set`, `emu_pcg_window_action`

Tři nástroje ovládají běžící okno PCG Editor stejnou cestou jako uživatel:
akce volá týž kód jako tlačítko nebo klávesa okna (stejné undo, příznaky
neuložených změn, režimy Live a Project, zpráva ve stavovém řádku). Hodí se
na sprity, projekt `.mzpcg` a režim Project, undo, export do souboru
a rozvržení a výběr, které vidí uživatel. Jen MZ-1500 a jen v emulátoru
s oknem: s `--headless` a `--mcp-pipe` vrátí všechny tři chybu `the PCG
Editor window needs the emulator window; it is not available with
--headless or --mcp-pipe` a nic nezmění.

Společné vlastnosti:

- **Všechno, nebo nic**: `set` i `action` nejdřív ověří všechny vstupy
  (rozvržení, výběr proti archu nového rozvržení, sprite, soubor); při chybě
  se okno nezmění.
- **Zavřené okno**: `get` funguje (`open` false); `set` okno otevře jen
  s `open` nebo `focus`; úspěšná akce zavřené okno otevře a vrátí `opened`
  true.
- **Otevřený dialog okna** (modál nebo souborový dialog): `set` a `action`
  vrátí chybu se jménem dialogu, `get` ho ukáže v poli `dialog`. Modály ani
  souborové dialogy okna nástroje neotevírají, chyba jde do odpovědi.
- **Soubory**: cesta na disku emulátoru; existující cíl se přepíše jen
  s `force: true`. Potvrzení okna (otevření projektu s neuloženými sprity nebo
  znaky projektu, Back to Live s neuloženými znaky projektu) nahrazuje také
  `force`.
- **Historie**: v minulosti historie (`emu_step_back`) akce, která by zapsala
  do stroje (úprava, undo, redo a načtení sady znaků v režimu Live,
  `write_to_machine`), skončí chybou s radou `history_config` s
  `truncate_here: true`. `expected_state_rev` ani `on_history_change`
  nástroje nepřijímají.
- Zápisy do stroje a breakpointy z těchto nástrojů mají původ MCP (nemění
  `last_user_action`). Kódy znaků mají i `<klíč>_hex`.

`emu_pcg_window_get` - bez argumentů. Výstup: `open`, `tab`, `chars_view`,
`mode` (`live` / `project`), `project_name`, `project_path`,
`project_has_screen`, `frozen`, `doc_dirty`, `planes_dirty`,
`edit_blocked`, `dialog`, `canvas_busy`, `sheet_width`, `sections`,
`sheet_rows`, `layout_error`, `selection` (`col`, `row`, `cols`, `rows`,
`count`, `codes`, `first_code`), `cursor` (`col`, `row`, `code`),
`screen_selection` (`col`, `row`, `cols`, `rows`, `cursor_cell`), volby
(`zoom`, `screen_zoom`, `sprites_zoom`, `canvas_zoom`, `view`,
`palette_mode`, `hl_used`, `hl_changed`, `screen_layers`, `screen_grid`,
`screen_hl_pcg`, `canvas_grid`, `tool`, `color_a`, `color_b`,
`invert_planes`), `sprites` (`index`, `name`, `w`, `h`), `active_sprite`,
`undo`, `redo`.

`emu_pcg_window_set` - všechny argumenty nepovinné, nezadané se nemění:
`open`, `focus`, `tab` (`characters`, `screen`, `sprites`), `chars_view`
(`sheet`, `canvas`), `sheet_width`, `sections`, výběr archu `select_code`
nebo `sel_col`, `sel_row`, `sel_cols`, `sel_rows`, výběr mapy `scr_cell`
nebo `scr_col`, `scr_row`, `scr_cols`, `scr_rows`, zvětšení `zoom`,
`screen_zoom`, `sprites_zoom` (`fit`, `fit_width`, `1` až `8`),
`canvas_zoom` (`fit`, `4` až `48`), `view`, `palette_mode`, `hl_used`,
`hl_changed`, `screen_layers`, `screen_grid`, `screen_hl_pcg`,
`canvas_grid`, `freeze` (jen v režimu Live), `tool` (`pencil`, `eraser`,
`fill`, `rect`, `line`, `pick`), `color_a`, `color_b`, `invert_planes`,
`active_sprite`. Výstup: stav jako `get`.

### `emu_pcg_window_action` (sensitive)

Argument `action` je povinný; před akcí jde nastavit výběr archu
(`select_code`, `sel_*`) nebo mapy (`scr_cell`, `scr_*`). Akce a jejich
argumenty:

| `action` | Argumenty | Výstup navíc |
|----------|-----------|--------------|
| `grab_from_screen`, `sprite_from_selection` | výběr mapy / archu, `name` | `sprite` |
| `sprite_rename`, `sprite_delete`, `sprite_duplicate` | `sprite` (aktivní), `name` (rename, povinné) | `sprite` / `deleted` |
| `export` | `what` (`sheet`, `selection`, `sprite`), `format` (`png`, `asm_char`, `asm_plane`, `hex24`), `path`, `force`, `scale`, `grid`, `transparent`, `label`, `sprite`, `include_map` | `path`, `bytes`, `format`, u PNG `width`, `height` |
| `project_save`, `project_open` | `path`, `force` | `path`, `bytes` / `sprites`, `sheet_ignored` |
| `back_to_live` | `force` | - |
| `write_to_machine` | `palette` (jen v režimu Project) | `written`, `palette_written`, `machine_written` |
| `charset_load`, `charset_save` | `path`, `format` (`bin_planes`, `bin_chars`, `png`), `first`, `count` (save), `palette_mode`, `force` (save) | `chars`, `machine_written` / `bytes` |
| `undo`, `redo` | - | `conflicts`, `machine_written` |
| `flip_h`, `flip_v`, `rotate`, `shift`, `invert`, `clear`, `swap` | výběr archu, `direction` (shift), `planes` (invert) | `changed`, `machine_written` |
| `suggest_section` | `section` | `suggested`, s návrhem pravidlo a úseky jako `emu_pcg_suggest_layout` |
| `break_on_write` | `code` nebo `cell` | `bp_id`, `bp_created` |

Každá úspěšná odpověď má `action`, `opened`, výstup akce a `state` (stav
jako `get`). `machine_written` je true, jen když akce opravdu zapsala do
stroje. Texty chyb, výchozí hodnoty a recepty jsou v `emulator://docs/pcg`.

## Nástroje znakového generátoru

Na všech strojích (MZ-800, MZ-700, MZ-1500). Čtecí nástroje a
`emu_cg_chars_write` fungují bez okna emulátoru (i s `--headless`
a `--mcp-pipe`); nástroje okna `emu_cg_window_*` okno emulátoru
potřebují. Čtecí nástroje dávají totéž co okno
Character Generator (stejný kód). Zdroj volí `source`: `auto` (výchozí,
generátor, ze kterého stroj kreslí text), `cgram` (MZ-800), `cgrom`,
`pcg700_ram` a `pcg700_effective` (MZ-700 s kartou PCG-700) a `region`
(libovolný region paměti od `region_offset`, s `region_bit_order`). Kódy
jsou display kódy; bajty znaku jsou 16 hex číslic od horního řádku, levý
bod v bitu 0 (`bytes_bit_order` `bit7_left` je vrátí bitově obrácené).
Každá odpověď nese objekt `source` (stroj, zdroj, sady, první kód, pořadí
bitů, generátor obrazovky, `running`, na MZ-800 `dmd`). Za běhu mohou být
data z různých okamžiků snímku (`warning`); přesný výsledek dá pauza. Hned
po startu může první volání vrátit `the emulator is still starting; try
again`. Datový model, všechna pole a recepty jsou v resource
`emulator://docs/cg`.

### `emu_cg_chars_read`

Znaky zdroje jako bajty a body. Args: výběr zdroje, `set` (1 nebo 2),
`codes` (1 až 256 různých kódů) nebo `first` a `last`, `filter` (`all`,
`nonblank`, `used` = je na textové obrazovce, `differs` = liší se od
CG-ROM), `bytes_bit_order`, `ascii` (`eu`, `jp`), `want_bytes`,
`want_dots`, `want_cells`. Znak: `index`, `set`, `code`, `code_hex`,
`ascii`, `blank`, `differs_from_cgrom`, `use_count`, `cells`, `bytes`,
`dots`.

### `emu_cg_sheet_png`

Zdroj jako arch znaků PNG (jako export okna). Args: výběr zdroje, `set`
(0 = obě sady, 1, 2), `sheet_width` (4 až 64, 32), `sets_place`
(`stacked`, `side`), `scale` (1 až 8, 2), `grid`, `ink` a `paper` (barvy
stroje 0 až 7, 7 a 0, musí se lišit), `want_codes`, `path`, `want_data`.
Výstup: obraz (`width`, `height`, `image_sha256`, `data_b64` nebo `path`),
volby, `sheet_cols`, `sheet_rows` a `code_rows` (`1:41` = sada 1, kód 41h).

### `emu_cg_screen_map`

Textová obrazovka 40 x 25 podle začátků řádků stroje. Args: `col`, `row`,
`cols`, `rows` (obdélník uvnitř 40 x 25), `format` (`text`: `code_rows`,
`attr_rows`, `text_rows`; `cells`: objekt na buňku s adresami, kódem,
atributem, sadou, barvami atributu `fg`, `bg` a barvami na obrazovce
`fg_screen`, `bg_screen`), `ascii`, `image` (PNG výřezu nakreslené
z generátoru stroje, `scale`), `path`, `want_data`. Na MZ-1500 vrátí i
`palette` (paleta portu 0F1h, barva atributu -> barva na obrazovce). Na
MZ-800 v režimu MZ-800 vrátí `available` false s `reason`
`mz800_graphics_mode` (s `path` navíc `warning`, že soubor nevznikl);
v režimu 0Ch až 0Fh přidá `warning`.

### `emu_cg_chars_write` (sensitive)

Zapíše celé znaky do zapisovatelného zdroje jedním zásahem emulátoru
(všechno, nebo nic). Args: `source` (povinný: `cgram`, `cgrom`,
`pcg700_ram`), `chars` (1 až 512 položek s různou dvojicí sada a kód:
`{"set", "code", "dots"}` nebo `{"set", "code", "bytes"}`; `set` výchozí 1),
`bytes_bit_order` (povinný u položek s `bytes`), `refresh` (výchozí true =
obraz se překreslí hned, i v pauze), `expected_state_rev`,
`on_history_change`. Výstup: `written`, `bytes`, `items`, `refresh`,
`source`, `chars`, `state_rev`. Zápis nejde do undo okna Character
Generator.

### `emu_cg_window_get`, `emu_cg_window_set`, `emu_cg_window_action` (sensitive)

Ovládání okna Character Generator jako uživatel: stejný zdroj, pohled,
výběr a undo. Bez okna emulátoru vrátí chybu `the Character Generator
window needs the emulator window; ...`. `get` vrátí stav okna (funguje
i se zavřeným oknem). `set` nastaví jen zadané volby (aspoň jednu):
otevření, zdroj, pohled, výběr (jedním ze tří způsobů), buňku mapy, arch,
lupy, mřížky, barvy, zvýraznění, region, zmrazení a nástroj; nastaví se
všechno, nebo nic (výběr se kontroluje proti zdroji zadanému v témže
volání). `open: false` zavře okno jako křížek. `action` vykoná akci okna nad zdrojem a výběrem okna:
`flip_h`, `flip_v`, `rotate`, `shift` (`dir`), `invert`, `clear`, `swap`,
`undo`, `redo`, `restore_from_cgrom` (`scope`), `export` (`path`, PNG),
`revert_cgrom` (zdroj CG-ROM), `copy_to_cgram` (`scope`; se `selection`
zdroj CG-ROM, s `everything` libovolný zdroj), `save_as_rom` (`path`),
`save_characters` (`path`, binární data s rozsahem znaků a pořadím bitů,
nebo arch PNG) a `load_characters` (`path`, binární soubor, tělo obrazu
MZF nebo arch PNG; jeden krok undo). Chybná akce nic nezmění, úspěšná akce zavřené okno otevře (`opened`).
Otevřený dialog okna blokuje akce i `set`; v minulosti historie kroku zpět se akce,
která zapisuje, odmítne. Každá odpověď akce má `action`, `opened`, výstup
akce a `state`. Hodnoty voleb, texty chyb a recepty jsou
v `emulator://docs/cg`.

## Obraz VRAM MZ-800

### `emu_vram_view_png`

Obraz grafické paměti jako PNG se stejnými pohledy jako okno VRAM Viewer.
Jen čte, okno emulátoru nepotřebuje a na nastavení okna nezávisí. Jen
MZ-800; na ostatních strojích vrátí chybu `VRAM view tools are not
available on this platform (MZ-800 only)`.

Args: `view` (`screen` výchozí, `frames`, `planes`, `raw`), `mode` (DMD 0
až 15 místo režimu stroje), `scroll` (`machine`, `off`), `plane_mask`
(kreslené roviny, bit 0 = I), `palette` (`machine`, `custom`, `identity`,
`basic`, `gray`), `plt` (4 barvy) a `palgrp` pro vlastní paletu,
`raw_plane` (0 až 3) a `raw_width` (8 až 128 bajtů) pro pohled `raw`,
`scale` (1 až 4), `path`, `want_data`. Výstup: obraz (`width`, `height`,
`image_sha256`, `data_b64` nebo `path`), použitý režim a paleta, `tiles`
(poloha částí obrazu), `machine` (registry stroje), `running`, `frame`
a případně `warning`.

Roviny i registry jsou z jednoho okamžiku. Obraz je ustálený stav: změny
registrů uprostřed snímku a border ukáže jen snímek obrazovky. Podrobný
popis pro klienta je v `emulator://docs/vram`.

## Související

- [Python wrapper](python-wrapper.md) - jak tools volat z Claude Code
- [Konfigurace](configuration.md) - security profile, sensitive
  tool gating
- [Resources overview](resources-overview.md) - read-only URI
  endpointy doplňující tools
