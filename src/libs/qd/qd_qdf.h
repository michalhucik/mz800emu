/**
 * @file   qd_qdf.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.2.0
 * @brief  Obrazy Quick Disku ve formátu QDF a převody QDF <-> MZQ.
 *
 * QDF (Norix, VirtuaQD, 2014) je záznam celého průchodu hlavy po bajtech:
 * 16 B hlavička (`-QD format-` a 5 x 0FFh) a stopa 81 920 B. Ve stopě jsou
 * skutečné mezery (00h), synchronizace (16h), bloky se skutečným CRC-16
 * a zbytky starého záznamu. Knihovna bere QDF jako stopu: bloky v ní jen
 * hledá (qd_layout_scan()) a co nezná, nemění.
 *
 * Velikost souboru je pevná (QD_QDF_FILE_SIZE). Obraz jiné délky se načte
 * a uloží beze změny, kontrola ho ale označí (v atlasu 2 ze 113 obrazů).
 *
 * Převody:
 *
 * - **QDF -> MZQ** (qd_qdf_to_mzq()): každý nalezený blok se zapíše do MZQ
 *   beze změny značky i těla, místo CRC text `CRC`. Ztratí se délky mezer
 *   a synchronizace, data mimo bloky, informace o vadném CRC a useknutý
 *   poslední blok; co se ztratilo, říká st_QD_CONV_REPORT.
 * - **MZQ -> QDF** (qd_qdf_from_mzq()): bloky se zapíšou s kanonickými
 *   mezerami (QD_GAP_*) a skutečným CRC-16. Když se nevejdou do stopy,
 *   převod skončí QD_ERROR_NO_SPACE.
 *
 * @par Changelog:
 * - 2026-12-14: první verze (0.2.0)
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

#ifndef QD_QDF_H
#define QD_QDF_H

#ifdef __cplusplus
extern "C" {
#endif

#include "qd.h"


/** @brief Hodnota 5 bajtů rezervy za textem hlavičky QDF (všech 113 obrazů v atlasu) */
#define QD_QDF_RESERVED_BYTE    0xFF


/**
 * @brief Souhrn kontroly obrazu QDF (qd_qdf_check()).
 *
 * `layout` je souhrn qd_layout_check() nad celou stopou. Za problém se
 * kromě problémů stopy bere jen nestandardní délka souboru; rezerva
 * hlavičky a data mimo bloky se jen hlásí.
 */
typedef struct st_QD_QDF_CHECK {
    st_QD_CHECK layout;         /**< kontrola stopy */
    uint8_t size_nonstd;        /**< délka souboru není QD_QDF_FILE_SIZE */
    uint8_t header_nonstd;      /**< bajty 11 až 15 hlavičky nejsou QD_QDF_RESERVED_BYTE */
    uint8_t reserved[2];        /**< zarovnání, 0 */
    uint32_t stray_bytes;       /**< nenulové bajty stopy mimo bloky (qd_layout_stray_bytes()) */
} st_QD_QDF_CHECK;


/**
 * @brief Zpráva o převodu QDF <-> MZQ: co se ve výsledku nezachovalo.
 *
 * Bloky ve zdroji se převádějí v pořadí; vynechat se může jen useknutý
 * poslední blok, takže prvních `blocks_out` bloků zdroje odpovídá blokům
 * výsledku.
 *
 * Vadné a useknuté bloky se počítají zvlášť podle toho, zda leží v rozsahu
 * počtu (blok s počtem a bloky 1 až `count`, jako v qd_layout_check()),
 * nebo za ním. Za rozsahem počtu bývají zbytky stopy (začátek přerušeného
 * zápisu, tělo s délkou 0); ROM je nečte, chráněné disky ale ano (Batten
 * Tanuki strana B má počet 0 a data až za ním).
 */
typedef struct st_QD_CONV_REPORT {
    uint32_t blocks_in;         /**< bloky nalezené ve zdroji */
    uint32_t blocks_out;        /**< bloky zapsané do výsledku */
    uint32_t dropped;           /**< vynechaný useknutý poslední blok v rozsahu počtu (0 nebo 1) */
    uint32_t extra_dropped;     /**< vynechaný useknutý poslední blok za rozsahem počtu (0 nebo 1) */
    uint32_t bad_tails;         /**< převedené bloky v rozsahu počtu s vadným koncem ve zdroji (CRC nesedí, chybí text `CRC`); ve výsledku mají konec platný */
    uint32_t extra_bad_tails;   /**< totéž za rozsahem počtu */
    uint32_t raw_blocks;        /**< převedené surové bloky (QD_BLOCK_RAW), délka těla podle konce ve zdroji */
    uint32_t stray_bytes;       /**< nenulové bajty zdroje mimo bloky; do výsledku se nepřevedou (SIO je jako blok nepřečte) */
    uint8_t layout_differs;     /**< nový rozbor výsledku nedává tytéž bloky (jinou značku, tělo nebo počet) */
    uint8_t reserved[3];        /**< zarovnání, 0 */
} st_QD_CONV_REPORT;


    /**
     * @brief Zjistí, zda převod změnil něco, co program na disku může přečíst.
     *
     * Ztrátový je převod s vynechaným blokem nebo blokem s vadným koncem
     * v rozsahu počtu (ve výsledku by byl platný) nebo s jiným rozborem
     * výsledku. Nepočítají se bloky za rozsahem počtu (`extra_dropped`,
     * `extra_bad_tails`; volající je může ukázat zvlášť), data mimo bloky
     * (`stray_bytes`, SIO je jako blok nepřečte) a délky mezer.
     *
     * @param rep Zpráva.
     * @return 1 = ztrátový, 0 = ne, -1 = NULL.
     */
    extern int qd_conv_report_lossy ( const st_QD_CONV_REPORT *rep );

    /**
     * @brief Vytvoří nenaformátovaný obraz QDF: hlavička a stopa samých nul.
     * @param img Výstup; volající ho uvolní qd_image_free().
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_qdf_new_blank ( st_QD_IMAGE *img );

    /**
     * @brief Vytvoří naformátovaný obraz QDF: blok s počtem 0 a vzor 55h / 0AAh
     *        délky QD_FORMAT_PATTERN_SIZE v kanonických mezerách, zbytek stopy nuly.
     *
     * Bloky jsou tytéž jako v qd_mzq_new_formatted().
     *
     * @param img Výstup; volající ho uvolní qd_image_free().
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_qdf_new_formatted ( st_QD_IMAGE *img );

    /**
     * @brief Zkontroluje obraz QDF: délku, hlavičku a stopu.
     *
     * @param img Obraz.
     * @param check Výstup (smí být NULL).
     * @return QD_OK = bez problému; QD_ERROR_FORMAT = obraz není QDF, je
     *         kratší než hlavička, má nestandardní délku nebo kontrola stopy
     *         našla problém (podrobnosti v check); QD_ERROR_ARG; QD_ERROR_ALLOC.
     */
    extern en_QD_ERROR qd_qdf_check ( const st_QD_IMAGE *img, st_QD_QDF_CHECK *check );

    /**
     * @brief Načte obraz QDF z handleru.
     *
     * @param img Výstup; při chybě vynulovaný.
     * @param h Otevřený handler.
     * @return QD_OK; QD_ERROR_FORMAT, když data nezačínají hlavičkou QDF nebo
     *         jsou kratší než ona; chyby qd_image_load().
     * @note Délku ani obsah stopy nekontroluje (obraz nestandardní délky se
     *       načte celý); k tomu qd_qdf_check().
     */
    extern en_QD_ERROR qd_qdf_load ( st_QD_IMAGE *img, st_HANDLER *h );

    /**
     * @brief Uloží obraz QDF do handleru (celý soubor beze změny, médium zkrátí na jeho délku).
     * @param img Obraz formátu QDF.
     * @param h Otevřený zapisovatelný handler.
     * @return QD_OK; QD_ERROR_FORMAT, když obraz není QDF; chyby qd_image_save().
     */
    extern en_QD_ERROR qd_qdf_save ( const st_QD_IMAGE *img, st_HANDLER *h );

    /**
     * @brief Zapíše do stopy QDF na místo `at` blok se surovým tělem.
     *
     * Zapíše `gap` bajtů 00h, QD_SYNC_BEFORE x 16h, značku, tělo, CRC-16 od
     * značky (nižší bajt napřed) a QD_SYNC_AFTER x 16h. Ostatní bajty
     * stopy nemění. Blok s počtem je surový blok s tělem 1 B.
     *
     * @param track Stopa (qd_image_track()).
     * @param size Délka stopy.
     * @param at Kde začíná mezera.
     * @param gap Délka mezery (qd_gap_before()).
     * @param marker Značka (QD_MARKER).
     * @param body Tělo (vše mezi značkou a CRC); smí být NULL jen při len 0.
     * @param len Délka těla.
     * @param end Výstup (smí být NULL): první bajt za 16h za blokem.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_NO_SPACE, když by blok přesáhl
     *         konec stopy (pak se nezapíše nic).
     */
    extern en_QD_ERROR qd_qdf_put_raw ( uint8_t *track, uint32_t size, uint32_t at, uint32_t gap,
                                        uint8_t marker, const uint8_t *body, uint32_t len, uint32_t *end );

    /**
     * @brief Zapíše do stopy QDF na místo `at` blok s příznakem, délkou a daty.
     *
     * Jako qd_qdf_put_raw() s tělem: příznak, délka LE (2 B), data.
     *
     * @param track Stopa.
     * @param size Délka stopy.
     * @param at Kde začíná mezera.
     * @param gap Délka mezery.
     * @param marker Značka.
     * @param flag Příznak (QD_FLAG_HEADER, QD_FLAG_BODY, ...).
     * @param data Data; smí být NULL jen při len 0.
     * @param len Délka dat (nejvýš 0FFFFh).
     * @param end Výstup (smí být NULL): první bajt za 16h za blokem.
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_LIMIT (len nad 0FFFFh);
     *         QD_ERROR_NO_SPACE (nic se nezapíše).
     */
    extern en_QD_ERROR qd_qdf_put_block ( uint8_t *track, uint32_t size, uint32_t at, uint32_t gap,
                                          uint8_t marker, uint8_t flag, const uint8_t *data, uint32_t len, uint32_t *end );

    /**
     * @brief Převede obraz QDF na MZQ.
     *
     * Každý blok nalezený ve stopě (i za rozsahem počtu, i surový nebo
     * s jinou značkou) se zapíše jako blok MZQ se stejnou značkou a tělem;
     * vynechá se jen useknutý poslední blok. Výsledek se znovu rozebere
     * a porovná se zdrojem (st_QD_CONV_REPORT::layout_differs).
     *
     * @param qdf Obraz QDF.
     * @param pad_to Délka MZQ, na kterou se výsledek doplní nulami (0 = bez
     *               doplnění, nejvýš QD_MZQ_MAX_SIZE).
     * @param mzq Výstup; při chybě vynulovaný; volající ho uvolní qd_image_free().
     * @param rep Zpráva o převodu (smí být NULL).
     * @return QD_OK; QD_ERROR_ARG (i pad_to nad mezí); QD_ERROR_FORMAT
     *         (zdroj není QDF nebo nemá stopu); QD_ERROR_NO_SPACE (výsledek
     *         delší než QD_MZQ_MAX_SIZE); QD_ERROR_ALLOC.
     * @note Při chybě je obsah rep neúplný.
     */
    extern en_QD_ERROR qd_qdf_to_mzq ( const st_QD_IMAGE *qdf, uint32_t pad_to, st_QD_IMAGE *mzq, st_QD_CONV_REPORT *rep );

    /**
     * @brief Převede obraz MZQ na QDF s kanonickými mezerami.
     *
     * Každý blok nalezený v MZQ se zapíše zapisovačem (qd_writer_raw()) se
     * stejnou značkou a tělem a se skutečným CRC-16; vynechá se jen useknutý
     * poslední blok. Výsledek se znovu rozebere a porovná se zdrojem.
     *
     * @param mzq Obraz MZQ.
     * @param qdf Výstup (QD_QDF_FILE_SIZE B); při chybě vynulovaný.
     * @param rep Zpráva o převodu (smí být NULL).
     * @return QD_OK; QD_ERROR_ARG; QD_ERROR_FORMAT (zdroj není MZQ);
     *         QD_ERROR_NO_SPACE (bloky se do stopy nevejdou);
     *         QD_ERROR_ALLOC.
     * @note Při chybě je obsah rep neúplný.
     */
    extern en_QD_ERROR qd_qdf_from_mzq ( const st_QD_IMAGE *mzq, st_QD_IMAGE *qdf, st_QD_CONV_REPORT *rep );

#ifdef __cplusplus
}
#endif

#endif /* QD_QDF_H */
