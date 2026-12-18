/**
 * @file fdc_fileid.h
 * @brief Identita souboru obrazu diskety: pozná tentýž soubor přes různé cesty.
 *
 * Řadič podle ní hlídá, aby do jednoho souboru obrazu směla zapisovat
 * nejvýš jedna mechanika (fdc.h, oddíl o sdíleném obrazu); stejně ji
 * používají ostatní média (mediafile_writer.h). Identita se zjišťuje při
 * vložení obrazu nebo převzetí souboru, u souboru, který ještě neexistoval,
 * znovu při porovnání (fdc_fileid_refresh()); nikdy při emulaci instrukcí.
 *
 * Identita má dvě části:
 *  - klíč cesty: absolutní cesta bez `.` a `..` (g_canonicalize_filename()),
 *    na Windows navíc s lomítky `/` a bez ohledu na velikost písmen;
 *  - číslo souboru v souborovém systému (POSIX: zařízení a inode; Windows:
 *    sériové číslo svazku a index souboru), pokud ho systém vydá. To pokrývá
 *    pevné a symbolické odkazy, krátká jména 8.3 a různá písmena jednotek
 *    ukazující na tentýž svazek.
 *
 * Dvě identity se shodují, když se shoduje klíč cesty, nebo když obě mají
 * číslo souboru a to je stejné.
 *
 * Co pokryto není: soubor dosažitelný přes dvě síťové cesty, pokud pro ně
 * systém vydá různá čísla souboru nebo žádná [neověřeno, jak se chovají
 * jednotlivé síťové souborové systémy]; soubor, který jiný program za běhu
 * nahradí jiným souborem téhož jména (číslo souboru je z okamžiku vložení,
 * klíč cesty se ale shoduje dál); souborové systémy, kde 64bitový index
 * souboru není jednoznačný (shoda navíc jen znamená zbytečnou ochranu).
 *
 * Že jiný program soubor za běhu změnil nebo nahradil, pozná otisk obsahu
 * (st_FDC_FILEPRINT): médium si ho pamatuje z načtení a posledního uložení
 * a před dalším uložením ho porovná se souborem.
 *
 * License: GPLv3.
 */

#ifndef FDC_FILEID_H
#define FDC_FILEID_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

    /**
     * @brief Identita souboru obrazu diskety.
     *
     * Invarianty: prázdná identita má path_key == NULL a has_id == 0 a
     * neshoduje se s žádnou jinou (ani s jinou prázdnou). Při has_id == 0
     * jsou volume a file nulové.
     *
     * open_path je neprázdný právě s path_key.
     *
     * Ownership: path_key a open_path vlastní struktura, uvolní je
     * fdc_fileid_clear(). Strukturu smí vynulovat memset (prázdná identita),
     * nesmí se kopírovat přiřazením (dvojí uvolnění).
     */
    typedef struct st_FDC_FILEID
    {
        char *path_key;  /**< klíč cesty (UTF-8) jen pro porovnání, NULL = prázdná identita */
        char *open_path; /**< absolutní cesta bez `.` a `..` v původním tvaru (bez casefold) pro nové otevření (fdc_fileid_refresh(), E25c K1) */
        int has_id;      /**< 1 = volume a file jsou platné */
        uint64_t volume; /**< zařízení (POSIX st_dev) nebo sériové číslo svazku (Windows) */
        uint64_t file;   /**< inode (POSIX) nebo index souboru (Windows) */
    } st_FDC_FILEID;

    /**
     * @brief Zjistí identitu souboru.
     *
     * Soubor nemusí existovat ani jít otevřít: pak má identita jen klíč
     * cesty a cestu pro pozdější fdc_fileid_refresh(). Volání sahá na
     * souborový systém (jedno otevření nebo stat).
     *
     * @param id   Výstup; předchozí obsah se nepoužije ani neuvolní (volající
     *             předá vynulovanou nebo vyčištěnou strukturu).
     * @param path Cesta k souboru v kódování jmen souborů GLib (na Windows
     *             UTF-8); NULL nebo "" = prázdná identita.
     * @post id je platná identita; uvolnit přes fdc_fileid_clear().
     * @note Bez zámků; volající zajišťuje, že s id nepracuje jiné vlákno.
     */
    extern void fdc_fileid_init(st_FDC_FILEID *id, const char *path);

    /**
     * @brief Zjistí identitu adresáře (jako fdc_fileid_init(), i na Windows).
     *
     * fdc_fileid_init() na Windows otevírá CreateFileW bez
     * FILE_FLAG_BACKUP_SEMANTICS, takže adresář číslo souboru nedostane
     * a porovnává se jen klíčem cesty. Tato varianta adresář otevře
     * a jeho identitu (svazek, číslo) zjistí; na POSIX je totožná.
     * Pozná tak tentýž adresář i přes jiný zápis cesty, spojení
     * (junction) nebo symbolický odkaz.
     *
     * @param id   Výstup (vynulovaná nebo vyčištěná struktura).
     * @param path Cesta k adresáři (UTF-8); NULL nebo "" = prázdná identita.
     * @post id je platná identita; uvolnit přes fdc_fileid_clear().
     * @note Bez zámků; sahá na souborový systém (jedno otevření nebo stat).
     */
    extern void fdc_fileid_init_dir(st_FDC_FILEID *id, const char *path);

    /**
     * @brief Doplní číslo souboru identitě, která ho nemá (E25b H1).
     *
     * Identita souboru, který při zjištění ještě neexistoval (záloha RAM
     * disku před prvním uložením), má jen klíč cesty, takže se nepozná
     * přes pevný odkaz ani jinou cestu. Když soubor mezitím vznikl, zjistí
     * se identita znovu z uložené cesty `open_path` (ne z klíče: ten je na
     * Windows po casefold a u ne-ASCII jmen nemusí soubor otevřít, E25c K1).
     * Identita s číslem souboru nebo prázdná se nemění.
     *
     * @param id Identita (NULL = no-op).
     * @post Klíč cesty se nezmění; has_id = 1, když soubor existuje a systém
     *       číslo vydá. Sahá na souborový systém jen při has_id == 0.
     * @note Bez zámků; volající zajišťuje, že s id nepracuje jiné vlákno.
     */
    extern void fdc_fileid_refresh(st_FDC_FILEID *id);

    /**
     * @brief Uvolní identitu a nastaví ji na prázdnou.
     * @param id Identita (NULL = no-op); opakované volání je bezpečné.
     */
    extern void fdc_fileid_clear(st_FDC_FILEID *id);

    /**
     * @brief Test, zda dvě identity označují tentýž soubor.
     * @param a První identita (NULL = prázdná).
     * @param b Druhá identita (NULL = prázdná).
     * @return true = shodný klíč cesty, nebo obě mají číslo souboru a to
     *         je stejné; false jinak (i když je některá prázdná).
     */
    extern bool fdc_fileid_same(const st_FDC_FILEID *a, const st_FDC_FILEID *b);

    /**
     * @brief Otisk obsahu souboru obrazu: délka a FNV-1a 64.
     *
     * Pozná, že soubor změnil jiný program; proti úmyslné záměně nechrání.
     * Nulová struktura = otisk není (`valid` == 0). Nic nevlastní, kopíruje
     * se přiřazením.
     */
    typedef struct st_FDC_FILEPRINT
    {
        int valid;     /**< 1 = size a hash platí */
        uint64_t size; /**< počet bajtů */
        uint64_t hash; /**< FNV-1a 64 všech bajtů */
    } st_FDC_FILEPRINT;

    /**
     * @brief Otisk obsahu v paměti.
     * @param p    Výstup (nesmí být NULL).
     * @param data Bajty; NULL = výstup je neplatný otisk.
     * @param size Počet bajtů.
     */
    extern void fdc_fileprint_data(st_FDC_FILEPRINT *p, const void *data, size_t size);

    /**
     * @brief Otisk souboru na disku.
     *
     * Po vlastním nedokončeném zápisu: soubor drží část našich dat a není to
     * změna jiného programu.
     * @param p    Výstup; soubor nejde přečíst = neplatný otisk.
     * @param path Soubor (UTF-8; NULL nebo "" = neplatný otisk).
     */
    extern void fdc_fileprint_file(st_FDC_FILEPRINT *p, const char *path);

    /**
     * @brief Liší se soubor na disku od otisku?
     *
     * Soubor přečte celý (po blocích).
     *
     * @param p    Otisk z načtení nebo posledního uložení (NULL nebo neplatný = false).
     * @param path Soubor (UTF-8).
     * @return true = soubor jde přečíst a má jiný obsah; false = stejný,
     *         nebo chybí či nejde přečíst (chybu ohlásí samo uložení).
     * @note Bez zámků; jen při ukládání, nikdy při emulaci instrukcí.
     */
    extern bool fdc_fileprint_file_changed(const st_FDC_FILEPRINT *p, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* FDC_FILEID_H */
