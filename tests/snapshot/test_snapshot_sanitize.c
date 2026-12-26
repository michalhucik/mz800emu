/**
 * @file test_snapshot_sanitize.c
 * @brief Načtení snapshotu s hodnotami mimo rozsah: pole, která indexují
 *        paměť, jsou po načtení v bezpečném rozsahu.
 *
 * Handlery snapshotu při ukládání zapisují pole stavu tak, jak jsou. Test
 * proto do stavu stroje vloží hodnotu mimo rozsah, uloží snapshot do bufferu
 * (vznikne archiv, jaký by dal poškozený nebo podvržený soubor .mzs), stav
 * vrátí a snapshot načte přes snapshot_load_from_buffer(). Po načtení musí
 * být pole v rozsahu, který kód za běhu předpokládá:
 *   - PSG: latch_cs (index psg->channel[]), attn, noise.div_type, noise.type,
 *   - MemExt: g_memext.map[] (číslo 4 KB banky),
 *   - Z80 PIO: interrupt_port_id, icena_event_port_id (index g_pioz80.port[]),
 *     jméno události ICENA,
 *   - FDC WD279x: buffer_pos a data_counter (index a délka v chip->buffer),
 *   - Quick Disk: REG_addr (index Wreg[8]),
 *   - GDG: screen_need_update_from, last_updated_border_pixel (sloupce řádku
 *     framebufferu),
 *   - RAM disk MZ-1R18: size (délka bufferu a maska banky).
 * U každého pole se ověřuje i to, že se platná hodnota načtením nezmění.
 *
 * Test stroj nekrokuje: hodnotu mimo rozsah pozná porovnáním, ne pádem,
 * a selže tak i bez sanitizéru.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <string.h>

#include "emulator/snapshot/snapshot.h"
#include "emulator/emulator.h"
#include "mzarch/mzarch.h"
#include "mzarch/mzarch_config.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gdg/video.h"
#include "hw-generic/memory/memext.h"
#include "hw-generic/psg/psg.h"
#if HAVE_PIOZ80
#include "hw-generic/pioz80/pioz80.h"
#endif
#if CFG_HWEXT_HAVE_FDC
#include "hw-generic/fdc/fdc.h"
#endif
#if CFG_HWEXT_HAVE_QDISK
#include "hw-generic/qdisk/qdisk.h"
#endif
#if CFG_HWEXT_HAVE_RAMDISK
#include "hw-generic/ramdisk/ramdisk.h"
#endif

void setUp(void) { }
void tearDown(void)
{
    g_emulator.paused = false;
}

/** @brief Uloží snapshot do bufferu (v pauze), vrátí ho; volající uvolní g_free(). */
static uint8_t *save(size_t *size)
{
    g_emulator.paused = true;
    uint8_t *buf = NULL;
    en_SNAPSHOT_RESULT res = snapshot_save_to_buffer("sanitize", &buf, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, res, snapshot_result_to_string(res));
    return buf;
}

/** @brief Načte snapshot z bufferu a buffer uvolní. */
static void load(uint8_t *buf, size_t size)
{
    en_SNAPSHOT_RESULT res = snapshot_load_from_buffer(buf, size);
    g_free(buf);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, res, snapshot_result_to_string(res));
}

#if HAVE_PSG >= 1
/* PSG: číslo kanálu, útlum a typ šumu se ořežou jako při zápisu na port. */
void test_psg_out_of_range(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    st_PSG *psg = &g_psg_module.psg[0];
    const st_PSG backup = *psg;

    psg->latch_cs = 0x47;
    psg->channel[1].attn = (en_ATTENUATOR)0x1f;
    psg->channel[2].attn = (en_ATTENUATOR)0x05;                 /* platná hodnota */
    psg->channel[3].noise.div_type = (en_NOISE_DIV_TYPE)0x27;
    psg->channel[3].noise.type = (en_NOISE_TYPE)0x05;
    size_t size = 0;
    uint8_t *buf = save(&size);

    *psg = backup;
    load(buf, size);
    const st_PSG got = *psg;
    *psg = backup;

    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x03, got.latch_cs, "latch_cs & 0x03");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x0f, (unsigned)got.channel[1].attn, "attn & 0x0f");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x05, (unsigned)got.channel[2].attn, "valid attn kept");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x03, (unsigned)got.channel[3].noise.div_type, "noise.div_type & 0x03");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x01, (unsigned)got.channel[3].noise.type, "noise.type & 0x01");
}
#endif

/* MemExt: číslo banky v mapě má osm bitů. */
void test_memext_map_out_of_range(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    uint32_t backup[MEMEXT_RAW_MAP_SIZE];
    memcpy(backup, g_memext.map, sizeof(backup));

    g_memext.map[2] = 0x00012345u;
    g_memext.map[5] = 0xFFFFFF80u;
    g_memext.map[7] = 0x0000007Fu;      /* platná hodnota: poslední banka RAM */
    g_memext.map[9] = 0x000000FFu;      /* platná hodnota: poslední banka FLASH */
    size_t size = 0;
    uint8_t *buf = save(&size);

    memcpy(g_memext.map, backup, sizeof(backup));
    load(buf, size);
    uint32_t got[MEMEXT_RAW_MAP_SIZE];
    memcpy(got, g_memext.map, sizeof(got));

    /* čistý stav zpět i s přepojením paměti (načtením snapshotu výchozí mapy) */
    memcpy(g_memext.map, backup, sizeof(backup));
    buf = save(&size);
    load(buf, size);

    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x45, got[2], "map[2] & 0xff");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x80, got[5], "map[5] & 0xff");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0x7F, got[7], "valid RAM bank kept");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(0xFF, got[9], "valid FLASH bank kept");
    for (int i = 0; i < MEMEXT_RAW_MAP_SIZE; i++) {
        TEST_ASSERT_TRUE_MESSAGE(got[i] <= 0xff, "map entry within 8 bits");
    }
}

#if HAVE_PIOZ80
/* Z80 PIO: čísla portů mimo A, B, NONE se nahradí NONE a zruší se, co by na port sáhlo. */
void test_pioz80_port_id_out_of_range(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    const st_PIOZ80 backup = g_pioz80;

    g_pioz80.interrupt = PIOZ80_INTERRUPT_RECEIVED;
    g_pioz80.interrupt_port_id = (en_PIOZ80_PORT_ID)5;
    g_pioz80.icena_event_port_id = (en_PIOZ80_PORT_ID)1000;
    g_pioz80.icena_event.ticks = 100;
    g_pioz80.icena_event.event_name = MZEVENT_GDG_HBLN_END;
    size_t size = 0;
    uint8_t *buf = save(&size);

    g_pioz80 = backup;
    load(buf, size);
    const st_PIOZ80 got = g_pioz80;
    g_pioz80 = backup;

    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_PORT_NONE, (int)got.interrupt_port_id, "interrupt_port_id");
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_INTERRUPT_NONE, (int)got.interrupt, "interrupt without a port");
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_PORT_NONE, (int)got.icena_event_port_id, "icena_event_port_id");
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, (int)got.icena_event.ticks, "icena event without a port");
    TEST_ASSERT_EQUAL_INT_MESSAGE(MZEVENT_PIOZ80, (int)got.icena_event.event_name, "icena event name");
}

/* Z80 PIO: platný stav (přerušení v obsluze portu B, čekající ICENA portu A) se nemění. */
void test_pioz80_valid_state_kept(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    const st_PIOZ80 backup = g_pioz80;

    g_pioz80.interrupt = PIOZ80_INTERRUPT_RECEIVED;
    g_pioz80.interrupt_port_id = PIOZ80_PORT_B;
    g_pioz80.icena_event_port_id = PIOZ80_PORT_A;
    g_pioz80.icena_event.ticks = 4321;
    g_pioz80.icena_event.event_name = MZEVENT_PIOZ80;
    size_t size = 0;
    uint8_t *buf = save(&size);

    g_pioz80 = backup;
    load(buf, size);
    const st_PIOZ80 got = g_pioz80;
    g_pioz80 = backup;

    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_PORT_B, (int)got.interrupt_port_id, "interrupt_port_id");
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_INTERRUPT_RECEIVED, (int)got.interrupt, "interrupt");
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_PORT_A, (int)got.icena_event_port_id, "icena_event_port_id");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(4321, got.icena_event.ticks, "icena event ticks");
}
#endif

#if CFG_HWEXT_HAVE_FDC
/**
 * @brief Uloží a načte snapshot se zadaným stavem přenosu řadiče FDC0.
 * @param command      Registr příkazu.
 * @param buffer_pos   Poloha v bufferu.
 * @param data_counter Zbývající délka přenosu.
 * @param got_pos      Výstup: poloha po načtení.
 * @param got_counter  Výstup: délka po načtení.
 * @post Stav řadiče je stejný jako před voláním.
 */
static void fdc_transfer_roundtrip(uint8_t command, uint16_t buffer_pos, uint16_t data_counter,
                                   uint16_t *got_pos, uint16_t *got_counter)
{
    st_WD279X *chip = &g_fdc[FDC0].wd279x;
    const st_WD279X backup = *chip;

    chip->regCOMMAND = command;
    chip->status_mode = WD279X_STATUS_MODE_TYPE_II_III;
    chip->buffer_pos = buffer_pos;
    chip->data_counter = data_counter;
    chip->current_sector_size = 0x200;
    size_t size = 0;
    uint8_t *buf = save(&size);

    *chip = backup;
    load(buf, size);
    *got_pos = chip->buffer_pos;
    *got_counter = chip->data_counter;
    *chip = backup;
}

/* FDC: přenos, který by šel za konec bufferu, se zruší; platný se nemění. */
void test_fdc_transfer_out_of_range(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    uint16_t pos = 0, counter = 0;

    /* READ SECTOR: poloha za bufferem */
    fdc_transfer_roundtrip(0x80, 0x3000, 0x0200, &pos, &counter);
    TEST_ASSERT_TRUE_MESSAGE(counter == 0 || (pos <= WD279X_BUFFER_SIZE && counter <= WD279X_BUFFER_SIZE - pos),
                             "read: transfer inside the buffer");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, counter, "read: transfer cancelled");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, pos, "read: position reset");

    /* WRITE SECTOR: poloha v bufferu, délka přes jeho konec */
    fdc_transfer_roundtrip(0xA0, 0x03F0, 0x0200, &pos, &counter);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, counter, "write: transfer cancelled");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0, pos, "write: position reset");

    /* platný přenos sektoru 1024 B uprostřed: beze změny */
    fdc_transfer_roundtrip(0x80, 0x0100, 0x0300, &pos, &counter);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0100, pos, "valid position kept");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x0300, counter, "valid counter kept");

    /* WRITE TRACK: hodnoty se omezí na největší možné */
    fdc_transfer_roundtrip(0xF4, 0x07FF, 0x0900, &pos, &counter);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(WD279X_BUFFER_BASE_SIZE, pos, "write track: position clamped");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(WD279X_BUFFER_SIZE, counter, "write track: counter clamped");
}
#endif

#if CFG_HWEXT_HAVE_QDISK
/* Quick Disk: číslo registru SIO má tři bity. */
void test_qdisk_reg_addr_out_of_range(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    const en_QDSIO_REGADRR backup0 = g_qdisk.channel[0].REG_addr;
    const en_QDSIO_REGADRR backup1 = g_qdisk.channel[1].REG_addr;

    g_qdisk.channel[0].REG_addr = (en_QDSIO_REGADRR)0x1234;
    g_qdisk.channel[1].REG_addr = (en_QDSIO_REGADRR)5;          /* platná hodnota */
    size_t size = 0;
    uint8_t *buf = save(&size);

    g_qdisk.channel[0].REG_addr = backup0;
    g_qdisk.channel[1].REG_addr = backup1;
    load(buf, size);
    const unsigned got0 = (unsigned)g_qdisk.channel[0].REG_addr;
    const unsigned got1 = (unsigned)g_qdisk.channel[1].REG_addr;
    g_qdisk.channel[0].REG_addr = backup0;
    g_qdisk.channel[1].REG_addr = backup1;

    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x1234 & 0x07, got0, "REG_addr & 0x07");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(5, got1, "valid REG_addr kept");
}
#endif

/**
 * @brief Uloží a načte snapshot se zadanými polohami kreslení řádku.
 * @param need_from   Hodnota screen_need_update_from.
 * @param border      Hodnota last_updated_border_pixel.
 * @param got_from    Výstup: screen_need_update_from po načtení.
 * @param got_border  Výstup: last_updated_border_pixel po načtení.
 * @post Obě pole mají hodnotu jako před voláním.
 */
static void gdg_row_state_roundtrip(unsigned need_from, unsigned border, unsigned *got_from, unsigned *got_border)
{
    const unsigned backup_from = g_gdg.screen_need_update_from;
    const unsigned backup_border = g_gdg.last_updated_border_pixel;

    g_gdg.screen_need_update_from = need_from;
    g_gdg.last_updated_border_pixel = border;
    size_t size = 0;
    uint8_t *buf = save(&size);

    g_gdg.screen_need_update_from = backup_from;
    g_gdg.last_updated_border_pixel = backup_border;
    load(buf, size);
    *got_from = g_gdg.screen_need_update_from;
    *got_border = g_gdg.last_updated_border_pixel;
    g_gdg.screen_need_update_from = backup_from;
    g_gdg.last_updated_border_pixel = backup_border;
}

/* GDG: polohy kreslení za koncem řádku se vrátí na začátek řádku; platné se nemění. */
void test_gdg_row_state_out_of_range(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    unsigned from = 1, border = 1;

    gdg_row_state_roundtrip(100000u, 100000u, &from, &border);
    TEST_ASSERT_TRUE_MESSAGE(from <= VIDEO_CANVAS_WIDTH, "screen_need_update_from inside the row");
    TEST_ASSERT_TRUE_MESSAGE(border <= VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1, "last_updated_border_pixel inside the row");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, from, "screen_need_update_from reset");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, border, "last_updated_border_pixel reset");

    gdg_row_state_roundtrip(VIDEO_CANVAS_WIDTH + 1, VIDEO_BEAM_DISPLAY_LAST_COLUMN + 2, &from, &border);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, from, "first invalid screen_need_update_from reset");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, border, "first invalid last_updated_border_pixel reset");

    /* Největší platné hodnoty načtení projdou bez zásahu kontroly, ale po
     * načtení je přepíše překreslení obrazu: stačí, že zůstanou v řádku. */
    gdg_row_state_roundtrip(VIDEO_CANVAS_WIDTH, VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1, &from, &border);
    TEST_ASSERT_TRUE_MESSAGE(from <= VIDEO_CANVAS_WIDTH, "valid screen_need_update_from stays inside the row");
    TEST_ASSERT_TRUE_MESSAGE(border <= VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1, "valid last_updated_border_pixel stays inside the row");
}

#if CFG_HWEXT_HAVE_RAMDISK
/* RAM disk MZ-1R18: velikost mimo 0 až 0FFh se nepřevezme (záporná dá buffer délky 0 a banku do 0FFh). */
void test_ramdisk_size_out_of_range(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    st_RAMDISKMEDIUM *u = &g_ramdisk.std.user;
    if (u->connected || u->memory != NULL || g_ramdisk.std.ext_filepath != NULL) {
        TEST_IGNORE_MESSAGE("Přeskočeno (test počítá s odpojeným RAM diskem bez paměti)");
    }
    const en_RAMDISK_BANKMASK backup = u->size;
    static const int bad[] = { -1, -2, 0x100, 0x7fffffff };

    for (size_t i = 0; i < G_N_ELEMENTS(bad); i++) {
        u->size = (en_RAMDISK_BANKMASK)bad[i];
        size_t size = 0;
        uint8_t *buf = save(&size);

        u->size = backup;
        load(buf, size);
        const int got = (int)u->size;
        u->size = backup;

        TEST_ASSERT_TRUE_MESSAGE(got >= 0 && got <= (int)RAMDISK_SIZE_16M, "size within the bank mask");
        TEST_ASSERT_EQUAL_INT_MESSAGE((int)backup, got, "invalid size not taken over");
    }
}
#endif

/* === MAIN === */

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();

#if HAVE_PSG >= 1
    RUN_TEST(test_psg_out_of_range);
#endif
    RUN_TEST(test_memext_map_out_of_range);
#if HAVE_PIOZ80
    RUN_TEST(test_pioz80_port_id_out_of_range);
    RUN_TEST(test_pioz80_valid_state_kept);
#endif
#if CFG_HWEXT_HAVE_FDC
    RUN_TEST(test_fdc_transfer_out_of_range);
#endif
#if CFG_HWEXT_HAVE_QDISK
    RUN_TEST(test_qdisk_reg_addr_out_of_range);
#endif
    RUN_TEST(test_gdg_row_state_out_of_range);
#if CFG_HWEXT_HAVE_RAMDISK
    RUN_TEST(test_ramdisk_size_out_of_range);
#endif

    int result = UNITY_END();
    mztest_teardown();
    return result;
}
