mz_add_test(snapshot-io
    TYPE     EMU
    SOURCES  test_snapshot_io.c
    LABELS   "emu;snapshot"
)

mz_add_test(snapshot-xml
    TYPE     EMU
    SOURCES  test_snapshot_xml.c
    LABELS   "emu;snapshot"
)

mz_add_test(snapshot-mgr
    TYPE     EMU
    SOURCES  test_snapshot_mgr.c
    LABELS   "emu;snapshot"
)

mz_add_test(snapshot-buffer
    TYPE     EMU
    SOURCES  test_snapshot_buffer.c
    LABELS   "emu;snapshot"
)

# Upravená CG-ROM ve snapshotu: volitelná položka memory/cgrom_edit.bin (jen když je
# CG-ROM upravená), načtení bez ní úpravu zahodí; otisk záznamu vstupů na ní nezávisí.
mz_add_test(snapshot-cgrom
    TYPE     EMU
    SOURCES  test_snapshot_cgrom.c
    LABELS   "emu;snapshot;rom"
)

# Fronta požadavků na snapshot z GUI: zařazení nic neprovede, vyřídí až
# snapshot_request_poll() (emu vlákno v pauze), výsledky v pořadí zařazení.
mz_add_test(snapshot-request
    TYPE     EMU
    SOURCES  test_snapshot_request.c
    LABELS   "emu;snapshot"
)

# Quick Save a Quick Load: prázdný default_directory = pracovní adresář,
# relativní vůči němu, absolutní beze změny (N96).
mz_add_test(snapshot-quicksave-dir
    TYPE     EMU
    SOURCES  test_snapshot_quicksave_dir.c
    LABELS   "emu;snapshot"
)

# INI sekce [SNAPSHOT] se načte a propaguje do g_snapshot_settings.
mz_add_test(snapshot-config
    TYPE     EMU
    SOURCES  test_snapshot_config.c
    LABELS   "emu;snapshot"
)

# Snapshot uloží a obnoví skrytý stav Z80 (WZ, Q, EI delay, čekající
# INT/NMI, vektor, LD A,I/R, total_cycles) - round-trip přes buffer API.
mz_add_test(snapshot-z80-hidden
    TYPE     EMU
    SOURCES  test_snapshot_z80_hidden.c
    LABELS   "emu;snapshot"
)

# Snapshot uloží a obnoví stav periferií, který dřív vynechával: CTC0
# rychlá cesta (událost + báze), HW scroll MZ-800, FDC pending_rnf_end
# a rt_sinfo - round-trip přes buffer API.
mz_add_test(snapshot-periph-hidden
    TYPE     EMU
    SOURCES  test_snapshot_periph_hidden.c
    LABELS   "emu;snapshot"
)

# Načtení snapshotu a diskety vložené ze souboru: disk se neuloží do
# jiného souboru, než ze kterého byl načten, a ochrana proti zápisu se
# řídí vloženým médiem, ne polem readonly ze snapshotu.
mz_add_test(snapshot-fdc-media
    TYPE     EMU
    SOURCES  test_snapshot_fdc_media.c
    LABELS   "emu;snapshot"
)

# Načtení snapshotu a Quick Disk vložený ze souboru: obraz se neuloží do
# jiného souboru, než ze kterého byl načten, a přítomnost disku i ochrana
# proti zápisu se řídí vloženým médiem, ne poli ze snapshotu.
mz_add_test(snapshot-qdisk-media
    TYPE     EMU
    SOURCES  test_snapshot_qdisk_media.c
    LABELS   "emu;snapshot"
)

# Snapshot s jiným stavem MZ-1R18 než nastavení (E23b B1): záloha
# uživatele se do výslovné změny nastavení nezapisuje.
mz_add_test(snapshot-ramdisk-backup
    TYPE     EMU
    SOURCES  test_snapshot_ramdisk_backup.c
    LABELS   "emu;snapshot"
)

# Surový checkpoint v paměti (krok zpět, záznam vstupů): backend bez ZIP,
# sdílení stránek velkých položek, uložení a načtení stavu stroje.
mz_add_test(snapshot-checkpoint
    TYPE     EMU
    SOURCES  test_snapshot_checkpoint.c
    LABELS   "emu;snapshot"
)

# Karta GIDE: rozdělané přenosy, hodiny a fáze po načtení, disky podle
# otevřených obrazů, odpojená karta beze stopy ve snapshotu i v otisku.
mz_add_test(snapshot-gide
    TYPE     EMU
    SOURCES  test_snapshot_gide.c
    LABELS   "emu;snapshot"
)

# Řadič IDE8: rozdělané přenosy, jiný vložený obraz, stavy z verze 2.0.8,
# odmítnutí neplatných hodnot.
mz_add_test(snapshot-ide8
    TYPE     EMU
    SOURCES  test_snapshot_ide8.c
    LABELS   "emu;snapshot"
)

# Hodnoty mimo rozsah ve snapshotu: pole, která indexují paměť (PSG, MemExt,
# Z80 PIO, FDC, Quick Disk, GDG, RAM disk), jsou po načtení v bezpečném rozsahu.
mz_add_test(snapshot-sanitize
    TYPE     EMU
    SOURCES  test_snapshot_sanitize.c
    LABELS   "emu;snapshot"
)
