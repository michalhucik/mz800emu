/**
 * @file   test_pioz80_ctrl_decode.c
 * @brief  Výklad posledního bajtu zapsaného na řídicí port Z80 PIO.
 *
 * Ověřuje dvojici "poslední bajt + stav automatu před jeho zpracováním"
 * (g_pioz80_port_a/b_last_ctrl_byte, g_pioz80_port_a/b_last_ctrl_expect)
 * a čistý dekodér pioz80_ctrl_decode(): Mode Control Word pro Mode 3
 * a Interrupt Control Word s následující maskou se nesmějí vyložit jako
 * navazující bajt jen proto, že se automat jejich zápisem posunul.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <string.h>

#include "hw-generic/pioz80/pioz80.h"

/** @brief Příprava před testem (rozhraní Unity): čip po zapnutí a resetu. */
void setUp(void)
{
    pioz80_init();
    pioz80_reset();
}

/** @brief Úklid po testu (rozhraní Unity). */
void tearDown(void) { }

/**
 * @brief Vyloží poslední řídicí bajt portu ze zrcadel jádra.
 * @param port_id PIOZ80_PORT_A nebo PIOZ80_PORT_B.
 * @return Výklad posledního zapsaného bajtu.
 */
static st_PIOZ80_CTRL_DECODE decode_last(en_PIOZ80_PORT_ID port_id)
{
    st_PIOZ80_CTRL_DECODE d;
    if (port_id == PIOZ80_PORT_A)
        pioz80_ctrl_decode(g_pioz80_port_a_last_ctrl_byte, (en_PIOZ80_EXPECT) g_pioz80_port_a_last_ctrl_expect, &d);
    else
        pioz80_ctrl_decode(g_pioz80_port_b_last_ctrl_byte, (en_PIOZ80_EXPECT) g_pioz80_port_b_last_ctrl_expect, &d);
    return d;
}

/** @brief Po initu jsou zrcadla nulová a výklad je Interrupt Vector Word s vektorem 0. */
void test_pioz80_ctrl_mirror_after_init(void)
{
    TEST_ASSERT_EQUAL_HEX8(0x00, g_pioz80_port_a_last_ctrl_byte);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_COMMAND, g_pioz80_port_a_last_ctrl_expect);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_COMMAND, g_pioz80_port_b_last_ctrl_expect);
    st_PIOZ80_CTRL_DECODE d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_IVW, d.kind);
}

/** @brief Mode Control Word pro Mode 3 zůstane po zápisu vyložen jako MCW; bajt po něm jako výběr směru. */
void test_pioz80_ctrl_mode3_then_io_select(void)
{
    /* 0xCF = D7-D6 11 (Mode 3), D3-D0 1111 (MCW) */
    pioz80_write_byte(PIOZ80_ADDR_CTRL_A, 0xCF);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_IOMCW, g_pioz80.port[PIOZ80_PORT_A].ctrl_expect);
    st_PIOZ80_CTRL_DECODE d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_CTRL_KIND_MCW, d.kind, "MCW for Mode 3 must decode as Mode Control Word");
    TEST_ASSERT_EQUAL_UINT8(3, d.mode);

    /* následný bajt je výběr směru */
    pioz80_write_byte(PIOZ80_ADDR_CTRL_A, 0x3F);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_COMMAND, g_pioz80.port[PIOZ80_PORT_A].ctrl_expect);
    d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_CTRL_KIND_IO_SELECT, d.kind, "byte after MCW Mode 3 must decode as IO select");
    TEST_ASSERT_EQUAL_HEX8(0x3F, d.value);
    TEST_ASSERT_EQUAL_HEX8(0x3F, g_pioz80.port[PIOZ80_PORT_A].io_mask);

    /* port B se zápisy na port A nezměnil */
    TEST_ASSERT_EQUAL_HEX8(0x00, g_pioz80_port_b_last_ctrl_byte);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_COMMAND, g_pioz80_port_b_last_ctrl_expect);
}

/** @brief Interrupt Control Word s bitem masky zůstane vyložen jako ICW; bajt po něm jako maska přerušení. */
void test_pioz80_ctrl_icw_then_mask(void)
{
    /* 0xB7 = D7 ENA 1, D6 FNC 0 (OR), D5 LVL 1 (HIGH), D4 maska následuje, D3-D0 0111 (ICW) */
    pioz80_write_byte(PIOZ80_ADDR_CTRL_B, 0xB7);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_INTMCW, g_pioz80.port[PIOZ80_PORT_B].ctrl_expect);
    st_PIOZ80_CTRL_DECODE d = decode_last(PIOZ80_PORT_B);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_CTRL_KIND_ICW, d.kind, "ICW with mask bit must decode as Interrupt Control Word");
    TEST_ASSERT_EQUAL_UINT8(1, d.icena);
    TEST_ASSERT_EQUAL_UINT8(0, d.icfnc);
    TEST_ASSERT_EQUAL_UINT8(1, d.iclvl);
    TEST_ASSERT_EQUAL_UINT8(1, d.mask_follows);

    pioz80_write_byte(PIOZ80_ADDR_CTRL_B, 0xEF);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_COMMAND, g_pioz80.port[PIOZ80_PORT_B].ctrl_expect);
    d = decode_last(PIOZ80_PORT_B);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PIOZ80_CTRL_KIND_INT_MASK, d.kind, "byte after ICW with mask bit must decode as interrupt mask");
    TEST_ASSERT_EQUAL_HEX8(0xEF, d.value);
    TEST_ASSERT_EQUAL_HEX8(0xEF, g_pioz80.port[PIOZ80_PORT_B].icmask);
}

/** @brief Slova, která automat neposouvají, se vykládají podle bitů: IVW, MCW mimo Mode 3, ICW bez masky, IDW, neplatné. */
void test_pioz80_ctrl_plain_words(void)
{
    st_PIOZ80_CTRL_DECODE d;

    pioz80_write_byte(PIOZ80_ADDR_CTRL_A, 0x4E); /* bit 0 = 0: vektor */
    d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_IVW, d.kind);
    TEST_ASSERT_EQUAL_HEX8(0x4E, d.vector);

    pioz80_write_byte(PIOZ80_ADDR_CTRL_A, 0x0F); /* MCW, Mode 0 */
    d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_MCW, d.kind);
    TEST_ASSERT_EQUAL_UINT8(0, d.mode);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CWSTATE_EXPECT_COMMAND, g_pioz80.port[PIOZ80_PORT_A].ctrl_expect);

    pioz80_write_byte(PIOZ80_ADDR_CTRL_A, 0x47); /* ICW bez masky: FNC AND */
    d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_ICW, d.kind);
    TEST_ASSERT_EQUAL_UINT8(0, d.icena);
    TEST_ASSERT_EQUAL_UINT8(1, d.icfnc);
    TEST_ASSERT_EQUAL_UINT8(0, d.mask_follows);

    pioz80_write_byte(PIOZ80_ADDR_CTRL_A, 0x83); /* IDW, povolit */
    d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_IDW, d.kind);
    TEST_ASSERT_EQUAL_UINT8(1, d.icena);

    pioz80_write_byte(PIOZ80_ADDR_CTRL_A, 0x05); /* neplatná kombinace D3-D0 */
    d = decode_last(PIOZ80_PORT_A);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_INVALID, d.kind);
    TEST_ASSERT_EQUAL_HEX8(0x05, d.cmd);
}

/** @brief Čistý dekodér: stav automatu rozhoduje před bity bajtu. */
void test_pioz80_ctrl_decode_pure(void)
{
    st_PIOZ80_CTRL_DECODE d;
    pioz80_ctrl_decode(0xCF, PIOZ80_CWSTATE_EXPECT_IOMCW, &d);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_IO_SELECT, d.kind);
    pioz80_ctrl_decode(0xCF, PIOZ80_CWSTATE_EXPECT_INTMCW, &d);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_INT_MASK, d.kind);
    pioz80_ctrl_decode(0xCF, PIOZ80_CWSTATE_EXPECT_COMMAND, &d);
    TEST_ASSERT_EQUAL_INT(PIOZ80_CTRL_KIND_MCW, d.kind);
    TEST_ASSERT_EQUAL_UINT8(3, d.mode);
}

/**
 * @brief Vstupní bod testu.
 * @return Počet neúspěšných testů (0 = vše prošlo).
 */
int main(void)
{
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_pioz80_ctrl_mirror_after_init);
    RUN_TEST(test_pioz80_ctrl_mode3_then_io_select);
    RUN_TEST(test_pioz80_ctrl_icw_then_mask);
    RUN_TEST(test_pioz80_ctrl_plain_words);
    RUN_TEST(test_pioz80_ctrl_decode_pure);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
