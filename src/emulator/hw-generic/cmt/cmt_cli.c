/**
 * @file cmt_cli.c
 * @brief CLI volby virtuální kazety: --cmt, --cmt-recursive, --cmt-order, --cmt-play, --cmt-play-pause, --cmt-boot, --cmt-external.
 *
 * Popis voleb a průběhu viz cmt_cli.h; výpis adresáře cmt_cli_dir_files(). Výpisy pro uživatele jsou anglicky
 * (jádro emulátoru bez lokalizace).
 */

#include "main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#ifdef G_OS_WIN32
#include <windows.h>
#endif

#include "libs/sdlapp/sdlapp_options.h"
#include "mzarch/mzarch.h"
#include "hw-generic/pio8255/pio8255.h"
#include "baseui/baseui.h"
#include "cmt.h"
#include "cmtext.h"
#include "cmtext_container.h"
#include "cmt_tmz.h"
#include "cmthack.h"
#include "cmt_cli.h"
#include "device_request.h"


/** Stav držení klávesy C volbou --cmt-boot (jen EMU vlákno). */
static struct {
    bool active;        /**< true = C je volbou --cmt-boot stisknutá */
    bool motor_was_off; /**< true = od stisku už byl motor vypnutý (PLAY + PAUSE; s externím magnetofonem klopný obvod motoru v 0) */
    bool external;      /**< true = při stisku byl zapnutý externí magnetofon: čeká se na signál motoru a pásku pustí emulátor */
    int col;            /**< Sloupec klávesy C v matici klávesnice */
    uint8_t bit_mask;   /**< Bit klávesy C ve sloupci (1 << bit) */
    unsigned frames;    /**< Počet snímků od stisku */
} s_boot_hold;


/**
 * @brief Vypíše chybu CLI voleb kazety (anglicky, stderr) a vrátí false.
 */
static bool cmt_cli_fail ( const char *fmt, const char *arg ) {
    fprintf ( stderr, "Error: " );
    fprintf ( stderr, fmt, arg );
    fprintf ( stderr, "\n" );
    return false;
}


/**
 * @brief Pořadí souborů z adresáře pro tento běh: --cmt-order, jinak volba g_cmt.dir_order (INI).
 * @return CMT_DIR_ORDER_NAME nebo CMT_DIR_ORDER_TIME.
 * @note Volbu g_cmt.dir_order přepínač nemění (platí jen pro běh). Před
 *       načtením INI (main()) dává g_cmt.dir_order výchozí hodnotu; tam na
 *       pořadí nezáleží (ověřují se jen soubory).
 */
static en_CMT_DIR_ORDER cmt_cli_dir_order ( void ) {
    const char *o = sdlapp_option_value ( "--cmt-order" );
    if ( o ) return ( strcmp ( o, "time" ) == 0 ) ? CMT_DIR_ORDER_TIME : CMT_DIR_ORDER_NAME;
    return ( g_cmt.dir_order == CMT_DIR_ORDER_TIME ) ? CMT_DIR_ORDER_TIME : CMT_DIR_ORDER_NAME;
}


/**
 * @brief Rozvine všechny výskyty --cmt na soubory pásky v pořadí zadání.
 *
 * Soubor jde na pásku, jak byl zadán (i opakovaně); adresář se rozvine na
 * svém místě přes cmt_cli_dir_files() (s --cmt-recursive i podadresáře,
 * pořadí @p order). Hodnoty se čtou v UTF-8 z příkazové řádky systému
 * (mzarch_cli_option_value_utf8_nth()), takže projde i diakritika.
 *
 * @param order Pořadí souborů z adresáře.
 * @param[out] err Při chybě anglický text (g_free, bez "Error: "), jinak NULL.
 * @return Pole celých cest (prvky g_free, uvolní g_ptr_array_unref()); NULL při chybě:
 *         soubor ani adresář neexistuje, soubor s nepodporovanou příponou
 *         (cmtext_is_playable_filename()), adresář nejde číst nebo v něm
 *         není vhodný soubor.
 * @note Bez vedlejších efektů kromě čtení souborového systému.
 */
static GPtrArray *cmt_cli_expand ( en_CMT_DIR_ORDER order, char **err ) {
    *err = NULL;
    const gboolean recursive = sdlapp_option_present ( "--cmt-recursive" );
    const int n = sdlapp_option_count ( "--cmt" );
    GPtrArray *out = g_ptr_array_new_with_free_func ( g_free );
    for ( int i = 0; i < n && !*err; i++ ) {
        gchar *path = mzarch_cli_option_value_utf8_nth ( "--cmt", i );
        if ( path && path[0] && g_file_test ( path, G_FILE_TEST_IS_DIR ) ) {
            GPtrArray *files = cmt_cli_dir_files ( path, recursive, order );
            if ( !files ) {
                *err = g_strdup_printf ( "--cmt: cannot read directory: %s", path );
            } else if ( files->len == 0 ) {
                *err = g_strdup_printf ( "--cmt: no tape file (.mzf, .m12, .mzt) in directory: %s%s", path,
                                         recursive ? "" : " (subdirectories are searched only with --cmt-recursive)" );
            } else {
                for ( guint k = 0; k < files->len; k++ ) g_ptr_array_add ( out, g_strdup ( ( const char * ) g_ptr_array_index ( files, k ) ) );
            };
            if ( files ) g_ptr_array_unref ( files );
        } else if ( !path || !g_file_test ( path, G_FILE_TEST_IS_REGULAR ) ) {
            *err = g_strdup_printf ( "--cmt: file not found: %s", path ? path : "" );
        } else if ( !cmtext_is_playable_filename ( path ) ) {
            char exts[128];
            cmtext_get_playable_extensions_list ( exts, sizeof ( exts ) );
            *err = g_strdup_printf ( "--cmt: unsupported tape file extension: %s (supported: %s)", path, exts );
        } else {
            g_ptr_array_add ( out, g_strdup ( path ) );
        };
        g_free ( path );
    };
    if ( *err ) {
        g_ptr_array_unref ( out );
        return NULL;
    };
    return out;
}


bool cmt_cli_validate ( void ) {
    bool has_cmt = sdlapp_option_present ( "--cmt" );
    bool play = sdlapp_option_present ( "--cmt-play" );
    bool play_pause = sdlapp_option_present ( "--cmt-play-pause" );
    bool boot = sdlapp_option_present ( "--cmt-boot" );

    if ( !has_cmt ) {
        if ( play ) return cmt_cli_fail ( "%s requires --cmt <file>", "--cmt-play" );
        if ( play_pause ) return cmt_cli_fail ( "%s requires --cmt <file>", "--cmt-play-pause" );
        if ( boot ) return cmt_cli_fail ( "%s requires --cmt <file>", "--cmt-boot" );
        if ( sdlapp_option_present ( "--cmt-recursive" ) ) return cmt_cli_fail ( "%s requires --cmt <directory>", "--cmt-recursive" );
        if ( sdlapp_option_present ( "--cmt-order" ) ) return cmt_cli_fail ( "%s requires --cmt <directory>", "--cmt-order" );
        return true;
    };

    if ( play && play_pause ) {
        return cmt_cli_fail ( "%s", "--cmt-play and --cmt-play-pause cannot be combined" );
    };
    if ( boot ) {
#if MZARCH != 800
        return cmt_cli_fail ( "%s", "--cmt-boot is only supported on MZ-800" );
#endif
        if ( play ) return cmt_cli_fail ( "%s", "--cmt-boot cannot be combined with --cmt-play" );
        if ( sdlapp_option_present ( "--run-mzf" ) ) {
            return cmt_cli_fail ( "%s", "--cmt-boot cannot be combined with --run-mzf" );
        };
    };

    /* soubory a adresáře (pořadí tu nerozhoduje, INI ještě není načtené) */
    char *err = NULL;
    GPtrArray *files = cmt_cli_expand ( CMT_DIR_ORDER_NAME, &err );
    if ( !files ) {
        cmt_cli_fail ( "%s", err );
        g_free ( err );
        return false;
    };
    g_ptr_array_unref ( files );
    return true;
}


/**
 * @brief Uvolní klávesu C drženou volbou --cmt-boot.
 */
static void cmt_cli_boot_release ( void ) {
    g_pio8255.vkbd_matrix[s_boot_hold.col] |= s_boot_hold.bit_mask;
    s_boot_hold.active = false;
}


/**
 * @brief Stiskne klávesu C ve virtuální matici klávesnice (--cmt-boot).
 */
static void cmt_cli_boot_press ( void ) {
    uint8_t row_mask = 0xff;
    bool needs_shift = false;
    int col = pio8255_autotype_get_matrix ( 'C', &row_mask, &needs_shift );
    if ( col < 0 || row_mask == 0xff ) {
        fprintf ( stderr, "Warning: --cmt-boot: key C not found in the keyboard matrix\n" );
        return;
    };
    /* row_mask je invertní maska: stisknutá klávesa = bit 0 */
    s_boot_hold.col = col;
    s_boot_hold.bit_mask = (uint8_t) ~row_mask;
    s_boot_hold.frames = 0;
    s_boot_hold.motor_was_off = false;
    s_boot_hold.external = CMT_TEST_EXTERNAL ? true : false;
    g_pio8255.vkbd_matrix[col] &= row_mask;
    s_boot_hold.active = true;
}


/**
 * @brief Zjistí, zda text končí znakem konce věty (pravidlo jako cmt_ui_ends_sentence() v okně kazety).
 *
 * Koncové mezery a konce řádků se přeskočí. Konec věty: `.`, `!`, `?`
 * a japonské 。 ！ ？ (U+3002, U+FF01, U+FF1F v UTF-8).
 *
 * @param s Text v UTF-8 (NULL = prázdný).
 * @return true = text končí koncem věty; false = nekončí nebo je prázdný.
 */
static bool cmt_cli_ends_sentence ( const char *s ) {
    if ( !s ) return false;
    size_t n = strlen ( s );
    while ( n > 0 && ( s[n - 1] == ' ' || s[n - 1] == '\n' ) ) n--;
    if ( n == 0 ) return false;
    const char c = s[n - 1];
    if ( c == '.' || c == '!' || c == '?' ) return true;
    static const char *const cjk[3] = { "\xE3\x80\x82", "\xEF\xBC\x81", "\xEF\xBC\x9F" };
    for ( int i = 0; i < 3; i++ ) {
        if ( n >= 3 && 0 == memcmp ( s + n - 3, cjk[i], 3 ) ) return true;
    };
    return false;
}


/**
 * @brief Složí novou pásku ze souborů: vysune vloženou pásku a soubory postupně importuje na konec.
 *
 * První import do prázdného decku vloží novou pásku bez souboru (jako New
 * tape, cmt_tape_import_file()). Na prvním souboru, který nejde importovat,
 * se skládání zastaví: chyba jádra (cmttmz_get_edit_error(), "Can't import
 * <cesta>: <důvod>") jde na stderr i do okna zpráv (baseui_error()), zbývají-li
 * soubory, s větou "The remaining files were not imported."; důvod, který
 * nekončí koncem věty (cmt_cli_ends_sentence(), texty jádra jsou bez tečky),
 * před ní dostane tečku. Páska pak nese soubory před vadným.
 *
 * @param files Soubory v pořadí pásky (aspoň dva).
 * @return true = páska vznikla (aspoň jeden soubor naimportován); false = žádná páska.
 * @pre EMU vlákno, volající drží device_state_lock().
 */
static bool cmt_cli_build_tape ( const GPtrArray *files ) {
    if ( CMT_TEST_FILLED ) cmt_eject ( );
    guint done = 0;
    for ( guint i = 0; i < files->len; i++ ) {
        const char *path = ( const char * ) g_ptr_array_index ( files, i );
        st_CMTEXT_CONTAINER *c = CMT_TEST_FILLED ? cmtext_get_container ( g_cmt.ext ) : NULL;
        const int at = c ? ( int ) cmtext_container_get_count_blocks ( c ) : 0;
        uint32_t imported = 0;
        if ( EXIT_SUCCESS != cmt_tape_import_file ( path, at, &imported ) ) {
            const char *e = cmttmz_get_edit_error ( );
            const char *reason = ( e && e[0] ) ? e : path;
            const char *rest = "";
            if ( i + 1 < files->len ) {
                rest = cmt_cli_ends_sentence ( reason ) ? " The remaining files were not imported."
                                                        : ". The remaining files were not imported.";
            };
            baseui_error ( "CLI --cmt: %s%s\n", reason, rest );
            break;
        };
        done++;
    };
    if ( done ) g_print ( "CLI --cmt: new tape from %u of %u files\n", done, files->len );
    return done > 0;
}


/**
 * @brief Tělo cmt_cli_apply() (volající drží device_state_lock()).
 *
 * Jeden soubor se otevře jako páska (cmt_open_file_by_extension(), jméno
 * pásky = soubor), více souborů složí novou pásku bez souboru
 * (cmt_cli_build_tape()). Pak podle voleb PLAY / PLAY + PAUSE a --cmt-boot.
 *
 * @param files Soubory z --cmt v pořadí pásky (aspoň jeden, UTF-8, vlastní je volající).
 */
static void cmt_cli_apply_locked ( const GPtrArray *files ) {

    if ( CMTHACK_TEST_IS_INSTALLED ) {
        cmthack_disable_for_session ( );
        g_print ( "CLI --cmt: CMT hack disabled for this session\n" );
    };

    if ( files->len == 1 ) {
        const char *path = ( const char * ) g_ptr_array_index ( files, 0 );
        if ( EXIT_SUCCESS != cmt_open_file_by_extension ( ( char * ) path ) ) {
            fprintf ( stderr, "CLI --cmt: cannot open tape file: %s\n", path );
            return;
        };
        g_print ( "CLI --cmt: %s\n", path );
    } else if ( !cmt_cli_build_tape ( files ) ) {
        return;
    };

    bool boot = sdlapp_option_present ( "--cmt-boot" );
    if ( sdlapp_option_present ( "--cmt-play" ) ) {
        /* s externím magnetofonem páska běží od startu: hrana PC3 z inicializace
         * ROM přepne jen klopný obvod motoru, pásku nezastaví */
        cmt_play ( );
    } else if ( boot && CMT_TEST_EXTERNAL ) {
        /* Externí magnetofon: počítač pásku nerozjede, pustí ji emulátor, až
         * ROM zapne signál motoru (cmt_cli_on_screen_done()), jako když
         * člověk po výzvě počítače stiskne PLAY. Do té doby páska stojí ve
         * STOP. Rutina zapnutí motoru v ROM (069Fh) pulz na PC3 vydá jen
         * tehdy, když na PC4 čte motor vypnutý. Klopný obvod se proto
         * nastaví do 1: jediná hrana PC3 z inicializace ROM (0741h-0744h)
         * ho shodí do 0 a ROM si pak motor zapne sama. Stav klopného obvodu
         * skutečného stroje po zapnutí s propojkou změřený není
         * [neověřeno], zvolen je ten, při kterém se ROM o motor přihlásí. */
        g_pio8255.signal_pc04 = 1;
    } else if ( CMT_TEST_EXTERNAL ) {
        /* --cmt-play-pause s externím magnetofonem: hrana PC3 z ROM pohyb
         * pásky nemění, PLAY se stojícím motorem se proto nastaví rovnou
         * a rozjede ho jen uživatel (tlačítko Play, emu_cmt_pause) */
        cmt_play_paused ( );
    } else if ( boot || sdlapp_option_present ( "--cmt-play-pause" ) ) {
        /* Motor je totéž co páska bez pauzy a každá náběžná hrana PC3 ho
         * přepne (pio8255.c, cmt_motor_toggle()). ROM všech
         * tří platforem při inicializaci zapíše do 0E003h 8Ah (mode set,
         * PC3 = 0) a hned 07h (BSR PC3 = 1, 0741h-0744h) - tahle hrana by
         * PLAY + PAUSE přepnula na běžící pásku ještě před LOAD. Když tedy
         * bootuje ROM (bez --run-mzf), vloží se PLAY a hrana ROM z něj
         * udělá PLAY + PAUSE. --run-mzf ROM přeskočí (bootstrap), tam se
         * PLAY + PAUSE nastaví rovnou. Při změně modelu motoru upravit. */
        if ( sdlapp_option_present ( "--run-mzf" ) ) {
            cmt_play_paused ( );
        } else {
            cmt_play ( );
        };
    };

    if ( boot ) {
        cmt_cli_boot_press ( );
    };
}


void cmt_cli_apply ( void ) {
    /* --cmt-external: externí magnetofon jen pro tento běh, i bez pásky; před
     * vložením pásky, aby --cmt-boot a --cmt-play-pause už viděly výsledný stav */
    if ( sdlapp_option_present ( "--cmt-external" ) ) {
        cmt_external_recorder_session_on ( );
        g_print ( "CLI --cmt-external: external recorder on for this session\n" );
    };
    if ( !sdlapp_option_present ( "--cmt" ) ) return;
    /* adresáře se rozvinou až teď: pořadí z INI (nebo --cmt-order) je načtené */
    char *err = NULL;
    GPtrArray *files = cmt_cli_expand ( cmt_cli_dir_order ( ), &err );
    if ( !files ) {
        /* soubor nebo adresář se změnil od kontroly v main() */
        fprintf ( stderr, "CLI --cmt: %s\n", err );
        g_free ( err );
        return;
    };
    /* Vložení pásky uvolňuje g_cmt.last_filename a mění kontejner; UI vlákno
     * (menu, okno kazety) je čte pod zámkem stavu zařízení a v tu chvíli už
     * může kreslit. */
    device_state_lock ( );
    cmt_cli_apply_locked ( files );
    device_state_unlock ( );
    g_ptr_array_unref ( files );
}


void cmt_cli_on_screen_done ( void ) {
    if ( !s_boot_hold.active ) return;

    if ( s_boot_hold.external ) {
        /* Externí magnetofon: sleduje se klopný obvod motoru (PC4). Po hraně
         * z inicializace ROM je v 0 (viz cmt_cli_apply_locked()); jakmile ho
         * ROM zapne, emulátor pustí pásku a klávesu uvolní. */
        if ( !( g_pio8255.signal_pc04 & 1 ) ) {
            s_boot_hold.motor_was_off = true;
        } else if ( s_boot_hold.motor_was_off ) {
            if ( CMT_TEST_FILLED && CMT_TEST_STOP ) cmt_play ( );
            cmt_cli_boot_release ( );
            g_print ( "CLI --cmt-boot: motor signal on, external recorder started, key C released\n" );
            return;
        };
        if ( ++s_boot_hold.frames >= CMT_CLI_BOOT_HOLD_MAX_FRAMES ) {
            cmt_cli_boot_release ( );
            fprintf ( stderr, "Warning: --cmt-boot: the ROM did not turn the motor signal on within %u frames, key C released, "
                              "the tape of the external recorder stands\n", (unsigned) CMT_CLI_BOOT_HOLD_MAX_FRAMES );
        };
        return;
    };

    /* Motor vypnutý = PLAY + PAUSE (po hraně PC3 z inicializace ROM, viz
     * cmt_cli_apply). Klávesa se pustí až při zapnutí motoru po něm. */
    if ( CMT_TEST_PLAY && CMT_TEST_PAUSED ) {
        s_boot_hold.motor_was_off = true;
    } else if ( s_boot_hold.motor_was_off && CMT_TEST_PLAY && !CMT_TEST_PAUSED ) {
        cmt_cli_boot_release ( );
        g_print ( "CLI --cmt-boot: tape motor started, key C released\n" );
        return;
    };
    if ( ++s_boot_hold.frames >= CMT_CLI_BOOT_HOLD_MAX_FRAMES ) {
        cmt_cli_boot_release ( );
        fprintf ( stderr, "Warning: --cmt-boot: the ROM did not start the tape motor within %u frames, key C released\n",
                  (unsigned) CMT_CLI_BOOT_HOLD_MAX_FRAMES );
    };
}


/**
 * @brief Položka výpisu adresáře (cmt_cli_dir_files()).
 *
 * Vlastnictví: path, rel, key a key2 vlastní položka (uvolní cmt_cli_dir_entry_free()).
 */
typedef struct st_CMT_CLI_DIR_ENTRY {
    char *path;   /**< celá cesta (UTF-8) */
    char *rel;    /**< relativní cesta od kořene výpisu (UTF-8), u podadresáře jméno */
    char *key;    /**< hlavní klíč (cmt_cli_name_keys()): u souboru a podadresáře ze jména, při řazení podle času z rel */
    char *key2;   /**< vedlejší klíč (cmt_cli_name_keys()) ze stejného textu jako key */
    gint64 mtime; /**< čas změny souboru (s), u podadresáře 0 */
} st_CMT_CLI_DIR_ENTRY;


/** @brief Značka oddělovače adresářů v klíči (řadí se před vše ostatní). */
#define CMT_CLI_KEY_SEP   '\1'
/** @brief Značka tečky v klíči (za oddělovačem, před číslem a ostatními znaky). */
#define CMT_CLI_KEY_DOT   '\2'
/** @brief Značka začátku čísla v hlavním klíči (za tečkou, před ostatními znaky). */
#define CMT_CLI_KEY_DIGIT '\3'


/**
 * @brief Klíče pro řazení podle jména, nezávislé na locale, kódové stránce Windows i platformě.
 *
 * Dřív se řadilo podle g_utf8_collate_key_for_filename(). Ve Windows ale
 * GLib (gunicollate.c, verze 2.90) dává jménu, které jde převést do ANSI
 * kódové stránky systému a zpracovat strxfrm() CRT, klíč s předponou 'A'
 * a ostatním jménům klíč s předponou 'B' ze surového UTF-8. Pořadí jmen
 * s písmeny mimo ASCII tak záviselo na nastavení Windows a CRT (v české
 * Windows šlo např. aж.mzf i aé.mzf za b.mzf; v MINGW64 s anglickou
 * kódovou stránkou 1252 hra-ž.mzf před díl-č.mzf).
 *
 * Text se převede do NFD a na malá písmena (g_utf8_casefold()), pak:
 * - hlavní klíč @p key: bez diakritiky (kombinující znaky vynechá), číslo
 *   z číslic ASCII jako číslo - značka CMT_CLI_KEY_DIGIT, za ní za každou
 *   číslici navíc ':' (víc číslic = větší číslo) a číslice bez úvodních
 *   nul (hra2 před hra10), tečka jako CMT_CLI_KEY_DOT, '/' a '\\' jako
 *   CMT_CLI_KEY_SEP; ostatní znaky jako UTF-8, tedy podle kódu znaku
 *   Unicode;
 * - vedlejší klíč @p key2: totéž s diakritikou a s čísly jako textem
 *   (rozhodne mezi jmény, která se liší jen diakritikou nebo úvodními
 *   nulami).
 *
 * Pořadí je tedy: velikost písmen ani diakritika nerozhodují, dokud se
 * jména liší jinak; písmena v pořadí kódů Unicode (ne podle pravidel
 * jazyka, např. "ch" se v češtině neřadí za "h").
 *
 * @param text Jméno nebo relativní cesta (UTF-8). Neplatné UTF-8 se vezme
 *             tak, jak je (oba klíče = kopie textu).
 * @param[out] key Hlavní klíč (g_free), porovnává se strcmp().
 * @param[out] key2 Vedlejší klíč (g_free), porovnává se strcmp().
 */
static void cmt_cli_name_keys ( const char *text, char **key, char **key2 ) {
    char *nfd = g_utf8_validate ( text, -1, NULL ) ? g_utf8_normalize ( text, -1, G_NORMALIZE_NFD ) : NULL;
    char *fold = nfd ? g_utf8_casefold ( nfd, -1 ) : NULL;
    char *norm = fold ? g_utf8_normalize ( fold, -1, G_NORMALIZE_NFD ) : NULL;
    g_free ( nfd );
    g_free ( fold );
    if ( !norm ) {
        *key = g_strdup ( text );
        *key2 = g_strdup ( text );
        return;
    };
    GString *k1 = g_string_sized_new ( strlen ( norm ) + 8 );
    GString *k2 = g_string_sized_new ( strlen ( norm ) + 8 );
    const char *p = norm;
    while ( *p ) {
        if ( g_ascii_isdigit ( *p ) ) {
            const char *start = p;
            while ( g_ascii_isdigit ( *p ) ) p++;
            g_string_append_len ( k2, start, p - start );
            /* bez úvodních nul; samé nuly = jedna nula */
            const char *sig = start;
            while ( ( sig < p - 1 ) && ( *sig == '0' ) ) sig++;
            g_string_append_c ( k1, CMT_CLI_KEY_DIGIT );
            for ( const char *q = sig + 1; q < p; q++ ) g_string_append_c ( k1, ':' );
            g_string_append_len ( k1, sig, p - sig );
            continue;
        };
        gunichar c = g_utf8_get_char ( p );
        const char *next = g_utf8_next_char ( p );
        if ( c == '.' ) {
            g_string_append_c ( k1, CMT_CLI_KEY_DOT );
            g_string_append_c ( k2, CMT_CLI_KEY_DOT );
        } else if ( ( c == '/' ) || ( c == '\\' ) ) {
            g_string_append_c ( k1, CMT_CLI_KEY_SEP );
            g_string_append_c ( k2, CMT_CLI_KEY_SEP );
        } else {
            if ( !g_unichar_ismark ( c ) ) g_string_append_len ( k1, p, next - p );
            g_string_append_len ( k2, p, next - p );
        };
        p = next;
    };
    g_free ( norm );
    *key = g_string_free ( k1, FALSE );
    *key2 = g_string_free ( k2, FALSE );
}


/** @brief Uvolní položku výpisu (GDestroyNotify). @param p st_CMT_CLI_DIR_ENTRY. */
static void cmt_cli_dir_entry_free ( gpointer p ) {
    st_CMT_CLI_DIR_ENTRY *e = ( st_CMT_CLI_DIR_ENTRY * ) p;
    g_free ( e->path );
    g_free ( e->rel );
    g_free ( e->key );
    g_free ( e->key2 );
    g_free ( e );
}


/**
 * @brief Porovná položky podle hlavního klíče, při shodě podle vedlejšího, pak podle bajtů relativní cesty.
 * @param a, b Ukazatele na st_CMT_CLI_DIR_ENTRY * (prvky GPtrArray).
 * @return <0, 0, >0 jako strcmp().
 */
static gint cmt_cli_dir_cmp_name ( gconstpointer a, gconstpointer b ) {
    const st_CMT_CLI_DIR_ENTRY *ea = *( const st_CMT_CLI_DIR_ENTRY * const * ) a;
    const st_CMT_CLI_DIR_ENTRY *eb = *( const st_CMT_CLI_DIR_ENTRY * const * ) b;
    int c = strcmp ( ea->key, eb->key );
    if ( !c ) c = strcmp ( ea->key2, eb->key2 );
    return c ? c : strcmp ( ea->rel, eb->rel );
}


/**
 * @brief Porovná položky podle času změny vzestupně, shoda podle relativní cesty (cmt_cli_dir_cmp_name()).
 * @param a, b Ukazatele na st_CMT_CLI_DIR_ENTRY * (prvky GPtrArray).
 * @return <0, 0, >0 jako strcmp().
 */
static gint cmt_cli_dir_cmp_time ( gconstpointer a, gconstpointer b ) {
    const st_CMT_CLI_DIR_ENTRY *ea = *( const st_CMT_CLI_DIR_ENTRY * const * ) a;
    const st_CMT_CLI_DIR_ENTRY *eb = *( const st_CMT_CLI_DIR_ENTRY * const * ) b;
    if ( ea->mtime != eb->mtime ) return ( ea->mtime < eb->mtime ) ? -1 : 1;
    return cmt_cli_dir_cmp_name ( a, b );
}


/**
 * @brief Má jméno souboru příponu souboru s bloky MZF (.mzf, .m12, .mzt, bez ohledu na velikost písmen)?
 * @param name Jméno souboru (UTF-8). @return TRUE = soubor patří do výpisu adresáře.
 */
static gboolean cmt_cli_dir_ext_ok ( const char *name ) {
    const char *dot = strrchr ( name, '.' );
    if ( !dot ) return FALSE;
    return !g_ascii_strcasecmp ( dot, ".mzf" ) || !g_ascii_strcasecmp ( dot, ".m12" ) || !g_ascii_strcasecmp ( dot, ".mzt" );
}


/**
 * @brief Je adresář @p path odkazem (symlink; na Windows symlink nebo junction)?
 *
 * g_file_test(G_FILE_TEST_IS_SYMLINK) na Windows junction (mklink /J)
 * nepozná (ověřeno testem cmt_cli_dir), proto se tam u adresáře s atributem
 * FILE_ATTRIBUTE_REPARSE_POINT čte značka reparse pointu (FindFirstFileW(),
 * WIN32_FIND_DATAW::dwReserved0): odkaz je jen IO_REPARSE_TAG_MOUNT_POINT
 * (junction) a IO_REPARSE_TAG_SYMLINK. Jiné reparse pointy (např. složky
 * synchronizované s cloudem) jsou běžné adresáře a procházejí se
 * [neověřeno na skutečné cloudové složce].
 *
 * @param path Cesta (UTF-8). @return TRUE = odkaz (výpis ho neprochází).
 */
static gboolean cmt_cli_dir_is_link ( const char *path ) {
    if ( g_file_test ( path, G_FILE_TEST_IS_SYMLINK ) ) return TRUE;
#ifdef G_OS_WIN32
    gunichar2 *w = g_utf8_to_utf16 ( path, -1, NULL, NULL, NULL );
    if ( !w ) return FALSE;
    gboolean link = FALSE;
    DWORD a = GetFileAttributesW ( ( LPCWSTR ) w );
    if ( ( a != INVALID_FILE_ATTRIBUTES ) && ( a & FILE_ATTRIBUTE_REPARSE_POINT ) ) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW ( ( LPCWSTR ) w, &fd );
        if ( h != INVALID_HANDLE_VALUE ) {
            link = ( fd.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT ) || ( fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK );
            FindClose ( h );
        };
    };
    g_free ( w );
    return link;
#else
    return FALSE;
#endif
}


/**
 * @brief Projde jeden adresář výpisu: soubory s vhodnou příponou a (s @p recursive) podadresáře.
 *
 * Podle jména: soubory adresáře seřadí a přidá do @p out, pak podadresáře
 * seřazené podle jména projde stejně (do hloubky). Podle času: soubory
 * jen sbírá (řadí je volající najednou), podadresáře prochází v libovolném
 * pořadí. Podadresář-odkaz (cmt_cli_dir_is_link()) vynechá.
 *
 * @param dir Adresář (UTF-8). @param rel Relativní cesta adresáře od kořene ("" = kořen).
 * @param recursive TRUE = i podadresáře. @param order Pořadí.
 * @param out [in,out] Položky (st_CMT_CLI_DIR_ENTRY, free func cmt_cli_dir_entry_free).
 * @return FALSE = @p dir nejde otevřít (nic nepřidá); TRUE jinak.
 */
static gboolean cmt_cli_dir_walk ( const char *dir, const char *rel, gboolean recursive, en_CMT_DIR_ORDER order, GPtrArray *out ) {
    GDir *d = g_dir_open ( dir, 0, NULL );
    if ( !d ) return FALSE;
    GPtrArray *files = g_ptr_array_new_with_free_func ( cmt_cli_dir_entry_free );
    GPtrArray *subdirs = g_ptr_array_new_with_free_func ( cmt_cli_dir_entry_free );
    const char *name;
    while ( ( name = g_dir_read_name ( d ) ) != NULL ) {
        char *path = g_build_filename ( dir, name, NULL );
        char *r = rel[0] ? g_build_filename ( rel, name, NULL ) : g_strdup ( name );
        st_CMT_CLI_DIR_ENTRY *e = NULL;
        if ( g_file_test ( path, G_FILE_TEST_IS_DIR ) ) {
            /* odkaz na adresář (symlink, junction) se neprochází: mohl by vést do smyčky */
            if ( recursive && !cmt_cli_dir_is_link ( path ) ) {
                e = g_new0 ( st_CMT_CLI_DIR_ENTRY, 1 );
                cmt_cli_name_keys ( name, &e->key, &e->key2 );
                g_ptr_array_add ( subdirs, e );
            };
        } else if ( g_file_test ( path, G_FILE_TEST_IS_REGULAR ) && cmt_cli_dir_ext_ok ( name ) ) {
            e = g_new0 ( st_CMT_CLI_DIR_ENTRY, 1 );
            GStatBuf st;
            e->mtime = ( g_stat ( path, &st ) == 0 ) ? ( gint64 ) st.st_mtime : 0;
            cmt_cli_name_keys ( ( order == CMT_DIR_ORDER_TIME ) ? r : name, &e->key, &e->key2 );
            g_ptr_array_add ( files, e );
        };
        if ( e ) {
            e->path = path;
            e->rel = r;
        } else {
            g_free ( path );
            g_free ( r );
        };
    };
    g_dir_close ( d );

    if ( order != CMT_DIR_ORDER_TIME ) g_ptr_array_sort ( files, cmt_cli_dir_cmp_name );
    /* soubory převést do výstupu (vlastnictví položek přechází) */
    for ( guint i = 0; i < files->len; i++ ) g_ptr_array_add ( out, g_ptr_array_index ( files, i ) );
    g_ptr_array_set_free_func ( files, NULL );
    g_ptr_array_unref ( files );

    g_ptr_array_sort ( subdirs, cmt_cli_dir_cmp_name );
    for ( guint i = 0; i < subdirs->len; i++ ) {
        const st_CMT_CLI_DIR_ENTRY *s = ( const st_CMT_CLI_DIR_ENTRY * ) g_ptr_array_index ( subdirs, i );
        ( void ) cmt_cli_dir_walk ( s->path, s->rel, recursive, order, out );
    };
    g_ptr_array_unref ( subdirs );
    return TRUE;
}


GPtrArray *cmt_cli_dir_files ( const char *dir, gboolean recursive, en_CMT_DIR_ORDER order ) {
    if ( order != CMT_DIR_ORDER_TIME ) order = CMT_DIR_ORDER_NAME;
    if ( !dir || !g_file_test ( dir, G_FILE_TEST_IS_DIR ) ) return NULL;
    GPtrArray *entries = g_ptr_array_new_with_free_func ( cmt_cli_dir_entry_free );
    if ( !cmt_cli_dir_walk ( dir, "", recursive, order, entries ) ) {
        g_ptr_array_unref ( entries );
        return NULL;
    };
    if ( order == CMT_DIR_ORDER_TIME ) g_ptr_array_sort ( entries, cmt_cli_dir_cmp_time );
    GPtrArray *res = g_ptr_array_new_with_free_func ( g_free );
    for ( guint i = 0; i < entries->len; i++ ) {
        st_CMT_CLI_DIR_ENTRY *e = ( st_CMT_CLI_DIR_ENTRY * ) g_ptr_array_index ( entries, i );
        g_ptr_array_add ( res, e->path );
        e->path = NULL;
    };
    g_ptr_array_unref ( entries );
    return res;
}


void cmt_cli_on_reset ( void ) {
    if ( s_boot_hold.active ) {
        cmt_cli_boot_release ( );
    };
}
