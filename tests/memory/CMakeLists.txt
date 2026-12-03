mz_add_test(memory
    TYPE     EMU
    SOURCES  test_memory.c
    LABELS   "emu;memory"
)

# Zápis do CG-ROM běžícího stroje: obě kopie (g_memory.ROM a g_rom.cgrom), původní data
# netknutá, návrat, nová instalace ROM, reset, zámek stavu zařízení.
mz_add_test(rom_cgrom
    TYPE     EMU
    SOURCES  test_rom_cgrom.c
    LABELS   "emu;memory;rom"
)

mz_add_test(memext
    TYPE     EMU
    SOURCES  test_memext.c
    LABELS   "emu;memory"
)

mz_add_test(regions
    TYPE     EMU
    SOURCES  test_regions.c
    LABELS   "emu;memory;debugger"
)

# Okno MemExt Map Settings: přemapování (memext_map_pwrite + memory_reconnect_ram)
# provádí emu vlákno přes memext_map_request / _poll, ne přímo UI vlákno.
mz_add_test(memext_map_request
    TYPE     EMU
    SOURCES  test_memext_map_request.c
    LABELS   "emu;memory"
)

# Dialogy Load MemExt a Save MemExt: meze počátku, velikosti a posunu
# v souboru a kontrola rozsahu před čtením a zápisem (čisté funkce bez
# ImGui a bez emu core).
mz_add_test(memext_range
    TYPE     STANDALONE
    SOURCES  test_memext_range.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/memext/memext_range.c
    LABELS   "standalone;memory"
)
if(TARGET test_memext_range)
    target_include_directories(test_memext_range PRIVATE ${CMAKE_SOURCE_DIR}/src/ui-imgui/memext)
endif()

# Dialogy Load MemExt a Save MemExt: otevření souboru, délka a zápis
# hlavičky MZF a dat (memext_file.c, tytéž funkce volají dialogy) s cestou
# s diakritikou v locale CRT "" i "C" (krok S31); jméno v hlavičce převádí
# do Sharp MZ ASCII knihovna mzf (krok S33, proto mzlib_mzf a sharpmz_ascii).
mz_add_test(memext_file
    TYPE     STANDALONE
    SOURCES  test_memext_file.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/memext/memext_file.c
    LIBS     mzlib_mzf mzlib_sharpmz_ascii
    LABELS   "standalone;memory"
)
if(TARGET test_memext_file)
    target_include_directories(test_memext_file PRIVATE ${CMAKE_SOURCE_DIR}/src/ui-imgui/memext)
endif()

# Soubor ze Save MemExt s hlavičkou MZF otevře knihovna mzf emulátoru
# (kazeta, přímé spuštění MZF) a přečte typ, jméno, velikost a adresy
# zadané v dialogu (krok S32; dřív byla pole hlavičky o bajt posunutá).
mz_add_test(memext_file_mzf
    TYPE     LIB
    SOURCES  test_memext_file_mzf.c
             ${CMAKE_SOURCE_DIR}/src/ui-imgui/memext/memext_file.c
    LABELS   "lib;memory"
)
if(TARGET test_memext_file_mzf)
    target_include_directories(test_memext_file_mzf PRIVATE ${CMAKE_SOURCE_DIR}/src/ui-imgui/memext)
endif()

# Čtení mapovaných portů 0E000h-0E008h (režim MZ-700) debuggerem bez
# vedlejšího efektu: autotype, vkbd probe, klopný obvod LSB/MSB 8253.
mz_add_test(mapped_io_peek
    TYPE     EMU
    SOURCES  test_mapped_io_peek.c
    LABELS   "emu;memory;debugger"
)

# Sdílený hash SHA-256 částí stavu (state_hash.c): testovací vektory a co
# patří do hashe RAM / MemExt / VRAM / PCG / obrazu (result.json automatizace).
mz_add_test(state_hash
    TYPE     EMU
    SOURCES  test_state_hash.c
    LABELS   "emu;memory"
)

# Obsahový otisk stroje po částech (machine_hash.c): skladba celkového
# otisku a co vidí části memmap, rom, inputs, cmt, media a ramdisk.
mz_add_test(machine_hash
    TYPE     EMU
    SOURCES  test_machine_hash.c
    LABELS   "emu;memory"
)
