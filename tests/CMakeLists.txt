# tests/CMakeLists.txt
#
# Root testovacího adresáře. Definice individuálních testů jsou rozdělené
# podle skupin do per-folder CMakeLists.txt.
#
# Test typy (viz cmake/AddMzTest.cmake pro mz_add_test()):
#   STANDALONE - jen lib + Unity (žádné emu core)
#   LIB        - lib + emu core + headless stuby
#   EMU        - full emu core + stuby
#   UI         - full + ImGui + SDL3 + OpenGL
#
# Po build je dostupné:
#   ctest --test-dir build               (všechny testy)
#   ctest --test-dir build -L lib         (jen LIB testy)
#   ctest --test-dir build -R cfgfile    (regex match)
#   make test                            (= ctest)

# Standalone (lib + Unity)
add_subdirectory(libs/iasm)
add_subdirectory(libs/cmtspeed)
add_subdirectory(libs/cpu_z80)
add_subdirectory(libs/sdlapp)
add_subdirectory(libs/z80meta)
add_subdirectory(libs/dasm_sym)
add_subdirectory(libs/dasm_h_suffix_sym)
add_subdirectory(libs/dasm_export)
add_subdirectory(libs/dasm_motorola_ix)
add_subdirectory(libs/dasm_prefix)
add_subdirectory(libs/psg_scope)
add_subdirectory(libs/mzglyphs)
add_subdirectory(libs/mcs48)
add_subdirectory(libs/mz1p16)
add_subdirectory(devices/pcg700)
add_subdirectory(devices/suc80)
add_subdirectory(devices/kp80)
add_subdirectory(devices/qdisk_qdf)
add_subdirectory(devices/pcg1500)
add_subdirectory(cg)

# Lib (lib + emu core + stuby)
add_subdirectory(libs/cfgfile)
add_subdirectory(libs/cmt_stream)
add_subdirectory(libs/dsk)
add_subdirectory(libs/generic_driver)
add_subdirectory(libs/mzf)
add_subdirectory(libs/mztape)
add_subdirectory(libs/sharpmz_ascii)
add_subdirectory(libs/vram_sim)
add_subdirectory(libs/wav)
add_subdirectory(libs/avirec)
add_subdirectory(libs/zxtape)
add_subdirectory(libs/tmz)
add_subdirectory(videorec)
add_subdirectory(screenshot)
add_subdirectory(audio)

# Python testy pomocných skriptů z docs/tools/ (bez Pythonu se neregistrují)
add_subdirectory(tools)

# Neinteraktivní režim chyb (podprocesy s pomocnou binárkou)
add_subdirectory(mzfatal)

# Informace o buildu: generátor build_revision.c a volba --version
add_subdirectory(buildinfo)

# Emu core
add_subdirectory(sanity)
add_subdirectory(debugger)
add_subdirectory(memory)
add_subdirectory(peripherals)
add_subdirectory(snapshot)
add_subdirectory(replay)
add_subdirectory(baseui)
add_subdirectory(recent_media)
add_subdirectory(version_check)

# UI
add_subdirectory(ui)

# MCP backend (V0.A.2+) - standalone testy; tests/mcp/CMakeLists.txt
# sám rozhoduje (MZ_NO_MCP guard) jestli se zaregistrují.
add_subdirectory(mcp)
