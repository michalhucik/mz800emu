/**
 * @file cmt_cli.h
 * @brief CLI volby virtuální kazety: --cmt, --cmt-recursive, --cmt-order, --cmt-play, --cmt-play-pause, --cmt-boot, --cmt-external.
 *
 * - `--cmt <soubor>` vloží při startu pásku do virtuálního CMT (přípony
 *   přehrávatelných pásek cmtext_is_playable_filename(): tmz, tzx, mzf,
 *   m12, mzt, tap, wav, wave). Zapnutý CMT hack vypne jen pro běh
 *   (cmthack_disable_for_session) a v GUI otevře okno Virtual CMT.
 * - `--cmt` lze zadat víckrát a místo souboru i adresář: soubory jdou na
 *   pásku v pořadí zadání (i opakovaně), adresář se rozvine na svém místě
 *   na soubory .mzf, .m12, .mzt (cmt_cli_dir_files()). Vyjde-li jeden
 *   soubor, otevře se jako dosud (jméno pásky = soubor); více souborů složí
 *   novou pásku bez souboru (vysunutí a import všech na konec, jako New
 *   tape), import se zastaví na prvním vadném souboru (hlášení, emulátor
 *   běží dál s tím, co se naimportovalo).
 * - `--cmt-recursive` vezme z adresářů i podadresáře (odkazy ne).
 * - `--cmt-order name|time` určí pořadí souborů z adresáře jen pro tento
 *   běh; jinak platí INI [CMT] dir_order (g_cmt.dir_order), které přepínač
 *   nemění.
 * - `--cmt-play` po vložení stiskne PLAY. Při bootu z ROM ji inicializace
 *   ROM (hrana PC3) přepne do PLAY + PAUSE; páska běží rovnou jen
 *   s --run-mzf.
 * - `--cmt-play-pause` připraví PLAY + PAUSE; pauzu zruší ROM, až zapne
 *   motor (náběžná hrana PC3 8255, pio8255.c). ROM MZ-700, MZ-800
 *   i MZ-1500 mají na 069Fh stejnou rutinu zapnutí motoru (BSR 06h/07h
 *   na 0E003h + test PC4). Motor je v emulátoru totéž co páska bez
 *   pauzy: hrana PC3 přepne pohyb pásky (cmt_motor_toggle()), stejně
 *   jako tlačítko Play / Pause okna. Hranu PC3 vyrobí i inicializace ROM
 *   (0741h-0744h), proto se při bootu z ROM vkládá PLAY a do PLAY + PAUSE
 *   ji přepne až ROM; s --run-mzf (ROM se přeskočí) rovnou PLAY + PAUSE.
 * - `--cmt-boot` (jen MZ-800) = --cmt-play-pause a navíc drží od resetu
 *   klávesu C, dokud ROM nezapne motor: IPL v nabídce zvolí
 *   "C:cassette tape" a nahraje program z pásky.
 * - `--cmt-external` zapne externí magnetofon (st_CMT::external) jen pro
 *   tento běh, INI nemění (cmt_external_recorder_session_on()); jde
 *   i bez --cmt. S externím magnetofonem (z volby i z INI) hrana PC3
 *   pohyb pásky nemění, proto:
 *   - `--cmt-play`: páska běží od startu, inicializace ROM ji nezastaví;
 *   - `--cmt-play-pause`: PLAY se stojícím motorem rovnou, rozjede ho jen
 *     uživatel;
 *   - `--cmt-boot`: páska čeká ve STOP a emulátor ji pustí, až ROM poprvé
 *     zapne signál motoru (klopný obvod čtený na PC4), a zároveň uvolní
 *     C. Aby se ROM o motor přihlásila, nastaví se klopný obvod před
 *     startem do 1 (hrana z inicializace ROM ho shodí do 0; stav po
 *     zapnutí skutečného stroje změřený není [neověřeno]). Potom páska
 *     běží bez ohledu na povely motoru.
 *
 * Průběh: main() volá cmt_cli_validate() před inicializací (chyba = konec),
 * EMU vlákno volá cmt_cli_apply() v mzarch_main() po resetu, každý snímek
 * cmt_cli_on_screen_done() a při resetu cmt_cli_on_reset().
 */

#ifndef CMT_CLI_H
#define CMT_CLI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <glib.h>

#include "cmt.h"

    /**
     * @brief Počet snímků, po který --cmt-boot nejdéle drží klávesu C.
     *
     * Pojistka pro případ, že ROM motor nezapne (např. IPL dřív zavede
     * systém z diskety nebo QD). 500 snímků = 10 s při 50 Hz (MZ-800 PAL).
     */
#define CMT_CLI_BOOT_HOLD_MAX_FRAMES 500

    /**
     * @brief Ověří kombinaci CLI voleb virtuální kazety.
     *
     * Chyba (anglicky na stderr): soubor nebo adresář z některého --cmt
     * neexistuje, soubor nemá příponu přehrávatelné pásky, adresář nejde
     * číst nebo v něm (s --cmt-recursive ani v podadresářích) není soubor
     * .mzf, .m12, .mzt; --cmt-play, --cmt-play-pause, --cmt-boot,
     * --cmt-recursive nebo --cmt-order bez --cmt (neplatnou hodnotu
     * --cmt-order odmítne už sdlapp_options_validate());
     * --cmt-play spolu s --cmt-play-pause;
     * --cmt-boot spolu s --cmt-play nebo s --run-mzf; --cmt-boot mimo
     * MZ-800 build.
     *
     * @return true = volby jsou v pořádku (nebo žádná není zadaná);
     *         false = chyba, volající má skončit s EXIT_FAILURE.
     * @pre sdlapp_options_init() a sdlapp_options_validate() už proběhly.
     * @note Bez vedlejších efektů kromě výpisu na stderr; nezávisí na
     *       inicializaci emulátoru.
     */
    extern bool cmt_cli_validate ( void );

    /**
     * @brief Provede CLI volby virtuální kazety po resetu stroje.
     *
     * S --cmt-external nejdřív zapne externí magnetofon jen pro běh.
     * Bez --cmt dál nic nedělá. Jinak rozvine --cmt na soubory (adresáře
     * v pořadí --cmt-order, jinak g_cmt.dir_order z INI), vypne CMT hack
     * jen pro běh, vloží pásku (jeden soubor cmt_open_file_by_extension(),
     * více souborů nová páska z importu všech), podle voleb stiskne PLAY
     * nebo připraví PLAY + PAUSE (při bootu z ROM přes PLAY, viz popis
     * souboru; s externím magnetofonem podle popisu souboru) a u --cmt-boot
     * začne držet klávesu C. Chyba při otevření
     * souboru se vypíše na stderr a emulátor běží dál bez pásky; chyba
     * importu dalšího souboru (stderr a okno zpráv, "The remaining files
     * were not imported.") nechá pásku se soubory před vadným.
     *
     * @pre EMU vlákno, mzarch_main() po mzarch_main_reset(), před hlavní
     *      smyčkou; cmt_init() a cmthack_init() proběhly; volby ověřilo
     *      cmt_cli_validate(); volající nedrží device_state_lock() (funkce
     *      ho bere kolem vložení pásky, UI vlákno už může kreslit).
     * @post S --cmt-external platí CMT_TEST_EXTERNAL. Při --cmt-boot
     *       s externím magnetofonem je klopný obvod motoru
     *       (g_pio8255.signal_pc04) v 1 a páska ve STOP.
     * @post Při --cmt-boot je C stisknutá ve virtuální matici klávesnice
     *       (g_pio8255.vkbd_matrix), dokud ji neuvolní cmt_cli_on_screen_done()
     *       nebo cmt_cli_on_reset().
     */
    extern void cmt_cli_apply ( void );

    /**
     * @brief Per-frame krok --cmt-boot: uvolní C, jakmile ROM zapne motor.
     *
     * Motor je zapnutý, když páska hraje bez pauzy (CMT_TEST_PLAY
     * && !CMT_TEST_PAUSED). Klávesa se pustí až při zapnutí motoru poté,
     * co byl motor aspoň jednou vypnutý (PLAY + PAUSE po inicializaci ROM),
     * takže nezáleží na tom, jestli první konec snímku přijde před
     * inicializací ROM, nebo po ní. Po CMT_CLI_BOOT_HOLD_MAX_FRAMES snímcích bez
     * zapnutí motoru klávesu uvolní a vypíše varování na stderr. Bez držené
     * klávesy jen jedno čtení příznaku.
     *
     * S externím magnetofonem (zapnutým při stisku C) se místo pohybu
     * pásky sleduje klopný obvod motoru (st_PIO8255::signal_pc04): po 0
     * (hrana z inicializace ROM) přijde 1 (ROM zapnula motor), funkce
     * pustí pásku (cmt_play(), je-li vložená a ve STOP) a klávesu uvolní.
     * Po limitu klávesu uvolní s varováním a páska zůstane stát.
     *
     * @pre EMU vlákno; volá se z callbacku konce snímku (mzarch.c). Mění jen
     *      bit virtuální matice klávesnice a s externím magnetofonem
     *      transport pásky (STOP -> PLAY) - žádné port I/O ani paměť.
     */
    extern void cmt_cli_on_screen_done ( void );

    /**
     * @brief Při resetu stroje uvolní klávesu C drženou volbou --cmt-boot.
     *
     * @pre EMU vlákno (mzarch_main_reset).
     * @post Klávesa C není volbou --cmt-boot držená.
     */
    extern void cmt_cli_on_reset ( void );

    /**
     * @brief Soubory pro pásku z adresáře (--cmt <adresář>) v pořadí pásky.
     *
     * Bere jen soubory s příponou .mzf, .m12, .mzt (bez ohledu na velikost
     * písmen; pásky a nahrávky .tmz, .tzx, .tap, .wav ne), skryté soubory
     * nevynechává. Pořadí:
     * - CMT_DIR_ORDER_NAME: podle jména, čísla jako čísla (hra2 před
     *   hra10), velikost písmen a diakritika rozhodnou až mezi jmény, která
     *   se jinak neliší, písmena v pořadí kódů Unicode; pořadí nezávisí na
     *   locale ani na kódové stránce Windows (cmt_cli.c,
     *   cmt_cli_name_keys()); shoda klíčů podle bajtů jména. S @p recursive do hloubky: nejdřív soubory
     *   adresáře, pak jeho podadresáře podle jména, každý stejně
     *   (a.mzf, c.mzf, b/x.mzf).
     * - CMT_DIR_ORDER_TIME: podle času změny souboru vzestupně, s
     *   @p recursive všechny soubory dohromady; shoda času podle relativní
     *   cesty od @p dir (stejný klíč jako podle jména).
     * Podadresář, který je odkazem (symlink; na Windows symlink nebo
     * junction), se neprochází (ochrana před smyčkou); podadresář, který
     * nejde číst, se vynechá.
     *
     * @param dir Adresář (UTF-8).
     * @param recursive TRUE = i podadresáře (--cmt-recursive).
     * @param order Pořadí (en_CMT_DIR_ORDER; jiná hodnota = podle jména).
     * @return Pole celých cest (UTF-8, g_build_filename(); prvky uvolní
     *         g_ptr_array_unref() volajícího); prázdné pole = v adresáři
     *         není vhodný soubor; NULL = @p dir nejde otevřít jako adresář.
     * @note Čistá funkce nad souborovým systémem, bez stavu emulátoru;
     *       volá ji main() (cmt_cli_validate()) i emu vlákno (cmt_cli_apply()).
     */
    extern GPtrArray *cmt_cli_dir_files ( const char *dir, gboolean recursive, en_CMT_DIR_ORDER order );

#ifdef __cplusplus
}
#endif

#endif /* CMT_CLI_H */
