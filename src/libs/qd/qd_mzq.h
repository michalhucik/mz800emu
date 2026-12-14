/**
 * @file   qd_mzq.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 0.1.0
 * @brief  Obrazy Quick Disku ve formátu MZQ (formát emulátoru mz800emu).
 *
 * MZQ je proud bloků bez skutečných mezer: před každým blokem jeden bajt
 * 00h, pak 16h 16h, značka, tělo a místo CRC text `CRC`. Velikost souboru
 * není pevná; za posledním blokem mohou být nuly nebo zbytek starého
 * záznamu (vzor po formátování), který knihovna zachovává.
 *
 * Převody na QDF a zpět jsou v qd_qdf.h (qd_qdf_from_mzq(), qd_qdf_to_mzq()).
 *
 * Meze velikosti:
 *
 * | Mez | Hodnota | Původ |
 * |-----|---------|-------|
 * | naformátovaný disk | 61 454 B | formátování ROM MZ-800 (`QDFM`): blok s počtem 0 a vzor 0EFFFh B (E0, ověřeno v emulátoru) |
 * | nejvyšší | 82 958 B | velikost nového obrazu v mz800new do qd-lib (`QDISK_FORMAT_SIZE`), "lehce nafouklý" obraz, ne měření; mez zápisu |
 *
 * @par Changelog:
 * - 2026-12-14: první verze (0.1.0)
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

#ifndef QD_MZQ_H
#define QD_MZQ_H

#ifdef __cplusplus
extern "C" {
#endif

#include "qd.h"


/** @brief Naformátovaný disk jako MZQ: 4 + 1 + 3 (počet) a 4 + 61 439 + 3 (vzor) = 61 454 B */
#define QD_MZQ_FORMATTED_SIZE   61454
/** @brief Nejvyšší velikost obrazu MZQ (mez zápisu), 82 958 B */
#define QD_MZQ_MAX_SIZE         82958


/**
 * @brief Vytvoří naformátovaný obraz MZQ, jak ho zapíše formátování ROM MZ-800.
 *
 * Obsah: `00 16 16 A5 00 'CRC'` a `00 16 16 A5` + vzor 55h, 0AAh, ... délky
 * QD_FORMAT_PATTERN_SIZE + `'CRC'`. Délka QD_MZQ_FORMATTED_SIZE.
 *
 * @param img Výstup; volající ho uvolní qd_image_free().
 * @return QD_OK; QD_ERROR_ARG; QD_ERROR_ALLOC.
 */
extern en_QD_ERROR qd_mzq_new_formatted ( st_QD_IMAGE *img );

/**
 * @brief Vytvoří nenaformátovaný obraz MZQ ze samých nul (jako mz800new do qd-lib).
 *
 * Takový disk ROM nepřečte, dokud ho program nenaformátuje.
 *
 * @param img Výstup; volající ho uvolní qd_image_free().
 * @param size Velikost (1 až QD_MZQ_MAX_SIZE).
 * @return QD_OK; QD_ERROR_ARG (i size mimo rozsah); QD_ERROR_ALLOC.
 */
extern en_QD_ERROR qd_mzq_new_blank ( st_QD_IMAGE *img, uint32_t size );

/**
 * @brief Zkontroluje obraz MZQ.
 *
 * Rozebere stopu (qd_image_scan()) a vyhodnotí ji qd_layout_check().
 * Navíc je problém velikost nad QD_MZQ_MAX_SIZE a obraz jiného formátu.
 *
 * @param img Obraz.
 * @param check Výstup souhrnu (smí být NULL).
 * @param oversize Výstup: 1 = obraz je delší než QD_MZQ_MAX_SIZE (smí být NULL).
 * @return QD_OK = obraz bez problému; QD_ERROR_FORMAT = obraz není MZQ nebo
 *         kontrola našla problém (podrobnosti v check); QD_ERROR_ARG;
 *         QD_ERROR_ALLOC.
 */
extern en_QD_ERROR qd_mzq_check ( const st_QD_IMAGE *img, st_QD_CHECK *check, int *oversize );

/**
 * @brief Načte obraz MZQ z handleru.
 *
 * @param img Výstup; při chybě vynulovaný.
 * @param h Otevřený handler.
 * @return QD_OK; QD_ERROR_FORMAT, když jde o QDF nebo je obraz delší než
 *         QD_MZQ_MAX_SIZE; chyby qd_image_load().
 * @note Obsah stopy nekontroluje; k tomu qd_mzq_check().
 */
extern en_QD_ERROR qd_mzq_load ( st_QD_IMAGE *img, st_HANDLER *h );

/**
 * @brief Uloží obraz MZQ do handleru (celý soubor, médium zkrátí na jeho délku).
 *
 * @param img Obraz formátu MZQ.
 * @param h Otevřený zapisovatelný handler.
 * @return QD_OK; QD_ERROR_FORMAT, když obraz není MZQ; chyby qd_image_save().
 */
extern en_QD_ERROR qd_mzq_save ( const st_QD_IMAGE *img, st_HANDLER *h );

#ifdef __cplusplus
}
#endif

#endif /* QD_MZQ_H */
