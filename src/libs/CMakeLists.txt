# src/libs/CMakeLists.txt
#
# Sdílené knihovny - arch-independent (žádné MZARCH closures).
# Každá knihovna jako samostatný STATIC target.
# Archivy (.a) se ukládají do ${CMAKE_BINARY_DIR}/build-libs/.

# ----------------------------------------------------------------------------
# Helper: přidá static knihovnu se standardními propsy.
# ----------------------------------------------------------------------------
function(mz_add_lib lib_name)
    cmake_parse_arguments(ARG "NO_WARNINGS" "" "SOURCES;INCLUDES;DEPS" ${ARGN})

    add_library(${lib_name} STATIC ${ARG_SOURCES})

    # Veřejný include path - pro konzumenty knihovny
    if(ARG_INCLUDES)
        target_include_directories(${lib_name} PUBLIC ${ARG_INCLUDES})
    endif()

    # src/ je globální include base (kvůli #include "libs/foo/bar.h" stylu)
    target_include_directories(${lib_name} PUBLIC ${CMAKE_SOURCE_DIR}/src)

    # Závislosti na ostatních libs nebo externích cílech (mz::glib apod.)
    if(ARG_DEPS)
        target_link_libraries(${lib_name} PUBLIC ${ARG_DEPS})
    endif()

    # Vendored knihovny generují varování, vypnout
    if(ARG_NO_WARNINGS)
        target_compile_options(${lib_name} PRIVATE -w)
    endif()

    # Archive (.a) jde do build-libs/
    set_target_properties(${lib_name} PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/build-libs
    )
endfunction()

# ----------------------------------------------------------------------------
# Pure C/utility libs
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_endianity        SOURCES endianity/endianity.c)
mz_add_lib(mzlib_generic_driver   SOURCES generic_driver/generic_driver.c
                                          generic_driver/memory_driver.c
                                  DEPS    mz::glib)
mz_add_lib(mzlib_sharpmz_ascii    SOURCES sharpmz_ascii/sharpmz_ascii.c)
mz_add_lib(mzlib_vram_sim         SOURCES vram_sim/vram_sim.c
                                          vram_sim/vram_sim_modes.c
                                          vram_sim/vram_sim_render.c)
mz_add_lib(mzlib_mz_vcode         SOURCES mz_vcode/mz_vcode.c)
mz_add_lib(mzlib_mzglyphs         SOURCES mzglyphs/mzglyphs.c)
mz_add_lib(mzlib_wav              SOURCES wav/wav.c
                                  DEPS    mz::glib mzlib_generic_driver mzlib_endianity)
mz_add_lib(mzlib_avirec           SOURCES avirec/zmbv_enc.c
                                  avirec/avi_writer.c
                                  DEPS    ZLIB::ZLIB)

mz_add_lib(mzlib_cfgfile          SOURCES cfgfile/cfgelement.c
                                          cfgfile/cfgmodule.c
                                          cfgfile/cfgroot.c
                                          cfgfile/cfgtools.c
                                  DEPS    mz::glib)

mz_add_lib(mzlib_cmt_stream       SOURCES cmt_stream/cmt_bitstream.c
                                          cmt_stream/cmt_stream.c
                                          cmt_stream/cmt_vstream.c
                                  DEPS    mz::glib mzlib_wav mzlib_generic_driver)

mz_add_lib(mzlib_cmtspeed         SOURCES cmtspeed/cmtspeed.c)

# Neinteraktivní režim chyb (assert, abort, pád bez dialogu); čisté C.
mz_add_lib(mzlib_mzfatal          SOURCES mzfatal/mzfatal.c)

# ----------------------------------------------------------------------------
# Z80 CPU + disassembler
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_cpu_z80          SOURCES cpu-z80/z80.c)

mz_add_lib(mzlib_dasm_z80         SOURCES dasm-z80/z80_dasm.c
                                          dasm-z80/z80_dasm_analysis.c
                                          dasm-z80/z80_dasm_compat.c
                                          dasm-z80/z80_dasm_format.c
                                          dasm-z80/z80_dasm_symtab.c
                                          dasm-z80/z80_dasm_tables.c)

# Z80 instrukcni metadata (description + flag effects pro debugger tooltip).
# z80_meta_table.c je auto-generated z tools/z80_meta_gen v emu-experiments.
mz_add_lib(mzlib_z80meta          SOURCES z80meta/z80_meta.c
                                          z80meta/z80_meta_table.c
                                  DEPS    mzlib_dasm_z80)

mz_add_lib(mzlib_iasm             SOURCES iasm/iasm.c)

# ----------------------------------------------------------------------------
# MCS-48 (Intel 8050) - jádro mikrokontroléru plotteru MZ-1P16
# (experiment mz1p16-plotter, fáze 1). Arch-independent, ROM-agnostic.
# Zdroj je v src/emulator/hw-generic/mz1p16/, registrován jako samostatná
# knihovna kvůli standalone unit testu (tests/libs/mcs48).
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_mcs48            SOURCES ../emulator/hw-generic/mz1p16/mcs48.c
                                  INCLUDES ${CMAKE_SOURCE_DIR}/src/emulator)

# Embeddovany firmware plotteru (4 KB ROM 8050) + mechanika MZ-1P16.
# Samostatna knihovna kvuli standalone testum mechaniky.
mz_add_lib(mzlib_mz1p16           SOURCES ../emulator/hw-generic/mz1p16/mz1p16_rom.c
                                          ../emulator/hw-generic/mz1p16/mz1p16.c
                                  DEPS    mzlib_mcs48
                                  INCLUDES ${CMAKE_SOURCE_DIR}/src/emulator)

# ----------------------------------------------------------------------------
# Souborové formáty
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_dsk              SOURCES dsk/dsk.c
                                          dsk/dsk_tools.c
                                  DEPS    mzlib_generic_driver)

mz_add_lib(mzlib_mzf              SOURCES mzf/mzf.c
                                          mzf/mzf_tools.c
                                  DEPS    mzlib_generic_driver mzlib_endianity mzlib_sharpmz_ascii)

# Quick Disk: obrazy MZQ a QDF (jádro, rozbor stopy, MZQ, QDF, převody, soubory); čisté C nad generic_driver a mzf.
mz_add_lib(mzlib_qd               SOURCES qd/qd.c
                                          qd/qd_mzq.c
                                          qd/qd_qdf.c
                                          qd/qd_external.c
                                          qd/qd_dir.c
                                  DEPS    mzlib_generic_driver mzlib_mzf)

mz_add_lib(mzlib_mztape           SOURCES mztape/mztape.c
                                  DEPS    mzlib_mzf mzlib_cmt_stream mzlib_generic_driver mzlib_cmtspeed
                                          mzlib_endianity)

mz_add_lib(mzlib_zxtape           SOURCES zxtape/zxtape.c
                                  DEPS    mzlib_cmt_stream mzlib_cmtspeed)

# ----------------------------------------------------------------------------
# TapeMZ: TZX/TMZ, kodeky mzcmt_*, analyzátor WAV, přehrávač TMZ
# (zdroj sdílených knihoven je TapeMZ, v klonu se nemění)
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_tzx              SOURCES tzx/tzx.c
                                  DEPS    mzlib_generic_driver mzlib_cmt_stream mzlib_endianity)

mz_add_lib(mzlib_mzcmt_fm         SOURCES mzcmt_fm/mzcmt_fm.c
                                  DEPS    mzlib_cmt_stream)

mz_add_lib(mzlib_mzcmt_manchester SOURCES mzcmt_manchester/mzcmt_manchester.c
                                  DEPS    mzlib_cmt_stream)

mz_add_lib(mzlib_mzcmt_turbo      SOURCES mzcmt_turbo/mzcmt_turbo.c
                                  DEPS    mzlib_cmt_stream mzlib_cmtspeed mzlib_endianity)

mz_add_lib(mzlib_mzcmt_fastipl    SOURCES mzcmt_fastipl/mzcmt_fastipl.c
                                  DEPS    mzlib_cmt_stream mzlib_cmtspeed mzlib_endianity)

mz_add_lib(mzlib_mzcmt_bsd        SOURCES mzcmt_bsd/mzcmt_bsd.c
                                  DEPS    mzlib_cmt_stream mzlib_cmtspeed mzlib_endianity)

mz_add_lib(mzlib_mzcmt_fsk        SOURCES mzcmt_fsk/mzcmt_fsk.c
                                  DEPS    mzlib_cmt_stream)

mz_add_lib(mzlib_mzcmt_slow       SOURCES mzcmt_slow/mzcmt_slow.c
                                  DEPS    mzlib_cmt_stream)

mz_add_lib(mzlib_mzcmt_direct     SOURCES mzcmt_direct/mzcmt_direct.c
                                  DEPS    mzlib_cmt_stream)

mz_add_lib(mzlib_wav_analyzer     SOURCES wav_analyzer/wav_analyzer.c
                                          wav_analyzer/wav_analyzer_types.c
                                          wav_analyzer/wav_classify.c
                                          wav_analyzer/wav_decode_bsd.c
                                          wav_analyzer/wav_decode_cpmtape.c
                                          wav_analyzer/wav_decode_direct.c
                                          wav_analyzer/wav_decode_fastipl.c
                                          wav_analyzer/wav_decode_fm.c
                                          wav_analyzer/wav_decode_fsk.c
                                          wav_analyzer/wav_decode_slow.c
                                          wav_analyzer/wav_decode_turbo.c
                                          wav_analyzer/wav_decode_zx.c
                                          wav_analyzer/wav_histogram.c
                                          wav_analyzer/wav_leader.c
                                          wav_analyzer/wav_preprocess.c
                                          wav_analyzer/wav_pulse.c
                                  DEPS    mzlib_generic_driver mzlib_wav mzlib_mzf mzlib_endianity
                                          mzlib_sharpmz_ascii mzlib_cmtspeed)

mz_add_lib(mzlib_tmz              SOURCES tmz/tmz.c
                                          tmz/tmz_blocks.c
                                          tmz/tmz_mzfile.c
                                          tmz/tmz_mzt.c
                                          tmz/tmz_part_fm.c
                                          tmz/tmz_part_manchester.c
                                          tmz/tmz_player.c
                                          tmz/tmz_profile.c
                                          tmz/tmz_tlv.c
                                          tmz/tmz_v1conv.c
                                  DEPS    mzlib_endianity mzlib_mzf mzlib_mztape mzlib_zxtape
                                          mzlib_tzx mzlib_cmt_stream mzlib_cmtspeed
                                          mzlib_mzcmt_fm mzlib_mzcmt_manchester mzlib_mzcmt_turbo
                                          mzlib_mzcmt_fastipl mzlib_mzcmt_bsd mzlib_mzcmt_fsk
                                          mzlib_mzcmt_slow mzlib_mzcmt_direct)

# ----------------------------------------------------------------------------
# sdlapp (SDL3 application framework)
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_sdlapp
    SOURCES sdlapp/sdlapp.c
            sdlapp/sdlapp_options.c
            sdlapp/sdlapp_paths.c
            sdlapp/sdlapp_window.c
            sdlapp/sdlapp_winmanager.c
            sdlapp/sdl3_backend/sdl3_backend.c
            sdlapp/sdl3_backend/sdl3_background_GetEventName.c
    DEPS    mz::sdl3 mz::glib mz::platform
)

# ----------------------------------------------------------------------------
# ImGui (vendored core + SDL3/OpenGL3 backendy)
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_imgui
    SOURCES imgui/imgui.cpp
            imgui/imgui_demo.cpp
            imgui/imgui_draw.cpp
            imgui/imgui_tables.cpp
            imgui/imgui_widgets.cpp
            imgui/backends/imgui_impl_opengl3.cpp
            imgui/backends/imgui_impl_sdl3.cpp
            imgui/backends/imgui_impl_sdlrenderer3.cpp
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/imgui
             ${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends
    DEPS    mz::sdl3 mz::opengl mzlib_mzfatal
)
# IM_ASSERT jde přes mzfatal (mzfatal/mzfatal_imconfig.h). Definice je PUBLIC,
# aby ji dostala knihovna ImGui i každý cíl, který ji linkuje (igfd,
# imwidgets, emulátor, testy UI): makro musí být ve všech překladových
# jednotkách shodné. Šablona imgui/imconfig.h se nemění.
target_compile_definitions(mzlib_imgui PUBLIC
    IMGUI_USER_CONFIG="libs/mzfatal/mzfatal_imconfig.h"
)

# ----------------------------------------------------------------------------
# ImGuiFileDialog (vendored, vyžaduje custom config header z aplikace)
# Konzument musí includovat src/ui-imgui/filechooser/headers (kde je
# CustomImGuiFileDialogConfig.h).
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_igfd
    NO_WARNINGS
    SOURCES igfd/ImGuiFileDialog.cpp
    DEPS    mzlib_imgui mz::glib
)
target_compile_definitions(mzlib_igfd PUBLIC
    CUSTOM_IMGUIFILEDIALOG_CONFIG="CustomImGuiFileDialogConfig.h"
)
target_include_directories(mzlib_igfd PUBLIC
    ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/headers
)

# ----------------------------------------------------------------------------
# ImWidgets (vendored, vyžaduje custom config header z aplikace)
# ----------------------------------------------------------------------------
mz_add_lib(mzlib_imwidgets
    NO_WARNINGS
    SOURCES imwidgets/ImWidgets.cpp
    DEPS    mzlib_imgui
)
target_compile_definitions(mzlib_imwidgets PUBLIC
    CUSTOM_IMWIDGETS_CONFIG="CustomImWidgetsConfig.h"
)
target_include_directories(mzlib_imwidgets PUBLIC
    ${CMAKE_SOURCE_DIR}/src/ui-imgui/filechooser/headers
)

# ----------------------------------------------------------------------------
# Aggregátní INTERFACE knihovna - propojí vše najednou
# ----------------------------------------------------------------------------
add_library(mz_libs INTERFACE)
add_library(mz::libs ALIAS mz_libs)
target_link_libraries(mz_libs INTERFACE
    mzlib_endianity
    mzlib_generic_driver
    mzlib_sharpmz_ascii
    mzlib_vram_sim
    mzlib_mz_vcode
    mzlib_mzglyphs
    mzlib_wav
    mzlib_avirec
    mzlib_cfgfile
    mzlib_cmt_stream
    mzlib_cmtspeed
    mzlib_mzfatal
    mzlib_cpu_z80
    mzlib_dasm_z80
    mzlib_z80meta
    mzlib_iasm
    mzlib_dsk
    mzlib_mzf
    mzlib_qd
    mzlib_mztape
    mzlib_zxtape
    mzlib_tzx
    mzlib_mzcmt_fm
    mzlib_mzcmt_manchester
    mzlib_mzcmt_turbo
    mzlib_mzcmt_fastipl
    mzlib_mzcmt_bsd
    mzlib_mzcmt_fsk
    mzlib_mzcmt_slow
    mzlib_mzcmt_direct
    mzlib_wav_analyzer
    mzlib_tmz
    mzlib_sdlapp
    mzlib_imgui
    mzlib_igfd
    mzlib_imwidgets
)
