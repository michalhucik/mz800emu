/**
 * @file   qd_dir.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.3.0
 * @brief  Soubory na Quick Disku: výpis, čtení, přidání, smazání, přejmenování,
 *         změna hlavičky, formátování, volné místo a setřesení.
 *
 * Funkce pracují nad obrazem libovolného tvaru (MZQ i QDF) a nad stopou
 * libovolného tvaru: bloky hledá qd_layout_scan(), soubory jsou dvojice
 * hlavička (příznak 00h) a tělo (příznak 05h) v rozsahu počtu (bloky 1 až
 * `count` za blokem s počtem).
 *
 * Pravidla úprav:
 *
 * - **Přidání** (qd_dir_add()) zapíše hlavičku a tělo hned za poslední
 *   soubor a přepíše, co tam leží, pak zvýší počet o 2. Tak zapisuje ROM
 *   (`QDWR` 0E14Eh, `plans/E0-format.md` oddíl 2): zbytek vzoru po
 *   formátování zůstane za novým tělem na původních pozicích. Obraz MZQ
 *   z knihovny je po přidání bajt po bajtu shodný s obrazem, který
 *   v emulátoru zapsal monitor QS.
 * - **Chráněný blok** je blok za rozsahem počtu s platným koncem (CRC sedí,
 *   v MZQ text `CRC`), který není vzor po formátování (Batten Tanuki strana
 *   B, MZ-5Z001). Operace, která by ho přepsala nebo přesunula, skončí
 *   QD_ERROR_PROTECTED, pokud volající nepředá QD_DIR_OPT_FORCE. Vzor po
 *   formátování, bloky s vadným koncem a data mimo bloky se přepsat smějí.
 * - **Smazání** (qd_dir_delete()) zapíše soubory za smazaným znovu
 *   v kanonickém tvaru (QDF: mezery qd_gap_before() podle pořadí), obsah
 *   bloků se nemění. V MZQ se zbytek proudu za soubory posune k novému
 *   konci a obraz se doplní nulami na původní délku; v QDF zbytek stopy
 *   zůstane na místě a uvolněný úsek se vynuluje (poloha ve stopě je čas,
 *   chráněné bloky se nehýbou). Mazání žádný program Sharpu nemá, pravidlo
 *   je knihovny.
 * - **Přejmenování a změna hlavičky** přepíše 64 B hlavičky na místě
 *   (v QDF i s novým CRC); bloky se nehýbou.
 * - **Setřesení** (qd_dir_compact()) zapíše celou stopu znovu kanonicky:
 *   blok s počtem a soubory; chráněné bloky jen s QD_DIR_OPT_FORCE (pak
 *   za soubory), vzor, vadné bloky za počtem a data mimo bloky zahodí.
 *
 * Úpravy vyžadují neporušený rozsah počtu: blok s počtem, sudý počet nejvýš
 * QD_COUNT_MAX a všech `count` bloků celých (jinak QD_ERROR_NO_COUNT nebo
 * QD_ERROR_DAMAGED). Vadné CRC bloku v rozsahu počtu úpravě nebrání
 * (obraz se dá opravit smazáním souboru).
 *
 * Shodná jména: přidání a přejmenování odmítnou jméno, které už na disku
 * je (QD_ERROR_EXISTS), pokud volající nepředá QD_DIR_OPT_ALLOW_DUP.
 * Jméno se porovná po první 0Dh včetně (nejvýš 17 B), bajty za 0Dh se
 * neporovnávají. Monitor QS shodné jméno odmítá také (chyba 2Ah); jak přesně
 * jména porovnává, knihovna nepřebírá [neověřeno].
 *
 * Volání nejsou vláknově bezpečná nad týmž obrazem. Úprava obrazu zneplatní
 * dřív získaný st_QD_DIR i ukazatele do dat obrazu (qd_dir_body()).
 *
 * @par Changelog:
 * - 2026-12-14: první verze (0.3.0)
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef QD_DIR_H
#define QD_DIR_H

#ifdef __cplusplus
extern "C" {
#endif

#include "qd.h"
#include "../mzf/mzf.h"


/** @defgroup qd_dir_consts Konstanty a volby
 *  @{ */

/** @brief Nejvíc souborů na disku (QD_COUNT_MAX / 2) */
#define QD_DIR_FILES_MAX            ( QD_COUNT_MAX / 2 )

/** @brief Bajty bloku MZQ mimo data: 00h, 16h 16h, značka, příznak, délka (2 B), text `CRC` */
#define QD_DIR_MZQ_BLOCK_OVERHEAD   10

/** @brief Bajty bloku QDF mimo data a mezeru: 16h x QD_SYNC_BEFORE, značka, příznak, délka, CRC, 16h x QD_SYNC_AFTER */
#define QD_DIR_QDF_BLOCK_OVERHEAD   ( QD_SYNC_BEFORE + 1 + 3 + QD_QDF_TAIL_SIZE + QD_SYNC_AFTER )

/** @brief Volba: přepsat nebo přesunout chráněné bloky za rozsahem počtu */
#define QD_DIR_OPT_FORCE            0x01

/** @brief Volba: povolit jméno, které už na disku je */
#define QD_DIR_OPT_ALLOW_DUP        0x02

/** @brief Index v st_QD_DIR_ENTRY pro chybějící blok */
#define QD_DIR_NO_BLOCK             0xFFFFFFFFu

/** @} */


/** @defgroup qd_dir_flags Příznaky položky výpisu (st_QD_DIR_ENTRY::flags)
 *  @{ */

/** @brief Blok na místě hlavičky není hlavička (příznak 00h, délka 64) */
#define QD_DIR_F_HEADER_KIND        0x0001
/** @brief Konec bloku hlavičky je vadný (CRC, text `CRC`, useknutý) */
#define QD_DIR_F_HEADER_TAIL        0x0002
/** @brief Blok těla ve stopě chybí (lichý počet, méně bloků než počet) */
#define QD_DIR_F_BODY_MISSING       0x0004
/** @brief Tělo nemá příznak 05h (např. 01h u Batten Tanuki strana A) */
#define QD_DIR_F_BODY_KIND          0x0008
/** @brief Konec bloku těla je vadný */
#define QD_DIR_F_BODY_TAIL          0x0010
/** @brief Velikost v hlavičce se liší od délky dat těla */
#define QD_DIR_F_SIZE_MISMATCH      0x0020

/** @} */


/**
 * @brief Jeden soubor ve výpisu: dvojice bloků v rozsahu počtu.
 *
 * Invarianty: `header_block` = 1 + 2 x `index`; `body_block` = header_block + 1,
 * nebo QD_DIR_NO_BLOCK s příznakem QD_DIR_F_BODY_MISSING. `hdr` je platné jen
 * bez příznaku QD_DIR_F_HEADER_KIND (jinak je vynulované).
 */
typedef struct st_QD_DIR_ENTRY {
    uint32_t index;             /**< pořadí souboru od 0 */
    uint32_t header_block;      /**< index bloku hlavičky v st_QD_DIR::layout */
    uint32_t body_block;        /**< index bloku těla, nebo QD_DIR_NO_BLOCK */
    st_QD_FILE_HEADER hdr;      /**< hlavička souboru */
    uint32_t body_size;         /**< délka dat těla (0 bez těla) */
    uint8_t body_flag;          /**< příznak bloku těla (QD_FLAG_BODY standardně) */
    uint8_t reserved;           /**< zarovnání, 0 */
    uint16_t flags;             /**< QD_DIR_F_* */
} st_QD_DIR_ENTRY;


/**
 * @brief Výpis souborů na disku.
 *
 * Vlastnictví: `layout.blocks` a `entries` alokuje qd_dir_open(), uvolní
 * qd_dir_close(). Výpis odkazuje na bloky obrazu jen offsety; po úpravě
 * obrazu je neplatný.
 *
 * Při počtu 0FFh (chráněné disky) nebo lichém počtu se vypisují dvojice,
 * dokud jsou bloky; `count_invalid` je pak 1.
 */
typedef struct st_QD_DIR {
    st_QD_LAYOUT layout;        /**< rozbor stopy */
    st_QD_CHECK check;          /**< kontrola rozboru (qd_layout_check()) */
    st_QD_DIR_ENTRY *entries;   /**< soubory v pořadí na disku */
    uint32_t n_entries;         /**< počet souborů */
    uint32_t n_protected;       /**< chráněné bloky za rozsahem počtu */
    uint8_t count_invalid;      /**< počet je lichý nebo větší než QD_COUNT_MAX */
    uint8_t reserved[3];        /**< zarovnání, 0 */
} st_QD_DIR;


/**
 * @brief Volné místo na disku (qd_dir_space()).
 *
 * Místo se počítá od konce posledního souboru (`used`) po mez (`end`):
 * začátek prvního chráněného bloku za soubory, jinak konec stopy QDF nebo
 * mez délky MZQ. Bloky, které se smějí přepsat (vzor, zbytky), se za volné
 * místo berou.
 */
typedef struct st_QD_DIR_SPACE {
    uint32_t used;              /**< první bajt za posledním souborem (offset ve stopě) */
    uint32_t end;               /**< mez zápisu (offset ve stopě) */
    uint32_t free_bytes;        /**< end - used */
    uint32_t max_body;          /**< nejdelší tělo dalšího souboru, které se vejde (nejvýš 0FFFFh; 0 = nevejde se ani prázdné) */
    uint32_t files;             /**< soubory na disku */
    uint32_t files_left;        /**< kolik souborů ještě dovolí počet (QD_DIR_FILES_MAX - files) */
    uint8_t fits;               /**< 1 = vejde se aspoň soubor s prázdným tělem */
    uint8_t blocked;            /**< 1 = mez dává chráněný blok */
    uint8_t reserved[2];        /**< zarovnání, 0 */
} st_QD_DIR_SPACE;


/** @defgroup qd_dir_api Výpis a úpravy
 *  @{ */

    /**
     * @brief Rozebere obraz a sestaví výpis souborů.
     * @param img Obraz MZQ nebo QDF.
     * @param dir Výstup; při chybě vynulovaný.
     * @return QD_OK (i u disku bez bloku s počtem, výpis je pak prázdný);
     *         QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_dir_open ( const st_QD_IMAGE *img, st_QD_DIR *dir );

    /**
     * @brief Uvolní výpis. NULL je bez účinku.
     * @param dir Výpis.
     */
    extern void qd_dir_close ( st_QD_DIR *dir );

    /**
     * @brief Najde soubor podle jména.
     * @param dir Výpis.
     * @param fname Jméno v Sharp MZ ASCII, 17 B (porovná se po první 0Dh včetně).
     * @return Index souboru, nebo -1, když na disku není (i při NULL).
     */
    extern int qd_dir_find ( const st_QD_DIR *dir, const uint8_t *fname );

    /**
     * @brief Ukazatel na data těla souboru v obrazu.
     * @param img Obraz, ze kterého výpis vznikl (nezměněný).
     * @param dir Výpis.
     * @param index Pořadí souboru.
     * @param data Výstup: ukazatel do img->data, platný do úpravy nebo uvolnění obrazu.
     * @param len Výstup: délka dat těla.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_NOT_FOUND (index mimo výpis);
     *         QD_ERROR_DAMAGED (tělo chybí).
     */
    extern en_QD_ERROR qd_dir_body ( const st_QD_IMAGE *img, const st_QD_DIR *dir, uint32_t index,
                                     const uint8_t **data, uint32_t *len );

    /**
     * @brief Přečte soubor jako MZF (hlavička a kopie těla).
     *
     * Hlavička se převede qd_file_header_to_mzf(); tělo je celý obsah bloku
     * těla, i když se jeho délka liší od velikosti v hlavičce (pak se
     * velikost v hlavičce MZF nastaví na délku těla, nejvýš 0FFFFh).
     *
     * @param img Obraz, ze kterého výpis vznikl.
     * @param dir Výpis.
     * @param index Pořadí souboru.
     * @param mzf Výstup: nová struktura (malloc), uvolní ji mzf_free().
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_NOT_FOUND; QD_ERROR_DAMAGED
     *         (blok hlavičky není hlavička, tělo chybí); QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_dir_read_mzf ( const st_QD_IMAGE *img, const st_QD_DIR *dir, uint32_t index, st_MZF **mzf );

    /**
     * @brief Spočítá volné místo.
     * @param img Obraz.
     * @param limit Mez délky MZQ (0 = QD_MZQ_MAX_SIZE); u QDF se nebere v úvahu.
     * @param space Výstup.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_NO_COUNT;
     *         QD_ERROR_DAMAGED; QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_dir_space ( const st_QD_IMAGE *img, uint32_t limit, st_QD_DIR_SPACE *space );

    /**
     * @brief Přidá soubor za poslední soubor na disku.
     *
     * Zapíše blok hlavičky (64 B) a blok těla (`len` B) a zvýší počet o 2.
     * MZQ se podle potřeby prodlouží (nejvýš na `limit`).
     *
     * @param img Obraz; mění se na místě (data MZQ se mohou přealokovat).
     * @param hdr Hlavička; `fsize` musí být rovno `len`.
     * @param data Tělo; smí být NULL jen při len 0.
     * @param len Délka těla (nejvýš 0FFFFh).
     * @param limit Mez délky MZQ (0 = QD_MZQ_MAX_SIZE); u QDF se nebere v úvahu.
     * @param opts QD_DIR_OPT_*.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_NO_COUNT;
     *         QD_ERROR_DAMAGED; QD_ERROR_LIMIT (počet by přesáhl
     *         QD_COUNT_MAX); QD_ERROR_EXISTS; QD_ERROR_PROTECTED;
     *         QD_ERROR_NO_SPACE; QD_ERROR_ALLOC. Při chybě je obraz beze změny.
     */
    extern en_QD_ERROR qd_dir_add ( st_QD_IMAGE *img, const st_QD_FILE_HEADER *hdr, const uint8_t *data, uint32_t len,
                                    uint32_t limit, unsigned opts );

    /**
     * @brief Přidá soubor z MZF.
     *
     * Hlavička se převede qd_file_header_from_mzf(); tělo má `fsize` B
     * (st_MZF::body_size musí být aspoň tolik).
     *
     * @param img Obraz.
     * @param mzf Soubor MZF (pole hlavičky v pořadí hostitele, jako z mzf_load()).
     * @param conv Převod typu (QD_CONV_ROM_TYPES jako monitor QX).
     * @param limit Mez délky MZQ (0 = QD_MZQ_MAX_SIZE).
     * @param opts QD_DIR_OPT_*.
     * @return Jako qd_dir_add().
     */
    extern en_QD_ERROR qd_dir_add_mzf ( st_QD_IMAGE *img, const st_MZF *mzf, en_QD_CONV conv, uint32_t limit, unsigned opts );

    /**
     * @brief Smaže soubor (podrobně v popisu souboru).
     * @param img Obraz; mění se na místě, délka zůstane.
     * @param index Pořadí souboru.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_NO_COUNT;
     *         QD_ERROR_DAMAGED; QD_ERROR_NOT_FOUND; QD_ERROR_NO_SPACE
     *         (soubory za smazaným se v kanonickém tvaru nevejdou do stopy
     *         QDF, nebo by MZQ přesáhl QD_MZQ_MAX_SIZE); QD_ERROR_PROTECTED
     *         (v QDF s původně kratšími mezerami by kanonický zápis sáhl na
     *         chráněný blok); QD_ERROR_ALLOC. Při chybě je obraz beze změny.
     */
    extern en_QD_ERROR qd_dir_delete ( st_QD_IMAGE *img, uint32_t index );

    /**
     * @brief Přepíše hlavičku souboru na místě.
     *
     * Píše se celá hlavička včetně velikosti a bajtů 12h a 13h; že velikost
     * odpovídá tělu, hlídá volající (výpis to ukáže příznakem
     * QD_DIR_F_SIZE_MISMATCH).
     *
     * @param img Obraz.
     * @param index Pořadí souboru.
     * @param hdr Nová hlavička.
     * @param opts QD_DIR_OPT_ALLOW_DUP.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_NO_COUNT;
     *         QD_ERROR_DAMAGED (i blok na místě hlavičky není hlavička);
     *         QD_ERROR_NOT_FOUND; QD_ERROR_EXISTS (jméno má jiný soubor);
     *         QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_dir_set_header ( st_QD_IMAGE *img, uint32_t index, const st_QD_FILE_HEADER *hdr, unsigned opts );

    /**
     * @brief Přejmenuje soubor (jen pole jména, ostatní beze změny).
     * @param img Obraz.
     * @param index Pořadí souboru.
     * @param fname Nové jméno, 17 B v Sharp MZ ASCII (s 0Dh).
     * @param opts QD_DIR_OPT_ALLOW_DUP.
     * @return Jako qd_dir_set_header().
     */
    extern en_QD_ERROR qd_dir_rename ( st_QD_IMAGE *img, uint32_t index, const uint8_t *fname, unsigned opts );

    /**
     * @brief Naformátuje obraz (jako monitor QF).
     *
     * MZQ: naformátovaný disk (qd_mzq_new_formatted()) doplněný nulami na
     * původní délku, je-li delší. QDF: qd_qdf_new_formatted(); 16 B hlavičky
     * QDF se zachová.
     *
     * @param img Obraz; data se nahradí.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_ALLOC.
     *         Při chybě je obraz beze změny.
     */
    extern en_QD_ERROR qd_dir_format ( st_QD_IMAGE *img );

    /**
     * @brief Setřese disk: zapíše stopu znovu kanonicky (podrobně v popisu souboru).
     *
     * Obsah bloků souborů se nemění, jen jejich polohy, mezery
     * a synchronizace. MZQ se doplní nulami na původní délku.
     *
     * @param img Obraz.
     * @param opts QD_DIR_OPT_FORCE = zachovat chráněné bloky za soubory.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT; QD_ERROR_NO_COUNT;
     *         QD_ERROR_DAMAGED; QD_ERROR_PROTECTED; QD_ERROR_NO_SPACE;
     *         QD_ERROR_ALLOC. Při chybě je obraz beze změny.
     */
    extern en_QD_ERROR qd_dir_compact ( st_QD_IMAGE *img, unsigned opts );

/** @} */

#ifdef __cplusplus
}
#endif

#endif /* QD_DIR_H */
