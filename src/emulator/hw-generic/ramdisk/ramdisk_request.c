/**
 * @file ramdisk_request.c
 * @brief Zásahy GUI do RAM disků přes emu vlákno (kontrakt v ramdisk_request.h).
 *
 * Argumenty zásahu (st_DEVICE_REQ_ARGS) podle zásahu, viz komentář u
 * každé funkce provedení.
 *
 * Zásah, který ukládá, má dvě fáze (E26c): nejdřív uloží všechna média,
 * kterých se dotkne, a když některé uložení selže, odmítne se bez změny;
 * teprve pak mění stav, už bez dalšího ukládání (funkce `*_presaved`).
 * Mezi fázemi program nic nezapíše (týž krok emu vlákna), takže uložená
 * data platí. Která média který zásah ukládá, říká komentář u jeho funkce.
 *
 * Odmítnutí kvůli neuložitelné záloze (ramdisk_request_refuse_unsaved())
 * GUI ukáže jako dialog s volbou "... without saving"; zopakování zásahu
 * s výslovným zahozením (device_request_submit_discard()) běží v režimu
 * media_unsaved_discard_begin(): co jde uložit, uloží se; zahodí se jen
 * paměť médií, která uživatel v dialogu viděl. Další médium, které uložit
 * nejde, zásah znovu odmítne s novým dialogem (media_unsaved.h, M1b).
 *
 * Cesta se do ramdisk_std_init() / ramdisk_pezik_init_presaved() předává
 * jako kopie z argumentů: obě funkce realokují vlastní `filepath`, takže
 * dřívější předání `g_ramdisk.*.filepath` samotného by mohlo číst
 * uvolněnou paměť.
 */

#include <stdio.h>
#include <string.h>

#include "ramdisk.h"
#if MZARCH == 800
#include "rrd.h"
#endif
#include "ramdisk_request.h"
#include "device_request.h"
#include "baseui/baseui.h"
#include "i18n.h"


/**
 * @brief Odmítne zásah, který by z média RAM disku udělal druhého zapisovatele souboru (E25b).
 *
 * RAM disk ochranu proti zápisu nemá, takže by zápisy programu tiše
 * zůstaly jen v paměti; volba se proto odmítne celá a ohlásí zprávou.
 * @param w Médium, které by soubor převzalo.
 * @param path Cesta jako v nastavení (NULL nebo "" = bez souboru).
 * @param ignore_mask Média, která zásah stejně odpojí (RAMDISK_WRITER_BIT()).
 * @return 1 = soubor zapisuje jiné médium (zpráva ukázaná), 0 = volný.
 */
static int ramdisk_request_refuse_shared(en_RAMDISK_WRITER w, const char *path, unsigned ignore_mask)
{
    if (!ramdisk_writer_conflict(w, path, ignore_mask)) return 0;
    baseui_show_message_tr(1, N_("Another medium already writes to the file %s, so it was not used."), path);
    return 1;
}


/**
 * @brief Odmítne zásah kvůli neúspěšnému uložení zálohy (E26b R2).
 *
 * Podrobnost chyby (soubor, errno) už ohlásil zápis (baseui_error())
 * a zapsal ji jako poslední selhání uložení (media_unsaved_note()). Místo
 * okna se zprávou ukáže GUI dialog s volbou "... without saving"
 * (device_request_refuse_unsaved()); nic se nezměnilo.
 * @param action Odmítnutý zásah (odpojení, změna nastavení).
 * @return -1 (výsledek zásahu).
 */
static int ramdisk_request_refuse_unsaved(en_MEDIA_UNSAVED_ACTION action)
{
    fprintf(stderr, "RAM disk: not changed, its memory could not be saved to the backup file\n");
    device_request_refuse_unsaved(action);
    return -1;
}


/**
 * @brief Ohlásí zásah odmítnutý kvůli nové záloze, která nejde přečíst (E27 N19).
 *
 * Soubor existuje, ale nejde otevřít nebo přečíst (zamčený, bez práva
 * čtení); podrobnost ohlásil ramdisk_backup_preload(). Připojení s pamětí
 * FFh by zálohu při příštím uložení přepsalo, proto se nic nezmění.
 * @return -1 (výsledek zásahu).
 */
static int ramdisk_request_refuse_unreadable(void)
{
    baseui_show_message_tr(1, N_("The RAM disk was not changed: the backup file cannot be read."));
    return -1;
}


/**
 * @brief Zásah: odpojit uživatelské médium MZ-1R18 a Peziky.
 *
 * Overlay karty Unicard se nemění (patří kartě, E23). Uložení předem:
 * Pezik 0E8h, Pezik 68h, uživatelské MZ-1R18; když některé nejde uložit,
 * neodpojí se nic (ramdisk_disconnect_all(), E26b R2, E26c).
 * @return 0; -1 = uložení selhalo (zpráva), nic se neodpojilo.
 */
static int ramdisk_request_exec_disconnect_all(const st_DEVICE_REQ_ARGS *a)
{
    (void)a;
#if MZARCH == 800
    if (!rrd_prepare_switch()) return -1;
#endif
    if (!ramdisk_disconnect_all()) return ramdisk_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_DISCONNECT);
#if MZARCH == 800
    rrd_finish_switch();
#endif
    return g_ramdisk.std.user.connected ? -1 : 0;
}


uint32_t ramdisk_request_disconnect_all(void)
{
    return device_request_submit("ramdisk_disconnect_all", ramdisk_request_exec_disconnect_all, NULL);
}


/**
 * @brief Zásah: MZ-1R18 (i[0] typ, i[1] velikost, i[2] 1 = str platí,
 *        i[3] odpojit vše předem, str cesta).
 *
 * RAMDISK_REQUEST_KEEP bere nastavení uživatelského média
 * (ramdisk_std_user_config()), nikdy overlay karty (E23). SRAM se souborem,
 * do kterého už zapisuje jiné médium, se odmítne dřív, než se cokoli
 * změní (E25b). Uložení předem (E26c): s i[3] Pezik 0E8h, Pezik 68h
 * a MZ-1R18 (ramdisk_disconnect_all()), bez i[3] jen MZ-1R18
 * (ramdisk_std_init() ho uloží před první změnou). Když dosavadní média
 * nejde uložit do jejich záloh, zásah se odmítne a nic se nezmění
 * (E26b R2). Po uložení se nový soubor (SRAM, ROM) předčte
 * (ramdisk_backup_preload(), E27 N19); když existuje, ale nejde přečíst,
 * zásah se odmítne dřív, než se cokoli odpojí. Po předčtení se už nic
 * neukládá (pevné pořadí, E28 N22): média uložená předem se s i[3] odpojí
 * přes ramdisk_disconnect_all_presaved().
 * @return 0, -1 = připojení odmítnuto (Pezik 0E8h, soubor jiného
 *         zapisovatele, neúspěšné uložení dosavadní zálohy, nečitelná
 *         nová záloha).
 */
static int ramdisk_request_exec_std_set(const st_DEVICE_REQ_ARGS *a)
{
    /* "beze změny" = uživatelské médium, ne overlay karty (N06, N08) */
    en_RAMDISK_TYPE user_type;
    en_RAMDISK_BANKMASK user_size;
    ramdisk_std_user_config(NULL, &user_type, &user_size);
    en_RAMDISK_TYPE type = (a->i[0] == RAMDISK_REQUEST_KEEP) ? user_type : (en_RAMDISK_TYPE)a->i[0];
    en_RAMDISK_BANKMASK size = (a->i[1] == RAMDISK_REQUEST_KEEP) ? user_size : (en_RAMDISK_BANKMASK)a->i[1];

    char path[DEVICE_REQUEST_STR_MAX];
    if (a->i[2]) {
        memcpy(path, a->str, sizeof(path));
    } else {
        path[0] = '\0';
        if (g_ramdisk.std.filepath) {
            strncpy(path, g_ramdisk.std.filepath, sizeof(path) - 1);
            path[sizeof(path) - 1] = '\0';
        }
    }

    /* jeden zapisovatel na soubor (E25b): ramdisk_std_init() bere prázdnou
     * cestu jako výchozí soubor */
    if (type == RAMDISK_TYPE_SRAM &&
        ramdisk_request_refuse_shared(RAMDISK_WRITER_USER, path[0] ? path : RAMDISK_DEFAULT_FILENAME,
                                      a->i[3] ? RAMDISK_WRITER_USER_MEDIA : 0)) {
        return -1;
    }
    /* Fáze 1 (E26c, E27 N19): uložit dosavadní média, pak přečíst novou
     * zálohu. Když cokoli selže, nic se nezměnilo. Předčtení až po uložení:
     * stejný soubor by jinak předčetl starý obsah. */
    if (!(a->i[3] ? ramdisk_flush_user_media() : ramdisk_std_user_flush()))
        return ramdisk_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_CHANGE);
#if MZARCH == 800
    if (a->i[3] && !rrd_prepare_switch()) return -1;
#endif
    if ((type & RAMDISK_IS_IN_FILE) &&
        !ramdisk_backup_preload(path[0] ? path : RAMDISK_DEFAULT_FILENAME, (unsigned)(((size_t)size + 1) * RAMDISK_BANK_BYTES))) {
        return ramdisk_request_refuse_unreadable();
    }
    /* Fáze 2: média uložená výše se odpojí bez dalšího ukládání (pevné
     * pořadí, E28 N22: po předčtení se už nic neukládá) */
    if (a->i[3]) ramdisk_disconnect_all_presaved();

    const int ok = ramdisk_std_init(RAMDISK_CONNECTED, type, size, path);
    ramdisk_backup_preload_drop();
    if (!ok) return ramdisk_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_CHANGE);
#if MZARCH == 800
    if (a->i[3] && g_ramdisk.std.user.connected) rrd_finish_switch();
#endif
    /* ramdisk_std_init() připojení odmítne, když je připojený Pezik E8. */
    return g_ramdisk.std.user.connected ? 0 : -1;
}


uint32_t ramdisk_request_std_set(int type, int size, const char *path, bool disconnect_all)
{
    /* na stroji s ROM diskem typ ROM nahradil ROM Disk (plán R1, R1b) */
    if (type != RAMDISK_REQUEST_KEEP && type != RAMDISK_TYPE_STD &&
        type != RAMDISK_TYPE_SRAM
#if !CFG_HWEXT_HAVE_ROMDISK
        && type != RAMDISK_TYPE_ROM
#endif
        ) return 0;
    if (size != RAMDISK_REQUEST_KEEP && size != RAMDISK_SIZE_64 && size != RAMDISK_SIZE_256 &&
        size != RAMDISK_SIZE_512 && size != RAMDISK_SIZE_1M && size != RAMDISK_SIZE_16M) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, path)) return 0; /* delší cestu neořezávat */
    a.i[0] = type;
    a.i[1] = size;
    a.i[2] = path ? 1 : 0;
    a.i[3] = disconnect_all ? 1 : 0;
    return device_request_submit("ramdisk_std_set", ramdisk_request_exec_std_set, &a);
}


/**
 * @brief Zásah: Pezik z menu (i[0] typ Pezika).
 *
 * Záloha Peziku se po uložení dosavadních médií předčte
 * (ramdisk_backup_preload(), E27 N19); nečitelná záloha zásah odmítne.
 * Pevné pořadí fáze 1 (E28 N22): uložit připojená média, u Peziku 0E8h
 * overlay karty (ramdisk_std_presave_external(), zůstane připojený), pak
 * předčíst zálohu; obraz karty a záloha Peziku mohou být týž soubor. Fáze 2
 * overlay uvolní (ramdisk_std_yield_external_presaved()) a média odpojí
 * bez dalšího ukládání.
 * @return 0; -1 = odmítnuto (overlay karty nejde uložit, záloha Peziku je
 *         soubor jiného zapisovatele, připojená média nejde uložit do jejich
 *         záloh, E26b R2, záloha nejde přečíst; nic se nezměnilo).
 */
static int ramdisk_request_exec_pezik_connect(const st_DEVICE_REQ_ARGS *a)
{
    /* Uložení předem (E26c): Pezik 0E8h, Pezik 68h, MZ-1R18
     * (ramdisk_flush_user_media()), u Peziku 0E8h pak overlay karty
     * (ramdisk_std_presave_external(); uvolní se až ve fázi 2, E28 N22). */
    const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[a->i[0]];
    /* jeden zapisovatel na soubor (E25b); overlay karty Pezik 0E8h uloží
     * a uvolní, jiná média zůstávají */
    if (p->backuped == PEZIK_BACKUPED_YES &&
        ramdisk_request_refuse_shared((en_RAMDISK_WRITER)(RAMDISK_WRITER_PEZIK_68 + a->i[0]), p->filepath,
                                      (a->i[0] == RAMDISK_PEZIK_E8) ? RAMDISK_WRITER_BIT(RAMDISK_WRITER_EXT) : 0)) {
        return -1;
    }
    /* Fáze 1, pevné pořadí (E28 N22): nejdřív uložit všechna média, která
     * zásah uvolní (připojená média, u Peziku 0E8h overlay karty, který
     * zatím zůstane připojený), teprve pak předčíst novou zálohu: obraz
     * karty a záloha Peziku mohou být týž soubor. */
    if (!ramdisk_flush_user_media()) return ramdisk_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_CHANGE);
#if MZARCH == 800
    if (!rrd_prepare_switch()) return -1;
#endif
    /* overlay karty, který nejde uložit: nezměnit nic (E23b B4) */
    if (a->i[0] == RAMDISK_PEZIK_E8 && !ramdisk_std_presave_external()) return -1;
    /* záloha, která nejde přečíst: nezměnit nic (E27 N19) */
    if (p->backuped == PEZIK_BACKUPED_YES && !ramdisk_backup_preload(p->filepath, 8 * RAMDISK_BANK_BYTES))
        return ramdisk_request_refuse_unreadable();
    /* Fáze 2, provedení bez dalšího ukládání (E26c S3) */
    if (a->i[0] == RAMDISK_PEZIK_E8) ramdisk_std_yield_external_presaved();
    ramdisk_disconnect_all_presaved();
    ramdisk_pezik_connect(a->i[0]);
    ramdisk_backup_preload_drop();
#if MZARCH == 800
    if (g_ramdisk.pezik[a->i[0]].connected) rrd_finish_switch();
#endif
    return g_ramdisk.pezik[a->i[0]].connected ? 0 : -1;
}


uint32_t ramdisk_request_pezik_connect(int pezik_type)
{
    if (pezik_type != RAMDISK_PEZIK_E8 && pezik_type != RAMDISK_PEZIK_68) return 0;
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = pezik_type;
    return device_request_submit("ramdisk_pezik_connect", ramdisk_request_exec_pezik_connect, &a);
}


/**
 * @brief Zásah: Pezik z okna nastavení (i[0] typ, i[1] connect, i[2] maska
 *        portů, i[3] bit 0 backuped, bit 1 odpojit MZ-1R18, str cesta).
 * Pezik 0E8h se nepřipojí, dokud je připojené uživatelské MZ-1R18 a bit 1
 * i[3] (odpojit MZ-1R18) není nastavený; overlay karty porty uvolní
 * (ramdisk_std_yield_external(), E23b B4). Pořadí kontrol (E23c C1):
 * nejdřív se rozhodne, zda se Pezik 0E8h připojí; overlay karty se uvolní
 * až potom a uživatelské MZ-1R18 se odpojí až po úspěšném uvolnění, takže
 * odmítnutí nic nezmění.
 * Připojení se zálohou v souboru, do kterého už zapisuje jiné médium, se
 * odmítne jako první (E25b). Zásah, kterému neprojde uložení dosavadní
 * zálohy (odpojení, změna zálohy připojeného Peziku, odpojení MZ-1R18
 * bitem 1), se odmítne bez změny (E26b R2): nastavení, a tím ani INI, se
 * nezmění a paměť zůstane. Uložení předem (E26c): MZ-1R18 (s bitem 1
 * i[3] při připojení), dosavadní záloha Peziku (když ji zásah odpojí nebo
 * ji Pezik po změně přestane používat, ramdisk_pezik_init_flushes(); dřív,
 * i 2.0.7, Pezik se zálohou přepnutý na Pezik bez zálohy dosavadní zálohu
 * neuložil a poslední změny se ztratily), u připojení Peziku 0E8h nakonec overlay
 * karty (ramdisk_std_presave_external(), zůstane připojený); pak se provede
 * bez dalšího ukládání (overlay uvolní ramdisk_std_yield_external_presaved()).
 * Při připojení se zálohou se záloha ve fázi uložení předčte
 * (ramdisk_backup_preload(), E27 N19), až po uložení všeho (pevné pořadí,
 * E28 N22: obraz karty a záloha mohou být týž soubor); když nejde přečíst,
 * zásah se odmítne.
 * @return 0; -1 když se Pezik 0E8h nepřipojí kvůli připojenému uživatelskému
 *         MZ-1R18 bez bitu 1, když overlay karty nejde uložit, když soubor
 *         zálohy zapisuje jiné médium, když záloha nejde přečíst nebo když
 *         uložení dosavadní zálohy selže (ve všech případech se nic nezměnilo, ani nastavení Peziku).
 */
static int ramdisk_request_exec_pezik_init(const st_DEVICE_REQ_ARGS *a)
{
    int pezik_type = a->i[0];
    if (a->i[1] && (a->i[3] & 1)) {
        /* MZ-1R18 zásah s bitem 1 odpojí (a uloží), overlay karty Pezik
         * 0E8h uvolní a uloží; obojí ještě před převzetím zálohy */
        unsigned ignore = (a->i[3] & 2) ? RAMDISK_WRITER_BIT(RAMDISK_WRITER_USER) : 0;
        if (pezik_type == RAMDISK_PEZIK_E8) ignore |= RAMDISK_WRITER_BIT(RAMDISK_WRITER_EXT);
        /* prázdná cesta = bez zálohy (ramdisk_pezik_init()), kontrola nic nenajde */
        if (ramdisk_request_refuse_shared((en_RAMDISK_WRITER)(RAMDISK_WRITER_PEZIK_68 + pezik_type), a->str, ignore)) {
            return -1;
        }
    }
    const int connect = a->i[1] ? RAMDISK_CONNECTED : RAMDISK_DISCONNECTED;
    const int backuped = (a->i[3] & 1) ? PEZIK_BACKUPED_YES : PEZIK_BACKUPED_NO;
    char path[DEVICE_REQUEST_STR_MAX];
    memcpy(path, a->str, sizeof(path));
    /* uživatelské MZ-1R18 zůstává: Pezik by ramdisk_pezik_connect() odmítl */
    if (pezik_type == RAMDISK_PEZIK_E8 && a->i[1] && RAMDISK_TEST_USER_CONNECTED && !(a->i[3] & 2)) return -1;

    /* Fáze 1, uložení předem (E26b R2, E26c S2): když cokoli selže, nic
     * se nezměnilo. Pevné pořadí (E28 N22): uložit vše, co zásah uvolní,
     * a teprve pak předčíst novou zálohu. */
    const int drop_std = (a->i[3] & 2) && a->i[1] && RAMDISK_TEST_USER_CONNECTED;
    const en_MEDIA_UNSAVED_ACTION action = connect ? MEDIA_UNSAVED_ACTION_CHANGE : MEDIA_UNSAVED_ACTION_DISCONNECT;
    if (drop_std && !ramdisk_std_user_flush()) return ramdisk_request_refuse_unsaved(action);
    /* i Pezik se zálohou přepnutý na Pezik bez zálohy: paměť zůstane, ale
     * do dosavadní zálohy se už neuloží (U3, ramdisk_pezik_init_flushes()) */
    if (ramdisk_pezik_init_flushes(pezik_type, connect, backuped, path) &&
        !ramdisk_pezik_flush_backup(pezik_type)) {
        return ramdisk_request_refuse_unsaved(action);
    }
    /* overlay karty, který nejde uložit: nezměnit nic (E23b B4); uloží se
     * před předčtením a uvolní až ve fázi 2 (E28 N22) */
    const int yield_ext = (pezik_type == RAMDISK_PEZIK_E8) && a->i[1];
    if (yield_ext && !ramdisk_std_presave_external()) return -1;
    /* nová záloha se přečte předem, až po uložení všeho (E27 N19, E28
     * N22): nečitelná = nezměnit nic */
    if (connect && backuped == PEZIK_BACKUPED_YES && path[0] &&
        !ramdisk_backup_preload(path, 8 * RAMDISK_BANK_BYTES)) {
        return ramdisk_request_refuse_unreadable();
    }

    /* Fáze 2, provedení bez dalšího ukládání */
    if (yield_ext) ramdisk_std_yield_external_presaved();
    if (drop_std) ramdisk_std_disconnect_presaved();
    ramdisk_pezik_init_presaved(pezik_type, connect, a->i[2], backuped, path);
    ramdisk_backup_preload_drop();
    return 0;
}


uint32_t ramdisk_request_pezik_init(int pezik_type, int connect, int portmask, int backuped,
                                    const char *path, bool disconnect_std)
{
    if (pezik_type != RAMDISK_PEZIK_E8 && pezik_type != RAMDISK_PEZIK_68) return 0;
    st_DEVICE_REQ_ARGS a;
    if (!device_request_args_set_str(&a, path)) return 0; /* delší cestu neořezávat */
    a.i[0] = pezik_type;
    a.i[1] = connect ? 1 : 0;
    a.i[2] = portmask;
    a.i[3] = ((backuped == PEZIK_BACKUPED_YES) ? 1 : 0) | (disconnect_std ? 2 : 0);
    return device_request_submit("ramdisk_pezik_init", ramdisk_request_exec_pezik_init, &a);
}
