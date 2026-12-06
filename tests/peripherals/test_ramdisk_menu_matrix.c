/**
 * @file test_ramdisk_menu_matrix.c
 * @brief RAM disk MZ-1R18: matice přechodů menu a overlay karty (E23).
 *
 * Posloupnost operací obsahuje každou uspořádanou dvojici operací za sebou
 * (Eulerův tah úplného grafu se smyčkami, 13 operací, 170 kroků). Média:
 * uživatelská záloha SRAM 1 MiB s výplní 11h a obraz karty 128 KiB s výplní
 * 42h. Operace: zápis programu MZ (porty 0E9h, 0EBh, 0EAh), menu Not
 * Connected, menu MZ-1R18, menu Type (SRAM <-> STD; typ ROM od plánu R1 není), menu Size
 * (1M <-> 64K; obě jako menu bez odpojení), připojení a odpojení overlay
 * karty, overlay typu ROM, Read-only SD nad overlay (discard), uložení jako
 * při ukončení (ramdisk_std_save()), Pezik 0E8h z menu, uložení, které
 * selže (záloha jen pro čtení), a neúspěšné připojení obrazu karty.
 *
 * Po Eulerově tahu následuje deterministická náhodná procházka (1500
 * kroků, semínko 23), protože tah sám drží menu Type a Size většinu kroků
 * v odpojeném stavu.
 *
 * Model drží přesný obsah obou souborů a paměti uživatele (délka, bajt 0,
 * výplň do 64 KiB a za 64 KiB). Po každém kroku: soubor uživatele má
 * přesně obsah modelu (délka a SHA-256; bajt 0 zapsal program nebo je
 * výchozí), obraz karty totéž, připojení, typ a geometrie uživatele,
 * Pezik 0E8h a na sběrnici aktivní médium (počet bank a bajt 0). Zmenšení
 * zálohy menu Size je volba uživatele (E23b, nepatří k invariantu 1).
 *
 * Do E23b (2ed3dd1f6) volala operace Type a Size menu s odpojením všeho
 * (jinak než skutečné menu) a model STD po odpojení paměti nesouhlasil;
 * na tom stavu prošla jen díky pořadí kroků.
 *
 * Test se přeloží i proti stavu před E23 (9fada9358): bez makra
 * RAMDISK_TEST_USER_CONNECTED čte nastavení uživatele přes
 * ramdisk_std_user_config() a aktivní geometrii z g_ramdisk.std. Tam selže
 * na N08 (menu MZ-1R18 za overlay vrátí uživateli geometrii karty).
 */

#include "mztest.h"

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "device_request.h"
#include "replay.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/ramdisk_request.h"

#ifdef RAMDISK_TEST_USER_CONNECTED
/** @brief Uživatelské nastavení (E23: vlastní médium). */
#define U_CONN() ((int) g_ramdisk.std.user.connected)
/** @brief Typ uživatelského média. */
#define U_TYPE() ((int) g_ramdisk.std.user.type)
/** @brief Maska bank uživatelského média. */
#define U_SIZE() ((int) g_ramdisk.std.user.size)
/** @brief Maska bank aktivního média (sběrnice). */
#define A_SIZE() ((int) ramdisk_std_active()->size)
/** @brief 1 = na sběrnici je MZ-1R18. */
#define A_CONN() ((int) ramdisk_std_active()->connected)
#else
/**
 * @brief Uživatelské nastavení před E23 (připnuté hodnoty INI).
 * @param which 0 = připojení, 1 = typ, 2 = maska bank.
 * @return Požadovaná hodnota.
 */
static int old_user(int which)
{
    int c = 0;
    en_RAMDISK_TYPE t = RAMDISK_TYPE_STD;
    en_RAMDISK_BANKMASK s = RAMDISK_SIZE_64;
    ramdisk_std_user_config(&c, &t, &s);
    return which == 0 ? c : (which == 1 ? (int) t : (int) s);
}
/** @brief Připojení uživatele (před E23). */
#define U_CONN() old_user(0)
/** @brief Typ uživatele (před E23). */
#define U_TYPE() old_user(1)
/** @brief Maska bank uživatele (před E23). */
#define U_SIZE() old_user(2)
/** @brief Maska bank na sběrnici (před E23: jediné médium). */
#define A_SIZE() ((int) g_ramdisk.std.size)
/** @brief 1 = na sběrnici je MZ-1R18 (před E23). */
#define A_CONN() ((int) g_ramdisk.std.connected)
#endif

/** @brief Velikost první banky (64 KiB): hranice výplní obsahu. */
#define BANK_LEN (64u * 1024u)
/** @brief Délka uživatelské zálohy na začátku (SRAM 1 MiB). */
#define USER_LEN (1024u * 1024u)
/** @brief Délka obrazu karty (2 banky). */
#define CARD_LEN (128u * 1024u)
/** @brief Výplň uživatelské zálohy. */
#define USER_FILL 0x11
/** @brief Výplň obrazu karty. */
#define CARD_FILL 0x42
/** @brief Počet operací matice. */
#define N_OPS 13
/** @brief Kroků náhodné procházky po Eulerově tahu. */
#define RANDOM_STEPS 1500

/** @brief Jména operací (pořadí = index v op_run()). */
static const char *const s_op_names[N_OPS] = {
    "write", "menu_disconnect", "menu_connect", "menu_type", "menu_size",
    "overlay_attach", "overlay_detach", "exit_save", "pezik_e8",
    "overlay_attach_rom", "overlay_ro_sd", "save_fail", "attach_fail",
};

/**
 * @brief Obsah média nebo souboru: bajt 0, výplň zbytku první banky a výplň za ní.
 *
 * Invariant: `len` je násobek 64 KiB (nebo 0 = paměť uvolněná).
 */
typedef struct {
    gsize len;      /**< Délka v bajtech. */
    guint8 b0;      /**< Bajt 0 (jediný, který program mění). */
    guint8 head;    /**< Výplň bajtů 1 až 65535. */
    guint8 tail;    /**< Výplň od 65536 do konce. */
} st_CONTENT;

/**
 * @brief Model médií.
 *
 * `*_hist` jsou bitové mapy hodnot bajtu 0, které do daného média kdy
 * zapsal program (a výchozí výplň): soubor smí mít jen bajt 0 z historie.
 */
typedef struct {
    int user_conn;          /**< Uživatelský MZ-1R18 připojený. */
    int user_type;          /**< Typ uživatele (RAMDISK_TYPE_SRAM / _STD / _ROM). */
    int user_size;          /**< Maska bank uživatele (RAMDISK_SIZE_1M / _64). */
    st_CONTENT user_mem;    /**< Paměť uživatele (`len` 0 = uvolněná). */
    st_CONTENT user_file;   /**< Záloha uživatele. */
    int overlay;            /**< Overlay karty připojený. */
    int overlay_rom;        /**< Overlay typu ROM (zápis programu bez účinku, neukládá se). */
    int overlay_discard;    /**< Read-only SD nad overlay: neukládá se (do odpojení). */
    guint8 card_mem;        /**< Bajt 0 overlay v paměti. */
    guint8 card_file;       /**< Bajt 0 obrazu karty v souboru. */
    int pezik;              /**< Pezik 0E8h připojený. */
    guint8 user_hist[32];   /**< Bitová mapa hodnot zapsaných do uživatele. */
    guint8 card_hist[32];   /**< Bitová mapa hodnot zapsaných do overlay. */
    guint8 next;            /**< Další zapisovaná hodnota. */
} st_MODEL;

/** @brief Model běhu. */
static st_MODEL s_m;
/** @brief Cesta uživatelské zálohy. */
static char *s_user = NULL;
/** @brief Cesta obrazu karty. */
static char *s_card = NULL;
/** @brief Cesta, kterou nejde otevřít (neúspěšné připojení obrazu). */
static char *s_missing = NULL;
/** @brief Popis kroku pro hlášení chyb. */
static char s_step[96];


/** @brief Nastaví bit hodnoty @p v v mapě @p h. */
static void hist_add(guint8 *h, guint8 v)
{
    h[v >> 3] |= (guint8) (1u << (v & 7));
}


/** @brief SHA-256 obsahu @p c; volající uvolní g_free(). */
static gchar *content_sha(const st_CONTENT *c)
{
    guint8 *buf = g_malloc(c->len);
    memset(buf, c->head, c->len < BANK_LEN ? c->len : BANK_LEN);
    if (c->len > BANK_LEN) memset(buf + BANK_LEN, c->tail, c->len - BANK_LEN);
    buf[0] = c->b0;
    gchar *sha = g_compute_checksum_for_data(G_CHECKSUM_SHA256, buf, c->len);
    g_free(buf);
    return sha;
}


/**
 * @brief Ověří soubor: přesně obsah @p want a bajt 0 z historie @p hist.
 * @param path Soubor.
 * @param name Jméno média pro hlášení.
 * @param want Očekávaný obsah.
 * @param hist Bitová mapa povolených hodnot bajtu 0.
 */
static void check_file(const char *path, const char *name, const st_CONTENT *want, const guint8 *hist)
{
    gchar *data = NULL;
    gsize got = 0;
    char msg[224];
    snprintf(msg, sizeof(msg), "%s: %s file", s_step, name);
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &got, NULL), msg);
    snprintf(msg, sizeof(msg), "%s: %s file length", s_step, name);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(want->len, got, msg);
    snprintf(msg, sizeof(msg), "%s: %s file byte 0 %02Xh was not written to this medium", s_step, name,
             (guint8) data[0]);
    TEST_ASSERT_TRUE_MESSAGE(hist[(guint8) data[0] >> 3] & (1u << ((guint8) data[0] & 7)), msg);
    gchar *sha = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (const guchar *) data, got);
    gchar *exp = content_sha(want);
    snprintf(msg, sizeof(msg), "%s: %s file SHA-256 %.12s differs from the model (byte 0 %02Xh, expected %02Xh, "
             "fill %02Xh / %02Xh)", s_step, name, sha, (guint8) data[0], want->b0, want->head, want->tail);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(exp, sha, msg);
    g_free(exp);
    g_free(sha);
    g_free(data);
}


/** @brief Přečte bajt 0 banky 0 přes porty MZ-1R18 (volat jen s RAMDISK_TEST_STD_CONNECTED). */
static guint8 bus_byte0(void)
{
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    return ramdisk_std_read_byte(0xEA);
}


/** @brief Invarianty po kroku. */
static void verify(void)
{
    char msg[160];
    st_CONTENT card = { CARD_LEN, s_m.card_file, CARD_FILL, CARD_FILL };
    check_file(s_user, "user", &s_m.user_file, s_m.user_hist);
    check_file(s_card, "card", &card, s_m.card_hist);
    snprintf(msg, sizeof(msg), "%s: user connected", s_step);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_m.user_conn, U_CONN(), msg);
    snprintf(msg, sizeof(msg), "%s: user type", s_step);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_m.user_type, U_TYPE(), msg);
    snprintf(msg, sizeof(msg), "%s: user size (bank mask)", s_step);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_m.user_size, U_SIZE(), msg);
    snprintf(msg, sizeof(msg), "%s: Pezik 0E8h connected", s_step);
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_m.pezik, g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected ? 1 : 0, msg);
    int bus = s_m.overlay || s_m.user_conn;
    snprintf(msg, sizeof(msg), "%s: MZ-1R18 on the bus", s_step);
    TEST_ASSERT_EQUAL_INT_MESSAGE(bus, A_CONN() ? 1 : 0, msg);
    if (!bus) return;
    snprintf(msg, sizeof(msg), "%s: active bank mask (%s)", s_step, s_m.overlay ? "card" : "user");
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_m.overlay ? 0x01 : s_m.user_size, A_SIZE(), msg);
    snprintf(msg, sizeof(msg), "%s: byte 0 of the active medium (%s)", s_step, s_m.overlay ? "card" : "user");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(s_m.overlay ? s_m.card_mem : s_m.user_mem.b0, bus_byte0(), msg);
}


/** @brief Provede požadavek z menu a ověří rc 0. */
static void poll_ok(void)
{
    st_DEVICE_REQ_RESULT res;
    device_request_poll();
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, res.rc, s_step);
}


/** @brief Délka média s maskou bank @p size. */
static gsize size_len(int size)
{
    return ((gsize) size + 1) * BANK_LEN;
}


/** @brief Model ramdisk_std_user_save(): připojená SRAM se zapíše do zálohy (soubor = paměť). */
static void model_user_save(void)
{
    if (s_m.user_conn && s_m.user_type == RAMDISK_TYPE_SRAM && s_m.user_mem.len) s_m.user_file = s_m.user_mem;
}


/** @brief Model ramdisk_std_disconnect(): uložit, paměť uvolnit. */
static void model_user_disconnect(void)
{
    model_user_save();
    s_m.user_conn = 0;
    s_m.user_mem.len = 0;
}


/** @brief Model ramdisk_std_init() s connect = 1, typem @p type a maskou @p size (bez Peziku 0E8h). */
static void model_user_connect(int type, int size)
{
    model_user_save();
    gsize need = size_len(size);
    if (!s_m.user_mem.len) {
        /* nová paměť: celá FFh */
        st_CONTENT ff = { need, 0xFF, 0xFF, 0xFF };
        s_m.user_mem = ff;
    } else if (need > s_m.user_mem.len) {
        /* zvětšení z 64 KiB: za první bankou FFh */
        s_m.user_mem.tail = 0xFF;
    }
    s_m.user_mem.len = need;
    if (type & RAMDISK_IS_IN_FILE) {
        /* záloha načtena v délce min(soubor, médium); zbytek paměti zůstane */
        s_m.user_mem.b0 = s_m.user_file.b0;
        s_m.user_mem.head = s_m.user_file.head;
        if (need > BANK_LEN && s_m.user_file.len > BANK_LEN) s_m.user_mem.tail = s_m.user_file.tail;
    }
    s_m.user_type = type;
    s_m.user_size = size;
    s_m.user_conn = 1;
}


/** @brief Model uložení overlay (ramdisk_std_save_external()). */
static void model_card_save(void)
{
    if (s_m.overlay && !s_m.overlay_rom && !s_m.overlay_discard) s_m.card_file = s_m.card_mem;
}


/** @brief Model připojení overlay: dosavadní se uloží, nový se načte. */
static void model_card_attach(int rom)
{
    s_m.overlay = 1;
    s_m.overlay_rom = rom;
    s_m.overlay_discard = 0;
    s_m.card_mem = s_m.card_file;
}


/** @brief Model odpojení overlay s uložením. */
static void model_card_detach(void)
{
    model_card_save();
    s_m.overlay = 0;
    s_m.overlay_rom = 0;
    s_m.overlay_discard = 0;
}


/** @brief Provede operaci @p op a promítne ji do modelu. */
static void op_run(int op)
{
    switch (op) {
        case 0: { /* write */
            guint8 v = s_m.next;
            s_m.next = (guint8) (0x60 + ((s_m.next - 0x60 + 1) % 0x90));
            /* jako sběrnice (mz*_iorq.c): porty jen s RAMDISK_TEST_STD_CONNECTED */
            if (RAMDISK_TEST_STD_CONNECTED) {
                ramdisk_std_write_byte(0xE9, 0);
                ramdisk_std_write_byte(0xEB, 0);
                ramdisk_std_write_byte(0xEA, v);
            }
            if (s_m.overlay) {
                if (!s_m.overlay_rom) {
                    s_m.card_mem = v;
                    hist_add(s_m.card_hist, v);
                }
            } else if (s_m.user_conn && s_m.user_type != RAMDISK_TYPE_ROM) {
                s_m.user_mem.b0 = v;
                hist_add(s_m.user_hist, v);
            }
            break;
        }
        case 1: /* menu Not Connected (odpojí i Pezik) */
            ramdisk_request_disconnect_all();
            poll_ok();
            s_m.pezik = 0;
            model_user_disconnect();
            break;
        case 2: /* menu MZ-1R18 (odpojí vše a připojí typ a velikost uživatele) */
            ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
            poll_ok();
            s_m.pezik = 0;
            model_user_disconnect();
            model_user_connect(s_m.user_type, s_m.user_size);
            break;
        case 3: { /* menu Type (jen s připojeným uživatelem, jako menu) */
            if (!s_m.user_conn) break;
            /* typ ROM menu nenabízí (nahradil ho ROM Disk, plán R1) */
            int t = s_m.user_type == RAMDISK_TYPE_SRAM ? RAMDISK_TYPE_STD : RAMDISK_TYPE_SRAM;
            ramdisk_request_std_set(t, RAMDISK_REQUEST_KEEP, NULL, false);
            poll_ok();
            model_user_connect(t, s_m.user_size);
            break;
        }
        case 4: { /* menu Size 1M <-> 64K (jen s připojeným uživatelem) */
            if (!s_m.user_conn) break;
            int z = s_m.user_size == RAMDISK_SIZE_1M ? RAMDISK_SIZE_64 : RAMDISK_SIZE_1M;
            ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, z, NULL, false);
            poll_ok();
            model_user_connect(s_m.user_type, z);
            break;
        }
        case 5: /* overlay karty připojit */
        case 9: /* overlay karty typu ROM */
            if (s_m.pezik) {
                TEST_ASSERT_EQUAL_INT_MESSAGE(0, ramdisk_std_attach_external(s_card, 0x01, op == 9), s_step);
            } else if (!s_m.overlay) {
                TEST_ASSERT_EQUAL_INT_MESSAGE(1, ramdisk_std_attach_external(s_card, 0x01, op == 9), s_step);
                model_card_attach(op == 9);
            }
            break;
        case 6: /* overlay karty odpojit (s uložením) */
            if (s_m.overlay) {
                TEST_ASSERT_EQUAL_INT_MESSAGE(1, ramdisk_std_detach_external(), s_step);
                model_card_detach();
            }
            break;
        case 7: /* uložení jako při ukončení */
            ramdisk_std_save();
            model_user_save();
            model_card_save();
            break;
        case 8: /* menu Pezik 0E8h: overlay ustoupí, uživatel se odpojí */
            ramdisk_request_pezik_connect(RAMDISK_PEZIK_E8);
            poll_ok();
            if (s_m.overlay) model_card_detach();
            model_user_disconnect();
            s_m.pezik = 1;
            break;
        case 10: /* Read-only SD nad overlay (do odpojení) */
            ramdisk_std_set_external_discard(1);
            if (s_m.overlay) s_m.overlay_discard = 1;
            break;
        case 11: /* uložení, které selže: záloha uživatele jen pro čtení */
            TEST_ASSERT_EQUAL_INT(0, g_chmod(s_user, 0444));
            ramdisk_std_save();
            TEST_ASSERT_EQUAL_INT(0, g_chmod(s_user, 0644));
            model_card_save();
            break;
        default: /* neúspěšné připojení obrazu: dosavadní overlay se uloží a zůstane */
            TEST_ASSERT_EQUAL_INT_MESSAGE(0, ramdisk_std_attach_external(s_missing, 0x01, 0), s_step);
            if (!s_m.pezik) model_card_save();
            break;
    }
}


/** @brief Eulerův tah: posloupnost @p n * @p n + 1 indexů s každou dvojicí (i, j) právě jednou za sebou. */
static int euler(int n, int *out)
{
    int next[N_OPS];
    int stack[N_OPS * N_OPS + 2];
    int sp = 0, len = 0;
    for (int i = 0; i < n; i++) next[i] = n - 1;
    stack[sp++] = 0;
    while (sp) {
        int v = stack[sp - 1];
        if (next[v] >= 0) stack[sp++] = next[v]--;
        else out[len++] = stack[--sp];
    }
    for (int i = 0; i < len / 2; i++) {
        int t = out[i];
        out[i] = out[len - 1 - i];
        out[len - 1 - i] = t;
    }
    return len;
}


/** @brief Před testem: bez požadavků, bez overlay, všechny RAM disky odpojené, Pezik bez záloh. */
void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].backuped = PEZIK_BACKUPED_NO;
    g_ramdisk.pezik[RAMDISK_PEZIK_68].backuped = PEZIK_BACKUPED_NO;
}

/** @brief Po testu: overlay a RAM disky odpojit, frontu požadavků vyprázdnit. */
void tearDown(void)
{
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    device_request_clear();
}


/**
 * @brief Matice přechodů menu, Peziku a overlay: přesný obsah obou souborů a aktivní médium po každém kroku.
 */
void test_menu_overlay_matrix(void)
{
    char *dir = g_dir_make_tmp("mztest-rdmatrix-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    s_user = g_build_filename(dir, "user.dat", NULL);
    s_card = g_build_filename(dir, "RD.MZR", NULL);
    s_missing = g_build_filename(dir, "MISSING.MZR", NULL);
    guint8 *buf = g_malloc(USER_LEN);
    memset(buf, USER_FILL, USER_LEN);
    TEST_ASSERT_TRUE(g_file_set_contents(s_user, (const gchar *) buf, USER_LEN, NULL));
    memset(buf, CARD_FILL, CARD_LEN);
    TEST_ASSERT_TRUE(g_file_set_contents(s_card, (const gchar *) buf, CARD_LEN, NULL));
    g_free(buf);

    memset(&s_m, 0, sizeof(s_m));
    s_m.user_conn = 1;
    s_m.user_type = RAMDISK_TYPE_SRAM;
    s_m.user_size = RAMDISK_SIZE_1M;
    st_CONTENT user0 = { USER_LEN, USER_FILL, USER_FILL, USER_FILL };
    s_m.user_mem = s_m.user_file = user0;
    s_m.card_mem = s_m.card_file = CARD_FILL;
    hist_add(s_m.user_hist, USER_FILL);
    hist_add(s_m.card_hist, CARD_FILL);
    s_m.next = 0x60;
    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, s_user);
    snprintf(s_step, sizeof(s_step), "start");
    verify();

    int seq[N_OPS * N_OPS + 1];
    int len = euler(N_OPS, seq);
    TEST_ASSERT_EQUAL_INT(N_OPS * N_OPS + 1, len);
    for (int i = 0; i < len; i++) {
        snprintf(s_step, sizeof(s_step), "step %d (%s -> %s)", i, i ? s_op_names[seq[i - 1]] : "-",
                 s_op_names[seq[i]]);
        op_run(seq[i]);
        verify();
    }

    /* Eulerův tah pokryje dvojice operací, ale stavy jen v jednom pořadí
     * (Pezik a odpojený uživatel drží menu Type a Size většinu kroků mimo
     * hru): dál deterministická náhodná procházka se stejnými kontrolami */
    GRand *rnd = g_rand_new_with_seed(23);
    int prev = seq[len - 1];
    for (int i = 0; i < RANDOM_STEPS; i++) {
        int op = (int) g_rand_int_range(rnd, 0, N_OPS);
        snprintf(s_step, sizeof(s_step), "random %d (%s -> %s)", i, s_op_names[prev], s_op_names[op]);
        op_run(op);
        verify();
        prev = op;
    }
    g_rand_free(rnd);

    /* konec: obě média uložit, soubory musí mít přesně poslední obsah */
    snprintf(s_step, sizeof(s_step), "final save");
    op_run(6);
    op_run(1);
    verify();

    g_remove(s_user);
    g_remove(s_card);
    g_rmdir(dir);
    g_free(s_missing);
    g_free(s_card);
    g_free(s_user);
    g_free(dir);
    s_user = s_card = s_missing = NULL;
}


/**
 * @brief Vstup testu (mztest).
 * @param argc Počet argumentů (mztest_parse_args()).
 * @param argv Argumenty.
 * @return Počet selhaných testů Unity.
 */
int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_menu_overlay_matrix);
    int result = UNITY_END();

    mztest_teardown();
    return result;
}
