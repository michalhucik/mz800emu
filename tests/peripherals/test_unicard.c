/*
 * test_unicard.c - unit testy pro Unicard / UNIMGR
 *
 * Pokrývá:
 *   - smoke: cmdRESET, cmdREV, cmdGETCWD
 *   - parser-equivalence: cmdOPEN s param_format "BS"
 *
 * Test komunikuje s unicard přes IORQ na portech 0x50 (CMD) a 0x51 (DATA),
 * stejně jako reálný Z80 kód. Pracovní SD root je vytvořen v dočasném
 * adresáři (g_dir_make_tmp) a po každém testu se rekurzivně smaže.
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_sfn.h"
#include "hw-generic/unicard/unicard_hostfs.h"  /* unicard_file_* (cesta uc1), měření místa */
#include "hw-generic/unicard/fw/uc3_026/uc3_026_cmd.h"  /* kódy příkazů (shodné v uc1 i uc3) */
#include "baseui/baseui_tools.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/gdg/gdgclk.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/fdc/fdc.h"
#include "cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"

/* Porty unicard (interní mapování unimgr_write_byte/unimgr_read_byte). */
#define UNICARD_PORT_CMD   0x50
#define UNICARD_PORT_DATA  0x51

/* Status master bity (1. bajt statusu). */
#define UNICARD_STS_BUSY      0x01  /* PARAMRQ - čekáme parametry */
#define UNICARD_STS_DOUTRQ    0x02  /* máme výstupní data */
#define UNICARD_STS_READDIR   0x04
#define UNICARD_STS_READ      0x08
#define UNICARD_STS_WRITE     0x10
#define UNICARD_STS_EOF       0x20
#define UNICARD_STS_ERROR     0x80

/* Firmware uc3 0.26 je od zavedení 0.37 jen pro MZ-700 a MZ-1500 (rozhodnutí
 * R1 plánu unicard-fw037). Testy se překládají jen pro MZ-800 (MZARCH 800),
 * proto testy uc3 0.26 běží jako MZ-1500: test_set_fw() přepne
 * g_mzarch_platform_numeric na stroj, kde firmware existuje (uc1 = 800,
 * uc3 0.26 = 1500). Manažer na SD je pak V2.11b pro MZ-1500. */
#define TEST_UNICARD_MGR_MZF      "mgr1500.mzf"

/* Firmwary z registru (unicard_fw.h), které testy přepínají. V sestavení
 * s vypnutým modulem (volba CMake MZ_UNICARD_FW_<ID>=OFF) je NULL: testy uc3
 * se pak přeskočí celé (setUp), části uc1 jen tam, kde se uc1 testuje. */
#define TEST_FW_UC1   unicard_fw_find("uc1-rev60")
#define TEST_FW_UC3   unicard_fw_find("uc3-0.26")

/* uc1 jde testovat: modul je v sestavení (stroj přepne test_set_fw()). */
#define TEST_HAVE_UC1 ( TEST_FW_UC1 != NULL )
#define TEST_UNICARD_MGR_MZF_PATH     "/" UNICARD_UNIMGR_DIR "/" TEST_UNICARD_MGR_MZF

/**
 * @brief Zvolí firmware a stroj, na kterém existuje (uc1 MZ-800, uc3 0.26 MZ-1500).
 * @param fw Firmware z registru.
 */
static void test_set_fw(const st_UNICARD_FW_DESC *fw)
{
    if (fw == NULL) return;
    g_mzarch_platform_numeric = (fw == TEST_FW_UC1) ? 800 : 1500;
    unicard_set_fw(fw);
}

/* Per-test SD root (tmpdir vytvořený v setUp, smazaný v tearDown). */
static char *s_test_sd_root = NULL;


/* Rekurzivní smazání adresáře pomocí GLib.
 * Vrací 0 při úspěchu, -1 při chybě. */
static int rmtree(const char *path)
{
    if (!path || !g_file_test(path, G_FILE_TEST_EXISTS)) {
        return 0;
    }

    if (g_file_test(path, G_FILE_TEST_IS_DIR) && !g_file_test(path, G_FILE_TEST_IS_SYMLINK)) {
        GError *err = NULL;
        GDir *d = g_dir_open(path, 0, &err);
        if (!d) {
            if (err) g_error_free(err);
            return -1;
        }
        const gchar *name;
        while ((name = g_dir_read_name(d)) != NULL) {
            char *child = g_build_filename(path, name, NULL);
            rmtree(child);
            g_free(child);
        }
        g_dir_close(d);
        return g_rmdir(path);
    }
    return g_remove(path);
}


void setUp(void)
{
    /* Vytvořit unikátní tmpdir pro tento test. */
    GError *err = NULL;
    s_test_sd_root = g_dir_make_tmp("mztest-unicard-XXXXXX", &err);
    if (!s_test_sd_root) {
        if (err) g_error_free(err);
        TEST_FAIL_MESSAGE("Nepodařilo se vytvořit tmpdir pro SD root");
        return;
    }

    /* Po debugger-fixes-3 auto-init běží jen pokud SD root NEexistuje
     * (= chrání existující uživatelská data). g_dir_make_tmp ale tmpdir
     * vytvořil = init by se přeskočil a runtime soubory by nevznikly.
     * Reservované jméno použijeme, ale samotný adresář smažeme, ať
     * unicard_set_connected uvidí "prvotní setup" stav a provede plnou
     * inicializaci. */
    g_rmdir(s_test_sd_root);

    /* Nastavit SD root + připojit unicard. unicard_set_connected má
     * early-return pokud g_unicard.connected == conn (= no-op), takže
     * pokud cfgmain default startuje CONNECTED, nedošlo by k volání
     * unicard_init_sd (= struktura SD by nevznikla, první test fail).
     *
     * Vždy nejdřív disconnect, pak connect = guarantee re-init. */
    unicard_set_sd_root_dirpath(s_test_sd_root);
    /* bez rezervy volného místa: zápis na SD nesmí záviset na zaplnění disku,
     * na kterém test běží; rezervu zkoušejí testy s injektovaným měřením */
    unicard_set_sd_min_free_mb(0);
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    /* Deterministický FW pro testy = uc3 (nezávisle na per-platform defaultu
     * prvního spuštění, který je na MZ-800 uc1). uc1-specifické testy si FW
     * přepnou samy (set_fw + restore). */
    if (TEST_FW_UC3 == NULL) {
        TEST_IGNORE_MESSAGE("firmware module uc3-0.26 is not in this build");
    }
    test_set_fw(TEST_FW_UC3);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
}


void tearDown(void)
{
    /* Odpojit unicard - zavře otevřené file/dir handly. */
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    g_mzarch_platform_numeric = MZARCH;
    /* rezerva SD a měření místa zpět na výchozí (i po selhání testu rezervy) */
    unicard_sd_set_free_fn(NULL);
    unicard_set_sd_min_free_mb(UNICARD_SD_MIN_FREE_MB_DEFAULT);

    /* Smazat tmpdir rekurzivně. */
    if (s_test_sd_root) {
        rmtree(s_test_sd_root);
        g_free(s_test_sd_root);
        s_test_sd_root = NULL;
    }
}


/* ================================================================
 * Helpery pro IORQ na unicard portech
 * ================================================================ */

/* Poslat command byte na CMD port (0x50). */
static void uc_send_cmd(uint8_t cmd)
{
    unicard_write_byte(UNICARD_PORT_CMD, cmd);
}

/* Poslat parametr na DATA port (0x51). */
static void uc_send_data(uint8_t data)
{
    unicard_write_byte(UNICARD_PORT_DATA, data);
}

/* Poslat string + terminátor (libovolný znak < 0x20). */
static void uc_send_str(const char *s)
{
    while (*s) {
        uc_send_data((uint8_t)*s++);
    }
    uc_send_data(0x0d); /* terminátor */
}

/* Přečíst byte z DATA portu. */
static uint8_t uc_recv_data(void)
{
    return unicard_read_byte(UNICARD_PORT_DATA);
}

/* Přečíst N-tý byte statusu (0..3).
 * Pošle cmdSTSR (resetuje sts pointer), pak N+1 čtení CMD portu. */
static uint8_t uc_read_status_byte(uint8_t idx)
{
    unicard_write_byte(UNICARD_PORT_CMD, cmdSTSR);
    uint8_t v = 0x00;
    for (uint8_t i = 0; i <= idx; i++) {
        v = unicard_read_byte(UNICARD_PORT_CMD);
    }
    return v;
}

/* Master status byte (1. bajt). */
static uint8_t uc_master_status(void)
{
    return uc_read_status_byte(0);
}


/* ================================================================
 * SMOKE TESTY
 * ================================================================ */

/* setUp/tearDown samy o sobě musí projít bez padání - SD root se
 * vytvoří, unicard se připojí, vznikne struktura /unicard/ s obsahem. */
void test_unicard_setup_creates_sd_structure(void)
{
    char *unimgr_dir = g_build_filename(s_test_sd_root, UNICARD_UNIMGR_DIR, NULL);
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(unimgr_dir, G_FILE_TEST_IS_DIR),
                             "Adresář /unicard musí existovat po set_connected");
    g_free(unimgr_dir);

    char *mgr_mzf = g_build_filename(s_test_sd_root, UNICARD_UNIMGR_DIR,
                                     TEST_UNICARD_MGR_MZF, NULL);
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(mgr_mzf, G_FILE_TEST_IS_REGULAR),
                             "Soubor " TEST_UNICARD_MGR_MZF_PATH " musí být zkopírován");
    g_free(mgr_mzf);
}


/* cmdRESET - master status musí být po RESET bez ERROR a bez BUSY/DOUTRQ. */
void test_unicard_smoke_cmdRESET(void)
{
    uc_send_cmd(cmdRESET);

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "Po cmdRESET nesmí být ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_BUSY,
                                    "Po cmdRESET nesmí být BUSY");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_DOUTRQ,
                                    "Po cmdRESET nesmí být DOUTRQ");
}


/* cmdREV - vrací firmware revision string ukončený 0x0d.
 * uc3 0.26 píše text na ukazatel `buf` tam, kam ukazuje po předchozím
 * příkazu (0b8374c emu_MZFREPO.c cmdREV); po příkazu s parametrem je to
 * buf_byte. Proto nejdřív CHDIR "/" (REV jako první příkaz po startu testuje
 * test_uc3_026_rev_first_after_start). */
void test_unicard_smoke_cmdREV(void)
{
    uc_send_cmd(cmdCHDIR);
    uc_send_str("/");
    uc_send_cmd(cmdREV);

    /* Status musí mít DOUTRQ a žádný ERROR. */
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "Po cmdREV nesmí být ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_DOUTRQ, sts & UNICARD_STS_DOUTRQ,
                                    "Po cmdREV musí být DOUTRQ=1");

    /* Vyčíst revision string a ověřit, že je neprázdný a končí 0x0d. */
    char buf[64];
    size_t n = 0;
    while (n < sizeof(buf) - 1) {
        uint8_t b = uc_recv_data();
        buf[n++] = (char)b;
        if (b == 0x0d) break;
    }
    buf[n] = '\0';

    TEST_ASSERT_TRUE_MESSAGE(n >= 2, "Revision string musí mít aspoň 1 znak + 0x0d");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x0d, (uint8_t)buf[n - 1],
                                    "Revision string musí končit 0x0d");

    /* Po vyčtení DOUTRQ shozeno. */
    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_DOUTRQ,
                                    "Po vyčtení DOUTRQ nesmí být DOUTRQ");
}


/* Pošle cmdGETCWD a ověří, že výstup (CWD string + 0x0d) == expected.
 * NEresetuje CWD - použitelné i pro test po cmdCHDIR. */
static void recv_cmdGETCWD_expect(const char *expected)
{
    uc_send_cmd(cmdGETCWD);

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "Po cmdGETCWD nesmí být ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_DOUTRQ, sts & UNICARD_STS_DOUTRQ,
                                    "Po cmdGETCWD musí být DOUTRQ=1");

    char buf[32];
    size_t n = 0;
    while (n < sizeof(buf) - 1) {
        uint8_t b = uc_recv_data();
        buf[n++] = (char)b;
        if (b == 0x0d) break;
    }
    buf[n] = '\0';

    TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, buf, "CWD format mismatch");
}

/* cmdGETCWD - po RESET je CWD "/" + 0x0d (uc1 i uc3 0.26: FatFs R0.13a
 * s FF_VOLUMES 1 číslo svazku nepřidává, f_getcwd). */
static void check_cmdGETCWD_expect(const char *expected)
{
    uc_send_cmd(cmdRESET);
    recv_cmdGETCWD_expect(expected);
}

void test_unicard_smoke_cmdGETCWD(void)
{
    /* uc3 0.26 (default): bez předpony "0:" (dřívější emulace ji přidávala). */
    test_set_fw(TEST_FW_UC3);
    check_cmdGETCWD_expect("/\x0d");

    /* uc1: CWD bez prefixu. Jen na MZ-800 (na jiných platformách
     * test_set_fw(UC1) je no-op a FW zůstane UC3). */
    if (TEST_HAVE_UC1) {
        test_set_fw(TEST_FW_UC1);
        check_cmdGETCWD_expect("/\x0d");
        /* Vrátit default pro další testy. */
        test_set_fw(TEST_FW_UC3);
    }
}


/* Vejde do /sub (cmdCHDIR) a ověří, že chdir neselhal.
 * Předpoklad: /sub na SD existuje. Cesta je absolutní, takže je odolná
 * vůči případnému resetu CWD při přepnutí FW (disconnect/reconnect). */
static void chdir_to_sub_ok(void)
{
    uc_send_cmd(cmdCHDIR);
    uc_send_str("/sub");
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdCHDIR /sub nesmí ERROR");
}

/* Regrese (bugreport 0010): cmdGETCWD po vstupu do podadresáře MUSÍ vrátit
 * single-slash cestu - "0:/sub" (uc3) resp. "/sub" (uc1) - shodně s reálnou
 * Unikartou. Dřív emu path-normalizér produkoval vedoucí dvojité lomítko
 * ("0://sub" / "//sub"), což se v mzdos shellu projevovalo jako "//dir"
 * ve výpisu PWD. Bug se týkal obou FW (sdílený normalizér), oba real FW
 * (přes FatFS f_getcwd) přitom vrací single slash. */
void test_unicard_cmdGETCWD_subdir_single_slash(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* Vytvořit /sub na SD (per-test tmpdir, tj. neexistuje). */
    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdMKDIR);
    uc_send_str("/sub");
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdMKDIR /sub nesmí ERROR");

    /* uc3 0.26 (default): "/sub" + CR, bez předpony "0:" (f_getcwd R0.13a,
     * FF_VOLUMES 1). chdir AŽ po set_fw (reconnect může resetovat CWD na "/"). */
    test_set_fw(TEST_FW_UC3);
    chdir_to_sub_ok();
    recv_cmdGETCWD_expect("/sub\x0d");

    /* uc1 (jen MZ-800): "/sub" + CR bez drive prefixu. */
    if (TEST_HAVE_UC1) {
        test_set_fw(TEST_FW_UC1);
        chdir_to_sub_ok();
        recv_cmdGETCWD_expect("/sub\x0d");
        /* Vrátit default pro další testy. */
        test_set_fw(TEST_FW_UC3);
    }
}


/* ================================================================
 * UNIT TESTY - parser equivalence
 * ================================================================ */

/* Parser test: cmdOPEN ("BS") na neexistující soubor. Ověřuje že
 * parser:
 *   1. načte 1 byte parametr (mode)
 *   2. načte string parametr (path) ukončený 0x0d
 *   3. dispatch do do_cmdOPEN volá unicard_file_open
 *   4. fopen selže (FR_NO_FILE) a sts_err=ERROR
 *
 * Tím nepřímo ověřujeme, že parser zvládne libovolnou kombinaci
 * B a S znaků - cmdOPEN je jediný existující dispatched příkaz s
 * mixem byte+string. */
/* cmdFDDMOUNT (cmdMOUNT) s jednotkou nad 7: příkaz skončí chybou a repozitář
 * nečeká další parametry (bez BUSY). Dřív zůstala fáze "čekám parametry"
 * a další bajt na datovém portu četl formát parametrů za jeho koncem. */
static void check_mount_invalid_unit(void)
{
    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(9);                  /* jednotka 9 - neplatná */
    uc_send_str("/nonexistent.dsk");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_BUSY,
                                    "MOUNT jednotky 9 nesmí nechat BUSY (čekání parametrů)");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "MOUNT jednotky 9 musí skončit ERROR");

    /* Další bajt na datovém portu nesmí nic rozbít a další příkaz funguje. */
    uc_send_data(0x01);
    uc_send_cmd(cmdRESET);
    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & (UNICARD_STS_BUSY | UNICARD_STS_ERROR),
                                    "cmdRESET po neplatném MOUNT musí projít");
}

/* Oprava je v každém modulu firmwaru zvlášť: uc3 (výchozí v testech) i uc1. */
void test_unicard_cmdMOUNT_invalid_unit(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    check_mount_invalid_unit();
    if (TEST_HAVE_UC1) {
        const st_UNICARD_FW_DESC *saved_fw = unicard_get_fw();
        test_set_fw(TEST_FW_UC1);
        check_mount_invalid_unit();
        test_set_fw(saved_fw);
    }
}


/* ================================================================
 * Vlastnictví mechanik FDD (plans/E24b-revize-e24.md, G2 a G4)
 * ================================================================ */

/** @brief FDC0 před testem vlastnictví (obnova v uc_fdd_end()). */
static st_FDC s_uc_saved_fdc0;
/** @brief Managed FDC před testem. */
static en_UNICARD_MANAGED_FDC s_uc_saved_managed;

/**
 * @brief Malý DSK (2 stopy, 16 x 256 B) s výplní sektorů na SD kartě.
 * @param rel Soubor relativně ke kořeni SD.
 * @param fill Bajt výplně.
 */
static void uc_write_dsk(const char *rel, uint8_t fill)
{
    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory(&h, &g_memory_driver_realloc, 1024));
    size_t desc_size = dsk_tools_compute_description_size(1);
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION *)g_malloc0(desc_size);
    desc->tracks = 2;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description(desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, fill);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, dsk_tools_create_image(&h, desc));
    g_free(desc);
    char *p = g_build_filename(s_test_sd_root, rel, NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(p, (const char *)h.spec.memspec.ptr, (gssize)h.spec.memspec.size, NULL));
    g_free(p);
    generic_driver_close(&h);
}

/**
 * @brief Hodnota INI klíče cesty mechaniky FDC0 (`[FDC] wd279x_fdd<n>_dskpath`).
 * @param drive Mechanika 0 až 3.
 * @return Text klíče (patří cfgfile), "" bez klíče.
 */
static const char *uc_ini_dskpath(unsigned drive)
{
    CFGMOD *m = cfgroot_get_module_by_name(g_cfgmain, (char *)fdc_cfg_section_name(&g_fdc[FDC0]));
    TEST_ASSERT_NOT_NULL(m);
    const char *v = cfgmodule_get_element_text_value_by_name(m, (char *)fdc_dskpath_keyname(&g_fdc[FDC0], drive));
    return v ? v : "";
}

/** @brief Má mechanika FDC0 vložený soubor s touto koncovkou cesty? */
static int uc_holds(unsigned drive, const char *suffix)
{
    const st_FDDrive *d = &g_fdc[FDC0].drive[drive];
    return d->mounted && g_str_has_suffix(d->filename, suffix);
}

/** @brief Řadič FDC0 spravovaný kartou, mechaniky 0 a 1 prázdné, obrazy card.dsk a user.dsk na SD. */
static void uc_fdd_begin(void)
{
    s_uc_saved_fdc0 = g_fdc[FDC0];
    s_uc_saved_managed = unicard_get_managed_fdc();
    unicard_set_managed_fdc(UNICARD_MANAGED_FDC_FDC0);
    g_fdc[FDC0].connected = FDC_CONNECTED;
    for (unsigned d = 0; d < 2; d++) {
        fdc_umount(&g_fdc[FDC0], d);
        fdc_cfg_set_readonly(&g_fdc[FDC0], d, 0);
        fdc_cfg_set_storage_mode(&g_fdc[FDC0], d, "direct");
        fdc_cfg_set_dskpath(&g_fdc[FDC0], d, "");
    }
    uc_write_dsk("card.dsk", 0x10);
    uc_write_dsk("user.dsk", 0xA0);
}

/** @brief Vrátí FDC0 a Managed FDC do stavu před testem. */
static void uc_fdd_end(void)
{
    unicard_set_readonly(0);
    for (unsigned d = 0; d < 2; d++) {
        fdc_umount(&g_fdc[FDC0], d);
        fdc_cfg_set_storage_mode(&g_fdc[FDC0], d, "cached");
    }
    g_fdc[FDC0] = s_uc_saved_fdc0;
    unicard_set_managed_fdc(s_uc_saved_managed);
}

/** @brief Vložení obrazu uživatelem (menu: cesta do INI). @param rel Soubor na SD. */
static void uc_user_insert(unsigned drive, const char *rel)
{
    char *p = g_build_filename(s_test_sd_root, rel, NULL);
    fdc_mount_dskfile(&g_fdc[FDC0], drive, p);
    g_free(p);
    TEST_ASSERT_TRUE(uc_holds(drive, rel));
    TEST_ASSERT_TRUE(g_str_has_suffix(uc_ini_dskpath(drive), rel));
}

/**
 * @brief Příkaz MOUNT (FDDMOUNT) karty.
 * @param unit Jednotka.
 * @param name Cesta na SD ("" = vysunout).
 * @return Hlavní bajt stavu po příkazu.
 */
static uint8_t uc_fdd_mount(uint8_t unit, const char *name)
{
    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(unit);
    uc_send_str(name);
    return uc_master_status();
}

/**
 * @brief E24b G4: firmware uc1 vkládá a vysouvá obraz stejným modelem jako
 * uc3. MOUNT nezapíše cestu karty do INI, vysunutí kartou INI nevyčistí,
 * odpojení karty vrátí mechaniku uživateli a Read-only SD drží obraz karty
 * v paměti. Quick Disk, který karta při zapnutí převzala (zavaděč), dostane
 * po odpojení zpět volbu uživatele.
 */
void test_unicard_uc1_fdd_owner(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) {
        TEST_IGNORE_MESSAGE("uc1 firmware module is not in this build");
        return;
    }
    const st_UNICARD_FW_DESC *saved_fw = unicard_get_fw();
    /* SD karta je připravená pro uc3: bez kontroly běhových souborů se uc1 připojí */
    const int saved_check = unicard_get_runtime_check_on_connect();
    unicard_set_runtime_check_on_connect(0);
    test_set_fw(TEST_FW_UC1);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    uc_fdd_begin();
    uc_user_insert(0, "user.dsk");

    uc_fdd_mount(0, "card.dsk");
    TEST_ASSERT_TRUE(uc_holds(0, "card.dsk"));
    TEST_ASSERT_TRUE_MESSAGE(g_str_has_suffix(uc_ini_dskpath(0), "user.dsk"),
                             "the card's MOUNT must not write the INI");
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_TRUE_MESSAGE(uc_holds(0, "user.dsk"), "the disconnect must give the drive back");

    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    uc_fdd_mount(0, "");
    TEST_ASSERT_FALSE(g_fdc[FDC0].drive[0].mounted);
    TEST_ASSERT_TRUE_MESSAGE(g_str_has_suffix(uc_ini_dskpath(0), "user.dsk"),
                             "the card's eject must not clear the INI");
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_TRUE(uc_holds(0, "user.dsk"));

    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    unicard_set_readonly(1);
    uc_fdd_mount(0, "card.dsk");
    TEST_ASSERT_TRUE(uc_holds(0, "card.dsk"));
    TEST_ASSERT_EQUAL_INT(FDC_STORAGE_DISCARD, (int)g_fdc[FDC0].drive[0].storage_mode);
    unicard_set_readonly(0);
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_TRUE(uc_holds(0, "user.dsk"));
    TEST_ASSERT_EQUAL_INT(FDC_STORAGE_DIRECT, (int)g_fdc[FDC0].drive[0].storage_mode);
    TEST_ASSERT_TRUE(g_str_has_suffix(uc_ini_dskpath(0), "user.dsk"));

    /* Quick Disk: zavaděč karty při zapnutí, po odpojení virtuální uživatele */
    const unsigned qd_conn = g_qdisk.connected, qd_type = g_qdisk.type;
    qdisk_close();
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_VIRTUAL;
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_EQUAL_UINT(QDISK_TYPE_UNICARD, (unsigned)g_qdisk.type);
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_EQUAL_UINT(QDISK_TYPE_VIRTUAL, (unsigned)g_qdisk.type);
    qdisk_close();
    g_qdisk.connected = qd_conn;
    g_qdisk.type = qd_type;

    uc_fdd_end();
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    test_set_fw(saved_fw);
    unicard_set_runtime_check_on_connect(saved_check);
}

/**
 * @brief E24b G2 ve firmwaru 0.26: MOUNT 0 až 3 se souborem, který chybí,
 * skončí chybou a mechaniku nechá uživateli (obraz i INI).
 */
void test_unicard_uc3_026_failed_mount_gives_back(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    uc_fdd_begin();
    uc_user_insert(1, "user.dsk");
    uint8_t sts = uc_fdd_mount(1, "/nofile.dsk");
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR);
    TEST_ASSERT_TRUE_MESSAGE(uc_holds(1, "user.dsk"), "a failed MOUNT must give the drive back");
    TEST_ASSERT_TRUE(g_str_has_suffix(uc_ini_dskpath(1), "user.dsk"));
    sts = uc_fdd_mount(1, "/card.dsk");
    TEST_ASSERT_EQUAL_HEX8(0, sts & UNICARD_STS_ERROR);
    TEST_ASSERT_TRUE(uc_holds(1, "card.dsk"));
    sts = uc_fdd_mount(1, "/nofile.dsk");
    TEST_ASSERT_TRUE_MESSAGE(uc_holds(1, "user.dsk"), "a failed MOUNT must give the card's drive back");
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_TRUE(uc_holds(1, "user.dsk"));
    TEST_ASSERT_TRUE(g_str_has_suffix(uc_ini_dskpath(1), "user.dsk"));
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    uc_fdd_end();
}


/**
 * @brief E24c D: obraz karty, který existuje, ale nejde otevřít (není platný
 * DSK), nechá mechaniku uživateli (obraz i INI). Platný obraz pak mechaniku
 * vezme a odpojení ji vrátí.
 * @param uc1 1 = firmware uc1 (FDDMOUNT, cesta bez lomítka), 0 = aktivní 0.26 (MOUNT).
 * @pre Karta připojená s firmwarem podle @p uc1.
 */
static void uc_fdd_bad_card_image(int uc1)
{
    char *bad = g_build_filename(s_test_sd_root, "bad.dsk", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(bad, "this is not a DSK image", -1, NULL));
    g_free(bad);
    uc_fdd_begin();
    uc_user_insert(1, "user.dsk");
    (void)uc_fdd_mount(1, uc1 ? "bad.dsk" : "/bad.dsk");
    TEST_ASSERT_TRUE_MESSAGE(uc_holds(1, "user.dsk"), "a card image that cannot be opened must give the drive back");
    TEST_ASSERT_TRUE(g_str_has_suffix(uc_ini_dskpath(1), "user.dsk"));
    (void)uc_fdd_mount(1, uc1 ? "card.dsk" : "/card.dsk");
    TEST_ASSERT_TRUE(uc_holds(1, "card.dsk"));
    (void)uc_fdd_mount(1, uc1 ? "bad.dsk" : "/bad.dsk");
    TEST_ASSERT_TRUE_MESSAGE(uc_holds(1, "user.dsk"), "a card image that cannot be opened must give the card's drive back");
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_TRUE(uc_holds(1, "user.dsk"));
    TEST_ASSERT_TRUE(g_str_has_suffix(uc_ini_dskpath(1), "user.dsk"));
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    uc_fdd_end();
}

/** @brief E24c D ve firmwaru 0.26 (MOUNT, poslední krok reload_unit). */
void test_unicard_uc3_026_bad_card_image_gives_back(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    uc_fdd_bad_card_image(0);
}

/** @brief E24c D ve firmwaru uc1 (FDDMOUNT, unicard_fdc_mount()). */
void test_unicard_uc1_bad_card_image_gives_back(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) {
        TEST_IGNORE_MESSAGE("uc1 firmware module is not in this build");
        return;
    }
    const st_UNICARD_FW_DESC *saved_fw = unicard_get_fw();
    /* SD karta je připravená pro uc3: bez kontroly běhových souborů se uc1 připojí */
    const int saved_check = unicard_get_runtime_check_on_connect();
    unicard_set_runtime_check_on_connect(0);
    test_set_fw(TEST_FW_UC1);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    uc_fdd_bad_card_image(1);
    test_set_fw(saved_fw);
    unicard_set_runtime_check_on_connect(saved_check);
}

void test_unicard_parser_BS_via_cmdOPEN(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);

    /* OPEN s mode=FA_READ na neexistující path. */
    uc_send_cmd(cmdOPEN);

    /* Po cmdOPEN musí být BUSY (čeká parametry). */
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_BUSY, sts & UNICARD_STS_BUSY,
                                    "Po cmdOPEN bez parametrů musí být BUSY");

    /* Pošleme byte parametr (mode = FA_READ = 0x01). */
    uc_send_data(0x01);

    /* Po jednom byte je parser dál v BUSY (čeká string). */
    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_BUSY, sts & UNICARD_STS_BUSY,
                                    "Po prvním byte cmdOPEN musí být dál BUSY (čeká S)");

    /* Pošleme path - neexistující, terminátor 0x0d. */
    uc_send_str("/nonexistent_file.txt");

    /* Po dokončení parametrů: BUSY=0, ERROR=1 (fopen selhal). */
    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_BUSY,
                                    "Po posledním parametru cmdOPEN nesmí být BUSY");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "OPEN neexistujícího souboru musí dát ERROR");
}


/* Parser test: cmdOPEN ("BS") na existující soubor manageru
 * (vytvořen unicard_init_sd v setUp, per-arch jméno). Otevření musí uspět. */
void test_unicard_parser_BS_open_existing(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01); /* FA_READ */
    uc_send_str(TEST_UNICARD_MGR_MZF_PATH);

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "OPEN existujícího souboru nesmí dát ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_READ, sts & UNICARD_STS_READ,
                                    "Po OPEN ve FA_READ módu musí být READ_FILE bit");
}


/* ================================================================
 * UNIT TESTY - Fáze 1: Read-only metadata
 * ================================================================ */

/* Helper: vyčte 4B DWORD LE z DATA portu. */
static uint32_t uc_recv_dword_le(void)
{
    uint32_t v = 0;
    v |= (uint32_t)uc_recv_data();
    v |= (uint32_t)uc_recv_data() << 8;
    v |= (uint32_t)uc_recv_data() << 16;
    v |= (uint32_t)uc_recv_data() << 24;
    return v;
}

/* Helper: vyčte 2B WORD LE. */
static uint16_t uc_recv_word_le(void)
{
    uint16_t v = 0;
    v |= (uint16_t)uc_recv_data();
    v |= (uint16_t)uc_recv_data() << 8;
    return v;
}

/* Helper: vytvoří test soubor v SD root o dané velikosti, naplněný
 * sekvencí 0..255 cyklicky. Cesta v SD root, ne emulátorová. */
static void create_test_file(const char *rel_path, size_t size)
{
    char *full = g_build_filename(s_test_sd_root, rel_path, NULL);
    FILE *f = g_fopen(full, "wb");
    TEST_ASSERT_NOT_NULL_MESSAGE(f, "Nepodařilo se vytvořit testovací soubor");
    for (size_t i = 0; i < size; i++) {
        uint8_t b = (uint8_t)(i & 0xff);
        fwrite(&b, 1, 1, f);
    }
    fclose(f);
    g_free(full);
}


/* cmdSIZE - po OPEN existujícího souboru vrátí jeho přesnou velikost. */
void test_unicard_cmdSIZE(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("test_size.bin", 1234);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01); /* FA_READ */
    uc_send_str("/test_size.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "OPEN test_size.bin nesmí dát ERROR");

    uc_send_cmd(cmdSIZE);
    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_DOUTRQ, sts & UNICARD_STS_DOUTRQ,
                                    "Po cmdSIZE musí být DOUTRQ=1");

    uint32_t size = uc_recv_dword_le();
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1234, size, "cmdSIZE musí vrátit 1234");
}


/* cmdTELL - po OPEN je TELL=0; po několika čteních se posune. */
void test_unicard_cmdTELL(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("test_tell.bin", 100);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01);
    uc_send_str("/test_tell.bin");

    /* Po OPEN: TELL = 0. */
    uc_send_cmd(cmdTELL);
    uint32_t pos = uc_recv_dword_le();
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, pos, "TELL po OPEN musí být 0");

    /* Přečíst 7 bytů přes data port (cmdINTGETC implicit), pak TELL=7. */
    for (int i = 0; i < 7; i++) (void)uc_recv_data();

    uc_send_cmd(cmdTELL);
    pos = uc_recv_dword_le();
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(7, pos, "TELL po 7 čteních musí být 7");
}


/* cmdSTAT - na existující soubor vrací FILINFO s odpovídající fsize a
 * lfname rovným basename. */
void test_unicard_cmdSTAT_file(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("stat_target.bin", 4242);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdSTAT);

    /* cmdSTAT čeká na string - po cmd musí být BUSY. */
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_BUSY, sts & UNICARD_STS_BUSY,
                                    "cmdSTAT musí čekat na string parametr");

    uc_send_str("/stat_target.bin");

    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "STAT existujícího souboru nesmí ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_DOUTRQ, sts & UNICARD_STS_DOUTRQ,
                                    "STAT musí dát DOUTRQ");

    /* Rozparsovat FILINFO výstup. */
    uint32_t fsize = uc_recv_dword_le();
    uint16_t fdate = uc_recv_word_le();
    uint16_t ftime = uc_recv_word_le();
    uint8_t fattrib = uc_recv_data();

    char fname[13];
    for (int i = 0; i < 13; i++) fname[i] = (char)uc_recv_data();

    uint8_t lfn_strlen = uc_recv_data();

    char lfname[33]; /* _MAX_LFN = 32 */
    for (int i = 0; i < 32; i++) lfname[i] = (char)uc_recv_data();
    lfname[32] = '\0';

    TEST_ASSERT_EQUAL_UINT32_MESSAGE(4242, fsize, "fsize musí být 4242");
    TEST_ASSERT_TRUE_MESSAGE(fdate != 0, "fdate musí být nenulové (mtime)");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0, fattrib & UNICARD_AM_DIR,
                                    "fattrib pro soubor nesmí mít AM_DIR");
    /* uc3 0.26 (Q2): délka jména ano, jméno do bajtů 23-54 ne - zůstane
     * obsah buf_byte (tady nuly: cesta "/stat_target.bin" k bajtu 23 nesahá). */
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", lfname,
                                     "uc3 0.26: jméno se do FILINFO nezapisuje");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("STAT_T~1.BIN", fname,
                                     "8.3 alias na offsetu 9");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(strlen("stat_target.bin"), lfn_strlen,
                                     "lfn_strlen musí odpovídat délce basename");

    /* Suppress unused warning. */
    (void)ftime;
}


/* cmdSTAT - na adresář /unicard musí mít AM_DIR atribut. */
void test_unicard_cmdSTAT_dir(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdSTAT);
    uc_send_str("/unicard");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "STAT /unicard nesmí ERROR");

    /* Skip prvních 8 bytů (fsize + fdate + ftime), čtu fattrib. */
    for (int i = 0; i < 8; i++) (void)uc_recv_data();
    uint8_t fattrib = uc_recv_data();

    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_AM_DIR, fattrib & UNICARD_AM_DIR,
                                    "STAT /unicard musí mít AM_DIR");

    /* Zbytek (zatím nedůležitý) jen vyčíst aby uvolnil DOUTRQ. */
    int remaining = (23 + _MAX_LFN) - 8 - 1;
    for (int i = 0; i < remaining; i++) (void)uc_recv_data();
}


/* cmdSTAT na neexistující path - ERROR + ff_res = FR_NO_FILE. */
void test_unicard_cmdSTAT_missing(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdSTAT);
    uc_send_str("/does_not_exist.xyz");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "STAT na neexistující path musí ERROR");

    /* 4. status byte = ff_res. */
    uint8_t ff_res = uc_read_status_byte(3);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(FR_NO_FILE, ff_res,
                                    "ff_res po STAT missing musí být FR_NO_FILE");
}


/* cmdGETFREE - vrátí 8 bytů (total + free), oba > 0, free <= total. */
void test_unicard_cmdGETFREE(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdGETFREE);

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdGETFREE nesmí ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_DOUTRQ, sts & UNICARD_STS_DOUTRQ,
                                    "cmdGETFREE musí dát DOUTRQ");

    uint32_t total = uc_recv_dword_le();
    uint32_t freev = uc_recv_dword_le();

    TEST_ASSERT_TRUE_MESSAGE(total > 0, "total_sect musí být > 0");
    TEST_ASSERT_TRUE_MESSAGE(freev > 0, "free_sect musí být > 0");
    TEST_ASSERT_TRUE_MESSAGE(freev <= total, "free_sect musí být <= total_sect");
}


/* ================================================================
 * UNIT TESTY - Fáze 2: Seek
 * ================================================================ */

/* Pomocný helper: zavře otevřený soubor (cmdCLOSE). */
static void uc_close(void)
{
    uc_send_cmd(cmdCLOSE);
}


/* Read full file content from host FS pro verifikaci. */
static size_t read_file_content(const char *rel_path, uint8_t *buf, size_t cap)
{
    char *full = g_build_filename(s_test_sd_root, rel_path, NULL);
    FILE *f = g_fopen(full, "rb");
    g_free(full);
    if (!f) return 0;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}


/* Helper: pošle cmdSEEK s daným módem a offsetem (BBBBB). */
static void uc_seek(uint8_t mode, uint32_t offset)
{
    uc_send_cmd(cmdSEEK);
    uc_send_data(mode);
    uc_send_data((uint8_t)(offset & 0xff));
    uc_send_data((uint8_t)((offset >> 8) & 0xff));
    uc_send_data((uint8_t)((offset >> 16) & 0xff));
    uc_send_data((uint8_t)((offset >> 24) & 0xff));
}

/* Helper: vrátí TELL pozici (předpokládá otevřený soubor). */
static uint32_t uc_tell(void)
{
    uc_send_cmd(cmdTELL);
    return uc_recv_dword_le();
}


/* cmdSEEK mode 0 (SET) v uc3 0.26 (Q1, 0b8374c do_cmdSEEK): f_lseek posune
 * jen ukazatel FatFs, proud klienta (TELL, čtení) zůstane. Obsah souboru
 * create_test_file() je i & 0xff. */
void test_unicard_cmdSEEK_set(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("seek_set.bin", 1000);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01);
    uc_send_str("/seek_set.bin");

    (void)uc_recv_data();
    (void)uc_recv_data();
    uc_seek(0, 100);
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "SEEK SET 100 nesmí ERROR");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(2, uc_tell(),
                                     "uc3 0.26: SEEK nemění TELL");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(2, uc_recv_data(),
                                    "uc3 0.26: čtení pokračuje za posledním přečteným bajtem");
}


/* cmdSEEK mode 1 (END) v uc3 0.26: u souboru pro zápis f_lseek za konec
 * soubor prodlouží (SIZE), proud klienta se nehne (Q1). */
void test_unicard_cmdSEEK_end(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("seek_end.bin", 500);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x03);                 /* FA_READ | FA_WRITE */
    uc_send_str("/seek_end.bin");

    /* mode 1, offset 0 → konec souboru: TELL beze změny. */
    uc_seek(1, 0);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, uc_tell(), "uc3 0.26: SEEK END nemění TELL");

    /* režim 1 počítá f_size - n; n = -100 (mod 2^32) = za konec o 100 */
    uc_seek(1, 0xFFFFFF9Cu);
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR, "SEEK za konec nesmí ERROR");
    uc_send_cmd(cmdSIZE);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(600, uc_recv_dword_le(),
                                     "uc3 0.26: f_lseek za konec souboru pro zápis ho prodlouží");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, uc_tell(), "TELL dál 0");
}


/* cmdSEEK mode 2 a 3 v uc3 0.26: od f_tell (ukazatel FatFs, ne pozice
 * klienta). Viditelné přes TRUNC, který zkracuje na ukazateli FatFs. */
void test_unicard_cmdSEEK_rel(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("seek_rel.bin", 1000);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x03);                 /* FA_READ | FA_WRITE */
    uc_send_str("/seek_rel.bin");
    /* OPEN načte první stránku: ukazatel FatFs = 1000 */

    uc_seek(3, 300);                    /* f_tell - 300 = 700 */
    uc_seek(2, 50);                     /* 750 */
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, uc_tell(), "uc3 0.26: SEEK nemění TELL");
    uc_send_cmd(cmdTRUNC);
    uc_send_cmd(cmdSIZE);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(750, uc_recv_dword_le(),
                                     "uc3 0.26: TRUNC na ukazateli FatFs po SEEK -300 a +50 od f_tell");
    uc_close();
    uint8_t buf[1100];
    TEST_ASSERT_EQUAL_size_t(750, read_file_content("seek_rel.bin", buf, sizeof(buf)));
}


/* cmdSEEK na zavřený soubor → ERROR. */
void test_unicard_cmdSEEK_no_file(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_seek(0, 100);

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "SEEK bez otevřeného souboru musí ERROR");
    /* uc3 0.26: f_lseek na nulový FIL = FR_INVALID_OBJECT, bajt 2 = 0 (kódy chyb až od 0.27) */
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_HEX8(FR_INVALID_OBJECT, uc_read_status_byte(3));
}


/* ================================================================
 * UNIT TESTY - Fáze 3: File WRITE
 * ================================================================ */

/* Write workflow: vytvořit soubor přes FA_CREATE_NEW|FA_WRITE, zapsat
 * 100 bytů přes cmdINTPUTC, zavřít, znovu otevřít READ a ověřit. */
void test_unicard_write_create_new(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);

    /* OPEN s FA_CREATE_NEW (0x04) | FA_WRITE (0x02) = 0x06 */
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x06);
    uc_send_str("/write_test.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "OPEN CREATE_NEW|WRITE nesmí ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_WRITE, sts & UNICARD_STS_WRITE,
                                    "Po OPEN ve WRITE módu musí být WRITE_FILE bit");

    /* Zapsat 100 bytů přes cmdINTPUTC (zápis na DATA portu). */
    for (int i = 0; i < 100; i++) {
        uc_send_data((uint8_t)(i & 0xff));
    }

    uc_close();

    /* Verifikace - přečíst host FS. */
    uint8_t buf[256];
    size_t n = read_file_content("write_test.bin", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(100, n,
                                     "Soubor musí mít 100 bytů");
    for (int i = 0; i < 100; i++) {
        TEST_ASSERT_EQUAL_UINT8(i & 0xff, buf[i]);
    }
}


/** @brief Injektované dostupné místo pro test rezervy (fake_free_hostfs()). */
static uint64_t s_hostfs_avail = 0;
/** @brief 1 = injektované měření místa selže. */
static int s_hostfs_fail = 0;
/** @brief Počet volání fake_free_hostfs(). */
static int s_hostfs_calls = 0;


/** @brief Injektované měření místa na disku SD (unicard_sd_set_free_fn()). */
static int fake_free_hostfs(const char *root, uint64_t *avail, uint64_t *total)
{
    TEST_ASSERT_NOT_NULL(root);
    s_hostfs_calls++;
    if (s_hostfs_fail) return -1;
    *avail = s_hostfs_avail;
    *total = (uint64_t) 8 * 1024 * 1024 * 1024;
    return 0;
}


/**
 * @brief Nastaví injektované dostupné místo a zahodí rozpočet růstu.
 *
 * Rozpočet z dřívějšího měření (UNICARD_SD_GROW_BUDGET) by jinak změnu
 * místa uprostřed testu nepoznal; skutečný disk se mezi měřeními nemění skokem.
 * @param v Dostupné bajty.
 */
static void hostfs_set_avail(uint64_t v)
{
    s_hostfs_avail = v;
    unicard_sd_budget_reset();
}


/* Rezerva místa na SD (E17) na zápisové cestě firmwaru uc1
 * (unicard_file_write): zápis, který soubor zvětší do rezervy, se zkrátí,
 * přepis uvnitř souboru projde, chyba měření = FR_DISK_ERR. */
void test_unicard_hostfs_write_reserve(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    const uint64_t mib = 1024 * 1024;
    unicard_set_sd_min_free_mb(1);
    unicard_sd_set_free_fn(fake_free_hostfs);
    s_hostfs_fail = 0;
    hostfs_set_avail(mib + 10);  /* nad rezervou zbývá 10 B */

    st_UNICARD_FILE f;
    memset(&f, 0, sizeof(f));
    char path[] = "/reserve.bin";
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE));

    uint8_t data[100];
    for (int i = 0; i < 100; i++) data[i] = (uint8_t) i;
    uint32_t wl = 0;
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, data, sizeof(data), &wl));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(10, wl, "zápis se zkrátí na místo nad rezervou");

    /* soubor už nemůže růst, ale přepis uvnitř projde */
    hostfs_set_avail(mib);
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, data, 5, &wl));
    TEST_ASSERT_EQUAL_UINT32(0, wl);
    TEST_ASSERT_EQUAL_INT(0, fseek(f.fh, 2, SEEK_SET));
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, data, 4, &wl));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(4, wl, "přepis uvnitř souboru rezervu nečerpá");

    /* chyba měření se zapnutou rezervou = chyba disku */
    TEST_ASSERT_EQUAL_INT(0, fseek(f.fh, 0, SEEK_END));
    s_hostfs_fail = 1;
    TEST_ASSERT_EQUAL_INT(FR_DISK_ERR, unicard_file_write(&f, data, 1, &wl));
    TEST_ASSERT_EQUAL_UINT32(0, wl);
    s_hostfs_fail = 0;

    unicard_file_close(&f);
    unicard_sd_set_free_fn(NULL);
    unicard_set_sd_min_free_mb(UNICARD_SD_MIN_FREE_MB_DEFAULT);

    uint8_t buf[256];
    TEST_ASSERT_EQUAL_size_t(10, read_file_content("reserve.bin", buf, sizeof(buf)));
}


/* R01: zápis z pozice za koncem souboru (mezera se počítá do růstu)
 * nesmí délku podtéct; nejvýš do nejzazšího povoleného konce. Prodloužení
 * přes unicard_file_truncate() jen v mezích rezervy. */
void test_unicard_hostfs_reserve_gap_and_truncate(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    const uint64_t mib = 1024 * 1024;
    unicard_set_sd_min_free_mb(1);
    unicard_sd_set_free_fn(fake_free_hostfs);
    s_hostfs_fail = 0;
    hostfs_set_avail(mib + 1000);

    st_UNICARD_FILE f;
    memset(&f, 0, sizeof(f));
    char path[] = "/gap.bin";
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE));
    uint8_t data[20];
    memset(data, 0x55, sizeof(data));
    uint32_t wl = 0;
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, data, 10, &wl));
    TEST_ASSERT_EQUAL_UINT32(10, wl);

    /* konec 10, pozice 100, nad rezervou 50 B: povolený konec 60 < 100 */
    hostfs_set_avail(mib + 50);
    TEST_ASSERT_EQUAL_INT(0, fseek(f.fh, 100, SEEK_SET));
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, data, sizeof(data), &wl));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, wl, "pozice za povoleným koncem: nic");
    /* nad rezervou 95 B: povolený konec 105, z pozice 100 jen 5 B */
    hostfs_set_avail(mib + 95);
    TEST_ASSERT_EQUAL_INT(0, fseek(f.fh, 100, SEEK_SET));
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, data, sizeof(data), &wl));
    TEST_ASSERT_EQUAL_UINT32(5, wl);
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_sync(&f));
    TEST_ASSERT_EQUAL_size_t(105, (size_t) unicard_file_size(&f));

    /* truncate za koncem: prodloužení o 95 B se nad 50 B nevejde */
    hostfs_set_avail(mib + 50);
    TEST_ASSERT_EQUAL_INT(0, fseek(f.fh, 200, SEEK_SET));
    TEST_ASSERT_EQUAL_INT(FR_DENIED, unicard_file_truncate(&f));
    TEST_ASSERT_EQUAL_size_t(105, (size_t) unicard_file_size(&f));
    hostfs_set_avail(mib + 95);
    TEST_ASSERT_EQUAL_INT(0, fseek(f.fh, 200, SEEK_SET));
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_truncate(&f));
    TEST_ASSERT_EQUAL_size_t(200, (size_t) unicard_file_size(&f));
    /* zkrácení jde i bez místa */
    hostfs_set_avail(0);
    TEST_ASSERT_EQUAL_INT(0, fseek(f.fh, 3, SEEK_SET));
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_truncate(&f));
    TEST_ASSERT_EQUAL_size_t(3, (size_t) unicard_file_size(&f));
    unicard_file_close(&f);
}


/* R11: zápis uc1 po bajtech měří místo jednou na rozpočet růstu
 * (UNICARD_SD_GROW_BUDGET), ne u každého bajtu, a rezervu přesto nenačne. */
void test_unicard_hostfs_reserve_budget(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    const uint64_t mib = 1024 * 1024;
    unicard_set_sd_min_free_mb(1);
    unicard_sd_set_free_fn(fake_free_hostfs);
    s_hostfs_fail = 0;
    hostfs_set_avail(mib + 100000);

    st_UNICARD_FILE f;
    memset(&f, 0, sizeof(f));
    char path[] = "/budget.bin";
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE));
    s_hostfs_calls = 0;
    uint32_t wl = 0, total = 0;
    for (int i = 0; i < 4096; i++) {
        uint8_t b = (uint8_t) i;
        TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, &b, 1, &wl));
        total += wl;
    }
    TEST_ASSERT_EQUAL_UINT32(4096, total);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_hostfs_calls, "jedno měření na rozpočet");

    /* nad rezervou jen 100 B: měření přidělí rozpočet nejvýš 100 B */
    hostfs_set_avail(mib + 100);
    s_hostfs_calls = 0;
    total = 0;
    for (int i = 0; i < 100; i++) {
        uint8_t b = (uint8_t) i;
        TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, &b, 1, &wl));
        total += wl;
    }
    TEST_ASSERT_EQUAL_UINT32(100, total);
    TEST_ASSERT_EQUAL_INT(1, s_hostfs_calls);
    /* disk je teď na rezervě (zápisy ho zaplnily): rozpočet došel, nové
     * měření nic nepřidělí */
    s_hostfs_avail = mib;
    uint8_t b = 0x77;
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, &b, 1, &wl));
    TEST_ASSERT_EQUAL_UINT32(0, wl);
    TEST_ASSERT_EQUAL_INT(2, s_hostfs_calls);
    unicard_file_close(&f);
    st_UNICARD_FILE g;
    memset(&g, 0, sizeof(g));
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_open(&g, path, FA_READ));
    TEST_ASSERT_EQUAL_UINT32(4196, unicard_file_size(&g));
    unicard_file_close(&g);
}


/* FA_WRITE samotné → open existing for write (mapping na "r+b").
 * Po fix v unicard_file_open() už nesmí vracet FR_INVALID_PARAMETER. */
void test_unicard_write_existing_FA_WRITE(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("rewrite.bin", 50); /* obsah 0..49 */

    uc_send_cmd(cmdRESET);

    /* OPEN s pouze FA_WRITE (0x02). uc3 0.26 (Q7): f_open projde, čtení
     * první stránky bez FA_READ selže (FR_DENIED) -> ERROR, soubor ale zůstane
     * otevřený a zápis do první stránky se při CLOSE uloží. */
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x02);
    uc_send_str("/rewrite.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "uc3 0.26: OPEN FA_WRITE existujícího = ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_WRITE, sts & UNICARD_STS_WRITE,
                                    "soubor zůstane otevřený pro zápis");
    TEST_ASSERT_EQUAL_HEX8(FR_DENIED, uc_read_status_byte(3));

    /* Přepsat prvních 10 bytů hodnotou 0xFF. */
    for (int i = 0; i < 10; i++) {
        uc_send_data(0xFF);
    }

    uc_close();

    /* Verifikace - prvních 10 = 0xFF, zbytek beze změny (10..49). */
    uint8_t buf[100];
    size_t n = read_file_content("rewrite.bin", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(50, n, "Soubor musí mít původní 50 bytů");
    for (int i = 0; i < 10; i++) {
        TEST_ASSERT_EQUAL_HEX8(0xFF, buf[i]);
    }
    for (int i = 10; i < 50; i++) {
        TEST_ASSERT_EQUAL_HEX8(i & 0xff, buf[i]);
    }
}


/* FA_CREATE_ALWAYS na neexistující soubor → vznikne nový s daty.
 * Regresní test pro bug: chyběl FA_CREATE_ALWAYS branch v
 * unicard_file_open(), mode 0x0A padalo do else větve "r+b" a fopen
 * selhal s "Cant open ... in mode 'r+b'" (file not exists). */
void test_unicard_write_FA_CREATE_ALWAYS_new(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);

    /* OPEN s FA_CREATE_ALWAYS (0x08) | FA_WRITE (0x02) = 0x0A. */
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x0A);
    uc_send_str("/create_always_new.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "OPEN FA_CREATE_ALWAYS na neexistující nesmí ERROR");

    for (int i = 0; i < 30; i++) {
        uc_send_data((uint8_t)(i & 0xff));
    }
    uc_close();

    uint8_t buf[100];
    size_t n = read_file_content("create_always_new.bin", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(30, n, "Soubor musí mít 30 bytů");
    for (int i = 0; i < 30; i++) {
        TEST_ASSERT_EQUAL_UINT8(i & 0xff, buf[i]);
    }
}


/* FA_CREATE_ALWAYS na existující soubor → truncate na 0 a přepsat.
 * Sémantika dle FatFS: vždy začít s prázdným obsahem. */
void test_unicard_write_FA_CREATE_ALWAYS_truncate(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("create_always_trunc.bin", 100); /* obsah 0..99 */

    uc_send_cmd(cmdRESET);

    uc_send_cmd(cmdOPEN);
    uc_send_data(0x0A); /* FA_CREATE_ALWAYS | FA_WRITE */
    uc_send_str("/create_always_trunc.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "OPEN FA_CREATE_ALWAYS na existující nesmí ERROR");

    /* Zapsat jen 5 bytů. */
    for (int i = 0; i < 5; i++) {
        uc_send_data(0xAB);
    }
    uc_close();

    /* Soubor musí mít přesně 5 bytů (= truncated, ne 100). */
    uint8_t buf[200];
    size_t n = read_file_content("create_always_trunc.bin", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(5, n,
                                     "FA_CREATE_ALWAYS musí soubor zkrátit na 5 bytů");
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT_EQUAL_HEX8(0xAB, buf[i]);
    }
}


/* FA_OPEN_ALWAYS na existující soubor → zachovat obsah, dovolit přepis
 * od začátku (= ne truncate). Regresní test pro bug: před fix mapoval
 * FA_OPEN_ALWAYS na "wb" / "w+b" (truncate), což porušovalo FatFS
 * sémantiku (open existing or create new bez truncate). */
void test_unicard_write_FA_OPEN_ALWAYS_existing_preserves(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("open_always_exist.bin", 100); /* obsah 0..99 */

    uc_send_cmd(cmdRESET);

    /* OPEN s FA_OPEN_ALWAYS (0x10) | FA_WRITE (0x02) = 0x12. */
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x12);
    uc_send_str("/open_always_exist.bin");

    /* uc3 0.26 (Q7): čtení první stránky bez FA_READ = FR_DENIED, soubor otevřený */
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "uc3 0.26: OPEN FA_OPEN_ALWAYS na existující = ERROR (FR_DENIED)");
    TEST_ASSERT_EQUAL_HEX8(FR_DENIED, uc_read_status_byte(3));

    /* Přepsat prvních 10 bytů hodnotou 0xCC. */
    for (int i = 0; i < 10; i++) {
        uc_send_data(0xCC);
    }
    uc_close();

    /* Soubor musí mít stále 100 bytů (= ne truncate); prvních 10 = 0xCC,
     * zbytek (10..99) musí být beze změny. */
    uint8_t buf[200];
    size_t n = read_file_content("open_always_exist.bin", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(100, n,
                                     "FA_OPEN_ALWAYS NESMÍ zkrátit existující soubor");
    for (int i = 0; i < 10; i++) {
        TEST_ASSERT_EQUAL_HEX8(0xCC, buf[i]);
    }
    for (int i = 10; i < 100; i++) {
        TEST_ASSERT_EQUAL_HEX8(i & 0xff, buf[i]);
    }
}


/* FA_OPEN_ALWAYS na neexistující soubor → vytvořit nový. */
void test_unicard_write_FA_OPEN_ALWAYS_creates_new(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);

    uc_send_cmd(cmdOPEN);
    uc_send_data(0x12); /* FA_OPEN_ALWAYS | FA_WRITE */
    uc_send_str("/open_always_new.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "OPEN FA_OPEN_ALWAYS na neexistující nesmí ERROR");

    for (int i = 0; i < 7; i++) {
        uc_send_data(0x55);
    }
    uc_close();

    uint8_t buf[50];
    size_t n = read_file_content("open_always_new.bin", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(7, n, "Soubor musí mít 7 bytů");
    for (int i = 0; i < 7; i++) {
        TEST_ASSERT_EQUAL_HEX8(0x55, buf[i]);
    }
}


/* cmdTRUNC - zkrátit soubor na aktuální pozici. */
void test_unicard_cmdTRUNC(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("trunc_test.bin", 100);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x02); /* FA_WRITE */
    uc_send_str("/trunc_test.bin");

    /* SEEK na 50, TRUNC. */
    uc_seek(0, 50);
    uc_send_cmd(cmdTRUNC);

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdTRUNC nesmí ERROR");

    uc_close();

    /* Soubor musí mít 50 bytů. */
    uint8_t buf[200];
    size_t n = read_file_content("trunc_test.bin", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(50, n,
                                     "Po TRUNC na pozici 50 musí mít soubor 50 B");
}


/* cmdSYNC - smoke test, nesmí padnout. */
void test_unicard_cmdSYNC(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);

    uc_send_cmd(cmdOPEN);
    uc_send_data(0x06); /* FA_CREATE_NEW | FA_WRITE */
    uc_send_str("/sync_test.bin");

    /* Zapsat 5 bytů. */
    for (int i = 0; i < 5; i++) uc_send_data((uint8_t)i);

    uc_send_cmd(cmdSYNC);
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdSYNC po zápisu nesmí ERROR");

    uc_close();
}


/* ================================================================
 * UNIT TESTY - Fáze 4: cmdMKDIR / cmdUNLINK / cmdRENAME
 * ================================================================ */

/* cmdMKDIR - vytvoření adresáře. */
void test_unicard_cmdMKDIR(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdMKDIR);
    uc_send_str("/newdir");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdMKDIR /newdir nesmí ERROR");

    /* Verifikace na host FS. */
    char *full = g_build_filename(s_test_sd_root, "newdir", NULL);
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(full, G_FILE_TEST_IS_DIR),
                             "Adresář /newdir musí existovat");
    g_free(full);
}


/* cmdMKDIR na existující path → ERROR (FR_EXIST). */
void test_unicard_cmdMKDIR_exists(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdMKDIR);
    uc_send_str("/unicard"); /* už existuje z setUp */

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "MKDIR existujícího musí ERROR");

    uint8_t ff_res = uc_read_status_byte(3);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(FR_EXIST, ff_res,
                                    "ff_res musí být FR_EXIST");
}


/* cmdUNLINK - smazání souboru. */
void test_unicard_cmdUNLINK_file(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("to_delete.bin", 50);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdUNLINK);
    uc_send_str("/to_delete.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "UNLINK existujícího nesmí ERROR");

    char *full = g_build_filename(s_test_sd_root, "to_delete.bin", NULL);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(full, G_FILE_TEST_EXISTS),
                              "Soubor po UNLINK nesmí existovat");
    g_free(full);
}


/* cmdUNLINK na neexistující → ERROR (FR_NO_FILE). */
void test_unicard_cmdUNLINK_missing(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdUNLINK);
    uc_send_str("/does_not_exist.txt");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "UNLINK na missing musí ERROR");

    uint8_t ff_res = uc_read_status_byte(3);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(FR_NO_FILE, ff_res,
                                    "ff_res musí být FR_NO_FILE");
}


/* cmdRENAME - parser SS, přejmenování souboru. */
void test_unicard_cmdRENAME(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("old_name.bin", 30);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdRENAME);

    /* První S: old_name. */
    uc_send_str("/old_name.bin");
    /* Po prvním stringu musí být dál BUSY (čeká druhý S). */
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_BUSY, sts & UNICARD_STS_BUSY,
                                    "Mezi S a S musí být dál BUSY");

    /* Druhý S: new_name. */
    uc_send_str("/new_name.bin");

    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "RENAME nesmí ERROR");

    char *old_full = g_build_filename(s_test_sd_root, "old_name.bin", NULL);
    char *new_full = g_build_filename(s_test_sd_root, "new_name.bin", NULL);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(old_full, G_FILE_TEST_EXISTS),
                              "Starý název nesmí existovat");
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(new_full, G_FILE_TEST_EXISTS),
                             "Nový název musí existovat");
    g_free(old_full);
    g_free(new_full);
}


/* ================================================================
 * UNIT TESTY - Fáze 5: cmdCHMOD / cmdUTIME
 * ================================================================ */

/* cmdCHMOD - no-op, ale musí prošlo OK na existující path. */
void test_unicard_cmdCHMOD_noop(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("chmod_target.bin", 10);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdCHMOD);
    uc_send_data(0x01);  /* attr = AM_RDO */
    uc_send_data(0x21);  /* mask = AM_RDO | AM_ARC */
    uc_send_str("/chmod_target.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdCHMOD na existující path nesmí ERROR");

    /* uc3 0.26 nad modelem FatFs: f_chmod atribut opravdu nastaví (dřívější
     * emulace ho ignorovala). STAT ho vrátí; pak se zase shodí, jinak by
     * tearDown soubor jen pro čtení na Windows nesmazal. */
    uc_send_cmd(cmdSTAT);
    uc_send_str("/chmod_target.bin");
    for (int i = 0; i < 8; i++) (void)uc_recv_data();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x01, uc_recv_data() & 0x01, "AM_RDO nastavený");
    for (int i = 0; i < 23 + _MAX_LFN - 9; i++) (void)uc_recv_data();
    uc_send_cmd(cmdCHMOD);
    uc_send_data(0x00);
    uc_send_data(0x01);
    uc_send_str("/chmod_target.bin");
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
}


/* cmdCHMOD na neexistující → ERROR FR_NO_FILE. */
void test_unicard_cmdCHMOD_missing(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdCHMOD);
    uc_send_data(0x00);
    uc_send_data(0x00);
    uc_send_str("/missing.txt");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "CHMOD na missing musí ERROR");
}


/**
 * @brief cmdUTIME s daným datem a časem a ověření přes cmdSTAT.
 *
 * @param d Den (1..31). @param m Měsíc (1..12). @param y Rok - 1980.
 * @param hh Hodina. @param mm Minuta. @param ss Sekunda (sudá, FAT má 2 s).
 */
static void utime_set_and_check(uint8_t d, uint8_t m, uint8_t y,
                                uint8_t hh, uint8_t mm, uint8_t ss)
{
    /* uc3 0.26: 6 bajtů se přijme a ignoruje, datum a čas jsou v textu
     * "d.m.r h:m:s jméno" (0b8374c do_cmdUTIME, str2datetime(buf_byte + 6)). */
    char text[64];
    snprintf(text, sizeof(text), "%u.%u.%u %u:%u:%u /utime_target.bin",
             d, m, 1980u + y, hh, mm, ss);
    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdUTIME);
    for (int i = 0; i < 6; i++) uc_send_data(0x00);
    uc_send_str(text);

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "cmdUTIME nesmí ERROR");

    uc_send_cmd(cmdSTAT);
    uc_send_str("/utime_target.bin");

    /* Skip fsize. */
    for (int i = 0; i < 4; i++) (void)uc_recv_data();
    uint16_t fdate = uc_recv_word_le();
    uint16_t ftime = uc_recv_word_le();

    /* FAT date: (year-1980)<<9 | month<<5 | day */
    uint16_t expected_date = (uint16_t)((y << 9) | (m << 5) | d);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(expected_date, fdate, "fdate musí odpovídat zadanému datu");

    /* FAT time: hour<<11 | min<<5 | sec/2 */
    uint16_t expected_time = (uint16_t)((hh << 11) | (mm << 5) | (ss / 2));
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(expected_time, ftime, "ftime musí odpovídat zadanému času");

    /* Vyčíst zbytek FILINFO aby se uvolnil DOUTRQ. */
    int remaining = (23 + _MAX_LFN) - 8;
    for (int i = 0; i < remaining; i++) (void)uc_recv_data();
}

/* cmdUTIME - nastavení známé časové značky a verifikace přes cmdSTAT.
 *
 * Letní (2020-07-15 12:30:20) i zimní (2020-01-15 12:30:20) datum: jedno
 * z nich vždy leží v jiném období letního času než den běhu testu.
 * _wutime() z msvcrt.dll (MSYS2 MINGW64) takové datum posunula o hodinu. */
void test_unicard_cmdUTIME(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("utime_target.bin", 5);

    utime_set_and_check(15, 7, 40, 12, 30, 20);  /* 2020-07-15, FAT 50EFh / 63CAh */
    utime_set_and_check(15, 1, 40, 12, 30, 20);  /* 2020-01-15 */
}


/* cmdUTIME na neexistující → ERROR. */
void test_unicard_cmdUTIME_missing(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdUTIME);
    for (int i = 0; i < 6; i++) uc_send_data(0x00);
    uc_send_str("1.1.2020 0:0:0 /missing.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
                                    "UTIME na missing musí ERROR");
}


/* Hodiny uc1: 3 bajty dotazu RTCGETD nebo RTCGETT. */
static void uc1_rtc_get(uint8_t cmd, uint8_t out[3])
{
    uc_send_cmd(cmd);
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    for (int i = 0; i < 3; i++) out[i] = uc_recv_data();
}

/* Hodiny uc1: RTCSETD nebo RTCSETT; příkaz přijme 3 bajty a skončí bez chyby. */
static void uc1_rtc_set(uint8_t cmd, uint8_t a, uint8_t b, uint8_t c)
{
    uc_send_cmd(cmd);
    uc_send_data(a);
    uc_send_data(b);
    uc_send_data(c);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, uc_master_status(), "RTCSET: hotovo, bez ERROR");
}

/* Ověří datum uc1 (d, m, rok - 1980). */
static void uc1_rtc_expect_date(uint8_t d, uint8_t m, uint8_t y)
{
    uint8_t v[3];
    uc1_rtc_get(cmdRTCGETD, v);
    TEST_ASSERT_EQUAL_UINT8(d, v[0]);
    TEST_ASSERT_EQUAL_UINT8(m, v[1]);
    TEST_ASSERT_EQUAL_UINT8(y, v[2]);
}

/* RTCSETD (60h) a RTCSETT (61h) uc1 rev. 60: nastavení platí pro další
 * RTCGETD/T, hodnoty mimo rozsah se sečtou jako ve firmwaru (hal.c
 * rtc_setdatetime), posun hodin přenese snapshot a blok verze 1 (2.0.8) se
 * načte s hodinami hostitele. */
void test_uc1_rtc_set(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) TEST_IGNORE_MESSAGE("uc1 is MZ-800 only");
    test_set_fw(TEST_FW_UC1);
    uc_send_cmd(cmdRESET);

    GByteArray *v1 = g_byte_array_new();
    TEST_FW_UC1->state_save(v1);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(1, v1->data[0], "bez nastavených hodin blok verze 1");

    uint8_t v[3];
    uc1_rtc_set(cmdRTCSETT, 12, 30, 20);
    uc1_rtc_set(cmdRTCSETD, 29, 2, 40);             /* 29. 2. 2020 */
    uc1_rtc_expect_date(29, 2, 40);
    uc1_rtc_get(cmdRTCGETT, v);
    TEST_ASSERT_EQUAL_UINT8(12, v[0]);
    TEST_ASSERT_EQUAL_UINT8(30, v[1]);
    TEST_ASSERT_TRUE_MESSAGE(v[2] >= 20 && v[2] < 40, "RTCSETD čas nemění");

    uc1_rtc_set(cmdRTCSETD, 31, 12, 43);            /* 31. 12. 2023 */
    uc1_rtc_expect_date(31, 12, 43);
    uc1_rtc_set(cmdRTCSETD, 1, 1, 0);               /* 1. 1. 1980 */
    uc1_rtc_expect_date(1, 1, 0);
    uc1_rtc_set(cmdRTCSETD, 31, 2, 41);             /* 31. 2. 2021 -> 3. 3. */
    uc1_rtc_expect_date(3, 3, 41);
    uc1_rtc_set(cmdRTCSETD, 31, 2, 40);             /* 31. 2. 2020 -> 2. 3. */
    uc1_rtc_expect_date(2, 3, 40);
    uc1_rtc_set(cmdRTCSETD, 5, 0, 40);              /* měsíc 0: beze změny */
    uc1_rtc_expect_date(2, 3, 40);
    uc1_rtc_set(cmdRTCSETD, 31, 12, 41);
    uc1_rtc_set(cmdRTCSETT, 25, 10, 0);             /* 25 h -> další den 1:10 */
    uc1_rtc_expect_date(1, 1, 42);
    uc1_rtc_get(cmdRTCGETT, v);
    TEST_ASSERT_EQUAL_UINT8(1, v[0]);
    TEST_ASSERT_EQUAL_UINT8(10, v[1]);

    /* Snapshot: blok verze 2 nese posun; verze 1 = hodiny hostitele. */
    GByteArray *v2 = g_byte_array_new();
    TEST_FW_UC1->state_save(v2);
    TEST_ASSERT_EQUAL_HEX8(2, v2->data[0]);
    uc1_rtc_set(cmdRTCSETD, 9, 9, 9);
    TEST_ASSERT_EQUAL_INT(0, TEST_FW_UC1->state_load(v2->data, v2->len));
    uc1_rtc_expect_date(1, 1, 42);
    TEST_ASSERT_EQUAL_INT(0, TEST_FW_UC1->state_load(v1->data, v1->len));
    uc1_rtc_get(cmdRTCGETD, v);
    TEST_ASSERT_TRUE_MESSAGE(v[2] >= 46, "blok verze 1: rok hostitele");
    g_byte_array_set_size(v2, 0);
    TEST_FW_UC1->state_save(v2);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(1, v2->data[0], "posun po bloku verze 1 je 0");

    g_byte_array_unref(v1);
    g_byte_array_unref(v2);
    test_set_fw(TEST_FW_UC3);
}

/* CHDIR uc1 na soubor skončí s ERROR a pracovní adresář nezmění (f_chdir:
 * FR_NO_PATH); dřívější emulace soubor přijala. */
void test_uc1_chdir_to_file(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) TEST_IGNORE_MESSAGE("uc1 is MZ-800 only");
    create_test_file("NOTDIR.BIN", 10);
    char *dir = g_build_filename(s_test_sd_root, "sub", NULL);
    g_mkdir_with_parents(dir, 0775);
    g_free(dir);

    test_set_fw(TEST_FW_UC1);
    uc_send_cmd(cmdRESET);
    chdir_to_sub_ok();
    uc_send_cmd(cmdCHDIR);
    uc_send_str("/NOTDIR.BIN");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, uc_master_status() & UNICARD_STS_ERROR,
                                    "CHDIR na soubor musí ERROR");
    recv_cmdGETCWD_expect("/sub\x0d");
    uc_send_cmd(cmdCHDIR);
    uc_send_str("/");
    test_set_fw(TEST_FW_UC3);
}


/* ================================================================
 * UNIT TESTY - Fáze 6: cmdREADDIR (binární FILINFO output)
 * ================================================================ */

/* Helper: vyčte kompletní FILINFO (23+_MAX_LFN bytů) z DATA portu
 * a uloží lfname do out_name. Vrátí 1 pokud načteno, 0 pokud konec. */
static int uc_read_dir_filinfo(uint32_t *fsize, uint8_t *fattrib, char *out_name, size_t out_cap)
{
    /* Pokud máme READDIR_DATA bit, máme co číst. */
    uint8_t sts = uc_master_status();
    if (!(sts & UNICARD_STS_READDIR)) {
        return 0;
    }

    *fsize = uc_recv_dword_le();
    (void)uc_recv_word_le(); /* fdate */
    (void)uc_recv_word_le(); /* ftime */
    *fattrib = uc_recv_data();

    /* fname[13] = S (8.3 short), offset 9 */
    char sbuf[13];
    for (int i = 0; i < 13; i++) sbuf[i] = (char)uc_recv_data();
    sbuf[12] = '\0';

    uint8_t lfn_strlen = uc_recv_data();

    /* lfname[_MAX_LFN] = L (LFN), offset 23 */
    char buf[_MAX_LFN];
    for (int i = 0; i < _MAX_LFN; i++) buf[i] = (char)uc_recv_data();

    /* uc3 0.26 (Q2): pole L firmware nezapisuje (zbytek bufferu), jméno
     * nese jen S (8.3 alias; u čistých jmen 8.3 velkými písmeny prázdné). */
    (void)lfn_strlen;
    if (out_name && out_cap > 0) {
        const char *src = sbuf;
        size_t copy = strlen(src);
        if (copy > out_cap - 1) copy = out_cap - 1;
        memcpy(out_name, src, copy);
        out_name[copy] = '\0';
    }
    return 1;
}


/* cmdREADDIR - vyčte všechny položky /unicard/, ověří přítomnost
 * známých souborů (mzfloader.mzq, manager MZF, mzfloader.cfg). */
void test_unicard_cmdREADDIR(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdREADDIR);
    uc_send_str("/" UNICARD_UNIMGR_DIR);

    int found_mgr = 0, found_mzq = 0, found_cfg = 0;

    /* Vyčíst všechny položky, dokud READDIR_DATA bit zhasne. */
    for (int iter = 0; iter < 100; iter++) {
        uint32_t fsize;
        uint8_t fattrib;
        char name[40];
        if (!uc_read_dir_filinfo(&fsize, &fattrib, name, sizeof(name))) break;

        /* uc3 0.26: jméno jen jako alias 8.3 (pole S); "mzfloader.*" má
         * 9 znaků před tečkou, tedy LFN a alias MZFLOA~n. */
        if (g_ascii_strcasecmp(name, TEST_UNICARD_MGR_MZF) == 0) found_mgr = 1;
        else if (g_str_has_prefix(name, "MZFLOA~") && g_str_has_suffix(name, ".MZQ")) found_mzq = 1;
        else if (g_str_has_prefix(name, "MZFLOA~") && g_str_has_suffix(name, ".CFG")) found_cfg = 1;
    }

    TEST_ASSERT_TRUE_MESSAGE(found_mgr, "READDIR musí najít " TEST_UNICARD_MGR_MZF);
    TEST_ASSERT_TRUE_MESSAGE(found_mzq, "READDIR musí najít " UNICARD_UNIMGR_MZFLOADER_MZQ);
    TEST_ASSERT_TRUE_MESSAGE(found_cfg, "READDIR musí najít " UNICARD_UNIMGR_MZFLOADER_CFG);
}


/* cmdREADDIR rozliší soubor od adresáře přes AM_DIR atribut. */
void test_unicard_cmdREADDIR_dir_attribute(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* Vytvořit subdir + soubor v root. */
    char *subdir_full = g_build_filename(s_test_sd_root, "subdir1", NULL);
    g_mkdir(subdir_full, 0755);
    g_free(subdir_full);
    create_test_file("file1.bin", 7);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdREADDIR);
    uc_send_str("/");

    int subdir_is_dir = -1, file_is_dir = -1;

    for (int iter = 0; iter < 50; iter++) {
        uint32_t fsize;
        uint8_t fattrib;
        char name[40];
        if (!uc_read_dir_filinfo(&fsize, &fattrib, name, sizeof(name))) break;

        /* Case-insensitive: bez LFN fallback na S (8.3), v uc3 uppercase. */
        if (g_ascii_strcasecmp(name, "subdir1") == 0) subdir_is_dir = (fattrib & UNICARD_AM_DIR) ? 1 : 0;
        else if (g_ascii_strcasecmp(name, "file1.bin") == 0) file_is_dir = (fattrib & UNICARD_AM_DIR) ? 1 : 0;
    }

    TEST_ASSERT_EQUAL_INT_MESSAGE(1, subdir_is_dir,
                                  "subdir1 musí mít AM_DIR=1");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, file_is_dir,
                                  "file1.bin musí mít AM_DIR=0");
}


/* ================================================================
 * UNIT TESTY - SD jail (directory traversal protection)
 *
 * Pokrývá nový helper unicard_jail_resolve() a unicard_jail_resolve_with_naked().
 * Cílem je ověřit, že emu-supplied cesty nemůžou opustit SD root - ".." segmenty,
 * absolutní cesty mimo SD root a Windows-style "..\\" sekvence se musí
 * detekovat a operace dostane NULL/FR_NO_PATH.
 *
 * Pre-podmínka: work_dir je "/" (= po cmdRESET). Naked path == relativní
 * k SD root, plný path se sestaví join se s_test_sd_root.
 * ================================================================ */

/* Helper: ověří že 'full' je under SD_root (= začíná SD_rootem) a
 * obsahuje očekávaný basename (post-normalizace).
 *
 * Pozn.: separátor v plné cestě je platform-dependent (na Windows mix
 * "/" a "\\" podle glib build), proto kontrolujeme jen že basename
 * komponenta se v cestě objevuje. */
static void assert_full_under_sd_root(const char *full, const char *expected_basename,
                                      const char *msg)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(full, msg);
    /* Plný path musí začínat SD_root prefixem - to je security invariant. */
    TEST_ASSERT_TRUE_MESSAGE(g_str_has_prefix(full, s_test_sd_root),
                             "Plný path musí být uvnitř SD_root prefix");
    /* A obsahovat očekávaný basename (po normalizaci). */
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(full, expected_basename), msg);
}


/* Bezpečné cesty uvnitř SD root - jail musí vrátit non-NULL plný path
 * začínající SD_root prefixem.
 *
 * Naked path má vždy single-slash tvar ("/foo", "/subdir/foo.mzf"),
 * shodný s tím, co vrací reálná Unikarta (uc1 i uc3 přes FatFS f_getcwd).
 * Dřívější quirk s vedoucím dvojitým lomítkem ("/foo" -> "//foo") byl
 * příčinou bugu v cmdGETCWD (mzdos PWD zobrazoval "//dir") a je opraven
 * v unicard_normalize_emu_path. */
void test_unicard_jail_basic_paths(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* Po cmdRESET je work_dir = "/", tj. všechny relativní cesty
     * se rootují do SD root. */
    uc_send_cmd(cmdRESET);

    /* Case A: prázdná cesta - resolve na SD root. */
    char *naked = NULL;
    char *full = unicard_jail_resolve_with_naked("", &naked);
    TEST_ASSERT_NOT_NULL_MESSAGE(full, "Prázdná cesta musí být platná (SD root)");
    TEST_ASSERT_NOT_NULL(naked);
    /* Root naked musí být přesně single-slash "/". */
    TEST_ASSERT_EQUAL_STRING_MESSAGE("/", naked,
                                     "Naked pro \"\" (SD root) musí být \"/\"");
    /* Plný path = SD_root (suffix s_test_sd_root sám sebe = true). */
    TEST_ASSERT_TRUE_MESSAGE(g_str_has_prefix(full, s_test_sd_root),
                             "Plný path \"\" musí být SD_root");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);

    /* Case B: leading slash - SD-rooted path. Naked musí být single-slash. */
    naked = NULL;
    full = unicard_jail_resolve_with_naked("/foo", &naked);
    TEST_ASSERT_NOT_NULL_MESSAGE(naked, "Naked pro /foo nesmí být NULL");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("/foo", naked,
                                     "Naked pro /foo musí být single-slash \"/foo\"");
    assert_full_under_sd_root(full, "foo", "Plný path /foo musí být SD_root/.../foo");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);

    /* Case C: relativní subdir s souborem. Naked musí být single-slash. */
    naked = NULL;
    full = unicard_jail_resolve_with_naked("subdir/foo.mzf", &naked);
    TEST_ASSERT_NOT_NULL_MESSAGE(naked, "Naked pro subdir/foo.mzf nesmí být NULL");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("/subdir/foo.mzf", naked,
                                     "Naked pro subdir/foo.mzf musí být \"/subdir/foo.mzf\"");
    assert_full_under_sd_root(full, "foo.mzf",
                              "Plný path musí obsahovat foo.mzf");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(full, "subdir"),
                                 "Plný path musí obsahovat subdir komponentu");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);

    /* Case D: tečka jako CWD. */
    naked = NULL;
    full = unicard_jail_resolve_with_naked(".", &naked);
    TEST_ASSERT_NOT_NULL_MESSAGE(full, "Cesta \".\" musí být platná (SD root)");
    TEST_ASSERT_TRUE_MESSAGE(g_str_has_prefix(full, s_test_sd_root),
                             "Plný path \".\" musí být SD_root");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);
}


/* Pokusy o escape ze SD root - jail MUSÍ vrátit NULL. */
void test_unicard_jail_escape_blocked(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET); /* work_dir = "/" */

    /* Pokud work_dir == "/" (= žádné absorpční úrovně), JEDEN ".."
     * segment už je escape. */

    const char *escape_paths[] = {
        "../etc/passwd",
        "../../foo",
        "subdir/../../bar",
        "subdir/../../../baz",
        "/..",
        "/../foo",
        NULL
    };

    for (int i = 0; escape_paths[i]; i++) {
        char *naked = NULL;
        char *full = unicard_jail_resolve_with_naked(escape_paths[i], &naked);
        char msg[128];
        g_snprintf(msg, sizeof(msg),
                   "Escape path '%s' musí vrátit NULL (= jail blokuje)",
                   escape_paths[i]);
        TEST_ASSERT_NULL_MESSAGE(full, msg);
        TEST_ASSERT_NULL_MESSAGE(naked,
                                 "Naked out param musí být NULL při escape");
    }
}


/* Bezpečné použití "." a ".." které NEvedou ven ze SD root. */
void test_unicard_jail_dot_segments(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);

    /* "subdir/./foo" -> SD_root/subdir/foo (".\" je no-op) */
    char *naked = NULL;
    char *full = unicard_jail_resolve_with_naked("subdir/./foo", &naked);
    assert_full_under_sd_root(full, "subdir",
                              "subdir/./foo musí projít (subdir komponenta)");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(full, "foo"),
                                 "subdir/./foo: foo komponenta musí být přítomna");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);

    /* "subdir/sub2/../foo" -> SD_root/subdir/foo (".." popne sub2) */
    naked = NULL;
    full = unicard_jail_resolve_with_naked("subdir/sub2/../foo", &naked);
    assert_full_under_sd_root(full, "subdir",
                              "subdir/sub2/../foo: subdir komponenta musí zůstat");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(full, "foo"),
                                 "subdir/sub2/../foo: foo komponenta musí být finální");
    /* Pozitivní: výsledek NESMÍ obsahovat "sub2" (= správně popnuto). */
    TEST_ASSERT_NULL_MESSAGE(strstr(full, "sub2"),
                             "Po normalizaci nesmí v plné cestě zůstat sub2");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);

    /* "./foo" -> SD_root/foo */
    naked = NULL;
    full = unicard_jail_resolve_with_naked("./foo", &naked);
    assert_full_under_sd_root(full, "foo", "./foo musí projít");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);
}


/* Windows backslash traversal: "..\\foo" se musí brát jako "../foo"
 * (= escape) - jinak by Windows guest mohl obejít jail. */
void test_unicard_jail_backslash_traversal(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    uc_send_cmd(cmdRESET);

    /* Single "..\\foo" - escape ze SD root. */
    char *full = unicard_jail_resolve("..\\foo");
    TEST_ASSERT_NULL_MESSAGE(full,
        "Backslash \"..\\\\foo\" musí být detekován jako escape");

    /* Compound backslash traversal. */
    full = unicard_jail_resolve("subdir\\..\\..\\bar");
    TEST_ASSERT_NULL_MESSAGE(full,
        "subdir\\\\..\\\\..\\\\bar musí být detekován jako escape");

    /* Mixed slash + backslash escape. */
    full = unicard_jail_resolve("subdir/..\\..\\bar");
    TEST_ASSERT_NULL_MESSAGE(full,
        "Mixed slash/backslash traversal musí být escape");

    /* Pozitivní: jeden backslash subdir bez "..\\" musí projít.
     * Implementace přepíše backslash -> forward slash ještě před
     * normalizací, takže naked výsledek je /subdir/foo. */
    char *naked = NULL;
    full = unicard_jail_resolve_with_naked("subdir\\foo", &naked);
    assert_full_under_sd_root(full, "subdir",
        "subdir\\\\foo (bez escape) musí projít po normalizaci backslash");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(full, "foo"),
        "Backslash-separated cesta musí dát plný path s 'foo' suffixem");
    baseui_tools_mem_free(full);
    baseui_tools_mem_free(naked);
}


/* SD jail integration test: cmdSTAT s escape path nesmí dosáhnout
 * souboru, který fyzicky existuje VEN ze SD root.
 *
 * Postup:
 *   1. Vytvořit reálný soubor v parent dir SD root (= simulace "host"
 *      souboru, který by emu mohl chtít vidět)
 *   2. Poslat cmdSTAT s relativním "../escaped.txt"
 *   3. Status musí mít ERROR=1, ff_res = FR_NO_FILE (jail escape)
 *   4. Soubor po testu uklidit
 */
void test_unicard_jail_via_cmdSTAT(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* Vytvořit soubor "host_secret.txt" v parent dir SD root. */
    char *parent_dir = g_path_get_dirname(s_test_sd_root);
    char *secret_path = g_build_filename(parent_dir, "host_secret.txt", NULL);
    FILE *f = g_fopen(secret_path, "wb");
    TEST_ASSERT_NOT_NULL_MESSAGE(f, "Test setup: musí jít vytvořit parent file");
    fputs("HOSTONLY", f);
    fclose(f);

    /* Verify že soubor opravdu existuje (= sanity check setupu). */
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(secret_path, G_FILE_TEST_IS_REGULAR),
                             "Sanity: secret soubor musí existovat na hostu");

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdSTAT);
    uc_send_str("/../host_secret.txt"); /* escape attempt */

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR,
        "cmdSTAT s escape path MUSÍ vrátit ERROR (jail blokuje)");

    /* Žádné DOUTRQ - klient nesmí dostat žádná data o tom souboru. */
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_DOUTRQ,
        "Při jail escape NESMÍ být DOUTRQ (=žádný FILINFO output)");

    /* ff_res = FR_NO_FILE (unicard_stat vrací FR_NO_FILE při jail escape). */
    uint8_t ff_res = uc_read_status_byte(3);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(FR_NO_FILE, ff_res,
        "ff_res po jail escape musí být FR_NO_FILE (ne OK + info)");

    /* Cleanup: smazat secret soubor. */
    g_remove(secret_path);
    g_free(secret_path);
    g_free(parent_dir);
}


/* ================================================================
 * UNIT TESTY - R/O režim emulované SD karty
 *
 * unicard_set_readonly(1) blokuje modifikační operace přes gate
 * v unicard_file_open (write/create flagy), unicard_file_write,
 * unicard_file_truncate, unicard_mkdir, unicard_unlink,
 * unicard_rename, unicard_utime. Read-only operace (FA_READ,
 * dir_open, stat) projdou.
 *
 * Helper teardown_readonly() obnoví R/O na 0 po každém testu, aby
 * nezasahoval do následujících tests (= žije v g_unicard.readonly
 * mezi setUp/tearDown).
 * ================================================================ */

/* Pomocný helper: vrátí R/O režim do default (off) po testu, aby
 * nezasahoval do dalších tests (g_unicard.readonly je persistentní
 * přes connect/disconnect). */
static void teardown_readonly(void)
{
    unicard_set_readonly(0);
}


/* R/O default po unicard_init() je 0 (= R/W). */
void test_unicard_readonly_default_off(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* setUp volá unicard_set_connected(CONNECTED) což interně volá
     * unicard_init - po něm musí být readonly=0. */
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, unicard_test_readonly(),
        "Default readonly po unicard_init musí být 0 (R/W)");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_unicard.readonly,
        "g_unicard.readonly musí default 0");
}


/* R/O blokuje unicard_file_open s create/write flagy.
 * FR_WRITE_PROTECTED + soubor nesmí vzniknout na hostu. */
void test_unicard_readonly_blocks_write(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    unicard_set_readonly(1);

    /* Try file_open s FA_CREATE_NEW | FA_WRITE - musí selhat. */
    st_UNICARD_FILE file;
    unicard_file_init(&file);
    FRESULT r = unicard_file_open(&file, "/ro_blocked.bin",
                                  FA_CREATE_NEW | FA_WRITE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "file_open s CREATE_NEW|WRITE v R/O musí dát FR_WRITE_PROTECTED");

    /* Soubor NESMÍ vzniknout na host FS. */
    char *full = g_build_filename(s_test_sd_root, "ro_blocked.bin", NULL);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(full, G_FILE_TEST_EXISTS),
        "V R/O režimu nesmí vzniknout nový soubor");
    g_free(full);

    /* I FA_OPEN_ALWAYS (může vytvořit) musí být blokované. */
    r = unicard_file_open(&file, "/ro_blocked2.bin",
                          FA_OPEN_ALWAYS | FA_WRITE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "FA_OPEN_ALWAYS|FA_WRITE v R/O musí dát FR_WRITE_PROTECTED");

    /* FA_CREATE_ALWAYS taky. */
    r = unicard_file_open(&file, "/ro_blocked3.bin",
                          FA_CREATE_ALWAYS | FA_WRITE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "FA_CREATE_ALWAYS v R/O musí dát FR_WRITE_PROTECTED");

    teardown_readonly();
}


/* R/O blokuje unicard_mkdir. */
void test_unicard_readonly_blocks_mkdir(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    unicard_set_readonly(1);

    FRESULT r = unicard_mkdir("/ro_newdir");
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "mkdir v R/O režimu musí dát FR_WRITE_PROTECTED");

    /* Adresář nevznikl. */
    char *full = g_build_filename(s_test_sd_root, "ro_newdir", NULL);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(full, G_FILE_TEST_IS_DIR),
        "V R/O režimu nesmí vzniknout adresář");
    g_free(full);

    teardown_readonly();
}


/* R/O blokuje unicard_unlink. */
void test_unicard_readonly_blocks_unlink(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* Vytvořit soubor v R/W režimu. */
    create_test_file("ro_protected.bin", 25);

    unicard_set_readonly(1);

    FRESULT r = unicard_unlink("/ro_protected.bin");
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "unlink v R/O režimu musí dát FR_WRITE_PROTECTED");

    /* Soubor stále existuje. */
    char *full = g_build_filename(s_test_sd_root, "ro_protected.bin", NULL);
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(full, G_FILE_TEST_IS_REGULAR),
        "Soubor po blokovaném unlinku musí stále existovat");
    g_free(full);

    teardown_readonly();
}


/* R/O blokuje unicard_rename. */
void test_unicard_readonly_blocks_rename(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("ro_rename_src.bin", 10);

    unicard_set_readonly(1);

    FRESULT r = unicard_rename("/ro_rename_src.bin", "/ro_rename_dst.bin");
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "rename v R/O režimu musí dát FR_WRITE_PROTECTED");

    /* Zdroj musí existovat, cíl ne. */
    char *src = g_build_filename(s_test_sd_root, "ro_rename_src.bin", NULL);
    char *dst = g_build_filename(s_test_sd_root, "ro_rename_dst.bin", NULL);
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(src, G_FILE_TEST_EXISTS),
        "Zdroj rename musí stále existovat");
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(dst, G_FILE_TEST_EXISTS),
        "Cíl rename nesmí existovat");
    g_free(src);
    g_free(dst);

    teardown_readonly();
}


/* R/O blokuje unicard_file_truncate.
 *
 * Postup: nejdřív v R/W otevřít soubor s FA_WRITE, pak zapnout R/O,
 * pokus truncate musí selhat s FR_WRITE_PROTECTED. (Stejně tak by
 * měl selhat samotný file_write na již otevřeném souboru.) */
void test_unicard_readonly_blocks_truncate(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("ro_trunc_target.bin", 100);

    st_UNICARD_FILE file;
    unicard_file_init(&file);
    FRESULT r = unicard_file_open(&file, "/ro_trunc_target.bin", FA_WRITE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_OK, r, "Open v R/W režimu musí projít");

    /* Zapnout R/O AFTER open. */
    unicard_set_readonly(1);

    r = unicard_file_truncate(&file);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "truncate v R/O režimu musí dát FR_WRITE_PROTECTED");

    /* Pojistka: write na existing otevřený soubor je taky blokovaný. */
    uint8_t data[5] = {1, 2, 3, 4, 5};
    uint32_t written = 0;
    r = unicard_file_write(&file, data, sizeof(data), &written);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED, r,
        "file_write v R/O režimu musí dát FR_WRITE_PROTECTED");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, written,
        "Žádné byty nesmí být zapsané");

    /* Cleanup: zavřít file, vypnout R/O, ověřit že soubor má původní velikost. */
    unicard_file_close(&file);

    char *full = g_build_filename(s_test_sd_root, "ro_trunc_target.bin", NULL);
    GStatBuf st;
    g_stat(full, &st);
    TEST_ASSERT_EQUAL_INT_MESSAGE(100, st.st_size,
        "Velikost souboru po blokovaném truncate musí zůstat 100 B");
    g_free(full);

    teardown_readonly();
}


/* R/O persistuje napříč session - opakované toggling se chová
 * konzistentně (= flag se mění, gate stále drží).
 *
 * Pozn.: g_warning vystavený přes unicard_warn_readonly_blocked se
 * z testu deterministicky nezachycuje (nemáme log capture v Unity),
 * proto kontrolujeme jen state machine: gate musí blokovat při R/O=1
 * a propouštět při R/O=0, opakovaně.
 */
void test_unicard_readonly_persists_session(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* Sekvence: R/W -> blokující operace projde, R/O -> blokuje,
     * R/W -> propouští, R/O -> blokuje znovu. */

    /* Krok 1: R/W, mkdir musí projít. */
    unicard_set_readonly(0);
    TEST_ASSERT_EQUAL_INT(FR_OK, unicard_mkdir("/persist_dir_a"));

    /* Krok 2: R/O on, mkdir blokovaný. */
    unicard_set_readonly(1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED,
        unicard_mkdir("/persist_dir_b"),
        "Po zapnutí R/O musí být mkdir blokovaný");

    /* Druhý write attempt - stále blokovaný (counter potlačí warning,
     * ale gate samotný drží). */
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED,
        unicard_mkdir("/persist_dir_c"),
        "Druhý write v R/O sessions stále blokovaný (gate trvá)");

    /* Soubor /persist_dir_b ani /persist_dir_c NESMÍ existovat. */
    char *b = g_build_filename(s_test_sd_root, "persist_dir_b", NULL);
    char *c = g_build_filename(s_test_sd_root, "persist_dir_c", NULL);
    TEST_ASSERT_FALSE(g_file_test(b, G_FILE_TEST_EXISTS));
    TEST_ASSERT_FALSE(g_file_test(c, G_FILE_TEST_EXISTS));
    g_free(b);
    g_free(c);

    /* Krok 3: R/O off, mkdir znovu projde. */
    unicard_set_readonly(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_OK,
        unicard_mkdir("/persist_dir_d"),
        "Po vypnutí R/O musí mkdir znovu projít");

    /* Krok 4: R/O znovu on - znovu blokuje. */
    unicard_set_readonly(1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_WRITE_PROTECTED,
        unicard_mkdir("/persist_dir_e"),
        "Opakované R/O on musí znovu blokovat");

    teardown_readonly();
}


/* R/O režim NESMÍ blokovat read operace. Ověřuje že file_open
 * FA_READ, file_read, dir_open, dir_read_filelist a stat projdou
 * i při readonly=1. */
void test_unicard_readonly_allows_read(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    /* V R/W režimu vytvořit test soubor s daty 0..49. */
    create_test_file("ro_readable.bin", 50);

    /* Zapnout R/O - od teď žádné writes. */
    unicard_set_readonly(1);

    /* 1) file_open s FA_READ na existing musí projít. */
    st_UNICARD_FILE file;
    unicard_file_init(&file);
    FRESULT r = unicard_file_open(&file, "/ro_readable.bin", FA_READ);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_OK, r,
        "FA_READ open existing v R/O režimu MUSÍ projít");

    /* 2) file_read musí přečíst data. */
    uint8_t buf[64];
    uint32_t read_len = 0;
    r = unicard_file_read(&file, buf, 50, &read_len);
    TEST_ASSERT_EQUAL_INT_MESSAGE(FR_OK, r,
        "file_read v R/O režimu musí projít");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(50, read_len,
        "Musí přečíst všech 50 bajtů");
    for (int i = 0; i < 50; i++) {
        TEST_ASSERT_EQUAL_UINT8_MESSAGE((uint8_t)i, buf[i],
            "Obsah souboru musí být beze změny");
    }
    unicard_file_close(&file);

    /* 3) Výpis adresáře (cmdFILELIST přes port) musí projít. Výpis je
     * v modulu firmwaru, proto přes port, ne přímým voláním. */
    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdFILELIST);
    uc_send_str("/");
    uint8_t lst_sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, lst_sts & UNICARD_STS_ERROR,
        "cmdFILELIST v R/O režimu NESMÍ ERROR");
    TEST_ASSERT_TRUE_MESSAGE((lst_sts & UNICARD_STS_READDIR) != 0,
        "cmdFILELIST v R/O režimu musí otevřít výpis (READDIR bit)");
    uc_send_cmd(cmdCLOSE);

    /* 4) cmdSTAT na existing musí dát OK + DOUTRQ. */
    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdSTAT);
    uc_send_str("/ro_readable.bin");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
        "cmdSTAT existing v R/O režimu NESMÍ ERROR");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(UNICARD_STS_DOUTRQ, sts & UNICARD_STS_DOUTRQ,
        "cmdSTAT v R/O režimu musí dát DOUTRQ (info available)");

    /* Vyčíst FILINFO output aby se uvolnil DOUTRQ pro další testy. */
    int total_bytes = 23 + _MAX_LFN;
    for (int i = 0; i < total_bytes; i++) (void)uc_recv_data();

    teardown_readonly();
}


/* ================================================================
 * FatFS 8.3 SFN alias generátor (unicard_sfn) - čisté unit testy
 *
 * Očekávané hodnoty odvozeny ze zdroje FW Unicard (FatFS R0.13a,
 * create_name + gen_numname + get_fileinfo). Pole offset 9 = FatFS
 * FILINFO.altname.
 * ================================================================ */

/* Pomocník: vygeneruj alias pro jediné jméno (fresh kontext, daný styl). */
static void sfn_make_s(const char *name, en_UNICARD_SFN_STYLE style, char out[13])
{
    st_UNICARD_SFN_CTX ctx;
    unicard_sfn_ctx_init(&ctx);
    unicard_sfn_make(name, style, &ctx, out, NULL);
    unicard_sfn_ctx_clear(&ctx);
}

/* Pomocník: vrať has_lfn (jméno potřebuje LFN entry). Nezávisí na stylu. */
static gboolean sfn_has_lfn(const char *name)
{
    char out[13];
    gboolean hl = FALSE;
    st_UNICARD_SFN_CTX ctx;
    unicard_sfn_ctx_init(&ctx);
    unicard_sfn_make(name, UNICARD_SFN_STYLE_R009, &ctx, out, &hl);
    unicard_sfn_ctx_clear(&ctx);
    return hl;
}

/* UC3 styl (Unicard3, FatFS R0.13a). */
static void sfn_single(const char *name, char out[13])
{
    sfn_make_s(name, UNICARD_SFN_STYLE_R013A_FILLED, out);
}

void test_unicard_sfn_lossy_long_name(void)
{
    char out[13];
    sfn_single("Batman Demo.mzf", out);
    TEST_ASSERT_EQUAL_STRING("BATMAN~1.MZF", out);
}

void test_unicard_sfn_uc3_pure_83_uppercase_filled(void)
{
    /* "Opravený" uc3 plní pole S vždy 8.3 aliasem (velkými) - empty rule
     * (reálný FatFS by dal prázdné) záměrně NEpoužíváme. */
    char out[13];
    sfn_single("Y2K.MZF", out);
    TEST_ASSERT_EQUAL_STRING("Y2K.MZF", out);
    sfn_single("SAPO-P.MZF", out);
    TEST_ASSERT_EQUAL_STRING("SAPO-P.MZF", out);
}

void test_unicard_sfn_83_lowercase_uppercased(void)
{
    /* 8.3 jméno s malými písmeny -> má LFN entry, altname = velká 8.3. */
    char out[13];
    sfn_single("Gp-Simul.mzf", out);
    TEST_ASSERT_EQUAL_STRING("GP-SIMUL.MZF", out);
}

void test_unicard_sfn_space_in_name(void)
{
    /* Mezera v jméně -> lossy -> ~N alias. */
    char out[13];
    sfn_single("Picture Show.MZF", out);
    TEST_ASSERT_EQUAL_STRING("PICTUR~1.MZF", out);
}

void test_unicard_sfn_long_base(void)
{
    /* Základ delší než 8 znaků -> lossy -> ~N alias. */
    char out[13];
    sfn_single("Incopy102.mzf", out);
    TEST_ASSERT_EQUAL_STRING("INCOPY~1.MZF", out);
    sfn_single("Pool_3_V16k.mzf", out);
    TEST_ASSERT_EQUAL_STRING("POOL_3~1.MZF", out);
    sfn_single("Turbo_Copy_V1.21.mzf", out);
    TEST_ASSERT_EQUAL_STRING("TURBO_~1.MZF", out);
}

void test_unicard_sfn_collision_numbering(void)
{
    /* Dvě lossy jména se stejným 6-znak prefixem + ext dostanou ~1 a ~2. */
    char out[13];
    st_UNICARD_SFN_CTX ctx;
    unicard_sfn_ctx_init(&ctx);

    unicard_sfn_make("LongNameOne.txt", UNICARD_SFN_STYLE_R013A_FILLED, &ctx, out, NULL);
    TEST_ASSERT_EQUAL_STRING("LONGNA~1.TXT", out);

    unicard_sfn_make("LongNameTwo.txt", UNICARD_SFN_STYLE_R013A_FILLED, &ctx, out, NULL);
    TEST_ASSERT_EQUAL_STRING("LONGNA~2.TXT", out);

    unicard_sfn_ctx_clear(&ctx);
}

/* has_lfn: jméno potřebuje LFN entry jen když není čisté 8.3 (lossy /
 * smíšená velikost / non-ASCII). Reálné HW podle toho plní pole LFN. */
void test_unicard_sfn_has_lfn_flag(void)
{
    /* Mají LFN: smíšená velikost a lossy. */
    TEST_ASSERT_TRUE(sfn_has_lfn("Bomber.mzf"));        /* mixed case */
    TEST_ASSERT_TRUE(sfn_has_lfn("Batman Demo.mzf"));   /* lossy */
    TEST_ASSERT_TRUE(sfn_has_lfn("Gp-Simul.mzf"));      /* mixed case */
    /* Nemají LFN: čistě 8.3 uniform case (velká i malá). */
    TEST_ASSERT_FALSE(sfn_has_lfn("SAPO-P.MZF"));       /* upper 8.3 */
    TEST_ASSERT_FALSE(sfn_has_lfn("Y2K.MZF"));          /* upper 8.3 */
    TEST_ASSERT_FALSE(sfn_has_lfn("seesharp.mzf"));     /* lower 8.3 */
}

/* UC1 styl (MZ800UKP1, FatFS R0.09): offset 9 vždy vyplněné, 8.3 s case.
 * Očekávané hodnoty odvozeny z reálné karty (fotka FW1) + R0.09 zdroje. */
void test_unicard_sfn_uc1_pure_83_filled(void)
{
    /* Reálná uc1 karta plní offset 9 i pro čisté 8.3 (na rozdíl od uc3). */
    char out[13];
    sfn_make_s("Y2K.MZF", UNICARD_SFN_STYLE_R009, out);
    TEST_ASSERT_EQUAL_STRING("Y2K.MZF", out);
    sfn_make_s("SAPO-P.MZF", UNICARD_SFN_STYLE_R009, out);
    TEST_ASSERT_EQUAL_STRING("SAPO-P.MZF", out);
}

void test_unicard_sfn_uc1_lowercase_preserved(void)
{
    /* uc1 zachová malá písmena (NT case flag): seesharp.mzf zůstane malými. */
    char out[13];
    sfn_make_s("seesharp.mzf", UNICARD_SFN_STYLE_R009, out);
    TEST_ASSERT_EQUAL_STRING("seesharp.mzf", out);
}

void test_unicard_sfn_uc1_mixed_uppercased(void)
{
    /* Smíšená velikost (mixed) nemá uniform NT flag -> velká písmena. */
    char out[13];
    sfn_make_s("Gp-Simul.mzf", UNICARD_SFN_STYLE_R009, out);
    TEST_ASSERT_EQUAL_STRING("GP-SIMUL.MZF", out);
}

void test_unicard_sfn_uc1_lossy(void)
{
    /* Lossy jména mají ~N alias stejně jako uc3 (velkými). */
    char out[13];
    sfn_make_s("Batman Demo.mzf", UNICARD_SFN_STYLE_R009, out);
    TEST_ASSERT_EQUAL_STRING("BATMAN~1.MZF", out);
    sfn_make_s("Incopy102.mzf", UNICARD_SFN_STYLE_R009, out);
    TEST_ASSERT_EQUAL_STRING("INCOPY~1.MZF", out);
}

/* Integrace: cmdSTAT na lossy jméno musí v poli offset 9 (8.3 short)
 * vrátit FatFS alias, ne uťatý LFN. */
void test_unicard_cmdSTAT_sfn_alias(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    create_test_file("Batman Demo.mzf", 100);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdSTAT);
    uc_send_str("/Batman Demo.mzf");

    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_ERROR,
                                    "STAT existujícího souboru nesmí ERROR");

    /* skip fsize(4)+fdate(2)+ftime(2)+fattrib(1) = 9 bytů */
    for (int i = 0; i < 9; i++) (void)uc_recv_data();
    char fname[13];
    for (int i = 0; i < 13; i++) fname[i] = (char)uc_recv_data();

    TEST_ASSERT_EQUAL_STRING_MESSAGE("BATMAN~1.MZF", fname,
        "offset 9 musí být FatFS 8.3 alias, ne uťatý LFN");

    /* drain zbytek (lfn_strlen + lfname) aby se uvolnil DOUTRQ */
    (void)uc_recv_data();
    for (int i = 0; i < _MAX_LFN; i++) (void)uc_recv_data();
}

/* Integrace: cmdREADDIR musí v poli offset 9 vrátit FatFS alias. */
void test_unicard_cmdREADDIR_sfn_alias(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    char *sub = g_build_filename(s_test_sd_root, "sfndir", NULL);
    g_mkdir(sub, 0777);
    g_free(sub);
    create_test_file("sfndir/Batman Demo.mzf", 100);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdREADDIR);
    uc_send_str("/sfndir");

    int found = 0;
    for (int iter = 0; iter < 100; iter++) {
        uint8_t sts = uc_master_status();
        if (!(sts & UNICARD_STS_READDIR)) break;

        (void)uc_recv_dword_le(); /* fsize */
        (void)uc_recv_word_le();  /* fdate */
        (void)uc_recv_word_le();  /* ftime */
        (void)uc_recv_data();     /* fattrib */
        char fname[13];
        for (int i = 0; i < 13; i++) fname[i] = (char)uc_recv_data();
        (void)uc_recv_data();     /* lfn_strlen */
        for (int i = 0; i < _MAX_LFN; i++) (void)uc_recv_data(); /* lfname */

        if (strcmp(fname, "BATMAN~1.MZF") == 0) found = 1;
    }

    TEST_ASSERT_TRUE_MESSAGE(found,
        "READDIR offset 9 musí obsahovat FatFS alias BATMAN~1.MZF");
}

/* Integrace uc3 0.26 (Q2, 0b8374c do_cmdREADDIR): bajt 22 = strlen(fname),
 * jméno do bajtů 23-54 firmware nezapíše (pozůstatek API FatFs před R0.12):
 * po startu karty tam jsou nuly. Off 9 (altname) je u čistě VELKÝCH 8.3
 * prázdný, u jména s malými písmeny alias 8.3 velkými. */
void test_unicard_cmdREADDIR_uc3_lfn_always(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    char *sub = g_build_filename(s_test_sd_root, "lfndir", NULL);
    g_mkdir(sub, 0777);
    g_free(sub);
    create_test_file("lfndir/SAPO-P.MZF", 111);    /* čisté 8.3 UPPER */
    create_test_file("lfndir/Bomber.mzf", 222);    /* mixed case */

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdREADDIR);
    uc_send_str("/lfndir");

    int seen_sapo = 0, seen_bomber = 0;
    for (int iter = 0; iter < 100; iter++) {
        uint8_t sts = uc_master_status();
        if (!(sts & UNICARD_STS_READDIR)) break;

        uint32_t fsize = uc_recv_dword_le();
        (void)uc_recv_word_le();  /* fdate */
        (void)uc_recv_word_le();  /* ftime */
        (void)uc_recv_data();     /* fattrib */
        char sbuf[13];
        for (int i = 0; i < 13; i++) sbuf[i] = (char)uc_recv_data();  /* S (off 9) */
        sbuf[12] = '\0';
        uint8_t len = uc_recv_data();   /* LEN (off 22) */
        char lfname[33];
        for (int i = 0; i < 32; i++) lfname[i] = (char)uc_recv_data();
        lfname[32] = '\0';

        if (fsize == 111) {
            seen_sapo = 1;
            TEST_ASSERT_EQUAL_UINT8_MESSAGE(strlen("SAPO-P.MZF"), len, "SAPO-P: LEN = délka jména");
            TEST_ASSERT_EQUAL_STRING_MESSAGE("", lfname, "SAPO-P uc3 0.26: L nezapsané (nuly po startu)");
            TEST_ASSERT_EQUAL_STRING_MESSAGE("", sbuf, "SAPO-P: S prázdné (8.3 bez NT příznaků)");
        } else if (fsize == 222) {
            seen_bomber = 1;
            TEST_ASSERT_EQUAL_UINT8_MESSAGE(strlen("Bomber.mzf"), len, "Bomber: LEN");
            TEST_ASSERT_EQUAL_STRING_MESSAGE("", lfname, "Bomber uc3 0.26: L nezapsané");
            TEST_ASSERT_EQUAL_STRING_MESSAGE("BOMBER.MZF", sbuf, "Bomber: S = alias 8.3");
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(seen_sapo, "READDIR musí vidět SAPO-P.MZF");
    TEST_ASSERT_TRUE_MESSAGE(seen_bomber, "READDIR musí vidět Bomber.mzf");
}

/* Integrace uc1: off 23 = LFN - plněno JEN pro jména s LFN entry. Čisté
 * 8.3 (SAPO-P) má L prázdné + LEN=0 (jméno nese pole S); mixed (Bomber)
 * má L=LFN. Přepíná FW na uc1 (save/restore). */
void test_unicard_cmdREADDIR_uc1_lfn_conditional(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) {
        TEST_IGNORE_MESSAGE("uc1 firmware jen na MZ-800 (a modul uc1-rev60 v sestavení)");
        return;
    }

    const st_UNICARD_FW_DESC *saved_fw = unicard_get_fw();
    test_set_fw(TEST_FW_UC1);

    char *sub = g_build_filename(s_test_sd_root, "uc1lfn", NULL);
    g_mkdir(sub, 0777);
    g_free(sub);
    create_test_file("uc1lfn/SAPO-P.MZF", 111);
    create_test_file("uc1lfn/Bomber.mzf", 222);

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdREADDIR);
    uc_send_str("/uc1lfn");

    int seen_sapo = 0, seen_bomber = 0;
    for (int iter = 0; iter < 100; iter++) {
        uint8_t sts = uc_master_status();
        if (!(sts & UNICARD_STS_READDIR)) break;

        uint32_t fsize = uc_recv_dword_le();
        (void)uc_recv_word_le();
        (void)uc_recv_word_le();
        (void)uc_recv_data();
        char sbuf[13];
        for (int i = 0; i < 13; i++) sbuf[i] = (char)uc_recv_data();  /* S (off 9) */
        sbuf[12] = '\0';
        uint8_t len = uc_recv_data();
        char lfname[33];
        for (int i = 0; i < 32; i++) lfname[i] = (char)uc_recv_data();
        lfname[32] = '\0';

        if (fsize == 111) {
            seen_sapo = 1;
            /* uc1: off 23 prázdné (bez LFN), jméno v S (off 9). */
            TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, len, "SAPO-P uc1: LEN=0");
            TEST_ASSERT_EQUAL_STRING_MESSAGE("", lfname, "SAPO-P uc1: L prázdné");
            TEST_ASSERT_EQUAL_STRING_MESSAGE("SAPO-P.MZF", sbuf, "SAPO-P uc1: S=8.3 jméno");
        } else if (fsize == 222) {
            seen_bomber = 1;
            TEST_ASSERT_EQUAL_UINT8_MESSAGE(strlen("Bomber.mzf"), len, "Bomber uc1: LEN");
            TEST_ASSERT_EQUAL_STRING_MESSAGE("Bomber.mzf", lfname, "Bomber uc1: L=LFN");
        }
    }

    test_set_fw(saved_fw);

    TEST_ASSERT_TRUE_MESSAGE(seen_sapo, "READDIR musí vidět SAPO-P.MZF");
    TEST_ASSERT_TRUE_MESSAGE(seen_bomber, "READDIR musí vidět Bomber.mzf");
}

/* Integrace uc1: oba výpisy (READDIR i FILELIST) mají položky podle jména bez
 * ohledu na velikost písmen, adresáře mezi soubory, a aliasy ~N přidělené
 * v tomto pořadí; STAT vrátí tentýž alias. Pořadí, v jakém adresář vrátí
 * systém (v Linuxu prakticky náhodné), se neprojeví. */
void test_unicard_uc1_list_sorted_by_name(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) {
        TEST_IGNORE_MESSAGE("uc1 firmware jen na MZ-800 (a modul uc1-rev60 v sestavení)");
        return;
    }
    static const struct { const char *name, *sfn; } exp[] = {
        { "..", ".." },
        { "a1.mzf", "a1.mzf" },
        { "a10.mzf", "a10.mzf" },
        { "A2.MZF", "A2.MZF" },
        { "b.mzf", "b.mzf" },
        { "GAMES", "GAMES" },
        { "Long name 1.mzf", "LONGNA~1.MZF" },
        { "long name 2.mzf", "LONGNA~2.MZF" },
        { "Long name 3.mzf", "LONGNA~3.MZF" },
        { "zeta.mzf", "zeta.mzf" },
        { "\xC5\xA1.mzf", NULL },     /* š: za písmeny ASCII, alias závisí na kódové stránce */
    };
    const unsigned count = G_N_ELEMENTS(exp);

    const st_UNICARD_FW_DESC *saved_fw = unicard_get_fw();
    test_set_fw(TEST_FW_UC1);
    char *sub = g_build_filename(s_test_sd_root, "uc1sort", "GAMES", NULL);
    g_mkdir_with_parents(sub, 0777);
    g_free(sub);
    for (unsigned i = count; i-- > 1; ) {       /* zakládat v opačném pořadí */
        char *rel = g_strconcat("uc1sort/", exp[i].name, NULL);
        if (strcmp(exp[i].name, "GAMES") != 0) create_test_file(rel, 10 + i);
        g_free(rel);
    }

    /* READDIR: velikost určuje soubor, S je alias */
    uint32_t fsize[16] = { 0 };
    char sfn[16][14] = { { 0 } };
    unsigned n = 0;
    uint8_t attr;
    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdREADDIR);
    uc_send_str("/uc1sort");
    while (n < 16 && uc_read_dir_filinfo(&fsize[n], &attr, sfn[n], sizeof(sfn[n]))) n++;

    /* FILELIST: jméno CR velikost CR; adresář končí lomítkem */
    GString *list = g_string_new(NULL);
    uc_send_cmd(cmdFILELIST);
    uc_send_str("/uc1sort");
    while (list->len < 1000 && (uc_master_status() & UNICARD_STS_READDIR)) g_string_append_c(list, (char)uc_recv_data());

    /* STAT: alias stejný jako ve výpisu */
    char stat_sfn[16][14] = { { 0 } };
    for (unsigned i = 1; i < count; i++) {
        char *path = g_strconcat("/uc1sort/", exp[i].name, NULL);
        uc_send_cmd(cmdSTAT);
        uc_send_str(path);
        g_free(path);
        for (int k = 0; k < 9; k++) (void)uc_recv_data();
        for (int k = 0; k < 13; k++) stat_sfn[i][k] = (char)uc_recv_data();
        for (int k = 0; k < 1 + _MAX_LFN; k++) (void)uc_recv_data();
    }
    test_set_fw(saved_fw);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(count, n, "READDIR: number of entries");
    GString *want = g_string_new("../\r0\r");
    for (unsigned i = 0; i < count; i++) {
        int is_dir = !strcmp(exp[i].name, "GAMES");
        if (i > 0 && !is_dir) TEST_ASSERT_EQUAL_UINT_MESSAGE(10 + i, fsize[i], exp[i].name);
        if (exp[i].sfn) TEST_ASSERT_EQUAL_STRING_MESSAGE(exp[i].sfn, sfn[i], "READDIR: 8.3 name");
        if (i > 0) TEST_ASSERT_EQUAL_STRING_MESSAGE(sfn[i], stat_sfn[i], "STAT: 8.3 name same as in READDIR");
        if (i > 0) g_string_append_printf(want, "%s%s\r%u\r", exp[i].name, is_dir ? "/" : "", is_dir ? 0u : 10u + i);
    }
    TEST_ASSERT_EQUAL_STRING_LEN_MESSAGE(want->str, list->str, want->len, "FILELIST: order");
    g_string_free(want, TRUE);
    g_string_free(list, TRUE);
}

/* Integrace uc1: v podadresáři posílá ".." jako první položku; pole S má
 * 8.3 s case, L jen pro jména s LFN. Přepíná FW na uc1 (save/restore). */
void test_unicard_cmdREADDIR_uc1_dotdot(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) {
        TEST_IGNORE_MESSAGE("uc1 firmware jen na MZ-800 (a modul uc1-rev60 v sestavení)");
        return;
    }

    const st_UNICARD_FW_DESC *saved_fw = unicard_get_fw();
    test_set_fw(TEST_FW_UC1);

    char *sub = g_build_filename(s_test_sd_root, "uc1dir", NULL);
    g_mkdir(sub, 0777);
    g_free(sub);
    create_test_file("uc1dir/seesharp.mzf", 333);  /* čistě malá 8.3 */

    uc_send_cmd(cmdRESET);
    uc_send_cmd(cmdREADDIR);
    uc_send_str("/uc1dir");

    int dotdot_first = -1, idx = 0;
    int seen_lower = 0;
    for (int iter = 0; iter < 100; iter++) {
        uint8_t sts = uc_master_status();
        if (!(sts & UNICARD_STS_READDIR)) break;

        (void)uc_recv_dword_le(); /* fsize */
        (void)uc_recv_word_le();  /* fdate */
        (void)uc_recv_word_le();  /* ftime */
        (void)uc_recv_data();     /* fattrib */
        char fname[13];
        for (int i = 0; i < 13; i++) fname[i] = (char)uc_recv_data();
        (void)uc_recv_data();     /* LEN */
        for (int i = 0; i < 32; i++) (void)uc_recv_data();  /* L */

        if (strcmp(fname, "..") == 0 && dotdot_first < 0) dotdot_first = idx;
        if (strcmp(fname, "seesharp.mzf") == 0) seen_lower = 1;  /* uc1 S = malými */
        idx++;
    }

    test_set_fw(saved_fw);  /* restore */

    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dotdot_first,
        "uc1 musí poslat '..' jako PRVNÍ položku v podadresáři");
    TEST_ASSERT_TRUE_MESSAGE(seen_lower,
        "uc1 S pole musí mít malá písmena (seesharp.mzf)");
}


/** @brief Bit EOF (5) stavového bajtu karty, 0 nebo 1. */
static int uc_eof(void)
{
    return (uc_master_status() & UNICARD_STS_EOF) ? 1 : 0;
}

/* Bit EOF firmwaru uc1 plyne z pozice (rev. 60: fsize == fptr): je 1 hned po
 * přečtení posledního bajtu, u prázdného souboru hned po otevření, po zápisu
 * na konec a po SEEK na konec. Přežije uložení a obnovu stavu. Dřív (i 2.0.8)
 * se nastavil až po čtení za konec. */
void test_unicard_uc1_eof_by_position(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);
    if (!TEST_HAVE_UC1) {
        TEST_IGNORE_MESSAGE("uc1 firmware jen na MZ-800 (a modul uc1-rev60 v sestavení)");
        return;
    }
    const st_UNICARD_FW_DESC *saved_fw = unicard_get_fw();
    test_set_fw(TEST_FW_UC1);

    create_test_file("eof5.bin", 5);
    create_test_file("eof0.bin", 0);
    uc_send_cmd(cmdRESET);

    uc_send_cmd(cmdOPEN);
    uc_send_data(FA_READ);
    uc_send_str("/eof5.bin");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, uc_eof(), "po otevření");
    for (int i = 0; i < 4; i++) {
        (void)uc_recv_data();
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, uc_eof(), "před posledním bajtem");
    }
    (void)uc_recv_data();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, uc_eof(), "hned po posledním bajtu");

    /* obnova stavu na konci souboru i před ním */
    GByteArray *end = g_byte_array_new();
    TEST_FW_UC1->state_save(end);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, uc_recv_data(), "čtení na konci dá 00h");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0, uc_master_status() & UNICARD_STS_ERROR, "čtení na konci bez chyby");
    TEST_ASSERT_EQUAL_INT(1, uc_eof());
    GByteArray *past = g_byte_array_new();
    TEST_FW_UC1->state_save(past);

    uc_seek(0, 4);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, uc_eof(), "SEEK na poslední bajt");
    TEST_ASSERT_EQUAL_INT(0, TEST_FW_UC1->state_load(end->data, end->len));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, uc_eof(), "obnova na konci");
    TEST_ASSERT_EQUAL_INT(0, TEST_FW_UC1->state_load(past->data, past->len));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, uc_eof(), "obnova po čtení za konec");
    g_byte_array_unref(end);
    g_byte_array_unref(past);

    uc_seek(0, 0);
    TEST_ASSERT_EQUAL_INT(0, uc_eof());
    uc_seek(0, 5);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, uc_eof(), "SEEK na konec");
    uc_send_cmd(cmdCLOSE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, uc_eof(), "zavřený soubor");

    uc_send_cmd(cmdOPEN);
    uc_send_data(FA_READ);
    uc_send_str("/eof0.bin");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, uc_eof(), "prázdný soubor");
    uc_send_cmd(cmdCLOSE);

    if (saved_fw) test_set_fw(saved_fw);
}

/* unicard_file_is_eof() při zápisu: velikost se po prvním dotazu drží
 * v paměti, musí tedy sedět po prodloužení, přepisu uvnitř i zkrácení, se
 * zapnutou rezervou místa i bez ní. Data v souboru dotazy nezmění. */
void test_unicard_hostfs_eof_while_writing(void)
{
    MZTEST_REQUIRE_LEVEL(MZTEST_LEVEL_UNIT);

    for (int reserve = 0; reserve < 2; reserve++) {
        unicard_set_sd_min_free_mb(reserve ? 1 : 0);
        unicard_sd_set_free_fn(fake_free_hostfs);
        s_hostfs_fail = 0;
        hostfs_set_avail((uint64_t)1024 * 1024 * 1024);

        st_UNICARD_FILE f;
        memset(&f, 0, sizeof(f));
        char path[] = "/eofw.bin";
        TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE | FA_READ));
        TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_SUCCESS, unicard_file_is_eof(&f), "nový soubor");
        uint32_t wl = 0;
        for (int i = 0; i < 20; i++) {
            uint8_t b = (uint8_t)(i + 1);
            TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, &b, 1, &wl));
            TEST_ASSERT_EQUAL_UINT32(1, wl);
            TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_SUCCESS, unicard_file_is_eof(&f), "po zápisu na konec");
        }
        TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_seek(&f, 0, 10));
        TEST_ASSERT_EQUAL_INT(EXIT_FAILURE, unicard_file_is_eof(&f));
        uint8_t x = 0xee;
        TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_write(&f, &x, 1, &wl));
        TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_FAILURE, unicard_file_is_eof(&f), "přepis uvnitř");
        TEST_ASSERT_EQUAL_INT(FR_OK, unicard_file_truncate(&f));
        TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_SUCCESS, unicard_file_is_eof(&f), "po zkrácení");
        unicard_file_close(&f);

        uint8_t buf[64];
        TEST_ASSERT_EQUAL_size_t(11, read_file_content("eofw.bin", buf, sizeof(buf)));
        for (int i = 0; i < 10; i++) TEST_ASSERT_EQUAL_HEX8(i + 1, buf[i]);
        TEST_ASSERT_EQUAL_HEX8(0xee, buf[10]);
    }
    unicard_sd_set_free_fn(NULL);
    unicard_set_sd_min_free_mb(UNICARD_SD_MIN_FREE_MB_DEFAULT);
}


/* ================================================================
 * MAIN
 * ================================================================ */

/* Kontrola runtime při připojení: kořen SD existuje, {SD}/unicard/ ne (NO_DIR).
 * Karta se nepřipojí a čeká dialog nesouladu (dřív i ve 2.0.7 hodnota 0 =
 * žádný dialog, karta zůstala tiše odpojená). */
void test_unicard_runtime_check_no_dir_opens_dialog(void)
{
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    char *unimgr = g_build_filename(s_test_sd_root, UNICARD_UNIMGR_DIR, NULL);
    TEST_ASSERT_EQUAL_INT(0, rmtree(unimgr));
    g_free(unimgr);
    int saved = unicard_get_runtime_check_on_connect();
    unicard_set_runtime_check_on_connect(1);
    g_unicard_runtime_mismatch_pending = 0;
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    int pending = g_unicard_runtime_mismatch_pending;
    int state = g_unicard_runtime_mismatch_state;
    int connected = UNICARD_TEST_IS_CONNECTED;
    g_unicard_runtime_mismatch_pending = 0;
    unicard_set_runtime_check_on_connect(saved);
    TEST_ASSERT_EQUAL_INT(1, pending);
    TEST_ASSERT_EQUAL_INT(UNICARD_RUNTIME_CHECK_NO_DIR, state);
    TEST_ASSERT_FALSE(connected);
}


/* uc1 (MZ-800) a uc3 0.26 (MZ-1500) zavádějí přes Quick Disk: zavaděč SROM
 * ani porty mimo 50h-53h nemají (E6 je jen pro uc3 0.37). */
void test_unicard_qd_loader_firmwares_unchanged(void)
{
    const st_UNICARD_FW_DESC *fws[2] = { TEST_FW_UC1, TEST_FW_UC3 };
    static const uint16_t rd_ports[] = { 0x00A8, 0x00A9, 0x00F8, 0x00F9, 0x00D9, 0x0059 };
    static const uint16_t wr_ports[] = { 0x00FA, 0x00E9, 0x00EA, 0x00EB };
    int tested = 0;
    int saved_check = unicard_get_runtime_check_on_connect();
    unicard_set_runtime_check_on_connect(0);    /* runtime na SD je jednoho z nich */
    for (int f = 0; f < 2; f++) {
        if (fws[f] == NULL) continue;
        unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
        test_set_fw(fws[f]);
        unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
        TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
        TEST_ASSERT_EQUAL_PTR(fws[f], unicard_get_fw());
        TEST_ASSERT_EQUAL_INT(0, fws[f]->card_boot_loader);
        TEST_ASSERT_NULL(fws[f]->port_read);
        /* uc3 0.26 (E9b): sestavení MZ1500 má banku RAM disku na 0A9h (port_write),
         * ostatní porty zavaděče nemá */
        if (fws[f] == TEST_FW_UC1) TEST_ASSERT_NULL(fws[f]->port_write);
        else TEST_ASSERT_NOT_NULL(fws[f]->port_write);
        TEST_ASSERT_EQUAL_INT(1, unicard_qd_loader_available());
        TEST_ASSERT_EQUAL_INT(0, unicard_has_extra_ports());
        for (unsigned i = 0; i < sizeof(rd_ports) / sizeof(rd_ports[0]); i++) {
            uint8_t d = 0x5A;
            TEST_ASSERT_EQUAL_INT(UNICARD_FW_PORT_NOT_MINE, unicard_port_read_ex(rd_ports[i], &d));
            TEST_ASSERT_EQUAL_HEX8(0x5A, d);
        }
        for (unsigned i = 0; i < sizeof(wr_ports) / sizeof(wr_ports[0]); i++) {
            TEST_ASSERT_EQUAL_INT(UNICARD_FW_PORT_NOT_MINE, unicard_port_write_ex(wr_ports[i], 0x00));
        }
        char *loader = unicard_get_mzfloader_image_filepath();
        TEST_ASSERT_NOT_NULL(strstr(loader, UNICARD_UNIMGR_MZFLOADER_MZQ));
        g_free(loader);
        tested++;
    }
    unicard_set_runtime_check_on_connect(saved_check);
    if (tested == 0) TEST_IGNORE_MESSAGE("no firmware with the Quick Disk loader in this build");
}


/* Stav karty v bloku modulu (E8) pro firmware se zavaděčem na QD: uc1 (MZ-800)
 * a uc3 0.26 (MZ-1500). Čtení souboru a výpis adresáře uprostřed: po obnovení
 * bloku karta pokračuje stejně jako bez kroku zpět. */
void test_unicard_state_roundtrip_qd_firmwares(void)
{
    const st_UNICARD_FW_DESC *fws[2] = { TEST_FW_UC1, TEST_FW_UC3 };
    int tested = 0;
    int saved_check = unicard_get_runtime_check_on_connect();
    unicard_set_runtime_check_on_connect(0);

    char *fpath = g_build_filename(s_test_sd_root, "R.BIN", NULL);
    uint8_t data[3000];
    for (int i = 0; i < (int) sizeof(data); i++) data[i] = (uint8_t) (i * 5 + 3);
    TEST_ASSERT_TRUE(g_file_set_contents(fpath, (const char*) data, sizeof(data), NULL));
    g_free(fpath);
    char *dpath = g_build_filename(s_test_sd_root, "LST", NULL);
    g_mkdir(dpath, 0775);
    for (int i = 0; i < 6; i++) {
        char n[16];
        snprintf(n, sizeof(n), "F%d.TXT", i);
        char *f = g_build_filename(dpath, n, NULL);
        g_file_set_contents(f, "xy", 2, NULL);
        g_free(f);
    }
    g_free(dpath);

    for (int k = 0; k < 2; k++) {
        if (fws[k] == NULL) continue;
        unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
        test_set_fw(fws[k]);
        unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
        TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
        TEST_ASSERT_NOT_NULL(fws[k]->state_save);
        TEST_ASSERT_NOT_NULL(fws[k]->state_load);

        /* soubor */
        uc_send_cmd(cmdOPEN);
        uc_send_data(FA_READ);
        uc_send_str("/R.BIN");
        for (int i = 0; i < 1000; i++) TEST_ASSERT_EQUAL_HEX8(data[i], uc_recv_data());
        GByteArray *b = g_byte_array_new();
        fws[k]->state_save(b);
        uint8_t r1[100], r2[100];
        for (int i = 0; i < 100; i++) r1[i] = uc_recv_data();
        for (int i = 0; i < 500; i++) uc_recv_data();
        TEST_ASSERT_EQUAL_INT(0, fws[k]->state_load(b->data, b->len));
        for (int i = 0; i < 100; i++) r2[i] = uc_recv_data();
        TEST_ASSERT_EQUAL_MEMORY(r1, r2, sizeof(r1));
        TEST_ASSERT_EQUAL_MEMORY(&data[1000], r2, sizeof(r2));
        g_byte_array_set_size(b, 0);

        /* výpis adresáře */
        uc_send_cmd(cmdREADDIR);
        uc_send_str("/LST");
        for (int i = 0; i < 10; i++) uc_recv_data();
        uc_send_cmd(cmdNEXT);
        uc_send_cmd(cmdNEXT);
        fws[k]->state_save(b);
        uint8_t d1[40], d2[40];
        for (int i = 0; i < 40; i++) d1[i] = uc_recv_data();
        uc_send_cmd(cmdNEXT);
        uc_send_cmd(cmdNEXT);
        TEST_ASSERT_EQUAL_INT(0, fws[k]->state_load(b->data, b->len));
        for (int i = 0; i < 40; i++) d2[i] = uc_recv_data();
        TEST_ASSERT_EQUAL_MEMORY(d1, d2, sizeof(d1));

        /* stejný stav = stejný blok */
        GByteArray *b2 = g_byte_array_new();
        TEST_ASSERT_EQUAL_INT(0, fws[k]->state_load(b->data, b->len));
        fws[k]->state_save(b2);
        TEST_ASSERT_EQUAL_UINT(b->len, b2->len);
        TEST_ASSERT_EQUAL_MEMORY(b->data, b2->data, b->len);
        g_byte_array_unref(b2);

        /* chybný blok: -1 */
        uint8_t bad[2] = { 0x77, 0 };
        TEST_ASSERT_EQUAL_INT(-1, fws[k]->state_load(bad, sizeof(bad)));
        g_byte_array_unref(b);
        tested++;
    }
    unicard_set_runtime_check_on_connect(saved_check);
    if (tested == 0) TEST_IGNORE_MESSAGE("no firmware with the Quick Disk loader in this build");
}


/* ================================================================
 * uc3 0.26 bez idealizací (E9): chyby vydané verze (0b8374c)
 * ================================================================ */

/* Vyčte výstup příkazu až do 0Dh (nejvýš cap - 1 bajtů). */
static size_t uc_recv_text(char *buf, size_t cap)
{
    size_t n = 0;
    while (n < cap - 1) {
        uint8_t b = uc_recv_data();
        buf[n++] = (char)b;
        if (b == 0x0d) break;
    }
    buf[n] = '\0';
    return n;
}

/* REV po příkazu s parametrem: "MZ1500 v0.26" + 0Dh (version.c pro MZ1500). */
void test_uc3_026_rev_text(void)
{
    char buf[64];
    uc_send_cmd(cmdCHDIR);
    uc_send_str("/");
    uc_send_cmd(cmdREV);
    uc_recv_text(buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("MZ1500 v0.26\x0d", buf);
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_DOUTRQ);
}

/* REV jako první příkaz po startu (Q6): ukazatel buf je NULL, text se
 * "zapíše" do flash a čte se adresa 0. Model: nuly -> dva bajty 0Dh
 * (hypotéza, obsah vektorové tabulky zavaděče karty neznáme). */
void test_uc3_026_rev_first_after_start(void)
{
    uc_send_cmd(cmdREV);
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_DOUTRQ, uc_master_status() & UNICARD_STS_DOUTRQ);
    TEST_ASSERT_EQUAL_HEX8(2, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_HEX8(0x0d, uc_recv_data());
    TEST_ASSERT_EQUAL_HEX8(0x0d, uc_recv_data());
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_DOUTRQ);
}

/* REV po TELL: text je dál správně (odchylka: karta ho píše přes proměnné za offset). */
void test_uc3_026_rev_after_tell(void)
{
    char buf[64];
    create_test_file("rt.bin", 10);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01);
    uc_send_str("/rt.bin");
    uc_send_cmd(cmdTELL);
    (void)uc_recv_dword_le();
    uc_send_cmd(cmdREV);
    uc_recv_text(buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("MZ1500 v0.26\x0d", buf);
}

/* REVD: verze 0.26, podtyp 3, PCTYPE_MZ1500 = 3. */
void test_uc3_026_revd(void)
{
    uc_send_cmd(cmdREVD);
    TEST_ASSERT_EQUAL_HEX8(0, uc_recv_data());
    TEST_ASSERT_EQUAL_HEX8(26, uc_recv_data());
    TEST_ASSERT_EQUAL_HEX8(3, uc_recv_data());
    TEST_ASSERT_EQUAL_HEX8(3, uc_recv_data());
}

/* Příkazy UC API rev 2 (INFO 95h, GETCONFIG 92h) 0.26 nezná: ERROR, bajt 2 = 0,
 * bez výstupu, poslední příkaz v bajtu 1. */
void test_uc3_026_rev2_commands_unknown(void)
{
    uc_send_cmd(0x95);
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, sts & (UNICARD_STS_ERROR | UNICARD_STS_DOUTRQ | UNICARD_STS_BUSY));
    TEST_ASSERT_EQUAL_HEX8(0x95, uc_read_status_byte(1));
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_read_status_byte(2));
    uc_send_cmd(0x92);
    sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, sts & (UNICARD_STS_ERROR | UNICARD_STS_BUSY));
}

/* Bajt 2 stavu je při chybě 0, FRESULT v bajtu 3 zůstane do další operace FatFs. */
void test_uc3_026_status_after_error(void)
{
    uc_send_cmd(cmdSTAT);
    uc_send_str("/missing.xyz");
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_HEX8(FR_NO_FILE, uc_read_status_byte(3));
    uc_send_cmd(cmdASCII);
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(FR_NO_FILE, uc_read_status_byte(3),
                                    "uc3 0.26: FRESULT se mezi operacemi nenuluje");
}

/* STAT (Q2): v bajtech 23-54 zůstane zbytek parametru (cesty) v buf_byte. */
void test_uc3_026_stat_name_residue(void)
{
    const char *path = "/./././././././././././././x.bin";   /* 32 znaků */
    create_test_file("x.bin", 3);
    uc_send_cmd(cmdSTAT);
    uc_send_str(path);
    uint8_t rec[55];
    for (int i = 0; i < 55; i++) rec[i] = uc_recv_data();
    TEST_ASSERT_EQUAL_UINT32(3, rec[0] | (rec[1] << 8));
    TEST_ASSERT_EQUAL_HEX8(5, rec[22]);
    /* bajty 23..31 = path[23..31], bajt 32 = ukončení parametru (00h) */
    TEST_ASSERT_EQUAL_MEMORY(path + 23, &rec[23], strlen(path) - 23);
    TEST_ASSERT_EQUAL_HEX8(0x00, rec[strlen(path)]);
}

/* READDIR (Q2) po FILELIST: v bajtech 23-54 je zbytek záznamu FILELIST. */
void test_uc3_026_readdir_residue_after_filelist(void)
{
    char *sub = g_build_filename(s_test_sd_root, "res", NULL);
    g_mkdir(sub, 0777);
    g_free(sub);
    create_test_file("res/a_long_file_name_abcdef.mzf", 100);
    const char *rec_fl = "a_long_file_name_abcdef.mzf\x0d" "100\x0d";

    uc_send_cmd(cmdFILELIST);
    uc_send_str("/res");
    char buf[64];
    size_t n = 0;
    while (n < strlen(rec_fl)) buf[n++] = (char)uc_recv_data();
    buf[n] = 0;
    TEST_ASSERT_EQUAL_STRING(rec_fl, buf);
    TEST_ASSERT_EQUAL_HEX8(0, uc_master_status() & UNICARD_STS_READDIR);

    uc_send_cmd(cmdREADDIR);
    uc_send_str("/res");
    uint8_t rec[55];
    for (int i = 0; i < 55; i++) rec[i] = uc_recv_data();
    TEST_ASSERT_EQUAL_HEX8(27, rec[22]);
    TEST_ASSERT_EQUAL_MEMORY(rec_fl + 23, &rec[23], strlen(rec_fl) - 23);
    TEST_ASSERT_EQUAL_HEX8(0x00, rec[strlen(rec_fl)]);
}

/* OPEN nezavře předchozí soubor (Q5): zápis do souboru otevřeného s
 * CREATE_ALWAYS se ztratí, v adresáři zůstane velikost 0. */
void test_uc3_026_open_does_not_close_previous(void)
{
    create_test_file("other.bin", 20);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x0B);                 /* CREATE_ALWAYS | WRITE | READ */
    uc_send_str("/lost.bin");
    for (int i = 0; i < 10; i++) uc_send_data((uint8_t)(0x40 + i));
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01);
    uc_send_str("/other.bin");
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_recv_data());
    uc_close();
    uint8_t buf[64];
    TEST_ASSERT_EQUAL_size_t_MESSAGE(0, read_file_content("lost.bin", buf, sizeof(buf)),
                                     "uc3 0.26: neuložená data předchozího souboru se ztratí");
}

/* Soubor jen pro zápis (Q7): přechod na druhou stránku čte stránku bez FA_READ
 * -> FR_DISK_ERR, soubor se zavře; na SD zůstanou první 4 KB. */
void test_uc3_026_write_only_first_page(void)
{
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x0A);                 /* CREATE_ALWAYS | WRITE */
    uc_send_str("/wo.bin");
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    for (int i = 0; i < 4096; i++) uc_send_data((uint8_t)i);
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    uc_send_data(0xAA);                 /* bajt 4096 */
    uint8_t sts = uc_master_status();
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, sts & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, sts & UNICARD_STS_WRITE, "soubor zavřený (X12)");
    TEST_ASSERT_EQUAL_HEX8(FR_DISK_ERR, uc_read_status_byte(3));
    uc_send_cmd(cmdSIZE);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(4097, uc_recv_dword_le(),
                                     "SIZE čte velikost z FIL i po zavření");
    uc_close();
    uint8_t buf[5000];
    TEST_ASSERT_EQUAL_size_t(4096, read_file_content("wo.bin", buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_HEX8(0xFF, buf[4095]);
}

/* Zápis do souboru jen pro čtení (Q7): bez chyby do cache, na SD nic; velikost
 * pro klienta (SIZE) se zvětší. */
void test_uc3_026_write_readonly_no_error(void)
{
    create_test_file("ro.bin", 4);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01);
    uc_send_str("/ro.bin");
    for (int i = 0; i < 4; i++) (void)uc_recv_data();
    uc_send_data(0x77);
    uc_send_data(0x78);
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_HEX8(cmdINTPUTC, uc_read_status_byte(1));
    uc_send_cmd(cmdSIZE);
    TEST_ASSERT_EQUAL_UINT32(6, uc_recv_dword_le());
    uc_close();
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    uint8_t buf[16];
    TEST_ASSERT_EQUAL_size_t(4, read_file_content("ro.bin", buf, sizeof(buf)));
}

/* Rychlá cesta čtení na 51h (Q3): nemění poslední příkaz a nepřevádí
 * SharpASCII; zrcadlo 53h jde pomalou cestou (cmd F0h, převod). */
void test_uc3_026_fast_read_path(void)
{
    char *full = g_build_filename(s_test_sd_root, "t.txt", NULL);
    g_file_set_contents(full, "abc", 3, NULL);
    g_free(full);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x21);                 /* READ + převod SharpASCII */
    uc_send_str("/t.txt");
    TEST_ASSERT_EQUAL_HEX8(0x61, uc_recv_data());
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(cmdOPEN, uc_read_status_byte(1),
                                    "rychlá cesta nemění poslední příkaz");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x9A, unicard_read_byte(0x53),
                                    "zrcadlo 53h: pomalá cesta s převodem ToSHASCII('b') = 9Ah");
    TEST_ASSERT_EQUAL_HEX8(cmdINTGETC, uc_read_status_byte(1));
}

/* Zrcadla 52h a 53h (interrupt.c iowrEMU / iordEMU pro 50h až 53h). */
void test_uc3_026_mirror_ports(void)
{
    unicard_write_byte(0x52, cmdREVD);
    TEST_ASSERT_EQUAL_HEX8(0, unicard_read_byte(0x53));
    TEST_ASSERT_EQUAL_HEX8(26, unicard_read_byte(0x53));
    unicard_write_byte(0x52, cmdSTSR);
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_DOUTRQ, unicard_read_byte(0x52) & UNICARD_STS_DOUTRQ);
}

/* MOUNT s prázdnou cestou bez cfg = ERROR (f_unlink FR_NO_FILE); neexistující
 * obraz: cfg se zapíše, ERROR s bajty 2 a 3 nulovými. */
void test_uc3_026_mount(void)
{
    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(1);
    uc_send_str("");
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_HEX8(FR_NO_FILE, uc_read_status_byte(3));

    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(4);
    uc_send_str("/nothere.mzr");
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_read_status_byte(3));
    char *cfg = g_build_filename(s_test_sd_root, "unicard", "ramdisc.cfg", NULL);
    gchar *c = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(cfg, &c, &len, NULL));
    TEST_ASSERT_EQUAL_STRING("/nothere.mzr", c);
    g_free(c);
    g_free(cfg);
}

/* Reset MZ repozitář 0.26 nereseteuje (emu_FS_reset jen emu_QD_init). */
void test_uc3_026_mz_reset_keeps_repo(void)
{
    create_test_file("keep.bin", 10);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01);
    uc_send_str("/keep.bin");
    (void)uc_recv_data();
    TEST_FW_UC3->reset();
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_READ, uc_master_status() & UNICARD_STS_READ);
    TEST_ASSERT_EQUAL_HEX8(1, uc_recv_data());
}

/* Stav ve snapshotu (blok modulu, od E4b qd-lib verze 10) přenese i otevřený soubor a pozici;
 * blok verze 9 (bez stavu stopy QDF druhé mechaniky na konci) a blok verze 8 z 2.0.8
 * (navíc bez RTC a akumulátorů čekání) se načtou také. */
void test_uc3_026_state_roundtrip(void)
{
    /* stav stopy QDF druhé mechaniky na konci bloku od verze 10
     * (unicard_host_qd_aux_track_put(): 2x u64, 2x u8, u16, 2x u8, u16, 2x u8) */
    const unsigned track_len = 8 + 8 + 1 + 1 + 2 + 1 + 1 + 2 + 1 + 1;
    create_test_file("st.bin", 300);
    uc_send_cmd(cmdOPEN);
    uc_send_data(0x01);
    uc_send_str("/st.bin");
    for (int i = 0; i < 7; i++) (void)uc_recv_data();
    GByteArray *blob = g_byte_array_new();
    TEST_FW_UC3->state_save(blob);
    TEST_ASSERT_EQUAL_HEX8(10, blob->data[0]);
    uc_send_cmd(cmdCLOSE);
    TEST_ASSERT_EQUAL_INT(0, TEST_FW_UC3->state_load(blob->data, blob->len));
    TEST_ASSERT_EQUAL_HEX8(7, uc_recv_data());
    /* verze 9: bez stavu stopy QDF na konci */
    blob->data[0] = 9;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, TEST_FW_UC3->state_load(blob->data, blob->len - track_len),
                                  "blok verze 9 se načte");
    TEST_ASSERT_EQUAL_HEX8(7, uc_recv_data());
    /* verze 8: navíc bez RTC (1 + 6 + 8 bajtů) a akumulátorů (4 bajty) */
    blob->data[0] = 8;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, TEST_FW_UC3->state_load(blob->data, blob->len - track_len - 19),
                                  "blok verze 8 (2.0.8) se načte");
    TEST_ASSERT_EQUAL_HEX8(7, uc_recv_data());
    blob->data[0] = 1;
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, TEST_FW_UC3->state_load(blob->data, blob->len),
                                  "blok verze 1 (emulace před E9) se odmítne");
    g_byte_array_unref(blob);
}


/* ================================================================
 * uc3 0.26: jednotky karty v zařízeních emulátoru (E9b)
 * ================================================================ */

/* Úplná cesta v kořeni SD testu (g_free). */
static char *sd_file(const char *rel)
{
    return g_build_filename(s_test_sd_root, rel, NULL);
}

/* Bajt souboru v kořeni SD (-1 = nejde přečíst). */
static int sd_byte(const char *rel, size_t pos)
{
    char *p = sd_file(rel);
    gchar *c = NULL;
    gsize len = 0;
    int v = -1;
    if (g_file_get_contents(p, &c, &len, NULL) && pos < len) v = (uint8_t) c[pos];
    g_free(c);
    g_free(p);
    return v;
}

/* Znovu zapnout kartu (connect po disconnect), stroj podle test_set_fw. */
static void uc3_026_power_cycle(void)
{
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
}

/* RAM disk karty 0.26 (emu_RAMDISC.c 0b8374c): `ramdisc.cfg` při zapnutí karty
 * vloží obraz do MZ-1R18; MZ-1500 má banku na 0A9h; zápis na SD jako karta bez
 * cache: změněná stránka 512 B hned při přístupu na jinou stránku, jinak po 1 s
 * (FRAMES_PER_SECOND snímků) klidu; reset MZ nezapisuje; MOUNT 4 vysune a vloží. */
void test_uc3_026_units_ramdisk(void)
{
    uint8_t img[0x20000];                       /* 128 KB -> maska 1 */
    memset(img, 0x11, sizeof(img));
    char *p = sd_file("RD.MZR");
    TEST_ASSERT_TRUE(g_file_set_contents(p, (const char *) img, sizeof(img), NULL));
    g_free(p);
    p = sd_file("unicard/ramdisc.cfg");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "/RD.MZR", -1, NULL));
    g_free(p);
    uc3_026_power_cycle();

    TEST_ASSERT_NOT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "ramdisc.cfg: MZ-1R18 nese obraz karty");
    TEST_ASSERT_EQUAL_UINT(0x01, (unsigned) ramdisk_std_active ( )->size);
    TEST_ASSERT_EQUAL_UINT(1, (unsigned) ramdisk_std_active ( )->connected);

    /* banka na 0A9h (MZ-1500) */
    TEST_ASSERT_EQUAL_INT(UNICARD_FW_PORT_NO_DATA, unicard_port_write_ex(0x00A9, 0x01));
    TEST_ASSERT_EQUAL_UINT(1, (unsigned) g_ramdisk.std.bank);
    unicard_port_write_ex(0x00A9, 0x00);
    TEST_ASSERT_EQUAL_UINT(0, (unsigned) g_ramdisk.std.bank);

    /* zápis do stránky 0: na SD ještě ne */
    ramdisk_std_write_byte(0x00EB, 0x00);       /* offset 0000h */
    ramdisk_std_write_byte(0x00EA, 0x5A);
    TEST_ASSERT_EQUAL_INT(0x11, sd_byte("RD.MZR", 0));
    /* čtení ze stránky 1: stránka 0 se zapíše hned (emu_RAMDISC_seek) */
    ramdisk_std_write_byte(0x02EB, 0x00);       /* offset 0200h */
    TEST_ASSERT_EQUAL_HEX8(0x11, ramdisk_std_read_byte(0xEA));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x5A, sd_byte("RD.MZR", 0), "přístup na jinou stránku zapíše změněnou stránku");

    /* zápis do stránky 1, pak klid: zapíše se po 1 s (snímky MZ za sekundu) */
    unsigned fps = (unsigned) (GDGCLK_BASE / VIDEO_SCREEN_TICKS);
    ramdisk_std_write_byte(0x02EB, 0x10);
    ramdisk_std_write_byte(0x00EA, 0x66);
    for (unsigned i = 0; i + 1 < fps; i++) ramdisk_on_screen_done();
    TEST_ASSERT_EQUAL_INT(0x11, sd_byte("RD.MZR", 0x210));
    ramdisk_on_screen_done();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x66, sd_byte("RD.MZR", 0x210), "po 1 s klidu je stránka na SD");

    /* reset MZ 0.26 RAM disk nezapisuje (emu_FS_reset jen emu_QD_init) */
    ramdisk_std_write_byte(0x04EB, 0x00);
    ramdisk_std_write_byte(0x00EA, 0x77);
    TEST_FW_UC3->reset();
    TEST_ASSERT_EQUAL_INT(0x11, sd_byte("RD.MZR", 0x400));

    /* MOUNT 4 s prázdnou cestou: cfg pryč, MZ-1R18 zpět uživateli; MOUNT 4 znovu: obraz zpět */
    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(4);
    uc_send_str("");
    TEST_ASSERT_NULL(g_ramdisk.std.ext_filepath);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0x77, sd_byte("RD.MZR", 0x400), "vysunutí obraz zapíše");
    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(4);
    uc_send_str("/RD.MZR");
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_NOT_NULL(g_ramdisk.std.ext_filepath);

    /* odpojení karty: MZ-1R18 zpět uživateli */
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_NULL(g_ramdisk.std.ext_filepath);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
}

/* Quick Disk karty 0.26: na MZ-1500 je na 74h (SW_EMU_QD, emu_QD.c 0b8374c
 * ř. 25-27), vedle vestavěné mechaniky na 0F4h: druhá mechanika emulátoru
 * (qdisk_aux_*), hlavní mechaniky se netýká; MOUNT 5 vysune a vloží, stav SIO
 * a hlavy je v bloku stavu karty, odpojení karty mechaniku vyprázdní. Na
 * MZ-700 (0F4h) obraz z `qd.cfg` nahradí zavaděč. */
void test_uc3_026_units_qd(void)
{
    char *p = sd_file("CARD.MZQ");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "QD", 2, NULL));
    g_free(p);
    p = sd_file("unicard/qd.cfg");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "/CARD.MZQ", -1, NULL));
    g_free(p);

    uc3_026_power_cycle();                       /* MZ-1500 */
    TEST_ASSERT_NULL_MESSAGE(unicard_card_qd_path(), "MZ-1500: hlavní mechaniky se obraz karty netýká");
    TEST_ASSERT_TRUE_MESSAGE(qdisk_aux_is_ready(), "MZ-1500: obraz z qd.cfg ve druhé mechanice (74h)");
    TEST_ASSERT_NOT_NULL(strstr(qdisk_aux_filename(), "CARD.MZQ"));
    /* RR0 kanálu A: DCD (disk vložen) */
    TEST_ASSERT_EQUAL_HEX8(0x08, qdisk_aux_read_byte(QDSIO_ADDR_CTRL_A) & 0x08);
    /* motor (WR5 kanálu B bit 7), čtení dat A: obsah obrazu */
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x05);
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x80);
    TEST_ASSERT_EQUAL_HEX8('Q', qdisk_aux_read_byte(QDSIO_ADDR_DATA_A));
    GByteArray *blob = g_byte_array_new();
    TEST_FW_UC3->state_save(blob);
    TEST_ASSERT_EQUAL_HEX8('D', qdisk_aux_read_byte(QDSIO_ADDR_DATA_A));
    TEST_ASSERT_EQUAL_INT(0, TEST_FW_UC3->state_load(blob->data, blob->len));
    TEST_ASSERT_TRUE(qdisk_aux_is_ready());
    TEST_ASSERT_EQUAL_HEX8_MESSAGE('D', qdisk_aux_read_byte(QDSIO_ADDR_DATA_A),
                                   "snapshot: motor a hlava za prvním bajtem");
    g_byte_array_unref(blob);

    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(5);
    uc_send_str("");
    TEST_ASSERT_FALSE_MESSAGE(qdisk_aux_is_ready(), "MOUNT 5 bez cesty: mechanika prázdná");
    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(5);
    uc_send_str("/CARD.MZQ");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, uc_master_status() & UNICARD_STS_ERROR, "MOUNT 5: obraz se otevře");
    TEST_ASSERT_TRUE(qdisk_aux_is_ready());
    TEST_ASSERT_NULL(unicard_card_qd_path());
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_FALSE_MESSAGE(qdisk_aux_is_ready(), "odpojení karty: mechanika prázdná");
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_TRUE(qdisk_aux_is_ready());

    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    g_mzarch_platform_numeric = 700;
    int saved_check = unicard_get_runtime_check_on_connect();
    unicard_set_runtime_check_on_connect(0);    /* runtime na SD je pro MZ-1500 */
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    unicard_set_runtime_check_on_connect(saved_check);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    TEST_ASSERT_FALSE_MESSAGE(qdisk_aux_is_ready(), "MZ-700: druhá mechanika se nepoužívá");
    TEST_ASSERT_NOT_NULL_MESSAGE(unicard_card_qd_path(), "MZ-700: obraz z qd.cfg");
    TEST_ASSERT_NOT_NULL(strstr(unicard_card_qd_path(), "CARD.MZQ"));
    uc_send_cmd(cmdFDDMOUNT);
    uc_send_data(5);
    uc_send_str("");
    TEST_ASSERT_NULL_MESSAGE(unicard_card_qd_path(), "MZ-700: vysunutí vrátí zavaděč");
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    g_mzarch_platform_numeric = 1500;
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
}

/* Motor Quick Disku karty ve druhé mechanice: zapnout a vypnout (WR5 kanálu B). */
static void uc3_026_qd_motor_cycle(void)
{
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x05);
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x80);
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x05);
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x00);
}

/* Výměna obrazu Quick Disku karty 0.26 (E9d, emu_QD.c 0b8374c emu_QD_reopen,
 * emu_QD_timeout; MZ-1500, druhá mechanika): po vypnutí motoru za CHANGE_TIME s
 * další strana (_A -> _B), zapnutí motoru odpočet zruší, bez další strany se
 * otevře tatáž; poslední řádek unicard.cfg bez CR/LF 0.26 nezpracuje
 * (výchozí 3 s); vzor jen se znakem '_' nebo '-' dva znaky před PRVNÍ tečkou
 * cesty; vypnutá volba qd_auto_change výměnu zastaví i za běhu. */
void test_uc3_026_qd_change(void)
{
    const unsigned fps = (unsigned) (GDGCLK_BASE / VIDEO_SCREEN_TICKS);
    char *p = sd_file("SIDE_A.MZQ");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "A1", 2, NULL));
    g_free(p);
    p = sd_file("SIDE_B.MZQ");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "B1", 2, NULL));
    g_free(p);
    p = sd_file("unicard/qd.cfg");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "/SIDE_A.MZQ", -1, NULL));
    g_free(p);
    p = sd_file("unicard/unicard.cfg");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "QD_CHANGE = 1", -1, NULL));   /* bez konce řádku */
    g_free(p);

    uc3_026_power_cycle();                       /* MZ-1500 */
    TEST_ASSERT_TRUE(qdisk_aux_is_ready());
    TEST_ASSERT_NOT_NULL(strstr(qdisk_aux_filename(), "SIDE_A.MZQ"));

    uc3_026_qd_motor_cycle();
    for (unsigned i = 0; i + 1 < 3 * fps; i++) TEST_FW_UC3->frame();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(qdisk_aux_filename(), "SIDE_A.MZQ"),
                                 "0.26: QD_CHANGE na posledním řádku bez CR/LF neplatí, odpočet 3 s");
    TEST_FW_UC3->frame();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(qdisk_aux_filename(), "SIDE_B.MZQ"), "po 3 s strana B");
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x05);
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x80);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE('B', qdisk_aux_read_byte(QDSIO_ADDR_DATA_A), "strana B se čte od začátku");

    /* zapnutí motoru odpočet zruší; bez SIDE_C.MZQ se znovu otevře SIDE_B.MZQ */
    uc3_026_qd_motor_cycle();
    for (unsigned i = 0; i < fps; i++) TEST_FW_UC3->frame();
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x05);
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x80);
    for (unsigned i = 0; i < 4 * fps; i++) TEST_FW_UC3->frame();
    TEST_ASSERT_NOT_NULL(strstr(qdisk_aux_filename(), "SIDE_B.MZQ"));
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x05);
    qdisk_aux_write_byte(QDSIO_ADDR_CTRL_B, 0x00);
    for (unsigned i = 0; i < 3 * fps; i++) TEST_FW_UC3->frame();
    TEST_ASSERT_TRUE_MESSAGE(qdisk_aux_is_ready(), "bez další strany karta otevře tutéž");
    TEST_ASSERT_NOT_NULL(strstr(qdisk_aux_filename(), "SIDE_B.MZQ"));
    p = sd_file("SIDE_C.MZQ");
    TEST_ASSERT_FALSE(g_file_test(p, G_FILE_TEST_EXISTS));
    g_free(p);

    /* reset MZ (emu_FS_reset -> emu_QD_init): zase qd.cfg; vypnutá volba za běhu */
    TEST_FW_UC3->reset();
    TEST_ASSERT_NOT_NULL(strstr(qdisk_aux_filename(), "SIDE_A.MZQ"));
    uc3_026_qd_motor_cycle();
    unicard_set_qd_auto_change(0);
    for (unsigned i = 0; i < 4 * fps; i++) TEST_FW_UC3->frame();
    unicard_set_qd_auto_change(1);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(qdisk_aux_filename(), "SIDE_A.MZQ"), "qd_auto_change 0: obraz zůstává");

    /* první tečka cesty je v adresáři na indexu 2: vzor nesedí, nic */
    p = sd_file("D.X");
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(p, 0755));
    g_free(p);
    p = sd_file("D.X/SIDE_A.MZQ");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "A1", 2, NULL));
    g_free(p);
    p = sd_file("D.X/SIDE_B.MZQ");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "B1", 2, NULL));
    g_free(p);
    p = sd_file("unicard/qd.cfg");
    TEST_ASSERT_TRUE(g_file_set_contents(p, "/D.X/SIDE_A.MZQ", -1, NULL));
    g_free(p);
    TEST_FW_UC3->reset();
    TEST_ASSERT_NOT_NULL(strstr(qdisk_aux_filename(), "SIDE_A.MZQ"));
    uc3_026_qd_motor_cycle();
    for (unsigned i = 0; i < 4 * fps; i++) TEST_FW_UC3->frame();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(qdisk_aux_filename(), "SIDE_A.MZQ"),
                                 "první tečka cesty rozhoduje: /D.X/... vzor nemá");

    p = sd_file("unicard/unicard.cfg");
    g_unlink(p);
    g_free(p);
    p = sd_file("unicard/qd.cfg");
    g_unlink(p);
    g_free(p);
    uc3_026_power_cycle();
}


/*
 * Otázky "Z" P1 a P2 pro 0.26 (emu_MZFREPO.c 0b8374c): INTCALLER 1 B
 * (mzint_getFLAG, tady 00h, ř. 2054); bajt 2 stavu: s chybou vždy 0 (kódy
 * chyb 0.26 nemá, ř. 2487), jinak zbývající bajty parametrů nebo výstupu,
 * otevřený adresář nebo soubor filebuf_count, jinak 0; SEEK s režimem nad 3
 * skončí chybou bez kódu a bez FRESULT, bez souboru FR_INVALID_OBJECT (ř. 965).
 */
void test_unicard_026_p1_p2_status(void)
{
    uc_send_cmd(cmdINTCALLER);
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_DOUTRQ, uc_master_status() & UNICARD_STS_DOUTRQ);
    TEST_ASSERT_EQUAL_UINT8(1, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_HEX8(0x00, uc_recv_data());

    uc_send_cmd(cmdSEEK);
    TEST_ASSERT_EQUAL_UINT8(255, uc_read_status_byte(2));
    uc_send_data(4);
    uc_send_data(0);
    TEST_ASSERT_EQUAL_UINT8(253, uc_read_status_byte(2));
    uc_send_data(0);
    uc_send_data(0);
    uc_send_data(0);
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_UINT8(0, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_UINT8(0, uc_read_status_byte(3));

    uc_seek(0, 10);         /* bez souboru */
    TEST_ASSERT_EQUAL_HEX8(UNICARD_STS_ERROR, uc_master_status() & UNICARD_STS_ERROR);
    TEST_ASSERT_EQUAL_UINT8(0, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_UINT8(9, uc_read_status_byte(3));     /* FR_INVALID_OBJECT */

    uc_send_cmd(cmdSTAT);   /* chyba FatFs: bajt 2 = 0, FRESULT v bajtu 3 */
    uc_send_str("NONE.TXT");
    TEST_ASSERT_EQUAL_UINT8(0, uc_read_status_byte(2));
    TEST_ASSERT_EQUAL_UINT8(4, uc_read_status_byte(3));     /* FR_NO_FILE */

    uc_send_cmd(cmdGETFREE);
    (void) uc_recv_data();
    TEST_ASSERT_EQUAL_UINT8(7, uc_read_status_byte(2));
    uc_send_cmd(0x04);      /* STORNO */
    TEST_ASSERT_EQUAL_UINT8(0, uc_read_status_byte(2));
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_unicard_setup_creates_sd_structure);
    RUN_TEST(test_unicard_runtime_check_no_dir_opens_dialog);
    RUN_TEST(test_unicard_qd_loader_firmwares_unchanged);
    RUN_TEST(test_unicard_state_roundtrip_qd_firmwares);
    RUN_TEST(test_unicard_smoke_cmdRESET);
    RUN_TEST(test_uc3_026_rev_text);
    RUN_TEST(test_uc3_026_rev_first_after_start);
    RUN_TEST(test_uc3_026_rev_after_tell);
    RUN_TEST(test_uc3_026_revd);
    RUN_TEST(test_uc3_026_rev2_commands_unknown);
    RUN_TEST(test_uc3_026_status_after_error);
    RUN_TEST(test_uc3_026_stat_name_residue);
    RUN_TEST(test_uc3_026_readdir_residue_after_filelist);
    RUN_TEST(test_uc3_026_open_does_not_close_previous);
    RUN_TEST(test_uc3_026_write_only_first_page);
    RUN_TEST(test_uc3_026_write_readonly_no_error);
    RUN_TEST(test_uc3_026_fast_read_path);
    RUN_TEST(test_uc3_026_mirror_ports);
    RUN_TEST(test_uc3_026_mount);
    RUN_TEST(test_uc3_026_mz_reset_keeps_repo);
    RUN_TEST(test_uc3_026_state_roundtrip);
    RUN_TEST(test_uc3_026_units_ramdisk);
    RUN_TEST(test_uc3_026_units_qd);
    RUN_TEST(test_uc3_026_qd_change);
    RUN_TEST(test_unicard_smoke_cmdREV);
    RUN_TEST(test_unicard_smoke_cmdGETCWD);
    RUN_TEST(test_unicard_cmdGETCWD_subdir_single_slash);
    RUN_TEST(test_unicard_cmdMOUNT_invalid_unit);
    RUN_TEST(test_unicard_uc1_fdd_owner);
    RUN_TEST(test_unicard_uc3_026_failed_mount_gives_back);
    RUN_TEST(test_unicard_uc3_026_bad_card_image_gives_back);
    RUN_TEST(test_unicard_uc1_bad_card_image_gives_back);
    RUN_TEST(test_unicard_parser_BS_via_cmdOPEN);
    RUN_TEST(test_unicard_parser_BS_open_existing);
    RUN_TEST(test_unicard_cmdSIZE);
    RUN_TEST(test_unicard_cmdTELL);
    RUN_TEST(test_unicard_cmdSTAT_file);
    RUN_TEST(test_unicard_cmdSTAT_dir);
    RUN_TEST(test_unicard_cmdSTAT_missing);
    RUN_TEST(test_unicard_cmdGETFREE);
    RUN_TEST(test_unicard_cmdSEEK_set);
    RUN_TEST(test_unicard_cmdSEEK_end);
    RUN_TEST(test_unicard_cmdSEEK_rel);
    RUN_TEST(test_unicard_cmdSEEK_no_file);
    RUN_TEST(test_unicard_write_create_new);
    RUN_TEST(test_unicard_hostfs_write_reserve);
    RUN_TEST(test_unicard_hostfs_reserve_gap_and_truncate);
    RUN_TEST(test_unicard_hostfs_reserve_budget);
    RUN_TEST(test_unicard_hostfs_eof_while_writing);
    RUN_TEST(test_unicard_uc1_eof_by_position);
    RUN_TEST(test_unicard_write_existing_FA_WRITE);
    RUN_TEST(test_unicard_write_FA_CREATE_ALWAYS_new);
    RUN_TEST(test_unicard_write_FA_CREATE_ALWAYS_truncate);
    RUN_TEST(test_unicard_write_FA_OPEN_ALWAYS_existing_preserves);
    RUN_TEST(test_unicard_write_FA_OPEN_ALWAYS_creates_new);
    RUN_TEST(test_unicard_cmdTRUNC);
    RUN_TEST(test_unicard_cmdSYNC);
    RUN_TEST(test_unicard_cmdMKDIR);
    RUN_TEST(test_unicard_cmdMKDIR_exists);
    RUN_TEST(test_unicard_cmdUNLINK_file);
    RUN_TEST(test_unicard_cmdUNLINK_missing);
    RUN_TEST(test_unicard_cmdRENAME);
    RUN_TEST(test_unicard_cmdCHMOD_noop);
    RUN_TEST(test_unicard_cmdCHMOD_missing);
    RUN_TEST(test_unicard_cmdUTIME);
    RUN_TEST(test_unicard_cmdUTIME_missing);
    RUN_TEST(test_uc1_rtc_set);
    RUN_TEST(test_uc1_chdir_to_file);
    RUN_TEST(test_unicard_026_p1_p2_status);
    RUN_TEST(test_unicard_cmdREADDIR);
    RUN_TEST(test_unicard_cmdREADDIR_dir_attribute);

    /* FatFS 8.3 SFN alias generátor (unicard_sfn). */
    RUN_TEST(test_unicard_sfn_lossy_long_name);
    RUN_TEST(test_unicard_sfn_uc3_pure_83_uppercase_filled);
    RUN_TEST(test_unicard_sfn_83_lowercase_uppercased);
    RUN_TEST(test_unicard_sfn_space_in_name);
    RUN_TEST(test_unicard_sfn_long_base);
    RUN_TEST(test_unicard_sfn_collision_numbering);
    RUN_TEST(test_unicard_sfn_uc1_pure_83_filled);
    RUN_TEST(test_unicard_sfn_uc1_lowercase_preserved);
    RUN_TEST(test_unicard_sfn_uc1_mixed_uppercased);
    RUN_TEST(test_unicard_sfn_uc1_lossy);
    RUN_TEST(test_unicard_sfn_has_lfn_flag);
    RUN_TEST(test_unicard_cmdSTAT_sfn_alias);
    RUN_TEST(test_unicard_cmdREADDIR_sfn_alias);
    RUN_TEST(test_unicard_cmdREADDIR_uc3_lfn_always);
    RUN_TEST(test_unicard_cmdREADDIR_uc1_lfn_conditional);
    RUN_TEST(test_unicard_cmdREADDIR_uc1_dotdot);
    RUN_TEST(test_unicard_uc1_list_sorted_by_name);

    /* SD jail (directory traversal protection). */
    RUN_TEST(test_unicard_jail_basic_paths);
    RUN_TEST(test_unicard_jail_escape_blocked);
    RUN_TEST(test_unicard_jail_dot_segments);
    RUN_TEST(test_unicard_jail_backslash_traversal);
    RUN_TEST(test_unicard_jail_via_cmdSTAT);

    /* R/O režim emulované SD karty. */
    RUN_TEST(test_unicard_readonly_default_off);
    RUN_TEST(test_unicard_readonly_blocks_write);
    RUN_TEST(test_unicard_readonly_blocks_mkdir);
    RUN_TEST(test_unicard_readonly_blocks_unlink);
    RUN_TEST(test_unicard_readonly_blocks_rename);
    RUN_TEST(test_unicard_readonly_blocks_truncate);
    RUN_TEST(test_unicard_readonly_persists_session);
    RUN_TEST(test_unicard_readonly_allows_read);

    int result = UNITY_END();

    mztest_teardown();
    return result;
}
