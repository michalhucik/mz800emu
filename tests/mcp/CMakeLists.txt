# tests/mcp/CMakeLists.txt - MCP backend testy
#
# V0.A.2: standalone test JSONL parseru.
# V0.A.3: standalone test dispatch vrstvy s mock dbgapi (stub).
#
# Oba testy jsou STANDALONE (= Unity bez emu core), linkují přímo
# zdrojové soubory z src/emulator/mcp/ s definicí MZ800EMU_MCP_TEST_BUILD
# která vypne include `mzarch_config.h`.
#
# Pokud MZ_NO_MCP=ON, testy nemají smysl (zdroje by se v guard-blockovaném
# režimu zkompilovaly jako prázdné TU) - guard navíc výslovně přeskočíme
# registraci.

# Testy tohoto adresáře v režimu offline sítě karty Unicard (i přímé
# add_test(), cmake/AddMzTest.cmake mz_tests_unicard_net_offline()).
mz_tests_unicard_net_offline()

if(MZ_NO_MCP)
    message(STATUS "  tests/mcp: skipped (MZ_NO_MCP=ON)")
    return()
endif()

# ---------------------------------------------------------------
# Test 1: JSONL parser (V0.A.2)
# ---------------------------------------------------------------
mz_add_test(mcp_jsonl_parser
    TYPE     STANDALONE
    SOURCES
        test_jsonl_parser.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mcp/jsonl_io.c
    LABELS   "standalone;mcp"
)

# Override compile definitions na samotný test target - potřebuje:
#   MZ800EMU_MCP_TEST_BUILD - vypne include mzarch_config.h v jsonl_io.c
#   MZ800EMU_CFG_MCP_SERVER_ENABLED - aktivuje tělo jsonl_io.c (prázdná hodnota jako v mzarch_config.h, jinak varování o redefinici)
target_compile_definitions(test_mcp_jsonl_parser PRIVATE
    MZ800EMU_MCP_TEST_BUILD
    MZ800EMU_CFG_MCP_SERVER_ENABLED=
)

# Linkneme json-glib + glib (jsonl_io.c je na nich závislý).
target_link_libraries(test_mcp_jsonl_parser PRIVATE
    mz::glib
    mz::json_glib
)

# ---------------------------------------------------------------
# Test 2: Dispatch vrstva (V0.A.3)
# ---------------------------------------------------------------
# Linkuje dispatch.c + jsonl_io.c + stub pro dbgapi
# (test_dispatch_dbgapi_stub.c poskytuje g_dbgapi_cmdrq_queue symbol
# a mock implementaci dbgapi_ui_submit_cmd_sync_with_origin).
mz_add_test(mcp_dispatch
    TYPE     STANDALONE
    SOURCES
        test_dispatch.c
        test_dispatch_dbgapi_stub.c
        test_hid_keymap_stub.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mcp/dispatch.c
        ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/unicard/unicard_net_policy.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mcp/hid_keymap.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mcp/jsonl_io.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mcp/cooperation.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mcp/event_bus.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mcp/trap_manager.c
        ${CMAKE_SOURCE_DIR}/src/emulator/screenshot/screenshot.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/trace/trace_reader.c
        ${CMAKE_SOURCE_DIR}/src/emulator/audio_analysis.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/trace/ramlog.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/trace/bplog.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/coverage/coverage.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/coverage/coverage_decode.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/coverage/coverage_export.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/memsearch/memsearch.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/run_control/run_log.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/dbgapi_cmd_props.c
        # device_screenshot (kp80 D4) kóduje PNG
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/png_encode.c
        # get_devices: jména budičů sběrnice (čistý modul bez závislostí)
        ${CMAKE_SOURCE_DIR}/src/emulator/hw-generic/devbus/devbus_resolve.c
        # media_run_mzf device a settings_set CMT/run_mzf_device: zápis kódu
        # zařízení (čistá část modulu, jen GLib)
        ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/bootstrap_device.c
        # pcg_window_*: převody voleb okna PCG Editor a pravidlo úseku (čisté moduly C99)
        ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_query.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
        ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
        # cg_*: převody voleb a textové výstupy znakového generátoru (čisté moduly C99)
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_query.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_screen.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_glyph.c
        # cg_chars_write: množina znaků a úseky dávky zápisu
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/cg/cg_edit.c
        # vram_view_png: skládání obrazu VRAM MZ-800 (čisté moduly C99)
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/vram_view/vram_view.c
        ${CMAKE_SOURCE_DIR}/src/emulator/debugger/vram_view/vram_view_regs.c
        ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim.c
        ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_modes.c
        ${CMAKE_SOURCE_DIR}/src/libs/vram_sim/vram_sim_render.c
    LABELS   "standalone;mcp"
)

# trace_reader (trace_read) dekóduje cputrack disassemblerem; audio_analysis
# (Hz a noty audio_psg_writes) potřebuje libm.
target_link_libraries(test_mcp_dispatch PRIVATE mzlib_dasm_z80 m)

target_compile_definitions(test_mcp_dispatch PRIVATE
    MZ800EMU_MCP_TEST_BUILD
    MZ800EMU_CFG_MCP_SERVER_ENABLED=
)

target_link_libraries(test_mcp_dispatch PRIVATE
    mz::glib
    mz::json_glib
)


# ---------------------------------------------------------------
# Test 3: MCP konfigurace - INI persist + validace (V0.B.4)
# ---------------------------------------------------------------
# LIB test - linkuje cfgmain + cfgfile + mcp_config pres emu core.
# Vyzaduje MCP TCP backend (NO_MCP_TCP=0).
if(NOT MZ_NO_MCP_TCP)
    mz_add_test(mcp_config
        TYPE     LIB
        SOURCES  test_mcp_config.c
        LABELS   "lib;mcp;config"
    )
else()
    message(STATUS "  tests/mcp: test_mcp_config skipped (MZ_NO_MCP_TCP=ON)")
endif()


# ---------------------------------------------------------------
# Test 4: Pipe transport E2E (V0.A.4)
# ---------------------------------------------------------------
# Python E2E test - spawns the built mz800emu(.exe) with --mcp-pipe and
# exercises the dispatch over JSONL stdin/stdout. Requires the mz800emu
# target to be built and present in CMAKE_SOURCE_DIR (= repo root, kam
# AddMzEmu.cmake kopíruje binárku via cp -f).
#
# Test sám má 10 podtestů (hello, ping, pause, get_state, get_registers,
# mem_read, reset, bp_add, unknown_cmd, shutdown). Pokud kterýkoliv
# selže, Python skript vrátí exit 1 a ctest test FAIL.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(
        NAME    mcp_pipe_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_pipe.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_pipe_e2e PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 60
    )
    # Pojistka pro paralelní ctest - test pipe sám spawnuje mz800emu
    # subprocess, takže by neměl běžet souběžně se sám sebou. Žádný
    # RESOURCE_LOCK protože různé MZARCH targets nesdílíme.
    message(STATUS "  tests/mcp: registered mcp_pipe_e2e "
                   "(Python ${Python3_VERSION})")

    # Krok a rozběh z pauzy bez zbytečného 20ms čekání smyčky pauzy
    # (klient čeká jen na událost step_done / paused přes event_poll).
    # RUN_SERIAL: měří latenci odpovědi, souběh s jinými testy ji zkresluje.
    add_test(
        NAME    mcp_pipe_resume_latency
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_pipe_resume_latency.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_pipe_resume_latency PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 60
        RUN_SERIAL TRUE
    )

    # Blokující run(frames) doběhne i při rychlosti emulace pod 50 % (pojistný
    # limit čekání podle nastavené rychlosti a postupu snímků, ne pevně 2x).
    add_test(
        NAME    mcp_run_frames_slow
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_frames_slow.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_frames_slow PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )

    # Blokující run(frames) odpoví hned po zastavení breakpointem uprostřed
    # snímku (čeká na záznam zastavení, ne na další snímek).
    # RUN_SERIAL: měří latenci odpovědi, souběh s jinými testy ji zkresluje.
    add_test(
        NAME    mcp_run_frames_wake
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_frames_wake.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_frames_wake PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 60
        RUN_SERIAL TRUE
    )

    # Hlavní vlákno v --headless se netočí naprázdno (spotřeba CPU procesu).
    # RUN_SERIAL: poměr CPU času ku reálnému času pod zátěží jiných testů
    # neodpovídá (ctest -j8: 0,84 proti limitu 0,5).
    add_test(
        NAME    mcp_headless_cpu
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_headless_cpu.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_headless_cpu PROPERTIES
        LABELS  "e2e;mcp"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
        RUN_SERIAL TRUE
    )

    # -----------------------------------------------------------
    # Test 4: MCP Python wrapper E2E přes JSON-RPC stdio (V0.B.3)
    # -----------------------------------------------------------
    # Spawne mcp_server.py jako subprocess, simuluje MCP klienta
    # (initialize + tools/list + tools/call), tím end-to-end ověří
    # celý stack Python wrapper -> JSONL -> emu backend. Vyžaduje
    # mcp[cli] v ``mcp-server/.venv`` (auto-detekce, fallback na
    # systémový Python).
    #
    # Test sám spustí mcp_server.py přes jeho vlastní venv interpret,
    # který má FastMCP. Ctest jen použije systémový Python jako
    # launcher (cesty venv si test resolvuje sám).
    add_test(
        NAME    mcp_server_stdio_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_stdio.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_server_stdio_e2e PROPERTIES
        LABELS  "e2e;mcp;stdio"
        TIMEOUT 90
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_server_stdio_e2e "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 5: TCP transport region wedge regrese (bug 0011)
    # -----------------------------------------------------------
    # Mock TCP server (BEZ emu) ověří, že velký region_read response
    # (>64 KiB JSONL řádek) nezasekne bridge, že error response se
    # surfacuje místo holého {}, a že _send_request self-healuje
    # off-by-one desync. Test importuje mcp_server in-process, takže
    # potřebuje FastMCP venv - sám se re-execne pod venv interpretem,
    # nebo skipne (exit 77) když venv chybí.
    add_test(
        NAME    mcp_tcp_region_wedge
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_tcp_region_wedge.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_tcp_region_wedge PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_tcp_region_wedge "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 5b: wrapper pozná konec procesu emulátoru
    # -----------------------------------------------------------
    # Falešný emulátor (Python skript, stejný JSONL protokol) místo
    # mz800emu: pád během požadavku musí _send_request ohlásit hned
    # ("emulator process exited (exit code N)"), ne po timeoutu; emu_status
    # hlásí last_exit; automatický restart dalším voláním nese
    # restarted: true; emu_stop se jako restart nehlásí; konec před hello
    # selže hned. Potřebuje FastMCP venv (jinak 77 = SKIP).
    add_test(
        NAME    mcp_wrapper_emu_exit
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_wrapper_emu_exit.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_wrapper_emu_exit PROPERTIES
        LABELS  "mcp;wrapper"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_wrapper_emu_exit "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Wrapper: emu_event_poll s timeout_ms nad limitem odpovědi
    # -----------------------------------------------------------
    # Falešný emulátor odpoví na event_poll až po timeout_ms; wrapper
    # nesmí skončit timeoutem dřív (limit = SEND_TIMEOUT_S + timeout_ms).
    # Bez FastMCP (.venv) 77 (SKIP).
    add_test(
        NAME    mcp_wrapper_event_poll_timeout
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_wrapper_event_poll_timeout.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_wrapper_event_poll_timeout PROPERTIES
        LABELS  "mcp;wrapper"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_wrapper_event_poll_timeout "
                   "(Python ${Python3_VERSION})")

    # Neznámý argument nástroje je chyba (FastMCP 1.x ho jinak tiše
    # zahodí, např. max_frames místo deadline_frames). Bez emulátoru.
    add_test(
        NAME    mcp_wrapper_unknown_args
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_wrapper_unknown_args.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_wrapper_unknown_args PROPERTIES
        LABELS  "mcp;wrapper"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_wrapper_unknown_args "
                   "(Python ${Python3_VERSION})")

    # Čísla v soustavách: celočíselné argumenty přijmou i řetězec (hex,
    # dvojkově, osmičkově, i ve values u bp), výsledky nesou <klíč>_hex.
    # Falešný emulátor přes pipe, bez skutečného emulátoru.
    add_test(
        NAME    mcp_wrapper_numbase
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_wrapper_numbase.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_wrapper_numbase PROPERTIES
        LABELS  "mcp;wrapper"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_wrapper_numbase "
                   "(Python ${Python3_VERSION})")

    # Nástroje PCG MZ-1500 ve wrapperu: parametry, které dojdou emulátoru
    # (výchozí hodnoty, čísla v soustavách), schéma bez neznámých argumentů.
    # Falešný emulátor přes pipe, bez skutečného emulátoru.
    add_test(
        NAME    mcp_wrapper_pcg
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_wrapper_pcg.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_wrapper_pcg PROPERTIES
        LABELS  "mcp;wrapper"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_wrapper_pcg "
                   "(Python ${Python3_VERSION})")

    # Čtecí nástroje znakového generátoru ve wrapperu: posílají jen zadané argumenty,
    # čísla v soustavách, uzavřené schéma (falešný emulátor z test_wrapper_numbase.py).
    add_test(
        NAME    mcp_wrapper_cg
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_wrapper_cg.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_wrapper_cg PROPERTIES
        LABELS  "mcp;wrapper"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )

    # -----------------------------------------------------------
    # Test 5c: oznámení restartu přes skutečný MCP protokol (stdio)
    # -----------------------------------------------------------
    # Spustí mcp_server.py pod venv (FastMCP) jako MCP server, místo
    # mz800emu podstrčí falešný emulátor (dávka/skript + Python) a jako
    # MCP klient ověří: pád emulátoru během tools/call -> hned isError
    # s exit kódem, emu_status last_exit, další volání nese restarted.
    add_test(
        NAME    mcp_server_restart_stdio
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_server_restart_stdio.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_server_restart_stdio PROPERTIES
        LABELS  "e2e;mcp;stdio;wrapper"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_server_restart_stdio "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 6: video záznam přes MCP (video-capture Task 15)
    # -----------------------------------------------------------
    # Spawne mz800emu v pipe módu (izolovaný --cfg-dir + INI v dočasném
    # adresáři) a projde postup agenta: videorec_start, emu run frames,
    # marker, snapshot retake, record-pause, stop -> ověří AVI (počet snímků
    # přes ffprobe, jinak hlavička AVI) a sidecar; plus auto-stop po N
    # snímcích s vygenerovaným jménem. Video záznam je jen na MZ-800, test
    # spouští binárku mz800emu z kořene repa (nebo MZ_EMU).
    add_test(
        NAME    mcp_videorec_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_videorec_e2e.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_videorec_e2e PROPERTIES
        LABELS  "e2e;mcp;pipe;videorec"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_videorec_e2e "
                   "(Python ${Python3_VERSION})")

    # Export video záznamu s --clock crystal (docs/tools/videorec_export.py):
    # záznam v emulačním čase s čítačem snímků, obrazovou značkou a tónem
    # CTC0 (MZ-800 povinně, MZ-1500, MZ-700 PAL a NTSC, pokud binárky
    # existují, a MZ-800 s bitem CKSW); sidecar má pole taktu, MP4 má
    # snímkovou frekvenci zlomkem krystalu, stejné snímky jako AVI, výšku
    # tónu podle krystalu do +-0,1 centu a náběh tónu proti značce do
    # 1 snímku; export bez volby zůstává 50/60 snímků a jmenovitá výška.
    # Pipe, bez portu a reálného času, proto bez RUN_SERIAL. Bez ffmpeg
    # nebo mz800emu 77 (SKIP).
    add_test(
        NAME    mcp_videorec_export_crystal
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_videorec_export_crystal.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_videorec_export_crystal PROPERTIES
        LABELS      "e2e;mcp;pipe;videorec"
        TIMEOUT     300
        SKIP_RETURN_CODE 77
        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1"
    )
    message(STATUS "  tests/mcp: registered mcp_videorec_export_crystal "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7: tempo emulace v headless režimu (video-capture Task 16)
    # -----------------------------------------------------------
    # Spawne mz800emu v pipe módu bez programu (headless = bez audio
    # zařízení) a ověří, že při 100 % jde emulace reálným časem (cca 50
    # snímků/s, ne cca 1 snímek/s ani MAX SPEED), 200 % je dvojnásobné,
    # MAX SPEED není brzděný a návrat z MAX SPEED nedohání zameškaný čas.
    # RUN_SERIAL: měří reálný čas, souběh s jinými testy by ho zkresloval.
    add_test(
        NAME    mcp_headless_pacing
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_headless_pacing.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_headless_pacing PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        RUN_SERIAL TRUE
    )
    message(STATUS "  tests/mcp: registered mcp_headless_pacing "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7b: CLI volba --speed <procenta|max> (headless + MCP TCP)
    # -----------------------------------------------------------
    # Spustí mz800emu --headless s --speed max / 200 / 50 (+ souběh s
    # --maxspeed-bench) a z počítadla snímků ověří tempo emulace; neplatné
    # hodnoty musí skončit chybou. MCP TCP port volný od systému (ne 23800).
    # RUN_SERIAL: měří reálný čas.
    add_test(
        NAME    mcp_cli_speed
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_speed.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cli_speed PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 120
        RUN_SERIAL TRUE
    )
    message(STATUS "  tests/mcp: registered mcp_cli_speed "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7b2: CLI volby --audio-capture, --audio-capture-frames (headless)
    # -----------------------------------------------------------
    # Spustí mz800emu --headless se zachycením zvuku na 60 snímků; ověří,
    # že emulátor sám skončí, soubory a capture.json (frames, sdl_blocks)
    # a výběr souborů z INI [AUDIO_CAPTURE]. MCP TCP port volný od systému.
    add_test(
        NAME    mcp_cli_audio_capture
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_audio_capture.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cli_audio_capture PROPERTIES
        LABELS  "e2e;mcp;cli"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_cli_audio_capture "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7c: stav stroje po CLI --run-mzf (headless + MCP TCP)
    # -----------------------------------------------------------
    # Pro mz700emu-pal, mz700emu-ntsc, mz800emu a mz1500emu (chybí-li jen
    # některá, test selže) spustí malé MZF přes --run-mzf, zastaví exec
    # breakpointem z .bpt a ověří stav, v jakém program spouští ROM
    # (IM 1, SP, 1038h, TEMPO, BPFLG, VRAM, CTC vč. latche CTC2 a předvolby
    # CTC0 po BEEP, PC0, PSG, paleta MZ-1500, BC/HL/IX) a pořadí inicializace
    # před nahráním MZF. MCP TCP port volný (ne 23800). Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_run_mzf_state
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_mzf_state.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_mzf_state PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 120
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_run_mzf_state "
                   "(Python ${Python3_VERSION})")

    # Kód zařízení v BC při přímém spuštění MZF ([CMT] run_mzf_device), jeden
    # test na binárku: media_run_mzf s parametrem device i bez něj (jména,
    # čísla, neplatné hodnoty bez resetu), settings_get / settings_set a INI
    # (pipe), --run-mzf s INI a --run-mzf-device (MCP TCP, volný port, ne
    # 23800), chybné CLI. Chybějící binárka = FAIL.
    foreach(_rd_bin mz800emu mz700emu-pal mz700emu-ntsc mz1500emu)
        add_test(
            NAME    mcp_run_mzf_device_${_rd_bin}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_run_mzf_device.py ${_rd_bin}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_run_mzf_device_${_rd_bin} PROPERTIES
            LABELS  "e2e;mcp;pipe;tcp"
            TIMEOUT 180
        )
    endforeach()

    # Klíčové slovo [ROM] rom_type v INI (MZ-800: vývojové ROM bez klíčového
    # slova): jméno vybere ROM toho jména a uloží se pod ním; INI formátu 1.0
    # (posunutá jména) se čte postaru. Pipe, bez portu. Chybějící binárka = FAIL.
    add_test(
        NAME    mcp_rom_type_ini
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_rom_type_ini.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_rom_type_ini PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
    )

    # MCP media_run_mzf = stejný stav jako --run-mzf (všechny 4 binárky):
    # reference --run-mzf zastavená exec breakpointem proti media_run_mzf
    # v pauze nad "špinavým" strojem (IM 2, I, vektor Z80 PIO); chybný
    # soubor stroj nezresetuje; spuštění za běhu. MCP TCP port volný (ne
    # 23800). Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_media_run_mzf
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_run_mzf.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_run_mzf PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 200
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_media_run_mzf "
                   "(Python ${Python3_VERSION})")

    # HID nástroje počítají snímky emulace (input_send_key ze stavu pauzy
    # posune čítač snímků přesně o frames, při normal i MAX SPEED; za běhu
    # emu_frames = požadavek), run_until_addr a snapshot_load za běhu
    # vrací chybu s důvodem a emulaci nepauznou. Pipe, bez TCP. Bez
    # binárek 77 (SKIP).
    add_test(
        NAME    mcp_hid_frames
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_hid_frames.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_hid_frames PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 200
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_hid_frames "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7d: CMT + snapshot pořízený během přehrávání (pipe)
    # -----------------------------------------------------------
    # Čtyři procesy mz800emu v pipe módu (izolovaný --cfg-dir, INI s
    # vypnutým CMT hackem, vlastní vygenerované MZF): snapshot během
    # přehrávání, načtení bez pásky (transport STOP, run nepadá, stop ok),
    # načtení + cmt_open play_immediately (páska hraje od začátku, signál
    # se mění, odpověď cmt_open hlásí skutečný stav); navíc
    # playable/recordable ve výpisu pásky a MAX SPEED po načtení snapshotu
    # s cpu_boost (uživatelská MAX SPEED zůstává). Snapshot pásky: chybějící
    # soubor (varování na stderr), snapshot ve starém formátu bez <tape>,
    # MZT s blokem a pozicí 1 s do bloku 1 obnovené po vysunutí i v novém
    # procesu, dohrání nahraje program.
    add_test(
        NAME    mcp_cmt_snapshot
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_snapshot.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_snapshot PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_cmt_snapshot "
                   "(Python ${Python3_VERSION})")

    # Snapshot s rozjetou páskou ze starší verze (kazeta podle jmenovitého
    # taktu, bez <ticks_hz>; data tests/data/cmt-legacy/): ROM dočte tělo
    # na stejném místě signálu pro MZT UniCMT, MZF s vlastními pulzy, TMZ
    # z TapeMZ 1.2.0 a pevné MZF, ve STOP, pauze i PLAY; totéž pro snapshot
    # nového formátu; starý snapshot TMZ uloženého přes cmt_save s páskou
    # pořád vloženou i po novém otevření.
    add_test(
        NAME    mcp_cmt_snapshot_legacy
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_snapshot_legacy.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_snapshot_legacy PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 300
    )

    # CLI volby virtuální kazety --cmt, --cmt-play, --cmt-play-pause,
    # --cmt-boot (všechny 4 binárky): vložení pásky, vypnutí CMT hacku jen
    # pro běh (INI zůstane), PLAY / PLAY + PAUSE vůči hraně PC3 z inicializace
    # ROM, na MZ-800 nahrání a spuštění MZF z pásky přes IPL (klávesa C),
    # chybné kombinace. Pipe, varianty s --run-mzf přes MCP TCP (volný port
    # od systému). Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_cli_cmt
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_cmt.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cli_cmt PROPERTIES
        LABELS  "e2e;mcp;pipe;tcp;cmt"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cli_cmt "
                   "(Python ${Python3_VERSION})")

    # Páska z více souborů z příkazové řádky (krok S28, jen mz800emu):
    # --cmt víckrát v pořadí zadání, adresář (přípony, čísla jako čísla,
    # diakritika), --cmt-recursive, --cmt-order a INI [CMT] dir_order,
    # vadný soubor uprostřed (emulátor běží, hlášení), chyby s ukončením
    # v --headless i --mcp-pipe. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_cli_cmt_multi
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_cmt_multi.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cli_cmt_multi PROPERTIES
        LABELS  "e2e;mcp;pipe;tcp;cmt"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # Média s diakritikou v cestě (S29): --cmt, import a nahrávání kazety,
    # disketa, Quick Disk a snapshot v adresáři pásky-ř (MCP pipe, mz800emu).
    # Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_utf8_media_paths
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_utf8_media_paths.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_utf8_media_paths PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt;fdc;qd;snapshot"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # INI v adresáři s diakritikou (S30): hodnota z INI se použije a při
    # ukončení uloží, cdl_export do adresáře s diakritikou; v prostředí bez
    # LANG / LC_ALL i s LC_ALL=C (MCP pipe, mz800emu). Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_utf8_ini_path
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_utf8_ini_path.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_utf8_ini_path PROPERTIES
        LABELS  "e2e;mcp;pipe;cfg"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # Volby --cfg-dir, --config, --run-mzf, --replay (a s MZ_GUI_TESTS=1
    # --imgui-ini) s cestou se znaky mimo kódovou stránku ANSI (S33): soubor
    # se použije; bez LANG i s LANG=cs_CZ.UTF-8 (MCP pipe a headless,
    # mz800emu). Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_utf8_cli_args
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_utf8_cli_args.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_utf8_cli_args PROPERTIES
        LABELS  "e2e;mcp;pipe;cfg;replay"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # media_state hlásí cestu obrazu vloženého přes media_insert, ne cestu
    # z INI (S33; dřív u IDE8): ide8, fdc0_fd0, qd, cmt (MCP pipe, mz800emu).
    # Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_media_state_paths
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_state_paths.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_state_paths PROPERTIES
        LABELS  "e2e;mcp;pipe;ide8;fdc;qd;cmt"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # media_insert zapíše cestu obrazu do INI jako GUI (S34; dřív ne u IDE8):
    # INI po ukončení a obraz po dalším startu (fdc0_fd0, ide8, qd), neúspěšné
    # vložení IDE8 cestu nemění (MCP pipe bez --no-save-ini, mz800emu).
    # Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_media_insert_ini
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_insert_ini.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_insert_ini PROPERTIES
        LABELS  "e2e;mcp;pipe;ide8;fdc;qd;cfg"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # Neuložitelné změny diskety (media-unsaved M1): media_eject a media_insert
    # se bez discard_unsaved odmítnou (obraz i změny zůstanou, po ukončení se
    # uloží), s discard_unsaved změny zahodí (discarded_unsaved = seznam médií, soubor po
    # ukončení beze změny); nový obraz, který nejde otevřít, vložený obraz
    # nevysune. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_media_discard_unsaved
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_discard_unsaved.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_discard_unsaved PROPERTIES
        LABELS  "e2e;mcp;pipe;fdc"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # Testy, které potřebují testovací háčky z proměnných prostředí
    # (MZ800EMU_TEST_SAVE_FAULT, MZ800EMU_TEST_EXIT_DIALOG,
    # MZ800EMU_TEST_STALL_*, MZ800EMU_TEST_CFG_SAVE_MCP_CMD,
    # MZ800EMU_TEST_CG_WINDOW_NO_GUI, MZ800EMU_TEST_PCG_WINDOW_NO_GUI,
    # MZ800EMU_REPLAY_UNICARD_NET_LIMIT), dostanou stav
    # volby MZ_TEST_HOOKS v MZ800EMU_TEST_HOOKS_BUILT (1 / 0); s 0 (binárka
    # bez háčků) skončí 77 (SKIP), ne selháním.
    if(MZ_TEST_HOOKS)
        set(MZ_TEST_HOOKS_ENV "MZ800EMU_TEST_HOOKS_BUILT=1")
    else()
        set(MZ_TEST_HOOKS_ENV "MZ800EMU_TEST_HOOKS_BUILT=0")
    endif()

    # Uložení diskety přes obnovovací kopii (rc-save E2a) s vloženou chybou
    # z proměnné MZ800EMU_TEST_SAVE_FAULT: chyba originálu nechá kopii shodnou
    # s pamětí a originál bez zkrácení, chyba obou kopií originál nezmění,
    # kopie vedle obrazu nejde -> náhradní v <cfg>/rescue, opakování uloží
    # a kopii smaže. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_media_safe_save
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_safe_save.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_safe_save PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe;fdc"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # Ukončení bez GUI s neuloženým obrazem diskety (rc-save E2b): headless
    # po počtu snímků, s timeoutem a s MCP TCP, MCP pipe přes shutdown i EOF;
    # chyba originálu (kopie v logu a v result.json), chyba obou kopií (data
    # ztracena), náhradní kopie v profilu; kód 5 místo 0, konkrétnější kód
    # zůstává, bez chyby dosavadní kód 0. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_exit_media_unsaved
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_exit_media_unsaved.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_exit_media_unsaved PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe;fdc;automation"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # media_insert s bytes_b64 INI nemění (S35; dřív cesta dočasného souboru
    # mcp-media-* v INI): po vložení s cestou a pak s bytes_b64 má INI dál
    # cestu a další start ji otevře (fdc0_fd0, qd, ide8), neúspěšné vložení
    # diskety INI nevyčistí, páska jako hlídač. Dočasný soubor mcp-media-*
    # po ukončení nezůstane; IDE8 ho smaže po vysunutí, vložení jiného
    # obrazu a ukončení (S37). Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_media_insert_b64_ini
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_insert_b64_ini.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_insert_b64_ini PROPERTIES
        LABELS  "e2e;mcp;pipe;ide8;fdc;qd;cmt;cfg"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # cdl_export jmenuje soubor, na kterém selhal; history_get hlásí, jestli
    # se nahrává a které řádky platí. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_cdl_history_report
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cdl_history_report.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cdl_history_report PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # media_insert s `ro` u diskety (podnět mz800new-cc 2026-12-11): s `path`
    # ochrana jako přepínač v menu i v INI, bez `ro` podle INI, s `bytes_b64`
    # jen pro vložený obraz; chráněná disketa se při vysunutí neuloží.
    add_test(
        NAME    mcp_media_insert_fdc_ro
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_insert_fdc_ro.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_insert_fdc_ro PROPERTIES
        LABELS  "e2e;mcp;pipe;fdc;cfg"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # Start bez prodlevy a ukončení hned po startu (S36): první pause po
    # hello odpoví hned (dřív asi 1 s v pipe), shutdown hned po hello, po
    # ping a po 300 ms uloží INI se stejnými sekcemi jako běh s pause (dřív
    # INI neuložil); hlídač --headless --exit-after-frames 1. MCP pipe bez
    # --no-save-ini, mz800emu. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_start_shutdown_ini
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_start_shutdown_ini.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_start_shutdown_ini PROPERTIES
        LABELS  "e2e;mcp;pipe;cfg"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )

    # Vlákna háčků konfigurace (S47): s MZ800EMU_CFG_THREAD_AUDIT emulátor
    # zapíše vlákno a vlastníka každého háčku; háčky modulů UI smí volat jen
    # hlavní vlákno, háčky jádra po startu vlákna emulátoru jen to. MCP pipe
    # a --headless --exit-after-frames 1, mz800emu. S48: settings_get klíčů
    # UI (čte hlavní vlákno) i jádra, settings_set, uložení INI za běhu
    # (testovací hák MZ800EMU_TEST_CFG_SAVE_MCP_CMD), MCP pipe a headless
    # s MCP TCP. Bez binárky 77.
    add_test(
        NAME    mcp_cfg_thread_owner
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cfg_thread_owner.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cfg_thread_owner PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe;cfg"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # Volby oken Disassembly (disasm_main_*, disasm_extra<N>_* v sekci
    # [DEBUGGER]) registruje ui_debugger_cfg_init(): starý INI bez nich je
    # po běhu obsahuje s výchozími hodnotami, nevýchozí hodnoty se načtou
    # a uloží zpět, háčky volá hlavní vlákno (kontrolní záznam vláken).
    # Běhy --headless --exit-after-frames 1, mz800emu. Bez binárky 77.
    add_test(
        NAME    mcp_disasm_cfg_persist
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_disasm_cfg_persist.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_disasm_cfg_persist PROPERTIES
        LABELS  "e2e;cfg;debugger"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # Úklid opuštěných dočasných souborů při startu: mcp-media-XXXXXX
    # v dočasném adresáři systému (start MCP pipe) a <INI>.tmp-XXXXXX vedle
    # INI (start bez --no-save-ini). Zmizí jen starý soubor přesného jména;
    # čerstvý, podobně pojmenované a adresář zůstanou. Dočasný adresář
    # systému test emulátoru podstrčí proměnnými TMP / TEMP / TMPDIR, mimo
    # vlastní dočasný adresář nic nevytváří. mz800emu. Bez binárky 77.
    add_test(
        NAME    mcp_stale_temp_cleanup
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_stale_temp_cleanup.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_stale_temp_cleanup PROPERTIES
        LABELS  "e2e;mcp;pipe;cfg"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # --mcp-pipe --help vypíše volby režimu pipe (g_pipe_known_options),
    # ne tabulku hlavního programu s volbami, které pipe odmítne. Porovnává
    # jména voleb ve výpisech --help, --mcp-pipe --help a --help --mcp-pipe;
    # proces skončí před inicializací (žádné okno). Bez binárky 77.
    add_test(
        NAME    mcp_pipe_help
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_pipe_help.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_pipe_help PROPERTIES
        LABELS  "e2e;mcp;pipe;cli"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # Běh bez okna na stroji bez zobrazovacího serveru (Linux, BSD): --headless
    # i --mcp-pipe zkusí ovladač videa dummy, výslovné --video-driver se
    # nenahrazuje. Jiná platforma nebo bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_headless_no_display
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_headless_no_display.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_headless_no_display PROPERTIES
        LABELS  "e2e;mcp;pipe;cli"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # Quick Disk po přepnutí ze zavaděče Unicard na MZ-1F11 (periph_attach
    # jako volba v menu, S36): vloží obraz z INI a cestu nechá (dřív prázdná
    # mechanika a smazaná cesta), zpět na zavaděč cestu nemění, bez cesty
    # v INI nic nevloží. S37: vysunutí zavaděče a bytes_b64 s neexistujícím
    # obrazem v INI cestu MZ-1F11 nemění. MCP pipe bez --no-save-ini,
    # mz800emu. Bez binárky 77.
    add_test(
        NAME    mcp_qd_unicard_switch
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_unicard_switch.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_unicard_switch PROPERTIES
        LABELS  "e2e;mcp;pipe;qd;cfg"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    # INI [UNICARD] firmware (identifikátor modulu firmwaru z registru,
    # devdoc/unicard/firmware-moduly.md) a zpětná kompatibilita s fw_version:
    # klíč firmware má přednost, starší INI jen s fw_version, neznámý
    # identifikátor, chybějící sekce. Uložené INI po ukončení. MCP pipe bez
    # --no-save-ini, mz800emu. Bez binárky 77.
    add_test(
        NAME    mcp_unicard_ini_firmware
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_unicard_ini_firmware.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_ini_firmware PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard;cfg"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    # Přejímací zkouška firmwaru Unicard uc3-0.37: samotest uctest.mzf
    # (Martin Lukášek, UC-UniMgr, GPL-3; tests/data/unicard/uc3-0.37/ i se
    # zdrojem a licencí). Karta bez kabelu, pass = FAILED 0. Bez binárky 77.
    add_test(
        NAME    mcp_unicard_uctest
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_unicard_uctest.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_uctest PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 600
        SKIP_RETURN_CODE 77
    )
    # Totéž s kabelem a svazkem cloud: proti malému HTTP serveru na 127.0.0.1
    # (unicard_cloud_server.py), režim offline s tabulkou jmen pro test DNS (E7b-5).
    add_test(
        NAME    mcp_unicard_uctest_cloud
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_unicard_uctest.py --cloud
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_uctest_cloud PROPERTIES
        LABELS  "e2e;mcp;pipe;unicard"
        TIMEOUT 600
        SKIP_RETURN_CODE 77
    )
    # CLI volby disketových mechanik --fdd, --fdd<N>, --fdd-readonly:
    # vložení do FDC0 i FDC1, nahrazení disku z INI, zápis cesty do INI,
    # read-only jen pro běh; chyby voleb (kód 1) a chyby při inicializaci
    # (odpojený FDC1, vadný obraz: headless kód 3). Pipe a headless.
    add_test(
        NAME    mcp_cli_fdd
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_fdd.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cli_fdd PROPERTIES
        LABELS  "e2e;mcp;pipe;fdc"
        TIMEOUT 300
    )
    message(STATUS "  tests/mcp: registered mcp_cli_fdd "
                   "(Python ${Python3_VERSION})")

    # CLI volby Quick Disku --qd a --qd-readonly: obraz .mzq a .qdf (vyrobí
    # test), adresář (virtuální QD), nahrazení obrazu z INI a přepnutí ze
    # zavaděče Unicard, cesta do INI, read-only jen pro běh, --no-save-ini,
    # --run-mzf-device qd; chyby se stejnými kódy jako --fdd (1 a 3).
    # mz1500emu celý scénář, mz800emu a mz700emu-pal část. Pipe a headless.
    add_test(
        NAME    mcp_cli_qd
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_qd.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cli_qd PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cli_qd "
                   "(Python ${Python3_VERSION})")

    # Virtuální Quick Disk (adresář MZF) pod monitorem ROM MZ-800: zavedení
    # z IPL, QS do adresáře a výpis QD; soubor MZF z QS se musí shodovat
    # s hlavičkou a tělem, které totéž QS zapíše do obrazu MZQ. Obrazy
    # i soubory vyrábí test. mz800emu, pipe.
    add_test(
        NAME    mcp_qd_virtual_rom
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_virtual_rom.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_virtual_rom PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_qd_virtual_rom "
                   "(Python ${Python3_VERSION})")

    # Dva emulátory ukládají na virtuální Quick Disk do stejného adresáře:
    # dočasný soubor má každý svůj a přerušené uložení po sobě nic nenechá.
    # Dvě pipe, bez TCP. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_qd_virtual_two_emus
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_virtual_two_emus.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_virtual_two_emus PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_qd_virtual_two_emus "
                   "(Python ${Python3_VERSION})")

    # Přístupy monitoru ROM k SIO Quick Disku nad obrazem MZQ (QF, QS, QD, QL):
    # otisk posloupnosti IN/OUT na porty 0F4h až 0F7h a výsledného obrazu
    # zaznamenaný před etapou E4b qd-lib (QDF jako stopa) - emulace MZQ se
    # nesmí změnit. Pipe, bez TCP. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_qd_sio_mzq
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_sio_mzq.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_sio_mzq PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_qd_sio_mzq "
                   "(Python ${Python3_VERSION})")

    add_test(NAME mcp_qd_external_write
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_external_write.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_tests_properties(mcp_qd_external_write PROPERTIES
        LABELS "e2e;mcp;pipe;qd" TIMEOUT 300 SKIP_RETURN_CODE 77)

    add_test(NAME mcp_rrd11
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_rrd11.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_tests_properties(mcp_rrd11 PROPERTIES
        LABELS "e2e;mcp;pipe;rrd" TIMEOUT 180 SKIP_RETURN_CODE 77)

    add_test(NAME mcp_sfd800
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_sfd800.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_tests_properties(mcp_sfd800 PROPERTIES
        LABELS "e2e;mcp;pipe;fdc" TIMEOUT 180 SKIP_RETURN_CODE 77)

    # Vestavěné monitory MZ-700: PAL 1Z-013A, NTSC 1Z-009A.
    # Pipe, bez TCP. Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_mz700_rom_versions
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz700_rom_versions.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz700_rom_versions PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 90
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz700_rom_versions "
                   "(Python ${Python3_VERSION})")

    # Perioda blikání kurzoru (PC6 obvodu 8255) na všech strojích.
    # Pipe, bez TCP. Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_cursor_blink_period
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cursor_blink_period.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cursor_blink_period PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cursor_blink_period "
                   "(Python ${Python3_VERSION})")

    # Write Gate mechaniky Quick Disku = RTS kanálu A: bez něj se do obrazu
    # MZQ ani QDF nezapíše nic. Pipe, bez TCP. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_qd_write_gate
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_write_gate.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_write_gate PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_qd_write_gate "
                   "(Python ${Python3_VERSION})")

    # Konec bloku "CRC" v obrazu MZQ nezávisí na datech: QS s hlavičkou
    # a tělem, kterým XOR vyjde 0, i do adresářového Quick Disku. Pipe, bez
    # TCP. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_qd_block_end
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_block_end.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_block_end PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_qd_block_end "
                   "(Python ${Python3_VERSION})")

    # Export CDL při ukončení: běh bez sběru nepřepíše nulami export
    # z dřívějšího běhu. Pipe, bez TCP. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_cdl_exit_export
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cdl_exit_export.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cdl_exit_export PROPERTIES
        LABELS  "e2e;mcp;pipe;cdl"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cdl_exit_export "
                   "(Python ${Python3_VERSION})")

    # Volba zařízení, kterou uživatel po načtení snapshotu změní a vrátí
    # zpět, se uloží do INI. Pipe, bez TCP. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_snapshot_ini_user_change
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_snapshot_ini_user_change.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_snapshot_ini_user_change PROPERTIES
        LABELS  "e2e;mcp;pipe;snapshot"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_snapshot_ini_user_change "
                   "(Python ${Python3_VERSION})")

    # Quick Disk: QDF vložený jako stopa (etapa E4b qd-lib). Monitor ROM nad
    # prázdným QDF (QF, QS, QD, QL), rozbor stopy (mezery, 16h, CRC-16),
    # výpis knihovny a snapshot uprostřed zápisu. Pipe, bez TCP. Bez binárky
    # 77 (SKIP).
    add_test(
        NAME    mcp_qd_sio_qdf
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_sio_qdf.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_sio_qdf PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_qd_sio_qdf "
                   "(Python ${Python3_VERSION})")

    # Quick Disk přes knihovnu qd (etapa E4 qd-lib): výpis souborů (qd_dir)
    # a kopie obrazu do MZQ / QDF (qd_save_as), i obraz vložený z QDF
    # a ztrátový převod s vadným CRC. Pipe, bez TCP. Bez binárky 77 (SKIP).
    add_test(
        NAME    mcp_qd_dir_save_as
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_qd_dir_save_as.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_qd_dir_save_as PROPERTIES
        LABELS  "e2e;mcp;pipe;qd"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_qd_dir_save_as "
                   "(Python ${Python3_VERSION})")

    # Snapshot obnoví i čekající GDG událost (GitHub issue #6): stav po
    # snapshot_load přes "špinavý" stroj + run se shoduje s během bez
    # loadu (všechny 4 binárky, fáze s každou čekající GDG událostí);
    # dřív MZ-800 spadl (0xC0000005) a jinde ujel raster nebo CTC1.
    # Pipe, bez TCP. Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_snapshot_gdg_event
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_snapshot_gdg_event.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_snapshot_gdg_event PROPERTIES
        LABELS  "e2e;mcp;pipe;snapshot"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_snapshot_gdg_event "
                   "(Python ${Python3_VERSION})")

    # Bit CKSW (Superimpose, 0CF07h bit 7) na MZ-800: řádek 1120 místo 1136
    # pxCLK, načtení bitu na sestupné hraně HBLN (zápis před ní zkrátí už
    # tento řádek, za ní až další), snímek 349440 pxCLK, souvislý absolutní
    # čas, snapshot uprostřed krátkého řádku. Pipe, bez TCP. Bez binárky 77.
    add_test(
        NAME    mcp_gdg_cksw
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gdg_cksw.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gdg_cksw PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gdg_cksw "
                   "(Python ${Python3_VERSION})")

    # Obraz a čekací takty GDG ve scénářích shodných s C modelem netlistu GDG
    # (emu-experiments gdg-fuzz): zápisy do registrů GDG a do VRAM v dané
    # poloze řádku, otisk snímku a délky cyklů. Pipe, bez TCP. Bez binárky 77.
    add_test(
        NAME    mcp_gdg_netlist_golden
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gdg_netlist_golden.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gdg_netlist_golden PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 600
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gdg_netlist_golden "
                   "(Python ${Python3_VERSION})")

    # Chování GDG podle měření analyzátorem na skutečném MZ-800: čtení
    # 0E008h bez bitu CKSW, TEMPO po 228 řádcích, snapshot starší verze
    # drží periodu 229 řádků. Pipe, bez TCP. Bez binárky 77.
    add_test(
        NAME    mcp_gdg_hw_meas
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gdg_hw_meas.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gdg_hw_meas PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gdg_hw_meas "
                   "(Python ${Python3_VERSION})")

    # Opravy GDG podle měření na MZ-800, druhá série (emu-experiments
    # hw-fixes): čítač adresy řádku při přepnutí režimu MZ-700 / grafika,
    # paleta po návratu z režimu MZ-700. Pipe, bez TCP. Bez binárky 77.
    add_test(
        NAME    mcp_gdg_hw_fixes
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gdg_hw_fixes.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gdg_hw_fixes PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gdg_hw_fixes "
                   "(Python ${Python3_VERSION})")

    # Překreslení řádků po změně geometrie obrazu (320 / 640, CKSW) bez
    # ohledu na to, co ji změnilo: RESET z 640x200 a zápis DMD za volného
    # běhu (pauza by border označila sama). Pipe, bez TCP. Bez binárky 77.
    add_test(
        NAME    mcp_gdg_geometry_redraw
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gdg_geometry_redraw.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gdg_geometry_redraw PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gdg_geometry_redraw "
                   "(Python ${Python3_VERSION})")

    # MZ-800, režim MZ-700: zápis do VRAM (znaky, atributy, CG-RAM) přes
    # registr WF a čtení přes RF, i do rozšířené VRAM. Měřicí program
    # tests/data/mz700_vram_wf/wf700_meas1.mzf, hodnoty změřené na skutečném
    # MZ-800. Pipe, bez TCP. Bez binárky 77.
    add_test(
        NAME    mcp_mz700_vram_wf
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz700_vram_wf.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz700_vram_wf PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # MZ-800, režim MZ-700: čtení přes RF s rovinou II, IV a SEARCH vidí latch
    # čtvrtého video čtení buňky 39 posledního řádku. Měřicí program
    # tests/data/mz700_vram_wf/wf700_meas2.mzf, hodnoty změřené na skutečném
    # MZ-800. Pipe, bez TCP. Bez binárky 77.
    add_test(
        NAME    mcp_mz700_rf_latch
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz700_rf_latch.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz700_rf_latch PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )

    # Záznamy vstupů pořízené verzí 1564848f (tests/data/replay) při 100 %
    # a 150 %: přehrání musí doběhnout do konce. Hlídá, že termín 20ms
    # události u starého snapshotu zůstává podle původní verze a že klíč
    # s termínem není v otisku stavu. MZ-800, pipe. Bez binárky 77.
    add_test(
        NAME    mcp_replay_legacy_speed
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_legacy_speed.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_legacy_speed PROPERTIES
        LABELS  "e2e;mcp;pipe;replay"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_replay_legacy_speed "
                   "(Python ${Python3_VERSION})")

    # Stránkované čtení Trace Suite (trace_status / trace_read): krátký běh
    # jen v RAM čitelný za běhu i po stopu, raw_b64 = chunk soubory, čas
    # cputrack = kotvy chunků i s přijetím přerušení, segment_replaced po
    # restartu, marklog se jménem značky. MZ-800, pipe.
    add_test(
        NAME    mcp_trace_read
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_trace_read.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_trace_read PROPERTIES
        LABELS  "e2e;mcp;pipe;trace"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_trace_read "
                   "(Python ${Python3_VERSION})")

    # Paměť zachycení zvuku přes MCP: trace_read audio_* = CSV, PCM výřez
    # 44100 Hz stereo = WAV bajt po bajtu, souhrn (nota PSG, posun SDL cesty
    # o snímek), zachycení jen do paměti a segment_replaced. Pipe, MZ-800.
    add_test(
        NAME    mcp_audio_read
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_read.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_read PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_read "
                   "(Python ${Python3_VERSION})")

    # Výška tónu podle krystalu: tón CTC0 (režim 3) a PSG v sdl.wav
    # i reference.wav do +-0,1 centu od krystal / dělič (MZ-800, MZ-1500,
    # MZ-700 PAL a NTSC, pokud binárky existují); kmitočet přes okno 4 s.
    # Pipe; měří obsah WAV zachycení, ne reálný čas, proto bez RUN_SERIAL.
    add_test(
        NAME    mcp_audio_crystal_pitch
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_crystal_pitch.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_crystal_pitch PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_crystal_pitch "
                   "(Python ${Python3_VERSION})")

    # Souvislá fáze zvukového výstupu: stálý tón PSG i CTC0 (PAL i NTSC)
    # v sdl.wav bez postranních složek z délky bloků, výška a počet vzorků.
    # Pipe, MAX SPEED; měří obsah WAV, ne reálný čas.
    add_test(
        NAME    mcp_audio_phase_sidebands
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_phase_sidebands.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_phase_sidebands PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_phase_sidebands "
                   "(Python ${Python3_VERSION})")

    # Výřezy emu_audio_capture_pcm po snímcích na sebe navazují (reference
    # i SDL cesta, PAL i NTSC, 100 %, 50 % a 200 %). Pipe.
    add_test(
        NAME    mcp_audio_pcm_frames
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_pcm_frames.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_pcm_frames PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_pcm_frames "
                   "(Python ${Python3_VERSION})")

    # Vysoký tón PSG bez falešného basu v sdl.wav: průměr výchylky přes
    # interval vzorku místo bodového vzorku (MZ-800, MZ-1500, nejhorší ze
    # 6 fází mřížky bloků; děliče 28 až 45 nejvýš o 6 dB nad reference.wav,
    # dělič 20 se zbytkovou chybou drženého konce snímku výkon pásma nejvýš
    # o 12 dB). Pipe, asi 1 min.
    add_test(
        NAME    mcp_audio_psg_bass
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_psg_bass.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_psg_bass PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_psg_bass "
                   "(Python ${Python3_VERSION})")

    # Výřezy emu_audio_capture_pcm podle snímku z indexu hranic: rozsah
    # i obsah snímku po přepsání souhrnu při vlastní rychlosti a její změně
    # (PAL i NTSC), kontrakt konce zachycení (jen uzavřené snímky) a stav
    # porovnání reference a SDL při vlastní rychlosti. Pipe, asi 70 s.
    add_test(
        NAME    mcp_audio_pcm_frame_index
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_pcm_frame_index.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_pcm_frame_index PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_pcm_frame_index "
                   "(Python ${Python3_VERSION})")

    # Čtení zachyceného zvuku po přepsání PCM (paměť PCM 1 s): výřez podle
    # snímku vrátí jen zachované vzorky okna (zcela, částečně přepsaný
    # i zachovaný snímek, 100, 50 a 200 %, oba proudy, PAL i NTSC,
    # stránkování), souhrn porovná jen společné vzorky (lag 0 a 1 snímek,
    # ruční i automatický konec) a živé čtení při běžícím zachycení.
    # Pipe, asi 45 s.
    add_test(
        NAME    mcp_audio_pcm_overwrite
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_pcm_overwrite.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_pcm_overwrite PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_pcm_overwrite "
                   "(Python ${Python3_VERSION})")

    # Okno souhrnu zvuku podle uložených hranic snímků: pro každý snímek
    # (MZ-800, MZ-1500, MZ-700 NTSC) okno souhrnu = výřez audio_capture_pcm,
    # počet dvojic = průnik, sousedé navazují; pořadí worst_frames z PCM
    # (i u dvousekundového stropu) a worst_frames_detail; klient rozbalující
    # dvojice [snímek, diff_rms]. Pipe.
    add_test(
        NAME    mcp_audio_summary_window
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_audio_summary_window.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_audio_summary_window PROPERTIES
        LABELS  "e2e;mcp;pipe;audio"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_audio_summary_window "
                   "(Python ${Python3_VERSION})")

    # Záznam zápisů do paměti (ramlog) přes MCP: insn_pc, old/new, PUSH,
    # LDIR, dotazy kdo zapsal, malý ring, přijetí přerušení, banking RAM/VRAM
    # a plány WF REPLACE, reset a snapshot, bitová shoda se zapnutým záznamem,
    # MZ-700 a MZ-1500 (pokud binárky existují). Pipe.
    add_test(
        NAME    mcp_ramlog
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_ramlog.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_ramlog PROPERTIES
        LABELS  "e2e;mcp;pipe;ramlog"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_ramlog "
                   "(Python ${Python3_VERSION})")

    # Pokrytí kódu (coverage) přes MCP: stavy větví všech druhů podmíněných
    # instrukcí, úroveň detail (samomodifikace, DD 00, kapacita, řetěz 65 prefixů), vstup do
    # obsluhy přerušení, stránkování a kurzor, export JSON a CSV, bitová
    # shoda se zapnutým pokrytím, MZ-700 a MZ-1500 (pokud binárky existují).
    add_test(
        NAME    mcp_coverage
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_coverage.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_coverage PROPERTIES
        LABELS  "e2e;mcp;pipe;coverage"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_coverage "
                   "(Python ${Python3_VERSION})")

    # Klasifikace čtení paměti: datové čtení hned za instrukcí (POP ze
    # SP = PC, LD A,(nn) s nn = PC) je data - CDL r a zastavení MEM_R
    # breakpointu; MZ-800, MZ-700 a MZ-1500 (pokud binárky existují).
    add_test(
        NAME    mcp_mem_read_kind
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mem_read_kind.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mem_read_kind PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mem_read_kind "
                   "(Python ${Python3_VERSION})")

    # Sběrnice volitelných zařízení (devbus, plán D1) bez zařízení:
    # get_devices, periph_* s id zařízení, settings_set, regions_list a zápis
    # na 0E010h / 0E00Ch na MZ-700 PAL a NTSC; get_devices na MZ-800.
    add_test(
        NAME    mcp_devbus_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_devbus_e2e.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_devbus_e2e PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 240
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_devbus_e2e "
                   "(Python ${Python3_VERSION})")

    # PCG-700 (HAL) jako zařízení devbus: program v RAM zapíše glyf kódu 80h
    # přes 0E010h-0E012h, kontrola bodů snímku, HSW NOM, SSW OFF, COPY
    # z CG-ROM, snapshot round-trip; MZ-700 PAL a NTSC, MZ-800 bez zařízení.
    add_test(
        NAME    mcp_pcg700_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_pcg700_e2e.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_pcg700_e2e PROPERTIES
        LABELS  "e2e;mcp;pipe;pcg700"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_pcg700_e2e "
                   "(Python ${Python3_VERSION})")

    # 80sloupcový kit SUC (zařízení devbus suc80) na MZ-700 PAL a NTSC:
    # latch 0E00Ch, obraz 80 sloupců z get_frame_screenshot_raw, volba
    # atributů, reset, snapshot round-trip, chování bez zařízení.
    add_test(
        NAME    mcp_suc80_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_suc80_e2e.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_suc80_e2e PROPERTIES
        LABELS  "e2e;mcp;pipe;suc80"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_suc80_e2e "
                   "(Python ${Python3_VERSION})")

    # 80sloupcová karta K&P (zařízení devbus kp80, plán D4): porty 70h-73h,
    # program v RAM, VRAM karty, device_screenshot druhého monitoru, fosfor,
    # překreslení v pauze, snapshot, reset; MZ-700 PAL a NTSC. Navíc všechna
    # tři zařízení MZ-700 naráz (PCG-700 + SUC + K&P) se snapshot round-trip.
    add_test(
        NAME    mcp_kp80_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_kp80_e2e.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_kp80_e2e PROPERTIES
        LABELS  "e2e;mcp;pipe;kp80"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_kp80_e2e "
                   "(Python ${Python3_VERSION})")

    # Mapa vlastníků sběrnice (plán D6 bus-model): get_bus_map před a po
    # připojení K&P / PCG-700 / SUC, statická tabulka MZ-700, include a
    # only_mapped, bus_peek (devbus, deska, idle, chyby), settings_set
    # DEVBUS/conflict a DEVBUS/bus_idle; na mz800emu supported false.
    add_test(
        NAME    mcp_bus_map_e2e
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bus_map_e2e.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bus_map_e2e PROPERTIES
        LABELS  "e2e;mcp;pipe;devbus"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_bus_map_e2e "
                   "(Python ${Python3_VERSION})")

    # Přístup debuggeru k portu zařízení devbus bez WAIT (plán D5, N-D5-5):
    # BP s podmínkou port[0x71]! a karta K&P s wait = 8 nemění časování
    # programu, io_read / io_write v pauze nemění čas.
    add_test(
        NAME    mcp_devbus_dbg_wait
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_devbus_dbg_wait.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_devbus_dbg_wait PROPERTIES
        LABELS  "e2e;mcp;pipe;kp80;devbus"
        TIMEOUT 150
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_devbus_dbg_wait "
                   "(Python ${Python3_VERSION})")

    # Regiony VRAM 700 po 2 KB (plán D5, N-D5-4): velikost, jméno, čtení
    # a zápis horní poloviny na MZ-700 PAL a MZ-1500.
    add_test(
        NAME    mcp_vram700_regions
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_vram700_regions.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_vram700_regions PROPERTIES
        LABELS  "e2e;mcp;pipe;regions"
        TIMEOUT 150
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_vram700_regions "
                   "(Python ${Python3_VERSION})")

    # Region CG-ROM na MZ-700: výčet (4 KB, jen pro čtení, bez adresy na
    # sběrnici), čtení, odmítnutý zápis a shoda s RAM karty PCG-700 plněnou
    # po zapnutí z CG-ROM.
    add_test(
        NAME    mcp_mz700_cgrom_region
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz700_cgrom_region.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz700_cgrom_region PROPERTIES
        LABELS  "e2e;mcp;pipe;regions"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz700_cgrom_region "
                   "(Python ${Python3_VERSION})")

    # get_video_text_dump vrací textovou VRAM, kterou CPU vidí na 0D000h
    # a 0D800h (plán D7, N-D6-1): na mz800emu v režimu MZ-700 dřív CG-RAM;
    # mz700emu-pal a mz1500emu jako kontrola.
    add_test(
        NAME    mcp_video_text_dump
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_video_text_dump.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_video_text_dump PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 200
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_video_text_dump "
                   "(Python ${Python3_VERSION})")

    # Sonda port[N] (Watch, podmínka BP) bere jen položky katalogu I/O
    # aktuální platformy (plán D7, N-D6-9): na mz700emu-pal a mz1500emu
    # vrací pro 0CEh, 0D0h, 0D4h, 0F0h latch, ne zrcadla MZ-800.
    add_test(
        NAME    mcp_port_probe_platform
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_port_probe_platform.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_port_probe_platform PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 200
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_port_probe_platform "
                   "(Python ${Python3_VERSION})")

    # Wrapper čte čísla [MCP] z INI šestnáctkově jako cfgfile (plán D5,
    # N-D5-1): rotace logu podle size_mb / keep z GUI. Bez emulátoru
    # a bez balíku mcp (funkce se berou ze zdroje přes ast).
    add_test(
        NAME    mcp_wrapper_ini_unsigned
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_wrapper_ini_unsigned.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_wrapper_ini_unsigned PROPERTIES
        LABELS  "mcp;wrapper"
        TIMEOUT 60
    )
    message(STATUS "  tests/mcp: registered mcp_wrapper_ini_unsigned "
                   "(Python ${Python3_VERSION})")

    # Znak se SHIFT v sekvenci HID: SHIFT o snímek dřív než klávesa (plán
    # D5, N-D5-2). Program v RAM čte SHIFT a klávesu v různých okamžicích
    # skenu; MZ-700 PAL.
    add_test(
        NAME    mcp_hid_shift
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_hid_shift.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_hid_shift PROPERTIES
        LABELS  "e2e;mcp;pipe;hid"
        TIMEOUT 150
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_hid_shift "
                   "(Python ${Python3_VERSION})")

    # Port I/O debuggeru v pauze neposune čas emulace (plán D5, N-D5-6):
    # io_read / io_write portu 74h na MZ-700 PAL, MZ-800 a MZ-1500.
    add_test(
        NAME    mcp_dbgapi_io_paused_time
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_dbgapi_io_paused_time.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_dbgapi_io_paused_time PROPERTIES
        LABELS  "e2e;mcp;pipe;io"
        TIMEOUT 200
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_dbgapi_io_paused_time "
                   "(Python ${Python3_VERSION})")

    # Postupné hledání proměnných (memsearch) a Freeze Bytes přes MCP:
    # pauza i běžící program, undo/redo, ruční vyřazení, MemExt PEHU (128
    # kusů, bp_hint MMEXT_BANK), VRAM plane bez adresy, BCD, MZ-700/1500.
    add_test(
        NAME    mcp_memsearch
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_memsearch.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_memsearch PROPERTIES
        LABELS  "e2e;mcp;pipe;memsearch"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_memsearch "
                   "(Python ${Python3_VERSION})")

    # Běh ukončený podmínkou (headless): návratové kódy, result.json,
    # --exit-after-frames, --timeout-*, --exit-on-pc/--fail-on-pc/
    # --exit-on-write/--exit-on-out, --bpt, chyby voleb (kód 3), dopsání
    # artefaktů při nenulovém kódu, determinismus, všechny 4 binárky,
    # akce exit / stop v pipe a přes MCP TCP (jen pauza).
    add_test(
        NAME    mcp_headless_exit
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_headless_exit.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_headless_exit PROPERTIES
        LABELS  "e2e;mcp;cli;automation"
        TIMEOUT 300
    )
    message(STATUS "  tests/mcp: registered mcp_headless_exit "
                   "(Python ${Python3_VERSION})")

    # Konfigurační soubor, který program sám uložil, se načte bez varování
    # (celý kořen konfigurace); staré nesmyslné hodnoty prvků BOOL se jednou
    # nahradí výchozí; hodnoty 0 a [UNICARD] managed_fdc přežijí dva běhy.
    # Běhy bez okna s ukládáním INI do dočasného adresáře; mz800emu nutný,
    # binárky MZ-700 a MZ-1500, pokud jsou. Bez mz800emu 77.
    add_test(
        NAME    mcp_cfg_ini_roundtrip
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cfg_ini_roundtrip.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cfg_ini_roundtrip PROPERTIES
        LABELS  "e2e;cli;config"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # Kontrola nových verzí při startu (S44, S44b): --headless a --mcp-pipe
    # s novým i starším INI (perioda nevyplněná) kontrolu nespustí a
    # perioda zůstane UNKNOWN; NEVER z INI platí dál; --no-version-check
    # i zastaralý alias --no-first-run-windows vynechají i kontrolu, která
    # by podle INI byla na řadě. S MZ_GUI_TESTS=1 i start s oknem: s
    # --no-version-check bez výchozí periody, bez něj výchozí týdně a při
    # prvním startu poslední kontrola dnešek (MCP TCP settings_get). Proxy
    # na nepoužívaný místní port, žádná síť. Bez mz800emu 77.
    add_test(
        NAME    mcp_version_check_first_run
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_version_check_first_run.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_version_check_first_run PROPERTIES
        LABELS  "e2e;cli;config"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )

    # Snapshot uloží a obnoví skrytý stav Z80 (WZ, čekající INT/NMI,
    # total_cycles); starý snapshot bez hidden_state nastaví výchozí
    # hodnoty resetu; snapshot hned po EI s aktivní linkou INT dá stejný
    # běh jako souvislý běh. Všechny 4 binárky, pipe. Bez binárek 77.
    add_test(
        NAME    mcp_snapshot_z80_hidden
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_snapshot_z80_hidden.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_snapshot_z80_hidden PROPERTIES
        LABELS  "e2e;mcp;pipe;snapshot"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_snapshot_z80_hidden "
                   "(Python ${Python3_VERSION})")

    # 8253 a příjem přerušení podle měření na HW: předstih žádosti o
    # přerušení před koncem instrukce (CTC2, procesor v HALT), pulz
    # režimu 4 na CTC0 a pozastavení čítání hradlem GATE0 v režimu 0.
    # MZ-800, pipe. Bez binárky 77.
    add_test(
        NAME    mcp_ctc8253_hw
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_ctc8253_hw.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_ctc8253_hw PROPERTIES
        LABELS  "e2e;mcp;pipe;peripherals"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_ctc8253_hw "
                   "(Python ${Python3_VERSION})")

    # Snapshot z jiné HW konfigurace se načte bezpečně: RAMdisk 1 MB do
    # procesu s 64 kB (dřív přetečení bufferu, load se zasekl), IDE8
    # připojený bez otevřeného obrazu zůstane odpojený. MZ-800, pipe.
    add_test(
        NAME    mcp_snapshot_load_safety
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_snapshot_load_safety.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_snapshot_load_safety PROPERTIES
        LABELS  "e2e;mcp;pipe;snapshot"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_snapshot_load_safety "
                   "(Python ${Python3_VERSION})")

    # Snapshot obnoví latch WAIT VRAM režimu MZ-700: druhý zápis do VRAM
    # ve viditelné části řádku po načtení má stejný WAIT jako v souvislém
    # běhu (dřív build MZ-700 latch neukládal). Všechny 4 binárky, pipe.
    add_test(
        NAME    mcp_snapshot_vram_latch
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_snapshot_vram_latch.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_snapshot_vram_latch PROPERTIES
        LABELS  "e2e;mcp;pipe;snapshot"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_snapshot_vram_latch "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500 a MZ-700: čekání procesoru u VRAM a rovin PCG, poloha obrazu (pipe)
    # -----------------------------------------------------------
    # Podle měření na skutečném MZ-1500 (2026-11-24): řádek 65 + 98 + 704 +
    # 45, čeká každý přístup do VRAM v okně řádku (i první a i mimo canvas),
    # rovina PCG o 5 T déle, RAM bez čekání. MZ-700 NTSC stejná čísla a dělič
    # CTC0 16, MZ-700 PAL řádek 81 + 225 + 704 + 126 a okno čekání podle měření na MZ-700 PAL.
    add_test(
        NAME    mcp_mz1500_vram_wait
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_vram_wait.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_vram_wait PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_vram_wait "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: překryv roviny PCG a CG-ROM v okně 0D000h (pipe)
    # -----------------------------------------------------------
    # Změřeno na stroji 2026-11-30: OUT 0E5h zapne překryv a příznak horní
    # oblasti nemění, OUT 0E6h ho zruší a vrátí stav před 0E5h; překryv ruší
    # jen 0E4h a 0E6h (0E0h až 0E3h mění jen stav pod ním). Navíc zápis do
    # okna s CG-ROM (zahodí se) a snapshot s aktivním překryvem. Vlastní
    # strojový kód v RAM.
    add_test(
        NAME    mcp_mz1500_pcg_banking
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_pcg_banking.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_pcg_banking PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_pcg_banking "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: breakpointy okna PCG Editor na skutečných zápisech (pipe)
    # -----------------------------------------------------------
    # Breakpoint znaku (rozsah, zóna PCG) a buňky (maska 0F7FFh, zóna VRAM_FB)
    # se stejnými parametry jako okno; zápisy procesoru s rovinou a s VRAM
    # v okně, zápis debuggeru do roviny breakpoint nespustí.
    add_test(
        NAME    mcp_mz1500_pcg_bp
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_pcg_bp.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_pcg_bp PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_pcg_bp "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: dávkový zápis rovin PCG přes záznam replay (pipe)
    # -----------------------------------------------------------
    # Tři zápisy region_write do rovin znaku nahrazené v kopii záznamu jednou
    # událostí regions_write_multi (zápis okna PCG Editor): --replay-verify
    # projde s překreslením i bez něj, přehrání zapíše vzor do tří rovin,
    # změněný bajt dávky se pozná jako rozdíl v otisku stavu.
    add_test(
        NAME    mcp_mz1500_pcg_write_multi
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_pcg_write_multi.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_pcg_write_multi PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_pcg_write_multi "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-800: dávkový zápis do CG-RAM s překreslením obrazu (pipe)
    # -----------------------------------------------------------
    # Záznam vstupů se zápisem debuggeru do CG-RAM; kopie s událostí
    # regions_write_multi (zápis okna Character Generator): --replay-verify
    # projde s překreslením i bez něj, přehrání zapíše vzor, za běhu
    # překreslení zveřejní právě jeden obraz navíc, změněný bajt dávky se
    # pozná jako rozdíl v otisku stavu.
    add_test(
        NAME    mcp_cgram_write_multi
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cgram_write_multi.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cgram_write_multi PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cgram_write_multi "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-700 a MZ-800: úprava CG-ROM za běhu (pipe)
    # -----------------------------------------------------------
    # Zápis do regionu cgrom: na MZ-700 se obraz překreslí, na MZ-800
    # se obraz ani CG-RAM nezmění (kreslí z CG-RAM) a po resetu ROM
    # zkopíruje upravený znak do CG-RAM; snapshot úpravu nese a načtení
    # snapshotu bez ní úpravu zahodí; úprava přežije reset; záznam vstupů
    # se zápisem do CG-ROM se ověří i přehraje.
    foreach(_cgrom_m mz700 mz800)
        add_test(
            NAME    mcp_cgrom_live_edit_${_cgrom_m}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_cgrom_live_edit.py ${_cgrom_m}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_cgrom_live_edit_${_cgrom_m} PROPERTIES
            LABELS  "e2e;mcp;pipe"
            TIMEOUT 120
            SKIP_RETURN_CODE 77
        )
    endforeach()
    message(STATUS "  tests/mcp: registered mcp_cgrom_live_edit_mz700, "
                   "mcp_cgrom_live_edit_mz800 (Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-700: dávkový zápis do RAM karty PCG-700 (pipe)
    # -----------------------------------------------------------
    # Záznam vstupů se zápisem debuggeru do regionu device karty; kopie
    # s událostí regions_write_multi (zápis okna Character Generator):
    # --replay-verify projde bez překreslení i s ním, přehrání najde region
    # karty a zapíše vzor, změněný bajt dávky dá rozdíl v otisku stavu.
    add_test(
        NAME    mcp_pcg700_write_multi
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_pcg700_write_multi.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_pcg700_write_multi PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_pcg700_write_multi "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: PA4 obvodu Z80 PIO = OUT0 čítače 0 bez inverze (pipe)
    # -----------------------------------------------------------
    # Podle schématu MZ-1500, chování BASICu (MUSIC) a měření na stroji
    # 2026-11-30: PA4 = OUT0 bez inverze, PA5 = OUT2; přerušení brány A
    # s úrovní HIGH přijde až po doběhnutí čítače 0 (PA4) i čítače 2 (PA5).
    # Snapshot starší verze s GATE0 = 1 při 0E008h = 0 se načte s GATE0 = 0.
    add_test(
        NAME    mcp_mz1500_pio_pa4
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_pio_pa4.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_pio_pa4 PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_pio_pa4 "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: port 0E8h bez hlasové karty (pipe)
    # -----------------------------------------------------------
    # Podle schématu je bit 4 bez karty 0; čekací smyčka VOICE BASICu
    # MZ-5Z001 musí doběhnout.
    add_test(
        NAME    mcp_mz1500_voice_port
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_voice_port.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_voice_port PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 90
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_voice_port "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: skládání barvy bodu - text, vrstva PCG, paleta 0F1h (pipe)
    # -----------------------------------------------------------
    # Změřeno na stroji 2026-11-30 (konektor T-6): paleta působí na výslednou
    # barvu (text i PCG, i při 0F0h bit 0 = 0), index 0 PCG je vždy průhledný,
    # bit 1 portu 0F0h staví PCG nad popředí textu, okraj černý. Paleta po
    # resetu identita (na stroji neměřeno). Vlastní obsah VRAM a rovin PCG.
    add_test(
        NAME    mcp_mz1500_pcg_colors
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_pcg_colors.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_pcg_colors PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_pcg_colors "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: nástroje MCP pro PCG (znaky, mapa obrazovky) (pipe)
    # -----------------------------------------------------------
    # Test zapíše do VRAM a rovin PCG sadu buněk testu skládání barvy
    # bodu a ověří odpovědi nástrojů pcg_* proti hodnotám spočítaným
    # z téže definice.
    add_test(
        NAME    mcp_mz1500_pcg_tools
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_pcg_tools.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_pcg_tools PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_pcg_tools "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: ovládání okna PCG Editor přes MCP (pipe)
    # -----------------------------------------------------------
    # Bez okna emulátoru vrátí příkazy pcg_window_* chybu; s testovací
    # výjimkou MZ800EMU_TEST_PCG_WINDOW_NO_GUI=1 (tělo okna bez kreslení)
    # test projde celý řetězec dispatch -> vlákno UI -> lepidlo -> tělo
    # okna: rozvržení, výběr, úpravy s undo, sprity, export, sada znaků,
    # projekt, breakpoint, historie a běh emulace.
    add_test(
        NAME    mcp_mz1500_pcg_window
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_pcg_window.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_pcg_window PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_pcg_window "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-1500: obraz Quick Disku QDF, zavedení a ochrana proti zápisu (pipe)
    # -----------------------------------------------------------
    # Test si obraz QDF vyrobí z vlastního programu (pravé CRC-16/ARC),
    # zavede ho z nabídky IPL klávesou Q, ověří ochranu proti zápisu (SIO
    # RR0 CTS = 0) a že se soubor .qdf nezměnil.
    add_test(
        NAME    mcp_mz1500_qdf
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mz1500_qdf.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mz1500_qdf PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 150
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mz1500_qdf "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-700 a MZ-1500: čekací takt při čtení z monitorové ROM (pipe)
    # -----------------------------------------------------------
    # Podle měření na skutečném MZ-700 PAL (2026-11-24) a MZ-1500 (2026-11-25):
    # čtecí cyklus z ROM 0000h až 0FFFh trvá o 1 T déle, když je ROM připojená;
    # zápis, RAM na jejím místě (OUT 0E0h) a ostatní oblasti nečekají. MZ-800
    # nečeká (změřeno 2026-11-25, v režimu MZ-700 i MZ-800).
    add_test(
        NAME    mcp_rom_wait
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_rom_wait.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_rom_wait PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_rom_wait "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Unicard: čekací stavy portů 50h-53h, odposlech v 0.26, RTC 0.26 (pipe)
    # -----------------------------------------------------------
    # Podle měření vývojáře firmwaru (mail 2026-12-08): uc3 0.37 a 0.26
    # prodlužují přístupy na porty karty (průměr přes akumulátor desetin T),
    # 0.26 na MZ-700 a MZ-1500 prodlužuje odposlouchávané zápisy, RTC 0.26
    # přijme neplatné hodnoty a počítá s nimi dál.
    add_test(
        NAME    mcp_unicard_timing
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_unicard_timing.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_unicard_timing PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_unicard_timing "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-800: vektor IM 2 bez Z80 PIO = poslední bajt na sběrnici (pipe)
    # -----------------------------------------------------------
    # Ověřovací program tests/data/im2_vector/im2_vector.mzf dal na skutečném
    # MZ-800 (2026-11-26): bit 0 vektoru se nemaskuje; duch sběrnice je
    # poslední bajt čtení i zápisu paměti a I/O; v HALT bajt za HALT.
    add_test(
        NAME    mcp_im2_vector
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_im2_vector.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_im2_vector PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_im2_vector "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-800: krátký pulz INT z CTC2 vyvolaný zápisem na port (pipe)
    # -----------------------------------------------------------
    # Měřicí program tests/data/ctc2_int_pulse/ctc2_pulse.mzf dal na
    # skutečném MZ-800 (2026-12-28) u všech pulzů stejné místo přijetí.
    add_test(
        NAME    mcp_ctc2_int_pulse
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_ctc2_int_pulse.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_ctc2_int_pulse PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_ctc2_int_pulse "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-800: logika přerušení Z80 PIO (pipe)
    # -----------------------------------------------------------
    # Měřicí programy pio_int.mzf a pio_int2.mzf (tests/data/pio_int),
    # výsledky 63 scénářů ze skutečného MZ-800 (2026-12-28).
    add_test(
        NAME    mcp_pio_int
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_pio_int.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_pio_int PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_pio_int "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-800: poloha čtení v instrukci Z80 podle délek M-cyklů (pipe)
    # -----------------------------------------------------------
    # Měřicí program tests/data/z80_mcycle/zt_mcycle.mzf dal na skutečném
    # MZ-800 (2026-12-01) vzdálenosti čtení HBLN podle Zilog UM0080: INI,
    # IND, INIR čtou port v T13, LD A,(IX+d) a BIT b,(IX+d) data v T19.
    add_test(
        NAME    mcp_z80_mcycle
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_z80_mcycle.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_z80_mcycle PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_z80_mcycle "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-800: input_send_joystick i na portu bez zařízení (pipe)
    # -----------------------------------------------------------
    # Výchozí INI má joy1_type = joy2_type = NONE; stisk z MCP musí program
    # na portu 0F0h i 0F1h přečíst a po uvolnění zase klid 0FFh.
    add_test(
        NAME    mcp_joy_none
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_joy_mcp_none.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_joy_none PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_joy_none "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # MZ-800: bity 6 a 7 portů joysticku = poslední bajt na sběrnici (pipe)
    # -----------------------------------------------------------
    # Měřicí program tests/data/joy_bus/joy_bus.mzf dal na skutečném MZ-800
    # bez joysticku (2026-12-01): IN A,(n) FFh, IN r,(C) 7Fh, INI/IND/INIR
    # BFh; volný port 0A0h A0h, 68h, A2h.
    add_test(
        NAME    mcp_joy_bus
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_joy_bus.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_joy_bus PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_joy_bus "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Zápis na mapované porty v režimu MZ-800 (pipe)
    # -----------------------------------------------------------
    # Měřicí program tests/data/gate800/gate800.mzf dal na skutečném MZ-800
    # (2026-12-25): v režimu MZ-800 se zápis na 0E003h, 0E004h a 0E008h
    # neprovede, bit GATE0 přepnutí režimů přežije.
    add_test(
        NAME    mcp_gate800
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gate800.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gate800 PROPERTIES
        LABELS  "e2e;mcp;pipe;gdg"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gate800 "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Pásky TMZ ve Virtual CMT a načtení MZF ROM na všech platformách (pipe)
    # -----------------------------------------------------------
    # Data v tests/data/cmt/ (kontroluje je unit test cmt_testdata):
    # --cmt .tmz --cmt-play a ROM z boot menu načte první program, seznam
    # bloků po emu_cmt_open, seek na blok 1 a druhý program, Pause 0 mezi
    # programy zastaví pásku; seek na blok při PLAY a v pauze hraje blok od
    # začátku a celý; varování emu_cmt_open u pásky s blokem, který
    # player neumí; ROM RHEAD/RDATA načte MZF z --cmt na mz700emu-pal,
    # mz1500emu a mz800emu.
    add_test(
        NAME    mcp_cmt_tmz
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_tmz.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_tmz PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cmt_tmz "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Záznam do pásky přes MCP (pipe): nová páska, záznam hran z programu
    # v RAM, výsledek stop (recorded), uložení, export bloku, varování
    # neuložených změn u eject a open během nahrávání (100x), reset během
    # nahrávání nahrávání nezastaví.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_cmt_record
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_record.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_record PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cmt_record "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Úpravy pásky přes MCP (pipe): import dvou MZF, přesun, smazání,
    # pole unsaved a modified v cmt_tape_list, uložení do TMZ
    # a znovuotevření, export celé pásky do WAV, chyby mimo STOP
    # a neplatné bloky, odmítnutí při záznamu a přehrávání vstupů.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_cmt_edit
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_edit.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_edit PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cmt_edit "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Nástroje nad páskou přes MCP pipe - analýza surového
    # bloku (WAV z exportu bloku), Replace s MZF bajtově shodným
    # s původním, informace o pásce, kontrola, převod profilu, přísné
    # typy parametrů, záznam vstupů (čtení povolené, změny odmítnuté).
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_cmt_analyze
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_analyze.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_analyze PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cmt_analyze "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Kazeta přes MCP jako okno Virtual CMT: CMT hack jen ve STOP,
    # Load directly, krok po přehratelných blocích, nová pole resource
    # pásky (stav, soubor, délka, pozice, strop 256 bloků), záznam
    # a přehrávání vstupů, alias block_id, rec_autostop_s.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_cmt_parity
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_parity.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_parity PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cmt_parity "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # input_send_keys v kódování ascii: CR z '\r', '\r\n' i '\n',
    # nenapsatelné znaky v poli skipped a ve varování.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_send_keys_text
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_send_keys_text.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_send_keys_text PROPERTIES
        LABELS  "e2e;mcp;pipe;hid"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_send_keys_text "
                   "(Python ${Python3_VERSION})")

    # Python wrapper MCP (mcp-server/mcp_server.py) se aspoň přeloží do
    # bajtkódu: chybu syntaxe jinak odhalí jen stdio e2e test, který bez
    # .venv přeskočí. -I = izolovaný režim, nic z cwd.
    add_test(
        NAME    mcp_server_py_compile
        COMMAND ${Python3_EXECUTABLE} -I -c
                "import py_compile, sys; py_compile.compile(sys.argv[1], cfile=sys.argv[2], doraise=True)"
                ${CMAKE_SOURCE_DIR}/mcp-server/mcp_server.py
                ${CMAKE_CURRENT_BINARY_DIR}/mcp_server_py_compile.pyc
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(mcp_server_py_compile PROPERTIES
        LABELS  "mcp;python"
        TIMEOUT 60
    )

    # Převod rychlosti wrapperu (emu_cmt_tape_convert_block): 2, "2", "2:1" = hodnota, kterou bere C,
    # bool odmítnut; čisté funkce vyjmuté z mcp_server.py (bez balíku mcp).
    add_test(
        NAME    mcp_wrapper_speed_unit
        COMMAND ${Python3_EXECUTABLE} -I
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_wrapper_speed.py
                ${CMAKE_SOURCE_DIR}/mcp-server/mcp_server.py
                ${CMAKE_SOURCE_DIR}/src/libs/cmtspeed/cmtspeed.h
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(mcp_wrapper_speed_unit PROPERTIES
        LABELS  "mcp;python"
        TIMEOUT 60
    )

    # Jména v dokumentaci pro agenty (docs/agent/*.md) proti kódu: nástroje
    # emu_cmt_*, resource emulator://periph/cmt*, pojmenované parametry
    # a pole tabulek označených <!-- field-table: ... --> / <!-- result-table -->
    # (mcp_server.py a handlery dispatch.c); čte jen zdrojové texty.
    add_test(
        NAME    mcp_agent_docs_names
        COMMAND ${Python3_EXECUTABLE} -I
                ${CMAKE_CURRENT_SOURCE_DIR}/test_agent_docs_names.py
                ${CMAKE_SOURCE_DIR}/docs/agent
                ${CMAKE_SOURCE_DIR}/mcp-server/mcp_server.py
                ${CMAKE_SOURCE_DIR}/src/emulator/mcp/dispatch.c
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(mcp_agent_docs_names PROPERTIES
        LABELS  "mcp;python;docs"
        TIMEOUT 60
    )

    # SAVE z ROM (@WHEAD + @WDATA), export MZF, zpětné načtení ROM a surový
    # blok jen z hlavičky: jeden test na binárku (izolace, kratší timeout).
    # Chybějící binárka = FAIL (všechny čtyři se sestavují).
    foreach(_rs_bin mz800emu mz700emu-pal mz700emu-ntsc mz1500emu)
        add_test(
            NAME    mcp_cmt_rom_save_${_rs_bin}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_record.py --rom-save ${_rs_bin}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_cmt_rom_save_${_rs_bin} PROPERTIES
            LABELS  "e2e;mcp;pipe;cmt"
            TIMEOUT 180
        )
        # Totéž se zapnutým CMT hackem (Direct, výchozí nové konfigurace):
        # hrana PC3 programu rozjede nahrávání, MZF bajtově shodné, LOAD
        # zpět přes patch; přehrávání s hackem beze změny.
        add_test(
            NAME    mcp_cmt_rom_save_direct_${_rs_bin}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_record.py --rom-save-direct ${_rs_bin}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_cmt_rom_save_direct_${_rs_bin} PROPERTIES
            LABELS  "e2e;mcp;pipe;cmt"
            TIMEOUT 180
        )
        # Direct Save (výchozí nové konfigurace): SAVE z ROM bez Record uloží
        # blok MZF hned, VERIFY z ROM proti otevřenému bloku (OK i chyba),
        # LOAD zpět, druhý soubor jako další blok, Record + Direct Save,
        # direct_save false vrátí původní bajty ROM, na mz800emu rewind
        # záznamu vstupů po přímém uložení.
        add_test(
            NAME    mcp_cmt_direct_save_${_rs_bin}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_direct_save.py --machine ${_rs_bin}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_cmt_direct_save_${_rs_bin} PROPERTIES
            LABELS  "e2e;mcp;pipe;cmt"
            TIMEOUT 180
        )
    endforeach()


    # -----------------------------------------------------------
    # MZT s hlavičkou CMTSPEED (UniCMT) a vlastní délky pulzů (pipe)
    # -----------------------------------------------------------
    # Páska LOADER + CMTSPEED + DATA: ROM z boot menu nahraje LOADER,
    # ten přes RHEAD/RDATA díl za hlavičkou. Hlavička 1x -> nahraje,
    # 3x -> ROM nenahraje, 3x s per-blok pulzy 1x přes MCP -> nahraje;
    # výchozí vlastní pulzy přes cmt_set_property custom_pulses.
    add_test(
        NAME    mcp_cmt_unicmt_mzt
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmt_unicmt_mzt.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmt_unicmt_mzt PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 300
    )
    message(STATUS "  tests/mcp: registered mcp_cmt_unicmt_mzt "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7d1: snapshot nepřepíše uživatelské INI (pipe)
    # -----------------------------------------------------------
    # Tři procesy mz800emu s ukládaným INI: A pořídí snapshot
    # s nevýchozími nastaveními, B0 je referenční běh bez snapshotu,
    # B1 snapshot načte. Preference (CMT, plnění MEMEXT, záloha Pezik)
    # se neobnoví, stav stroje (připojení a typy periferií, FW Unicardu,
    # druhý PSG) se obnoví jen pro běh; INI B1 po ukončení = INI B0.
    add_test(
        NAME    mcp_snapshot_ini
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_snapshot_ini.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_snapshot_ini PROPERTIES
        LABELS  "e2e;mcp;pipe;snapshot"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_snapshot_ini "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7d1b: zadní přepínač SW1 MZ-800 (INI + CLI, TCP)
    # -----------------------------------------------------------
    # --run-mzf s výchozím INI, [MZ800] mode_switch = MZ800,
    # --mode-switch=800 a INI MZ800 + --mode-switch=700: DMD a paleta
    # na exec adrese odpovídají módu, který ROM podle bitu 1 statusu
    # nastaví; --mode-switch=900 skončí chybou.
    add_test(
        NAME    mcp_mode_switch
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mode_switch.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_mode_switch PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_mode_switch "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7d1c: get_periph_gdg - řadič VRAM (WF/RF) a HW scroll MZ-800
    # -----------------------------------------------------------
    # Program zapíše WF, RF a registry scrollu; odpověď nese objekty
    # vramctrl a hwscroll (scroll v jednotkách portu).
    add_test(
        NAME    mcp_periph_gdg_vramctrl
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_periph_gdg_vramctrl.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_periph_gdg_vramctrl PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_periph_gdg_vramctrl "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7d1d: screenshot_save_to_file - area, scale, crop
    # -----------------------------------------------------------
    # Rozměry PNG pro výchozí, canvas+native, scale 2 a ořez;
    # ořez mimo obraz je chyba parametrů.
    add_test(
        NAME    mcp_screenshot_options
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_screenshot_options.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_screenshot_options PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 60
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_screenshot_options "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7d1e: série screenshotů (screenshot_series_*)
    # -----------------------------------------------------------
    # Statický obraz + only_changed -> 1 soubor, všechny snímky -> N souborů,
    # druhý start a stop bez série jsou chyby.
    add_test(
        NAME    mcp_screenshot_series
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_screenshot_series_e2e.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_screenshot_series PROPERTIES
        LABELS  "e2e;mcp;tcp"
        TIMEOUT 90
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_screenshot_series "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7d2: rozsahové breakpointy (addr_end / addr_match_mode, pipe)
    # -----------------------------------------------------------
    # bp_create_with_init s addr_end bez RANGE vrátí warning (BP vznikne,
    # hlídá jen addr), s RANGE ne; bp_list ukazuje addr_end,
    # addr_match_mode a addr_mask.
    add_test(
        NAME    mcp_bp_addr_range
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bp_addr_range.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bp_addr_range PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_bp_addr_range "
                   "(Python ${Python3_VERSION})")

    # PC_EXEC breakpoint s RANGE / MASK nastaveným po vytvoření
    # (bp_create_with_init, bp_update) a po vypnutí a zapnutí opravdu
    # zastaví (přestavba bptmap).
    add_test(
        NAME    mcp_bp_pc_range_hit
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bp_pc_range_hit.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bp_pc_range_hit PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 60
    )

    # -----------------------------------------------------------
    # Událost paused po zastavení na dočasném breakpointu (pipe)
    # -----------------------------------------------------------
    # run_until_addr, step_over přes CALL a step_out vyšlou paused
    # s reason "run_to"; uživatelský BP s nesplněnou podmínkou na cíli
    # dočasný BP nezakryje; uživatelský BP bez podmínky dá jedinou
    # událost (reason "breakpoint").
    add_test(
        NAME    mcp_run_to_paused_event
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_to_paused_event.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_to_paused_event PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_run_to_paused_event "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Krokování přes hranici snímku neztratí krok (pipe)
    # -----------------------------------------------------------
    # Blok konce snímku dřív vybíral frontu dbgapi i během kroku a další
    # STEP_INTO se ztratil: step_n posunul PC o krok méně na každé hranici
    # snímku. 20x step_n 1000 nad NOPy + jednotlivé step_into přes hranici.
    add_test(
        NAME    mcp_step_frame_boundary
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_step_frame_boundary.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_step_frame_boundary PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger"
        TIMEOUT 300
    )
    message(STATUS "  tests/mcp: registered mcp_step_frame_boundary "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Řízení běhu: čísla běhů, wait_stop, deadline, pause(if_run_seq) (pipe)
    # -----------------------------------------------------------
    # deadline v emulovaném čase (snímky, ms), determinismus délky běhu,
    # resumed + jediný paused, step_over přes CALL = běh, wait_stop timeout,
    # podmíněná pauza, přerušený run(frames) nezastaví další běh, historie.
    add_test(
        NAME    mcp_run_control
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_control.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_control PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_run_control "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # SHA-256 u čtení paměti, regionů a obrazu (pipe)
    # -----------------------------------------------------------
    # mem_read / region_read sha256 proti hashlib, want_data false,
    # frame_hash stabilní v pauze a shodný se screenshotem, změna po
    # zápisu do VRAM.
    add_test(
        NAME    mcp_read_sha256
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_read_sha256.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_read_sha256 PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_read_sha256 "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # state_observe - registry a okna paměti z jednoho okamžiku (pipe)
    # -----------------------------------------------------------
    # Za běhu konzistence registru a slova v paměti (kontrola, že dvě
    # samostatná volání neshodu zachytí), v pauze run_seq a hash okna
    # proti mem_read, okna regionů podle druhu, limity, sekce a hashe.
    add_test(
        NAME    mcp_state_observe
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_state_observe.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_state_observe PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_state_observe "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Podmíněné zápisy - expected_sha256 a expected (pipe + CLI)
    # -----------------------------------------------------------
    # mem_write, mem_write_force, region_write, set_register a
    # set_cpu_flags s podmínkou v pauze i za běhu; odmítnutý zápis se
    # nezaznamená do záznamu vstupů a --replay-verify skončí kódem 0.
    add_test(
        NAME    mcp_conditional_writes
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_conditional_writes.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_conditional_writes PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_conditional_writes "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Záznam a přehrání vstupů (pipe + headless CLI)
    # -----------------------------------------------------------
    # Záznam kláves a zápisů debuggeru, odmítnutí zásahu mimo hranici
    # snímku, přehrání v novém procesu se shodným stavem, --replay-verify
    # (kód 0, upravený záznam kód 4 na správném snímku), odchýlení.
    add_test(
        NAME    mcp_replay
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger;replay"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_replay "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Média v záznamu vstupů (kazeta, disk) přes MCP (pipe)
    # -----------------------------------------------------------
    # Záznam začne uprostřed hrající kazety (boot z CMT) s DSK v mechanice,
    # ovládání kazety přes MCP = události cmt; --replay-verify v novém
    # procesu bez pásky a disku kód 0, záznam bez pásky kód 4, originální
    # soubory beze změny.
    add_test(
        NAME    mcp_replay_media
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_media.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_media PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger;replay"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_replay_media "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Stav stopy QDF v otisku záznamu vstupů (pipe)
    # -----------------------------------------------------------
    # Záznam začne uprostřed zápisu na QDF (QS v monitoru ROM), interval
    # otisků 1 snímek: přehrání i návrat do čtení QD bez rozjetí, změněné
    # rozpracované CRC ve startovním snapshotu = rozjetí periph hned ve
    # snímku 0; u MZQ se stav stopy do otisku nezapisuje. Bez binárky 77
    # (SKIP).
    add_test(
        NAME    mcp_replay_qdf
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_qdf.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_qdf PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger;replay;qd"
        TIMEOUT 600
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_replay_qdf "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Checkpointy záznamu vstupů: rewind a seek přes MCP (pipe)
    # -----------------------------------------------------------
    # Záznam v ROM monitoru s rewindem: zápis po checkpointu zmizí, soubor
    # má rerecord_count 1; --replay-verify v novém procesu kód 0; seek
    # dopředu / zpět / znovu dopředu dá stejný stav, rewind při přehrávání,
    # přehrávání doběhne bez rozjetí.
    add_test(
        NAME    mcp_replay_rewind
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_rewind.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_rewind PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger;replay"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_replay_rewind "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Záznam vstupů ukončený --exit-after-frames (CLI)
    # -----------------------------------------------------------
    # Smyčka IN = konec snímku uvnitř instrukce; pauza z callbacku konce
    # snímku nesmí posunout poslední bod hranice snímku: --replay-verify
    # záznamů různé délky v novém procesu kód 0.
    add_test(
        NAME    mcp_replay_exit_boundary
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_exit_boundary.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_exit_boundary PROPERTIES
        LABELS  "e2e;replay"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_replay_exit_boundary "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Regiony plné sestavy MZ-800 přes MCP (pipe)
    # -----------------------------------------------------------
    # MemExt Luftner + RAMdisk STD 16 MB + PEZIK 68h = 532 regionů:
    # regions_list vrátí všechny (dřív useknuto na 128), region_write
    # a region_read na ID nad 512 fungují, ID = count je chyba.
    add_test(
        NAME    mcp_regions_full_config
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_regions_full_config.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_regions_full_config PROPERTIES
        LABELS  "e2e;mcp;pipe;regions"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_regions_full_config "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Staré region_id po změně HW (pipe, dva procesy)
    # -----------------------------------------------------------
    # Snapshot s RAMdiskem 64K načtený do procesu s 16M: region_read a
    # region_write se starým ID skončí chybou "stale region id", ne
    # čtením za koncem bufferu RAMdisku (dřív access violation).
    add_test(
        NAME    mcp_regions_stale
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_regions_stale.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_regions_stale PROPERTIES
        LABELS  "e2e;mcp;pipe;regions"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_regions_stale "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Drain na hranici akce BP jen pro řídicí příkazy (pipe)
    # -----------------------------------------------------------
    # MEM_W BP s akcí continue: get_raster_pos za běhu se vykoná vždy na
    # hranici snímku (ne uprostřed instrukce), pauza projde, stav v pauze
    # je konzistentní.
    add_test(
        NAME    mcp_bp_action_drain
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bp_action_drain.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bp_action_drain PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_bp_action_drain "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Byte backstop akcí BP nezastaví samotný trace (pipe)
    # -----------------------------------------------------------
    # Práh 1 MB: trace přes MCP bez BP doběhne run 60 snímků, trace
    # spuštěný akcí BP backstop zastaví (stopped_by bp_action_saturation).
    add_test(
        NAME    mcp_trace_backstop
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_trace_backstop.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_trace_backstop PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger;trace"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_trace_backstop "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Seek zpět přes checkpoint s PSG v běhu (pipe)
    # -----------------------------------------------------------
    # Snapshot ukládá fázi krokování PSG: přehrání po seeku zpět přes
    # checkpoint se nerozjede na části periph (čítače kanálů PSG).
    add_test(
        NAME    mcp_replay_seek_psg
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_seek_psg.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_seek_psg PROPERTIES
        LABELS  "e2e;mcp;pipe;debugger;replay"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_replay_seek_psg "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Čtení paměti debuggerem nespouští MEM_R breakpoint (pipe)
    # -----------------------------------------------------------
    # mem_read a dasm přes adresu s MEM_R BP nezmění hits ani nevyšlou
    # breakpoint_hit; čtení CPU (LD A,(nn)) BP dál spustí.
    add_test(
        NAME    mcp_debugger_read_no_mem_r_bp
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_debugger_read_no_mem_r_bp.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_debugger_read_no_mem_r_bp PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_debugger_read_no_mem_r_bp "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # IRQ / NMI inject bez HW linky INT (pipe)
    # -----------------------------------------------------------
    # irq_inject při EI skočí do obsluhy IM 2, nmi_inject při IFF1 = 0 na
    # 0066h, irq_inject při DI čeká do EI.
    add_test(
        NAME    mcp_irq_nmi_inject
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_irq_nmi_inject.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_irq_nmi_inject PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_irq_nmi_inject "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Rámce přerušení ve stínovém zásobníku (pipe)
    # -----------------------------------------------------------
    # Probuzení z HALT (IM 2, NMI, IM 0 RST): rámec má návrat za HALT
    # a step_out z obsluhy zastaví za HALT; PUSH BC v IM 0 rámec nevytvoří.
    add_test(
        NAME    mcp_callstack_irq_frames
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_callstack_irq_frames.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_callstack_irq_frames PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_callstack_irq_frames "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # InsnPC a FrameCycle ve výrazech breakpointů (pipe)
    # -----------------------------------------------------------
    # MEM_W BP s InsnPC zastaví na zápisu dané instrukce, PC je u MEM_W
    # za instrukcí; FrameCycle = Cycle - Frame * takty snímku.
    add_test(
        NAME    mcp_bp_expr_insnpc
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bp_expr_insnpc.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bp_expr_insnpc PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_bp_expr_insnpc "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Výstup akcí BP log a stop přes MCP (kanál bplog, pipe)
    # -----------------------------------------------------------
    # MEM_W BP s log ve smyčce, PC_EXEC BP se stop, filtry, přetečení
    # ringu (gap, lost) a bplog_clear (nový segment).
    add_test(
        NAME    mcp_bplog
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bplog.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bplog PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_bplog "
                   "(Python ${Python3_VERSION})")

    # Jméno breakpointu přes MCP vydrží bez auto_name (N66): vytvoření,
    # změna adresy, bp_update jména, auto_name true; čte se z bplog (pipe).
    add_test(
        NAME    mcp_bp_name
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bp_name.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bp_name PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_bp_name "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Zápis paměti debuggerem nespouští MEM_W breakpoint (pipe)
    # -----------------------------------------------------------
    # mem_write a region_write (Logical) přes adresu s MEM_W BP nezmění
    # hits ani nevyšlou breakpoint_hit; zápis CPU (LD (nn),A) BP spustí.
    add_test(
        NAME    mcp_debugger_write_no_mem_w_bp
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_debugger_write_no_mem_w_bp.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_debugger_write_no_mem_w_bp PROPERTIES
        LABELS  "e2e;mcp;pipe;breakpoints"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_debugger_write_no_mem_w_bp "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Kanál marklog přes trace_* (pipe)
    # -----------------------------------------------------------
    # trace_start/reset/save/stop přijmou channel "marklog"; BP s akcí
    # mark zapíše manifest a neprázdný chunk do adresáře z INI.
    add_test(
        NAME    mcp_trace_marklog
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_trace_marklog.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_trace_marklog PROPERTIES
        LABELS  "e2e;mcp;pipe;trace"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_trace_marklog "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Trace-suite: čas záznamů konzistentní i na konci snímku (CLI)
    # -----------------------------------------------------------
    # hwlog (HS hrany bez decimace), iorqlog a intlog na MZ-800, MZ-700 PAL
    # a MZ-1500: pxclk_total = screens_total * pxclk_per_screen +
    # pxclk_in_screen u každého záznamu (HS_END posledního řádku nesl číslo
    # snímku o 1 menší).
    add_test(
        NAME    mcp_trace_time
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_trace_time.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_trace_time PROPERTIES
        LABELS  "e2e;trace"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_trace_time "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Cputrack: bajty instrukce z fetch, ne z paměti po vykonání (pipe)
    # -----------------------------------------------------------
    # LD (3001h),A na 3001h přepíše vlastní opkód; záznam musí mít
    # délku 3 a bajty 32 01 30 (dřív 1 bajt 00h = NOP).
    add_test(
        NAME    mcp_cputrack_insn_bytes
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cputrack_insn_bytes.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cputrack_insn_bytes PROPERTIES
        LABELS  "e2e;mcp;pipe;trace"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_cputrack_insn_bytes "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Cputrack formát v3: registry po / před instrukcí, synchronizace
    # po zápisu registru, filtr podle registru, trace_status (pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_cputrack_regs
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cputrack_regs.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cputrack_regs PROPERTIES
        LABELS  "e2e;mcp;pipe;trace"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_cputrack_regs "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Cputrack: čas záznamů přes hranice chunků a po skoku času
    # (načtení snapshotu), formát v2 i v3 (pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_cputrack_time
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cputrack_time.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cputrack_time PROPERTIES
        LABELS  "e2e;mcp;pipe;trace"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_cputrack_time "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # run_until_tstate s target_ticks: zastavení na čase GDG v emu
    # vlákně, přesný začátek instrukce, breakpoint před cílem (pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_run_until_ticks
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_until_ticks.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_until_ticks PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_run_until_ticks "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Pauza a rozběh nemění okamžik přijetí přerušení (zastavení na
    # HALT po EI při trvalém INT, porovnání s během bez pauzy, pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_pause_int_timing
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_pause_int_timing.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_pause_int_timing PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_pause_int_timing "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # replay_goto: stav v čase přehrávání, křížová kontrola s trace
    # cputrack v3 (přerušení, LDIR), breakpointy, checkpoint (pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_replay_goto
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_goto.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_goto PROPERTIES
        LABELS  "e2e;mcp;pipe;replay"
        TIMEOUT 240
    )
    message(STATUS "  tests/mcp: registered mcp_replay_goto "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Watch nemění stav stroje ani s `!` (watch_eval, watch_list, pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_watch_no_side_effects
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_watch_no_side_effects.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_watch_no_side_effects PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_watch_no_side_effects "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Revize stavu state_rev: čtení nemění, zápisy a běh zvednou,
    # expected_state_rev, if_state_rev_differs, záznam vstupů (pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_state_rev
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_state_rev.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_state_rev PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_state_rev "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Breakpoint na obsazené adrese: bp_add a bp_create_with_init hlásí
    # enabled / conflict_id / warning, MEM_W se kvůli PC_EXEC nevypne,
    # addr_hex v bp_add, bp_create_with_init, bp_list, run_until_addr (pipe)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_bp_dup
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_bp_dup.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_bp_dup PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_bp_dup "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Otisk stroje machine_hash a úplnost revize stavu (pipe): u všech
    # nástrojů druhu MUTATES "změnil se otisk => změnila se state_rev",
    # čtecí nástroje nemění otisk ani revizi, ABA.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_machine_hash
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_machine_hash.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_machine_hash PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 200
    )
    message(STATUS "  tests/mcp: registered mcp_machine_hash "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Uložení a načtení snapshotu nezmění stav stroje (pipe): otisk před
    # uložením = otisk po prvním i druhém načtení, i uprostřed snímku.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_snapshot_roundtrip
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_snapshot_roundtrip.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_snapshot_roundtrip PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_snapshot_roundtrip "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Číslo kroku (time.step): krok vpřed +1, snapshot ho obnoví, reset ho
    # nenuluje, záznam zastavení nese start_step a stop_step.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_step_count
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_step_count.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_step_count PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
    )
    message(STATUS "  tests/mcp: registered mcp_step_count "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Krok zpět při přehrávání (step_back): invariant N kroků vpřed a zpět
    # (číslo kroku, čas, PC, otisk stroje) na sdílených programech
    # tt_programs.py, count, začátek osy, přerušení, breakpoint v cestě.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_step_back
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_step_back.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_step_back PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    # Totéž na ostatních platformách (bez bodu s paletou MZ-800).
    foreach(_sb_bin mz700emu-pal mz1500emu)
        add_test(
            NAME    mcp_step_back_${_sb_bin}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_step_back.py ${_sb_bin}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_step_back_${_sb_bin} PROPERTIES
            LABELS  "e2e;mcp;pipe"
            TIMEOUT 900
        )
    endforeach()
    message(STATUS "  tests/mcp: registered mcp_step_back "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Karta GIDE: porty na sběrnici, čtení beze změny karty, Bus Map,
    # periph_attach / media_insert / settings_set, jeden zapisovatel na soubor.
    # Opakování na dalších platformách je v MZ_FULL_TESTS.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_gide
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gide.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gide PROPERTIES
        LABELS  "e2e;mcp;pipe;gide"
        TIMEOUT 300
    )
    foreach(_gide_bin mz700emu-pal mz1500emu)
        add_test(
            NAME    mcp_gide_${_gide_bin}
            COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/test_gide.py ${_gide_bin}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        )
        set_tests_properties(mcp_gide_${_gide_bin} PROPERTIES
            LABELS  "e2e;mcp;pipe;gide"
            TIMEOUT 300
        )
    endforeach()
    # Disky karty GIDE přes snapshot, záznam vstupů a historii kroků zpět.
    add_test(
        NAME    mcp_gide_state
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gide_state.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gide_state PROPERTIES
        LABELS  "e2e;mcp;pipe;gide"
        TIMEOUT 300
    )
    # Disk IDE8: adresace, jeden zapisovatel, chybějící obraz, snapshot, záznam.
    add_test(
        NAME    mcp_ide8
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_ide8.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_ide8 PROPERTIES
        LABELS  "e2e;mcp;pipe;ide8"
        TIMEOUT 180
    )
    # Ochrana disket, Quick Disku, IDE8 a GIDE po konci přehrávání záznamu vstupů.
    add_test(
        NAME    mcp_replay_end_media
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_replay_end_media.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_replay_end_media PROPERTIES
        LABELS  "e2e;mcp;pipe;ide8;gide"
        TIMEOUT 300
    )
    message(STATUS "  tests/mcp: registered mcp_gide, mcp_gide_state, mcp_ide8, mcp_replay_end_media "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Checkpointy kroku zpět: rozpočet paměti a ředění na dlouhém záznamu,
    # krátký checkpoint u cíle, začátek osy, zásobník volání po kroku zpět.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_tt_checkpoints
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_tt_checkpoints.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_tt_checkpoints PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    message(STATUS "  tests/mcp: registered mcp_tt_checkpoints "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Režim historie: krok zpět při běžném ladění bez záznamu (osa na
    # pozadí), řezy, poloha v minulosti, on_history_change, history_config.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_history
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_history.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_history PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    message(STATUS "  tests/mcp: registered mcp_history "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Klávesa držená z MCP přes zastavení, start a řez osy historie,
    # krok zpět a záznam vstupů (input_press_key / input_release_key).
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_key_hold
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_key_hold.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_key_hold PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_key_hold "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Zpětný Step Over, Step Out a Run to Cursor nad osou historie (pipe):
    # zrcadlo step_over, rekurze, přerušení, triky se zásobníkem, mez.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_step_back_over
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_step_back_over.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_step_back_over PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    message(STATUS "  tests/mcp: registered mcp_step_back_over "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Běh zpět k zásahu breakpointu (pipe): PC, podmínka, MEM_W,
    # bez vedlejších efektů, zásah na hranici checkpointu, mez.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_reverse_continue
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_reverse_continue.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_reverse_continue PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    message(STATUS "  tests/mcp: registered mcp_reverse_continue "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Dotaz last_write (pipe): ramlog a průchod dají totéž, stroj se
    # nezmění, nenalezeno s rozsahem, only_changes, seek, lastwriter().
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_last_write
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_last_write.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_last_write PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    message(STATUS "  tests/mcp: registered mcp_last_write "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Řetěz os historie (pipe, E3b): krok zpět přes zápis v pauze
    # a zpět vpřed, zásah v minulosti, tři hranice, Continue přes
    # hranici, tvrdý řez, rozpočet.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_history_chain
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_history_chain.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_history_chain PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    message(STATUS "  tests/mcp: registered mcp_history_chain "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Poloha řádku historie instrukcí, záložky a history_back (pipe, E6).
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_history_bookmark
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_history_bookmark.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_history_bookmark PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 900
    )
    message(STATUS "  tests/mcp: registered mcp_history_bookmark "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Quick Disk přes media_insert (pipe): neexistující obraz beze změny,
    # přepnutí na MZ-1F11 se ohlásí, ro, eject.
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_media_qd
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_media_qd.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_media_qd PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_media_qd "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Plotter MZ-1P16 v --headless (S12 Z2): bez okna zůstane připojený
    # podle startu (INI [MZ1P16] active); v GUI o připojení rozhoduje okno
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_plotter_headless
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_plotter_headless.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_plotter_headless PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_plotter_headless "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Periferie a nastavení za běhu (M21): media_state qd ro efektivní,
    # periph_attach/detach za běhu, settings_set do proměnné a do INI
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_periph_settings_live
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_periph_settings_live.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_periph_settings_live PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
    )
    message(STATUS "  tests/mcp: registered mcp_periph_settings_live "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # get_memory_map a memory_map ve state_observe podle mapování (N94)
    # -----------------------------------------------------------
    add_test(
        NAME    mcp_memory_map_kind
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_memory_map_kind.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_memory_map_kind PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 90
    )
    message(STATUS "  tests/mcp: registered mcp_memory_map_kind "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7e: port I/O a načtení MZF přes MCP za běhu emulace (pipe)
    # -----------------------------------------------------------
    # Regrese: io_write/io_read za běhu zastavil CPU a další port I/O
    # zablokoval MCP na ~240 s (drain dbgapi v callbacku konce snímku,
    # konec snímku zpracovaný podruhé). Pro mz700emu-pal, mz700emu-ntsc,
    # mz800emu a mz1500emu (chybí-li jen některá, test selže): io za běhu,
    # media_load_mzf + 0E0h/0E1h + PC za běhu, io v pauze na hranici
    # snímku, io za běhu programu s I/O ve smyčce. Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_dbgapi_io_running
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_dbgapi_io_running.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_dbgapi_io_running PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_dbgapi_io_running "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7f: CMT hack bez GUI nezablokuje emulační vlákno (pipe)
    # -----------------------------------------------------------
    # Regrese: se zapnutým CMT hackem OUT (01h) z ROM (boot menu MZ-800,
    # klávesa C) otevřel v headless blokující dialog výběru MZF, EMU vlákno
    # čekalo navždy a MCP vracelo "Emulator busy". Pro mz700emu-pal,
    # mz700emu-ntsc, mz800emu a mz1500emu (chybí-li jen některá, test
    # selže): OUT (01h) z programu v RAM, na MZ-800 navíc přesné posloupnosti
    # z bugreportu (klávesa C, cmt_open + play). Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_cmthack_headless
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmthack_headless.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmthack_headless PROPERTIES
        LABELS  "e2e;mcp;pipe;cmt"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cmthack_headless "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7g: run(frames) a deadline přesně i při čekání u VRAM (pipe)
    # -----------------------------------------------------------
    # Regrese: procesor, který neustále čeká u VRAM (MZ-1500: LDIR do
    # roviny PCG, jako mazání PCG po startu), zpracoval konec snímku
    # uvnitř instrukce a per-event blok s kontrolou cíle run(frames)
    # a drainem dbgapi se nespustil asi 10 snímků; run(frames=1) doběhl
    # 10 až 11 snímků. Pro všechny nalezené binárky: 20x run(1), 3x run(7)
    # a deadline frames=5 přesně. Bez binárek 77 (SKIP).
    add_test(
        NAME    mcp_run_frames_vram_wait
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_frames_vram_wait.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_frames_vram_wait PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 300
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_run_frames_vram_wait "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 7b: omezená odpověď MCP při zaseknutém emu vlákně
    # -----------------------------------------------------------
    # Testovací háček (proměnné prostředí MZ800EMU_TEST_STALL_*) zasekne
    # emu vlákno uprostřed get_registers; MCP musí odpovědět
    # "Emulator busy" do ~20 s, ping musí projít hned a emulátor se po
    # zaseknutí zotaví. Pipe, žádný TCP port.
    add_test(
        NAME    mcp_busy_stall
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_mcp_busy_stall.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_busy_stall PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 150
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_busy_stall "
                   "(Python ${Python3_VERSION})")

    # Příkaz poslaný hned za pause (krok, zápis při záznamu vstupů) vidí
    # emulaci zastavenou a dvě čtení za běhu leží v různých snímcích (drain
    # vykoná jen příkazy, které čekaly na jeho začátku; háček
    # MZ800EMU_TEST_DRAIN_LINGER_MS). Pipe, žádný TCP port.
    add_test(
        NAME    mcp_cmd_after_pause
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cmd_after_pause.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cmd_after_pause PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 120
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cmd_after_pause "
                   "(Python ${Python3_VERSION})")

    # run s frames poslaný hned po resetu za běhu doběhne (reset čekající
    # na provedení zastaví drain dbgapi; háček MZ800EMU_TEST_DRAIN_LINGER_MS
    # dostane oba příkazy do jednoho drainu). Pipe, žádný TCP port.
    add_test(
        NAME    mcp_run_after_reset
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_run_after_reset.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_run_after_reset PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_run_after_reset "
                   "(Python ${Python3_VERSION})")

    # -----------------------------------------------------------
    # Test 8: GUI bez audio zařízení (video-capture Task 23)
    # -----------------------------------------------------------
    # Spustí GUI mz800emu (otevře okno) s neexistujícím SDL_AUDIO_DRIVER
    # a volným MCP TCP portem; ověří start, varování v logu, tempo cca 50
    # snímků/s, MAX SPEED a zvuk video záznamu podle reality bez zařízení.
    # Kvůli oknu jen na vyžádání: bez MZ_GUI_TESTS=1 vrací 77 (SKIP).
    add_test(
        NAME    mcp_gui_no_audio
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_no_audio.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gui_no_audio PROPERTIES
        LABELS  "e2e;mcp;tcp;gui"
        TIMEOUT 180
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gui_no_audio "
                   "(Python ${Python3_VERSION}, needs MZ_GUI_TESTS=1)")

    # -----------------------------------------------------------
    # Zavření hlavního okna během inicializace emulátoru i po ní (S38)
    # -----------------------------------------------------------
    # Spustí GUI mz800emu opakovaně (otevře okno) a zavře hlavní okno
    # WM_CLOSE podle HWND 0,27 až 0,75 s po spuštění (60 běhů) a 0,8 až
    # 2,0 s po zviditelnění (10 běhů); kód procesu 0 a INI shodné
    # s referenčním během. Dřív MyImGui uvolněná při zničení okna
    # (g_gui dál ukazoval do uvolněné paměti): pád, prázdné INI, chybné
    # hodnoty viditelnosti oken. Jen Windows a jen s MZ_GUI_TESTS=1,
    # jinak 77 (SKIP).
    add_test(
        NAME    mcp_gui_close_during_init
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_close_during_init.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gui_close_during_init PROPERTIES
        LABELS  "e2e;gui"
        TIMEOUT 600
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gui_close_during_init "
                   "(Python ${Python3_VERSION}, needs MZ_GUI_TESTS=1)")

    # GUI: zavření okna s neuloženým obrazem diskety (rc-save E2b, E2c): po
    # --timeout-frames (result.json s kódem 2, GUI běží dál) zavření s chybou
    # uložení otevře dialog, "Quit anyway" skončí kódem 0 a result.json nese
    # týž kód; bez chyby bez dialogu, kód 0 a obraz uložený. Otevře okno,
    # proto jen s MZ_GUI_TESTS=1 a jen Windows (WM_CLOSE), jinak 77 (SKIP).
    add_test(
        NAME    mcp_gui_exit_media_unsaved
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_exit_media_unsaved.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gui_exit_media_unsaved PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;gui;fdc;automation"
        TIMEOUT 200
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )

    # GUI: dialog "Disk images not saved" (rc-save E2c): dvě neuložitelné
    # diskety, zavření, druhé zavření bez nového požadavku, Cancel quit
    # (emulace běží, média vložená, MCP TCP na volném portu), další zavření,
    # Save as obou, Quit = kód 0 bez druhého pokusu o uložení; originály
    # zamčené jiným procesem, Retry po odemčení = kód 0. Volby přes soubor
    # příkazu MZ800EMU_TEST_EXIT_DIALOG. Jen MZ_GUI_TESTS=1 a Windows.
    add_test(
        NAME    mcp_gui_exit_media_dialog
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_exit_media_dialog.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gui_exit_media_dialog PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;gui;fdc"
        TIMEOUT 200
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )

    # -----------------------------------------------------------
    # GUI: ovládání okna PCG Editor přes MCP (mz1500emu s oknem, MCP TCP)
    # -----------------------------------------------------------
    # Otevře okno emulátoru, proto běží jen s MZ_GUI_TESTS=1 (jinak 77 =
    # SKIP). Okno PCG Editor otevře a zavře příkazem pcg_window_set,
    # vytvoří sprite z obrazovky, hlavní okno zavře zprávou WM_CLOSE.
    add_test(
        NAME    mcp_gui_pcg_window
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_pcg_window.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gui_pcg_window PROPERTIES
        LABELS  "e2e;mcp;tcp;gui"
        TIMEOUT 180
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gui_pcg_window "
                   "(Python ${Python3_VERSION}, needs MZ_GUI_TESTS=1)")

    # Okno Character Generator přes MCP s oknem emulátoru (otevře okno, jen s MZ_GUI_TESTS=1)
    add_test(
        NAME    mcp_gui_cg_window
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_cg_window.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gui_cg_window PROPERTIES
        LABELS  "e2e;mcp;tcp;gui"
        TIMEOUT 180
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gui_cg_window "
                   "(Python ${Python3_VERSION}, needs MZ_GUI_TESTS=1)")

    # Zámek poměru stran hlavního okna (window-resize): hint správce oken po startu a po přepnutí přes MCP
    # (otevře okno, jen s MZ_GUI_TESTS=1, jen X11 nebo XWayland)
    add_test(
        NAME    mcp_gui_window_aspect
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_window_aspect.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_gui_window_aspect PROPERTIES
        LABELS  "e2e;mcp;tcp;gui"
        TIMEOUT 120
        RUN_SERIAL TRUE
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_gui_window_aspect "
                   "(Python ${Python3_VERSION}, needs MZ_GUI_TESTS=1, X11)")

    # -----------------------------------------------------------
    # Pravidlo textové obrazovky 40 x 25 proti snímku (pipe)
    # -----------------------------------------------------------
    # Vlastní obrazovka (všech 256 kódů, obě sady, všech 8 barev) a každý
    # bod plochy obrazu proti pravidlu buňky, ze kterého kreslí mapu pohled
    # Screen okna Character Generator: MZ-800 v režimu MZ-700 s vlastní
    # CG-RAM, MZ-700 s CG-ROM a s kartou PCG-700, MZ-1500 bez vrstvy PCG.
    add_test(
        NAME    mcp_cg_text_screen
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cg_text_screen.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cg_text_screen PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    message(STATUS "  tests/mcp: registered mcp_cg_text_screen "
                   "(Python ${Python3_VERSION})")

    # Čtecí nástroje znakového generátoru (cg_chars_read, cg_sheet_png, cg_screen_map)
    # přes pipe bez okna emulátoru: data proti regionům, obraz mapy proti snímku obrazovky.
    add_test(
        NAME    mcp_cg_tools
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cg_tools.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cg_tools PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 240
        SKIP_RETURN_CODE 77
    )
    # Obraz VRAM MZ-800 (vram_view_png) přes pipe bez okna emulátoru: každý režim proti
    # snímku obrazovky, roviny a surové bajty proti regionům.
    add_test(
        NAME    mcp_vram_view
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_vram_view.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_vram_view PROPERTIES
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
    # Ovládání okna Character Generator (cg_window_*): bez okna chyba, s testovací
    # výjimkou MZ800EMU_TEST_CG_WINDOW_NO_GUI=1 (tělo okna bez kreslení)
    add_test(
        NAME    mcp_cg_window
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test_cg_window.py
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    )
    set_tests_properties(mcp_cg_window PROPERTIES
        ENVIRONMENT "${MZ_TEST_HOOKS_ENV}"
        LABELS  "e2e;mcp;pipe"
        TIMEOUT 180
        SKIP_RETURN_CODE 77
    )
else()
    message(STATUS "  tests/mcp: mcp_pipe_e2e SKIPPED "
                   "(Python3 interpreter not found)")
    message(STATUS "  tests/mcp: mcp_server_stdio_e2e SKIPPED "
                   "(Python3 interpreter not found)")
endif()

# Label "full" pro testy tohoto adresáře ze seznamu MZ_FULL_TESTS
# (tests/CMakeLists.txt); bez Pythonu se tu nic neregistruje a funkce nic nedělá.
mz_mark_full_tests()
