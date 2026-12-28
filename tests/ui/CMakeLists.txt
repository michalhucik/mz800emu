# UI testy - smoke test infrastruktury (SDL3 + ImGui + OpenGL inicializace).
# Hodnota nízká (testuje vendored knihovny), ale rychlé a užitečné při ImGui
# upgrade - detekuje rozbitý backend.

# Testy tohoto adresáře v režimu offline sítě karty Unicard (i přímé
# add_test(), cmake/AddMzTest.cmake mz_tests_unicard_net_offline()).
mz_tests_unicard_net_offline()

mz_add_test(ui-smoke
    TYPE     UI
    SOURCES  test_ui_smoke.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui"
)

# Oprava tahu oken ImGui pod X11 (wayland-viewports): mapování tlačítek a výběr puštění
# podle globálního stavu myši. Umělé události do backendu jde ověřit jen ručně v okně X11.
mz_add_test(ui-x11-mouse-fix
    TYPE     UI
    SOURCES  test_x11_mouse_fix.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/bootstrap/x11_mouse_fix.cpp
    LIBS     mzlib_imgui
    LABELS   "ui"
)

# Otevření složky ve správci souborů: adresa file:// s písmeny mimo ASCII (ve Windows napřímo).
mz_add_test(ui-open-folder
    TYPE     UI
    SOURCES  test_open_folder.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/open_folder.cpp
    LIBS     mzlib_imgui
    LABELS   "ui"
)

# Rozmístění oken nástrojů na monitoru hlavního okna (sdl-fixes): výběr monitoru.
mz_add_test(ui-auto-layout-monitor
    TYPE     UI
    SOURCES  test_auto_layout_monitor.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
    LIBS     mzlib_imgui
    LABELS   "ui"
)

# Memory Browser V0 hex MVP - membrowser mutant
add_subdirectory(membrowser)

# Okno Bus Map (plán D6): kompilace bus_window.cpp s reálným jádrem (devbus
# s falešným adaptérem a dummy zařízením), tři snímky bez pádu, párování
# Begin/End, kontrola kolizí ID, klik na buňku mění vybranou adresu,
# persistence klíčů. UI helpery (dbgapi, I/O Ports, BP panel) stubuje test.
# Krok 12c: okno skládá sdílené prvky uikit (rám okna, lišta, stavový řádek),
# test linkuje i nabídku Debugger (menu_debugger.cpp, položka Bus Map).
mz_add_test(ui-bus-window
    TYPE     UI
    SOURCES  test_bus_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/busmap/bus_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_debugger.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/tests/peripherals/devbus_dummy.c
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;devbus"
)
# D8: písmo aplikace (testy geometrie s 28 px) a katalogy překladů (běh v němčině).
if(TARGET test_ui-bus-window)
    target_compile_definitions(test_ui-bus-window PRIVATE
        MZTEST_FONT_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui/fonts"
        MZTEST_LOCALE_DIR="${CMAKE_SOURCE_DIR}/src/locale"
    )
    # Druhý běh téže binárky: jen test přirozené šířky v němčině (nejdelší
    # dostupný překlad). Bez katalogu de nebo bez podpory LANGUAGE se test
    # uvnitř přeskočí (Unity IGNORE).
    add_test(NAME ui-bus-window-de
        COMMAND test_ui-bus-window
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )
    if(WIN32)
        get_filename_component(_bw_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
        set_tests_properties(ui-bus-window-de PROPERTIES
            ENVIRONMENT "MZ_BUS_TEST_LANG=de;PATH=${_bw_cc_dir};$ENV{PATH}"
        )
    else()
        set_tests_properties(ui-bus-window-de PROPERTIES ENVIRONMENT "MZ_BUS_TEST_LANG=de")
    endif()
    set_tests_properties(ui-bus-window-de PROPERTIES LABELS "ui;debugger;devbus;i18n")
endif()

# Menu HW & Devices > ROM Disk (plán R2): oddíl IPL Boot s rozborem obrazu
# (zavede ho IPL, a proč ne; údaje MZF a hlavičky) zachycený z textu menu
# (ImGui::LogToBuffer()) ve skrytém okně SDL. Bez SDL/GL vrátí 77.
mz_add_test(ui-romdisk-menu
    TYPE     UI
    SOURCES  test_ui_romdisk_menu.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/devices/menu_romdisk.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mywidgets/imgui_MenuRadioItem.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;romdisk"
)
set_tests_properties(ui-romdisk-menu PROPERTIES SKIP_RETURN_CODE 77)

# Menu HW & Devices > GIDE (experimental): skutečné menu, dialog přepisu a fronta
# zásahů nad skutečnou kartou, ovládané kliknutím myší v ImGui bez okna SDL
# a bez rendereru; řádky disků ve všech stavech, chyby obrazů, odmítnutí při
# záznamu a přehrávání vstupů.
mz_add_test(ui-gide-menu
    TYPE     UI
    SOURCES  test_ui_gide_menu.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/devices/menu_gide.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/device_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mywidgets/imgui_MenuRadioItem.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;gide"
)
if(TARGET test_ui-gide-menu)
    target_compile_definitions(test_ui-gide-menu PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno GIDE State: sběr hodnot po skutečných přístupech na porty, kreslení ve všech stavech
# karty (text se čte ze seznamu kreslení), neměnnost karty a otisku stroje, položka
# Debugger > Storage. ImGui bez okna SDL a bez rendereru.
mz_add_test(ui-gide-state
    TYPE     UI
    SOURCES  test_ui_gide_state.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/gide_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/chip_window_helpers.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_debugger.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;gide;debugger"
)
if(TARGET test_ui-gide-state)
    target_compile_definitions(test_ui-gide-state PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Funkční testy UI logiky - video záznam (menu, dialog nastavení, REC indikátor,
# notifikace událostí, okno dálkového ovládání a tabulka zkratek), okno Replay
# Control (zkratky, vykreslení bez záznamu, při záznamu, rewindu a přehrávání)
# a okna Screenshot Control a Audio Capture Control (zkratky, vykreslení).
# Linkuje UI zdroje přímo (okna nastavení skládají sdílené prvky uikit, proto
# i ui_form, ui_widgets, ui_window a písma); notifikace stubuje test.
mz_add_test(ui-functional
    TYPE     UI
    SOURCES  test_ui_functional.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/videorec/videorec_menu.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/open_folder.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/videorec/videorec_setup_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/videorec/videorec_remote_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_replay.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/replay_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/screenshot/screenshot_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/audiocap/audio_capture_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_snapshot.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/snapshot/snapshot_quicksave_handler.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/snapshot/snapshot_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;videorec"
)

# Dotazy Virtual CMT a okno zpráv: skutečné ImGui ve skrytém
# okně SDL + GL, dialog neuložených změn a dialog probíhajícího nahrávání se
# zprávou zařazenou ve stejném snímku, dialog zavřený jiným modálem, návrat
# souborového dialogu se zhoršeným stavem pásky, slučování stejných zpráv;
# výsledky úprav pásky cestou imgui_device_request_results().
mz_add_test(ui-cmt-dialogs
    TYPE     UI
    SOURCES  test_cmt_dialogs.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tape_actions.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_exit_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/device_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_unsaved_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/message/message_window.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;cmt"
)
# Bez SDL/GL (CI bez displeje) test vrátí 77: ctest ho ukáže jako přeskočený,
# ne jako úspěch.
set_tests_properties(ui-cmt-dialogs PROPERTIES SKIP_RETURN_CODE 77)

# Okno Virtual CMT: kopie stavu pro okno (cmt_view.cpp) nad skutečným
# jádrem kazety - bez pásky, MZT ve STOP / PLAY / pauze, záznam (Unsaved,
# Recorded), značka pásky, jména (Sharp MZ ASCII -> UTF-8, prázdné, 16
# znaků, cesta 200 znaků), vysunutí mezi plněními, sestavení seznamu jen
# při změně, délky bloků (otevření bez výpočtu, zásahy jen ve STOP a nejvýš
# jednou za 10 snímků, opakování odmítnutého zásahu, levná délka bloků TZX
# a 0x18 proti streamu, otisk stroje beze změny), testovací stavy podle
# konceptů v2, kreslení okna nad skutečným jádrem, deck, tabulka, režimy
# načítání, zkratky a řádek zpráv. S proměnnou MZ_CMT_SHOT_DIR snímky okna
# z testovacích stavů (mimo CTest).
mz_add_test(ui-cmt-window
    TYPE     UI
    SOURCES  test_cmt_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_analyze_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tapeinfo_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_convert_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_check_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tape_actions.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_exit_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/device_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_unsaved_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/ImGuiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui/cmt/UiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/message/message_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/devices/menu_cmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_recent.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mywidgets/imgui_MenuRadioItem.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;cmt"
)
# Bez SDL/GL (CI bez displeje) proběhnou jen testy kopie a test vrátí 77:
# ctest ho ukáže jako přeskočený, ne jako úspěch (jako ui-cmt-dialogs).
set_tests_properties(ui-cmt-window PROPERTIES SKIP_RETURN_CODE 77)
# RUN_SERIAL: test_w3_draw_time_300_blocks měří čas kreslení na hostiteli,
# souběh s jinými testy by ho zkresloval.
set_tests_properties(ui-cmt-window PROPERTIES RUN_SERIAL TRUE)
# Okno Virtual CMT (cmt_window.cpp) - geometrie decku se
# skutečným písmem aplikace (Inter + JetBrains Mono 28 px) a druhý běh v němčině.
if(TARGET test_ui-cmt-window)
    target_compile_definitions(test_ui-cmt-window PRIVATE
        MZTEST_FONT_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui/fonts"
        MZTEST_LOCALE_DIR="${CMAKE_SOURCE_DIR}/src/locale"
    )
    # Druhý běh téže binárky: jen geometrie nového okna v němčině (všechny
    # testovací stavy, měřítka 1,0 a 1,75, texty běžné i o 40 % delší).
    add_test(NAME ui-cmt-window-de
        COMMAND test_ui-cmt-window
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )
    if(WIN32)
        get_filename_component(_cw_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
        set_tests_properties(ui-cmt-window-de PROPERTIES
            ENVIRONMENT "MZ_CMT_TEST_LANG=de;PATH=${_cw_cc_dir};$ENV{PATH}"
        )
    else()
        set_tests_properties(ui-cmt-window-de PROPERTIES ENVIRONMENT "MZ_CMT_TEST_LANG=de")
    endif()
    set_tests_properties(ui-cmt-window-de PROPERTIES LABELS "ui;cmt;i18n" SKIP_RETURN_CODE 77)
    # MZ_CMT_SHOT_DIR exportovaná ve shellu vývojáře by v CTest přepnula obě
    # registrace do režimu snímků (testy by neběžely a vrátily 0): prázdná
    # hodnota = režim snímků vypnutý.
    set_property(TEST ui-cmt-window ui-cmt-window-de APPEND PROPERTY ENVIRONMENT "MZ_CMT_SHOT_DIR=")
endif()

# Dialog Analyze recording okna Virtual CMT: okno nad skutečným
# jádrem kazety a frontou zásahů, analýza v řízeném "vlákně" testu
# (syntetický výsledek analyzátoru), vstupy a zákazy, texty a rozvržení
# podle SPEC, Add / Replace se skutečným uplatněním, zastaralé výsledky,
# opuštění běžící analýzy (Cancel, Escape, zavření okna, ukončení aplikace),
# změna pásky, nic nenalezeno, chyba, histogram, data zásahu uplatnění po
# zavření dialogu, skutečné vlákno GLib, geometrie při 100 % a 175 %.
# S proměnnou MZ_CMT_SHOT_DIR snímky sady j4 (mimo CTest).
mz_add_test(ui-cmt-analyze
    TYPE     UI
    SOURCES  test_cmt_analyze.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_analyze_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tapeinfo_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_convert_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_check_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tape_actions.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_exit_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/device_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_unsaved_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/ImGuiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui/cmt/UiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/message/message_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/devices/menu_cmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_recent.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mywidgets/imgui_MenuRadioItem.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;cmt"
)
set_tests_properties(ui-cmt-analyze PROPERTIES SKIP_RETURN_CODE 77)
if(TARGET test_ui-cmt-analyze)
    target_compile_definitions(test_ui-cmt-analyze PRIVATE
        MZTEST_FONT_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui/fonts"
    )
    set_property(TEST ui-cmt-analyze APPEND PROPERTY ENVIRONMENT "MZ_CMT_SHOT_DIR=")
endif()

# Nástroje nad páskou okna Virtual CMT: modál Tape information,
# nemodální okno Tape check, modál Convert to profile a nápověda po otevření
# pásky s jediným surovým blokem, nad skutečným jádrem kazety a frontou
# zásahů; vstupy a zákazy, formulář (OK beze změny nic nepošle, zápis,
# varování, změna pásky), nálezy kontroly (klik vybere blok, zastaralé
# nálezy), převod (rychlost jen u profilu, který ji přijímá), geometrie při
# 100 % a 175 %. S proměnnou MZ_CMT_SHOT_DIR snímky sady j5 (mimo CTest).
mz_add_test(ui-cmt-tools
    TYPE     UI
    SOURCES  test_cmt_tools.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_analyze_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tapeinfo_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_convert_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_check_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tape_actions.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_exit_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/device_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_unsaved_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/ImGuiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui/cmt/UiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/message/message_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/devices/menu_cmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_recent.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mywidgets/imgui_MenuRadioItem.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;cmt"
)
set_tests_properties(ui-cmt-tools PROPERTIES SKIP_RETURN_CODE 77)
if(TARGET test_ui-cmt-tools)
    target_compile_definitions(test_ui-cmt-tools PRIVATE
        MZTEST_FONT_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui/fonts"
    )
    set_property(TEST ui-cmt-tools APPEND PROPERTY ENVIRONMENT "MZ_CMT_SHOT_DIR=")
endif()

# Overlay menu (src/ui-imgui/overlay/): kopie stavu nad skutečným jádrem,
# otevření a zavření, tři snímky bez pádu, klávesy (F10, Esc, číslice,
# Ctrl+Tab) a myš, pravidlo klávesnice emulovaného stroje s náhradou
# hlavního okna, pauza se zapamatováním stavu (dbg_ui_pause / dbg_ui_run
# stubuje test); vizuální systém a widgety: jednotka, kontrasty z tokenů,
# geometrie ve třech rozměrech okna, ovládání myší a klávesnicí, výpustka,
# náhradní písmo; tab Media a tabulka akcí: kopie stavu nad skutečným
# jádrem (mechaniky, kazeta přes cmt_view.cpp, Quick Disk), testovací stavy,
# geometrie, požadavky tlačítek a zkratek ve frontách jádra, zakázané karty,
# obnova pauzy při selhání; nedávná média a výsuvný list výměny média:
# kopie historie jádra, geometrie listu, číslice, Enter, filtr, Esc,
# vypnuté zkratky, vložení do správné mechaniky, chybějící soubor, pruh
# nedávných médií, modální dialog nad overlayem; krok emulace mezi dvěma
# snímky (číslo běhu jádra) a toast potvrzení nad overlayem; taby Machine
# a Display: kopie stavu, geometrie, prvky volají funkce klasického menu,
# rozbalovací výběr myší i klávesnicí, nové zkratky; nezávislost písma
# a rámce overlaye na měřítku UI oken (ui_scale.cpp). S proměnnou
# MZ_OVERLAY_SHOT_DIR snímky tabů a galerie widgetů, s
# MZ_OVERLAY_SHOT_SET=media stavy tabu Media a s MZ_OVERLAY_SHOT_SET=sheet
# výsuvný list (mimo CTest).
mz_add_test(ui-overlay
    TYPE     UI
    SOURCES  test_overlay.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_actions.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_tab_media.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_tab_machine.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_tab_display.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_tab_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_tab_sound.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_tab_input.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_tab_capture.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_insert_sheet.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/snapshot/snapshot_notification.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;overlay"
)
# Bez SDL/GL (CI bez displeje) proběhnou jen testy bez kreslení a test vrátí
# 77: ctest ho ukáže jako přeskočený, ne jako úspěch.
set_tests_properties(ui-overlay PROPERTIES SKIP_RETURN_CODE 77)
if(TARGET test_ui-overlay)
    target_compile_definitions(test_ui-overlay PRIVATE
        MZTEST_FONT_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui/fonts"
        MZTEST_LOCALE_DIR="${CMAKE_SOURCE_DIR}/src/locale"
    )
    # Další běhy téže binárky: jen geometrie rámce, tabů Media, Machine a
    # Display, výsuvného listu a rozbalovacího výběru v jiném jazyce.
    # Němčina má dlouhé texty; čeština hlídá horní lištu v okně 640 x 480
    # (popisek aktivního tabu a štítek pauzy se v ní překrývaly se šestým
    # tabem, než lišta dostala další stupně ústupu).
    foreach(_ov_lang de cs)
        add_test(NAME ui-overlay-${_ov_lang}
            COMMAND test_ui-overlay
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
        )
        if(WIN32)
            get_filename_component(_ov_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
            set_tests_properties(ui-overlay-${_ov_lang} PROPERTIES
                ENVIRONMENT "MZ_OVERLAY_TEST_LANG=${_ov_lang};PATH=${_ov_cc_dir};$ENV{PATH}"
            )
        else()
            set_tests_properties(ui-overlay-${_ov_lang} PROPERTIES ENVIRONMENT "MZ_OVERLAY_TEST_LANG=${_ov_lang}")
        endif()
        set_tests_properties(ui-overlay-${_ov_lang} PROPERTIES LABELS "ui;overlay;i18n" SKIP_RETURN_CODE 77)
    endforeach()
    # MZ_OVERLAY_SHOT_DIR exportovaná ve shellu vývojáře by v CTest přepnula
    # test do režimu snímků (testy by neběžely): prázdná hodnota = vypnuto.
    set_property(TEST ui-overlay ui-overlay-de ui-overlay-cs APPEND PROPERTY ENVIRONMENT "MZ_OVERLAY_SHOT_DIR=")
endif()

# Sdílený modul UI (src/ui-imgui/uikit/): tokeny vzhledu shodné s overlay
# menu, výpočet měřítka UI, převod logických pixelů a přenos měřítka do
# ImGui (velikost písma 16 px krát měřítko), ruční měřítko v INI
# ([UI] ui_scale_percent), skladba písem UI (Inter, JetBrains Mono, Lucide,
# sdílená s overlay menu), náhrada při chybějících souborech písem a rám
# okna (ui_window: stabilní ID, výchozí velikost, strop pracovní plochou).
# Bez okna SDL a bez rendereru.
mz_add_test(ui-uikit
    TYPE     UI
    SOURCES  test_uikit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale_cfg.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;uikit"
)
if(TARGET test_ui-uikit)
    target_compile_definitions(test_ui-uikit PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Sdílené prvky formulářů (src/ui-imgui/uikit/ui_form, ui_widgets): společné
# hrany prvků, účaří popisku, zalomení dlouhého popisku, úzké okno, zakázaný
# řádek, patička dialogu a Enter na hlavním tlačítku; pole cesty (tlačítko,
# výpustka), segmentový přepínač, posuvník s hodnotou, řádek seznamu
# a klávesový štítek. Bez okna SDL a bez rendereru, ve čtyřech měřítkách UI
# (0,75 až 2,625).
mz_add_test(ui-uikit-form
    TYPE     UI
    SOURCES  test_uikit_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;uikit"
)
if(TARGET test_ui-uikit-form)
    target_compile_definitions(test_ui-uikit-form PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Soubory otevřené zvenku (open_files_ui.cpp): zásah podle druhu souboru, kroky
# po jednom, čekání na dialogy a zprávy o chybách. Bez okna SDL a bez rendereru.
mz_add_test(ui-open-files
    TYPE     UI
    SOURCES  test_open_files_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/open_files_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/app/open_files.c
             ${CMAKE_SOURCE_DIR}/src/app/instance_link.c
    LIBS     mzlib_imgui
    LABELS   "ui;devices;app"
)

# Dialog zásahu odmítnutého kvůli neuložitelným změnám média (media-unsaved
# M1): odmítnutí z fronty zásahů otevře dialog, Cancel / Esc / Enter nic
# nezařadí, "... without saving" zařadí týž zásah s výslovným zahozením;
# záznam odmítnutí (médium, soubor, důvod). Bez okna SDL a bez rendereru.
mz_add_test(ui-media-unsaved-dialog
    TYPE     UI
    SOURCES  test_media_unsaved_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/device_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_unsaved_dialog.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;devices"
)
if(TARGET test_ui-media-unsaved-dialog)
    target_compile_definitions(test_ui-media-unsaved-dialog PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Ukončení GUI s neuloženými obrazy disket (rc-save E2c): bez změn konec hned,
# dvě neuložitelná média = jedna příprava i při opakovaném zavření, Cancel quit
# (tlačítko i Esc) emulaci rozběhne a média nechá, Save as obou médií s kolizí,
# Quit / Quit anyway s konečným rozhodnutím (úklid nic nepřepíše, kód 0), Retry,
# přehrávání záznamu se nejdřív zastaví. Bez okna SDL a bez rendereru.
mz_add_test(ui-media-exit-dialog
    TYPE     UI
    SOURCES  test_media_exit_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_exit_dialog.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;devices"
)
if(TARGET test_ui-media-exit-dialog)
    target_compile_definitions(test_ui-media-exit-dialog PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Sdílené prvky oken stavu čipu (src/ui-imgui/uikit/ui_chip): zvýraznění
# změny s vnuceným časem, geometrie bitových buněk, společné hrany seznamu
# registrů, porovnávací tabulky, tabulky "jméno hodnota" a pásu registru.
# Bez okna SDL a bez rendereru, ve čtyřech měřítkách UI.
mz_add_test(ui-uikit-chip
    TYPE     UI
    SOURCES  test_uikit_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;uikit"
)
if(TARGET test_ui-uikit-chip)
    target_compile_definitions(test_ui-uikit-chip PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Kontrola zdrojů UI (S7 Z3b): objekt *FontScope nesmí žít uvnitř bloku
# BeginTooltip() ... EndTooltip() (písmo by se vyjmulo až po konci okna
# bubliny, ladicí build skončí assertem "Missing PopFont()"); bezpečná cesta
# je UiTooltipScope z ui_fonts.h. Jen čte soubory src/ui-imgui, bez ImGui.
mz_add_test(ui-tooltip-lint
    TYPE     STANDALONE
    SOURCES  test_tooltip_lint.cpp
    LABELS   "ui;uikit"
)
if(TARGET test_ui-tooltip-lint)
    target_compile_definitions(test_ui-tooltip-lint PRIVATE
        MZTEST_SRC_DIR="${CMAKE_SOURCE_DIR}"
    )
endif()

# Sdílené prvky tabulkových nástrojů (src/ui-imgui/uikit/ui_table_tool):
# hledání podřetězce bez ohledu na velikost písmen, geometrie filtru
# s počtem, třístavové "vybrat vše", zarovnání pravé skupiny nástrojové
# lišty a její zúžení v úzkém okně, vystředění prázdného stavu a výsledek
# potvrzovacího modálu. Bez okna SDL a bez rendereru, ve čtyřech měřítkách UI.
mz_add_test(ui-uikit-table
    TYPE     UI
    SOURCES  test_uikit_table.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;uikit"
)
if(TARGET test_ui-uikit-table)
    target_compile_definitions(test_ui-uikit-table PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno Breakpoints a editor breakpointu (src/ui-imgui/debugger/breakpoints)
# nad skutečným jádrem breakpointů: editor se kreslí nezávisle na okně
# Breakpoints, požadavek pro dbgapi (konec rozsahu u PC_EXEC), rozhodnutí
# o zavření editoru po chybě příkazu, důvod zakázaného OK, náhled
# automatického jména. Pomocné funkce fronty dbgapi stubuje test. Bez okna
# SDL a bez rendereru.
mz_add_test(ui-bpt-windows
    TYPE     UI
    SOURCES  test_bpt_windows.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mcp_activity/owner_badge.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/breakpoints/bpt_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/breakpoints/bpt_edit_panel.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/breakpoints/bpt_edit_logic.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-bpt-windows)
    target_compile_definitions(test_ui-bpt-windows PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okna Variables, Watch, Symbols a Bookmarks (dávka 8a) nad skutečnými
# jádry: tlačítko Add okna Watch otevře okénko přidání, které nezavře
# pozdní fokus okna; souborové dialogy Load..., Merge... a Save... se
# otevřou v použitelné velikosti. Přípravu souborového dialogu a skok do disassembleru
# stubuje test. Bez okna SDL a bez rendereru.
mz_add_test(ui-d8a-windows
    TYPE     UI
    SOURCES  test_d8a_windows.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mcp_activity/owner_badge.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/vars/vars_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/watch/watch_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/symbols/sym_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/bookmarks/bm_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d8a-windows)
    target_compile_definitions(test_ui-d8a-windows PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okna MCP Activity, RAM Write Log a Memory Search (dávka 9a): Pause
# v MCP Activity zmrazí jen zobrazení, Follow drží konec a vypne se
# odrolováním, dotazy před smazáním a před novým hledáním, chyba pravidelné
# obnovy záznamu zápisů zmizí po úspěšné obnově, New Search a Apply Filter.
# Pomocné funkce fronty dbgapi a skoky do jiných oken stubuje test. Bez okna
# SDL a bez rendereru.
mz_add_test(ui-d9a-windows
    TYPE     UI
    SOURCES  test_d9a_windows.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mcp_activity/owner_badge.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mcp_activity/mcp_activity_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/ramlog_window/ramlog_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/memsearch_window/memsearch_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d9a-windows)
    target_compile_definitions(test_ui-d9a-windows PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno Events (dávka 9b) bez okna SDL a bez rendereru: skutečný ring
# událostí, filtr a dekodér jádra; pomocné funkce fronty dbgapi, pauzu
# a skoky do jiných oken stubuje test. S proměnnou prostředí
# MZTEST_EVW_PERF měří čas snímku okna s plným ringem (jinak je měření
# přeskočené).
mz_add_test(ui-d9b-events
    TYPE     UI
    SOURCES  test_d9b_events.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/eventview/event_viewer_logic.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/eventview/event_viewer_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;event-viewer"
)
if(TARGET test_ui-d9b-events)
    target_compile_definitions(test_ui-d9b-events PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno I/O Ports (dávka 9c) bez okna SDL a bez rendereru: skutečný katalog
# portů, čítače aktivity, ring historie a filtr historie jádra; pomocné
# funkce fronty dbgapi a skoky do jiných oken stubuje test. S proměnnou
# prostředí MZTEST_IOW_PERF měří čas snímku okna s plnou historií (jinak je
# měření přeskočené).
mz_add_test(ui-d9c-ioports
    TYPE     UI
    SOURCES  test_d9c_ioports.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/eventview/event_viewer_logic.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/ioview/io_window_logic.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/ioview/io_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/ioview/io_catalog_msgids.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;ui-ioview"
)
if(TARGET test_ui-d9c-ioports)
    target_compile_definitions(test_ui-d9c-ioports PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okna Callstack (experimental) a Disassembler (dávka 10a) bez okna SDL
# a bez rendereru: přepínač Record, štítky druhů rámců, Reset s dotazem,
# výpis rozsahu, pruh upozornění po změně polí, Save a Copy vypsaného výpisu,
# přípona cesty a klávesy modálu uložení. Zásobník volání vkládá test do
# panelu, paměť čte Disassembler přes čtecí funkci testu; pomocné funkce
# fronty dbgapi a skoky do jiných oken stubuje test.
mz_add_test(ui-d10a-windows
    TYPE     UI
    SOURCES  test_d10a_windows.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/callstack_window/callstack_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_callstack.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/dasm_window/dasm_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/dasm_window/dasm_window_logic.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/symbols/symdb_bridge.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d10a-windows)
    target_compile_definitions(test_ui-d10a-windows PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno CPU Profiler (dávka 10b) bez okna SDL a bez rendereru: záložky
# Functions, Per PC a Coverage. Agregát profileru funkcí vkládá test do
# záložky; data pokrytí, skoky do jiných oken a pomocné funkce fronty
# dbgapi stubuje test. S proměnnou prostředí MZTEST_PF_PERF měří čas snímku
# záložky Functions (jinak je měření přeskočené).
mz_add_test(ui-d10b-profiler
    TYPE     UI
    SOURCES  test_d10b_profiler.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/profiler/profiler_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/profiler/profiler_common.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_profiler.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_profiler_pc.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_coverage.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d10b-profiler)
    target_compile_definitions(test_ui-d10b-profiler PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okna zásobníku (dávka 10c) bez okna SDL a bez rendereru: Stack Monitor,
# Stack Regions a Stack History. Příkazy dbgapi (dbg_ui_stack_*() a další
# helpery) stubuje test a napodobuje jimi jádro (seznam regionů, historie SP,
# výpis paměti kolem SP); takt obnovy debuggeru zapíná každý snímek test.
mz_add_test(ui-d10c-stack
    TYPE     UI
    SOURCES  test_d10c_stack.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/stack_window/stack_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/stack_regions_window/stack_regions_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/stack_history_window/stack_history_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_stack_panel.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_stack_logic.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d10c-stack)
    target_compile_definitions(test_ui-d10c-stack PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okna nad pamětí (dávka 11) bez okna SDL a bez rendereru: Memory Browser
# (všech pět instancí), Memory Diff, Char Inserter a Memory Heatmap. Regiony
# paměti, čtení a heatmapa jsou skutečné (jádro); pomocné funkce fronty
# dbgapi a skoky do jiných oken stubuje test.
file(GLOB _d11_mb_sources
    ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/membrowser/*.cpp
    ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/membrowser/*.c
    ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/heatmap/*.cpp
)
mz_add_test(ui-d11-memory
    TYPE     UI
    SOURCES  test_d11_memory.cpp
             ${_d11_mb_sources}
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;ui-membrowser"
)
if(TARGET test_ui-d11-memory)
    target_compile_definitions(test_ui-d11-memory PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno Memory Map (krok S20) bez okna SDL a bez rendereru: hodnoty ve sloupci
# MX jako odkaz (výška řádku, klik, podtržení, bublina, klávesnice, odpojený
# MemExt). g_memext a g_memory jsou globály jádra; zápisy do fronty dbgapi
# stubuje test.
mz_add_test(ui-s20-memmap
    TYPE     UI
    SOURCES  test_s20_memmap.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/memmap/memmap_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-s20-memmap)
    target_compile_definitions(test_ui-s20-memmap PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno PCG Editor (prohlížeč znaků PCG MZ-1500) bez okna SDL a bez rendereru.
# Testy jsou přeložené s MZARCH=800, proto se lepidlo MZ-1500 (pcg_window.cpp)
# nepřikládá: test plní snímek stavu sám a volá tělo okna (pcg_view_ui.cpp)
# s čistým modulem dekódování (mz1500_pcg_view.c). Skoky do jiných oken
# stubuje test; kontext, snímek, myš a stuby sdílí testy okna (pcg_test_util.cpp).
mz_add_test(ui-pcg-window
    TYPE     UI
    SOURCES  test_pcg_window.cpp
             pcg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_sprites.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_project.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_project.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_file.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;pcg"
)
if(TARGET test_ui-pcg-window)
    target_compile_definitions(test_ui-pcg-window PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno Character Generator (znaky CG-RAM, CG-ROM, PCG-700 a regionu paměti) bez okna
# SDL a bez rendereru. Test linkuje skutečné jádro MZ-800, proto se přikládá i lepidlo
# okna (cg_window.cpp), které čte regiony CG-RAM a CG-ROM a registr DMD; snímky jiných
# strojů skládá test ručně. Čistý modul cg_glyph.c je v jádru testů (glob
# src/emulator/debugger), proto se do SOURCES nepíše. Kontext, myš, stav jádra a stuby
# skoků do jiných oken jsou v cg_test_util.cpp.
mz_add_test(ui-cg-window
    TYPE     UI
    SOURCES  test_cg_window.cpp
             cg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_sheet.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_cards.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_export.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_rom.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_text.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_mcp.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;cg"
)
if(TARGET test_ui-cg-window)
    target_compile_definitions(test_ui-cg-window PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno VRAM Viewer bez okna SDL a bez rendereru. Test linkuje skutečné jádro MZ-800 a lepidlo
# okna; modul vram_view.c je v jádru testů (glob src/emulator/debugger).
mz_add_test(ui-vram-viewer
    TYPE     UI
    SOURCES  test_vram_viewer.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/vram_viewer/vram_viewer_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/vram_viewer/vram_viewer_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/vram_viewer/vram_viewer_files.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/vram_viewer/vram_viewer_doc.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/vram_viewer/vram_viewer_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;vram_view"
)
if(TARGET test_ui-vram-viewer)
    target_compile_definitions(test_ui-vram-viewer PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Editor okna Character Generator (zápis znaků do stroje, undo, plátno, nástroje,
# transformace, schránka) bez okna SDL a bez rendereru. Zdroje jako ui-cg-window;
# lepidlo zapisuje do skutečné CG-RAM jádra MZ-800 (příkaz fronty se v testu vykoná
# přímo, vlákno emulace neběží). Moduly cg_edit.c a cg_undo.c jsou v jádru testů
# (glob src/emulator/debugger), proto se do SOURCES nepíšou.
mz_add_test(ui-cg-edit
    TYPE     UI
    SOURCES  test_cg_edit.cpp
             cg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_sheet.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_cards.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_export.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_rom.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_text.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_mcp.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;cg"
)
if(TARGET test_ui-cg-edit)
    target_compile_definitions(test_ui-cg-edit PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Uložení a načtení sady znaků okna Character Generator (binární data, tělo MZF, arch PNG)
# bez okna SDL a bez rendereru. Zdroje jako ui-cg-edit; souborové dialogy v testu nejsou,
# soubory skládá test v paměti a předává je háčkům těla. Modul cg_file.c je v jádru testů
# (glob src/emulator/debugger), PNG dekóduje SDL3_image jako v aplikaci.
mz_add_test(ui-cg-files
    TYPE     UI
    SOURCES  test_cg_files.cpp
             cg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_sheet.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_cards.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_export.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_rom.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_text.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_mcp.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;cg"
)
if(TARGET test_ui-cg-files)
    target_compile_definitions(test_ui-cg-files PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Editace CG-ROM v okně Character Generator nad skutečným jádrem MZ-800 (obě kopie CG-ROM,
# stav "CG-ROM modified", pruhy upozornění, Freeze, selhání zápisu, nová instalace ROM)
# a nabídka CG-ROM (Revert, Copy to CG-RAM, Save as ROM, uživatelská ROM ze souboru
# v dočasném adresáři). Zdroje jako ui-cg-files.
mz_add_test(ui-cg-rom
    TYPE     UI
    SOURCES  test_cg_rom.cpp
             cg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_sheet.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_cards.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_export.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_rom.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_text.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_mcp.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;cg"
)
if(TARGET test_ui-cg-rom)
    target_compile_definitions(test_ui-cg-rom PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno Character Generator: text obrazovky ve snímku a pohled Screen (mapa textu 40 x 25,
# karta CELL, použití znaků). Zdroje jako ui-cg-rom.
mz_add_test(ui-cg-screen
    TYPE     UI
    SOURCES  test_cg_screen.cpp
             cg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_sheet.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_cards.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_export.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_rom.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_text.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_mcp.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;cg"
)
if(TARGET test_ui-cg-screen)
    target_compile_definitions(test_ui-cg-screen PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno Character Generator, vrstva pro nástroje MCP (stav stroje: zdroj, znaky, arch,
# mapa obrazovky) nad skutečným jádrem MZ-800; zdroje jako ui-cg-screen a vrstva MCP.
mz_add_test(ui-cg-mcp
    TYPE     UI
    SOURCES  test_cg_mcp.cpp
             cg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_sheet.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_cards.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_export.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_rom.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_text.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cg/cg_view_mcp.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;cg;mcp"
)
if(TARGET test_ui-cg-mcp)
    target_compile_definitions(test_ui-cg-mcp PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno PCG Editor, záložka Screen (mapa obrazovky 40 x 25, karty buňky a zmenšeného
# archu) bez okna SDL a bez rendereru; zdroje jako ui-pcg-window a navíc čistý převod
# popisu breakpointu na parametry debuggeru (pcg_bp_param.cpp, z lepidla vyčleněný).
mz_add_test(ui-pcg-screen
    TYPE     UI
    SOURCES  test_pcg_screen.cpp
             pcg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_bp_param.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_sprites.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_project.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_project.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_file.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;pcg"
)
if(TARGET test_ui-pcg-screen)
    target_compile_definitions(test_ui-pcg-screen PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno PCG Editor, záložka Sprites (seznam spritů, náhled, vznik spritu z obrazovky,
# z výběru archu a dialogem New) bez okna SDL a bez rendereru; zdroje jako ui-pcg-screen.
mz_add_test(ui-pcg-sprites
    TYPE     UI
    SOURCES  test_pcg_sprites.cpp
             pcg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_sprites.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_project.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_project.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_file.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;pcg"
)
if(TARGET test_ui-pcg-sprites)
    target_compile_definitions(test_ui-pcg-sprites PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno PCG Editor, editace znaků (zápis do stroje a do projektu, undo, plátno a nástroje,
# transformace a schránka, sada znaků v souboru) bez okna SDL a bez rendereru; zápis do stroje
# je stub v pcg_test_util.cpp, PNG dekóduje SDL3_image; zdroje jako ui-pcg-sprites.
mz_add_test(ui-pcg-edit
    TYPE     UI
    SOURCES  test_pcg_edit.cpp
             pcg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_sprites.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_project.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_project.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_file.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;pcg"
)
if(TARGET test_ui-pcg-edit)
    target_compile_definitions(test_ui-pcg-edit PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno PCG Editor ovládané přes MCP: vrstva těla pcg_view_mcp.cpp (volání z dispatch převedené
# na funkce, které volají tlačítka a klávesy okna) bez okna SDL a bez rendereru; zápis do stroje
# a breakpointy jsou stuby v pcg_test_util.cpp; zdroje jako ui-pcg-edit a navíc vrstva MCP.
mz_add_test(ui-pcg-mcp
    TYPE     UI
    SOURCES  test_pcg_mcp.cpp
             pcg_test_util.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_mcp.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_screen.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_sprites.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_project.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_edit.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/pcg/pcg_view_files.cpp
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_view.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_screen.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_sprite.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_project.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_edit.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_undo.c
             ${CMAKE_SOURCE_DIR}/src/emulator/mzarch/mz1500/gdg/mz1500_pcg_file.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger;pcg"
)
if(TARGET test_ui-pcg-mcp)
    target_compile_definitions(test_ui-pcg-mcp PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Souborový dialog (krok S28) bez okna SDL a bez rendereru: ImGuiFileDialog
# vrací výběr v pořadí, v jakém soubory přibyly (klik, Ctrl+klik, odebrání,
# Shift rozsah, Ctrl+A), nad skutečným dočasným adresářem; obal dialogu
# (baseui_filechooser.c, imgui_filechooser.cpp) otevře jeden soubor beze
# změny a více souborů s cestami v pořadí výběru.
mz_add_test(ui-s28-filechooser
    TYPE     UI
    SOURCES  test_s28_filechooser.cpp
             ${CMAKE_SOURCE_DIR}/src/baseui/baseui_filechooser.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/imgui_filechooser.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui"
)

# Souborový dialog v adresáři s diakritikou (krok S31) bez okna SDL a bez
# rendereru, v locale emulátoru i "C": seznam souborů a adresářů, velikost,
# vstup do podadresáře, IsFileExist() / IsDirectoryExist() a cesta v UTF-8
# vrácená obalem baseui_filechooser.
mz_add_test(ui-s31-filechooser-utf8
    TYPE     UI
    SOURCES  test_s31_filechooser_utf8.cpp
             ${CMAKE_SOURCE_DIR}/src/baseui/baseui_filechooser.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/imgui_filechooser.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui"
)

# Okna ladění (dávka 12) bez okna SDL a bez rendereru: okno Debugger
# (debugger_window.cpp s lištou ikon a nabídkami; výpis Disassembly nahrazuje
# stub s polem adresy a kontextovou nabídkou). Příkazy dbgapi oken stubuje
# test; fronta dbgapi má napodobené emu vlákno nad skutečným jádrem.
mz_add_test(ui-d12-debug
    TYPE     UI
    SOURCES  test_d12_debug.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/debugger_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/debugger_state.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/dbg_focus_sync.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/iconbar/dbg_iconbar.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/menu/dbg_topmenu.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/menu/dbg_load_mzf.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_extra_disasm.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/vkbd_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui/vkbd/ui_vkbd.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/psg_audio_scope_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/open_folder.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/psg_wave_draw.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/plotter/plotter_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/devices/menu_printer.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/snapshot/snapshot_notification.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d12-debug)
    target_compile_definitions(test_ui-d12-debug PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno CPU Registers (S17 bod 5) bez okna SDL a bez rendereru: skutečné okno
# (cpu_window.cpp, dbg_cpu_panel.cpp), fronta dbgapi s napodobeným emu
# vláknem nad skutečným jádrem. Hlídá, že velikost okna nezávisí na tom,
# zda už dorazila první dávka dat z emulátoru, a že se položky oddílu
# Cycles & raster neposouvají s počtem číslic hodnot (S39, značky
# ui_test_mark() z ui_table_tool.cpp).
mz_add_test(ui-s17-cpu
    TYPE     UI
    SOURCES  test_s17_cpu.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_chip.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/debugger_state.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/cpu_window/cpu_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_cpu_panel.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-s17-cpu)
    target_compile_definitions(test_ui-s17-cpu PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Okno Debugger po přestavbě (krok 12e) bez okna SDL a bez rendereru: rám,
# nabídková lišta (File, Windows z menu_debugger.cpp, Emulation, Settings),
# lišta ikon, stavový řádek, modály Inline Assembler (překlad skutečným
# jádrem) a Focus To. Výpis nahrazuje stub; příkazy dbgapi stubuje test,
# fronta dbgapi má napodobené emu vlákno nad skutečným jádrem (Load MZF).
mz_add_test(ui-d12e-debugger
    TYPE     UI
    SOURCES  test_d12e_debugger.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/debugger_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/debugger_state.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/dbg_focus_sync.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/iconbar/dbg_iconbar.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/menu/dbg_topmenu.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/menu/dbg_load_mzf.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_inline_asm.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_focus_to.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_debugger.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d12e-debugger)
    target_compile_definitions(test_ui-d12e-debugger PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()

# Výpis Disassembly a okna Disassembly #2 až #5 (krok 12d) bez okna SDL a bez
# rendereru: skutečný výpis (dbg_disassembled.cpp) nad skutečným jádrem, okna
# #2 až #5 a krokování klávesami lišty ikon. Příkazy dbgapi, Inline Assembler,
# Focus To, editor breakpointu a data pokrytí stubuje test. Druhý běh téže
# binárky: jen šířka hlavičky v němčině.
mz_add_test(ui-d12d-disasm
    TYPE     UI
    SOURCES  test_d12d_disasm.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/debugger_state.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/dbg_focus_sync.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/iconbar/dbg_iconbar.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_disassembled.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/sections/dbg_extra_disasm.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/debugger/symbols/symdb_bridge.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;debugger"
)
if(TARGET test_ui-d12d-disasm)
    target_compile_definitions(test_ui-d12d-disasm PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
        MZTEST_LOCALE_DIR="${CMAKE_SOURCE_DIR}/src/locale"
    )
    add_test(NAME ui-d12d-disasm-de
        COMMAND test_ui-d12d-disasm
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )
    if(WIN32)
        get_filename_component(_dd_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
        set_tests_properties(ui-d12d-disasm-de PROPERTIES
            ENVIRONMENT "MZ_D12D_TEST_LANG=de;PATH=${_dd_cc_dir};$ENV{PATH}"
        )
    else()
        set_tests_properties(ui-d12d-disasm-de PROPERTIES ENVIRONMENT "MZ_D12D_TEST_LANG=de")
    endif()
    set_tests_properties(ui-d12d-disasm-de PROPERTIES LABELS "ui;debugger;i18n")
    # Ukrajinština: nejdelší překlad přepínače Follow PC (před krokem 12d se
    # v ní hlavička ořízla, stejně jako v češtině a slovenštině).
    add_test(NAME ui-d12d-disasm-uk
        COMMAND test_ui-d12d-disasm
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )
    if(WIN32)
        set_tests_properties(ui-d12d-disasm-uk PROPERTIES
            ENVIRONMENT "MZ_D12D_TEST_LANG=uk;PATH=${_dd_cc_dir};$ENV{PATH}"
        )
    else()
        set_tests_properties(ui-d12d-disasm-uk PROPERTIES ENVIRONMENT "MZ_D12D_TEST_LANG=uk")
    endif()
    set_tests_properties(ui-d12d-disasm-uk PROPERTIES LABELS "ui;debugger;i18n")
    # Čeština (S12 Z3): výchozí šířka okna nezávisí na jazyce (ikonové
    # přepínače hlavičky); s texty byla čeština o 10 px širší než angličtina.
    add_test(NAME ui-d12d-disasm-cs
        COMMAND test_ui-d12d-disasm
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/build-tests
    )
    if(WIN32)
        set_tests_properties(ui-d12d-disasm-cs PROPERTIES
            ENVIRONMENT "MZ_D12D_TEST_LANG=cs;PATH=${_dd_cc_dir};$ENV{PATH}"
        )
    else()
        set_tests_properties(ui-d12d-disasm-cs PROPERTIES ENVIRONMENT "MZ_D12D_TEST_LANG=cs")
    endif()
    set_tests_properties(ui-d12d-disasm-cs PROPERTIES LABELS "ui;debugger;i18n")
endif()

# Opravy oken dávky 13 (krok 13-0) bez okna SDL a bez rendereru: okno About
# (chybějící bitmapa fotky), DSK Tools (Open URL bez prohlížeče) a modály
# okna Virtual CMT (umístění v pracovní ploše, editor pulzů, MZF Size
# Warning nad skutečným souborem). Okno kazety zastupuje okno se stejným ID;
# zdroje kazety jsou jako u ui-cmt-tools. Chyby ImGui se zaznamenávají
# místo assertu.
mz_add_test(ui-d13-windows
    TYPE     UI
    SOURCES  test_d13_windows.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_scale.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_theme.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_fonts.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_form.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_widgets.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/uikit/ui_table_tool.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/overlay/overlay_style.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/auto_layout.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/about_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/dsk/dsk_create_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_fix_mzfsize.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_analyze_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tapeinfo_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_convert_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_check_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_view.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/cmt_tape_actions.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_exit_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/device_request_ui.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/devices/media_unsaved_dialog.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/cmt/ImGuiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui/cmt/UiCmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/message/message_window.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/devices/menu_cmt.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/topmenu/menu_recent.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/mywidgets/imgui_MenuRadioItem.cpp
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/igfd_ToggleButton.cpp
    LIBS     mzlib_imgui mzlib_igfd mzlib_imwidgets
    LABELS   "ui;cmt"
)
if(TARGET test_ui-d13-windows)
    target_compile_definitions(test_ui-d13-windows PRIVATE
        MZTEST_UI_RES_DIR="${CMAKE_SOURCE_DIR}/ui_resources/imgui"
    )
endif()
