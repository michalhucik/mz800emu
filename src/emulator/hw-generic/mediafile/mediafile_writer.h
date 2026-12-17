/**
 * @file mediafile_writer.h
 * @brief Jeden zapisovatel na jeden fyzický soubor média napříč všemi médii (E25 P2).
 *
 * Záložní soubory a obrazy médií, do kterých emulátor zapisuje: MZ-1R18
 * uživatele (SRAM), RAM disk karty Unicard (overlay), Pezik 0E8h a 068h se
 * zálohou, Quick Disk (hlavní a druhá mechanika karty), mechaniky FDD, disky
 * karty GIDE a disky IDE8.
 * Tentýž fyzický soubor (i přes jinou cestu nebo pevný odkaz, identita
 * podle fdc_fileid.h) smí mít nejvýš jednoho zapisovatele.
 *
 * Pravidlo je pro všechna média stejné jako u mechanik FDD (fdc.h, oddíl
 * o sdíleném obrazu): médium, které soubor drží se zápisem, zůstává
 * zapisovatelem; médium, které tentýž soubor dostane později, do něj
 * nezapisuje. Mechanika FDD, Quick Disk a disky GIDE a IDE8 ho mají chráněné proti zápisu
 * (stroj vidí ochranu), RAM disky (MZ-1R18, overlay, Pezik) mění obsah jen
 * v paměti emulátoru a do souboru ho nezapíšou. Ochrana platí do příštího
 * vložení nebo výslovné volby média; odchod prvního zapisovatele ji
 * nezruší.
 *
 * Soukromá kopie v paměti (E26): médium, které drží obraz v paměti
 * a celý ho zapisuje do souboru (Quick Disk a FDD v režimu CACHED, záloha
 * MZ-1R18 a Peziku, overlay karty), nesmí zapsat kopii načtenou dřív, než
 * soubor změnil jiný zapisovatel. Platí dvě pravidla:
 *  - uložení kopie na výslovný pokyn (Save and switch) se odmítne, když
 *    soubor právě zapisuje jiné médium (mediafile_writer_find() a hledání
 *    uvnitř subsystému); režim ani kopie se pak nemění;
 *  - médium, které soubor drželo bez zápisu (ochrana, ustoupení), se
 *    zapisovatelem stává jen s kopií načtenou znovu ze souboru (nové
 *    vložení, mediafile_reload_memory_copy()).
 *
 * Tento modul jen spojuje dotazy mezi subsystémy: každý subsystém hlídá
 * své vlastní mechaniky sám (fdc.c mezi mechanikami FDD, qdisk.c mezi
 * hlavní a druhou mechanikou, ramdisk.c mezi RAM disky, gide.c mezi disky
 * karty, ide8.c mezi svými disky) a pro ostatní subsystémy se ptá přes
 * mediafile_writer_find().
 *
 * License: GPLv3.
 */

#ifndef MEDIAFILE_WRITER_H
#define MEDIAFILE_WRITER_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stddef.h>
#include <stdint.h>

#include "../fdc/fdc_fileid.h"

    /**
     * @brief Subsystém, který se ptá (jeho vlastní média se do hledání nezahrnou).
     */
    typedef enum en_MEDIAFILE_SUBSYS {
        MEDIAFILE_SUBSYS_RAMDISK = 0, /**< RAM disky (ramdisk.c): MZ-1R18 uživatele, overlay karty, Pezik 0E8h a 068h. */
        MEDIAFILE_SUBSYS_QDISK,       /**< Quick Disk (qdisk.c): hlavní mechanika a druhá mechanika karty. */
        MEDIAFILE_SUBSYS_FDC,         /**< Mechaniky FDD všech řadičů (fdc.c). */
        MEDIAFILE_SUBSYS_GIDE,        /**< Disky karty GIDE (gide.c). */
        MEDIAFILE_SUBSYS_IDE8         /**< Disky IDE8 (ide8.c). */
    } en_MEDIAFILE_SUBSYS;

    /**
     * @brief Najde zapisovatele souboru @p id v ostatních subsystémech.
     *
     * Porovnává jen uložené identity médií (fdc_fileid_same()), na souborový
     * systém nesahá. Zapisovatel je médium, které soubor drží a do souboru
     * zapíše (není chráněné proti zápisu, není v režimu bez zápisu zpět
     * a samo není druhým médiem téhož souboru).
     *
     * @param id   Identita hledaného souboru (prázdná = nic nenajde).
     * @param self Subsystém volajícího; jeho média se vynechají.
     * @return Anglický popis zapisovatele pro hlášení (statický řetězec),
     *         NULL = jiný zapisovatel není.
     * @pre Emu vlákno nebo inicializace (stav médií se čte bez zámku).
     */
    extern const char *mediafile_writer_find(const st_FDC_FILEID *id, en_MEDIAFILE_SUBSYS self);

    /**
     * @brief Načte paměťovou kopii obrazu znovu ze souboru (převzetí zápisu, E26).
     *
     * Médium, které soubor drželo bez zápisu (ochrana proti zápisu, sdílení),
     * mohlo mít kopii starší než soubor: jiný zapisovatel ho mezitím změnil.
     * Před převzetím zápisu se proto kopie přepíše aktuálním obsahem souboru.
     * Soubor se nejdřív přečte celý do pomocného bufferu; kopie se změní, až
     * když čtení uspěje a délka souboru se shoduje s délkou kopie.
     *
     * @param ptr  Paměťová kopie (memspec.ptr handleru).
     * @param size Délka kopie v bajtech.
     * @param path Cesta souboru v UTF-8 (stejná, ze které se kopie načetla).
     * @return 0 = kopie odpovídá souboru; -1 = soubor nejde přečíst nebo má
     *         jinou délku (kopie beze změny).
     * @post Při 0 obsah @p ptr = obsah souboru; příznak změn kopie nastaví
     *       volající (nuluje ho).
     * @pre Emu vlákno, pozastavená emulace nebo zásah device_request.
     */
    extern int mediafile_reload_memory_copy(uint8_t *ptr, size_t size, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* MEDIAFILE_WRITER_H */
